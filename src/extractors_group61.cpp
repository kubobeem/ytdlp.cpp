// Site extractors, group 61. See extractors_group61.hpp.
#include "extractors_group61.hpp"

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

// Deviations: Globo video-session POST body / auth cookie and Tvw API
// POST body are not sent (injected fetcher assumed to handle it);
// HuyaLive wsSecret recomputation is omitted, anti-code params are
// passed through as-is.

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

// ---- n1.py ----
IE_CLASS(N1InfoAssetIE, "N1InfoAsset",
         R"RE(https?://best-vod\.umn\.cdn\.united\.cloud/stream\?asset=(?P<id>[^&]+))RE")
    std::string video_id = match_id(url).value_or("");
    M3u8Opts o;
    o.m3u8_id = "hls";
    o.fatal = false;
    auto formats = ctx.m3u8_formats(url, video_id, o);
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(video_id));
    out.set("formats", formats_value(formats));
    return out;
IE_END

IE_CLASS(N1InfoIIE, "N1Info:article",
         R"RE(https?://(?:(?:\w+\.)?n1info\.\w+|nova\.rs)/(?:[^/?#]+/){1,2}(?P<id>[^/?#]+))RE")
    std::string video_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, video_id).value_or("");
    SearchOpts o;
    o.fatal = false;
    auto title = og_search_title(webpage, o);
    if (!title) title = html_extract_title(webpage, "title", o);
    auto published = og_opt("published_time", webpage);
    if (!published) published = meta_opt2({"article:published_time"}, webpage);
    auto timestamp = published ? unified_timestamp(*published) : std::nullopt;
    Value::Array entries;
    auto plugin_data = find_all(R"RE(\$bp\("(?:Brid|TargetVideo)_\d+",\s(.+)\);)RE",
                                webpage);
    if (!plugin_data.empty()) {
        auto site_id = rx_opt({R"RE(site:(\d+))RE"}, webpage, "site id");
        if (!site_id) {
            auto content_url = meta_opt2({"contentUrl"}, webpage);
            site_id = rx_opt({R"RE(partners/(\d+))RE"},
                             content_url.value_or(""), "site ID");
        }
        for (const auto& data : plugin_data) {
            auto parsed = parse_json_ie(data, title, nullptr, false);
            std::string vid =
                parsed ? jstr_or_num(*parsed, "video").value_or("") : "";
            M3u8Opts mo;
            mo.fatal = false;
            auto formats = ctx.m3u8_formats(
                "https://cdn-uc.brid.tv/live/partners/" +
                    site_id.value_or("") + "/streaming/" + vid + "/" + vid +
                    ".m3u8",
                vid, mo);
            Value entry = Value::object({});
            entry.set("id", Value(vid));
            entry.set("title", str_or_null(title));
            entry.set("timestamp", ll_or_null(timestamp));
            entry.set("thumbnail",
                      str_or_null(meta_opt2({"thumbnailURL"}, webpage)));
            entry.set("formats", formats_value(formats));
            entries.push_back(entry);
        }
    } else {
        for (const auto& tag : find_all(R"RE((<video[^>]+>))RE", webpage)) {
            auto data_url = rx_opt({R"RE(data-url=["']([^"']+)["'])RE"}, tag,
                                   "data-url");
            auto vid = rx_opt({R"RE(\bid=["']([^"']+)["'])RE"}, tag, "id");
            auto thumb = rx_opt(
                {R"RE(data-thumbnail=["']([^"']+)["'])RE",
                 R"RE(data-default_thumbnail=["']([^"']+)["'])RE"},
                tag, "thumbnail");
            Value extra = Value::object({});
            extra.set("timestamp", ll_or_null(timestamp));
            entries.push_back(url_result(data_url.value_or(""),
                                         "N1InfoAsset", vid, title, true,
                                         extra));
            if (thumb)
                entries.back().set("thumbnail",
                                   str_or_null(url_or_none(*thumb)));
        }
    }
    for (const auto& tag : find_all(R"RE((<iframe[^>]+>))RE", webpage)) {
        auto src = rx_opt({R"RE(src=["']([^"']+)["'])RE"}, tag, "src");
        if (!src) continue;
        if (src->find("www.youtube.com") != std::string::npos)
            entries.push_back(url_result(*src, "Youtube"));
        else if (src->find("www.redditmedia.com") != std::string::npos)
            entries.push_back(url_result(*src, "Reddit"));
        else if (src->find("www.facebook.com") != std::string::npos &&
                 src->find("plugins/video") != std::string::npos)
            entries.push_back(url_result(*src, "FacebookPluginsVideo"));
    }
    Value out = Value::object({});
    out.set("_type", Value("playlist"));
    out.set("id", Value(video_id));
    out.set("title", str_or_null(title));
    out.set("timestamp", ll_or_null(timestamp));
    out.set("entries", Value(entries));
    return out;
