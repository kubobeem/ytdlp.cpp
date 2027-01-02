// WebSocket fragment downloader: port of
// yt_dlp/downloader/websocket.py (FFmpegSinkFD +
// WebSocketFragmentFD, protocol 'websocket_frag', FD_NAME
// 'web_socket_fragment').  Extractors (e.g. twitcasting) emit
// websocket_frag formats whose ws(s):// URL streams media
// fragments as WebSocket messages; upstream feeds every message
// payload into an ffmpeg stdin pipe (url='-') and lets ffmpeg
// mux it to the output file.  Before this port make_downloader
// returned nullptr for the protocol, so such formats could not
// be downloaded at all.
//
// Transport: the local libcurl cannot be relied on for the
// WebSocket protocol itself (measured on Ubuntu 24.04 /
// libcurl 8.5.0: no ws/wss in the protocol list, curl_ws_recv
// returns CURLE_NOT_BUILT_IN -- the experimental build flag is
// off in distro builds).  libcurl is therefore used only as a
// CONNECT_ONLY tunnel (dlopen, like http_curl_backend): it does
// DNS, TCP, TLS (for wss), proxy CONNECT and certificate
// verification, and this module speaks RFC 6455 over the raw
// byte stream (curl_easy_send/recv).  That keeps the frame
// layer identical on every platform instead of depending on
// how the system libcurl was built.  When libcurl is absent
// the download fails with an explicit error -- there is no
// silent fallback and no second hand-rolled TLS stack.
//
// Differences from Python (deliberate, fail-closed):
//  - Bounded receive: upstream loops `await ws.recv()` forever
//    with the websockets library's default 1 MiB message cap
//    and no total cap.  Here a single frame/message is capped
//    (kMaxMessageBytes), the handshake response is capped
//    (kMaxHandshakeBytes), and the total payload is capped by
//    max_filesize when set (enforced while streaming, before
//    the bytes reach ffmpeg, on top of ExternalFD's output
//    watchdog / -fs / post-download size check) and by
//    kTestFileSize in test mode.  With no max_filesize a live
//    stream still runs until the server closes or the user
//    interrupts, like upstream -- but every individual
//    allocation stays bounded and a stalled peer is cut off by
//    the socket_timeout idle limit instead of hanging forever.
//  - Protocol strictness: server frames must be unmasked,
//    RSV bits must be clear (no extensions are negotiated --
//    permessage-deflate is NOT offered, so a server that
//    insists on it fails the handshake check instead of
//    feeding compressed bytes to ffmpeg), control frames must
//    be unfragmented and <=125 bytes, ping is answered with
//    pong, close is echoed and ends the download cleanly
//    (upstream: ConnectionClosed propagates out of recv(),
//    is swallowed as OSError by FFmpegSinkFD, and ffmpeg
//    finishes the file -- same net effect), a fragmented
//    message is reassembled, text messages are written as
//    UTF-8 bytes exactly like upstream (invalid UTF-8 in a
//    text message is a protocol error, like websockets).
//  - The Sec-WebSocket-Accept value is verified against the
//    client key (SHA-1 + base64, RFC 6455 4.2.2); a non-101
//    response, a redirect, or a missing/invalid Upgrade /
//    Connection / Accept header fails closed.  Redirects are
//    not followed (upstream websockets.connect does not follow
//    them either).
//  - http_headers from the info dict are sent on the upgrade
//    request (upstream extra_headers), after validation:
//    hop-by-hop / handshake-owned headers (Host, Upgrade,
//    Connection, Sec-WebSocket-*, Content-Length, ...) are
//    dropped with a warning instead of smuggling a second
//    handshake, and CR/LF in a name or value is refused.
//    Jar cookies for the ws(s) URL are sent as a Cookie header
//    unless the caller supplied one (upstream passes only
//    http_headers; the cookie jar is this port's addition, and
//    it is scoped to the URL host by the jar itself).
//  - proxy / socket_timeout / source_address params are wired
//    into the libcurl tunnel (upstream ignores them: the
//    websockets library is called with headers only).  A proxy
//    scheme libcurl cannot tunnel through, or a missing
//    libcurl, is an explicit error, never a direct connection
//    the user did not ask for.
//  - ffmpeg is spawned through StreamingChild (a real stdin
//    pipe), not ProcessRunner: FFmpegFD::call_downloader's
//    piped-input path runs with empty stdin, which would
//    silently produce an empty file here.  The ffmpeg argv is
//    still built by FFmpegFD::ffmpeg_args with url='-' (the
//    FFmpegSinkFD info copy), so -fs caps, protocol whitelist
//    (pipe), muxer choice and downloader_options handling are
//    shared with the ffmpeg downloader.  No SIGINT is sent to
//    ourselves when the stream ends (upstream kills its own
//    process group to stop ffmpeg); closing ffmpeg's stdin is
//    the stop signal, and the size watchdog / timeouts bound
//    a wedged ffmpeg.
//  - to_stdout ('-') is supported: ffmpeg writes the muxed
//    stream to stdout, capped like other external downloaders
//    (ExternalFD real_download handles the rename/accounting).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "downloader_external.hpp"
#include "infodict.hpp"

