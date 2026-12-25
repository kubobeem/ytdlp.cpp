// Site extractors, group 63. See extractors_group63.hpp.
#include "extractors_group63.hpp"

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

// Deviations: Turner ngtv reduced to medium.ngtv.io appId path (group27
// precedent, no Adobe Pass token exchange); AWS SigV4 signing omitted for
// Shahid/ScrippsNetworksWatch (unsigned API call, injected fetcher assumed
// to handle auth); TennisTV login omitted (access_token cookie assumed);
// Telecinco geo headers / 403 geo mapping omitted; Locipo HEAD redirect
// check omitted.

std::optional<std::string> query_param(const std::string& url,
                                       const std::string& key) {
    return rx_opt({R"RE([?&])RE" + key + R"RE(=([^&#]+))RE"}, url, key);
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
// turner.py _extract_ngtv_info, reduced (see Deviations).
Value ngtv_info(ExtractContext& ctx, const std::string& media_id,
                const std::optional<std::string>& app_id) {
    Value info = Value::object({});
    Value::Array formats;
    Value subtitles = Value::object({});
    if (app_id) {
        auto media_data = ctx.json(
            "https://medium.ngtv.io/v2/media/" + media_id + "/desktop",
            media_id, false, std::nullopt, {{"appId", *app_id}});
        std::optional<std::string> m3u8_url;
        if (media_data) {
            const Value* media = jget(*media_data, "media");
            const Value* desktop = media ? jget(*media, "desktop") : nullptr;
            const Value* unprot =
                desktop ? jget(*desktop, "unprotected") : nullptr;
            const Value* unenc =
                unprot ? jget(*unprot, "unencrypted") : nullptr;
            if (unenc) {
                auto u = jstr(*unenc, "url");
                if (u && url_or_none(*u)) m3u8_url = u;
            }
        }
        if (m3u8_url) {
            M3u8Opts o;
            o.ext = std::string("mp4");
            o.m3u8_id = std::string("hls");
            o.fatal = false;
            auto [fmts, subs] =
                ctx.m3u8_formats_and_subtitles(*m3u8_url, media_id, o);
            for (auto& f : fmts) formats.push_back(f);
            subtitles = merge_subs(subtitles, subs);
        }
    }
    info.set("formats", Value(formats));
    info.set("subtitles", subtitles);
    return info;
}

// ---- tbs.py ----
IE_CLASS(TBSIE, "TBS",
         R"RE(https?://(?:www\.)?(?P<site>tbs|tntdrama|trutv)\.com(?P<path>/(?:(?P<watch>watch(?:tnt|tbs|trutv))|movies|shows/[^/?#]+/(?:clips|season-\d+/episode-\d+))/(?P<id>[^/?#]+)))RE")
    auto [named, groups] = match_valid_url(url);
    std::string site = named["site"], path = named["path"];
    std::string display_id = named["id"];
    bool is_live = !named["watch"].empty();
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value drupal = search_json(
        R"RE(<script\b[^>]+data-drupal-selector="drupal-settings-json"[^>]*>)RE",
        webpage, "drupal settings", display_id);
    const Value* playlist = jget(drupal, "turner_playlist");
    Value video_data = Value::object({});
    bool found = false;
    if (playlist && playlist->is_array())
        for (auto& v : playlist->as_array())
            if (is_live || jstr(v, "url").value_or("") == path) {
                video_data = v;
                found = true;
                break;
            }
    if (!found) throw ExtractorError("Unable to find video data");
    std::string media_id = jstr_or_num(video_data, "mediaID").value_or("");
    std::string title = jstr(video_data, "title").value_or("");
    std::optional<std::string> app_id;
    if (auto tok = jstr(drupal, "ngtv_token_url"))
        app_id = query_param(*tok, "appId");
    Value info = ngtv_info(ctx, media_id, app_id);
    Value::Array thumbnails;
    const Value* images = jget(video_data, "images");
    if (images && images->is_object())
        for (auto& kv : images->as_object()) {
            auto image_url = jstr(kv.second, "url");
            if (!image_url || jstr(kv.second, "type").value_or("") != "video")
                continue;
            Value i = Value::object({});
            i.set("id", Value(kv.first));
            i.set("url", Value(*image_url));
            auto w = rx_opt({R"RE((\d+)x(\d+))RE"}, *image_url, "width");
            auto h = rx_opt({R"RE((\d+)x(\d+))RE"}, *image_url, "height", "2");
            if (w && h) {
                i.set("width", Value(std::stod(*w)));
                i.set("height", Value(std::stod(*h)));
            }
            thumbnails.push_back(i);
        }
    auto desc = jstr(video_data, "descriptionNoTags");
    if (!desc || desc->empty())
        desc = jstr(video_data, "shortDescriptionNoTags");
    info.set("id", Value(media_id));
    info.set("title", Value(title));
    info.set("description",
             desc ? str_or_null(strip_or_none(Value(*desc))) : Value());
    const Value* dur = jget(video_data, "duration");
    auto duration = dur ? float_or_none(*dur) : std::nullopt;
    if (duration) info.set("duration", Value(*duration));
    const Value* created = jget(video_data, "created");
    info.set("timestamp",
             created ? ll_or_null(int_or_none(*created)) : Value());
    const Value* season = jget(video_data, "season");
    info.set("season_number",
             season ? ll_or_null(int_or_none(*season)) : Value());
    const Value* episode = jget(video_data, "episode");
    info.set("episode_number",
             episode ? ll_or_null(int_or_none(*episode)) : Value());
    info.set("thumbnails", Value(thumbnails));
    info.set("is_live", Value(is_live));
    if (site == "trutv") {
        Value::Array old;
        old.push_back(Value(site + " " + media_id));
        info.set("_old_archive_ids", Value(old));
    }
    return info;
IE_END

// ---- adultswim.py ----
IE_CLASS(AdultSwimIE, "AdultSwim",
         R"RE(https?://(?:www\.)?adultswim\.com/videos/(?P<show_path>[^/?#]+)(?:/(?P<episode_path>[^/?#]+))?)RE")
    auto [named, groups] = match_valid_url(url);
    std::string show_path = named["show_path"];
    std::string episode_path = named["episode_path"];
    std::string display_id = episode_path.empty() ? show_path : episode_path;
    std::string query = "query {\n  getShowBySlug(slug:\"" + show_path +
                        "\") {\n    ";
    if (!episode_path.empty())
        query += "title\n    getVideoBySlug(slug:\"" + episode_path +
                 "\") {\n      _id\n      auth\n      description\n"
                 "      duration\n      episodeNumber\n      launchDate\n"
                 "      mediaID\n      seasonNumber\n      poster\n"
                 "      title\n      tvRating\n    }";
    else
        query += "metaDescription\n    title\n"
                 "    videos(first:1000,sort:[\"episode_number\"]) {\n"
                 "      edges {\n        node {\n           _id\n"
                 "           slug\n        }\n      }\n    }";
    query += "\n  }\n}";
    std::string body = "{\"query\":" + Value(query).dump() + "}";
    auto resp = download_json(ctx.fetch,
                              "https://www.adultswim.com/api/search",
                              display_id, std::nullopt, true, body,
                              {{"Content-Type", "application/json"}});
    Value show_data = Value::object({});
    if (resp) {
        const Value* data = jget(*resp, "data");
        const Value* show = data ? jget(*data, "getShowBySlug") : nullptr;
        if (show) show_data = *show;
    }
    if (!episode_path.empty()) {
        const Value* vd = jget(show_data, "getVideoBySlug");
        Value video_data = vd ? *vd : Value::object({});
        std::string video_id = jstr_or_num(video_data, "_id").value_or("");
        std::string episode_title = jstr(video_data, "title").value_or("");
        std::string title = episode_title;
        auto series = jstr(show_data, "title");
        if (series && !series->empty()) title = *series + " - " + title;
        Value info = Value::object({});
        info.set("id", Value(video_id));
        info.set("title", Value(title));
        auto desc = jstr(video_data, "description");
        info.set("description",
                 desc ? str_or_null(strip_or_none(Value(*desc))) : Value());
        const Value* dur = jget(video_data, "duration");
        auto duration = dur ? float_or_none(*dur) : std::nullopt;
        info.set("duration", duration ? Value(*duration) : Value());
        info.set("formats", Value(Value::Array{}));
        info.set("subtitles", Value::object({}));
        const Value* rating = jget(video_data, "tvRating");
        auto age = rating ? parse_age_limit(*rating) : std::nullopt;
        info.set("age_limit", age ? Value(static_cast<double>(*age)) : Value());
        info.set("thumbnail", str_or_null(jstr(video_data, "poster")));
        auto launch = jstr(video_data, "launchDate");
        info.set("timestamp",
                 launch ? ll_or_null(parse_iso8601(*launch)) : Value());
        info.set("series", str_or_null(series));
        const Value* season = jget(video_data, "seasonNumber");
        info.set("season_number",
                 season ? ll_or_null(int_or_none(*season)) : Value());
        info.set("episode", Value(episode_title));
        const Value* epnum = jget(video_data, "episodeNumber");
        info.set("episode_number",
                 epnum ? ll_or_null(int_or_none(*epnum)) : Value());
        const Value* auth_v = jget(video_data, "auth");
        bool auth = auth_v && auth_v->is_bool() && auth_v->as_bool();
        auto media_id = jstr_or_num(video_data, "mediaID");
        if (media_id && !media_id->empty()) {
            Value ngtv = ngtv_info(ctx, *media_id, std::nullopt);
            info.set("formats", *jget(ngtv, "formats"));
            info.set("subtitles", *jget(ngtv, "subtitles"));
        }
        if (!auth) {
            auto extract_data = ctx.json(
                "https://www.adultswim.com/api/shows/v1/videos/" + video_id,
                video_id, false, std::nullopt, {{"fields", "stream"}});
            const Value* assets = nullptr;
            if (extract_data) {
                const Value* data = jget(*extract_data, "data");
                const Value* video = data ? jget(*data, "video") : nullptr;
                const Value* stream = video ? jget(*video, "stream") : nullptr;
                assets = stream ? jget(*stream, "assets") : nullptr;
            }
            Value::Array formats = jget(info, "formats")->as_array();
            Value subtitles = *jget(info, "subtitles");
            if (assets && assets->is_array())
                for (auto& asset : assets->as_array()) {
                    auto asset_url = jstr(asset, "url");
                    if (!asset_url || asset_url->empty()) continue;
                    auto ext = determine_ext(
                        *asset_url, mimetype2ext(jstr(asset, "mime_type")));
                    std::string e = ext.value_or("");
                    if (e == "m3u8") {
                        M3u8Opts o;
                        o.ext = std::string("mp4");
                        o.m3u8_id = std::string("hls");
                        o.fatal = false;
                        auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                            *asset_url, video_id, o);
                        for (auto& f : fmts) formats.push_back(f);
                        subtitles = merge_subs(subtitles, subs);
                    } else if (e == "scc" || e == "ttml" || e == "vtt") {
                        Value entry = Value::object({});
                        entry.set("url", Value(*asset_url));
                        Value::Array list;
                        const Value* cur = subtitles.find("en");
                        if (cur && cur->is_array()) list = cur->as_array();
                        list.push_back(entry);
                        subtitles.set("en", Value(list));
                    }
                }
            info.set("formats", Value(formats));
            info.set("subtitles", subtitles);
        }
        return info;
    }
    Value::Array entries;
    const Value* videos = jget(show_data, "videos");
    const Value* edges = videos ? jget(*videos, "edges") : nullptr;
    if (edges && edges->is_array())
        for (auto& edge : edges->as_array()) {
            const Value* node = jget(edge, "node");
            if (!node) continue;
            auto slug = jstr(*node, "slug");
            if (!slug || slug->empty()) continue;
            entries.push_back(url_result(
                "http://adultswim.com/videos/" + show_path + "/" + *slug,
                std::string("AdultSwim"), jstr_or_num(*node, "_id")));
        }
    auto meta = jstr(show_data, "metaDescription");
    return playlist_result(
        Value(entries), show_path, jstr(show_data, "title"),
        meta ? strip_or_none(Value(*meta)) : std::nullopt);
