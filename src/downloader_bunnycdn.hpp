// BunnyCDN (MediaCage) downloader: port of
// yt_dlp/downloader/bunnycdn.py (BunnyCdnFD, FD_NAME 'bunny_cdn').
//
// Upstream semantics: the HLS download itself is delegated to
// HlsFD; alongside it a ping thread GETs
//   <ping_url>?hash=<md5(secret_contextId_time_false_1080)>
//              &time=<elapsed+rand>&paused=false&resolution=1080
// every 2 seconds, which keeps the MediaCage session authorised
// for the segment requests.  The extractor supplies the ping
// parameters as info_dict['_bunnycdn_ping_data']
// {url, headers, secret, context_id}.
//
// Notes vs Python (deliberate, fail-closed):
//  - Missing/malformed _bunnycdn_ping_data is an explicit error
//    and no download is attempted.  Python raises KeyError from
//    the ping-thread kwargs unpacking, after printing the banner;
//    silently downloading without pings would just fail later at
//    the segment stage (or worse, look like it worked).
//  - The ping URL must be http(s) without a query/fragment:
//    upstream appends '?hash=...' unconditionally, so a ping URL
//    already carrying '?'/'#' would produce a malformed request
//    (and could park the hash in a fragment).  Field sizes and
//    header count are capped; control bytes are rejected.
//  - Ping failures are reported without the exception text:
//    transport errors routinely embed the request URL, and the
//    ping URL carries the session hash.  The secret and the hash
//    never reach logs or argv (no external process is spawned).
//  - The ping response body is read with a cap and discarded
//    (Python read()s it whole); it is not charged to the
//    max_filesize budget, matching upstream, but it cannot grow
//    without bound either.
//  - The shared download budget and progress hooks are forwarded
//    to the inner HlsFD, so max_filesize accounting covers the
//    segments exactly as a direct m3u8_native download would.
#pragma once

#include <atomic>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>

#include "downloader_common.hpp"
#include "downloader_http.hpp"  // UrlOpener
#include "infodict.hpp"
#include "process_runner.hpp"
#include "utils_networking.hpp"

namespace ytdlp {

// info_dict['_bunnycdn_ping_data'], validated.
struct BunnyCdnPingData {
    std::string url;
    HTTPHeaderDict headers;
    std::string secret;
    std::string context_id;
};

class BunnyCdnFD : public FileDownloader {
public:
    BunnyCdnFD(YdlHooks hooks = YdlHooks(), Value params = Value::object({}),
               UrlOpener urlopen = nullptr,
               ProcessRunner runner = default_process_runner(),
               std::shared_ptr<YoutubeDLCookieJar> cookiejar = nullptr);
    std::string fd_name() const override { return "bunny_cdn"; }
    bool real_download(const std::string& filename, const Value& info_dict) override;

    // Pure parts, exposed for tests.
    // Validate/extract _bunnycdn_ping_data; nullopt when missing
    // or malformed (see header notes for the exact rules).
    static std::optional<BunnyCdnPingData> parse_ping_data(const Value& info_dict);
    // Python str(float) for the ping time domain (elapsed seconds
    // plus a fraction rounded to 6 decimals): shortest decimal,
    // always with a fractional part ('2.0', '2.123456').
    static std::string format_ping_time(double time);
    // md5(f'{secret}_{context_id}_{time}_false_1080').hexdigest()
    static std::string ping_hash(const std::string& secret,
                                 const std::string& context_id,
                                 const std::string& time_str);
    // f'{url}?hash={hash}&time={time}&paused=false&resolution=1080'
    static std::string ping_url(const BunnyCdnPingData& data, double time);

    // Test seams (defaults are the upstream values): ping cadence
    // and the random fraction added to the elapsed time
    // (round(random.random(), 6) in Python).  A non-positive or
    // non-finite interval is ignored, keeping the previous value.
    void set_ping_interval_seconds(double seconds);
    void set_random_fraction_source(std::function<double()> source) {
        random_fraction_ = std::move(source);
    }

private:
    void ping_loop(const BunnyCdnPingData& data);

    UrlOpener urlopen_;
    ProcessRunner runner_;
    std::shared_ptr<YoutubeDLCookieJar> cookiejar_;
    double ping_interval_ = 2.0;  // upstream ping_interval
    std::function<double()> random_fraction_;
    std::mutex stop_mutex_;
    std::condition_variable stop_cv_;
    bool stop_ = false;
};

}  // namespace ytdlp