namespace ytdlp {

// ---- RFC 6455 pure layer (fixture-tested, no I/O) ----

// One decoded frame header.  `payload_len` is the declared
// length; the payload itself is streamed, never buffered whole
// beyond kMaxMessageBytes.
struct WsFrameHeader {
    bool fin = false;
    int opcode = 0;  // 0 cont, 1 text, 2 binary, 8 close, 9 ping, 10 pong
    bool masked = false;
    uint64_t payload_len = 0;
    size_t header_len = 0;  // bytes consumed from the input
    uint8_t mask_key[4] = {0, 0, 0, 0};
};

// Parse a frame header from the front of `data`.  Returns
// nullopt when more bytes are needed; throws DownloadError on
// a protocol violation (RSV bits set, reserved opcode,
// non-minimal length encoding, control frame fragmented or
// over 125 bytes, 64-bit length with the high bit set).
std::optional<WsFrameHeader> ws_parse_frame_header(
    const uint8_t* data, size_t size);

// Build a client frame (always masked, per RFC 6455 5.3).
// `mask_key` is injected so tests are deterministic; the
// production caller passes random bytes.  Control payloads
// over 125 bytes are refused.
std::vector<uint8_t> ws_build_frame(int opcode, const uint8_t* payload,
                                    size_t size, const uint8_t mask_key[4],
                                    bool fin = true);

// Sec-WebSocket-Accept for a client key (RFC 6455 1.3:
// base64(SHA1(key + GUID))).  Exposed for tests.
std::string ws_accept_key(const std::string& client_key);

// True for a well-formed UTF-8 byte string (text messages).
bool ws_valid_utf8(const uint8_t* data, size_t size);

// Parsed ws(s) URL for the upgrade request.
struct WsUrl {
    bool tls = false;          // wss
    std::string host_header;   // Host: value (port when non-default)
    std::string target;        // path[?query], always starts with '/'
    std::string curl_url;      // http(s):// form for the libcurl tunnel
};
// Parse and validate a ws:// or wss:// URL.  Throws
// DownloadError on anything else (other schemes, userinfo --
// credentials belong in http_headers, not in a URL that gets
// logged -- control characters, missing host, bad port).
WsUrl ws_parse_url(const std::string& url);

// Build the HTTP/1.1 upgrade request.  `headers` are already
// validated/filtered by the caller.  Pure; exposed for tests.
std::string ws_build_handshake_request(
    const WsUrl& url, const std::string& client_key,
    const std::vector<std::pair<std::string, std::string>>& headers);

// Validate an upgrade response head (status line + headers,
// without the trailing CRLFCRLF).  Throws DownloadError unless
// it is a 101 with Upgrade: websocket, Connection: upgrade and
// a Sec-WebSocket-Accept matching `client_key`.  A
// Sec-WebSocket-Extensions header is refused (none offered).
void ws_check_handshake_response(const std::string& head,
                                 const std::string& client_key);

// ---- Transport seam ----

// Raw byte stream under the WebSocket layer.  Production:
// libcurl CONNECT_ONLY tunnel.  Tests: an in-memory fake, so
// no test touches a socket.  recv returns 0 on clean EOF,
// throws DownloadError on error/timeout.
struct WsTransport {
    virtual ~WsTransport() = default;
    virtual void send_all(const uint8_t* data, size_t size) = 0;
    virtual size_t recv_some(uint8_t* buf, size_t cap) = 0;
    // Best-effort close of the underlying connection (called
    // once the download ends or fails; must not throw).
    virtual void close() {}
};
using WsTransportPtr = std::unique_ptr<WsTransport>;
// Opens a transport for `url` (already parsed).  `params` is
// the downloader params (proxy / socket_timeout /
// source_address).  Throws DownloadError when the tunnel
// cannot be established.
using WsTransportFactory =
    std::function<WsTransportPtr(const WsUrl& url, const Value& params)>;

// Production factory: libcurl CONNECT_ONLY tunnel (dlopen).
// Throws an explicit DownloadError when libcurl is missing.
WsTransportPtr ws_open_curl_tunnel(const WsUrl& url, const Value& params);

// Sink for reassembled message payloads (ffmpeg stdin in
// production).  Returns false when the sink is gone (ffmpeg
// exited); the download then stops and fails.
using WsSink = std::function<bool(const uint8_t* data, size_t size)>;

struct WsStreamLimits {
    // Total payload bytes allowed (max_filesize / test cap);
    // nullopt = no total cap (live stream, upstream behaviour).
    std::optional<uint64_t> max_total_bytes;
    // Single message cap (websockets' default is 1 MiB; media
    // fragments can be larger, so this is more generous while
    // still bounding one allocation).
    uint64_t max_message_bytes = 64ull << 20;
    size_t max_handshake_bytes = 64u << 10;
};

struct WsStreamResult {
    uint64_t payload_bytes = 0;   // bytes handed to the sink
    uint64_t messages = 0;        // complete data messages
    bool closed_by_server = false;  // close frame received
    int close_code = -1;          // server close code, -1 = none
};

// Run the client side over an open transport: handshake, then
// stream message payloads to `sink` until close/EOF.  Ping is
// answered with pong; our close echo is sent on server close.
// Throws DownloadError on protocol violation, limit breach or
// transport error.  `client_key` / `mask_key_source` are
// injected for deterministic tests; production passes random
// values.  `headers` are the validated extra headers.
WsStreamResult ws_run_stream(
    WsTransport& transport, const WsUrl& url,
    const std::vector<std::pair<std::string, std::string>>& headers,
    const std::string& client_key,
    const std::function<void(uint8_t mask_key[4])>& mask_key_source,
    const WsStreamLimits& limits, const WsSink& sink);

// ---- Text-message client (niconico_live / fc2_live) ----

// One established WebSocket connection speaking whole text
// messages (upstream: WebSocketResponse send/recv).  send_text
// returns false on transport failure; recv_text returns nullopt
// on a clean close/EOF and throws DownloadError on a protocol
// violation or an over-cap message.  Ping is answered with pong
// inside recv_text.  close() is idempotent, thread-safe against
// a concurrent send_text, and unblocks a parked recv_text by
// closing the transport (best effort).
struct WsTextConnection {
    virtual ~WsTextConnection() = default;
    virtual bool send_text(const std::string& message) = 0;
    virtual std::optional<std::string> recv_text() = 0;
    virtual void close() = 0;
};
using WsTextConnectionPtr = std::shared_ptr<WsTextConnection>;

// Connect + handshake over the production curl tunnel (or an
// injected transport factory in tests).  `headers` are extra
// handshake headers (e.g. Origin); CR/LF or handshake-owned
// names fail closed.  Messages over `max_message_bytes` are a
// protocol error, never an unbounded allocation.
WsTextConnectionPtr ws_connect_text(
    const std::string& url,
    const std::vector<std::pair<std::string, std::string>>& headers,
    const Value& params, uint64_t max_message_bytes = 1ull << 20,
    WsTransportFactory factory = nullptr,
    const std::string& client_key_for_test = "");

// ---- Downloader ----

// FFmpegSinkFD + WebSocketFragmentFD.  Inherits ExternalFD so
// real_download (budget reservation, .part handling, size
// watchdog, rename, progress hooks) is shared; only
// call_downloader is overridden to stream into ffmpeg stdin.
class WebSocketFragmentFD : public ExternalFD {
public:
    WebSocketFragmentFD(YdlHooks hooks = YdlHooks(),
                        Value params = Value::object({}),
                        UrlOpener urlopen = nullptr,
                        ProcessRunner runner = default_process_runner(),
                        std::shared_ptr<YoutubeDLCookieJar> cookiejar = nullptr);
    std::string fd_name() const override { return "web_socket_fragment"; }
    std::string get_basename() const override {
        return "web_socket_fragment";
    }
    std::vector<std::string> supported_protocols() const override {
        return {"websocket_frag"};
    }
    ExternalFeatures supported_features() const override {
        return {true, false};  // to_stdout, not multiple formats
    }

