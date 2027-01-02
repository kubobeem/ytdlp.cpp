// FC2 live downloader: port of yt_dlp/downloader/fc2.py (FC2LiveFD)
// plus the pure / negotiation parts of the FC2Live extractor's
// WebSocket exchange (yt_dlp/extractor/fc2.py), which the downloader
// depends on.
//
// Upstream shape (there is no segment fetching here): the extractor
// opens a WebSocket to the control server, asks for the HLS playlist
// info (get_hls_information, id 1), builds fc2_live formats carrying
// the live socket as info_dict['ws'], and FC2LiveFD then only keeps
// that socket alive with a heartbeat every 30 s (first heartbeat
// immediately, id 2 -- id 1 was the playlist request) while FFmpegFD
// downloads the HLS stream with protocol rewritten to 'live_ffmpeg'
// and 'ws' cleared.
//
// Split, so everything is fixture-testable without a network:
//  - Pure: message formatting, control-server ws URL construction,
//    inbound message classification, playlist-URL selection from the
//    _response_ payload, and the info_dict transform handed to
//    FFmpegFD.
//  - Connection: the Fc2WebSocket interface (send/recv of text
//    frames) and fc2_negotiate_hls(), the bounded connect_complete ->
//    get_hls_information -> _response_ exchange.  Production
//    transport is the shared RFC 6455 text client
//    (ws_connect_text over websocket_frag's libcurl tunnel): the
//    extractor negotiates on it and hands FC2LiveFD the
//    token-bearing fc2_ws_url to reconnect for the heartbeat
//    (a Value cannot carry upstream's live socket; the token URL
//    is stripped before FFmpegFD and never logged).  With neither
//    a socket nor a URL, FC2LiveFD fails closed instead of
//    silently downloading without the heartbeat (which is exactly
//    what stops an FC2 live stream upstream).
//  - FC2LiveFD: heartbeat thread + FFmpegFD delegation, preserving
//    params, the shared max_filesize budget and progress hooks.
//
// Fail-closed deviations from upstream (deliberate):
//  - Negotiation is bounded (message count / per-message bytes);
//    upstream loops forever on a server that never answers.
//  - Playlist entries with a missing/non-string url, a non-zero or
//    non-numeric status, or a non-http(s) URL are skipped; upstream
//    crashes on 'master_playlist' in None.
//  - The heartbeat thread is joined on stop; upstream leaves a
//    daemon Timer that may fire once more after the download ends.
//  - control_token / ws_url keys are stripped from the info dict
//    handed to FFmpegFD so the token cannot leak into ffmpeg argv
//    or debug output.
#pragma once

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <utility>
#include <vector>

#include "downloader_common.hpp"
#include "downloader_http.hpp"  // UrlOpener
#include "infodict.hpp"
#include "process_runner.hpp"

