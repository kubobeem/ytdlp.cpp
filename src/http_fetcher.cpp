// Real HTTP fetching: libcurl via dlopen, `curl` CLI fallback.
// See http_fetcher.hpp for the contract.
#include "http_fetcher.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <thread>
#include <chrono>
#include <utility>
#include <vector>

#if defined(__unix__) || defined(__APPLE__)
#include <dlfcn.h>
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#define YTDLP_POSIX 1
#endif

namespace ytdlp {
namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}
bool starts_with_ci(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() &&
           lower(s.substr(0, prefix.size())) == lower(prefix);
}

// Host part of an http(s) URL, lowercased, without port/userinfo.
std::string url_host(const std::string& url) {
    size_t p = url.find("://");
    if (p == std::string::npos) return "";
    std::string rest = url.substr(p + 3);
    size_t end = rest.find_first_of("/?#");
    std::string auth = rest.substr(0, end);
    size_t at = auth.rfind('@');
    if (at != std::string::npos) auth = auth.substr(at + 1);
    if (!auth.empty() && auth[0] == '[') {  // IPv6 literal
        size_t close = auth.find(']');
        return lower(auth.substr(0, close == std::string::npos ? auth.size() : close + 1));
    }
    size_t colon = auth.find(':');
    return lower(auth.substr(0, colon));
}

// ---- cookie jar (YoutubeDLCookieJar: domain/path/expiry/secure) ----
struct SessionJar {
    std::shared_ptr<YoutubeDLCookieJar> jar;
    std::mutex mu;
    explicit SessionJar(std::shared_ptr<YoutubeDLCookieJar> j)
        : jar(j ? std::move(j) : std::make_shared<YoutubeDLCookieJar>()) {}
    void store_from_header(const std::string& request_url,
                           const std::string& set_cookie) {
        std::lock_guard<std::mutex> lock(mu);
        add_set_cookie_header(*jar, request_url, set_cookie);
    }
    std::string header_for(const std::string& url) {
        std::lock_guard<std::mutex> lock(mu);
        auto h = jar->get_cookie_header(url);
        return h ? *h : "";
    }
};

struct PreparedRequest {
    std::string url;
    std::optional<std::string> data;
    std::map<std::string, std::string> headers;       // as sent (UA+Cookie incl.)
    std::map<std::string, std::string> base_headers;  // without Cookie (redirects)
    std::string explicit_cookie;  // caller-supplied Cookie header, if any
};

// Build the sent headers for one hop: base headers + UA/Accept-Language
// defaults + Cookie (explicit caller cookie wins per-name; jar cookies
// for this URL fill in the rest).
PreparedRequest prepare_hop(const std::string& url,
                            const std::optional<std::string>& data,
                            std::map<std::string, std::string> base,
                            const std::string& explicit_cookie,
                            const HttpOptions& opts, SessionJar* jar) {
    PreparedRequest p;
    p.url = url;
    p.data = data;
    p.base_headers = base;
    p.explicit_cookie = explicit_cookie;
    p.headers = std::move(base);
    bool has_ua = false, has_accept_lang = false;
    for (const auto& [k, v] : p.headers) {
        std::string lk = lower(k);
        has_ua |= lk == "user-agent";
        has_accept_lang |= lk == "accept-language";
        (void)v;
    }
    if (!has_ua)
        p.headers["User-Agent"] =
            opts.user_agent.empty() ? default_user_agent() : opts.user_agent;
    if (!has_accept_lang) p.headers["Accept-Language"] = "en-us,en;q=0.5";
    std::string cookie = explicit_cookie;
    if (jar) {
        std::string jar_cookie = jar->header_for(url);
        if (!jar_cookie.empty()) {
            if (cookie.empty()) {
                cookie = jar_cookie;
            } else {
                // Append jar cookies whose name the caller did not set.
                std::set<std::string> have;
                size_t pos = 0;
                while (pos <= cookie.size()) {
                    size_t semi = cookie.find(';', pos);
                    std::string pair = trim(cookie.substr(pos, semi - pos));
                    size_t eq = pair.find('=');
                    if (eq != std::string::npos)
                        have.insert(lower(trim(pair.substr(0, eq))));
                    if (semi == std::string::npos) break;
                    pos = semi + 1;
                }
                pos = 0;
                while (pos <= jar_cookie.size()) {
                    size_t semi = jar_cookie.find(';', pos);
                    std::string pair = trim(jar_cookie.substr(pos, semi - pos));
                    size_t eq = pair.find('=');
                    std::string name =
                        eq == std::string::npos ? pair : trim(pair.substr(0, eq));
                    if (!pair.empty() && !have.count(lower(name)))
                        cookie += "; " + pair;
                    if (semi == std::string::npos) break;
                    pos = semi + 1;
                }
            }
        }
    }
    if (!cookie.empty()) p.headers["Cookie"] = cookie;
    return p;
}

