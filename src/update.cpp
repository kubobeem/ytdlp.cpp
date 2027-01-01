// Port of yt_dlp/update.py. See update.hpp for the deliberate differences.
#include "update.hpp"
#include "infodict.hpp"
#include "safe_parse.hpp"

#include "process_runner.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>
#include <stdexcept>

#include <openssl/crypto.h>
#include <openssl/evp.h>

#ifndef _WIN32
#include <fcntl.h>
#include <limits.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#if defined(__APPLE__)
#include <mach-o/dyld.h>
#endif

namespace fs = std::filesystem;

namespace ytdlp {

HttpError::HttpError(int status, const std::string& what)
    : std::runtime_error(what.empty() ? ("HTTP Error " + std::to_string(status)) : what),
      status_(status) {}

namespace {

bool starts_with(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() && s.compare(0, prefix.size(), prefix) == 0;
}

std::vector<std::string> split_lines(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    for (char c : s) {
        if (c == '\n') {
            if (!cur.empty() && cur.back() == '\r') cur.pop_back();
            out.push_back(cur);
            cur.clear();
        } else {
            cur += c;
        }
    }
    if (!cur.empty()) {
        if (cur.back() == '\r') cur.pop_back();
        out.push_back(cur);
    }
    return out;
}

// rpartition('@'): (before, found, after); no '@' -> ("", false, whole).
struct Partition {
    std::string before;
    bool found = false;
    std::string after;
};
Partition rpartition(const std::string& s, char sep) {
    size_t pos = s.rfind(sep);
    if (pos == std::string::npos) return {"", false, s};
    return {s.substr(0, pos), true, s.substr(pos + 1)};
}
Partition partition(const std::string& s, char sep) {
    size_t pos = s.find(sep);
    if (pos == std::string::npos) return {s, false, ""};
    return {s.substr(0, pos), true, s.substr(pos + 1)};
}

std::string to_lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string trim_copy(const std::string& s) {
    size_t b = 0;
    while (b < s.size() && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    size_t e = s.size();
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}

bool all_digits(const std::string& s) {
    return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) {
               return std::isdigit(static_cast<unsigned char>(c)) != 0;
           });
}

bool is_hex40(const std::string& s) {
    if (s.size() != 40) return false;
    return std::all_of(s.begin(), s.end(), [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    });
}

// _COMMIT_RE.match(body): 'Generated from: https://' + 3 x
// '<segment>/' + 'commit/' + 40 hex chars. (match = anchored at start,
// trailing content after the hash is allowed.)
std::optional<std::string> commit_from_body(const std::string& body) {
    const std::string prefix = "Generated from: https://";
    if (!starts_with(body, prefix)) return std::nullopt;
    size_t pos = prefix.size();
    for (int i = 0; i < 3; ++i) {
        size_t slash = body.find('/', pos);
        if (slash == std::string::npos || slash == pos) return std::nullopt;
        std::string seg = body.substr(pos, slash - pos);
        if (seg.find('?') != std::string::npos || seg.find('#') != std::string::npos)
            return std::nullopt;
        pos = slash + 1;
    }
    if (body.compare(pos, 7, "commit/") != 0) return std::nullopt;
    std::string hash = body.substr(pos + 7, 40);
    if (!is_hex40(hash)) return std::nullopt;
    return hash;
}

// re.search(r'\s+(?P<version>(\d+\.)*\d+)$', name): a version token at
// the very end, preceded by whitespace.
std::optional<std::string> version_from_name(const std::string& name) {
    size_t end = name.size();
    size_t i = end;
    while (i > 0 && (std::isdigit(static_cast<unsigned char>(name[i - 1])) || name[i - 1] == '.'))
        --i;
    if (i == end) return std::nullopt;
    std::string tail = name.substr(i);
    if (!is_version_string(tail)) return std::nullopt;
    if (i == 0 || !std::isspace(static_cast<unsigned char>(name[i - 1]))) return std::nullopt;
    return tail;
}

std::string bytes_to_string(const std::vector<uint8_t>& v) {
    return std::string(reinterpret_cast<const char*>(v.data()), v.size());
}

void append_utf8(std::string& out, unsigned cp) {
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

// Parse a JSON string starting at s[pos] == '"'. Returns (value, pos
// just past the closing quote), or nullopt on malformed input.
std::optional<std::pair<std::string, size_t>> parse_json_string(const std::string& s, size_t pos) {
    if (pos >= s.size() || s[pos] != '"') return std::nullopt;
    std::string out;
    size_t i = pos + 1;
    while (i < s.size()) {
        char c = s[i];
        if (c == '"') return std::make_pair(out, i + 1);
        if (c == '\\' && i + 1 < s.size()) {
            char e = s[i + 1];
            switch (e) {
                case '"': out += '"'; i += 2; break;
                case '\\': out += '\\'; i += 2; break;
                case '/': out += '/'; i += 2; break;
                case 'b': out += '\b'; i += 2; break;
                case 'f': out += '\f'; i += 2; break;
                case 'n': out += '\n'; i += 2; break;
                case 'r': out += '\r'; i += 2; break;
                case 't': out += '\t'; i += 2; break;
                case 'u': {
                    if (i + 5 >= s.size()) return std::nullopt;
                    auto hex4 = [&](size_t p) -> std::optional<unsigned> {
                        unsigned v = 0;
                        for (size_t k = 0; k < 4; ++k) {
                            char h = s[p + k];
                            v <<= 4;
                            if (h >= '0' && h <= '9') v |= static_cast<unsigned>(h - '0');
                            else if (h >= 'a' && h <= 'f') v |= static_cast<unsigned>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') v |= static_cast<unsigned>(h - 'A' + 10);
                            else return std::nullopt;
                        }
                        return v;
                    };
                    auto cp = hex4(i + 2);
                    if (!cp) return std::nullopt;
                    i += 6;
                    unsigned code = *cp;
                    if (code >= 0xD800 && code <= 0xDBFF && i + 5 < s.size() && s[i] == '\\' &&
                        s[i + 1] == 'u') {
                        auto lo = hex4(i + 2);
                        if (lo && *lo >= 0xDC00 && *lo <= 0xDFFF) {
                            code = 0x10000 + ((code - 0xD800) << 10) + (*lo - 0xDC00);
                            i += 6;
                        }
                    }
                    append_utf8(out, code);
                    break;
                }
                default: return std::nullopt;
            }
        } else if (static_cast<unsigned char>(c) < 0x20) {
            return std::nullopt;
        } else {
            out += c;
            ++i;
        }
    }
    return std::nullopt;
}

void skip_ws(const std::string& s, size_t& i) {
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
}

// Skip one JSON value starting at s[i]; advances i past it. The
// input is a remote update-check response, so cap the recursion
// depth like the JSON parser does.
bool skip_json_value(const std::string& s, size_t& i, int depth = 0) {
    if (depth > 512) return false;
    skip_ws(s, i);
    if (i >= s.size()) return false;
    char c = s[i];
    if (c == '"') {
        auto parsed = parse_json_string(s, i);
        if (!parsed) return false;
        i = parsed->second;
        return true;
    }
    if (c == '{' || c == '[') {
        char open = c, close = (c == '{' ? '}' : ']');
        ++i;
        skip_ws(s, i);
        if (i < s.size() && s[i] == close) { ++i; return true; }
        while (true) {
            if (open == '{') {
                auto key = parse_json_string(s, i);
                if (!key) return false;
                i = key->second;
                skip_ws(s, i);
                if (i >= s.size() || s[i] != ':') return false;
                ++i;
            }
            if (!skip_json_value(s, i, depth + 1)) return false;
            skip_ws(s, i);
            if (i < s.size() && s[i] == ',') { ++i; continue; }
            if (i < s.size() && s[i] == close) { ++i; return true; }
            return false;
        }
    }
    // literal: number / true / false / null -- run to delimiter.
    size_t start = i;
    while (i < s.size() && s[i] != ',' && s[i] != '}' && s[i] != ']' &&
           !std::isspace(static_cast<unsigned char>(s[i])))
        ++i;
    return i > start;
}

// Days from civil (Howard Hinnant's algorithm), for the 90-day rule.
long days_from_civil(long y, unsigned m, unsigned d) {
    y -= m <= 2;
    long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = static_cast<unsigned>(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<long>(doe) - 719468;
}

bool valid_date(long y, long m, long d) {
    if (m < 1 || m > 12 || d < 1) return false;
    static const int dim[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int maxd = dim[m - 1];
    if (m == 2 && ((y % 4 == 0 && y % 100 != 0) || y % 400 == 0)) maxd = 29;
    return d <= maxd;
}

std::string shell_quote_one(const std::string& s) {
    bool safe = !s.empty();
    for (char c : s) {
        unsigned char u = static_cast<unsigned char>(c);
        bool ok = (std::isalnum(u) != 0) || c == '_' || c == '@' || c == '%' || c == '+' ||
                  c == '=' || c == ':' || c == ',' || c == '.' || c == '/' || c == '-';
        if (!ok) { safe = false; break; }
    }
    if (safe) return s;
    std::string out = "'";
    for (char c : s) {
        if (c == '\'') out += "'\"'\"'";
        else out += c;
    }
    out += "'";
    return out;
}

std::string auto_exe_path(const UpdaterConfig& config) {
#if defined(__APPLE__)
    // No /proc on macOS: _NSGetExecutablePath is the exe path
    // (may be relative / contain symlinks, like argv[0] form;
    // callers absolutise). Without this the updater fell back
    // to argv[0] and could target the wrong file.
    char buf[PATH_MAX];
    uint32_t size = sizeof(buf);
    if (_NSGetExecutablePath(buf, &size) == 0) return std::string(buf);
#elif !defined(_WIN32)
    char buf[PATH_MAX];
    ssize_t n = ::readlink("/proc/self/exe", buf, sizeof(buf) - 1);
    if (n > 0) {
        buf[n] = '\0';
        std::string exe(buf);
#ifdef __ANDROID__
        // Termux's system-linker-exec runs the binary through
        // /system/bin/linker64, so /proc/self/exe names the linker,
        // not us; termux-exec exports the real path. Only trust it
        // in exactly that situation (never as a general override:
        // this path is what --update would overwrite).
        std::string base = exe.substr(exe.rfind('/') + 1);
        if (base == "linker" || base == "linker64") {
            if (const char* real = std::getenv("TERMUX_EXEC__PROC_SELF_EXE");
                real && real[0] == '/')
                return std::string(real);
        }
#endif
        return exe;
    }
#else
    (void)config;
#endif
    if (!config.argv.empty()) return config.argv[0];
    return "";
}

}  // namespace

bool is_version_string(const std::string& s) {
    if (s.empty()) return false;
    size_t start = 0;
    while (true) {
        size_t dot = s.find('.', start);
        std::string part = s.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
        if (!all_digits(part)) return false;
        if (dot == std::string::npos) return true;
        start = dot + 1;
        if (start >= s.size()) return false;  // trailing dot
    }
}

std::vector<long long> version_tuple(const std::string& v) {
    std::vector<long long> out;
    size_t start = 0;
    while (true) {
        size_t sep = v.find_first_of("-.", start);
        std::string part = v.substr(start, sep == std::string::npos ? std::string::npos : sep - start);
        if (part.empty()) throw std::invalid_argument("invalid version part in '" + v + "'");
        size_t used = 0;
        long long value = 0;
        try {
            value = safe_stoll(part, &used);
        } catch (...) {
            throw std::invalid_argument("invalid version part in '" + v + "'");
        }
        if (used != part.size())
            throw std::invalid_argument("invalid version part in '" + v + "'");
        out.push_back(value);
        if (sep == std::string::npos) break;
        start = sep + 1;
    }
    return out;
}

std::string make_label(const std::string& origin, const std::string& tag,
                       const std::optional<std::string>& version) {
    if (!version.has_value() || tag != *version) {
        if (version.has_value() && !version->empty())
            return origin + "@" + tag + " build " + *version;
        return origin + "@" + tag;
    }
    // tag == version: map the repo back to its channel, if known.
    for (const auto& kv : update_sources()) {
        if (kv.second == origin) return kv.first + "@" + tag + " from " + origin;
    }
    return origin + "@" + tag;
}

namespace {
// Hex-encode a digest.
std::string hex_digest(const unsigned char* digest, size_t len) {
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(2 * len);
    for (size_t i = 0; i < len; ++i) {
        out += hex[digest[i] >> 4];
        out += hex[digest[i] & 0xF];
    }
    return out;
}
}  // namespace

std::string sha256_hex(const std::vector<uint8_t>& data) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) throw std::runtime_error("EVP_MD_CTX_new failed");
    if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1 ||
        EVP_DigestUpdate(ctx, data.data(), data.size()) != 1 ||
        EVP_DigestFinal_ex(ctx, digest, &len) != 1) {
        EVP_MD_CTX_free(ctx);
        throw std::runtime_error("SHA-256 computation failed");
    }
    EVP_MD_CTX_free(ctx);
    return hex_digest(digest, len);
}

