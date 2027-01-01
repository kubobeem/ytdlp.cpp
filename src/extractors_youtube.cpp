// YoutubeIE: port of the video-extraction path of
// yt_dlp/extractor/youtube/_video.py (upstream HEAD 2dac3f3 /
// 2026.12.06 per cpp/README.md; the yt-dlp-src tree in this workspace
// only carries test/testdata, so _VALID_URL/client order follow the
// documented upstream shape, simplified where noted).
//
// Strategy (measured 2026-12-25 against dQw4w9WgXcQ, no login/cookie):
// POST youtubei/v1/player with the ios client, then android_vr.
// (ios first: measured 2026-12-25, android_vr format URLs answered
// 403 on download from this network while ios URLs served 206.)
// Both returned playabilityStatus=OK with 27 formats, every format
// carrying a plain `url` (no signatureCipher, no `n` query param, no
// PO token), so the base path needs no sig/n solving. Web/mweb/tv
// clients without a signatureTimestamp return UNPLAYABLE "The page
// needs to be reloaded"; with the player JS signatureTimestamp,
// tv_samsung and web_safari answer OK and are merged in through
// the sig/n solver below.
//
// API key: none is embedded in source. The player endpoint answered
// without a `key` parameter for both clients above. Only when every
// keyless attempt fails at the fetch/parse level (or returns OK with
// no formats) do we fetch the watch page and reuse the
// INNERTUBE_API_KEY found in its ytcfg at runtime, passed via
// youtube_call_api; the value is never stored in source or logs.
//
// Deviations from upstream _real_extract:
// - extract_id/_real_initialize run on every extraction
//   (webpage_client validation, PREF/SOCS mutations); the
//   _initial_extract webpage+ytcfg+initial_data layer
//   (youtube_initial.cpp) backs the comments/subtitles watch-page
//   enrichment and the API-key fallback, honouring
//   player_skip=webpage/initial_data and webpage_skip=initial_data.
// - The watch page is only downloaded when comments or subtitles
//   are requested (params get_comments / writesubtitles /
//   writeautomaticsub / allsubtitles); then visitorData/dataSyncId
//   extraction, the live_chat subtitle entry and comment paging
//   (sort menu, threads, inline + continuation replies) are wired
//   through the pure helpers, with hard caps (200 next requests,
//   10000 comments, depth 10 by default) where upstream is
//   unbounded. Otherwise like_count, comment_count, heatmap,
//   channel_follower_count and the @handle uploader_id are absent,
//   and chapters come only from the description fallback
//   (upstream's json/engagement-panel sources need initial_data).
//   Metadata otherwise comes from the player response
//   (videoDetails + microformat) only. The youtube_live_chat
//   downloader loop is ported (YoutubeLiveChatFD via
//   make_downloader / the CLI sidecar path); dataSyncId is
//   extracted and parsed but not sent (no auth session here).
// - Sig/n solving is wired for two extra clients merged into the
//   ios/android_vr result: tv_samsung (every format is
//   signatureCipher with an `n` param) and web_safari (HLS
//   manifest with an `/n/` challenge, pre-merged formats). Both
//   need the player JS (signatureTimestamp + decipher code), so
//   enrichment fetches the embed page and player JS, solves via
//   the built-in JS interpreter when the player carries classic
//   decipher functions and via a sandboxed external JS runtime
//   otherwise (--js-runtimes selection, deno > node > quickjs;
//   bun is not used, it has no sandbox), and is skipped entirely
//   when no enabled runtime is available (unless
//   YTDLP_CPP_YT_SIG=jsinterp forces the interpreter path) or
//   YTDLP_CPP_NO_YT_SIG is set. The generated harness is
//   cached for 12h under <cache root>/ytdlp-cpp (default
//   ~/.cache/yt-dlp/ytdlp-cpp; --cache-dir relocates it,
//   --no-cache-dir or YTDLP_CPP_YT_SIG_NOCACHE disables it,
//   --rm-cache-dir deletes it). Measured 2026-12-26 on
//   dQw4w9WgXcQ: 30 formats -> 37 (itag 18 cipher-solved, HLS
//   91-96 n-solved), downloads verified. PO tokens are not
//   fetched and configured po_token values are not consumed
//   (both warn explicitly when requested, never silently):
//   none of these clients required one as measured. The
//   _fetch_po_token fetch_pot policy gate and the
//   _report_pot_* warning/skip behaviour are wired through
//   the format/subtitle processors, so a client whose policy
//   requires a token drops those formats/subtitles with the
//   upstream message instead of failing downstream. ios /
//   android_vr keep a measured no-token override (see
//   gvs_pot_policy_for).
// - ios HLS manifest formats are only fetched when no https
//   format was usable (live streams); upstream also merges them
//   for VOD, which would add ~17 more formats here.
// - Subtitles: youtube_extract_subtitles (youtube_video.cpp) is
//   wired in, so manual/automatic captions carry upstream's 7 fmt
//   variants, vssId language codes, -orig entries and (when the
//   writeautomaticsub/listsubtitles params reach the extractor)
//   translated automatic captions. Subs PO tokens are not fetched:
//   a track whose baseUrl carries exp=xpe/xpv is skipped with
//   the upstream _report_pot_subtitles_skipped message, as
//   upstream does when no subs PO token is provided.
// - _VALID_URL covers youtube.com / youtube-nocookie.com /
//   youtubekids.com (optional single \w+ subdomain, youtube label
//   case-insensitive), youtu.be, and naked 11-char ids, with
//   upstream's list= deferral and videoseries/live_stream
//   lookahead; upstream's long Invidious/Piped mirror host list
//   is not reproduced. Deliberate hardening deviations: a 12+
//   char id is not truncated to 11, and whitespace/control
//   characters anywhere reject the URL.
// - Age-gated / login-required / private / unavailable videos raise
//   ExtractorError with the playability reason; no bypass is tried.
// - Auth (youtube_base): initialize() runs the _perform_login
//   decision (OAuth username = expected error, password login =
//   warning; no credential value is read), _initialize_pref /
//   _initialize_consent cookie writes and cookie-auth detection
//   over ctx.cookie_jar; mark_watched sends the videostats
//   requests when the upstream gate (mark_watched param +
//   cookies/username) is open, and warns explicitly when it is
//   requested but the gate is shut. The CLI still explicit-errors
//   --username/--password/--netrc before extraction, so the
//   _perform_login path is reachable via library params.
#include "extractors_youtube.hpp"
#include "cache.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <random>
#include <set>
#include <string>
#include <utility>
#include <vector>
#if !defined(_WIN32)
#include <unistd.h>  // mkstemp/write/close for the quickjs temp file
#endif

#include "jsinterp.hpp"
#include "jsruntime.hpp"
#include "process_runner.hpp"
#include "safe_parse.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"
#include "youtube_base.hpp"
#include "youtube_call_api.hpp"
#include "youtube_initial.hpp"
#include "youtube_video.hpp"
#if defined(__unix__) || defined(__APPLE__)
#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>
#endif

