// Site extractors, group 62. See extractors_group62.hpp.
#include "extractors_group62.hpp"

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

// Deviations: Glomex origin smuggling omitted (default origin used);
// Ivi CMAC signing omitted (unsigned site path only, POST body not sent);
// IPrima login omitted (injected fetcher assumed authenticated);
// SRGSSR Akamai token path reduced to plain HLS.

std::optional<std::string> query_param(const std::string& url,
                                       const std::string& key) {
    return rx_opt({R"RE([?&])RE" + key + R"RE(=([^&#]+))RE"}, url, key);
}

// ---- glomex.py ----
Value glomex_extract_api(ExtractContext& ctx, const Value& video,
                         const std::string& video_id) {
    if (jstr(video, "error_code").value_or("") == "contentGeoblocked")
        throw ExtractorError("Content is geoblocked");
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    const Value* source = jget(video, "source");
    if (source && source->is_object())
        for (auto& kv : source->as_object()) {
            if (!kv.second.is_string()) continue;
            std::string format_url = kv.second.as_string();
            if (determine_ext(format_url, std::nullopt).value_or("") ==
                "m3u8") {
                M3u8Opts o;
                o.m3u8_id = kv.first;
                o.fatal = false;
                auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                    format_url, video_id, o);
                for (auto& f : fmts) formats.push_back(f);
                if (subs.is_object())
                    for (auto& skv : subs.as_object())
                        if (!subtitles.find(skv.first))
                            subtitles.set(skv.first, skv.second);
            } else {
                Value f = Value::object({});
                f.set("url", Value(format_url));
                f.set("format_id", Value(kv.first));
                formats.push_back(f);
            }
        }
    if (auto language = jstr(video, "language"))
        for (auto& f : formats) f.set("language", Value(*language));
    Value::Array thumbnails;
    auto add_thumb = [&](const Value& image) {
        auto image_url = jstr(image, "url");
        if (!image_url) return;
        Value t = Value::object({});
        t.set("id", str_or_null(jstr_or_num(image, "id")));
        t.set("url", Value(*image_url + "/profile:player-960x540"));
        t.set("width", Value(960));
        t.set("height", Value(540));
        thumbnails.push_back(t);
    };
    const Value* images = jget(video, "images");
    if (images && images->is_array())
        for (const auto& image : images->as_array()) add_thumb(image);
    if (const Value* image = jget(video, "image")) add_thumb(*image);
    Value out = Value::object({});
    auto clip_id = jstr_or_num(video, "clip_id");
    out.set("id", Value(clip_id.value_or(video_id)));
    out.set("title", str_or_null(jstr(video, "title")));
    out.set("description", str_or_null(jstr(video, "description")));
    out.set("thumbnails", Value(thumbnails));
    const Value* dur = jget(video, "clip_duration");
    out.set("duration", dur ? ll_or_null(int_or_none(*dur)) : Value());
    const Value* created = jget(video, "created_at");
    out.set("timestamp", created ? *created : Value());
    out.set("formats", formats_value(formats));
    out.set("subtitles", subtitles);
    return out;
}

IE_CLASS(GlomexIE, "glomex",
         R"RE(https?://video\.glomex\.com/[^/]+/(?P<id>v-[^-]+))RE")
    std::string video_id = match_id(url).value_or("");
    return url_result(
        "https://player.glomex.com/integration/1/iframe-player.html"
        "?playlistId=" +
            video_id + "&integrationId=19syy24xjn1oqlpc",
        "glomex:embed", video_id);
IE_END

IE_CLASS(GlomexEmbedIE, "glomex:embed",
         R"RE(https?://player\.glomex\.com/integration/[^/]/iframe-player\.html\?([^#]+&)?playlistId=(?P<id>[^#&]+))RE")
    std::string playlist_id = match_id(url).value_or("");
    auto integration = query_param(url, "integrationId");
    if (!integration) throw ExtractorError("No integrationId in URL");
    auto api_data = ctx.json(
        "https://integration-cloudfront-eu-west-1.mes.glomex.cloud/",
        playlist_id, true, std::nullopt,
        {{"integration_id", *integration},
         {"playlist_id", playlist_id},
         {"current_url", "https://player.glomex.com/"}});
    const Value* videos =
        api_data ? jget(*api_data, "videos") : nullptr;
    if (!videos || !videos->is_array() || videos->as_array().empty())
        throw ExtractorError("no videos found for " + playlist_id);
    Value::Array entries;
    for (const auto& video : videos->as_array())
        entries.push_back(glomex_extract_api(ctx, video, playlist_id));
    if (entries.size() == 1) return entries[0];
    return playlist_result(Value(entries), playlist_id);
