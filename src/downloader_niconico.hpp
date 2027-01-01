// Niconico live downloader: port of yt_dlp/downloader/niconico.py
// (NiconicoLiveFD, 90 lines, protocol 'niconico_live').
//
// Upstream shape: the extractor already negotiated the HLS stream
// and hands over downloader_options {max_quality, ws, ws_url}; the
// downloader keeps the seat alive on a daemon thread (answer every
// 'ping' with pong + keepSeat, reconnect after 10 s on any error,
// stop on 'disconnect') while FFmpegFD downloads the m3u8 URL.
// Without the heartbeat the server stops serving segments.
//
// Split, per this port's conventions:
//  - Pure parts (static, fixture-tested against the pinned
//    upstream): start_watching_message() (the exact JSON text
//    json.dumps produces), classify_frame() (one received text
//    frame -> action), parse_options() (downloader_options
//    validation), delegate_info() (protocol rewrite for ffmpeg).
//  - Connection part: an injected WebSocket transport
//    (WsConnector -> WsConnection).  Tests inject scripted fakes;
//    no test touches a real network or real credentials.
//  - Segment part: FFmpegFD, exactly like upstream (protocol
//    rewritten to 'm3u8'), so max_filesize / shared-budget
//    accounting and the ffmpeg cookie scoping all stay in the
//    already-audited external downloader.
//
// Deliberate deviations (fail-closed, never silently ineffective):
//  - There is no WebSocket client transport in this port yet
//    (networking WebsocketsRH::_send throws UnsupportedRequest;
//    WebSocketResponse::send/recv are stubs, and the NiconicoLive
//    extractor likewise stops before the WS negotiation).  So the
//    default connector cannot connect: real_download() then fails
//    with an explicit error naming the missing transport instead
//    of downloading without a heartbeat (which upstream's design
//    says gets cut off) or pretending the seat is held.  Inject a
//    connector (set_ws_connector) to run the full loop; wiring a
//    real WS client is the remaining connection-layer work, shared
//    with fc2_live / websocket_frag / youtube_live_chat.
//  - downloader_options.ws (the extractor's live WebSocketResponse
//    object) cannot ride in the JSON-shaped info dict, so the
//    first connection always takes upstream's reconnect /
//    --load-info-json path: fresh connect + startWatching with
//    reconnect=true.  Upstream only reuses the extractor socket
//    for the very first attempt.
//  - Missing / malformed downloader_options (no max_quality /
//    ws_url, non-string, empty, control bytes, oversized) is an
//    explicit error.  Upstream raises KeyError; silently
//    defaulting the quality or skipping the heartbeat would
//    produce a download that dies mid-stream with no explanation.
//  - Budgets upstream lacks: a received frame over kMaxFrameBytes
//    and more than kMaxFramesPerConnection frames on one
//    connection are treated as connection errors (reconnect path,
//    then the reconnect budget).  Upstream loops forever on a
//    flooding peer.  Reconnects are likewise capped
//    (kMaxReconnects) instead of retrying every 10 s forever
//    after the segment download has already ended; the heartbeat
//    thread is joined, not detached, when real_download returns.
//  - A server 'error' frame: upstream's communicate_ws *returns*
//    a DownloadError object that ws_main then ignores (only
//    `ret is True` and exceptions are handled), so the thread
//    reconnects as if nothing happened.  Here it is surfaced:
//    recorded, the heartbeat stops, and if the ffmpeg download
//    otherwise succeeded the error is reported and real_download
//    returns false.  A seat the server refused must not look like
//    a clean download.
#pragma once

#include <atomic>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "downloader_common.hpp"
#include "downloader_http.hpp"  // UrlOpener
#include "infodict.hpp"
#include "process_runner.hpp"

namespace ytdlp {

// One WebSocket connection (upstream: WebSocketResponse).
// recv() returns the next text frame; an empty string mirrors
// upstream's falsy recv (skipped).  Both throw on transport
// failure / close, which the heartbeat loop treats as a
// connection error (reconnect after the delay).
struct WsConnection {
    virtual ~WsConnection() = default;
    virtual void send(const std::string& message) = 0;
    virtual std::string recv() = 0;
    virtual void close() {}
};

// ydl.urlopen(Request(ws_url, headers={'Origin': ...})) reduced to
// what this downloader needs.  Throws on failure.
using WsConnector = std::function<std::shared_ptr<WsConnection>(
    const std::string& ws_url, const std::string& origin)>;

class NiconicoLiveFD : public FileDownloader {
public:
    // Budgets (see header comment).  A live seat legitimately
    // receives a ping every few seconds for hours, so the frame
    // cap is per connection and generous; it only stops a peer
    // flooding frames faster than any seat protocol would.
    static constexpr size_t kMaxFrameBytes = 1u << 20;      // 1 MiB
    static constexpr long long kMaxFramesPerConnection = 1000000;
    static constexpr int kMaxReconnects = 100;
    static constexpr double kReconnectDelaySeconds = 10.0;  // upstream
    static constexpr const char* kOrigin = "https://live.nicovideo.jp";
    static constexpr const char* kPongMessage = "{\"type\":\"pong\"}";
    static constexpr const char* kKeepSeatMessage = "{\"type\":\"keepSeat\"}";