PreparedRequest prepare(const FetchRequest& req, const HttpOptions& opts,
                        SessionJar* jar) {
    std::map<std::string, std::string> base;
    std::string explicit_cookie;
    for (const auto& [k, v] : req.headers) {
        if (lower(k) == "cookie") explicit_cookie = v;
        else base[k] = v;
    }
    return prepare_hop(build_url_with_query(req.url, req.query), req.data,
                       std::move(base), explicit_cookie, opts, jar);
}

struct RawResponse {
    long status = 0;
    std::string body;
    std::string final_url;
    std::vector<std::string> set_cookies;
    std::string location;       // Location header (redirects)
    std::string content_range;  // "bytes start-end/total" when present
};

// ---------------- libcurl via dlopen ----------------
// Minimal stable-ABI declarations (option/info numbers are part of
// libcurl's public ABI and never change).
#ifdef YTDLP_POSIX
struct CurlApi {
    void* handle = nullptr;
    void* (*easy_init)() = nullptr;
    void (*easy_cleanup)(void*) = nullptr;
    void (*easy_reset)(void*) = nullptr;
    int (*easy_setopt)(void*, int, ...) = nullptr;
    int (*easy_perform)(void*) = nullptr;
    int (*easy_getinfo)(void*, int, ...) = nullptr;
    const char* (*easy_strerror)(int) = nullptr;
    void* (*slist_append)(void*, const char*) = nullptr;
    void (*slist_free_all)(void*) = nullptr;
    int (*global_init)(long) = nullptr;
    bool ok() const {
        return easy_init && easy_cleanup && easy_setopt && easy_perform &&
               easy_getinfo && slist_append && slist_free_all;
    }
};

const CurlApi* load_curl() {
    static const CurlApi* api = []() -> const CurlApi* {
        if (std::getenv("YTDLP_CPP_FORCE_CURL_CLI")) return nullptr;
        static CurlApi a;
        for (const char* name :
             {"libcurl.so.4", "libcurl.so", "libcurl-gnutls.so.4",
              "libcurl.4.dylib", "libcurl.dylib", "msys-curl-4.dll",
              "libcurl-4.dll", "curl.dll"}) {
            a.handle = dlopen(name, RTLD_NOW | RTLD_LOCAL);
            if (a.handle) break;
        }
        if (!a.handle) return nullptr;
        auto sym = [&](const char* n) { return dlsym(a.handle, n); };
        a.easy_init = reinterpret_cast<decltype(a.easy_init)>(sym("curl_easy_init"));
        a.easy_cleanup = reinterpret_cast<decltype(a.easy_cleanup)>(sym("curl_easy_cleanup"));
        a.easy_reset = reinterpret_cast<decltype(a.easy_reset)>(sym("curl_easy_reset"));
        a.easy_setopt = reinterpret_cast<decltype(a.easy_setopt)>(sym("curl_easy_setopt"));
        a.easy_perform = reinterpret_cast<decltype(a.easy_perform)>(sym("curl_easy_perform"));
        a.easy_getinfo = reinterpret_cast<decltype(a.easy_getinfo)>(sym("curl_easy_getinfo"));
        a.easy_strerror = reinterpret_cast<decltype(a.easy_strerror)>(sym("curl_easy_strerror"));
        a.slist_append = reinterpret_cast<decltype(a.slist_append)>(sym("curl_slist_append"));
        a.slist_free_all = reinterpret_cast<decltype(a.slist_free_all)>(sym("curl_slist_free_all"));
        a.global_init = reinterpret_cast<decltype(a.global_init)>(sym("curl_global_init"));
        if (!a.ok()) return nullptr;
        if (a.global_init) a.global_init(3 /* CURL_GLOBAL_ALL */);
        return &a;
    }();
    return api;
}

// CURLOPT_* / CURLINFO_* numbers (stable ABI).
constexpr int kOptUrl = 10002;
constexpr int kOptWriteData = 10001;
constexpr int kOptWriteFunction = 20011;
constexpr int kOptFollowLocation = 52;
constexpr int kOptMaxRedirs = 68;
constexpr int kOptUserAgent = 10018;
constexpr int kOptHttpHeader = 10023;
constexpr int kOptPost = 47;
constexpr int kOptPostFields = 10015;
constexpr int kOptPostFieldSize = 60;
constexpr int kOptHeaderData = 10029;
constexpr int kOptHeaderFunction = 20079;
constexpr int kOptAcceptEncoding = 10102;
constexpr int kOptTimeout = 13;
constexpr int kOptLowSpeedLimit = 19;
constexpr int kOptLowSpeedTime = 20;
constexpr int kOptConnectTimeout = 78;
constexpr int kOptNoSignal = 172;
constexpr int kOptNoProgress = 43;
constexpr int kOptXferInfoFunction = 20219;
constexpr int kOptXferInfoData = 10057;
constexpr int kOptBufferSize = 98;
constexpr int kOptTcpNoDelay = 121;
constexpr int kInfoResponseCode = 0x200002;   // CURLINFO_RESPONSE_CODE
constexpr int kInfoEffectiveUrl = 0x100001;   // CURLINFO_EFFECTIVE_URL