IE_END

// ---- daum.py ----
IE_CLASS(DaumIE, "daum.net",
         R"RE(https?://(?:(?:m\.)?tvpot\.daum\.net/v/|videofarm\.daum\.net/controller/player/VodPlayer\.swf\?vid=)(?P<id>[^?#&]+))RE")
    std::string video_id = match_id(url).value_or("");
    bool all_digits = !video_id.empty() &&
                      std::all_of(video_id.begin(), video_id.end(),
                                  [](unsigned char c) { return std::isdigit(c); });
    if (!all_digits) video_id += "@my";
    return url_result("http://tv.kakao.com/embed/player/cliplink/" + video_id,
                      "Kakao", video_id);
IE_END

IE_CLASS(DaumClipIE, "daum.net:clip",
         R"RE(https?://(?:m\.)?tvpot\.daum\.net/(?:clip/ClipView.(?:do|tv)|mypot/View.do)\?.*?clipid=(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    return url_result("http://tv.kakao.com/embed/player/cliplink/" + video_id,
                      "Kakao", video_id);
IE_END

std::pair<std::optional<std::string>, Value::Array> daum_entries(
    ExtractContext& ctx, const std::string& list_id,
    const std::string& list_id_type) {
    std::optional<std::string> name;
    Value::Array entries;
    for (int pagenum = 1;; ++pagenum) {
        auto list_info = ctx.json(
            "http://tvpot.daum.net/mypot/json/GetClipInfo.do?size=48&"
            "init=true&order=date&page=" +
                std::to_string(pagenum) + "&" + list_id_type + "=" + list_id,
            list_id);
        Value info = list_info.value_or(Value::object({}));
        const Value* clips = jget(info, "clip_list");
        if (clips && clips->is_array())
            for (const auto& clip : clips->as_array())
                entries.push_back(url_result(
                    "http://tvpot.daum.net/v/" +
                    jstr_or_num(clip, "vid").value_or("")));
        if (!name) {
            const Value* bean = jget(info, "playlist_bean");
            if (bean) name = jstr(*bean, "name");
            if (!name) {
                const Value* pot = jget(info, "potInfo");
                if (pot) name = jstr(*pot, "name");
            }
        }
        const Value* has_more = jget(info, "has_more");
        if (!has_more || (has_more->is_bool() && !has_more->as_bool()))
            break;
    }
    return {name, entries};
}
std::optional<Value> daum_check_clip(ExtractContext& ctx,
                                     const std::string& url) {
    auto clip_id = query_param(url, "clipid");
    if (!clip_id) return std::nullopt;
    // _yes_playlist: params noplaylist decides; default is playlist.
    const Value* noplaylist = ctx.params.find("noplaylist");
    bool yes_playlist =
        !(noplaylist && noplaylist->is_bool() && noplaylist->as_bool());
    if (!yes_playlist)
        return url_result(
            "http://tvpot.daum.net/clip/ClipView.do?clipid=" + *clip_id,
            "DaumClip");
    return std::nullopt;
}

IE_CLASS(DaumPlaylistIE, "daum.net:playlist",
         R"RE(https?://(?:m\.)?tvpot\.daum\.net/mypot/(?:View\.do|Top\.tv)\?.*?playlistid=(?P<id>[0-9]+))RE")
    std::string list_id = match_id(url).value_or("");
    if (auto clip = daum_check_clip(ctx, url)) return *clip;
    auto [name, entries] = daum_entries(ctx, list_id, "playlistid");
    return playlist_result(Value(entries), list_id, name);
IE_END

