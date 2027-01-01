// libcurl (dlopen) and curl-CLI backends.
// Real HTTP fetching: libcurl via dlopen, `curl` CLI fallback.
// See http_fetcher.hpp for the contract.
#include "http_fetcher.hpp"
#include "http_internal.hpp"
#include "process_runner.hpp"
#include "utils_networking.hpp"

#include <algorithm>
#include <signal.h>
#include <atomic>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <filesystem>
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
using namespace http_detail;
namespace http_detail {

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

// Mutexes for the libcurl share handle, leaked (see
// http_debug): a detached hedge thread can be inside
// easy_perform, taking these through libcurl, while static
// destructors run at exit.
std::mutex* curl_share_mutexes() {
    static std::mutex* mu = new std::mutex[8];
    return mu;
}

const CurlApi* load_curl() {
    // api/a are leaked, never destroyed: detached hedge-loser
    // threads call through this table (and the share handle in
    // it) potentially past main()'s return. The dlopen handle
    // is likewise never dlclosed.
    static const CurlApi* api = []() -> const CurlApi* {
        if (std::getenv("YTDLP_CPP_FORCE_CURL_CLI")) return nullptr;
        static CurlApi* a_ptr = new CurlApi();
        CurlApi& a = *a_ptr;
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
            auto lock_fn = [](void*, int data, int, void*) {
                if (data >= 0 && data < 8)
                    curl_share_mutexes()[data].lock();
            };
            auto unlock_fn = [](void*, int data, void*) {
                if (data >= 0 && data < 8)
                    curl_share_mutexes()[data].unlock();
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
constexpr int kOptTimeoutMs = 155;
constexpr int kOptConnectTimeoutMs = 156;
constexpr int kOptNoSignal = 172;
constexpr int kOptNoProgress = 43;
constexpr int kOptXferInfoFunction = 20219;
constexpr int kOptXferInfoData = 10057;
constexpr int kOptBufferSize = 98;
constexpr int kOptTcpNoDelay = 121;
constexpr int kOptHttpVersion = 84;
constexpr int kOptShare = 10100;
constexpr int kOptCaInfo = 10065;  // CURLOPT_CAINFO
constexpr int kOptProxy = 10004;   // CURLOPT_PROXY
constexpr int kOptNoProxy = 10177; // CURLOPT_NOPROXY
constexpr int kOptInterface = 10062;  // CURLOPT_INTERFACE
constexpr int kOptIpResolve = 113;    // CURLOPT_IPRESOLVE
constexpr long kIpResolveV4 = 1;      // CURL_IPRESOLVE_V4
constexpr long kIpResolveV6 = 2;      // CURL_IPRESOLVE_V6
constexpr int kOptTcpFastOpen = 244;
constexpr int kOptProtocols = 181;        // CURLOPT_PROTOCOLS (bitmask)
constexpr int kOptRedirProtocols = 182;   // CURLOPT_REDIR_PROTOCOLS
constexpr int kOptProtocolsStr = 10318;   // CURLOPT_PROTOCOLS_STR (7.85+)
constexpr int kOptRedirProtocolsStr = 10319;
constexpr long kProtoHttpHttps = (1L << 0) | (1L << 1);
constexpr long kHttpVersion2Tls = 4;  // CURL_HTTP_VERSION_2TLS
constexpr int kInfoResponseCode = 0x200002;   // CURLINFO_RESPONSE_CODE
constexpr int kInfoEffectiveUrl = 0x100001;   // CURLINFO_EFFECTIVE_URL

struct StringSink {
    std::string* out = nullptr;
    std::atomic<bool>* abort_flag = nullptr;  // hedging loser cancel
    std::int64_t cap = -1;  // max body bytes kept (-1 = unbounded);
                            // hedge racers pass the chunk size so a
                            // Range-ignoring server cannot make each
                            // racer buffer the whole file
    bool overflow = false;
    std::int64_t received = 0;  // incl. dropped overflow chunk
};
// These callbacks run inside libcurl's C frames: an exception
// (bad_alloc from append, a throwing progress closure) must
// never unwind through them.
size_t write_to_string(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* sink = static_cast<StringSink*>(userdata);
    size_t n = size * nmemb;
    sink->received += static_cast<std::int64_t>(n);
    try {
        if (sink->abort_flag && sink->abort_flag->load()) {
            // Loser/cancelled: free the partial body now instead
            // of holding it until the thread unwinds.
            sink->out->clear();
            sink->out->shrink_to_fit();
            return 0;
        }
        if (sink->cap >= 0 &&
            static_cast<std::int64_t>(sink->out->size() + n) > sink->cap) {
            sink->overflow = true;
            sink->out->clear();
            sink->out->shrink_to_fit();
            return 0;
        }
        sink->out->append(ptr, n);
    } catch (...) {
        return 0;
    }
    return n;
}
struct FileSink {
    std::FILE* fp = nullptr;
    bool failed = false;
    std::atomic<bool>* abort_flag = nullptr;
    std::int64_t cap = -1;  // max body bytes written by this
                            // response (-1 = unbounded); counts
                            // decompressed bytes as delivered by
                            // libcurl, so a gzip/chunked body is
                            // stopped at the cap instead of
                            // filling the disk and being measured
                            // afterwards
    std::int64_t written = 0;
    bool overflow = false;
    std::int64_t received = 0;  // incl. dropped overflow chunk
};
size_t write_to_file(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* sink = static_cast<FileSink*>(userdata);
    size_t n = size * nmemb;
    sink->received += static_cast<std::int64_t>(n);
    if (sink->abort_flag && sink->abort_flag->load()) return 0;
    if (sink->cap >= 0 &&
        sink->written + static_cast<std::int64_t>(n) > sink->cap) {
        // Write nothing of the excess chunk: the file never
        // grows past the cap, and returning short aborts the
        // transfer (the caller discards the partial file).
        sink->overflow = true;
        return 0;
    }
    if (std::fwrite(ptr, 1, n, sink->fp) != n) { sink->failed = true; return 0; }
    sink->written += static_cast<std::int64_t>(n);
    return n;
}
size_t collect_headers(char* ptr, size_t size, size_t nmemb, void* userdata) {
    auto* resp = static_cast<RawResponse*>(userdata);
    try {
        if (!account_header_line(*resp, size * nmemb)) return 0;
        std::string line(ptr, size * nmemb);
        if (starts_with_ci(line, "http/")) {
            // Interim block (103/CONNECT/redirect): its
            // Location / Content-Range / Content-Type must
            // not leak into the final response. Set-Cookie
            // is kept across blocks.
            resp->location.clear();
            resp->content_range.clear();
            resp->content_type.clear();
        }
        if (starts_with_ci(line, "content-type:")) {
            resp->content_type = trim(line.substr(13));
            if (resp->content_type.size() > 1024)
                resp->content_type.resize(1024);
        }
        if (starts_with_ci(line, "set-cookie:")) {
            if (!account_set_cookie(*resp)) return 0;
            resp->set_cookies.push_back(trim(line.substr(11)));
        }
        if (starts_with_ci(line, "content-range:")) {
            resp->content_range = trim(line.substr(14));
        }
        if (starts_with_ci(line, "location:")) {
            resp->location = trim(line.substr(9));
        }
    } catch (...) {
        return 0;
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
    try {
        if (ctx->cb) ctx->cb(dlnow, dltotal > 0 ? dltotal : -1);
    } catch (...) {
        // A throwing progress closure must not unwind through
        // libcurl; progress is advisory, keep downloading.
    }
    return 0;
}

std::optional<RawResponse> curl_fetch(const CurlApi& api, const PreparedRequest& p,
                                      const HttpOptions& opts,
                                      std::FILE* file_out,
                                      const DownloadProgress& progress,
                                      std::atomic<bool>* abort_flag,
                                      std::int64_t body_cap) {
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
    FileSink sink{file_out, false, abort_flag, body_cap, 0, false, 0};
    StringSink ssink{&resp.body, abort_flag, body_cap, false, 0};
    ProgressCtx pctx{progress, abort_flag};

    api.easy_setopt(curl, kOptUrl, p.url.c_str());
    // Only http/https, ever (file/ftp/dict/gopher/... are not
    // download schemes here). The manual scheme check in
    // prepare_hop/raw_fetch_redirects is the primary gate; this is
    // defence in depth inside libcurl, including for any redirect
    // it might follow itself. The _STR forms need libcurl 7.85+;
    // on older versions the setopt fails and the bitmask applies.
    api.easy_setopt(curl, kOptProtocols, kProtoHttpHttps);
    api.easy_setopt(curl, kOptRedirProtocols, kProtoHttpHttps);
    api.easy_setopt(curl, kOptProtocolsStr, "http,https");
    api.easy_setopt(curl, kOptRedirProtocolsStr, "http,https");
    // Explicit CA bundle (env override or ca-bundle.crt next to
    // the exe): the MSYS2 libcurl in the Windows zip defaults to
    // /usr/ssl/certs/ca-bundle.crt, which is absent outside
    // MSYS2 and made every HTTPS request fail verification.
    // easy_reset above clears it, so set it on every request.
    if (!ca_bundle_path().empty())
        api.easy_setopt(curl, kOptCaInfo, ca_bundle_path().c_str());
    // Always pin CURLOPT_PROXY (the proxy selected from the
    // resolved map -- explicit --proxy or *_proxy env, resolved
    // once by the caller -- or "" = direct / no_proxy match)
    // so libcurl never does its own env lookup. NOPROXY is
    // likewise pinned empty: no_proxy was already applied by
    // select_proxy, env no_proxy must not reroute either.
    {
        std::string proxy = proxy_for_url(opts, p.url).value_or("");
        api.easy_setopt(curl, kOptProxy, proxy.c_str());
        api.easy_setopt(curl, kOptNoProxy, "");
    }
    if (opts.ip_resolve == 4)
        api.easy_setopt(curl, kOptIpResolve, kIpResolveV4);
    else if (opts.ip_resolve == 6)
        api.easy_setopt(curl, kOptIpResolve, kIpResolveV6);
    api.easy_setopt(curl, kOptFollowLocation, 0L);  // manual: per-hop cookies
    api.easy_setopt(curl, kOptMaxRedirs, opts.max_redirects);
    api.easy_setopt(curl, kOptNoSignal, 1L);
    api.easy_setopt(curl, kOptAcceptEncoding,
                    file_out ? "identity" : "");  // media: no gzip
    api.easy_setopt(curl, kOptBufferSize,
                    opts.buffer_size > 0 ? opts.buffer_size : 262144L);
    api.easy_setopt(curl, kOptTcpNoDelay, 1L);
    // HTTP/2 over TLS when libcurl was built with nghttp2 (the
    // setopt simply fails and HTTP/1.1 is used otherwise; the
    // result is checked only for the debug log). Header
    // compression + one less round-trip on the extraction POST.
    // YTDLP_CPP_NO_HTTP2=1 disables it.
    if (opts.allow_http2 && !http2_disabled_env()) {
        int rc2 = api.easy_setopt(curl, kOptHttpVersion, kHttpVersion2Tls);
        if (rc2 != 0 && http_debug())
            std::fprintf(stderr, "[http] HTTP/2 setopt failed rc=%d\n", rc2);
    }
    api.easy_setopt(curl, kOptTcpFastOpen, 1L);
    if (api.share) api.easy_setopt(curl, kOptShare, api.share);
    long remain_ms = deadline_remaining_ms(opts);
    if (remain_ms >= 0) {
        long eff = remain_ms;
        if (opts.timeout_sec > 0)
            eff = std::min(eff, opts.timeout_sec * 1000L);
        api.easy_setopt(curl, kOptTimeoutMs, std::max(eff, 1L));
    } else if (opts.timeout_sec > 0) api.easy_setopt(curl, kOptTimeout, opts.timeout_sec);
    else {  // long download: abort when stalled, not on a fixed cap
        api.easy_setopt(curl, kOptLowSpeedLimit, 1024L);
        api.easy_setopt(curl, kOptLowSpeedTime, 30L);
    }
    if (remain_ms >= 0 && opts.connect_timeout_sec > 0)
        api.easy_setopt(curl, kOptConnectTimeoutMs,
                        std::max(std::min(remain_ms,
                                          opts.connect_timeout_sec * 1000L), 1L));
    else if (opts.connect_timeout_sec > 0)
        api.easy_setopt(curl, kOptConnectTimeout, opts.connect_timeout_sec);
    // --proxy applied via proxy_for_url above (resolved map).
    // --source-address / -4 / -6: wildcard forms pin the
    // address family, a concrete IP is bound locally.
    if (opts.source_address) {
        if (*opts.source_address == "0.0.0.0")
            api.easy_setopt(curl, kOptIpResolve, kIpResolveV4);
        else if (*opts.source_address == "::")
            api.easy_setopt(curl, kOptIpResolve, kIpResolveV6);
        else
            api.easy_setopt(curl, kOptInterface,
                            opts.source_address->c_str());
    }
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
    resp.body_overflow = ssink.overflow || sink.overflow;
    resp.downloaded_bytes =
        file_out ? sink.received : ssink.received;
    // Deterministic charging across backends: overflow
    // reports cap+1, not cap+chunk-size (libcurl) vs cap
    // (curl CLI) for the same response.
    if (resp.body_overflow && body_cap >= 0 &&
        resp.downloaded_bytes > body_cap + 1)
        resp.downloaded_bytes = body_cap + 1;
    // Overflow is a deliberate abort by the sink, not a network
    // failure: hand the response (status/headers, body dropped)
    // back so redirect/retry/range-ignored handling can decide.
    if ((rc != 0 && !resp.body_overflow) || sink.failed) {
        // With a cap in play the partial body must be
        // charged, so report it instead of dropping it into
        // nullopt (a disconnect after 90k of a 100k body was
        // free to repeat).  The partial body itself is kept:
        // chunk/plain resume re-requests only the missing
        // tail of a 206, and every other caller checks
        // network_error before using the body.  Uncapped
        // in-memory callers keep nullopt; uncapped file
        // downloads report the error so the partial file can
        // be resumed instead of restarted.
        if (body_cap < 0 && !file_out) return std::nullopt;
        resp.network_error = true;
    }
    return resp;
}
#endif  // YTDLP_POSIX

// ---------------- curl CLI fallback ----------------
#ifdef YTDLP_POSIX
// Run curl with argv (no shell); POST body is fed on stdin.
// The body always lands in a temp file first and is only
// committed to body_path/file_out once curl succeeded with a
// response the caller will keep: pointing curl -o straight at
// the target truncated the existing file on every redirect
// hop, every 429/5xx retry and every network failure, even
// when a later hop/retry (or the caller's fallback) would
// have left the original contents alone. Redirect and
// retryable (429/5xx) bodies are dropped with the temp file,
// mirroring the libcurl path's discard-on-redirect/reset-on-
// retry, except the target is never touched at all.
std::optional<RawResponse> curl_cli_fetch(const PreparedRequest& p,
                                          const HttpOptions& opts,
                                          const std::string& body_path,
                                          bool show_progress,
                                          std::FILE* file_out,
                                          bool chunk_download,
                                          std::int64_t body_cap) {
    std::int64_t file_start = file_out ? file_tell64(file_out) : -1;
    std::string meta_path = make_temp_file("body");
    if (meta_path.empty()) return std::nullopt;
    auto cleanup_temps = [&] { std::remove(meta_path.c_str()); };
    std::string hdr_path = make_temp_file("hdr");
    if (hdr_path.empty()) {
        cleanup_temps();
        return std::nullopt;
    }
    // With a body cap, stream the (decompressed) body through
    // stdout and count it in the parent: --max-filesize only
    // bounds the compressed transfer, so a gzip bomb could
    // expand far past the cap on disk before being measured.
    // A cap too large to buffer in memory keeps -o and is
    // enforced by a watchdog polling the temp file's size
    // (overshoot is bounded by one poll interval of writes,
    // and the file is discarded on overflow either way).
    // Uncapped downloads keep -o + -w as before.
    const bool capped_stream =
        body_cap >= 0 && body_cap <= (std::int64_t(256) << 20);
    const bool capped_file = body_cap >= 0 && !capped_stream;
    std::vector<std::string> args = {
        // -q first disables .curlrc (extra transfers / output
        // override); --globoff stops a remote or redirect URL
        // like /[1-9999] expanding into many transfers.
        "curl", "-q", "--globoff", "-sS",  // no -L: manual redirects
        // http/https only, for the request and any redirect curl
        // itself might follow (defence in depth; hops are checked
        // manually too).
        "--proto", "=http,https",
        "--proto-redir", "=http,https",
        // --compressed added below unless writing media to
        // a file (libcurl uses identity there; a gzipped
        // Range resume would corrupt offsets).
        "-D", hdr_path,  // headers to a temp file, not stdout
    };
    if (file_out || !body_path.empty())
        args.insert(args.end(), {"-H", "Accept-Encoding: identity"});
    else
        args.push_back("--compressed");
    if (!opts.allow_http2) args.push_back("--http1.1");
    if (!capped_stream) {
        args.insert(args.end(),
                    {"-o", meta_path, "-w",
                     "%{http_code}\n%{url_effective}\n"});
    }
    // Same explicit CA bundle as the libcurl path: a curl found
    // next to the exe (or an MSYS2 curl) may default to a bundle
    // path that does not exist outside its install tree.
    if (!ca_bundle_path().empty()) {
        args.push_back("--cacert");
        args.push_back(ca_bundle_path());
    }
    if (show_progress) args.push_back("--progress-bar");
    long remain_ms = deadline_remaining_ms(opts);
    auto secs_str = [](long ms) {
        return std::to_string(ms / 1000) + "." +
               std::to_string(1000 + (ms % 1000)).substr(1);
    };
    if (remain_ms >= 0) {
        long eff = remain_ms;
        if (opts.timeout_sec > 0)
            eff = std::min(eff, opts.timeout_sec * 1000L);
        args.push_back("--max-time");
        args.push_back(secs_str(std::max(eff, 1L)));
    } else if (opts.timeout_sec > 0) {
        args.push_back("--max-time");
        args.push_back(std::to_string(opts.timeout_sec));
    } else {
        // Long download: abort when stalled, not on a fixed
        // cap (mirrors the libcurl path's low-speed abort).
        args.insert(args.end(),
                    {"--speed-limit", "1024", "--speed-time", "30"});
    }
    if (remain_ms >= 0 && opts.connect_timeout_sec > 0) {
        args.push_back("--connect-timeout");
        args.push_back(secs_str(std::max(
            std::min(remain_ms, opts.connect_timeout_sec * 1000L), 1L)));
    } else if (opts.connect_timeout_sec > 0) {
        args.push_back("--connect-timeout");
        args.push_back(std::to_string(opts.connect_timeout_sec));
    }
    // --source-address, mirroring the libcurl path (--proxy is
    // applied via proxy_for_url below). Separate argv entries.
    if (opts.source_address) {
        if (*opts.source_address == "0.0.0.0")
            args.push_back("-4");
        else if (*opts.source_address == "::")
            args.push_back("-6");
        else {
            args.push_back("--interface");
            args.push_back(*opts.source_address);
        }
    }
    for (const auto& [k, v] : p.headers) {
        args.push_back("-H");
        args.push_back(k + ": " + v);
    }
    if (p.data) {
        args.push_back("--data-binary");
        args.push_back("@-");
    }
    {
        // Mirror the libcurl path: always pass --proxy (the
        // resolved selection, "" = direct) + --noproxy "" so
        // curl never does its own env lookup.
        args.push_back("--proxy");
        args.push_back(proxy_for_url(opts, p.url).value_or(""));
        args.push_back("--noproxy");
        args.push_back("");
    }
    args.push_back("--");
    args.push_back(p.url);

    // The shared runner, not a bare fork: stdin is the POST
    // body or /dev/null (never the terminal), stdout/stderr
    // captures are capped, the child runs in its own session
    // with tree kill on Ctrl-C / timeout / watchdog, and no
    // parent fd leaks into curl.  The old fork path inherited
    // stdin and stderr, leaked fds, wrote stdin before
    // reading stdout (deadlock once both pipes filled), and
    // killed only the direct child on overflow.
    ProcessOptions popts;
    if (p.data) popts.stdin_data = *p.data;
    popts.capture_stderr = !show_progress;  // progress bar is stderr
    popts.max_stderr_bytes = 1u << 20;
    if (capped_stream) {
        // body_cap == 0 (budget already spent) is a literal
        // zero cap to the runner, not "unlimited": the first
        // body byte trips output_limit_exceeded and kills
        // curl, and capped_overflow below fails the fetch.
        // An empty body still succeeds.
        popts.max_output_bytes = static_cast<size_t>(body_cap);
        popts.kill_on_output_limit = true;
    } else {
        popts.max_output_bytes = 1u << 20;  // -w trailer only
    }
    if (opts.timeout_sec > 0 || remain_ms >= 0) {
        // curl's own --max-time fires first; the runner is the
        // backstop for a curl that ignores it.
        popts.timeout =
            std::chrono::seconds(opts.timeout_sec) +
            std::chrono::seconds(60);
        if (remain_ms >= 0)
            popts.timeout = std::min(
                popts.timeout,
                std::chrono::milliseconds(remain_ms) +
                    std::chrono::seconds(5));
    }
    if (capped_file) {
        popts.watchdog = [&] {
            std::error_code ec;
            auto size = std::filesystem::file_size(meta_path, ec);
            return !ec && size > static_cast<std::uintmax_t>(body_cap);
        };
    }
    ProcessResult proc = run_process(args, popts);
    const int exit_code = proc.returncode;
    std::string meta;
    bool capped_overflow = false;
    if (capped_stream) {
        capped_overflow = proc.output_limit_exceeded;
        if (!capped_overflow) {
            // Commit the captured body to the temp file the
            // rest of this function (and its discard/commit
            // rules) works with.
            std::FILE* out = std::fopen(meta_path.c_str(), "wb");
            if (!out ||
                (proc.stdout_text.size() > 0 &&
                 std::fwrite(proc.stdout_text.data(), 1,
                             proc.stdout_text.size(), out) !=
                     proc.stdout_text.size())) {
                if (out) std::fclose(out);
                std::remove(hdr_path.c_str());
                cleanup_temps();
                return std::nullopt;
            }
            std::fclose(out);
        }
    } else {
        meta = proc.stdout_text;
        capped_overflow = proc.watchdog_killed;
    }

    auto read_file = [](const std::string& path) {
        std::string out;
        if (std::FILE* fp = std::fopen(path.c_str(), "rb")) {
            char b[8192]; size_t r;
            // Stop one byte past the header cap: the caller only
            // needs to know it overflowed, not hold it all in RAM.
            while (out.size() <= kMaxResponseHeaderBytes &&
                   (r = std::fread(b, 1, sizeof(b), fp)) > 0)
                out.append(b, r);
            std::fclose(fp);
        }
        return out;
    };
    RawResponse resp;
    std::string headers = read_file(hdr_path);
    if (headers.size() > kMaxResponseHeaderBytes) {
        resp.header_overflow = true;
        resp.network_error = true;
        resp.final_url = p.url;
        cleanup_temps();
        return resp;
    }
    std::remove(hdr_path.c_str());
    size_t pos = 0;
    while (pos < headers.size()) {
        size_t eol = headers.find('\n', pos);
        std::string line = trim(headers.substr(pos, eol - pos));
        if (starts_with_ci(line, "http/")) {
            // Final block wins: 103/CONNECT interim status
            // must not mask the real one (404 read as 200),
            // and its Location/Content-Range/Content-Type
            // must not leak into the final response.
            size_t sp = line.find(' ');
            if (sp != std::string::npos)
                resp.status = std::atol(line.c_str() + sp + 1);
            resp.location.clear();
            resp.content_range.clear();
            resp.content_type.clear();
        }
        if (starts_with_ci(line, "content-type:")) {
            resp.content_type = trim(line.substr(13));
            if (resp.content_type.size() > 1024)
                resp.content_type.resize(1024);
        }
        if (starts_with_ci(line, "set-cookie:") &&
            account_set_cookie(resp))
            resp.set_cookies.push_back(trim(line.substr(11)));
        if (starts_with_ci(line, "content-range:"))
            resp.content_range = trim(line.substr(14));
        if (starts_with_ci(line, "location:"))
            resp.location = trim(line.substr(9));
        if (eol == std::string::npos) break;
        pos = eol + 1;
    }
    // meta = "<code>\n<effective url>\n"
    size_t nl = meta.find('\n');
    if (nl != std::string::npos) {
        resp.status = std::atol(meta.substr(0, nl).c_str());
        resp.final_url = trim(meta.substr(nl + 1));
    }
    if (resp.final_url.empty()) resp.final_url = p.url;
    // Streaming mode has no -w trailer; status came from
    // the header dump's final status line above.
    auto received_bytes = [&]() -> std::int64_t {
        if (capped_stream)
            return static_cast<std::int64_t>(
                proc.stdout_text.size());
        std::error_code ec;
        auto size = std::filesystem::file_size(meta_path, ec);
        return ec ? 0 : static_cast<std::int64_t>(size);
    };
    resp.downloaded_bytes = received_bytes();
    if (capped_overflow) {
        resp.body_overflow = true;
        // Match libcurl: overflow charges cap+1 exactly.
        resp.downloaded_bytes = body_cap + 1;
        cleanup_temps();
        return resp;
    }
    if (exit_code != 0) {
        // Exit 63 is --max-filesize: report it as body overflow
        // (like the libcurl sink) so a redirect hop can still be
        // followed and a capped webpage fails as overflow, not as
        // a network error worth retrying.
        if (body_cap >= 0 && exit_code == 63 && resp.status != 0) {
            resp.body_overflow = true;
            cleanup_temps();
            return resp;
        }
        // Keep the partial body for resume/charging instead
        // of discarding it: a 206 prefix is the proven slice
        // a sub-range resume continues from, and a plain
        // download resumes from the partial file.  Retry
        // layers that restart seek/truncate the target
        // first, so committing a partial here does not leak
        // error bytes into a retried body.  Only a 200/206
        // body is committed to a file target; an error page
        // partial stays in memory for charging only.
        if (file_out && file_start >= 0 &&
            (resp.status == 200 || resp.status == 206)) {
            if (std::FILE* in = std::fopen(meta_path.c_str(), "rb")) {
                std::fflush(file_out);
                file_seek64(file_out, file_start, SEEK_SET);
                char block[65536];
                size_t r;
                while ((r = std::fread(block, 1, sizeof(block),
                                       in)) > 0) {
                    if (std::fwrite(block, 1, r, file_out) != r)
                        break;
                }
                std::fflush(file_out);
                std::fclose(in);
            }
        } else if (!file_out && body_path.empty() &&
                   body_cap >= 0) {
            if (capped_stream) {
                resp.body = proc.stdout_text;
            } else if (std::FILE* in =
                           std::fopen(meta_path.c_str(), "rb")) {
                char block[65536];
                size_t r;
                while ((r = std::fread(block, 1, sizeof(block),
                                       in)) > 0 &&
                       static_cast<std::int64_t>(resp.body.size()) <
                           body_cap) {
                    size_t room = static_cast<size_t>(
                        body_cap -
                        static_cast<std::int64_t>(resp.body.size()));
                    resp.body.append(block, std::min(r, room));
                }
                std::fclose(in);
            }
        }
        cleanup_temps();
        // With a cap in play (or a file target), report the
        // partial body for charging/resume instead of
        // dropping it into nullopt.
        if (body_cap >= 0 || file_out) {
            resp.network_error = true;
            return resp;
        }
        return std::nullopt;
    }
    if (body_cap >= 0) {
        std::int64_t body_size = -1;
        if (std::FILE* fp = std::fopen(meta_path.c_str(), "rb")) {
            file_seek64(fp, 0, SEEK_END);
            body_size = file_tell64(fp);
            std::fclose(fp);
        }
        if (body_size > body_cap) {
            resp.body_overflow = true;
            cleanup_temps();
            return resp;
        }
    }
    if (body_path.empty() && !file_out) {
        resp.body = read_file(meta_path);
        cleanup_temps();
        return resp;
    }
    bool redirect = (resp.status == 301 || resp.status == 302 ||
                     resp.status == 303 || resp.status == 307 ||
                     resp.status == 308) &&
                    !resp.location.empty();
    bool retryable = resp.status == 429 || resp.status >= 500;
    if (redirect || retryable) {
        cleanup_temps();  // next hop/retry re-fetches; target intact
        return resp;
    }
    // Commit: the only point the target is truncated/written.
    bool committed = false;
    if (std::FILE* in = std::fopen(meta_path.c_str(), "rb")) {
        std::FILE* out = file_out;
        bool close_out = false;
        if (!out && !body_path.empty()) {
            out = open_output_file(body_path, false);
            close_out = out != nullptr;
        }
        if (out) {
            if (file_out && file_start >= 0) {
                std::fflush(out);
                file_seek64(out, file_start, SEEK_SET);
            }
            char block[65536];
            size_t r;
            committed = true;
            while ((r = std::fread(block, 1, sizeof(block), in)) > 0) {
                if (std::fwrite(block, 1, r, out) != r) {
                    committed = false;
                    break;
                }
            }
            if (std::ferror(in)) committed = false;
            std::fflush(out);
            // Whole-file target: drop a longer previous file's
            // tail. Chunk downloads write at an offset into a
            // pre-sized file shared with siblings: never truncate.
            if (committed && file_out && file_start == 0 &&
                !chunk_download) {
                std::int64_t end = file_tell64(out);
                if (end >= 0 &&
                    ftruncate(fileno(out), static_cast<off_t>(end)) != 0)
                    committed = false;
            }
            if (close_out) std::fclose(out);
        }
        std::fclose(in);
    }
    cleanup_temps();
    if (!committed) return std::nullopt;
    return resp;
}
#endif  // YTDLP_POSIX

}  // namespace http_detail

}  // namespace ytdlp
