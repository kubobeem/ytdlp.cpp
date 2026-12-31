// Site extractors, group 31: niconico.py / npo.py.
// See extractors_group31.hpp for the list and the headline deviations.
#include "extractors_group31.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <random>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "extractor_search.hpp"
#include "pp_metadataparser.hpp"  // PyRegex
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

// ---- shared helpers (same pattern as group28) ----

std::optional<std::string> rx_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                  const std::string& text, const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    auto v = ctx.search(pats, text, name, o);
    if (v && v->is_string()) return v->as_string();
    auto g0 = search_regex_group(pats, text, name, 0, o);
    if (!g0 || !g0->is_string()) return std::nullopt;
    return g0->as_string();
}
std::optional<std::string> rx_group_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                        const std::string& text, const std::string& name,
                                        const std::string& group = "1") {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    bool numeric = !group.empty() &&
                   std::all_of(group.begin(), group.end(),
                               [](unsigned char c) { return std::isdigit(c); });
    std::optional<Value> v;
    if (numeric) v = search_regex_group(pats, text, name, std::stoi(group), o);
    else v = search_regex_group(pats, text, name, group, o);
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}
std::optional<std::string> html_rx_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                       const std::string& text, const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    auto v = html_search_regex(pats, text, name, o);
    if (v && v->is_string()) {
        auto c = clean_html(v->as_string());
        return c ? c : v->as_string();
    }
    auto g0 = search_regex_group(pats, text, name, 0, o);
    if (!g0 || !g0->is_string()) return std::nullopt;
    auto c = clean_html(g0->as_string());
    return c ? c : g0->as_string();
}
std::string rx_fatal(ExtractContext& ctx, const std::vector<std::string>& pats,
                     const std::string& text, const std::string& name) {
    auto v = rx_opt(ctx, pats, text, name);
    if (!v) throw RegexNotFoundError("Unable to extract " + name);
    return *v;
}
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
const Value* jget(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
Value jval_or_null(const Value* v) { return v ? *v : Value(); }
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    if (f->is_string()) return f->as_string();
    if (f->is_number()) {
        std::ostringstream oss;
        oss << static_cast<long long>(f->as_number());
        return oss.str();
    }
    return std::nullopt;
}
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string to_upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}
// Python truthiness of an optional JSON value (missing == None).
bool jtruthy(const Value* v) { return v && v->truthy(); }
std::optional<bool> jbool(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (f && f->is_bool()) return f->as_bool();
    return std::nullopt;
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_END } };

// Python raise_login_required: message + login hint. supports_login()
// is true for the NiconicoBaseIE subclasses (netrc machine 'niconico'),
// false elsewhere (cookies hint). ignore_no_formats_error /
// wait_for_video params are honoured where Python passes
// metadata_available=True (caller checks).
[[noreturn]] void raise_login_required_g31(const std::string& msg, bool supports_login) {
    std::string hint = supports_login
        ? "Use --cookies, --cookies-from-browser, --username and --password, "
          "--netrc-cmd, or --netrc (niconico) to provide account credentials. "
          "See  https://github.com/yt-dlp/yt-dlp/wiki/FAQ#how-do-i-pass-cookies-to-yt-dlp  "
          "for how to manually pass cookies"
        : "Use --cookies-from-browser or --cookies for the authentication. "
          "See  https://github.com/yt-dlp/yt-dlp/wiki/FAQ#how-do-i-pass-cookies-to-yt-dlp  "
          "for how to manually pass cookies";
    throw ExtractorError(msg + ". " + hint, true);
}
bool param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* v = ctx.params.find(key);
    return v && v->truthy();
}

// ================= niconico.py =================

// NiconicoBaseIE: login (_perform_login, MFA, cookie session check) is
// NOT ported - the injected fetcher has no cookie jar / credential
// flow, so is_logged_in is always false and the guest API path is used.
const std::map<std::string, std::string> kNicoHeaders = {
    {"X-Frontend-ID", "6"},
    {"X-Frontend-Version", "0"},
};

// ---- NiconicoIE ----

struct DomandFormat {
    std::string id;
    const Value* raw;
};

std::vector<DomandFormat> domand_formats(const Value& api_data, const std::string& kind) {
    std::vector<DomandFormat> out;
    const Value* media = jget(api_data, "media");
    const Value* domand = media ? jget(*media, "domand") : nullptr;
    const Value* list = domand ? jget(*domand, kind) : nullptr;
    if (!list || !list->is_array()) return out;
    for (const auto& v : list->as_array()) {
        // fmt_filter: v['isAvailable'] and v['id']
        if (!jtruthy(jget(v, "isAvailable"))) continue;
        auto id = jstr(v, "id");
        if (!id || id->empty()) continue;
        out.push_back({*id, &v});
    }
    return out;
}

// NiconicoIE._extract_formats; nullopt == Python's implicit None.
std::optional<Value> nico_extract_formats(ExtractContext& ctx, const Value& api_data,
                                          const std::string& video_id) {
    auto videos = domand_formats(api_data, "videos");
    auto audios = domand_formats(api_data, "audios");
    const Value* media = jget(api_data, "media");
    const Value* domand = media ? jget(*media, "domand") : nullptr;
    auto access_key = domand ? jstr(*domand, "accessRightKey") : std::nullopt;
    const Value* client = jget(api_data, "client");
    auto track_id = client ? jstr(*client, "watchTrackId") : std::nullopt;
    if (videos.empty() || audios.empty() || !access_key || !track_id)
        return std::nullopt;

    // outputs: cartesian product of video/audio ids, as JSON.
    Value outputs = Value::array({});
    for (const auto& v : videos) {
        for (const auto& a : audios) {
            outputs.as_array().push_back(
                Value::array({Value(v.id), Value(a.id)}));
        }
    }
    Value body = Value::object({{"outputs", outputs}});
    std::map<std::string, std::string> headers = kNicoHeaders;
    headers["Accept"] = "application/json;charset=utf-8";
    headers["Content-Type"] = "application/json";
    headers["X-Access-Right-Key"] = *access_key;
    headers["X-Request-With"] = "https://www.nicovideo.jp";
    auto resp = download_json(
        ctx.fetch,
        "https://nvapi.nicovideo.jp/v1/watch/" + video_id + "/access-rights/hls",
        video_id, std::nullopt, true, body.dump(), headers,
        {{"actionTrackId", *track_id}}, nullptr, ctx.warn);
    if (!resp) throw ExtractorError("Unable to download access-rights JSON");
    const Value* data = jget(*resp, "data");
    auto m3u8_url = data ? jstr(*data, "contentUrl") : std::nullopt;
    if (!m3u8_url) throw ExtractorError("Unable to extract contentUrl");

    M3u8Opts o;
    o.ext = std::string("mp4");
    auto raw_fmts = ctx.m3u8_formats(*m3u8_url, video_id, o);

    // Python checks vcodec == 'none'; the C++ m3u8 parser leaves
    // vcodec unset for audio-only variants (parse_codecs deviation),
    // so a missing vcodec with a real acodec also counts as audio.
    auto is_audio_only = [](const Value& f) {
        auto vcodec = jstr(f, "vcodec");
        if (vcodec) return *vcodec == "none";
        auto acodec = jstr(f, "acodec");
        return acodec && *acodec != "none";
    };
    Value formats = Value::array({});
    for (const auto& a_fmt : raw_fmts) {
        if (!is_audio_only(a_fmt)) continue;
        Value fmt = a_fmt.deep_copy();
        std::string fmt_id = jstr(a_fmt, "format_id").value_or("");
        for (const auto& a : audios) {
            if (!starts_with(fmt_id, a.id)) continue;
            const Value* bitrate = jget(*a.raw, "bitRate");
            fmt.set("abr", bitrate ? Value(float_or_none(*bitrate, 1000).value_or(0))
                                   : Value());
            if (!bitrate || !float_or_none(*bitrate, 1000)) fmt.set("abr", Value());
            const Value* asr = jget(*a.raw, "samplingRate");
            fmt.set("asr", ll_or_null(asr ? int_or_none(*asr) : std::nullopt));
            fmt.set("format_id", Value(a.id));
            const Value* q = jget(*a.raw, "qualityLevel");
            fmt.set("quality", ll_or_null(q ? int_or_none(*q) : std::nullopt));
            break;
        }
        fmt.set("acodec", Value("aac"));
        formats.as_array().push_back(fmt);
    }

    std::vector<Value> v_fmts;
    for (const auto& f : raw_fmts) {
        if (!is_audio_only(f)) v_fmts.push_back(f.deep_copy());
    }
    std::stable_sort(v_fmts.begin(), v_fmts.end(), [](const Value& a, const Value& b) {
        return a.get_number("tbr", 0) < b.get_number("tbr", 0);
    });
    Value v_arr = Value::array({});
    for (auto& f : v_fmts) v_arr.as_array().push_back(f);
    remove_duplicate_formats(v_arr);
    v_fmts = v_arr.as_array();

    std::optional<double> min_abr;
    for (const auto& a : audios) {
        const Value* bitrate = jget(*a.raw, "bitRate");
        if (!bitrate) continue;
        auto abr = float_or_none(*bitrate, 1000);
        if (abr && (!min_abr || *abr < *min_abr)) min_abr = abr;
    }
    for (auto& v_fmt : v_fmts) {
        std::string base = url_basename(jstr(v_fmt, "url").value_or(""));
        size_t dot = base.rfind('.');
        std::string fmt_id = dot == std::string::npos ? base : base.substr(0, dot);
        v_fmt.set("format_id", Value(fmt_id));
        std::optional<long long> quality;
        for (const auto& v : videos) {
            if (v.id != fmt_id) continue;
            const Value* q = jget(*v.raw, "qualityLevel");
            quality = q ? int_or_none(*q) : std::nullopt;
            break;
        }
        v_fmt.set("quality", Value(static_cast<double>(quality.value_or(-1))));
        const Value* tbr = jget(v_fmt, "tbr");
        if (tbr && tbr->is_number())
            v_fmt.set("tbr", Value(tbr->as_number() - min_abr.value_or(0)));
        formats.as_array().push_back(v_fmt);
    }
    return formats;
}