IE_END

// ---- telecinco.py ----
Value telecinco_parse_content(ExtractContext& ctx, const Value& content,
                              const std::string& url) {
    const Value* mid = jget(content, "dataMediaId");
    std::string video_id =
        mid && mid->is_array() && mid->as_array().size() > 1 &&
                mid->as_array()[1].is_string()
            ? mid->as_array()[1].as_string()
            : "";
    const Value* dc = jget(content, "dataConfig");
    std::string config_url =
        dc && dc->is_array() && dc->as_array().size() > 1 &&
                dc->as_array()[1].is_string()
            ? dc->as_array()[1].as_string()
            : "";
    auto config = ctx.json(config_url, video_id);
    Value config_v = config.value_or(Value::object({}));
    const Value* services = jget(config_v, "services");
    auto caronte_url = services ? jstr(*services, "caronte") : std::nullopt;
    auto caronte = ctx.json(caronte_url.value_or(""), video_id);
    Value caronte_v = caronte.value_or(Value::object({}));
    const Value* dls = jget(caronte_v, "dls");
    Value dl0 = dls && dls->is_array() && !dls->as_array().empty()
                    ? dls->as_array()[0]
                    : Value::object({});
    std::string stream = jstr(dl0, "stream").value_or("");
    std::string origin =
        rx_opt({R"RE(https?://[^/]+)RE"}, url, "origin", "0").value_or("");
    std::map<std::string, std::string> headers{{"Referer", url},
                                               {"Origin", origin}};
    std::string cdn_query;
    {
        auto gbx_url = services ? jstr(*services, "gbx") : std::nullopt;
        auto gbx = ctx.json(gbx_url.value_or(""), video_id);
        Value payload = Value::object({});
        const Value* bbx = jget(caronte_v, "bbx");
        payload.set("bbx", bbx ? *bbx : Value());
        const Value* gbx_v = gbx ? jget(*gbx, "gbx") : nullptr;
        payload.set("gbx", gbx_v ? *gbx_v : Value());
        auto cerbero_url = jstr(caronte_v, "cerbero").value_or("");
        auto cerbero = download_json(
            ctx.fetch, cerbero_url, video_id, std::nullopt, true,
            payload.dump(),
            {{"Content-Type", "application/json"},
             {"Referer", url},
             {"Origin", origin}});
        if (cerbero) {
            const Value* tokens = jget(*cerbero, "tokens");
            const Value* one = tokens ? jget(*tokens, "1") : nullptr;
            auto cdn = one ? jstr(*one, "cdn") : std::nullopt;
            if (cdn) cdn_query = *cdn;
        }
    }
    std::string stream_url = stream;
    if (!cdn_query.empty())
        stream_url += (stream.find('?') == std::string::npos ? "?" : "&") +
                      cdn_query;
    M3u8Opts o;
    o.ext = std::string("mp4");
    o.m3u8_id = std::string("hls");
    auto formats = ctx.m3u8_formats(stream_url, video_id, o);
    Value info = Value::object({});
    info.set("id", Value(video_id));
    const Value* info_v = jget(config_v, "info");
    info.set("title",
             str_or_null(info_v ? jstr(*info_v, "title") : std::nullopt));
    info.set("formats", formats_value(formats));
    std::optional<std::string> thumbnail;
    const Value* poster = jget(content, "dataPoster");
    if (poster && poster->is_array() && poster->as_array().size() > 1 &&
        poster->as_array()[1].is_string())
        thumbnail = url_or_none(poster->as_array()[1].as_string());
    if (!thumbnail) {
        const Value* p = jget(config_v, "poster");
        auto iu = p ? jstr(*p, "imageUrl") : std::nullopt;
        if (iu) thumbnail = url_or_none(*iu);
    }
    info.set("thumbnail", str_or_null(thumbnail));
    const Value* dd = jget(content, "dataDuration");
    std::optional<long long> duration;
    if (dd && dd->is_array() && dd->as_array().size() > 1)
        duration = int_or_none(dd->as_array()[1]);
    info.set("duration", ll_or_null(duration));
    Value http_headers = Value::object({});
    for (auto& kv : headers) http_headers.set(kv.first, Value(kv.second));
    info.set("http_headers", http_headers);
    return info;
}
IE_CLASS(TelecincoIE, "Telecinco",
         R"RE(https?://(?:www\.)?(?:telecinco\.es|cuatro\.com|mediaset\.es)/(?:[^/]+/)+(?P<id>.+?)\.html)RE")
    std::string display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::vector<Value> props_list;
    for (auto& tag : find_all(R"RE(<astro-island\b[^>]+>)RE", *webpage, "0")) {
        Value attrs = extract_attributes(tag);
        auto props = jstr(attrs, "props");
        if (!props) continue;
        auto parsed = parse_json_ie(*props, display_id, nullptr, false);
        if (parsed) props_list.push_back(*parsed);
    }
    auto prop1 = [&](const std::string& key) -> const Value* {
        for (auto& p : props_list) {
            const Value* v = jget(p, key);
            if (v && v->is_array() && v->as_array().size() > 1)
                return &v->as_array()[1];
        }
        return nullptr;
    };
    std::optional<std::string> description;
    if (const Value* lead = prop1("leadParagraph"))
        if (lead->is_string()) description = clean_html(lead->as_string());
    const Value* main_content = nullptr;
    for (auto& p : props_list) {
        const Value* content = jget(p, "content");
        if (content && content->is_array() && content->as_array().size() > 1 &&
            content->as_array()[1].is_object()) {
            main_content = &content->as_array()[1];
            break;
        }
        const Value* article = jget(p, "articleData");
        if (article && article->is_array() && article->as_array().size() > 1) {
            const Value* opening = jget(article->as_array()[1], "opening");
            if (opening && opening->is_array() &&
                opening->as_array().size() > 1 &&
                opening->as_array()[1].is_object()) {
                main_content = &opening->as_array()[1];
                break;
            }
        }
    }
    std::string editorial;
    if (const Value* et = prop1("editorialType"))
        if (et->is_string()) editorial = et->as_string();
    if (editorial != "VID") {
        Value::Array entries;
        for (auto& p : props_list) {
            const Value* article = jget(p, "articleData");
            if (!article || !article->is_array() ||
                article->as_array().size() <= 1)
                continue;
            const Value* opening = jget(article->as_array()[1], "opening");
            if (!opening || !opening->is_array() ||
                opening->as_array().size() <= 1)
                continue;
            const Value* body = jget(opening->as_array()[1], "body");
            if (!body || !body->is_array() || body->as_array().size() <= 1 ||
                !body->as_array()[1].is_array())
                continue;
            for (auto& item : body->as_array()[1].as_array()) {
                const Value* type_v = jget(item, "type");
                std::string type =
                    type_v && type_v->is_array() &&
                            type_v->as_array().size() > 1 &&
                            type_v->as_array()[1].is_string()
                        ? type_v->as_array()[1].as_string()
                        : "";
                const Value* content_v = jget(item, "content");
                const Value* content =
                    content_v && content_v->is_array() &&
                            content_v->as_array().size() > 1
                        ? &content_v->as_array()[1]
                        : nullptr;
                if (!content) continue;
                if (type == "paragraph" && content->is_string()) {
                    description = description.value_or("") +
                                  content->as_string();
                } else if (type == "video" && content->is_object()) {
                    entries.push_back(
                        telecinco_parse_content(ctx, *content, url));
                }
            }
        }
        std::string playlist_id = display_id;
        if (const Value* id_v = prop1("id")) {
            auto s = jstr_or_num(Value::object({{"id", *id_v}}), "id");
            if (s) playlist_id = *s;
        }
        std::optional<std::string> pl_title;
        if (main_content) {
            const Value* dt = jget(*main_content, "dataTitle");
            if (dt && dt->is_array() && dt->as_array().size() > 1 &&
                dt->as_array()[1].is_string())
                pl_title = dt->as_array()[1].as_string();
        }
        return playlist_result(
            Value(entries), playlist_id, pl_title,
            description ? clean_html(*description) : std::nullopt);
    }
    if (!main_content)
        throw ExtractorError("Unable to extract main content from webpage");
    Value info = telecinco_parse_content(ctx, *main_content, url);
    info.set("description", str_or_null(description));
    return info;
