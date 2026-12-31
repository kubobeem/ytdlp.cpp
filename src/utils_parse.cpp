#include "utils_parse.hpp"
#include "safe_parse.hpp"
#include <set>
#include <functional>
#include <memory>
#include "utils_date.hpp"
#include "utils_str.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <charconv>
#include <cstdio>
#include <cstdint>
#include <cstring>
#include <climits>
#include <random>
#include <regex>
#include <sstream>
#include <openssl/bn.h>
#include <openssl/hmac.h>
#include <openssl/evp.h>

namespace ytdlp {
namespace {

std::string lower_str(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}
std::string trim_str(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n");
    return a == std::string::npos ? "" : s.substr(a, b - a + 1);
}
std::string upper_str(std::string s) {
    for (auto& c : s) c = (char)std::toupper((unsigned char)c);
    return s;
}
// Python int(v): Value number -> trunc; string -> base-10 (or given base)
// with surrounding whitespace stripped; bool -> 0/1.
bool py_int(const Value& v, int base, long long& out) {
    if (v.is_bool()) { out = v.as_bool() ? 1 : 0; return true; }
    if (v.is_number()) {
        double d = v.as_number();
        if (!std::isfinite(d) || d < -9.223372036854776e18 ||
            d >= 9.223372036854776e18)
            return false;
        out = (long long)d;
        return true;
    }
    if (v.is_string()) {
        std::string s = trim_str(v.as_string());
        if (s.empty()) return false;
        auto n = parse_ll(s, base == 0 ? 10 : base);
        if (!n) return false;
        out = *n;
        return true;
    }
    return false;
}
bool py_float(const Value& v, double& out) {
    if (v.is_bool()) { out = v.as_bool() ? 1 : 0; return true; }
    if (v.is_number()) { out = v.as_number(); return true; }
    if (v.is_string()) {
        auto d = parse_double(trim_str(v.as_string()));
        if (!d) return false;
        out = *d;
        return true;
    }
    return false;
}
std::string b64url_encode(const std::vector<uint8_t>& data) {
    static const char* tbl = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve((data.size() + 2) / 3 * 4);
    for (size_t i = 0; i < data.size(); i += 3) {
        int rem = (int)(data.size() - i);
        uint32_t v = data[i] << 16 | (rem > 1 ? data[i + 1] << 8 : 0) | (rem > 2 ? data[i + 2] : 0);
        out += tbl[(v >> 18) & 63];
        out += tbl[(v >> 12) & 63];
        if (rem > 1) out += tbl[(v >> 6) & 63];
        if (rem > 2) out += tbl[v & 63];
    }
    return out;
}
std::vector<uint8_t> b64url_decode(const std::string& s) {
    std::string t = s;
    while (t.size() % 4) t += '=';
    std::vector<uint8_t> out;
    out.reserve(t.size() / 4 * 3);
    auto val = [](char c) -> int {
        if (c >= 'A' && c <= 'Z') return c - 'A';
        if (c >= 'a' && c <= 'z') return c - 'a' + 26;
        if (c >= '0' && c <= '9') return c - '0' + 52;
        if (c == '-' || c == '+') return 62;
        if (c == '_' || c == '/') return 63;
        return -1;
    };
    for (size_t i = 0; i + 4 <= t.size(); i += 4) {
        int a = val(t[i]), b = val(t[i + 1]), c2 = t[i + 2] == '=' ? 0 : val(t[i + 2]), d = t[i + 3] == '=' ? 0 : val(t[i + 3]);
        if (a < 0 || b < 0 || c2 < 0 || d < 0) break;
        uint32_t v = (a << 18) | (b << 12) | (c2 << 6) | d;
        out.push_back((uint8_t)(v >> 16));
        if (t[i + 2] != '=') out.push_back((uint8_t)(v >> 8));
        if (t[i + 3] != '=') out.push_back((uint8_t)v);
    }
    return out;
}

}  // namespace

std::optional<long long> int_or_none(const Value& v, double scale, std::optional<long long> def, int base) {
    double invscale = 1;
    if (invscale == 1 && scale < 1) { invscale = (long long)(1 / scale); scale = 1; }
    long long n;
    if (!py_int(v, base, n)) return def;
    // Python: int(v) * invscale // scale (floor division on ints)
    __int128 scaled128 = (__int128)n * (long long)invscale;
    if (scaled128 > (__int128)LLONG_MAX || scaled128 < (__int128)LLONG_MIN)
        return def;
    long long scaled = (long long)scaled128;
    long long sc = (long long)scale;
    if (sc == 0) return def;
    long long q = scaled / sc;
    if ((scaled % sc != 0) && ((scaled < 0) != (sc < 0))) --q;
    return q;
}
std::optional<double> float_or_none(const Value& v, double scale, double invscale, std::optional<double> def) {
    if (v.is_null()) return def;
    if (invscale == 1 && scale < 1) { invscale = (long long)(1 / scale); scale = 1; }
    double d;
    if (!py_float(v, d)) return def;
    return d * invscale / scale;
}
std::optional<std::string> str_or_none(const Value& v, const std::optional<std::string>& def) {
    if (v.is_null()) return def;
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_number()) {
        double d = v.as_number();
        if (d == std::trunc(d) && std::fabs(d) < 9e15) return std::to_string((long long)d);
        // Python str(float) is the shortest round-trip repr, not %.17g.
        char buf[64];
        auto r = std::to_chars(buf, buf + sizeof buf, d);
        if (r.ec == std::errc()) return std::string(buf, r.ptr);
        std::snprintf(buf, sizeof buf, "%.17g", d);
        return buf;
    }
    if (v.is_string()) return v.as_string();
    return def;
}
std::optional<bool> bool_or_none(const Value& v) {
    if (v.is_bool()) return v.as_bool();
    return std::nullopt;
}
std::optional<std::string> strip_or_none(const Value& v) {
    if (v.is_string()) return trim_str(v.as_string());
    return std::nullopt;
}
std::optional<std::string> url_or_none(const std::string& url) {
    if (url.empty()) return std::nullopt;
    std::string u = trim_str(url);
    static const std::regex re(R"(^(?:(?:https?|rtm(?:pt?[es]?|fp)|ftps?|wss?):)?//)");
    if (!std::regex_search(u, re)) return std::nullopt;
    return u;
}
std::optional<long long> str_to_int(const std::string& s) {
    // Linear equivalent of re.sub(r'[,\.\+]', '', s).
    std::string t;
    t.reserve(s.size());
    for (char c : s)
        if (c != ',' && c != '.' && c != '+') t += c;
    Value v(t);
    long long n;
    if (!py_int(v, 0, n)) return std::nullopt;
    return n;
}
std::optional<long long> str_to_int(const Value& v) {
    if (v.is_number()) {
        double d = v.as_number();
        if (!std::isfinite(d) || d < -9.223372036854776e18 ||
            d >= 9.223372036854776e18)
            return std::nullopt;
        return (long long)d;
    }
    if (v.is_string()) return str_to_int(v.as_string());
    return std::nullopt;
}