// NiconicoIE._download_comment_data; nullopt == Python's None.
std::optional<Value> nico_download_comments(ExtractContext& ctx, const std::string& video_id,
                                            const Value& api_data) {
    const Value* comment = jget(api_data, "comment");
    const Value* nv = comment ? jget(*comment, "nvComment") : nullptr;
    if (!nv || !nv->is_object()) return std::nullopt;
    auto server = jstr(*nv, "server");
    if (server) server = url_or_none(*server);
    const Value* params = jget(*nv, "params");
    auto thread_key = jstr(*nv, "threadKey");
    if (!server || !thread_key || !params || !params->is_object())
        return std::nullopt;
    Value body = Value::object({
        {"additionals", Value::object({})},
        {"params", *params},
        {"threadKey", Value(*thread_key)},
    });
    std::map<std::string, std::string> headers = kNicoHeaders;
    headers["Content-Type"] = "text/plain;charset=UTF-8";
    return download_json(ctx.fetch, *server + "/v1/threads", video_id,
                         std::string("Failed to download comments"), false,
                         body.dump(), headers, {{"pc", "1"}}, nullptr, ctx.warn);
}

Value nico_heatmap(const std::optional<Value>& comment_data,
                   const std::optional<long long>& duration) {
    if (!comment_data) return Value();
    const Value* data = jget(*comment_data, "data");
    const Value* zone = data ? jget(*data, "voltageZone") : nullptr;
    const Value* heat = zone ? jget(*zone, "heatmap") : nullptr;
    std::vector<double> values;
    if (heat && heat->is_array()) {
        for (const auto& v : heat->as_array()) {
            auto f = float_or_none(v);
            if (f) values.push_back(*f);
        }
    }
    double max_value = values.empty() ? 0 : *std::max_element(values.begin(), values.end());
    if (!duration || *duration == 0 || max_value <= 0) return Value();
    double interval = static_cast<double>(*duration) / values.size();
    Value out = Value::array({});
    for (size_t i = 0; i < values.size(); ++i) {
        out.as_array().push_back(Value::object({
            {"start_time", Value(i * interval)},
            {"end_time", Value(std::min((i + 1) * interval,
                                         static_cast<double>(*duration)))},
            {"value", Value(values[i] / max_value)},
        }));
    }
    return out;
}

Value nico_subtitles(const std::optional<Value>& comment_data) {
    if (!comment_data) return Value();
    Value comments = Value::array({});
    const Value* data = jget(*comment_data, "data");
    const Value* threads = data ? jget(*data, "threads") : nullptr;
    if (threads && threads->is_array()) {
        for (const auto& thread : threads->as_array()) {
            const Value* list = jget(thread, "comments");
            if (!list || !list->is_array()) continue;
            for (const auto& c : list->as_array()) comments.as_array().push_back(c);
        }
    }
    // Python json.dumps(comments) with default separators.
    std::string dumped = comments.dump();
    // Value::dump is compact; re-space like json.dumps for the common
    // separators (approximation: only outside string literals would be
    // exact, so do a tiny scanner).
    std::string spaced;
    bool in_str = false, esc = false;
    for (char c : dumped) {
        if (in_str) {
            spaced += c;
            if (esc) esc = false;
            else if (c == '\\') esc = true;
            else if (c == '"') in_str = false;
            continue;
        }
        if (c == '"') { in_str = true; spaced += c; }
        else if (c == ':') spaced += ": ";
        else if (c == ',') spaced += ", ";
        else spaced += c;
    }
    return Value::object({{"comments", Value::array({Value::object({
        {"ext", Value("json")},
        {"data", Value(spaced)},
    })})}});
}

