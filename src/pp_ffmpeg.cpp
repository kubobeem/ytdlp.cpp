// Port of yt_dlp/postprocessor/ffmpeg.py (1,182 lines). See the header.
#include "pp_ffmpeg.hpp"
#include "process_runner.hpp"

#include <algorithm>
#include <atomic>
#include <charconv>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cerrno>
#include <filesystem>
#ifndef _WIN32
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#else
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#endif
#include <random>
#include <tuple>
#include <unordered_set>
#include <fstream>
#include <regex>
#include <sstream>

#include "iso639_map.hpp"
#include "pp_modify_chapters.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace fs = std::filesystem;
namespace {

std::string trim(const std::string& s) {
    // Python str.strip() ASCII whitespace set (incl. \v \f).
    size_t a = s.find_first_not_of(" \t\r\n\v\f");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n\v\f");
    return s.substr(a, b - a + 1);
}

std::string lower_str(std::string s) {
    for (auto& c : s) c = (char)std::tolower((unsigned char)c);
    return s;
}

std::vector<std::string> split_char(const std::string& s, char c) {
    std::vector<std::string> out;
    std::string cur;
    for (char ch : s) {
        if (ch == c) {
            out.push_back(cur);
            cur.clear();
        } else {
            cur += ch;
        }
    }
    out.push_back(cur);
    return out;
}

bool starts_with(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}

std::string fmt_double(double v, const char* fmt) {
    char buf[64];
    std::snprintf(buf, sizeof buf, fmt, v);
    return buf;
}

// Python str(float) / repr(float): shortest round-trip digits,
// integral values keep '.0', scientific notation only when the
// decimal exponent is < -4 or >= 16 (repr(1000000.0) ==
// '1000000.0', repr(1e16) == '1e+16', repr(1e-05) == '1e-05').
// "%g" disagrees on all three counts ('5', '1e+06', '0.1' for
// 0.10000000000000009), which matters where the string lands in
// an ffmpeg argv element that upstream builds with an f-string.
std::string py_float_repr(double v) {
    if (std::isnan(v)) return "nan";
    if (std::isinf(v)) return v > 0 ? "inf" : "-inf";
    if (v == 0) return std::signbit(v) ? "-0.0" : "0.0";
    // Shortest round-trip digits in scientific form: [-]d[.ddd]e±XX.
    char buf[64];
    auto res = std::to_chars(buf, buf + sizeof(buf), v,
                             std::chars_format::scientific);
    std::string sci(buf, res.ptr);
    size_t epos = sci.find('e');
    int exp10 = std::stoi(sci.substr(epos + 1));
    std::string mant = sci.substr(0, epos);
    bool neg = !mant.empty() && mant[0] == '-';
    if (neg) mant.erase(0, 1);
    std::string digits;
    for (char c : mant)
        if (c != '.') digits += c;
    std::string out = neg ? "-" : "";
    if (exp10 < -4 || exp10 >= 16) {
        out += digits[0];
        if (digits.size() > 1) out += "." + digits.substr(1);
        out += 'e';
        out += exp10 < 0 ? '-' : '+';
        std::string e = std::to_string(exp10 < 0 ? -exp10 : exp10);
        if (e.size() < 2) e = "0" + e;
        out += e;
        return out;
    }
    if (exp10 >= 0) {
        size_t int_len = (size_t)exp10 + 1;
        if (digits.size() <= int_len) {
            out += digits + std::string(int_len - digits.size(), '0') + ".0";
        } else {
            out += digits.substr(0, int_len) + "." + digits.substr(int_len);
        }
    } else {
        out += "0." + std::string((size_t)(-exp10 - 1), '0') + digits;
    }
    return out;
}

// Identity key for a destination/input path, computed once per
// path (the duplicate check is O(n), not O(n^2) stat calls):
// absolutized and lexically normalized ("v.mp4" vs "./v.mp4" vs
// "sub/../v.mp4"), with the longest existing ancestor canonicalized
// so a symlinked parent directory cannot alias another chapter's
// destination or the input ("linkdir/c.mp4" vs "realdir/c.mp4"
// where neither file exists yet). A final-component symlink to an
// existing file canonicalizes to its target. A hardlink alias is
// deliberately not detected: outputs are claimed-temp + rename, so
// renaming over a hardlink name replaces that directory entry and
// leaves the other name's inode (e.g. the input) untouched.
std::string path_identity_key(const std::string& p) {
    std::error_code ec;
    fs::path abs = fs::absolute(fs::path(p), ec);
    if (ec) abs = fs::path(p);
    // Resolve symlink ancestors by hand as well as via canonical:
    // a dangling symlink parent ("link -> /elsewhere", target not
    // created yet) does not exist(), so canonical on the existing
    // ancestor would key the destination under the link name while
    // ensure_dir_exists + the write land under the target.
    for (int hops = 0; hops < 40; ++hops) {
        abs = abs.lexically_normal();
        fs::path cur = abs;
        std::vector<fs::path> tail;
        while (!cur.empty()) {
            ec.clear();
            auto st = fs::symlink_status(cur, ec);
            if (!ec && st.type() != fs::file_type::not_found) break;
            if (!cur.has_filename()) break;
            tail.push_back(cur.filename());
            fs::path parent = cur.parent_path();
            if (parent == cur) break;
            cur = parent;
        }
        ec.clear();
        if (!cur.empty() && fs::is_symlink(cur, ec) && !ec) {
            fs::path target = fs::read_symlink(cur, ec);
            if (ec) break;
            fs::path next = target.is_absolute()
                                ? target
                                : cur.parent_path() / target;
            for (auto it = tail.rbegin(); it != tail.rend(); ++it)
                next /= *it;
            abs = next;
            continue;
        }
        ec.clear();
        fs::path resolved = cur.empty() ? abs : fs::canonical(cur, ec);
        if (ec) resolved = cur;
        for (auto it = tail.rbegin(); it != tail.rend(); ++it)
            resolved /= *it;
        abs = resolved;
        break;
    }
    std::string key = abs.lexically_normal().string();
#if defined(_WIN32) || defined(__APPLE__)
    // Default Windows/macOS filesystems are case-insensitive:
    // "A.mp4" and "a.mp4" are one output file there.
    key = lower_str(key);
#endif
    return key;
}

// str(value) for JSON values (Python str()).
std::string value_to_str(const Value& v) {
    if (v.is_string()) return v.as_string();
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_number()) {
        double d = v.as_number();
        if (d == (double)(long long)d) return std::to_string((long long)d);
        return fmt_double(d, "%g");
    }
    return v.dump();
}

std::string strip_nul(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c != '\0') out += c;
    }
    return out;
}

// ffmpeg_escape for ffmetadata files: backslash-escape \ = ; # newline.
std::string ffmpeg_escape(const std::string& text) {
    std::string out;
    for (char c : text) {
        if (c == '\\' || c == '=' || c == ';' || c == '#' || c == '\n') out += '\\';
        out += c;
    }
    return out;
}

void write_text_file(const std::string& path, const std::string& content) {
    // Never write through a pre-planted symlink/FIFO/hardlink: the
    // concat spec and ffmetadata files are predictable names in the
    // download directory. O_NOFOLLOW alone stops symlinks only; a
    // hardlink would truncate the victim file and a FIFO would
    // block forever. So open non-blocking without O_TRUNC, verify
    // via fstat that the inode is a regular file with a single
    // link, and only then truncate and write. A freshly created
    // file (O_CREAT) trivially satisfies the check.
#ifndef _WIN32
    int fd = ::open(path.c_str(),
                    O_WRONLY | O_CREAT | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC,
                    0600);
    if (fd < 0) throw PostProcessingError("Unable to write file: " + path);
    struct stat st {};
    bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
              st.st_nlink == 1 && ::ftruncate(fd, 0) == 0;
    size_t written = 0;
    while (ok && written < content.size()) {
        ssize_t n = ::write(fd, content.data() + written,
                            content.size() - written);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; break; }
        written += (size_t)n;
    }
    if (::close(fd) != 0) ok = false;
    if (!ok) throw PostProcessingError("Unable to write file: " + path);
#else
    std::error_code ec;
    auto status = fs::symlink_status(path, ec);
    if (!ec && status.type() != fs::file_type::not_found) {
        // Existing path: regular file with a single link only
        // (rejects symlink/FIFO/device/hardlink plants).
        if (!fs::is_regular_file(status))
            throw PostProcessingError("Unable to write file: " + path);
        ec.clear();
        auto links = fs::hard_link_count(path, ec);
        if (!ec && links > 1)
            throw PostProcessingError("Unable to write file: " + path);
    }
    std::ofstream f(path, std::ios::binary | std::ios::trunc);
    if (!f) throw PostProcessingError("Unable to write file: " + path);
    f << content;
    f.flush();
    if (!f) throw PostProcessingError("Unable to write file: " + path);
#endif
}

// Create an empty regular file that must not already exist:
// 1 = created, 0 = name taken (retry with a fresh random name),
// -1 = other error. Used to claim a random temp output name
// before ffmpeg -y truncates whatever sits there, so a
// pre-planted symlink/FIFO/hardlink at a guessed name is never
// written through. The claimed inode identity is taken from
// the open fd (fstat before close), never from a later lstat
// of the path: between close and lstat the name could be
// swapped for an attacker's regular file, whose inode would
// then be recorded as "ours" and pass every intact check.
int create_exclusive_file(const std::string& path,
                          ClaimedTempFile* claimed = nullptr) {
    (void)claimed;  // identity is only captured on POSIX
#ifndef _WIN32
    // 0666 so the claimed temp (and thus the renamed output)
    // carries the same umask-derived mode ffmpeg would create.
    int fd = ::open(path.c_str(),
                    O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                    0666);
    if (fd < 0) return errno == EEXIST ? 0 : -1;
    struct stat st {};
    bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
              st.st_nlink == 1;
    // A restrictive umask strips owner write (0277 leaves
    // 0400, 0777 leaves 0000): ffmpeg creating the file
    // fresh would still write through its creating fd, but
    // reopening our claimed temp is refused, so every
    // conversion failed. Restore owner rw on the claimed
    // inode (fchmod, no path race); group/other bits stay
    // umask-derived.
    // MSYS2/Cygwin synthesise st_mode (noacl), so the
    // mode check cannot see a read-only claimed temp
    // left by a restrictive umask: fchmod always there.
    #if (defined(__CYGWIN__) || defined(__MSYS__))
    if (ok && ::fchmod(fd, 0600) != 0)
    #else
    if (ok && (st.st_mode & 0600) != 0600 &&
        ::fchmod(fd, (st.st_mode & 0777) | 0600) != 0)
    #endif
        ok = false;
    if (ok && claimed) {
        claimed->dev = (unsigned long long)st.st_dev;
        claimed->ino = (unsigned long long)st.st_ino;
        claimed->have_id = true;
    }
    if (::close(fd) != 0) ok = false;
    if (!ok) {
        std::error_code ec;
        fs::remove(path, ec);
        return -1;
    }
    return 1;
#else
    int fd = ::_open(path.c_str(),
                     _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY,
                     _S_IREAD | _S_IWRITE);
    if (fd < 0) return errno == EEXIST ? 0 : -1;
    return ::_close(fd) == 0 ? 1 : -1;
#endif
}

// True when `path` itself (lstat, no symlink following) is a
// regular file with exactly one hard link.
bool is_single_link_regular(const std::string& path) {
#ifndef _WIN32
    struct stat st {};
    return ::lstat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) &&
           st.st_nlink == 1;
#else
    std::error_code ec;
    auto status = fs::symlink_status(path, ec);
    if (ec || !fs::is_regular_file(status)) return false;
    ec.clear();
    auto links = fs::hard_link_count(path, ec);
    return ec || links == 1;
#endif
}

// Random sibling temp name preserving the extension (ffmpeg picks
// the muxer from it): "out.mp4" -> "out.tmp-<rand>.mp4".
std::string random_temp_sibling(const std::string& path,
                                const std::string& marker = "tmp") {
    static std::atomic<unsigned long long> counter{0};
    std::random_device rd;
    // The marker is caller-supplied (claim_temp_file is
    // public): keep it a plain name fragment. A '/' or '\\'
    // would claim the temp in another directory, a '%'
    // would make it an image2 pattern, and an over-long
    // marker would push the random part out of buf below
    // (predictable name, suffix past the 240 budget the
    // truncation arithmetic assumes). Cap and sanitise it;
    // the internal markers ("tmp", "keyframes.temp", ...)
    // pass through unchanged.
    std::string clean_marker;
    for (char c : marker) {
        unsigned char u = static_cast<unsigned char>(c);
        clean_marker +=
            (std::isalnum(u) || c == '.' || c == '_' || c == '-')
                ? c
                : '-';
        if (clean_marker.size() >= 32) break;
    }
    if (clean_marker.empty()) clean_marker = "tmp";
    char buf[80];
    std::snprintf(buf, sizeof buf, ".%s-%016llx%016llx%llu",
                  clean_marker.c_str(),
                  (unsigned long long)(((uint64_t)rd() << 32) | rd()),
                  (unsigned long long)(((uint64_t)rd() << 32) | rd()),
                  counter.fetch_add(1, std::memory_order_relaxed));
    // Split directory / basename first: only the basename is
    // ours to alter. Stripping '%' from the whole stem also
    // rewrote a directory component ("shots%03d/out.mp4"
    // claimed its temp in a different, usually nonexistent
    // directory), and left the extension untouched, so
    // "img.%03d" still claimed a temp that is itself an
    // image2 pattern.
    // Only '/' separates on POSIX: a backslash there is a
    // filename character, so "img%03d\\out.jpg" is one
    // basename carrying a pattern, not a directory + file.
    // Splitting on '\\' too left the pattern in the claimed
    // temp's name. On Windows, Cygwin and MSYS2 a backslash
    // does separate (native ffmpeg resolves it that way),
    // so "shots%03d\out.mp4" must keep its directory --
    // MSYS2 was missing here, so its temps were claimed
    // under a '%'-stripped, usually nonexistent directory.
#if defined(_WIN32) || (defined(__CYGWIN__) || defined(__MSYS__))
    size_t slash = path.find_last_of("/\\");
#else
    size_t slash = path.find_last_of('/');
#endif
    std::string dir = slash == std::string::npos
                          ? ""
                          : path.substr(0, slash + 1);
    std::string base = slash == std::string::npos
                           ? path
                           : path.substr(slash + 1);
    size_t dot = base.find_last_of('.');
    std::string stem = dot == std::string::npos || dot == 0
                           ? base
                           : base.substr(0, dot);
    std::string ext = dot == std::string::npos || dot == 0
                          ? ""
                          : base.substr(dot);
    // A '%' in the basename ("img%03d.jpg", "img.%03d") would
    // make the claimed temp itself an image2 pattern: ffmpeg
    // writes img001... next to it, the claimed file stays
    // empty, and the generated files are left behind. Strip
    // '%' from the temp basename, extension included (the
    // final destination keeps its name; only the temp is
    // renamed, and a '%'-bearing extension names no muxer).
    std::string clean;
    clean.reserve(stem.size() + ext.size());
    for (char c : stem)
        if (c != '%') clean += c;
    std::string clean_ext;
    for (char c : ext)
        if (c != '%') clean_ext += c;
    // Keep the temp basename inside NAME_MAX: a destination
    // stem near 255 bytes plus the random suffix would fail
    // with ENAMETOOLONG and no temp could be claimed at all.
    // Truncate the stem (not splitting a UTF-8 sequence) and
    // drop an over-long extension (it names no muxer).
    if (clean_ext.size() > 32) clean_ext.clear();
    size_t suffix_len = std::strlen(buf) + clean_ext.size();
    if (clean.size() + suffix_len > 240) {
        // suffix_len is bounded well under 240 by the marker
        // cap and buf size; guard anyway so a future change
        // cannot underflow the cut into a huge index.
        size_t cut = suffix_len < 240 ? 240 - suffix_len : 0;
        if (cut > clean.size()) cut = clean.size();
        while (cut > 0 && cut < clean.size() &&
               (static_cast<unsigned char>(clean[cut]) & 0xC0) == 0x80)
            --cut;
        clean.resize(cut);
    }
    if (clean.empty()) clean = "temp";
    return dir + clean + buf + clean_ext;
}

// RAII cleanup for temp files: removed on scope exit (exception or
// early return included) unless dismiss()ed after a successful
// replace/delete. Never throws.
struct TempFileGuard {
    std::vector<std::string> paths;
    TempFileGuard() = default;
    explicit TempFileGuard(std::string path) { add(std::move(path)); }
    TempFileGuard(const TempFileGuard&) = delete;
    TempFileGuard& operator=(const TempFileGuard&) = delete;
    ~TempFileGuard() {
        for (const auto& p : paths) {
            std::error_code ec;
            fs::remove(p, ec);
        }
    }
    void add(std::string path) {
        if (!path.empty()) paths.push_back(std::move(path));
    }
    void dismiss(const std::string& path) {
        paths.erase(std::remove(paths.begin(), paths.end(), path), paths.end());
    }
    void dismiss_all() { paths.clear(); }
};

bool path_lexists(const std::string& path) {
    std::error_code ec;
    auto st = fs::symlink_status(path, ec);
    return !ec && st.type() != fs::file_type::not_found;
}

ClaimedTempFile claim_temp_file_impl(const std::string& dest_like,
                                     const std::string& marker) {
    MsysUmaskGuard umask_guard;
    for (int attempt = 0; attempt < 100; ++attempt) {
        std::string cand = random_temp_sibling(dest_like, marker);
        ClaimedTempFile tmp;
        tmp.path = cand;
        int created = create_exclusive_file(cand, &tmp);
        if (created == 0) continue;  // name taken: fresh random name
        if (created < 0) return {};
        return tmp;
    }
    return {};
}

bool claimed_temp_intact_impl(const ClaimedTempFile& tmp,
                              bool require_nonempty) {
    if (tmp.path.empty() || !is_single_link_regular(tmp.path)) return false;
#ifndef _WIN32
    struct stat st {};
    if (::lstat(tmp.path.c_str(), &st) != 0) return false;
    if (tmp.have_id &&
        ((unsigned long long)st.st_dev != tmp.dev ||
         (unsigned long long)st.st_ino != tmp.ino))
        return false;
    if (require_nonempty && st.st_size <= 0) return false;
#else
    if (require_nonempty) {
        std::error_code ec;
        auto size = fs::file_size(tmp.path, ec);
        if (ec || size == 0) return false;
    }
#endif
    return true;
}

