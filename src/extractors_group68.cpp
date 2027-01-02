// Site extractors, group 68. See extractors_group68.hpp.
#include "extractors_group68.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "extractor_common.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include "cookies.hpp"  // base64_decode_str
#include "downloader_fc2.hpp"  // fc2_ws_url / fc2_negotiate_hls
#include "downloader_websocket.hpp"  // ws_connect_text

namespace ytdlp {
namespace {

const Value* jget(const Value& v, const std::string& key) {
    return v.is_object() ? v.find(key) : nullptr;
}
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    return f && f->is_string() ? std::optional<std::string>(f->as_string())
                               : std::nullopt;
}
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    if (f->is_string()) return f->as_string();
    if (f->is_number())
        return std::to_string(static_cast<long long>(f->as_number()));
    return std::nullopt;
}
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
std::optional<std::string> rx_opt(const std::vector<std::string>& pats,
                                  const std::string& text,
                                  const std::string& name,
                                  const std::string& group = "1") {
    SearchOpts o;
    o.fatal = false;
    bool numeric = !group.empty() &&
                   std::all_of(group.begin(), group.end(),
                               [](unsigned char c) { return std::isdigit(c); });
    auto v = numeric ? search_regex_group(pats, text, name, std::stoi(group), o)
                     : search_regex_group(pats, text, name, group, o);
    return v && v->is_string() ? std::optional<std::string>(v->as_string())
                               : std::nullopt;
}
std::string rx_fatal(const std::vector<std::string>& pats,
                     const std::string& text, const std::string& name,
                     const std::string& group = "1") {
    auto v = rx_opt(pats, text, name, group);
    if (!v) throw RegexNotFoundError("Unable to extract " + name);
    return *v;
}
Value arr_or_empty(const Value* v) {
    return v && v->is_array() ? *v : Value(Value::Array{});
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {
#define IE_END } };

std::vector<std::string> find_all(const std::string& pattern,
                                  const std::string& text,
                                  const std::string& group = "1") {
    std::vector<std::string> out;
    std::string rest = text;
    while (true) {
        auto m = rx_opt({pattern}, rest, "find_all", group);
        if (!m) break;
        out.push_back(*m);
        auto pos = rest.find(*m);
        if (pos == std::string::npos) break;
        rest = rest.substr(pos + m->size());
        if (rest.empty()) break;
    }
    return out;
}
std::optional<std::string> meta_opt2(const std::vector<std::string>& names,
                                     const std::string& html) {
    SearchOpts o;
    o.fatal = false;
    return html_search_meta(names, html, std::nullopt, o);
}
std::optional<std::string> og_opt(const std::string& prop,
                                  const std::string& html) {
    SearchOpts o;
    o.fatal = false;
    return og_search_property({prop}, html, std::nullopt, o);
}
std::string remove_end_str(std::optional<std::string> s,
                           const std::string& suffix) {
    if (!s) return "";
    if (s->size() >= suffix.size() &&
        s->compare(s->size() - suffix.size(), suffix.size(), suffix) == 0)
        return s->substr(0, s->size() - suffix.size());
    return *s;
}
Value formats_value(std::vector<Value>& formats) {
    Value::Array arr;
    for (auto& f : formats) arr.push_back(f);
    return Value(arr);
}


Value merge_subs(Value target, const Value& subs) {
    if (subs.is_object())
        for (auto& kv : subs.as_object()) {
            Value::Array list;
            const Value* cur = target.find(kv.first);
            if (cur && cur->is_array()) list = cur->as_array();
            if (kv.second.is_array())
                for (auto& e : kv.second.as_array()) list.push_back(e);
            target.set(kv.first, Value(list));
        }
    return target;
}
Value info_obj() { return Value::object({}); }
void set_str(Value& v, const char* k, const std::optional<std::string>& s) {
    v.set(k, str_or_null(s));
}
void set_ll(Value& v, const char* k, const std::optional<long long>& s) {
    v.set(k, ll_or_null(s));
}
std::optional<long long> jll(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    return f ? int_or_none(*f) : std::nullopt;
}
void add_m3u8(ExtractContext& ctx, const std::string& u,
              const std::string& id, std::vector<Value>& formats,
              Value& subtitles) {
    M3u8Opts o; o.ext = std::string("mp4"); o.m3u8_id = std::string("hls");
    o.fatal = false;
    auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(u, id, o);
    for (auto& f : fmts) formats.push_back(f);
    subtitles = merge_subs(subtitles, subs);
}
void add_mpd(ExtractContext& ctx, const std::string& u,
             const std::string& id, std::vector<Value>& formats,
             Value& subtitles) {
    ManifestOpts o; o.mpd_id = std::string("dash"); o.fatal = false;
    auto [fmts, subs] = ctx.mpd_formats_and_subtitles(u, id, o);
    for (auto& f : fmts) formats.push_back(f);
    subtitles = merge_subs(subtitles, subs);
}



// Deviations: TenPlay login/token refresh omitted (injected fetcher
// assumed authenticated), DAI auth-token POST query-ized, ad-filter /
// 1080p upgrade attempt omitted; FC2 login omitted, FC2Live WebSocket
// HLS discovery not ported (metadata only, formats empty); Newgrounds
// login omitted, user paging eager until empty page; TVer session
// creation kept but streaks key rotation simplified, TVerOlympic
// hard-coded api keys not embedded (streaks_info lookup / placeholder).

std::string strip_tags(const std::string& s) {
    auto c = clean_html(std::optional<std::string>(s));
    return c ? *c : s;
}

// ---- tenplay.py ----
IE_CLASS(TenPlayIE, "10play",
         R"RE(https?://(?:www\.)?10(?:play)?\.com\.au/(?:[^/?#]+/)+(?P<id>tpv\d{6}[a-z]{5}))RE")
    std::string content_id = match_id(url).value_or("");
    auto data_r = ctx.json("https://10.com.au/api/v1/videos/" + content_id,
                           content_id);
    Value data = data_r ? *data_r : info_obj();
    auto playback_r = ctx.json(
        "https://10.com.au/api/v1/videos/playback/" + content_id + "/",
        content_id, true, std::nullopt, {{"platform", "samsung"}},
        {{"TP-AcceptFeature", "v1/fw;v1/drm"}});
    Value playback = playback_r ? *playback_r : info_obj();
    const Value* dai = jget(playback, "dai");
    Value dai_v = dai ? *dai : info_obj();
    std::string content_source_id = jstr(dai_v, "contentSourceId").value_or("");
    std::string video_id = jstr(dai_v, "videoId").value_or("");
    auto auth_token = jstr(dai_v, "authToken");
    if (!auth_token) auth_token = jstr(playback, "authToken");
    if (!auth_token || auth_token->empty())
        throw ExtractorError("Failed to get DAI auth token");
    auto dai_r = ctx.json(
        "https://pubads.g.doubleclick.net/ondemand/hls/content/" +
            content_source_id + "/vid/" + video_id + "/streams",
        content_id, true, std::nullopt, {{"auth-token", *auth_token}});
    Value dai_data = dai_r ? *dai_r : info_obj();
    std::vector<Value> formats;
    Value subtitles = info_obj();
    if (auto manifest = jstr(dai_data, "stream_manifest"))
        add_m3u8(ctx, *manifest, content_id, formats, subtitles);
    Value info = info_obj();
    info.set("id", Value(jstr(data, "altId").value_or(content_id)));
    info.set("formats", formats_value(formats));
    auto caption = jstr(data, "captionUrl");
    if (caption && url_or_none(*caption)) {
        Value e = info_obj(); e.set("url", Value(*caption));
        Value subs = info_obj();
        subs.set("en", Value(Value::Array{e}));
        info.set("subtitles", subs);
    } else {
        info.set("subtitles", Value());
    }
    info.set("uploader", Value("Channel 10"));
    info.set("uploader_id", Value("2199827728001"));
    set_ll(info, "duration", jll(data, "duration"));
    set_str(info, "title", jstr(data, "subtitle"));
    set_str(info, "alt_title", jstr(data, "title"));
    set_str(info, "description", jstr(data, "description"));
    static const std::map<std::string, long long> ages = {
        {"G", 0}, {"PG", 15}, {"M", 15}, {"MA", 15},
        {"MA15+", 15}, {"R", 18}, {"X", 18}};
    auto cls = jstr(data, "classification");
    auto ait = cls ? ages.find(*cls) : ages.end();
    set_ll(info, "age_limit",
           ait != ages.end() ? std::optional<long long>(ait->second)
                             : std::nullopt);
    set_str(info, "series", jstr(data, "tvShow"));
    set_ll(info, "season_number", jll(data, "season"));
    set_ll(info, "episode_number", jll(data, "episode"));
    set_ll(info, "timestamp", jll(data, "published"));
    auto thumb = jstr(data, "imageUrl");
    set_str(info, "thumbnail",
            thumb && url_or_none(*thumb) ? thumb : std::nullopt);
    return info;
IE_END

IE_CLASS(TenPlaySeasonIE, "10play:season",
         R"RE(https?://(?:www\.)?10(?:play)?\.com\.au/(?P<show>[^/?#]+)/episodes/(?P<season>[^/?#]+)/?(?:$|[?#]))RE")
    auto show = rx_opt(
        {R"RE(10(?:play)?\.com\.au/([^/?#]+)/episodes/)RE"}, url, "show")
        .value_or("");
    auto season = rx_opt({R"RE(/episodes/([^/?#]+))RE"}, url, "season")
                      .value_or("");
    auto info_r = ctx.json("https://10.com.au/api/shows/" + show +
                               "/episodes/" + season,
                           show + "/" + season);
    Value season_info = info_r ? *info_r : info_obj();
    Value carousel = info_obj();
    std::optional<std::string> playlist_title;
    const Value* content = jget(season_info, "content");
    if (content && content->is_array() && !content->as_array().empty()) {
        Value first = content->as_array()[0];
        playlist_title = jstr(first, "title");
        const Value* comps = jget(first, "components");
        if (comps && comps->is_array())
            for (auto& c : comps->as_array()) {
                auto t = jstr(c, "title").value_or("");
                for (auto& ch : t) ch = std::tolower((unsigned char)ch);
                if (t == "episodes") { carousel = c; break; }
            }
    }
    std::string playlist_id = jstr_or_num(carousel, "tpId").value_or("");
    std::string load_more = jstr(carousel, "loadMoreUrl").value_or("");
    auto load_url = urljoin(url, load_more).value_or(load_more);
    Value::Array entries;
    std::vector<std::string> skip_ids;
    for (int page = 1; page <= 100; ++page) {
        std::string skip;
        for (size_t i = 0; i < skip_ids.size(); ++i) {
            if (i) skip += ",";
            skip += skip_ids[i];
        }
        auto r = ctx.json(load_url, playlist_id, true, std::nullopt,
                          {{"skipIds[]", skip}});
        Value chunk = r ? *r : info_obj();
        const Value* items = jget(chunk, "items");
        if (!items || !items->is_array() || items->as_array().empty())
            break;
        for (auto& ep : items->as_array()) {
            if (auto id = jstr_or_num(ep, "id")) skip_ids.push_back(*id);
            if (auto link = jstr(ep, "cardLink")) {
                auto abs = urljoin(url, *link).value_or(*link);
                entries.push_back(url_result(abs));
            }
        }
        const Value* has_more = jget(chunk, "hasMore");
        if (!has_more || !has_more->is_bool() || !has_more->as_bool())
            break;
    }
    return playlist_result(Value(entries), playlist_id, playlist_title);
IE_END

// ---- tvplay.py ----
IE_CLASS(TVPlayIE, "mtg",
         R"RE((?:mtg:|https?://(?:www\.)?(?:tvplay(?:\.skaties)?\.lv(?:/parraides)?|(?:tv3play|play\.tv3)\.lt(?:/programos)?|tv3play(?:\.tv3)?\.ee/sisu)/(?:[^/]+/)+)(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto video_r = ctx.json("http://playapi.mtgx.tv/v3/videos/" + video_id,
                            video_id);
    Value video = video_r ? *video_r : info_obj();
    auto streams_r = ctx.json(
        "http://playapi.mtgx.tv/v3/videos/stream/" + video_id, video_id);
    Value streams_v = streams_r ? *streams_r : info_obj();
    static const std::map<std::string, long long> quality = {
        {"hls", 0}, {"medium", 1}, {"high", 2}};
    std::vector<Value> formats;
    const Value* streams = jget(streams_v, "streams");
    if (streams && streams->is_object())
        for (auto& kv : streams->as_object()) {
            if (!kv.second.is_string()) continue;
            std::string video_url = kv.second.as_string();
            if (!url_or_none(video_url)) continue;
            std::string ext = determine_ext(video_url).value_or("");
            if (ext == "f4m") {
                ManifestOpts o; o.f4m_id = std::string("hds");
                o.fatal = false;
                std::string u = video_url +
                    (video_url.find('?') == std::string::npos ? "?" : "&") +
                    "hdcore=3.5.0&plugin=aasp-3.5.0.151.81";
                for (auto& f : ctx.f4m_formats(u, video_id, o))
                    formats.push_back(f);
            } else if (ext == "m3u8") {
                M3u8Opts o; o.ext = std::string("mp4");
                o.m3u8_id = std::string("hls"); o.fatal = false;
                for (auto& f : ctx.m3u8_formats(video_url, video_id, o))
                    formats.push_back(f);
            } else {
                Value f = info_obj();
                f.set("format_id", Value(kv.first));
                auto qit = quality.find(kv.first);
                f.set("quality", qit != quality.end()
                                     ? Value((double)qit->second)
                                     : Value());
                if (video_url.rfind("rtmp", 0) == 0) {
                    auto app = rx_opt({R"RE(^rtmp://[^/]+/([^/]+)/)RE"},
                                      video_url, "app");
                    auto playpath = rx_opt(
                        {R"RE(^rtmp://[^/]+/[^/]+/(.+)$)RE"}, video_url,
                        "playpath");
                    auto base = rx_opt({R"RE(^(rtmp://[^/]+/[^/]+)/)RE"},
                                       video_url, "url");
                    if (!app || !playpath || !base) continue;
                    f.set("ext", Value("flv"));
                    f.set("url", Value(*base));
                    f.set("app", Value(*app));
                    f.set("play_path", Value(*playpath));
                    f.set("preference", Value(-1.0));
                } else {
                    f.set("ext", Value(ext));
                    f.set("url", Value(video_url));
                }
                formats.push_back(f);
            }
        }
    const Value* geo = jget(video, "is_geo_blocked");
    if (formats.empty() && geo && geo->is_bool() && geo->as_bool())
        throw ExtractorError(
            "This content might not be available in your country due to copyright reasons");
    Value subtitles = info_obj();
    if (auto sami = jstr(video, "sami_path")) {
        auto lang = rx_opt({R"RE(_([a-z]{2})\.xml)RE"}, *sami, "lang");
        if (!lang) {
            auto host = rx_opt({R"RE(https?://([^/]+))RE"}, url, "host")
                            .value_or("");
            auto dot = host.rfind('.');
            lang = dot == std::string::npos ? host : host.substr(dot + 1);
        }
        Value e = info_obj(); e.set("url", Value(*sami));
        subtitles.set(*lang, Value(Value::Array{e}));
    }
    const Value* fp = jget(video, "format_position");
    Value fp_v = fp ? *fp : info_obj();
    const Value* emb = jget(video, "_embedded");
    const Value* season_o = emb ? jget(*emb, "season") : nullptr;
    const Value* views = jget(video, "views");
    Value info = info_obj();
    info.set("id", Value(video_id));
    set_str(info, "title", jstr(video, "title"));
    set_str(info, "description", jstr(video, "description"));
    set_str(info, "series", jstr(video, "format_title"));
    set_ll(info, "episode_number", jll(fp_v, "episode"));
    set_str(info, "season",
            season_o ? jstr(*season_o, "title") : std::nullopt);
    set_ll(info, "season_number", jll(fp_v, "season"));
    set_ll(info, "duration", jll(video, "duration"));
    auto created = jstr(video, "created_at");
    set_ll(info, "timestamp",
           created ? parse_iso8601(*created) : std::nullopt);
    set_ll(info, "view_count", views ? jll(*views, "total") : std::nullopt);
    set_ll(info, "age_limit", jll(video, "age_limit").value_or(0));
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    return info;
IE_END

IE_CLASS(TVPlayHomeIE, "TVPlayHome",
         R"RE(https?://(?:tv3?)?play\.(?:tv3|skaties)\.(?P<country>lv|lt|ee)/(?P<live>lives/)?[^?#&]+(?:episode|programme|clip)-(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto country = rx_opt({R"RE(play\.(?:tv3|skaties)\.(lv|lt|ee)/)RE"}, url,
                          "country").value_or("");
    bool is_live = url.find("/lives/") != std::string::npos;
    std::string origin = rx_opt({R"RE(^(https?://[^/]+))RE"}, url, "origin")
                             .value_or("");
    std::string country_up = country;
    for (auto& c : country_up) c = std::toupper((unsigned char)c);
    std::string api_path = is_live ? "lives/programmes" : "vods";
    auto data_r = ctx.json(origin + "/api/products/" + api_path + "/" +
                               video_id + "?platform=BROWSER&lang=" +
                               country_up,
                           video_id);
    Value data = data_r ? *data_r : info_obj();
    std::string stream_id =
        is_live ? jstr_or_num(data, "programRecordingId").value_or(video_id)
                : video_id;
    std::string video_type = is_live ? "CATCHUP" : "MOVIE";
    auto stream_r = ctx.json(origin + "/api/products/" + stream_id +
                                 "/videos/playlist?videoType=" + video_type +
                                 "&platform=BROWSER",
                             video_id);
    Value stream = stream_r ? *stream_r : info_obj();
    std::vector<Value> formats;
    Value subtitles = info_obj();
    const Value* sources = jget(stream, "sources");
    const Value* hls = sources ? jget(*sources, "HLS") : nullptr;
    if (hls && hls->is_array() && !hls->as_array().empty()) {
        auto src = jstr(hls->as_array()[0], "src");
        if (src) add_m3u8(ctx, *src, video_id, formats, subtitles);
    }
    std::set<std::string> thumb_urls;
    for (auto key : {"galary", "images", "artworks"}) {
        const Value* arr = jget(data, key);
        if (!arr || !arr->is_array()) continue;
        for (auto& item : arr->as_array()) {
            if (item.is_string() && url_or_none(item.as_string()))
                thumb_urls.insert(item.as_string());
            if (item.is_object())
                for (auto k : {"miniUrl", "mainUrl"}) {
                    auto u = jstr(item, k);
                    if (u && url_or_none(*u)) thumb_urls.insert(*u);
                }
            if (item.is_array())
                for (auto& sub : item.as_array())
                    if (sub.is_object())
                        for (auto k : {"miniUrl", "mainUrl"}) {
                            auto u = jstr(sub, k);
                            if (u && url_or_none(*u)) thumb_urls.insert(*u);
                        }
        }
    }
    Value::Array thumbs;
    for (auto& u : thumb_urls) {
        Value t = info_obj();
        t.set("url", Value(u)); t.set("ext", Value("jpg"));
        thumbs.push_back(t);
    }
    const Value* season_o = jget(data, "season");
    Value season_v = season_o ? *season_o : info_obj();
    const Value* serial = jget(season_v, "serial");
    Value serial_v = serial ? *serial : info_obj();
    auto title = jstr(data, "title");
    auto serial_title = jstr(serial_v, "title");
    auto serial_year = jll(serial_v, "year");
    auto season_number = jll(season_v, "number");
    auto episode_number = jll(data, "episode");
    if (serial_title && serial_year && season_number && episode_number &&
        title) {
        char buf[64];
        snprintf(buf, sizeof(buf), "S%02lldE%02lld", *season_number,
                 *episode_number);
        title = *serial_title + " (" + std::to_string(*serial_year) +
                ") | " + buf + ": " + *title;
    }
    Value info = info_obj();
    info.set("id", Value(video_id));
    set_str(info, "title", title);
    auto desc = jstr(data, "description");
    if (!desc) desc = jstr(data, "lead");
    set_str(info, "description", desc);
    set_ll(info, "duration", jll(data, "duration"));
    set_str(info, "season", serial_title);
    set_ll(info, "season_number", season_number);
    set_str(info, "episode", jstr(data, "title"));
    set_ll(info, "episode_number", episode_number);
    set_ll(info, "release_year", serial_year);
    info.set("thumbnails", Value(thumbs));
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    return info;
IE_END

// ---- fc2.py ----
IE_CLASS(FC2IE, "fc2",
         R"RE((?:https?://video\.fc2\.com/(?:[^/]+/)*content/|fc2:)(?P<id>[^/]+))RE")
    std::string video_id = match_id(url).value_or("");
    std::optional<std::string> title, thumbnail, description;
    if (url.rfind("fc2:", 0) != 0) {
        auto webpage = ctx.webpage(url, video_id);
        if (webpage) {
            // Python _html_search_regex with all three patterns
            // (the third uses a backreference; if the regex engine
            // rejects it, the first two still apply).
            {
                SearchOpts o; o.fatal = false;
                auto t = html_search_regex(
                    {R"RE(<h2\s+class="videoCnt_title">([^<]+?)</h2>)RE",
                     R"RE(\s+href="[^"]+"\s*title="([^"]+?)"\s*rel="nofollow">\s*<img)RE",
                     R"RE(\s+href="[^"]+"\s*title="([^"]+?)"\s*rel="nofollow">\s*\1)RE"},
                    *webpage, "title", o);
                if (t && t->is_string()) title = t->as_string();
            }
            thumbnail = og_opt("image", *webpage);
            description = og_opt("description", *webpage);
        }
    }
    auto pl_r = ctx.json("https://video.fc2.com/api/v3/videoplaylist/" +
                             video_id + "?sh=1&fs=0",
                         video_id);
    Value vidplaylist = pl_r ? *pl_r : info_obj();
    const Value* playlist = jget(vidplaylist, "playlist");
    auto vid_url = playlist ? jstr(*playlist, "nq") : std::nullopt;
    if (!vid_url || vid_url->empty())
        throw ExtractorError("Unable to extract video URL");
    auto abs = urljoin("https://video.fc2.com/", *vid_url).value_or(*vid_url);
    Value info = info_obj();
    info.set("id", Value(video_id));
    set_str(info, "title", title);
    info.set("url", Value(abs));
    info.set("ext", Value("mp4"));
    {
        // Python: vidplaylist.get('type') == 2 (a string "2" is not 2).
        const Value* type_v = jget(vidplaylist, "type");
        info.set("protocol",
                 Value(type_v && type_v->is_number() &&
                               type_v->as_number() == 2
                           ? "m3u8_native" : "https"));
    }
    set_str(info, "description", description);
    set_str(info, "thumbnail", thumbnail);
    return info;
