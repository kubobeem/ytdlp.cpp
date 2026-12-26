// Port of yt_dlp/postprocessor/ffmpeg.py (1,182 lines). See the header.
#include "pp_ffmpeg.hpp"

#include <algorithm>
#include <atomic>
#include <cctype>
#include <cmath>
#include <cstdio>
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
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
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
// written through.
int create_exclusive_file(const std::string& path) {
#ifndef _WIN32
    // 0666 so the claimed temp (and thus the renamed output)
    // carries the same umask-derived mode ffmpeg would create.
    int fd = ::open(path.c_str(),
                    O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
                    0666);
    if (fd < 0) return errno == EEXIST ? 0 : -1;
    return ::close(fd) == 0 ? 1 : -1;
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
std::string random_temp_sibling(const std::string& path) {
    static std::atomic<unsigned long long> counter{0};
    std::random_device rd;
    char buf[48];
    std::snprintf(buf, sizeof buf, ".tmp-%016llx%llu",
                  (unsigned long long)(((uint64_t)rd() << 32) | rd()),
                  counter.fetch_add(1, std::memory_order_relaxed));
    fs::path p(path);
    std::string ext = p.extension().string();
    std::string stem = path.substr(0, path.size() - ext.size());
    return stem + buf + ext;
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

unsigned long long next_temp_counter() {
    static std::atomic<unsigned long long> counter{0};
    return counter.fetch_add(1, std::memory_order_relaxed);
}

bool path_lexists(const std::string& path) {
    std::error_code ec;
    auto st = fs::symlink_status(path, ec);
    return !ec && st.type() != fs::file_type::not_found;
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
    // final rename is atomic. copy_file without overwrite_existing
    // refuses a pre-planted path/symlink; retry with a fresh name.
    std::string staging;
    TempFileGuard staging_guard;
    for (int attempt = 0; attempt < 100; ++attempt) {
        staging = to + ".replace-tmp-" + std::to_string(next_temp_counter());
        ec.clear();
        fs::copy_file(from, staging, ec);
        if (!ec) break;
        if (!path_lexists(staging)) {
            throw std::system_error(ec, "os.replace " + from + " -> " + to);
        }
        staging.clear();
    }
    if (staging.empty()) {
        throw std::system_error(
            std::make_error_code(std::errc::file_exists),
            "os.replace " + from + " -> " + to + ": no free staging name");
    }
    staging_guard.add(staging);
    ec.clear();
    fs::rename(staging, to, ec);
    if (ec && path_lexists(to)) {
        // Windows rename() will not replace an existing destination:
        // move it aside, rename staging in, restore on failure.
        std::string backup;
        for (int attempt = 0; attempt < 100; ++attempt) {
            std::string cand = to + ".replace-old-" + std::to_string(next_temp_counter());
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

}  // namespace

bool looks_like_ffmpeg_playlist(const std::string& path) {
    std::string p = path.rfind("file:", 0) == 0 ? path.substr(5) : path;
    if (p.empty() || p == "-" || p.rfind("pipe:", 0) == 0) return false;
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) return false;
    std::string head;
#ifndef _WIN32
    // O_NONBLOCK: never hang if the path was swapped for a FIFO
    // between the check above and the open.
    int fd = ::open(p.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat st {};
    if (::fstat(fd, &st) != 0 || !S_ISREG(st.st_mode)) {
        ::close(fd);
        return true;  // swapped under us: refuse the input
    }
    char buf[4096];
    ssize_t n;
    do {
        n = ::read(fd, buf, sizeof buf);
    } while (n < 0 && errno == EINTR);
    ::close(fd);
    if (n <= 0) return false;
    head.assign(buf, (size_t)n);
#else
    std::ifstream f(p, std::ios::binary);
    if (!f) return false;
    char buf[4096];
    f.read(buf, sizeof buf);
    head.assign(buf, (size_t)f.gcount());
    if (head.empty()) return false;
#endif
    size_t i = 0;
    if (head.size() >= 3 && (unsigned char)head[0] == 0xEF &&
        (unsigned char)head[1] == 0xBB && (unsigned char)head[2] == 0xBF)
        i = 3;  // UTF-8 BOM
    while (i < head.size() &&
           (head[i] == ' ' || head[i] == '\t' || head[i] == '\r' ||
            head[i] == '\n'))
        ++i;
    std::string s = head.substr(i);
    // HLS playlist / ffconcat spec: segment/file references are
    // followed as local paths under -protocol_whitelist file.
    if (starts_with(s, "#EXTM3U") || starts_with(s, "#EXT-X-") ||
        starts_with(s, "ffconcat version"))
        return true;
    // SDP session description (network endpoints in m=/c= lines).
    if (starts_with(s, "v=0") &&
        (s.size() == 3 || s[3] == '\n' || s[3] == '\r'))
        return true;
    // DASH manifest: BaseURL/SegmentTemplate references. Only the
    // <MPD element counts, so XML subtitles (TTML) stay allowed.
    if (!s.empty() && s[0] == '<' &&
        s.find("<MPD") != std::string::npos)
        return true;
    return false;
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
    std::string lower_mapping = lower_str(mapping);
    for (const std::string& pair : split_char(lower_mapping, '/')) {
        auto kv = split_char(pair, '>');
        std::string target;
        if (kv.size() == 1 || trim(kv[0]) == source) {
            target = trim(kv.back());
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
    std::ifstream f(path, std::ios::binary);
    if (!f) return std::nullopt;
    std::vector<uint8_t> head(32);
    f.read((char*)head.data(), (std::streamsize)head.size());
    head.resize((size_t)f.gcount());
    return imghdr_what_bytes(head);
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
    ProcessResult r = runner_(cmd, ProcessOptions{});
    if (r.returncode == -1) return std::nullopt;
    return r.stdout_text + r.stderr_text;
}

std::pair<std::optional<std::string>, FfmpegFeatures>
FFmpegPostProcessor::get_ffmpeg_version(const std::string& prog) {
    static std::map<std::string, std::optional<std::string>> version_cache;
    static std::map<std::string, FfmpegFeatures> features_cache;
    auto pit = paths_.find(prog);
    std::string path = pit == paths_.end() ? "" : pit->second;
    auto vit = version_cache.find(path);
    if (vit != version_cache.end()) {
        auto fit = features_cache.find(path);
        return {vit->second, fit == features_cache.end() ? FfmpegFeatures{} : fit->second};
    }
    auto out = exe_version_output(path, {"-bsfs"});
    std::optional<std::string> ver;
    if (out) {
        std::string v = detect_exe_version(*out);
        if (!v.empty()) ver = v;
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
    version_cache[path] = ver;
    FfmpegFeatures feats;
    if (prog == "ffmpeg" && out) {
        // libavformat runtime version: scan lines by hand (std::regex
        // has no (?m); the version line looks like
        // "  libavformat    61.  7.100 /  61.  7.100").
        std::optional<std::string> lavf_runtime;
        for (const std::string& line : split_char(*out, '\n')) {
            std::string t = trim(line);
            if (starts_with(t, "libavformat")) {
                size_t slash = t.find('/');
                if (slash != std::string::npos) {
                    std::string rt = trim(t.substr(slash + 1));
                    std::string digits;
                    for (char c : rt) {
                        if (std::isdigit((unsigned char)c) || c == '.') digits += c;
                    }
                    if (!digits.empty()) lavf_runtime = digits;
                }
                break;
            }
        }
        std::vector<std::string> lines = split_char(*out, '\n');
        bool has_setts = false;
        for (const auto& l : lines) {
            if (trim(l) == "setts") has_setts = true;
        }
        feats.fdk = out->find("--enable-libfdk-aac") != std::string::npos;
        feats.setts = has_setts;
        feats.needs_adtstoasc =
            is_outdated_version(lavf_runtime.value_or(""), "57.56.100", false);
        features_cache[path] = feats;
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
    // Reject playlist/manifest inputs before anything runs: the
    // HLS/concat/DASH demuxers follow embedded references to other
    // local files even under -protocol_whitelist file, so a
    // crafted download (e.g. an .m3u8 naming an absolute segment
    // path) would copy arbitrary local media into the output.
    // The one legitimate playlist input is our own validated
    // ffconcat spec, identified by its explicit `-f concat`.
    for (const auto& [path, opts] : input_path_opts) {
        if (!path) continue;
        bool own_concat_spec = false;
        for (size_t k = 0; k + 1 < opts.size(); ++k)
            if (opts[k] == "-f" && opts[k + 1] == "concat")
                own_concat_spec = true;
        if (!own_concat_spec && looks_like_ffmpeg_playlist(*path)) {
            throw FFmpegPostProcessorError(
                "Refusing to process a playlist/manifest file as media "
                "input: " +
                *path);
        }
    }
    check_version();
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
    // (temp, destination, temp mtime at claim time)
    std::vector<std::tuple<std::string, std::string, fs::file_time_type>>
        temp_outputs;
    TempFileGuard temp_guard;
    i = 0;
    for (const auto& [path, opts] : output_path_opts) {
        ++i;
        if (!path) continue;
        std::optional<std::string> effective = path;
        if (*path != "-" && path->rfind("pipe:", 0) != 0) {
            std::string tmp;
            for (int attempt = 0; attempt < 100; ++attempt) {
                std::string cand = random_temp_sibling(*path);
                int created = create_exclusive_file(cand);
                if (created == 1) {
                    tmp = cand;
                    break;
                }
                if (created < 0) break;
            }
            if (tmp.empty()) {
                throw FFmpegPostProcessorError(
                    "Unable to create a temporary output file for: " + *path);
            }
            std::error_code mec;
            auto claimed_mtime = fs::last_write_time(tmp, mec);
            temp_outputs.emplace_back(tmp, *path, claimed_mtime);
            temp_guard.add(tmp);
            effective = tmp;
        }
        auto a = make_args(effective, opts, "o", i);
        cmd.insert(cmd.end(), a.begin(), a.end());
    }
    write_debug("ffmpeg command line: " + shell_quote(cmd));
    ProcessOptions po;
    po.stdin_data = "";
    po.capture_stdout = true;
    po.capture_stderr = true;
    ProcessResult r = runner_(cmd, po);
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
    for (const auto& [tmp, dest, claimed_mtime] : temp_outputs) {
        if (path_lexists(tmp)) {
            // The temp must still be the single-link regular file
            // we claimed; if it was swapped for a symlink/FIFO/
            // hardlink during the run, do not rename it over the
            // destination (the guard removes the planted name).
            if (!is_single_link_regular(tmp)) {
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
    std::string keyframe_file = prepend_extension(filename, "keyframes.temp", std::nullopt);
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
    for (const auto& f : in_files) cleaned.push_back(validate_concat_path(f));
    validate_concat_opts(concat_opts);

    // Unique spec name: never follow a pre-planted symlink at the
    // predictable out_file + ".concat" path.
    std::string concat_file;
    for (int attempt = 0; attempt < 100; ++attempt) {
        std::string cand = out_file + ".concat";
        if (attempt) cand += "." + std::to_string(attempt);
        if (!path_lexists(cand)) {
            concat_file = cand;
            break;
        }
    }
    if (concat_file.empty())
        throw PostProcessingError("Unable to find a free concat spec filename for " + out_file);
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
    TempFileGuard link_guard;
    std::vector<std::string> entries;
    bool safe_mode = true;
    for (size_t i = 0; i < cleaned.size() && safe_mode; ++i) {
        fs::path target = fs::path(cleaned[i]).is_absolute()
                              ? fs::path(cleaned[i])
                              : concat_dir / cleaned[i];
        std::error_code ec;
        fs::path abs_target = fs::weakly_canonical(fs::absolute(target, ec), ec);
        if (ec) abs_target = target;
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
            std::string name = "ytdlp-concat-" + std::to_string(i) + "-" +
                               std::to_string(next_temp_counter()) + safe_ext;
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
    if (!safe_mode) entries = cleaned;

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
    real_run_ffmpeg(
        {{concat_file,
          {"-hide_banner", "-nostdin", "-f", "concat", "-safe", safe_mode ? "1" : "0"}}},
        {{out_file, out_flags}});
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
      mapping_(preferredcodec),
      preferredquality_(preferredquality),
      nopostoverwrites_(nopostoverwrites) {}

std::vector<std::string> FFmpegExtractAudioPP::quality_args(const std::string& codec) {
    if (!preferredquality_) return {};
    double q = *preferredquality_;
    if (q > 10) return {"-b:a", fmt_double(q, "%gk")};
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
    if (codec == "libfdk_aac") return {"-vbr", std::to_string((int)v)};
    return {"-q:a", fmt_double(v, "%g")};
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
    std::string extension, acodec;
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
        const ACodecInfo& ac = acodecs().at(*target_format);
        extension = ac.ext;
        acodec = ac.encoder.value_or("");
        more_opts = ac.opts;
        if (acodec == "aac" && features().fdk) {
            acodec = "libfdk_aac";
            more_opts = {};
        }
    }
    more_opts = std::vector<std::string>(more_opts);
    if (acodec != "copy") {
        more_opts = quality_args(acodec);
    }
    std::string temp_path = replace_extension(path, extension, source_ext);
    std::string new_path = temp_path;
    if (new_path == path) {
        if (acodec == "copy") {
            to_screen("Not converting audio " + orig_path + "; file is already in target format " +
                      *target_format);
            return {{}, info};
        }
        orig_path = prepend_extension(path, "orig", std::nullopt);
        temp_path = prepend_extension(path, "temp", std::nullopt);
    }
    if (nopostoverwrites_ && file_exists(new_path) && file_exists(orig_path)) {
        to_screen("Post-process file " + new_path + " exists, skipping");
        return {{}, info};
    }
    to_screen("Destination: " + new_path);
    TempFileGuard temp_guard;
    // Don't delete a pre-existing destination file on failure.
    if (!(temp_path == new_path && file_exists(temp_path))) temp_guard.add(temp_path);
    run_ffmpeg_audio(path, temp_path, acodec, more_opts);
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

std::pair<std::vector<std::string>, Value> FFmpegVideoConvertorPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, true)) return {{}, info};
    std::string filename = info.get_string("filepath");
    std::string source_ext = lower_str(info.get_string("ext"));
    auto [target_ext, skip_msg] = resolve_mapping(source_ext, mapping_);
    if (skip_msg) {
        to_screen("Not " + action_ + " media file \"" + filename + "\"; " + *skip_msg);
        return {{}, info};
    }
    std::string outpath = replace_extension(filename, *target_ext, source_ext);
    std::string action = action_ == "converting" ? "Converting" : "Remuxing";
    to_screen(action + " video from " + source_ext + " to " + *target_ext +
              "; Destination: " + outpath);
    run_ffmpeg(filename, outpath, options_for(*target_ext));
    info.set("filepath", Value(outpath));
    info.set("format", Value(*target_ext));
    info.set("ext", Value(*target_ext));
    return {{filename}, info};
}

FFmpegVideoRemuxerPP::FFmpegVideoRemuxerPP(PpYdl* ydl, const std::string& preferedformat,
                                           ProcessRunner runner)
    : FFmpegVideoConvertorPP(ydl, preferedformat, std::move(runner)) {
    action_ = "remuxing";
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
        if (!file_exists(fp)) {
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
    std::string temp_filename = prepend_extension(filename, "temp", std::nullopt);
    to_screen("Embedding subtitles in \"" + filename + "\"");
    TempFileGuard temp_guard(temp_filename);
    run_ffmpeg_multiple_files(input_files, temp_filename, opts);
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
        std::string lang = fmt->get_string("language");
        if (lang.size() == 3) {
            lang = lower_str(lang);
        } else {
            std::string l = iso639_short2long(lower_str(lang));
            lang = l.empty() ? lang : l;
        }
        for (int i = stream_idx; i < stream_idx + stream_count; ++i) {
            if (!lang.empty()) metadata[std::to_string(i)]["language"] = lang;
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
    if (infofn.empty() || !file_exists(infofn)) {
        if (!(add_infojson_.is_bool() && add_infojson_.as_bool())) return {};
        if (infofn.empty()) {
            std::string prep = ydl_ ? ydl_->prepare_filename(info, "infojson") : "";
            std::string prep2 = ydl_ ? ydl_->prepare_filename(info, "") : "";
            infofn = prep + ".temp";
            if (prep.empty()) {
                infofn = replace_extension(prep2, "info.json", info.get_string("ext")) + ".temp";
            }
        }
        if (ydl_ && !ydl_->ensure_dir_exists(infofn)) return {};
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
            metadata_filename = replace_extension(filename, "meta");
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
    std::string temp_filename = prepend_extension(filename, "temp", std::nullopt);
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
    replace_file(temp_filename, filename);
    temp_guard.dismiss(temp_filename);
    return {{}, info};
}

FFmpegMergerPP::FFmpegMergerPP(PpYdl* ydl, ProcessRunner runner)
    : FFmpegPostProcessor(ydl, "Merger", std::move(runner)) {}

std::pair<std::vector<std::string>, Value> FFmpegMergerPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, true, false, true)) return {{}, info};
    std::string filename = info.get_string("filepath");
    std::string temp_filename = prepend_extension(filename, "temp", std::nullopt);
    std::vector<std::string> args = {"-c", "copy"};
    int audio_streams = 0;
    const Value* rfmts = info.find("requested_formats");
    std::vector<const Value*> fmts;
    if (rfmts && rfmts->is_array()) {
        for (const auto& f : rfmts->as_array()) fmts.push_back(&f);
    }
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
    const Value* files = info.find("__files_to_merge");
    std::vector<std::string> merge_files;
    if (files && files->is_array()) {
        for (const auto& f : files->as_array()) merge_files.push_back(f.as_string());
    }
    TempFileGuard temp_guard(temp_filename);
    run_ffmpeg_multiple_files(merge_files, temp_filename, args);
    replace_file(temp_filename, filename);
    temp_guard.dismiss_all();
    return {merge_files, info};
}

void FFmpegFixupPostProcessor::fixup(const std::string& msg, const std::string& filename,
                                     const std::vector<std::string>& options) {
    std::string temp_filename = prepend_extension(filename, "temp", std::nullopt);
    to_screen(msg + " of \"" + filename + "\"");
    TempFileGuard temp_guard(temp_filename);
    run_ffmpeg(filename, temp_filename, options);
    replace_file(temp_filename, filename);
    temp_guard.dismiss_all();
}

std::pair<std::vector<std::string>, Value> FFmpegFixupStretchedPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, false, false, true)) return {{}, info};
    const Value* sr = info.find("stretched_ratio");
    if (sr && sr->is_number() && sr->as_number() != 1) {
        std::vector<std::string> opts = stream_copy_opts();
        opts.push_back("-aspect");
        opts.push_back(fmt_double(sr->as_number(), "%g"));
        fixup("Fixing aspect ratio", info.get_string("filepath"), opts);
    }
    return {{}, info};
}

std::pair<std::vector<std::string>, Value> FFmpegFixupM4aPP::run_impl(Value info) {
    if (!restrict_to(ydl_, info, true, false, false, true)) return {{}, info};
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
    if (!fmt) return false;
    const Value* fname = fmt->find("format_name");
    if (!fname || !fname->is_string()) return false;
    return lower_str(fname->as_string()) == "mpegts";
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
    std::string new_ext = format_;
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
        if (!file_exists(fp)) {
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
            std::string srt_file = replace_extension(old_file, "srt");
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
        std::string data = read_text_file(new_file);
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
    if (const Value* t = chapter.find("title")) copy.set("section_title", *t);
    if (const Value* s = chapter.find("start_time")) copy.set("section_start", *s);
    if (const Value* e = chapter.find("end_time")) copy.set("section_end", *e);
    return ydl_ ? ydl_->prepare_filename(copy, "chapter") : "";
}

std::optional<std::pair<std::string, std::vector<std::string>>>
FFmpegSplitChaptersPP::ffmpeg_args_for_chapter(int number, Value& chapter, const Value& info) {
    std::string destination = prepare_filename(number, chapter, info);
    if (ydl_ && !ydl_->ensure_dir_exists(destination)) return std::nullopt;
    chapter.set("filepath", Value(destination));
    to_screen("Chapter " + fmt_double(number, "%03d") + "; Destination: " + destination);
    return std::make_pair(destination, std::vector<std::string>{
        "-ss", fmt_double(chapter.get_number("start_time"), "%g"),
        "-t", fmt_double(chapter.get_number("end_time") - chapter.get_number("start_time"), "%g")});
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
    std::string in_file = info.get_string("filepath");
    TempFileGuard keyframe_guard;
    if (force_keyframes_ && chaps.size() > 1) {
        std::vector<double> starts;
        for (const auto& c : chaps) starts.push_back(c.get_number("start_time"));
        in_file = force_keyframes(in_file, starts);
        if (in_file != info.get_string("filepath")) keyframe_guard.add(in_file);
    }
    to_screen("Splitting video by chapters; " + std::to_string(chaps.size()) + " chapters found");
    for (size_t i = 0; i < chaps.size(); ++i) {
        auto args = ffmpeg_args_for_chapter((int)i + 1, chaps[i], info);
        if (!args) continue;
        real_run_ffmpeg({{in_file, args->second}}, {{args->first, stream_copy_opts()}});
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
    std::string thumb_ext = ext_of(thumbnail_filename);
    if (!thumb_ext.empty()) {
        if (lower_str(thumb_ext) != "webp" && imghdr_what(thumbnail_filename) == "webp") {
            to_screen("Correcting thumbnail \"" + thumbnail_filename + "\" extension to webp");
            std::string webp_filename = replace_extension(thumbnail_filename, "webp");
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
    std::string out_filename = replace_extension(thumbnail_filename, target_ext);
    to_screen("Converting thumbnail \"" + thumbnail_filename + "\" to " + target_ext);
    std::string source_ext = ext_of(thumbnail_filename);
    std::vector<std::string> in_opts;
    if (lower_str(source_ext) != "gif") {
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
