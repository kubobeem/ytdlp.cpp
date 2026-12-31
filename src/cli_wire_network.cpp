// See cli_wire_network.hpp.
#include "cli_wire_network.hpp"

#include <cctype>
#include <cstdint>

namespace ytdlp {
namespace {

std::string lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool has_ctl_or_space(const std::string& s) {
    for (unsigned char c : s)
        if (c <= ' ' || c == 0x7f) return true;
    return false;
}

// Dotted-quad IPv4 -> host-order value.  Leading zeros are
// rejected (octal ambiguity, same fail-closed stance as the
// cookie jar's IP handling).
bool parse_ipv4(const std::string& s, std::uint32_t& out) {
    std::uint32_t addr = 0;
    size_t pos = 0;
    for (int part = 0; part < 4; ++part) {
        size_t dot = s.find('.', pos);
        std::string tok = s.substr(
            pos, part == 3 ? std::string::npos : dot - pos);
        if (tok.empty() || tok.size() > 3) return false;
        if (tok.size() > 1 && tok[0] == '0') return false;
        unsigned v = 0;
        for (char c : tok) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return false;
            v = v * 10 + static_cast<unsigned>(c - '0');
        }
        if (v > 255) return false;
        addr = (addr << 8) | v;
        if (part < 3) {
            if (dot == std::string::npos) return false;
            pos = dot + 1;
        }
    }
    out = addr;
    return true;
}

std::string format_ipv4(std::uint32_t a) {
    return std::to_string((a >> 24) & 0xff) + "." +
           std::to_string((a >> 16) & 0xff) + "." +
           std::to_string((a >> 8) & 0xff) + "." +
           std::to_string(a & 0xff);
}

// Loose IPv6 literal check: hex groups, at most one "::", an
// optional trailing dotted-quad, no zone id (curl's --interface
// would take one, but a zone is meaningless as a bind address
// here and upstream's socket bind rejects it too).
bool valid_ipv6(const std::string& s) {
    if (s.empty() || s.find(':') == std::string::npos) return false;
    if (s.find('%') != std::string::npos) return false;
    int dc = 0;
    for (size_t i = 0; i + 1 < s.size(); ++i)
        if (s[i] == ':' && s[i + 1] == ':') ++dc;
    if (dc > 1) return false;
    int groups = 0;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t colon = s.find(':', pos);
        std::string tok = s.substr(pos, colon - pos);
        if (!tok.empty()) {
            if (tok.find('.') != std::string::npos) {
                std::uint32_t v4;
                if (!parse_ipv4(tok, v4)) return false;
                groups += 2;
            } else {
                if (tok.size() > 4) return false;
                for (char c : tok)
                    if (!std::isxdigit(static_cast<unsigned char>(c)))
                        return false;
                ++groups;
            }
        }
        if (colon == std::string::npos) break;
        pos = colon + 1;
    }
    return dc ? groups < 8 : groups == 8;
}

// "a.b.c.d/nn" -> canonical geo_bypass value, or "" when invalid.
std::string parse_cidr(const std::string& s) {
    size_t slash = s.rfind('/');
    if (slash == std::string::npos) return "";
    std::uint32_t addr;
    if (!parse_ipv4(s.substr(0, slash), addr)) return "";
    std::string pfx = s.substr(slash + 1);
    if (pfx.empty() || pfx.size() > 2) return "";
    int bits = 0;
    for (char c : pfx) {
        if (!std::isdigit(static_cast<unsigned char>(c))) return "";
        bits = bits * 10 + (c - '0');
    }
    if (bits > 32) return "";
    std::uint32_t mask = bits == 0 ? 0u : (0xffffffffu << (32 - bits));
    return format_ipv4(addr & mask) + "/" + std::to_string(bits);
}

bool valid_proxy_url(const std::string& s) {
    if (has_ctl_or_space(s)) return false;
    size_t scheme_end = s.find("://");
    if (scheme_end == std::string::npos) return false;
    std::string scheme = lower(s.substr(0, scheme_end));
    if (scheme != "http" && scheme != "https" && scheme != "socks4" &&
        scheme != "socks4a" && scheme != "socks5" && scheme != "socks5h")
        return false;
    std::string rest = s.substr(scheme_end + 3);
    // Authority ends at the first path/query/fragment delimiter.
    size_t auth_end = rest.find_first_of("/?#");
    std::string auth = rest.substr(0, auth_end);
    size_t at = auth.rfind('@');
    std::string hostport = at == std::string::npos ? auth : auth.substr(at + 1);
    if (hostport.empty()) return false;
    std::string host = hostport;
    if (hostport[0] == '[') {  // IPv6 literal
        size_t close = hostport.find(']');
        if (close == std::string::npos ||
            !valid_ipv6(hostport.substr(1, close - 1)))
            return false;
        host = hostport.substr(0, close + 1);
        if (close + 1 < hostport.size()) {
            if (hostport[close + 1] != ':') return false;
            std::string port = hostport.substr(close + 2);
            if (port.empty()) return false;
            long p = 0;
            for (char c : port) {
                if (!std::isdigit(static_cast<unsigned char>(c))) return false;
                p = p * 10 + (c - '0');
                if (p > 65535) return false;
            }
            if (p == 0) return false;
        }
        return true;
    }
    size_t colon = hostport.rfind(':');
    if (colon != std::string::npos) {
        host = hostport.substr(0, colon);
        std::string port = hostport.substr(colon + 1);
        if (port.empty()) return false;
        long p = 0;
        for (char c : port) {
            if (!std::isdigit(static_cast<unsigned char>(c))) return false;
            p = p * 10 + (c - '0');
            if (p > 65535) return false;
        }
        if (p == 0) return false;
    }
    return !host.empty() && host.find(':') == std::string::npos;
}