namespace ytdlp {
namespace {

const Value* dig(const Value& v, std::initializer_list<const char*> ks) {
    const Value* p = &v;
    for (auto k : ks) {
        if (!p) return nullptr;
        p = p->find(k);
    }
    return p;
}
std::optional<std::string> dig_str(const Value& v,
                                   std::initializer_list<const char*> ks) {
    const Value* p = dig(v, ks);
    if (p && p->is_string() && !p->as_string().empty()) return p->as_string();
    return std::nullopt;
}
std::optional<double> dig_num(const Value& v,
                              std::initializer_list<const char*> ks) {
    const Value* p = dig(v, ks);
    if (!p) return std::nullopt;
    if (p->is_number()) return p->as_number();
    if (p->is_string() && !p->as_string().empty())
        return parse_double(p->as_string());
    return std::nullopt;
}
// ISO-8601 "2009-10-25T06:57:33-07:00" / "2009-10-25" -> epoch seconds.
std::optional<long long> iso_to_epoch(const std::string& s) {
    int y, mo, d;
    if (std::sscanf(s.c_str(), "%d-%d-%d", &y, &mo, &d) != 3)
        return std::nullopt;
    int hh = 0, mi = 0, ss = 0;
    long long offset = 0;
    size_t t = s.find('T');
    if (t != std::string::npos) {
        std::sscanf(s.c_str() + t + 1, "%d:%d:%d", &hh, &mi, &ss);
        // Trailing +HH:MM / -HH:MM / Z after the time part.
        size_t sign = s.find_first_of("+-", t + 1);
        if (sign != std::string::npos) {
            int oh = 0, om = 0;
            std::sscanf(s.c_str() + sign + 1, "%d:%d", &oh, &om);
            offset = oh * 3600LL + om * 60LL;
            if (s[sign] == '-') offset = -offset;
        }
    }
    // Days from civil (Howard Hinnant's algorithm).
    long long yy = y - (mo <= 2);
    long long era = (yy >= 0 ? yy : yy - 399) / 400;
    long long yoe = yy - era * 400;
    long long mp = (mo + 9) % 12;
    long long doy = (153 * mp + 2) / 5 + d - 1;
    long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = era * 146097 + doe - 719468;
    return days * 86400 + hh * 3600LL + mi * 60LL + ss - offset;
}

// Human-readable playability failure, or nullopt when playable.
// Message classification follows upstream's no-formats block
// (youtube_classify_no_formats) on this response's status; the
// caller has no authenticated session or geo country list here.
std::optional<std::string> playability_error(const Value& pr,
                                             const std::string& video_id) {
    auto status = dig_str(pr, {"playabilityStatus", "status"});
    if (!status || *status == "OK") return std::nullopt;
    const Value* ps = dig(pr, {"playabilityStatus"});
    if (ps) {
        if (auto err = youtube_classify_no_formats({*ps}, false))
            return video_id + ": " + err->message;
    }
    return video_id + ": This video is unavailable";
}

struct Client {
    const char* name;        // upstream client name (android_vr, ios)
    const char* user_agent;
    Value context_client;    // Innertube context.client dict
};

std::vector<Client> clients() {
    // Client versions/user-agents as measured working 2026-12-25.
    // No api_key field: see the file header.
    // YTDLP_CPP_YT_CLIENT=ios|android_vr forces that client first
    // (debugging / when one client's URLs are refused downstream).
    std::vector<Client> all = {
        {"ios",
         "com.google.ios.youtube/20.03.02 (iPhone16,2; U; CPU iOS "
         "18_2_1 like Mac OS X;)",
         Value::object({
             {"clientName", Value("IOS")},
             {"clientVersion", Value("20.03.02")},
             {"deviceMake", Value("Apple")},
             {"deviceModel", Value("iPhone16,2")},
             {"osName", Value("iPhone")},
             {"osVersion", Value("18.2.1.22C161")},
             {"hl", Value("en")},
             {"gl", Value("US")},
             {"utcOffsetMinutes", Value(0)},
         })},
        {"android_vr",
         "com.google.android.apps.youtube.vr.oculus/1.65.10 (Linux; U; "
         "Android 12L; eureka-user Build/SQ3A.220605.009.A1) gzip",
         Value::object({
             {"clientName", Value("ANDROID_VR")},
             {"clientVersion", Value("1.65.10")},
             {"deviceMake", Value("Oculus")},
             {"deviceModel", Value("Quest 3")},
             {"androidSdkVersion", Value(32)},
             {"osName", Value("Android")},
             {"osVersion", Value("12L")},
             {"hl", Value("en")},
             {"gl", Value("US")},
             {"utcOffsetMinutes", Value(0)},
         })},
    };
    if (const char* want = std::getenv("YTDLP_CPP_YT_CLIENT")) {
        std::stable_partition(all.begin(), all.end(),
                              [&](const Client& c) {
                                  return std::string(c.name) == want;
                              });
    }
    return all;
}

// Cipher client: every format is signatureCipher + `n` param.
// Needs playbackContext.signatureTimestamp from the player JS;
// without it the response is UNPLAYABLE "page needs to be
// reloaded" (measured 2026-12-26). No PO token required.
Client tv_samsung_client() {
    return {"tv_samsung",
            "Mozilla/5.0 (SMART-TV; Linux; Tizen 2.4.0) "
            "AppleWebKit/538.1 (KHTML, like Gecko) Version/2.4.0 "
            "TV Safari/538.1",
            Value::object({
                {"clientName", Value("TVHTML5")},
                {"clientVersion", Value("5.20260707")},
                {"deviceMake", Value("Samsung")},
                {"deviceModel", Value("UKS9800")},
                {"osName", Value("Tizen")},
                {"osVersion", Value("2.4.0")},
                {"hl", Value("en")},
                {"gl", Value("US")},
                {"utcOffsetMinutes", Value(0)},
            })};
}

// Safari UA returns pre-merged HLS formats; the manifest URL
// carries an `/n/` challenge. Also needs signatureTimestamp.
Client web_safari_client() {
    return {"web_safari",
            "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) "
            "AppleWebKit/605.1.15 (KHTML, like Gecko) "
            "Version/15.5 Safari/605.1.15,gzip(gfe)",
            Value::object({
                {"clientName", Value("WEB")},
                {"clientVersion", Value("2.20261222.00.00")},
                {"hl", Value("en")},
                {"gl", Value("US")},
                {"utcOffsetMinutes", Value(0)},
            })};
}

struct InfoOptions {
    // Shared across clients so duplicate itags are dropped.
    YoutubeFormatProcessor* processor = nullptr;
    YoutubeFormatCallbacks callbacks;
    std::optional<std::string> player_url;
    bool storyboard = true;
    // Upstream get_translated_subs: writeautomaticsub or
    // listsubtitles, unless extractor-args skip=translated_subs.
    bool get_translated_subs = false;
    // PO-token wiring: fetch_pot / formats extractor-args,
    // subtitle-wanted params, and the _report_pot_* sink
    // (warning vs debug already decided by the report).
    std::string fetch_pot_arg;
    std::vector<std::string> formats_arg;
    bool subs_wanted = false;
    std::function<void(const YoutubePotReport&)> pot_report;
};

// Fill InfoOptions' PO-token fields from downloader params /
// extractor-args and route reports to ctx.warn (warning) or,
// under --verbose, ctx.screen as a [debug] line (write_debug).
void apply_pot_wiring(ExtractContext& ctx, InfoOptions& options) {
    auto fetch_pot = configuration_arg(ctx.params, "fetch_pot",
                                       "youtube",
                                       std::vector<std::string>{""});
    options.fetch_pot_arg = fetch_pot.empty() ? "" : fetch_pot[0];
    options.formats_arg =
        configuration_arg(ctx.params, "formats", "youtube");
    auto truthy = [&ctx](const char* key) {
        const Value* v = ctx.params.find(key);
        return v && v->truthy();
    };
    options.subs_wanted = truthy("writesubtitles") ||
                          truthy("writeautomaticsub") ||
                          truthy("listsubtitles");
    bool verbose = truthy("verbose");
    options.pot_report = [&ctx, verbose](const YoutubePotReport& r) {
        if (r.is_warning) {
            if (ctx.warn) ctx.warn(r.message);
        } else if (verbose && ctx.screen) {
            ctx.screen("[debug] " + r.message);
        }
    };
}

// Explicit notices for PO-token inputs this build cannot
// honour, so they never silently do nothing: no external
// provider is wired (fetch_pot=always cannot fetch), and
// configured po_token values are not consumed (the value
// itself is never read into a message or log).
void report_unsupported_pot_inputs(ExtractContext& ctx,
                                   const std::string& video_id) {
    if (!ctx.warn) return;
    auto fetch_pot = configuration_arg(ctx.params, "fetch_pot",
                                       "youtube",
                                       std::vector<std::string>{""});
    if (!fetch_pot.empty() &&
        youtube_fetch_po_token_policy(fetch_pot[0], false)
                .normalized == "always")
        ctx.warn(video_id +
                 ": fetch_pot=always requested, but no PO token "
                 "provider is available in this build; formats "
                 "that require a PO token will be skipped");
    auto configured =
        configuration_arg(ctx.params, "po_token", "youtube",
                          std::nullopt, /*casesense=*/true);
    if (!configured.empty())
        ctx.warn(video_id +
                 ": a configured po_token extractor-arg was "
                 "provided, but configured PO tokens are not "
                 "consumed in this build; formats that require "
                 "a PO token will be skipped");
}

// GVS PO-token policy for the wired clients. Upstream table
// for tv_samsung (all false) and web_safari; ios/android_vr
// keep the measured override documented in the file header
// (upstream requires a GVS token for them unless a player
// token was provided, but their plain format URLs served
// downloads without one as measured 2026-12-25/26, so
// applying the table would drop every format but itag 18).
YoutubePotPolicy gvs_pot_policy_for(const std::string& client_name,
                                    YoutubeStreamingProtocol proto) {
    if (client_name == "ios" || client_name == "android_vr")
        return YoutubePotPolicy{};
    auto p = youtube_gvs_po_token_policy(client_name, proto);
    YoutubePotPolicy out;
    out.required = p.required;
    out.not_required_with_player_token =
        p.not_required_with_player_token;
    out.not_required_for_premium = p.not_required_for_premium;
    out.recommended = p.recommended;
    return out;
}

// get_translated_subs from downloader params (upstream:
// 'translated_subs' not in skip and (writeautomaticsub or
// listsubtitles)). extractor_args may be {youtube: {skip: [...]}},
// with skip as a list or a comma-separated string.
bool get_translated_subs_param(const Value& params) {
    auto truthy = [&params](const char* key) {
        const Value* v = params.find(key);
        return v && v->truthy();
    };
    if (!truthy("writeautomaticsub") && !truthy("listsubtitles"))
        return false;
    const Value* args = params.find("extractor_args");
    const Value* yt = args ? args->find("youtube") : nullptr;
    const Value* skip = yt ? yt->find("skip") : nullptr;
    if (!skip) return true;
    if (skip->is_array()) {
        for (const Value& v : skip->as_array())
            if (v.is_string() && v.as_string() == "translated_subs")
                return false;
    } else if (skip->is_string()) {
        std::string s = "," + skip->as_string() + ",";
        if (s.find(",translated_subs,") != std::string::npos)
            return false;
    }
    return true;
}

Value info_from_player_response(const Value& pr,
                                const std::string& video_id,
                                const std::string& client_name,
                                const std::string& user_agent,
                                const InfoOptions& options);

Value info_from_player_response(const Value& pr,
                                const std::string& video_id,
                                const std::string& client_name,
                                const std::string& user_agent,
                                const InfoOptions& options) {
    if (auto err = playability_error(pr, video_id))
        throw ExtractorError(*err, true);

    const Value* vd = dig(pr, {"videoDetails"});
    Value empty = Value::object({});
    const Value& details = vd ? *vd : empty;
    const Value* mf = dig(pr, {"microformat", "playerMicroformatRenderer"});
    const Value& micro = mf ? *mf : empty;

    // Upstream: int_or_none(videoDetails.lengthSeconds) or
    // int_or_none(microformat.lengthSeconds) or parse_duration(meta)
    // (no webpage meta here). 0 is falsy and falls through.
    std::optional<double> duration;
    for (const Value* src : {&details, &micro}) {
        if (const Value* ls = src->find("lengthSeconds"))
            if (auto n = int_or_none(*ls); n && *n != 0) {
                duration = static_cast<double>(*n);
                break;
            }
    }

    // ---- formats (https via the shared processor; cipher/n
    // formats are solved through options.callbacks when wired,
    // and dropped by the processor when they are not) ----
    std::vector<Value> streams;
    streams.reserve(64);
    for (const char* key : {"formats", "adaptiveFormats"}) {
        if (const Value* arr = dig(pr, {"streamingData", key});
            arr && arr->is_array())
            streams.insert(streams.end(), arr->as_array().begin(),
                           arr->as_array().end());
    }
    YoutubeFormatProcessor local_proc;
    YoutubeFormatProcessor& proc =
        options.processor ? *options.processor : local_proc;
    auto meta = youtube_list_formats_meta(
        mf ? Value::array({*mf}) : Value::array({}), details);
    if (proc.live_status.empty())
        proc.live_status = meta.live_status.value_or("");
    proc.video_id = video_id;
    proc.fetch_pot_arg = options.fetch_pot_arg;
    if (options.pot_report) proc.pot_report = options.pot_report;
    auto formats_has = [&options](const char* v) {
        return std::find(options.formats_arg.begin(),
                         options.formats_arg.end(),
                         v) != options.formats_arg.end();
    };
    proc.missing_pot_allowed = formats_has("missing_pot");
    proc.all_formats = formats_has("duplicate");
    proc.dashy = formats_has("dashy");
    proc.skip_bad_formats = !formats_has("incomplete");
    YoutubePotPolicy policy = gvs_pot_policy_for(
        client_name, YoutubeStreamingProtocol::Https);
    std::vector<Value> formats = proc.process_https_formats(
        streams, client_name, options.player_url, duration, policy,
        /*is_premium_subscriber=*/false,
        /*player_token_provided=*/false, options.callbacks);
    // One shared headers object for all formats (Value objects are
    // shared_ptr-backed; nothing mutates a format's http_headers in
    // place downstream, they are only read / replaced wholesale).
    {
        Value headers =
            Value::object({{"User-Agent", Value(user_agent)}});
        for (auto& f : formats) f.set("http_headers", headers);
    }
    if (duration && options.storyboard) {
        for (auto& f : youtube_extract_storyboard({pr}, *duration))
            formats.push_back(std::move(f));
    }
    youtube_apply_all_drm(formats);

    // ---- subtitles / automatic captions (upstream
    // _extract_formats_and_subtitles tail, via the pure helper:
    // 7 fmt variants per language, vssId codes, translation
    // expansion, -orig entries, audio-language fill) ----
    Value subtitles = Value::object({});
    Value automatic = Value::object({});
    {
        // The helper reads client identity from streamingData;
        // annotate shallow copies so the caller's response and
        // its nested objects are not mutated.
        Value pr_copy = pr.shallow_copy();
        if (const Value* sd = pr.find("streamingData");
            sd && sd->is_object()) {
            Value sd_copy = sd->shallow_copy();
            sd_copy.set("__yt_dlp_client", Value(client_name));
            std::string innertube =
                client_name == "ios"          ? "IOS"
                : client_name == "android_vr" ? "ANDROID_VR"
                : client_name == "tv_samsung" ? "TVHTML5"
                : client_name == "web_safari" ? "WEB"
                                              : client_name;
            sd_copy.set(
                "__yt_dlp_innertube_context",
                Value::object({{"client", Value::object(
                    {{"clientName", Value(innertube)}})}}));
            pr_copy.set("streamingData", sd_copy);
        }
        YoutubeSubsOptions subs_opts;
        subs_opts.get_translated_subs = options.get_translated_subs;
        subs_opts.video_id = video_id;
        subs_opts.fetch_pot_arg = options.fetch_pot_arg;
        subs_opts.subs_wanted = options.subs_wanted;
        subs_opts.pot_report = options.pot_report;
        {
            auto p = youtube_client_po_token_policies(client_name).subs;
            YoutubePotPolicy subs_policy;
            subs_policy.required = p.required;
            subs_policy.not_required_for_premium =
                p.not_required_for_premium;
            subs_policy.recommended = p.recommended;
            subs_opts.pot_policy_by_client[client_name] = subs_policy;
        }
        auto subs = youtube_extract_subtitles(
            {pr_copy}, Value::object({}), formats, subs_opts);
        subtitles = subs.subtitles;
        automatic = subs.automatic_captions;
    }

    // ---- metadata ----
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("display_id", Value(video_id));
    if (auto t = dig_str(details, {"title"})) info.set("title", Value(*t));
    // Upstream video_description: shortDescription when present
    // (empty string stays empty), else the microformat description
    // text; initial_data's attributedDescription is not fetched.
    std::optional<std::string> description;
    if (const Value* sd = details.find("shortDescription");
        sd && sd->is_string())
        description = sd->as_string();
    else
        description = youtube_get_text(micro, {{"description"}});
    if (description) info.set("description", Value(*description));
    if (duration) info.set("duration", Value(*duration));
    // Chapters: upstream tries initial_data json, then engagement
    // panel, then description. Only the description source is
    // available without a webpage/next fetch; emit it when it
    // yields chapters (upstream emits null when initial_data was
    // present but chapterless, and omits the key otherwise).
    if (description && duration) {
        if (auto chapters =
                extract_chapters_from_description(*description, duration);
            chapters && chapters->is_array() &&
            !chapters->as_array().empty())
            info.set("chapters", *chapters);
    }
    if (auto v = dig_num(details, {"viewCount"}))
        info.set("view_count", Value(*v));
    if (auto author = dig_str(details, {"author"})) {
        info.set("uploader", Value(*author));
        info.set("channel", Value(*author));
    }
    if (auto cid = dig_str(details, {"channelId"})) {
        // Only a well-formed UCID may become channel_id / a channel
        // URL; anything else is site-controlled text that could
        // smuggle path segments into the URL.
        if (auto ucid = youtube_ucid_or_none(*cid)) {
            info.set("channel_id", Value(*ucid));
            std::string channel_url =
                "https://www.youtube.com/channel/" + *ucid;
            info.set("uploader_url", Value(channel_url));
            info.set("channel_url", Value(channel_url));
        }
    }
    if (const Value* thumbs = dig(details, {"thumbnail", "thumbnails"});
        thumbs && thumbs->is_array()) {
        Value::Array out;
        out.reserve(thumbs->as_array().size());
        for (const Value& t : thumbs->as_array()) {
            auto url = dig_str(t, {"url"});
            if (!url) continue;
            Value thumb = Value::object({{"url", Value(*url)}});
            if (auto w = dig_num(t, {"width"}))
                thumb.set("width", Value(*w));
            if (auto h = dig_num(t, {"height"}))
                thumb.set("height", Value(*h));
            out.push_back(std::move(thumb));
        }
        if (!out.empty()) info.set("thumbnails", Value(std::move(out)));
    }
    if (const Value* kw = details.find("keywords");
        kw && kw->is_array() && !kw->as_array().empty())
        info.set("tags", *kw);
    if (auto cat = dig_str(micro, {"category"}))
        info.set("categories", Value::array({Value(*cat)}));
    auto publish = dig_str(micro, {"publishDate"});
    if (!publish) publish = dig_str(micro, {"uploadDate"});
    if (publish) {
        std::string date;
        for (char c : publish->substr(0, 10))
            if (c != '-') date += c;
        if (date.size() == 8) info.set("upload_date", Value(date));
        if (auto ts = iso_to_epoch(*publish))
            info.set("timestamp", Value(static_cast<double>(*ts)));
    }
    // age_limit/availability follow the upstream expressions; this
    // path has no webpage meta or initial_data badges, so meta/og
    // age signals and premium/subscription badges are unknown.
    auto bool_field = [](const Value& obj, const char* key)
        -> std::optional<bool> {
        const Value* v = obj.find(key);
        if (v && v->is_bool()) return v->as_bool();
        return std::nullopt;
    };
    int age_limit = youtube_age_limit(bool_field(micro, "isFamilySafe"),
                                      std::nullopt, std::nullopt);
    info.set("age_limit", Value(age_limit));
    if (meta.live_status)
        info.set("live_status", Value(*meta.live_status));
    auto avail = youtube_video_availability(
        {}, bool_field(details, "isPrivate"),
        bool_field(micro, "isUnlisted"), false, age_limit);
    info.set("availability", avail ? Value(*avail) : Value());

    Value::Array fmt_arr;
    fmt_arr.reserve(formats.size());
    for (auto& f : formats) fmt_arr.push_back(std::move(f));
    info.set("formats", Value(std::move(fmt_arr)));
    // Upstream always sets both dicts, even when empty.
    info.set("subtitles", subtitles);
    info.set("automatic_captions", automatic);
    info.set("webpage_url",
             Value("https://www.youtube.com/watch?v=" + video_id));
    info.set("extractor", Value("Youtube"));
    info.set("extractor_key", Value("Youtube"));
    return info;
}


}  // namespace

Value youtube_info_from_player_response(const Value& pr,
                                        const std::string& video_id,
                                        const std::string& client_name,
                                        const std::string& user_agent) {
    return info_from_player_response(pr, video_id, client_name, user_agent,
                                     InfoOptions{});
}

// ---- player JS sig/n solver -------------------------------------
// Two engines, in order:
//  1. The built-in JS interpreter, when the player still carries
//     the classic standalone decipher functions (a sig function of
//     the `a=a.split("");...return a.join("")` shape plus its
//     helper object, and an n function mentioning
//     "enhanced_except"). Older / non-tcl players look like this.
//  2. Deno, for current players: the decipher logic lives inside
//     the player's URL object and cannot be lifted out as a
//     standalone function. Following the approach of yt-dlp's EJS
//     solver (Unlicense), we unwrap the player IIFE, drop
//     top-level call statements (keeping declarations,
//     assignments and prototype-helper calls), locate the
//     function that sets alr=yes on a URL object (directly, or
//     through the obfuscated string pool), and run the filtered
//     player plus a small harness in deno with no permissions
//     granted. The harness calls that function with a fake URL,
//     sets the n challenge on the returned object, invokes the
//     transform method, and reads sig/n back.
// PO token: not fetched (no provider wired). Measured
// 2026-12-26, the clients wired here (ios/android_vr plain,
// tv_samsung cipher, web_safari HLS) serve downloads without
// one. The fetch_pot policy gate and _report_pot_* skip
// reporting are wired (see header); fetch_pot=always and a
// configured po_token warn explicitly instead of silently
// doing nothing.
namespace {

// -- minimal JS text scanner (strings/comments/regex/templates) --
// Enough to split top-level statements and match brackets in
// minified player code; not a parser.
bool player_is_id_start(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$';
}
bool player_is_id_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$';
}
std::string player_trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}
// Index just past the string/template/comment starting at i, or
// npos when code[i] does not start one. Template ${} nesting is
// skipped as balanced braces (nested templates inside are handled
// by recursion through player_skip_balanced-like scanning below).
size_t player_skip_string(const std::string& code, size_t i);
size_t player_skip_balanced(const std::string& code, size_t open_pos);

size_t player_skip_string(const std::string& code, size_t i) {
    char q = code[i];
    size_t n = code.size();
    ++i;
    while (i < n) {
        char c = code[i];
        if (c == '\\') { i += 2; continue; }
        if (c == q) return i + 1;
        if (q == '`' && c == '$' && i + 1 < n && code[i + 1] == '{') {
            size_t end = player_skip_balanced(code, i + 1);
            if (end == std::string::npos) return n;
            i = end;
            continue;
        }
        ++i;
    }
    return n;
}

// Previous-significant-token classes for regex-vs-division.
enum class PlayerPrev { Start, Operand, Operator };
bool player_regex_allowed(PlayerPrev prev) { return prev != PlayerPrev::Operand; }

