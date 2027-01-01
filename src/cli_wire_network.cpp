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
        std::isalpha(static_cast<unsigned char>(v[1]))) {
        // Country code: resolved to an XFF address through the
        // GeoUtils table at session-build time.  Unknown codes
        // are accepted here (upstream parity) and warned about
        // by run_cli, since they yield no X-Forwarded-For.
        opts.geo_bypass = v;
        return "";
    }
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
           name == "--list-impersonate-targets" ||
           name == "--enable-file-urls";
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
        } else if (name == "--enable-file-urls") {
            opts.enable_file_urls = true;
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

namespace {
// GeoUtils._country_ip_map, ported verbatim from the pinned
// upstream (yt-dlp 2026.12.12, yt_dlp/utils/_utils.py): one
// major IPv4 block per country code.
const std::pair<const char*, const char*> kCountryIpBlocks[] = {
    {"AD", "46.172.224.0/19"}, {"AE", "94.200.0.0/13"}, {"AF", "149.54.0.0/17"}, {"AG", "209.59.64.0/18"},
    {"AI", "204.14.248.0/21"}, {"AL", "46.99.0.0/16"}, {"AM", "46.70.0.0/15"}, {"AO", "105.168.0.0/13"},
    {"AP", "182.50.184.0/21"}, {"AQ", "23.154.160.0/24"}, {"AR", "181.0.0.0/12"}, {"AS", "202.70.112.0/20"},
    {"AT", "77.116.0.0/14"}, {"AU", "1.128.0.0/11"}, {"AW", "181.41.0.0/18"}, {"AX", "185.217.4.0/22"},
    {"AZ", "5.197.0.0/16"}, {"BA", "31.176.128.0/17"}, {"BB", "65.48.128.0/17"}, {"BD", "114.130.0.0/16"},
    {"BE", "57.0.0.0/8"}, {"BF", "102.178.0.0/15"}, {"BG", "95.42.0.0/15"}, {"BH", "37.131.0.0/17"},
    {"BI", "154.117.192.0/18"}, {"BJ", "137.255.0.0/16"}, {"BL", "185.212.72.0/23"}, {"BM", "196.12.64.0/18"},
    {"BN", "156.31.0.0/16"}, {"BO", "161.56.0.0/16"}, {"BQ", "161.0.80.0/20"}, {"BR", "191.128.0.0/12"},
    {"BS", "24.51.64.0/18"}, {"BT", "119.2.96.0/19"}, {"BW", "168.167.0.0/16"}, {"BY", "178.120.0.0/13"},
    {"BZ", "179.42.192.0/18"}, {"CA", "99.224.0.0/11"}, {"CD", "41.243.0.0/16"}, {"CF", "197.242.176.0/21"},
    {"CG", "160.113.0.0/16"}, {"CH", "85.0.0.0/13"}, {"CI", "102.136.0.0/14"}, {"CK", "202.65.32.0/19"},
    {"CL", "152.172.0.0/14"}, {"CM", "102.244.0.0/14"}, {"CN", "36.128.0.0/10"}, {"CO", "181.240.0.0/12"},
    {"CR", "201.192.0.0/12"}, {"CU", "152.206.0.0/15"}, {"CV", "165.90.96.0/19"}, {"CW", "190.88.128.0/17"},
    {"CY", "31.153.0.0/16"}, {"CZ", "88.100.0.0/14"}, {"DE", "53.0.0.0/8"}, {"DJ", "197.241.0.0/17"},
    {"DK", "87.48.0.0/12"}, {"DM", "192.243.48.0/20"}, {"DO", "152.166.0.0/15"}, {"DZ", "41.96.0.0/12"},
    {"EC", "186.68.0.0/15"}, {"EE", "90.190.0.0/15"}, {"EG", "156.160.0.0/11"}, {"ER", "196.200.96.0/20"},
    {"ES", "88.0.0.0/11"}, {"ET", "196.188.0.0/14"}, {"EU", "2.16.0.0/13"}, {"FI", "91.152.0.0/13"},
    {"FJ", "144.120.0.0/16"}, {"FK", "80.73.208.0/21"}, {"FM", "119.252.112.0/20"}, {"FO", "88.85.32.0/19"},
    {"FR", "90.0.0.0/9"}, {"GA", "41.158.0.0/15"}, {"GB", "25.0.0.0/8"}, {"GD", "74.122.88.0/21"},
    {"GE", "31.146.0.0/16"}, {"GF", "161.22.64.0/18"}, {"GG", "62.68.160.0/19"}, {"GH", "154.160.0.0/12"},
    {"GI", "95.164.0.0/16"}, {"GL", "88.83.0.0/19"}, {"GM", "160.182.0.0/15"}, {"GN", "197.149.192.0/18"},
    {"GP", "104.250.0.0/19"}, {"GQ", "105.235.224.0/20"}, {"GR", "94.64.0.0/13"}, {"GT", "168.234.0.0/16"},
    {"GU", "168.123.0.0/16"}, {"GW", "197.214.80.0/20"}, {"GY", "181.41.64.0/18"}, {"HK", "113.252.0.0/14"},
    {"HN", "181.210.0.0/16"}, {"HR", "93.136.0.0/13"}, {"HT", "148.102.128.0/17"}, {"HU", "84.0.0.0/14"},
    {"ID", "39.192.0.0/10"}, {"IE", "87.32.0.0/12"}, {"IL", "79.176.0.0/13"}, {"IM", "5.62.80.0/20"},
    {"IN", "117.192.0.0/10"}, {"IO", "203.83.48.0/21"}, {"IQ", "37.236.0.0/14"}, {"IR", "2.176.0.0/12"},
    {"IS", "82.221.0.0/16"}, {"IT", "79.0.0.0/10"}, {"JE", "87.244.64.0/18"}, {"JM", "72.27.0.0/17"},
    {"JO", "176.29.0.0/16"}, {"JP", "133.0.0.0/8"}, {"KE", "105.48.0.0/12"}, {"KG", "158.181.128.0/17"},
    {"KH", "36.37.128.0/17"}, {"KI", "103.25.140.0/22"}, {"KM", "197.255.224.0/20"}, {"KN", "198.167.192.0/19"},
    {"KP", "175.45.176.0/22"}, {"KR", "175.192.0.0/10"}, {"KW", "37.36.0.0/14"}, {"KY", "64.96.0.0/15"},
    {"KZ", "2.72.0.0/13"}, {"LA", "115.84.64.0/18"}, {"LB", "178.135.0.0/16"}, {"LC", "24.92.144.0/20"},
    {"LI", "82.117.0.0/19"}, {"LK", "112.134.0.0/15"}, {"LR", "102.183.0.0/16"}, {"LS", "129.232.0.0/17"},
    {"LT", "78.56.0.0/13"}, {"LU", "188.42.0.0/16"}, {"LV", "46.109.0.0/16"}, {"LY", "41.252.0.0/14"},
    {"MA", "105.128.0.0/11"}, {"MC", "88.209.64.0/18"}, {"MD", "37.246.0.0/16"}, {"ME", "178.175.0.0/17"},
    {"MF", "74.112.232.0/21"}, {"MG", "154.126.0.0/17"}, {"MH", "117.103.88.0/21"}, {"MK", "77.28.0.0/15"},
    {"ML", "154.118.128.0/18"}, {"MM", "37.111.0.0/17"}, {"MN", "49.0.128.0/17"}, {"MO", "60.246.0.0/16"},
    {"MP", "202.88.64.0/20"}, {"MQ", "109.203.224.0/19"}, {"MR", "41.188.64.0/18"}, {"MS", "208.90.112.0/22"},
    {"MT", "46.11.0.0/16"}, {"MU", "105.16.0.0/12"}, {"MV", "27.114.128.0/18"}, {"MW", "102.70.0.0/15"},
    {"MX", "187.192.0.0/11"}, {"MY", "175.136.0.0/13"}, {"MZ", "197.218.0.0/15"}, {"NA", "41.182.0.0/16"},
    {"NC", "101.101.0.0/18"}, {"NE", "197.214.0.0/18"}, {"NF", "203.17.240.0/22"}, {"NG", "105.112.0.0/12"},
    {"NI", "186.76.0.0/15"}, {"NL", "145.96.0.0/11"}, {"NO", "84.208.0.0/13"}, {"NP", "36.252.0.0/15"},
    {"NR", "203.98.224.0/19"}, {"NU", "49.156.48.0/22"}, {"NZ", "49.224.0.0/14"}, {"OM", "5.36.0.0/15"},
    {"PA", "186.72.0.0/15"}, {"PE", "186.160.0.0/14"}, {"PF", "123.50.64.0/18"}, {"PG", "124.240.192.0/19"},
    {"PH", "49.144.0.0/13"}, {"PK", "39.32.0.0/11"}, {"PL", "83.0.0.0/11"}, {"PM", "70.36.0.0/20"},
    {"PR", "66.50.0.0/16"}, {"PS", "188.161.0.0/16"}, {"PT", "85.240.0.0/13"}, {"PW", "202.124.224.0/20"},
    {"PY", "181.120.0.0/14"}, {"QA", "37.210.0.0/15"}, {"RE", "102.35.0.0/16"}, {"RO", "79.112.0.0/13"},
    {"RS", "93.86.0.0/15"}, {"RU", "5.136.0.0/13"}, {"RW", "41.186.0.0/16"}, {"SA", "188.48.0.0/13"},
    {"SB", "202.1.160.0/19"}, {"SC", "154.192.0.0/11"}, {"SD", "102.120.0.0/13"}, {"SE", "78.64.0.0/12"},
    {"SG", "8.128.0.0/10"}, {"SI", "188.196.0.0/14"}, {"SK", "78.98.0.0/15"}, {"SL", "102.143.0.0/17"},
    {"SM", "89.186.32.0/19"}, {"SN", "41.82.0.0/15"}, {"SO", "154.115.192.0/18"}, {"SR", "186.179.128.0/17"},
    {"SS", "105.235.208.0/21"}, {"ST", "197.159.160.0/19"}, {"SV", "168.243.0.0/16"}, {"SX", "190.102.0.0/20"},
    {"SY", "5.0.0.0/16"}, {"SZ", "41.84.224.0/19"}, {"TC", "65.255.48.0/20"}, {"TD", "154.68.128.0/19"},
    {"TG", "196.168.0.0/14"}, {"TH", "171.96.0.0/13"}, {"TJ", "85.9.128.0/18"}, {"TK", "27.96.24.0/21"},
    {"TL", "180.189.160.0/20"}, {"TM", "95.85.96.0/19"}, {"TN", "197.0.0.0/11"}, {"TO", "175.176.144.0/21"},
    {"TR", "78.160.0.0/11"}, {"TT", "186.44.0.0/15"}, {"TV", "202.2.96.0/19"}, {"TW", "120.96.0.0/11"},
    {"TZ", "156.156.0.0/14"}, {"UA", "37.52.0.0/14"}, {"UG", "102.80.0.0/13"}, {"US", "6.0.0.0/8"},
    {"UY", "167.56.0.0/13"}, {"UZ", "84.54.64.0/18"}, {"VA", "212.77.0.0/19"}, {"VC", "207.191.240.0/21"},
    {"VE", "186.88.0.0/13"}, {"VG", "66.81.192.0/20"}, {"VI", "146.226.0.0/16"}, {"VN", "14.160.0.0/11"},
    {"VU", "202.80.32.0/20"}, {"WF", "117.20.32.0/21"}, {"WS", "202.4.32.0/19"}, {"YE", "134.35.0.0/16"},
    {"YT", "41.242.116.0/22"}, {"ZA", "41.0.0.0/11"}, {"ZM", "102.144.0.0/13"}, {"ZW", "102.177.192.0/18"},
};

const char* country_ip_block(const std::string& code) {
    if (code.size() != 2) return nullptr;
    std::string up = code;
    for (char& c : up)
        c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    for (const auto& [cc, block] : kCountryIpBlocks)
        if (up == cc) return block;
    return nullptr;
}
}  // namespace

bool geo_bypass_country_known(const std::string& code) {
    return country_ip_block(code) != nullptr;
}

std::string geo_bypass_xff(const std::string& geo_bypass) {
    std::string value = geo_bypass;
    if (const char* block = country_ip_block(value)) value = block;
    std::string cidr = parse_cidr(value);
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
    // Merge, never clobber: make_default_cli_deps has already
    // resolved the proxy map / source address / cli_http_headers
    // (user-agent + referer precedence) into `http`; this layer
    // only adds what those paths do not carry (geo XFF,
    // enable_file_urls, ip family) plus any network field the
    // caller set directly on NetworkCliOptions.
    if (opts.proxy) http.proxy = opts.proxy;
    if (!opts.source_address.empty()) {
        http.source_address = opts.source_address;
        http.ip_resolve = opts.ip_resolve;
    }
    http.enable_file_urls = http.enable_file_urls || opts.enable_file_urls;
    auto has_header = [&http](const std::string& field) {
        std::string lf = lower(field);
        for (const auto& [k, v] : http.default_headers) {
            (void)v;
            if (lower(k) == lf) return true;
        }
        return false;
    };
    auto set_header = [&http](const std::string& field,
                              const std::string& val) {
        std::string lf = lower(field);
        for (auto it = http.default_headers.begin();
             it != http.default_headers.end();)
            it = lower(it->first) == lf ? http.default_headers.erase(it)
                                         : ++it;
        http.default_headers[field] = val;
    };
    for (const auto& [k, v] : opts.headers)
        if (!has_header(k)) http.default_headers[k] = v;
    // --referer beats a same-name --add-headers entry (verified
    // against the pinned oracle; see cli_http_headers).
    if (!opts.referer.empty()) set_header("Referer", opts.referer);
    // Geo XFF is setdefault, upstream-style: an explicit
    // --add-headers X-Forwarded-For wins over --xff (extractor
    // _request_webpage uses headers.setdefault and _calc_headers
    // only fills it when absent).
    if (std::string xff = geo_bypass_xff(opts.geo_bypass);
        !xff.empty() && !has_header("X-Forwarded-For"))
        http.default_headers["X-Forwarded-For"] = xff;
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
