// Site extractors, group 59. See extractors_group59.hpp.
// Deviations: Brightcove/Streaks/ThePlatform base helpers are not ported;
// Nowness brightcove iframe is reduced to a URL regex, Corus SMIL goes
// through ctx.smil_formats, SevenPlus brightcove metadata is reduced to
// its sources. Login flows (GameDevTV, SevenPlus), PiaLive multipart
// body + comments, and Steam age-check cookies are not ported; the
// injected fetcher is assumed to carry any needed auth.
#include "extractors_group59.hpp"

#include <algorithm>
#include <cctype>
#include <map>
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

// ---- nowness.py ----
Value nowness_url_result(ExtractContext& ctx, const Value& post) {
    if (jstr(post, "type").value_or("") != "video") return Value();
    const Value* media = jget(post, "media");
    if (!media || !media->is_array()) return Value();
    for (const auto& m : media->as_array()) {
        if (jstr(m, "type").value_or("") != "video") continue;
        std::string video_id = jstr_or_num(m, "content").value_or("");
        std::string source = jstr(m, "source").value_or("");
        if (source == "brightcove") {
            auto page = ctx.webpage(
                "http://www.nowness.com/iframe?id=" + video_id, video_id);
            auto bc = rx_opt(
                {R"RE((https?://players\.brightcove\.net/[^"'\s]+))RE",
                 R"RE((https?://[^"'\s]*brightcove[^"'\s]*))RE"},
                page.value_or(""), "brightcove url");
            if (bc) return url_result(*bc, "BrightcoveNew");
            throw ExtractorError("Could not find player definition");
        }
        if (source == "vimeo")
            return url_result("http://vimeo.com/" + video_id, "Vimeo");
        if (source == "youtube") return url_result(video_id, "Youtube");
    }
    return Value();
}
std::pair<std::string, Value> nowness_api(InfoExtractor* self,
                                          ExtractContext& ctx,
                                          const std::string& url,
                                          const std::string& path_fmt) {
    std::string display_id = self->match_id(url).value_or("");
    std::string path = path_fmt;
    auto pos = path.find("%s");
    if (pos != std::string::npos) path.replace(pos, 2, display_id);
    std::map<std::string, std::string> headers{
        {"X-Nowness-Language",
         url.find("cn.nowness.com") != std::string::npos ? "zh-cn" : "en-us"}};
    auto data = ctx.json("http://api.nowness.com/api/" + path, display_id,
                         true, std::nullopt, {}, headers);
    return {display_id, data.value_or(Value::object({}))};
}

IE_CLASS(NownessIE, "Nowness",
         R"RE(https?://(?:(?:www|cn)\.)?nowness\.com/(?:story|(?:series|category)/[^/]+)/(?P<id>[^/]+?)(?:$|[?#]))RE")
    auto [id, post] = nowness_api(this, ctx, url, "post/getBySlug/%s");
    (void)id;
    return nowness_url_result(ctx, post);
IE_END

IE_CLASS(NownessPlaylistIE, "NownessPlaylist",
         R"RE(https?://(?:(?:www|cn)\.)?nowness\.com/playlist/(?P<id>\d+))RE")
    auto [playlist_id, playlist] =
        nowness_api(this, ctx, url, "post?PlaylistId=%s");
    Value::Array entries;
    const Value* items = jget(playlist, "items");
    if (items && items->is_array())
        for (const auto& item : items->as_array()) {
            Value e = nowness_url_result(ctx, item);
            if (!e.is_null()) entries.push_back(e);
        }
    return playlist_result(Value(entries), playlist_id);
IE_END

IE_CLASS(NownessSeriesIE, "NownessSeries",
         R"RE(https?://(?:(?:www|cn)\.)?nowness\.com/series/(?P<id>[^/]+?)(?:$|[?#]))RE")
    auto [id, series] = nowness_api(this, ctx, url, "series/getBySlug/%s");
    (void)id;
    Value::Array entries;
    const Value* posts = jget(series, "posts");
    if (posts && posts->is_array())
        for (const auto& post : posts->as_array()) {
            Value e = nowness_url_result(ctx, post);
            if (!e.is_null()) entries.push_back(e);
        }
    std::optional<std::string> title, description;
    const Value* tr = jget(series, "translations");
    if (tr && tr->is_array() && !tr->as_array().empty()) {
        const Value& t0 = tr->as_array()[0];
        title = jstr(t0, "title");
        if (!title || title->empty()) title = jstr(t0, "seoTitle");
        description = jstr(t0, "seoDescription");
    }
    return playlist_result(Value(entries), jstr_or_num(series, "id"), title,
                           description);
