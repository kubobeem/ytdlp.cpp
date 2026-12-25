// Site extractors, group 91: tver/tvplay/wordpress (6) + wppilot/adobepass/unsupported (6) = 12 classes.
// Deviations noted at each fragment below.
#include "extractors_final91.hpp"

// Site extractors, group 91 fragment A: tver.py (2, with streaks.py's
// StreaksBaseIE folded in as a helper) + tvplay.py (2) + wordpress.py
// (2) = 6 registered classes. See extractor_base.hpp /
// extractors_group89.hpp for the conventions: all network access goes
// through the injected ExtractContext fetcher, fixtures live in
// test_frag91A.cpp / oracle_frag91A.py, and deviations from Python are
// noted at each site below.
//
// Registration order (register_frag91A_extractors, namespace
// ytdlp::frag91A, for the parent merging this fragment):
//    1. Frag91ATVerIE                        ie_key "TVer"
//    2. Frag91ATVerOlympicIE                 ie_key "TVerOlympic"
//                                             (IE_NAME tver:olympic)
//    3. Frag91ATVPlayIE                      ie_key "TVPlay"
//                                             (IE_NAME mtg)
//    4. Frag91ATVPlayHomeIE                  ie_key "TVPlayHome"
//    5. Frag91AWordpressPlaylistEmbedIE      ie_key
//                                             "WordpressPlaylistEmbed"
//                                             (IE_NAME wordpress:playlist)
//    6. Frag91AWordpressMiniAudioPlayerEmbedIE
//                                             ie_key
//                                             "WordpressMiniAudioPlayerEmbed"
//                                             (IE_NAME
//                                              wordpress:mb.miniAudioPlayer)
//
// The two WordPress classes are embed-only upstream (_VALID_URL =
// False): valid_url() is empty and real_extract throws; their
// _extract_from_webpage logic is exposed as the free functions
// frag91A_wordpress_playlist_extract_from_webpage /
// frag91A_wordpress_mini_audio_player_extract_from_webpage for the
// Generic-extractor embed registry. These two free functions need
// declarations added to the merged group91 header when integrating.
//
// Deviations in short: login / cookie machinery is not ported and no
// credentials are read or transcribed. TVer's _real_initialize
// (platform session creation + STREAKS API info download) is folded
// into real_extract and cached on the extractor instance (Python
// caches in class variables); the platform uid/token and the rotating
// Streaks API key come from those downloads exactly as upstream.
// TVerOlympic's two hardcoded upstream API keys are NOT transcribed:
// the X-Streaks-Api-Key header is sent only when ctx.params
// "tver_olympic_api_key" (video) / "tver_olympic_live_api_key" (live)
// is supplied. HTTP-status-dependent branches collapse to generic
// fetch failures (the fetcher carries no status): Streaks' 403/404
// error-body parsing (including its geo-restriction re-raise, so
// TVer's GeoRestrictedError catch is unreachable through the generic
// failure) and TVPlay's 403 streams error-body "msg" extraction.
// Geo-verification / geo-bypass headers are not sent (Streaks base,
// TVPlay's _initialize_geo_bypass). Python KeyError/IndexError/
// TypeError/AttributeError from direct indexing surface as
// ExtractorError carrying the key name. Lazy generators are
// materialized eagerly: TVer series episode ids and both WordPress
// _extract_from_webpage yields. TVPlayHome's thumbnail set() becomes
// an ordered dedup (Python's set order is hash-dependent).
// _VALID_URL rewrites (PyRegex has no verbose mode): TVPlay's and
// TVPlayHome's (?x) patterns are flattened verbatim; TVer's and
// TVerOlympic's patterns are verbatim. Python's bug-report suffix on
// non-expected ExtractorErrors / warnings and the [IE] prefix on
// warning messages are not reproduced (core convention).

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace frag91A {

// ---- small helpers (frag91A-prefixed shapes, cf. frag89A) ----

const Value* frag91A_jget(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> frag91A_jstr(const Value& v,
                                        const std::string& key) {
    const Value* f = frag91A_jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python dict[key] on a missing key / non-dict raises KeyError/TypeError;
// the port throws ExtractorError carrying the key name (deviation).
const Value& frag91A_required(const Value& v, const char* key) {
    const Value* f = frag91A_jget(v, key);
    if (!f) throw ExtractorError("'" + std::string(key) + "'");
    return *f;
}
// Python dict.get(key): null when absent; AttributeError on a non-dict
// surfaces as ExtractorError (deviation: error type).
Value frag91A_dict_get(const Value& v, const std::string& key) {
    if (!v.is_object()) throw ExtractorError("'" + key + "'");
    const Value* f = v.find(key);
    return f ? *f : Value();
}
Value frag91A_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value frag91A_ll_or_null(const std::optional<long long>& n) {
    return n ? Value(*n) : Value();
}
Value frag91A_double_or_null(const std::optional<double>& n) {
    return n ? Value(*n) : Value();
}
// Python str(x) for JSON scalars that reach URLs / ids / messages.
std::string frag91A_py_str(const Value& v) {
    if (v.is_string()) return v.as_string();
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_null()) return "None";
    if (v.is_number()) {
        double d = v.as_number();
        if (d == std::floor(d) && std::fabs(d) < 1e15)
            return std::to_string(static_cast<long long>(d));
        return v.dump();
    }
    return v.dump();
}
std::string frag91A_replace_all(std::string s, const std::string& from,
                                const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
Value frag91A_fmt_array(const std::vector<Value>& fmts) {
    Value out = Value::array({});
    for (auto& f : fmts) out.as_array().push_back(f);
    return out;
}
SearchOpts frag91A_default_none_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.default_value = Value();
    o.warn = ctx.warn;
    return o;
}
SearchOpts frag91A_warn_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.warn = ctx.warn;
    return o;
}
std::optional<std::string> frag91A_rx_opt(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::string& text, const std::string& name) {
    auto v = ctx.search(patterns, text, name,
                        frag91A_default_none_opts(ctx));
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}
std::string frag91A_rx_fatal(ExtractContext& ctx,
                             const std::vector<std::string>& patterns,
                             const std::string& text,
                             const std::string& name) {
    auto v = ctx.search(patterns, text, name, frag91A_warn_opts(ctx));
    if (!v || !v->is_string())
        throw RegexNotFoundError("Unable to extract " + name);
    return v->as_string();
}
std::optional<std::string> frag91A_param_str(ExtractContext& ctx,
                                             const std::string& key) {
    const Value* v = ctx.params.find(key);
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
bool frag91A_param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* v = ctx.params.find(key);
    return v && v->truthy();
}
void frag91A_warn(ExtractContext& ctx, const std::string& msg) {
    if (ctx.warn) ctx.warn(msg);
}
// Python raise_no_formats: with expected=True and
// ignore_no_formats_error/wait_for_video set it only warns (returns
// true) and extraction continues.
bool frag91A_raise_no_formats(ExtractContext& ctx, const std::string& msg,
                              bool expected = false) {
    if (expected && (frag91A_param_truthy(ctx, "ignore_no_formats_error") ||
                     frag91A_param_truthy(ctx, "wait_for_video"))) {
        frag91A_warn(ctx, msg);
        return true;
    }
    throw ExtractorError(msg, expected);
}
// Python raise_geo_restricted: with metadata_available and
// ignore_no_formats_error/wait_for_video set it only warns (returns
// true); otherwise GeoRestrictedError.
bool frag91A_raise_geo_restricted(ExtractContext& ctx,
                                  const std::string& msg,
                                  const std::vector<std::string>& countries,
                                  bool metadata_available = false) {
    if (metadata_available &&
        (frag91A_param_truthy(ctx, "ignore_no_formats_error") ||
         frag91A_param_truthy(ctx, "wait_for_video"))) {
        frag91A_warn(ctx, msg);
        return true;
    }
    throw GeoRestrictedError(msg, countries);
}
// traverse_obj helpers for the shapes these extractors use. A value
// of None / {} is "unhelpful" and discarded by traverse_obj; a dict
// spec omits keys whose value is unhelpful.
bool frag91A_unhelpful(const Value& v) {
    return v.is_null() || (v.is_object() && v.as_object().empty());
}
std::optional<Value> frag91A_trav(
    const Value& v, const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const std::string& k : keys) {
        cur = frag91A_jget(*cur, k);
        if (!cur) return std::nullopt;
    }
    if (frag91A_unhelpful(*cur)) return std::nullopt;
    return *cur;
}
// (..., {str}): only strings survive the type filter.
std::optional<std::string> frag91A_trav_str(
    const Value& v, const std::vector<std::string>& keys) {
    auto raw = frag91A_trav(v, keys);
    if (!raw || !raw->is_string()) return std::nullopt;
    return raw->as_string();
}
void frag91A_set_str(Value& obj, const std::string& key,
                     const std::optional<std::string>& v) {
    if (v) obj.set(key, Value(*v));
}
void frag91A_set_ll(Value& obj, const std::string& key,
                    const std::optional<long long>& v) {
    if (v) obj.set(key, Value(*v));
}
// Items of a list-or-dict traversal (..., ): array items, or dict
// values in insertion order; anything else yields nothing.
std::vector<Value> frag91A_items(const Value& v) {
    if (v.is_array()) return v.as_array();
    std::vector<Value> out;
    if (v.is_object())
        for (const auto& kv : v.as_object()) out.push_back(kv.second);
    return out;
}
std::string frag91A_lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
// {clean_html}: only strings survive (try_call), result may be "".
std::optional<std::string> frag91A_clean(const Value* v) {
    if (!v || !v->is_string()) return std::nullopt;
    return clean_html(v->as_string());
}
// {clean_html}, filter: empty results are dropped too.
std::optional<std::string> frag91A_clean_filter(const Value* v) {
    auto c = frag91A_clean(v);
    if (!c || c->empty()) return std::nullopt;
    return c;
}
// {parse_iso8601}: only strings survive (try_call).
std::optional<long long> frag91A_iso(const Value* v) {
    if (!v || !v->is_string()) return std::nullopt;
    return parse_iso8601(v->as_string());
}
// Python _configuration_arg(key, [default])[0] for this extractor.
std::string frag91A_config_arg(ExtractContext& ctx, const std::string& key,
                               const std::string& ie_key,
                               const std::string& def) {
    auto args = configuration_arg(ctx.params, key, ie_key,
                                  std::vector<std::string>{def});
    return args.empty() ? def : args[0];
}
// Python json.dumps with default separators (', ', ': ') for the
// hand-built Streaks SSAI session POST body (scalar ids only here).
std::string frag91A_py_json_dumps(const Value& v) {
    if (v.is_string()) return Value(v.as_string()).dump();
    return frag91A_py_str(v);
}
// Python update_url_query(url, ordered query dict): existing keys
// keep their position, new keys append in the given order.
std::string frag91A_update_url_query(
    const std::string& url,
    const std::vector<std::pair<std::string, std::vector<std::string>>>&
        update) {
    std::string base = url;
    std::string fragment;
    size_t hash = base.find('#');
    if (hash != std::string::npos) {
        fragment = base.substr(hash);
        base = base.substr(0, hash);
    }
    QueryParams params = parse_qs(base);
    size_t q = base.find('?');
    if (q != std::string::npos) base = base.substr(0, q);
    for (const auto& kv : update) params.set(kv.first, kv.second);
    std::string qs = urlencode_query(params);
    return base + (qs.empty() ? "" : "?" + qs) + fragment;
}

// ---- streaks.py StreaksBaseIE (folded in; cf. group89) ----

// StreaksBaseIE._extract_from_streaks_api. Deviation: the HTTP
// 403/404 error-body branch (geo-restriction / access-denied /
// media-not-found messages) collapses to a generic fetch failure,
// and geo-verification headers are not sent.
Value frag91A_extract_streaks(
    ExtractContext& ctx, const std::string& project_id,
    const std::string& media_id,
    const std::map<std::string, std::string>& extra_headers,
    bool live_from_start = false) {
    std::map<std::string, std::string> headers = {
        {"Accept", "application/json"},
        {"Origin", "https://players.streaks.jp"},
    };
    for (const auto& kv : extra_headers) headers[kv.first] = kv.second;
    auto response = ctx.json(
        "https://playback.api.streaks.jp/v1/projects/" + project_id +
            "/medias/" + media_id,
        media_id, true, std::nullopt, {}, headers);
    if (!response) throw ExtractorError("Unable to download JSON metadata");

    Value streaks_id = frag91A_required(*response, "id");
    std::optional<std::string> live_status;
    if (auto type = frag91A_jstr(*response, "type")) {
        if (*type == "clip") live_status = "was_live";
        else if (*type == "file") live_status = "not_live";
        else if (*type == "linear" || *type == "live")
            live_status = "is_live";
    }

    std::vector<Value> formats;
    Value subtitles = Value::object({});
    bool drm_formats = false;
    const Value& sources = frag91A_required(*response, "sources");
    std::vector<Value> source_list = frag91A_items(sources);
    // ssai = traverse_obj(sources, (..., 'ssai', {dict}, any))
    bool has_ssai = false;
    for (const Value& source : source_list) {
        const Value* ssai = frag91A_jget(source, "ssai");
        if (ssai && ssai->is_object() && !ssai->as_object().empty()) {
            has_ssai = true;
            break;
        }
    }
    for (const Value& source : source_list) {
        // traverse filter: url_or_none(v['src']) must hold.
        const Value& src_value = frag91A_required(source, "src");
        if (!src_value.is_string() || !url_or_none(src_value.as_string()))
            continue;
        std::string src_url = src_value.as_string();
        const Value* key_systems = frag91A_jget(source, "key_systems");
        if (key_systems && key_systems->truthy()) {
            drm_formats = true;
            continue;
        }
        bool is_live = live_status && *live_status == "is_live";
        auto ext = mimetype2ext(frag91A_jstr(source, "type"));
        if (!ext || *ext != "m3u8") {
            frag91A_warn(ctx, "Unsupported stream type: " +
                                  (ext ? *ext : std::string("None")));
            continue;
        }
        if (is_live && has_ssai) {
            Value source_id = frag91A_required(source, "id");
            auto session = download_json(
                ctx.fetch,
                "https://ssai.api.streaks.jp/v1/projects/" + project_id +
                    "/medias/" + frag91A_py_str(streaks_id) +
                    "/ssai/session",
                media_id, std::nullopt, true,
                "{\"id\": " + frag91A_py_json_dumps(source_id) + "}",
                {{"Content-Type", "application/json"},
                 {"Accept", "application/json"}},
                {}, nullptr, ctx.warn);
            if (!session)
                throw ExtractorError("Unable to download JSON metadata");
            std::vector<std::pair<std::string, std::vector<std::string>>>
                session_params;
            if (session->is_array() && !session->as_array().empty()) {
                if (auto query =
                        frag91A_jstr(session->as_array()[0], "query")) {
                    session_params = parse_qs("?" + *query).items;
                }
            }
            if (!session_params.empty())
                src_url = frag91A_update_url_query(src_url, session_params);
        }
        M3u8Opts opts;
        opts.ext = "mp4";
        opts.m3u8_id = "hls";
        opts.fatal = false;
        opts.live = is_live;
        auto pair = ctx.m3u8_formats_and_subtitles(src_url, media_id, opts);
        for (Value& fmt : pair.first) {
            if (live_from_start) {
                Value* downloader_options =
                    fmt.find("downloader_options");
                if (!downloader_options) {
                    fmt.set("downloader_options", Value::object({}));
                    downloader_options = fmt.find("downloader_options");
                }
                downloader_options->set(
                    "ffmpeg_args",
                    Value::array({Value("-live_start_index"), Value("0")}));
                fmt.set("is_from_start", Value(true));
            }
            formats.push_back(fmt);
        }
        subtitles = merge_subtitles({pair.second}, subtitles);
    }

    if (formats.empty() && drm_formats) {
        // Python report_drm -> raise_no_formats(expected=True).
        frag91A_raise_no_formats(ctx, "This video is DRM protected", true);
    }
    Value formats_value = frag91A_fmt_array(formats);
    remove_duplicate_formats(formats_value);

    if (const Value* tracks = frag91A_jget(*response, "tracks")) {
        for (const Value& track : frag91A_items(*tracks)) {
            // traverse filter: v['kind'] / v['src'] direct indexing.
            const Value& kind_value = frag91A_required(track, "kind");
            const Value& src_value = frag91A_required(track, "src");
            if (!kind_value.is_string() ||
                (kind_value.as_string() != "captions" &&
                 kind_value.as_string() != "subtitles") ||
                !src_value.is_string() ||
                !url_or_none(src_value.as_string()))
                continue;
            std::string lang = "ja";
            if (auto srclang = frag91A_jstr(track, "srclang")) {
                if (!srclang->empty()) lang = frag91A_lower(*srclang);
            }
            Value* existing = subtitles.find(lang);
            if (!existing) {
                subtitles.set(lang, Value::array({}));
                existing = subtitles.find(lang);
            }
            existing->as_array().push_back(
                Value::object({{"url", Value(src_value.as_string())}}));
        }
    }

    Value out = Value::object({});
    out.set("id", streaks_id);
    out.set("display_id", Value(media_id));
    out.set("formats", formats_value);
    out.set("live_status", frag91A_or_null(live_status));
    out.set("subtitles", subtitles);
    out.set("uploader_id", Value(project_id));
    if (auto title = frag91A_clean_filter(frag91A_jget(*response, "name")))
        out.set("title", Value(*title));
    if (auto desc =
            frag91A_clean_filter(frag91A_jget(*response, "description")))
        out.set("description", Value(*desc));
    if (const Value* d = frag91A_jget(*response, "duration")) {
        if (auto dur = float_or_none(*d)) out.set("duration", Value(*dur));
    }
    if (auto modified = frag91A_iso(frag91A_jget(*response, "updated_at")))
        out.set("modified_timestamp", Value(*modified));
    if (const Value* tags = frag91A_jget(*response, "tags")) {
        Value cleaned = Value::array({});
        for (const Value& tag : frag91A_items(*tags)) {
            if (auto c = frag91A_clean_filter(&tag))
                cleaned.as_array().push_back(Value(*c));
        }
        if (!cleaned.as_array().empty()) out.set("tags", cleaned);
    }
    for (const char* key : {"thumbnail", "poster"}) {
        const Value* node = frag91A_jget(*response, key);
        if (!node) continue;
        auto src = frag91A_jstr(*node, "src");
        if (src && url_or_none(*src)) {
            out.set("thumbnail", Value(*url_or_none(*src)));
            break;
        }
    }
    if (auto ts = frag91A_iso(frag91A_jget(*response, "created_at")))
        out.set("timestamp", Value(*ts));
    return out;
}

// ---- tver.py ----

const std::map<std::string, std::string>& frag91A_tver_headers() {
    static const std::map<std::string, std::string> headers = {
        {"x-tver-platform-type", "web"},
        {"Origin", "https://tver.jp"},
        {"Referer", "https://tver.jp/"},
    };
    return headers;
}

