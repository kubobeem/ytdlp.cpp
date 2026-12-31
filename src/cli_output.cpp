// Output templates/paths, format selection, display tables, HLS parsing.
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
#include "utils_misc.hpp"
#include "utils_errors.hpp"


namespace ytdlp {
using namespace cli_detail;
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

namespace cli_detail {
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
// With --restrict-filenames the value additionally goes
// through upstream sanitize_filename(restricted=true):
// ASCII-only, no spaces or '&'.
std::string sanitize_metadata_value(std::string val, bool restrict) {
    if (val.size() > kMaxMetadataValue) val.resize(kMaxMetadataValue);
    if (restrict) val = sanitize_filename(val, true);
    for (char& c : val) {
        unsigned char u = static_cast<unsigned char>(c);
        if (c == '/' || c == '\\' || u < 0x20 || u == 0x7f) c = '_';
    }
    if (val == "." || val == "..") return "_";
    return val;
}
std::string expand_output_template_impl(const std::string& tmpl,
                                        const Value& info,
                                        const Value& format,
                                        bool restrict);
}  // namespace cli_detail

std::string expand_output_template(const std::string& tmpl, const Value& info,
                                   const Value& format) {
    return cli_detail::expand_output_template_impl(tmpl, info, format,
                                                   false);
}

namespace cli_detail {
std::string expand_output_template_impl(const std::string& tmpl,
                                        const Value& info,
                                        const Value& format,
                                        bool restrict) {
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
        if (conv == 's') val = sanitize_metadata_value(std::move(val), restrict);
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
}  // namespace cli_detail

namespace cli_detail {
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

// --no-windows-filenames: upstream sanitizes only minimally
// (the '/' in a field value). The traversal boundary is not
// loosened: separators, control bytes, "."/".." and Windows
// device names are still neutralized, and the component is
// still length-capped; other punctuation (':', '*', ...) is
// kept as upstream keeps it on POSIX.
std::string sanitize_component_minimal(const std::string& s) {
    std::string out;
    for (unsigned char c : s) {
        if (c < 0x20 || c == 0x7f || c == '/' || c == '\\')
            out += '_';
        else
            out += static_cast<char>(c);
    }
    if (out.empty() || out == "." || out == "..") return "_";
    std::string stem = lower(out.substr(0, out.find('.')));
    static const char* reserved[] = {"con", "prn", "aux", "nul",
                                     "conin$", "conout$", "clock$"};
    for (const char* r : reserved)
        if (stem == r) { out = "_" + out; break; }
    if ((stem.size() == 4 &&
         (stem.compare(0, 3, "com") == 0 ||
          stem.compare(0, 3, "lpt") == 0) &&
         std::isdigit(static_cast<unsigned char>(stem[3]))))
        out = "_" + out;
    if (out.size() > 200) {
        size_t cut = 200;
        while (cut > 0 &&
               (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80)
            --cut;
        out = out.substr(0, cut);
    }
    return out.empty() ? "_" : out;
}

// --trim-filenames: upstream trims the whole prepared
// filename (template directories included, --paths home not
// yet joined) to LENGTH code points before the last two
// dot-separated extensions.
std::string trim_filename(const std::string& filename, long length) {
    std::vector<std::string> ext;
    std::string rest = filename;
    for (int k = 0; k < 2; ++k) {
        size_t dot = rest.rfind('.');
        if (dot == std::string::npos) break;
        ext.push_back(rest.substr(dot + 1));
        rest = rest.substr(0, dot);
    }
    std::reverse(ext.begin(), ext.end());
    size_t i = 0;
    long count = 0;
    while (i < rest.size() && count < length) {
        ++i;
        while (i < rest.size() &&
               (static_cast<unsigned char>(rest[i]) & 0xC0) == 0x80)
            ++i;
        ++count;
    }
    std::string out = rest.substr(0, i);
    for (const std::string& e : ext) {
        if (e.empty()) continue;
        if (!out.empty()) out += '.';
        out += e;
    }
    return out;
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
                            const Value& format, const CliOptions* opts) {
    bool restrict = opts && opts->restrict_filenames;
    bool minimal = opts && opts->windows_filenames &&
                   !*opts->windows_filenames && !restrict;
    std::string expanded =
        expand_output_template_impl(tmpl, info, format, restrict);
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
        else if (minimal) clean = sanitize_component_minimal(comp);
        else clean = sanitize_filename_component(comp);
        if (!out.empty() && out.back() != '/') out += '/';
        out += clean;
    }
    if (!expanded.empty() &&
        (expanded.back() == '/' || expanded.back() == '\\') &&
        !out.empty() && out.back() != '/')
        out += "/video";
    if (out.empty() || out.back() == '/') out += "video";
    if (opts && opts->trim_filenames > 0) {
        out = trim_filename(out, opts->trim_filenames);
        if (out.empty() || out.back() == '/') out += "video";
    }
    // --paths home: prepended unless the template already
    // produced an absolute/drive path (upstream ignores
    // --paths then) or stdout ("-").
    if (opts && out != "-" && !tmpl_absolute && !tmpl_drive) {
        auto it = opts->paths.find("home");
        if (it != opts->paths.end()) {
            std::string home = expand_path(trim(it->second));
            while (home.size() > 1 && home.back() == '/')
                home.pop_back();
            if (!home.empty() && home != ".") out = home + "/" + out;
        }
    }
    return out;
}

std::string effective_output_template(const CliOptions& opts) {
    const std::string& tmpl = opts.output_template;
    bool absolute = !tmpl.empty() && (tmpl[0] == '/' || tmpl[0] == '\\');
    bool drive = tmpl.size() >= 3 &&
                 is_drive_component(tmpl.substr(0, 2)) &&
                 (tmpl[2] == '/' || tmpl[2] == '\\');
    auto it = opts.paths.find("home");
    if (absolute || drive || it == opts.paths.end()) return tmpl;
    std::string home = expand_path(trim(it->second));
    while (home.size() > 1 && home.back() == '/') home.pop_back();
    if (home.empty() || home == ".") return tmpl;
    return home + "/" + tmpl;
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
}  // namespace cli_detail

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

namespace cli_detail {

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

}  // namespace cli_detail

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
    std::string id = sanitize_log_text(fstr(info, "id"));
    std::string title = sanitize_log_text(fstr(info, "title"));
    out += "[" +
           (extractor.empty() ? std::string("Generic")
                              : sanitize_log_text(extractor)) +
           "] ";
    if (!id.empty()) out += id + ": ";
    out += title.empty() ? "(no title)" : title;
    out += "\n";
    auto line = [&](const char* label, const std::string& val) {
        if (!val.empty())
            out += std::string("  ") + label + ": " +
                   sanitize_log_text(val) + "\n";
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
            desc += ", best: " +
                    sanitize_log_text(fstr(*best, "format_id")) + " " +
                    sanitize_log_text(fstr(*best, "ext"));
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
    std::string out = "Available formats for " +
                      sanitize_log_text(fstr(info, "id")) + ":\n";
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
                              ? std::to_string(static_cast<long long>(std::min(fnum(f, "tbr"), 9.0e18))) + "k"
                              : "";
        rows.push_back({{sanitize_log_text(fstr(f, "format_id")),
                         sanitize_log_text(fstr(f, "ext")), res, fps, size,
                         tbr, sanitize_log_text(format_protocol(f)),
                         sanitize_log_text(fstr(f, "vcodec")),
                         sanitize_log_text(fstr(f, "acodec")),
                         sanitize_log_text(fstr(f, "format_note"))}});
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

namespace cli_detail {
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
}  // namespace cli_detail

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
            try {
                // Clamp like the HLS downloader (2^62): seq+i in
                // the IV derivation overflowed at LLONG_MAX.
                long long seq = std::stoll(trim(line.substr(22)));
                if (seq >= 0 && seq <= 4611686018427387904LL)
                    pl.media_sequence = seq;
            } catch (...) {}
        } else if (line == "#EXT-X-ENDLIST") {
            pl.ended = true;
        }
    }
    return pl;
}


}  // namespace ytdlp
