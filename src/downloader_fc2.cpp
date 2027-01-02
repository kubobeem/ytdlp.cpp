// Port of yt_dlp/downloader/fc2.py; see downloader_fc2.hpp.
#include "downloader_fc2.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>

#include "downloader_external.hpp"
#include "downloader_websocket.hpp"  // ws_connect_text
#include "utils_url.hpp"

namespace ytdlp {
namespace {

bool has_control_or_space(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](unsigned char c) {
        return c <= 0x20 || c == 0x7f;
    });
}

std::string lower_copy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    return s;
}

}  // namespace

std::string fc2_heartbeat_message(long long id) {
    return "{\"name\":\"heartbeat\",\"arguments\":{},\"id\":" +
           std::to_string(id) + "}";
}

std::string fc2_get_hls_information_message() {
    return "{\"name\":\"get_hls_information\",\"arguments\":{},\"id\":1}";
}

std::optional<std::string> fc2_ws_url(const std::string& control_url,
                                      const std::string& control_token) {
    if (control_url.empty() || control_url.size() > 8192 ||
        control_token.empty() || control_token.size() > 4096 ||
        has_control_or_space(control_url) ||
        has_control_or_space(control_token)) {
        return std::nullopt;
    }
    size_t scheme_end = control_url.find("://");
    if (scheme_end == std::string::npos) return std::nullopt;
    std::string scheme = lower_copy(control_url.substr(0, scheme_end));
    if (scheme != "ws" && scheme != "wss") return std::nullopt;
    // Host: up to the first '/', '?' or '#'; must be non-empty and
    // carry no userinfo (a token-bearing URL must not also smuggle
    // credentials to a different authority).
    size_t host_begin = scheme_end + 3;
    size_t host_end = control_url.find_first_of("/?#", host_begin);
    std::string host = control_url.substr(
        host_begin, (host_end == std::string::npos ? control_url.size()
                                                   : host_end) -
                        host_begin);
    if (host.empty() || host.find('@') != std::string::npos)
        return std::nullopt;
    return update_url_query(control_url,
                            {{"control_token", {control_token}}});
}

Fc2Message fc2_classify_message(const std::string& text) {
    Fc2Message out;
    if (text.empty() || text.size() > kFc2MaxMessageBytes) return out;
    Value data;
    try {
        data = parse_json_budgeted(text, 100000, kFc2MaxMessageBytes);
    } catch (...) {
        return out;  // upstream: _parse_json(fatal=False) -> continue
    }
    if (!data.is_object() || !data.truthy()) return out;
    out.data = data;
    std::string name = data.get_string("name");
    if (name == "connect_complete") {
        out.kind = Fc2MessageKind::ConnectComplete;
    } else if (name == "_response_") {
        const Value* id = data.find("id");
        // Upstream compares data.get('id') == 1; a string "1" is not 1.
        out.kind = (id && id->is_number() && id->as_number() == 1)
                       ? Fc2MessageKind::HlsResponse
                       : Fc2MessageKind::Other;
    } else {
        out.kind = Fc2MessageKind::Other;
    }
    return out;
}

std::vector<std::pair<std::string, std::string>> fc2_playlist_urls(
    const Value& playlist_data) {
    std::vector<std::pair<std::string, std::string>> out;
    const Value* arguments = playlist_data.find("arguments");
    if (!arguments || !arguments->is_object()) return out;
    for (const auto& [name, playlists] : arguments->as_object()) {
        if (!playlists.is_array()) continue;
        for (const Value& pl : playlists.as_array()) {
            if (out.size() >= kFc2MaxPlaylists) return out;
            if (!pl.is_object()) continue;
            const Value* status = pl.find("status");
            if (!status || !status->is_number() ||
                status->as_number() != 0 || !std::isfinite(status->as_number()))
                continue;
            const Value* url = pl.find("url");
            if (!url || !url->is_string()) continue;
            const std::string& u = url->as_string();
            if (u.find("master_playlist") == std::string::npos) continue;
            std::string lower = lower_copy(u.substr(0, 8));
            if (lower.rfind("http://", 0) != 0 &&
                lower.rfind("https://", 0) != 0)
                continue;
            if (u.size() > 8192 || has_control_or_space(u)) continue;
            out.emplace_back(name, u);
        }
    }
    return out;
}

Value fc2_transform_info(const Value& info_dict) {
    Value out = info_dict.shallow_copy();
    out.set("ws", Value());
    out.set("protocol", Value("live_ffmpeg"));
    // Token-bearing keys never reach FFmpegFD (argv / debug output).
    out.erase("fc2_ws_url");
    out.erase("ws_url");
    out.erase("control_token");
    out.erase("control_url");
    return out;
}