size_t write_to_string(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* out = static_cast<std::string*>(userdata);
    out->append(ptr, size * nmemb);
    return size * nmemb;
}
struct FileSink {
    std::FILE* fp = nullptr;
    bool failed = false;
};
size_t write_to_file(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* sink = static_cast<FileSink*>(userdata);
    size_t n = size * nmemb;
    if (std::fwrite(ptr, 1, n, sink->fp) != n) { sink->failed = true; return 0; }
    return n;
}
size_t collect_headers(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* resp = static_cast<RawResponse*>(userdata);
    std::string line(ptr, size * nmemb);
    if (starts_with_ci(line, "set-cookie:")) {
        resp->set_cookies.push_back(trim(line.substr(11)));
    }
    if (starts_with_ci(line, "content-range:")) {
        resp->content_range = trim(line.substr(14));
    }
    if (starts_with_ci(line, "location:")) {
        resp->location = trim(line.substr(9));
    }
    return size * nmemb;
}
struct ProgressCtx {
    DownloadProgress cb;
};
int xfer_progress(void* userdata, std::int64_t dltotal, std::int64_t dlnow,
                  std::int64_t, std::int64_t) {
    auto* ctx = static_cast<ProgressCtx*>(userdata);
    if (ctx->cb) ctx->cb(dlnow, dltotal > 0 ? dltotal : -1);
    return 0;
}

std::optional<RawResponse> curl_fetch(const CurlApi& api, const PreparedRequest& p,
                                      const HttpOptions& opts,
                                      std::FILE* file_out,
                                      const DownloadProgress& progress) {
    // Reuse one easy handle per thread: keeps the connection (and
    // TLS session) alive across chunks/requests to the same host.
    thread_local void* tls_curl = nullptr;
    if (!tls_curl) tls_curl = api.easy_init();
    void* curl = tls_curl;
    if (!curl) return std::nullopt;
    if (api.easy_reset) api.easy_reset(curl);
    struct Guard {
        const CurlApi& api; void* slist = nullptr;
        ~Guard() { if (slist) api.slist_free_all(slist); }
    } guard{api};

    RawResponse resp;
    FileSink sink{file_out, false};
    ProgressCtx pctx{progress};

    api.easy_setopt(curl, kOptUrl, p.url.c_str());
    api.easy_setopt(curl, kOptFollowLocation, 0L);  // manual: per-hop cookies
    api.easy_setopt(curl, kOptMaxRedirs, opts.max_redirects);
    api.easy_setopt(curl, kOptNoSignal, 1L);
    api.easy_setopt(curl, kOptAcceptEncoding,
                    file_out ? "identity" : "");  // media: no gzip
    api.easy_setopt(curl, kOptBufferSize, 262144L);
    api.easy_setopt(curl, kOptTcpNoDelay, 1L);
    if (opts.timeout_sec > 0) api.easy_setopt(curl, kOptTimeout, opts.timeout_sec);
    else {  // long download: abort when stalled, not on a fixed cap
        api.easy_setopt(curl, kOptLowSpeedLimit, 1024L);
        api.easy_setopt(curl, kOptLowSpeedTime, 30L);
    }
    if (opts.connect_timeout_sec > 0)
        api.easy_setopt(curl, kOptConnectTimeout, opts.connect_timeout_sec);
    if (file_out) {
        api.easy_setopt(curl, kOptWriteFunction,
                        reinterpret_cast<void*>(&write_to_file));
        api.easy_setopt(curl, kOptWriteData, static_cast<void*>(&sink));
    } else {
        api.easy_setopt(curl, kOptWriteFunction,
                        reinterpret_cast<void*>(&write_to_string));
        api.easy_setopt(curl, kOptWriteData, static_cast<void*>(&resp.body));
    }
    api.easy_setopt(curl, kOptHeaderFunction,
                    reinterpret_cast<void*>(&collect_headers));
    api.easy_setopt(curl, kOptHeaderData, static_cast<void*>(&resp));
    if (progress) {
        api.easy_setopt(curl, kOptNoProgress, 0L);
        api.easy_setopt(curl, kOptXferInfoFunction,
                        reinterpret_cast<void*>(&xfer_progress));
        api.easy_setopt(curl, kOptXferInfoData, static_cast<void*>(&pctx));
    }
    for (const auto& [k, v] : p.headers) {
        if (lower(k) == "user-agent") {
            api.easy_setopt(curl, kOptUserAgent, v.c_str());
            continue;
        }
        std::string line = k + ": " + v;
        guard.slist = api.slist_append(guard.slist, line.c_str());
    }
    if (guard.slist) api.easy_setopt(curl, kOptHttpHeader, guard.slist);
    if (p.data) {
        api.easy_setopt(curl, kOptPost, 1L);
        api.easy_setopt(curl, kOptPostFields, p.data->c_str());
        api.easy_setopt(curl, kOptPostFieldSize,
                        static_cast<long>(p.data->size()));
    }
    int rc = api.easy_perform(curl);
    long status = 0;
    api.easy_getinfo(curl, kInfoResponseCode, &status);
    char* eff = nullptr;
    api.easy_getinfo(curl, kInfoEffectiveUrl, &eff);
    resp.status = status;
    resp.final_url = eff ? eff : p.url;
    if (rc != 0 || sink.failed) return std::nullopt;
    return resp;
}
#endif  // YTDLP_POSIX

