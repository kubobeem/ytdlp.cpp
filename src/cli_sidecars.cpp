// Subtitle / thumbnail sidecars for the CLI. See cli_sidecars.hpp.
#include "cli_sidecars.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <random>
#include <regex>
#include <set>
#include <thread>
#include <utility>

#include "iso639_map.hpp"      // iso639_short2long (full ISO639Utils map)
#include "pp_ffmpeg.hpp"       // looks_like_ffmpeg_playlist
#include "process_runner.hpp"  // run_process (ffmpeg execution)
#include "utils_networking.hpp"  // strip_sensitive_headers_cross_origin
#include "subtitle_convert.hpp"  // pure vtt/srt/ttml conversion
#include "downloader_youtube_live_chat.hpp"  // live_chat protocol FD
#include "extractor_net.hpp"  // FetchRequest (POST-capable deps.fetch)

#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>
#endif
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#endif

namespace ytdlp {
namespace {

std::string lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}
std::string fstr(const Value& v, const std::string& key) {
    const Value* f = v.find(key);
    return (f && f->is_string()) ? f->as_string() : "";
}
double fnum(const Value& v, const std::string& key) {
    const Value* f = v.find(key);
    return (f && f->is_number()) ? f->as_number() : 0;
}

// Keep only [A-Za-z0-9._-] (language tags, ids, extensions come
// from the site; they must never become path separators).
std::string sanitize_token(std::string s, size_t cap = 64) {
    for (char& c : s) {
        unsigned char u = static_cast<unsigned char>(c);
        if (!std::isalnum(u) && c != '.' && c != '_' && c != '-') c = '_';
    }
    while (!s.empty() && (s.front() == '.' || s.front() == '-'))
        s.erase(s.begin());
    if (s.size() > cap) s.resize(cap);
    return s;
}
std::string sanitize_ext(std::string s) {
    s = lower(sanitize_token(s, 16));
    s.erase(std::remove(s.begin(), s.end(), '.'), s.end());
    return s;
}

// "dir/name.mp4" -> "dir/name"; "dir/name" -> "dir/name".
std::string stem_of(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    size_t dot = path.rfind('.');
    if (dot != std::string::npos && dot > 0 &&
        (slash == std::string::npos || dot > slash + 1))
        return path.substr(0, dot);
    return path;
}
std::string ext_of(const std::string& path) {
    size_t slash = path.find_last_of("/\\");
    size_t dot = path.rfind('.');
    if (dot == std::string::npos ||
        (slash != std::string::npos && dot < slash))
        return "";
    return lower(path.substr(dot + 1));
}

// Image extension handling, shared by ffmpeg_convert and the
// embed path so the lists cannot drift apart again (the
// embed thumbnail list lacked the pattern-refusal fallback
// the convert input had, so img%03d.jxl embedded into mkv
// expanded the sequence). Every extension ffmpeg's image2
// demuxer claims (dpx/exr/jls included -- "frame%03d.exr"
// expanded like .jpg), not just common thumbnail formats.
bool is_image2_ext(const std::string& ext) {
    static const std::set<std::string> kImageExts = {
        "jpg", "jpeg", "png", "webp", "bmp", "tif", "tiff",
        "ppm", "pgm", "pbm", "pam", "pnm", "qoi", "tga",
        "dpx", "exr", "jls", "jxs", "ljpg", "pcx", "pfm",
        "pgmyuv", "phm", "sgi", "jp2", "j2c", "j2k", "xwd",
        "sun", "ras", "rs", "im1", "im8", "im24", "sunras",
        "vbn", "xbm", "xface", "pix", "y", "hdr", "wbmp",
        // mng was in neither list: frame%03d -> out.mng
        // expanded the sequence outside the claimed temp.
        "mng"};
    return kImageExts.count(ext) != 0;
}
// Still-image output extensions: image2 plus the own-muxer
// formats. -update 1 writes exactly one file for these.
bool is_image_out_ext(const std::string& ext) {
    if (is_image2_ext(ext)) return true;
    return ext == "avif" || ext == "heic" || ext == "heif" ||
           ext == "jxl";
}
// True when an image input must be refused: its extension is
// not forced through image2 -pattern_type none and is not a
// GIF/AVIF own demuxer (those reject pattern_type and do not
// expand sequences), yet the path carries a %<digits>d
// sequence pattern ffmpeg would expand (heic/jxl/...).
// "%%" is a literal percent.
bool image_pattern_refused(const std::string& path) {
    std::string ext = ext_of(path);
    if (is_image2_ext(ext) || ext == "gif" || ext == "avif")
        return false;
    for (size_t k = 0; k < path.size(); ++k) {
        if (path[k] != '%') continue;
        if (k + 1 < path.size() && path[k + 1] == '%') {
            ++k;
            continue;
        }
        size_t j = k + 1;
        while (j < path.size() &&
               std::isdigit(static_cast<unsigned char>(path[j])))
            ++j;
        if (j < path.size() && path[j] == 'd') return true;
    }
    return false;
}

bool exists_path(const std::string& path) {
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}
void remove_quiet(const std::string& path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

// True when `path` already exists as something an output must
// never be written through or replaced onto: a symlink, FIFO,
// device, socket, directory, or a regular file with more than
// one hard link (writing/replacing it would truncate or hijack
// the victim file sharing the inode). A missing path is safe.
bool unsafe_existing_output(const std::string& path) {
#if defined(__unix__) || defined(__APPLE__)
    struct stat st {};
    if (::lstat(path.c_str(), &st) != 0) return errno != ENOENT;
    if (!S_ISREG(st.st_mode)) return true;
    return st.st_nlink > 1;
#else
    std::error_code ec;
    auto status = std::filesystem::symlink_status(path, ec);
    if (status.type() == std::filesystem::file_type::not_found)
        return false;
    if (ec || !std::filesystem::is_regular_file(status)) return true;
    ec.clear();
    auto links = std::filesystem::hard_link_count(path, ec);
    return !ec && links > 1;
#endif
}

// Random sibling temp name preserving the extension (ffmpeg picks
// the muxer from it): "out.mp4" -> "out.tmp-<rand>.mp4".  Only
// the basename is altered: stripping '%' from the whole stem
// rewrote a directory component ("shots%03d/out.mp4" claimed
// its temp in a different directory) and left a pattern
// extension ("img.%03d") in place, so the temp itself stayed
// an image2 pattern.  On POSIX a backslash is a filename
// character, not a separator; on Windows, Cygwin and MSYS2
// it does separate (native ffmpeg resolves it that way),
// so "shots%03d\out.mp4" must keep its directory there --
// MSYS2/Cygwin were missing here, unlike pp_ffmpeg, so
// their temps were claimed under a '%'-stripped, usually
// nonexistent directory.
std::string random_temp_sibling(const std::string& path) {
    static std::atomic<unsigned long long> counter{0};
    std::random_device rd;
    char buf[48];
    std::snprintf(buf, sizeof buf, ".tmp-%016llx%llu",
                  (unsigned long long)(((uint64_t)rd() << 32) | rd()),
                  counter.fetch_add(1, std::memory_order_relaxed));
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
    // A '%' in the basename would make the claimed temp an
    // image2 pattern: ffmpeg writes the expanded sequence
    // next to it and the claimed file stays empty.
    std::string clean, clean_ext;
    for (char c : stem)
        if (c != '%') clean += c;
    for (char c : ext)
        if (c != '%') clean_ext += c;
    // Keep the basename inside NAME_MAX (see pp_ffmpeg).
    if (clean_ext.size() > 32) clean_ext.clear();
    size_t suffix_len = std::strlen(buf) + clean_ext.size();
    if (clean.size() + suffix_len > 240) {
        // Bounded well under 240 by buf; guard anyway so
        // the cut can never underflow.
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

// A claimed temp output: created empty with O_EXCL under a random
// name so ffmpeg -y truncates our inode, never a pre-planted
// symlink/FIFO/hardlink. Removed on scope exit unless dismiss()ed
// after a successful replace.
struct TempOutput {
    std::string path;
#if defined(__unix__) || defined(__APPLE__)
    dev_t dev{};
    ino_t ino{};
    bool have_id = false;
#endif
    TempOutput() = default;
    TempOutput(const TempOutput&) = delete;
    TempOutput& operator=(const TempOutput&) = delete;
    ~TempOutput() {
        if (!path.empty()) remove_quiet(path);
    }
    void dismiss() { path.clear(); }
};

// MSYS2/Cygwin: a restrictive umask makes the claimed temp
// (and the private temp dir) read-only at creation, and
// fchmod on the read-only inode does not reliably clear it,
// so ffmpeg reopening the temp is refused.  Create with a
// sane umask there instead; mode bits are synthesised
// (noacl) anyway, privacy is the directory ACL.
// (MsysUmaskGuard itself lives in process_runner.hpp --
// one definition, reentrant; see there.)

bool create_temp_output(const std::string& dest, TempOutput& tmp) {
    for (int attempt = 0; attempt < 100; ++attempt) {
        std::string cand = random_temp_sibling(dest);
#if defined(__unix__) || defined(__APPLE__)
        MsysUmaskGuard umask_guard;
        // 0666: same umask-derived mode ffmpeg would create.
        int fd = ::open(cand.c_str(),
                        O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                        0666);
        if (fd < 0) {
            if (errno == EEXIST) continue;
            return false;
        }
        struct stat st {};
        bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
                  st.st_nlink == 1;
        // Restrictive umask (0277/0777) strips owner write
        // from the claimed temp, and ffmpeg reopening it is
        // refused: restore owner rw on the inode, keeping
        // group/other bits umask-derived (see pp_ffmpeg).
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
        if (::close(fd) != 0) ok = false;
        if (!ok) {
            remove_quiet(cand);
            return false;
        }
        tmp.path = cand;
        tmp.dev = st.st_dev;
        tmp.ino = st.st_ino;
        tmp.have_id = true;
        return true;
#elif defined(_WIN32)
        HANDLE h = CreateFileA(cand.c_str(), GENERIC_WRITE, 0, nullptr,
                               CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (h == INVALID_HANDLE_VALUE) {
            if (GetLastError() == ERROR_FILE_EXISTS) continue;
            return false;
        }
        CloseHandle(h);
        tmp.path = cand;
        return true;
#else
        if (exists_path(cand)) continue;
        std::ofstream fp(cand, std::ios::binary);
        if (!fp) return false;
        fp.close();
        tmp.path = cand;
        return true;
#endif
    }
    return false;
}

// After ffmpeg ran: the temp must still be the single-link
// regular file we claimed (same inode), with content.
bool temp_output_intact(const TempOutput& tmp) {
#if defined(__unix__) || defined(__APPLE__)
    struct stat st {};
    if (::lstat(tmp.path.c_str(), &st) != 0) return false;
    return S_ISREG(st.st_mode) && st.st_nlink == 1 && st.st_size > 0 &&
           (!tmp.have_id || (st.st_dev == tmp.dev && st.st_ino == tmp.ino));
#else
    std::error_code ec;
    auto size = std::filesystem::file_size(tmp.path, ec);
    return !ec && size > 0 && !unsafe_existing_output(tmp.path);
#endif
}

// Stream-copy `from` into the claimed temp `staging` (never opens
// the final destination). Both ends are verified regular
// single-link files before any byte moves.
bool copy_into_temp(const std::string& from, const TempOutput& staging) {
#if defined(__unix__) || defined(__APPLE__)
    int in = ::open(from.c_str(), O_RDONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    if (in < 0) return false;
    int out = ::open(staging.path.c_str(),
                     O_WRONLY | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC);
    bool ok = out >= 0;
    struct stat st {};
    if (ok && (::fstat(in, &st) != 0 || !S_ISREG(st.st_mode))) ok = false;
    if (ok && (::fstat(out, &st) != 0 || !S_ISREG(st.st_mode) ||
               st.st_nlink != 1 ||
               (staging.have_id &&
                (st.st_dev != staging.dev || st.st_ino != staging.ino)) ||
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
    if (unsafe_existing_output(from) ||
        unsafe_existing_output(staging.path))
        return false;
    std::ifstream in(from, std::ios::binary);
    std::ofstream out(staging.path, std::ios::binary | std::ios::trunc);
    if (!in || !out) return false;
    out << in.rdbuf();
    out.close();
    return static_cast<bool>(out);
#endif
}

// Replace `to` with the claimed temp `from`: rename first; the
// cross-device / Windows fallback copies into a fresh claimed
// staging file next to `to` and renames that over it, so the
// destination itself is never opened for writing. A destination
// that exists as a symlink/FIFO/device/hardlink is refused
// outright, on both paths, re-checked before the final rename.
bool replace_file_checked(const std::string& from, const std::string& to) {
    if (from == to) return true;
    if (unsafe_existing_output(to)) return false;
    std::error_code ec;
    std::filesystem::rename(from, to, ec);
    if (!ec) return true;
    TempOutput staging;
    if (!create_temp_output(to, staging)) return false;
    if (!copy_into_temp(from, staging) || !temp_output_intact(staging))
        return false;
    if (unsafe_existing_output(to)) return false;
    ec.clear();
    std::filesystem::rename(staging.path, to, ec);
    if (!ec) {
        staging.dismiss();
        remove_quiet(from);
        return true;
    }
    // Windows rename() will not replace an existing destination:
    // move it aside to a random unused name, rename staging in,
    // restore the original on failure.
    if (!exists_path(to) || unsafe_existing_output(to)) return false;
    std::string backup;
    for (int attempt = 0; attempt < 100; ++attempt) {
        std::string cand = random_temp_sibling(to);
        std::error_code bec;
        auto status = std::filesystem::symlink_status(cand, bec);
        if (status.type() == std::filesystem::file_type::not_found) {
            backup = cand;
            break;
        }
    }
    if (backup.empty()) return false;
    ec.clear();
    std::filesystem::rename(to, backup, ec);
    if (ec) return false;
    ec.clear();
    std::filesystem::rename(staging.path, to, ec);
    if (ec) {
        std::error_code rec;
        std::filesystem::rename(backup, to, rec);  // restore original
        return false;
    }
    staging.dismiss();
    remove_quiet(backup);
    remove_quiet(from);
    return true;
}

// Write `data` to `path` without writing through a pre-planted
// symlink/FIFO/hardlink: open non-blocking without O_TRUNC,
// verify via fstat a regular single-link inode, then truncate.
bool write_file_no_follow(const std::string& path, const std::string& data) {
#if defined(__unix__) || defined(__APPLE__)
    int fd = ::open(path.c_str(),
                    O_WRONLY | O_CREAT | O_NONBLOCK | O_NOFOLLOW | O_CLOEXEC,
                    0644);
    if (fd < 0) return false;
    struct stat st {};
    bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
              st.st_nlink == 1 && ::ftruncate(fd, 0) == 0;
    size_t off = 0;
    while (ok && off < data.size()) {
        ssize_t n = ::write(fd, data.data() + off, data.size() - off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) { ok = false; break; }
        off += static_cast<size_t>(n);
    }
    if (::close(fd) != 0) ok = false;
    return ok;
#else
    if (unsafe_existing_output(path)) return false;
    std::ofstream fp(path, std::ios::binary | std::ios::trunc);
    fp << data;
    fp.close();
    return static_cast<bool>(fp);
#endif
}

std::map<std::string, std::string> sidecar_headers(const Value& info,
                                                   const Value& entry) {
    // Info-level http_headers are scoped to the info origin
    // (webpage/original/format URL): a subtitle/thumbnail URL
    // on another origin must not receive Authorization/Cookie
    // etc.  Entry-level headers are scoped to the entry URL
    // itself and pass as-is.  No known info origin strips the
    // sensitive info headers (fail-closed).
    std::string entry_url = fstr(entry, "url");
    std::string info_url = fstr(info, "webpage_url");
    if (info_url.empty()) info_url = fstr(info, "original_url");
    if (info_url.empty()) info_url = fstr(info, "url");
    std::map<std::string, std::string> info_headers;
    if (const Value* h = info.find("http_headers");
        h && h->is_object())
        for (const auto& [k, v] : h->as_object())
            if (v.is_string()) info_headers[k] = v.as_string();
    std::map<std::string, std::string> headers =
        strip_sensitive_headers_cross_origin(info_headers, info_url,
                                             entry_url);
    if (const Value* h = entry.find("http_headers");
        h && h->is_object())
        for (const auto& [k, v] : h->as_object())
            if (v.is_string()) headers[k] = v.as_string();
    return headers;
}

bool http_url(const std::string& url) {
    std::string u = lower(url.substr(0, 8));
    return u.rfind("http://", 0) == 0 || u.rfind("https://", 0) == 0;
}

// Cumulative --max-filesize budget shared by every sidecar of
// one item (subtitles + thumbnails together, not each).
struct SidecarBudget {
    std::optional<std::int64_t> limit;
    std::int64_t used = 0;
    std::int64_t remaining() const {
        return limit ? *limit - used : -1;
    }
};

std::int64_t file_size_or_zero(const std::string& path) {
    std::error_code ec;
    auto size = std::filesystem::file_size(path, ec);
    return ec ? 0 : static_cast<std::int64_t>(size);
}

// Charge an already-present sidecar file against the budget.
void account_existing(SidecarBudget& budget, const std::string& path) {
    budget.used += file_size_or_zero(path);
}

// A conversion replaces orig with converted: charge the size
// delta, and refuse (removing converted, keeping orig) when
// the result would push the sidecars over the limit.
bool account_converted(SidecarBudget& budget, const std::string& orig,
                       const std::string& converted) {
    std::int64_t delta =
        file_size_or_zero(converted) - file_size_or_zero(orig);
    if (budget.limit && budget.used + delta > *budget.limit) {
        remove_quiet(converted);
        return false;
    }
    budget.used += delta;
    return true;
}

// Download url to path via the CLI deps (cookies/redirects are the
// deps' business). Refuses non-HTTP(S) URLs and targets that
// already exist as a symlink/FIFO/device/hardlink, so the deps'
// writer can never be aimed through a planted path.  Under a
// size limit the transfer is capped at the remaining budget.
bool download_sidecar(const Value& info, const Value& entry,
                      const std::string& path, const CliDeps& deps,
                      SidecarBudget& budget) {
    std::string url = fstr(entry, "url");
    if (!http_url(url) || unsafe_existing_output(path) ||
        (!deps.download_file && !deps.download_file_capped))
        return false;
    if (budget.limit && budget.remaining() < 0) return false;
    std::optional<std::int64_t> bytes;
    try {
        if (budget.limit && deps.download_file_capped) {
            bytes = deps.download_file_capped(
                url, sidecar_headers(info, entry), path,
                [](std::int64_t, std::int64_t) {}, -1,
                budget.remaining(), nullptr);
        } else if (deps.download_file) {
            bytes = deps.download_file(
                url, sidecar_headers(info, entry), path,
                [](std::int64_t, std::int64_t) {});
        }
    } catch (...) {
        bytes = std::nullopt;
    }
    if (!bytes || (budget.limit && *bytes > budget.remaining())) {
        remove_quiet(path);
        return false;
    }
    budget.used += *bytes;
    return true;
}

// youtube_live_chat[_replay] subtitle entries are not a plain file
// at entry['url'] (that is the watch page): they need the
// YoutubeLiveChatFD acquisition loop (continuation paging), like
// upstream's dl() dispatch. Fetching the URL directly used to save
// the watch-page HTML as the .json subtitle. The FD gets the
// remaining sidecar budget as max_filesize and a UrlOpener over
// deps.fetch (the only CLI transport that carries a POST body).
bool download_live_chat_sidecar(const Value& info, const Value& entry,
                                const std::string& path,
                                const CliOptions& opts,
                                const CliDeps& deps,
                                SidecarBudget& budget,
                                std::ostream& out, std::ostream& err) {
    if (!deps.fetch || unsafe_existing_output(path)) return false;
    if (budget.limit && budget.remaining() < 0) return false;
    Value sub = entry.deep_copy();
    if (fstr(sub, "video_id").empty())
        sub.set("video_id", Value(fstr(info, "id")));
    Value headers = Value::object({});
    for (const auto& [k, v] : sidecar_headers(info, entry))
        headers.set(k, Value(v));
    sub.set("http_headers", headers);
    Value params = Value::object({});
    if (budget.limit)
        params.set("max_filesize", Value((double)budget.remaining()));
    params.set("fragment_retries", Value(opts.fragment_retries));
    // Inner HttpFD layer: 5xx/transport retries (fragment_retries
    // above covers HTTPError escaping the fragment download).
    params.set("retries", Value(opts.retries));
    params.set("skip_download", Value(opts.skip_download));
    YdlHooks hooks;
    hooks.to_screen = [&out](const std::string& m) { out << m << "\n"; };
    hooks.report_warning = [&err](const std::string& m) {
        err << "WARNING: " << m << "\n";
    };
    hooks.report_error = [&err](const std::string& m) {
        err << "ERROR: " << m << "\n";
    };
    UrlOpener urlopen = [&deps](const Request& req) {
        FetchRequest fetch_req;
        fetch_req.url = req.url();
        if (req.data())
            fetch_req.data =
                std::string(req.data()->begin(), req.data()->end());
        for (const auto& [k, v] : req.headers().items())
            fetch_req.headers[k] = v;
        auto res = deps.fetch(fetch_req);
        if (!res || res->failed)
            throw DownloadError("failed to fetch " + req.url());
        return std::make_shared<Response>(
            std::vector<uint8_t>(res->content.begin(),
                                 res->content.end()),
            res->final_url.empty() ? req.url() : res->final_url,
            std::vector<std::pair<std::string, std::string>>{}, 200);
    };
    bool ok = false;
    try {
        YoutubeLiveChatFD fd(hooks, params, urlopen);
        ok = fd.real_download(path, sub);
    } catch (const std::exception& e) {
        err << "ERROR: " << e.what() << "\n";
        ok = false;
    }
    if (!ok) {
        remove_quiet(path);
        remove_quiet(path + ".part");
        return false;
    }
    std::int64_t bytes = file_size_or_zero(path);
    if (budget.limit && bytes > budget.remaining()) {
        remove_quiet(path);
        return false;
    }
    budget.used += bytes;
    return true;
}

// ---- ffmpeg runner -------------------------------------------------
// A local path handed to ffmpeg must not be reinterpreted as a
// protocol or an option (same rule as cli.cpp), and ffmpeg
// itself must not run in the download directory: a planted
// ffmpeg.exe there was found first by CreateProcess, and any
// cwd-relative config/library lookup would read attacker
// files.  Paths are therefore made absolute and ffmpeg runs
// through the shared process runner (stdin from /dev/null,
// bare-name lookup next to our exe then PATH -- never the
// cwd --, tree kill on Ctrl-C / timeout) with its cwd in a
// fresh private temp directory.
std::string ffmpeg_local_path(const std::string& path) {
    if (path.empty()) return path;
    std::error_code ec;
    std::filesystem::path abs = std::filesystem::absolute(path, ec);
    if (!ec && !abs.empty())
        return child_native_path(abs.string());
    if (path.find('/') != std::string::npos ||
        path.find('\\') != std::string::npos)
        return path;
    if (path[0] == '-' || path.find(':') != std::string::npos)
        return "./" + path;
    return path;
}

struct PrivateTempDir {
    std::string path;
    PrivateTempDir() {
        std::error_code ec;
        std::filesystem::path base =
            std::filesystem::temp_directory_path(ec);
        if (ec) return;
        static std::atomic<unsigned long long> counter{0};
        std::random_device rd;
        for (int attempt = 0; attempt < 100; ++attempt) {
            char name[64];
            std::snprintf(name, sizeof name, "ytdlp-sidecar-%016llx%llu",
                          (unsigned long long)(((uint64_t)rd() << 32) | rd()),
                          counter.fetch_add(1, std::memory_order_relaxed));
            std::filesystem::path cand = base / name;
#if defined(__unix__) || defined(__APPLE__)
            // mkdir with 0700 directly: create-then-chmod
            // from a permissive mode would leave a window
            // where the directory is world-traversable and
            // another user can plant files in ffmpeg's cwd.
            // EEXIST (pre-planted name) retries with a fresh
            // random name, never uses the planted directory.
            MsysUmaskGuard umask_guard;
            if (::mkdir(cand.c_str(), 0700) == 0) {
                struct stat st {};
                // The umask can only strip bits from 0700,
                // never add group/other access, so chmod-ing
                // back to exactly 0700 opens no permissive
                // window -- it only restores owner bits a
                // restrictive umask removed (0277 leaves
                // 0500, 0777 leaves 0000). Without it the
                // exact-0700 check below refused every
                // directory under such a umask, and with it
                // every ffmpeg conversion. On MSYS2 this is
                // best effort (see below).
                ::chmod(cand.c_str(), 0700);
#if (defined(__CYGWIN__) || defined(__MSYS__))
                // MSYS2 mounts are noacl by default: mode bits
                // are synthesised (0755/0777 whatever mkdir
                // asked for) and chmod does not touch the
                // ACL, so the exact-0700 check below would
                // refuse every directory and with it every
                // ffmpeg run.  Privacy there is the temp
                // directory's ACL inheritance, as on native
                // Windows; the exclusive mkdir under a random
                // name is what keeps a planted directory out.
                if (::lstat(cand.c_str(), &st) == 0 &&
                    S_ISDIR(st.st_mode)) {
#else
                if (::lstat(cand.c_str(), &st) == 0 &&
                    S_ISDIR(st.st_mode) &&
                    st.st_uid == ::getuid() &&
                    (st.st_mode & 0777) == 0700) {
#endif
                    path = cand.string();
                    return;
                }
                std::error_code rec;
                std::filesystem::remove_all(cand, rec);
                return;  // created but not private: fail closed
            }
            if (errno != EEXIST) return;
#else
            // create_directory fails when the name is taken, so
            // a pre-planted directory (or symlink) is never used.
            if (std::filesystem::create_directory(cand, ec) && !ec) {
                std::filesystem::permissions(
                    cand, std::filesystem::perms::owner_all,
                    std::filesystem::perm_options::replace, ec);
#if !defined(_WIN32)
                if (ec) {
                    std::error_code rec;
                    std::filesystem::remove_all(cand, rec);
                    return;  // not private: fail closed
                }
#else
                // On Windows permissions() only toggles the
                // read-only attribute (meaningless on a
                // directory) and cannot express privacy;
                // that comes from the temp directory's ACL
                // inheritance.  Failing closed on its error
                // would refuse every ffmpeg run instead.
                ec.clear();
#endif
                path = cand.string();
                return;
            }
            ec.clear();
#endif
        }
    }
    ~PrivateTempDir() {
        if (!path.empty()) {
            std::error_code ec;
            std::filesystem::remove_all(path, ec);
        }
    }
    PrivateTempDir(const PrivateTempDir&) = delete;
    PrivateTempDir& operator=(const PrivateTempDir&) = delete;
};

bool run_ffmpeg(const std::vector<std::string>& args,
                std::chrono::milliseconds timeout,
                std::string* diag = nullptr) {
    // No process-global umask guard here: holding 0077 for
    // the whole run (up to 30 min) leaked into unrelated
    // threads creating files meanwhile. The child gets a
    // sane umask child-side at spawn (process_runner), and
    // PrivateTempDir guards only its own mkdir.
    PrivateTempDir workdir;
    if (workdir.path.empty()) {
        if (diag) *diag = "private temp dir unavailable";
        return false;
    }
    std::vector<std::string> full = {"ffmpeg", "-nostdin", "-y",
                                     "-loglevel", "error"};
    full.insert(full.end(), args.begin(), args.end());
    ProcessOptions opts;
    opts.cwd = child_native_path(workdir.path);
    opts.max_output_bytes = 1u << 20;  // diagnostics only
    opts.max_stderr_bytes = 1u << 20;
    opts.timeout = timeout;
    ProcessResult r = run_process(full, opts);
    if (diag && (r.returncode != 0 || r.timed_out))
        *diag = "ffmpeg exit " + std::to_string(r.returncode) +
                (r.spawn_errno
                     ? " spawn errno " +
                           std::to_string(r.spawn_errno % 1000) +
                           " stage " +
                           std::to_string(r.spawn_errno / 1000) +
                           " " +
                           std::strerror(r.spawn_errno % 1000)
                     : "") +
                (r.timed_out ? " (timed out)" : "") +
                (r.stderr_text.empty()
                     ? ""
                     : ": " + r.stderr_text.substr(0, 200));
    return r.returncode == 0 && !r.timed_out;
}

// max_output, when set, bounds the converted file inside
// ffmpeg (-fs max+1) and is verified after: a conversion
// must not expand past the caller's remaining budget on disk
// and only be measured (and rejected) afterwards.
bool ffmpeg_convert(const std::string& in_path, const std::string& out_path,
                    const std::vector<std::string>& extra = {},
                    std::optional<std::int64_t> max_output = std::nullopt) {
    // Refuse a planted output (symlink/FIFO/device/hardlink) and a
    // playlist/manifest disguised as the input: its demuxer would
    // follow embedded local-file references even with the file-only
    // protocol whitelist.
    if (unsafe_existing_output(out_path)) return false;
    // The output extension selects the muxer: .m3u8/.mpd would
    // spawn segment files at predictable names.
    static const std::set<std::string> kBadOutExts = {
        "m3u8", "mpd", "hls", "dash", "segment", "tee", "image2", "mpjpeg"};
    if (kBadOutExts.count(ext_of(out_path))) return false;
    // A planted symlink/hardlink/FIFO input must not be read
    // through (an existing sidecar is reused without download,
    // so its path may not be a file we wrote).
    if (unsafe_existing_output(in_path)) return false;
    if (looks_like_ffmpeg_playlist(in_path)) return false;
    // ffmpeg -y writes to a claimed random temp sibling, never
    // directly to out_path; the result is renamed over it only
    // after the temp is verified intact. On failure out_path and
    // any pre-existing file there are left untouched.
    TempOutput tmp;
    if (!create_temp_output(out_path, tmp)) return false;
    std::vector<std::string> args = {"-protocol_whitelist", "file"};
    // Image inputs: force the image2 demuxer with
    // -pattern_type none so a thumbnail named img%03d.jpg does
    // not read the whole sequence. (pattern_type alone is
    // rejected by the webp/gif demuxers; GIF/AVIF use their own
    // demuxers, which do not expand sequences.)
    if (is_image2_ext(ext_of(in_path))) {
        args.insert(args.end(), {"-f", "image2", "-pattern_type", "none"});
    } else if (image_pattern_refused(in_path)) {
        return false;
    }
    args.insert(args.end(), {"-i", ffmpeg_local_path(in_path)});
    args.insert(args.end(), extra.begin(), extra.end());
    // Image output: -update 1 writes exactly one file. Without
    // it the image2 muxer treats the output as a sequence
    // (pattern names spawn siblings -- a pattern directory
    // like "frame%03d/out.exr" expands to frame001/... --
    // and multi-frame inputs write frame after frame into
    // the claimed temp). Same full image2 extension list
    // as the input side, plus the own-muxer still formats.
    if (is_image_out_ext(ext_of(out_path)))
        args.insert(args.end(), {"-update", "1"});
    // Negative cap = budget already spent: clamp to 0 (-fs 1)
    // instead of leaving ffmpeg uncapped; the size check
    // below then rejects any output.
    if (max_output) {
        std::int64_t clamped = std::max<std::int64_t>(*max_output, 0);
        std::int64_t cap =
            clamped < (std::int64_t)4e18 ? clamped + 1 : clamped;
        args.insert(args.end(), {"-fs", std::to_string(cap)});
    }
    args.push_back(ffmpeg_local_path(tmp.path));
    // Subtitle/thumbnail conversion is small; bound it well
    // below the runner default so a hung ffmpeg cannot wedge
    // the sidecar stage.
    if (!run_ffmpeg(args, std::chrono::minutes(30)) ||
        !temp_output_intact(tmp))
        return false;
    if (max_output && file_size_or_zero(tmp.path) > *max_output)
        return false;
    if (!replace_file_checked(tmp.path, out_path)) return false;
    tmp.dismiss();
    return true;
}

// ---- subtitle selection --------------------------------------------
// Available languages: manual first (when requested), automatic
// captions fill the gaps, mirroring yt-dlp's process_subtitles.
struct AvailableSubs {
    std::vector<std::string> langs;  // insertion order
    std::map<std::string, const Value*> formats;
    std::vector<std::string> manual_langs;
};

AvailableSubs available_subs(const Value& info, const CliOptions& opts) {
    AvailableSubs av;
    auto add = [&](const char* key, bool manual) {
        const Value* subs = info.find(key);
        if (!subs || !subs->is_object()) return;
        for (const auto& [lang, formats] : subs->as_object()) {
            if (!formats.is_array() || formats.as_array().empty()) continue;
            if (manual) av.manual_langs.push_back(lang);
            if (!av.formats.count(lang)) {
                av.langs.push_back(lang);
                av.formats[lang] = &formats;
            }
        }
    };
    if (effective_write_subs(opts)) add("subtitles", true);
    if (opts.write_auto_subs) add("automatic_captions", false);
    return av;
}

std::vector<std::string> requested_langs(const AvailableSubs& av,
                                         const CliOptions& opts,
                                         std::string* error) {
    if (opts.all_subs) return av.langs;
    if (!opts.sub_langs.empty()) {
        std::vector<std::string> requested;
        auto add_unique = [&](const std::string& lang) {
            if (std::find(requested.begin(), requested.end(), lang) ==
                requested.end())
                requested.push_back(lang);
        };
        for (std::string val : opts.sub_langs) {
            val = trim(val);
            if (val.empty()) continue;
            bool discard = val.front() == '-';
            if (discard) val = val.substr(1);
            std::vector<std::string> matched;
            if (val == "all") {
                matched = av.langs;
            } else {
                if (val.size() > 256) {
                    *error = "subtitle language pattern too long: " + val;
                    return {};
                }
                try {
                    std::regex re(val, std::regex::icase);
                    for (const auto& lang : av.langs)
                        if (std::regex_match(lang, re)) matched.push_back(lang);
                } catch (const std::regex_error&) {
                    *error = "wrong regex for --sub-langs: " + val;
                    return {};
                }
            }
            if (discard) {
                for (const auto& lang : matched)
                    requested.erase(
                        std::remove(requested.begin(), requested.end(), lang),
                        requested.end());
            } else {
                for (const auto& lang : matched) add_unique(lang);
            }
        }
        return requested;
    }
    // Default chain, exactly yt-dlp's process_subtitles: 'en' in
    // manual, manual startswith 'en' (case-sensitive, so 'eng'
    // counts and 'EN-US' does not), 'en' in all, all startswith
    // 'en', first manual, first available.
    auto has = [](const std::vector<std::string>& langs,
                  const std::string& want) {
        return std::find(langs.begin(), langs.end(), want) != langs.end();
    };
    auto first_en_prefix = [](const std::vector<std::string>& langs) {
        for (const auto& lang : langs)
            if (lang.rfind("en", 0) == 0) return lang;
        return std::string();
    };
    if (has(av.manual_langs, "en")) return {"en"};
    if (std::string c = first_en_prefix(av.manual_langs); !c.empty())
        return {c};
    if (has(av.langs, "en")) return {"en"};
    if (std::string c = first_en_prefix(av.langs); !c.empty())
        return {c};
    if (!av.manual_langs.empty()) return {av.manual_langs.front()};
    if (!av.langs.empty()) return {av.langs.front()};
    return {};
}

const Value* pick_sub_format(const Value& formats, const std::string& query,
                             bool* matched) {
    const auto& arr = formats.as_array();
    *matched = true;
    // yt-dlp splits on '/' only: no trim/lower, ext compared
    // exactly, and an empty query matches nothing (warning +
    // last format), it does not mean 'best'.
    std::vector<std::string> preference;
    size_t pos = 0;
    while (pos <= query.size()) {
        size_t slash = query.find('/', pos);
        preference.push_back(query.substr(pos, slash - pos));
        if (slash == std::string::npos) break;
        pos = slash + 1;
    }
    for (const auto& ext : preference) {
        if (ext == "best") return &arr.back();
        for (auto it = arr.rbegin(); it != arr.rend(); ++it)
            if (fstr(*it, "ext") == ext) return &*it;
    }
    *matched = false;
    return &arr.back();
}

bool convertible_sub_ext(const std::string& ext) {
    // dfxp/ttml/tt convert through dfxp2srt (upstream
    // FFmpegSubtitlesConvertorPP does the same before ffmpeg).
    return ext == "vtt" || ext == "srt" || ext == "ass" || ext == "ssa" ||
           ext == "dfxp" || ext == "ttml" || ext == "tt";
}

// Pure text conversion first (no ffmpeg needed, and the only path
// for TTML inputs); false means "fall back to ffmpeg".
bool pure_convert_subtitle(const std::string& in_path,
                           const std::string& out_path,
                           const std::string& from_ext,
                           const std::string& to_ext,
                           std::optional<std::int64_t> cap) {
    // Same planted-file guards as the ffmpeg path: a reused
    // sidecar path may be a symlink/hardlink/FIFO we did not
    // write, and reading it through would leak the target into
    // the converted output. Oversized inputs fall back to the
    // capped ffmpeg path instead of an unbounded in-memory read.
    if (unsafe_existing_output(in_path) ||
        unsafe_existing_output(out_path))
        return false;
    if (file_size_or_zero(in_path) > (std::int64_t{64} << 20))
        return false;
    std::ifstream in(in_path, std::ios::binary);
    if (!in) return false;
    std::string data((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
    if (in.bad()) return false;
    auto converted = convert_subtitles_pure(data, from_ext, to_ext);
    if (!converted) return false;
    if (cap && static_cast<std::int64_t>(converted->size()) > *cap)
        return false;
    return write_file_no_follow(out_path, *converted);
}

int write_subtitles(const Value& info, const std::string& media_path,
                    const CliOptions& opts, const CliDeps& deps,
                    std::ostream& out, std::ostream& err, SidecarFiles* files,
                    SidecarBudget& budget) {
    if (!effective_write_subs(opts) && !opts.write_auto_subs)
        return 0;
    AvailableSubs av = available_subs(info, opts);
    if (av.langs.empty()) {
        err << "WARNING: no subtitles available for the requested "
               "languages (see --list-subs)\n";
        return 0;
    }
    std::string error;
    std::vector<std::string> langs = requested_langs(av, opts, &error);
    if (!error.empty()) {
        err << "ERROR: " << error << "\n";
        return 1;
    }
    if (langs.empty()) {
        err << "WARNING: no subtitles match --sub-langs (see "
               "--list-subs)\n";
        return 0;
    }
    std::string joined;
    for (size_t i = 0; i < langs.size(); ++i)
        joined += (i ? ", " : "") + langs[i];
    out << "[info] Downloading subtitles: " << joined << "\n";
    std::string stem = stem_of(media_path);
    std::string convert = lower(opts.convert_subs);
    int rc = 0;
    for (const auto& lang : langs) {
        bool matched = true;
        const Value* entry =
            pick_sub_format(*av.formats[lang], opts.sub_format, &matched);
        std::string ext = sanitize_ext(fstr(*entry, "ext"));
        if (ext.empty()) ext = "vtt";
        std::string name = fstr(*entry, "name");
        if (!matched)
            err << "WARNING: no subtitle format matching \""
                << opts.sub_format << "\" for language " << lang
                << ", using " << ext << "\n";
        std::string path =
            stem + "." + sanitize_token(lang) + "." + ext;
        if (exists_path(path) && unsafe_existing_output(path)) {
            // Never reuse a planted symlink/FIFO/hardlink as the
            // subtitle: converting or embedding it would read a
            // private file into the output.
            err << "ERROR: refusing to reuse existing subtitle file "
                   "(not a plain file): "
                << path << "\n";
            rc = 1;
            continue;
        }
        if (exists_path(path) && !opts.force_overwrites &&
            opts.files.overwrites != CliOverwrites::NoForce) {
            out << "[info] Video subtitle " << lang << "." << ext
                << " is already present\n";
            account_existing(budget, path);
        } else {
            out << "[info] Writing video subtitles to: " << path << "\n";
            bool ok = false;
            const Value* data = entry->find("data");
            if (data && data->is_string()) {
                // Inline subtitle data is extractor-controlled
                // too: it counts against the same budget.
                if (!budget.limit ||
                    static_cast<std::int64_t>(data->as_string().size()) <=
                        budget.remaining()) {
                    ok = write_file_no_follow(path, data->as_string());
                    if (ok)
                        budget.used +=
                            static_cast<std::int64_t>(data->as_string().size());
                }
            } else {
                // --sleep-subtitles: yt-dlp sleeps immediately
                // before each subtitle download (not for an
                // already-present file or inline data, above).
                if (opts.sleep_interval_subtitles > 0) {
                    out << "[download] Sleeping "
                        << opts.sleep_interval_subtitles
                        << " seconds ...\n";
                    std::this_thread::sleep_for(
                        std::chrono::duration<double>(
                            opts.sleep_interval_subtitles));
                }
                std::string entry_protocol = fstr(*entry, "protocol");
                if (entry_protocol == "youtube_live_chat" ||
                    entry_protocol == "youtube_live_chat_replay") {
                    ok = download_live_chat_sidecar(info, *entry, path,
                                                    opts, deps, budget,
                                                    out, err);
                } else {
                    ok = download_sidecar(info, *entry, path, deps,
                                          budget);
                }
            }
            if (!ok) {
                err << "ERROR: unable to download video subtitles for '"
                    << lang << "'\n";
                rc = 1;
                continue;
            }
        }
        if (!convert.empty() && convert != "none" && convert != ext) {
            if (!convertible_sub_ext(ext)) {
                err << "WARNING: cannot convert " << ext
                    << " subtitles to " << convert << "; keeping " << path
                    << "\n";
            } else {
                std::string converted =
                    stem + "." + sanitize_token(lang) + "." + convert;
                std::optional<std::int64_t> convert_cap;
                if (budget.limit)
                    convert_cap = std::max<std::int64_t>(
                        0, file_size_or_zero(path) + budget.remaining());
                if ((pure_convert_subtitle(path, converted, ext, convert,
                                           convert_cap) ||
                     ffmpeg_convert(path, converted, {}, convert_cap)) &&
                    account_converted(budget, path, converted)) {
                    remove_quiet(path);
                    path = converted;
                    ext = convert;
                    // SubtitlesConvertor replaces the sub dict
                    // wholesale upstream, dropping 'name'; a
                    // later EmbedSubtitle then sets no
                    // handler_name/title. Mirror that.
                    name.clear();
                    out << "[SubtitlesConvertor] Converting subtitles to "
                        << path << "\n";
                } else {
                    err << "WARNING: subtitle conversion to " << convert
                        << " failed (is ffmpeg installed?); keeping " << path
                        << "\n";
                }
            }
        }
        files->subtitles.push_back({lang, ext, path, name});
    }
    return rc;
}

// ---- thumbnails ------------------------------------------------------
// YoutubeDL._sort_thumbnails: ascending (preference, width, height,
// id, url), with missing preference/width/height as -1 and missing
// id as ''. Best is therefore the last entry -- NOT the largest
// area: a high-preference small thumbnail beats a huge one, and
// width outranks height lexicographically.
double thumb_num_or(const Value& t, const char* key, double fallback) {
    const Value* f = t.find(key);
    return (f && f->is_number()) ? f->as_number() : fallback;
}
void sort_thumbnails_like_upstream(std::vector<const Value*>& thumbs) {
    std::stable_sort(thumbs.begin(), thumbs.end(),
                     [](const Value* a, const Value* b) {
                         double pa = thumb_num_or(*a, "preference", -1);
                         double pb = thumb_num_or(*b, "preference", -1);
                         if (pa != pb) return pa < pb;
                         double wa = thumb_num_or(*a, "width", -1);
                         double wb = thumb_num_or(*b, "width", -1);
                         if (wa != wb) return wa < wb;
                         double ha = thumb_num_or(*a, "height", -1);
                         double hb = thumb_num_or(*b, "height", -1);
                         if (ha != hb) return ha < hb;
                         std::string ia = fstr(*a, "id");
                         std::string ib = fstr(*b, "id");
                         if (ia != ib) return ia < ib;
                         return fstr(*a, "url") < fstr(*b, "url");
                     });
}

std::string thumbnail_ext(const Value& thumb) {
    std::string ext = sanitize_ext(fstr(thumb, "ext"));
    if (ext.empty()) {
        std::string url = fstr(thumb, "url");
        size_t q = url.find_first_of("?#");
        ext = sanitize_ext(ext_of(url.substr(0, q)));
    }
    static const std::set<std::string> kKnown = {
        "jpg", "jpeg", "png", "webp", "gif", "bmp", "avif"};
    return kKnown.count(ext) ? ext : "jpg";
}

int write_thumbnails(const Value& info, const std::string& media_path,
                     const CliOptions& opts, const CliDeps& deps,
                     std::ostream& out, std::ostream& err,
                     SidecarFiles* files, SidecarBudget& budget) {
    if (!opts.write_thumbnail && !opts.write_all_thumbnails &&
        !opts.embed_thumbnail)
        return 0;
    const Value* thumbs = info.find("thumbnails");
    std::vector<const Value*> usable;
    if (thumbs && thumbs->is_array())
        for (const auto& t : thumbs->as_array())
            if (http_url(fstr(t, "url"))) usable.push_back(&t);
    if (usable.empty()) {
        // Single-thumbnail infos carry only "thumbnail".
        std::string url = fstr(info, "thumbnail");
        if (http_url(url)) {
            static thread_local Value single;
            single = Value::object({{"url", Value(url)}});
            usable.push_back(&single);
        }
    }
    if (usable.empty()) {
        err << "WARNING: there are no thumbnails to download\n";
        return 0;
    }
    // Upstream sorts ascending and writes best-first (reversed);
    // a single thumbnail is the last of the sorted list.
    sort_thumbnails_like_upstream(usable);
    const Value* best = usable.back();
    std::vector<std::pair<const Value*, size_t>> wanted;
    if (opts.write_all_thumbnails) {
        for (size_t i = usable.size(); i-- > 0;)
            wanted.emplace_back(usable[i], i);
    } else {
        wanted.emplace_back(best, usable.size() - 1);
    }
    std::string stem = stem_of(media_path);
    std::string convert = lower(opts.convert_thumbnails);
    int rc = 0;
    for (size_t i = 0; i < wanted.size(); ++i) {
        const Value& thumb = *wanted[i].first;
        std::string ext = thumbnail_ext(thumb);
        std::string path = stem + ".";
        if (opts.write_all_thumbnails && wanted.size() > 1) {
            std::string id = sanitize_token(fstr(thumb, "id"));
            // _sanitize_thumbnails assigns missing ids by sorted index.
            path += (id.empty() ? std::to_string(wanted[i].second) : id) + ".";
        }
        path += ext;
        if (exists_path(path) && unsafe_existing_output(path)) {
            err << "ERROR: refusing to reuse existing thumbnail file "
                   "(not a plain file): "
                << path << "\n";
            if (!opts.write_all_thumbnails) rc = 1;
            continue;
        }
        if (exists_path(path) && !opts.force_overwrites &&
            opts.files.overwrites != CliOverwrites::NoForce) {
            out << "[info] Video thumbnail is already present: " << path
                << "\n";
            account_existing(budget, path);
        } else {
            out << "[info] Writing video thumbnail to: " << path << "\n";
            if (!download_sidecar(info, thumb, path, deps, budget)) {
                err << "WARNING: unable to download video thumbnail\n";
                if (!opts.write_all_thumbnails) rc = 1;
                continue;
            }
        }
        if (!convert.empty() && convert != "none" && convert != ext &&
            !(convert == "jpg" && ext == "jpeg")) {
            std::string converted = stem_of(path) + "." + convert;
            std::optional<std::int64_t> convert_cap;
            if (budget.limit)
                convert_cap = std::max<std::int64_t>(
                    0, file_size_or_zero(path) + budget.remaining());
            if (converted != path &&
                ffmpeg_convert(path, converted, {}, convert_cap) &&
                account_converted(budget, path, converted)) {
                remove_quiet(path);
                path = converted;
                out << "[ThumbnailsConvertor] Converting thumbnail to "
                    << path << "\n";
            } else if (converted != path) {
                err << "WARNING: thumbnail conversion to " << convert
                    << " failed (is ffmpeg installed?); keeping " << path
                    << "\n";
            }
        }
        files->thumbnails.push_back(path);
        if (&thumb == best) files->thumbnail = path;
    }
    if (files->thumbnail.empty() && !files->thumbnails.empty())
        files->thumbnail = files->thumbnails.back();
    return rc;
}

// EmbedSubtitle's language tag: ISO639Utils.short2long(lang) or
// lang, i.e. the full 188-entry 639-1 -> 639-2/T map keyed on the
// first two characters ("en-US"/"fil"/"english" -> eng/fin/eng),
// falling back to the tag itself ("und", "yue", "x-klingon").
// ffmpeg wants ISO 639-2 here; a bare 2-letter code is silently
// dropped by the mp4 muxer, so every mapped language must go
// through the table, not just a common subset. Two deliberate
// hardenings over upstream, neither reachable for well-formed
// BCP 47 tags: the lookup is case-insensitive (upstream passes
// "EN" through verbatim), and the fallback keeps only
// [A-Za-z0-9-] so an extractor-controlled tag cannot smuggle
// '=' / newline / NUL into the -metadata value. The value is a
// single argv element ("language=<tag>") either way; no shell
// or option injection is possible through it.
std::string lang_metadata(const std::string& lang) {
    std::string mapped = iso639_short2long(lower(lang));
    if (!mapped.empty()) return mapped;
    std::string code;
    for (char c : lang) {
        unsigned char u = static_cast<unsigned char>(c);
        if (std::isalnum(u) || c == '-') code += c;
    }
    while (!code.empty() && code.front() == '-') code.erase(code.begin());
    while (!code.empty() && code.back() == '-') code.pop_back();
    if (code.size() > 35) code.resize(35);  // longest BCP 47 tag
    return code;
}

// Metadata values are single argv elements ("title=<name>"), so
// a leading '-' or embedded '=' cannot become an option; only
// NUL must go, as execve would silently truncate the value
// there (upstream's subprocess raises instead).
std::string metadata_value(const std::string& value) {
    std::string out = value;
    out.erase(std::remove(out.begin(), out.end(), '\0'), out.end());
    return out;
}

}  // namespace

bool sidecars_requested(const CliOptions& opts) {
    return effective_write_subs(opts) || opts.write_auto_subs ||
           opts.write_thumbnail || opts.write_all_thumbnails ||
           opts.embed_thumbnail;
}

std::string format_subtitles_table(const Value& info) {
    std::string out;
    auto section = [&](const char* key, const char* title) {
        const Value* subs = info.find(key);
        if (!subs || !subs->is_object() || subs->as_object().empty())
            return;
        out += std::string("[info] Available ") + title + ":\n";
        out += "Language Name Formats\n";
        for (const auto& [lang, formats] : subs->as_object()) {
            std::string name, exts;
            if (formats.is_array())
                for (const auto& f : formats.as_array()) {
                    if (name.empty()) name = fstr(f, "name");
                    std::string ext = fstr(f, "ext");
                    if (!ext.empty() &&
                        exts.find(ext) == std::string::npos)
                        exts += (exts.empty() ? "" : ", ") + ext;
                }
            out += lang + " " + (name.empty() ? "-" : name) + " " + exts +
                   "\n";
        }
    };
    section("automatic_captions", "automatic captions");
    section("subtitles", "subtitles");
    if (out.empty()) out = "[info] No subtitles available\n";
    return out;
}

std::string format_thumbnails_table(const Value& info) {
    const Value* thumbs = info.find("thumbnails");
    if (!thumbs || !thumbs->is_array() || thumbs->as_array().empty()) {
        std::string url = fstr(info, "thumbnail");
        if (url.empty()) return "[info] No thumbnails available\n";
        return "[info] Available thumbnails:\nID Width Height URL\n"
               "0 - - " +
               url + "\n";
    }
    std::string out = "[info] Available thumbnails:\nID Width Height URL\n";
    std::vector<const Value*> sorted;
    for (const auto& t : thumbs->as_array()) sorted.push_back(&t);
    sort_thumbnails_like_upstream(sorted);
    size_t i = 0;
    for (const Value* tp : sorted) {
        const Value& t = *tp;
        std::string id = fstr(t, "id");
        if (id.empty()) id = std::to_string(i);
        auto dim = [&](const char* key) {
            double v = fnum(t, key);
            return v > 0 ? std::to_string(static_cast<long long>(v))
                         : std::string("-");
        };
        out += id + " " + dim("width") + " " + dim("height") + " " +
               fstr(t, "url") + "\n";
        ++i;
    }
    return out;
}

int write_sidecars(const Value& info, const std::string& media_path,
                   const CliOptions& opts, const CliDeps& deps,
                   std::ostream& out, std::ostream& err,
                   SidecarFiles* files, std::int64_t* bytes_written) {
    SidecarFiles local;
    if (!files) files = &local;
    SidecarBudget budget;
    budget.limit = opts.max_filesize;
    int rc = write_subtitles(info, media_path, opts, deps, out, err, files,
                             budget);
    rc |= write_thumbnails(info, media_path, opts, deps, out, err, files,
                           budget);
    if (bytes_written) *bytes_written = budget.used;
    return rc;
}

int embed_sidecars(const std::string& media_path, const SidecarFiles& files,
                   const CliOptions& opts, std::ostream& out,
                   std::ostream& err) {
    bool want_subs = opts.embed_subs && !files.subtitles.empty();
    bool want_thumb = opts.embed_thumbnail && !files.thumbnail.empty();
    if (!want_subs && !want_thumb) {
        if (opts.embed_subs && files.subtitles.empty())
            err << "WARNING: there aren't any subtitles to embed\n";
        if (opts.embed_thumbnail && files.thumbnail.empty())
            err << "WARNING: there is no thumbnail to embed\n";
        return 0;
    }
    if (!exists_path(media_path)) {
        err << "WARNING: skipping embedding; media file not present: "
            << media_path << "\n";
        return 0;
    }
    if (unsafe_existing_output(media_path)) {
        err << "ERROR: refusing to embed into a symlinked, "
               "non-regular or hard-linked file: "
            << media_path << "\n";
        return 1;
    }
    std::string container = ext_of(media_path);
    static const std::set<std::string> kSubContainers = {
        "mp4", "mov", "m4a", "mkv", "mka", "webm"};
    // EmbedThumbnailPP supported filetypes: mp3, mkv/mka,
    // ogg/opus/flac, m4a/mp4/m4v/mov (m4v was missing here).
    static const std::set<std::string> kThumbContainers = {
        "mp4", "m4v", "mov", "m4a", "mkv", "mka",
        "mp3", "flac", "ogg", "opus"};
    if (want_subs && !kSubContainers.count(container)) {
        err << "WARNING: subtitles can only be embedded in mp4, mov, "
               "m4a, webm, mkv, mka files; keeping the subtitle files\n";
        want_subs = false;
    }
    if (want_thumb && !kThumbContainers.count(container)) {
        err << "WARNING: thumbnail cannot be embedded in ." << container
            << " files; keeping the thumbnail file\n";
        want_thumb = false;
    }
    if (!want_subs && !want_thumb) return 0;

    // EmbedSubtitle's per-subtitle decision, in upstream order:
    // missing file -> skip that track only (the rest still
    // embed); json -> cannot embed; webm takes WebVTT only
    // (warn once, other tracks skipped, not converted); ass in
    // mp4 embeds as mov_text but warns once. json3/srv* are
    // also skipped here where upstream would hand them to
    // ffmpeg and fail the whole embed (documented divergence,
    // README): no ffmpeg demuxer reads them as subtitles.
    std::vector<SubtitleFile> subs;
    if (want_subs) {
        bool webm_vtt_warn = false, mp4_ass_warn = false;
        for (const auto& sub : files.subtitles) {
            std::error_code sec;
            auto status = std::filesystem::symlink_status(sub.path, sec);
            if (status.type() ==
                std::filesystem::file_type::not_found) {
                err << "WARNING: Skipping embedding " << sub.lang
                    << " subtitle because the file is missing\n";
                continue;
            }
            if (sub.ext == "json" || sub.ext.rfind("json", 0) == 0 ||
                sub.ext.rfind("srv", 0) == 0) {
                err << "WARNING: " << sub.ext
                    << " subtitles cannot be embedded (use --sub-format "
                       "vtt or --convert-subs srt)\n";
                continue;
            }
            if (container == "webm" && sub.ext != "vtt") {
                if (!webm_vtt_warn) {
                    webm_vtt_warn = true;
                    err << "WARNING: Only WebVTT subtitles can be "
                           "embedded in webm files\n";
                }
                continue;
            }
            if (!mp4_ass_warn && container == "mp4" &&
                sub.ext == "ass") {
                mp4_ass_warn = true;
                err << "WARNING: ASS subtitles cannot be properly "
                       "embedded in mp4 files; expect issues\n";
            }
            subs.push_back(sub);
        }
    }
    want_subs = !subs.empty();
    if (!want_subs && !want_thumb) return 0;

    // A playlist/manifest disguised as any input would make ffmpeg
    // follow embedded local-file references (the file-only
    // protocol whitelist does not stop absolute segment paths).
    // A pattern-named media input would be read as an image
    // sequence by the image2 demuxer (sibling frames included).
    {
        std::string base = media_path.substr(
            media_path.find_last_of("/\\") == std::string::npos
                ? 0
                : media_path.find_last_of("/\\") + 1);
        for (size_t k = 0; k < base.size(); ++k) {
            if (base[k] != '%') continue;
            size_t j = k + 1;
            while (j < base.size() &&
                   std::isdigit(static_cast<unsigned char>(base[j])))
                ++j;
            if (j < base.size() && base[j] == 'd') {
                err << "ERROR: refusing image-sequence pattern media "
                       "file: "
                    << media_path << "\n";
                return 1;
            }
        }
    }
    bool playlist_input = looks_like_ffmpeg_playlist(media_path) ||
                          (want_thumb &&
                           (looks_like_ffmpeg_playlist(files.thumbnail) ||
                            unsafe_existing_output(files.thumbnail)));
    for (const auto& sub : subs)
        playlist_input = playlist_input ||
                         looks_like_ffmpeg_playlist(sub.path) ||
                         unsafe_existing_output(sub.path);
    if (playlist_input) {
        err << "ERROR: refusing to embed from a playlist/manifest "
               "file disguised as media; original file and sidecars "
               "kept\n";
        return 1;
    }

    // EmbedThumbnailPP conversion判定: outside mkv/mka, a
    // thumbnail that is not jpg/jpeg/png is converted to png
    // first (png is kept as-is; JPEG is lossy, so png must not
    // be re-encoded to jpg). mkv/mka attach the original format.
    // Random temp name: a fixed one could be pre-planted or be
    // a user's own file (already-exists avoidance).
    std::string thumb_path = files.thumbnail;
    std::string thumb_tmp;
    if (want_thumb && container != "mkv" && container != "mka") {
        std::string ext = ext_of(thumb_path);
        if (ext != "jpg" && ext != "jpeg" && ext != "png") {
            thumb_tmp = random_temp_sibling(stem_of(media_path) +
                                            ".embed-thumb.png");
            if (ffmpeg_convert(thumb_path, thumb_tmp, {},
                               opts.max_filesize))
                thumb_path = thumb_tmp;
            else
                thumb_tmp.clear();
        }
    }

    // A pattern thumbnail in a format not forced through
    // image2 (jxl/heic/heif embedded into mkv, where no
    // conversion runs first) would expand the sequence.
    if (want_thumb && image_pattern_refused(thumb_path)) {
        err << "ERROR: refusing image-sequence pattern "
               "thumbnail file: "
            << thumb_path << "\n";
        return 1;
    }

    auto build_args = [&](const std::string& tmp_path,
                          bool with_disposition) {
        // Every input is a local file: file-only whitelist on each.
        std::vector<std::string> args = {"-protocol_whitelist", "file",
                                         "-i",
                                         ffmpeg_local_path(media_path)};
        for (const auto& sub : subs)
            args.insert(args.end(), {"-protocol_whitelist", "file", "-i",
                                     ffmpeg_local_path(sub.path)});
        if (want_thumb) {
            args.insert(args.end(), {"-protocol_whitelist", "file"});
            // -f image2 -pattern_type none: an img%03d.jpg
            // thumbnail must not pull in the whole image
            // sequence. (GIF/AVIF demuxers reject pattern_type
            // and do not expand sequences.) A converted
            // thumbnail can carry any image2 extension
            // (dpx/exr/jls/...), so list them all, as in
            // ffmpeg_convert.
            if (is_image2_ext(ext_of(thumb_path)))
                args.insert(args.end(),
                            {"-f", "image2", "-pattern_type", "none"});
            args.insert(args.end(),
                        {"-i", ffmpeg_local_path(thumb_path)});
        }
        // stream_copy_opts(ext=container), as both EmbedSubtitle
        // and EmbedThumbnail build it: map everything, drop data
        // streams (Apple TV chapters/bin_data) and unknown
        // streams, copy codecs, and re-encode subtitles only
        // where the container demands it -- mov_text for the
        // mp4 family; webm/mkv/mka keep the subtitle codec as
        // copied (webvtt/subrip/ass). No -disposition is set
        // for subtitles upstream, so none is set here: the
        // muxer's default disposition stands.
        args.insert(args.end(),
                    {"-map", "0", "-dn", "-ignore_unknown"});
        if (want_subs)
            // Don't copy the existing subtitles, we may be
            // running the postprocessor a second time.
            args.insert(args.end(), {"-map", "-0:s"});
        for (size_t i = 0; i < subs.size(); ++i)
            args.insert(args.end(),
                        {"-map", std::to_string(i + 1) + ":0"});
        if (want_thumb)
            args.insert(args.end(),
                        {"-map", std::to_string(subs.size() + 1) + ":0"});
        args.insert(args.end(), {"-c", "copy"});
        if (want_subs && (container == "mp4" || container == "mov" ||
                          container == "m4a"))
            args.insert(args.end(), {"-c:s", "mov_text"});
        if (want_subs) {
            for (size_t i = 0; i < subs.size(); ++i) {
                std::string spec =
                    "-metadata:s:s:" + std::to_string(i);
                std::string code = lang_metadata(subs[i].lang);
                if (!code.empty())
                    args.insert(args.end(),
                                {spec, "language=" + code});
                std::string name = metadata_value(subs[i].name);
                if (!name.empty()) {
                    args.insert(args.end(),
                                {spec, "handler_name=" + name});
                    args.insert(args.end(), {spec, "title=" + name});
                }
            }
        }
        if (want_thumb && with_disposition) {
            static const std::set<std::string> kAudio = {
                "mp3", "flac", "ogg", "opus", "m4a", "mka"};
            args.insert(args.end(),
                        {"-disposition:v:" +
                             std::string(kAudio.count(container) ? "0" : "1"),
                         "attached_pic"});
            if (container == "mp3")
                args.insert(args.end(), {"-id3v2_version", "3",
                                         "-metadata:s:v",
                                         "title=Album cover",
                                         "-metadata:s:v",
                                         "comment=Cover (front)"});
        }
        // Embedding must not expand past --max-filesize either
        // (media + sidecars already share that budget).
        if (opts.max_filesize) {
            std::int64_t clamped =
                std::max<std::int64_t>(*opts.max_filesize, 0);
            std::int64_t cap =
                clamped < (std::int64_t)4e18 ? clamped + 1 : clamped;
            args.insert(args.end(), {"-fs", std::to_string(cap)});
        }
        args.push_back(ffmpeg_local_path(tmp_path));
        return args;
    };

    out << "[Embed" << (want_subs && want_thumb ? "Subtitle+Thumbnail"
                        : want_subs             ? "Subtitle"
                                                : "Thumbnail")
        << "] Embedding into \"" << media_path << "\"\n";
    // ffmpeg writes to a claimed random temp sibling (never the
    // old predictable ".embed-tmp" name, never media_path itself);
    // the verified temp is then renamed over media_path through
    // replace_file_checked, whose copy fallback goes through a
    // claimed staging file with the same destination checks.
    bool ok = false;
    const char* fail_stage = "create temp output";
    std::string diag;
    for (bool with_disposition : {true, false}) {
        TempOutput tmp;
        if (!create_temp_output(media_path, tmp)) break;
        fail_stage = "run ffmpeg";
        // Embedding is a stream-copy remux of the whole media
        // file, so the bound is generous -- but finite.
        if (!run_ffmpeg(build_args(tmp.path, with_disposition),
                        std::chrono::hours(6), &diag) ||
            !temp_output_intact(tmp) ||
            (opts.max_filesize &&
             file_size_or_zero(tmp.path) >
                 (std::int64_t)*opts.max_filesize))
            continue;  // retry without disposition; guard cleans up
        fail_stage = "replace media file";
        if (replace_file_checked(tmp.path, media_path)) {
            tmp.dismiss();
            ok = true;
        }
        break;  // a replace failure is not a disposition problem
    }
    if (!thumb_tmp.empty()) remove_quiet(thumb_tmp);
    if (ok && want_subs && !opts.write_subs) {
        // yt-dlp already_have_subtitle is the original
        // --write-subs: without it the embedded subtitle files
        // are deleted (unembeddable ones were filtered out of
        // `subs` above and are kept).
        for (const auto& sub : subs) remove_quiet(sub.path);
    }
    if (!ok) {
        err << "ERROR: embedding failed at " << fail_stage
            << (diag.empty() ? "" : " (" + diag + ")")
            << " (is ffmpeg installed?); original "
               "file and sidecars kept\n";
        return 1;
    }
    return 0;
}

}  // namespace ytdlp
