// ytdlp-cpp CLI implementation. See cli.hpp.
#include "cli.hpp"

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

namespace ytdlp {
namespace {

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
double fnum(const Value& v, const std::string& key, double def = 0) {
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
    std::error_code ec;
    fs::path abs = fs::absolute(fs::path(path), ec);
    if (ec) return std::nullopt;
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
std::string make_temp_sibling(const std::string& final_path) {
    namespace fs = std::filesystem;
    fs::path p(final_path);
    std::string stem = p.stem().string();
    if (stem.empty()) stem = "video";
    std::string ext = p.extension().string();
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
        fs::path cand = p.parent_path() /
                        (stem + ".tmp-" + suffix + ext);
        std::string cand_str = cand.string();
#if defined(__unix__) || defined(__APPLE__)
        int fd = ::open(cand_str.c_str(),
                        O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                        0666);
        if (fd >= 0) {
            ::close(fd);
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
// a symlink there fails instead of truncating its target.
std::FILE* open_output_nofollow(const std::string& path) {
#if defined(__unix__) || defined(__APPLE__)
    int fd = ::open(path.c_str(),
                    O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW | O_CLOEXEC,
                    0666);
    if (fd < 0) return nullptr;
    std::FILE* fp = ::fdopen(fd, "wb");
    if (!fp) ::close(fd);
    return fp;
#else
    if (path_is_symlink(path)) return nullptr;
    return std::fopen(path.c_str(), "wb");
#endif
}

}  // namespace

std::string cli_version() {
#ifdef YTDLP_CPP_VERSION
    return YTDLP_CPP_VERSION;
#else
    return "0.1.2";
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

namespace {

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

}  // namespace

std::string cli_help_text() {
    return
        "Usage: ytdlp-cpp [OPTIONS] URL [URL...]\n"
        "\n"
        "Download videos / extract info using the yt-dlp C++ port.\n"
        "With no options, prints an info summary and downloads the best\n"
        "format to the current directory.\n"
        "\n"
        "Options:\n"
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
            else if (name == "--list-formats") o.list_formats = true;
            else if (name == "--dump-json") o.dump_json = true;
            else if (name == "--simulate") o.simulate = true;
            else if (name == "--get-url") o.get_url = true;
            else if (name == "--force-overwrites") o.force_overwrites = true;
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
                     name == "--convert-thumbnails") {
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
                }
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

std::string sanitize_filename_component(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7f || c == '/' || c == '\\' || c == ':' ||
            c == '*' || c == '?' || c == '"' || c == '<' || c == '>' ||
            c == '|')
            out += '_';
        else
            out += static_cast<char>(c);
    }
    if (out == "." || out == "..") return "_";
    // Trim trailing dots/spaces (Windows-hostile) and leading spaces.
    while (!out.empty() && (out.back() == '.' || out.back() == ' '))
        out.pop_back();
    if (out.empty()) return "_";
    size_t b = out.find_first_not_of(' ');
    if (b == std::string::npos) return out.empty() ? out : "_";
    out = out.substr(b);
    if (out == "." || out == "..") return "_";
    // Windows reserved device names (with or without extension).
    // ':' above already breaks NTFS alternate-data-stream syntax
    // ("file.txt:evil" -> "file.txt_evil") and control bytes are
    // replaced; CONIN$/CONOUT$ are the console devices. Win32
    // strips trailing spaces/dots from the stem, so "CON .txt"
    // names the device too.
    {
        std::string stem = lower(out.substr(0, out.find('.')));
        while (!stem.empty() && (stem.back() == ' ' || stem.back() == '.'))
            stem.pop_back();
        static const char* reserved[] = {"con", "prn", "aux", "nul",
                                         "conin$", "conout$", "clock$",
                                         "com0", "com1", "com2", "com3",
                                         "com4", "com5", "com6", "com7",
                                         "com8", "com9", "lpt0", "lpt1",
                                         "lpt2", "lpt3", "lpt4", "lpt5",
                                         "lpt6", "lpt7", "lpt8", "lpt9"};
        for (const char* r : reserved)
            if (stem == r) { out = "_" + out; break; }
    }
    // Cap component length (bytes), not splitting a UTF-8 sequence.
    if (out.size() > 200) {
        size_t cut = 200;
        while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80)
            --cut;
        out = out.substr(0, cut);
        while (!out.empty() && (out.back() == '.' || out.back() == ' '))
            out.pop_back();
    }
    return out;
}

namespace {
// Caps against template-width / metadata-size DoS: a width like
// %(title)99999999s must not allocate ~100 MB of padding, and a
// hostile title must not expand without bound. 1024 is far above
// any sane filename field width; the final component is capped
// at 200 bytes by sanitize_filename_component anyway.
constexpr long kMaxTemplateWidth = 1024;
constexpr size_t kMaxExpandedTemplate = 16384;
constexpr size_t kMaxMetadataValue = 4096;

// Neutralize path separators (and NUL/control bytes) inside a
// metadata value at expansion time, so title="../../etc/passwd"
// or title="..\\..\\evil" can never become directory structure.
// The template's own literal '/' separators are untouched.
std::string sanitize_metadata_value(std::string val) {
    for (char& c : val) {
        unsigned char u = static_cast<unsigned char>(c);
        if (c == '/' || c == '\\' || u < 0x20 || u == 0x7f) c = '_';
    }
    if (val == "." || val == "..") return "_";
    if (val.size() > kMaxMetadataValue) val.resize(kMaxMetadataValue);
    return val;
}
}  // namespace

std::string expand_output_template(const std::string& tmpl, const Value& info,
                                   const Value& format) {
    std::string out;
    for (size_t i = 0; i < tmpl.size();) {
        if (out.size() >= kMaxExpandedTemplate) break;
        if (tmpl[i] != '%') { out += tmpl[i++]; continue; }
        if (i + 1 < tmpl.size() && tmpl[i + 1] == '%') {
            out += '%';
            i += 2;
            continue;
        }
        if (i + 1 >= tmpl.size() || tmpl[i + 1] != '(') {
            out += tmpl[i++];
            continue;
        }
        size_t close = tmpl.find(')', i + 2);
        if (close == std::string::npos) { out += tmpl.substr(i); break; }
        std::string field = tmpl.substr(i + 2, close - (i + 2));
        size_t j = close + 1;
        // Flags/width/precision: [0][width][.precision] then s|d|f
        bool zero_pad = false;
        long width = 0;
        long precision = -1;
        if (j < tmpl.size() && tmpl[j] == '0') { zero_pad = true; ++j; }
        // Saturating parse: arbitrarily many digits must not
        // overflow (UB) or request a huge pad allocation.
        while (j < tmpl.size() && std::isdigit(static_cast<unsigned char>(tmpl[j]))) {
            if (width <= kMaxTemplateWidth)
                width = width * 10 + (tmpl[j] - '0');
            ++j;
        }
        if (width > kMaxTemplateWidth) width = kMaxTemplateWidth;
        if (j < tmpl.size() && tmpl[j] == '.') {
            ++j;
            precision = 0;
            while (j < tmpl.size() &&
                   std::isdigit(static_cast<unsigned char>(tmpl[j]))) {
                if (precision <= static_cast<long>(kMaxMetadataValue))
                    precision = precision * 10 + (tmpl[j] - '0');
                ++j;
            }
            if (precision > static_cast<long>(kMaxMetadataValue))
                precision = static_cast<long>(kMaxMetadataValue);
        }
        char conv = (j < tmpl.size()) ? tmpl[j] : 's';
        if (conv != 's' && conv != 'd' && conv != 'f') conv = 's';
        else ++j;
        // Format fields win over info fields (ext, height, ...).
        std::string val = fstr(format, field);
        bool present = format.find(field) && format.find(field)->truthy();
        if (!present) {
            val = fstr(info, field);
            present = info.find(field) && info.find(field)->truthy();
        }
        if (!present) val = "NA";
        if (conv == 'd' || conv == 'f') {
            double num = fnum(format, field, fnum(info, field, 0));
            if (!present) {
                val = "NA";
            } else {
                char buf[64];
                if (conv == 'd')
                    std::snprintf(buf, sizeof(buf), "%lld",
                                  static_cast<long long>(num));
                else
                    std::snprintf(buf, sizeof(buf), "%g", num);
                val = buf;
            }
        }
        if (conv == 's') val = sanitize_metadata_value(std::move(val));
        if (precision >= 0 && conv == 's' &&
            static_cast<long>(val.size()) > precision)
            val = val.substr(0, static_cast<size_t>(precision));
        if (static_cast<long>(val.size()) < width) {
            char pad = (zero_pad && conv != 's') ? '0' : ' ';
            val = std::string(static_cast<size_t>(width) - val.size(), pad) + val;
        }
        out += val;
        i = j;
    }
    return out;
}

namespace {
// Extension from metadata: alphanumerics only, capped. A hostile
// ext="../../evil" must never reach a path (or a part-file name).
std::string sanitize_ext(const std::string& ext) {
    std::string out;
    for (unsigned char c : ext) {
        if (std::isalnum(c)) out += static_cast<char>(std::tolower(c));
        if (out.size() >= 16) break;
    }
    return out;
}

std::vector<std::string> split_path_components(const std::string& p) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= p.size()) {
        size_t slash = p.find_first_of("/\\", pos);
        out.push_back(p.substr(pos, slash - pos));
        if (slash == std::string::npos) break;
        pos = slash + 1;
    }
    return out;
}
bool is_drive_component(const std::string& c) {
    return c.size() == 2 && std::isalpha(static_cast<unsigned char>(c[0])) &&
           c[1] == ':';
}

// Expand + sanitize each path component; append .ext when the
// template has no %(ext)s (yt-dlp does the same).
//
// Traversal defence in depth: metadata values already had their
// separators neutralized during expansion, but a component can
// still *become* "." or ".." by concatenation ("%(a)s%(b)s" with
// a=b="."), and the template may use '\' separators. So the
// final path is rebuilt component by component: '.'/'..'
// components survive only when the user literally wrote them in
// the template, a leading root/drive survives only when the
// template literally starts with one, and every other component
// is filename-sanitized.
std::string output_path_for(const std::string& tmpl, const Value& info,
                            const Value& format) {
    std::string expanded = expand_output_template(tmpl, info, format);
    std::string ext = sanitize_ext(fstr(format, "ext"));
    if (ext.empty()) ext = sanitize_ext(fstr(info, "ext"));
    if (tmpl.find("%(ext)s") == std::string::npos && !ext.empty()) {
        std::string suffix = "." + ext;
        if (expanded.size() < suffix.size() ||
            lower(expanded.substr(expanded.size() - suffix.size())) != lower(suffix))
            expanded += suffix;
    }
    bool tmpl_absolute =
        !tmpl.empty() && (tmpl[0] == '/' || tmpl[0] == '\\');
    bool tmpl_drive = tmpl.size() >= 3 && is_drive_component(tmpl.substr(0, 2)) &&
                      (tmpl[2] == '/' || tmpl[2] == '\\');
    bool tmpl_has_dotdot = false, tmpl_has_dot = false;
    for (const auto& c : split_path_components(tmpl)) {
        if (c == "..") tmpl_has_dotdot = true;
        if (c == ".") tmpl_has_dot = true;
    }
    std::string out;
    if (tmpl_drive) out = tmpl.substr(0, 2);
    else if (tmpl_absolute) out = "/";
    for (const auto& comp : split_path_components(expanded)) {
        if (comp.empty()) continue;  // duplicate/leading separators
        if (is_drive_component(comp)) {
            if (tmpl_drive && out == tmpl.substr(0, 2)) continue;
            // A drive-like component from metadata: ':' is
            // sanitized away below ("C:" -> "C_").
        }
        std::string clean;
        if (comp == ".." && tmpl_has_dotdot) clean = comp;
        else if (comp == "." && tmpl_has_dot) clean = comp;
        else clean = sanitize_filename_component(comp);
        if (!out.empty() && out.back() != '/') out += '/';
        out += clean;
    }
    if (!expanded.empty() &&
        (expanded.back() == '/' || expanded.back() == '\\') &&
        !out.empty() && out.back() != '/')
        out += "/video";
    if (out.empty() || out.back() == '/') out += "video";
    return out;
}

// Final containment check: the resolved output path must stay
// under the directory the template's literal prefix points at
// ("." for "%(title)s.%(ext)s", "/tmp/x" for
// "/tmp/x/%(title)s/...", ".." for "../%(id)s"). This catches
// escapes the component rebuild cannot see, notably a metadata
// component naming a pre-existing symlink to elsewhere --
// including a *dangling* symlink, which weakly_canonical +
// exists() used to wave through (the write then created the
// outside target, and create_directories created outside
// directories). resolve_path_symlinks follows dangling links
// lexically, so both sides are compared fully resolved; a
// symlink loop fails closed. (Residual TOCTOU if an attacker
// swaps a component for a symlink between this check and the
// temp-file creation; the temp+rename write path still never
// follows a final-component symlink.)
bool output_path_contained(const std::string& tmpl, const std::string& path) {
    size_t dyn = tmpl.find("%(");
    std::string literal = dyn == std::string::npos ? tmpl : tmpl.substr(0, dyn);
    // Base = literal prefix up to its last separator.
    size_t slash = literal.find_last_of("/\\");
    std::string base = slash == std::string::npos ? "." : literal.substr(0, slash);
    if (base.empty()) base = "/";  // template "/%(title)s..."
    if (is_drive_component(base)) base += "/";
    auto base_abs = resolve_path_symlinks(base);
    auto path_abs = resolve_path_symlinks(path);
    if (!base_abs || !path_abs) return false;
    std::string b = *base_abs, p = *path_abs;
#if defined(_WIN32)
    b = lower(b);
    p = lower(p);
#endif
    if (b.size() > 1 && b.back() == '/') b.pop_back();
    return p == b || (p.size() > b.size() && p.compare(0, b.size(), b) == 0 &&
                      p[b.size()] == '/');
}

bool is_symlink_path(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_symlink(
        std::filesystem::symlink_status(path, ec));
}
// Remove a partial output file, but never a symlink (a refused
// pre-planted symlink must be left exactly as found).
void remove_partial_output(const std::string& path) {
    if (is_symlink_path(path)) return;
    std::error_code ec;
    std::filesystem::remove(path, ec);
}
}  // namespace