// Scan code from i, calling fn(pos, char) for every significant
// character outside strings/comments/regex literals. fn returns
// false to stop. Returns the stop position or code.size().
template <typename Fn>
size_t player_scan(const std::string& code, size_t i, Fn&& fn) {
    size_t n = code.size();
    PlayerPrev prev = PlayerPrev::Start;
    while (i < n) {
        char c = code[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { ++i; continue; }
        if (c == '/' && i + 1 < n && code[i + 1] == '/') {
            size_t e = code.find('\n', i);
            i = e == std::string::npos ? n : e;
            continue;
        }
        if (c == '/' && i + 1 < n && code[i + 1] == '*') {
            size_t e = code.find("*/", i + 2);
            i = e == std::string::npos ? n : e + 2;
            continue;
        }
        if (c == '\'' || c == '"' || c == '`') {
            i = player_skip_string(code, i);
            prev = PlayerPrev::Operand;
            continue;
        }
        if (c == '/' && player_regex_allowed(prev)) {
            ++i;
            bool in_class = false;
            while (i < n) {
                char ch = code[i];
                if (ch == '\\') { i += 2; continue; }
                if (ch == '[') in_class = true;
                else if (ch == ']') in_class = false;
                else if (ch == '/' && !in_class) { ++i; break; }
                else if (ch == '\n') break;
                ++i;
            }
            while (i < n && std::isalpha(static_cast<unsigned char>(code[i]))) ++i;
            prev = PlayerPrev::Operand;
            continue;
        }
        if (!fn(i, c)) return i;
        if (player_is_id_start(c)) {
            size_t j = i;
            while (j < n && player_is_id_char(code[j])) ++j;
            std::string word = code.substr(i, j - i);
            static const std::set<std::string> kOps = {
                "return", "typeof", "case", "delete", "void", "in",
                "of", "instanceof", "new", "yield", "await", "else", "do"};
            prev = kOps.count(word) ? PlayerPrev::Operator : PlayerPrev::Operand;
            i = j;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c))) {
            size_t j = i;
            while (j < n && (player_is_id_char(code[j]) || code[j] == '.')) ++j;
            prev = PlayerPrev::Operand;
            i = j;
            continue;
        }
        prev = (c == ')' || c == ']' || c == '}') ? PlayerPrev::Operand
                                                  : PlayerPrev::Operator;
        ++i;
    }
    return n;
}

// Index just past the bracket matching code[open_pos], or npos.
size_t player_skip_balanced(const std::string& code, size_t open_pos) {
    char open = code[open_pos];
    char close = open == '(' ? ')' : open == '[' ? ']' : '}';
    int depth = 0;
    size_t result = std::string::npos;
    player_scan(code, open_pos, [&](size_t pos, char c) {
        if (c == open) ++depth;
        else if (c == close) {
            if (--depth == 0) { result = pos + 1; return false; }
        }
        return true;
    });
    return result;
}

// Split a function-body text into top-level statements (spans
// without the trailing ';').
std::vector<std::pair<size_t, size_t>> player_split_statements(
    const std::string& code) {
    std::vector<std::pair<size_t, size_t>> out;
    size_t start = 0;
    int paren = 0, brack = 0, brace = 0;
    auto head_is_function_like = [&](size_t upto) {
        std::string head = player_trim(code.substr(start, std::min<size_t>(upto - start, 200)));
        return head.rfind("function", 0) == 0 || head.rfind("class", 0) == 0 ||
               head.rfind("async function", 0) == 0 ||
               head.find("=function") != std::string::npos ||
               head.find("= function") != std::string::npos ||
               head.find("=class") != std::string::npos ||
               head.find("=>{") != std::string::npos ||
               head.find("=> {") != std::string::npos;
    };
    player_scan(code, 0, [&](size_t pos, char c) {
        // The '}' branch below advances `start` past a trailing
        // ';' that the scanner has not reported yet; ignore it.
        if (pos < start) return true;
        if (c == '(') ++paren;
        else if (c == ')') --paren;
        else if (c == '[') ++brack;
        else if (c == ']') --brack;
        else if (c == '{') ++brace;
        else if (c == '}') {
            --brace;
            if (brace == 0 && paren == 0 && brack == 0) {
                size_t j = pos + 1;
                while (j < code.size() && std::isspace(static_cast<unsigned char>(code[j]))) ++j;
                std::string nxt = code.substr(j, 10);
                auto word_at = [&](const char* w) {
                    size_t len = std::strlen(w);
                    return nxt.compare(0, len, w) == 0 &&
                           (j + len >= code.size() || !player_is_id_char(code[j + len]));
                };
                if (j >= code.size() || code[j] == ';') {
                    out.emplace_back(start, pos + 1);
                    start = j < code.size() ? j + 1 : j;
                } else if (word_at("else") || word_at("catch") ||
                           word_at("finally") || word_at("while")) {
                    // statement continues
                } else if (head_is_function_like(pos) &&
                           std::string(".([?:,=<>!&|+-*/%").find(code[j]) ==
                               std::string::npos) {
                    out.emplace_back(start, pos + 1);
                    start = j;
                }
            }
        } else if (c == ';' && paren == 0 && brack == 0 && brace == 0) {
            out.emplace_back(start, pos);
            start = pos + 1;
        }
        return true;
    });
    if (!player_trim(code.substr(start)).empty())
        out.emplace_back(start, code.size());
    return out;
}

// Split an argument list on top-level commas.
std::vector<std::string> player_split_args(const std::string& inner) {
    std::vector<std::string> out;
    size_t start = 0;
    int depth = 0;
    player_scan(inner, 0, [&](size_t pos, char c) {
        if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') --depth;
        else if (c == ',' && depth == 0) {
            out.push_back(inner.substr(start, pos - start));
            start = pos + 1;
        }
        return true;
    });
    out.push_back(inner.substr(start));
    return out;
}

// Parse a JS string literal at code[i] (quote char); returns the
// unescaped value and sets end past the closing quote.
std::optional<std::string> player_parse_string(const std::string& code,
                                               size_t i, size_t& end) {
    if (i >= code.size() || (code[i] != '\'' && code[i] != '"')) return std::nullopt;
    char q = code[i++];
    std::string out;
    while (i < code.size()) {
        char c = code[i];
        if (c == '\\' && i + 1 < code.size()) {
            char e = code[i + 1];
            switch (e) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'v': out += '\v'; break;
                case '0': out += '\0'; break;
                case 'x': {
                    if (i + 3 < code.size()) {
                        out += static_cast<char>(std::strtol(
                            code.substr(i + 2, 2).c_str(), nullptr, 16));
                        i += 2;
                    }
                    break;
                }
                case 'u': {
                    if (i + 5 < code.size()) {
                        long cp = std::strtol(code.substr(i + 2, 4).c_str(),
                                              nullptr, 16);
                        // Encode as UTF-8 (BMP; surrogate pairs in
                        // pool strings do not occur in practice).
                        if (cp < 0x80) out += static_cast<char>(cp);
                        else if (cp < 0x800) {
                            out += static_cast<char>(0xC0 | (cp >> 6));
                            out += static_cast<char>(0x80 | (cp & 0x3F));
                        } else {
                            out += static_cast<char>(0xE0 | (cp >> 12));
                            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                            out += static_cast<char>(0x80 | (cp & 0x3F));
                        }
                        i += 4;
                    }
                    break;
                }
                default: out += e; break;
            }
            i += 2;
            continue;
        }
        if (c == q) { end = i + 1; return out; }
        out += c;
        ++i;
    }
    return std::nullopt;
}

// Upstream regex (?:signatureTimestamp|sts)\s*:\s*([0-9]{5,8}):
// leftmost match, at most 8 digits captured (a longer digit run
// is truncated to its first 8, exactly like the regex). The old
// scan also accepted '=' and unbounded digits, where stoll could
// throw out_of_range on hostile player text.
std::optional<long long> player_sts_impl(const std::string& js) {
    static const char* kMarkers[] = {"signatureTimestamp", "sts"};
    for (size_t pos = 0; pos < js.size(); ++pos) {
        if (js[pos] != 's') continue;
        for (const char* marker_c : kMarkers) {
            std::string marker(marker_c);
            if (js.compare(pos, marker.size(), marker) != 0) continue;
            size_t i = pos + marker.size();
            while (i < js.size() &&
                   std::isspace(static_cast<unsigned char>(js[i])))
                ++i;
            if (i >= js.size() || js[i] != ':') continue;
            ++i;
            while (i < js.size() &&
                   std::isspace(static_cast<unsigned char>(js[i])))
                ++i;
            size_t j = i;
            while (j < js.size() &&
                   std::isdigit(static_cast<unsigned char>(js[j])))
                ++j;
            if (j - i >= 5)
                return std::stoll(js.substr(i, std::min<size_t>(j - i, 8)));
        }
    }
    return std::nullopt;
}

// -- classic (jsinterp) extraction --------------------------------
// Find the function definition whose body contains `needle` near
// its start; returns {name, full definition text}. The definition
// is `NAME=function(...){...}`, `var NAME=function...` or
// `function NAME(...){...}`.
struct PlayerFnDef { std::string name; std::string text; };
std::optional<PlayerFnDef> player_find_function_containing(
    const std::string& js, const std::string& needle, size_t max_back) {
    size_t pos = 0;
    while ((pos = js.find(needle, pos)) != std::string::npos) {
        // Walk back to the nearest "function" keyword.
        size_t search_from = pos > max_back ? pos - max_back : 0;
        size_t fn = js.rfind("function", pos);
        if (fn != std::string::npos && fn >= search_from) {
            size_t i = fn + 8;
            while (i < js.size() && std::isspace(static_cast<unsigned char>(js[i]))) ++i;
            std::string name;
            size_t name_end = i;
            if (i < js.size() && player_is_id_start(js[i])) {
                while (name_end < js.size() && player_is_id_char(js[name_end])) ++name_end;
                name = js.substr(i, name_end - i);
                i = name_end;
                while (i < js.size() && std::isspace(static_cast<unsigned char>(js[i]))) ++i;
            }
            if (i < js.size() && js[i] == '(') {
                size_t params_end = player_skip_balanced(js, i);
                if (params_end != std::string::npos) {
                    size_t brace = params_end;
                    while (brace < js.size() &&
                           std::isspace(static_cast<unsigned char>(js[brace])))
                        ++brace;
                    if (brace < js.size() && js[brace] == '{') {
                        size_t body_end = player_skip_balanced(js, brace);
                        if (body_end != std::string::npos && body_end > pos) {
                            size_t def_start = fn;
                            if (name.empty()) {
                                // NAME = function... : name precedes '='.
                                size_t eq = fn;
                                while (eq > 0 && std::isspace(static_cast<unsigned char>(js[eq - 1]))) --eq;
                                if (eq > 0 && js[eq - 1] == '=') {
                                    size_t name_start = eq - 1;
                                    while (name_start > 0 &&
                                           std::isspace(static_cast<unsigned char>(js[name_start - 1])))
                                        --name_start;
                                    size_t e = name_start;
                                    while (name_start > 0 &&
                                           player_is_id_char(js[name_start - 1]))
                                        --name_start;
                                    name = js.substr(name_start, e - name_start);
                                    def_start = name_start;
                                }
                            }
                            if (!name.empty())
                                return PlayerFnDef{name, js.substr(def_start, body_end - def_start)};
                        }
                    }
                }
            }
        }
        pos += needle.size();
    }
    return std::nullopt;
}

// Extract `var NAME={...}` / `NAME={...}` object literal text.
std::optional<std::string> player_extract_object(const std::string& js,
                                                 const std::string& name) {
    size_t pos = 0;
    while ((pos = js.find(name, pos)) != std::string::npos) {
        bool left_ok = pos == 0 || !player_is_id_char(js[pos - 1]);
        size_t i = pos + name.size();
        bool right_ok = i >= js.size() || !player_is_id_char(js[i]);
        if (left_ok && right_ok) {
            while (i < js.size() && std::isspace(static_cast<unsigned char>(js[i]))) ++i;
            if (i < js.size() && js[i] == '=') {
                ++i;
                while (i < js.size() && std::isspace(static_cast<unsigned char>(js[i]))) ++i;
                if (i < js.size() && js[i] == '{') {
                    size_t end = player_skip_balanced(js, i);
                    if (end != std::string::npos)
                        return js.substr(pos, end - pos);
                }
            }
        }
        pos += name.size();
    }
    return std::nullopt;
}

struct PlayerClassic {
    std::string code;      // helper + sig fn + n fn definitions
    std::string sig_name;  // may be empty
    std::string n_name;    // may be empty
};
std::optional<PlayerClassic> player_extract_classic(const std::string& js) {
    PlayerClassic out;
    std::string helper;
    auto sig = player_find_function_containing(js, ".split(\"\")", 4096);
    if (!sig)
        sig = player_find_function_containing(js, ".split('')", 4096);
    if (sig) {
        // Only accept the classic shape: body starts with the
        // split and ends with a join (either quote style).
        if (sig->text.find(".join(\"\")") != std::string::npos ||
            sig->text.find(".join('')") != std::string::npos) {
            out.sig_name = sig->name;
            out.code += sig->text + ";\n";
            // Helper object: first OBJ.method( call in the body.
            size_t i = 0;
            while (i < sig->text.size()) {
                if (player_is_id_start(sig->text[i])) {
                    size_t j = i;
                    while (j < sig->text.size() && player_is_id_char(sig->text[j])) ++j;
                    std::string obj = sig->text.substr(i, j - i);
                    if (j + 1 < sig->text.size() && sig->text[j] == '.' &&
                        player_is_id_start(sig->text[j + 1]) && obj != sig->name) {
                        if (auto obj_text = player_extract_object(js, obj)) {
                            helper = *obj_text + ";\n";
                            break;
                        }
                    }
                    i = j;
                } else ++i;
            }
        }
    }
    if (auto nfn = player_find_function_containing(js, "enhanced_except", 65536)) {
        out.n_name = nfn->name;
        out.code += nfn->text + ";\n";
    }
    if (out.sig_name.empty() && out.n_name.empty()) return std::nullopt;
    out.code = helper + out.code;
    return out;
}

// -- deno (EJS-style) preprocessing -------------------------------
std::optional<std::string> player_unwrap_iife(const std::string& js) {
    size_t pos = js.find("(function");
    if (pos == std::string::npos) return std::nullopt;
    size_t paren = js.find('(', pos + 9);
    if (paren == std::string::npos) return std::nullopt;
    size_t params_end = player_skip_balanced(js, paren);
    if (params_end == std::string::npos) return std::nullopt;
    size_t brace = params_end;
    while (brace < js.size() && std::isspace(static_cast<unsigned char>(js[brace]))) ++brace;
    if (brace >= js.size() || js[brace] != '{') return std::nullopt;
    size_t body_end = player_skip_balanced(js, brace);
    if (body_end == std::string::npos) return std::nullopt;
    return js.substr(brace + 1, body_end - brace - 2);
}

// String pool: a >500-entry array or "a{b{c".split("{") literal in
// the first statements containing set/alr/yes.
std::optional<std::vector<std::string>> player_extract_pool(
    const std::vector<std::string>& stmts) {
    for (size_t s = 0; s < stmts.size() && s < 30; ++s) {
        const std::string& text = stmts[s];
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] != '\'' && text[i] != '"') continue;
            size_t end = 0;
            auto value = player_parse_string(text, i, end);
            if (!value) break;
            if (value->size() >= 2000) {
                std::string rest = text.substr(end, 24);
                // .split("X") with a one-char delimiter
                if (rest.rfind(".split(", 0) == 0 && rest.size() >= 11 &&
                    (rest[7] == '\'' || rest[7] == '"') && rest[9] == rest[7] &&
                    rest[10] == ')') {
                    char delim = rest[8];
                    std::vector<std::string> pool;
                    size_t start = 0;
                    while (true) {
                        size_t p = value->find(delim, start);
                        pool.push_back(value->substr(
                            start, p == std::string::npos ? std::string::npos
                                                          : p - start));
                        if (p == std::string::npos) break;
                        start = p + 1;
                    }
                    auto has = [&](const char* w) {
                        return std::find(pool.begin(), pool.end(), w) != pool.end();
                    };
                    if (pool.size() > 500 && has("set") && has("alr") && has("yes"))
                        return pool;
                }
            }
            i = end - 1;
        }
    }
    return std::nullopt;
}