// ---------------- curl CLI fallback ----------------
#ifdef YTDLP_POSIX
// Run curl with argv (no shell). Body goes to body_path (or stdout
// capture when empty); POST body is fed on stdin.
std::optional<RawResponse> curl_cli_fetch(const PreparedRequest& p,
                                          const HttpOptions& opts,
                                          const std::string& body_path,
                                          bool show_progress) {
    std::string meta_path = body_path.empty()
        ? std::string("/tmp/ytdlp-cpp-body-XXXXXX")
        : body_path;
    int body_fd = -1;
    if (body_path.empty()) {
        std::vector<char> tmpl(meta_path.begin(), meta_path.end());
        tmpl.push_back('\0');
        body_fd = mkstemp(tmpl.data());
        if (body_fd < 0) return std::nullopt;
        meta_path = tmpl.data();
        close(body_fd);
    }
    int out_pipe[2];
    int in_pipe[2] = {-1, -1};
    if (pipe(out_pipe) != 0) return std::nullopt;
    if (p.data && pipe(in_pipe) != 0) {
        close(out_pipe[0]); close(out_pipe[1]);
        return std::nullopt;
    }
    std::vector<std::string> args = {
        "curl", "-sS",  // no -L: redirects are followed manually (cookies)
        "--compressed",
        "-o", meta_path,
        "-w", "%{http_code}\n%{url_effective}\n",
        "-D", "-",  // headers to stdout before the -w trailer? No:
    };
    // -D - would mix headers into stdout; use a header temp file.
    std::string hdr_tmpl = "/tmp/ytdlp-cpp-hdr-XXXXXX";
    std::vector<char> htmpl(hdr_tmpl.begin(), hdr_tmpl.end());
    htmpl.push_back('\0');
    int hdr_fd = mkstemp(htmpl.data());
    if (hdr_fd < 0) {
        close(out_pipe[0]); close(out_pipe[1]);
        if (in_pipe[0] >= 0) { close(in_pipe[0]); close(in_pipe[1]); }
        return std::nullopt;
    }
    std::string hdr_path = htmpl.data();
    close(hdr_fd);
    args.back() = hdr_path;
    if (show_progress) args.push_back("--progress-bar");
    if (opts.timeout_sec > 0) {
        args.push_back("--max-time");
        args.push_back(std::to_string(opts.timeout_sec));
    }
    if (opts.connect_timeout_sec > 0) {
        args.push_back("--connect-timeout");
        args.push_back(std::to_string(opts.connect_timeout_sec));
    }
    for (const auto& [k, v] : p.headers) {
        args.push_back("-H");
        args.push_back(k + ": " + v);
    }
    if (p.data) {
        args.push_back("--data-binary");
        args.push_back("@-");
    }
    args.push_back("--");
    args.push_back(p.url);

    pid_t pid = fork();
    if (pid < 0) return std::nullopt;
    if (pid == 0) {
        dup2(out_pipe[1], STDOUT_FILENO);
        close(out_pipe[0]); close(out_pipe[1]);
        if (p.data) {
            dup2(in_pipe[0], STDIN_FILENO);
            close(in_pipe[0]); close(in_pipe[1]);
        }
        std::vector<char*> argv;
        for (auto& a : args) argv.push_back(a.data());
        argv.push_back(nullptr);
        execvp("curl", argv.data());
        _exit(127);
    }
    close(out_pipe[1]);
    if (p.data) {
        close(in_pipe[0]);
        const char* d = p.data->data();
        size_t left = p.data->size();
        while (left > 0) {
            ssize_t w = write(in_pipe[1], d, left);
            if (w <= 0) break;
            d += w; left -= static_cast<size_t>(w);
        }
        close(in_pipe[1]);
    }
    std::string meta;
    char buf[4096];
    ssize_t n;
    while ((n = read(out_pipe[0], buf, sizeof(buf))) > 0)
        meta.append(buf, static_cast<size_t>(n));
    close(out_pipe[0]);
    int wstatus = 0;
    waitpid(pid, &wstatus, 0);

    auto read_file = [](const std::string& path) {
        std::string out;
        if (std::FILE* fp = std::fopen(path.c_str(), "rb")) {
            char b[8192]; size_t r;
            while ((r = std::fread(b, 1, sizeof(b), fp)) > 0) out.append(b, r);
            std::fclose(fp);
        }
        return out;
    };
    RawResponse resp;
    std::string headers = read_file(hdr_path);
    std::remove(hdr_path.c_str());
    size_t pos = 0;
    while (pos < headers.size()) {
        size_t eol = headers.find('\n', pos);
        std::string line = trim(headers.substr(pos, eol - pos));
        if (starts_with_ci(line, "set-cookie:"))
            resp.set_cookies.push_back(trim(line.substr(11)));
        if (starts_with_ci(line, "content-range:"))
            resp.content_range = trim(line.substr(14));
        if (starts_with_ci(line, "location:"))
            resp.location = trim(line.substr(9));
        if (eol == std::string::npos) break;
        pos = eol + 1;
    }
    if (body_path.empty()) {
        resp.body = read_file(meta_path);
        std::remove(meta_path.c_str());
    }
    // meta = "<code>\n<effective url>\n"
    size_t nl = meta.find('\n');
    if (nl != std::string::npos) {
        resp.status = std::atol(meta.substr(0, nl).c_str());
        resp.final_url = trim(meta.substr(nl + 1));
    }
    if (!WIFEXITED(wstatus) || WEXITSTATUS(wstatus) != 0) return std::nullopt;
    if (resp.final_url.empty()) resp.final_url = p.url;
    return resp;
}
#endif  // YTDLP_POSIX