// ---------------- format selection ----------------

std::string format_protocol(const Value& format) {
    std::string p = lower(fstr(format, "protocol"));
    if (!p.empty()) return p;
    std::string url = lower(fstr(format, "url"));
    std::string path = url.substr(0, url.find_first_of("?#"));
    auto ends = [&](const std::string& suf) {
        return path.size() >= suf.size() &&
               path.compare(path.size() - suf.size(), suf.size(), suf) == 0;
    };
    if (ends(".m3u8")) return "m3u8_native";
    if (ends(".mpd")) return "http_dash_segments";
    if (starts_with(url, "rtmp")) return "rtmp";
    if (starts_with(url, "https://")) return "https";
    if (starts_with(url, "http://")) return "http";
    return "";
}

std::vector<Value> info_formats(const Value& info) {
    std::vector<Value> out;
    const Value* formats = info.find("formats");
    if (formats && formats->is_array()) {
        for (const auto& f : formats->as_array()) {
            if (!f.is_object() || fstr(f, "url").empty()) continue;
            Value fmt = f;
            if (fstr(fmt, "format_id").empty()) {
                // Some extractors omit format_id (e.g. ArchiveOrg);
                // synthesize a stable one so -F / -f still work.
                std::string id = fstr(fmt, "ext");
                if (fnum(fmt, "height") > 0)
                    id += "-" + std::to_string(
                                    static_cast<long long>(fnum(fmt, "height")));
                if (id.empty() || id[0] == '-')
                    id = std::to_string(out.size());
                fmt.set("format_id", Value(id));
            }
            out.push_back(fmt);
        }
    }
    if (out.empty() && !fstr(info, "url").empty()) {
        Value f = Value::object({});
        f.set("format_id", Value(fstr(info, "format_id").empty()
                                     ? std::string("0")
                                     : fstr(info, "format_id")));
        f.set("url", Value(fstr(info, "url")));
        std::string ext = fstr(info, "ext");
        if (ext.empty()) {
            std::string path = fstr(info, "url");
            path = path.substr(0, path.find_first_of("?#"));
            size_t dot = path.rfind('.');
            size_t slash = path.rfind('/');
            if (dot != std::string::npos &&
                (slash == std::string::npos || dot > slash) &&
                path.size() - dot <= 6)
                ext = lower(path.substr(dot + 1));
            if (ext.empty()) ext = "mp4";
        }
        f.set("ext", Value(ext));
        for (const char* k : {"protocol", "width", "height", "vcodec",
                              "acodec", "tbr", "filesize", "http_headers",
                              "fragments", "format_note"})
            if (const Value* v = info.find(k)) f.set(k, *v);
        out.push_back(f);
    }
    return out;
}

namespace {

bool has_video(const Value& f) {
    std::string v = lower(fstr(f, "vcodec"));
    if (v == "none") return false;
    if (!v.empty()) return true;
    // vcodec absent: audio-only is usually signalled via acodec+ext.
    std::string ext = lower(fstr(f, "ext"));
    static const char* audio_exts[] = {"m4a", "mp3", "opus", "ogg",
                                       "wav", "flac", "aac", "weba"};
    for (const char* e : audio_exts)
        if (ext == e && fnum(f, "height") == 0) return false;
    return true;
}
bool has_audio(const Value& f) {
    std::string a = lower(fstr(f, "acodec"));
    if (a == "none") return false;
    return true;  // absent acodec: assume muxed (common in extractors)
}

// Audio bitrate adjusted for codec efficiency, so bestaudio
// matches upstream's acodec preference (opus > vorbis > aac >
// mp4a > mp3 at equal quality; see format_sorter.cpp) without
// letting a low-bitrate opus beat a high-bitrate AAC. This is
// what makes YouTube 251 (opus, 48 kHz, ~128k average) win
// over 140 (mp4a.40.2, 44.1 kHz, ~129k average) like yt-dlp,
// where a plain tbr comparison picked 140 by 1k. Lossless with
// no stated bitrate counts as very high.
double audio_weighted_bitrate(const Value& f) {
    double br = std::max(fnum(f, "abr"), fnum(f, "tbr"));
    std::string a = lower(fstr(f, "acodec"));
    auto has = [&](const char* s) { return a.find(s) != std::string::npos; };
    double factor = 1.0;
    if (has("opus")) factor = 1.25;
    else if (has("vorbis")) factor = 1.1;
    else if (has("mp3")) factor = 0.85;
    else if (has("ac-3") || has("ac3") || has("ec-3") || has("eac3"))
        factor = 0.9;
    if (br <= 0 && (has("flac") || has("alac") || has("wav") ||
                    has("aiff") || has("pcm")))
        br = 1000;
    return br * factor;
}

// Higher is better, mirroring upstream's format-sort order for
// audio: preference, language, quality, channels, then
// codec-weighted bitrate, sample rate, size.
double audio_score(const Value& f) {
    double score = 0;
    score += fnum(f, "preference") * 1e12;
    score += fnum(f, "language_preference", -1) * 1e10;
    score += fnum(f, "quality", -1) * 1e8;
    score += std::min(fnum(f, "audio_channels"), 16.0) * 1e6;
    score += std::min(audio_weighted_bitrate(f), 1e5) * 10;
    score += std::min(fnum(f, "asr"), 192000.0) / 1e6;
    score += std::min(fnum(f, "filesize"), 1e12) / 1e15;
    return score;
}

// Higher is better. Muxed > video-only > audio-only for plain "best"
// (a single downloadable file is what a CLI user wants); then
// resolution, bitrate, fps, size.
double format_score(const Value& f) {
    double score = 0;
    bool v = has_video(f), a = has_audio(f);
    score += (v && a) ? 3e12 : v ? 2e12 : a ? 1e12 : 0;
    double h = fnum(f, "height"), w = fnum(f, "width");
    score += h * 1e7 + w * 1e3;
    if (!v && a) {
        // Audio-only: same codec-weighted ranking as bestaudio,
        // so -F lists 251 above 140 like upstream.
        score += std::min(audio_weighted_bitrate(f), 1e5) * 10;
        score += fnum(f, "quality", -1) * 1e5;
    } else {
        score += std::min(fnum(f, "tbr"), 1e5) * 10;
        score += std::min(fnum(f, "vbr"), 1e5) * 5;
        score += std::min(fnum(f, "abr"), 1e5) * 5;
    }
    score += std::min(fnum(f, "fps"), 240.0);
    score += std::min(fnum(f, "filesize"), 1e12) / 1e9;
    score += fnum(f, "preference") * 1e6;
    // Prefer direct files over manifests at equal quality.
    std::string p = format_protocol(f);
    if (p == "https" || p == "http") score += 5e5;
    return score;
}

bool passes_filters(const Value& f,
                    const std::vector<std::string>& filters) {
    for (const std::string& cond : filters) {
        // field<op>value, op in <= >= != < > =
        size_t op_pos = std::string::npos;
        std::string op;
        for (const char* cand : {"<=", ">=", "!=", "<", ">", "="}) {
            size_t p = cond.find(cand);
            if (p != std::string::npos) { op_pos = p; op = cand; break; }
        }
        if (op_pos == std::string::npos) return false;
        std::string field = trim(cond.substr(0, op_pos));
        std::string want = trim(cond.substr(op_pos + op.size()));
        static const char* numeric[] = {"height", "width", "tbr", "vbr",
                                        "abr", "fps", "filesize", "asr"};
        bool is_numeric = false;
        for (const char* n : numeric) is_numeric |= field == n;
        if (is_numeric) {
            double have = fnum(f, field, -1);
            double w = 0;
            try { w = std::stod(want); } catch (...) { return false; }
            if (have < 0) return false;  // unknown does not pass a filter
            if (op == "<=" && !(have <= w)) return false;
            if (op == ">=" && !(have >= w)) return false;
            if (op == "<" && !(have < w)) return false;
            if (op == ">" && !(have > w)) return false;
            if (op == "=" && have != w) return false;
            if (op == "!=" && have == w) return false;
        } else {
            std::string have = lower(fstr(f, field));
            std::string w = lower(want);
            if (op == "=" && have != w) return false;
            if (op == "!=" && have == w) return false;
            if (op != "=" && op != "!=") return false;
        }
    }
    return true;
}

}  // namespace

