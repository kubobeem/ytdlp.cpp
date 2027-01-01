// Port of yt_dlp/cache.py (91 lines). See the header for the
// deliberate differences from Python.
#include "cache.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <fcntl.h>
#include <filesystem>
#include <fstream>
#include <random>
#include <stdexcept>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#include <pwd.h>
#include <vector>

namespace ytdlp {
namespace {

// ---------- expand_path ----------

std::string expanduser_posix(const std::string& path) {
    if (path.empty() || path[0] != '~') return path;
    size_t slash = path.find('/');
    std::string user = slash == std::string::npos ? path.substr(1) : path.substr(1, slash - 1);
    std::string rest = slash == std::string::npos ? "" : path.substr(slash);
    std::string home;
    if (user.empty()) {
        const char* h = std::getenv("HOME");
        if (h && *h) {
            home = h;
        } else {
            struct passwd* pw = getpwuid(getuid());
            if (pw) home = pw->pw_dir;
        }
    } else {
        struct passwd* pw = getpwnam(user.c_str());
        if (pw) home = pw->pw_dir;
    }
    if (home.empty()) return path;  // unknown user: unchanged (like Python)
    return home + rest;
}

bool is_var_char(char c) {
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

std::string expandvars_posix(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (s[i] != '$') {
            out += s[i++];
            continue;
        }
        if (i + 1 < s.size() && s[i + 1] == '{') {
            size_t close = s.find('}', i + 2);
            if (close == std::string::npos) {
                out += s[i++];
                continue;
            }
            std::string name = s.substr(i + 2, close - (i + 2));
            const char* val = name.empty() ? nullptr : std::getenv(name.c_str());
            if (val) {
                out += val;
            } else {
                out += s.substr(i, close - i + 1);
            }
            i = close + 1;
            continue;
        }
        if (i + 1 < s.size() && is_var_char(s[i + 1])) {
            size_t j = i + 1;
            while (j < s.size() && is_var_char(s[j])) ++j;
            std::string name = s.substr(i + 1, j - (i + 1));
            const char* val = std::getenv(name.c_str());
            if (val) {
                out += val;
            } else {
                out += s.substr(i, j - i);
            }
            i = j;
            continue;
        }
        out += s[i++];
    }
    return out;
}

// ---------- version_tuple (strict, non-lenient) ----------

std::vector<long long> version_tuple_strict(const std::string& v) {
    std::vector<long long> out;
    size_t start = 0;
    while (true) {
        size_t end = v.find_first_of("-.", start);
        std::string part = v.substr(start, end == std::string::npos ? std::string::npos : end - start);
        // Python int(): strip surrounding whitespace, optional sign, digits.
        size_t b = part.find_first_not_of(" \t\n\r\f\v");
        size_t e = part.find_last_not_of(" \t\n\r\f\v");
        std::string t = b == std::string::npos ? "" : part.substr(b, e - b + 1);
        size_t i = 0;
        if (i < t.size() && (t[i] == '+' || t[i] == '-')) ++i;
        if (i >= t.size()) throw std::invalid_argument("invalid version part: '" + part + "'");
        for (size_t k = i; k < t.size(); ++k) {
            if (!std::isdigit(static_cast<unsigned char>(t[k]))) {
                throw std::invalid_argument("invalid version part: '" + part + "'");
            }
        }
        try {
            out.push_back(std::stoll(t));
        } catch (const std::out_of_range&) {
            // A version component with too many digits (corrupt cache
            // file / bogus min_ver) must take load()'s warning path,
            // which only catches invalid_argument; stoll's
            // out_of_range would otherwise escape load().
            throw std::invalid_argument("version part out of range: '" + part + "'");
        }
        if (end == std::string::npos) break;
        start = end + 1;
    }
    return out;
}

// Lexicographic compare; shorter is smaller when it is a prefix.
int version_compare(const std::vector<long long>& a, const std::vector<long long>& b) {
    size_t n = std::min(a.size(), b.size());
    for (size_t i = 0; i < n; ++i) {
        if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
    }
    if (a.size() == b.size()) return 0;
    return a.size() < b.size() ? -1 : 1;
}

// ---------- minimal JSON ----------

void skip_ws(const std::string& s, size_t& i) {
    while (i < s.size() && (s[i] == ' ' || s[i] == '\t' || s[i] == '\n' || s[i] == '\r')) ++i;
}

std::string parse_json_string(const std::string& s, size_t& i) {
    // Assumes s[i] == '"'. Returns the unescaped string.
    if (i >= s.size() || s[i] != '"') throw std::invalid_argument("expected JSON string");
    ++i;
    std::string out;
    while (i < s.size()) {
        char c = s[i];
        if (c == '"') {
            ++i;
            return out;
        }
        if (c == '\\') {
            ++i;
            if (i >= s.size()) break;
            char e = s[i];
            switch (e) {
                case '"': out += '"'; ++i; break;
                case '\\': out += '\\'; ++i; break;
                case '/': out += '/'; ++i; break;
                case 'b': out += '\b'; ++i; break;
                case 'f': out += '\f'; ++i; break;
                case 'n': out += '\n'; ++i; break;
                case 'r': out += '\r'; ++i; break;
                case 't': out += '\t'; ++i; break;
                case 'u': {
                    if (i + 4 >= s.size()) throw std::invalid_argument("bad \\u escape");
                    auto hex = [&](size_t pos) -> uint32_t {
                        uint32_t v = 0;
                        for (size_t k = 0; k < 4; ++k) {
                            char h = s[pos + k];
                            v <<= 4;
                            if (h >= '0' && h <= '9') v |= static_cast<uint32_t>(h - '0');
                            else if (h >= 'a' && h <= 'f') v |= static_cast<uint32_t>(h - 'a' + 10);
                            else if (h >= 'A' && h <= 'F') v |= static_cast<uint32_t>(h - 'A' + 10);
                            else throw std::invalid_argument("bad \\u escape");
                        }
                        return v;
                    };
                    uint32_t cp = hex(i + 1);
                    i += 5;
                    if (cp >= 0xD800 && cp <= 0xDBFF && i + 1 < s.size() && s[i] == '\\' &&
                        s[i + 1] == 'u') {
                        uint32_t lo = hex(i + 2);
                        if (lo >= 0xDC00 && lo <= 0xDFFF) {
                            cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                            i += 6;
                        }
                    }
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
                    break;
                }
                default: throw std::invalid_argument("bad JSON escape");
            }
            continue;
        }
        if (static_cast<unsigned char>(c) < 0x20) throw std::invalid_argument("control char in string");
        out += c;
        ++i;
    }
    throw std::invalid_argument("unterminated JSON string");
}

// Recursion cap for skip_json_value: a corrupt/hostile cache file of
// deeply nested '[' / '{' must not overflow the stack. 128 levels is
// far beyond any real cache payload.
constexpr int kMaxJsonDepth = 128;
void skip_json_value(const std::string& s, size_t& i, int depth = 0);

void skip_json_number(const std::string& s, size_t& i) {
    size_t start = i;
    if (i < s.size() && s[i] == '-') ++i;
    if (i >= s.size() || !std::isdigit(static_cast<unsigned char>(s[i]))) {
        throw std::invalid_argument("bad JSON number");
    }
    if (s[i] == '0') {
        ++i;
    } else {
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
    }
    if (i < s.size() && s[i] == '.') {
        ++i;
        if (i >= s.size() || !std::isdigit(static_cast<unsigned char>(s[i]))) {
            throw std::invalid_argument("bad JSON number");
        }
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
    }
    if (i < s.size() && (s[i] == 'e' || s[i] == 'E')) {
        ++i;
        if (i < s.size() && (s[i] == '+' || s[i] == '-')) ++i;
        if (i >= s.size() || !std::isdigit(static_cast<unsigned char>(s[i]))) {
            throw std::invalid_argument("bad JSON number");
        }
        while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
    }
    (void)start;
}

void skip_json_value(const std::string& s, size_t& i, int depth) {
    if (depth > kMaxJsonDepth) throw std::invalid_argument("JSON nesting too deep");
    skip_ws(s, i);
    if (i >= s.size()) throw std::invalid_argument("unexpected end of JSON");
    char c = s[i];
    if (c == '"') {
        (void)parse_json_string(s, i);
    } else if (c == '{') {
        ++i;
        skip_ws(s, i);
        if (i < s.size() && s[i] == '}') {
            ++i;
            return;
        }
        while (true) {
            skip_ws(s, i);
            (void)parse_json_string(s, i);
            skip_ws(s, i);
            if (i >= s.size() || s[i] != ':') throw std::invalid_argument("expected ':' in object");
            ++i;
            skip_json_value(s, i, depth + 1);
            skip_ws(s, i);
            if (i < s.size() && s[i] == ',') {
                ++i;
                continue;
            }
            if (i < s.size() && s[i] == '}') {
                ++i;
                return;
            }
            throw std::invalid_argument("expected ',' or '}' in object");
        }
    } else if (c == '[') {
        ++i;
        skip_ws(s, i);
        if (i < s.size() && s[i] == ']') {
            ++i;
            return;
        }
        while (true) {
            skip_json_value(s, i, depth + 1);
            skip_ws(s, i);
            if (i < s.size() && s[i] == ',') {
                ++i;
                continue;
            }
            if (i < s.size() && s[i] == ']') {
                ++i;
                return;
            }
            throw std::invalid_argument("expected ',' or ']' in array");
        }
    } else if (s.compare(i, 4, "true") == 0) {
        i += 4;
    } else if (s.compare(i, 5, "false") == 0) {
        i += 5;
    } else if (s.compare(i, 4, "null") == 0) {
        i += 4;
    } else {
        skip_json_number(s, i);
    }
}

void validate_json(const std::string& s) {
    size_t i = 0;
    skip_json_value(s, i);
    skip_ws(s, i);
    if (i != s.size()) throw std::invalid_argument("trailing data after JSON value");
}

// Find a top-level object member. Returns false when the top level is
// not an object. When found, raw_begin/raw_end span the raw value and
// is_string / string_value describe it when it is a string.
bool find_object_member(const std::string& s, const std::string& key, size_t& raw_begin,
                        size_t& raw_end, bool& is_string, std::string& string_value) {
    size_t i = 0;
    skip_ws(s, i);
    if (i >= s.size() || s[i] != '{') return false;
    ++i;
    skip_ws(s, i);
    if (i < s.size() && s[i] == '}') return false;
    while (true) {
        skip_ws(s, i);
        std::string name = parse_json_string(s, i);
        skip_ws(s, i);
        if (i >= s.size() || s[i] != ':') throw std::invalid_argument("expected ':' in object");
        ++i;
        skip_ws(s, i);
        size_t vb = i;
        if (name == key) {
            is_string = (i < s.size() && s[i] == '"');
            if (is_string) string_value = parse_json_string(s, i);
            else skip_json_value(s, i);
            raw_begin = vb;
            raw_end = i;
            return true;
        }
        skip_json_value(s, i);
        skip_ws(s, i);
        if (i < s.size() && s[i] == ',') {
            ++i;
            continue;
        }
        return false;
    }
}

// url-quote with safe='' (urllib.parse.quote(key, safe='')), then
// replace '%' with ','.
std::string quote_key(const std::string& key) {
    static const char* kHex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : key) {
        bool safe = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-' || c == '~';
        if (safe) {
            out += static_cast<char>(c);
        } else {
            out += '%';
            out += kHex[c >> 4];
            out += kHex[c & 0xF];
        }
    }
    for (char& c : out) {
        if (c == '%') c = ',';
    }
    return out;
}

bool valid_section(const std::string& section) {
    if (section.empty()) return false;
    // "." and ".." pass the character whitelist below but are path
    // traversal: section=".." would write one level above the cache
    // root. ("..."/"..foo" are ordinary names and stay valid.)
    if (section == "." || section == "..") return false;
    for (unsigned char c : section) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-' || c >= 0x80;
        if (!ok) return false;
    }
    return true;
}