// Set while fetching a Range chunk into a pre-sized file: redirect
// handling must not truncate the file (sibling chunks live there).
thread_local bool tls_chunk_download = false;

bool http_debug() {
    static bool on = std::getenv("YTDLP_CPP_HTTP_DEBUG") != nullptr;
    return on;
}

std::optional<RawResponse> raw_fetch_once(const PreparedRequest& p,
                                          const HttpOptions& opts,
                                          std::FILE* file_out,
                                          const std::string& file_path,
                                          const DownloadProgress& progress) {
#ifdef YTDLP_POSIX
    if (const CurlApi* api = load_curl())
        return curl_fetch(*api, p, opts, file_out, progress);
    return curl_cli_fetch(p, opts, file_path, progress != nullptr);
#else
    (void)p; (void)opts; (void)file_out; (void)file_path; (void)progress;
    return std::nullopt;
#endif
}

// One request with manual redirect following: Cookie is recomputed
// for every hop (no leaking to other domains), Set-Cookie is stored
// per hop, Authorization is dropped on cross-host redirects, and
// 301/302/303 turn POST into GET like browsers/curl -L do.
std::optional<RawResponse> raw_fetch_redirects(
    const PreparedRequest& p, const HttpOptions& opts, std::FILE* file_out,
    const std::string& file_path, const DownloadProgress& progress,
    SessionJar* jar) {
    PreparedRequest cur = p;
    long file_start = -1;
    if (file_out) file_start = std::ftell(file_out);
    for (long hop = 0;; ++hop) {
        auto resp = raw_fetch_once(cur, opts, file_out, file_path, progress);
        if (!resp) return resp;
        resp->final_url = cur.url;
        if (jar)
            for (const auto& sc : resp->set_cookies)
                jar->store_from_header(cur.url, sc);
        bool redirect = resp->status == 301 || resp->status == 302 ||
                        resp->status == 303 || resp->status == 307 ||
                        resp->status == 308;
        if (!redirect || resp->location.empty()) return resp;
        if (hop >= opts.max_redirects) return std::nullopt;
        std::string next_url = resolve_url(cur.url, resp->location);
        if (!starts_with_ci(next_url, "http://") &&
            !starts_with_ci(next_url, "https://"))
            return resp;
        // Discard the redirect body already written to the file.
        if (file_out && file_start >= 0) {
            std::fflush(file_out);
            // Only truncate at offset 0: parallel chunk downloads
            // write at nonzero offsets into a pre-sized file, and
            // truncating there would destroy sibling chunks. The
            // next hop overwrites the redirect body in place.
            if (file_start == 0 && !tls_chunk_download &&
                ftruncate(fileno(file_out), 0) != 0)
                return std::nullopt;
            std::fseek(file_out, file_start, SEEK_SET);
        } else if (!file_path.empty()) {
            if (std::FILE* fp = std::fopen(file_path.c_str(), "wb"))
                std::fclose(fp);
        }
        auto base = cur.base_headers;
        // Headers added after prepare() (e.g. Range for chunked
        // downloads) live only in cur.headers; carry them across the
        // redirect or googlevideo answers 200 with the whole file
        // and throttles it. Cookie/UA are recomputed per hop.
        for (const auto& [k, v] : cur.headers) {
            std::string lk = lower(k);
            if (lk != "cookie" && lk != "user-agent" &&
                lk != "accept-language")
                base[k] = v;
        }
        std::optional<std::string> data = cur.data;
        if (resp->status == 303 ||
            ((resp->status == 301 || resp->status == 302) && data)) {
            data.reset();
            for (auto it = base.begin(); it != base.end();) {
                std::string lk = lower(it->first);
                if (lk == "content-type" || lk == "content-length")
                    it = base.erase(it);
                else
                    ++it;
            }
        }
        if (url_host(next_url) != url_host(cur.url)) {
            for (auto it = base.begin(); it != base.end();) {
                if (lower(it->first) == "authorization")
                    it = base.erase(it);
                else
                    ++it;
            }
        }
        cur = prepare_hop(next_url, data, std::move(base),
                          cur.explicit_cookie, opts, jar);
    }
}