std::optional<double> parse_duration(const std::string& s_in) {
    if (s_in.empty()) return std::nullopt;
    std::string s = trim_str(s_in);
    if (s.empty()) return std::nullopt;
    std::optional<double> days, hours, mins, secs, ms;
    // --- Colon form, replicating Python's regex backtracking ---
    // Split on ':'. The last part may carry a '.fraction'. If the last core
    // part has >2 digits while a before-secs part exists, the last part is
    // instead the ms fraction attached with ':' (e.g. '103:050' -> 103.05).
    bool colon_ok = false;
    {
        std::string tmp = s;
        if (!tmp.empty() && (tmp.back() == 'Z' || tmp.back() == 'z')) tmp.pop_back();
        std::vector<std::string> parts;
        size_t pos = 0;
        while (true) {
            size_t f = tmp.find(':', pos);
            if (f == std::string::npos) { parts.push_back(tmp.substr(pos)); break; }
            parts.push_back(tmp.substr(pos, f - pos));
            pos = f + 1;
        }
        auto all_digits = [](const std::string& x) {
            return !x.empty() && std::all_of(x.begin(), x.end(), ::isdigit);
        };
        if (parts.size() >= 1 && parts.size() <= 4) {
            std::string last = parts.back();
            std::string frac;
            size_t dot = last.find('.');
            if (dot != std::string::npos) {
                std::string after = last.substr(dot + 1);
                if (!after.empty() && std::all_of(after.begin(), after.end(), ::isdigit)) {
                    frac = last.substr(dot);
                    last = last.substr(0, dot);
                }
            }
            if (all_digits(last)) {
                std::vector<std::string> core(parts.begin(), parts.end() - 1);
                core.push_back(last);
                std::string ms_str;
                if (!frac.empty()) ms_str = frac;
                else if (core.size() >= 2 && core.back().size() > 2) {
                    // Last part is the ms fraction (':' separator).
                    ms_str = "." + core.back();
                    core.pop_back();
                }
                bool core_ok = true;
                for (auto& c : core) if (!all_digits(c)) core_ok = false;
                if (core_ok && core.size() <= 4) {
                    // secs must be 1-2 digits when a before-secs part exists.
                    if (core.size() > 1 && core.back().size() > 2) core_ok = false;
                    if (core_ok) {
                        colon_ok = true;
                        secs = parse_double(core.back());
                        if (!ms_str.empty()) ms = parse_double("0" + ms_str);
                        std::vector<std::string> before(core.begin(), core.end() - 1);
                        if (before.size() == 3) { days = parse_double(before[0]); hours = parse_double(before[1]); mins = parse_double(before[2]); }
                        else if (before.size() == 2) { hours = parse_double(before[0]); mins = parse_double(before[1]); }
                        else if (before.size() == 1) { mins = parse_double(before[0]); }
                    }
                }
            }
        }
    }
    if (!colon_ok) {
        // ISO 8601 / word form
        static const std::regex iso_re(
            R"(^(?:P?(?:[0-9]+\s*y(?:ears?)?,?\s*)?(?:[0-9]+\s*m(?:onths?)?,?\s*)?(?:[0-9]+\s*w(?:eeks?)?,?\s*)?(?:([0-9]+)\s*d(?:ays?)?,?\s*)?T)?(?:([0-9]+)\s*h(?:(?:ou)?rs?)?,?\s*)?(?:([0-9]+)\s*m(?:in(?:ute)?s?)?,?\s*)?(?:([0-9]+)(\.[0-9]+)?\s*s(?:ec(?:ond)?s?)?\s*)?Z?$)",
            std::regex_constants::icase);
        std::smatch im;
        if (std::regex_match(s, im, iso_re) &&
            (im[1].matched || im[2].matched || im[3].matched || im[4].matched)) {
            if (im[1].matched) days = parse_double(im[1].str());
            if (im[2].matched) hours = parse_double(im[2].str());
            if (im[3].matched) mins = parse_double(im[3].str());
            if (im[4].matched) { secs = parse_double(im[4].str()); if (im[5].matched) ms = parse_double("0" + im[5].str()); }
        } else {
            static const std::regex hm_re(R"(^([0-9.]+)\s*(?:hours?|mins?\.?|minutes?)\s*Z?$)", std::regex_constants::icase);
            std::smatch hm;
            if (std::regex_match(s, hm, hm_re)) {
                std::string low = lower_str(s);
                if (low.find("hour") != std::string::npos) hours = parse_double(hm[1].str());
                else mins = parse_double(hm[1].str());
            } else return std::nullopt;
        }
    }
    double total = (days.value_or(0) * 86400) + (hours.value_or(0) * 3600) + (mins.value_or(0) * 60) +
                   secs.value_or(0) + ms.value_or(0);
    if (!std::isfinite(total)) return std::nullopt;
    return total;
}
std::optional<double> parse_duration(const Value& v) {
    if (!v.is_string()) return std::nullopt;
    return parse_duration(v.as_string());
}

std::optional<long long> lookup_unit_table(const std::map<std::string, double>& unit_table,
                                           const std::string& s, bool strict) {
    // Linear equivalent of the former dynamically-built regex
    // ^(\d+(?:[,.]\d+)?)\s*(unit1|unit2|...)\b($ if strict).
    // Building+compiling that regex on every call dominated
    // parse_filesize/parse_count; the scan below is O(n + units).
    size_t i = 0;
    while (i < s.size() && std::isdigit((unsigned char)s[i])) ++i;
    if (i == 0) return std::nullopt;
    size_t num_end = i;
    if (i < s.size() && (s[i] == '.' || (!strict && s[i] == ','))) {
        size_t j = i + 1;
        while (j < s.size() && std::isdigit((unsigned char)s[j])) ++j;
        if (j > i + 1) num_end = j;
    }
    std::string num_s(s.substr(0, num_end));
    std::replace(num_s.begin(), num_s.end(), ',', '.');
    auto num = parse_double(num_s);
    if (!num) return std::nullopt;
    auto is_word = [](char c) {
        return std::isalnum((unsigned char)c) || c == '_';
    };
    // Try longest units first (regex alternation + \b backtracking
    // effectively prefers a longer unit that satisfies the boundary).
    std::vector<const std::pair<const std::string, double>*> units;
    units.reserve(unit_table.size());
    for (const auto& kv : unit_table) units.push_back(&kv);
    std::sort(units.begin(), units.end(),
              [](const auto* a, const auto* b) {
                  return a->first.size() > b->first.size();
              });
    size_t ws_end = num_end;
    while (ws_end < s.size() && std::isspace((unsigned char)s[ws_end]))
        ++ws_end;
    for (const auto* kv : units) {
        const std::string& unit = kv->first;
        // \s* may give back whitespace; only the full skip and the
        // no-skip positions can satisfy \b + ($|boundary) in practice
        // for these tables, but try every split to stay exact.
        for (size_t pos = ws_end;; --pos) {
            if (s.compare(pos, unit.size(), unit) == 0) {
                size_t after = pos + unit.size();
                // The regex's \b sits after the unit: between the
                // unit's last char (or, for the empty unit, the char
                // before the position) and the following char.
                bool right_word = after < s.size() && is_word(s[after]);
                bool boundary =
                    unit.empty()
                        ? (pos > 0 && is_word(s[pos - 1])) != right_word
                        : is_word(unit.back()) != right_word;
                if (boundary && (!strict || after == s.size())) {
                    double v = *num * kv->second;
                    if (!std::isfinite(v) || v >= 9.223372036854776e18 ||
                        v < -9.223372036854776e18)
                        return std::nullopt;
                    return (long long)std::llround(v);
                }
            }
            if (pos == num_end) break;
        }
    }
    return std::nullopt;
}
std::optional<long long> parse_bytes(const std::string& s) {
    static const std::map<std::string, double> table = [] {
        std::map<std::string, double> t;
        const char* units = "KMGTPEZY";
        t[""] = 1;
        for (int i = 0; units[i]; ++i)
            t[std::string(1, units[i])] = std::pow(1024.0, i + 1);
        return t;
    }();
    return lookup_unit_table(table, upper_str(s), true);
}
std::optional<long long> parse_filesize(const std::string& s) {
    static const std::map<std::string, double> table = {
        {"B", 1}, {"b", 1}, {"bytes", 1},
        {"KiB", 1024}, {"KB", 1000}, {"kB", 1024}, {"Kb", 1000}, {"kb", 1000},
        {"kilobytes", 1000}, {"kibibytes", 1024},
        {"MiB", 1048576}, {"MB", 1000000}, {"mB", 1048576}, {"Mb", 1000000}, {"mb", 1000000},
        {"megabytes", 1000000}, {"mebibytes", 1048576},
        {"GiB", 1073741824}, {"GB", 1000000000}, {"gB", 1073741824}, {"Gb", 1000000000}, {"gb", 1000000000},
        {"gigabytes", 1000000000}, {"gibibytes", 1073741824},
        {"TiB", 1099511627776.0}, {"TB", 1000000000000.0}, {"tB", 1099511627776.0}, {"Tb", 1000000000000.0}, {"tb", 1000000000000.0},
        {"terabytes", 1000000000000.0}, {"tebibytes", 1099511627776.0},
        {"PiB", 1125899906842624.0}, {"PB", 1e15}, {"pB", 1125899906842624.0}, {"Pb", 1e15}, {"pb", 1e15},
        {"petabytes", 1e15}, {"pebibytes", 1125899906842624.0},
        {"EiB", 1152921504606846976.0}, {"EB", 1e18}, {"eB", 1152921504606846976.0}, {"Eb", 1e18}, {"eb", 1e18},
        {"exabytes", 1e18}, {"exbibytes", 1152921504606846976.0},
        {"ZiB", 1.1805916207174113e21}, {"ZB", 1e21}, {"zB", 1.1805916207174113e21}, {"Zb", 1e21}, {"zb", 1e21},
        {"zettabytes", 1e21}, {"zebibytes", 1.1805916207174113e21},
        {"YiB", 1.2089258196146292e24}, {"YB", 1e24}, {"yB", 1.2089258196146292e24}, {"Yb", 1e24}, {"yb", 1e24},
        {"yottabytes", 1e24}, {"yobibytes", 1.2089258196146292e24},
    };
    return lookup_unit_table(table, s);
}
std::optional<long long> parse_count(const std::string& s) {
    if (s.empty()) return std::nullopt;
    // Linear equivalents of re.sub(r'^[^\d]+\s', '', s) and
    // re.fullmatch(r'[\d,.]+', t).
    std::string t = s;
    {
        size_t i = 0;
        while (i < t.size() && !std::isdigit((unsigned char)t[i])) ++i;
        size_t last_space = std::string::npos;
        for (size_t k = 0; k < i; ++k)
            if (std::isspace((unsigned char)t[k])) last_space = k;
        if (last_space != std::string::npos) t = t.substr(last_space + 1);
    }
    t = trim_str(t);
    if (!t.empty() &&
        std::all_of(t.begin(), t.end(), [](char c) {
            return std::isdigit((unsigned char)c) || c == ',' || c == '.';
        }))
        return str_to_int(t);
    static const std::map<std::string, double> table = {
        {"k", 1000}, {"K", 1000}, {"m", 1000000}, {"M", 1000000},
        {"kk", 1000000}, {"KK", 1000000}, {"b", 1000000000}, {"B", 1000000000},
    };
    if (auto r = lookup_unit_table(table, t)) return r;
    {
        size_t i = 0;
        while (i < t.size() &&
               (std::isdigit((unsigned char)t[i]) || t[i] == ',' || t[i] == '.'))
            ++i;
        if (i > 0 && (i == t.size() || std::isspace((unsigned char)t[i])))
            return str_to_int(t.substr(0, i));
    }
    return std::nullopt;
}

