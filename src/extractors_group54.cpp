// Site extractors, group 54. See extractors_group54.hpp.
#include "extractors_group54.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <regex>
#include <set>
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
#include "xml_mini.hpp"

namespace ytdlp {
namespace {

std::optional<std::string> rx_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                  const std::string& text, const std::string& name,
                                  const std::string& group = "1") {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    std::optional<Value> v;
    bool numeric = !group.empty() &&
                   std::all_of(group.begin(), group.end(),
                               [](unsigned char c) { return std::isdigit(c); });
    if (numeric) v = search_regex_group(pats, text, name, std::stoi(group), o);
    else v = search_regex_group(pats, text, name, group, o);
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}
std::string rx_fatal(ExtractContext& ctx, const std::vector<std::string>& pats,
                     const std::string& text, const std::string& name,
                     const std::string& group = "1") {
    auto v = rx_opt(ctx, pats, text, name, group);
    if (!v) throw RegexNotFoundError("Unable to extract " + name);
    return *v;
}
std::optional<std::string> meta_opt(const std::vector<std::string>& names,
                                    const std::string& html) {
    SearchOpts o;
    o.fatal = false;
    return html_search_meta(names, html, std::nullopt, o);
}
Value str_or_null(const std::optional<std::string>& s) { return s ? Value(*s) : Value(); }
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
const Value* jget(const Value& v, const std::string& key) {
    return v.is_object() ? v.find(key) : nullptr;
}
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    if (f->is_string()) return f->as_string();
    if (f->is_number()) return std::to_string(static_cast<long long>(f->as_number()));
    return std::nullopt;
}
std::optional<std::string> turl(const Value& v, const std::string& key) {
    auto s = jstr(v, key);
    return s ? url_or_none(*s) : std::nullopt;
}
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::string archive_id(const std::string& ie_key, const std::string& video_id) {
    std::string k = ie_key;
    std::transform(k.begin(), k.end(), k.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return k + " " + video_id;
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {
#define IE_END } };

// ---- mx3.py ----
// Deviation: HEAD existence check becomes a GET via injected fetcher;
// ext/filesize from response headers are unavailable, ext is left null.
Value mx3_extract(ExtractContext& ctx, const std::string& url,
                  const std::string& domain, const std::string& track_id) {
    auto webpage = ctx.webpage(url, track_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string more_info =
        get_element_by_class("single-more-info", *webpage).value_or("");
    auto data = ctx.json("https://" + domain + "/t/" + track_id + ".json",
                         track_id, false);
    auto info_field = [&](const std::string& name) -> std::optional<std::string> {
        SearchOpts o; o.fatal = false; o.warn = ctx.warn;
        auto v = search_regex_group(
            {"<dt[^>]*>\\s*" + name + "\\s*</dt>\\s*<dd[^>]*>(.*?)</dd>"},
            more_info, name, 1, o);
        if (!v || !v->is_string()) return std::nullopt;
        return clean_html(v->as_string());
    };
    Value::Array formats;
    const std::pair<const char*, const char*> fmt_defs[] = {
        {"player_asset", "default"}, {"player_asset?quality=hd", "hd"},
        {"download", "download"}, {"player_asset?quality=source", "source"}};
    int quality = 0;
    for (auto [path, fid] : fmt_defs) {
        std::string fmt_url = "https://" + domain + "/tracks/" + track_id + "/" + path;
        auto resp = ctx.webpage(fmt_url, track_id, false);
        if (resp) {
            Value f = Value::object({});
            f.set("url", Value(fmt_url));
            f.set("format_id", Value(fid));
            f.set("quality", Value(quality == 3 ? 2 : quality));
            f.set("ext", Value());
            f.set("filesize", Value());
            formats.push_back(f);
        }
        ++quality;
    }
    Value out = Value::object({});
    out.set("id", Value(track_id));
    out.set("formats", Value(formats));
    out.set("genre", str_or_null(rx_opt(
        ctx, {R"RE(<div\b[^>]+class="single-band-genre"[^>]*>([^<]+)</div>)RE"},
        *webpage, "genre")));
    auto year = info_field("Year of creation");
    out.set("release_year",
            year ? ll_or_null(int_or_none(Value(*year))) : Value());
    out.set("description", str_or_null(info_field("Description")));
    auto tag = info_field("Tag");
    if (tag) {
        Value::Array tags;
        size_t pos = 0;
        while (true) {
            size_t comma = tag->find(", ", pos);
            tags.push_back(Value(tag->substr(
                pos, comma == std::string::npos ? comma : comma - pos)));
            if (comma == std::string::npos) break;
            pos = comma + 2;
        }
        out.set("tags", Value(tags));
    } else {
        out.set("tags", Value());
    }
    if (data) {
        out.set("title", str_or_null(jstr(*data, "title")));
        auto artist = jstr(*data, "performer_name");
        if (!artist) artist = jstr(*data, "artist");
        out.set("artist", str_or_null(artist));
        out.set("album_artist", str_or_null(jstr(*data, "artist")));
        out.set("composer", str_or_null(jstr(*data, "composer_name")));
        auto thumb = turl(*data, "picture_url_xlarge");
        if (!thumb) thumb = turl(*data, "picture_url");
        out.set("thumbnail", str_or_null(thumb));
    }
    return out;
}
#define MX3_CLASS(name, key, domain_re, domain)                         \
    IE_CLASS(name, key,                                                 \
             R"RE(https?://(?:www\.)?)RE" domain_re R"RE(/t/(?P<id>\w+))RE") \
        return mx3_extract(ctx, url, domain, *match_id(url));           \
    IE_END
MX3_CLASS(Mx3IE, "Mx3", R"RE(mx3\.ch)RE", "mx3.ch")
MX3_CLASS(Mx3NeoIE, "Mx3Neo", R"RE(neo\.mx3\.ch)RE", "neo.mx3.ch")
MX3_CLASS(Mx3VolksmusikIE, "Mx3Volksmusik", R"RE(volksmusik\.mx3\.ch)RE",
          "volksmusik.mx3.ch")

// ---- minds.py ----
// Deviation: XSRF cookie token unavailable in injected fetcher; sent empty.
std::optional<Value> minds_api(ExtractContext& ctx, const std::string& path,
                               const std::string& video_id,
                               const std::map<std::string, std::string>& query = {}) {
    return ctx.json("https://www.minds.com/api/" + path, video_id, true,
                    std::nullopt, query,
                    {{"Referer", "https://www.minds.com/"},
                     {"X-XSRF-TOKEN", ""}});
}

IE_CLASS(MindsIE, "minds",
         R"RE(https?://(?:www\.)?minds\.com/(?:media|newsfeed|archive/view)/(?P<id>[0-9]+))RE")
    std::string entity_id = *match_id(url);
    auto entity_data = minds_api(ctx, "v1/entities/entity/" + entity_id, entity_id);
    if (!entity_data) throw ExtractorError("Unable to download JSON metadata");
    const Value* entity_ptr = jget(*entity_data, "entity");
    if (!entity_ptr) throw ExtractorError("Unable to extract entity");
    Value entity = *entity_ptr;
    std::string video_id;
    if (jstr(entity, "type").value_or("") == "activity") {
        if (jstr(entity, "custom_type").value_or("") == "video") {
            video_id = jstr_or_num(entity, "entity_guid").value_or("");
        } else {
            return url_result(jstr(entity, "perma_url").value_or(""));
        }
    } else {
        video_id = entity_id;
    }
    auto video = minds_api(ctx, "v2/media/video/" + video_id, video_id);
    if (!video) throw ExtractorError("Unable to download JSON metadata");
    Value::Array formats;
    if (const Value* sources = jget(*video, "sources");
        sources && sources->is_array()) {
        for (const auto& source : sources->as_array()) {
            auto src = jstr(source, "src");
            if (!src) continue;
            Value f = Value::object({});
            f.set("format_id", str_or_null(jstr(source, "label")));
            const Value* size = jget(source, "size");
            f.set("height", size ? ll_or_null(int_or_none(*size)) : Value());
            f.set("url", Value(*src));
            formats.push_back(f);
        }
    }
    if (const Value* ve = jget(*video, "entity"); ve && ve->is_object())
        entity = *ve;
    const Value* owner = jget(entity, "ownerObj");
    auto uploader_id = owner ? jstr(*owner, "username") : std::nullopt;
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(jstr(entity, "title").value_or(video_id)));
    out.set("formats", Value(formats));
    auto desc = jstr(entity, "description");
    auto cleaned = desc ? clean_html(desc) : std::nullopt;
    out.set("description",
            cleaned && !cleaned->empty() ? Value(*cleaned) : Value());
    const Value* license = jget(entity, "license");
    out.set("license", license ? str_or_null(str_or_none(*license)) : Value());
    auto set_int = [&](const char* key, const char* field) {
        const Value* f = jget(entity, field);
        out.set(key, f ? ll_or_null(int_or_none(*f)) : Value());
    };
    set_int("timestamp", "time_created");
    auto owner_name = owner ? jstr(*owner, "name") : std::nullopt;
    out.set("uploader",
            owner_name ? str_or_null(strip_or_none(Value(*owner_name))) : Value());
    out.set("uploader_id", str_or_null(uploader_id));
    out.set("uploader_url",
            uploader_id ? Value("https://www.minds.com/" + *uploader_id) : Value());
    set_int("view_count", "play:count");
    set_int("like_count", "thumbs:up:count");
    set_int("dislike_count", "thumbs:down:count");
    if (const Value* tags = jget(entity, "tags")) {
        if (tags->is_string())
            out.set("tags", Value(Value::Array{*tags}));
        else
            out.set("tags", *tags);
    } else {
        out.set("tags", Value());
    }
    set_int("comment_count", "comments:count");
    // Deviation: poster redirect resolution skipped; poster URL used as-is.
    auto poster = turl(*video, "poster");
    if (!poster) poster = turl(entity, "thumbnail_src");
    out.set("thumbnail", str_or_null(poster));
    return out;
IE_END

Value minds_feed(ExtractContext& ctx, const std::string& feed_id,
                 const std::string& feed_path, const std::string& feed_type) {
    auto feed_data = minds_api(ctx, "v1/" + feed_path + "/" + feed_id, feed_id);
    if (!feed_data) throw ExtractorError("Unable to download JSON metadata");
    const Value* feed = jget(*feed_data, feed_type);
    if (!feed) throw ExtractorError("Unable to extract feed");
    std::string guid = jstr_or_num(*feed, "guid").value_or("");
    Value::Array entries;
    std::map<std::string, std::string> query{{"limit", "150"}, {"sync", "1"}};
    while (true) {
        auto data = minds_api(ctx, "v2/feeds/container/" + guid + "/videos",
                              feed_id, query);
        if (!data) throw ExtractorError("Unable to download JSON metadata");
        const Value* entities = jget(*data, "entities");
        size_t count = 0;
        if (entities && entities->is_array()) {
            count = entities->as_array().size();
            for (const auto& e : entities->as_array()) {
                auto eguid = jstr_or_num(e, "guid");
                if (!eguid) continue;
                entries.push_back(url_result(
                    "https://www.minds.com/newsfeed/" + *eguid,
                    std::string("minds"), eguid));
            }
        }
        auto next = jstr_or_num(*data, "load-next");
        if (!next || count != 150) break;
        query["from_timestamp"] = *next;
    }
    auto name = jstr(*feed, "name");
    return playlist_result(
        Value(entries), feed_id,
        name ? strip_or_none(Value(*name)) : std::nullopt,
        jstr(*feed, "briefdescription"));
}

// Upstream _VALID_URL carries a negative lookahead
// (?!(?:newsfeed|media|api|archive|groups)/) that PyRegex cannot
// express; suitable() below restores it exactly (the bare segment
// without a trailing slash, e.g. minds.com/api, still matches).
class MindsChannelIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "minds:channel"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?minds\.com/(?P<id>[^/?&#]+))RE";
    }
    bool suitable(const std::string& url) const override {
        if (!InfoExtractor::suitable(url)) return false;
        size_t host = url.find("minds.com/");
        if (host == std::string::npos) return false;
        std::string rest = url.substr(host + 10);
        for (const char* seg :
             {"newsfeed/", "media/", "api/", "archive/", "groups/"})
            if (rest.rfind(seg, 0) == 0) return false;
        return true;
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        return minds_feed(ctx, *match_id(url), "channel", "channel");
    }
};

IE_CLASS(MindsGroupIE, "minds:group",
         R"RE(https?://(?:www\.)?minds\.com/groups/profile/(?P<id>[0-9]+))RE")
    return minds_feed(ctx, *match_id(url), "groups/group", "group");
IE_END

// ---- radlive.py ----
std::optional<Value> radlive_content(ExtractContext& ctx, const std::string& url,
                                     const std::string& video_id) {
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    // Deviation: backreference quote pattern split into two variants.
    auto json_str = rx_opt(
        ctx,
        {R"RE(<script[^>]*type="application/json"[^>]*>(?P<json>\{.+?\})</script>)RE",
         R"RE(<script[^>]*type='application/json'[^>]*>(?P<json>\{.+?\})</script>)RE"},
        *webpage, "video info", "json");
    if (!json_str) throw RegexNotFoundError("Unable to extract video info");
    auto parsed = parse_json_ie(*json_str, video_id);
    if (!parsed) throw ExtractorError("Unable to parse video info");
    const Value* props = jget(*parsed, "props");
    const Value* page_props = props ? jget(*props, "pageProps") : nullptr;
    const Value* content =
        page_props ? jget(*page_props, "initialContentData") : nullptr;
    if (!content) throw ExtractorError("Unable to extract content data");
    return *content;
}

IE_CLASS(RadLiveIE, "radlive",
         R"RE(https?://(?:www\.)?rad\.live/content/(?P<content_type>feature|episode)/(?P<id>[a-f0-9-]+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string content_type = named["content_type"];
    std::string video_id = named["id"];
    auto content = radlive_content(ctx, url, video_id);
    const Value* video_info = jget(*content, content_type);
    if (!video_info || !video_info->truthy())
        throw ExtractorError(
            "Unable to extract video info, make sure the URL is valid");
    std::string m3u8_url;
    if (const Value* assets = jget(*video_info, "assets")) {
        if (const Value* videos = jget(*assets, "videos");
            videos && videos->is_array() && !videos->as_array().empty())
            m3u8_url = jstr(videos->as_array()[0], "url").value_or("");
    }
    auto formats = ctx.m3u8_formats(m3u8_url, video_id);
    const Value* data = jget(*video_info, "structured_data");
    Value empty = Value::object({});
    if (!data) data = &empty;
    std::optional<std::string> release_str;
    if (const Value* ev = jget(*data, "releasedEvent"))
        release_str = jstr(*ev, "startDate");
    const Value* channel = nullptr;
    if (const Value* channels = jget(*content, "channels");
        channels && channels->is_array() && !channels->as_array().empty())
        channel = &channels->as_array()[0];
    std::optional<std::string> channel_id;
    if (channel) {
        std::string lrn = jstr(*channel, "lrn").value_or("");
        size_t colon = lrn.rfind(':');
        std::string tail = colon == std::string::npos ? lrn : lrn.substr(colon + 1);
        if (!tail.empty()) channel_id = tail;
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(*video_info, "title")));
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    std::optional<std::string> language;
    if (const Value* pa = jget(*data, "potentialAction"))
        if (const Value* target = jget(*pa, "target"))
            language = jstr(*target, "inLanguage");
    out.set("language", str_or_null(language));
    std::optional<std::string> thumbnail;
    if (const Value* image = jget(*data, "image"))
        thumbnail = turl(*image, "contentUrl");
    out.set("thumbnail", str_or_null(thumbnail));
    out.set("description", str_or_null(jstr(*data, "description")));
    out.set("release_timestamp",
            release_str ? ll_or_null(unified_timestamp(*release_str)) : Value());
    out.set("channel",
            channel ? str_or_null(jstr(*channel, "name")) : Value());
    out.set("channel_id", str_or_null(channel_id));
    out.set("channel_url",
            channel_id ? Value("https://rad.live/content/channel/" + *channel_id)
                       : Value());
    if (content_type == "episode") {
        out.set("episode", str_or_null(jstr(*video_info, "title")));
        const Value* number = jget(*video_info, "number");
        out.set("episode_number", number ? *number : Value());
        out.set("episode_id", str_or_null(jstr_or_num(*video_info, "id")));
    }
    return out;
IE_END

IE_CLASS(RadLiveSeasonIE, "radlive:season",
         R"RE(https?://(?:www\.)?rad\.live/content/season/(?P<id>[a-f0-9-]+))RE")
    std::string season_id = *match_id(url);
    auto content = radlive_content(ctx, url, season_id);
    const Value* video_info = jget(*content, "season");
    if (!video_info) throw ExtractorError("Unable to extract season info");
    std::optional<std::string> series_title;
    if (const Value* series = jget(*content, "series"))
        series_title = jstr(*series, "title");
    Value::Array entries;
    if (const Value* episodes = jget(*video_info, "episodes");
        episodes && episodes->is_array()) {
        for (const auto& episode : episodes->as_array()) {
            const Value* sd = jget(episode, "structured_data");
            std::string ep_url = sd ? jstr(*sd, "url").value_or("") : "";
            size_t slash = ep_url.rfind('/');
            std::string ep_id =
                slash == std::string::npos ? ep_url : ep_url.substr(slash + 1);
            Value entry = Value::object({});
            entry.set("_type", Value("url_transparent"));
            entry.set("id", Value(ep_id));
            entry.set("url", Value(ep_url));
            entry.set("series", str_or_null(series_title));
            entry.set("season", str_or_null(jstr(*video_info, "title")));
            const Value* number = jget(*video_info, "number");
            entry.set("season_number", number ? *number : Value());
            entry.set("season_id", str_or_null(jstr_or_num(*video_info, "id")));
            entry.set("ie_key", Value("radlive"));
            entries.push_back(entry);
        }
    }
    return playlist_result(Value(entries), season_id,
                           jstr(*video_info, "title"));
IE_END

IE_CLASS(RadLiveChannelIE, "radlive:channel",
         R"RE(https?://(?:www\.)?rad\.live/content/channel/(?P<id>[a-f0-9-]+))RE")
    std::string channel_id = *match_id(url);
    // Deviation: GraphQL POST body is query-encoded (fetcher has no POST).
    std::string query =
        "query WebChannelListing ($lrn: ID!) { channel (id:$lrn) { name "
        "features { structured_data } } }";
    auto graphql = ctx.json(
        "https://content.mhq.12core.net/graphql", channel_id, true, std::nullopt,
        {{"query", query},
         {"variables",
          "{\"lrn\":\"lrn:12core:media:content:channel:" + channel_id + "\"}"}},
        {{"Content-Type", "application/json"}});
    if (!graphql) throw ExtractorError("Unable to download JSON metadata");
    const Value* data_obj = jget(*graphql, "data");
    const Value* data = data_obj ? jget(*data_obj, "channel") : nullptr;
    if (!data || !data->truthy())
        throw ExtractorError(
            "Unable to extract video info, make sure the URL is valid");
    Value::Array entries;
    if (const Value* features = jget(*data, "features");
        features && features->is_array()) {
        for (const auto& feature : features->as_array()) {
            const Value* sd = jget(feature, "structured_data");
            Value entry = Value::object({});
            entry.set("_type", Value("url_transparent"));
            entry.set("url",
                      str_or_null(sd ? jstr(*sd, "url") : std::nullopt));
            entry.set("ie_key", Value("radlive"));
            entries.push_back(entry);
        }
    }
    return playlist_result(Value(entries), channel_id, jstr(*data, "name"));
IE_END

// ---- likee.py ----
std::optional<Value> likee_window_data(ExtractContext& ctx,
                                       const std::string& webpage,
                                       const std::string& video_id,
                                       const std::string& name) {
    auto json_str = rx_opt(ctx, {R"RE(window\.data\s*=\s*(\{.+?\});)RE"}, webpage,
                           name);
    if (!json_str) throw RegexNotFoundError("Unable to extract " + name);
    return parse_json_ie(js_to_json(*json_str), video_id);
}

IE_CLASS(LikeeIE, "likee",
         R"RE(https?://(www\.)?likee\.video/(?:(?P<channel_name>[^/]+)/video/|v/)(?P<id>\w+))RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto info = likee_window_data(ctx, *webpage, video_id, "video info");
    if (!info) throw ExtractorError("Unable to parse video info");
    auto video_url = turl(*info, "video_url");
    if (!video_url) {
        if (const Value* origin = jget(*info, "originVideoInfo"))
            video_url = turl(*origin, "video_url");
    }
    if (!video_url) throw ExtractorError("Video was deleted");
    std::string no_watermark = *video_url;
    size_t pos = no_watermark.find("_4");
    if (pos != std::string::npos) no_watermark.erase(pos, 2);
    auto make_format = [&](const char* fid, const std::string& furl,
                           std::optional<int> quality) {
        Value f = Value::object({});
        f.set("format_id", Value(fid));
        f.set("url", Value(furl));
        const Value* h = jget(*info, "video_height");
        const Value* w = jget(*info, "video_width");
        f.set("height", h ? *h : Value());
        f.set("width", w ? *w : Value());
        if (quality) f.set("quality", Value(*quality));
        return f;
    };
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(*info, "msgText")));
    out.set("description", str_or_null(jstr(*info, "share_desc")));
    auto set_int = [&](const char* key, const char* field) {
        const Value* f = jget(*info, field);
        out.set(key, f ? ll_or_null(int_or_none(*f)) : Value());
    };
    set_int("view_count", "video_count");
    set_int("like_count", "likeCount");
    set_int("comment_count", "comment_count");
    const Value* nick = jget(*info, "nick_name");
    out.set("uploader", nick ? str_or_null(str_or_none(*nick)) : Value());
    const Value* likee_id = jget(*info, "likeeId");
    out.set("uploader_id",
            likee_id ? str_or_null(str_or_none(*likee_id)) : Value());
    std::optional<std::string> artist;
    if (const Value* sound = jget(*info, "sound"))
        artist = jstr(*sound, "owner_name");
    out.set("artist", str_or_null(artist));
    auto upload = jstr(*info, "uploadDate");
    out.set("timestamp", upload ? ll_or_null(parse_iso8601(*upload)) : Value());
    out.set("thumbnail", str_or_null(turl(*info, "coverUrl")));
    std::optional<long long> duration;
    if (const Value* option = jget(*info, "option_data"))
        if (const Value* dur = jget(*option, "dur")) duration = int_or_none(*dur);
    out.set("duration", ll_or_null(duration));
    out.set("formats",
            Value(Value::Array{make_format("mp4-with-watermark", *video_url,
                                           std::nullopt),
                               make_format("mp4-without-watermark", no_watermark,
                                           1)}));
    return out;
IE_END

IE_CLASS(LikeeUserIE, "likee:user",
         R"RE(https?://(www\.)?likee\.video/(?P<id>[^/]+)/?$)RE")
    std::string user_name = *match_id(url);
    auto webpage = ctx.webpage(url, user_name);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto info = likee_window_data(ctx, *webpage, user_name, "user info");
    if (!info) throw ExtractorError("Unable to parse user info");
    const Value* userinfo = jget(*info, "userinfo");
    std::string user_id =
        userinfo ? jstr_or_num(*userinfo, "uid").value_or("") : "";
    Value::Array entries;
    std::string last_post_id;
    while (true) {
        // Deviation: POST body is query-encoded (fetcher has no POST).
        auto user_videos = ctx.json(
            "https://api.like-video.com/likee-activity-flow-micro/videoApi/"
            "getUserVideo",
            user_name, true, std::nullopt,
            {{"uid", user_id},
             {"count", "50"},
             {"lastPostId", last_post_id},
             {"tabType", "0"}},
            {{"content-type", "application/json"}});
        if (!user_videos) throw ExtractorError("Unable to download JSON metadata");
        const Value* data = jget(*user_videos, "data");
        const Value* items = data ? jget(*data, "videoList") : nullptr;
        if (!items || !items->is_array() || items->as_array().empty()) break;
        std::string prev_post_id = last_post_id;
        for (const auto& item : items->as_array()) {
            last_post_id = jstr_or_num(item, "postId").value_or("");
            entries.push_back(url_result("https://likee.video/" + user_name +
                                         "/video/" + last_post_id));
        }
        if (last_post_id == prev_post_id) break;  // no-progress guard
    }
    return playlist_result(
        Value(entries), user_id,
        userinfo ? jstr(*userinfo, "user_name") : std::nullopt);
IE_END

}  // namespace

void register_group54_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<Mx3IE>());
    out.push_back(std::make_shared<Mx3NeoIE>());
    out.push_back(std::make_shared<Mx3VolksmusikIE>());
    out.push_back(std::make_shared<MindsIE>());
    out.push_back(std::make_shared<MindsGroupIE>());
    out.push_back(std::make_shared<MindsChannelIE>());
    out.push_back(std::make_shared<RadLiveIE>());
    out.push_back(std::make_shared<RadLiveSeasonIE>());
    out.push_back(std::make_shared<RadLiveChannelIE>());
    out.push_back(std::make_shared<LikeeIE>());
    out.push_back(std::make_shared<LikeeUserIE>());
}

}  // namespace ytdlp
