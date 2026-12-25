// Site extractors, group 49. See extractors_group49.hpp.
#include "extractors_group49.hpp"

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

std::string base64_url_encode(const std::string& input) {
    static const char* table =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    size_t i = 0;
    while (i + 3 <= input.size()) {
        unsigned int n = (static_cast<unsigned char>(input[i]) << 16) |
                         (static_cast<unsigned char>(input[i + 1]) << 8) |
                         static_cast<unsigned char>(input[i + 2]);
        out += table[(n >> 18) & 63];
        out += table[(n >> 12) & 63];
        out += table[(n >> 6) & 63];
        out += table[n & 63];
        i += 3;
    }
    if (input.size() - i == 1) {
        unsigned int n = static_cast<unsigned char>(input[i]) << 16;
        out += table[(n >> 18) & 63];
        out += table[(n >> 12) & 63];
        out += "==";
    } else if (input.size() - i == 2) {
        unsigned int n = (static_cast<unsigned char>(input[i]) << 16) |
                         (static_cast<unsigned char>(input[i + 1]) << 8);
        out += table[(n >> 18) & 63];
        out += table[(n >> 12) & 63];
        out += table[(n >> 6) & 63];
        out += "=";
    }
    return out;
}

// ---- rts.py (_WORKING=False upstream, SRGSSR base) ----
// Deviation: _get_media_data/_get_tokenized_src (SRGSSR) not ported;
// stream URLs used as-is.
IE_CLASS(RTSIE, "RTS",
         R"RE(rts:(?P<rts_id>\d+)|https?://(?:.+?\.)?rts\.ch/(?:[^/]+/){2,}(?P<id>[0-9]+)-(?P<display_id>.+?)\.html)RE")
    auto groups = match_valid_url(url).first;
    std::string media_id = groups.count("rts_id") ? groups["rts_id"] : groups["id"];
    std::string display_id =
        groups.count("display_id") ? groups["display_id"] : media_id;
    auto download_json = [&](const std::string& internal_id) {
        return ctx.json("http://www.rts.ch/a/" + internal_id + ".html?f=json/article",
                        display_id);
    };
    auto all_info = download_json(media_id);
    if (!all_info) throw ExtractorError("Unable to download JSON metadata");
    if (!all_info->contains("video") && !all_info->contains("audio")) {
        Value::Array entries;
        if (const Value* items = jget(*all_info, "items");
            items && items->is_array()) {
            for (const auto& item : items->as_array()) {
                if (auto item_url = jstr(item, "url"))
                    entries.push_back(url_result(*item_url, std::string("RTS")));
            }
        }
        if (entries.empty()) {
            auto page = ctx.webpage(url, display_id);
            if (!page) throw ExtractorError("Unable to download webpage");
            static const std::regex article_re(
                R"RE(<article[^>]+class="content-item"[^>]*>\s*<a[^>]+data-video-urn="urn:([^"]+)")RE");
            auto begin = std::sregex_iterator(page->begin(), page->end(), article_re);
            for (auto it = begin; it != std::sregex_iterator(); ++it)
                entries.push_back(
                    url_result("srgssr:" + (*it)[1].str(), std::string("SRGSSR")));
            if (entries.empty()) {
                static const std::regex iframe_re(
                    R"RE(<iframe[^>]+class="srg-player"[^>]+src="[^"]+urn:([^"]+)")RE");
                auto ibegin = std::sregex_iterator(page->begin(), page->end(), iframe_re);
                for (auto it = ibegin; it != std::sregex_iterator(); ++it)
                    entries.push_back(
                        url_result("srgssr:" + (*it)[1].str(), std::string("SRGSSR")));
            }
            if (entries.empty()) {
                std::string internal_id = rx_fatal(
                    ctx, {R"RE(<(?:video|audio) data-id="([0-9]+)")RE"}, *page,
                    "internal video id");
                all_info = download_json(internal_id);
                if (!all_info) throw ExtractorError("Unable to download JSON metadata");
            }
        }
        if (!entries.empty())
            return playlist_result(Value(entries), media_id, jstr(*all_info, "title"));
    }
    std::string media_type = all_info->contains("video") ? "video" : "audio";
    Value info = Value::object({});
    if (media_type == "video") {
        const Value* video = jget(*all_info, "video");
        const Value* json_info = video ? jget(*video, "JSONinfo") : nullptr;
        if (json_info) info = *json_info;
    } else {
        const Value* audio = jget(*all_info, "audio");
        if (audio) info = *audio;
    }
    auto extract_bitrate = [&](const std::string& stream_url) {
        auto m = rx_opt(ctx, {R"RE(-([0-9]+)k\.)RE"}, stream_url, "bitrate");
        return m ? str_to_int(*m) : std::nullopt;
    };
    Value::Array formats;
    const Value* streams = jget(info, "streams");
    if (streams && streams->is_object()) {
        for (const auto& [format_id, stream_url_v] : streams->as_object()) {
            if (!stream_url_v.is_string()) continue;
            std::string format_url = stream_url_v.as_string();
            if (format_id == "hds_sd" && streams->contains("hds")) continue;
            if (format_id == "hls_sd" && streams->contains("hls")) continue;
            auto ext = determine_ext(format_url, std::nullopt);
            if (ext && *ext == "f4m") {
                ManifestOpts o;
                o.f4m_id = format_id;
                o.fatal = false;
                std::string f4m_url = format_url +
                                      (format_url.find('?') == std::string::npos
                                           ? "?hdcore=3.4.0"
                                           : "&hdcore=3.4.0");
                for (auto& f : ctx.f4m_formats(f4m_url, media_id, o))
                    formats.push_back(f);
            } else if (ext && *ext == "m3u8") {
                M3u8Opts o;
                o.ext = "mp4";
                o.m3u8_id = format_id;
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(format_url, media_id, o))
                    formats.push_back(f);
            } else {
                Value format = Value::object({});
                format.set("format_id", Value(format_id));
                format.set("url", Value(format_url));
                format.set("tbr", ll_or_null(extract_bitrate(format_url)));
                formats.push_back(format);
            }
        }
    }
    std::string download_base =
        std::string("http://rtsww") + (media_type == "audio" ? "-a" : "") + "-d.rts.ch/";
    if (const Value* media_list = jget(info, "media");
        media_list && media_list->is_array()) {
        for (const auto& media : media_list->as_array()) {
            auto media_url = jstr(media, "url");
            if (!media_url) continue;
            if (media_url->rfind("http://", 0) == 0 ||
                media_url->rfind("https://", 0) == 0)
                continue;
            const Value* rate = jget(media, "rate");
            auto rate_value = rate ? int_or_none(*rate) : std::nullopt;
            std::string ext = jstr(media, "ext").value_or(
                determine_ext(*media_url, "mp4").value_or("mp4"));
            std::string format_id = ext;
            if (rate_value) format_id += "-" + std::to_string(*rate_value) + "k";
            Value format = Value::object({});
            format.set("format_id", Value(format_id));
            format.set("url",
                       str_or_null(urljoin(download_base, *media_url)));
            format.set("tbr", ll_or_null(rate_value ? rate_value
                                                    : extract_bitrate(*media_url)));
            formats.push_back(format);
        }
    }
    Value out = Value::object({});
    out.set("id", Value(media_id));
    out.set("display_id", Value(display_id));
    out.set("formats", Value(formats));
    out.set("title", str_or_null(jstr(info, "title")));
    out.set("description", str_or_null(jstr(info, "intro")));
    std::optional<long long> duration;
    for (const char* key : {"duration", "cutout", "cutduration"}) {
        const Value* d = jget(info, key);
        if (!d) continue;
        if (d->is_string()) duration = parse_duration(d->as_string());
        else duration = int_or_none(*d);
        if (duration) break;
    }
    out.set("duration", ll_or_null(duration));
    const Value* plays = jget(info, "plays");
    out.set("view_count", plays ? ll_or_null(int_or_none(*plays)) : Value());
    out.set("uploader", str_or_null(jstr(info, "programName")));
    if (auto broadcast = jstr(info, "broadcast_date"))
        out.set("timestamp", ll_or_null(parse_iso8601(*broadcast)));
    if (auto preview = jstr(info, "preview_image_url"))
        out.set("thumbnail", Value(unescape_html(*preview)));
    return out;
