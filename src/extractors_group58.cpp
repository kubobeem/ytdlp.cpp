// Site extractors, group 58. See extractors_group58.hpp.
#include "extractors_group58.hpp"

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

// ---- opencast.py ----
const char* kOpencastInstances =
    R"RE(opencast\.informatik\.kit\.edu|electures\.uni-muenster\.de|oc-presentation\.ltcc\.tuwien\.ac\.at|medien\.ph-noe\.ac\.at|oc-video\.ruhr-uni-bochum\.de|oc-video1\.ruhr-uni-bochum\.de|opencast\.informatik\.uni-goettingen\.de|heicast\.uni-heidelberg\.de|opencast\.hawk\.de:8080|opencast\.hs-osnabrueck\.de|video[0-9]+\.virtuos\.uni-osnabrueck\.de|opencast\.uni-koeln\.de|media\.opencast\.hochschule-rhein-waal\.de|matterhorn\.dce\.harvard\.edu|hs-harz\.opencast\.uni-halle\.de|videocampus\.urz\.uni-leipzig\.de|media\.uct\.ac\.za|vid\.igb\.illinois\.edu|cursosabertos\.c3sl\.ufpr\.br|mcmedia\.missioncollege\.org|clases\.odon\.edu\.uy|oc-p\.uni-jena\.de)RE";
const char* kOpencastUuid =
    R"RE([\da-fA-F]{8}-[\da-fA-F]{4}-[\da-fA-F]{4}-[\da-fA-F]{4}-[\da-fA-F]{12})RE";