// Retry transient failures (network error, 429, 5xx) like yt-dlp's
// default retries; file downloads are not retried (partial state).
std::optional<RawResponse> raw_fetch(const PreparedRequest& p,
                                     const HttpOptions& opts,
                                     std::FILE* file_out,
                                     const std::string& file_path,
                                     const DownloadProgress& progress,
                                     SessionJar* jar = nullptr) {
    int attempts = file_path.empty() && !file_out ? 3 : 1;
    std::optional<RawResponse> resp;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        if (attempt > 0)
            std::this_thread::sleep_for(std::chrono::seconds(attempt));
        resp = raw_fetch_redirects(p, opts, file_out, file_path, progress, jar);
        if (http_debug()) {
            std::fprintf(stderr, "[http] %s %s -> %s%ld (%zu bytes)\n",
                         p.data ? "POST" : "GET", p.url.c_str(),
                         resp ? "" : "network-error ",
                         resp ? resp->status : 0L,
                         resp ? resp->body.size() : size_t(0));
        }
        if (resp && resp->status != 429 && resp->status < 500) break;
    }
    return resp;
}

}  // namespace

std::string default_user_agent() {
    // Same shape yt-dlp sends by default (desktop Chrome).
    return "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 "
           "(KHTML, like Gecko) Chrome/131.0.0.0 Safari/537.36";
}

std::string http_backend_name() {
#ifdef YTDLP_POSIX
    if (load_curl()) return "libcurl (dlopen)";
    return "curl command";
#else
    return "none";
#endif
}

std::string url_encode_component(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}

std::string build_url_with_query(
    const std::string& url, const std::map<std::string, std::string>& query) {
    if (query.empty()) return url;
    std::string base = url, fragment;
    size_t hash = url.find('#');
    if (hash != std::string::npos) {
        base = url.substr(0, hash);
        fragment = url.substr(hash);
    }
    std::string out = base;
    out += (base.find('?') == std::string::npos) ? '?' : '&';
    bool first = true;
    for (const auto& [k, v] : query) {
        if (!first) out += '&';
        first = false;
        out += url_encode_component(k) + "=" + url_encode_component(v);
    }
    return out + fragment;
}

std::string resolve_url(const std::string& base, const std::string& ref) {
    if (ref.empty()) return base;
    if (ref.find("://") != std::string::npos) return ref;
    size_t scheme_end = base.find("://");
    if (scheme_end == std::string::npos) return ref;
    std::string scheme = base.substr(0, scheme_end);
    if (ref.rfind("//", 0) == 0) return scheme + ":" + ref;
    std::string rest = base.substr(scheme_end + 3);
    size_t path_pos = rest.find('/');
    std::string authority = rest.substr(0, path_pos);
    std::string base_path =
        path_pos == std::string::npos ? "/" : rest.substr(path_pos);
    // Strip query/fragment from base path.
    size_t q = base_path.find_first_of("?#");
    if (q != std::string::npos) base_path = base_path.substr(0, q);
    if (ref[0] == '/') return scheme + "://" + authority + ref;
    if (ref[0] == '?' || ref[0] == '#')
        return scheme + "://" + authority + base_path + ref;
    size_t slash = base_path.rfind('/');
    std::string merged = base_path.substr(0, slash + 1) + ref;
    // Dot-segment removal on the path part (keep query intact).
    std::string query;
    size_t mq = merged.find_first_of("?#");
    if (mq != std::string::npos) {
        query = merged.substr(mq);
        merged = merged.substr(0, mq);
    }
    std::vector<std::string> segs;
    size_t pos = 0;
    while (pos <= merged.size()) {
        size_t next = merged.find('/', pos);
        std::string seg = merged.substr(pos, next - pos);
        if (seg == "..") {
            if (!segs.empty()) segs.pop_back();
        } else if (seg != ".") {
            segs.push_back(seg);
        }
        if (next == std::string::npos) break;
        pos = next + 1;
    }
    std::string path;
    for (size_t i = 0; i < segs.size(); ++i) {
        if (i) path += '/';
        path += segs[i];
    }
    if (path.empty() || path[0] != '/') path = "/" + path;
    return scheme + "://" + authority + path + query;
}

struct HttpSession::Impl {
    HttpOptions opts;
    std::shared_ptr<SessionJar> jar;
};

HttpSession::HttpSession(const HttpOptions& opts)
    : impl_(std::make_shared<Impl>()) {
    impl_->opts = opts;
    impl_->jar = std::make_shared<SessionJar>(opts.cookie_jar);
}