bool copy_into_claimed_temp_impl(const std::string& from,
                                 const ClaimedTempFile& tmp) {
    if (!claimed_temp_intact_impl(tmp, false)) return false;
#ifndef _WIN32
    int in = ::open(from.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (in < 0) return false;
    int out = ::open(tmp.path.c_str(),
                     O_WRONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    bool ok = out >= 0;
    struct stat st {};
    if (ok && (::fstat(in, &st) != 0 || !S_ISREG(st.st_mode))) ok = false;
    if (ok && (::fstat(out, &st) != 0 || !S_ISREG(st.st_mode) ||
               st.st_nlink != 1 ||
               (tmp.have_id &&
                ((unsigned long long)st.st_dev != tmp.dev ||
                 (unsigned long long)st.st_ino != tmp.ino)) ||
               ::ftruncate(out, 0) != 0))
        ok = false;
    char buf[65536];
    while (ok) {
        ssize_t n = ::read(in, buf, sizeof buf);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) { ok = false; break; }
        if (n == 0) break;
        ssize_t off = 0;
        while (off < n) {
            ssize_t w = ::write(out, buf + off, (size_t)(n - off));
            if (w < 0 && errno == EINTR) continue;
            if (w <= 0) { ok = false; break; }
            off += w;
        }
    }
    ::close(in);
    if (out >= 0 && ::close(out) != 0) ok = false;
    return ok;
#else
    if (!is_single_link_regular(from)) return false;
    std::ifstream in(from, std::ios::binary);
    std::ofstream out(tmp.path, std::ios::binary | std::ios::trunc);
    if (!in || !out) return false;
    out << in.rdbuf();
    out.close();
    return static_cast<bool>(out);
#endif
}

// Claimed random temp path for the postprocessors below, which
// used to write to the predictable "<name>.temp.<ext>": a planted
// file there would be overwritten and then deleted, and a user's
// own file of that name would be destroyed.
std::string claimed_temp_path(const std::string& dest_like,
                              const std::string& marker = "temp") {
    ClaimedTempFile tmp = claim_temp_file_impl(dest_like, marker);
    if (tmp.path.empty())
        throw PostProcessingError("Unable to create a temporary file for: " +
                                  dest_like);
    return tmp.path;
}

// A claimed temp starts out empty; if ffmpeg never wrote to it
// (null muxer, no-op run) it must not be renamed over the
// original file.
void require_written_temp(const std::string& path) {
    std::error_code ec;
    auto size = fs::file_size(path, ec);
    if (ec || size == 0 || unsafe_existing_file(path))
        throw PostProcessingError("Temporary output was not written: " + path);
}

// os.replace with atomicity: rename(2) first (atomic, same filesystem).
// Cross-device / dest-exists fallback copies to a staging file in the
// destination directory and renames that over the destination, so a
// failed/interrupted copy never truncates the original destination
// (the old copy_file(overwrite_existing) fallback did). On any failure
// the destination and the source are both left in place.
void replace_file(const std::string& from, const std::string& to) {
    if (from == to) return;
    {
        std::error_code ec;
        if (fs::equivalent(from, to, ec) && !ec) return;
    }
    std::error_code ec;
    fs::rename(from, to, ec);
    if (!ec) return;
    // Staging file next to the destination: same filesystem, so the
    // final rename is atomic. The name is random and claimed with
    // O_EXCL (a counter name could be pre-planted 100 deep to
    // force failure, or as a symlink to write through); the copy
    // streams into the claimed inode after verifying both ends.
    ClaimedTempFile staging_tmp = claim_temp_file_impl(to, "replace-tmp");
    if (staging_tmp.path.empty() ||
        !copy_into_claimed_temp_impl(from, staging_tmp) ||
        !claimed_temp_intact_impl(staging_tmp, false)) {
        if (!staging_tmp.path.empty()) {
            std::error_code rec;
            fs::remove(staging_tmp.path, rec);
        }
        throw std::system_error(
            std::make_error_code(std::errc::io_error),
            "os.replace " + from + " -> " + to + ": staging copy failed");
    }
    std::string staging = staging_tmp.path;
    TempFileGuard staging_guard(staging);
    ec.clear();
    fs::rename(staging, to, ec);
    if (ec && path_lexists(to)) {
        // Windows rename() will not replace an existing destination:
        // move it aside, rename staging in, restore on failure.
        std::string backup;
        for (int attempt = 0; attempt < 100; ++attempt) {
            std::string cand = random_temp_sibling(to, "replace-old");
            if (!path_lexists(cand)) {
                backup = cand;
                break;
            }
        }
        if (!backup.empty()) {
            TempFileGuard backup_guard(backup);
            std::error_code bec;
            fs::rename(to, backup, bec);
            if (!bec) {
                ec.clear();
                fs::rename(staging, to, ec);
                if (!ec) {
                    std::error_code rec;
                    fs::remove(backup, rec);
                    backup_guard.dismiss_all();
                } else {
                    std::error_code rec;
                    fs::rename(backup, to, rec);  // restore original
                    // Dismiss either way: on restore failure the
                    // backup file is the only copy of the original
                    // and must not be cleaned up.
                    backup_guard.dismiss_all();
                }
            }
        }
    }
    if (ec) throw std::system_error(ec, "os.replace " + from + " -> " + to);
    staging_guard.dismiss_all();
    ec.clear();
    fs::remove(from, ec);
    if (ec) throw std::system_error(ec, "os.replace " + from + " -> " + to);
}

// An image-sequence pattern ("%d", "%03d"; "%%" is a literal
// percent) anywhere in a path handed to ffmpeg: the image2
// demuxer expands it to the sibling sequence instead of
// opening the one file that was checked.
bool has_image2_pattern(const std::string& path) {
    for (size_t k = 0; k < path.size(); ++k) {
        if (path[k] != '%') continue;
        if (k + 1 < path.size() && path[k + 1] == '%') {
            ++k;
            continue;
        }
        size_t j = k + 1;
        while (j < path.size() &&
               std::isdigit((unsigned char)path[j]))
            ++j;
        if (j < path.size() && path[j] == 'd') return true;
    }
    return false;
}

// ---- concat demuxer safety ----
// The ffconcat spec is line-based: a newline (or other control char)
// in a path or option value would break out of its directive and let
// a crafted filename inject e.g. `file 'http://...'` / `file '/etc/..'`.
// Reject those outright, plus protocol URLs (only local paths, with an
// optional file: prefix, are legitimate concat inputs here).
std::string validate_concat_path(const std::string& path) {
    std::string p = path;
    if (p.rfind("file:", 0) == 0) p = p.substr(5);
    if (p.empty()) throw PostProcessingError("Empty concat input path");
    for (unsigned char c : p) {
        if (c < 0x20 || c == 0x7f)
            throw PostProcessingError("Control character in concat input path: " + path);
    }
    // Scheme check: "http:...", "concat:...", ... A single letter is a
    // Windows drive ("C:\..."), not a scheme.
    size_t colon = p.find(':');
    size_t slash = p.find_first_of("/\\");
    if (colon != std::string::npos && colon > 1 &&
        (slash == std::string::npos || colon < slash)) {
        bool scheme = std::isalpha((unsigned char)p[0]) != 0;
        for (size_t i = 1; scheme && i < colon; ++i) {
            unsigned char c = (unsigned char)p[i];
            scheme = std::isalnum(c) || c == '+' || c == '-' || c == '.';
        }
        if (scheme)
            throw PostProcessingError("Protocol URL not allowed as concat input: " + path);
    }
    return p;
}

void validate_concat_opts(const std::vector<std::map<std::string, std::string>>& opts) {
    for (const auto& o : opts) {
        for (const auto& [key, value] : o) {
            if (key != "inpoint" && key != "outpoint" && key != "duration")
                throw PostProcessingError("Unknown concat directive: " + key);
            // Values are written raw into the spec: numbers only.
            bool ok = !value.empty();
            bool dot = false, digit = false;
            for (char c : value) {
                if (c >= '0' && c <= '9') digit = true;
                else if (c == '.' && !dot) dot = true;
                else ok = false;
            }
            if (!ok || !digit)
                throw PostProcessingError("Invalid concat " + key + " value: " + value);
        }
    }
}

std::string read_text_file(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    if (!f) throw PostProcessingError("Unable to read file: " + path);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

// Upstream reads the converted subtitle back with
// open(new_file, encoding='utf-8'): strict UTF-8 decoding and
// universal-newline translation (CRLF/CR -> LF) for the in-memory
// 'data' copy, while the file itself keeps ffmpeg's line endings
// (the ASS muxer writes CRLF). Binary read-through kept CRLF in
// 'data' and let invalid UTF-8 reach the info dict.
std::string read_subtitle_text_file(const std::string& path) {
    std::string raw = read_text_file(path);
    size_t i = 0;
    while (i < raw.size()) {
        unsigned char c = (unsigned char)raw[i];
        if (c < 0x80) { ++i; continue; }
        uint32_t cp;
        size_t len;
        if ((c & 0xE0) == 0xC0) { cp = c & 0x1F; len = 2; }
        else if ((c & 0xF0) == 0xE0) { cp = c & 0x0F; len = 3; }
        else if ((c & 0xF8) == 0xF0) { cp = c & 0x07; len = 4; }
        else throw PostProcessingError(
            "Converted subtitle is not valid UTF-8: " + path);
        if (i + len > raw.size())
            throw PostProcessingError(
                "Converted subtitle is not valid UTF-8: " + path);
        for (size_t k = 1; k < len; ++k) {
            unsigned char cc = (unsigned char)raw[i + k];
            if ((cc & 0xC0) != 0x80)
                throw PostProcessingError(
                    "Converted subtitle is not valid UTF-8: " + path);
            cp = (cp << 6) | (cc & 0x3F);
        }
        if ((len == 2 && cp < 0x80) || (len == 3 && cp < 0x800) ||
            (len == 4 && (cp < 0x10000 || cp > 0x10FFFF)) ||
            (cp >= 0xD800 && cp <= 0xDFFF))
            throw PostProcessingError(
                "Converted subtitle is not valid UTF-8: " + path);
        i += len;
    }
    std::string out;
    out.reserve(raw.size());
    for (size_t k = 0; k < raw.size(); ++k) {
        if (raw[k] == '\r') {
            out += '\n';
            if (k + 1 < raw.size() && raw[k + 1] == '\n') ++k;
        } else {
            out += raw[k];
        }
    }
    return out;
}

bool file_exists(const std::string& path) {
    std::error_code ec;
    return fs::is_regular_file(path, ec);
}

// orderedSet for doubles (dedup, order kept).
std::vector<double> ordered_doubles(const std::vector<double>& items) {
    std::vector<double> out;
    for (double v : items) {
        if (std::find(out.begin(), out.end(), v) == out.end()) out.push_back(v);
    }
    return out;
}

// XML prolog scan for looks_like_ffmpeg_playlist: skip the XML
// declaration, processing instructions, comments and DOCTYPE
// (however much padding they contain) and judge only the root
// element, case-insensitively. A fixed-size head window or an
// uppercase "<MPD" search is trivially evaded with a long
// comment or a lowercase <mpd>, and the DASH demuxer then
// follows BaseURL/SegmentTemplate references to local files.
enum class XmlRoot { kNotXml, kPlaylist, kOther, kUndecided };

bool starts_with_ci(const std::string& s, size_t pos, const char* prefix) {
    size_t n = std::char_traits<char>::length(prefix);
    if (pos + n > s.size()) return false;
    for (size_t i = 0; i < n; ++i) {
        if (std::tolower((unsigned char)s[pos + i]) !=
            std::tolower((unsigned char)prefix[i]))
            return false;
    }
    return true;
}

XmlRoot xml_root_kind(const std::string& s, bool eof) {
    size_t i = 0;
    auto skip_ws = [&] {
        while (i < s.size() && (s[i] == ' ' || s[i] == '\t' ||
                                s[i] == '\r' || s[i] == '\n' ||
                                s[i] == '\v' || s[i] == '\f'))
            ++i;
    };
    skip_ws();
    if (i >= s.size()) return eof ? XmlRoot::kNotXml : XmlRoot::kUndecided;
    if (s[i] != '<') return XmlRoot::kNotXml;
    while (true) {
        skip_ws();
        if (i >= s.size()) return XmlRoot::kUndecided;
        if (s[i] != '<') return XmlRoot::kOther;
        if (starts_with_ci(s, i, "<?")) {
            size_t end = s.find("?>", i + 2);
            if (end == std::string::npos) return XmlRoot::kUndecided;
            i = end + 2;
            continue;
        }
        if (starts_with_ci(s, i, "<!--")) {
            size_t end = s.find("-->", i + 4);
            if (end == std::string::npos) return XmlRoot::kUndecided;
            i = end + 3;
            continue;
        }
        if (starts_with_ci(s, i, "<!doctype")) {
            // Scan to the closing '>', respecting quoted strings
            // and an internal subset in [ ... ] (which may itself
            // contain '>' and quotes). Comments and processing
            // instructions inside the subset are skipped whole:
            // a "]>" inside one (<!-- ]> -->) must not end the
            // DOCTYPE early and hide the real root element.
            size_t j = i + 9;
            int depth = 0;
            char quote = 0;
            bool closed = false;
            while (j < s.size()) {
                char c = s[j];
                if (quote) {
                    if (c == quote) quote = 0;
                    ++j;
                } else if (starts_with_ci(s, j, "<!--")) {
                    size_t end = s.find("-->", j + 4);
                    if (end == std::string::npos)
                        return XmlRoot::kUndecided;
                    j = end + 3;
                } else if (starts_with_ci(s, j, "<?")) {
                    size_t end = s.find("?>", j + 2);
                    if (end == std::string::npos)
                        return XmlRoot::kUndecided;
                    j = end + 2;
                } else if (c == '"' || c == '\'') {
                    quote = c;
                    ++j;
                } else if (c == '[') {
                    ++depth;
                    ++j;
                } else if (c == ']') {
                    if (depth > 0) --depth;
                    ++j;
                } else if (c == '>' && depth == 0) {
                    closed = true;
                    break;
                } else {
                    ++j;
                }
            }
            if (!closed) return XmlRoot::kUndecided;
            i = j + 1;
            continue;
        }
        if (starts_with_ci(s, i, "<!") || starts_with_ci(s, i, "</"))
            return XmlRoot::kUndecided;
        // Root element start tag: parse the (possibly prefixed)
        // name and compare its local part.
        size_t j = i + 1;
        while (j < s.size()) {
            unsigned char c = (unsigned char)s[j];
            if (std::isalnum(c) || c == '_' || c == '-' || c == '.' ||
                c == ':')
                ++j;
            else
                break;
        }
        // A bare '<' at the end of the chunk (8191 spaces of
        // padding put it exactly there) has no name yet: the
        // next chunk may complete it into <MPD>, so it is
        // undecided, not "other". The partial prolog prefixes
        // ("<!", "<!-", "<?", "</", "<!doctyp") already land in
        // the undecided branches above. A bare '<' at EOF, or
        // one followed by a non-name byte, is not an element
        // start at all and stays allowed.
        if (j == i + 1)
            return (j >= s.size() && !eof) ? XmlRoot::kUndecided
                                           : XmlRoot::kOther;
        if (j >= s.size() && !eof) return XmlRoot::kUndecided;
        std::string name = lower_str(s.substr(i + 1, j - i - 1));
        size_t colon = name.rfind(':');
        if (colon != std::string::npos) name = name.substr(colon + 1);
        // DASH, Smooth Streaming, F4M, SMIL and ASX roots all
        // reference other files. TTML/DFXP subtitle roots ("tt",
        // "dfxp") and everything else stay allowed.
        if (name == "mpd" || name == "smoothstreamingmedia" ||
            name == "manifest" || name == "smil" || name == "asx")
            return XmlRoot::kPlaylist;
        return XmlRoot::kOther;
    }
}

}  // namespace

bool looks_like_ffmpeg_playlist(const std::string& path) {
    std::string p = path.rfind("file:", 0) == 0 ? path.substr(5) : path;
    if (p.empty() || p == "-" || p.rfind("pipe:", 0) == 0) return false;
    // An existing non-regular path is unsafe input, not "not a
    // playlist": ffmpeg opening a FIFO blocks, and a device or
    // directory is never a download. A symlink is judged by its
    // target here (callers that must not follow planted links at
    // all check unsafe_existing_file separately).
#ifndef _WIN32
    struct stat lst {};
    if (::lstat(p.c_str(), &lst) != 0) return errno != ENOENT;
    if (!S_ISREG(lst.st_mode)) {
        if (!S_ISLNK(lst.st_mode)) return true;
        struct stat st {};
        if (::stat(p.c_str(), &st) != 0 || !S_ISREG(st.st_mode))
            return true;
    }
#else
    {
        std::error_code ec;
        auto status = fs::symlink_status(p, ec);
        if (status.type() == fs::file_type::not_found) return false;
        if (ec) return true;
        if (status.type() == fs::file_type::symlink) {
            ec.clear();
            auto target = fs::status(p, ec);
            if (ec || !fs::is_regular_file(target)) return true;
        } else if (!fs::is_regular_file(status)) {
            return true;
        }
    }
#endif
    // Read the head up to the prolog cap. ffmpeg's SDP probe
    // scans its whole 1 MiB buffer, so a binary prefix used
    // to hide an SDP body behind the first chunk (the old
    // binary early-exit decided from 8192 bytes): the raw
    // scan below needs the same window the probe gets.
    const size_t kPrologCap = 1 << 20;
    std::string head;
    bool eof = false;
#ifndef _WIN32
    // O_NONBLOCK: never hang if the path was swapped for a FIFO
    // between the check above and the open.
    int fd = ::open(p.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return true;  // existed above, unreadable now
    struct stat st {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        ::close(fd);
        return true;  // swapped under us: refuse the input
    }
    auto read_more = [&](size_t want) {
        size_t before = head.size();
        head.resize(before + want);
        size_t got = 0;
        while (got < want) {
            ssize_t n = ::read(fd, &head[before + got], want - got);
            if (n < 0 && errno == EINTR) continue;
            if (n <= 0) { eof = true; break; }
            got += (size_t)n;
        }
        head.resize(before + got);
    };
#else
    std::ifstream f(p, std::ios::binary);
    if (!f) return true;
    auto read_more = [&](size_t want) {
        size_t before = head.size();
        head.resize(before + want);
        f.read(&head[before], (std::streamsize)want);
        size_t got = (size_t)f.gcount();
        head.resize(before + got);
        if (got < want) eof = true;
    };
#endif
    read_more(8192);
    while (!eof && head.size() < kPrologCap)
        read_more(std::min<size_t>(65536, kPrologCap - head.size()));
    if (head.empty()) {
#ifndef _WIN32
        ::close(fd);
#endif
        return false;
    }
    // Normalize BOM / UTF-16 so the checks below see plain text.
    // UTF-16 is detected by BOM or by the NUL pattern of "<?".
    auto normalize = [](const std::string& raw) {
        size_t i = 0;
        bool utf16le = false, utf16be = false;
        if (raw.size() >= 2 && (unsigned char)raw[0] == 0xFF &&
            (unsigned char)raw[1] == 0xFE) {
            utf16le = true;
            i = 2;
        } else if (raw.size() >= 2 && (unsigned char)raw[0] == 0xFE &&
                   (unsigned char)raw[1] == 0xFF) {
            utf16be = true;
            i = 2;
        } else if (raw.size() >= 4 && raw[0] == '<' && raw[1] == '\0' &&
                   raw[2] == '?' && raw[3] == '\0') {
            utf16le = true;
        } else if (raw.size() >= 4 && raw[0] == '\0' && raw[1] == '<' &&
                   raw[2] == '\0' && raw[3] == '?') {
            utf16be = true;
        }
        if (utf16le || utf16be) {
            std::string out;
            for (size_t k = i; k + 1 < raw.size(); k += 2) {
                unsigned char lo = (unsigned char)raw[utf16le ? k : k + 1];
                unsigned char hi = (unsigned char)raw[utf16le ? k + 1 : k];
                out += hi == 0 ? (char)lo : '?';
            }
            return out;
        }
        if (raw.size() >= 3 && (unsigned char)raw[0] == 0xEF &&
            (unsigned char)raw[1] == 0xBB && (unsigned char)raw[2] == 0xBF)
            i = 3;  // UTF-8 BOM
        return raw.substr(i);
    };
    // Decide from the first non-whitespace byte, however much
    // BOM/whitespace padding precedes it: a playlist hidden
    // behind more than one read chunk of spaces is still a
    // playlist. Keep reading until the head decides the file
    // or the cap is hit; padding past the cap (or a truncated
    // prolog) is refused, since no legitimate media/subtitle
    // file needs a megabyte of leading whitespace/prolog.
    bool result = false;
    while (true) {
        // Raw SDP scan over the unnormalised head: a binary
        // prefix, a '<' first byte, or a UTF-16 BOM used to
        // route around the text checks below while ffmpeg's
        // probe still found the SDP body in its buffer and
        // reached the RTP endpoints. Field lines count
        // wherever they sit, not only in a leading run. A
        // decided non-playlist XML document (TTML) whose
        // text merely mentions an SDP line stays allowed:
        // the '<' branch below only applies this when the
        // head is binary, not text-like XML.
        auto raw_sdp = [&]() {
            bool have_v = false, have_o = false, have_s = false,
                 have_c = false, have_m = false;
            size_t pos = 0;
            while (pos < head.size()) {
                size_t eol = head.find('\n', pos);
                size_t line_end =
                    eol == std::string::npos ? head.size() : eol;
                if (line_end - pos >= 2 && head[pos] >= 'a' &&
                    head[pos] <= 'z' && head[pos + 1] == '=') {
                    char field = head[pos];
                    if (field == 'v' && line_end - pos >= 3 &&
                        head[pos + 2] == '0' &&
                        (line_end - pos == 3 ||
                         head[pos + 3] == ' ' ||
                         head[pos + 3] == '\t' ||
                         head[pos + 3] == '\r'))
                        have_v = true;
                    have_o |= field == 'o';
                    have_s |= field == 's';
                    have_c |= field == 'c';
                    have_m |= field == 'm';
                    if (head.compare(pos, 7, "c=IN IP") == 0)
                        return true;
                }
                if (eol == std::string::npos) break;
                pos = eol + 1;
            }
            // Single-line SDP (fields space-separated on
            // one line, no line starts to anchor on):
            // ffmpeg's probe still parses it.
            if (head.find("v=0 ") != std::string::npos &&
                head.find("o=") != std::string::npos &&
                head.find("m=") != std::string::npos &&
                head.find("RTP") != std::string::npos)
                return true;
            return head.find("a=rtpmap") != std::string::npos ||
                   have_v ||
                   (have_m && (have_o || have_s || have_c)) ||
                   (have_o && have_s && have_c);
        };
        std::string s = normalize(head);
        // Skip whitespace and any UTF-8 BOMs interleaved with it.
        size_t first = 0;
        while (true) {
            first = s.find_first_not_of(" \t\r\n\v\f", first);
            if (first == std::string::npos ||
                s.compare(first, 3, "\xef\xbb\xbf") != 0)
                break;
            first += 3;
        }
        std::string stripped =
            first == std::string::npos ? "" : s.substr(first);
        if (stripped.empty()) {
            if (eof) { result = false; break; }
            if (head.size() >= kPrologCap) { result = true; break; }
        } else if (stripped[0] == '<') {
            XmlRoot kind = xml_root_kind(stripped, eof);
            if (kind == XmlRoot::kPlaylist) { result = true; break; }
            if (kind != XmlRoot::kUndecided) {
                // SDP shape anywhere in the probe window,
                // whatever the first byte suggested: '<'
                // plus plain text (a fake <tt> root) routed
                // around the raw scan while ffmpeg's probe
                // still found the SDP body and reached the
                // RTP endpoints. A genuine TTML whose text
                // mentions an SDP line is refused too --
                // the probe cannot tell them apart either.
                result = raw_sdp();
                break;
            }
            if (eof || head.size() >= kPrologCap) {
                result = true;
                break;
            }
        } else if (stripped.size() < 16 && !eof &&
                   head.size() < kPrologCap) {
            // First content byte sits at the chunk tail: a
            // marker (or BOM) may be split across the boundary.
        } else {
            // HLS playlist / ffconcat spec: segment/file
            // references are followed as local paths under
            // -protocol_whitelist file. SDP names network
            // endpoints in m=/c= lines.
            static const char* const kMarkers[] = {
                "#EXTM3U", "#EXT-X-", "#EXTINF", "ffconcat version",
            };
            bool marker = false, partial = false;
            for (const char* m : kMarkers) {
                if (starts_with(stripped, m)) marker = true;
                // Head ends inside a marker: undecided so far.
                if (stripped.size() < std::char_traits<char>::length(m) &&
                    starts_with(m, stripped))
                    partial = true;
            }
            // SDP: ffmpeg's probe does not require the v=0
            // line -- a body of o=/s=/c=/m= field lines is
            // accepted as SDP and its m=/c= lines name RTP
            // endpoints (measured against ffmpeg 9.1).  The
            // probe scans its whole 1 MiB buffer, so a fixed
            // line budget here is trivially evaded by padding
            // with a= lines (40 of them hid the m= line from
            // the old 32-line scan): scan the whole head, keep
            // reading while the verdict is undecided, and
            // refuse an SDP-shaped head that is still
            // undecided at the cap instead of guessing.
            // Flag a leading run of SDP field lines carrying
            // an m= line plus any of o=/s=/c=, or o=+s=+c=,
            // as well as the classic v=0 line (trailing
            // blanks included).
            bool run_unbroken = false;
            {
                bool have_v = false, have_o = false, have_s = false,
                     have_c = false, have_m = false;
                size_t pos = 0;
                run_unbroken = true;
                while (run_unbroken) {
                    if (pos >= stripped.size()) break;  // awaiting
                    size_t eol = stripped.find('\n', pos);
                    bool complete = eol != std::string::npos;
                    size_t line_end =
                        complete ? eol : stripped.size();
                    // A lone lowercase letter at the head tail
                    // may still grow into a field line; a
                    // complete one-letter line cannot.
                    if (!complete && line_end - pos == 1 &&
                        stripped[pos] >= 'a' && stripped[pos] <= 'z')
                        break;
                    if (line_end - pos < 2 ||
                        stripped[pos] < 'a' || stripped[pos] > 'z' ||
                        stripped[pos + 1] != '=') {
                        run_unbroken = false;
                        break;
                    }
                    char field = stripped[pos];
                    if (field == 'v' && line_end - pos >= 3 &&
                        stripped[pos + 2] == '0' &&
                        (line_end - pos == 3 ||
                         stripped[pos + 3] == ' ' ||
                         stripped[pos + 3] == '\t' ||
                         stripped[pos + 3] == '\r'))
                        have_v = true;
                    have_o |= field == 'o';
                    have_s |= field == 's';
                    have_c |= field == 'c';
                    have_m |= field == 'm';
                    if (!complete) break;  // head ends mid-line
                    pos = eol + 1;
                }
                if (have_v || (have_m && (have_o || have_s || have_c)) ||
                    (have_o && have_s && have_c))
                    marker = true;
                // An unbroken field-line run is undecided
                // until it breaks, completes an SDP body, or
                // the file ends: the m=/c= lines may sit in
                // the next chunk, however many a= lines pad
                // the way there.
                if (run_unbroken && !eof) partial = true;
            }
            // The probe also fires on a c=IN IP line or an
            // a=rtpmap anywhere in its buffer, junk padding
            // included (measured: comment/blank/junk lines
            // before c=IN IP4 still reach the rtp whitelist;
            // c= with any other value, an indented c=, and
            // m= alone do not).  Scan the head for those two
            // shapes wherever they sit.
            if (starts_with(stripped, "c=IN IP") ||
                stripped.find("\nc=IN IP") != std::string::npos ||
                stripped.find("a=rtpmap") != std::string::npos ||
                raw_sdp())
                marker = true;
            // A distinctive prefix of either shape split by
            // the head tail is undecided, like a split
            // marker above.
            for (const char* shape : {"\nc=IN IP", "a=rtpmap"}) {
                size_t n = std::char_traits<char>::length(shape);
                for (size_t k = 4; k < n && k <= stripped.size();
                     ++k) {
                    if (stripped.compare(stripped.size() - k, k,
                                         shape, k) == 0)
                        partial = true;
                }
            }
            if (stripped.size() < 7 &&
                starts_with("c=IN IP", stripped))
                partial = true;
            // A text-like head (valid UTF-8, no controls) is
            // worth reading to the cap: the c=IN IP line may
            // sit past the first chunk behind junk padding,
            // and only the cap (the probe's own buffer size)
            // or EOF settles it.  Binary media decides from
            // the first chunk as before, and a text file that
            // reaches the cap with no SDP shape in it is
            // allowed -- a long subtitle is not a playlist.
            bool text_like = true;
            for (size_t i = 0; i < stripped.size() && text_like;) {
                unsigned char c = (unsigned char)stripped[i];
                if (c < 0x80) {
                    if ((c < 0x20 && c != '\t' && c != '\n' &&
                         c != '\v' && c != '\f' && c != '\r') ||
                        c == 0x7F)
                        text_like = false;
                    ++i;
                    continue;
                }
                size_t extra = c >= 0xC2 && c <= 0xDF ? 1
                               : c >= 0xE0 && c <= 0xEF ? 2
                               : c >= 0xF0 && c <= 0xF4 ? 3
                                                        : 0;
                if (extra == 0) {
                    text_like = false;
                    break;
                }
                if (i + extra >= stripped.size()) {
                    // Split by the head tail: undecided only
                    // while more of the file may follow.
                    if (eof) text_like = false;
                    break;
                }
                for (size_t k = 1; k <= extra; ++k) {
                    if (((unsigned char)stripped[i + k] & 0xC0) !=
                        0x80)
                        text_like = false;
                }
                i += extra + 1;
            }
            if (marker) { result = true; break; }
            if (eof) { result = false; break; }
            // Still undecided at the cap (unbroken SDP run,
            // split marker/shape): refuse rather than guess.
            // Text alone at the cap is decided above.
            if (head.size() >= kPrologCap) {
                result = partial;
                break;
            }
            if (!partial && !text_like) { result = false; break; }
        }
        read_more(std::min<size_t>(65536, kPrologCap - head.size()));
    }
#ifndef _WIN32
    ::close(fd);
#endif
    return result;
}

bool unsafe_existing_file(const std::string& path) {
    std::string p = path.rfind("file:", 0) == 0 ? path.substr(5) : path;
    if (!path_lexists(p)) return false;
    return !is_single_link_regular(p);
}

bool ffmpeg_muxer_allowed(const std::string& name) {
    // Muxers that write exactly the one output file. hls / dash /
    // segment / image2 / tee / mpjpeg etc. spawn extra files or
    // outputs at predictable names and are refused.
    static const char* const kMuxers[] = {
        "3gp", "aac", "adts", "ass", "asf", "avi", "flac", "flv", "gif",
        "ipod", "lrc", "matroska", "mov", "mp3", "mp4", "mpeg", "mpegts", "mxf",
        "nut", "ogg", "opus", "psp", "rm", "srt", "wav", "webm", "webvtt",
    };
    for (const char* m : kMuxers)
        if (name == m) return true;
    return false;
}

ClaimedTempFile claim_temp_file(const std::string& dest_like,
                                const std::string& marker) {
    return claim_temp_file_impl(dest_like, marker);
}

bool claimed_temp_intact(const ClaimedTempFile& tmp, bool require_nonempty) {
    return claimed_temp_intact_impl(tmp, require_nonempty);
}

bool copy_into_claimed_temp(const std::string& from,
                            const ClaimedTempFile& tmp) {
    return copy_into_claimed_temp_impl(from, tmp);
}

const std::map<std::string, std::string>& ext_to_out_formats() {
    static const std::map<std::string, std::string> kMap = {
        {"aac", "adts"}, {"flac", "flac"}, {"m4a", "ipod"}, {"mka", "matroska"},
        {"mkv", "matroska"}, {"mpg", "mpeg"}, {"ogv", "ogg"}, {"ts", "mpegts"},
        {"wma", "asf"}, {"wmv", "asf"}, {"weba", "webm"}, {"vtt", "webvtt"},
    };
    return kMap;
}

const std::map<std::string, ACodecInfo>& acodecs() {
    static const std::map<std::string, ACodecInfo> kMap = {
        {"mp3", {"mp3", std::string("libmp3lame"), {}}},
        {"aac", {"m4a", std::string("aac"), {"-f", "adts"}}},
        {"m4a", {"m4a", std::string("aac"), {"-bsf:a", "aac_adtstoasc"}}},
        {"opus", {"opus", std::string("libopus"), {}}},
        {"vorbis", {"ogg", std::string("libvorbis"), {}}},
        {"flac", {"flac", std::string("flac"), {}}},
        {"alac", {"m4a", std::nullopt, {"-acodec", "alac"}}},
        {"wav", {"wav", std::nullopt, {"-f", "wav"}}},
    };
    return kMap;
}

const std::vector<std::string>& media_common_video() {
    static const std::vector<std::string> v = {"avi", "flv", "mkv", "mov", "mp4", "webm"};
    return v;
}
const std::vector<std::string>& media_common_audio() {
    static const std::vector<std::string> v = {"aiff", "alac", "flac", "m4a", "mka",
                                               "mp3", "ogg", "opus", "wav"};
    return v;
}
const std::vector<std::string>& media_thumbnails() {
    static const std::vector<std::string> v = {"jpg", "png", "webp"};
    return v;
}
const std::vector<std::string>& media_subtitles() {
    static const std::vector<std::string> v = {"srt", "vtt", "ass", "lrc"};
    return v;
}

const std::vector<std::string>& video_convertor_supported_exts() {
    static const std::vector<std::string> v = [] {
        std::vector<std::string> video = media_common_video();
        video.push_back("gif");
        std::sort(video.begin(), video.end());
        std::vector<std::string> audio = media_common_audio();
        audio.push_back("aac");
        audio.push_back("vorbis");
        std::sort(audio.begin(), audio.end());
        video.insert(video.end(), audio.begin(), audio.end());
        return video;
    }();
    return v;
}

bool mapping_matches(const std::string& mapping, const std::vector<std::string>& supported) {
    std::string alts;
    for (size_t i = 0; i < supported.size(); ++i) {
        if (i) alts += "|";
        alts += supported[i];
    }
    // create_mapping_re: r'{0}(?:/{0})*$' with {0} =
    // r'(?:\s*\w+\s*>)?\s*(?:{alts})\s*'
    std::string pat = "(?:\\s*\\w+\\s*>)?\\s*(?:" + alts + ")\\s*";
    std::string full = "^" + pat + "(?:/" + pat + ")*$";
    try {
        return std::regex_match(mapping, std::regex(full));
    } catch (...) {
        return false;
    }
}

std::pair<std::optional<std::string>, std::optional<std::string>> resolve_mapping(
    const std::string& source, const std::string& mapping) {
    // Python str.strip() also strips \v, \f and \x1c-\x1f.
    auto py_strip = [](const std::string& s) {
        auto ws = [](char c) {
            return c == ' ' || (c >= '\t' && c <= '\r') ||
                   (c >= '\x1c' && c <= '\x1f');
        };
        size_t a = 0, b = s.size();
        while (a < b && ws(s[a])) ++a;
        while (b > a && ws(s[b - 1])) --b;
        return s.substr(a, b - a);
    };
    std::string lower_mapping = lower_str(mapping);
    for (const std::string& pair : split_char(lower_mapping, '/')) {
        // Python: pair.split('>', 1) -- only the first '>' splits,
        // so 'mp3>wav>flac' has target 'wav>flac', not 'flac'.
        size_t gt = pair.find('>');
        bool has_gt = gt != std::string::npos;
        std::string key = has_gt ? pair.substr(0, gt) : pair;
        std::string target;
        if (!has_gt || py_strip(key) == source) {
            target = py_strip(has_gt ? pair.substr(gt + 1) : pair);
            if (target == source) {
                return {target, "already is in target format " + source};
            }
            return {target, std::nullopt};
        }
    }
    return {std::nullopt, "could not find a mapping for " + source};
}

std::optional<std::string> imghdr_what_bytes(const std::vector<uint8_t>& data) {
    auto has = [&](std::initializer_list<uint8_t> prefix) {
        if (data.size() < prefix.size()) return false;
        size_t i = 0;
        for (uint8_t b : prefix) {
            if (data[i++] != b) return false;
        }
        return true;
    };
    if (has({0xFF, 0xD8, 0xFF})) return "jpeg";
    if (has({0x89, 'P', 'N', 'G', 0x0D, 0x0A, 0x1A, 0x0A})) return "png";
    if (has({'G', 'I', 'F', '8'})) return "gif";
    if (data.size() >= 12 && has({'R', 'I', 'F', 'F'}) &&
        std::string((const char*)data.data() + 8, 4) == "WEBP") {
        return "webp";
    }
    if (has({'B', 'M'})) return "bmp";
    return std::nullopt;
}

std::optional<std::string> imghdr_what(const std::string& path) {
    // Never block on a FIFO or read through a symlink/device:
    // a planted thumbnail path must not hang fixup_webp.
#ifndef _WIN32
    int fd = ::open(path.c_str(),
                    O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return std::nullopt;
    struct stat st {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        ::close(fd);
        return std::nullopt;
    }
    std::vector<uint8_t> head(32);
    ssize_t n;
    do {
        n = ::read(fd, head.data(), head.size());
    } while (n < 0 && errno == EINTR);
    ::close(fd);
    if (n <= 0) return std::nullopt;
    head.resize((size_t)n);
    return imghdr_what_bytes(head);
#else
    std::error_code ec;
    auto status = fs::symlink_status(path, ec);
    if (ec || !fs::is_regular_file(status)) return std::nullopt;
    std::ifstream f(path, std::ios::binary);
    if (!f) return std::nullopt;
    std::vector<uint8_t> head(32);
    f.read((char*)head.data(), (std::streamsize)head.size());
    head.resize((size_t)f.gcount());
    return imghdr_what_bytes(head);
#endif
}

// ---- FFmpegPostProcessor ----

FFmpegPostProcessor::FFmpegPostProcessor(PpYdl* ydl, ProcessRunner runner,
                                         std::optional<std::string> ffmpeg_location)
    : FFmpegPostProcessor(ydl, "PostProcessor", std::move(runner),
                          std::move(ffmpeg_location)) {}

FFmpegPostProcessor::FFmpegPostProcessor(PpYdl* ydl, std::string pp_name, ProcessRunner runner,
                                         std::optional<std::string> ffmpeg_location)
    : PostProcessor(ydl, std::move(pp_name)), runner_(std::move(runner)) {
    std::optional<std::string> location = ffmpeg_location;
    if (!location) {
        Value loc = get_param("ffmpeg_location", Value());
        if (loc.is_string() && !loc.as_string().empty()) location = loc.as_string();
    }
    paths_ = determine_executables(location);
}

std::map<std::string, std::string> FFmpegPostProcessor::determine_executables(
    const std::optional<std::string>& location) {
    static const std::vector<std::string> kPrograms = {"ffmpeg", "ffprobe"};
    if (!location) {
        std::map<std::string, std::string> out;
        for (const auto& p : kPrograms) out[p] = p;
        return out;
    }
    std::error_code ec;
    if (!fs::exists(*location, ec)) {
        report_warning("ffmpeg-location " + *location +
                       " does not exist! Continuing without ffmpeg");
        return {};
    }
    std::string dirname, basename, filename;
    if (fs::is_directory(*location, ec)) {
        dirname = *location;
    } else {
        filename = fs::path(*location).filename().string();
        for (const auto& p : kPrograms) {
            if (filename.find(p) != std::string::npos) {
                basename = p;
                break;
            }
        }
        if (basename.empty()) basename = "ffmpeg";
        dirname = fs::path(fs::absolute(*location, ec)).parent_path().string();
    }
    std::map<std::string, std::string> paths;
    for (const auto& p : kPrograms) {
        paths[p] = (fs::path(dirname) / p).string();
    }
    if (!basename.empty() && !filename.empty() && filename.find(basename) != std::string::npos) {
        for (const auto& p : kPrograms) {
            std::string replaced = filename;
            size_t pos = replaced.find(basename);
            replaced.replace(pos, basename.size(), p);
            std::string cand = (fs::path(dirname) / replaced).string();
            if (fs::exists(cand, ec)) paths[p] = cand;
        }
    }
    if (!basename.empty()) paths[basename] = *location;
    return paths;
}

std::optional<std::string> FFmpegPostProcessor::exe_version_output(
    const std::string& path, const std::vector<std::string>& args) {
    if (path.empty()) return std::nullopt;
    std::vector<std::string> cmd = {path};
    cmd.insert(cmd.end(), args.begin(), args.end());
    ProcessOptions probe_opts;
    probe_opts.max_output_bytes = 1u << 20;
    probe_opts.max_stderr_bytes = 1u << 20;
    probe_opts.timeout = std::chrono::seconds(30);  // version probe
    ProcessResult r = runner_(cmd, probe_opts);
    if (r.returncode == -1) return std::nullopt;
    return r.stdout_text + r.stderr_text;
}

namespace {
// Cache identity for an executable path: the resolved file's
// dev/ino/mtime/size when it can be stat'ed (a bare name is
// resolved through PATH for the stat only). Keying the version
// cache on the path string alone kept serving the old verdict
// after the binary at that path was swapped for another build.
std::string exe_cache_key(const std::string& path) {
    if (path.empty()) return path;
    std::vector<std::string> candidates;
    if (path.find('/') != std::string::npos ||
        path.find('\\') != std::string::npos) {
        candidates.push_back(path);
    } else {
        const char* env = std::getenv("PATH");
        if (env) {
            for (const std::string& dir : split_char(env, ':'))
                if (!dir.empty()) candidates.push_back(dir + "/" + path);
        }
        candidates.push_back(path);
    }
    for (const std::string& cand : candidates) {
        std::error_code ec;
        auto st = fs::status(cand, ec);
        if (ec || !fs::is_regular_file(st)) continue;
        auto mtime = fs::last_write_time(cand, ec);
        long long mtime_ns = ec ? 0 : (long long)mtime.time_since_epoch().count();
        auto size = fs::file_size(cand, ec);
        return path + "|" + cand + "|" + std::to_string(mtime_ns) + "|" +
               std::to_string(ec ? 0 : (unsigned long long)size);
    }
    return path + "|unresolved";
}

// "ffmpeg version <token> ..." / "ffprobe version <token> ...":
// take the whole token. The generic detect_exe_version charset
// stops at '~'/'+', truncating "9.1~rc1" to "9.1" and turning a
// pre-release into a release verdict.
std::optional<std::string> ffmpeg_banner_version(const std::string& out) {
    for (const std::string& line : split_char(out, '\n')) {
        std::string t = trim(line);
        for (const char* prog : {"ffmpeg version ", "ffprobe version "}) {
            if (!starts_with(t, prog)) continue;
            std::string rest = trim(t.substr(std::string(prog).size()));
            size_t sp = rest.find_first_of(" \t");
            std::string token = rest.substr(0, sp);
            if (!token.empty()) return token;
        }
    }
    return std::nullopt;
}

// libavformat runtime version from a banner: the right-hand
// side of "  libavformat    63. 16.100 /  63. 16.100" (the
// loaded library, which may differ from the compiled-against
// left-hand side when a different libavformat is swapped
// in). Scanned by hand; std::regex has no (?m). Only a
// clean major.minor[.micro] is returned -- anything else is
// "missing", which the scoped-cookie gate treats as
// unscoped rather than guessing. A micro-less
// "major.minor" is returned as-is (other consumers only
// compare generations), but the gate needs the full tuple
// and refuses it, and get_ffmpeg_version falls back to
// the other probe looking for a complete one.
std::optional<std::string> lavf_runtime_version(
    const std::string& out) {
    for (const std::string& line : split_char(out, '\n')) {
        std::string t = trim(line);
        if (!starts_with(t, "libavformat")) continue;
        size_t slash = t.find('/');
        if (slash == std::string::npos) return std::nullopt;
        // Parse major.minor[.micro] with the banner's padding
        // spaces ("63. 16.100"); trailing junk after the
        // version is not folded into it.
        size_t i = slash + 1;
        auto skip_spaces = [&] {
            while (i < t.size() && (t[i] == ' ' || t[i] == '\t'))
                ++i;
        };
        auto number = [&](std::string& part) {
            skip_spaces();
            size_t begin = i;
            while (i < t.size() &&
                   std::isdigit((unsigned char)t[i]))
                ++i;
            if (i == begin) return false;
            part = t.substr(begin, i - begin);
            return true;
        };
        std::string major, minor, micro;
        if (!number(major)) return std::nullopt;
        skip_spaces();
        if (i >= t.size() || t[i] != '.') return std::nullopt;
        ++i;
        if (!number(minor)) return std::nullopt;
        skip_spaces();
        if (i < t.size() && t[i] == '.') {
            ++i;
            if (!number(micro)) return std::nullopt;
        }
        if (micro.empty()) return major + "." + minor;
        return major + "." + minor + "." + micro;
    }
    return std::nullopt;
}
}  // namespace

std::pair<std::optional<std::string>, FfmpegFeatures>
FFmpegPostProcessor::get_ffmpeg_version(const std::string& prog) {
    static std::map<std::string, std::optional<std::string>> version_cache;
    static std::map<std::string, FfmpegFeatures> features_cache;
    auto pit = paths_.find(prog);
    std::string path = pit == paths_.end() ? "" : pit->second;
    const std::string cache_key = exe_cache_key(path);
    auto vit = version_cache.find(cache_key);
    if (vit != version_cache.end()) {
        auto fit = features_cache.find(cache_key);
        return {vit->second, fit == features_cache.end() ? FfmpegFeatures{} : fit->second};
    }
    auto out = exe_version_output(path, {"-bsfs"});
    std::optional<std::string> ver;
    if (out) ver = ffmpeg_banner_version(*out);
    std::optional<std::string> lavf_bsfs;
    if (out) lavf_bsfs = lavf_runtime_version(*out);
    // A complete runtime tuple has both dots; a missing or
    // micro-less one cannot pass the scoped-cookie gate.
    auto lavf_complete = [](const std::optional<std::string>& v) {
        return v && std::count(v->begin(), v->end(), '.') == 2;
    };
    std::optional<std::string> vout;
    if (!ver || (prog == "ffmpeg" && !lavf_complete(lavf_bsfs))) {
        // The -bsfs banner normally carries both the version
        // and the libavformat line; ask directly when either
        // is missing (trimmed builds, wrappers, a failed
        // -bsfs probe). Gating the fallback on the version
        // alone refused scoped cookies for a build whose
        // -bsfs output had a banner but no libavformat line,
        // even though -version would have supplied it. The
        // -version output is kept: a runtime version missing
        // from both probes means the scoped-cookie gate
        // falls back to the safe form. (ffprobe needs no
        // runtime, so it only falls back for the version.)
        vout = exe_version_output(path, {"-version"});
        if (vout && !ver) ver = ffmpeg_banner_version(*vout);
    }
    if (ver) {
        static const std::vector<std::string> kFixups = {
            R"((?:\d+:)?([0-9.]+)-[0-9]+ubuntu[0-9.]+$)",
            R"(n([0-9.]+)$)",
        };
        for (const auto& re : kFixups) {
            try {
                std::smatch m;
                if (std::regex_match(*ver, m, std::regex(re))) {
                    ver = m[1].str();
                    break;
                }
            } catch (...) {
            }
        }
    }
    // Only successful probes are cached: caching a failure (or
    // the empty path) would keep reporting ffmpeg missing after
    // it is installed/swapped in at the same path.
    if (ver) version_cache[cache_key] = ver;
    FfmpegFeatures feats;
    if (prog == "ffmpeg" && (out || vout)) {
        std::optional<std::string> lavf_runtime = lavf_bsfs;
        if (!lavf_complete(lavf_runtime) && vout) {
            // Prefer a complete tuple from -version over a
            // missing/micro-less one from -bsfs; keep the
            // -bsfs value when -version has nothing better
            // (the gate refuses it either way).
            if (auto from_version = lavf_runtime_version(*vout);
                lavf_complete(from_version) || !lavf_runtime)
                lavf_runtime = from_version;
        }
        if (out) {
            bool has_setts = false;
            for (const std::string& l : split_char(*out, '\n')) {
                if (trim(l) == "setts") has_setts = true;
            }
            feats.fdk =
                out->find("--enable-libfdk-aac") != std::string::npos;
            feats.setts = has_setts;
        }
        feats.lavf_runtime = lavf_runtime;
        feats.needs_adtstoasc =
            is_outdated_version(lavf_runtime.value_or(""), "57.56.100", false);
        if (ver) features_cache[cache_key] = feats;
    }
    return {ver, feats};
}

bool FFmpegPostProcessor::available() {
    (void)version();
    return !basename_.empty();
}

std::optional<std::string> FFmpegPostProcessor::version() {
    if (!basename_computed_) {
        basename_computed_ = true;
        auto [ver, feats] = get_ffmpeg_version("ffmpeg");
        if (ver) {
            basename_ = "ffmpeg";
            features_ = feats;
        } else {
            basename_.clear();
        }
        version_ = ver;
    }
    return version_;
}

std::string FFmpegPostProcessor::basename() {
    (void)version();
    return basename_;
}

const FfmpegFeatures& FFmpegPostProcessor::features() {
    (void)version();
    return features_;
}

bool FFmpegPostProcessor::probe_available() {
    (void)probe_version();
    return !probe_basename_.empty();
}

std::optional<std::string> FFmpegPostProcessor::probe_version() {
    if (!probe_basename_computed_) {
        probe_basename_computed_ = true;
        auto [ver, feats] = get_ffmpeg_version("ffprobe");
        (void)feats;
        probe_basename_ = ver ? "ffprobe" : "";
        probe_version_ = ver;
    }
    return probe_version_;
}

std::string FFmpegPostProcessor::probe_basename() {
    (void)probe_version();
    return probe_basename_;
}

std::string FFmpegPostProcessor::executable() {
    std::string b = basename();
    if (b.empty()) return "";
    auto it = paths_.find(b);
    return it == paths_.end() ? "" : it->second;
}

std::string FFmpegPostProcessor::probe_executable() {
    std::string b = probe_basename();
    if (b.empty()) return "";
    auto it = paths_.find(b);
    return it == paths_.end() ? "" : it->second;
}

void FFmpegPostProcessor::check_version() {
    if (!available()) {
        throw FFmpegPostProcessorError(
            "ffmpeg not found. Please install or provide the path using --ffmpeg-location");
    }
    if (is_outdated_version(version().value_or(""), "1.0")) {
        report_warning("Your copy of " + basename() +
                       " is outdated, update " + basename() +
                       " to version 1.0 or newer if you encounter any errors");
    }
}

std::optional<std::string> FFmpegPostProcessor::get_audio_codec(const std::string& path) {
    // A playlist/manifest disguised as media would make the probe
    // follow embedded local-file references; treat as unprobeable.
    if (looks_like_ffmpeg_playlist(path)) return std::nullopt;
    bool use_ffprobe = probe_available();
    if (!use_ffprobe && !available()) {
        throw PostProcessingError(
            "ffprobe and ffmpeg not found. Please install or provide the path using --ffmpeg-location");
    }
    std::vector<std::string> cmd;
    std::string base;
    if (use_ffprobe) {
        cmd = {probe_executable(), "-show_streams"};
        base = probe_basename();
    } else {
        cmd = {executable()};
        base = basename();
    }
    // Local file only: embedded references (concat/http/...)
    // in a crafted container must not be followed.
    cmd.push_back("-protocol_whitelist");
    cmd.push_back("file");
    if (!use_ffprobe) cmd.push_back("-i");
    cmd.push_back(ffmpeg_filename_argument(path));
    write_debug(base + " command line: " + shell_quote(cmd));
    ProcessOptions opts;
    opts.stdin_data = "";
    opts.capture_stdout = true;
    opts.capture_stderr = true;
    opts.max_output_bytes = 1u << 20;
    opts.max_stderr_bytes = 1u << 20;
    opts.timeout = std::chrono::seconds(60);  // header probe only
    ProcessResult r;
    try {
        r = runner_(cmd, opts);
    } catch (...) {
        return std::nullopt;
    }
    if (r.returncode == -1) return std::nullopt;
    if (r.returncode != (use_ffprobe ? 0 : 1)) return std::nullopt;
    std::string output = use_ffprobe ? r.stdout_text : r.stderr_text;
    if (use_ffprobe) {
        std::optional<std::string> audio_codec;
        for (const std::string& line : split_char(output, '\n')) {
            if (starts_with(line, "codec_name=")) {
                audio_codec = trim(line.substr(std::string("codec_name=").size()));
            } else if (trim(line) == "codec_type=audio" && audio_codec) {
                return audio_codec;
            }
        }
    } else {
        try {
            std::regex re(R"(Stream\s*#\d+:\d+(?:\[0x[0-9a-f]+\])?(?:\([a-z]{3}\))?:\s*Audio:\s*([0-9a-z]+))");
            std::smatch m;
            if (std::regex_search(output, m, re)) return m[1].str();
        } catch (...) {
        }
    }
    return std::nullopt;
}

Value FFmpegPostProcessor::get_metadata_object(const std::string& path,
                                              const std::vector<std::string>& opts) {
    if (looks_like_ffmpeg_playlist(path)) {
        throw PostProcessingError(
            "Refusing to probe a playlist/manifest file as media: " + path);
    }
    if (probe_basename() != "ffprobe") {
        if (probe_available()) {
            report_warning("Only ffprobe is supported for metadata extraction");
        }
        throw PostProcessingError(
            "ffprobe not found. Please install or provide the path using --ffmpeg-location");
    }
    check_version();
    std::vector<std::string> cmd = {probe_executable(), "-hide_banner", "-show_format",
                                    "-show_streams", "-print_format", "json"};
    // Caller opts must not add inputs or widen protocols: drop
    // -i/-protocol_whitelist/-f and their values, and any bare
    // positional (which ffprobe would treat as another input).
    for (size_t i = 0; i < opts.size();) {
        const std::string& a = opts[i];
        if (a == "-i" || a == "-protocol_whitelist" || a == "-f" ||
            a == "-headers" || a == "-cookies") {
            i += 2;
            continue;
        }
        if (a.empty() || a[0] != '-') { ++i; continue; }
        cmd.push_back(a);
        ++i;
        if (i < opts.size() && (opts[i].empty() || opts[i][0] != '-'))
            cmd.push_back(opts[i++]);
    }
    cmd.push_back("-protocol_whitelist");
    cmd.push_back("file");
    cmd.push_back(ffmpeg_filename_argument(path));
    write_debug("ffprobe command line: " + shell_quote(cmd));
    ProcessOptions po;
    po.stdin_data = "";
    po.capture_stdout = true;
    po.capture_stderr = true;
    po.max_output_bytes = 16u << 20;
    po.max_stderr_bytes = 1u << 20;
    po.timeout = std::chrono::seconds(60);  // ffprobe metadata
    ProcessResult r = runner_(cmd, po);
    return parse_json(r.stdout_text);
}

std::pair<std::optional<int>, int> FFmpegPostProcessor::get_stream_number(
    const std::string& path, const std::vector<std::string>& keys, const Value& value) {
    Value meta = get_metadata_object(path);
    const Value* streams = meta.find("streams");
    if (!streams || !streams->is_array()) return {std::nullopt, 0};
    const auto& arr = streams->as_array();
    for (size_t i = 0; i < arr.size(); ++i) {
        // traverse_obj(stream, keys, casesense=False)
        const Value* cur = &arr[i];
        bool ok = true;
        for (const auto& k : keys) {
            if (!cur || !cur->is_object()) {
                ok = false;
                break;
            }
            const Value* next = nullptr;
            for (const auto& kv : cur->as_object()) {
                if (lower_str(kv.first) == lower_str(k)) {
                    next = &kv.second;
                    break;
                }
            }
            if (!next) {
                ok = false;
                break;
            }
            cur = next;
        }
        if (ok && cur && *cur == value) return {(int)i, (int)arr.size()};
    }
    return {std::nullopt, (int)arr.size()};
}

std::string FFmpegPostProcessor::ffmpeg_filename_argument(const std::string& fn) {
    return ModifyChaptersPP::ffmpeg_filename_argument(fn);
}

std::string FFmpegPostProcessor::quote_for_ffmpeg(const std::string& s) {
    return ModifyChaptersPP::quote_for_ffmpeg(s);
}

std::vector<std::string> FFmpegPostProcessor::stream_copy_opts(bool copy,
                                                               const std::string& ext) {
    std::vector<std::string> out = {"-map", "0", "-dn", "-ignore_unknown"};
    if (copy) {
        out.push_back("-c");
        out.push_back("copy");
    }
    if (ext == "mp4" || ext == "mov" || ext == "m4a") {
        out.push_back("-c:s");
        out.push_back("mov_text");
    }
    return out;
}

std::optional<bool> FFmpegPostProcessor::duration_mismatch(std::optional<double> d1,
                                                           std::optional<double> d2,
                                                           double tolerance) {
    return ModifyChaptersPP::duration_mismatch(d1, d2, tolerance);
}

std::optional<double> FFmpegPostProcessor::get_real_video_duration(const std::string& filepath,
                                                                   bool fatal) {
    try {
        Value meta = get_metadata_object(filepath);
        std::optional<double> duration;
        if (const Value* fmt = meta.find("format")) {
            if (const Value* d = fmt->find("duration")) {
                if (d->is_number()) duration = d->as_number();
                else if (d->is_string()) {
                    try {
                        duration = std::stod(d->as_string());
                    } catch (...) {
                    }
                }
            }
        }
        if (!duration || *duration == 0) {
            throw PostProcessingError("ffprobe returned empty duration");
        }
        return duration;
    } catch (const PostProcessingError& e) {
        if (fatal) {
            throw PostProcessingError(std::string("Unable to determine video duration: ") +
                                      e.what());
        }
        return std::nullopt;
    }
}

void FFmpegPostProcessor::fixup_chapters(Value& info) {
    const Value* chapters = info.find("chapters");
    if (!chapters || !chapters->is_array() || chapters->as_array().empty()) return;
    Value& last = const_cast<Value&>(chapters->as_array().back());
    bool has_end = last.find("end_time") != nullptr &&
                   last.find("end_time")->is_number() &&
                   last.find("end_time")->as_number() != 0;
    if (!has_end) {
        auto dur = get_real_video_duration(info.get_string("filepath"));
        if (dur) last.set("end_time", Value(*dur));
    }
}

std::string FFmpegPostProcessor::real_run_ffmpeg(
    const std::vector<std::pair<std::optional<std::string>, std::vector<std::string>>>& input_path_opts,
    const std::vector<std::pair<std::optional<std::string>, std::vector<std::string>>>& output_path_opts,
    const std::vector<int>& expected_retcodes) {
    return real_run_ffmpeg_trusted(input_path_opts, output_path_opts,
                                   expected_retcodes, "");
}

std::string FFmpegPostProcessor::real_run_ffmpeg_trusted(
    const std::vector<std::pair<std::optional<std::string>, std::vector<std::string>>>& input_path_opts,
    const std::vector<std::pair<std::optional<std::string>, std::vector<std::string>>>& output_path_opts,
    const std::vector<int>& expected_retcodes,
    const std::string& trusted_concat_spec) {
    // Reject playlist/manifest inputs before anything runs: the
    // HLS/concat/DASH demuxers follow embedded references to other
    // local files even under -protocol_whitelist file, so a
    // crafted download (e.g. an .m3u8 naming an absolute segment
    // path) would copy arbitrary local media into the output.
    // The one legitimate playlist input is the ffconcat spec
    // concat_files just wrote after validating every entry,
    // identified by exact path through the trusted entry point;
    // a caller-supplied "-f concat" waives nothing.
    for (const auto& [path, opts] : input_path_opts) {
        if (!path) continue;
        bool trusted_spec = !trusted_concat_spec.empty() &&
                            *path == trusted_concat_spec;
        // An explicit input format must not force a reference-
        // following demuxer (dash/hls/concat/...) onto a file
        // whose header was disguised. image2 is the one internal
        // use (thumbnail conversion, with -pattern_type none).
        for (size_t k = 0; k < opts.size(); ++k) {
            if (opts[k] != "-f") continue;
            std::string fmt = k + 1 < opts.size() ? opts[k + 1] : "";
            if (fmt != "image2" && !(trusted_spec && fmt == "concat")) {
                throw FFmpegPostProcessorError(
                    "Refusing explicit input format '" + fmt +
                    "' for media input: " + *path);
            }
        }
        // A symlink/hardlink/non-regular input is refused too,
        // not just a playlist: ffmpeg would follow it to a file
        // that was never checked (callers checking separately
        // left this entry point as the weak link).
        if (!trusted_spec && *path != "-" &&
            path->rfind("pipe:", 0) != 0 &&
            (unsafe_existing_file(*path) ||
             looks_like_ffmpeg_playlist(*path))) {
            throw FFmpegPostProcessorError(
                "Refusing to process a playlist/manifest file as media "
                "input: " +
                *path);
        }
        // An image-sequence pattern in the input path
        // ("frame%03d.jpg", or a "frame%03d/" directory -- the
        // demuxer expands a pattern in any component, measured
        // against ffmpeg) makes the image2 demuxer read the
        // whole sibling sequence as frames, even for a general
        // media input with no explicit format. Thumbnail paths
        // pass -pattern_type none; anything else is refused
        // rather than silently reading sibling files.
        if (!trusted_spec) {
            bool pattern_none = false;
            for (size_t k = 0; k + 1 < opts.size(); ++k)
                if (opts[k] == "-pattern_type" && opts[k + 1] == "none")
                    pattern_none = true;
            bool has_pattern = has_image2_pattern(*path);
            if (has_pattern && !pattern_none) {
                throw FFmpegPostProcessorError(
                    "Refusing image-sequence pattern input without "
                    "-pattern_type none: " +
                    *path);
            }
        }
    }
    // An explicit output format must be a single-file muxer:
    // hls/dash/segment/image2/tee would spawn extra files at
    // predictable names next to the claimed temp output.
    for (const auto& [path, opts] : output_path_opts) {
        if (!path) continue;
        for (size_t k = 0; k < opts.size(); ++k) {
            if (opts[k] != "-f") continue;
            std::string fmt = k + 1 < opts.size() ? opts[k + 1] : "";
            if (!ffmpeg_muxer_allowed(fmt)) {
                throw FFmpegPostProcessorError(
                    "Refusing output format '" + fmt + "' for: " + *path);
            }
        }
        // Without -f, ffmpeg picks the muxer from the extension:
        // a destination ending .m3u8/.mpd would select the
        // hls/dash muxer and spawn segment files. Split the
        // basename by hand: fs::path on MSYS2/Cygwin does not
        // treat '\\' as a separator, so "frame%03d\out.exr"
        // would report no parent directory (and a dotted
        // directory would leak into the extension), hiding
        // the pattern directory checked below.
#if defined(_WIN32) || (defined(__CYGWIN__) || defined(__MSYS__))
        size_t slash = path->find_last_of("/\\");
#else
        size_t slash = path->find_last_of('/');
#endif
        std::string base = slash == std::string::npos
                               ? *path
                               : path->substr(slash + 1);
        size_t dot = base.find_last_of('.');
        std::string ext =
            dot == std::string::npos || dot == 0
                ? ""
                : lower_str(base.substr(dot + 1));
        static const char* const kBadExts[] = {
            "m3u8", "mpd", "hls", "dash", "segment", "tee", "image2",
            "mpjpeg", "ismv", "isma", "f4m", "smil",
        };
        for (const char* bad : kBadExts) {
            if (ext == bad) {
                throw FFmpegPostProcessorError(
                    "Refusing playlist output extension '." + ext +
                    "' for: " + *path);
            }
        }
        // The claimed temp keeps the destination's directory,
        // so a pattern there ("frame%03d/out.jpg") makes the
        // image2 muxer write the expanded sequence name
        // instead of the claimed temp. The basename's '%'
        // is stripped from the temp; the directory cannot be
        // rewritten, so refuse image outputs under one.
        // Every extension ffmpeg's image2 muxer claims
        // ("frame%03d/out.exr" expanded just like .jpg; dpx,
        // exr and jls were missing), plus the still-image
        // formats with their own muxers already listed.
        static const char* const kImageExts[] = {
            "jpg", "jpeg", "png", "webp", "gif", "bmp", "tif",
            "tiff", "avif", "heic", "heif", "jxl", "ppm", "pgm",
            "pbm", "pam", "pnm", "qoi", "tga", "dpx", "exr",
            "jls", "jxs", "ljpg", "pcx", "pfm", "pgmyuv", "phm",
            "sgi", "jp2", "j2c", "j2k", "xwd", "sun", "ras",
            "rs", "im1", "im8", "im24", "sunras", "vbn", "xbm",
            "xface", "pix", "y", "hdr", "wbmp", "mng",
        };
        std::string dir = slash == std::string::npos
                              ? ""
                              : path->substr(0, slash);
        if (!dir.empty() && has_image2_pattern(dir)) {
            for (const char* img : kImageExts) {
                if (ext == img)
                    throw FFmpegPostProcessorError(
                        "Refusing image output in a directory "
                        "with an image-sequence pattern: " +
                        *path);
            }
        }
    }
    check_version();
    // max_filesize (number or "50M" string) bounds conversion
    // output too: -fs limit+1 inside ffmpeg, a capture cap for
    // pipe outputs, and a size check before any rename, so a
    // conversion cannot expand past the limit unchecked.
    std::optional<long long> max_filesize;
    {
        Value v = get_param("max_filesize", Value());
        if (v.is_number()) {
            double d = v.as_number();
            if (std::isfinite(d) && d >= 0)
                max_filesize = (long long)std::min(d, 9.0e18);
        } else if (v.is_string()) {
            if (auto parsed = parse_bytes(v.as_string());
                parsed && *parsed >= 0)
                max_filesize = parsed;
        }
    }
    std::optional<double> oldest_mtime;
    for (const auto& [path, opts] : input_path_opts) {
        (void)opts;
        if (!path) continue;
        if (auto mtime = file_mtime_unix(*path)) {
            if (!oldest_mtime || *mtime < *oldest_mtime) oldest_mtime = mtime;
        }
    }
    std::vector<std::string> cmd = {executable(), "-y"};
    if (basename() == "ffmpeg") {
        cmd.push_back("-loglevel");
        cmd.push_back("repeat+info");
    }
    auto make_args = [&](const std::optional<std::string>& file,
                         const std::vector<std::string>& args, const std::string& name,
                         int number) {
        std::vector<std::string> out = args;
        std::vector<std::string> keys = {"_" + name + std::to_string(number), "_" + name};
        if (name == "o") {
            out.push_back("-movflags");
            out.push_back("+faststart");
            if (number == 1) keys.push_back("");
        }
        std::vector<std::string> cfg = configuration_args(basename(), keys);
        out.insert(out.end(), cfg.begin(), cfg.end());
        if (name == "o" && max_filesize) {
            // After user/config args so they cannot widen it;
            // limit+1 keeps an exactly-at-limit output
            // distinguishable from a truncated one.
            long long cap = *max_filesize < (long long)4e18
                                ? *max_filesize + 1
                                : *max_filesize;
            out.push_back("-fs");
            out.push_back(std::to_string(cap));
        }
        if (name == "i") {
            // After user/metadata args so they cannot widen it:
            // postprocessor inputs are local files, and embedded
            // concat/http references must not be followed.
            out.push_back("-protocol_whitelist");
            out.push_back("file");
            out.push_back("-i");
        }
        out.push_back(ffmpeg_filename_argument(*file));
        return out;
    };
    int i = 0;
    for (const auto& [path, opts] : input_path_opts) {
        ++i;
        if (!path) continue;
        auto a = make_args(path, opts, "i", i);
        cmd.insert(cmd.end(), a.begin(), a.end());
    }
    // Write to a random sibling temp and rename over the
    // destination: ffmpeg -y truncates whatever it is pointed at,
    // so a pre-planted symlink at the output path must not be
    // followed, and a failed run must not destroy the old file.
    // The temp name is claimed with O_EXCL first, so even a
    // guessed name cannot be pre-planted as a symlink/FIFO/
    // hardlink for ffmpeg to write through.
    // (claimed temp, destination, temp mtime at claim time)
    std::vector<std::tuple<ClaimedTempFile, std::string, fs::file_time_type>>
        temp_outputs;
    TempFileGuard temp_guard;
    i = 0;
    for (const auto& [path, opts] : output_path_opts) {
        ++i;
        if (!path) continue;
        std::optional<std::string> effective = path;
        if (*path != "-" && path->rfind("pipe:", 0) != 0) {
            ClaimedTempFile tmp = claim_temp_file_impl(*path, "tmp");
            if (tmp.path.empty()) {
                throw FFmpegPostProcessorError(
                    "Unable to create a temporary output file for: " + *path);
            }
            std::error_code mec;
            auto claimed_mtime = fs::last_write_time(tmp.path, mec);
            temp_guard.add(tmp.path);
            effective = tmp.path;
            temp_outputs.emplace_back(tmp, *path, claimed_mtime);
        }
        auto a = make_args(effective, opts, "o", i);
        cmd.insert(cmd.end(), a.begin(), a.end());
    }
    write_debug("ffmpeg command line: " + shell_quote(cmd));
    ProcessOptions po;
    po.stdin_data = "";
    po.capture_stdout = true;
    po.capture_stderr = true;
    po.max_stderr_bytes = 1u << 20;
    bool pipe_output = false;
    for (const auto& [path, opts] : output_path_opts) {
        (void)opts;
        if (path && (*path == "-" || path->rfind("pipe:", 0) == 0))
            pipe_output = true;
    }
    if (pipe_output && max_filesize) {
        // Stdout is the payload: cap at the limit and kill
        // the tree past it.
        po.max_output_bytes =
            std::max<size_t>((size_t)*max_filesize, 1);
        po.kill_on_output_limit = true;
    } else if (!pipe_output) {
        po.max_output_bytes = 1u << 20;  // log chatter only
    }
    ProcessResult r = runner_(cmd, po);
    if (r.output_limit_exceeded) {
        throw FFmpegPostProcessorError(
            "File is larger than max-filesize (" +
            std::to_string(max_filesize.value_or(0)) +
            " bytes). Aborting.");
    }
    if (std::find(expected_retcodes.begin(), expected_retcodes.end(), r.returncode) ==
        expected_retcodes.end()) {
        write_debug(r.stderr_text);
        std::string last;
        std::string stripped = trim(r.stderr_text);
        if (!stripped.empty()) {
            auto lines = split_char(stripped, '\n');
            last = trim(lines.back());
        }
        throw FFmpegPostProcessorError(last);
    }
    for (const auto& [claimed, dest, claimed_mtime] : temp_outputs) {
        const std::string& tmp = claimed.path;
        if (path_lexists(tmp)) {
            // The temp must still be the single-link regular file
            // we claimed (same inode); if it was swapped for a
            // symlink/FIFO/hardlink or another regular file during
            // the run, do not rename it over the destination (the
            // guard removes the planted name).
            if (!claimed_temp_intact_impl(claimed, false)) {
                throw FFmpegPostProcessorError(
                    "Temporary output file was replaced during "
                    "processing: " +
                    tmp);
            }
            // ffmpeg never touched the claimed temp (e.g. a null
            // muxer from user args): keep the destination as-is,
            // as when no output file was created at all. A
            // genuinely empty output still replaces, because
            // opening it for writing updated its mtime.
            std::error_code sec;
            auto size = fs::file_size(tmp, sec);
            std::error_code mec;
            auto mtime = fs::last_write_time(tmp, mec);
            if (!sec && size == 0 && !mec && mtime == claimed_mtime)
                continue;
            if (max_filesize && !sec &&
                size > (std::uintmax_t)*max_filesize) {
                throw FFmpegPostProcessorError(
                    "File is larger than max-filesize (" +
                    std::to_string((unsigned long long)size) +
                    " bytes > " + std::to_string(*max_filesize) +
                    " bytes). Aborting.");
            }
            replace_file(tmp, dest);
            temp_guard.dismiss(tmp);
        }
    }
    if (oldest_mtime) {
        for (const auto& [out_path, opts] : output_path_opts) {
            (void)opts;
            if (out_path) try_utime(*out_path, *oldest_mtime, *oldest_mtime);
        }
    }
    return r.stderr_text;
}

std::string FFmpegPostProcessor::run_ffmpeg_multiple_files(
    const std::vector<std::string>& input_paths, const std::optional<std::string>& out_path,
    const std::vector<std::string>& opts, const std::vector<int>& expected_retcodes) {
    std::vector<std::pair<std::optional<std::string>, std::vector<std::string>>> inputs;
    for (const auto& p : input_paths) inputs.push_back({p, {}});
    return real_run_ffmpeg(inputs, {{out_path, opts}}, expected_retcodes);
}

std::string FFmpegPostProcessor::run_ffmpeg(const std::string& path,
                                            const std::optional<std::string>& out_path,
                                            const std::vector<std::string>& opts,
                                            const std::vector<int>& expected_retcodes) {
    return run_ffmpeg_multiple_files({path}, out_path, opts, expected_retcodes);
}

std::string FFmpegPostProcessor::force_keyframes(const std::string& filename,
                                                 const std::vector<double>& timestamps) {
    std::vector<double> ts = ordered_doubles(timestamps);
    if (!ts.empty() && ts[0] == 0) ts.erase(ts.begin());
    ClaimedTempFile keyframe_tmp =
        claim_temp_file_impl(filename, "keyframes.temp");
    if (keyframe_tmp.path.empty())
        throw FFmpegPostProcessorError(
            "Unable to create a temporary file for: " + filename);
    std::string keyframe_file = keyframe_tmp.path;
    to_screen("Re-encoding \"" + filename + "\" with appropriate keyframes");
    std::vector<std::string> opts = stream_copy_opts(false, determine_ext(filename).value_or(""));
    std::string kf;
    for (size_t i = 0; i < ts.size(); ++i) {
        if (i) kf += ",";
        kf += fmt_double(ts[i], "%.6f");
    }
    opts.push_back("-force_key_frames");
    opts.push_back(kf);
    TempFileGuard guard(keyframe_file);
    run_ffmpeg(filename, keyframe_file, opts);
    require_written_temp(keyframe_file);
    guard.dismiss_all();  // caller owns (and deletes) the returned file
    return keyframe_file;
}

void FFmpegPostProcessor::concat_files(
    const std::vector<std::string>& in_files, const std::string& out_file,
    const std::vector<std::map<std::string, std::string>>& concat_opts) {
    // Validate before writing anything: no directive injection via
    // newlines/control chars in paths or raw option values, no
    // protocol URLs (see validate_concat_path).
    std::vector<std::string> cleaned;
    cleaned.reserve(in_files.size());
    for (const auto& f : in_files) {
        // Resolve relative entries against the CWD once, and
        // use that absolute path for the content check, the
        // symlink target and the -safe 0 spec alike. Checking
        // the CWD-relative path but pointing the spec (which
        // ffmpeg resolves relative to the spec's directory) at
        // concat_dir/<entry> would open a different, unchecked
        // file. Lexical only: canonicalizing would resolve a
        // planted final-component symlink past the check below.
        std::string p = validate_concat_path(f);
        std::error_code ec;
        fs::path abs = fs::absolute(fs::path(p), ec);
        cleaned.push_back(ec ? p : abs.lexically_normal().string());
    }
    validate_concat_opts(concat_opts);
    // Every entry's content is checked, not just its path: the
    // concat demuxer opens each entry with a fresh demuxer, so a
    // playlist/manifest disguised as e.g. a subtitle (evil.srt
    // holding an MPD) would follow its embedded local references.
    // A planted symlink/hardlink/non-regular entry is refused
    // for the same reason.
    for (const auto& f : cleaned) {
        if (unsafe_existing_file(f) || looks_like_ffmpeg_playlist(f)) {
            throw PostProcessingError(
                "Refusing playlist/manifest or non-regular file as "
                "concat input: " +
                f);
        }
    }

    // Claimed random spec name: never follow a pre-planted
    // symlink at the predictable out_file + ".concat" path, and
    // a counter name cannot be pre-planted to force failure.
    ClaimedTempFile spec_tmp = claim_temp_file_impl(out_file + ".concat", "spec");
    if (spec_tmp.path.empty())
        throw PostProcessingError("Unable to find a free concat spec filename for " + out_file);
    std::string concat_file = spec_tmp.path;
    TempFileGuard concat_guard(concat_file);
    write_debug("Writing concat spec to " + concat_file);

    // Prefer -safe 1: ffmpeg's safe mode only accepts relative paths
    // whose components are [A-Za-z0-9._-] and don't start with '.',
    // which real download filenames (spaces, unicode, absolute paths)
    // almost never satisfy. So point the spec at freshly created
    // symlinks with safe names next to the spec file instead of at
    // the real paths. If symlink creation is unavailable (e.g.
    // Windows without the privilege), fall back to the validated,
    // quote-escaped real paths with -safe 0.
    fs::path concat_dir = fs::path(concat_file).parent_path();
    if (concat_dir.empty()) concat_dir = ".";
    // Entries are resolved against the spec's directory, so a
    // pattern in that directory ("frame%03d/out.mp4") is part
    // of every entry path ffmpeg opens and expands there too,
    // safe alias names notwithstanding.
    if (has_image2_pattern(concat_dir.string()))
        throw PostProcessingError(
            "Refusing concat in a directory with an "
            "image-sequence pattern: " +
            concat_dir.string());
    TempFileGuard link_guard;
    std::vector<std::string> entries;
    bool safe_mode = true;
    for (size_t i = 0; i < cleaned.size() && safe_mode; ++i) {
        // cleaned[i] is already the absolute path that was
        // checked above; point the symlink at exactly that.
        fs::path abs_target = fs::path(cleaned[i]);
        std::error_code ec;
        // Preserve a sanitized extension for format probing.
        std::string ext = fs::path(cleaned[i]).extension().string();
        std::string safe_ext;
        if (ext.size() > 1 && ext.size() <= 17) {
            safe_ext = ext;
            for (size_t k = 1; k < safe_ext.size(); ++k) {
                unsigned char c = (unsigned char)safe_ext[k];
                if (!std::isalnum(c)) safe_ext.clear();
            }
        }
        bool linked = false;
        for (int attempt = 0; attempt < 100 && !linked; ++attempt) {
            // Random link name: a counter name could be
            // pre-planted 100 deep to force the -safe 0 fallback.
            std::random_device rd;
            char rand_buf[40];
            std::snprintf(rand_buf, sizeof rand_buf, "%016llx%016llx",
                          (unsigned long long)(((uint64_t)rd() << 32) | rd()),
                          (unsigned long long)(((uint64_t)rd() << 32) | rd()));
            std::string name = "ytdlp-concat-" + std::to_string(i) + "-" +
                               rand_buf + safe_ext;
            fs::path link = concat_dir / name;
            ec.clear();
            fs::create_symlink(abs_target, link, ec);
            if (!ec) {
                link_guard.add(link.string());
                entries.push_back(name);
                linked = true;
            } else if (!path_lexists(link.string())) {
                break;  // symlinks unavailable here: fall back
            }
        }
        if (!linked) safe_mode = false;
    }
    if (!safe_mode) {
        // The -safe 0 spec names the real paths, so an entry
        // whose path carries an image-sequence pattern
        // ("frame%03d.jpg", or a "%03d" directory) would make
        // the concat demuxer's fresh image2 demuxer read the
        // whole sibling sequence -- files that were never
        // checked -- instead of the one validated entry. The
        // safe-symlink names above carry no pattern, so this
        // only bites where symlinks are unavailable.
        for (const auto& f : cleaned) {
            if (has_image2_pattern(f))
                throw PostProcessingError(
                    "Refusing image-sequence pattern as concat "
                    "input without safe aliases: " +
                    f);
        }
        entries = cleaned;
    }

    std::string spec = "ffconcat version 1.0\n";
    for (size_t i = 0; i < entries.size(); ++i) {
        spec += "file " + quote_for_ffmpeg(entries[i]) + "\n";
        if (i < concat_opts.size()) {
            for (const char* directive : {"inpoint", "outpoint", "duration"}) {
                auto it = concat_opts[i].find(directive);
                if (it != concat_opts[i].end())
                    spec += std::string(directive) + " " + it->second + "\n";
            }
        }
    }
    write_text_file(concat_file, spec);
    std::vector<std::string> out_flags = stream_copy_opts(true, determine_ext(out_file).value_or(""));
    real_run_ffmpeg_trusted(
        {{concat_file,
          {"-hide_banner", "-nostdin", "-f", "concat", "-safe", safe_mode ? "1" : "0"}}},
        {{out_file, out_flags}}, {0}, concat_file);
    delete_downloaded_files({concat_file});
    concat_guard.dismiss_all();
    // link_guard removes the symlinks on scope exit, success or throw.
}


// ---- subclasses ----

namespace {

bool in_list(const std::string& s, const std::vector<std::string>& list) {
    return std::find(list.begin(), list.end(), s) != list.end();
}

std::string ext_of(const std::string& filename) {
    size_t dot = filename.find_last_of('.');
    size_t slash = filename.find_last_of("/\\");
    if (dot == std::string::npos || (slash != std::string::npos && dot < slash)) return "";
    return filename.substr(dot + 1);
}

}  // namespace

FFmpegExtractAudioPP::FFmpegExtractAudioPP(PpYdl* ydl, const std::string& preferredcodec,
                                           std::optional<double> preferredquality,
                                           bool nopostoverwrites, ProcessRunner runner)
    : FFmpegPostProcessor(ydl, "ExtractAudio", std::move(runner)),
      // Python: self.mapping = preferredcodec or 'best'.
      mapping_(preferredcodec.empty() ? "best" : preferredcodec),
      preferredquality_(preferredquality),
      nopostoverwrites_(nopostoverwrites) {}

std::vector<std::string> FFmpegExtractAudioPP::quality_args(const std::string& codec) {
    if (!preferredquality_) return {};
    double q = *preferredquality_;
    // Upstream CLI validation rejects inf/nan (int_or_none guard in
    // __init__.py); a direct PP caller passing one would otherwise
    // reach int(nan) (UB here, ValueError there) or put 'infk' /
    // 'nan' in the ffmpeg argv. Refuse instead of guessing.
    if (!std::isfinite(q))
        throw PostProcessingError("invalid audio quality: not a finite number");
    // Python f'{q}k' with q a float: 192 -> '192.0k'.
    if (q > 10) return {"-b:a", py_float_repr(q) + "k"};
    struct Limits {
        double lo, hi;
    };
    static const std::map<std::string, Limits> kLimits = {
        {"libmp3lame", {10, 0}},
        {"libvorbis", {0, 10}},
        {"aac", {0.1, 4}},
        {"libfdk_aac", {1, 5}},
    };
    auto it = kLimits.find(codec);
    if (it == kLimits.end()) return {};
    double v = it->second.hi + (it->second.lo - it->second.hi) * (q / 10);
    if (codec == "libfdk_aac") {
        // Python int(v) truncates toward zero; an out-of-int-range
        // v (absurd negative quality) is UB in a C++ cast.
        if (v < -2147483648.0 || v > 2147483647.0)
            throw PostProcessingError("invalid audio quality: out of range");
        return {"-vbr", std::to_string((int)v)};
    }
    // Python f'{v}': 5.0 -> '5.0', 0.10000000000000009 stays long.
    return {"-q:a", py_float_repr(v)};
}

void FFmpegExtractAudioPP::run_ffmpeg_audio(const std::string& path, const std::string& out_path,
                                            const std::optional<std::string>& codec,
                                            const std::vector<std::string>& more_opts) {
    std::vector<std::string> acodec_opts;
    if (codec) {
        acodec_opts = {"-acodec", *codec};
    }
    std::vector<std::string> opts = {"-vn"};
    opts.insert(opts.end(), acodec_opts.begin(), acodec_opts.end());
    opts.insert(opts.end(), more_opts.begin(), more_opts.end());
    try {
        FFmpegPostProcessor::run_ffmpeg(path, out_path, opts);
    } catch (const FFmpegPostProcessorError& err) {
        throw PostProcessingError(std::string("audio conversion failed: ") + err.what());
    }
}

std::pair<std::vector<std::string>, Value> FFmpegExtractAudioPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, true)) return {{}, info};
    std::string orig_path = info.get_string("filepath");
    std::string path = orig_path;
    std::string source_ext = info.get_string("ext");
    auto [target_format, skip_msg] = resolve_mapping(source_ext, mapping_);
    static const std::vector<std::string> kCommonAudio = [] {
        std::vector<std::string> v = media_common_audio();
        v.push_back("wma");
        return v;
    }();
    if (target_format && *target_format == "best" && in_list(source_ext, kCommonAudio)) {
        target_format = std::nullopt;
        skip_msg = "the file is already in a common audio format";
    }
    if (!target_format) {
        to_screen("Not converting audio " + orig_path + "; " + skip_msg.value_or(""));
        return {{}, info};
    }
    check_version();
    std::optional<std::string> filecodec = get_audio_codec(path);
    if (!filecodec) {
        throw PostProcessingError("WARNING: unable to obtain file audio codec with ffprobe");
    }
    std::string extension;
    // Python acodec may be None (alac/wav ACODECS entries): the
    // -acodec flag is then omitted entirely. An engaged empty
    // string would put '-acodec' '' in the ffmpeg argv.
    std::optional<std::string> acodec;
    std::vector<std::string> more_opts;
    if (*filecodec == "aac" && (*target_format == "m4a" || *target_format == "best")) {
        extension = "m4a";
        more_opts = acodecs().at("m4a").opts;
        acodec = "copy";
    } else if (*target_format == "best" || *target_format == *filecodec) {
        auto it = acodecs().find(*filecodec);
        if (it != acodecs().end()) {
            extension = it->second.ext;
            more_opts = it->second.opts;
            acodec = "copy";
        } else {
            extension = acodecs().at("mp3").ext;
            acodec = "libmp3lame";
            more_opts = {};
        }
    } else {
        auto it = acodecs().find(*target_format);
        if (it == acodecs().end()) {
            // Python raises KeyError here (the CLI FORMAT_RE check
            // normally keeps such mappings out); surface it as a
            // post-processing error, not std::out_of_range, and
            // never let the raw target reach an ffmpeg argv.
            throw PostProcessingError("unsupported audio format '" +
                                      strip_nul(*target_format) + "'");
        }
        const ACodecInfo& ac = it->second;
        extension = ac.ext;
        acodec = ac.encoder;
        more_opts = ac.opts;
        if (acodec && *acodec == "aac" && features().fdk) {
            acodec = "libfdk_aac";
            more_opts = {};
        }
    }
    more_opts = std::vector<std::string>(more_opts);
    if (!acodec || *acodec != "copy") {
        // Python replaces (not extends) more_opts with the quality
        // args, discarding the ACODECS opts when re-encoding:
        // aac loses '-f adts', m4a loses the adtstoasc bsf, and
        // alac/wav lose their '-acodec alac' / '-f wav'.
        more_opts = quality_args(acodec.value_or(""));
    }
    std::string temp_path = replace_extension(path, extension, source_ext);
    std::string new_path = temp_path;
    if (new_path == path) {
        if (acodec == "copy") {
            to_screen("Not converting audio " + orig_path + "; file is already in target format " +
                      *target_format);
            return {{}, info};
        }
        // The skip check below still looks at the historical
        // ".orig." name, but the files actually written are
        // claimed random temps.
        if (nopostoverwrites_ && file_exists(new_path) &&
            file_exists(prepend_extension(path, "orig", std::nullopt))) {
            to_screen("Post-process file " + new_path + " exists, skipping");
            return {{}, info};
        }
        orig_path = claimed_temp_path(path, "orig");
        temp_path = claimed_temp_path(path, "temp");
    }
    if (nopostoverwrites_ && file_exists(new_path) && file_exists(orig_path) &&
        new_path != path) {
        to_screen("Post-process file " + new_path + " exists, skipping");
        return {{}, info};
    }
    to_screen("Destination: " + new_path);
    TempFileGuard temp_guard;
    // Don't delete a pre-existing destination file on failure.
    if (!(temp_path == new_path && file_exists(temp_path))) temp_guard.add(temp_path);
    // The claimed ".orig" placeholder must not be left behind on
    // failure either (on success it holds the original and is
    // returned for deletion).
    if (orig_path != path) temp_guard.add(orig_path);
    run_ffmpeg_audio(path, temp_path, acodec, more_opts);
    require_written_temp(temp_path);
    replace_file(path, orig_path);
    try {
        replace_file(temp_path, new_path);
    } catch (...) {
        // Roll the original back if it was moved aside above, so a
        // failed second rename doesn't strand it at orig_path.
        if (orig_path != path && !file_exists(path) && file_exists(orig_path)) {
            std::error_code ec;
            fs::rename(orig_path, path, ec);
        }
        throw;
    }
    temp_guard.dismiss_all();  // temp_path is now new_path
    info.set("filepath", Value(new_path));
    info.set("ext", Value(extension));
    if (const Value* ft = info.find("filetime")) {
        if (ft->is_number()) {
            try_utime(new_path, (double)std::time(nullptr), ft->as_number(),
                      "Cannot update utime of audio file");
        }
    }
    return {{orig_path}, info};
}