class Frag91ATVerIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "TVer"; }
    std::string valid_url() const override {
        // Verbatim upstream pattern.
        return R"(https?://(?:www\.)?tver\.jp/(?:(?P<type>lp|corner|series|episodes?|feature)/)+(?P<id>[a-zA-Z0-9]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        initialize(ctx);
        auto groups = match_valid_url(url).first;
        std::string video_id = groups["id"];
        std::string video_type = groups["type"];
        std::string backend =
            frag91A_config_arg(ctx, "backend", "TVer", "streaks");
        if (backend != "brightcove" && backend != "streaks")
            throw ExtractorError("Invalid backend value: " + backend, true);

        if (video_type == "series") {
            auto series_info = call_platform_api(
                ctx, "v2/callSeries/" + video_id, video_id, true, {});
            std::vector<std::string> episode_urls;
            for (const std::string& episode_id :
                 yield_episode_ids_for_series(ctx, video_id))
                episode_urls.push_back("https://tver.jp/episodes/" +
                                       episode_id);
            auto title = series_info
                             ? frag91A_trav_str(*series_info,
                                                {"result", "content",
                                                 "content", "title"})
                             : std::nullopt;
            // playlist_from_matches dedups (orderedSet) like Python;
            // the lazy episode-id generator is materialized eagerly.
            return playlist_from_matches(episode_urls, video_id, title,
                                         std::string("TVer"));
        }

        if (video_type != "episodes") {
            auto webpage = ctx.webpage(url, video_id);
            if (!webpage)
                throw ExtractorError("Unable to download webpage");
            std::string resolved = frag91A_rx_fatal(
                ctx,
                {R"RE(canonical"\s*href="(https?://tver\.jp/[^"]+)")RE",
                 R"RE(&link=(https?://tver\.jp/[^?&]+)[?&])RE"},
                *webpage, "url regex");
            auto resolved_id = match_id(resolved);
            if (!resolved_id)
                throw ExtractorError("Unsupported URL: " + resolved);
            video_id = *resolved_id;
        }

        auto episode_info = call_platform_api(
            ctx, "v1/callEpisode/" + video_id, video_id, false,
            {{"require_data",
              "mylist,later[epefy106ur],good[epefy106ur],"
              "resume[epefy106ur]"}});
        Value episode_content = Value::object({});
        if (episode_info) {
            if (auto content = frag91A_trav(
                    *episode_info, {"result", "episode", "content"}))
                episode_content = *content;
        }

        std::string version = "5";
        if (const Value* v = frag91A_jget(episode_content, "version")) {
            if (auto s = str_or_none(*v)) version = *s;
        }
        auto video_info = ctx.json(
            "https://statics.tver.jp/content/episode/" + video_id +
                ".json",
            video_id, true, std::nullopt, {{"v", version}},
            {{"Referer", "https://tver.jp/"}});
        if (!video_info)
            throw ExtractorError("Unable to download JSON metadata");

        std::optional<std::string> episode;
        if (const Value* t = frag91A_jget(episode_content, "title"))
            episode = strip_or_none(*t);
        std::optional<std::string> series;
        if (const Value* t = frag91A_jget(episode_content, "seriesTitle"))
            series = str_or_none(*t);
        std::string joined = join_nonempty({series, episode}, " ");
        std::optional<std::string> title;
        if (!joined.empty()) {
            title = joined;
        } else if (const Value* t = frag91A_jget(*video_info, "title")) {
            title = str_or_none(*t);
        }
        std::optional<std::string> provider;
        if (const Value* t =
                frag91A_jget(episode_content, "productionProviderName"))
            provider = str_or_none(*t);
        std::optional<std::string> onair_label;
        if (const Value* t =
                frag91A_jget(episode_content, "broadcastDateLabel"))
            onair_label = str_or_none(*t);

        Value thumbnails = Value::array({});
        const struct {
            const char* quality;
            int width;
            int height;
        } thumb_specs[] = {{"small", 480, 270},
                           {"medium", 640, 360},
                           {"large", 960, 540},
                           {"xlarge", 1280, 720}};
        for (const auto& spec : thumb_specs) {
            thumbnails.as_array().push_back(Value::object({
                {"id", Value(spec.quality)},
                {"url", Value(update_url_query(
                            "https://statics.tver.jp/images/content/"
                            "thumbnail/episode/" +
                                std::string(spec.quality) + "/" + video_id +
                                ".jpg",
                            {{"v", {version}}}))},
                {"width", Value(spec.width)},
                {"height", Value(spec.height)},
            }));
        }

        Value metadata = Value::object({});
        metadata.set("title", frag91A_or_null(title));
        metadata.set("series", frag91A_or_null(series));
        metadata.set("episode", frag91A_or_null(episode));
        // an another title which is considered "full title" for some
        // viewers
        metadata.set("alt_title",
                     Value(join_nonempty({title, provider, onair_label},
                                         " ")));
        metadata.set("channel", frag91A_or_null(provider));
        metadata.set("thumbnails", thumbnails);
        frag91A_set_str(metadata, "description",
                        frag91A_trav_str(*video_info, {"description"}));
        if (auto raw = frag91A_trav(*video_info,
                                    {"viewStatus", "startAt"}))
            frag91A_set_ll(metadata, "release_timestamp",
                           int_or_none(*raw));
        if (auto raw = frag91A_trav(*video_info, {"no"}))
            frag91A_set_ll(metadata, "episode_number", int_or_none(*raw));
        frag91A_set_str(metadata, "series_id",
                        frag91A_trav_str(*video_info, {"seriesID"}));
        frag91A_set_str(metadata, "season_id",
                        frag91A_trav_str(*video_info, {"seasonID"}));

        std::optional<std::string> brightcove_id =
            frag91A_trav_str(*video_info, {"video", "videoRefID"});
        if (!brightcove_id)
            brightcove_id =
                frag91A_trav_str(*video_info, {"video", "videoID"});
        if (brightcove_id &&
            brightcove_id->find_first_not_of("0123456789") !=
                std::string::npos)
            brightcove_id = "ref:" + *brightcove_id;

        std::optional<std::string> streaks_id =
            frag91A_trav_str(*video_info, {"streaks", "videoRefID"});
        if (streaks_id && streaks_id->rfind("ref:", 0) != 0)
            streaks_id = "ref:" + *streaks_id;

        // Deprecated Brightcove extraction reachable w/extractor-arg
        // or fallback; errors are expected
        if (backend == "brightcove" || !streaks_id) {
            if (backend != "brightcove")
                frag91A_warn(ctx, "No STREAKS ID found; falling back to "
                                  "Brightcove extraction");
            if (!brightcove_id)
                throw ExtractorError(
                    "Unable to extract brightcove reference ID", true);
            auto account_id =
                frag91A_trav_str(*video_info, {"video", "accountID"});
            if (!account_id)
                throw ExtractorError(
                    "Unable to extract brightcove account ID", true);
            Value out = metadata;
            out.set("_type", Value("url_transparent"));
            out.set("url",
                    Value(smuggle_url(
                        "http://players.brightcove.net/" + *account_id +
                            "/default_default/index.html?videoId=" +
                            *brightcove_id,
                        Value::object({{"geo_countries",
                                        Value::array({Value("JP")})}}))));
            out.set("ie_key", Value("BrightcoveNew"));
            return out;
        }

        // video_info['streaks']['projectID'] direct indexing.
        const Value& streaks_node = frag91A_required(*video_info, "streaks");
        std::string project_id =
            frag91A_py_str(frag91A_required(streaks_node, "projectID"));
        // key_idx = month in JST (UTC+9) % 6 or 6.
        std::time_t jst = std::time(nullptr) + 9 * 3600;
        std::tm tm_utc{};
        gmtime_r(&jst, &tm_utc);
        int key_idx = (tm_utc.tm_mon + 1) % 6;
        if (key_idx == 0) key_idx = 6;
        std::string api_key;
        {
            const Value& project_info =
                frag91A_required(streaks_api_info_, project_id.c_str());
            const Value& keys = frag91A_required(project_info, "api_key");
            api_key = frag91A_py_str(frag91A_required(
                keys, ("key0" + std::to_string(key_idx)).c_str()));
        }

        Value streaks_info;
        try {
            streaks_info = frag91A_extract_streaks(
                ctx, project_id, *streaks_id,
                {{"Origin", "https://tver.jp"},
                 {"Referer", "https://tver.jp/"},
                 {"X-Streaks-Api-Key", api_key}});
        } catch (const GeoRestrictedError& e) {
            // Catch and re-raise with metadata_available to support
            // --ignore-no-formats-error. (Unreachable while the
            // Streaks 403 branch collapses to a generic failure.)
            frag91A_raise_geo_restricted(ctx, e.msg(), {"JP"}, true);
            streaks_info = Value::object({});
        }

        Value out = streaks_info;
        for (const auto& kv : metadata.as_object()) out.set(kv.first, kv.second);
        out.set("id", Value(video_id));
        if (brightcove_id) {
            // make_archive_id('BrightcoveNew', brightcove_id)
            out.set("_old_archive_ids",
                    Value::array(
                        {Value("brightcovenew " + *brightcove_id)}));
        } else {
            out.set("_old_archive_ids", Value());
        }
        return out;
    }

private:
    bool initialized_ = false;
    std::map<std::string, std::string> platform_query_;
    Value streaks_api_info_;

    // _real_initialize, folded into real_extract and cached on the
    // instance (Python: initialize() + class variables).
    void initialize(ExtractContext& ctx) {
        if (initialized_) return;
        auto session_info = download_json(
            ctx.fetch,
            "https://platform-api.tver.jp/v2/api/platform_users/browser/"
            "create",
            std::nullopt, std::nullopt, true,
            std::string("device_type=pc"), {}, {}, nullptr, ctx.warn);
        if (!session_info)
            throw ExtractorError("Unable to download JSON metadata");
        for (const char* key : {"platform_uid", "platform_token"}) {
            if (auto value =
                    frag91A_trav(*session_info, {"result", key}))
                platform_query_[key] = frag91A_py_str(*value);
        }
        auto info = ctx.json(
            "https://player.tver.jp/player/streaks_info_v2.json",
            std::nullopt, true,
            std::string("Unable to download STREAKS API info"));
        if (!info)
            throw ExtractorError("Unable to download STREAKS API info");
        streaks_api_info_ = *info;
        initialized_ = true;
    }

    std::optional<Value> call_platform_api(
        ExtractContext& ctx, const std::string& path,
        const std::string& video_id, bool fatal,
        const std::map<std::string, std::string>& query) {
        std::map<std::string, std::string> merged = platform_query_;
        for (const auto& kv : query) merged[kv.first] = kv.second;
        return ctx.json("https://platform-api.tver.jp/service/api/" + path,
                        video_id, fatal, std::nullopt, merged,
                        frag91A_tver_headers());
    }

    // _yield_episode_ids_for_series, materialized eagerly.
    std::vector<std::string> yield_episode_ids_for_series(
        ExtractContext& ctx, const std::string& series_id) {
        auto seasons_info = ctx.json(
            "https://service-api.tver.jp/api/v1/callSeriesSeasons/" +
                series_id,
            series_id, true, std::nullopt, {}, frag91A_tver_headers());
        if (!seasons_info)
            throw ExtractorError("Unable to download JSON metadata");
        std::vector<std::string> episode_ids;
        auto season_contents =
            frag91A_trav(*seasons_info, {"result", "contents"});
        if (!season_contents) return episode_ids;
        for (const Value& season : frag91A_items(*season_contents)) {
            // lambda _, v: v['type'] == 'season'
            if (frag91A_required(season, "type").as_string() != "season" ||
                !frag91A_required(season, "type").is_string())
                continue;
            auto season_id =
                frag91A_trav_str(season, {"content", "id"});
            if (!season_id) continue;
            auto episodes_info = call_platform_api(
                ctx, "v1/callSeasonEpisodes/" + *season_id, series_id,
                true, {});
            if (!episodes_info)
                throw ExtractorError("Unable to download JSON metadata");
            auto episode_contents =
                frag91A_trav(*episodes_info, {"result", "contents"});
            if (!episode_contents) continue;
            for (const Value& episode : frag91A_items(*episode_contents)) {
                if (!frag91A_required(episode, "type").is_string() ||
                    frag91A_required(episode, "type").as_string() !=
                        "episode")
                    continue;
                if (auto episode_id =
                        frag91A_trav_str(episode, {"content", "id"}))
                    episode_ids.push_back(*episode_id);
            }
        }
        return episode_ids;
    }
};

class Frag91ATVerOlympicIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "TVerOlympic"; }
    std::string valid_url() const override {
        // Verbatim upstream pattern.
        return R"(https?://(?:www\.)?tver\.jp/olympic/milanocortina2026/(?P<type>live|video)/play/(?P<id>\w+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string video_type = groups["type"];
        std::string video_id = groups["id"];
        bool live_from_start = frag91A_param_truthy(ctx, "live_from_start");

        std::string project_id;
        std::string media_id;
        std::string live_status;
        Value olympic_data;
        // Deviation: the hardcoded upstream API keys are not
        // transcribed; the header is sent only when the matching
        // ctx.params placeholder is supplied.
        std::optional<std::string> api_key;

        if (video_type == "live") {
            project_id = "tver-olympic-live";
            api_key = frag91A_param_str(ctx, "tver_olympic_live_api_key");
            auto data = ctx.json(
                "https://olympic-data.tver.jp/api/live/" + video_id,
                video_id);
            if (!data)
                throw ExtractorError("Unable to download JSON metadata");
            auto contents = frag91A_trav(*data, {"contents", "live"});
            olympic_data =
                contents && contents->is_object() ? *contents : Value();
            auto media = frag91A_trav_str(olympic_data, {"video_id"});
            media_id = media ? *media : "";

            long long now = static_cast<long long>(std::time(nullptr));
            auto start_str =
                frag91A_trav_str(olympic_data, {"onair_start_date"});
            std::optional<long long> start_timestamp;
            if (start_str)
                start_timestamp = unified_timestamp(*start_str, true, 9);
            if (!start_timestamp)
                throw ExtractorError("Unable to extract on-air start time");
            std::optional<long long> end_timestamp;
            if (auto end_str =
                    frag91A_trav_str(olympic_data, {"onair_end_date"}))
                end_timestamp = unified_timestamp(*end_str, true, 9);
            if (!end_timestamp)
                throw ExtractorError("Unable to extract on-air end time",
                                     true);

            if (now < *start_timestamp) {
                frag91A_raise_no_formats(
                    ctx,
                    "This program is scheduled to start at " +
                        (start_str ? *start_str : std::string()) + " JST",
                    true);
                Value out = Value::object({});
                out.set("id", Value(video_id));
                out.set("live_status", Value("is_upcoming"));
                out.set("release_timestamp", Value(*start_timestamp));
                return out;
            } else if (*start_timestamp <= now && now < *end_timestamp) {
                live_status = "is_live";
                if (live_from_start) media_id += "_dvr";
            } else if (*end_timestamp <= now) {
                std::optional<long long> dvr_end_timestamp;
                if (auto dvr_str =
                        frag91A_trav_str(olympic_data, {"dvr_end_date"}))
                    dvr_end_timestamp = unified_timestamp(*dvr_str, true, 9);
                if (dvr_end_timestamp && now < *dvr_end_timestamp) {
                    live_status = "was_live";
                    media_id += "_dvr";
                } else {
                    throw ExtractorError(
                        "This program is no longer available", true);
                }
            }
        } else {
            project_id = "tver-olympic";
            api_key = frag91A_param_str(ctx, "tver_olympic_api_key");
            media_id = video_id;
            live_status = "not_live";
            auto data = ctx.json(
                "https://olympic-data.tver.jp/api/video/" + video_id,
                video_id);
            if (!data)
                throw ExtractorError("Unable to download JSON metadata");
            auto contents = frag91A_trav(*data, {"contents", "video"});
            olympic_data =
                contents && contents->is_object() ? *contents : Value();
        }

        std::map<std::string, std::string> headers = {
            {"Origin", "https://tver.jp"},
            {"Referer", "https://tver.jp/"},
        };
        if (api_key) headers["X-Streaks-Api-Key"] = *api_key;
        Value out = frag91A_extract_streaks(ctx, project_id,
                                            "ref:" + media_id, headers,
                                            live_from_start);
        auto set_clean = [&](const char* key,
                             const std::vector<std::string>& keys) {
            for (const std::string& k : keys) {
                if (auto v = frag91A_clean_filter(
                        frag91A_jget(olympic_data, k))) {
                    out.set(key, Value(*v));
                    return;
                }
            }
        };
        set_clean("title", {"title"});
        set_clean("alt_title", {"sub_title"});
        set_clean("channel", {"channel"});
        set_clean("channel_id", {"channel_id"});
        set_clean("description",
                  {"description", "description_l", "description_s"});
        if (auto start_str =
                frag91A_trav_str(olympic_data, {"onair_start_date"})) {
            if (auto ts = unified_timestamp(*start_str, true, 9))
                out.set("timestamp", Value(*ts));
        }
        for (const char* key :
             {"picture_l_url", "picture_m_url", "picture_s_url"}) {
            auto pic = frag91A_jstr(olympic_data, key);
            if (pic && url_or_none(*pic)) {
                out.set("thumbnail", Value(*url_or_none(*pic)));
                break;
            }
        }
        out.set("id", Value(video_id));
        out.set("live_status", Value(live_status));
        return out;
    }
};

// ---- tvplay.py ----