std::map<std::string, long long> parse_resolution(const std::string& s, bool lenient, bool parse_fps) {
    std::map<std::string, long long> out;
    if (s.empty()) return out;
    std::smatch m;
    if (lenient) {
        static const std::regex re(R"((\d+)\s*(?:[xX,]|\xC3\x97)\s*(\d+))");
        if (std::regex_search(s, m, re)) {
            out["width"] = safe_stoll(m[1].str());
            out["height"] = safe_stoll(m[2].str());
            return out;
        }
    } else {
        // (?<![a-zA-Z0-9]) and (?![a-zA-Z0-9]) lookbehinds are unsupported;
        // emulate by checking the surrounding characters of the match.
        static const std::regex re(R"((\d+)\s*(?:[xX,]|\xC3\x97)\s*(\d+))");
        for (auto it = std::sregex_iterator(s.begin(), s.end(), re); it != std::sregex_iterator(); ++it) {
            auto mm = *it;
            size_t start = (size_t)mm.position(), end = start + mm.length();
            if (start > 0 && (std::isalnum((unsigned char)s[start - 1]))) continue;
            if (end < s.size() && (std::isalnum((unsigned char)s[end]))) continue;
            out["width"] = safe_stoll(mm[1].str());
            out["height"] = safe_stoll(mm[2].str());
            return out;
        }
    }
    // 1080p / 720p60 / 4k / 8k
    {
        static const std::regex re(R"((\d+)[pPiI](\d{2,3})?)");
        for (auto it = std::sregex_iterator(s.begin(), s.end(), re); it != std::sregex_iterator(); ++it) {
            auto mm = *it;
            size_t start = (size_t)mm.position(), end = start + mm.length();
            if (start > 0 && std::isalnum((unsigned char)s[start - 1])) continue;
            if (end < s.size() && std::isalnum((unsigned char)s[end])) continue;
            out["height"] = safe_stoll(mm[1].str());
            if (parse_fps && mm[2].matched) out["fps"] = safe_stoll(mm[2].str());
            return out;
        }
        static const std::regex kre(R"(\b([48])[kK](\d{2,3})?\b)");
        if (std::regex_search(s, m, kre)) {
            out["height"] = safe_stoll(m[1].str()) * 540;
            if (parse_fps && m[2].matched) out["fps"] = safe_stoll(m[2].str());
            return out;
        }
    }
    if (lenient) {
        static const std::regex re(R"((\d{2,5})w(?![a-zA-Z0-9]))");
        if (std::regex_search(s, m, re)) {
            // (?<!\d) emulated: preceding char must not be a digit
            size_t start = (size_t)m.position();
            if (start == 0 || !std::isdigit((unsigned char)s[start - 1])) {
                out["width"] = safe_stoll(m[1].str());
                return out;
            }
        }
    }
    return out;
}

std::optional<long long> parse_bitrate(const std::string& s) {
    static const std::regex re(R"(\b(\d+)\s*kbps)");
    std::smatch m;
    if (std::regex_search(s, m, re)) return safe_stoll(m[1].str());
    return std::nullopt;
}

std::optional<int> parse_age_limit(const Value& v) {
    if (v.is_number()) {
        double d = v.as_number();
        if (d == std::trunc(d)) {
            long long n = (long long)d;
            if (n >= 0 && n <= 21) return (int)n;
        }
        return std::nullopt;
    }
    if (!v.is_string()) return std::nullopt;
    std::string s = v.as_string();
    std::smatch m;
    static const std::regex age_re(R"(^(\d{1,2})\+?$)");
    if (std::regex_match(s, m, age_re)) return safe_stoi(m[1].str());
    static const std::map<std::string, int> US_RATINGS = {
        {"G", 0}, {"PG", 10}, {"PG-13", 13}, {"R", 17}, {"NC-17", 18}, {"TV-G", 0},
        {"TV-Y", 0}, {"TV-Y7", 7}, {"TV-PG", 10}, {"TV-14", 14}, {"TV-MA", 17},
    };
    std::string up = upper_str(s);
    auto it = US_RATINGS.find(up);
    if (it != US_RATINGS.end()) return it->second;
    static const std::map<std::string, int> TV = {
        {"TV-Y", 0}, {"TV-Y7", 7}, {"TV-G", 0}, {"TV-PG", 10}, {"TV-14", 14}, {"TV-MA", 17},
    };
    // TV[_-]?<suffix> where suffix in Y, Y7, G, PG, 14, MA
    static const std::regex tv_re(R"(^TV[_-]?(Y7|Y|G|PG|14|MA)$)");
    if (std::regex_match(up, m, tv_re)) {
        auto it2 = TV.find("TV-" + m[1].str());
        if (it2 != TV.end()) return it2->second;
    }
    return std::nullopt;
}

std::optional<std::string> format_decimal_suffix(double num, const std::string& fmt, double factor) {
    if (std::isnan(num) || num < 0) return std::nullopt;
    static const std::string suffixes = "kMGTPEZY";
    int exponent = 0;
    if (num != 0) exponent = std::min((int)(std::log(num) / std::log(factor)), (int)suffixes.size());
    if (exponent < 0) exponent = 0;
    std::string suffix = exponent == 0 ? "" : std::string(1, suffixes[(size_t)exponent - 1]);
    if (factor == 1024) {
        if (suffix == "k") suffix = "Ki";
        else if (!suffix.empty()) suffix += "i";
    }
    double converted = num / std::pow(factor, exponent);
    // fmt is a printf format with a numeric conversion then %s
    // (e.g. "%d%s", "%.2f%sB", "%5.2f%s"): pass it straight to
    // snprintf so width/precision survive (Python does fmt % (converted, suffix)).
    size_t pct = fmt.find('%');
    if (pct == std::string::npos) return std::nullopt;
    size_t e = pct + 1;
    while (e < fmt.size() && std::string("#0- +0123456789.").find(fmt[e]) != std::string::npos) ++e;
    if (e >= fmt.size()) return std::nullopt;
    char conv = fmt[e];
    char buf[128];
    if (conv == 'd' || conv == 'i' || conv == 'u' || conv == 'o' || conv == 'x' || conv == 'X') {
        std::snprintf(buf, sizeof buf, fmt.c_str(), (long long)converted, suffix.c_str());
    } else {
        std::snprintf(buf, sizeof buf, fmt.c_str(), converted, suffix.c_str());
    }
    return std::string(buf);
}
std::string format_bytes(double bytes) {
    auto r = format_decimal_suffix(bytes, "%.2f%sB", 1024);
    return r.value_or("N/A");
}