IE_END

// ---- tennistv.py ----
IE_CLASS(TennisTVIE, "TennisTV",
         R"RE(https?://(?:www\.)?tennistv\.com/videos/(?P<id>[-a-z0-9]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string entryid =
        rx_fatal({R"RE(data-entry-id=["']([^"']+))RE"}, *webpage, "entryID");
    // Login omitted: access_token assumed present in injected fetcher.
    auto session_json = ctx.json(
        "https://atppayments.streamamg.com/api/v1/session/ksession/?lang=en"
        "&apijwttoken=&entryId=" +
            entryid,
        video_id);
    Value session = session_json.value_or(Value::object({}));
    auto k_session = jstr(session, "KSession");
    if (!k_session)
        throw ExtractorError(
            "Failed to get KSession, possibly a premium video");
    M3u8Opts o;
    auto [formats, subtitles] = ctx.m3u8_formats_and_subtitles(
        "https://open.http.mp.streamamg.com/p/3001482/sp/300148200/"
        "playManifest/entryId/" +
            entryid + "/format/applehttp/protocol/https/a.m3u8?ks=" +
            *k_session,
        video_id, o);
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", str_or_null(generic_title("", *webpage)));
    auto desc = rx_opt(
        {R"RE(<span itemprop="description" content=["']([^"']+)["']>)RE"},
        *webpage, "description");
    if (!desc) desc = og_opt("description", *webpage);
    info.set("description", str_or_null(desc));
    info.set("thumbnail",
             Value("https://open.http.mp.streamamg.com/p/3001482/sp/"
                   "300148200/thumbnail/entry_id/" +
                   entryid + "/version/100001/height/1920"));
    auto upload = rx_opt(
        {R"RE(<span itemprop="uploadDate" content=["']([^"']+)["']>)RE"},
        *webpage, "upload time");
    info.set("timestamp",
             upload ? ll_or_null(unified_timestamp(*upload)) : Value());
    auto series = rx_opt({R"RE(data-series\s*?=\s*?"(.*?)")RE"}, *webpage,
                         "series");
    info.set("series", str_or_null(series && !series->empty() ? series
                                                               : std::nullopt));
    auto season = rx_opt({R"RE(data-tournament-city\s*?=\s*?"(.*?)")RE"},
                         *webpage, "season");
    info.set("season", str_or_null(season && !season->empty() ? season
                                                               : std::nullopt));
    auto episode = rx_opt({R"RE(data-round\s*?=\s*?"(.*?)")RE"}, *webpage,
                          "round");
    info.set("episode",
             str_or_null(episode && !episode->empty() ? episode
                                                       : std::nullopt));
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    return info;
IE_END
Value streaks_extract(ExtractContext& ctx, const std::string& project_id,
                      const std::string& media_id,
                      const std::map<std::string, std::string>& extra_headers = {}) {
    std::map<std::string, std::string> headers{
        {"Accept", "application/json"},
        {"Origin", "https://players.streaks.jp"}};
    for (auto& kv : extra_headers) headers[kv.first] = kv.second;
    auto resp = ctx.json("https://playback.api.streaks.jp/v1/projects/" +
                             project_id + "/medias/" + media_id,
                         media_id, true, std::nullopt, {}, headers);
    Value response = resp.value_or(Value::object({}));
    std::string type = jstr(response, "type").value_or("");
    std::optional<std::string> live_status;
    if (type == "clip") live_status = "was_live";
    else if (type == "file") live_status = "not_live";
    else if (type == "linear" || type == "live") live_status = "is_live";
    Value::Array formats;
    Value subtitles = Value::object({});
    const Value* sources = jget(response, "sources");
    if (sources && sources->is_array())
        for (const auto& source : sources->as_array()) {
            auto src = jstr(source, "src");
            if (!src || !url_or_none(*src)) continue;
            if (jget(source, "key_systems")) continue;  // DRM, skipped
            std::string ext = determine_ext(*src, std::nullopt).value_or("");
            std::string mime = jstr(source, "type").value_or("");
            if (ext != "m3u8" && mime.find("mpegurl") == std::string::npos)
                continue;
            M3u8Opts o;
            o.m3u8_id = "hls";
            o.fatal = false;
            auto [fmts, subs] =
                ctx.m3u8_formats_and_subtitles(*src, media_id, o);
            for (auto& f : fmts) formats.push_back(f);
            if (subs.is_object())
                for (auto& kv : subs.as_object())
                    if (!subtitles.find(kv.first))
                        subtitles.set(kv.first, kv.second);
        }
    const Value* tracks = jget(response, "tracks");
    if (tracks && tracks->is_array())
        for (const auto& track : tracks->as_array()) {
            std::string kind = jstr(track, "kind").value_or("");
            auto src = jstr(track, "src");
            if ((kind != "captions" && kind != "subtitles") || !src ||
                !url_or_none(*src))
                continue;
            std::string lang = jstr(track, "srclang").value_or("ja");
            std::transform(lang.begin(), lang.end(), lang.begin(),
                           [](unsigned char c) { return std::tolower(c); });
            Value entry = Value::object({});
            entry.set("url", Value(*src));
            const Value* existing = subtitles.find(lang);
            Value::Array list = existing && existing->is_array()
                                    ? existing->as_array()
                                    : Value::Array{};
            list.push_back(entry);
            subtitles.set(lang, Value(list));
        }
    Value out = Value::object({});
    out.set("id", str_or_null(jstr_or_num(response, "id")));
    out.set("display_id", Value(media_id));
    out.set("formats", Value(formats));
    out.set("live_status", str_or_null(live_status));
    out.set("subtitles", subtitles);
    out.set("uploader_id", Value(project_id));
    auto name = jstr(response, "name");
    out.set("title", name ? str_or_null(clean_html(*name)) : Value());
    auto desc = jstr(response, "description");
    out.set("description", desc ? str_or_null(clean_html(*desc)) : Value());
    const Value* dur = jget(response, "duration");
    auto duration = dur ? float_or_none(*dur) : std::nullopt;
    out.set("duration", duration ? Value(*duration) : Value());
    auto updated = jstr(response, "updated_at");
    out.set("modified_timestamp",
            updated ? ll_or_null(parse_iso8601(*updated)) : Value());
    auto created = jstr(response, "created_at");
    out.set("timestamp",
            created ? ll_or_null(parse_iso8601(*created)) : Value());
    Value::Array tags;
    const Value* tag_list = jget(response, "tags");
    if (tag_list && tag_list->is_array())
        for (const auto& t : tag_list->as_array())
            if (t.is_string())
                if (auto c = clean_html(t.as_string()))
                    if (!c->empty()) tags.push_back(Value(*c));
    out.set("tags", Value(tags));
    std::optional<std::string> thumbnail;
    for (const char* key : {"thumbnail", "poster"}) {
        const Value* thumb = jget(response, key);
        if (thumb) thumbnail = jstr(*thumb, "src");
        if (thumbnail) break;
    }
    out.set("thumbnail",
            thumbnail ? str_or_null(url_or_none(*thumbnail)) : Value());
    return out;
}


