// Port of yt_dlp/downloader/websocket.py (see
// downloader_websocket.hpp for the design and the deliberate
// differences from upstream).
#include "downloader_websocket.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>
#include <mutex>
#include <random>
#include <thread>

#include <openssl/evp.h>

#include "cookies.hpp"  // base64_encode_bytes
#include "http_internal.hpp"  // ca_bundle_path / executable_dir_impl
#include "pp_ffmpeg.hpp"
#include "process_runner.hpp"
#include "utils_errors.hpp"
#include "utils_networking.hpp"

#if defined(__unix__) || defined(__APPLE__)
#include <dlfcn.h>
#define YTDLP_WS_POSIX 1
#endif
#if defined(_WIN32) || defined(__CYGWIN__)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#endif

namespace ytdlp {
namespace {

[[noreturn]] void ws_fail(const std::string& msg) {
    throw DownloadError("websocket_frag: " + msg);
}

std::string lower_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return (char)std::tolower(c); });
    return s;
}

std::string trim_ows(const std::string& s) {
    size_t b = s.find_first_not_of(" \t");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t");
    return s.substr(b, e - b + 1);
}

// Case-insensitive token membership in a comma-separated header
// value ("keep-alive, Upgrade" contains "upgrade").
bool header_has_token(const std::string& value, const std::string& token) {
    size_t start = 0;
    while (start <= value.size()) {
        size_t comma = value.find(',', start);
        std::string part = lower_str(trim_ows(value.substr(
            start, comma == std::string::npos ? std::string::npos
                                              : comma - start)));
        if (part == token) return true;
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return false;
}

}  // namespace

// ---- pure frame layer ----

std::optional<WsFrameHeader> ws_parse_frame_header(const uint8_t* data,
                                                   size_t size) {
    if (size < 2) return std::nullopt;
    WsFrameHeader h;
    uint8_t b0 = data[0], b1 = data[1];
    h.fin = (b0 & 0x80) != 0;
    if (b0 & 0x70)
        ws_fail("frame with RSV bits set (no extensions negotiated)");
    h.opcode = b0 & 0x0f;
    if (!(h.opcode <= 2 || (h.opcode >= 8 && h.opcode <= 10)))
        ws_fail("reserved opcode " + std::to_string(h.opcode));
    h.masked = (b1 & 0x80) != 0;
    uint64_t len = b1 & 0x7f;
    size_t pos = 2;
    if (len == 126) {
        if (size < pos + 2) return std::nullopt;
        len = ((uint64_t)data[pos] << 8) | data[pos + 1];
        pos += 2;
        if (len < 126)
            ws_fail("non-minimal frame length encoding");
    } else if (len == 127) {
        if (size < pos + 8) return std::nullopt;
        if (data[pos] & 0x80)
            ws_fail("frame length with high bit set");
        len = 0;
        for (int i = 0; i < 8; ++i) len = (len << 8) | data[pos + i];
        pos += 8;
        if (len < 65536)
            ws_fail("non-minimal frame length encoding");
    }
    if (h.opcode >= 8) {
        if (!h.fin) ws_fail("fragmented control frame");
        if (len > 125) ws_fail("control frame payload over 125 bytes");
    }
    if (h.masked) {
        if (size < pos + 4) return std::nullopt;
        std::memcpy(h.mask_key, data + pos, 4);
        pos += 4;
    }
    h.payload_len = len;
    h.header_len = pos;
    return h;
}

std::vector<uint8_t> ws_build_frame(int opcode, const uint8_t* payload,
                                    size_t size, const uint8_t mask_key[4],
                                    bool fin) {
    if (opcode >= 8 && size > 125)
        ws_fail("refusing to build oversized control frame");
    std::vector<uint8_t> out;
    out.reserve(size + 14);
    out.push_back((uint8_t)((fin ? 0x80 : 0x00) | (opcode & 0x0f)));
    if (size < 126) {
        out.push_back((uint8_t)(0x80 | size));
    } else if (size <= 0xffff) {
        out.push_back(0x80 | 126);
        out.push_back((uint8_t)(size >> 8));
        out.push_back((uint8_t)size);
    } else {
        out.push_back(0x80 | 127);
        for (int i = 7; i >= 0; --i)
            out.push_back((uint8_t)((uint64_t)size >> (8 * i)));
    }
    out.insert(out.end(), mask_key, mask_key + 4);
    for (size_t i = 0; i < size; ++i)
        out.push_back((uint8_t)(payload[i] ^ mask_key[i & 3]));
    return out;
}

std::string ws_accept_key(const std::string& client_key) {
    static const char* kGuid = "258EAFA5-E914-47DA-95CA-C5AB0DC85B11";
    std::string material = client_key + kGuid;
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int digest_len = 0;
    if (!EVP_Digest(material.data(), material.size(), digest, &digest_len,
                    EVP_sha1(), nullptr))
        ws_fail("SHA-1 failed for Sec-WebSocket-Accept");
    return base64_encode_bytes(
        Bytes(digest, digest + digest_len));
}

bool ws_valid_utf8(const uint8_t* data, size_t size) {
    size_t i = 0;
    while (i < size) {
        uint8_t c = data[i];
        if (c < 0x80) {
            ++i;
            continue;
        }
        uint32_t cp;
        size_t extra;
        if ((c & 0xe0) == 0xc0) {
            cp = c & 0x1f;
            extra = 1;
            if (cp < 2) return false;  // overlong
        } else if ((c & 0xf0) == 0xe0) {
            cp = c & 0x0f;
            extra = 2;
        } else if ((c & 0xf8) == 0xf0) {
            cp = c & 0x07;
            extra = 3;
            if (cp > 4) return false;
        } else {
            return false;
        }
        if (i + extra >= size) return false;
        for (size_t j = 1; j <= extra; ++j) {
            uint8_t cc = data[i + j];
            if ((cc & 0xc0) != 0x80) return false;
            cp = (cp << 6) | (cc & 0x3f);
        }
        if (extra == 2 && cp < 0x800) return false;    // overlong
        if (extra == 3 && cp < 0x10000) return false;  // overlong
        if (cp > 0x10ffff) return false;
        if (cp >= 0xd800 && cp <= 0xdfff) return false;  // surrogate
        i += extra + 1;
    }
    return true;
}