// Position value of a pool index expression: `123`, `x[123]`,
// `k^123`, `d[k^123]` -> (value, is_xor).
std::optional<std::pair<long long, bool>> player_get_position(
    const std::string& expr_in) {
    std::string expr = player_trim(expr_in);
    auto digits = [&](const std::string& s) -> std::optional<long long> {
        if (s.empty()) return std::nullopt;
        for (char c : s)
            if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
        return std::stoll(s);
    };
    if (auto d = digits(expr)) return std::pair{*d, false};
    // member computed: IDENT[inner] / a.b[inner]
    if (!expr.empty() && expr.back() == ']') {
        size_t open = expr.find('[');
        if (open != std::string::npos) {
            std::string head = expr.substr(0, open);
            bool head_ok = !head.empty();
            for (char c : head)
                if (!player_is_id_char(c) && c != '.') head_ok = false;
            if (head_ok)
                return player_get_position(expr.substr(open + 1, expr.size() - open - 2));
        }
    }
    size_t caret = expr.find('^');
    if (caret != std::string::npos &&
        expr.find('^', caret + 1) == std::string::npos) {
        std::string left = player_trim(expr.substr(0, caret));
        std::string right = player_trim(expr.substr(caret + 1));
        if (auto d = digits(right)) return std::pair{*d, true};
        if (auto d = digits(left)) return std::pair{*d, true};
    }
    return std::nullopt;
}

// Function-assignment/declaration name at a statement's start.
std::string player_strip_leading_comments(std::string t) {
    while (true) {
        t = player_trim(t);
        if (t.rfind("/*", 0) == 0) {
            size_t end = t.find("*/");
            if (end == std::string::npos) return "";
            t = t.substr(end + 2);
        } else if (t.rfind("//", 0) == 0) {
            size_t end = t.find('\n');
            if (end == std::string::npos) return "";
            t = t.substr(end + 1);
        } else return t;
    }
}

std::optional<std::string> player_statement_function_name(
    const std::string& text_in) {
    std::string t = player_strip_leading_comments(text_in);
    auto read_id = [&](size_t i, std::string& id) {
        if (i >= t.size() || !player_is_id_start(t[i])) return i;
        size_t j = i;
        while (j < t.size() && player_is_id_char(t[j])) ++j;
        id = t.substr(i, j - i);
        return j;
    };
    auto skip_ws = [&](size_t i) {
        while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i;
        return i;
    };
    // function NAME(
    if (t.rfind("function", 0) == 0 && t.size() > 8 &&
        std::isspace(static_cast<unsigned char>(t[8]))) {
        std::string id;
        size_t j = read_id(skip_ws(8), id);
        if (!id.empty() && skip_ws(j) < t.size() && t[skip_ws(j)] == '(')
            return id;
        return std::nullopt;
    }
    // (var|let|const)? NAME(.NAME)* = (async)? function(
    size_t i = 0;
    for (const char* kw : {"var ", "let ", "const "}) {
        if (t.rfind(kw, 0) == 0) { i = std::strlen(kw); break; }
    }
    std::string name;
    size_t j = read_id(skip_ws(i), name);
    if (name.empty()) return std::nullopt;
    while (j < t.size() && t[j] == '.') {
        std::string part;
        size_t k = read_id(j + 1, part);
        if (part.empty()) return std::nullopt;
        name += "." + part;
        j = k;
    }
    j = skip_ws(j);
    if (j >= t.size() || t[j] != '=' || (j + 1 < t.size() && (t[j + 1] == '=' || t[j + 1] == '>')))
        return std::nullopt;
    j = skip_ws(j + 1);
    if (t.compare(j, 6, "async ") == 0) j = skip_ws(j + 6);
    if (t.compare(j, 8, "function") == 0 &&
        (j + 8 >= t.size() || !player_is_id_char(t[j + 8])))
        return name;
    return std::nullopt;
}

bool player_has_new_with_true(const std::string& text) {
    size_t pos = 0;
    while ((pos = text.find("new ", pos)) != std::string::npos) {
        size_t paren = text.find('(', pos);
        if (paren == std::string::npos) break;
        // Callee between "new " and '(' must be a plain member expr.
        std::string callee = player_trim(text.substr(pos + 4, paren - pos - 4));
        bool ok = !callee.empty();
        for (char c : callee)
            if (!player_is_id_char(c) && c != '.') ok = false;
        if (ok) {
            size_t end = player_skip_balanced(text, paren);
            if (end != std::string::npos) {
                auto args = player_split_args(text.substr(paren + 1, end - paren - 2));
                if (args.size() >= 2) {
                    std::string second = player_trim(args[1]);
                    if (second == "true" || second == "!0") return true;
                }
            }
        }
        pos += 4;
    }
    return false;
}

struct PlayerCandidate {
    std::string name;
    size_t stmt_index = 0;
    std::optional<long long> key;  // pool xor key; nullopt = direct
};
std::optional<PlayerCandidate> player_find_candidate(
    const std::vector<std::string>& stmts,
    const std::optional<std::vector<std::string>>& pool) {
    std::optional<std::array<long long, 3>> pool_pos;
    if (pool) {
        auto idx = [&](const char* w) {
            return static_cast<long long>(
                std::find(pool->begin(), pool->end(), w) - pool->begin());
        };
        long long set = idx("set"), alr = idx("alr"), yes = idx("yes");
        pool_pos = std::array<long long, 3>{set, set ^ alr, alr ^ yes};
    }
    for (size_t s = 0; s < stmts.size(); ++s) {
        auto name = player_statement_function_name(stmts[s]);
        if (!name) continue;
        const std::string& text = stmts[s];
        std::string head = player_trim(text).substr(0, 20);
        bool is_async = head.find("async") != std::string::npos;
        if (!is_async && text.find(".set(\"alr\",\"yes\")") != std::string::npos)
            return PlayerCandidate{*name, s, std::nullopt};
        if (!pool_pos || !player_has_new_with_true(text)) continue;
        // Call pattern: obj[expr](arg0, arg1, ...) whose positions
        // xor-match the pool's set/alr/yes indices.
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] != '[') continue;
            size_t bracket_end = player_skip_balanced(text, i);
            if (bracket_end == std::string::npos || bracket_end >= text.size() ||
                text[bracket_end] != '(')
                continue;
            size_t args_end = player_skip_balanced(text, bracket_end);
            if (args_end == std::string::npos) continue;
            auto args = player_split_args(
                text.substr(bracket_end + 1, args_end - bracket_end - 2));
            if (args.size() < 2) continue;
            auto k1 = player_get_position(text.substr(i + 1, bracket_end - i - 2));
            auto k2 = player_get_position(args[0]);
            auto k3 = player_get_position(args[1]);
            if (k1 && k2 && k3 && (k1->first ^ k2->first) == (*pool_pos)[1] &&
                (k2->first ^ k3->first) == (*pool_pos)[2]) {
                if (!k1->second && !k2->second && !k3->second)
                    return PlayerCandidate{*name, s, std::nullopt};
                return PlayerCandidate{*name, s, k1->first ^ (*pool_pos)[0]};
            }
        }
    }
    return std::nullopt;
}

// Call-site numeric args for the candidate satisfying the key
// relation (a^b == key, a+b == key, a-b == key, or a == key).
std::optional<std::vector<long long>> player_find_args(
    const std::vector<std::string>& stmts, const std::string& name,
    long long key) {
    std::string short_name = name.substr(name.rfind('.') + 1);
    for (const auto& text : stmts) {
        size_t pos = 0;
        while ((pos = text.find(short_name, pos)) != std::string::npos) {
            bool left_ok = pos == 0 || (!player_is_id_char(text[pos - 1]) &&
                                        text[pos - 1] != '.');
            size_t i = pos + short_name.size();
            while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
            if (left_ok && i < text.size() && text[i] == '(') {
                size_t end = player_skip_balanced(text, i);
                if (end != std::string::npos) {
                    auto args = player_split_args(text.substr(i + 1, end - i - 2));
                    auto num = [](const std::string& a) -> std::optional<long long> {
                        std::string t = player_trim(a);
                        if (t.empty()) return std::nullopt;
                        for (char c : t)
                            if (!std::isdigit(static_cast<unsigned char>(c)))
                                return std::nullopt;
                        return std::stoll(t);
                    };
                    if (args.size() >= 2) {
                        auto a0 = num(args[0]);
                        auto a1 = num(args[1]);
                        if (a0 && a1 && ((*a0 ^ *a1) == key || *a0 + *a1 == key ||
                                         *a0 - *a1 == key))
                            return std::vector<long long>{*a0, *a1};
                    }
                    if (!args.empty()) {
                        if (auto a0 = num(args[0]); a0 && *a0 == key)
                            return std::vector<long long>{*a0};
                    }
                }
            }
            pos += short_name.size();
        }
    }
    return std::nullopt;
}

// Fallback key injection: rewrite one of the candidate body's
// first statements (`x = <member>` / `x = <member> OP <literal>`)
// into `<member> = key`.
std::optional<std::string> player_resolve_op(const std::string& stmt_text,
                                             long long key) {
    size_t brace = stmt_text.find('{');
    if (brace == std::string::npos) return std::nullopt;
    size_t end = player_skip_balanced(stmt_text, brace);
    if (end == std::string::npos) return std::nullopt;
    std::string body = stmt_text.substr(brace + 1, end - brace - 2);
    auto spans = player_split_statements(body);
    auto is_member = [](const std::string& s) {
        if (s.empty() || !player_is_id_start(s[0])) return false;
        int depth = 0;
        for (char c : s) {
            if (c == '[') ++depth;
            else if (c == ']') --depth;
            else if (depth == 0 && !player_is_id_char(c) && c != '.') return false;
        }
        return depth == 0 && (s.find('.') != std::string::npos ||
                              s.find('[') != std::string::npos);
    };
    for (size_t s = 0; s < spans.size() && s < 5; ++s) {
        std::string stmt = player_trim(body.substr(spans[s].first, spans[s].second - spans[s].first));
        size_t eq = stmt.find('=');
        if (eq == std::string::npos) continue;
        if (eq + 1 < stmt.size() && (stmt[eq + 1] == '=' || stmt[eq + 1] == '>')) continue;
        std::string init = player_trim(stmt.substr(eq + 1));
        if (is_member(init)) return init + " = " + std::to_string(key);
        // member OP literal | literal OP member
        for (size_t i = 0; i < init.size(); ++i) {
            char op = init[i];
            if (std::string("%^+-&|").find(op) == std::string::npos) continue;
            std::string left = player_trim(init.substr(0, i));
            std::string right = player_trim(init.substr(i + 1));
            auto digits = [](const std::string& v) -> std::optional<long long> {
                if (v.empty()) return std::nullopt;
                for (char c : v)
                    if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
                return std::stoll(v);
            };
            std::string slot;
            std::optional<long long> val;
            bool member_left = false;
            if (is_member(left) && digits(right)) {
                slot = left; val = digits(right); member_left = true;
            } else if (digits(left) && is_member(right)) {
                slot = right; val = digits(left);
            } else continue;
            long long v = key;
            if (op == '%') v = *val > key ? key : key + *val;
            else if (op == '^') v = key ^ *val;
            else if (op == '+') v = key - *val;
            else if (op == '-') v = member_left ? key + *val : *val - key;
            return slot + " = " + std::to_string(v);
        }
    }
    return std::nullopt;
}

std::set<std::string> player_prototype_helpers(
    const std::vector<std::string>& stmts) {
    std::set<std::string> helpers;
    for (const auto& text : stmts) {
        auto name = player_statement_function_name(text);
        if (name && text.find(".prototype") != std::string::npos &&
            text.find(".prototype=") != std::string::npos)
            helpers.insert(*name);
    }
    return helpers;
}

bool player_keep_statement(const std::string& text_in,
                           const std::set<std::string>& helpers) {
    std::string t = player_strip_leading_comments(text_in);
    if (t.empty() || t.rfind("/*", 0) == 0) return false;
    for (const char* kw : {"var ", "var\t", "let ", "const ", "function ",
                           "function(", "class ", "class{", "async function",
                           // Control-flow statements are kept whole,
                           // as in the EJS filter (they may assign
                           // globals the solver path needs).
                           "if(", "if (", "for(", "for (", "while(",
                           "while (", "try{", "try {", "switch(",
                           "switch (", "do{", "do {"})
        if (t.rfind(kw, 0) == 0) return true;
    if (t[0] == '\'' || t[0] == '"') return true;  // literal / 'use strict'
    // Assignment: NAME(.NAME|[..])* = ...
    size_t i = 0;
    if (player_is_id_start(t[0])) {
        while (i < t.size() && player_is_id_char(t[i])) ++i;
        while (i < t.size()) {
            if (t[i] == '.') {
                ++i;
                while (i < t.size() && player_is_id_char(t[i])) ++i;
            } else if (t[i] == '[') {
                size_t end = player_skip_balanced(t, i);
                if (end == std::string::npos) break;
                i = end;
            } else break;
        }
        size_t j = i;
        while (j < t.size() && std::isspace(static_cast<unsigned char>(t[j]))) ++j;
        if (j < t.size() && t[j] == '=' &&
            (j + 1 >= t.size() || (t[j + 1] != '=' && t[j + 1] != '>')))
            return true;
        // Call statement: keep only prototype-helper calls.
        if (j < t.size() && t[j] == '(' && helpers.count(t.substr(0, i)))
            return true;
    }
    return false;
}