#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif

std::string read_file(const std::string& path) {
    // O_NOFOLLOW: a cache entry swapped for a symlink must
    // not make load() read (and trust) an outside file.
    // Size cap: a planted huge entry must not OOM the load
    // path (legit entries are JSON metadata, far below).
    constexpr size_t kMaxCacheBytes = 256u << 20;
    int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) throw std::runtime_error("cannot open file: " + path);
    std::string out;
    char buf[65536];
    for (;;) {
        ssize_t n = ::read(fd, buf, sizeof buf);
        if (n < 0) {
            if (errno == EINTR) continue;
            ::close(fd);
            throw std::runtime_error("cannot read file: " + path);
        }
        if (n == 0) break;
        if (out.size() + static_cast<size_t>(n) > kMaxCacheBytes) {
            ::close(fd);
            throw std::runtime_error("cache file too large: " + path);
        }
        out.append(buf, static_cast<size_t>(n));
    }
    ::close(fd);
    return out;
}

// Atomic JSON write: uniquely named temp file in the same dir + rename.
// The temp file is created with O_CREAT|O_EXCL|O_NOFOLLOW so a
// pre-planted file/symlink at a predictable name (the old name was
// "<file>.<pid>.tmp") is never followed or truncated; on collision a
// fresh random name is tried. Mode 0666 is passed to open() and the
// kernel applies the process umask, so no umask() call is needed --
// umask() is process-global and thread-unsafe (the old code also
// chmod()ed after close, a symlink race). This keeps the previous
// effective permissions (0666 & ~umask) without either hazard.
void write_json_file_atomic(const std::string& content, const std::string& fn) {
    std::filesystem::path p(fn);
    std::string dir = p.parent_path().string();
    if (dir.empty()) dir = ".";
    static std::atomic<unsigned long long> counter{0};
    std::random_device rd;
    std::string tmp;
    int fd = -1;
    for (int attempt = 0; attempt < 100; ++attempt) {
        unsigned long long uniq =
            (static_cast<unsigned long long>(rd()) << 32) ^ rd() ^
            counter.fetch_add(1, std::memory_order_relaxed);
        tmp = (std::filesystem::path(dir) /
               (p.filename().string() + "." + std::to_string(::getpid()) + "." +
                std::to_string(uniq) + ".tmp"))
                  .string();
        fd = ::open(tmp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC, 0666);
        if (fd >= 0) break;
        if (errno != EEXIST) break;
    }
    if (fd < 0) {
        throw std::runtime_error("cannot create temp file in " + dir + ": " +
                                 std::strerror(errno));
    }
    auto fail = [&](const std::string& what) {
        int e = errno;
        ::close(fd);
        ::unlink(tmp.c_str());
        throw std::runtime_error(what + ": " + std::strerror(e));
    };
    size_t off = 0;
    while (off < content.size()) {
        ssize_t n = ::write(fd, content.data() + off, content.size() - off);
        if (n < 0) {
            if (errno == EINTR) continue;
            fail("cannot write temp file " + tmp);
        }
        if (n == 0) {
            errno = EIO;
            fail("cannot write temp file " + tmp);
        }
        off += static_cast<size_t>(n);
    }
    if (::close(fd) != 0) {
        int e = errno;
        ::unlink(tmp.c_str());
        throw std::runtime_error("cannot close temp file " + tmp + ": " + std::strerror(e));
    }
    // rename() replaces the destination itself, never a symlink target.
    if (::rename(tmp.c_str(), fn.c_str()) != 0) {
        int e = errno;
        ::unlink(tmp.c_str());
        throw std::runtime_error("cannot rename temp file to " + fn + ": " + std::strerror(e));
    }
}