IE_CLASS(NiconicoIE, "Niconico",
         R"RE(https?://(?:(?:embed|sp|www)\.)?nicovideo\.jp/(?:shorts|watch)/(?P<id>(?:[a-z]{2})?\d+))RE")
    std::string video_id = match_id(url).value_or("");
    // is_logged_in is always false (no cookies): guest path. The
    // geo_verification_headers() are empty without a geo-bypass IP.
    long long now_ms = static_cast<long long>(std::time(nullptr)) * 1000;
    char track[64];
    std::snprintf(track, sizeof(track), "AAAAAAAAAA_%lld", now_ms);
    // expected_status=[400, 404]: the fetcher has no status codes, so
    // an error body must arrive as a successful fetch (as in tests).
    auto api_resp = ctx.json(
        "https://www.nicovideo.jp/api/watch/v3_guest/" + video_id, video_id, true,
        std::string("Unable to fetch data"), {{"actionTrackId", track}}, kNicoHeaders);
    if (!api_resp) throw ExtractorError("Unable to fetch data", false, "", video_id);
    const Value* data_ptr = jget(*api_resp, "data");
    Value api_data = (data_ptr && data_ptr->is_object()) ? *data_ptr : Value::object({});
    auto scheduled_time = jstr(api_data, "publishScheduledAt");
    const Value* meta = jget(*api_resp, "meta");
    std::optional<long long> status;
    if (meta) {
        const Value* s = jget(*meta, "status");
        if (s && s->is_number()) status = static_cast<long long>(s->as_number());
    }

    if (!status || *status != 200) {
        static const std::map<std::string, std::map<std::string, std::string>> kErrorMap = {
            {"FORBIDDEN", {
                {"ADMINISTRATOR_DELETE_VIDEO", "Video unavailable, possibly removed by admins"},
                {"CHANNEL_MEMBER_ONLY", "Channel members only"},
                {"DELETED_CHANNEL_VIDEO", "Video unavailable, channel was closed"},
                {"DELETED_COMMUNITY_VIDEO", "Video unavailable, community deleted or missing"},
                {"DEFAULT", "Page unavailable, check the URL"},
                {"HARMFUL_VIDEO", "Sensitive content, login required"},
                {"HIDDEN_VIDEO", "Video unavailable, set to private"},
                {"NOT_ALLOWED", "No permission"},
                {"PPV_VIDEO", "PPV video, payment information required"},
                {"PREMIUM_ONLY", "Premium members only"},
            }},
            {"INVALID_PARAMETER", {{"DEFAULT", "Video unavailable, may not exist or was deleted"}}},
            {"MAINTENANCE", {{"DEFAULT", "Maintenance is in progress"}}},
            {"NOT_FOUND", {
                {"DEFAULT", "Video unavailable, may not exist or was deleted"},
                {"RIGHT_HOLDER_DELETE_VIDEO", "Removed by rights-holder request"},
            }},
            {"UNAUTHORIZED", {{"DEFAULT", "Invalid session, re-login required"}}},
            {"UNKNOWN", {{"DEFAULT", "Failed to fetch content"}}},
        };
        std::string err_code = meta ? to_upper(jstr(*meta, "errorCode").value_or("")) : "";
        auto reason_code = jstr(api_data, "reasonCode");
        std::optional<std::string> err_msg;
        auto code_it = kErrorMap.find(err_code);
        if (code_it != kErrorMap.end()) {
            if (reason_code) {
                auto it = code_it->second.find(*reason_code);
                if (it != code_it->second.end()) err_msg = it->second;
            }
            if (!err_msg) {
                auto it = code_it->second.find("DEFAULT");
                if (it != code_it->second.end()) err_msg = it->second;
            }
        }
        if (reason_code && (*reason_code == "DOMESTIC_VIDEO" ||
                            *reason_code == "HIGH_RISK_COUNTRY_VIDEO")) {
            throw GeoRestrictedError(
                "This video is not available from your location due to geo restriction",
                {"JP"});
        } else if (reason_code && *reason_code == "HARMFUL_VIDEO") {
            const Value* viewer = jget(api_data, "viewer");
            auto allow = viewer ? jbool(*viewer, "allowSensitiveContents") : std::nullopt;
            if (allow && !*allow) {
                err_msg = "Sensitive content, adjust display settings to watch";
            } else {
                raise_login_required_g31(err_msg.value_or("Sensitive content, login required"), true);
            }
        } else if (reason_code && *reason_code == "HIDDEN_VIDEO" && scheduled_time) {
            err_msg = "This content is scheduled to be released at " + *scheduled_time;
        } else if (reason_code &&
                   (*reason_code == "CHANNEL_MEMBER_ONLY" ||
                    *reason_code == "HIDDEN_VIDEO" || *reason_code == "PPV_VIDEO" ||
                    *reason_code == "PREMIUM_ONLY")) {
            raise_login_required_g31(err_msg.value_or("Login required"), true);
        }
        if (err_msg) throw ExtractorError(*err_msg, true);
        if (status && *status >= 500)
            throw ExtractorError("Service temporarily unavailable", true);
        throw ExtractorError("API returned error status " +
                             (status ? std::to_string(*status) : std::string("None")));
    }

    const Value* payment = jget(api_data, "payment");
    const Value* pay_video = payment ? jget(*payment, "video") : nullptr;
    std::optional<bool> needs_auth, needs_subscription, needs_premium;
    if (pay_video) {
        auto cont = jbool(*pay_video, "isContinuationBenefit");
        auto ppv = jbool(*pay_video, "isPpv");
        // Python traverse any: first present bool wins.
        if (cont) needs_auth = cont;
        else if (ppv) needs_auth = ppv;
        needs_subscription = jbool(*pay_video, "isAdmission");
        needs_premium = jbool(*pay_video, "isPremium");
    }
    std::string avail = availability(std::nullopt, needs_premium, needs_subscription,
                                     needs_auth)
                            .value_or("public");

    auto formats = nico_extract_formats(ctx, api_data, video_id);
    static const std::map<std::string, std::string> kStatusMap = {
        {"needs_auth", "PPV video, payment information required"},
        {"premium_only", "Premium members only"},
        {"subscriber_only", "Channel members only"},
    };
    auto status_it = kStatusMap.find(avail);
    if ((!formats || formats->as_array().empty()) && status_it != kStatusMap.end()) {
        // metadata_available=True: ignore_no_formats_error /
        // wait_for_video downgrade this to a warning in Python.
        if (param_truthy(ctx, "ignore_no_formats_error") ||
            param_truthy(ctx, "wait_for_video")) {
            if (ctx.warn) ctx.warn(status_it->second);
        } else {
            raise_login_required_g31(status_it->second, true);
        }
    }

    const Value* video = jget(api_data, "video");
    std::optional<long long> duration;
    if (video) {
        const Value* d = jget(*video, "duration");
        duration = d ? int_or_none(*d) : std::nullopt;
    }
    auto comment_data = nico_download_comments(ctx, video_id, api_data);

    Value info = Value::object({});
    info.set("availability", Value(avail));
    info.set("display_id", Value(video_id));
    info.set("duration", ll_or_null(duration));
    info.set("formats", formats ? *formats : Value());
    // genres: traverse (genre, label, str, filter, all, filter)
    {
        Value genres = Value::array({});
        const Value* genre = jget(api_data, "genre");
        auto label = genre ? jstr(*genre, "label") : std::nullopt;
        if (label && !label->empty()) genres.as_array().push_back(Value(*label));
        info.set("genres", genres);
    }
    info.set("heatmap", nico_heatmap(comment_data, duration));
    info.set("release_timestamp",
             scheduled_time ? ll_or_null(parse_iso8601(*scheduled_time)) : Value());
    info.set("subtitles", nico_subtitles(comment_data));
    {
        Value tags = Value::array({});
        const Value* tag = jget(api_data, "tag");
        const Value* items = tag ? jget(*tag, "items") : nullptr;
        if (items && items->is_array()) {
            for (const auto& item : items->as_array()) {
                auto name = jstr(item, "name");
                if (name && !name->empty()) tags.as_array().push_back(Value(*name));
            }
        }
        info.set("tags", tags);
    }
    {
        static const std::vector<std::string> kThumbPrefs = {
            "url", "middleUrl", "largeUrl", "player", "ogp", "short"};
        Value thumbs = Value::array({});
        const Value* thumb = video ? jget(*video, "thumbnail") : nullptr;
        if (thumb && thumb->is_object()) {
            for (const auto& [key, val] : thumb->as_object()) {
                if (!val.is_string()) continue;
                auto thumb_url = url_or_none(val.as_string());
                if (!thumb_url) continue;
                Value t = Value::object({
                    {"ext", Value("jpg")},
                    {"id", Value(key)},
                    {"preference", Value(qualities_quality(kThumbPrefs, key))},
                    {"url", Value(*thumb_url)},
                });
                for (const auto& [rk, rv] : parse_resolution(*thumb_url, true))
                    t.set(rk, Value(static_cast<double>(rv)));
                thumbs.as_array().push_back(t);
            }
        }
        info.set("thumbnails", thumbs);
    }
    // channel/owner: first of ('channel', 'owner') that is a dict.
    {
        const Value* owner = jget(api_data, "channel");
        if (!owner || !owner->is_object() || owner->as_object().empty())
            owner = jget(api_data, "owner");
        if (owner && owner->is_object()) {
            auto name = jstr(*owner, "name");
            if (!name) name = jstr(*owner, "nickname");
            auto oid = jstr_or_num(*owner, "id");
            if (name) {
                info.set("channel", Value(*name));
                info.set("uploader", Value(*name));
            }
            if (oid) {
                info.set("channel_id", Value(*oid));
                info.set("uploader_id", Value(*oid));
            }
        }
    }
    if (video) {
        if (auto id = jstr_or_num(*video, "id")) info.set("id", Value(*id));
        if (auto title = jstr(*video, "title")) info.set("title", Value(*title));
        auto desc = jstr(*video, "description");
        if (desc) {
            auto clean = clean_html(*desc);
            if (clean && !clean->empty()) info.set("description", Value(*clean));
        }
        auto registered = jstr(*video, "registeredAt");
        if (registered)
            info.set("timestamp", ll_or_null(parse_iso8601(*registered)));
        const Value* count = jget(*video, "count");
        if (count) {
            auto get_count = [&count](const char* key) {
                const Value* v = jget(*count, key);
                return ll_or_null(v ? int_or_none(*v) : std::nullopt);
            };
            info.set("comment_count", get_count("comment"));
            info.set("like_count", get_count("like"));
            info.set("view_count", get_count("view"));
        }
    }
    return info;