std::optional<double> parse_dfxp_time_expr(const std::string& time_expr) {
    // Hand-scanned equivalent of the two anchored regexes this
    // used to run per begin/end/dur attribute (2-3 regex matches
    // with heap-allocating match results per cue):
    //   ^(\d+(?:\.\d+)?)s?$   and   ^(\d+):(\d\d):(\d\d(?:[.:]\d+)?)$
    // Same accept/reject shape, same parse_double overflow rules,
    // same 1e12 cap on the hms form only.
    std::string_view s(time_expr);
    if (s.empty()) return std::nullopt;
    auto digits = [&](size_t b, size_t e) {
        if (b >= e) return false;
        for (size_t i = b; i < e; ++i)
            if (s[i] < '0' || s[i] > '9') return false;
        return true;
    };
    size_t colon = s.find(':');
    if (colon == std::string_view::npos) {
        size_t end = s.size();
        if (s[end - 1] == 's') --end;
        size_t dot = s.find('.');
        if (dot == std::string_view::npos) {
            if (!digits(0, end)) return std::nullopt;
        } else if (!digits(0, dot) || !digits(dot + 1, end)) {
            return std::nullopt;
        }
        return parse_double(s.substr(0, end));
    }
    // hms: \d+ ':' \d\d ':' \d\d ([.:] \d+)?
    if (!digits(0, colon)) return std::nullopt;
    size_t rest = colon + 1;
    if (s.size() < rest + 5 || s[rest + 2] != ':' ||
        !digits(rest, rest + 2) || !digits(rest + 3, rest + 5))
        return std::nullopt;
    std::string sec(s.substr(rest + 3, 2));
    if (s.size() > rest + 5) {
        if ((s[rest + 5] != '.' && s[rest + 5] != ':') ||
            !digits(rest + 6, s.size()))
            return std::nullopt;
        sec += '.';
        sec += s.substr(rest + 6);
    }
    auto h = parse_double(s.substr(0, colon));
    auto mi = parse_double(s.substr(rest, 2));
    auto se = parse_double(sec);
    if (!h || !mi || !se) return std::nullopt;
    double total = 3600 * *h + 60 * *mi + *se;
    if (!std::isfinite(total) || total > 1e12) return std::nullopt;
    return total;
}
// Python: '%02d:%02d:%02d,%03d' % timetuple_from_msec(seconds * 1000)
// where timetuple_from_msec is float divmod. The sub-millisecond
// remainder is therefore truncated by the %03d formatting, never
// rounded: 1.9999 -> 00:00:01,999 (not 00:00:02,000), and negative
// values floor-divide: -0.5 -> -1:59:59,500. llround() diverged on
// every timestamp whose fractional millisecond was >= 0.5.
static DurationTuple subtitle_timetuple(double seconds) {
    double ms_total = seconds * 1000.0;
    if (!std::isfinite(ms_total) || ms_total < -9.0e15 ||
        ms_total > 9.0e15)
        throw std::invalid_argument("Invalid subtitle timestamp");
    long long ms = (long long)std::floor(ms_total);
    auto divmod_floor = [](long long a, long long b, long long& q,
                           long long& r) {
        q = a / b;
        r = a % b;
        if (r < 0) { r += b; --q; }
    };
    long long secs, mins, hrs;
    divmod_floor(ms, 1000, secs, ms);
    divmod_floor(secs, 60, mins, secs);
    divmod_floor(mins, 60, hrs, mins);
    return DurationTuple{hrs, mins, secs, ms};
}
std::string srt_subtitles_timecode(double seconds) {
    DurationTuple t = subtitle_timetuple(seconds);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%02lld:%02lld:%02lld,%03lld", t.hours, t.minutes, t.seconds, t.milliseconds);
    return buf;
}
std::string ass_subtitles_timecode(double seconds) {
    DurationTuple t = subtitle_timetuple(seconds);
    char buf[32];
    std::snprintf(buf, sizeof buf, "%01lld:%02lld:%02lld.%02lld", t.hours, t.minutes, t.seconds, t.milliseconds / 10);
    return buf;
}

std::vector<double> frange(double start, std::optional<double> stop, double step) {
    std::vector<double> out;
    if (!stop) { stop = start; start = 0; }
    if (!std::isfinite(start) || !std::isfinite(*stop) ||
        !std::isfinite(step) || step <= 0)
        return out;
    double count = (*stop - start) / step;
    if (count > 0 && count < 1e7) out.reserve((size_t)count + 1);
    for (double v = start; v < *stop; v += step) {
        out.push_back(v);
        if (out.size() >= 10000000) break;  // runaway guard
    }
    return out;
}

std::string ohdave_rsa_encrypt(const std::vector<uint8_t>& data, const std::string& exponent_dec,
                               const std::string& modulus_dec) {
    std::vector<uint8_t> rev(data.rbegin(), data.rend());
    BIGNUM* payload = nullptr;
    BN_hex2bn(&payload, "");
    // payload = int(hexlify(reversed), 16)
    BN_free(payload);
    payload = BN_new();
    std::string hex;
    static const char* h = "0123456789abcdef";
    for (auto b : rev) { hex += h[b >> 4]; hex += h[b & 15]; }
    BN_hex2bn(&payload, hex.c_str());
    BIGNUM* e = nullptr;
    BN_dec2bn(&e, exponent_dec.c_str());
    BIGNUM* n = nullptr;
    BN_dec2bn(&n, modulus_dec.c_str());
    BN_CTX* ctx = BN_CTX_new();
    BIGNUM* enc = BN_new();
    BN_mod_exp(enc, payload, e, n, ctx);
    char* out = BN_bn2hex(enc);
    std::string result = out ? out : "";
    // Python f'{encrypted:x}' is lowercase without leading zeros.
    for (auto& c : result) c = (char)std::tolower((unsigned char)c);
    size_t nz = result.find_first_not_of('0');
    if (nz != std::string::npos) result = result.substr(nz);
    else result = "0";
    OPENSSL_free(out);
    BN_free(payload); BN_free(e); BN_free(n); BN_free(enc); BN_CTX_free(ctx);
    return result;
}

std::vector<int> pkcs1pad(const std::vector<int>& data, int length) {
    if ((int)data.size() > length - 11) throw std::invalid_argument("Input data too long for EME-PKCS1-v1_5 encoding");
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<int> dist(1, 255);
    std::vector<int> out = {0, 2};
    for (int i = 0; i < length - (int)data.size() - 3; ++i) out.push_back(dist(gen));
    out.push_back(0);
    for (int b : data) out.push_back(b);
    return out;
}

std::string jwt_encode(const Value& payload, const std::string& key, const std::string& alg, const Value& headers) {
    if (alg != "HS256") throw std::invalid_argument("Unsupported algorithm \"" + alg + "\"");
    Value header = Value::object({{"alg", Value(alg)}, {"typ", Value("JWT")}});
    if (headers.is_object() && !headers.as_object().empty()) {
        bool has_alg = headers.find("alg") != nullptr, has_typ = headers.find("typ") != nullptr;
        if (has_alg && has_typ) header = headers;
        else {
            for (auto& kv : headers.as_object()) header.set(kv.first, kv.second);
        }
    }
    auto b64 = [](const std::string& s) {
        return b64url_encode(std::vector<uint8_t>(s.begin(), s.end()));
    };
    std::string header_b64 = b64(header.dump());
    std::string payload_b64 = b64(payload.dump());
    std::string msg = header_b64 + "." + payload_b64;
    unsigned char sig[32];
    unsigned int sig_len = 0;
    HMAC(EVP_sha256(), key.data(), (int)key.size(), (const unsigned char*)msg.data(), msg.size(), sig, &sig_len);
    std::string sig_b64 = b64url_encode(std::vector<uint8_t>(sig, sig + sig_len));
    return msg + "." + sig_b64;
}
Value jwt_decode_hs256(const std::string& jwt) {
    size_t p1 = jwt.find('.'), p2 = jwt.find('.', p1 + 1);
    if (p1 == std::string::npos || p2 == std::string::npos) throw std::invalid_argument("Invalid JWT");
    std::string payload_b64 = jwt.substr(p1 + 1, p2 - p1 - 1);
    auto bytes = b64url_decode(payload_b64);
    return parse_json(std::string(bytes.begin(), bytes.end()));
}


// ---------------- minimal XML parser for dfxp2srt ----------------
namespace {
struct XmlNode {
    std::string tag;
    // Vector, not std::map: elements carry a handful of
    // attributes, and a map node allocation per attribute was
    // a large share of dfxp2srt's allocation count. Duplicate
    // names replace in place (map semantics: last value wins).
    std::vector<std::pair<std::string, std::string>> attrib;
    struct Item { bool is_text; std::string text; std::shared_ptr<XmlNode> node; };
    std::vector<Item> items;
    const std::string* get(std::string_view k) const {
        for (const auto& kv : attrib)
            if (kv.first == k) return &kv.second;
        return nullptr;
    }
};

// Decode entities, reusing the input allocation when there is
// nothing to decode (the common case for values and text).
std::string xml_decode_entities_moved(std::string&& s);

std::string xml_decode_entities(const std::string& s) {
    // Most attribute values / text runs carry no entity at all:
    // one memcpy instead of a char-at-a-time rebuild.
    if (s.find('&') == std::string::npos) return s;
    std::string out;
    out.reserve(s.size());
    // Remember the first ';' found: it stays the first ';' for
    // every later '&' before it, and a failed search means no
    // ';' exists in the rest at all. Without this, a run of '&'
    // with no ';' rescanned the whole text per '&' (quadratic).
    size_t known_semi = std::string::npos;
    bool no_semi = false;
    for (size_t i = 0; i < s.size();) {
        if (s[i] != '&') {
            size_t amp = s.find('&', i);
            if (amp == std::string::npos) {
                out.append(s, i, std::string::npos);
                break;
            }
            out.append(s, i, amp - i);
            i = amp;
            continue;
        }
        if (no_semi) {
            out.append(s, i, std::string::npos);
            break;
        }
        if (known_semi == std::string::npos || known_semi < i) {
            known_semi = s.find(';', i);
            if (known_semi == std::string::npos) {
                no_semi = true;
                out += s[i++];
                continue;
            }
        }
        size_t semi = known_semi;
        std::string_view ent(s.data() + i + 1, semi - i - 1);
        if (ent == "amp") out += '&';
        else if (ent == "lt") out += '<';
        else if (ent == "gt") out += '>';
        else if (ent == "quot") out += '"';
        else if (ent == "apos") out += '\'';
        else if (ent.size() > 1 && ent[0] == '#') {
            auto cpv = ent[1] == 'x' || ent[1] == 'X'
                           ? parse_ll(ent.substr(2), 16)
                           : parse_ll(ent.substr(1));
            long long cp = cpv.value_or(-1);
            if (cp < 0 || cp > 0x10FFFF ||
                (cp >= 0xD800 && cp <= 0xDFFF)) {
                // Invalid code point: keep the entity literal.
                out.append(s, i, semi - i + 1);
            } else if (cp < 0x80) out += (char)cp;
            else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 63)); }
            else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 63)); out += (char)(0x80 | (cp & 63)); }
            else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 63)); out += (char)(0x80 | ((cp >> 6) & 63)); out += (char)(0x80 | (cp & 63)); }
        } else {
            out.append(s, i, semi - i + 1);
        }
        i = semi + 1;
    }
    return out;
}

