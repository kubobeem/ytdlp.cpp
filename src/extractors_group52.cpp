// Site extractors, group 52. See extractors_group52.hpp.
#include "extractors_group52.hpp"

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

// ---- firsttv.py ----
IE_CLASS(FirstTVIE, "FirstTV",
         R"RE(https?://(?:www\.)?(?:sport)?1tv\.ru/(?:[^/?#]+/)+(?P<id>[^/?#]+))RE")
    std::string display_id = *match_id(url);
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    // Deviation: backreference tempered pattern split into two quote variants.
    auto playlist_path = rx_opt(
        ctx,
        {R"RE(data-playlist-url="(?P<url>[^"]+)")RE",
         R"RE(data-playlist-url='(?P<url>[^']+)')RE"},
        *webpage, "playlist url", "url");
    if (!playlist_path) throw ExtractorError("Unable to extract playlist url");
    std::string playlist_url =
        urljoin(url, unescape_html(*playlist_path)).value_or(*playlist_path);
    auto params = parse_qs(playlist_url);
    std::vector<std::string> item_ids;
    for (const char* key : {"video_id", "videos_ids[]", "news_ids[]"}) {
        if (const auto* values = params.get(key))
            item_ids.insert(item_ids.end(), values->begin(), values->end());
    }
    auto data = ctx.json(playlist_url, display_id);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    Value::Array entries;
    std::vector<Value> items;
    if (data->is_array()) {
        for (const auto& item : data->as_array()) {
            auto uid = jstr_or_num(item, "uid");
            if (!uid) continue;
            if (!item_ids.empty() &&
                std::find(item_ids.begin(), item_ids.end(), *uid) == item_ids.end())
                continue;
            items.push_back(item);
        }
    }
    for (const auto& item : items) {
        std::string video_id = jstr_or_num(item, "id").value_or(
            jstr_or_num(item, "uid").value_or(""));
        Value::Array formats;
        std::vector<Value> subtitle_dicts;
        if (const Value* sources = jget(item, "sources");
            sources && sources->is_array()) {
            for (const auto& source : sources->as_array()) {
                auto src = turl(source, "src");
                if (!src) continue;
                auto ext = mimetype2ext(jstr(source, "type"),
                                        determine_ext(*src, std::nullopt));
                std::string ext_str = ext.value_or("");
                if (ext_str == "m3u8") {
                    M3u8Opts o;
                    o.ext = "mp4";
                    o.m3u8_id = "hls";
                    o.fatal = false;
                    auto [fmts, subs] =
                        ctx.m3u8_formats_and_subtitles(*src, video_id, o);
                    for (auto& f : fmts) formats.push_back(f);
                    subtitle_dicts.push_back(subs);
                } else if (ext_str == "mpd") {
                    ManifestOpts o;
                    o.mpd_id = "dash";
                    o.fatal = false;
                    auto [fmts, subs] =
                        ctx.mpd_formats_and_subtitles(*src, video_id, o);
                    for (auto& f : fmts) formats.push_back(f);
                    subtitle_dicts.push_back(subs);
                } else {
                    auto tbr = rx_opt(ctx,
                                      {"_(\\d{3,})\\." + ext_str}, *src, "tbr");
                    Value format = Value::object({});
                    format.set("url", Value(*src));
                    format.set("ext", Value(ext_str));
                    std::string format_id = "http-" + ext_str;
                    if (tbr) format_id += "-" + *tbr;
                    format.set("format_id", Value(format_id));
                    format.set("tbr",
                               tbr ? ll_or_null(int_or_none(Value(*tbr))) : Value());
                    format.set("quality", Value(-10));
                    formats.push_back(format);
                }
            }
        }
        Value entry = Value::object({});
        entry.set("title", str_or_null(jstr(item, "title")));
        entry.set("thumbnail", str_or_null(turl(item, "poster")));
        const Value* timestamp = jget(item, "dvr_begin_at");
        entry.set("timestamp",
                  timestamp ? ll_or_null(int_or_none(*timestamp)) : Value());
        if (auto date_air = jstr(item, "date_air"))
            entry.set("upload_date", str_or_null(unified_strdate(*date_air)));
        const Value* duration = jget(item, "duration");
        entry.set("duration",
                  duration ? ll_or_null(int_or_none(*duration)) : Value());
        Value::Array chapters;
        if (const Value* episodes = jget(item, "episodes");
            episodes && episodes->is_array()) {
            for (const auto& episode : episodes->as_array()) {
                const Value* from = jget(episode, "from");
                auto start = from ? int_or_none(*from) : std::nullopt;
                if (!start) continue;
                Value chapter = Value::object({});
                chapter.set("start_time", ll_or_null(start));
                if (auto name = jstr(episode, "name"))
                    chapter.set("title", Value(unescape_html(*name)));
                const Value* to = jget(episode, "to");
                chapter.set("end_time",
                            to ? ll_or_null(int_or_none(*to)) : Value());
                chapters.push_back(chapter);
            }
        }
        entry.set("chapters", Value(chapters));
        entry.set("id", Value(video_id));
        entry.set("formats", Value(formats));
        entry.set("subtitles", merge_subtitles(subtitle_dicts));
        entries.push_back(entry);
    }
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    Value result = playlist_result(Value(entries), display_id,
                                   og_search_title(*webpage, o));
    if (auto thumbnail = og_search_thumbnail(*webpage, o))
        result.set("thumbnail", Value(*thumbnail));
    return result;
IE_END

IE_CLASS(FirstTVLiveIE, "FirstTVLive", R"RE(https?://(?:www\.)?1tv\.ru/live)RE")
    std::string display_id = "live";
    auto webpage = ctx.webpage(url, display_id, false);
    auto streams = ctx.json(
        "https://stream.1tv.ru/api/playlist/1tvch-v1_as_array.json", display_id);
    if (!streams) throw ExtractorError("Unable to download JSON metadata");
    std::optional<std::string> mpd_url;
    if (const Value* mpd = jget(*streams, "mpd"); mpd && mpd->is_array()) {
        for (const auto& entry : mpd->as_array()) {
            if (entry.is_string()) {
                mpd_url = url_or_none(entry.as_string());
                if (mpd_url) break;
            }
        }
    }
    if (!mpd_url) throw ExtractorError("Unable to extract mpd url");
    ManifestOpts o;
    o.mpd_id = "dash";
    auto [formats, subs] = ctx.mpd_formats_and_subtitles(*mpd_url, display_id, o);
    Value out = Value::object({});
    out.set("id", Value(display_id));
    SearchOpts so;
    so.fatal = false;
    out.set("title",
            webpage ? str_or_null(html_extract_title(*webpage, "title", so)) : Value());
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    out.set("is_live", Value(true));
    return out;
IE_END

// ---- megatvcom.py ----
std::map<std::string, std::string> megatv_player_attrs(const std::string& webpage) {
    std::map<std::string, std::string> attrs;
    auto element = get_element_html_by_id("player_div_id", webpage);
    if (!element) return attrs;
    Value raw = extract_attributes(*element);
    if (!raw.is_object()) return attrs;
    for (const auto& [key, value] : raw.as_object()) {
        if (key == "id" || !value.is_string()) continue;
        std::string name = key;
        if (name.rfind("data-kwik_", 0) == 0)
            name = name.substr(10);
        else if (name.rfind("data-", 0) == 0)
            name = name.substr(5);
        attrs[name] = value.as_string();
    }
    return attrs;
}

IE_CLASS(MegaTVComIE, "MegaTVCom",
         R"RE(https?://(?:www\.)?megatv\.com/(?:\d{4}/\d{2}/\d{2}|[^/]+/(?P<id>\d+))/(?P<slug>[^/]+))RE")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups.count("id") ? groups["id"] : "";
    std::string display_id = groups["slug"];
    bool is_article = video_id.empty();
    auto webpage = ctx.webpage(url, is_article ? display_id : video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    if (is_article) {
        video_id = rx_fatal(ctx, {R"RE(<article[^>]*\sid=["']Article_(\d+)["'])RE"},
                            *webpage, "article id");
    }
    auto player_attrs = megatv_player_attrs(*webpage);
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    std::optional<std::string> title;
    if (player_attrs.count("label")) title = player_attrs["label"];
    if (!title) title = og_search_title(*webpage, o);
    std::optional<std::string> description;
    if (auto element = get_element_by_class(
            is_article ? "article-wrapper" : "story_content", *webpage)) {
        static const std::regex script_re(R"RE(<script[^>]*>[^<]+</script>)RE");
        description = clean_html(std::regex_replace(*element, script_re, ""));
    }
    if (!description || description->empty())
        description = og_search_description(*webpage, o);
    std::optional<std::string> thumbnail;
    if (player_attrs.count("image")) thumbnail = player_attrs["image"];
    if (!thumbnail) thumbnail = og_search_thumbnail(*webpage, o);
    std::optional<long long> timestamp;
    if (auto published = meta_opt({"article:published_time"}, *webpage))
        timestamp = unified_timestamp(*published);
    if (!player_attrs.count("source"))
        throw ExtractorError("No source found");
    std::string source = player_attrs["source"];
    Value::Array formats;
    Value subtitles = Value::object({});
    auto ext = determine_ext(source, std::nullopt);
    if (ext && *ext == "m3u8") {
        M3u8Opts mo;
        mo.ext = "mp4";
        auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(source, video_id, mo);
        for (auto& f : fmts) formats.push_back(f);
        subtitles = subs;
    } else {
        Value format = Value::object({});
        format.set("url", Value(source));
        formats.push_back(format);
    }
    if (player_attrs.count("subs")) {
        Value entry = Value::object({});
        entry.set("url", Value(player_attrs["subs"]));
        Value extra = Value::object({});
        extra.set("und", Value(Value::Array{entry}));
        subtitles = merge_subtitles(std::vector<Value>{subtitles, extra});
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("display_id", Value(display_id));
    out.set("title", str_or_null(title));
    out.set("description", str_or_null(description));
    out.set("thumbnail", str_or_null(thumbnail));
    out.set("timestamp", ll_or_null(timestamp));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    return out;
IE_END

IE_CLASS(MegaTVComEmbedIE, "MegaTVComEmbed",
         R"RE((?:https?:)?//(?:www\.)?megatv\.com/embed/?\?p=(?P<id>\d+))RE")
    std::string video_id = *match_id(url);
    std::string fetch_url = url;
    if (fetch_url.rfind("//", 0) == 0) fetch_url = "https:" + fetch_url;
    auto webpage = ctx.webpage(fetch_url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto player_attrs = megatv_player_attrs(*webpage);
    std::optional<std::string> canonical_url;
    if (player_attrs.count("share_url")) canonical_url = player_attrs["share_url"];
    if (!canonical_url) {
        // Deviation: canonical link matched with two regexes instead of the
        // verbose upstream pattern.
        canonical_url = rx_opt(
            ctx,
            {R"RE(<link[^>]+rel=["']canonical["'][^>]+href=["']([^"']+)["'])RE",
             R"RE(<link[^>]+href=["']([^"']+)["'][^>]+rel=["']canonical["'])RE"},
            *webpage, "canonical url");
        if (canonical_url) canonical_url = unescape_html(*canonical_url);
    }
    if (!canonical_url) throw ExtractorError("canonical URL not found");
    auto params = parse_qs(*canonical_url);
    if (const auto* values = params.get("p");
        values && !values->empty())
        video_id = (*values)[0];
    // Deviation: HEAD redirect resolution approximated by fetching the
    // canonical URL and using the final URL.
    if (auto resolved = ctx.webpage(*canonical_url, video_id, false)) {
        (void)resolved;
    }
    return url_result(*canonical_url, std::string("MegaTVCom"), video_id);
