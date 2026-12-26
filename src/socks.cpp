// Port of yt_dlp/socks.py
#include "socks.hpp"
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstring>
#include <fcntl.h>
#include <memory>
#include <mutex>
#include <netdb.h>
#include <poll.h>
#include <thread>
#include <system_error>
#include <sys/socket.h>
#include <sys/time.h>
#include <sys/types.h>
#include <unistd.h>

namespace ytdlp {
namespace {

// SOCKS length fields are one byte: hostnames and credentials longer
// than 255 bytes cannot be represented and must not be truncated.
constexpr size_t kMaxFieldLen = 255;

bool valid_port(int port) { return port >= 1 && port <= 65535; }

bool valid_host(const std::string& host) {
    if (host.empty() || host.size() > kMaxFieldLen) return false;
    for (unsigned char c : host)
        if (c <= 0x20 || c == 0x7f) return false;  // NUL / controls / space
    return true;
}

bool valid_credential(const std::optional<std::string>& s) {
    if (!s) return true;
    if (s->size() > kMaxFieldLen) return false;
    return s->find('\0') == std::string::npos;
}

// RAII fd: closes on every exit path unless release()d.
struct FdGuard {
    int fd = -1;
    explicit FdGuard(int f = -1) : fd(f) {}
    ~FdGuard() { if (fd >= 0) ::close(fd); }
    FdGuard(const FdGuard&) = delete;
    FdGuard& operator=(const FdGuard&) = delete;
    int release() { int f = fd; fd = -1; return f; }
};

struct AddrInfoGuard {
    addrinfo* p = nullptr;
    ~AddrInfoGuard() { if (p) freeaddrinfo(p); }
};

// getaddrinfo() has no deadline API, so a hung resolver used to
// ignore the connect timeout entirely. With a deadline, run it on
// a detached thread and wait only until the deadline; on timeout
// the thread is abandoned (it frees its own result when the
// resolver eventually answers). Abandoned threads are capped so a
// dead resolver cannot accumulate unbounded threads: past the cap
// resolution fails fast with EAI_AGAIN. Without a deadline the
// call stays direct (no thread overhead on the common path).
// Returns {gai_rc, result}; gai_rc == EAI_AGAIN with timed_out set
// when the deadline passed. Caller owns result (freeaddrinfo).
struct GaiResult {
    int rc = EAI_NONAME;
    addrinfo* res = nullptr;
    bool timed_out = false;
};
GaiResult getaddrinfo_deadline(
    const std::string& host, const std::optional<std::string>& service,
    const addrinfo& hints,
    const std::optional<std::chrono::steady_clock::time_point>& deadline) {
    if (!deadline) {
        GaiResult out;
        out.rc = getaddrinfo(host.c_str(), service ? service->c_str() : nullptr,
                             &hints, &out.res);
        return out;
    }
    if (std::chrono::steady_clock::now() >= *deadline)
        return {EAI_AGAIN, nullptr, true};
    struct State {
        std::mutex mu;
        std::condition_variable cv;
        bool done = false;
        bool abandoned = false;
        int rc = EAI_NONAME;
        addrinfo* res = nullptr;
    };
    static std::atomic<int> abandoned_count{0};
    constexpr int kMaxAbandoned = 8;
    if (abandoned_count.load() >= kMaxAbandoned)
        return {EAI_AGAIN, nullptr, true};  // resolver presumed hung
    auto state = std::make_shared<State>();
    std::thread([state, host, service, hints] {
        addrinfo* res = nullptr;
        int rc = getaddrinfo(host.c_str(), service ? service->c_str() : nullptr,
                             &hints, &res);
        std::lock_guard<std::mutex> lock(state->mu);
        if (state->abandoned) {
            if (res) freeaddrinfo(res);
            abandoned_count.fetch_sub(1);
        } else {
            state->rc = rc;
            state->res = res;
        }
        state->done = true;
        state->cv.notify_all();
    }).detach();
    std::unique_lock<std::mutex> lock(state->mu);
    if (!state->cv.wait_until(lock, *deadline, [&] { return state->done; })) {
        state->abandoned = true;
        abandoned_count.fetch_add(1);
        return {EAI_AGAIN, nullptr, true};
    }
    return {state->rc, state->res, false};
}

}  // namespace

const char* Socks4Error::code_message(int code) {
    switch (code) {
        case 91: return "request rejected or failed";
        case 92: return "request rejected because SOCKS server cannot connect to identd on the client";
        case 93: return "request rejected because the client program and identd report different user-ids";
        default: return "unknown error";
    }
}
Socks4Error::Socks4Error(int code) : ProxyError(code, code_message(code)) {}
const char* Socks5Error::code_message(int code) {
    switch (code) {
        case 0x01: return "general SOCKS server failure";
        case 0x02: return "connection not allowed by ruleset";
        case 0x03: return "Network unreachable";
        case 0x04: return "Host unreachable";
        case 0x05: return "Connection refused";
        case 0x06: return "TTL expired";
        case 0x07: return "Command not supported";
        case 0x08: return "Address type not supported";
        case 0xFE: return "unknown username or invalid password";
        case 0xFF: return "all offered authentication methods were rejected";
        default: return "unknown error";
    }
}
Socks5Error::Socks5Error(int code) : ProxyError(code, code_message(code)) {}
InvalidVersionError::InvalidVersionError(int expected, int got)
    : ProxyError(0, "Invalid response version from server. Expected " +
                    [&]{ char b[8]; std::snprintf(b, sizeof(b), "%02x", expected); return std::string(b); }() +
                    " got " +
                    [&]{ char b[8]; std::snprintf(b, sizeof(b), "%02x", got); return std::string(b); }()) {}

SocksSocket::SocksSocket() = default;
SocksSocket::~SocksSocket() { close(); }
void SocksSocket::close() { if (fd_ >= 0) { ::close(fd_); fd_ = -1; } }
void SocksSocket::setproxy(ProxyType t, const std::string& addr, int port, bool rdns,
                           std::optional<std::string> u, std::optional<std::string> p) {
    if (!valid_host(addr)) throw std::invalid_argument("invalid proxy host");
    if (!valid_port(port)) throw std::invalid_argument("invalid proxy port");
    if (!valid_credential(u) || !valid_credential(p))
        throw std::invalid_argument("proxy credential too long or contains NUL");
    proxy_ = Proxy{t, addr, port, std::move(u), std::move(p), rdns};
}
void SocksSocket::settimeout(double seconds) {
    if (std::isnan(seconds) || std::isinf(seconds) || seconds > 86400.0)
        throw std::invalid_argument("invalid timeout");
    if (seconds <= 0) timeout_.reset();  // <=0 means no timeout
    else timeout_ = seconds;
    apply_timeout();
}
void SocksSocket::apply_timeout() {
    if (fd_ < 0) return;
    double secs = timeout_ ? *timeout_ : 0.0;  // 0 timeval = no timeout
    timeval tv{};
    tv.tv_sec = (time_t)secs;
    tv.tv_usec = (suseconds_t)((secs - (double)tv.tv_sec) * 1000000);
    setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}
void SocksSocket::refresh_timeout() {
    if (!deadline_) { apply_timeout(); return; }
    auto now = std::chrono::steady_clock::now();
    if (now >= *deadline_) throw TimeoutError("timed out");
    if (fd_ < 0) return;
    double secs = std::chrono::duration<double>(*deadline_ - now).count();
    timeval tv{};
    tv.tv_sec = (time_t)secs;
    tv.tv_usec = (suseconds_t)((secs - (double)tv.tv_sec) * 1000000);
    if (tv.tv_sec == 0 && tv.tv_usec == 0) tv.tv_usec = 1;  // 0 would disable
    setsockopt(fd_, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
    setsockopt(fd_, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
}

static void append_u8(std::vector<uint8_t>& v, uint8_t x) { v.push_back(x); }
static void append_u16be(std::vector<uint8_t>& v, uint16_t x) { v.push_back((uint8_t)(x >> 8)); v.push_back((uint8_t)x); }
static void append_len_data(std::vector<uint8_t>& v, const std::string& s) {
    if (s.size() > kMaxFieldLen) throw std::invalid_argument("field too long for SOCKS");
    append_u8(v, (uint8_t)s.size());
    v.insert(v.end(), s.begin(), s.end());
}

std::vector<uint8_t> SocksSocket::recv_some(size_t cnt) {
    if (fd_ < 0) throw std::system_error(EBADF, std::generic_category(), "recv on closed socket");
    std::vector<uint8_t> buf(cnt);
    while (true) {
        refresh_timeout();
        ssize_t n = ::recv(fd_, buf.data(), cnt, 0);
        if (n >= 0) { buf.resize((size_t)n); return buf; }
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) throw TimeoutError("timed out");
        throw std::system_error(errno, std::generic_category(), "recv failed");
    }
}
std::vector<uint8_t> SocksSocket::recvall(size_t cnt) {
    std::vector<uint8_t> data;
    while (data.size() < cnt) {
        auto cur = recv_some(cnt - data.size());
        if (cur.empty())
            throw EofError(std::to_string(cnt - data.size()) + " bytes missing");
        data.insert(data.end(), cur.begin(), cur.end());
    }
    return data;
}
void SocksSocket::sendall(const std::vector<uint8_t>& data) {
    if (fd_ < 0) throw std::system_error(EBADF, std::generic_category(), "send on closed socket");
    size_t off = 0;
    while (off < data.size()) {
        refresh_timeout();
        ssize_t n = ::send(fd_, data.data() + off, data.size() - off, MSG_NOSIGNAL);
        if (n > 0) { off += (size_t)n; continue; }
        if (n == 0)  // no progress: would spin forever
            throw std::system_error(EPIPE, std::generic_category(), "send made no progress");
        if (errno == EINTR) continue;
        if (errno == EAGAIN || errno == EWOULDBLOCK) throw TimeoutError("timed out");
        throw std::system_error(errno, std::generic_category(), "send failed");
    }
}
void SocksSocket::sendall(const std::string& s) { sendall(std::vector<uint8_t>(s.begin(), s.end())); }

int SocksSocket::raw_connect(const std::string& host, int port) {
    addrinfo hints{}; hints.ai_socktype = SOCK_STREAM; hints.ai_family = AF_UNSPEC;
    AddrInfoGuard res;
    std::string port_s = std::to_string(port);
    // Resolution is bounded by the connect deadline (see
    // getaddrinfo_deadline); a hung resolver reports ETIMEDOUT.
    GaiResult gai = getaddrinfo_deadline(host, port_s, hints, deadline_);
    res.p = gai.res;
    if (gai.timed_out) return ETIMEDOUT;
    if (gai.rc != 0 || !res.p)
        return ECONNREFUSED;
    int last_err = ECONNREFUSED;
    for (addrinfo* ai = res.p; ai; ai = ai->ai_next) {
        FdGuard guard(::socket(ai->ai_family, ai->ai_socktype, ai->ai_protocol));
        if (guard.fd < 0) { last_err = errno; continue; }
        int fd = guard.fd;
        int flags = fcntl(fd, F_GETFL, 0);
        if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
            last_err = errno; continue;
        }
        int rc = ::connect(fd, ai->ai_addr, ai->ai_addrlen);
        if (rc != 0 && (errno == EINPROGRESS || errno == EINTR)) {
            // Wait for completion, bounded by the overall deadline.
            while (true) {
                int wait_ms = -1;
                if (deadline_) {
                    auto now = std::chrono::steady_clock::now();
                    if (now >= *deadline_) { last_err = ETIMEDOUT; rc = -1; break; }
                    double ms = std::chrono::duration<double, std::milli>(*deadline_ - now).count();
                    wait_ms = ms > 60000.0 ? 60000 : (int)ms + 1;
                }
                pollfd pfd{fd, POLLOUT, 0};
                int pr = ::poll(&pfd, 1, wait_ms);
                if (pr > 0) {
                    int err = 0; socklen_t elen = sizeof(err);
                    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &elen) != 0) err = errno;
                    if (err == 0) rc = 0;
                    else { last_err = err; rc = -1; }
                    break;
                }
                if (pr == 0) { last_err = ETIMEDOUT; rc = -1; break; }
                if (errno == EINTR) continue;
                last_err = errno; rc = -1; break;
            }
        } else if (rc != 0) {
            last_err = errno;
        }
        if (rc != 0) continue;  // guard closes fd
        fcntl(fd, F_SETFL, flags);  // back to blocking
        fd_ = guard.release();
        try { refresh_timeout(); }
        catch (const TimeoutError&) { close(); return ETIMEDOUT; }
        return 0;
    }
    return last_err;
}