IE_CLASS(DaumUserIE, "daum.net:user",
         R"RE(https?://(?:m\.)?tvpot\.daum\.net/mypot/(?:View|Top)\.(?:do|tv)\?.*?ownerid=(?P<id>[0-9a-zA-Z]+))RE")
    std::string list_id = match_id(url).value_or("");
    if (auto clip = daum_check_clip(ctx, url)) return *clip;
    if (auto playlist_id = query_param(url, "playlistid"))
        return url_result(
            "http://tvpot.daum.net/mypot/View.do?playlistid=" + *playlist_id,
            "DaumPlaylist");
    auto [name, entries] = daum_entries(ctx, list_id, "ownerid");
    return playlist_result(Value(entries), list_id, name);
IE_END

// ---- srgssr.py ----
IE_CLASS(SRGSSRIE, "SRGSSR",
         R"RE((?:https?://tp\.srgssr\.ch/p(?:/[^/]+)+\?urn=urn|srgssr):(?P<bu>srf|rts|rsi|rtr|swi):(?:[^:]+:)?(?P<type>video|audio):(?P<id>[0-9a-f\-]{36}|\d+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string bu = named["bu"];
    std::string media_type = named["type"];
    std::string media_id = named["id"];
    std::map<std::string, std::string> query;
    if (media_type == "video") query["onlyChapters"] = "True";
    auto resp = ctx.json("https://il.srgssr.ch/integrationlayer/2.0/" + bu +
                             "/mediaComposition/" + media_type + "/" +
                             media_id + ".json",
                         media_id, true, std::nullopt, query);
    const Value* chapters = resp ? jget(*resp, "chapterList") : nullptr;
    Value media_data = Value::object({});
    bool found = false;
    if (chapters && chapters->is_array())
        for (const auto& chapter : chapters->as_array())
            if (jstr_or_num(chapter, "id").value_or("") == media_id) {
                media_data = chapter;
                found = true;
                break;
            }
    if (!found) throw ExtractorError("No media information found");
    static const std::map<std::string, std::string> kErrors{
        {"AGERATING12",
         "To protect children under the age of 12, this video is only "
         "available between 8 p.m. and 6 a.m."},
        {"AGERATING18",
         "To protect children under the age of 18, this video is only "
         "available between 11 p.m. and 5 a.m."},
        {"GEOBLOCK",
         "For legal reasons, this video is only available in Switzerland."},
        {"LEGAL", "The video cannot be transmitted for legal reasons."},
        {"STARTDATE",
         "This video is not yet available. Please try again later."}};
    auto block = jstr(media_data, "blockReason");
    if (block && kErrors.count(*block))
        throw ExtractorError("SRGSSR said: " + kErrors.at(*block));
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    auto quality_of = [](const std::optional<std::string>& q) {
        if (q && *q == "SD") return Value(0);
        if (q && *q == "HD") return Value(1);
        return Value();
    };
    const Value* resources = jget(media_data, "resourceList");
    if (resources && resources->is_array())
        for (const auto& source : resources->as_array()) {
            auto format_url = jstr(source, "url");
            if (!format_url) continue;
            std::string protocol = jstr(source, "protocol").value_or("");
            auto quality = jstr(source, "quality");
            std::string format_id = protocol;
            if (auto encoding = jstr(source, "encoding"))
                format_id += "-" + *encoding;
            if (quality) format_id += "-" + *quality;
            if (protocol == "HLS" || protocol == "HDS") {
                M3u8Opts o;
                o.m3u8_id = format_id;
                o.fatal = false;
                auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                    *format_url, media_id, o);
                for (auto& f : fmts) formats.push_back(f);
                if (subs.is_object())
                    for (auto& kv : subs.as_object())
                        if (!subtitles.find(kv.first))
                            subtitles.set(kv.first, kv.second);
            } else if (protocol == "HTTP" || protocol == "HTTPS") {
                Value f = Value::object({});
                f.set("format_id", Value(format_id));
                f.set("url", Value(*format_url));
                f.set("quality", quality_of(quality));
                formats.push_back(f);
            }
        }
    const Value* position = jget(media_data, "position");
    if (position && int_or_none(*position).value_or(-1) == 0) {
        for (const char* p : {"S", "H"}) {
            auto podcast_url =
                jstr(media_data, std::string("podcast") + p + "dUrl");
            if (!podcast_url) continue;
            std::string quality = std::string(p) + "D";
            Value f = Value::object({});
            f.set("format_id", Value("PODCAST-" + quality));
            f.set("url", Value(*podcast_url));
            f.set("quality", quality_of(quality));
            formats.push_back(f);
        }
    }
    if (media_type == "video") {
        static const std::map<std::string, std::string> kLang{
            {"srf", "de"}, {"rts", "fr"}, {"rsi", "it"},
            {"rtr", "rm"}, {"swi", "en"}};
        const Value* subs_list = jget(media_data, "subtitleList");
        if (subs_list && subs_list->is_array())
            for (const auto& sub : subs_list->as_array()) {
                auto sub_url = jstr(sub, "url");
                if (!sub_url) continue;
                std::string lang =
                    jstr(sub, "locale").value_or(kLang.at(bu));
                Value entry = Value::object({});
                entry.set("url", Value(*sub_url));
                const Value* existing = subtitles.find(lang);
                Value::Array list = existing && existing->is_array()
                                        ? existing->as_array()
                                        : Value::Array{};
                list.push_back(entry);
                subtitles.set(lang, Value(list));
            }
    }
    Value out = Value::object({});
    out.set("id", Value(media_id));
    out.set("title", str_or_null(jstr(media_data, "title")));
    out.set("description", str_or_null(jstr(media_data, "description")));
    auto date = jstr(media_data, "date");
    out.set("timestamp", date ? ll_or_null(parse_iso8601(*date)) : Value());
    out.set("thumbnail", str_or_null(jstr(media_data, "imageUrl")));
    const Value* dur = jget(media_data, "duration");
    auto duration = dur ? float_or_none(*dur, 1000) : std::nullopt;
    out.set("duration", duration ? Value(*duration) : Value());
    out.set("subtitles", subtitles);
    out.set("formats", formats_value(formats));
    return out;