IE_END

// ---- pialive.py (comments + multipart body not ported) ----
IE_CLASS(PiaLiveIE, "PiaLive",
         R"RE(https?://player\.pia-live\.jp/stream/(?P<id>[\w-]+))RE")
    std::string video_key = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, video_key).value_or("");
    auto extract_var = [&](const std::string& var) {
        return rx_fatal(
            {"(?:var|const|let)\\s+" + var +
             "\\s*=\\s*[\"'](?P<value>[^\"']+)[\"']"},
            webpage, "variable " + var, "value");
    };
    std::string program_code = extract_var("programCode");
    (void)extract_var("articleCode");
    SearchOpts o;
    o.fatal = false;
    auto title = html_extract_title(webpage, "title", o);
    if (webpage.find("play-end") != std::string::npos &&
        rx_opt({R"RE(class="[^"]*play-end)RE"}, webpage, "play-end"))
        throw ExtractorError("The video is no longer available");
    auto start_info = rx_opt(
        {R"RE(class="[^"]*play-waiting__date[^"]*"[^>]*>([^<]+))RE"}, webpage,
        "start_info");
    if (start_info) {
        auto date = rx_opt(
            {R"RE((?P<date>\d{4}/\d{1,2}/\d{1,2})\([^)]*\)(?P<time>\d{2}:\d{2}))RE"},
            *start_info, "date", "date");
        auto time = rx_opt(
            {R"RE((?P<date>\d{4}/\d{1,2}/\d{1,2})\([^)]*\)(?P<time>\d{2}:\d{2}))RE"},
            *start_info, "time", "time");
        if (date && time) {
            std::string ts_str = *date + " " + *time + " +09:00";
            Value out = Value::object({});
            out.set("id", Value(program_code));
            out.set("title", str_or_null(title));
            out.set("live_status", Value("is_upcoming"));
            out.set("release_timestamp",
                    ll_or_null(unified_timestamp(ts_str)));
            return out;
        }
    }
    auto data = ctx.json(
        "https://api.pia-live.jp/perf/player-tag-list/" + program_code,
        program_code, true, std::nullopt,
        {{"play_url", video_key}}, {{"Referer", "https://player.pia-live.jp/"}});
    const Value* d = data ? jget(*data, "data") : nullptr;
    std::string tag = d ? jstr(*d, "movie_one_tag").value_or("") : "";
    std::string src =
        rx_fatal({R"RE(src=["']([^"']+)["'])RE"}, tag, "player src");
    Value extra = Value::object({});
    extra.set("display_id", Value(program_code));
    return url_result(src, std::nullopt, std::nullopt, title, true, extra);
IE_END