// ---- URL / handshake ----

WsUrl ws_parse_url(const std::string& url) {
    for (unsigned char c : url) {
        if (c <= 0x20 || c == 0x7f)
            ws_fail("control/space character in URL");
    }
    size_t scheme_end = url.find("://");
    if (scheme_end == std::string::npos)
        ws_fail("URL has no scheme: " + url.substr(0, 64));
    std::string scheme = lower_str(url.substr(0, scheme_end));
    WsUrl out;
    if (scheme == "ws") {
        out.tls = false;
    } else if (scheme == "wss") {
        out.tls = true;
    } else {
        ws_fail("unsupported scheme '" + scheme +
                "' (websocket_frag needs ws:// or wss://)");
    }
    std::string rest = url.substr(scheme_end + 3);
    // Authority ends at the first '/', '?' or '#'.
    size_t auth_end = rest.find_first_of("/?#");
    std::string authority = rest.substr(0, auth_end);
    std::string tail =
        auth_end == std::string::npos ? "" : rest.substr(auth_end);
    if (authority.empty()) ws_fail("URL has no host");
    if (authority.find('@') != std::string::npos)
        ws_fail("userinfo in websocket URL is not supported "
                "(pass credentials via http_headers)");
    // Reuse the shared authority parser on the http(s) form so
    // host/port validation can never disagree with the fetcher.
    out.curl_url = std::string(out.tls ? "https://" : "http://") + rest;
    UrlAuthority auth = parse_url_authority(out.curl_url);
    if (!auth.valid) ws_fail("unparseable URL authority: " + authority);
    long default_port = out.tls ? 443 : 80;
    out.host_header = auth.host;
    if (auth.port > 0 && auth.port != default_port)
        out.host_header += ":" + std::to_string(auth.port);
    // Target: path[?query]; the fragment is never sent.
    std::string target = tail;
    size_t hash = target.find('#');
    if (hash != std::string::npos) target = target.substr(0, hash);
    if (target.empty()) target = "/";
    if (target[0] == '?') target = "/" + target;
    out.target = target;
    return out;
}

std::string ws_build_handshake_request(
    const WsUrl& url, const std::string& client_key,
    const std::vector<std::pair<std::string, std::string>>& headers) {
    std::string req = "GET " + url.target + " HTTP/1.1\r\n";
    req += "Host: " + url.host_header + "\r\n";
    req += "Upgrade: websocket\r\n";
    req += "Connection: Upgrade\r\n";
    req += "Sec-WebSocket-Key: " + client_key + "\r\n";
    req += "Sec-WebSocket-Version: 13\r\n";
    for (const auto& kv : headers) req += kv.first + ": " + kv.second + "\r\n";
    req += "\r\n";
    return req;
}

void ws_check_handshake_response(const std::string& head,
                                 const std::string& client_key) {
    // Split into lines (CRLF; tolerate bare LF from broken
    // servers only in the status line check below -- header
    // parsing requires the CRLF form we asked for).
    std::vector<std::string> lines;
    size_t start = 0;
    while (start <= head.size()) {
        size_t eol = head.find("\r\n", start);
        lines.push_back(head.substr(
            start, eol == std::string::npos ? std::string::npos
                                            : eol - start));
        if (eol == std::string::npos) break;
        start = eol + 2;
    }
    if (lines.empty() || lines[0].rfind("HTTP/", 0) != 0)
        ws_fail("handshake response is not HTTP");
    // "HTTP/1.1 101 Switching Protocols"
    size_t sp1 = lines[0].find(' ');
    if (sp1 == std::string::npos)
        ws_fail("malformed handshake status line");
    std::string status = lines[0].substr(sp1 + 1, 3);
    if (status != "101")
        ws_fail("handshake refused: HTTP " +
                trim_ows(lines[0].substr(sp1 + 1)) +
                " (redirects are not followed for websocket_frag)");
    std::map<std::string, std::string> headers;
    for (size_t i = 1; i < lines.size(); ++i) {
        const std::string& line = lines[i];
        if (line.empty()) continue;
        if (line[0] == ' ' || line[0] == '\t')
            ws_fail("folded handshake header (refused)");
        size_t colon = line.find(':');
        if (colon == std::string::npos)
            ws_fail("malformed handshake header line");
        std::string name = lower_str(trim_ows(line.substr(0, colon)));
        std::string value = trim_ows(line.substr(colon + 1));
        auto it = headers.find(name);
        if (it == headers.end())
            headers.emplace(name, value);
        else
            it->second += ", " + value;
    }
    auto get = [&](const char* name) -> std::string {
        auto it = headers.find(name);
        return it == headers.end() ? "" : it->second;
    };
    if (!header_has_token(get("upgrade"), "websocket"))
        ws_fail("handshake response lacks 'Upgrade: websocket'");
    if (!header_has_token(get("connection"), "upgrade"))
        ws_fail("handshake response lacks 'Connection: upgrade'");
    if (!get("sec-websocket-extensions").empty())
        ws_fail("server negotiated a WebSocket extension that was "
                "not offered: " +
                get("sec-websocket-extensions"));
    std::string accept = get("sec-websocket-accept");
    if (accept != ws_accept_key(client_key))
        ws_fail("Sec-WebSocket-Accept mismatch");
}

// ---- stream runner ----

namespace {

// Buffered reader over the transport: handshake head and frame
// payloads share one buffer so bytes past the handshake
// terminator are never lost.
struct Reader {
    WsTransport& transport;
    std::vector<uint8_t> buf;
    size_t pos = 0;  // consumed prefix of buf
    bool eof = false;

    explicit Reader(WsTransport& t) : transport(t) {}

    size_t available() const { return buf.size() - pos; }

