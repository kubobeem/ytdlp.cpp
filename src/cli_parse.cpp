// CLI argument parsing, help/version text and the update check.
// ytdlp-cpp CLI implementation. See cli.hpp.
#include "cli.hpp"
#include "cli_wire_write.hpp"
#include "cli_internal.hpp"
#include "cache.hpp"
#include "cli_wire_auth.hpp"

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
#include <limits>
#include <memory>
#include <mutex>
#include <limits>
#include <random>
#include <regex>
#include <sstream>
#include <string_view>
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
#include "downloader_external.hpp"
#include "cli_wire_download.hpp"
#include "cli_wire_general.hpp"
#include "extractor_base.hpp"
#include "options.hpp"  // kSponsorBlockCategories
#include "process_runner.hpp"
#include "http_fetcher.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"
#include "utils_networking.hpp"


namespace ytdlp {
using namespace cli_detail;
using namespace std::string_view_literals;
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

bool cli_quiet(const CliOptions& opts) {
    if (opts.quiet) return *opts.quiet;
    // Upstream: any_getting or print_json or forceprint (the CLI
    // has no --print yet, so forceprint cannot occur here).
    return opts.dump_json || opts.dump_single_json || opts.print_json ||
           opts.get_url || opts.get_title || opts.get_id ||
           opts.get_thumbnail || opts.get_description ||
           opts.get_duration || opts.get_filename || opts.get_format;
}
bool cli_noprogress(const CliOptions& opts) {
    return opts.noprogress ? *opts.noprogress : cli_quiet(opts);
}
bool cli_screen_suppressed(const CliOptions& opts) {
    return cli_quiet(opts) && !opts.verbose;
}
std::string sanitize_log_text(const std::string& s) {
    std::string out;
    out.reserve(s.size());
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c == 0xC2 && i + 1 < s.size()) {
            unsigned char c2 = static_cast<unsigned char>(s[i + 1]);
            if (c2 >= 0x80 && c2 <= 0x9F) {  // C1 control, UTF-8 form
                out += '?';
                ++i;
                continue;
            }
        }
        if ((c < 0x20 && c != '\t') || c == 0x7F)
            out += '?';
        else
            out += static_cast<char>(c);
    }
    return out;
}
bool cli_color_enabled(const CliOptions& opts, const char* stream) {
    auto it = opts.color.find(stream);
    std::string policy = it == opts.color.end() ? "auto" : it->second;
    if (policy == "always") return true;
    if (policy == "never" || policy == "no_color") return false;
    // auto / auto-tty / no_color-tty: terminal sequences only.
    if (policy == "no_color-tty") return false;
    if (policy == "auto") {
        if (const char* nc = std::getenv("NO_COLOR"); nc && *nc)
            return false;
    }
    if (const char* term = std::getenv("TERM");
        term && lower(term) == "dumb")
        return false;
#if defined(__unix__) || defined(__APPLE__)
    return ::isatty(std::string(stream) == "stderr" ? 2 : 1) == 1;
#elif defined(_WIN32)
    return ::_isatty(std::string(stream) == "stderr" ? 2 : 1) == 1;
#else
    return false;
#endif
}
CliErrFilterBuf::CliErrFilterBuf(std::ostream& sink, const CliOptions& opts)
    : sink_(sink), opts_(opts) {}
CliErrFilterBuf::~CliErrFilterBuf() { flush_partial(); }
void CliErrFilterBuf::emit_segment(char delim) {
    std::string seg = sanitize_log_text(line_);
    line_.clear();
    if (starts_with(seg, "WARNING:")) {
        if (opts_.no_warnings) {
            if (opts_.verbose) sink_ << "[debug] " << seg;
            else return;  // drop line and its delimiter
        } else if (cli_color_enabled(opts_, "stderr")) {
            sink_ << "\x1b[33mWARNING:\x1b[0m" << seg.substr(8);
        } else {
            sink_ << seg;
        }
    } else if (starts_with(seg, "ERROR:") &&
               cli_color_enabled(opts_, "stderr")) {
        sink_ << "\x1b[31mERROR:\x1b[0m" << seg.substr(6);
    } else {
        sink_ << seg;
    }
    if (delim) sink_.put(delim);
}
void CliErrFilterBuf::flush_partial() {
    if (!line_.empty()) emit_segment(0);
    sink_.flush();
}
int CliErrFilterBuf::overflow(int c) {
    if (c == EOF) return EOF;
    char ch = static_cast<char>(c);
    if (ch == '\n' || ch == '\r') emit_segment(ch);
    else line_ += ch;
    return c;
}
int CliErrFilterBuf::sync() {
    flush_partial();
    return 0;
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

// SponsorBlock category set expansion: orderedSet_from_options
// with the _set_from_options_callback aliases (all / default,
// "-cat" excludes). Repeated options accumulate onto `current`.
// Returns false with *error naming the offending token.
bool expand_sponsorblock_categories(std::vector<std::string>& current,
                                    const std::string& value,
                                    bool remove_side,
                                    std::string* error) {
    std::vector<std::string> allowed;
    for (const auto& c : kSponsorBlockCategories) {
        bool non_skippable =
            std::find(kSponsorBlockNonSkippable.begin(),
                      kSponsorBlockNonSkippable.end(),
                      c) != kSponsorBlockNonSkippable.end();
        if (!remove_side || !non_skippable) allowed.push_back(c);
    }
    std::vector<std::string> tokens;
    size_t pos = 0;
    while (pos <= value.size()) {
        size_t comma = value.find(',', pos);
        tokens.push_back(lower(trim(
            value.substr(pos, comma == std::string::npos
                                  ? std::string::npos
                                  : comma - pos))));
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    std::function<bool(const std::vector<std::string>&)> apply =
        [&](const std::vector<std::string>& toks) -> bool {
        for (std::string tok : toks) {
            bool discard = !tok.empty() && tok[0] == '-';
            if (discard) tok = tok.substr(1);
            std::vector<std::string> alias;
            if (tok == "all") alias = allowed;
            else if (tok == "default")
                alias = remove_side
                            ? std::vector<std::string>{"all", "-filler"}
                            : std::vector<std::string>{"all"};
            if (!alias.empty()) {
                if (discard) {
                    for (auto& a : alias)
                        a = (!a.empty() && a[0] == '-') ? a.substr(1)
                                                        : "-" + a;
                }
                if (!apply(alias)) return false;
                continue;
            }
            if (std::find(allowed.begin(), allowed.end(), tok) ==
                allowed.end()) {
                if (error) *error = tok;
                return false;
            }
            if (discard) {
                current.erase(std::remove(current.begin(),
                                          current.end(), tok),
                              current.end());
            } else if (std::find(current.begin(), current.end(),
                                 tok) == current.end()) {
                current.push_back(tok);
            }
        }
        return true;
    };
    return apply(tokens);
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
    if (!(sec > 0) || !std::isfinite(sec)) return "";
    long long s = static_cast<long long>(
        std::min(sec + 0.5, 9.0e18));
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
// fetch per 24h (cache file <cache root>/ytdlp-cpp/version-check,
// i.e. ~/.cache/yt-dlp/ytdlp-cpp/version-check by default, so
// --cache-dir relocates it, --rm-cache-dir deletes it and
// --no-cache-dir disables reading/writing it;
// YTDLP_CPP_VERSION_CHECK_CACHE overrides the path for tests and
// wins over --cache-dir); every failure is silent. The fetch itself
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
    } else if (opts.no_cache_dir) {
        cache_path.clear();  // fetch + warn, but no filesystem cache
    } else if (!opts.cache_dir.empty()) {
        cache_path =
            expand_path(opts.cache_dir) + "/ytdlp-cpp/version-check";
    } else if (const char* xdg = std::getenv("XDG_CACHE_HOME");
               xdg && *xdg) {
        cache_path = std::string(xdg) + "/yt-dlp/ytdlp-cpp/version-check";
    } else if (const char* home = std::getenv("HOME"); home && *home) {
        cache_path =
            std::string(home) + "/.cache/yt-dlp/ytdlp-cpp/version-check";
    } else if (const char* profile = std::getenv("USERPROFILE");
               profile && *profile) {
        // Native Windows has no HOME; keep the same layout.
        cache_path = std::string(profile) +
                     "/.cache/yt-dlp/ytdlp-cpp/version-check";
    } else {
        return;
    }
    std::int64_t now = static_cast<std::int64_t>(std::time(nullptr));
    std::optional<LatestRelease> latest;
    bool fresh = false;
    {
        std::ifstream in(cache_path.empty() ? "/dev/null" : cache_path);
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
        if (!cache_path.empty() && cp.has_parent_path())
            std::filesystem::create_directories(cp.parent_path(), ec);
        // No-follow: a pre-planted symlink at the cache path must
        // not redirect this write onto another file.
        if (!cache_path.empty()) {
          if (std::FILE* out = open_output_nofollow(cache_path)) {
            std::fprintf(out, "%lld\n%s\n%s\n",
                         static_cast<long long>(now),
                         latest ? latest->version.c_str() : "",
                         latest ? latest->url.c_str() : "");
            std::fclose(out);
          }
        }
    }
    if (latest && compare_versions(latest->version, cli_version()) > 0) {
        err << "WARNING: ytdlp-cpp " << cli_version()
            << " is outdated; latest version is " << latest->version
            << " (" << latest->url << ")\n";
    }
}

}  // namespace cli_detail

std::map<std::string, std::string> cli_http_headers(
    const CliOptions& opts) {
    std::map<std::string, std::string> out = opts.headers;
    out.erase("cookie");
    // Upstream: opts.headers.setdefault('User-Agent', ...) on a
    // dict whose --add-headers keys are lowercased adds a second,
    // capitalised entry, and HTTPHeaderDict canonicalisation then
    // lets the later (capitalised) one win. Net effect, verified
    // against the pinned oracle: --user-agent/--referer beat a
    // same-name --add-headers entry regardless of order.
    if (opts.user_agent) {
        out.erase("user-agent");
        out["User-Agent"] = *opts.user_agent;
    }
    if (opts.referer) {
        out.erase("referer");
        out["Referer"] = *opts.referer;
    }
    // Geo-bypass XFF (--xff CIDR/country): upstream fills
    // X-Forwarded-For only when absent (extractor setdefault /
    // _calc_headers), so an explicit --add-headers value wins.
    // This map is both the session default headers and the
    // params http_headers, so native and external downloaders
    // see the same fake IP.  --geo-bypass/--no-geo-bypass alone
    // yield no address without extractor geo context, exactly
    // like upstream's _initialize_geo_bypass.
    if (!out.count("x-forwarded-for") &&
        !out.count("X-Forwarded-For")) {
        if (std::string xff = geo_bypass_xff(opts.geo_bypass);
            !xff.empty())
            out["X-Forwarded-For"] = xff;
    }
    return out;
}