// ---- locipo.py ----
IE_CLASS(LocipoIE, "Locipo",
         R"RE(https?://locipo\.jp/(?:creative/(?P<id>[\da-f]{8}(?:-[\da-f]{4}){3}-[\da-f]{12})|embed/?\?(?:[^#]+&)?id=(?P<id2>[\da-f]{8}(?:-[\da-f]{4}){3}-[\da-f]{12})))RE")
    auto [named, groups] = match_valid_url(url);
    std::string video_id =
        !named["id"].empty() ? named["id"] : named["id2"];
    auto playlist_id = query_param(url, "list");
    if (playlist_id && yes_playlist(ctx.params, playlist_id, video_id))
        return url_result("https://locipo.jp/playlist/" + *playlist_id,
                          std::string("LocipoPlaylist"));
    auto creatives = ctx.json("https://web-api.locipo.jp/creatives/" + video_id,
                              video_id);
    Value creatives_v = creatives.value_or(Value::object({}));
    auto media_id = jstr(creatives_v, "media_id");
    if (!media_id) throw ExtractorError("Unable to extract Streaks media ID");
    auto webpage = ctx.webpage(url, video_id);
    std::string api_key;
    if (webpage) {
        Value config = search_json(R"RE(window\.__NUXT__\.config\s*=)RE",
                                   webpage, "config", video_id, "",
                                   R"({(?s:.+)})", false,
                                   Value::object({}),
                                   [](const std::string& s) {
                                       return js_to_json(s);
                                   });
        const Value* streaks = jget(config, "streaks");
        if (streaks) api_key = jstr(*streaks, "apiKey").value_or("");
    }
    Value info = streaks_extract(ctx, "locipo-prod", *media_id,
                                 {{"Origin", "https://locipo.jp"},
                                  {"X-Streaks-Api-Key", api_key}});
    auto name = jstr(creatives_v, "name");
    if (name) info.set("title", str_or_null(clean_html(*name)));
    auto desc = jstr(creatives_v, "description");
    if (desc) {
        auto c = clean_html(*desc);
        if (c && !c->empty()) info.set("description", Value(*c));
    }
    auto pub = jstr(creatives_v, "publication_started_at");
    if (pub) info.set("release_timestamp", ll_or_null(parse_iso8601(*pub)));
    auto keyword = jstr(creatives_v, "keyword");
    if (keyword) {
        auto c = clean_html(*keyword);
        Value::Array tags;
        if (c) {
            std::string rest = *c;
            while (true) {
                auto pos = rest.find(',');
                std::string part = rest.substr(0, pos);
                size_t b = part.find_first_not_of(" \t");
                size_t e = part.find_last_not_of(" \t");
                if (b != std::string::npos)
                    tags.push_back(Value(part.substr(b, e - b + 1)));
                if (pos == std::string::npos) break;
                rest = rest.substr(pos + 1);
            }
        }
        info.set("tags", Value(tags));
    }
    const Value* company = jget(creatives_v, "company");
    if (company) {
        auto cn = jstr(*company, "name");
        if (cn) {
            auto c = clean_html(*cn);
            if (c && !c->empty()) info.set("uploader", Value(*c));
        }
    }
    const Value* series = jget(creatives_v, "series");
    if (series && series->is_object()) {
        auto sn = jstr(*series, "name");
        if (sn) {
            auto c = clean_html(*sn);
            if (c && !c->empty()) info.set("series", Value(*c));
        }
        info.set("series_id", str_or_null(jstr_or_num(*series, "id")));
    }
    info.set("id", Value(video_id));
    return info;