IE_END

// ---- wppilot.py ----
// Deviation: no cache, cookies, or headers; guest endpoint always used.
std::vector<Value> wppilot_channel_list(ExtractContext& ctx) {
    auto webpage = ctx.webpage("https://pilot.wp.pl/tv/", std::nullopt);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto base = rx_opt(
        ctx,
        {R"RE(<script src="(https://wp-pilot-gatsby\.wpcdn\.pl/v[\d.-]+/desktop))RE"},
        *webpage, "gatsby build version");
    if (!base) throw ExtractorError("Unable to extract gatsby build version");
    std::string page_data_base_url = *base + "/page-data";
    auto page_data = ctx.json(page_data_base_url + "/tv/page-data.json", std::nullopt);
    if (!page_data) throw ExtractorError("Unable to download JSON metadata");
    if (const Value* hashes = jget(*page_data, "staticQueryHashes");
        hashes && hashes->is_array()) {
        for (const auto& hash : hashes->as_array()) {
            if (!hash.is_string()) continue;
            auto content = ctx.json(page_data_base_url + "/sq/d/" +
                                        hash.as_string() + ".json",
                                    std::nullopt, false);
            if (!content) continue;
            const Value* data = jget(*content, "data");
            const Value* all_channels = data ? jget(*data, "allChannels") : nullptr;
            const Value* nodes =
                all_channels ? jget(*all_channels, "nodes") : nullptr;
            if (nodes && nodes->is_array()) return nodes->as_array();
        }
    }
    throw ExtractorError("Unable to find the channel list");
}
Value wppilot_parse_channel(const Value& chan) {
    Value out = Value::object({});
    out.set("id", str_or_null(jstr_or_num(chan, "id")));
    out.set("title", str_or_null(jstr(chan, "name")));
    out.set("is_live", Value(true));
    Value::Array thumbnails;
    for (const char* key : {"thumbnail", "thumbnail_mobile", "icon"}) {
        if (auto thumb_url = jstr(chan, key)) {
            Value thumbnail = Value::object({});
            thumbnail.set("id", Value(key));
            thumbnail.set("url", Value(*thumb_url));
            thumbnails.push_back(thumbnail);
        }
    }
    out.set("thumbnails", Value(thumbnails));
    return out;
}

IE_CLASS(WPPilotIE, "WPPilot", R"RE((?:https?://pilot\.wp\.pl/tv/?#|wppilot:)(?P<id>[a-z\d-]+))RE")
    std::string video_id = *match_id(url);
    auto channel_list = wppilot_channel_list(ctx);
    bool numeric = !video_id.empty() &&
                   video_id.find_first_not_of("0123456789") == std::string::npos;
    std::string key = numeric ? "id" : "slug";
    Value channel = Value::object({});
    bool found = false;
    for (const auto& chan : channel_list) {
        if (jstr_or_num(chan, key).value_or("") == video_id) {
            channel = wppilot_parse_channel(chan);
            found = true;
            break;
        }
    }
    if (!found) throw ExtractorError("Channel not found");
    video_id = channel.get_string("id", video_id);
    auto video = ctx.json("https://pilot.wp.pl/api/v1/guest/channel/" + video_id +
                              "?device_type=web",
                          video_id);
    if (!video) throw ExtractorError("Unable to download JSON metadata");
    const Value* meta = jget(*video, "_meta");
    const Value* error = meta ? jget(*meta, "error") : nullptr;
    const Value* info = error ? jget(*error, "info") : nullptr;
    auto stream_token = info ? jstr(*info, "stream_token") : std::nullopt;
    if (stream_token) {
        // Deviation: close-session POST sent as query string.
        auto close = ctx.json("https://pilot.wp.pl/api/v1/channels/close?channelId=" +
                                  video_id + "&t=" + *stream_token,
                              video_id, false);
        const Value* data = close ? jget(*close, "data") : nullptr;
        if (data && jstr(*data, "status").value_or("") == "ok")
            return url_result(url, std::string("WPPilot"));
    }
    Value::Array formats;
    const Value* data = jget(*video, "data");
    const Value* stream_channel = data ? jget(*data, "stream_channel") : nullptr;
    if (stream_channel) {
        if (const Value* streams = jget(*stream_channel, "streams");
            streams && streams->is_array()) {
            for (const auto& fmt : streams->as_array()) {
                if (jstr(fmt, "type").value_or("") != "hls@live:abr") continue;
                const Value* urls = jget(fmt, "url");
                std::optional<std::string> stream_url;
                if (urls && urls->is_array() && !urls->as_array().empty() &&
                    urls->as_array()[0].is_string())
                    stream_url = urls->as_array()[0].as_string();
                else
                    stream_url = jstr(fmt, "url");
                if (!stream_url) continue;
                M3u8Opts o;
                o.live = true;
                for (auto& f : ctx.m3u8_formats(*stream_url, video_id, o))
                    formats.push_back(f);
            }
        }
    }
    channel.set("formats", Value(formats));
    return channel;
IE_END

IE_CLASS(WPPilotChannelsIE, "WPPilotChannels",
         R"RE((?:https?://pilot\.wp\.pl/(?:tv/?)?(?:\?[^#]*)?#?|wppilot:)$)RE")
    Value::Array entries;
    for (const auto& chan : wppilot_channel_list(ctx)) {
        Value entry = wppilot_parse_channel(chan);
        entry.set("_type", Value("url_transparent"));
        entry.set("url",
                  Value("wppilot:" + jstr_or_num(chan, "id").value_or("")));
        entry.set("ie_key", Value("WPPilot"));
        entries.push_back(entry);
    }
    return playlist_result(Value(entries), std::string("wppilot"),
                           std::string("WP Pilot"));
IE_END

// ---- fancode.py ----
// Deviation: login not ported; GraphQL POST sent as query parameter.
Value fancode_gql(ExtractContext& ctx, const std::string& video_id,
                  const std::string& data) {
    auto response = ctx.json("https://www.fancode.com/graphql?data=" + data,
                             video_id, false);
    if (!response) throw ExtractorError("Unable to download JSON metadata");
    return *response;
}

IE_CLASS(FancodeVodIE, "FancodeVod",
         R"RE(https?://(?:www\.)?fancode\.com/video/(?P<id>[0-9]+)\b)RE")
    std::string video_id = *match_id(url);
    std::string data =
        "{\"query\":\"query Video($id: Int\\\\u0021, $filter: SegmentFilter) "
        "{ media(id: $id, filter: $filter) { id contentId title contentId "
        "publishedTime totalViews totalUpvotes provider thumbnail { src } "
        "mediaSource {brightcove } duration isPremium isUserEntitled tags "
        "duration }}\",\"variables\":{\"id\":" +
        video_id +
        ",\"filter\":{\"contentDataType\":\"DEFAULT\"}},\"operationName\":"
        "\"Video\"}";
    Value metadata = fancode_gql(ctx, video_id, data);
    const Value* data_v = jget(metadata, "data");
    const Value* media = data_v ? jget(*data_v, "media") : nullptr;
    if (!media) throw ExtractorError("Unable to extract media");
    const Value* media_source = jget(*media, "mediaSource");
    auto brightcove_id =
        media_source ? jstr_or_num(*media_source, "brightcove") : std::nullopt;
    if (!brightcove_id)
        throw ExtractorError("Unable to extract brightcove Video ID");
    const Value* is_premium = jget(*media, "isPremium");
    if (is_premium && is_premium->truthy())
        throw ExtractorError(
            "This video is only available for registered users");
    Value out = Value::object({});
    out.set("_type", Value("url_transparent"));
    out.set("url", Value("https://players.brightcove.net/6008340455001/"
                         "default_default/index.html?videoId=" +
                         *brightcove_id));
    out.set("ie_key", Value("BrightcoveNew"));
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(*media, "title")));
    const Value* upvotes = jget(*media, "totalUpvotes");
    out.set("like_count", upvotes ? ll_or_null(int_or_none(*upvotes)) : Value());
    const Value* views = jget(*media, "totalViews");
    out.set("view_count", views ? ll_or_null(int_or_none(*views)) : Value());
    if (const Value* tags = jget(*media, "tags")) out.set("tags", *tags);
    if (auto published = jstr(*media, "publishedTime"))
        out.set("release_timestamp", ll_or_null(parse_iso8601(*published)));
    return out;