    // Ensure at least `want` bytes are buffered (or EOF).
    // Returns the buffered count.
    size_t fill(size_t want) {
        while (available() < want && !eof) {
            if (pos > 0) {
                buf.erase(buf.begin(), buf.begin() + (long)pos);
                pos = 0;
            }
            size_t old = buf.size();
            buf.resize(old + 65536);
            size_t n = transport.recv_some(buf.data() + old, 65536);
            buf.resize(old + n);
            if (n == 0) eof = true;
        }
        return available();
    }

    void consume(size_t n) {
        pos += n;
        if (pos == buf.size()) {
            buf.clear();
            pos = 0;
        }
    }
};

void send_frame(WsTransport& transport, int opcode,
                const uint8_t* payload, size_t size,
                const std::function<void(uint8_t[4])>& mask_source) {
    uint8_t mask[4];
    mask_source(mask);
    std::vector<uint8_t> frame = ws_build_frame(opcode, payload, size, mask);
    transport.send_all(frame.data(), frame.size());
}

}  // namespace

WsStreamResult ws_run_stream(
    WsTransport& transport, const WsUrl& url,
    const std::vector<std::pair<std::string, std::string>>& headers,
    const std::string& client_key,
    const std::function<void(uint8_t mask_key[4])>& mask_key_source,
    const WsStreamLimits& limits, const WsSink& sink) {
    std::string request = ws_build_handshake_request(url, client_key, headers);
    transport.send_all((const uint8_t*)request.data(), request.size());

    Reader reader(transport);
    // Read the response head up to CRLFCRLF, bounded.
    std::string head;
    while (true) {
        size_t have = reader.fill(1);
        if (have == 0)
            ws_fail("connection closed during handshake");
        const uint8_t* data = reader.buf.data() + reader.pos;
        std::string view((const char*)data, have);
        size_t end = view.find("\r\n\r\n");
        if (end != std::string::npos) {
            head = view.substr(0, end);
            reader.consume(end + 4);
            break;
        }
        if (have > limits.max_handshake_bytes)
            ws_fail("handshake response over " +
                    std::to_string(limits.max_handshake_bytes) + " bytes");
        if (reader.eof)
            ws_fail("connection closed during handshake");
        reader.fill(have + 1);
    }
    ws_check_handshake_response(head, client_key);

    WsStreamResult result;
    // Fragmented-message reassembly state.  The payload is
    // streamed to the sink frame by frame (never buffered
    // whole), but the message size is accounted before each
    // frame is handed over, so the cap is enforced exactly.
    bool in_message = false;
    int message_opcode = 0;
    uint64_t message_bytes = 0;
    std::string text_tail;  // UTF-8 validation across frames

    auto check_total = [&](uint64_t add) {
        if (limits.max_total_bytes &&
            result.payload_bytes + add > *limits.max_total_bytes)
            ws_fail("stream exceeds max-filesize (" +
                    std::to_string(*limits.max_total_bytes) +
                    " bytes). Aborting.");
    };

    while (true) {
        // Frame header (at most 14 bytes).
        std::optional<WsFrameHeader> header;
        while (!header) {
            size_t have = reader.fill(2);
            if (have == 0) {
                // Clean EOF without a close frame: upstream's
                // recv() raises ConnectionClosedError here,
                // which FFmpegSinkFD swallows like a normal
                // close.  Same net effect: finish the file.
                if (in_message)
                    ws_fail("connection closed mid-message");
                return result;
            }
            header = ws_parse_frame_header(reader.buf.data() + reader.pos,
                                           have);
            if (!header) {
                if (reader.eof)
                    ws_fail("connection closed mid-frame-header");
                reader.fill(have + 1);
            }
        }
        if (header->masked)
            ws_fail("masked frame from server (RFC 6455 5.1)");
        reader.consume(header->header_len);
        uint64_t remaining = header->payload_len;

        if (header->opcode >= 8) {
            // Control frame: payload <= 125, read it whole.
            std::vector<uint8_t> payload;
            while (remaining > 0) {
                size_t have = reader.fill(1);
                if (have == 0)
                    ws_fail("connection closed mid-control-frame");
                size_t take = (size_t)std::min<uint64_t>(have, remaining);
                payload.insert(payload.end(),
                               reader.buf.begin() + (long)reader.pos,
                               reader.buf.begin() + (long)(reader.pos + take));
                reader.consume(take);
                remaining -= take;
            }
            if (header->opcode == 9) {
                send_frame(transport, 10, payload.data(), payload.size(),
                           mask_key_source);
                continue;
            }
            if (header->opcode == 10) continue;  // pong: ignore
            // Close: echo it (same payload, capped by the
            // control limit) and finish cleanly, like the
            // websockets library closing the connection.
            result.closed_by_server = true;
            if (payload.size() >= 2)
                result.close_code = (payload[0] << 8) | payload[1];
            if (payload.size() == 1)
                ws_fail("close frame with 1-byte payload");
            try {
                send_frame(transport, 8, payload.data(), payload.size(),
                           mask_key_source);
            } catch (...) {
                // Peer may already be gone; the download is
                // complete either way.
            }
            if (in_message)
                ws_fail("server closed mid-message");
            return result;
        }

        // Data frame.
        if (header->opcode == 0) {
            if (!in_message)
                ws_fail("continuation frame without a message");
        } else {
            if (in_message)
                ws_fail("new data frame before fragmented message ended");
            in_message = true;
            message_opcode = header->opcode;
            message_bytes = 0;
            text_tail.clear();
        }
        if (message_bytes + remaining > limits.max_message_bytes)
            ws_fail("message over " +
                    std::to_string(limits.max_message_bytes) +
                    " bytes (refusing unbounded receive)");
        check_total(remaining);
        message_bytes += remaining;

        while (remaining > 0) {
            size_t have = reader.fill(1);
            if (have == 0)
                ws_fail("connection closed mid-frame");
            size_t take = (size_t)std::min<uint64_t>(have, remaining);
            const uint8_t* chunk = reader.buf.data() + reader.pos;
            if (message_opcode == 1) {
                // Text: upstream writes recv().encode('utf8');
                // invalid UTF-8 is a protocol error there.
                // Validate incrementally (a multi-byte sequence
                // may straddle frames/chunks).
                std::string joined = text_tail +
                                     std::string((const char*)chunk, take);
                size_t keep = 0;
                // Hold back a trailing partial sequence (up to
                // 3 bytes) for the next chunk unless this is
                // the final chunk of the message.
                bool last = header->fin && take == remaining;
                if (!last) {
                    for (size_t back = 1;
                         back <= 3 && back <= joined.size(); ++back) {
                        uint8_t c = (uint8_t)joined[joined.size() - back];
                        if ((c & 0xc0) != 0x80) {
                            size_t need = c < 0x80 ? 1
                                          : (c & 0xe0) == 0xc0 ? 2
                                          : (c & 0xf0) == 0xe0 ? 3
                                          : (c & 0xf8) == 0xf0 ? 4
                                                               : 1;
                            if (need > back) keep = back;
                            break;
                        }
                    }
                }
                if (!ws_valid_utf8((const uint8_t*)joined.data(),
                                   joined.size() - keep))
                    ws_fail("invalid UTF-8 in text message");
                text_tail = joined.substr(joined.size() - keep);
            }
            if (!sink(chunk, take))
                ws_fail("ffmpeg stdin closed while streaming "
                        "(ffmpeg exited early)");
            result.payload_bytes += take;
            reader.consume(take);
            remaining -= take;
        }
        if (header->fin) {
            if (message_opcode == 1 && !text_tail.empty())
                ws_fail("truncated UTF-8 at end of text message");
            in_message = false;
            ++result.messages;
        }
    }
}