// ---- corus.py (SMIL via ctx.smil_formats) ----
IE_CLASS(CorusIE, "Corus",
         R"RE(https?://(?:www\.)?(?P<domain>(?:globaltv|etcanada|seriesplus|wnetwork|ytv)\.com|(?:hgtv|foodnetwork|slice|history|showcase|bigbrothercanada|abcspark|disney(?:channel|lachaine))\.ca)/(?:[^/]+/)*(?:video\.html\?.*?\bv=|videos?/(?:[^/]+/)*(?:[a-z0-9-]+-)?)(?P<id>[\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12}|(?:[A-Z]{4})?\d{12,20}))RE")
    auto [named, groups] = match_valid_url(url);
    std::string domain = named["domain"];
    std::string video_id = named["id"];
    std::string site = domain.substr(0, domain.find('.'));
    static const std::map<std::string, std::string> kSiteMap{
        {"globaltv", "series"}, {"etcanada", "series"},
        {"foodnetwork", "food"}, {"bigbrothercanada", "series"},
        {"disneychannel", "disneyen"}, {"disneylachaine", "disneyfr"}};
    auto it = kSiteMap.find(site);
    std::string path = it == kSiteMap.end() ? site : it->second;
    if (path != "series") path = "migration/" + path;
    auto resp = ctx.json(
        "https://globalcontent.corusappservices.com/templates/" + path +
            "/playlist/",
        video_id, true, std::nullopt, {{"byId", video_id}},
        {{"Accept", "application/json"}});
    Value video = resp && resp->is_array() && !resp->as_array().empty()
                      ? resp->as_array()[0]
                      : Value::object({});
    Value::Array formats;
    const Value* sources = jget(video, "sources");
    if (sources && sources->is_array())
        for (const auto& source : sources->as_array()) {
            auto smil_url = jstr(source, "file");
            if (!smil_url) continue;
            ManifestOpts mo;
            mo.fatal = false;
            for (auto& f : ctx.smil_formats(*smil_url, video_id, mo))
                formats.push_back(f);
        }
    Value subtitles = Value::object({});
    const Value* tracks = jget(video, "tracks");
    if (tracks && tracks->is_array())
        for (const auto& track : tracks->as_array()) {
            auto track_url = jstr(track, "file");
            if (!track_url) continue;
            std::string lang =
                (site == "disneylachaine" || site == "seriesplus") ? "fr"
                                                                    : "en";
            Value entry = Value::object({});
            entry.set("url", Value(*track_url));
            const Value* existing = subtitles.find(lang);
            Value::Array list =
                existing && existing->is_array() ? existing->as_array()
                                                 : Value::Array{};
            list.push_back(entry);
            subtitles.set(lang, Value(list));
        }
    const Value* metadata = jget(video, "metadata");
    Value meta = metadata ? *metadata : Value::object({});
    auto get_number = [&](const std::string& x) {
        const Value* v = jget(video, "pl1$" + x);
        if (!v) v = jget(meta, x + "Number");
        return v ? int_or_none(*v) : std::nullopt;
    };
    std::optional<std::string> thumbnail = jstr(video, "defaultThumbnailUrl");
    if (!thumbnail) thumbnail = jstr(video, "thumbnail");
    if (!thumbnail) thumbnail = jstr(video, "image");
    std::optional<std::string> series = jstr(video, "show");
    if (!series) series = jstr(video, "pl1$show");
    const Value* avail = jget(video, "availableDate");
    const Value* dur = jget(meta, "duration");
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(video, "title")));
    out.set("formats", Value(formats));
    out.set("thumbnail", str_or_null(thumbnail));
    out.set("description", str_or_null(jstr(video, "description")));
    out.set("timestamp",
            avail ? ll_or_null(int_or_none(*avail, 1000)) : Value());
    out.set("subtitles", subtitles);
    auto duration = dur ? float_or_none(*dur) : std::nullopt;
    out.set("duration", duration ? Value(*duration) : Value());
    out.set("series", str_or_null(series));
    out.set("season_number", ll_or_null(get_number("season")));
    out.set("episode_number", ll_or_null(get_number("episode")));
    return out;
IE_END