std::string sha256_file(const std::string& path) {
    std::ifstream in(path, std::ios::binary);
    if (!in) throw std::runtime_error("cannot open file for reading: " + path);
    EVP_MD_CTX* ctx = EVP_MD_CTX_new();
    if (!ctx) throw std::runtime_error("EVP_MD_CTX_new failed");
    if (EVP_DigestInit_ex(ctx, EVP_sha256(), nullptr) != 1) {
        EVP_MD_CTX_free(ctx);
        throw std::runtime_error("SHA-256 computation failed");
    }
    char buf[65536];
    while (in) {
        in.read(buf, sizeof(buf));
        std::streamsize n = in.gcount();
        if (n > 0 && EVP_DigestUpdate(ctx, buf, static_cast<size_t>(n)) != 1) {
            EVP_MD_CTX_free(ctx);
            throw std::runtime_error("SHA-256 computation failed");
        }
        if (in.bad()) {
            EVP_MD_CTX_free(ctx);
            throw std::runtime_error("cannot read file: " + path);
        }
    }
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    if (EVP_DigestFinal_ex(ctx, digest, &len) != 1) {
        EVP_MD_CTX_free(ctx);
        throw std::runtime_error("SHA-256 computation failed");
    }
    EVP_MD_CTX_free(ctx);
    return hex_digest(digest, len);
}