std::shared_ptr<YoutubeDLCookieJar> HttpSession::cookie_jar() {
    return impl_->jar->jar;
}

WebpageFetcher HttpSession::fetcher() {
    HttpOptions opts = impl_->opts;
    auto jar = impl_->jar;
    return [opts, jar](const FetchRequest& req) -> std::optional<FetchResult> {
        if (!starts_with_ci(req.url, "http://") &&
            !starts_with_ci(req.url, "https://"))
            return std::nullopt;
        PreparedRequest p = prepare(req, opts, jar.get());
        auto resp = raw_fetch(p, opts, nullptr, "", nullptr, jar.get());
        if (!resp) return std::nullopt;
        if (resp->status >= 400) return std::nullopt;
        return FetchResult{resp->body, resp->final_url};
    };
}

std::optional<std::string> HttpSession::get_bytes(
    const std::string& url,
    const std::map<std::string, std::string>& headers) {
    FetchRequest req;
    req.url = url;
    req.headers = headers;
    PreparedRequest p = prepare(req, impl_->opts, impl_->jar.get());
    HttpOptions o = impl_->opts;
    if (o.timeout_sec == 30) o.timeout_sec = 60;
    auto resp = raw_fetch(p, o, nullptr, "", nullptr, impl_->jar.get());
    if (!resp) return std::nullopt;
    if (resp->status >= 400) return std::nullopt;
    return resp->body;
}

std::optional<std::string> http_get_bytes(
    const std::string& url, const std::map<std::string, std::string>& headers,
    const HttpOptions& opts) {
    return HttpSession(opts).get_bytes(url, headers);
}