IE_END

IE_CLASS(FancodeLiveIE, "FancodeLive",
         R"RE(https?://(www\.)?fancode\.com/match/(?P<id>[0-9]+).+)RE")
    std::string video_id = *match_id(url);
    std::string data =
        "{\"query\":\"query MatchResponse($id: Int\\\\u0021, $isLoggedIn: "
        "Boolean\\\\u0021) { match: matchWithScores(id: $id) { id matchDesc "
        "mediaId videoStreamId videoStreamUrl { ...VideoSource } liveStreams "
        "{ videoStreamId videoStreamUrl { ...VideoSource } contentId } name "
        "startTime streamingStatus isPremium status metaTags bgImage { src } "
        "sport { name slug } tour { id name } squads { name shortName } } }"
        "fragment VideoSource on VideoSource { title description posterUrl "
        "url deliveryType playerType}\",\"variables\":{\"id\":" +
        video_id +
        ",\"isLoggedIn\":true},\"operationName\":\"MatchResponse\"}";
    Value info = fancode_gql(ctx, video_id, data);
    const Value* data_v = jget(info, "data");
    const Value* match = data_v ? jget(*data_v, "match") : nullptr;
    if (!match) throw ExtractorError("Unable to extract match");
    if (jstr(*match, "streamingStatus").value_or("") != "STARTED")
        throw ExtractorError("The stream can't be accessed");
    const Value* stream = jget(*match, "videoStreamUrl");
    std::optional<std::string> stream_url =
        stream ? jstr(*stream, "url") : std::nullopt;
    auto formats = ctx.akamai_formats(stream_url.value_or(""), video_id);
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(*match, "name")));
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    if (stream) {
        auto ext = mimetype2ext(jstr(*stream, "deliveryType"), std::nullopt);
        out.set("ext", str_or_null(ext));
    }
    out.set("is_live", Value(true));
    if (auto start = jstr(*match, "startTime"))
        out.set("release_timestamp", ll_or_null(parse_iso8601(*start)));
    return out;