IE_END

// ---- NiconicoPlaylistBaseIE subclasses ----
// Python entries are an OnDemandPagedList (lazy); the C++ port fetches
// pages eagerly until a short page, materializing the same entries.

Value nico_parse_owner(const Value& item) {
    Value out = Value::object({});
    const Value* owner = jget(item, "owner");
    if (!owner || !owner->is_object()) {
        out.set("uploader", Value());
        out.set("uploader_id", Value());
        return out;
    }
    auto name = jstr(*owner, "name");
    if (!name) {
        const Value* user = jget(*owner, "user");
        if (user) name = jstr(*user, "nickname");
    }
    out.set("uploader", str_or_null(name));
    // traverse (owner, id, {str}): only a real string counts here.
    out.set("uploader_id", str_or_null(jstr(*owner, "id")));
    return out;
}

using NicoCallApi = std::function<Value(ExtractContext&, const std::string&,
                                        const std::map<std::string, std::string>&)>;

Value nico_playlist_entries(ExtractContext& ctx, const std::string& list_id,
                            const NicoCallApi& call_api) {
    const int kPageSize = 100;
    Value entries = Value::array({});
    for (int page = 1;; ++page) {
        Value resp = call_api(ctx, list_id,
                              {{"page", std::to_string(page)},
                               {"pageSize", std::to_string(kPageSize)}});
        const Value* items = jget(resp, "items");
        size_t yielded = 0;
        if (items && items->is_array()) {
            for (const auto& item : items->as_array()) {
                // traverse (items, ..., ('video', None)): the 'video'
                // sub-dict when present, else the item itself.
                const Value* video = jget(item, "video");
                const Value& v = (video && video->is_object()) ? *video : item;
                auto vid = jstr(v, "id");
                if (!vid || vid->empty()) continue;
                const Value* count = jget(v, "count");
                auto get_count = [&count](const char* key) {
                    const Value* c = count ? jget(*count, key) : nullptr;
                    return ll_or_null(c ? int_or_none(*c) : std::nullopt);
                };
                Value entry = Value::object({});
                entry.set("_type", Value("url"));
                entry.set("id", Value(*vid));
                entry.set("title", jval_or_null(jget(v, "title")));
                entry.set("url", Value("https://www.nicovideo.jp/watch/" + *vid));
                entry.set("description", jval_or_null(jget(v, "shortDescription")));
                const Value* dur = jget(v, "duration");
                entry.set("duration", ll_or_null(dur ? int_or_none(*dur) : std::nullopt));
                entry.set("view_count", get_count("view"));
                entry.set("comment_count", get_count("comment"));
                // traverse (thumbnail, (nHdUrl, largeUrl, listingUrl,
                // url)) collects every present alternative into a list.
                Value thumbs = Value::array({});
                const Value* thumb = jget(v, "thumbnail");
                if (thumb) {
                    for (const char* key : {"nHdUrl", "largeUrl", "listingUrl", "url"}) {
                        if (auto u = jstr(*thumb, key))
                            thumbs.as_array().push_back(Value(*u));
                    }
                }
                entry.set("thumbnail", thumbs.as_array().empty() ? Value() : thumbs);
                entry.set("ie_key", Value("Niconico"));
                Value owner = nico_parse_owner(v);
                entry.set("uploader", jval_or_null(owner.find("uploader")));
                entry.set("uploader_id", jval_or_null(owner.find("uploader_id")));
                entries.as_array().push_back(entry);
                ++yielded;
            }
        }
        if (static_cast<int>(yielded) < kPageSize) break;
    }
    return entries;
}

Value nico_api_json(ExtractContext& ctx, const std::string& url,
                    const std::string& list_id,
                    const std::map<std::string, std::string>& query) {
    std::map<std::string, std::string> headers = kNicoHeaders;
    headers["X-Niconico-Language"] = "en-us";
    auto resp = ctx.json(url, list_id, true, std::nullopt, query, headers);
    if (!resp) throw ExtractorError("Unable to download API JSON");
    return *resp;
}

Value playlist_with_owner(const Value& entries, const std::string& list_id,
                          const std::optional<std::string>& title,
                          const std::optional<std::string>& description,
                          const Value& owner_source) {
    Value extra = nico_parse_owner(owner_source);
    return playlist_result(entries, list_id, title, description, false, extra);
}

IE_CLASS(NiconicoPlaylistIE, "NiconicoPlaylist",
         R"RE(https?://(?:(?:www\.|sp\.)?nicovideo\.jp|nico\.ms)/(?:user/\d+/)?(?:my/)?mylist/(?:#/)?(?P<id>\d+))RE")
    std::string list_id = match_id(url).value_or("");
    auto call_api = [](ExtractContext& c, const std::string& id,
                       const std::map<std::string, std::string>& query) {
        Value resp = nico_api_json(c, "https://nvapi.nicovideo.jp/v2/mylists/" + id,
                                   id, query);
        const Value* data = jget(resp, "data");
        const Value* mylist = data ? jget(*data, "mylist") : nullptr;
        if (!mylist) throw ExtractorError("Unable to extract mylist data");
        return *mylist;
    };
    Value mylist = call_api(ctx, list_id, {{"pageSize", "1"}});
    Value entries = nico_playlist_entries(ctx, list_id, call_api);
    return playlist_with_owner(entries, list_id, jstr(mylist, "name"),
                               jstr(mylist, "description"), mylist);
IE_END

IE_CLASS(NiconicoSeriesIE, "NiconicoSeries",
         R"RE(https?://(?:(?:www\.|sp\.)?nicovideo\.jp(?:/user/\d+)?|nico\.ms)/series/(?P<id>\d+))RE")
    std::string list_id = match_id(url).value_or("");
    auto call_api = [](ExtractContext& c, const std::string& id,
                       const std::map<std::string, std::string>& query) {
        Value resp = nico_api_json(c, "https://nvapi.nicovideo.jp/v2/series/" + id,
                                   id, query);
        const Value* data = jget(resp, "data");
        if (!data) throw ExtractorError("Unable to extract series data");
        return *data;
    };
    Value data = call_api(ctx, list_id, {{"pageSize", "1"}});
    const Value* detail = jget(data, "detail");
    Value series = detail ? *detail : Value::object({});
    Value entries = nico_playlist_entries(ctx, list_id, call_api);
    return playlist_with_owner(entries, list_id, jstr(series, "title"),
                               jstr(series, "description"), series);
IE_END

IE_CLASS(NiconicoHistoryIE, "NiconicoHistory",
         R"RE(https?://(?:www\.|sp\.)?nicovideo\.jp/my/(?P<id>history(?:/like)?))RE")
    std::string list_id = match_id(url).value_or("");
    auto call_api = [](ExtractContext& c, const std::string& id,
                       const std::map<std::string, std::string>& query) {
        std::string path = id == "history/like" ? "likes" : "watch/history";
        Value resp = nico_api_json(
            c, "https://nvapi.nicovideo.jp/v1/users/me/" + path, id, query);
        const Value* data = jget(resp, "data");
        if (!data) throw ExtractorError("Unable to extract history data");
        return *data;
    };
    Value mylist;
    try {
        mylist = call_api(ctx, list_id, {{"pageSize", "1"}});
    } catch (const ExtractorError&) {
        // Python maps only an HTTP 401 to the login error and re-raises
        // the rest; the C++ fetcher carries no status code, so any
        // failure of this cookies-required endpoint is reported as the
        // login error.
        raise_login_required_g31("You have to be logged in to get your history", false);
    }
    Value entries = nico_playlist_entries(ctx, list_id, call_api);
    return playlist_with_owner(entries, list_id, std::nullopt, std::nullopt, mylist);
