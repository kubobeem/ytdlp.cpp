// Site extractors, group 45. See extractors_group45.hpp.
#include "extractors_group45.hpp"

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

// ---- wordpress.py ----
// Deviation: _VALID_URL=False embed extractors; real_extract fetches
// the webpage and returns playlist_result(s) merged into one playlist.
IE_CLASS(WordpressPlaylistEmbedIE, "WordpressPlaylistEmbed", "")
    auto webpage = ctx.webpage(url, std::nullopt);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value::Array playlists;
    auto scripts = get_elements_by_class("wp-playlist-script", *webpage);
    int i = 0;
    for (const auto& script : scripts) {
        ++i;
        auto playlist_json = parse_json_ie(script, generic_id(url), nullptr, false, "", true);
        if (!playlist_json || !playlist_json->truthy()) continue;
        Value::Array entries;
        const Value* tracks = jget(*playlist_json, "tracks");
        if (tracks && tracks->is_array()) {
            for (const auto& track : tracks->as_array()) {
                if (!track.is_object()) continue;
                Value entry = Value::object({});
                auto src = jstr(track, "src").value_or("");
                entry.set("id", Value(generic_id(src)));
                entry.set("title", str_or_null(jstr(track, "title")));
                entry.set("url", str_or_null(jstr(track, "src")));
                const Value* thumb = jget(track, "thumb");
                entry.set("thumbnail", thumb ? str_or_null(jstr(*thumb, "src")) : Value());
                const Value* meta = jget(track, "meta");
                entry.set("album", meta ? str_or_null(jstr(*meta, "album")) : Value());
                entry.set("artist", meta ? str_or_null(jstr(*meta, "artist")) : Value());
                entry.set("genre", meta ? str_or_null(jstr(*meta, "genre")) : Value());
                std::optional<long long> duration;
                if (meta) {
                    if (auto len = jstr(*meta, "length_formatted"))
                        duration = parse_duration(*len);
                }
                entry.set("duration", ll_or_null(duration));
                entry.set("description", str_or_null(jstr(track, "description")));
                const Value* dims = jget(track, "dimensions");
                const Value* original = dims ? jget(*dims, "original") : nullptr;
                const Value* h = original ? jget(*original, "height") : nullptr;
                const Value* w = original ? jget(*original, "width") : nullptr;
                entry.set("height", h ? ll_or_null(int_or_none(*h)) : Value());
                entry.set("width", w ? ll_or_null(int_or_none(*w)) : Value());
                entries.push_back(entry);
            }
        }
        playlists.push_back(playlist_result(
            Value(entries), generic_id(url) + "-wp-playlist-" + std::to_string(i),
            std::string("Wordpress Playlist")));
    }
    if (playlists.size() == 1) return playlists[0];
    return playlist_result(Value(playlists), generic_id(url));
IE_END

