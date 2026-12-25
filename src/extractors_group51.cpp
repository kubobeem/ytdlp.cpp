// Site extractors, group 51. See extractors_group51.hpp.
#include "extractors_group51.hpp"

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

// ---- cybrary.py ----
// Deviation: login/token not ported; Authorization header cannot be sent.
Value cybrary_call_api(ExtractContext& ctx, const std::string& endpoint,
                       const std::string& item_id) {
    std::string url;
    if (endpoint == "course")
        url = "https://app.cybrary.it/courses/api/catalog/browse/course/" + item_id;
    else if (endpoint == "course_enrollment")
        url = "https://app.cybrary.it/courses/api/catalog/" + item_id + "/enrollment";
    else if (endpoint == "enrollment")
        url = "https://app.cybrary.it/courses/api/enrollment/" + item_id;
    else if (endpoint == "launch")
        url = "https://app.cybrary.it/courses/api/catalog/" + item_id + "/launch";
    auto response = ctx.json(url, item_id);
    if (!response) throw ExtractorError("Unable to download JSON metadata");
    return *response;
}
std::optional<std::string> cybrary_vimeo_id(ExtractContext& ctx,
                                            const std::string& activity_id) {
    Value launch = cybrary_call_api(ctx, "launch", activity_id);
    if (auto launch_url = jstr(launch, "url")) {
        return rx_opt(ctx,
                      {R"RE(https?://player\.vimeo\.com/video/(?P<vimeo_id>[0-9]+))RE"},
                      *launch_url, "vimeo_id", "vimeo_id");
    }
    const Value* vendor = jget(launch, "vendor_data");
    const Value* content = vendor ? jget(*vendor, "content") : nullptr;
    if (content && content->is_array()) {
        for (const auto& item : content->as_array()) {
            if (auto video_id = jstr_or_num(item, "videoId")) return video_id;
        }
    }
    return std::nullopt;
}

IE_CLASS(CybraryIE, "Cybrary",
         R"RE(https?://app\.cybrary\.it/immersive/(?P<enrollment>[0-9]+)/activity/(?P<id>[0-9]+))RE")
    auto groups = match_valid_url(url).first;
    std::string activity_id = groups["id"];
    std::string enrollment_id = groups["enrollment"];
    Value enrollment = cybrary_call_api(ctx, "enrollment", enrollment_id);
    const Value* course = jget(enrollment, "content");
    if (!course) throw ExtractorError("Unable to extract course content");
    Value activity = Value::object({});
    Value module = Value::object({});
    bool found_activity = false;
    if (const Value* modules = jget(*course, "learning_modules");
        modules && modules->is_array()) {
        for (const auto& m : modules->as_array()) {
            const Value* activities = jget(m, "activities");
            if (!activities || !activities->is_array()) continue;
            for (const auto& a : activities->as_array()) {
                if (jstr_or_num(a, "id").value_or("") == activity_id) {
                    activity = a;
                    module = m;
                    found_activity = true;
                }
            }
        }
    }
    if (!found_activity) throw ExtractorError("Unable to extract activity");
    std::string type = jstr(activity, "type").value_or("");
    if (type != "Video Activity" && type != "Lesson Activity")
        throw ExtractorError("The activity is not a video");
    auto vimeo_id = cybrary_vimeo_id(ctx, activity_id);
    const Value* description = jget(*course, "content_description");
    Value out = Value::object({});
    out.set("_type", Value("url_transparent"));
    out.set("series",
            description ? str_or_null(jstr(*description, "title")) : Value());
    out.set("series_id",
            description ? str_or_null(jstr_or_num(*description, "id")) : Value());
    out.set("id", str_or_null(vimeo_id));
    out.set("chapter", str_or_null(jstr(module, "title")));
    out.set("chapter_id", str_or_null(jstr_or_num(module, "id")));
    out.set("title", str_or_null(jstr(activity, "title")));
    out.set("url", Value(smuggle_url(
                       "https://player.vimeo.com/video/" + vimeo_id.value_or(""),
                       Value::object({{"referer", Value("https://api.cybrary.it")}}))));
    return out;
