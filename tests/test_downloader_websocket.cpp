// Tests for downloader_websocket (WebSocketFragmentFD, protocol
// websocket_frag).  No sockets, no real ffmpeg: the transport is
// an in-memory fake serving scripted server bytes, the ffmpeg
// sink is a fake spawner, and availability probes go through a
// fake ProcessRunner.  Frame/handshake expectations are RFC 6455
// examples and hand-built fixtures.
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <string>
#include <vector>

#include <unistd.h>

#include "downloader_registry.hpp"
#include "downloader_websocket.hpp"
#include "test_common.hpp"

using namespace ytdlp;

namespace {

const char* kClientKey = "dGhlIHNhbXBsZSBub25jZQ==";  // RFC 6455 1.3
const char* kAccept = "s3pPLMBiTxaQ9kYGzzhZRbK+xOo=";

// Unmasked server frame.
std::vector<uint8_t> server_frame(int opcode, const std::string& payload,
                                  bool fin = true) {
    std::vector<uint8_t> out;
    out.push_back((uint8_t)((fin ? 0x80 : 0) | opcode));
    if (payload.size() < 126) {
        out.push_back((uint8_t)payload.size());
    } else if (payload.size() <= 0xffff) {
        out.push_back(126);
        out.push_back((uint8_t)(payload.size() >> 8));
        out.push_back((uint8_t)payload.size());
    } else {
        out.push_back(127);
        for (int i = 7; i >= 0; --i)
            out.push_back((uint8_t)((uint64_t)payload.size() >> (8 * i)));
    }
    out.insert(out.end(), payload.begin(), payload.end());
    return out;
}

std::string handshake_response(const std::string& accept = kAccept) {
    return "HTTP/1.1 101 Switching Protocols\r\n"
           "Upgrade: websocket\r\n"
           "Connection: Upgrade\r\n"
           "Sec-WebSocket-Accept: " +
           accept + "\r\n\r\n";
}

struct FakeTransport : WsTransport {
    std::vector<uint8_t> inbound;
    size_t pos = 0;
    size_t chunk = 65536;  // recv granularity (test split reads)
    std::string sent;
    bool closed = false;

    void feed(const std::string& s) {
        inbound.insert(inbound.end(), s.begin(), s.end());
    }
    void feed(const std::vector<uint8_t>& v) {
        inbound.insert(inbound.end(), v.begin(), v.end());
    }
    void send_all(const uint8_t* data, size_t size) override {
        sent.append((const char*)data, size);
    }
    size_t recv_some(uint8_t* buf, size_t cap) override {
        size_t n = std::min({cap, chunk, inbound.size() - pos});
        std::memcpy(buf, inbound.data() + pos, n);
        pos += n;
        return n;
    }
    void close() override { closed = true; }
    // Sent bytes after the handshake request head.
    std::string sent_frames() const {
        size_t p = sent.find("\r\n\r\n");
        return p == std::string::npos ? "" : sent.substr(p + 4);
    }
};

void fixed_mask(uint8_t mask[4]) {
    mask[0] = 0x37;
    mask[1] = 0xfa;
    mask[2] = 0x21;
    mask[3] = 0x3d;
}

struct StreamRun {
    WsStreamResult result;
    std::string sink_data;
    std::shared_ptr<FakeTransport> transport;
};

StreamRun run_stream(FakeTransport& fake, const WsStreamLimits& limits = {}) {
    WsUrl url = ws_parse_url("wss://example.com/live?token=abc");
    StreamRun run;
    run.result = ws_run_stream(
        fake, url, {{"X-Custom", "1"}}, kClientKey, fixed_mask, limits,
        [&run](const uint8_t* data, size_t size) {
            run.sink_data.append((const char*)data, size);
            return true;
        });
    return run;
}

const char* kFfmpegBanner =
    "ffmpeg version 6.0 Copyright (c) 2000-2023 the FFmpeg developers\n"
    "  libavformat    60.  3.100 / 60.  3.100\n";

ProcessRunner fake_runner(bool ffmpeg_missing = false) {
    return [ffmpeg_missing](const std::vector<std::string>& cmd,
                            const ProcessOptions&) {
        ProcessResult r;
        r.returncode = 0;
        if (!cmd.empty() && cmd[0].find("ffmpeg") != std::string::npos) {
            if (ffmpeg_missing) {
                r.returncode = -1;
            } else if (cmd.size() > 1 && cmd[1] == "-bsfs") {
                r.stdout_text = kFfmpegBanner;
            }
        }
        return r;
    };
}

std::string tmpdir() {
    std::string dir = "/tmp/ws_frag_" + std::to_string((long long)getpid());
    std::string cmd = "mkdir -p " + dir;
    (void)std::system(cmd.c_str());
    return dir;
}

std::string read_file(const std::string& path) {
    FILE* f = std::fopen(path.c_str(), "rb");
    if (!f) return "<missing>";
    std::string out;
    char buf[4096];
    size_t n;
    while ((n = std::fread(buf, 1, sizeof buf, f)) > 0) out.append(buf, n);
    std::fclose(f);
    return out;
}

Value ws_info(const std::string& url) {
    return Value::object({
        {"id", Value("vid1")},
        {"title", Value("Live")},
        {"ext", Value("mp4")},
        {"protocol", Value("websocket_frag")},
        {"url", Value(url)},
        {"is_live", Value(true)},
    });
}

}  // namespace

