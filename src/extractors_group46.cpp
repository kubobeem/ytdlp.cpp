// Site extractors, group 46. See extractors_group46.hpp.
#include "extractors_group46.hpp"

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

// ---- youtube/_mistakes.py ----
IE_CLASS(YoutubeTruncatedURLIE, "YoutubeTruncatedURL",
         R"RE((?:https?://)?(?:\w+\.)?[yY][oO][uU][tT][uU][bB][eE](?:-nocookie)?\.com/(?:watch\?(?:feature=[a-z_]+|annotation_id=annotation_[^&]+|x-yt-cl=[0-9]+|hl=[^&]*|t=[0-9]+)?|attribution_link\?a=[^&]+)$)RE")
    (void)url;
    (void)ctx;
    throw ExtractorError(
        "Did you forget to quote the URL? Remember that & is a meta "
        "character in most shells, so you want to put the URL in quotes, "
        "like  yt-dlp "
        "\"https://www.youtube.com/watch?feature=foo&v=YE7VzlLtp-4\" "
        " or simply  yt-dlp YE7VzlLtp-4  .", true);
IE_END

IE_CLASS(YoutubeTruncatedIDIE, "YoutubeTruncatedID",
         R"RE(https?://(?:www\.)?youtube\.com/watch\?v=(?P<id>[0-9A-Za-z_-]{1,10})$)RE")
    auto matched_id = match_id(url);
    if (!matched_id) throw UnsupportedError(url);
    throw ExtractorError("Incomplete YouTube ID " + *matched_id + ". URL " + url +
                         " looks truncated.", true);
IE_END

