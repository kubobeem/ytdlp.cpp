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
#include <condition_variable>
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
#if defined(_WIN32) || defined(__CYGWIN__)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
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
bool http_debug() {
    static bool on = std::getenv("YTDLP_CPP_HTTP_DEBUG") != nullptr;
    return on;
}

bool file_readable(const std::string& path) {
    if (path.empty()) return false;
    std::FILE* fp = std::fopen(path.c_str(), "rb");
    if (!fp) return false;
    std::fclose(fp);
    return true;
}

// Directory containing the running executable ("" when unknown).
// The Windows zip ships ca-bundle.crt next to the exe and the
// MSYS2 libcurl in it only knows its build-time default
// (/usr/ssl/certs/ca-bundle.crt, which does not exist outside
// MSYS2), so HTTPS verification needs the bundle found relative
// to the exe, not relative to the cwd or PATH.
std::string executable_dir_impl() {
#if defined(_WIN32) || defined(__CYGWIN__)
    std::vector<char> buf(1024);
    for (;;) {
        DWORD n = GetModuleFileNameA(nullptr, buf.data(),
                                     static_cast<DWORD>(buf.size()));
        if (n == 0) return "";
        if (n < buf.size()) {
            std::string path(buf.data(), n);
            for (char& c : path)
                if (c == '\\') c = '/';
            size_t slash = path.rfind('/');
            return slash == std::string::npos ? "" : path.substr(0, slash);
        }
        buf.resize(buf.size() * 2);  // truncated; retry bigger
    }
#elif defined(__APPLE__)
    std::vector<char> buf(1024);
    uint32_t size = static_cast<uint32_t>(buf.size());
    if (_NSGetExecutablePath(buf.data(), &size) != 0) {
        buf.resize(size);
        if (_NSGetExecutablePath(buf.data(), &size) != 0) return "";
    }
    std::string path(buf.data());
    size_t slash = path.rfind('/');
    return slash == std::string::npos ? "" : path.substr(0, slash);
#elif defined(YTDLP_POSIX)
    std::vector<char> buf(1024);
    for (;;) {
        ssize_t n = readlink("/proc/self/exe", buf.data(), buf.size());
        if (n < 0) return "";
        if (static_cast<size_t>(n) < buf.size()) {
            std::string path(buf.data(), static_cast<size_t>(n));
            size_t slash = path.rfind('/');
            return slash == std::string::npos ? "" : path.substr(0, slash);
        }
        buf.resize(buf.size() * 2);
    }
#else
    return "";
#endif
}

// CA bundle to hand libcurl / curl CLI explicitly, or "" to keep
// the backend's built-in default. libcurl itself ignores the
// CURL_CA_BUNDLE / SSL_CERT_FILE environment variables (only the
// curl tool honors the former), so honor them here, in order:
// YTDLP_CPP_CA_BUNDLE, CURL_CA_BUNDLE, SSL_CERT_FILE, then the
// ca-bundle.crt shipped next to the executable (Windows zip).
// A candidate that does not exist is skipped rather than passed
// on, since CAINFO pointing at a missing file fails every
// HTTPS request instead of falling back.
const std::string& ca_bundle_path() {
    static const std::string path = [] {
        std::string found;
        for (const char* var :
             {"YTDLP_CPP_CA_BUNDLE", "CURL_CA_BUNDLE", "SSL_CERT_FILE"}) {
            if (const char* v = std::getenv(var); v && *v && file_readable(v)) {
                found = v;
                break;
            }
        }
        if (found.empty()) {
            std::string dir = executable_dir_impl();
            if (!dir.empty() && file_readable(dir + "/ca-bundle.crt"))
                found = dir + "/ca-bundle.crt";
        }
        if (http_debug())
            std::fprintf(stderr, "[http] CA bundle: %s\n",
                         found.empty() ? "(backend default)"
                                       : found.c_str());
        return found;
    }();
    return path;
}

#ifdef YTDLP_POSIX
// Create a temp file "ytdlp-cpp-<name>-XXXXXX" and return its
// path (empty on failure). /tmp does not exist when the Windows
// zip runs outside MSYS2 (the MSYS runtime maps it under a root
// that is not there) and TMP/TEMP may be unset, so try, in
// order: TMPDIR, TMP, TEMP, /tmp, next to the exe, then the cwd.
// mkstemp is O_EXCL, so even the cwd fallback cannot be
// pre-planted as a symlink.
std::string make_temp_file(const char* name) {
    std::vector<std::string> dirs;
    for (const char* var : {"TMPDIR", "TMP", "TEMP"}) {
        if (const char* v = std::getenv(var); v && *v) dirs.emplace_back(v);
    }
    dirs.emplace_back("/tmp");
    std::string exe_dir = executable_dir_impl();
    if (!exe_dir.empty()) dirs.push_back(exe_dir);
    dirs.emplace_back(".");
    for (std::string dir : dirs) {
        for (char& c : dir)
            if (c == '\\') c = '/';
        while (dir.size() > 1 && dir.back() == '/') dir.pop_back();
        std::string tmpl = dir + "/ytdlp-cpp-" + name + "-XXXXXX";
        std::vector<char> buf(tmpl.begin(), tmpl.end());
        buf.push_back('\0');
        int fd = mkstemp(buf.data());
        if (fd >= 0) {
            close(fd);
            return std::string(buf.data());
        }
    }
    return "";
}
#endif  // YTDLP_POSIX

// 64-bit file positioning: long is 32-bit on Windows, so plain
// fseek/ftell break past 2 GiB there.
#if defined(_WIN32)
inline int file_seek64(std::FILE* fp, std::int64_t off, int whence) {
    return _fseeki64(fp, off, whence);
}
inline std::int64_t file_tell64(std::FILE* fp) { return _ftelli64(fp); }
#else
inline int file_seek64(std::FILE* fp, std::int64_t off, int whence) {
    return fseeko(fp, static_cast<off_t>(off), whence);
}
inline std::int64_t file_tell64(std::FILE* fp) {
    return static_cast<std::int64_t>(ftello(fp));
}
#endif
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
    void* (*share_init)() = nullptr;
    int (*share_setopt)(void*, int, ...) = nullptr;
    int (*share_cleanup)(void*) = nullptr;
    // Shared DNS cache + TLS session cache across every easy handle
    // (extraction and all parallel chunk workers), so 16 workers
    // resolving/connecting to one googlevideo host do one DNS
    // lookup and can resume TLS sessions instead of 16 cold ones.
    void* share = nullptr;
    bool ok() const {
        return easy_init && easy_cleanup && easy_setopt && easy_perform &&
               easy_getinfo && slist_append && slist_free_all;
    }
};