SocksSocket::Resolved SocksSocket::resolve_address(const std::string& dest,
    const std::optional<std::vector<uint8_t>>& def, bool use_remote_dns, int family_hint) {
    int fams[2] = {family_hint ? family_hint : AF_INET, AF_INET6};
    int n = family_hint ? 1 : 2;
    for (int i = 0; i < n; ++i) {
        uint8_t buf[16]{};
        if (inet_pton(fams[i], dest.c_str(), buf) == 1) {
            size_t len = fams[i] == AF_INET ? 4 : 16;
            return {fams[i], std::vector<uint8_t>(buf, buf + len), true};
        }
    }
    if (use_remote_dns && proxy_ && proxy_->remote_dns) {
        Resolved r; r.family = 0; r.has_ip = def.has_value();
        if (def) r.ip = *def;
        return r;
    }
    addrinfo hints{}; hints.ai_socktype = SOCK_STREAM;
    hints.ai_family = family_hint ? family_hint : AF_UNSPEC;
    AddrInfoGuard res;
    GaiResult gai = getaddrinfo_deadline(dest, std::nullopt, hints, deadline_);
    res.p = gai.res;
    if (gai.timed_out) throw TimeoutError("timed out");
    if (gai.rc != 0 || !res.p)
        throw std::system_error(EAI_NONAME, std::generic_category(), "getaddrinfo failed for " + dest);
    Resolved r;
    if (res.p->ai_family == AF_INET) {
        auto* a = (sockaddr_in*)res.p->ai_addr;
        r.family = AF_INET; r.ip.assign((uint8_t*)&a->sin_addr, (uint8_t*)&a->sin_addr + 4); r.has_ip = true;
    } else if (res.p->ai_family == AF_INET6) {
        auto* a = (sockaddr_in6*)res.p->ai_addr;
        r.family = AF_INET6; r.ip.assign((uint8_t*)&a->sin6_addr, (uint8_t*)&a->sin6_addr + 16); r.has_ip = true;
    }
    if (!r.has_ip) throw std::system_error(EAI_NONAME, std::generic_category(), "no address for " + dest);
    return r;
}