std::string system_identifier() {
#ifndef _WIN32
    struct utsname u;
    std::string machine, sysname, release;
    if (::uname(&u) == 0) {
        machine = u.machine;
        sysname = u.sysname;
        release = u.release;
    }
    std::string arch = sizeof(void*) == 8 ? "64bit" : "32bit";
    std::string libc;
#if defined(__ANDROID__)
    libc = ", bionic";
#elif defined(_CS_GNU_LIBC_VERSION)
    char glibc_buf[64];
    if (::confstr(_CS_GNU_LIBC_VERSION, glibc_buf, sizeof(glibc_buf)) > 0) {
        // confstr returns e.g. "glibc 2.39"
        libc = ", " + std::string(glibc_buf);
    }
#endif
    std::string platform = sysname + "-" + release + "-" + machine;
    return "C++17 (native " + machine + " " + arch + ") - " + platform + " (" +
           OpenSSL_version(OPENSSL_VERSION) + libc + ")";
#else
    return "C++17 (native Windows) - Windows (" +
           std::string(OpenSSL_version(OPENSSL_VERSION)) + ")";
#endif
}

std::string native_exe_variant() {
#ifndef _WIN32
    struct utsname u;
    std::string machine = "x86_64";
    std::string sysname = "Linux";
    if (::uname(&u) == 0) {
        machine = to_lower(u.machine);
        sysname = to_lower(u.sysname);
    }
    // sys.platform, minus a trailing '32' (Python remove_end(..., '32')).
    std::string platform = sysname;
    if (platform.size() > 2 && platform.compare(platform.size() - 2, 2, "32") == 0)
        platform.resize(platform.size() - 2);
    bool glibc = true;
#if defined(_CS_GNU_LIBC_VERSION) && !defined(__ANDROID__)
    // confstr() does not exist in bionic; the macro guard already
    // kept this from compiling there, keep it explicit.
    char glibc_buf[64];
    glibc = ::confstr(_CS_GNU_LIBC_VERSION, glibc_buf, sizeof(glibc_buf)) > 0;
#endif
    if (platform == "linux" && !glibc) platform = "musllinux";
    bool is_64bits = sizeof(void*) > 4;
    std::string suffix;
    if (machine == "x86" || machine == "x86_64" || machine == "amd64" || machine == "i386" ||
        machine == "i686") {
        suffix = is_64bits ? "" : "_x86";
    } else if (machine == "aarch64" && !is_64bits) {
        suffix = "_armv7l";
    } else {
        suffix = "_" + machine;
    }
#ifdef __ANDROID__
    // Bionic is neither glibc nor musl: a linux_*/musllinux_* release
    // binary cannot run here, so name a variant with no published
    // asset and let the updater refuse instead of replacing a
    // Termux source build with a glibc binary.
    return "android" + suffix + "_exe";
#endif
    if (platform == "darwin") {
        // mac_ver() check is unavailable here; plain darwin (the
        // '_legacy' branch needs macOS < 10.15, untestable on
        // Linux). No arch suffix: upstream's macOS asset is one
        // universal binary, and uname reports "arm64" (not
        // "aarch64") on Apple Silicon, so the generic suffix
        // logic produced a "darwin_arm64_exe" variant that
        // binary_name_for_variant does not know and the updater
        // refused as non-updateable.
        return "darwin_exe";
    }
    return platform + suffix + "_exe";
#else
    return sizeof(void*) == 8 ? "win_exe" : "win_x86_exe";
#endif
}

std::optional<std::string> binary_name_for_variant(const std::string& variant) {
    static const std::map<std::string, std::string> suffixes = {
        {"zip", ""},
        {"win_exe", ".exe"},
        {"win_x86_exe", "_x86.exe"},
        {"win_arm64_exe", "_arm64.exe"},
        {"darwin_exe", "_macos"},
        {"linux_exe", "_linux"},
        {"linux_aarch64_exe", "_linux_aarch64"},
        {"musllinux_exe", "_musllinux"},
        {"musllinux_aarch64_exe", "_musllinux_aarch64"},
    };
    auto it = suffixes.find(variant);
    if (it == suffixes.end()) return std::nullopt;
    return "yt-dlp" + it->second;
}

std::optional<std::string> non_updateable_reason(
    const std::string& variant, const std::optional<std::string>& update_hint,
    bool variant_explicit) {
    if (update_hint.has_value()) return update_hint;
    if (binary_name_for_variant(variant).has_value()) return std::nullopt;  // updatable
    static const std::string dir_reason =
        "Auto-update is not supported for unpackaged executables; Re-download the latest release";
    static const std::map<std::string, std::string> reasons = {
        {"linux_armv7l_dir", dir_reason},
        {"win_dir", dir_reason},
        {"win_x86_dir", dir_reason},
        {"win_arm64_dir", dir_reason},
        {"darwin_dir", dir_reason},
        {"linux_dir", dir_reason},
        {"linux_aarch64_dir", dir_reason},
        {"musllinux_dir", dir_reason},
        {"musllinux_aarch64_dir", dir_reason},
        {"py2exe", "py2exe is no longer supported by yt-dlp; This executable cannot be updated"},
        {"source", "You cannot update when running from source code; Use git to pull the latest changes"},
        {"unknown", "You installed yt-dlp from a manual build or with a package manager; Use that to update"},
        {"other", "You are using an unofficial build of yt-dlp; Build the executable again"},
    };
    auto it = reasons.find(variant);
    if (it != reasons.end()) return it->second;
    return variant_explicit ? reasons.at("unknown") : reasons.at("other");
}