// ---- text-message client ----

namespace {

void text_random_mask(uint8_t mask[4]) {
    thread_local std::mt19937 rng{std::random_device{}()};
    uint32_t v = rng();
    std::memcpy(mask, &v, 4);
}

class WsTextClient : public WsTextConnection {
public:
    WsTextClient(WsTransportPtr transport, uint64_t max_message_bytes)
        : transport_(std::move(transport)),
          reader_(*transport_),
          max_message_bytes_(max_message_bytes) {}

    bool send_text(const std::string& message) override {
        std::lock_guard<std::mutex> lock(send_mutex_);
        if (closed_) return false;
        try {
            send_frame(*transport_, 1, (const uint8_t*)message.data(),
                       message.size(), text_random_mask);
            return true;
        } catch (...) {
            return false;
        }
    }

    std::optional<std::string> recv_text() override {
        std::string message;
        bool in_message = false;
        int message_opcode = 0;
        while (true) {
            std::optional<WsFrameHeader> header;
            while (!header) {
                size_t have = reader_.fill(2);
                if (have == 0) {
                    if (in_message)
                        ws_fail("connection closed mid-message");
                    return std::nullopt;  // clean EOF
                }
                header = ws_parse_frame_header(
                    reader_.buf.data() + reader_.pos, have);
                if (!header) {
                    if (reader_.eof)
                        ws_fail("connection closed mid-frame-header");
                    reader_.fill(have + 1);
                }
            }
            if (header->masked)
                ws_fail("masked frame from server (RFC 6455 5.1)");
            reader_.consume(header->header_len);
            uint64_t remaining = header->payload_len;
            if (header->opcode < 8 &&
                message.size() + remaining > max_message_bytes_)
                ws_fail("message over " +
                        std::to_string(max_message_bytes_) +
                        " bytes (refusing unbounded receive)");
            std::string payload;
            payload.reserve((size_t)remaining);
            while (remaining > 0) {
                size_t have = reader_.fill(1);
                if (have == 0)
                    ws_fail("connection closed mid-frame");
                size_t take =
                    (size_t)std::min<uint64_t>(have, remaining);
                payload.append(
                    (const char*)reader_.buf.data() + reader_.pos, take);
                reader_.consume(take);
                remaining -= take;
            }
            if (header->opcode == 9) {  // ping -> pong
                std::lock_guard<std::mutex> lock(send_mutex_);
                if (!closed_) {
                    try {
                        send_frame(*transport_, 10,
                                   (const uint8_t*)payload.data(),
                                   payload.size(), text_random_mask);
                    } catch (...) {
                        return std::nullopt;
                    }
                }
                continue;
            }
            if (header->opcode == 10) continue;  // pong
            if (header->opcode == 8) {           // close
                if (payload.size() == 1)
                    ws_fail("close frame with 1-byte payload");
                close();
                if (in_message)
                    ws_fail("server closed mid-message");
                return std::nullopt;
            }
            if (header->opcode == 0) {
                if (!in_message)
                    ws_fail("continuation frame without a message");
            } else {
                if (in_message)
                    ws_fail("new data frame before fragmented "
                            "message ended");
                in_message = true;
                message_opcode = header->opcode;
            }
            message += payload;
            if (header->fin) {
                if (message_opcode == 1 &&
                    !ws_valid_utf8((const uint8_t*)message.data(),
                                   message.size()))
                    ws_fail("invalid UTF-8 in text message");
                return message;
            }
        }
    }

    void close() override {
        bool first = false;
        {
            std::lock_guard<std::mutex> lock(send_mutex_);
            if (!closed_) {
                closed_ = true;
                first = true;
                try {
                    send_frame(*transport_, 8, nullptr, 0,
                               text_random_mask);
                } catch (...) {
                }
            }
        }
        if (first) transport_->close();
    }

private:
    WsTransportPtr transport_;
    Reader reader_;
    uint64_t max_message_bytes_;
    std::mutex send_mutex_;
    bool closed_ = false;
};

}  // namespace

