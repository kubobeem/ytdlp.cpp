// Real HTTP fetching for the CLI (the library itself only takes an
// injected WebpageFetcher; see extractor_net.hpp).
//
// Backend: libcurl loaded at runtime with dlopen (libcurl.so.4 /
// libcurl.so / libcurl-gnutls.so.4 / msys-curl-4.dll). The build
// machine has the libcurl runtime but no -dev headers, and dlopen
// also keeps the library free of a hard link-time dependency:
// systems without libcurl fall back to running the `curl`
// command-line tool (no shell, argv + stdin).
// Set YTDLP_CPP_FORCE_CURL_CLI=1 to force the subprocess backend.
// A copy next to the executable is tried first, by full path:
// the Windows zip bundles msys-curl-4.dll there, and the MSYS2
// runtime's dlopen search (LD_LIBRARY_PATH, then /usr/bin and
// /usr/lib) never looks in the executable's directory or PATH,
// so a bare-name dlopen cannot find the bundled DLL outside
// MSYS2 and every HTTPS request fell through to the curl-CLI
// fallback (which also needs PATH). Same for libsqlite3 in
// cookies_sqlite.cpp.
//
// TLS verification: an explicit CA bundle is passed to both
// backends (CURLOPT_CAINFO / --cacert) when one is found, in
// order: $YTDLP_CPP_CA_BUNDLE, $CURL_CA_BUNDLE, $SSL_CERT_FILE,
// then ca-bundle.crt next to the executable (the Windows zip
// ships one there; its MSYS2 libcurl otherwise looks for
// /usr/ssl/certs/ca-bundle.crt, absent outside MSYS2). With
// none of those, the backend's built-in default is used.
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
#include <vector>

#include "cookies.hpp"
#include "extractor_net.hpp"

