// CLI argument parsing, help/version text and the update check.
// ytdlp-cpp CLI implementation. See cli.hpp.
#include "cli.hpp"
#include "cli_internal.hpp"

#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <cerrno>
#include <chrono>
#include <ctime>
#include <csignal>
#include <deque>
#include <iostream>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <thread>
#include <utility>

#include <openssl/evp.h>
#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif
#if defined(__linux__)
#include <sys/syscall.h>
#endif
#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <fcntl.h>
#include <io.h>
#include <sys/stat.h>
#endif
#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif

#include "cli_sidecars.hpp"
#include "extractor_base.hpp"
#include "process_runner.hpp"
#include "http_fetcher.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"


namespace ytdlp {
using namespace cli_detail;
namespace cli_detail {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}
bool starts_with(const std::string& s, const std::string& p) {
    return s.rfind(p, 0) == 0;
}
bool contains_ci(const std::string& s, const std::string& sub) {
    return lower(s).find(lower(sub)) != std::string::npos;
}

// Value field helpers (missing/wrong type -> empty/0).
std::string fstr(const Value& v, const std::string& key) {
    const Value* f = v.find(key);
    if (!f) return "";
    if (f->is_string()) return f->as_string();
    if (f->is_number()) {
        double d = f->as_number();
        if (d == std::floor(d) && std::fabs(d) < 1e15)
            return std::to_string(static_cast<long long>(d));
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%g", d);
        return buf;
    }
    if (f->is_bool()) return f->as_bool() ? "true" : "false";
    return "";
}
double fnum(const Value& v, const std::string& key, double def) {
    const Value* f = v.find(key);
    if (f && f->is_number()) return f->as_number();
    if (f && f->is_string()) {
        try { return std::stod(f->as_string()); } catch (...) {}
    }
    return def;
}
bool fhas(const Value& v, const std::string& key) {
    const Value* f = v.find(key);
    return f && f->truthy();
}

std::string human_bytes(double n) {
    if (n <= 0) return "";
    const char* units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    int u = 0;
    while (n >= 1024 && u < 4) { n /= 1024; ++u; }
    char buf[64];
    if (u == 0) std::snprintf(buf, sizeof(buf), "%.0fB", n);
    else std::snprintf(buf, sizeof(buf), "%.2f%s", n, units[u]);
    return buf;
}
std::string human_duration(double sec) {
    if (sec <= 0) return "";
    long long s = static_cast<long long>(sec + 0.5);
    char buf[32];
    if (s >= 3600)
        std::snprintf(buf, sizeof(buf), "%lld:%02lld:%02lld", s / 3600,
                      (s % 3600) / 60, s % 60);
    else
        std::snprintf(buf, sizeof(buf), "%lld:%02lld", s / 60, s % 60);
    return buf;
}

// ---- symlink-safe output files ----
// A predictable output name can be pre-planted as a symlink to a
// file elsewhere; opening it for writing (ofstream, fopen("wb"),
// ffmpeg -y) truncates the target. Downloads and ffmpeg output
// therefore go to an unpredictably named sibling temp file
// created with O_CREAT|O_EXCL|O_NOFOLLOW, then rename()d over
// the destination: rename replaces the destination itself (a
// symlink is unlinked, never followed), and a failed download
// leaves any previous destination untouched.

bool path_lexists(const std::string& path) {
    std::error_code ec;
    auto st = std::filesystem::symlink_status(path, ec);
    return !ec && st.type() != std::filesystem::file_type::not_found;
}
bool path_is_symlink(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_symlink(
        std::filesystem::symlink_status(path, ec));
}

// Absolute path with every symlink component resolved, including
// a dangling final symlink (weakly_canonical/exists() miss that:
// exists() is false for a dangling link, yet opening the path
// creates the target). Components that do not exist yet are kept
// lexically. nullopt on a symlink loop / unreadable link.
std::optional<std::string> resolve_path_symlinks(const std::string& path) {
    namespace fs = std::filesystem;
    // On MSYS2 a native symlink's target comes back in Windows
    // form (C:\...) while absolute() yields POSIX form (/c/...);
    // comparing the two lexically would wave an escaping link
    // through. Normalize drive-letter paths to /<drive>/... so
    // both sides share one spelling (symlink_status accepts it).
    auto normalize_drive = [](std::string s) {
        for (char& c : s)
            if (c == '\\') c = '/';
        if (s.size() >= 3 && s[1] == ':' && s[2] == '/' &&
            ((s[0] >= 'a' && s[0] <= 'z') ||
             (s[0] >= 'A' && s[0] <= 'Z'))) {
            s[0] = static_cast<char>(
                s[0] >= 'A' && s[0] <= 'Z' ? s[0] - 'A' + 'a' : s[0]);
            s = "/" + s.substr(0, 1) + s.substr(2);
        }
        return s;
    };
    std::error_code ec;
    fs::path abs = fs::absolute(fs::path(path), ec);
    if (ec) return std::nullopt;
    abs = fs::path(normalize_drive(abs.string()));
    fs::path resolved = abs.root_path();
    std::deque<std::string> pending;
    for (const auto& c : abs.relative_path())
        if (!c.empty() && c != ".") pending.push_back(c.string());
    int links = 0;
    while (!pending.empty()) {
        std::string comp = pending.front();
        pending.pop_front();
        if (comp == ".") continue;
        if (comp == "..") {
            if (resolved.has_parent_path() &&
                resolved != resolved.root_path())
                resolved = resolved.parent_path();
            continue;
        }
        fs::path candidate = resolved / comp;
        auto st = fs::symlink_status(candidate, ec);
        if (!ec && st.type() == fs::file_type::symlink) {
            if (++links > 40) return std::nullopt;
            fs::path target = fs::read_symlink(candidate, ec);
            if (ec) return std::nullopt;
            target = fs::path(normalize_drive(target.string()));
            std::deque<std::string> spliced;
            for (const auto& c : target.relative_path())
                if (!c.empty()) spliced.push_back(c.string());
            if (target.is_absolute()) resolved = target.root_path();
            // Relative target: resolved is already the link's
            // parent directory.
            spliced.insert(spliced.end(), pending.begin(), pending.end());
            pending = std::move(spliced);
            continue;
        }
        resolved = candidate;
    }
    std::string out = resolved.string();
    for (char& c : out)
        if (c == '\\') c = '/';
    return out;
}

// Create an empty, unpredictably named temp file next to
// final_path (same directory, same extension so ffmpeg still
// picks the right muxer). Returns its path, or "" on failure.
std::string make_temp_sibling(const std::string& final_path,
                              ClaimedTemp* claimed) {
    (void)claimed;  // identity is only captured on POSIX
    namespace fs = std::filesystem;
    // Split directory / basename by hand, as in pp_ffmpeg
    // and cli_sidecars: fs::path on MSYS2/Cygwin does not
    // treat '\\' as a separator, so "shots%03d\out.mp4"
    // would lose its directory to the '%' strip below and
    // claim its temp somewhere else. On POSIX only '/'
    // separates; a backslash there is a filename character.
#if defined(_WIN32) || (defined(__CYGWIN__) || defined(__MSYS__))
    size_t slash = final_path.find_last_of("/\\");
#else
    size_t slash = final_path.find_last_of('/');
#endif
    std::string dir = slash == std::string::npos
                          ? ""
                          : final_path.substr(0, slash + 1);
    std::string base = slash == std::string::npos
                           ? final_path
                           : final_path.substr(slash + 1);
    size_t dot = base.find_last_of('.');
    std::string stem = dot == std::string::npos || dot == 0
                           ? base
                           : base.substr(0, dot);
    std::string ext = dot == std::string::npos || dot == 0
                          ? ""
                          : base.substr(dot);
    // '%' would make the temp an image2 pattern ("img%03d..."),
    // in the extension ("img.%03d") as much as in the stem.
    stem.erase(std::remove(stem.begin(), stem.end(), '%'), stem.end());
    if (stem.empty()) stem = "video";
    ext.erase(std::remove(ext.begin(), ext.end(), '%'), ext.end());
    // Keep the temp basename inside NAME_MAX: a stem near 255
    // bytes plus the suffix fails ENAMETOOLONG and no temp can
    // be claimed.  An over-long extension names no muxer.
    if (ext.size() > 32) ext.clear();
    if (stem.size() + ext.size() > 218) {
        size_t cut = 218 - ext.size();
        while (cut > 0 &&
               (static_cast<unsigned char>(stem[cut]) & 0xC0) == 0x80)
            --cut;
        stem.resize(cut);
        if (stem.empty()) stem = "video";
    }
    std::random_device rd;
    for (int attempt = 0; attempt < 100; ++attempt) {
        char suffix[24];
        std::snprintf(suffix, sizeof(suffix), "%016llx",
                      static_cast<unsigned long long>(
                          (static_cast<std::uint64_t>(rd()) << 32) ^ rd() ^
                          static_cast<std::uint64_t>(
                              std::chrono::steady_clock::now()
                                  .time_since_epoch()
                                  .count())));
        std::string cand_str = dir + stem + ".tmp-" + suffix + ext;
        fs::path cand(cand_str);
#if defined(__unix__) || defined(__APPLE__)
        int fd = ::open(cand_str.c_str(),
                        O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                        0666);
        if (fd >= 0) {
            // Identity from the creating fd: an lstat after
            // close could record a swapped-in file's inode.
            struct stat st {};
            bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
                      st.st_nlink == 1;
            // Restrictive umask strips owner write from the
            // claimed temp and ffmpeg reopening it is
            // refused: restore owner rw on the inode (see
            // pp_ffmpeg).
            // MSYS2/Cygwin synthesise st_mode (noacl): fchmod
            // always there (see pp_ffmpeg).
            #if (defined(__CYGWIN__) || defined(__MSYS__))
            if (ok && ::fchmod(fd, 0600) != 0)
            #else
            if (ok && (st.st_mode & 0600) != 0600 &&
                ::fchmod(fd, (st.st_mode & 0777) | 0600) != 0)
            #endif
                ok = false;
            if (ok && claimed) {
                claimed->path = cand_str;
                claimed->dev = static_cast<unsigned long long>(st.st_dev);
                claimed->ino = static_cast<unsigned long long>(st.st_ino);
                claimed->have_id = true;
            }
            if (::close(fd) != 0) ok = false;
            if (!ok) {
                std::error_code rec;
                fs::remove(cand, rec);
                return "";
            }
            return cand_str;
        }
        if (errno != EEXIST) return "";
#elif defined(_WIN32)
        int fd = ::_open(cand_str.c_str(),
                         _O_WRONLY | _O_CREAT | _O_EXCL | _O_BINARY,
                         _S_IREAD | _S_IWRITE);
        if (fd >= 0) {
            ::_close(fd);
            return cand_str;
        }
        if (errno != EEXIST) return "";
#else
        if (!path_lexists(cand_str)) {
            std::ofstream out(cand, std::ios::binary | std::ios::trunc);
            if (out) return cand_str;
            return "";
        }
#endif
    }
    return "";
}

ClaimedTemp claim_temp_sibling(const std::string& final_path) {
    ClaimedTemp tmp;
    tmp.path = make_temp_sibling(final_path, &tmp);
    if (tmp.path.empty()) return ClaimedTemp{};
    return tmp;
}

// After ffmpeg ran: the temp must still be the claimed
// single-link regular file (same inode) with content. A size
// check alone would happily rename a swapped-in planted file
// over the destination.
bool claimed_temp_intact(const ClaimedTemp& tmp) {
    if (tmp.path.empty()) return false;
#if defined(__unix__) || defined(__APPLE__)
    struct stat st {};
    if (::lstat(tmp.path.c_str(), &st) != 0) return false;
    return S_ISREG(st.st_mode) && st.st_nlink == 1 && st.st_size > 0 &&
           (!tmp.have_id ||
            (static_cast<unsigned long long>(st.st_dev) == tmp.dev &&
             static_cast<unsigned long long>(st.st_ino) == tmp.ino));
#else
    std::error_code ec;
    auto status = std::filesystem::symlink_status(tmp.path, ec);
    if (ec || !std::filesystem::is_regular_file(status)) return false;
    ec.clear();
    auto links = std::filesystem::hard_link_count(tmp.path, ec);
    if (!ec && links > 1) return false;
    ec.clear();
    auto size = std::filesystem::file_size(tmp.path, ec);
    return !ec && size > 0;
#endif
}

// rename() over the destination. POSIX rename atomically
// replaces a file or symlink itself; some Windows runtimes
// refuse to replace, so there (only) an existing regular file /
// symlink is unlinked first -- still never writing through it.
bool rename_replace(const std::string& tmp, const std::string& final_path) {
    std::error_code ec;
    std::filesystem::rename(tmp, final_path, ec);
    if (!ec) return true;
#if defined(_WIN32)
    auto st = std::filesystem::symlink_status(final_path, ec);
    if (!ec && (st.type() == std::filesystem::file_type::symlink ||
                st.type() == std::filesystem::file_type::regular)) {
        std::filesystem::remove(final_path, ec);
        if (!ec) {
            std::filesystem::rename(tmp, final_path, ec);
            return !ec;
        }
    }
#endif
    return false;
}

// Open for writing without following a final-component symlink.
// The file may already exist as a regular file (our own temp);
// a symlink there fails instead of truncating its target. The
// open is non-blocking and without O_TRUNC until fstat proves
// a single-link regular file: a planted FIFO must not block
// the open, and a planted hardlink must not truncate the
// victim it points at.
std::FILE* open_output_nofollow(const std::string& path) {
#if defined(__unix__) || defined(__APPLE__)
    int fd = ::open(path.c_str(),
                    O_WRONLY | O_CREAT | O_NONBLOCK | O_NOFOLLOW |
                        O_CLOEXEC,
                    0666);
    if (fd < 0) return nullptr;
    struct stat st {};
    bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
              st.st_nlink == 1 && ::ftruncate(fd, 0) == 0;
    if (ok) {
        int flags = ::fcntl(fd, F_GETFL);
        ok = flags >= 0 &&
             ::fcntl(fd, F_SETFL, flags & ~O_NONBLOCK) == 0;
    }
    if (!ok) {
        ::close(fd);
        return nullptr;
    }
    std::FILE* fp = ::fdopen(fd, "wb");
    if (!fp) ::close(fd);
    return fp;
#else
    if (path_is_symlink(path)) return nullptr;
    return std::fopen(path.c_str(), "wb");
#endif
}

}  // namespace cli_detail

