// CLI wiring for the download-family options (worker 5/8):
// fragment / ratelimit / retry / buffer / chunk /
// external-downloader / HLS / part / overwrites / size limits.
//
// These long options exist in the generated OptionParser table
// (src/options_table.hpp) but the hand-written real-CLI parser
// (src/cli_parse.cpp) rejected them as "unknown option" (247 of
// 361 upstream long options at base 4d26255).  This module owns
// the whole download family so the connection points in the
// existing files stay one-liners:
//
//   cli_parse.cpp : is_download_wire_option() +
//                   apply_download_wire_option() (long and short)
//   cli_run.cpp   : download_wire_cli_error() gate,
//                   wrap_download_wire_deps(), apply_download_
//                   wire_params(), max-downloads claim,
//                   min-filesize check in download_format_to()
//   cli_main.cpp  : passes the parsed options to
//                   make_default_cli_deps() so --buffer-size /
//                   --http-chunk-size reach HttpOptions.
//
// Every option lands in exactly one of three buckets, never
// silently dropped:
//   1. CLI consumer implemented here (rate pacing, retry loops,
//      throttled-rate check, min-filesize, max-downloads) or in
//      the HTTP layer (buffer/chunk), plus params for the
//      library downloaders.
//   2. Already the CLI's behaviour (e.g. --part: temp sibling +
//      rename; --abort-on-unavailable-fragments: a failed HLS
//      segment/fragment already aborts).  Recorded in params.
//   3. No CLI consumer: params are still wired to the library
//      downloaders that do consume them (downloader_*.cpp), but
//      a non-default value on the real CLI is an explicit error
//      from download_wire_cli_error() instead of a silent no-op.
//      (--continue/--download-sections are NOT here: the
//      cli-consumer batch already wired them.)
//
// Budgets are never loosened: "infinite" retries, oversized
// buffers/chunks and unbounded retry sleeps are rejected at
// parse time with explicit caps (see the .cpp).
#pragma once

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <string>
#include <vector>

#include "infodict.hpp"