std::string set_geo_bypass(NetworkCliOptions& opts, const std::string& v,
                           const std::string& opt) {
    std::string lv = lower(v);
    if (lv == "default" || lv == "never") {
        opts.geo_bypass = lv;
        return "";
    }
    if (std::string cidr = parse_cidr(v); !cidr.empty()) {
        opts.geo_bypass = cidr;
        return "";
    }
    if (v.size() == 2 &&
        std::isalpha(static_cast<unsigned char>(v[0])) &&
        std::isalpha(static_cast<unsigned char>(v[1])))
        return opt +
               ": geo-bypass by country code is not supported (no geo "
               "IP database in this build); pass an IP block in CIDR "
               "notation instead, e.g. --xff 203.0.113.0/24";
    return "invalid " + opt +
           " value (expected \"default\", \"never\", an IP block in "
           "CIDR notation, or a two-letter country code)";
}

}  // namespace

bool is_network_long_option(const std::string& name) {
    return network_long_option_takes_value(name) ||
           name == "--force-ipv4" || name == "--force-ipv6" ||
           name == "--geo-bypass" || name == "--no-geo-bypass" ||
           name == "--prefer-insecure" || name == "--prefer-unsecure" ||
           name == "--legacy-server-connect" ||
           name == "--no-check-certificates" ||
           name == "--list-impersonate-targets";
}

bool network_long_option_takes_value(const std::string& name) {
    return name == "--proxy" || name == "--source-address" ||
           name == "--impersonate" ||
           name == "--geo-verification-proxy" ||
           name == "--cn-verification-proxy" || name == "--xff" ||
           name == "--geo-bypass-country" ||
           name == "--geo-bypass-ip-block" || name == "--referer" ||
           name == "--add-headers";
}

std::string apply_network_long_option(
    NetworkCliOptions& opts, const std::string& name,
    const std::optional<std::string>& value) {
    if (!network_long_option_takes_value(name)) {
        if (value)
            return "option " + name + " does not take a value";
        if (name == "--force-ipv4") {
            opts.source_address = "0.0.0.0";
            opts.ip_resolve = 4;
        } else if (name == "--force-ipv6") {
            opts.source_address = "::";
            opts.ip_resolve = 6;
        } else if (name == "--geo-bypass") {
            opts.geo_bypass = "default";
        } else if (name == "--no-geo-bypass") {
            opts.geo_bypass = "never";
        } else if (name == "--prefer-insecure" ||
                   name == "--prefer-unsecure") {
            opts.prefer_insecure = true;
        } else if (name == "--legacy-server-connect") {
            opts.legacy_server_connect = true;
        } else if (name == "--no-check-certificates") {
            opts.no_check_certificate = true;
        } else if (name == "--list-impersonate-targets") {
            opts.list_impersonate_targets = true;
        } else {
            return "unknown option: " + name;
        }
        return "";
    }
    if (!value) return "option " + name + " requires a value";
    const std::string& v = *value;
    if (name == "--proxy") {
        if (!v.empty() && !valid_proxy_url(v))
            return "invalid --proxy value (expected e.g. "
                   "http://host:port or socks5://user:pass@host:port, "
                   "or \"\" for a direct connection)";
        opts.proxy = v;
        return "";
    }
    if (name == "--source-address") {
        std::uint32_t v4;
        if (parse_ipv4(v, v4)) {
            opts.source_address = v;
            opts.ip_resolve = 4;
            return "";
        }
        if (valid_ipv6(v)) {
            opts.source_address = v;
            opts.ip_resolve = 6;
            return "";
        }
        return "invalid --source-address value (expected an IPv4 or "
               "IPv6 address to bind to)";
    }
    if (name == "--impersonate")
        return "--impersonate is not supported: no impersonate "
               "targets are available in this build (see "
               "--list-impersonate-targets)";
    if (name == "--geo-verification-proxy" ||
        name == "--cn-verification-proxy")
        return name +
               " is not supported: geo-verification requests are "
               "not implemented in this build, so the proxy would "
               "never be used";
    if (name == "--xff") return set_geo_bypass(opts, v, name);
    if (name == "--geo-bypass-country") {
        // Deprecated upstream spelling of --xff CODE.
        if (v.size() != 2 ||
            !std::isalpha(static_cast<unsigned char>(v[0])) ||
            !std::isalpha(static_cast<unsigned char>(v[1])))
            return "invalid --geo-bypass-country value (expected a "
                   "two-letter ISO 3166-2 country code)";
        return set_geo_bypass(opts, v, name);
    }
    if (name == "--geo-bypass-ip-block") {
        std::string cidr = parse_cidr(v);
        if (cidr.empty())
            return "invalid --geo-bypass-ip-block value (expected an "
                   "IP block in CIDR notation)";
        opts.geo_bypass = cidr;
        return "";
    }
    if (name == "--referer") {
        if (has_ctl_or_space(v))
            return "invalid --referer value (expected a URL)";
        opts.referer = v;
        return "";
    }
    if (name == "--add-headers") {
        size_t colon = v.find(':');
        if (colon == std::string::npos || colon == 0)
            return "invalid --add-headers value (expected "
                   "FIELD:VALUE)";
        std::string field = v.substr(0, colon);
        for (char c : field)
            if (!std::isalnum(static_cast<unsigned char>(c)) && c != '-' &&
                c != '_')
                return "invalid --add-headers field name";
        std::string val = v.substr(colon + 1);
        size_t first = val.find_first_not_of(" \t");
        val = first == std::string::npos ? "" : val.substr(first);
        for (unsigned char c : val)
            if (c == '\r' || c == '\n' || c == '\0')
                return "invalid --add-headers value (control "
                       "characters are not allowed in a header value)";
        std::string lf = lower(field);
        // Framing / hop-by-hop headers would let a header value
        // smuggle a second request; Cookie has its own options
        // with jar semantics.  Everything else (incl.
        // Authorization) is the user's explicit choice and is
        // still stripped on cross-origin redirects by the
        // session layer.
        if (lf == "cookie")
            return "--add-headers Cookie is not supported; pass "
                   "cookies with --cookies FILE or "
                   "--cookies-from-browser BROWSER";
        if (lf == "host" || lf == "content-length" ||
            lf == "transfer-encoding" || lf == "connection" ||
            lf == "proxy-authorization" || lf == "proxy-connection")
            return "--add-headers " + field +
                   " is not supported (framing/hop-by-hop header)";
        for (auto it = opts.headers.begin(); it != opts.headers.end();)
            it = lower(it->first) == lf ? opts.headers.erase(it) : ++it;
        opts.headers[field] = val;
        return "";
    }
    return "unknown option: " + name;
}