IE_END

IE_CLASS(CybraryCourseIE, "CybraryCourse",
         R"RE(https?://app\.cybrary\.it/browse/course/(?P<id>[\w-]+)/?(?:$|[#?]))RE")
    std::string course_id = *match_id(url);
    Value course = cybrary_call_api(ctx, "course", course_id);
    Value enrollment_info =
        cybrary_call_api(ctx, "course_enrollment",
                         jstr_or_num(course, "id").value_or(course_id));
    std::string enrollment_id = jstr_or_num(enrollment_info, "id").value_or("");
    Value::Array entries;
    const Value* content_item = jget(course, "content_item");
    if (content_item) {
        if (const Value* modules = jget(*content_item, "learning_modules");
            modules && modules->is_array()) {
            for (const auto& m : modules->as_array()) {
                const Value* activities = jget(m, "activities");
                if (!activities || !activities->is_array()) continue;
                for (const auto& a : activities->as_array()) {
                    entries.push_back(url_result(
                        "https://app.cybrary.it/immersive/" + enrollment_id +
                        "/activity/" + jstr_or_num(a, "id").value_or("")));
                }
            }
        }
    }
    return playlist_result(
        Value(entries),
        content_item ? jstr_or_num(*content_item, "id") : std::nullopt,
        jstr(course, "title"), jstr(course, "short_description"));
IE_END

// ---- ciscolive.py ----
// Deviation: POST data/headers sent as query string (fetcher limitation).
Value ciscolive_call_api(ExtractContext& ctx, const std::string& ep,
                         const std::string& query) {
    auto response = ctx.json("https://events.rainfocus.com/api/" + ep + "?" + query,
                             ep);
    if (!response) throw ExtractorError("Unable to download JSON metadata");
    return *response;
}
Value ciscolive_parse_item(const Value& item) {
    std::string bc_id;
    if (const Value* videos = jget(item, "videos");
        videos && videos->is_array() && !videos->as_array().empty())
        bc_id = jstr_or_num(videos->as_array()[0], "url").value_or("");
    std::optional<std::string> presenter;
    if (const Value* participants = jget(item, "participants");
        participants && participants->is_array() && !participants->as_array().empty())
        presenter = jstr(participants->as_array()[0], "fullName");
    std::optional<long long> duration;
    std::optional<std::string> location;
    if (const Value* times = jget(item, "times");
        times && times->is_array() && !times->as_array().empty()) {
        const Value* length = jget(times->as_array()[0], "length");
        if (length) {
            auto minutes = int_or_none(*length);
            if (minutes) duration = *minutes * 60;
        }
        location = jstr(times->as_array()[0], "room");
    }
    Value out = Value::object({});
    out.set("_type", Value("url_transparent"));
    out.set("url", Value("http://players.brightcove.net/5647924234001/"
                         "SyK2FdqjM_default/index.html?videoId=" +
                         bc_id));
    out.set("ie_key", Value("BrightcoveNew"));
    out.set("title", str_or_null(jstr(item, "title")));
    if (auto abstract = jstr(item, "abstract"))
        out.set("description", str_or_null(clean_html(*abstract)));
    out.set("duration", ll_or_null(duration));
    out.set("creator", str_or_null(presenter));
    out.set("location", str_or_null(location));
    out.set("series", str_or_null(jstr(item, "eventName")));
    return out;
}

IE_CLASS(CiscoLiveSessionIE, "CiscoLiveSession",
         R"RE(https?://(?:www\.)?ciscolive(?:\.cisco)?\.com/[^#]*#/session/(?P<id>[^/?&]+))RE")
    std::string rf_id = *match_id(url);
    Value result = ciscolive_call_api(ctx, "session", "id=" + rf_id);
    const Value* items = jget(result, "items");
    if (!items || !items->is_array() || items->as_array().empty())
        throw ExtractorError("Unable to extract session");
    return ciscolive_parse_item(items->as_array()[0]);