FFmpegVideoConvertorPP::FFmpegVideoConvertorPP(PpYdl* ydl, const std::string& preferedformat,
                                               ProcessRunner runner)
    : FFmpegPostProcessor(ydl, "VideoConvertor", std::move(runner)), mapping_(preferedformat) {}

std::vector<std::string> FFmpegVideoConvertorPP::options_for(const std::string& target_ext) {
    std::vector<std::string> out = stream_copy_opts(false);
    if (target_ext == "avi") {
        out.push_back("-c:v");
        out.push_back("libxvid");
        out.push_back("-vtag");
        out.push_back("XVID");
    }
    return out;
}

std::vector<std::string> FFmpegVideoConvertorPP::options(
    const std::string& target_ext) const {
    return options_for(target_ext);
}

std::pair<std::vector<std::string>, Value> FFmpegVideoConvertorPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, true)) return {{}, info};
    std::string filename = info.get_string("filepath");
    std::string source_ext = lower_str(info.get_string("ext"));
    auto [target_ext, skip_msg] = resolve_mapping(source_ext, mapping_);
    if (skip_msg) {
        to_screen("Not " + action_ + " media file \"" + filename + "\"; " + *skip_msg);
        return {{}, info};
    }
    // Python gates the mapping with FORMAT_RE at option-parse time
    // (validate_regex in __init__.py); there is no such gate on this
    // side yet, so enforce SUPPORTED_EXTS here. The target flows
    // into the output filename/extension handed to ffmpeg: an
    // unchecked target ("..", "-y", "mkv;rm", "") must never reach
    // argv or the filesystem.
    const auto& supported = video_convertor_supported_exts();
    if (std::find(supported.begin(), supported.end(), *target_ext) == supported.end()) {
        to_screen("Not " + action_ + " media file \"" + filename +
                  "\"; unsupported target format " + *target_ext);
        return {{}, info};
    }
    std::string outpath = replace_extension(filename, *target_ext, source_ext);
    std::string action = action_ == "converting" ? "Converting" : "Remuxing";
    to_screen(action + " video from " + source_ext + " to " + *target_ext +
              "; Destination: " + outpath);
    run_ffmpeg(filename, outpath, options(*target_ext));
    info.set("filepath", Value(outpath));
    info.set("format", Value(*target_ext));
    info.set("ext", Value(*target_ext));
    return {{filename}, info};
}