#if !defined(_WIN32)
// fd-relative recursive deletion for Cache::remove(): every step
// is openat()/unlinkat() relative to an already-open directory
// fd, with O_NOFOLLOW on each directory open, so swapping a path
// component for a symlink after the safety checks cannot redirect
// the deletion outside the validated tree (the old remove_all()
// re-walked the path by name). A symlink entry is unlinked itself,
// never followed. Returns false with errno in *err_out on failure;
// ENOENT means the entry vanished concurrently (not an error for
// the caller at the root).
bool remove_tree_at(int parent_fd, const std::string& name, int depth, int* err_out,
                    dev_t root_dev = 0) {
    if (depth > 512) {
        *err_out = ENAMETOOLONG;
        return false;
    }
    int fd = ::openat(parent_fd, name.c_str(),
                      O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) {
        if (depth > 0 && (errno == ELOOP || errno == ENOTDIR)) {
            // Symlink or plain file: unlink the entry itself. The
            // root (depth 0) was validated as a real directory, so
            // a symlink/file there means it was swapped after the
            // check: refuse instead of deleting anything.
            if (::unlinkat(parent_fd, name.c_str(), 0) == 0) return true;
        }
        *err_out = errno;
        return false;
    }
    {
        // Never cross into a mounted/bind-mounted subtree: its
        // contents are not part of the cache tree the user named,
        // and emptying it before rmdir() fails with EBUSY would
        // widen the deletion beyond the validated root.
        struct stat dst {};
        if (::fstat(fd, &dst) != 0) {
            *err_out = errno;
            ::close(fd);
            return false;
        }
        if (depth == 0) root_dev = dst.st_dev;
        else if (dst.st_dev != root_dev) {
            *err_out = EXDEV;
            ::close(fd);
            return false;
        }
    }
    DIR* dir = ::fdopendir(fd);
    if (!dir) {
        *err_out = errno;
        ::close(fd);
        return false;
    }
    int dir_fd = ::dirfd(dir);
    std::vector<std::string> entries;
    errno = 0;
    while (dirent* e = ::readdir(dir)) {
        std::string n = e->d_name;
        if (n != "." && n != "..") entries.push_back(n);
    }
    if (errno != 0) {
        *err_out = errno;
        ::closedir(dir);
        return false;
    }
    for (const std::string& entry : entries) {
        struct stat st {};
        if (::fstatat(dir_fd, entry.c_str(), &st, AT_SYMLINK_NOFOLLOW) != 0) {
            if (errno == ENOENT) continue;  // vanished concurrently
            *err_out = errno;
            ::closedir(dir);
            return false;
        }
        bool ok;
        if (S_ISDIR(st.st_mode) && st.st_dev != root_dev) {
            *err_out = EXDEV;  // mounted subtree: refuse, see above
            ::closedir(dir);
            return false;
        }
        if (S_ISDIR(st.st_mode)) {
            ok = remove_tree_at(dir_fd, entry, depth + 1, err_out, root_dev);
        } else if (::unlinkat(dir_fd, entry.c_str(), 0) == 0) {
            ok = true;
        } else if (errno == EISDIR) {
            // Swapped for a directory after fstatat: recurse (the
            // O_NOFOLLOW open inside still refuses a symlink).
            ok = remove_tree_at(dir_fd, entry, depth + 1, err_out, root_dev);
        } else if (errno == ENOENT) {
            ok = true;
        } else {
            *err_out = errno;
            ok = false;
        }
        if (!ok) {
            ::closedir(dir);
            return false;
        }
    }
    ::closedir(dir);
    if (::unlinkat(parent_fd, name.c_str(), AT_REMOVEDIR) != 0) {
        if (errno == ENOENT) return true;
        *err_out = errno;
        return false;
    }
    return true;
}

