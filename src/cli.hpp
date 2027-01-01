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
//         --referer URL      set the HTTP Referer
//         --add-headers FIELD:VALUE
//                            custom HTTP header (repeatable)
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
//         --write-info-json / --write-description / --write-link
//                            (+ --write-url/webloc/desktop-link,
//                            --clean-info-json, --write-comments,
//                            --write-playlist-metafiles)
//         --load-info-json FILE  process a saved info dict instead
//                            of extracting a URL (URLs are ignored)
//   Login is cookie-based only (--cookies / --cookies-from-browser);
//   username/password/netrc/OAuth login is not supported.
//     -h, --help / --version
//   Bare URL = info summary + download best format (like yt-dlp).
//   Direct HTTP(S) files and HLS (VOD, incl. AES-128) download
//   natively; RTMP/RTMPE delegate to ffmpeg; DASH/etc. fail
//   with an explicit error.
#pragma once

#include <cstdint>
#include <array>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <ostream>
#include <string>
#include <vector>

#include "cli_wire_download.hpp"
#include "cli_wire_network.hpp"
#include "cli_wire_selection.hpp"
#include "cli_wire_files.hpp"
#include "cli_wire_write.hpp"
#include "cookies.hpp"
#include "extractor_net.hpp"
#include "cli_wire_post.hpp"
#include "infodict.hpp"