const CurlApi* load_curl() {
    static const CurlApi* api = []() -> const CurlApi* {
        if (std::getenv("YTDLP_CPP_FORCE_CURL_CLI")) return nullptr;
        static CurlApi a;
        static const char* const kNames[] = {
            "libcurl.so.4", "libcurl.so", "libcurl-gnutls.so.4",
            "libcurl.4.dylib", "libcurl.dylib", "msys-curl-4.dll",
            "libcurl-4.dll", "curl.dll"};
        // Bundled copy next to the exe first, by full path. The
        // Windows zip ships msys-curl-4.dll there, but the MSYS2
        // runtime's dlopen only searches LD_LIBRARY_PATH and
        // /usr/bin:/usr/lib -- not the exe directory, not PATH --
        // so outside MSYS2 a bare-name dlopen never finds it and
        // HTTPS silently degraded to the curl-CLI fallback (the
        // packaged-zip smoke test died with no output at all).
        // The exe directory is already trusted for the DLLs the
        // Windows loader pulls in and for ca-bundle.crt.
        std::string dir = executable_dir_impl();
        if (!dir.empty()) {
            for (const char* name : kNames) {
                std::string path = dir + "/" + name;
                if (!file_readable(path)) continue;
                a.handle = dlopen(path.c_str(), RTLD_NOW | RTLD_LOCAL);
                if (a.handle) break;
                if (http_debug()) {
                    const char* err = dlerror();
                    std::fprintf(stderr, "[http] dlopen %s failed: %s\n",
                                 path.c_str(),
                                 err ? err : "(no dlerror)");
                }
            }
        }
        if (!a.handle) {
            for (const char* name : kNames) {
                a.handle = dlopen(name, RTLD_NOW | RTLD_LOCAL);
                if (a.handle) break;
            }
        }
        if (http_debug())
            std::fprintf(stderr, "[http] libcurl dlopen: %s\n",
                         a.handle ? "ok" : "not found (curl CLI fallback)");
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
        a.share_init = reinterpret_cast<decltype(a.share_init)>(sym("curl_share_init"));
        a.share_setopt = reinterpret_cast<decltype(a.share_setopt)>(sym("curl_share_setopt"));
        a.share_cleanup = reinterpret_cast<decltype(a.share_cleanup)>(sym("curl_share_cleanup"));
        if (!a.ok()) return nullptr;
        if (a.global_init) a.global_init(3 /* CURL_GLOBAL_ALL */);
        if (a.share_init && a.share_setopt) {
            // CURLSHOPT_* / CURL_LOCK_DATA_* (stable ABI).
            static std::mutex share_mu[8];
            auto lock_fn = [](void*, int data, int, void*) {
                if (data >= 0 && data < 8) share_mu[data].lock();
            };
            auto unlock_fn = [](void*, int data, void*) {
                if (data >= 0 && data < 8) share_mu[data].unlock();
            };
            a.share = a.share_init();
            if (a.share) {
                a.share_setopt(a.share, 3 /* LOCKFUNC */,
                               reinterpret_cast<void*>(+lock_fn));
                a.share_setopt(a.share, 4 /* UNLOCKFUNC */,
                               reinterpret_cast<void*>(+unlock_fn));
                a.share_setopt(a.share, 1 /* SHARE */, 3 /* DNS */);
                a.share_setopt(a.share, 1 /* SHARE */, 4 /* SSL_SESSION */);
            }
        }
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
constexpr int kOptHttpVersion = 84;
constexpr int kOptShare = 10100;
constexpr int kOptCaInfo = 10065;  // CURLOPT_CAINFO
constexpr int kOptTcpFastOpen = 244;
constexpr long kHttpVersion2Tls = 4;  // CURL_HTTP_VERSION_2TLS
constexpr int kInfoResponseCode = 0x200002;   // CURLINFO_RESPONSE_CODE
constexpr int kInfoEffectiveUrl = 0x100001;   // CURLINFO_EFFECTIVE_URL

struct StringSink {
    std::string* out = nullptr;
    std::atomic<bool>* abort_flag = nullptr;  // hedging loser cancel
};
size_t write_to_string(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* sink = static_cast<StringSink*>(userdata);
    if (sink->abort_flag && sink->abort_flag->load()) return 0;
    sink->out->append(ptr, size * nmemb);
    return size * nmemb;
}
struct FileSink {
    std::FILE* fp = nullptr;
    bool failed = false;
    std::atomic<bool>* abort_flag = nullptr;
};
size_t write_to_file(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* sink = static_cast<FileSink*>(userdata);
    if (sink->abort_flag && sink->abort_flag->load()) return 0;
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
    std::atomic<bool>* abort_flag = nullptr;
};
int xfer_progress(void* userdata, std::int64_t dltotal, std::int64_t dlnow,
                  std::int64_t, std::int64_t) {
    auto* ctx = static_cast<ProgressCtx*>(userdata);
    // Returning nonzero aborts the transfer; libcurl calls this
    // about once a second even when no data is flowing, which is
    // what lets a hedged chunk's losing connection be dropped.
    if (ctx->abort_flag && ctx->abort_flag->load()) return 1;
    if (ctx->cb) ctx->cb(dlnow, dltotal > 0 ? dltotal : -1);
    return 0;
}

std::optional<RawResponse> curl_fetch(const CurlApi& api, const PreparedRequest& p,
                                      const HttpOptions& opts,
                                      std::FILE* file_out,
                                      const DownloadProgress& progress,
                                      std::atomic<bool>* abort_flag = nullptr) {
    // Reuse one easy handle per thread: keeps the connection (and
    // TLS session) alive across chunks/requests to the same host.
    // RAII so the handle (and its pooled connections) is cleaned
    // up when a download worker thread exits, not leaked.
    struct TlsCurl {
        void* handle = nullptr;
        const CurlApi* api = nullptr;
        ~TlsCurl() {
            if (handle && api && api->easy_cleanup)
                api->easy_cleanup(handle);
        }
    };
    thread_local TlsCurl tls_curl;
    if (!tls_curl.handle) {
        tls_curl.handle = api.easy_init();
        tls_curl.api = &api;
    }
    void* curl = tls_curl.handle;
    if (!curl) return std::nullopt;
    if (api.easy_reset) api.easy_reset(curl);
    struct Guard {
        const CurlApi& api; void* slist = nullptr;
        ~Guard() { if (slist) api.slist_free_all(slist); }
    } guard{api};

    RawResponse resp;
    FileSink sink{file_out, false, abort_flag};
    StringSink ssink{&resp.body, abort_flag};
    ProgressCtx pctx{progress, abort_flag};

    api.easy_setopt(curl, kOptUrl, p.url.c_str());
    // Explicit CA bundle (env override or ca-bundle.crt next to
    // the exe): the MSYS2 libcurl in the Windows zip defaults to
    // /usr/ssl/certs/ca-bundle.crt, which is absent outside
    // MSYS2 and made every HTTPS request fail verification.
    // easy_reset above clears it, so set it on every request.
    if (!ca_bundle_path().empty())
        api.easy_setopt(curl, kOptCaInfo, ca_bundle_path().c_str());
    api.easy_setopt(curl, kOptFollowLocation, 0L);  // manual: per-hop cookies
    api.easy_setopt(curl, kOptMaxRedirs, opts.max_redirects);
    api.easy_setopt(curl, kOptNoSignal, 1L);
    api.easy_setopt(curl, kOptAcceptEncoding,
                    file_out ? "identity" : "");  // media: no gzip
    api.easy_setopt(curl, kOptBufferSize, 262144L);
    api.easy_setopt(curl, kOptTcpNoDelay, 1L);
    // HTTP/2 over TLS when libcurl was built with nghttp2 (the
    // setopt simply fails and HTTP/1.1 is used otherwise; the
    // result is checked only for the debug log). Header
    // compression + one less round-trip on the extraction POST.
    // YTDLP_CPP_NO_HTTP2=1 disables it.
    if (opts.allow_http2 && !std::getenv("YTDLP_CPP_NO_HTTP2")) {
        int rc2 = api.easy_setopt(curl, kOptHttpVersion, kHttpVersion2Tls);
        if (rc2 != 0 && http_debug())
            std::fprintf(stderr, "[http] HTTP/2 setopt failed rc=%d\n", rc2);
    }
    api.easy_setopt(curl, kOptTcpFastOpen, 1L);
    if (api.share) api.easy_setopt(curl, kOptShare, api.share);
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
        api.easy_setopt(curl, kOptWriteData, static_cast<void*>(&ssink));
    }
    api.easy_setopt(curl, kOptHeaderFunction,
                    reinterpret_cast<void*>(&collect_headers));
    api.easy_setopt(curl, kOptHeaderData, static_cast<void*>(&resp));
    if (progress || abort_flag) {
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
    std::string meta_path = body_path;
    if (body_path.empty()) {
        meta_path = make_temp_file("body");
        if (meta_path.empty()) return std::nullopt;
    }
    auto cleanup_temps = [&] {
        if (body_path.empty()) std::remove(meta_path.c_str());
    };
    int out_pipe[2];
    int in_pipe[2] = {-1, -1};
    if (pipe(out_pipe) != 0) { cleanup_temps(); return std::nullopt; }
    if (p.data && pipe(in_pipe) != 0) {
        close(out_pipe[0]); close(out_pipe[1]);
        cleanup_temps();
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
    std::string hdr_path = make_temp_file("hdr");
    if (hdr_path.empty()) {
        close(out_pipe[0]); close(out_pipe[1]);
        if (in_pipe[0] >= 0) { close(in_pipe[0]); close(in_pipe[1]); }
        cleanup_temps();
        return std::nullopt;
    }
    args.back() = hdr_path;
    // Same explicit CA bundle as the libcurl path: a curl found
    // next to the exe (or an MSYS2 curl) may default to a bundle
    // path that does not exist outside its install tree.
    if (!ca_bundle_path().empty()) {
        args.push_back("--cacert");
        args.push_back(ca_bundle_path());
    }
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
    if (pid < 0) {
        close(out_pipe[0]); close(out_pipe[1]);
        if (in_pipe[0] >= 0) { close(in_pipe[0]); close(in_pipe[1]); }
        std::remove(hdr_path.c_str());
        cleanup_temps();
        return std::nullopt;
    }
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
struct ChunkDownloadGuard {
    bool prev;
    explicit ChunkDownloadGuard(bool on) : prev(tls_chunk_download) {
        tls_chunk_download = on;
    }
    ~ChunkDownloadGuard() { tls_chunk_download = prev; }
};

std::optional<RawResponse> raw_fetch_once(const PreparedRequest& p,
                                          const HttpOptions& opts,
                                          std::FILE* file_out,
                                          const std::string& file_path,
                                          const DownloadProgress& progress,
                                          std::atomic<bool>* abort_flag = nullptr) {
#ifdef YTDLP_POSIX
    if (const CurlApi* api = load_curl())
        return curl_fetch(*api, p, opts, file_out, progress, abort_flag);
    return curl_cli_fetch(p, opts, file_path, progress != nullptr);
#else
    (void)p; (void)opts; (void)file_out; (void)file_path; (void)progress;
    (void)abort_flag;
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
    SessionJar* jar, std::atomic<bool>* abort_flag = nullptr) {
    PreparedRequest cur = p;
    std::int64_t file_start = -1;
    if (file_out) file_start = file_tell64(file_out);
    for (long hop = 0;; ++hop) {
        auto resp = raw_fetch_once(cur, opts, file_out, file_path, progress,
                                   abort_flag);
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
            file_seek64(file_out, file_start, SEEK_SET);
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
                                     SessionJar* jar = nullptr,
                                     std::atomic<bool>* abort_flag = nullptr) {
    int attempts = file_path.empty() && !file_out ? opts.retries : 1;
    if (attempts < 1) attempts = 1;
    std::optional<RawResponse> resp;
    for (int attempt = 0; attempt < attempts; ++attempt) {
        if (attempt > 0)
            std::this_thread::sleep_for(std::chrono::seconds(attempt));
        resp = raw_fetch_redirects(p, opts, file_out, file_path, progress, jar,
                                   abort_flag);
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

std::string executable_dir() { return executable_dir_impl(); }

ParallelDownloadPlan parallel_download_plan(std::int64_t total,
                                            std::int64_t chunk_override,
                                            int parallel_override) {
    // Measured 2026-12-25 (dQw4w9WgXcQ, googlevideo, download-only
    // sweeps, median of 5 interleaved runs): the 3.3 MiB audio
    // format was fastest and tightest at 512 KiB x 8 (2.27s vs
    // 2.37s at 1 MiB x 8, 2.56s at 256 KiB x 16, 3.49s at
    // 128 KiB x 32); the 8 MiB video format preferred 1 MiB x 8
    // (2.63s vs 5.02s at 512 KiB x 8). Smaller chunks lose to
    // per-request overhead, more workers to aggregate throttling.
    // So only small files shrink the chunk (more chunks than
    // workers = load balancing against a throttled straggler).
    ParallelDownloadPlan plan{1 << 20, 8};
    if (total > 0 && total <= 4 * (1 << 20)) plan = {512 << 10, 8};
    if (chunk_override > 0) plan.chunk_size = chunk_override;
    if (parallel_override > 0) plan.parallel = parallel_override;
    if (plan.chunk_size < 16 << 10) plan.chunk_size = 16 << 10;
    if (plan.parallel < 1) plan.parallel = 1;
    if (plan.parallel > 32) plan.parallel = 32;
    // Never spawn more workers than there are chunks.
    if (total > 0) {
        std::int64_t chunks = (total + plan.chunk_size - 1) / plan.chunk_size;
        if (plan.parallel > chunks) plan.parallel = static_cast<int>(chunks);
        if (plan.parallel < 1) plan.parallel = 1;
    }
    return plan;
}

OrderedChunkAssembler::OrderedChunkAssembler(std::int64_t /*chunk_size*/,
                                             std::int64_t total)
    : total_(total) {}

void OrderedChunkAssembler::set_total(std::int64_t total) {
    if (total > 0) total_ = total;
}

std::vector<std::string> OrderedChunkAssembler::push(std::int64_t offset,
                                                     std::string data) {
    std::vector<std::string> ready;
    if (data.empty() || offset < next_) return ready;
    pending_.emplace(offset, std::move(data));
    for (;;) {
        auto it = pending_.find(next_);
        if (it == pending_.end()) break;
        next_ += static_cast<std::int64_t>(it->second.size());
        ready.push_back(std::move(it->second));
        pending_.erase(it);
    }
    return ready;
}

bool OrderedChunkAssembler::complete() const {
    return total_ > 0 && next_ >= total_;
}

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

namespace {

// Parallel Range download core shared by download_file (chunks
// written at offsets into a pre-sized file) and download_stream
// (chunks reassembled in order and handed to a sink, e.g. an
// ffmpeg pipe, while later chunks are still in flight).
//
// No probe round-trip: with an expected_size hint the chunk plan
// and file size are known up front; without one the first
// `parallel` chunks start speculatively and the total is learned
// from Content-Range. A wrong hint is reconciled after the join
// (missing tail fetched, extra bytes truncated). Servers that
// ignore Range (200 instead of 206) fall back to a plain GET.
struct ChunkedDownload {
    PreparedRequest p;
    HttpOptions opts;
    std::shared_ptr<SessionJar> jar;
    std::string path;      // file mode when non-empty
    DownloadSink sink;     // stream mode when set
    DownloadProgress progress;
    std::int64_t expected_size = -1;

    // Shared with detached hedge-loser threads, which may outlive
    // this struct (they are aborted but not joined; see the race
    // in fetch_chunk). Anything a loser can touch must be behind
    // a shared_ptr captured by value, never a member reference.
    std::shared_ptr<std::atomic<std::int64_t>> verified_total =
        std::make_shared<std::atomic<std::int64_t>>(-1);
    std::shared_ptr<std::atomic<std::int64_t>> downloaded =
        std::make_shared<std::atomic<std::int64_t>>(0);
    std::shared_ptr<std::mutex> progress_mu = std::make_shared<std::mutex>();
    std::shared_ptr<std::atomic<int>> hedge_inflight =
        std::make_shared<std::atomic<int>>(0);

    std::atomic<bool> failed{false};
    std::atomic<bool> range_ignored{false};
    std::atomic<bool> sink_failed{false};
    std::atomic<std::int64_t> whole_file_bytes{-1};  // 200 at offset 0
    std::atomic<bool> wrote_beyond_zero{false};      // 200 at offset > 0
    std::atomic<std::int64_t> min_beyond_offset{-1}; // first 416 offset
    std::atomic<std::int64_t> covered_end{0};

    std::mutex mu;
    std::condition_variable cv;
    std::optional<OrderedChunkAssembler> assembler;  // stream mode
    // Stream delivery runs on its own thread: a slow sink (mp3
    // encoding) must not block chunk workers, or connections sit
    // idle and googlevideo throttling gets worse. The queue is
    // bounded (backpressure past 32 MiB) so a huge file cannot
    // buffer entirely in memory.
    std::vector<std::string> deliver_queue;
    std::int64_t queued_bytes = 0;
    bool deliver_done = false;
    std::thread deliver_thread;
    std::int64_t chunk = 1 << 20;
    int parallel = 8;

    // Hedging (speculative re-request of a slow chunk on a fresh
    // connection; first finisher wins). googlevideo throttles
    // individual connections at random, so one chunk can take
    // ~8s while its siblings took ~0.4s; re-asking the same
    // Range on a new connection usually lands on an unthrottled
    // connection and cuts that tail. hedge_ms: -1 = adaptive
    // (2x the median unhedged chunk time, clamped 0.7-1.5s,
    // 0.7s before any sample), 0 = off, >0 = fixed delay.
    // Defaults measured 2026-12-25 (m4a, interleaved sweeps):
    // 700ms delay / 8 concurrent hedges / 5 racers per chunk
    // gave median 2.65s vs 7.47s hedging-off; capping hedges
    // at 2 was far worse (median ~7s), 256 KiB chunks worse.
    // Env: YTDLP_CPP_HEDGE_MS, YTDLP_CPP_HEDGE_MAX (concurrent
    // hedge connections), YTDLP_CPP_HEDGE_RACERS.
    long hedge_ms = -1;
    int hedge_max = 8;
    int hedge_racers = 5;  // max attempts per chunk incl. primary
    std::mutex stats_mu;
    std::vector<double> chunk_secs;  // unhedged chunk durations

    std::int64_t report_total() const {
        std::int64_t t = verified_total->load();
        return t > 0 ? t : expected_size;
    }
    void report() {
        if (!progress) return;
        std::lock_guard<std::mutex> lock(*progress_mu);
        progress(downloaded->load(), report_total());
    }
    void learn_total(std::int64_t total) {
        if (total <= 0) return;
        std::int64_t prev = verified_total->exchange(total);
        if (prev != total) {
            std::lock_guard<std::mutex> lock(mu);
            if (assembler) assembler->set_total(total);
            cv.notify_all();
        }
    }
    std::chrono::milliseconds hedge_delay() {
        if (hedge_ms > 0) return std::chrono::milliseconds(hedge_ms);
        std::lock_guard<std::mutex> lock(stats_mu);
        if (chunk_secs.empty()) return std::chrono::milliseconds(700);
        std::vector<double> sorted = chunk_secs;
        std::sort(sorted.begin(), sorted.end());
        double median = sorted[sorted.size() / 2];
        long ms = static_cast<long>(2.0 * median * 1000.0);
        if (ms < 700) ms = 700;
        if (ms > 1500) ms = 1500;
        return std::chrono::milliseconds(ms);
    }
    void record_chunk_time(double secs, bool hedged) {
        if (hedged || secs <= 0) return;
        std::lock_guard<std::mutex> lock(stats_mu);
        if (chunk_secs.size() < 256) chunk_secs.push_back(secs);
    }

    struct ChunkResult {
        bool ok = false;
        long status = 0;
        std::int64_t written = 0;
        std::int64_t total = -1;
        bool beyond_eof = false;
        bool range_ignored = false;
        bool aborted = false;  // hedge loser, result discarded
        bool hedged = false;   // a duplicate request was launched
    };

    // Side effects of a finished chunk, applied by the worker
    // that owns the chunk (never by a hedge racer thread, whose
    // result may be discarded).
    void apply_result(const ChunkResult& r, std::int64_t offset) {
        if (r.beyond_eof) {
            std::int64_t cur = min_beyond_offset.load();
            while (cur < 0 || offset < cur) {
                if (min_beyond_offset.compare_exchange_weak(cur, offset))
                    break;
            }
        }
        if (r.range_ignored) {
            if (offset == 0) whole_file_bytes = r.written;
            else wrote_beyond_zero = true;
        }
    }

    struct ChunkFetchCtx {
        PreparedRequest p;
        HttpOptions opts;
        std::shared_ptr<SessionJar> jar;
        std::string path;
    };

    // Fetch one chunk with retries; file mode writes into cfp at
    // offset, otherwise the bytes land in *mem. on_bytes(upto)
    // reports progress within the chunk. Static + by-value ctx
    // so a hedge racer thread can run it detached.
    static ChunkResult fetch_chunk_attempts(
        const ChunkFetchCtx& ctx, std::int64_t offset, std::int64_t size,
        std::FILE* cfp, std::string* mem, std::atomic<bool>* abort_flag,
        const std::function<void(std::int64_t)>& on_bytes) {
        ChunkResult r;
        for (int attempt = 0; attempt < 3; ++attempt) {
            if (abort_flag && abort_flag->load()) {
                r.aborted = true;
                return r;
            }
            if (attempt > 0) {
                // Interruptible backoff: a hedge loser must not
                // sit out the sleep before noticing the abort.
                for (int i = 0; i < 30 * attempt; ++i) {
                    if (abort_flag && abort_flag->load()) {
                        r.aborted = true;
                        return r;
                    }
                    std::this_thread::sleep_for(
                        std::chrono::milliseconds(10));
                }
            }
            if (cfp) {
                std::fflush(cfp);
                file_seek64(cfp, offset, SEEK_SET);
            }
            PreparedRequest pc = ctx.p;
            pc.headers["Range"] = "bytes=" + std::to_string(offset) + "-" +
                                  std::to_string(offset + size - 1);
            pc.base_headers["Range"] = pc.headers["Range"];
            DownloadProgress wrapped;
            if (on_bytes) {
                wrapped = [&](std::int64_t now, std::int64_t) {
                    on_bytes(std::min(now, size));
                };
            }
            std::optional<RawResponse> resp;
            {
                ChunkDownloadGuard guard(cfp != nullptr);
                resp = cfp ? raw_fetch(pc, ctx.opts, cfp, ctx.path, wrapped,
                                       ctx.jar.get(), abort_flag)
                           : raw_fetch(pc, ctx.opts, nullptr, "", wrapped,
                                       ctx.jar.get(), abort_flag);
            }
            if (abort_flag && abort_flag->load()) {
                r.aborted = true;
                return r;
            }
            std::int64_t written = 0;
            if (cfp) {
                std::fflush(cfp);
                written = file_tell64(cfp) - offset;
            } else if (resp) {
                written = static_cast<std::int64_t>(resp->body.size());
            }
            if (on_bytes && written > 0)
                on_bytes(std::min(written, size));
            if (!resp || resp->status >= 400 || written < 0) {
                if (resp && resp->status == 416 && offset > 0) {
                    r.ok = true;
                    r.status = 416;
                    r.beyond_eof = true;
                    return r;
                }
                continue;
            }
            r.status = resp->status;
            r.written = written;
            if (resp->status == 200) {
                // Range ignored: the whole file arrived (or is
                // arriving on sibling chunks). Caller reconciles.
                r.ok = true;
                r.range_ignored = true;
                if (offset == 0) {
                    r.total = written;
                    if (mem) *mem = std::move(resp->body);
                }
                return r;
            }
            if (resp->status == 206) {
                size_t slash = resp->content_range.rfind('/');
                if (slash != std::string::npos) {
                    std::string t = resp->content_range.substr(slash + 1);
                    if (t != "*") r.total = std::atoll(t.c_str());
                }
                if (written == size ||
                    (r.total > 0 && offset + written >= r.total) ||
                    (r.total < 0 && written < size)) {
                    r.ok = true;
                    if (mem) *mem = std::move(resp->body);
                    return r;
                }
            }
        }
        return r;
    }

    // Fetch one chunk, hedging if it runs long. tail_phase()
    // reports whether every chunk has been claimed (a straggler
    // only blocks completion then; before that, hedging would
    // just add connections competing for the aggregate quota,
    // so it waits for the tail or 4x the delay, whichever first).
    ChunkResult fetch_chunk(std::int64_t offset, std::int64_t size,
                            std::FILE* cfp, std::string* mem,
                            const std::function<bool()>& tail_phase) {
        auto t0 = std::chrono::steady_clock::now();
        ChunkFetchCtx ctx{p, opts, jar, path};
        // Hedging racers fetch into memory and only the winner's
        // bytes are written/delivered, so there is never a write
        // race on the file or a duplicate push into the assembler.
        // That needs the total known up front (a Range-ignoring
        // server would otherwise buffer the whole file), a chunk
        // big enough to be worth duplicating, and a bounded size.
        bool eligible = hedge_ms != 0 && hedge_max > 0 &&
                        size >= (64 << 10) && size <= (8 << 20) &&
                        (expected_size > 0 || verified_total->load() > 0) &&
                        !failed.load() && !range_ignored.load();
        if (!eligible) {
            // Progress bytes are counted once per chunk across
            // retries: a re-fetched range must not double-count.
            std::int64_t counted = 0;
            auto on_bytes = [&](std::int64_t upto) {
                if (upto > counted) {
                    downloaded->fetch_add(upto - counted);
                    counted = upto;
                    report();
                }
            };
            ChunkResult r = fetch_chunk_attempts(
                ctx, offset, size, cfp, mem, nullptr,
                progress ? std::function<void(std::int64_t)>(on_bytes)
                         : nullptr);
            apply_result(r, offset);
            if (r.ok)
                record_chunk_time(
                    std::chrono::duration<double>(
                        std::chrono::steady_clock::now() - t0)
                        .count(),
                    false);
            return r;
        }

        struct RaceState {
            std::mutex mu;
            std::condition_variable cv;
            bool decided = false;      // winner chosen (progress_mu)
            bool have_result = false;
            int launched = 0;
            int finished = 0;
            ChunkResult result;
            std::string mem;
            std::int64_t counted = 0;  // progress_mu
            std::vector<std::shared_ptr<std::atomic<bool>>> aborts;
        };
        auto st = std::make_shared<RaceState>();
        auto downloaded_sh = downloaded;
        auto verified_sh = verified_total;
        auto progress_mu_sh = progress_mu;
        auto hedge_inflight_sh = hedge_inflight;
        DownloadProgress outer = progress;
        std::int64_t expected = expected_size;
        auto delay = hedge_delay();

        auto launch = [&](bool is_hedge) {
            auto abort_flag =
                std::make_shared<std::atomic<bool>>(false);
            {
                std::lock_guard<std::mutex> lock(st->mu);
                st->aborts.push_back(abort_flag);
                st->launched++;
            }
            if (is_hedge) hedge_inflight_sh->fetch_add(1);
            if (http_debug())
                std::fprintf(stderr,
                             "[http] hedge %s offset=%lld size=%lld\n",
                             is_hedge ? "launch" : "primary",
                             static_cast<long long>(offset),
                             static_cast<long long>(size));
            // Detached: the loser is aborted, not joined, so a
            // stalled connection cannot add its abort latency
            // (~1s progress-callback cadence) to the tail.
            // Everything captured is by value / shared_ptr.
            std::thread([=]() {
                std::string local_mem;
                auto on_bytes = [=](std::int64_t upto) {
                    if (!outer) return;
                    std::lock_guard<std::mutex> pg(*progress_mu_sh);
                    {
                        std::lock_guard<std::mutex> lock(st->mu);
                        if (st->decided || upto <= st->counted) return;
                        downloaded_sh->fetch_add(upto - st->counted);
                        st->counted = upto;
                    }
                    std::int64_t vt = verified_sh->load();
                    outer(downloaded_sh->load(), vt > 0 ? vt : expected);
                };
                ChunkResult r = fetch_chunk_attempts(
                    ctx, offset, size, nullptr, &local_mem,
                    abort_flag.get(),
                    outer ? std::function<void(std::int64_t)>(on_bytes)
                          : nullptr);
                if (is_hedge) hedge_inflight_sh->fetch_sub(1);
                // Lock order progress_mu -> st->mu (as on_bytes):
                // setting decided under progress_mu guarantees no
                // progress call after the winner is chosen, so a
                // detached loser can never touch the caller's
                // progress closure after download returns.
                std::lock_guard<std::mutex> pg(*progress_mu_sh);
                std::lock_guard<std::mutex> lock(st->mu);
                st->finished++;
                if (r.ok && !st->have_result) {
                    st->have_result = true;
                    st->decided = true;
                    st->result = r;
                    st->mem = std::move(local_mem);
                    for (auto& a : st->aborts)
                        if (a != abort_flag) a->store(true);
                } else if (!r.ok && !r.aborted && !st->have_result) {
                    st->result = r;  // last failure, if all fail
                }
                st->cv.notify_all();
            }).detach();
        };

        launch(false);
        auto next_hedge_at = t0 + delay;
        ChunkResult result;
        std::string winner_mem;
        int launched = 1;
        for (;;) {
            std::unique_lock<std::mutex> lock(st->mu);
            st->cv.wait_for(lock, std::chrono::milliseconds(50));
            if (st->have_result) {
                result = st->result;
                winner_mem = std::move(st->mem);
                launched = st->launched;
                break;
            }
            bool all_failed = st->finished >= st->launched;
            if (all_failed && st->launched >= hedge_racers) {
                result = st->result;
                launched = st->launched;
                break;
            }
            auto now = std::chrono::steady_clock::now();
            bool want_hedge =
                st->launched < hedge_racers && !failed.load() &&
                !range_ignored.load() &&
                (all_failed ||
                 (now >= next_hedge_at &&
                  (tail_phase() || now >= t0 + delay * 4)));
            if (want_hedge &&
                hedge_inflight_sh->load() < hedge_max) {
                lock.unlock();
                launch(true);
                next_hedge_at = now + delay;
            }
        }
        result.hedged = launched > 1;
        if (result.ok) {
            if (cfp) {
                // Winner-only write at the chunk offset.
                std::fflush(cfp);
                file_seek64(cfp, offset, SEEK_SET);
                if (!winner_mem.empty() &&
                    std::fwrite(winner_mem.data(), 1, winner_mem.size(),
                                cfp) != winner_mem.size()) {
                    result.ok = false;
                }
                std::fflush(cfp);
            } else if (mem) {
                *mem = std::move(winner_mem);
            }
            apply_result(result, offset);
            record_chunk_time(
                std::chrono::duration<double>(
                    std::chrono::steady_clock::now() - t0)
                    .count(),
                result.hedged);
        }
        return result;
    }

    // Queue one finished chunk for in-order delivery to the sink.
    void deliver(std::int64_t offset, std::string data) {
        std::unique_lock<std::mutex> lock(mu);
        cv.wait(lock, [&] {
            return sink_failed.load() || queued_bytes < (32 << 20);
        });
        if (sink_failed) return;
        for (auto& piece : assembler->push(offset, std::move(data))) {
            queued_bytes += static_cast<std::int64_t>(piece.size());
            deliver_queue.push_back(std::move(piece));
        }
        cv.notify_all();
    }

    void start_deliver_thread() {
        if (!sink) return;
        deliver_thread = std::thread([this] {
            for (;;) {
                std::string piece;
                {
                    std::unique_lock<std::mutex> lock(mu);
                    cv.wait(lock, [&] {
                        return deliver_done || !deliver_queue.empty();
                    });
                    if (deliver_queue.empty()) return;
                    piece = std::move(deliver_queue.front());
                    deliver_queue.erase(deliver_queue.begin());
                    queued_bytes -=
                        static_cast<std::int64_t>(piece.size());
                    cv.notify_all();
                }
                if (!sink(piece.data(), piece.size())) {
                    sink_failed = true;
                    std::lock_guard<std::mutex> lock(mu);
                    cv.notify_all();
                    return;
                }
            }
        });
    }

    void finish_deliver_thread() {
        if (!deliver_thread.joinable()) return;
        {
            std::lock_guard<std::mutex> lock(mu);
            deliver_done = true;
            cv.notify_all();
        }
        deliver_thread.join();
    }

    // Fetch chunks covering [begin, end); end < 0 = unknown total,
    // speculative first wave then learn from Content-Range.
    void run_workers(std::int64_t begin, std::int64_t end) {
        std::atomic<std::int64_t> next_index{0};
        std::atomic<int> inflight{0};
        auto worker = [&]() {
            std::FILE* cfp = nullptr;
            if (!path.empty()) {
                cfp = std::fopen(path.c_str(), "r+b");
                if (!cfp) {
                    failed = true;
                    std::lock_guard<std::mutex> lock(mu);
                    cv.notify_all();
                    return;
                }
            }
            for (;;) {
                if (failed || sink_failed || range_ignored) break;
                std::int64_t i = next_index.fetch_add(1);
                std::int64_t offset = begin + i * chunk;
                std::int64_t stop = end;
                if (stop < 0) {
                    // Unknown total: only the first `parallel`
                    // chunks are speculative; the rest wait until
                    // a Content-Range (or a short/416 chunk) tells
                    // us the size, or the wave drains.
                    std::unique_lock<std::mutex> lock(mu);
                    cv.wait(lock, [&] {
                        return failed.load() || sink_failed.load() ||
                               range_ignored.load() ||
                               verified_total->load() > 0 ||
                               i < parallel || inflight.load() == 0;
                    });
                    stop = verified_total->load();
                }
                if (failed || sink_failed || range_ignored) break;
                std::int64_t verified = verified_total->load();
                if (verified > 0 && (stop < 0 || verified < stop))
                    stop = verified;
                if (stop > 0 && offset >= stop) break;
                std::int64_t beyond = min_beyond_offset.load();
                if (beyond > 0 && offset >= beyond) break;
                std::int64_t size = chunk;
                if (stop > 0) size = std::min(chunk, stop - offset);
                inflight.fetch_add(1);
                std::string mem;
                auto tail_phase = [&]() {
                    std::int64_t stop_at = end;
                    std::int64_t vt = verified_total->load();
                    if (vt > 0 && (stop_at < 0 || vt < stop_at))
                        stop_at = vt;
                    return stop_at > 0 &&
                           begin + next_index.load() * chunk >= stop_at;
                };
                ChunkResult r = fetch_chunk(offset, size, cfp,
                                            sink ? &mem : nullptr,
                                            tail_phase);
                inflight.fetch_sub(1);
                if (r.total > 0) learn_total(r.total);
                if (r.range_ignored) {
                    range_ignored = true;
                    if (sink && offset == 0 && !mem.empty())
                        deliver(0, std::move(mem));
                    std::lock_guard<std::mutex> lock(mu);
                    cv.notify_all();
                    break;
                }
                if (!r.ok) {
                    failed = true;
                    std::lock_guard<std::mutex> lock(mu);
                    cv.notify_all();
                    break;
                }
                if (!r.beyond_eof) {
                    std::int64_t end_covered = offset + r.written;
                    std::int64_t cur = covered_end.load();
                    while (end_covered > cur &&
                           !covered_end.compare_exchange_weak(cur, end_covered)) {
                    }
                    if (r.written < size && verified_total->load() < 0 &&
                        r.status == 206)
                        learn_total(offset + r.written);
                    if (sink && !mem.empty()) deliver(offset, std::move(mem));
                }
                // Exact-multiple file with no Content-Range total:
                // a 416 at the first uncovered offset pins the size.
                beyond = min_beyond_offset.load();
                if (beyond > 0 && covered_end.load() >= beyond)
                    learn_total(beyond);
                {
                    std::lock_guard<std::mutex> lock(mu);
                    cv.notify_all();
                }
            }
            if (cfp) std::fclose(cfp);
        };
        if (parallel <= 1) {
            worker();
        } else {
            std::vector<std::thread> threads;
            for (int i = 0; i < parallel; ++i) threads.emplace_back(worker);
            for (auto& t : threads) t.join();
        }
    }

    // Plain single GET (Range ignored / chunking disabled).
    std::optional<std::int64_t> plain_get() {
        if (!path.empty()) {
            std::FILE* fp = std::fopen(path.c_str(), "wb");
            if (!fp) return std::nullopt;
            auto resp = raw_fetch(p, opts, fp, path, progress, jar.get());
            std::fclose(fp);
            if (!resp || resp->status >= 400) return std::nullopt;
            std::int64_t size = -1;
            if (std::FILE* in = std::fopen(path.c_str(), "rb")) {
                file_seek64(in, 0, SEEK_END);
                size = file_tell64(in);
                std::fclose(in);
            }
            return size >= 0 ? std::optional<std::int64_t>(size)
                             : std::nullopt;
        }
#ifdef YTDLP_POSIX
        // Stream: go through a temp file so redirects/retries keep
        // the file semantics, then feed the sink.
        std::string tmp = make_temp_file("stream");
        if (tmp.empty()) return std::nullopt;
        std::string saved_path = path;
        path = tmp;
        auto size = plain_get();
        path = saved_path;
        if (!size) {
            std::remove(tmp.c_str());
            return std::nullopt;
        }
        std::FILE* in = std::fopen(tmp.c_str(), "rb");
        if (!in) {
            std::remove(tmp.c_str());
            return std::nullopt;
        }
        char block[262144];
        size_t n;
        bool ok = true;
        while ((n = std::fread(block, 1, sizeof(block), in)) > 0) {
            if (!sink(block, n)) {
                ok = false;
                break;
            }
        }
        std::fclose(in);
        std::remove(tmp.c_str());
        return ok ? size : std::nullopt;
#else
        return std::nullopt;
#endif
    }

    std::optional<std::int64_t> run() {
#ifdef YTDLP_POSIX
        std::int64_t chunk_override = 0;
        bool chunking_off = false;
        if (const char* env = std::getenv("YTDLP_CPP_CHUNK_SIZE")) {
            chunk_override = std::atoll(env);
            chunking_off = chunk_override == 0;
        }
        int parallel_override = 0;
        if (const char* env = std::getenv("YTDLP_CPP_PARALLEL"))
            parallel_override = std::atoi(env);
        if (const char* env = std::getenv("YTDLP_CPP_HEDGE_MS"))
            hedge_ms = std::atol(env);
        if (const char* env = std::getenv("YTDLP_CPP_HEDGE_MAX")) {
            hedge_max = std::atoi(env);
            if (hedge_max < 0) hedge_max = 0;
            if (hedge_max > 16) hedge_max = 16;
        }
        if (const char* env = std::getenv("YTDLP_CPP_HEDGE_RACERS")) {
            hedge_racers = std::atoi(env);
            if (hedge_racers < 1) hedge_racers = 1;
            if (hedge_racers > 8) hedge_racers = 8;
        }
        bool has_range = false;
        for (const auto& [k, v] : p.headers) {
            (void)v;
            has_range |= lower(k) == "range";
        }
        if (chunking_off || has_range || !load_curl()) return plain_get();

        ParallelDownloadPlan plan = parallel_download_plan(
            expected_size, chunk_override, parallel_override);
        chunk = plan.chunk_size;
        parallel = plan.parallel;
        if (sink) assembler.emplace(chunk, expected_size);
        if (!path.empty()) {
            std::FILE* fp = std::fopen(path.c_str(), "wb");
            if (!fp) return std::nullopt;
            if (expected_size > 0 &&
                ftruncate(fileno(fp), static_cast<off_t>(expected_size)) != 0) {
                std::fclose(fp);
                return std::nullopt;
            }
            std::fclose(fp);
        }
        start_deliver_thread();
        run_workers(0, expected_size);
        // A wrong-hint tail is fetched below; keep the delivery
        // thread alive across it, finish after the last pass.
        if (sink_failed) {
            finish_deliver_thread();
            return std::nullopt;
        }
        if (range_ignored) {
            if (sink) {
                finish_deliver_thread();
                std::lock_guard<std::mutex> lock(mu);
                if (!sink_failed && assembler->complete())
                    return assembler->delivered();
                // Partial bytes may already have reached the sink;
                // a plain-GET retry would duplicate them. Fail and
                // let the caller fall back to a fresh download.
                return std::nullopt;
            } else if (whole_file_bytes.load() > 0 &&
                       !wrote_beyond_zero.load()) {
                // Whole file landed at offset 0 untouched by
                // sibling chunks; just drop the pre-sized tail.
                if (std::FILE* fp = std::fopen(path.c_str(), "r+b")) {
                    int rc = ftruncate(
                        fileno(fp),
                        static_cast<off_t>(whole_file_bytes.load()));
                    std::fclose(fp);
                    if (rc == 0) return whole_file_bytes.load();
                }
            }
            downloaded->store(0);
            return plain_get();
        }
        if (failed) {
            finish_deliver_thread();
            return std::nullopt;
        }
        std::int64_t total = verified_total->load();
        if (total < 0 && min_beyond_offset.load() > 0)
            total = min_beyond_offset.load();
        // No Content-Range total ever arrived, but every chunk up
        // to the hint landed: the hint was the size.
        if (total < 0 && expected_size > 0 &&
            covered_end.load() >= expected_size)
            total = expected_size;
        if (total < 0) {
            finish_deliver_thread();
            return std::nullopt;
        }
        // Hint was smaller than the real file: fetch the tail the
        // first pass never claimed.
        if (covered_end.load() < total) {
            run_workers(covered_end.load(), total);
            if (failed || sink_failed) {
                finish_deliver_thread();
                return std::nullopt;
            }
            if (range_ignored) {
                finish_deliver_thread();
                return std::nullopt;  // see partial-sink note above
            }
        }
        if (sink) {
            finish_deliver_thread();
            std::lock_guard<std::mutex> lock(mu);
            if (sink_failed || !assembler->complete())
                return std::nullopt;
            if (progress) {
                std::lock_guard<std::mutex> lock(*progress_mu);
                progress(total, total);
            }
            return total;
        }
        if (std::FILE* fp = std::fopen(path.c_str(), "r+b")) {
            int rc = ftruncate(fileno(fp), static_cast<off_t>(total));
            std::fclose(fp);
            if (rc != 0) return std::nullopt;
        } else {
            return std::nullopt;
        }
        if (progress) {
            std::lock_guard<std::mutex> lock(*progress_mu);
            progress(total, total);
        }
        return total;
#else
        return plain_get();
#endif
    }
};

}  // namespace

std::optional<std::int64_t> HttpSession::download_file(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    const std::string& path, const DownloadProgress& progress,
    std::int64_t expected_size) {
    FetchRequest req;
    req.url = url;
    req.headers = headers;
    ChunkedDownload dl;
    dl.p = prepare(req, impl_->opts, impl_->jar.get());
    dl.opts = impl_->opts;
    dl.opts.timeout_sec = 0;  // downloads may be long; connect timeout stays
    dl.opts.allow_http2 = false;  // media: HTTP/1.1 chunks (see HttpOptions)
    dl.jar = impl_->jar;
    dl.path = path;
    dl.progress = progress;
    dl.expected_size = expected_size;
    auto size = dl.run();
    if (!size) std::remove(path.c_str());
    return size;
}

std::optional<std::int64_t> HttpSession::download_stream(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    const DownloadSink& sink, const DownloadProgress& progress,
    std::int64_t expected_size) {
    FetchRequest req;
    req.url = url;
    req.headers = headers;
    ChunkedDownload dl;
    dl.p = prepare(req, impl_->opts, impl_->jar.get());
    dl.opts = impl_->opts;
    dl.opts.timeout_sec = 0;
    dl.opts.allow_http2 = false;
    dl.jar = impl_->jar;
    dl.sink = sink;
    dl.progress = progress;
    dl.expected_size = expected_size;
    return dl.run();
}


WebpageFetcher make_http_fetcher(const HttpOptions& opts) {
    return HttpSession(opts).fetcher();
}

std::optional<std::int64_t> http_download_file(
    const std::string& url, const std::map<std::string, std::string>& headers,
    const std::string& path, const HttpOptions& opts,
    const DownloadProgress& progress, std::int64_t expected_size) {
    return HttpSession(opts).download_file(url, headers, path, progress,
                                           expected_size);
}

}  // namespace ytdlp