IE_END

// ---- globo.py ----
IE_CLASS(GloboIE, "Globo",
         R"RE((?:globo:|https?://[^/?#]+?\.globo\.com/(?:[^/?#]+/))(?P<id>\d{7,}))RE")
    std::string video_id = match_id(url).value_or("");
    auto info_resp = ctx.json(
        "https://cloud-jarvis.globo.com/graphql", video_id, true,
        std::nullopt,
        {{"operationName", "getVideoView"},
         {"variables", "{\"videoId\":\"" + video_id + "\"}"}},
        {{"content-type", "application/json"},
         {"x-platform-id", "web"},
         {"x-device-id", "desktop"},
         {"x-client-version", "2024.12-5"}});
    const Value* data = info_resp ? jget(*info_resp, "data") : nullptr;
    const Value* info_ptr = data ? jget(*data, "video") : nullptr;
    Value info = info_ptr ? *info_ptr : Value::object({});
    auto video_resp = ctx.json(
        "https://playback.video.globo.com/v4/video-session", video_id, true,
        std::nullopt, {{"video_id", video_id}},
        {{"Content-Type", "application/json"}});
    Value video = video_resp.value_or(Value::object({}));
    const Value* sources = jget(video, "sources");
    Value main_source = sources && sources->is_array() &&
                                !sources->as_array().empty()
                            ? sources->as_array()[0]
                            : Value::object({});
    std::string source_url = jstr(main_source, "url").value_or("");
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    if (determine_ext(source_url, std::nullopt).value_or("") == "mpd") {
        ManifestOpts o;
        o.mpd_id = "dash";
        auto [fmts, subs] =
            ctx.mpd_formats_and_subtitles(source_url, video_id, o);
        formats = fmts;
        subtitles = subs;
    } else {
        M3u8Opts o;
        o.m3u8_id = "hls";
        auto [fmts, subs] =
            ctx.m3u8_formats_and_subtitles(source_url, video_id, o);
        formats = fmts;
        subtitles = subs;
    }
    const Value* text = jget(main_source, "text");
    if (text && text->is_array())
        for (const auto& t : text->as_array()) {
            const Value* caption = jget(t, "caption");
            if (!caption) caption = jget(t, "subtitle");
            const Value* srt = caption ? jget(*caption, "srt") : nullptr;
            auto sub_url = srt ? jstr(*srt, "url") : std::nullopt;
            if (!sub_url || !url_or_none(*sub_url)) continue;
            Value entry = Value::object({});
            entry.set("url", Value(*sub_url));
            const Value* existing = subtitles.find("pt-BR");
            Value::Array list = existing && existing->is_array()
                                    ? existing->as_array()
                                    : Value::Array{};
            list.push_back(entry);
            subtitles.set("pt-BR", Value(list));
        }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(info, "headline")));
    const Value* dur = jget(info, "duration");
    auto duration = dur ? float_or_none(*dur, 1000) : std::nullopt;
    out.set("duration", duration ? Value(*duration) : Value());
    const Value* title_obj = jget(info, "title");
    out.set("uploader",
            title_obj ? str_or_null(jstr(*title_obj, "headline")) : Value());
    out.set("uploader_id",
            title_obj ? str_or_null(jstr_or_num(*title_obj, "originProgramId"))
                      : Value());
    const Value* ep = jget(info, "relatedEpisodeNumber");
    out.set("episode_number", ep ? ll_or_null(int_or_none(*ep)) : Value());
    const Value* season = jget(info, "relatedSeasonNumber");
    out.set("season_number",
            season ? ll_or_null(int_or_none(*season)) : Value());
    out.set("formats", formats_value(formats));
    out.set("subtitles", subtitles);
    return out;
IE_END