std::optional<Value> select_format(const std::vector<Value>& formats,
                                   const std::string& spec_in,
                                   std::string* error) {
    auto fail = [&](const std::string& msg) -> std::optional<Value> {
        if (error) *error = msg;
        return std::nullopt;
    };
    if (formats.empty()) return fail("no downloadable formats found");
    std::string spec = trim(spec_in);
    if (spec.empty()) spec = "best";
    if (spec.find('+') != std::string::npos)
        return fail("merging formats with '+' is handled by the CLI "
                    "layer, not select_format");
    if (spec.find('/') != std::string::npos) {
        // Fallback chain a/b/c: first that selects wins.
        size_t pos = 0;
        std::string last_err;
        while (pos <= spec.size()) {
            size_t slash = spec.find('/', pos);
            std::string part = spec.substr(pos, slash - pos);
            std::string err;
            auto got = select_format(formats, part, &err);
            if (got) return got;
            last_err = err;
            if (slash == std::string::npos) break;
            pos = slash + 1;
        }
        return fail(last_err);
    }
    // Split base[filter][filter]...
    std::string base = spec;
    std::vector<std::string> filters;
    size_t bracket = spec.find('[');
    if (bracket != std::string::npos) {
        base = trim(spec.substr(0, bracket));
        size_t pos = bracket;
        while (pos < spec.size() && spec[pos] == '[') {
            size_t close = spec.find(']', pos);
            if (close == std::string::npos)
                return fail("malformed format spec: " + spec_in);
            filters.push_back(spec.substr(pos + 1, close - pos - 1));
            pos = close + 1;
        }
    }
    std::vector<Value> pool;
    for (const auto& f : formats)
        if (passes_filters(f, filters)) pool.push_back(f);
    if (pool.empty())
        return fail("no format matches '" + spec_in + "' (see -F)");

    std::string b = lower(base);
    if (!b.empty() && b.back() == '*') b.pop_back();
    auto best_of = [&](const std::vector<Value>& v) {
        return *std::max_element(v.begin(), v.end(), [](const Value& x,
                                                         const Value& y) {
            return format_score(x) < format_score(y);
        });
    };
    auto worst_of = [&](const std::vector<Value>& v) {
        return *std::min_element(v.begin(), v.end(), [](const Value& x,
                                                         const Value& y) {
            return format_score(x) < format_score(y);
        });
    };
    if (b == "best" || b == "b") return best_of(pool);
    if (b == "worst" || b == "w") {
        std::vector<Value> muxed;
        for (const auto& f : pool)
            if (has_video(f) && has_audio(f)) muxed.push_back(f);
        return worst_of(muxed.empty() ? pool : muxed);
    }
    if (b == "bestvideo" || b == "bv") {
        std::vector<Value> v;
        for (const auto& f : pool)
            if (has_video(f) && !has_audio(f)) v.push_back(f);
        if (v.empty())
            for (const auto& f : pool)
                if (has_video(f)) v.push_back(f);
        if (v.empty()) return fail("no video format matches '" + spec_in + "'");
        return best_of(v);
    }
    if (b == "bestaudio" || b == "ba") {
        std::vector<Value> v;
        for (const auto& f : pool)
            if (has_audio(f) && !has_video(f)) v.push_back(f);
        if (v.empty())
            for (const auto& f : pool)
                if (has_audio(f)) v.push_back(f);
        if (v.empty()) return fail("no audio format matches '" + spec_in + "'");
        return *std::max_element(v.begin(), v.end(),
                                 [](const Value& x, const Value& y) {
                                     return audio_score(x) < audio_score(y);
                                 });
    }
    // Exact format_id.
    for (const auto& f : pool)
        if (fstr(f, "format_id") == base) return f;
    // Extension (mp4, m4a, webm, ...): best with that ext.
    std::vector<Value> by_ext;
    for (const auto& f : pool)
        if (lower(fstr(f, "ext")) == b) by_ext.push_back(f);
    if (!by_ext.empty()) return best_of(by_ext);
    return fail("format '" + spec_in + "' is not available (see -F)");
}

// ---------------- display ----------------

std::string format_info_summary(const Value& info,
                                const std::string& extractor) {
    std::string out;
    std::string id = fstr(info, "id");
    std::string title = fstr(info, "title");
    out += "[" + (extractor.empty() ? std::string("Generic") : extractor) + "] ";
    if (!id.empty()) out += id + ": ";
    out += title.empty() ? "(no title)" : title;
    out += "\n";
    auto line = [&](const char* label, const std::string& val) {
        if (!val.empty()) out += std::string("  ") + label + ": " + val + "\n";
    };
    line("Uploader", fstr(info, "uploader").empty()
                         ? fstr(info, "channel")
                         : fstr(info, "uploader"));
    line("Duration", human_duration(fnum(info, "duration")));
    std::string date = fstr(info, "upload_date");
    if (date.size() == 8)
        date = date.substr(0, 4) + "-" + date.substr(4, 2) + "-" + date.substr(6, 2);
    line("Upload date", date);
    if (fnum(info, "view_count") > 0)
        line("Views", std::to_string(static_cast<long long>(fnum(info, "view_count"))));
    line("Webpage", fstr(info, "webpage_url"));
    auto formats = info_formats(info);
    if (!formats.empty()) {
        std::string err;
        auto best = select_format(formats, "best", &err);
        std::string desc = std::to_string(formats.size()) + " available";
        if (best) {
            desc += ", best: " + fstr(*best, "format_id") + " " +
                    fstr(*best, "ext");
            if (fnum(*best, "height") > 0)
                desc += " " + std::to_string(static_cast<long long>(fnum(*best, "width"))) +
                        "x" + std::to_string(static_cast<long long>(fnum(*best, "height")));
            std::string sz = human_bytes(fnum(*best, "filesize"));
            if (!sz.empty()) desc += " " + sz;
        }
        line("Formats", desc);
    }
    return out;
}

std::string format_format_table(const Value& info) {
    auto formats = info_formats(info);
    std::string out = "Available formats for " + fstr(info, "id") + ":\n";
    if (formats.empty()) return out + "  (none)\n";
    struct Row { std::vector<std::string> cells; };
    std::vector<Row> rows;
    rows.push_back({{"ID", "EXT", "RESOLUTION", "FPS", "FILESIZE", "TBR",
                     "PROTO", "VCODEC", "ACODEC", "MORE INFO"}});
    // yt-dlp lists worst -> best.
    std::sort(formats.begin(), formats.end(),
              [](const Value& x, const Value& y) {
                  return format_score(x) < format_score(y);
              });
    for (const auto& f : formats) {
        std::string res;
        if (fnum(f, "width") > 0 && fnum(f, "height") > 0)
            res = std::to_string(static_cast<long long>(fnum(f, "width"))) + "x" +
                  std::to_string(static_cast<long long>(fnum(f, "height")));
        else if (fnum(f, "height") > 0)
            res = std::to_string(static_cast<long long>(fnum(f, "height"))) + "p";
        else if (!has_video(f))
            res = "audio only";
        std::string fps = fnum(f, "fps") > 0
                              ? std::to_string(static_cast<long long>(fnum(f, "fps")))
                              : "";
        std::string size = human_bytes(fnum(f, "filesize"));
        if (size.empty() && fnum(f, "filesize_approx") > 0)
            size = "~" + human_bytes(fnum(f, "filesize_approx"));
        std::string tbr = fnum(f, "tbr") > 0
                              ? std::to_string(static_cast<long long>(fnum(f, "tbr"))) + "k"
                              : "";
        rows.push_back({{fstr(f, "format_id"), fstr(f, "ext"), res, fps, size,
                         tbr, format_protocol(f), fstr(f, "vcodec"),
                         fstr(f, "acodec"), fstr(f, "format_note")}});
    }
    size_t cols = rows[0].cells.size();
    std::vector<size_t> width(cols, 0);
    for (const auto& r : rows)
        for (size_t c = 0; c < cols; ++c)
            width[c] = std::max(width[c], r.cells[c].size());
    for (const auto& r : rows) {
        for (size_t c = 0; c < cols; ++c) {
            if (c) out += "  ";
            out += r.cells[c];
            if (c + 1 < cols)
                out += std::string(width[c] - r.cells[c].size(), ' ');
        }
        out += "\n";
    }
    return out;
}

// ---------------- HLS ----------------

namespace {
std::map<std::string, std::string> parse_hls_attrs(const std::string& s) {
    std::map<std::string, std::string> out;
    size_t pos = 0;
    while (pos < s.size()) {
        size_t eq = s.find('=', pos);
        if (eq == std::string::npos) break;
        std::string key = trim(s.substr(pos, eq - pos));
        std::string val;
        size_t vpos = eq + 1;
        if (vpos < s.size() && s[vpos] == '"') {
            size_t close = s.find('"', vpos + 1);
            if (close == std::string::npos) close = s.size();
            val = s.substr(vpos + 1, close - vpos - 1);
            pos = close + 1;
            if (pos < s.size() && s[pos] == ',') ++pos;
        } else {
            size_t comma = s.find(',', vpos);
            if (comma == std::string::npos) comma = s.size();
            val = trim(s.substr(vpos, comma - vpos));
            pos = comma + 1;
        }
        out[key] = val;
    }
    return out;
}
}  // namespace

