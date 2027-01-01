// Tests for downloader_niconico (NiconicoLiveFD, protocol
// 'niconico_live').  The WebSocket transport and the FFmpegFD
// segment download are scripted fakes -- no real network, no real
// credentials, no real ffmpeg.  Pure-part expectations
// (startWatching JSON text, error-code extraction) were taken
// from the pinned upstream yt-dlp 2026.12.12 as an oracle.
#include <chrono>
#include <condition_variable>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "downloader_niconico.hpp"
#include "downloader_registry.hpp"
#include "test_common.hpp"

using namespace ytdlp;

namespace {

struct Capture {
    std::mutex mu;
    std::vector<std::string> screen, errors, debug;
    YdlHooks hooks() {
        YdlHooks h;
        h.to_screen = [this](const std::string& m) {
            std::lock_guard<std::mutex> l(mu);
            screen.push_back(m);
        };
        h.report_error = [this](const std::string& m) {
            std::lock_guard<std::mutex> l(mu);
            errors.push_back(m);
        };
        h.write_debug = [this](const std::string& m, bool) {
            std::lock_guard<std::mutex> l(mu);
            debug.push_back(m);
        };
        return h;
    }
    bool any_contains(const std::vector<std::string>& v, const std::string& needle) {
        std::lock_guard<std::mutex> l(mu);
        for (const auto& s : v)
            if (s.find(needle) != std::string::npos) return true;
        return false;
    }
};

// Scripted WebSocket peer: one frame list per connection attempt.
// "__THROW__" makes recv() throw (transport failure).  When the
// script runs out, recv() blocks until close() (like a live seat
// with nothing to say), then throws.
struct FakeWs {
    std::mutex mu;
    std::condition_variable cv;
    std::vector<std::vector<std::string>> scripts;
    std::vector<std::string> sent;
    std::vector<std::pair<std::string, std::string>> connects;
    size_t next_script = 0;

    struct Conn : WsConnection {
        FakeWs* owner;
        std::vector<std::string> frames;
        size_t pos = 0;
        bool closed = false;
        void send(const std::string& m) override {
            std::lock_guard<std::mutex> l(owner->mu);
            owner->sent.push_back(m);
            owner->cv.notify_all();
        }
        std::string recv() override {
            std::unique_lock<std::mutex> l(owner->mu);
            while (true) {
                if (pos < frames.size()) {
                    std::string f = frames[pos++];
                    if (f == "__THROW__")
                        throw std::runtime_error("connection reset");
                    return f;
                }
                if (closed) throw std::runtime_error("closed");
                owner->cv.wait(l);
            }
        }
        void close() override {
            std::lock_guard<std::mutex> l(owner->mu);
            closed = true;
            owner->cv.notify_all();
        }
    };

    WsConnector connector() {
        return [this](const std::string& url, const std::string& origin) {
            auto conn = std::make_shared<Conn>();
            conn->owner = this;
            std::lock_guard<std::mutex> l(mu);
            connects.emplace_back(url, origin);
            if (next_script < scripts.size())
                conn->frames = scripts[next_script++];
            cv.notify_all();
            return std::shared_ptr<WsConnection>(conn);
        };
    }
    bool wait_sent(size_t n) {
        std::unique_lock<std::mutex> l(mu);
        return cv.wait_for(l, std::chrono::seconds(5),
                           [&] { return sent.size() >= n; });
    }
    bool wait_connects(size_t n) {
        std::unique_lock<std::mutex> l(mu);
        return cv.wait_for(l, std::chrono::seconds(5),
                           [&] { return connects.size() >= n; });
    }
};

Value live_info() {
    return Value::object({
        {"id", Value("lv123")},
        {"title", Value("live")},
        {"protocol", Value("niconico_live")},
        {"url", Value("https://example.invalid/playlist.m3u8")},
        {"is_live", Value(true)},
        {"downloader_options",
         Value::object({
             {"max_quality", Value("super_high")},
             {"ws_url", Value("wss://example.invalid/ws?frontend_id=9")},
         })},
    });
}

}  // namespace