IE_END

IE_CLASS(SRGSSRPlayIE, "SRGSSRPlay",
         R"RE(https?://(?:(?:www|play)\.)?(?P<bu>srf|rts|rsi|rtr|swissinfo)\.ch/play/(?:tv|radio)/(?:[^/]+/(?P<type>video|audio)/[^?]+|popup(?P<type2>video|audio)player)\?.*?\b(?:id=|urn=urn:[^:]+:video:)(?P<id>[0-9a-f\-]{36}|\d+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string bu = named["bu"];
    std::string media_type =
        named.count("type") && !named["type"].empty() ? named["type"]
                                                      : named["type2"];
    return url_result("srgssr:" + bu.substr(0, 3) + ":" + media_type + ":" +
                          named["id"],
                      "SRGSSR");
IE_END

// ---- ivi.py (CMAC signing omitted) ----
IE_CLASS(IviIE, "ivi",
         R"RE(https?://(?:www\.)?ivi\.(?:ru|tv)/(?:watch/(?:[^/]+/)?|video/player\?.*?videoId=)(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto video_json = ctx.json("https://api.ivi.ru/light/", video_id, true,
                               std::nullopt, {{"videoId", video_id}});
    Value root = video_json.value_or(Value::object({}));
    if (const Value* error = jget(root, "error")) {
        auto origin = jstr(*error, "origin");
        auto message = jstr(*error, "message");
        if (!message) message = jstr(*error, "user_message");
        if (origin && *origin == "NoRedisValidData")
            throw ExtractorError("Video " + video_id + " does not exist");
        throw ExtractorError("Unable to download video " + video_id +
                             (message ? ": " + *message : ""));
    }
    const Value* result_ptr = jget(root, "result");
    Value result = result_ptr ? *result_ptr : Value::object({});
    std::string title = jstr(result, "title").value_or("");
    Value::Array formats;
    const Value* files = jget(result, "files");
    if (files && files->is_array())
        for (const auto& f : files->as_array()) {
            auto f_url = jstr(f, "url");
            std::string content_format =
                jstr(f, "content_format").value_or("");
            if (!f_url) continue;
            if (content_format.find("-MDRM-") != std::string::npos ||
                content_format.find("-FPS-") != std::string::npos)
                continue;
            Value fmt = Value::object({});
            fmt.set("url", Value(*f_url));
            fmt.set("format_id", Value(content_format));
            const Value* size = jget(f, "size_in_bytes");
            fmt.set("filesize", size ? ll_or_null(int_or_none(*size)) : Value());
            formats.push_back(fmt);
        }
    auto compilation = jstr(result, "compilation");
    std::optional<std::string> episode;
    if (compilation) {
        episode = title;
        title = *compilation + " - " + title;
    }
    Value::Array thumbnails;
    const Value* previews = jget(result, "preview");
    if (previews && previews->is_array())
        for (const auto& preview : previews->as_array())
            if (auto preview_url = jstr(preview, "url")) {
                Value t = Value::object({});
                t.set("url", Value(*preview_url));
                t.set("id", str_or_null(jstr(preview, "content_format")));
                thumbnails.push_back(t);
            }
    std::string webpage = ctx.webpage(url, video_id, false).value_or("");
    SearchOpts o;
    o.fatal = false;
    auto season = rx_opt(
        {R"RE(<li[^>]+class="season active"[^>]*><a[^>]+>([^<]+))RE"},
        webpage, "season");
    auto season_number = rx_opt(
        {R"RE(<li[^>]+class="season active"[^>]*><a[^>]+data-season(?:-index)?="(\d+)")RE"},
        webpage, "season number");
    auto episode_number = rx_opt(
        {R"RE(itemprop="episode"[^>]*>\s*<meta[^>]+itemprop="episodeNumber"[^>]+content="(\d+))RE"},
        webpage, "episode number");
    auto description = og_search_description(webpage, o);
    if (!description) description = meta_opt2({"description"}, webpage);
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(title));
    out.set("series", str_or_null(compilation));
    out.set("season", str_or_null(season));
    out.set("season_number",
            season_number ? Value(std::stod(*season_number)) : Value());
    out.set("episode", str_or_null(episode));
    out.set("episode_number",
            episode_number ? Value(std::stod(*episode_number)) : Value());
    out.set("thumbnails", Value(thumbnails));
    out.set("description", str_or_null(description));
    const Value* dur = jget(result, "duration");
    out.set("duration", dur ? ll_or_null(int_or_none(*dur)) : Value());
    out.set("formats", Value(formats));
    return out;