// ---- gamedevtv.py (login not ported) ----
IE_CLASS(GameDevTVDashboardIE, "GameDevTVDashboard",
         R"RE(https?://(?:www\.)?gamedev\.tv/dashboard/courses/(?P<course_id>\d+)(?:/(?P<lecture_id>\d+))?)RE")
    auto [named, groups] = match_valid_url(url);
    std::string course_id = named["course_id"];
    std::string lecture_id = named.count("lecture_id") ? named["lecture_id"] : "";
    auto resp = ctx.json(
        "https://api.gamedev.tv/api/courses/my/" + course_id, course_id);
    const Value* data_ptr = resp ? jget(*resp, "data") : nullptr;
    Value data = data_ptr ? *data_ptr : Value::object({});
    Value course_info = Value::object({});
    course_info.set("title", str_or_null(jstr(data, "title")));
    auto names_of = [&](const char* key, const char* sub) {
        Value::Array out;
        const Value* list = jget(data, key);
        if (list && list->is_array())
            for (const auto& e : list->as_array())
                if (auto s = jstr(e, sub)) out.push_back(Value(*s));
        return Value(out);
    };
    course_info.set("tags", names_of("tags", "name"));
    course_info.set("categories", names_of("categories", "title"));
    auto ts_of = [&](const Value& v, const char* key) {
        auto s = jstr(v, key);
        return s ? ll_or_null(parse_iso8601(*s)) : Value();
    };
    course_info.set("timestamp", ts_of(data, "created_at"));
    course_info.set("modified_timestamp", ts_of(data, "updated_at"));
    auto img = jstr(data, "image");
    course_info.set("thumbnail",
                    img ? str_or_null(url_or_none(*img)) : Value());
    Value::Array entries;
    const Value* sections = jget(data, "sections");
    if (sections && sections->is_array())
        for (const auto& section : sections->as_array()) {
            std::string season_id =
                jstr_or_num(section, "id").value_or("");
            const Value* lectures = jget(section, "lectures");
            if (!lectures || !lectures->is_array()) continue;
            for (const auto& lecture : lectures->as_array()) {
                const Value* video = jget(lecture, "video");
                if (!video) continue;
                auto playlist_url = jstr(*video, "playListUrl");
                if (!playlist_url || !url_or_none(*playlist_url)) continue;
                std::string lec_id = jstr_or_num(lecture, "id").value_or("");
                if (!lecture_id.empty() && lec_id != lecture_id) continue;
                std::string display_id =
                    course_id + "-" + season_id + "-" + lec_id;
                auto [formats, subtitles] =
                    ctx.m3u8_formats_and_subtitles(*playlist_url, display_id);
                Value entry = course_info;
                entry.set("season_id", Value(season_id));
                entry.set("season", str_or_null(jstr(section, "title")));
                const Value* order = jget(section, "order");
                entry.set("season_number",
                          order ? ll_or_null(int_or_none(*order)) : Value());
                entry.set("display_id", Value(display_id));
                Value::Array fmt;
                for (auto& f : formats) fmt.push_back(f);
                entry.set("formats", Value(fmt));
                entry.set("subtitles", subtitles);
                entry.set("series", str_or_null(jstr(data, "title")));
                entry.set("series_id", Value(course_id));
                entry.set("id",
                          str_or_null(jstr_or_num(*video, "guid")));
                if (!jstr_or_num(*video, "guid"))
                    entry.set("id", Value(display_id));
                entry.set("title", str_or_null(jstr(lecture, "title")));
                entry.set("alt_title", str_or_null(jstr(*video, "title")));
                auto desc = jstr(lecture, "description");
                entry.set("description",
                           desc ? str_or_null(clean_html(*desc)) : Value());
                entry.set("episode", str_or_null(jstr(lecture, "title")));
                const Value* lorder = jget(lecture, "order");
                entry.set("episode_number",
                          lorder ? ll_or_null(int_or_none(*lorder)) : Value());
                const Value* dur = jget(*video, "duration_in_sec");
                entry.set("duration",
                          dur ? ll_or_null(int_or_none(*dur)) : Value());
                entry.set("timestamp", ts_of(*video, "created_at"));
                entry.set("modified_timestamp", ts_of(*video, "updated_at"));
                auto thumb = jstr(*video, "thumbnailUrl");
                entry.set("thumbnail",
                          thumb ? str_or_null(url_or_none(*thumb)) : Value());
                entries.push_back(entry);
            }
        }
    if (!lecture_id.empty()) {
        if (entries.empty()) throw ExtractorError("Lecture not found");
        return entries[0];
    }
    return playlist_result(Value(entries), course_id, jstr(data, "title"),
                           std::nullopt, false, course_info);
IE_END