// Remove the validated absolute cache dir by walking its
// components fd-by-fd from "/" (each openat O_NOFOLLOW: the path
// is weakly_canonical, so no legitimate component is a symlink,
// and a swapped-in symlink fails with ELOOP instead of being
// followed). Returns 1 when removed, 0 when it did not exist,
// -1 with errno in *err_out on failure.
int remove_cache_tree(const std::vector<std::string>& comps, int* err_out) {
    int fd = ::open("/", O_RDONLY | O_DIRECTORY | O_CLOEXEC);
    if (fd < 0) {
        *err_out = errno;
        return -1;
    }
    for (size_t i = 0; i + 1 < comps.size(); ++i) {
        int next = ::openat(fd, comps[i].c_str(),
                            O_RDONLY | O_DIRECTORY | O_NOFOLLOW | O_CLOEXEC);
        int e = errno;
        ::close(fd);
        if (next < 0) {
            if (e == ENOENT) return 0;
            *err_out = e;
            return -1;
        }
        fd = next;
    }
    bool ok = remove_tree_at(fd, comps.back(), 0, err_out);
    ::close(fd);
    if (ok) return 1;
    if (*err_out == ENOENT) return 0;
    return -1;
}
#endif  // !_WIN32

// The section directory is an internal name, never a user-chosen
// path: a symlink planted there would redirect store()/load()
// outside the cache root (create_directories + atomic rename
// follow it). Refuse it; a symlinked cache ROOT stays allowed
// (the user named it with --cache-dir, as upstream). The check
// is by name, so a swap after it remains a TOCTOU window for a
// writer who already controls the cache root.
bool section_dir_is_symlink(const std::string& fn) {
    std::error_code ec;
    auto parent = std::filesystem::path(fn).parent_path();
    return !parent.empty() &&
           std::filesystem::is_symlink(
               std::filesystem::symlink_status(parent, ec));
}

}  // namespace