FFmpegVideoRemuxerPP::FFmpegVideoRemuxerPP(PpYdl* ydl, const std::string& preferedformat,
                                           ProcessRunner runner)
    : FFmpegVideoConvertorPP(ydl, preferedformat, std::move(runner)) {
    action_ = "remuxing";
    // Python pp_key() derives "VideoRemuxer" from the class name;
    // without this, --ppa VideoRemuxer:... and the [VideoRemuxer]
    // prefix / progress-hook name never match.
    pp_name_ = "VideoRemuxer";
}

std::vector<std::string> FFmpegVideoRemuxerPP::options(
    const std::string& target_ext) const {
    return options_for(target_ext);
}

std::vector<std::string> FFmpegVideoRemuxerPP::options_for(const std::string& target_ext) {
    (void)target_ext;
    return stream_copy_opts();
}

FFmpegEmbedSubtitlePP::FFmpegEmbedSubtitlePP(PpYdl* ydl, bool already_have_subtitle,
                                             ProcessRunner runner)
    : FFmpegPostProcessor(ydl, "EmbedSubtitle", std::move(runner)),
      already_have_subtitle_(already_have_subtitle) {}

std::pair<std::vector<std::string>, Value> FFmpegEmbedSubtitlePP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, true)) return {{}, info};
    static const std::vector<std::string> kSupported = {"mp4", "mov", "m4a", "webm", "mkv", "mka"};
    if (!in_list(info.get_string("ext"), kSupported)) {
        to_screen("Subtitles can only be embedded in mp4, mov, m4a, webm, mkv, mka files");
        return {{}, info};
    }
    const Value* subtitles = info.find("requested_subtitles");
    if (!subtitles || !subtitles->is_object() || subtitles->as_object().empty()) {
        to_screen("There aren't any subtitles to embed");
        return {{}, info};
    }
    std::string filename = info.get_string("filepath");
    std::string ext = info.get_string("ext");
    std::vector<std::string> sub_langs, sub_names, sub_filenames;
    bool webm_vtt_warn = false, mp4_ass_warn = false;
    for (const auto& kv : subtitles->as_object()) {
        std::string lang = kv.first;
        const Value& sub_info = kv.second;
        std::string fp = sub_info.get_string("filepath");
        if (!file_exists(fp) || unsafe_existing_file(fp)) {
            report_warning("Skipping embedding " + lang + " subtitle because the file is missing");
            continue;
        }
        std::string sub_ext = sub_info.get_string("ext");
        if (sub_ext == "json") {
            report_warning("JSON subtitles cannot be embedded");
        } else if (ext != "webm" || (ext == "webm" && sub_ext == "vtt")) {
            sub_langs.push_back(lang);
            sub_names.push_back(sub_info.get_string("name"));
            sub_filenames.push_back(fp);
        } else {
            if (!webm_vtt_warn && ext == "webm" && sub_ext != "vtt") {
                webm_vtt_warn = true;
                report_warning("Only WebVTT subtitles can be embedded in webm files");
            }
        }
        if (!mp4_ass_warn && ext == "mp4" && sub_ext == "ass") {
            mp4_ass_warn = true;
            report_warning("ASS subtitles cannot be properly embedded in mp4 files; expect issues");
        }
    }
    if (sub_langs.empty()) return {{}, info};
    std::vector<std::string> input_files = {filename};
    input_files.insert(input_files.end(), sub_filenames.begin(), sub_filenames.end());
    std::vector<std::string> opts = stream_copy_opts(true, ext);
    opts.push_back("-map");
    opts.push_back("-0:s");
    for (size_t i = 0; i < sub_langs.size(); ++i) {
        opts.push_back("-map");
        opts.push_back(std::to_string(i + 1) + ":0");
        std::string lang_code = iso639_short2long(sub_langs[i]);
        if (lang_code.empty()) lang_code = sub_langs[i];
        opts.push_back("-metadata:s:s:" + std::to_string(i));
        opts.push_back("language=" + lang_code);
        if (!sub_names[i].empty()) {
            opts.push_back("-metadata:s:s:" + std::to_string(i));
            opts.push_back("handler_name=" + sub_names[i]);
            opts.push_back("-metadata:s:s:" + std::to_string(i));
            opts.push_back("title=" + sub_names[i]);
        }
    }
    std::string temp_filename = claimed_temp_path(filename);
    to_screen("Embedding subtitles in \"" + filename + "\"");
    TempFileGuard temp_guard(temp_filename);
    run_ffmpeg_multiple_files(input_files, temp_filename, opts);
    require_written_temp(temp_filename);
    replace_file(temp_filename, filename);
    temp_guard.dismiss_all();
    std::vector<std::string> files_to_delete =
        already_have_subtitle_ ? std::vector<std::string>{} : sub_filenames;
    return {files_to_delete, info};
}

