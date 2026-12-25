// Site extractors, group 50. See extractors_group50.hpp.
#include "extractors_group50.hpp"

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

// ---- egghead.py ----
IE_CLASS(EggheadCourseIE, "EggheadCourse",
         R"RE(https?://(?:app\.)?egghead\.io/(?:course|playlist)s/(?P<id>[^/?#&]+))RE")
    std::string playlist_id = *match_id(url);
    std::string series_path = "series/" + playlist_id;
    auto lessons = ctx.json("https://app.egghead.io/api/v1/" + series_path + "/lessons",
                            playlist_id);
    if (!lessons) throw ExtractorError("Unable to download JSON metadata");
    Value::Array entries;
    if (lessons->is_array()) {
        for (const auto& lesson : lessons->as_array()) {
            auto lesson_url = turl(lesson, "http_url");
            if (!lesson_url) continue;
            entries.push_back(url_result(*lesson_url, std::string("EggheadLesson"),
                                         jstr_or_num(lesson, "id")));
        }
    }
    auto course = ctx.json("https://app.egghead.io/api/v1/" + series_path, playlist_id,
                           false);
    std::optional<std::string> course_id;
    std::optional<std::string> title;
    std::optional<std::string> description;
    if (course) {
        course_id = jstr_or_num(*course, "id");
        title = jstr(*course, "title");
        description = jstr(*course, "description");
    }
    return playlist_result(Value(entries), course_id.value_or(playlist_id), title,
                           description);
IE_END

IE_CLASS(EggheadLessonIE, "EggheadLesson",
         R"RE(https?://(?:app\.)?egghead\.io/(?:api/v1/)?lessons/(?P<id>[^/?#&]+))RE")
    std::string display_id = *match_id(url);
    auto lesson = ctx.json("https://app.egghead.io/api/v1/lessons/" + display_id,
                           display_id);
    if (!lesson) throw ExtractorError("Unable to download JSON metadata");
    std::string lesson_id = jstr_or_num(*lesson, "id").value_or(display_id);
    Value::Array formats;
    if (const Value* media_urls = jget(*lesson, "media_urls");
        media_urls && media_urls->is_object()) {
        for (const auto& [key, format_url_v] : media_urls->as_object()) {
            if (!format_url_v.is_string()) continue;
            auto format_url = url_or_none(format_url_v.as_string());
            if (!format_url) continue;
            auto ext = determine_ext(*format_url, std::nullopt);
            if (ext && *ext == "m3u8") {
                M3u8Opts o;
                o.ext = "mp4";
                o.m3u8_id = "hls";
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*format_url, lesson_id, o))
                    formats.push_back(f);
            } else if (ext && *ext == "mpd") {
                ManifestOpts o;
                o.mpd_id = "dash";
                o.fatal = false;
                for (auto& f : ctx.mpd_formats(*format_url, lesson_id, o))
                    formats.push_back(f);
            } else {
                Value format = Value::object({});
                format.set("url", Value(*format_url));
                formats.push_back(format);
            }
        }
    }
    Value out = Value::object({});
    out.set("id", Value(lesson_id));
    out.set("display_id", Value(display_id));
    out.set("title", str_or_null(jstr(*lesson, "title")));
    out.set("description", str_or_null(jstr(*lesson, "summary")));
    out.set("thumbnail", str_or_null(jstr(*lesson, "thumb_nail")));
    if (auto published = jstr(*lesson, "published_at"))
        out.set("timestamp", ll_or_null(unified_timestamp(*published)));
    const Value* duration = jget(*lesson, "duration");
    out.set("duration", duration ? ll_or_null(int_or_none(*duration)) : Value());
    const Value* plays = jget(*lesson, "plays_count");
    out.set("view_count", plays ? ll_or_null(int_or_none(*plays)) : Value());
    if (const Value* tags = jget(*lesson, "tag_list")) out.set("tags", *tags);
    const Value* series = jget(*lesson, "series");
    out.set("series", series ? str_or_null(jstr(*series, "title")) : Value());
    out.set("formats", Value(formats));
    return out;