// Build the deno harness body (setup + filtered player + _solve).
std::optional<std::string> player_build_deno_script(const std::string& js) {
    auto body = player_unwrap_iife(js);
    if (!body) return std::nullopt;
    auto spans = player_split_statements(*body);
    if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG")) {
        size_t mx = 0;
        for (auto& span : spans)
            mx = std::max(mx, span.second >= span.first
                                  ? span.second - span.first
                                  : static_cast<size_t>(-1));
        std::fprintf(stderr, "[sig] body=%zu stmts=%zu max_stmt=%zu\n",
                     body->size(), spans.size(), mx);
    }
    std::vector<std::string> stmts;
    stmts.reserve(spans.size());
    for (auto& span : spans)
        stmts.push_back(body->substr(span.first, span.second - span.first));
    auto pool = player_extract_pool(stmts);
    if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
        std::fprintf(stderr, "[sig] pool=%zu\n", pool ? pool->size() : 0);
    auto candidate = player_find_candidate(stmts, pool);
    if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
        std::fprintf(stderr, "[sig] candidate=%s\n",
                     candidate ? candidate->name.c_str() : "(none)");
    if (!candidate) return std::nullopt;
    std::string prefix;
    std::string more_args;
    if (candidate->key) {
        if (auto args = player_find_args(stmts, candidate->name, *candidate->key)) {
            for (long long a : *args) more_args += std::to_string(a) + ", ";
        } else if (auto code = player_resolve_op(stmts[candidate->stmt_index],
                                                 *candidate->key)) {
            prefix = *code + ";\n";
        } else {
            return std::nullopt;
        }
    }
    auto helpers = player_prototype_helpers(stmts);
    std::string script =
        "if (typeof globalThis.XMLHttpRequest === \"undefined\") "
        "globalThis.XMLHttpRequest = { prototype: {} };\n"
        "globalThis.location = new URL(\"https://www.youtube.com/watch?v=yt-dlp-wins\");\n"
        "if (typeof globalThis.document === \"undefined\") globalThis.document = Object.create(null);\n"
        "if (typeof globalThis.navigator === \"undefined\") globalThis.navigator = Object.create(null);\n"
        "if (typeof globalThis.self === \"undefined\") globalThis.self = globalThis;\n"
        "if (typeof globalThis.window === \"undefined\") globalThis.window = globalThis;\n"
        "globalThis.window.location = globalThis.location;\n"
        "var _yt_player = {}; var g = _yt_player;\n";
    for (const auto& stmt : stmts) {
        if (player_trim(stmt) == "var window=this") continue;
        if (!player_keep_statement(stmt, helpers)) continue;
        script += stmt;
        script += ";\n";
    }
    script +=
        "const _solve = ({sig, n}) => {\n" + prefix +
        "  const url = (" + candidate->name + ")(" + more_args +
        "\"https://youtube.com/watch?v=yt-dlp-wins\", \"s\", "
        "sig ? encodeURIComponent(sig) : undefined);\n"
        "  url.set(\"n\", n);\n"
        "  const proto = Object.getPrototypeOf(url);\n"
        "  const keys = Object.keys(proto).concat(Object.getOwnPropertyNames(proto));\n"
        "  for (const key of keys) {\n"
        "    if (![\"constructor\", \"set\", \"get\", \"clone\"].includes(key)) "
        "{ url[key](); break; }\n"
        "  }\n"
        "  const s = url.get(\"s\");\n"
        "  return { sig: s ? decodeURIComponent(s) : null, "
        "n: url.get(\"n\") ?? null };\n"
        "};\n";
    return script;
}

}  // namespace

bool youtube_valid_n_result(const std::string& challenge,
                            const std::string& result) {
    if (result.empty()) return false;
    if (result.find("enhanced_except") != std::string::npos) return false;
    // Upstream: a result ending with the input challenge came
    // back through the JS exception path.
    if (!challenge.empty() && result.size() >= challenge.size() &&
        result.compare(result.size() - challenge.size(),
                       challenge.size(), challenge) == 0)
        return false;
    return true;
}

bool youtube_valid_sig_result(const std::string& /*challenge*/,
                              const std::string& result) {
    return !result.empty();
}

std::optional<long long> youtube_player_sts(const std::string& js) {
    return player_sts_impl(js);
}

std::vector<YoutubeJsRuntimeSpec> youtube_parse_js_runtime_specs(
    const std::vector<std::string>& specs) {
    std::vector<YoutubeJsRuntimeSpec> out;
    for (const std::string& spec : specs) {
        size_t colon = spec.find(':');
        std::string name = player_trim(spec.substr(0, colon));
        for (char& c : name)
            c = static_cast<char>(
                std::tolower(static_cast<unsigned char>(c)));
        if (name.empty()) continue;
        std::optional<std::string> path;
        if (colon != std::string::npos && colon + 1 < spec.size())
            path = spec.substr(colon + 1);
        bool replaced = false;
        for (auto& existing : out) {
            if (existing.name == name) {
                existing.path = path;  // later spec wins (dict)
                replaced = true;
            }
        }
        if (!replaced) out.push_back({name, path});
    }
    return out;
}

std::optional<YoutubeJsRuntimeChoice> youtube_select_js_runtime(
    const std::vector<std::string>& specs) {
    auto parsed = youtube_parse_js_runtime_specs(specs);
    auto find_spec = [&](const char* name)
        -> std::optional<YoutubeJsRuntimeSpec> {
        for (const auto& s : parsed)
            if (s.name == name) return s;
        return std::nullopt;
    };
    // Upstream preference order: deno (1000) > node (900) >
    // quickjs (850) > bun (800, not selected here: no sandbox).
    if (auto spec = find_spec("deno")) {
        std::optional<std::string> configured = spec->path;
        if (!configured) {
            if (const char* env = std::getenv("YTDLP_CPP_DENO");
                env && *env)
                configured = env;
        }
        DenoJsRuntime runtime(configured);
        if (auto info = runtime.info(); info && info->supported)
            return YoutubeJsRuntimeChoice{"deno", info->path,
                                          info->version_tuple};
    }
    if (auto spec = find_spec("node")) {
        NodeJsRuntime runtime(spec->path);
        if (auto info = runtime.info(); info && info->supported)
            return YoutubeJsRuntimeChoice{"node", info->path,
                                          info->version_tuple};
    }
    if (auto spec = find_spec("quickjs")) {
        QuickJsRuntime runtime(spec->path);
        if (auto info = runtime.info(); info && info->supported)
            return YoutubeJsRuntimeChoice{"quickjs", info->path,
                                          info->version_tuple};
    }
    return std::nullopt;
}

namespace {

// Command line for running the harness program on a runtime.
// Player code is untrusted: deno gets no permissions and no
// remote/config/lock discovery, node gets its permission model,
// quickjs loads no std/os modules unless imported (the harness
// imports nothing). `temp_path` is only used for quickjs, which
// cannot read a script from stdin (upstream writes a temp file
// the same way); the caller owns creating/removing it.
std::vector<std::string> js_runtime_command(
    const YoutubeJsRuntimeChoice& choice, const std::string& temp_path) {
    if (choice.name == "deno") {
        return {choice.path, "run", "--ext=js", "--no-code-cache",
                "--no-prompt", "--no-remote", "--no-lock",
                "--node-modules-dir=none", "--no-config", "--no-npm",
                "--cached-only", "--no-check", "-"};
    }
    if (choice.name == "node") {
        // Permission flag: experimental before 23.5, stable after
        // (upstream jsc/_builtin/node.py).
        if (version_tuple_compare(choice.version_tuple, {23, 5, 0}) < 0)
            return {choice.path, "--experimental-permission",
                    "--no-warnings=ExperimentalWarning", "-"};
        return {choice.path, "--permission", "-"};
    }
    // quickjs
    return {choice.path, "--script", temp_path};
}

}  // namespace

bool youtube_deno_available(std::string* path_out) {
    std::optional<std::string> configured;
    if (const char* env = std::getenv("YTDLP_CPP_DENO"); env && *env)
        configured = env;
    DenoJsRuntime runtime(configured);
    auto info = runtime.info();
    if (!info || !info->supported) return false;
    if (path_out) *path_out = info->path;
    return true;
}

std::optional<YoutubePlayerSolver> YoutubePlayerSolver::from_player_js(
    std::string player_js) {
    YoutubePlayerSolver solver;
    solver.sts_ = youtube_player_sts(player_js);
    if (auto classic = player_extract_classic(player_js)) {
        solver.classic_code_ = classic->code;
        solver.classic_sig_name_ = classic->sig_name;
        solver.classic_n_name_ = classic->n_name;
    }
    solver.player_js_ = std::move(player_js);
    if (!solver.sts_ && solver.classic_code_.empty()) return std::nullopt;
    return solver;
}

std::optional<YoutubePlayerSolver> YoutubePlayerSolver::from_cached_script(
    std::string script, long long sts) {
    if (script.empty() || script.size() > (16u << 20)) return std::nullopt;
    YoutubePlayerSolver solver;
    solver.sts_ = sts;
    solver.deno_script_ = std::move(script);
    solver.deno_script_tried_ = true;
    return solver;
}

const std::string& YoutubePlayerSolver::deno_script() {
    if (!deno_script_tried_) {
        deno_script_tried_ = true;
        if (!player_js_.empty()) {
            if (auto script = player_build_deno_script(player_js_))
                deno_script_ = std::move(*script);
        }
    }
    return deno_script_;
}

YoutubeSolveResult YoutubePlayerSolver::solve(
    const std::vector<std::string>& sig_challenges,
    const std::vector<std::string>& n_challenges) {
    YoutubeSolveResult out;
    if (sig_challenges.empty() && n_challenges.empty()) return out;
    // 1. Built-in interpreter (classic players only).
    if (!classic_code_.empty() &&
        (sig_challenges.empty() || !classic_sig_name_.empty()) &&
        (n_challenges.empty() || !classic_n_name_.empty())) {
        try {
            JSInterpreter interp(classic_code_);
            YoutubeSolveResult result;
            bool ok = true;
            for (const auto& challenge : sig_challenges) {
                JSValue value = interp.call_function(
                    classic_sig_name_, {JSValue::string(challenge)});
                if (!value.is_string() ||
                    !youtube_valid_sig_result(challenge, value.str_)) {
                    ok = false;
                    break;
                }
                result.sig[challenge] = value.str_;
            }
            if (ok) {
                for (const auto& challenge : n_challenges) {
                    JSValue value = interp.call_function(
                        classic_n_name_, {JSValue::string(challenge)});
                    if (!value.is_string() ||
                        !youtube_valid_n_result(challenge, value.str_)) {
                        ok = false;
                        break;
                    }
                    result.n[challenge] = value.str_;
                }
            }
            if (ok) {
                out = std::move(result);
                out.engine = "jsinterp";
                return out;
            }
        } catch (...) {
            // Fall through to deno.
        }
    }
    // 2. External JS runtime fallback (--js-runtimes selection;
    // sandboxed per js_runtime_command).
    auto choice = youtube_select_js_runtime(js_runtime_specs_);
    if (!choice) return out;

    // Run one solver program on the selected runtime; nullopt on
    // any process failure.  Player code is untrusted: cap the
    // capture and bound the run so an infinite loop in the solver
    // cannot hang us.
    auto run_program = [&](const std::string& program)
        -> std::optional<std::string> {
        ProcessOptions opts;
        opts.stdin_data = program;
        opts.max_output_bytes = 1u << 20;
        opts.max_stderr_bytes = 1u << 20;
        opts.timeout = std::chrono::seconds(60);
        std::string temp_path;
        if (choice->name == "quickjs") {
#if defined(_WIN32)
            return std::nullopt;  // no mkstemp path on native Windows
#else
            // QuickJS cannot read a script from stdin: hand it a
            // private temp file (0600 via mkstemp), removed below.
            std::error_code ec;
            auto dir = std::filesystem::temp_directory_path(ec);
            if (ec) return std::nullopt;
            std::string pattern = (dir / "ytdlp-cpp-jsc-XXXXXX").string();
            std::vector<char> buf(pattern.begin(), pattern.end());
            buf.push_back('\0');
            int fd = ::mkstemp(buf.data());
            if (fd < 0) return std::nullopt;
            temp_path = buf.data();
            bool wrote = true;
            size_t done = 0;
            while (done < program.size()) {
                ssize_t w = ::write(fd, program.data() + done,
                                    program.size() - done);
                if (w <= 0) { wrote = false; break; }
                done += static_cast<size_t>(w);
            }
            ::close(fd);
            if (!wrote) {
                std::filesystem::remove(temp_path, ec);
                return std::nullopt;
            }
            opts.stdin_data = std::nullopt;
#endif
        }
        ProcessResult result =
            run_process(js_runtime_command(*choice, temp_path), opts);
        if (!temp_path.empty()) {
            std::error_code ec;
            std::filesystem::remove(temp_path, ec);
        }
        if (result.returncode != 0 || result.output_limit_exceeded)
            return std::nullopt;
        return result.stdout_text;
    };

    if (const std::string& script = deno_script(); !script.empty()) {
        Value request = Value::object({});
        Value::Array sig_arr, n_arr;
        for (const auto& c : sig_challenges) sig_arr.push_back(Value(c));
        for (const auto& c : n_challenges) n_arr.push_back(Value(c));
        request.set("sig", Value(std::move(sig_arr)));
        request.set("n", Value(std::move(n_arr)));
        // Indirect eval keeps the player code in sloppy mode (it
        // assigns undeclared globals); deno's stdin module is strict.
        std::string program =
            "const _solve = (0, eval)(" +
            Value(script + ";_solve").dump() + ");\n"
            "const _req = " + request.dump() + ";\n"
            "const _out = {sig: {}, n: {}};\n"
            "for (const ch of _req.sig) _out.sig[ch] = _solve({sig: ch}).sig;\n"
            "for (const ch of _req.n) _out.n[ch] = _solve({n: ch}).n;\n"
            "console.log(JSON.stringify(_out));\n";
        if (auto stdout_text = run_program(program)) {
            try {
                Value parsed = parse_json(*stdout_text);
                // Only requested challenges, each validated the
                // upstream way; an invalid entry is dropped (its
                // format is then skipped downstream) instead of
                // reaching a URL.
                auto collect = [&](const char* key,
                                   const std::vector<std::string>& challenges,
                                   bool is_n,
                                   std::map<std::string, std::string>& dest) {
                    const Value* obj = parsed.find(key);
                    if (!obj || !obj->is_object()) return;
                    for (const auto& challenge : challenges) {
                        const Value* v = obj->find(challenge);
                        if (!v || !v->is_string()) continue;
                        const std::string& solved = v->as_string();
                        bool valid = is_n
                                         ? youtube_valid_n_result(challenge, solved)
                                         : youtube_valid_sig_result(challenge, solved);
                        if (valid) dest[challenge] = solved;
                    }
                };
                collect("sig", sig_challenges, false, out.sig);
                collect("n", n_challenges, true, out.n);
                if (!out.sig.empty() || !out.n.empty())
                    out.engine = choice->name;
            } catch (...) {
                // Fall through to the EJS fallback with whatever
                // stage 1 produced (nothing, in practice).
            }
        }
    }

    // 3. Remote-component fallback (upstream EJS JCP): only for
    // challenges still unsolved, only with the raw player JS
    // (a cached harness script has none), and only with scripts
    // verified against the pinned SHA3-512 hashes.  Fetching is
    // gated on --remote-components ejs:github inside
    // load_ejs_script; without the allowance and without a valid
    // cached copy this stage is skipped silently, exactly like
    // upstream's skipped component.  Verification/download
    // failures after the user opted in are warned explicitly.
    std::vector<std::string> missing_sig, missing_n;
    for (const auto& c : sig_challenges)
        if (!out.sig.count(c)) missing_sig.push_back(c);
    for (const auto& c : n_challenges)
        if (!out.n.count(c)) missing_n.push_back(c);
    if ((!missing_sig.empty() || !missing_n.empty()) &&
        remote_components_ && !player_js_.empty()) {
        const RemoteComponents& rc = *remote_components_;
        std::optional<Cache> cache;
        if (rc.cache_enabled)
            cache.emplace(CacheConfig{rc.cache_dir, true});
        auto lib = load_ejs_script(EjsScriptType::Lib, rc.allowed,
                                   rc.fetch,
                                   cache ? &*cache : nullptr);
        auto core = lib.code
                        ? load_ejs_script(EjsScriptType::Core, rc.allowed,
                                          rc.fetch,
                                          cache ? &*cache : nullptr)
                        : EjsScriptResult{};
        if (lib.code && core.code) {
            std::string program = build_ejs_stdin(
                *lib.code, *core.code, player_js_, missing_sig, missing_n);
            if (auto stdout_text = run_program(program)) {
                EjsSolveOutput solved = parse_ejs_stdout(
                    *stdout_text, missing_sig, missing_n);
                if (!solved.error.empty() && rc.warn)
                    rc.warn("challenge solver (ejs:github) failed: " +
                            solved.error);
                for (const auto& [challenge, value] : solved.sig)
                    if (youtube_valid_sig_result(challenge, value))
                        out.sig[challenge] = value;
                for (const auto& [challenge, value] : solved.n)
                    if (youtube_valid_n_result(challenge, value))
                        out.n[challenge] = value;
                if (out.engine.empty() &&
                    (!out.sig.empty() || !out.n.empty()))
                    out.engine = choice->name;
            } else if (rc.warn) {
                rc.warn("challenge solver (ejs:github) failed to run "
                        "on " +
                        choice->name);
            }
        } else {
            const EjsScriptResult& failed = lib.code ? core : lib;
            if (!failed.skipped && !failed.error.empty() && rc.warn)
                rc.warn(failed.error);
        }
    }
    return out;
}

