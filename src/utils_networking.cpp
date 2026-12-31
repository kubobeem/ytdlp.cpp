// Port of yt_dlp/utils/networking.py (303 lines). See the header for
// the deliberate differences from Python.
#include "utils_networking.hpp"
#include "safe_parse.hpp"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <random>
#include <regex>
#include <stdexcept>

#if defined(__unix__) || defined(__APPLE__)
extern char** environ;
#elif defined(_WIN32)
extern char** _environ;
#endif

namespace ytdlp {
namespace {

// ---------- small helpers ----------

std::string to_lower_ascii(std::string s) {
    for (char& c : s) {
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    }
    return s;
}

bool is_ascii_letter(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); }

// Python str.title(), ASCII-only approximation.
std::string title_ascii(const std::string& s) {
    std::string out = s;
    bool prev_is_letter = false;
    for (size_t i = 0; i < out.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(out[i]);
        if (is_ascii_letter(out[i])) {
            if (prev_is_letter) {
                if (c >= 'A' && c <= 'Z') out[i] = static_cast<char>(c - 'A' + 'a');
            } else {
                if (c >= 'a' && c <= 'z') out[i] = static_cast<char>(c - 'a' + 'A');
            }
            prev_is_letter = true;
        } else {
            prev_is_letter = false;
        }
    }
    return out;
}

std::string strip_ascii(const std::string& s) {
    const char* ws = " \t\n\r\f\v";
    size_t b = s.find_first_not_of(ws);
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(ws);
    return s.substr(b, e - b + 1);
}

// ---------- UTF-8 helpers (for IDNA / percent-encoding) ----------

// Decode one UTF-8 code point at i; advances i. Returns false on bad input.
bool utf8_decode(const std::string& s, size_t& i, uint32_t& cp) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) {
        cp = c;
        ++i;
        return true;
    }
    int extra;
    uint32_t val;
    if ((c & 0xE0) == 0xC0) {
        extra = 1;
        val = c & 0x1F;
    } else if ((c & 0xF0) == 0xE0) {
        extra = 2;
        val = c & 0x0F;
    } else if ((c & 0xF8) == 0xF0) {
        extra = 3;
        val = c & 0x07;
    } else {
        return false;
    }
    if (i + static_cast<size_t>(extra) >= s.size()) return false;
    for (int k = 1; k <= extra; ++k) {
        unsigned char cc = static_cast<unsigned char>(s[i + k]);
        if ((cc & 0xC0) != 0x80) return false;
        val = (val << 6) | (cc & 0x3F);
    }
    i += extra + 1;
    cp = val;
    return true;
}

void utf8_encode(std::string& out, uint32_t cp) {
    if (cp < 0x80) {
        out += static_cast<char>(cp);
    } else if (cp < 0x800) {
        out += static_cast<char>(0xC0 | (cp >> 6));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        out += static_cast<char>(0xE0 | (cp >> 12));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        out += static_cast<char>(0xF0 | (cp >> 18));
        out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
        out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        out += static_cast<char>(0x80 | (cp & 0x3F));
    }
}

std::vector<uint32_t> utf8_to_codepoints(const std::string& s) {
    std::vector<uint32_t> out;
    size_t i = 0;
    while (i < s.size()) {
        uint32_t cp = 0;
        if (!utf8_decode(s, i, cp)) {
            // Invalid UTF-8: keep the byte as-is (latin-1 style fallback).
            cp = static_cast<unsigned char>(s[i]);
            ++i;
        }
        out.push_back(cp);
    }
    return out;
}

// Nameprep case folding, ASCII + Latin-1 only (Python does full
// NFKC + case folding; see header).
uint32_t nameprep_fold(uint32_t cp) {
    if (cp >= 'A' && cp <= 'Z') return cp + 32;
    if (cp >= 0xC0 && cp <= 0xDE && cp != 0xD7) return cp + 32;  // À-Þ except ×
    return cp;
}

// ---------- Punycode (RFC 3492) ----------

constexpr int kPunyBase = 36, kPunyTmin = 1, kPunyTmax = 26, kPunySkew = 38,
              kPunyDamp = 700, kPunyInitialBias = 72, kPunyInitialN = 128;

char puny_encode_digit(int d) {
    return static_cast<char>(d < 26 ? 'a' + d : '0' + (d - 26));
}

int puny_adapt(int delta, int numpoints, bool firsttime) {
    delta = firsttime ? delta / kPunyDamp : delta / 2;
    delta += delta / numpoints;
    int k = 0;
    while (delta > ((kPunyBase - kPunyTmin) * kPunyTmax) / 2) {
        delta /= (kPunyBase - kPunyTmin);
        k += kPunyBase;
    }
    return k + ((kPunyBase - kPunyTmin + 1) * delta) / (delta + kPunySkew);
}

std::string punycode_encode(const std::vector<uint32_t>& input) {
    std::string output;
    for (uint32_t cp : input) {
        if (cp < 0x80) output += static_cast<char>(cp);
    }
    size_t b = output.size();  // number of basic code points
    size_t h = b;
    if (b > 0 && h < input.size()) output += '-';
    int n = kPunyInitialN;
    int delta = 0;
    int bias = kPunyInitialBias;
    while (h < input.size()) {
        // Find the smallest code point >= n.
        uint32_t m = 0xFFFFFFFF;
        for (uint32_t cp : input) {
            if (cp >= static_cast<uint32_t>(n) && cp < m) m = cp;
        }
        delta += static_cast<int>((m - static_cast<uint32_t>(n)) * (h + 1));
        n = static_cast<int>(m);
        for (uint32_t cp : input) {
            if (cp < static_cast<uint32_t>(n)) {
                ++delta;
            } else if (cp == static_cast<uint32_t>(n)) {
                int q = delta;
                for (int k = kPunyBase;; k += kPunyBase) {
                    int t = k <= bias ? kPunyTmin : (k >= bias + kPunyTmax ? kPunyTmax : k - bias);
                    if (q < t) break;
                    output += puny_encode_digit(t + (q - t) % (kPunyBase - t));
                    q = (q - t) / (kPunyBase - t);
                }
                output += puny_encode_digit(q);
                bias = puny_adapt(delta, static_cast<int>(h) + 1, h == b);
                delta = 0;
                ++h;
            }
        }
        ++delta;
        ++n;
    }
    return output;
}