IE_END

IE_CLASS(IviCompilationIE, "ivi:compilation",
         R"RE(https?://(?:www\.)?ivi\.ru/watch/(?P<compilationid>[a-z\d_-]+)(?:/season(?P<seasonid>\d+))?$)RE")
    auto [named, groups] = match_valid_url(url);
    std::string compilation_id = named["compilationid"];
    std::string season_id =
        named.count("seasonid") ? named["seasonid"] : "";
    auto extract_entries = [&](const std::string& html) {
        Value::Array entries;
        for (const auto& serie : find_all(
                 "<a\\b[^>]+\\bhref=[\"']/watch/" + compilation_id +
                     "/(\\d+)[\"']",
                 html))
            entries.push_back(url_result("http://www.ivi.ru/watch/" +
                                             compilation_id + "/" + serie,
                                         "ivi"));
        return entries;
    };
    std::string playlist_id;
    std::optional<std::string> playlist_title;
    Value::Array entries;
    if (!season_id.empty()) {
        std::string season_page =
            ctx.webpage(url, compilation_id).value_or("");
        playlist_id = compilation_id + "/season" + season_id;
        playlist_title = meta_opt2({"title"}, season_page);
        entries = extract_entries(season_page);
    } else {
        std::string compilation_page =
            ctx.webpage(url, compilation_id).value_or("");
        playlist_id = compilation_id;
        playlist_title = meta_opt2({"title"}, compilation_page);
        auto seasons = find_all(
            "<a href=\"/watch/" + compilation_id + "/season(\\d+)",
            compilation_page);
        if (seasons.empty()) {
            entries = extract_entries(compilation_page);
        } else {
            for (const auto& sid : seasons) {
                std::string season_page = ctx.webpage(
                    "http://www.ivi.ru/watch/" + compilation_id + "/season" +
                        sid,
                    compilation_id)
                                              .value_or("");
                for (auto& e : extract_entries(season_page))
                    entries.push_back(e);
            }
        }
    }
    return playlist_result(Value(entries), playlist_id, playlist_title);
