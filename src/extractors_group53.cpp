// Site extractors, group 53. See extractors_group53.hpp.
#include "extractors_group53.hpp"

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

// ---- storyfire.py ----
Value storyfire_parse_video(ExtractContext& ctx, const Value& video) {
    std::string title = jstr(video, "title").value_or("");
    std::string vimeo_url = jstr(video, "vimeoVideoURL").value_or("");
    std::string vimeo_id = rx_fatal(
        ctx, {R"RE(https?://player\.vimeo\.com/external/(\d+))RE"}, vimeo_url,
        "vimeo id");
    auto uploader_id = jstr_or_num(video, "hostID");
    Value out = Value::object({});
    out.set("_type", Value("url_transparent"));
    out.set("id", Value(vimeo_id));
    out.set("title", Value(title));
    out.set("description", str_or_null(jstr(video, "description")));
    Value smuggled = Value::object({});
    smuggled.set("referer", Value("https://storyfire.com/"));
    out.set("url", Value(smuggle_url("https://player.vimeo.com/video/" + vimeo_id,
                                     smuggled)));
    out.set("thumbnail", str_or_null(turl(video, "storyImage")));
    auto set_int = [&](const char* key, const char* field) {
        const Value* f = jget(video, field);
        out.set(key, f ? ll_or_null(int_or_none(*f)) : Value());
    };
    set_int("view_count", "views");
    set_int("like_count", "likesCount");
    set_int("comment_count", "commentsCount");
    set_int("duration", "videoDuration");
    set_int("timestamp", "publishDate");
    out.set("uploader", str_or_null(jstr(video, "username")));
    out.set("uploader_id", str_or_null(uploader_id));
    out.set("uploader_url",
            uploader_id ? Value("https://storyfire.com/user/" + *uploader_id +
                                "/video")
                        : Value());
    const Value* ep = jget(video, "episodeNumber");
    if (!ep || ep->is_null()) ep = jget(video, "episode_number");
    out.set("episode_number", ep ? ll_or_null(int_or_none(*ep)) : Value());
    return out;
}
std::optional<Value> storyfire_api(ExtractContext& ctx, const std::string& path,
                                   const std::string& video_id,
                                   const std::map<std::string, std::string>& query = {}) {
    return ctx.json("https://storyfire.com/app/" + path + "/" + video_id, video_id,
                    true, std::nullopt, query);
}

IE_CLASS(StoryFireIE, "StoryFire",
         R"RE(https?://(?:www\.)?storyfire\.com/video-details/(?P<id>[0-9a-f]{24}))RE")
    std::string video_id = *match_id(url);
    auto data = storyfire_api(ctx, "generic/video-detail", video_id);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    const Value* video = jget(*data, "video");
    if (!video) throw ExtractorError("Unable to extract video");
    return storyfire_parse_video(ctx, *video);
IE_END

IE_CLASS(StoryFireUserIE, "StoryFireUser",
         R"RE(https?://(?:www\.)?storyfire\.com/user/(?P<id>[^/]+)/video)RE")
    std::string user_id = *match_id(url);
    Value::Array entries;
    // Deviation: OnDemandPagedList is eager here; stops at a short page.
    for (int page = 0;; ++page) {
        auto data = storyfire_api(ctx, "publicVideos", user_id,
                                  {{"skip", std::to_string(page * 20)}});
        if (!data) throw ExtractorError("Unable to download JSON metadata");
        const Value* videos = jget(*data, "videos");
        if (!videos || !videos->is_array() || videos->as_array().empty()) break;
        for (const auto& video : videos->as_array())
            entries.push_back(storyfire_parse_video(ctx, video));
        if (videos->as_array().size() < 20) break;
    }
    return playlist_result(Value(entries), user_id);
IE_END

IE_CLASS(StoryFireSeriesIE, "StoryFireSeries",
         R"RE(https?://(?:www\.)?storyfire\.com/write/series/stories/(?P<id>[^/?&#]+))RE")
    std::string series_id = *match_id(url);
    auto stories = storyfire_api(ctx, "seriesStories", series_id);
    if (!stories) throw ExtractorError("Unable to download JSON metadata");
    Value::Array entries;
    if (stories->is_object()) {
        for (const auto& [key, story] : stories->as_object()) {
            const Value* has = jget(story, "hasVideo");
            if (has && has->is_bool() && has->as_bool())
                entries.push_back(storyfire_parse_video(ctx, story));
        }
    }
    return playlist_result(Value(entries), series_id);