void apply_cli_header_cookies(const CliOptions& opts,
                              YoutubeDLCookieJar& jar) {
    auto it = opts.headers.find("cookie");
    if (it == opts.headers.end()) return;
    // Parse "name=value; name2=value2" (attributes were already
    // rejected at parse time, upstream _load_cookies parity).
    std::vector<std::pair<std::string, std::string>> pairs;
    size_t pos = 0;
    while (pos <= it->second.size()) {
        size_t semi = it->second.find(';', pos);
        std::string pair = trim(it->second.substr(pos, semi - pos));
        size_t eq = pair.find('=');
        if (eq != std::string::npos && eq > 0) {
            std::string name = trim(pair.substr(0, eq));
            std::string value = trim(pair.substr(eq + 1));
            if (!name.empty() &&
                name.find_first_of(" \t\r\n") == std::string::npos)
                pairs.emplace_back(name, value);
        }
        if (semi == std::string::npos) break;
        pos = semi + 1;
    }
    if (pairs.empty()) return;
    for (const std::string& url : opts.urls) {
        UrlAuthority a = parse_url_authority(url);
        if (!a.valid || (a.scheme != "http" && a.scheme != "https") ||
            a.host.empty())
            continue;
        for (const auto& [name, value] : pairs) {
            Cookie c;
            c.name = name;
            c.value = value;
            c.domain = a.host;
            c.path = "/";
            // Upstream scopes to ".<hostname>" (subdomains
            // included); never widen to a public suffix or an
            // IP literal, where host-only is the safe scope.
            c.host_only = is_public_suffix_domain(a.host) ||
                          is_ip_like_domain(a.host);
            c.domain_initial_dot = !c.host_only;
            // Tighter than upstream (secure=False): a cookie
            // scoped from an https input is not sent over http.
            c.secure = a.scheme == "https";
            jar.set_cookie(std::move(c));
        }
    }
}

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
        "      --check-formats     Select only from formats that are\n"
        "                          actually downloadable (probe each\n"
        "                          candidate before selecting it)\n"
        "      --check-all-formats Probe every format (and thumbnail)\n"
        "                          and drop the undownloadable ones\n"
        "      --no-check-formats  Do not probe formats, not even DRM /\n"
        "                          untested ones (default probes those)\n"
        "      --list-formats-old  List formats in the old 4-column\n"
        "                          layout instead of a table\n"
        "  -j, --dump-json         Print the info dict as JSON and exit\n"
        "  -f, --format SPEC       Format selection: a format_id (see -F),\n"
        "                          best (default), worst, bestvideo,\n"
        "                          bestaudio, or an extension (mp4, m4a).\n"
        "                          Filters: best[height<=720], best[ext=mp4].\n"
        "                          Merge: bestvideo+bestaudio (needs ffmpeg)\n"
        "  -S, --format-sort SORTORDER\n"
        "                          Sort formats by the given fields, e.g.\n"
        "                          'res:720,fps' or '+size' (repeatable;\n"
        "                          later -S takes precedence)\n"
        "      --format-sort-reset Disregard previous -S and reset to\n"
        "                          the default sort order\n"
        "      --format-sort-force, --S-force\n"
        "                          User sort order takes precedence over\n"
        "                          all fields (--no-format-sort-force\n"
        "                          restores the default)\n"
        "      --all-formats       Download all formats (same as -f all)\n"
        "      --video-multistreams\n"
        "                          Allow multiple video streams in one\n"
        "                          merged file (e.g. -f bv+bv.2+ba)\n"
        "      --audio-multistreams\n"
        "                          Allow multiple audio streams in one\n"
        "                          merged file (e.g. -f bv+ba+ba.2)\n"
        "      --prefer-free-formats\n"
        "                          Prefer free containers (webm) over\n"
        "                          non-free ones of the same quality\n"
        "  -o, --output TEMPLATE   Output filename template, e.g.\n"
        "                          '%(title)s [%(id)s].%(ext)s' (default)\n"
        "  -s, --simulate          Do not download the video and do\n"
        "                          not write anything to disk\n"
        "      --no-simulate       Download even if printing/listing\n"
        "                          options are used\n"
        "  -g, --get-url           Print the selected format URL and exit\n"
        "      --user-agent UA     Override the HTTP User-Agent\n"
        "      --proxy URL         HTTP/HTTPS/SOCKS proxy, e.g.\n"
        "                          socks5://user:pass@127.0.0.1:1080/;\n"
        "                          empty (--proxy '') or unset =\n"
        "                          direct (env proxies never read)\n"
        "      --referer URL       Set the HTTP Referer\n"
        "      --add-headers FIELD:VALUE\n"
        "                          Custom HTTP header; can be used\n"
        "                          multiple times\n"
        "      --cookies FILE      Netscape cookies.txt to read cookies\n"
        "                          from and save the updated jar back to\n"
        "      --cookies-from-browser BROWSER[:PROFILE]\n"
        "                          Load cookies from a browser profile\n"
        "                          (chrome, chromium, firefox, brave,\n"
        "                          edge, opera, vivaldi, whale, safari)\n"
        "      --force-overwrites  Re-download even if the file exists\n"
        "                          (alias --yes-overwrites; implies\n"
        "                          --no-continue)\n"
        "  -w, --no-overwrites     Do not overwrite any files\n"
        "      --no-force-overwrites\n"
        "                          Default overwrite behaviour\n"
        "  -P, --paths [TYPES:]PATH\n"
        "                          Download directory; TYPES is home\n"
        "                          (default) or temp\n"
        "      --restrict-filenames\n"
        "                          ASCII-only filenames, no spaces/&\n"
        "      --windows-filenames Force Windows-compatible names\n"
        "      --trim-filenames LENGTH\n"
        "                          Limit filename length (no ext)\n"
        "      --load-info-json FILE\n"
        "                          Download from a saved info JSON\n"
        "      --encoding ENCODING Force the specified encoding for\n"
        "                          stdout/stderr (experimental)\n"
        "      --bidi-workaround   Work around terminals that lack\n"
        "                          bidirectional text support.\n"
        "                          Requires bidiv or fribidi in PATH\n"
        "  -x, --extract-audio     Extract audio (needs ffmpeg)\n"
        "      --merge-output-format FORMAT\n"
        "                          Containers for merging formats,\n"
        "                          separated by \"/\" (e.g. mp4/mkv;\n"
        "                          avi, flv, mkv, mov, mp4, webm)\n"
        "      --allow-unplayable-formats\n"
        "                          List/download unplayable (DRM)\n"
        "                          formats too (developer option;\n"
        "                          conflicts disable embed/extract/\n"
        "                          remux options, formats not merged)\n"
        "      --ignore-dynamic-mpd\n"
        "                          Do not process dynamic DASH\n"
        "                          manifests (alias:\n"
        "                          --no-allow-dynamic-mpd; default\n"
        "                          --allow-dynamic-mpd)\n"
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
        "      --write-description Write description to .description\n"
        "      --write-info-json   Write metadata to .info.json\n"
        "      --write-comments    Fetch comments into the infojson\n"
        "      --write-link        Write internet shortcut file\n"
        "      --skip-download     Do not download the video; write\n"
        "      --proxy URL         Use the specified HTTP/HTTPS/SOCKS\n"
        "                          proxy (--proxy \"\" = direct)\n"
        "      --source-address IP Client-side IP address to bind to\n"
        "  -4, --force-ipv4        Make all connections via IPv4\n"
        "  -6, --force-ipv6        Make all connections via IPv6\n"
        "      --socket-timeout SECONDS\n"
        "                          Time to wait before giving up\n"
        "      --geo-verification-proxy URL\n"
        "                          Proxy for geo-restriction checks\n"
        "      --xff VALUE         Fake X-Forwarded-For: default,\n"
        "                          never, a country code or CIDR\n"
        "      --enable-file-urls  Enable file:// URLs (native fetch\n"
        "                          and external downloaders)\n"
        "  -q, --quiet             Quiet mode (with -v, log to stderr)\n"
        "      --no-quiet          Deactivate quiet mode\n"
        "      --no-warnings       Ignore warnings\n"
        "      --no-progress       Do not print progress bar\n"
        "      --progress          Show progress bar even in quiet mode\n"
        "      --progress-template [TYPES:]TEMPLATE\n"
        "                          Template for progress outputs\n"
        "      --progress-delta SECONDS\n"
        "                          Time between progress outputs\n"
        "  -v, --verbose           Print debugging information\n"
        "      --dump-pages        Print downloaded pages (base64)\n"
        "      --write-pages       Write downloaded pages to .dump files\n"
        "      --load-pages        Load pages from .dump files\n"
        "      --print-traffic     Display HTTP traffic (no headers/body)\n"
        "      --color [STREAM:]POLICY\n"
        "                          always/auto/never/no_color/...\n"
        "      --no-colors         Disable colors\n"
        "                          all related files (alias:\n"
        "                          --no-download)\n"
        "      --write-description Write video description to a\n"
        "                          .description file\n"
        "      --write-info-json   Write video metadata to a\n"
        "                          .info.json file\n"
        "      --no-write-playlist-metafiles\n"
        "                          Do not write playlist metadata\n"
        "      --no-clean-info-json  Write all fields to the infojson\n"
        "      --write-comments    Retrieve comments into the infojson\n"
        "                          (implies --write-info-json)\n"
        "      --load-info-json FILE\n"
        "                          JSON file containing the video\n"
        "                          information to process instead of\n"
        "                          a URL ('-' reads stdin)\n"
        "      --write-link        Write an internet shortcut file\n"
        "                          (.url/.webloc/.desktop by platform)\n"
        "      --write-url-link    Write a .url internet shortcut\n"
        "      --write-webloc-link Write a .webloc internet shortcut\n"
        "      --write-desktop-link\n"
        "                          Write a .desktop internet shortcut\n"
        "      --max-filesize SIZE Abort download if the file is larger\n"
        "                          than SIZE, e.g. 50k or 44.6M\n"
        "  -R, --retries N         Download retries (default 10), or\n"
        "                          \"infinite\"; likewise\n"
        "                          --fragment-retries (10),\n"
        "                          --file-access-retries (3) and\n"
        "                          --extractor-retries (3)\n"
        "      --retry-sleep [TYPE:]EXPR\n"
        "                          Sleep between retries; TYPE is http\n"
        "                          (default), fragment, file_access or\n"
        "                          extractor; EXPR is seconds,\n"
        "                          linear=START[:END[:STEP]] or\n"
        "                          exp=START[:END[:BASE]]\n"
        "  -r, --limit-rate RATE   Maximum download rate, e.g. 50K\n"
        "      --throttled-rate RATE\n"
        "                          Minimum rate before throttling is\n"
        "                          assumed, e.g. 100K\n"
        "  -N, --concurrent-fragments N\n"
        "                          Download N fragments/segments in\n"
        "                          parallel (default 1, capped at 32;\n"
        "                          appended in order; sequential under\n"
        "                          --max-filesize)\n"
        "      --downloader [PROTO:]NAME\n"
        "                          External downloader to use, optionally\n"
        "                          per protocol (http, ftp, m3u8, dash,\n"
        "                          rtmp): native, aria2c, axel, curl,\n"
        "                          ffmpeg, httpie, wget, or a path to one\n"
        "                          of those. Repeatable, e.g.\n"
        "                          --downloader aria2c\n"
        "                          --downloader \"dash,m3u8:native\"\n"
        "                          (alias: --external-downloader)\n"
        "      --downloader-args NAME:ARGS\n"
        "                          Arguments for the external downloader\n"
        "                          (shlex-split, passed as argv, never\n"
        "                          through a shell); ffmpeg_i/ffmpeg_o\n"
        "                          position prefixes are supported.\n"
        "                          Repeatable (alias:\n"
        "                          --external-downloader-args)\n"
        "      --hls-prefer-native Use the native HLS downloader\n"
        "      --hls-prefer-ffmpeg Use ffmpeg for HLS downloads\n"
        "      --min-filesize SIZE Abort download if the file is smaller\n"
        "                          than SIZE, e.g. 50k or 44.6M\n"
        "      --min-views COUNT   Skip videos with fewer views\n"
        "      --max-views COUNT   Skip videos with more views\n"
        "      --age-limit YEARS   Download only videos suitable for\n"
        "                          the given age\n"
        "      --max-downloads NUMBER\n"
        "                          Abort after downloading NUMBER files\n"
        "                          (0 = no limit)\n"
        "      --break-per-input   Reset --max-downloads per input URL\n"
        "  -I, --playlist-items SPEC\n"
        "                          Playlist items to download, e.g.\n"
        "                          \"1,3-5,7:9:2,-1\"\n"
        "      --playlist-start N / --playlist-end N\n"
        "                          Playlist item range (ignored when\n"
        "                          --playlist-items is given)\n"
        "      --flat-playlist     List playlist entries, do not\n"
        "                          extract or download them\n"
        "      --lazy-playlist     Process entries as they are received\n"
        "      --skip-playlist-after-errors N\n"
        "                          Skip the rest of a playlist after N\n"
        "                          failed entries\n"
        "      --buffer-size SIZE  Socket receive buffer size\n"
        "      --http-chunk-size SIZE\n"
        "                          Chunk size for HTTP downloads\n"
        "      --audio-format FMT  mp3, wav, m4a, opus, flac, best\n"
        "      --exec [WHEN:]CMD   Execute a shell command (repeatable;\n"
        "                          WHEN: pre_process, after_filter, video,\n"
        "                          before_dl, post_process, after_move\n"
        "                          (default), after_video, playlist).\n"
        "                          %(field)q/d/f/i expansions only;\n"
        "                          no field = filepath appended quoted\n"
        "      --no-exec           Remove any previously defined --exec\n"
        "  -h, --help              Show this help\n"
        "      --version           Show version\n"
        "      --no-update-check   Do not check for a newer release\n"
        "      --cache-dir DIR     Directory for cached data (default\n"
        "                          ${XDG_CACHE_HOME}/yt-dlp)\n"
        "      --no-cache-dir      Disable filesystem caching\n"
        "      --rm-cache-dir      Delete all filesystem cache files\n"
        "  -U, --update            Download the latest release archive\n"
        "                          for this platform and verify its\n"
        "                          SHA-256 (saved in the current\n"
        "                          directory; extract to install)\n"
        "\n"
        "Direct HTTP(S) files and HLS (VOD, incl. AES-128) are downloaded\n"
        "natively; RTMP/RTMPE downloads are delegated to ffmpeg. DASH\n"
        "and live streams are not supported yet and fail with an\n"
        "explicit error. Cookies (--cookies /\n"
        "--cookies-from-browser) are sent on extraction, downloads and\n"
        "redirects; use them for login/age-restricted content.\n"
        "Username/password, netrc and OAuth login are not supported;\n"
        "log in in your browser and pass its cookies instead.\n"
        "--video-password and Adobe Pass (--ap-mso/--ap-username/\n"
        "--ap-password) are passed to extractors that support them.\n";
}