// One label of str.encode('idna') (CPython encodings/idna.py ToASCII).
// Throws std::runtime_error ("label empty or too long") like Python's
// UnicodeError for empty / over-long labels.
std::string idna_label(const std::string& label) {
    bool all_ascii = true;
    for (unsigned char c : label) {
        if (c >= 0x80) all_ascii = false;
    }
    if (all_ascii) {
        if (label.empty() || label.size() > 63) {
            throw std::runtime_error("label empty or too long");
        }
        return label;
    }
    // A label whose punycode form fits in 63 bytes has at most
    // 63 code points (the encoded form is at least as long as
    // the code-point count, plus "xn--"), hence at most 252
    // UTF-8 bytes. Reject longer labels up front instead of
    // running the O(n^2) punycode encoder (with its int delta
    // arithmetic) over an attacker-sized label first.
    if (label.size() > 252) {
        throw std::runtime_error("label empty or too long");
    }
    std::vector<uint32_t> cps = utf8_to_codepoints(label);
    for (uint32_t& cp : cps) cp = nameprep_fold(cp);
    bool now_ascii = true;
    for (uint32_t cp : cps) {
        if (cp >= 0x80) now_ascii = false;
    }
    std::string out;
    if (now_ascii) {
        for (uint32_t cp : cps) out += static_cast<char>(cp);
    } else {
        out = "xn--" + punycode_encode(cps);
    }
    if (out.empty() || out.size() > 63) {
        throw std::runtime_error("label empty or too long");
    }
    return out;
}

std::string idna_encode(const std::string& netloc) {
    if (netloc.empty()) return netloc;
    std::string out;
    size_t start = 0;
    while (true) {
        size_t dot = netloc.find('.', start);
        std::string label = netloc.substr(start, dot == std::string::npos
                                                      ? std::string::npos
                                                      : dot - start);
        bool last = dot == std::string::npos;
        if (label.empty()) {
            if (!last) throw std::runtime_error("label empty or too long");
            // Trailing empty label (root): kept as-is.
        } else {
            out += idna_label(label);
        }
        if (last) break;
        out += '.';
        start = dot + 1;
    }
    return out;
}

// ---------- URL parsing (urllib.parse.urlsplit / urlparse / urlunsplit) ----------

// _splittype: ^([^/:]+):(.*)$ -- scheme is lowercased.
bool split_type(const std::string& url, std::string& scheme, std::string& rest) {
    size_t colon = url.find(':');
    if (colon == std::string::npos) return false;
    std::string before = url.substr(0, colon);
    if (before.empty()) return false;
    for (char c : before) {
        if (c == '/' || c == ':') return false;
    }
    scheme = to_lower_ascii(before);
    rest = url.substr(colon + 1);
    return true;
}

struct UrlParts {
    std::string scheme, netloc, path, params, query, fragment;
};

// urlsplit, then _splitparams on the path (urlparse).
UrlParts urlparse(const std::string& raw_url) {
    // urlsplit strips \t \r \n anywhere.
    std::string url;
    for (char c : raw_url) {
        if (c != '\t' && c != '\r' && c != '\n') url += c;
    }
    UrlParts p;
    std::string rest = url;
    std::string scheme;
    if (split_type(url, scheme, rest)) {
        p.scheme = scheme;
    } else {
        rest = url;
    }
    if (rest.size() >= 2 && rest[0] == '/' && rest[1] == '/') {
        size_t end = rest.find_first_of("/?#", 2);
        p.netloc = rest.substr(2, end == std::string::npos ? std::string::npos : end - 2);
        rest = end == std::string::npos ? "" : rest.substr(end);
    }
    std::string path = rest;
    if (true) {
        size_t hash = path.find('#');
        if (hash != std::string::npos) {
            p.fragment = path.substr(hash + 1);
            path = path.substr(0, hash);
        }
        size_t q = path.find('?');
        if (q != std::string::npos) {
            p.query = path.substr(q + 1);
            path = path.substr(0, q);
        }
    }
    // _splitparams: first ';' after the last '/'.
    size_t slash = path.rfind('/');
    size_t semi = std::string::npos;
    if (slash != std::string::npos) {
        semi = path.find(';', slash);
    } else {
        semi = path.find(';');
    }
    if (semi != std::string::npos) {
        p.params = path.substr(semi + 1);
        p.path = path.substr(0, semi);
    } else {
        p.path = path;
    }
    return p;
}

bool uses_netloc(const std::string& scheme) {
    static const char* kSchemes[] = {"", "ftp", "http", "gopher", "nntp", "telnet", "imap",
                                     "wais", "file", "mms", "https", "shttp", "snews",
                                     "prospero", "rtsp", "rtspu", "rsync", "svn", "svn+ssh",
                                     "git", "git+ssh", "ws", "wss"};
    for (const char* s : kSchemes) {
        if (scheme == s) return true;
    }
    return false;
}

std::string urlunsplit(const UrlParts& p) {
    std::string url = p.path;
    if (!p.params.empty()) url += ";" + p.params;
    if (!p.netloc.empty() ||
        (!p.scheme.empty() && uses_netloc(p.scheme) && url.compare(0, 2, "//") != 0)) {
        if (!url.empty() && url[0] != '/') url = "/" + url;
        url = "//" + p.netloc + url;
    }
    if (!p.scheme.empty()) url = p.scheme + ":" + url;
    if (!p.query.empty()) url += "?" + p.query;
    if (!p.fragment.empty()) url += "#" + p.fragment;
    return url;
}

