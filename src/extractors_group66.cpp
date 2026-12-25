// Site extractors, group 66. See extractors_group66.hpp.
#include "extractors_group66.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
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
#include "aes.hpp"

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

// Deviations: FrontendMasters/SonyLIV login omitted (injected fetcher
// assumed authenticated); TarangPlus json-ld reduced to title/description/
// thumbnail; Ted http-bitrate probing omitted.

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
// ---- redbulltv.py ----
// RedBull negative lookahead dropped (std::regex); AP-/rrn: URLs are
// claimed by RedBullTV/RedBullTVRrnContent registered earlier.
// ---- telequebec.py ----
// ---- tarangplus.py ----
IE_CLASS(TarangPlusVideoIE, "tarangplus:video",
         R"RE(https?://(?:www\.)?tarangplus\.in/(?:movies|[^#?/]+/[^#?/]+)/(?P<id>[^#?/]+))RE")
    std::string display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value hidden = hidden_inputs(*webpage);
    std::string iframe_url =
        rx_opt({R"RE(<iframe[^>]+src="([^"]*contenturl=[^"]*)")RE"}, *webpage,
               "iframe URL")
            .value_or("");
    if (iframe_url.empty())
        throw ExtractorError("Unable to extract iframe URL");
    std::string content =
        rx_fatal({R"RE([?&]contenturl=(.+))RE"}, iframe_url, "content");
    auto pipe = content.find('|');
    std::string encrypted_data = content.substr(0, pipe);
    std::string attrs_str =
        pipe == std::string::npos ? "" : content.substr(pipe + 1);
    std::map<std::string, std::string> metadata;
    {
        std::string rest = attrs_str;
        while (!rest.empty()) {
            auto eq = rest.find('=');
            if (eq == std::string::npos) break;
            std::string k = rest.substr(0, eq);
            std::string after = rest.substr(eq + 1);
            // value runs until next |key=
            size_t end = after.size();
            for (size_t i = 0; i + 1 < after.size(); ++i) {
                if (after[i] != '|') continue;
                auto eq2 = after.find('=', i);
                if (eq2 == std::string::npos) break;
                std::string k2 = after.substr(i + 1, eq2 - i - 1);
                if (!k2.empty() &&
                    std::all_of(k2.begin(), k2.end(), [](unsigned char c) {
                        return std::islower(c) || c == '_';
                    })) {
                    end = i;
                    break;
                }
            }
            metadata[k] = after.substr(0, end);
            if (end >= after.size()) break;
            rest = after.substr(end + 1);
        }
    }
    Bytes key = base64_decode_bytes(metadata["key"]);
    Bytes data = base64_decode_bytes(encrypted_data);
    Bytes iv(16, 0);
    Bytes plain = aes_cbc_decrypt_bytes(data, key, iv);
    std::string m3u8_url(plain.begin(), plain.end());
    // unquote + strip padding chars \x0e \x0f
    {
        std::string decoded;
        for (size_t i = 0; i < m3u8_url.size(); ++i) {
            if (m3u8_url[i] == '%' && i + 2 < m3u8_url.size()) {
                decoded += static_cast<char>(
                    std::stoi(m3u8_url.substr(i + 1, 2), nullptr, 16));
                i += 2;
            } else {
                decoded += m3u8_url[i];
            }
        }
        m3u8_url = decoded;
        while (!m3u8_url.empty() &&
               (m3u8_url.back() == '\x0e' || m3u8_url.back() == '\x0f' ||
                m3u8_url.back() == '\0'))
            m3u8_url.pop_back();
    }
    M3u8Opts o;
    auto formats = ctx.m3u8_formats(m3u8_url, display_id, o);
    Value info = Value::object({});
    info.set("id", Value(display_id));
    info.set("display_id", Value(display_id));
    // json-ld reduced (see Deviations)
    Value ld = search_json(
        R"RE(<script[^>]+type="application/ld\+json"[^>]*>)RE", webpage,
        "json-ld", display_id, "", R"({(?s:.+)})", false,
        Value::object({}));
    if (auto t = jstr(ld, "name")) info.set("title", Value(*t));
    if (auto d = jstr(ld, "description"))
        info.set("description", Value(*d));
    if (metadata.count("content_id"))
        info.set("id", Value(metadata["content_id"]));
    if (metadata.count("title"))
        info.set("title", Value(metadata["title"]));
    if (metadata.count("image"))
        info.set("thumbnail", str_or_null(url_or_none(metadata["image"])));
    if (auto cid = jstr(hidden, "content_id")) info.set("id", Value(*cid));
    if (auto mt = jstr(hidden, "media_type"))
        info.set("media_type", Value(*mt));
    if (auto genre = jstr(hidden, "genre")) {
        if (!genre->empty()) {
            Value::Array cats;
            cats.push_back(Value(*genre));
            info.set("categories", Value(cats));
        }
    }
    info.set("formats", formats_value(formats));
    return info;