std::string expand_path(const std::string& s) {
    return expandvars_posix(expanduser_posix(s));
}

Cache::Cache(CacheConfig config, CacheCallbacks callbacks)
    : config_(std::move(config)), cb_(std::move(callbacks)) {}

std::string Cache::root_dir() const {
    std::string res;
    if (config_.cache_dir.has_value()) {
        res = *config_.cache_dir;
    } else {
        const char* xdg = std::getenv("XDG_CACHE_HOME");
        std::string cache_root = xdg ? xdg : "~/.cache";
        if (cache_root.empty()) {
            res = "yt-dlp";
        } else if (cache_root.back() == '/') {
            res = cache_root + "yt-dlp";
        } else {
            res = cache_root + "/yt-dlp";
        }
    }
    return expand_path(res);
}

std::string Cache::cache_filename(const std::string& section, const std::string& key,
                                  const std::string& dtype) const {
    if (!valid_section(section)) {
        throw std::invalid_argument("invalid section '" + section + "'");
    }
    // dtype becomes a filename suffix; apply the same whitelist so it
    // cannot smuggle '/' or ".." into the path. (store()/load() only
    // ever pass "json", but cache_filename is public.)
    if (!valid_section(dtype)) {
        throw std::invalid_argument("invalid dtype '" + dtype + "'");
    }
    std::string qkey = quote_key(key);
    return (std::filesystem::path(root_dir()) / section / (qkey + "." + dtype)).string();
}