class Frag91ATVPlayIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "TVPlay"; }
    std::string valid_url() const override {
        // Python's (?x) pattern flattened verbatim (PyRegex has no
        // verbose mode).
        return R"((?:mtg:|https?://(?:www\.)?(?:tvplay(?:\.skaties)?\.lv(?:/parraides)?|(?:tv3play|play\.tv3)\.lt(?:/programos)?|tv3play(?:\.tv3)?\.ee/sisu)/(?:[^/]+/)+)(?P<id>\d+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string video_id = match_valid_url(url).first["id"];
        // Deviation: _initialize_geo_bypass (X-Forwarded-For for the
        // URL's country) is not ported.
        auto video = ctx.json(
            "http://playapi.mtgx.tv/v3/videos/" + video_id, video_id);
        if (!video)
            throw ExtractorError("Unable to download JSON metadata");
        Value title = frag91A_required(*video, "title");

        // Deviation: the HTTP 403 error-body "msg" extraction
        // collapses to a generic fetch failure (no status in the
        // fetcher).
        auto streams = ctx.json(
            "http://playapi.mtgx.tv/v3/videos/stream/" + video_id,
            video_id);
        if (!streams)
            throw ExtractorError("Unable to download JSON metadata");

        std::vector<Value> formats;
        const Value* streams_node = frag91A_jget(*streams, "streams");
        if (streams_node && streams_node->is_object()) {
            for (const auto& kv : streams_node->as_object()) {
                const std::string& format_id = kv.first;
                if (!kv.second.is_string()) continue;
                auto video_url = url_or_none(kv.second.as_string());
                if (!video_url) continue;
                auto ext = determine_ext(*video_url);
                if (ext && *ext == "f4m") {
                    ManifestOpts opts;
                    opts.f4m_id = "hds";
                    opts.fatal = false;
                    auto f4m = ctx.f4m_formats(
                        update_url_query(
                            *video_url,
                            {{"hdcore", {"3.5.0"}},
                             {"plugin", {"aasp-3.5.0.151.81"}}}),
                        video_id, opts);
                    formats.insert(formats.end(), f4m.begin(), f4m.end());
                } else if (ext && *ext == "m3u8") {
                    M3u8Opts opts;
                    opts.ext = "mp4";
                    opts.entry_protocol = "m3u8_native";
                    opts.m3u8_id = "hls";
                    opts.fatal = false;
                    auto m3u8 = ctx.m3u8_formats(*video_url, video_id, opts);
                    formats.insert(formats.end(), m3u8.begin(), m3u8.end());
                } else {
                    Value fmt = Value::object({});
                    fmt.set("format_id", Value(format_id));
                    fmt.set("quality",
                            Value(qualities_quality(
                                {"hls", "medium", "high"}, format_id)));
                    fmt.set("ext", frag91A_or_null(ext));
                    if (video_url->rfind("rtmp", 0) == 0) {
                        auto matches = findall_regex(
                            R"(^(rtmp://[^/]+/([^/]+))/(.+)$)", *video_url);
                        if (matches.empty() || matches[0].size() < 4)
                            continue;
                        fmt.set("ext", Value("flv"));
                        fmt.set("url", Value(matches[0][1]));
                        fmt.set("app", Value(matches[0][2]));
                        fmt.set("play_path", Value(matches[0][3]));
                        fmt.set("preference", Value(-1));
                    } else {
                        fmt.set("url", Value(*video_url));
                    }
                    formats.push_back(fmt);
                }
            }
        }

        const Value* geo_blocked = frag91A_jget(*video, "is_geo_blocked");
        if (formats.empty() && geo_blocked && geo_blocked->truthy()) {
            frag91A_raise_geo_restricted(
                ctx,
                "This content might not be available in your country "
                "due to copyright reasons",
                {}, true);
        }

        // TODO: webvtt in m3u8
        Value subtitles = Value::object({});
        auto sami_path = frag91A_jstr(*video, "sami_path");
        if (sami_path && !sami_path->empty()) {
            std::string lang;
            if (auto found = frag91A_rx_opt(
                    ctx, {R"(_([a-z]{2})\.xml)"}, *sami_path, "lang")) {
                lang = *found;
            } else {
                // urllib.parse.urlparse(url).netloc.rsplit('.', 1)[-1]
                std::string netloc;
                size_t scheme = url.find("://");
                if (scheme != std::string::npos) {
                    size_t begin = scheme + 3;
                    size_t end = url.find_first_of("/?#", begin);
                    netloc = url.substr(
                        begin, end == std::string::npos
                                   ? std::string::npos
                                   : end - begin);
                }
                size_t dot = netloc.rfind('.');
                lang = dot == std::string::npos
                           ? netloc
                           : netloc.substr(dot + 1);
            }
            subtitles.set(lang, Value::array({Value::object(
                                    {{"url", Value(*sami_path)}})}));
        }

        // video.get('format_position', {}) / video.get('_embedded',
        // {}).get('season', {}): absent defaults to {}, an explicit
        // null raises AttributeError in Python.
        const Value* format_position_node =
            frag91A_jget(*video, "format_position");
        Value format_position = format_position_node
                                    ? *format_position_node
                                    : Value::object({});
        if (format_position.is_null())
            throw ExtractorError("'episode'");
        const Value* embedded_node = frag91A_jget(*video, "_embedded");
        Value embedded =
            embedded_node ? *embedded_node : Value::object({});
        if (embedded.is_null()) throw ExtractorError("'season'");
        const Value* season_node_ptr = frag91A_jget(embedded, "season");
        Value season_node =
            season_node_ptr ? *season_node_ptr : Value::object({});
        if (season_node.is_null()) throw ExtractorError("'title'");

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("title", title);
        out.set("description", frag91A_dict_get(*video, "description"));
        out.set("series", frag91A_dict_get(*video, "format_title"));
        out.set("episode_number",
                frag91A_ll_or_null(int_or_none(
                    frag91A_dict_get(format_position, "episode"))));
        out.set("season", frag91A_dict_get(season_node, "title"));
        out.set("season_number",
                frag91A_ll_or_null(int_or_none(
                    frag91A_dict_get(format_position, "season"))));
        out.set("duration", frag91A_ll_or_null(int_or_none(
                                frag91A_dict_get(*video, "duration"))));
        out.set("timestamp",
                frag91A_ll_or_null(frag91A_iso(
                    frag91A_jget(*video, "created_at"))));
        // try_get(video, lambda x: x['views']['total'], int)
        std::optional<long long> view_count;
        if (auto views = frag91A_trav(*video, {"views"})) {
            if (const Value* total = frag91A_jget(*views, "total"))
                view_count = int_or_none(*total);
        }
        out.set("view_count", frag91A_ll_or_null(view_count));
        const Value* age_limit = frag91A_jget(*video, "age_limit");
        out.set("age_limit",
                frag91A_ll_or_null(
                    int_or_none(age_limit ? *age_limit : Value(0))));
        out.set("formats", frag91A_fmt_array(formats));
        out.set("subtitles", subtitles);
        return out;
    }
};

class Frag91ATVPlayHomeIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "TVPlayHome"; }
    std::string valid_url() const override {
        // Python's (?x) pattern flattened verbatim (PyRegex has no
        // verbose mode).
        return R"(https?://(?:tv3?)?play\.(?:tv3|skaties)\.(?P<country>lv|lt|ee)/(?P<live>lives/)?[^?#&]+(?:episode|programme|clip)-(?P<id>\d+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string country = groups["country"];
        bool is_live = !groups["live"].empty();
        std::string video_id = groups["id"];

        std::string api_path = is_live ? "lives/programmes" : "vods";
        auto data_url = urljoin(
            url, "/api/products/" + api_path + "/" + video_id +
                     "?platform=BROWSER&lang=" +
                     [&] {
                         std::string upper = country;
                         for (char& c : upper)
                             c = static_cast<char>(std::toupper(
                                 static_cast<unsigned char>(c)));
                         return upper;
                     }());
        if (!data_url) throw ExtractorError("Unable to extract data URL");
        auto data = ctx.json(*data_url, video_id);
        if (!data) throw ExtractorError("Unable to download JSON metadata");

        std::string video_type = is_live ? "CATCHUP" : "MOVIE";
        std::string stream_id =
            is_live ? frag91A_py_str(
                          frag91A_required(*data, "programRecordingId"))
                    : video_id;
        auto stream_url = urljoin(
            url, "/api/products/" + stream_id +
                     "/videos/playlist?videoType=" + video_type +
                     "&platform=BROWSER");
        if (!stream_url)
            throw ExtractorError("Unable to extract stream URL");
        auto stream = ctx.json(*stream_url, video_id);
        if (!stream)
            throw ExtractorError("Unable to download JSON metadata");
        // stream['sources']['HLS'][0]['src'] direct indexing.
        const Value& sources = frag91A_required(*stream, "sources");
        const Value& hls = frag91A_required(sources, "HLS");
        if (!hls.is_array() || hls.as_array().empty())
            throw ExtractorError("'HLS'");
        std::string hls_url = frag91A_py_str(
            frag91A_required(hls.as_array()[0], "src"));
        M3u8Opts opts;
        opts.ext = "mp4";
        opts.entry_protocol = "m3u8_native";
        opts.m3u8_id = "hls";
        auto pair = ctx.m3u8_formats_and_subtitles(hls_url, video_id, opts);

        // thumbnails = set(traverse_obj(data, (('galary', 'images',
        // 'artworks'), ..., ..., ('miniUrl', 'mainUrl')),
        // expected_type=url_or_none)); ordered dedup instead of
        // Python's hash-ordered set (deviation).
        std::vector<std::string> thumbnail_urls;
        std::vector<Value> level;
        for (const char* key : {"galary", "images", "artworks"}) {
            if (const Value* node = frag91A_jget(*data, key))
                level.push_back(*node);
        }
        for (int depth = 0; depth < 2; ++depth) {
            std::vector<Value> next;
            for (const Value& node : level)
                for (const Value& item : frag91A_items(node))
                    next.push_back(item);
            level = next;
        }
        for (const Value& node : level) {
            for (const char* key : {"miniUrl", "mainUrl"}) {
                auto thumb = frag91A_jstr(node, key);
                if (!thumb || !url_or_none(*thumb)) continue;
                std::string thumb_url = *url_or_none(*thumb);
                if (std::find(thumbnail_urls.begin(), thumbnail_urls.end(),
                              thumb_url) == thumbnail_urls.end())
                    thumbnail_urls.push_back(thumb_url);
            }
        }
        Value thumbnails = Value::array({});
        for (const std::string& thumb_url : thumbnail_urls) {
            thumbnails.as_array().push_back(Value::object(
                {{"url", Value(thumb_url)}, {"ext", Value("jpg")}}));
        }

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("title", resolve_title(*data));
        // traverse_obj(data, 'description', 'lead'): first helpful.
        Value description;
        if (auto desc = frag91A_trav(*data, {"description"}))
            description = *desc;
        else if (auto lead = frag91A_trav(*data, {"lead"}))
            description = *lead;
        out.set("description", description);
        out.set("duration", frag91A_ll_or_null(int_or_none(
                                frag91A_dict_get(*data, "duration"))));
        out.set("season",
                frag91A_or_null(frag91A_trav_str(
                    *data, {"season", "serial", "title"})));
        std::optional<long long> season_number;
        if (auto raw = frag91A_trav(*data, {"season", "number"}))
            season_number = int_or_none(*raw);
        out.set("season_number", frag91A_ll_or_null(season_number));
        out.set("episode", frag91A_dict_get(*data, "title"));
        out.set("episode_number",
                frag91A_ll_or_null(
                    int_or_none(frag91A_dict_get(*data, "episode"))));
        std::optional<long long> release_year;
        if (auto raw =
                frag91A_trav(*data, {"season", "serial", "year"}))
            release_year = int_or_none(*raw);
        out.set("release_year", frag91A_ll_or_null(release_year));
        out.set("thumbnails", thumbnails);
        out.set("formats", frag91A_fmt_array(pair.first));
        out.set("subtitles", pair.second);
        return out;
    }

private:
    // _resolve_title: try_get(...) or data.get('title'). The :02d
    // formatting requires real ints in Python (a string number
    // raises TypeError and falls back).
    static Value resolve_title(const Value& data) {
        auto serial_title =
            frag91A_trav(data, {"season", "serial", "title"});
        auto serial_year =
            frag91A_trav(data, {"season", "serial", "year"});
        auto season_number = frag91A_trav(data, {"season", "number"});
        const Value* episode = frag91A_jget(data, "episode");
        const Value* title = frag91A_jget(data, "title");
        auto is_int = [](const Value& v) {
            return v.is_number() &&
                   v.as_number() == std::floor(v.as_number());
        };
        if (serial_title && serial_year && season_number &&
            is_int(*season_number) && episode && is_int(*episode) &&
            title) {
            char buffer[64];
            std::snprintf(buffer, sizeof(buffer), "S%02lldE%02lld",
                          static_cast<long long>(season_number->as_number()),
                          static_cast<long long>(episode->as_number()));
            return Value(frag91A_py_str(*serial_title) + " (" +
                         frag91A_py_str(*serial_year) + ") | " + buffer +
                         ": " + frag91A_py_str(*title));
        }
        return title ? *title : Value();
    }
};

// ---- wordpress.py (embed-only; _VALID_URL = False upstream) ----

// WordpressPlaylistEmbedIE._extract_from_webpage, materialized
// eagerly. Needs a declaration in the merged group91 header.
std::vector<Value> frag91A_wordpress_playlist_extract_from_webpage(
    ExtractContext& ctx, const std::string& url,
    const std::string& webpage) {
    std::vector<Value> out;
    // class should always be "wp-playlist-script"
    auto scripts = get_elements_by_class("wp-playlist-script", webpage);
    for (size_t i = 0; i < scripts.size(); ++i) {
        auto playlist_json = parse_json_ie(scripts[i], generic_id(url),
                                           nullptr, false, "", true,
                                           ctx.warn);
        if (!playlist_json || !playlist_json->truthy()) continue;
        Value entries = Value::array({});
        auto tracks = frag91A_trav(*playlist_json, {"tracks"});
        if (tracks) {
            for (const Value& track : frag91A_items(*tracks)) {
                if (!track.is_object()) continue;
                // track['src'] direct indexing.
                const Value& src = frag91A_required(track, "src");
                if (!src.is_string()) throw ExtractorError("'src'");
                Value entry = Value::object({});
                entry.set("id", Value(generic_id(src.as_string())));
                entry.set("title", frag91A_dict_get(track, "title"));
                entry.set("url", src);
                auto thumb = frag91A_trav(track, {"thumb", "src"});
                entry.set("thumbnail", thumb ? *thumb : Value());
                auto album = frag91A_trav(track, {"meta", "album"});
                entry.set("album", album ? *album : Value());
                auto artist = frag91A_trav(track, {"meta", "artist"});
                entry.set("artist", artist ? *artist : Value());
                auto genre = frag91A_trav(track, {"meta", "genre"});
                entry.set("genre", genre ? *genre : Value());
                std::optional<double> duration;
                if (auto length =
                        frag91A_trav(track, {"meta", "length_formatted"}))
                    duration = parse_duration(*length);
                entry.set("duration", frag91A_double_or_null(duration));
                entry.set("description",
                          frag91A_dict_get(track, "description"));
                std::optional<long long> height;
                if (auto raw = frag91A_trav(
                        track, {"dimensions", "original", "height"}))
                    height = int_or_none(*raw);
                entry.set("height", frag91A_ll_or_null(height));
                std::optional<long long> width;
                if (auto raw = frag91A_trav(
                        track, {"dimensions", "original", "width"}))
                    width = int_or_none(*raw);
                entry.set("width", frag91A_ll_or_null(width));
                entries.as_array().push_back(entry);
            }
        }
        out.push_back(playlist_result(
            entries,
            generic_id(url) + "-wp-playlist-" + std::to_string(i + 1),
            std::string("Wordpress Playlist")));
    }
    return out;
}

class Frag91AWordpressPlaylistEmbedIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "WordpressPlaylistEmbed";
    }
    std::string valid_url() const override { return ""; }
    Value real_extract(const std::string&, ExtractContext&) override {
        throw ExtractorError(
            "WordpressPlaylistEmbedIE is embed-only");
    }
};

// WordpressMiniAudioPlayerEmbedIE._extract_from_webpage,
// materialized eagerly. Needs a declaration in the merged group91
// header.
std::vector<Value> frag91A_wordpress_mini_audio_player_extract_from_webpage(
    ExtractContext& ctx, const std::string& url,
    const std::string& webpage) {
    (void)url;
    std::vector<Value> out;
    // Common function for the WordPress plugin version only.
    auto mb_player_params = frag91A_rx_opt(
        ctx,
        {R"RE(function\s*initializeMiniAudioPlayer\(\){[^}]+jQuery([^;]+)\.mb_miniPlayer)RE"},
        webpage, "mb player params");
    if (!mb_player_params) return out;
    // v1.55 - 1.9.3 has "a[href*='.mp3'] ,a[href*='.m4a']"
    // v1.9.4+ has "a[href*='.mp3']" only
    std::vector<std::string> file_exts;
    for (const auto& match : findall_regex(
             R"RE(a\[href\s*\*=\s*'\.([a-zA-Z\d]+)')RE",
             *mb_player_params)) {
        if (match.size() > 1) file_exts.push_back(match[1]);
    }
    if (file_exts.empty()) return out;

    std::string ext_alternation;
    for (size_t i = 0; i < file_exts.size(); ++i) {
        if (i) ext_alternation += "|";
        ext_alternation += file_exts[i];
    }
    auto candidates = get_elements_text_and_html_by_attribute(
        "href", "(?:[^\\\"']+\\.(?:" + ext_alternation + "))", webpage, "a",
        false);

    std::vector<std::string> excluded_classes;
    for (const auto& match : findall_regex(
             R"RE(\.not\("\.([^"]+))RE", *mb_player_params)) {
        if (match.size() > 1) excluded_classes.push_back(match[1]);
    }

    for (const auto& candidate : candidates) {
        const std::string& title = candidate.first;
        Value attrs = extract_attributes(candidate.second);
        std::string class_attr;
        if (auto cls = frag91A_jstr(attrs, "class")) class_attr = *cls;
        // XXX: not tested - have not found any example of it being used
        bool excluded = false;
        for (const std::string& cls : excluded_classes) {
            if (class_attr.find(cls) != std::string::npos) excluded = true;
        }
        if (excluded) continue;
        const Value& href = frag91A_required(attrs, "href");
        if (!href.is_string()) throw ExtractorError("'href'");
        Value entry = Value::object({});
        entry.set("id", Value(generic_id(href.as_string())));
        if (!title.empty()) {
            entry.set("title", Value(title));
        } else {
            entry.set("title",
                      frag91A_or_null(generic_title(href.as_string(), "")));
        }
        entry.set("url", href);
        out.push_back(entry);
    }
    return out;
}

class Frag91AWordpressMiniAudioPlayerEmbedIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "WordpressMiniAudioPlayerEmbed";
    }
    std::string valid_url() const override { return ""; }
    Value real_extract(const std::string&, ExtractContext&) override {
        throw ExtractorError(
            "WordpressMiniAudioPlayerEmbedIE is embed-only");
    }
};

void register_frag91A_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<Frag91ATVerIE>());
    out.push_back(std::make_shared<Frag91ATVerOlympicIE>());
    out.push_back(std::make_shared<Frag91ATVPlayIE>());
    out.push_back(std::make_shared<Frag91ATVPlayHomeIE>());
    out.push_back(std::make_shared<Frag91AWordpressPlaylistEmbedIE>());
    out.push_back(
        std::make_shared<Frag91AWordpressMiniAudioPlayerEmbedIE>());
}

}  // namespace frag91A
}  // namespace ytdlp