// hostname / port of a parsed URL (urllib.parse .hostname / .port).
// hostname is lowercased; port is nullopt when absent.
std::pair<std::string, std::optional<int>> split_hostname_port(const std::string& netloc) {
    std::string hostport = netloc;
    size_t at = hostport.rfind('@');
    if (at != std::string::npos) hostport = hostport.substr(at + 1);
    std::string hostname;
    std::optional<int> port;
    if (!hostport.empty() && hostport[0] == '[') {
        size_t close = hostport.find(']');
        if (close == std::string::npos) {
            hostname = hostport;  // invalid IPv6; Python raises, we keep it raw
        } else {
            hostname = hostport.substr(0, close + 1);
            if (close + 1 < hostport.size() && hostport[close + 1] == ':') {
                std::string ps = hostport.substr(close + 2);
                if (!ps.empty()) {
                    auto pv = parse_int(ps);
                    if (!pv || *pv < 0 || *pv > 65535)
                        throw std::invalid_argument(
                            "Port out of range 0-65535");
                    port = *pv;
                }
            }
        }
    } else {
        size_t colon = hostport.rfind(':');
        if (colon != std::string::npos) {
            std::string ps = hostport.substr(colon + 1);
            bool all_digits = !ps.empty();
            for (char c : ps) {
                if (!std::isdigit(static_cast<unsigned char>(c))) all_digits = false;
            }
            if (all_digits) {
                auto pv = parse_int(ps);
                if (!pv || *pv > 65535)
                    throw std::invalid_argument("Port out of range 0-65535");
                port = *pv;
                hostname = hostport.substr(0, colon);
            } else if (ps.empty()) {
                hostname = hostport.substr(0, colon);
            } else {
                // .port raises ValueError in Python for a non-numeric port.
                throw std::invalid_argument("Port could not be cast to integer value as '" + ps + "'");
            }
        } else {
            hostname = hostport;
        }
    }
    // Strip IPv6 brackets for .hostname.
    if (hostname.size() >= 2 && hostname.front() == '[' && hostname.back() == ']') {
        hostname = hostname.substr(1, hostname.size() - 2);
    }
    return {to_lower_ascii(hostname), port};
}

int default_port(const std::string& scheme) {
    if (scheme == "http") return 80;
    if (scheme == "https") return 443;
    return -1;
}

// urllib.request._splitport(host): ^(.*):([0-9]*)$.
std::pair<std::string, std::optional<std::string>> splitport(const std::string& host) {
    static const std::regex kRe("^(.*):([0-9]*)$");
    std::smatch m;
    if (std::regex_match(host, m, kRe)) {
        std::string port = m[2].str();
        if (!port.empty()) return {m[1].str(), port};
    }
    return {host, std::nullopt};
}

}  // namespace

ParsedUrl url_parse(const std::string& raw_url) {
    UrlParts p = urlparse(raw_url);
    return ParsedUrl{p.scheme, p.netloc, p.path, p.params, p.query, p.fragment};
}
std::string url_unparse(const ParsedUrl& p) {
    UrlParts q{p.scheme, p.netloc, p.path, p.params, p.query, p.fragment};
    return urlunsplit(q);
}
std::string idna_encode_netloc(const std::string& netloc) {
    return idna_encode(netloc);
}