IE_END

// ---- iprima.py (login omitted) ----
IE_CLASS(IPrimaIE, "IPrima",
         R"RE(https?://[^/]+\.iprima\.cz/(?:[^/]+/)*(?P<id>[^/?#&]+))RE")
    std::string display_id = match_id(url).value_or("");
    if (url.find("cnn.iprima.cz") != std::string::npos)
        throw UnsupportedError(url);
    std::string webpage = ctx.webpage(url, display_id).value_or("");
    SearchOpts o;
    o.fatal = false;
    auto title = html_extract_title(webpage, "title", o);
    if (!title) title = meta_opt2({"og:title", "twitter:title"}, webpage);
    auto video_id = rx_opt(
        {R"RE(productId\s*=\s*['"](?P<id>p\d+)['"])RE",
         R"RE(pproduct_id\s*=\s*['"](?P<id>p\d+)['"])RE",
         R"RE(let\s+videos\s*=\s*['"](?P<id>p\d+)['"])RE"},
        webpage, "real id", "id");
    if (!video_id) {
        // __NUXT_DATA__ fallback: first p<digits> string in the payload.
        auto nuxt = rx_opt(
            {R"RE(<script[^>]+\bid=["']__NUXT_DATA__["'][^>]*>(\[.+?\])</script>)RE"},
            webpage, "nuxt data");
        if (nuxt)
            video_id = rx_opt({R"RE("(p\d+)")RE"}, *nuxt, "real id");
    }
    if (!video_id)
        throw ExtractorError("Unable to extract video ID from webpage");
    auto metadata_resp = ctx.json(
        "https://api.play-backend.iprima.cz/api/v1//products/id-" +
            *video_id + "/play",
        *video_id, false);
    Value metadata = metadata_resp.value_or(Value::object({}));
    auto error_code = jstr(metadata, "errorCode");
    if (error_code && *error_code == "PLAY_GEOIP_DENIED")
        throw ExtractorError("Geo restricted (CZ)");
    if (error_code)
        throw ExtractorError("Access to stream infos forbidden");
    const Value* stream_infos = jget(metadata, "streamInfos");
    if (!stream_infos)
        throw ExtractorError("Reading stream infos failed");
    std::vector<Value> formats;
    if (stream_infos->is_array())
        for (const auto& manifest : stream_infos->as_array()) {
            std::string manifest_type = jstr(manifest, "type").value_or("");
            auto manifest_url = jstr(manifest, "url");
            if (!manifest_url) continue;
            std::string ext =
                determine_ext(*manifest_url, std::nullopt).value_or("");
            if (manifest_type == "HLS" || ext == "m3u8") {
                M3u8Opts mo;
                mo.m3u8_id = "hls";
                mo.fatal = false;
                for (auto& f : ctx.m3u8_formats(*manifest_url, *video_id, mo))
                    formats.push_back(f);
            } else if (manifest_type == "DASH" || ext == "mpd") {
                ManifestOpts mo;
                mo.mpd_id = "dash";
                mo.fatal = false;
                for (auto& f : ctx.mpd_formats(*manifest_url, *video_id, mo))
                    formats.push_back(f);
            }
        }
    Value out = Value::object({});
    out.set("id", Value(*video_id));
    out.set("title", str_or_null(title));
    out.set("thumbnail",
            str_or_null(meta_opt2(
                {"thumbnail", "og:image", "twitter:image"}, webpage)));
    out.set("formats", formats_value(formats));
    out.set("description",
            str_or_null(meta_opt2(
                {"description", "og:description", "twitter:description"},
                webpage)));
    return out;
IE_END