void SocksSocket::check_response_version(int expected, int got) {
    if (got != expected) { close(); throw InvalidVersionError(expected, got); }
}

std::pair<uint32_t, int> SocksSocket::setup_socks4(const std::string& host, int port, bool is_4a) {
    static const std::vector<uint8_t> kDefaultDstIp = {0, 0, 0, 0xFF};
    auto res = resolve_address(host, kDefaultDstIp, is_4a, AF_INET);
    std::string user = proxy_ && proxy_->username ? *proxy_->username : "";
    if (user.size() > kMaxFieldLen || user.find('\0') != std::string::npos)
        throw std::invalid_argument("SOCKS4 user id too long or contains NUL");
    if (host.size() > kMaxFieldLen) throw std::invalid_argument("host too long for SOCKS");
    std::vector<uint8_t> packet;
    append_u8(packet, SOCKS4_VERSION); append_u8(packet, Socks4Command::CMD_CONNECT);
    append_u16be(packet, (uint16_t)port);
    packet.insert(packet.end(), res.ip.begin(), res.ip.end());
    packet.insert(packet.end(), user.begin(), user.end()); packet.push_back(0);
    if (is_4a && proxy_ && proxy_->remote_dns && res.ip == kDefaultDstIp) {
        packet.insert(packet.end(), host.begin(), host.end()); packet.push_back(0);
    }
    sendall(packet);
    auto resp = recvall(8);
    int version = resp[0], code = resp[1];
    int dstport = (resp[2] << 8) | resp[3];
    uint32_t dsthost = ((uint32_t)resp[4] << 24) | ((uint32_t)resp[5] << 16) | ((uint32_t)resp[6] << 8) | resp[7];
    check_response_version(SOCKS4_REPLY_VERSION, version);
    if (code != Socks4Error::ERR_SUCCESS) { close(); throw Socks4Error(code); }
    return {dsthost, dstport};
}