// Site extractors, group91 fragment B: wppilot.py (2 concrete classes
// + WPPilotBaseIE base) + adobepass.py (AdobePassIE, 1 base-like class)
// + unsupported.py (KnownDRMIE / KnownPiracyIE / KnownLiabilityIE)
// = 6 classes. 5 concrete extractors are registered (WPPilot,
// WPPilotChannels, KnownDRM, KnownPiracy, KnownLiability); AdobePassIE
// has no _VALID_URL upstream (it is a base for MVPD-auth sites, and
// cls.suitable() even raises TypeError upstream) so it is implemented
// as a class + free functions but NOT registered. WPPilotBaseIE and
// UnsupportedInfoExtractor are folded into helpers. See
// extractor_base.hpp for the conventions: all network access goes
// through the injected ExtractContext fetcher (core public API only),
// fixtures live in test_frag91B.cpp / oracle_frag91B.py, and
// deviations from Python are noted at each site below.
//
// Registration order (register_frag91B_extractors, in namespace
// ytdlp::frag91B) and class list:
//    1. Frag91BWPPilotIE          (WPPilotIE, IE_NAME 'wppilot')
//    2. Frag91BWPPilotChannelsIE  (WPPilotChannelsIE,
//                                  IE_NAME 'wppilot:channels')
//    -. Frag91BAdobePassIE        (AdobePassIE, not registered)
//    3. Frag91BKnownDRMIE         (KnownDRMIE, IE_NAME 'DRM')
//    4. Frag91BKnownPiracyIE      (KnownPiracyIE, IE_NAME 'Piracy')
//    5. Frag91BKnownLiabilityIE   (KnownLiabilityIE,
//                                  IE_NAME 'Liability')
//
// This is a fragment: the parent integration renames/moves it into
// the group91 files and wires register_frag91B_extractors into the
// group register function. The four free functions exposed for tests
// (frag91B_wppilot_parse_channel, frag91B_adobepass_mvpd_resource,
// frag91B_adobepass_mso_info, frag91B_adobepass_extract_mvpd_auth)
// need declarations added to the integration header.
// Standalone compile check (from frag91B/, after building the base
// library without modifying it; build under ~, /tmp is small):
//   cmake -S ../cpp -B ../build-frag91B &&
//   cmake --build ../build-frag91B -j4 --target ytdlp_cpp
//   g++ -std=c++17 -I../cpp/src -I../cpp/tests
//       extractors_frag91B.cpp test_frag91B.cpp
//       ../build-frag91B/libytdlp_cpp.a
//       -lcrypto -o ../build-frag91B/test_frag91B &&
//   ../build-frag91B/test_frag91B
//
// Deviations in short: login/cookie/netrc machinery is not ported and
// no credentials are read or transcribed (AdobePass reads the upstream
// param names "ap_mso" / "ap_username" / "ap_password" from ctx.params
// as placeholders, the Philo getpass code comes from the ctx.params
// placeholder "adobepass_philo_code" defaulting to "PLACEHOLDER", the
// uuid4 hex from "adobepass_uuid_hex" when set and random otherwise,
// the device-registration pass_sfp response header -- which the
// fetcher cannot carry -- from "adobepass_pass_sfp" and is omitted
// when unset, like Python dropping a None header, and the wppilot
// netviapisessid cookie value from "wppilot_netviapisessid", absent
// meaning guest); the disk cache is replaced by ctx.params objects
// mutated in place ("wppilot_channel_list" for the wppilot channel
// list, "adobepass_mvpd_cache" mapping requestor_id to the
// requestor_info dict for AdobePass), so cache load/store logic,
// including the pendingLogout clear-and-retry loop, runs as upstream
// but nothing persists to disk; cookie-jar session continuity across
// the AdobePass provider login flow is not ported (the fetcher is
// stateless); HTTP-status-dependent branches collapse to generic
// fetch failures through the injected fetcher, which carries no
// status/cause (wppilot's expected_status=(200, 422) -- a 422 body is
// only seen if the fetcher returns it as content -- and AdobePass's
// session 401 branch, which is unreachable upstream anyway since
// mso_id is checked before the session request); Python
// KeyError/TypeError/AttributeError from direct indexing surface as
// ExtractorError carrying the key name or the Python message
// (AdobePassIE.real_extract likewise throws ExtractorError where
// Python raises NotImplementedError, and suitable() returns false
// where Python raises TypeError); lazy generators (wppilot channel
// entries) are materialized eagerly; _VALID_URL rewriting: wppilot
// patterns are verbatim, unsupported patterns are generated by
// joining URLS exactly like upstream except KnownDRM's
// plus\.rtl\.de(?!/podcast/) negative lookahead, which PyRegex
// cannot express and is rewritten as an equivalent alternation (see
// the URLS table); AdobePass's meta-refresh redirect regex lookahead
// is rewritten as a <meta> attribute scan, equivalent for quoted
// attributes; random.choice over wppilot stream URLs picks the first
// entry (fixtures use single-entry lists, where Python is
// deterministic too); JSON request bodies are compact where Python's
// json.dumps adds spaces; RegexNotFoundError / ExtractorError
// messages lack Python's bug-report suffix (core behaviour); the core
// m3u8 parser leaves vcodec absent (and ext='mp4') on audio-only
// renditions where Python sets 'none'/'m4a', compensated at the
// m3u8 call site; upstream
// bugs are preserved where noted (wppilot numeric-id lookup never
// matches an integer channel id, AdobePass returns None after two
// pendingLogout rounds).

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <ctime>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_net.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace frag91B {

// ---- small helpers (frag91B-prefixed) ----

const Value* frag91B_jget(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> frag91B_jstr(const Value& v,
                                        const std::string& key) {
    const Value* f = frag91B_jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python dict[key] on a missing key / non-dict raises KeyError /
// TypeError; the port throws ExtractorError carrying the key name
// (deviation: error type).
const Value& frag91B_required(const Value& v, const std::string& key) {
    const Value* f = frag91B_jget(v, key);
    if (!f) throw ExtractorError("'" + key + "'");
    return *f;
}
std::string frag91B_type_name(const Value& v) {
    return v.is_null()    ? "NoneType"
           : v.is_string() ? "str"
           : v.is_array()  ? "list"
           : v.is_bool()   ? "bool"
                           : "float";
}
// Python dict.get(key): null when absent; AttributeError on a
// non-dict surfaces as ExtractorError (deviation: error type).
Value frag91B_dict_get(const Value& v, const std::string& key) {
    if (!v.is_object())
        throw ExtractorError("'" + frag91B_type_name(v) +
                             "' object has no attribute 'get'");
    const Value* f = v.find(key);
    return f ? *f : Value();
}
// Python str(x) for the JSON scalars that reach URLs / messages.
std::string frag91B_py_str(const Value& v) {
    if (v.is_null()) return "None";
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_string()) return v.as_string();
    return v.dump();
}
bool frag91B_starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool frag91B_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string frag91B_lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string frag91B_replace_all(std::string s, const std::string& from,
                                const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
// A non-empty string ctx param (placeholder), or nullopt.
std::optional<std::string> frag91B_param_str(const ExtractContext& ctx,
                                             const std::string& key) {
    auto s = frag91B_jstr(ctx.params, key);
    if (s && !s->empty()) return s;
    return std::nullopt;
}
// ctx.params as a mutable object (cache replacement, see header).
Value& frag91B_params_object(ExtractContext& ctx) {
    if (!ctx.params.is_object()) ctx.params = Value::object({});
    return ctx.params;
}
// _search_regex / _html_search_regex first-group as string (the
// core string-group overloads only resolve named groups).
std::optional<std::string> frag91B_search_first(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::optional<std::string>& text, const std::string& name,
    const SearchOpts& opts = {}) {
    SearchOpts o = opts;
    if (!o.warn) o.warn = ctx.warn;
    auto v = search_regex(patterns, text, name, o);
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}
std::string frag91B_html_search_first(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::string& text, const std::string& name) {
    auto v = html_search_regex(
        patterns, text, name,
        SearchOpts{std::nullopt, true, false, false, ctx.warn});
    return v->as_string();
}

// Python urlencode_postdata(dict): ordered form encoding.
std::string frag91B_form_body(
    const std::vector<std::pair<std::string, std::string>>& fields) {
    std::vector<std::pair<std::string, std::vector<std::string>>> params;
    for (const auto& kv : fields) params.push_back({kv.first, {kv.second}});
    std::vector<uint8_t> bytes = urlencode_postdata(params);
    return std::string(bytes.begin(), bytes.end());
}
// Ordered dict assignment (Python dict update keeps first position).
void frag91B_ordered_set(
    std::vector<std::pair<std::string, std::string>>& fields,
    const std::string& key, const std::string& value) {
    for (auto& kv : fields) {
        if (kv.first == key) {
            kv.second = value;
            return;
        }
    }
    fields.push_back({key, value});
}

// ---- wppilot.py (WPPilotBaseIE folded into helpers) ----

// Python: WPPilotBaseIE._parse_channel.
Value frag91B_wppilot_parse_channel(const Value& chan) {
    Value thumbnails = Value::array({});
    for (const char* key : {"thumbnail", "thumbnail_mobile", "icon"}) {
        Value url = frag91B_dict_get(chan, key);
        if (url.truthy()) {
            Value thumb = Value::object({});
            thumb.set("id", Value(key));
            thumb.set("url", url);
            thumbnails.as_array().push_back(thumb);
        }
    }
    Value out = Value::object({});
    out.set("id", Value(frag91B_py_str(frag91B_required(chan, "id"))));
    out.set("title", frag91B_required(chan, "name"));
    out.set("is_live", Value(true));
    out.set("thumbnails", thumbnails);
    return out;
}

// Python: WPPilotBaseIE._get_channel_list. Returns (channel_list,
// is_cached). Deviation: the disk cache is the ctx.params placeholder
// "wppilot_channel_list", mutated on store (see header).
std::pair<Value, bool> frag91B_wppilot_channel_list(ExtractContext& ctx,
                                                    bool cache = true) {
    if (cache) {
        const Value* cached =
            frag91B_jget(ctx.params, "wppilot_channel_list");
        if (cached && cached->truthy())
            return {cached->deep_copy(), true};
    }
    auto webpage = ctx.webpage("https://pilot.wp.pl/tv/", std::nullopt);
    std::string page_data_base_url =
        frag91B_search_first(
               ctx,
               {R"(<script src="(https://wp-pilot-gatsby\.wpcdn\.pl/v[\d.-]+/desktop))"},
               webpage, "gatsby build version")
            .value_or("") +
        "/page-data";
    auto page_data = ctx.json(page_data_base_url + "/tv/page-data.json",
                              std::nullopt);
    Value hashes = frag91B_required(*page_data, "staticQueryHashes");
    if (!hashes.is_array())
        throw ExtractorError("'" + frag91B_type_name(hashes) +
                             "' object is not iterable");
    for (const Value& qhash : hashes.as_array()) {
        auto qhash_content = ctx.json(
            page_data_base_url + "/sq/d/" + frag91B_py_str(qhash) + ".json",
            std::nullopt);
        // try_get(content, lambda x: x['data']['allChannels']['nodes'])
        const Value* channel_list = nullptr;
        if (const Value* data = frag91B_jget(*qhash_content, "data"))
            if (const Value* all = frag91B_jget(*data, "allChannels"))
                channel_list = frag91B_jget(*all, "nodes");
        if (!channel_list || channel_list->is_null()) continue;
        Value stored = channel_list->deep_copy();
        frag91B_params_object(ctx).set("wppilot_channel_list",
                                       stored.deep_copy());
        return {stored, false};
    }
    throw ExtractorError("Unable to find the channel list");
}

// Python: WPPilotIE._get_channel.
Value frag91B_wppilot_get_channel(ExtractContext& ctx,
                                  const std::string& id_or_slug) {
    bool numeric = !id_or_slug.empty() &&
                   std::all_of(id_or_slug.begin(), id_or_slug.end(),
                               [](unsigned char c) { return std::isdigit(c); });
    const char* key = numeric ? "id" : "slug";
    for (int attempt = 0; attempt < 2; ++attempt) {
        auto [video_list, is_cached] =
            frag91B_wppilot_channel_list(ctx, attempt == 0);
        if (!video_list.is_array())
            throw ExtractorError("'" + frag91B_type_name(video_list) +
                                 "' object is not iterable");
        for (const Value& video : video_list.as_array()) {
            // Python video.get(key) == id_or_slug: an integer channel
            // id never equals the string id (upstream bug, preserved).
            if (frag91B_dict_get(video, key) == Value(id_or_slug))
                return frag91B_wppilot_parse_channel(video);
        }
        if (!is_cached) break;
        // if cached channel not found, download and retry
    }
    throw ExtractorError("Channel not found");
}

class Frag91BWPPilotIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "WPPilot"; }
    std::string valid_url() const override {
        return R"((?:https?://pilot\.wp\.pl/tv/?#|wppilot:)(?P<id>[a-z\d-]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        Value channel = frag91B_wppilot_get_channel(ctx, video_id);
        video_id = frag91B_jstr(channel, "id").value_or("");

        // Deviation: cookie jar is not ported; the netviapisessid
        // cookie value is the ctx.params placeholder
        // "wppilot_netviapisessid" (absent = no cookie = guest;
        // cookies starting with "g:" are assigned to guests).
        auto cookie = frag91B_jstr(ctx.params, "wppilot_netviapisessid");
        bool is_authorized =
            cookie && !frag91B_starts_with(*cookie, "g:");

        // Deviation: expected_status=(200, 422) collapses to generic
        // fetch failure / returned content (no status in the fetcher).
        auto video = ctx.json(
            (is_authorized ? "https://pilot.wp.pl/api/v1/channel/"
                           : "https://pilot.wp.pl/api/v1/guest/channel/") +
                video_id,
            video_id, true, std::nullopt, {{"device_type", "web"}},
            {{"Content-Type", "application/json; charset=UTF-8"},
             {"Referer", "https://pilot.wp.pl/tv/"}});

        // try_get(video, lambda x: x['_meta']['error']['info']
        //         ['stream_token'])
        const Value* stream_token = nullptr;
        if (const Value* meta = frag91B_jget(*video, "_meta"))
            if (const Value* error = frag91B_jget(*meta, "error"))
                if (const Value* info = frag91B_jget(*error, "info"))
                    stream_token = frag91B_jget(*info, "stream_token");
        if (stream_token && stream_token->truthy()) {
            Value close_body = Value::object({});
            close_body.set("channelId", Value(video_id));
            close_body.set("t", *stream_token);
            auto close = download_json(
                ctx.fetch, "https://pilot.wp.pl/api/v1/channels/close",
                video_id, std::nullopt, true, close_body.dump(),
                {{"Content-Type", "application/json; charset=UTF-8"},
                 {"Referer", "https://pilot.wp.pl/tv/"}},
                {}, nullptr, ctx.warn);
            const Value* status = nullptr;
            if (const Value* data = frag91B_jget(*close, "data"))
                status = frag91B_jget(*data, "status");
            if (status && *status == Value("ok"))
                return url_result(url, std::string("WPPilot"));
        }

        Value formats = Value::array({});
        Value streams = frag91B_required(
            frag91B_required(frag91B_required(*video, "data"),
                             "stream_channel"),
            "streams");
        if (!streams.is_array())
            throw ExtractorError("'" + frag91B_type_name(streams) +
                                 "' object is not iterable");
        for (const Value& fmt : streams.as_array()) {
            // live DASH does not work for now (upstream comment)
            if (frag91B_dict_get(fmt, "type") == Value("hls@live:abr")) {
                // Deviation: random.choice picks the first entry.
                Value urls = frag91B_required(fmt, "url");
                std::string stream_url;
                if (urls.is_array() && !urls.as_array().empty())
                    stream_url = frag91B_py_str(urls.as_array()[0]);
                else if (urls.is_string() && !urls.as_string().empty())
                    stream_url = urls.as_string().substr(0, 1);
                else
                    throw ExtractorError(
                        "Cannot choose from an empty sequence");
                M3u8Opts opts;
                opts.live = true;
                for (Value& format :
                     ctx.m3u8_formats(stream_url, video_id, opts)) {
                    // Core m3u8 leaves vcodec absent on audio-only
                    // renditions; Python sets 'none'.
                    if (!frag91B_jget(format, "vcodec") &&
                        (frag91B_jget(format, "acodec") ||
                         frag91B_starts_with(
                             frag91B_jstr(format, "format_id").value_or(""),
                             "audio-"))) {
                        format.set("vcodec", Value("none"));
                        // Core also leaves ext='mp4' on such
                        // renditions; Python sets 'm4a'.
                        if (frag91B_jstr(format, "ext").value_or("") ==
                            "mp4")
                            format.set("ext", Value("m4a"));
                    }
                    formats.as_array().push_back(format);
                }
            }
        }
        channel.set("formats", formats);
        return channel;
    }
};

class Frag91BWPPilotChannelsIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "WPPilotChannels"; }
    std::string valid_url() const override {
        return R"((?:https?://pilot\.wp\.pl/(?:tv/?)?(?:\?[^#]*)?#?|wppilot:)$)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        (void)url;
        // Python _entries is a lazy generator; materialized eagerly.
        auto [channel_list, is_cached] = frag91B_wppilot_channel_list(ctx);
        (void)is_cached;
        if (!channel_list.is_array())
            throw ExtractorError("'" + frag91B_type_name(channel_list) +
                                 "' object is not iterable");
        Value entries = Value::array({});
        for (const Value& chan : channel_list.as_array()) {
            Value entry = frag91B_wppilot_parse_channel(chan);
            entry.set("_type", Value("url_transparent"));
            entry.set("url", Value("wppilot:" + frag91B_py_str(
                                                    frag91B_required(chan,
                                                                     "id"))));
            entry.set("ie_key", Value("WPPilot"));
            entries.as_array().push_back(entry);
        }
        return playlist_result(entries, std::string("wppilot"),
                               std::string("WP Pilot"));
    }
};

// ---- adobepass.py (AdobePassIE) ----

struct Frag91BMsoInfo {
    const char* id;
    const char* name;
    const char* username_field;
    const char* password_field;
    const char* login_hostname;
};

// Python: MSO_INFO (435 entries, generated from upstream; field names
// only, no credentials).
static const Frag91BMsoInfo kFrag91BMsoInfo[] = {
    {"DTV", "DIRECTV", "username", "password", nullptr},
    {"ATT", "AT&T U-verse", "userid", "password", nullptr},
    {"ATTOTT", "DIRECTV NOW", "email", "loginpassword", nullptr},
    {"RCN", "RCN", "username", "password", nullptr},
    {"Rogers", "Rogers", "UserName", "UserPassword", nullptr},
    {"Comcast_SSO", "Comcast XFINITY", "user", "passwd", "login.xfinity.com"},
    {"TWC", "Time Warner Cable | Spectrum", "Ecom_User_ID", "Ecom_Password", nullptr},
    {"Brighthouse", "Bright House Networks | Spectrum", "j_username", "j_password", nullptr},
    {"Charter_Direct", "Charter Spectrum", "IDToken1", "IDToken2", nullptr},
    {"Spectrum", "Spectrum", "IDToken1", "IDToken2", nullptr},
    {"Philo", "Philo", "ident", nullptr, nullptr},
    {"Verizon", "Verizon FiOS", "IDToken1", "IDToken2", "ssoauth.verizon.com"},
    {"Fubo", "Fubo", "username", "password", nullptr},
    {"Cablevision", "Optimum/Cablevision", "j_username", "j_password", nullptr},
    {"thr030", "3 Rivers Communications", nullptr, nullptr, nullptr},
    {"com140", "Access Montana", nullptr, nullptr, nullptr},
    {"acecommunications", "AcenTek", nullptr, nullptr, nullptr},
    {"acm010", "Acme Communications", nullptr, nullptr, nullptr},
    {"ada020", "Adams Cable Service", nullptr, nullptr, nullptr},
    {"alb020", "Albany Mutual Telephone", nullptr, nullptr, nullptr},
    {"algona", "Algona Municipal Utilities", nullptr, nullptr, nullptr},
    {"allwest", "All West Communications", nullptr, nullptr, nullptr},
    {"all025", "Allen's Communications", nullptr, nullptr, nullptr},
    {"spl010", "Alliance Communications", nullptr, nullptr, nullptr},
    {"all070", "ALLO Communications", nullptr, nullptr, nullptr},
    {"alpine", "Alpine Communications", nullptr, nullptr, nullptr},
    {"hun015", "American Broadband", nullptr, nullptr, nullptr},
    {"nwc010", "American Broadband Missouri", nullptr, nullptr, nullptr},
    {"com130-02", "American Community Networks", nullptr, nullptr, nullptr},
    {"com130-01", "American Warrior Networks", nullptr, nullptr, nullptr},
    {"tom020", "Amherst Telephone/Tomorrow Valley", nullptr, nullptr, nullptr},
    {"tvc020", "Andycable", nullptr, nullptr, nullptr},
    {"arkwest", "Arkwest Communications", nullptr, nullptr, nullptr},
    {"art030", "Arthur Mutual Telephone Company", nullptr, nullptr, nullptr},
    {"arvig", "Arvig", nullptr, nullptr, nullptr},
    {"nttcash010", "Ashland Home Net", nullptr, nullptr, nullptr},
    {"astound", "Astound (now Wave)", nullptr, nullptr, nullptr},
    {"dix030", "ATC Broadband", nullptr, nullptr, nullptr},
    {"ara010", "ATC Communications", nullptr, nullptr, nullptr},
    {"she030-02", "Ayersville Communications", nullptr, nullptr, nullptr},
    {"baldwin", "Baldwin Lightstream", nullptr, nullptr, nullptr},
    {"bal040", "Ballard TV", nullptr, nullptr, nullptr},
    {"cit025", "Bardstown Cable TV", nullptr, nullptr, nullptr},
    {"bay030", "Bay Country Communications", nullptr, nullptr, nullptr},
    {"tel095", "Beaver Creek Cooperative Telephone", nullptr, nullptr, nullptr},
    {"bea020", "Beaver Valley Cable", nullptr, nullptr, nullptr},
    {"bee010", "Bee Line Cable", nullptr, nullptr, nullptr},
    {"wir030", "Beehive Broadband", nullptr, nullptr, nullptr},
    {"bra020", "BELD", nullptr, nullptr, nullptr},
    {"bel020", "Bellevue Municipal Cable", nullptr, nullptr, nullptr},
    {"vol040-01", "Ben Lomand Connect / BLTV", nullptr, nullptr, nullptr},
    {"bev010", "BEVCOMM", nullptr, nullptr, nullptr},
    {"big020", "Big Sandy Broadband", nullptr, nullptr, nullptr},
    {"ble020", "Bledsoe Telephone Cooperative", nullptr, nullptr, nullptr},
    {"bvt010", "Blue Valley Tele-Communications", nullptr, nullptr, nullptr},
    {"bra050", "Brandenburg Telephone Co.", nullptr, nullptr, nullptr},
    {"bte010", "Bristol Tennessee Essential Services", nullptr, nullptr, nullptr},
    {"annearundel", "Broadstripe", nullptr, nullptr, nullptr},
    {"btc010", "BTC Communications", nullptr, nullptr, nullptr},
    {"btc040", "BTC Vision - Nahunta", nullptr, nullptr, nullptr},
    {"bul010", "Bulloch Telephone Cooperative", nullptr, nullptr, nullptr},
    {"but010", "Butler-Bremer Communications", nullptr, nullptr, nullptr},
    {"tel160-csp", "C Spire SNAP", nullptr, nullptr, nullptr},
    {"csicable", "Cable Services Inc.", nullptr, nullptr, nullptr},
    {"cableamerica", "CableAmerica", nullptr, nullptr, nullptr},
    {"cab038", "CableSouth Media 3", nullptr, nullptr, nullptr},
    {"weh010-camtel", "Cam-Tel Company", nullptr, nullptr, nullptr},
    {"car030", "Cameron Communications", nullptr, nullptr, nullptr},
    {"canbytel", "Canby Telcom", nullptr, nullptr, nullptr},
    {"crt020", "CapRock Tv", nullptr, nullptr, nullptr},
    {"car050", "Carnegie Cable", nullptr, nullptr, nullptr},
    {"cas", "CAS Cable", nullptr, nullptr, nullptr},
    {"casscomm", "CASSCOMM", nullptr, nullptr, nullptr},
    {"mid180-02", "Catalina Broadband Solutions", nullptr, nullptr, nullptr},
    {"cccomm", "CC Communications", nullptr, nullptr, nullptr},
    {"nttccde010", "CDE Lightband", nullptr, nullptr, nullptr},
    {"cfunet", "Cedar Falls Utilities", nullptr, nullptr, nullptr},
    {"dem010-01", "Celect-Bloomer Telephone Area", nullptr, nullptr, nullptr},
    {"dem010-02", "Celect-Bruce Telephone Area", nullptr, nullptr, nullptr},
    {"dem010-03", "Celect-Citizens Connected Area", nullptr, nullptr, nullptr},
    {"dem010-04", "Celect-Elmwood/Spring Valley Area", nullptr, nullptr, nullptr},
    {"dem010-06", "Celect-Mosaic Telecom", nullptr, nullptr, nullptr},
    {"dem010-05", "Celect-West WI Telephone Area", nullptr, nullptr, nullptr},
    {"net010-02", "Cellcom/Nsight Telservices", nullptr, nullptr, nullptr},
    {"cen100", "CentraCom", nullptr, nullptr, nullptr},
    {"nttccst010", "Central Scott / CSTV", nullptr, nullptr, nullptr},
    {"cha035", "Chaparral CableVision", nullptr, nullptr, nullptr},
    {"cha050", "Chariton Valley Communication Corporation, Inc.", nullptr, nullptr, nullptr},
    {"cha060", "Chatmoss Cablevision", nullptr, nullptr, nullptr},
    {"nttcche010", "Cherokee Communications", nullptr, nullptr, nullptr},
    {"che050", "Chesapeake Bay Communications", nullptr, nullptr, nullptr},
    {"cimtel", "Cim-Tel Cable, LLC.", nullptr, nullptr, nullptr},
    {"cit180", "Citizens Cablevision - Floyd, VA", nullptr, nullptr, nullptr},
    {"cit210", "Citizens Cablevision, Inc.", nullptr, nullptr, nullptr},
    {"cit040", "Citizens Fiber", nullptr, nullptr, nullptr},
    {"cit250", "Citizens Mutual", nullptr, nullptr, nullptr},
    {"war040", "Citizens Telephone Corporation", nullptr, nullptr, nullptr},
    {"wat025", "City Of Monroe", nullptr, nullptr, nullptr},
    {"wadsworth", "CityLink", nullptr, nullptr, nullptr},
    {"nor100", "CL Tel", nullptr, nullptr, nullptr},
    {"cla010", "Clarence Telephone and Cedar Communications", nullptr, nullptr, nullptr},
    {"ser060", "Clear Choice Communications", nullptr, nullptr, nullptr},
    {"tac020", "Click! Cable TV", nullptr, nullptr, nullptr},
    {"war020", "CLICK1.NET", nullptr, nullptr, nullptr},
    {"cml010", "CML Telephone Cooperative Association", nullptr, nullptr, nullptr},
    {"cns", "CNS", nullptr, nullptr, nullptr},
    {"com160", "Co-Mo Connect", nullptr, nullptr, nullptr},
    {"coa020", "Coast Communications", nullptr, nullptr, nullptr},
    {"coa030", "Coaxial Cable TV", nullptr, nullptr, nullptr},
    {"mid055", "Cobalt TV (Mid-State Community TV)", nullptr, nullptr, nullptr},
    {"col070", "Columbia Power & Water Systems", nullptr, nullptr, nullptr},
    {"col080", "Columbus Telephone", nullptr, nullptr, nullptr},
    {"nor105", "Communications 1 Cablevision, Inc.", nullptr, nullptr, nullptr},
    {"com150", "Community Cable & Broadband", nullptr, nullptr, nullptr},
    {"com020", "Community Communications Company", nullptr, nullptr, nullptr},
    {"coy010", "commZoom", nullptr, nullptr, nullptr},
    {"com025", "Complete Communication Services", nullptr, nullptr, nullptr},
    {"cat020", "Comporium", nullptr, nullptr, nullptr},
    {"com071", "ComSouth Telesys", nullptr, nullptr, nullptr},
    {"consolidatedcable", "Consolidated", nullptr, nullptr, nullptr},
    {"conwaycorp", "Conway Corporation", nullptr, nullptr, nullptr},
    {"coo050", "Coon Valley Telecommunications Inc", nullptr, nullptr, nullptr},
    {"coo080", "Cooperative Telephone Company", nullptr, nullptr, nullptr},
    {"cpt010", "CP-TEL", nullptr, nullptr, nullptr},
    {"cra010", "Craw-Kan Telephone", nullptr, nullptr, nullptr},
    {"crestview", "Crestview Cable Communications", nullptr, nullptr, nullptr},
    {"cross", "Cross TV", nullptr, nullptr, nullptr},
    {"cro030", "Crosslake Communications", nullptr, nullptr, nullptr},
    {"ctc040", "CTC - Brainerd MN", nullptr, nullptr, nullptr},
    {"phe030", "CTV-Beam - East Alabama", nullptr, nullptr, nullptr},
    {"cun010", "Cunningham Telephone & Cable", nullptr, nullptr, nullptr},
    {"dpc010", "D & P Communications", nullptr, nullptr, nullptr},
    {"dak030", "Dakota Central Telecommunications", nullptr, nullptr, nullptr},
    {"nttcdel010", "Delcambre Telephone LLC", nullptr, nullptr, nullptr},
    {"tel160-del", "Delta Telephone Company", nullptr, nullptr, nullptr},
    {"sal040", "DiamondNet", nullptr, nullptr, nullptr},
    {"ind060-dc", "Direct Communications", nullptr, nullptr, nullptr},
    {"doy010", "Doylestown Cable TV", nullptr, nullptr, nullptr},
    {"dic010", "DRN", nullptr, nullptr, nullptr},
    {"dtc020", "DTC", nullptr, nullptr, nullptr},
    {"dtc010", "DTC Cable (Delhi)", nullptr, nullptr, nullptr},
    {"dum010", "Dumont Telephone Company", nullptr, nullptr, nullptr},
    {"dun010", "Dunkerton Telephone Cooperative", nullptr, nullptr, nullptr},
    {"cci010", "Duo County Telecom", nullptr, nullptr, nullptr},
    {"eagle", "Eagle Communications", nullptr, nullptr, nullptr},
    {"weh010-east", "East Arkansas Cable TV", nullptr, nullptr, nullptr},
    {"eatel", "EATEL Video, LLC", nullptr, nullptr, nullptr},
    {"ell010", "ECTA", nullptr, nullptr, nullptr},
    {"emerytelcom", "Emery Telcom Video LLC", nullptr, nullptr, nullptr},
    {"nor200", "Empire Access", nullptr, nullptr, nullptr},
    {"endeavor", "Endeavor Communications", nullptr, nullptr, nullptr},
    {"sun045", "Enhanced Telecommunications Corporation", nullptr, nullptr, nullptr},
    {"mid030", "enTouch", nullptr, nullptr, nullptr},
    {"epb020", "EPB Smartnet", nullptr, nullptr, nullptr},
    {"jea010", "EPlus Broadband", nullptr, nullptr, nullptr},
    {"com065", "ETC", nullptr, nullptr, nullptr},
    {"ete010", "Etex Communications", nullptr, nullptr, nullptr},
    {"fbc-tele", "F&B Communications", nullptr, nullptr, nullptr},
    {"fal010", "Falcon Broadband", nullptr, nullptr, nullptr},
    {"fam010", "FamilyView CableVision", nullptr, nullptr, nullptr},
    {"far020", "Farmers Mutual Telephone Company", nullptr, nullptr, nullptr},
    {"fay010", "Fayetteville Public Utilities", nullptr, nullptr, nullptr},
    {"sal060", "fibrant", nullptr, nullptr, nullptr},
    {"fid010", "Fidelity Communications", nullptr, nullptr, nullptr},
    {"for030", "FJ Communications", nullptr, nullptr, nullptr},
    {"fli020", "Flint River Communications", nullptr, nullptr, nullptr},
    {"far030", "FMT - Jesup", nullptr, nullptr, nullptr},
    {"foo010", "Foothills Communications", nullptr, nullptr, nullptr},
    {"for080", "Forsyth CableNet", nullptr, nullptr, nullptr},
    {"fbcomm", "Frankfort Plant Board", nullptr, nullptr, nullptr},
    {"tel160-fra", "Franklin Telephone Company", nullptr, nullptr, nullptr},
    {"nttcftc010", "FTC", nullptr, nullptr, nullptr},
    {"fullchannel", "Full Channel, Inc.", nullptr, nullptr, nullptr},
    {"gar040", "Gardonville Cooperative Telephone Association", nullptr, nullptr, nullptr},
    {"gbt010", "GBT Communications, Inc.", nullptr, nullptr, nullptr},
    {"tec010", "Genuine Telecom", nullptr, nullptr, nullptr},
    {"clr010", "Giant Communications", nullptr, nullptr, nullptr},
    {"gla010", "Glasgow EPB", nullptr, nullptr, nullptr},
    {"gle010", "Glenwood Telecommunications", nullptr, nullptr, nullptr},
    {"gra060", "GLW Broadband Inc.", nullptr, nullptr, nullptr},
    {"goldenwest", "Golden West Cablevision", nullptr, nullptr, nullptr},
    {"vis030", "Grantsburg Telcom", nullptr, nullptr, nullptr},
    {"gpcom", "Great Plains Communications", nullptr, nullptr, nullptr},
    {"gri010", "Gridley Cable Inc", nullptr, nullptr, nullptr},
    {"hbc010", "H&B Cable Services", nullptr, nullptr, nullptr},
    {"hae010", "Haefele TV Inc.", nullptr, nullptr, nullptr},
    {"htc010", "Halstad Telephone Company", nullptr, nullptr, nullptr},
    {"har005", "Harlan Municipal Utilities", nullptr, nullptr, nullptr},
    {"har020", "Hart Communications", nullptr, nullptr, nullptr},
    {"ced010", "Hartelco TV", nullptr, nullptr, nullptr},
    {"hea040", "Heart of Iowa Communications Cooperative", nullptr, nullptr, nullptr},
    {"htc020", "Hickory Telephone Company", nullptr, nullptr, nullptr},
    {"nttchig010", "Highland Communication Services", nullptr, nullptr, nullptr},
    {"hig030", "Highland Media", nullptr, nullptr, nullptr},
    {"spc010", "Hilliary Communications", nullptr, nullptr, nullptr},
    {"hin020", "Hinton CATV Co.", nullptr, nullptr, nullptr},
    {"hometel", "HomeTel Entertainment, Inc.", nullptr, nullptr, nullptr},
    {"hoodcanal", "Hood Canal Communications", nullptr, nullptr, nullptr},
    {"weh010-hope", "Hope - Prescott Cable TV", nullptr, nullptr, nullptr},
    {"horizoncable", "Horizon Cable TV, Inc.", nullptr, nullptr, nullptr},
    {"hor040", "Horizon Chillicothe Telephone", nullptr, nullptr, nullptr},
    {"htc030", "HTC Communications Co. - IL", nullptr, nullptr, nullptr},
    {"htccomm", "HTC Communications, Inc. - IA", nullptr, nullptr, nullptr},
    {"wal005", "Huxley Communications", nullptr, nullptr, nullptr},
    {"imon", "ImOn Communications", nullptr, nullptr, nullptr},
    {"ind040", "Independence Telecommunications", nullptr, nullptr, nullptr},
    {"rrc010", "Inland Networks", nullptr, nullptr, nullptr},
    {"stc020", "Innovative Cable TV St Croix", nullptr, nullptr, nullptr},
    {"car100", "Innovative Cable TV St Thomas-St John", nullptr, nullptr, nullptr},
    {"icc010", "Inside Connect Cable", nullptr, nullptr, nullptr},
    {"int100", "Integra Telecom", nullptr, nullptr, nullptr},
    {"int050", "Interstate Telecommunications Coop", nullptr, nullptr, nullptr},
    {"irv010", "Irvine Cable", nullptr, nullptr, nullptr},
    {"k2c010", "K2 Communications", nullptr, nullptr, nullptr},
    {"kal010", "Kalida Telephone Company, Inc.", nullptr, nullptr, nullptr},
    {"kal030", "Kalona Cooperative Telephone Company", nullptr, nullptr, nullptr},
    {"kmt010", "KMTelecom", nullptr, nullptr, nullptr},
    {"kpu010", "KPU Telecommunications", nullptr, nullptr, nullptr},
    {"kuh010", "Kuhn Communications, Inc.", nullptr, nullptr, nullptr},
    {"lak130", "Lakeland Communications", nullptr, nullptr, nullptr},
    {"lan010", "Langco", nullptr, nullptr, nullptr},
    {"lau020", "Laurel Highland Total Communications, Inc.", nullptr, nullptr, nullptr},
    {"leh010", "Lehigh Valley Cooperative Telephone", nullptr, nullptr, nullptr},
    {"bra010", "Limestone Cable/Bracken Cable", nullptr, nullptr, nullptr},
    {"loc020", "LISCO", nullptr, nullptr, nullptr},
    {"lit020", "Litestream", nullptr, nullptr, nullptr},
    {"tel140", "LivCom", nullptr, nullptr, nullptr},
    {"loc010", "LocalTel Communications", nullptr, nullptr, nullptr},
    {"weh010-longview", "Longview - Kilgore Cable TV", nullptr, nullptr, nullptr},
    {"lon030", "Lonsdale Video Ventures, LLC", nullptr, nullptr, nullptr},
    {"lns010", "Lost Nation-Elwood Telephone Co.", nullptr, nullptr, nullptr},
    {"nttclpc010", "LPC Connect", nullptr, nullptr, nullptr},
    {"lumos", "Lumos Networks", nullptr, nullptr, nullptr},
    {"madison", "Madison Communications", nullptr, nullptr, nullptr},
    {"mad030", "Madison County Cable Inc.", nullptr, nullptr, nullptr},
    {"nttcmah010", "Mahaska Communication Group", nullptr, nullptr, nullptr},
    {"mar010", "Marne & Elk Horn Telephone Company", nullptr, nullptr, nullptr},
    {"mcc040", "McClure Telephone Co.", nullptr, nullptr, nullptr},
    {"mctv", "MCTV", nullptr, nullptr, nullptr},
    {"merrimac", "Merrimac Communications Ltd.", nullptr, nullptr, nullptr},
    {"metronet", "Metronet", nullptr, nullptr, nullptr},
    {"mhtc", "MHTC", nullptr, nullptr, nullptr},
    {"midhudson", "Mid-Hudson Cable", nullptr, nullptr, nullptr},
    {"midrivers", "Mid-Rivers Communications", nullptr, nullptr, nullptr},
    {"mid045", "Midstate Communications", nullptr, nullptr, nullptr},
    {"mil080", "Milford Communications", nullptr, nullptr, nullptr},
    {"min030", "MINET", nullptr, nullptr, nullptr},
    {"nttcmin010", "Minford TV", nullptr, nullptr, nullptr},
    {"san040-02", "Mitchell Telecom", nullptr, nullptr, nullptr},
    {"mlg010", "MLGC", nullptr, nullptr, nullptr},
    {"mon060", "Mon-Cre TVE", nullptr, nullptr, nullptr},
    {"mou110", "Mountain Telephone", nullptr, nullptr, nullptr},
    {"mou050", "Mountain Village Cable", nullptr, nullptr, nullptr},
    {"mtacomm", "MTA Communications, LLC", nullptr, nullptr, nullptr},
    {"mtc010", "MTC Cable", nullptr, nullptr, nullptr},
    {"med040", "MTC Technologies", nullptr, nullptr, nullptr},
    {"man060", "MTCC", nullptr, nullptr, nullptr},
    {"mtc030", "MTCO Communications", nullptr, nullptr, nullptr},
    {"mul050", "Mulberry Telecommunications", nullptr, nullptr, nullptr},
    {"mur010", "Murray Electric System", nullptr, nullptr, nullptr},
    {"musfiber", "MUS FiberNET", nullptr, nullptr, nullptr},
    {"mpw", "Muscatine Power & Water", nullptr, nullptr, nullptr},
    {"nttcsli010", "myEVTV.com", nullptr, nullptr, nullptr},
    {"nor115", "NCC", nullptr, nullptr, nullptr},
    {"nor260", "NDTC", nullptr, nullptr, nullptr},
    {"nctc", "Nebraska Central Telecom, Inc.", nullptr, nullptr, nullptr},
    {"nel020", "Nelsonville TV Cable", nullptr, nullptr, nullptr},
    {"nem010", "Nemont", nullptr, nullptr, nullptr},
    {"new075", "New Hope Telephone Cooperative", nullptr, nullptr, nullptr},
    {"nor240", "NICP", nullptr, nullptr, nullptr},
    {"cic010", "NineStar Connect", nullptr, nullptr, nullptr},
    {"nktelco", "NKTelco", nullptr, nullptr, nullptr},
    {"nortex", "Nortex Communications", nullptr, nullptr, nullptr},
    {"nor140", "North Central Telephone Cooperative", nullptr, nullptr, nullptr},
    {"nor030", "Northland Communications", nullptr, nullptr, nullptr},
    {"nor075", "Northwest Communications", nullptr, nullptr, nullptr},
    {"nor125", "Norwood Light Broadband", nullptr, nullptr, nullptr},
    {"net010", "Nsight Telservices", nullptr, nullptr, nullptr},
    {"dur010", "Ntec", nullptr, nullptr, nullptr},
    {"nts010", "NTS Communications", nullptr, nullptr, nullptr},
    {"new045", "NU-Telecom", nullptr, nullptr, nullptr},
    {"nulink", "NuLink", nullptr, nullptr, nullptr},
    {"jam030", "NVC", nullptr, nullptr, nullptr},
    {"far035", "OmniTel Communications", nullptr, nullptr, nullptr},
    {"onesource", "OneSource Communications", nullptr, nullptr, nullptr},
    {"cit230", "Opelika Power Services", nullptr, nullptr, nullptr},
    {"daltonutilities", "OptiLink", nullptr, nullptr, nullptr},
    {"mid140", "OPTURA", nullptr, nullptr, nullptr},
    {"ote010", "OTEC Communication Company", nullptr, nullptr, nullptr},
    {"cci020", "Packerland Broadband", nullptr, nullptr, nullptr},
    {"pan010", "Panora Telco/Guthrie Center Communications", nullptr, nullptr, nullptr},
    {"otter", "Park Region Telephone & Otter Tail Telcom", nullptr, nullptr, nullptr},
    {"mid050", "Partner Communications Cooperative", nullptr, nullptr, nullptr},
    {"fib010", "Pathway", nullptr, nullptr, nullptr},
    {"paulbunyan", "Paul Bunyan Communications", nullptr, nullptr, nullptr},
    {"pem020", "Pembroke Telephone Company", nullptr, nullptr, nullptr},
    {"mck010", "Peoples Rural Telephone Cooperative", nullptr, nullptr, nullptr},
    {"pul010", "PES Energize", nullptr, nullptr, nullptr},
    {"phi010", "Philippi Communications System", nullptr, nullptr, nullptr},
    {"phonoscope", "Phonoscope Cable", nullptr, nullptr, nullptr},
    {"pin070", "Pine Belt Communications, Inc.", nullptr, nullptr, nullptr},
    {"weh010-pine", "Pine Bluff Cable TV", nullptr, nullptr, nullptr},
    {"pin060", "Pineland Telephone Cooperative", nullptr, nullptr, nullptr},
    {"cam010", "Pinpoint Communications", nullptr, nullptr, nullptr},
    {"pio060", "Pioneer Broadband", nullptr, nullptr, nullptr},
    {"pioncomm", "Pioneer Communications", nullptr, nullptr, nullptr},
    {"pioneer", "Pioneer DTV", nullptr, nullptr, nullptr},
    {"pla020", "Plant TiftNet, Inc.", nullptr, nullptr, nullptr},
    {"par010", "PLWC", nullptr, nullptr, nullptr},
    {"pro035", "PMT", nullptr, nullptr, nullptr},
    {"vik011", "Polar Cablevision", nullptr, nullptr, nullptr},
    {"pottawatomie", "Pottawatomie Telephone Co.", nullptr, nullptr, nullptr},
    {"premiercomm", "Premier Communications", nullptr, nullptr, nullptr},
    {"psc010", "PSC", nullptr, nullptr, nullptr},
    {"pan020", "PTCI", nullptr, nullptr, nullptr},
    {"qco010", "QCOL", nullptr, nullptr, nullptr},
    {"qua010", "Quality Cablevision", nullptr, nullptr, nullptr},
    {"rad010", "Radcliffe Telephone Company", nullptr, nullptr, nullptr},
    {"car040", "Rainbow Communications", nullptr, nullptr, nullptr},
    {"rai030", "Rainier Connect", nullptr, nullptr, nullptr},
    {"ral010", "Ralls Technologies", nullptr, nullptr, nullptr},
    {"rct010", "RC Technologies", nullptr, nullptr, nullptr},
    {"red040", "Red River Communications", nullptr, nullptr, nullptr},
    {"ree010", "Reedsburg Utility Commission", nullptr, nullptr, nullptr},
    {"mol010", "Reliance Connects- Oregon", nullptr, nullptr, nullptr},
    {"res020", "Reserve Telecommunications", nullptr, nullptr, nullptr},
    {"weh010-resort", "Resort TV Cable", nullptr, nullptr, nullptr},
    {"rld010", "Richland Grant Telephone Cooperative, Inc.", nullptr, nullptr, nullptr},
    {"riv030", "River Valley Telecommunications Coop", nullptr, nullptr, nullptr},
    {"rockportcable", "Rock Port Cablevision", nullptr, nullptr, nullptr},
    {"rsf010", "RS Fiber", nullptr, nullptr, nullptr},
    {"rtc", "RTC Communication Corp", nullptr, nullptr, nullptr},
    {"res040", "RTC-Reservation Telephone Coop.", nullptr, nullptr, nullptr},
    {"rte010", "RTEC Communications", nullptr, nullptr, nullptr},
    {"stc010", "S&T", nullptr, nullptr, nullptr},
    {"san020", "San Bruno Cable TV", nullptr, nullptr, nullptr},
    {"san040-01", "Santel", nullptr, nullptr, nullptr},
    {"sav010", "SCI Broadband-Savage Communications Inc.", nullptr, nullptr, nullptr},
    {"sco050", "Scottsboro Electric Power Board", nullptr, nullptr, nullptr},
    {"scr010", "Scranton Telephone Company", nullptr, nullptr, nullptr},
    {"selco", "SELCO", nullptr, nullptr, nullptr},
    {"she010", "Shentel", nullptr, nullptr, nullptr},
    {"she030", "Sherwood Mutual Telephone Association, Inc.", nullptr, nullptr, nullptr},
    {"ind060-ssc", "Silver Star Communications", nullptr, nullptr, nullptr},
    {"sjoberg", "Sjoberg's Inc.", nullptr, nullptr, nullptr},
    {"sou025", "SKT", nullptr, nullptr, nullptr},
    {"sky050", "SkyBest TV", nullptr, nullptr, nullptr},
    {"nttcsmi010", "Smithville Communications", nullptr, nullptr, nullptr},
    {"woo010", "Solarus", nullptr, nullptr, nullptr},
    {"sou075", "South Central Rural Telephone Cooperative", nullptr, nullptr, nullptr},
    {"sou065", "South Holt Cablevision, Inc.", nullptr, nullptr, nullptr},
    {"sou035", "South Slope Cooperative Communications", nullptr, nullptr, nullptr},
    {"spa020", "Spanish Fork Community Network", nullptr, nullptr, nullptr},
    {"spe010", "Spencer Municipal Utilities", nullptr, nullptr, nullptr},
    {"spi005", "Spillway Communications, Inc.", nullptr, nullptr, nullptr},
    {"srt010", "SRT", nullptr, nullptr, nullptr},
    {"cccsmc010", "St. Maarten Cable TV", nullptr, nullptr, nullptr},
    {"sta025", "Star Communications", nullptr, nullptr, nullptr},
    {"sco020", "STE", nullptr, nullptr, nullptr},
    {"uin010", "STRATA Networks", nullptr, nullptr, nullptr},
    {"sum010", "Sumner Cable TV", nullptr, nullptr, nullptr},
    {"pie010", "Surry TV/PCSI TV", nullptr, nullptr, nullptr},
    {"swa010", "Swayzee Communications", nullptr, nullptr, nullptr},
    {"sweetwater", "Sweetwater Cable Television Co", nullptr, nullptr, nullptr},
    {"weh010-talequah", "Tahlequah Cable TV", nullptr, nullptr, nullptr},
    {"tct", "TCT", nullptr, nullptr, nullptr},
    {"tel050", "Tele-Media Company", nullptr, nullptr, nullptr},
    {"com050", "The Community Agency", nullptr, nullptr, nullptr},
    {"thr020", "Three River", nullptr, nullptr, nullptr},
    {"cab140", "Town & Country Technologies", nullptr, nullptr, nullptr},
    {"tra010", "Trans-Video", nullptr, nullptr, nullptr},
    {"tre010", "Trenton TV Cable Company", nullptr, nullptr, nullptr},
    {"tcc", "Tri County Communications Cooperative", nullptr, nullptr, nullptr},
    {"tri025", "TriCounty Telecom", nullptr, nullptr, nullptr},
    {"tri110", "TrioTel Communications, Inc.", nullptr, nullptr, nullptr},
    {"tro010", "Troy Cablevision, Inc.", nullptr, nullptr, nullptr},
    {"tsc", "TSC", nullptr, nullptr, nullptr},
    {"cit220", "Tullahoma Utilities Board", nullptr, nullptr, nullptr},
    {"tvc030", "TV Cable of Rensselaer", nullptr, nullptr, nullptr},
    {"tvc015", "TVC Cable", nullptr, nullptr, nullptr},
    {"cab180", "TVision", nullptr, nullptr, nullptr},
    {"twi040", "Twin Lakes", nullptr, nullptr, nullptr},
    {"tvtinc", "Twin Valley", nullptr, nullptr, nullptr},
    {"uis010", "Union Telephone Company", nullptr, nullptr, nullptr},
    {"uni110", "United Communications - TN", nullptr, nullptr, nullptr},
    {"uni120", "United Services", nullptr, nullptr, nullptr},
    {"uss020", "US Sonet", nullptr, nullptr, nullptr},
    {"cab060", "USA Communications", nullptr, nullptr, nullptr},
    {"she005", "USA Communications/Shellsburg, IA", nullptr, nullptr, nullptr},
    {"val040", "Valley TeleCom Group", nullptr, nullptr, nullptr},
    {"val025", "Valley Telecommunications", nullptr, nullptr, nullptr},
    {"val030", "Valparaiso Broadband", nullptr, nullptr, nullptr},
    {"cla050", "Vast Broadband", nullptr, nullptr, nullptr},
    {"sul015", "Venture Communications Cooperative, Inc.", nullptr, nullptr, nullptr},
    {"ver025", "Vernon Communications Co-op", nullptr, nullptr, nullptr},
    {"weh010-vicksburg", "Vicksburg Video", nullptr, nullptr, nullptr},
    {"vis070", "Vision Communications", nullptr, nullptr, nullptr},
    {"volcanotel", "Volcano Vision, Inc.", nullptr, nullptr, nullptr},
    {"vol040-02", "VolFirst / BLTV", nullptr, nullptr, nullptr},
    {"ver070", "VTel", nullptr, nullptr, nullptr},
    {"nttcvtx010", "VTX1", nullptr, nullptr, nullptr},
    {"bci010-02", "Vyve Broadband", nullptr, nullptr, nullptr},
    {"wab020", "Wabash Mutual Telephone", nullptr, nullptr, nullptr},
    {"waitsfield", "Waitsfield Cable", nullptr, nullptr, nullptr},
    {"wal010", "Walnut Communications", nullptr, nullptr, nullptr},
    {"wavebroadband", "Wave", nullptr, nullptr, nullptr},
    {"wav030", "Waverly Communications Utility", nullptr, nullptr, nullptr},
    {"wbi010", "WBI", nullptr, nullptr, nullptr},
    {"web020", "Webster-Calhoun Cooperative Telephone Association", nullptr, nullptr, nullptr},
    {"wes005", "West Alabama TV Cable", nullptr, nullptr, nullptr},
    {"carolinata", "West Carolina Communications", nullptr, nullptr, nullptr},
    {"wct010", "West Central Telephone Association", nullptr, nullptr, nullptr},
    {"wes110", "West River Cooperative Telephone Company", nullptr, nullptr, nullptr},
    {"ani030", "WesTel Systems", nullptr, nullptr, nullptr},
    {"westianet", "Western Iowa Networks", nullptr, nullptr, nullptr},
    {"nttcwhi010", "Whidbey Telecom", nullptr, nullptr, nullptr},
    {"weh010-white", "White County Cable TV", nullptr, nullptr, nullptr},
    {"wes130", "Wiatel", nullptr, nullptr, nullptr},
    {"wik010", "Wiktel", nullptr, nullptr, nullptr},
    {"wil070", "Wilkes Communications, Inc./RiverStreet Networks", nullptr, nullptr, nullptr},
    {"wil015", "Wilson Communications", nullptr, nullptr, nullptr},
    {"win010", "Windomnet/SMBS", nullptr, nullptr, nullptr},
    {"win090", "Windstream Cable TV", nullptr, nullptr, nullptr},
    {"wcta", "Winnebago Cooperative Telecom Association", nullptr, nullptr, nullptr},
    {"wtc010", "WTC", nullptr, nullptr, nullptr},
    {"wil040", "WTC Communications, Inc.", nullptr, nullptr, nullptr},
    {"wya010", "Wyandotte Cable", nullptr, nullptr, nullptr},
    {"hin020-02", "X-Stream Services", nullptr, nullptr, nullptr},
    {"xit010", "XIT Communications", nullptr, nullptr, nullptr},
    {"yel010", "Yelcot Communications", nullptr, nullptr, nullptr},
    {"mid180-01", "yondoo", nullptr, nullptr, nullptr},
    {"cou060", "Zito Media", nullptr, nullptr, nullptr},
    {"slingtv", "Sling TV", "username", "password", "identity.sling.com"},
    {"Suddenlink", "Suddenlink", "username", "password", nullptr},
    {"AlticeOne", "Optimum TV", "j_username", "j_password", nullptr},
};

const Frag91BMsoInfo* frag91B_adobepass_mso_lookup(
    const std::string& mso_id) {
    for (const Frag91BMsoInfo& info : kFrag91BMsoInfo)
        if (mso_id == info.id) return &info;
    return nullptr;
}

// Python: MSO_INFO[mso_id] as a dict; null when absent (Python would
// raise KeyError, which _extract_mvpd_auth surfaces as ExtractorError
// carrying the key -- deviation: error type).
Value frag91B_adobepass_mso_info(const std::string& mso_id) {
    const Frag91BMsoInfo* info = frag91B_adobepass_mso_lookup(mso_id);
    if (!info) return Value();
    Value out = Value::object({});
    if (info->name) out.set("name", Value(info->name));
    if (info->username_field)
        out.set("username_field", Value(info->username_field));
    if (info->password_field)
        out.set("password_field", Value(info->password_field));
    if (info->login_hostname)
        out.set("login_hostname", Value(info->login_hostname));
    return out;
}

std::string frag91B_xml_escape_text(const std::string& s) {
    // xml.etree.ElementTree text escaping (& < >; \r as &#13;).
    std::string out;
    for (char c : s) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '>') out += "&gt;";
        else if (c == '\r') out += "&#13;";
        else out += c;
    }
    return out;
}

