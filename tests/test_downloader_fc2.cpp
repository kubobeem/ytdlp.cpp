// Tests for downloader_fc2 (FC2LiveFD, port of
// yt_dlp/downloader/fc2.py + the FC2Live extractor's WebSocket
// negotiation).  The socket and ffmpeg are fakes -- no network, no
// real binary, no credentials.
#include <algorithm>
#include <cstdlib>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "downloader_fc2.hpp"
#include "downloader_registry.hpp"
#include "test_common.hpp"

namespace fs = std::filesystem;
using namespace ytdlp;

namespace {

std::string tmpdir(const std::string& name) {
    fs::path d = fs::temp_directory_path() / ("ytdlp_fc2_test_" + name);
    std::error_code ec;
    fs::remove_all(d, ec);
    fs::create_directories(d);
    return d.string();
}

bool has_arg(const std::vector<std::string>& argv, const std::string& want) {
    return std::find(argv.begin(), argv.end(), want) != argv.end();
}

struct FakeWebSocket : Fc2WebSocket {
    std::mutex mutex;
    std::vector<std::string> sent;
    std::vector<std::string> events;  // "recv:<frame>" / "send:<frame>"
    std::vector<std::string> inbox;
    size_t inbox_pos = 0;
    bool closed = false;
    bool endless_other = false;
    int recv_count = 0;
    int send_failures_left = 0;   // return false this many times
    bool send_throws = false;

    bool send(const std::string& text) override {
        std::lock_guard<std::mutex> lock(mutex);
        sent.push_back(text);
        events.push_back("send:" + text);
        if (send_throws) throw std::runtime_error("send boom");
        if (send_failures_left > 0) {
            --send_failures_left;
            return false;
        }
        return true;
    }
    std::optional<std::string> recv() override {
        std::lock_guard<std::mutex> lock(mutex);
        ++recv_count;
        if (endless_other) return std::string(R"({"name":"ping"})");
        if (closed || inbox_pos >= inbox.size()) return std::nullopt;
        std::string frame = inbox[inbox_pos++];
        events.push_back("recv:" + frame);
        return frame;
    }
    std::vector<std::string> sent_snapshot() {
        std::lock_guard<std::mutex> lock(mutex);
        return sent;
    }
};

struct FakeRunner {
    std::vector<std::vector<std::string>> calls;
    int returncode = 0;
    int sleep_ms = 0;
    std::string output = "fake-output";

    ProcessRunner as_runner() {
        return [this](const std::vector<std::string>& argv,
                      const ProcessOptions&) {
            calls.push_back(argv);
            ProcessResult r;
            if (!argv.empty() && argv[0] == "ffmpeg" &&
                has_arg(argv, "-bsfs")) {
                r.stdout_text =
                    "ffmpeg version 6.1.1\n"
                    "  libavformat    60. 16.100 / 60. 16.100\n"
                    "Bitstream filters:\n aac_adtstoasc\n";
                return r;
            }
            if (sleep_ms > 0)
                std::this_thread::sleep_for(
                    std::chrono::milliseconds(sleep_ms));
            r.returncode = returncode;
            if (returncode == 0 && !argv.empty()) {
                std::string out = argv.back();
                if (out.rfind("file:", 0) == 0) out = out.substr(5);
                std::ofstream f(out, std::ios::binary);
                f << output;
            }
            return r;
        };
    }
    int download_calls() const {
        int n = 0;
        for (const auto& c : calls)
            if (!has_arg(c, "-bsfs")) ++n;
        return n;
    }
};

Value fc2_info() {
    return Value::object({
        {"id", Value("12345")},
        {"title", Value("live")},
        {"url", Value("https://example.com/master_playlist.m3u8")},
        {"ext", Value("mp4")},
        {"protocol", Value("fc2_live")},
        {"is_live", Value(true)},
        {"ws_url", Value("wss://example.com/ws?control_token=SECRET")},
        {"control_token", Value("SECRET")},
    });
}

}  // namespace

