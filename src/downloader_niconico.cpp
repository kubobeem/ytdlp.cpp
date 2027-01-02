// Port of yt_dlp/downloader/niconico.py (NiconicoLiveFD).
// See downloader_niconico.hpp for the pure/connection/segment split
// and the deliberate fail-closed deviations.
#include "downloader_niconico.hpp"

#include <chrono>
#include <cmath>
#include <cstdio>
#include <thread>

#include "downloader_external.hpp"  // FFmpegFD
#include "downloader_websocket.hpp"  // ws_connect_text
#include "utils_errors.hpp"         // DownloadError
#include "utils_str.hpp"            // truncate_string

namespace ytdlp {
namespace {

// Extractor-controlled strings that end up in a JSON message or a
// connect call: reject control bytes and absurd lengths up front
// instead of letting them reach the transport.
bool clean_token(const std::string& s, size_t max_len) {
    if (s.empty() || s.size() > max_len) return false;
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7f) return false;
    }
    return true;
}

// Python str(v) for the scalar shapes body.code can take
// (str_or_none in upstream's traverse_obj).
std::optional<std::string> str_or_none(const Value& v) {
    switch (v.type()) {
        case Value::Type::Null:
            return std::nullopt;
        case Value::Type::String:
            return v.as_string();
        case Value::Type::Bool:
            return v.as_bool() ? "True" : "False";
        case Value::Type::Number: {
            double d = v.as_number();
            if (std::isfinite(d) && d == std::floor(d) &&
                std::fabs(d) < 1e15) {
                return std::to_string(static_cast<long long>(d));
            }
            char buf[64];
            std::snprintf(buf, sizeof buf, "%g", d);
            return buf;
        }
        case Value::Type::Array:
            return "[]";  // Python str([]) / str({...}) shapes; the
        case Value::Type::Object:  // exact repr is not load-bearing
            return "{}";           // for an error code field.
    }
    return std::nullopt;
}

}  // namespace

NiconicoLiveFD::NiconicoLiveFD(YdlHooks hooks, Value params, UrlOpener urlopen,
                               ProcessRunner runner,
                               std::shared_ptr<YoutubeDLCookieJar> cookiejar)
    : FileDownloader(std::move(hooks), std::move(params)),
      urlopen_(std::move(urlopen)),
      runner_(std::move(runner)),
      cookiejar_(std::move(cookiejar)) {
    // Production transport: the shared RFC 6455 text client
    // over the libcurl CONNECT_ONLY tunnel (websocket_frag's
    // layer).  Tests override via set_ws_connector.
    Value params_copy = params_;
    connector_ = [params_copy](const std::string& ws_url,
                               const std::string& origin)
        -> std::shared_ptr<WsConnection> {
        auto client = ws_connect_text(ws_url, {{"Origin", origin}},
                                      params_copy, kMaxFrameBytes);
        struct Adapter : WsConnection {
            WsTextConnectionPtr client;
            void send(const std::string& m) override {
                if (!client->send_text(m))
                    throw DownloadError(
                        "niconico_live: WebSocket send failed");
            }
            std::string recv() override {
                auto frame = client->recv_text();
                if (!frame)
                    throw DownloadError(
                        "niconico_live: WebSocket closed");
                return *frame;
            }
            void close() override { client->close(); }
        };
        auto adapter = std::make_shared<Adapter>();
        adapter->client = std::move(client);
        return adapter;
    };
}

std::optional<NiconicoLiveFD::Options> NiconicoLiveFD::parse_options(
    const Value& info_dict, std::string* error) {
    auto fail = [error](const std::string& msg) -> std::optional<Options> {
        if (error) *error = msg;
        return std::nullopt;
    };
    const Value* opts = info_dict.find("downloader_options");
    if (!opts || !opts->is_object())
        return fail("missing downloader_options (max_quality/ws_url) "
                    "for niconico_live");
    const Value* quality = opts->find("max_quality");
    if (!quality || !quality->is_string() ||
        !clean_token(quality->as_string(), 128))
        return fail("missing or malformed downloader_options.max_quality "
                    "for niconico_live");
    const Value* ws_url = opts->find("ws_url");
    if (!ws_url || !ws_url->is_string() ||
        !clean_token(ws_url->as_string(), 8192))
        return fail("missing or malformed downloader_options.ws_url "
                    "for niconico_live");
    const std::string& url = ws_url->as_string();
    if (url.rfind("ws://", 0) != 0 && url.rfind("wss://", 0) != 0)
        return fail("downloader_options.ws_url is not a ws(s) URL: " + url);
    return Options{quality->as_string(), url};
}