namespace {

// Parsed --download-sections, mirroring upstream parse_chapters
// (advanced=True) + download_range_func. Timestamps are capped at
// ~10 years: upstream parse_duration accepts arbitrary digit
// strings, and an uncapped value (1e100-style digit strings) must
// not reach ffmpeg argv or a double->int cast downstream.
constexpr double kMaxSectionTime = 315576000.0;  // 10 years, sec

struct ParsedSections {
    std::vector<std::regex> chapters;
    std::vector<std::pair<double, double>> ranges;  // end may be inf
    bool from_url = false;
};

std::optional<double> section_timestamp(const std::string& raw,
                                        bool allow_inf) {
    std::string s = trim(raw);
    if (s == "inf" || s == "infinite")
        return allow_inf
                   ? std::optional<double>(
                         std::numeric_limits<double>::infinity())
                   : std::nullopt;
    auto v = parse_duration(s);
    if (!v || !std::isfinite(*v) || *v < 0 || *v > kMaxSectionTime)
        return std::nullopt;
    return v;
}

std::optional<ParsedSections> parse_sections(
    const std::vector<std::string>& sections, std::string* error) {
    ParsedSections out;
    auto fail = [&](const std::string& msg)
        -> std::optional<ParsedSections> {
        if (error) *error = msg;
        return std::nullopt;
    };
    for (const std::string& sec : sections) {
        if (sec == "*from-url") {
            out.from_url = true;
            continue;
        }
        if (sec.empty() || sec[0] != '*') {
            // Chapter-title regex (upstream re.compile at parse).
            if (sec.empty())
                return fail("invalid --download-sections value: "
                            "empty chapter regex");
            try {
                out.chapters.emplace_back(sec);
            } catch (const std::regex_error& e) {
                return fail("invalid --download-sections regex \"" +
                            sec + "\": " + e.what());
            }
            continue;
        }
        // "*start-end[,start-end...]"; either side may be empty
        // (0 / inf) or negative (from the end), as upstream.
        std::string body = sec.substr(1);
        size_t pos = 0;
        while (true) {
            size_t comma = body.find(',', pos);
            std::string range = trim(body.substr(
                pos, comma == std::string::npos ? comma
                                                : comma - pos));
            // Split start/end on the '-' that is not a leading
            // sign: "-30--10" = [-30, -10], "10-" = [10, inf].
            std::string start_s, end_s;
            bool have_dash = false;
            for (size_t k = 1; k < range.size(); ++k) {
                if (range[k] == '-') {
                    start_s = range.substr(0, k);
                    end_s = range.substr(k + 1);
                    have_dash = true;
                    break;
                }
            }
            if (!have_dash || range == "-")
                return fail("invalid --download-sections time range "
                            "\"" +
                            sec + "\": must be of the form "
                            "\"*start-end\"");
            auto side = [&](const std::string& raw, bool is_end,
                            double dflt) -> std::optional<double> {
                std::string s = trim(raw);
                if (s.empty()) return dflt;
                bool neg = s[0] == '-';
                if (neg) s = trim(s.substr(1));
                if (s.empty()) return std::nullopt;
                auto v = section_timestamp(s, is_end);
                if (!v) return std::nullopt;
                if (neg && std::isinf(*v)) return std::nullopt;
                return neg ? -*v : *v;
            };
            auto start = side(start_s, false, 0);
            auto end = side(
                end_s, true,
                std::numeric_limits<double>::infinity());
            if (!start || !end)
                return fail("invalid --download-sections time range "
                            "\"" +
                            sec + "\": must be of the form "
                            "\"*start-end\" with finite timestamps "
                            "(inf only as the end)");
            out.ranges.emplace_back(*start, *end);
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
    }
    return out;
}

double handle_negative(double t, double duration) {
    // Upstream _handle_negative_timestamp.
    return (duration > 0 && t < 0) ? std::max(duration + t, 0.0) : t;
}

}  // namespace

bool validate_download_sections(
    const std::vector<std::string>& sections, std::string* error) {
    return parse_sections(sections, error).has_value();
}

std::optional<std::vector<DownloadSectionRange>>
resolve_download_sections(const std::vector<std::string>& sections,
                          const Value& info, std::string* error) {
    auto parsed = parse_sections(sections, error);
    if (!parsed) return std::nullopt;
    std::vector<DownloadSectionRange> out;
    double duration = fnum(info, "duration");
    if (!std::isfinite(duration) || duration < 0) duration = 0;
    const Value* chapters = info.find("chapters");
    for (const std::regex& re : parsed->chapters) {
        if (!chapters || !chapters->is_array()) break;
        int idx = 0;
        for (const Value& ch : chapters->as_array()) {
            std::string title = fstr(ch, "title");
            bool match = false;
            try {
                match = std::regex_search(title, re);
            } catch (const std::regex_error&) {
                match = false;
            }
            if (match) {
                DownloadSectionRange r;
                r.start_time = fnum(ch, "start_time");
                const Value* e = ch.find("end_time");
                r.end_time =
                    (e && e->is_number())
                        ? e->as_number()
                        : std::numeric_limits<double>::infinity();
                r.title = title;
                r.index = idx;
                out.push_back(r);
            }
            ++idx;
        }
    }
    for (const auto& [start, end] : parsed->ranges) {
        DownloadSectionRange r;
        r.start_time = handle_negative(start, duration);
        r.end_time = handle_negative(end, duration);
        out.push_back(r);
    }
    if (parsed->from_url) {
        double s = fnum(info, "start_time");
        double e = fnum(info, "end_time");
        if (s != 0 || e != 0) {
            DownloadSectionRange r;
            r.start_time = s;
            r.end_time = e != 0
                             ? e
                             : std::numeric_limits<double>::infinity();
            out.push_back(r);
        } else if (parsed->ranges.empty() &&
                   parsed->chapters.empty()) {
            // Upstream: *from-url with no start/end in the info
            // dict yields {} -- the whole video.
            DownloadSectionRange r;
            r.start_time = 0;
            r.end_time = std::numeric_limits<double>::infinity();
            out.push_back(r);
        }
    }
    for (const auto& r : out) {
        if (!std::isfinite(r.start_time) || r.start_time < 0 ||
            !(r.end_time > r.start_time)) {
            if (error)
                *error = "invalid --download-sections range: end "
                         "must be after start";
            return std::nullopt;
        }
    }
    return out;
}

namespace {
// --xff validation, mirroring upstream validate_options: the
// value must be "default"/"never" (any case), a two-letter
// country code (unknown codes are accepted upstream and simply
// yield no X-Forwarded-For), or an IPv4 CIDR block that
// GeoUtils.random_ipv4 can parse.
bool valid_xff_value(const std::string& v) {
    std::string low = lower(v);
    if (low == "default" || low == "never") return true;
    if (v.size() == 2 && std::isalpha((unsigned char)v[0]) &&
        std::isalpha((unsigned char)v[1]))
        return true;
    size_t slash = v.find('/');
    if (slash == std::string::npos) return false;
    std::string addr = v.substr(0, slash), prefix = v.substr(slash + 1);
    if (prefix.empty() || prefix.size() > 2) return false;
    for (char c : prefix)
        if (!std::isdigit((unsigned char)c)) return false;
    if (std::stoi(prefix) > 32) return false;
    int octets = 0;
    size_t pos = 0;
    while (pos <= addr.size()) {
        size_t dot = addr.find('.', pos);
        std::string part = addr.substr(pos, dot - pos);
        if (part.empty() || part.size() > 3) return false;
        for (char c : part)
            if (!std::isdigit((unsigned char)c)) return false;
        if (std::stoi(part) > 255) return false;
        ++octets;
        if (dot == std::string::npos) break;
        pos = dot + 1;
    }
    return octets == 4;
}
// Proxy URLs reach libcurl / the curl argv verbatim; whitespace
// and control bytes have no valid use there and would only
// enable log/header confusion, so reject them up front.
bool valid_proxy_value(const std::string& v) {
    for (unsigned char c : v)
        if (c <= ' ' || c == 0x7f) return false;
    return true;
}
// --source-address is an IP literal to bind (upstream passes it
// to the socket bind); interface names are not accepted.
bool valid_source_address(const std::string& v) {
    if (v.empty()) return false;
    for (char c : v) {
        bool ok = std::isxdigit((unsigned char)c) || c == '.' ||
                  c == ':' || c == '%';
        if (!ok) return false;
    }
    return v.find('.') != std::string::npos ||
           v.find(':') != std::string::npos;
}
// ---- retry/rate numeric validation (upstream validate_options) ----
// Oracle: yt-dlp parse_options on the pinned upstream. Retry
// counts go through Python int() (whitespace, sign and single
// underscores between digits allowed; "inf"/"infinite" are
// the only non-integer spellings, case-sensitive) and must be
// >= 0. Rates go through parse_bytes (strict NUMBER_RE, so no
// sign/leading space/exponent, 1024-based single-letter
// suffix, round-half-even); --limit-rate must round to > 0,
// --throttled-rate may be 0. Concurrent fragments is an
// optparse int (0x/0b/leading-0 octal) and must be > 0.

bool py_int_syntax(const std::string& raw, bool& neg,
                   std::string& digits) {
    std::string s = trim(raw);
    neg = false;
    size_t i = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
        neg = s[i] == '-';
        ++i;
    }
    digits.clear();
    for (size_t k = i; k < s.size(); ++k) {
        char c = s[k];
        if (c == '_') {
            // Python: single underscores between digits only.
            if (k == i || k + 1 >= s.size() ||
                !std::isdigit((unsigned char)s[k - 1]) ||
                !std::isdigit((unsigned char)s[k + 1]))
                return false;
            continue;
        }
        if (!std::isdigit((unsigned char)c)) return false;
        digits += c;
    }
    return !digits.empty();
}

bool parse_retry_count(const std::string& raw, const char* opt,
                       const char* upstream_name, double& out,
                       std::string& error) {
    if (raw == "inf" || raw == "infinite") {
        out = std::numeric_limits<double>::infinity();
        return true;
    }
    bool neg = false;
    std::string digits;
    if (!py_int_syntax(raw, neg, digits)) {
        error = std::string("invalid ") + upstream_name +
                " retry count \"" + raw + "\" given (" + opt + ")";
        return false;
    }
    double v = 0;
    for (char c : digits) v = v * 10 + (c - '0');  // may reach inf: capped in params
    if (neg && v != 0) {
        error = std::string(upstream_name) + " retry count \"" + raw +
                "\" must be positive or 0 (" + opt + ")";
        return false;
    }
    out = v;
    return true;
}

bool parse_rate_bytes(const std::string& raw, const char* opt,
                      bool strict_positive, double& out,
                      std::string& error) {
    auto fail = [&]() {
        error = std::string("invalid ") + opt + " value: " + raw +
                " (expected e.g. 50K or 4.2M)";
        return false;
    };
    size_t i = 0;
    while (i < raw.size() && std::isdigit((unsigned char)raw[i])) ++i;
    if (i == 0) return fail();
    size_t num_end = i;
    if (i < raw.size() && raw[i] == '.') {
        size_t j = i + 1;
        while (j < raw.size() && std::isdigit((unsigned char)raw[j])) ++j;
        if (j == i + 1) return fail();  // "5." is not NUMBER_RE
        num_end = j;
    }
    size_t pos = num_end;
    while (pos < raw.size() && std::isspace((unsigned char)raw[pos])) ++pos;
    double mult = 1;
    if (pos < raw.size()) {
        if (pos + 1 != raw.size()) return fail();
        const char* units = "KMGTPEZY";
        char u = static_cast<char>(
            std::toupper((unsigned char)raw[pos]));
        const char* hit = std::strchr(units, u);
        if (!hit) return fail();
        mult = std::pow(1024.0, double(hit - units) + 1);
    } else if (pos != raw.size() || num_end != raw.size()) {
        return fail();  // trailing space with no unit ("50 ")
    }
    double num = std::strtod(raw.substr(0, num_end).c_str(), nullptr);
    // Python round(): half-even. Cap at INT64_MAX (see cli.hpp).
    double v = std::nearbyint(num * mult);
    if (!(v >= 0)) return fail();  // NaN guard; pattern is non-negative
    if (v > 9223372036854775807.0) v = 9223372036854775807.0;
    if (strict_positive && v == 0) {
        error = std::string(opt) + " \"" + raw + "\" must be positive";
        return false;
    }
    out = v;
    return true;
}

bool parse_concurrent(const std::string& raw, long long& out,
                      std::string& error) {
    auto fail = [&]() {
        error = "option --concurrent-fragments: invalid integer value: " +
                raw;
        return false;
    };
    std::string s = trim(raw);
    bool neg = false;
    size_t i = 0;
    if (i < s.size() && (s[i] == '+' || s[i] == '-')) {
        neg = s[i] == '-';
        ++i;
    }
    std::string digits;
    for (size_t k = i; k < s.size(); ++k) {
        if (s[k] == '_') {
            if (k == i || k + 1 >= s.size() ||
                !std::isalnum((unsigned char)s[k - 1]) ||
                !std::isalnum((unsigned char)s[k + 1]))
                return fail();
            continue;
        }
        digits += s[k];
    }
    if (digits.empty()) return fail();
    int base = 10;
    std::string body = digits;
    std::string low = lower(digits);
    if (low.rfind("0x", 0) == 0) {
        base = 16;
        body = digits.substr(2);
    } else if (low.rfind("0b", 0) == 0) {
        base = 2;
        body = digits.substr(2);
    } else if (digits.size() > 1 && digits[0] == '0') {
        base = 8;
    }
    if (body.empty()) return fail();
    double v = 0;
    for (char c : body) {
        int d = -1;
        if (c >= '0' && c <= '9') d = c - '0';
        else if (c >= 'a' && c <= 'f') d = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') d = c - 'A' + 10;
        if (d < 0 || d >= base) return fail();
        v = v * base + d;  // saturates via the cap below
    }
    if (neg) v = -v;
    if (!(v > 0)) {
        error = "concurrent fragments \"" + raw +
                "\" must be positive (--concurrent-fragments)";
        return false;
    }
    out = v > 2147483647.0 ? 2147483647LL : (long long)v;
    return true;
}

// One NUMBER of a retry-sleep EXPR: \d+(\.\d+)?, capped at
// 86400 like the other CLI sleep options (upstream has no
// cap; an explicit error beats an effectively-infinite
// sleep_for in the constant-sleep consumer).
bool retry_sleep_number(const std::string& s, size_t& pos, double& out) {
    size_t i = pos;
    while (i < s.size() && std::isdigit((unsigned char)s[i])) ++i;
    if (i == pos) return false;
    if (i < s.size() && s[i] == '.') {
        size_t j = i + 1;
        while (j < s.size() && std::isdigit((unsigned char)s[j])) ++j;
        if (j == i + 1) return false;
        i = j;
    }
    out = std::strtod(s.substr(pos, i - pos).c_str(), nullptr);
    if (!std::isfinite(out) || out > 86400) return false;
    pos = i;
    return true;
}

bool parse_retry_sleep(const std::string& raw,
                       std::map<std::string, RetrySleepSpec>& into,
                       std::string& error) {
    // [TYPE[,TYPE...]:]EXPR; an unrecognised head is not a
    // type prefix at all upstream (the whole value is the
    // http EXPR, which then fails to parse).
    std::vector<std::string> keys = {"http"};
    std::string expr = raw;
    if (size_t colon = raw.find(':'); colon != std::string::npos) {
        std::string head = lower(raw.substr(0, colon));
        std::vector<std::string> cand;
        size_t p = 0;
        bool ok = !head.empty();
        while (ok && p <= head.size()) {
            size_t comma = head.find(',', p);
            std::string k = head.substr(p, comma - p);
            if (k != "http" && k != "fragment" &&
                k != "file_access" && k != "extractor")
                ok = false;
            else
                cand.push_back(k);
            if (comma == std::string::npos) break;
            p = comma + 1;
        }
        if (ok) {
            keys = cand;
            expr = raw.substr(colon + 1);
        }
    }
    if (expr.empty()) {  // upstream deletes the type
        for (const auto& k : keys) into.erase(k);
        return true;
    }
    RetrySleepSpec spec;
    spec.expr = expr;
    std::string e = trim(expr);
    size_t pos = 0;
    if (e.rfind("linear=", 0) == 0) {
        spec.op = "linear";
        pos = 7;
    } else if (e.rfind("exp=", 0) == 0) {
        spec.op = "exp";
        pos = 4;
    }
    auto fail = [&]() {
        error = "invalid " + keys.front() +
                " retry sleep expression '" + expr +
                "' (--retry-sleep; numbers are capped at 86400)";
        return false;
    };
    if (!retry_sleep_number(e, pos, spec.start)) return fail();
    if (pos < e.size() && e[pos] == ':') {
        ++pos;
        double limit = 0;
        if (retry_sleep_number(e, pos, limit)) spec.limit = limit;
        if (pos < e.size() && e[pos] == ':') {
            ++pos;
            double step = 0;
            if (!retry_sleep_number(e, pos, step)) return fail();
            spec.step = step;
        }
    }
    if (pos != e.size()) return fail();
    for (const auto& k : keys) into[k] = spec;
    return true;
}

// Upstream _dict_from_options_callback: "key[,key...]:value" with
// case-insensitive allowed keys, else the whole value under the
// default key.  Returns (lowercased keys, value).
std::pair<std::vector<std::string>, std::string> dict_option_split(
    const std::string& value,
    const std::function<bool(const std::string&)>& allowed_key) {
    size_t colon = value.find(':');
    if (colon != std::string::npos && colon > 0) {
        std::vector<std::string> keys;
        size_t pos = 0;
        bool ok = true;
        while (pos <= colon) {
            size_t comma = value.find(',', pos);
            if (comma == std::string::npos || comma > colon)
                comma = colon;
            std::string key = lower(value.substr(pos, comma - pos));
            if (!allowed_key(key)) { ok = false; break; }
            keys.push_back(key);
            if (comma == colon) break;
            pos = comma + 1;
        }
        if (ok && !keys.empty())
            return {keys, value.substr(colon + 1)};
    }
    return {{"default"}, value};
}

bool downloader_proto_key(const std::string& key) {
    return key == "http" || key == "ftp" || key == "m3u8" ||
           key == "dash" || key == "rtmp";
}

bool downloader_args_key(const std::string& key) {
    if (key == "aria2c" || key == "axel" || key == "curl" ||
        key == "ffmpeg" || key == "httpie" || key == "wget")
        return true;
    // ffmpeg_[io]\d* (input/output position prefixes)
    if (key.rfind("ffmpeg_", 0) != 0 || key.size() < 8) return false;
    if (key[7] != 'i' && key[7] != 'o') return false;
    for (size_t i = 8; i < key.size(); ++i)
        if (!std::isdigit(static_cast<unsigned char>(key[i])))
            return false;
    return true;
}

}  // namespace

// optparse type=int semantics (yt-dlp --min-views/--max-views/
// --age-limit/--max-downloads): the base is chosen from the raw
// prefix (0x/0b/0o, else a leading 0 means octal, else decimal)
// and the value is then parsed like Python int(value, base) --
// surrounding whitespace and a sign are allowed for decimal
// (so "-010" is -10 and " 5" is 5, but "-0x10"/" 0x10" are
// invalid), single underscores may separate digits (also right
// after a base prefix).  Values outside int64 are an explicit
// error instead of upstream's arbitrary precision.
std::optional<std::int64_t> parse_optparse_int_cli(const std::string& raw) {
    int base = 10;
    std::string prefix = lower(raw.substr(0, 2));
    if (prefix == "0x") base = 16;
    else if (prefix == "0b") base = 2;
    else if (prefix == "0o") base = 8;
    else if (!raw.empty() && raw[0] == '0') base = 8;
    std::string s = trim(raw);
    if (s.empty()) return std::nullopt;
    size_t i = 0;
    bool neg = false;
    if (s[i] == '+' || s[i] == '-') {
        neg = (s[i] == '-');
        ++i;
    }
    // A base prefix is only valid when it selected the base
    // (raw started with it, unsigned and unspaced).
    bool had_prefix = false;
    if ((prefix == "0x" || prefix == "0b" || prefix == "0o") &&
        i == 0 && s.size() >= 2 &&
        lower(s.substr(0, 2)) == prefix) {
        // optparse quirk kept from the options.cpp port: a bare
        // "0b" parses as 0.
        if (base == 2 && s.size() == 2) return 0;
        i = 2;
        had_prefix = true;
    }
    if (i >= s.size()) return std::nullopt;
    const unsigned long long limit =
        neg ? (1ULL << 63) : ((1ULL << 63) - 1ULL);
    unsigned long long value = 0;
    bool any_digit = false;
    bool prev_digit = had_prefix;  // "0x_10" is valid Python
    for (; i < s.size(); ++i) {
        char c = s[i];
        if (c == '_') {
            if (!prev_digit || i + 1 >= s.size()) return std::nullopt;
            prev_digit = false;
            continue;
        }
        int digit = -1;
        if (c >= '0' && c <= '9') digit = c - '0';
        else if (c >= 'a' && c <= 'f') digit = c - 'a' + 10;
        else if (c >= 'A' && c <= 'F') digit = c - 'A' + 10;
        if (digit < 0 || digit >= base) return std::nullopt;
        if (value > (limit - static_cast<unsigned long long>(digit)) /
                        static_cast<unsigned long long>(base))
            return std::nullopt;
        value = value * static_cast<unsigned long long>(base) +
                static_cast<unsigned long long>(digit);
        any_digit = true;
        prev_digit = true;
    }
    if (!any_digit || !prev_digit) return std::nullopt;
    if (!neg) return static_cast<std::int64_t>(value);
    if (value == (1ULL << 63))
        return static_cast<std::int64_t>(-9223372036854775807LL - 1LL);
    return -static_cast<std::int64_t>(value);
}