namespace ytdlp {

// One --retry-sleep [TYPE:]EXPR entry, upstream parse_sleep_func
// shape: op is "" (plain/implicit-linear), "linear" or "exp";
// sleep(n) is min(start + step*n, limit) for linear (step
// defaults to start when op/limit is present, else 0) and
// min(start * base**n, limit) for exp (base defaults to 2).
// limit/step are nullopt when the EXPR omitted them.
struct RetrySleepSpec {
    std::string op;
    double start = 0;
    std::optional<double> limit;
    std::optional<double> step;
    std::string expr;  // as given, for params/diagnostics
};

// --check-formats family (upstream dest check_formats, default
// None): Selected = 'selected' (probe candidates during format
// selection), All = True (probe every format/thumbnail before
// listing/selection), None = False (never probe, including the
// implicit has_drm/__needs_testing probe Unset performs).
enum class CheckFormatsMode { Unset, Selected, All, None };

struct CliOptions {
    std::vector<std::string> urls;
    bool tui = false;  // --tui (interactive format picker; not upstream)
    bool list_formats = false;
    bool dump_json = false;
    bool simulate = false;   // -s/--simulate (explicit)
    // --no-simulate: download even when a printing/listing option
    // (-j/-F/--get-*/--list-*) would otherwise imply simulate.
    // Last of --simulate/--no-simulate wins, like yt-dlp.
    bool no_simulate = false;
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
    // --no-playlist / --yes-playlist share one dest upstream
    // (store_true / store_false): the last one wins, default
    // false. Wired into params["noplaylist"] for _yes_playlist.
    bool noplaylist = false;
    bool force_generic_extractor = false;  // --force-generic-extractor
    // --default-search PREFIX; nullopt = not given (upstream
    // default None -> Generic uses "fixup_error"). An explicitly
    // empty value is kept: upstream then prepends ":".
    std::optional<std::string> default_search;
    std::string date;               // --date
    std::string dateafter;          // --dateafter
    std::string datebefore;         // --datebefore
    std::string batch_file;         // --batch-file
    bool list_extractors = false;   // --list-extractors
    bool print_json = false;        // --print-json
    bool dump_single_json = false;  // --dump-single-json
    // --print/-O [WHEN:]TEMPLATE and --print-to-file [WHEN:]TEMPLATE
    // FILE (yt-dlp forceprint/print_to_file). WHEN defaults to
    // "video"; early WHENs imply --simulate unless --no-simulate.
    std::vector<std::pair<std::string, std::string>> print_templates;
    std::vector<std::array<std::string, 3>> print_to_file;
    double sleep_interval = 0;      // --sleep-interval
    double max_sleep_interval = 0;  // --max-sleep-interval
    std::vector<std::string> download_sections;  // --download-sections
    double sleep_interval_requests = 0;  // --sleep-requests
    bool consoletitle = false;           // --console-title
    bool progress_with_newline = false;  // --progress-with-newline
    // Verbosity/display (yt-dlp dest names). quiet/noprogress are
    // tri-state: nullopt = upstream default resolution (quiet from
    // get-*/-j/--print-json, noprogress from resolved quiet).
    std::optional<bool> quiet;           // -q/--quiet, --no-quiet
    bool no_warnings = false;            // --no-warnings
    std::optional<bool> noprogress;      // --no-progress/--progress
    std::map<std::string, std::string> progress_template;
    double progress_delta = 0;           // --progress-delta SECONDS
    bool verbose = false;                // -v/--verbose
    bool write_pages = false;            // --write-pages
    std::map<std::string, std::string> color;  // --color/--no-colors
    bool continue_dl = true;             // --continue/--no-continue
    bool add_metadata = false;           // --add-metadata
    // Tri-state like upstream (default None): --add-metadata
    // implies chapters/infojson unless explicitly disabled.
    std::optional<bool> add_chapters;    // --add-chapters
    std::optional<bool> embed_info_json; // --embed-info-json
    bool split_chapters = false;         // --split-chapters
    std::string audio_quality;           // --audio-quality
    std::string remux_video;             // --remux-video
    std::string recode_video;            // --recode-video
    std::string concat_playlist;         // --concat-playlist
    std::vector<std::string> sponsorblock_mark;
    std::vector<std::string> sponsorblock_remove;
    std::string sponsorblock_api;
    std::string sponsorblock_chapter_title =
        "[SponsorBlock]: %(category_names)l";
    bool no_sponsorblock = false;
    std::vector<std::string> parse_metadata;   // --parse-metadata
    std::vector<std::string> match_filters;    // --match-filters
    std::vector<std::string> break_match_filters;
    std::string download_archive;              // --download-archive
    bool break_on_existing = false;            // --break-on-existing
    bool break_on_reject = false;              // --break-on-reject
    bool force_write_download_archive = false; // --force-write-archive
    bool break_per_url = false;                // --break-per-input
    std::string match_title;                   // --match-title
    std::string reject_title;                  // --reject-title
    std::vector<std::string> exec_before_dl_cmd;
    // --exec [WHEN:]CMD, repeatable; WHEN is one of POSTPROCESS_WHEN
    // (pre_process/after_filter/video/before_dl/post_process/
    // after_move/after_video/playlist), default after_move.
    // --no-exec clears it. exec_before_dl_cmd folds into
    // exec_cmd["before_dl"] unless that is already set (upstream
    // conflict rule: --exec-before-download is then ignored).
    std::map<std::string, std::vector<std::string>> exec_cmd;
    // --js-runtimes RUNTIME[:PATH] (repeatable) /
    // --no-js-runtimes (clear). Default is deno only, like
    // upstream; clearing must reach the solver gate so deno
    // is not run after an explicit opt-out.
    std::vector<std::string> js_runtimes = {"deno"};
    std::vector<std::string> remote_components;
    std::string load_info_filename;      // --load-info-json
    bool debug_printtraffic = false;     // --print-traffic
    bool legacy_server_connect = false;
    bool ap_list_mso = false;
    bool dump_intermediate_pages = false;
    bool load_pages = false;
    bool rm_cachedir = false;            // --rm-cache-dir
    // --cache-dir DIR / --no-cache-dir share one dest upstream
    // (cachedir: DIR / False / None), so the last one wins.
    std::string cache_dir;               // --cache-dir DIR ("" = unset)
    bool no_cache_dir = false;           // --no-cache-dir
    bool list_impersonate_targets = false;
    bool list_extractor_descriptions = false;
    bool update_self = false;            // --update
    CliWirePostOptions post_wire;  // cli_wire_post.hpp (worker 8/8)
    bool no_check_certificate = false;   // --no-check-certificates
    bool useid = false;                  // --use-id (deprecated)
    bool force_overwrites = false;
    bool no_overwrites = false;  // -w/--no-overwrites
    // -P/--paths [TYPES:]PATH; only home/temp are consumed by
    // this CLI (other types are an explicit parse error).
    std::map<std::string, std::string> paths;
    bool restrict_filenames = false;  // --restrict-filenames
    // --windows-filenames/--no-windows-filenames; nullopt is
    // the upstream default (platform-dependent).
    std::optional<bool> windows_filenames;
    long trim_filenames = 0;  // --trim-filenames LENGTH (0 = off)
    CliFileOptions files;  // filesystem/output options (cli_wire_files)
    bool extract_audio = false;  // -x
    std::string audio_format;    // --audio-format (mp3/wav/...; empty=best)
    bool help = false;
    bool version = false;
    bool no_update_check = false;  // --no-update-check
    std::string format_spec;  // empty = best; --all-formats sets "all"
    // -S/--format-sort SORTORDER (repeatable, comma-separated):
    // upstream _list_from_options_callback with append=-1, so a
    // later -S prepends (takes precedence over) earlier ones.
    // --format-sort-reset clears the list; --format-sort-force /
    // --S-force and --no-format-sort-force share one dest
    // (last wins, default false). Consumed by sort_info_formats()
    // for CLI listing/selection and emitted as params
    // format_sort/format_sort_force for the library layer.
    std::vector<std::string> format_sort;
    bool format_sort_force = false;
    // --(no-)video-multistreams / --(no-)audio-multistreams:
    // nullopt = not given (upstream default None, resolved
    // against --compat-options multistreams, else false).
    std::optional<bool> allow_multiple_video_streams;
    std::optional<bool> allow_multiple_audio_streams;
    bool prefer_free_formats = false;  // --(no-)prefer-free-formats
    // --merge-output-format FORMAT (upstream dest
    // merge_output_format, default None): "/"-separated container
    // preferences for a merged download, ignored when no merge is
    // required. Validated at parse time like upstream
    // validate_options (re.match prefix semantics, see
    // valid_merge_output_format).
    std::optional<std::string> merge_output_format;
    // --allow-unplayable-formats / --no-allow-unplayable-formats
    // (upstream dest allow_unplayable_formats, default False):
    // keep DRM/unplayable formats selectable and downloadable,
    // do not merge them, and disable the conflicting
    // postprocessor options (see parse_cli_args finalize).
    bool allow_unplayable_formats = false;
    // --allow-dynamic-mpd/--no-ignore-dynamic-mpd vs
    // --ignore-dynamic-mpd/--no-allow-dynamic-mpd (upstream dest
    // dynamic_mpd, default True): process dynamic DASH manifests.
    bool dynamic_mpd = true;
    // "X is ignored since --allow-unplayable-formats was given"
    // lines resolved at parse time; run_cli prints them as
    // WARNINGs (upstream report_conflict warnings).
    std::vector<std::string> unplayable_conflict_warnings;
    std::string output_template = "%(title)s [%(id)s].%(ext)s";
    std::optional<std::string> user_agent;  // --user-agent
    std::optional<std::string> referer;     // --referer
    // --add-headers FIELD:VALUE, repeatable; keys lowercased
    // (upstream _dict_from_options_callback), later wins.
    std::map<std::string, std::string> headers;
    std::string cookies_file;         // --cookies FILE (load + save back)
    std::string cookies_from_browser; // --cookies-from-browser SPEC
    // Auth options with a params consumer (see cli_wire_auth.hpp).
    // nullopt = not given; values are never logged.
    std::optional<std::string> video_password;  // --video-password
    std::optional<std::string> ap_mso;          // --ap-mso
    std::optional<std::string> ap_username;     // --ap-username
    std::optional<std::string> ap_password;     // --ap-password
    // Subtitles (yt-dlp names in comments).
    bool write_subs = false;        // --write-subs
    bool write_auto_subs = false;   // --write-auto-subs
    bool all_subs = false;          // --all-subs
    bool list_subs = false;         // --list-subs
    std::vector<std::string> sub_langs;  // --sub-langs (comma-split)
    std::string sub_format = "best";     // --sub-format
    std::string convert_subs;            // --convert-subs FMT
    bool embed_subs = false;             // --embed-subs
    double sleep_interval_subtitles = 0;  // --sleep-subtitles
    // Thumbnails.
    bool write_thumbnail = false;        // --write-thumbnail
    bool write_all_thumbnails = false;   // --write-all-thumbnails
    bool list_thumbnails = false;        // --list-thumbnails
    std::string convert_thumbnails;      // --convert-thumbnails FMT
    bool embed_thumbnail = false;        // --embed-thumbnail
    bool skip_download = false;          // --skip-download/--no-download
    // --test (hidden upstream): downloader test mode, NOT
    // simulate -- HTTP downloads stop at 10241 bytes, fragment
    // downloaders fetch only the first fragment, ffmpeg gets
    // -fs 10241 (upstream params['test']).  Wired into params
    // and into the CLI's direct HTTP/HLS/fragment paths.
    bool test = false;                   // --test
    // --encoding ENCODING: force the output encoding for
    // stdout/stderr messages (upstream write_string with
    // params['encoding'], unrepresentable chars dropped).
    // nullopt = unset (UTF-8); "" = upstream falsy fallback.
    std::optional<std::string> encoding; // --encoding
    // --bidi-workaround: run display lines through bidiv or
    // fribidi from PATH; when neither exists, warn once with
    // the upstream text and print untransformed.
    bool bidi_workaround = false;        // --bidi-workaround
    // Metafiles (yt-dlp Filesystem / Internet Shortcut options).
    // write_info_json/clean_infojson/allow_playlist_files are
    // tri-state upstream (None = unset): --write-comments implies
    // write-info-json only when it was never set either way, and
    // clean/playlist-metafiles default to true.
    bool write_description = false;      // --write-description
    std::optional<bool> write_info_json; // --write-info-json
    std::optional<bool> allow_playlist_files;  // --write-playlist-metafiles
    std::optional<bool> clean_infojson;  // --clean-info-json
    bool write_comments = false;         // --write-comments/--get-comments
    bool write_link = false;             // --write-link (platform default)
    bool write_url_link = false;         // --write-url-link
    bool write_webloc_link = false;      // --write-webloc-link
    bool write_desktop_link = false;     // --write-desktop-link
    bool write_annotations = false;      // --write-annotations (deprecated)
    WriteOptions write;  // cli_wire_write (params/deprecated)
    // --max-filesize SIZE (bytes, parsed from e.g. 50k / 44.6M);
    // nullopt = no limit. Wired into the extractor/downloader
    // params as "max_filesize" and enforced during the transfer
    // by the CLI download paths (see cli_run.cpp).  The budget
    // is per item (yt-dlp semantics): sidecars and both merge
    // parts of one item share it, playlist items each get it.
    std::optional<std::int64_t> max_filesize;
    // --min-filesize SIZE: abort a format download whose size
    // is smaller than SIZE (yt-dlp semantics: per format, an
    // exact filesize is refused up front and the transferred
    // byte count is checked afterwards; equal size passes).
    std::optional<std::int64_t> min_filesize;
    // --min-views / --max-views COUNT, --age-limit YEARS:
    // skip items outside the view-count range / above the
    // viewer's age (missing view_count/age_limit never skips;
    // equal values pass).  Applied before any listing,
    // printing or download, like upstream _match_entry.
    std::optional<std::int64_t> min_views;
    std::optional<std::int64_t> max_views;
    std::optional<std::int64_t> age_limit;
    // --max-downloads NUMBER: stop after NUMBER counted items
    // (0 = unlimited, upstream `params.get(...) or 'inf'`;
    // negative stops after the first counted item).  Skipped
    // (views/age) and list-only items do not count.
    // --break-per-input resets the count per input URL
    // instead of aborting the remaining queue (exit 101).
    std::optional<std::int64_t> max_downloads;
    bool break_per_input = false;  // --break-per-input
    // --socket-timeout SECONDS; nullopt = default (30s whole
    // request). Applied to the HTTP session timeouts; it
    // never widens the probe/security deadlines, which keep
    // their own caps.
    std::optional<double> socket_timeout;
    // --proxy URL; nullopt = unspecified, "" = explicit direct.
    // Both are direct at the CLI layer: env proxies are never
    // read implicitly (secaudit mid); only an explicit value
    // routes through a proxy.
    std::optional<std::string> proxy;
    // Network / geo options (yt-dlp dest names in comments).
    std::optional<std::string> source_address;     // --source-address/-4/-6
    std::optional<std::string> geo_verification_proxy;
    std::string geo_bypass = "default";  // --xff/--geo-bypass* raw value
    bool enable_file_urls = false;       // --enable-file-urls
    // Retry/rate options (upstream defaults). Retry counts are
    // doubles so "inf"/"infinite" is representable; finite
    // values are non-negative integers (validated at parse
    // time, Python int() syntax). Params encoding caps them
    // at INT32_MAX (see retry_rate_params) because several
    // downloader consumers cast params to int.
    double retries = 10;              // -R/--retries
    double fragment_retries = 10;     // --fragment-retries
    double file_access_retries = 3;   // --file-access-retries
    double extractor_retries = 3;     // --extractor-retries
    // -r/--limit-rate/--rate-limit and --throttled-rate, in
    // bytes/second after upstream parse_bytes rounding
    // (1024-based suffixes, round-half-even); nullopt = unset.
    // limit-rate must round to > 0, throttled-rate may be 0.
    // Values above INT64_MAX are capped there (effectively
    // unlimited) instead of overflowing consumer casts.
    std::optional<double> ratelimit;
    std::optional<double> throttledratelimit;
    // -N/--concurrent-fragments (optparse int syntax: 0x/0b/
    // leading-0 octal); strictly positive (0/negative/fraction
    // are parse errors, never silently 1), capped at
    // INT32_MAX. Consumers cap effective workers at 32 and at
    // the fragment count; CLI HLS/fragment loops stay
    // sequential under --max-filesize so the transfer cap
    // stays exact, and append strictly in order.
    long long concurrent_fragment_downloads = 1;
    // --retry-sleep by type (http/fragment/file_access/
    // extractor); empty EXPR erases the type, as upstream.
    std::map<std::string, RetrySleepSpec> retry_sleep;
    // --downloader/--external-downloader [PROTO:]NAME (repeatable):
    // protocol key ("http", "ftp", "m3u8", "dash", "rtmp") or
    // "default" -> downloader name/path ("native", "aria2c",
    // "axel", "curl", "ffmpeg", "httpie", "wget", or a path whose
    // basename identifies one of those).  Wired into params as
    // "external_downloader" and honoured by the CLI download
    // paths (see cli_run.cpp); unknown names are a parse error,
    // like upstream's validation.
    std::map<std::string, std::string> external_downloader;
    // --downloader-args/--external-downloader-args NAME:ARGS
    // (repeatable): downloader key ("aria2c", ..., "ffmpeg_i",
    // "ffmpeg_o2", or "default" for bare ARGS) -> shlex-split
    // argument list.  Wired into params as
    // "external_downloader_args"; the arguments reach the tool
    // as separate argv entries, never through a shell.
    std::map<std::string, std::vector<std::string>>
        external_downloader_args;
    // Bare --downloader-args were remapped onto the default
    // downloader (upstream compat) or apply to all external
    // downloaders; run_cli prints the upstream warning once.
    // Empty when no warning is due.
    std::string external_downloader_args_warning;
    // --hls-prefer-native / --hls-prefer-ffmpeg; nullopt = unset
    // (CLI default is the native HLS downloader).  Wired into
    // params as "hls_prefer_native".
    std::optional<bool> hls_prefer_native;
    // General/verbosity options wired by cli_wire_general.cpp:
    // upstream dest name -> value, merged into extractor/downloader
    // params by apply_general_params() in cli_run.cpp.
    Value general_params = Value::object({});
    // Network option group (proxy/source-address/geo/headers/...);
    // see cli_wire_network.hpp.  legacy_server_connect /
    // no_check_certificate / list_impersonate_targets above mirror
    // the fields of the same name in here for existing callers.
    NetworkCliOptions network;
    // Playlist / video-selection options (cli_wire_selection.hpp):
    // --playlist-items/-start/-end, --no/--yes-playlist,
    // --(no-)flat-playlist, --(no-)lazy-playlist, --max-downloads,
    // --skip-playlist-after-errors, --min-filesize,
    // --(no-)write-playlist-metafiles.
    CliSelectionOptions selection;
    // Download-family options (cli_wire_download.hpp).
    DownloadWireOptions download_wire;
    CheckFormatsMode check_formats = CheckFormatsMode::Unset;
    // --list-formats-as-table (default) / --list-formats-old /
    // --no-list-formats-as-table (upstream listformats_table).
    bool listformats_table = true;
};

// Effective writesubtitles after yt-dlp's dependency resolution
// (__init__.py: --all-subs promotes to --write-subs unless
// --embed-subs/--write-auto-subs, and --embed-subs promotes unless
// --write-auto-subs). Manual subtitles are selected iff this holds;
// in particular --embed-subs + --write-auto-subs selects automatic
// captions only, and --all-subs alone writes manual subtitles.
inline bool effective_write_subs(const CliOptions& o) {
    return o.write_subs ||
           (!o.write_auto_subs && (o.all_subs || o.embed_subs));
}


// Downloader/extractor params for the retry/rate options
// above, upstream ydl_opts keys: retries, fragment_retries,
// file_access_retries, extractor_retries, ratelimit,
// throttledratelimit, concurrent_fragment_downloads,
// retry_sleep_functions. Retry counts (incl. inf) are capped
// at INT32_MAX and rates at INT64_MAX so no consumer cast is
// UB. A retry-sleep entry whose sleep is constant encodes as
// a number of seconds (the shape downloader_common reads);
// a varying linear/exp entry encodes as a spec object
// {op,start,limit,step,expr} for a future consumer and is
// currently not evaluated (known divergence, see README).
Value retry_rate_params(const CliOptions& opts);


struct CliParseResult {
    std::optional<CliOptions> options;  // nullopt on error
    std::string error;
};
CliParseResult parse_cli_args(const std::vector<std::string>& args);
// Effective CLI HTTP headers (upstream __init__ + YoutubeDL
// canonicalisation): --add-headers as the base, --user-agent /
// --referer win over a same-name --add-headers entry, and a
// Cookie entry is excluded (it is scoped into the cookie jar by
// apply_cli_header_cookies, never sent unscoped).
std::map<std::string, std::string> cli_http_headers(
    const CliOptions& opts);
// Scope a --add-headers Cookie value into `jar` for the host of
// each input URL in opts.urls (upstream _load_cookies /
// _apply_header_cookies); no-op without a Cookie header.
void apply_cli_header_cookies(const CliOptions& opts,
                              YoutubeDLCookieJar& jar);
// Upstream _match_entry view/age filter: returns the skip
// reason ("Skipping ...") when --min-views/--max-views/
// --age-limit reject this info dict, nullopt when it passes
// (including missing view_count/age_limit).  Exposed for tests.
std::optional<std::string> limits_skip_reason(const Value& info,
                                              const CliOptions& opts);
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
// With presorted=true, `formats` is already in FormatSorter order
// (worst first, best last, see sort_info_formats) and selection
// follows that order with upstream pools: best/worst pick the
// last/first muxed format (falling back to any format when none
// is muxed), bestvideo/bestaudio the last video-/audio-only
// format, an extension the last format with that ext, and an
// exact format_id the last match. Without it, the CLI's own
// score ranking is used (the historical default).
// prefer_free_formats swaps the container-extension tie-break to
// the upstream free order (webm > mp4, ogg/opus/webm > m4a) in
// the score-ranked path; in the presorted path it is already
// encoded in the FormatSorter order (sort_info_formats).
std::optional<Value> select_format(const std::vector<Value>& formats,
                                   const std::string& spec,
                                   std::string* error = nullptr,
                                   bool presorted = false,
                                   bool prefer_free_formats = false);
// Apply one -S/--format-sort value: comma-split, strip, drop
// empties, validate each item against FormatSorter.regex
// (upstream validate_options), then prepend to opts.format_sort
// (append=-1 callback). Returns false + *error on an invalid
// item or when the item/count caps are exceeded (fail-closed:
// a sort order is never silently truncated).
bool apply_format_sort_value(CliOptions& opts, const std::string& value,
                             std::string* error);
// Effective user sort list: opts.format_sort plus, when
// --compat-options contains format-sort, FormatSorter.ytdl_default
// appended (upstream __init__ compat handling).
std::vector<std::string> effective_format_sort(const CliOptions& opts);
// True when the CLI must order formats with FormatSorter: a
// non-empty effective sort list or --format-sort-force (force
// alone drops the priority fields ie_pref/hasvid from the front
// of the default order, so it changes ordering by itself).
bool format_sort_active(const CliOptions& opts);
// Sort info["formats"] in place (worst first, best last) with
// FormatSorter, honouring the effective user sort, force flag,
// the extractor's _format_sort_fields and prefer_free_formats /
// verbose params when present in opts.general_params. No-op
// (returns "") when format_sort_active() is false or there is
// no formats array. Returns an error message (and leaves the
// order unspecified) on an invalid extractor sort field or a
// formats list beyond the safety cap, instead of silently
// keeping the extractor order. Deprecation warnings and, under
// --verbose, the upstream sort-order debug lines go to *log
// when given.
std::string sort_info_formats(Value& info, const CliOptions& opts,
                              std::ostream* log = nullptr);
// Effective multistreams flags: explicit --(no-)*multistreams
// wins; otherwise --compat-options multistreams turns both on
// (upstream set_default_compat); otherwise false.
bool effective_allow_multiple_video_streams(const CliOptions& o);
bool effective_allow_multiple_audio_streams(const CliOptions& o);
// Upstream _merge stream pruning for one merge step: when a
// stream type may not repeat, later formats carrying it are
// dropped (including the enumerate/pop skip quirk), as are
// formats with neither stream. Order is preserved.
std::vector<Value> prune_merge_formats(
    const std::vector<Value>& formats, bool allow_multiple_video,
    bool allow_multiple_audio);
// Output container for merging `parts` (upstream
// get_compatible_ext; prefer_free_formats prefers webm, then
// mkv; multiple streams of one type force mkv).
std::string merged_output_ext(const std::vector<Value>& parts,
                              bool prefer_free_formats);
// "all" / "all[filter]..." selection: every matching format,
// best first (upstream yields the sorted list reversed;
// presorted input is already worst->best, so it is reversed
// as-is instead of score-ranked).
// Empty result sets *error.
std::vector<Value> select_all_formats(
    const std::vector<Value>& formats, const std::string& spec,
    std::string* error = nullptr, bool prefer_free_formats = false,
    bool presorted = false);
// "mergeall" / "mergeall[filter]...": every format with a
// stream merged into one group, pruned per the multistreams
// flags exactly like upstream's iterative _merge.
std::vector<Value> select_mergeall_formats(
    const std::vector<Value>& formats, const std::string& spec,
    bool allow_multiple_video, bool allow_multiple_audio,
    std::string* error = nullptr, bool prefer_free_formats = false,
    bool presorted = false);
// Protocol of a format ("https", "m3u8_native", "http_dash_segments",
// ...), inferred from the URL when the field is absent.
std::string format_protocol(const Value& format);
// Upstream validate_options merge-output-format check:
// re.match(r'(avi|flv|mkv|mov|mp4|webm)(/(...))*', value), i.e.
// a prefix match -- any value starting with a supported
// container passes ("mp4junk", "mp4/"), "MP4"/""/"/mp4" fail.
bool valid_merge_output_format(const std::string& value);
// Merged-download container for the selected formats, upstream
// _merge -> get_compatible_ext with the --merge-output-format
// preferences (supported entries only; junk entries upstream's
// prefix validation lets through are dropped instead of becoming
// a filename extension / ffmpeg muxer name). Without the option
// this replaces the old hardcoded webm->mkv / else-mp4 rule with
// the codec-aware upstream result, plus the webm+embed-thumbnail
// -> mkv rule (only when merge_output_format is unset).
std::string cli_merge_output_ext(const CliOptions& opts,
                                 const Value& info,
                                 const std::vector<Value>& selected);

// ---- display ----
// presorted, when given, is the FormatSorter-ordered format list
// to display/select from instead of re-ranking by CLI score.
std::string format_info_summary(
    const Value& info, const std::string& extractor,
    const std::vector<Value>* presorted = nullptr);
// -F table. as_table=true: upstream render_formats_table columns
// (ID/EXT/RESOLUTION/.../MORE INFO, empty columns hidden);
// false: the pre-table 4-column layout (format code/extension/
// resolution/note). formats, when given, replaces info["formats"]
// (e.g. the --check-all-formats survivors); rows are listed
// worst -> best like upstream.
// presorted=true: `formats` is already FormatSorter worst->best
// and rows keep that order instead of score ranking.
std::string format_format_table(const Value& info, bool as_table = true,
                                const std::vector<Value>* formats = nullptr,
                                bool presorted = false);
// Effective listformats_table: --compat-options list-formats
// forces the old layout (upstream YoutubeDL.__init__ sets
// listformats_table=False whenever the compat opt is present,
// overriding --list-formats-as-table).
inline bool effective_listformats_table(const CliOptions& o) {
    if (!o.listformats_table) return false;
    if (o.general_params.is_object()) {
        if (const Value* compat = o.general_params.find("compat_opts");
            compat && compat->is_array())
            for (const auto& c : compat->as_array())
                if (c.is_string() && c.as_string() == "list-formats")
                    return false;
    }
    return true;
}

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
    // Resolved display settings, filled by run_cli from CliOptions
    // (fixture deps may also set them directly): suppress progress
    // lines, throttle them to one per progress_delta seconds, and
    // render the 'download' progress template when present.
    bool noprogress = false;
    double progress_delta = 0;
    std::map<std::string, std::string> progress_template;
    // --exec command runner: takes the fully expanded shell command
    // string, returns its exit code. Empty = run_shell_command()
    // (/bin/sh -c, %COMSPEC% /C on Windows). Tests inject a recorder
    // so no real shell command runs.
    std::function<int(const std::string& cmd)> exec_runner;
    // Reachability probe for --check-formats/--check-all-formats:
    // true when the URL answers with HTTP < 400 (416 counts: the
    // resource exists, it is just smaller than the probe Range).
    // The transfer is aborted after a small bounded prefix
    // (upstream _TEST_FILE_SIZE) and the bytes are discarded;
    // headers/cookies are exactly the download's for that format,
    // so the probe never widens the credential or budget boundary.
    // Empty = fall back to get_bytes_capped/get_bytes (fixtures).
    std::function<bool(const std::string& url,
                       const std::map<std::string, std::string>& headers)>
        probe_url;
};
// Real-HTTP deps (libcurl/curl via http_fetcher). cookie_jar, when
// given, seeds the session and receives Set-Cookie updates.
CliDeps make_default_cli_deps(
    const std::string& user_agent = "",
    std::shared_ptr<YoutubeDLCookieJar> cookie_jar = nullptr,
    std::optional<double> socket_timeout = std::nullopt,
    double sleep_interval_requests = 0,
    bool progress_with_newline = false,
    std::optional<std::string> proxy = std::nullopt,
    std::optional<std::string> source_address = std::nullopt,
    const std::map<std::string, std::string>& default_headers = {},
    const NetworkCliOptions& network = {},
    const DownloadWireOptions& download_wire = {});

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