// ---- steam.py (age-check cookies not ported) ----
IE_CLASS(SteamIE, "Steam",
         R"RE(https?://store\.steampowered\.com(?:/agecheck)?/app/(?P<id>\d+)/?(?:[^?/#]+/?)?(?:[?#]|$))RE")
    std::string app_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, app_id).value_or("");
    auto props_src = rx_opt(
        {R"RE(class="[^"]*gamehighlight_desktopcarousel[^"]*"[^>]*data-props="([^"]+)")RE",
         R"RE(data-props="([^"]+)"[^>]*class="[^"]*gamehighlight_desktopcarousel)RE"},
        webpage, "data-props");
    Value data_props = Value::object({});
    if (props_src) {
        auto unescaped = clean_html(*props_src);
        auto parsed = parse_json_ie(unescaped.value_or(*props_src), app_id,
                                    nullptr, false);
        if (parsed && parsed->is_object()) data_props = *parsed;
    }
    auto app_name_raw = jstr(data_props, "appName");
    std::optional<std::string> app_name =
        app_name_raw ? clean_html(*app_name_raw) : std::nullopt;
    Value::Array entries;
    const Value* trailers = jget(data_props, "trailers");
    if (trailers && trailers->is_array())
        for (const auto& trailer : trailers->as_array()) {
            auto movie_id = jstr_or_num(trailer, "id");
            if (!movie_id) continue;
            Value::Array thumbnails;
            for (const char* key : {"poster", "thumbnail"}) {
                auto thumb = jstr(trailer, key);
                if (thumb && url_or_none(*thumb)) {
                    Value t = Value::object({});
                    t.set("url", Value(*thumb));
                    thumbnails.push_back(t);
                }
            }
            Value::Array formats;
            auto hls = jstr(trailer, "hlsManifest");
            if (hls && url_or_none(*hls)) {
                M3u8Opts o;
                o.m3u8_id = "hls";
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*hls, app_id, o))
                    formats.push_back(f);
            }
            const Value* dash = jget(trailer, "dashManifests");
            if (dash && dash->is_array())
                for (const auto& d : dash->as_array())
                    if (d.is_string() && url_or_none(d.as_string())) {
                        ManifestOpts o;
                        o.mpd_id = "dash";
                        o.fatal = false;
                        for (auto& f :
                             ctx.mpd_formats(d.as_string(), app_id, o))
                            formats.push_back(f);
                    }
            Value entry = Value::object({});
            entry.set("id", Value(app_id + "-" + *movie_id));
            entry.set("title", Value(app_name.value_or("") + " video " +
                                     *movie_id));
            entry.set("formats", Value(formats));
            entry.set("series", str_or_null(app_name));
            entry.set("series_id", Value(app_id));
            entry.set("thumbnails", Value(thumbnails));
            entries.push_back(entry);
        }
    return playlist_result(Value(entries), app_id, app_name);
IE_END