IE_END

// ---- NicovideoSearchBaseIE subclasses ----

// _entries: pages until a page with no data-video-id results. When
// query already carries 'page', only that page is fetched. Entries are
// collected eagerly; limit >= 0 stops early (Python: islice).
std::vector<Value> nico_search_entries(ExtractContext& ctx, const std::string& url,
                                       const std::optional<std::string>& item_id,
                                       std::map<std::string, std::string> query,
                                       long long limit) {
    std::vector<Value> out;
    bool single_page = query.count("page") > 0;
    for (long long page = single_page ? std::stoll(query["page"]) : 1;; ++page) {
        query["page"] = std::to_string(page);
        auto webpage = ctx.webpage(url, item_id, true, std::nullopt, query);
        if (!webpage) throw ExtractorError("Unable to download search page");
        // Python: re.findall(r'(?<=data-video-id=)["\']?(?P<videoid>.*?)(?=["\'])')
        // Lookbehind/lookahead are not expressible in PyRegex; the
        // equivalent capture below requires a quoted id (unquoted ids
        // up to the next quote are approximated by [^"'\s>]+).
        auto matches = findall_regex(
            R"RE(data-video-id=["']?([^"'\s>]+)["'])RE", *webpage);
        if (matches.empty()) break;
        for (const auto& m : matches) {
            if (m.size() < 2 || m[1].empty()) continue;
            out.push_back(url_result("https://www.nicovideo.jp/watch/" + m[1],
                                     std::string("Niconico"), m[1]));
            if (limit >= 0 && static_cast<long long>(out.size()) >= limit)
                return out;
        }
        if (single_page) break;
    }
    return out;
}

class NicovideoSearchIE : public SearchInfoExtractor {
public:
    std::string ie_key() const override { return "NicovideoSearch"; }
    std::string search_key() const override { return "nicosearch"; }
    std::vector<Value> search_results(const std::string& query, ExtractContext& ctx,
                                      long long limit) override {
        return nico_search_entries(
            ctx, "https://www.nicovideo.jp/search/" + query, query, {}, limit);
    }
};

IE_CLASS(NicovideoSearchURLIE, "NicovideoSearchURL",
         R"RE(https?://(?:www\.)?nicovideo\.jp/search/(?P<id>[^?#&]+)?)RE")
    auto query = match_id(url);
    auto entries = nico_search_entries(ctx, url, query, {}, -1);
    Value arr = Value::array({});
    for (auto& e : entries) arr.as_array().push_back(e);
    return playlist_result(arr, query, query);
IE_END

// NicovideoSearchDateIE: date-range bisection. Dates are handled as
// days since epoch (UTC); Python uses local today for the end date.
struct DateYmd { int y, m, d; };
long long days_from_civil(int y, int m, int d) {
    y -= m <= 2;
    long long era = (y >= 0 ? y : y - 399) / 400;
    unsigned yoe = static_cast<unsigned>(y - era * 400);
    unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<long long>(doe) - 719468;
}
DateYmd civil_from_days(long long z) {
    z += 719468;
    long long era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = static_cast<unsigned>(z - era * 146097);
    unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    long long y = static_cast<long long>(yoe) + era * 400;
    unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    unsigned mp = (5 * doy + 2) / 153;
    unsigned d = doy - (153 * mp + 2) / 5 + 1;
    unsigned m = mp + (mp < 10 ? 3 : -9);
    return {static_cast<int>(y + (m <= 2)), static_cast<int>(m),
            static_cast<int>(d)};
}
std::string date_str(long long days) {
    DateYmd t = civil_from_days(days);
    char buf[16];
    std::snprintf(buf, sizeof(buf), "%04d-%02d-%02d", t.y, t.m, t.d);
    return buf;
}

class NicovideoSearchDateIE : public SearchInfoExtractor {
public:
    std::string ie_key() const override { return "NicovideoSearchDate"; }
    std::string search_key() const override { return "nicosearchdate"; }
    std::vector<Value> search_results(const std::string& query, ExtractContext& ctx,
                                      long long limit) override {
        std::string url = "https://www.nicovideo.jp/search/" + query;
        long long start = days_from_civil(2007, 1, 1);
        long long end = static_cast<long long>(std::time(nullptr)) / 86400;
        std::vector<Value> out;
        entries(ctx, url, query, start, end, limit, out);
        return out;
    }

private:
    static constexpr long long kResultsPerPage = 32;
    static constexpr long long kMaxPages = 50;

    std::vector<Value> entries_for_date(ExtractContext& ctx, const std::string& url,
                                        const std::string& item_id, long long start,
                                        long long end,
                                        std::optional<long long> page_num,
                                        long long limit) {
        std::map<std::string, std::string> query = {
            {"start", date_str(start)},
            {"end", date_str(end)},
            {"sort", "f"},
            {"order", "d"},
        };
        if (page_num) query["page"] = std::to_string(*page_num);
        return nico_search_entries(ctx, url, item_id, query, limit);
    }

    void entries(ExtractContext& ctx, const std::string& url,
                 const std::string& item_id, long long start, long long end,
                 long long limit, std::vector<Value>& out) {
        if (limit >= 0 && static_cast<long long>(out.size()) >= limit) return;
        // If the last page is full, bisect the date interval.
        auto last_page = entries_for_date(ctx, url, item_id, start, end,
                                          kMaxPages, -1);
        if (static_cast<long long>(last_page.size()) == kResultsPerPage &&
            start != end) {
            long long midpoint = start + (end - start) / 2;
            entries(ctx, url, item_id, midpoint, end, limit, out);
            entries(ctx, url, item_id, start, midpoint, limit, out);
        } else {
            if (ctx.screen) {
                ctx.screen(item_id + ": Downloading results from " +
                           date_str(start) + " to " + date_str(end));
            }
            long long remaining =
                limit < 0 ? -1 : limit - static_cast<long long>(out.size());
            auto page_entries =
                entries_for_date(ctx, url, item_id, start, end, std::nullopt,
                                 remaining);
            out.insert(out.end(), page_entries.begin(), page_entries.end());
        }
    }
};

IE_CLASS(NicovideoTagURLIE, "NicovideoTagURL",
         R"RE(https?://(?:www\.)?nicovideo\.jp/tag/(?P<id>[^?#&]+)?)RE")
    auto query = match_id(url);
    auto entries = nico_search_entries(ctx, url, query, {}, -1);
    Value arr = Value::array({});
    for (auto& e : entries) arr.as_array().push_back(e);
    return playlist_result(arr, query, query);
IE_END

// ---- NiconicoUserIE ----

IE_CLASS(NiconicoUserIE, "NiconicoUser",
         R"RE(https?://(?:www\.)?nicovideo\.jp/user/(?P<id>\d+)(?:/video)?/?(?:$|[#?]))RE")
    std::string list_id = match_id(url).value_or("");
    const int kPageSize = 100;
    Value entries = Value::array({});
    long long total_count = 1, count = 0;
    for (int page_num = 0; count < total_count; ++page_num) {
        std::string api_url =
            "https://nvapi.nicovideo.jp/v2/users/" + list_id +
            "/videos?sortKey=registeredAt&sortOrder=desc&pageSize=" +
            std::to_string(kPageSize) + "&page=" + std::to_string(page_num + 1);
        auto resp = ctx.json(api_url, list_id, true, std::nullopt, {}, kNicoHeaders);
        if (!resp) throw ExtractorError("Unable to download JSON metadata");
        const Value* data = jget(*resp, "data");
        if (!data) throw ExtractorError("Unable to extract user video data");
        if (page_num == 0) {
            const Value* total = jget(*data, "totalCount");
            auto parsed = total ? int_or_none(*total) : std::nullopt;
            // Python: total_count = int_or_none(...) may become None and
            // then crash on comparison; treat missing as 0 here.
            total_count = parsed.value_or(0);
        }
        const Value* items = jget(*data, "items");
        if (items && items->is_array()) {
            for (const auto& entry : items->as_array()) {
                ++count;
                const Value* essential = jget(entry, "essential");
                auto vid = essential ? jstr_or_num(*essential, "id") : std::nullopt;
                entries.as_array().push_back(url_result(
                    "https://www.nicovideo.jp/watch/" + vid.value_or(""),
                    std::string("Niconico")));
            }
        }
        if (!items || !items->is_array() || items->as_array().empty()) break;
    }
    return playlist_result(entries, list_id);
