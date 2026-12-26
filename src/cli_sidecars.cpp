// Subtitle / thumbnail sidecars for the CLI. See cli_sidecars.hpp.
#include "cli_sidecars.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <regex>
#include <set>
#include <utility>

#if defined(__unix__) || defined(__APPLE__)
#include <csignal>
#include <fcntl.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#if defined(__linux__)
#include <sys/syscall.h>
#endif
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

bool is_symlink_path(const std::string& path) {
    std::error_code ec;
    return std::filesystem::is_symlink(path, ec);
}
bool exists_path(const std::string& path) {
    std::error_code ec;
    return std::filesystem::exists(path, ec);
}
void remove_quiet(const std::string& path) {
    std::error_code ec;
    std::filesystem::remove(path, ec);
}

// Write `data` to `path` without following a pre-planted symlink.
bool write_file_no_follow(const std::string& path, const std::string& data) {
    if (is_symlink_path(path)) return false;
#if defined(__unix__) || defined(__APPLE__)
    int fd = ::open(path.c_str(), O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW,
                    0644);
    if (fd < 0) return false;
    size_t off = 0;
    while (off < data.size()) {
        ssize_t n = ::write(fd, data.data() + off, data.size() - off);
        if (n <= 0) {
            ::close(fd);
            return false;
        }
        off += static_cast<size_t>(n);
    }
    return ::close(fd) == 0;
#else
    std::ofstream fp(path, std::ios::binary | std::ios::trunc);
    fp << data;
    fp.close();
    return static_cast<bool>(fp);
#endif
}

std::map<std::string, std::string> sidecar_headers(const Value& info,
                                                   const Value& entry) {
    std::map<std::string, std::string> headers;
    for (const Value* src : {&info, &entry}) {
        const Value* h = src->find("http_headers");
        if (!h || !h->is_object()) continue;
        for (const auto& [k, v] : h->as_object())
            if (v.is_string()) headers[k] = v.as_string();
    }
    return headers;
}

bool http_url(const std::string& url) {
    std::string u = lower(url.substr(0, 8));
    return u.rfind("http://", 0) == 0 || u.rfind("https://", 0) == 0;
}

// Download url to path via the CLI deps (cookies/redirects are the
// deps' business). Refuses non-HTTP(S) URLs and symlink targets.
bool download_sidecar(const Value& info, const Value& entry,
                      const std::string& path, const CliDeps& deps) {
    std::string url = fstr(entry, "url");
    if (!http_url(url) || is_symlink_path(path) || !deps.download_file)
        return false;
    std::optional<std::int64_t> bytes;
    try {
        bytes = deps.download_file(
            url, sidecar_headers(info, entry), path,
            [](std::int64_t, std::int64_t) {});
    } catch (...) {
        bytes = std::nullopt;
    }
    if (!bytes) {
        remove_quiet(path);
        return false;
    }
    return true;
}

// ---- ffmpeg runner -------------------------------------------------
// A local path handed to ffmpeg must not be reinterpreted as a
// protocol or an option (same rule as cli.cpp).
std::string ffmpeg_local_path(const std::string& path) {
    if (path.empty()) return path;
    if (path.find('/') != std::string::npos ||
        path.find('\\') != std::string::npos)
        return path;
    if (path[0] == '-' || path.find(':') != std::string::npos)
        return "./" + path;
    return path;
}