int main() {
    // ---- pure: startWatching message (upstream oracle) ----
    CHECK_EQ(NiconicoLiveFD::start_watching_message("super_high", true),
             std::string("{\"data\": {\"reconnect\": true, \"room\": "
                         "{\"commentable\": true, \"protocol\": \"webSocket\"}, "
                         "\"stream\": {\"accessRightMethod\": \"single_cookie\", "
                         "\"chasePlay\": false, \"latency\": \"high\", "
                         "\"protocol\": \"hls\", \"quality\": \"super_high\"}}, "
                         "\"type\": \"startWatching\"}"));
    CHECK(NiconicoLiveFD::start_watching_message("abr", false)
              .find("\"reconnect\": false") != std::string::npos);
    // Quality is JSON-escaped, not interpolated raw.
    CHECK(NiconicoLiveFD::start_watching_message("a\"b\\c", true)
              .find("\"quality\": \"a\\\"b\\\\c\"") != std::string::npos);
    CHECK_EQ(std::string(NiconicoLiveFD::kPongMessage),
             std::string("{\"type\":\"pong\"}"));
    CHECK_EQ(std::string(NiconicoLiveFD::kKeepSeatMessage),
             std::string("{\"type\":\"keepSeat\"}"));
    CHECK_EQ(NiconicoLiveFD::reconnect_message("lv1", "boom"),
             std::string("[niconico:live] lv1: Connection error occured, "
                         "reconnecting after 10 seconds: boom"));

    // ---- pure: classify_frame ----
    using FA = NiconicoLiveFD::FrameAction;
    bool malformed = true;
    CHECK(NiconicoLiveFD::classify_frame("", &malformed).action == FA::Ignore);
    CHECK(!malformed);
    CHECK(NiconicoLiveFD::classify_frame("{\"type\":\"ping\"}").action == FA::Ping);
    CHECK(NiconicoLiveFD::classify_frame("{\"type\":\"disconnect\"}").action ==
          FA::Disconnect);
    CHECK(NiconicoLiveFD::classify_frame("{\"type\":\"stream\",\"data\":{}}")
              .action == FA::Ignore);
    CHECK(NiconicoLiveFD::classify_frame("[1,2]").action == FA::Ignore);
    CHECK(NiconicoLiveFD::classify_frame("null").action == FA::Ignore);
    CHECK(NiconicoLiveFD::classify_frame("{}").action == FA::Ignore);
    CHECK(NiconicoLiveFD::classify_frame("42").action == FA::Ignore);
    auto err = NiconicoLiveFD::classify_frame(
        "{\"type\":\"error\",\"body\":{\"code\":\"E1\"}}");
    CHECK(err.action == FA::Error);
    CHECK_EQ(err.error_message, std::string("E1"));
    // str_or_none shapes (upstream oracle): number / bool / empty.
    CHECK_EQ(NiconicoLiveFD::classify_frame(
                 "{\"type\":\"error\",\"body\":{\"code\":123}}")
                 .error_message,
             std::string("123"));
    CHECK_EQ(NiconicoLiveFD::classify_frame(
                 "{\"type\":\"error\",\"body\":{\"code\":true}}")
                 .error_message,
             std::string("True"));
    CHECK_EQ(NiconicoLiveFD::classify_frame(
                 "{\"type\":\"error\",\"body\":{\"code\":\"\"}}")
                 .error_message,
             std::string(""));
    // Missing code falls back to the raw frame (upstream default=recv).
    std::string raw = "{\"type\":\"error\",\"body\":{}}";
    CHECK_EQ(NiconicoLiveFD::classify_frame(raw).error_message, raw);
    raw = "{\"type\":\"error\"}";
    CHECK_EQ(NiconicoLiveFD::classify_frame(raw).error_message, raw);
    // Malformed JSON: upstream json.loads raises -> reconnect path.
    malformed = false;
    CHECK(NiconicoLiveFD::classify_frame("not json", &malformed).action ==
          FA::Ignore);
    CHECK(malformed);

    // ---- pure: parse_options ----
    std::string perr;
    auto opts = NiconicoLiveFD::parse_options(live_info(), &perr);
    CHECK(opts.has_value());
    CHECK_EQ(opts->max_quality, std::string("super_high"));
    CHECK_EQ(opts->ws_url, std::string("wss://example.invalid/ws?frontend_id=9"));
    auto bad = [](const Value& info) {
        std::string e;
        auto o = NiconicoLiveFD::parse_options(info, &e);
        return !o.has_value() && !e.empty();
    };
    CHECK(bad(Value::object({{"id", Value("lv1")}})));  // no options
    CHECK(bad(Value::object(
        {{"downloader_options", Value("nope")}})));
    CHECK(bad(Value::object({{"downloader_options",
                              Value::object({{"ws_url", Value("wss://x/")}})}})));
    CHECK(bad(Value::object(
        {{"downloader_options",
          Value::object({{"max_quality", Value("")},
                         {"ws_url", Value("wss://x/")}})}})));
    CHECK(bad(Value::object(
        {{"downloader_options",
          Value::object({{"max_quality", Value("a\nb")},
                         {"ws_url", Value("wss://x/")}})}})));
    CHECK(bad(Value::object(
        {{"downloader_options",
          Value::object({{"max_quality", Value("normal")},
                         {"ws_url", Value("https://x/")}})}})));
    CHECK(bad(Value::object(
        {{"downloader_options",
          Value::object({{"max_quality", Value(3)},
                         {"ws_url", Value("wss://x/")}})}})));
    // ws:// (not only wss://) is accepted, like upstream urlopen.
    CHECK(NiconicoLiveFD::parse_options(Value::object(
              {{"downloader_options",
                Value::object({{"max_quality", Value("normal")},
                               {"ws_url", Value("ws://x/")}})}}))
              .has_value());

    // ---- pure: delegate_info ----
    Value delegate = NiconicoLiveFD::delegate_info(live_info());
    CHECK_EQ(delegate.get_string("protocol"), std::string("m3u8"));
    CHECK_EQ(delegate.get_string("url"),
             std::string("https://example.invalid/playlist.m3u8"));
    CHECK(delegate.find("downloader_options") != nullptr);

    // ---- registry wiring ----
    CHECK_EQ(protocol_map().at("niconico_live"), std::string("niconico_live"));
    CHECK_EQ(get_suitable_downloader_name(live_info(), Value::object({})),
             std::string("niconico_live"));
    {
        auto fd = make_downloader("niconico_live", YdlHooks(),
                                  Value::object({}), nullptr);
        CHECK(fd != nullptr);
        CHECK_EQ(fd->fd_name(), std::string("niconico_live"));
        // No WS transport injected: explicit failure, no download.
        Capture cap;
        auto fd2 = make_downloader("niconico_live", cap.hooks(),
                                   Value::object({}), nullptr);
        CHECK(!fd2->real_download("out.mp4", live_info()));
        CHECK(cap.any_contains(cap.errors, "WebSocket transport"));
    }

    // ---- no connector: segment downloader never runs ----
    {
        Capture cap;
        NiconicoLiveFD fd(cap.hooks());
        bool segment_ran = false;
        fd.set_segment_downloader(
            [&](const std::string&, const Value&) { segment_ran = true; return true; });
        CHECK(!fd.real_download("out.mp4", live_info()));
        CHECK(!segment_ran);
        CHECK(cap.any_contains(cap.errors, "refusing to download without it"));
    }
    // ---- bad options: explicit error, segment never runs ----
    {
        Capture cap;
        NiconicoLiveFD fd(cap.hooks());
        FakeWs ws;
        fd.set_ws_connector(ws.connector());
        bool segment_ran = false;
        fd.set_segment_downloader(
            [&](const std::string&, const Value&) { segment_ran = true; return true; });
        CHECK(!fd.real_download("out.mp4",
                                Value::object({{"id", Value("lv1")}})));
        CHECK(!segment_ran);
        CHECK(cap.any_contains(cap.errors, "downloader_options"));
    }

    // ---- happy path: ping -> pong + keepSeat, ffmpeg delegate ----
    {
        Capture cap;
        FakeWs ws;
        ws.scripts = {{"{\"type\":\"ping\"}", "{\"type\":\"ping\"}",
                       "{\"type\":\"seat\",\"data\":{}}"}};
        NiconicoLiveFD fd(cap.hooks());
        fd.set_ws_connector(ws.connector());
        fd.set_reconnect_delay_seconds(0.01);
        std::string seen_protocol, seen_file;
        fd.set_segment_downloader([&](const std::string& file, const Value& info) {
            // Wait for startWatching + 2x(pong, keepSeat).
            CHECK(ws.wait_sent(5));
            seen_file = file;
            seen_protocol = info.get_string("protocol");
            return true;
        });
        CHECK(fd.real_download("out.mp4", live_info()));
        CHECK_EQ(seen_file, std::string("out.mp4"));
        CHECK_EQ(seen_protocol, std::string("m3u8"));
        std::lock_guard<std::mutex> l(ws.mu);
        CHECK_EQ(ws.connects.size(), size_t(1));
        CHECK_EQ(ws.connects[0].first,
                 std::string("wss://example.invalid/ws?frontend_id=9"));
        CHECK_EQ(ws.connects[0].second,
                 std::string("https://live.nicovideo.jp"));
        CHECK_EQ(ws.sent.size(), size_t(5));
        CHECK_EQ(ws.sent[0],
                 NiconicoLiveFD::start_watching_message("super_high", true));
        CHECK_EQ(ws.sent[1], std::string("{\"type\":\"pong\"}"));
        CHECK_EQ(ws.sent[2], std::string("{\"type\":\"keepSeat\"}"));
        CHECK_EQ(ws.sent[3], std::string("{\"type\":\"pong\"}"));
        CHECK_EQ(ws.sent[4], std::string("{\"type\":\"keepSeat\"}"));
    }

    // ---- disconnect: heartbeat stops, download result stands ----
    {
        Capture cap;
        FakeWs ws;
        ws.scripts = {{"{\"type\":\"ping\"}", "{\"type\":\"disconnect\"}"}};
        NiconicoLiveFD fd(cap.hooks());
        fd.set_ws_connector(ws.connector());
        fd.set_reconnect_delay_seconds(0.01);
        fd.set_segment_downloader([&](const std::string&, const Value&) {
            CHECK(ws.wait_sent(3));
            std::this_thread::sleep_for(std::chrono::milliseconds(50));
            return true;
        });
        CHECK(fd.real_download("out.mp4", live_info()));
        std::lock_guard<std::mutex> l(ws.mu);
        CHECK_EQ(ws.connects.size(), size_t(1));  // no reconnect
    }

    // ---- server error frame: surfaced, not a clean download ----
    {
        Capture cap;
        FakeWs ws;
        ws.scripts = {{"{\"type\":\"error\",\"body\":{\"code\":\"E_SEAT\"}}"}};
        NiconicoLiveFD fd(cap.hooks());
        fd.set_ws_connector(ws.connector());
        fd.set_reconnect_delay_seconds(0.01);
        fd.set_segment_downloader([&](const std::string&, const Value&) {
            CHECK(ws.wait_sent(1));  // startWatching sent
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            return true;
        });
        CHECK(!fd.real_download("out.mp4", live_info()));
        CHECK(cap.any_contains(cap.errors, "E_SEAT"));
    }

    // ---- transport failure: reconnect + startWatching again ----
    {
        Capture cap;
        FakeWs ws;
        ws.scripts = {{"{\"type\":\"ping\"}", "__THROW__"},
                      {"{\"type\":\"ping\"}", "{\"type\":\"disconnect\"}"}};
        NiconicoLiveFD fd(cap.hooks());
        fd.set_ws_connector(ws.connector());
        fd.set_reconnect_delay_seconds(0.01);
        fd.set_segment_downloader([&](const std::string&, const Value&) {
            CHECK(ws.wait_sent(6));  // SW,pong,keep, SW,pong,keep
            return true;
        });
        CHECK(fd.real_download("out.mp4", live_info()));
        CHECK(cap.any_contains(cap.screen, "Connection error occured"));
        CHECK(cap.any_contains(cap.screen, "connection reset"));
        std::lock_guard<std::mutex> l(ws.mu);
        CHECK_EQ(ws.connects.size(), size_t(2));
        CHECK_EQ(ws.sent[3],
                 NiconicoLiveFD::start_watching_message("super_high", true));
    }

    // ---- malformed / oversized frame: reconnect path ----
    for (int variant = 0; variant < 2; ++variant) {
        Capture cap;
        FakeWs ws;
        std::string bad_frame =
            variant == 0
                ? "not json"
                : std::string(NiconicoLiveFD::kMaxFrameBytes + 1, 'x');
        ws.scripts = {{bad_frame}, {"{\"type\":\"disconnect\"}"}};
        NiconicoLiveFD fd(cap.hooks());
        fd.set_ws_connector(ws.connector());
        fd.set_reconnect_delay_seconds(0.01);
        fd.set_segment_downloader([&](const std::string&, const Value&) {
            CHECK(ws.wait_connects(2));
            return true;
        });
        CHECK(fd.real_download("out.mp4", live_info()));
        CHECK(cap.any_contains(cap.screen, "Connection error occured"));
        if (variant == 1)
            CHECK(cap.any_contains(cap.screen, "oversized"));
    }

    // ---- segment failure propagates; heartbeat is joined ----
    {
        Capture cap;
        FakeWs ws;
        ws.scripts = {{"{\"type\":\"ping\"}"}};
        NiconicoLiveFD fd(cap.hooks());
        fd.set_ws_connector(ws.connector());
        fd.set_reconnect_delay_seconds(0.01);
        fd.set_segment_downloader(
            [](const std::string&, const Value&) { return false; });
        CHECK(!fd.real_download("out.mp4", live_info()));
    }

    return test_finish("downloader_niconico");
}