Value opencast_parse(ExtractContext& ctx, const Value& video) {
    std::string video_id = jstr_or_num(video, "id").value_or("");
    if (video_id.empty()) throw ExtractorError("Video id was not found");
    Value::Array formats;
    std::vector<Value> tracks;
    if (const Value* media = jget(video, "media")) {
        if (const Value* track = jget(*media, "track")) {
            if (track->is_array())
                tracks = track->as_array();
            else if (track->is_object())
                tracks.push_back(*track);
        }
    }
    for (const auto& track : tracks) {
        auto href = turl(track, "url");
        if (!href) continue;
        std::string ext = determine_ext(*href, std::nullopt).value_or("");
        std::string transport = jstr(track, "transport").value_or("");
        if (transport == "DASH" || ext == "mpd") {
            ManifestOpts o; o.mpd_id = "dash"; o.fatal = false;
            for (auto& f : ctx.mpd_formats(*href, video_id, o))
                formats.push_back(f);
        } else if (transport == "HLS" || ext == "m3u8") {
            M3u8Opts o; o.m3u8_id = "hls"; o.fatal = false;
            for (auto& f : ctx.m3u8_formats(*href, video_id, o))
                formats.push_back(f);
        } else if (transport == "HDS" || ext == "f4m") {
            ManifestOpts o; o.fatal = false;
            for (auto& f : ctx.f4m_formats(*href, video_id, o))
                formats.push_back(f);
        } else if (transport == "SMOOTH") {
            ManifestOpts o; o.fatal = false;
            for (auto& f : ctx.ism_formats(*href, video_id, o))
                formats.push_back(f);
        } else if (ext == "smil") {
            ManifestOpts o; o.fatal = false;
            for (auto& f : ctx.smil_formats(*href, video_id, o))
                formats.push_back(f);
        } else {
            const Value* video_obj = jget(track, "video");
            const Value* audio_obj = jget(track, "audio");
            Value f = Value::object({});
            f.set("url", Value(*href));
            f.set("ext", ext.empty() ? Value() : Value(ext));
            f.set("format_note", str_or_null(jstr(track, "transport")));
            f.set("resolution",
                  video_obj ? str_or_null(jstr(*video_obj, "resolution"))
                            : Value());
            const Value* fps = video_obj ? jget(*video_obj, "framerate") : nullptr;
            f.set("fps", fps ? ll_or_null(int_or_none(*fps)) : Value());
            const Value* vbr = video_obj ? jget(*video_obj, "bitrate") : nullptr;
            f.set("vbr", vbr ? ll_or_null(int_or_none(*vbr, 1000)) : Value());
            std::optional<std::string> vcodec;
            if (video_obj) {
                if (const Value* encoder = jget(*video_obj, "encoder"))
                    vcodec = jstr(*encoder, "type");
            } else {
                vcodec = "none";
            }
            f.set("vcodec", str_or_null(vcodec));
            const Value* abr = audio_obj ? jget(*audio_obj, "bitrate") : nullptr;
            f.set("abr", abr ? ll_or_null(int_or_none(*abr, 1000)) : Value());
            const Value* asr =
                audio_obj ? jget(*audio_obj, "samplingrate") : nullptr;
            f.set("asr", asr ? ll_or_null(int_or_none(*asr)) : Value());
            std::optional<std::string> acodec;
            if (audio_obj) {
                if (const Value* encoder = jget(*audio_obj, "encoder"))
                    acodec = jstr(*encoder, "type");
            } else {
                acodec = "none";
            }
            f.set("acodec", str_or_null(acodec));
            if (transport == "RTMP") {
                auto app = rx_opt(
                    ctx, {R"RE((?:rtmp://[^/]+/(?P<app>[^/]+))/(?P<ext>.+):(?P<playpath>.+))RE"},
                    *href, "app", "app");
                auto rtmp_ext = rx_opt(
                    ctx, {R"RE((?:rtmp://[^/]+/(?P<app>[^/]+))/(?P<ext>.+):(?P<playpath>.+))RE"},
                    *href, "ext", "ext");
                auto playpath = rx_opt(
                    ctx, {R"RE((?:rtmp://[^/]+/(?P<app>[^/]+))/(?P<ext>.+):(?P<playpath>.+))RE"},
                    *href, "playpath", "playpath");
                if (!app || !rtmp_ext || !playpath) continue;
                f.set("app", Value(*app));
                f.set("ext", Value(*rtmp_ext));
                f.set("play_path", Value(*rtmp_ext + ":" + *playpath));
                f.set("rtmp_live", Value(true));
                f.set("preference", Value(-2));
            }
            formats.push_back(f);
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", Value(formats));
    out.set("title", str_or_null(jstr(video, "title")));
    out.set("series", str_or_null(jstr(video, "seriestitle")));
    out.set("series_id", str_or_null(jstr_or_num(video, "series")));
    std::optional<std::string> creator;
    if (const Value* creators = jget(video, "creators")) {
        if (const Value* c = jget(*creators, "creator")) {
            if (c->is_string()) creator = c->as_string();
            else if (c->is_array() && !c->as_array().empty() &&
                     c->as_array()[0].is_string())
                creator = c->as_array()[0].as_string();
        }
    }
    out.set("creator", str_or_null(creator));
    auto start = jstr(video, "start");
    out.set("timestamp", start ? ll_or_null(parse_iso8601(*start)) : Value());
    std::optional<std::string> thumbnail;
    if (const Value* attachments = jget(video, "attachments")) {
        if (const Value* attachment = jget(*attachments, "attachment")) {
            if (attachment->is_array() && !attachment->as_array().empty())
                thumbnail = turl(attachment->as_array()[0], "url");
            else if (attachment->is_object())
                thumbnail = turl(*attachment, "url");
        }
    }
    out.set("thumbnail", str_or_null(thumbnail));
    return out;
}

IE_CLASS(OpencastIE, "Opencast",
         std::string(R"RE(https?://(?P<host>)RE") + kOpencastInstances +
             R"RE()/(?:paella[0-9]*/ui/watch\.html\?(?:[^#]+&)?id=(?P<id>)RE" +
             kOpencastUuid + "))")
    auto [named, groups] = match_valid_url(url);
    std::string host = named["host"];
    std::string video_id = named["id"];
    auto response = ctx.json("https://" + host + "/search/episode.json?id=" +
                                 video_id,
                             video_id);
    if (!response) throw ExtractorError("Unable to download JSON metadata");
    const Value* package = nullptr;
    if (const Value* results = jget(*response, "search-results")) {
        if (const Value* result = jget(*results, "result")) {
            if (result->is_object())
                package = jget(*result, "mediapackage");
            else if (result->is_array() && !result->as_array().empty())
                package = jget(result->as_array()[0], "mediapackage");
        }
    }
    if (!package) {
        if (const Value* result = jget(*response, "result")) {
            if (result->is_array() && !result->as_array().empty())
                package = jget(result->as_array()[0], "mediapackage");
        }
    }
    Value empty = Value::object({});
    return opencast_parse(ctx, package ? *package : empty);
IE_END

IE_CLASS(OpencastPlaylistIE, "OpencastPlaylist",
         std::string(R"RE(https?://(?P<host>)RE") + kOpencastInstances +
             R"RE()(?:/engage/ui/index\.html\?(?:[^#]+&)?epFrom=|/ltitools/index\.html\?(?:[^#]+&)?series=)(?P<id>)RE" +
             kOpencastUuid + ")")
    auto [named, groups] = match_valid_url(url);
    std::string host = named["host"];
    std::string video_id = named["id"];
    auto response = ctx.json("https://" + host + "/search/episode.json?sid=" +
                                 video_id,
                             video_id);
    if (!response) throw ExtractorError("Unable to download JSON metadata");
    Value::Array entries;
    const Value* results = jget(*response, "search-results");
    const Value* result = results ? jget(*results, "result") : nullptr;
    std::vector<Value> episodes;
    if (result) {
        if (result->is_array()) episodes = result->as_array();
        else if (result->is_object()) episodes.push_back(*result);
    }
    for (const auto& episode : episodes) {
        if (const Value* package = jget(episode, "mediapackage"))
            entries.push_back(opencast_parse(ctx, *package));
    }
    std::optional<std::string> title;
    if (!entries.empty()) title = jstr(entries[0], "series");
    return playlist_result(Value(entries), video_id, title);
IE_END

// ---- puhutv.py ----
IE_CLASS(PuhuTVIE, "puhutv", R"RE(https?://(?:www\.)?puhutv\.com/(?P<id>[^/?#&]+)-izle)RE")
    std::string display_id = *match_id(url);
    auto info_data = ctx.json(
        urljoin(url, "/api/slug/" + display_id + "-izle").value_or(url),
        display_id);
    if (!info_data) throw ExtractorError("Unable to download JSON metadata");
    const Value* info = jget(*info_data, "data");
    if (!info) throw ExtractorError("Unable to extract info");
    std::string video_id = jstr_or_num(*info, "id").value_or("");
    const Value* show = jget(*info, "title");
    Value empty = Value::object({});
    if (!show || !show->is_object()) show = &empty;
    std::string title = jstr(*info, "name").value_or(jstr(*show, "name").value_or(""));
    if (auto display_name = jstr(*info, "display_name"))
        title += " " + *display_name;
    auto videos_data = ctx.json(
        "https://puhutv.com/api/assets/" + video_id + "/videos", display_id);
    if (!videos_data) throw ExtractorError("Unable to download JSON metadata");
    Value::Array formats;
    std::set<std::string> seen_urls;
    const Value* videos_obj = jget(*videos_data, "data");
    const Value* videos = videos_obj ? jget(*videos_obj, "videos") : nullptr;
    if (videos && videos->is_array()) {
        for (const auto& video : videos->as_array()) {
            auto media_url = turl(video, "url");
            if (!media_url || !seen_urls.insert(*media_url).second) continue;
            const Value* playlist = jget(video, "is_playlist");
            bool is_playlist =
                playlist && playlist->is_bool() && playlist->as_bool();
            bool not_playlist =
                playlist && playlist->is_bool() && !playlist->as_bool();
            if ((jstr(video, "stream_type").value_or("") == "hls" &&
                 is_playlist) ||
                media_url->find("playlist.m3u8") != std::string::npos) {
                M3u8Opts o; o.ext = "mp4"; o.m3u8_id = "hls"; o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*media_url, video_id, o))
                    formats.push_back(f);
                continue;
            }
            const Value* quality_v = jget(video, "quality");
            auto quality = quality_v ? int_or_none(*quality_v) : std::nullopt;
            std::string video_format = jstr(video, "video_format").value_or("");
            bool is_hls = (video_format == "hls" ||
                           media_url->find("/hls/") != std::string::npos ||
                           media_url->find("/chunklist.m3u8") !=
                               std::string::npos) &&
                          not_playlist;
            std::string format_id;
            Value f = Value::object({});
            f.set("url", Value(*media_url));
            f.set("ext", Value("mp4"));
            f.set("height", ll_or_null(quality));
            if (is_hls) {
                format_id = "hls";
                f.set("protocol", Value("m3u8_native"));
            } else if (video_format == "mp4") {
                format_id = "http";
            } else {
                continue;
            }
            if (quality) format_id += "-" + std::to_string(*quality) + "p";
            f.set("format_id", Value(format_id));
            formats.push_back(f);
        }
    }
    std::optional<std::string> creator;
    if (const Value* producer = jget(*show, "producer"))
        creator = jstr(*producer, "name");
    const Value* content = jget(*info, "content");
    if (!content || !content->is_object()) content = &empty;
    Value::Array thumbnails;
    if (const Value* images = jget(*content, "images")) {
        if (const Value* wide = jget(*images, "wide");
            wide && wide->is_object()) {
            for (const auto& [image_id, image_url_v] : wide->as_object()) {
                if (!image_url_v.is_string()) continue;
                std::string image_url = image_url_v.as_string();
                if (image_url.rfind("http", 0) != 0 &&
                    image_url.rfind("//", 0) != 0)
                    image_url = "https://" + image_url;
                Value t = Value::object({});
                for (const auto& [k, v] : parse_resolution(image_id))
                    t.set(k, Value(static_cast<double>(v)));
                t.set("id", Value(image_id));
                t.set("url", Value(image_url));
                thumbnails.push_back(t);
            }
        }
    }
    Value::Array tags;
    if (const Value* genres = jget(*show, "genres");
        genres && genres->is_array()) {
        for (const auto& genre : genres->as_array())
            if (genre.is_object())
                if (auto name = jstr(genre, "name")) tags.push_back(Value(*name));
    }
    Value subs = Value::object({});
    if (const Value* subtitles = jget(*content, "subtitles");
        subtitles && subtitles->is_array()) {
        for (const auto& subtitle : subtitles->as_array()) {
            if (!subtitle.is_object()) continue;
            auto lang = jstr(subtitle, "language");
            auto sub_url = turl(subtitle, "url");
            if (!sub_url) sub_url = turl(subtitle, "file");
            if (!lang || !sub_url) continue;
            std::string mapped = *lang;
            if (mapped == "English") mapped = "en";
            else if (mapped == "Deutsch") mapped = "de";
            Value entry = Value::object({});
            entry.set("url", Value(*sub_url));
            subs.set(mapped, Value(Value::Array{entry}));
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("display_id", Value(display_id));
    out.set("title", Value(title));
    std::optional<std::string> description = jstr(*info, "description");
    if (!description) description = jstr(*show, "description");
    out.set("description", str_or_null(description));
    out.set("season_id", str_or_null(jstr_or_num(*info, "season_id")));
    auto set_int = [&](const char* key, const Value& obj, const char* field) {
        const Value* f = jget(obj, field);
        out.set(key, f ? ll_or_null(int_or_none(*f)) : Value());
    };
    set_int("season_number", *info, "season_number");
    set_int("episode_number", *info, "episode_number");
    set_int("release_year", *show, "released_at");
    auto created = jstr(*info, "created_at");
    out.set("timestamp",
            created ? ll_or_null(unified_timestamp(*created)) : Value());
    out.set("creator", str_or_null(creator));
    set_int("view_count", *content, "watch_count");
    const Value* duration_ms = jget(*content, "duration_in_ms");
    out.set("duration",
            duration_ms ? ll_or_null(int_or_none(*duration_ms, 1000)) : Value());
    out.set("tags", Value(tags));
    out.set("subtitles", subs);
    out.set("thumbnails", Value(thumbnails));
    out.set("formats", Value(formats));
    return out;
IE_END

IE_CLASS(PuhuTVSerieIE, "puhutv:serie",
         R"RE(https?://(?:www\.)?puhutv\.com/(?P<id>[^/?#&]+)-detay)RE")
    std::string playlist_id = *match_id(url);
    auto info_data = ctx.json(
        urljoin(url, "/api/slug/" + playlist_id + "-detay").value_or(url),
        playlist_id);
    if (!info_data) throw ExtractorError("Unable to download JSON metadata");
    const Value* info = jget(*info_data, "data");
    if (!info) throw ExtractorError("Unable to extract info");
    const Value* seasons = jget(*info, "seasons");
    if (seasons && seasons->is_array() && !seasons->as_array().empty()) {
        Value::Array entries;
        for (const auto& season : seasons->as_array()) {
            std::string season_id = jstr_or_num(season, "id").value_or("");
            if (season_id.empty()) continue;
            int page = 1;
            bool has_more = true;
            while (has_more) {
                auto season_data = ctx.json(
                    "https://appservice.puhutv.com/api/seasons/" + season_id +
                        "/episodes?v=2",
                    season_id, true, std::nullopt,
                    {{"page", std::to_string(page)}, {"per", "100"}});
                if (!season_data)
                    throw ExtractorError("Unable to download JSON metadata");
                const Value* season_obj = jget(*season_data, "data");
                if (!season_obj) break;
                if (const Value* episodes = jget(*season_obj, "episodes");
                    episodes && episodes->is_array()) {
                    for (const auto& episode : episodes->as_array()) {
                        std::optional<std::string> slug =
                            jstr(episode, "slug");
                        if (!slug) {
                            if (const Value* assets = jget(episode, "assets");
                                assets && assets->is_array() &&
                                !assets->as_array().empty())
                                slug = jstr(assets->as_array()[0], "slug");
                        }
                        if (!slug) continue;
                        entries.push_back(url_result(
                            "https://puhutv.com/" + *slug,
                            std::string("puhutv"),
                            jstr_or_num(episode, "id"),
                            jstr(episode, "name")));
                    }
                }
                ++page;
                const Value* more = jget(*season_obj, "has_more");
                has_more = more && more->is_bool() && more->as_bool();
            }
        }
        return playlist_result(Value(entries), playlist_id, jstr(*info, "name"));
    }
    std::string video_id = jstr(*info, "slug").value_or("");
    auto strip_suffix = [](std::string s, const std::string& suffix) {
        if (s.size() >= suffix.size() &&
            s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0)
            s.erase(s.size() - suffix.size());
        return s;
    };
    if (!video_id.empty()) {
        video_id = strip_suffix(video_id, "-detay");
    } else if (const Value* assets = jget(*info, "assets");
               assets && assets->is_array() && !assets->as_array().empty()) {
        video_id = strip_suffix(
            jstr(assets->as_array()[0], "slug").value_or(""), "-izle");
    }
    return url_result("https://puhutv.com/" + video_id + "-izle",
                      std::string("puhutv"), video_id);
IE_END

// ---- chzzk.py ----
IE_CLASS(CHZZKLiveIE, "chzzk:live",
         R"RE(https?://chzzk\.naver\.com/live/(?P<id>[\da-f]+))RE")
    std::string channel_id = *match_id(url);
    auto detail_data = ctx.json(
        "https://api.chzzk.naver.com/service/v3/channels/" + channel_id +
            "/live-detail",
        channel_id);
    if (!detail_data) throw ExtractorError("Unable to download channel info");
    const Value* live_detail = jget(*detail_data, "content");
    if (!live_detail) throw ExtractorError("Unable to extract channel info");
    if (jstr(*live_detail, "status").value_or("") == "CLOSE")
        throw UserNotLive("User is not live");
    auto playback = parse_json_ie(
        jstr(*live_detail, "livePlaybackJson").value_or("{}"), channel_id);
    if (!playback) throw ExtractorError("Unable to parse playback info");
    Value::Array thumbnails;
    const Value* thumb_obj = jget(*playback, "thumbnail");
    auto thumb_template =
        thumb_obj ? turl(*thumb_obj, "snapshotThumbnailTemplate") : std::nullopt;
    if (thumb_template &&
        thumb_template->find("{type}") != std::string::npos && thumb_obj) {
        if (const Value* types = jget(*thumb_obj, "types");
            types && types->is_array()) {
            for (const auto& type : types->as_array()) {
                if (!type.is_string()) continue;
                std::string width = type.as_string();
                std::string thumb_url = *thumb_template;
                size_t pos = thumb_url.find("{type}");
                thumb_url.replace(pos, 6, width);
                Value t = Value::object({});
                t.set("id", Value(width));
                t.set("url", Value(thumb_url));
                t.set("width", ll_or_null(int_or_none(Value(width))));
                thumbnails.push_back(t);
            }
        }
    }
    Value::Array formats;
    std::vector<Value> subtitle_dicts;
    if (const Value* media_list = jget(*playback, "media");
        media_list && media_list->is_array()) {
        for (const auto& media : media_list->as_array()) {
            auto path = turl(media, "path");
            if (!path) continue;
            bool low_latency = jstr(media, "mediaId").value_or("") == "LLHLS";
            M3u8Opts o;
            o.ext = "mp4"; o.fatal = false;
            o.m3u8_id = low_latency ? "hls-ll" : "hls";
            auto [fmts, subs] =
                ctx.m3u8_formats_and_subtitles(*path, channel_id, o);
            for (auto& f : fmts) {
                if (low_latency) f.set("source_preference", Value(-2));
                if (jstr(f, "format_id").value_or("").find(
                        "-afragalow.stream-audio.stream") != std::string::npos)
                    f.set("quality", Value(-2));
                formats.push_back(f);
            }
            subtitle_dicts.push_back(subs);
        }
    }
    Value out = Value::object({});
    out.set("id", Value(channel_id));
    out.set("is_live", Value(true));
    out.set("formats", Value(formats));
    out.set("subtitles", merge_subtitles(subtitle_dicts));
    out.set("thumbnails", Value(thumbnails));
    out.set("title", str_or_null(jstr(*live_detail, "liveTitle")));
    auto open_date = jstr(*live_detail, "openDate");
    out.set("timestamp",
            open_date ? ll_or_null(parse_iso8601(*open_date, ' ')) : Value());
    auto set_int = [&](const char* key, const char* field) {
        const Value* f = jget(*live_detail, field);
        out.set(key, f ? ll_or_null(int_or_none(*f)) : Value());
    };
    set_int("concurrent_view_count", "concurrentUserCount");
    set_int("view_count", "accumulateCount");
    const Value* channel = jget(*live_detail, "channel");
    out.set("channel", channel ? str_or_null(jstr(*channel, "channelName"))
                                : Value());
    out.set("channel_id",
            channel ? str_or_null(jstr_or_num(*channel, "channelId")) : Value());
    const Value* verified = channel ? jget(*channel, "verifiedMark") : nullptr;
    out.set("channel_is_verified",
            verified && verified->is_bool() ? Value(verified->as_bool())
                                            : Value());
    return out;
IE_END

IE_CLASS(CHZZKVideoIE, "chzzk:video",
         R"RE(https?://chzzk\.naver\.com/video/(?P<id>\d+))RE")
    std::string video_id = *match_id(url);
    auto meta_data = ctx.json(
        "https://api.chzzk.naver.com/service/v3/videos/" + video_id, video_id);
    if (!meta_data) throw ExtractorError("Unable to download video info");
    const Value* meta = jget(*meta_data, "content");
    if (!meta) throw ExtractorError("Unable to extract video info");
    std::string live_status =
        jget(*meta, "liveOpenDate") ? "was_live" : "not_live";
    std::string video_status = jstr(*meta, "vodStatus").value_or("");
    Value::Array formats;
    Value subtitles = Value::object({});
    if (video_status == "ABR_HLS") {
        std::string playback_url =
            "https://apis.naver.com/neonplayer/vodplay/v1/playback/" +
            jstr_or_num(*meta, "videoId").value_or("");
        // Deviation: query params appended to the manifest URL.
        playback_url += "?key=" + jstr(*meta, "inKey").value_or("") +
                        "&env=real&lc=en_US&cpl=en_US";
        auto [fmts, subs] = ctx.mpd_formats_and_subtitles(playback_url, video_id);
        for (auto& f : fmts) formats.push_back(f);
        subtitles = subs;
    } else {
        bool fatal = video_status == "UPLOAD";
        auto playback = parse_json_ie(
            jstr(*meta, "liveRewindPlaybackJson").value_or("{}"), video_id,
            nullptr, fatal);
        std::optional<std::string> path;
        if (playback) {
            if (const Value* media = jget(*playback, "media");
                media && media->is_array() && !media->as_array().empty())
                path = turl(media->as_array()[0], "path");
        }
        M3u8Opts o; o.ext = "mp4"; o.m3u8_id = "hls"; o.fatal = fatal;
        auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
            path.value_or(""), video_id, o);
        for (auto& f : fmts) formats.push_back(f);
        subtitles = subs;
        if (formats.empty()) {
            // Python raise_no_formats then returns empty formats.
            live_status = live_status == "was_live" ? "post_live" : "";
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    out.set("live_status",
            live_status.empty() ? Value() : Value(live_status));
    out.set("title", str_or_null(jstr(*meta, "videoTitle")));
    out.set("thumbnail", str_or_null(turl(*meta, "thumbnailImageUrl")));
    const Value* published = jget(*meta, "publishDateAt");
    out.set("timestamp",
            published ? ll_or_null(int_or_none(*published, 1000)) : Value());
    auto set_int = [&](const char* key, const char* field) {
        const Value* f = jget(*meta, field);
        out.set(key, f ? ll_or_null(int_or_none(*f)) : Value());
    };
    set_int("view_count", "readCount");
    set_int("duration", "duration");
    const Value* channel = jget(*meta, "channel");
    out.set("channel", channel ? str_or_null(jstr(*channel, "channelName"))
                                : Value());
    out.set("channel_id",
            channel ? str_or_null(jstr_or_num(*channel, "channelId")) : Value());
    const Value* verified = channel ? jget(*channel, "verifiedMark") : nullptr;
    out.set("channel_is_verified",
            verified && verified->is_bool() ? Value(verified->as_bool())
                                            : Value());
    return out;
IE_END

// ---- subsplash.py ----
// Deviation: guest token taken from shoebox-tokens / embedded tokens in
// the page only (no cookie/header access in the injected fetcher).
std::map<std::string, std::string> subsplash_headers(ExtractContext& ctx,
                                                     const std::string& url,
                                                     const std::string& display_id) {
    auto webpage = ctx.webpage(url, display_id, false);
    std::optional<std::string> token;
    if (webpage) {
        Value shoebox = search_json(
            R"RE(<script[^>]+\bid="shoebox-tokens"[^>]*>)RE", *webpage,
            "shoebox tokens", display_id, "", R"RE({(?s:.+)})RE", false,
            Value::object({}));
        token = jstr(shoebox, "apiToken");
        if (!token)
            token = rx_opt(
                ctx,
                {R"RE(\\"tokens\\":{\\"guest\\":\\"([A-Za-z0-9._-]+)\\")RE"},
                *webpage, "token");
    }
    if (!token) return {};
    return {{"Authorization", "Bearer " + *token}};
}
Value subsplash_video(ExtractContext& ctx, const Value& data,
                      const std::string& video_id) {
    Value::Array formats;
    const Value* embedded = jget(data, "_embedded");
    const Value* video = embedded ? jget(*embedded, "video") : nullptr;
    const Value* video_embedded = video ? jget(*video, "_embedded") : nullptr;
    if (video_embedded) {
        if (const Value* playlists = jget(*video_embedded, "playlists");
            playlists && playlists->is_array() && !playlists->as_array().empty()) {
            const Value* links = jget(playlists->as_array()[0], "_links");
            const Value* related = links ? jget(*links, "related") : nullptr;
            auto m3u8_url = related ? turl(*related, "href") : std::nullopt;
            if (m3u8_url) {
                M3u8Opts o; o.ext = "mp4"; o.m3u8_id = "hls"; o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*m3u8_url, video_id, o))
                    formats.push_back(f);
            }
        }
        if (const Value* outputs = jget(*video_embedded, "video-outputs");
            outputs && outputs->is_array()) {
            for (const auto& output : outputs->as_array()) {
                const Value* links = jget(output, "_links");
                const Value* related = links ? jget(*links, "related") : nullptr;
                auto href = related ? turl(*related, "href") : std::nullopt;
                if (!href) continue;
                Value f = Value::object({});
                f.set("url", Value(*href));
                f.set("format_id", Value("direct"));
                f.set("quality", Value(1));
                auto set_int = [&](const char* key, const char* field) {
                    const Value* v = jget(output, field);
                    f.set(key, v ? ll_or_null(int_or_none(*v)) : Value());
                };
                set_int("height", "height");
                set_int("width", "width");
                set_int("filesize", "file_size");
                formats.push_back(f);
                break;
            }
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", Value(formats));
    out.set("title", str_or_null(jstr(data, "title")));
    out.set("description", str_or_null(jstr(data, "summary_text")));
    std::optional<std::string> thumbnail;
    if (embedded) {
        if (const Value* images = jget(*embedded, "images");
            images && images->is_array() && !images->as_array().empty()) {
            const Value* links = jget(images->as_array()[0], "_links");
            const Value* related = links ? jget(*links, "related") : nullptr;
            thumbnail = related ? turl(*related, "href") : std::nullopt;
        }
    }
    out.set("thumbnail", str_or_null(thumbnail));
    const Value* duration = video ? jget(*video, "duration") : nullptr;
    out.set("duration",
            duration ? ll_or_null(int_or_none(*duration, 1000)) : Value());
    auto set_time = [&](const char* key, const char* field) {
        auto v = jstr(data, field);
        out.set(key, v ? ll_or_null(parse_iso8601(*v)) : Value());
    };
    set_time("timestamp", "date");
    set_time("release_timestamp", "published_at");
    set_time("modified_timestamp", "updated_at");
    return out;
}

IE_CLASS(SubsplashIE, "Subsplash",
         R"RE(https?://(?:(?:www\.)?subsplash\.com/(?:u/)?[^/?#]+/[^/?#]+/(?:d/|mi/\+)|(?:\w+\.)?subspla\.sh/)(?P<id>\w+))RE")
    std::string video_id = *match_id(url);
    auto headers = subsplash_headers(ctx, url, video_id);
    auto data = ctx.json(
        "https://core.subsplash.com/media/v1/media-items", video_id, true,
        std::nullopt,
        {{"filter[short_code]", video_id},
         {"include",
          "images,audio.audio-outputs,audio.video,video.video-outputs,video."
          "playlists,document,broadcast"}},
        headers);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    const Value* embedded = jget(*data, "_embedded");
    const Value* items = embedded ? jget(*embedded, "media-items") : nullptr;
    if (!items || !items->is_array() || items->as_array().empty())
        throw ExtractorError("Unable to extract media item");
    return subsplash_video(ctx, items->as_array()[0], video_id);
IE_END

IE_CLASS(SubsplashPlaylistIE, "subsplash:playlist",
         R"RE(https?://(?:www\.)?subsplash\.com/[^/?#]+/(?:our-videos|media)/ms/\+(?P<id>\w+))RE")
    std::string display_id = *match_id(url);
    auto headers = subsplash_headers(ctx, url, display_id);
    auto series_data_json = ctx.json(
        "https://core.subsplash.com/media/v1/media-series", display_id, true,
        std::nullopt, {{"filter[short_code]", display_id}}, headers);
    if (!series_data_json)
        throw ExtractorError("Unable to download JSON metadata");
    const Value* embedded = jget(*series_data_json, "_embedded");
    const Value* series_list =
        embedded ? jget(*embedded, "media-series") : nullptr;
    if (!series_list || !series_list->is_array() ||
        series_list->as_array().empty())
        throw ExtractorError("Unable to extract media series");
    const Value& series = series_list->as_array()[0];
    std::string series_id = jstr_or_num(series, "id").value_or("");
    const Value* count_v = jget(series, "media_items_count");
    long long count = count_v ? int_or_none(*count_v).value_or(0) : 0;
    long long total_pages = (count + 14) / 15;
    Value::Array entries;
    // Deviation: InAdvancePagedList is eager here.
    for (long long page = 1; page <= total_pages; ++page) {
        auto data = ctx.json(
            "https://core.subsplash.com/media/v1/media-items", series_id, true,
            std::nullopt,
            {{"filter[broadcast.status|broadcast.status]", "null|on-demand"},
             {"filter[media_series]", series_id},
             {"filter[status]", "published"},
             {"include",
              "images,audio.audio-outputs,audio.video,video.video-outputs,"
              "video.playlists,document"},
             {"page[number]", std::to_string(page)},
             {"page[size]", "15"},
             {"sort", "-position"}},
            headers);
        if (!data) throw ExtractorError("Unable to download JSON metadata");
        const Value* emb = jget(*data, "_embedded");
        const Value* items = emb ? jget(*emb, "media-items") : nullptr;
        if (!items || !items->is_array()) continue;
        for (const auto& entry : items->as_array()) {
            auto entry_id = jstr(entry, "short_code");
            if (!entry_id) continue;
            Value info = subsplash_video(ctx, entry, *entry_id);
            info.set("webpage_url", Value("https://subspla.sh/" + *entry_id));
            info.set("extractor_key", Value("Subsplash"));
            info.set("extractor", Value("Subsplash"));
            entries.push_back(info);
        }
    }
    return playlist_result(Value(entries), display_id, jstr(series, "title"));
IE_END

// ---- lecturio.py ----
// Deviation: login flow not ported; API must already be accessible.
IE_CLASS(LecturioIE, "Lecturio",
         R"RE(https://(?:app\.lecturio\.com/(?:[^/?#]+/(?P<nt>[^/?#&]+)\.lecture|(?:#/)?lecture/c/\d+/(?P<id>\d+))|(?:www\.)?lecturio\.de/(?:[^/?#]+/)+(?P<nt_de>[^/?#&]+)\.vortrag))RE")
    auto [named, groups] = match_valid_url(url);
    std::string nt = named.count("nt") && !named["nt"].empty()
                         ? named["nt"]
                         : named["nt_de"];
    std::string lecture_id = named["id"];
    std::string display_id = !nt.empty() ? nt : lecture_id;
    std::string api_path =
        !lecture_id.empty() ? "lectures/" + lecture_id
                            : "lecture/" + nt + ".json";
    auto video = ctx.json("https://app.lecturio.com/api/en/latest/html5/" +
                              api_path,
                          display_id);
    if (!video) throw ExtractorError("Unable to download JSON metadata");
    std::string title = trim(jstr(*video, "title").value_or(""));
    if (lecture_id.empty()) {
        std::string pid = jstr(*video, "productId").value_or(
            jstr(*video, "uid").value_or(""));
        size_t underscore = pid.find('_');
        if (underscore != std::string::npos &&
            pid.find('_', underscore + 1) == std::string::npos)
            lecture_id = pid.substr(underscore + 1);
    }
    Value::Array formats;
    const Value* content = jget(*video, "content");
    const Value* media = content ? jget(*content, "media") : nullptr;
    if (media && media->is_array()) {
        for (const auto& format : media->as_array()) {
            if (!format.is_object()) continue;
            auto file = jstr(format, "file");
            if (!file) continue;
            std::string ext = determine_ext(*file, std::nullopt).value_or("");
            if (ext == "smil") continue;
            auto file_url = url_or_none(*file);
            if (!file_url) continue;
            auto label = jstr(format, "label");
            const Value* filesize_v = jget(format, "fileSize");
            auto filesize =
                filesize_v ? int_or_none(*filesize_v) : std::nullopt;
            Value f = Value::object({});
            f.set("url", Value(*file_url));
            f.set("format_id", str_or_null(label));
            f.set("filesize",
                  filesize ? Value(static_cast<double>(*filesize * 1000))
                           : Value());
            if (label) {
                auto height = rx_opt(ctx, {R"RE(^(\d+)p\s*\(([^)]+)\))RE"},
                                     *label, "height");
                auto fid = rx_opt(ctx, {R"RE(^\d+p\s*\(([^)]+)\))RE"}, *label,
                                  "format_id");
                if (height && fid) {
                    f.set("format_id", Value(*fid));
                    f.set("height", ll_or_null(int_or_none(Value(*height))));
                }
            }
            formats.push_back(f);
        }
    }
    Value subtitles = Value::object({});
    Value automatic = Value::object({});
    const std::map<std::string, std::string> cc_langs = {
        {"Arabic", "ar"}, {"Bulgarian", "bg"}, {"German", "de"},
        {"English", "en"}, {"Spanish", "es"}, {"Persian", "fa"},
        {"French", "fr"}, {"Japanese", "ja"}, {"Polish", "pl"},
        {"Pashto", "ps"}, {"Russian", "ru"}};
    if (const Value* captions = jget(*video, "captions");
        captions && captions->is_array()) {
        for (const auto& cc : captions->as_array()) {
            auto cc_url = turl(cc, "url");
            if (!cc_url) continue;
            std::string cc_label = jstr(cc, "translatedCode").value_or("");
            std::optional<std::string> lang = jstr(cc, "languageCode");
            if (!lang)
                lang = rx_opt(ctx, {R"RE(/([a-z]{2})_)RE"}, *cc_url, "lang");
            if (!lang) {
                if (!cc_label.empty()) {
                    size_t space = cc_label.find(' ');
                    lang = cc_label.substr(0, space);
                } else {
                    lang = "en";
                }
            }
            auto original_lang =
                rx_opt(ctx, {R"RE(/[a-z]{2}_([a-z]{2})_)RE"}, *cc_url,
                       "original lang");
            bool is_auto = cc_label.find("auto-translated") !=
                               std::string::npos ||
                           original_lang.has_value();
            Value& target = is_auto ? automatic : subtitles;
            std::string mapped = cc_langs.count(*lang) ? cc_langs.at(*lang)
                                                       : *lang;
            Value entry = Value::object({});
            entry.set("url", Value(*cc_url));
            Value::Array existing;
            if (const Value* cur = target.find(mapped);
                cur && cur->is_array())
                existing = cur->as_array();
            existing.push_back(entry);
            target.set(mapped, Value(existing));
        }
    }
    Value out = Value::object({});
    out.set("id", Value(!lecture_id.empty() ? lecture_id : nt));
    out.set("title", Value(title));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    out.set("automatic_captions", automatic);
    return out;
IE_END

IE_CLASS(LecturioCourseIE, "LecturioCourse",
         R"RE(https?://app\.lecturio\.com/(?:[^/]+/(?P<nt>[^/?#&]+)\.course|(?:#/)?course/c/(?P<id>\d+)))RE")
    auto [named, groups] = match_valid_url(url);
    std::string nt = named["nt"];
    std::string course_id = named["id"];
    std::string display_id = !nt.empty() ? nt : course_id;
    std::string api_path = !course_id.empty()
                               ? "courses/" + course_id
                               : "course/content/" + nt + ".json";
    auto course = ctx.json("https://app.lecturio.com/api/en/latest/html5/" +
                               api_path,
                           display_id);
    if (!course) throw ExtractorError("Unable to download JSON metadata");
    Value::Array entries;
    if (const Value* lectures = jget(*course, "lectures");
        lectures && lectures->is_array()) {
        for (const auto& lecture : lectures->as_array()) {
            auto lecture_id = jstr_or_num(lecture, "id");
            std::optional<std::string> lecture_url;
            if (auto raw_url = jstr(lecture, "url"))
                lecture_url = urljoin(url, *raw_url);
            if (!lecture_url)
                lecture_url = "https://app.lecturio.com/#/lecture/c/" +
                              course_id + "/" + lecture_id.value_or("");
            entries.push_back(url_result(*lecture_url, std::string("Lecturio"),
                                         lecture_id));
        }
    }
    auto description = jstr(*course, "description");
    return playlist_result(
        Value(entries), display_id, jstr(*course, "title"),
        description ? clean_html(*description) : std::nullopt);
IE_END

IE_CLASS(LecturioDeCourseIE, "LecturioDeCourse",
         R"RE(https?://(?:www\.)?lecturio\.de/[^/]+/(?P<id>[^/?#&]+)\.kurs)RE")
    std::string display_id = *match_id(url);
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value::Array entries;
    // Deviation: backreference quote pattern split into two variants.
    for (const char* quote : {"\"", "'"}) {
        std::regex re(std::string(R"RE(<td[^>]+\bdata-lecture-id=)RE") + quote +
                      R"RE((\d+).+?\bhref=)RE" + quote +
                      R"RE(([^)RE" + quote + R"RE(]+\.vortrag)\b[^>]+>)RE");
        for (auto it = std::sregex_iterator(webpage->begin(), webpage->end(), re);
             it != std::sregex_iterator(); ++it) {
            auto lecture_url = urljoin(url, (*it)[2].str());
            if (!lecture_url) continue;
            entries.push_back(url_result(*lecture_url, std::string("Lecturio"),
                                         (*it)[1].str()));
        }
    }
    auto title = rx_opt(ctx, {R"RE(<h1[^>]*>([^<]+))RE"}, *webpage, "title");
    return playlist_result(Value(entries), display_id, title);
IE_END

}  // namespace

void register_group58_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<OpencastIE>());
    out.push_back(std::make_shared<OpencastPlaylistIE>());
    out.push_back(std::make_shared<PuhuTVIE>());
    out.push_back(std::make_shared<PuhuTVSerieIE>());
    out.push_back(std::make_shared<CHZZKLiveIE>());
    out.push_back(std::make_shared<CHZZKVideoIE>());
    out.push_back(std::make_shared<SubsplashIE>());
    out.push_back(std::make_shared<SubsplashPlaylistIE>());
    out.push_back(std::make_shared<LecturioIE>());
    out.push_back(std::make_shared<LecturioCourseIE>());
    out.push_back(std::make_shared<LecturioDeCourseIE>());
}

}  // namespace ytdlp