namespace {

// ---- sig/n enrichment (tv_samsung cipher + web_safari HLS) ----
// --js-runtimes specs from params; absent means the upstream
// default {"deno"}, an explicitly empty list (--no-js-runtimes)
// disables the external engine.
std::vector<std::string> js_runtime_specs_from_params(const Value& params) {
    const Value* v = params.find("js_runtimes");
    if (!v || !v->is_array()) return {"deno"};
    std::vector<std::string> specs;
    for (const Value& item : v->as_array())
        if (item.is_string()) specs.push_back(item.as_string());
    return specs;
}

// --remote-components from params, cleaned the upstream way
// (unsupported values warn + drop).  ejs:npm cannot be honoured
// in this build (see remote_components.hpp); the CLI rejects it
// up front, and a library caller passing it in params gets the
// same explicit error as a warning here rather than silence.
YoutubePlayerSolver::RemoteComponents remote_components_from_params(
    ExtractContext& ctx) {
    std::vector<std::string> requested;
    if (const Value* v = ctx.params.find("remote_components");
        v && v->is_array())
        for (const Value& item : v->as_array())
            if (item.is_string()) requested.push_back(item.as_string());
    CleanedRemoteComponents cleaned = clean_remote_components(requested);
    if (!cleaned.warning.empty() && ctx.warn) ctx.warn(cleaned.warning);
    if (std::string err =
            remote_components_unsupported_error(cleaned.kept);
        !err.empty() && ctx.warn)
        ctx.warn(err);
    YoutubePlayerSolver::RemoteComponents rc;
    rc.allowed = cleaned.kept;
    rc.fetch = [&ctx](const std::string& url)
        -> std::optional<std::string> {
        return ctx.webpage(url, std::nullopt, /*fatal=*/false);
    };
    // params["cachedir"]: string DIR, false = --no-cache-dir,
    // absent = default root (same reading as player_cache_path).
    if (const Value* v = ctx.params.find("cachedir")) {
        if (v->is_bool() && !v->as_bool())
            rc.cache_enabled = false;
        else if (v->is_string() && !v->as_string().empty())
            rc.cache_dir = v->as_string();
        else if (!v->is_bool())
            rc.cache_enabled = false;  // malformed: never guess
    }
    rc.warn = ctx.warn;
    return rc;
}

bool sig_enrichment_enabled(const Value& params) {
    if (const char* off = std::getenv("YTDLP_CPP_NO_YT_SIG"); off && *off)
        return false;
    if (const char* mode = std::getenv("YTDLP_CPP_YT_SIG");
        mode && std::string(mode) == "jsinterp")
        return true;
    return youtube_select_js_runtime(
               js_runtime_specs_from_params(params))
        .has_value();
}

// Cache root from params["cachedir"] (upstream semantics: a
// string DIR, false for --no-cache-dir, absent for the default
// ${XDG_CACHE_HOME}/yt-dlp). The player harness lives under
// <root>/ytdlp-cpp so --rm-cache-dir actually deletes it.
Cache make_player_disk_cache(const ExtractContext& ctx) {
    std::optional<std::string> dir;
    if (const Value* v = ctx.params.find("cachedir")) {
        if (v->is_bool() && !v->as_bool())
            return Cache(CacheConfig{std::nullopt, false});
        if (v->is_string() && !v->as_string().empty())
            dir = v->as_string();
        else if (!v->is_bool())
            // malformed param: no cache, never guess
            return Cache(CacheConfig{std::nullopt, false});
    }
    return Cache(CacheConfig{dir, true});
}

std::filesystem::path player_cache_path(const ExtractContext& ctx) {
    Cache cache = make_player_disk_cache(ctx);
    if (!cache.enabled()) return {};
    return std::filesystem::path(cache.root_dir()) / "ytdlp-cpp" /
           "youtube-player.json";
}

std::optional<YoutubePlayerSolver> load_cached_solver(
    const ExtractContext& ctx) {
    if (const char* off = std::getenv("YTDLP_CPP_YT_SIG_NOCACHE"); off && *off)
        return std::nullopt;
    auto path = player_cache_path(ctx);
    if (path.empty()) return std::nullopt;
    std::string text;
#if defined(__unix__) || defined(__APPLE__)
    // O_NOFOLLOW: a planted symlink at the cache file must not
    // feed another file's contents to the solver.
    int fd = ::open(path.c_str(), O_RDONLY | O_NOFOLLOW | O_CLOEXEC);
    if (fd < 0) return std::nullopt;
    char buf[65536];
    ssize_t n;
    while ((n = ::read(fd, buf, sizeof buf)) > 0) {
        text.append(buf, static_cast<size_t>(n));
        if (text.size() > (20u << 20)) break;
    }
    ::close(fd);
    if (n < 0) return std::nullopt;
#else
    std::ifstream in(path);
    if (!in) return std::nullopt;
    text.assign(std::istreambuf_iterator<char>(in),
                std::istreambuf_iterator<char>());
#endif
    if (text.empty() || text.size() > (20u << 20)) return std::nullopt;
    try {
        Value cache = parse_json(text);
        double saved_at = cache.get_number("saved_at", 0);
        double now = std::chrono::duration<double>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
        if (saved_at <= 0 || now - saved_at > 12 * 3600) return std::nullopt;
        long long sts = static_cast<long long>(cache.get_number("sts", 0));
        std::string script = cache.get_string("script");
        if (sts <= 0 || script.empty()) return std::nullopt;
        return YoutubePlayerSolver::from_cached_script(std::move(script), sts);
    } catch (...) {
        return std::nullopt;
    }
}

void store_cached_solver(const ExtractContext& ctx,
                         YoutubePlayerSolver& solver) {
    if (const char* off = std::getenv("YTDLP_CPP_YT_SIG_NOCACHE"); off && *off)
        return;
    if (!solver.sts()) return;
    const std::string& script = solver.deno_script();
    if (script.empty()) return;
    auto path = player_cache_path(ctx);
    if (path.empty()) return;
    try {
        std::filesystem::create_directories(path.parent_path());
        Value cache = Value::object({});
        cache.set("sts", Value(*solver.sts()));
        cache.set("script", Value(script));
        cache.set("saved_at",
                  Value(std::chrono::duration<double>(
                            std::chrono::system_clock::now()
                                .time_since_epoch())
                            .count()));
        std::string body = cache.dump();
#if defined(__unix__) || defined(__APPLE__)
        // O_NOFOLLOW + single-link regular file check before
        // truncating: ofstream would follow a planted symlink
        // and overwrite its target.
        int fd = ::open(path.c_str(),
                        O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC, 0666);
        if (fd < 0) return;
        struct stat st {};
        bool ok = ::fstat(fd, &st) == 0 && S_ISREG(st.st_mode) &&
                  st.st_nlink == 1 && ::ftruncate(fd, 0) == 0;
        size_t off = 0;
        while (ok && off < body.size()) {
            ssize_t n = ::write(fd, body.data() + off, body.size() - off);
            if (n <= 0) ok = false;
            else off += static_cast<size_t>(n);
        }
        ::close(fd);
        (void)ok;
#else
        std::error_code ec;
        if (std::filesystem::is_symlink(
                std::filesystem::symlink_status(path, ec)))
            return;
        std::ofstream out(path, std::ios::trunc);
        if (out) out << body;
#endif
    } catch (...) {
        // Cache is best-effort.
    }
}

// Player JS URL from the embed page (much smaller than the watch
// page), rewritten to the es6_tcl variant the solver is measured
// against; the embed variant is the fallback.
// Returns (player JS, player URL it came from). Downloads go
// through YoutubePlayerCache::load_player (upstream _load_player
// memory cache); the >100000 size gate stays as the downloader
// callback's failure condition, so an error page is neither
// used nor cached.
std::optional<std::pair<std::string, std::string>> fetch_player_js(
    ExtractContext& ctx, const std::string& video_id,
    YoutubePlayerCache& player_cache) {
    auto page = ctx.webpage("https://www.youtube.com/embed/" + video_id,
                            video_id, /*fatal=*/false);
    if (!page) return std::nullopt;
    const std::string marker = "/s/player/";
    std::string player_path;
    for (size_t pos = page->find(marker); pos != std::string::npos;
         pos = page->find(marker, pos + marker.size())) {
        size_t end = page->find_first_of("\"'<>\\ ", pos);
        if (end == std::string::npos) end = page->size();
        std::string candidate = page->substr(pos, end - pos);
        if (candidate.size() > 3 &&
            candidate.compare(candidate.size() - 3, 3, ".js") == 0) {
            player_path = std::move(candidate);
            break;
        }
    }
    if (player_path.empty()) return std::nullopt;
    // Path must look like /s/player/<hex>/.../base.js; anything
    // else is page-controlled text we do not follow.
    if (player_path.find("..") != std::string::npos ||
        player_path.find_first_of("\"'<>\\ ") != std::string::npos)
        return std::nullopt;
    std::string player_url = "https://www.youtube.com" + player_path;
    std::vector<std::string> candidates;
    if (auto variant = youtube_construct_player_url(
            std::nullopt, std::nullopt, player_url, "es6_tcl", "actual"))
        candidates.push_back(*variant);
    candidates.push_back(player_url);
    for (const auto& candidate : candidates) {
        auto loaded = player_cache.load_player(
            video_id, candidate, /*fatal=*/false,
            [&ctx](const std::string& url, const std::string& id,
                   bool, const std::string&, const std::string&)
                -> std::optional<std::string> {
                auto js = ctx.webpage(url, id, /*fatal=*/false);
                if (js && js->size() > 100000) return js;
                return std::nullopt;
            });
        if (loaded.code)
            return std::make_pair(*loaded.code, candidate);
    }
    return std::nullopt;
}

// visitorData / dataSyncId session state, wired through the pure
// helpers: extractor-args override first, then extraction from
// ytcfg / player / next responses in upstream search order. The
// visitor id is sent as X-Goog-Visitor-Id (CRLF-rejected) and in
// context.client.visitorData; dataSyncId is parsed into
// delegated/user session ids but not sent (no auth here).
struct YoutubeSession {
    std::optional<std::string> visitor_data;
    std::optional<std::string> data_sync_id;
    void absorb(const Value& params, const std::vector<Value>& args) {
        if (auto v = youtube_resolve_visitor_data(params, args))
            visitor_data = v;
        if (auto v = youtube_resolve_data_sync_id(params, args))
            data_sync_id = v;
    }
    static bool header_safe(const std::optional<std::string>& v) {
        return v && !v->empty() &&
               v->find_first_of("\r\n") == std::string::npos;
    }
    Value context_client(const Client& client) const {
        Value c = client.context_client.deep_copy();
        if (header_safe(visitor_data))
            c.set("visitorData", Value(*visitor_data));
        return c;
    }
};

// _extract_player_response: query/headers/note/STS come from
// the pure builder (14: player_params, PO token slot, STS from
// player cache), transport goes through youtube_call_api
// (13: innertube_host/key, cookie-auth, host validation).
// Best-effort enrichment client: failure leaves the base
// result untouched, so warnings are aggregated by the caller.
std::optional<Value> player_request(
    ExtractContext& ctx, const std::string& video_id,
    const Client& client, long long sts, YoutubeSession& session,
    YoutubePlayerCache* player_cache = nullptr,
    const std::optional<std::string>& player_url = std::nullopt) {
    YoutubePlayerResponseOptions options;
    options.params = ctx.params;
    if (!player_url) options.sts = sts;
    auto built = youtube_build_player_response_request(
        client.name, video_id, Value::object({}), Value::object({}),
        player_url, std::nullopt, session.visitor_data,
        session.data_sync_id, options, player_cache, nullptr);
    if (!built.sts) {
        options.sts = sts;
        built = youtube_build_player_response_request(
            client.name, video_id, Value::object({}),
            Value::object({}), std::nullopt, std::nullopt,
            session.visitor_data, session.data_sync_id, options);
    }
    YoutubeCallApiOptions call;
    call.ep = built.endpoint;
    call.video_id = video_id;
    call.fatal = false;
    call.warn_on_failure = false;
    call.errnote = "Unable to download player response";
    call.context =
        Value::object({{"client", session.context_client(client)}});
    call.query = built.query;
    call.headers = built.headers;
    call.headers["User-Agent"] = client.user_agent;
    call.default_client = client.name;
    call.visitor_data = session.visitor_data;
    auto pr = youtube_call_api(ctx, call);
    if (pr) session.absorb(ctx.params, {*pr});
    return pr;
}

std::string percent_decode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() &&
            std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            out += static_cast<char>(
                std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else if (s[i] == '+') {
            out += ' ';
        } else {
            out += s[i];
        }
    }
    return out;
}

// First value of `key` in a query string (bare or after '?').
std::optional<std::string> query_value(const std::string& qs,
                                       const std::string& key) {
    size_t start = qs.find('?');
    start = start == std::string::npos ? 0 : start + 1;
    while (start < qs.size()) {
        size_t amp = qs.find('&', start);
        std::string pair = qs.substr(
            start, amp == std::string::npos ? std::string::npos : amp - start);
        size_t eq = pair.find('=');
        if (eq != std::string::npos && pair.substr(0, eq) == key)
            return percent_decode(pair.substr(eq + 1));
        if (amp == std::string::npos) break;
        start = amp + 1;
    }
    return std::nullopt;
}

void append_formats(Value& info, std::vector<Value>&& extra) {
    if (extra.empty()) return;
    Value* fmts = info.find("formats");
    if (!fmts || !fmts->is_array()) {
        info.set("formats", Value::array({}));
        fmts = info.find("formats");
    }
    for (auto& f : extra) fmts->as_array().push_back(std::move(f));
}