IE_CLASS(GloboArticleIE, "GloboArticle",
         R"RE(https?://.+?\.globo\.com/(?:[^/?#]+/)*(?P<id>[^/?#.]+)(?:\.html)?)RE")
    std::string display_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, display_id).value_or("");
    static const std::vector<std::string> kRegexes{
        R"RE(\bdata-video-id=["'](\d{7,})["'])RE",
        R"RE(\bdata-player-videosids=["'](\d{7,})["'])RE",
        R"RE(\bvideosIDs\s*:\s*["']?(\d{7,}))RE",
        R"RE(\bdata-id=["'](\d{7,})["'])RE",
        R"RE(<div[^>]+\bid=["'](\d{7,})["'])RE",
        R"RE(<bs-player[^>]+\bvideoid=["'](\d{8,})["'])RE"};
    Value::Array entries;
    std::set<std::string> seen;
    for (const auto& pattern : kRegexes)
        for (const auto& vid : find_all(pattern, webpage))
            if (!seen.count(vid)) {
                seen.insert(vid);
                entries.push_back(url_result("globo:" + vid, "Globo"));
            }
    SearchOpts o;
    o.fatal = false;
    auto title = og_search_title(webpage, o);
    return playlist_result(Value(entries), display_id, title,
                           meta_opt2({"description"}, webpage));
IE_END

// ---- tvw.py ----
IE_CLASS(TvwIE, "tvw",
         R"RE(https?://(?:www\.)?tvw\.org/(?:video/(?P<id>[^/?#]+)|watch/?\?(?:[^#]+&)?eventID=(?P<id2>\d+)))RE")
    auto [named, groups] = match_valid_url(url);
    std::string display_id =
        named.count("id") && !named["id"].empty() ? named["id"] : named["id2"];
    std::string webpage = ctx.webpage(url, display_id).value_or("");
    auto client_id = meta_opt2({"clientID"}, webpage);
    auto video_id_meta = meta_opt2({"eventID"}, webpage);
    if (!client_id || !video_id_meta)
        throw ExtractorError("Unable to extract clientID/eventID");
    std::string video_id = *video_id_meta;
    auto resp = ctx.json(
        "https://api.v3.invintus.com/v2/Event/getDetailed", video_id, true,
        std::nullopt,
        {{"clientID", *client_id}, {"eventID", video_id}},
        {{"authorization", "embedder"},
         {"wsc-api-key", "7WhiEBzijpritypp8bqcU7pfU9uicDR"}});
    const Value* data_ptr = resp ? jget(*resp, "data") : nullptr;
    Value video_data = data_ptr ? *data_ptr : Value::object({});
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    const Value* streams = jget(video_data, "streamingURIs");
    if (streams && streams->is_array())
        for (const auto& s : streams->as_array())
            if (s.is_string() && url_or_none(s.as_string())) {
                M3u8Opts o;
                o.m3u8_id = "hls";
                o.fatal = false;
                auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                    s.as_string(), video_id, o);
                for (auto& f : fmts) formats.push_back(f);
                if (subs.is_object())
                    for (auto& kv : subs.as_object())
                        if (!subtitles.find(kv.first))
                            subtitles.set(kv.first, kv.second);
            }
    auto caption = jstr(video_data, "captionPath");
    if (caption && url_or_none(*caption)) {
        Value entry = Value::object({});
        entry.set("url", Value(*caption));
        entry.set("ext", Value("vtt"));
        const Value* existing = subtitles.find("en");
        Value::Array list = existing && existing->is_array()
                                ? existing->as_array()
                                : Value::Array{};
        list.push_back(entry);
        subtitles.set("en", Value(list));
    }
    SearchOpts o;
    o.fatal = false;
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("display_id", Value(display_id));
    out.set("formats", formats_value(formats));
    out.set("subtitles", subtitles);
    auto og_title = og_search_title(webpage, o);
    out.set("title", str_or_null(jstr(video_data, "title")
                                     ? jstr(video_data, "title")
                                     : std::optional<std::string>(
                                           remove_end_str(og_title, " - TVW"))));
    auto desc = jstr(video_data, "description");
    out.set("description",
            desc ? str_or_null(clean_html(*desc))
                 : str_or_null(og_search_description(webpage, o)));
    Value::Array categories;
    const Value* cats = jget(video_data, "categories");
    if (cats && cats->is_array())
        for (const auto& c : cats->as_array())
            if (c.is_string()) categories.push_back(c);
    out.set("categories", Value(categories));
    auto thumb = jstr(video_data, "videoThumbnail");
    out.set("thumbnail", thumb ? str_or_null(url_or_none(*thumb)) : Value());
    auto start = jstr(video_data, "startDateTime");
    out.set("timestamp",
            start ? ll_or_null(unified_timestamp(*start)) : Value());
    out.set("location", str_or_null(jstr(video_data, "locationName")));
    out.set("is_live",
            Value(jstr(video_data, "eventStatus").value_or("") == "live"));
    return out;