HlsPlaylist parse_hls_playlist(const std::string& text,
                               const std::string& base_url) {
    HlsPlaylist pl;
    std::optional<HlsPlaylist::Variant> pending_variant;
    size_t pos = 0;
    while (pos <= text.size()) {
        size_t eol = text.find('\n', pos);
        std::string line = trim(text.substr(pos, eol - pos));
        if (eol == std::string::npos) pos = text.size() + 1;
        else pos = eol + 1;
        if (line.empty()) continue;
        if (line[0] != '#') {
            std::string url = resolve_url(base_url, line);
            if (pending_variant) {
                pending_variant->url = url;
                pl.variants.push_back(*pending_variant);
                pending_variant.reset();
                pl.is_master = true;
            } else {
                pl.segments.push_back({url});
            }
            continue;
        }
        if (starts_with(line, "#EXT-X-STREAM-INF:")) {
            auto attrs = parse_hls_attrs(line.substr(18));
            HlsPlaylist::Variant v;
            try { v.bandwidth = std::stoll(attrs["BANDWIDTH"]); } catch (...) {}
            std::string res = attrs["RESOLUTION"];
            size_t x = res.find('x');
            if (x != std::string::npos) {
                try { v.height = std::stoll(res.substr(x + 1)); } catch (...) {}
            }
            pending_variant = v;
        } else if (starts_with(line, "#EXT-X-KEY:")) {
            auto attrs = parse_hls_attrs(line.substr(11));
            pl.key_method = attrs["METHOD"];
            if (!attrs["URI"].empty())
                pl.key_url = resolve_url(base_url, attrs["URI"]);
            else
                pl.key_url.reset();
            if (!attrs["IV"].empty()) pl.key_iv_hex = attrs["IV"];
            else pl.key_iv_hex.reset();
        } else if (starts_with(line, "#EXT-X-MAP:")) {
            auto attrs = parse_hls_attrs(line.substr(11));
            if (!attrs["URI"].empty())
                pl.init_url = resolve_url(base_url, attrs["URI"]);
        } else if (starts_with(line, "#EXT-X-MEDIA-SEQUENCE:")) {
            try { pl.media_sequence = std::stoll(trim(line.substr(22))); } catch (...) {}
        } else if (line == "#EXT-X-ENDLIST") {
            pl.ended = true;
        }
    }
    return pl;
}

