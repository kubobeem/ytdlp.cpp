// Command-line interface for the yt-dlp C++ port (ytdlp-cpp).
//
// Deliberately a thin layer over extract_url() + the injected
// WebpageFetcher: when another extractor (e.g. YoutubeIE) lands in
// the registry, the CLI picks it up with no changes here.
//
// Supported (yt-dlp-compatible subset):
//   ytdlp-cpp [OPTIONS] URL...
//     -F, --list-formats     list available formats, do not download
//     -j, --dump-json        print the info dict as JSON
//     -f, --format SPEC      format_id, best/worst, bestvideo,
//                            bestaudio, an extension (mp4, m4a, ...),
//                            optionally with [field<=value] filters
//     -o, --output TEMPLATE  %(title)s %(id)s %(ext)s ... template
//     -s, --simulate         show info, do not download
//     -g, --get-url          print the selected format URL
//         --user-agent UA    override the HTTP User-Agent
//         --cookies FILE     Netscape cookies.txt: read cookies from
//                            it and save the updated jar back to it
//         --cookies-from-browser BROWSER[:PROFILE]
//                            load cookies from a browser profile
//                            (chrome/chromium/firefox/brave/edge/...)
//         --force-overwrites re-download even if the file exists
//         --write-subs / --write-auto-subs [--sub-langs LANGS]
//                            [--sub-format FMT] [--convert-subs FMT]
//                            [--embed-subs] / --list-subs
//         --write-thumbnail / --write-all-thumbnails
//                            [--convert-thumbnails FMT]
//                            [--embed-thumbnail] / --list-thumbnails
//         --skip-download    write sidecars only, no media download
//   Login is cookie-based only (--cookies / --cookies-from-browser);
//   username/password/netrc/OAuth login is not supported.
//     -h, --help / --version
//   Bare URL = info summary + download best format (like yt-dlp).
//   Direct HTTP(S) files and HLS (VOD, incl. AES-128) download
//   natively; DASH/RTMP/etc. fail with an explicit error.
#pragma once

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "cookies.hpp"
#include "extractor_net.hpp"
#include "infodict.hpp"