std::optional<std::string> outdated_warning(
    const VersionInfo& version, const std::optional<std::string>& non_updateable) {
    if (!starts_with(version.origin, "yt-dlp/")) return std::nullopt;
    std::vector<long long> parts;
    try {
        parts = version_tuple(version.version);
    } catch (...) {
        return std::nullopt;
    }
    if (parts.size() < 3) return std::nullopt;
    long y = parts[0], m = parts[1], d = parts[2];
    if (!valid_date(y, m, d)) return std::nullopt;
    std::time_t now = std::time(nullptr);
    std::tm utc{};
#ifndef _WIN32
    ::gmtime_r(&now, &utc);
#else
    ::gmtime_s(&utc, &now);
#endif
    long today = days_from_civil(utc.tm_year + 1900, static_cast<unsigned>(utc.tm_mon + 1),
                                 static_cast<unsigned>(utc.tm_mday));
    long last = days_from_civil(y, static_cast<unsigned>(m), static_cast<unsigned>(d));
    if (last >= today - 90) return std::nullopt;
    std::string third = non_updateable.has_value()
                            ? *non_updateable
                            : "Run \"yt-dlp --update\" or \"yt-dlp -U\" to update";
    return "Your yt-dlp version (" + version.version + ") is older than 90 days!\n         " +
           "It is strongly recommended to always use the latest version.\n         " + third +
           ".\n         To suppress this warning, add --no-update to your command/config.";
}

std::optional<std::string> extract_json_string_field(const std::string& json,
                                                     const std::string& key) {
    size_t i = 0;
    skip_ws(json, i);
    if (i >= json.size() || json[i] != '{') return std::nullopt;
    ++i;
    skip_ws(json, i);
    if (i < json.size() && json[i] == '}') return std::nullopt;
    while (i < json.size()) {
        auto parsed_key = parse_json_string(json, i);
        if (!parsed_key) return std::nullopt;
        i = parsed_key->second;
        skip_ws(json, i);
        if (i >= json.size() || json[i] != ':') return std::nullopt;
        ++i;
        skip_ws(json, i);
        if (parsed_key->first == key) {
            auto parsed_val = parse_json_string(json, i);
            if (!parsed_val) return std::nullopt;
            return parsed_val->first;
        }
        if (!skip_json_value(json, i)) return std::nullopt;
        skip_ws(json, i);
        if (i < json.size() && json[i] == ',') { ++i; skip_ws(json, i); continue; }
        if (i < json.size() && json[i] == '}') return std::nullopt;
        return std::nullopt;
    }
    return std::nullopt;
}

std::string shell_quote_argv(const std::vector<std::string>& argv) {
    std::string out;
    for (size_t i = 0; i < argv.size(); ++i) {
        if (i) out += ' ';
        out += shell_quote_one(argv[i]);
    }
    return out;
}

// ---------------------------------------------------------------------------
// ytdlp.cpp's own GitHub releases: asset selection + SHA256SUMS check.
// ---------------------------------------------------------------------------

namespace {

// A release tag we are willing to build an asset name from:
// optional 'v', then dotted digits only (v0.1.4, 0.1.4). Anything
// else (slashes, spaces, suffixes) is rejected so a hostile or
// malformed API response cannot smuggle a path into the filename
// the verified archive is saved under.
bool valid_own_tag(const std::string& tag) {
    std::string t = tag;
    if (!t.empty() && (t[0] == 'v' || t[0] == 'V')) t = t.substr(1);
    if (t.empty() || t.front() == '.' || t.back() == '.') return false;
    bool prev_dot = false;
    for (char c : t) {
        if (c == '.') {
            if (prev_dot) return false;
            prev_dot = true;
        } else if (c >= '0' && c <= '9') {
            prev_dot = false;
        } else {
            return false;
        }
    }
    return true;
}

bool safe_asset_name(const std::string& name) {
    if (name.empty() || name == "." || name == "..") return false;
    for (unsigned char c : name) {
        if (c == '/' || c == '\\' || c < 0x20 || c == 0x7f) return false;
    }
    return true;
}

}  // namespace

std::optional<std::string> own_release_asset_name(const std::string& tag,
                                                  const std::string& os,
                                                  const std::string& arch) {
    if (!valid_own_tag(tag)) return std::nullopt;
    std::string o = to_lower(os);
    std::string a = to_lower(arch);
    std::string suffix;
    if (o == "linux") {
        if (a == "x86_64" || a == "amd64")
            suffix = "linux-x86_64.tar.gz";
        else if (a == "aarch64" || a == "arm64")
            suffix = "linux-arm64.tar.gz";
        else
            return std::nullopt;
    } else if (o == "windows" || o == "win32" || o == "win") {
        if (a == "x86_64" || a == "amd64")
            suffix = "windows-x86_64.zip";
        else
            return std::nullopt;  // no windows-arm64 asset is published
    } else {
        return std::nullopt;
    }
    return "ytdlp-cpp-" + tag + "-" + suffix;
}

std::optional<std::string> native_own_release_asset_name(
    const std::string& tag) {
#if defined(_WIN32)
    return own_release_asset_name(tag, "windows",
                                  sizeof(void*) == 8 ? "x86_64" : "x86");
#elif defined(__linux__)
    struct utsname u;
    std::string machine = "x86_64";
    if (::uname(&u) == 0) machine = u.machine;
    return own_release_asset_name(tag, "linux", machine);
#else
    return std::nullopt;
#endif
}

std::optional<OwnRelease> parse_own_release(const std::string& json) {
    Value v;
    try {
        // Bounded parse: the release JSON is network input.
        v = parse_json_budgeted(json, 100000, 4u << 20);
    } catch (...) {
        return std::nullopt;
    }
    if (!v.is_object()) return std::nullopt;
    OwnRelease rel;
    rel.tag = v.get_string("tag_name");
    if (!valid_own_tag(rel.tag)) return std::nullopt;
    rel.version = rel.tag;
    if (!rel.version.empty() &&
        (rel.version[0] == 'v' || rel.version[0] == 'V'))
        rel.version = rel.version.substr(1);
    rel.html_url = v.get_string("html_url");
    const Value* assets = v.find("assets");
    if (!assets || !assets->is_array()) return std::nullopt;
    for (const Value& a : assets->as_array()) {
        if (!a.is_object()) return std::nullopt;
        ReleaseAsset asset;
        asset.name = a.get_string("name");
        asset.url = a.get_string("browser_download_url");
        if (!safe_asset_name(asset.name)) return std::nullopt;
        // Release assets are served from github.com (redirecting
        // to a signed CDN URL, which the HTTP layer follows).
        // Anything else in the API response is not trusted.
        if (!starts_with(asset.url, "https://github.com/"))
            return std::nullopt;
        if (const Value* size = a.find("size");
            size && size->is_number() && size->as_number() >= 0)
            asset.size = static_cast<long long>(size->as_number());
        for (const ReleaseAsset& seen : rel.assets)
            if (seen.name == asset.name) return std::nullopt;  // duplicate
        rel.assets.push_back(std::move(asset));
    }
    return rel;
}

std::optional<ReleaseAsset> select_release_asset(const OwnRelease& release,
                                                 const std::string& name) {
    for (const ReleaseAsset& asset : release.assets)
        if (asset.name == name) return asset;
    return std::nullopt;
}

