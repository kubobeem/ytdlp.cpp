// Site extractors, group 48. See extractors_group48.hpp.
#include "extractors_group48.hpp"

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

// Kaltura embed URL approximation (KalturaIE._extract_url).
std::optional<std::string> kaltura_extract_url(ExtractContext& ctx,
                                               const std::string& webpage) {
    if (auto partner = rx_opt(
            ctx, {R"RE(kaltura\.com/p/(\d+))RE", R"RE(partner_id[=:]\s*["']?(\d+))RE"},
            webpage, "kaltura partner")) {
        if (auto entry = rx_opt(
                ctx,
                {R"RE(entry_id[=:]\s*["']([\w-]+))RE", R"RE(entryId[=:]\s*["']([\w-]+))RE"},
                webpage, "kaltura entry"))
            return "kaltura:" + *partner + ":" + *entry;
    }
    return std::nullopt;
}

// ---- cctv.py ----
IE_CLASS(CCTVIE, "CCTV",
         R"RE(https?://(?:(?:[^/]+)\.(?:cntv|cctv)\.(?:com|cn)|(?:www\.)?ncpa-classic\.com)/(?:[^/]+/)*?(?P<id>[^/?#&]+?)(?:/index)?(?:\.s?html|[?#&]|$))RE")
    std::string display_id = *match_id(url);
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string video_id = rx_fatal(
        ctx,
        {R"RE(var\s+guid\s*=\s*["']([\da-fA-F]+))RE",
         R"RE(videoCenterId(?:["']\s*,|:)\s*["']([\da-fA-F]+))RE",
         R"RE(changePlayer\s*\(\s*["']([\da-fA-F]+))RE",
         R"RE(load[Vv]ideo\s*\(\s*["']([\da-fA-F]+))RE",
         R"RE(var\s+initMyAray\s*=\s*["']([\da-fA-F]+))RE",
         R"RE(var\s+ids\s*=\s*\[["']([\da-fA-F]+))RE"},
        *webpage, "video id");
    auto data = ctx.json("http://vdn.apps.cntv.cn/api/getHttpVideoInfo.do?pid=" +
                             video_id + "&url=" + url + "&idl=32&idlr=32&modifyed=false",
                         video_id);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    Value::Array formats;
    const Value* video = jget(*data, "video");
    if (video && video->is_object()) {
        int quality = 0;
        for (const char* key : {"lowChapters", "chapters"}) {
            const Value* chapters = jget(*video, key);
            if (chapters && chapters->is_array() && !chapters->as_array().empty()) {
                if (auto chapter_url = jstr(chapters->as_array()[0], "url")) {
                    Value format = Value::object({});
                    format.set("url", Value(*chapter_url));
                    format.set("format_id", Value("http"));
                    format.set("quality", Value(quality));
                    format.set("preference", Value(-10));
                    formats.push_back(format);
                }
            }
            ++quality;
        }
    }
    if (auto hls_url = jstr(*data, "hls_url")) {
        static const std::regex maxbr_re(R"RE(maxbr=\d+&?)RE");
        std::string cleaned = std::regex_replace(*hls_url, maxbr_re, "");
        M3u8Opts o;
        o.ext = "mp4";
        o.m3u8_id = "hls";
        o.fatal = false;
        for (auto& f : ctx.m3u8_formats(cleaned, video_id, o)) formats.push_back(f);
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(*data, "title")));
    out.set("description", str_or_null(meta_opt({"description"}, *webpage)));
    out.set("uploader", str_or_null(jstr(*data, "editer_name")));
    if (auto pgmtime = jstr(*data, "f_pgmtime"))
        out.set("timestamp", ll_or_null(unified_timestamp(*pgmtime)));
    if (video) {
        const Value* total = jget(*video, "totalLength");
        out.set("duration", total ? ll_or_null(int_or_none(*total)) : Value());
    }
    out.set("formats", Value(formats));
    return out;
IE_END