void Cache::store(const std::string& section, const std::string& key,
                  const std::string& data_json, const std::string& dtype) {
    if (dtype != "json") {
        throw std::invalid_argument("dtype must be 'json'");
    }
    if (!config_.enabled) return;
    std::string fn = cache_filename(section, key, dtype);
    std::string wrapped;
    try {
        validate_json(data_json);  // throws invalid_argument on bad data
        wrapped = "{\"yt-dlp_version\": \"" + std::string(kYtDlpVersion) +
                  "\", \"data\": " + data_json + "}";
        if (section_dir_is_symlink(fn))
            throw std::runtime_error("cache section directory is a symlink");
        std::filesystem::path dir = std::filesystem::path(fn).parent_path();
        std::error_code ec;
        std::filesystem::create_directories(dir, ec);
        if (ec) throw std::runtime_error("cannot create directory " + dir.string() + ": " + ec.message());
        // Refuse a symlinked section dir: create_directories
        // happily follows one, and the atomic write would
        // then land outside the cache root. (The root itself
        // may legitimately be a symlink; the section level
        // we created must not be.)
        {
            std::error_code sec_ec;
            auto lst = std::filesystem::symlink_status(dir, sec_ec);
            if (sec_ec || !std::filesystem::is_directory(lst) ||
                std::filesystem::is_symlink(lst))
                throw std::runtime_error("cache section dir is not a real directory: " + dir.string());
        }
        cb_.write_debug("Saving " + section + "." + key + " to cache");
        write_json_file_atomic(wrapped, fn);
    } catch (const std::exception& e) {
        cb_.report_warning("Writing cache to '" + fn + "' failed: " + e.what());
    }
}