std::optional<std::pair<ReleaseAsset, ReleaseAsset>> select_own_release_assets(
    const OwnRelease& release, const std::string& os,
    const std::string& arch) {
    auto name = own_release_asset_name(release.tag, os, arch);
    if (!name) return std::nullopt;
    auto asset = select_release_asset(release, *name);
    auto sums = select_release_asset(release, "SHA256SUMS");
    if (!asset || !sums) return std::nullopt;
    return std::make_pair(*asset, *sums);
}

std::optional<std::string> sha256sums_entry(const std::string& sums_text,
                                            const std::string& filename) {
    if (!safe_asset_name(filename)) return std::nullopt;
    std::optional<std::string> found;
    for (const std::string& line : split_lines(sums_text)) {
        if (line.empty()) continue;
        // "<hash>  <name>" or "<hash> *<name>" (sha256sum output).
        if (line.size() < 67) continue;
        std::string name = line.substr(66);
        if (name != filename) continue;
        if (found) return std::nullopt;  // duplicate entry: ambiguous
        if (line[64] != ' ' || (line[65] != ' ' && line[65] != '*'))
            return std::nullopt;
        std::string hash = to_lower(line.substr(0, 64));
        bool hex = std::all_of(hash.begin(), hash.end(), [](char c) {
            return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
        });
        if (!hex) return std::nullopt;
        found = hash;
    }
    return found;
}

bool verify_sha256sums_entry(const std::vector<uint8_t>& bytes,
                             const std::string& sums_text,
                             const std::string& filename) {
    auto expected = sha256sums_entry(sums_text, filename);
    if (!expected) return false;
    return sha256_hex(bytes) == *expected;
}

// ---------------------------------------------------------------------------
// Updater
// ---------------------------------------------------------------------------

Updater::Updater(Ydl& ydl, Downloader downloader, std::optional<std::string> target,
                 UpdaterConfig config)
    : ydl_(ydl), downloader_(std::move(downloader)), config_(std::move(config)) {
    // (target or self._channel).rpartition('@')
    std::string src = target.has_value() ? *target : config_.version.channel;
    Partition parts = rpartition(src, '@');
    requested_channel_ = parts.before;
    bool sep = parts.found;
    std::optional<std::string> requested_tag;
    if (parts.after.empty()) {
        requested_tag = std::nullopt;
    } else {
        requested_tag = parts.after;
    }
    // Check if requested_tag is actually the requested repo/channel
    if (!sep && requested_tag.has_value() &&
        (requested_tag->find('/') != std::string::npos ||
         config_.sources.count(*requested_tag) != 0)) {
        requested_channel_ = *requested_tag;
        requested_tag = std::nullopt;
    } else if (requested_channel_.empty()) {
        // User did not specify a channel, so we are requesting the default
        Partition def = partition(config_.version.channel, '@');
        requested_channel_ = def.before;
    }

    // --update should not be treated as an exact tag request even if
    // CHANNEL has a @tag
    exact_ = target.has_value() && *target != config_.version.channel;
    if (!requested_tag.has_value() || requested_tag->empty()) {
        requested_tag_ = "latest";
        exact_ = false;
    } else {
        requested_tag_ = *requested_tag;
    }

    if (requested_channel_.find('/') != std::string::npos) {
        // requested_channel is actually a repository
        requested_repo_ = requested_channel_;
        if (requested_channel_.rfind("yt-dlp/", 0) != 0 &&
            *requested_repo_ != config_.version.origin) {
            ydl_.report_warning("You are switching to an unofficial executable from " +
                                *requested_repo_ + ". Run at your own risk");
            block_restart("Automatically restarting into custom builds is disabled for security reasons");
        }
    } else {
        // Check if requested_channel resolves to a known repository
        auto it = config_.sources.find(requested_channel_);
        if (it != config_.sources.end()) {
            requested_repo_ = it->second;
        } else {
            requested_repo_ = std::nullopt;
            // Python lists the channels in UPDATE_SOURCES order
            // (stable, nightly, master); a std::map would sort them.
            std::string valid;
            auto add_channel = [&](const std::string& name) {
                if (config_.sources.count(name) == 0) return;
                if (!valid.empty()) valid += ", ";
                valid += name;
            };
            add_channel("stable");
            add_channel("nightly");
            add_channel("master");
            for (const auto& kv : config_.sources) {
                if (kv.first != "stable" && kv.first != "nightly" &&
                    kv.first != "master") {
                    if (!valid.empty()) valid += ", ";
                    valid += kv.first;
                }
            }
            report_error("Invalid update channel '" + requested_channel_ +
                             "' requested. Valid channels are " + valid,
                         true);
        }
    }

    identifier_ = detect_variant() + " " + system_identifier();
}

std::string Updater::detect_variant() const {
    if (config_.version.variant.has_value()) return *config_.version.variant;
    if (config_.variant_override.has_value()) return *config_.variant_override;
    return variant_and_executable_path().first;
}

std::pair<std::string, std::string> Updater::variant_and_executable_path() const {
    std::string path = !config_.executable_path.empty()
                           ? config_.executable_path
                           : auto_exe_path(config_);
    // No sys.frozen / zipimporter in C++: unknown unless a variant was
    // injected (via VARIANT or variant_override, handled in
    // detect_variant()).
    if (config_.version.variant.has_value()) return {*config_.version.variant, path};
    if (config_.variant_override.has_value()) return {*config_.variant_override, path};
    return {"unknown", path};
}

std::optional<std::string> Updater::current_git_head() const {
    if (detect_variant() != "source") return std::nullopt;
#ifndef _WIN32
    std::string dir = variant_and_executable_path().second;
    size_t slash = dir.rfind('/');
    std::string cwd = (slash == std::string::npos) ? "." : dir.substr(0, slash);
    if (cwd.empty()) cwd = "/";
    // Direct exec, no shell: the directory (which may contain shell
    // metacharacters) is a single argv entry via git -C, never
    // interpolated into a command line (previously popen + quoting).
    ProcessOptions probe_opts;
    probe_opts.max_output_bytes = 64 * 1024;
    probe_opts.max_stderr_bytes = 64 * 1024;
    probe_opts.timeout = std::chrono::seconds(30);
    ProcessResult r = run_process(
        {"git", "-C", cwd, "rev-parse", "--short", "HEAD"}, probe_opts);
    if (r.returncode != 0) return std::nullopt;
    std::string head = trim_copy(r.stdout_text);
    if (head.empty()) return std::nullopt;
    for (char c : head) {
        if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) return std::nullopt;
    }
    return head;
#else
    return std::nullopt;
#endif
}

std::optional<std::string> Updater::is_non_updateable() const {
    return non_updateable_reason(detect_variant(), config_.version.update_hint,
                                 config_.version.variant.has_value());
}

std::optional<std::string> Updater::binary_name() const {
    return binary_name_for_variant(detect_variant());
}

std::optional<std::string> Updater::outdated_warning() const {
    return ytdlp::outdated_warning(config_.version, is_non_updateable());
}