IE_END

// ---- NiconicoLiveIE ----
// Deviation: the WebSocket negotiation (startWatching -> stream uri /
// qualities / cookies) and the resulting niconico_live formats are NOT
// ported - the injected fetcher is HTTP request/response only and
// there is no WebSocket client in the public core API. The page-level
// checks Python performs before connecting (error message element,
// age_auth login gate, embedded-data / websocket URL presence) are
// ported; a page that passes them raises the deviation error below
// instead of returning formats. Cookie setting is likewise skipped.
IE_CLASS(NiconicoLiveIE, "NiconicoLive",
         R"RE(https?://(?:sp\.)?live2?\.nicovideo\.jp/(?:watch|gate)/(?P<id>lv\d+))RE")
    std::string video_id = match_id(url).value_or("");
    // expected_status=404: no status codes in the fetcher (see above).
    auto resp = request_webpage(ctx.fetch, url, video_id);
    if (!resp) throw ExtractorError("Unable to download webpage");
    std::string webpage = resp->content;
    if (auto err = get_element_by_class("message", webpage)) {
        auto clean = clean_html(*err);
        if (clean && !clean->empty()) throw ExtractorError(*clean, true);
    }
    bool age_limit = contains(resp->final_url, "age_auth");
    if (age_limit) {
        // is_logged_in is always false (no cookies), so Python's
        // age-verification branch is unreachable here.
        raise_login_required_g31(
            "Login is required to access age-restricted content", true);
    }
    Value embedded = Value::object({});
    if (auto script = get_element_html_by_id("embedded-data", webpage)) {
        // get_element_html_by_id returns inner HTML; the attributes are
        // on the opening tag, so re-scan for it.
        auto tag = rx_opt(ctx, {R"RE(<script[^>]+id=["']embedded-data["'][^>]*>)RE"},
                          webpage, "embedded data");
        if (tag) {
            Value attrs = extract_attributes(*tag);
            auto props = jstr(attrs, "data-props");
            if (props) {
                auto parsed = parse_json_ie(*props, video_id, nullptr, false);
                if (parsed && parsed->is_object()) embedded = *parsed;
            }
        }
        (void)script;
    }
    const Value* site = jget(embedded, "site");
    const Value* relive = site ? jget(*site, "relive") : nullptr;
    auto ws_url = relive ? jstr(*relive, "webSocketUrl") : std::nullopt;
    if (ws_url) ws_url = url_or_none(*ws_url);
    if (!ws_url) throw ExtractorError("Unable to extract websocket URL");
    auto frontend_id = site ? jstr_or_num(*site, "frontendId") : std::nullopt;
    std::string full_ws_url = update_url_query(
        *ws_url, {{"frontend_id", {frontend_id.value_or("9")}}});
    throw ExtractorError(
        "NiconicoLive WebSocket stream negotiation is not ported "
        "(websocket URL: " + full_ws_url + ")");
IE_END

// ---- NiconicoChannelIE ----
// Python _VALID_URL is a list of two patterns; the branches use
// distinct group names here because PyRegex names must be unique.
IE_CLASS(NiconicoChannelIE, "NiconicoChannel",
         R"RE(https?://ch\.nicovideo\.jp/(?:(?P<id>[\w-]+)/(?P<type>video)/?(?P<slug>continuation|member|pay|so\d{8})?(?:[/?#]|$)|(?P<type_s>search)/(?P<id_s>[^/?#]+)))RE")
    auto m = match_valid_url(url);
    bool is_search = m.first.count("type_s") > 0;
    std::string display_id = url_unquote(
        is_search ? m.first.at("id_s") : m.first.at("id"));
    std::string playlist_type = is_search ? "search" : m.first.at("type");

    std::optional<std::string> keyword;
    int page_size = 20;
    if (playlist_type == "search") {
        keyword = display_id;
        page_size = 32;
    } else {
        auto slug_it = m.first.find("slug");
        if (slug_it != m.first.end() && starts_with(slug_it->second, "so")) {
            return url_result("https://www.nicovideo.jp/watch/" + slug_it->second,
                              std::string("Niconico"));
        }
    }

    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    // channel_name: find_element(cls='channel_name') > a[href], trim '/'
    std::optional<std::string> channel_name;
    if (auto div = get_element_html_by_class("channel_name", *webpage)) {
        auto href = rx_group_opt(ctx, {R"RE(<a[^>]+href=["']([^"']+)["'])RE"},
                                 *div, "channel name");
        if (href) {
            std::string name = *href;
            size_t begin = name.find_first_not_of('/');
            size_t end = name.find_last_not_of('/');
            if (begin != std::string::npos)
                channel_name = name.substr(begin, end - begin + 1);
        }
    }
    SearchOpts og_opts;
    og_opts.fatal = false;
    og_opts.warn = ctx.warn;
    auto site_name = og_search_property({"site_name"}, *webpage, std::nullopt, og_opts);

    auto fetch_page = [&ctx, &url, &display_id](int page) {
        // page is 0-based here; Python increments before downloading.
        auto page_web = ctx.webpage(url, display_id, true, std::nullopt,
                                    {{"page", std::to_string(page + 1)}});
        std::vector<Value> out;
        if (!page_web) return out;
        for (const auto& tag : get_elements_html_by_class("watchLink", *page_web)) {
            Value attrs = extract_attributes(tag);
            auto href = jstr(attrs, "href");
            if (!href) continue;
            auto href_url = url_or_none(*href);
            if (!href_url) continue;
            out.push_back(url_result(*href_url, std::string("Niconico")));
        }
        return out;
    };

    Value entries = Value::array({});
    // parse_qs(url) page: last value wins.
    std::optional<long long> page_param;
    {
        QueryParams qs = parse_qs(url);
        const std::vector<std::string>* pages = qs.get("page");
        if (pages && !pages->empty())
            page_param = int_or_none(Value(pages->back()));
    }
    if (page_param) {
        for (auto& e : fetch_page(static_cast<int>(*page_param) - 1))
            entries.as_array().push_back(e);
    } else {
        // OnDemandPagedList (lazy) in Python; eager until a short page.
        for (int page = 0;; ++page) {
            auto page_entries = fetch_page(page);
            size_t n = page_entries.size();
            for (auto& e : page_entries) entries.as_array().push_back(e);
            if (static_cast<int>(n) < page_size) break;
        }
    }
    std::string title = join_nonempty({site_name, keyword}, " - ");
    return playlist_result(
        entries, channel_name,
        title.empty() ? std::nullopt : std::optional<std::string>(title));
IE_END

// ================= npo.py =================