std::optional<std::string> Cache::load(const std::string& section, const std::string& key,
                                       const std::string& dtype,
                                       std::optional<std::string> min_ver) {
    if (dtype != "json") {
        throw std::invalid_argument("dtype must be 'json'");
    }
    if (!config_.enabled) return std::nullopt;
    std::string fn = cache_filename(section, key, dtype);
    if (section_dir_is_symlink(fn)) return std::nullopt;
    std::string content;
    try {
        content = read_file(fn);
    } catch (const std::exception&) {
        return std::nullopt;  // OSError: suppressed, like Python
    }
    cb_.write_debug("Loading " + section + "." + key + " from cache");
    try {
        validate_json(content);  // json.load: malformed JSON -> warning path
        size_t raw_begin = 0, raw_end = 0;
        bool is_string = false;
        std::string version;
        bool has_version = find_object_member(content, "yt-dlp_version", raw_begin, raw_end,
                                              is_string, version);
        if (!has_version) {
            // Backward compatibility: the whole file is the data.
            validate_json(content);
            if (min_ver.has_value() &&
                version_compare(version_tuple_strict("2022.08.19"),
                                version_tuple_strict(*min_ver)) < 0) {
                cb_.write_debug("Discarding old cache from version 2022.08.19 (needs " + *min_ver + ")");
                return std::nullopt;
            }
            return content;
        }
        if (!is_string) {
            // Python: traverse_obj returns the value, version_tuple()
            // then raises TypeError (not caught by load()).
            throw std::runtime_error("yt-dlp_version is not a string");
        }
        if (version.empty()) {
            // Falsy version: same backward-compat path as a missing one.
            validate_json(content);
            if (min_ver.has_value() &&
                version_compare(version_tuple_strict("2022.08.19"),
                                version_tuple_strict(*min_ver)) < 0) {
                cb_.write_debug("Discarding old cache from version 2022.08.19 (needs " + *min_ver + ")");
                return std::nullopt;
            }
            return content;
        }
        if (min_ver.has_value() &&
            version_compare(version_tuple_strict(version), version_tuple_strict(*min_ver)) < 0) {
            cb_.write_debug("Discarding old cache from version " + version + " (needs " + *min_ver + ")");
            return std::nullopt;
        }
        bool data_is_string = false;
        std::string data_string;
        size_t db = 0, de = 0;
        if (!find_object_member(content, "data", db, de, data_is_string, data_string)) {
            throw std::invalid_argument("missing 'data' key");
        }
        (void)data_is_string;
        return content.substr(db, de - db);
    } catch (const std::runtime_error& e) {
        // Python only catches (ValueError, KeyError) here; a
        // std::runtime_error (non-string version) propagates.
        throw;
    } catch (const std::invalid_argument&) {
        struct stat st {};
        std::string size_str;
        if (::stat(fn.c_str(), &st) == 0) {
            size_str = std::to_string(st.st_size);
        } else {
            size_str = std::strerror(errno);
        }
        cb_.report_warning("Cache retrieval from " + fn + " failed (" + size_str + ")");
        return std::nullopt;
    }
}

