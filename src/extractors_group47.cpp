// Site extractors, group 47. See extractors_group47.hpp.
#include "extractors_group47.hpp"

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

// ---- dispeak.py (_WORKING=False upstream) ----
// Deviation: XML read with regexes instead of XPath.
IE_CLASS(DigitallySpeakingIE, "DigitallySpeaking",
         R"RE(https?://(?:s?evt\.dispeak|events\.digitallyspeaking)\.com/(?:[^/]+/)+xml/(?P<id>[^.]+)\.xml)RE")
    std::string video_id = *match_id(url);
    auto xml = ctx.webpage(url, video_id);
    if (!xml) throw ExtractorError("Unable to download XML");
    auto tag_text = [&](const std::string& block, const std::string& tag) {
        return rx_opt(ctx, {"<" + tag + ">([^<]*)</" + tag + ">"}, block, tag);
    };
    std::string metadata = *xml;
    if (auto m = rx_opt(ctx, {R"RE(<metadata>([\s\S]*?)</metadata>)RE"}, *xml, "metadata"))
        metadata = *m;
    Value::Array formats;
    std::optional<std::string> video_root;
    if (auto mp4_video = tag_text(metadata, "mp4video")) {
        if (auto root = rx_opt(ctx, {R"RE(^(https?://.*?/))RE"}, *mp4_video, "root"))
            video_root = root;
    }
    if (!video_root) {
        if (auto http_host = tag_text(metadata, "httpHost"))
            video_root = "http://" + *http_host + "/";
    }
    if (!video_root) video_root = "http://s3-2u.digitallyspeaking.com/";
    static const std::regex mbr_re(R"RE(<MBRVideo>([\s\S]*?)</MBRVideo>)RE");
    auto begin = std::sregex_iterator(metadata.begin(), metadata.end(), mbr_re);
    bool has_mbr = false;
    for (auto it = begin; it != std::sregex_iterator(); ++it) {
        has_mbr = true;
        std::string block = (*it)[1].str();
        auto stream_name = tag_text(block, "streamName");
        if (!stream_name) throw ExtractorError("Unable to extract streamName");
        std::string video_path = *stream_name;
        if (video_path.rfind("mp4:", 0) == 0) video_path = video_path.substr(4);
        auto bitrate = tag_text(block, "bitrate");
        Value format = Value::object({});
        format.set("format_id", str_or_null(bitrate));
        format.set("url", Value(*video_root + video_path));
        format.set("tbr", bitrate ? ll_or_null(str_to_int(*bitrate)) : Value());
        auto vbr = rx_opt(ctx, {R"RE(-(\d+)\.mp4)RE"}, video_path, "vbr");
        format.set("vbr", vbr ? ll_or_null(str_to_int(*vbr)) : Value());
        formats.push_back(format);
    }
    if (!has_mbr) {
        auto akamai_url = tag_text(metadata, "akamaiHost");
        if (!akamai_url) throw ExtractorError("Unable to extract akamaiHost");
        static const std::regex audio_re(R"RE(<audio\b[^>]*\burl="([^"]*)"[^>]*\bcode="([^"]*)")RE");
        auto abegin = std::sregex_iterator(metadata.begin(), metadata.end(), audio_re);
        for (auto it = abegin; it != std::sregex_iterator(); ++it) {
            std::string play_path = (*it)[1].str();
            if (play_path.size() > 4 && play_path.substr(play_path.size() - 4) == ".flv")
                play_path = play_path.substr(0, play_path.size() - 4);
            Value format = Value::object({});
            format.set("url", Value("rtmp://" + *akamai_url + "/ondemand?ovpfv=1.1"));
            format.set("play_path", Value(play_path));
            format.set("ext", Value("flv"));
            format.set("vcodec", Value("none"));
            format.set("quality", Value(1));
            format.set("format_id", Value((*it)[2].str()));
            formats.push_back(format);
        }
        for (const auto& [key, format_id, preference] :
             {std::tuple{"slide", "slides", -2}, std::tuple{"speaker", "speaker", -1}}) {
            auto video_path = tag_text(metadata, std::string(key) + "Video");
            if (!video_path) continue;
            std::string play_path = *video_path;
            if (play_path.size() > 4 && play_path.substr(play_path.size() - 4) == ".flv")
                play_path = play_path.substr(0, play_path.size() - 4);
            Value format = Value::object({});
            format.set("url", Value("rtmp://" + *akamai_url + "/ondemand?ovpfv=1.1"));
            format.set("play_path", Value(play_path));
            format.set("ext", Value("flv"));
            format.set("format_note", Value(std::string(key) + " video"));
            format.set("quality", Value(preference));
            format.set("format_id", Value(format_id));
            formats.push_back(format);
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", Value(formats));
    auto title = tag_text(metadata, "title");
    if (!title) throw ExtractorError("Unable to extract title");
    out.set("title", Value(*title));
    auto end_time = tag_text(metadata, "endTime");
    out.set("duration", end_time ? ll_or_null(parse_duration(*end_time)) : Value());
    out.set("creator", str_or_null(tag_text(metadata, "speaker")));
    return out;
IE_END

// ---- piksel.py ----
// Deviation: SMIL transform_source not applied (fetcher has no transform).
IE_CLASS(PikselIE, "Piksel",
         R"RE(https?://(?:(?:player\.(?:olympusattelecom|vibebyvista)|(?:api|player)\.multicastmedia|(?:api-ovp|player)\.piksel)\.(?:com|tech)|(?:mz-edge\.stream\.co|movie-s\.nhk\.or)\.jp|vidego\.baltimorecity\.gov)/v/(?:refid/(?P<refid>[^/]+)/prefid/)?(?P<id>[\w-]+))RE")
    auto groups = match_valid_url(url).first;
    std::string display_id = groups["id"];
    std::optional<std::string> ref_id;
    if (groups.count("refid")) ref_id = groups["refid"];
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string app_token = rx_fatal(
        ctx,
        {R"RE(clientAPI\s*:\s*"([^"]+)")RE", R"RE(data-de-api-key\s*=\s*"([^"]+)")RE"},
        *webpage, "app token");
    auto call_api = [&](const std::string& resource, const std::string& query,
                        bool fatal) -> Value {
        std::string host = url.substr(0, url.find('/', url.find("://") + 3));
        auto response_json = ctx.json(host + "/ws/ws_" + resource + "/api/" + app_token +
                                          "/mode/json/apiv/5?" + query,
                                      display_id, fatal);
        Value response = Value::object({});
        if (response_json) {
            if (const Value* r = jget(*response_json, "response")) response = *r;
        }
        std::optional<std::string> failure;
        if (const Value* f = jget(response, "failure")) failure = jstr(*f, "reason");
        if (!response_json) failure = "Empty response from API";
        if (failure) {
            if (fatal) throw ExtractorError(*failure);
            if (ctx.warn) ctx.warn(*failure);
        }
        return response;
    };
    std::string query = ref_id ? "refid=" + *ref_id + "&prefid=" + display_id
                               : "v=" + display_id;
    Value program_response = call_api("program", query, true);
    const Value* ws = jget(program_response, "WsProgramResponse");
    const Value* program = ws ? jget(*ws, "program") : nullptr;
    if (!program) throw ExtractorError("Unable to extract program");
    std::string video_id = jstr_or_num(*program, "uuid").value_or(display_id);
    const Value* asset = jget(*program, "asset");
    Value video_data = asset ? *asset : Value::object({});
    std::string asset_type = jstr(video_data, "assetType")
                                 .value_or(jstr(video_data, "asset_type").value_or(""));
    Value::Array formats;
    auto process_asset_file = [&](const Value& asset_file) {
        auto http_url = jstr(asset_file, "http_url");
        if (!http_url) return;
        const Value* vbr_v = jget(asset_file, "videoBitrate");
        const Value* abr_v = jget(asset_file, "audioBitrate");
        auto vbr = vbr_v ? int_or_none(*vbr_v, 1024) : std::nullopt;
        auto abr = abr_v ? int_or_none(*abr_v, 1024) : std::nullopt;
        std::optional<long long> tbr;
        if (asset_type == "video") tbr = vbr.value_or(0) + abr.value_or(0);
        else if (asset_type == "audio") tbr = abr;
        Value format = Value::object({});
        format.set("format_id",
                   Value(tbr ? "http-" + std::to_string(*tbr) : std::string("http")));
        format.set("url", Value(unescape_html(*http_url)));
        format.set("vbr", ll_or_null(vbr));
        format.set("abr", ll_or_null(abr));
        const Value* width = jget(asset_file, "videoWidth");
        format.set("width", width ? ll_or_null(int_or_none(*width)) : Value());
        const Value* height = jget(asset_file, "videoHeight");
        format.set("height", height ? ll_or_null(int_or_none(*height)) : Value());
        const Value* filesize = jget(asset_file, "filesize");
        format.set("filesize", filesize ? ll_or_null(int_or_none(*filesize)) : Value());
        format.set("tbr", ll_or_null(tbr));
        formats.push_back(format);
    };
    if (const Value* files = jget(video_data, "assetFiles");
        files && files->is_array())
        for (const auto& f : files->as_array()) process_asset_file(f);
    if (const Value* reference = jget(video_data, "referenceFile"))
        process_asset_file(*reference);
    if (formats.empty()) {
        auto asset_id = jstr_or_num(video_data, "assetid");
        if (!asset_id) asset_id = jstr_or_num(*program, "assetid");
        if (asset_id) {
            Value asset_response = call_api("asset_file", "assetid=" + *asset_id, false);
            const Value* ws_asset = jget(asset_response, "WsAssetFileResponse");
            const Value* asset_files = ws_asset ? jget(*ws_asset, "AssetFiles") : nullptr;
            if (asset_files && asset_files->is_array())
                for (const auto& f : asset_files->as_array()) process_asset_file(f);
        }
    }
    std::optional<std::string> m3u8_url;
    for (const char* key :
         {"m3u8iPadURL", "ipadM3u8Url", "m3u8AndroidURL", "m3u8iPhoneURL", "iphoneM3u8Url"}) {
        if (auto v = jstr(video_data, key)) {
            m3u8_url = v;
            break;
        }
    }
    if (m3u8_url) {
        M3u8Opts o;
        o.ext = "mp4";
        o.m3u8_id = "hls";
        o.fatal = false;
        for (auto& f : ctx.m3u8_formats(*m3u8_url, video_id, o)) formats.push_back(f);
    }
    std::optional<std::string> smil_url;
    for (const char* key : {"httpSmil", "hdSmil", "rtmpSmil"}) {
        if (auto v = jstr(video_data, key)) {
            smil_url = v;
            break;
        }
    }
    if (smil_url) {
        std::string transformed = *smil_url;
        static const std::regex od_re(R"RE(/od/[^/]+/)RE");
        transformed = std::regex_replace(transformed, od_re, "/od/http/");
        ManifestOpts o;
        o.fatal = false;
        for (auto& f : ctx.smil_formats(transformed, video_id, o)) formats.push_back(f);
    }
    Value subtitles = Value::object({});
    if (const Value* captions = jget(video_data, "captions");
        captions && captions->is_array()) {
        for (const auto& caption : captions->as_array()) {
            auto caption_url = jstr(caption, "url");
            if (!caption_url) continue;
            std::string locale = jstr(caption, "locale").value_or("en");
            Value::Array list;
            if (const Value* existing = subtitles.find(locale);
                existing && existing->is_array())
                list = existing->as_array();
            Value sub = Value::object({});
            sub.set("url", Value(*caption_url));
            list.push_back(sub);
            subtitles.set(locale, Value(list));
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(video_data, "title")));
    out.set("description", str_or_null(jstr(video_data, "description")));
    out.set("thumbnail", str_or_null(jstr(video_data, "thumbnailUrl")));
    if (auto date = jstr(video_data, "dateadd"))
        out.set("timestamp", ll_or_null(parse_iso8601(*date)));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    out.set("_format_sort_fields", Value(Value::Array{Value("tbr")}));
    return out;
IE_END

// ---- icareus.py ----
// Deviation: POST data cannot be sent via fetcher (query string used);
// _search_json_ld approximated.
IE_CLASS(IcareusIE, "Icareus",
         R"RE((?P<base_url>https?://(?:www\.)?(?:asahitv\.fi|helsinkikanava\.fi|hyvinvointitv\.fi|inez\.fi|permanto\.fi|suite\.icareus\.com|videos\.minifiddlers\.org))/[^?#]+/player/[^?#]+\?(?:[^#]+&)?(?:assetId|eventId)=(?P<id>\d+))RE")
    auto groups = match_valid_url(url).first;
    std::string base_url = groups["base_url"];
    std::string temp_id = groups["id"];
    auto webpage = ctx.webpage(url, temp_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string video_id = rx_fatal(
        ctx, {R"RE(_icareus\['itemId'\]\s*=\s*'(\d+)')RE"}, *webpage, "video_id");
    std::string organization_id = rx_fatal(
        ctx, {R"RE(_icareus\['organizationId'\]\s*=\s*'(\d+)')RE"}, *webpage,
        "organization_id");
    std::string api_base = rx_fatal(
        ctx, {R"RE(var\s+publishingServiceURL\s*=\s*"(http[^"]+)")RE"}, *webpage,
        "api_base");
    std::string token = rx_fatal(
        ctx, {R"RE(_icareus\['token'\]\s*=\s*'([a-f0-9]+)')RE"}, *webpage,
        "icareus_token");
    auto assets = ctx.json(api_base + "?version=03&action=getAssetPlaybackUrls" +
                               "&organizationId=" + organization_id +
                               "&assetId=" + video_id + "&token=" + token,
                           video_id);
    if (!assets) throw ExtractorError("Unable to download JSON metadata");
    Value subtitles = Value::object({});
    if (const Value* subs = jget(*assets, "subtitles"); subs && subs->is_array()) {
        for (const auto& sub : subs->as_array()) {
            if (!sub.is_array() || sub.as_array().size() < 3) continue;
            std::string desc = sub.as_array()[1].is_string()
                                   ? sub.as_array()[1].as_string()
                                   : "";
            std::string lang = desc.substr(0, desc.find(' '));
            if (!lang.empty() && lang.back() == ':') lang.pop_back();
            Value entry = Value::object({});
            entry.set("url", sub.as_array()[2].is_string()
                                 ? str_or_null(url_or_none(sub.as_array()[2].as_string()))
                                 : Value());
            subtitles.set(lang, Value(Value::Array{entry}));
        }
    }
    Value::Array formats;
    if (const Value* audio_urls = jget(*assets, "audio_urls");
        audio_urls && audio_urls->is_array()) {
        for (const auto& item : audio_urls->as_array()) {
            auto item_url = turl(item, "url");
            if (!item_url) continue;
            std::string name = jstr(item, "name").value_or("");
            Value format = Value::object({});
            format.set("format", Value(name));
            format.set("format_id", Value("audio"));
            format.set("vcodec", Value("none"));
            format.set("url", Value(*item_url));
            auto bitrate = rx_opt(ctx, {R"RE(\((\d+)\s*k\))RE"}, name, "audio bitrate");
            format.set("tbr", bitrate ? ll_or_null(str_to_int(*bitrate)) : Value());
            formats.push_back(format);
        }
    }
    if (const Value* urls = jget(*assets, "urls"); urls && urls->is_array()) {
        for (const auto& item : urls->as_array()) {
            auto video_url = turl(item, "url");
            if (!video_url) continue;
            auto ext = determine_ext(*video_url, std::nullopt);
            if (ext && *ext == "m3u8") {
                M3u8Opts o;
                o.ext = "mp4";
                o.m3u8_id = "hls";
                o.fatal = false;
                auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(*video_url, video_id, o);
                for (auto& f : fmts) formats.push_back(f);
                subtitles = merge_subtitles(std::vector<Value>{subtitles, subs});
            } else {
                std::string name = jstr(item, "name").value_or("");
                Value format = Value::object({});
                format.set("url", Value(*video_url));
                format.set("format", Value(name));
                format.set("tbr", ll_or_null(parse_bitrate(name)));
                format.set("format_id", str_or_null(jstr_or_num(item, "id")));
                for (const auto& [key, value] : parse_resolution(name))
                    format.set(key, Value(static_cast<double>(value)));
                formats.push_back(format);
            }
        }
    }
    std::optional<std::string> title = og_search_title(*webpage);
    std::optional<std::string> description = og_search_description(*webpage);
    std::optional<long long> timestamp;
    std::optional<long long> duration;
    std::optional<std::string> thumbnail = og_search_thumbnail(*webpage);
    auto asset_token = rx_opt(
        ctx, {R"RE(data\s*:\s*\{action:"getAsset".*?token:'([a-f0-9]+)\'})RE"}, *webpage,
        "token");
    if (!title && asset_token) {
        auto metadata = ctx.json(base_url + "/icareus-suite-api-portlet/publishing" +
                                     "?version=03&action=getAsset&organizationId=" +
                                     organization_id + "&assetId=" + video_id +
                                     "&languageId=en_US&userId=0&token=" + *asset_token,
                                 video_id, false);
        if (metadata) {
            title = jstr(*metadata, "name");
            description = jstr(*metadata, "description");
            const Value* date = jget(*metadata, "date");
            if (date) timestamp = int_or_none(*date, 1000);
            const Value* dur = jget(*metadata, "duration");
            if (dur) duration = int_or_none(*dur);
            thumbnail = turl(*metadata, "thumbnailMedium");
        }
    } else if (!title) {
        if (auto live_title =
                get_element_by_class("unpublished-info-item future-event-title", *webpage)) {
            title = live_title;
            description = get_element_by_class(
                "unpublished-info-item future-event-description", *webpage);
            auto start = rx_opt(ctx, {R"RE(var startEvent\s*=\s*(\d+);)RE"}, *webpage,
                                "uploadDate");
            if (start) timestamp = int_or_none(Value(*start), 1000);
        }
    }
    if (!thumbnail) thumbnail = turl(*assets, "thumbnail");
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(title));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    out.set("description",
            description ? str_or_null(clean_html(*description)) : Value());
    out.set("timestamp", ll_or_null(timestamp));
    out.set("duration", ll_or_null(duration));
    if (thumbnail) {
        Value thumb = Value::object({});
        thumb.set("url", Value(*thumbnail));
        out.set("thumbnails", Value(Value::Array{thumb}));
    }
    return out;
IE_END

// ---- ntvru.py ----
// Deviation: XML read with regexes instead of XPath.
IE_CLASS(NTVRuIE, "NTVRu", R"RE(https?://(?:www\.)?ntv\.ru/(?:[^/#?]+/)*(?P<id>[^/?#&]+))RE")
    std::string display_id = *match_id(url);
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string video_id = rx_fatal(
        ctx,
        {R"RE(<meta property="ya:ovs:feed_url" content="https?://www\.ntv\.ru/(?:exp/)?video/(\d+))RE"},
        *webpage, "video id");
    auto player = ctx.webpage("http://www.ntv.ru/vi" + video_id + "/", video_id);
    if (!player) throw ExtractorError("Unable to download XML");
    auto tag_text = [&](const std::string& block, const std::string& tag) {
        return rx_opt(ctx, {"<" + tag + ">([^<]*)</" + tag + ">"}, block, tag);
    };
    std::string video_block = *player;
    if (auto v = rx_opt(ctx, {R"RE(<video>([\s\S]*?)</video>)RE"}, *player, "video"))
        video_block = *v;
    Value::Array formats;
    for (const char* prefix : {"", "hi", "webm"}) {
        auto video_url = tag_text(video_block, std::string(prefix) + "file");
        if (!video_url || !url_or_none(*video_url)) continue;
        Value format = Value::object({});
        format.set("url", Value(*video_url));
        auto size = tag_text(video_block, std::string(prefix) + "size");
        format.set("filesize", size ? ll_or_null(str_to_int(*size)) : Value());
        formats.push_back(format);
    }
    if (auto hls = tag_text(video_block, "hls")) {
        M3u8Opts o;
        o.m3u8_id = "hls";
        o.fatal = false;
        for (auto& f : ctx.m3u8_formats(*hls, video_id, o)) formats.push_back(f);
    }
    if (auto dash = tag_text(video_block, "dash")) {
        ManifestOpts o;
        o.mpd_id = "dash";
        o.fatal = false;
        for (auto& f : ctx.mpd_formats(*dash, video_id, o)) formats.push_back(f);
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", Value(formats));
    auto set_text = [&](const char* key, const std::string& block, const char* tag) {
        if (auto v = tag_text(block, tag)) out.set(key, Value(unescape_html(*v)));
    };
    set_text("title", *player, "title");
    set_text("description", *player, "description");
    if (auto v = tag_text(video_block, "totaltime"))
        out.set("duration", ll_or_null(str_to_int(*v)));
    if (auto v = tag_text(video_block, "views"))
        out.set("view_count", ll_or_null(str_to_int(*v)));
    if (auto v = tag_text(video_block, "splash"))
        out.set("thumbnail", str_or_null(url_or_none(*v)));
    auto metadata = ctx.webpage("https://www.ntv.ru/exp/video/" + video_id, video_id);
    if (metadata) {
        set_text("title", *metadata, "title");
        set_text("description", *metadata, "description");
        if (auto v = tag_text(*metadata, "duration"))
            out.set("duration", ll_or_null(str_to_int(*v)));
        if (auto v = tag_text(*metadata, "create_date"))
            out.set("timestamp", ll_or_null(parse_iso8601(*v)));
        if (auto v = tag_text(*metadata, "upload_date"))
            out.set("release_timestamp", ll_or_null(parse_iso8601(*v)));
        if (auto v = tag_text(*metadata, "modify_date"))
            out.set("modified_timestamp", ll_or_null(parse_iso8601(*v)));
        if (auto v = tag_text(*metadata, "tag")) {
            Value::Array tags;
            size_t pos = 0;
            while (pos <= v->size()) {
                size_t comma = v->find(',', pos);
                std::string part = trim(v->substr(
                    pos, comma == std::string::npos ? std::string::npos : comma - pos));
                if (!part.empty()) tags.push_back(Value(part));
                if (comma == std::string::npos) break;
                pos = comma + 1;
            }
            out.set("tags", Value(tags));
        }
        if (auto v = tag_text(*metadata, "views_total"))
            out.set("view_count", ll_or_null(str_to_int(*v)));
        if (auto v = tag_text(*metadata, "comments"))
            out.set("comment_count", ll_or_null(str_to_int(*v)));
    }
    return out;
IE_END

// ---- mgtv.py ----
// Deviation: tk2 token is a fixed placeholder (uuid/time based upstream);
// geo headers/cookies cannot be sent via fetcher.
IE_CLASS(MGTVIE, "MGTV", R"RE(https?://(?:w(?:ww)?\.)?mgtv\.com/[bsv]/(?:[^/?#]+/)*(?P<id>\d+)\.html)RE")
    std::string video_id = *match_id(url);
    const std::string tk2 = "dG9rZW4";
    auto api = ctx.json("https://pcweb.api.mgtv.com/player/video?tk2=" + tk2 +
                            "&video_id=" + video_id + "&type=pch5",
                        video_id);
    if (!api) throw ExtractorError("Unable to download JSON metadata");
    const Value* api_data = jget(*api, "data");
    Value api_info = api_data ? *api_data : Value::object({});
    const Value* atc = jget(api_info, "atc");
    std::string pm2 = atc ? jstr_or_num(*atc, "pm2").value_or("") : "";
    auto stream = ctx.json(
        "https://tinker.glb.mgtv.com/player/getSource?_support=10000000&tk2=" + tk2 +
            "&pm2=" + pm2 + "&video_id=" + video_id +
            "&type=pch5&auth_mode=1&cxid=&supportMse=1&src=intelmgtv&abroad=10"
            "&allowedRC=1",
        video_id);
    if (!stream) throw ExtractorError("Unable to download JSON metadata");
    const Value* stream_data_v = jget(*stream, "data");
    Value stream_data = stream_data_v ? *stream_data_v : Value::object({});
    std::optional<std::string> stream_domain;
    if (const Value* domains = jget(stream_data, "stream_domain");
        domains && domains->is_array()) {
        for (const auto& d : domains->as_array()) {
            if (d.is_string() && url_or_none(d.as_string())) {
                stream_domain = d.as_string();
                break;
            }
        }
    }
    static const std::map<std::string, std::pair<std::string, std::string>> kResolutions = {
        {"\xe6\xa0\x87\xe6\xb8\x85", {"480p", "854x480"}},
        {"\xe9\xab\x98\xe6\xb8\x85", {"540p", "960x540"}},
        {"\xe8\xb6\x85\xe6\xb8\x85", {"720p", "1280x720"}},
        {"\xe8\x93\x9d\xe5\x85\x89", {"1080p", "1920x1080"}},
    };
    Value::Array formats;
    if (const Value* streams = jget(stream_data, "stream");
        streams && streams->is_array()) {
        int idx = 0;
        for (const auto& s : streams->as_array()) {
            ++idx;
            auto stream_url = jstr(s, "url");
            if (!stream_url) continue;
            std::string stream_name = jstr(s, "name").value_or(
                jstr(s, "standardName").value_or(jstr(s, "barName").value_or("")));
            std::optional<std::string> resolution;
            if (kResolutions.count(stream_name)) {
                resolution = jstr(s, "scale").value_or("") == "16:9"
                                 ? kResolutions.at(stream_name).second
                                 : kResolutions.at(stream_name).first;
            }
            std::string info_url = stream_domain
                                       ? urljoin(*stream_domain, *stream_url)
                                             .value_or(*stream_url)
                                       : *stream_url;
            auto info_json = ctx.json(info_url, video_id, false);
            std::optional<std::string> format_url;
            if (info_json) format_url = turl(*info_json, "info");
            if (!format_url) continue;
            std::optional<long long> tbr;
            if (const Value* filebitrate = jget(s, "filebitrate"))
                tbr = int_or_none(*filebitrate);
            if (!tbr) {
                if (auto m = rx_opt(ctx, {R"RE(_(\d+)_mp4/)RE"}, *format_url, "tbr"))
                    tbr = str_to_int(*m);
            }
            Value format = Value::object({});
            format.set("format_id", Value(tbr ? std::to_string(*tbr)
                                              : std::to_string(idx - 1)));
            format.set("url", Value(*format_url));
            format.set("ext", Value("mp4"));
            format.set("tbr", ll_or_null(tbr));
            format.set("vcodec", str_or_null(jstr(s, "videoFormat")));
            format.set("acodec", str_or_null(jstr(s, "audioFormat")));
            if (resolution)
                for (const auto& [key, value] : parse_resolution(*resolution))
                    format.set(key, Value(static_cast<double>(value)));
            format.set("protocol", Value("m3u8_native"));
            Value headers = Value::object({});
            headers.set("Referer", Value(url));
            format.set("http_headers", headers);
            format.set("format_note", Value(stream_name));
            formats.push_back(format);
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", Value(formats));
    const Value* info = jget(api_info, "info");
    if (info) {
        if (auto title = jstr(*info, "title")) out.set("title", Value(trim(*title)));
        out.set("description", str_or_null(jstr(*info, "desc")));
        const Value* duration = jget(*info, "duration");
        out.set("duration", duration ? ll_or_null(int_or_none(*duration)) : Value());
        out.set("thumbnail", str_or_null(turl(*info, "thumb")));
    }
    Value subtitles = Value::object({});
    auto sub_info = ctx.json(
        "https://pcweb.api.mgtv.com/video/title?videoId=" + video_id, video_id, false);
    if (sub_info && stream_domain) {
        const Value* data = jget(*sub_info, "data");
        const Value* title_list = data ? jget(*data, "title") : nullptr;
        if (title_list && title_list->is_array()) {
            for (const auto& sub : title_list->as_array()) {
                auto sub_path = jstr(sub, "url");
                if (!sub_path) continue;
                std::string locale = jstr(sub, "captionSimpleName").value_or("en");
                auto sub_json = ctx.json(*stream_domain + *sub_path, video_id, false);
                if (!sub_json) continue;
                auto sub_url = turl(*sub_json, "info");
                if (!sub_url) continue;
                std::string locale_lower = locale;
                std::transform(locale_lower.begin(), locale_lower.end(),
                               locale_lower.begin(),
                               [](unsigned char c) { return std::tolower(c); });
                Value entry = Value::object({});
                entry.set("url", Value(*sub_url));
                entry.set("name", str_or_null(jstr(sub, "name")));
                entry.set("ext", Value("srt"));
                subtitles.set(locale_lower, Value(Value::Array{entry}));
            }
        }
    }
    out.set("subtitles", subtitles);
    return out;
IE_END

// ---- playtvak.py (_WORKING=False upstream) ----
IE_CLASS(PlaytvakIE, "Playtvak",
         R"RE(https?://(?:.+?\.)?(?:playtvak|idnes|lidovky|metro)\.cz/.*\?(?:c|idvideo)=(?P<id>[^&]+))RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string info_url = rx_fatal(
        ctx, {R"RE(Misc\.video(?:FLV)?\(\s*{\s*data\s*:\s*"([^"]+)")RE"}, *webpage,
        "info url");
    std::string separator = info_url.find('?') == std::string::npos ? "?" : "&";
    auto json_text = ctx.webpage(info_url + separator + "reklama=0&type=js", video_id);
    if (!json_text) throw ExtractorError("Unable to download JSON metadata");
    size_t json_start = json_text->find('{');
    size_t json_end = json_text->rfind('}');
    if (json_start == std::string::npos || json_end == std::string::npos)
        throw ExtractorError("Unable to parse JSON");
    auto json_info = parse_json_ie(
        json_text->substr(json_start, json_end - json_start + 1), video_id);
    if (!json_info) throw ExtractorError("Unable to parse JSON");
    const Value* item = nullptr;
    if (const Value* items = jget(*json_info, "items"); items && items->is_array()) {
        for (const auto& i : items->as_array()) {
            std::string type = jstr(i, "type").value_or("");
            if (type == "video" || type == "stream") {
                item = &i;
                break;
            }
        }
    }
    if (!item) throw ExtractorError("No suitable stream found");
    auto quality_of = [](const std::string& q) -> std::optional<long long> {
        if (q == "low") return 0;
        if (q == "middle") return 1;
        if (q == "high") return 2;
        return std::nullopt;
    };
    Value::Array formats;
    if (const Value* videos = jget(*item, "video"); videos && videos->is_array()) {
        for (const auto& fmt : videos->as_array()) {
            auto video_url = jstr(fmt, "file");
            if (!video_url) continue;
            std::string format_name = jstr(fmt, "format").value_or("");
            std::string quality = jstr_or_num(fmt, "quality").value_or("");
            std::string ext;
            std::optional<long long> preference;
            if (format_name == "mp4" || format_name == "webm") ext = format_name;
            else if (format_name == "rtmp") ext = "flv";
            else if (format_name == "apple") {
                ext = "mp4";
                preference = -10;
            } else {
                continue;
            }
            Value format = Value::object({});
            format.set("url", Value(*video_url));
            format.set("ext", Value(ext));
            format.set("format_id", Value(format_name + "_" + quality));
            format.set("quality", ll_or_null(quality_of(quality)));
            format.set("preference", ll_or_null(preference));
            formats.push_back(format);
        }
    }
    bool is_live = jstr(*item, "type").value_or("") == "stream";
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(*item, "title")));
    std::optional<std::string> description = og_search_description(*webpage);
    if (!description) description = meta_opt({"description"}, *webpage);
    out.set("description", str_or_null(description));
    out.set("thumbnail", str_or_null(jstr(*item, "image")));
    std::optional<long long> duration;
    std::optional<long long> timestamp;
    if (!is_live) {
        const Value* length = jget(*item, "length");
        if (length) duration = int_or_none(*length);
        if (auto published = jstr(*item, "published")) {
            if (published->size() > 5)
                timestamp = parse_iso8601(published->substr(0, published->size() - 5));
        }
    }
    out.set("duration", ll_or_null(duration));
    out.set("timestamp", ll_or_null(timestamp));
    out.set("is_live", Value(is_live));
    out.set("formats", Value(formats));
    return out;
IE_END

// ---- plutotv.py (_WORKING=False upstream) ----
// Deviation: fixed clientID/sid placeholders instead of uuid1.
IE_CLASS(PlutoTVIE, "PlutoTV",
         R"RE(https?://(?:www\.)?pluto\.tv(?:/[^/]+)?/on-demand/(?P<video_type>movies|series)/(?P<series_or_movie_slug>[^/]+)(?:(?:/seasons?/(?P<season_no>\d+))?(?:/episode/(?P<episode_slug>[^/]+))?)?/?(?:$|[#?]))RE")
    auto groups = match_valid_url(url).first;
    std::string info_slug = groups["series_or_movie_slug"];
    auto video_json = ctx.json(
        "https://service-vod.clusters.pluto.tv/v3/vod/slugs/" + info_slug +
            "?appName=web&appVersion=na&clientID=00000000-0000-0000-0000-000000000000"
            "&clientModelNumber=na&serverSideAds=false&deviceMake=unknown"
            "&deviceModel=web&deviceType=web&deviceVersion=unknown"
            "&sid=00000000-0000-0000-0000-000000000000",
        info_slug);
    if (!video_json) throw ExtractorError("Unable to download JSON metadata");
    auto get_video_info = [&](const Value& video, const std::string& slug,
                              const std::optional<std::string>& series_name) {
        std::string video_id = jstr_or_num(video, "_id").value_or(slug);
        Value::Array formats;
        Value subtitles = Value::object({});
        const Value* stitched = jget(video, "stitched");
        const Value* urls = stitched ? jget(*stitched, "urls") : nullptr;
        if (urls && urls->is_array()) {
            for (const auto& video_url : urls->as_array()) {
                if (jstr(video_url, "type").value_or("") != "hls") continue;
                auto stream_url = turl(video_url, "url");
                if (!stream_url) continue;
                M3u8Opts o;
                o.ext = "mp4";
                o.m3u8_id = "hls";
                o.fatal = false;
                auto [fmts, subs] =
                    ctx.m3u8_formats_and_subtitles(*stream_url, video_id, o);
                for (auto& f : fmts) formats.push_back(f);
                subtitles = merge_subtitles(std::vector<Value>{subtitles, subs});
            }
        }
        // Ad-free variant discovery from segment URLs.
        std::set<std::string> m3u8_urls;
        for (const auto& fmt : formats) {
            auto fmt_url = jstr(fmt, "url");
            if (!fmt_url) continue;
            auto playlist = ctx.webpage(*fmt_url, video_id, false);
            if (!playlist) continue;
            static const std::regex seg1_re(R"RE(^(https?://.*/)0-(?:end|[0-9]+)/[^/]+\.ts$)RE",
                                            std::regex::multiline);
            static const std::regex seg2_re(R"RE(^(https?://.*/).+-0+[0-1]0\.ts$)RE",
                                            std::regex::multiline);
            std::smatch m;
            if (std::regex_search(*playlist, m, seg1_re)) {
                m3u8_urls.insert(m[1].str() + "0-end/master.m3u8");
                continue;
            }
            if (std::regex_search(*playlist, m, seg2_re))
                m3u8_urls.insert(m[1].str() + "master.m3u8");
        }
        Value::Array ad_free_formats;
        Value ad_free_subtitles = Value::object({});
        for (const auto& m3u8_url : m3u8_urls) {
            M3u8Opts o;
            o.ext = "mp4";
            o.m3u8_id = "hls";
            o.fatal = false;
            auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(m3u8_url, video_id, o);
            for (auto& f : fmts) ad_free_formats.push_back(f);
            ad_free_subtitles =
                merge_subtitles(std::vector<Value>{ad_free_subtitles, subs});
        }
        if (!ad_free_formats.empty()) {
            formats = ad_free_formats;
            subtitles = ad_free_subtitles;
        } else if (ctx.warn) {
            ctx.warn("Unable to find ad-free formats");
        }
        Value info = Value::object({});
        info.set("id", Value(video_id));
        info.set("formats", Value(formats));
        info.set("subtitles", subtitles);
        info.set("title", str_or_null(jstr(video, "name")));
        info.set("description", str_or_null(jstr(video, "description")));
        const Value* duration = jget(video, "duration");
        info.set("duration", duration ? ll_or_null(int_or_none(*duration, 1000)) : Value());
        if (series_name) {
            info.set("series", Value(*series_name));
            info.set("episode", str_or_null(jstr(video, "name")));
            const Value* season = jget(video, "season");
            info.set("season_number", season ? ll_or_null(int_or_none(*season)) : Value());
            const Value* number = jget(video, "number");
            info.set("episode_number", number ? ll_or_null(int_or_none(*number)) : Value());
        }
        return info;
    };
    if (groups["video_type"] == "series") {
        std::string series_name = jstr(*video_json, "name").value_or(info_slug);
        std::optional<long long> season_number;
        if (groups.count("season_no")) season_number = str_to_int(groups["season_no"]);
        std::optional<std::string> episode_slug;
        if (groups.count("episode_slug")) episode_slug = groups["episode_slug"];
        Value::Array videos;
        if (const Value* seasons = jget(*video_json, "seasons");
            seasons && seasons->is_array()) {
            for (const auto& season : seasons->as_array()) {
                const Value* number = jget(season, "number");
                if (season_number && number &&
                    int_or_none(*number).value_or(-1) != *season_number)
                    continue;
                const Value* episodes = jget(season, "episodes");
                if (!episodes || !episodes->is_array()) continue;
                for (const auto& episode : episodes->as_array()) {
                    if (episode_slug &&
                        jstr(episode, "slug").value_or("") != *episode_slug)
                        continue;
                    videos.push_back(get_video_info(
                        episode, episode_slug.value_or(""), series_name));
                }
            }
        }
        if (videos.empty()) throw ExtractorError("Failed to find any videos to extract");
        if (episode_slug && videos.size() == 1) return videos[0];
        std::string playlist_title = series_name;
        if (season_number)
            playlist_title += " - Season " + std::to_string(*season_number);
        return playlist_result(
            Value(videos), jstr_or_num(*video_json, "_id").value_or(info_slug),
            playlist_title);
    }
    return get_video_info(*video_json, info_slug, std::nullopt);
IE_END

// ---- bunnycdn.py ----
// Deviation: Referer/HEAD check cannot be done via fetcher; originalUrl
// source format is added without the HEAD 200 check. MediaCage ping data
// is returned but activation request is not sent.
IE_CLASS(BunnyCdnIE, "BunnyCdn",
         R"RE(https?://(?:(?:iframe|player)\.mediadelivery\.net|video\.bunnycdn\.com)/(?:embed|play)/(?P<library_id>\d+)/(?P<id>[\da-f-]+))RE")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups["id"];
    std::string library_id = groups["library_id"];
    auto webpage = ctx.webpage("https://iframe.mediadelivery.net/embed/" + library_id +
                                   "/" + video_id,
                               video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto html_title = html_extract_title(*webpage);
    if (html_title && *html_title == "403")
        throw ExtractorError(
            "This video is inaccessible. Setting a Referer header "
            "might be required to access the video");
    if (html_title && *html_title == "404")
        throw ExtractorError("This video does not exist");
    Value headers = Value::object({});
    headers.set("Referer", Value(url));
    Value::Array formats;
    Value subtitles = Value::object({});
    auto entries = ctx.html5_entries(url, *webpage, video_id);
    if (!entries.empty()) {
        if (const Value* fmts = jget(entries[0], "formats");
            fmts && fmts->is_array())
            formats = fmts->as_array();
        if (const Value* subs = jget(entries[0], "subtitles")) subtitles = *subs;
    }
    if (auto original_url = rx_opt(
            ctx, {R"RE((?:var|const|let)\s+originalUrl\s*=\s*["']([^"']+)["'])RE"},
            *webpage, "original url")) {
        if (url_or_none(*original_url)) {
            Value format = Value::object({});
            format.set("url", Value(*original_url));
            format.set("format_id", Value("source"));
            format.set("quality", Value(1));
            format.set("http_headers", headers);
            format.set("ext", str_or_null(determine_ext(*original_url, "mp4")));
            formats.push_back(format);
        }
    }
    auto src_url = rx_opt(
        ctx, {R"RE(\.setAttribute\(['"]src['"],\s*['"]([^'"]+)['"]\))RE"}, *webpage,
        "src url");
    auto activation_url =
        rx_opt(ctx, {R"RE(loadUrl\(['"]([^'"]+/activate)['"])RE"}, *webpage,
               "activation url");
    auto ping_url = rx_opt(ctx, {R"RE(loadUrl\(['"]([^'"]+/ping)['"])RE"}, *webpage,
                           "ping url");
    auto secret = rx_opt(ctx, {R"RE(loadUrl\(['"][^'"]+/ping['"],\s*['"]([^'"]+)['"])RE"},
                         *webpage, "secret");
    std::optional<std::string> context_id;
    if (src_url)
        context_id = rx_opt(ctx, {R"RE([?&]contextId=([^&]+))RE"}, *src_url, "contextId");
    Value out = Value::object({});
    if (src_url && activation_url && ping_url && secret && context_id) {
        ctx.webpage(*activation_url, video_id);
        M3u8Opts o;
        o.ext = "mp4";
        o.m3u8_id = "hls";
        o.fatal = false;
        auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(*src_url, video_id, o);
        for (auto& f : fmts) {
            f.set("protocol", Value("bunnycdn"));
            f.set("http_headers", headers);
            formats.push_back(f);
        }
        subtitles = merge_subtitles(std::vector<Value>{subtitles, subs});
        Value ping_data = Value::object({});
        ping_data.set("url", Value(*ping_url));
        ping_data.set("headers", headers);
        ping_data.set("secret", Value(*secret));
        ping_data.set("context_id", Value(*context_id));
        out.set("_bunnycdn_ping_data", ping_data);
    }
    out.set("id", Value(video_id));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    if (auto main_video = get_element_html_by_id("main-video", *webpage)) {
        Value attrs = extract_attributes(*main_video);
        std::string config = attrs.get_string("data-plyr-config", "");
        if (!config.empty()) {
            auto parsed = parse_json_ie(unescape_html(config), video_id, nullptr, false,
                                        "", true);
            if (parsed) out.set("title", str_or_null(jstr(*parsed, "title")));
        }
        std::string poster = attrs.get_string("data-poster", "");
        if (!poster.empty()) out.set("thumbnail", str_or_null(url_or_none(poster)));
    }
    return out;
IE_END

// ---- gedidigital.py ----
IE_CLASS(GediDigitalIE, "GediDigital",
         R"RE((?P<base_url>(?:https?:)//video\.(?:(?:(?:espresso\.)?repubblica|lastampa|ilsecoloxix|huffingtonpost)|(?:iltirreno|messaggeroveneto|ilpiccolo|gazzettadimantova|mattinopadova|laprovinciapavese|tribunatreviso|nuovavenezia|gazzettadimodena|lanuovaferrara|corrierealpi|lasentinella)\.gelocal)\.it(?:/[^/]+){2,4}/(?P<id>\d+))(?:$|[?&].*))RE")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups["id"];
    std::string base_url = groups["base_url"];
    auto webpage = ctx.webpage(base_url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto title = meta_opt({"twitter:title", "og:title"}, *webpage);
    if (!title) throw ExtractorError("Unable to extract title");
    Value::Array formats;
    std::optional<long long> duration;
    std::optional<std::string> thumb;
    static const std::regex param_re(
        R"RE(PlayerFactory\.setParam\('(format|param)',\s*'([^']+)',\s*'([^']+)'\);)RE");
    auto begin = std::sregex_iterator(webpage->begin(), webpage->end(), param_re);
    for (auto it = begin; it != std::sregex_iterator(); ++it) {
        std::string type = (*it)[1].str();
        std::string name = (*it)[2].str();
        std::string value = (*it)[3].str();
        if (type == "format") {
            if (name == "video-hds-vod-ec" || name == "video-hls-vod-ec" ||
                name == "video-viralize" || name == "video-youtube-pfp")
                continue;
            if (name.size() > 7 && name.substr(name.size() - 7) == "-vod-ak") {
                for (auto& f : ctx.akamai_formats(
                         value, video_id,
                         std::map<std::string, std::string>{{"http", "media.gedidigital.it"}}))
                    formats.push_back(f);
                continue;
            }
            auto ext = determine_ext(value, std::nullopt);
            if (ext && *ext == "m3u8") {
                M3u8Opts o;
                o.ext = "mp4";
                o.m3u8_id = name;
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(value, video_id, o))
                    formats.push_back(f);
                continue;
            }
            Value format = Value::object({});
            format.set("format_id", Value(name));
            format.set("url", Value(value));
            if (ext && *ext == "mp3") {
                auto abr = rx_opt(ctx, {R"RE(-mp3-audio-(\d+))RE"}, value, "abr");
                format.set("abr", abr ? ll_or_null(str_to_int(*abr)) : Value());
                format.set("tbr", abr ? ll_or_null(str_to_int(*abr)) : Value());
                format.set("acodec", Value("mp3"));
                format.set("vcodec", Value("none"));
            } else {
                static const std::regex rrtv_re(R"RE(^video-rrtv-(\d+)(?:-(\d+))?$)RE");
                std::smatch m;
                std::optional<long long> vbr;
                if (std::regex_match(name, m, rrtv_re)) {
                    format.set("height", ll_or_null(str_to_int(m[1].str())));
                    if (m[2].matched) vbr = str_to_int(m[2].str());
                }
                if (!vbr) {
                    if (auto abr = rx_opt(ctx, {R"RE(-video-rrtv-(\d+))RE"}, value, "abr"))
                        vbr = str_to_int(*abr);
                }
                format.set("vbr", ll_or_null(vbr));
            }
            formats.push_back(format);
        } else if (type == "param") {
            if (name == "image_full" || name == "image") thumb = value;
            else if (name == "videoDuration") duration = str_to_int(value);
        }
    }
    // _clean_formats: dedupe by url, drop formats without audio info.
    Value::Array clean;
    std::set<std::string> seen;
    for (const auto& f : formats) {
        std::string format_url = jstr(f, "url").value_or("");
        if (seen.count(format_url)) continue;
        std::string audio_ext = jstr(f, "audio_ext").value_or("");
        // Deviation: m3u8 formats here may lack acodec; keep manifest formats.
        if (audio_ext != "none" && !f.contains("acodec") &&
            !f.contains("manifest_url"))
            continue;
        seen.insert(format_url);
        clean.push_back(f);
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(*title));
    out.set("description",
            str_or_null(meta_opt({"twitter:description", "og:description", "description"},
                                 *webpage)));
    out.set("thumbnail",
            thumb ? str_or_null(thumb) : str_or_null(og_search_thumbnail(*webpage)));
    out.set("formats", Value(clean));
    out.set("duration", ll_or_null(duration));
    return out;
IE_END

}  // namespace

void register_group47_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<DigitallySpeakingIE>());
    out.push_back(std::make_shared<PikselIE>());
    out.push_back(std::make_shared<IcareusIE>());
    out.push_back(std::make_shared<NTVRuIE>());
    out.push_back(std::make_shared<MGTVIE>());
    out.push_back(std::make_shared<PlaytvakIE>());
    out.push_back(std::make_shared<PlutoTVIE>());
    out.push_back(std::make_shared<BunnyCdnIE>());
    out.push_back(std::make_shared<GediDigitalIE>());
}

}  // namespace ytdlp