IE_END

IE_CLASS(TvwNewsIE, "tvw:news",
         R"RE(https?://(?:www\.)?tvw\.org/\d{4}/\d{2}/(?P<id>[^/?#]+))RE")
    std::string playlist_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, playlist_id).value_or("");
    Value::Array entries;
    for (const auto& tag :
         find_all(R"RE((<[^>]*class="[^"]*invintus-player[^"]*"[^>]*>))RE",
                  webpage)) {
        auto event_id =
            rx_opt({R"RE(data-eventid=["']([^"']+)["'])RE"}, tag, "eventid");
        if (event_id)
            entries.push_back(url_result(
                "https://tvw.org/watch?eventID=" + *event_id, "tvw"));
    }
    SearchOpts o;
    o.fatal = false;
    return playlist_result(
        Value(entries), playlist_id,
        remove_end_str(og_search_title(webpage, o), " - TVW"),
        og_search_description(webpage, o));
IE_END

IE_CLASS(TvwTvChannelsIE, "tvw:tvchannels",
         R"RE(https?://(?:www\.)?tvw\.org/tvchannels/(?P<id>[^/?#]+))RE")
    std::string video_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, video_id).value_or("");
    auto src = rx_opt(
        {R"RE(id="invintus-persistent-stream-frame"[^>]*src="([^"]+)")RE",
         R"RE(src="([^"]+)"[^>]*id="invintus-persistent-stream-frame")RE"},
        webpage, "stream frame");
    std::string m3u8_url;
    if (src) {
        auto encoder = rx_opt({R"RE([?&]encoder=([^&]+))RE"}, *src, "encoder");
        if (encoder) {
            std::string decoded = *encoder;
            // Minimal percent-decoding for the JSON payload.
            std::string out_dec;
            for (size_t i = 0; i < decoded.size(); ++i) {
                if (decoded[i] == '%' && i + 2 < decoded.size()) {
                    out_dec += static_cast<char>(
                        std::stoi(decoded.substr(i + 1, 2), nullptr, 16));
                    i += 2;
                } else if (decoded[i] == '+') {
                    out_dec += ' ';
                } else {
                    out_dec += decoded[i];
                }
            }
            auto parsed = parse_json_ie(out_dec, video_id, nullptr, false);
            if (parsed) m3u8_url = jstr(*parsed, "live247URI").value_or("");
        }
    }
    if (m3u8_url.empty() || !url_or_none(m3u8_url))
        throw ExtractorError("Unable to extract stream url");
    M3u8Opts o;
    o.m3u8_id = "hls";
    o.live = true;
    auto formats = ctx.m3u8_formats(m3u8_url, video_id, o);
    SearchOpts so;
    so.fatal = false;
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", formats_value(formats));
    out.set("title",
            Value(remove_end_str(og_search_title(webpage, so), " - TVW")));
    out.set("thumbnail", str_or_null(og_search_thumbnail(webpage, so)));
    out.set("is_live", Value(true));
    return out;
IE_END

// ---- huya.py ----
// Python _VALID_URL has (?!(?:video/play/)); PyRegex has no
// lookaround, so the exclusion lives in suitable().  Note
// huya.com/video (no /play/) still matches upstream.
class HuyaLiveIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "huya:live"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.|m\.)?huya\.com/(?P<id>[^/#?&]+)(?:\D|$))RE";
    }
    bool suitable(const std::string& url) const override {
        size_t host = url.find("://");
        size_t path = host == std::string::npos
                          ? std::string::npos
                          : url.find('/', host + 3);
        if (path != std::string::npos &&
            url.compare(path + 1, 11, "video/play/") == 0)
            return false;
        return InfoExtractor::suitable(url);
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    std::string video_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, video_id).value_or("");
    Value stream_data = search_json(R"RE(stream:\s)RE", webpage, "stream",
                                    video_id, "", R"RE({(?s:.+)})RE", false,
                                    Value());
    const Value* data = jget(stream_data, "data");
    Value first = data && data->is_array() && !data->as_array().empty()
                      ? data->as_array()[0]
                      : Value::object({});
    const Value* room_ptr = jget(first, "gameLiveInfo");
    if (!room_ptr) throw ExtractorError("Can not extract the room info");
    Value room = *room_ptr;
    SearchOpts o;
    o.fatal = false;
    auto title = jstr(room, "roomName");
    if (!title || title->empty()) title = jstr(room, "introduction");
    if (!title || title->empty())
        title = html_extract_title(webpage, "title", o);
    const Value* stream_list = jget(first, "gameStreamInfoList");
    if (!stream_list || !stream_list->is_array() ||
        stream_list->as_array().empty())
        throw ExtractorError("Video is offline");
    Value::Array formats;
    const Value* multi = jget(stream_data, "vMultiStreamInfo");
    for (const auto& stream_info : stream_list->as_array()) {
        auto stream_url = jstr(stream_info, "sFlvUrl");
        if (!stream_url) continue;
        std::string stream_name = jstr(stream_info, "sStreamName").value_or("");
        std::string suffix = jstr(stream_info, "sFlvUrlSuffix").value_or("");
        std::string anti = jstr(stream_info, "sFlvAntiCode").value_or("");
        auto clean_anti = clean_html(anti);
        std::string params = clean_anti.value_or(anti);
        if (multi && multi->is_array() && !multi->as_array().empty()) {
            for (const auto& si : multi->as_array()) {
                const Value* rate = jget(si, "iBitRate");
                Value f = Value::object({});
                f.set("ext", Value(suffix));
                f.set("format_id",
                      str_or_null(jstr_or_num(stream_info, "iLineIndex")));
                f.set("tbr", rate ? *rate : Value());
                std::string furl =
                    *stream_url + "/" + stream_name + "." + suffix;
                if (!params.empty()) furl += "?" + params;
                if (rate && rate->is_number())
                    furl += (params.empty() ? "?ratio=" : "&ratio=") +
                            std::to_string(
                                static_cast<long long>(rate->as_number()));
                f.set("url", Value(furl));
                formats.push_back(f);
            }
        } else {
            Value f = Value::object({});
            f.set("ext", Value(suffix));
            f.set("format_id",
                  str_or_null(jstr_or_num(stream_info, "iLineIndex")));
            std::string furl =
                *stream_url + "/" + stream_name + "." + suffix;
            if (!params.empty()) furl += "?" + params;
            f.set("url", Value(furl));
            formats.push_back(f);
        }
    }
    Value headers = Value::object({});
    headers.set("Origin", Value("https://www.huya.com"));
    headers.set("Referer", Value("https://www.huya.com/"));
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(title));
    out.set("formats", Value(formats));
    const Value* view = jget(room, "totalCount");
    out.set("view_count", view ? *view : Value());
    out.set("thumbnail", str_or_null(jstr(room, "screenshot")));
    out.set("description", str_or_null(jstr(room, "contentIntro")));
    out.set("http_headers", headers);
    return out;
IE_END

IE_CLASS(HuyaVideoIE, "huya:video",
         R"RE(https?://(?:www\.)?huya\.com/video/play/(?P<id>\d+)\.html)RE")
    std::string video_id = match_id(url).value_or("");
    auto resp = ctx.json("https://liveapi.huya.com/moment/getMomentContent",
                         video_id, true, std::nullopt,
                         {{"videoId", video_id}});
    const Value* data = resp ? jget(*resp, "data") : nullptr;
    const Value* moment_ptr = data ? jget(*data, "moment") : nullptr;
    Value moment = moment_ptr ? *moment_ptr : Value::object({});
    const Value* video_info_ptr = jget(moment, "videoInfo");
    Value video_info = video_info_ptr ? *video_info_ptr : Value::object({});
    std::vector<Value> formats;
    const Value* definitions = jget(video_info, "definitions");
    if (definitions && definitions->is_array())
        for (const auto& definition : definitions->as_array()) {
            auto m3u8 = jstr(definition, "m3u8");
            if (!m3u8 || !url_or_none(*m3u8)) continue;
            M3u8Opts o;
            o.fatal = false;
            for (auto& f : ctx.m3u8_formats(*m3u8, video_id, o)) {
                const Value* size = jget(definition, "size");
                if (size) f.set("filesize", ll_or_null(int_or_none(*size)));
                f.set("format_id", str_or_null(jstr(definition, "defName")));
                const Value* height = jget(definition, "height");
                if (height) f.set("height", ll_or_null(int_or_none(*height)));
                const Value* quality = jget(definition, "definition");
                if (quality)
                    f.set("quality", ll_or_null(int_or_none(*quality)));
                const Value* width = jget(definition, "width");
                if (width) f.set("width", ll_or_null(int_or_none(*width)));
                formats.push_back(f);
            }
        }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", formats_value(formats));
    const Value* comments = jget(moment, "commentCount");
    out.set("comment_count",
            comments ? ll_or_null(int_or_none(*comments)) : Value());
    auto content = jstr(moment, "content");
    out.set("description",
            content ? str_or_null(clean_html(*content)) : Value());
    const Value* likes = jget(moment, "favorCount");
    out.set("like_count", likes ? ll_or_null(int_or_none(*likes)) : Value());
    const Value* ctime = jget(moment, "cTime");
    out.set("timestamp", ctime ? ll_or_null(int_or_none(*ctime)) : Value());
    out.set("title", str_or_null(jstr(video_info, "videoTitle")));
    Value::Array categories;
    if (auto category = jstr(video_info, "category"))
        if (!category->empty()) categories.push_back(Value(*category));
    out.set("categories", Value(categories));
    const Value* dur = jget(video_info, "videoDuration");
    auto duration = dur ? parse_duration(*dur) : std::nullopt;
    out.set("duration", duration ? Value(*duration) : Value());
    Value::Array tags;
    const Value* tag_list = jget(video_info, "tags");
    if (tag_list && tag_list->is_array())
        for (const auto& t : tag_list->as_array())
            if (t.is_string() && !t.as_string().empty()) tags.push_back(t);
    out.set("tags", Value(tags));
    auto thumb = jstr(video_info, "videoBigCover");
    if (!thumb) thumb = jstr(video_info, "videoCover");
    if (thumb) {
        auto q = thumb->find('?');
        if (q != std::string::npos) thumb = thumb->substr(0, q);
    }
    out.set("thumbnail", thumb ? str_or_null(url_or_none(*thumb)) : Value());
    out.set("uploader", str_or_null(jstr(video_info, "nickName")));
    out.set("uploader_id", str_or_null(jstr_or_num(video_info, "uid")));
    const Value* views = jget(video_info, "videoPlayNum");
    out.set("view_count", views ? ll_or_null(int_or_none(*views)) : Value());
    return out;
IE_END

// ---- lifenews.py ----
IE_CLASS(LifeNewsIE, "life",
         R"RE(https?://life\.ru/t/[^/]+/(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, video_id).value_or("");
    auto video_urls =
        find_all(R"RE(<video[^>]+><source[^>]+src=["'](.+?)["'])RE", webpage);
    auto iframe_links = find_all(
        R"RE(<iframe[^>]+src=["']((?:https?:)?//embed\.life\.ru/(?:embed|video)/.+?)["'])RE",
        webpage);
    if (video_urls.empty() && iframe_links.empty())
        throw ExtractorError("No media links available for " + video_id);
    SearchOpts o;
    o.fatal = false;
    std::string title =
        remove_end_str(og_search_title(webpage, o), " - Life.ru");
    auto description = og_search_description(webpage, o);
    auto view_count = rx_opt(
        {R"RE(<div[^>]+class=["'][^"']*\bhits-count\b[^"']*["'][^>]*>\s*(?P<value>\d+)\s*</div>)RE"},
        webpage, "view count", "value");
    auto datetime = rx_opt(
        {R"RE(<time[^>]+datetime=["'](?P<value>.+?)["'])RE"}, webpage,
        "upload date", "value");
    auto timestamp = datetime ? parse_iso8601(*datetime) : std::nullopt;
    auto make_entry = [&](const std::string& entry_url, int index,
                          bool transparent) {
        Value entry = Value::object({});
        entry.set("description", str_or_null(description));
        entry.set("view_count",
                  view_count ? Value(std::stod(*view_count)) : Value());
        entry.set("timestamp", ll_or_null(timestamp));
        entry.set("id", Value(index ? video_id + "-video" +
                                          std::to_string(index)
                                    : video_id));
        entry.set("url", Value(entry_url));
        entry.set("title", Value(index ? title + " (Видео " +
                                             std::to_string(index) + ")"
                                       : title));
        if (transparent) entry.set("_type", Value("url_transparent"));
        return entry;
    };
    auto absolutize = [&](std::string u) {
        if (u.rfind("//", 0) == 0) return "http:" + u;
        if (u.rfind("http", 0) == 0) return u;
        return "https://life.ru" + (u.rfind("/", 0) == 0 ? u : "/" + u);
    };
    if (video_urls.size() == 1 && iframe_links.empty())
        return make_entry(absolutize(video_urls[0]), 0, false);
    if (iframe_links.size() == 1 && video_urls.empty())
        return make_entry(absolutize(iframe_links[0]), 0, true);
    Value::Array entries;
    int index = 1;
    for (const auto& u : video_urls)
        entries.push_back(make_entry(absolutize(u), index++, false));
    for (const auto& u : iframe_links)
        entries.push_back(make_entry(absolutize(u), index++, true));
    Value extra = Value::object({});
    extra.set("description", str_or_null(description));
    extra.set("view_count",
              view_count ? Value(std::stod(*view_count)) : Value());
    extra.set("timestamp", ll_or_null(timestamp));
    return playlist_result(Value(entries), video_id, title, description,
                           false, extra);
