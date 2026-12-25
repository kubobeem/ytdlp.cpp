// Real HTTP fetching for the CLI (the library itself only takes an
// injected WebpageFetcher; see extractor_net.hpp).
//
// Backend: libcurl loaded at runtime with dlopen (libcurl.so.4 /
// libcurl.so / libcurl-gnutls.so.4). The build machine has the libcurl
// runtime but no -dev headers, and dlopen also keeps the library free
// of a hard link-time dependency: systems without libcurl fall back to
// running the `curl` command-line tool (no shell, argv + stdin).
// Set YTDLP_CPP_FORCE_CURL_CLI=1 to force the subprocess backend.
//
// Both backends: redirect following (max 10, done manually so the
// Cookie header is recomputed per hop and Set-Cookie is stored per
// hop), default User-Agent, Accept-Encoding decompression, POST
// bodies (FetchRequest::data), custom headers and query parameters,
// and a YoutubeDLCookieJar shared across requests made through one
// session (initial cookies from HttpOptions::cookie_jar, updated by
// Set-Cookie; domain/path/expiry/secure matching per cookies_jar).
// HTTP status >= 400 is a failure (nullopt), matching the injected
// fetcher contract: download_* decides fatal vs non-fatal.
#pragma once

#include <cstdint>
#include <functional>
#include <memory>
#include <map>
#include <optional>
#include <string>

#include "cookies.hpp"
#include "extractor_net.hpp"

namespace ytdlp {

struct HttpOptions {
    std::string user_agent;  // empty -> default_user_agent()
    long timeout_sec = 30;   // whole request; 0 = no limit (downloads)
    long connect_timeout_sec = 15;
    long max_redirects = 10;
    // Initial cookie jar (--cookies / --cookies-from-browser). Shared:
    // Set-Cookie responses update this same jar, so the caller can
    // save it back after the run. Null = fresh empty session jar.
    std::shared_ptr<YoutubeDLCookieJar> cookie_jar;
};

std::string default_user_agent();
// "libcurl (dlopen)" or "curl command" — whichever will be used.
std::string http_backend_name();

// Percent-encode one query component (RFC 3986 unreserved kept).
std::string url_encode_component(const std::string& s);
// Append query params to a URL (existing query/fragment handled).
std::string build_url_with_query(
    const std::string& url,
    const std::map<std::string, std::string>& query);
// Resolve a possibly-relative URL against a base URL (RFC 3986 lite:
// absolute, scheme-relative, root-relative, and path-relative with
// dot-segment removal). Used for HLS playlists.
std::string resolve_url(const std::string& base, const std::string& ref);

// A WebpageFetcher backed by real HTTP. The returned closure owns the
// cookie jar; create one per CLI run / extraction session.
WebpageFetcher make_http_fetcher(const HttpOptions& opts = {});

// Stream a URL to a file (binary-safe). progress(downloaded, total)
// is called as data arrives; total is -1 when unknown. Returns the
// number of bytes written, or nullopt on failure (partial file is
// removed). Follows redirects; HTTP >= 400 fails.
using DownloadProgress =
    std::function<void(std::int64_t downloaded, std::int64_t total)>;
std::optional<std::int64_t> http_download_file(
    const std::string& url, const std::map<std::string, std::string>& headers,
    const std::string& path, const HttpOptions& opts = {},
    const DownloadProgress& progress = nullptr);

// Fetch a URL fully into memory as bytes (HLS segments / keys).
// Returns nullopt on failure or HTTP >= 400.
std::optional<std::string> http_get_bytes(
    const std::string& url, const std::map<std::string, std::string>& headers,
    const HttpOptions& opts = {});

// One HTTP session: extraction fetcher + downloads sharing a cookie
// jar (CDNs such as TikTok's require cookies set during extraction).
class HttpSession {
public:
    explicit HttpSession(const HttpOptions& opts = {});
    WebpageFetcher fetcher();
    std::optional<std::int64_t> download_file(
        const std::string& url,
        const std::map<std::string, std::string>& headers,
        const std::string& path, const DownloadProgress& progress = nullptr);
    std::optional<std::string> get_bytes(
        const std::string& url,
        const std::map<std::string, std::string>& headers);
    // The session cookie jar (initial cookies + Set-Cookie updates).
    std::shared_ptr<YoutubeDLCookieJar> cookie_jar();

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace ytdlp
