// Soop subscription VOD downloader: port of
// yt_dlp/downloader/soop.py (SoopVodFD, FD_NAME 'soop_vod') plus
// _cloudfront_auth_request from yt_dlp/extractor/afreecatv.py.
//
// Upstream shape: the format is an HLS playlist whose CloudFront
// cookies live ~90 seconds, so a side thread re-POSTs
// private_auth.php whenever the earliest CloudFront cookie for the
// m3u8 URL is within 15 seconds of expiry (or, when no such cookie
// is visible, every 75 seconds since the last successful refresh),
// while HlsFD downloads the playlist on the calling thread.
//
// Notes vs Python (deliberate, fail-closed):
//  - Missing/malformed '_cookie_refresh_params' or 'webpage_url'
//    is an explicit error before any download starts. Python
//    raises KeyError; silently downloading without refresh would
//    produce a truncated file once the cookies expire.
//  - A missing UrlOpener or cookie jar is likewise an explicit
//    error: without them the refresh cannot work at all.
//  - The refresh response body is read with a 1 MiB cap and
//    discarded (Python reads it whole). The cookies arrive in the
//    response headers, which the transport stores before the body
//    is read, so capping the body cannot lose them; it only stops
//    a hostile/broken endpoint from buffering unbounded memory in
//    the side thread. Refresh bytes do not count against
//    max_filesize (they are not media bytes; Python does not count
//    them either).
//  - Any exception in the refresh thread (not just network
//    errors) is logged and the loop continues; Python lets a
//    non-network exception kill the thread silently, after which
//    the download fails later for an unrelated-looking reason.
//  - The shared max_filesize budget and progress hooks are
//    forwarded to the inner HlsFD, so delegation cannot reset
//    the budget or drop progress reporting.
//  - Cookie-jar reads in the refresh thread take the same
//    per-jar mutex the HTTP session uses (http_detail::SessionJar),
//    so they cannot race Set-Cookie stores from fragment fetches.
#pragma once
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "cookies.hpp"
#include "downloader_common.hpp"
#include "downloader_http.hpp"  // UrlOpener
#include "infodict.hpp"
#include "networking.hpp"
#include "process_runner.hpp"

namespace ytdlp {

// info_dict['_cookie_refresh_params'] as emitted by the soop
// extractor, plus the initial '_last_refresh' timestamp.
struct SoopRefreshParams {
    std::string m3u8_url;
    std::string strm_id;
    std::string video_id;
    double last_refresh = 0;
};

// Parse + validate '_cookie_refresh_params' from an info/format
// dict. Returns nullopt and sets *error (when given) on any
// missing/malformed field. strm_id/video_id accept numbers
// (Python's urlencode_postdata stringifies them); m3u8_url must
// be an http(s) URL without whitespace/control bytes.
std::optional<SoopRefreshParams> soop_refresh_params(const Value& info,
                                                     std::string* error = nullptr);

// afreecatv._cloudfront_auth_request: POST private_auth.php with
// the form body type/strm_id/title_no/url and Referer/Origin
// headers. Pure; byte-identical to upstream for the same inputs.
Request soop_cloudfront_auth_request(const SoopRefreshParams& params,
                                     const std::string& referer_url);

// Earliest expiry among CloudFront cookies (name contains
// "CloudFront", expiry set and non-zero), 0 when none. Mirrors
// _get_cloudfront_cookie_expiration over an already URL-filtered
// cookie list.
double soop_cloudfront_expiration(const std::vector<Cookie>& cookies);

// Same, reading the jar for `url` under the per-jar session mutex.
double soop_cloudfront_expiration(
    const std::shared_ptr<YoutubeDLCookieJar>& jar, const std::string& url);

// The refresh decision: refresh when the cookie expires within
// the 15-second cushion, or when no expiry is known and the last
// successful refresh was >= 75 seconds ago (cookie TTL is 90s).
bool soop_should_refresh(double now, double expiration, double last_refresh);

// Side thread driving the refresh loop. The callbacks are
// injected so the library downloader (UrlOpener + jar) and the
// CLI (WebpageFetcher + session jar) share one implementation,
// and tests can drive it with fakes and a short interval.
// refresh_fn throws on failure; the failure is logged via log_fn
// ('[soop_vod] Cookie refresh attempt failed: ...') and
// last_refresh only advances on success, like upstream.
class SoopCookieRefresher {
public:
    using ExpiryFn = std::function<double()>;
    using RefreshFn = std::function<void()>;
    using LogFn = std::function<void(const std::string&)>;
    using NowFn = std::function<double()>;

    // interval is upstream's 5-second poll; tests pass less.
    SoopCookieRefresher(SoopRefreshParams params, ExpiryFn expiry_fn,
                        RefreshFn refresh_fn, LogFn log_fn,
                        std::chrono::milliseconds interval =
                            std::chrono::seconds(5),
                        NowFn now_fn = nullptr);
    ~SoopCookieRefresher();
    SoopCookieRefresher(const SoopCookieRefresher&) = delete;
    SoopCookieRefresher& operator=(const SoopCookieRefresher&) = delete;

    void start();
    // Signal the loop to stop and join. A refresh already in
    // flight runs to completion (upstream sets the event and
    // does not join; joining here keeps the callbacks' captures
    // from outliving their owners). Idempotent.
    void stop();

    double last_refresh() const { return last_refresh_.load(); }
    long long refresh_attempts() const { return attempts_.load(); }

private:
    void loop();

    SoopRefreshParams params_;
    ExpiryFn expiry_fn_;
    RefreshFn refresh_fn_;
    LogFn log_fn_;
    NowFn now_fn_;
    std::chrono::milliseconds interval_;
    std::atomic<double> last_refresh_;
    std::atomic<long long> attempts_{0};
    std::mutex mutex_;
    std::condition_variable cv_;
    bool stop_ = false;
    bool started_ = false;
    std::thread thread_;
};

class SoopVodFD : public FileDownloader {
public:
    SoopVodFD(YdlHooks hooks = YdlHooks(), Value params = Value::object({}),
              UrlOpener urlopen = nullptr,
              ProcessRunner runner = default_process_runner(),
              std::shared_ptr<YoutubeDLCookieJar> cookiejar = nullptr);
    std::string fd_name() const override { return "soop_vod"; }
    bool real_download(const std::string& filename, const Value& info_dict) override;

private:
    UrlOpener urlopen_;
    ProcessRunner runner_;
    std::shared_ptr<YoutubeDLCookieJar> cookiejar_;
};

}  // namespace ytdlp