std::string apply_network_short_option(NetworkCliOptions& opts, char c) {
    if (c == '4') return apply_network_long_option(opts, "--force-ipv4", std::nullopt);
    if (c == '6') return apply_network_long_option(opts, "--force-ipv6", std::nullopt);
    return std::string("unknown option: -") + c;
}

std::string network_unsupported_error(const NetworkCliOptions& opts) {
    if (opts.no_check_certificate)
        return "--no-check-certificates is not supported: HTTPS "
               "certificate verification is always on in this build";
    if (opts.legacy_server_connect)
        return "--legacy-server-connect is not supported: the HTTP "
               "backend cannot enable unsafe legacy TLS "
               "renegotiation";
    return "";
}

std::string geo_bypass_xff(const std::string& geo_bypass) {
    std::string cidr = parse_cidr(geo_bypass);
    if (cidr.empty()) return "";
    size_t slash = cidr.rfind('/');
    std::uint32_t addr;
    if (!parse_ipv4(cidr.substr(0, slash), addr)) return "";
    int bits = std::stoi(cidr.substr(slash + 1));
    if (bits < 32) addr += 1;
    return format_ipv4(addr);
}

void apply_network_to_http_options(const NetworkCliOptions& opts,
                                   HttpOptions& http) {
    http.proxy = opts.proxy;
    http.source_address = opts.source_address;
    http.ip_resolve = opts.ip_resolve;
    http.default_headers = opts.headers;
    auto set_header = [&http](const std::string& field,
                              const std::string& val) {
        std::string lf = lower(field);
        for (auto it = http.default_headers.begin();
             it != http.default_headers.end();)
            it = lower(it->first) == lf ? http.default_headers.erase(it)
                                         : ++it;
        http.default_headers[field] = val;
    };
    // Upstream precedence: --referer and the geo-bypass XFF win
    // over the same field given via --add-headers.
    if (!opts.referer.empty()) set_header("Referer", opts.referer);
    if (std::string xff = geo_bypass_xff(opts.geo_bypass); !xff.empty())
        set_header("X-Forwarded-For", xff);
}

void apply_network_params(const NetworkCliOptions& opts, Value& params) {
    if (opts.proxy) params.set("proxy", Value(*opts.proxy));
    if (!opts.source_address.empty())
        params.set("source_address", Value(opts.source_address));
    if (!opts.geo_bypass.empty())
        params.set("geo_bypass", Value(opts.geo_bypass));
    if (!opts.headers.empty()) {
        Value hdrs = Value::object({});
        for (const auto& [k, v] : opts.headers) hdrs.set(k, Value(v));
        params.set("headers", hdrs);
    }
    if (!opts.referer.empty()) params.set("referer", Value(opts.referer));
    if (opts.prefer_insecure) params.set("prefer_insecure", Value(true));
}

}  // namespace ytdlp