IE_END

// ---- kika.py ----
IE_CLASS(KikaIE, "Kika",
         R"RE(https?://(?:www\.)?kika\.de/[\w/-]+/videos/(?P<id>[a-z-]+\d+))RE")
    std::string video_id = *match_id(url);
    auto doc = ctx.json("https://www.kika.de/_next-api/proxy/v1/videos/" + video_id,
                        video_id);
    if (!doc) throw ExtractorError("Unable to download JSON metadata");
    const Value* assets = jget(*doc, "assets");
    std::string assets_url = assets ? jstr(*assets, "url").value_or("") : "";
    auto video_assets = ctx.json(assets_url, video_id);
    if (!video_assets) throw ExtractorError("Unable to download JSON metadata");
    Value subtitles = Value::object({});
    const Value* has_subtitle = jget(*doc, "hasSubtitle");
    if (has_subtitle && has_subtitle->truthy()) {
        Value::Array de;
        if (auto ttml = turl(*video_assets, "videoSubtitle")) {
            Value entry = Value::object({});
            entry.set("url", Value(*ttml));
            entry.set("ext", Value("ttml"));
            de.push_back(entry);
        }
        if (auto webvtt = turl(*video_assets, "webvttUrl")) {
            Value entry = Value::object({});
            entry.set("url", Value(*webvtt));
            entry.set("ext", Value("vtt"));
            de.push_back(entry);
        }
        if (!de.empty()) subtitles.set("de", Value(de));
    }
    Value::Array formats;
    if (const Value* media_list = jget(*video_assets, "assets");
        media_list && media_list->is_array()) {
        for (const auto& media : media_list->as_array()) {
            auto stream_url = turl(media, "url");
            if (!stream_url) continue;
            auto ext = determine_ext(*stream_url, std::nullopt);
            if (ext && *ext == "m3u8") {
                M3u8Opts o;
                o.ext = "mp4";
                o.m3u8_id = "hls";
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*stream_url, video_id, o))
                    formats.push_back(f);
            } else {
                Value format = Value::object({});
                format.set("url", Value(*stream_url));
                format.set("format_id", str_or_null(ext));
                const Value* width = jget(media, "frameWidth");
                format.set("width",
                           width ? ll_or_null(int_or_none(*width)) : Value());
                const Value* height = jget(media, "frameHeight");
                format.set("height",
                           height ? ll_or_null(int_or_none(*height)) : Value());
                const Value* filesize = jget(media, "fileSize");
                auto filesize_v =
                    filesize ? int_or_none(*filesize) : std::nullopt;
                if (filesize_v && *filesize_v != 0)
                    format.set("filesize", ll_or_null(filesize_v));
                const Value* abr = jget(media, "bitrateAudio");
                auto abr_v = abr ? int_or_none(*abr) : std::nullopt;
                format.set("abr",
                           abr_v && *abr_v != -1 ? ll_or_null(abr_v) : Value());
                const Value* vbr = jget(media, "bitrateVideo");
                auto vbr_v = vbr ? int_or_none(*vbr) : std::nullopt;
                format.set("vbr",
                           vbr_v && *vbr_v != -1 ? ll_or_null(vbr_v) : Value());
                formats.push_back(format);
            }
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    out.set("title", str_or_null(jstr(*doc, "title")));
    out.set("description", str_or_null(jstr(*doc, "description")));
    if (auto date = jstr(*doc, "date"))
        out.set("timestamp", ll_or_null(parse_iso8601(*date)));
    if (auto modified = jstr(*doc, "modificationDate"))
        out.set("modified_timestamp", ll_or_null(parse_iso8601(*modified)));
    const Value* duration_seconds = jget(*doc, "durationInSeconds");
    auto duration = duration_seconds ? int_or_none(*duration_seconds)
                                     : std::nullopt;
    if (!duration) {
        const Value* duration_v = jget(*doc, "duration");
        if (duration_v) {
            auto parsed = parse_duration(*duration_v);
            if (parsed) duration = static_cast<long long>(*parsed);
        }
    }
    out.set("duration", ll_or_null(duration));
    const Value* episode = jget(*doc, "episodeNumber");
    out.set("episode_number", episode ? ll_or_null(int_or_none(*episode)) : Value());
    const Value* season = jget(*doc, "season");
    out.set("season_number", season ? ll_or_null(int_or_none(*season)) : Value());
    return out;