IE_END

IE_CLASS(CiscoLiveSearchIE, "CiscoLiveSearch",
         R"RE(https?://(?:www\.)?ciscolive(?:\.cisco)?\.com/(?:global/)?on-demand-library(?:\.html|/))RE")
    // Deviation: suitable() override not ported; session URL pattern is
    // distinct enough that dispatch order handles it.
    auto query_params = parse_qs(url);
    std::string base_query;
    for (const auto& [key, values] : query_params.items) {
        for (const auto& value : values) {
            if (!base_query.empty()) base_query += "&";
            base_query += key + "=" + value;
        }
    }
    if (!base_query.empty()) base_query += "&";
    base_query += "type=session";
    Value::Array entries;
    long long size = 50;
    long long from = 0;
    for (int page = 1; page <= 100; ++page) {
        Value results = ciscolive_call_api(
            ctx, "search",
            base_query + "&size=" + std::to_string(size) +
                "&from=" + std::to_string(from));
        Value section = results;
        if (const Value* section_list = jget(results, "sectionList");
            section_list && section_list->is_array() &&
            !section_list->as_array().empty() &&
            section_list->as_array()[0].is_object())
            section = section_list->as_array()[0];
        const Value* items = jget(section, "items");
        if (!items || !items->is_array() || items->as_array().empty()) break;
        for (const auto& item : items->as_array()) {
            if (!item.is_object()) continue;
            const Value* videos = jget(item, "videos");
            if (!videos || !videos->is_array() || videos->as_array().empty())
                continue;
            auto bc_id = jstr_or_num(videos->as_array()[0], "url");
            if (!bc_id) continue;
            bool numeric = !bc_id->empty() &&
                           bc_id->find_first_not_of("0123456789") ==
                               std::string::npos;
            if (!numeric) continue;
            entries.push_back(ciscolive_parse_item(item));
        }
        const Value* size_v = jget(section, "size");
        if (size_v) {
            if (auto parsed = int_or_none(*size_v)) size = *parsed;
        }
        const Value* total_v = jget(section, "total");
        auto total = total_v ? int_or_none(*total_v) : std::nullopt;
        if (total && from + size > *total) break;
        from += size;
    }
    return playlist_result(Value(entries), std::nullopt,
                           std::string("Search query"));
IE_END