UrlAuthority parse_url_authority(const std::string& url) {
    UrlAuthority out;
    std::string rest;
    size_t scheme_end = url.find("://");
    if (scheme_end != std::string::npos) {
        std::string scheme = url.substr(0, scheme_end);
        if (scheme.empty() || !is_ascii_letter(scheme[0])) return out;
        for (char c : scheme) {
            unsigned char u = static_cast<unsigned char>(c);
            if (!std::isalnum(u) && c != '+' && c != '-' && c != '.')
                return out;
        }
        out.scheme = to_lower_ascii(scheme);
        rest = url.substr(scheme_end + 3);
    } else if (url.rfind("//", 0) == 0) {
        out.scheme = "http";  // protocol-relative, as sanitize_url()
        rest = url.substr(2);
    } else {
        return out;  // no authority
    }
    // The authority ends at the first '/', '?' or '#'.
    size_t auth_end = rest.find_first_of("/?#");
    std::string authority = rest.substr(0, auth_end);
    std::string after =
        auth_end == std::string::npos ? "" : rest.substr(auth_end);
    // Userinfo ends at the last '@' inside the authority. Whitespace,
    // controls and backslashes anywhere in the authority are parser
    // confusion (browsers treat '\\' as '/' in special schemes, curl
    // does not): reject instead of guessing which host was meant.
    for (unsigned char c : authority) {
        if (c <= 0x20 || c == 0x7f || c == '\\') return out;
    }
    size_t at = authority.rfind('@');
    std::string hostport =
        at == std::string::npos ? authority : authority.substr(at + 1);
    std::string host;
    std::string port_str;
    bool has_port = false;
    if (!hostport.empty() && hostport[0] == '[') {  // IPv6 literal
        size_t close = hostport.find(']');
        if (close == std::string::npos || close == 1) return out;
        host = hostport.substr(0, close + 1);
        for (size_t i = 1; i < close; ++i) {
            unsigned char c = static_cast<unsigned char>(hostport[i]);
            if (!std::isxdigit(c) && hostport[i] != ':' &&
                hostport[i] != '.')
                return out;
        }
        if (close + 1 < hostport.size()) {
            if (hostport[close + 1] != ':') return out;
            has_port = true;
            port_str = hostport.substr(close + 2);
        }
    } else {
        size_t colon = hostport.find(':');
        host = hostport.substr(0, colon);
        if (colon != std::string::npos) {
            has_port = true;
            port_str = hostport.substr(colon + 1);
        }
        // Host characters: letters/digits (incl. UTF-8 IDN bytes),
        // '-', '.', '_'. Anything else ('?', '#', '@', '%', ...)
        // means this was not a host at all.
        for (unsigned char c : host) {
            if (c >= 0x80) continue;
            if (!std::isalnum(c) && c != '-' && c != '.' && c != '_')
                return out;
        }
        if (host.size() > 1 && host.back() == '.')
            host.pop_back();  // FQDN root dot names the same host
        if (host.empty() || host.front() == '.' || host.back() == '.' ||
            host.find("..") != std::string::npos)
            return out;
        // DNS length limits, fail-closed: a label over 63 bytes
        // (ASCII) or a host over 253 bytes is not a host the
        // fetcher can resolve, and letting it through would make
        // cookie/origin matching disagree with resolution. IDN
        // labels are checked after punycode encoding below.
        {
            bool any_non_ascii = false;
            size_t label_start = 0;
            while (label_start <= host.size()) {
                size_t dot = host.find('.', label_start);
                size_t label_len =
                    (dot == std::string::npos ? host.size() : dot) -
                    label_start;
                bool label_ascii = true;
                for (size_t i = label_start; i < label_start + label_len;
                     ++i)
                    if (static_cast<unsigned char>(host[i]) >= 0x80)
                        label_ascii = false;
                if (!label_ascii) any_non_ascii = true;
                if (label_ascii && label_len > 63) return out;
                if (dot == std::string::npos) break;
                label_start = dot + 1;
            }
            // Total-length check here only for ASCII hosts; an
            // IDN host's UTF-8 form may exceed 253 bytes while
            // its punycode form fits, so that case is checked
            // after encoding below.
            if (!any_non_ascii && host.size() > 253) return out;
        }
        // Non-canonical numeric hosts (0x7f.1, 2130706433,
        // 0177.0.0.1, 127.1) are interpreted as IPs by curl but
        // would not string-match the canonical form in cookie /
        // origin checks: reject anything numeric-looking that is
        // not a canonical dotted quad.
        {
            bool numericish = true;
            for (unsigned char c : host) {
                if (!std::isdigit(c) && c != '.' && c != 'x' && c != 'X' &&
                    !(c >= 'a' && c <= 'f') && !(c >= 'A' && c <= 'F')) {
                    numericish = false;
                    break;
                }
            }
            // Only when every label is numeric/hex-ish and at
            // least one label starts with a digit.
            bool all_labels_numeric = numericish;
            if (all_labels_numeric) {
                size_t start = 0;
                while (start <= host.size()) {
                    size_t dot = host.find('.', start);
                    std::string label = host.substr(
                        start, dot == std::string::npos ? dot : dot - start);
                    if (label.empty() ||
                        !std::isdigit((unsigned char)label[0])) {
                        all_labels_numeric = false;
                        break;
                    }
                    if (dot == std::string::npos) break;
                    start = dot + 1;
                }
            }
            if (all_labels_numeric) {
                // Canonical dotted quad only.
                int parts = 0;
                size_t start = 0;
                bool canonical = true;
                while (start <= host.size()) {
                    size_t dot = host.find('.', start);
                    std::string label = host.substr(
                        start, dot == std::string::npos ? dot : dot - start);
                    ++parts;
                    if (label.empty() || label.size() > 3 ||
                        (label.size() > 1 && label[0] == '0'))
                        canonical = false;
                    long v = 0;
                    for (char c : label) {
                        if (!std::isdigit((unsigned char)c)) canonical = false;
                        else v = v * 10 + (c - '0');
                    }
                    if (v > 255) canonical = false;
                    if (dot == std::string::npos) break;
                    start = dot + 1;
                }
                if (!canonical || parts != 4) return out;
            }
        }
        // IDN: normalize to punycode so cookie/origin matching
        // agrees with what the fetcher resolves.
        bool non_ascii = false;
        for (unsigned char c : host)
            if (c >= 0x80) non_ascii = true;
        if (non_ascii) {
            // idna_encode throws on an empty/over-long label
            // (e.g. an IDN label whose punycode form exceeds 63
            // bytes). Callers of parse_url_authority expect an
            // invalid authority, not an exception escaping into
            // cookie/origin/redirect handling: fail closed.
            try {
                host = idna_encode(host);
            } catch (...) {
                return out;
            }
            if (host.empty() || host.size() > 253) return out;
        }
    }
    out.host = to_lower_ascii(host);
    out.port = out.scheme == "https" || out.scheme == "wss" ? 443
               : out.scheme == "http" || out.scheme == "ws" ? 80
                                                             : -1;
    if (has_port && !port_str.empty()) {
        long port = 0;
        for (char c : port_str) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return out;
            port = port * 10 + (c - '0');
            if (port > 65535) return out;
        }
        out.port = port;
    }
    std::string path = after;
    if (!path.empty() && path[0] != '/') path = "/";
    size_t q = path.find_first_of("?#");
    if (q != std::string::npos) path = path.substr(0, q);
    out.path = path.empty() ? "/" : path;
    out.valid = true;
    return out;
}

bool is_http_or_https_url(const std::string& url) {
    for (unsigned char c : url) {
        if (c < 0x20 || c == 0x7f) return false;
    }
    // parse_url_authority treats a protocol-relative "//host"
    // as http for cookie matching; a fetchable URL must carry
    // its scheme explicitly.
    size_t sep = url.find("://");
    if (sep == std::string::npos) return false;
    std::string scheme = to_lower_ascii(url.substr(0, sep));
    if (scheme != "http" && scheme != "https") return false;
    UrlAuthority a = parse_url_authority(url);
    return a.valid && a.scheme == scheme;
}

bool valid_http_header_name(const std::string& name) {
    if (name.empty()) return false;
    for (unsigned char c : name) {
        if (std::isalnum(c)) continue;
        if (std::string("!#$%&'*+-.^_`|~").find(static_cast<char>(c)) ==
            std::string::npos)
            return false;
    }
    return true;
}

