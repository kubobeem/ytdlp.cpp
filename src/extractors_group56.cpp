// Site extractors, group 56. See extractors_group56.hpp.
#include "extractors_group56.hpp"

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

// ---- myspace.py ----
Value::Array myspace_formats(bool is_song,
                             const std::optional<std::string>& stream_url,
                             const std::optional<std::string>& hls_url,
                             const std::optional<std::string>& http_url,
                             const std::optional<std::string>& player_url,
                             std::optional<long long> width,
                             std::optional<long long> height) {
    Value::Array formats;
    if (hls_url && !hls_url->empty()) {
        Value f = Value::object({});
        f.set("format_id", Value("hls"));
        f.set("url", Value(*hls_url));
        f.set("protocol", Value("m3u8_native"));
        f.set("ext", Value(is_song ? "m4a" : "mp4"));
        f.set("vcodec", is_song ? Value("none") : Value());
        formats.push_back(f);
    }
    if (stream_url && !stream_url->empty() && player_url) {
        size_t semi = stream_url->find(';');
        Value f = Value::object({});
        f.set("format_id", Value("rtmp"));
        f.set("url", Value(stream_url->substr(0, semi)));
        f.set("play_path",
              semi == std::string::npos ? Value()
                                        : Value(stream_url->substr(semi + 1)));
        f.set("player_url", Value(*player_url));
        f.set("protocol", Value("rtmp"));
        f.set("ext", Value("flv"));
        f.set("width", ll_or_null(width));
        f.set("height", ll_or_null(height));
        f.set("vcodec", is_song ? Value("none") : Value());
        formats.push_back(f);
    }
    if (http_url && !http_url->empty()) {
        Value f = Value::object({});
        f.set("format_id", Value("http"));
        f.set("url", Value(*http_url));
        f.set("width", ll_or_null(width));
        f.set("height", ll_or_null(height));
        f.set("vcodec", is_song ? Value("none") : Value());
        formats.push_back(f);
    }
    return formats;
}

IE_CLASS(MySpaceIE, "MySpace",
         R"RE(https?://myspace\.com/[^/]+/(?P<mediatype>video/[^/]+/(?P<video_id>\d+)|music/song/[^/?#&]+-(?P<song_id>\d+)-\d+(?:[/?#&]|$)))RE")
    auto [named, groups] = match_valid_url(url);
    std::string video_id = named.count("video_id") && !named["video_id"].empty()
                               ? named["video_id"]
                               : named["song_id"];
    bool is_song = named["mediatype"].rfind("music/song", 0) == 0;
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto player_url = rx_opt(ctx, {R"RE(videoSwf":"([^"?]*))RE"}, *webpage,
                             "player URL");
    if (is_song) {
        // Deviation: backreference quote pattern split into two variants.
        auto song_data = rx_opt(
            ctx,
            {"<button.*data-song-id=([\"'])" + video_id + "\\1.*"},
            *webpage, "song_data", "0");
        if (!song_data) {
            // Python returns None with a warning.
            throw ExtractorError("No downloadable song on this page");
        }
        auto search_data = [&](const std::string& name) {
            auto v = rx_opt(
                ctx,
                {"data-" + name + "=\"(?P<data>.*?)\"",
                 "data-" + name + "='(?P<data>.*?)'"},
                *song_data, name, "data");
            return v.value_or("");
        };
        auto formats = myspace_formats(is_song, search_data("stream-url"),
                                       search_data("hls-stream-url"),
                                       search_data("http-stream-url"),
                                       player_url, std::nullopt, std::nullopt);
        if (formats.empty()) {
            std::string vevo_id = search_data("vevo-id");
            std::string youtube_id = search_data("youtube-id");
            if (!vevo_id.empty())
                return url_result("vevo:" + vevo_id, std::string("Vevo"));
            if (!youtube_id.empty())
                return url_result(youtube_id, std::string("Youtube"));
            throw ExtractorError("Found song but don't know how to download it");
        }
        SearchOpts o; o.fatal = false;
        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("title", str_or_null(og_search_title(*webpage, o)));
        out.set("uploader", Value(search_data("artist-name")));
        out.set("uploader_id", Value(search_data("artist-username")));
        out.set("thumbnail", str_or_null(og_search_thumbnail(*webpage, o)));
        out.set("duration",
                ll_or_null(int_or_none(Value(search_data("duration")))));
        out.set("formats", Value(formats));
        return out;
    }
    auto json_str = rx_opt(ctx, {R"RE(context = (\{.*?\});)RE"}, *webpage,
                           "context");
    if (!json_str) throw RegexNotFoundError("Unable to extract context");
    auto parsed = parse_json_ie(*json_str, video_id);
    if (!parsed) throw ExtractorError("Unable to parse context");
    const Value* video = jget(*parsed, "video");
    if (!video) throw ExtractorError("Unable to extract video");
    const Value* w = jget(*video, "width");
    const Value* h = jget(*video, "height");
    auto formats = myspace_formats(
        is_song, jstr(*video, "streamUrl"), jstr(*video, "hlsStreamUrl"),
        jstr(*video, "mp4StreamUrl"), player_url,
        w ? int_or_none(*w) : std::nullopt, h ? int_or_none(*h) : std::nullopt);
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(*video, "title")));
    out.set("description", str_or_null(jstr(*video, "description")));
    out.set("thumbnail", str_or_null(turl(*video, "imageUrl")));
    out.set("uploader", str_or_null(jstr(*video, "artistName")));
    out.set("uploader_id", str_or_null(jstr(*video, "artistUsername")));
    const Value* duration = jget(*video, "duration");
    out.set("duration", duration ? ll_or_null(int_or_none(*duration)) : Value());
    auto added = jstr(*video, "dateAdded");
    out.set("timestamp", added ? ll_or_null(parse_iso8601(*added)) : Value());
    out.set("formats", Value(formats));
    return out;