void SocksSocket::socks5_auth() {
    bool has_creds = proxy_ && proxy_->username && proxy_->password &&
                     !proxy_->username->empty() && !proxy_->password->empty();
    std::vector<uint8_t> packet;
    append_u8(packet, SOCKS5_VERSION);
    std::vector<uint8_t> methods = {(uint8_t)Socks5Auth::AUTH_NONE};
    if (has_creds) methods.push_back((uint8_t)Socks5Auth::AUTH_USER_PASS);
    append_u8(packet, (uint8_t)methods.size());
    packet.insert(packet.end(), methods.begin(), methods.end());
    sendall(packet);
    auto r = recvall(2);
    int version = r[0], method = r[1];
    check_response_version(SOCKS5_VERSION, version);
    // The server must pick a method we actually offered.
    bool offered = method == Socks5Auth::AUTH_NONE ||
                   (method == Socks5Auth::AUTH_USER_PASS && has_creds);
    if (!offered) { close(); throw Socks5Error(Socks5Auth::AUTH_NO_ACCEPTABLE); }
    if (method == Socks5Auth::AUTH_USER_PASS) {
        std::vector<uint8_t> p2;
        append_u8(p2, SOCKS5_USER_AUTH_VERSION);
        append_len_data(p2, *proxy_->username);
        append_len_data(p2, *proxy_->password);
        sendall(p2);
        auto r2 = recvall(2);
        check_response_version(SOCKS5_USER_AUTH_VERSION, r2[0]);
        if (r2[1] != SOCKS5_USER_AUTH_SUCCESS) { close(); throw Socks5Error(Socks5Error::ERR_GENERAL_FAILURE); }
    }
}