namespace {

// AES-128-CBC decrypt one HLS segment (PKCS#7 padding via EVP).
std::optional<std::string> aes128_cbc_decrypt(const std::string& data,
                                              const std::string& key,
                                              const unsigned char iv[16]) {
    if (key.size() != 16) return std::nullopt;
    EVP_CIPHER_CTX* ctx = EVP_CIPHER_CTX_new();
    if (!ctx) return std::nullopt;
    std::string out(data.size() + 16, '\0');
    int out_len = 0, final_len = 0;
    bool ok = EVP_DecryptInit_ex(ctx, EVP_aes_128_cbc(), nullptr,
                                 reinterpret_cast<const unsigned char*>(key.data()),
                                 iv) == 1 &&
              EVP_DecryptUpdate(ctx,
                                reinterpret_cast<unsigned char*>(&out[0]),
                                &out_len,
                                reinterpret_cast<const unsigned char*>(data.data()),
                                static_cast<int>(data.size())) == 1 &&
              EVP_DecryptFinal_ex(
                  ctx,
                  reinterpret_cast<unsigned char*>(&out[0]) + out_len,
                  &final_len) == 1;
    EVP_CIPHER_CTX_free(ctx);
    if (!ok) return std::nullopt;
    out.resize(static_cast<size_t>(out_len + final_len));
    return out;
}

std::optional<std::array<unsigned char, 16>> parse_iv_hex(std::string hex) {
    if (starts_with(lower(hex), "0x")) hex = hex.substr(2);
    if (hex.size() % 2) hex = "0" + hex;
    if (hex.size() > 32) return std::nullopt;
    hex = std::string(32 - hex.size(), '0') + hex;
    std::array<unsigned char, 16> iv{};
    for (int i = 0; i < 16; ++i) {
        try {
            iv[static_cast<size_t>(i)] = static_cast<unsigned char>(
                std::stoi(hex.substr(static_cast<size_t>(i) * 2, 2), nullptr, 16));
        } catch (...) { return std::nullopt; }
    }
    return iv;
}

// Download an HLS VOD playlist (following one master level) to path.
std::optional<std::int64_t> download_hls(
    const std::string& url,
    const std::map<std::string, std::string>& headers,
    const std::string& path, const CliDeps& deps, std::ostream& err,
    std::string* error) {
    auto fail = [&](const std::string& msg) -> std::optional<std::int64_t> {
        if (error) *error = msg;
        return std::nullopt;
    };
    auto text = deps.get_bytes(url, headers);
    if (!text) return fail("failed to fetch HLS playlist: " + url);
    HlsPlaylist pl = parse_hls_playlist(*text, url);
    std::string media_url = url;
    if (pl.is_master) {
        if (pl.variants.empty()) return fail("HLS master playlist has no variants");
        auto best = std::max_element(
            pl.variants.begin(), pl.variants.end(),
            [](const HlsPlaylist::Variant& a, const HlsPlaylist::Variant& b) {
                if (a.height != b.height) return a.height < b.height;
                return a.bandwidth < b.bandwidth;
            });
        media_url = best->url;
        text = deps.get_bytes(media_url, headers);
        if (!text) return fail("failed to fetch HLS media playlist: " + media_url);
        pl = parse_hls_playlist(*text, media_url);
    }
    if (pl.segments.empty()) return fail("HLS playlist has no segments");
    if (!pl.ended)
        return fail("live HLS streams are not supported yet");
    if (!pl.key_method.empty() && pl.key_method != "NONE" &&
        pl.key_method != "AES-128")
        return fail("unsupported HLS encryption: " + pl.key_method);
    std::optional<std::string> key;
    if (pl.key_method == "AES-128") {
        if (!pl.key_url) return fail("HLS AES-128 key URI missing");
        key = deps.get_bytes(*pl.key_url, headers);
        if (!key || key->size() != 16)
            return fail("failed to fetch HLS AES-128 key");
    }
    std::unique_ptr<std::FILE, decltype(&std::fclose)> fp(
        open_output_nofollow(path), &std::fclose);
    if (!fp) return fail("cannot open output file: " + path);
    std::int64_t total = 0;
    auto write = [&](const std::string& data) {
        bool ok = data.empty() ||
                  std::fwrite(data.data(), 1, data.size(), fp.get()) ==
                      data.size();
        total += static_cast<std::int64_t>(data.size());
        return ok;
    };
    if (pl.init_url) {
        auto init = deps.get_bytes(*pl.init_url, headers);
        if (!init || !write(*init))
            return fail("failed to download HLS init segment");
    }
    for (size_t i = 0; i < pl.segments.size(); ++i) {
        auto seg = deps.get_bytes(pl.segments[i].url, headers);
        if (!seg)
            return fail("failed to download HLS segment " +
                        std::to_string(i + 1) + "/" +
                        std::to_string(pl.segments.size()));
        if (key) {
            std::array<unsigned char, 16> iv{};
            if (pl.key_iv_hex) {
                auto parsed = parse_iv_hex(*pl.key_iv_hex);
                if (!parsed) return fail("invalid HLS IV: " + *pl.key_iv_hex);
                iv = *parsed;
            } else {
                long long seq = pl.media_sequence + static_cast<long long>(i);
                for (int b = 15; b >= 8; --b) {
                    iv[static_cast<size_t>(b)] =
                        static_cast<unsigned char>(seq & 0xff);
                    seq >>= 8;
                }
            }
            auto plain = aes128_cbc_decrypt(*seg, *key, iv.data());
            if (!plain) return fail("HLS segment decryption failed");
            seg = plain;
        }
        if (!write(*seg)) return fail("failed writing to " + path);
        err << "\r[download] HLS segment " << (i + 1) << "/"
            << pl.segments.size() << " (" << human_bytes(static_cast<double>(total))
            << ")   " << std::flush;
    }
    err << "\n";
    if (std::fclose(fp.release()) != 0)
        return fail("failed writing to " + path);
    return total;
}

std::map<std::string, std::string> merge_headers(const Value& info,
                                                 const Value& format) {
    std::map<std::string, std::string> out;
    for (const Value* src : {&info, &format}) {
        const Value* h = src->find("http_headers");
        if (h && h->is_object())
            for (const auto& [k, v] : h->as_object())
                if (v.is_string()) out[k] = v.as_string();
    }
    return out;
}

// Resolve url_result chains; returns final info + extractor key used.
struct Resolved {
    Value info;
    std::string extractor;
};
Resolved resolve_info(Value info, ExtractContext& ctx,
                      const std::string& fallback_extractor, int depth = 0) {
    std::string extractor = fallback_extractor;
    for (int hop = 0; hop < 8; ++hop) {
        std::string type = fstr(info, "_type");
        std::string url = fstr(info, "url");
        if ((type != "url" && type != "url_transparent") || url.empty())
            break;
        std::string ie_key = fstr(info, "ie_key");
        InfoExtractor* ie = nullptr;
        if (!ie_key.empty()) {
            for (const auto& e : all_extractors())
                if (lower(e->ie_key()) == lower(ie_key)) { ie = e.get(); break; }
        }
        if (ie) {
            extractor = ie->ie_key();
            info = ie->real_extract(url, ctx);
        } else {
            if (InfoExtractor* found = find_extractor(url))
                extractor = found->ie_key();
            info = extract_url(url, ctx);
        }
        (void)depth;
    }
    if (fstr(info, "extractor").empty() && !extractor.empty())
        info.set("extractor", Value(extractor));
    if (fstr(info, "extractor_key").empty() && !extractor.empty())
        info.set("extractor_key", Value(extractor));
    return {info, extractor};
}

bool is_playlist(const Value& info) {
    std::string type = fstr(info, "_type");
    if (type == "playlist" || type == "multi_video") return true;
    const Value* entries = info.find("entries");
    return entries && entries->is_array() && !fhas(info, "formats") &&
           !fhas(info, "url");
}

// Validate/normalize a user URL. Returns nullopt + error when hopeless.
std::optional<std::string> normalize_url(const std::string& in,
                                         std::string* error) {
    std::string url = trim(in);
    if (url.empty()) {
        *error = "empty URL";
        return std::nullopt;
    }
    // Spaces, controls and backslashes are never valid here and
    // only serve parser-confusion (e.g. "https:\\evil.example").
    for (unsigned char c : url) {
        if (c <= 0x20 || c == 0x7f || c == '\\') {
            *error = "invalid URL (contains spaces or controls): " + in;
            return std::nullopt;
        }
    }
    size_t scheme_end = url.find("://");
    if (scheme_end == std::string::npos) {
        size_t colon = url.find(':');
        size_t slash = url.find('/');
        if (colon != std::string::npos &&
            (slash == std::string::npos || colon < slash)) {
            std::string prefix = lower(url.substr(0, colon));
            // Search prefixes (ytsearch:, ytsearch5:, scsearch:...)
            // go to the extractors as-is. Anything else with a
            // scheme-like prefix -- file:, FILE:, data:, C: -- is
            // rejected explicitly instead of being handed to the
            // extractors or mangled into an https URL. A numeric
            // port (host:8080/path) is a bare host, handled below.
            bool search_prefix =
                prefix.size() > 6 &&
                (prefix.compare(prefix.size() - 6, 6, "search") == 0 ||
                 (std::isdigit(static_cast<unsigned char>(prefix.back())) &&
                  prefix.find("search") != std::string::npos));
            bool port_like = colon + 1 < url.size() &&
                             std::isdigit(
                                 static_cast<unsigned char>(url[colon + 1]));
            if (search_prefix) return url;
            if (!port_like) {
                *error = "unsupported URL scheme '" + prefix + "': " + in;
                return std::nullopt;
            }
        }
        if (url.find('.') == std::string::npos &&
            lower(url).rfind("localhost", 0) != 0) {
            *error = "invalid URL: " + in;
            return std::nullopt;
        }
        url = "https://" + url;  // bare host/path, like yt-dlp
        scheme_end = 5;
    }
    std::string scheme = lower(url.substr(0, scheme_end));
    if (scheme != "http" && scheme != "https") {
        // Includes file:/// -- rejected, never rewritten.
        *error = "unsupported URL scheme '" + scheme + "': " + in;
        return std::nullopt;
    }
    std::string rest = url.substr(scheme_end + 3);
    std::string hostport = rest.substr(0, rest.find_first_of("/?#"));
    std::string host = hostport.substr(hostport.rfind('@') == std::string::npos
                                           ? 0
                                           : hostport.rfind('@') + 1);
    if (host.empty() ||
        host.find_first_of("!#$%^&*(){}|<>\"'`") != std::string::npos) {
        *error = "invalid URL: " + in;
        return std::nullopt;
    }
    // Canonicalize scheme case (HTTP:// -> http://) so downstream
    // case-sensitive prefix checks cannot be bypassed/confused;
    // host/path case is preserved.
    return scheme + "://" + rest;
}

// Download one format to an exact path. Returns bytes or nullopt+error.
std::optional<std::int64_t> download_format_to(
    const Value& info, const Value& fmt, const std::string& path,
    const CliDeps& deps, std::ostream& err, std::string* error) {
    std::string protocol = format_protocol(fmt);
    bool is_hls = protocol == "m3u8" || protocol == "m3u8_native";
    auto headers = merge_headers(info, fmt);
    std::string url = fstr(fmt, "url");
    std::string dl_error;
    std::optional<std::int64_t> bytes;
    const Value* fragments = fmt.find("fragments");
    if (is_hls) {
        bytes = download_hls(url, headers, path, deps, err, &dl_error);
    } else if (fragments && fragments->is_array() &&
               !fragments->as_array().empty()) {
        std::unique_ptr<std::FILE, decltype(&std::fclose)> fp(
            open_output_nofollow(path), &std::fclose);
        if (!fp) dl_error = "cannot open output file: " + path;
        std::int64_t total = 0;
        size_t n = fragments->as_array().size();
        for (size_t i = 0; fp && i < n; ++i) {
            const Value& frag = fragments->as_array()[i];
            std::string furl = fstr(frag, "url");
            if (furl.empty()) furl = resolve_url(url, fstr(frag, "path"));
            auto data = deps.get_bytes(furl, headers);
            if (!data) {
                dl_error = "failed to download fragment " +
                           std::to_string(i + 1) + "/" + std::to_string(n);
                break;
            }
            if (!data->empty() &&
                std::fwrite(data->data(), 1, data->size(), fp.get()) !=
                    data->size()) {
                dl_error = "failed writing to " + path;
                break;
            }
            total += static_cast<std::int64_t>(data->size());
            err << "\r[download] fragment " << (i + 1) << "/" << n << "   "
                << std::flush;
        }
        if (fp && dl_error.empty()) {
            err << "\n";
            if (std::fclose(fp.release()) == 0) bytes = total;
            else dl_error = "failed writing to " + path;
        }
    } else if (protocol == "https" || protocol == "http" ||
               protocol.empty()) {
        std::int64_t last_shown = -1;
        auto progress = [&](std::int64_t done, std::int64_t total) {
            if (done != total && last_shown >= 0 &&
                done - last_shown < 256 * 1024)
                return;
            last_shown = done;
            err << "\r[download] "
                << (done == 0 ? std::string("0B")
                              : human_bytes(static_cast<double>(done)));
            if (total > 0) {
                char pct[32];
                std::snprintf(pct, sizeof(pct), "%.1f",
                              100.0 * static_cast<double>(done) /
                                  static_cast<double>(total));
                err << " / " << human_bytes(static_cast<double>(total))
                    << " (" << pct << "%)";
            }
            err << "   " << std::flush;
        };
        std::int64_t expected =
            static_cast<std::int64_t>(fnum(fmt, "filesize"));
        bytes = deps.download_file_sized
                    ? deps.download_file_sized(url, headers, path, progress,
                                               expected > 0 ? expected : -1)
                    : deps.download_file(url, headers, path, progress);
        err << "\n";
        if (!bytes) dl_error = "download failed: " + url;
    } else {
        dl_error = "protocol '" + protocol +
                   "' is not supported for download yet (format " +
                   fstr(fmt, "format_id") + "); try another format with -F";
    }
    if (!bytes && error) *error = dl_error;
    return bytes;
}

// --- ffmpeg subprocess helpers -------------------------------------
// ffmpeg is spawned through process_runner (fork/exec on
// POSIX/MSYS2, CreateProcessW on native Windows; a bare
// "ffmpeg" is also found next to this exe on Windows), so merge,
// -x conversion and the streaming convert below behave the same
// on every platform. No shell is involved anywhere.
//
// A local path handed to ffmpeg must not be reinterpreted as a
// protocol ("file:...", "pipe:...", "concat:...") or an option
// ("-y"). Prefixing "./" forces plain-file interpretation for
// relative paths whose first component contains ':' or that
// start with '-'. Absolute paths, Windows drive/UNC paths
// (C:\dir\x.mp4, C:/x.mp4, \\server\share\x.mp4, drive-relative
// C:x.mp4) and paths with a directory component ('/' or '\')
// are already unambiguous -- prefixing those would corrupt them
// ("./C:\..." names a different file).
std::string ffmpeg_local_path(const std::string& path_in) {
    // MSYS2: POSIX absolute paths become Windows form first
    // (see child_native_path); the drive/backslash checks below
    // then leave them untouched.
    std::string path = child_native_path(path_in);
    if (path.empty()) return path;
    bool drive = path.size() >= 2 &&
                 std::isalpha(static_cast<unsigned char>(path[0])) &&
                 path[1] == ':';
    if (drive) return path;
    if (path.find_first_of("/\\") != std::string::npos) return path;
    if (path[0] == '-' || path.find(':') != std::string::npos)
        return "./" + path;
    return path;
}
// Run ffmpeg with inherited stdout/stderr (its -loglevel error
// diagnostics stay visible) and stdin closed, so it can never
// consume terminal input. Exit code, or -1 when not started.
int run_ffmpeg(const std::vector<std::string>& args) {
    ProcessOptions opts;
    opts.stdin_data = "";
    opts.capture_stdout = false;
    opts.capture_stderr = false;
    return run_process(args, opts).returncode;
}
bool valid_audio_format(const std::string& format) {
    return format == "mp3" || format == "wav" || format == "m4a" ||
           format == "opus" || format == "flac" || format == "best";
}
bool ffmpeg_output_ok(const std::string& out_path) {
    std::error_code ec;
    auto size = std::filesystem::file_size(out_path, ec);
    return !ec && size > 0;
}

// Mux video+audio files with ffmpeg (-c copy, re-encode audio as a
// fallback). False when ffmpeg is missing or muxing fails.
bool mux_with_ffmpeg(const std::string& video_path,
                     const std::string& audio_path,
                     const std::string& out_path) {
    // ffmpeg -y truncates whatever out_path names, following a
    // pre-planted symlink; write to a temp sibling and rename.
    // Inputs are local files only: -protocol_whitelist file stops
    // a crafted container/playlist from making ffmpeg fetch
    // http:/concat:/etc. references embedded in metadata.
    std::string tmp_path = make_temp_sibling(out_path);
    if (tmp_path.empty()) return false;
    for (int attempt = 0; attempt < 2; ++attempt) {
        std::vector<std::string> args = {
            "ffmpeg", "-y", "-loglevel", "error",
            "-protocol_whitelist", "file",
            "-i", ffmpeg_local_path(video_path),
            "-protocol_whitelist", "file",
            "-i", ffmpeg_local_path(audio_path),
            "-map", "0:v:0", "-map", "1:a:0",
            "-c:v", "copy",
            "-c:a", attempt == 0 ? "copy" : "aac",
            ffmpeg_local_path(tmp_path)};
        int rc = run_ffmpeg(args);
        if (rc < 0) break;  // ffmpeg not started: retrying cannot help
        if (rc == 0 && ffmpeg_output_ok(tmp_path) &&
            rename_replace(tmp_path, out_path))
            return true;
    }
    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);
    return false;
}


// ffmpeg audio encoder arguments per target format. mp3 keeps
// yt-dlp's default -q:a 5 (libmp3lame VBR); there is no faster
// preset at the same quality, so speed comes from overlapping
// the encode with the download (below), not from settings.
std::vector<std::string> audio_codec_args(const std::string& format) {
    if (format == "mp3") return {"-codec:a", "libmp3lame", "-q:a", "5"};
    if (format == "wav") return {"-codec:a", "pcm_s16le"};
    if (format == "m4a") return {"-codec:a", "aac", "-b:a", "192k"};
    if (format == "opus") return {"-codec:a", "libopus", "-b:a", "160k"};
    if (format == "flac") return {"-codec:a", "flac"};
    return {};
}

std::string audio_out_path(const std::string& in_path,
                           const std::string& format) {
    // format is whitelist-validated by callers; sanitize anyway so
    // it can never inject separators into the output path.
    std::string out_path = in_path;
    size_t dot = out_path.rfind('.');
    size_t slash = out_path.find_last_of("/\\");
    if (dot != std::string::npos &&
        (slash == std::string::npos || dot > slash))
        out_path = out_path.substr(0, dot);
    return out_path + "." + sanitize_ext(format);
}