namespace ytdlp {

struct CliOptions {
    std::vector<std::string> urls;
    bool tui = false;  // --tui (interactive format picker; not upstream)
    bool list_formats = false;
    bool dump_json = false;
    bool simulate = false;
    bool get_url = false;
    // --get-title/-id/-thumbnail/-description/-duration/
    // -filename/-format (deprecated upstream, still wired):
    // print the field and exit without downloading.
    bool get_title = false;
    bool get_id = false;
    bool get_thumbnail = false;
    bool get_description = false;
    bool get_duration = false;
    bool get_filename = false;
    bool get_format = false;
    bool playlist_reverse = false;  // --playlist-reverse
    bool playlist_random = false;   // --playlist-random
    std::string date;               // --date
    std::string dateafter;          // --dateafter
    std::string datebefore;         // --datebefore
    std::string batch_file;         // --batch-file
    bool list_extractors = false;   // --list-extractors
    bool print_json = false;        // --print-json
    bool dump_single_json = false;  // --dump-single-json
    double sleep_interval = 0;      // --sleep-interval
    double max_sleep_interval = 0;  // --max-sleep-interval
    std::vector<std::string> download_sections;  // --download-sections
    double sleep_interval_requests = 0;  // --sleep-requests
    bool consoletitle = false;           // --console-title
    bool progress_with_newline = false;  // --progress-with-newline
    bool continue_dl = true;             // --continue/--no-continue
    bool add_metadata = false;           // --add-metadata
    bool add_chapters = false;           // --add-chapters
    bool embed_info_json = false;        // --embed-info-json
    bool split_chapters = false;         // --split-chapters
    std::string audio_quality;           // --audio-quality
    std::string remux_video;             // --remux-video
    std::string recode_video;            // --recode-video
    std::string concat_playlist;         // --concat-playlist
    std::vector<std::string> sponsorblock_mark;
    std::vector<std::string> sponsorblock_remove;
    std::string sponsorblock_api;
    bool no_sponsorblock = false;
    std::vector<std::string> parse_metadata;   // --parse-metadata
    std::vector<std::string> break_match_filters;
    std::vector<std::string> exec_before_dl_cmd;
    std::vector<std::string> js_runtimes;
    std::vector<std::string> remote_components;
    std::string load_info_filename;      // --load-info-json
    bool debug_printtraffic = false;     // --print-traffic
    bool legacy_server_connect = false;
    bool ap_list_mso = false;
    bool dump_intermediate_pages = false;
    bool load_pages = false;
    bool rm_cachedir = false;            // --rm-cache-dir
    bool list_impersonate_targets = false;
    bool list_extractor_descriptions = false;
    bool update_self = false;            // --update
    bool no_check_certificate = false;   // --no-check-certificates
    bool useid = false;                  // --use-id (deprecated)
    bool force_overwrites = false;
    bool extract_audio = false;  // -x
    std::string audio_format;    // --audio-format (mp3/wav/...; empty=best)
    bool help = false;
    bool version = false;
    bool no_update_check = false;  // --no-update-check
    std::string format_spec;  // empty = best
    std::string output_template = "%(title)s [%(id)s].%(ext)s";
    std::string user_agent;
    std::string cookies_file;         // --cookies FILE (load + save back)
    std::string cookies_from_browser; // --cookies-from-browser SPEC
    // Subtitles (yt-dlp names in comments).
    bool write_subs = false;        // --write-subs
    bool write_auto_subs = false;   // --write-auto-subs
    bool all_subs = false;          // --all-subs
    bool list_subs = false;         // --list-subs
    std::vector<std::string> sub_langs;  // --sub-langs (comma-split)
    std::string sub_format = "best";     // --sub-format
    std::string convert_subs;            // --convert-subs FMT
    bool embed_subs = false;             // --embed-subs
    // Thumbnails.
    bool write_thumbnail = false;        // --write-thumbnail
    bool write_all_thumbnails = false;   // --write-all-thumbnails
    bool list_thumbnails = false;        // --list-thumbnails
    std::string convert_thumbnails;      // --convert-thumbnails FMT
    bool embed_thumbnail = false;        // --embed-thumbnail
    bool skip_download = false;          // --skip-download
    // --max-filesize SIZE (bytes, parsed from e.g. 50k / 44.6M);
    // nullopt = no limit. Wired into the extractor/downloader
    // params as "max_filesize" and enforced during the transfer
    // by the CLI download paths (see cli_run.cpp).  The budget
    // is per item (yt-dlp semantics): sidecars and both merge
    // parts of one item share it, playlist items each get it.
    std::optional<std::int64_t> max_filesize;
    // --socket-timeout SECONDS; nullopt = default (30s whole
    // request). Applied to the HTTP session timeouts; it
    // never widens the probe/security deadlines, which keep
    // their own caps.
    std::optional<double> socket_timeout;
};

struct CliParseResult {
    std::optional<CliOptions> options;  // nullopt on error
    std::string error;
};
CliParseResult parse_cli_args(const std::vector<std::string>& args);
// ---- update check ----
// Embedded version (CMake PROJECT_VERSION via YTDLP_CPP_VERSION).
std::string cli_version();
// Dotted-numeric compare ("v0.1.1" == "0.1.1" < "0.2" < "1.0");
// suffixes after '-' are ignored. Returns <0, 0, >0.
int compare_versions(const std::string& a, const std::string& b);
struct LatestRelease {
    std::string version;  // tag_name without leading 'v'
    std::string url;      // html_url
};
// Parse a GitHub releases/latest JSON body; nullopt when the
// fields are missing/unparseable.
std::optional<LatestRelease> parse_latest_release(const std::string& json);
std::string cli_help_text();
std::string cli_version_text();

// ---- output template ----
// Expand %(field)s / %(field)d / %(field)05d / %(field).20s against
// info merged with the selected format (format fields win). Missing
// fields become "NA" (yt-dlp behaviour). %% is a literal %.
std::string expand_output_template(const std::string& tmpl, const Value& info,
                                   const Value& format);
// Replace characters that are illegal/problematic in file names.
std::string sanitize_filename_component(const std::string& s);

// ---- format selection ----
// All formats of an info dict; synthesizes one from info["url"] when
// there is no formats list.
std::vector<Value> info_formats(const Value& info);
// Pick a format for a -f spec (empty = best). On failure returns
// nullopt and sets *error (when given) to a human-readable reason.
std::optional<Value> select_format(const std::vector<Value>& formats,
                                   const std::string& spec,
                                   std::string* error = nullptr);
// Protocol of a format ("https", "m3u8_native", "http_dash_segments",
// ...), inferred from the URL when the field is absent.
std::string format_protocol(const Value& format);

// ---- display ----
std::string format_info_summary(const Value& info, const std::string& extractor);
std::string format_format_table(const Value& info);

// ---- HLS (exposed for tests) ----
struct HlsSegment {
    std::string url;  // resolved absolute
};
struct HlsPlaylist {
    bool is_master = false;
    // master: variant playlist URLs with bandwidth/height (0 = unknown)
    struct Variant { std::string url; long long bandwidth = 0; long long height = 0; };
    std::vector<Variant> variants;
    // media playlist:
    std::vector<HlsSegment> segments;
    std::optional<std::string> init_url;    // EXT-X-MAP
    std::optional<std::string> key_url;     // EXT-X-KEY AES-128
    std::optional<std::string> key_iv_hex;  // explicit IV, if any
    std::string key_method;                 // "", "NONE", "AES-128", ...
    long long media_sequence = 0;
    bool ended = false;  // EXT-X-ENDLIST present (VOD)
};
HlsPlaylist parse_hls_playlist(const std::string& text, const std::string& base_url);

// ---- runner (injectable for tests) ----
struct CliDeps {
    WebpageFetcher fetch;  // extraction fetcher
    // Session cookie jar shared with the HTTP layer (initial cookies
    // + Set-Cookie updates). Null when no cookies are configured.
    std::shared_ptr<YoutubeDLCookieJar> cookie_jar;
    // Download url to path; returns bytes written or nullopt.
    std::function<std::optional<std::int64_t>(
        const std::string& url,
        const std::map<std::string, std::string>& headers,
        const std::string& path,
        const std::function<void(std::int64_t, std::int64_t)>& progress)>
        download_file;
    // Optional fast paths (real-HTTP deps provide both; fixture
    // deps may leave them empty and the CLI falls back):
    // download_file with the format's exact filesize as a hint
    // (skips the size-probe round-trip), and an in-order streaming
    // download whose sink receives bytes while later chunks are
    // still in flight (used to pipe into ffmpeg for -x).
    std::function<std::optional<std::int64_t>(
        const std::string& url,
        const std::map<std::string, std::string>& headers,
        const std::string& path,
        const std::function<void(std::int64_t, std::int64_t)>& progress,
        std::int64_t expected_size)>
        download_file_sized;
    std::function<std::optional<std::int64_t>(
        const std::string& url,
        const std::map<std::string, std::string>& headers,
        const std::function<bool(const char*, size_t)>& sink,
        const std::function<void(std::int64_t, std::int64_t)>& progress,
        std::int64_t expected_size)>
        download_stream;
    // Optional: fetch the GitHub releases/latest JSON body for
    // the update check (short timeout; empty = never check).
    std::function<std::optional<std::string>()> fetch_latest_release;
    // Fetch bytes (HLS playlists/segments/keys).
    std::function<std::optional<std::string>(
        const std::string& url,
        const std::map<std::string, std::string>& headers)>
        get_bytes;
    // Capped variants (--max-filesize): max_bytes is enforced
    // during the transfer, not measured after it.  Real-HTTP
    // deps provide all three; fixture deps may leave them empty
    // and the CLI falls back to the uncapped calls plus its
    // post-download size check.
    std::function<std::optional<std::int64_t>(
        const std::string& url,
        const std::map<std::string, std::string>& headers,
        const std::string& path,
        const std::function<void(std::int64_t, std::int64_t)>& progress,
        std::int64_t expected_size, std::int64_t max_bytes,
        bool* max_bytes_exceeded)>
        download_file_capped;
    std::function<std::optional<std::int64_t>(
        const std::string& url,
        const std::map<std::string, std::string>& headers,
        const std::function<bool(const char*, size_t)>& sink,
        const std::function<void(std::int64_t, std::int64_t)>& progress,
        std::int64_t expected_size, std::int64_t max_bytes,
        bool* max_bytes_exceeded)>
        download_stream_capped;
    std::function<std::optional<std::string>(
        const std::string& url,
        const std::map<std::string, std::string>& headers,
        std::int64_t max_bytes)>
        get_bytes_capped;
    // --newline / --progress-with-newline: progress lines end
    // with a newline instead of carriage-return overwrite.
    bool progress_with_newline = false;
};
// Real-HTTP deps (libcurl/curl via http_fetcher). cookie_jar, when
// given, seeds the session and receives Set-Cookie updates.
CliDeps make_default_cli_deps(
    const std::string& user_agent = "",
    std::shared_ptr<YoutubeDLCookieJar> cookie_jar = nullptr,
    std::optional<double> socket_timeout = std::nullopt,
    double sleep_interval_requests = 0,
    bool progress_with_newline = false);

// Load cookies for --cookies / --cookies-from-browser into one jar.
// --cookies: an existing file is loaded (Netscape format); a missing
// file starts empty and is written back by save_cli_cookies().
// Throws std::runtime_error with a user-facing message on failure
// (bad file, unknown browser, profile/database not found, ...).
// Returns nullopt when neither option is set. Cookie values are
// never logged.
std::optional<std::shared_ptr<YoutubeDLCookieJar>> load_cli_cookies(
    const CliOptions& opts);
// Save the jar back to --cookies FILE (yt-dlp behaviour). No-op when
// --cookies was not given. Throws std::runtime_error on write failure.
void save_cli_cookies(const CliOptions& opts,
                      const std::shared_ptr<YoutubeDLCookieJar>& jar);

// Returns a process exit code: 0 ok, 1 extraction/download failure,
// 2 usage error. Never throws.
int run_cli(const std::vector<std::string>& args, const CliDeps& deps,
            std::ostream& out, std::ostream& err);

}  // namespace ytdlp