IE_END

IE_CLASS(FC2EmbedIE, "fc2:embed",
         R"RE(https?://video\.fc2\.com/flv2\.swf\?(?P<query>.+))RE")
    auto param = [&](const std::string& k) {
        return rx_opt({R"RE([?&])RE" + k + R"RE(=([^&#]+))RE"}, url, k);
    };
    std::string video_id = param("i").value_or("");
    std::string title = param("tl").value_or("FC2 video " + video_id);
    std::optional<std::string> thumbnail;
    if (auto sj = param("sj")) {
        auto part = [&](size_t a, size_t n) {
            return video_id.size() >= a + n ? video_id.substr(a, n)
                                            : std::string();
        };
        thumbnail = "http://video" + *sj + "-thumbnail.fc2.com/up/pic/" +
                    part(0, 6) + "/" + part(6, 2) + "/" +
                    (video_id.size() >= 2
                         ? std::string(1, video_id[video_id.size() - 2])
                         : "") +
                    "/" +
                    (video_id.empty()
                         ? "" : std::string(1, video_id.back())) +
                    "/" + video_id + ".jpg";
    }
    Value extra = info_obj();
    set_str(extra, "thumbnail", thumbnail);
    return url_result("fc2:" + video_id, std::string("fc2"), video_id,
                      title, true, extra);