// ---- NPOIE ----
// Python suitable() excludes NPOLive/NPORadio/NPORadioFragment URLs;
// InfoExtractor::suitable is not virtual in the C++ port, so those
// three are registered before NPO instead (see register function).
// The XSRF cookie header is omitted (no cookie jar); Python sends
// x-xsrf-token: None in that case, which requests drops.
IE_CLASS(NPOIE, "NPO",
         R"RE((?:npo:|https?://(?:www\.)?(?:npo\.nl/(?:[^/]+/)*|(?:ntr|npostart)\.nl/(?:[^/]+/){2,}|omroepwnl\.nl/video/fragment/[^/]+__|(?:zapp|npo3)\.nl/(?:[^/]+/){2,}))(?P<id>[^/?#]+))RE")
    std::string video_id = match_id(url).value_or("");
    Value player;
    // netloc check: www.ntr.nl / ntr.nl
    bool is_ntr = contains(url, "://www.ntr.nl/") || contains(url, "://ntr.nl/");
    if (is_ntr) {
        static std::mt19937 rng{std::random_device{}()};
        int element_id = std::uniform_int_distribution<int>(0, 999)(rng);
        auto resp = ctx.json(
            "https://www.ntr.nl/ajax/player/embed/" + video_id, video_id, true,
            std::nullopt,
            {{"parameters[elementId]", "npo" + std::to_string(element_id)},
             {"parameters[sterReferralUrl]", url},
             {"parameters[autoplay]", "0"}});
        if (!resp) throw ExtractorError("Unable to download player JSON");
        player = *resp;
    } else {
        request_webpage(ctx.fetch, "https://www.npostart.nl/api/token", video_id,
                        std::string("Downloading token"), true, std::nullopt,
                        {{"Referer", url}, {"X-Requested-With", "XMLHttpRequest"}});
        auto post = urlencode_postdata({
            {"autoplay", {"0"}},
            {"share", {"1"}},
            {"pageUrl", {url}},
            {"hasAdConsent", {"0"}},
        });
        std::string body(post.begin(), post.end());
        auto resp = download_json(
            ctx.fetch, "https://www.npostart.nl/player/" + video_id, video_id,
            std::string("Downloading player JSON"), true, body, {}, {},
            nullptr, ctx.warn);
        if (!resp) throw ExtractorError("Unable to download player JSON");
        player = *resp;
    }
    auto player_token = jstr_or_num(player, "token");
    if (!player_token) throw ExtractorError("Unable to extract player token");

    bool drm = false;
    std::set<std::string> format_urls;
    Value formats = Value::array({});
    for (const char* profile : {"hls", "dash-widevine", "dash-playready", "smooth"}) {
        // endpoint requires POST (data=b'')
        auto streams = download_json(
            ctx.fetch,
            "https://start-player.npo.nl/video/" + video_id + "/streams",
            video_id, std::nullopt, false, std::string(""), {},
            {{"profile", profile},
             {"quality", "npoplus"},
             {"tokenId", *player_token},
             {"streamType", "broadcast"}},
            nullptr, ctx.warn);
        if (!streams) continue;
        const Value* stream = jget(*streams, "stream");
        if (!stream || !stream->is_object()) continue;
        auto stream_url = jstr(*stream, "src");
        if (stream_url) stream_url = url_or_none(*stream_url);
        if (!stream_url || format_urls.count(*stream_url)) continue;
        format_urls.insert(*stream_url);
        if ((jget(*stream, "protection") &&
             !jget(*stream, "protection")->is_null()) ||
            (jget(*stream, "keySystemOptions") &&
             !jget(*stream, "keySystemOptions")->is_null())) {
            drm = true;
            continue;
        }
        auto stream_type = jstr(*stream, "type");
        auto stream_ext = determine_ext(*stream_url, std::nullopt);
        if ((stream_type && *stream_type == "application/dash+xml") ||
            (stream_ext && *stream_ext == "mpd")) {
            ManifestOpts o;
            o.mpd_id = std::string("dash");
            o.fatal = false;
            for (auto& f : ctx.mpd_formats(*stream_url, video_id, o))
                formats.as_array().push_back(f);
        } else if ((stream_type &&
                    *stream_type == "application/vnd.apple.mpegurl") ||
                   (stream_ext && *stream_ext == "m3u8")) {
            M3u8Opts o;
            o.ext = std::string("mp4");
            o.entry_protocol = "m3u8_native";
            o.m3u8_id = std::string("hls");
            o.fatal = false;
            for (auto& f : ctx.m3u8_formats(*stream_url, video_id, o))
                formats.as_array().push_back(f);
        } else if (rx_opt(ctx, {R"RE(\.isml?/Manifest)RE"}, *stream_url,
                          "ism manifest")) {
            ManifestOpts o;
            o.ism_id = std::string("mss");
            o.fatal = false;
            for (auto& f : ctx.ism_formats(*stream_url, video_id, o))
                formats.as_array().push_back(f);
        } else {
            formats.as_array().push_back(
                Value::object({{"url", Value(*stream_url)}}));
        }
    }

    if (formats.as_array().empty() && drm &&
        !param_truthy(ctx, "allow_unplayable_formats")) {
        // report_drm -> raise_no_formats(expected=True); the
        // ignore_no_formats_error downgrade is not ported here.
        throw ExtractorError(video_id + ": This video is DRM protected", true);
    }

    Value info = Value::object({
        {"id", Value(video_id)},
        {"title", Value(video_id)},
        {"formats", formats},
    });

    auto embed_url = jstr(player, "embedUrl");
    if (embed_url) embed_url = url_or_none(*embed_url);
    if (embed_url) {
        auto webpage = ctx.webpage(*embed_url, video_id, false);
        if (webpage) {
            auto video_json = rx_group_opt(
                ctx, {R"RE(\bvideo\s*=\s*({.+?})\s*;)RE"}, *webpage, "video");
            // Python search is not DOTALL here; .+? stays on one line.
            Value video = Value::object({});
            if (video_json) {
                auto parsed = parse_json_ie(*video_json, video_id, nullptr, true);
                if (parsed) video = *parsed;
            }
            if (video.is_object() && !video.as_object().empty()) {
                auto title = jstr(video, "episodeTitle");
                Value subtitles = Value::object({});
                const Value* subs_list = jget(video, "subtitles");
                if (subs_list && subs_list->is_array()) {
                    for (const auto& cc : subs_list->as_array()) {
                        auto cc_url = jstr(cc, "src");
                        if (cc_url) cc_url = url_or_none(*cc_url);
                        if (!cc_url) continue;
                        std::string lang = jstr(cc, "language").value_or("");
                        if (lang.empty()) lang = "nl";
                        Value* existing = subtitles.find(lang);
                        if (!existing) {
                            subtitles.set(lang, Value::array({}));
                            existing = subtitles.find(lang);
                        }
                        existing->as_array().push_back(
                            Value::object({{"url", Value(*cc_url)}}));
                    }
                }
                auto thumb = jstr(video, "still_image_url");
                if (!thumb || thumb->empty()) thumb = jstr(video, "orig_image_url");
                if (thumb) thumb = url_or_none(*thumb);
                const Value* dur = jget(video, "duration");
                const Value* ep_num = jget(video, "episodeNumber");
                auto broadcast = jstr(video, "broadcastDate");
                Value meta = Value::object({});
                meta.set("title", str_or_null(title));
                meta.set("description", jval_or_null(jget(video, "description")));
                meta.set("thumbnail", str_or_null(thumb));
                meta.set("duration",
                         ll_or_null(dur ? int_or_none(*dur) : std::nullopt));
                meta.set("timestamp",
                         broadcast ? ll_or_null(unified_timestamp(*broadcast))
                                   : Value());
                meta.set("creator", jval_or_null(jget(video, "channel")));
                meta.set("series", jval_or_null(jget(video, "title")));
                meta.set("episode", str_or_null(title));
                meta.set("episode_number",
                         ll_or_null(ep_num ? int_or_none(*ep_num) : std::nullopt));
                meta.set("subtitles", subtitles);
                return merge_dicts({meta, info});
            }
        }
    }
    return info;
IE_END

// ---- NPOLiveIE ----