namespace ytdlp {

// ---- pure parts ----

// '{"name":"heartbeat","arguments":{},"id":N}' (upstream % formatting).
std::string fc2_heartbeat_message(long long id);
// The extractor's playlist request, id 1.
std::string fc2_get_hls_information_message();

// update_url_query(control_url, {'control_token': token}), validated:
// ws/wss scheme only, non-empty host, no whitespace/control bytes,
// bounded lengths.  nullopt when invalid (never a half-built URL
// carrying the token somewhere unexpected).
std::optional<std::string> fc2_ws_url(const std::string& control_url,
                                      const std::string& control_token);

enum class Fc2MessageKind {
    Ignore,           // empty / unparseable / not an object (upstream: continue)
    ConnectComplete,  // name == 'connect_complete'
    HlsResponse,      // name == '_response_' and id == 1
    Other,            // a well-formed object that is neither
};

struct Fc2Message {
    Fc2MessageKind kind = Fc2MessageKind::Ignore;
    Value data;  // parsed object for non-Ignore kinds
};

// Classify one inbound text frame.  Frames over kFc2MaxMessageBytes
// or over the JSON node/string budget classify as Ignore, matching
// upstream's fatal=False parse, but bounded.
inline constexpr size_t kFc2MaxMessageBytes = 1024 * 1024;
Fc2Message fc2_classify_message(const std::string& text);

// (m3u8_id, url) pairs from a _response_ payload, mirroring the
// extractor: for name, playlists in arguments.items(), keep entries
// with status == 0 and 'master_playlist' in url.  Insertion order is
// preserved; at most kFc2MaxPlaylists entries are returned.
inline constexpr size_t kFc2MaxPlaylists = 64;
std::vector<std::pair<std::string, std::string>> fc2_playlist_urls(
    const Value& playlist_data);

// The info dict FC2LiveFD hands to FFmpegFD: shallow copy with
// ws=null and protocol='live_ffmpeg' (upstream), plus the token-
// bearing keys removed.
Value fc2_transform_info(const Value& info_dict);

// ---- connection part (injected transport) ----

struct Fc2WebSocket {
    virtual ~Fc2WebSocket() = default;
    // Send one text frame.  False (or a throw) means the send failed;
    // the heartbeat treats both as a failed heartbeat, like upstream's
    // bare except.
    virtual bool send(const std::string& text) = 0;
    // Receive one text frame; nullopt means the connection is closed
    // or no frame is available (negotiation then fails closed).
    virtual std::optional<std::string> recv() = 0;
};

struct Fc2NegotiateLimits {
    size_t max_messages = 1000;  // across both wait loops
};

// The extractor's exchange over an already-connected socket: wait
// for connect_complete, send get_hls_information (id 1), wait for
// the _response_ with id 1 and return it.  Empty/invalid/other
// frames are skipped like upstream, but the total frame count is
// bounded and a closed socket or a failed send returns nullopt
// instead of looping forever.
std::optional<Value> fc2_negotiate_hls(Fc2WebSocket& ws,
                                       Fc2NegotiateLimits limits = {});

// ---- heartbeat ----

// Upstream heartbeat(): state starts at 1, each beat increments then
// sends, so the first heartbeat carries id 2.  A failed send reports
// '[fc2:live] Heartbeat failed' and beating continues.  start()
// sends the first heartbeat synchronously (upstream calls heartbeat()
// before delegating), then a thread beats every interval; stop()
// joins it, after which no further heartbeat is sent.
class Fc2Heartbeat {
public:
    using Sender = std::function<bool(const std::string&)>;
    using OnError = std::function<void(const std::string&)>;

    Fc2Heartbeat(Sender sender, OnError on_error,
                 std::chrono::milliseconds interval =
                     std::chrono::seconds(30));
    ~Fc2Heartbeat();
    Fc2Heartbeat(const Fc2Heartbeat&) = delete;
    Fc2Heartbeat& operator=(const Fc2Heartbeat&) = delete;

    void start();
    void stop();
    long long beats_sent() const { return beats_.load(); }

private:
    void beat();
    void run();

    Sender sender_;
    OnError on_error_;
    std::chrono::milliseconds interval_;
    std::atomic<long long> next_id_{1};
    std::atomic<long long> beats_{0};
    std::mutex mutex_;
    std::condition_variable cv_;
    bool started_ = false;
    bool stopped_ = false;
    std::thread thread_;
};

// ---- downloader ----

class FC2LiveFD : public FileDownloader {
public:
    FC2LiveFD(YdlHooks hooks = YdlHooks(), Value params = Value::object({}),
              UrlOpener urlopen = nullptr,
              ProcessRunner runner = default_process_runner(),
              std::shared_ptr<YoutubeDLCookieJar> jar = nullptr,
              std::shared_ptr<Fc2WebSocket> ws = nullptr);
    // Python FD_NAME: re.sub(r'(?<=[a-z])(?=[A-Z])', '_', 'FC2Live')
    // .lower() == 'fc2live' (the protocol name is 'fc2_live').
    std::string fd_name() const override { return "fc2live"; }
    bool real_download(const std::string& filename,
                       const Value& info_dict) override;

    // The live control socket the extractor negotiated on
    // (info_dict['ws'] upstream; a Value cannot carry a socket, so it
    // is injected here).  Without it real_download fails closed.
    void set_websocket(std::shared_ptr<Fc2WebSocket> ws) {
        ws_ = std::move(ws);
    }
    bool has_websocket() const { return ws_ != nullptr; }
    // Test seam: upstream's 30 s Timer interval.
    void set_heartbeat_interval(std::chrono::milliseconds interval) {
        heartbeat_interval_ = interval;
    }

private:
    UrlOpener urlopen_;
    ProcessRunner runner_;
    std::shared_ptr<YoutubeDLCookieJar> jar_;
    std::shared_ptr<Fc2WebSocket> ws_;
    std::chrono::milliseconds heartbeat_interval_{std::chrono::seconds(30)};
};

}  // namespace ytdlp