// ---- rte.py ----
Value rte_extract(ExtractContext& ctx, const std::string& url,
                  const std::string& item_id) {
    Value info = Value::object({});
    Value::Array formats;
    const char* endpoints[] = {
        "https://feeds.rasset.ie/rteavgen/player/playlist?type=iptv&format=json&showId=",
        "http://www.rte.ie/rteavgen/getplaylist/?type=web&format=json&id=",
    };
    for (const char* endpoint : endpoints) {
        auto data = ctx.json(std::string(endpoint) + item_id, item_id, false);
        if (!data) continue;
        const Value* shows = jget(*data, "shows");
        if (!shows || !shows->is_array() || shows->as_array().empty()) continue;
        const Value& show = shows->as_array()[0];
        if (info.as_object().empty()) {
            info.set("id", Value(item_id));
            if (auto title = jstr(show, "title"))
                info.set("title", Value(unescape_html(*title)));
            if (auto description = jstr(show, "description"))
                info.set("description", Value(unescape_html(*description)));
            info.set("thumbnail", str_or_null(jstr(show, "thumbnail")));
            const Value* duration = jget(show, "duration");
            info.set("duration",
                     duration ? ll_or_null(int_or_none(*duration, 1000)) : Value());
            if (auto published = jstr(show, "published"))
                info.set("timestamp", ll_or_null(parse_iso8601(*published)));
        }
        const Value* media_group = jget(show, "media:group");
        if (!media_group || !media_group->is_array() ||
            media_group->as_array().empty())
            continue;
        const Value& mg = media_group->as_array()[0];
        if (auto mg_url = jstr(mg, "url")) {
            static const std::regex rtmp_re(
                R"RE(^(rtmpe?://[^/]+)/(.+)/(mp4:.*)$)RE");
            std::smatch m;
            if (std::regex_match(*mg_url, m, rtmp_re)) {
                Value format = Value::object({});
                format.set("url", Value(m[1].str() + "/" + m[2].str()));
                format.set("app", Value(m[2].str()));
                format.set("play_path", Value(m[3].str()));
                format.set("player_url", Value(url));
                format.set("ext", Value("flv"));
                format.set("format_id", Value("rtmp"));
                formats.push_back(format);
            }
        }
        auto hls_server = jstr(mg, "hls_server");
        auto hls_url = jstr(mg, "hls_url");
        if (hls_server && hls_url) {
            M3u8Opts o;
            o.ext = "mp4";
            o.entry_protocol = "m3u8_native";
            o.m3u8_id = "hls";
            o.fatal = false;
            for (auto& f : ctx.m3u8_formats(*hls_server + *hls_url, item_id, o))
                formats.push_back(f);
        }
        auto hds_server = jstr(mg, "hds_server");
        auto hds_url = jstr(mg, "hds_url");
        if (hds_server && hds_url) {
            ManifestOpts o;
            o.f4m_id = "hds";
            o.fatal = false;
            for (auto& f : ctx.f4m_formats(*hds_server + *hds_url, item_id, o))
                formats.push_back(f);
        }
        auto rte_server = jstr(mg, "rte:server");
        auto mg_url = jstr(mg, "url");
        if (rte_server && mg_url) {
            if (auto combined = url_or_none(*rte_server + *mg_url)) {
                ManifestOpts o;
                o.f4m_id = "hds";
                o.fatal = false;
                for (auto& f : ctx.f4m_formats(*combined, item_id, o))
                    formats.push_back(f);
            }
        }
    }
    if (info.as_object().empty())
        throw ExtractorError("Unable to download JSON metadata");
    info.set("formats", Value(formats));
    return info;
}

IE_CLASS(RteIE, "Rte",
         R"RE(https?://(?:www\.)?rte\.ie/player/[^/]{2,3}/show/[^/]+/(?P<id>[0-9]+))RE")
    return rte_extract(ctx, url, *match_id(url));
IE_END

IE_CLASS(RteRadioIE, "RteRadio",
         R"RE(https?://(?:www\.)?rte\.ie/radio/utils/radioplayer/rteradioweb\.html#!rii=(?:b?[0-9]*)(?:%3A|:|%5F|_)(?P<id>[0-9]+))RE")
    return rte_extract(ctx, url, *match_id(url));
IE_END