void Cache::remove() {
    if (!config_.enabled) {
        cb_.to_screen("Cache is disabled (Did you combine --no-cache-dir and --rm-cache-dir?)");
        return;
    }
    std::string cachedir = root_dir();
    // Strict "is this safe to recursively delete" check. The old test
    // (substring "cache"/"tmp" anywhere) accepted "/tmp" itself,
    // "/var/cache", a symlink named *cache* pointing elsewhere, and
    // "$HOME" when the username contains "cache". Now:
    //  - the path is made absolute and lexically normalised, so
    //    "/tmp/../etc" is judged as "/etc";
    //  - "/" , shallow/system dirs, $HOME, ancestors of $HOME and a
    //    bare ".cache" dir are refused;
    //  - some path COMPONENT must contain "cache", or be exactly
    //    "tmp" with a yt-dlp/cache-ish final component (so
    //    "/home/user/tmp_backup" no longer qualifies);
    //  - an existing root that is a symlink or not a directory is
    //    refused rather than followed/deleted.
    // Deletion itself is fd-relative (openat/unlinkat with
    // O_NOFOLLOW per component, see remove_cache_tree), so a
    // component swapped for a symlink between the check and the
    // deletion fails instead of redirecting it. Windows fallback:
    // no openat/unlinkat, so remove_all() by name is used there
    // and that TOCTOU window remains (documented, not hidden).
    namespace fs = std::filesystem;
    std::error_code ec;
    // Refuse a symlinked root before canonicalisation resolves it to
    // its target (which remove_all would then delete). Intermediate
    // symlinks (e.g. /tmp -> /private/tmp) are resolved and judged by
    // their real path instead.
    fs::path lexical = fs::absolute(fs::path(cachedir), ec).lexically_normal();
    if (!ec) {
        auto lst = fs::symlink_status(lexical, ec);
        if (!ec && fs::is_symlink(lst)) {
            throw std::runtime_error("Not removing directory " + cachedir +
                                     " - this does not look like a cache dir");
        }
        ec.clear();
    }
    fs::path abs = fs::weakly_canonical(fs::absolute(fs::path(cachedir), ec), ec);
    auto refuse = [&]() {
        throw std::runtime_error("Not removing directory " + cachedir +
                                 " - this does not look like a cache dir");
    };
    {
        // A root ending in "." or ".." names its parent/cwd, not
        // a cache dir of its own: ".", ".." and "cache/.." used
        // to delete the cwd/parent tree whenever an ancestor
        // component contained "cache" (measured). Upstream
        // refuses "."/".." by its substring test but accepts
        // "cache/.."; refusing all three is deliberate. Empty
        // is refused for the same reason (it resolves to cwd).
        std::string trimmed = cachedir;
        while (trimmed.size() > 1 &&
               (trimmed.back() == '/' || trimmed.back() == '\\'))
            trimmed.pop_back();
        size_t slash = trimmed.find_last_of("/\\");
        std::string last = slash == std::string::npos
                               ? trimmed
                               : trimmed.substr(slash + 1);
        if (trimmed.empty() || last == "." || last == "..") refuse();
    }
    if (ec || abs.empty() || abs == abs.root_path()) refuse();
    std::vector<std::string> comps;
    for (const auto& part : abs) {
        std::string c = part.string();
        if (!c.empty() && c != "/") comps.push_back(c);
    }
    if (comps.size() < 2) refuse();
    // Both spellings: on macOS /tmp, /var and /etc are symlinks
    // into /private, so weakly_canonical judges "/var/cache" as
    // "/private/var/cache" -- which the old list ("/var/cache",
    // "/private/tmp" only) missed, and the "cache" component
    // then made the system cache dir look deletable. Judge the
    // lexical path as well as the canonical one, and list the
    // /private forms for a root spelled that way directly.
    static const char* kSystemDirs[] = {
        "/tmp",     "/var/tmp",     "/var/cache", "/etc",
        "/private/tmp", "/private/var/tmp", "/private/var/cache",
        "/private/etc", "/home",    "/root",      "/usr",
        "/var",     "/private",     "/private/var", "/opt",
        "/srv"};
    for (const char* sys : kSystemDirs) {
        if (abs == fs::path(sys) || lexical == fs::path(sys)) refuse();
    }
    if (!comps.empty() && comps.back() == ".cache") refuse();
    if (const char* home_env = std::getenv("HOME"); home_env && *home_env) {
        fs::path home = fs::weakly_canonical(fs::absolute(fs::path(home_env), ec), ec);
        if (!ec) {
            // Refuse $HOME itself and any ancestor of it.
            std::string a = abs.string(), h = home.string();
            if (a == h || (h.size() > a.size() && h.compare(0, a.size(), a) == 0 &&
                           (a == "/" || h[a.size()] == '/'))) {
                refuse();
            }
        }
    }
    bool cacheish = false;
    for (const std::string& c : comps) {
        if (c.find("cache") != std::string::npos) cacheish = true;
    }
    if (!cacheish) {
        bool has_tmp = std::find(comps.begin(), comps.end(), "tmp") != comps.end();
        const std::string& last = comps.back();
        cacheish = has_tmp && (last.find("yt-dlp") != std::string::npos ||
                               last.find("cache") != std::string::npos);
    }
    if (!cacheish) refuse();
    auto st = fs::symlink_status(abs, ec);
    if (!ec && fs::exists(st) && !fs::is_directory(st)) refuse();  // symlink/file/etc.
    cb_.to_screen("Removing cache dir " + cachedir + " .");
#if defined(_WIN32)
    // Windows fallback (see above): delete by name.
    if (fs::exists(abs, ec)) {
        cb_.to_screen(".");
        fs::remove_all(abs, ec);
        if (ec) throw std::runtime_error("cannot remove " + cachedir + ": " + ec.message());
    }
#else
    if (fs::exists(abs, ec)) {
        cb_.to_screen(".");
        int err = 0;
        if (remove_cache_tree(comps, &err) < 0) {
            throw std::runtime_error("cannot remove " + cachedir + ": " +
                                     std::strerror(err));
        }
    }
#endif
    cb_.to_screen(".");
}

}  // namespace ytdlp