// ---- pr0gramm.py ----
// Deviation: cookies unavailable via fetcher, flags fixed to logged-out
// maximum (0b10001); login-required errors raised as ExtractorError.
IE_CLASS(Pr0grammIE, "Pr0gramm",
         R"RE(https?://pr0gramm\.com/(?:[^/?#]+/)+(?P<id>[\d]+)(?:[/?#:]|$))RE")
    std::string video_id = *match_id(url);
    auto call_api = [&](const std::string& endpoint, const std::string& query) {
        auto data = ctx.json("https://pr0gramm.com/api/items/" + endpoint + "?" + query,
                             video_id);
        if (!data) throw ExtractorError("Unable to download API JSON");
        if (auto error = jstr(*data, "error")) {
            if (*error == "nsfwRequired" || *error == "nsflRequired" ||
                *error == "nsfpRequired" || *error == "verificationRequired")
                throw ExtractorError("Login required: " + *error);
            throw ExtractorError("API returned error: " +
                                 jstr(*data, "msg").value_or(*error));
        }
        return *data;
    };
    Value get_data = call_api("get", "id=" + video_id + "&flags=17");
    const Value* items = jget(get_data, "items");
    if (!items || !items->is_array() || items->as_array().empty())
        throw ExtractorError("Could not extract a video");
    Value video_info = items->as_array()[0];
    auto source = jstr(video_info, "image");
    if (!source || source->size() < 3 || source->substr(source->size() - 3) != "mp4")
        throw ExtractorError("Could not extract a video");
    Value metadata = call_api("info", "itemId=" + video_id);
    std::vector<std::pair<double, std::string>> tag_pairs;
    if (const Value* tags = jget(metadata, "tags"); tags && tags->is_array()) {
        for (const auto& tag : tags->as_array()) {
            auto name = jstr(tag, "tag");
            if (!name) continue;
            const Value* confidence = jget(tag, "confidence");
            double conf = confidence && confidence->is_number()
                              ? confidence->as_number()
                              : 0;
            tag_pairs.push_back({conf, *name});
        }
    }
    std::stable_sort(tag_pairs.begin(), tag_pairs.end(),
                     [](const auto& a, const auto& b) { return a.first > b.first; });
    Value::Array tags;
    for (const auto& [conf, name] : tag_pairs) tags.push_back(Value(name));
    auto source_url = [](const std::string& path) {
        return urljoin("https://img.pr0gramm.com", path).value_or(path);
    };
    Value::Array formats;
    if (const Value* variants = jget(video_info, "variants");
        variants && variants->is_array() && !variants->as_array().empty()) {
        for (const auto& variant : variants->as_array()) {
            Value format = Value::object({});
            format.set("format_id", str_or_null(jstr(variant, "name")));
            if (auto path = jstr(variant, "path"))
                format.set("url", Value(source_url(*path)));
            format.set("ext", str_or_null(mimetype2ext(jstr(variant, "mimeType"))));
            format.set("vcodec", str_or_null(jstr(variant, "codec")));
            const Value* width = jget(variant, "width");
            format.set("width", width ? ll_or_null(int_or_none(*width)) : Value());
            const Value* height = jget(variant, "height");
            format.set("height", height ? ll_or_null(int_or_none(*height)) : Value());
            const Value* bitrate = jget(variant, "bitRate");
            format.set("bitrate",
                       bitrate ? ll_or_null(int_or_none(*bitrate)) : Value());
            const Value* filesize = jget(variant, "fileSize");
            format.set("filesize",
                       filesize ? ll_or_null(int_or_none(*filesize)) : Value());
            formats.push_back(format);
        }
    } else {
        Value format = Value::object({});
        format.set("ext", Value("mp4"));
        format.set("format_id", Value("source"));
        format.set("url", Value(source_url(*source)));
        const Value* width = jget(video_info, "width");
        format.set("width", width ? ll_or_null(int_or_none(*width)) : Value());
        const Value* height = jget(video_info, "height");
        format.set("height", height ? ll_or_null(int_or_none(*height)) : Value());
        formats.push_back(format);
    }
    Value subtitles = Value::object({});
    if (const Value* subs = jget(video_info, "subtitles");
        subs && subs->is_array()) {
        for (const auto& sub : subs->as_array()) {
            auto language = jstr(sub, "language");
            if (!language) continue;
            Value entry = Value::object({});
            if (auto path = jstr(sub, "path")) entry.set("url", Value(source_url(*path)));
            entry.set("note", str_or_null(jstr(sub, "label")));
            Value::Array list;
            if (const Value* existing = subtitles.find(*language);
                existing && existing->is_array())
                list = existing->as_array();
            list.push_back(entry);
            subtitles.set(*language, Value(list));
        }
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value("pr0gramm-" + video_id + " by " +
                           jstr(video_info, "user").value_or("")));
    out.set("tags", Value(tags));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    const Value* flags = jget(video_info, "flags");
    long long flag_value = flags ? int_or_none(*flags).value_or(0) : 0;
    out.set("age_limit", Value((flag_value & 0b110) ? 18 : 0));
    out.set("_old_archive_ids",
            Value(Value::Array{Value(archive_id("Pr0grammStatic", video_id))}));
    out.set("uploader", str_or_null(jstr(video_info, "user")));
    out.set("uploader_id", str_or_null(jstr_or_num(video_info, "userId")));
    const Value* up = jget(video_info, "up");
    out.set("like_count", up ? ll_or_null(int_or_none(*up)) : Value());
    const Value* down = jget(video_info, "down");
    out.set("dislike_count", down ? ll_or_null(int_or_none(*down)) : Value());
    const Value* created = jget(video_info, "created");
    out.set("timestamp", created ? ll_or_null(int_or_none(*created)) : Value());
    if (auto thumb = jstr(video_info, "thumb"))
        out.set("thumbnail",
                str_or_null(urljoin("https://thumb.pr0gramm.com", *thumb)));
    return out;
IE_END

// ---- eplus.py ----
// Deviation: login flow not ported (no cookies/POST via fetcher).
IE_CLASS(EplusIbIE, "EplusIb",
         R"RE(https?://live\.eplus\.jp/(?:ex/player\?ib=(?P<id>(?:\w|%2B|%2F){86}%3D%3D)|(?P<id2>sample|\d+)))RE")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups.count("id") ? groups["id"] : groups["id2"];
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value data_json = search_json(R"RE(<script>\s*var app\s*=)RE", *webpage, "data json",
                                  video_id, "", R"RE({(?s:.+)})RE", true, Value(),
                                  nullptr, ctx.warn);
    if (jstr(data_json, "drm_mode").value_or("") == "ON")
        throw ExtractorError("This video is DRM protected");
    if (jstr(data_json, "is_pass_ticket").value_or("") == "YES")
        throw ExtractorError(
            "This URL is for a pass ticket instead of a player page");
    std::string delivery_status = jstr(data_json, "delivery_status").value_or("");
    std::string archive_mode = jstr(data_json, "archive_mode").value_or("");
    std::optional<long long> release_timestamp;
    if (auto event_datetime = jstr(data_json, "event_datetime")) {
        if (auto ts = unified_timestamp(*event_datetime))
            release_timestamp = *ts - 32400;
    }
    std::string release_str = jstr(data_json, "event_datetime_text").value_or("");
    std::string live_status;
    if (delivery_status == "PREPARING") live_status = "is_upcoming";
    else if (delivery_status == "STARTED") live_status = "is_live";
    else if (delivery_status == "STOPPED") {
        if (archive_mode != "ON")
            throw ExtractorError(
                "This event has ended and there is no archive for this event");
        live_status = "post_live";
    } else if (delivery_status == "WAIT_CONFIRM_ARCHIVED") live_status = "post_live";
    else if (delivery_status == "CONFIRMED_ARCHIVE") live_status = "was_live";
    else {
        if (ctx.warn) ctx.warn("Unknown delivery_status " + delivery_status);
        live_status = "is_live";
    }
    Value channels = search_json(R"RE(var\s+listChannels\s*=)RE", *webpage, "hls URLs",
                                 video_id, "", R"RE(\[.+])RE", false,
                                 Value(Value::Array{}), nullptr, ctx.warn);
    Value::Array formats;
    if (!channels.is_array() || channels.as_array().empty()) {
        if (live_status == "is_upcoming")
            throw ExtractorError(
                "Could not find the playlist URL. This live event will begin at " +
                release_str + " JST");
        throw ExtractorError(
            "Could not find the playlist URL. This event may not be accessible");
    }
    if (live_status == "is_upcoming")
        throw ExtractorError("This live event will begin at " + release_str + " JST");
    if (live_status == "post_live")
        throw ExtractorError(
            "This event has ended, and the archive will be available shortly");
    for (const auto& channel : channels.as_array()) {
        if (!channel.is_string()) continue;
        for (auto& f : ctx.m3u8_formats(channel.as_string(), video_id))
            formats.push_back(f);
    }
    if (ctx.warn)
        ctx.warn("Due to technical limitations, the download will be interrupted "
                 "after one hour");
    Value out = Value::object({});
    out.set("id", str_or_null(jstr_or_num(data_json, "app_id")));
    out.set("title", str_or_null(jstr(data_json, "app_name")));
    out.set("formats", Value(formats));
    out.set("live_status", Value(live_status));
    out.set("description", str_or_null(jstr(data_json, "content")));
    out.set("release_timestamp", ll_or_null(release_timestamp));
    return out;