IE_CLASS(IPrimaCNNIE, "IPrimaCNN",
         R"RE(https?://cnn\.iprima\.cz/(?:[^/]+/)*(?P<id>[^/?#&]+))RE")
    std::string display_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, display_id).value_or("");
    SearchOpts o;
    o.fatal = false;
    auto title = og_search_title(webpage, o);
    if (!title)
        title = rx_opt({R"RE(<h1>([^<]+))RE"}, webpage, "title");
    auto video_id = rx_opt(
        {R"RE(<iframe[^>]+\bsrc=["'](?:https?:)?//(?:api\.play-backend\.iprima\.cz/prehravac/embedded|prima\.iprima\.cz/[^/]+/[^/]+)\?.*?\bid=(p\d+))RE",
         R"RE(data-product="([^"]+)">)RE",
         R"RE(id=["']player-(p\d+)")RE",
         R"RE(playerId\s*:\s*["']player-(p\d+))RE",
         R"RE(\bvideos\s*=\s*["'](p\d+))RE"},
        webpage, "real id");
    if (!video_id) throw ExtractorError("Unable to extract real id");
    std::string playerpage = ctx.webpage(
        "http://play.iprima.cz/prehravac/init", *video_id, true,
        std::nullopt, {{"_infuse", "1"}, {"productId", *video_id}},
        {{"Referer", url}})
                                 .value_or("");
    std::vector<Value> formats;
    auto extract_formats = [&](const std::string& format_url,
                               const std::string& format_key = "",
                               const std::optional<std::string>& lang =
                                   std::nullopt) {
        std::string ext =
            determine_ext(format_url, std::nullopt).value_or("");
        if (format_key == "hls" || ext == "m3u8") {
            M3u8Opts mo;
            mo.m3u8_id = "hls";
            mo.fatal = false;
            for (auto& f : ctx.m3u8_formats(format_url, *video_id, mo)) {
                if (lang && !f.find("language"))
                    f.set("language", Value(*lang));
                formats.push_back(f);
            }
        }
        // DASH intentionally skipped, matching upstream dead code.
    };
    auto options_src = rx_opt(
        {R"RE((?:TDIPlayerOptions|playerOptions)\s*=\s*({.+?});\s*\]\])RE"},
        playerpage, "player options");
    Value options = Value::object({});
    if (options_src) {
        auto parsed = parse_json_ie(
            *options_src, *video_id,
            [](const std::string& s) { return js_to_json(s); }, false);
        if (parsed) options = *parsed;
    }
    const Value* tracks = jget(options, "tracks");
    if (tracks && tracks->is_object())
        for (auto& kv : tracks->as_object()) {
            if (!kv.second.is_array()) continue;
            std::string key = kv.first;
            std::transform(key.begin(), key.end(), key.begin(),
                           [](unsigned char c) { return std::tolower(c); });
            for (const auto& track : kv.second.as_array())
                if (auto src = jstr(track, "src"))
                    extract_formats(*src, key, jstr(track, "lang"));
        }
    if (formats.empty())
        for (const auto& src :
             find_all(R"RE(src["']\s*:\s*["'](.+?)["'])RE", playerpage))
            extract_formats(src);
    if (formats.empty() &&
        playerpage.find(">GEO_IP_NOT_ALLOWED<") != std::string::npos)
        throw ExtractorError("Geo restricted (CZ)");
    Value out = Value::object({});
    out.set("id", Value(*video_id));
    out.set("title", str_or_null(title));
    out.set("thumbnail", str_or_null(og_search_thumbnail(webpage, o)));
    out.set("formats", formats_value(formats));
    out.set("description", str_or_null(og_search_description(webpage, o)));
    return out;
IE_END

}  // namespace

void register_group62_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<GlomexIE>());
    out.push_back(std::make_shared<GlomexEmbedIE>());
    out.push_back(std::make_shared<DaumIE>());
    out.push_back(std::make_shared<DaumClipIE>());
    out.push_back(std::make_shared<DaumPlaylistIE>());
    out.push_back(std::make_shared<DaumUserIE>());
    out.push_back(std::make_shared<SRGSSRIE>());
    out.push_back(std::make_shared<SRGSSRPlayIE>());
    out.push_back(std::make_shared<IviIE>());
    out.push_back(std::make_shared<IviCompilationIE>());
    out.push_back(std::make_shared<IPrimaCNNIE>());
    out.push_back(std::make_shared<IPrimaIE>());
}

}  // namespace ytdlp