IE_END

IE_CLASS(LocipoPlaylistIE, "LocipoPlaylist",
         R"RE(https?://locipo\.jp/(?:(?P<type>playlist)/(?P<id>[\da-f]{8}(?:-[\da-f]{4}){3}-[\da-f]{12})|(?P<type2>series)/(?P<id2>\d+)))RE")
    auto [named, groups] = match_valid_url(url);
    std::string playlist_type =
        !named["type"].empty() ? named["type"] : named["type2"];
    std::string playlist_id =
        !named["id"].empty() ? named["id"] : named["id2"];
    std::string path = playlist_type == "playlist" ? "playlists" : "series";
    auto first = ctx.json("https://web-api.locipo.jp/" + path + "/" +
                              playlist_id + "/creatives",
                          playlist_id);
    Value first_v = first.value_or(Value::object({}));
    const Value* total_v = jget(first_v, "total");
    long long total = total_v ? int_or_none(*total_v).value_or(0) : 0;
    Value::Array entries;
    std::optional<std::string> pl_title, pl_desc;
    auto collect = [&](const Value& creatives) {
        const Value* items = jget(creatives, "items");
        if (!items || !items->is_array()) return;
        for (auto& item : items->as_array()) {
            auto vid = jstr_or_num(item, "id");
            if (vid)
                entries.push_back(url_result(
                    "https://locipo.jp/creative/" + *vid,
                    std::string("Locipo")));
            if (!pl_title) {
                const Value* holder = jget(item, playlist_type);
                if (holder) {
                    auto n = jstr(*holder, "name");
                    if (n) pl_title = clean_html(*n);
                    auto d = jstr(*holder, "description");
                    if (d) pl_desc = clean_html(*d);
                }
            }
        }
    };
    collect(first_v);
    for (long long offset = 100; offset < total; offset += 100) {
        auto page = ctx.json(
            "https://web-api.locipo.jp/" + path + "/" + playlist_id +
                "/creatives",
            playlist_id, true, std::nullopt,
            {{"premium", "false"},
             {"live", "false"},
             {"limit", "100"},
             {"offset", std::to_string(offset)}});
        if (page) collect(*page);
    }
    return playlist_result(Value(entries), playlist_id, pl_title, pl_desc);