// Python: AdobePassIE._get_mvpd_resource.
std::string frag91B_adobepass_mvpd_resource(const std::string& provider_id,
                                            const std::string& title,
                                            const std::string& guid,
                                            const std::string& rating) {
    return "<rss version=\"2.0\" "
           "xmlns:media=\"http://search.yahoo.com/mrss/\">"
           "<channel><title>" +
           frag91B_xml_escape_text(provider_id) +
           "</title><item><title>" + frag91B_xml_escape_text(title) +
           "</title><guid>" + frag91B_xml_escape_text(guid) +
           "</guid><media:rating scheme=\"urn:v-chip\">" +
           frag91B_xml_escape_text(rating) +
           "</media:rating></item></channel></rss>";
}

// Python: AdobePassIE._get_mso_headers ("Not needed currently").
std::map<std::string, std::string> frag91B_adobepass_mso_headers() {
    return {};
}

// Python: InfoExtractor.geo_verification_headers.
std::map<std::string, std::string> frag91B_geo_headers(
    const ExtractContext& ctx) {
    std::map<std::string, std::string> headers;
    if (auto proxy = frag91B_param_str(ctx, "geo_verification_proxy"))
        headers["Ytdl-request-proxy"] = *proxy;
    return headers;
}

struct Frag91BPageRes {
    std::string content;
    std::string final_url;
};