IE_END

IE_CLASS(MySpaceAlbumIE, "MySpace:album",
         R"RE(https?://myspace\.com/([^/]+)/music/album/(?P<title>.*-)(?P<id>\d+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string playlist_id = named["id"];
    std::string display_id = named["title"] + playlist_id;
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value::Array entries;
    static const std::regex re(R"RE("music:song" content="(.*?)")RE");
    for (auto it = std::sregex_iterator(webpage->begin(), webpage->end(), re);
         it != std::sregex_iterator(); ++it)
        entries.push_back(url_result((*it)[1].str(), std::string("MySpace")));
    if (entries.empty())
        throw ExtractorError(display_id + ": No songs found, try using proxy");
    SearchOpts o; o.fatal = false;
    Value out = Value::object({});
    out.set("_type", Value("playlist"));
    out.set("id", Value(playlist_id));
    out.set("display_id", Value(display_id));
    out.set("title", str_or_null(og_search_title(*webpage, o)));
    out.set("entries", Value(entries));
    return out;
IE_END

// ---- ichinanalive.py ----
// Deviation: enter POST body not sent through ExtractContext::json.
IE_CLASS(IchinanaLiveClipIE, "17live:clip",
         R"RE(https?://(?:www\.)?17\.live/(?:[^/]+/)*profile/r/(?P<uploader_id>\d+)/clip/(?P<id>[^/]+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string uploader_id = named["uploader_id"];
    std::string video_id = named["id"];
    std::string page_url =
        "https://17.live/profile/r/" + uploader_id + "/clip/" + video_id;
    auto view_data = ctx.json("https://api-dsa.17app.co/api/v1/clips/" + video_id,
                              video_id, true, std::nullopt, {},
                              {{"Referer", page_url}});
    if (!view_data) throw ExtractorError("Unable to download JSON metadata");
    std::optional<std::string> uploader;
    if (const Value* user = jget(*view_data, "userInfo")) {
        uploader = jstr(*user, "displayName");
        if (!uploader) uploader = jstr(*user, "name");
    }
    Value::Array formats;
    auto add_format = [&](const char* fid, const char* field, int quality) {
        auto f_url = turl(*view_data, field);
        if (!f_url) return;
        Value f = Value::object({});
        f.set("format_id", Value(fid));
        f.set("url", Value(*f_url));
        f.set("quality", Value(quality));
        f.set("ext", Value("mp4"));
        f.set("protocol", Value("https"));
        f.set("vcodec", Value("h264"));
        f.set("acodec", Value("aac"));
        Value headers = Value::object({});
        headers.set("Referer", Value(page_url));
        f.set("http_headers", headers);
        formats.push_back(f);
    };
    add_format("video", "videoURL", -1);
    add_format("transcode", "transcodeURL", -1);
    add_format("srcVideo", "srcVideoURL", 1);
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(uploader.value_or(video_id)));
    out.set("formats", Value(formats));
    out.set("uploader", str_or_null(uploader));
    out.set("uploader_id", Value(uploader_id));
    auto copy_field = [&](const char* key, const char* field) {
        const Value* f = jget(*view_data, field);
        out.set(key, f ? *f : Value());
    };
    copy_field("like_count", "likeCount");
    copy_field("view_count", "viewCount");
    out.set("thumbnail", str_or_null(turl(*view_data, "imageURL")));
    copy_field("duration", "duration");
    out.set("description", str_or_null(jstr(*view_data, "caption")));
    auto created = jstr_or_num(*view_data, "createdAt");
    out.set("upload_date",
            created ? str_or_null(unified_strdate(*created)) : Value());
    return out;
IE_END

IE_CLASS(IchinanaLiveIE, "17live",
         R"RE(https?://(?:www\.)?17\.live/(?:[^/]+/)*(?:live|profile/r)/(?P<id>\d+))RE")
    std::string video_id = *match_id(url);
    std::string page_url = "https://17.live/live/" + video_id;
    auto enter = ctx.json(
        "https://api-dsa.17app.co/api/v1/lives/" + video_id + "/enter", video_id,
        false, std::nullopt, {}, {{"Referer", page_url}});
    if (enter && jstr(*enter, "message").value_or("") == "ended")
        throw ExtractorError("This live has ended.");
    auto view_data = ctx.json("https://api-dsa.17app.co/api/v1/lives/" + video_id,
                              video_id, true, std::nullopt, {},
                              {{"Referer", page_url}});
    if (!view_data) throw ExtractorError("Unable to download JSON metadata");
    std::optional<std::string> uploader;
    if (const Value* user = jget(*view_data, "userInfo")) {
        uploader = jstr(*user, "displayName");
        if (!uploader) uploader = jstr(*user, "openID");
    }
    const Value* video_urls = jget(*view_data, "rtmpUrls");
    if (!video_urls || !video_urls->is_array() || video_urls->as_array().empty())
        throw ExtractorError("unable to extract live URL information");
    Value::Array formats;
    const Value& first = video_urls->as_array()[0];
    if (first.is_object()) {
        for (const auto& [name, value] : first.as_object()) {
            if (!value.is_string()) continue;
            std::string f_url = value.as_string();
            if (f_url.rfind("http", 0) != 0) continue;
            int quality = -1;
            if (name.find("web") != std::string::npos) quality -= 1;
            if (name.find("High") != std::string::npos) quality += 4;
            if (name.find("Low") != std::string::npos) quality -= 2;
            Value f = Value::object({});
            f.set("format_id", Value(name));
            f.set("url", Value(f_url));
            f.set("quality", Value(quality));
            Value headers = Value::object({});
            headers.set("Referer", Value(page_url));
            f.set("http_headers", headers);
            f.set("ext", Value("flv"));
            f.set("vcodec", Value("h264"));
            f.set("acodec", Value("aac"));
            formats.push_back(f);
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(uploader.value_or(video_id)));
    out.set("formats", Value(formats));
    out.set("is_live", Value(true));
    out.set("uploader", str_or_null(uploader));
    out.set("uploader_id", Value(video_id));
    auto copy_field = [&](const char* key, const char* field) {
        const Value* f = jget(*view_data, field);
        out.set(key, f ? *f : Value());
    };
    copy_field("like_count", "receivedLikeCount");
    copy_field("view_count", "viewerCount");
    out.set("thumbnail", str_or_null(turl(*view_data, "coverPhoto")));
    out.set("description", str_or_null(jstr(*view_data, "caption")));
    copy_field("timestamp", "beginTime");
    return out;
IE_END

IE_CLASS(IchinanaLiveVODIE, "17live:vod",
         R"RE(https?://(?:www\.)?17\.live/ja/vod/[^/?#]+/(?P<id>[^/?#]+))RE")
    std::string video_id = *match_id(url);
    auto data = ctx.json("https://wap-api.17app.co/api/v1/vods/" + video_id,
                         video_id);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    Value out = Value::object({});
    out.set("id", str_or_null(jstr_or_num(*data, "vodID")));
    out.set("title", str_or_null(jstr(*data, "title")));
    auto vod_url = turl(*data, "vodURL");
    auto formats = vod_url ? ctx.m3u8_formats(*vod_url, video_id)
                           : std::vector<Value>{};
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    const Value* user = jget(*data, "userInfo");
    out.set("uploader", user ? str_or_null(jstr(*user, "displayName")) : Value());
    out.set("uploader_id",
            user ? str_or_null(jstr_or_num(*user, "roomID")) : Value());
    out.set("channel", user ? str_or_null(jstr(*user, "name")) : Value());
    out.set("channel_id",
            user ? str_or_null(jstr_or_num(*user, "userID")) : Value());
    auto set_int = [&](const char* key, const char* field) {
        const Value* f = jget(*data, field);
        out.set(key, f ? ll_or_null(int_or_none(*f)) : Value());
    };
    set_int("like_count", "likeCount");
    set_int("view_count", "viewCount");
    out.set("thumbnail", str_or_null(turl(*data, "imageURL")));
    set_int("duration", "duration");
    out.set("description", str_or_null(jstr(*data, "description")));
    set_int("timestamp", "createdAt");
    return out;
IE_END

// ---- rtnews.py ----
IE_CLASS(RTNewsIE, "RTNews",
         R"RE(https?://(?:www\.)?rt\.com/[^/]+/(?:[^/]+/)?(?P<id>\d+))RE")
    std::string playlist_id = *match_id(url);
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value::Array entries;
    std::set<std::string> seen;
    static const std::regex re(R"RE(https://cdnv\.rt\.com/.*[a-f0-9]+\.mp4)RE");
    for (auto it = std::sregex_iterator(webpage->begin(), webpage->end(), re);
         it != std::sregex_iterator(); ++it) {
        std::string v_url = it->str();
        if (!seen.insert(v_url).second) continue;
        auto v_id = rx_opt(ctx, {R"RE(([a-f0-9]+)\.mp4)RE"}, v_url, "video id");
        if (!v_id) continue;
        Value entry = Value::object({});
        entry.set("id", Value(*v_id));
        entry.set("title", Value(*v_id));
        entry.set("url", Value(v_url));
        entries.push_back(entry);
    }
    SearchOpts o; o.fatal = false;
    Value out = Value::object({});
    out.set("_type", Value("playlist"));
    out.set("id", Value(playlist_id));
    out.set("entries", Value(entries));
    out.set("title", str_or_null(og_search_title(*webpage, o)));
    out.set("description", str_or_null(og_search_description(*webpage, o)));
    out.set("thumbnail", str_or_null(og_search_thumbnail(*webpage, o)));
    return out;
IE_END

IE_CLASS(RTDocumentryIE, "RTDocumentry",
         R"RE(https?://rtd\.rt\.com/(?:(?:series|shows)/[^/]+|films)/(?P<id>[^/?$&#]+))RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    // Deviation: JSON-LD reduced to title/description/thumbnail fields.
    std::optional<std::string> ld_title, ld_desc;
    if (auto ld = rx_opt(
            ctx,
            {R"RE(<script[^>]+type="application/ld\+json"[^>]*>(.+?)</script>)RE"},
            *webpage, "json-ld")) {
        if (auto parsed = parse_json_ie(*ld, video_id, nullptr, false)) {
            ld_title = jstr(*parsed, "name");
            if (!ld_title) ld_title = jstr(*parsed, "title");
            ld_desc = jstr(*parsed, "description");
        }
    }
    if (!ld_title && !ld_desc)
        throw ExtractorError("No video/audio found at the provided url.");
    auto media_str = rx_opt(
        ctx, {R"RE('Med'\s*:\s*\[\s*(\{.+)\s*\]\s*};)RE"}, *webpage, "media info");
    if (!media_str) throw RegexNotFoundError("Unable to extract media info");
    auto media = parse_json_ie(js_to_json(*media_str), video_id);
    if (!media) throw ExtractorError("Unable to parse media info");
    Value::Array formats;
    if (const Value* sources = jget(*media, "sources");
        sources && sources->is_array()) {
        for (const auto& src : sources->as_array()) {
            auto file = turl(src, "file");
            if (!file) continue;
            Value f = Value::object({});
            f.set("url", Value(*file));
            formats.push_back(f);
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("thumbnail", str_or_null(turl(*media, "image")));
    out.set("formats", Value(formats));
    out.set("title",
            str_or_null(ld_title ? ld_title : jstr(*media, "title")));
    out.set("description", str_or_null(ld_desc));
    return out;
IE_END

IE_CLASS(RTDocumentryPlaylistIE, "RTDocumentryPlaylist",
         R"RE(https?://rtd\.rt\.com/(?:series|shows)/(?P<id>[^/]+)/$)RE")
    std::string playlist_id = *match_id(url);
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value::Array entries;
    std::set<std::string> seen;
    static const std::regex re(R"RE(list-2__link\s*"\s*href="([^"]+)")RE");
    for (auto it = std::sregex_iterator(webpage->begin(), webpage->end(), re);
         it != std::sregex_iterator(); ++it) {
        std::string v_url = (*it)[1].str();
        if (v_url.find(playlist_id) == std::string::npos) continue;
        if (!seen.insert(v_url).second) continue;
        entries.push_back(
            url_result("https://rtd.rt.com" + v_url, std::string("RTDocumentry")));
    }
    Value out = Value::object({});
    out.set("_type", Value("playlist"));
    out.set("id", Value(playlist_id));
    out.set("entries", Value(entries));
    return out;
IE_END

IE_CLASS(RuptlyIE, "Ruptly",
         R"RE(https?://(?:www\.)?ruptly\.tv/[a-z]{2}/videos/(?P<id>\d+-\d+))RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto m3u8_url = rx_opt(
        ctx,
        {R"RE(preview_url"\s?:\s?"(https?://storage\.ruptly\.tv/video_projects/.+\.m3u8)")RE"},
        *webpage, "m3u8 url");
    if (!m3u8_url)
        throw ExtractorError("No video/audio found at the provided url.");
    M3u8Opts o; o.ext = "mp4";
    auto [formats, subs] = ctx.m3u8_formats_and_subtitles(*m3u8_url, video_id, o);
    SearchOpts so; so.fatal = false;
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    out.set("subtitles", subs);
    out.set("title", str_or_null(og_search_title(*webpage, so)));
    out.set("description", str_or_null(og_search_description(*webpage, so)));
    out.set("thumbnail", str_or_null(og_search_thumbnail(*webpage, so)));
    return out;
IE_END

// ---- sovietscloset.py ----
Value sovietscloset_meta(const std::string& video_id,
                         const std::string& game_name,
                         const std::optional<std::string>& category_name,
                         const Value* episode_number,
                         const std::optional<std::string>& stream_date) {
    std::string title = game_name;
    if (category_name && *category_name != "Misc")
        title += " - " + *category_name;
    if (episode_number && episode_number->truthy()) {
        auto num = int_or_none(*episode_number);
        if (num) title += " #" + std::to_string(*num);
    }
    auto timestamp = stream_date ? unified_timestamp(*stream_date) : std::nullopt;
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(title));
    Value headers = Value::object({});
    headers.set("Referer", Value("https://iframe.mediadelivery.net/"));
    out.set("http_headers", headers);
    out.set("uploader", Value("SovietWomble"));
    out.set("creator", Value("SovietWomble"));
    out.set("release_timestamp", ll_or_null(timestamp));
    out.set("timestamp", ll_or_null(timestamp));
    out.set("uploader_id", Value("SovietWomble"));
    out.set("uploader_url", Value("https://www.twitch.tv/SovietWomble"));
    out.set("was_live", Value(true));
    out.set("availability", Value("public"));
    out.set("series", Value(game_name));
    out.set("season", str_or_null(category_name));
    out.set("episode_number", episode_number ? *episode_number : Value());
    return out;
}
std::string sovietscloset_static_base(ExtractContext& ctx,
                                      const std::string& webpage) {
    std::string base =
        rx_fatal(ctx, {R"RE((/_nuxt/static/\d+))RE"}, webpage, "staticAssetsBase");
    return "https://sovietscloset.com" + base;
}

IE_CLASS(SovietsClosetIE, "SovietsCloset",
         R"RE(https?://(?:www\.)?sovietscloset\.com/video/(?P<id>[0-9]+)/?)RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string base = sovietscloset_static_base(ctx, *webpage);
    auto payload = ctx.webpage(base + "/video/" + video_id + "/payload.js",
                               video_id);
    if (!payload) throw ExtractorError("Unable to download payload");
    Value nuxt = search_nuxt_data(*payload, video_id, "__NUXT_JSONP__", true,
                                  ctx.warn);
    const Value* stream = jget(nuxt, "stream");
    if (!stream) throw ExtractorError("Unable to extract stream");
    std::string game_name;
    if (const Value* game = jget(*stream, "game"))
        game_name = jstr(*game, "name").value_or("");
    std::optional<std::string> category;
    if (const Value* sub = jget(*stream, "subcategory"))
        category = jstr(*sub, "name");
    Value meta = sovietscloset_meta(video_id, game_name, category,
                                    jget(*stream, "number"),
                                    jstr(*stream, "date"));
    meta.set("_old_archive_ids",
             Value(Value::Array{Value("sovietscloset " + video_id)}));
    return url_result(
        "https://iframe.mediadelivery.net/embed/5105/" +
            jstr_or_num(*stream, "bunnyId").value_or(""),
        std::string("BunnyCdn"), video_id, jstr(meta, "title"), true, meta);
IE_END

IE_CLASS(SovietsClosetPlaylistIE, "SovietsClosetPlaylist",
         R"RE(https?://(?:www\.)?sovietscloset\.com/(?P<id>[^#?]+))RE")
    std::string playlist_id = *match_id(url);
    if (!playlist_id.empty() && playlist_id.back() == '/') playlist_id.pop_back();
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string base = sovietscloset_static_base(ctx, *webpage);
    auto payload = ctx.webpage(base + "/payload.js", playlist_id);
    if (!payload) throw ExtractorError("Unable to download payload");
    Value nuxt = search_nuxt_data(*payload, playlist_id, "__NUXT_JSONP__", true,
                                  ctx.warn);
    const Value* games = jget(nuxt, "games");
    if (!games || !games->is_array())
        throw ExtractorError("Unable to extract games");
    std::string lower_id = playlist_id;
    std::transform(lower_id.begin(), lower_id.end(), lower_id.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    std::string game_slug = lower_id;
    std::string category_slug = "misc";
    if (size_t slash = lower_id.find('/'); slash != std::string::npos) {
        game_slug = lower_id.substr(0, slash);
        category_slug = lower_id.substr(slash + 1);
    }
    const Value* game = nullptr;
    for (const auto& g : games->as_array()) {
        std::string slug = jstr(g, "slug").value_or("");
        std::transform(slug.begin(), slug.end(), slug.begin(),
                       [](unsigned char c) { return std::tolower(c); });
        if (slug == game_slug) { game = &g; break; }
    }
    if (!game) throw ExtractorError("Unable to extract game");
    const Value* categories = jget(*game, "subcategories");
    if (!categories || !categories->is_array() || categories->as_array().empty())
        throw ExtractorError("Unable to extract categories");
    const Value* category = &categories->as_array()[0];
    for (const auto& cat : categories->as_array()) {
        std::string slug = jstr(cat, "slug").value_or("");
        std::transform(slug.begin(), slug.end(), slug.begin(),
                       [](unsigned char c) { return std::tolower(c); });
        if (slug == category_slug) { category = &cat; break; }
    }
    std::string found_slug = jstr(*category, "slug").value_or("");
    std::transform(found_slug.begin(), found_slug.end(), found_slug.begin(),
                   [](unsigned char c) { return std::tolower(c); });
    if (!found_slug.empty()) category_slug = found_slug;
    std::string playlist_title = jstr(*game, "name").value_or(game_slug);
    if (category_slug != "misc")
        playlist_title += " - " + jstr(*category, "name").value_or(category_slug);
    Value::Array entries;
    if (const Value* streams = jget(*category, "streams");
        streams && streams->is_array()) {
        int index = 0;
        for (const auto& stream : streams->as_array()) {
            ++index;
            std::string stream_id = jstr_or_num(stream, "id").value_or("");
            Value entry = url_result("https://sovietscloset.com/video/" +
                                         stream_id,
                                     std::string("SovietsCloset"));
            Value number(index);
            Value meta = sovietscloset_meta(
                stream_id, jstr(*game, "name").value_or(""),
                jstr(*category, "name"), &number, jstr(stream, "date"));
            for (const auto& [k, v] : meta.as_object()) entry.set(k, v);
            entries.push_back(entry);
        }
    }
    return playlist_result(Value(entries), playlist_id, playlist_title);
IE_END

}  // namespace

void register_group56_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<MySpaceIE>());
    out.push_back(std::make_shared<MySpaceAlbumIE>());
    out.push_back(std::make_shared<IchinanaLiveClipIE>());
    out.push_back(std::make_shared<IchinanaLiveIE>());
    out.push_back(std::make_shared<IchinanaLiveVODIE>());
    out.push_back(std::make_shared<RTNewsIE>());
    out.push_back(std::make_shared<RTDocumentryPlaylistIE>());
    out.push_back(std::make_shared<RTDocumentryIE>());
    out.push_back(std::make_shared<RuptlyIE>());
    out.push_back(std::make_shared<SovietsClosetIE>());
    out.push_back(std::make_shared<SovietsClosetPlaylistIE>());
}

}  // namespace ytdlp