IE_END

// ---- heise.py ----
// Deviation: Kaltura/YouTube embed extraction approximated.
IE_CLASS(HeiseIE, "Heise",
         R"RE(https?://(?:www\.)?heise\.de/(?:[^/]+/)+[^/]+-(?P<id>[0-9]+)\.html)RE")
    std::string video_id = *match_id(url);
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::optional<std::string> title = meta_opt({"fulltitle", "title"}, *webpage);
    if (!title || *title == "c't")
        title = rx_opt(ctx,
                       {R"RE(<div[^>]+class="videoplayerjw"[^>]+data-title="([^"]+)")RE"},
                       *webpage, "title");
    if (!title)
        title = rx_opt(ctx, {R"RE(<h1[^>]+\bclass=["']article_page_title[^>]+>(.+?)<)RE"},
                       *webpage, "title");
    std::optional<std::string> description = og_search_description(*webpage);
    if (!description) description = meta_opt({"description"}, *webpage);
    auto make_kaltura_result = [&](const std::string& kaltura_url) {
        Value out = Value::object({});
        out.set("_type", Value("url_transparent"));
        out.set("url", Value(smuggle_url(
                           kaltura_url,
                           Value::object({{"source_url", Value(url)}}))));
        out.set("ie_key", Value("Kaltura"));
        out.set("title", str_or_null(title));
        out.set("description", str_or_null(description));
        return out;
    };
    if (auto kaltura_url = kaltura_extract_url(ctx, *webpage))
        return make_kaltura_result(*kaltura_url);
    if (auto kaltura_id = rx_opt(ctx, {R"RE(entry-id=["']([^"']+)["'])RE"}, *webpage,
                                 "kaltura id"))
        return make_kaltura_result("kaltura:2238431:" + *kaltura_id);
    // YouTube embeds
    Value::Array yt_entries;
    std::set<std::string> seen_yt;
    static const std::regex yt_re(
        R"RE(youtube(?:-nocookie)?\.com/(?:embed|watch\?v=)([\w-]{11}))RE");
    auto ybegin = std::sregex_iterator(webpage->begin(), webpage->end(), yt_re);
    for (auto it = ybegin; it != std::sregex_iterator(); ++it) {
        std::string yt_id = (*it)[1].str();
        if (seen_yt.count(yt_id)) continue;
        seen_yt.insert(yt_id);
        yt_entries.push_back(url_result("https://www.youtube.com/watch?v=" + yt_id,
                                        std::string("Youtube")));
    }
    if (!yt_entries.empty())
        return playlist_result(Value(yt_entries), video_id, title);
    if (!title) throw ExtractorError("Unable to extract title");
    std::optional<std::string> container_id;
    std::optional<std::string> sequenz_id;
    if (auto feed_params = rx_opt(ctx, {R"RE(/videout/feed\.json\?([^']+))RE"}, *webpage,
                                  "feed params")) {
        container_id = rx_opt(ctx, {R"RE(container=([^&]+))RE"}, *feed_params, "container");
        sequenz_id = rx_opt(ctx, {R"RE(sequenz=([^&]+))RE"}, *feed_params, "sequenz");
    }
    if (!container_id || !sequenz_id) {
        container_id = rx_opt(
            ctx, {R"RE(<div class="videoplayerjw"[^>]+data-container="([0-9]+)")RE"},
            *webpage, "container ID");
        sequenz_id = rx_opt(
            ctx, {R"RE(<div class="videoplayerjw"[^>]+data-sequenz="([0-9]+)")RE"},
            *webpage, "sequenz ID");
    }
    if (!container_id || !sequenz_id)
        throw ExtractorError("Unable to extract container/sequenz ID");
    auto doc = ctx.webpage("http://www.heise.de/videout/feed?container=" +
                               *container_id + "&sequenz=" + *sequenz_id,
                           video_id);
    if (!doc) throw ExtractorError("Unable to download XML");
    Value::Array formats;
    static const std::regex source_re(
        R"RE(<[^>]*source\b[^>]*\blabel="([^"]*)"[^>]*\bfile="([^"]*)")RE");
    auto sbegin = std::sregex_iterator(doc->begin(), doc->end(), source_re);
    for (auto it = sbegin; it != std::sregex_iterator(); ++it) {
        std::string label = (*it)[1].str();
        std::string video_url = (*it)[2].str();
        auto height = rx_opt(ctx, {R"RE(^(?:.*?_)?([0-9]+)p$)RE"}, label, "height");
        auto ext = determine_ext(video_url, "");
        Value format = Value::object({});
        format.set("url", Value(video_url));
        format.set("format_note", Value(label));
        format.set("format_id", Value(ext.value_or("") + "_" + label));
        format.set("height", height ? ll_or_null(str_to_int(*height)) : Value());
        formats.push_back(format);
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value(*title));
    out.set("description", str_or_null(description));
    auto thumbnail = rx_opt(ctx, {R"RE(<[^>]*image>([^<]*)</[^>]*image>)RE"}, *doc,
                            "image");
    if (!thumbnail) thumbnail = og_search_thumbnail(*webpage);
    out.set("thumbnail", str_or_null(thumbnail));
    if (auto date = meta_opt({"date"}, *webpage))
        out.set("timestamp", ll_or_null(parse_iso8601(*date)));
    out.set("formats", Value(formats));
    return out;
IE_END

// ---- gdcvault.py (_WORKING=False upstream) ----
// Deviation: login flow and HEAD redirect resolution not ported.
IE_CLASS(GDCVaultIE, "GDCVault",
         R"RE(https?://(?:www\.)?gdcvault\.com/play/(?P<id>\d+)(?:/(?P<name>[\w-]+))?)RE")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups["id"];
    std::string display_id = groups.count("name") ? groups["name"] : video_id;
    std::string webpage_url = "http://www.gdcvault.com/play/" + video_id;
    auto start_page = ctx.webpage(webpage_url, display_id);
    if (!start_page) throw ExtractorError("Unable to download webpage");
    if (auto direct_url = rx_opt(
            ctx,
            {R"RE(s1\.addVariable\("file",\s*encodeURIComponent\("(/[^"]+)"\);)RE"},
            *start_page, "url")) {
        std::string title = rx_fatal(
            ctx, {R"RE(<td><strong>Session Name:?</strong></td>\s*<td>(.*?)</td>)RE"},
            *start_page, "title");
        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("display_id", Value(display_id));
        out.set("url", Value("http://www.gdcvault.com" + *direct_url));
        out.set("title", Value(title));
        return out;
    }
    std::optional<std::string> embed_url;
    std::string ie_key;
    if (auto kaltura_url = kaltura_extract_url(ctx, *start_page)) {
        embed_url = smuggle_url(*kaltura_url,
                                Value::object({{"source_url", Value(url)}}));
        ie_key = "Kaltura";
    } else {
        auto xml_root = rx_opt(
            ctx,
            {R"RE(<iframe src="(.+?)/(?:gdc-)?player.*?\.html.*?".*?</iframe>)RE"},
            *start_page, "xml root");
        if (!xml_root) {
            if (ctx.warn) ctx.warn("Could not login.");
            throw ExtractorError("Unable to extract xml root");
        }
        auto xml_name = rx_opt(
            ctx, {R"RE(<iframe src=".*?\?xml(?:=|URL=xml/)(.+?\.xml).*?".*?</iframe>)RE"},
            *start_page, "xml filename");
        if (!xml_name) {
            auto entries = ctx.html5_entries(url, *start_page, video_id);
            if (entries.empty()) throw ExtractorError("No HTML5 media entries found");
            Value info = entries[0];
            std::optional<std::string> title = rx_opt(
                ctx, {R"RE(>Session Name:\s*<.*?>\s*<td>(.+?)</td>)RE"}, *start_page,
                "title");
            if (!title) title = og_search_title(*start_page);
            if (title && title->rfind("GDC Vault - ", 0) == 0)
                title = title->substr(12);
            info.set("title", str_or_null(title));
            info.set("id", Value(video_id));
            info.set("display_id", Value(display_id));
            return info;
        }
        embed_url = *xml_root + "/xml/" + *xml_name;
        ie_key = "DigitallySpeaking";
    }
    Value out = Value::object({});
    out.set("_type", Value("url_transparent"));
    out.set("id", Value(video_id));
    out.set("display_id", Value(display_id));
    out.set("url", Value(*embed_url));
    out.set("ie_key", Value(ie_key));
    return out;
IE_END

// ---- nekohacker.py ----
// Upstream _VALID_URL has a (?!free-dl) negative lookahead on the
// id that PyRegex cannot express; suitable() restores it exactly
// (any id starting with "free-dl", not only the exact segment).
class NekoHackerIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NekoHacker"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?nekohacker\.com/(?P<id>[\w-]+))RE";
    }
    bool suitable(const std::string& url) const override {
        if (!InfoExtractor::suitable(url)) return false;
        size_t host = url.find("nekohacker.com/");
        if (host == std::string::npos) return false;
        return url.compare(host + 15, 7, "free-dl") != 0;
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    std::string playlist_id = match_id(url).value_or("");
    if (playlist_id.rfind("free-dl", 0) == 0)
        throw ExtractorError("Unsupported URL: " + url);
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto playlist = get_element_by_class("playlist", *webpage);
    if (!playlist) {
        auto iframe = rx_opt(ctx, {R"RE(<iframe[^>]+\bsrc=["']([^"']+)["'])RE"}, *webpage,
                             "iframe src");
        if (!iframe || !url_or_none(*iframe))
            throw ExtractorError("No playlist or embed found in webpage");
        static const std::regex spotify_re(R"RE(^https?://(?:\w+\.)?spotify\.com/)RE");
        if (std::regex_search(*iframe, spotify_re))
            throw ExtractorError("Spotify embeds are not supported");
        return url_result(url, std::string("Generic"));
    }
    Value player_params = search_json(
        R"RE(var srp_player_params_[\da-f]+\s*=)RE", *webpage, "player params",
        playlist_id, "", R"RE({(?s:.+)})RE", false, Value(Value::object({})), nullptr,
        ctx.warn);
    Value::Array entries;
    static const std::regex track_re(R"RE((<li[^>]+data-audiopath[^>]+>))RE");
    auto begin = std::sregex_iterator(playlist->begin(), playlist->end(), track_re);
    int track_number = 0;
    for (auto it = begin; it != std::sregex_iterator(); ++it) {
        ++track_number;
        Value attrs = extract_attributes((*it)[1].str());
        std::string audio_path = attrs.get_string("data-audiopath", "");
        auto ext = determine_ext(audio_path, std::nullopt);
        Value entry = Value::object({});
        entry.set("url", str_or_null(url_or_none(audio_path)));
        entry.set("ext", str_or_null(ext));
        entry.set("id", Value(attrs.get_string("data-trackid", "")));
        entry.set("title", Value(attrs.get_string("data-tracktitle", "")));
        entry.set("track", Value(attrs.get_string("data-tracktitle", "")));
        entry.set("album", Value(attrs.get_string("data-albumtitle", "")));
        entry.set("duration",
                  ll_or_null(parse_duration(attrs.get_string("data-tracktime", ""))));
        std::string release = attrs.get_string("data-releasedate", "");
        std::string release_digits;
        for (char c : release)
            if (c != '.') release_digits += c;
        if (release_digits.size() >= 8)
            entry.set("release_date", Value(release_digits.substr(0, 8)));
        entry.set("thumbnail", str_or_null(turl(player_params, "artwork")));
        entry.set("track_number", Value(track_number));
        entry.set("artists", Value(Value::Array{Value("Neko Hacker")}));
        entry.set("vcodec", Value("none"));
        entry.set("acodec", ext && *ext == "mp3" ? Value("mp3") : Value());
        entries.push_back(entry);
    }
    std::optional<std::string> album;
    if (!entries.empty()) album = jstr(entries[0], "album");
    return playlist_result(Value(entries), playlist_id, album);
IE_END

// ---- msn.py ----
IE_CLASS(MSNIE, "MSN",
         R"RE(https?://(?:(?:www|preview)\.)?msn\.com/(?P<locale>[a-z]{2}-[a-z]{2})/(?:[^/?#]+/)+(?P<display_id>[^/?#]+)/[a-z]{2}-(?P<id>[\da-zA-Z]+))RE")
    auto groups = match_valid_url(url).first;
    std::string locale = groups["locale"];
    std::string display_id = groups["display_id"];
    std::string page_id = groups["id"];
    auto json_data = ctx.json(
        "https://assets.msn.com/content/view/v2/Detail/" + locale + "/" + page_id,
        page_id);
    if (!json_data) throw ExtractorError("Unable to download JSON metadata");
    Value common = Value::object({});
    common.set("title", str_or_null(jstr(*json_data, "title")));
    std::optional<std::string> description = jstr(*json_data, "abstract");
    if (!description) {
        if (auto body = jstr(*json_data, "body")) description = clean_html(*body);
    }
    common.set("description", str_or_null(description));
    if (auto created = jstr(*json_data, "createdDateTime"))
        common.set("timestamp", ll_or_null(parse_iso8601(*created)));
    if (auto published = jstr(*json_data, "publishedDateTime"))
        common.set("release_timestamp", ll_or_null(parse_iso8601(*published)));
    if (auto updated = jstr(*json_data, "updatedDateTime"))
        common.set("modified_timestamp", ll_or_null(parse_iso8601(*updated)));
    const Value* thumbnail = jget(*json_data, "thumbnail");
    const Value* thumb_image = thumbnail ? jget(*thumbnail, "image") : nullptr;
    common.set("thumbnail", thumb_image ? str_or_null(turl(*thumb_image, "url")) : Value());
    const Value* video_metadata = jget(*json_data, "videoMetadata");
    if (video_metadata) {
        const Value* play_time = jget(*video_metadata, "playTime");
        common.set("duration", play_time ? ll_or_null(int_or_none(*play_time)) : Value());
    }
    Value::Array tags;
    if (const Value* keywords = jget(*json_data, "keywords");
        keywords && keywords->is_array())
        for (const auto& k : keywords->as_array())
            if (k.is_string()) tags.push_back(k);
    common.set("tags", Value(tags));
    const Value* provider = jget(*json_data, "provider");
    if (provider) {
        common.set("uploader", str_or_null(jstr(*provider, "name")));
        common.set("uploader_id", str_or_null(jstr_or_num(*provider, "id")));
    }
    std::string page_type = jstr(*json_data, "type").value_or("");
    auto source_url = turl(*json_data, "sourceHref");
    if (page_type == "video") {
        const Value* third_party = jget(*json_data, "thirdPartyVideoPlayer");
        bool third_party_enabled =
            third_party && jget(*third_party, "enabled") &&
            jget(*third_party, "enabled")->truthy();
        if (third_party_enabled && source_url) return url_result(*source_url);
        Value::Array formats;
        Value subtitles = Value::object({});
        if (video_metadata) {
            if (const Value* files = jget(*video_metadata, "externalVideoFiles");
                files && files->is_array()) {
                for (const auto& file : files->as_array()) {
                    auto file_url = turl(file, "url");
                    if (!file_url) continue;
                    auto ext = determine_ext(*file_url, std::nullopt);
                    if (ext && *ext == "m3u8") {
                        M3u8Opts o;
                        o.ext = "mp4";
                        o.m3u8_id = "hls";
                        o.fatal = false;
                        auto [fmts, subs] =
                            ctx.m3u8_formats_and_subtitles(*file_url, page_id, o);
                        for (auto& f : fmts) formats.push_back(f);
                        subtitles = merge_subtitles(std::vector<Value>{subtitles, subs});
                    } else if (ext && *ext == "mpd") {
                        ManifestOpts o;
                        o.mpd_id = "dash";
                        o.fatal = false;
                        auto [fmts, subs] =
                            ctx.mpd_formats_and_subtitles(*file_url, page_id, o);
                        for (auto& f : fmts) formats.push_back(f);
                        subtitles = merge_subtitles(std::vector<Value>{subtitles, subs});
                    } else {
                        Value format = Value::object({});
                        format.set("url", Value(*file_url));
                        format.set("format_id", str_or_null(jstr(file, "format")));
                        const Value* file_size = jget(file, "fileSize");
                        format.set("filesize",
                                   file_size ? ll_or_null(int_or_none(*file_size))
                                             : Value());
                        const Value* height = jget(file, "height");
                        format.set("height",
                                   height ? ll_or_null(int_or_none(*height)) : Value());
                        const Value* width = jget(file, "width");
                        format.set("width",
                                   width ? ll_or_null(int_or_none(*width)) : Value());
                        formats.push_back(format);
                    }
                }
            }
            if (const Value* captions = jget(*video_metadata, "closedCaptions");
                captions && captions->is_array()) {
                for (const auto& caption : captions->as_array()) {
                    auto href = turl(caption, "href");
                    if (!href) continue;
                    std::string lang = jstr(caption, "locale").value_or("en-us");
                    Value entry = Value::object({});
                    entry.set("url", Value(*href));
                    entry.set("ext", Value("ttml"));
                    Value::Array list;
                    if (const Value* existing = subtitles.find(lang);
                        existing && existing->is_array())
                        list = existing->as_array();
                    list.push_back(entry);
                    subtitles.set(lang, Value(list));
                }
            }
        }
        Value out = common;
        out.set("id", Value(page_id));
        out.set("display_id", Value(display_id));
        out.set("formats", Value(formats));
        out.set("subtitles", subtitles);
        return out;
    }
    if (page_type == "webcontent") {
        if (!source_url) throw ExtractorError("Could not find source URL");
        return url_result(*source_url);
    }
    if (page_type == "article") {
        Value::Array entries;
        if (const Value* embeds = jget(*json_data, "socialEmbeds");
            embeds && embeds->is_array()) {
            for (const auto& embed : embeds->as_array()) {
                if (auto post_url = turl(embed, "postUrl"))
                    entries.push_back(url_result(*post_url));
            }
        }
        return playlist_result(Value(entries), page_id, std::nullopt, std::nullopt,
                               false, common);
    }
    throw ExtractorError("Unsupported page type: " + page_type);
IE_END

// ---- sejmpl.py (_WORKING=False upstream) ----
// Deviation: rfc3339_to_atende approximated by parse_iso8601 * 1000;
// js_to_json transform not applied to cameras list.
IE_CLASS(SejmIE, "Sejm",
         R"RE(https?://(?:(?:www\.)?sejm\.gov\.pl/[Ss]ejm(?P<term>\d+)\.nsf/transmisje(?:_arch)?\.xsp(?:\?[^#]*)?#(?P<id>[\dA-F]+)|(?:www\.)?sejm\.gov\.pl/[Ss]ejm(?P<term2>\d+)\.nsf/transmisje(?:_arch)?\.xsp\?(?:[^#]+&)?unid=(?P<id2>[\dA-F]+)|sejm-embed\.redcdn\.pl/[Ss]ejm(?P<term3>\d+)\.nsf/VideoFrame\.xsp/(?P<id3>[\dA-F]+)))RE")
    auto groups = match_valid_url(url).first;
    std::string term = groups.count("term") ? groups["term"]
                       : groups.count("term2") ? groups["term2"]
                                               : groups["term3"];
    std::string video_id = groups.count("id") ? groups["id"]
                           : groups.count("id2") ? groups["id2"]
                                                 : groups["id3"];
    auto frame = ctx.webpage("https://sejm-embed.redcdn.pl/Sejm" + term +
                                 ".nsf/VideoFrame.xsp/" + video_id,
                             video_id);
    if (!frame) throw ExtractorError("Unable to download webpage");
    auto data = ctx.json("https://www.sejm.gov.pl/Sejm" + term +
                             ".nsf/transmisje_arch.xsp/json/" + video_id,
                         video_id);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    const Value* params = jget(*data, "params");
    Value params_obj = params ? *params : Value::object({});
    std::optional<std::string> title;
    if (auto t = jstr(*data, "title")) {
        std::string trimmed = trim(*t);
        if (!trimmed.empty()) title = trimmed;
    }
    std::string status = jstr(*data, "status").value_or("");
    std::optional<std::string> live_status;
    if (status == "VIDEO_ENDED") live_status = "was_live";
    else if (status == "VIDEO_PLAYING") live_status = "is_live";
    else if (ctx.warn) ctx.warn("unknown status: " + status);
    auto to_atende = [](const std::optional<std::string>& v) -> long long {
        if (!v) return 0;
        auto ts = parse_iso8601(*v);
        return ts ? *ts * 1000 : 0;
    };
    long long start_time = to_atende(jstr(params_obj, "start"));
    std::optional<long long> stop_time;
    std::optional<long long> duration;
    if (live_status && *live_status == "was_live") {
        stop_time = to_atende(jstr(params_obj, "stop"));
        duration = (*stop_time - start_time) / 1000;
    }
    Value::Array entries;
    auto add_entry = [&](const std::optional<std::string>& file, bool legacy) {
        if (!file) return;
        std::string file_url = proto_relative_url(*file);
        std::optional<std::string> stream_id;
        if (!legacy) {
            file_url += (file_url.find('?') == std::string::npos ? "?" : "&") +
                        std::string("startTime=") + std::to_string(start_time);
            if (stop_time)
                file_url += "&stopTime=" + std::to_string(*stop_time);
            stream_id = rx_opt(ctx, {R"RE(/o2/sejm/([^/]+)/[^./]+\.livx)RE"}, file_url,
                               "stream id");
            if (!stream_id) throw ExtractorError("Unable to extract stream id");
        }
        Value entry = Value::object({});
        entry.set("url", Value(file_url));
        entry.set("duration", ll_or_null(duration));
        if (legacy) {
            entry.set("id", Value(video_id));
            entry.set("title", str_or_null(title));
        } else {
            entry.set("_type", Value("url_transparent"));
            entry.set("ie_key", Value("redcdnlivx"));
            entry.set("id", Value(*stream_id));
            entry.set("title", Value(title ? *title + " - " + *stream_id : *stream_id));
        }
        entries.push_back(entry);
    };
    Value cameras = search_json(R"RE(var\s+cameras\s*=)RE", *frame, "camera list",
                                video_id, "", R"RE(\[(?s:.+)])RE", false,
                                Value(Value::Array{}), nullptr, ctx.warn);
    if (cameras.is_array()) {
        for (const auto& camera : cameras.as_array()) {
            const Value* file = jget(camera, "file");
            if (!file || !file->is_object()) continue;
            if (auto flv = jstr(*file, "flv")) add_entry(flv, false);
            else if (auto mp4 = jstr(*file, "mp4")) add_entry(mp4, true);
            else if (ctx.warn) ctx.warn("Unknown camera stream type found");
        }
    }
    const Value* mig = jget(params_obj, "mig");
    if (mig && mig->truthy()) {
        add_entry(rx_opt(ctx, {R"RE(var sliUrl\s*=\s*'([^']+)')RE"}, *frame,
                         "sign language interpreter url"),
                  false);
    }
    Value out = Value::object({});
    out.set("_type", Value("playlist"));
    out.set("entries", Value(entries));
    out.set("id", Value(video_id));
    out.set("title", str_or_null(title));
    if (auto desc = jstr(*data, "desc"))
        out.set("description", str_or_null(clean_html(*desc)));
    out.set("duration", ll_or_null(duration));
    out.set("live_status", str_or_null(live_status));
    std::optional<std::string> location;
    if (auto loc = jstr(*data, "location")) {
        std::string trimmed = trim(*loc);
        if (!trimmed.empty()) location = trimmed;
    }
    out.set("location", str_or_null(location));
    return out;
IE_END

// ---- mainstreaming.py ----
IE_CLASS(MainStreamingIE, "MainStreaming",
         R"RE(https?://(?:webtools-?)?(?P<host>[A-Za-z0-9-]*\.msvdn\.net)/(?:embed|amp_embed|content)/(?P<id>\w+))RE")
    auto groups = match_valid_url(url).first;
    std::string host = groups["host"];
    std::string video_id = groups["id"];
    auto webtools_host = [](std::string h) {
        if (h.rfind("webtools", 0) != 0)
            h = "webtools" + std::string(h.rfind(".", 0) == 0 ? "" : "-") + h;
        return h;
    };
    auto call_api = [&](const std::string& path, bool fatal) {
        return ctx.json("https://" + webtools_host(host) + "/api/v2/" + path, video_id,
                        fatal);
    };
    std::optional<Value> content_info;
    if (auto response = call_api("content/" + video_id, false)) {
        if (const Value* info = jget(*response, "playerContentInfo"))
            content_info = *info;
    }
    if (!content_info) {
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value player_config = Value::object({});
        if (auto config_text = rx_opt(ctx, {R"RE(config\s*=\s*({.+?})\s*;)RE"},
                                      *webpage, "mainstreaming player config")) {
            auto parsed = parse_json_ie(*config_text, video_id, nullptr, false, "",
                                        true);
            if (parsed) player_config = *parsed;
        }
        const Value* info = jget(player_config, "contentInfo");
        if (!info) throw ExtractorError("Unable to extract contentInfo");
        content_info = *info;
    }
    host = jstr(*content_info, "host").value_or(host);
    video_id = jstr_or_num(*content_info, "contentID").value_or(video_id);
    std::optional<std::string> title = jstr(*content_info, "title");
    std::optional<std::string> description = jstr(*content_info, "longDescription");
    if (!description) description = jstr(*content_info, "shortDescription");
    std::string live_status = "not_live";
    const Value* drm = jget(*content_info, "drmEnabled");
    if (drm && drm->truthy()) throw ExtractorError("This video is DRM protected");
    if (auto alternative = jstr_or_num(*content_info, "alternativeContentID")) {
        if (ctx.warn)
            ctx.warn("Ignoring alternative content ID: " + *alternative);
    }
    const Value* content_type_v = jget(*content_info, "contentType");
    auto content_type = content_type_v ? int_or_none(*content_type_v) : std::nullopt;
    std::optional<std::string> format_base_url;
    Value::Array formats;
    Value subtitles = Value::object({});
    if (content_type && *content_type == 20) {
        const Value* settings = jget(*content_info, "playerSettings");
        bool dvr = settings && jget(*settings, "dvrEnabled") &&
                   jget(*settings, "dvrEnabled")->truthy();
        format_base_url = "https://" + host + "/live/" +
                          jstr_or_num(*content_info, "liveSourceID").value_or("") + "/" +
                          video_id + "/%s" + (dvr ? "?DVR" : "");
        live_status = "is_live";
        auto heartbeat = call_api("heartbeat/" + video_id, false);
        if (heartbeat) {
            const Value* up = jget(*heartbeat, "heartBeatUp");
            if (up && up->is_bool() && !up->as_bool())
                throw ExtractorError("MainStreaming said: " +
                                     jstr(*heartbeat, "responseMessage").value_or(""));
        }
    } else if (content_type && *content_type == 31) {
        Value::Array entries;
        if (const Value* contents = jget(*content_info, "playlistContents");
            contents && contents->is_array()) {
            for (const auto& entry : contents->as_array()) {
                auto content_id = jstr_or_num(entry, "contentID");
                Value out_entry = Value::object({});
                out_entry.set("_type", Value("url"));
                out_entry.set("ie_key", Value("MainStreaming"));
                out_entry.set("id", str_or_null(content_id));
                const Value* dur = jget(entry, "duration");
                const Value* total = dur ? jget(*dur, "totalSeconds") : nullptr;
                out_entry.set("duration",
                              total ? ll_or_null(int_or_none(*total)) : Value());
                out_entry.set("title", str_or_null(jstr(entry, "title")));
                out_entry.set("url", Value("https://" + host + "/embed/" +
                                           content_id.value_or("")));
                entries.push_back(out_entry);
            }
        }
        return playlist_result(Value(entries), video_id, title, description);
    } else if (content_type && *content_type == 10) {
        format_base_url = "https://" + host + "/vod/" + video_id + "/%s";
        Value format = Value::object({});
        std::string original = *format_base_url;
        original.replace(original.find("%s"), 2, "original.mp4");
        format.set("url", Value(original));
        format.set("format_note", Value("original"));
        format.set("quality", Value(1));
        formats.push_back(format);
    } else {
        throw ExtractorError("Unknown content type " +
                             (content_type ? std::to_string(*content_type)
                                           : std::string("None")));
    }
    if (format_base_url) {
        std::string m3u8_url = *format_base_url;
        m3u8_url.replace(m3u8_url.find("%s"), 2, "playlist.m3u8");
        std::string mpd_url = *format_base_url;
        mpd_url.replace(mpd_url.find("%s"), 2, "manifest.mpd");
        M3u8Opts o;
        o.fatal = false;
        auto [m3u8_fmts, m3u8_subs] =
            ctx.m3u8_formats_and_subtitles(m3u8_url, video_id, o);
        ManifestOpts mo;
        mo.fatal = false;
        auto [mpd_fmts, mpd_subs] =
            ctx.mpd_formats_and_subtitles(mpd_url, video_id, mo);
        subtitles = merge_subtitles(std::vector<Value>{m3u8_subs, mpd_subs});
        for (auto& f : m3u8_fmts) formats.push_back(f);
        for (auto& f : mpd_fmts) formats.push_back(f);
    }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(title));
    out.set("description", str_or_null(description));
    out.set("formats", Value(formats));
    out.set("live_status", Value(live_status));
    if (auto duration = jstr(*content_info, "duration"))
        out.set("duration", ll_or_null(parse_duration(*duration)));
    if (const Value* tags = jget(*content_info, "tags")) out.set("tags", *tags);
    out.set("subtitles", subtitles);
    out.set("thumbnail",
            Value("https://" + webtools_host(host) + "/image/" + video_id + "/poster"));
    return out;
IE_END

// ---- ninaprotocol.py ----
IE_CLASS(NinaProtocolIE, "NinaProtocol",
         R"RE(https?://(?:www\.)?ninaprotocol\.com/releases/(?P<id>[^/#?]+))RE")
    std::string video_id = *match_id(url);
    auto response = ctx.json("https://api.ninaprotocol.com/v1/releases/" + video_id,
                             video_id);
    if (!response) throw ExtractorError("Unable to download JSON metadata");
    const Value* release_v = jget(*response, "release");
    if (!release_v) throw ExtractorError("Unable to extract release");
    Value release = *release_v;
    video_id = jstr(release, "publicKey").value_or(video_id);
    const Value* metadata = jget(release, "metadata");
    const Value* properties = metadata ? jget(*metadata, "properties") : nullptr;
    const Value* hub = jget(release, "hub");
    const Value* publisher = jget(release, "publisherAccount");
    Value common = Value::object({});
    common.set("album", properties ? str_or_null(jstr(*properties, "title")) : Value());
    const Value* hub_data = hub ? jget(*hub, "data") : nullptr;
    std::optional<std::string> album_artist;
    if (hub_data) album_artist = jstr(*hub_data, "displayName");
    if (!album_artist && publisher) album_artist = jstr(*publisher, "displayName");
    common.set("album_artist", str_or_null(album_artist));
    if (auto datetime = jstr(release, "datetime"))
        common.set("timestamp", ll_or_null(parse_iso8601(*datetime)));
    common.set("thumbnail", metadata ? str_or_null(turl(*metadata, "image")) : Value());
    common.set("uploader", publisher ? str_or_null(jstr(*publisher, "handle")) : Value());
    common.set("uploader_id",
               publisher ? str_or_null(jstr(*publisher, "publicKey")) : Value());
    common.set("channel", hub ? str_or_null(jstr(*hub, "handle")) : Value());
    common.set("channel_id", hub ? str_or_null(jstr(*hub, "publicKey")) : Value());
    Value::Array tags;
    if (properties) {
        if (const Value* tag_list = jget(*properties, "tags");
            tag_list && tag_list->is_array())
            for (const auto& tag : tag_list->as_array())
                if (tag.is_string()) tags.push_back(tag);
    }
    common.set("tags", Value(tags));
    Value::Array entries;
    if (properties) {
        if (const Value* files = jget(*properties, "files");
            files && files->is_array()) {
            int track_num = 0;
            for (const auto& track : files->as_array()) {
                auto uri = turl(track, "uri");
                if (!uri) continue;
                ++track_num;
                Value entry = common;
                entry.set("id", Value(video_id + "_" + std::to_string(track_num)));
                entry.set("url", Value(*uri));
                entry.set("title", str_or_null(jstr(track, "track_title")));
                entry.set("track", str_or_null(jstr(track, "track_title")));
                entry.set("ext", str_or_null(mimetype2ext(jstr(track, "type"))));
                const Value* track_no = jget(track, "track");
                entry.set("track_number",
                          track_no ? ll_or_null(int_or_none(*track_no)) : Value());
                const Value* duration = jget(track, "duration");
                entry.set("duration",
                          duration ? ll_or_null(int_or_none(*duration)) : Value());
                entry.set("vcodec", Value("none"));
                entries.push_back(entry);
            }
        }
    }
    Value out = common;
    out.set("_type", Value("playlist"));
    out.set("id", Value(video_id));
    out.set("entries", Value(entries));
    out.set("display_id", str_or_null(jstr(release, "slug")));
    out.set("title", metadata ? str_or_null(jstr(*metadata, "name")) : Value());
    out.set("description",
            metadata ? str_or_null(jstr(*metadata, "description")) : Value());
    return out;
IE_END

}  // namespace

void register_group48_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<CCTVIE>());
    out.push_back(std::make_shared<Pr0grammIE>());
    out.push_back(std::make_shared<EplusIbIE>());
    out.push_back(std::make_shared<HeiseIE>());
    out.push_back(std::make_shared<GDCVaultIE>());
    out.push_back(std::make_shared<NekoHackerIE>());
    out.push_back(std::make_shared<MSNIE>());
    out.push_back(std::make_shared<SejmIE>());
    out.push_back(std::make_shared<MainStreamingIE>());
    out.push_back(std::make_shared<NinaProtocolIE>());
}

}  // namespace ytdlp