IE_END

IE_CLASS(TarangPlusEpisodesIE, "tarangplus:episodes",
         R"RE(https?://(?:www\.)?tarangplus\.in/(?P<type>[^#?/]+)/(?P<id>[^#?/]+)/episodes/?(?:$|[?#]))RE")
    auto [named, groups] = match_valid_url(url);
    std::string display_id = named["id"];
    std::string series_url =
        "https://tarangplus.in/" + named["type"] + "/" + display_id;
    auto webpage = ctx.webpage(series_url, display_id);
    std::optional<std::string> title;
    if (webpage) title = jstr(hidden_inputs(*webpage), "title");
    Value::Array entries;
    for (int page = 1;; ++page) {
        auto data = ctx.json(series_url + "/episodes", display_id, page == 1,
                             std::nullopt,
                             {{"page_no", std::to_string(page)}});
        if (!data) break;
        const Value* items = jget(*data, "items");
        if (!items || !items->is_array() || items->as_array().empty())
            break;
        for (auto& item : items->as_array()) {
            if (!item.is_string()) continue;
            std::string s = item.as_string();
            std::vector<std::string> parts;
            std::string rest = s;
            while (true) {
                auto pos = rest.find('$');
                parts.push_back(rest.substr(0, pos));
                if (pos == std::string::npos) break;
                rest = rest.substr(pos + 1);
            }
            if (parts.size() <= 3) continue;
            std::string path = parts[3];
            std::string full = path.rfind("http", 0) == 0
                                   ? path
                                   : "https://tarangplus.in" +
                                         (path.empty() || path[0] == '/'
                                              ? path
                                              : "/" + path);
            entries.push_back(
                url_result(full, std::string("tarangplus:video")));
        }
        if (static_cast<int>(items->as_array().size()) < 20) break;
    }
    return playlist_result(Value(entries), display_id, title);
IE_END