std::optional<std::int64_t> HttpSession::download_file(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    const std::string& path, const DownloadProgress& progress) {
    FetchRequest req;
    req.url = url;
    req.headers = headers;
    PreparedRequest p = prepare(req, impl_->opts, impl_->jar.get());
    HttpOptions o = impl_->opts;
    o.timeout_sec = 0;  // downloads may be long; connect timeout stays
    std::optional<RawResponse> resp;
#ifdef YTDLP_POSIX
    if (load_curl()) {
        std::FILE* fp = std::fopen(path.c_str(), "wb");
        if (!fp) return std::nullopt;
        // Chunked Range download (1 MiB chunks, yt-dlp's
        // http_chunk_size idea): googlevideo throttles a single
        // long GET to ~30 KiB/s as measured 2026-12-25, while
        // sequential Range chunks ran ~470 KiB/s. Servers that
        // ignore Range answer 200 with the whole file, which is
        // accepted as-is on the first chunk.
        // YTDLP_CPP_CHUNK_SIZE overrides the chunk size (0 = off).
        std::int64_t chunk = 1 << 20;
        if (const char* env = std::getenv("YTDLP_CPP_CHUNK_SIZE"))
            chunk = std::atoll(env);
        bool has_range = false;
        for (const auto& [k, v] : p.headers) {
            (void)v;
            has_range |= lower(k) == "range";
        }
        if (chunk > 0 && !has_range) {
            // Parallel Range download: googlevideo throttles each
            // connection (~0.5 MiB/s measured), so fetch 1 MiB
            // chunks on several connections at once. The first
            // chunk probes total size via Content-Range; a 200
            // answer means Range was ignored and the whole file
            // already arrived. YTDLP_CPP_PARALLEL overrides the
            // worker count (default 8, 1 = sequential).
            int parallel = 8;
            if (const char* env = std::getenv("YTDLP_CPP_PARALLEL"))
                parallel = std::atoi(env);
            if (parallel < 1) parallel = 1;
            if (parallel > 32) parallel = 32;
            std::atomic<std::int64_t> downloaded{0};
            std::mutex progress_mu;
            auto report = [&](std::int64_t total) {
                if (!progress) return;
                std::lock_guard<std::mutex> lock(progress_mu);
                progress(downloaded.load(), total);
            };
            struct ChunkResult {
                bool ok = false;
                long status = 0;
                std::int64_t written = 0;
                std::int64_t total = -1;
            };
            auto fetch_chunk = [&](std::int64_t offset, std::int64_t size,
                                   std::FILE* cfp) -> ChunkResult {
                ChunkResult r;
                for (int attempt = 0; attempt < 3; ++attempt) {
                    if (attempt > 0)
                        std::this_thread::sleep_for(
                            std::chrono::milliseconds(300 * attempt));
                    std::fflush(cfp);
                    std::fseek(cfp, static_cast<long>(offset), SEEK_SET);
                    PreparedRequest pc = p;
                    pc.headers["Range"] =
                        "bytes=" + std::to_string(offset) + "-" +
                        std::to_string(offset + size - 1);
                    pc.base_headers["Range"] = pc.headers["Range"];
                    std::int64_t seen = 0;
                    DownloadProgress wrapped;
                    if (progress) {
                        wrapped = [&](std::int64_t now, std::int64_t) {
                            if (now > seen) {
                                downloaded += now - seen;
                                seen = now;
                                report(r.total);
                            }
                        };
                    }
                    tls_chunk_download = true;
                    auto resp = raw_fetch(pc, o, cfp, path, wrapped,
                                          impl_->jar.get());
                    tls_chunk_download = false;
                    std::fflush(cfp);
                    std::int64_t written =
                        static_cast<std::int64_t>(std::ftell(cfp)) - offset;
                    if (progress && written > seen) {
                        downloaded += written - seen;
                        seen = written;
                    }
                    if (!resp || resp->status >= 400 || written < 0) {
                        if (resp && resp->status == 416 && offset > 0) {
                            r.ok = true;
                            r.status = 416;
                            r.total = offset;
                            return r;
                        }
                        downloaded -= seen;
                        continue;
                    }
                    r.status = resp->status;
                    r.written = written;
                    if (resp->status == 200) {
                        if (offset != 0) { downloaded -= seen; continue; }
                        r.total = written;
                        r.ok = true;
                        return r;
                    }
                    if (resp->status == 206) {
                        size_t slash = resp->content_range.rfind('/');
                        if (slash != std::string::npos) {
                            std::string t =
                                resp->content_range.substr(slash + 1);
                            if (t != "*") r.total = std::atoll(t.c_str());
                        }
                        if (written == size ||
                            (r.total > 0 && offset + written >= r.total) ||
                            (r.total < 0 && written < size)) {
                            r.ok = true;
                            return r;
                        }
                    }
                    downloaded -= seen;
                }
                return r;
            };
            // Probe with 1 byte to learn the total, then fetch
            // every chunk (including the first) in parallel.
            ChunkResult first = fetch_chunk(0, 1, fp);
            bool failed = !first.ok;
            std::int64_t total = first.total;
            if (!failed && first.status == 206 && total > 1) {
                downloaded = 0;
                std::fflush(fp);
                if (ftruncate(fileno(fp), static_cast<off_t>(total)) != 0)
                    failed = true;
                std::vector<std::int64_t> offsets;
                for (std::int64_t off = 0; off < total; off += chunk)
                    offsets.push_back(off);
                std::atomic<size_t> next{0};
                std::atomic<bool> any_failed{false};
                int workers = std::min<int>(
                    parallel, static_cast<int>(offsets.size()));
                auto worker = [&]() {
                    std::FILE* cfp = std::fopen(path.c_str(), "r+b");
                    if (!cfp) { any_failed = true; return; }
                    for (;;) {
                        size_t i = next.fetch_add(1);
                        if (i >= offsets.size()) break;
                        std::int64_t off = offsets[i];
                        std::int64_t size = std::min(chunk, total - off);
                        if (!fetch_chunk(off, size, cfp).ok)
                            any_failed = true;
                    }
                    std::fclose(cfp);
                };
                if (workers <= 1) {
                    worker();
                } else {
                    std::vector<std::thread> threads;
                    for (int i = 0; i < workers; ++i)
                        threads.emplace_back(worker);
                    for (auto& t : threads) t.join();
                }
                failed = any_failed.load();
            } else if (!failed && first.status == 206 && total < 0) {
                // Unknown total: fall back to sequential chunks.
                std::int64_t offset = 1;
                while (!failed) {
                    ChunkResult r = fetch_chunk(offset, chunk, fp);
                    if (!r.ok) { failed = true; break; }
                    total = r.total;
                    offset += r.written;
                    if (r.written < chunk || r.status == 416) break;
                }
                if (total < 0) total = offset;
            }
            if (failed) resp = std::nullopt;
            else {
                resp = RawResponse{};
                resp->status = 200;
                if (progress && total > 0) progress(total, total);
            }
        } else {
            resp = raw_fetch(p, o, fp, path, progress, impl_->jar.get());
        }
        std::fclose(fp);
    } else {
        resp = raw_fetch(p, o, nullptr, path, progress, impl_->jar.get());
    }
#else
    resp = raw_fetch(p, o, nullptr, path, progress, impl_->jar.get());
#endif
    if (!resp || resp->status >= 400) {
        std::remove(path.c_str());
        return std::nullopt;
    }
    std::int64_t size = -1;
    if (std::FILE* fp = std::fopen(path.c_str(), "rb")) {
        std::fseek(fp, 0, SEEK_END);
        size = static_cast<std::int64_t>(std::ftell(fp));
        std::fclose(fp);
    }
    if (size < 0) {
        std::remove(path.c_str());
        return std::nullopt;
    }
    return size;
}

WebpageFetcher make_http_fetcher(const HttpOptions& opts) {
    return HttpSession(opts).fetcher();
}

std::optional<std::int64_t> http_download_file(
    const std::string& url, const std::map<std::string, std::string>& headers,
    const std::string& path, const HttpOptions& opts,
    const DownloadProgress& progress) {
    return HttpSession(opts).download_file(url, headers, path, progress);
}

}  // namespace ytdlp