IE_END

// ---- la7.py ----
IE_CLASS(LA7IE, "LA7", R"RE(https?://(?:www\.)?la7play\.it(?P<path>/(?:[^/?#]+/)*(?P<id>[^/?#]+)))RE")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups["id"];
    std::string path = groups["path"];
    auto call_api = [&](const std::string& endpoint_id, const std::string& payload_path) {
        std::string payload = "{\"path\": \"" + payload_path + "\"}";
        auto response = ctx.json("https://www.la7play.it/api/gql/" + endpoint_id + "/" +
                                     base64_url_encode(payload),
                                 video_id);
        if (!response) throw ExtractorError("Failed to download API data");
        const Value* data = jget(*response, "data");
        const Value* route = data ? jget(*data, "route") : nullptr;
        if (!route) throw ExtractorError("Failed to download API data");
        return *route;
    };
    Value type_info = call_api("cf87a75d078158e9", path);
    const Value* entity = jget(type_info, "entity");
    std::string type_name = entity ? jstr(*entity, "__typename").value_or("") : "";
    std::string endpoint_id;
    if (type_name == "NodeVideo") endpoint_id = "9e6877beb0b950cb";
    else if (type_name == "NodeReplica") endpoint_id = "a9448166e3cd0b3d";
    else if (type_name == "NodeEventoSingolo") endpoint_id = "150c651a74b13c6d";
    else if (type_name == "NodeLiveStreaming")
        throw ExtractorError("This video is DRM protected");
    else if (type_name == "NodePaginaHub" || type_name == "NodeGuidaTv" ||
             type_name == "NodeAggregatoreTassonomie" || type_name.empty())
        throw ExtractorError("There is no video for this URL");
    else
        throw ExtractorError("Unsupported entity type \"" + type_name + "\"");
    std::string entity_path = entity ? jstr(*entity, "path").value_or(path) : path;
    Value data_route = call_api(endpoint_id, entity_path);
    const Value* data_entity = jget(data_route, "entity");
    if (!data_entity) throw ExtractorError("Failed to download video data");
    Value data = *data_entity;
    const Value* upload_video = jget(data, "uploadVideo");
    Value upload = upload_video ? *upload_video : Value::object({});
    std::string video_path = jstr(upload, "cf_remote_url").value_or("");
    // replace .mp4 with empty
    {
        std::string cleaned;
        size_t pos = 0;
        while (true) {
            size_t found = video_path.find(".mp4", pos);
            if (found == std::string::npos) {
                cleaned += video_path.substr(pos);
                break;
            }
            cleaned += video_path.substr(pos, found - pos);
            pos = found + 4;
        }
        video_path = cleaned;
    }
    const std::string host = "https://awsvodpkg.iltrovatore.it";
    Value::Array formats;
    {
        ManifestOpts o;
        o.mpd_id = "dash";
        o.fatal = false;
        for (auto& f : ctx.mpd_formats(
                 host + "/local/dash/," + video_path + ",.mp4.urlset/manifest.mpd",
                 video_id, o))
            formats.push_back(f);
    }
    std::vector<Value> m3u8_formats;
    {
        M3u8Opts o;
        o.ext = "mp4";
        o.m3u8_id = "hls";
        o.fatal = false;
        m3u8_formats = ctx.m3u8_formats(
            host + "/local/hls/," + video_path + ",.mp4.urlset/master.m3u8", video_id, o);
        for (auto& f : m3u8_formats) formats.push_back(f);
    }
    if (jstr(upload, "cf_old_entry_id")) {
        size_t pos = 0;
        while (pos <= video_path.size()) {
            size_t comma = video_path.find(',', pos);
            std::string quality = video_path.substr(
                pos, comma == std::string::npos ? std::string::npos : comma - pos);
            if (!quality.empty()) {
                std::string q = quality;
                if (q.rfind("//", 0) == 0) q = q.substr(1);
                for (const auto& f : m3u8_formats) {
                    if (jstr(f, "vcodec").value_or("") == "none") continue;
                    if (jstr(f, "url").value_or("").find(q) == std::string::npos)
                        continue;
                    Value http_format = f;
                    // remove manifest_url
                    Value cleaned = Value::object({});
                    for (const auto& [key, value] : http_format.as_object())
                        if (key != "manifest_url") cleaned.set(key, value);
                    std::string format_id = jstr(f, "format_id").value_or("");
                    if (format_id.rfind("hls-", 0) == 0) format_id = format_id.substr(4);
                    cleaned.set("format_id",
                                Value(format_id.empty() ? "https"
                                                        : "https-" + format_id));
                    cleaned.set("url", Value(host + q + ".mp4"));
                    cleaned.set("protocol", Value("https"));
                    formats.push_back(cleaned);
                }
            }
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
    }
    Value subtitles = Value::object({});
    if (const Value* subs = jget(upload, "subtitles"); subs && subs->is_array()) {
        for (const auto& sub : subs->as_array()) {
            auto lang = jstr(sub, "lang");
            auto sub_url = turl(sub, "url");
            if (!lang || !sub_url) continue;
            Value entry = Value::object({});
            entry.set("url", Value(*sub_url));
            Value::Array list;
            if (const Value* existing = subtitles.find(*lang);
                existing && existing->is_array())
                list = existing->as_array();
            list.push_back(entry);
            subtitles.set(*lang, Value(list));
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    out.set("title", str_or_null(jstr(data, "title")));
    const Value* body = jget(data, "body");
    out.set("description", body ? str_or_null(jstr(*body, "plainValue")) : Value());
    const Value* duration = jget(upload, "cf_duration");
    out.set("duration", duration ? ll_or_null(int_or_none(*duration)) : Value());
    const Value* season = jget(upload, "stagione");
    out.set("season_number", season ? ll_or_null(int_or_none(*season)) : Value());
    const Value* episode = jget(upload, "episodio");
    out.set("episode_number", episode ? ll_or_null(int_or_none(*episode)) : Value());
    const Value* created = jget(data, "created");
    const Value* created_ts = created ? jget(*created, "timestamp") : nullptr;
    out.set("timestamp", created_ts ? ll_or_null(int_or_none(*created_ts)) : Value());
    const Value* changed = jget(data, "changed");
    const Value* changed_ts = changed ? jget(*changed, "timestamp") : nullptr;
    out.set("modified_timestamp",
            changed_ts ? ll_or_null(int_or_none(*changed_ts)) : Value());
    out.set("thumbnail", str_or_null(turl(upload, "cf_thumbnail_url")));
    return out;
IE_END

// ---- ruutu.py (_WORKING=False upstream) ----
// Deviation: XML read with regexes; _is_valid_url check skipped.
IE_CLASS(RuutuIE, "Ruutu",
         R"RE(https?://(?:(?:www\.)?(?:ruutu|supla)\.fi/(?:video|supla|audio)/|static\.nelonenmedia\.fi/player/misc/embed_player\.html\?.*?\bnid=)(?P<id>\d+))RE")
    std::string video_id = *match_id(url);
    auto xml = ctx.webpage("https://gatling.nelonenmedia.fi/media-xml-cache?id=" + video_id,
                           video_id);
    if (!xml) throw ExtractorError("Unable to download XML");
    Value::Array formats;
    std::set<std::string> processed;
    static const std::regex file_re(
        R"RE(<(\w*File)\b([^>]*)>([^<]+)</\1>)RE");
    auto begin = std::sregex_iterator(xml->begin(), xml->end(), file_re);
    for (auto it = begin; it != std::sregex_iterator(); ++it) {
        std::string tag = (*it)[1].str();
        std::string attrs_text = (*it)[2].str();
        std::string video_url = trim((*it)[3].str());
        if (video_url.empty() || processed.count(video_url)) continue;
        if (video_url.find("NOT_USED") != std::string::npos ||
            video_url.find("NOT-USED") != std::string::npos)
            continue;
        processed.insert(video_url);
        auto ext = determine_ext(video_url, std::nullopt);
        auto auth_url = ctx.webpage(
            "https://gatling.nelonenmedia.fi/auth/access/v2?stream=" + video_url,
            video_id, false);
        if (auth_url && url_or_none(trim(*auth_url))) {
            video_url = trim(*auth_url);
            processed.insert(video_url);
        }
        if (ext && *ext == "m3u8") {
            M3u8Opts o;
            o.ext = "mp4";
            o.m3u8_id = "hls";
            o.fatal = false;
            for (auto& f : ctx.m3u8_formats(video_url, video_id, o))
                formats.push_back(f);
        } else if (ext && *ext == "f4m") {
            ManifestOpts o;
            o.f4m_id = "hds";
            o.fatal = false;
            for (auto& f : ctx.f4m_formats(video_url, video_id, o))
                formats.push_back(f);
        } else if (ext && *ext == "mpd") {
            continue;
        } else if ((ext && *ext == "mp3") || tag == "AudioMediaFile") {
            Value format = Value::object({});
            format.set("format_id", Value("audio"));
            format.set("url", Value(video_url));
            format.set("vcodec", Value("none"));
            formats.push_back(format);
        } else {
            std::string proto = video_url.substr(0, video_url.find(':'));
            if (tag.rfind("HTTP", 0) != 0 && proto != "rtmp") continue;
            Value attrs = extract_attributes("<x" + attrs_text + ">");
            std::string label = attrs.get_string("label", "");
            std::string bitrate = attrs.get_string("bitrate", "");
            auto tbr = bitrate.empty() ? std::nullopt : str_to_int(bitrate);
            std::string format_id = proto;
            if (!label.empty() || tbr)
                format_id += "-" + (!label.empty() ? label : std::to_string(*tbr));
            std::string resolution = attrs.get_string("resolution", "x");
            size_t x_pos = resolution.find('x');
            Value format = Value::object({});
            format.set("format_id", Value(format_id));
            format.set("url", Value(video_url));
            format.set("width", x_pos == std::string::npos
                                    ? Value()
                                    : ll_or_null(str_to_int(resolution.substr(0, x_pos))));
            format.set("height",
                       x_pos == std::string::npos
                           ? Value()
                           : ll_or_null(str_to_int(resolution.substr(x_pos + 1))));
            format.set("tbr", ll_or_null(tbr));
            format.set("preference", Value(proto == "rtmp" ? -1 : 1));
            formats.push_back(format);
        }
    }
    auto pv = [&](const std::string& name) -> std::optional<std::string> {
        static const std::regex var_re(
            R"RE(<variable\b[^>]*\bname="([^"]*)"[^>]*\bvalue="([^"]*)")RE");
        auto vbegin = std::sregex_iterator(xml->begin(), xml->end(), var_re);
        for (auto it = vbegin; it != std::sregex_iterator(); ++it) {
            if ((*it)[1].str() == name) {
                std::string value = (*it)[2].str();
                if (value == "NA" || value.empty()) return std::nullopt;
                return value;
            }
        }
        return std::nullopt;
    };
    if (formats.empty()) {
        if (xml->find("<DRM>") != std::string::npos)
            throw ExtractorError("This video is DRM protected");
        auto ns_st_cds = pv("ns_st_cds");
        if (!ns_st_cds || *ns_st_cds != "free")
            throw ExtractorError("This video is " + ns_st_cds.value_or("unavailable") +
                                 ".");
    }
    auto attr_of = [&](const std::string& tag, const std::string& attr) {
        return rx_opt(ctx, {"<" + tag + "\\b[^>]*\\b" + attr + "=\"([^\"]*)\""}, *xml,
                      attr);
    };
    Value out = Value::object({});
    out.set("id", Value(video_id));
    auto title = attr_of("Program", "program_name");
    if (!title) throw ExtractorError("Unable to extract title");
    out.set("title", Value(*title));
    out.set("description", str_or_null(attr_of("Program", "description")));
    out.set("thumbnail", str_or_null(attr_of("Startpicture", "href")));
    std::optional<long long> duration;
    if (auto runtime = rx_opt(ctx, {R"RE(<Runtime>([^<]*)</Runtime>)RE"}, *xml,
                              "duration"))
        duration = str_to_int(*runtime);
    if (!duration) {
        if (auto runtime = pv("runtime")) duration = str_to_int(*runtime);
    }
    out.set("duration", ll_or_null(duration));
    if (auto age = rx_opt(ctx, {R"RE(<AgeLimit>([^<]*)</AgeLimit>)RE"}, *xml, "age"))
        out.set("age_limit", ll_or_null(str_to_int(*age)));
    if (auto date_start = pv("date_start"))
        out.set("upload_date", str_or_null(unified_strdate(*date_start)));
    out.set("series", str_or_null(pv("series_name")));
    if (auto season = pv("season_number"))
        out.set("season_number", ll_or_null(str_to_int(*season)));
    if (auto episode = pv("episode_number"))
        out.set("episode_number", ll_or_null(str_to_int(*episode)));
    if (auto themes = pv("themes")) {
        Value::Array categories;
        size_t pos = 0;
        while (pos <= themes->size()) {
            size_t comma = themes->find(',', pos);
            categories.push_back(Value(themes->substr(
                pos, comma == std::string::npos ? std::string::npos : comma - pos)));
            if (comma == std::string::npos) break;
            pos = comma + 1;
        }
        out.set("categories", Value(categories));
    }
    out.set("formats", Value(formats));
    return out;
IE_END

// ---- condenast.py ----
// Deviation: js_to_json transform not applied; _search_json_ld approximated.
IE_CLASS(CondeNastIE, "CondeNast",
         R"RE(https?://(?:video|www|player(?:-backend)?)\.(?:allure|architecturaldigest|arstechnica|bonappetit|brides|cnevids|cntraveler|details|epicurious|glamour|golfdigest|gq|newyorker|self|teenvogue|vanityfair|vogue|wired|wmagazine)\.com/(?:(?:embed(?:js)?|(?:script|inline)/video)/(?P<id>[0-9a-f]{24})(?:/(?P<player_id>[0-9a-f]{24}))?(?:.+?\btarget=(?P<target>[^&]+))?|(?P<type>watch|series|video)/(?P<display_id>[^/?#]+)))RE")
    auto groups = match_valid_url(url).first;
    auto extract_video = [&](const std::optional<std::string>& video_id_opt,
                             const std::optional<std::string>& player_id,
                             const std::optional<std::string>& target) {
        std::string video_id = video_id_opt.value_or("");
        std::string query = "videoId=" + video_id + "&embedType=inline";
        if (player_id) query += "&playerId=" + *player_id;
        if (target) query += "&target=" + *target;
        auto info_page = ctx.json("http://player.cnevids.com/embed-api.json?" + query,
                                  video_id, false);
        const Value* video_info = nullptr;
        if (info_page) video_info = jget(*info_page, "video");
        std::optional<std::string> info_text;
        if (!video_info && player_id) {
            std::string old_query = "videoId=" + video_id + "&playerId=" + *player_id;
            if (target) old_query += "&target=" + *target;
            info_page = ctx.json("http://player.cnevids.com/player/video.js?" + old_query,
                                 video_id, false);
            if (info_page) video_info = jget(*info_page, "video");
        }
        if (!video_info) {
            info_text = ctx.webpage("https://player.cnevids.com/inline/video/" +
                                        video_id + ".js?target=" +
                                        target.value_or("embedplayer"),
                                    video_id);
            if (!info_text) throw ExtractorError("Unable to download video info");
            Value config = search_json(R"RE(var\s+config\s*=)RE", *info_text, "config",
                                       video_id, "", R"RE({(?s:.+)})RE", true, Value(),
                                       nullptr, ctx.warn);
            video_info = jget(config, "video");
            if (!video_info) throw ExtractorError("Unable to extract video info");
            // keep config alive via static thread_local copy
            static thread_local Value holder;
            holder = config;
            video_info = jget(holder, "video");
        }
        Value video = *video_info;
        Value::Array formats;
        if (const Value* sources = jget(video, "sources");
            sources && sources->is_array()) {
            for (const auto& fdata : sources->as_array()) {
                auto src = jstr(fdata, "src");
                if (!src) continue;
                auto ext = mimetype2ext(jstr(fdata, "type"));
                if (!ext) ext = determine_ext(*src, std::nullopt);
                if (ext && *ext == "m3u8") {
                    M3u8Opts o;
                    o.ext = "mp4";
                    o.m3u8_id = "hls";
                    o.fatal = false;
                    for (auto& f : ctx.m3u8_formats(*src, video_id, o))
                        formats.push_back(f);
                    continue;
                }
                std::string quality = jstr_or_num(fdata, "quality").value_or("");
                Value format = Value::object({});
                format.set("format_id",
                           Value(ext.value_or("") +
                                 (quality.empty() ? "" : "-" + quality)));
                format.set("url", Value(*src));
                format.set("ext", str_or_null(ext));
                format.set("quality", Value(quality == "high" ? 1 : 0));
                formats.push_back(format);
            }
        }
        Value subtitles = Value::object({});
        if (const Value* captions = jget(video, "captions");
            captions && captions->is_object()) {
            for (const auto& [type, caption] : captions->as_object()) {
                auto caption_url = jstr(caption, "src");
                if (!caption_url) continue;
                if (type != "vtt" && type != "srt" && type != "tml") continue;
                Value entry = Value::object({});
                entry.set("url", Value(*caption_url));
                Value::Array list;
                if (const Value* existing = subtitles.find("en");
                    existing && existing->is_array())
                    list = existing->as_array();
                list.push_back(entry);
                subtitles.set("en", Value(list));
            }
        }
        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("formats", Value(formats));
        out.set("title", str_or_null(jstr(video, "title")));
        out.set("thumbnail", str_or_null(jstr(video, "poster_frame")));
        out.set("uploader", str_or_null(jstr(video, "brand")));
        const Value* duration = jget(video, "duration");
        out.set("duration", duration ? ll_or_null(int_or_none(*duration)) : Value());
        if (const Value* tags = jget(video, "tags")) out.set("tags", *tags);
        out.set("series", str_or_null(jstr(video, "series_title")));
        out.set("season", str_or_null(jstr(video, "season_title")));
        if (auto premiere = jstr(video, "premiere_date"))
            out.set("timestamp", ll_or_null(parse_iso8601(*premiere)));
        if (const Value* categories = jget(video, "categories"))
            out.set("categories", *categories);
        out.set("subtitles", subtitles);
        return out;
    };
    if (groups.count("id")) {
        std::optional<std::string> player_id;
        if (groups.count("player_id")) player_id = groups["player_id"];
        std::optional<std::string> target;
        if (groups.count("target")) target = groups["target"];
        return extract_video(groups["id"], player_id, target);
    }
    std::string display_id = groups["display_id"];
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    if (groups["type"] == "series") {
        std::string title = rx_fatal(
            ctx, {R"RE(<div class="cne-series-info">[\s\S]*?<h1>(.+?)</h1>)RE"}, *webpage,
            "series title");
        std::string base_url = url.substr(0, url.find('/', url.find("://") + 3));
        Value::Array entries;
        std::set<std::string> seen;
        static const std::regex thumb_re(
            R"RE(<p class="cne-thumb-title">[\s\S]*?<a href="(/watch/.+?)["?])RE");
        auto begin = std::sregex_iterator(webpage->begin(), webpage->end(), thumb_re);
        for (auto it = begin; it != std::sregex_iterator(); ++it) {
            std::string path = (*it)[1].str();
            if (seen.count(path)) continue;
            seen.insert(path);
            entries.push_back(url_result(base_url + path, std::string("CondeNast")));
        }
        return playlist_result(Value(entries), std::nullopt, title);
    }
    std::optional<std::string> description;
    std::optional<std::string> video_id;
    if (auto preload_text = rx_opt(
            ctx, {R"RE(__PRELOADED_STATE__\s*=\s*({.+?});)RE"}, *webpage,
            "preload state")) {
        auto preload = parse_json_ie(*preload_text, display_id, nullptr, false, "",
                                     true);
        if (preload) {
            const Value* transformed = jget(*preload, "transformed");
            const Value* video = transformed ? jget(*transformed, "video") : nullptr;
            if (video) {
                video_id = jstr_or_num(*video, "id");
                if (auto desc = jstr(*video, "description")) {
                    std::string trimmed = trim(*desc);
                    if (!trimmed.empty()) description = trimmed;
                }
            }
        }
    }
    std::optional<std::string> player_id;
    std::optional<std::string> target;
    if (!video_id) {
        if (auto params_text = rx_opt(ctx, {R"RE(var\s+params\s*=\s*({.+?})[;,])RE"},
                                      *webpage, "player params")) {
            auto params = parse_json_ie(*params_text, display_id, nullptr, false, "",
                                        true);
            if (params && params->truthy()) {
                video_id = rx_opt(
                    ctx,
                    {R"RE((?:data-video-id=|currentVideoId\s*=\s*)["']([\da-f]+))RE"},
                    *webpage, "video id");
                player_id = jstr_or_num(*params, "playerId");
                target = jstr(*params, "target");
            }
        }
        if (!video_id) {
            std::string element = rx_fatal(
                ctx, {R"RE((<[^>]+data-js="video-player"[^>]+>))RE"}, *webpage,
                "player params element");
            Value attrs = extract_attributes(element);
            video_id = attrs.get_string("data-video", "");
            player_id = attrs.get_string("data-player", "");
            target = attrs.get_string("id", "");
        }
    }
    Value info = extract_video(video_id, player_id, target);
    if (description) info.set("description", Value(*description));
    return info;
IE_END

// ---- nitter.py ----
// Deviation: instance list not embedded; any host with /<user>/status/<id>
// shape is accepted, except twitter.com/x.com (upstream instance list
// excludes them; without this the broad pattern shadows TwitterIE in
// the integrated registry). hlsPlayback cookie cannot be set via fetcher.
class NitterIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Nitter"; }
    std::string valid_url() const override {
        return R"RE(https?://[^/]+/(?P<uploader_id>.+)/status/(?P<id>[0-9]+)(?:#.)?)RE";
    }
    bool suitable(const std::string& url) const override {
        size_t host_begin = url.find("://");
        if (host_begin == std::string::npos) return false;
        host_begin += 3;
        size_t host_end = url.find('/', host_begin);
        std::string host = url.substr(host_begin, host_end - host_begin);
        if (host == "twitter.com" || host == "www.twitter.com" ||
            host == "mobile.twitter.com" || host == "x.com" ||
            host == "www.x.com")
            return false;
        return InfoExtractor::suitable(url);
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    auto groups = match_valid_url(url).first;
    std::string video_id = groups["id"];
    std::string uploader_id = groups["uploader_id"];
    std::string base_url = url.substr(0, url.find('/', url.find("://") + 3));
    auto full_webpage = ctx.webpage(url, video_id);
    if (!full_webpage) throw ExtractorError("Unable to download webpage");
    std::string webpage = *full_webpage;
    size_t main_tweet = webpage.find("class=\"main-tweet\"");
    if (main_tweet != std::string::npos && main_tweet > 0)
        webpage = webpage.substr(main_tweet);
    std::string video_path = rx_fatal(
        ctx, {R"RE((?:<video[^>]+data-url|<source[^>]+src)="([^"]+)")RE"}, webpage,
        "video url");
    std::string video_url = base_url + video_path;
    auto ext = determine_ext(video_url, std::nullopt);
    Value::Array formats;
    if (ext && *ext == "unknown_video") {
        M3u8Opts o;
        o.ext = "mp4";
        for (auto& f : ctx.m3u8_formats(video_url, video_id, o)) formats.push_back(f);
    } else {
        Value format = Value::object({});
        format.set("url", Value(video_url));
        format.set("ext", str_or_null(ext));
        formats.push_back(format);
    }
    std::optional<std::string> description = og_search_description(*full_webpage);
    if (!description)
        description = rx_opt(
            ctx, {R"RE(<div class="tweet-content[^>]+>([^<]+)</div>)RE"}, webpage,
            "title");
    std::optional<std::string> title = description;
    if (auto found_id = rx_opt(
            ctx, {R"RE(<a class="username"[^>]+title="@([^"]+)")RE"}, webpage,
            "uploader id"))
        uploader_id = *found_id;
    auto uploader = rx_opt(ctx, {R"RE(<a class="fullname"[^>]+title="([^"]+)")RE"},
                           webpage, "uploader name");
    if (uploader && title) title = *uploader + " - " + *title;
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(title));
    out.set("description", str_or_null(description));
    out.set("uploader", str_or_null(uploader));
    for (const auto& [field, icon] :
         {std::pair{"view", "play"}, std::pair{"like", "heart"},
          std::pair{"repost", "retweet"}, std::pair{"comment", "comment"}}) {
        auto count_text = rx_opt(
            ctx,
            {"<span[^>]+class=\"icon-" + std::string(icon) + "[^\"]*\"[^>]*></span>([^<]*)</div>"},
            webpage, "count");
        long long count = 0;
        if (count_text && !trim(*count_text).empty()) {
            auto parsed = parse_count(trim(*count_text));
            count = parsed ? *parsed : 0;
        }
        out.set(std::string(field) + "_count", Value(static_cast<double>(count)));
    }
    std::optional<std::string> thumbnail = meta_opt({"og:image"}, *full_webpage);
    if (!thumbnail) {
        if (auto poster = rx_opt(ctx, {R"RE(<video[^>]+poster="([^"]+)")RE"}, webpage,
                                 "thumbnail url")) {
            thumbnail = base_url + *poster;
            const std::string suffix = "%3Asmall";
            if (thumbnail->size() > suffix.size() &&
                thumbnail->substr(thumbnail->size() - suffix.size()) == suffix)
                thumbnail = thumbnail->substr(0, thumbnail->size() - suffix.size());
        }
    }
    Value::Array thumbnails;
    if (thumbnail) {
        for (const char* thumb_id : {"thumb", "small", "large", "medium", "orig"}) {
            Value thumb = Value::object({});
            thumb.set("id", Value(thumb_id));
            thumb.set("url", Value(*thumbnail + "%3A" + thumb_id));
            thumbnails.push_back(thumb);
        }
    }
    std::string date = rx_opt(
                           ctx,
                           {R"RE(<span[^>]+class="tweet-date"[^>]*><a[^>]+title="([^"]+)")RE"},
                           webpage, "upload date")
                           .value_or("");
    // remove middle dots
    {
        std::string cleaned;
        for (size_t i = 0; i < date.size();) {
            if (date.compare(i, 2, "\xc2\xb7") == 0) {
                i += 2;
                continue;
            }
            cleaned += date[i++];
        }
        date = cleaned;
    }
    out.set("timestamp", ll_or_null(unified_timestamp(date)));
    out.set("uploader_id", Value(uploader_id));
    out.set("uploader_url", Value(base_url + "/" + uploader_id));
    out.set("formats", Value(formats));
    out.set("thumbnails", Value(thumbnails));
    out.set("thumbnail", str_or_null(thumbnail));
    return out;
    }
};

// ---- odnoklassniki.py ----
// Deviation: Referer header/cookies cannot be sent via fetcher;
// metadataEmbedded MPD parsing skipped.
IE_CLASS(OdnoklassnikiIE, "Odnoklassniki",
         R"RE(https?://(?:www\.)?(?:odnoklassniki|ok)\.ru/(?:video(?P<embed>embed)?/|web-api/video/moviePlayer/|live/|dk\?.*?st\.mvId=)(?P<id>[\d-]+))RE")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups["id"];
    bool is_embed = groups.count("embed") > 0;
    std::optional<long long> start_time;
    if (auto from_time = rx_opt(ctx, {R"RE([?&]fromTime=(\d+))RE"}, url, "fromTime"))
        start_time = str_to_int(*from_time);
    std::string mode = is_embed ? "videoembed" : "video";
    auto webpage = ctx.webpage("https://ok.ru/" + mode + "/" + video_id, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    if (auto error = get_element_by_class("vp_video_stub_txt", *webpage)) {
        std::string message = trim(clean_html(*error).value_or(*error));
        if (!message.empty()) throw ExtractorError(message);
    }
    if (webpage->find(">Access to this video is restricted</div>") !=
        std::string::npos)
        throw ExtractorError("Login required");
    std::string player_text = rx_fatal(
        ctx,
        {"data-options=[\"']({.+?" + video_id + ".+?})[\"']"},
        *webpage, "player");
    auto player = parse_json_ie(unescape_html(player_text), video_id);
    if (!player) throw ExtractorError("Unable to parse JSON");
    const Value* external = jget(*player, "isExternalPlayer");
    if (external && external->truthy()) {
        if (auto external_url = jstr(*player, "url")) return url_result(*external_url);
    }
    const Value* flashvars = jget(*player, "flashvars");
    if (!flashvars) throw ExtractorError("Unable to extract flashvars");
    std::optional<Value> metadata;
    if (const Value* meta = jget(*flashvars, "metadata")) {
        if (meta->is_object()) metadata = *meta;
        else if (meta->is_string()) {
            auto parsed = parse_json_ie(meta->as_string(), video_id, nullptr, false,
                                        "", true);
            if (parsed) metadata = *parsed;
        }
    }
    if (!metadata) {
        auto metadata_url = jstr(*flashvars, "metadataUrl");
        if (!metadata_url) throw ExtractorError("Unable to extract metadataUrl");
        std::string decoded = *metadata_url;
        // minimal percent-decode
        {
            std::string out_text;
            for (size_t i = 0; i < decoded.size(); ++i) {
                if (decoded[i] == '%' && i + 2 < decoded.size()) {
                    out_text += static_cast<char>(
                        std::stoi(decoded.substr(i + 1, 2), nullptr, 16));
                    i += 2;
                } else {
                    out_text += decoded[i];
                }
            }
            decoded = out_text;
        }
        auto downloaded = ctx.json(decoded, video_id);
        if (!downloaded) throw ExtractorError("Unable to download metadata JSON");
        metadata = *downloaded;
    }
    const Value* movie = jget(*metadata, "movie");
    if (!movie) throw ExtractorError("Unable to extract movie");
    std::string provider = jstr(*metadata, "provider").value_or("");
    std::optional<std::string> title = jstr(*movie, "title");
    const Value* author = jget(*metadata, "author");
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", str_or_null(title));
    info.set("thumbnail", str_or_null(jstr(*movie, "poster")));
    const Value* duration = jget(*movie, "duration");
    info.set("duration", duration ? ll_or_null(int_or_none(*duration)) : Value());
    if (auto upload = meta_opt({"ya:ovs:upload_date"}, *webpage))
        info.set("upload_date", str_or_null(unified_strdate(*upload)));
    if (auto adult = meta_opt({"ya:ovs:adult"}, *webpage))
        info.set("age_limit", Value(*adult == "true" ? 18 : 0));
    info.set("uploader", author ? str_or_null(jstr(*author, "name")) : Value());
    info.set("uploader_id",
             author ? str_or_null(jstr_or_num(*author, "id")) : Value());
    const Value* like_count = jget(*metadata, "likeCount");
    info.set("like_count", like_count ? ll_or_null(int_or_none(*like_count)) : Value());
    info.set("start_time", ll_or_null(start_time));
    Value subtitles = Value::object({});
    if (const Value* tracks = jget(*movie, "subtitleTracks");
        tracks && tracks->is_array()) {
        for (const auto& sub : tracks->as_array()) {
            auto sub_url = jstr(sub, "url");
            if (!sub_url) continue;
            std::string language = jstr(sub, "language").value_or("en");
            Value entry = Value::object({});
            entry.set("url", Value(*sub_url));
            entry.set("ext", Value("vtt"));
            Value::Array list;
            if (const Value* existing = subtitles.find(language);
                existing && existing->is_array())
                list = existing->as_array();
            list.push_back(entry);
            subtitles.set(language, Value(list));
        }
    }
    info.set("subtitles", subtitles);
    if (provider == "USER_YOUTUBE") {
        info.set("_type", Value("url_transparent"));
        info.set("url", str_or_null(jstr(*movie, "contentId")));
        return info;
    }
    if (!title) throw ExtractorError("Unable to extract title");
    static const std::map<std::string, long long> kQuality = {
        {"4", 0}, {"0", 1}, {"1", 2}, {"2", 3},
        {"3", 4}, {"5", 5}, {"6", 6}, {"7", 7}};
    Value::Array formats;
    if (const Value* videos = jget(*metadata, "videos");
        videos && videos->is_array()) {
        for (const auto& f : videos->as_array()) {
            auto format_url = turl(f, "url");
            if (!format_url) continue;
            Value format = Value::object({});
            format.set("url", Value(*format_url));
            format.set("ext", Value("mp4"));
            format.set("format_id", str_or_null(jstr(f, "name")));
            formats.push_back(format);
        }
    }
    std::optional<std::string> m3u8_url = jstr(*metadata, "hlsManifestUrl");
    if (!m3u8_url) m3u8_url = jstr(*metadata, "ondemandHls");
    if (m3u8_url) {
        M3u8Opts o;
        o.ext = "mp4";
        o.m3u8_id = "hls";
        o.fatal = false;
        for (auto& f : ctx.m3u8_formats(*m3u8_url, video_id, o)) formats.push_back(f);
    }
    for (const auto& [mpd_id, mpd_key] :
         {std::pair{"dash", "ondemandDash"}, std::pair{"webm", "metadataWebmUrl"}}) {
        if (auto mpd_url = jstr(*metadata, mpd_key)) {
            ManifestOpts o;
            o.mpd_id = mpd_id;
            o.fatal = false;
            for (auto& f : ctx.mpd_formats(*mpd_url, video_id, o)) formats.push_back(f);
        }
    }
    for (auto& format : formats) {
        auto format_url = jstr(format, "url").value_or("");
        if (auto fmt_type = rx_opt(ctx, {R"RE(\btype[/=](\d))RE"}, format_url,
                                   "format type")) {
            if (kQuality.count(*fmt_type))
                format.set("quality",
                           Value(static_cast<double>(kQuality.at(*fmt_type))));
        }
    }
    if (auto live_m3u8 = jstr(*metadata, "hlsMasterPlaylistUrl")) {
        M3u8Opts o;
        o.ext = "mp4";
        o.m3u8_id = "hls";
        o.fatal = false;
        for (auto& f : ctx.m3u8_formats(*live_m3u8, video_id, o)) formats.push_back(f);
    }
    if (auto rtmp_url = jstr(*metadata, "rtmpUrl")) {
        Value format = Value::object({});
        format.set("url", Value(*rtmp_url));
        format.set("format_id", Value("rtmp"));
        format.set("ext", Value("flv"));
        formats.push_back(format);
    }
    if (formats.empty() && metadata->contains("paymentInfo"))
        throw ExtractorError("This video is paid, subscribe to download it");
    info.set("formats", Value(formats));
    return info;
IE_END

}  // namespace

void register_group49_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<RTSIE>());
    out.push_back(std::make_shared<LA7IE>());
    out.push_back(std::make_shared<RuutuIE>());
    out.push_back(std::make_shared<CondeNastIE>());
    out.push_back(std::make_shared<NitterIE>());
    out.push_back(std::make_shared<OdnoklassnikiIE>());
}

}  // namespace ytdlp