bool valid_http_header_value(const std::string& value) {
    // No C0 controls or DEL at all (tab is the one exception RFC
    // 9110 allows in field values): other controls can smuggle
    // request lines through tools that re-emit the header.
    for (unsigned char c : value) {
        if ((c < 0x20 && c != '\t') || c == 0x7f) return false;
    }
    return true;
}

bool is_hop_by_hop_header_name(const std::string& name) {
    std::string n = to_lower_ascii(name);
    return n == "host" || n == "content-length" ||
           n == "transfer-encoding" || n == "connection" ||
           n == "te" || n == "trailer" || n == "upgrade" ||
           n == "proxy-connection" || n == "expect" ||
           n == "proxy-authorization" || n == "keep-alive";
}

bool valid_http_headers(const std::map<std::string, std::string>& headers) {
    for (const auto& [name, value] : headers) {
        if (!valid_http_header_name(name) || !valid_http_header_value(value))
            return false;
    }
    return true;
}

// ---------- HTTPHeaderDict ----------

std::string HTTPHeaderDict::title_case(const std::string& key) { return title_ascii(key); }

HTTPHeaderDict::HTTPHeaderDict(const std::vector<std::pair<std::string, std::string>>& items) {
    update(items);
}

HTTPHeaderDict::HTTPHeaderDict(const std::map<std::string, std::string>& items) { update(items); }

int HTTPHeaderDict::find(const std::string& canonical) const {
    for (size_t i = 0; i < entries_.size(); ++i) {
        if (entries_[i].first == canonical) return static_cast<int>(i);
    }
    return -1;
}

std::vector<std::pair<std::string, std::string>> HTTPHeaderDict::sensitive() const {
    std::vector<std::pair<std::string, std::string>> out;
    for (const auto& e : entries_) {
        std::string orig = e.first;
        for (const auto& o : original_keys_) {
            if (o.first == e.first) orig = o.second;
        }
        out.emplace_back(orig, e.second);
    }
    return out;
}

bool HTTPHeaderDict::contains(const std::string& key) const {
    return find(title_case(key)) >= 0;
}

std::optional<std::string> HTTPHeaderDict::get(const std::string& key) const {
    int i = find(title_case(key));
    if (i < 0) return std::nullopt;
    return entries_[static_cast<size_t>(i)].second;
}

std::string HTTPHeaderDict::get(const std::string& key, const std::string& default_value) const {
    auto v = get(key);
    return v.has_value() ? *v : default_value;
}

std::string HTTPHeaderDict::operator[](const std::string& key) const {
    int i = find(title_case(key));
    if (i < 0) throw std::out_of_range("header not present: " + key);
    return entries_[static_cast<size_t>(i)].second;
}

void HTTPHeaderDict::set(const std::string& key, const std::string& value) {
    std::string canon = title_case(key);
    std::string v = strip_ascii(value);
    int i = find(canon);
    if (i >= 0) {
        entries_[static_cast<size_t>(i)].second = v;
        for (auto& o : original_keys_) {
            if (o.first == canon) o.second = key;
        }
    } else {
        entries_.emplace_back(canon, v);
        original_keys_.emplace_back(canon, key);
    }
}

void HTTPHeaderDict::erase(const std::string& key) {
    std::string canon = title_case(key);
    int i = find(canon);
    if (i < 0) throw std::out_of_range("header not present: " + key);
    entries_.erase(entries_.begin() + i);
    for (auto it = original_keys_.begin(); it != original_keys_.end(); ++it) {
        if (it->first == canon) {
            original_keys_.erase(it);
            break;
        }
    }
}

std::optional<std::string> HTTPHeaderDict::pop(const std::string& key) {
    std::string canon = title_case(key);
    int i = find(canon);
    if (i < 0) return std::nullopt;
    std::string v = entries_[static_cast<size_t>(i)].second;
    entries_.erase(entries_.begin() + i);
    for (auto it = original_keys_.begin(); it != original_keys_.end(); ++it) {
        if (it->first == canon) {
            original_keys_.erase(it);
            break;
        }
    }
    return v;
}

std::string HTTPHeaderDict::pop(const std::string& key, const std::string& default_value) {
    auto v = pop(key);
    return v.has_value() ? *v : default_value;
}

std::pair<std::string, std::string> HTTPHeaderDict::popitem() {
    if (entries_.empty()) throw std::out_of_range("popitem(): empty HTTPHeaderDict");
    auto kv = sensitive().back();
    std::string canon = entries_.back().first;
    entries_.pop_back();
    for (auto it = original_keys_.begin(); it != original_keys_.end(); ++it) {
        if (it->first == canon) {
            original_keys_.erase(it);
            break;
        }
    }
    return kv;
}

std::string HTTPHeaderDict::setdefault(const std::string& key, const std::string& default_value) {
    std::string canon = title_case(key);
    if (find(canon) >= 0) return (*this)[key];
    // Python title-cases the key first, then assigns with the titled key,
    // so the sensitive spelling is the titled one.
    std::string v = default_value.empty() ? "" : default_value;
    set(canon, v);
    return (*this)[key];
}

void HTTPHeaderDict::clear() {
    entries_.clear();
    original_keys_.clear();
}

HTTPHeaderDict HTTPHeaderDict::copy() const {
    HTTPHeaderDict out;
    out.entries_ = entries_;
    out.original_keys_ = original_keys_;
    return out;
}

void HTTPHeaderDict::update(const HTTPHeaderDict& other) {
    for (const auto& kv : other.sensitive()) set(kv.first, kv.second);
}

void HTTPHeaderDict::update(const std::map<std::string, std::string>& other) {
    for (const auto& kv : other) set(kv.first, kv.second);
}

void HTTPHeaderDict::update(const std::vector<std::pair<std::string, std::string>>& items) {
    for (const auto& kv : items) set(kv.first, kv.second);
}