// ---- youtube/_clip.py ----
// Deviation: Python _extract_webpage (ytcfg/innertube) is approximated by
// parsing ytInitialData JSON from the webpage directly.
IE_CLASS(YoutubeClipIE, "YoutubeClip",
         R"RE(https?://(?:www\.)?youtube\.com/clip/(?P<id>[^/?#]+))RE")
    auto matched_clip_id = match_id(url);
    if (!matched_clip_id) throw UnsupportedError(url);
    std::string clip_id = *matched_clip_id;
    auto webpage = ctx.webpage(url, clip_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto data = search_json(R"RE(var\s+ytInitialData\s*=)RE", *webpage, "ytInitialData",
                            clip_id, "", R"RE({(?s:.+)})RE", false, Value(), nullptr,
                            ctx.warn);
    std::optional<std::string> video_id;
    if (data.is_object()) {
        const Value* endpoint = jget(data, "currentVideoEndpoint");
        const Value* watch = endpoint ? jget(*endpoint, "watchEndpoint") : nullptr;
        if (watch) video_id = jstr(*watch, "videoId");
    }
    if (!video_id || video_id->empty())
        throw ExtractorError("Unable to find video ID");
    // Upstream path only: engagementPanels -> ... ->
    // clipSectionRenderer -> clipAttributionRenderer -> ... ->
    // loopCommand. A loopCommand elsewhere in the tree is not clip data.
    std::optional<Value> clip_data;
    std::function<void(const Value&, const char*, std::vector<const Value*>&)>
        collect_key = [&](const Value& v, const char* key,
                          std::vector<const Value*>& out) {
        if (v.is_object()) {
            if (const Value* hit = jget(v, key)) out.push_back(hit);
            for (const auto& [k, value] : v.as_object())
                collect_key(value, key, out);
        } else if (v.is_array()) {
            for (const auto& value : v.as_array()) collect_key(value, key, out);
        }
    };
    if (const Value* panels = jget(data, "engagementPanels")) {
        std::vector<const Value*> sections, attributions, loops;
        collect_key(*panels, "clipSectionRenderer", sections);
        for (const Value* section : sections) {
            attributions.clear();
            collect_key(*section, "clipAttributionRenderer", attributions);
            for (const Value* attribution : attributions) {
                loops.clear();
                collect_key(*attribution, "loopCommand", loops);
                if (!loops.empty()) { clip_data = *loops.front(); break; }
            }
            if (clip_data) break;
        }
    }
    Value out = Value::object({});
    out.set("_type", Value("url_transparent"));
    out.set("url", Value("https://www.youtube.com/watch?v=" + *video_id));
    out.set("ie_key", Value("Youtube"));
    out.set("id", Value(clip_id));
    out.set("media_type", Value("clip"));
    const Value* start = clip_data ? jget(*clip_data, "startTimeMs") : nullptr;
    const Value* end = clip_data ? jget(*clip_data, "endTimeMs") : nullptr;
    auto start_ms = start ? int_or_none(*start) : std::nullopt;
    auto end_ms = end ? int_or_none(*end) : std::nullopt;
    if (!start_ms || !end_ms)
        throw ExtractorError("Unable to extract clip data");
    out.set("section_start", Value(*start_ms / 1000.0));
    out.set("section_end", Value(*end_ms / 1000.0));
    Value::Array sort_fields;
    for (const char* f : {"proto:https", "quality", "res", "fps", "hdr:12", "source",
                          "vcodec", "channels", "acodec", "lang"})
        sort_fields.push_back(Value(f));
    out.set("_format_sort_fields", Value(sort_fields));
    return out;
IE_END

// ---- eggs.py ----
// Deviation: API headers (deviceId etc.) cannot be sent via fetcher.
Value eggs_music_info(const Value& data) {
    if (auto yt_url = turl(data, "youtubeUrl"))
        return url_result(*yt_url, std::string("Youtube"));
    auto artist_name = jstr(data, "artist") ;
    const Value* artist = jget(data, "artist");
    std::optional<std::string> artist_slug =
        artist ? jstr(*artist, "artistName") : std::nullopt;
    (void)artist_name;
    auto music_id = jstr_or_num(data, "musicId");
    Value out = Value::object({});
    out.set("id", str_or_null(music_id));
    out.set("vcodec", Value("none"));
    if (artist_slug && music_id)
        out.set("webpage_url",
                Value("https://eggs.mu/artist/" + *artist_slug + "/song/" + *music_id));
    else
        out.set("webpage_url", Value());
    out.set("extractor_key", Value("Eggs"));
    out.set("extractor", Value("eggs:single"));
    out.set("title", str_or_null(jstr(data, "musicTitle")));
    out.set("url", str_or_null(turl(data, "musicDataPath")));
    out.set("uploader", artist ? str_or_null(jstr(*artist, "displayName")) : Value());
    out.set("uploader_id",
            artist ? str_or_null(jstr_or_num(*artist, "artistId")) : Value());
    out.set("thumbnail", str_or_null(turl(data, "imageDataPath")));
    const Value* plays = jget(data, "numberOfMusicPlays");
    out.set("view_count", plays ? ll_or_null(int_or_none(*plays)) : Value());
    const Value* likes = jget(data, "numberOfLikes");
    out.set("like_count", likes ? ll_or_null(int_or_none(*likes)) : Value());
    const Value* comments = jget(data, "numberOfComments");
    out.set("comment_count", comments ? ll_or_null(int_or_none(*comments)) : Value());
    Value::Array composers;
    if (auto composer = jstr(data, "composer")) composers.push_back(Value(*composer));
    out.set("composers", Value(composers));
    Value::Array tags;
    if (const Value* tag_list = jget(data, "tags");
        tag_list && tag_list->is_array()) {
        for (const auto& tag : tag_list->as_array())
            if (tag.is_string()) tags.push_back(tag);
    }
    out.set("tags", Value(tags));
    if (auto release = jstr(data, "releaseDate"))
        out.set("timestamp", ll_or_null(parse_iso8601(*release)));
    out.set("artist", artist ? str_or_null(jstr(*artist, "displayName")) : Value());
    return out;
}

IE_CLASS(EggsIE, "Eggs", R"RE(https?://eggs\.mu/artist/[^/?#]+/song/(?P<id>[\da-f-]+))RE")
    std::string song_id = *match_id(url);
    auto json_data = ctx.json("https://app-front-api.eggs.mu/v1/musics/" + song_id, song_id);
    if (!json_data) throw ExtractorError("Unable to download JSON metadata");
    return eggs_music_info(*json_data);
IE_END

IE_CLASS(EggsArtistIE, "EggsArtist", R"RE(https?://eggs\.mu/artist/(?P<id>\w+)/?(?:[?#&]|$))RE")
    std::string artist_id = *match_id(url);
    auto artist_data =
        ctx.json("https://app-front-api.eggs.mu/v1/artists/" + artist_id, artist_id);
    auto song_data = ctx.json(
        "https://app-front-api.eggs.mu/v1/artists/" + artist_id + "/musics", artist_id);
    Value::Array entries;
    if (song_data) {
        if (const Value* data = jget(*song_data, "data");
            data && data->is_array()) {
            for (const auto& song : data->as_array())
                if (song.is_object()) entries.push_back(eggs_music_info(song));
        }
    }
    Value extra = Value::object({});
    if (artist_data) {
        extra.set("description", str_or_null(jstr(*artist_data, "profile")));
        extra.set("thumbnail", str_or_null(turl(*artist_data, "imageDataPath")));
    }
    std::optional<std::string> title =
        artist_data ? jstr(*artist_data, "displayName") : std::nullopt;
    return playlist_result(Value(entries), artist_id, title, std::nullopt, false, extra);
IE_END

// ---- redtube.py ----
// Deviation: _search_json_ld approximated (og/title fallback only).
IE_CLASS(RedTubeIE, "RedTube",
         R"RE(https?://(?:(?:\w+\.)?redtube\.com(?:\.br)?/|embed\.redtube\.com/\?.*?\bid=)(?P<id>[0-9]+))RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage("https://www.redtube.com/" + video_id, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    if (webpage->find("video-deleted-info") != std::string::npos ||
        webpage->find(">This video has been removed") != std::string::npos)
        throw ExtractorError("Video " + video_id + " has been removed");
    if (webpage->find("private_video_text") != std::string::npos ||
        webpage->find(">This video is private") != std::string::npos ||
        webpage->find(">Send a friend request to its owner to be able to view it") !=
            std::string::npos)
        throw ExtractorError("Video " + video_id + " is private");
    std::optional<std::string> title = og_search_title(*webpage);
    if (!title)
        title = rx_opt(ctx,
                       {R"RE((?:videoTitle|title)\s*:\s*(["'])(.+?)\1)RE"},
                       *webpage, "title", "2");
    Value::Array formats;
    if (auto sources_text = rx_opt(ctx, {R"RE(sources\s*:\s*({.+?}))RE"}, *webpage,
                                   "source")) {
        auto sources = parse_json_ie(*sources_text, video_id, nullptr, false, "", true);
        if (sources && sources->is_object()) {
            for (const auto& [format_id, format_url] : sources->as_object()) {
                if (!format_url.is_string() || format_url.as_string().empty()) continue;
                Value format = Value::object({});
                format.set("url", format_url);
                format.set("format_id", Value(format_id));
                format.set("height", ll_or_null(str_to_int(format_id)));
                formats.push_back(format);
            }
        }
    }
    if (auto medias_text = rx_opt(ctx, {R"RE(mediaDefinition["']?\s*:\s*(\[.+?}\s*\]))RE"},
                                  *webpage, "media definitions")) {
        auto medias = parse_json_ie(*medias_text, video_id, nullptr, false, "", true);
        if (medias && medias->is_array()) {
            for (const auto& media : medias->as_array()) {
                if (!media.is_object()) continue;
                auto format_url = jstr(media, "videoUrl");
                if (!format_url) continue;
                auto joined = urljoin("https://www.redtube.com", *format_url);
                if (!joined) continue;
                std::string format_id = jstr_or_num(media, "format").value_or("");
                std::string quality = jstr_or_num(media, "quality").value_or("");
                std::vector<Value> more_media;
                if (format_id == "hls" || (format_id == "mp4" && quality.empty())) {
                    auto downloaded = ctx.json(*joined, video_id, false);
                    if (downloaded && downloaded->is_array())
                        for (const auto& m : downloaded->as_array()) more_media.push_back(m);
                } else {
                    more_media.push_back(media);
                }
                for (const auto& m : more_media) {
                    auto media_url = turl(m, "videoUrl");
                    if (!media_url) continue;
                    std::string m_format = jstr_or_num(m, "format").value_or("");
                    auto ext = determine_ext(*media_url, std::nullopt);
                    if (m_format == "hls" || (ext && *ext == "m3u8")) {
                        M3u8Opts o;
                        o.ext = "mp4";
                        o.m3u8_id = m_format.empty() ? "hls" : m_format;
                        o.fatal = false;
                        for (auto& f : ctx.m3u8_formats(*media_url, video_id, o))
                            formats.push_back(f);
                        continue;
                    }
                    std::string m_quality = jstr_or_num(m, "quality").value_or("");
                    Value format = Value::object({});
                    format.set("url", Value(*media_url));
                    format.set("ext", Value("mp4"));
                    format.set("format_id", Value(m_quality));
                    format.set("height", ll_or_null(str_to_int(m_quality)));
                    formats.push_back(format);
                }
            }
        }
    }
    if (formats.empty()) {
        std::string video_url = rx_fatal(
            ctx, {R"RE(<source src="(.+?)" type="video/mp4">)RE"}, *webpage, "video URL");
        Value format = Value::object({});
        format.set("url", Value(video_url));
        format.set("ext", Value("mp4"));
        formats.push_back(format);
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(title));
    out.set("ext", Value("mp4"));
    out.set("thumbnail", str_or_null(og_search_thumbnail(*webpage)));
    auto upload = rx_opt(ctx, {R"RE(<span[^>]+>(?:ADDED|Published on) ([^<]+)<)RE"},
                         *webpage, "upload date");
    out.set("upload_date", upload ? str_or_null(unified_strdate(*upload)) : Value());
    SearchOpts o;
    o.fatal = false;
    auto duration_text = og_search_property({"video:duration"}, *webpage, std::nullopt, o);
    if (!duration_text)
        duration_text = rx_opt(ctx, {R"RE(videoDuration\s*:\s*(\d+))RE"}, *webpage,
                               "duration");
    out.set("duration",
            duration_text ? ll_or_null(str_to_int(*duration_text)) : Value());
    auto views = rx_opt(ctx,
                        {R"RE(<div[^>]*>Views</div>\s*<div[^>]*>\s*([\d,.]+))RE",
                         R"RE(<span[^>]*>VIEWS</span>\s*</td>\s*<td>\s*([\d,.]+))RE",
                         R"RE(<span[^>]+\bclass=["']video_view_count[^>]*>\s*([\d,.]+))RE"},
                        *webpage, "view count");
    out.set("view_count", views ? ll_or_null(str_to_int(*views)) : Value());
    out.set("age_limit", Value(18));
    out.set("formats", Value(formats));
    return out;
IE_END

// ---- sverigesradio.py ----
Value sverigesradio_extract(ExtractContext& ctx, const std::string& url,
                            const std::string& audio_type,
                            std::optional<std::string> audio_id,
                            const std::optional<std::string>& slug) {
    if (!audio_id) {
        auto webpage = ctx.webpage(url, slug);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        if (auto button = get_element_html_by_class("audio-button", *webpage)) {
            Value attrs = extract_attributes(*button);
            std::string data_id = attrs.get_string("data-audio-id", "");
            if (data_id.empty()) data_id = attrs.get_string("data-publication-id", "");
            if (!data_id.empty()) audio_id = data_id;
        }
        if (!audio_id) {
            auto gtm = get_element_by_id("gtm-metadata", *webpage);
            if (gtm) {
                auto parsed = parse_json_ie(*gtm, slug.value_or(""));
                if (parsed) audio_id = jstr_or_num(*parsed, "pageId");
            }
        }
        if (!audio_id) throw ExtractorError("Unable to extract audio id");
    }
    const std::string base = "https://sverigesradio.se/sida/playerajax/";
    auto metadata = ctx.json(base + "audiometadata?id=" + *audio_id + "&type=" + audio_type,
                             *audio_id);
    if (!metadata) throw ExtractorError("Unable to download JSON metadata");
    Value item = Value::object({});
    if (const Value* items = jget(*metadata, "items");
        items && items->is_array() && !items->as_array().empty())
        item = items->as_array()[0];
    static const std::map<long long, long long> kCodingAbr = {
        {5, 128}, {11, 192}, {12, 32}, {13, 96}};
    Value::Array formats;
    std::set<std::string> seen_urls;
    for (const char* quality : {"low", "medium", "high"}) {
        auto audio_data = ctx.json(base + "getaudiourl?id=" + *audio_id +
                                       "&type=" + audio_type + "&format=iis&quality=" +
                                       quality,
                                   *audio_id, false);
        if (!audio_data) continue;
        auto audio_url = jstr(*audio_data, "audioUrl");
        if (!audio_url || seen_urls.count(*audio_url)) continue;
        seen_urls.insert(*audio_url);
        auto ext = determine_ext(*audio_url, std::nullopt);
        const Value* coding = jget(*audio_data, "codingFormat");
        std::optional<long long> abr;
        if (auto bitrate = rx_opt(ctx, {R"RE(_a(\d+)\.m4a)RE"}, *audio_url,
                                  "audio bitrate"))
            abr = str_to_int(*bitrate);
        if (!abr && coding) {
            auto code = int_or_none(*coding);
            if (code && kCodingAbr.count(*code)) abr = kCodingAbr.at(*code);
        }
        Value format = Value::object({});
        format.set("abr", ll_or_null(abr));
        format.set("acodec",
                   ext && *ext == "mp3" ? Value("mp3")
                   : ext && *ext == "m4a" ? Value("aac") : Value());
        format.set("ext", str_or_null(ext));
        format.set("format_id",
                   coding ? str_or_null(jstr_or_num(*audio_data, "codingFormat")) : Value());
        format.set("vcodec", Value("none"));
        format.set("url", Value(*audio_url));
        formats.push_back(format);
    }
    Value out = Value::object({});
    out.set("id", Value(*audio_id));
    out.set("formats", Value(formats));
    out.set("title", str_or_null(jstr(item, "subtitle")));
    out.set("series", str_or_null(jstr(item, "title")));
    const Value* duration = jget(item, "duration");
    out.set("duration", duration ? ll_or_null(int_or_none(*duration)) : Value());
    out.set("thumbnail", str_or_null(turl(item, "displayimageurl")));
    out.set("description", str_or_null(jstr(item, "description")));
    return out;
}

IE_CLASS(SverigesRadioPublicationIE, "SverigesRadioPublication",
         R"RE(https?://(?:www\.)?sverigesradio\.se/(?:sida/)?(?:artikel|gruppsida)(?:\.aspx\?.*?\bartikel=(?P<id>[0-9]+)|/(?P<slug>[\w-]+)))RE")
    auto groups = match_valid_url(url).first;
    std::optional<std::string> audio_id;
    if (groups.count("id")) audio_id = groups["id"];
    std::optional<std::string> slug;
    if (groups.count("slug")) slug = groups["slug"];
    return sverigesradio_extract(ctx, url, "publication", audio_id, slug);
IE_END

IE_CLASS(SverigesRadioEpisodeIE, "SverigesRadioEpisode",
         R"RE(https?://(?:www\.)?sverigesradio\.se/(?:sida/)?avsnitt/(?:(?P<id>\d+)|(?P<slug>[\w-]+))(?:$|[#?]))RE")
    auto groups = match_valid_url(url).first;
    std::optional<std::string> audio_id;
    if (groups.count("id")) audio_id = groups["id"];
    std::optional<std::string> slug;
    if (groups.count("slug")) slug = groups["slug"];
    return sverigesradio_extract(ctx, url, "episode", audio_id, slug);
IE_END

// ---- packtpub.py ----
// Deviation: login token cannot be sent (Authorization header); locked
// videos surface as download failure instead of login-required.
IE_CLASS(PacktPubIE, "PacktPub",
         R"RE(https?://(?:(?:www\.)?packtpub\.com/mapt|subscription\.packtpub\.com)/video/[^/]+/(?P<course_id>\d+)/(?P<chapter_id>[^/]+)/(?P<id>[^/]+)(?:/(?P<display_id>[^/?&#]+))?)RE")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups["id"];
    auto json_data = ctx.json("https://services.packtpub.com/products-v1/products/" +
                                  groups["course_id"] + "/" + groups["chapter_id"] + "/" +
                                  video_id,
                              video_id);
    if (!json_data) throw ExtractorError("Unable to download JSON metadata");
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("url", str_or_null(jstr(*json_data, "data")));
    out.set("title", Value(groups.count("display_id") ? groups["display_id"] : video_id));
    return out;
IE_END

IE_CLASS(PacktPubCourseIE, "PacktPubCourse",
         R"RE((?P<url>https?://(?:(?:www\.)?packtpub\.com/mapt|subscription\.packtpub\.com)/video/[^/]+/(?P<id>\d+)))RE")
    auto groups = match_valid_url(url).first;
    std::string course_url = groups["url"];
    std::string course_id = groups["id"];
    const std::string static_base = "https://static.packt-cdn.com/products/";
    auto course = ctx.json(static_base + course_id + "/toc", course_id);
    if (!course) throw ExtractorError("Unable to download JSON metadata");
    auto metadata = ctx.json(static_base + course_id + "/summary", course_id, false);
    Value::Array entries;
    const Value* chapters = jget(*course, "chapters");
    if (chapters && chapters->is_array()) {
        int chapter_num = 0;
        for (const auto& chapter : chapters->as_array()) {
            ++chapter_num;
            auto chapter_id = jstr_or_num(chapter, "id");
            const Value* sections = jget(chapter, "sections");
            if (!chapter_id || !sections || !sections->is_array()) continue;
            for (const auto& section : sections->as_array()) {
                auto section_id = jstr_or_num(section, "id");
                if (!section_id || jstr(section, "contentType").value_or("") != "video")
                    continue;
                Value entry = Value::object({});
                entry.set("_type", Value("url_transparent"));
                entry.set("url", Value(course_url + "/" + *chapter_id + "/" + *section_id));
                std::optional<std::string> section_title;
                if (auto t = jstr(section, "title")) {
                    std::string trimmed = trim(*t);
                    if (!trimmed.empty()) section_title = trimmed;
                }
                entry.set("title", str_or_null(section_title));
                if (auto summary = jstr(section, "summary"))
                    entry.set("description", str_or_null(clean_html(*summary)));
                if (metadata) {
                    entry.set("thumbnail", str_or_null(jstr(*metadata, "coverImage")));
                    if (auto published = jstr(*metadata, "publicationDate"))
                        entry.set("timestamp", ll_or_null(unified_timestamp(*published)));
                }
                entry.set("ie_key", Value("PacktPub"));
                entry.set("chapter", str_or_null(jstr(chapter, "title")));
                entry.set("chapter_number", Value(chapter_num));
                entry.set("chapter_id", Value(*chapter_id));
                entries.push_back(entry);
            }
        }
    }
    std::optional<std::string> title =
        metadata ? jstr(*metadata, "title") : std::nullopt;
    std::optional<std::string> description;
    if (metadata) {
        if (auto about = jstr(*metadata, "about")) description = clean_html(*about);
    }
    return playlist_result(Value(entries), course_id, title, description);
IE_END

}  // namespace

void register_group46_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<YoutubeTruncatedURLIE>());
    out.push_back(std::make_shared<YoutubeTruncatedIDIE>());
    out.push_back(std::make_shared<YoutubeClipIE>());
    out.push_back(std::make_shared<EggsIE>());
    out.push_back(std::make_shared<EggsArtistIE>());
    out.push_back(std::make_shared<RedTubeIE>());
    out.push_back(std::make_shared<SverigesRadioPublicationIE>());
    out.push_back(std::make_shared<SverigesRadioEpisodeIE>());
    out.push_back(std::make_shared<PacktPubIE>());
    out.push_back(std::make_shared<PacktPubCourseIE>());
}

}  // namespace ytdlp