IE_END

// ---- showroomlive.py ----
IE_CLASS(ShowRoomLiveIE, "ShowRoomLive",
         R"RE(https?://(?:www\.)?showroom-live\.com/r/(?P<id>[\w-]+))RE")
    std::string broadcaster_id = *match_id(url);
    const std::string api_base = "https://www.showroom-live.com/api";
    auto room_status = ctx.json(api_base + "/room/status?room_url_key=" + broadcaster_id,
                                broadcaster_id);
    if (!room_status) throw ExtractorError("Unable to download JSON metadata");
    const Value* started = jget(*room_status, "started_at");
    auto start_timestamp = started ? int_or_none(*started) : std::nullopt;
    const Value* is_live_v = jget(*room_status, "is_live");
    bool is_live = is_live_v && is_live_v->truthy();
    if (!is_live) {
        if (start_timestamp)
            throw ExtractorError("Next livestream is scheduled to start at " +
                                 std::to_string(*start_timestamp));
        throw ExtractorError("User is not live");
    }
    std::string room_id = jstr_or_num(*room_status, "room_id").value_or("");
    auto room_profile = ctx.json(api_base + "/room/profile?room_id=" + room_id,
                                 broadcaster_id);
    if (!room_profile) throw ExtractorError("Unable to download JSON metadata");
    std::optional<std::string> room_name;
    for (const char* key : {"room_name", "main_name"}) {
        if (auto name = jstr(*room_profile, key)) {
            room_name = clean_html(*name);
            if (room_name && !room_name->empty()) break;
        }
    }
    auto streaming = ctx.json(api_base + "/live/streaming_url?room_id=" + room_id,
                              broadcaster_id);
    if (!streaming) throw ExtractorError("Unable to download JSON metadata");
    std::optional<std::string> m3u8_url;
    if (const Value* list = jget(*streaming, "streaming_url_list");
        list && list->is_array()) {
        for (const auto& entry : list->as_array()) {
            if (jstr(entry, "type").value_or("") == "hls_all") {
                m3u8_url = turl(entry, "url");
                break;
            }
        }
    }
    if (!m3u8_url) throw ExtractorError("Unable to extract m3u8 URL");
    M3u8Opts o;
    o.ext = "mp4";
    auto formats = ctx.m3u8_formats(*m3u8_url, broadcaster_id, o);
    Value out = Value::object({});
    out.set("title", str_or_null(room_name));
    out.set("channel", str_or_null(room_name));
    out.set("channel_id", Value(broadcaster_id));
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    out.set("is_live", Value(is_live));
    out.set("release_timestamp", ll_or_null(start_timestamp));
    out.set("id", str_or_null(jstr_or_num(*room_profile, "live_id")));
    const Value* followers = jget(*room_profile, "follower_num");
    out.set("channel_follower_count",
            followers ? ll_or_null(int_or_none(*followers)) : Value());
    const Value* official = jget(*room_profile, "is_official");
    out.set("channel_is_verified", Value(official && official->truthy()));
    if (auto description = jstr(*room_profile, "description"))
        out.set("description", str_or_null(clean_html(*description)));
    if (auto genre = jstr(*room_profile, "genre_name")) {
        if (auto cleaned = clean_html(*genre); cleaned && !cleaned->empty())
            out.set("genres", Value(Value::Array{Value(*cleaned)}));
    }
    Value::Array tags;
    if (const Value* live_tags = jget(*room_profile, "live_tags");
        live_tags && live_tags->is_array()) {
        for (const auto& tag : live_tags->as_array()) {
            if (auto name = jstr(tag, "name")) {
                if (auto cleaned = clean_html(*name); cleaned && !cleaned->empty())
                    tags.push_back(Value(*cleaned));
            }
        }
    }
    out.set("tags", Value(tags));
    std::optional<std::string> thumbnail = turl(*room_profile, "image_square");
    if (!thumbnail) thumbnail = turl(*room_profile, "image");
    out.set("thumbnail", str_or_null(thumbnail));
    const Value* views = jget(*room_profile, "view_num");
    out.set("view_count", views ? ll_or_null(int_or_none(*views)) : Value());
    return out;