IE_CLASS(NPOLiveIE, "NPOLive",
         R"RE(https?://(?:www\.)?npo(?:start)?\.nl/live(?:/(?P<id>[^/?#&]+))?)RE")
    std::string display_id = match_id(url).value_or("npo-1");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string live_id = rx_fatal(
        ctx, {R"RE(media-id="([^"]+)")RE", R"RE(data-prid="([^"]+)")RE"},
        *webpage, "live id");
    return url_result("npo:" + live_id, std::string("NPO"), live_id,
                      std::nullopt, true,
                      Value::object({{"display_id", Value(display_id)}}));
IE_END

// ---- NPORadioIE ----
// suitable() exclusion of NPORadioFragmentIE is via registration order.
IE_CLASS(NPORadioIE, "NPORadio",
         R"RE(https?://(?:www\.)?npo\.nl/radio/(?P<id>[^/]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto title = html_rx_opt(ctx, {R"RE(data-channel\s*=\s*'([^']+)')RE"},
                             *webpage, "title");
    if (!title) throw RegexNotFoundError("Unable to extract title");
    auto streams_json = html_rx_opt(ctx, {R"RE(data-streams\s*=\s*'([^']+)')RE"},
                                    *webpage, "data-streams");
    if (!streams_json) throw RegexNotFoundError("Unable to extract data-streams");
    auto stream = parse_json_ie(*streams_json, video_id);
    if (!stream) throw ExtractorError("Unable to parse data-streams JSON");
    auto codec = jstr(*stream, "codec");
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("url", jval_or_null(jget(*stream, "url")));
    info.set("title", Value(*title));
    info.set("acodec", str_or_null(codec));
    info.set("ext", str_or_null(codec));
    info.set("is_live", Value(true));
    return info;
IE_END

// ---- NPORadioFragmentIE ----

IE_CLASS(NPORadioFragmentIE, "NPORadioFragment",
         R"RE(https?://(?:www\.)?npo\.nl/radio/[^/]+/fragment/(?P<id>\d+))RE")
    std::string audio_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, audio_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto title = html_rx_opt(
        ctx,
        {"href=\"/radio/[^/]+/fragment/" + audio_id + "\" title=\"([^\"]+)\""},
        *webpage, "title");
    if (!title) throw RegexNotFoundError("Unable to extract title");
    std::string audio_url =
        rx_fatal(ctx, {R"RE(data-streams='([^']+)')RE"}, *webpage, "audio url");
    return Value::object({
        {"id", Value(audio_id)},
        {"url", Value(audio_url)},
        {"title", Value(*title)},
    });
IE_END

// ---- NPODataMidEmbedIE subclasses (SchoolTV / HetKlokhuis) ----
// Python's data-mid pattern uses a (?:(?!\1).)+ tempered token;
// PyRegex has no lookahead, so [^"']+ is used (a quote of the other
// kind inside the id would terminate it early here).

Value npo_data_mid_embed(ExtractContext& ctx, const std::string& url,
                         const std::string& display_id) {
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto video_id = rx_group_opt(
        ctx, {R"RE(data-mid=(["'])(?P<id>[^"']+)\1)RE"}, *webpage, "video_id",
        "id");
    if (!video_id) throw RegexNotFoundError("Unable to extract video_id");
    return url_result("npo:" + *video_id, std::string("NPO"), std::nullopt,
                      std::nullopt, true,
                      Value::object({{"display_id", Value(display_id)}}));
}

IE_CLASS(SchoolTVIE, "SchoolTV",
         R"RE(https?://(?:www\.)?schooltv\.nl/video/(?P<id>[^/?#&]+))RE")
    return npo_data_mid_embed(ctx, url, match_id(url).value_or(""));
IE_END

IE_CLASS(HetKlokhuisIE, "HetKlokhuis",
         R"RE(https?://(?:www\.)?hetklokhuis\.nl/[^/]+/\d+/(?P<id>[^/?#&]+))RE")
    return npo_data_mid_embed(ctx, url, match_id(url).value_or(""));
IE_END

// ---- NPOPlaylistBaseIE subclasses (VPRO / WNL / AndereTijden) ----

Value npo_playlist(ExtractContext& ctx, const std::string& url,
                   const std::string& playlist_id,
                   const std::vector<std::string>& title_res,
                   const std::string& entry_re) {
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::vector<std::string> found;
    for (const auto& m : findall_regex(entry_re, *webpage)) {
        if (m.size() >= 2) found.push_back(m[1]);
    }
    Value entries = Value::array({});
    for (const auto& video_id : ordered_set(found)) {
        entries.as_array().push_back(url_result(
            starts_with(video_id, "http") ? video_id : "npo:" + video_id));
    }
    auto title = html_rx_opt(ctx, title_res, *webpage, "playlist title");
    if (!title || title->empty()) {
        SearchOpts o;
        o.fatal = false;
        o.warn = ctx.warn;
        title = og_search_title(*webpage, o);
    }
    return playlist_result(entries, playlist_id, title);
}

IE_CLASS(VPROIE, "VPRO",
         R"RE(https?://(?:www\.)?(?:(?:tegenlicht\.)?vpro|2doc)\.nl/(?:[^/]+/)*(?P<id>[^/]+)\.html)RE")
    return npo_playlist(
        ctx, url, match_id(url).value_or(""),
        {R"RE(<h1[^>]+class=["'].*?\bmedia-platform-title\b.*?["'][^>]*>([^<]+))RE",
         R"RE(<h5[^>]+class=["'].*?\bmedia-platform-subtitle\b.*?["'][^>]*>([^<]+))RE"},
        R"RE(data-media-id="([^"]+)")RE");
IE_END

IE_CLASS(WNLIE, "WNL",
         R"RE(https?://(?:www\.)?omroepwnl\.nl/video/detail/(?P<id>[^/]+)__\d+)RE")
    return npo_playlist(
        ctx, url, match_id(url).value_or(""),
        {R"RE((?s)<h1[^>]+class="subject"[^>]*>(.+?)</h1>)RE"},
        R"RE(<a[^>]+href="([^"]+)"[^>]+class="js-mid"[^>]*>Deel \d+)RE");
IE_END

IE_CLASS(AndereTijdenIE, "AndereTijden",
         R"RE(https?://(?:www\.)?anderetijden\.nl/programma/(?:[^/]+/)+(?P<id>[^/?#&]+))RE")
    return npo_playlist(
        ctx, url, match_id(url).value_or(""),
        {R"RE((?s)<h1[^>]+class=["'].*?\bpage-title\b.*?["'][^>]*>(.+?)</h1>)RE"},
        R"RE(<figure[^>]+class=["']episode-container episode-page["'][^>]+data-prid=["'](.+?)["'])RE");
IE_END

}  // namespace

void register_group31_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // niconico.py (11)
    out.push_back(std::make_shared<NiconicoIE>());
    out.push_back(std::make_shared<NiconicoPlaylistIE>());
    out.push_back(std::make_shared<NiconicoSeriesIE>());
    out.push_back(std::make_shared<NiconicoHistoryIE>());
    out.push_back(std::make_shared<NicovideoSearchIE>());
    out.push_back(std::make_shared<NicovideoSearchURLIE>());
    out.push_back(std::make_shared<NicovideoSearchDateIE>());
    out.push_back(std::make_shared<NicovideoTagURLIE>());
    out.push_back(std::make_shared<NiconicoUserIE>());
    out.push_back(std::make_shared<NiconicoLiveIE>());
    out.push_back(std::make_shared<NiconicoChannelIE>());
    // npo.py (9 concrete; live/radio/fragment before NPO to mirror
    // Python's suitable() exclusions)
    out.push_back(std::make_shared<NPOLiveIE>());
    out.push_back(std::make_shared<NPORadioFragmentIE>());
    out.push_back(std::make_shared<NPORadioIE>());
    out.push_back(std::make_shared<NPOIE>());
    out.push_back(std::make_shared<SchoolTVIE>());
    out.push_back(std::make_shared<HetKlokhuisIE>());
    out.push_back(std::make_shared<VPROIE>());
    out.push_back(std::make_shared<WNLIE>());
    out.push_back(std::make_shared<AndereTijdenIE>());
}

}  // namespace ytdlp