IE_END

IE_CLASS(FC2LiveIE, "fc2:live",
         R"RE(https?://live\.fc2\.com/(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage("https://live.fc2.com/" + video_id + "/",
                               video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto member_r = ctx.json("https://live.fc2.com/api/memberApi.php",
                             video_id, true, std::nullopt,
                             {{"channel", "1"}, {"profile", "1"},
                              {"user", "1"}, {"streamid", video_id}});
    Value member = member_r ? *member_r : info_obj();
    std::string version;
    {
        const Value* d = jget(member, "data");
        const Value* cd = d ? jget(*d, "channel_data") : nullptr;
        if (cd) version = jstr_or_num(*cd, "version").value_or("");
    }
    auto control_r = ctx.json(
        "https://live.fc2.com/api/getControlServer.php", video_id, true,
        std::nullopt,
        {{"channel_id", video_id}, {"mode", "play"}, {"orz", ""},
         {"channel_version", version}, {"client_version", "2.1.0"},
         {"client_type", "pc"}, {"client_app", "browser_hls"},
         {"ipv6", ""}},
        {{"X-Requested-With", "XMLHttpRequest"}});
    Value control = control_r ? *control_r : info_obj();
    if (jll(control, "status").value_or(0) != 0 &&
        !jget(control, "control_token"))
        throw ExtractorError("The channel is not currently live");
    // WebSocket HLS discovery (upstream): connect to the control
    // server, negotiate the playlist info, and emit fc2_live
    // formats carrying fc2_ws_url so FC2LiveFD can reconnect for
    // the heartbeat (a Value cannot carry the live socket).
    // Fail-closed: no token/url or a failed negotiation is an
    // explicit error, never a format list without the heartbeat
    // channel.  The token URL is never logged.
    std::vector<Value> formats;
    {
        auto ws_url = fc2_ws_url(jstr(control, "url").value_or(""),
                                 jstr(control, "control_token").value_or(""));
        if (!ws_url)
            throw ExtractorError(
                "Unable to extract FC2 live control server URL");
        std::optional<Value> playlist_data;
        try {
            auto client = ctx.ws_connect
                ? ctx.ws_connect(*ws_url,
                                 {{"Origin", "https://live.fc2.com"}})
                : ws_connect_text(*ws_url,
                                  {{"Origin", "https://live.fc2.com"}},
                                  ctx.params, kFc2MaxMessageBytes);
            struct Adapter : Fc2WebSocket {
                WsTextConnectionPtr client;
                bool send(const std::string& t) override {
                    return client->send_text(t);
                }
                std::optional<std::string> recv() override {
                    return client->recv_text();
                }
            } adapter;
            adapter.client = client;
            playlist_data = fc2_negotiate_hls(adapter);
            client->close();
        } catch (const ExtractorError&) {
            throw;
        } catch (const std::exception&) {
            throw ExtractorError(
                "Unable to fetch HLS playlist info via WebSocket");
        }
        if (!playlist_data)
            throw ExtractorError(
                "Unable to fetch HLS playlist info via WebSocket");
        for (auto& [name, pl_url] : fc2_playlist_urls(*playlist_data)) {
            M3u8Opts o;
            o.ext = std::string("mp4");
            o.m3u8_id = name;
            o.live = true;
            o.fatal = false;
            for (auto& f : ctx.m3u8_formats(pl_url, video_id, o)) {
                f.set("protocol", Value("fc2_live"));
                f.set("fc2_ws_url", Value(*ws_url));
                Value headers = info_obj();
                headers.set("Origin", Value("https://live.fc2.com"));
                headers.set("Referer", Value(url));
                f.set("http_headers", headers);
                formats.push_back(f);
            }
        }
        if (formats.empty())
            throw ExtractorError(
                "Unable to fetch HLS playlist info via WebSocket");
    }
    auto title = meta_opt2({"og:title", "twitter:title"}, *webpage);
    if (!title) {
        SearchOpts o; o.fatal = false;
        title = html_extract_title(*webpage, "html title", o);
        if (title) {
            auto pos = title->rfind(" - ");
            if (pos != std::string::npos) title = title->substr(0, pos);
        }
    }
    std::optional<std::string> uploader;
    if (title) {
        auto m_title = rx_opt({R"RE(^(.+?)\s*\[.+?\]$)RE"}, *title, "title");
        auto m_up = rx_opt({R"RE(\[(.+?)\]$)RE"}, *title, "uploader");
        if (m_title && m_up) { title = m_title; uploader = m_up; }
    }
    Value info = info_obj();
    info.set("id", Value(video_id));
    set_str(info, "title", title);
    set_str(info, "description",
            meta_opt2({"og:description", "twitter:description"}, *webpage));
    info.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    set_str(info, "uploader", uploader);
    info.set("uploader_id", Value(video_id));
    info.set("thumbnail", Value());
    info.set("is_live", Value(true));
    return info;
IE_END

// ---- newgrounds.py ----
IE_CLASS(NewgroundsIE, "Newgrounds",
         R"RE(https?://(?:www\.)?newgrounds\.com/(?:audio/listen|portal/view)/(?P<id>\d+)(?:/format/flash)?)RE")
    std::string media_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, media_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::vector<Value> formats;
    std::optional<std::string> uploader;
    auto media_url_string = rx_opt(
        {R"RE(embedController\(\[{"url"\s*:\s*("[^"]+"),)RE"}, *webpage,
        "media url");
    if (media_url_string) {
        auto parsed = parse_json_ie(*media_url_string, media_id, nullptr,
                                    false);
        Value f = info_obj();
        f.set("url", parsed && parsed->is_string() ? *parsed
                                                   : Value(*media_url_string));
        f.set("format_id", Value("source"));
        f.set("quality", Value(1.0));
        formats.push_back(f);
    } else {
        auto jv_r = ctx.json("https://www.newgrounds.com/portal/video/" +
                                 media_id,
                             media_id, true, std::nullopt, {},
                             {{"Accept", "application/json"},
                              {"Referer", url},
                              {"X-Requested-With", "XMLHttpRequest"}});
        Value jv = jv_r ? *jv_r : info_obj();
        uploader = jstr(jv, "author");
        const Value* sources = jget(jv, "sources");
        if (sources && sources->is_object())
            for (auto& kv : sources->as_object()) {
                std::string fid = kv.first;
                auto quality = fid.size() > 1
                    ? int_or_none(Value(fid.substr(0, fid.size() - 1)))
                    : std::nullopt;
                if (!kv.second.is_array()) continue;
                for (auto& s : kv.second.as_array()) {
                    auto src = jstr(s, "src");
                    if (!src || !url_or_none(*src)) continue;
                    Value f = info_obj();
                    f.set("format_id", Value(fid));
                    set_ll(f, "quality", quality);
                    f.set("url", Value(*src));
                    formats.push_back(f);
                }
            }
    }
    if (!uploader) {
        uploader = rx_opt(
            {R"RE((?:Author|Writer)\s*<a[^>]+>([^<]+))RE"}, *webpage,
            "uploader");
        if (uploader) uploader = strip_tags(*uploader);
    }
    if (formats.size() == 1) {
        auto fsize = rx_opt(
            {R"RE("filesize"\s*:\s*"?([\d]+)"?,)RE"}, *webpage, "filesize");
        set_ll(formats[0], "filesize",
               fsize ? int_or_none(Value(*fsize)) : std::nullopt);
        auto desc = rx_opt(
            {R"RE("description"\s*:\s*"?([^"']+)"?,)RE"}, *webpage,
            "media type");
        if (desc && *desc == "Audio File")
            formats[0].set("vcodec", Value("none"));
    }
    SearchOpts o; o.fatal = false;
    auto title = html_extract_title(*webpage, "title", o);
    auto ts_s = rx_opt(
        {R"RE(itemprop="(?:uploadDate|datePublished)"\s+content="([^"]+)")RE"},
        *webpage, "timestamp");
    auto dur_s = rx_opt({R"RE("duration"\s*:\s*"?(\d+)"?)RE"}, *webpage,
                        "duration");
    auto comments = rx_opt(
        {R"RE(id="author_comments"[^>]*>(.*?)</div>)RE"}, *webpage,
        "comments");
    auto description = comments ? clean_html(comments)
                                : og_opt("description", *webpage);
    auto rated = rx_opt({R"RE(<h2\s+class=["']rated-([etma])["'])RE"},
                        *webpage, "age_limit").value_or("e");
    static const std::map<std::string, long long> age_map = {
        {"e", 0}, {"t", 13}, {"m", 17}, {"a", 18}};
    auto views = rx_opt(
        {R"RE(<dt>\s*(?:Views|Listens)\s*</dt>\s*<dd>([\d\.,]+)</dd>)RE"},
        *webpage, "view count");
    std::optional<long long> view_count;
    if (views) {
        std::string digits;
        for (char c : *views) if (std::isdigit((unsigned char)c)) digits += c;
        view_count = int_or_none(Value(digits));
    }
    Value info = info_obj();
    info.set("id", Value(media_id));
    set_str(info, "title", title);
    set_str(info, "uploader", uploader);
    set_ll(info, "timestamp",
           ts_s ? parse_iso8601(*ts_s) : std::nullopt);
    auto dur = dur_s ? parse_duration(*dur_s) : std::nullopt;
    info.set("duration", dur ? Value(*dur) : Value());
    info.set("formats", formats_value(formats));
    set_str(info, "thumbnail", og_opt("image", *webpage));
    set_str(info, "description", description);
    auto ait = age_map.find(rated);
    set_ll(info, "age_limit",
           ait != age_map.end() ? std::optional<long long>(ait->second)
                                : std::nullopt);
    set_ll(info, "view_count", view_count);
    return info;
IE_END

IE_CLASS(NewgroundsPlaylistIE, "Newgrounds:playlist",
         R"RE(https?://(?:www\.)?newgrounds\.com/(?:collection|[^/]+/search/[^/]+)/(?P<id>[^/?#&]+))RE")
    std::string playlist_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    SearchOpts o; o.fatal = false;
    auto title = html_extract_title(*webpage, "title", o);
    Value::Array entries;
    std::set<std::string> seen;
    // scan anchors manually for class + href
    std::string rest = *webpage;
    while (true) {
        auto pos = rest.find("<a ");
        if (pos == std::string::npos) break;
        auto end = rest.find('>', pos);
        if (end == std::string::npos) break;
        std::string tag = rest.substr(pos, end - pos + 1);
        rest = rest.substr(end + 1);
        auto cls = rx_opt({R"RE(class="([^"]+)")RE"}, tag, "class");
        if (!cls || (*cls != "item-portalsubmission" &&
                     *cls != "item-audiosubmission"))
            continue;
        auto path = rx_opt(
            {R"RE(((?:portal/view|audio/listen)/\d+))RE"}, tag, "path");
        auto mid = rx_opt({R"RE((?:portal/view|audio/listen)/(\d+))RE"}, tag,
                          "id");
        if (!path || !mid || !seen.insert(*mid).second) continue;
        entries.push_back(url_result("https://www.newgrounds.com/" + *path,
                                     std::string("Newgrounds"), mid));
    }
    return playlist_result(Value(entries), playlist_id, title);
IE_END

IE_CLASS(NewgroundsUserIE, "Newgrounds:user",
         R"RE(https?://(?P<id>[^\.]+)\.newgrounds\.com/(?:movies|audio)/?(?:[#?]|$))RE")
    std::string channel_id = match_id(url).value_or("");
    Value::Array entries;
    std::set<std::string> seen;
    for (int page = 1; page <= 100; ++page) {
        auto r = ctx.json(url + "?page=" + std::to_string(page), channel_id,
                          false, std::nullopt, {},
                          {{"Accept", "application/json"},
                           {"X-Requested-With", "XMLHttpRequest"}});
        if (!r) break;
        const Value* items = jget(*r, "items");
        if (!items || !items->is_array() || items->as_array().empty())
            break;
        bool any = false;
        for (auto& item : items->as_array()) {
            std::vector<std::string> posts;
            if (item.is_string()) posts.push_back(item.as_string());
            if (item.is_array())
                for (auto& sub : item.as_array())
                    if (sub.is_string()) posts.push_back(sub.as_string());
            for (auto& post : posts) {
                auto path = rx_opt(
                    {R"RE(((?:portal/view|audio/listen)/\d+))RE"}, post,
                    "path");
                auto mid = rx_opt(
                    {R"RE((?:portal/view|audio/listen)/(\d+))RE"}, post,
                    "id");
                if (!path || !mid || !seen.insert(*mid).second) continue;
                any = true;
                entries.push_back(url_result(
                    "https://www.newgrounds.com/" + *path,
                    std::string("Newgrounds"), mid));
            }
        }
        if (!any) break;
    }
    return playlist_result(Value(entries), channel_id);
IE_END

// ---- tver.py ----
Value streaks_api(ExtractContext& ctx, const std::string& project_id,
                  const std::string& media_id,
                  const std::map<std::string, std::string>& headers) {
    auto r = ctx.json("https://playback.api.streaks.jp/v1/projects/" +
                          project_id + "/medias/" + media_id,
                      media_id, true, std::nullopt, {}, headers);
    Value data = r ? *r : info_obj();
    std::vector<Value> formats;
    Value subtitles = info_obj();
    // simplified: look for hls/mpd urls anywhere shallow
    std::vector<const Value*> stack = {&data};
    std::set<std::string> seen;
    while (!stack.empty()) {
        const Value* cur = stack.back(); stack.pop_back();
        if (cur->is_object())
            for (auto& kv : cur->as_object()) stack.push_back(&kv.second);
        else if (cur->is_array())
            for (auto& e : cur->as_array()) stack.push_back(&e);
        else if (cur->is_string()) {
            std::string u = cur->as_string();
            if (!url_or_none(u) || !seen.insert(u).second) continue;
            if (u.find(".m3u8") != std::string::npos)
                add_m3u8(ctx, u, media_id, formats, subtitles);
            else if (u.find(".mpd") != std::string::npos)
                add_mpd(ctx, u, media_id, formats, subtitles);
        }
    }
    Value info = info_obj();
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    return info;
}

IE_CLASS(TVerIE, "TVer",
         R"RE(https?://(?:www\.)?tver\.jp/(?:(?P<type>lp|corner|series|episodes?|feature)/)+(?P<id>[a-zA-Z0-9]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto vtype = rx_opt(
        {R"RE(tver\.jp/(lp|corner|series|episodes?|feature)/)RE"}, url,
        "type").value_or("");
    // session
    std::map<std::string, std::string> platform_query;
    {
        auto s = ctx.json(
            "https://platform-api.tver.jp/v2/api/platform_users/browser/create",
            video_id, false);
        if (s) {
            const Value* result = jget(*s, "result");
            if (result) {
                if (auto uid = jstr(*result, "platform_uid"))
                    platform_query["platform_uid"] = *uid;
                if (auto tok = jstr(*result, "platform_token"))
                    platform_query["platform_token"] = *tok;
            }
        }
    }
    std::map<std::string, std::string> headers = {
        {"x-tver-platform-type", "web"},
        {"Origin", "https://tver.jp"},
        {"Referer", "https://tver.jp/"}};
    auto platform_api = [&](const std::string& path, bool fatal) {
        auto r = ctx.json("https://platform-api.tver.jp/service/api/" + path,
                          video_id, fatal, std::nullopt, platform_query,
                          headers);
        return r ? *r : info_obj();
    };
    if (vtype == "series") {
        Value series_info = platform_api("v2/callSeries/" + video_id, true);
        std::optional<std::string> title;
        {
            const Value* result = jget(series_info, "result");
            const Value* content = result ? jget(*result, "content") : nullptr;
            const Value* inner = content ? jget(*content, "content") : nullptr;
            if (inner) title = jstr(*inner, "title");
        }
        Value::Array entries;
        auto seasons_r = ctx.json(
            "https://service-api.tver.jp/api/v1/callSeriesSeasons/" + video_id,
            video_id, true, std::nullopt, {}, headers);
        Value seasons = seasons_r ? *seasons_r : info_obj();
        const Value* result = jget(seasons, "result");
        const Value* contents = result ? jget(*result, "contents") : nullptr;
        if (contents && contents->is_array())
            for (auto& c : contents->as_array()) {
                if (jstr(c, "type").value_or("") != "season") continue;
                const Value* content = jget(c, "content");
                auto season_id = content ? jstr_or_num(*content, "id")
                                         : std::nullopt;
                if (!season_id) continue;
                Value eps = platform_api(
                    "v1/callSeasonEpisodes/" + *season_id, true);
                const Value* er = jget(eps, "result");
                const Value* ec = er ? jget(*er, "contents") : nullptr;
                if (ec && ec->is_array())
                    for (auto& e : ec->as_array()) {
                        if (jstr(e, "type").value_or("") != "episode")
                            continue;
                        const Value* content2 = jget(e, "content");
                        auto ep_id = content2
                            ? jstr_or_num(*content2, "id") : std::nullopt;
                        if (ep_id)
                            entries.push_back(url_result(
                                "https://tver.jp/episodes/" + *ep_id,
                                std::string("TVer"), ep_id));
                    }
            }
        return playlist_result(Value(entries), video_id, title);
    }
    if (vtype != "episodes") {
        auto webpage = ctx.webpage(url, video_id);
        if (webpage) {
            auto resolved = rx_opt(
                {R"RE(canonical"\s*href="(https?://tver\.jp/[^"]+)")RE",
                 R"RE(&link=(https?://tver\.jp/[^?&]+)[?&])RE"},
                *webpage, "url");
            if (resolved) {
                auto nid = rx_opt({R"RE(/([a-zA-Z0-9]+)$)RE"}, *resolved,
                                  "id");
                if (nid) video_id = *nid;
            }
        }
    }
    Value episode_info = platform_api("v1/callEpisode/" + video_id, false);
    Value episode_content = info_obj();
    {
        const Value* result = jget(episode_info, "result");
        const Value* episode = result ? jget(*result, "episode") : nullptr;
        const Value* content = episode ? jget(*episode, "content") : nullptr;
        if (content) episode_content = *content;
    }
    std::string version =
        jstr_or_num(episode_content, "version").value_or("5");
    auto vi_r = ctx.json("https://statics.tver.jp/content/episode/" +
                             video_id + ".json",
                         video_id, true, std::nullopt, {{"v", version}},
                         {{"Referer", "https://tver.jp/"}});
    Value video_info = vi_r ? *vi_r : info_obj();
    auto episode = jstr(episode_content, "title");
    auto series = jstr(episode_content, "seriesTitle");
    std::optional<std::string> title;
    if (series && episode) title = *series + " " + *episode;
    else if (series) title = series;
    else if (episode) title = episode;
    if (!title) title = jstr(video_info, "title");
    auto provider = jstr(episode_content, "productionProviderName");
    auto onair = jstr(episode_content, "broadcastDateLabel");
    Value::Array thumbs;
    for (auto [q, w, h] : {std::tuple<const char*, int, int>{"small", 480, 270},
                            {"medium", 640, 360}, {"large", 960, 540},
                            {"xlarge", 1280, 720}}) {
        Value t = info_obj();
        t.set("id", Value(q));
        t.set("url", Value("https://statics.tver.jp/images/content/thumbnail/episode/" +
                           std::string(q) + "/" + video_id + ".jpg?v=" +
                           version));
        t.set("width", Value((double)w));
        t.set("height", Value((double)h));
        thumbs.push_back(t);
    }
    Value info = info_obj();
    set_str(info, "title", title);
    set_str(info, "series", series);
    set_str(info, "episode", episode);
    std::optional<std::string> alt;
    if (title) {
        alt = *title;
        if (provider) alt = *alt + " " + *provider;
        if (onair) alt = *alt + " " + *onair;
    }
    set_str(info, "alt_title", alt);
    set_str(info, "channel", provider);
    info.set("thumbnails", Value(thumbs));
    set_str(info, "description", jstr(video_info, "description"));
    const Value* vs = jget(video_info, "viewStatus");
    set_ll(info, "release_timestamp", vs ? jll(*vs, "startAt") : std::nullopt);
    set_ll(info, "episode_number", jll(video_info, "no"));
    set_str(info, "series_id", jstr(video_info, "seriesID"));
    set_str(info, "season_id", jstr(video_info, "seasonID"));

    const Value* video_o = jget(video_info, "video");
    std::optional<std::string> brightcove_id;
    if (video_o) {
        brightcove_id = jstr(*video_o, "videoRefID");
        if (!brightcove_id) brightcove_id = jstr(*video_o, "videoID");
    }
    if (brightcove_id &&
        !std::all_of(brightcove_id->begin(), brightcove_id->end(),
                     [](unsigned char c) { return std::isdigit(c); }) &&
        brightcove_id->rfind("ref:", 0) != 0)
        brightcove_id = "ref:" + *brightcove_id;
    const Value* streaks_o = jget(video_info, "streaks");
    auto streaks_id = streaks_o ? jstr(*streaks_o, "videoRefID")
                                : std::nullopt;
    if (streaks_id && streaks_id->rfind("ref:", 0) != 0)
        streaks_id = "ref:" + *streaks_id;
    if (!streaks_id) {
        if (!brightcove_id)
            throw ExtractorError("Unable to extract brightcove reference ID");
        auto account_id = video_o ? jstr(*video_o, "accountID") : std::nullopt;
        if (!account_id)
            throw ExtractorError("Unable to extract brightcove account ID");
        return url_result("http://players.brightcove.net/" + *account_id +
                              "/default_default/index.html?videoId=" +
                              *brightcove_id,
                          std::string("BrightcoveNew"), std::nullopt,
                          std::nullopt, true, info);
    }
    std::string project_id =
        streaks_o ? jstr(*streaks_o, "projectID").value_or("") : "";
    // streaks api key from streaks_info_v2.json (rotation simplified: key01)
    std::string api_key;
    {
        auto si = ctx.json("https://player.tver.jp/player/streaks_info_v2.json",
                           video_id, false);
        if (si) {
            const Value* proj = jget(*si, project_id);
            const Value* keys = proj ? jget(*proj, "api_key") : nullptr;
            if (keys) {
                auto k = jstr(*keys, "key01");
                if (k) api_key = *k;
            }
        }
    }
    Value streaks_info = streaks_api(
        ctx, project_id, *streaks_id,
        {{"Origin", "https://tver.jp"},
         {"Referer", "https://tver.jp/"},
         {"X-Streaks-Api-Key", api_key}});
    info.set("formats", *jget(streaks_info, "formats"));
    info.set("subtitles", *jget(streaks_info, "subtitles"));
    info.set("id", Value(video_id));
    return info;
IE_END

IE_CLASS(TVerOlympicIE, "tver:olympic",
         R"RE(https?://(?:www\.)?tver\.jp/olympic/milanocortina2026/(?P<type>live|video)/play/(?P<id>\w+))RE")
    std::string video_id = match_id(url).value_or("");
    bool is_live = url.find("/live/play/") != std::string::npos;
    std::string project_id = is_live ? "tver-olympic-live" : "tver-olympic";
    std::string media_id = video_id;
    std::string live_status = "not_live";
    auto data_r = ctx.json("https://olympic-data.tver.jp/api/" +
                               std::string(is_live ? "live/" : "video/") +
                               video_id,
                           video_id);
    Value olympic_data = info_obj();
    if (data_r) {
        const Value* contents = jget(*data_r, "contents");
        const Value* inner = contents
            ? jget(*contents, is_live ? "live" : "video") : nullptr;
        if (inner) olympic_data = *inner;
    }
    if (is_live) {
        media_id = jstr(olympic_data, "video_id").value_or(video_id);
        live_status = "is_live";  // schedule window check simplified
    }
    Value streaks_info = streaks_api(
        ctx, project_id, "ref:" + media_id,
        {{"Origin", "https://tver.jp"},
         {"Referer", "https://tver.jp/"},
         {"X-Streaks-Api-Key", ""}});
    Value info = info_obj();
    info.set("formats", *jget(streaks_info, "formats"));
    info.set("subtitles", *jget(streaks_info, "subtitles"));
    auto clean_field = [&](const char* k) -> std::optional<std::string> {
        auto s = jstr(olympic_data, k);
        return s ? clean_html(s) : std::nullopt;
    };
    set_str(info, "title", clean_field("title"));
    set_str(info, "alt_title", clean_field("sub_title"));
    set_str(info, "channel", clean_field("channel"));
    set_str(info, "channel_id", clean_field("channel_id"));
    auto desc = clean_field("description");
    if (!desc) desc = clean_field("description_l");
    if (!desc) desc = clean_field("description_s");
    set_str(info, "description", desc);
    auto thumb = jstr(olympic_data, "picture_l_url");
    if (!thumb) thumb = jstr(olympic_data, "picture_m_url");
    if (!thumb) thumb = jstr(olympic_data, "picture_s_url");
    set_str(info, "thumbnail",
            thumb && url_or_none(*thumb) ? thumb : std::nullopt);
    info.set("id", Value(video_id));
    info.set("live_status", Value(live_status));
    return info;
IE_END

}  // namespace

void register_group68_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<TenPlayIE>());
    out.push_back(std::make_shared<TenPlaySeasonIE>());
    out.push_back(std::make_shared<TVPlayHomeIE>());
    out.push_back(std::make_shared<TVPlayIE>());
    out.push_back(std::make_shared<FC2EmbedIE>());
    out.push_back(std::make_shared<FC2LiveIE>());
    out.push_back(std::make_shared<FC2IE>());
    out.push_back(std::make_shared<NewgroundsPlaylistIE>());
    out.push_back(std::make_shared<NewgroundsUserIE>());
    out.push_back(std::make_shared<NewgroundsIE>());
    out.push_back(std::make_shared<TVerOlympicIE>());  // before TVer
    out.push_back(std::make_shared<TVerIE>());
}

}  // namespace ytdlp