bool run_ffmpeg(const std::vector<std::string>& args) {
    std::vector<std::string> full = {"ffmpeg", "-y", "-loglevel", "error"};
    full.insert(full.end(), args.begin(), args.end());
#if defined(__unix__) || defined(__APPLE__)
    std::vector<char*> argv;
    for (auto& a : full) argv.push_back(a.data());
    argv.push_back(nullptr);
    pid_t pid = fork();
    if (pid < 0) return false;
    if (pid == 0) {
        std::signal(SIGPIPE, SIG_DFL);
#if defined(__linux__) && defined(SYS_close_range)
        ::syscall(SYS_close_range, 3u, ~0u, 0u);
#endif
        execvp("ffmpeg", argv.data());
        _exit(127);
    }
    int status = 0;
    pid_t r;
    do {
        r = waitpid(pid, &status, 0);
    } while (r < 0 && errno == EINTR);
    return r == pid && WIFEXITED(status) && WEXITSTATUS(status) == 0;
#elif defined(_WIN32)
    std::string cmdline;
    for (const auto& a : full) {
        if (!cmdline.empty()) cmdline += ' ';
        cmdline += '"';
        for (char c : a) {
            if (c == '"' || c == '\\') cmdline += '\\';
            cmdline += c;
        }
        cmdline += '"';
    }
    STARTUPINFOA si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    std::vector<char> buf(cmdline.begin(), cmdline.end());
    buf.push_back('\0');
    if (!CreateProcessA(nullptr, buf.data(), nullptr, nullptr, FALSE, 0,
                        nullptr, nullptr, &si, &pi))
        return false;
    WaitForSingleObject(pi.hProcess, INFINITE);
    DWORD code = 1;
    GetExitCodeProcess(pi.hProcess, &code);
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    return code == 0;
#else
    (void)full;
    return false;
#endif
}

bool ffmpeg_convert(const std::string& in_path, const std::string& out_path,
                    const std::vector<std::string>& extra = {}) {
    if (is_symlink_path(out_path)) return false;
    std::vector<std::string> args = {"-i", ffmpeg_local_path(in_path)};
    args.insert(args.end(), extra.begin(), extra.end());
    args.push_back(ffmpeg_local_path(out_path));
    std::error_code ec;
    if (run_ffmpeg(args) && std::filesystem::file_size(out_path, ec) > 0 &&
        !ec)
        return true;
    remove_quiet(out_path);
    return false;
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
    if (opts.write_subs || opts.embed_subs) add("subtitles", true);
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
    // Default: first English manual track, else first English, else
    // first manual, else first available (yt-dlp's chain).
    auto first_matching = [&](const std::vector<std::string>& langs,
                              bool english) -> std::string {
        for (const auto& lang : langs)
            if (!english || lower(lang) == "en" ||
                lower(lang).rfind("en-", 0) == 0)
                return lang;
        return "";
    };
    for (const auto& candidate :
         {first_matching(av.manual_langs, true),
          first_matching(av.langs, true), first_matching(av.manual_langs, false),
          first_matching(av.langs, false)})
        if (!candidate.empty()) return {candidate};
    return {};
}

const Value* pick_sub_format(const Value& formats, const std::string& query,
                             bool* matched) {
    const auto& arr = formats.as_array();
    *matched = true;
    std::vector<std::string> preference;
    size_t pos = 0;
    while (pos <= query.size()) {
        size_t slash = query.find('/', pos);
        std::string part = lower(trim(query.substr(pos, slash - pos)));
        if (!part.empty()) preference.push_back(part);
        if (slash == std::string::npos) break;
        pos = slash + 1;
    }
    if (preference.empty()) preference.push_back("best");
    for (const auto& ext : preference) {
        if (ext == "best") return &arr.back();
        for (auto it = arr.rbegin(); it != arr.rend(); ++it)
            if (lower(fstr(*it, "ext")) == ext) return &*it;
    }
    *matched = false;
    return &arr.back();
}

bool convertible_sub_ext(const std::string& ext) {
    return ext == "vtt" || ext == "srt" || ext == "ass" || ext == "ssa";
}

int write_subtitles(const Value& info, const std::string& media_path,
                    const CliOptions& opts, const CliDeps& deps,
                    std::ostream& out, std::ostream& err, SidecarFiles* files) {
    if (!opts.write_subs && !opts.write_auto_subs && !opts.embed_subs)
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
        if (!matched)
            err << "WARNING: no subtitle format matching \""
                << opts.sub_format << "\" for language " << lang
                << ", using " << ext << "\n";
        std::string path =
            stem + "." + sanitize_token(lang) + "." + ext;
        if (exists_path(path) && !opts.force_overwrites) {
            out << "[info] Video subtitle " << lang << "." << ext
                << " is already present\n";
        } else {
            out << "[info] Writing video subtitles to: " << path << "\n";
            bool ok = false;
            const Value* data = entry->find("data");
            if (data && data->is_string())
                ok = write_file_no_follow(path, data->as_string());
            else
                ok = download_sidecar(info, *entry, path, deps);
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
                if (ffmpeg_convert(path, converted)) {
                    remove_quiet(path);
                    path = converted;
                    ext = convert;
                    out << "[SubtitlesConvertor] Converting subtitles to "
                        << path << "\n";
                } else {
                    err << "WARNING: subtitle conversion to " << convert
                        << " failed (is ffmpeg installed?); keeping " << path
                        << "\n";
                }
            }
        }
        files->subtitles.push_back({lang, ext, path});
    }
    return rc;
}

