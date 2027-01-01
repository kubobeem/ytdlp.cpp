#include <vector>
#include "utils_str.hpp"
#include "safe_parse.hpp"
#include "infodict.hpp"
#include "linear_regex.hpp"
#include <algorithm>
#include <chrono>
#include <cctype>
#include <limits>
#include <regex>
#include <sstream>
#include <unordered_map>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <stdexcept>
#include <utility>
#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
#include <iconv.h>
#endif
#include "process_runner.hpp"

namespace ytdlp {
namespace {

std::string json_quote(const std::string& s) { return json_escape(s); }

bool is_json_value(const std::string& s) {
    try { (void)parse_json(s); return true; } catch (...) { return false; }
}

// Escape the *contents* of a JS string into JSON string contents.
std::string process_escapes(const std::string& v) {
    static const std::string passthrough = "\"\\bfnrtu";
    std::string out;
    for (size_t i = 0; i < v.size(); ++i) {
        char c = v[i];
        if (c == '"') { out += "\\\""; continue; }
        if (c == '\\' && i + 1 < v.size()) {
            char e = v[++i];
            if (e == '\n') continue;
            if (passthrough.find(e) != std::string::npos) { out += '\\'; out += e; }
            else if (e == 'x') out += "\\u00";
            else out += e;
            continue;
        }
        out += c;
    }
    return out;
}

std::string template_substitute_inner(const std::string& inner,
                                      const std::map<std::string, std::string>& vars, bool strict) {
    std::string evaluated = js_to_json(inner, vars, strict);
    if (!evaluated.empty() && evaluated[0] == '"') {
        try {
            Value v = parse_json(evaluated);
            if (v.is_string()) return v.as_string();
        } catch (...) {}
    }
    return evaluated;
}

// Find the end (index just past the closing quote) of a string starting at
// pos (code[pos] is the quote). Returns npos if unterminated.
size_t string_end(const std::string& s, size_t pos) {
    char q = s[pos];
    for (size_t i = pos + 1; i < s.size(); ++i) {
        if (s[i] == '\\') { ++i; continue; }
        if (s[i] == q) return i + 1;
        if (q != '`' && s[i] == '\n') return std::string::npos;
    }
    return std::string::npos;
}

// regex_replace_fn on the linear-time engine: the js_to_json
// rewriting patterns have unbounded quantifiers over untrusted
// page text, which recursed per character (and could backtrack
// quadratically) in std::regex. Patterns are fixed literals in
// this file and all compile on the linear engine; if one ever
// stops compiling there, fall back to no replacement rather than
// to std::regex over unbounded input.
std::string linear_replace_fn(
    const std::string& s, const char* pattern,
    const std::function<std::string(const RegexMatch&)>& fn) {
    // Patterns are fixed literals at the call sites in this file;
    // cache the compiled program by literal address so js_to_json
    // does not recompile up to six patterns on every call (and on
    // every recursion). thread_local: no lock, no shared state.
    // Budget/deadline/empty-match semantics below are unchanged.
    static thread_local std::unordered_map<const char*,
                                           std::optional<LinearRegex>>
        cache;
    auto it = cache.find(pattern);
    if (it == cache.end())
        it = cache.emplace(pattern, LinearRegex::compile(pattern, false))
                 .first;
    const auto& re = it->second;
    if (!re) return s;
    std::string out;
    out.reserve(s.size());
    size_t last = 0;
    RegexMatch m;
    // One allowance for the whole replacement loop: each
    // search rescanning to the end would otherwise multiply
    // the linear scan by the match count. Exhausting it
    // stops replacing and keeps the rest as-is.
    size_t budget = LinearRegex::step_budget(s.size());
    auto deadline = std::chrono::steady_clock::now() +
                    std::chrono::seconds(20);
    while (re->search(s, last, m, &budget, &deadline)) {
        size_t pos = static_cast<size_t>(m.position());
        out += s.substr(last, pos - last);
        out += fn(m);
        last = pos + static_cast<size_t>(m.length());
        if (m.length() == 0) {  // empty match: advance one char
            if (last < s.size()) out += s[last++];
            else break;
        }
    }
    out += s.substr(last);
    return out;
}

}  // namespace

std::string truncate_string(const std::string& s, size_t left, size_t right) {
    // Python truncate_string counts code points, not bytes. Decode
    // UTF-8 code point boundaries; invalid bytes count as one each
    // and are never merged into a neighbouring sequence.
    std::vector<size_t> bounds;  // byte offset of each code point
    for (size_t i = 0; i < s.size();) {
        bounds.push_back(i);
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = c < 0x80 ? 1 : c < 0xC2 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : c < 0xF5 ? 4 : 1;
        if (len > 1) {
            if (i + len > s.size()) len = 1;
            else
                for (size_t k = 1; k < len; ++k)
                    if ((static_cast<unsigned char>(s[i + k]) & 0xC0) != 0x80) { len = 1; break; }
        }
        i += len;
    }
    size_t n = bounds.size();
    // Overflow-safe form of n <= left + right.
    if (n <= left || n - left <= right) return s;
    auto byte_at = [&](size_t cp) { return cp < n ? bounds[cp] : s.size(); };
    if (left < 3) {
        std::string out = s.substr(0, byte_at(left));
        if (right) out += s.substr(byte_at(n - right));
        return out;
    }
    std::string out = s.substr(0, byte_at(left - 3)) + "...";
    if (right) out += s.substr(byte_at(n - right));
    return out;
}
std::string remove_quotes(const std::string& s) {
    if (s.size() < 2) return s;
    if ((s[0] == '"' && s.back() == '"') || (s[0] == '\'' && s.back() == '\'')) return s.substr(1, s.size() - 2);
    return s;
}
std::string remove_start(const std::string& s, const std::string& start) {
    return s.rfind(start, 0) == 0 ? s.substr(start.size()) : s;
}
std::string remove_end(const std::string& s, const std::string& end) {
    return !end.empty() && s.size() >= end.size() && s.compare(s.size() - end.size(), end.size(), end) == 0
               ? s.substr(0, s.size() - end.size()) : s;
}

std::string uppercase_escape(const std::string& s) {
    // Hand scan instead of building a std::regex per call. The old
    // pattern R"(\U[0-9a-fA-F]{8})" matches a literal 'U' followed
    // by 8 hex digits (the backslash is not part of the match and
    // stays in the output); preserve that exactly, including the
    // UTF-8 encoding formula for code points past U+10FFFF.
    if (s.find('U') == std::string::npos) return s;
    auto hexv = [](char c) -> int {
        if (c >= '0' && c <= '9') return c - '0';
        if (c >= 'a' && c <= 'f') return c - 'a' + 10;
        if (c >= 'A' && c <= 'F') return c - 'A' + 10;
        return -1;
    };
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size();) {
        if (s[i] == 'U' && i + 8 < s.size()) {
            unsigned long cp = 0;
            bool hex = true;
            for (size_t j = 1; j <= 8; ++j) {
                int v = hexv(s[i + j]);
                if (v < 0) { hex = false; break; }
                cp = (cp << 4) | static_cast<unsigned long>(v);
            }
            if (hex) {
                if (cp < 0x80) out += (char)cp;
                else if (cp < 0x800) { out += (char)(0xC0 | (cp >> 6)); out += (char)(0x80 | (cp & 0x3F)); }
                else if (cp < 0x10000) { out += (char)(0xE0 | (cp >> 12)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
                else { out += (char)(0xF0 | (cp >> 18)); out += (char)(0x80 | ((cp >> 12) & 0x3F)); out += (char)(0x80 | ((cp >> 6) & 0x3F)); out += (char)(0x80 | (cp & 0x3F)); }
                i += 9;
                continue;
            }
        }
        out += s[i++];
    }
    return out;
}
std::string lowercase_escape(const std::string& s) {
    // Hand-rolled scan: std::regex (ECMAScript) rejects the \u escape
    // that the old regex_replace_fn implementation used.
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] == '\\' && i + 5 < s.size() && s[i + 1] == 'u') {
            bool hex = true;
            unsigned cp = 0;
            for (size_t j = 0; j < 4; ++j) {
                char c = s[i + 2 + j];
                cp <<= 4;
                if (c >= '0' && c <= '9') cp |= static_cast<unsigned>(c - '0');
                else if (c >= 'a' && c <= 'f') cp |= static_cast<unsigned>(c - 'a' + 10);
                else if (c >= 'A' && c <= 'F') cp |= static_cast<unsigned>(c - 'A' + 10);
                else hex = false;
            }
            if (hex && cp != 0) {
                if (cp < 0x80) {
                    out += static_cast<char>(cp);
                } else if (cp < 0x800) {
                    out += static_cast<char>(0xC0 | (cp >> 6));
                    out += static_cast<char>(0x80 | (cp & 0x3F));
                } else {
                    out += static_cast<char>(0xE0 | (cp >> 12));
                    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                    out += static_cast<char>(0x80 | (cp & 0x3F));
                }
                i += 6;
                continue;
            }
        }
        out += s[i++];
    }
    return out;
}