// Merge tv_samsung cipher formats and web_safari HLS formats into
// `base` (or build the info from tv_samsung alone when base is
// empty). Best effort: any failure leaves base untouched and
// returns it (or nullopt when there was no base).
std::optional<Value> enrich_with_sig_clients(
    ExtractContext& ctx, const std::string& video_id,
    std::optional<Value> base, YoutubeFormatProcessor* processor,
    YoutubeSession& session) {
    if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
        std::fprintf(stderr, "[sig] enrich enabled=%d\n",
                     sig_enrichment_enabled(ctx.params) ? 1 : 0);
    if (!sig_enrichment_enabled(ctx.params)) return base;
    // Upstream _code_cache/_player_cache for this extraction,
    // with the disk side on the real Cache root (sigfuncs only,
    // like upstream; sts/n stay memory-only). The script-cache
    // opt-out env disables the disk side too.
    Cache disk_cache = make_player_disk_cache(ctx);
    const bool disk_enabled =
        disk_cache.enabled() &&
        !(std::getenv("YTDLP_CPP_YT_SIG_NOCACHE") &&
          *std::getenv("YTDLP_CPP_YT_SIG_NOCACHE"));
    YoutubePlayerCache player_cache(disk_enabled ? &disk_cache
                                                 : nullptr);
    std::optional<std::string> player_url;
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool used_cache = false;
        std::optional<YoutubePlayerSolver> solver;
        if (attempt == 0) {
            solver = load_cached_solver(ctx);
            used_cache = solver.has_value();
        }
        player_url = std::nullopt;
        if (!solver) {
            auto fetched = fetch_player_js(ctx, video_id, player_cache);
            if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
                std::fprintf(stderr, "[sig] player js=%zu\n",
                             fetched ? fetched->first.size() : 0);
            if (!fetched) return base;
            player_url = fetched->second;
            solver = YoutubePlayerSolver::from_player_js(
                std::move(fetched->first));
            if (!solver || !solver->sts()) return base;
            store_cached_solver(ctx, *solver);
        }
        solver->set_js_runtime_specs(
            js_runtime_specs_from_params(ctx.params));
        solver->set_remote_components(
            remote_components_from_params(ctx));
        long long sts = *solver->sts();
        if (player_url)
            player_cache.store_player_data(Value(sts), "sts",
                                           *player_url, {});
        Client tv = tv_samsung_client();
        Client safari = web_safari_client();
        auto tv_pr = player_request(ctx, video_id, tv, sts, session,
                                    &player_cache, player_url);
        auto safari_pr = player_request(ctx, video_id, safari, sts,
                                        session, &player_cache,
                                        player_url);
        bool tv_ok = tv_pr && dig_str(*tv_pr, {"playabilityStatus", "status"}) ==
                                  std::optional<std::string>("OK");
        if (!tv_ok && used_cache) continue;  // stale sts: refetch once
        if (!tv_pr && !safari_pr) return base;

        // Collect challenges: sig lengths (solved via an identity
        // string, yielding the permutation spec) and n values.
        std::set<long long> sig_lengths;
        std::set<std::string> n_challenges;
        if (tv_ok) {
            for (const char* key : {"formats", "adaptiveFormats"}) {
                const Value* arr = dig(*tv_pr, {"streamingData", key});
                if (!arr || !arr->is_array()) continue;
                for (const Value& fmt : arr->as_array()) {
                    std::string cipher = fmt.get_string("signatureCipher");
                    if (cipher.empty()) continue;
                    if (auto s = query_value(cipher, "s"))
                        sig_lengths.insert(static_cast<long long>(s->size()));
                    if (auto u = query_value(cipher, "url"))
                        if (auto n = query_value(*u, "n")) n_challenges.insert(*n);
                }
            }
        }
        std::optional<std::string> hls_manifest;
        if (safari_pr)
            hls_manifest = dig_str(*safari_pr, {"streamingData", "hlsManifestUrl"});
        if (hls_manifest)
            if (auto n = youtube_manifest_n_challenge(*hls_manifest))
                n_challenges.insert(*n);
        if (sig_lengths.empty() && n_challenges.empty()) return base;

        // Upstream solve_js_challenges cache check: sigfuncs may
        // come from disk, n results from memory. A cached spec is
        // only trusted after range validation (disk content is
        // not authoritative).
        std::map<long long, std::vector<int>> specs;
        std::map<std::string, std::string> cached_n;
        if (player_url) {
            for (long long len :
                 std::vector<long long>(sig_lengths.begin(),
                                        sig_lengths.end())) {
                auto hit = player_cache.load_player_data(
                    "sigfuncs", *player_url,
                    {std::to_string(len)}, disk_enabled);
                if (!hit.data || !hit.data->is_array() ||
                    hit.data->as_array().empty())
                    continue;
                std::vector<int> spec;
                bool ok = true;
                for (const Value& v : hit.data->as_array()) {
                    if (!v.is_number() || v.as_number() < 0 ||
                        v.as_number() >= len ||
                        v.as_number() !=
                            static_cast<long long>(v.as_number())) {
                        ok = false;
                        break;
                    }
                    spec.push_back(
                        static_cast<int>(v.as_number()));
                }
                if (ok) {
                    specs[len] = std::move(spec);
                    sig_lengths.erase(len);
                }
            }
            for (const std::string& n :
                 std::vector<std::string>(n_challenges.begin(),
                                          n_challenges.end())) {
                auto hit = player_cache.load_player_data(
                    "n", *player_url, {n});
                if (hit.data && hit.data->is_string() &&
                    !hit.data->as_string().empty()) {
                    cached_n[n] = hit.data->as_string();
                    n_challenges.erase(n);
                }
            }
        }

        std::vector<std::string> sig_challenges;
        std::map<std::string, long long> identity_length;
        for (long long len : sig_lengths) {
            if (len <= 0 || len > 256) continue;
            std::string identity;
            for (long long i = 0; i < len; ++i)
                identity += static_cast<char>(i);
            identity_length[identity] = len;
            sig_challenges.push_back(std::move(identity));
        }
        if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
            std::fprintf(stderr,
                         "[sig] enrich tv_ok=%d sig_lengths=%zu n=%zu "
                         "hls=%d\n",
                         tv_ok ? 1 : 0, sig_lengths.size(),
                         n_challenges.size(), hls_manifest ? 1 : 0);
        YoutubeSolveResult solved = solver->solve(
            sig_challenges,
            std::vector<std::string>(n_challenges.begin(), n_challenges.end()));
        if (solved.sig.empty() && solved.n.empty() &&
            specs.empty() && cached_n.empty()) {
            if (used_cache) continue;
            return base;
        }
        for (const auto& [identity, result] : solved.sig) {
            long long len = identity_length[identity];
            std::vector<int> spec;
            bool ok = true;
            for (unsigned char c : result) {
                if (c >= len) { ok = false; break; }
                spec.push_back(c);
            }
            if (ok && !spec.empty()) specs[len] = std::move(spec);
        }
        // Store results back through the player cache: sigfuncs
        // to disk (upstream use_disk_cache=True), n to memory.
        // Entries loaded from cache are already memorized, so
        // first-write-wins makes this a no-op for them. Without a
        // player URL (script-cache solver) there is no cache key
        // and nothing is stored.
        if (player_url) {
            for (const auto& [len, spec] : specs) {
                Value arr = Value::array({});
                for (int i : spec) arr.as_array().push_back(Value(i));
                player_cache.store_player_data(
                    arr, "sigfuncs", *player_url,
                    {std::to_string(len)}, disk_enabled);
            }
            for (const auto& [challenge, result] : solved.n)
                player_cache.store_player_data(
                    Value(result), "n", *player_url, {challenge});
        }
        for (const auto& [challenge, result] : cached_n)
            solved.n.emplace(challenge, result);
        if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
            std::fprintf(stderr,
                         "[sig] solved engine=%s sig=%zu n=%zu specs=%zu\n",
                         solved.engine.c_str(), solved.sig.size(),
                         solved.n.size(), specs.size());
        YoutubeFormatCallbacks callbacks;
        callbacks.sig_spec =
            [&](const std::optional<std::string>&, long long len)
            -> std::optional<std::vector<int>> {
            auto it = specs.find(len);
            if (it == specs.end()) return std::nullopt;
            return it->second;
        };
        callbacks.n_result =
            [&](const std::optional<std::string>&, const std::string& n)
            -> std::optional<std::string> {
            auto it = solved.n.find(n);
            if (it == solved.n.end()) return std::nullopt;
            return it->second;
        };

        YoutubeFormatProcessor local_proc;
        YoutubeFormatProcessor& proc = processor ? *processor : local_proc;
        std::optional<Value> info = base;
        if (tv_ok) {
            InfoOptions options;
            options.processor = &proc;
            options.callbacks = callbacks;
            // The format processor drops cipher formats without a
            // player URL; pass the real one when known, else a
            // sentinel (script-cache solver, challenges pre-solved).
            options.player_url = player_url.value_or(
                "https://www.youtube.com/s/player/enrichment/base.js");
            options.storyboard = !info.has_value();
            options.get_translated_subs =
                get_translated_subs_param(ctx.params);
            apply_pot_wiring(ctx, options);
            try {
                Value tv_info = info_from_player_response(
                    *tv_pr, video_id, tv.name, tv.user_agent, options);
                const Value* fmts = tv_info.find("formats");
                if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
                    std::fprintf(stderr, "[sig] tv formats=%zu\n",
                                 fmts && fmts->is_array()
                                     ? fmts->as_array().size()
                                     : 0);
                std::vector<Value> extra;
                if (fmts && fmts->is_array())
                    extra.assign(fmts->as_array().begin(), fmts->as_array().end());
                if (!info) {
                    if (!extra.empty()) info = std::move(tv_info);
                } else {
                    append_formats(*info, std::move(extra));
                }
            } catch (const std::exception& e) {
                // Keep base; HLS below may still add formats.
                if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
                    std::fprintf(stderr, "[sig] tv merge failed: %s\n",
                                 e.what());
            } catch (...) {
                // Keep base; HLS below may still add formats.
            }
        }
        if (hls_manifest && info) {
            bool missing_pot = false;
            // Upstream web_safari HLS policy: not required,
            // recommended. Missing-pot manifests are reported
            // and skipped by transform_manifest_url.
            YoutubePotPolicy hls_policy = gvs_pot_policy_for(
                safari.name, YoutubeStreamingProtocol::Hls);
            proc.video_id = video_id;
            {
                InfoOptions wiring;
                apply_pot_wiring(ctx, wiring);
                proc.fetch_pot_arg = wiring.fetch_pot_arg;
                proc.pot_report = wiring.pot_report;
                proc.missing_pot_allowed =
                    std::find(wiring.formats_arg.begin(),
                              wiring.formats_arg.end(),
                              "missing_pot") != wiring.formats_arg.end();
            }
            auto transformed = proc.transform_manifest_url(
                *hls_manifest, "hls", safari.name, std::nullopt, hls_policy,
                /*is_premium_subscriber=*/false,
                /*player_token_provided=*/false, callbacks, missing_pot);
            if (transformed) {
                M3u8Opts opts;
                opts.fatal = false;
                auto hls_fmts = ctx.m3u8_formats(*transformed, video_id, opts);
                std::vector<Value> kept;
                Value headers = Value::object(
                    {{"User-Agent", Value(safari.user_agent)}});
                for (auto& f : hls_fmts) {
                    // itag from the variant URL (.../itag/96/...),
                    // as upstream's manifest loop extracts it.
                    std::optional<std::string> itag;
                    std::string url = f.get_string("url");
                    size_t pos = url.find("/itag/");
                    if (pos != std::string::npos) {
                        size_t start = pos + 6, end = start;
                        while (end < url.size() &&
                               std::isdigit(static_cast<unsigned char>(url[end])))
                            ++end;
                        if (end > start) itag = url.substr(start, end - start);
                    }
                    if (!proc.process_manifest_format(f, "hls", safari.name,
                                                      itag, missing_pot))
                        continue;
                    f.set("http_headers", headers);
                    kept.push_back(std::move(f));
                }
                append_formats(*info, std::move(kept));
            }
        }
        return info;
    }
    return base;
}

// ---- comments paging + live_chat entry (watch-page path) ----
// Upstream _get_comments/_comment_entries with the pure helpers
// doing sort-menu/thread parsing. Hard caps where upstream is
// unbounded: 200 next requests, 10000 comments (max_comments
// extractor-arg can lower/raise within the request cap), depth 10.
struct YoutubeCommentFetcher {
    ExtractContext& ctx;
    std::string video_id;
    Value ytcfg;
    YoutubeSession& session;
    YoutubeCommentTracker tracker;
    std::vector<Value> out;
    long long requests = 0;
    YoutubeApiBudget budget{200};
    long long max_total = 10000;
    long long max_parents = 10000;
    long long max_replies = 10000;
    long long max_replies_per_thread = 10000;
    long long max_depth = 10;
    bool truncated = false;

    bool capped() {
        if (static_cast<long long>(out.size()) >= max_total ||
            requests >= 200) {
            truncated = true;
            return true;
        }
        return false;
    }
    std::optional<Value> next_page(const Value& continuation) {
        if (capped()) return std::nullopt;
        ++requests;
        YoutubeCallApiOptions call;
        call.ep = "next";
        call.video_id = video_id;
        call.fatal = false;
        // enrich_with_watch_page reports the aggregate outcome
        // (no comments / safety cap), not each page failure.
        call.warn_on_failure = false;
        call.errnote = "Unable to download comment page";
        call.query = continuation;
        call.ytcfg = ytcfg;
        call.visitor_data = session.visitor_data;
        std::string key = ytcfg.get_string("INNERTUBE_API_KEY");
        if (!key.empty()) call.api_key = key;
        call.budget = &budget;
        auto response = youtube_call_api(ctx, call);
        if (response) session.absorb(ctx.params, {*response, ytcfg});
        return response;
    }
    static std::vector<Value> continuation_items(const Value& response) {
        std::vector<Value> pages;
        const Value* eps = response.find("onResponseReceivedEndpoints");
        if (!eps || !eps->is_array()) return pages;
        for (const Value& ep : eps->as_array())
            for (const char* cmd : {"reloadContinuationItemsCommand",
                                    "appendContinuationItemsAction"})
                if (const Value* items = dig(ep, {cmd, "continuationItems"});
                    items && items->is_array())
                    pages.push_back(*items);
        return pages;
    }
    void run(std::optional<Value> continuation,
             const std::optional<std::string>& parent, long long depth,
             bool first) {
        while (continuation && depth <= max_depth && !capped()) {
            auto response = next_page(*continuation);
            continuation = std::nullopt;
            if (!response) return;
            Value mutations = Value::array({});
            if (const Value* m = dig(*response,
                    {"frameworkUpdates", "entityBatchUpdate", "mutations"});
                m && m->is_array())
                mutations = *m;
            for (const Value& items : continuation_items(*response)) {
                if (first) {
                    std::string sort = "top";
                    auto cfg = configuration_arg(ctx.params, "comment_sort",
                                                 "youtube", std::nullopt,
                                                 false);
                    if (!cfg.empty()) sort = cfg[0];
                    if (auto q = youtube_comment_sort_continuation(items, sort)) {
                        continuation = q;
                        first = false;
                        break;
                    }
                    first = false;
                }
                long long now = std::chrono::duration_cast<
                                    std::chrono::seconds>(
                                    std::chrono::system_clock::now()
                                        .time_since_epoch())
                                    .count();
                auto entries = youtube_comment_thread_entries(
                    items, mutations, parent, now, tracker);
                for (auto& e : entries) {
                    if (static_cast<long long>(out.size()) >= max_total)
                        break;
                    out.push_back(std::move(e));
                }
                if (tracker.looping_detected) return;
                process_replies(items, mutations, depth);
                if (auto q = youtube_extract_continuation(
                        Value::object({{"contents", items}}))) {
                    continuation = q;
                    break;
                }
            }
        }
    }
    void process_replies(const Value& items, const Value& mutations,
                         long long depth) {
        if (depth >= max_depth || !items.is_array()) return;
        for (const Value& content : items.as_array()) {
            if (capped() ||
                tracker.total_reply_comments >= max_replies)
                return;
            const Value* thread = content.find("commentThreadRenderer");
            if (!thread) continue;
            const Value* replies =
                dig(*thread, {"replies", "commentRepliesRenderer"});
            if (!replies) continue;
            std::optional<std::string> parent_id;
            if (auto id = dig_str(*thread,
                    {"comment", "commentRenderer", "commentId"}))
                parent_id = id;
            else if (auto id = dig_str(*thread,
                         {"commentRenderer", "commentId"}))
                parent_id = id;
            if (!parent_id) continue;
            long long before = tracker.total_reply_comments;
            if (const Value* sub = replies->find("subThreads");
                sub && sub->is_array() && !sub->as_array().empty()) {
                long long now = std::chrono::duration_cast<
                                    std::chrono::seconds>(
                                    std::chrono::system_clock::now()
                                        .time_since_epoch())
                                    .count();
                auto entries = youtube_comment_thread_entries(
                    *sub, mutations, parent_id, now, tracker);
                for (auto& e : entries) {
                    if (static_cast<long long>(out.size()) >= max_total ||
                        tracker.total_reply_comments - before >
                            max_replies_per_thread)
                        break;
                    out.push_back(std::move(e));
                }
            }
            if (tracker.total_reply_comments - before >=
                max_replies_per_thread)
                continue;
            if (auto q = youtube_extract_continuation(*replies))
                run(q, parent_id, depth + 1, false);
        }
    }
};

