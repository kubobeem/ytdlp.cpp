// Site extractors, group 49: tunein.py / viu.py / arte.py / bandcamp.py.
// See extractors_final49.hpp for the list.
#include "extractors_final49.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

#include "extractor_common.hpp"
#include "extractor_net.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

// ---- small helpers (same shapes as group41) ----

SearchOpts nonfatal_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    return o;
}
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
Value num_or_null(const std::optional<double>& d) {
    return d ? Value(*d) : Value();
}
const Value* jget(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
Value jval_or_null(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    return f ? *f : Value();
}
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// traverse_obj(..., {str}) leaf.
std::optional<std::string> trav_str(const Value* v) {
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
std::optional<std::string> trav_url(const Value* v) {
    auto s = trav_str(v);
    if (!s) return std::nullopt;
    return url_or_none(*s);
}
std::optional<long long> trav_int(const Value* v) {
    if (!v) return std::nullopt;
    return int_or_none(*v);
}
// traverse_obj(..., {clean_html}) / ({clean_html}, filter) leaves.
std::optional<std::string> trav_clean(const Value* v) {
    return clean_html(trav_str(v));
}
std::optional<std::string> trav_clean_filter(const Value* v) {
    auto s = trav_clean(v);
    if (s && !s->empty()) return s;
    return std::nullopt;
}
const Value* jpath(const Value& v, std::initializer_list<const char*> keys) {
    const Value* cur = &v;
    for (const char* k : keys) {
        if (!cur) return nullptr;
        cur = jget(*cur, k);
    }
    return cur;
}
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string trim_ws(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::string replace_all(std::string s, const std::string& from,
                        const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
// Python str(value) for the scalar shapes these extractors interpolate.
std::string py_str(const Value& v) {
    if (v.is_string()) return v.as_string();
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_number()) {
        double d = v.as_number();
        if (d == static_cast<long long>(d))
            return std::to_string(static_cast<long long>(d));
        return std::to_string(d);
    }
    return "None";
}
// Set only when present (traverse_obj dict-transform drops None leaves).
void set_opt(Value& info, const std::string& key,
             const std::optional<std::string>& v) {
    if (v) info.set(key, Value(*v));
}
void set_opt_ll(Value& info, const std::string& key,
                const std::optional<long long>& v) {
    if (v) info.set(key, Value(static_cast<double>(*v)));
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {
#define IE_END } };

// =====================================================================
// tunein.py (TuneInBaseIE helpers)
// =====================================================================

// TuneInBaseIE._call_api (fatal=False by default, {} on failure).
Value tunein_call_api(ExtractContext& ctx, const std::string& item_id,
                      const std::optional<std::string>& endpoint = std::nullopt,
                      const std::map<std::string, std::string>& query = {}) {
    std::string api_url = join_nonempty(
        {std::string("https://api.tunein.com/profiles"), item_id, endpoint},
        "/");
    auto resp = ctx.json(api_url, item_id, false, std::nullopt, query);
    return resp ? *resp : Value::object({});
}

// TuneInBaseIE._extract_formats_and_subtitles.
std::pair<Value, Value> tunein_formats_and_subtitles(
    ExtractContext& ctx, const std::string& content_id) {
    auto streams = ctx.json("https://opml.radiotime.com/Tune.ashx", content_id,
                            true, std::nullopt,
                            {{"formats", "mp3,aac,ogg,flash,hls"},
                             {"id", content_id},
                             {"render", "json"}});
    Value formats = Value::array({});
    Value subtitles = Value::object({});
    const Value* body = streams ? jget(*streams, "body") : nullptr;
    if (body && body->is_array()) {
        for (const auto& stream : body->as_array()) {
            // traverse filter: url_or_none(v['url']) must hold.
            auto stream_url = trav_url(jget(stream, "url"));
            if (!stream_url) continue;
            if (jstr(stream, "media_type").value_or("") == "hls") {
                M3u8Opts o;
                o.fatal = false;
                auto [fmts, subs] =
                    ctx.m3u8_formats_and_subtitles(*stream_url, content_id, o);
                for (auto& f : fmts) formats.as_array().push_back(f);
                subtitles = merge_subtitles({subs}, subtitles);
            } else {
                Value fmt = Value::object({});
                set_opt_ll(fmt, "abr", trav_int(jget(stream, "bitrate")));
                set_opt(fmt, "ext", trav_str(jget(stream, "media_type")));
                // _proto_relative_url default scheme is https:.
                fmt.set("url", Value(proto_relative_url(*stream_url)));
                formats.as_array().push_back(fmt);
            }
        }
    }
    return {formats, subtitles};
}

// TuneInPodcastIE::suitable() excludes episode URLs (Python
// suitable() override); registration order also puts the episode
// extractor first.
IE_CLASS(TuneInStationIE, "TuneInStation",
         R"RE(https?://tunein\.com/radio/[^/?#]+(?P<id>s\d+))RE")
    std::string station_id = match_id(url).value_or("");
    auto [formats, subtitles] = tunein_formats_and_subtitles(ctx, station_id);
    Value info = Value::object({});
    info.set("id", Value(station_id));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    Value api = tunein_call_api(ctx, station_id);
    const Value* item = jget(api, "Item");
    if (item) {
        set_opt(info, "title", trav_clean(jget(*item, "Title")));
        set_opt(info, "alt_title", trav_clean_filter(jget(*item, "Subtitle")));
        set_opt_ll(info, "channel_follower_count",
                   trav_int(jpath(*item, {"Actions", "Follow", "FollowerCount"})));
        set_opt(info, "description",
                trav_clean_filter(jget(*item, "Description")));
        if (const Value* live = jpath(*item, {"Actions", "Play", "IsLive"}))
            info.set("is_live", Value(live->truthy()));
        set_opt(info, "location",
                trav_str(jpath(*item, {"Properties", "Location", "DisplayName"})));
        set_opt(info, "thumbnail", trav_url(jget(*item, "Image")));
    }
    return info;
IE_END

IE_CLASS(TuneInPodcastEpisodeIE, "TuneInPodcastEpisode",
         // (?i:topicid) spelled out: PyRegex has no scoped flag groups.
         R"RE(https?://tunein\.com/podcasts(?:/[^/?#]+){1,2}(?P<series_id>p\d+)/?\?(?:[^#]+&)?[Tt][Oo][Pp][Ii][Cc][Ii][Dd]=(?P<id>\d+))RE")
    auto named = match_valid_url(url).first;
    std::string series_id = named["series_id"];
    std::string display_id = named["id"];
    std::string episode_id = "t" + display_id;
    auto [formats, subtitles] = tunein_formats_and_subtitles(ctx, episode_id);
    Value info = Value::object({});
    info.set("id", Value(episode_id));
    info.set("display_id", Value(display_id));
    info.set("formats", formats);
    {
        Value series_api = tunein_call_api(ctx, series_id);
        const Value* item = jget(series_api, "Item");
        set_opt(info, "series",
                item ? trav_clean(jget(*item, "Title")) : std::nullopt);
    }
    info.set("series_id", Value(series_id));
    info.set("subtitles", subtitles);
    Value api = tunein_call_api(ctx, episode_id);
    const Value* item = jget(api, "Item");
    if (item) {
        set_opt(info, "title", trav_clean(jget(*item, "Title")));
        set_opt(info, "alt_title", trav_clean_filter(jget(*item, "Subtitle")));
        // cast: clean_html, split(';'), strip each, filter, all, filter.
        if (auto hosts = trav_clean(
                jpath(*item, {"Properties", "ParentProgram", "Hosts"}))) {
            Value cast = Value::array({});
            size_t pos = 0;
            while (true) {
                size_t semi = hosts->find(';', pos);
                std::string part = trim_ws(hosts->substr(
                    pos, semi == std::string::npos ? std::string::npos
                                                   : semi - pos));
                if (!part.empty()) cast.as_array().push_back(Value(part));
                if (semi == std::string::npos) break;
                pos = semi + 1;
            }
            if (!cast.as_array().empty()) info.set("cast", cast);
        }
        set_opt(info, "description",
                trav_clean_filter(jget(*item, "Description")));
        set_opt_ll(info, "duration",
                   trav_int(jpath(*item, {"Actions", "Play", "Duration"})));
        set_opt(info, "thumbnail", trav_url(jget(*item, "Image")));
        if (auto ts = trav_str(jpath(*item, {"Actions", "Play", "PublishTime"})))
            set_opt_ll(info, "timestamp", parse_iso8601(*ts));
    }
    return info;
IE_END

class TuneInPodcastIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "TuneInPodcast"; }
    std::string valid_url() const override {
        return R"RE(https?://tunein\.com/podcasts(?:/[^/?#]+){1,2}(?P<id>p\d+))RE";
    }
    bool suitable(const std::string& url) const override {
        return !TuneInPodcastEpisodeIE().suitable(url) &&
               InfoExtractor::suitable(url);
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    std::string podcast_id = match_id(url).value_or("");
    // Python OnDemandPagedList(page_size=20), materialized eagerly:
    // pages are fetched until a page yields fewer than 20 entries.
    Value entries = Value::array({});
    for (int page = 0;; ++page) {
        Value resp = tunein_call_api(
            ctx, podcast_id, std::string("contents"),
            {{"filter", "t:free"},
             {"limit", "20"},
             {"offset", std::to_string(page * 20)}});
        const Value* items = jget(resp, "Items");
        size_t yielded = 0;
        if (items && items->is_array()) {
            for (const auto& item : items->as_array()) {
                auto guide_id = trav_str(jget(item, "GuideId"));
                if (!guide_id || guide_id->empty()) continue;
                entries.as_array().push_back(url_result(update_url_query(
                    url, {{"topicId", {guide_id->substr(1)}}})));
                ++yielded;
            }
        }
        if (yielded < 20) break;
    }
    Value api = tunein_call_api(ctx, podcast_id);
    const Value* item = jget(api, "Item");
    auto title = item ? trav_str(jget(*item, "Title")) : std::nullopt;
    return playlist_result(entries, podcast_id, title);
IE_END

IE_CLASS(TuneInEmbedIE, "TuneInEmbed",
         R"RE(https?://tunein\.com/embed/player/(?P<id>[^/?#]+))RE")
    std::string embed_id = match_id(url).value_or("");
    std::string kind = "None";  // Python: dict.get(...) -> None, f-string'd
    if (!embed_id.empty()) {
        if (embed_id[0] == 'p') kind = "program";
        else if (embed_id[0] == 's') kind = "station";
        else if (embed_id[0] == 't') kind = "topic";
    }
    std::string rest = embed_id.size() > 1 ? embed_id.substr(1) : "";
    return url_result("https://tunein.com/" + kind + "/?" + kind + "id=" + rest);
IE_END

IE_CLASS(TuneInShortenerIE, "TuneInShortener",
         R"RE(https?://tun\.in/(?P<id>[^/?#]+))RE")
    std::string redirect_id = match_id(url).value_or("");
    auto resp = request_webpage(ctx.fetch, url, redirect_id);
    if (!resp) throw ExtractorError("Unable to download redirect page");
    // Strip port (and userinfo) from the redirect target, like
    // parsed._replace(netloc=parsed.hostname).
    std::string new_url = resp->final_url;
    {
        size_t scheme_end = new_url.find("://");
        if (scheme_end != std::string::npos) {
            size_t auth_start = scheme_end + 3;
            size_t auth_end = new_url.find_first_of("/?#", auth_start);
            std::string auth = new_url.substr(
                auth_start, auth_end == std::string::npos
                                ? std::string::npos
                                : auth_end - auth_start);
            size_t at = auth.rfind('@');
            if (at != std::string::npos) auth = auth.substr(at + 1);
            size_t colon = auth.rfind(':');
            // Only strip a numeric port (not an IPv6 literal's colons).
            if (colon != std::string::npos && auth.find('[') == std::string::npos)
                auth = auth.substr(0, colon);
            new_url = new_url.substr(0, auth_start) + auth +
                      (auth_end == std::string::npos
                           ? ""
                           : new_url.substr(auth_end));
        }
    }
    if (suitable(new_url)) throw UnsupportedError(new_url);
    return url_result(new_url);
IE_END

// =====================================================================
// viu.py (ViuBaseIE helper)
// =====================================================================

// geo_verification_headers(): only the proxy header can be set here.
std::map<std::string, std::string> geo_headers(ExtractContext& ctx) {
    std::map<std::string, std::string> headers;
    if (auto proxy = jstr(ctx.params, "geo_verification_proxy"))
        headers["Ytdl-request-proxy"] = *proxy;
    return headers;
}

// ViuBaseIE._call_api. ie_name is Python's IE_NAME for the error text.
Value viu_call_api(ExtractContext& ctx, const std::string& path,
                   const std::string& video_id, const std::string& ie_name,
                   const std::map<std::string, std::string>& query) {
    auto resp = ctx.json("https://www.viu.com/api/" + path, video_id, true,
                         std::nullopt, query, geo_headers(ctx));
    Value response = resp ? jval_or_null(*resp, "response") : Value();
    if (jstr(response, "status").value_or("") != "success") {
        auto message = jstr(response, "message");
        throw ExtractorError(ie_name + " said: " +
                                 (message ? *message : std::string("None")),
                             true);
    }
    return response;
}

IE_CLASS(ViuIE, "Viu",
         R"RE((?:viu:|https?://[^/]+\.viu\.com/[a-z]{2}/media/)(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    Value response = viu_call_api(ctx, "clip/load", video_id, "Viu",
                                  {{"appid", "viu_desktop"},
                                   {"fmt", "json"},
                                   {"id", video_id}});
    const Value* item = jget(response, "item");
    Value video_data =
        (item && item->is_array() && !item->as_array().empty())
            ? item->as_array()[0]
            : Value::object({});
    auto title = jstr(video_data, "title");
    std::string m3u8_url;
    auto url_path = jstr(video_data, "urlpathd");
    if (!url_path || url_path->empty()) url_path = jstr(video_data, "urlpath");
    auto tdir = jstr(video_data, "tdirforwhole");
    auto hls_file = jstr(video_data, "jwhlsfile");
    if (url_path && !url_path->empty() && tdir && !tdir->empty() && hls_file &&
        !hls_file->empty()) {
        m3u8_url = *url_path + "/" + *tdir + "/" + *hls_file;
    } else {
        m3u8_url = jstr(video_data, "href").value_or("");
    }
    M3u8Opts o;
    o.ext = std::string("mp4");
    auto [fmts, subtitles] =
        ctx.m3u8_formats_and_subtitles(m3u8_url, video_id, o);
    Value formats = Value::array({});
    for (auto& f : fmts) formats.as_array().push_back(f);
    if (video_data.is_object()) {
        for (const auto& [key, value] : video_data.as_object()) {
            auto groups = findall_regex(
                R"RE(^subtitle_([^_]+)_(vtt|srt))RE", key);
            if (groups.empty() || groups[0].size() < 3) continue;
            Value sub = Value::object({});
            sub.set("url", value);
            sub.set("ext", Value(groups[0][2]));
            Value* arr = subtitles.find(groups[0][1]);
            if (!arr) {
                subtitles.set(groups[0][1], Value::array({}));
                arr = subtitles.find(groups[0][1]);
            }
            arr->as_array().push_back(sub);
        }
    }
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", str_or_null(title));
    info.set("description", jval_or_null(video_data, "description"));
    info.set("series", jval_or_null(video_data, "moviealbumshowname"));
    info.set("episode", str_or_null(title));
    info.set("episode_number",
             ll_or_null(trav_int(jget(video_data, "episodeno"))));
    info.set("duration", ll_or_null(trav_int(jget(video_data, "duration"))));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    return info;
IE_END

IE_CLASS(ViuPlaylistIE, "ViuPlaylist",
         R"RE(https?://www\.viu\.com/[^/]+/listing/playlist-(?P<id>\d+))RE")
    std::string playlist_id = match_id(url).value_or("");
    Value response = viu_call_api(ctx, "container/load", playlist_id,
                                  "viu:playlist",
                                  {{"appid", "viu_desktop"},
                                   {"fmt", "json"},
                                   {"id", "playlist-" + playlist_id}});
    Value playlist_data = jval_or_null(response, "container");
    Value entries = Value::array({});
    const Value* items = jget(playlist_data, "item");
    if (items && items->is_array()) {
        for (const auto& item : items->as_array()) {
            const Value* item_id = jget(item, "id");
            if (!item_id || !item_id->truthy()) continue;
            std::string id_str = py_str(*item_id);
            entries.as_array().push_back(
                url_result("viu:" + id_str, std::string("Viu"), id_str));
        }
    }
    return playlist_result(entries, playlist_id,
                           jstr(playlist_data, "title"));
IE_END

// ViuOTTIE._detect_error: returns response['data'] or {}.
Value viu_ott_detect_error(const Value& response) {
    const Value* code_v = jpath(response, {"status", "code"});
    auto code = code_v ? int_or_none(*code_v) : std::nullopt;
    if (code && *code > 0) {
        auto message = trav_str(jpath(response, {"status", "message"}));
        throw ExtractorError("viu:ott said: " +
                                 (message ? *message : std::string("None")) +
                                 " (" + std::to_string(*code) + ")",
                             true);
    }
    Value data = jval_or_null(response, "data");
    return data.truthy() ? data : Value::object({});
}

// Deviation: ViuOTTIE login (_login, username/password/netrc) is not
// ported -- ExtractContext has no credential flow -- so it always
// behaves as "no login info" and the preview-duration bypass /
// login-required error paths below are the reachable ones. The
// class-level _auth_codes/_user_token caches are per-extract locals.
// The token request's random digits and uuid are deterministic
// placeholders (Python: random.choices + uuid4).
IE_CLASS(ViuOTTIE, "ViuOTT",
         R"RE(https?://(?:www\.)?viu\.com/ott/(?P<country_code>[a-z]{2})/(?P<lang_code>[a-z]{2}-[a-z]{2})/vod/(?P<id>\d+))RE")
    auto [clean_url, idata] = unsmuggle_url(url, Value::object({}));
    auto named = match_valid_url(clean_url).first;
    std::string country_code = named["country_code"];
    std::string lang_code = named["lang_code"];
    std::string video_id = named["id"];

    std::map<std::string, std::string> query = {
        {"r", "vod/ajax-detail"},
        {"platform_flag_label", "web"},
        {"product_id", video_id},
    };
    std::string country_upper = country_code;
    for (auto& c : country_upper) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
    static const std::map<std::string, int> kAreaId = {
        {"HK", 1}, {"SG", 2}, {"TH", 4}, {"PH", 5}};
    if (auto it = kAreaId.find(country_upper); it != kAreaId.end())
        query["area_id"] = std::to_string(it->second);

    auto product_resp = ctx.json(
        "http://www.viu.com/ott/" + country_code + "/index.php", video_id,
        true, std::nullopt, query);
    Value product_data =
        product_resp ? jval_or_null(*product_resp, "data") : Value();
    Value video_data = jval_or_null(product_data, "current_product");
    if (!video_data.truthy())
        throw GeoRestrictedError(
            "This video is not available from your location due to geo "
            "restriction");

    Value series_id = jval_or_null(video_data, "series_id");
    std::optional<std::string> series_id_str;
    if (series_id.truthy()) series_id_str = py_str(series_id);
    if (yes_playlist(ctx.params, series_id_str, video_id,
                     idata.value_or(Value::object({})))) {
        Value series = jval_or_null(product_data, "series");
        if (!series.truthy()) series = Value::object({});
        const Value* product = jget(series, "product");
        if (product && product->is_array() && !product->as_array().empty()) {
            std::vector<Value> sorted = product->as_array();
            std::stable_sort(sorted.begin(), sorted.end(),
                             [](const Value& a, const Value& b) {
                                 auto na = trav_int(jget(a, "number"));
                                 auto nb = trav_int(jget(b, "number"));
                                 return na.value_or(0) < nb.value_or(0);
                             });
            Value entries = Value::array({});
            for (const auto& entry : sorted) {
                const Value* item_id = jget(entry, "product_id");
                if (!item_id || !item_id->truthy()) continue;
                std::string id_str = py_str(*item_id);
                auto synopsis = jstr(entry, "synopsis");
                entries.as_array().push_back(url_result(
                    smuggle_url("http://www.viu.com/ott/" + country_code +
                                    "/" + lang_code + "/vod/" + id_str + "/",
                                Value::object(
                                    {{"force_noplaylist", Value(true)}})),
                    std::string("ViuOTT"), id_str,
                    synopsis ? std::optional<std::string>(trim_ws(*synopsis))
                             : std::nullopt));
            }
            // playlist_result keeps a numeric series_id as-is.
            Value result = playlist_result(
                entries, std::nullopt, jstr(series, "name"),
                jstr(series, "description"));
            if (series_id.truthy()) result.set("id", series_id);
            return result;
        }
    }

    bool duration_limit = false;
    static const std::map<std::string, int> kLanguageFlag = {
        {"zh-hk", 1}, {"zh-cn", 2}, {"en-us", 3}};
    std::string lang_lower = lang_code;
    for (auto& c : lang_lower) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    std::map<std::string, std::string> playback_query = {
        {"ccs_product_id", py_str(jval_or_null(video_data, "ccs_product_id"))},
        {"language_flag_id",
         kLanguageFlag.count(lang_lower)
             ? std::to_string(kLanguageFlag.at(lang_lower))
             : std::string("3")},
    };

    // _get_token (deterministic rand/uuid placeholders, see above).
    std::string auth_code;
    {
        Value body = Value::object({});
        body.set("countryCode", Value(country_upper));
        body.set("platform", Value("browser"));
        body.set("platformFlagLabel", Value("web"));
        body.set("language", Value("en"));
        body.set("uuid", Value("00000000-0000-4000-8000-000000000000"));
        body.set("carrierId", Value("0"));
        auto token_resp = download_json(
            ctx.fetch,
            "https://api-gateway-global.viu.com/api/auth/token?v=0000000000000",
            video_id, std::nullopt, true, body.dump(),
            {{"Content-Type", "application/json"}}, {}, nullptr, ctx.warn);
        auth_code =
            token_resp ? jstr(*token_resp, "token").value_or("") : "";
    }

    auto download_playback = [&]() -> Value {
        auto stream_resp = download_json(
            ctx.fetch,
            "https://api-gateway-global.viu.com/api/playback/distribute",
            video_id, std::nullopt, false, std::nullopt,
            {{"Authorization", "Bearer " + auth_code},
             {"Referer", clean_url},
             {"Origin", clean_url}},
            playback_query, nullptr, ctx.warn);
        if (!stream_resp) throw ExtractorError("Cannot get stream info", true);
        return jval_or_null(viu_ott_detect_error(*stream_resp), "stream");
    };

    Value stream_data;
    try {
        stream_data = download_playback();
    } catch (const ExtractorError&) {
        // No login info (see deviation note): preview bypass.
        duration_limit = true;
        playback_query["duration"] = "180";
        try {
            stream_data = download_playback();
        } catch (const ExtractorError&) {
            throw ExtractorError(
                "This video is only available for registered users. Use "
                "--username and --password, --netrc-cmd, or --netrc (viu) "
                "to provide account credentials",
                true);
        }
    }
    if (!stream_data.truthy())
        throw ExtractorError("Cannot get stream info", true);

    Value formats = Value::array({});
    const Value* stream_urls = jget(stream_data, "url");
    if (stream_urls && stream_urls->is_object()) {
        for (const auto& [vid_format, stream_url_v] :
             stream_urls->as_object()) {
            std::string stream_url = py_str(stream_url_v);
            std::optional<long long> height;
            auto hg = findall_regex(R"RE(s(\d+)p)RE", vid_format);
            if (!hg.empty() && hg[0].size() >= 2)
                height = int_or_none(Value(hg[0][1]));
            if (duration_limit) {
                auto time_duration = jstr(video_data, "time_duration");
                stream_url = update_url_query(
                    stream_url,
                    {{"duration",
                      {time_duration && !time_duration->empty()
                           ? *time_duration
                           : std::string("9999999")}},
                     {"duration_start", {"0"}}});
            }
            Value fmt = Value::object({});
            fmt.set("format_id", Value(vid_format));
            fmt.set("url", Value(stream_url));
            fmt.set("height", ll_or_null(height));
            fmt.set("ext", Value("mp4"));
            const Value* size = jpath(stream_data, {"size"});
            const Value* size_v = size ? jget(*size, vid_format) : nullptr;
            // try_get(..., int): a non-int size becomes None.
            fmt.set("filesize",
                    (size_v && size_v->is_number())
                        ? Value(static_cast<double>(
                              static_cast<long long>(size_v->as_number())))
                        : Value());
            formats.as_array().push_back(fmt);
        }
    }

    Value subtitles = Value::object({});
    const Value* subs = jget(video_data, "subtitle");
    if (subs && subs->is_array()) {
        for (const auto& sub : subs->as_array()) {
            std::string lang = jstr(sub, "name").value_or("und");
            auto add_sub = [&](const std::string& sub_lang,
                               const std::string& sub_url,
                               const std::string& name) {
                Value s = Value::object({});
                s.set("url", Value(sub_url));
                s.set("ext", Value("srt"));
                s.set("name", Value(name));
                Value* arr = subtitles.find(sub_lang);
                if (!arr) {
                    subtitles.set(sub_lang, Value::array({}));
                    arr = subtitles.find(sub_lang);
                }
                arr->as_array().push_back(s);
            };
            if (auto sub_url = jstr(sub, "url"); sub_url && !sub_url->empty())
                add_sub(lang, *sub_url, "Spoken text for " + lang);
            if (auto second = jstr(sub, "second_subtitle_url");
                second && !second->empty())
                add_sub(lang + "_ost", *second,
                        "On-screen text for " + lang);
        }
    }

    auto title = strip_or_none(jval_or_null(video_data, "synopsis"));
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", str_or_null(title));
    info.set("description", jval_or_null(video_data, "description"));
    info.set("series", trav_str(jpath(product_data, {"series", "name"}))
                           ? Value(*trav_str(
                                 jpath(product_data, {"series", "name"})))
                           : Value());
    info.set("episode", str_or_null(title));
    info.set("episode_number",
             ll_or_null(trav_int(jget(video_data, "number"))));
    info.set("duration", ll_or_null(trav_int(jget(stream_data, "duration"))));
    info.set("thumbnail", str_or_null(trav_url(jget(video_data, "cover_image_url"))));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    return info;
IE_END

// ViuOTTIndonesiaBaseIE: _real_initialize (token fetch) is folded into
// real_extract and runs per extract (Python caches the token on the
// class). _DEVICE_ID/_SESSION_ID are deterministic placeholder UUIDs
// (Python: uuid4() at import time).
IE_CLASS(ViuOTTIndonesiaIE, "ViuOTTIndonesia",
         R"RE(https?://www\.viu\.com/ott/\w+/\w+/all/video-[\w-]+-(?P<id>\d+))RE")
    std::string display_id = match_id(url).value_or("");
    const std::string device_id = "00000000-0000-4000-8000-000000000001";
    const std::string session_id = "00000000-0000-4000-8000-000000000002";
    std::map<std::string, std::string> headers = {
        {"x-session-id", session_id}, {"x-client", "browser"}};
    std::map<std::string, std::string> base_query = {
        {"ver", "1.0"}, {"fmt", "json"}, {"aver", "5.0"},
        {"appver", "2.0"}, {"appid", "viu_desktop"}, {"platform", "desktop"}};

    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");

    std::string token;
    {
        auto query = base_query;
        query["iid"] = device_id;
        Value body = Value::object({{"deviceId", Value(device_id)}});
        auto identity = download_json(
            ctx.fetch, "https://um.viuapi.io/user/identity", std::nullopt,
            std::nullopt, true, body.dump(),
            {{"Content-type", "application/json"},
             {"x-session-id", session_id},
             {"x-client", "browser"}},
            query, nullptr, ctx.warn);
        token = identity ? jstr(*identity, "token").value_or("") : "";
    }
    auto drm_headers = headers;
    drm_headers["Authorization"] = token;
    drm_headers["ccode"] = "ID";
    auto video_data = download_json(
        ctx.fetch, "https://um.viuapi.io/drm/v1/content/" + display_id,
        display_id, std::nullopt, true, std::string(""), drm_headers, {},
        nullptr, ctx.warn);
    std::string play_url =
        video_data ? jstr(*video_data, "playUrl").value_or("") : "";
    auto [fmts, subtitles] =
        ctx.m3u8_formats_and_subtitles(play_url, display_id);
    Value formats = Value::array({});
    for (auto& f : fmts) formats.as_array().push_back(f);

    Value initial_state = search_json(R"RE(window\.__INITIAL_STATE__\s*=)RE",
                                      *webpage, "initial state", display_id);
    Value clip = jval_or_null(jval_or_null(initial_state, "content"),
                              "clipDetails");
    if (clip.is_object()) {
        for (const auto& [key, sub_url_v] : clip.as_object()) {
            auto groups = findall_regex(R"RE(^subtitle_([\w-]+)_(\w+)$)RE", key);
            if (groups.empty() || groups[0].size() < 3) continue;
            std::string lang = groups[0][1];
            std::string ext = groups[0][2];
            std::string sub_url = py_str(sub_url_v);
            auto add = [&](const std::string& e, const std::string& u) {
                Value s = Value::object({});
                s.set("ext", Value(e));
                s.set("url", Value(u));
                Value* arr = subtitles.find(lang);
                if (!arr) {
                    subtitles.set(lang, Value::array({}));
                    arr = subtitles.find(lang);
                }
                arr->as_array().push_back(s);
            };
            add(ext, sub_url);
            if (ext == "vtt") add("srt", remove_end(sub_url, "vtt") + "srt");
        }
    }

    // _yield_json_ld, first TVEpisode/Movie object.
    Value episode = Value::object({});
    for (const auto& groups : findall_regex(
             R"RE((?s)<script[^>]+type=(["'])application/ld\+json\1[^>]*>(.+?)</script>)RE",
             *webpage)) {
        if (groups.size() < 3) continue;
        auto parsed = parse_json_ie(groups[2], display_id, nullptr, true, "",
                                    false, ctx.warn);
        if (!parsed) continue;
        std::vector<Value> items;
        if (parsed->is_array())
            items = parsed->as_array();
        else
            items.push_back(*parsed);
        bool found = false;
        for (const auto& item : items) {
            auto type = jstr(item, "@type");
            if (type && (*type == "TVEpisode" || *type == "Movie")) {
                episode = item;
                found = true;
                break;
            }
        }
        if (found) break;
    }

    Value info = Value::object({});
    info.set("id", Value(display_id));
    auto title = trav_str(jget(clip, "title"));
    if (!title) title = trav_str(jget(clip, "display_title"));
    if (!title) title = jstr(episode, "name");
    info.set("title", str_or_null(title));
    Value description = jval_or_null(clip, "description");
    if (!description.truthy())
        description = jval_or_null(episode, "description");
    info.set("description", description);
    info.set("duration", jval_or_null(clip, "duration"));
    info.set("thumbnail",
             str_or_null(trav_str(jpath(episode, {"image", "url"}))));
    std::optional<long long> timestamp;
    if (auto created = jstr(episode, "dateCreated"))
        timestamp = unified_timestamp(*created);
    info.set("timestamp", ll_or_null(timestamp));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    auto episode_number = trav_int(jget(clip, "episode_no"));
    if (!episode_number) episode_number = trav_int(jget(clip, "episodeno"));
    if (!episode_number)
        episode_number = trav_int(jget(episode, "episodeNumber"));
    info.set("episode_number", ll_or_null(episode_number));
    const Value* actors = jget(episode, "actor");
    if (actors && actors->is_array()) {
        Value cast = Value::array({});
        for (const auto& actor : actors->as_array())
            if (auto name = trav_str(jget(actor, "name")))
                cast.as_array().push_back(Value(*name));
        info.set("cast", cast);
    } else {
        info.set("cast", Value());
    }
    static const std::map<std::string, int> kAgeRatings = {
        {"ADULTS", 18}, {"teens", 13}};
    auto rating = jstr(clip, "internal_age_rating");
    info.set("age_limit",
             (rating && kAgeRatings.count(*rating))
                 ? Value(kAgeRatings.at(*rating))
                 : Value());
    return info;
IE_END

// =====================================================================
// arte.py (ArteTVBaseIE constants)
// =====================================================================

const char* kArteLanguages = "fr|de|en|es|it|pl";
const char* kArteApiBase = "https://api.arte.tv/api/player/v2";

// ArteTVIE._fix_accessible_subs_locale.
Value arte_fix_subs_locale(const Value& subs) {
    Value updated = Value::object({});
    if (!subs.is_object()) return updated;
    for (const auto& [lang, sub_formats] : subs.as_object()) {
        if (!sub_formats.is_array()) continue;
        for (const auto& fmt : sub_formats.as_array()) {
            std::string sub_url = jstr(fmt, "url").value_or("");
            std::optional<std::string> suffix;
            if (!findall_regex(R"RE([_-]MAL[._-])RE", sub_url).empty())
                suffix = "acc";
            else if (!contains(sub_url, "_VO"))
                suffix = "forced";
            std::string key = join_nonempty({lang, suffix});
            Value* arr = updated.find(key);
            if (!arr) {
                updated.set(key, Value::array({}));
                arr = updated.find(key);
            }
            arr->as_array().push_back(fmt);
        }
    }
    return updated;
}

IE_CLASS(ArteTVIE, "ArteTV",
         // Python (?x) verbose pattern, compacted.
         R"RE((?:https?://(?:(?:www\.)?arte\.tv/(?P<lang>fr|de|en|es|it|pl)/videos|api\.arte\.tv/api/player/v\d+/config/(?P<lang_2>fr|de|en|es|it|pl))|arte://program)/(?P<id>\d{6}-\d{3}-[AF]|LIVE))RE")
    auto named = match_valid_url(url).first;
    std::string video_id = named["id"];
    std::optional<std::string> lang;
    if (named.count("lang")) lang = named["lang"];
    else if (named.count("lang_2")) lang = named["lang_2"];
    static const std::map<std::string, std::string> kLangMap = {
        {"fr", "F"}, {"de", "A"}, {"en", "E[ANG]"}, {"es", "E[ESP]"},
        {"it", "E[ITA]"}, {"pl", "E[POL]"}, {"mul", "EU"}};
    std::optional<std::string> language_code;
    if (lang && kLangMap.count(*lang)) language_code = kLangMap.at(*lang);

    // Python f-string: a missing lang (arte://program) becomes "None".
    auto config = ctx.json(std::string(kArteApiBase) + "/config/" +
                               (lang ? *lang : std::string("None")) + "/" +
                               video_id,
                           video_id, true, std::nullopt, {},
                           {{"x-validated-age", "18"}});
    Value cfg = config ? *config : Value::object({});
    Value attributes = jval_or_null(jval_or_null(cfg, "data"), "attributes");

    Value geoblocking =
        jval_or_null(jval_or_null(attributes, "restriction"), "geoblocking");
    if (geoblocking.is_object() &&
        jval_or_null(geoblocking, "restrictedArea").truthy()) {
        std::string code = py_str(jval_or_null(geoblocking, "code"));
        static const std::map<std::string, std::vector<std::string>>
            kCountries = {
                {"DE_FR",
                 {"BL", "DE", "FR", "GF", "GP", "MF", "MQ", "NC", "PF", "PM",
                  "RE", "WF", "YT"}},
                {"EUR_DE_FR",
                 {"AT", "BL", "CH", "DE", "FR", "GF", "GP", "LI", "MC", "MF",
                  "MQ", "NC", "PF", "PM", "RE", "WF", "YT"}},
                {"SAT",
                 {"AD", "AT", "AX", "BG", "BL", "CH", "CY", "CZ", "DE", "DK",
                  "EE", "ES", "FI", "FR", "GB", "GF", "GR", "HR", "HU", "IE",
                  "IS", "IT", "KN", "LI", "LT", "LU", "LV", "MC", "MF", "MQ",
                  "MT", "NC", "NL", "NO", "PF", "PL", "PM", "PT", "RE", "RO",
                  "SE", "SI", "SK", "SM", "VA", "WF", "YT"}},
            };
        auto countries = kCountries.count(code)
                             ? kCountries.at(code)
                             : std::vector<std::string>{"DE", "FR"};
        throw GeoRestrictedError("Video restricted to '" + code + "'",
                                 countries);
    }
    if (!jval_or_null(attributes, "rights").truthy())
        throw ExtractorError(
            "Video is not available in this language edition of Arte or "
            "broadcast rights expired",
            true);

    Value formats = Value::array({});
    Value secondary_formats = Value::array({});
    Value subtitles = Value::object({});
    const Value* streams = jget(attributes, "streams");
    if (streams && streams->is_array()) {
        for (const auto& stream : streams->as_array()) {
            const Value* versions = jget(stream, "versions");
            Value stream_version =
                (versions && versions->is_array() &&
                 !versions->as_array().empty())
                    ? versions->as_array()[0]
                    : Value::object({});
            std::string version_code =
                trav_str(jpath(stream_version, {"eStat", "ml5"})).value_or("");

            long long lang_pref = -1;
            auto m = findall_regex(
                R"RE(^V(O?)([FA]|E\[[A-Z]+\]|EU)?(AUD|)(?:(-ST)(M?)([FA]|E\[[A-Z]+\]|EU))?)RE",
                version_code);
            if (!m.empty() && m[0].size() >= 7) {
                // Python: int(''.join('01'[x] for x in (...))) -- the
                // bit string read as a decimal number.
                auto bit = [](bool b) { return b ? '1' : '0'; };
                std::string bits;
                bits += bit(language_code && m[0][2] == *language_code);
                bits += bit(m[0][3].empty());
                bits += bit(!m[0][1].empty());
                bits += bit(language_code && m[0][6] == *language_code);
                bits += bit(m[0][4].empty());
                bits += bit(m[0][5].empty());
                lang_pref = std::stoll(bits);
            }
            std::string short_label =
                trav_str(jget(stream_version, "shortLabel")).value_or("?");
            std::string protocol = jstr(stream, "protocol").value_or("");
            std::string label =
                jstr(stream_version, "label").value_or("unknown");
            std::string format_note = label + " [" + short_label + "]";
            if (contains(protocol, "HLS")) {
                M3u8Opts o;
                o.ext = std::string("mp4");
                o.m3u8_id = version_code;
                o.fatal = false;
                auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                    jstr(stream, "url").value_or(""), video_id, o);
                bool secondary = starts_with(short_label, "cc") ||
                                 starts_with(short_label, "OGsub");
                for (auto& fmt : fmts) {
                    fmt.set("format_note", Value(format_note));
                    fmt.set("language_preference",
                            Value(static_cast<double>(lang_pref)));
                    (secondary ? secondary_formats : formats)
                        .as_array()
                        .push_back(fmt);
                }
                subtitles = merge_subtitles(
                    {arte_fix_subs_locale(subs)}, subtitles);
            } else if (protocol == "HTTPS" || protocol == "RTMP") {
                Value fmt = Value::object({});
                fmt.set("format_id", Value(protocol + "-" + version_code));
                fmt.set("url", jval_or_null(stream, "url"));
                fmt.set("format_note", Value(format_note));
                fmt.set("language_preference",
                        Value(static_cast<double>(lang_pref)));
                formats.as_array().push_back(fmt);
            } else if (ctx.warn) {
                ctx.warn("Skipping stream with unknown protocol " + protocol);
            }
        }
    }
    for (const auto& fmt : secondary_formats.as_array())
        formats.as_array().push_back(fmt);
    remove_duplicate_formats(formats);

    Value metadata = jval_or_null(attributes, "metadata");
    Value info = Value::object({});
    info.set("id", jval_or_null(metadata, "providerId"));
    info.set("webpage_url",
             str_or_null(trav_str(jpath(metadata, {"link", "url"}))));
    auto title = trav_str(jget(metadata, "subtitle"));
    if (!title) title = trav_str(jget(metadata, "title"));
    info.set("title", str_or_null(title));
    Value subtitle = jval_or_null(metadata, "subtitle");
    info.set("alt_title", subtitle.truthy()
                              ? jval_or_null(metadata, "title")
                              : Value());
    info.set("description", jval_or_null(metadata, "description"));
    info.set("duration",
             jval_or_null(jval_or_null(metadata, "duration"), "seconds"));
    info.set("language", jval_or_null(metadata, "language"));
    std::optional<long long> timestamp;
    if (auto begin = trav_str(jpath(attributes, {"rights", "begin"})))
        timestamp = parse_iso8601(*begin);
    info.set("timestamp", ll_or_null(timestamp));
    Value live = jval_or_null(attributes, "live");
    info.set("is_live", Value(live.truthy()));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    Value thumbnails = Value::array({});
    const Value* images = jget(metadata, "images");
    if (images && images->is_array()) {
        for (const auto& image : images->as_array()) {
            auto image_url = trav_url(jget(image, "url"));
            if (!image_url) continue;
            Value thumb = Value::object({});
            thumb.set("url", Value(*image_url));
            thumb.set("id", jval_or_null(image, "caption"));
            thumbnails.as_array().push_back(thumb);
        }
    }
    info.set("thumbnails", thumbnails);
    const Value* elements = jpath(attributes, {"chapters", "elements"});
    if (elements && elements->is_array() && !elements->as_array().empty()) {
        Value chapters = Value::array({});
        for (const auto& element : elements->as_array()) {
            Value chapter = Value::object({});
            if (const Value* start = jget(element, "startTime"))
                chapter.set("start_time", *start);
            if (auto chapter_title = trav_str(jget(element, "title")))
                chapter.set("title", Value(*chapter_title));
            chapters.as_array().push_back(chapter);
        }
        info.set("chapters", chapters);
    } else {
        info.set("chapters", Value());
    }
    return info;
IE_END

IE_CLASS(ArteTVEmbedIE, "ArteTVEmbed",
         R"RE(https?://(?:www\.)?arte\.tv/player/v\d+/index\.php\?.*?\bjson_url=.+)RE")
    auto qs = parse_qs(url);
    const std::vector<std::string>* json_urls = qs.get("json_url");
    std::string json_url =
        (json_urls && !json_urls->empty()) ? (*json_urls)[0] : "";
    // ArteTVIE._match_id(json_url)
    std::optional<std::string> video_id;
    ArteTVIE arte;
    video_id = arte.match_id(json_url);
    return url_result(json_url, std::string("ArteTV"), video_id);
IE_END

// Deviation: _API_TOKEN is a hardcoded secret in arte.py; a placeholder
// Bearer token is sent instead, so the opa programs endpoint will not
// authenticate against the real site.
IE_CLASS(ArteTVPlaylistIE, "ArteTVPlaylist",
         R"RE(https?://(?:www\.)?arte\.tv/(?P<lang>fr|de|en|es|it|pl)/videos/(?P<id>RC-\d{6}))RE")
    auto named = match_valid_url(url).first;
    std::string lang = named["lang"];
    std::string playlist_id = named["id"];

    auto playlist_resp = ctx.json(
        "https://api.arte.tv/api/opa/v3/programs/" + lang + "/" + playlist_id,
        playlist_id, true, std::nullopt, {},
        {{"Authorization", "Bearer PLACEHOLDER"}});
    Value playlist_info = Value::object({});
    const Value* programs =
        playlist_resp ? jget(*playlist_resp, "programs") : nullptr;
    if (programs && programs->is_array()) {
        for (const auto& program : programs->as_array()) {
            if (program.is_object()) {
                playlist_info = program;
                break;
            }
        }
    }
    auto title = trav_str(jget(playlist_info, "title"));
    auto description = trav_str(jget(playlist_info, "shortDescription"));

    std::vector<std::string> season_ids;
    const Value* children = jget(playlist_info, "children");
    if (children && children->is_array()) {
        for (const auto& child : children->as_array()) {
            if (jstr(child, "catalogType").value_or("") != "SEASON") continue;
            if (auto program_id = trav_str(jget(child, "programId")))
                season_ids.push_back(*program_id);
        }
    }
    if (!season_ids.empty()) {
        // _season_entries generator, materialized eagerly.
        Value entries = Value::array({});
        for (const auto& season_id : season_ids) {
            auto season_data = ctx.json(
                std::string(kArteApiBase) + "/playlist/" + lang + "/" +
                    season_id,
                season_id, true, std::nullopt, {},
                {{"x-validated-age", "18"}});
            const Value* items =
                season_data
                    ? jpath(*season_data, {"data", "attributes", "items"})
                    : nullptr;
            if (!items || !items->is_array()) continue;
            for (const auto& video : items->as_array()) {
                auto provider_id = jval_or_null(video, "providerId");
                auto link_url = trav_str(jpath(video, {"link", "url"}));
                if (!provider_id.truthy() || !link_url || link_url->empty())
                    continue;
                Value entry = Value::object({});
                entry.set("_type", Value("url_transparent"));
                entry.set("ie_key", Value("ArteTV"));
                entry.set("url", Value(*link_url));
                set_opt(entry, "id", trav_str(jget(video, "providerId")));
                set_opt(entry, "title", trav_str(jget(video, "title")));
                set_opt(entry, "alt_title", trav_str(jget(video, "subtitle")));
                set_opt_ll(entry, "duration",
                           trav_int(jpath(video, {"duration", "seconds"})));
                set_opt_ll(entry, "age_limit",
                           trav_int(jget(video, "ageRating")));
                entries.as_array().push_back(entry);
            }
        }
        return playlist_result(entries, playlist_id, title, description);
    }

    Value entries = Value::array({});
    const Value* videos = jget(playlist_info, "videos");
    if (videos && videos->is_array()) {
        for (const auto& show : videos->as_array()) {
            if (jstr(show, "kind").value_or("") != "SHOW") continue;
            auto show_url = trav_url(jget(show, "url"));
            if (!show_url) continue;
            entries.as_array().push_back(
                url_result(*show_url, std::string("ArteTV")));
        }
    }
    return playlist_result(entries, playlist_id, title, description);
IE_END

// Deviation: Python suitable() excludes ArteTV/ArteTVPlaylist URLs;
// suitable() is not virtual, so those extractors are registered first
// and routing matches Python (see TuneInPodcast note).
IE_CLASS(ArteTVCategoryIE, "ArteTVCategory",
         R"RE(https?://(?:www\.)?arte\.tv/(?P<lang>fr|de|en|es|it|pl)/videos/(?P<id>[\w-]+(?:/[\w-]+)*)/?\s*$)RE")
    auto named = match_valid_url(url).first;
    std::string lang = named["lang"];
    std::string playlist_id = named["id"];
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");

    ArteTVIE arte_ie;
    ArteTVPlaylistIE playlist_ie;
    std::vector<std::string> items;
    // Python's (?P=q) backreference spelled as two quoted variants;
    // the unquoted (\b) variant is not matched.
    std::string pattern = R"RE(<a\b[^>]*?href\s*=\s*["'](https?://www\.arte\.tv/)RE" +
                          lang + R"RE(/videos/[\w/-]+)["'])RE";
    for (const auto& groups : findall_regex(pattern, *webpage)) {
        if (groups.size() < 2) continue;
        const std::string& video = groups[1];
        if (video == url) continue;
        if (arte_ie.suitable(video) || playlist_ie.suitable(video))
            items.push_back(video);
    }

    auto generic = generic_title("", *webpage, std::string(""));
    std::string title_part = generic.value_or("");
    if (auto bar = title_part.rfind('|'); bar != std::string::npos)
        title_part = title_part.substr(0, bar);
    auto title = strip_or_none(Value(title_part));
    Value result = playlist_from_matches(items, playlist_id, title);
    result.set("description",
               str_or_null(og_search_description(*webpage,
                                                 nonfatal_opts(ctx))));
    return result;
IE_END

// =====================================================================
// bandcamp.py (BandcampBaseIE helpers)
// =====================================================================

// Deviation: BandcampBaseIE._download_webpage's impersonation retry on
// a "Client Challenge" page is not ported (no impersonation in the
// injected fetcher); the page is returned as-is.
std::string bandcamp_webpage(ExtractContext& ctx, const std::string& url,
                             const std::string& video_id) {
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    return *webpage;
}

// BandcampBaseIE._extract_data_attr. Note Python passes fatal only to
// _parse_json; the regex search itself is always fatal, so a missing
// attribute raises even with fatal=false (preserved here).
Value bandcamp_data_attr(ExtractContext& ctx, const std::string& webpage,
                         const std::string& video_id,
                         const std::string& attr = "tralbum",
                         bool fatal = true) {
    SearchOpts o;
    o.fatal = true;
    o.dotall = true;
    o.warn = ctx.warn;
    auto found = html_search_regex_group(
        {"data-" + attr + R"RE(=(["'])(?P<data>\{.+?\})\1)RE"}, webpage,
        attr + " data", "data", o);
    if (!found || !found->is_string())
        throw RegexNotFoundError("Unable to extract " + attr + " data");
    auto parsed = parse_json_ie(found->as_string(), video_id, nullptr, fatal,
                                "", false, ctx.warn);
    return parsed ? *parsed : Value();
}

IE_CLASS(BandcampIE, "Bandcamp",
         R"RE(https?://(?P<uploader>[^/]+)\.bandcamp\.com/track/(?P<id>[^/?#&]+))RE")
    auto named = match_valid_url(url).first;
    std::string title_slug = named["id"];
    std::string uploader = named["uploader"];
    std::string webpage = bandcamp_webpage(ctx, url, title_slug);
    Value tralbum = bandcamp_data_attr(ctx, webpage, title_slug);
    auto thumbnail = og_search_thumbnail(webpage, nonfatal_opts(ctx));

    std::optional<std::string> track_id;
    std::optional<std::string> track;
    std::optional<long long> track_number;
    std::optional<double> duration;
    Value formats = Value::array({});

    const Value* trackinfo = jget(tralbum, "trackinfo");
    Value track_info = (trackinfo && trackinfo->is_array() &&
                        !trackinfo->as_array().empty() &&
                        trackinfo->as_array()[0].is_object())
                           ? trackinfo->as_array()[0]
                           : Value();
    if (track_info.is_object()) {
        const Value* file = jget(track_info, "file");
        if (file && file->is_object()) {
            for (const auto& [format_id, format_url_v] : file->as_object()) {
                auto format_url = trav_url(&format_url_v);
                if (!format_url) continue;
                size_t dash = format_id.find('-');
                std::string ext = format_id.substr(0, dash);
                std::string abr_str =
                    dash == std::string::npos ? "" : format_id.substr(dash + 1);
                Value fmt = Value::object({});
                fmt.set("format_id", Value(format_id));
                fmt.set("url",
                        Value(proto_relative_url(*format_url, "http:")));
                fmt.set("ext", Value(ext));
                fmt.set("vcodec", Value("none"));
                fmt.set("acodec", Value(ext));
                fmt.set("abr", ll_or_null(int_or_none(Value(abr_str))));
                formats.as_array().push_back(fmt);
            }
        }
        track = jstr(track_info, "title");
        Value raw_id = jval_or_null(track_info, "track_id");
        if (!raw_id.truthy()) raw_id = jval_or_null(track_info, "id");
        track_id = str_or_none(raw_id);
        track_number = trav_int(jget(track_info, "track_num"));
        const Value* dur = jget(track_info, "duration");
        duration = dur ? float_or_none(*dur) : std::nullopt;
    }

    Value embed = bandcamp_data_attr(ctx, webpage, title_slug, "embed", false);
    Value current = jval_or_null(tralbum, "current");
    if (!current.truthy()) current = Value::object({});
    auto artist = jstr(embed, "artist");
    if (!artist || artist->empty()) artist = jstr(current, "artist");
    if (!artist || artist->empty()) artist = jstr(tralbum, "artist");

    std::optional<std::string> album_artist;
    {
        SearchOpts o = nonfatal_opts(ctx);
        o.dotall = true;
        auto found = html_search_regex(
            {R"RE(<h3 class="albumTitle">[\S\s]*?by\s*<span>\s*<a href="[^>]+">\s*([^>]+?)\s*</a>)RE"},
            webpage, "album artist", o);
        if (found && found->is_string()) album_artist = found->as_string();
    }
    auto publish_date = jstr(current, "publish_date");
    if (!publish_date || publish_date->empty())
        publish_date = jstr(tralbum, "album_publish_date");
    std::optional<long long> timestamp;
    if (publish_date) timestamp = unified_timestamp(*publish_date);

    auto download_link = jstr(tralbum, "freeDownloadPage");
    if (download_link && !download_link->empty()) {
        track_id = py_str(jval_or_null(tralbum, "id"));
        std::string download_webpage =
            bandcamp_webpage(ctx, *download_link, *track_id);
        Value blob = bandcamp_data_attr(ctx, download_webpage, *track_id,
                                        "blob");
        Value info;
        for (const char* key : {"digital_items", "download_items"}) {
            const Value* items = jget(blob, key);
            if (items && items->is_array() && !items->as_array().empty() &&
                items->as_array()[0].is_object()) {
                info = items->as_array()[0];
                break;
            }
        }
        if (info.is_object()) {
            const Value* downloads = jget(info, "downloads");
            if (downloads && downloads->is_object()) {
                if (!track) track = jstr(info, "title");
                if (!artist) artist = jstr(info, "artist");
                if (!thumbnail) thumbnail = jstr(info, "thumb_url");

                std::map<std::string, std::string> download_formats;
                const Value* formats_list = jget(blob, "download_formats");
                if (formats_list && formats_list->is_array()) {
                    for (const auto& f : formats_list->as_array()) {
                        auto name = jstr(f, "name");
                        auto ext = jstr(f, "file_extension");
                        if (name && ext) {
                            std::string e = *ext;
                            size_t a = e.find_first_not_of('.');
                            size_t b = e.find_last_not_of('.');
                            download_formats[*name] =
                                a == std::string::npos
                                    ? ""
                                    : e.substr(a, b - a + 1);
                        }
                    }
                }
                for (const auto& [raw_format_id, f] :
                     downloads->as_object()) {
                    auto format_url = jstr(f, "url");
                    if (!format_url || format_url->empty()) continue;
                    // Deviation: .rand is deterministic 0 (Python:
                    // int(time.time() * 1000 * random.random())).
                    std::string stat_url = update_url_query(
                        replace_all(*format_url, "/download/",
                                    "/statdownload/"),
                        {{".rand", {"0"}}});
                    std::string format_id =
                        jstr(f, "encoding_name").value_or(raw_format_id);
                    auto stat = download_json(
                        ctx.fetch, stat_url, *track_id, std::nullopt, false,
                        std::nullopt, {}, {},
                        [](const std::string& s) {
                            size_t a = s.find('{');
                            size_t b = s.rfind('}');
                            if (a == std::string::npos ||
                                b == std::string::npos || b < a)
                                return s;
                            return s.substr(a, b - a + 1);
                        },
                        ctx.warn);
                    if (!stat || !stat->truthy()) continue;
                    auto retry_url = trav_url(jget(*stat, "retry_url"));
                    if (!retry_url) continue;
                    Value fmt = Value::object({});
                    fmt.set("url",
                            Value(proto_relative_url(*retry_url, "http:")));
                    auto ext_it = download_formats.find(format_id);
                    fmt.set("ext", ext_it != download_formats.end()
                                       ? Value(ext_it->second)
                                       : Value());
                    fmt.set("format_id", Value(format_id));
                    fmt.set("format_note", jval_or_null(f, "description"));
                    auto size_mb = jstr(f, "size_mb");
                    fmt.set("filesize",
                            ll_or_null(size_mb ? parse_filesize(*size_mb)
                                               : std::nullopt));
                    fmt.set("vcodec", Value("none"));
                    fmt.set("acodec",
                            Value(format_id.substr(0, format_id.find('-'))));
                    formats.as_array().push_back(fmt);
                }
            }
        }
    }

    std::optional<std::string> title;
    if (artist && !artist->empty())
        title = *artist + " - " + track.value_or("None");
    else
        title = track;
    if (!duration || *duration == 0) {
        auto meta_duration =
            html_search_meta({"duration"}, webpage, std::string("duration"),
                             nonfatal_opts(ctx));
        duration = meta_duration ? float_or_none(Value(*meta_duration))
                                 : std::nullopt;
    }
    std::optional<long long> release_timestamp;
    if (auto release = jstr(tralbum, "album_release_date"))
        release_timestamp = unified_timestamp(*release);

    Value tags = Value::array({});
    for (const auto& element : get_elements_by_class("tag", webpage)) {
        if (auto cleaned = clean_html(element))
            tags.as_array().push_back(Value(*cleaned));
    }

    Value info = Value::object({});
    info.set("id", str_or_null(track_id));
    info.set("title", str_or_null(title));
    info.set("thumbnail", str_or_null(thumbnail));
    info.set("uploader", str_or_null(artist));
    info.set("uploader_id", Value(uploader));
    info.set("uploader_url", Value("https://" + uploader + ".bandcamp.com"));
    info.set("timestamp", ll_or_null(timestamp));
    info.set("release_timestamp", ll_or_null(release_timestamp));
    info.set("duration", num_or_null(duration));
    info.set("track", str_or_null(track));
    info.set("track_number", ll_or_null(track_number));
    info.set("track_id", str_or_null(track_id));
    info.set("artist", str_or_null(artist));
    info.set("album", jval_or_null(embed, "album_title"));
    info.set("album_artist", str_or_null(album_artist));
    info.set("formats", formats);
    info.set("tags", tags);
    return info;
IE_END

// Python suitable() excludes Weekly/track URLs, but those patterns
// (/radio?show=, /track/) are disjoint from /album/, so the
// exclusion can never trigger; no override needed.
IE_CLASS(BandcampAlbumIE, "BandcampAlbum",
         R"RE(https?://(?:(?P<subdomain>[^.]+)\.)?bandcamp\.com/album/(?P<id>[^/?#&]+))RE")
    auto [named, groups] = match_valid_url(url);
    std::optional<std::string> uploader_id;
    if (named.count("subdomain")) uploader_id = named["subdomain"];
    std::string album_id = named["id"];
    std::string playlist_id = album_id.empty()
                                  ? uploader_id.value_or("")
                                  : album_id;
    std::string webpage = bandcamp_webpage(ctx, url, playlist_id);
    Value tralbum = bandcamp_data_attr(ctx, webpage, playlist_id);
    const Value* track_info = jget(tralbum, "trackinfo");
    if (!track_info || !track_info->truthy())
        throw ExtractorError("The page doesn't contain any tracks");
    Value entries = Value::array({});
    if (track_info->is_array()) {
        for (const auto& t : track_info->as_array()) {
            if (!jval_or_null(t, "duration").truthy()) continue;
            Value raw_id = jval_or_null(t, "track_id");
            if (!raw_id.truthy()) raw_id = jval_or_null(t, "id");
            entries.as_array().push_back(url_result(
                urljoin(url, jstr(t, "title_link").value_or(""))
                    .value_or(""),
                std::string("Bandcamp"), str_or_none(raw_id),
                jstr(t, "title")));
        }
    }
    Value current = jval_or_null(tralbum, "current");
    if (!current.truthy()) current = Value::object({});
    Value info = Value::object({});
    info.set("_type", Value("playlist"));
    info.set("uploader_id", str_or_null(uploader_id));
    info.set("id", Value(playlist_id));
    info.set("title", jval_or_null(current, "title"));
    info.set("description", jval_or_null(current, "about"));
    info.set("entries", entries);
    return info;
IE_END

IE_CLASS(BandcampWeeklyIE, "BandcampWeekly",
         R"RE(https?://(?:www\.)?bandcamp\.com/radio/?\?(?:[^#]+&)?show=(?P<id>\d+))RE")
    std::string show_id = match_id(url).value_or("");
    Value body = Value::object({});
    body.set("item_id", Value(static_cast<double>(std::stoll(show_id))));
    body.set("item_type", Value("radio"));
    auto resp = download_json(
        ctx.fetch, "https://bandcamp.com/api/player/2/player_data_web",
        show_id, std::nullopt, true, body.dump(),
        {{"Content-Type", "application/json"}}, {}, nullptr, ctx.warn);
    Value show_data = resp ? jval_or_null(*resp, "tracklist") : Value();
    Value audio_data = jval_or_null(show_data, "compiledTrack");
    std::string stream_url = jstr(audio_data, "streamUrl").value_or("");

    std::optional<std::string> format_id;
    {
        auto qs = parse_qs(stream_url);
        if (const auto* enc = qs.get("enc"); enc && !enc->empty())
            format_id = enc->back();
    }
    std::string encoding, bitrate_str;
    if (format_id) {
        size_t dash = format_id->find('-');
        encoding = format_id->substr(0, dash);
        if (dash != std::string::npos) bitrate_str = format_id->substr(dash + 1);
    }
    auto series_title = jstr(show_data, "subtitle");
    std::optional<long long> release_timestamp;
    if (auto date = jstr(show_data, "date"))
        release_timestamp = unified_timestamp(*date);
    std::optional<std::string> release_date;
    if (release_timestamp)
        release_date = strftime_or_none(*release_timestamp, "%Y-%m-%d");

    Value fmt = Value::object({});
    fmt.set("url", Value(stream_url));
    fmt.set("format_id", str_or_null(format_id));
    fmt.set("ext", Value(encoding.empty() ? "mp3" : encoding));
    fmt.set("acodec", encoding.empty() ? Value() : Value(encoding));
    fmt.set("vcodec", Value("none"));
    fmt.set("abr", ll_or_null(int_or_none(Value(bitrate_str))));

    Value info = Value::object({});
    info.set("id", Value(show_id));
    info.set("episode_id", Value(show_id));
    info.set("episode", jval_or_null(show_data, "title"));
    info.set("title",
             Value(join_nonempty({series_title, release_date}, ", ")));
    info.set("series", str_or_null(series_title));
    std::optional<std::string> thumbnail;
    {
        Value image_id = jval_or_null(show_data, "imageId");
        std::string formatted = format_field(
            show_data, Value("imageId"),
            "https://f4.bcbits.com/img/%s_0.jpg", Value(), "");
        if (!formatted.empty()) thumbnail = formatted;
        (void)image_id;
    }
    info.set("thumbnail", str_or_null(thumbnail));
    info.set("description", jval_or_null(show_data, "description"));
    const Value* dur = jget(audio_data, "duration");
    info.set("duration", num_or_null(dur ? float_or_none(*dur)
                                         : std::nullopt));
    info.set("release_timestamp", ll_or_null(release_timestamp));
    info.set("formats", Value::array({fmt}));
    return info;
IE_END

IE_CLASS(BandcampUserIE, "BandcampUser",
         // (?!www\.) encoded in the id group: exactly "www" is excluded.
         R"RE(https?://(?P<id>(?:[^.]{1,2}|[^.]{4,}|[^w.][^.][^.]|w[^w.][^.]|ww[^w.]))\.bandcamp\.com(?:/music)?/?(?:[#?]|$))RE")
    std::string uploader = match_id(url).value_or("");
    std::string webpage = bandcamp_webpage(ctx, url, uploader);

    // _yield_items, materialized eagerly.
    std::vector<std::string> items;
    for (const auto& groups : findall_regex(
             R"RE(<li data-item-id=["'][^>]+>\s*<a href=["']([^"']+))RE",
             webpage)) {
        if (groups.size() < 2) continue;
        // Python's (?![^"'/]*?/merch) lookahead, as a filter.
        if (!findall_regex(R"RE(^[^"'/]*?/merch)RE", groups[1]).empty())
            continue;
        items.push_back(groups[1]);
    }
    if (items.empty()) {
        for (const auto& groups : findall_regex(
                 R"RE(<div[^>]+trackTitle["'][^"']+["']([^"']+))RE",
                 webpage)) {
            if (groups.size() >= 2) items.push_back(groups[1]);
        }
    }
    if (auto grid = get_element_html_by_id("music-grid", webpage)) {
        Value attrs = extract_attributes(*grid);
        if (auto client_items = jstr(attrs, "data-client-items")) {
            auto parsed = parse_json_ie(*client_items, uploader, nullptr,
                                        false, "", false, ctx.warn);
            if (parsed && parsed->is_array()) {
                for (const auto& item : parsed->as_array())
                    if (auto page_url = trav_str(jget(item, "page_url")))
                        items.push_back(*page_url);
            }
        }
    }

    // playlist_from_matches(getter=urljoin(url)): resolve + dedup.
    std::vector<std::string> resolved;
    for (const auto& item : items)
        resolved.push_back(urljoin(url, item).value_or(item));
    return playlist_from_matches(resolved, uploader,
                                 "Discography of " + uploader);
IE_END

}  // namespace

void register_final49_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<TuneInStationIE>());
    // Episode before Podcast: suitable() override (see above).
    out.push_back(std::make_shared<TuneInPodcastEpisodeIE>());
    out.push_back(std::make_shared<TuneInPodcastIE>());
    out.push_back(std::make_shared<TuneInEmbedIE>());
    out.push_back(std::make_shared<TuneInShortenerIE>());
    out.push_back(std::make_shared<ViuIE>());
    out.push_back(std::make_shared<ViuPlaylistIE>());
    out.push_back(std::make_shared<ViuOTTIE>());
    out.push_back(std::make_shared<ViuOTTIndonesiaIE>());
    // ArteTV/Playlist before Category: suitable() override.
    out.push_back(std::make_shared<ArteTVIE>());
    out.push_back(std::make_shared<ArteTVEmbedIE>());
    out.push_back(std::make_shared<ArteTVPlaylistIE>());
    out.push_back(std::make_shared<ArteTVCategoryIE>());
    // Weekly/track before Album/User: suitable() override + www root.
    out.push_back(std::make_shared<BandcampWeeklyIE>());
    out.push_back(std::make_shared<BandcampIE>());
    out.push_back(std::make_shared<BandcampAlbumIE>());
    out.push_back(std::make_shared<BandcampUserIE>());
}

}  // namespace ytdlp