// One resolved --download-sections range (upstream
// download_range_func output). end_time may be +inf for an open
// end ("*10:15-inf") when the duration is unknown.
struct DownloadSectionRange {
    double start_time = 0;
    double end_time = 0;
    std::string title;  // chapter title, empty for time ranges
    int index = -1;     // chapter index, -1 for time ranges
};
// Validate --download-sections values at parse time (upstream
// parse_chapters): "*start-end" time ranges (comma-separated,
// negative = from the end, "inf" only as an open end), "*from-url",
// or a chapter-title regex. Returns false + *error on malformed
// input, non-finite/oversized timestamps, or a bad regex, so a
// typo fails at startup instead of silently downloading all.
bool validate_download_sections(
    const std::vector<std::string>& sections, std::string* error);
// Resolve sections against one info dict (chapters/duration/
// start_time/end_time), mirroring upstream download_range_func:
// chapter regexes first, then time ranges, then *from-url.
// Empty result = no chapter matched (caller downloads nothing).
// Returns nullopt + *error on invalid input.
std::optional<std::vector<DownloadSectionRange>>
resolve_download_sections(const std::vector<std::string>& sections,
                          const Value& info, std::string* error);

// Returns a process exit code: 0 ok, 1 extraction/download failure,
// 2 usage error. Never throws.
int run_cli(const std::vector<std::string>& args, const CliDeps& deps,
            std::ostream& out, std::ostream& err);
// Same, with args already parsed by parse_cli_args(args): main()
// parses once to build deps, so it hands the result over instead
// of paying a second parse. Parse errors and --help/--version
// (without --batch-file) are answered without spawning the
// 512 MiB-stack worker thread.
int run_cli(const std::vector<std::string>& args, CliParseResult parsed,
            const CliDeps& deps, std::ostream& out, std::ostream& err);

}  // namespace ytdlp