IE_CLASS(TarangPlusPlaylistIE, "tarangplus:playlist",
         R"RE(https?://(?:www\.)?tarangplus\.in/(?P<id>[^#?/]+)/all/?(?:$|[?#]))RE")
    std::string display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value::Array entries;
    for (auto& href : find_all(R"RE(<a[^>]+href="(/[^"]+)")RE", *webpage))
        entries.push_back(url_result("https://tarangplus.in" + href,
                                     std::string("tarangplus:video")));
    std::optional<std::string> title;
    auto el = get_element_by_id("al_title", *webpage);
    if (el) title = clean_html(*el);
    return playlist_result(Value(entries), display_id, title);
IE_END

// ---- frontendmasters.py (login omitted) ----
Value frontendmasters_lesson(const std::vector<std::string>& chapters,
                             const std::string& lesson_id,
                             const Value& lesson) {
    std::string title = jstr(lesson, "title").value_or(lesson_id);
    const Value* index_v = jget(lesson, "index");
    const Value* element_index_v = jget(lesson, "elementIndex");
    std::optional<long long> chapter_number;
    if (index_v && element_index_v) {
        auto index = int_or_none(*index_v);
        auto element_index = int_or_none(*element_index_v);
        if (index && element_index && *index < *element_index)
            chapter_number = *element_index - *index;
    }
    std::optional<std::string> chapter;
    if (chapter_number && *chapter_number >= 1 &&
        *chapter_number - 1 < static_cast<long long>(chapters.size()))
        chapter = chapters[*chapter_number - 1];
    std::optional<double> duration;
    auto timestamp = jstr(lesson, "timestamp");
    if (timestamp) {
        auto start = rx_opt(
            {R"RE((\d{1,2}:\d{1,2}:\d{1,2})\s*-\s*\d{1,2}:\d{1,2}:\d{1,2})RE"},
            *timestamp, "start");
        auto end = rx_opt(
            {R"RE(\d{1,2}:\d{1,2}:\d{1,2}\s*-\s*(\d{1,2}:\d{1,2}:\d{1,2}))RE"},
            *timestamp, "end");
        if (start && end) {
            auto s = parse_duration(*start);
            auto e = parse_duration(*end);
            if (s && e) duration = *e - *s;
        }
    }
    Value extra = Value::object({});
    extra.set("id", Value(lesson_id));
    extra.set("display_id", str_or_null(jstr(lesson, "slug")));
    extra.set("description", str_or_null(jstr(lesson, "description")));
    extra.set("thumbnail", str_or_null(jstr(lesson, "thumbnail")));
    extra.set("duration", duration ? Value(*duration) : Value());
    extra.set("chapter", str_or_null(chapter));
    extra.set("chapter_number", ll_or_null(chapter_number));
    return url_result("frontendmasters:" + lesson_id,
                      std::string("FrontendMasters"), lesson_id, title, true,
                      extra);
}
std::vector<std::string> frontendmasters_chapters(const Value& course) {
    std::vector<std::string> chapters;
    const Value* elements = jget(course, "lessonElements");
    if (elements && elements->is_array())
        for (auto& e : elements->as_array())
            if (e.is_string() && url_or_none(e.as_string()))
                chapters.push_back(e.as_string());
    return chapters;
}
Value frontendmasters_course(ExtractContext& ctx,
                             const std::string& course_name,
                             const std::string& url) {
    auto course = ctx.json("https://api.frontendmasters.com/v1/kabuki/courses/" +
                               course_name,
                           course_name, true, std::nullopt, {},
                           {{"Referer", url}});
    return course.value_or(Value::object({}));
}
IE_CLASS(FrontendMastersIE, "FrontendMasters",
         R"RE((?:frontendmasters:|https?://api\.frontendmasters\.com/v\d+/kabuki/video/)(?P<id>[^/]+))RE")
    std::string lesson_id = match_id(url).value_or("");
    std::string source_url =
        "https://api.frontendmasters.com/v1/kabuki/video/" + lesson_id +
        "/source";
    std::vector<Value> formats;
    for (auto& ext : {"webm", "mp4"})
        for (auto& [quality, width, height] :
             std::vector<std::tuple<std::string, int, int>>{
                 {"low", 480, 360}, {"mid", 1280, 720}, {"high", 1920, 1080}}) {
            auto resp = ctx.json(source_url, lesson_id, false, std::nullopt,
                                 {{"f", ext},
                                  {"r", std::to_string(height)}},
                                 {{"Referer", url}});
            auto format_url = resp ? jstr(*resp, "url") : std::nullopt;
            if (!format_url || format_url->empty()) continue;
            Value f = Value::object({});
            f.set("url", Value(*format_url));
            f.set("ext", Value(ext));
            f.set("format_id", Value(std::string(ext) + "-" + quality));
            f.set("width", Value(static_cast<double>(width)));
            f.set("height", Value(static_cast<double>(height)));
            formats.push_back(f);
        }
    Value sub_entry = Value::object({});
    sub_entry.set("url", Value("https://api.frontendmasters.com/v1/kabuki/"
                               "transcripts/" +
                               lesson_id + ".vtt"));
    Value subtitles = Value::object({});
    subtitles.set("en", Value(Value::Array{sub_entry}));
    Value info = Value::object({});
    info.set("id", Value(lesson_id));
    info.set("title", Value(lesson_id));
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    return info;
IE_END

IE_CLASS(FrontendMastersLessonIE, "FrontendMastersLesson",
         R"RE(https?://(?:www\.)?frontendmasters\.com/courses/(?P<course_name>[^/]+)/(?P<lesson_name>[^/]+))RE")
    auto [named, groups] = match_valid_url(url);
    Value course = frontendmasters_course(ctx, named["course_name"], url);
    const Value* lesson_data = jget(course, "lessonData");
    if (lesson_data && lesson_data->is_object())
        for (auto& kv : lesson_data->as_object())
            if (jstr(kv.second, "slug").value_or("") == named["lesson_name"])
                return frontendmasters_lesson(
                    frontendmasters_chapters(course), kv.first, kv.second);
    throw ExtractorError("Unable to find lesson");
IE_END

IE_CLASS(FrontendMastersCourseIE, "FrontendMastersCourse",
         R"RE(https?://(?:www\.)?frontendmasters\.com/courses/(?P<id>[^/]+))RE")
    std::string course_name = match_id(url).value_or("");
    Value course = frontendmasters_course(ctx, course_name, url);
    auto chapters = frontendmasters_chapters(course);
    std::vector<Value> lessons;
    const Value* lesson_data = jget(course, "lessonData");
    if (lesson_data && lesson_data->is_object())
        for (auto& kv : lesson_data->as_object()) lessons.push_back(kv.second);
    std::sort(lessons.begin(), lessons.end(),
              [](const Value& a, const Value& b) {
                  const Value* ia = jget(a, "index");
                  const Value* ib = jget(b, "index");
                  return (ia ? int_or_none(*ia).value_or(0) : 0) <
                         (ib ? int_or_none(*ib).value_or(0) : 0);
              });
    Value::Array entries;
    for (auto& lesson : lessons) {
        auto lesson_name = jstr(lesson, "slug");
        auto lesson_id = jstr_or_num(lesson, "hash");
        if (!lesson_id || lesson_id->empty())
            lesson_id = jstr_or_num(lesson, "statsId");
        if (!lesson_id || lesson_id->empty() || !lesson_name ||
            lesson_name->empty())
            continue;
        entries.push_back(
            frontendmasters_lesson(chapters, *lesson_id, lesson));
    }
    return playlist_result(Value(entries), course_name,
                           jstr(course, "title"),
                           jstr(course, "description"));
IE_END

// ---- sonyliv.py (login omitted) ----
Value sonyliv_call_api(ExtractContext& ctx, const std::string& version,
                       const std::string& path, const std::string& video_id,
                       const std::map<std::string, std::string>& headers = {},
                       const std::map<std::string, std::string>& query = {}) {
    auto resp = ctx.json("https://apiv2.sonyliv.com/AGL/" + version +
                             "/A/ENG/WEB/" + path,
                         video_id, true, std::nullopt, query, headers);
    const Value* result = resp ? jget(*resp, "resultObj") : nullptr;
    return result ? *result : Value::object({});
}
IE_CLASS(SonyLIVIE, "SonyLIV",
         R"RE((?:sonyliv:|https?://(?:www\.)?sonyliv\.com/(?:s(?:how|port)s/[^/]+|movies|clip|trailer|music-videos)/[^/?#&]+-)(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto token = sonyliv_call_api(ctx, "1.4", "ALL/GETTOKEN", video_id);
    std::map<std::string, std::string> headers;
    if (token.is_string()) headers["security_token"] = token.as_string();
    Value content = sonyliv_call_api(
        ctx, "1.5", "IN/CONTENT/VIDEOURL/VOD/" + video_id, video_id, headers);
    std::string dash_url = jstr(content, "videoURL").value_or("");
    std::map<std::string, std::string> playback_headers{
        {"x-playback-session-id", video_id + "-0"}};
    ManifestOpts mo;
    mo.mpd_id = std::string("dash");
    mo.fatal = false;
    auto formats = ctx.mpd_formats(dash_url, video_id, mo);
    std::string hls_url = dash_url;
    {
        auto pos = hls_url.rfind(".mpd");
        if (pos != std::string::npos) hls_url.replace(pos, 4, ".m3u8");
        pos = hls_url.find("/DASH/");
        if (pos != std::string::npos) hls_url.replace(pos, 6, "/HLS/");
    }
    M3u8Opts o;
    o.ext = std::string("mp4");
    o.m3u8_id = std::string("hls");
    o.fatal = false;
    auto hls_formats = ctx.m3u8_formats(hls_url, video_id, o);
    for (auto& f : hls_formats) formats.push_back(f);
    Value detail = sonyliv_call_api(ctx, "1.6", "IN/DETAIL/" + video_id,
                                   video_id, headers);
    Value metadata = Value::object({});
    const Value* containers = jget(detail, "containers");
    if (containers && containers->is_array() &&
        !containers->as_array().empty()) {
        const Value* md = jget(containers->as_array()[0], "metadata");
        if (md) metadata = *md;
    }
    Value subtitles = Value::object({});
    const Value* subs = jget(content, "subtitle");
    if (subs && subs->is_array())
        for (auto& sub : subs->as_array()) {
            auto sub_url = jstr(sub, "subtitleUrl");
            if (!sub_url || sub_url->empty()) continue;
            std::string lang =
                jstr(sub, "subtitleLanguageName").value_or("ENG");
            Value entry = Value::object({});
            entry.set("url", Value(*sub_url));
            Value::Array list;
            const Value* cur = subtitles.find(lang);
            if (cur && cur->is_array()) list = cur->as_array();
            list.push_back(entry);
            subtitles.set(lang, Value(list));
        }
    auto desc = jstr(metadata, "longDescription");
    if (!desc || desc->empty()) desc = jstr(metadata, "shortDescription");
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", str_or_null(jstr(metadata, "episodeTitle")));
    info.set("formats", formats_value(formats));
    info.set("thumbnail", str_or_null(jstr(content, "posterURL")));
    info.set("description", str_or_null(desc));
    const Value* created = jget(metadata, "creationDate");
    info.set("timestamp",
             created ? ll_or_null(int_or_none(*created, 1000)) : Value());
    const Value* dur = jget(metadata, "duration");
    info.set("duration", dur ? ll_or_null(int_or_none(*dur)) : Value());
    const Value* season = jget(metadata, "season");
    info.set("season_number",
             season ? ll_or_null(int_or_none(*season)) : Value());
    info.set("series", str_or_null(jstr(metadata, "title")));
    const Value* ep = jget(metadata, "episodeNumber");
    info.set("episode_number", ep ? ll_or_null(int_or_none(*ep)) : Value());
    const Value* year = jget(metadata, "year");
    info.set("release_year", year ? ll_or_null(int_or_none(*year)) : Value());
    info.set("subtitles", subtitles);
    return info;
IE_END

IE_CLASS(SonyLIVSeriesIE, "SonyLIVSeries",
         R"RE(https?://(?:www\.)?sonyliv\.com/shows/[^/?#&]+-(?P<id>\d{10})/?(?:$|[?#]))RE")
    std::string show_id = match_id(url).value_or("");
    std::map<std::string, std::string> headers{
        {"Accept", "application/json, text/plain, */*"},
        {"Referer", "https://www.sonyliv.com"}};
    auto token_resp = ctx.json(
        "https://apiv2.sonyliv.com/AGL/1.4/A/ENG/WEB/ALL/GETTOKEN", show_id,
        true, std::nullopt, {}, headers);
    if (token_resp) {
        const Value* result = jget(*token_resp, "resultObj");
        if (result && result->is_string())
            headers["security_token"] = result->as_string();
    }
    auto series_resp = ctx.json(
        "https://apiv2.sonyliv.com/AGL/1.9/R/ENG/WEB/IN/DL/DETAIL/" + show_id,
        show_id, true, std::nullopt,
        {{"kids_safe", "false"}, {"from", "0"}, {"to", "49"}}, headers);
    std::vector<Value> seasons;
    if (series_resp) {
        const Value* result = jget(*series_resp, "resultObj");
        const Value* containers =
            result ? jget(*result, "containers") : nullptr;
        if (containers && containers->is_array() &&
            !containers->as_array().empty()) {
            const Value* inner =
                jget(containers->as_array()[0], "containers");
            if (inner && inner->is_array())
                for (auto& s : inner->as_array()) {
                    const Value* id_v = jget(s, "id");
                    if (id_v && int_or_none(*id_v)) seasons.push_back(s);
                }
        }
    }
    Value::Array entries;
    for (auto& season : seasons) {
        std::string season_id = jstr_or_num(season, "id").value_or("");
        for (long long cursor = 0;; cursor += 100) {
            auto resp = ctx.json(
                "https://apiv2.sonyliv.com/AGL/1.4/R/ENG/WEB/IN/CONTENT/"
                "DETAIL/BUNDLE/" +
                    season_id,
                season_id, true, std::nullopt,
                {{"from", std::to_string(cursor)},
                 {"to", std::to_string(cursor + 99)},
                 {"orderBy", "episodeNumber"},
                 {"sortOrder", "asc"}},
                headers);
            std::vector<Value> episodes;
            if (resp) {
                const Value* result = jget(*resp, "resultObj");
                const Value* containers =
                    result ? jget(*result, "containers") : nullptr;
                if (containers && containers->is_array() &&
                    !containers->as_array().empty()) {
                    const Value* inner =
                        jget(containers->as_array()[0], "containers");
                    if (inner && inner->is_array())
                        for (auto& e : inner->as_array()) {
                            const Value* id_v = jget(e, "id");
                            if (id_v && int_or_none(*id_v))
                                episodes.push_back(e);
                        }
                }
            }
            if (episodes.empty()) break;
            for (auto& episode : episodes) {
                std::string video_id =
                    jstr_or_num(episode, "id").value_or("");
                entries.push_back(url_result("sonyliv:" + video_id,
                                             std::string("SonyLIV"),
                                             video_id));
            }
            if (episodes.size() < 100) break;
        }
    }
    return playlist_result(Value(entries), show_id);
IE_END

// ---- ted.py ----
Value ted_page_props(ExtractContext& ctx, const std::string& url,
                     const std::string& display_id, std::string& webpage_out) {
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    webpage_out = *webpage;
    Value data = search_nextjs_data(*webpage, display_id);
    const Value* props = jget(data, "props");
    const Value* page_props = props ? jget(*props, "pageProps") : nullptr;
    return page_props ? *page_props : Value::object({});
}
Value::Array ted_parse_playlist(const Value& playlist) {
    Value::Array entries;
    const Value* videos = jget(playlist, "videos");
    const Value* nodes = videos ? jget(*videos, "nodes") : nullptr;
    if (nodes && nodes->is_array())
        for (auto& entry : nodes->as_array()) {
            if (jstr(entry, "__typename").value_or("") != "Video") continue;
            auto canonical = jstr(entry, "canonicalUrl");
            if (!canonical || canonical->empty()) continue;
            entries.push_back(
                url_result(*canonical, std::string("TedTalk")));
        }
    return entries;
}
IE_CLASS(TedTalkIE, "TedTalk",
         R"RE(https?://www\.ted\.com/talks(?:/lang/[^/#?]+)?/(?P<id>[\w-]+))RE")
    std::string display_id = match_id(url).value_or("");
    std::string webpage;
    Value props = ted_page_props(ctx, url, display_id, webpage);
    const Value* video_data = jget(props, "videoData");
    Value talk_info = video_data ? *video_data : Value::object({});
    std::string video_id = jstr_or_num(talk_info, "id").value_or("");
    const Value* player_data = jget(talk_info, "videoPlayerData");
    Value player_v = player_data ? *player_data : Value::object({});
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    const Value* resources = jget(player_v, "resources");
    if (resources && resources->is_object())
        for (auto& kv : resources->as_object()) {
            std::string format_id = kv.first;
            if (format_id == "hls") {
                auto stream_url = jstr(kv.second, "stream");
                if (!stream_url || !url_or_none(*stream_url)) continue;
                M3u8Opts o;
                o.ext = std::string("mp4");
                o.m3u8_id = format_id;
                o.fatal = false;
                auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                    *stream_url, video_id, o);
                for (auto& f : fmts) formats.push_back(f);
                subtitles = merge_subs(subtitles, subs);
                continue;
            }
            if (!kv.second.is_array()) continue;
            if (format_id == "h264") {
                for (auto& resource : kv.second.as_array()) {
                    auto file = jstr(resource, "file");
                    if (!file || file->empty()) continue;
                    const Value* br = jget(resource, "bitrate");
                    auto bitrate = br ? int_or_none(*br) : std::nullopt;
                    Value f = Value::object({});
                    f.set("url", Value(*file));
                    f.set("format_id",
                          Value(format_id + "-" +
                                (bitrate ? std::to_string(*bitrate) : "") +
                                "k"));
                    f.set("tbr", ll_or_null(bitrate));
                    formats.push_back(f);
                }
            } else if (format_id == "rtmp") {
                auto streamer = jstr(talk_info, "streamer");
                if (!streamer || streamer->empty()) continue;
                for (auto& resource : kv.second.as_array()) {
                    auto file = jstr(resource, "file");
                    if (!file || file->empty()) continue;
                    Value f = Value::object({});
                    f.set("format_id",
                          Value(format_id + "-" +
                                jstr(resource, "name").value_or("")));
                    f.set("url", Value(*streamer));
                    f.set("play_path", Value(*file));
                    f.set("ext", Value("flv"));
                    const Value* w = jget(resource, "width");
                    f.set("width", w ? ll_or_null(int_or_none(*w)) : Value());
                    const Value* h = jget(resource, "height");
                    f.set("height", h ? ll_or_null(int_or_none(*h)) : Value());
                    const Value* br = jget(resource, "bitrate");
                    f.set("tbr", br ? ll_or_null(int_or_none(*br)) : Value());
                    formats.push_back(f);
                }
            }
        }
    auto audio = jstr(talk_info, "audioDownload");
    if (audio && !audio->empty()) {
        Value f = Value::object({});
        f.set("url", Value(*audio));
        f.set("format_id", Value("audio"));
        f.set("vcodec", Value("none"));
        formats.push_back(f);
    }
    if (formats.empty()) {
        const Value* external = jget(player_v, "external");
        Value external_v = external ? *external : Value::object({});
        std::string service = jstr(external_v, "service").value_or("");
        for (auto& c : service)
            c = std::tolower(static_cast<unsigned char>(c));
        auto ext_url = service == "youtube" ? jstr(external_v, "code")
                                            : std::nullopt;
        if (!ext_url || ext_url->empty()) ext_url = jstr(external_v, "uri");
        return url_result(ext_url.value_or(""));
    }
    auto thumbnail = jstr(player_v, "thumb");
    if (!thumbnail || thumbnail->empty())
        thumbnail = og_opt("image", webpage);
    if (thumbnail) {
        auto q = thumbnail->find('?');
        if (q != std::string::npos) *thumbnail = thumbnail->substr(0, q);
    }
    auto title = jstr(talk_info, "title");
    if (!title || title->empty()) title = og_opt("title", webpage);
    auto description = jstr(talk_info, "description");
    if (!description || description->empty())
        description = og_opt("description", webpage);
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", str_or_null(title));
    info.set("uploader", str_or_null(jstr(talk_info, "presenterDisplayName")));
    info.set("thumbnail", str_or_null(thumbnail));
    info.set("description", str_or_null(description));
    info.set("subtitles", subtitles);
    info.set("formats", formats_value(formats));
    const Value* dur = jget(talk_info, "duration");
    if (dur && !dur->is_null())
        info.set("duration", *dur);
    else {
        auto og_dur = og_opt("video:duration", webpage);
        auto parsed = og_dur ? parse_duration(*og_dur) : std::nullopt;
        info.set("duration", parsed ? Value(*parsed) : Value());
    }
    const Value* viewed = jget(talk_info, "viewedCount");
    info.set("view_count",
             viewed ? ll_or_null(str_to_int(*viewed)) : Value());
    auto published = jstr(talk_info, "publishedAt");
    info.set("upload_date",
             published ? str_or_null(unified_strdate(*published)) : Value());
    auto recorded = jstr(talk_info, "recordedOn");
    info.set("release_date",
             recorded ? str_or_null(unified_strdate(*recorded)) : Value());
    const Value* targeting = jget(player_v, "targeting");
    auto tag = targeting ? jstr(*targeting, "tag") : std::nullopt;
    if (tag) {
        Value::Array tags;
        std::string rest = *tag;
        while (true) {
            auto pos = rest.find(',');
            tags.push_back(Value(rest.substr(0, pos)));
            if (pos == std::string::npos) break;
            rest = rest.substr(pos + 1);
        }
        info.set("tags", Value(tags));
    }
    return info;
IE_END

IE_CLASS(TedSeriesIE, "TedSeries",
         R"RE(https?://www\.ted\.com/series(?:/lang/[^/#?]+)?/(?P<id>[\w-]+)(?:#season_(?P<season>\d+))?)RE")
    auto [named, groups] = match_valid_url(url);
    std::string display_id = named["id"];
    std::string season = named["season"];
    std::string webpage;
    Value info = ted_page_props(ctx, url, display_id, webpage);
    Value::Array entries;
    const Value* seasons = jget(info, "seasons");
    if (seasons && seasons->is_array())
        for (auto& s : seasons->as_array()) {
            auto season_number = jstr_or_num(s, "seasonNumber");
            if (!season.empty() && season_number &&
                *season_number != season)
                continue;
            for (auto& e : ted_parse_playlist(s)) entries.push_back(e);
        }
    const Value* series = jget(info, "series");
    std::optional<std::string> series_id, series_name;
    if (series) {
        series_id = jstr_or_num(*series, "id");
        series_name = jstr(*series, "name");
    }
    if (!series_name || series_name->empty())
        series_name = og_opt("title", webpage);
    std::optional<std::string> playlist_id = series_id;
    if (!season.empty() && series_id)
        playlist_id = *series_id + "_" + season;
    std::optional<std::string> playlist_title = series_name;
    if (!season.empty() && series_name)
        playlist_title = *series_name + " Season " + season;
    Value extra = Value::object({});
    extra.set("series", str_or_null(series_name));
    extra.set("season_number",
              season.empty() ? Value()
                             : ll_or_null(int_or_none(Value(season))));
    return playlist_result(Value(entries), playlist_id, playlist_title,
                           og_opt("description", webpage), false, extra);
IE_END

IE_CLASS(TedPlaylistIE, "TedPlaylist",
         R"RE(https?://www\.ted\.com/playlists(?:/\d+)?(?:/lang/[^/#?]+)?/(?P<id>[\w-]+))RE")
    std::string display_id = match_id(url).value_or("");
    std::string webpage;
    Value props = ted_page_props(ctx, url, display_id, webpage);
    const Value* playlist = jget(props, "playlist");
    Value playlist_v = playlist ? *playlist : Value::object({});
    auto title = jstr(playlist_v, "title");
    if (!title || title->empty()) {
        auto og = og_opt("title", webpage).value_or("");
        std::string suffix = " | TED Talks";
        if (og.size() >= suffix.size() &&
            og.compare(og.size() - suffix.size(), suffix.size(), suffix) == 0)
            og = og.substr(0, og.size() - suffix.size());
        if (!og.empty()) title = og;
    }
    return playlist_result(Value(ted_parse_playlist(playlist_v)),
                           jstr_or_num(playlist_v, "id"), title,
                           og_opt("description", webpage));
IE_END

IE_CLASS(TedEmbedIE, "TedEmbed", R"RE(https?://embed(?:-ssl)?\.ted\.com/)RE")
    std::string target = url;
    auto pos = target.find("://embed-ssl");
    if (pos != std::string::npos) target.replace(pos, 12, "://www");
    pos = target.find("://embed");
    if (pos != std::string::npos) target.replace(pos, 8, "://www");
    return url_result(target, std::string("TedTalk"));
IE_END

}  // namespace

void register_group66_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Episodes/Playlist first: Video's (?!episodes) lookahead is dropped
    // (std::regex), so registration order disambiguates.
    out.push_back(std::make_shared<TarangPlusEpisodesIE>());
    out.push_back(std::make_shared<TarangPlusPlaylistIE>());
    out.push_back(std::make_shared<TarangPlusVideoIE>());
    out.push_back(std::make_shared<FrontendMastersIE>());
    out.push_back(std::make_shared<FrontendMastersLessonIE>());
    out.push_back(std::make_shared<FrontendMastersCourseIE>());
    out.push_back(std::make_shared<SonyLIVIE>());
    out.push_back(std::make_shared<SonyLIVSeriesIE>());
    out.push_back(std::make_shared<TedTalkIE>());
    out.push_back(std::make_shared<TedSeriesIE>());
    out.push_back(std::make_shared<TedPlaylistIE>());
    out.push_back(std::make_shared<TedEmbedIE>());
}

}  // namespace ytdlp