std::string Updater::filename() const {
    std::string path = variant_and_executable_path().second;
#ifndef _WIN32
    char buf[PATH_MAX];
    if (::realpath(path.c_str(), buf) != nullptr) return std::string(buf);
#endif
    return path;
}

void Updater::report_error(const std::string& msg, bool expected) {
    if (ydl_.report_error) ydl_.report_error(msg, expected);
    if (ydl_.download_retcode) *ydl_.download_retcode = 100;
}

bool Updater::report_permission_error(const std::string& file) {
    report_error("Insufficient permissions to write to " + file, true);
    return false;
}

bool Updater::report_network_error(const std::string& action, const std::string& delim,
                                   const std::optional<std::string>& tag) {
    std::string t = tag.has_value() ? *tag : requested_tag_;
    std::string path = (t == "latest") ? t : ("tag/" + t);
    report_error("Unable to " + action + delim + " visit  https://github.com/" +
                     requested_repo_.value_or("") + "/releases/" + path,
                 true);
    return false;
}

std::vector<uint8_t> Updater::download_asset(const std::string& name,
                                             std::optional<std::string> tag) {
    if (!tag.has_value()) tag = requested_tag_;
    std::string path = (*tag == "latest") ? "latest/download" : ("download/" + *tag);
    std::string url = "https://github.com/" + requested_repo_.value_or("") + "/releases/" +
                      path + "/" + name;
    if (ydl_.write_debug) ydl_.write_debug("Downloading " + name + " from " + url);
    std::vector<uint8_t> data = downloader_(url, {});
    // GitHub may send an error webpage response with HTTP status 200.
    size_t prefix_len = std::min<size_t>(512, data.size());
    std::string prefix(bytes_to_string(
        std::vector<uint8_t>(data.begin(), data.begin() + static_cast<std::ptrdiff_t>(prefix_len))));
    if (prefix.find("<!DOCTYPE html>") != std::string::npos)
        throw GitHubError("got error webpage instead of release asset");
    return data;
}

Updater::ApiInfo Updater::call_api(const std::string& tag) {
    std::string suffix = (tag == "latest") ? tag : ("tags/" + tag);
    std::string url = "https://api.github.com/repos/" + requested_repo_.value_or("") +
                      "/releases/" + suffix;
    if (ydl_.write_debug) ydl_.write_debug("Fetching release info: " + url);
    std::map<std::string, std::string> headers = {
        {"Accept", "application/vnd.github+json"},
        {"User-Agent", "yt-dlp"},
        {"X-GitHub-Api-Version", "2026-03-10"},
    };
    std::vector<uint8_t> body = downloader_(url, headers);
    std::string json = bytes_to_string(body);
    ApiInfo info;
    info.tag_name = extract_json_string_field(json, "tag_name");
    info.target_commitish = extract_json_string_field(json, "target_commitish");
    info.name = extract_json_string_field(json, "name");
    info.body = extract_json_string_field(json, "body");
    return info;
}

std::pair<std::optional<std::string>, std::optional<std::string>> Updater::get_version_info(
    const std::string& tag) {
    if (is_version_string(tag)) return {tag, std::nullopt};

    ApiInfo api = call_api(tag);

    std::optional<std::string> requested_version;
    if (tag == "latest") {
        requested_version = api.tag_name;
    } else {
        requested_version = version_from_name(api.name.value_or(""));
    }

    std::optional<std::string> target_commitish;
    if (api.target_commitish.has_value() && is_hex40(*api.target_commitish)) {
        target_commitish = api.target_commitish;
    } else {
        target_commitish = commit_from_body(api.body.value_or(""));
    }

    if (!requested_version.has_value() && !target_commitish.has_value()) {
        report_error("One of either version or commit hash must be available on the release",
                     true);
    }
    return {requested_version, target_commitish};
}

std::optional<std::string> Updater::download_update_spec(
    const std::vector<std::optional<std::string>>& source_tags) {
    for (const auto& tag : source_tags) {
        try {
            std::vector<uint8_t> data = download_asset("_update_spec", tag);
            return bytes_to_string(data);
        } catch (const std::exception& error) {
            const auto* http = dynamic_cast<const HttpError*>(&error);
            if (http != nullptr && http->status() == 404) continue;
            report_network_error(std::string("fetch update spec: ") + error.what());
            return std::nullopt;
        }
    }
    report_error("The requested tag " + requested_tag_ + " does not exist for " +
                     requested_repo_.value_or(""),
                 true);
    return std::nullopt;
}

std::optional<std::string> Updater::process_update_spec(const std::string& lockfile,
                                                        const std::string& resolved_tag) {
    std::vector<std::string> lines = split_lines(lockfile);
    bool is_version2 = false;
    for (const auto& line : lines) {
        if (starts_with(line, "lockV2 ")) { is_version2 = true; break; }
    }
    std::string repo = requested_repo_.value_or("");

    for (const auto& line : lines) {
        std::string tag, pattern;
        if (is_version2) {
            std::string prefix = "lockV2 " + repo + " ";
            if (!starts_with(line, prefix)) continue;
            std::string rest = line.substr(prefix.size());
            size_t sp = rest.find(' ');
            if (sp == std::string::npos) continue;  // malformed (Python: ValueError)
            tag = rest.substr(0, sp);
            pattern = rest.substr(sp + 1);
        } else {
            if (!starts_with(line, "lock ")) continue;
            std::string rest = line.substr(5);
            size_t sp = rest.find(' ');
            if (sp == std::string::npos) continue;  // malformed (Python: ValueError)
            tag = rest.substr(0, sp);
            pattern = rest.substr(sp + 1);
        }

        // re.match(pattern, identifier): anchored at the start, not full.
        // (An invalid pattern raises, as re.error does in Python.)
        std::regex re(pattern);
        std::smatch m;
        bool matches = std::regex_search(identifier_, m, re,
                                         std::regex_constants::match_continuous);
        if (!matches) continue;

        if (is_version_string(tag)) {
            if (!exact_) {
                // A remote lock spec must never downgrade a
                // non-exact update below the running version.
                if (!version_compare(tag, current_version())) return std::nullopt;
                return tag;
            }
            if (version_compare(tag, resolved_tag)) return resolved_tag;
        } else if (tag != resolved_tag) {
            continue;
        }

        report_error("yt-dlp cannot be updated to " + resolved_tag +
                         " since you are on an older Python version "
                         "or your operating system is not compatible with the requested build",
                     true);
        return std::nullopt;
    }
    return resolved_tag;
}

bool Updater::version_compare(const std::string& a, const std::string& b) const {
    // Free-function semantics; kept as a method because Python has it on
    // the Updater (it uses no instance state besides the docstring caveat).
    if (is_version_string(a + "." + b)) {
        std::vector<long long> ta = version_tuple(a);
        std::vector<long long> tb = version_tuple(b);
        return ta >= tb;  // lexicographic; shorter-is-smaller on a prefix
    }
    return a == b;
}