FFmpegMetadataPP::FFmpegMetadataPP(PpYdl* ydl, bool add_metadata, bool add_chapters,
                                   Value add_infojson, ProcessRunner runner)
    : FFmpegPostProcessor(ydl, "Metadata", std::move(runner)),
      add_metadata_(add_metadata),
      add_chapters_(add_chapters),
      add_infojson_(std::move(add_infojson)) {}

std::vector<std::string> FFmpegMetadataPP::options_for(const std::string& target_ext) {
    bool audio_only = target_ext == "m4a";
    std::vector<std::string> out = stream_copy_opts(!audio_only);
    if (audio_only) {
        out.push_back("-vn");
        out.push_back("-acodec");
        out.push_back("copy");
    }
    return out;
}

std::vector<std::string> FFmpegMetadataPP::chapter_opts(const std::vector<Value>& chapters,
                                                        const std::string& metadata_filename) {
    std::string content = ";FFMETADATA1\n";
    for (const auto& chapter : chapters) {
        content += "[CHAPTER]\nTIMEBASE=1/1000\n";
        content += "START=" + std::to_string((long long)(chapter.get_number("start_time") * 1000)) + "\n";
        content += "END=" + std::to_string((long long)(chapter.get_number("end_time") * 1000)) + "\n";
        std::string title = chapter.get_string("title");
        if (!title.empty()) content += "title=" + ffmpeg_escape(title) + "\n";
    }
    write_text_file(metadata_filename, content);
    return {"-map_metadata", "1"};
}