std::string limit_length(const std::string& s, size_t length) {
    // Python: s[:length - 3] + '...' when over the limit.
    if (s.size() > length && length >= 3) return s.substr(0, length - 3) + "...";
    return s;
}

std::vector<int> version_tuple(const std::string& v, bool lenient) {
    std::vector<int> out;
    std::string norm = v;
    std::replace(norm.begin(), norm.end(), '-', '.');
    std::stringstream ss(norm);
    std::string part;
    while (std::getline(ss, part, '.')) {
        try {
            size_t used = 0;
            int n = safe_stoi(part, &used);
            if (used != part.size() && !lenient) { /* Python int() fails */ }
            out.push_back(n);
        } catch (...) {
            if (lenient) out.push_back(0);
            else throw std::invalid_argument("Invalid version: " + v);
        }
    }
    return out;
}
bool is_outdated_version(const std::string& version, const std::string& limit, bool assume_new) {
    try {
        auto v = version_tuple(version), l = version_tuple(limit);
        size_t n = std::max(v.size(), l.size());
        v.resize(n, 0); l.resize(n, 0);
        return v < l;
    } catch (...) { return !assume_new; }
}

namespace {

bool is_ascii_alnum(unsigned char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
}

// POSIX sh quoting for one argument (shlex.quote equivalent, except that
// an embedded single quote uses the '\'' idiom instead of shlex's '"'"';
// both are equivalent to the shell). Inside single quotes every other
// byte -- space, $, ;, &, |, <, >, `, ", \, newline -- is literal, so a
// quoted argument can never break out into a second command.
std::string quote_posix_one(const std::string& a) {
    if (a.empty()) return "''";
    // shlex's safe set: word chars plus @%+=:,./- (no shell meaning).
    bool safe = true;
    for (char ch : a) {
        unsigned char c = (unsigned char)ch;
        if (!is_ascii_alnum(c) && std::string_view("@%_+=:,./-").find(ch) == std::string::npos) {
            safe = false;
            break;
        }
    }
    if (safe) return a;
    std::string out = "'";
    for (char c : a) {
        // '\'' == close quote, backslash-escaped quote, reopen quote.
        // (Writing this as "'\''" in C++ would collapse to "'''" -- the
        // backslash is consumed by the char escape -- and let the rest
        // of the argument escape the quoting: command injection.)
        if (c == '\'') out += "'\\''";
        else out += c;
    }
    out += '\'';
    return out;
}

// cmd.exe quoting for one argument, safe to copy-paste into an
// interactive cmd.exe or a batch file. cmd.exe has no single-quote
// quoting and parses metacharacters before the program sees argv, so:
//  - Args made only of [A-Za-z0-9_.\/:\-+=] need no quoting.
//  - Everything else is wrapped in double quotes, inside which cmd.exe
//    treats space, &, |, <, >, ^, ;, ,, (, ) literally. Trailing
//    backslashes of a quoted run are doubled so CommandLineToArgvW
//    does not read them as escaping the closing quote.
//  - '%' is doubled: %% is an escaped percent in batch files and an
//    inert pair interactively, so %VAR% never expands.
//  - '"' and '!' cannot appear inside the quotes safely ('"' would
//    toggle cmd.exe's quote state and expose following metacharacters;
//    '!' may start delayed expansion, which ignores quotes). They are
//    emitted between quoted runs as ^" / ^!, which cmd.exe reads as a
//    literal character. (The '"' is then lost for CommandLineToArgvW;
//    cmd.exe offers no way to preserve it copy-paste-safely, so this
//    errs on the safe side for a debug/display string.)
//  - Control characters (incl. CR/LF, which would end the command) have
//    no cmd.exe representation and are replaced with '?'; tab is kept
//    inside quotes.
std::string quote_cmd_one(const std::string& a) {
    if (a.empty()) return "\"\"";
    bool safe = true;
    for (char ch : a) {
        unsigned char c = (unsigned char)ch;
        if (!is_ascii_alnum(c) && std::string_view("_./\\:+-=").find(ch) == std::string::npos) {
            safe = false;
            break;
        }
    }
    if (safe) return a;
    std::string out;
    std::string run;  // pending run to emit as one double-quoted segment
    auto flush_run = [&]() {
        if (run.empty()) return;
        size_t trailing_bs = 0;
        while (trailing_bs < run.size() && run[run.size() - 1 - trailing_bs] == '\\') ++trailing_bs;
        out += '"';
        out += run;
        out.append(trailing_bs, '\\');  // double them before the closing quote
        out += '"';
        run.clear();
    };
    for (char ch : a) {
        unsigned char c = (unsigned char)ch;
        if (ch == '"' || ch == '!') {
            flush_run();
            out += '^';
            out += ch;
        } else if (ch == '%') {
            run += "%%";
        } else if ((c < 0x20 && ch != '\t') || c == 0x7F) {
            run += '?';
        } else {
            run += ch;
        }
    }
    flush_run();
    return out;
}

std::string join_quoted(const std::vector<std::string>& args, bool cmd) {
    std::string out;
    for (size_t i = 0; i < args.size(); ++i) {
        if (i) out += ' ';
        out += cmd ? quote_cmd_one(args[i]) : quote_posix_one(args[i]);
    }
    return out;
}

}  // namespace