// ---- ondemandkorea.py ----
// Deviation: service-name header cannot be sent; fixed did instead of uuid.
IE_CLASS(OnDemandKoreaIE, "OnDemandKorea",
         R"RE(https?://(?:www\.)?ondemandkorea\.com/(?:en/)?player/vod/[a-z0-9-]+\?(?:[^#]+&)?contentId=(?P<id>\d+))RE")
    std::string video_id = *match_id(url);
    auto data = ctx.json("https://odkmedia.io/odx/api/v3/playback/" + video_id +
                             "/?did=00000000-0000-0000-0000-000000000000",
                         video_id, false);
    const Value* result = data ? jget(*data, "result") : nullptr;
    if (!result || !result->is_object()) {
        std::optional<std::string> message;
        if (data) {
            const Value* messages = jget(*data, "messages");
            const Value* def = messages ? jget(*messages, "__default") : nullptr;
            if (def) message = jstr(*def, "title");
        }
        throw ExtractorError(message.value_or(
            "Got empty response from playback API"));
    }
    Value::Array formats;
    std::vector<std::string> m3u8_urls;
    for (const char* key : {"sources", "manifest"}) {
        const Value* list = jget(*result, key);
        if (!list || !list->is_array()) continue;
        for (const auto& entry : list->as_array()) {
            auto entry_url = turl(entry, "url");
            if (!entry_url) continue;
            auto params = parse_qs(*entry_url);
            const auto* stream_values = params.get("stream_url");
            if (stream_values && !stream_values->empty()) {
                if (auto inner = url_or_none((*stream_values)[0])) {
                    m3u8_urls.push_back(*inner);
                    continue;
                }
            }
            m3u8_urls.push_back(*entry_url);
        }
    }
    static const std::regex quality_re(R"RE(_720(p?)\.m3u8)RE");
    for (const auto& m3u8_url : m3u8_urls) {
        std::string mod_url =
            std::regex_replace(m3u8_url, quality_re, "_1080$1.m3u8");
        if (mod_url != m3u8_url) {
            M3u8Opts o;
            o.fatal = false;
            auto mod_formats = ctx.m3u8_formats(mod_url, video_id, o);
            if (!mod_formats.empty()) {
                for (auto& f : mod_formats) formats.push_back(f);
                continue;
            }
        }
        M3u8Opts o;
        o.fatal = false;
        for (auto& f : ctx.m3u8_formats(m3u8_url, video_id, o))
            formats.push_back(f);
    }
    Value subtitles = Value::object({});
    if (const Value* tracks = jget(*result, "text_tracks");
        tracks && tracks->is_array()) {
        for (const auto& track : tracks->as_array()) {
            if (!turl(track, "url")) continue;
            std::string language = jstr(track, "language").value_or("und");
            Value entry = Value::object({});
            entry.set("url", str_or_null(jstr(track, "url")));
            entry.set("ext", str_or_null(jstr(track, "codec")));
            entry.set("name", str_or_null(jstr(track, "label")));
            Value::Array existing;
            if (const Value* current = subtitles.find(language);
                current && current->is_array())
                existing = current->as_array();
            existing.push_back(entry);
            subtitles.set(language, Value(existing));
        }
    }
    const Value* episode = jget(*result, "episode");
    const Value* program = episode ? jget(*episode, "program") : nullptr;
    std::optional<std::string> program_title =
        program ? jstr(*program, "title") : std::nullopt;
    std::optional<std::string> episode_title =
        episode ? jstr(*episode, "title") : std::nullopt;
    std::string title;
    if (program_title && episode_title)
        title = *program_title + ": " + *episode_title;
    else if (program_title)
        title = *program_title;
    else if (episode_title)
        title = *episode_title;
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(title));
    if (episode) {
        const Value* images = jget(*episode, "images");
        out.set("thumbnail",
                images ? str_or_null(turl(*images, "thumbnail")) : Value());
        if (auto release = jstr(*episode, "release_date")) {
            std::string compact;
            for (char c : *release)
                if (c != '-') compact += c;
            out.set("release_date", str_or_null(unified_strdate(compact)));
        }
    }
    const Value* duration = jget(*result, "duration");
    out.set("duration",
            duration ? ll_or_null(int_or_none(*duration, 1000)) : Value());
    const Value* age_rating = jget(*result, "age_rating");
    if (age_rating) {
        if (auto name = jstr(*age_rating, "name")) {
            std::string cleaned;
            for (char c : *name)
                if (c != 'R') cleaned += c;
            auto age = parse_age_limit(Value(cleaned));
            out.set("age_limit", age ? Value(*age) : Value());
        }
    }
    bool is_series = episode && jstr(*episode, "kind").value_or("") == "series";
    if (is_series && program) {
        out.set("series", str_or_null(jstr(*program, "title")));
        out.set("series_id", str_or_null(jstr_or_num(*program, "id")));
        out.set("episode", str_or_null(jstr(*episode, "title")));
        const Value* number = jget(*episode, "number");
        out.set("episode_number",
                number ? ll_or_null(int_or_none(*number)) : Value());
    }
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    return out;
IE_END