// Convert a downloaded file to an audio format with ffmpeg.
// Returns the output path, or empty on failure.
std::string convert_audio_with_ffmpeg(const std::string& in_path,
                                      const std::string& format) {
    if (!valid_audio_format(format) || format == "best") return "";
    std::string out_path = audio_out_path(in_path, format);
    if (out_path == in_path) return out_path;
    // Temp sibling + rename: a symlink pre-planted at the derived
    // conversion path is replaced, never truncated through.
    std::string tmp_path = make_temp_sibling(out_path);
    if (tmp_path.empty()) return "";
    std::vector<std::string> args = {"ffmpeg", "-y", "-loglevel", "error",
                                     "-protocol_whitelist", "file",
                                     "-i", ffmpeg_local_path(in_path),
                                     "-vn"};
    auto codec = audio_codec_args(format);
    args.insert(args.end(), codec.begin(), codec.end());
    args.push_back(ffmpeg_local_path(tmp_path));
    int rc = run_ffmpeg(args);
    if (rc == 0 && ffmpeg_output_ok(tmp_path) &&
        rename_replace(tmp_path, out_path))
        return out_path;
    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);
    return "";
}

// Download one format straight into ffmpeg's stdin, converting
// while later chunks are still in flight (-x). mp3 encoding of a
// 3:33 track takes ~2.3s here, most of which used to run after
// the download finished. Returns the output path, or empty on
// any failure (caller falls back to download-then-convert; that
// also covers containers ffmpeg cannot probe from a pipe, e.g.
// mp4 with the moov atom at the end).
std::string download_and_convert_audio(const Value& info, const Value& fmt,
                                       const std::string& path,
                                       const std::string& format,
                                       const CliDeps& deps,
                                       std::ostream& err) {
    std::string protocol = format_protocol(fmt);
    const Value* fragments = fmt.find("fragments");
    if (!deps.download_stream || !valid_audio_format(format) ||
        format == "best" ||
        (protocol != "https" && protocol != "http" && !protocol.empty()) ||
        (fragments && fragments->is_array() &&
         !fragments->as_array().empty()))
        return "";
    std::string out_path = audio_out_path(path, format);
    if (out_path == path) return "";
    std::string tmp_path = make_temp_sibling(out_path);
    if (tmp_path.empty()) return "";
    // Whitelist pipe only: the streamed container must not make
    // ffmpeg open file/http references from its metadata.
    std::vector<std::string> args = {"ffmpeg", "-y", "-loglevel", "error",
                                     "-protocol_whitelist", "pipe",
                                     "-i", "pipe:0", "-vn"};
    auto codec = audio_codec_args(format);
    args.insert(args.end(), codec.begin(), codec.end());
    args.push_back(ffmpeg_local_path(tmp_path));
    // Spawn failure (no ffmpeg) returns before any download, so
    // the caller falls back to download-then-convert at once.
    auto child = spawn_streaming_child(args);
    if (!child) {
        std::error_code ec;
        std::filesystem::remove(tmp_path, ec);
        return "";
    }
    auto sink = [&](const char* data, size_t size) {
        return child->write_stdin(data, size);
    };
    std::int64_t last_shown = -1;
    auto progress = [&](std::int64_t done, std::int64_t total) {
        if (done != total && last_shown >= 0 &&
            done - last_shown < 256 * 1024)
            return;
        last_shown = done;
        err << "\r[download] "
            << (done == 0 ? std::string("0B")
                          : human_bytes(static_cast<double>(done)));
        if (total > 0) {
            char pct[32];
            std::snprintf(pct, sizeof(pct), "%.1f",
                          100.0 * static_cast<double>(done) /
                              static_cast<double>(total));
            err << " / " << human_bytes(static_cast<double>(total))
                << " (" << pct << "%)";
        }
        err << "   " << std::flush;
    };
    std::int64_t expected = static_cast<std::int64_t>(fnum(fmt, "filesize"));
    std::optional<std::int64_t> bytes;
    try {
        bytes = deps.download_stream(fstr(fmt, "url"),
                                     merge_headers(info, fmt), sink,
                                     progress,
                                     expected > 0 ? expected : -1);
    } catch (...) {
        // Never leave a zombie / a ffmpeg blocked on stdin,
        // whatever the downloader throws (the child's destructor
        // would also close stdin and reap).
        child->close_stdin();
        (void)child->wait();
        std::error_code ec;
        std::filesystem::remove(tmp_path, ec);
        throw;
    }
    err << "\n";
    child->close_stdin();
    int rc = child->wait();
    if (bytes && rc == 0 && ffmpeg_output_ok(tmp_path) &&
        rename_replace(tmp_path, out_path))
        return out_path;
    std::error_code ec;
    std::filesystem::remove(tmp_path, ec);
    return "";
}