WsTextConnectionPtr ws_connect_text(
    const std::string& url,
    const std::vector<std::pair<std::string, std::string>>& headers,
    const Value& params, uint64_t max_message_bytes,
    WsTransportFactory factory, const std::string& client_key_for_test) {
    WsUrl parsed = ws_parse_url(url);
    for (const auto& [name, value] : headers) {
        std::string lower = lower_str(name);
        if (name.empty() || lower == "host" || lower == "upgrade" ||
            lower == "connection" ||
            lower.rfind("sec-websocket-", 0) == 0 ||
            name.find_first_of("\r\n:") != std::string::npos ||
            value.find_first_of("\r\n") != std::string::npos)
            ws_fail("refusing handshake header '" + name + "'");
    }
    WsTransportPtr transport =
        factory ? factory(parsed, params)
                : ws_open_curl_tunnel(parsed, params);
    if (!transport) ws_fail("no WebSocket transport available");
    std::random_device rd;
    Bytes nonce(16);
    for (auto& b : nonce) b = (uint8_t)rd();
    std::string client_key = client_key_for_test.empty()
                                 ? base64_encode_bytes(nonce)
                                 : client_key_for_test;
    // Handshake over a throwaway stream run is not possible (it
    // would consume messages), so do it here and hand the
    // buffered reader state to the client via a first recv:
    // instead, run the handshake inline on the transport and
    // keep any post-head bytes by seeding the client's reader
    // through a prefix transport wrapper.
    std::string request =
        ws_build_handshake_request(parsed, client_key, headers);
    transport->send_all((const uint8_t*)request.data(), request.size());
    Reader reader(*transport);
    std::string head;
    while (true) {
        size_t have = reader.fill(1);
        if (have == 0) ws_fail("connection closed during handshake");
        std::string view((const char*)reader.buf.data() + reader.pos,
                         have);
        size_t end = view.find("\r\n\r\n");
        if (end != std::string::npos) {
            head = view.substr(0, end);
            reader.consume(end + 4);
            break;
        }
        if (have > (64u << 10))
            ws_fail("handshake response over 65536 bytes");
        if (reader.eof)
            ws_fail("connection closed during handshake");
        reader.fill(have + 1);
    }
    ws_check_handshake_response(head, client_key);
    std::string leftover(
        (const char*)reader.buf.data() + reader.pos, reader.available());
    if (!leftover.empty()) {
        // Bytes past the head belong to the first frame(s);
        // replay them ahead of the real transport.
        struct PrefixTransport : WsTransport {
            WsTransportPtr inner;
            std::string prefix;
            size_t pos = 0;
            void send_all(const uint8_t* d, size_t n) override {
                inner->send_all(d, n);
            }
            size_t recv_some(uint8_t* buf, size_t cap) override {
                if (pos < prefix.size()) {
                    size_t take = std::min(cap, prefix.size() - pos);
                    std::memcpy(buf, prefix.data() + pos, take);
                    pos += take;
                    return take;
                }
                return inner->recv_some(buf, cap);
            }
            void close() override { inner->close(); }
        };
        auto wrapped = std::make_unique<PrefixTransport>();
        wrapped->inner = std::move(transport);
        wrapped->prefix = std::move(leftover);
        transport = std::move(wrapped);
    }
    return std::make_shared<WsTextClient>(std::move(transport),
                                          max_message_bytes);
}

// ---- libcurl CONNECT_ONLY tunnel ----

namespace {

// Minimal libcurl ABI (option numbers are stable public ABI),
// dlopened like http_curl_backend so there is no link-time
// dependency and no -dev headers are needed.  Only the tunnel
// calls are resolved: easy_send/recv move raw bytes over the
// connection libcurl established (DNS/TCP/TLS/proxy).
struct WsCurlApi {
    void* handle = nullptr;
    void* (*easy_init)() = nullptr;
    void (*easy_cleanup)(void*) = nullptr;
    int (*easy_setopt)(void*, int, ...) = nullptr;
    int (*easy_perform)(void*) = nullptr;
    int (*easy_send)(void*, const void*, size_t, size_t*) = nullptr;
    int (*easy_recv)(void*, void*, size_t, size_t*) = nullptr;
    const char* (*easy_strerror)(int) = nullptr;
    int (*global_init)(long) = nullptr;
    bool ok() const {
        return easy_init && easy_cleanup && easy_setopt && easy_perform &&
               easy_send && easy_recv && easy_strerror;
    }
};

void* ws_dlsym(void* handle, const char* name) {
#if defined(YTDLP_WS_POSIX)
    return dlsym(handle, name);
#elif defined(_WIN32) || defined(__CYGWIN__)
    return (void*)GetProcAddress((HMODULE)handle, name);
#else
    (void)handle;
    (void)name;
    return nullptr;
#endif
}

void* ws_dlopen(const char* name) {
#if defined(YTDLP_WS_POSIX)
    return dlopen(name, RTLD_NOW | RTLD_LOCAL);
#elif defined(_WIN32) || defined(__CYGWIN__)
    return (void*)LoadLibraryA(name);
#else
    (void)name;
    return nullptr;
#endif
}

const WsCurlApi* load_ws_curl() {
    // Leaked on purpose (never dlclosed), like http_curl_backend:
    // a tunnel may outlive static destruction order games.
    static const WsCurlApi* api = []() -> const WsCurlApi* {
        if (std::getenv("YTDLP_CPP_FORCE_CURL_CLI")) return nullptr;
        static WsCurlApi* a_ptr = new WsCurlApi();
        WsCurlApi& a = *a_ptr;
        static const char* const kNames[] = {
            "libcurl.so.4", "libcurl.so", "libcurl-gnutls.so.4",
            "libcurl.4.dylib", "libcurl.dylib", "msys-curl-4.dll",
            "libcurl-4.dll", "curl.dll"};
        std::string dir = http_detail::executable_dir_impl();
        if (!dir.empty()) {
            for (const char* name : kNames) {
                std::string path = dir + "/" + name;
                if (!http_detail::file_readable(path)) continue;
                a.handle = ws_dlopen(path.c_str());
                if (a.handle) break;
            }
        }
        if (!a.handle) {
            for (const char* name : kNames) {
                a.handle = ws_dlopen(name);
                if (a.handle) break;
            }
        }
        if (!a.handle) return nullptr;
        a.easy_init = (void* (*)())ws_dlsym(a.handle, "curl_easy_init");
        a.easy_cleanup =
            (void (*)(void*))ws_dlsym(a.handle, "curl_easy_cleanup");
        a.easy_setopt =
            (int (*)(void*, int, ...))ws_dlsym(a.handle, "curl_easy_setopt");
        a.easy_perform =
            (int (*)(void*))ws_dlsym(a.handle, "curl_easy_perform");
        a.easy_send = (int (*)(void*, const void*, size_t, size_t*))ws_dlsym(
            a.handle, "curl_easy_send");
        a.easy_recv = (int (*)(void*, void*, size_t, size_t*))ws_dlsym(
            a.handle, "curl_easy_recv");
        a.easy_strerror =
            (const char* (*)(int))ws_dlsym(a.handle, "curl_easy_strerror");
        a.global_init =
            (int (*)(long))ws_dlsym(a.handle, "curl_global_init");
        if (!a.ok()) return nullptr;
        if (a.global_init) a.global_init(3 /* CURL_GLOBAL_ALL */);
        return &a;
    }();
    return api;
}

// CURLOPT_* numbers (stable ABI; cross-checked against
// http_curl_backend's table).
constexpr int kOptUrl = 10002;
constexpr int kOptProxy = 10004;
constexpr int kOptInterface = 10062;
constexpr int kOptCaInfo = 10065;
constexpr int kOptConnectTimeout = 78;
constexpr int kOptNoSignal = 172;
constexpr int kOptConnectOnly = 141;
constexpr int kOptHttpProxyTunnel = 61;  // CURLOPT_HTTPPROXYTUNNEL
constexpr int kOptProtocols = 181;
constexpr int kOptProtocolsStr = 10318;
constexpr long kProtoHttp = 1L << 0;   // CURLPROTO_HTTP
constexpr long kProtoHttps = 1L << 1;  // CURLPROTO_HTTPS
constexpr int kCurleAgain = 81;        // CURLE_AGAIN

class CurlTunnelTransport : public WsTransport {
public:
    CurlTunnelTransport(const WsCurlApi* api, void* curl,
                        std::chrono::milliseconds idle_timeout)
        : api_(api), curl_(curl), idle_timeout_(idle_timeout) {}
    ~CurlTunnelTransport() override { close(); }