std::pair<std::vector<uint8_t>, int> SocksSocket::setup_socks5(const std::string& host, int port) {
    auto res = resolve_address(host, std::nullopt, true);
    socks5_auth();
    std::vector<uint8_t> packet;
    append_u8(packet, SOCKS5_VERSION); append_u8(packet, Socks5Command::CMD_CONNECT); append_u8(packet, 0);
    if (!res.has_ip) {
        append_u8(packet, Socks5AddressType::ATYP_DOMAINNAME);
        append_len_data(packet, host);  // rejects >255 instead of truncating
    } else if (res.family == AF_INET) {
        append_u8(packet, Socks5AddressType::ATYP_IPV4);
        packet.insert(packet.end(), res.ip.begin(), res.ip.end());
    } else if (res.family == AF_INET6) {
        append_u8(packet, Socks5AddressType::ATYP_IPV6);
        packet.insert(packet.end(), res.ip.begin(), res.ip.end());
    } else {
        throw std::invalid_argument("unsupported address family for SOCKS5");
    }
    append_u16be(packet, (uint16_t)port);
    sendall(packet);
    auto hdr = recvall(4);
    int version = hdr[0], status = hdr[1], reserved = hdr[2], atype = hdr[3];
    check_response_version(SOCKS5_VERSION, version);
    if (status != Socks5Error::ERR_SUCCESS) { close(); throw Socks5Error(status); }
    if (reserved != 0) { close(); throw Socks5Error(Socks5Error::ERR_GENERAL_FAILURE); }
    std::vector<uint8_t> dest;
    if (atype == Socks5AddressType::ATYP_IPV4) dest = recvall(4);
    else if (atype == Socks5AddressType::ATYP_DOMAINNAME) {
        auto l = recvall(1);
        if (l[0] == 0) { close(); throw Socks5Error(Socks5Error::ERR_GENERAL_FAILURE); }
        dest = recvall(l[0]);
    } else if (atype == Socks5AddressType::ATYP_IPV6) dest = recvall(16);
    else { close(); throw Socks5Error(0x08); }  // address type not supported
    auto pb = recvall(2);
    int destport = (pb[0] << 8) | pb[1];
    return {dest, destport};
}

void SocksSocket::connect(const std::string& host, int port) {
    int rc = connect_ex(host, port);
    if (rc != 0) throw std::system_error(rc, std::generic_category(), "connect failed");
}
int SocksSocket::connect_ex(const std::string& host, int port) {
    if (!valid_host(host) || !valid_port(port)) return EINVAL;
    if (proxy_ && (!valid_host(proxy_->host) || !valid_port(proxy_->port) ||
                   !valid_credential(proxy_->username) ||
                   !valid_credential(proxy_->password)))
        return EINVAL;
    close();  // never leak a previous connection's fd on reuse
    if (timeout_)
        deadline_ = std::chrono::steady_clock::now() +
                    std::chrono::duration_cast<std::chrono::steady_clock::duration>(
                        std::chrono::duration<double>(*timeout_));
    try {
        int result = proxy_ ? raw_connect(proxy_->host, proxy_->port)
                            : raw_connect(host, port);
        if (result != 0) { deadline_.reset(); return result; }
        if (proxy_) {
            switch (proxy_->type) {
                case ProxyType::SOCKS4: setup_socks4(host, port, false); break;
                case ProxyType::SOCKS4A: setup_socks4(host, port, true); break;
                case ProxyType::SOCKS5: setup_socks5(host, port); break;
            }
        }
        deadline_.reset();
        apply_timeout();  // back to plain per-op timeout after handshake
        return 0;
    } catch (...) {
        deadline_.reset();
        close();  // every handshake error path releases the fd
        throw;
    }
}

} // namespace ytdlp