// XML 1.0 section 2.11: literal CRLF and CR in content are
// normalised to LF before the application sees them (ElementTree
// does this); character references (&#13;) are not literal and
// survive, so normalisation must run before entity decoding.
std::string xml_normalize_text(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') {
            out += '\n';
            if (i + 1 < s.size() && s[i + 1] == '\n') ++i;
        } else {
            out += s[i];
        }
    }
    return out;
}
// XML 1.0 section 3.3.3: literal tab/newline/CR in an attribute
// value become a single space each (CRLF counts once); &#9; etc.
// are preserved by decoding after this step.
std::string xml_normalize_attr(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\r') {
            out += ' ';
            if (i + 1 < s.size() && s[i + 1] == '\n') ++i;
        } else if (s[i] == '\n' || s[i] == '\t') {
            out += ' ';
        } else {
            out += s[i];
        }
    }
    return out;
}
std::string xml_decode_entities_moved(std::string&& s) {
    if (s.find('&') == std::string::npos) return std::move(s);
    return xml_decode_entities(s);
}
// Moved variants: the common case (no CR / tab / newline)
// reuses the input allocation instead of copying it.
std::string xml_normalize_text_moved(std::string&& s) {
    if (s.find('\r') == std::string::npos) return std::move(s);
    return xml_normalize_text(s);
}
std::string xml_normalize_attr_moved(std::string&& s) {
    if (s.find_first_of("\r\n\t") == std::string::npos)
        return std::move(s);
    return xml_normalize_attr(s);
}

struct XmlParser {
    // Borrowed view of the caller's document (or of the
    // transformed copy dfxp2srt owns); the parser used to copy
    // the whole input into itself.
    std::string_view s;
    size_t pos = 0;
    // Tree budget (see xml_mini): charged per element,
    // attribute and text item.
    std::int64_t budget_left = 64 << 20;
    void charge(std::int64_t n) {
        budget_left -= n;
        if (budget_left < 0)
            throw std::invalid_argument(
                "Invalid dfxp/TTML subtitle: tree budget");
    }
    // Namespace declarations in scope, innermost last
    // ("" = default). Scanning only actual declarations:
    // a per-level scope stack made every lookup walk all
    // ancestor levels (quadratic on deep trees with many
    // children at the bottom; see xml_mini).
    std::vector<std::pair<std::string, std::string>> ns_decls;
    std::string lookup_ns(const std::string& prefix) const {
        for (auto it = ns_decls.rbegin(); it != ns_decls.rend();
             ++it)
            if (it->first == prefix) return it->second;
        return "";
    }
    std::string expand(const std::string& qname, bool is_attr) const {
        size_t colon = qname.find(':');
        if (colon == std::string::npos) {
            if (is_attr) return qname;
            std::string d = lookup_ns("");
            return d.empty() ? qname : "{" + d + "}" + qname;
        }
        std::string prefix = qname.substr(0, colon), local = qname.substr(colon + 1);
        // The xml prefix is bound by definition; without
        // this xml:id never expanded and styles keyed by
        // it silently did not apply.
        std::string uri = prefix == "xml"
                              ? "http://www.w3.org/XML/1998/namespace"
                              : lookup_ns(prefix);
        if (uri.empty()) return qname;
        return "{" + uri + "}" + local;
    }
    void skip_misc() {
        while (true) {
            while (pos < s.size() && std::isspace((unsigned char)s[pos])) ++pos;
            if (s.compare(pos, 2, "<?") == 0) { size_t e = s.find("?>", pos + 2); pos = e == std::string::npos ? s.size() : e + 2; continue; }
            if (s.compare(pos, 4, "<!--") == 0) { size_t e = s.find("-->", pos + 4); pos = e == std::string::npos ? s.size() : e + 3; continue; }
            if (s.compare(pos, 9, "<!DOCTYPE") == 0) { size_t e = s.find('>', pos + 9); pos = e == std::string::npos ? s.size() : e + 1; continue; }
            break;
        }
    }
    std::string parse_name() {
        size_t start = pos;
        while (pos < s.size() && (std::isalnum((unsigned char)s[pos]) || s[pos] == '_' || s[pos] == '-' || s[pos] == '.' || s[pos] == ':')) ++pos;
        return std::string(s.substr(start, pos - start));
    }
    int depth = 0;
    XmlNode parse_element() {
        // Depth cap: parse_element and the XmlNode destructor
        // recurse per nesting level; unbounded nesting in malformed
        // TTML would overflow the stack. Beyond the cap, treat the
        // element as empty/self-closing (best effort).
        struct DepthGuard {
            XmlParser& p;
            explicit DepthGuard(XmlParser& parser) : p(parser) { ++p.depth; }
            ~DepthGuard() { --p.depth; }
        } depth_guard(*this);
        charge(512);
        // pos at '<'
        ++pos;
        if (depth > 512) {
            size_t e = s.find('>', pos);
            pos = e == std::string::npos ? s.size() : e + 1;
            return XmlNode{};
        }
        std::string qname = parse_name();
        if (qname.empty())
            throw std::invalid_argument("Invalid dfxp/TTML subtitle");
        std::vector<std::pair<std::string, std::string>> raw_attrib;
        bool self_close = false;
        while (true) {
            while (pos < s.size() && std::isspace((unsigned char)s[pos])) ++pos;
            if (pos >= s.size()) break;
            if (s.compare(pos, 2, "/>") == 0) { pos += 2; self_close = true; break; }
            if (s[pos] == '>') { ++pos; break; }
            std::string aname = parse_name();
            if (aname.empty()) {
                // Stray character in a tag (e.g. '<' inside what is
                // not really XML): skip it. Without this the loop
                // made no progress and dfxp2srt hung forever on
                // malformed input.
                ++pos;
                continue;
            }
            while (pos < s.size() && std::isspace((unsigned char)s[pos])) ++pos;
            std::string aval;
            if (pos < s.size() && s[pos] == '=') {
                ++pos;
                while (pos < s.size() && std::isspace((unsigned char)s[pos])) ++pos;
                if (pos < s.size() && (s[pos] == '"' || s[pos] == '\'')) {
                    char q = s[pos++];
                    size_t e = s.find(q, pos);
                    aval = e == std::string::npos ? std::string(s.substr(pos))
                                                  : std::string(s.substr(pos, e - pos));
                    pos = e == std::string::npos ? s.size() : e + 1;
                }
            }
            charge(128 + static_cast<std::int64_t>(aname.size() +
                                                   aval.size()));
            raw_attrib.emplace_back(
                std::move(aname),
                xml_decode_entities_moved(
                    xml_normalize_attr_moved(std::move(aval))));
        }
        // namespace scope for this element
        size_t ns_mark = ns_decls.size();
        for (auto& kv : raw_attrib) {
            // The decl copy duplicates the URI string; charge
            // it, or 10000 declarations are retained for the
            // price of the raw attributes alone.
            if (kv.first == "xmlns") {
                if (kv.second.size() > 4096) charge(1 << 30);
                charge(128 + static_cast<std::int64_t>(kv.second.size()));
                ns_decls.emplace_back("", kv.second);
            } else if (kv.first.rfind("xmlns:", 0) == 0) {
                if (kv.second.size() > 4096) charge(1 << 30);
                charge(128 + static_cast<std::int64_t>(kv.first.size() +
                                                       kv.second.size()));
                ns_decls.emplace_back(kv.first.substr(6),
                                      kv.second);
            }
        }
        XmlNode node;
        node.tag = expand(qname, false);
        charge(static_cast<std::int64_t>(node.tag.size()));
        for (auto& kv : raw_attrib) {
            if (kv.first == "xmlns" || kv.first.rfind("xmlns:", 0) == 0) continue;
            // The expanded "{uri}local" key copies the whole
            // namespace URI per attribute: charge it before
            // inserting, or a 10k-char URI on 20000 elements
            // amplifies far past the raw-attribute charge.
            std::string key = expand(kv.first, true);
            charge(128 + static_cast<std::int64_t>(key.size()));
            bool replaced = false;
            for (auto& existing : node.attrib) {
                if (existing.first == key) {
                    existing.second = std::move(kv.second);
                    replaced = true;
                    break;
                }
            }
            if (!replaced)
                node.attrib.emplace_back(std::move(key),
                                         std::move(kv.second));
        }
        if (!self_close) {
            while (true) {
                if (pos >= s.size()) break;
                if (s.compare(pos, 2, "</") == 0) {
                    size_t e = s.find('>', pos + 2);
                    pos = e == std::string::npos ? s.size() : e + 1;
                    break;
                }
                if (s.compare(pos, 9, "<![CDATA[") == 0) {
                    size_t e = s.find("]]>", pos + 9);
                    std::string t = e == std::string::npos ? std::string(s.substr(pos + 9))
                                                           : std::string(s.substr(pos + 9, e - pos - 9));
                    charge(128 + static_cast<std::int64_t>(t.size()));
                    pos = e == std::string::npos ? s.size() : e + 3;
                    node.items.push_back(XmlNode::Item{true, xml_normalize_text_moved(std::move(t)), nullptr});
                    continue;
                }
                if (s.compare(pos, 4, "<!--") == 0) { size_t e = s.find("-->", pos + 4); pos = e == std::string::npos ? s.size() : e + 3; continue; }
                if (s.compare(pos, 2, "<?") == 0) { size_t e = s.find("?>", pos + 2); pos = e == std::string::npos ? s.size() : e + 2; continue; }
                if (s[pos] == '<') {
                    charge(128);  // Item + shared_ptr node
                    XmlNode child = parse_element();
                    node.items.push_back(XmlNode::Item{false, "", std::make_shared<XmlNode>(std::move(child))});
                    continue;
                }
                size_t lt = s.find('<', pos);
                std::string t(s.substr(pos, lt == std::string::npos ? std::string::npos : lt - pos));
                // Per-item fixed cost: millions of tiny text
                // items otherwise cost the budget ~nothing
                // each while allocating an Item + string.
                charge(128 + static_cast<std::int64_t>(t.size()));
                pos = lt == std::string::npos ? s.size() : lt;
                node.items.push_back(XmlNode::Item{
                    true,
                    xml_decode_entities_moved(
                        xml_normalize_text_moved(std::move(t))),
                    nullptr});
            }
        }
        ns_decls.resize(ns_mark);
        return node;
    }
    XmlNode parse_document() {
        skip_misc();
        if (pos >= s.size() || s[pos] != '<')
            throw std::invalid_argument("Invalid dfxp/TTML subtitle");
        XmlNode root = parse_element();
        return root;
    }
};