IE_CLASS(OnDemandKoreaProgramIE, "OnDemandKoreaProgram",
         R"RE(https?://(?:www\.)?ondemandkorea\.com/(?:en/)?player/vod/(?P<id>[a-z0-9-]+)(?:$|#))RE")
    std::string display_id = *match_id(url);
    // Deviation: eager paging instead of OnDemandPagedList.
    Value::Array entries;
    for (int page = 1; page <= 100; ++page) {
        auto page_data = ctx.json(
            "https://odkmedia.io/odx/api/v3/program/" + display_id +
                "/episodes/?page=" + std::to_string(page) + "&page_size=100",
            display_id, false);
        const Value* result = page_data ? jget(*page_data, "result") : nullptr;
        const Value* results = result ? jget(*result, "results") : nullptr;
        if (!results || !results->is_array() || results->as_array().empty())
            break;
        for (const auto& episode : results->as_array()) {
            entries.push_back(url_result(
                "https://www.ondemandkorea.com/player/vod/" + display_id +
                    "?contentId=" + jstr_or_num(episode, "id").value_or(""),
                std::string("OnDemandKorea"), std::nullopt,
                jstr(episode, "title")));
        }
        if (results->as_array().size() < 100) break;
    }
    return playlist_result(Value(entries), display_id);
IE_END