std::string NiconicoLiveFD::start_watching_message(const std::string& quality,
                                                   bool reconnect) {
    // Byte-for-byte json.dumps of upstream's dict (insertion
    // order, ', ' / ': ' separators).  json_escape supplies the
    // quoted quality string.
    return std::string("{\"data\": {\"reconnect\": ") +
           (reconnect ? "true" : "false") +
           ", \"room\": {\"commentable\": true, \"protocol\": \"webSocket\"}, "
           "\"stream\": {\"accessRightMethod\": \"single_cookie\", "
           "\"chasePlay\": false, \"latency\": \"high\", "
           "\"protocol\": \"hls\", \"quality\": " +
           json_escape(quality) + "}}, \"type\": \"startWatching\"}";
}

NiconicoLiveFD::FrameResult NiconicoLiveFD::classify_frame(const std::string& recv,
                                                           bool* malformed) {
    if (malformed) *malformed = false;
    FrameResult out;
    if (recv.empty()) return out;  // upstream: `if not recv: continue`
    Value data;
    try {
        // Budgeted parse: the frame is peer-controlled.  Node /
        // string caps sit far above any seat-protocol message.
        data = parse_json_budgeted(recv, 10000, kMaxFrameBytes);
    } catch (const std::exception&) {
        // Upstream json.loads raises -> reconnect path.
        if (malformed) *malformed = true;
        return out;
    }
    if (!data.is_object() || !data.truthy()) return out;
    std::string type = data.get_string("type");
    if (type == "ping") {
        out.action = FrameAction::Ping;
    } else if (type == "disconnect") {
        out.action = FrameAction::Disconnect;
    } else if (type == "error") {
        out.action = FrameAction::Error;
        // traverse_obj(data, ('body', 'code', {str_or_none}),
        // default=recv)
        out.error_message = recv;
        if (const Value* body = data.find("body")) {
            if (body->is_object()) {
                if (const Value* code = body->find("code")) {
                    if (auto s = str_or_none(*code)) out.error_message = *s;
                }
            }
        }
    }
    return out;
}

Value NiconicoLiveFD::delegate_info(const Value& info_dict) {
    Value out = info_dict.shallow_copy();
    out.set("protocol", Value("m3u8"));
    return out;
}

std::string NiconicoLiveFD::reconnect_message(const std::string& video_id,
                                              const std::string& error) {
    // Upstream spelling ("occured") kept verbatim.
    return "[niconico:live] " + video_id +
           ": Connection error occured, reconnecting after 10 seconds: " +
           error;
}