void find_all(const XmlNode& node, const std::string& tag, std::vector<const XmlNode*>& out) {
    for (auto& it : node.items) {
        if (it.is_text) continue;
        if (it.node->tag == tag) out.push_back(it.node.get());
        find_all(*it.node, tag, out);
    }
}
const XmlNode* find_first_desc(const XmlNode& node, const std::string& tag) {
    std::vector<const XmlNode*> all;
    find_all(node, tag, all);
    return all.empty() ? nullptr : all[0];
}

// Style values are shared, never copied per element or
// per inheritance level: a 100k color inherited through
// 5000 styles / applied to 5000 spans copied its way to
// ~500 MiB. Values past 1 KiB are not style values.
using TtmlStyleMap =
    std::map<std::string, std::shared_ptr<const std::string>>;
inline std::shared_ptr<const std::string> ttml_style_value(
    const std::string& v) {
    if (v.size() > 1024) return nullptr;
    return std::make_shared<const std::string>(v);
}

struct TtmlParser {
    std::string out;
    std::vector<std::vector<std::string>> unclosed_stack;
    std::vector<bool> applied_pushed;
    // Shared across all <p> parses in one dfxp2srt call: Python keeps
    // _applied_styles as a class attribute, so pushes that are not popped
    // (elements whose style produced no tags) leak into the next paragraph.
    std::vector<TtmlStyleMap>* applied_shared = nullptr;
    std::vector<TtmlStyleMap>& applied() { return *applied_shared; }
    const std::map<std::string, TtmlStyleMap>* styles;
    const TtmlStyleMap* default_style;
    void start(const std::string& tag,
               const std::vector<std::pair<std::string, std::string>>& attrib) {
        // Prebuilt keys: building "{...}br" and the six
        // "{...#styling}<prop>" lookup keys per element was
        // seven heap allocations per styled element.
        if (tag == "{http://www.w3.org/ns/ttml}br" || tag == "br") {
            out += '\n';
            return;
        }
        auto get_attr = [&](std::string_view k) -> const std::string* {
            for (const auto& kv : attrib)
                if (kv.first == k) return &kv.second;
            return nullptr;
        };
        std::vector<std::string> unclosed;
        TtmlStyleMap style;
        const std::string* style_id = get_attr("style");
        if (default_style) style = *default_style;
        if (style_id && !style_id->empty()) {
            auto sit = styles->find(*style_id);
            if (sit != styles->end()) for (auto& kv : sit->second) style[kv.first] = kv.second;
        }
        static const std::pair<const char*, const char*> PROPS[] = {
            {"color", "{http://www.w3.org/ns/ttml#styling}color"},
            {"fontFamily", "{http://www.w3.org/ns/ttml#styling}fontFamily"},
            {"fontSize", "{http://www.w3.org/ns/ttml#styling}fontSize"},
            {"fontStyle", "{http://www.w3.org/ns/ttml#styling}fontStyle"},
            {"fontWeight", "{http://www.w3.org/ns/ttml#styling}fontWeight"},
            {"textDecoration", "{http://www.w3.org/ns/ttml#styling}textDecoration"}};
        for (auto [prop, key] : PROPS) {
            const std::string* pv = get_attr(key);
            if (pv && !pv->empty())
                if (auto v = ttml_style_value(*pv))
                    style[prop] = v;
        }
        if (!style.empty()) {
            std::string font;
            for (auto& kv : style) {  // std::map iterates in sorted key order
                if (!applied().empty()) {
                    auto ait = applied().back().find(kv.first);
                    if (ait != applied().back().end() && *ait->second == *kv.second) continue;
                }
                if (kv.first == "color") { font += " color=\""; font += *kv.second; font += '"'; }
                else if (kv.first == "fontSize") { font += " size=\""; font += *kv.second; font += '"'; }
                else if (kv.first == "fontFamily") { font += " face=\""; font += *kv.second; font += '"'; }
                else if (kv.first == "fontWeight" && *kv.second == "bold") { out += "<b>"; unclosed.push_back("b"); }
                else if (kv.first == "fontStyle" && *kv.second == "italic") { out += "<i>"; unclosed.push_back("i"); }
                else if (kv.first == "textDecoration" && *kv.second == "underline") { out += "<u>"; unclosed.push_back("u"); }
            }
            if (!font.empty()) { out += "<font"; out += font; out += '>'; unclosed.push_back("font"); }
            TtmlStyleMap applied_style;
            if (!applied().empty()) applied_style = applied().back();
            for (auto& kv : style) applied_style[kv.first] = kv.second;
            if (applied().size() < 4096)
                applied().push_back(std::move(applied_style));
            applied_pushed.push_back(true);
        } else {
            applied_pushed.push_back(false);
        }
        unclosed_stack.push_back(std::move(unclosed));
    }
    void end(const std::string& tag) {
        if (tag == "{http://www.w3.org/ns/ttml}br" || tag == "br") return;
        if (unclosed_stack.empty()) return;
        auto unclosed = std::move(unclosed_stack.back());
        unclosed_stack.pop_back();
        for (auto it = unclosed.rbegin(); it != unclosed.rend(); ++it) {
            out += "</";
            out += *it;
            out += '>';
        }
        // Python leaks applied pushes whose style emitted
        // no tags into later cues; keep that semantics.
        // The leak is bounded by shared values (no per-span
        // copy) and the stack cap in start().
        if (!applied_pushed.empty()) applied_pushed.pop_back();
        if (!unclosed.empty() && !applied().empty())
            applied().pop_back();
    }
    // Output cap: nested <p> elements are each emitted as
    // their own cue with the whole subtree, so depth-200
    // nesting turned 2 MiB of input into 201 MiB of SRT.
    static constexpr size_t kMaxOut = 32u << 20;
    void walk(const XmlNode& node) {
        if (out.size() > kMaxOut)
            throw std::invalid_argument(
                "Invalid dfxp/TTML subtitle: output budget");
        start(node.tag, node.attrib);
        for (auto& it : node.items) {
            if (it.is_text) {
                if (it.text.size() > kMaxOut - std::min(out.size(), kMaxOut))
                    throw std::invalid_argument(
                        "Invalid dfxp/TTML subtitle: output budget");
                out += it.text;
            } else walk(*it.node);
        }
        end(node.tag);
    }
};