IE_END

// ---- sky.py ----
Value sky_process_element(const std::string& sdc_el) {
    Value attrs = extract_attributes(sdc_el);
    std::string provider = jstr(attrs, "data-provider").value_or("");
    if (provider != "brightcove")
        throw ExtractorError("Unsupported Sky video provider: " + provider);
    std::string video_id = jstr(attrs, "data-video-id").value_or("");
    std::string account_id =
        jstr(attrs, "data-account-id").value_or("6058004172001");
    std::string player_id = jstr(attrs, "data-player-id").value_or("RC9PQUaJ6");
    Value out = Value::object({});
    out.set("_type", Value("url_transparent"));
    out.set("id", Value(video_id));
    out.set("url", Value("http://players.brightcove.net/" + account_id + "/" +
                         player_id + "_default/index.html?videoId=" + video_id));
    out.set("ie_key", Value("BrightcoveNew"));
    return out;
}
std::vector<std::string> sky_elements(const std::string& webpage) {
    static const std::regex re(
        R"RE(<div[^>]+data-(?:component-name|fn)="sdc-(?:articl|sit)e-video"[^>]*>)RE");
    std::vector<std::string> out;
    for (auto it = std::sregex_iterator(webpage.begin(), webpage.end(), re);
         it != std::sregex_iterator(); ++it)
        out.push_back(it->str());
    return out;
}
Value sky_single(ExtractContext& ctx, const std::string& url,
                 const std::string& video_id) {
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto els = sky_elements(*webpage);
    if (els.empty()) throw RegexNotFoundError("Unable to extract sdc element");
    Value info = sky_process_element(els[0]);
    SearchOpts o;
    o.fatal = false;
    info.set("title", str_or_null(og_search_title(*webpage, o)));
    auto desc = og_search_description(*webpage, o);
    info.set("description",
             desc ? str_or_null(strip_or_none(Value(*desc))) : Value());
    return info;
}
Value sky_playlist(ExtractContext& ctx, const std::string& url,
                   const std::string& article_id) {
    auto webpage = ctx.webpage(url, article_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value::Array entries;
    for (const auto& el : sky_elements(*webpage))
        entries.push_back(sky_process_element(el));
    SearchOpts o;
    o.fatal = false;
    return playlist_result(Value(entries), article_id,
                           og_search_title(*webpage, o),
                           meta_opt({"og:description", "description"}, *webpage));
}

IE_CLASS(SkySportsIE, "sky:sports",
         R"RE(https?://(?:www\.)?skysports\.com/watch/video/([^/]+/)*(?P<id>[0-9]+))RE")
    return sky_single(ctx, url, *match_id(url));
IE_END

IE_CLASS(SkyNewsIE, "sky:news",
         R"RE(https?://news\.sky\.com/video/[0-9a-z-]+-(?P<id>[0-9]+))RE")
    return sky_single(ctx, url, *match_id(url));
IE_END

IE_CLASS(SkyNewsStoryIE, "sky:news:story",
         R"RE(https?://news\.sky\.com/story/[0-9a-z-]+-(?P<id>[0-9]+))RE")
    return sky_playlist(ctx, url, *match_id(url));
IE_END

IE_CLASS(SkySportsNewsIE, "sky:sports:news",
         R"RE(https?://(?:www\.)?skysports\.com/([^/]+/)*news/\d+/(?P<id>\d+))RE")
    return sky_playlist(ctx, url, *match_id(url));
IE_END

// ---- mixch.py ----
// Deviation: __post_extractor comments are not fetched (no post-extractor
// machinery in the injected-fetcher model).
IE_CLASS(MixchIE, "mixch", R"RE(https?://mixch\.tv/u/(?P<id>\d+))RE")
    std::string video_id = *match_id(url);
    auto data = ctx.json("https://mixch.tv/api-web/users/" + video_id + "/live",
                         video_id);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    const Value* live = jget(*data, "liveInfo");
    if (!live || !live->is_object()) throw UserNotLive("User is not live");
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("uploader_id", Value(video_id));
    out.set("title", str_or_null(jstr(*live, "title")));
    auto set_int = [&](const char* key, const Value& obj, const char* field) {
        const Value* f = jget(obj, field);
        out.set(key, f ? ll_or_null(int_or_none(*f)) : Value());
    };
    set_int("comment_count", *live, "comments");
    set_int("view_count", *live, "visitor");
    set_int("timestamp", *live, "created");
    const Value* broadcaster = jget(*data, "broadcasterInfo");
    out.set("uploader",
            broadcaster ? str_or_null(jstr(*broadcaster, "name")) : Value());
    Value format = Value::object({});
    format.set("format_id", Value("hls"));
    format.set("url", str_or_null(jstr(*live, "hls")));
    format.set("ext", Value("mp4"));
    format.set("protocol", Value("m3u8"));
    out.set("formats", Value(Value::Array{format}));
    out.set("is_live", Value(true));
    return out;
IE_END

IE_CLASS(MixchArchiveIE, "mixch:archive",
         R"RE(https?://mixch\.tv/archive/(?P<id>\d+))RE")
    std::string video_id = *match_id(url);
    // Deviation: HTTP 401 -> login-required mapping needs status in fetcher.
    auto data = ctx.json("https://mixch.tv/api-web/archive/" + video_id, video_id);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    const Value* info = jget(*data, "archive");
    if (!info) throw ExtractorError("Unable to extract archive info");
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(*info, "title")));
    std::string archive_url = jstr(*info, "archiveURL").value_or("");
    auto formats = ctx.m3u8_formats(archive_url, video_id);
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    out.set("thumbnail", str_or_null(turl(*info, "thumbnailURL")));
    return out;