bool NiconicoLiveFD::communicate_once(const Options& opts) {
    // Always the reconnect / --load-info-json path (see header):
    // fresh connect, Origin header, startWatching reconnect=true.
    auto ws = connector_(opts.ws_url, kOrigin);
    if (!ws) throw DownloadError("WebSocket connector returned no connection");
    {
        std::lock_guard<std::mutex> lock(ws_mutex_);
        current_ws_ = ws;
    }
    if (stop_.load()) return true;
    struct CloseGuard {
        NiconicoLiveFD* self;
        std::shared_ptr<WsConnection> ws;
        ~CloseGuard() {
            {
                std::lock_guard<std::mutex> lock(self->ws_mutex_);
                if (self->current_ws_ == ws) self->current_ws_.reset();
            }
            try {
                ws->close();
            } catch (...) {
            }
        }
    } guard{this, ws};

    if (param_bool("verbose", false))
        write_debug("Sending startWatching request");
    ws->send(start_watching_message(opts.max_quality, true));

    long long frames = 0;
    while (!stop_.load()) {
        std::string recv = ws->recv();
        if (recv.size() > kMaxFrameBytes)
            throw DownloadError("niconico_live: oversized WebSocket frame (" +
                                std::to_string(recv.size()) + " bytes)");
        if (++frames > kMaxFramesPerConnection)
            throw DownloadError("niconico_live: frame budget exceeded on "
                                "one connection");
        bool malformed = false;
        FrameResult frame = classify_frame(recv, &malformed);
        if (malformed)
            throw DownloadError("niconico_live: malformed JSON frame: " +
                                truncate_string(recv, 100));
        switch (frame.action) {
            case FrameAction::Ping:
                ws->send(kPongMessage);
                ws->send(kKeepSeatMessage);
                break;
            case FrameAction::Disconnect:
                write_debug(recv);
                return true;
            case FrameAction::Error:
                write_debug(recv);
                error_ = frame.error_message;
                return true;  // stop; surfaced by real_download
            case FrameAction::Ignore:
                if (param_bool("verbose", false) && !recv.empty())
                    write_debug("Server response: " +
                                truncate_string(recv, 100));
                break;
        }
    }
    return true;  // stop_ requested: download already ended
}

void NiconicoLiveFD::heartbeat_main(std::string video_id, Options opts) {
    int reconnects = 0;
    while (!stop_.load()) {
        try {
            if (communicate_once(opts)) return;
        } catch (const std::exception& e) {
            if (stop_.load()) return;
            if (++reconnects > kMaxReconnects) {
                error_ = std::string("niconico_live: reconnect budget "
                                     "exceeded (") +
                         std::to_string(kMaxReconnects) +
                         " reconnects); last error: " + e.what();
                return;
            }
            to_screen(reconnect_message(video_id, e.what()));
            // Interruptible sleep: real_download sets stop_ and
            // joins, so a finished download never waits out the
            // full reconnect delay.
            double waited = 0;
            while (!stop_.load() && waited < reconnect_delay_) {
                double step = std::min(0.05, reconnect_delay_ - waited);
                std::this_thread::sleep_for(
                    std::chrono::duration<double>(step));
                waited += step;
            }
        }
    }
}

void NiconicoLiveFD::request_stop() {
    stop_.store(true);
    std::shared_ptr<WsConnection> ws;
    {
        std::lock_guard<std::mutex> lock(ws_mutex_);
        ws = current_ws_;
    }
    if (ws) {
        try {
            ws->close();  // unblock recv()
        } catch (...) {
        }
    }
}

bool NiconicoLiveFD::real_download(const std::string& filename,
                                   const Value& info_dict) {
    std::string video_id = info_dict.get_string("id");
    std::string opt_error;
    auto opts = parse_options(info_dict, &opt_error);
    if (!opts) {
        report_error(opt_error);
        return false;
    }
    if (!connector_) {
        // No WebSocket client transport in this port yet (see
        // header).  Downloading without the heartbeat would be
        // cut off by the server, so fail explicitly instead of
        // silently degrading.
        report_error(
            "niconico_live: no WebSocket connector configured, so "
            "the live seat cannot be held (heartbeat/keepSeat); "
            "refusing to download without it");
        return false;
    }

    stop_.store(false);
    error_.clear();
    std::thread heartbeat(&NiconicoLiveFD::heartbeat_main, this, video_id,
                          *opts);

    bool ok = false;
    try {
        Value delegate = delegate_info(info_dict);
        if (segment_) {
            ok = segment_(filename, delegate);
        } else {
            FFmpegFD dl(hooks_, params_, urlopen_, runner_, cookiejar_);
            dl.set_download_budget(download_budget_);
            ok = dl.download(filename, delegate).first;
        }
    } catch (...) {
        request_stop();
        heartbeat.join();
        throw;
    }
    request_stop();
    heartbeat.join();

    if (!error_.empty()) {
        // Server 'error' frame / reconnect budget: upstream
        // silently reconnects; here it must not look clean.
        report_error("[niconico:live] " + video_id + ": " + error_);
        return false;
    }
    return ok;
}

}  // namespace ytdlp