int main() {
    // ---- pure: messages (exact upstream strings) ----
    CHECK_EQ(fc2_get_hls_information_message(),
             std::string(R"({"name":"get_hls_information","arguments":{},"id":1})"));
    CHECK_EQ(fc2_heartbeat_message(2),
             std::string(R"({"name":"heartbeat","arguments":{},"id":2})"));
    CHECK_EQ(fc2_heartbeat_message(3),
             std::string(R"({"name":"heartbeat","arguments":{},"id":3})"));

    // ---- pure: ws URL ----
    {
        auto u = fc2_ws_url("wss://control.example.com/ws", "tok123");
        CHECK(u.has_value());
        CHECK_EQ(u.value_or(""),
                 std::string("wss://control.example.com/ws?control_token=tok123"));
        // Existing query kept, stale token replaced.
        auto u2 = fc2_ws_url("ws://h.example/ws?a=1&control_token=old", "new");
        CHECK(u2.has_value());
        CHECK(u2->find("a=1") != std::string::npos);
        CHECK(u2->find("control_token=new") != std::string::npos);
        CHECK(u2->find("old") == std::string::npos);
        // Token is query-encoded, cannot inject a second parameter.
        auto u3 = fc2_ws_url("wss://h.example/ws", "a&b=c");
        CHECK(u3.has_value());
        CHECK(u3->find("control_token=a%26b%3Dc") != std::string::npos);
        // Fail closed.
        CHECK(!fc2_ws_url("https://h.example/ws", "tok").has_value());
        CHECK(!fc2_ws_url("wss://user@h.example/ws", "tok").has_value());
        CHECK(!fc2_ws_url("wss:///ws", "tok").has_value());
        CHECK(!fc2_ws_url("wss://h.example/ws", "").has_value());
        CHECK(!fc2_ws_url("wss://h.example/ws", "a b").has_value());
        CHECK(!fc2_ws_url("", "tok").has_value());
        CHECK(!fc2_ws_url("wss://h.example/ws", std::string(5000, 'x'))
                   .has_value());
    }

    // ---- pure: message classification ----
    CHECK(fc2_classify_message("").kind == Fc2MessageKind::Ignore);
    CHECK(fc2_classify_message("not json").kind == Fc2MessageKind::Ignore);
    CHECK(fc2_classify_message("{}").kind == Fc2MessageKind::Ignore);
    CHECK(fc2_classify_message("[1,2]").kind == Fc2MessageKind::Ignore);
    CHECK(fc2_classify_message(R"({"name":"connect_complete"})").kind ==
          Fc2MessageKind::ConnectComplete);
    CHECK(fc2_classify_message(R"({"name":"_response_","id":1})").kind ==
          Fc2MessageKind::HlsResponse);
    CHECK(fc2_classify_message(R"({"name":"_response_","id":2})").kind ==
          Fc2MessageKind::Other);
    CHECK(fc2_classify_message(R"({"name":"_response_","id":"1"})").kind ==
          Fc2MessageKind::Other);
    CHECK(fc2_classify_message(R"({"name":"something"})").kind ==
          Fc2MessageKind::Other);
    CHECK(fc2_classify_message(std::string(kFc2MaxMessageBytes + 1, 'x'))
              .kind == Fc2MessageKind::Ignore);

    // ---- pure: playlist selection ----
    {
        Value data = parse_json(R"({
            "name": "_response_", "id": 1,
            "arguments": {
                "high": [
                    {"status": 0, "url": "https://cdn.example/high/master_playlist.m3u8"},
                    {"status": 1, "url": "https://cdn.example/off/master_playlist.m3u8"},
                    {"status": 0, "url": "https://cdn.example/high/playlist.m3u8"},
                    {"status": 0},
                    {"status": "0", "url": "https://cdn.example/s/master_playlist.m3u8"},
                    {"status": 0, "url": "file:///etc/master_playlist.m3u8"}
                ],
                "low": [{"status": 0, "url": "http://cdn.example/low/master_playlist.m3u8"}],
                "broken": "not-a-list"
            }})");
        auto urls = fc2_playlist_urls(data);
        CHECK_EQ(urls.size(), size_t(2));
        CHECK_EQ(urls[0].first, std::string("high"));
        CHECK_EQ(urls[0].second,
                 std::string("https://cdn.example/high/master_playlist.m3u8"));
        CHECK_EQ(urls[1].first, std::string("low"));
        CHECK(fc2_playlist_urls(Value::object({})).empty());
        CHECK(fc2_playlist_urls(parse_json(R"({"arguments":[]})")).empty());
    }

    // ---- pure: info transform ----
    {
        Value info = fc2_info();
        Value out = fc2_transform_info(info);
        CHECK_EQ(out.get_string("protocol"), std::string("live_ffmpeg"));
        CHECK(out.find("ws") && out.find("ws")->is_null());
        CHECK(!out.find("ws_url"));
        CHECK(!out.find("control_token"));
        CHECK_EQ(out.get_string("url"),
                 std::string("https://example.com/master_playlist.m3u8"));
        // Original untouched.
        CHECK_EQ(info.get_string("protocol"), std::string("fc2_live"));
        CHECK(info.find("control_token") != nullptr);
    }

    // ---- negotiation over a fake socket ----
    {
        FakeWebSocket ws;
        ws.inbox = {
            "",
            "not json",
            R"({"name":"welcome"})",
            R"({"name":"connect_complete"})",
            R"({"name":"_response_","id":99})",
            R"({"name":"_response_","id":1,"arguments":{"high":[{"status":0,"url":"https://cdn.example/master_playlist.m3u8"}]}})",
        };
        auto data = fc2_negotiate_hls(ws);
        CHECK(data.has_value());
        CHECK_EQ(fc2_playlist_urls(*data).size(), size_t(1));
        // get_hls_information sent exactly once, after connect_complete.
        CHECK_EQ(ws.sent.size(), size_t(1));
        CHECK_EQ(ws.sent[0], fc2_get_hls_information_message());
        auto cc = std::find_if(ws.events.begin(), ws.events.end(),
                               [](const std::string& e) {
                                   return e.find("connect_complete") !=
                                          std::string::npos;
                               });
        auto sent_it = std::find_if(ws.events.begin(), ws.events.end(),
                                    [](const std::string& e) {
                                        return e.rfind("send:", 0) == 0;
                                    });
        CHECK(cc != ws.events.end() && sent_it != ws.events.end() &&
              cc < sent_it);
    }
    {
        // Closed socket and endless chatter both fail closed (bounded).
        FakeWebSocket closed_ws;
        closed_ws.closed = true;
        CHECK(!fc2_negotiate_hls(closed_ws).has_value());
        FakeWebSocket endless;
        endless.endless_other = true;
        Fc2NegotiateLimits limits;
        limits.max_messages = 50;
        CHECK(!fc2_negotiate_hls(endless, limits).has_value());
        CHECK_EQ(endless.recv_count, 50);
        CHECK(endless.sent.empty());
        // Send failure after connect_complete.
        FakeWebSocket send_fail;
        send_fail.inbox = {R"({"name":"connect_complete"})"};
        send_fail.send_failures_left = 1;
        CHECK(!fc2_negotiate_hls(send_fail).has_value());
    }

    // ---- heartbeat: first beat immediate (id 2), then interval ----
    {
        FakeWebSocket ws;
        std::vector<std::string> errors;
        Fc2Heartbeat hb(
            [&ws](const std::string& t) { return ws.send(t); },
            [&errors](const std::string& m) { errors.push_back(m); },
            std::chrono::milliseconds(10));
        hb.start();
        CHECK_EQ(ws.sent_snapshot().size(), size_t(1));
        CHECK_EQ(ws.sent_snapshot()[0], fc2_heartbeat_message(2));
        std::this_thread::sleep_for(std::chrono::milliseconds(150));
        hb.stop();
        auto sent = ws.sent_snapshot();
        CHECK(sent.size() >= 3);
        for (size_t i = 0; i < sent.size(); ++i)
            CHECK_EQ(sent[i], fc2_heartbeat_message(2 + (long long)i));
        CHECK(errors.empty());
        // No beats after stop.
        std::this_thread::sleep_for(std::chrono::milliseconds(35));
        CHECK_EQ(ws.sent_snapshot().size(), sent.size());
    }
    {
        // Failed / throwing sends report and beating continues.
        FakeWebSocket ws;
        ws.send_failures_left = 1;
        std::vector<std::string> errors;
        Fc2Heartbeat hb(
            [&ws](const std::string& t) { return ws.send(t); },
            [&errors](const std::string& m) { errors.push_back(m); },
            std::chrono::milliseconds(10));
        hb.start();  // id 2 fails
        std::this_thread::sleep_for(std::chrono::milliseconds(100));
        hb.stop();
        CHECK(!errors.empty());
        CHECK_EQ(errors[0], std::string("[fc2:live] Heartbeat failed"));
        CHECK(ws.sent_snapshot().size() >= 2);
        CHECK_EQ(ws.sent_snapshot()[1], fc2_heartbeat_message(3));
    }

    // ---- registry wiring ----
    {
        FakeRunner fake;
        Value info = fc2_info();
        CHECK_EQ(get_suitable_downloader_name(info, Value::object({}), "",
                                              false, fake.as_runner()),
                 std::string("fc2_live"));
        auto fd = make_downloader("fc2_live", YdlHooks(), Value::object({}),
                                  nullptr, fake.as_runner());
        CHECK(fd != nullptr);
        CHECK_EQ(fd->fd_name(), std::string("fc2live"));
    }

    // ---- fail closed without a socket: no silent ffmpeg run ----
    {
        FakeRunner fake;
        std::vector<std::string> errors;
        YdlHooks hooks;
        hooks.report_error = [&errors](const std::string& m) {
            errors.push_back(m);
        };
        FC2LiveFD fd(hooks, Value::object({}), nullptr, fake.as_runner());
        std::string dir = tmpdir("nows");
        CHECK(!fd.real_download(dir + "/out.mp4", fc2_info()));
        CHECK_EQ(fake.download_calls(), 0);
        CHECK(!errors.empty());
        CHECK(errors[0].find("WebSocket") != std::string::npos);
    }

    // ---- delegation: heartbeat during ffmpeg, token not in argv ----
    {
        FakeRunner fake;
        fake.sleep_ms = 200;
        auto ws = std::make_shared<FakeWebSocket>();
        // max_filesize set so the shared budget is actually charged;
        // redirect probing is a real-network path, disable it (the
        // external downloader's documented test seam).
        setenv("YTDLP_CPP_NO_REDIRECT_PROBE", "1", 1);
        Value params = Value::object({{"max_filesize", Value(1000000)}});
        FC2LiveFD fd(YdlHooks(), params, nullptr,
                     fake.as_runner(), nullptr, ws);
        fd.set_heartbeat_interval(std::chrono::milliseconds(10));
        auto budget = std::make_shared<SharedDownloadBudget>();
        fd.set_download_budget(budget);
        std::string dir = tmpdir("ok");
        std::string out = dir + "/out.mp4";
        CHECK(fd.real_download(out, fc2_info()));
        CHECK(fs::exists(out));
        CHECK_EQ(fake.download_calls(), 1);
        auto sent = ws->sent_snapshot();
        std::printf("delegation heartbeats: %zu\n", sent.size());
        CHECK(sent.size() >= 3);  // first + beats while ffmpeg ran
        CHECK_EQ(sent[0], fc2_heartbeat_message(2));
        // The control token / ws URL never reaches ffmpeg argv.
        for (const auto& call : fake.calls)
            for (const auto& arg : call)
                CHECK(arg.find("SECRET") == std::string::npos);
        // Shared budget was charged by the delegated download.
        CHECK(budget->committed_bytes() > 0);
        // Heartbeat stopped when the download returned.
        std::this_thread::sleep_for(std::chrono::milliseconds(35));
        CHECK_EQ(ws->sent_snapshot().size(), sent.size());
    }

    // ---- ffmpeg failure propagates; heartbeat still stops ----
    {
        FakeRunner fake;
        fake.returncode = 1;
        auto ws = std::make_shared<FakeWebSocket>();
        FC2LiveFD fd(YdlHooks(), Value::object({}), nullptr,
                     fake.as_runner(), nullptr, ws);
        fd.set_heartbeat_interval(std::chrono::milliseconds(10));
        std::string dir = tmpdir("ffail");
        CHECK(!fd.real_download(dir + "/out.mp4", fc2_info()));
        size_t sent = ws->sent_snapshot().size();
        CHECK(sent >= 1);
        std::this_thread::sleep_for(std::chrono::milliseconds(35));
        CHECK_EQ(ws->sent_snapshot().size(), sent);
    }

    return test_finish("downloader_fc2");
}