// Python: AdobePassIE._download_webpage_handle (geo headers merged
// under caller headers). Deviation: no status/cookies in the fetcher.
Frag91BPageRes frag91B_adobe_handle(
    ExtractContext& ctx, const std::string& url,
    const std::optional<std::string>& video_id,
    const std::optional<std::string>& data = std::nullopt,
    const std::map<std::string, std::string>& headers = {},
    const std::map<std::string, std::string>& query = {},
    const std::optional<std::string>& errnote = std::nullopt) {
    std::map<std::string, std::string> merged = frag91B_geo_headers(ctx);
    for (const auto& kv : headers) merged[kv.first] = kv.second;
    auto res = request_webpage(ctx.fetch, url, video_id, errnote, true, data,
                               merged, query);
    return {res->content, res->final_url};
}

// Python: _download_json / _download_json_handle (also goes through
// the geo-header _download_webpage_handle override upstream).
Value frag91B_adobe_json(
    ExtractContext& ctx, const std::string& url,
    const std::optional<std::string>& video_id,
    const std::optional<std::string>& data = std::nullopt,
    const std::map<std::string, std::string>& headers = {},
    const std::map<std::string, std::string>& query = {},
    const std::optional<std::string>& errnote = std::nullopt) {
    std::map<std::string, std::string> merged = frag91B_geo_headers(ctx);
    for (const auto& kv : headers) merged[kv.first] = kv.second;
    auto res = download_json(ctx.fetch, url, video_id, errnote, true, data,
                             merged, query, nullptr, ctx.warn);
    return *res;
}

// Python: _request_webpage (bypasses the geo-header override).
Frag91BPageRes frag91B_adobe_request(
    ExtractContext& ctx, const std::string& url,
    const std::optional<std::string>& video_id,
    const std::optional<std::string>& data = std::nullopt,
    const std::map<std::string, std::string>& headers = {},
    const std::map<std::string, std::string>& query = {},
    const std::optional<std::string>& errnote = std::nullopt) {
    auto res = request_webpage(ctx.fetch, url, video_id, errnote, true, data,
                               headers, query);
    return {res->content, res->final_url};
}