IE_END

IE_CLASS(LifeEmbedIE, "life:embed",
         R"RE(https?://embed\.life\.ru/(?:embed|video)/(?P<id>[\da-f]{32}))RE")
    std::string video_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, video_id).value_or("");
    std::vector<Value> formats;
    std::optional<std::string> thumbnail;
    auto extract_m3u8 = [&](const std::string& manifest_url) {
        M3u8Opts o;
        o.m3u8_id = "m3u8";
        for (auto& f : ctx.m3u8_formats(manifest_url, video_id, o))
            formats.push_back(f);
    };
    auto extract_original = [&](const std::string& original_url) {
        Value f = Value::object({});
        f.set("url", Value(original_url));
        f.set("format_id",
              str_or_null(determine_ext(original_url, std::nullopt)));
        f.set("quality", Value(1));
        formats.push_back(f);
    };
    auto options_src =
        rx_opt({R"RE(options\s*=\s*({.+?});)RE"}, webpage, "options");
    Value playlist = Value::object({});
    if (options_src) {
        auto parsed = parse_json_ie(*options_src, video_id, nullptr, false);
        if (parsed && jget(*parsed, "playlist"))
            playlist = *jget(*parsed, "playlist");
    }
    if (playlist.is_object() && !playlist.as_object().empty()) {
        auto master = jstr(playlist, "master");
        if (master &&
            determine_ext(*master, std::nullopt).value_or("") == "m3u8") {
            std::string master_url = *master;
            if (master_url.rfind("http", 0) != 0)
                master_url = "https://embed.life.ru" +
                             (master_url.rfind("/", 0) == 0
                                  ? master_url
                                  : "/" + master_url);
            extract_m3u8(master_url);
        }
        if (auto original = jstr(playlist, "original"))
            extract_original(*original);
        thumbnail = jstr(playlist, "image");
    }
    if (formats.empty()) {
        for (const auto& file_url :
             find_all(R"RE("file"\s*:\s*"([^"]+))RE", webpage)) {
            std::string full = file_url;
            if (full.rfind("http", 0) != 0)
                full = "https://embed.life.ru" +
                       (full.rfind("/", 0) == 0 ? full : "/" + full);
            if (determine_ext(full, std::nullopt).value_or("") == "m3u8")
                extract_m3u8(full);
            else
                extract_original(full);
        }
    }
    if (!thumbnail)
        thumbnail =
            rx_opt({R"RE("image"\s*:\s*"([^"]+))RE"}, webpage, "thumbnail");
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(video_id));
    out.set("thumbnail", str_or_null(thumbnail));
    out.set("formats", formats_value(formats));
    return out;
IE_END

}  // namespace

void register_group61_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<N1InfoAssetIE>());
    out.push_back(std::make_shared<N1InfoIIE>());
    out.push_back(std::make_shared<GloboIE>());
    out.push_back(std::make_shared<GloboArticleIE>());
    out.push_back(std::make_shared<TvwIE>());
    out.push_back(std::make_shared<TvwNewsIE>());
    out.push_back(std::make_shared<TvwTvChannelsIE>());
    out.push_back(std::make_shared<HuyaVideoIE>());
    out.push_back(std::make_shared<HuyaLiveIE>());
    out.push_back(std::make_shared<LifeNewsIE>());
    out.push_back(std::make_shared<LifeEmbedIE>());
}

}  // namespace ytdlp