    void send_all(const uint8_t* data, size_t size) override {
        auto deadline = std::chrono::steady_clock::now() + idle_timeout_;
        size_t sent = 0;
        while (sent < size) {
            size_t n = 0;
            int rc = api_->easy_send(curl_, data + sent, size - sent, &n);
            if (rc == 0) {
                sent += n;
                deadline = std::chrono::steady_clock::now() + idle_timeout_;
                continue;
            }
            if (rc == kCurleAgain) {
                if (std::chrono::steady_clock::now() >= deadline)
                    ws_fail("send timed out (socket_timeout)");
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            ws_fail(std::string("send failed: ") + api_->easy_strerror(rc));
        }
    }

    size_t recv_some(uint8_t* buf, size_t cap) override {
        auto deadline = std::chrono::steady_clock::now() + idle_timeout_;
        while (true) {
            size_t n = 0;
            int rc = api_->easy_recv(curl_, buf, cap, &n);
            if (rc == 0) return n;  // n == 0: clean EOF
            if (rc == kCurleAgain) {
                if (std::chrono::steady_clock::now() >= deadline)
                    ws_fail("receive timed out (socket_timeout, no data "
                            "from server)");
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
                continue;
            }
            // CURLE_RECV_ERROR (56) after a peer close without a
            // close frame is how a dropped live stream usually
            // ends; upstream swallows it the same way (OSError
            // in FFmpegSinkFD).  Treat it as EOF only when some
            // payload already arrived is unknowable here, so
            // report it: a truncated stream must not look like
            // a clean finish at the transport layer.  The
            // stream layer decides (mid-message = error).
            ws_fail(std::string("receive failed: ") +
                    api_->easy_strerror(rc));
        }
    }

    void close() override {
        if (curl_) {
            api_->easy_cleanup(curl_);
            curl_ = nullptr;
        }
    }

private:
    const WsCurlApi* api_;
    void* curl_;
    std::chrono::milliseconds idle_timeout_;
};

long timeout_seconds(const Value& params, const char* key, long fallback) {
    const Value* v = params.find(key);
    if (!v || !v->is_number()) return fallback;
    double d = v->as_number();
    if (!(d > 0) || d > 86400) return fallback;
    return (long)std::ceil(d);
}

}  // namespace

WsTransportPtr ws_open_curl_tunnel(const WsUrl& url, const Value& params) {
    const WsCurlApi* api = load_ws_curl();
    if (!api)
        ws_fail("libcurl is not available, so the websocket tunnel "
                "cannot be opened (install libcurl; there is no "
                "fallback transport)");
    void* curl = api->easy_init();
    if (!curl) ws_fail("curl_easy_init failed");
    struct Guard {
        const WsCurlApi* api;
        void* curl;
        bool keep = false;
        ~Guard() {
            if (!keep && curl) api->easy_cleanup(curl);
        }
    } guard{api, curl, false};

    api->easy_setopt(curl, kOptUrl, url.curl_url.c_str());
    api->easy_setopt(curl, kOptProtocols,
                     url.tls ? kProtoHttps : kProtoHttp);
    api->easy_setopt(curl, kOptProtocolsStr, url.tls ? "https" : "http");
    api->easy_setopt(curl, kOptConnectOnly, 1L);
    api->easy_setopt(curl, kOptNoSignal, 1L);
    if (!http_detail::ca_bundle_path().empty())
        api->easy_setopt(curl, kOptCaInfo,
                         http_detail::ca_bundle_path().c_str());
    // Proxy is explicit-only, like the HTTP backend: pin the
    // configured proxy (or "" for direct) so environment
    // variables cannot reroute the connection.  HTTPPROXYTUNNEL
    // makes an http proxy CONNECT (required: the upgrade request
    // is ours to send); socks proxies tunnel natively.
    std::string proxy = params.get_string("proxy");
    if (!proxy.empty() && proxy.find("://") == std::string::npos)
        proxy = "http://" + proxy;
    api->easy_setopt(curl, kOptProxy, proxy.c_str());
    if (!proxy.empty()) api->easy_setopt(curl, kOptHttpProxyTunnel, 1L);
    std::string source = params.get_string("source_address");
    if (!source.empty() && source != "0.0.0.0" && source != "::")
        api->easy_setopt(curl, kOptInterface, source.c_str());
    long connect_timeout = timeout_seconds(params, "socket_timeout", 30);
    api->easy_setopt(curl, kOptConnectTimeout, connect_timeout);

    int rc = api->easy_perform(curl);
    if (rc != 0)
        ws_fail(std::string("connect failed: ") + api->easy_strerror(rc) +
                " (" + url.curl_url.substr(0, url.curl_url.find('/', 8)) +
                ")");
    guard.keep = true;
    // Idle limit for the stream itself: socket_timeout when set,
    // else a generous bound so a dead peer cannot hang the
    // download forever (upstream relies on websockets ping
    // timeouts for the same job).
    long idle = timeout_seconds(params, "socket_timeout", 120);
    return std::make_unique<CurlTunnelTransport>(
        api, curl, std::chrono::seconds(idle));
}

// ---- WebSocketFragmentFD ----

namespace {

std::string random_client_key() {
    std::random_device rd;
    Bytes nonce(16);
    for (auto& b : nonce) b = (uint8_t)rd();
    return base64_encode_bytes(nonce);
}

void random_mask_key(uint8_t mask[4]) {
    // One engine per thread, seeded from random_device: mask
    // keys only need unpredictability against a hostile server
    // precomputing cache-poisoning payloads (RFC 6455 5.3).
    thread_local std::mt19937 rng{std::random_device{}()};
    uint32_t v = rng();
    std::memcpy(mask, &v, 4);
}

// Headers the handshake owns or that describe one HTTP hop:
// a caller/extractor copy must not smuggle a second handshake
// or desync framing.  Dropped with a warning, never forwarded.
bool handshake_owned_header(const std::string& lower_name) {
    static const char* const kOwned[] = {
        "host", "upgrade", "connection", "content-length",
        "transfer-encoding", "te", "trailer", "expect",
        "proxy-connection", "proxy-authorization", "keep-alive",
        "sec-websocket-key", "sec-websocket-version",
        "sec-websocket-accept", "sec-websocket-protocol",
        "sec-websocket-extensions",
    };
    for (const char* name : kOwned)
        if (lower_name == name) return true;
    return false;
}

PpYdl make_ws_pp_ydl(const YdlHooks& hooks, const Value& params) {
    PpYdl ydl;
    ydl.to_screen = hooks.to_screen;
    ydl.report_warning = hooks.report_warning;
    ydl.write_debug = [hooks](const std::string& s) {
        hooks.write_debug(s, false);
    };
    ydl.params = params;
    return ydl;
}

}  // namespace

WebSocketFragmentFD::WebSocketFragmentFD(
    YdlHooks hooks, Value params, UrlOpener urlopen, ProcessRunner runner,
    std::shared_ptr<YoutubeDLCookieJar> cookiejar)
    : ExternalFD(std::move(hooks), std::move(params), std::move(urlopen),
                 std::move(runner), std::move(cookiejar)),
      transport_factory_(ws_open_curl_tunnel) {
    ffmpeg_spawner_ = [this](const std::vector<std::string>& argv,
                             const Value& info_dict)
        -> std::optional<FfmpegSink> {
        ProcessOptions opts;
        // Same size watchdog as the other external downloaders:
        // kills ffmpeg once its output grows past max_filesize.
        apply_size_limits(opts);
        // Bound a wedged ffmpeg (pipe full, not reading) by the
        // same idle limit the transport applies to the server:
        // a legit live gap longer than that already fails the
        // receive side, so this cannot kill a healthy stream.
        {
            const Value* v = params_.find("socket_timeout");
            double secs = v && v->is_number() ? v->as_number() : 0;
            if (!(secs > 0) || secs > 86400) secs = 120;
            opts.stream_idle_timeout =
                std::chrono::milliseconds((long long)std::ceil(secs * 1000));
        }
        // Live streams have no fixed duration; the stream idle
        // timeout (transport) and the size watchdog bound the
        // run, so the child's own wall-clock cap is the
        // generous process default, not a download deadline.
        auto child = spawn_streaming_child(argv, opts);
        if (!child) return std::nullopt;
        auto shared =
            std::make_shared<StreamingChild>(std::move(*child));
        FfmpegSink sink;
        sink.write = [shared](const uint8_t* data, size_t size) {
            return shared->write_stdin((const char*)data, size);
        };
        sink.finish = [shared]() {
            shared->close_stdin();
            return shared->wait();
        };
        (void)info_dict;
        return sink;
    };
}

std::vector<std::string> WebSocketFragmentFD::make_cmd(
    const std::string&, const Value&) {
    throw DownloadError(
        "WebSocketFragmentFD streams into ffmpeg stdin directly "
        "(no _make_cmd)");
}

int WebSocketFragmentFD::call_downloader(const std::string& tmpfilename,
                                         const Value& info_dict) {
    // Shared-budget reservation, like FFmpegFD::call_downloader
    // (nested under real_download it applies once).  The guard
    // settles on every return path; ok is set only on success.
    struct BudgetGuard {
        WebSocketFragmentFD* fd;
        std::string tmpfilename;
        Value info;
        Value saved;
        bool active = false;
        bool ok = false;
        bool exhausted = false;
        BudgetGuard(WebSocketFragmentFD* fd_, std::string tmp,
                    const Value& info_)
            : fd(fd_), tmpfilename(std::move(tmp)), info(info_) {
            exhausted = !fd->begin_shared_budget(saved, active, tmpfilename,
                                                 tmpfilename, info);
        }
        ~BudgetGuard() {
            if (active)
                fd->end_shared_budget(saved, tmpfilename, tmpfilename,
                                      info, ok);
        }
    } budget_guard(this, tmpfilename, info_dict);
    if (budget_guard.exhausted) return -1;
    // Validate everything that can fail cheaply BEFORE spawning
    // ffmpeg or opening the connection, so a bad URL/header
    // never leaves a half-started download behind.
    std::string url_str = info_dict.get_string("url");
    if (url_str.empty()) {
        report_error("websocket_frag: no url in info dict");
        return -1;
    }
    WsUrl url;
    std::vector<std::pair<std::string, std::string>> headers;
    try {
        url = ws_parse_url(url_str);
        const Value* http_headers = info_dict.find("http_headers");
        bool have_cookie = false;
        bool have_user_agent = false;
        if (http_headers && http_headers->is_object()) {
            for (const auto& kv : http_headers->as_object()) {
                if (!kv.second.is_string()) continue;
                std::string lower = lower_str(kv.first);
                if (handshake_owned_header(lower) ||
                    is_hop_by_hop_header_name(kv.first)) {
                    report_warning(
                        "Dropping header '" + kv.first +
                        "' for websocket_frag downloader (handshake-"
                        "owned or hop-by-hop)");
                    continue;
                }
                if (!valid_http_header_name(kv.first) ||
                    !valid_http_header_value(kv.second.as_string()))
                    ws_fail("invalid http_header '" + kv.first + "'");
                if (lower == "cookie") have_cookie = true;
                if (lower == "user-agent") have_user_agent = true;
                headers.emplace_back(kv.first, kv.second.as_string());
            }
        }
        if (!have_cookie) {
            if (auto cookie = cookie_header(url.curl_url);
                cookie && !cookie->empty())
                headers.emplace_back("Cookie", *cookie);
        }
        if (!have_user_agent) {
            std::string ua = params_.get_string("http_user_agent");
            if (!ua.empty() && valid_http_header_value(ua))
                headers.emplace_back("User-Agent", ua);
        }
    } catch (const DownloadError& e) {
        report_error(e.what());
        return -1;
    }

    // ffmpeg argv from FFmpegFD with the FFmpegSinkFD info copy
    // (url='-'): shared muxer/-fs/whitelist/downloader_options
    // handling.  The protocol stays websocket_frag so the
    // output-format choice matches upstream (ext-driven).
    FFmpegFD ffmpeg_fd(hooks_, params_, nullptr, runner_, cookiejar_);
    PpYdl ydl = make_ws_pp_ydl(hooks_, params_);
    FFmpegPostProcessor ffpp(&ydl, runner_);
    if (!ffpp.available()) {
        report_error(
            "websocket_frag downloader needs ffmpeg (the stream is "
            "muxed through ffmpeg stdin), but ffmpeg could not be "
            "found (not on PATH and no --ffmpeg-location)");
        return -1;
    }
    ffpp.check_version();
    Value sink_info = info_dict;
    sink_info.set("url", Value("-"));
    sink_info.set("protocol", Value("websocket_frag"));
    // A requested_formats merge cannot ride one stdin pipe.
    sink_info.set("requested_formats", Value());
    std::vector<std::string> argv;
    try {
        argv = ffmpeg_fd.ffmpeg_args(tmpfilename, sink_info, ffpp);
    } catch (const DownloadError& e) {
        report_error(e.what());
        return -1;
    }
    debug_cmd(argv);

    arm_size_watchdog(tmpfilename, info_dict);

    // Total payload cap: max_filesize (already rewritten by the
    // shared-budget reservation in real_download) and the test
    // cap, whichever is smaller.  Enforced in the stream layer
    // before bytes reach ffmpeg; the output watchdog/-fs/post
    // checks in ExternalFD remain as backstops.
    WsStreamLimits limits;
    if (auto max_filesize = max_filesize_from_params(params_))
        limits.max_total_bytes = (uint64_t)*max_filesize;
    if (param_bool("test", false)) {
        uint64_t test_cap = (uint64_t)kTestFileSize;
        if (!limits.max_total_bytes || test_cap < *limits.max_total_bytes)
            limits.max_total_bytes = test_cap;
    }

    std::optional<FfmpegSink> sink;
    WsTransportPtr transport;
    try {
        sink = ffmpeg_spawner_(argv, info_dict);
        if (!sink) {
            report_error("failed to start ffmpeg for websocket_frag");
            return -1;
        }
        transport = transport_factory_(url, params_);
    } catch (const DownloadError& e) {
        if (sink) (void)sink->finish();
        report_error(e.what());
        return -1;
    }

    std::string client_key = client_key_for_test_.empty()
                                 ? random_client_key()
                                 : client_key_for_test_;
    int ffmpeg_rc = -1;
    try {
        WsStreamResult result = ws_run_stream(
            *transport, url, headers, client_key, random_mask_key, limits,
            sink->write);
        write_debug("websocket_frag: " +
                    std::to_string(result.messages) + " messages, " +
                    std::to_string(result.payload_bytes) + " bytes" +
                    (result.closed_by_server
                         ? ", server close " +
                               std::to_string(result.close_code)
                         : ", connection EOF"));
    } catch (const DownloadError& e) {
        transport->close();
        ffmpeg_rc = sink->finish();
        (void)ffmpeg_rc;
        if (discard_over_limit(tmpfilename, info_dict)) return -1;
        report_error(e.what());
        return -1;
    }
    transport->close();
    ffmpeg_rc = sink->finish();
    if (discard_over_limit(tmpfilename, info_dict)) return -1;
    if (budget_allowance_exceeded()) {
        report_error(
            "File is larger than max-filesize (cumulative output "
            "across retries). Aborting.");
        return -1;
    }
    budget_guard.ok = ffmpeg_rc == 0;
    return ffmpeg_rc;
}

}  // namespace ytdlp