// ---- thumbnails ------------------------------------------------------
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
                     SidecarFiles* files) {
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
    // Best = largest area; ties keep the later entry (extractors
    // list thumbnails in ascending preference order).
    const Value* best = usable.back();
    double best_area = -1;
    for (const Value* t : usable) {
        double area = fnum(*t, "width") * fnum(*t, "height");
        if (area >= best_area) {
            best_area = area;
            best = t;
        }
    }
    std::vector<const Value*> wanted =
        opts.write_all_thumbnails ? usable : std::vector<const Value*>{best};
    std::string stem = stem_of(media_path);
    std::string convert = lower(opts.convert_thumbnails);
    int rc = 0;
    for (size_t i = 0; i < wanted.size(); ++i) {
        const Value& thumb = *wanted[i];
        std::string ext = thumbnail_ext(thumb);
        std::string path = stem + ".";
        if (opts.write_all_thumbnails && wanted.size() > 1) {
            std::string id = sanitize_token(fstr(thumb, "id"));
            path += (id.empty() ? std::to_string(i) : id) + ".";
        }
        path += ext;
        if (exists_path(path) && !opts.force_overwrites) {
            out << "[info] Video thumbnail is already present: " << path
                << "\n";
        } else {
            out << "[info] Writing video thumbnail to: " << path << "\n";
            if (!download_sidecar(info, thumb, path, deps)) {
                err << "WARNING: unable to download video thumbnail\n";
                if (!opts.write_all_thumbnails) rc = 1;
                continue;
            }
        }
        if (!convert.empty() && convert != "none" && convert != ext &&
            !(convert == "jpg" && ext == "jpeg")) {
            std::string converted = stem_of(path) + "." + convert;
            if (converted != path && ffmpeg_convert(path, converted)) {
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

std::string lang_metadata(const std::string& lang) {
    std::string code;
    for (char c : lower(lang)) {
        if (c == '-' || c == '_') break;
        if (std::isalpha(static_cast<unsigned char>(c))) code += c;
    }
    if (code.size() > 3) code.resize(3);
    // ffmpeg wants ISO 639-2 for stream language metadata; a bare
    // 2-letter code is silently dropped by the mp4 muxer.
    static const std::map<std::string, std::string> kIso639 = {
        {"en", "eng"}, {"ja", "jpn"}, {"de", "deu"}, {"fr", "fra"},
        {"es", "spa"}, {"pt", "por"}, {"it", "ita"}, {"ko", "kor"},
        {"zh", "zho"}, {"ru", "rus"}, {"ar", "ara"}, {"hi", "hin"},
        {"nl", "nld"}, {"pl", "pol"}, {"tr", "tur"}, {"id", "ind"},
        {"vi", "vie"}, {"th", "tha"}, {"uk", "ukr"}, {"sv", "swe"},
    };
    auto it = kIso639.find(code);
    return it != kIso639.end() ? it->second : code;
}

}  // namespace

bool sidecars_requested(const CliOptions& opts) {
    return opts.write_subs || opts.write_auto_subs || opts.embed_subs ||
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
    size_t i = 0;
    for (const auto& t : thumbs->as_array()) {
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
                   SidecarFiles* files) {
    SidecarFiles local;
    if (!files) files = &local;
    int rc = write_subtitles(info, media_path, opts, deps, out, err, files);
    rc |= write_thumbnails(info, media_path, opts, deps, out, err, files);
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
    if (is_symlink_path(media_path)) {
        err << "ERROR: refusing to embed into a symlinked file: "
            << media_path << "\n";
        return 1;
    }
    std::string container = ext_of(media_path);
    static const std::set<std::string> kSubContainers = {
        "mp4", "mov", "m4a", "mkv", "mka", "webm"};
    static const std::set<std::string> kThumbContainers = {
        "mp4", "mov", "m4a", "mkv", "mka", "mp3", "flac", "ogg", "opus"};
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

    std::vector<SubtitleFile> subs;
    if (want_subs)
        for (const auto& sub : files.subtitles) {
            if (sub.ext == "json" || sub.ext.rfind("json", 0) == 0 ||
                sub.ext.rfind("srv", 0) == 0) {
                err << "WARNING: " << sub.ext
                    << " subtitles cannot be embedded (use --sub-format "
                       "vtt or --convert-subs srt)\n";
                continue;
            }
            subs.push_back(sub);
        }
    want_subs = !subs.empty();
    if (!want_subs && !want_thumb) return 0;

    // mp4-family cover art wants JPEG; convert other formats first.
    std::string thumb_path = files.thumbnail;
    std::string thumb_tmp;
    if (want_thumb &&
        (container == "mp4" || container == "mov" || container == "m4a" ||
         container == "mp3")) {
        std::string ext = ext_of(thumb_path);
        if (ext != "jpg" && ext != "jpeg") {
            thumb_tmp = stem_of(media_path) + ".embed-thumb.jpg";
            if (ffmpeg_convert(thumb_path, thumb_tmp))
                thumb_path = thumb_tmp;
            else
                thumb_tmp.clear();
        }
    }

    std::string tmp_path = stem_of(media_path) + ".embed-tmp." + container;
    auto build_args = [&](bool with_disposition) {
        std::vector<std::string> args = {"-i", ffmpeg_local_path(media_path)};
        for (const auto& sub : subs)
            args.insert(args.end(), {"-i", ffmpeg_local_path(sub.path)});
        if (want_thumb)
            args.insert(args.end(), {"-i", ffmpeg_local_path(thumb_path)});
        args.insert(args.end(), {"-map", "0"});
        for (size_t i = 0; i < subs.size(); ++i)
            args.insert(args.end(),
                        {"-map", std::to_string(i + 1) + ":0"});
        if (want_thumb)
            args.insert(args.end(),
                        {"-map", std::to_string(subs.size() + 1) + ":0"});
        args.insert(args.end(), {"-c", "copy"});
        if (want_subs) {
            std::string codec = "copy";
            if (container == "mp4" || container == "mov" ||
                container == "m4a")
                codec = "mov_text";
            else if (container == "webm")
                codec = "webvtt";
            args.insert(args.end(), {"-c:s", codec});
            for (size_t i = 0; i < subs.size(); ++i) {
                std::string code = lang_metadata(subs[i].lang);
                if (!code.empty())
                    args.insert(args.end(),
                                {"-metadata:s:s:" + std::to_string(i),
                                 "language=" + code});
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
        args.push_back(ffmpeg_local_path(tmp_path));
        return args;
    };

    out << "[Embed" << (want_subs && want_thumb ? "Subtitle+Thumbnail"
                        : want_subs             ? "Subtitle"
                                                : "Thumbnail")
        << "] Embedding into \"" << media_path << "\"\n";
    bool ok = false;
    if (!is_symlink_path(tmp_path)) {
        ok = run_ffmpeg(build_args(true));
        std::error_code ec;
        if (!ok || std::filesystem::file_size(tmp_path, ec) == 0 || ec) {
            remove_quiet(tmp_path);
            ok = run_ffmpeg(build_args(false));
            ec.clear();
            if (std::filesystem::file_size(tmp_path, ec) == 0 || ec)
                ok = false;
        }
    }
    if (!thumb_tmp.empty()) remove_quiet(thumb_tmp);
    if (!ok) {
        remove_quiet(tmp_path);
        err << "ERROR: embedding failed (is ffmpeg installed?); original "
               "file and sidecars kept\n";
        return 1;
    }
    std::error_code ec;
    std::filesystem::rename(tmp_path, media_path, ec);
    if (ec) {
        // Cross-device or Windows replace semantics: copy over.
        std::filesystem::copy_file(
            tmp_path, media_path,
            std::filesystem::copy_options::overwrite_existing, ec);
        remove_quiet(tmp_path);
        if (ec) {
            err << "ERROR: could not replace " << media_path
                << " with the embedded version\n";
            return 1;
        }
    }
    return 0;
}

}  // namespace ytdlp