std::string frag91B_adobe_xml_text(ExtractContext& ctx,
                                   const std::string& xml_str,
                                   const std::string& tag) {
    return frag91B_search_first(
               ctx, {"<" + tag + ">(.+?)</" + tag + ">"}, xml_str, tag)
        .value_or("");
}

bool frag91B_adobe_is_expired(ExtractContext& ctx, const std::string& token,
                              const std::string& date_ele) {
    std::string date = frag91B_adobe_xml_text(ctx, token, date_ele);
    // re.sub(r'[_ ]GMT', '', date)
    date = frag91B_replace_all(date, "_GMT", "");
    date = frag91B_replace_all(date, " GMT", "");
    auto token_expires = unified_timestamp(date);
    return token_expires && *token_expires <= std::time(nullptr);
}

[[noreturn]] void frag91B_adobe_raise_mvpd_required() {
    throw ExtractorError(
        "This video is only available for users of participating TV "
        "providers. Use --ap-mso to specify Adobe Pass Multiple-system "
        "operator Identifier and --ap-username and --ap-password or "
        "--netrc to provide account credentials.",
        true);
}

// Python: extract_redirect_url inside _extract_mvpd_auth. Deviation:
// the (?=...) lookahead in the meta-refresh regex is rewritten as a
// <meta> attribute scan, equivalent for quoted attributes.
std::optional<std::string> frag91B_adobe_extract_redirect_url(
    ExtractContext& ctx, const std::string& html,
    const std::optional<std::string>& url = std::nullopt,
    bool fatal = false) {
    std::string lower = frag91B_lower(html);
    size_t pos = 0;
    while ((pos = lower.find("<meta", pos)) != std::string::npos) {
        size_t tag_end = html.find('>', pos);
        if (tag_end == std::string::npos) break;
        std::string tag = html.substr(pos, tag_end - pos);
        std::string tag_lower = frag91B_lower(tag);
        pos = tag_end + 1;
        // attribute scan: name="value" pairs
        std::map<std::string, std::string> attrs;
        size_t i = 5;  // strlen("<meta")
        while (i < tag.size()) {
            while (i < tag.size() &&
                   std::isspace(static_cast<unsigned char>(tag[i])))
                ++i;
            size_t name_start = i;
            while (i < tag.size() &&
                   (std::isalnum(static_cast<unsigned char>(tag[i])) ||
                    tag[i] == '-'))
                ++i;
            if (i == name_start) break;
            std::string name =
                tag_lower.substr(name_start, i - name_start);
            while (i < tag.size() &&
                   std::isspace(static_cast<unsigned char>(tag[i])))
                ++i;
            if (i >= tag.size() || tag[i] != '=') continue;
            ++i;
            while (i < tag.size() &&
                   std::isspace(static_cast<unsigned char>(tag[i])))
                ++i;
            if (i >= tag.size() || tag[i] != '"') continue;
            size_t value_start = ++i;
            size_t value_end = tag.find('"', i);
            if (value_end == std::string::npos) break;
            attrs[name] = tag.substr(value_start, value_end - value_start);
            i = value_end + 1;
        }
        auto equiv = attrs.find("http-equiv");
        auto content = attrs.find("content");
        if (equiv == attrs.end() || content == attrs.end()) continue;
        if (frag91B_lower(equiv->second) != "refresh") continue;
        // content="[0-9]{,2};\s*(?:URL|url)='?([^'\"]+)"
        auto redirect = frag91B_search_first(
            ctx, {R"(^[0-9]{0,2};\s*(?:URL|url)='?([^'"]+))"},
            content->second, "meta refresh redirect",
            SearchOpts{Value(), false, false, false, ctx.warn});
        if (!redirect) continue;
        std::string redirect_url = *redirect;
        if (url)
            redirect_url = urljoin(*url, unescape_html(redirect_url))
                               .value_or(redirect_url);
        return redirect_url;
    }
    if (fatal)
        throw RegexNotFoundError("Unable to extract meta refresh redirect");
    return std::nullopt;
}

// Cache replacement: ctx.params["adobepass_mvpd_cache"][requestor_id]
// (see header). Load returns a copy, like Python's disk cache.
Value frag91B_adobe_cache_load(ExtractContext& ctx,
                               const std::string& requestor_id) {
    const Value* cache = frag91B_jget(ctx.params, "adobepass_mvpd_cache");
    if (cache) {
        if (const Value* info = frag91B_jget(*cache, requestor_id))
            if (info->truthy()) return info->deep_copy();
    }
    return Value::object({});
}
void frag91B_adobe_cache_store(ExtractContext& ctx,
                               const std::string& requestor_id,
                               const Value& info) {
    Value& params = frag91B_params_object(ctx);
    Value* cache = params.find("adobepass_mvpd_cache");
    if (!cache || !cache->is_object()) {
        params.set("adobepass_mvpd_cache", Value::object({}));
        cache = params.find("adobepass_mvpd_cache");
    }
    cache->set(requestor_id, info.deep_copy());
}

std::string frag91B_uuid_hex(ExtractContext& ctx) {
    if (auto fixed = frag91B_param_str(ctx, "adobepass_uuid_hex"))
        return *fixed;
    static std::mt19937_64 rng(
        std::chrono::steady_clock::now().time_since_epoch().count() ^
        std::random_device{}());
    const char* hex = "0123456789abcdef";
    std::string out;
    for (int i = 0; i < 32; ++i) out += hex[rng() & 0xf];
    return out;
}