std::string args_to_str_posix(const std::vector<std::string>& args) {
    return join_quoted(args, false);
}
std::string args_to_str_cmd(const std::vector<std::string>& args) {
    return join_quoted(args, true);
}
std::string args_to_str(const std::vector<std::string>& args) {
    // Python: shell_quote(args) -- shlex.join on POSIX,
    // subprocess.list2cmdline-style quoting on Windows (hardened above
    // for cmd.exe metacharacters, which list2cmdline does not handle).
#if defined(_WIN32)
    return args_to_str_cmd(args);
#else
    return args_to_str_posix(args);
#endif
}
std::string error_to_str(const std::exception& err) { return err.what(); }
std::string encode_compat_str(const std::string& s) { return s; }

int qualities_quality(const std::vector<std::string>& quality_ids, const std::string& qid) {
    for (size_t i = 0; i < quality_ids.size(); ++i)
        if (quality_ids[i] == qid) return (int)i;
    return -1;
}

std::map<std::string, std::string> parse_m3u8_attributes(const std::string& attrib) {
    // Hand scan with the exact leftmost-match semantics of the
    // regex this used to compile and run per attribute line,
    //   ([^=,\s]+)=("(?:[^"\\]|\\.)*"|[^,]*)
    // searched repeatedly from the end of the previous match.
    // (std::regex before that recursed once per character of a
    // long value and segfaulted; the linear engine still paid a
    // Pike-VM search plus a chrono deadline per STREAM-INF /
    // MEDIA / KEY line, which dominates master playlists and
    // key-rotating media playlists.)  The scan is linear: a key
    // run not followed by '=' cannot match from any start inside
    // the run either, so it is skipped whole.
    std::map<std::string, std::string> out;
    const size_t n = attrib.size();
    size_t pos = 0;
    while (pos < n) {
        unsigned char c = (unsigned char)attrib[pos];
        if (c == '=' || c == ',' || std::isspace(c)) {
            ++pos;
            continue;
        }
        size_t key_end = pos;
        while (key_end < n) {
            unsigned char k = (unsigned char)attrib[key_end];
            if (k == '=' || k == ',' || std::isspace(k)) break;
            ++key_end;
        }
        if (key_end >= n || attrib[key_end] != '=') {
            pos = key_end;  // no start inside this run can match
            continue;
        }
        size_t v = key_end + 1;
        size_t value_end = v;
        bool quoted = false;
        if (v < n && attrib[v] == '"') {
            size_t i = v + 1;
            while (i < n) {
                if (attrib[i] == '\\') {
                    // \\. needs a following non-newline char;
                    // otherwise the quoted alternative fails and
                    // the [^,]* fallback below takes the value.
                    if (i + 1 >= n || attrib[i + 1] == '\n') break;
                    i += 2;
                } else if (attrib[i] == '"') {
                    quoted = true;
                    value_end = i + 1;
                    break;
                } else {
                    ++i;
                }
            }
        }
        if (!quoted) {
            // [^,]* alternative (also the fallback when a quoted
            // value never closes).
            value_end = v;
            while (value_end < n && attrib[value_end] != ',') ++value_end;
        }
        std::string value = quoted
                                ? attrib.substr(v + 1, value_end - v - 2)
                                : attrib.substr(v, value_end - v);
        out[attrib.substr(pos, key_end - pos)] = std::move(value);
        pos = value_end;
    }
    return out;
}