// Long options accepted by parse_cli_args below, with whether they take
// a value. Used for optparse-style unique-prefix abbreviation and for
// rejecting '--flag=value' on flags (upstream: "option --flag does not
// take a value"). Keep in sync with the dispatch chain in
// parse_cli_args; test_cli covers abbreviation/flag-value cases.
struct LongOptInfo { const char* name; bool takes_value; };
static const LongOptInfo kLongOpts[] = {
    {"--abort-on-error", false},
    {"--abort-on-unavailable-fragments", false},
    {"--add-chapters", false},
    {"--add-headers", true},
    {"--add-metadata", false},
    {"--age-limit", true},
    {"--alias", true},
    {"--all-formats", false},
    {"--allow-dynamic-mpd", false},
    {"--allow-unplayable-formats", false},
    {"--all-subs", false},
    {"--ap-list-mso", false},
    {"--ap-mso", true},
    {"--ap-password", true},
    {"--ap-username", true},
    {"--audio-format", true},
    {"--audio-multistreams", false},
    {"--audio-quality", true},
    {"--autonumber-size", true},
    {"--autonumber-start", true},
    {"--batch-file", true},
    {"--bidi-workaround", false},
    {"--break-match-filters", true},
    {"--break-on-existing", false},
    {"--break-on-reject", false},
    {"--break-per-input", false},
    {"--buffer-size", true},
    {"--cache-dir", true},
    {"--call-home", false},
    {"--check-all-formats", false},
    {"--check-formats", false},
    {"--clean-info-json", false},
    {"--clean-infojson", false},
    {"--client-certificate", true},
    {"--client-certificate-key", true},
    {"--client-certificate-password", true},
    {"--cn-verification-proxy", true},
    {"--color", true},
    {"--compat-options", true},
    {"--concat-playlist", true},
    {"--concurrent-fragments", true},
    {"--config-locations", true},
    {"--console-title", false},
    {"--continue", false},
    {"--convert-sub", true},
    {"--convert-subs", true},
    {"--convert-subtitles", true},
    {"--convert-thumbnails", true},
    {"--cookies", true},
    {"--cookies-from-browser", true},
    {"--date", true},
    {"--dateafter", true},
    {"--datebefore", true},
    {"--default-search", true},
    {"--download-archive", true},
    {"--download-sections", true},
    {"--downloader", true},
    {"--downloader-args", true},
    {"--dump-intermediate-pages", false},
    {"--dump-json", false},
    {"--dump-pages", false},
    {"--dump-single-json", false},
    {"--dump-user-agent", false},
    {"--embed-chapters", false},
    {"--embed-info-json", false},
    {"--embed-metadata", false},
    {"--embed-subs", false},
    {"--embed-thumbnail", false},
    {"--enable-file-urls", false},
    {"--encoding", true},
    {"--exec", true},
    {"--exec-before-download", true},
    {"--external-downloader", true},
    {"--external-downloader-args", true},
    {"--extract-audio", false},
    {"--extractor-args", true},
    {"--extractor-descriptions", false},
    {"--extractor-retries", true},
    {"--ffmpeg-location", true},
    {"--file-access-retries", true},
    {"--fixup", true},
    {"--flat-playlist", false},
    {"--force-download-archive", false},
    {"--force-generic-extractor", false},
    {"--force-ipv4", false},
    {"--force-ipv6", false},
    {"--force-keyframes-at-cuts", false},
    {"--force-overwrites", false},
    {"--force-write-archive", false},
    {"--force-write-download-archive", false},
    {"--format", true},
    {"--format-sort", true},
    {"--format-sort-force", false},
    {"--format-sort-reset", false},
    {"--fragment-retries", true},
    {"--geo-bypass", false},
    {"--geo-bypass-country", true},
    {"--geo-bypass-ip-block", true},
    {"--geo-verification-proxy", true},
    {"--get-comments", false},
    {"--get-description", false},
    {"--get-duration", false},
    {"--get-filename", false},
    {"--get-format", false},
    {"--get-id", false},
    {"--get-thumbnail", false},
    {"--get-title", false},
    {"--get-url", false},
    {"--help", false},
    {"--hls-prefer-ffmpeg", false},
    {"--hls-prefer-native", false},
    {"--hls-split-discontinuity", false},
    {"--hls-use-mpegts", false},
    {"--http-chunk-size", true},
    {"--id", false},
    {"--ies", true},
    {"--ignore-config", false},
    {"--ignore-dynamic-mpd", false},
    {"--ignore-errors", false},
    {"--ignore-no-formats-error", false},
    {"--impersonate", true},
    {"--include-ads", false},
    {"--js-runtimes", true},
    {"--keep-fragments", false},
    {"--keep-video", false},
    {"--lazy-playlist", false},
    {"--legacy-server-connect", false},
    {"--limit-rate", true},
    {"--list-extractors", false},
    {"--tui", false},
    {"--list-formats", false},
    {"--list-formats-as-table", false},
    {"--list-formats-old", false},
    {"--list-impersonate-targets", false},
    {"--list-subs", false},
    {"--list-thumbnails", false},
    {"--live-from-start", false},
    {"--load-info-json", true},
    {"--load-pages", false},
    {"--mark-watched", false},
    {"--match-filters", true},
    {"--match-title", true},
    {"--max-downloads", true},
    {"--max-filesize", true},
    {"--max-sleep-interval", true},
    {"--max-views", true},
    {"--merge-output-format", true},
    {"--metadata-from-title", true},
    {"--min-filesize", true},
    {"--min-sleep-interval", true},
    {"--min-views", true},
    {"--mtime", false},
    {"--netrc", false},
    {"--netrc-cmd", true},
    {"--netrc-location", true},
    {"--newline", false},
    {"--no-abort-on-error", false},
    {"--no-abort-on-unavailable-fragments", false},
    {"--no-add-chapters", false},
    {"--no-add-metadata", false},
    {"--no-audio-multistreams", false},
    {"--no-allow-dynamic-mpd", false},
    {"--no-allow-unplayable-formats", false},
    {"--no-batch-file", false},
    {"--no-break-match-filters", false},
    {"--no-break-on-existing", false},
    {"--no-break-on-reject", false},
    {"--no-break-per-input", false},
    {"--no-cache-dir", false},
    {"--no-call-home", false},
    {"--no-check-certificates", false},
    {"--no-check-formats", false},
    {"--no-clean-info-json", false},
    {"--no-clean-infojson", false},
    {"--no-colors", false},
    {"--no-colours", false},
    {"--no-config", false},
    {"--no-config-locations", false},
    {"--no-console-title", false},
    {"--no-continue", false},
    {"--no-cookies", false},
    {"--no-cookies-from-browser", false},
    {"--no-download", false},
    {"--no-download-archive", false},
    {"--no-embed-chapters", false},
    {"--no-embed-info-json", false},
    {"--no-embed-metadata", false},
    {"--no-embed-subs", false},
    {"--no-embed-thumbnail", false},
    {"--no-exec", false},
    {"--no-exec-before-download", false},
    {"--no-flat-playlist", false},
    {"--no-force-keyframes-at-cuts", false},
    {"--no-force-overwrites", false},
    {"--no-format-sort-force", false},
    {"--no-geo-bypass", false},
    {"--no-get-comments", false},
    {"--no-hls-split-discontinuity", false},
    {"--no-hls-use-mpegts", false},
    {"--no-ignore-dynamic-mpd", false},
    {"--no-ignore-errors", false},
    {"--no-ignore-no-formats-error", false},
    {"--no-include-ads", false},
    {"--no-js-runtimes", false},
    {"--no-keep-fragments", false},
    {"--no-keep-video", false},
    {"--no-lazy-playlist", false},
    {"--no-list-formats-as-table", false},
    {"--no-live-from-start", false},
    {"--no-mark-watched", false},
    {"--no-match-filters", false},
    {"--no-mtime", false},
    {"--no-overwrites", false},
    {"--no-part", false},
    {"--no-playlist", false},
    {"--no-playlist-random", false},
    {"--no-playlist-reverse", false},
    {"--no-plugin-dirs", false},
    {"--no-post-overwrites", false},
    {"--no-prefer-avconv", false},
    {"--no-prefer-ffmpeg", false},
    {"--no-prefer-free-formats", false},
    {"--no-progress", false},
    {"--no-quiet", false},
    {"--no-remote-components", false},
    {"--no-remove-chapters", false},
    {"--no-resize-buffer", false},
    {"--no-restrict-filenames", false},
    {"--no-simulate", false},
    {"--no-skip-unavailable-fragments", false},
    {"--no-split-chapters", false},
    {"--no-split-tracks", false},
    {"--no-sponskrub", false},
    {"--no-sponskrub-cut", false},
    {"--no-sponskrub-force", false},
    {"--no-sponsorblock", false},
    {"--no-update", false},
    {"--no-update-check", false},
    {"--no-video-multistreams", false},
    {"--no-wait-for-video", false},
    {"--no-warnings", false},
    {"--no-windows-filenames", false},
    {"--no-write-annotations", false},
    {"--no-write-auto-subs", false},
    {"--no-write-automatic-subs", false},
    {"--no-write-comments", false},
    {"--no-write-description", false},
    {"--no-write-info-json", false},
    {"--no-write-playlist-metafiles", false},
    {"--no-write-srt", false},
    {"--no-write-subs", false},
    {"--no-write-thumbnail", false},
    {"--no-youtube-include-dash-manifest", false},
    {"--no-youtube-include-hls-manifest", false},
    {"--no-youtube-skip-dash-manifest", false},
    {"--no-youtube-skip-hls-manifest", false},
    {"--output", true},
    {"--output-na-placeholder", true},
    {"--parse-metadata", true},
    {"--part", false},
    {"--password", true},
    {"--paths", true},
    {"--playlist-end", true},
    {"--playlist-items", true},
    {"--playlist-random", false},
    {"--playlist-reverse", false},
    {"--playlist-start", true},
    {"--plugin-dirs", true},
    {"--post-overwrites", false},
    {"--postprocessor-args", true},
    {"--ppa", true},
    {"--prefer-avconv", false},
    {"--prefer-ffmpeg", false},
    {"--prefer-free-formats", false},
    {"--prefer-insecure", false},
    {"--prefer-unsecure", false},
    {"--preset-alias", true},
    {"--print", true},
    {"--print-json", false},
    {"--print-to-file", true},
    {"--print-traffic", false},
    {"--progress", false},
    {"--progress-delta", true},
    {"--progress-template", true},
    {"--progress-with-newline", false},
    {"--proxy", true},
    {"--quiet", false},
    {"--rate-limit", true},
    {"--recode-video", true},
    {"--referer", true},
    {"--reject-title", true},
    {"--remote-components", true},
    {"--remove-chapters", true},
    {"--remux-video", true},
    {"--replace-in-metadata", true},
    {"--resize-buffer", false},
    {"--restrict-filenames", false},
    {"--retries", true},
    {"--retry-sleep", true},
    {"--rm-cache-dir", false},
    {"--S-force", false},
    {"--simulate", false},
    {"--skip-download", false},
    {"--skip-playlist-after-errors", true},
    {"--skip-unavailable-fragments", false},
    {"--sleep-interval", true},
    {"--sleep-requests", true},
    {"--sleep-subtitles", true},
    {"--socket-timeout", true},
    {"--source-address", true},
    {"--split-chapters", false},
    {"--split-tracks", false},
    {"--sponskrub", false},
    {"--sponskrub-args", false},
    {"--sponskrub-cut", false},
    {"--sponskrub-force", false},
    {"--sponskrub-location", false},
    {"--sponsorblock-api", true},
    {"--sponsorblock-chapter-title", true},
    {"--sponsorblock-mark", true},
    {"--sponsorblock-remove", true},
    {"--srt-langs", true},
    {"--sub-format", true},
    {"--sub-langs", true},
    {"--test", false},
    {"--throttled-rate", true},
    {"--trim-file-names", true},
    {"--trim-filenames", true},
    {"--twofactor", true},
    {"--update", false},
    {"--update-to", true},
    {"--use-extractors", true},
    {"--use-id", false},
    {"--use-postprocessor", true},
    {"--user-agent", true},
    {"--username", true},
    {"--verbose", false},
    {"--version", false},
    {"--video-multistreams", false},
    {"--video-password", true},
    {"--wait-for-video", true},
    {"--windows-filenames", false},
    {"--write-all-thumbnails", false},
    {"--write-annotations", false},
    {"--write-auto-subs", false},
    {"--write-automatic-subs", false},
    {"--write-comments", false},
    {"--write-description", false},
    {"--write-desktop-link", false},
    {"--write-info-json", false},
    {"--write-link", false},
    {"--write-pages", false},
    {"--write-playlist-metafiles", false},
    {"--write-srt", false},
    {"--write-subs", false},
    {"--write-thumbnail", false},
    {"--write-url-link", false},
    {"--write-webloc-link", false},
    {"--xattr", false},
    {"--xattr-set-filesize", false},
    {"--xattrs", false},
    {"--xff", true},
    {"--yes-overwrites", false},
    {"--yes-playlist", false},
    {"--youtube-include-dash-manifest", false},
    {"--youtube-include-hls-manifest", false},
    {"--youtube-print-sig-code", false},
    {"--youtube-skip-dash-manifest", false},
    {"--youtube-skip-hls-manifest", false},
};


// Split an optional "WHEN:" prefix (yt-dlp --print/--print-to-file).
// Returns false on an unknown WHEN. A template containing ':' is
// only treated as prefixed when the head is a known WHEN.
bool split_print_when(const std::string& v, std::string& when,
                      std::string& tmpl) {
    static const char* const kWhen[] = {
        "pre_process", "after_filter", "video", "before_dl",
        "post_process", "after_move", "after_video", "playlist"};
    size_t colon = v.find(':');
    if (colon != std::string::npos) {
        std::string head = lower(v.substr(0, colon));
        for (const char* w : kWhen) {
            if (head == w) {
                when = head;
                tmpl = v.substr(colon + 1);
                return true;
            }
        }
        // "word:rest" with a word-like head is a mistyped WHEN in
        // yt-dlp (argparse choices); a template like "%(title)s: x"
        // has a non-word head and passes through.
        bool word_like = !head.empty() &&
            head.find_first_not_of("abcdefghijklmnopqrstuvwxyz_") ==
                std::string::npos;
        if (word_like) return false;
    }
    when = "video";
    tmpl = v;
    return true;
}

namespace {

// FormatSorter.regex (utils/_utils.py):
// ' *((\+)?([a-zA-Z0-9_]+)([~:].*?)?)? *$' -- the item here is
// already stripped and non-empty (the upstream callback strips
// and drops empties before validate_options runs), so this is
// an optional '+', a field name, and an optional [~:]limit tail
// (the limit may contain spaces and further ':'/'~').
bool valid_format_sort_item(const std::string& item) {
    size_t i = 0;
    if (i < item.size() && item[i] == '+') ++i;
    size_t field_begin = i;
    while (i < item.size() &&
           ((item[i] >= 'a' && item[i] <= 'z') ||
            (item[i] >= 'A' && item[i] <= 'Z') ||
            (item[i] >= '0' && item[i] <= '9') || item[i] == '_'))
        ++i;
    if (i == field_begin) return false;
    return i == item.size() || item[i] == '~' || item[i] == ':';
}

}  // namespace