HTTPHeaderDict HTTPHeaderDict::operator|(const HTTPHeaderDict& other) const {
    HTTPHeaderDict out = copy();
    out.update(other);
    return out;
}

HTTPHeaderDict HTTPHeaderDict::operator|(const std::map<std::string, std::string>& other) const {
    HTTPHeaderDict out = copy();
    out.update(other);
    return out;
}

HTTPHeaderDict& HTTPHeaderDict::operator|=(const HTTPHeaderDict& other) {
    update(other);
    return *this;
}

HTTPHeaderDict& HTTPHeaderDict::operator|=(const std::map<std::string, std::string>& other) {
    update(other);
    return *this;
}

HTTPHeaderDict operator|(const std::map<std::string, std::string>& lhs, const HTTPHeaderDict& rhs) {
    HTTPHeaderDict out(lhs);
    out.update(rhs);
    return out;
}

// ---------- random_user_agent / std_headers ----------

std::string random_user_agent() {
    static const char* kTmpl =
        "Mozilla/5.0 (Windows NT 10.0; Win64; x64) AppleWebKit/537.36 (KHTML, like Gecko) "
        "Chrome/%d.0.0.0 Safari/537.36";
    static thread_local std::mt19937 rng(std::random_device{}());
    std::uniform_int_distribution<int> dist(152, 158);
    char buf[256];
    std::snprintf(buf, sizeof(buf), kTmpl, dist(rng));
    return buf;
}

HTTPHeaderDict std_headers() {
    return HTTPHeaderDict(std::vector<std::pair<std::string, std::string>>{
        {"User-Agent", random_user_agent()},
        {"Accept", "text/html,application/xhtml+xml,application/xml;q=0.9,*/*;q=0.8"},
        {"Accept-Language", "en-us,en;q=0.5"},
        {"Sec-Fetch-Mode", "navigate"},
    });
}

// ---------- proxy environment / redaction ----------

std::string redact_proxy_url(const std::string& proxy) {
    size_t auth_begin = 0;
    size_t scheme = proxy.find("://");
    if (scheme != std::string::npos) auth_begin = scheme + 3;
    else if (proxy.rfind("//", 0) == 0) auth_begin = 2;
    size_t auth_end = proxy.find_first_of("/?#", auth_begin);
    if (auth_end == std::string::npos) auth_end = proxy.size();
    size_t at = proxy.rfind('@', auth_end == 0 ? 0 : auth_end - 1);
    if (at == std::string::npos || at < auth_begin || at >= auth_end)
        return proxy;
    size_t colon = proxy.find(':', auth_begin);
    if (colon == std::string::npos || colon > at) return proxy;
    return proxy.substr(0, colon + 1) + "***" + proxy.substr(at);
}

std::vector<std::pair<std::string, std::string>> current_environment() {
    std::vector<std::pair<std::string, std::string>> out;
#if defined(__unix__) || defined(__APPLE__)
    char** envp = environ;
#elif defined(_WIN32)
    char** envp = _environ;
#else
    char** envp = nullptr;
#endif
    for (char** e = envp; e && *e; ++e) {
        std::string kv = *e;
        size_t eq = kv.find('=');
        if (eq == std::string::npos) continue;
        out.emplace_back(kv.substr(0, eq), kv.substr(eq + 1));
    }
    return out;
}

Proxies getproxies_from_environment(
    const std::vector<std::pair<std::string, std::string>>& env) {
    struct Entry { std::string name, value, proxy_name; };
    std::vector<Entry> entries;
    Proxies proxies;
    bool request_method = false;
    for (const auto& [name, value] : env) {
        if (name == "REQUEST_METHOD") request_method = true;
        if (name.size() > 5 && name[name.size() - 6] == '_' &&
            to_lower_ascii(name.substr(name.size() - 5)) == "proxy") {
            std::string proxy_name =
                to_lower_ascii(name.substr(0, name.size() - 6));
            entries.push_back({name, value, proxy_name});
            if (!value.empty()) proxies[proxy_name] = value;
        }
    }
    if (request_method) proxies.erase("http");
    for (const auto& e : entries) {
        if (e.name.size() >= 6 &&
            e.name.compare(e.name.size() - 6, 6, "_proxy") == 0) {
            if (!e.value.empty()) proxies[e.proxy_name] = e.value;
            else proxies.erase(e.proxy_name);
        }
    }
    return proxies;
}

Proxies resolve_proxies(
    const std::optional<std::string>& param_proxy,
    const std::vector<std::pair<std::string, std::string>>& env) {
    if (param_proxy.has_value()) {
        return {{"all", param_proxy->empty()
                             ? std::optional<std::string>("__noproxy__")
                             : param_proxy}};
    }
    Proxies proxies = getproxies_from_environment(env);
    // compat: http_proxy also serves https unless https is set
    // (HTTPS_PROXY=__noproxy__ opts back out via clean_proxies).
    if (proxies.count("http") && !proxies.count("https"))
        proxies["https"] = proxies["http"];
    return proxies;
}

// ---------- clean_proxies / clean_headers ----------

std::optional<std::string> parse_proxy_scheme(const std::string& proxy) {
    // urllib.request._parse_proxy, scheme only.
    std::string scheme, rest;
    if (!split_type(proxy, scheme, rest)) {
        return std::nullopt;  // authority form, no scheme
    }
    if (rest.empty() || rest[0] != '/') {
        return std::nullopt;  // _splittype matched but no '//': authority
    }
    if (rest.size() < 2 || rest[1] != '/') {
        throw std::invalid_argument("proxy URL with no authority: '" +
                                     redact_proxy_url(proxy) + "'");
    }
    return scheme;
}

namespace {
std::string remove_start(const std::string& s, const std::string& start) {
    if (s.compare(0, start.size(), start) == 0) return s.substr(start.size());
    return s;
}
}  // namespace