namespace ytdlp {

struct CliDeps;  // cli.hpp (wrap_download_wire_deps definition)

struct DownloadRetrySleepSpec {
    enum class Kind { kFixed, kLinear, kExp };
    Kind kind = Kind::kFixed;
    double start = 0;   // fixed seconds / linear start / exp start
    double end = 0;     // cap (0 = uncapped, still budget-capped)
    double step = 1;    // linear step / exp base
};

// Seconds to sleep before retry attempt `attempt` (1-based:
// the first retry).  Mirrors upstream retry_sleep_functions.
double retry_sleep_seconds(const DownloadRetrySleepSpec& spec, int attempt);

// Pure --throttled-rate decision: true when the average speed
// over `secs` is below `rate` bytes/s.  rate<=0 / secs<=0 never
// trigger (no measurable transfer).  Testable without sleeping.
bool throttled_rate_exceeded(std::int64_t bytes, double secs,
                             long long rate);

// Pure .part resume decision (upstream HttpFD continuedl
// semantics).  The CLI direct path has no append/Range resume
// entry point yet, so cli_run uses this to warn explicitly
// instead of silently ignoring an existing .part; the library
// downloaders perform the actual resume.
enum class PartResumeDecision {
    kNoPart,           // absent / not a regular file / empty
    kResume,           // continuedl and 0 < size < expected (or unknown)
    kRestart,          // --no-continue, or size exceeds expected
    kAlreadyComplete,  // size == expected (>0)
};
PartResumeDecision part_resume_decision(
    bool continuedl, bool part_is_regular, std::int64_t part_size,
    std::optional<std::int64_t> expected_size);

// --sleep-requests pacing for external-downloader launches.
// The tool's own requests (redirects/retries inside curl etc.)
// cannot be throttled from here; what can be honoured is the
// spacing between successive external launches.  reserve() is
// pure given `now_sec`: it records the reserved start slot and
// returns how long the caller must sleep before launching.
struct ExternalRequestPacer {
    std::mutex mu;
    double last_start = -1;  // reserved start of previous launch
    double reserve(double interval_sec, double now_sec);
};

struct DownloadWireOptions {
    // Value options (nullopt = not given on the CLI).
    std::optional<long long> concurrent_fragments;   // -N
    std::optional<long long> ratelimit;              // -r bytes/s
    std::optional<long long> throttled_ratelimit;    // bytes/s
    std::optional<long long> retries;                // -R
    std::optional<long long> file_access_retries;
    std::optional<long long> fragment_retries;
    std::optional<long long> extractor_retries;
    std::map<std::string, DownloadRetrySleepSpec> retry_sleep;  // by type
    std::optional<long long> buffer_size;            // bytes
    std::optional<long long> http_chunk_size;        // bytes
    std::optional<long long> min_filesize;           // bytes
    std::optional<long long> max_downloads;
    // [proto:]name, proto in {default,http,ftp,m3u8,dash,rtmp}
    std::map<std::string, std::string> external_downloader;
    // name -> argv (shlex-split, capped)
    std::map<std::string, std::vector<std::string>>
        external_downloader_args;
    // Flags (nullopt = not given; value = last one wins).
    std::optional<bool> skip_unavailable_fragments;
    std::optional<bool> keep_fragments;
    std::optional<bool> noresizebuffer;
    std::optional<bool> hls_prefer_native;
    std::optional<bool> hls_use_mpegts;
    std::optional<bool> hls_split_discontinuity;
    std::optional<bool> nopart;
    std::optional<bool> overwrites;  // -w/--no-overwrites etc.
    bool yes_overwrites = false;     // also implies --no-continue
    // --max-downloads counter, shared across CliOptions copies
    // (playlist recursion passes opts by const&; the counter is
    // the one piece of mutable run state).
    std::shared_ptr<std::atomic<long long>> downloads_claimed =
        std::make_shared<std::atomic<long long>>(0);
    // Shared across CliOptions copies so merge parts and
    // playlist entries space external launches together.
    std::shared_ptr<ExternalRequestPacer> external_pacer =
        std::make_shared<ExternalRequestPacer>();
};

// Long-option table for this family.  Returns true when `name`
// (with leading "--") belongs here; *takes_value (when given)
// says whether it needs a value.
bool is_download_wire_option(const std::string& name,
                             bool* takes_value = nullptr);
// Short options: -N/-r/-R take a value, -w is a flag.
bool is_download_wire_short(char c, bool* takes_value = nullptr);

// Parse+validate one option into `opts`.  `value` is required
// for value options (empty string is a value, and will fail
// validation) and must be nullopt for flags.  Returns "" on
// success or a user-facing error message.
std::string apply_download_wire_option(DownloadWireOptions& opts,
                                       const std::string& name,
                                       const std::optional<std::string>& value);

// Bucket 3 gate: "" when the CLI can honour everything given,
// else an explicit error naming the unsupported option(s).
std::string download_wire_cli_error(const DownloadWireOptions& opts);

// Wire the library-downloader params (upstream dest names:
// ratelimit, throttledratelimit, buffersize, noresizebuffer,
// http_chunk_size, concurrent_fragment_downloads, retries,
// fragment_retries, file_access_retries, extractor_retries,
// retry_sleep_functions, skip_unavailable_fragments,
// keep_fragments, hls_prefer_native, hls_use_mpegts,
// hls_split_discontinuity, nopart, overwrites, min_filesize,
// max_downloads, external_downloader[_args]).
void apply_download_wire_params(const DownloadWireOptions& opts,
                                Value& params);

// Params for one external-downloader invocation: the explicit
// retry/rate wire values (retries, fragment/file-access/
// extractor retries, ratelimit, throttledratelimit,
// retry_sleep_functions, concurrent fragments, ...) plus
// sleep_interval_requests when given.  Without this the CLI
// built a fresh params object for the external tool and
// explicit -R/-r/--retry-sleep silently never reached it.
// Only explicit values are included (defaults stay unset, so
// no new retry/rate behaviour is imposed by default).
Value external_retry_rate_params(const DownloadWireOptions& opts,
                                 double sleep_interval_requests);

// Bucket 1 consumers on the CLI's own download paths: wrap the
// injected deps with rate pacing (--limit-rate), retry loops
// (--retries for file/stream downloads, --fragment-retries for
// get_bytes segment/fragment fetches, --extractor-retries for
// the extraction fetcher, each honouring --retry-sleep) and the
// --throttled-rate average-speed check.  Only explicitly given
// options change behaviour; defaults stay as they were.
void wrap_download_wire_deps(const DownloadWireOptions& opts,
                             CliDeps& deps);

// --max-downloads: claim one download slot.  False (and no
// claim) when the limit is already reached.
bool claim_download_slot(const DownloadWireOptions& opts);

}  // namespace ytdlp