std::optional<UpdateInfo> Updater::query_update(bool output) {
    if (!requested_repo_.has_value()) {
        report_error("No target repository could be determined from input");
        return std::nullopt;
    }

    std::optional<std::string> requested_version;
    std::optional<std::string> target_commitish;
    try {
        auto info = get_version_info(requested_tag_);
        requested_version = info.first;
        target_commitish = info.second;
    } catch (const std::exception& e) {
        report_network_error(std::string("obtain version info (") + e.what() + ")",
                             "; Please try again later or");
        return std::nullopt;
    }

    bool has_update = false;
    if (exact_ && config_.version.origin != *requested_repo_) {
        has_update = true;
    } else if (requested_version.has_value()) {
        if (exact_) {
            has_update = current_version() != *requested_version;
        } else {
            has_update = !version_compare(current_version(), *requested_version);
        }
    } else if (target_commitish.has_value()) {
        has_update = *target_commitish != current_commit();
    } else {
        has_update = false;
    }

    // Python: resolved_tag is None when tag == 'latest' and there is no
    // requested_version; here it falls back to the requested tag.
    std::string resolved_tag = (requested_tag_ == "latest" && requested_version.has_value())
                                   ? *requested_version
                                   : requested_tag_;
    Partition channel_parts = partition(config_.version.channel, '@');
    std::string channel_tag = channel_parts.after.empty() ? current_version() : channel_parts.after;
    std::string current_label =
        make_label(config_.version.origin, channel_tag, current_version());
    std::string requested_label = make_label(*requested_repo_, resolved_tag, requested_version);
    std::string latest_or_requested =
        (requested_tag_ == "latest" ? "Latest" : "Requested") + std::string(" version: ") +
        requested_label;
    if (!has_update) {
        if (output && ydl_.to_screen) {
            ydl_.to_screen(latest_or_requested + "\nyt-dlp is up to date (" + current_label +
                           ")");
        }
        return std::nullopt;
    }

    std::vector<std::optional<std::string>> spec_tags;
    if (requested_version.has_value()) {
        spec_tags = {std::optional<std::string>("latest"), std::nullopt};
    } else {
        spec_tags = {std::nullopt};
    }
    std::optional<std::string> update_spec = download_update_spec(spec_tags);
    if (!update_spec.has_value()) return std::nullopt;

    std::optional<std::string> result_tag = process_update_spec(*update_spec, resolved_tag);
    if (!result_tag.has_value() || *result_tag == current_version()) return std::nullopt;

    std::optional<std::string> result_version;
    if (*result_tag == resolved_tag) {
        result_version = requested_version;
    } else if (is_version_string(*result_tag)) {
        result_version = *result_tag;
    } else {
        result_version = std::nullopt;
    }

    std::optional<std::string> checksum;
    if (!is_non_updateable().has_value()) {
        try {
            std::vector<uint8_t> hashes = download_asset("SHA2-256SUMS", *result_tag);
            std::string binary = binary_name().value_or("");
            for (const auto& ln : split_lines(bytes_to_string(hashes))) {
                std::istringstream iss(ln);
                std::string first, file;
                if (!(iss >> first >> file)) continue;
                // Exact asset-name match only: a suffix match lets
                // e.g. "evil-yt-dlp_linux" shadow "yt-dlp_linux".
                if (binary.empty() || (file != binary && file != "*" + binary))
                    continue;
                std::string lower = to_lower(first);
                bool hex64 = lower.size() == 64 &&
                             std::all_of(lower.begin(), lower.end(), [](char c) {
                                 return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
                             });
                if (hex64) checksum = lower;
                break;
            }
            if (!checksum.has_value() && ydl_.report_warning) {
                ydl_.report_warning(
                    "The hash could not be found in the checksum file, skipping verification");
            }
        } catch (const std::exception& error) {
            const auto* http = dynamic_cast<const HttpError*>(&error);
            if (http != nullptr && http->status() == 404) {
                if (ydl_.report_warning) {
                    ydl_.report_warning(
                        "No hash information found for the release, skipping verification");
                }
            } else {
                report_network_error(std::string("fetch checksums: ") + error.what());
                return std::nullopt;
            }
        }
    }

    if (output && ydl_.to_screen) {
        std::string update_label = make_label(*requested_repo_, *result_tag, result_version);
        ydl_.to_screen("Current version: " + current_label + "\n" + latest_or_requested +
                       (update_label != requested_label ? "\nUpgradable to: " + update_label
                                                        : ""));
    }

    UpdateInfo info;
    info.tag = *result_tag;
    info.version = result_version;
    info.requested_version = requested_version;
    info.commit = (*result_tag == resolved_tag) ? target_commitish : std::nullopt;
    info.binary_name = binary_name();
    info.checksum = checksum;
    return info;
}

bool Updater::update() {
    return update(query_update(true));
}