void clean_proxies(std::map<std::string, std::optional<std::string>>& proxies,
                   HTTPHeaderDict& headers) {
    std::optional<std::string> req_proxy = headers.pop("Ytdl-Request-Proxy");
    if (req_proxy.has_value() && !req_proxy->empty()) {
        proxies.clear();
        proxies["all"] = req_proxy;
    }
    for (auto& kv : proxies) {
        const std::string& proxy_key = kv.first;
        std::optional<std::string>& proxy_url = kv.second;
        if (proxy_url.has_value() && *proxy_url == "__noproxy__") {
            proxy_url = std::nullopt;
            continue;
        }
        if (proxy_key == "no") continue;
        if (!proxy_url.has_value()) continue;
        std::optional<std::string> proxy_scheme;
        try {
            proxy_scheme = parse_proxy_scheme(*proxy_url);
        } catch (const std::invalid_argument&) {
            continue;  // ignore invalid proxy URLs
        }
        if (!proxy_scheme.has_value()) {
            proxy_url = "http://" + remove_start(*proxy_url, "//");
        }
        if (proxy_scheme.has_value() && *proxy_scheme == "socks5") {
            size_t pos = proxy_url->find("://");
            proxy_url = "socks5h" + proxy_url->substr(pos);
        } else if (proxy_scheme.has_value() && *proxy_scheme == "socks") {
            size_t pos = proxy_url->find("://");
            proxy_url = "socks4" + proxy_url->substr(pos);
        }
    }
}

void clean_headers(HTTPHeaderDict& headers) {
    if (headers.contains("Youtubedl-No-Compression")) {
        headers.erase("Youtubedl-No-Compression");
        headers.set("Accept-Encoding", "identity");
    }
    headers.pop("Ytdl-socks-proxy");
}

// ---------- URL helpers ----------

std::string remove_dot_segments(const std::string& path) {
    if (path.find("/.") == std::string::npos && path.compare(0, 1, ".") != 0) {
        return path;
    }
    std::vector<std::string> output;
    std::vector<std::string> segments;
    size_t start = 0;
    while (true) {
        size_t slash = path.find('/', start);
        if (slash == std::string::npos) {
            segments.push_back(path.substr(start));
            break;
        }
        segments.push_back(path.substr(start, slash - start));
        start = slash + 1;
    }
    for (const std::string& s : segments) {
        if (s == ".") {
            continue;
        } else if (s == "..") {
            if (!output.empty()) {
                output.pop_back();
                if (output.empty()) output.emplace_back("");
            }
        } else {
            output.push_back(s);
        }
    }
    if (!segments.empty() && (segments.back() == "." || segments.back() == "..")) {
        output.emplace_back("");
    }
    std::string out;
    for (size_t i = 0; i < output.size(); ++i) {
        if (i) out += '/';
        out += output[i];
    }
    return out;
}

std::string escape_rfc3986(const std::string& s) {
    // urllib.parse.quote(s, safe="% /;:@&=+$,!~*'()?#[]"); alphanumerics
    // and "_.-~" are always safe.
    static const std::string kSafe = "%/;:@&=+$,!~*'()?#[]";
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    for (size_t i = 0; i < s.size();) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-' || c == '~' ||
                    kSafe.find(static_cast<char>(c)) != std::string::npos;
        if (safe) {
            out += static_cast<char>(c);
            ++i;
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 0xF];
            ++i;
        }
    }
    return out;
}

std::string normalize_url(const std::string& url) {
    UrlParts parsed = urlparse(url);
    std::string path = remove_dot_segments(parsed.path);
    if (parsed.scheme == "file" && path.compare(0, 2, "//") == 0 &&
        parsed.path.compare(0, 2, "//") != 0) {
        // Strip leading slashes, keep one.
        size_t first = path.find_first_not_of('/');
        path = "/" + (first == std::string::npos ? "" : path.substr(first));
    }
    UrlParts normalized = parsed;
    normalized.netloc = idna_encode(parsed.netloc);
    normalized.path = escape_rfc3986(path);
    normalized.params = escape_rfc3986(parsed.params);
    normalized.query = escape_rfc3986(parsed.query);
    normalized.fragment = escape_rfc3986(parsed.fragment);
    std::string out = urlunsplit(normalized);
    if (normalized.scheme == "file" && normalized.netloc.empty() &&
        normalized.path.compare(0, 2, "//") == 0 &&
        out.compare(7, normalized.path.size(), normalized.path) != 0) {
        size_t pos = out.find("file:");
        if (pos != std::string::npos) out.replace(pos, 5, "file://");
    }
    return out;
}

// ---------- select_proxy / proxy_bypass ----------

bool proxy_bypass_environment(const std::string& hostport, const std::string& no_proxy) {
    if (no_proxy == "*") return true;
    std::string host = to_lower_ascii(hostport);
    auto [hostonly, port] = splitport(host);
    (void)port;
    size_t start = 0;
    while (true) {
        size_t comma = no_proxy.find(',', start);
        std::string name = no_proxy.substr(start, comma == std::string::npos
                                                       ? std::string::npos
                                                       : comma - start);
        name = strip_ascii(name);
        if (!name.empty()) {
            size_t dot = name.find_first_not_of('.');
            name = dot == std::string::npos ? "" : name.substr(dot);
            name = to_lower_ascii(name);
            if (hostonly == name || host == name) return true;
            std::string dotted = "." + name;
            if (hostonly.size() >= dotted.size() &&
                hostonly.compare(hostonly.size() - dotted.size(), dotted.size(), dotted) == 0) {
                return true;
            }
            if (host.size() >= dotted.size() &&
                host.compare(host.size() - dotted.size(), dotted.size(), dotted) == 0) {
                return true;
            }
        }
        if (comma == std::string::npos) break;
        start = comma + 1;
    }
    return false;
}