std::vector<std::string> FFmpegMetadataPP::metadata_opts(const Value& info) {
    // Mirrors Python _get_metadata_opts (a generator there; here a vector).
    std::map<std::string, std::map<std::string, std::string>> metadata;
    auto add = [&](const std::vector<std::string>& meta_list,
                   const std::vector<std::string>& info_list) {
        // Keys: literal 'meta_' first, then variadic(info_list or meta_list).
        std::vector<std::string> keys = {"meta_"};
        const std::vector<std::string>& src = info_list.empty() ? meta_list : info_list;
        keys.insert(keys.end(), src.begin(), src.end());
        const Value* found = nullptr;
        for (const auto& key : keys) {
            const Value* v = info.find(key);
            if (v && !v->is_null()) {
                found = v;
                break;
            }
        }
        if (!found) return;
        std::string joined;
        if (found->is_array()) {
            for (const auto& item : found->as_array()) {
                if (!joined.empty()) joined += ", ";
                joined += value_to_str(item);
            }
        } else {
            joined = value_to_str(*found);
        }
        if (joined.empty()) return;
        joined = strip_nul(joined);
        for (const auto& m : meta_list) metadata["common"][m] = joined;
    };
    auto add1 = [&](const std::string& m, const std::string& i) {
        add({m}, {i});
    };
    auto addm = [&](const std::vector<std::string>& m, const std::vector<std::string>& i) {
        add(m, i);
    };
    add1("title", "track");
    add1("title", "title");
    add1("date", "upload_date");
    addm({"description", "synopsis"}, {"description"});
    addm({"purl", "comment"}, {"webpage_url"});
    add1("track", "track_number");
    addm({"artist"}, {"artist", "artists", "creator", "creators", "uploader", "uploader_id"});
    addm({"composer"}, {"composer", "composers"});
    addm({"genre"}, {"genre", "genres", "categories", "tags"});
    addm({"album"}, {"album", "series"});
    addm({"album_artist"}, {"album_artist", "album_artists"});
    add1("disc", "disc_number");
    add1("show", "series");
    add({"season_number"}, {});
    addm({"episode_id"}, {"episode", "episode_id"});
    add1("episode_sort", "episode_number");
    if (ydl_ && ydl_->has_compat_opt("embed-metadata")) {
        add1("comment", "description");
        metadata["common"].erase("synopsis");
    }
    // meta(\d+)?_(.+) fields.
    try {
        std::regex re(R"(meta(\d+)?_(.+))");
        if (info.is_object()) {
            for (const auto& kv : info.as_object()) {
                std::smatch m;
                if (std::regex_match(kv.first, m, re) && !kv.second.is_null()) {
                    std::string idx = m[1].matched ? m[1].str() : "common";
                    metadata[idx][m[2].str()] = strip_nul(value_to_str(kv.second));
                }
            }
        }
    } catch (...) {
    }
    std::vector<std::string> out = {"-write_id3v1", "1"};
    for (const auto& kv : metadata["common"]) {
        out.push_back("-metadata");
        out.push_back(kv.first + "=" + kv.second);
    }
    int stream_idx = 0;
    std::vector<const Value*> fmts;
    if (const Value* rf = info.find("requested_formats")) {
        if (rf->is_array()) {
            for (const auto& f : rf->as_array()) fmts.push_back(&f);
        }
    }
    if (fmts.empty()) fmts.push_back(&info);
    for (const Value* fmt : fmts) {
        std::string vcodec = fmt->get_string("vcodec");
        std::string acodec = fmt->get_string("acodec");
        int stream_count = (vcodec != "none" && acodec != "none") ? 2 : 1;
        // NUL cannot ride in an argv element (exec truncates at
        // it); Python's Popen raises, meta_* values above are
        // stripped the same way.
        std::string lang = strip_nul(fmt->get_string("language"));
        if (lang.size() == 3) {
            lang = lower_str(lang);
        } else {
            std::string l = iso639_short2long(lower_str(lang));
            lang = l.empty() ? lang : l;
        }
        for (int i = stream_idx; i < stream_idx + stream_count; ++i) {
            // Python: metadata[str(i)].setdefault('language', lang)
            // -- an explicit meta<i>_language wins over the
            // format's language, per stream (multi-audio: each
            // requested format advances stream_idx by its own
            // stream_count, so meta1_/meta2_ address the 2nd/3rd
            // audio stream).
            if (!lang.empty())
                metadata[std::to_string(i)].emplace("language", lang);
            for (const auto& kv : metadata[std::to_string(i)]) {
                out.push_back("-metadata:s:" + std::to_string(i));
                out.push_back(kv.first + "=" + kv.second);
            }
        }
        stream_idx += stream_count;
    }
    return out;
}