bool apply_format_sort_value(CliOptions& opts, const std::string& value,
                             std::string* error) {
    // Caps are a fail-closed budget, far above any real sort
    // order (the default order has 20 fields): exceeding them
    // is an explicit error, never a silently truncated order.
    constexpr size_t kMaxItems = 1024;
    constexpr size_t kMaxItemLen = 1024;
    std::vector<std::string> items;
    size_t pos = 0;
    while (pos <= value.size()) {
        size_t comma = value.find(',', pos);
        std::string item =
            trim(value.substr(pos, comma == std::string::npos
                                       ? std::string::npos
                                       : comma - pos));
        if (!item.empty()) items.push_back(item);
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    for (const std::string& item : items) {
        if (item.size() > kMaxItemLen) {
            if (error)
                *error = "invalid format sorting \"" + item.substr(0, 64) +
                         "...\" given (item too long)";
            return false;
        }
        if (!valid_format_sort_item(item)) {
            if (error)
                *error = "invalid format sorting \"" + item + "\" given";
            return false;
        }
    }
    if (opts.format_sort.size() + items.size() > kMaxItems) {
        if (error)
            *error = "too many --format-sort fields (max " +
                     std::to_string(kMaxItems) + ")";
        return false;
    }
    // append=-1: the new value prepends, so a later -S has
    // precedence over earlier ones (upstream options.py).
    items.insert(items.end(), opts.format_sort.begin(),
                 opts.format_sort.end());
    opts.format_sort = std::move(items);
    return true;
}

bool valid_merge_output_format(const std::string& value) {
    // FFmpegMergerPP.SUPPORTED_EXTS == MEDIA_EXTENSIONS.common_video.
    // Upstream validate_regex uses re.match (prefix), so this is
    // exactly "starts with a supported container"; the consumer
    // (cli_merge_output_ext) drops non-supported preference
    // entries instead of letting junk become an extension.
    static const char* const kExts[] = {"avi", "flv", "mkv",
                                        "mov", "mp4", "webm"};
    for (const char* ext : kExts)
        if (value.rfind(ext, 0) == 0) return true;
    return false;
}

CliParseResult parse_cli_args(const std::vector<std::string>& args) {
    CliOptions o;
    if (args.size() > 16) o.urls.reserve(args.size());
    bool no_more_opts = false;
    // -P/--paths value: [TYPES:]PATH, TYPES comma-separated,
    // default home (upstream _dict_from_options_callback). A
    // prefix that is not a known type list is part of the path
    // itself (e.g. "C:\\dl", "/tmp/a:b"). Only home/temp are
    // consumed by this CLI; other upstream types are an
    // explicit error instead of being silently ignored.
    auto add_paths = [&o](const std::string& v)
        -> std::optional<std::string> {
        static const char* kTypes[] = {
            "home", "temp", "chapter", "subtitle", "thumbnail",
            "description", "annotation", "infojson", "link",
            "pl_video", "pl_thumbnail", "pl_description",
            "pl_infojson"};
        std::vector<std::string> types = {"home"};
        std::string val = v;
        size_t colon = v.find(':');
        if (colon != std::string::npos && colon > 0) {
            std::string cand = lower(v.substr(0, colon));
            std::vector<std::string> split;
            size_t pos = 0;
            bool known = true;
            while (pos <= cand.size()) {
                size_t comma = cand.find(',', pos);
                std::string t = cand.substr(pos, comma - pos);
                bool hit = false;
                for (const char* k : kTypes) hit = hit || t == k;
                if (!hit) { known = false; break; }
                split.push_back(t);
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
            if (known && !split.empty()) {
                types = split;
                val = v.substr(colon + 1);
            }
        }
        for (const std::string& t : types) {
            if (t != "home" && t != "temp")
                return "--paths type '" + t +
                       "' is not supported yet (only home/temp)";
            o.paths[t] = val;
            o.files.paths[t] = val;  // wire mirror (cli_wire_files)
        }
        return std::nullopt;
    };
    for (size_t i = 0; i < args.size(); ++i) {
        const std::string& a = args[i];
        if (no_more_opts || a.empty() || a[0] != '-' || a == "-") {
            o.urls.push_back(a);
            continue;
        }
        if (a == "--") { no_more_opts = true; continue; }
        bool has_inline = false;
        // "--opt=" is an explicitly empty value upstream
        // (optparse), not a missing one: do not consume the next
        // argument for it.  inline_present is per-call (a second
        // value, e.g. --print-to-file's FILE, comes from the next
        // argument even when the first was inline).
        auto take_value = [&](std::string_view inline_val,
                              bool inline_present = false)
            -> std::optional<std::string_view> {
            if (inline_present || !inline_val.empty())
                return inline_val;
            if (i + 1 < args.size()) return std::string_view(args[++i]);
            return std::nullopt;
        };
        auto sync_files = [&]() {
            auto it = o.files.outtmpl.find("default");
            if (it != o.files.outtmpl.end())
                o.output_template = it->second;
            o.force_overwrites =
                o.files.overwrites == CliOverwrites::Force;
            // cli-wire/05+06 duplicate overwrites family: files
            // tri-state is authoritative, mirror into download_wire
            // (params overwrites/yes_overwrites).
            if (o.files.overwrites == CliOverwrites::Force) {
                o.download_wire.overwrites = true;
                o.download_wire.yes_overwrites = true;
            } else if (o.files.overwrites == CliOverwrites::No) {
                o.download_wire.overwrites = false;
                o.download_wire.yes_overwrites = false;
            } else if (o.files.overwrites == CliOverwrites::NoForce) {
                o.download_wire.overwrites = std::nullopt;
                o.download_wire.yes_overwrites = false;
            }
            if (o.files.useid) o.useid = true;
            o.no_overwrites =
                o.files.overwrites == CliOverwrites::No;
            if (o.files.nopart)
                o.download_wire.nopart = o.files.nopart;
        };
        // Mirror explicit retry/rate/concurrent values into
        // download_wire (its wrap/params consumers).  Only
        // explicit values: mirroring the upstream defaults
        // would wrap every run in retry/pacing behaviour the
        // CLI paths do not otherwise have.  Infinite/huge
        // retry counts are clamped to the wire budget caps
        // (20, file-access 100; see cli_wire_download.cpp) so
        // the CLI direct/external paths still honour them
        // instead of silently dropping the wrap, while
        // retry_rate_params keeps the full count for the
        // library params.  The wrap never retries unboundedly.
        auto mirror_download_wire = [&](std::string_view which) {
            auto finite_ll = [](double v, double hi = 1000000)
                -> std::optional<long long> {
                if (!std::isfinite(v) || v < 0 || v > hi)
                    return std::nullopt;
                return static_cast<long long>(v);
            };
            auto capped_ll = [](double v, long long cap) {
                if (!(v >= 0)) return 0LL;
                if (!std::isfinite(v) ||
                    v > static_cast<double>(cap))
                    return cap;
                return static_cast<long long>(v);
            };
            if (which == "--retries")
                o.download_wire.retries = capped_ll(o.retries, 20);
            if (which == "--fragment-retries")
                o.download_wire.fragment_retries =
                    capped_ll(o.fragment_retries, 20);
            if (which == "--file-access-retries")
                o.download_wire.file_access_retries =
                    capped_ll(o.file_access_retries, 100);
            if (which == "--extractor-retries")
                o.download_wire.extractor_retries =
                    capped_ll(o.extractor_retries, 20);
            if ((which == "--limit-rate" ||
                 which == "--rate-limit") &&
                o.ratelimit)
                o.download_wire.ratelimit =
                    finite_ll(*o.ratelimit, 4.0e18);
            if (which == "--throttled-rate" &&
                o.throttledratelimit)
                o.download_wire.throttled_ratelimit =
                    finite_ll(*o.throttledratelimit, 4.0e18);
            if (which == "--concurrent-fragments")
                o.download_wire.concurrent_fragments =
                    o.concurrent_fragment_downloads;
            if (which != "--retry-sleep") return;
            o.download_wire.retry_sleep.clear();
            for (const auto& [type, spec] : o.retry_sleep) {
                DownloadRetrySleepSpec w;
                w.kind = spec.op == "linear"
                             ? DownloadRetrySleepSpec::Kind::kLinear
                         : spec.op == "exp"
                             ? DownloadRetrySleepSpec::Kind::kExp
                             : DownloadRetrySleepSpec::Kind::kFixed;
                w.start = spec.start;
                w.end = spec.limit.value_or(0);
                w.step = spec.step.value_or(
                    spec.op == "exp" ? 2
                    : spec.op == "linear" ? spec.start
                                          : 1);
                o.download_wire.retry_sleep[type] = w;
            }
        };
        if (starts_with(a, "--")) {
            // Views into args[i]: no per-option string copies, and
            // the "...."sv comparisons below carry compile-time
            // lengths (std::string == const char* would strlen
            // every literal in this ~97-branch chain).
            std::string_view name = a, inline_val;
            size_t eq = a.find('=');
            if (eq != std::string::npos) {
                name = std::string_view(a).substr(0, eq);
                inline_val = std::string_view(a).substr(eq + 1);
                has_inline = true;
            }
            {
                // optparse long-option abbreviation: a unique prefix
                // resolves, an ambiguous one errors listing matches.
                const LongOptInfo* exact = nullptr;
                std::vector<const LongOptInfo*> prefix;
                for (const auto& info : kLongOpts) {
                    if (name == info.name) exact = &info;
                    else if (std::string_view(info.name)
                             .compare(0, name.size(),
                                      name) == 0)
                        prefix.push_back(&info);
                }
                const LongOptInfo* resolved = exact;
                if (!resolved && prefix.size() == 1) {
                    resolved = prefix[0];
                    name = resolved->name;
                } else if (!resolved && prefix.size() > 1) {
                    std::string msg = "ambiguous option: " + std::string(name) + " (";
                    for (size_t k = 0; k < prefix.size(); ++k) {
                        if (k) msg += ", ";
                        msg += prefix[k]->name;
                    }
                    return {std::nullopt, msg + "?)"};
                }
                if (resolved && has_inline && !resolved->takes_value)
                    return {std::nullopt,
                            "option " + std::string(name) + " does not take a value"};
            }
            if (name == "--cn-verification-proxy"sv ||
                name == "--prefer-insecure"sv ||
                name == "--prefer-unsecure"sv) {
                std::optional<std::string> v;
                if (eq != std::string::npos)
                    v = std::string(inline_val);
                else if (network_long_option_takes_value(
                         std::string(name))) {
                    if (i + 1 >= args.size())
                        return {std::nullopt,
                                "option " + std::string(name) + " requires a value"};
                    v = args[++i];
                }
                std::string err =
                    apply_network_long_option(o.network,
                                          std::string(name), v);
                if (!err.empty()) return {std::nullopt, err};
                continue;
            }
            if (name == "--video-password"sv || name == "--ap-mso"sv ||
                name == "--ap-username"sv || name == "--ap-password"sv ||
                name == "--client-certificate"sv ||
                name == "--client-certificate-key"sv ||
                name == "--client-certificate-password"sv) {
                std::optional<std::string> inline_opt;
                if (eq != std::string::npos)
                    inline_opt = std::string(inline_val);
                auto auth = cli_wire_auth_long(
                    o, std::string(name), inline_opt,
                    [&]() -> std::optional<std::string> {
                        if (i + 1 < args.size()) return args[++i];
                        return std::nullopt;
                    });
                if (auth.handled) {
                    if (!auth.error.empty())
                        return {std::nullopt, auth.error};
                    continue;
                }
            }
            if (name == "--help"sv) o.help = true;
            else if (name == "--version"sv) o.version = true;
            else if (name == "--no-update-check"sv) o.no_update_check = true;
            else if (name == "--tui"sv) o.tui = true;
            else if (name == "--list-formats"sv) o.list_formats = true;
            else if (name == "--format-sort-reset"sv)
                o.format_sort.clear();
            else if (name == "--format-sort-force"sv ||
                     name == "--S-force"sv)
                o.format_sort_force = true;
            else if (name == "--no-format-sort-force"sv)
                o.format_sort_force = false;
            else if (name == "--video-multistreams"sv)
                o.allow_multiple_video_streams = true;
            else if (name == "--no-video-multistreams"sv)
                o.allow_multiple_video_streams = false;
            else if (name == "--audio-multistreams"sv)
                o.allow_multiple_audio_streams = true;
            else if (name == "--no-audio-multistreams"sv)
                o.allow_multiple_audio_streams = false;
            else if (name == "--all-formats"sv)
                // store_const dest=format: order vs -f matters,
                // last one wins (upstream optparse).
                o.format_spec = "all";
            else if (name == "--prefer-free-formats"sv)
                o.prefer_free_formats = true;
            else if (name == "--no-prefer-free-formats"sv)
                o.prefer_free_formats = false;
            else if (name == "--check-formats"sv)
                o.check_formats = CheckFormatsMode::Selected;
            else if (name == "--check-all-formats"sv)
                o.check_formats = CheckFormatsMode::All;
            else if (name == "--no-check-formats"sv)
                o.check_formats = CheckFormatsMode::None;
            else if (name == "--list-formats-as-table"sv)
                o.listformats_table = true;
            else if (name == "--list-formats-old"sv ||
                     name == "--no-list-formats-as-table"sv)
                o.listformats_table = false;
            else if (name == "--dump-json"sv) o.dump_json = true;
            else if (name == "--simulate"sv) {
                o.simulate = true;
                o.no_simulate = false;
            } else if (name == "--no-simulate"sv) {
                o.simulate = false;
                o.no_simulate = true;
            }
            else if (name == "--get-url"sv) o.get_url = true;
            else if (name == "--get-title"sv) o.get_title = true;
            else if (name == "--get-id"sv) o.get_id = true;
            else if (name == "--get-thumbnail"sv) o.get_thumbnail = true;
            else if (name == "--get-description"sv)
                o.get_description = true;
            else if (name == "--get-duration"sv) o.get_duration = true;
            else if (name == "--get-filename"sv) o.get_filename = true;
            else if (name == "--get-format"sv) o.get_format = true;
            else if (name == "--playlist-reverse"sv)
                o.playlist_reverse = true;
            else if (name == "--no-playlist-reverse"sv)
                o.playlist_reverse = false;
            else if (name == "--playlist-random"sv)
                o.playlist_random = true;
            else if (name == "--no-playlist-random"sv)
                o.playlist_random = false;
            else if (name == "--no-playlist"sv || name == "--yes-playlist"sv ||
                     name == "--force-generic-extractor"sv) {
                // store_true/store_false upstream: "=value" is an
                // optparse error, not silently ignored.
                if (eq != std::string::npos)
                    return {std::nullopt,
                            "option " + std::string(name) + " does not take a value"};
                if (name == "--no-playlist"sv) {
                    o.noplaylist = true;
                    o.selection.noplaylist = true;
                } else if (name == "--yes-playlist"sv) {
                    o.noplaylist = false;
                    o.selection.noplaylist = false;
                } else o.force_generic_extractor = true;
            }
            else if (name == "--no-batch-file"sv)
                o.batch_file.clear();
            else if (name == "--list-extractors"sv)
                o.list_extractors = true;
            else if (name == "--print-json"sv) o.print_json = true;
            else if (name == "--dump-single-json"sv)
                o.dump_single_json = true;
            else if (name == "--force-overwrites"sv ||
                     name == "--yes-overwrites"sv) {
                o.force_overwrites = true;
                o.no_overwrites = false;
                o.files.overwrites = CliOverwrites::Force;
                sync_files();
            } else if (name == "--no-overwrites"sv) {
                o.no_overwrites = true;
                o.force_overwrites = false;
                o.files.overwrites = CliOverwrites::No;
                sync_files();
            } else if (name == "--no-force-overwrites"sv) {
                o.no_overwrites = false;
                o.force_overwrites = false;
                o.files.overwrites = CliOverwrites::NoForce;
                sync_files();
            } else if (name == "--restrict-filenames"sv) {
                o.restrict_filenames = true;
                o.files.restrict_filenames = true;
            }
            else if (name == "--no-restrict-filenames"sv) {
                o.restrict_filenames = false;
                o.files.restrict_filenames = false;
            }
            else if (name == "--windows-filenames"sv) {
                o.windows_filenames = true;
                o.files.windows_filenames = true;
            }
            else if (name == "--no-windows-filenames"sv) {
                o.windows_filenames = false;
                o.files.windows_filenames = false;
            }
            else if (name == "--console-title"sv) o.consoletitle = true;
            else if (name == "--no-console-title"sv) o.consoletitle = false;
            else if (name == "--progress-with-newline"sv ||
                     name == "--newline"sv)
                o.progress_with_newline = true;
            else if (name == "--continue"sv) o.continue_dl = true;
            else if (name == "--no-continue"sv) o.continue_dl = false;
            else if (name == "--add-metadata"sv ||
                     name == "--embed-metadata"sv)
                o.add_metadata = true;
            else if (name == "--no-add-metadata"sv ||
                     name == "--no-embed-metadata"sv)
                o.add_metadata = false;
            else if (name == "--add-chapters"sv ||
                     name == "--embed-chapters"sv)
                o.add_chapters = true;
            else if (name == "--no-add-chapters"sv ||
                     name == "--no-embed-chapters"sv)
                o.add_chapters = false;
            else if (name == "--embed-info-json"sv)
                o.embed_info_json = true;
            else if (name == "--no-embed-info-json"sv)
                o.embed_info_json = false;
            else if (name == "--split-chapters"sv)
                o.split_chapters = true;
            else if (name == "--no-split-chapters"sv)
                o.split_chapters = false;
            else if (name == "--no-js-runtimes"sv)
                o.js_runtimes.clear();
            else if (name == "--no-sponsorblock"sv)
                o.no_sponsorblock = true;
            else if (name == "--quiet"sv) o.quiet = true;
            else if (name == "--no-quiet"sv) o.quiet = false;
            else if (name == "--no-warnings"sv) o.no_warnings = true;
            else if (name == "--no-progress"sv) o.noprogress = true;
            else if (name == "--progress"sv) o.noprogress = false;
            else if (name == "--verbose"sv) o.verbose = true;
            else if (name == "--no-colors"sv || name == "--no-colours"sv)
                o.color = {{"stdout", "no_color"},
                           {"stderr", "no_color"}};
            else if (name == "--no-exec"sv) o.exec_cmd.clear();
            else if (name == "--no-exec-before-download"sv)
                o.exec_before_dl_cmd.clear();
            else if (name == "--no-match-filters"sv)
                o.match_filters.clear();
            else if (name == "--no-break-match-filters"sv)
                o.break_match_filters.clear();
            else if (name == "--no-download-archive"sv) {
                o.download_archive.clear();
                o.files.download_archive = std::string();
            }
            else if (name == "--break-on-existing"sv) {
                o.break_on_existing = true;
                o.files.break_on_existing = true;
            }
            else if (name == "--no-break-on-existing"sv) {
                o.break_on_existing = false;
                o.files.break_on_existing = false;
            }
            else if (name == "--break-on-reject"sv)
                o.break_on_reject = true;
            else if (name == "--no-break-on-reject"sv)
                o.break_on_reject = false;
            else if (name == "--force-write-archive"sv ||
                     name == "--force-write-download-archive"sv ||
                     name == "--force-download-archive"sv) {
                o.force_write_download_archive = true;
                o.files.force_write_download_archive = true;
            }
            else if (name == "--break-per-input"sv)
                o.break_per_url = o.break_per_input = true;
            else if (name == "--no-break-per-input"sv)
                o.break_per_url = o.break_per_input = false;
            else if (name == "--print-traffic"sv)
                o.debug_printtraffic = true;
            else if (name == "--legacy-server-connect"sv) {
                o.legacy_server_connect = true;
                o.network.legacy_server_connect = true;
            }
            else if (name == "--ap-list-mso"sv) o.ap_list_mso = true;
            else if (name == "--dump-pages"sv ||
                     name == "--dump-intermediate-pages"sv)
                o.dump_intermediate_pages = true;
            else if (name == "--write-pages"sv) o.write_pages = true;
            else if (name == "--load-pages"sv) o.load_pages = true;
            else if (name == "--cache-dir"sv) {
                // --cache-dir= (empty) must not swallow the next
                // argument as its value (take_value treats an
                // empty inline value as missing); upstream
                // accepts "" and then fails in Cache.remove(),
                // here it is an explicit parse error instead of
                // a cache root that resolves to the cwd.
                std::optional<std::string> v;
                if (eq != std::string::npos)
                    v = std::string(inline_val);
                else if (i + 1 < args.size()) v = args[++i];
                if (!v)
                    return {std::nullopt,
                            "option --cache-dir requires a value"};
                if (v->empty())
                    return {std::nullopt,
                            "option --cache-dir requires a non-empty "
                            "value"};
                o.cache_dir = *v;
                o.no_cache_dir = false;  // last one wins (one dest)
            } else if (name == "--no-cache-dir"sv ||
                       name == "--rm-cache-dir"sv) {
                if (eq != std::string::npos)
                    return {std::nullopt,
                            "option " + std::string(name) + " does not take a value"};
                if (name == "--no-cache-dir"sv) {
                    o.no_cache_dir = true;
                    o.cache_dir.clear();  // last one wins (one dest)
                } else {
                    o.rm_cachedir = true;
                }
            }
            else if (name == "--list-impersonate-targets"sv) {
                o.list_impersonate_targets = true;
                o.network.list_impersonate_targets = true;
            }
            else if (name == "--impersonate"sv)
                // No TLS-fingerprint transport is linked, so this
                // can never take effect. Reject it explicitly
                // (including --impersonate= for "any client")
                // instead of reporting an unknown option or,
                // worse, continuing with the real fingerprint.
                return {std::nullopt,
                        "--impersonate is not supported in this build: "
                        "TLS fingerprint impersonation "
                        "(curl_cffi/curl-impersonate) is not linked, so "
                        "no impersonate targets are available; refusing "
                        "to continue without the requested impersonation "
                        "(see --list-impersonate-targets)"};
            else if (name == "--force-ipv4"sv) {
                o.source_address = "0.0.0.0";
                apply_network_long_option(o.network, "--force-ipv4",
                                          std::nullopt);
            } else if (name == "--force-ipv6"sv) {
                o.source_address = "::";
                apply_network_long_option(o.network, "--force-ipv6",
                                          std::nullopt);
            }
            else if (name == "--enable-file-urls"sv) {
                o.enable_file_urls = true;
                o.network.enable_file_urls = true;
            }
            else if (name == "--geo-bypass"sv) {
                o.geo_bypass = "default";
                o.network.geo_bypass = "default";
            } else if (name == "--no-geo-bypass"sv) {
                o.geo_bypass = "never";
                o.network.geo_bypass = "never";
            }
            else if (name == "--extractor-descriptions"sv)
                o.list_extractor_descriptions = true;
            else if (name == "--update"sv) o.update_self = true;
            else if (name == "--no-update"sv) o.update_self = false;
            else if (name == "--no-check-certificates"sv) {
                o.no_check_certificate = true;
                o.network.no_check_certificate = true;
            }
            else if (name == "--use-id"sv) { o.useid = true; o.files.useid = true; }
            else if (name == "--extract-audio"sv) o.extract_audio = true;
            else if (name == "--allow-unplayable-formats"sv)
                o.allow_unplayable_formats = true;
            else if (name == "--no-allow-unplayable-formats"sv)
                o.allow_unplayable_formats = false;
            else if (name == "--allow-dynamic-mpd"sv ||
                     name == "--no-ignore-dynamic-mpd"sv)
                o.dynamic_mpd = true;
            else if (name == "--ignore-dynamic-mpd"sv ||
                     name == "--no-allow-dynamic-mpd"sv)
                o.dynamic_mpd = false;
            else if (name == "--write-subs"sv || name == "--write-srt"sv)
                o.write_subs = true;
            else if (name == "--no-write-subs"sv || name == "--no-write-srt"sv)
                o.write_subs = false;
            else if (name == "--write-auto-subs"sv ||
                     name == "--write-automatic-subs"sv)
                o.write_auto_subs = true;
            else if (name == "--no-write-auto-subs"sv ||
                     name == "--no-write-automatic-subs"sv)
                o.write_auto_subs = false;
            else if (name == "--all-subs"sv) o.all_subs = true;
            else if (name == "--list-subs"sv) o.list_subs = true;
            else if (name == "--embed-subs"sv) o.embed_subs = true;
            else if (name == "--no-embed-subs"sv) o.embed_subs = false;
            else if (name == "--write-thumbnail"sv) o.write_thumbnail = true;
            else if (name == "--no-write-thumbnail"sv) {
                o.write_thumbnail = false;
                o.write_all_thumbnails = false;
            } else if (name == "--write-all-thumbnails"sv)
                o.write_all_thumbnails = true;
            else if (name == "--list-thumbnails"sv) o.list_thumbnails = true;
            else if (name == "--embed-thumbnail"sv) o.embed_thumbnail = true;
            else if (name == "--no-embed-thumbnail"sv)
                o.embed_thumbnail = false;
            else if (name == "--hls-prefer-native"sv) {
                o.hls_prefer_native = true;
                o.download_wire.hls_prefer_native = true;
            } else if (name == "--hls-prefer-ffmpeg"sv) {
                o.hls_prefer_native = false;
                o.download_wire.hls_prefer_native = false;
            }
            else if (name == "--skip-download"sv ||
                     name == "--no-download"sv)
                o.skip_download = true;
            else if (name == "--test"sv)
                o.test = true;
            else if (name == "--bidi-workaround"sv)
                o.bidi_workaround = true;
            else if (name == "--encoding"sv) {
                // "--encoding=" is an empty value upstream
                // (falsy -> preferred encoding), not the next
                // arg; a missing value is an optparse error.
                std::optional<std::string> v;
                if (eq != std::string::npos)
                    v = std::string(inline_val);
                else if (i + 1 < args.size()) v = args[++i];
                if (!v)
                    return {std::nullopt,
                            "option --encoding requires a value"};
                o.encoding = *v;  // last one wins, like optparse
            }
            else if (name == "--write-description"sv ||
                     name == "--no-write-description"sv ||
                     name == "--write-info-json"sv ||
                     name == "--no-write-info-json"sv ||
                     name == "--write-playlist-metafiles"sv ||
                     name == "--no-write-playlist-metafiles"sv ||
                     name == "--clean-info-json"sv ||
                     name == "--clean-infojson"sv ||
                     name == "--no-clean-info-json"sv ||
                     name == "--no-clean-infojson"sv ||
                     name == "--write-comments"sv ||
                     name == "--get-comments"sv ||
                     name == "--no-write-comments"sv ||
                     name == "--no-get-comments"sv ||
                     name == "--write-link"sv ||
                     name == "--write-url-link"sv ||
                     name == "--write-webloc-link"sv ||
                     name == "--write-desktop-link"sv ||
                     name == "--write-annotations"sv ||
                     name == "--no-write-annotations"sv) {
                // Ours fields and the cli_wire_write struct are
                // two views of one dest set: update both, so the
                // params/writer consumers (write.*) and the CLI
                // consumers (flat fields) never disagree.
                if (eq != std::string::npos)
                    return {std::nullopt,
                            "option " + std::string(name) +
                                " does not take a value"};
                std::string werr;
                apply_write_flag(std::string(name), "", o.write,
                                 &werr);
                o.write_description = o.write.write_description;
                o.write_info_json = o.write.write_info_json;
                if (name == "--write-playlist-metafiles"sv ||
                    name == "--no-write-playlist-metafiles"sv) {
                    o.allow_playlist_files =
                        o.write.allow_playlist_files;
                    o.selection.write_playlist_metafiles =
                        o.write.allow_playlist_files;
                }
                if (name.find("clean-info") !=
                    std::string_view::npos)
                    o.clean_infojson = o.write.clean_infojson;
                o.write_comments = o.write.get_comments;
                o.write_link = o.write.write_link;
                o.write_url_link = o.write.write_url_link;
                o.write_webloc_link = o.write.write_webloc_link;
                o.write_desktop_link = o.write.write_desktop_link;
                if (name == "--write-annotations"sv ||
                    name == "--no-write-annotations"sv)
                    o.write_annotations = true;
            }
            else if (name == "--break-per-input"sv)
                o.break_per_input = true;
            else if (name == "--no-break-per-input"sv)
                o.break_per_input = false;
            else if (name == "--no-cookies"sv) o.cookies_file.clear();
            else if (name == "--no-cookies-from-browser"sv)
                o.cookies_from_browser.clear();
            else if (name == "--username"sv || name == "--password"sv ||
                     name == "--twofactor"sv ||
                     name == "--video-password"sv || name == "--netrc"sv ||
                     name == "--netrc-location"sv || name == "--netrc-cmd"sv ||
                     name == "--ap-mso"sv ||
                     name == "--ap-username"sv || name == "--ap-password"sv)
                return {std::nullopt,
                        "username/password, netrc and OAuth login are not "
                        "supported; log in in your browser and pass its "
                        "cookies with --cookies-from-browser BROWSER or "
                        "--cookies FILE"};
            else if (name == "--retries"sv ||
                     name == "--fragment-retries"sv ||
                     name == "--file-access-retries"sv ||
                     name == "--extractor-retries"sv ||
                     name == "--limit-rate"sv || name == "--rate-limit"sv ||
                     name == "--throttled-rate"sv ||
                     name == "--concurrent-fragments"sv ||
                     name == "--retry-sleep"sv) {
                // Own value handling: "--retries=" is an empty
                // value upstream (an error), not the next arg.
                std::optional<std::string> v;
                if (eq != std::string::npos)
                    v = std::string(inline_val);
                else if (i + 1 < args.size()) v = args[++i];
                if (!v)
                    return {std::nullopt,
                            "option " + std::string(name) + " requires a value"};
                std::string error;
                bool ok = true;
                if (name == "--retries"sv)
                    ok = parse_retry_count(*v, "--retries", "download",
                                           o.retries, error);
                else if (name == "--fragment-retries"sv)
                    ok = parse_retry_count(*v, "--fragment-retries",
                                           "fragment",
                                           o.fragment_retries, error);
                else if (name == "--file-access-retries"sv)
                    ok = parse_retry_count(*v, "--file-access-retries",
                                           "file access",
                                           o.file_access_retries, error);
                else if (name == "--extractor-retries"sv)
                    ok = parse_retry_count(*v, "--extractor-retries",
                                           "extractor",
                                           o.extractor_retries, error);
                else if (name == "--limit-rate"sv ||
                         name == "--rate-limit"sv) {
                    double rate = 0;
                    ok = parse_rate_bytes(*v, "--limit-rate", true,
                                          rate, error);
                    if (ok) o.ratelimit = rate;
                } else if (name == "--throttled-rate"sv) {
                    double rate = 0;
                    ok = parse_rate_bytes(*v, "--throttled-rate", false,
                                          rate, error);
                    if (ok) o.throttledratelimit = rate;
                } else if (name == "--concurrent-fragments"sv)
                    ok = parse_concurrent(
                        *v, o.concurrent_fragment_downloads, error);
                else
                    ok = parse_retry_sleep(*v, o.retry_sleep, error);
                if (!ok) return {std::nullopt, error};
                mirror_download_wire(name);
            }
            else if (std::string werr; apply_write_flag(std::string(name),
                                 std::string(inline_val),
                                 o.write, &werr)) {
                if (!werr.empty()) return {std::nullopt, werr};
                // cli-wire/04+07 duplicate: 07 wiring wins over
                // 04's explicit error; mirror for selection params.
                o.selection.write_playlist_metafiles =
                    o.write.allow_playlist_files;
            }
            else if ((name == "--playlist-items"sv ||
                      name == "--playlist-start"sv ||
                      name == "--playlist-end"sv ||
                      name == "--skip-playlist-after-errors"sv ||
                      name == "--flat-playlist"sv ||
                      name == "--no-flat-playlist"sv ||
                      name == "--lazy-playlist"sv ||
                      name == "--no-lazy-playlist"sv) &&
                     (selection_option_needs_value(std::string(name)) ||
                      apply_selection_flag(o.selection,
                                       std::string(name)))) {
                // Playlist/selection options (cli_wire_selection).
                // Flags reject "=value" like upstream optparse;
                // value options honour an empty inline value
                // ("--playlist-items=" clears, next arg is a URL).
                if (!selection_option_needs_value(std::string(name))) {
                    if (eq != std::string::npos)
                        return {std::nullopt,
                                "option " + std::string(name) +
                                    " does not take a value"};
                } else {
                    std::optional<std::string> v;
                    if (eq != std::string::npos)
                        v = std::string(inline_val);
                    else if (i + 1 < args.size())
                        v = args[++i];
                    if (!v)
                        return {std::nullopt,
                                "option " + std::string(name) + " requires a value"};
                    std::string error =
                        apply_selection_value(o.selection,
                                          std::string(name),
                                          std::string(*v));
                    if (!error.empty()) return {std::nullopt, error};
                }
            }
            else if (name == "--output-na-placeholder"sv ||
                     name == "--autonumber-size"sv ||
                     name == "--autonumber-start"sv ||
                     name == "--part"sv || name == "--no-part"sv ||
                     name == "--mtime"sv || name == "--no-mtime"sv ||
                     name == "--id"sv) {
                std::optional<std::string> v;
                if (cli_file_option_takes_value(std::string(name))) {
                    // --opt= is an empty value, not "take next arg".
                    v = a.find('=') != std::string::npos
                            ? std::optional<std::string>(
                              std::string(inline_val))
                            : take_value(inline_val, has_inline);
                    if (!v)
                        return {std::nullopt,
                                "option " + std::string(name) + " requires a value"};
                } else if (a.find('=') != std::string::npos) {
                    return {std::nullopt,
                            "option " + std::string(name) + " does not take a value"};
                }
                std::string e = cli_file_option_apply(o.files,
                                            std::string(name), v);
                if (!e.empty()) return {std::nullopt, e};
                sync_files();
            }
            else if (name == "--format"sv || name == "--format-sort"sv ||
                     name == "--output"sv ||
                     name == "--user-agent"sv || name == "--referer"sv ||
                     name == "--add-headers"sv ||
                     name == "--cookies"sv ||
                     name == "--cookies-from-browser"sv ||
                     name == "--audio-format"sv || name == "--sub-langs"sv ||
                     name == "--srt-langs"sv || name == "--sub-format"sv ||
                     name == "--convert-subs"sv || name == "--convert-sub"sv ||
                     name == "--convert-subtitles"sv ||
                     name == "--convert-thumbnails"sv ||
                     name == "--max-filesize"sv ||
                     name == "--min-filesize"sv ||
                     name == "--min-views"sv ||
                     name == "--max-views"sv ||
                     name == "--age-limit"sv ||
                     name == "--max-downloads"sv ||
                     name == "--socket-timeout"sv ||
                     name == "--date"sv || name == "--dateafter"sv ||
                     name == "--datebefore"sv ||
                     name == "--batch-file"sv ||
                     name == "--sleep-interval"sv ||
                     name == "--min-sleep-interval"sv ||
                     name == "--max-sleep-interval"sv ||
                     name == "--sleep-requests"sv ||
                     name == "--sleep-subtitles"sv ||
                     name == "--audio-quality"sv ||
                     name == "--merge-output-format"sv ||
                     name == "--remux-video"sv ||
                     name == "--recode-video"sv ||
                     name == "--concat-playlist"sv ||
                     name == "--sponsorblock-mark"sv ||
                     name == "--sponsorblock-remove"sv ||
                     name == "--sponsorblock-api"sv ||
                     name == "--sponsorblock-chapter-title"sv ||
                     name == "--parse-metadata"sv ||
                     name == "--match-filters"sv ||
                     name == "--break-match-filters"sv ||
                     name == "--download-archive"sv ||
                     name == "--match-title"sv ||
                     name == "--reject-title"sv ||
                     name == "--exec-before-download"sv ||
                     name == "--exec"sv ||
                     name == "--js-runtimes"sv ||
                     name == "--proxy"sv ||
                     name == "--remote-components"sv ||
                     name == "--load-info-json"sv ||
                     name == "--source-address"sv ||
                     name == "--geo-verification-proxy"sv ||
                     name == "--xff"sv ||
                     name == "--geo-bypass-country"sv ||
                     name == "--geo-bypass-ip-block"sv ||
                     name == "--downloader"sv ||
                     name == "--external-downloader"sv ||
                     name == "--downloader-args"sv ||
                     name == "--external-downloader-args"sv ||
                     name == "--paths"sv ||
                     name == "--trim-filenames"sv ||
                     name == "--trim-file-names"sv ||
                     name == "--progress-template"sv ||
                     name == "--progress-delta"sv ||
                     name == "--color"sv ||
                     name == "--default-search"sv ||
                     name == "--download-sections"sv ||
                     name == "--print"sv ||
                     name == "--print-to-file"sv) {
                // --opt= is an explicit empty value for every
                // option here (take_value has_inline): it must
                // not swallow the next argument.
                auto v = take_value(inline_val, has_inline);
                if (!v) return {std::nullopt, "option " + std::string(name) + " requires a value"};
                if (name == "--output"sv) {
                    // Typed templates / "-" / empty are explicit
                    // errors in cli_wire_files (no consumer);
                    // a plain template mirrors into files.outtmpl.
                    std::string e = cli_file_option_apply(
                        o.files, "--output",
                        std::optional<std::string>(std::string(*v)));
                    if (!e.empty()) return {std::nullopt, e};
                    sync_files();
                }
                else if (name == "--format"sv) o.format_spec = *v;
                else if (name == "--format-sort"sv) {
                    std::string error;
                    if (!apply_format_sort_value(
                            o, std::string(*v), &error))
                        return {std::nullopt, error};
                }
                else if (name == "--cookies"sv) o.cookies_file = *v;
                else if (name == "--cookies-from-browser"sv)
                    o.cookies_from_browser = *v;
                else if (name == "--sub-langs"sv || name == "--srt-langs"sv) {
                    size_t pos = 0;
                    while (pos <= v->size()) {
                        size_t comma = v->find(',', pos);
                        std::string lang = trim(std::string(v->substr(pos, comma - pos)));
                        if (!lang.empty()) o.sub_langs.push_back(lang);
                        if (comma == std::string::npos) break;
                        pos = comma + 1;
                    }
                } else if (name == "--sub-format"sv) o.sub_format = std::string(*v);
                else if (name == "--convert-subs"sv ||
                         name == "--convert-sub"sv ||
                         name == "--convert-subtitles"sv) {
                    // yt-dlp validates before extraction, exact
                    // match (validate_in): 'SRT'/'None' are errors.
                    if (*v != "ass"sv && *v != "lrc"sv && *v != "srt"sv &&
                        *v != "vtt"sv && *v != "none"sv)
                        return {std::nullopt,
                                "invalid --convert-subs value: " +
                                    std::string(*v) +
                                    " (ass, lrc, srt, vtt, none)"};
                    o.convert_subs = std::string(*v);
                }
                else if (name == "--convert-thumbnails"sv)
                    o.convert_thumbnails = std::string(*v);
                else if (name == "--audio-format"sv) {
                    o.audio_format = std::string(*v);
                    o.extract_audio = true;
                } else if (name == "--max-filesize"sv ||
                           name == "--min-filesize"sv) {
                    // yt-dlp parse_bytes semantics: 1024-based
                    // single-letter suffixes (50k, 44.6M), plain
                    // numbers are bytes. Reject anything else
                    // instead of silently ignoring the limit.
                    auto parsed = parse_bytes(trim(std::string(*v)));
                    if (!parsed || *parsed < 0)
                        return {std::nullopt,
                                "invalid " + std::string(name) +
                                    " value: " + std::string(*v) +
                                    " (expected e.g. 50k or 44.6M)"};
                    if (name == "--max-filesize")
                        o.max_filesize =
                            static_cast<std::int64_t>(*parsed);
                    else {
                        o.min_filesize =
                            static_cast<std::int64_t>(*parsed);
                        o.selection.min_filesize = o.min_filesize;
                        o.download_wire.min_filesize =
                            o.min_filesize;
                    }
                } else if (name == "--min-views"sv ||
                           name == "--max-views"sv ||
                           name == "--age-limit"sv ||
                           name == "--max-downloads"sv) {
                    auto parsed =
                        parse_optparse_int_cli(std::string(*v));
                    if (!parsed)
                        return {std::nullopt,
                                "invalid " + std::string(name) +
                                    " value: " + std::string(*v) +
                                    " (expected an integer)"};
                    if (name == "--min-views"sv) o.min_views = *parsed;
                    else if (name == "--max-views"sv)
                        o.max_views = *parsed;
                    else if (name == "--age-limit"sv)
                        o.age_limit = *parsed;
                    else {
                        o.max_downloads = *parsed;
                        // 0 = unlimited and negative stops after
                        // the first item upstream; the wire
                        // counters only model a positive cap.
                        if (*parsed > 0) {
                            o.selection.max_downloads = *parsed;
                            o.download_wire.max_downloads =
                                *parsed;
                        } else {
                            o.selection.max_downloads.reset();
                            o.download_wire.max_downloads.reset();
                        }
                    }
                }
                else if (name == "--socket-timeout"sv) {
                    char* end = nullptr;
                    std::string vstr(*v);
                    double secs =
                        std::strtod(vstr.c_str(), &end);
                    // end == begin rejects ""/"+"/"." (strtod
                    // leaves *end == '\0' there, which used to
                    // parse as 0).  secs <= 0 is rejected: 0 used
                    // to truncate to HttpOptions timeout 0 = no
                    // limit, the opposite of a zero timeout.
                    // Hex floats (0x10) are not a seconds value
                    // upstream float() accepts either.
                    const char* p = vstr.c_str();
                    while (*p == ' ' || *p == '\t') ++p;
                    if (*p == '+' || *p == '-') ++p;
                    bool hex = p[0] == '0' && (p[1] == 'x' || p[1] == 'X');
                    if (!end || end == vstr.c_str() || *end != '\0' ||
                        hex || secs <= 0 || !std::isfinite(secs) ||
                        secs > 86400)
                        return {std::nullopt,
                                "invalid --socket-timeout value: " +
                                    std::string(*v)};
                    o.socket_timeout = secs;
                }
                else if (name == "--date"sv) o.date = std::string(*v);
                else if (name == "--dateafter"sv) o.dateafter = std::string(*v);
                else if (name == "--datebefore"sv) o.datebefore = std::string(*v);
                else if (name == "--batch-file"sv) o.batch_file = std::string(*v);
                else if (name == "--sleep-interval"sv ||
                         name == "--min-sleep-interval"sv ||
                         name == "--max-sleep-interval"sv ||
                         name == "--sleep-requests"sv ||
                         name == "--sleep-subtitles"sv) {
                    char* end = nullptr;
                    std::string vstr(*v);
                    double secs =
                        std::strtod(vstr.c_str(), &end);
                    const char* p = vstr.c_str();
                    while (*p == ' ' || *p == '\t') ++p;
                    if (*p == '+' || *p == '-') ++p;
                    bool hex = p[0] == '0' && (p[1] == 'x' || p[1] == 'X');
                    if (!end || end == vstr.c_str() || *end != '\0' ||
                        hex || secs < 0 || !std::isfinite(secs) ||
                        secs > 86400)
                        return {std::nullopt,
                                "invalid " + std::string(name) + " value: " + std::string(*v)};
                    if (name == "--max-sleep-interval"sv)
                        o.max_sleep_interval = secs;
                    else if (name == "--sleep-requests"sv)
                        o.sleep_interval_requests = secs;
                    else if (name == "--sleep-subtitles"sv)
                        o.sleep_interval_subtitles = secs;
                    else
                        o.sleep_interval = secs;
                }
                else if (name == "--progress-delta"sv) {
                    // Upstream accepts any float; negative/NaN/inf
                    // would wedge or disable throttling silently,
                    // so reject them explicitly (divergence).
                    char* end = nullptr;
                    std::string vstr(*v);
                    double secs = std::strtod(vstr.c_str(), &end);
                    if (!end || *end != '\0' || secs < 0 ||
                        !std::isfinite(secs) || secs > 86400)
                        return {std::nullopt,
                                "invalid --progress-delta value: " + std::string(*v)};
                    o.progress_delta = secs;
                } else if (name == "--color"sv) {
                    // [STREAM[,STREAM]:]POLICY, upstream callback
                    // semantics: an unrecognized prefix makes the
                    // whole value the policy (then invalid below).
                    std::string val = trim(std::string(*v));
                    std::vector<std::string> streams = {"stdout",
                                                        "stderr"};
                    std::string policy = val;
                    if (size_t colon = val.find(':');
                        colon != std::string::npos) {
                        std::vector<std::string> keys;
                        size_t pos = 0;
                        bool ok = true;
                        while (pos <= colon) {
                            size_t comma = val.find(',', pos);
                            if (comma == std::string::npos ||
                                comma > colon)
                                comma = colon;
                            std::string k =
                                lower(trim(val.substr(pos, comma - pos)));
                            if (k != "stdout" && k != "stderr") ok = false;
                            keys.push_back(k);
                            if (comma == colon) break;
                            pos = comma + 1;
                        }
                        if (ok) {
                            streams = keys;
                            policy = trim(val.substr(colon + 1));
                        }
                    }
                    static const char* kPolicies[] = {
                        "always", "auto", "auto-tty", "no_color",
                        "no_color-tty", "never"};
                    bool valid = false;
                    for (const char* pol : kPolicies)
                        if (policy == pol) valid = true;
                    if (!valid)
                        return {std::nullopt,
                                "\"" + policy +
                                    "\" is not a valid color policy"};
                    for (const auto& st : streams) o.color[st] = policy;
                } else if (name == "--progress-template"sv) {
                    // [TYPES:]TEMPLATE; unrecognized prefix = the
                    // whole value is the download template.
                    std::vector<std::string> types = {"download"};
                    std::string tmpl(*v);
                    if (size_t colon = v->find(':');
                        colon != std::string::npos) {
                        std::vector<std::string> keys;
                        size_t pos = 0;
                        bool ok = true;
                        while (pos <= colon) {
                            size_t comma = v->find(',', pos);
                            if (comma == std::string::npos ||
                                comma > colon)
                                comma = colon;
                            std::string k =
                                lower(trim(std::string(
                                v->substr(pos, comma - pos))));
                            if (k != "download" &&
                                k != "download-title" &&
                                k != "postprocess" &&
                                k != "postprocess-title")
                                ok = false;
                            keys.push_back(k);
                            if (comma == colon) break;
                            pos = comma + 1;
                        }
                        if (ok) {
                            types = keys;
                            tmpl = std::string(v->substr(colon + 1));
                        }
                    }
                    for (const auto& t : types)
                        o.progress_template[t] = tmpl;
                }
                else if (name == "--download-sections"sv) {
                    std::string sec_error;
                    if (!validate_download_sections(
                            {std::string(*v)}, &sec_error))
                        return {std::nullopt, sec_error};
                    o.download_sections.emplace_back(std::string(*v));
                }
                else if (name == "--audio-quality"sv)
                    o.audio_quality = *v;
                else if (name == "--merge-output-format"sv) {
                    // Upstream validate_options: invalid values
                    // are an error before any extraction, never
                    // silently ignored. Last one wins (store).
                    if (!valid_merge_output_format(std::string(*v)))
                        return {std::nullopt,
                                "invalid merge output format \"" +
                                    std::string(*v) +
                                    "\" given (expected e.g. "
                                    "\"mp4/mkv\"; supported: avi, "
                                    "flv, mkv, mov, mp4, webm)"};
                    o.merge_output_format = std::string(*v);
                }
                else if (name == "--remux-video"sv) o.remux_video = *v;
                else if (name == "--recode-video"sv) o.recode_video = *v;
                else if (name == "--concat-playlist"sv)
                    o.concat_playlist = *v;
                else if (name == "--sponsorblock-mark"sv ||
                         name == "--sponsorblock-remove"sv) {
                    bool remove_side =
                        name == "--sponsorblock-remove"sv;
                    std::string bad;
                    auto& dest = remove_side ? o.sponsorblock_remove
                                             : o.sponsorblock_mark;
                    if (!expand_sponsorblock_categories(
                            dest, std::string(*v), remove_side, &bad))
                        return {std::nullopt,
                                "wrong CATS for " + std::string(name) + ": " + bad};
                }
                else if (name == "--sponsorblock-api"sv)
                    o.sponsorblock_api = *v;
                else if (name == "--sponsorblock-chapter-title"sv)
                    o.sponsorblock_chapter_title = *v;
                else if (name == "--parse-metadata"sv)
                    o.parse_metadata.emplace_back(*v);
                else if (name == "--match-filters"sv)
                    o.match_filters.emplace_back(*v);
                else if (name == "--break-match-filters"sv)
                    o.break_match_filters.emplace_back(*v);
                else if (name == "--download-archive"sv) {
                    o.download_archive = *v;
                    o.files.download_archive = std::string(*v);
                }
                else if (name == "--match-title"sv) o.match_title = *v;
                else if (name == "--reject-title"sv) o.reject_title = *v;
                else if (name == "--exec-before-download"sv)
                    o.exec_before_dl_cmd.emplace_back(*v);
                else if (name == "--exec"sv) {
                    // when_prefix('after_move'): an optional
                    // case-insensitive WHEN: prefix from
                    // POSTPROCESS_WHEN; anything else (including
                    // a colon later in the command) is the
                    // command itself at the default stage.
                    static const char* kWhen[] = {
                        "pre_process", "after_filter", "video",
                        "before_dl",   "post_process", "after_move",
                        "after_video", "playlist"};
                    std::string when = "after_move", cmd(*v);
                    size_t colon = v->find(':');
                    if (colon != std::string::npos) {
                        std::string key = lower(std::string(v->substr(0, colon)));
                        for (const char* w : kWhen)
                            if (key == w) {
                                when = w;
                                cmd = std::string(v->substr(colon + 1));
                                break;
                            }
                    }
                    o.exec_cmd[when].push_back(cmd);
                }
                else if (name == "--js-runtimes"sv)
                    o.js_runtimes.emplace_back(*v);
                else if (name == "--remote-components"sv)
                    o.remote_components.emplace_back(*v);
                else if (name == "--load-info-json"sv)
                    o.load_info_filename = *v;
                else if (name == "--proxy"sv ||
                         name == "--geo-verification-proxy"sv) {
                    // Wire validation (scheme/host/port) and
                    // mirror; its error never echoes the value,
                    // which may carry proxy credentials.  The
                    // geo-verification dest itself stays ours
                    // (params consumer in cli_run).
                    NetworkCliOptions scratch;
                    std::string e = apply_network_long_option(
                        name == "--proxy"sv ? o.network : scratch,
                        "--proxy",
                        std::optional<std::string>(std::string(*v)));
                    if (!e.empty())
                        return {std::nullopt,
                                name == "--proxy"sv
                                    ? e
                                    : "invalid --geo-verification-"
                                      "proxy value (expected e.g. "
                                      "http://host:port)"};
                    if (name == "--proxy"sv)
                        o.proxy = *v;
                    else
                        o.geo_verification_proxy = *v;
                } else if (name == "--source-address"sv) {
                    // Wire validation (real IP literal, no
                    // leading-zero octal ambiguity) + mirror
                    // (source_address/ip_resolve).
                    std::string e = apply_network_long_option(
                        o.network, "--source-address",
                        std::optional<std::string>(std::string(*v)));
                    if (!e.empty()) return {std::nullopt, e};
                    o.source_address = *v;
                } else if (name == "--xff"sv ||
                           name == "--geo-bypass-country"sv ||
                           name == "--geo-bypass-ip-block"sv) {
                    // Deprecated aliases share the geo_bypass
                    // dest upstream and get the same validation.
                    // Country codes are accepted (ours params
                    // geo_bypass_country consumer); CIDRs are
                    // canonicalised in the network mirror.
                    if (!valid_xff_value(std::string(*v)))
                        return {std::nullopt,
                                "Unsupported --xff \"" + std::string(*v) + "\""};
                    o.geo_bypass = *v;
                    if (apply_network_long_option(
                            o.network, std::string(name),
                            std::optional<std::string>(
                                std::string(*v)))
                            .empty()) {
                        // canonical CIDR / default / never
                    } else {
                        o.network.geo_bypass = std::string(*v);
                    }
                } else if (name == "--downloader"sv ||
                         name == "--external-downloader"sv) {
                    auto [keys, val] = dict_option_split(std::string(*v),
                                      downloader_proto_key);
                    for (const auto& key : keys)
                        o.external_downloader[key] = trim(val);
                } else if (name == "--downloader-args"sv ||
                           name == "--external-downloader-args"sv) {
                    auto [keys, val] =
                        dict_option_split(std::string(*v),
                                          downloader_args_key);
                    std::vector<std::string> split;
                    try {
                        split = shlex_split(val);
                    } catch (const std::exception& ex) {
                        return {std::nullopt,
                                "wrong " + std::string(name) +
                                    " formatting; " + ex.what()};
                    }
                    for (const auto& key : keys)
                        o.external_downloader_args[key] = split;
                } else if (name == "--paths"sv) {
                    if (auto err = add_paths(std::string(*v)))
                        return {std::nullopt, *err};
                } else if (name == "--trim-filenames"sv ||
                           name == "--trim-file-names"sv) {
                    char* end = nullptr;
                    std::string vstr(*v);
                    long n = std::strtol(vstr.c_str(), &end, 10);
                    if (!end || *end != '\0' || n < 0 || n > 100000)
                        return {std::nullopt,
                                "invalid " + std::string(name) + " value: " + std::string(*v) +
                                    " (expected a non-negative length)"};
                    o.trim_filenames = n;
                    o.files.trim_file_name = n;
                }
                else if (name == "--default-search"sv)
                    o.default_search = *v;
                else if (name == "--user-agent"sv ||
                           name == "--referer"sv) {
                    // CR/LF/control in a header value would
                    // smuggle a second header; reject at parse
                    // time (upstream accepts and fails later).
                    if (!valid_http_header_value(std::string(*v)))
                        return {std::nullopt,
                                "invalid " + std::string(name) +
                                    " value: control characters "
                                    "are not allowed"};
                    if (name == "--user-agent"sv) o.user_agent = *v;
                    else {
                        o.referer = *v;
                        o.network.referer = std::string(*v);
                    }
                } else if (name == "--add-headers"sv) {
                    // Upstream _dict_from_options_callback with
                    // allowed_keys=[\w-]+, delimiter=':',
                    // process_key=str.lower: the value is kept
                    // verbatim after the first colon (leading
                    // space included), later entries win.
                    if (!valid_http_header_value(std::string(*v)))
                        return {std::nullopt,
                                "invalid --add-headers value: "
                                "control characters are not "
                                "allowed"};
                    size_t colon = v->find(':');
                    std::string field =
                        colon == std::string::npos
                            ? ""
                            : std::string(v->substr(0, colon));
                    bool field_ok = !field.empty();
                    for (unsigned char c : field)
                        field_ok &= std::isalnum(c) || c == '_' ||
                                    c == '-';
                    if (!field_ok)
                        return {std::nullopt,
                                "wrong --add-headers formatting; "
                                "it should be FIELD:VALUE, not \"" +
                                    std::string(*v) + "\""};
                    std::string value(v->substr(colon + 1));
                    std::string key = lower(field);
                    if (key == "cookie") {
                        // Upstream _load_cookies rejects
                        // Set-Cookie attributes in a Cookie
                        // header; the cookies themselves are
                        // scoped to the input URL hosts (see
                        // apply_cli_header_cookies).
                        size_t cpos = 0;
                        while (cpos <= value.size()) {
                            size_t semi =
                                value.find(';', cpos);
                            std::string pair = trim(value.substr(
                                cpos, semi - cpos));
                            std::string pname = lower(trim(
                                pair.substr(0, pair.find('='))));
                            if (pname == "domain" ||
                                pname == "path" ||
                                pname == "expires" ||
                                pname == "max-age" ||
                                pname == "samesite" ||
                                pname == "secure" ||
                                pname == "httponly")
                                return {std::nullopt,
                                        "invalid syntax in Cookie "
                                        "header passed via "
                                        "--add-headers; load "
                                        "cookies with --cookies or "
                                        "--cookies-from-browser "
                                        "instead"};
                            if (semi == std::string::npos) break;
                            cpos = semi + 1;
                        }
                    }
                    // Framing/hop-by-hop headers would let a
                    // value smuggle a second request; refuse
                    // them (cli_wire_network policy).  Cookie
                    // stays ours: it is jar-scoped to the input
                    // hosts, never sent unscoped.
                    if (key == "host" ||
                        key == "content-length" ||
                        key == "transfer-encoding" ||
                        key == "connection" ||
                        key == "proxy-authorization" ||
                        key == "proxy-connection")
                        return {std::nullopt,
                                "--add-headers " + field +
                                    " is not supported (framing/"
                                    "hop-by-hop header)"};
                    o.headers[key] = value;
                    if (key != "cookie")
                        apply_network_long_option(
                            o.network, "--add-headers",
                            std::optional<std::string>(
                                std::string(*v)));
                } else if (name == "--print"sv) {
                    std::string when, tmpl;
                    if (!split_print_when(std::string(*v), when, tmpl))
                        return {std::nullopt,
                                "invalid WHEN for --print: " + std::string(*v)};
                    o.print_templates.emplace_back(when, tmpl);
                } else if (name == "--print-to-file"sv) {
                    std::string when, tmpl;
                    if (!split_print_when(std::string(*v), when, tmpl))
                        return {std::nullopt,
                                "invalid WHEN for --print-to-file: " + std::string(*v)};
                    // FILE is the next arg, even when the
                    // template was given inline.
                    auto file = take_value("");
                    if (!file)
                        return {std::nullopt,
                                "option --print-to-file requires a FILE"};
                    o.print_to_file.push_back(
                        {when, tmpl, std::string(*file)});
                }
                else o.user_agent = *v;
            } else if (is_download_wire_option(std::string(name))) {
                bool takes_value = false;
                is_download_wire_option(std::string(name), &takes_value);
                std::optional<std::string> v;
                if (takes_value) {
                    // has_inline (eq present) keeps "--opt=" an
                    // empty value instead of eating the next arg.
                    if (eq != std::string::npos) v = std::string(inline_val);
                    else if (i + 1 < args.size()) v = args[++i];
                } else if (eq != std::string::npos) {
                    v = std::string(inline_val);  // flag=value -> error below
                }
                std::string err =
                    apply_download_wire_option(o.download_wire,
                                               std::string(name), v);
                if (!err.empty()) return {std::nullopt, err};
                if (o.download_wire.overwrites)
                    o.force_overwrites = *o.download_wire.overwrites;
                if (o.download_wire.yes_overwrites)
                    o.continue_dl = false;  // upstream implication
                o.selection.max_downloads =
                    o.download_wire.max_downloads;
                o.selection.min_filesize =
                    o.download_wire.min_filesize;
            } else if (cli_wire_post_arity(std::string(name)) >= 0) {
                int arity = cli_wire_post_arity(std::string(name));
                if (arity == 0 && !inline_val.empty())
                    return {std::nullopt,
                            "option " + std::string(name) + " does not take a value"};
                std::vector<std::string> vals;
                std::string cur_inline(inline_val);
                for (int k = 0; k < arity; ++k) {
                    auto v = take_value(cur_inline,
                                        k == 0 && has_inline);
                    cur_inline.clear();
                    if (!v)
                        return {std::nullopt,
                                "option " + std::string(name) + " requires a value"};
                    vals.emplace_back(*v);
                }
                std::string wire_error;
                if (!cli_wire_post_parse(o.post_wire,
                                        std::string(name), vals,
                                         &wire_error))
                    return {std::nullopt, wire_error};
                if (name == "--split-tracks"sv) o.split_chapters = true;
                else if (name == "--no-split-tracks"sv)
                    o.split_chapters = false;
                else if (name == "--no-exec-before-download"sv)
                    o.exec_before_dl_cmd.clear();
                else if (name == "--no-update"sv) o.update_self = false;
            } else {
                // General/verbosity wiring (cli_wire_general.cpp):
                // one delegation point for the 47 long options it
                // owns; anything else stays unknown.
                std::vector<std::string> next_args;
                for (size_t k = i + 1; k < args.size() && k <= i + 2; ++k)
                    next_args.push_back(args[k]);
                auto wired = apply_general_option(
                    o, std::string(name),
                    eq == std::string::npos
                        ? std::nullopt
                        : std::optional<std::string>(
                              std::string(inline_val)),
                    next_args);
                if (!wired.handled)
                    return {std::nullopt, "unknown option: " + std::string(name)};
                if (!wired.error.empty())
                    return {std::nullopt, wired.error};
                i += wired.consumed_next;
            }
            continue;
        }
        // Short options, possibly combined (-Fj) or with attached
        // value (-fbest, -oFILE).
        for (size_t j = 1; j < a.size(); ++j) {
            char c = a[j];
            if (c == '4') {
                o.source_address = "0.0.0.0";
                apply_network_short_option(o.network, '4');
            } else if (c == '6') {
                o.source_address = "::";
                apply_network_short_option(o.network, '6');
            }
            else if (c == 'h') o.help = true;
            else if (c == 'U') o.update_self = true;
            else if (c == 'F') o.list_formats = true;
            else if (c == 'j') o.dump_json = true;
            else if (c == 's') {
                o.simulate = true;
                o.no_simulate = false;
            }
            else if (c == 'g') o.get_url = true;
            else if (c == 'e') o.get_title = true;
            else if (c == 'x') o.extract_audio = true;
            else if (c == 'w') {
                o.no_overwrites = true;
                o.force_overwrites = false;
                o.files.overwrites = CliOverwrites::No;
                sync_files();
            }
            else if (c == 'q') o.quiet = true;
            else if (c == 'v') o.verbose = true;
            else if (c == 'u' || c == 'p' || c == 'n' || c == '2')
                return {std::nullopt,
                        "username/password, netrc and OAuth login are not "
                        "supported; log in in your browser and pass its "
                        "cookies with --cookies-from-browser BROWSER or "
                        "--cookies FILE"};
            else if (c == 'R' || c == 'r' || c == 'N') {
                auto v = take_value(
                    std::string_view(a).substr(j + 1));
                if (!v)
                    return {std::nullopt,
                            std::string("option -") + c +
                                " requires a value"};
                std::string error;
                bool ok = true;
                if (c == 'R')
                    ok = parse_retry_count(std::string(*v), "--retries", "download",
                                           o.retries, error);
                else if (c == 'N')
                    ok = parse_concurrent(
                        std::string(*v),
                        o.concurrent_fragment_downloads, error);
                else {
                    double rate = 0;
                    ok = parse_rate_bytes(std::string(*v), "--limit-rate", true,
                                          rate, error);
                    if (ok) o.ratelimit = rate;
                }
                if (!ok) return {std::nullopt, error};
                mirror_download_wire(
                    c == 'R'   ? "--retries"
                    : c == 'N' ? "--concurrent-fragments"
                               : "--limit-rate");
                break;  // rest of arg was the value
            }
            else if (c == 'i' || c == 't') {
                std::string wire_error;
                apply_general_short_option(o, c, &wire_error);
                if (!wire_error.empty())
                    return {std::nullopt, wire_error};
            }
            else if (c == 'k') o.post_wire.keepvideo = true;
            else if (c == 'f' || c == 'S' || c == 'o' || c == 'P' ||
                     c == 'O' || c == 'I' || c == 'a') {
                auto v = take_value(
                    std::string_view(a).substr(j + 1));
                if (!v)
                    return {std::nullopt,
                            std::string("option -") + c + " requires a value"};
                if (c == 'f') o.format_spec = *v;
                else if (c == 'S') {
                    std::string error;
                    if (!apply_format_sort_value(
                            o, std::string(*v), &error))
                        return {std::nullopt, error};
                }
                else if (c == 'o') {
                    std::string e = cli_file_option_apply(
                        o.files, "--output",
                        std::optional<std::string>(std::string(*v)));
                    if (!e.empty()) return {std::nullopt, e};
                    sync_files();
                }
                else if (c == 'O') {
                    std::string when, tmpl;
                    if (!split_print_when(std::string(*v), when, tmpl))
                        return {std::nullopt,
                                "invalid WHEN for --print: " + std::string(*v)};
                    o.print_templates.emplace_back(when, tmpl);
                }
                else if (c == 'a') o.batch_file = *v;
                else if (c == 'I') {
                    std::string error = apply_selection_value(
                        o.selection, "--playlist-items",
                        std::string(*v));
                    if (!error.empty()) return {std::nullopt, error};
                }
                else if (auto err = add_paths(std::string(*v)))
                    return {std::nullopt, *err};
                break;  // rest of arg was the value
            } else {
                return {std::nullopt, std::string("unknown option: -") + c};
            }
        }
    }
    // Upstream validation (yt_dlp/__init__.py): every named
    // external downloader must be one we support; "native" is
    // always allowed.  Reject here instead of silently falling
    // back to the native downloader at download time.
    std::optional<std::string> default_downloader;
    for (const auto& [proto, path] : o.external_downloader) {
        if (lower(path) == "native") continue;
        // "bogusproto:curl" is not a [PROTO:]NAME pair and not
        // a Windows drive path; the dict callback left it as a
        // bare name whose basename happens to be a downloader.
        if (path.find(':') != std::string::npos &&
            !(path.size() > 2 && path[1] == ':' &&
              (path[2] == '/' || path[2] == '\\')))
            return {std::nullopt,
                    "invalid --downloader value: " + path +
                        " (expected [PROTO:]NAME)"};
        auto ed = get_external_downloader_name(path);
        if (!ed)
            return {std::nullopt,
                    "No such " +
                        (proto == "default" ? std::string()
                                            : proto + " ") +
                        "external downloader \"" + path + "\""};
        if (proto == "default") default_downloader = *ed;
    }
    // Bare --downloader-args (upstream compat): warn, and remap
    // onto the default downloader when one is set (an explicit
    // entry for that downloader wins, as with setdefault).
    auto bare = o.external_downloader_args.find("default");
    if (bare != o.external_downloader_args.end()) {
        o.external_downloader_args_warning =
            "External downloader arguments given without specifying "
            "name. The arguments will be given to " +
            (default_downloader
                 ? *default_downloader
                 : std::string("all external downloaders"));
        if (default_downloader) {
            std::vector<std::string> args = bare->second;
            o.external_downloader_args.erase(bare);
            o.external_downloader_args.emplace(*default_downloader,
                                               std::move(args));
        }
    }
    // Upstream applies this after parsing, regardless of the
    // order of --force-overwrites and --continue on the line.
    if (o.force_overwrites) o.continue_dl = false;
    // --id (deprecated): default template becomes %(id)s.%(ext)s
    // unless -o was given explicitly (order-independent).
    if ((o.useid || o.files.useid) && !o.files.outtmpl_explicit &&
        o.output_template == "%(title)s [%(id)s].%(ext)s")
        o.output_template = "%(id)s.%(ext)s";
    // Wire mirrors for dests the hand-written parser owns:
    // general_params (cli_wire_general consumers/params),
    // external downloader maps (download_wire params/gate) and
    // the files struct.  Only explicit values are mirrored, so
    // defaults stay absent exactly as the wire parsers leave
    // them.
    {
        if (!o.general_params.is_object())
            o.general_params = Value::object({});
        Value& gp = o.general_params;
        if (o.force_generic_extractor)
            gp.set("force_generic_extractor", Value(true));
        if (o.selection.flat_playlist)
            gp.set("extract_flat",
                   *o.selection.flat_playlist
                       ? Value("in_playlist")
                       : Value(false));
        if (o.default_search)
            gp.set("default_search", Value(*o.default_search));
        if (o.quiet) gp.set("quiet", Value(*o.quiet));
        if (o.noprogress) {
            gp.set("noprogress", Value(*o.noprogress));
            gp.set("_noprogress_explicit", Value(true));
        }
        if (o.verbose) gp.set("verbose", Value(true));
        if (o.no_warnings) gp.set("no_warnings", Value(true));
        if (o.force_write_download_archive)
            gp.set("force_write_download_archive", Value(true));
        if (!o.color.empty()) {
            Value c = Value::object({});
            for (const auto& [stream, policy] : o.color)
                c.set(stream, Value(policy));
            gp.set("color", c);
        }
        if (!o.progress_template.empty()) {
            Value t = Value::object({});
            for (const auto& [type, tmpl] : o.progress_template)
                t.set(type, Value(tmpl));
            gp.set("progress_template", t);
        }
        if (o.progress_delta != 0)
            gp.set("progress_delta", Value(o.progress_delta));
        o.download_wire.external_downloader =
            o.external_downloader;
        o.download_wire.external_downloader_args =
            o.external_downloader_args;
        if (o.hls_prefer_native)
            o.download_wire.hls_prefer_native =
                o.hls_prefer_native;
    }
    if (o.allow_unplayable_formats) {
        // Upstream __init__.py report_conflict block: these
        // options are disabled (with a warning each) because
        // running them on unplayable data would corrupt it.
        // Order matches upstream. The warning text is stored
        // for run_cli to print; the disabling itself happens
        // here so every consumer (params, PP, merge) agrees.
        auto conflict = [&o](const char* arg) {
            o.unplayable_conflict_warnings.push_back(
                std::string(arg) +
                " is ignored since --allow-unplayable-formats "
                "was given");
        };
        if (o.add_metadata) {
            conflict("--embed-metadata");
            o.add_metadata = false;
        }
        if (o.add_chapters && *o.add_chapters) conflict("--embed-chapters");
        o.add_chapters = false;
        if (o.embed_info_json && *o.embed_info_json)
            conflict("--embed-info-json");
        o.embed_info_json = false;
        if (o.embed_subs) {
            conflict("--embed-subs");
            o.embed_subs = false;
        }
        if (o.embed_thumbnail) {
            conflict("--embed-thumbnail");
            o.embed_thumbnail = false;
        }
        if (o.extract_audio) {
            conflict("--extract-audio");
            o.extract_audio = false;
        }
        if (!o.post_wire.fixup.empty() &&
            o.post_wire.fixup != "never" &&
            o.post_wire.fixup != "ignore") {
            conflict("--fixup");
            o.post_wire.fixup = "never";
        }
        if (!o.recode_video.empty()) {
            conflict("--recode-video");
            o.recode_video.clear();
        }
        if (!o.post_wire.remove_chapters.empty()) {
            conflict("--remove-chapters");
            o.post_wire.remove_chapters.clear();
            o.post_wire.remove_chapters_set = false;
        }
        if (!o.remux_video.empty()) {
            conflict("--remux-video");
            o.remux_video.clear();
        }
        if (!o.sponsorblock_remove.empty()) {
            conflict("--sponsorblock-remove");
            o.sponsorblock_remove.clear();
        }
        if (o.post_wire.xattrs && *o.post_wire.xattrs) {
            conflict("--xattrs");
            o.post_wire.xattrs = false;
        }
    }
    finalize_write_options(o);
    // --write-comments implies write-info-json (finalize above
    // sets the wire field); keep the flat field in agreement.
    o.write_info_json = o.write.write_info_json;
    return {o, ""};
}

// ---------------- output template ----------------


}  // namespace ytdlp