std::string encode_base_n(long long num, int n, const std::string& table) {
    std::string t = table.empty() ? "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ" : table;
    if (n > 0) {
        if (n > (int)t.size()) throw std::invalid_argument("base exceeds table length");
        t = t.substr(0, (size_t)n);
    } else n = (int)t.size();
    if (num == 0) return std::string(1, t[0]);
    std::string out;
    bool neg = num < 0;
    unsigned long long v = neg ? (unsigned long long)(-num) : (unsigned long long)num;
    while (v) { out = t[v % (unsigned)n] + out; v /= (unsigned)n; }
    return neg ? "-" + out : out;
}
long long decode_base_n(const std::string& s, int n, const std::string& table) {
    std::string t = table.empty() ? "0123456789abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ" : table;
    if (n > 0) {
        if (n > (int)t.size()) throw std::invalid_argument("base exceeds table length");
        t = t.substr(0, (size_t)n);
    } else n = (int)t.size();
    long long out = 0;
    for (char c : s) {
        size_t pos = t.find(c);
        if (pos == std::string::npos) throw std::invalid_argument("Invalid base-n digit");
        // Python ints are unbounded; here a huge input must not wrap
        // (signed overflow is UB). n >= 1 and pos < n, both non-negative.
        if (out > (std::numeric_limits<long long>::max() - (long long)pos) / n)
            throw std::overflow_error("decode_base_n: value out of range");
        out = out * n + (long long)pos;
    }
    return out;
}
std::string caesar(const std::string& s, const std::string& alphabet, int shift) {
    std::string out = s;
    int n = (int)alphabet.size();
    for (auto& c : out) {
        size_t p = alphabet.find(c);
        if (p != std::string::npos) c = alphabet[(p + shift % n + n) % n];
    }
    return out;
}
std::string rot47(const std::string& s) {
    std::string out = s;
    for (auto& c : out) {
        if (c >= '!' && c <= '~') c = (char)('!' + (c - '!' + 47) % 94);
    }
    return out;
}
long long urshift(long long val, int n) {
    return (long long)((unsigned long long)(uint32_t)val >> n);
}

std::optional<std::string> decode_packed_codes(const std::string& code) {
    // Linear engine: the greedy (.+) over the packed payload
    // recursed per character in std::regex.
    static const auto re = LinearRegex::compile(
        R"(\}\('(.+)',(\d+),(\d+),'([^']+)'\.split\('\|'\)\))", false);
    RegexMatch m;
    if (!re || !re->search(code, 0, m)) return std::nullopt;
    std::string p = m[1].str();
    int a = safe_stoi(m[2].str()), c = safe_stoi(m[3].str());
    // Radix outside [2, 62] cannot encode (encode_base_n would
    // throw or, for 1, never terminate); a count past the word
    // list only spins the replacement loop below.
    if (a < 2 || a > 62 || c < 0) return std::nullopt;
    std::string k = m[4].str();
    std::vector<std::string> parts;
    size_t pos = 0;
    while (true) { size_t bar = k.find('|', pos); if (bar == std::string::npos) { parts.push_back(k.substr(pos)); break; } parts.push_back(k.substr(pos, bar - pos)); pos = bar + 1; }
    auto e = [&](int cc) -> std::string {
        if (cc < a) return "";
        return encode_base_n(cc, a);
    };
    if (c > (int)parts.size()) c = (int)parts.size();
    while (c--) {
        if (!parts[c].empty()) {
            std::string from = e(c);
            if (from.empty()) continue;
            // Skip the whole-payload copy when `from` never occurs
            // at a word boundary (common: most words are absent).
            bool any = false;
            for (size_t i = 0; i + from.size() <= p.size(); ++i) {
                if (p.compare(i, from.size(), from) == 0 &&
                    (i == 0 || !(std::isalnum((unsigned char)p[i-1]) || p[i-1] == '_')) &&
                    (i + from.size() >= p.size() || !(std::isalnum((unsigned char)p[i+from.size()]) || p[i+from.size()] == '_'))) {
                    any = true;
                    break;
                }
            }
            if (!any) continue;
            // word-boundary replace of `from` with parts[c]
            std::string out;
            out.reserve(p.size());
            size_t i = 0;
            while (i < p.size()) {
                if (p.compare(i, from.size(), from) == 0 &&
                    (i == 0 || !(std::isalnum((unsigned char)p[i-1]) || p[i-1] == '_')) &&
                    (i + from.size() >= p.size() || !(std::isalnum((unsigned char)p[i+from.size()]) || p[i+from.size()] == '_'))) {
                    out += parts[c]; i += from.size();
                } else { out += p[i++]; }
            }
            p = out;
        }
    }
    return p;
}