int process_video(const Value& info_in, const std::string& extractor,
                  const CliOptions& opts, const CliDeps& deps,
                  std::ostream& out, std::ostream& err) {
    const Value& info = info_in;
    {
        std::string cs = lower(opts.convert_subs);
        if (!cs.empty() && cs != "none" && cs != "ass" && cs != "lrc" &&
            cs != "srt" && cs != "vtt") {
            err << "ERROR: unsupported --convert-subs '" << opts.convert_subs
                << "' (ass, lrc, srt, vtt)\n";
            return 1;
        }
        std::string ct = lower(opts.convert_thumbnails);
        if (!ct.empty() && ct != "none" && ct != "jpg" && ct != "png" &&
            ct != "webp") {
            err << "ERROR: unsupported --convert-thumbnails '"
                << opts.convert_thumbnails << "' (jpg, png, webp)\n";
            return 1;
        }
    }
    if (opts.extract_audio && !opts.audio_format.empty() &&
        !valid_audio_format(lower(opts.audio_format))) {
        err << "ERROR: unsupported --audio-format '" << opts.audio_format
            << "' (mp3, wav, m4a, opus, flac, best)\n";
        return 1;
    }
    if (opts.dump_json) {
        out << info.dump() << "\n";
        return 0;
    }
    if (opts.list_subs || opts.list_thumbnails) {
        if (opts.list_subs) out << format_subtitles_table(info);
        if (opts.list_thumbnails) out << format_thumbnails_table(info);
        return 0;
    }
    if (!opts.get_url) out << format_info_summary(info, extractor);
    auto formats = info_formats(info);
    if (opts.list_formats) {
        out << format_format_table(info);
        if (formats.empty()) {
            err << "ERROR: no downloadable formats found\n";
            return 1;
        }
        return 0;
    }
    // Format selection, including "video+audio" merge specs.
    std::vector<Value> selected;
    std::string spec = trim(opts.format_spec);
    size_t plus = spec.find('+');
    std::string sel_error;
    if (plus != std::string::npos) {
        auto v = select_format(formats, spec.substr(0, plus), &sel_error);
        auto a = v ? select_format(formats, spec.substr(plus + 1), &sel_error)
                   : std::nullopt;
        if (!v || !a) {
            err << "ERROR: " << sel_error << "\n";
            return 1;
        }
        selected = {*v, *a};
    } else {
        auto format = select_format(formats, spec, &sel_error);
        if (!format) {
            err << "ERROR: " << sel_error << "\n";
            return 1;
        }
        selected = {*format};
        std::string b = lower(spec);
        if (b.empty() && opts.extract_audio) {
            // -x with no -f: yt-dlp's default format becomes
            // bestaudio/best, so take the audio-only format
            // directly (251 opus on YouTube) instead of going
            // through the bestvideo+bestaudio merge path below
            // and discarding the video part.
            std::string audio_err;
            if (auto audio = select_format(formats, "bestaudio", &audio_err);
                audio && has_audio(*audio))
                selected = {*audio};
        } else if (b.empty()) {
            // No -f given: yt-dlp's default is bestvideo+bestaudio.
            // When a video-only format beats the best muxed one
            // (YouTube: 2160p video-only vs 360p muxed), merge it
            // with best audio instead of settling for low-res muxed.
            // Explicit "-f best" keeps the single-file muxed choice.
            std::string verr, aerr;
            auto video = select_format(formats, "bestvideo", &verr);
            auto audio = select_format(formats, "bestaudio", &aerr);
            if (video && audio && !has_audio(*video) &&
                !has_video(*audio) &&
                fnum(*video, "height") > fnum(*format, "height"))
                selected = {*video, *audio};
        }
        // Plain "best" landing on a video-only format (no muxed
        // format exists, e.g. niconico): pair it with best audio and
        // merge, like yt-dlp's bestvideo+bestaudio default.
        if (selected.size() == 1 && !opts.extract_audio &&
            (b.empty() || b == "best" || b == "b") &&
            has_video(*format) && !has_audio(*format)) {
            std::string audio_err;
            if (auto audio = select_format(formats, "bestaudio", &audio_err);
                audio && !has_video(*audio))
                selected.push_back(*audio);
        }
    }
    if (opts.get_url) {
        for (const auto& f : selected) out << fstr(f, "url") << "\n";
        return 0;
    }
    if (opts.simulate) {
        out << "  Selected format:";
        for (size_t i = 0; i < selected.size(); ++i)
            out << (i ? " + " : " ") << fstr(selected[i], "format_id") << " "
                << fstr(selected[i], "ext") << " ("
                << format_protocol(selected[i]) << ")";
        out << "\n";
        if (sidecars_requested(opts))
            out << "  Sidecars: subtitles/thumbnail would be written "
                   "next to the media file\n";
        return 0;
    }
    if (opts.extract_audio && selected.size() > 1)
        selected = {selected[1]};  // audio part only
    // Output path (ext adjusted for HLS concatenation / merging).
    Value fmt = selected[0];
    bool merging = selected.size() > 1;
    std::string protocol = format_protocol(fmt);
    bool is_hls = protocol == "m3u8" || protocol == "m3u8_native";
    if (merging) {
        std::string vext = lower(fstr(fmt, "ext"));
        fmt.set("ext", Value(vext == "webm" ? "mkv" : "mp4"));
    } else if (is_hls) {
        // Concatenated TS unless the playlist carries an fMP4 init;
        // we cannot know before fetching, so name it .ts (playable
        // everywhere; remux with ffmpeg if mp4 is needed).
        if (lower(fstr(fmt, "ext")) != "ts") fmt.set("ext", Value("ts"));
    }
    std::string path = output_path_for(opts.output_template, info, fmt);
    if (!output_path_contained(opts.output_template, path)) {
        err << "ERROR: output path escapes the template directory: "
            << path << "\n";
        return 1;
    }
    std::error_code ec;
    std::filesystem::path fpath(path);
    if (fpath.has_parent_path())
        std::filesystem::create_directories(fpath.parent_path(), ec);
    SidecarFiles sidecars;
    int sidecar_rc = 0;
    if (sidecars_requested(opts))
        sidecar_rc = write_sidecars(info, path, opts, deps, out, err,
                                    &sidecars);
    auto finish = [&](const std::string& media_path) {
        int rc = sidecar_rc;
        if (!opts.skip_download)
            rc |= embed_sidecars(media_path, sidecars, opts, out, err);
        return rc;
    };
    if (opts.skip_download) return sidecar_rc;
    // symlink_status, not exists(): a dangling symlink at the
    // destination counts as present (exists() said no, and the
    // download then created the link's outside target).
    if (path_lexists(path) && !opts.force_overwrites) {
        out << "[download] " << path
            << " has already been downloaded (use --force-overwrites)\n";
        if (opts.extract_audio && !path_is_symlink(path)) {
            std::string want = lower(opts.audio_format);
            if (!want.empty() && want != "best" &&
                want != lower(fstr(fmt, "ext"))) {
                std::string converted =
                    convert_audio_with_ffmpeg(path, want);
                if (converted.empty()) {
                    err << "ERROR: audio conversion failed (is ffmpeg "
                           "installed?)\n";
                    return 1;
                }
                out << "[ExtractAudio] " << converted << "\n";
                return finish(converted);
            }
        }
        return finish(path);
    }
    err << "[download] Destination: " << path << "\n";
    if (!merging) {
        if (opts.extract_audio) {
            std::string want = lower(opts.audio_format);
            if (!want.empty() && want != "best" &&
                want != lower(fstr(fmt, "ext"))) {
                // Convert while downloading; fall through to the
                // plain path on any failure.
                std::string converted = download_and_convert_audio(
                    info, selected[0], path, want, deps, err);
                if (!converted.empty()) {
                    out << "[ExtractAudio] " << converted << "\n";
                    return finish(converted);
                }
            }
        }
        // Download to a temp sibling, rename over the destination:
        // a pre-planted symlink at path is replaced, not followed,
        // and a failed --force-overwrites keeps the old file.
        std::string tmp_path = make_temp_sibling(path);
        if (tmp_path.empty()) {
            err << "ERROR: cannot create temporary file next to " << path
                << "\n";
            return 1;
        }
        std::string dl_error;
        auto bytes = download_format_to(info, selected[0], tmp_path, deps,
                                        err, &dl_error);
        if (!bytes) {
            std::filesystem::remove(tmp_path, ec);
            err << "ERROR: " << dl_error << "\n";
            return 1;
        }
        if (!rename_replace(tmp_path, path)) {
            std::filesystem::remove(tmp_path, ec);
            err << "ERROR: could not move download into place: " << path
                << "\n";
            return 1;
        }
        out << "[download] 100% of " << human_bytes(static_cast<double>(*bytes))
            << " in " << path << "\n";
        if (opts.extract_audio) {
            std::string want = lower(opts.audio_format);
            if (!want.empty() && want != "best" &&
                want != lower(fstr(fmt, "ext"))) {
                err << "[ExtractAudio] Destination: " << want << "\n";
                std::string converted =
                    convert_audio_with_ffmpeg(path, want);
                if (converted.empty()) {
                    err << "ERROR: audio conversion failed (is ffmpeg "
                           "installed?)\n";
                    return 1;
                }
                remove_partial_output(fpath.string());
                out << "[ExtractAudio] " << converted << "\n";
                return finish(converted);
            }
        }
        return finish(path);
    }
    // Merge: download both parts, mux with ffmpeg.
    auto part_ext = [](const Value& f) {
        std::string p = format_protocol(f);
        if (p == "m3u8" || p == "m3u8_native") return std::string("ts");
        std::string e = sanitize_ext(fstr(f, "ext"));
        return e.empty() ? std::string("bin") : e;
    };
    // Unpredictable temp names (created O_EXCL): the old fixed
    // "<path>.part-video.<ext>" could be pre-planted as a symlink
    // and the download truncated its target.
    std::string video_part = make_temp_sibling(
        path + ".part-video." + part_ext(selected[0]));
    std::string audio_part = make_temp_sibling(
        path + ".part-audio." + part_ext(selected[1]));
    if (video_part.empty() || audio_part.empty()) {
        if (!video_part.empty()) std::filesystem::remove(video_part, ec);
        if (!audio_part.empty()) std::filesystem::remove(audio_part, ec);
        err << "ERROR: cannot create temporary file next to " << path
            << "\n";
        return 1;
    }
    std::string dl_error, dl_error2;
    std::optional<std::int64_t> vbytes, abytes;
    {
        std::ostringstream err_v, err_a;
        std::thread tv([&] {
            vbytes = download_format_to(info, selected[0], video_part, deps,
                                        err_v, &dl_error);
        });
        std::thread ta([&] {
            abytes = download_format_to(info, selected[1], audio_part, deps,
                                        err_a, &dl_error2);
        });
        tv.join();
        ta.join();
        err << err_v.str() << err_a.str();
        if (dl_error.empty()) dl_error = dl_error2;
    }
    if (!vbytes || !abytes) {
        remove_partial_output(video_part);
        remove_partial_output(audio_part);
        err << "ERROR: " << dl_error << "\n";
        return 1;
    }
    err << "[Merger] Merging formats into \"" << path << "\"\n";
    if (mux_with_ffmpeg(video_part, audio_part, path)) {
        remove_partial_output(video_part);
        remove_partial_output(audio_part);
        auto size = std::filesystem::file_size(fpath, ec);
        out << "[download] 100% of "
            << human_bytes(static_cast<double>(size)) << " in " << path
            << "\n";
        return finish(path);
    }
    // No ffmpeg / mux failed: keep the video part rather than lose it.
    err << "WARNING: ffmpeg muxing failed (is ffmpeg installed?); "
           "keeping video-only file\n";
    std::filesystem::remove(audio_part, ec);
    if (!rename_replace(video_part, path)) {
        err << "ERROR: could not move " << video_part << " to " << path
            << "\n";
        return 1;
    }
    out << "[download] 100% (video only) in " << path << "\n";
    return finish(path);
}

int process_info(Value info, const std::string& extractor,
                 const std::string& webpage_url, const CliOptions& opts,
                 const CliDeps& deps, ExtractContext& ctx, std::ostream& out,
                 std::ostream& err, int depth) {
    Resolved r = resolve_info(std::move(info), ctx, extractor);
    if (fstr(r.info, "webpage_url").empty() && !webpage_url.empty())
        r.info.set("webpage_url", Value(webpage_url));
    if (is_playlist(r.info) && !opts.dump_json) {
        const Value* entries = r.info.find("entries");
        std::string title = fstr(r.info, "title");
        out << "[" << r.extractor << "] playlist"
            << (title.empty() ? "" : ": " + title) << " ("
            << (entries ? entries->as_array().size() : 0) << " entries)\n";
        if (!entries || entries->as_array().empty()) {
            err << "ERROR: playlist has no entries\n";
            return 1;
        }
        if (depth > 3) {
            err << "ERROR: playlist nesting too deep\n";
            return 1;
        }
        int rc = 0;
        size_t idx = 0;
        for (const auto& entry : entries->as_array()) {
            ++idx;
            out << "[download] Processing item " << idx << " of "
                << entries->as_array().size() << "\n";
            try {
                Value e = entry;
                // Flat entries carry only a URL: extract it.
                if (!fhas(e, "formats") && fstr(e, "_type").empty() &&
                    (!fstr(e, "url").empty() ||
                     !fstr(e, "webpage_url").empty())) {
                    std::string eurl = fstr(e, "url").empty()
                                           ? fstr(e, "webpage_url")
                                           : fstr(e, "url");
                    std::string ie_key = fstr(e, "ie_key");
                    Value url_result = Value::object(
                        {{"_type", Value("url")}, {"url", Value(eurl)}});
                    if (!ie_key.empty())
                        url_result.set("ie_key", Value(ie_key));
                    e = url_result;
                }
                rc |= process_info(e, r.extractor, "", opts, deps, ctx, out,
                                   err, depth + 1);
            } catch (const std::exception& ex) {
                err << "ERROR: " << ex.what() << "\n";
                rc = 1;
            }
        }
        return rc;
    }
    return process_video(r.info, r.extractor, opts, deps, out, err);
}

}  // namespace

std::optional<std::shared_ptr<YoutubeDLCookieJar>> load_cli_cookies(
    const CliOptions& opts) {
    if (opts.cookies_file.empty() && opts.cookies_from_browser.empty())
        return std::nullopt;
    auto jar = std::make_shared<YoutubeDLCookieJar>();
    if (!opts.cookies_from_browser.empty()) {
        // SPEC: BROWSER[+KEYRING][:PROFILE][::CONTAINER] (yt-dlp syntax).
        std::string spec_str = opts.cookies_from_browser;
        std::optional<std::string> profile, keyring, container;
        if (size_t p = spec_str.find("::"); p != std::string::npos) {
            container = spec_str.substr(p + 2);
            spec_str = spec_str.substr(0, p);
        }
        std::string browser = spec_str;
        if (size_t p = spec_str.find(':'); p != std::string::npos) {
            browser = spec_str.substr(0, p);
            profile = spec_str.substr(p + 1);
        }
        if (size_t p = browser.find('+'); p != std::string::npos) {
            keyring = browser.substr(p + 1);
            browser = browser.substr(0, p);
        }
        BrowserSpec spec = parse_browser_specification(
            lower(browser), profile, keyring, container);
        // Counts only (incl. undecryptable cookies); never values.
        Logger logger;
        logger.info_fn = [](const std::string& m) {
            std::cerr << "[cookies] " << m << "\n";
        };
        logger.warning_fn = [](const std::string& m) {
            std::cerr << "WARNING: " << m << "\n";
        };
        YoutubeDLCookieJar browser_jar = extract_cookies_from_browser(
            lower(spec.browser_name), spec.profile, logger, spec.keyring,
            spec.container);
        for (const auto& cookie : browser_jar.cookies())
            jar->set_cookie(cookie);
    }
    if (!opts.cookies_file.empty()) {
        jar->set_filename(opts.cookies_file);
        std::error_code ec;
        if (std::filesystem::exists(opts.cookies_file, ec)) {
            try {
                jar->load(opts.cookies_file);
            } catch (const std::exception& ex) {
                throw std::runtime_error("could not load cookies from '" +
                                         opts.cookies_file + "': " + ex.what());
            }
        }
        // Missing file: start empty, save_cli_cookies creates it
        // (yt-dlp --cookies behaviour).
    }
    return jar;
}