// Python: AdobePassIE._extract_mvpd_auth. Returns nullopt where
// Python falls out of the range(2) loop returning None (two
// pendingLogout rounds; upstream bug, preserved).
std::optional<std::string> frag91B_adobepass_extract_mvpd_auth(
    ExtractContext& ctx, const std::string& url,
    const std::optional<std::string>& video_id,
    const std::string& requestor_id, const std::string& resource,
    const std::string& software_statement) {
    auto mso_id_opt = frag91B_param_str(ctx, "ap_mso");
    std::string mso_id = mso_id_opt.value_or("");
    const Frag91BMsoInfo* mso_info = nullptr;
    if (!mso_id.empty()) {
        mso_info = frag91B_adobepass_mso_lookup(mso_id);
        if (!mso_info) throw ExtractorError("'" + mso_id + "'");
    }
    auto mso_field = [&](const char* Frag91BMsoInfo::*field,
                         const char* fallback) -> std::string {
        if (mso_info && mso_info->*field) return mso_info->*field;
        return fallback;
    };

    // Python: post_form inside _extract_mvpd_auth.
    auto post_form = [&](const Frag91BPageRes& form_page_res,
                         const std::vector<std::pair<std::string,
                                                     std::string>>& data,
                         bool validate_url = false) {
        std::string post_url =
            html_search_regex_group(
                {R"(<form[^>]+action=(["'])(?P<url>.+?)\1)"},
                form_page_res.content, "post url", "url",
                SearchOpts{std::nullopt, true, false, false, ctx.warn})
                ->as_string();
        if (!frag91B_starts_with(post_url, "http://") &&
            !frag91B_starts_with(post_url, "https://"))
            post_url = urljoin(form_page_res.final_url, post_url)
                           .value_or(post_url);
        if (validate_url) {
            // This request is submitting credentials so we should
            // validate it when possible
            size_t scheme_end = post_url.find("://");
            std::string scheme = scheme_end == std::string::npos
                                     ? ""
                                     : post_url.substr(0, scheme_end);
            std::string rest = scheme_end == std::string::npos
                                   ? post_url
                                   : post_url.substr(scheme_end + 3);
            std::string hostname = rest.substr(
                0, rest.find_first_of("/:"));
            std::string expected =
                mso_field(&Frag91BMsoInfo::login_hostname, "");
            if (!expected.empty() && expected != hostname)
                throw ExtractorError(
                    "Unexpected login URL hostname; expected \"" +
                    expected + "\" but got \"" + hostname +
                    "\". Aborting before submitting credentials");
            if (scheme != "https") {
                if (ctx.screen)
                    ctx.screen("Upgrading login URL scheme to https");
                if (scheme_end != std::string::npos)
                    post_url = "https://" + rest;
            }
        }
        std::vector<std::pair<std::string, std::string>> form_data;
        Value hidden = hidden_inputs(form_page_res.content);
        if (hidden.is_object())
            for (const auto& kv : hidden.as_object())
                frag91B_ordered_set(form_data, kv.first,
                                    frag91B_py_str(kv.second));
        for (const auto& kv : data)
            frag91B_ordered_set(form_data, kv.first, kv.second);
        std::map<std::string, std::string> headers =
            frag91B_adobepass_mso_headers();
        headers["Content-Type"] = "application/x-www-form-urlencoded";
        return frag91B_adobe_handle(ctx, post_url, video_id,
                                    frag91B_form_body(form_data), headers);
    };

    std::map<std::string, std::string> mvpd_headers = {
        {"ap_42", "anonymous"},
        {"ap_11", "Linux i686"},
        {"ap_z", "Mozilla/5.0 (X11; Linux i686; rv:47.0) "
                 "Gecko/20100101 Firefox/47.0"},
        {"User-Agent", "Mozilla/5.0 (X11; Linux i686; rv:47.0) "
                       "Gecko/20100101 Firefox/47.0"},
    };

    std::string guid = frag91B_contains(resource, "<")
                           ? frag91B_adobe_xml_text(ctx, resource, "guid")
                           : resource;
    for (int round = 0; round < 2; ++round) {
        Value requestor_info =
            frag91B_adobe_cache_load(ctx, requestor_id);
        auto authn_token = frag91B_jstr(requestor_info, "authn_token");
        if (authn_token &&
            frag91B_adobe_is_expired(ctx, *authn_token,
                                     "simpleTokenExpires"))
            authn_token = std::nullopt;
        if (!authn_token) {
            if (mso_id.empty()) frag91B_adobe_raise_mvpd_required();
            // Deviation: _get_login_info reads ctx.params placeholders
            // only; netrc/login machinery is not ported.
            auto username = frag91B_param_str(ctx, "ap_username");
            auto password = frag91B_param_str(ctx, "ap_password");
            if (!username || !password)
                frag91B_adobe_raise_mvpd_required();

            Value device_body = Value::object({});
            device_body.set("fingerprint", Value(frag91B_uuid_hex(ctx)));
            Value device_info = frag91B_adobe_json(
                ctx, "https://sp.auth.adobe.com/indiv/devices", video_id,
                device_body.dump(),
                {{"Content-Type", "application/json; charset=UTF-8"}});
            std::string device_id = frag91B_py_str(
                frag91B_required(device_info, "deviceId"));
            // Deviation: pass_sfp response header via ctx.params
            // placeholder; omitted when unset (Python drops None).
            if (auto pass_sfp =
                    frag91B_param_str(ctx, "adobepass_pass_sfp"))
                mvpd_headers["pass_sfp"] = *pass_sfp;
            mvpd_headers["Ap_21"] = device_id;

            Value register_body = Value::object({});
            register_body.set("software_statement",
                              Value(software_statement));
            Value registration = frag91B_adobe_json(
                ctx, "https://sp.auth.adobe.com/o/client/register",
                video_id, register_body.dump(),
                {{"Content-Type", "application/json; charset=UTF-8"}});

            Value access = frag91B_adobe_json(
                ctx, "https://sp.auth.adobe.com/o/client/token", video_id,
                frag91B_form_body(
                    {{"grant_type", "client_credentials"},
                     {"client_id", frag91B_py_str(frag91B_required(
                                       registration, "client_id"))},
                     {"client_secret",
                      frag91B_py_str(frag91B_required(registration,
                                                      "client_secret"))}}),
                {{"Content-Type",
                  "application/x-www-form-urlencoded; charset=UTF-8"}});
            std::string access_token = frag91B_py_str(
                frag91B_required(access, "access_token"));
            mvpd_headers["Authorization"] = "Bearer " + access_token;

            Value reg = frag91B_adobe_json(
                ctx,
                "https://sp.auth.adobe.com/reggie/v1/" + requestor_id +
                    "/regcode",
                video_id,
                frag91B_form_body({{"requestor", requestor_id},
                                   {"deviceId", device_id},
                                   {"format", "json"}}),
                {{"Content-Type",
                  "application/x-www-form-urlencoded; charset=UTF-8"},
                 {"Authorization", "Bearer " + access_token}});
            std::string reg_code =
                frag91B_py_str(frag91B_required(reg, "code"));

            Frag91BPageRes provider_redirect_page_res = frag91B_adobe_handle(
                ctx,
                "https://sp.auth.adobe.com/adobe-services/"
                "authenticate/saml",
                video_id, std::nullopt, frag91B_adobepass_mso_headers(),
                {{"noflash", "true"},
                 {"mso_id", mso_id},
                 {"requestor_id", requestor_id},
                 {"no_iframe", "false"},
                 {"domain_name", "adobe.com"},
                 {"redirect_url", url},
                 {"reg_code", reg_code}});

            std::string username_field =
                mso_field(&Frag91BMsoInfo::username_field, "username");
            std::string password_field =
                mso_field(&Frag91BMsoInfo::password_field, "password");
            std::vector<std::pair<std::string, std::string>> credentials = {
                {username_field, *username}, {password_field, *password}};

            if (mso_id == "Comcast_SSO") {
                // Comcast page flow varies by video site and whether
                // you are on Comcast's network.
                const std::string& provider_redirect_page =
                    provider_redirect_page_res.content;
                if (frag91B_contains(provider_redirect_page,
                                     "automatically signing you in")) {
                    std::string oauth_redirect_url =
                        frag91B_html_search_first(
                            ctx,
                            {R"(window\.location\s*=\s*['\"]([^'\"]+))"},
                            provider_redirect_page, "oauth redirect");
                    frag91B_adobe_handle(ctx, oauth_redirect_url, video_id);
                } else if (frag91B_contains(provider_redirect_page,
                                            "automatically signed in "
                                            "with")) {
                    // Seems like comcast is rolling up new way of
                    // automatically signing customers
                    std::string oauth_redirect_url =
                        frag91B_html_search_first(
                            ctx,
                            {R"RE(continue:\s*"(https://oauth\.xfinity\.com/oauth/authorize\?.+)")RE"},
                            provider_redirect_page,
                            "oauth redirect (signed)");
                    // Just need to process the request. No useful data
                    // comes back
                    frag91B_adobe_handle(ctx, oauth_redirect_url, video_id);
                } else {
                    Frag91BPageRes provider_login_page_res;
                    if (frag91B_contains(provider_redirect_page,
                                         "<form name=\"signin\"")) {
                        provider_login_page_res =
                            provider_redirect_page_res;
                    } else if (frag91B_contains(provider_redirect_page,
                                                "http-equiv=\"refresh\"")) {
                        std::string oauth_redirect_url =
                            frag91B_adobe_extract_redirect_url(
                                ctx, provider_redirect_page, std::nullopt,
                                true)
                                .value_or("");
                        provider_login_page_res = frag91B_adobe_handle(
                            ctx, oauth_redirect_url, video_id, std::nullopt,
                            frag91B_adobepass_mso_headers());
                    } else {
                        provider_login_page_res =
                            post_form(provider_redirect_page_res, {});
                    }
                    Frag91BPageRes mvpd_confirm_page_res = post_form(
                        provider_login_page_res, credentials, true);
                    if (frag91B_contains(
                            mvpd_confirm_page_res.content,
                            "<button class=\"submit\" "
                            "value=\"Resume\">Resume</button>"))
                        post_form(mvpd_confirm_page_res, {});
                }
            } else if (mso_id == "Philo") {
                // Philo has very unique authentication method
                Value init_body = Value::object({});
                init_body.set("ident", Value(*username));
                init_body.set("device", Value("web"));
                init_body.set("send_confirm_link", Value(false));
                init_body.set("send_token", Value(true));
                init_body.set("device_ident",
                              Value("web-" + frag91B_uuid_hex(ctx)));
                init_body.set("include_login_link", Value(true));
                frag91B_adobe_request(
                    ctx, "https://idp.philo.com/auth/init/login_code",
                    video_id, init_body.dump(),
                    {{"Content-Type", "application/json"},
                     {"Accept", "application/json"}});
                // Deviation: getpass prompt replaced by ctx.params
                // placeholder "adobepass_philo_code".
                std::string philo_code =
                    frag91B_param_str(ctx, "adobepass_philo_code")
                        .value_or("PLACEHOLDER");
                Value update_body = Value::object({});
                update_body.set("token", Value(philo_code));
                frag91B_adobe_request(
                    ctx, "https://idp.philo.com/auth/update/login_code",
                    video_id, update_body.dump(),
                    {{"Content-Type", "application/json"},
                     {"Accept", "application/json"}});
                Frag91BPageRes mvpd_confirm_page_res = frag91B_adobe_handle(
                    ctx, "https://idp.philo.com/idp/submit", video_id);
                post_form(mvpd_confirm_page_res, {});
            } else if (mso_id == "Verizon") {
                // In general, if you're connecting from a
                // Verizon-assigned IP, you will not actually pass your
                // credentials.
                const std::string& provider_redirect_page =
                    provider_redirect_page_res.content;
                std::string saml_login_page;
                if (frag91B_contains(provider_redirect_page,
                                     "Please wait ...") &&
                    !frag91B_contains(provider_redirect_page,
                                      "'N'== \"Y\"")) {
                    std::string saml_redirect_url =
                        html_search_regex_group(
                            {R"(self\.parent\.location=(["'])(?P<url>.+?)\1)"},
                            provider_redirect_page, "SAML Redirect URL",
                            "url",
                            SearchOpts{std::nullopt, true, false, false,
                                       ctx.warn})
                            ->as_string();
                    saml_login_page =
                        frag91B_adobe_handle(ctx, saml_redirect_url,
                                             video_id)
                            .content;
                } else if (frag91B_contains(provider_redirect_page,
                                            "Verizon FiOS - sign in")) {
                    // FXNetworks from non-Verizon IP
                    Frag91BPageRes saml_login_page_res = post_form(
                        provider_redirect_page_res, credentials, true);
                    saml_login_page = saml_login_page_res.content;
                    if (frag91B_contains(saml_login_page,
                                         "Please try again."))
                        throw ExtractorError(
                            "We're sorry, but either the User ID or "
                            "Password entered is not correct.");
                } else {
                    // ABC from non-Verizon IP
                    std::string saml_redirect_url =
                        html_search_regex_group(
                            {R"(var\surl\s*=\s*(["'])(?P<url>.+?)\1)"},
                            provider_redirect_page, "SAML Redirect URL",
                            "url",
                            SearchOpts{std::nullopt, true, false, false,
                                       ctx.warn})
                            ->as_string();
                    saml_redirect_url = frag91B_replace_all(
                        saml_redirect_url, "\\/", "/");
                    saml_redirect_url = frag91B_replace_all(
                        saml_redirect_url, "\\-", "-");
                    saml_redirect_url = frag91B_replace_all(
                        saml_redirect_url, "\\x26", "&");
                    std::string page =
                        frag91B_adobe_handle(ctx, saml_redirect_url,
                                             video_id)
                            .content;
                    saml_login_page =
                        post_form({page, saml_redirect_url}, credentials,
                                  true)
                            .content;
                    if (frag91B_contains(saml_login_page,
                                         "Please try again."))
                        throw ExtractorError(
                            "Failed to login, incorrect User ID or "
                            "Password.");
                }
                std::string saml_login_url =
                    ctx.search_group(
                           {R"(xmlHttp\.open\("POST"\s*,\s*(["'])(?P<url>.+?)\1)"},
                           saml_login_page, "SAML Login URL", "url")
                        .value_or("");
                Value saml_response_json = frag91B_adobe_json(
                    ctx, saml_login_url, video_id, std::nullopt,
                    {{"Content-Type", "text/xml"}});
                frag91B_adobe_handle(
                    ctx,
                    frag91B_py_str(frag91B_required(saml_response_json,
                                                    "targetValue")),
                    video_id,
                    frag91B_form_body(
                        {{"SAMLResponse",
                          frag91B_py_str(frag91B_required(
                              saml_response_json, "SAMLResponse"))},
                         {"RelayState",
                          frag91B_py_str(frag91B_required(
                              saml_response_json, "RelayState"))}}),
                    {{"Content-Type", "application/x-www-form-urlencoded"}});
            } else if (mso_id == "Spectrum" ||
                       mso_id == "Charter_Direct") {
                // Spectrum's login form is dynamically loaded via JS
                // so we need to hardcode the flow as a one-off
                // implementation.
                Frag91BPageRes provider_login_page_res =
                    post_form(provider_redirect_page_res, {});
                const std::string& saml_login_page =
                    provider_login_page_res.content;
                std::string relay_state =
                    ctx.search_group(
                           {R"RE(RelayState\s*=\s*"(?P<relay>.+?)";)RE"},
                           saml_login_page, "RelayState", "relay")
                        .value_or("");
                std::string saml_request =
                    ctx.search_group(
                           {R"RE(SAMLRequest\s*=\s*"(?P<saml_request>.+?)";)RE"},
                           saml_login_page, "SAMLRequest", "saml_request")
                        .value_or("");
                Value login_json = Value::object({});
                login_json.set(username_field, Value(*username));
                login_json.set(password_field, Value(*password));
                login_json.set("RelayState", Value(relay_state));
                login_json.set("SAMLRequest", Value(saml_request));
                Value saml_response_json = frag91B_adobe_json(
                    ctx,
                    "https://tveauthn.spectrum.net/tveauthentication/api/"
                    "v1/manualAuth",
                    video_id, login_json.dump(),
                    {{"Content-Type", "application/json"},
                     {"Accept", "application/json"}});
                frag91B_adobe_handle(
                    ctx,
                    frag91B_py_str(frag91B_required(saml_response_json,
                                                    "SAMLRedirectUri")),
                    video_id,
                    frag91B_form_body(
                        {{"SAMLResponse",
                          frag91B_py_str(frag91B_required(
                              saml_response_json, "SAMLResponse"))},
                         {"RelayState", relay_state}}),
                    {{"Content-Type", "application/x-www-form-urlencoded"}});
            } else if (mso_id == "slingtv") {
                // SlingTV has a meta-refresh based authentication, but
                // also looks at the tab history to count the number of
                // times the browser has been on a page
                auto hidden_query = [](const std::string& page,
                                       const std::string& history_key,
                                       int history) {
                    std::map<std::string, std::string> query;
                    Value hidden = hidden_inputs(page);
                    if (hidden.is_object())
                        for (const auto& kv : hidden.as_object())
                            query[kv.first] = frag91B_py_str(kv.second);
                    query[history_key] = std::to_string(history);
                    return query;
                };
                Frag91BPageRes provider_login_page_res =
                    frag91B_adobe_handle(
                        ctx, provider_redirect_page_res.final_url, video_id,
                        std::nullopt, {},
                        hidden_query(provider_redirect_page_res.content,
                                     "history", 1));
                Frag91BPageRes provider_association_redirect = post_form(
                    provider_login_page_res, credentials, true);
                std::string provider_refresh_redirect_url =
                    frag91B_adobe_extract_redirect_url(
                        ctx, provider_association_redirect.content,
                        provider_association_redirect.final_url)
                        .value_or("");
                Frag91BPageRes last_bookend_page = frag91B_adobe_handle(
                    ctx, provider_refresh_redirect_url, video_id);
                Frag91BPageRes mvpd_confirm_page_res = frag91B_adobe_handle(
                    ctx, last_bookend_page.final_url, video_id,
                    std::nullopt, {},
                    hidden_query(last_bookend_page.content, "history", 3));
                post_form(mvpd_confirm_page_res, {});
            } else if (mso_id == "Suddenlink") {
                // Suddenlink is similar to SlingTV in using a tab
                // history count and a meta refresh, but they also do a
                // dynamic redirect using javascript that has to be
                // followed as well
                auto hidden_query = [](const std::string& page, int history) {
                    std::map<std::string, std::string> query;
                    Value hidden = hidden_inputs(page);
                    if (hidden.is_object())
                        for (const auto& kv : hidden.as_object())
                            query[kv.first] = frag91B_py_str(kv.second);
                    query["history_val"] = std::to_string(history);
                    return query;
                };
                Frag91BPageRes first_bookend_page =
                    post_form(provider_redirect_page_res, {});
                std::map<std::string, std::string> hidden_data =
                    hidden_query(first_bookend_page.content, 1);
                Frag91BPageRes provider_login_redirect_page_res =
                    frag91B_adobe_handle(ctx, first_bookend_page.final_url,
                                         video_id, std::nullopt, {},
                                         hidden_data);
                // Some website partners seem to not have the extra
                // ajaxurl redirect step, so we check if we already have
                // the login prompt or not
                Frag91BPageRes provider_login_page_res;
                if (frag91B_contains(
                        provider_login_redirect_page_res.content,
                        "id=\"password\" type=\"password\" "
                        "name=\"password\"")) {
                    provider_login_page_res =
                        provider_login_redirect_page_res;
                } else {
                    std::string provider_tryauth_url =
                        frag91B_html_search_first(
                            ctx, {R"(url:\s*['\"]([^'\"]+))"},
                            provider_login_redirect_page_res.content,
                            "ajaxurl");
                    std::string provider_tryauth_page =
                        frag91B_adobe_handle(ctx, provider_tryauth_url,
                                             video_id, std::nullopt, {},
                                             hidden_data)
                            .content;
                    provider_login_page_res = frag91B_adobe_handle(
                        ctx,
                        "https://authorize.suddenlink.net/saml/module.php/"
                        "authSynacor/login.php?AuthState=" +
                            provider_tryauth_page,
                        video_id, std::nullopt, {}, hidden_data);
                }
                Frag91BPageRes provider_association_redirect = post_form(
                    provider_login_page_res, credentials, true);
                std::string provider_refresh_redirect_url =
                    frag91B_adobe_extract_redirect_url(
                        ctx, provider_association_redirect.content,
                        provider_association_redirect.final_url)
                        .value_or("");
                Frag91BPageRes last_bookend_page = frag91B_adobe_handle(
                    ctx, provider_refresh_redirect_url, video_id);
                Frag91BPageRes mvpd_confirm_page_res = frag91B_adobe_handle(
                    ctx, last_bookend_page.final_url, video_id,
                    std::nullopt, {},
                    hidden_query(last_bookend_page.content, 3));
                post_form(mvpd_confirm_page_res, {});
            } else if (mso_id == "Fubo") {
                std::map<std::string, std::string> query;
                QueryParams parsed =
                    parse_qs(provider_redirect_page_res.final_url);
                for (const auto& kv : parsed.items)
                    if (!kv.second.empty()) query[kv.first] = kv.second[0];
                Value fubo_body = Value::object({});
                fubo_body.set("username", Value(*username));
                fubo_body.set("password", Value(*password));
                Value fubo_response = frag91B_adobe_json(
                    ctx, "https://api.fubo.tv/partners/tve/connect",
                    video_id, fubo_body.dump(),
                    {{"Accept", "application/json"},
                     {"Content-Type", "application/json"}},
                    query, std::string("Unable to authenticate with Fubo"));
                frag91B_adobe_request(
                    ctx,
                    "https://sp.auth.adobe.com/adobe-services/oauth2",
                    video_id, std::nullopt, {},
                    {{"code", frag91B_py_str(frag91B_required(
                                  fubo_response, "code"))},
                     {"state", frag91B_py_str(frag91B_required(
                                   fubo_response, "state"))}},
                    std::string("Failed to authenticate with Adobe"));
            } else {
                // Some providers (e.g. DIRECTV NOW) have another meta
                // refresh based redirect that should be followed.
                auto provider_refresh_redirect_url =
                    frag91B_adobe_extract_redirect_url(
                        ctx, provider_redirect_page_res.content,
                        provider_redirect_page_res.final_url);
                if (provider_refresh_redirect_url)
                    provider_redirect_page_res = frag91B_adobe_handle(
                        ctx, *provider_refresh_redirect_url, video_id);
                Frag91BPageRes provider_login_page_res =
                    post_form(provider_redirect_page_res, {});
                std::vector<std::pair<std::string, std::string>> form_data =
                    credentials;
                if (mso_id == "Cablevision" || mso_id == "AlticeOne")
                    form_data.push_back({"_eventId_proceed", ""});
                Frag91BPageRes mvpd_confirm_page_res =
                    post_form(provider_login_page_res, form_data, true);
                if (mso_id != "Rogers") post_form(mvpd_confirm_page_res, {});
            }

            // Deviation: the session 401 -> raise_mvpd_required branch
            // collapses to a generic fetch failure (no status in the
            // fetcher; unreachable upstream, see header).
            std::string session = frag91B_adobe_handle(
                                      ctx,
                                      "https://sp.auth.adobe.com/"
                                      "adobe-services/session",
                                      video_id,
                                      frag91B_form_body(
                                          {{"_method", "GET"},
                                           {"requestor_id", requestor_id},
                                           {"reg_code", reg_code}}),
                                      mvpd_headers)
                                      .content;
            if (frag91B_contains(session, "<pendingLogout")) {
                frag91B_adobe_cache_store(ctx, requestor_id,
                                          Value::object({}));
                continue;
            }
            authn_token = unescape_html(
                frag91B_adobe_xml_text(ctx, session, "authnToken"));
            requestor_info.set("authn_token", Value(*authn_token));
            frag91B_adobe_cache_store(ctx, requestor_id, requestor_info);
        }

        auto authz_token = frag91B_jstr(requestor_info, guid);
        if (authz_token &&
            frag91B_adobe_is_expired(ctx, *authz_token, "simpleTokenTTL"))
            authz_token = std::nullopt;
        if (!authz_token) {
            std::string authorize =
                frag91B_adobe_handle(
                    ctx,
                    "https://sp.auth.adobe.com/adobe-services/authorize",
                    video_id,
                    frag91B_form_body(
                        {{"resource_id", resource},
                         {"requestor_id", requestor_id},
                         {"authentication_token", *authn_token},
                         {"mso_id", frag91B_adobe_xml_text(
                                        ctx, *authn_token,
                                        "simpleTokenMsoID")},
                         {"userMeta", "1"}}),
                    mvpd_headers)
                    .content;
            if (frag91B_contains(authorize, "<pendingLogout")) {
                frag91B_adobe_cache_store(ctx, requestor_id,
                                          Value::object({}));
                continue;
            }
            if (frag91B_contains(authorize, "<error"))
                throw ExtractorError(
                    frag91B_adobe_xml_text(ctx, authorize, "details"),
                    true);
            authz_token = unescape_html(
                frag91B_adobe_xml_text(ctx, authorize, "authzToken"));
            requestor_info.set(guid, Value(*authz_token));
            frag91B_adobe_cache_store(ctx, requestor_id, requestor_info);
        }

        mvpd_headers["ap_19"] = frag91B_adobe_xml_text(
            ctx, *authn_token, "simpleSamlNameID");
        mvpd_headers["ap_23"] = frag91B_adobe_xml_text(
            ctx, *authn_token, "simpleSamlSessionIndex");

        std::string short_authorize =
            frag91B_adobe_handle(
                ctx,
                "https://sp.auth.adobe.com/adobe-services/shortAuthorize",
                video_id,
                frag91B_form_body(
                    {{"authz_token", *authz_token},
                     {"requestor_id", requestor_id},
                     {"session_guid",
                      frag91B_adobe_xml_text(
                          ctx, *authn_token,
                          "simpleTokenAuthenticationGuid")},
                     {"hashed_guid", "false"}}),
                mvpd_headers)
                .content;
        if (frag91B_contains(short_authorize, "<pendingLogout")) {
            frag91B_adobe_cache_store(ctx, requestor_id, Value::object({}));
            continue;
        }
        return short_authorize;
    }
    return std::nullopt;
}

// Python: AdobePassIE. Base class for MVPD-auth sites; no _VALID_URL
// upstream, so not registered. Deviation: suitable() returns false
// where Python raises TypeError, and real_extract throws
// ExtractorError where Python raises NotImplementedError.
class Frag91BAdobePassIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "AdobePass"; }
    std::string valid_url() const override { return ""; }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        (void)url;
        (void)ctx;
        throw ExtractorError(
            "This method must be implemented by subclasses");
    }
};

// ---- unsupported.py (UnsupportedInfoExtractor folded into helpers) ----

// Python: UnsupportedInfoExtractor._VALID_URL =
//   rf'https?://(?:www\.)?(?:{"|".join(cls.URLS)})'
// IE_NAME drops the 'Known' prefix (DRM / Piracy / Liability);
// ie_key() keeps it. IE_DESC = False upstream (no registry hook here).
std::string frag91B_unsupported_valid_url(
    const std::vector<std::string>& urls) {
    std::string out = R"(https?://(?:www\.)?(?:)";
    for (size_t i = 0; i < urls.size(); ++i) {
        if (i) out += "|";
        out += urls[i];
    }
    out += ")";
    return out;
}

static const char* kFrag91BLF = "\n       ";

class Frag91BKnownDRMIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "KnownDRM"; }
    std::string valid_url() const override {
        // Deviation: upstream plus\.rtl\.de(?!/podcast/) negative
        // lookahead is rewritten as the equivalent alternation
        // plus\.rtl\.de(?:/(?:$|[^p]|p(?:$|[^o])|po(?:$|[^d])|
        // pod(?:$|[^c])|podc(?:$|[^a])|podca(?:$|[^s])|
        // podcas(?:$|[^t])|podcast(?:$|[^/]))|[^/]|$)
        // (PyRegex has no lookahead); all other URLS are verbatim.
        static const std::vector<std::string> kUrls = {
        "play\\.hbomax\\.com",
        "channel(?:4|5)\\.com",
        "peacocktv\\.com",
        "(?:[\\w.]+\\.)?disneyplus\\.com",
        "open\\.spotify\\.com",
        "tvnz\\.co\\.nz",
        "oneplus\\.ch",
        "artstation\\.com/learning/courses",
        "philo\\.com",
        "(?:[\\w.]+\\.)?mech-plus\\.com",
        "aha\\.video",
        "mubi\\.com",
        "vootkids\\.com",
        "nowtv\\.it/watch",
        "tv\\.apple\\.com",
        "primevideo\\.com",
        "hulu\\.com",
        "resource\\.inkryptvideos\\.com",
        "joyn\\.de",
        "amazon\\.(?:\\w{2}\\.)?\\w+/gp/video",
        "music\\.amazon\\.(?:\\w{2}\\.)?\\w+",
        "(?:watch|front)\\.njpwworld\\.com",
        "qub\\.ca/vrai",
        "(?:beta\\.)?crunchyroll\\.com",
        "viki\\.com",
        "deezer\\.com",
        "b-ch\\.com",
        "ctv\\.ca",
        "noovo\\.ca",
        "tsn\\.ca",
        "paramountplus\\.com",
        "(?:m\\.)?(?:sony)?crackle\\.com",
        "cw(?:tv(?:pr)?|seed)\\.com",
        "6play\\.fr",
        "rtlplay\\.be",
        "play\\.rtl\\.hr",
        "rtlmost\\.hu",
        "plus\\.rtl\\.de(?:/(?:$|[^p]|p(?:$|[^o])|po(?:$|[^d])|pod(?:$|[^c])|podc(?:$|[^a])|podca(?:$|[^s])|podcas(?:$|[^t])|podcast(?:$|[^/]))|[^/]|$)",
        "mediasetinfinity\\.es",
        "tv5mondeplus\\.com",
        "tv\\.rakuten\\.co\\.jp",
        "watch\\.telusoriginals\\.com",
        "video\\.unext\\.jp",
        "www\\.web\\.nhk",
        "fod\\.fujitv\\.co\\.jp",
        "zee5\\.com",
        };
        return frag91B_unsupported_valid_url(kUrls);
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        (void)url;
        (void)ctx;
        // Python _format_err("NOT", EMPHASIS) / ("DO NOT", ERROR):
        // plain text without a colour-capable downloader.
        throw ExtractorError(
            std::string("The requested site is known to use DRM "
                        "protection. It will NOT be supported.") +
                kFrag91BLF +
                "Please DO NOT open an issue, unless you have evidence "
                "that the video is not DRM protected",
            true);
    }
};

class Frag91BKnownPiracyIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "KnownPiracy"; }
    std::string valid_url() const override {
        static const std::vector<std::string> kUrls = {
        "dood\\.(?:to|watch|so|pm|wf|re)",
        "viewsb\\.com",
        "filemoon\\.sx",
        "hentai\\.animestigma\\.com",
        "thisav\\.com",
        "gounlimited\\.to",
        "highstream\\.tv",
        "uqload\\.com",
        "vedbam\\.xyz",
        "vadbam\\.net",
        "vidlo\\.us",
        "wolfstream\\.tv",
        "xvideosharing\\.com",
        "(?:\\w+\\.)?viidshar\\.com",
        "sxyprn\\.com",
        "jable\\.tv",
        "91porn\\.com",
        "einthusan\\.(?:tv|com|ca)",
        "yourupload\\.com",
        "xanimu\\.com",
        "musicdex\\.org",
        "duboku\\.io",
        "gofile\\.io",
        };
        return frag91B_unsupported_valid_url(kUrls);
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        (void)url;
        (void)ctx;
        throw ExtractorError(
            std::string("This website is no longer supported since it "
                        "has been determined to be primarily used for "
                        "piracy.") +
                kFrag91BLF + "DO NOT open issues for it",
            true);
    }
};

class Frag91BKnownLiabilityIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "KnownLiability"; }
    std::string valid_url() const override {
        static const std::vector<std::string> kUrls = {
        "motherless\\.\\w+",
        "suno\\.com",
        "udio\\.com",
        };
        return frag91B_unsupported_valid_url(kUrls);
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        (void)url;
        (void)ctx;
        throw ExtractorError(
            std::string("This website is not supported and will not be "
                        "supported.") +
                kFrag91BLF + "DO NOT open issues for it",
            true);
    }
};

void register_frag91B_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<Frag91BWPPilotIE>());
    out.push_back(std::make_shared<Frag91BWPPilotChannelsIE>());
    // Frag91BAdobePassIE is a base class (no _VALID_URL): not
    // registered, like upstream.
    out.push_back(std::make_shared<Frag91BKnownDRMIE>());
    out.push_back(std::make_shared<Frag91BKnownPiracyIE>());
    out.push_back(std::make_shared<Frag91BKnownLiabilityIE>());
}

}  // namespace frag91B
}  // namespace ytdlp

namespace ytdlp {
void register_group91_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    frag91A::register_frag91A_extractors(out);
    frag91B::register_frag91B_extractors(out);
}
}  // namespace ytdlp