    int call_downloader(const std::string& tmpfilename,
                        const Value& info_dict) override;
    // No _make_cmd upstream either (the sink runs ffmpeg
    // itself); throws if called, like FFmpegFD.
    std::vector<std::string> make_cmd(const std::string& tmpfilename,
                                      const Value& info_dict) override;

    // Test seams (production defaults in the constructor):
    // transport factory and ffmpeg spawner.  The spawner
    // receives the full ffmpeg argv and returns the sink +
    // a finisher that closes stdin and returns the exit code.
    struct FfmpegSink {
        WsSink write;
        std::function<int()> finish;  // close stdin, wait, exit code
    };
    using FfmpegSpawner =
        std::function<std::optional<FfmpegSink>(
            const std::vector<std::string>& argv, const Value& info_dict)>;
    void set_transport_factory(WsTransportFactory factory) {
        transport_factory_ = std::move(factory);
    }
    void set_ffmpeg_spawner(FfmpegSpawner spawner) {
        ffmpeg_spawner_ = std::move(spawner);
    }
    // Deterministic handshake/mask keys for tests.
    void set_client_key_for_test(std::string key) {
        client_key_for_test_ = std::move(key);
    }

private:
    WsTransportFactory transport_factory_;
    FfmpegSpawner ffmpeg_spawner_;
    std::string client_key_for_test_;
};

}  // namespace ytdlp