int main() {
    // ---- pure: accept key (RFC 6455 1.3 example) ----
    CHECK_EQ(ws_accept_key(kClientKey), std::string(kAccept));

    // ---- pure: client frame build (RFC 6455 5.7 example) ----
    {
        uint8_t mask[4] = {0x37, 0xfa, 0x21, 0x3d};
        auto frame = ws_build_frame(1, (const uint8_t*)"Hello", 5, mask);
        CHECK_EQ(hex_str(frame), std::string("818537fa213d7f9f4d5158"));
        // 126 / 127 length forms round-trip through the parser.
        std::string big(300, 'x');
        auto f2 = ws_build_frame(2, (const uint8_t*)big.data(), big.size(),
                                 mask);
        auto h2 = ws_parse_frame_header(f2.data(), f2.size());
        CHECK(h2 && h2->payload_len == 300 && h2->masked && h2->fin);
        std::string huge(70000, 'y');
        auto f3 = ws_build_frame(2, (const uint8_t*)huge.data(), huge.size(),
                                 mask);
        auto h3 = ws_parse_frame_header(f3.data(), f3.size());
        CHECK(h3 && h3->payload_len == 70000);
        CHECK_THROWS(ws_build_frame(9, (const uint8_t*)big.data(), 200, mask));
    }

    // ---- pure: frame header parsing / rejection ----
    {
        auto f = server_frame(2, "abc");
        auto h = ws_parse_frame_header(f.data(), f.size());
        CHECK(h && h->opcode == 2 && h->payload_len == 3 && !h->masked &&
              h->header_len == 2);
        CHECK(!ws_parse_frame_header(f.data(), 1));  // incomplete
        std::vector<uint8_t> ext = {0x82, 126, 0x01};  // incomplete ext len
        CHECK(!ws_parse_frame_header(ext.data(), ext.size()));
        std::vector<uint8_t> rsv = {0xc2, 0x00};
        CHECK_THROWS(ws_parse_frame_header(rsv.data(), rsv.size()));
        std::vector<uint8_t> reserved = {0x83, 0x00};
        CHECK_THROWS(ws_parse_frame_header(reserved.data(), reserved.size()));
        std::vector<uint8_t> frag_ping = {0x09, 0x00};
        CHECK_THROWS(ws_parse_frame_header(frag_ping.data(), frag_ping.size()));
        std::vector<uint8_t> big_ping = {0x89, 126, 0x00, 0x7e};
        CHECK_THROWS(ws_parse_frame_header(big_ping.data(), big_ping.size()));
        std::vector<uint8_t> nonminimal = {0x82, 126, 0x00, 0x05};
        CHECK_THROWS(ws_parse_frame_header(nonminimal.data(),
                                           nonminimal.size()));
        std::vector<uint8_t> highbit = {0x82, 127, 0x80, 0, 0, 0, 0, 0, 0, 0};
        CHECK_THROWS(ws_parse_frame_header(highbit.data(), highbit.size()));
    }

    // ---- pure: UTF-8 validation ----
    CHECK(ws_valid_utf8((const uint8_t*)"hello", 5));
    CHECK(ws_valid_utf8((const uint8_t*)"\xe3\x81\x82", 3));       // あ
    CHECK(ws_valid_utf8((const uint8_t*)"\xf0\x9f\x90\xb1", 4));   // 🐱
    CHECK(!ws_valid_utf8((const uint8_t*)"\xff", 1));
    CHECK(!ws_valid_utf8((const uint8_t*)"\xc0\x80", 2));          // overlong
    CHECK(!ws_valid_utf8((const uint8_t*)"\xed\xa0\x80", 3));      // surrogate
    CHECK(!ws_valid_utf8((const uint8_t*)"\xe3\x81", 2));          // truncated

    // ---- pure: URL parsing ----
    {
        WsUrl u = ws_parse_url("wss://example.com/live?token=abc#frag");
        CHECK(u.tls);
        CHECK_EQ(u.host_header, std::string("example.com"));
        CHECK_EQ(u.target, std::string("/live?token=abc"));
        CHECK_EQ(u.curl_url,
                 std::string("https://example.com/live?token=abc#frag"));
        WsUrl u2 = ws_parse_url("ws://127.0.0.1:8080");
        CHECK(!u2.tls);
        CHECK_EQ(u2.host_header, std::string("127.0.0.1:8080"));
        CHECK_EQ(u2.target, std::string("/"));
        WsUrl u3 = ws_parse_url("wss://example.com:443/x");
        CHECK_EQ(u3.host_header, std::string("example.com"));
        CHECK_THROWS(ws_parse_url("https://example.com/x"));
        CHECK_THROWS(ws_parse_url("wss://user:pass@example.com/x"));
        CHECK_THROWS(ws_parse_url("wss:///x"));
        CHECK_THROWS(ws_parse_url("wss://example.com:99999/x"));
        CHECK_THROWS(ws_parse_url("wss://exa mple.com/x"));
    }

    // ---- pure: handshake request/response ----
    {
        WsUrl u = ws_parse_url("wss://example.com/live");
        std::string req = ws_build_handshake_request(u, kClientKey,
                                                     {{"X-Custom", "1"}});
        CHECK(req.rfind("GET /live HTTP/1.1\r\n", 0) == 0);
        CHECK(req.find("Host: example.com\r\n") != std::string::npos);
        CHECK(req.find("Sec-WebSocket-Key: " + std::string(kClientKey)) !=
              std::string::npos);
        CHECK(req.find("X-Custom: 1\r\n") != std::string::npos);

        std::string head = handshake_response();
        head = head.substr(0, head.size() - 4);
        bool ok = true;
        try {
            ws_check_handshake_response(head, kClientKey);
        } catch (...) {
            ok = false;
        }
        CHECK(ok);
        CHECK_THROWS(ws_check_handshake_response(
            "HTTP/1.1 403 Forbidden\r\nContent-Length: 0", kClientKey));
        CHECK_THROWS(ws_check_handshake_response(
            "HTTP/1.1 302 Found\r\nLocation: wss://elsewhere/", kClientKey));
        std::string bad_accept = handshake_response("AAAA");
        CHECK_THROWS(ws_check_handshake_response(
            bad_accept.substr(0, bad_accept.size() - 4), kClientKey));
        CHECK_THROWS(ws_check_handshake_response(
            "HTTP/1.1 101 Switching Protocols\r\nUpgrade: websocket\r\n"
            "Connection: Upgrade\r\nSec-WebSocket-Accept: " +
                std::string(kAccept) +
                "\r\nSec-WebSocket-Extensions: permessage-deflate",
            kClientKey));
        CHECK_THROWS(ws_check_handshake_response(
            "HTTP/1.1 101 Switching Protocols\r\nConnection: Upgrade\r\n"
            "Sec-WebSocket-Accept: " +
                std::string(kAccept),
            kClientKey));
    }

    // ---- stream: binary + text + close ----
    {
        FakeTransport fake;
        fake.feed(handshake_response());
        fake.feed(server_frame(2, "FRAG1"));
        fake.feed(server_frame(1, "text"));
        fake.feed(server_frame(8, std::string("\x03\xe8", 2)));  // 1000
        StreamRun run = run_stream(fake);
        CHECK_EQ(run.sink_data, std::string("FRAG1text"));
        CHECK_EQ(run.result.messages, (uint64_t)2);
        CHECK_EQ(run.result.payload_bytes, (uint64_t)9);
        CHECK(run.result.closed_by_server);
        CHECK_EQ(run.result.close_code, 1000);
        // Request carried the extra header; close was echoed
        // (masked client close frame after the request head).
        CHECK(fake.sent.find("X-Custom: 1\r\n") != std::string::npos);
        std::string frames = fake.sent_frames();
        CHECK(frames.size() == 8 && (uint8_t)frames[0] == 0x88);
    }

    // ---- stream: fragmentation + interleaved ping, split reads ----
    {
        FakeTransport fake;
        fake.chunk = 3;  // force partial header/payload reads
        fake.feed(handshake_response());
        fake.feed(server_frame(2, "AB", false));
        fake.feed(server_frame(9, "pi"));
        fake.feed(server_frame(0, "CD", false));
        fake.feed(server_frame(0, "EF"));
        // EOF without close frame: clean finish (upstream parity).
        StreamRun run = run_stream(fake);
        CHECK_EQ(run.sink_data, std::string("ABCDEF"));
        CHECK_EQ(run.result.messages, (uint64_t)1);
        CHECK(!run.result.closed_by_server);
        std::string frames = fake.sent_frames();
        CHECK(frames.size() == 8 && (uint8_t)frames[0] == 0x8a);  // pong
    }

    // ---- stream: UTF-8 split across frames ok, invalid refused ----
    {
        FakeTransport fake;
        fake.feed(handshake_response());
        fake.feed(server_frame(1, "\xe3\x81", false));
        fake.feed(server_frame(0, "\x82"));
        StreamRun run = run_stream(fake);
        CHECK_EQ(run.sink_data, std::string("\xe3\x81\x82"));

        FakeTransport bad;
        bad.feed(handshake_response());
        bad.feed(server_frame(1, "\xff\xfe"));
        CHECK_THROWS(run_stream(bad));
    }

    // ---- stream: protocol violations fail closed ----
    {
        FakeTransport masked;
        masked.feed(handshake_response());
        uint8_t mask[4] = {1, 2, 3, 4};
        masked.feed(ws_build_frame(2, (const uint8_t*)"x", 1, mask));
        CHECK_THROWS(run_stream(masked));

        FakeTransport stray_cont;
        stray_cont.feed(handshake_response());
        stray_cont.feed(server_frame(0, "x"));
        CHECK_THROWS(run_stream(stray_cont));

        FakeTransport close_mid;
        close_mid.feed(handshake_response());
        close_mid.feed(server_frame(2, "AB", false));
        close_mid.feed(server_frame(8, ""));
        CHECK_THROWS(run_stream(close_mid));

        FakeTransport refused;
        refused.feed("HTTP/1.1 401 Unauthorized\r\n\r\n");
        CHECK_THROWS(run_stream(refused));
    }

    // ---- stream: caps (no unbounded receive) ----
    {
        FakeTransport big_msg;
        big_msg.feed(handshake_response());
        big_msg.feed(server_frame(2, std::string(100, 'x')));
        WsStreamLimits limits;
        limits.max_message_bytes = 10;
        bool sink_called = false;
        WsUrl url = ws_parse_url("wss://example.com/live");
        CHECK_THROWS(ws_run_stream(
            big_msg, url, {}, kClientKey, fixed_mask, limits,
            [&sink_called](const uint8_t*, size_t) {
                sink_called = true;
                return true;
            }));
        CHECK(!sink_called);

        FakeTransport total;
        total.feed(handshake_response());
        total.feed(server_frame(2, std::string(8, 'a')));
        total.feed(server_frame(2, std::string(8, 'b')));
        WsStreamLimits total_limits;
        total_limits.max_total_bytes = 10;
        CHECK_THROWS(run_stream(total, total_limits));

        FakeTransport huge_head;
        huge_head.feed("HTTP/1.1 101 Switching Protocols\r\nX-Pad: " +
                       std::string(70000, 'p'));
        CHECK_THROWS(run_stream(huge_head));
    }

    // ---- registry wiring ----
    {
        Value no_params = Value::object({});
        auto fd = make_downloader("websocket_frag", YdlHooks(), no_params,
                                  nullptr, fake_runner());
        CHECK(fd != nullptr);
        CHECK_EQ(fd->fd_name(), std::string("web_socket_fragment"));
        CHECK_EQ(get_suitable_downloader_name(
                     ws_info("wss://example.com/live"), no_params, "",
                     false, fake_runner()),
                 std::string("websocket_frag"));
        CHECK_EQ(shorten_protocol_name("websocket_frag"),
                 std::string("WSfrag"));
    }

    // ---- downloader: explicit failures, no silent wiring ----
    {
        std::string dir = tmpdir();
        bool spawned = false;
        auto no_spawn =
            [&spawned](const std::vector<std::string>&, const Value&)
            -> std::optional<WebSocketFragmentFD::FfmpegSink> {
            spawned = true;
            return std::nullopt;
        };
        // ffmpeg missing: explicit failure.
        WebSocketFragmentFD fd2(YdlHooks(), Value::object({}), nullptr,
                                fake_runner(true));
        fd2.set_ffmpeg_spawner(no_spawn);
        auto [ret3, dl3] =
            fd2.download(dir + "/c.mp4", ws_info("wss://example.com/live"));
        CHECK(!ret3); (void)dl3;
        CHECK(!spawned);
        // Bad scheme: refused before spawning ffmpeg.
        WebSocketFragmentFD fd(YdlHooks(), Value::object({}), nullptr,
                               fake_runner());
        fd.set_ffmpeg_spawner(no_spawn);
        auto [ret1, dl1] =
            fd.download(dir + "/a.mp4", ws_info("https://example.com/x"));
        CHECK(!ret1); (void)dl1;
        CHECK(!spawned);
        // CRLF header value: refused before spawning.
        Value info = ws_info("wss://example.com/live");
        info.set("http_headers",
                 Value::object({{"X-Bad", Value("a\r\nInjected: 1")}}));
        auto [ret2, dl2] = fd.download(dir + "/b.mp4", info);
        CHECK(!ret2); (void)dl2;
        CHECK(!spawned);
    }

    // ---- downloader: end-to-end with fakes ----
    {
        std::string dir = tmpdir();
        std::string out = dir + "/out.mp4";
        std::vector<std::string> seen_argv;
        auto transport = std::make_shared<FakeTransport>();
        transport->feed(handshake_response());
        transport->feed(server_frame(2, "MEDIA-DATA"));
        transport->feed(server_frame(8, ""));

        WebSocketFragmentFD fd(YdlHooks(), Value::object({}), nullptr,
                               fake_runner());
        fd.set_client_key_for_test(kClientKey);
        fd.set_transport_factory(
            [transport](const WsUrl&, const Value&) -> WsTransportPtr {
                // Hand the fake over via a non-owning wrapper:
                // the test keeps inspecting it afterwards.
                struct Borrowed : WsTransport {
                    std::shared_ptr<FakeTransport> inner;
                    void send_all(const uint8_t* d, size_t n) override {
                        inner->send_all(d, n);
                    }
                    size_t recv_some(uint8_t* b, size_t c) override {
                        return inner->recv_some(b, c);
                    }
                    void close() override { inner->close(); }
                };
                auto w = std::make_unique<Borrowed>();
                w->inner = transport;
                return w;
            });
        std::string tmp_path = out + ".part";
        fd.set_ffmpeg_spawner(
            [&seen_argv, tmp_path](const std::vector<std::string>& argv,
                                   const Value&)
                -> std::optional<WebSocketFragmentFD::FfmpegSink> {
                seen_argv = argv;
                auto buf = std::make_shared<std::string>();
                WebSocketFragmentFD::FfmpegSink sink;
                sink.write = [buf](const uint8_t* d, size_t n) {
                    buf->append((const char*)d, n);
                    return true;
                };
                sink.finish = [buf, tmp_path]() {
                    FILE* f = std::fopen(tmp_path.c_str(), "wb");
                    if (f) {
                        std::fwrite(buf->data(), 1, buf->size(), f);
                        std::fclose(f);
                    }
                    return 0;
                };
                return sink;
            });
        Value info = ws_info("wss://example.com/live");
        info.set("http_headers",
                 Value::object({{"X-Token", Value("secret")},
                                {"Host", Value("evil.example")}}));
        auto [ret, downloaded] = fd.download(out, info);
        CHECK(ret);
        CHECK(downloaded);
        CHECK_EQ(read_file(out), std::string("MEDIA-DATA"));
        // ffmpeg argv: stdin input, pipe-only whitelist.
        bool has_pipe_input = false, has_whitelist = false;
        for (size_t i = 0; i + 1 < seen_argv.size(); ++i) {
            if (seen_argv[i] == "-i" && seen_argv[i + 1] == "-")
                has_pipe_input = true;
            if (seen_argv[i] == "-protocol_whitelist" &&
                seen_argv[i + 1] == "pipe")
                has_whitelist = true;
        }
        CHECK(has_pipe_input);
        CHECK(has_whitelist);
        // Extra header sent, smuggled Host dropped.
        CHECK(transport->sent.find("X-Token: secret\r\n") !=
              std::string::npos);
        CHECK(transport->sent.find("evil.example") == std::string::npos);
        CHECK(transport->sent.find("Host: example.com\r\n") !=
              std::string::npos);
    }

    // ---- downloader: max_filesize caps the payload ----
    {
        std::string dir = tmpdir();
        auto transport = std::make_shared<FakeTransport>();
        transport->feed(handshake_response());
        transport->feed(server_frame(2, std::string(100, 'x')));
        Value params = Value::object({{"max_filesize", Value(10.0)}});
        WebSocketFragmentFD fd(YdlHooks(), params, nullptr, fake_runner());
        fd.set_client_key_for_test(kClientKey);
        fd.set_transport_factory(
            [transport](const WsUrl&, const Value&) -> WsTransportPtr {
                struct Borrowed : WsTransport {
                    std::shared_ptr<FakeTransport> inner;
                    void send_all(const uint8_t* d, size_t n) override {
                        inner->send_all(d, n);
                    }
                    size_t recv_some(uint8_t* b, size_t c) override {
                        return inner->recv_some(b, c);
                    }
                    void close() override { inner->close(); }
                };
                auto w = std::make_unique<Borrowed>();
                w->inner = transport;
                return w;
            });
        std::string tmp_path = dir + "/capped.mp4.part";
        fd.set_ffmpeg_spawner(
            [tmp_path](const std::vector<std::string>&, const Value&)
                -> std::optional<WebSocketFragmentFD::FfmpegSink> {
                auto buf = std::make_shared<std::string>();
                WebSocketFragmentFD::FfmpegSink sink;
                sink.write = [buf](const uint8_t* d, size_t n) {
                    buf->append((const char*)d, n);
                    return true;
                };
                sink.finish = [buf, tmp_path]() {
                    FILE* f = std::fopen(tmp_path.c_str(), "wb");
                    if (f) {
                        std::fwrite(buf->data(), 1, buf->size(), f);
                        std::fclose(f);
                    }
                    return 0;
                };
                return sink;
            });
        auto [ret, downloaded] =
            fd.download(dir + "/capped.mp4", ws_info("wss://example.com/live"));
        CHECK(!ret); (void)downloaded;
    }

    // ---- ws_connect_text (niconico_live / fc2_live transport) ----
    {
        auto transport = std::make_shared<FakeTransport>();
        transport->feed(handshake_response());
        transport->feed(server_frame(9, "hi"));            // ping
        transport->feed(server_frame(1, "{\"type\":", false));
        transport->feed(server_frame(0, "\"ping\"}"));    // fragmented
        transport->feed(server_frame(1, "second"));
        transport->feed(server_frame(8, std::string("\x03\xe8", 2)));
        struct Borrowed : WsTransport {
            std::shared_ptr<FakeTransport> inner;
            void send_all(const uint8_t* d, size_t n) override {
                inner->send_all(d, n);
            }
            size_t recv_some(uint8_t* b, size_t c) override {
                return inner->recv_some(b, c);
            }
            void close() override { inner->close(); }
        };
        auto client = ws_connect_text(
            "wss://example.com/live",
            {{"Origin", "https://live.example.com"}}, Value::object({}),
            1ull << 20,
            [transport](const WsUrl&, const Value&) -> WsTransportPtr {
                auto w = std::make_unique<Borrowed>();
                w->inner = transport;
                return w;
            },
            kClientKey);
        CHECK(transport->sent.find("Origin: https://live.example.com") !=
              std::string::npos);
        CHECK(client->send_text("{\"type\":\"pong\"}"));
        auto first = client->recv_text();  // ping answered inside
        CHECK(first && *first == "{\"type\":\"ping\"}");
        auto second = client->recv_text();
        CHECK(second && *second == "second");
        CHECK(!client->recv_text());  // close frame -> nullopt
        // Sent frames: masked text + pong + close echo, in order.
        std::string frames = transport->sent_frames();
        CHECK(frames.size() > 2);
        CHECK_EQ((int)(uint8_t)frames[0] & 0x0f, 1);
        client->close();
        CHECK(transport->closed);
        CHECK(!client->send_text("after close"));
    }
    {
        // Over-cap message fails closed.
        auto transport = std::make_shared<FakeTransport>();
        transport->feed(handshake_response());
        transport->feed(server_frame(1, std::string(100, 'x')));
        struct Borrowed : WsTransport {
            std::shared_ptr<FakeTransport> inner;
            void send_all(const uint8_t* d, size_t n) override {
                inner->send_all(d, n);
            }
            size_t recv_some(uint8_t* b, size_t c) override {
                return inner->recv_some(b, c);
            }
            void close() override { inner->close(); }
        };
        auto client = ws_connect_text(
            "wss://example.com/live", {}, Value::object({}), 16,
            [transport](const WsUrl&, const Value&) -> WsTransportPtr {
                auto w = std::make_unique<Borrowed>();
                w->inner = transport;
                return w;
            },
            kClientKey);
        bool threw = false;
        try {
            (void)client->recv_text();
        } catch (const std::exception&) {
            threw = true;
        }
        CHECK(threw);
    }

    return test_finish("downloader_websocket");
}