std::string cli_version() {
#ifdef YTDLP_CPP_VERSION
    return YTDLP_CPP_VERSION;
#else
    return "0.1.3";
#endif
}

std::string cli_version_text() {
    return "ytdlp-cpp " + cli_version() + " (yt-dlp C++ port)";
}

int compare_versions(const std::string& a, const std::string& b) {
    auto parts = [](const std::string& v) {
        std::string t = trim(v);
        if (!t.empty() && (t[0] == 'v' || t[0] == 'V')) t = t.substr(1);
        size_t dash = t.find('-');
        if (dash != std::string::npos) t = t.substr(0, dash);
        std::vector<long long> out;
        size_t pos = 0;
        while (pos <= t.size()) {
            size_t dot = t.find('.', pos);
            std::string part = t.substr(pos, dot - pos);
            long long n = 0;
            for (char c : part) {
                if (c < '0' || c > '9') break;
                n = n * 10 + (c - '0');
            }
            out.push_back(n);
            if (dot == std::string::npos) break;
            pos = dot + 1;
        }
        return out;
    };
    std::vector<long long> pa = parts(a), pb = parts(b);
    size_t n = std::max(pa.size(), pb.size());
    for (size_t i = 0; i < n; ++i) {
        long long x = i < pa.size() ? pa[i] : 0;
        long long y = i < pb.size() ? pb[i] : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

std::optional<LatestRelease> parse_latest_release(const std::string& json) {
    try {
        Value v = parse_json(json);
        std::string tag = fstr(v, "tag_name");
        std::string url = fstr(v, "html_url");
        if (tag.empty()) return std::nullopt;
        if (!tag.empty() && (tag[0] == 'v' || tag[0] == 'V'))
            tag = tag.substr(1);
        if (url.empty())
            url = "https://github.com/kubobeem/ytdlp.cpp/releases/latest";
        return LatestRelease{tag, url};
    } catch (...) {
        return std::nullopt;
    }
}

namespace cli_detail {

// Warn on stderr when a newer release exists. At most one network
// fetch per 24h (cache file ~/.cache/ytdlp-cpp/version-check,
// XDG_CACHE_HOME honoured, YTDLP_CPP_VERSION_CHECK_CACHE overrides
// the path for tests); every failure is silent. The fetch itself
// has a ~2s timeout in the default deps, and a failed fetch still
// writes the cache so offline runs do not retry every time.
void maybe_warn_outdated(const CliOptions& opts, const CliDeps& deps,
                         std::ostream& err) {
    if (opts.no_update_check || !deps.fetch_latest_release) return;
    if (const char* env = std::getenv("YTDLP_CPP_NO_UPDATE_CHECK");
        env && *env && std::string(env) != "0")
        return;
    std::string cache_path;
    if (const char* env = std::getenv("YTDLP_CPP_VERSION_CHECK_CACHE");
        env && *env) {
        cache_path = env;
    } else if (const char* xdg = std::getenv("XDG_CACHE_HOME");
               xdg && *xdg) {
        cache_path = std::string(xdg) + "/ytdlp-cpp/version-check";
    } else if (const char* home = std::getenv("HOME"); home && *home) {
        cache_path = std::string(home) + "/.cache/ytdlp-cpp/version-check";
    } else if (const char* profile = std::getenv("USERPROFILE");
               profile && *profile) {
        // Native Windows has no HOME; keep the same layout.
        cache_path =
            std::string(profile) + "/.cache/ytdlp-cpp/version-check";
    } else {
        return;
    }
    std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
    std::optional<LatestRelease> latest;
    bool fresh = false;
    {
        std::ifstream in(cache_path);
        std::int64_t stamp = 0;
        std::string version, url;
        if (in && (in >> stamp) && std::getline(in, version) &&
            std::getline(in, version) && std::getline(in, url)) {
            fresh = now - stamp >= 0 && now - stamp < 24 * 3600;
            if (fresh && !version.empty())
                latest = LatestRelease{version, url};
        }
    }
    if (!fresh) {
        std::optional<std::string> body;
        try {
            body = deps.fetch_latest_release();
        } catch (...) {
        }
        if (body) latest = parse_latest_release(*body);
        std::error_code ec;
        std::filesystem::path cp(cache_path);
        if (cp.has_parent_path())
            std::filesystem::create_directories(cp.parent_path(), ec);
        // No-follow: a pre-planted symlink at the cache path must
        // not redirect this write onto another file.
        if (std::FILE* out = open_output_nofollow(cache_path)) {
            std::fprintf(out, "%lld\n%s\n%s\n",
                         static_cast<long long>(now),
                         latest ? latest->version.c_str() : "",
                         latest ? latest->url.c_str() : "");
            std::fclose(out);
        }
    }
    if (latest && compare_versions(latest->version, cli_version()) > 0) {
        err << "WARNING: ytdlp-cpp " << cli_version()
            << " is outdated; latest version is " << latest->version
            << " (" << latest->url << ")\n";
    }
}

}  // namespace cli_detail

std::string cli_help_text() {
    return
        "Usage: ytdlp-cpp [OPTIONS] URL [URL...]\n"
        "\n"
        "Download videos / extract info using the yt-dlp C++ port.\n"
        "With no options, prints an info summary and downloads the best\n"
        "format to the current directory.\n"
        "\n"
        "Options:\n"
        "      --tui               Interactive mode: enter a URL, pick a\n"
        "                          format with the arrow keys, download\n"
        "  -F, --list-formats      List available formats and exit\n"
        "  -j, --dump-json         Print the info dict as JSON and exit\n"
        "  -f, --format SPEC       Format selection: a format_id (see -F),\n"
        "                          best (default), worst, bestvideo,\n"
        "                          bestaudio, or an extension (mp4, m4a).\n"
        "                          Filters: best[height<=720], best[ext=mp4].\n"
        "                          Merge: bestvideo+bestaudio (needs ffmpeg)\n"
        "  -o, --output TEMPLATE   Output filename template, e.g.\n"
        "                          '%(title)s [%(id)s].%(ext)s' (default)\n"
        "  -s, --simulate          Show info, do not download\n"
        "  -g, --get-url           Print the selected format URL and exit\n"
        "      --user-agent UA     Override the HTTP User-Agent\n"
        "      --cookies FILE      Netscape cookies.txt to read cookies\n"
        "                          from and save the updated jar back to\n"
        "      --cookies-from-browser BROWSER[:PROFILE]\n"
        "                          Load cookies from a browser profile\n"
        "                          (chrome, chromium, firefox, brave,\n"
        "                          edge, opera, vivaldi, whale, safari)\n"
        "      --force-overwrites  Re-download even if the file exists\n"
        "  -x, --extract-audio     Extract audio (needs ffmpeg)\n"
        "      --write-subs        Write subtitle file\n"
        "      --write-auto-subs   Write automatically generated subtitles\n"
        "      --all-subs          Download all subtitle languages\n"
        "      --list-subs         List available subtitles and exit\n"
        "      --sub-langs LANGS   Subtitle languages, comma-separated;\n"
        "                          regexes, \"all\" and \"-lang\" exclusion\n"
        "                          are supported (e.g. \"en.*,ja\")\n"
        "      --sub-format FMT    Subtitle format preference, e.g.\n"
        "                          \"srt\" or \"ass/srt/best\" (default best)\n"
        "      --convert-subs FMT  Convert subtitles (ass, lrc, srt, vtt;\n"
        "                          needs ffmpeg)\n"
        "      --embed-subs        Embed subtitles in the video\n"
        "                          (mp4, webm and mkv; needs ffmpeg)\n"
        "      --write-thumbnail   Write thumbnail image to disk\n"
        "      --write-all-thumbnails\n"
        "                          Write all thumbnail formats to disk\n"
        "      --list-thumbnails   List available thumbnails and exit\n"
        "      --convert-thumbnails FMT\n"
        "                          Convert thumbnails (jpg, png, webp;\n"
        "                          needs ffmpeg)\n"
        "      --embed-thumbnail   Embed thumbnail as cover art\n"
        "                          (needs ffmpeg)\n"
        "      --skip-download     Do not download the video; write\n"
        "                          subtitles/thumbnails only\n"
        "      --max-filesize SIZE Abort download if the file is larger\n"
        "                          than SIZE, e.g. 50k or 44.6M\n"
        "      --audio-format FMT  mp3, wav, m4a, opus, flac, best\n"
        "  -h, --help              Show this help\n"
        "      --version           Show version\n"
        "      --no-update-check   Do not check for a newer release\n"
        "\n"
        "Direct HTTP(S) files and HLS (VOD, incl. AES-128) are downloaded\n"
        "natively. DASH/RTMP and live streams are not supported yet and\n"
        "fail with an explicit error. Cookies (--cookies /\n"
        "--cookies-from-browser) are sent on extraction, downloads and\n"
        "redirects; use them for login/age-restricted content.\n"
        "Username/password, netrc and OAuth login are not supported;\n"
        "log in in your browser and pass its cookies instead.\n";
}

CliParseResult parse_cli_args(const std::vector<std::string>& args) {
    CliOptions o;
    bool no_more_opts = false;
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (no_more_opts || a.empty() || a[0] != '-' || a == "-") {
            o.urls.push_back(a);
            continue;
        }
        if (a == "--") { no_more_opts = true; continue; }
        auto take_value = [&](const std::string& opt,
                              const std::string& inline_val) -> std::optional<std::string> {
            if (!inline_val.empty()) return inline_val;
            if (i + 1 < args.size()) return args[++i];
            return std::nullopt;
            (void)opt;
        };
        if (starts_with(a, "--")) {
            std::string name = a, inline_val;
            size_t eq = a.find('=');
            if (eq != std::string::npos) {
                name = a.substr(0, eq);
                inline_val = a.substr(eq + 1);
            }
            if (name == "--help") o.help = true;
            else if (name == "--version") o.version = true;
            else if (name == "--no-update-check") o.no_update_check = true;
            else if (name == "--tui") o.tui = true;
            else if (name == "--list-formats") o.list_formats = true;
            else if (name == "--dump-json") o.dump_json = true;
            else if (name == "--simulate") o.simulate = true;
            else if (name == "--get-url") o.get_url = true;
            else if (name == "--get-title") o.get_title = true;
            else if (name == "--get-id") o.get_id = true;
            else if (name == "--get-thumbnail") o.get_thumbnail = true;
            else if (name == "--get-description")
                o.get_description = true;
            else if (name == "--get-duration") o.get_duration = true;
            else if (name == "--get-filename") o.get_filename = true;
            else if (name == "--get-format") o.get_format = true;
            else if (name == "--playlist-reverse")
                o.playlist_reverse = true;
            else if (name == "--no-playlist-reverse")
                o.playlist_reverse = false;
            else if (name == "--playlist-random")
                o.playlist_random = true;
            else if (name == "--no-playlist-random")
                o.playlist_random = false;
            else if (name == "--no-batch-file")
                o.batch_file.clear();
            else if (name == "--list-extractors")
                o.list_extractors = true;
            else if (name == "--print-json") o.print_json = true;
            else if (name == "--dump-single-json")
                o.dump_single_json = true;
            else if (name == "--force-overwrites") o.force_overwrites = true;
            else if (name == "--console-title") o.consoletitle = true;
            else if (name == "--no-console-title") o.consoletitle = false;
            else if (name == "--progress-with-newline" ||
                     name == "--newline")
                o.progress_with_newline = true;
            else if (name == "--continue") o.continue_dl = true;
            else if (name == "--no-continue") o.continue_dl = false;
            else if (name == "--add-metadata" ||
                     name == "--embed-metadata")
                o.add_metadata = true;
            else if (name == "--no-add-metadata" ||
                     name == "--no-embed-metadata")
                o.add_metadata = false;
            else if (name == "--add-chapters" ||
                     name == "--embed-chapters")
                o.add_chapters = true;
            else if (name == "--no-add-chapters" ||
                     name == "--no-embed-chapters")
                o.add_chapters = false;
            else if (name == "--embed-info-json")
                o.embed_info_json = true;
            else if (name == "--no-embed-info-json")
                o.embed_info_json = false;
            else if (name == "--split-chapters")
                o.split_chapters = true;
            else if (name == "--no-split-chapters")
                o.split_chapters = false;
            else if (name == "--no-sponsorblock")
                o.no_sponsorblock = true;
            else if (name == "--print-traffic")
                o.debug_printtraffic = true;
            else if (name == "--legacy-server-connect")
                o.legacy_server_connect = true;
            else if (name == "--ap-list-mso") o.ap_list_mso = true;
            else if (name == "--dump-intermediate-pages")
                o.dump_intermediate_pages = true;
            else if (name == "--load-pages") o.load_pages = true;
            else if (name == "--rm-cache-dir") o.rm_cachedir = true;
            else if (name == "--list-impersonate-targets")
                o.list_impersonate_targets = true;
            else if (name == "--extractor-descriptions")
                o.list_extractor_descriptions = true;
            else if (name == "--update") o.update_self = true;
            else if (name == "--no-check-certificates")
                o.no_check_certificate = true;
            else if (name == "--use-id") o.useid = true;
            else if (name == "--extract-audio") o.extract_audio = true;
            else if (name == "--write-subs" || name == "--write-srt")
                o.write_subs = true;
            else if (name == "--no-write-subs" || name == "--no-write-srt")
                o.write_subs = false;
            else if (name == "--write-auto-subs" ||
                     name == "--write-automatic-subs")
                o.write_auto_subs = true;
            else if (name == "--no-write-auto-subs" ||
                     name == "--no-write-automatic-subs")
                o.write_auto_subs = false;
            else if (name == "--all-subs") o.all_subs = true;
            else if (name == "--list-subs") o.list_subs = true;
            else if (name == "--embed-subs") o.embed_subs = true;
            else if (name == "--no-embed-subs") o.embed_subs = false;
            else if (name == "--write-thumbnail") o.write_thumbnail = true;
            else if (name == "--no-write-thumbnail") {
                o.write_thumbnail = false;
                o.write_all_thumbnails = false;
            } else if (name == "--write-all-thumbnails")
                o.write_all_thumbnails = true;
            else if (name == "--list-thumbnails") o.list_thumbnails = true;
            else if (name == "--embed-thumbnail") o.embed_thumbnail = true;
            else if (name == "--no-embed-thumbnail")
                o.embed_thumbnail = false;
            else if (name == "--skip-download") o.skip_download = true;
            else if (name == "--no-cookies") o.cookies_file.clear();
            else if (name == "--no-cookies-from-browser")
                o.cookies_from_browser.clear();
            else if (name == "--username" || name == "--password" ||
                     name == "--video-password" || name == "--netrc" ||
                     name == "--netrc-location" || name == "--netrc-cmd" ||
                     name == "--ap-username" || name == "--ap-password")
                return {std::nullopt,
                        "username/password, netrc and OAuth login are not "
                        "supported; log in in your browser and pass its "
                        "cookies with --cookies-from-browser BROWSER or "
                        "--cookies FILE"};
            else if (name == "--format" || name == "--output" ||
                     name == "--user-agent" || name == "--cookies" ||
                     name == "--cookies-from-browser" ||
                     name == "--audio-format" || name == "--sub-langs" ||
                     name == "--srt-langs" || name == "--sub-format" ||
                     name == "--convert-subs" || name == "--convert-sub" ||
                     name == "--convert-subtitles" ||
                     name == "--convert-thumbnails" ||
                     name == "--max-filesize" ||
                     name == "--socket-timeout" ||
                     name == "--date" || name == "--dateafter" ||
                     name == "--datebefore" ||
                     name == "--batch-file" ||
                     name == "--sleep-interval" ||
                     name == "--min-sleep-interval" ||
                     name == "--max-sleep-interval" ||
                     name == "--sleep-requests" ||
                     name == "--audio-quality" ||
                     name == "--remux-video" ||
                     name == "--recode-video" ||
                     name == "--concat-playlist" ||
                     name == "--sponsorblock-mark" ||
                     name == "--sponsorblock-remove" ||
                     name == "--sponsorblock-api" ||
                     name == "--parse-metadata" ||
                     name == "--break-match-filters" ||
                     name == "--exec-before-download" ||
                     name == "--js-runtimes" ||
                     name == "--remote-components" ||
                     name == "--load-info-json" ||
                     name == "--download-sections") {
                auto v = take_value(name, inline_val);
                if (!v) return {std::nullopt, "option " + name + " requires a value"};
                if (name == "--format") o.format_spec = *v;
                else if (name == "--output") o.output_template = *v;
                else if (name == "--cookies") o.cookies_file = *v;
                else if (name == "--cookies-from-browser")
                    o.cookies_from_browser = *v;
                else if (name == "--sub-langs" || name == "--srt-langs") {
                    size_t pos = 0;
                    while (pos <= v->size()) {
                        size_t comma = v->find(',', pos);
                        std::string lang = trim(v->substr(pos, comma - pos));
                        if (!lang.empty()) o.sub_langs.push_back(lang);
                        if (comma == std::string::npos) break;
                        pos = comma + 1;
                    }
                } else if (name == "--sub-format") o.sub_format = *v;
                else if (name == "--convert-subs" ||
                         name == "--convert-sub" ||
                         name == "--convert-subtitles")
                    o.convert_subs = *v;
                else if (name == "--convert-thumbnails")
                    o.convert_thumbnails = *v;
                else if (name == "--audio-format") {
                    o.audio_format = *v;
                    o.extract_audio = true;
                } else if (name == "--max-filesize") {
                    // yt-dlp parse_bytes semantics: 1024-based
                    // single-letter suffixes (50k, 44.6M), plain
                    // numbers are bytes. Reject anything else
                    // instead of silently ignoring the limit.
                    auto parsed = parse_bytes(trim(*v));
                    if (!parsed || *parsed < 0)
                        return {std::nullopt,
                                "invalid --max-filesize value: " + *v +
                                    " (expected e.g. 50k or 44.6M)"};
                    o.max_filesize = static_cast<std::int64_t>(*parsed);
                }
                else if (name == "--socket-timeout") {
                    char* end = nullptr;
                    double secs = std::strtod(v->c_str(), &end);
                    if (!end || *end != '\0' || secs < 0 ||
                        !std::isfinite(secs) || secs > 86400)
                        return {std::nullopt,
                                "invalid --socket-timeout value: " +
                                    *v};
                    o.socket_timeout = secs;
                }
                else if (name == "--date") o.date = *v;
                else if (name == "--dateafter") o.dateafter = *v;
                else if (name == "--datebefore") o.datebefore = *v;
                else if (name == "--batch-file") o.batch_file = *v;
                else if (name == "--sleep-interval" ||
                         name == "--min-sleep-interval" ||
                         name == "--max-sleep-interval" ||
                         name == "--sleep-requests") {
                    char* end = nullptr;
                    double secs = std::strtod(v->c_str(), &end);
                    if (!end || *end != '\0' || secs < 0 ||
                        !std::isfinite(secs) || secs > 86400)
                        return {std::nullopt,
                                "invalid " + name + " value: " + *v};
                    if (name == "--max-sleep-interval")
                        o.max_sleep_interval = secs;
                    else if (name == "--sleep-requests")
                        o.sleep_interval_requests = secs;
                    else
                        o.sleep_interval = secs;
                }
                else if (name == "--download-sections")
                    o.download_sections.push_back(*v);
                else if (name == "--audio-quality")
                    o.audio_quality = *v;
                else if (name == "--remux-video") o.remux_video = *v;
                else if (name == "--recode-video") o.recode_video = *v;
                else if (name == "--concat-playlist")
                    o.concat_playlist = *v;
                else if (name == "--sponsorblock-mark")
                    o.sponsorblock_mark.push_back(*v);
                else if (name == "--sponsorblock-remove")
                    o.sponsorblock_remove.push_back(*v);
                else if (name == "--sponsorblock-api")
                    o.sponsorblock_api = *v;
                else if (name == "--parse-metadata")
                    o.parse_metadata.push_back(*v);
                else if (name == "--break-match-filters")
                    o.break_match_filters.push_back(*v);
                else if (name == "--exec-before-download")
                    o.exec_before_dl_cmd.push_back(*v);
                else if (name == "--js-runtimes")
                    o.js_runtimes.push_back(*v);
                else if (name == "--remote-components")
                    o.remote_components.push_back(*v);
                else if (name == "--load-info-json")
                    o.load_info_filename = *v;
                else o.user_agent = *v;
            } else {
                return {std::nullopt, "unknown option: " + name};
            }
            continue;
        }
        // Short options, possibly combined (-Fj) or with attached
        // value (-fbest, -oFILE).
        for (size_t j = 1; j < a.size(); ++j) {
            char c = a[j];
            if (c == 'h') o.help = true;
            else if (c == 'F') o.list_formats = true;
            else if (c == 'j') o.dump_json = true;
            else if (c == 's') o.simulate = true;
            else if (c == 'g') o.get_url = true;
            else if (c == 'e') o.get_title = true;
            else if (c == 'x') o.extract_audio = true;
            else if (c == 'u' || c == 'p' || c == 'n')
                return {std::nullopt,
                        "username/password, netrc and OAuth login are not "
                        "supported; log in in your browser and pass its "
                        "cookies with --cookies-from-browser BROWSER or "
                        "--cookies FILE"};
            else if (c == 'f' || c == 'o') {
                std::string inline_val = a.substr(j + 1);
                auto v = take_value(std::string("-") + c, inline_val);
                if (!v)
                    return {std::nullopt,
                            std::string("option -") + c + " requires a value"};
                if (c == 'f') o.format_spec = *v;
                else o.output_template = *v;
                break;  // rest of arg was the value
            } else {
                return {std::nullopt, std::string("unknown option: -") + c};
            }
        }
    }
    return {o, ""};
}

// ---------------- output template ----------------


}  // namespace ytdlp