// ---- filmon.py ----
IE_CLASS(FilmOnIE, "FilmOn",
         R"RE((?:https?://(?:www\.)?filmon\.com/vod/view/|filmon:)(?P<id>\d+))RE")
    std::string video_id = *match_id(url);
    auto data = ctx.json("https://www.filmon.com/api/vod/movie?id=" + video_id,
                         video_id);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    const Value* response = jget(*data, "response");
    if (!response) throw ExtractorError("Unable to extract response");
    std::string title = jstr(*response, "title").value_or("");
    std::optional<std::string> description;
    if (auto desc = jstr(*response, "description")) {
        std::string trimmed = trim(*desc);
        if (!trimmed.empty()) description = trimmed;
    }
    const Value* type_id = jget(*response, "type_id");
    if (type_id && int_or_none(*type_id).value_or(0) == 1) {
        Value::Array entries;
        if (const Value* episodes = jget(*response, "episodes");
            episodes && episodes->is_array()) {
            for (const auto& episode : episodes->as_array()) {
                std::string episode_id =
                    episode.is_string() ? episode.as_string()
                                        : jstr_or_num(episode, "id").value_or("");
                entries.push_back(url_result("filmon:" + episode_id));
            }
        }
        return playlist_result(Value(entries), video_id, title, description);
    }
    Value::Array formats;
    if (const Value* streams = jget(*response, "streams");
        streams && streams->is_object()) {
        for (const auto& [format_id, stream] : streams->as_object()) {
            auto stream_url = jstr(stream, "url");
            if (!stream_url || stream_url->empty()) continue;
            Value format = Value::object({});
            format.set("format_id", Value(format_id));
            format.set("url", Value(*stream_url));
            format.set("ext", Value("mp4"));
            format.set("quality",
                       Value(qualities_quality({"low", "high"},
                                               jstr(stream, "quality")
                                                   .value_or(""))));
            format.set("protocol", Value("m3u8_native"));
            formats.push_back(format);
        }
    }
    Value::Array thumbnails;
    const Value* poster = jget(*response, "poster");
    if (poster) {
        std::vector<std::pair<std::string, const Value*>> thumbs;
        if (const Value* poster_thumbs = jget(*poster, "thumbs");
            poster_thumbs && poster_thumbs->is_object()) {
            for (const auto& [thumb_id, thumb] : poster_thumbs->as_object())
                thumbs.push_back({thumb_id, &thumb});
        }
        thumbs.push_back({"poster", poster});
        for (const auto& [thumb_id, thumb] : thumbs) {
            auto thumb_url = jstr(*thumb, "url");
            if (!thumb_url || thumb_url->empty()) continue;
            Value thumbnail = Value::object({});
            thumbnail.set("id", Value(thumb_id));
            thumbnail.set("url", Value(*thumb_url));
            const Value* width = jget(*thumb, "width");
            thumbnail.set("width",
                          width ? ll_or_null(int_or_none(*width)) : Value());
            const Value* height = jget(*thumb, "height");
            thumbnail.set("height",
                          height ? ll_or_null(int_or_none(*height)) : Value());
            thumbnails.push_back(thumbnail);
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(title));
    out.set("formats", Value(formats));
    out.set("description", str_or_null(description));
    out.set("thumbnails", Value(thumbnails));
    return out;
IE_END

IE_CLASS(FilmOnChannelIE, "FilmOnChannel",
         R"RE(https?://(?:www\.)?filmon\.com/(?:tv|channel)/(?P<id>[a-z0-9-]+))RE")
    std::string channel_id = *match_id(url);
    auto data = ctx.json("http://www.filmon.com/api-v2/channel/" + channel_id,
                         channel_id);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    const Value* channel_data = jget(*data, "data");
    if (!channel_data) throw ExtractorError("Unable to extract channel data");
    channel_id = jstr_or_num(*channel_data, "id").value_or(channel_id);
    const Value* is_vod = jget(*channel_data, "is_vod");
    const Value* is_vox = jget(*channel_data, "is_vox");
    bool is_live = !(is_vod && is_vod->truthy()) && !(is_vox && is_vox->truthy());
    std::string title = jstr(*channel_data, "title").value_or("");
    Value::Array formats;
    if (const Value* streams = jget(*channel_data, "streams");
        streams && streams->is_array()) {
        for (const auto& stream : streams->as_array()) {
            auto stream_url = jstr(stream, "url");
            if (!stream_url || stream_url->empty()) continue;
            if (!is_live) {
                for (auto& f : ctx.wowza_formats(*stream_url, channel_id,
                                                 "m3u8_native", {"dash", "rtmp"}))
                    formats.push_back(f);
                continue;
            }
            auto quality = jstr(stream, "quality");
            Value format = Value::object({});
            format.set("format_id", str_or_null(quality));
            format.set("url", Value(*stream_url));
            format.set("ext", Value("mp4"));
            format.set("quality",
                       Value(qualities_quality({"low", "high"},
                                               quality.value_or(""))));
            formats.push_back(format);
        }
    }
    Value::Array thumbnails;
    for (const auto& [name, width, height] :
         std::vector<std::tuple<std::string, int, int>>{
             {"logo", 56, 28}, {"big_logo", 106, 106}, {"extra_big_logo", 300, 300}}) {
        Value thumbnail = Value::object({});
        thumbnail.set("id", Value(name));
        thumbnail.set("url", Value("http://static.filmon.com/assets/channels/" +
                                   channel_id + "/" + name + ".png"));
        thumbnail.set("width", Value(width));
        thumbnail.set("height", Value(height));
        thumbnails.push_back(thumbnail);
    }
    Value out = Value::object({});
    out.set("id", Value(channel_id));
    out.set("display_id", str_or_null(jstr(*channel_data, "alias")));
    out.set("title", Value(title));
    out.set("description", str_or_null(jstr(*channel_data, "description")));
    out.set("thumbnails", Value(thumbnails));
    out.set("formats", Value(formats));
    out.set("is_live", Value(is_live));
    return out;
IE_END

}  // namespace

void register_group51_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<CybraryIE>());
    out.push_back(std::make_shared<CybraryCourseIE>());
    out.push_back(std::make_shared<CiscoLiveSessionIE>());
    out.push_back(std::make_shared<CiscoLiveSearchIE>());
    out.push_back(std::make_shared<RteIE>());
    out.push_back(std::make_shared<RteRadioIE>());
    out.push_back(std::make_shared<OnDemandKoreaIE>());
    out.push_back(std::make_shared<OnDemandKoreaProgramIE>());
    out.push_back(std::make_shared<FilmOnIE>());
    out.push_back(std::make_shared<FilmOnChannelIE>());
}

}  // namespace ytdlp