std::string replace_all(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t p = 0;
    while ((p = s.find(from, p)) != std::string::npos) { s.replace(p, from.size(), to); p += to.size(); }
    return s;
}
}  // namespace

static std::string utf16_to_utf8(const std::string& data, bool big_endian) {
    std::string out;
    auto unit = [&](size_t i) -> uint32_t {
        uint8_t a = (uint8_t)data[i], b = (uint8_t)data[i + 1];
        return big_endian ? (a << 8 | b) : (b << 8 | a);
    };
    for (size_t i = 0; i + 1 < data.size(); i += 2) {
        uint32_t cp = unit(i);
        if (cp >= 0xD800 && cp <= 0xDBFF) {
            // A lone surrogate is not well-formed; ElementTree
            // rejects it instead of emitting CESU-8 bytes.
            if (i + 3 >= data.size())
                throw std::invalid_argument("Invalid dfxp/TTML subtitle");
            uint32_t lo = unit(i + 2);
            if (lo < 0xDC00 || lo > 0xDFFF)
                throw std::invalid_argument("Invalid dfxp/TTML subtitle");
            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
            i += 2;
        } else if (cp >= 0xDC00 && cp <= 0xDFFF) {
            throw std::invalid_argument("Invalid dfxp/TTML subtitle");
        }
        if (cp < 0x80) out += (char)cp;
        else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 63)); }
        else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 63)); out += (char)(0x80 | (cp & 63)); }
        else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 63)); out += (char)(0x80 | ((cp >> 6) & 63)); out += (char)(0x80 | (cp & 63)); }
    }
    if (data.size() % 2 != 0)
        throw std::invalid_argument("Invalid dfxp/TTML subtitle");
    return out;
}

static void append_utf8(std::string& out, uint32_t cp) {
    if (cp < 0x80) out += (char)cp;
    else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 63)); }
    else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 63)); out += (char)(0x80 | (cp & 63)); }
    else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 63)); out += (char)(0x80 | ((cp >> 6) & 63)); out += (char)(0x80 | (cp & 63)); }
}

// ElementTree honours single-byte encoding declarations (it
// transcodes ISO-8859-1 / windows-1252 input to Unicode, and the
// SRT is then written as UTF-8). Passing the raw bytes through
// produced invalid UTF-8 SRT instead.
static std::string single_byte_to_utf8(const std::string& data,
                                       bool cp1252) {
    static const uint32_t kCp1252[32] = {
        0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021,
        0x02C6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008D, 0x017D, 0x008F,
        0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022, 0x2013, 0x2014,
        0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178};
    std::string out;
    out.reserve(data.size());
    for (unsigned char c : data) {
        uint32_t cp = c;
        if (cp1252 && c >= 0x80 && c < 0xA0) cp = kCp1252[c - 0x80];
        append_utf8(out, cp);
    }
    return out;
}

static bool valid_utf8(std::string_view s) {
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = (unsigned char)s[i];
        if (c < 0x80) { ++i; continue; }
        uint32_t cp;
        size_t len;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; len = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; len = 3; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; len = 4; }
        else return false;
        if (i + len > s.size()) return false;
        for (size_t k = 1; k < len; ++k) {
            unsigned char cc = (unsigned char)s[i + k];
            if ((cc & 0xC0) != 0x80) return false;
            cp = (cp << 6) | (cc & 0x3F);
        }
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) ||
            (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ||
            (cp >= 0xD800 && cp <= 0xDFFF))
            return false;
        i += len;
    }
    return true;
}

// Lowercased encoding from a leading <?xml ...?> declaration,
// or "" when there is none.
static std::string declared_encoding(std::string_view data) {
    if (data.substr(0, 5) != "<?xml") return "";
    size_t end = data.find("?>");
    if (end == std::string::npos) return "";
    std::string decl = lower_str(std::string(data.substr(0, end)));
    size_t pos = decl.find("encoding");
    if (pos == std::string::npos) return "";
    pos = decl.find('=', pos);
    if (pos == std::string::npos) return "";
    ++pos;
    while (pos < decl.size() && (decl[pos] == ' ' || decl[pos] == '\t'))
        ++pos;
    if (pos >= decl.size() || (decl[pos] != '"' && decl[pos] != '\''))
        return "";
    char quote = decl[pos++];
    size_t close = decl.find(quote, pos);
    if (close == std::string::npos) return "";
    return decl.substr(pos, close - pos);
}

// Python str.strip(): Unicode whitespace, not just ASCII. Cue
// text padded with NBSP / ideographic space is stripped by
// TTMLPElementParser.close() upstream.
static bool decode_utf8_at(const std::string& s, size_t pos,
                           uint32_t& cp, size_t& len) {
    unsigned char c = (unsigned char)s[pos];
    if (c < 0x80) { cp = c; len = 1; return true; }
    if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; len = 2; }
    else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; len = 3; }
    else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; len = 4; }
    else return false;
    if (pos + len > s.size()) return false;
    for (size_t k = 1; k < len; ++k) {
        unsigned char cc = (unsigned char)s[pos + k];
        if ((cc & 0xC0) != 0x80) return false;
        cp = (cp << 6) | (cc & 0x3F);
    }
    return true;
}
static bool py_space(uint32_t cp) {
    return cp == ' ' || (cp >= 0x09 && cp <= 0x0D) ||
           (cp >= 0x1C && cp <= 0x1F) || cp == 0x85 || cp == 0xA0 ||
           cp == 0x1680 || (cp >= 0x2000 && cp <= 0x200A) ||
           cp == 0x2028 || cp == 0x2029 || cp == 0x202F ||
           cp == 0x205F || cp == 0x3000;
}
static std::string py_strip(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b) {
        uint32_t cp; size_t len;
        if (!decode_utf8_at(s, a, cp, len) || !py_space(cp)) break;
        a += len;
    }
    while (b > a) {
        size_t start = b - 1;
        while (start > a &&
               ((unsigned char)s[start] & 0xC0) == 0x80)
            --start;
        uint32_t cp; size_t len;
        if (!decode_utf8_at(s, start, cp, len) ||
            start + len != b || !py_space(cp))
            break;
        b = start;
    }
    return s.substr(a, b - a);
}

static std::string py_strip_moved(std::string&& s) {
    // Same Unicode-whitespace bounds as py_strip, applied
    // in place so the moved allocation is reused.
    size_t a = 0, b = s.size();
    while (a < b) {
        uint32_t cp; size_t len;
        if (!decode_utf8_at(s, a, cp, len) || !py_space(cp)) break;
        a += len;
    }
    while (b > a) {
        size_t start = b - 1;
        while (start > a &&
               ((unsigned char)s[start] & 0xC0) == 0x80)
            --start;
        uint32_t cp; size_t len;
        if (!decode_utf8_at(s, start, cp, len) ||
            start + len != b || !py_space(cp))
            break;
        b = start;
    }
    if (a == 0 && b == s.size()) return std::move(s);
    s.erase(b);
    s.erase(0, a);
    return std::move(s);
}