    NiconicoLiveFD(YdlHooks hooks = YdlHooks(), Value params = Value::object({}),
                   UrlOpener urlopen = nullptr,
                   ProcessRunner runner = default_process_runner(),
                   std::shared_ptr<YoutubeDLCookieJar> cookiejar = nullptr);
    std::string fd_name() const override { return "niconico_live"; }
    bool real_download(const std::string& filename, const Value& info_dict) override;

    // Inject the WebSocket transport (tests / a future real WS
    // client).  Without one, real_download fails explicitly.
    void set_ws_connector(WsConnector connector) { connector_ = std::move(connector); }
    bool has_ws_connector() const { return static_cast<bool>(connector_); }
    // Test seam: reconnect delay (upstream hard-codes 10 s).
    void set_reconnect_delay_seconds(double seconds) { reconnect_delay_ = seconds; }
    // Test seam: replace the FFmpegFD segment download.  Receives
    // the delegate info dict (protocol already 'm3u8'); returns
    // FFmpegFD.download()'s bool.  Null (default) = real FFmpegFD.
    using SegmentDownloader =
        std::function<bool(const std::string& filename, const Value& info)>;
    void set_segment_downloader(SegmentDownloader fn) { segment_ = std::move(fn); }

    // ---- pure parts (fixture-tested) ----

    struct Options {
        std::string max_quality;
        std::string ws_url;
    };
    // info_dict['downloader_options'] validation.  nullopt +
    // `error` set when missing/malformed (fail-closed).
    static std::optional<Options> parse_options(const Value& info_dict,
                                                std::string* error = nullptr);

    // json.dumps({... 'type': 'startWatching'}) byte-for-byte
    // (Python separators ', ' / ': ', insertion order kept).
    // `quality` is JSON-escaped; reconnect is upstream's flag
    // (false only for the extractor's first negotiation, which
    // lives in the extractor, not here).
    static std::string start_watching_message(const std::string& quality,
                                               bool reconnect = true);

    enum class FrameAction {
        Ignore,      // empty / non-JSON / non-object / unknown type
        Ping,        // answer pong + keepSeat
        Disconnect,  // seat ended cleanly: stop, no reconnect
        Error,       // server error: stop, surface `error_message`
    };
    struct FrameResult {
        FrameAction action = FrameAction::Ignore;
        std::string error_message;  // Error only
    };
    // One received text frame.  Oversized frames are the caller's
    // budget check (kMaxFrameBytes) before this is called.
    // Non-JSON raises in upstream (json.loads) and lands in the
    // reconnect path; here it is Ignore-with-no-side-effect only
    // for empty frames, and malformed JSON is reported via
    // `malformed` so the caller can take the same reconnect path.
    static FrameResult classify_frame(const std::string& recv,
                                      bool* malformed = nullptr);

    // info_dict.copy() with protocol='m3u8' (upstream hands this
    // to FFmpegFD).  Everything else, downloader_options included,
    // is carried over untouched, like upstream.
    static Value delegate_info(const Value& info_dict);

    // '[niconico:live] {id}: Connection error occured, reconnecting
    // after 10 seconds: {e}' (upstream spelling kept).
    static std::string reconnect_message(const std::string& video_id,
                                         const std::string& error);

private:
    // Heartbeat loop (upstream ws_main + communicate_ws).  Runs on
    // its own thread; sets error_ on a server 'error' frame.
    void heartbeat_main(std::string video_id, Options opts);
    // One connection attempt.  Returns true on 'disconnect'
    // (stop), false when it should reconnect; throws on transport
    // failure.  Sets error_ and returns true on a server 'error'.
    bool communicate_once(const Options& opts);

    UrlOpener urlopen_;
    ProcessRunner runner_;
    std::shared_ptr<YoutubeDLCookieJar> cookiejar_;
    WsConnector connector_;
    SegmentDownloader segment_;
    double reconnect_delay_ = kReconnectDelaySeconds;
    std::atomic<bool> stop_{false};
    std::string error_;  // written by heartbeat thread, read after join
    // Live connection, so real_download can close it to unblock a
    // heartbeat thread parked in recv() when the segment download
    // ends (upstream just abandons its daemon thread).
    std::mutex ws_mutex_;
    std::shared_ptr<WsConnection> current_ws_;
    void request_stop();
};

}  // namespace ytdlp