IE_END

IE_CLASS(KikaPlaylistIE, "KikaPlaylist",
         R"RE(https?://(?:www\.)?kika\.de/[\w-]+/(?P<id>[a-z-]+\d+))RE")
    std::string playlist_id = *match_id(url);
    auto brand = ctx.json("https://www.kika.de/_next-api/proxy/v1/brands/" +
                              playlist_id,
                          playlist_id);
    if (!brand) throw ExtractorError("Unable to download JSON metadata");
    const Value* subchannel = jget(*brand, "videoSubchannel");
    std::string playlist_url =
        subchannel ? jstr(*subchannel, "videosPageUrl").value_or("") : "";
    Value::Array entries;
    for (int page = 0; page < 100 && !playlist_url.empty(); ++page) {
        auto data = ctx.json(playlist_url, playlist_id);
        if (!data) break;
        if (const Value* content = jget(*data, "content");
            content && content->is_array()) {
            for (const auto& item : content->as_array()) {
                const Value* api = jget(item, "api");
                auto item_url = api ? turl(*api, "url") : std::nullopt;
                if (!item_url) continue;
                Value entry = url_result(*item_url, std::string("Kika"),
                                         jstr_or_num(item, "id"),
                                         jstr(item, "title"));
                const Value* duration = jget(item, "duration");
                if (duration)
                    entry.set("duration", ll_or_null(int_or_none(*duration)));
                if (auto date = jstr(item, "date"))
                    entry.set("timestamp", ll_or_null(parse_iso8601(*date)));
                entries.push_back(entry);
            }
        }
        const Value* links = jget(*data, "links");
        auto next = links ? turl(*links, "next") : std::nullopt;
        playlist_url = next.value_or("");
    }
    return playlist_result(Value(entries), playlist_id, jstr(*brand, "title"),
                           jstr(*brand, "description"));
IE_END

}  // namespace

void register_group52_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<FirstTVIE>());
    out.push_back(std::make_shared<FirstTVLiveIE>());
    out.push_back(std::make_shared<MegaTVComIE>());
    out.push_back(std::make_shared<MegaTVComEmbedIE>());
    out.push_back(std::make_shared<WPPilotIE>());
    out.push_back(std::make_shared<WPPilotChannelsIE>());
    out.push_back(std::make_shared<FancodeVodIE>());
    out.push_back(std::make_shared<FancodeLiveIE>());
    out.push_back(std::make_shared<KikaIE>());
    out.push_back(std::make_shared<KikaPlaylistIE>());
}

}  // namespace ytdlp