void save_cli_cookies(const CliOptions& opts,
                      const std::shared_ptr<YoutubeDLCookieJar>& jar) {
    if (opts.cookies_file.empty() || !jar) return;
    try {
        jar->save(opts.cookies_file);
    } catch (const std::exception& ex) {
        throw std::runtime_error("could not save cookies to '" +
                                 opts.cookies_file + "': " + ex.what());
    }
}

CliDeps make_default_cli_deps(
    const std::string& user_agent,
    std::shared_ptr<YoutubeDLCookieJar> cookie_jar) {
    HttpOptions http_opts;
    http_opts.user_agent = user_agent;
    http_opts.cookie_jar = cookie_jar;
    // One session so cookies set during extraction reach downloads.
    auto session = std::make_shared<HttpSession>(http_opts);
    CliDeps deps;
    deps.cookie_jar = session->cookie_jar();
    deps.fetch = session->fetcher();
    deps.download_file = [session](
                             const std::string& url,
                             const std::map<std::string, std::string>& headers,
                             const std::string& path,
                             const std::function<void(std::int64_t,
                                                      std::int64_t)>& progress) {
        return session->download_file(url, headers, path, progress);
    };
    deps.download_file_sized = [session](
                                   const std::string& url,
                                   const std::map<std::string, std::string>&
                                       headers,
                                   const std::string& path,
                                   const std::function<void(std::int64_t,
                                                            std::int64_t)>&
                                       progress,
                                   std::int64_t expected_size) {
        return session->download_file(url, headers, path, progress,
                                      expected_size);
    };
    deps.download_stream = [session](
                               const std::string& url,
                               const std::map<std::string, std::string>&
                                   headers,
                               const std::function<bool(const char*, size_t)>&
                                   sink,
                               const std::function<void(std::int64_t,
                                                        std::int64_t)>&
                                   progress,
                               std::int64_t expected_size) {
        return session->download_stream(url, headers, sink, progress,
                                        expected_size);
    };
    deps.fetch_latest_release = []() -> std::optional<std::string> {
        HttpOptions o;
        o.timeout_sec = 2;
        o.connect_timeout_sec = 2;
        o.retries = 1;
        HttpSession check_session(o);
        return check_session.get_bytes(
            "https://api.github.com/repos/kubobeem/ytdlp.cpp/"
            "releases/latest",
            {{"Accept", "application/vnd.github+json"},
             {"User-Agent", "ytdlp-cpp/" + cli_version()}});
    };
    deps.get_bytes = [session](
                         const std::string& url,
                         const std::map<std::string, std::string>& headers) {
        return session->get_bytes(url, headers);
    };
    return deps;
}

namespace {
int run_cli_inner(const std::vector<std::string>& args, const CliDeps& deps,
                  std::ostream& out, std::ostream& err);
#if defined(_WIN32)
struct CliJob {
    const std::vector<std::string>* args;
    const CliDeps* deps;
    std::ostream* out;
    std::ostream* err;
    int rc = 1;
};
inline thread_local bool cli_in_worker = false;
DWORD WINAPI cli_thread_entry(void* p) {
    cli_in_worker = true;
    auto* job = static_cast<CliJob*>(p);
    try {
        job->rc = run_cli_inner(*job->args, *job->deps, *job->out, *job->err);
    } catch (...) {
        job->rc = 1;
    }
    return 0;
}
#endif
}  // namespace

int run_cli(const std::vector<std::string>& args, const CliDeps& deps,
            std::ostream& out, std::ostream& err) {
#if defined(__unix__) || defined(__APPLE__)
    // libstdc++ std::regex matching is recursive (roughly one stack
    // frame per character a greedy quantifier consumes) and
    // stack-overflows (segfault) on large pages -- observed on a
    // 439 KiB TikTok page. Measured 2026-12-25: a greedy pattern
    // over 439 KiB of text needs between 128 and 256 MiB of stack
    // (~0.5 KiB per character), so the default 8 MiB main-thread
    // stack dies on ~16 KiB of greedy run. Since 2026-12-26 the
    // central extractor regex path (PyRegex: _search_regex,
    // findall, valid-URL dispatch) runs on a linear-time Pike VM
    // (linear_regex.hpp), backreference patterns on a
    // step-budgeted backtracking VM, and the worst webpage-wide
    // shapes (data-html, ld+json, iframe src, WebVTT lines) are
    // hand scans, so those no longer recurse at all. What remains
    // on std::regex is the direct sregex_iterator / regex_search
    // sites in individual extractors and core helpers, many over
    // webpage-sized input. Until those are converted too, the
    // whole CLI runs on a thread with a 512 MiB stack, covering a
    // ~1 MiB greedy run. That reservation is virtual address
    // space only: pages are committed on first touch, so RSS
    // grows only by the depth actually reached (a few KiB for
    // ordinary runs). YTDLP_CPP_NO_BIG_STACK (any value) opts out
    // of this thread and of run_with_regex_stack's sized threads
    // (e.g. for address-space-constrained environments), at the
    // risk of the segfault above. If no worker thread can be
    // created at all, fail loudly instead of silently running on
    // the small default stack.
    static thread_local bool in_worker = false;
    if (!in_worker && !std::getenv("YTDLP_CPP_NO_BIG_STACK")) {
        struct Job {
            const std::vector<std::string>* args;
            const CliDeps* deps;
            std::ostream* out;
            std::ostream* err;
            int rc = 1;
        } job{&args, &deps, &out, &err, 1};
        auto entry = [](void* p) -> void* {
            in_worker = true;
            auto* job = static_cast<Job*>(p);
            try {
                job->rc = run_cli_inner(*job->args, *job->deps, *job->out,
                                        *job->err);
            } catch (...) {
                job->rc = 1;
            }
            return nullptr;
        };
        // Smaller stacks still beat the default; only give up
        // when no worker thread can be created at all.
        for (size_t stack_size :
             {size_t(512) << 20, size_t(128) << 20, size_t(32) << 20}) {
            pthread_attr_t attr;
            if (pthread_attr_init(&attr) != 0) continue;
            pthread_attr_setstacksize(&attr, stack_size);
            pthread_t thread;
            bool created =
                pthread_create(&thread, &attr, entry, &job) == 0;
            pthread_attr_destroy(&attr);
            if (created) {
                pthread_join(thread, nullptr);
                return job.rc;
            }
        }
        err << "ERROR: cannot create a worker thread with a large "
               "enough stack; set YTDLP_CPP_NO_BIG_STACK=1 to run "
               "on the default stack at the risk of crashing on "
               "large pages\n";
        return 1;
    }
#elif defined(_WIN32)
    // Same 512 MiB stack as the POSIX branch above (Windows'
    // default thread stack is ~1 MiB, even easier to overflow
    // with recursive std::regex). dwStackSize is a reservation;
    // pages commit on touch. YTDLP_CPP_NO_BIG_STACK opts out.
    if (!cli_in_worker && !std::getenv("YTDLP_CPP_NO_BIG_STACK")) {
        CliJob job{&args, &deps, &out, &err, 1};
        for (size_t stack_size :
             {size_t(512) << 20, size_t(128) << 20, size_t(32) << 20}) {
            HANDLE thread = CreateThread(nullptr, stack_size,
                                         cli_thread_entry, &job,
                                         STACK_SIZE_PARAM_IS_A_RESERVATION,
                                         nullptr);
            if (thread) {
                WaitForSingleObject(thread, INFINITE);
                CloseHandle(thread);
                return job.rc;
            }
        }
        err << "ERROR: cannot create a worker thread with a large "
               "enough stack; set YTDLP_CPP_NO_BIG_STACK=1 to run "
               "on the default stack at the risk of crashing on "
               "large pages\n";
        return 1;
    }
#endif
    return run_cli_inner(args, deps, out, err);
}

namespace {
int run_cli_inner(const std::vector<std::string>& args, const CliDeps& deps,
                  std::ostream& out, std::ostream& err) {
    CliParseResult parsed = parse_cli_args(args);
    if (!parsed.options) {
        err << "ERROR: " << parsed.error << "\n\n" << cli_help_text();
        return 2;
    }
    const CliOptions& opts = *parsed.options;
    if (opts.help) {
        out << cli_help_text();
        return 0;
    }
    if (opts.version) {
        out << cli_version_text() << "\n";
        return 0;
    }
    if (opts.urls.empty()) {
        err << "ERROR: no URL given\n\n" << cli_help_text();
        return 2;
    }
    maybe_warn_outdated(opts, deps, err);
    int rc = 0;
    for (const std::string& raw_url : opts.urls) {
        std::string url_error;
        auto url = normalize_url(raw_url, &url_error);
        if (!url) {
            err << "ERROR: " << url_error << "\n";
            rc = 1;
            continue;
        }
        try {
            ExtractContext ctx = make_context(
                deps.fetch, Value::object({}),
                [&err](const std::string& msg) {
                    err << "WARNING: " << msg << "\n";
                },
                [&err](const std::string& msg) { err << msg << "\n"; });
            std::string extractor;
            if (InfoExtractor* ie = find_extractor(*url))
                extractor = ie->ie_key();
            Value info = extract_url(*url, ctx);
            rc |= process_info(info, extractor, *url, opts, deps, ctx, out,
                               err, 0);
        } catch (const UnsupportedError& ex) {
            err << "ERROR: " << ex.what() << "\n";
            rc = 1;
        } catch (const std::exception& ex) {
            std::string msg = ex.what();
            err << "ERROR: " << (msg.empty() ? "extraction failed" : msg)
                << "\n";
            // Login/age/bot restrictions: point at the cookie options
            // (or at stale cookies when they were already supplied).
            std::string low = lower(msg);
            bool restricted =
                low.find("sign in") != std::string::npos ||
                low.find("age") != std::string::npos ||
                low.find("private video") != std::string::npos ||
                low.find("members-only") != std::string::npos ||
                low.find("members only") != std::string::npos ||
                low.find("not a bot") != std::string::npos ||
                low.find("login") != std::string::npos;
            if (restricted) {
                if (opts.cookies_file.empty() &&
                    opts.cookies_from_browser.empty())
                    err << "Hint: this content may require a logged-in "
                           "session. Pass cookies from your browser with "
                           "--cookies-from-browser chrome (or firefox), "
                           "or a Netscape cookies.txt with --cookies "
                           "FILE.\n";
                else
                    err << "Hint: cookies were supplied but the site "
                           "still refused; they may be expired or from "
                           "an account without access. Re-export fresh "
                           "cookies and retry.\n";
            }
            rc = 1;
        } catch (...) {
            err << "ERROR: unknown extraction failure for " << raw_url << "\n";
            rc = 1;
        }
    }
    return rc;
}

}  // namespace

}  // namespace ytdlp
