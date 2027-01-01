// Internal types/helpers shared by the http_*.cpp translation units.
// Not part of the public API (see http_fetcher.hpp).
#pragma once

#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "http_fetcher.hpp"

namespace ytdlp {
namespace http_detail {

// Origin (scheme, host, effective port) of an http(s) URL, from the
// authority parser shared with the cookie jar. Credentials
// (Authorization, Proxy-Authorization, a caller-supplied Cookie) may
// only survive a redirect within the same origin: an https->http
// downgrade on the same host would put them on the wire in
// cleartext, and a port change on the same host reaches a different
// service that never asked for them. Browsers and curl both strip
// them in those cases, not just cross-host. An explicit default port
// (https://h:443) equals the implicit one.
struct UrlOrigin {
    std::string scheme;
    std::string host;
    long port = -1;
    bool operator==(const UrlOrigin& o) const {
        return scheme == o.scheme && host == o.host && port == o.port;
    }
    bool operator!=(const UrlOrigin& o) const { return !(*this == o); }
};

// ---- cookie jar (YoutubeDLCookieJar: domain/path/expiry/secure) ----
struct SessionJar {
    std::shared_ptr<YoutubeDLCookieJar> jar;
    // Mutex is shared per underlying jar (registry below):
    // wrappers around the same jar (session + ExternalFD
    // probe) used to each carry their own mutex, which
    // excluded nothing (v0.1.5 A-6).
    std::shared_ptr<std::mutex> mu;
    explicit SessionJar(std::shared_ptr<YoutubeDLCookieJar> j)
        : jar(j ? std::move(j) : std::make_shared<YoutubeDLCookieJar>()),
          mu(mutex_for(jar.get())) {}
    static std::shared_ptr<std::mutex> mutex_for(YoutubeDLCookieJar* key) {
        static std::mutex registry_mu;
        static std::map<YoutubeDLCookieJar*,
                        std::weak_ptr<std::mutex>> registry;
        std::lock_guard<std::mutex> lock(registry_mu);
        auto it = registry.find(key);
        if (it != registry.end())
            if (auto m = it->second.lock()) return m;
        auto m = std::make_shared<std::mutex>();
        registry[key] = m;
        return m;
    }
    void store_from_header(const std::string& request_url,
                           const std::string& set_cookie) {
        std::lock_guard<std::mutex> lock(*mu);
        add_set_cookie_header(*jar, request_url, set_cookie);
    }
    std::string header_for(const std::string& url) {
        std::lock_guard<std::mutex> lock(*mu);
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
    // Origin the explicit cookie was supplied for; it is only sent
    // to that origin, never across a redirect to another one.
    UrlOrigin explicit_cookie_origin;
};

// Build the sent headers for one hop: base headers + UA/Accept-Language
// defaults + Cookie (explicit caller cookie wins per-name; jar cookies
// for this URL fill in the rest). nullopt when the URL is not a valid
// http/https URL or any header name/value is invalid (CR/LF/NUL in a
// value would smuggle a second header; extractor-supplied headers
// are untrusted input here).

// Response-header budget (v0.1.5 A-2): a hostile server could
// otherwise grow memory without bound via endless header lines or
// Set-Cookie values; body caps never covered headers. 256 KiB total
// per response is far above real servers (browsers cap ~256 KiB)
// and fail-closed: exceeding it aborts the transfer.
inline constexpr std::size_t kMaxResponseHeaderBytes = 256u << 10;
inline constexpr std::size_t kMaxSetCookiesPerResponse = 256;

struct RawResponse {
    long status = 0;
    std::string body;
    std::string final_url;
    std::vector<std::string> set_cookies;
    std::string location;       // Location header (redirects)
    std::string content_range;  // "bytes start-end/total" when present
    std::string content_type;   // final response's Content-Type,
                                // truncated to 1 KiB ("" if none)
    bool body_overflow = false;  // body exceeded the caller's cap
                                 // and was dropped (hedge racers)
    // Body bytes actually received for this response,
    // including a dropped overflow chunk and a partial body
    // cut by a network error (-1 = unknown). Redirect/retry
    // layers accumulate it so intermediate bodies are
    // charged, not just the final one.
    std::int64_t downloaded_bytes = -1;
    // Transfer failed mid-body (disconnect, timeout): the
    // partial body above was still downloaded. Reported
    // instead of nullopt when a body cap is in play, so the
    // caller can charge it; retry layers treat it as a
    // network error.
    bool network_error = false;
    std::size_t header_bytes = 0;   // accounted vs the cap above
    bool header_overflow = false;   // header budget exceeded
    // Deterministic refusal (redirect hop limit, refused
    // redirect target, https->http POST downgrade): retrying
    // the same request repeats the same chain and re-spends
    // the intermediate bodies, so raw_fetch must not retry.
    bool no_retry = false;
};

// Charge one raw header line; false when over budget (caller aborts).
inline bool account_header_line(RawResponse& resp, std::size_t n) {
    resp.header_bytes += n;
    if (resp.header_bytes > kMaxResponseHeaderBytes) {
        resp.header_overflow = true;
        resp.set_cookies.clear();
        resp.set_cookies.shrink_to_fit();
        return false;
    }
    return true;
}
inline bool account_set_cookie(RawResponse& resp) {
    if (resp.set_cookies.size() >= kMaxSetCookiesPerResponse) {
        resp.header_overflow = true;
        return false;
    }
    return true;
}

// Milliseconds left until opts.deadline (-1 = no deadline,
// 0 = expired). Backends clamp their per-hop timeout to this.
inline long deadline_remaining_ms(const HttpOptions& opts) {
    if (!opts.deadline) return -1;
    auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(
                  *opts.deadline - std::chrono::steady_clock::now())
                  .count();
    return ms > 0 ? static_cast<long>(ms) : 0;
}

UrlOrigin url_origin(const std::string& url);

// Defined in http_redirect.cpp.
std::string lower(std::string s);
std::string trim(const std::string& s);
bool http_debug();
bool http2_disabled_env();
std::string mask_url_for_log(const std::string& url);
std::wstring utf8_to_wide(const std::string& s);
std::string wide_to_utf8(const std::wstring& w);
bool is_ascii(const std::string& s);
std::string windows_short_ascii_path(const std::string& utf8);
bool file_readable(const std::string& path);
std::FILE* open_output_file(const std::string& path, bool read_write);
void remove_partial_output(const std::string& path);
std::string executable_dir_impl();
const std::string& ca_bundle_path();
std::string make_temp_file(const char* name);
int file_seek64(std::FILE* fp, std::int64_t off, int whence);
std::int64_t file_tell64(std::FILE* fp);
bool starts_with_ci(const std::string& s, const std::string& prefix);
// Defined in http_fetcher.cpp (--enable-file-urls native read).
// path empty = deliver to sink instead of a file.  Honours a
// single Range header, max_bytes (sets *max_bytes_exceeded),
// and progress(downloaded, total); nullopt on any refusal.
std::optional<std::int64_t> file_url_download(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    const std::string& path, const DownloadSink& sink,
    const DownloadProgress& progress, std::int64_t max_bytes,
    bool* max_bytes_exceeded);
std::optional<PreparedRequest> prepare(const FetchRequest& req,
                                       const HttpOptions& opts,
                                       SessionJar* jar);
extern thread_local bool tls_chunk_download;
struct ChunkDownloadGuard {
    bool prev;
    explicit ChunkDownloadGuard(bool on) : prev(tls_chunk_download) {
        tls_chunk_download = on;
    }
    ~ChunkDownloadGuard() { tls_chunk_download = prev; }
};
std::optional<RawResponse> raw_fetch(const PreparedRequest& p,
                                     const HttpOptions& opts,
                                     std::FILE* file_out,
                                     const std::string& file_path,
                                     const DownloadProgress& progress,
                                     SessionJar* jar = nullptr,
                                     std::atomic<bool>* abort_flag = nullptr,
                                     std::int64_t body_cap = -1,
                                     bool cumulative_cap = false,
                                     std::shared_ptr<RequestThrottle>
                                         throttle = nullptr);

// Defined in http_curl_backend.cpp (POSIX only).
struct CurlApi;
const CurlApi* load_curl();
std::optional<RawResponse> curl_fetch(const CurlApi& api,
                                      const PreparedRequest& p,
                                      const HttpOptions& opts,
                                      std::FILE* file_out,
                                      const DownloadProgress& progress,
                                      std::atomic<bool>* abort_flag = nullptr,
                                      std::int64_t body_cap = -1);
std::optional<RawResponse> curl_cli_fetch(const PreparedRequest& p,
                                          const HttpOptions& opts,
                                          const std::string& body_path,
                                          bool show_progress,
                                          std::FILE* file_out = nullptr,
                                          bool chunk_download = false,
                                          std::int64_t body_cap = -1);

}  // namespace http_detail

struct HttpSession::Impl {
    HttpOptions opts;
    std::shared_ptr<http_detail::SessionJar> jar;
    // --sleep-requests pacing shared by every request path of
    // this session (see HttpOptions::sleep_interval_requests).
    std::shared_ptr<RequestThrottle> throttle;
};

}  // namespace ytdlp