std::string dfxp2srt(const std::string& dfxp_data) {
    // Borrow the input; only materialise a transformed copy
    // when a transform actually applies. This used to copy
    // the whole document six times (initial copy, five
    // replace_all passes) plus once more into the parser,
    // even for plain UTF-8 TTML needing no transform.
    std::string owned;
    std::string_view data(dfxp_data);
    // Python relies on ElementTree's encoding sniffing: UTF-8
    // BOM, UTF-16 with or without BOM (the '<\0' / '\0<' pattern
    // of XML 1.0 appendix F), and encoding declarations.
    if (data.size() >= 3 && (uint8_t)data[0] == 0xEF &&
        (uint8_t)data[1] == 0xBB && (uint8_t)data[2] == 0xBF)
        data = data.substr(3);
    else if (data.size() >= 2 && (uint8_t)data[0] == 0xFF && (uint8_t)data[1] == 0xFE) {
        owned = utf16_to_utf8(std::string(data.substr(2)), false);
        data = owned;
    } else if (data.size() >= 2 && (uint8_t)data[0] == 0xFE && (uint8_t)data[1] == 0xFF) {
        owned = utf16_to_utf8(std::string(data.substr(2)), true);
        data = owned;
    } else if (data.size() >= 2 && data[0] == '<' && data[1] == '\0') {
        owned = utf16_to_utf8(std::string(data), false);
        data = owned;
    } else if (data.size() >= 2 && data[0] == '\0' && data[1] == '<') {
        owned = utf16_to_utf8(std::string(data), true);
        data = owned;
    }
    {
        std::string enc = declared_encoding(data);
        bool non_ascii = false;
        for (unsigned char c : data)
            if (c >= 0x80) { non_ascii = true; break; }
        if (enc == "iso-8859-1" || enc == "iso8859-1" ||
            enc == "iso_8859-1" || enc == "latin1" ||
            enc == "iso-8859" || enc == "l1") {
            owned = single_byte_to_utf8(std::string(data), false);
            data = owned;
        } else if (enc == "windows-1252" || enc == "cp1252" ||
                   enc == "cp-1252") {
            owned = single_byte_to_utf8(std::string(data), true);
            data = owned;
        } else if (enc.empty() || enc == "utf-8" || enc == "utf8" ||
                   enc == "us-ascii" || enc == "ascii" ||
                   enc == "utf-16") {
            // 'utf-16' here is the mislabelled-UTF-8 case (real
            // UTF-16 was transcoded above, declaration intact).
            // ElementTree rejects invalid UTF-8; do not pass the
            // bytes through into the SRT.
            if (!valid_utf8(data))
                throw std::invalid_argument(
                    "Invalid dfxp/TTML subtitle: not valid UTF-8");
        } else if (enc == "shift_jis" || enc == "shift-jis" ||
                   enc == "sjis" || enc == "euc-jp" ||
                   enc == "iso-2022-jp" || enc == "gb2312" ||
                   enc == "gbk" || enc == "gb18030" ||
                   enc == "big5" || enc == "euc-kr" ||
                   enc == "utf-32" || enc == "utf-32le" ||
                   enc == "utf-32be") {
            // ElementTree: "multi-byte encodings are not supported".
            throw std::invalid_argument(
                "Invalid dfxp/TTML subtitle: unsupported encoding");
        } else if (non_ascii) {
            // Other single-byte declarations (windows-1250,
            // KOI8-R, ...) are honoured by ElementTree; without a
            // transcoder here, fail loudly instead of emitting
            // mojibake. Pure-ASCII input is encoding-invariant.
            throw std::invalid_argument(
                "Invalid dfxp/TTML subtitle: unsupported encoding");
        }
    }
    auto replace_if_present = [&](const char* from, const char* to) {
        if (data.find(from) == std::string_view::npos) return;
        owned = replace_all(std::string(data), from, to);
        data = owned;
    };
    replace_if_present("encoding='UTF-16'", "encoding='UTF-8'");
    static const std::pair<const char*, const char*> LEGACY[] = {
        {"http://www.w3.org/2004/11/ttaf1", "http://www.w3.org/ns/ttml"},
        {"http://www.w3.org/2006/04/ttaf1", "http://www.w3.org/ns/ttml"},
        {"http://www.w3.org/2006/10/ttaf1", "http://www.w3.org/ns/ttml"},
        {"http://www.w3.org/ns/ttml#style", "http://www.w3.org/ns/ttml#styling"},
    };
    for (auto& kv : LEGACY) replace_if_present(kv.first, kv.second);

    XmlParser parser;
    parser.s = data;
    XmlNode dfxp = parser.parse_document();

    auto x = [](const std::string& q) {
        // xpath_with_ns for ttml:/tts:/xml: prefixes
        if (q.rfind("ttml:", 0) == 0) return "{http://www.w3.org/ns/ttml}" + q.substr(5);
        if (q.rfind("tts:", 0) == 0) return "{http://www.w3.org/ns/ttml#styling}" + q.substr(4);
        if (q.rfind("xml:", 0) == 0) return "{http://www.w3.org/XML/1998/namespace}" + q.substr(4);
        return q;
    };

    std::vector<const XmlNode*> paras;
    find_all(dfxp, x("ttml:p"), paras);
    if (paras.empty()) find_all(dfxp, "p", paras);
    if (paras.empty()) throw std::invalid_argument("Invalid dfxp/TTML subtitle");

    std::map<std::string, TtmlStyleMap> styles;
    static const char* PROPS[] = {"color", "fontFamily", "fontSize", "fontStyle", "fontWeight", "textDecoration"};
    {
        // Resolve style parents by DFS with memoisation.
        // The old fixpoint re-scanned every style element
        // per pass and a reverse-ordered parent chain needed
        // one pass per link: 10000 styles in 328 KiB took
        // ~49 s (quadratic). A parent cycle or a missing
        // parent resolves to no inherited style, as the
        // bounded fixpoint left it.
        std::vector<const XmlNode*> style_eles;
        find_all(dfxp, x("ttml:style"), style_eles);
        std::map<std::string, const XmlNode*> by_id;
        for (auto* style : style_eles) {
            const std::string* sid = style->get("id");
            if (!sid) sid = style->get(x("xml:id"));
            if (sid && !sid->empty()) by_id[*sid] = style;
        }
        // Iterative, not recursive: the parent chain length is
        // attacker-controlled (tens of thousands of styles fit
        // the tree budget), so a recursive resolve overflowed
        // the C++ stack on a long chain. Walk to the root of
        // the chain collecting ids, then unwind merging each
        // style over its parent's. A cycle or a missing parent
        // ends the walk with no inherited style, matching the
        // old recursive guard.
        for (auto& kv : by_id) {
            if (styles.count(kv.first)) continue;
            std::vector<std::string> chain;
            std::set<std::string> in_chain;
            std::string cur = kv.first;
            while (true) {
                if (styles.count(cur)) break;
                auto ele_it = by_id.find(cur);
                if (ele_it == by_id.end()) break;
                if (!in_chain.insert(cur).second) break;
                chain.push_back(cur);
                const std::string* parent =
                    ele_it->second->get("style");
                if (!parent || parent->empty() || *parent == cur)
                    break;
                cur = *parent;
            }
            for (auto it = chain.rbegin(); it != chain.rend();
                 ++it) {
                const XmlNode* style = by_id[*it];
                TtmlStyleMap merged;
                const std::string* parent = style->get("style");
                if (parent && !parent->empty() && *parent != *it) {
                    auto inherited = styles.find(*parent);
                    if (inherited != styles.end())
                        merged = inherited->second;
                }
                for (auto prop : PROPS) {
                    const std::string* pv =
                        style->get(x(std::string("tts:") + prop));
                    if (pv && !pv->empty())
                        if (auto v = ttml_style_value(*pv))
                            merged[prop] = v;
                }
                styles.emplace(*it, std::move(merged));
            }
        }
    }

    TtmlStyleMap default_style;
    for (const char* p : {"body", "div"}) {
        const XmlNode* ele = find_first_desc(dfxp, x(std::string("ttml:") + p));
        if (!ele) ele = find_first_desc(dfxp, p);
        if (!ele) continue;
        const std::string* sid = ele->get("style");
        if (!sid) continue;
        auto it = styles.find(*sid);
        if (it == styles.end()) continue;
        for (auto& kv : it->second) default_style[kv.first] = kv.second;
    }

    std::string out;
    // SRT output is the same order of size as the input;
    // reserving avoids repeated regrowth copies. Capped at
    // the output budget so a huge input cannot force a huge
    // reservation before any cue is emitted.
    out.reserve(std::min(data.size(), static_cast<size_t>(32u << 20)));
    std::vector<TtmlStyleMap> applied_shared;
    // Upstream zips paras with itertools.count(1): a skipped cue
    // (missing/invalid begin, no end/dur) still consumes its
    // number, so emitted SRT numbering can have gaps.
    int index = 0;
    for (auto* para : paras) {
        ++index;
        const std::string* begin_s = para->get("begin");
        auto begin = parse_dfxp_time_expr(begin_s ? *begin_s : "");
        if (!begin) continue;
        const std::string* end_s = para->get("end");
        auto end_t = parse_dfxp_time_expr(end_s ? *end_s : "");
        const std::string* dur_s = para->get("dur");
        auto dur = parse_dfxp_time_expr(dur_s ? *dur_s : "");
        if (!end_t || *end_t == 0) {
            if (!dur || *dur == 0) continue;
            end_t = *begin + *dur;
        }
        TtmlParser tp;
        tp.styles = &styles;
        tp.default_style = &default_style;
        tp.applied_shared = &applied_shared;
        tp.walk(*para);
        // Python close(): Unicode strip (py_strip), on the
        // moved text; no strip needed is the common case.
        std::string text = std::move(tp.out);
        text = py_strip_moved(std::move(text));
        if (text.size() > (32u << 20) ||
            out.size() > (32u << 20) - text.size())
            throw std::invalid_argument(
                "Invalid dfxp/TTML subtitle: output budget");
        out += std::to_string(index);
        out += '\n';
        out += srt_subtitles_timecode(*begin);
        out += " --> ";
        out += srt_subtitles_timecode(*end_t);
        out += '\n';
        out += text;
        out += "\n\n";
        // No second increment here: index already advanced
        // at the top of the loop (zip with count(1)), so
        // emitted cues are 1, 2, 3, ... with a gap only
        // where a cue was skipped above.
    }
    return out;
}
}  // namespace ytdlp