std::optional<std::string> select_proxy(
    const std::string& url,
    const std::map<std::string, std::optional<std::string>>& proxies) {
    UrlParts parts = urlparse(url);
    auto [hostname, port] = split_hostname_port(parts.netloc);
    std::string hostport = hostname;
    if (port.has_value()) hostport += ":" + std::to_string(*port);
    auto no_it = proxies.find("no");
    if (no_it != proxies.end()) {
        if (!no_it->second.has_value()) {
            // Python raises AttributeError here (None.split).
            throw std::invalid_argument("select_proxy: proxies['no'] is None");
        }
        if (proxy_bypass_environment(hostport, *no_it->second)) return std::nullopt;
        // proxy_bypass(): system settings (macOS/Windows only); always
        // False on Linux.
    }
    std::string scheme = parts.scheme.empty() ? "http" : parts.scheme;
    auto it = proxies.find(scheme);
    if (it != proxies.end() && it->second.has_value()) return it->second;
    auto all_it = proxies.find("all");
    if (all_it != proxies.end() && all_it->second.has_value()) return all_it->second;
    return std::nullopt;
}

bool should_strip_sensitive_headers(const std::string& old_url, const std::string& new_url) {
    UrlParts old_p = urlparse(old_url);
    UrlParts new_p = urlparse(new_url);
    auto [old_host, old_port_opt] = split_hostname_port(old_p.netloc);
    auto [new_host, new_port_opt] = split_hostname_port(new_p.netloc);
    int old_port = old_port_opt.has_value() ? *old_port_opt : default_port(old_p.scheme);
    int new_port = new_port_opt.has_value() ? *new_port_opt : default_port(new_p.scheme);
    if (old_host != new_host) return true;
    if (old_p.scheme != new_p.scheme &&
        !(old_p.scheme == "http" && new_p.scheme == "https")) {
        return true;
    }
    if (old_port != new_port &&
        !(old_port == default_port("http") && new_port == default_port("https"))) {
        return true;
    }
    return false;
}

bool is_https_downgrade(const std::string& old_url,
                        const std::string& new_url) {
    UrlAuthority o = parse_url_authority(old_url);
    UrlAuthority n = parse_url_authority(new_url);
    return o.valid && n.valid && o.scheme == "https" &&
           n.scheme == "http";
}

long clamp_max_redirects(long value) {
    if (value < 0) return 0;
    if (value > 30) return 30;
    return value;
}

int clamp_http_retries(int value) {
    if (value < 1) return 1;
    if (value > 10) return 10;
    return value;
}

bool is_referer_header_name(const std::string& name) {
    std::string n;
    for (unsigned char c : name) n += (char)std::tolower(c);
    return n == "referer" || n == "referrer";
}

std::optional<std::string> referer_origin_only(const std::string& referer) {
    UrlAuthority a = parse_url_authority(referer);
    if (!a.valid || (a.scheme != "http" && a.scheme != "https") ||
        a.host.empty())
        return std::nullopt;
    std::string out = a.scheme + "://" + a.host;
    long def = a.scheme == "https" ? 443 : 80;
    if (a.port > 0 && a.port != def) out += ":" + std::to_string(a.port);
    out += "/";
    return out;
}

std::optional<std::string> referer_for_target(const std::string& referer,
                                              const std::string& target_url) {
    UrlAuthority r = parse_url_authority(referer);
    UrlAuthority t = parse_url_authority(target_url);
    if (!r.valid || (r.scheme != "http" && r.scheme != "https"))
        return std::nullopt;
    if (t.valid && r.scheme == t.scheme && r.host == t.host &&
        r.port == t.port)
        return referer;
    return referer_origin_only(referer);
}

bool is_sensitive_http_header_name(const std::string& name) {
    std::string n;
    n.reserve(name.size());
    for (unsigned char c : name) n += (char)std::tolower(c);
    static const char* const kSafe[] = {
        "accept", "accept-charset", "accept-encoding", "accept-language",
        "cache-control", "connection", "content-type", "dnt",
        "if-match", "if-modified-since", "if-none-match", "if-range",
        "if-unmodified-since", "keep-alive", "max-forwards", "pragma",
        "priority", "range", "referer", "referrer", "te",
        "upgrade-insecure-requests", "user-agent", "x-requested-with",
        // Browser fetch-metadata / client-hint headers, exact
        // names only (a prefix rule let Sec-Fetch-Token and
        // Sec-Ch-Ua-Auth through as "safe").
        "sec-ch-ua", "sec-ch-ua-arch", "sec-ch-ua-bitness",
        "sec-ch-ua-form-factor", "sec-ch-ua-full-version",
        "sec-ch-ua-full-version-list", "sec-ch-ua-mobile",
        "sec-ch-ua-model", "sec-ch-ua-platform",
        "sec-ch-ua-platform-version", "sec-ch-ua-wow64",
        "sec-fetch-dest", "sec-fetch-mode", "sec-fetch-site",
        "sec-fetch-user", "sec-purpose",
    };
    for (const char* safe : kSafe)
        if (n == safe) return false;
    return true;
}

std::map<std::string, std::string> strip_sensitive_headers_cross_origin(
    const std::map<std::string, std::string>& headers,
    const std::string& base_url, const std::string& target_url) {
    UrlAuthority base = parse_url_authority(base_url);
    UrlAuthority target = parse_url_authority(target_url);
    if (base.valid && target.valid && base.scheme == target.scheme &&
        base.host == target.host && base.port == target.port)
        return headers;
    std::map<std::string, std::string> out;
    for (const auto& kv : headers) {
        if (is_sensitive_http_header_name(kv.first)) continue;
        if (is_referer_header_name(kv.first)) {
            if (auto r = referer_for_target(kv.second, target_url))
                out[kv.first] = *r;
            continue;
        }
        out[kv.first] = kv.second;
    }
    return out;
}

}  // namespace ytdlp