IE_END

// ---- shahid.py (AWS signing omitted, see Deviations) ----
Value shahid_call_api(ExtractContext& ctx, const std::string& path,
                      const std::string& video_id,
                      const std::optional<Value>& request = std::nullopt) {
    std::map<std::string, std::string> query;
    if (request) query["request"] = request->dump();
    auto resp = ctx.json("https://api2.shahid.net/proxy/v2/" + path, video_id,
                         true, std::nullopt, query);
    return resp.value_or(Value::object({}));
}
IE_CLASS(ShahidIE, "Shahid",
         R"RE(https?://shahid\.mbc\.net/[a-z]{2}/(?:serie|show|movie)s/[^/]+/(?P<type>episode|clip|movie)-(?P<id>\d+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string page_type = named["type"];
    std::string video_id = named["id"];
    if (page_type == "clip") page_type = "episode";
    Value playout_resp = shahid_call_api(ctx, "playout/new/url/" + video_id,
                                         video_id);
    const Value* playout = jget(playout_resp, "playout");
    Value playout_v = playout ? *playout : Value::object({});
    std::string playout_url = jstr(playout_v, "url").value_or("");
    // Strip aws.manifestfilter param.
    {
        auto pos = playout_url.find("aws.manifestfilter=");
        if (pos != std::string::npos) {
            auto end = playout_url.find('&', pos);
            if (end == std::string::npos)
                playout_url = playout_url.substr(0, pos);
            else
                playout_url = playout_url.substr(0, pos) +
                              playout_url.substr(end + 1);
            if (!playout_url.empty() && playout_url.back() == '?')
                playout_url.pop_back();
        }
    }
    M3u8Opts o;
    o.ext = std::string("mp4");
    auto formats = ctx.m3u8_formats(playout_url, video_id, o);
    auto response = ctx.json(
        "http://api.shahid.net/api/v1_1/" + page_type + "/" + video_id,
        video_id, true, std::nullopt,
        {{"apiKey", "sh@hid0nlin3"},
         {"hash", "b2wMCTHpSmyxGqQjJFOycRmLSex+BpTK/ooxy6vHaqs="}});
    Value resp_v = response.value_or(Value::object({}));
    const Value* data = jget(resp_v, "data");
    Value data_v = data ? *data : Value::object({});
    const Value* video = jget(data_v, page_type);
    Value video_v = video ? *video : Value::object({});
    Value::Array categories;
    const Value* genres = jget(video_v, "genres");
    if (genres && genres->is_array())
        for (auto& g : genres->as_array())
            if (auto n = jstr(g, "name")) categories.push_back(Value(*n));
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", str_or_null(jstr(video_v, "title")));
    info.set("description", str_or_null(jstr(video_v, "description")));
    info.set("thumbnail", str_or_null(jstr(video_v, "thumbnailUrl")));
    const Value* dur = jget(video_v, "duration");
    info.set("duration", dur ? ll_or_null(int_or_none(*dur)) : Value());
    auto ref_date = jstr(video_v, "referenceDate");
    info.set("timestamp",
             ref_date ? ll_or_null(parse_iso8601(*ref_date)) : Value());
    info.set("categories", Value(categories));
    auto series = jstr(video_v, "showTitle");
    if (!series || series->empty()) series = jstr(video_v, "showName");
    info.set("series", str_or_null(series));
    info.set("season", str_or_null(jstr(video_v, "seasonTitle")));
    const Value* sn = jget(video_v, "seasonNumber");
    info.set("season_number", sn ? ll_or_null(int_or_none(*sn)) : Value());
    info.set("season_id", str_or_null(jstr_or_num(video_v, "seasonId")));
    const Value* num = jget(video_v, "number");
    info.set("episode_number", num ? ll_or_null(int_or_none(*num)) : Value());
    info.set("episode_id", Value(video_id));
    info.set("formats", formats_value(formats));
    return info;
IE_END

IE_CLASS(ShahidShowIE, "ShahidShow",
         R"RE(https?://shahid\.mbc\.net/[a-z]{2}/(?:show|serie)s/[^/]+/(?:show|series)-(?P<id>\d+))RE")
    std::string show_id = match_id(url).value_or("");
    Value req = Value::object({});
    req.set("showId", Value(show_id));
    Value product_resp =
        shahid_call_api(ctx, "playableAsset", show_id, req);
    const Value* product = jget(product_resp, "productModel");
    Value product_v = product ? *product : Value::object({});
    const Value* playlist = jget(product_v, "playlist");
    Value playlist_v = playlist ? *playlist : Value::object({});
    std::string playlist_id = jstr_or_num(playlist_v, "id").value_or("");
    const Value* count_v = jget(playlist_v, "count");
    long long count = count_v ? int_or_none(*count_v).value_or(0) : 0;
    const Value* show = jget(product_v, "show");
    Value show_v = show ? *show : Value::object({});
    Value::Array entries;
    for (long long page = 0; page * 30 < count; ++page) {
        Value page_req = Value::object({});
        page_req.set("playListId", Value(playlist_id));
        page_req.set("pageNumber", Value(static_cast<double>(page)));
        page_req.set("pageSize", Value(30.0));
        Value sort = Value::object({});
        sort.set("order", Value("DESC"));
        sort.set("type", Value("SORTDATE"));
        page_req.set("sorts", Value(Value::Array{sort}));
        Value pl = shahid_call_api(ctx, "product/playlist", show_id, page_req);
        const Value* product_list = jget(pl, "productList");
        const Value* products =
            product_list ? jget(*product_list, "products") : nullptr;
        if (!products || !products->is_array()) break;
        for (auto& p : products->as_array()) {
            const Value* pu = jget(p, "productUrl");
            auto product_url = pu ? jstr(*pu, "url") : std::nullopt;
            if (!product_url || product_url->empty()) continue;
            entries.push_back(url_result(*product_url, std::string("Shahid"),
                                         jstr_or_num(p, "id"),
                                         jstr(p, "title")));
        }
    }
    return playlist_result(Value(entries), show_id, jstr(show_v, "title"),
                           jstr(show_v, "description"));
IE_END

// ---- amazon.py ----
IE_CLASS(AmazonStoreIE, "AmazonStore",
         R"RE(https?://(?:www\.)?amazon\.(?:[a-z]{2,3})(?:\.[a-z]{2})?/(?:[^/]+/)?(?:dp|gp/product)/(?P<id>[^/&#$?]+))RE")
    std::string playlist_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value data_json = search_json(
        R"RE(var\s?obj\s?=\s?jQuery\.parseJSON\(')RE", webpage, "data",
        playlist_id, "", R"({(?s:.+)})", true, std::nullopt,
        [](const std::string& s) { return js_to_json(s); });
    Value::Array entries;
    const Value* videos = jget(data_json, "videos");
    if (videos && videos->is_array())
        for (auto& video : videos->as_array()) {
            const Value* is_video = jget(video, "isVideo");
            auto vurl = jstr(video, "url");
            if (!is_video || !is_video->is_bool() || !is_video->as_bool() ||
                !vurl || vurl->empty())
                continue;
            Value entry = Value::object({});
            entry.set("id", str_or_null(jstr_or_num(video, "marketPlaceID")));
            entry.set("url", Value(*vurl));
            entry.set("title", str_or_null(jstr(video, "title")));
            auto thumb = jstr(video, "thumbUrl");
            if (!thumb || thumb->empty()) thumb = jstr(video, "thumb");
            entry.set("thumbnail", str_or_null(thumb));
            const Value* dur = jget(video, "durationSeconds");
            entry.set("duration", dur ? *dur : Value());
            const Value* vh = jget(video, "videoHeight");
            entry.set("height", vh ? ll_or_null(int_or_none(*vh)) : Value());
            const Value* vw = jget(video, "videoWidth");
            entry.set("width", vw ? ll_or_null(int_or_none(*vw)) : Value());
            entries.push_back(entry);
        }
    return playlist_result(Value(entries), playlist_id,
                           jstr(data_json, "title"));
IE_END

IE_CLASS(AmazonReviewsIE, "AmazonReviews",
         R"RE(https?://(?:www\.)?amazon\.(?:[a-z]{2,3})(?:\.[a-z]{2})?/gp/customer-reviews/(?P<id>[^/&#$?]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto review_body =
        get_element_by_attribute("data-hook", "review-body", *webpage);
    if (!review_body)
        throw ExtractorError("Review body was not found in webpage");
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    auto manifest_url =
        rx_opt({R"RE(data-video-url="([^"]+)")RE"}, *review_body, "m3u8 url");
    if (manifest_url && url_or_none(*manifest_url)) {
        M3u8Opts o;
        o.ext = std::string("mp4");
        o.fatal = false;
        auto [fmts, subs] =
            ctx.m3u8_formats_and_subtitles(*manifest_url, video_id, o);
        for (auto& f : fmts) formats.push_back(f);
        subtitles = subs;
    }
    auto video_url = rx_opt(
        {R"RE(<input[^>]+\bvalue="([^"]+)"[^>]+\bclass="video-url")RE"},
        *review_body, "mp4 url");
    if (video_url && url_or_none(*video_url)) {
        Value f = Value::object({});
        f.set("url", Value(*video_url));
        f.set("ext", Value("mp4"));
        f.set("format_id", Value("http-mp4"));
        formats.push_back(f);
    }
    if (formats.empty())
        throw ExtractorError("No video found for this customer review");
    Value info = Value::object({});
    info.set("id", Value(video_id));
    auto review_title =
        get_element_by_attribute("data-hook", "review-title", *webpage);
    std::optional<std::string> title;
    if (review_title) title = clean_html(*review_title);
    if (!title || title->empty()) title = generic_title(url, *webpage);
    info.set("title", str_or_null(title));
    auto spans = find_all(
        R"RE(<span(?:\s+class="cr-original-review-content")?>(.+?)</span>)RE",
        *review_body);
    info.set("description",
             spans.empty() ? Value() : str_or_null(clean_html(spans.back())));
    auto profile = get_element_by_class("a-profile-name", *webpage);
    info.set("uploader",
             profile ? str_or_null(clean_html(*profile)) : Value());
    auto rating_el =
        get_element_by_attribute("data-hook", "review-star-rating", *webpage);
    std::optional<double> rating;
    if (rating_el) {
        auto cleaned = clean_html(*rating_el).value_or("");
        auto sp = cleaned.find(' ');
        rating = float_or_none(Value(cleaned.substr(0, sp)));
    }
    info.set("average_rating", rating ? Value(*rating) : Value());
    info.set("thumbnail",
             str_or_null(rx_opt({R"RE(data-thumbnail-url="([^"]+)")RE"},
                                *review_body, "thumbnail")));
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    return info;
IE_END

// ---- scrippsnetworks.py (AWS signing omitted, see Deviations) ----
IE_CLASS(ScrippsNetworksWatchIE, "scrippsnetworks:watch",
         R"RE(https?://watch\.(?P<site>geniuskitchen)\.com/(?:player\.[A-Z0-9]+\.html#|show/(?:[^/]+/){2}|player/)(?P<id>\d+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string video_id = named["id"];
    auto resp = ctx.json(
        "https://web.api.video.snidigital.com/1/web/brands/genius/episodes/"
        "scrid/" +
            video_id,
        video_id);
    std::string mcp_id;
    if (resp) {
        const Value* results = jget(*resp, "results");
        if (results && results->is_array() && !results->as_array().empty())
            mcp_id = jstr_or_num(results->as_array()[0], "mcpId").value_or("");
    }
    if (mcp_id.empty())
        throw ExtractorError("Unable to extract mcpId");
    return url_result(
        "anvato:anvato_scripps_app_web_prod_"
        "0837996dbe373629133857ae9eb72e740424d80a:" +
            mcp_id,
        std::string("Anvato"), mcp_id);
IE_END

}  // namespace

void register_group63_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<TBSIE>());
    out.push_back(std::make_shared<AdultSwimIE>());
    out.push_back(std::make_shared<TelecincoIE>());
    out.push_back(std::make_shared<TennisTVIE>());
    out.push_back(std::make_shared<LocipoIE>());
    out.push_back(std::make_shared<LocipoPlaylistIE>());
    out.push_back(std::make_shared<ShahidIE>());
    out.push_back(std::make_shared<ShahidShowIE>());
    out.push_back(std::make_shared<AmazonStoreIE>());
    out.push_back(std::make_shared<AmazonReviewsIE>());
    out.push_back(std::make_shared<ScrippsNetworksWatchIE>());
}

}  // namespace ytdlp