bool Updater::update(const std::optional<UpdateInfo>& update_info) {
    if (!update_info.has_value()) return false;
    UpdateInfo info = *update_info;

    std::optional<std::string> err = is_non_updateable();
    if (err.has_value()) {
        report_error(*err, true);
        return false;
    }

    // Fail closed before touching the filesystem or network:
    // never install an unverified binary, and never trust a
    // caller-supplied asset name over this variant's own.
    if (!info.checksum.has_value() || info.checksum->empty()) {
        report_error("No checksum available for the requested update; refusing to install an unverified executable", true);
        return false;
    }
    if (info.binary_name != binary_name()) {
        report_error("Update asset does not match this executable variant", true);
        return false;
    }

    std::string fname = filename();
    {
        // Rollback recovery: a previous update that died between
        // "rename fname -> fname.old" and "rename fname.new -> fname"
        // (or whose rollback rename failed) leaves no fname but a
        // good fname.old. Restore it instead of deleting it below
        // and bricking the install. (On Windows this also covers a
        // .old left behind because the running exe was locked.)
        std::error_code rec_ec;
        std::string old_candidate = fname + ".old";
        if (!fs::exists(fname, rec_ec) && fs::exists(old_candidate, rec_ec)) {
            fs::rename(old_candidate, fname, rec_ec);
        }
    }
    try {
        if (ydl_.to_screen) ydl_.to_screen("Current Build Hash: " + sha256_file(fname));
    } catch (const std::exception&) {
        // Python raises here (FileNotFoundError); report as a permission
        // error and fail instead of crashing.
        return report_permission_error(fname.empty() ? variant_and_executable_path().second : fname);
    }

    std::string update_label = make_label(*requested_repo_, info.tag, info.version);
    if (ydl_.to_screen) ydl_.to_screen("Updating to " + update_label + " ...");

    std::string directory = fs::path(fname).parent_path().string();
    if (directory.empty()) directory = ".";
#ifndef _WIN32
    if (::access(fname.c_str(), W_OK) != 0) return report_permission_error(fname);
    if (::access(directory.c_str(), W_OK) != 0) return report_permission_error(directory);
#endif

    std::string new_filename = fname + ".new";
    std::string old_filename = fname + ".old";
    if (detect_variant() == "zip") {  // Can be replaced in-place
        new_filename = fname;
        old_filename = "";
    }

    std::error_code ec;
    // Stale .old cleanup: fname exists and hashed OK above, so .old
    // can only be a leftover from a previous successful update
    // (notably Windows, where the running exe's .old cannot be
    // deleted until it exits; by the next update it can). Best
    // effort here; removal is retried, fatally, just before the
    // rename that needs the name free.
    if (!old_filename.empty() && fs::exists(old_filename, ec)) {
        std::error_code rm_ec;
        fs::remove(old_filename, rm_ec);
    }

    std::vector<uint8_t> newcontent;
    try {
        newcontent = download_asset(info.binary_name.value_or(""), info.tag);
    } catch (const std::exception& e) {
        const auto* http = dynamic_cast<const HttpError*>(&e);
        if (http != nullptr && http->status() == 404) {
            report_error("The requested tag " + *requested_repo_ + "@" + info.tag +
                             " does not exist",
                         true);
            return false;
        }
        report_network_error(std::string("fetch updates: ") + e.what(), ";", info.tag);
        return false;
    }

    if (sha256_hex(newcontent) != to_lower(*info.checksum)) {
        report_network_error("verify the new executable", ";", info.tag);
        return false;
    }

    // Write the new binary. fname.new is a predictable path in the
    // exe directory: unlink any stale/symlinked entry first, then
    // create with O_EXCL|O_NOFOLLOW so a planted symlink cannot
    // redirect the write. (zip variant replaces in place; fname is
    // already realpath-resolved.) Partial writes are cleaned up.
    auto remove_new = [&]() {
        if (new_filename != fname) {
            std::error_code rm_ec;
            fs::remove(new_filename, rm_ec);
        }
    };
#ifndef _WIN32
    if (new_filename != fname) {
        std::error_code rm_ec;
        fs::remove(new_filename, rm_ec);  // stale .new or planted symlink
        int fd = ::open(new_filename.c_str(),
                        O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0600);
        if (fd < 0) return report_permission_error(new_filename);
        size_t off = 0;
        bool ok = true;
        while (off < newcontent.size()) {
            ssize_t k = ::write(fd, newcontent.data() + off, newcontent.size() - off);
            if (k > 0) {
                off += static_cast<size_t>(k);
            } else if (k < 0 && errno == EINTR) {
                continue;
            } else {
                ok = false;
                break;
            }
        }
        if (ok && ::fsync(fd) != 0) ok = false;  // durable before rename
        if (::close(fd) != 0) ok = false;
        if (!ok) {
            remove_new();
            return report_permission_error(new_filename);
        }
    } else
#endif
    {
        std::error_code rm_ec;
        if (new_filename != fname) fs::remove(new_filename, rm_ec);
        std::ofstream out(new_filename, std::ios::binary | std::ios::trunc);
        if (!out) return report_permission_error(new_filename);
        out.write(reinterpret_cast<const char*>(newcontent.data()),
                  static_cast<std::streamsize>(newcontent.size()));
        out.flush();
        if (!out) {
            out.close();
            remove_new();
            return report_permission_error(new_filename);
        }
    }

    [[maybe_unused]] unsigned long mask = 0755;
    if (!old_filename.empty()) {
#ifndef _WIN32
        struct stat st {};
        if (::stat(fname.c_str(), &st) == 0) mask = static_cast<unsigned long>(st.st_mode);
        // Set the mode on .new BEFORE it becomes fname, so the
        // installed binary never sits non-executable and a chmod
        // failure leaves the old version fully intact.
        if (::chmod(new_filename.c_str(), static_cast<mode_t>(mask)) != 0) {
            report_error("Unable to set permissions. Run: sudo chmod a+rx " +
                         shell_quote_argv({fname}));
            remove_new();
            return false;
        }
#endif
        // The .old name must be free (Windows rename will not
        // replace an existing destination).
        if (fs::exists(old_filename, ec)) {
            fs::remove(old_filename, ec);
            if (ec) {
                report_error("Unable to remove the old version");
                remove_new();
                return false;
            }
        }
        fs::rename(fname, old_filename, ec);
        if (ec) {
            report_error("Unable to move current version");
            remove_new();
            return false;
        }
        fs::rename(new_filename, fname, ec);
        if (ec) {
            report_error("Unable to overwrite current version");
            // Roll back: restore the previous binary.
            std::error_code ec2;
            fs::rename(old_filename, fname, ec2);
            remove_new();
            return false;
        }
    }

    std::string variant = detect_variant();
    if (!old_filename.empty()) {
        // Remove .old now that the new binary is in place. On
        // Windows this fails while the old exe is still running
        // (locked); that is not fatal -- the stale .old is cleaned
        // up at the start of the next update() (see above), which
        // replaces Python's atexit ping+del helper.
        std::error_code rm_ec;
        fs::remove(old_filename, rm_ec);
        if (rm_ec && variant.rfind("win", 0) != 0 && ydl_.report_warning) {
            ydl_.report_warning("Unable to remove the old version (" + old_filename +
                                "); it will be cleaned up on the next update");
        }
    }

    if (ydl_.to_screen) ydl_.to_screen("Updated yt-dlp to " + update_label);
    return true;
}

int Updater::restart() {
    if (restart_blocked_) {
        report_error(restart_block_msg_ + ". Restart yt-dlp to use the updated version", true);
        return ydl_.download_retcode != nullptr ? *ydl_.download_retcode : 100;
    }
    if (config_.argv.empty()) {
        throw std::runtime_error("Unable to determine argv");
    }
    if (ydl_.write_debug) ydl_.write_debug("Restarting: " + shell_quote_argv(config_.argv));
    // Direct exec of the argv list (Python: Popen(argv)), never a
    // shell: argv entries containing spaces/metacharacters stay
    // single arguments. shell_quote_argv above is display-only.
    ProcessOptions opts;
    opts.capture_stdout = false;
    opts.capture_stderr = false;
    opts.inherit_stdin = true;
    opts.timeout = std::chrono::milliseconds(0);  // the restarted
    // yt-dlp itself; it decides when it is done
    ProcessResult r = run_process(config_.argv, opts);
    if (r.term_signal != 0) return -r.term_signal;  // Python: -signal
    return r.returncode;  // exit code, or -1 when it could not start
}

void Updater::block_restart(const std::string& msg) {
    restart_blocked_ = true;
    restart_block_msg_ = msg;
}

bool run_update(Ydl& ydl, Downloader downloader, UpdaterConfig config) {
    Updater updater(ydl, std::move(downloader), std::nullopt, std::move(config));
    return updater.update();
}

}  // namespace ytdlp