IE_END

IE_CLASS(ShowRoomVodIE, "ShowRoomVod",
         R"RE(https?://(?:www\.)?showroom-live\.com/episode/watch\?(?:[^#]+&)?id=(?P<id>\w+))RE")
    std::string episode_id = *match_id(url);
    auto webpage = ctx.webpage(url, episode_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value episode_data = Value::object({});
    if (auto element = get_element_html_by_id("episode-data", *webpage)) {
        Value attrs = extract_attributes(*element);
        std::string data = attrs.get_string("data-episode", "");
        if (!data.empty()) {
            auto parsed = parse_json_ie(unescape_html(data), episode_id, nullptr,
                                        false, "", true);
            if (parsed && parsed->is_object()) episode_data = *parsed;
        }
    }
    auto streaming = ctx.json(
        "https://www.showroom-live.com/api/episode/streaming_url?episode_id=" +
            episode_id,
        episode_id);
    if (!streaming) throw ExtractorError("Unable to download JSON metadata");
    std::optional<std::string> m3u8_url;
    if (const Value* list = jget(*streaming, "streaming_url_list")) {
        const Value* hls_all = jget(*list, "hls_all");
        if (hls_all) m3u8_url = turl(*hls_all, "hls_all");
    }
    if (!m3u8_url) throw ExtractorError("Unable to extract m3u8 URL");
    M3u8Opts o;
    o.ext = "mp4";
    auto formats = ctx.m3u8_formats(*m3u8_url, episode_id, o);
    Value out = Value::object({});
    out.set("id", Value(episode_id));
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    out.set("thumbnail", str_or_null(turl(*streaming, "thumbnail_url")));
    if (auto title = jstr(episode_data, "title"))
        out.set("title", str_or_null(clean_html(*title)));
    if (auto description = jstr(episode_data, "description"))
        out.set("description", str_or_null(clean_html(*description)));
    const Value* duration = jget(episode_data, "video_time");
    out.set("duration", duration ? ll_or_null(int_or_none(*duration)) : Value());
    const Value* timestamp = jget(episode_data, "display_started_at");
    out.set("timestamp", timestamp ? ll_or_null(int_or_none(*timestamp)) : Value());
    const Value* series = jget(episode_data, "series");
    if (series) {
        if (auto name = jstr(*series, "name"))
            out.set("series", str_or_null(clean_html(*name)));
        out.set("series_id", str_or_null(jstr_or_num(*series, "id")));
    }
    return out;
IE_END

// ---- itprotv.py ----
// Deviation: Authorization header cannot be sent via fetcher.
Value itprotv_call_api(ExtractContext& ctx, const std::string& ep,
                       const std::string& item_id, const std::string& webpage) {
    auto jwt = rx_opt(ctx, {R"RE(\{"passedToken":"([\w-]+\.[\w-]+\.[\w-]+)",)RE"},
                      webpage, "jwt");
    if (!jwt) throw ExtractorError("Unable to extract jwt");
    std::string path = ep == "course"
                           ? "course?url=" + item_id +
                                 "&brand=00002560-0000-3fa9-0000-1d61000035f3"
                           : "brand/00002560-0000-3fa9-0000-1d61000035f3/episode?url=" +
                                 item_id;
    auto response = ctx.json(
        "https://api.itpro.tv/api/urza/v3/consumer-web/" + path, item_id);
    if (!response) throw ExtractorError("Unable to download JSON metadata");
    const Value* data = jget(*response, ep);
    if (!data) throw ExtractorError("Unable to extract " + ep + " data");
    return *data;
}
void itprotv_check_logged_in(const std::string& webpage) {
    static const std::regex member_re(R"RE(^\{\s*member\s*:\s*null)RE");
    if (std::regex_search(webpage, member_re))
        throw ExtractorError("Login required");
}

IE_CLASS(ITProTVIE, "ITProTV",
         R"RE(https?://app\.itpro\.tv/course/(?P<course>[\w-]+)/(?P<id>[\w-]+))RE")
    auto groups = match_valid_url(url).first;
    std::string episode_id = groups["id"];
    std::string course_name = groups["course"];
    auto webpage = ctx.webpage(url, episode_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    itprotv_check_logged_in(*webpage);
    Value course = itprotv_call_api(ctx, "course", course_name, *webpage);
    Value episode = itprotv_call_api(ctx, "episode", episode_id, *webpage);
    std::optional<long long> chapter_number;
    Value chapter = Value::object({});
    if (const Value* topics = jget(course, "topics"); topics && topics->is_array()) {
        int index = 0;
        for (const auto& topic : topics->as_array()) {
            ++index;
            auto topic_id = jstr_or_num(topic, "id");
            auto episode_topic = jstr_or_num(episode, "topic");
            if (topic_id && episode_topic && *topic_id == *episode_topic) {
                chapter_number = index;
                chapter = topic;
                break;
            }
        }
    }
    Value::Array formats;
    for (int height : {320, 480, 720, 1080}) {
        std::string key = "jwVideo" + std::to_string(height) + "Embed";
        if (auto format_url = jstr(episode, key)) {
            Value format = Value::object({});
            format.set("url", Value(*format_url));
            format.set("height", Value(height));
            formats.push_back(format);
        }
    }
    Value out = Value::object({});
    out.set("id", Value(episode_id));
    out.set("title", str_or_null(jstr(episode, "title")));
    out.set("description", str_or_null(jstr(episode, "description")));
    out.set("thumbnail", str_or_null(jstr(episode, "thumbnail")));
    out.set("formats", Value(formats));
    const Value* length = jget(episode, "length");
    out.set("duration", length ? ll_or_null(int_or_none(*length)) : Value());
    out.set("series", str_or_null(jstr(course, "name")));
    out.set("series_id", str_or_null(jstr(course, "url")));
    out.set("chapter", str_or_null(jstr(chapter, "title")));
    out.set("chapter_number", ll_or_null(chapter_number));
    out.set("chapter_id", str_or_null(jstr_or_num(chapter, "id")));
    if (auto caption = jstr(episode, "enCaptionData")) {
        Value entry = Value::object({});
        entry.set("ext", Value("vtt"));
        entry.set("data", Value(*caption));
        Value subtitles = Value::object({});
        subtitles.set("en", Value(Value::Array{entry}));
        out.set("subtitles", subtitles);
    }
    return out;
IE_END

IE_CLASS(ITProTVCourseIE, "ITProTVCourse",
         R"RE(https?://app\.itpro\.tv/course/(?P<id>[\w-]+)/?(?:$|[#?]))RE")
    std::string course_id = *match_id(url);
    auto webpage = ctx.webpage(url, course_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    itprotv_check_logged_in(*webpage);
    Value course = itprotv_call_api(ctx, "course", course_id, *webpage);
    Value::Array entries;
    if (const Value* episodes = jget(course, "episodes");
        episodes && episodes->is_array()) {
        for (const auto& episode : episodes->as_array()) {
            auto episode_url = jstr(episode, "url");
            if (!episode_url) continue;
            Value entry = url_result(urljoin(url, course_id + "/" + *episode_url)
                                         .value_or(*episode_url),
                                     std::string("ITProTV"), episode_url,
                                     jstr(episode, "title"), true);
            entries.push_back(entry);
        }
    }
    return playlist_result(Value(entries), course_id, jstr(course, "name"),
                           jstr(course, "description"));
IE_END

// ---- freetv.py ----
// Deviation: POST data sent as query string (fetcher has no POST body).
Value freetv_api(ExtractContext& ctx, const std::string& content_id,
                 const std::string& query) {
    auto response = ctx.json(
        "https://www.freetv.com/wordpress/wp-admin/admin-ajax.php?" + query,
        content_id);
    if (!response) throw ExtractorError("Unable to download JSON metadata");
    const Value* data = jget(*response, "data");
    if (!data) throw ExtractorError("Unable to extract API data");
    return *data;
}

IE_CLASS(FreeTvMoviesIE, "FreeTvMovies",
         R"RE(https?://(?:www\.)?freetv\.com/peliculas/(?P<id>[^/]+))RE")
    std::string display_id = *match_id(url);
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string content_id = rx_fatal(
        ctx,
        {R"RE(class=["'][^>]+postid-(?P<video_id>\d+))RE",
         R"RE(<link[^>]+freetv\.com/\?p=(?P<video_id>\d+))RE",
         R"RE(<div[^>]+data-params=["'][^>]+post_id=(?P<video_id>\d+))RE"},
        *webpage, "video id", "video_id");
    Value api_response = freetv_api(
        ctx, content_id, "action=olyott_video_play&contentID=" + content_id);
    const Value* display_meta = jget(api_response, "displayMeta");
    if (!display_meta) throw ExtractorError("Unable to extract displayMeta");
    std::string video_id = jstr_or_num(*display_meta, "contentID").value_or(content_id);
    std::string video_url = jstr(*display_meta, "streamURLVideo").value_or("");
    M3u8Opts o;
    o.ext = "mp4";
    auto [formats, subtitles] = ctx.m3u8_formats_and_subtitles(video_url, video_id, o);
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(*display_meta, "title")));
    out.set("description", str_or_null(jstr(*display_meta, "desc")));
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    out.set("subtitles", subtitles);
    return out;
IE_END

IE_CLASS(FreeTvIE, "FreeTv", R"RE(https?://(?:www\.)?freetv\.com/series/(?P<id>[^/]+))RE")
    std::string display_id = *match_id(url);
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto title = rx_opt(ctx, {R"RE(<h1[^>]+class=["']synopis[^>]>(?P<title>[^<]+))RE"},
                        *webpage, "title", "title");
    auto description = rx_opt(
        ctx, {R"RE(<div[^>]+class=["']+synopis content[^>]><p>(?P<description>[^<]+))RE"},
        *webpage, "description", "description");
    Value::Array entries;
    static const std::regex option_re(R"RE(<option[^>]+value=["'](\d+)["'])RE");
    auto begin = std::sregex_iterator(webpage->begin(), webpage->end(), option_re);
    for (auto it = begin; it != std::sregex_iterator(); ++it) {
        std::string season_id = (*it)[1].str();
        Value season_data = freetv_api(
            ctx, season_id,
            "contentID=" + season_id +
                "&action=olyott_get_dynamic_series_content&type=list&perPage=1000");
        const Value* episodes = jget(season_data, "1");
        if (!episodes || !episodes->is_array()) continue;
        for (const auto& episode : episodes->as_array()) {
            std::string video_id =
                jstr_or_num(episode, "contentID").value_or("");
            std::string stream_url = jstr(episode, "streamURL").value_or("");
            M3u8Opts o;
            o.ext = "mp4";
            auto [formats, subtitles] =
                ctx.m3u8_formats_and_subtitles(stream_url, video_id, o);
            Value entry = Value::object({});
            entry.set("id", Value(video_id));
            entry.set("title", str_or_null(jstr(episode, "fullTitle")));
            entry.set("description", str_or_null(jstr(episode, "description")));
            entry.set("formats", Value(Value::Array(formats.begin(), formats.end())));
            entry.set("subtitles", subtitles);
            entry.set("thumbnail", str_or_null(jstr(episode, "thumbnail")));
            entry.set("series", str_or_null(title));
            const Value* content_meta = jget(episode, "contentMeta");
            const Value* display_meta =
                content_meta ? jget(*content_meta, "displayMeta") : nullptr;
            if (display_meta) {
                entry.set("series_id",
                          str_or_null(jstr_or_num(*display_meta, "seriesID")));
                entry.set("season_id",
                          str_or_null(jstr_or_num(*display_meta, "seasonID")));
                const Value* season_num = jget(*display_meta, "seasonNum");
                entry.set("season_number",
                          season_num ? ll_or_null(int_or_none(*season_num)) : Value());
                const Value* episode_num = jget(*display_meta, "episodeNum");
                entry.set("episode_number",
                          episode_num ? ll_or_null(int_or_none(*episode_num)) : Value());
            }
            entries.push_back(entry);
        }
    }
    return playlist_result(Value(entries), display_id, title, description);
IE_END

// ---- cineverse.py ----
IE_CLASS(CineverseIE, "Cineverse",
         R"RE(https?://www\.(?P<host>cineverse\.com|asiancrush\.com|dovechannel\.com|screambox\.com|midnightpulp\.com|fandor\.com|retrocrush\.tv)/watch/(?P<id>[A-Z0-9]+))RE")
    std::string video_id = *match_id(url);
    auto html = ctx.webpage(url, video_id);
    if (!html) throw ExtractorError("Unable to download webpage");
    Value next_data = search_nextjs_data(*html, video_id);
    const Value* props = jget(next_data, "props");
    const Value* page_props = props ? jget(*props, "pageProps") : nullptr;
    const Value* idetails = page_props ? jget(*page_props, "idetails") : nullptr;
    if (!idetails) throw ExtractorError("Unable to extract idetails");
    const Value* err_code = jget(*idetails, "err_code");
    auto err_value = err_code ? int_or_none(*err_code) : std::nullopt;
    if (err_value && *err_value == 1002) throw ExtractorError("Login required");
    if (err_value && *err_value == 1200)
        throw ExtractorError(
            "This video is not available from your location due to geo restriction. "
            "You may be able to bypass it by using the /details/ page instead of the "
            "/watch/ page");
    Value subtitles = Value::object({});
    std::optional<std::string> cc_url = turl(*idetails, "cc_url_vtt");
    if (!cc_url) cc_url = turl(*idetails, "subtitle_url");
    if (cc_url) {
        Value entry = Value::object({});
        entry.set("url", Value(*cc_url));
        subtitles.set("en", Value(Value::Array{entry}));
    }
    auto formats = ctx.m3u8_formats(jstr(*idetails, "url").value_or(""), video_id);
    const Value* details = jget(*idetails, "details");
    Value out = Value::object({});
    out.set("subtitles", subtitles);
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    out.set("title", str_or_null(jstr(*idetails, "title")));
    out.set("id", details ? str_or_null(jstr_or_num(*details, "item_id")) : Value());
    out.set("description",
            details ? str_or_null(jstr(*details, "description")) : Value());
    const Value* duration = jget(*idetails, "duration");
    out.set("duration", duration ? ll_or_null(int_or_none(*duration, 1000)) : Value());
    if (details) {
        if (auto cast = jstr(*details, "cast")) {
            Value::Array cast_list;
            size_t pos = 0;
            while (pos <= cast->size()) {
                size_t comma = cast->find(", ", pos);
                cast_list.push_back(Value(cast->substr(
                    pos, comma == std::string::npos ? std::string::npos : comma - pos)));
                if (comma == std::string::npos) break;
                pos = comma + 2;
            }
            out.set("cast", Value(cast_list));
        }
        const Value* updated_by = jget(*details, "updated_by");
        if (updated_by && updated_by->is_array() && !updated_by->as_array().empty()) {
            const Value* update_time = jget(updated_by->as_array()[0], "update_time");
            const Value* time = update_time ? jget(*update_time, "time") : nullptr;
            out.set("modified_timestamp",
                    time ? ll_or_null(int_or_none(*time)) : Value());
        }
        const Value* season = jget(*details, "season");
        out.set("season_number", season ? ll_or_null(int_or_none(*season)) : Value());
        const Value* episode = jget(*details, "episode");
        out.set("episode_number", episode ? ll_or_null(int_or_none(*episode)) : Value());
        const Value* rating = jget(*details, "rating_code");
        if (rating) {
            auto age = parse_age_limit(*rating);
            out.set("age_limit", age ? Value(*age) : Value());
        }
        const Value* series_details = jget(*details, "series_details");
        out.set("series",
                series_details ? str_or_null(jstr(*series_details, "title")) : Value());
    }
    return out;
IE_END

IE_CLASS(CineverseDetailsIE, "CineverseDetails",
         R"RE(https?://www\.(?P<host>cineverse\.com|asiancrush\.com|dovechannel\.com|screambox\.com|midnightpulp\.com|fandor\.com|retrocrush\.tv)/details/(?P<id>[A-Z0-9]+))RE")
    auto groups = match_valid_url(url).first;
    std::string host = groups["host"];
    std::string series_id = groups["id"];
    auto html = ctx.webpage(url, series_id);
    if (!html) throw ExtractorError("Unable to download webpage");
    Value next_data = search_nextjs_data(*html, series_id);
    const Value* props = jget(next_data, "props");
    const Value* page_props = props ? jget(*props, "pageProps") : nullptr;
    if (!page_props) throw ExtractorError("Unable to extract pageProps");
    const Value* item_details = jget(*page_props, "itemDetailsData");
    std::vector<std::string> geo_countries;
    if (item_details) {
        if (auto geo = jstr(*item_details, "geo_country")) {
            size_t pos = 0;
            while (pos <= geo->size()) {
                size_t comma = geo->find(", ", pos);
                geo_countries.push_back(geo->substr(
                    pos, comma == std::string::npos ? std::string::npos : comma - pos));
                if (comma == std::string::npos) break;
                pos = comma + 2;
            }
        }
    }
    bool geoblocked = item_details &&
                      jstr(*item_details, "playback_err_msg").value_or("") ==
                          "This title is not available in your location.";
    auto item_result = [&](const Value& item) {
        std::string item_url = "https://www." + host + "/watch/" +
                               jstr_or_num(item, "item_id").value_or("") + "/" +
                               jstr(item, "title").value_or("");
        if (geoblocked) {
            Value::Array countries;
            for (const auto& c : geo_countries) countries.push_back(Value(c));
            item_url = smuggle_url(
                item_url, Value::object({{"geo_countries", Value(countries)}}));
        }
        return url_result(item_url, std::string("Cineverse"));
    };
    Value::Array entries;
    if (const Value* seasons = jget(*page_props, "seasonEpisodes");
        seasons && seasons->is_array()) {
        for (const auto& season : seasons->as_array()) {
            const Value* episodes = jget(season, "episodes");
            if (!episodes || !episodes->is_array()) continue;
            for (const auto& episode : episodes->as_array()) {
                if (!jstr_or_num(episode, "item_id") || !jstr(episode, "title"))
                    continue;
                entries.push_back(item_result(episode));
            }
        }
    }
    if (!entries.empty()) {
        return playlist_result(
            Value(entries), series_id,
            item_details ? jstr(*item_details, "title") : std::nullopt);
    }
    if (!item_details) throw ExtractorError("Unable to extract itemDetailsData");
    return item_result(*item_details);
IE_END

}  // namespace

void register_group50_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<EggheadCourseIE>());
    out.push_back(std::make_shared<EggheadLessonIE>());
    out.push_back(std::make_shared<ShowRoomLiveIE>());
    out.push_back(std::make_shared<ShowRoomVodIE>());
    out.push_back(std::make_shared<ITProTVIE>());
    out.push_back(std::make_shared<ITProTVCourseIE>());
    out.push_back(std::make_shared<FreeTvMoviesIE>());
    out.push_back(std::make_shared<FreeTvIE>());
    out.push_back(std::make_shared<CineverseIE>());
    out.push_back(std::make_shared<CineverseDetailsIE>());
}

}  // namespace ytdlp