IE_END

IE_CLASS(MixchMovieIE, "mixch:movie", R"RE(https?://mixch\.tv/m/(?P<id>\w+))RE")
    std::string video_id = *match_id(url);
    auto data = ctx.json("https://mixch.tv/api-web/movies/" + video_id, video_id);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    const Value* movie = jget(*data, "movie");
    const Value* owner = jget(*data, "ownerInfo");
    if (!movie) throw ExtractorError("Unable to extract movie info");
    Value out = Value::object({});
    out.set("id", Value(video_id));
    Value format = Value::object({});
    format.set("format_id", Value("mp4"));
    format.set("url", str_or_null(jstr(*movie, "file")));
    format.set("ext", Value("mp4"));
    out.set("formats", Value(Value::Array{format}));
    out.set("title", str_or_null(jstr(*movie, "title")));
    out.set("thumbnail", str_or_null(turl(*movie, "thumbnailURL")));
    auto set_int = [&](const char* key, const Value* obj, const char* field) {
        const Value* f = obj ? jget(*obj, field) : nullptr;
        out.set(key, f ? ll_or_null(int_or_none(*f)) : Value());
    };
    out.set("uploader", owner ? str_or_null(jstr(*owner, "name")) : Value());
    auto owner_id = owner ? jstr_or_num(*owner, "id") : std::nullopt;
    out.set("uploader_id", str_or_null(owner_id));
    set_int("channel_follower_count", owner, "fan");
    set_int("view_count", owner, "view");
    set_int("like_count", movie, "favCount");
    set_int("comment_count", movie, "commentCount");
    set_int("timestamp", movie, "published");
    if (owner_id && *owner_id != "0")
        out.set("uploader_url", Value("https://mixch.tv/u/" + *owner_id));
    out.set("live_status", Value("not_live"));
    return out;
IE_END

}  // namespace

void register_group53_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<StoryFireIE>());
    out.push_back(std::make_shared<StoryFireUserIE>());
    out.push_back(std::make_shared<StoryFireSeriesIE>());
    out.push_back(std::make_shared<SkySportsIE>());
    out.push_back(std::make_shared<SkyNewsIE>());
    out.push_back(std::make_shared<SkyNewsStoryIE>());
    out.push_back(std::make_shared<SkySportsNewsIE>());
    out.push_back(std::make_shared<MixchIE>());
    out.push_back(std::make_shared<MixchArchiveIE>());
    out.push_back(std::make_shared<MixchMovieIE>());
}

}  // namespace ytdlp