std::string strip_jsonp(const std::string& code) {
    // Find first '(' after func name and last ')'.
    size_t lp = code.find('(');
    if (lp == std::string::npos) return code;
    size_t rp = code.rfind(')');
    if (rp == std::string::npos || rp < lp) return code;
    // Head must match \s*(?:window\.)?[a-zA-Z0-9_.$]*\s* in
    // full. Hand scan: the identifier run is unbounded and
    // server-controlled, so the std::regex version recursed once
    // per character of a long head and segfaulted.
    auto is_space = [](char c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\v' ||
               c == '\f' || c == '\r';
    };
    size_t i = 0;
    while (i < lp && is_space(code[i])) ++i;
    if (code.compare(i, 7, "window.") == 0) i += 7;
    while (i < lp) {
        char c = code[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '$';
        if (!ok) break;
        ++i;
    }
    while (i < lp && is_space(code[i])) ++i;
    if (i != lp) return code;
    return code.substr(lp + 1, rp - lp - 1);
}

namespace {
std::string js_to_json_inner(const std::string& code_in,
                             const std::map<std::string, std::string>& vars, bool strict);
}  // namespace

std::string js_to_json(const std::string& code_in,
                       const std::map<std::string, std::string>& vars, bool strict) {
    // The new Map([...]) rewriting recurses per nesting level over
    // untrusted page text: cap the depth.
    static thread_local int depth = 0;
    if (depth > 100) return "{}";
    if (depth == 0) {
        // Deeply nested input (e.g. new Map([[k, new Map(...)]]]
        // thousands of levels) makes the lazy rewriting regexes
        // quadratic long before the recursion cap above helps.
        // JSON itself is depth-capped at 512, so reject deeper
        // bracket nesting up front with a linear scan.
        int bracket_depth = 0;
        char quote = 0;
        for (size_t i = 0; i < code_in.size(); ++i) {
            char c = code_in[i];
            if (quote) {
                if (c == '\\') ++i;
                else if (c == quote) quote = 0;
                continue;
            }
            if (c == '"' || c == '\'' || c == '`') { quote = c; continue; }
            if (c == '[' || c == '{' || c == '(') {
                if (++bracket_depth > 512) return "{}";
            } else if (c == ']' || c == '}' || c == ')') {
                if (bracket_depth > 0) --bracket_depth;
            }
        }
    }
    ++depth;
    struct DepthGuard {
        int& d;
        ~DepthGuard() { --d; }
    } guard{depth};
    // The rewriting regexes run on the linear engine now, so no
    // sized stack is needed however large the input is.
    return js_to_json_inner(code_in, vars, strict);
}

namespace {
std::string js_to_json_inner(const std::string& code_in, const std::map<std::string, std::string>& vars, bool strict) {
    // Hex/octal literals come from untrusted page text: std::stoll throws
    // std::out_of_range on huge literals (and invalid_argument on an
    // empty hex body like "0x"). Clamp to LLONG_MAX / 0 instead of
    // leaking the exception to callers that expect a JSON string.
    auto parse_clamped = [](const std::string& digits, int base) -> long long {
        if (digits.empty()) return 0;
        try {
            return safe_stoll(digits, nullptr, base);
        } catch (const std::out_of_range&) {
            return std::numeric_limits<long long>::max();
        } catch (const std::invalid_argument&) {
            return 0;
        }
    };
    std::string code = code_in;
    // Array(...) -> [...]
    code = linear_replace_fn(code, R"((?:new\s+)?Array\((.*?)\))", [](const RegexMatch& m) {
        return "[" + m[1].str() + "]";
    });
    // new Map([...]) -> JSON object
    code = linear_replace_fn(code, R"(new Map\((\[.*?\])?\))", [&](const RegexMatch& m) {
        if (!m[1].matched) return std::string("{}");
        try {
            Value v = parse_json(js_to_json(m[1].str(), vars));
            if (v.is_array()) {
                Value::Object obj;
                for (auto& item : v.as_array()) {
                    if (item.is_array() && item.as_array().size() >= 2)
                        obj.emplace_back(item.as_array()[0].is_string() ? item.as_array()[0].as_string()
                                        : item.as_array()[0].dump(), item.as_array()[1]);
                }
                return Value(obj).dump();
            }
        } catch (...) {}
        return std::string("{}");
    });
    if (!strict) {
        code = linear_replace_fn(code, R"(new Date\(('(?:\\.|[^\\'])*'|"(?:\\.|[^\\"])*")\))", [](const RegexMatch& m) {
            return m[1].str();
        });
        code = linear_replace_fn(code, R"(new \w+\((.*?)\))", [](const RegexMatch& m) {
            return json_quote(m[0].str());
        });
        code = linear_replace_fn(code, R"(parseInt\([^\d]+(\d+)[^\d]+\))", [](const RegexMatch& m) {
            return m[1].str();
        });
        code = linear_replace_fn(code, R"(\(function\([^)]*\)\s*\{[^}]*\}\s*\)\s*\(\s*(["'][^)]*["'])\s*\))", [](const RegexMatch& m) {
            return m[1].str();
        });
    }

    std::string out;
    size_t i = 0;
    auto is_ident_start = [](char c) { return std::isalpha((unsigned char)c) || c == '_' || c == '$'; };
    auto is_ident = [](char c) { return std::isalnum((unsigned char)c) || c == '_' || c == '$'; };
    while (i < code.size()) {
        char c = code[i];
        if (std::isspace((unsigned char)c)) { out += c; ++i; continue; }
        // Comments
        if (c == '/' && i + 1 < code.size() && code[i+1] == '*') {
            size_t e = code.find("*/", i + 2);
            i = e == std::string::npos ? code.size() : e + 2;
            continue;
        }
        if (c == '/' && i + 1 < code.size() && code[i+1] == '/') {
            size_t e = code.find('\n', i + 2);
            i = e == std::string::npos ? code.size() : e;
            continue;
        }
        // Trailing comma before ] or }
        if (c == ',') {
            size_t j = i + 1;
            while (j < code.size() && std::isspace((unsigned char)code[j])) ++j;
            if (j < code.size() && (code[j] == ']' || code[j] == '}')) { ++i; continue; }
            out += c; ++i; continue;
        }
        // Strings
        if (c == '\'' || c == '"' || c == '`') {
            size_t e = string_end(code, i);
            if (e == std::string::npos) { out += code.substr(i); break; }
            std::string raw = code.substr(i + 1, e - i - 2);
            if (c == '`') {
                // ${...} substitution
                std::string sub;
                size_t k = 0;
                while (k < raw.size()) {
                    if (raw[k] == '$' && k + 1 < raw.size() && raw[k+1] == '{') {
                        size_t close = raw.find('}', k + 2);
                        if (close == std::string::npos) { sub += raw.substr(k); break; }
                        sub += template_substitute_inner(raw.substr(k + 2, close - k - 2), vars, strict);
                        k = close + 1;
                    } else sub += raw[k++];
                }
                out += json_quote(sub);
            } else {
                out += '"' + process_escapes(raw) + '"';
            }
            i = e;
            continue;
        }
        // void 0
        if (code.compare(i, 6, "void 0") == 0 || code.compare(i, 6, "void 0") == 0) { out += "null"; i += 6; continue; }
        if (code.compare(i, 4, "void") == 0 && i + 4 < code.size() && std::isspace((unsigned char)code[i+4])) {
            size_t j = i + 4;
            while (j < code.size() && std::isspace((unsigned char)code[j])) ++j;
            if (code.compare(j, 1, "0") == 0) { out += "null"; i = j + 1; continue; }
        }
        // Identifiers (with dotted chains)
        if (is_ident_start(c)) {
            size_t j = i;
            while (j < code.size() && (is_ident(code[j]) || code[j] == '.')) ++j;
            // Don't swallow a trailing '.' or a '.' followed by a digit
            while (j > i && code[j-1] == '.') --j;
            std::string v = code.substr(i, j - i);
            if (v == "true" || v == "false" || v == "null") out += v;
            else if (v == "undefined") out += "null";
            else if (vars.count(v)) {
                const std::string& val = vars.at(v);
                if (!strict) {
                    out += is_json_value(val) ? val : json_quote(val);
                } else out += val;
            } else if (!strict) out += json_quote(v);
            else throw std::invalid_argument("Unknown value: " + v);
            i = j;
            continue;
        }
        // Numbers: hex / octal / decimal keys
        if (std::isdigit((unsigned char)c)) {
            size_t j = i;
            if (code.compare(i, 2, "0x") == 0 || code.compare(i, 2, "0X") == 0) {
                j = i + 2;
                while (j < code.size() && std::isxdigit((unsigned char)code[j])) ++j;
                size_t k = j;
                while (k < code.size() && std::isspace((unsigned char)code[k])) ++k;
                bool is_key = k < code.size() && code[k] == ':';
                long long val = parse_clamped(code.substr(i + 2, j - i - 2), 16);
                out += is_key ? json_quote(std::to_string(val)) + ":" : std::to_string(val);
                i = j;
                continue;
            }
            while (j < code.size() && (std::isdigit((unsigned char)code[j]) || code[j] == '.')) ++j;
            std::string num = code.substr(i, j - i);
            size_t k = j;
            while (k < code.size() && std::isspace((unsigned char)code[k])) ++k;
            bool is_key = k < code.size() && code[k] == ':';
            // Octal: leading 0, all digits 0-7, length>1
            if (num.size() > 1 && num[0] == '0' && num.find('.') == std::string::npos &&
                num.find_first_not_of("01234567") == std::string::npos) {
                long long val = parse_clamped(num, 8);
                out += is_key ? json_quote(std::to_string(val)) + ":" : std::to_string(val);
            } else if (is_key) {
                out += json_quote(num) + ":";
            } else out += num;
            i = j;
            continue;
        }
        // '!' runs are dropped by Python's fix_kv
        if (c == '!') { ++i; continue; }
        out += c;
        ++i;
    }
    return out;
}
}  // namespace