std::vector<std::string> FFmpegMetadataPP::infojson_opts(Value& info) {
    std::string infofn = info.get_string("infojson_filename");
    // An existing infojson is attached verbatim into the output:
    // a planted symlink/hardlink there would embed a private file.
    if (!infofn.empty() && file_exists(infofn) &&
        unsafe_existing_file(infofn))
        return {};
    if (infofn.empty() || !file_exists(infofn)) {
        if (!(add_infojson_.is_bool() && add_infojson_.as_bool())) return {};
        std::string base = infofn;
        if (base.empty()) {
            std::string prep = ydl_ ? ydl_->prepare_filename(info, "infojson") : "";
            std::string prep2 = ydl_ ? ydl_->prepare_filename(info, "") : "";
            base = prep;
            if (prep.empty()) {
                base = replace_extension(prep2, "info.json", info.get_string("ext"));
            }
        }
        if (ydl_ && !ydl_->ensure_dir_exists(base)) return {};
        // Claimed random temp, not the predictable "<name>.temp"
        // a planted file could occupy.
        infofn = claimed_temp_path(base, "temp");
        write_debug("Writing info-json to: " + infofn);
        Value clean = ydl_ ? ydl_->sanitize_info(info, get_param("clean_infojson", Value(true)).as_bool())
                           : info;
        write_text_file(infofn, clean.dump());
        info.set("infojson_filename", Value(infofn));
    }
    auto [old_stream, new_stream] =
        get_stream_number(info.get_string("filepath"), {"tags", "mimetype"},
                          Value("application/json"));
    std::vector<std::string> out;
    if (old_stream) {
        out.push_back("-map");
        out.push_back("-0:" + std::to_string(*old_stream));
        --new_stream;
    }
    out.push_back("-attach");
    out.push_back(ffmpeg_filename_argument(infofn));
    out.push_back("-metadata:s:" + std::to_string(new_stream));
    out.push_back("mimetype=application/json");
    out.push_back("-metadata:s:" + std::to_string(new_stream));
    out.push_back("filename=info.json");
    return out;
}

std::pair<std::vector<std::string>, Value> FFmpegMetadataPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, true)) return {{}, info};
    fixup_chapters(info);
    std::string filename = info.get_string("filepath");
    std::vector<std::string> files_to_delete;
    std::vector<std::string> options;
    std::string metadata_filename;
    // Temp files (chapter metadata, generated infojson, ffmpeg output)
    // are removed on exception/early return; on success the existing
    // delete_downloaded_files/replace path dismisses them.
    TempFileGuard temp_guard;
    if (add_chapters_) {
        const Value* chapters = info.find("chapters");
        if (chapters && chapters->is_array() && !chapters->as_array().empty()) {
            metadata_filename = claimed_temp_path(replace_extension(filename, "meta"));
            temp_guard.add(metadata_filename);
            auto co = chapter_opts(chapters->as_array(), metadata_filename);
            options.insert(options.end(), co.begin(), co.end());
            files_to_delete.push_back(metadata_filename);
        }
    }
    if (add_metadata_) {
        auto mo = metadata_opts(info);
        options.insert(options.end(), mo.begin(), mo.end());
    }
    bool add_infojson_truthy = add_infojson_.truthy();
    if (add_infojson_truthy) {
        std::string ext = info.get_string("ext");
        if (ext == "mkv" || ext == "mka") {
            std::string infojson_filename = info.get_string("infojson_filename");
            std::vector<std::string> io;
            try {
                io = infojson_opts(info);
            } catch (...) {
                // infojson_opts may have written the temp infojson
                // before failing (e.g. in get_stream_number).
                if (infojson_filename.empty()) {
                    std::string created = info.get_string("infojson_filename");
                    if (!created.empty()) temp_guard.add(created);
                }
                throw;
            }
            options.insert(options.end(), io.begin(), io.end());
            if (infojson_filename.empty()) {
                std::string created = info.get_string("infojson_filename");
                if (!created.empty()) {
                    files_to_delete.push_back(created);
                    temp_guard.add(created);
                }
            }
        } else if (add_infojson_.is_bool() && add_infojson_.as_bool()) {
            to_screen("The info-json can only be attached to mkv/mka files");
        }
    }
    if (options.empty()) {
        to_screen("There isn't any metadata to add");
        return {{}, info};
    }
    std::string temp_filename = claimed_temp_path(filename);
    to_screen("Adding metadata to \"" + filename + "\"");
    std::vector<std::string> base_opts = options_for(info.get_string("ext"));
    std::vector<std::string> all_opts = base_opts;
    all_opts.insert(all_opts.end(), options.begin(), options.end());
    std::vector<std::optional<std::string>> inputs = {filename};
    if (!metadata_filename.empty()) inputs.push_back(metadata_filename);
    std::vector<std::pair<std::optional<std::string>, std::vector<std::string>>> in_opts;
    for (const auto& p : inputs) in_opts.push_back({p, {}});
    temp_guard.add(temp_filename);
    real_run_ffmpeg(in_opts, {{temp_filename, all_opts}});
    delete_downloaded_files(files_to_delete);
    for (const auto& f : files_to_delete) temp_guard.dismiss(f);
    require_written_temp(temp_filename);
    replace_file(temp_filename, filename);
    temp_guard.dismiss(temp_filename);
    return {{}, info};
}

FFmpegMergerPP::FFmpegMergerPP(PpYdl* ydl, ProcessRunner runner)
    : FFmpegPostProcessor(ydl, "Merger", std::move(runner)) {}

std::pair<std::vector<std::string>, Value> FFmpegMergerPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, true)) return {{}, info};
    std::string filename = info.get_string("filepath");
    const Value* rfmts = info.find("requested_formats");
    std::vector<const Value*> fmts;
    if (rfmts && rfmts->is_array()) {
        for (const auto& f : rfmts->as_array()) fmts.push_back(&f);
    }
    const Value* files = info.find("__files_to_merge");
    std::vector<std::string> merge_files;
    if (files && files->is_array()) {
        for (const auto& f : files->as_array())
            merge_files.push_back(f.is_string() ? f.as_string() : std::string());
    }
    // The -map indices below address inputs by requested_formats
    // position, so the two lists must line up exactly. Python
    // KeyErrors on a missing requested_formats and ffmpeg errors
    // on a map past the last input, but an EXTRA input file is
    // silently unmapped there and then returned for deletion --
    // data loss. Refuse any mismatch (including empty: no -map
    // at all would let ffmpeg's default stream selection keep a
    // single audio stream and drop the rest) before probing or
    // running anything. "-" / "pipe:" entries are refused too:
    // real_run_ffmpeg exempts them from the regular-file check
    // for legitimate streaming callers, but a merge input is a
    // downloaded file, never stdin (e.g. via a crafted
    // --load-info-json).
    if (fmts.empty() || merge_files.size() != fmts.size()) {
        throw FFmpegPostProcessorError(
            "Cannot merge: " + std::to_string(fmts.size()) +
            " requested format(s) but " +
            std::to_string(merge_files.size()) + " file(s) to merge");
    }
    for (const std::string& f : merge_files) {
        if (f.empty() || f == "-" || f.rfind("pipe:", 0) == 0) {
            throw FFmpegPostProcessorError(
                "Cannot merge: invalid merge input file: " + f);
        }
    }
    std::string temp_filename = claimed_temp_path(filename);
    std::vector<std::string> args = {"-c", "copy"};
    int audio_streams = 0;
    for (size_t i = 0; i < fmts.size(); ++i) {
        const Value& fmt = *fmts[i];
        if (fmt.get_string("acodec") != "none") {
            args.push_back("-map");
            args.push_back(std::to_string(i) + ":a:0");
            bool aac_fixup = starts_with(fmt.get_string("protocol"), "m3u8") &&
                             get_audio_codec(fmt.get_string("filepath")) == "aac";
            if (aac_fixup) {
                args.push_back("-bsf:a:" + std::to_string(audio_streams));
                args.push_back("aac_adtstoasc");
            }
            ++audio_streams;
        }
        if (fmt.get_string("vcodec") != "none") {
            args.push_back("-map");
            args.push_back(std::to_string(i) + ":v:0");
        }
    }
    to_screen("Merging formats into \"" + filename + "\"");
    TempFileGuard temp_guard(temp_filename);
    run_ffmpeg_multiple_files(merge_files, temp_filename, args);
    require_written_temp(temp_filename);
    replace_file(temp_filename, filename);
    temp_guard.dismiss_all();
    return {merge_files, info};
}

void FFmpegFixupPostProcessor::fixup(const std::string& msg, const std::string& filename,
                                     const std::vector<std::string>& options) {
    std::string temp_filename = claimed_temp_path(filename);
    to_screen(msg + " of \"" + filename + "\"");
    TempFileGuard temp_guard(temp_filename);
    run_ffmpeg(filename, temp_filename, options);
    require_written_temp(temp_filename);
    replace_file(temp_filename, filename);
    temp_guard.dismiss_all();
}

std::pair<std::vector<std::string>, Value> FFmpegFixupStretchedPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, false, false, true)) return {{}, info};
    const Value* sr = info.find("stretched_ratio");
    if (sr && sr->is_number() && sr->as_number() != 1) {
        std::vector<std::string> opts = stream_copy_opts();
        opts.push_back("-aspect");
        opts.push_back(fmt_double(sr->as_number(), "%f"));  // upstream f"{ratio:f}"
        fixup("Fixing aspect ratio", info.get_string("filepath"), opts);
    }
    return {{}, info};
}

std::pair<std::vector<std::string>, Value> FFmpegFixupM4aPP::run_impl(Value info) {
    // Upstream: _restrict_to(images=False, video=False) -- audio only.
    if (!restrict_to(ydl_, info, false, true, false, true)) return {{}, info};
    if (info.get_string("container") == "m4a_dash") {
        std::vector<std::string> opts = stream_copy_opts();
        opts.push_back("-f");
        opts.push_back("mp4");
        fixup("Correcting container", info.get_string("filepath"), opts);
    }
    return {{}, info};
}

bool FFmpegFixupM3u8PP::needs_fixup(const Value& info) {
    std::string ext = info.get_string("ext");
    if (ext != "mp4" && ext != "m4a") return false;
    if (!starts_with(info.get_string("protocol"), "m3u8")) return false;
    Value meta;
    try {
        meta = get_metadata_object(info.get_string("filepath"));
    } catch (const PostProcessingError& e) {
        report_warning(std::string("Unable to extract metadata: ") + e.what());
        return true;
    }
    const Value* fmt = meta.find("format");
    if (!fmt || !fmt->is_object()) return false;
    // traverse_obj(..., casesense=False): the key match is
    // case-insensitive, the value comparison is exact.
    for (const auto& [key, fname] : fmt->as_object()) {
        if (lower_str(key) == "format_name") {
            return fname.is_string() && fname.as_string() == "mpegts";
        }
    }
    return false;
}

std::pair<std::vector<std::string>, Value> FFmpegFixupM3u8PP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, true)) return {{}, info};
    if (needs_fixup(info)) {
        std::vector<std::string> args = {"-f", "mp4"};
        if (get_audio_codec(info.get_string("filepath")) == "aac") {
            args.push_back("-bsf:a");
            args.push_back("aac_adtstoasc");
        }
        std::vector<std::string> opts = stream_copy_opts();
        opts.insert(opts.end(), args.begin(), args.end());
        fixup("Fixing MPEG-TS in MP4 container", info.get_string("filepath"), opts);
    }
    return {{}, info};
}

FFmpegFixupTimestampPP::FFmpegFixupTimestampPP(PpYdl* ydl, double trim, ProcessRunner runner,
                                               std::optional<std::string> ffmpeg_location)
    : FFmpegFixupPostProcessor(ydl, "FixupTimestamp", std::move(runner),
                               std::move(ffmpeg_location)),
      trim_(fmt_double(trim, "%g")) {}

std::pair<std::vector<std::string>, Value> FFmpegFixupTimestampPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, true)) return {{}, info};
    check_version();
    std::vector<std::string> opts;
    if (!features().setts) {
        report_warning("A re-encode is needed to fix timestamps in older versions of ffmpeg. "
                       "Please install ffmpeg 4.4 or later to fixup without re-encoding");
        opts = {"-vf", "setpts=PTS-STARTPTS"};
    } else {
        opts = {"-c", "copy", "-bsf", "setts=ts=TS-STARTPTS"};
    }
    std::vector<std::string> tail = stream_copy_opts(false);
    opts.insert(opts.end(), tail.begin(), tail.end());
    opts.push_back("-ss");
    opts.push_back(trim_);
    fixup("Fixing frame timestamp", info.get_string("filepath"), opts);
    return {{}, info};
}

std::pair<std::vector<std::string>, Value> FFmpegCopyStreamPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, true)) return {{}, info};
    fixup(message(), info.get_string("filepath"), stream_copy_opts());
    return {{}, info};
}

FFmpegSubtitlesConvertorPP::FFmpegSubtitlesConvertorPP(PpYdl* ydl, const std::string& format,
                                                       ProcessRunner runner)
    : FFmpegPostProcessor(ydl, "SubtitlesConvertor", std::move(runner)), format_(format) {}

std::pair<std::vector<std::string>, Value> FFmpegSubtitlesConvertorPP::run_impl(Value info) {
    const Value* subs = info.find("requested_subtitles");
    std::string new_ext = lower_str(format_);
    // Only subtitle muxers: anything else (hls, dash, ...) would
    // be passed as -f and spawn extra files.
    if (!in_list(new_ext, {"ass", "srt", "vtt", "lrc"})) {
        to_screen("Unsupported subtitle format: " + format_);
        return {{}, info};
    }
    std::string new_format = new_ext == "vtt" ? "webvtt" : new_ext;
    if (!subs || !subs->is_object()) {
        to_screen("There aren't any subtitles to convert");
        return {{}, info};
    }
    to_screen("Converting subtitles");
    std::vector<std::string> sub_filenames;
    Value subs_copy = subs->deep_copy();
    for (auto& kv : subs_copy.as_object()) {
        std::string lang = kv.first;
        Value& sub = kv.second;
        std::string fp = sub.get_string("filepath");
        if (!file_exists(fp) || unsafe_existing_file(fp)) {
            report_warning("Skipping embedding " + lang + " subtitle because the file is missing");
            continue;
        }
        std::string ext = sub.get_string("ext");
        if (ext == new_ext) {
            to_screen("Subtitle file for " + new_ext + " is already in the requested format");
            continue;
        }
        if (ext == "json") {
            to_screen("You have requested to convert json subtitles into another format, "
                      "which is currently not possible");
            continue;
        }
        std::string old_file = fp;
        sub_filenames.push_back(old_file);
        std::string new_file = replace_extension(old_file, new_ext);
        if (ext == "dfxp" || ext == "ttml" || ext == "tt") {
            report_warning("You have requested to convert dfxp (TTML) subtitles into another format, "
                           "which results in style information loss");
            std::string srt_data = dfxp2srt(read_text_file(old_file));
            std::string srt_file = claimed_temp_path(replace_extension(old_file, "srt"));
            write_text_file(srt_file, srt_data);
            old_file = srt_file;
            sub = Value::object({
                {"ext", Value("srt")},
                {"data", Value(srt_data)},
                {"filepath", Value(srt_file)},
            });
            if (new_ext == "srt") continue;
            sub_filenames.push_back(srt_file);
        }
        run_ffmpeg(old_file, new_file, {"-f", new_format});
        std::string data = read_subtitle_text_file(new_file);
        sub = Value::object({
            {"ext", Value(new_ext)},
            {"data", Value(data)},
            {"filepath", Value(new_file)},
        });
        Value* ftm = info.find("__files_to_move");
        if (ftm && ftm->is_object()) {
            const Value* orig = ftm->find(fp);
            if (orig && orig->is_string()) {
                // info['__files_to_move'][new_file] = info['__files_to_move'].pop(old_file)
                ftm->erase(fp);
                ftm->set(new_file, Value(replace_extension(orig->as_string(), new_ext)));
            }
        }
    }
    info.set("requested_subtitles", subs_copy);
    return {sub_filenames, info};
}