long long config_ll(const std::vector<std::string>& cfg, size_t i,
                    long long fallback) {
    if (i >= cfg.size() || cfg[i].empty()) return fallback;
    try {
        size_t pos = 0;
        long long n = std::stoll(cfg[i], &pos);
        if (pos == cfg[i].size() && n >= 0) return n;
    } catch (...) {
    }
    return fallback;
}

bool param_truthy(const Value& params, const char* key) {
    const Value* v = params.find(key);
    return v && v->truthy();
}

// Watch-page enrichment, only when comments/subtitles were asked
// for: visitorData/dataSyncId absorb, live_chat subtitle entry
// (continuation token presence is the gate, as upstream), and
// comment paging. Failures warn explicitly, never silently.
Value enrich_with_watch_page(ExtractContext& ctx,
                             const std::string& video_id, Value info,
                             YoutubeSession& session,
                             YoutubeInitialState& initial_state) {
    bool want_comments = param_truthy(ctx.params, "get_comments");
    bool want_subs = param_truthy(ctx.params, "writesubtitles") ||
                     param_truthy(ctx.params, "writeautomaticsub") ||
                     param_truthy(ctx.params, "allsubtitles");
    if (!want_comments && !want_subs) return info;
    // _initial_extract: webpage (player_skip/webpage_client/pp
    // honoured) + ytcfg + initial_data (embedded, else `next` API).
    YoutubeInitialOptions initial_options;
    auto initial_extract = youtube_initial_extract(
        ctx, initial_state, initial_options,
        "https://www.youtube.com/watch?v=" + video_id,
        Value::object({}),
        "https://www.youtube.com/watch?v=" + video_id,
        initial_state.webpage_client, video_id);
    if (!initial_extract.webpage && !initial_extract.initial_data) {
        if (ctx.warn)
            ctx.warn(video_id +
                     ": unable to download watch page; comments/"
                     "live_chat unavailable");
        return info;
    }
    Value ytcfg = initial_extract.webpage_ytcfg;
    auto initial = initial_extract.initial_data;
    session.absorb(ctx.params,
                   {ytcfg, initial ? *initial : Value::object({})});
    if (initial) {
        std::string live_status = info.get_string("live_status");
        if (auto sub =
                youtube_live_chat_subtitle(*initial, video_id, live_status)) {
            Value subs = Value::object({});
            if (const Value* existing = info.find("subtitles");
                existing && existing->is_object())
                subs = existing->deep_copy();
            subs.set("live_chat", Value::array({*sub}));
            info.set("subtitles", subs);
        }
    }
    if (!want_comments) return info;
    std::optional<Value> continuation;
    if (initial) {
        if (const Value* contents = dig(*initial,
                {"contents", "twoColumnWatchNextResults", "results",
                 "results", "contents"});
            contents && contents->is_array())
            for (const Value& item : contents->as_array())
                if (const Value* renderer = item.find("itemSectionRenderer");
                    renderer &&
                    renderer->get_string("sectionIdentifier") ==
                        "comment-item-section")
                    continuation = youtube_extract_continuation(*renderer);
    }
    bool forced = !continuation.has_value();
    if (forced)
        continuation = youtube_build_api_continuation_query(
            youtube_generate_comment_continuation(video_id));
    YoutubeCommentFetcher fetcher{ctx, video_id, ytcfg, session};
    auto cfg = configuration_arg(ctx.params, "max_comments", "youtube",
                                 std::nullopt, false);
    fetcher.max_total = config_ll(cfg, 0, 10000);
    fetcher.max_parents = config_ll(cfg, 1, fetcher.max_total);
    fetcher.max_replies = config_ll(cfg, 2, fetcher.max_total);
    fetcher.max_replies_per_thread =
        config_ll(cfg, 3, fetcher.max_total);
    fetcher.max_depth = std::min<long long>(config_ll(cfg, 4, 10), 32);
    fetcher.run(continuation, std::nullopt, 1, true);
    if (fetcher.out.empty() && ctx.warn)
        ctx.warn(video_id +
                 ": no comments downloaded (comments may be "
                 "disabled or unavailable)");
    if (fetcher.truncated && ctx.warn)
        ctx.warn(video_id +
                 ": comment extraction stopped at the safety cap (" +
                 std::to_string(fetcher.out.size()) + " comments, " +
                 std::to_string(fetcher.requests) + " requests)");
    Value::Array arr;
    arr.reserve(fetcher.out.size());
    for (auto& c : fetcher.out) arr.push_back(std::move(c));
    info.set("comments", Value(std::move(arr)));
    return info;
}

class YoutubeIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Youtube"; }
    std::string valid_url() const override {
        // Simplified upstream _VALID_URL (see header). No lookahead:
        // PyRegex/std::regex cannot express it, so suitable() below
        // reproduces the (?!videoseries|live_stream) after
        // v|embed|e|shorts|live/ and YoutubeIE.suitable's list=
        // rejection. Anchored at ^; like upstream the scheme is
        // required (http/https or protocol-relative -- a bare host
        // does not match), the optional subdomain is a single \w+
        // label (no hyphen), and the youtube label is
        // case-insensitive per-letter ([yY][oO]...[eE], while
        // -nocookie/kids/.com stay lowercase). The whole prefix is
        // optional so a naked 11-char id matches, as upstream;
        // suitable() then restricts what may follow it. The
        // fragment prefix may not contain '?' (so a query string
        // cannot fake a #/watch path), and the 11-char id must be
        // followed by a non-id character or end-of-string (a 12+
        // char id is a different id, not a prefix match -- a
        // deliberate hardening deviation from upstream, which
        // truncates).
        return R"RE(^(?:(?:https?://|//)(?:(?:\w+\.)?[yY][oO][uU][tT][uU][bB][eE](?:-nocookie|kids)?\.com/(?:[^?#]*\#/)?(?:(?:v|embed|e|shorts|live)/|(?:(?:watch|movie)(?:_popup)?(?:\.php)?/?)?(?:\?|#!?)(?:[^#]*[&;])?v=)|youtu\.be/))?(?P<id>[0-9A-Za-z_-]{11})(?:[^0-9A-Za-z_-]|$))RE";
    }
    bool suitable(const std::string& url) const override {
        // Whitespace/control characters never appear in a real URL
        // and are a classic smuggling vector (e.g. an embedded
        // newline splitting the request line downstream). Upstream
        // accepts a trailing space/tab/newline after the id; this
        // rejection is a deliberate hardening deviation.
        for (unsigned char c : url)
            if (c <= 0x20 || c == 0x7F) return false;
        if (!InfoExtractor::suitable(url)) return false;
        // Naked id (no scheme/host prefix): upstream's
        // (?(1).+)?(?:#|$) allows only the id itself or id#frag.
        bool has_prefix = url.rfind("http://", 0) == 0 ||
                          url.rfind("https://", 0) == 0 ||
                          url.rfind("//", 0) == 0;
        if (!has_prefix &&
            !(url.size() == 11 || (url.size() > 11 && url[11] == '#')))
            return false;
        // Upstream YoutubeIE.suitable: a non-empty list= query
        // param defers to the playlist extractors.
        QueryParams qs = parse_qs(url);
        if (auto* list = qs.get("list");
            list && !list->empty() && !list->front().empty())
            return false;
        // Upstream lookahead: (?:v|embed|e|shorts|live)/
        // (?!videoseries|live_stream). Only that branch is
        // excluded -- watch?v=videoseries, youtu.be/videoseries
        // and the naked id still match, and a videoseries mention
        // in the query/fragment (?next=/embed/videoseries) does
        // not veto a real id.
        auto id = match_valid_url(url).first["id"];
        if (id == "videoseries" || id == "live_stream") {
            std::string region = url.substr(0, url.find('?'));
            for (const char* seg : {"v", "embed", "e", "shorts", "live"})
                if (region.find("/" + std::string(seg) + "/" + id) !=
                    std::string::npos)
                    return false;
        }
        return true;
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        // extract_id + _real_initialize (IE_NAME = "youtube").
        std::string video_id = youtube_extract_id(url);
        YoutubeInitialState initial_state;
        initial_state.ie_name = youtube_ie_name(ie_key());
        YoutubeInitialOptions initial_options;
        youtube_real_initialize(ctx, initial_state, initial_options);

        // initialize() auth sequence: _perform_login decision
        // (OAuth error / password warning, no credential is
        // read), PREF/SOCS cookies, cookie-auth state.
        // _LOGIN_REQUIRED is false for YoutubeIE.
        YoutubeAuthInit auth = youtube_initialize_auth_ctx(
            ctx.cookie_jar, ctx.params, false, ctx.warn);
        std::vector<Value> player_responses;
        report_unsupported_pot_inputs(ctx, video_id);
        YoutubeSession session;
        session.absorb(ctx.params, {});
        auto finish = [&](Value info) {
            Value out = enrich_with_watch_page(
                ctx, video_id, std::move(info), session,
                initial_state);
            // mark_watched (upstream: end of _real_extract).
            if (youtube_mark_watched_gate(ctx.params)) {
                unsigned char bytes[16];
                std::random_device rd;
                for (auto& b : bytes) b = static_cast<unsigned char>(rd());
                for (const auto& step : youtube_mark_watched_plan(
                         player_responses,
                         youtube_generate_cpn(bytes))) {
                    if (step.warning) {
                        if (ctx.warn) ctx.warn(*step.warning);
                    } else {
                        ctx.webpage(step.url, video_id, false,
                                    std::string("Unable to mark "
                                                "watched"));
                    }
                }
            } else if (auto skip =
                           youtube_mark_watched_skip_warning(
                               ctx.params)) {
                if (ctx.warn) ctx.warn(*skip);
            }
            if (ctx.cookie_jar) {
                if (auto rotated = youtube_cookie_rotation_warning(
                        auth.passed_auth_cookies,
                        youtube_is_authenticated(*ctx.cookie_jar)))
                    if (ctx.warn) ctx.warn(*rotated);
            }
            return out;
        };
        std::optional<std::string> playability_msg;
        bool fetch_failed = false;
        bool ok_but_no_formats = false;

        struct AttemptResult {
            Value info;
            YoutubeFormatProcessor processor;
        };
        auto attempt = [&](const Client& client,
                           const std::optional<std::string>& api_key)
            -> std::optional<AttemptResult> {
            // Client fallback is silent per attempt; the
            // aggregate failure is the ExtractorError below.
            YoutubeCallApiOptions call;
            call.ep = "player";
            call.video_id = video_id;
            call.fatal = false;
            call.warn_on_failure = false;
            call.errnote = "Unable to download player response";
            call.context = Value::object(
                {{"client", session.context_client(client)}});
            call.query.set("videoId", Value(video_id));
            Value checkok = youtube_get_checkok_params();
            for (auto& [k, v] : checkok.as_object())
                call.query.set(k, v);
            call.headers = {{"User-Agent", client.user_agent}};
            call.default_client = client.name;
            call.visitor_data = session.visitor_data;
            call.api_key = api_key;
            auto pr_opt = youtube_call_api(ctx, call);
            if (!pr_opt) {
                fetch_failed = true;
                return std::nullopt;
            }
            Value pr = *pr_opt;
            player_responses.push_back(pr.deep_copy());
            session.absorb(ctx.params, {pr});
            try {
                AttemptResult result;
                InfoOptions options;
                options.processor = &result.processor;
                options.get_translated_subs =
                    get_translated_subs_param(ctx.params);
                apply_pot_wiring(ctx, options);
                Value info = info_from_player_response(
                    pr, video_id, client.name, client.user_agent, options);
                const Value* fmts = info.find("formats");
                bool has_formats =
                    fmts && fmts->is_array() && !fmts->as_array().empty();
                if (!has_formats) {
                    // Live streams may only carry an HLS manifest.
                    if (auto hls = dig_str(pr, {"streamingData",
                                                "hlsManifestUrl"})) {
                        M3u8Opts opts;
                        opts.fatal = false;
                        auto hls_fmts = ctx.m3u8_formats(*hls, video_id,
                                                         opts);
                        if (!hls_fmts.empty()) {
                            Value::Array arr;
                            for (auto& f : hls_fmts)
                                arr.push_back(std::move(f));
                            info.set("formats", Value(std::move(arr)));
                            result.info = std::move(info);
                            return result;
                        }
                    }
                    ok_but_no_formats = true;
                    return std::nullopt;
                }
                result.info = std::move(info);
                return result;
            } catch (const ExtractorError& e) {
                if (!playability_msg) playability_msg = e.what();
                return std::nullopt;
            }
        };

        for (const Client& client : clients()) {
            if (auto result = attempt(client, std::nullopt)) {
                auto enriched = enrich_with_sig_clients(
                    ctx, video_id, std::move(result->info),
                    &result->processor, session);
                if (enriched) return finish(std::move(*enriched));
            }
        }

        // Last resort when the keyless path broke at fetch level or
        // yielded no formats (not on a definitive playability error
        // such as age gate / private / unavailable): reuse the ytcfg
        // INNERTUBE_API_KEY from the watch page, runtime only.
        if ((fetch_failed || ok_but_no_formats) && !playability_msg) {
            // Webpage-only _initial_extract (no initial_data API
            // request spent); player_skip=webpage disables this
            // fallback explicitly instead of silently fetching.
            auto initial_extract = youtube_initial_extract(
                ctx, initial_state, initial_options, url,
                Value::object({}),
                "https://www.youtube.com/watch?v=" + video_id,
                initial_state.webpage_client, video_id,
                /*fetch_initial_data=*/false);
            std::string key =
                initial_extract.webpage_ytcfg.get_string(
                    "INNERTUBE_API_KEY");
            if (key.empty() && initial_extract.webpage) {
                const std::string marker = "\"INNERTUBE_API_KEY\":\"";
                size_t pos = initial_extract.webpage->find(marker);
                if (pos != std::string::npos) {
                    size_t start = pos + marker.size();
                    size_t end =
                        initial_extract.webpage->find('"', start);
                    if (end != std::string::npos && end > start)
                        key = initial_extract.webpage->substr(
                            start, end - start);
                }
            }
            if (!key.empty()) {
                if (auto result = attempt(clients().front(), key)) {
                    auto enriched = enrich_with_sig_clients(
                        ctx, video_id, std::move(result->info),
                        &result->processor, session);
                    if (enriched) return finish(std::move(*enriched));
                }
            } else if (ctx.warn) {
                ctx.warn(video_id +
                         ": no INNERTUBE_API_KEY available from watch "
                         "page (download failed or player_skip=webpage); "
                         "keyed player retry skipped");
            }
        }

        if (!playability_msg) {
            // Plain clients yielded nothing usable; the cipher
            // client may still work once sig/n are solved.
            if (auto rescued = enrich_with_sig_clients(
                    ctx, video_id, std::nullopt, nullptr, session))
                return finish(std::move(*rescued));
        }
        if (playability_msg) throw ExtractorError(*playability_msg, true);
        if (ok_but_no_formats)
            throw ExtractorError(
                video_id + ": No video formats found! This video may "
                           "require a PO token or signature solving "
                           "(install deno for the sig/n solver)",
                true);
        throw ExtractorError(video_id +
                                 ": Unable to download player response",
                             true);
    }
};

}  // namespace

void register_youtube_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<YoutubeIE>());
}

}  // namespace ytdlp