IE_CLASS(SteamCommunityIE, "SteamCommunity",
         R"RE(https?://(?:www\.)?steamcommunity\.com/sharedfiles/filedetails(?:/?\?(?:[^#]+&)?id=|/)(?P<id>\d+))RE")
    std::string file_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, file_id).value_or("");
    Value flashvars = search_json(
        R"RE(var\s+rgMovieFlashvars\s*=)RE", webpage, "flashvars", file_id,
        "", R"RE({(?s:.+)})RE", false, Value::object({}),
        [](const std::string& s) { return js_to_json(s); });
    std::optional<std::string> youtube_id;
    if (flashvars.is_object())
        for (const auto& kv : flashvars.as_object()) {
            youtube_id = jstr(kv.second, "YOUTUBE_VIDEO_ID");
            if (youtube_id) break;
        }
    if (!youtube_id)
        youtube_id = rx_opt(
            {R"RE(class="[^"]*movieFrame modal[^"]*"[^>]*id="([^"]+)")RE",
             R"RE(id="([^"]+)"[^>]*class="[^"]*movieFrame modal)RE"},
            webpage, "youtube id");
    if (!youtube_id) throw ExtractorError("No video found");
    return url_result(*youtube_id, "Youtube");
IE_END

IE_CLASS(SteamCommunityBroadcastIE, "SteamCommunityBroadcast",
         R"RE(https?://(?:www\.)?steamcommunity\.com/broadcast/watch/(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, video_id).value_or("");
    auto json_data = ctx.json(
        "https://steamcommunity.com/broadcast/getbroadcastmpd/", video_id,
        true, std::nullopt, {{"steamid", video_id}});
    Value data = json_data.value_or(Value::object({}));
    std::string hls_url = jstr(data, "hls_url").value_or("");
    auto [formats, subs] = ctx.m3u8_formats_and_subtitles(hls_url, video_id);
    auto uploader_resp = ctx.json(
        "https://steamcommunity.com/actions/ajaxresolveusers", video_id,
        true, std::nullopt, {{"steamids", video_id}});
    Value uploader_json =
        uploader_resp && uploader_resp->is_array() &&
                !uploader_resp->as_array().empty()
            ? uploader_resp->as_array()[0]
            : Value::object({});
    SearchOpts o;
    o.fatal = false;
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(html_extract_title(webpage, "title", o)));
    Value::Array fmt;
    for (auto& f : formats) fmt.push_back(f);
    out.set("formats", Value(fmt));
    out.set("live_status", Value("is_live"));
    const Value* view = jget(data, "num_view");
    out.set("view_count", view ? *view : Value());
    out.set("uploader", str_or_null(jstr(uploader_json, "persona_name")));
    out.set("uploader_id",
            str_or_null(jstr_or_num(uploader_json, "accountid")));
    out.set("subtitles", subs);
    return out;
IE_END

// ---- sevenplus.py (login + brightcove metadata simplified) ----
IE_CLASS(SevenPlusIE, "7plus",
         R"RE(https?://(?:www\.)?7plus\.com\.au/(?P<path>[^?]+\?.*?\bepisode-id=(?P<id>[^&#]+)))RE")
    auto [named, groups] = match_valid_url(url);
    std::string path = named["path"];
    std::string episode_id = named["id"];
    auto resp = ctx.json("https://videoservice.swm.digital/playback",
                         episode_id, true, std::nullopt,
                         {{"appId", "7plus"},
                          {"deviceType", "web"},
                          {"platformType", "web"},
                          {"accountId", "5303576322001"},
                          {"referenceId", "ref:" + episode_id},
                          {"deliveryId", "csai"},
                          {"videoType", "vod"}});
    const Value* media_ptr = resp ? jget(*resp, "media") : nullptr;
    Value media = media_ptr ? *media_ptr : Value::object({});
    Value::Array formats;
    const Value* sources = jget(media, "sources");
    if (sources && sources->is_array())
        for (const auto& source : sources->as_array()) {
            auto src = jstr(source, "src");
            if (!src) continue;
            std::string clean = *src;
            clean += (clean.find('?') == std::string::npos ? "?rule=" : "&rule=");
            std::string ext = determine_ext(*src, std::nullopt).value_or("");
            if (ext == "m3u8") {
                M3u8Opts o;
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(clean, episode_id, o))
                    formats.push_back(f);
            } else if (ext == "mpd") {
                ManifestOpts o;
                o.fatal = false;
                for (auto& f : ctx.mpd_formats(clean, episode_id, o))
                    formats.push_back(f);
            } else {
                Value f = Value::object({});
                f.set("url", Value(clean));
                f.set("ext", ext.empty() ? Value() : Value(ext));
                formats.push_back(f);
            }
        }
    Value info = Value::object({});
    info.set("id", Value(episode_id));
    info.set("title", str_or_null(jstr(media, "name")));
    info.set("description", str_or_null(jstr(media, "description")));
    info.set("formats", Value(formats));
    auto content = ctx.json(
        "https://component-cdn.swm.digital/content/" + path, episode_id,
        false, std::nullopt, {}, {{"market-id", "4"}});
    const Value* items = content ? jget(*content, "items") : nullptr;
    if (items && items->is_array())
        for (const auto& item : items->as_array()) {
            const Value* comp = jget(item, "componentData");
            if (!comp ||
                jstr(*comp, "componentType").value_or("") != "infoPanel")
                continue;
            if (auto t = jstr(item, "title")) info.set("title", Value(*t));
            if (auto d = jstr(item, "shortSynopsis"))
                info.set("description", Value(*d));
            const Value* logo = jget(item, "seriesLogo");
            info.set("series",
                     logo ? str_or_null(jstr(*logo, "name")) : Value());
            std::string title = jstr(info, "title").value_or("");
            auto season = rx_opt({R"RE(^S(\d+)\s+E(\d+)\s+-\s+(.+)$)RE"},
                                 title, "season", "1");
            auto episode_num = rx_opt({R"RE(^S(\d+)\s+E(\d+)\s+-\s+(.+)$)RE"},
                                      title, "episode_number", "2");
            auto episode = rx_opt({R"RE(^S(\d+)\s+E(\d+)\s+-\s+(.+)$)RE"},
                                  title, "episode", "3");
            if (season && episode_num && episode) {
                info.set("season_number", Value(std::stod(*season)));
                info.set("episode_number", Value(std::stod(*episode_num)));
                info.set("episode", Value(*episode));
            }
        }
    return info;
IE_END

}  // namespace

void register_group59_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<NownessIE>());
    out.push_back(std::make_shared<NownessPlaylistIE>());
    out.push_back(std::make_shared<NownessSeriesIE>());
    out.push_back(std::make_shared<PiaLiveIE>());
    out.push_back(std::make_shared<CorusIE>());
    out.push_back(std::make_shared<GameDevTVDashboardIE>());
    out.push_back(std::make_shared<SteamIE>());
    out.push_back(std::make_shared<SteamCommunityIE>());
    out.push_back(std::make_shared<SteamCommunityBroadcastIE>());
    out.push_back(std::make_shared<SevenPlusIE>());
}

}  // namespace ytdlp
