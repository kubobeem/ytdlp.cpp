// See cli_wire_download.hpp for the design and the three
// buckets every option lands in.
#include "cli_wire_download.hpp"

#include <algorithm>
#include <cctype>
#include <cerrno>
#include <chrono>
#include <cstdlib>
#include <mutex>
#include <cmath>
#include <thread>
#include <utility>

#include "cli.hpp"
#include "utils_parse.hpp"

namespace ytdlp {
namespace {

// Budget caps.  None of these loosen an existing limit: the
// HTTP layer already caps buffers at 512 KiB (curl), chunk
// plans clamp parallelism, sleeps elsewhere cap at 86400s and
// the library fragment downloader clamps retries.  Values past
// a cap are explicit parse errors, never silent clamps.
constexpr long long kMaxConcurrentFragments = 64;
constexpr long long kMaxRetries = 20;          // http/fragment/extractor
constexpr long long kMaxFileAccessRetries = 100;
constexpr long long kMinBufferSize = 1024;
constexpr long long kMaxBufferSize = 512 * 1024;
constexpr long long kMinChunkSize = 1024;
constexpr long long kMaxChunkSize = 64LL << 20;
constexpr double kMaxRetrySleep = 86400;       // as --sleep-* caps
constexpr size_t kMaxDownloaderArgs = 64;
constexpr size_t kMaxDownloaderArgLen = 4096;

std::string lower_of(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string trim_of(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    return s.substr(b, s.find_last_not_of(" \t\r\n") - b + 1);
}

// Strict integer (upstream optparse int / _parse_num is more
// permissive; the CLI accepts plain decimal only, like the
// existing --socket-timeout handling).
std::optional<long long> parse_int_strict(const std::string& s) {
    std::string t = trim_of(s);
    if (t.empty()) return std::nullopt;
    char* end = nullptr;
    errno = 0;
    long long v = std::strtoll(t.c_str(), &end, 10);
    if (errno != 0 || !end || *end != '\0') return std::nullopt;
    return v;
}
std::optional<double> parse_double_strict(const std::string& s) {
    std::string t = trim_of(s);
    if (t.empty()) return std::nullopt;
    char* end = nullptr;
    double v = std::strtod(t.c_str(), &end);
    if (!end || *end != '\0' || !std::isfinite(v)) return std::nullopt;
    return v;
}

// Byte-size value via the same parse_bytes as --max-filesize
// (1024-based suffixes: 50K, 44.6M), range-checked.
std::string parse_size(const std::string& name, const std::string& v,
                       long long lo, long long hi, long long* out) {
    auto parsed = parse_bytes(trim_of(v));
    if (!parsed || *parsed < lo || *parsed > hi)
        return "invalid " + name + " value: " + v + " (expected " +
               std::to_string(lo) + ".." + std::to_string(hi) +
               " bytes, e.g. 50K or 4.2M)";
    *out = *parsed;
    return "";
}

// Retry counts: upstream also accepts "infinite"; that is an
// unbounded budget, so it is an explicit error here.
std::string parse_retries(const std::string& name, const std::string& v,
                          long long cap, long long* out) {
    std::string t = lower_of(trim_of(v));
    if (t == "infinite" || t == "inf")
        return name + " infinite is not supported (retry budget cap is " +
               std::to_string(cap) + ")";
    auto n = parse_int_strict(v);
    if (!n || *n < 0 || *n > cap)
        return "invalid " + name + " value: " + v + " (expected 0.." +
               std::to_string(cap) + ")";
    *out = *n;
    return "";
}

// [TYPE:]EXPR, EXPR = number | linear=START[:END[:STEP]] |
// exp=START[:END[:BASE]] (upstream --retry-sleep).
std::string parse_retry_sleep(const std::string& v,
                              std::string* type, DownloadRetrySleepSpec* out) {
    std::string t = trim_of(v);
    *type = "http";
    // A type prefix is present only when the part before the
    // first ':' is one of the four types (linear=1::2 has
    // colons of its own and no prefix).
    size_t colon = t.find(':');
    if (colon != std::string::npos) {
        std::string head = lower_of(t.substr(0, colon));
        if (head == "http" || head == "fragment" ||
            head == "file_access" || head == "extractor") {
            *type = head;
            t = t.substr(colon + 1);
        }
    }
    auto split = [](const std::string& s) {
        std::vector<std::string> parts;
        size_t pos = 0;
        while (pos <= s.size()) {
            size_t c = s.find(':', pos);
            parts.push_back(s.substr(pos, c - pos));
            if (c == std::string::npos) break;
            pos = c + 1;
        }
        return parts;
    };
    DownloadRetrySleepSpec spec;
    if (t.rfind("linear=", 0) == 0 || t.rfind("exp=", 0) == 0) {
        bool linear = t[0] == 'l';
        spec.kind = linear ? DownloadRetrySleepSpec::Kind::kLinear
                           : DownloadRetrySleepSpec::Kind::kExp;
        spec.step = linear ? 1 : 2;
        auto parts = split(t.substr(t.find('=') + 1));
        if (parts.empty() || parts.size() > 3)
            return "invalid --retry-sleep value: " + v;
        auto start = parse_double_strict(parts[0]);
        if (!start) return "invalid --retry-sleep value: " + v;
        spec.start = *start;
        if (parts.size() > 1 && !parts[1].empty()) {
            auto end = parse_double_strict(parts[1]);
            if (!end) return "invalid --retry-sleep value: " + v;
            spec.end = *end;
        }
        if (parts.size() > 2 && !parts[2].empty()) {
            auto step = parse_double_strict(parts[2]);
            if (!step) return "invalid --retry-sleep value: " + v;
            spec.step = *step;
        }
    } else {
        auto fixed = parse_double_strict(t);
        if (!fixed) return "invalid --retry-sleep value: " + v;
        spec.kind = DownloadRetrySleepSpec::Kind::kFixed;
        spec.start = *fixed;
    }
    if (spec.start < 0 || spec.start > kMaxRetrySleep ||
        spec.end < 0 || spec.end > kMaxRetrySleep ||
        (spec.end > 0 && spec.end < spec.start) || spec.step <= 0 ||
        spec.step > kMaxRetrySleep)
        return "invalid --retry-sleep value: " + v +
               " (components must be 0.." +
               std::to_string(static_cast<long long>(kMaxRetrySleep)) +
               ", END >= START)";
    *out = spec;
    return "";
}

// Minimal shlex split for --downloader-args (single/double
// quotes and backslash, POSIX rules).  No shell is involved:
// the result is an argv vector for the library external
// downloader, capped in count and length.
std::optional<std::vector<std::string>> shlex_split(const std::string& s) {
    std::vector<std::string> out;
    std::string cur;
    bool in_token = false;
    char quote = 0;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (quote == '\'') {
            if (c == '\'') quote = 0;
            else cur += c;
            continue;
        }
        if (quote == '"') {
            if (c == '"') quote = 0;
            else if (c == '\\' && i + 1 < s.size() &&
                     (s[i + 1] == '"' || s[i + 1] == '\\' ||
                      s[i + 1] == '$' || s[i + 1] == '`'))
                cur += s[++i];
            else cur += c;
            continue;
        }
        if (c == '\'' || c == '"') {
            quote = c;
            in_token = true;
        } else if (c == '\\') {
            if (i + 1 >= s.size()) return std::nullopt;
            cur += s[++i];
            in_token = true;
        } else if (c == ' ' || c == '\t' || c == '\n' || c == '\r') {
            if (in_token) {
                out.push_back(cur);
                cur.clear();
                in_token = false;
            }
        } else {
            cur += c;
            in_token = true;
        }
        if (cur.size() > kMaxDownloaderArgLen) return std::nullopt;
    }
    if (quote) return std::nullopt;
    if (in_token) out.push_back(cur);
    if (out.size() > kMaxDownloaderArgs) return std::nullopt;
    return out;
}

bool known_downloader_name(const std::string& name) {
    // Basename of a path is accepted upstream (e.g.
    // /usr/bin/aria2c); the library resolves it the same way.
    std::string base = name.substr(name.find_last_of("/\\") + 1);
    base = lower_of(base);
    if (base.size() > 4 && base.substr(base.size() - 4) == ".exe")
        base.resize(base.size() - 4);
    static const char* kNames[] = {"native", "aria2c", "axel",
                                   "curl",   "ffmpeg", "httpie",
                                   "wget"};
    for (const char* n : kNames)
        if (base == n) return true;
    return false;
}

struct OptRow {
    const char* name;
    bool takes_value;
};
// 36 long options.  --force-overwrites is already in
// cli_parse.cpp; --yes-overwrites is its alias here.
constexpr OptRow kLongOpts[] = {
    {"--concurrent-fragments", true},
    {"--limit-rate", true},
    {"--rate-limit", true},
    {"--throttled-rate", true},
    {"--retries", true},
    {"--file-access-retries", true},
    {"--fragment-retries", true},
    {"--extractor-retries", true},
    {"--retry-sleep", true},
    {"--skip-unavailable-fragments", false},
    {"--no-abort-on-unavailable-fragments", false},
    {"--abort-on-unavailable-fragments", false},
    {"--no-skip-unavailable-fragments", false},
    {"--keep-fragments", false},
    {"--no-keep-fragments", false},
    {"--buffer-size", true},
    {"--resize-buffer", false},
    {"--no-resize-buffer", false},
    {"--http-chunk-size", true},
    {"--hls-prefer-native", false},
    {"--hls-prefer-ffmpeg", false},
    {"--hls-use-mpegts", false},
    {"--no-hls-use-mpegts", false},
    {"--hls-split-discontinuity", false},
    {"--no-hls-split-discontinuity", false},
    {"--downloader", true},
    {"--external-downloader", true},
    {"--downloader-args", true},
    {"--external-downloader-args", true},
    {"--part", false},
    {"--no-part", false},
    {"--no-overwrites", false},
    {"--yes-overwrites", false},
    {"--no-force-overwrites", false},
    {"--min-filesize", true},
    {"--max-downloads", true},
};

}  // namespace

double retry_sleep_seconds(const DownloadRetrySleepSpec& spec, int attempt) {
    if (attempt < 1) attempt = 1;
    double secs = spec.start;
    if (spec.kind == DownloadRetrySleepSpec::Kind::kLinear)
        secs = spec.start + spec.step * (attempt - 1);
    else if (spec.kind == DownloadRetrySleepSpec::Kind::kExp)
        secs = spec.start * std::pow(spec.step, attempt - 1);
    if (spec.end > 0) secs = std::min(secs, spec.end);
    // Budget cap even for uncapped expressions.
    return std::clamp(secs, 0.0, kMaxRetrySleep);
}

bool throttled_rate_exceeded(std::int64_t bytes, double secs,
                             long long rate) {
    return rate > 0 && secs > 0 && bytes >= 0 &&
           static_cast<double>(bytes) / secs <
               static_cast<double>(rate);
}

PartResumeDecision part_resume_decision(
    bool continuedl, bool part_is_regular, std::int64_t part_size,
    std::optional<std::int64_t> expected_size) {
    if (!part_is_regular || part_size <= 0)
        return PartResumeDecision::kNoPart;
    if (!continuedl) return PartResumeDecision::kRestart;
    if (expected_size && *expected_size > 0) {
        if (part_size == *expected_size)
            return PartResumeDecision::kAlreadyComplete;
        if (part_size > *expected_size)
            return PartResumeDecision::kRestart;
    }
    return PartResumeDecision::kResume;
}

double ExternalRequestPacer::reserve(double interval_sec,
                                     double now_sec) {
    if (!(interval_sec > 0)) return 0;
    std::lock_guard<std::mutex> lock(mu);
    double start = last_start < 0
                       ? now_sec
                       : std::max(now_sec, last_start + interval_sec);
    last_start = start;
    return start - now_sec;
}

bool is_download_wire_option(const std::string& name, bool* takes_value) {
    for (const auto& row : kLongOpts) {
        if (name == row.name) {
            if (takes_value) *takes_value = row.takes_value;
            return true;
        }
    }
    return false;
}

bool is_download_wire_short(char c, bool* takes_value) {
    bool known = c == 'N' || c == 'r' || c == 'R' || c == 'w';
    if (known && takes_value) *takes_value = c != 'w';
    return known;
}

std::string apply_download_wire_option(
    DownloadWireOptions& o, const std::string& name,
    const std::optional<std::string>& value) {
    bool takes_value = false;
    std::string long_name = name;
    if (name.size() == 2 && name[0] == '-') {  // short form
        if (!is_download_wire_short(name[1], &takes_value))
            return "unknown option: " + name;
        long_name = name[1] == 'N'   ? "--concurrent-fragments"
                    : name[1] == 'r' ? "--limit-rate"
                    : name[1] == 'R' ? "--retries"
                                     : "--no-overwrites";
    } else if (!is_download_wire_option(name, &takes_value)) {
        return "unknown option: " + name;
    }
    if (takes_value && !value)
        return "option " + name + " requires a value";
    if (!takes_value && value)
        return "option " + name + " does not take a value";
    const std::string v = value.value_or("");
    long long n = 0;
    std::string err;

    if (long_name == "--concurrent-fragments") {
        auto parsed = parse_int_strict(v);
        if (!parsed || *parsed < 1 || *parsed > kMaxConcurrentFragments)
            return "invalid --concurrent-fragments value: " + v +
                   " (expected 1.." +
                   std::to_string(kMaxConcurrentFragments) + ")";
        o.concurrent_fragments = *parsed;
    } else if (long_name == "--limit-rate" ||
               long_name == "--rate-limit") {
        if (!(err = parse_size(long_name, v, 1, 1LL << 40, &n)).empty())
            return err;
        o.ratelimit = n;
    } else if (long_name == "--throttled-rate") {
        if (!(err = parse_size(long_name, v, 1, 1LL << 40, &n)).empty())
            return err;
        o.throttled_ratelimit = n;
    } else if (long_name == "--retries") {
        if (!(err = parse_retries(long_name, v, kMaxRetries, &n)).empty())
            return err;
        o.retries = n;
    } else if (long_name == "--fragment-retries") {
        if (!(err = parse_retries(long_name, v, kMaxRetries, &n)).empty())
            return err;
        o.fragment_retries = n;
    } else if (long_name == "--extractor-retries") {
        if (!(err = parse_retries(long_name, v, kMaxRetries, &n)).empty())
            return err;
        o.extractor_retries = n;
    } else if (long_name == "--file-access-retries") {
        if (!(err = parse_retries(long_name, v, kMaxFileAccessRetries, &n))
                 .empty())
            return err;
        o.file_access_retries = n;
    } else if (long_name == "--retry-sleep") {
        std::string type;
        DownloadRetrySleepSpec spec;
        if (!(err = parse_retry_sleep(v, &type, &spec)).empty()) return err;
        o.retry_sleep[type] = spec;
    } else if (long_name == "--buffer-size") {
        if (!(err = parse_size(long_name, v, kMinBufferSize,
                               kMaxBufferSize, &n))
                 .empty())
            return err;
        o.buffer_size = n;
    } else if (long_name == "--http-chunk-size") {
        if (!(err = parse_size(long_name, v, kMinChunkSize,
                               kMaxChunkSize, &n))
                 .empty())
            return err;
        o.http_chunk_size = n;
    } else if (long_name == "--min-filesize") {
        if (!(err = parse_size(long_name, v, 0, 1LL << 62, &n)).empty())
            return err;
        o.min_filesize = n;
    } else if (long_name == "--max-downloads") {
        auto parsed = parse_int_strict(v);
        if (!parsed || *parsed < 1)
            return "invalid --max-downloads value: " + v +
                   " (expected a positive integer)";
        o.max_downloads = *parsed;
    } else if (long_name == "--downloader" ||
               long_name == "--external-downloader") {
        // [PROTO[,PROTO...]:]NAME
        std::string proto = "default", dl = trim_of(v);
        size_t colon = dl.find(':');
        if (colon != std::string::npos) {
            std::string head = lower_of(dl.substr(0, colon));
            bool proto_like = true;
            size_t pos = 0;
            std::vector<std::string> protos;
            while (pos <= head.size()) {
                size_t comma = head.find(',', pos);
                std::string p = trim_of(head.substr(pos, comma - pos));
                if (p != "http" && p != "ftp" && p != "m3u8" &&
                    p != "dash" && p != "rtmp")
                    proto_like = false;
                protos.push_back(p);
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
            if (proto_like && !protos.empty()) {
                dl = trim_of(dl.substr(colon + 1));
                if (!known_downloader_name(dl))
                    return "invalid " + long_name + " value: " + v +
                           " (supported: native, aria2c, axel, curl, "
                           "ffmpeg, httpie, wget)";
                for (const auto& p : protos)
                    o.external_downloader[p] = dl;
                return "";
            }
            // A colon that is not a protocol prefix can only be
            // a Windows drive in a path; anything else is bad.
            if (!(dl.size() > 2 && dl[1] == ':' &&
                  (dl[2] == '/' || dl[2] == '\\')))
                return "invalid " + long_name + " value: " + v +
                       " (expected [PROTO:]NAME)";
        }
        if (!known_downloader_name(dl))
            return "invalid " + long_name + " value: " + v +
                   " (supported: native, aria2c, axel, curl, ffmpeg, "
                   "httpie, wget)";
        o.external_downloader[proto] = dl;
    } else if (long_name == "--downloader-args" ||
               long_name == "--external-downloader-args") {
        size_t colon = v.find(':');
        if (colon == std::string::npos)
            return "invalid " + long_name + " value: " + v +
                   " (expected NAME:ARGS)";
        std::string dl = lower_of(trim_of(v.substr(0, colon)));
        // Upstream also allows ffmpeg_iN/ffmpeg_oN positions.
        bool ffmpeg_pos =
            dl.rfind("ffmpeg_", 0) == 0 && dl.size() > 8 &&
            (dl[7] == 'i' || dl[7] == 'o');
        if (!known_downloader_name(dl) && !ffmpeg_pos)
            return "invalid " + long_name + " value: " + v +
                   " (unknown downloader name)";
        auto args = shlex_split(v.substr(colon + 1));
        if (!args)
            return "invalid " + long_name + " value: " + v +
                   " (unbalanced quotes or too many/long arguments)";
        auto& slot = o.external_downloader_args[dl];
        slot.insert(slot.end(), args->begin(), args->end());
        if (slot.size() > kMaxDownloaderArgs)
            return "invalid " + long_name + " value: " + v +
                   " (too many arguments)";
    } else if (long_name == "--skip-unavailable-fragments" ||
               long_name == "--no-abort-on-unavailable-fragments") {
        o.skip_unavailable_fragments = true;
    } else if (long_name == "--abort-on-unavailable-fragments" ||
               long_name == "--no-skip-unavailable-fragments") {
        o.skip_unavailable_fragments = false;
    } else if (long_name == "--keep-fragments") {
        o.keep_fragments = true;
    } else if (long_name == "--no-keep-fragments") {
        o.keep_fragments = false;
    } else if (long_name == "--resize-buffer") {
        o.noresizebuffer = false;
    } else if (long_name == "--no-resize-buffer") {
        o.noresizebuffer = true;
    } else if (long_name == "--hls-prefer-native") {
        o.hls_prefer_native = true;
    } else if (long_name == "--hls-prefer-ffmpeg") {
        o.hls_prefer_native = false;
    } else if (long_name == "--hls-use-mpegts") {
        o.hls_use_mpegts = true;
    } else if (long_name == "--no-hls-use-mpegts") {
        o.hls_use_mpegts = false;
    } else if (long_name == "--hls-split-discontinuity") {
        o.hls_split_discontinuity = true;
    } else if (long_name == "--no-hls-split-discontinuity") {
        o.hls_split_discontinuity = false;
    } else if (long_name == "--part") {
        o.nopart = false;
    } else if (long_name == "--no-part") {
        o.nopart = true;
    } else if (long_name == "--no-overwrites") {
        o.overwrites = false;
        o.yes_overwrites = false;
    } else if (long_name == "--yes-overwrites") {
        o.overwrites = true;
        o.yes_overwrites = true;
    } else if (long_name == "--no-force-overwrites") {
        o.overwrites = std::nullopt;  // upstream: store_const None
        o.yes_overwrites = false;
    } else {
        return "unknown option: " + name;
    }
    return "";
}

std::string download_wire_cli_error(const DownloadWireOptions& o) {
    // Bucket 3: params reach the library downloaders, but the
    // CLI's own download paths have no consumer, so a
    // non-default value must not pass silently.
    std::vector<std::string> bad;
    // Integrated consumers exist for --concurrent-fragments
    // (parallel fragment/HLS workers), --downloader/-args
    // (external downloader paths), --hls-prefer-ffmpeg and
    // --file-access-retries (params), so those are not gated
    // here; only options with no CLI consumer remain.
    if (o.keep_fragments && *o.keep_fragments)
        bad.push_back("--keep-fragments (CLI fragments are not kept "
                      "as files)");
    if (o.skip_unavailable_fragments && *o.skip_unavailable_fragments)
        bad.push_back("--skip-unavailable-fragments (CLI aborts on a "
                      "failed segment/fragment; use "
                      "--abort-on-unavailable-fragments)");
    if (o.nopart && *o.nopart)
        bad.push_back("--no-part (CLI always downloads to a temp "
                      "sibling and renames)");
    if (o.hls_use_mpegts && *o.hls_use_mpegts)
        bad.push_back("--hls-use-mpegts (CLI HLS output container is "
                      "not selectable)");
    if (o.hls_split_discontinuity && *o.hls_split_discontinuity)
        bad.push_back("--hls-split-discontinuity (not applied by CLI "
                      "extraction)");
    if (o.noresizebuffer && !*o.noresizebuffer)
        bad.push_back("--resize-buffer (CLI buffer is fixed; use "
                      "--buffer-size)");
    if (o.retry_sleep.count("file_access"))
        bad.push_back("--retry-sleep file_access:... (only the "
                      "library downloaders retry file access)");
    if (bad.empty()) return "";
    std::string msg = "not supported by this CLI: ";
    for (size_t i = 0; i < bad.size(); ++i) {
        if (i) msg += "; ";
        msg += bad[i];
    }
    return msg;
}

void apply_download_wire_params(const DownloadWireOptions& o, Value& p) {
    auto set_ll = [&p](const char* key,
                       const std::optional<long long>& v) {
        if (v) p.set(key, Value(*v));
    };
    auto set_bool = [&p](const char* key,
                         const std::optional<bool>& v) {
        if (v) p.set(key, Value(*v));
    };
    set_ll("concurrent_fragment_downloads", o.concurrent_fragments);
    set_ll("ratelimit", o.ratelimit);
    set_ll("throttledratelimit", o.throttled_ratelimit);
    set_ll("retries", o.retries);
    set_ll("file_access_retries", o.file_access_retries);
    set_ll("fragment_retries", o.fragment_retries);
    set_ll("extractor_retries", o.extractor_retries);
    set_ll("buffersize", o.buffer_size);
    set_ll("http_chunk_size", o.http_chunk_size);
    set_ll("min_filesize", o.min_filesize);
    set_ll("max_downloads", o.max_downloads);
    set_bool("skip_unavailable_fragments", o.skip_unavailable_fragments);
    set_bool("keep_fragments", o.keep_fragments);
    set_bool("noresizebuffer", o.noresizebuffer);
    set_bool("hls_prefer_native", o.hls_prefer_native);
    set_bool("hls_use_mpegts", o.hls_use_mpegts);
    set_bool("hls_split_discontinuity", o.hls_split_discontinuity);
    set_bool("nopart", o.nopart);
    set_bool("overwrites", o.overwrites);
    if (!o.retry_sleep.empty()) {
        // Library form: retry_sleep_functions[type] = seconds
        // for a fixed spec; linear/exp are evaluated per attempt
        // by the CLI wrapper, and the params carry the first
        // sleep as the closest scalar (downloader_common reads
        // a number).  The full spec stays in the CLI options.
        Value rsf = Value::object({});
        for (const auto& [type, spec] : o.retry_sleep)
            rsf.set(type, Value(retry_sleep_seconds(spec, 1)));
        p.set("retry_sleep_functions", rsf);
    }
    if (!o.external_downloader.empty()) {
        Value m = Value::object({});
        for (const auto& [proto, name] : o.external_downloader)
            m.set(proto, Value(name));
        p.set("external_downloader", m);
    }
    if (!o.external_downloader_args.empty()) {
        Value m = Value::object({});
        for (const auto& [name, args] : o.external_downloader_args) {
            std::vector<Value> vs;
            for (const auto& a : args) vs.push_back(Value(a));
            m.set(name, Value(Value::Array(vs)));
        }
        p.set("external_downloader_args", m);
    }
}

Value external_retry_rate_params(const DownloadWireOptions& opts,
                                 double sleep_interval_requests) {
    Value params = Value::object({});
    apply_download_wire_params(opts, params);
    if (sleep_interval_requests > 0)
        params.set("sleep_interval_requests",
                   Value(sleep_interval_requests));
    return params;
}

bool claim_download_slot(const DownloadWireOptions& o) {
    if (!o.max_downloads) return true;
    long long prev = o.downloads_claimed->fetch_add(1);
    if (prev >= *o.max_downloads) {
        o.downloads_claimed->fetch_sub(1);
        return false;
    }
    return true;
}

namespace {

// Shared pacing state for --limit-rate.  Progress callbacks
// sleep until the bytes delivered so far fit the rate, which
// blocks the writer thread and therefore paces the transfer
// itself (not just the return).  get_bytes payloads pace after
// arrival, cumulatively across segments.
struct RatePacer {
    long long rate = 0;  // bytes/s, 0 = off
    std::mutex mu;
    std::chrono::steady_clock::time_point start;
    std::int64_t base_bytes = 0;  // bytes from finished transfers
    bool started = false;
    void pace_to(std::int64_t total_bytes) {
        if (rate <= 0) return;
        std::unique_lock<std::mutex> lock(mu);
        auto now = std::chrono::steady_clock::now();
        if (!started) {
            start = now;
            started = true;
        }
        double want = static_cast<double>(total_bytes) /
                      static_cast<double>(rate);
        double elapsed =
            std::chrono::duration<double>(now - start).count();
        if (want > elapsed) {
            lock.unlock();
            std::this_thread::sleep_for(
                std::chrono::duration<double>(want - elapsed));
        }
    }
    void pace_payload(std::int64_t bytes) {
        std::int64_t total;
        {
            std::lock_guard<std::mutex> lock(mu);
            base_bytes += bytes;
            total = base_bytes;
        }
        pace_to(total);
    }
    void pace_progress(std::int64_t done) {
        std::int64_t base;
        {
            std::lock_guard<std::mutex> lock(mu);
            base = base_bytes;
        }
        pace_to(base + done);
    }
    void finish_transfer(std::int64_t bytes) {
        std::lock_guard<std::mutex> lock(mu);
        base_bytes += bytes;
    }
};

void sleep_retry(const DownloadWireOptions& o, const char* type,
                 int attempt) {
    auto it = o.retry_sleep.find(type);
    if (it == o.retry_sleep.end()) return;
    double secs = retry_sleep_seconds(it->second, attempt);
    if (secs > 0)
        std::this_thread::sleep_for(std::chrono::duration<double>(secs));
}

}  // namespace

void wrap_download_wire_deps(const DownloadWireOptions& o, CliDeps& deps) {
    auto pacer = std::make_shared<RatePacer>();
    pacer->rate = o.ratelimit.value_or(0);
    // --retry-sleep alone implies at least one retry of that
    // type, otherwise the sleep would silently never happen.
    const long long http_retries =
        o.retries.value_or(o.retry_sleep.count("http") ? 1 : 0);
    const long long frag_retries = o.fragment_retries.value_or(
        o.retry_sleep.count("fragment") ? 1 : 0);
    const long long extr_retries = o.extractor_retries.value_or(
        o.retry_sleep.count("extractor") ? 1 : 0);
    // Budget cap regardless of how the values arrived (the
    // hand-written parser mirrors large/infinite counts already
    // clamped, but a programmatic caller must not widen it).
    auto cap_retries = [](long long v) {
        return std::clamp(v, 0LL, kMaxRetries);
    };
    const long long throttled = o.throttled_ratelimit.value_or(0);
    const long long http_retries_capped = cap_retries(http_retries);
    const long long frag_retries_capped = cap_retries(frag_retries);
    const long long extr_retries_capped = cap_retries(extr_retries);
    if (!o.ratelimit && !o.throttled_ratelimit && !o.retries &&
        !o.fragment_retries && !o.extractor_retries &&
        o.retry_sleep.empty())
        return;

    if (deps.fetch && extr_retries_capped > 0) {
        auto inner = deps.fetch;
        deps.fetch = [inner, o, extr_retries_capped](const FetchRequest& req) {
            std::optional<FetchResult> r;
            for (long long attempt = 0; attempt <= extr_retries_capped;
                 ++attempt) {
                if (attempt > 0)
                    sleep_retry(o, "extractor",
                                static_cast<int>(attempt));
                r = inner(req);
                if (r) break;
            }
            return r;
        };
    }
    if (deps.get_bytes && (frag_retries_capped > 0 || o.ratelimit || throttled > 0)) {
        auto inner = deps.get_bytes;
        deps.get_bytes =
            [inner, o, frag_retries_capped, throttled, pacer](
                const std::string& url,
                const std::map<std::string, std::string>& headers) {
                std::optional<std::string> r;
                for (long long attempt = 0; attempt <= frag_retries_capped;
                     ++attempt) {
                    if (attempt > 0)
                        sleep_retry(o, "fragment",
                                    static_cast<int>(attempt));
                    auto t0 = std::chrono::steady_clock::now();
                    r = inner(url, headers);
                    if (r && throttled_rate_exceeded(
                                 static_cast<std::int64_t>(r->size()),
                                 std::chrono::duration<double>(
                                     std::chrono::steady_clock::now() - t0)
                                     .count(),
                                 throttled)) {
                        // Throttled: spend a fragment retry on a
                        // fresh fetch; fail only when exhausted.
                        r.reset();
                        continue;
                    }
                    if (r) break;
                }
                if (r) pacer->pace_payload(
                    static_cast<std::int64_t>(r->size()));
                return r;
            };
    }
    if (deps.get_bytes_capped && (frag_retries_capped > 0 || o.ratelimit || throttled > 0)) {
        auto inner = deps.get_bytes_capped;
        deps.get_bytes_capped =
            [inner, o, frag_retries_capped, throttled, pacer](
                const std::string& url,
                const std::map<std::string, std::string>& headers,
                std::int64_t max_bytes) {
                std::optional<std::string> r;
                for (long long attempt = 0; attempt <= frag_retries_capped;
                     ++attempt) {
                    if (attempt > 0)
                        sleep_retry(o, "fragment",
                                    static_cast<int>(attempt));
                    auto t0 = std::chrono::steady_clock::now();
                    r = inner(url, headers, max_bytes);
                    if (r && throttled_rate_exceeded(
                                 static_cast<std::int64_t>(r->size()),
                                 std::chrono::duration<double>(
                                     std::chrono::steady_clock::now() - t0)
                                     .count(),
                                 throttled)) {
                        // Throttled: spend a fragment retry on a
                        // fresh fetch; fail only when exhausted.
                        r.reset();
                        continue;
                    }
                    if (r) break;
                }
                if (r) pacer->pace_payload(
                    static_cast<std::int64_t>(r->size()));
                return r;
            };
    }
    // File/stream downloads: pace via progress/sink, retry the
    // whole transfer on failure, throttled-rate check on the
    // average speed.  A throttled transfer spends a retry on a
    // fresh attempt and fails explicitly once the budget is
    // exhausted (upstream re-extracts; the CLI does not silently
    // accept a throttled file).
    auto wrap_progress =
        [pacer](std::function<void(std::int64_t, std::int64_t)> progress)
        -> std::function<void(std::int64_t, std::int64_t)> {
        if (!progress && pacer->rate <= 0) return progress;
        return [progress, pacer](std::int64_t done, std::int64_t total) {
            pacer->pace_progress(done);
            if (progress) progress(done, total);
        };
    };
    if (deps.download_file) {
        auto inner = deps.download_file;
        deps.download_file =
            [inner, o, http_retries_capped, throttled, pacer, wrap_progress](
                const std::string& url,
                const std::map<std::string, std::string>& headers,
                const std::string& path,
                const std::function<void(std::int64_t, std::int64_t)>&
                    progress) {
                std::optional<std::int64_t> r;
                for (long long attempt = 0; attempt <= http_retries_capped;
                     ++attempt) {
                    if (attempt > 0)
                        sleep_retry(o, "http",
                                    static_cast<int>(attempt));
                    auto t0 = std::chrono::steady_clock::now();
                    r = inner(url, headers, path, wrap_progress(progress));
                    if (!r) continue;
                    double secs = std::chrono::duration<double>(
                                      std::chrono::steady_clock::now() - t0)
                                      .count();
                    if (throttled_rate_exceeded(*r, secs, throttled)) {
                        // Throttled: spend an http retry on a
                        // fresh transfer; fail only when the
                        // retry budget is exhausted.
                        r.reset();
                        continue;
                    }
                    pacer->finish_transfer(*r);
                    break;
                }
                return r;
            };
    }
    if (deps.download_file_sized) {
        auto inner = deps.download_file_sized;
        deps.download_file_sized =
            [inner, o, http_retries_capped, throttled, pacer, wrap_progress](
                const std::string& url,
                const std::map<std::string, std::string>& headers,
                const std::string& path,
                const std::function<void(std::int64_t, std::int64_t)>&
                    progress,
                std::int64_t expected) {
                std::optional<std::int64_t> r;
                for (long long attempt = 0; attempt <= http_retries_capped;
                     ++attempt) {
                    if (attempt > 0)
                        sleep_retry(o, "http",
                                    static_cast<int>(attempt));
                    auto t0 = std::chrono::steady_clock::now();
                    r = inner(url, headers, path, wrap_progress(progress),
                              expected);
                    if (!r) continue;
                    double secs = std::chrono::duration<double>(
                                      std::chrono::steady_clock::now() - t0)
                                      .count();
                    if (throttled_rate_exceeded(*r, secs, throttled)) {
                        // Throttled: spend an http retry on a
                        // fresh transfer; fail only when the
                        // retry budget is exhausted.
                        r.reset();
                        continue;
                    }
                    pacer->finish_transfer(*r);
                    break;
                }
                return r;
            };
    }
    if (deps.download_file_capped) {
        auto inner = deps.download_file_capped;
        deps.download_file_capped =
            [inner, o, http_retries_capped, throttled, pacer, wrap_progress](
                const std::string& url,
                const std::map<std::string, std::string>& headers,
                const std::string& path,
                const std::function<void(std::int64_t, std::int64_t)>&
                    progress,
                std::int64_t expected, std::int64_t max_bytes,
                bool* exceeded) {
                std::optional<std::int64_t> r;
                for (long long attempt = 0; attempt <= http_retries_capped;
                     ++attempt) {
                    if (attempt > 0)
                        sleep_retry(o, "http",
                                    static_cast<int>(attempt));
                    auto t0 = std::chrono::steady_clock::now();
                    r = inner(url, headers, path, wrap_progress(progress),
                              expected, max_bytes, exceeded);
                    if (!r) {
                        // Over the size budget: retrying cannot
                        // help and must not re-spend it.
                        if (exceeded && *exceeded) break;
                        continue;
                    }
                    double secs = std::chrono::duration<double>(
                                      std::chrono::steady_clock::now() - t0)
                                      .count();
                    if (throttled_rate_exceeded(*r, secs, throttled)) {
                        // Throttled: spend an http retry on a
                        // fresh transfer; fail only when the
                        // retry budget is exhausted.
                        r.reset();
                        continue;
                    }
                    pacer->finish_transfer(*r);
                    break;
                }
                return r;
            };
    }
    if (deps.download_stream) {
        auto inner = deps.download_stream;
        deps.download_stream =
            [inner, o, throttled, pacer, wrap_progress](
                const std::string& url,
                const std::map<std::string, std::string>& headers,
                const std::function<bool(const char*, size_t)>& sink,
                const std::function<void(std::int64_t, std::int64_t)>&
                    progress,
                std::int64_t expected) {
                // No whole-transfer retry: bytes may already
                // have reached the sink (ffmpeg pipe).
                auto paced_sink = [sink, pacer](const char* data,
                                                 size_t n) {
                    bool ok = sink(data, n);
                    if (ok) pacer->pace_payload(
                        static_cast<std::int64_t>(n));
                    return ok;
                };
                auto t0 = std::chrono::steady_clock::now();
                auto r = inner(url, headers, paced_sink, progress,
                               expected);
                // Bytes already reached the sink, so no retry;
                // a throttled stream still fails explicitly
                // instead of silently accepting it.
                if (r && throttled_rate_exceeded(
                             *r,
                             std::chrono::duration<double>(
                                 std::chrono::steady_clock::now() - t0)
                                 .count(),
                             throttled))
                    return std::optional<std::int64_t>();
                return r;
            };
    }
    if (deps.download_stream_capped) {
        auto inner = deps.download_stream_capped;
        deps.download_stream_capped =
            [inner, throttled, pacer, wrap_progress](
                const std::string& url,
                const std::map<std::string, std::string>& headers,
                const std::function<bool(const char*, size_t)>& sink,
                const std::function<void(std::int64_t, std::int64_t)>&
                    progress,
                std::int64_t expected, std::int64_t max_bytes,
                bool* exceeded) {
                auto paced_sink = [sink, pacer](const char* data,
                                                 size_t n) {
                    bool ok = sink(data, n);
                    if (ok) pacer->pace_payload(
                        static_cast<std::int64_t>(n));
                    return ok;
                };
                auto t0 = std::chrono::steady_clock::now();
                auto r = inner(url, headers, paced_sink, progress,
                               expected, max_bytes, exceeded);
                if (r && throttled_rate_exceeded(
                             *r,
                             std::chrono::duration<double>(
                                 std::chrono::steady_clock::now() - t0)
                                 .count(),
                             throttled))
                    return std::optional<std::int64_t>();
                return r;
            };
    }
}

}  // namespace ytdlp