namespace ytdlp {

struct HttpOptions {
    std::string user_agent;  // empty -> default_user_agent()
    long timeout_sec = 30;   // whole request; 0 = no limit (downloads)
    long connect_timeout_sec = 15;
    long max_redirects = 10;
    int retries = 3;  // transient-failure attempts (non-file requests)
    // HTTP/2 for API/extraction requests; media downloads turn
    // this off (measured 2026-12-25: googlevideo Range chunks over
    // HTTP/2 were consistently slower and far more variable than
    // HTTP/1.1, m4a median 8.4s vs 3.8s interleaved).
    bool allow_http2 = true;
    // Initial cookie jar (--cookies / --cookies-from-browser). Shared:
    // Set-Cookie responses update this same jar, so the caller can
    // save it back after the run. Null = fresh empty session jar.
    std::shared_ptr<YoutubeDLCookieJar> cookie_jar;
    // In-memory body caps (decompressed size; a gzip bomb counts at
    // its expanded size). Webpages/manifests are at most a few MiB
    // in practice (player JSON, playlists), so 64 MiB leaves large
    // headroom while bounding memory. get_bytes also carries HLS
    // segments/keys and fragments, hence the larger cap; a single
    // segment beyond 256 MiB does not belong in memory anyway.
    // download_file/download_stream (media to disk/sink) are NOT
    // capped by these; they take an explicit per-call max_bytes
    // instead (--max-filesize), enforced during the transfer.
    // <= 0 disables the cap.
    std::int64_t max_webpage_bytes = 64 << 20;
    std::int64_t max_get_bytes = 256 << 20;
    // --sleep-requests: seconds to sleep between extraction
    // requests (0 = off). Applied by the CLI fetch wrapper.
    double sleep_interval_requests = 0;
};

// --sleep-requests throttle: first request passes, later ones
// wait until interval seconds after the previous request start.
class RequestThrottle {
 public:
  explicit RequestThrottle(double interval_sec)
      : interval_(interval_sec) {}
  // Seconds the caller should sleep before this request; records
  // the request start as now + returned delay.
  double delay_for_next(double now_sec);
 private:
  double interval_;
  double last_start_ = -1;
};

// Directory containing the running executable ("" when unknown).
// Bundled companions (ca-bundle.crt, msys-curl-4.dll,
// msys-sqlite3-0.dll in the Windows zip) are looked up relative
// to this, never relative to the cwd or PATH.
std::string executable_dir();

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
//
// Downloads use parallel Range chunks (see parallel_download_plan).
// expected_size, when > 0, is the exact size from format metadata
// (e.g. YouTube contentLength): it sizes the chunk plan and the
// output file up front, so no 1-byte probe round-trip is needed
// before the first chunks start. A wrong hint is detected from the
// Content-Range total and reconciled (missing tail fetched, extra
// bytes truncated); servers that ignore Range fall back to a plain
// single GET.
using DownloadProgress =
    std::function<void(std::int64_t downloaded, std::int64_t total)>;
// max_bytes >= 0 caps the downloaded file size during the
// transfer (decompressed bytes, as written): the transfer is
// aborted as soon as the body grows past it and the partial
// file is removed, so an endless chunked/gzip body cannot fill
// the disk before a post-download size check runs. -1 = no cap.
std::optional<std::int64_t> http_download_file(
    const std::string& url, const std::map<std::string, std::string>& headers,
    const std::string& path, const HttpOptions& opts = {},
    const DownloadProgress& progress = nullptr,
    std::int64_t expected_size = -1, std::int64_t max_bytes = -1,
    bool* max_bytes_exceeded = nullptr);

// Chunking for the parallel Range downloader. total <= 0 means the
// size is unknown yet. Overrides <= 0 mean "auto" (the
// YTDLP_CPP_CHUNK_SIZE / YTDLP_CPP_PARALLEL environment variables
// feed these in the downloader; YTDLP_CPP_CHUNK_SIZE=0 disables
// chunking entirely and is handled by the caller).
//
// Slow chunks are hedged: once every chunk is claimed, a chunk
// still running after a delay (adaptive: 2x the median chunk
// time, clamped 0.7-1.5s) is re-requested on a fresh connection
// and the first finisher wins; the loser is aborted. This cuts
// the tail when googlevideo throttles one connection at random.
// YTDLP_CPP_HEDGE_MS sets a fixed delay (0 disables hedging),
// YTDLP_CPP_HEDGE_MAX caps concurrent hedge connections
// (default 8), YTDLP_CPP_HEDGE_RACERS caps attempts per chunk
// (default 5).
// Small files get 512 KiB chunks instead of 1 MiB: googlevideo
// throttles per connection, and a 3 MiB file split into 1 MiB
// chunks only ever keeps ~4 connections busy with a long tail.
struct ParallelDownloadPlan {
    std::int64_t chunk_size;
    int parallel;
};
ParallelDownloadPlan parallel_download_plan(std::int64_t total,
                                            std::int64_t chunk_override = 0,
                                            int parallel_override = 0);

// Reassembles out-of-order parallel chunks into an in-order byte
// stream (for piping a download into ffmpeg while it is still
// running). push() returns the pieces that became deliverable, in
// order; complete() once every byte up to total was delivered.
// total may be set late (learned from Content-Range) via set_total.
class OrderedChunkAssembler {
public:
    OrderedChunkAssembler(std::int64_t chunk_size, std::int64_t total);
    void set_total(std::int64_t total);
    std::vector<std::string> push(std::int64_t offset, std::string data);
    bool complete() const;
    std::int64_t delivered() const { return next_; }
    // Bytes held out of order in pending_ (not yet deliverable).
    // Stream backpressure must count these too, or a slow head
    // chunk lets the whole file pile up here.
    std::int64_t pending_bytes() const { return pending_bytes_; }
    std::int64_t total() const { return total_; }

private:
    std::int64_t total_;  // -1 = unknown
    std::int64_t next_ = 0;
    std::int64_t pending_bytes_ = 0;
    std::map<std::int64_t, std::string> pending_;
};

// Sink for http_download_stream: return false to abort.
using DownloadSink = std::function<bool(const char* data, size_t size)>;

// Fetch a URL fully into memory as bytes (HLS segments / keys).
// Returns nullopt on failure or HTTP >= 400. max_bytes >= 0
// additionally caps this one body during the transfer (the
// tighter of it and HttpOptions::max_get_bytes wins), so an
// HLS segment is aborted at the caller's remaining budget
// instead of being buffered up to the 256 MiB default first.
std::optional<std::string> http_get_bytes(
    const std::string& url, const std::map<std::string, std::string>& headers,
    const HttpOptions& opts = {}, std::int64_t max_bytes = -1);

// One HTTP session: extraction fetcher + downloads sharing a cookie
// jar (CDNs such as TikTok's require cookies set during extraction).
class HttpSession {
public:
    explicit HttpSession(const HttpOptions& opts = {});
    WebpageFetcher fetcher();
    std::optional<std::int64_t> download_file(
        const std::string& url,
        const std::map<std::string, std::string>& headers,
        const std::string& path, const DownloadProgress& progress = nullptr,
        std::int64_t expected_size = -1, std::int64_t max_bytes = -1,
        bool* max_bytes_exceeded = nullptr);
    // Parallel Range download delivered to sink strictly in order,
    // as soon as each prefix is complete (chunks still in flight
    // buffer in memory, bounded by chunk_size * parallel). Lets a
    // consumer such as ffmpeg start converting before the download
    // finishes. Returns total bytes delivered, or nullopt.
    std::optional<std::int64_t> download_stream(
        const std::string& url,
        const std::map<std::string, std::string>& headers,
        const DownloadSink& sink, const DownloadProgress& progress = nullptr,
        std::int64_t expected_size = -1, std::int64_t max_bytes = -1,
        bool* max_bytes_exceeded = nullptr);
    std::optional<std::string> get_bytes(
        const std::string& url,
        const std::map<std::string, std::string>& headers,
        std::int64_t max_bytes = -1);
    // The session cookie jar (initial cookies + Set-Cookie updates).
    std::shared_ptr<YoutubeDLCookieJar> cookie_jar();

private:
    struct Impl;
    std::shared_ptr<Impl> impl_;
};

}  // namespace ytdlp