IE_CLASS(WordpressMiniAudioPlayerEmbedIE, "WordpressMiniAudioPlayerEmbed", "")
    auto webpage = ctx.webpage(url, std::nullopt);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto params = rx_opt(
        ctx, {R"RE(function\s*initializeMiniAudioPlayer\(\){[^}]+jQuery([^;]+)\.mb_miniPlayer)RE"},
        *webpage, "mb player params");
    Value::Array entries;
    if (params) {
        std::vector<std::string> file_exts;
        static const std::regex ext_re(R"RE(a\[href\s*\*=\s*'\.([a-zA-Z\d]+)')RE");
        auto begin = std::sregex_iterator(params->begin(), params->end(), ext_re);
        for (auto it = begin; it != std::sregex_iterator(); ++it)
            file_exts.push_back((*it)[1].str());
        std::vector<std::string> excluded;
        static const std::regex not_re(R"RE(\.not\("\.([^"]+))RE");
        auto nbegin = std::sregex_iterator(params->begin(), params->end(), not_re);
        for (auto it = nbegin; it != std::sregex_iterator(); ++it)
            excluded.push_back((*it)[1].str());
        if (!file_exts.empty()) {
            static const std::regex anchor_re(
                R"RE(<a[^>]+\bhref=["']([^"']+)["'][^>]*>([\s\S]*?)</a>)RE");
            auto abegin = std::sregex_iterator(webpage->begin(), webpage->end(), anchor_re);
            for (auto it = abegin; it != std::sregex_iterator(); ++it) {
                std::string href = (*it)[1].str();
                auto ext = determine_ext(href, std::nullopt);
                if (!ext || std::find(file_exts.begin(), file_exts.end(), *ext) ==
                                file_exts.end())
                    continue;
                std::string whole = (*it)[0].str();
                Value attrs = extract_attributes(whole);
                std::string cls = attrs.get_string("class", "");
                bool skip = false;
                for (const auto& ex : excluded)
                    if (cls.find(ex) != std::string::npos) skip = true;
                if (skip) continue;
                auto title = clean_html((*it)[2].str());
                Value entry = Value::object({});
                entry.set("id", Value(generic_id(href)));
                entry.set("title", Value(title && !title->empty()
                                             ? *title
                                             : generic_title(href, "").value_or("")));
                entry.set("url", Value(href));
                entries.push_back(entry);
            }
        }
    }
    return playlist_result(Value(entries), generic_id(url));
IE_END

// ---- scrippsnetworks.py (watch/AWS variant not ported) ----
IE_CLASS(ScrippsNetworksIE, "ScrippsNetworks",
         R"RE(https?://(?:www\.)?(?P<site>cookingchanneltv|discovery|(?:diy|food)network|hgtv|travelchannel)\.com/videos/[0-9a-z-]+-(?P<id>\d+))RE")
    auto groups = match_valid_url(url).first;
    static const std::map<std::string, long long> kAccountMap = {
        {"cookingchanneltv", 2433005105LL}, {"discovery", 2706091867LL},
        {"diynetwork", 2433004575LL},       {"foodnetwork", 2433005105LL},
        {"hgtv", 2433004575LL},             {"travelchannel", 2433005739LL},
    };
    std::string tp_url = "https://link.theplatform.com/s/ip77QC/media/guid/" +
                         std::to_string(kAccountMap.at(groups["site"])) + "/" +
                         groups["id"] + "?mbr=true";
    return url_result(smuggle_url(tp_url, Value::object(
                                              {{"force_smil_url", Value(true)}})),
                      std::string("ThePlatform"), groups["id"]);
IE_END

// ---- detik.py ----
// Deviation: _search_json_ld approximated (not merged).
IE_CLASS(DetikEmbedIE, "DetikEmbed", "")
    auto webpage = ctx.webpage(url, std::nullopt);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string player_type_str;
    std::string video_data;
    {
        static const std::regex player_re(
            R"RE(<script\s*[^>]+src="https?://(?:aws)?cdn\.detik\.net\.id/(flowplayer|detikVideo)[^>]+>\s*(\{[^}]+\}))RE");
        std::smatch m;
        if (std::regex_search(*webpage, m, player_re)) {
            player_type_str = m[1].str();
            video_data = m[2].str();
        }
    }
    if (player_type_str.empty())
        return playlist_result(Value::array({}), generic_id(url));
    const std::string& player_type = player_type_str;
    std::string display_id = url_basename(url);
    Value extra = Value::object({});
    std::string video_url;
    if (player_type == "flowplayer") {
        std::string json_text = video_data;
        std::replace(json_text.begin(), json_text.end(), '\'', '"');
        auto parsed = parse_json_ie(json_text, display_id);
        if (!parsed) throw ExtractorError("Unable to parse JSON");
        video_url = jstr(*parsed, "videoUrl").value_or("");
        extra.set("id", str_or_null(rx_opt(ctx, {R"RE(identifier\s*:\s*'([^']+))RE"},
                                           *webpage, "identifier")));
        extra.set("thumbnail", str_or_null(jstr(*parsed, "imageUrl")));
    } else {
        video_url = rx_fatal(ctx, {R"RE(videoUrl\s*:\s*['"]?([^"']+))RE"}, video_data,
                             "videoUrl");
        extra.set("id", str_or_null(meta_opt({"video_id", "dtk:video_id"},
                                                     *webpage)));
        extra.set("thumbnail",
                  str_or_null(rx_opt(ctx, {R"RE(imageUrl\s*:\s*['"]?([^"']+))RE"},
                                     video_data, "imageUrl")));
        auto duration = meta_opt({"duration"}, *webpage);
        extra.set("duration", duration ? ll_or_null(str_to_int(*duration)) : Value());
        auto release = meta_opt({"dtk:publishdateunix"}, *webpage);
        extra.set("release_timestamp",
                  release ? ll_or_null(int_or_none(Value(*release), 1000))
                          : Value());
        auto created = meta_opt({"dtk:createdateunix"}, *webpage);
        extra.set("timestamp",
                  created ? ll_or_null(int_or_none(Value(*created), 1000))
                          : Value());
        auto author = meta_opt({"dtk:author"}, *webpage).value_or("");
        extra.set("uploader",
                  str_or_null(rx_opt(ctx, {R"RE(([^-]+))RE"}, trim(author), "uploader")));
    }
    auto [formats, subtitles] = ctx.m3u8_formats_and_subtitles(video_url, display_id);
    Value out = extra;
    out.set("display_id", Value(display_id));
    auto title = meta_opt({"og:title", "originalTitle"}, *webpage);
    if (!title) title = html_extract_title(*webpage);
    out.set("title", str_or_null(title));
    out.set("description",
            str_or_null(meta_opt(
                {"og:description", "twitter:description", "description"}, *webpage)));
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    out.set("subtitles", subtitles);
    Value::Array tags;
    if (auto keywords = meta_opt({"keywords", "keyword", "dtk:keywords"},
                                         *webpage)) {
        size_t pos = 0;
        while (pos <= keywords->size()) {
            size_t comma = keywords->find(',', pos);
            tags.push_back(Value(keywords->substr(
                pos, comma == std::string::npos ? std::string::npos : comma - pos)));
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
    }
    out.set("tags", Value(tags));
    return out;
IE_END

// ---- kenh14.py ----
IE_CLASS(Kenh14VideoIE, "Kenh14Video",
         R"RE(https?://video\.kenh14\.vn/(?:video/)?[\w-]+-(?P<id>[0-9]+)\.chn)RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto element = get_element_html_by_attribute("type", "VideoStream", *webpage);
    Value attrs = extract_attributes(element.value_or(""));
    std::string direct_url = attrs.get_string("data-vid", "");
    if (direct_url.empty()) throw ExtractorError("Unable to extract data-vid");
    std::string file_name = direct_url;
    if (file_name.rfind("kenh14cdn.com/", 0) == 0) file_name = file_name.substr(14);
    auto metadata = ctx.json(
        "https://api.kinghub.vn/video/api/v1/detailVideoByGet?FileName=" + file_name,
        video_id, false);
    Value::Array formats;
    Value http_format = Value::object({});
    http_format.set("url", Value("https://" + direct_url));
    http_format.set("format_id", Value("http"));
    http_format.set("quality", Value(1));
    formats.push_back(http_format);
    Value subtitles = Value::object({});
    auto video_data = ctx.json("https://" + direct_url + ".json", video_id, false);
    if (video_data) {
        if (auto hls = turl(*video_data, "hls")) {
            M3u8Opts o;
            o.m3u8_id = "hls";
            o.fatal = false;
            auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(*hls, video_id, o);
            for (auto& f : fmts) formats.push_back(f);
            subtitles = merge_subtitles(std::vector<Value>{subtitles, subs});
        }
        if (auto dash = turl(*video_data, "mpd")) {
            ManifestOpts o;
            o.mpd_id = "dash";
            o.fatal = false;
            auto [fmts, subs] = ctx.mpd_formats_and_subtitles(*dash, video_id, o);
            for (auto& f : fmts) formats.push_back(f);
            subtitles = merge_subtitles(std::vector<Value>{subtitles, subs});
        }
    }
    Value out = Value::object({});
    if (metadata) {
        const Value* duration = jget(*metadata, "duration");
        if (duration) {
            auto d = duration->is_string() ? parse_duration(duration->as_string())
                                           : std::nullopt;
            out.set("duration", ll_or_null(d));
        }
        if (auto author = jstr(*metadata, "author")) {
            std::string t = trim(*author);
            if (!t.empty()) out.set("uploader", Value(t));
        }
        if (auto upload = jstr(*metadata, "uploadtime"))
            out.set("timestamp", ll_or_null(parse_iso8601(*upload, ' ')));
        const Value* views = jget(*metadata, "views");
        if (views) out.set("view_count", ll_or_null(int_or_none(*views)));
    }
    out.set("id", Value(video_id));
    std::optional<std::string> title;
    if (metadata) {
        if (auto t = jstr(*metadata, "title")) {
            std::string trimmed = trim(*t);
            if (!trimmed.empty()) title = trimmed;
        }
    }
    if (!title) title = og_search_title(*webpage);
    if (title) title = clean_html(*title);
    if (!title) {
        if (auto el = get_element_by_class("vdbw-title", *webpage))
            title = clean_html(*el);
    }
    out.set("title", str_or_null(title));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    std::optional<std::string> description;
    if (auto d = og_search_description(*webpage)) description = clean_html(*d);
    if (!description) {
        if (auto el = get_element_by_class("vdbw-sapo", *webpage))
            description = clean_html(*el);
    }
    out.set("description", str_or_null(description));
    auto thumbnail = og_search_thumbnail(*webpage);
    if (!thumbnail) {
        std::string thumb = attrs.get_string("data-thumb", "");
        if (!thumb.empty()) thumbnail = thumb;
    }
    out.set("thumbnail", str_or_null(thumbnail));
    Value::Array tags;
    if (auto keywords = meta_opt({"keywords"}, *webpage)) {
        size_t pos = 0;
        while (pos <= keywords->size()) {
            size_t semi = keywords->find(';', pos);
            std::string part = keywords->substr(
                pos, semi == std::string::npos ? std::string::npos : semi - pos);
            if (!part.empty()) tags.push_back(Value(part));
            if (semi == std::string::npos) break;
            pos = semi + 1;
        }
    }
    out.set("tags", Value(tags));
    return out;
IE_END

IE_CLASS(Kenh14PlaylistIE, "Kenh14Playlist",
         R"RE(https?://video\.kenh14\.vn/playlist/[\w-]+-(?P<id>[0-9]+)\.chn)RE")
    std::string playlist_id = *match_id(url);
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string category_detail =
        get_element_by_class("category-detail", *webpage).value_or("");
    Value::Array entries;
    std::set<std::string> seen;
    for (const auto& item : get_elements_html_by_class("video-item", *webpage)) {
        Value attrs = extract_attributes(item);
        std::string data_id = attrs.get_string("data-id", "");
        if (data_id.empty()) continue;
        std::string entry_url = "https://video.kenh14.vn/video/video-" + data_id + ".chn";
        if (seen.count(entry_url)) continue;
        seen.insert(entry_url);
        entries.push_back(url_result(entry_url, std::string("Kenh14Video")));
    }
    std::optional<std::string> title;
    if (auto el = get_element_by_class("name", category_detail)) title = clean_html(*el);
    std::optional<std::string> description;
    if (auto el = get_element_by_class("description", category_detail))
        description = clean_html(*el);
    Value extra = Value::object({});
    extra.set("description", str_or_null(description));
    auto thumbnail = og_search_thumbnail(*webpage);
    if (thumbnail && url_or_none(*thumbnail))
        extra.set("thumbnail", Value(thumbnail->substr(0, thumbnail->find('?'))));
    return playlist_result(Value(entries), playlist_id, title, description, false, extra);
IE_END

// ---- sportdeutschland.py (sporteurope) ----
IE_CLASS(SportDeutschlandIE, "SportDeutschland",
         R"RE(https?://(?:player\.)?sporteurope\.tv/(?P<id>(?:[^/?#]+/)?[^?#/&]+))RE")
    std::string display_id = *match_id(url);
    auto meta = ctx.json(
        "https://api.sporteurope.tv/api/stateless/frontend/assets/" + display_id +
            "?access_token=true",
        display_id);
    if (!meta) throw ExtractorError("Unable to download JSON metadata");
    Value info = Value::object({});
    info.set("display_id", Value(display_id));
    auto asset_id = jstr(*meta, "id").value_or(jstr(*meta, "uuid").value_or(""));
    if (!asset_id.empty()) info.set("id", Value(asset_id));
    std::optional<std::string> title;
    if (auto t = jstr(*meta, "title").value_or(jstr(*meta, "name").value_or(""));
        !trim(t).empty())
        title = trim(t);
    if (title) info.set("title", Value(*title));
    info.set("description", str_or_null(jstr(*meta, "description")));
    const Value* profile = jget(*meta, "profile");
    if (profile) {
        info.set("channel", str_or_null(jstr(*profile, "name")));
        const Value* pid = jget(*profile, "id");
        if (pid) info.set("channel_id", *pid);
        if (auto slug = jstr(*profile, "slug"))
            info.set("channel_url", Value("https://sporteurope.tv/" + *slug));
    }
    const Value* live = jget(*meta, "currently_live");
    if (live) info.set("is_live", *live);
    const Value* was_live = jget(*meta, "was_live");
    if (was_live) info.set("was_live", *was_live);

    std::vector<Value> videos;
    if (const Value* ls = jget(*meta, "livestream")) videos.push_back(*ls);
    if (const Value* arr = jget(*meta, "videos"); arr && arr->is_array())
        for (const auto& v : arr->as_array()) videos.push_back(v);

    Value::Array entries;
    int index = 0;
    for (const auto& video : videos) {
        ++index;
        bool is_live = jstr(video, "type").value_or("") == "mux_live";
        std::string video_id = jstr(video, "id").value_or("");
        std::string src = jstr(video, "src").value_or("");
        auto token_json = ctx.json(
            "https://api.sporteurope.tv/api/web/personal/asset-token/" + asset_id +
                "?type=" + jstr(video, "type").value_or("") + "&playback_id=" + src,
            video_id);
        std::string token = token_json ? jstr(*token_json, "token").value_or("") : "";
        M3u8Opts o;
        o.live = is_live;
        auto [formats, subtitles] = ctx.m3u8_formats_and_subtitles(
            "https://stream.mux.com/" + src + ".m3u8?token=" + token, video_id, o);
        Value entry = Value::object({});
        std::string part_title = title ? *title + " Part " + std::to_string(index)
                                       : "Part " + std::to_string(index);
        entry.set("title", Value(part_title));
        if (info.contains("channel")) entry.set("channel", *info.find("channel"));
        if (info.contains("channel_id")) entry.set("channel_id", *info.find("channel_id"));
        if (info.contains("channel_url")) entry.set("channel_url", *info.find("channel_url"));
        if (info.contains("was_live")) entry.set("was_live", *info.find("was_live"));
        entry.set("is_live", Value(is_live));
        entry.set("formats", Value(Value::Array(formats.begin(), formats.end())));
        entry.set("subtitles", subtitles);
        entry.set("id", Value(video_id));
        const Value* duration = jget(video, "duration");
        if (duration) {
            auto d = float_or_none(*duration);
            if (d && *d > 0) entry.set("duration", Value(*d));
        }
        if (auto created = jstr(video, "created_at"))
            entry.set("timestamp", ll_or_null(unified_timestamp(*created)));
        entries.push_back(entry);
    }
    if (entries.empty()) throw ExtractorError("No video parts found");
    if (entries.size() > 1) {
        Value out = info;
        out.set("_type", Value("multi_video"));
        out.set("entries", Value(entries));
        return out;
    }
    Value out = info;
    for (const auto& [key, value] : entries[0].as_object()) out.set(key, value);
    out.set("title", str_or_null(title));
    return out;
IE_END

// ---- eurosport.py ----
// Deviation: token fetched per extract (Python caches in a class var);
// Authorization header cannot be sent through the injected fetcher.
IE_CLASS(EurosportIE, "Eurosport",
         R"RE(https?://(?:(?:(?:www|espanol)\.)?eurosport\.(?:com(?:\.tr)?|de|dk|es|fr|hu|it|nl|no|ro)|eurosport\.tvn24\.pl)/[\w-]+/(?:[\w-]+/[\d-]+/)?[\w.-]+_(?P<id>vid\d+))RE")
    std::string display_id = *match_id(url);
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto token_json = ctx.json(
        "https://eu3-prod-direct.eurosport.com/token?realm=eurosport", std::nullopt);
    std::string token;
    if (token_json) {
        const Value* data = jget(*token_json, "data");
        const Value* attrs = data ? jget(*data, "attributes") : nullptr;
        if (attrs) token = jstr(*attrs, "token").value_or("");
    }
    (void)token;  // cannot send Authorization header via fetcher
    auto playback = ctx.json(
        "https://eu3-prod-direct.eurosport.com/playback/v2/videoPlaybackInfo/"
        "sourceSystemId/eurosport-" +
            display_id + "?usePreAuth=true",
        display_id);
    if (!playback) throw ExtractorError("Unable to download JSON metadata");
    const Value* data = jget(*playback, "data");
    Value json_data = data ? *data : *playback;
    Value::Array formats;
    Value subtitles = Value::object({});
    const Value* attrs = jget(json_data, "attributes");
    const Value* streaming = attrs ? jget(*attrs, "streaming") : nullptr;
    if (streaming && streaming->is_object()) {
        for (const auto& [stream_type, stream] : streaming->as_object()) {
            auto stream_url = jstr(stream, "url");
            if (!stream_url) continue;
            if (stream_type == "hls") {
                M3u8Opts o;
                o.ext = "mp4";
                o.fatal = false;
                auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(*stream_url, display_id, o);
                for (auto& f : fmts) formats.push_back(f);
                subtitles = merge_subtitles(std::vector<Value>{subtitles, subs});
            } else if (stream_type == "dash") {
                ManifestOpts o;
                o.fatal = false;
                auto [fmts, subs] = ctx.mpd_formats_and_subtitles(*stream_url, display_id, o);
                for (auto& f : fmts) formats.push_back(f);
                subtitles = merge_subtitles(std::vector<Value>{subtitles, subs});
            } else if (stream_type == "mss") {
                ManifestOpts o;
                o.fatal = false;
                for (auto& f : ctx.ism_formats(*stream_url, display_id, o))
                    formats.push_back(f);
            }
        }
    }
    Value out = Value::object({});
    out.set("id", str_or_null(jstr(json_data, "id")));
    out.set("title", str_or_null(og_search_title(*webpage)));
    out.set("display_id", Value(display_id));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    out.set("description",
            str_or_null(meta_opt({"og:description", "description"}, *webpage)));
    return out;
IE_END

// ---- br.py (Bayerischer Rundfunk, _WORKING=False upstream) ----
// Deviation: XML read with regexes instead of XPath.
IE_CLASS(BRIE, "BR",
         R"RE((?P<base_url>https?://(?:www\.)?br(?:-klassik)?\.de)/(?:[a-z0-9\-_]+/)+(?P<id>[a-z0-9\-_]+)\.html)RE")
    auto groups = match_valid_url(url).first;
    std::string base_url = groups["base_url"];
    std::string display_id = groups["id"];
    auto page = ctx.webpage(url, display_id);
    if (!page) throw ExtractorError("Unable to download webpage");
    std::string xml_url = rx_fatal(
        ctx,
        {R"RE(return BRavFramework\.register\(BRavFramework\('avPlayer_(?:[a-f0-9-]{36})'\)\.setup\(\{dataURL:'(/(?:[a-z0-9\-]+/)+[a-z0-9/~_.-]+)'\}\);)RE"},
        *page, "XMLURL");
    auto xml = ctx.webpage(base_url + xml_url, display_id);
    if (!xml) throw ExtractorError("Unable to download XML");
    auto tag_text = [&](const std::string& block, const std::string& tag) {
        return rx_opt(ctx, {"<" + tag + ">([^<]*)</" + tag + ">"}, block, tag);
    };
    Value::Array medias;
    static const std::regex media_re(R"RE(<(video|audio)\b[^>]*\bexternalId="([^"]*)"[^>]*>([\s\S]*?)</\1>)RE");
    auto begin = std::sregex_iterator(xml->begin(), xml->end(), media_re);
    for (auto it = begin; it != std::sregex_iterator(); ++it) {
        std::string media_id = (*it)[2].str();
        std::string block = (*it)[3].str();
        Value media = Value::object({});
        media.set("id", Value(media_id));
        media.set("title", str_or_null(tag_text(block, "title")));
        auto duration = tag_text(block, "duration");
        media.set("duration", duration ? ll_or_null(parse_duration(*duration)) : Value());
        Value::Array formats;
        static const std::regex asset_re(R"RE(<asset\b[^>]*\btype="([^"]*)"[^>]*>([\s\S]*?)</asset>)RE");
        auto abegin = std::sregex_iterator(block.begin(), block.end(), asset_re);
        for (auto ait = abegin; ait != std::sregex_iterator(); ++ait) {
            std::string asset_type = (*ait)[1].str();
            std::string asset = (*ait)[2].str();
            auto format_url = tag_text(asset, "downloadUrl");
            if (!format_url) format_url = tag_text(asset, "url");
            if (!format_url) continue;
            if (asset_type.rfind("HDS", 0) == 0) {
                ManifestOpts o;
                o.f4m_id = "hds";
                o.fatal = false;
                for (auto& f : ctx.f4m_formats(*format_url + "?hdcore=3.2.0", media_id, o))
                    formats.push_back(f);
            } else if (asset_type.rfind("HLS", 0) == 0) {
                M3u8Opts o;
                o.ext = "mp4";
                o.m3u8_id = "hds";
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*format_url, media_id, o))
                    formats.push_back(f);
            } else {
                Value info = Value::object({});
                info.set("ext", str_or_null(tag_text(asset, "mediaType")));
                auto width = tag_text(asset, "frameWidth");
                info.set("width", width ? ll_or_null(str_to_int(*width)) : Value());
                auto height = tag_text(asset, "frameHeight");
                info.set("height", height ? ll_or_null(str_to_int(*height)) : Value());
                auto tbr = tag_text(asset, "bitrateVideo");
                info.set("tbr", tbr ? ll_or_null(str_to_int(*tbr)) : Value());
                auto abr = tag_text(asset, "bitrateAudio");
                info.set("abr", abr ? ll_or_null(str_to_int(*abr)) : Value());
                info.set("vcodec", str_or_null(tag_text(asset, "codecVideo")));
                info.set("acodec", str_or_null(tag_text(asset, "codecAudio")));
                info.set("container", str_or_null(tag_text(asset, "mediaType")));
                auto size = tag_text(asset, "size");
                info.set("filesize", size ? ll_or_null(str_to_int(*size)) : Value());
                std::string proto = proto_relative_url(*format_url, "http:");
                if (!proto.empty()) {
                    Value http_info = info;
                    http_info.set("url", Value(proto));
                    http_info.set("format_id", Value("http-" + asset_type));
                    formats.push_back(http_info);
                }
                if (auto server_prefix = tag_text(asset, "serverPrefix")) {
                    Value rtmp_info = info;
                    rtmp_info.set("url", Value(*server_prefix));
                    rtmp_info.set("play_path", str_or_null(tag_text(asset, "fileName")));
                    rtmp_info.set("format_id", Value("rtmp-" + asset_type));
                    formats.push_back(rtmp_info);
                }
            }
        }
        media.set("formats", Value(formats));
        Value::Array thumbnails;
        static const std::regex variant_re(R"RE(<variant>([\s\S]*?)</variant>)RE");
        auto vbegin = std::sregex_iterator(block.begin(), block.end(), variant_re);
        for (auto vit = vbegin; vit != std::sregex_iterator(); ++vit) {
            std::string variant = (*vit)[1].str();
            auto thumb_url = tag_text(variant, "url");
            if (!thumb_url) continue;
            Value thumb = Value::object({});
            thumb.set("url", Value(base_url + *thumb_url));
            auto w = tag_text(variant, "width");
            thumb.set("width", w ? ll_or_null(str_to_int(*w)) : Value());
            auto h = tag_text(variant, "height");
            thumb.set("height", h ? ll_or_null(str_to_int(*h)) : Value());
            thumbnails.push_back(thumb);
        }
        std::sort(thumbnails.begin(), thumbnails.end(),
                  [](const Value& a, const Value& b) {
                      auto area = [](const Value& v) {
                          const Value* w = v.find("width");
                          const Value* h = v.find("height");
                          long long ww = w && w->is_number() ? static_cast<long long>(w->as_number()) : 0;
                          long long hh = h && h->is_number() ? static_cast<long long>(h->as_number()) : 0;
                          return ww * hh;
                      };
                      return area(a) > area(b);
                  });
        media.set("thumbnails", Value(thumbnails));
        media.set("description", str_or_null(tag_text(block, "desc")));
        media.set("webpage_url", str_or_null(tag_text(block, "permalink")));
        media.set("uploader", str_or_null(tag_text(block, "author")));
        if (auto broadcast = tag_text(block, "broadcastDate")) {
            std::vector<std::string> parts;
            size_t pos = 0;
            while (pos <= broadcast->size()) {
                size_t dot = broadcast->find('.', pos);
                parts.push_back(broadcast->substr(
                    pos, dot == std::string::npos ? std::string::npos : dot - pos));
                if (dot == std::string::npos) break;
                pos = dot + 1;
            }
            std::string upload_date;
            for (auto rit = parts.rbegin(); rit != parts.rend(); ++rit)
                upload_date += *rit;
            media.set("upload_date", Value(upload_date));
        }
        medias.push_back(media);
    }
    if (medias.empty()) throw ExtractorError("No media entries found");
    return medias[0];
IE_END

// ---- lrt.py ----
IE_CLASS(LRTStreamIE, "LRTStream",
         R"RE(https?://(?:www\.)?lrt\.lt/mediateka/tiesiogiai/(?P<id>[\w-]+))RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string get_stream_url = rx_fatal(
        ctx, {R"RE(\\"get_streams_url\\":\\"([^"]+)\\")RE"}, *webpage, "stream URL");
    auto streams_data = ctx.json(get_stream_url, video_id);
    if (!streams_data) throw ExtractorError("Unable to download JSON metadata");
    Value::Array formats;
    Value subtitles = Value::object({});
    const Value* response = jget(*streams_data, "response");
    const Value* data = response ? jget(*response, "data") : nullptr;
    if (data && data->is_object()) {
        for (const auto& [key, value] : data->as_object()) {
            if (key.rfind("content", 0) != 0) continue;
            if (!value.is_string()) continue;
            auto stream_url = url_or_none(value.as_string());
            if (!stream_url) continue;
            M3u8Opts o;
            o.ext = "mp4";
            o.m3u8_id = "hls";
            o.live = true;
            auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(*stream_url, video_id, o);
            for (auto& f : fmts) formats.push_back(f);
            subtitles = merge_subtitles(std::vector<Value>{subtitles, subs});
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    out.set("is_live", Value(true));
    out.set("title", str_or_null(og_search_title(*webpage)));
    return out;
IE_END

IE_CLASS(LRTVODIE, "LRTVOD",
         R"RE(https?://(?:(?:www|archyvai)\.)?lrt\.lt/mediateka/(?:irasas/(?P<id>[0-9]+)|video/[^?#]+\?(?:[^#]*&)?episode=(?P<id2>[0-9]+)))RE")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups.count("id") ? groups["id"] : groups["id2"];
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto canonical_url = rx_opt(
        ctx, {R"RE(\\"(?:article|data)\\":{[^}]*\\"url\\":\\"(/[^"]+)\\")RE"}, *webpage,
        "content URL");
    if (!canonical_url)
        canonical_url = rx_opt(ctx, {R"RE(<link\s+rel="canonical"\s*href="(/[^"]+)")RE"},
                               *webpage, "canonical URL");
    if (!canonical_url) throw ExtractorError("Unable to extract canonical URL");
    auto media = ctx.json(
        "https://www.lrt.lt/servisai/stream_url/vod/media_info/?url=" + *canonical_url,
        video_id);
    if (!media) throw ExtractorError("Unable to download JSON metadata");
    const Value* playlist_item = jget(*media, "playlist_item");
    Value out = playlist_item ? parse_jwplayer_data(*playlist_item, video_id, true,
                                                    std::nullopt, std::nullopt, url,
                                                    ctx.manifests)
                              : Value::object({});
    if (!out.is_object()) out = Value::object({});
    if (const Value* id = jget(*media, "id"))
        out.set("id", Value(id->is_string() ? id->as_string()
                                            : std::to_string(static_cast<long long>(id->as_number()))));
    if (auto title = jstr(*media, "title")) out.set("title", Value(*title));
    if (auto content = jstr(*media, "content"))
        out.set("description", str_or_null(clean_html(*content)));
    if (auto date = jstr(*media, "date")) {
        std::string dotted = *date;
        std::replace(dotted.begin(), dotted.end(), '.', '/');
        out.set("timestamp", ll_or_null(unified_timestamp(dotted)));
    }
    Value::Array tags;
    if (const Value* tag_list = jget(*media, "tags");
        tag_list && tag_list->is_array()) {
        for (const auto& tag : tag_list->as_array())
            if (auto name = jstr(tag, "name")) tags.push_back(Value(*name));
    }
    out.set("tags", Value(tags));
    return out;
IE_END

IE_CLASS(LRTRadioIE, "LRTRadio",
         R"RE(https?://(?:www\.)?lrt\.lt/radioteka/irasas/(?P<id>\d+)/(?P<path>[^?#/]+))RE")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups["id"];
    auto media = ctx.json(
        "https://www.lrt.lt/rest-api/media?url=/mediateka/irasas/" + video_id + "/" +
            groups["path"],
        video_id);
    if (!media) throw ExtractorError("Unable to download JSON metadata");
    const Value* playlist_item = jget(*media, "playlist_item");
    std::string file = playlist_item ? jstr(*playlist_item, "file").value_or("") : "";
    Value out = Value::object({});
    out.set("id", Value(video_id));
    auto formats = ctx.m3u8_formats(file, video_id);
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    if (auto title = jstr(*media, "title")) out.set("title", Value(*title));
    Value::Array tags;
    if (const Value* tag_list = jget(*media, "tags");
        tag_list && tag_list->is_array()) {
        for (const auto& tag : tag_list->as_array())
            if (auto name = jstr(tag, "name")) tags.push_back(Value(*name));
    }
    out.set("tags", Value(tags));
    Value::Array categories;
    if (playlist_item) {
        if (auto category = jstr(*playlist_item, "category"))
            if (!category->empty()) categories.push_back(Value(*category));
    }
    out.set("categories", Value(categories));
    if (auto content = jstr(*media, "content"))
        out.set("description", str_or_null(clean_html(*content)));
    if (auto date = jstr(*media, "date")) {
        std::string dotted = *date;
        std::replace(dotted.begin(), dotted.end(), '.', '/');
        out.set("timestamp", ll_or_null(unified_timestamp(dotted)));
    }
    if (playlist_item) {
        if (auto image = jstr(*playlist_item, "image"))
            out.set("thumbnail", str_or_null(urljoin("https://www.lrt.lt", *image)));
    }
    return out;
IE_END

}  // namespace

void register_group45_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<WordpressPlaylistEmbedIE>());
    out.push_back(std::make_shared<WordpressMiniAudioPlayerEmbedIE>());
    out.push_back(std::make_shared<ScrippsNetworksIE>());
    out.push_back(std::make_shared<DetikEmbedIE>());
    out.push_back(std::make_shared<Kenh14VideoIE>());
    out.push_back(std::make_shared<Kenh14PlaylistIE>());
    out.push_back(std::make_shared<SportDeutschlandIE>());
    out.push_back(std::make_shared<EurosportIE>());
    out.push_back(std::make_shared<BRIE>());
    out.push_back(std::make_shared<LRTStreamIE>());
    out.push_back(std::make_shared<LRTVODIE>());
    out.push_back(std::make_shared<LRTRadioIE>());
}

}  // namespace ytdlp