// ---- --encoding / --bidi-workaround helpers (see utils_str.hpp) ----
namespace {

// Python codec lookup is case-insensitive and treats '-', '_'
// and ' ' as equivalent; normalize the same way.
std::string normalize_encoding_name(const std::string& enc) {
    std::string out;
    for (char c : enc) {
        if (c == '-' || c == '_' || c == ' ') continue;
        out += static_cast<char>(
            std::tolower(static_cast<unsigned char>(c)));
    }
    return out;
}

// Decode one UTF-8 code point at s[i]; returns its byte length,
// or 0 for an invalid sequence (caller drops one byte, the
// 'ignore' error handler applied to already-decoded text).
size_t decode_utf8(const std::string& s, size_t i,
                   std::uint32_t* cp) {
    unsigned char c = static_cast<unsigned char>(s[i]);
    if (c < 0x80) { *cp = c; return 1; }
    size_t len = (c & 0xE0) == 0xC0 ? 2 : (c & 0xF0) == 0xE0 ? 3
                 : (c & 0xF8) == 0xF0 ? 4 : 0;
    if (!len || i + len > s.size()) return 0;
    std::uint32_t v = c & (0x7F >> len);
    for (size_t k = 1; k < len; ++k) {
        unsigned char cc = static_cast<unsigned char>(s[i + k]);
        if ((cc & 0xC0) != 0x80) return 0;
        v = (v << 6) | (cc & 0x3F);
    }
    // Overlong forms and surrogates are not valid scalar values.
    std::uint32_t min_v = len == 2 ? 0x80 : len == 3 ? 0x800 : 0x10000;
    if (v < min_v || v > 0x10FFFF || (v >= 0xD800 && v <= 0xDFFF))
        return 0;
    *cp = v;
    return len;
}

enum class TableEncoding { kNone, kUtf8, kUtf8Sig, kAscii, kLatin1, kCp1252,
                           kUtf16Le, kUtf16Be, kUtf32Le, kUtf32Be,
                           kUtf16, kUtf32 };

TableEncoding table_encoding(const std::string& norm) {
    if (norm == "utf8" || norm == "utf" || norm == "u8")
        return TableEncoding::kUtf8;
    if (norm == "utf8sig") return TableEncoding::kUtf8Sig;
    if (norm == "ascii" || norm == "usascii" || norm == "646" ||
        norm == "iso646us" || norm == "ansi")
        return TableEncoding::kAscii;
    if (norm == "latin1" || norm == "iso88591" || norm == "8859" ||
        norm == "cp819" || norm == "l1" || norm == "iso8859")
        return TableEncoding::kLatin1;
    if (norm == "cp1252" || norm == "windows1252" || norm == "1252")
        return TableEncoding::kCp1252;
    if (norm == "utf16le") return TableEncoding::kUtf16Le;
    if (norm == "utf16be") return TableEncoding::kUtf16Be;
    if (norm == "utf32le") return TableEncoding::kUtf32Le;
    if (norm == "utf32be") return TableEncoding::kUtf32Be;
    if (norm == "utf16") return TableEncoding::kUtf16;
    if (norm == "utf32") return TableEncoding::kUtf32;
    return TableEncoding::kNone;
}

// cp1252 0x80-0x9F printable mappings (undefined slots have no
// mapping in Python either and are dropped under 'ignore').
std::optional<unsigned char> cp1252_byte(std::uint32_t cp) {
    if (cp < 0x80 || (cp >= 0xA0 && cp <= 0xFF))
        return static_cast<unsigned char>(cp);
    static const std::pair<std::uint32_t, unsigned char> kMap[] = {
        {0x20AC,0x80},{0x201A,0x82},{0x0192,0x83},{0x201E,0x84},
        {0x2026,0x85},{0x2020,0x86},{0x2021,0x87},{0x02C6,0x88},
        {0x2030,0x89},{0x0160,0x8A},{0x2039,0x8B},{0x0152,0x8C},
        {0x017D,0x8E},{0x2018,0x91},{0x2019,0x92},{0x201C,0x93},
        {0x201D,0x94},{0x2022,0x95},{0x2013,0x96},{0x2014,0x97},
        {0x02DC,0x98},{0x2122,0x99},{0x0161,0x9A},{0x203A,0x9B},
        {0x0153,0x9C},{0x017E,0x9E},{0x0178,0x9F}};
    for (auto [u, b] : kMap) if (u == cp) return b;
    return std::nullopt;
}

void append_utf16(std::string& out, std::uint32_t cp, bool be) {
    auto put = [&](std::uint16_t u) {
        if (be) { out += char(u >> 8); out += char(u & 0xFF); }
        else { out += char(u & 0xFF); out += char(u >> 8); }
    };
    if (cp >= 0x10000) {
        cp -= 0x10000;
        put(static_cast<std::uint16_t>(0xD800 + (cp >> 10)));
        put(static_cast<std::uint16_t>(0xDC00 + (cp & 0x3FF)));
    } else put(static_cast<std::uint16_t>(cp));
}

std::string encode_with_table(const std::string& text,
                              TableEncoding enc) {
    std::string out;
    if (enc == TableEncoding::kUtf8Sig) out += "\xEF\xBB\xBF";
    if (enc == TableEncoding::kUtf16) out += "\xFF\xFE";
    if (enc == TableEncoding::kUtf32) out += "\xFF\xFE\x00\x00";
    for (size_t i = 0; i < text.size();) {
        std::uint32_t cp = 0;
        size_t len = decode_utf8(text, i, &cp);
        if (!len) { ++i; continue; }  // invalid byte: 'ignore'
        switch (enc) {
            case TableEncoding::kUtf8:
            case TableEncoding::kUtf8Sig:
                out.append(text, i, len); break;
            case TableEncoding::kAscii:
                if (cp < 0x80) out += char(cp); break;
            case TableEncoding::kLatin1:
                if (cp <= 0xFF) out += char(cp); break;
            case TableEncoding::kCp1252:
                if (auto b = cp1252_byte(cp)) out += char(*b); break;
            case TableEncoding::kUtf16:
            case TableEncoding::kUtf16Le:
                append_utf16(out, cp, false); break;
            case TableEncoding::kUtf16Be:
                append_utf16(out, cp, true); break;
            case TableEncoding::kUtf32:
            case TableEncoding::kUtf32Le:
                for (int k = 0; k < 4; ++k) out += char(cp >> (8 * k));
                break;
            case TableEncoding::kUtf32Be:
                for (int k = 3; k >= 0; --k) out += char(cp >> (8 * k));
                break;
            case TableEncoding::kNone: break;
        }
        i += len;
    }
    return out;
}

#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
// iconv name for a Python codec name: most agree once case and
// separators are normalized away; map the common aliases whose
// iconv spelling differs.
std::string iconv_name(const std::string& encoding,
                       const std::string& norm) {
    if (norm == "latin1" || norm == "iso88591" || norm == "l1")
        return "ISO-8859-1";
    if (norm == "cp1252" || norm == "windows1252") return "CP1252";
    if (norm == "shiftjis" || norm == "sjis" || norm == "cp932" ||
        norm == "windows31j")
        return "SHIFT_JIS";
    if (norm == "eucjp") return "EUC-JP";
    if (norm == "iso2022jp") return "ISO-2022-JP";
    if (norm == "gb2312" || norm == "gbk" || norm == "cp936")
        return "GBK";
    if (norm == "big5" || norm == "cp950") return "BIG5";
    if (norm == "euckr" || norm == "cp949") return "EUC-KR";
    if (norm == "koi8r") return "KOI8-R";
    if (norm == "koi8u") return "KOI8-U";
    return encoding;  // iconv accepts utf-8/ascii/iso-8859-*/...
}

bool iconv_known(const std::string& encoding,
                 const std::string& norm) {
    iconv_t cd = iconv_open(iconv_name(encoding, norm).c_str(),
                            "UTF-8");
    if (cd == reinterpret_cast<iconv_t>(-1)) return false;
    iconv_close(cd);
    return true;
}

std::optional<std::string> encode_with_iconv(
    const std::string& text, const std::string& encoding,
    const std::string& norm) {
    iconv_t cd = iconv_open(iconv_name(encoding, norm).c_str(),
                            "UTF-8");
    if (cd == reinterpret_cast<iconv_t>(-1)) return std::nullopt;
    std::string out;
    size_t i = 0;
    while (i < text.size()) {
        // Convert one code point at a time so an unrepresentable
        // character is dropped ('ignore') instead of aborting
        // the whole message.  Stateful encodings (iso-2022-jp)
        // keep their shift state in cd across calls.
        std::uint32_t cp = 0;
        size_t len = decode_utf8(text, i, &cp);
        if (!len) { ++i; continue; }
        char inbuf[4];
        std::memcpy(inbuf, text.data() + i, len);
        char* inptr = inbuf;
        size_t inleft = len;
        char outbuf[32];
        char* outptr = outbuf;
        size_t outleft = sizeof(outbuf);
        size_t rc = iconv(cd, &inptr, &inleft, &outptr, &outleft);
        if (rc != static_cast<size_t>(-1) && inleft == 0)
            out.append(outbuf, sizeof(outbuf) - outleft);
        // else: unrepresentable in this encoding -> drop it.
        i += len;
    }
    // Flush any shift state (iso-2022-jp escape back to ASCII).
    char outbuf[32];
    char* outptr = outbuf;
    size_t outleft = sizeof(outbuf);
    if (iconv(cd, nullptr, nullptr, &outptr, &outleft) !=
        static_cast<size_t>(-1))
        out.append(outbuf, sizeof(outbuf) - outleft);
    iconv_close(cd);
    return out;
}
#endif

}  // namespace