std::optional<Value> fc2_negotiate_hls(Fc2WebSocket& ws,
                                       Fc2NegotiateLimits limits) {
    size_t seen = 0;
    auto next_message = [&]() -> std::optional<Fc2Message> {
        while (seen < limits.max_messages) {
            ++seen;
            std::optional<std::string> frame;
            try {
                frame = ws.recv();
            } catch (...) {
                return std::nullopt;
            }
            if (!frame) return std::nullopt;  // closed: fail closed
            Fc2Message msg = fc2_classify_message(*frame);
            if (msg.kind != Fc2MessageKind::Ignore) return msg;
        }
        return std::nullopt;  // budget spent: fail closed
    };

    // Wait for connect_complete (other frames skipped, as upstream).
    while (true) {
        auto msg = next_message();
        if (!msg) return std::nullopt;
        if (msg->kind == Fc2MessageKind::ConnectComplete) break;
    }
    bool sent = false;
    try {
        sent = ws.send(fc2_get_hls_information_message());
    } catch (...) {
        sent = false;
    }
    if (!sent) return std::nullopt;
    // Wait for the _response_ to id 1.
    while (true) {
        auto msg = next_message();
        if (!msg) return std::nullopt;
        if (msg->kind == Fc2MessageKind::HlsResponse) return msg->data;
    }
}

// ---- heartbeat ----

Fc2Heartbeat::Fc2Heartbeat(Sender sender, OnError on_error,
                           std::chrono::milliseconds interval)
    : sender_(std::move(sender)),
      on_error_(std::move(on_error)),
      interval_(interval) {}

Fc2Heartbeat::~Fc2Heartbeat() { stop(); }

void Fc2Heartbeat::beat() {
    long long id = next_id_.fetch_add(1) + 1;  // upstream: += 1, then send
    bool ok = false;
    try {
        ok = sender_ && sender_(fc2_heartbeat_message(id));
    } catch (...) {
        ok = false;
    }
    if (ok) {
        beats_.fetch_add(1);
    } else if (on_error_) {
        on_error_("[fc2:live] Heartbeat failed");
    }
}

void Fc2Heartbeat::start() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        if (started_) return;
        started_ = true;
        stopped_ = false;
    }
    beat();  // upstream calls heartbeat() before delegating
    std::lock_guard<std::mutex> lock(mutex_);
    if (stopped_) return;
    thread_ = std::thread([this] { run(); });
}

void Fc2Heartbeat::run() {
    std::unique_lock<std::mutex> lock(mutex_);
    while (!stopped_) {
        if (cv_.wait_for(lock, interval_, [this] { return stopped_; }))
            break;
        lock.unlock();
        beat();
        lock.lock();
    }
}

void Fc2Heartbeat::stop() {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        stopped_ = true;
    }
    cv_.notify_all();
    if (thread_.joinable()) thread_.join();
}

// ---- downloader ----

FC2LiveFD::FC2LiveFD(YdlHooks hooks, Value params, UrlOpener urlopen,
                     ProcessRunner runner,
                     std::shared_ptr<YoutubeDLCookieJar> jar,
                     std::shared_ptr<Fc2WebSocket> ws)
    : FileDownloader(std::move(hooks), std::move(params)),
      urlopen_(std::move(urlopen)),
      runner_(std::move(runner)),
      jar_(std::move(jar)),
      ws_(std::move(ws)) {}

bool FC2LiveFD::real_download(const std::string& filename,
                              const Value& info_dict) {
    if (!ws_) {
        // A Value cannot carry upstream's live socket, so the
        // extractor hands over the control-server WS URL instead
        // (fc2_ws_url, token included) and we reconnect here with
        // the shared RFC 6455 text client.  Without any URL,
        // downloading without the heartbeat would silently let
        // the stream be stopped, so refuse explicitly.
        std::string url = info_dict.get_string("fc2_ws_url");
        if (url.empty()) url = info_dict.get_string("ws_url");
        if (url.empty()) {
            auto built = fc2_ws_url(info_dict.get_string("control_url"),
                                    info_dict.get_string("control_token"));
            if (built) url = *built;
        }
        if (url.empty()) {
            report_error(
                "[fc2:live] no live WebSocket connection or "
                "fc2_ws_url was provided by the extractor; refusing "
                "to download without the heartbeat");
            return false;
        }
        try {
            auto client = ws_connect_text(
                url, {{"Origin", "https://live.fc2.com"}}, params_,
                kFc2MaxMessageBytes);
            struct Adapter : Fc2WebSocket {
                WsTextConnectionPtr client;
                bool send(const std::string& t) override {
                    return client->send_text(t);
                }
                std::optional<std::string> recv() override {
                    return client->recv_text();
                }
            };
            auto adapter = std::make_shared<Adapter>();
            adapter->client = std::move(client);
            ws_ = std::move(adapter);
        } catch (const std::exception& e) {
            // Never echo the token-bearing URL.
            report_error(std::string("[fc2:live] WebSocket connect "
                                     "failed: ") +
                         e.what());
            return false;
        }
    }
    auto ws = ws_;
    Fc2Heartbeat heartbeat(
        [ws](const std::string& text) { return ws->send(text); },
        [this](const std::string& msg) { to_screen(msg); },
        heartbeat_interval_);
    heartbeat.start();
    // Stop heartbeating on every exit path, including a throw from
    // the ffmpeg delegation (upstream's finally).
    struct StopGuard {
        Fc2Heartbeat& hb;
        ~StopGuard() { hb.stop(); }
    } guard{heartbeat};

    FFmpegFD ffmpeg(hooks_, params_, urlopen_, runner_, jar_);
    ffmpeg.set_download_budget(download_budget_);
    for (const auto& hook : progress_hooks_) ffmpeg.add_progress_hook(hook);
    return ffmpeg.download(filename, fc2_transform_info(info_dict)).first;
}

}  // namespace ytdlp