FFmpegSplitChaptersPP::FFmpegSplitChaptersPP(PpYdl* ydl, bool force_keyframes,
                                             ProcessRunner runner)
    : FFmpegPostProcessor(ydl, "SplitChapters", std::move(runner)),
      force_keyframes_(force_keyframes) {}

std::string FFmpegSplitChaptersPP::prepare_filename(int number, const Value& chapter,
                                                    const Value& info) {
    Value copy = info.deep_copy();
    copy.set("section_number", Value((double)number));
    // Upstream assigns chapter.get(...) unconditionally: a chapter
    // without a title yields section_title=None (rendered "NA"), it
    // does not inherit a stale section_* already on the info dict
    // (e.g. left by --download-sections).
    auto field = [&chapter](const char* key) {
        const Value* v = chapter.find(key);
        return v ? *v : Value();
    };
    copy.set("section_title", field("title"));
    copy.set("section_start", field("start_time"));
    copy.set("section_end", field("end_time"));
    return ydl_ ? ydl_->prepare_filename(copy, "chapter") : "";
}

std::pair<std::string, std::vector<std::string>>
FFmpegSplitChaptersPP::ffmpeg_args_for_chapter(int number, Value& chapter, const Value& info) {
    std::string destination = prepare_filename(number, chapter, info);
    // An empty destination (template evaluated to nothing) or "-"
    // (stdout: N chapters cannot share one stream, and the binary
    // would land on the terminal/pipe) is never a split output.
    // Upstream passes both to ffmpeg. Directory creation and the
    // chapter filepath assignment happen in run_impl only after
    // every destination has been validated, so a rejected plan
    // creates no directories and writes nothing.
    if (destination.empty() || destination == "-" ||
        destination.find('\0') != std::string::npos)
        throw PostProcessingError("Invalid chapter output filename for chapter " +
                                  std::to_string(number) + ": \"" + destination + "\"");
    // -ss/-t values are generated from validated finite numbers
    // only (see run_impl), so a chapter dict can never smuggle an
    // extra ffmpeg option (e.g. start_time="-i") into argv.
    double start = chapter.get_number("start_time");
    double end = chapter.get_number("end_time");
    return std::make_pair(destination, std::vector<std::string>{
        "-ss", py_float_repr(start), "-t", py_float_repr(end - start)});
}

std::pair<std::vector<std::string>, Value> FFmpegSplitChaptersPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, true)) return {{}, info};
    fixup_chapters(info);
    const Value* chapters = info.find("chapters");
    if (!chapters || !chapters->is_array() || chapters->as_array().empty()) {
        to_screen("Chapter information is unavailable");
        return {{}, info};
    }
    std::vector<Value> chaps = chapters->as_array();
    // Validate every interval before any output is written.
    // Upstream raises KeyError/TypeError mid-loop (after earlier
    // chapters are already split) for a missing/non-numeric bound,
    // and passes negative/zero/NaN durations straight to ffmpeg;
    // get_number() defaulting a missing bound to 0 was worse
    // (a missing end_time became a negative -t).
    for (size_t i = 0; i < chaps.size(); ++i) {
        const Value& c = chaps[i];
        const Value* start = c.is_object() ? c.find("start_time") : nullptr;
        const Value* end = c.is_object() ? c.find("end_time") : nullptr;
        bool ok = start && end && start->is_number() && end->is_number() &&
                  std::isfinite(start->as_number()) &&
                  std::isfinite(end->as_number()) &&
                  start->as_number() >= 0 && end->as_number() > start->as_number();
        if (!ok)
            throw PostProcessingError(
                "Invalid chapter interval for chapter " + std::to_string(i + 1) +
                ": start_time=" + (start ? value_to_str(*start) : std::string("<missing>")) +
                ", end_time=" + (end ? value_to_str(*end) : std::string("<missing>")));
    }
    std::string in_file = info.get_string("filepath");
    // Resolve all destinations up front: two chapters mapping to
    // the same file (template without section_number/title), or a
    // destination aliasing the input itself ("./v.mp4", a symlink
    // to it or through a symlinked parent), would otherwise
    // silently overwrite an
    // earlier chapter -- or the source every later chapter is cut
    // from. Upstream overwrites in both cases. A user template may
    // still point anywhere else (../ included); sanitizing the
    // section_title itself is prepare_filename's job.
    std::vector<std::pair<std::string, std::vector<std::string>>> plan;
    std::unordered_set<std::string> seen_dests;
    std::string in_key = in_file.empty() ? "" : path_identity_key(in_file);
    for (size_t i = 0; i < chaps.size(); ++i) {
        auto args = ffmpeg_args_for_chapter((int)i + 1, chaps[i], info);
        std::string key = path_identity_key(args.first);
        if (!in_key.empty() && key == in_key)
            throw PostProcessingError("Chapter " + std::to_string(i + 1) +
                                      " output would overwrite the input file: " +
                                      args.first);
        if (!seen_dests.insert(key).second)
            throw PostProcessingError("Chapters would overwrite the same "
                                      "output file: " +
                                      args.first);
        // An existing directory/FIFO/device at the destination is
        // never a split output; fail before any chapter is cut
        // instead of after earlier ones. An existing regular file
        // is overwritten (upstream -y behaviour) via temp+rename,
        // and a symlink name is replaced, not followed.
        std::error_code ec;
        auto st = fs::symlink_status(args.first, ec);
        if (!ec && st.type() != fs::file_type::not_found &&
            !fs::is_regular_file(st) && !fs::is_symlink(st))
            throw PostProcessingError("Chapter " + std::to_string(i + 1) +
                                      " output is not a regular file: " +
                                      args.first);
        plan.push_back(std::move(args));
    }
    for (size_t i = 0; i < plan.size(); ++i) {
        // Upstream crashes unpacking the None returned here;
        // failing loudly beats silently dropping the chapter.
        if (ydl_ && !ydl_->ensure_dir_exists(plan[i].first))
            throw PostProcessingError("Unable to create directory for chapter " +
                                      std::to_string(i + 1) + ": " + plan[i].first);
        chaps[i].set("filepath", Value(plan[i].first));
    }
    TempFileGuard keyframe_guard;
    if (force_keyframes_ && chaps.size() > 1) {
        std::vector<double> starts;
        for (const auto& c : chaps) starts.push_back(c.get_number("start_time"));
        in_file = force_keyframes(in_file, starts);
        if (in_file != info.get_string("filepath")) keyframe_guard.add(in_file);
    }
    to_screen("Splitting video by chapters; " + std::to_string(chaps.size()) + " chapters found");
    for (size_t i = 0; i < plan.size(); ++i) {
        to_screen("Chapter " + fmt_double((double)i + 1, "%03d") +
                  "; Destination: " + plan[i].first);
        real_run_ffmpeg({{in_file, plan[i].second}}, {{plan[i].first, stream_copy_opts()}});
    }
    if (in_file != info.get_string("filepath")) {
        delete_downloaded_files({in_file});
        keyframe_guard.dismiss_all();
    }
    info.set("chapters", Value(chaps));
    return {{}, info};
}

FFmpegThumbnailsConvertorPP::FFmpegThumbnailsConvertorPP(PpYdl* ydl, const std::string& format,
                                                         ProcessRunner runner)
    : FFmpegPostProcessor(ydl, "ThumbnailsConvertor", std::move(runner)), mapping_(format) {}

bool FFmpegThumbnailsConvertorPP::is_webp(const std::string& path) {
    return imghdr_what(path) == "webp";
}

void FFmpegThumbnailsConvertorPP::fixup_webp(Value& info, int idx) {
    const Value* thumbs = info.find("thumbnails");
    if (!thumbs || !thumbs->is_array() || thumbs->as_array().empty()) return;
    int i = idx < 0 ? (int)thumbs->as_array().size() + idx : idx;
    if (i < 0 || i >= (int)thumbs->as_array().size()) return;
    Value& thumb = const_cast<Value&>(thumbs->as_array()[(size_t)i]);
    std::string thumbnail_filename = thumb.get_string("filepath");
    // A planted symlink/FIFO/hardlink thumbnail must not be
    // read or renamed over before the unsafe check runs.
    if (thumbnail_filename.empty() ||
        unsafe_existing_file(thumbnail_filename))
        return;
    std::string thumb_ext = ext_of(thumbnail_filename);
    if (!thumb_ext.empty()) {
        if (lower_str(thumb_ext) != "webp" && imghdr_what(thumbnail_filename) == "webp") {
            to_screen("Correcting thumbnail \"" + thumbnail_filename + "\" extension to webp");
            std::string webp_filename = replace_extension(thumbnail_filename, "webp");
            if (unsafe_existing_file(webp_filename)) return;
            // Already-exists avoidance: a user's own cover.webp
            // must not be overwritten by the rename (upstream
            // os.replace clobbers it). Rename to a claimed random
            // .webp sibling instead; the caller tracks the new
            // filepath, so embedding/conversion still work.
            {
                std::error_code ec;
                if (fs::exists(webp_filename, ec)) {
                    ClaimedTempFile claimed = claim_temp_file(webp_filename, "webp");
                    if (claimed.path.empty()) return;
                    std::error_code rec;
                    fs::remove(claimed.path, rec);
                    webp_filename = claimed.path;
                }
            }
            replace_file(thumbnail_filename, webp_filename);
            thumb.set("filepath", Value(webp_filename));
            Value* ftm = info.find("__files_to_move");
            if (ftm && ftm->is_object()) {
                const Value* orig = ftm->find(thumbnail_filename);
                if (orig && orig->is_string()) {
                    ftm->erase(thumbnail_filename);
                    ftm->set(webp_filename, Value(replace_extension(orig->as_string(), "webp")));
                }
            }
        }
    }
}

std::vector<std::string> FFmpegThumbnailsConvertorPP::options_for(const std::string& target_ext) {
    std::vector<std::string> out = {"-update", "1"};
    if (target_ext == "jpg") {
        out.push_back("-bsf:v");
        out.push_back("mjpeg2jpeg");
    }
    return out;
}

std::string FFmpegThumbnailsConvertorPP::convert_thumbnail(const std::string& thumbnail_filename,
                                                           const std::string& target_ext) {
    // The target extension selects the muxer: only image formats,
    // never e.g. "hls"/"dash" segment-spawning muxers.
    static const std::vector<std::string> kImageExts = {
        "jpg", "jpeg", "png", "webp", "gif", "bmp", "avif", "tiff", "tif"};
    if (!in_list(lower_str(target_ext), kImageExts))
        throw PostProcessingError("Unsupported thumbnail format: " + target_ext);
    if (unsafe_existing_file(thumbnail_filename))
        throw PostProcessingError("Refusing to convert a non-regular "
                                  "thumbnail file: " +
                                  thumbnail_filename);
    std::string out_filename = replace_extension(thumbnail_filename, target_ext);
    to_screen("Converting thumbnail \"" + thumbnail_filename + "\" to " + target_ext);
    std::string source_ext = lower_str(ext_of(thumbnail_filename));
    std::vector<std::string> in_opts;
    // GIF/AVIF use their own demuxers: forcing image2 on AVIF
    // fails with an unknown codec, and neither expands an
    // image sequence. Other still-image formats get image2
    // with -pattern_type none (no sequence expansion).
    if (source_ext != "gif" && source_ext != "avif") {
        in_opts = {"-f", "image2", "-pattern_type", "none"};
    }
    real_run_ffmpeg({{thumbnail_filename, in_opts}}, {{out_filename, options_for(target_ext)}});
    return out_filename;
}

std::pair<std::vector<std::string>, Value> FFmpegThumbnailsConvertorPP::run_impl(Value info) {
    std::vector<std::string> files_to_delete;
    bool has_thumbnail = false;
    const Value* thumbs = info.find("thumbnails");
    std::vector<Value> thumbs_copy;
    if (thumbs && thumbs->is_array()) thumbs_copy = thumbs->as_array();
    for (size_t idx = 0; idx < thumbs_copy.size(); ++idx) {
        Value& thumbnail_dict = thumbs_copy[idx];
        std::string original_thumbnail = thumbnail_dict.get_string("filepath");
        if (original_thumbnail.empty()) continue;
        has_thumbnail = true;
        // fixup_webp works on the live info dict; emulate by operating
        // on a temp copy and writing back.
        Value tmp_info = info.deep_copy();
        fixup_webp(tmp_info, (int)idx);
        const Value* fixed = tmp_info.find("thumbnails");
        if (fixed && fixed->is_array() && idx < fixed->as_array().size()) {
            thumbnail_dict = fixed->as_array()[idx];
            info.set("thumbnails", tmp_info.find("thumbnails") ? *tmp_info.find("thumbnails") : Value());
            if (const Value* ftm = tmp_info.find("__files_to_move")) {
                info.set("__files_to_move", *ftm);
            }
        }
        original_thumbnail = thumbnail_dict.get_string("filepath");
        std::string thumbnail_ext = lower_str(ext_of(original_thumbnail));
        if (thumbnail_ext == "jpeg") thumbnail_ext = "jpg";
        auto [target_ext, skip_msg] = resolve_mapping(thumbnail_ext, mapping_);
        if (skip_msg) {
            to_screen("Not converting thumbnail \"" + original_thumbnail + "\"; " + *skip_msg);
            continue;
        }
        std::string converted = convert_thumbnail(original_thumbnail, *target_ext);
        thumbnail_dict.set("filepath", Value(converted));
        files_to_delete.push_back(original_thumbnail);
        Value* ftm = info.find("__files_to_move");
        if (ftm && ftm->is_object()) {
            const Value* orig = ftm->find(original_thumbnail);
            if (orig && orig->is_string()) {
                ftm->set(converted, Value(replace_extension(orig->as_string(), *target_ext)));
            }
        }
    }
    info.set("thumbnails", Value(thumbs_copy));
    if (!has_thumbnail) {
        to_screen("There aren't any thumbnails to convert");
    }
    return {files_to_delete, info};
}

FFmpegConcatPP::FFmpegConcatPP(PpYdl* ydl, bool only_multi_video, ProcessRunner runner)
    : FFmpegPostProcessor(ydl, "Concat", std::move(runner)), only_multi_video_(only_multi_video) {}

std::vector<std::string> FFmpegConcatPP::get_codecs(const std::string& file) {
    Value meta = get_metadata_object(file);
    std::vector<std::string> codecs;
    const Value* streams = meta.find("streams");
    if (streams && streams->is_array()) {
        for (const auto& s : streams->as_array()) {
            std::string c = s.get_string("codec_name");
            if (!c.empty()) codecs.push_back(c);
        }
    }
    write_debug("Codecs = " + [&] {
        std::string j;
        for (size_t i = 0; i < codecs.size(); ++i) {
            if (i) j += ", ";
            j += codecs[i];
        }
        return j;
    }());
    return codecs;
}

std::vector<std::string> FFmpegConcatPP::concat_files_checked(
    const std::vector<std::string>& in_files, const std::string& out_file) {
    if (ydl_ && !ydl_->ensure_dir_exists(out_file)) return {};
    if (in_files.size() == 1) {
        // The single-file move gets the same check as a concat
        // entry: renaming a planted symlink/hardlink or a
        // disguised playlist onto the output would hand the
        // next stage an unchecked file.
        if (unsafe_existing_file(in_files[0]) ||
            looks_like_ffmpeg_playlist(in_files[0])) {
            throw PostProcessingError(
                "Refusing playlist/manifest or non-regular file as "
                "concat input: " +
                in_files[0]);
        }
        std::error_code ec;
        auto rp1 = fs::canonical(in_files[0], ec);
        auto rp2 = fs::canonical(out_file, ec);
        if (!ec && rp1 != rp2) {
            to_screen("Moving \"" + in_files[0] + "\" to \"" + out_file + "\"");
        }
        replace_file(in_files[0], out_file);
        return {};
    }
    std::vector<std::vector<std::string>> codec_sets;
    for (const auto& f : in_files) codec_sets.push_back(get_codecs(f));
    std::sort(codec_sets.begin(), codec_sets.end());
    codec_sets.erase(std::unique(codec_sets.begin(), codec_sets.end()), codec_sets.end());
    if (codec_sets.size() > 1) {
        throw PostProcessingError(
            "The files have different streams/codecs and cannot be concatenated. "
            "Either select different formats or --recode-video them to a common format");
    }
    to_screen("Concatenating " + std::to_string(in_files.size()) + " files; Destination: " + out_file);
    concat_files(in_files, out_file);
    return in_files;
}

std::pair<std::vector<std::string>, Value> FFmpegConcatPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, false)) return {{}, info};
    const Value* entries = info.find("entries");
    std::vector<Value> entries_arr;
    if (entries && entries->is_array()) entries_arr = entries->as_array();
    if (entries_arr.empty() ||
        (only_multi_video_ && info.get_string("_type") != "multi_video")) {
        return {{}, info};
    }
    // traverse_obj(entries, (..., lambda k, v: k == 'requested_downloads' and len(v) > 1))
    for (const auto& e : entries_arr) {
        const Value* rd = e.find("requested_downloads");
        if (rd && rd->is_array() && rd->as_array().size() > 1) {
            throw PostProcessingError(
                "Concatenation is not supported when downloading multiple separate formats");
        }
    }
    std::vector<std::string> in_files;
    for (const auto& e : entries_arr) {
        const Value* rd = e.find("requested_downloads");
        if (rd && rd->is_array() && !rd->as_array().empty()) {
            in_files.push_back(rd->as_array()[0].get_string("filepath"));
        }
    }
    if (in_files.size() < entries_arr.size()) {
        throw PostProcessingError("Aborting concatenation because some downloads failed");
    }
    std::vector<std::string> exts;
    for (const auto& e : entries_arr) {
        const Value* rd = e.find("requested_downloads");
        if (rd && rd->is_array() && !rd->as_array().empty()) {
            exts.push_back(rd->as_array()[0].get_string("ext"));
        } else {
            exts.push_back(e.get_string("ext"));
        }
    }
    std::sort(exts.begin(), exts.end());
    exts.erase(std::unique(exts.begin(), exts.end()), exts.end());
    Value ie_copy = Value::object({{"ext", Value(exts.size() == 1 ? exts[0] : "mkv")}});
    if (info.is_object()) {
        for (const auto& kv : info.as_object()) {
            if (!ie_copy.contains(kv.first)) ie_copy.set(kv.first, kv.second);
        }
    }
    if (ydl_) {
        Value pl = ydl_->playlist_infodict(info);
        if (pl.is_object()) {
            for (const auto& kv : pl.as_object()) {
                if (!ie_copy.contains(kv.first)) ie_copy.set(kv.first, kv.second);
            }
        }
    }
    std::string out_file = ydl_ ? ydl_->prepare_filename(ie_copy, "pl_video") : "";
    std::vector<std::string> files_to_delete = concat_files_checked(in_files, out_file);
    info.set("requested_downloads",
             Value::array({Value::object({{"filepath", Value(out_file)},
                                          {"ext", Value(ie_copy.get_string("ext"))}})}));
    return {files_to_delete, info};
}

}  // namespace ytdlp