bool output_encoding_known(const std::string& encoding) {
    if (encoding.empty()) return true;  // preferred (UTF-8)
    std::string norm = normalize_encoding_name(encoding);
    if (table_encoding(norm) != TableEncoding::kNone) return true;
#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
    return iconv_known(encoding, norm);
#else
    return false;
#endif
}

std::string encode_output_text(const std::string& text,
                               const std::string& encoding) {
    if (encoding.empty()) return text;  // preferred (UTF-8)
    std::string norm = normalize_encoding_name(encoding);
    if (auto enc = table_encoding(norm); enc != TableEncoding::kNone)
        return encode_with_table(text, enc);
#if (defined(__unix__) || defined(__APPLE__)) && !defined(__ANDROID__)
    if (auto out = encode_with_iconv(text, encoding, norm)) return *out;
#endif
    throw std::invalid_argument("unknown encoding: " + encoding);
}

bool bidi_workaround_available() {
    // Probe by starting the tool on empty input; run_process
    // reports returncode -1 when the binary cannot be started.
    ProcessOptions opts;
    opts.stdin_data = "";
    if (run_process({"bidiv"}, opts).returncode != -1) return true;
    return run_process({"fribidi", "-c", "UTF-8"}, opts)
               .returncode != -1;
}

std::optional<std::string> bidi_workaround_transform(
    const std::string& message) {
    // Upstream passes the terminal width so lines are not
    // wrapped early; COLUMNS is the portable hint, and a wide
    // default keeps piped output unwrapped.
    std::string width = "10000";
    if (const char* cols = std::getenv("COLUMNS")) {
        char* end = nullptr;
        long w = std::strtol(cols, &end, 10);
        if (end != cols && w > 0 && w <= 100000)
            width = std::to_string(w);
    }
    size_t line_count =
        static_cast<size_t>(std::count(message.begin(),
                                       message.end(), '\n')) + 1;
    ProcessOptions opts;
    opts.stdin_data = message + "\n";
    ProcessResult res = run_process({"bidiv", "-w", width}, opts);
    if (res.returncode == -1)
        res = run_process({"fribidi", "-c", "UTF-8", "-w", width},
                          opts);
    if (res.returncode == -1) return std::nullopt;
    std::string out = res.stdout_text;
    // Keep exactly line_count lines and strip the trailing
    // newline we added (upstream _bidi_workaround shape).
    size_t pos = 0;
    for (size_t k = 0; k < line_count; ++k) {
        size_t nl = out.find('\n', pos);
        if (nl == std::string::npos) { pos = out.size(); break; }
        pos = nl + 1;
    }
    out.resize(pos);
    if (!out.empty() && out.back() == '\n') out.pop_back();
    return out;
}


}  // namespace ytdlp
