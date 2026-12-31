// Site extractors, group 57. See extractors_group57.hpp.
#include "extractors_group57.hpp"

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

// ---- gettr.py ----
// Deviation: streaming join POST body not sent through ExtractContext::json.
std::optional<Value> gettr_api(ExtractContext& ctx, const std::string& path,
                               const std::string& video_id) {
    auto data = ctx.json("https://api.gettr.com/u/" + path, video_id);
    if (!data) return std::nullopt;
    const Value* result = jget(*data, "result");
    if (!result) return std::nullopt;
    return *result;
}

IE_CLASS(GettrIE, "Gettr", R"RE(https?://(www\.)?gettr\.com/post/(?P<id>[a-z0-9]+))RE")
    std::string post_id = *match_id(url);
    auto webpage = ctx.webpage(url, post_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto api_data = gettr_api(ctx, "post/" + post_id +
                                       "?incl=\"poststats|userinfo\"",
                              post_id);
    if (!api_data) throw ExtractorError("Unable to download JSON metadata");
    const Value* post = jget(*api_data, "data");
    if (!post) throw ExtractorError("Unable to extract post data");
    const Value* user = nullptr;
    if (const Value* aux = jget(*api_data, "aux"))
        if (const Value* uinf = jget(*aux, "uinf"))
            user = jget(*uinf, jstr_or_num(*post, "uid").value_or(""));
    auto vid = jstr(*post, "vid");
    auto ovid = jstr(*post, "ovid");
    if (jstr(*post, "p_type").value_or("") == "stream")
        return url_result("https://gettr.com/streaming/" + post_id,
                          std::string("GettrStreaming"), post_id);
    if (!ovid && !vid) {
        auto embed_url = turl(*post, "prevsrc");
        std::optional<std::string> shared_id;
        if (const Value* aux = jget(*api_data, "aux"))
            if (const Value* shrd = jget(*aux, "shrdpst"))
                shared_id = jstr_or_num(*shrd, "_id");
        if (!shared_id) {
            if (const Value* rpst = jget(*post, "rpstIds");
                rpst && rpst->is_array() && !rpst->as_array().empty() &&
                rpst->as_array()[0].is_string())
                shared_id = rpst->as_array()[0].as_string();
        }
        if (embed_url) return url_result(*embed_url);
        if (shared_id)
            return url_result("https://gettr.com/post/" + *shared_id,
                              std::string("Gettr"), shared_id);
        throw ExtractorError("There's no video in this post.");
    }
    SearchOpts o; o.fatal = false;
    std::string description =
        jstr(*post, "txt").value_or(og_search_description(*webpage, o).value_or(""));
    std::string title = description;
    std::optional<std::string> uploader =
        user ? jstr(*user, "nickname") : std::nullopt;
    if (!uploader) {
        std::string og_title = og_search_title(*webpage, o).value_or("");
        uploader = rx_opt(ctx, {R"RE(^(.+?) on GETTR)RE"}, og_title, "uploader");
    }
    if (uploader) title = *uploader + " - " + title;
    Value::Array formats;
    Value subtitles = Value::object({});
    if (vid) {
        M3u8Opts mo; mo.ext = "mp4"; mo.m3u8_id = "hls"; mo.fatal = false;
        auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
            urljoin("https://media.gettr.com/", *vid).value_or(*vid), post_id, mo);
        for (auto& f : fmts) formats.push_back(f);
        subtitles = subs;
    }
    if (ovid) {
        Value f = Value::object({});
        f.set("url", str_or_null(urljoin("https://media.gettr.com/", *ovid)));
        f.set("format_id", Value("ovid"));
        f.set("ext", Value("mp4"));
        const Value* w = jget(*post, "vid_wid");
        const Value* h = jget(*post, "vid_hgt");
        f.set("width", w ? ll_or_null(int_or_none(*w)) : Value());
        f.set("height", h ? ll_or_null(int_or_none(*h)) : Value());
        formats.push_back(f);
    }
    Value out = Value::object({});
    out.set("id", Value(post_id));
    out.set("title", Value(title));
    out.set("description", Value(description));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    out.set("uploader", str_or_null(uploader));
    std::optional<std::string> uploader_id;
    if (user) {
        uploader_id = jstr_or_num(*user, "_id");
        if (!uploader_id) uploader_id = jstr(*user, "username");
    }
    if (!uploader_id) uploader_id = jstr_or_num(*post, "uid");
    out.set("uploader_id", str_or_null(uploader_id));
    std::optional<std::string> thumbnail;
    if (auto main_img = jstr(*post, "main"))
        thumbnail = urljoin("https://media.gettr.com/", *main_img);
    if (!thumbnail) thumbnail = meta_opt({"og:image", "image"}, *webpage);
    out.set("thumbnail", thumbnail ? str_or_null(url_or_none(*thumbnail)) : Value());
    const Value* cdate = jget(*post, "cdate");
    if (!cdate) cdate = jget(*post, "udate");
    out.set("timestamp",
            cdate ? ll_or_null(int_or_none(*cdate, 1000)) : Value());
    const Value* duration = jget(*post, "vid_dur");
    out.set("duration",
            duration ? ll_or_null(int_or_none(*duration)) : Value());
    const Value* tags = jget(*post, "htgs");
    out.set("tags", tags ? *tags : Value());
    return out;
IE_END

IE_CLASS(GettrStreamingIE, "GettrStreaming",
         R"RE(https?://(www\.)?gettr\.com/streaming/(?P<id>[a-z0-9]+))RE")
    std::string video_id = *match_id(url);
    auto video_info = gettr_api(ctx, "live/join/" + video_id, video_id);
    if (!video_info) throw ExtractorError("Unable to download JSON metadata");
    const Value* live = jget(*video_info, "broadcast");
    if (!live) throw ExtractorError("Unable to extract broadcast info");
    auto live_url = turl(*live, "url");
    Value::Array formats;
    Value subtitles = Value::object({});
    if (live_url) {
        M3u8Opts mo; mo.ext = "mp4"; mo.m3u8_id = "hls"; mo.fatal = false;
        auto [fmts, subs] =
            ctx.m3u8_formats_and_subtitles(*live_url, video_id, mo);
        for (auto& f : fmts) formats.push_back(f);
        subtitles = subs;
    }
    Value::Array thumbnails;
    if (const Value* post_data = jget(*video_info, "postData")) {
        if (const Value* imgs = jget(*post_data, "imgs");
            imgs && imgs->is_array()) {
            for (const auto& img : imgs->as_array()) {
                if (!img.is_string()) continue;
                Value t = Value::object({});
                t.set("url", str_or_null(
                                 urljoin("https://media.gettr.com/", img.as_string())));
                thumbnails.push_back(t);
            }
        }
    }
    const Value* post_data = jget(*video_info, "postData");
    const Value* host = jget(*video_info, "liveHostInfo");
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", post_data ? str_or_null(jstr(*post_data, "ttl")) : Value());
    out.set("description",
            post_data ? str_or_null(jstr(*post_data, "dsc")) : Value());
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    out.set("thumbnails", Value(thumbnails));
    out.set("uploader", host ? str_or_null(jstr(*host, "nickname")) : Value());
    out.set("uploader_id",
            host ? str_or_null(jstr_or_num(*host, "_id")) : Value());
    const Value* views = jget(*live, "viewsCount");
    out.set("view_count", views ? ll_or_null(int_or_none(*views)) : Value());
    const Value* start = jget(*live, "startAt");
    out.set("timestamp", start ? ll_or_null(int_or_none(*start, 1000)) : Value());
    const Value* duration = jget(*live, "duration");
    out.set("duration",
            duration ? ll_or_null(int_or_none(*duration, 1000)) : Value());
    const Value* is_live = jget(*live, "isLive");
    out.set("is_live", is_live && is_live->is_bool() ? Value(is_live->as_bool())
                                                     : Value());
    return out;
IE_END

// ---- toggle.py ----
// Deviation: GetMediaInfo POST body is query-encoded (MediaID only).
IE_CLASS(ToggleIE, "toggle",
         R"RE((?:https?://(?:(?:www\.)?mewatch|video\.toggle)\.sg/(?:en|zh)/(?:[^/]+/){2,}|toggle:)(?P<id>[0-9]+))RE")
    std::string video_id = *match_id(url);
    auto info = ctx.json(
        "http://tvpapi.as.tvinci.com/v2_9/gateways/jsonpostgw.aspx?m=GetMediaInfo",
        video_id, true, std::nullopt, {{"MediaID", video_id}});
    if (!info) throw ExtractorError("Unable to download JSON metadata");
    Value::Array formats;
    if (const Value* files = jget(*info, "Files");
        files && files->is_array()) {
        for (const auto& file : files->as_array()) {
            auto file_url = turl(file, "URL");
            auto vid_format = jstr(file, "Format");
            if (!file_url || *file_url == "NA" || !vid_format) continue;
            std::string ext = determine_ext(*file_url, std::nullopt).value_or("");
            std::string format_id = *vid_format;
            format_id.erase(std::remove(format_id.begin(), format_id.end(), ' '),
                            format_id.end());
            if (ext == "m3u8") {
                M3u8Opts o; o.ext = "mp4"; o.m3u8_id = format_id; o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*file_url, video_id, o)) {
                    if (jstr(f, "url").value_or("").find("/fpshls/") !=
                        std::string::npos)
                        continue;
                    formats.push_back(f);
                }
            } else if (ext == "mpd") {
                ManifestOpts o; o.mpd_id = format_id; o.fatal = false;
                for (auto& f : ctx.mpd_formats(*file_url, video_id, o))
                    formats.push_back(f);
            } else if (ext == "ism") {
                ManifestOpts o; o.fatal = false;
                for (auto& f : ctx.ism_formats(*file_url, video_id, o))
                    formats.push_back(f);
            } else if (ext == "mp4") {
                Value f = Value::object({});
                f.set("ext", Value(ext));
                f.set("url", Value(*file_url));
                f.set("format_id", Value(format_id));
                formats.push_back(f);
            }
        }
    }
    Value::Array thumbnails;
    if (const Value* pictures = jget(*info, "Pictures");
        pictures && pictures->is_array()) {
        for (const auto& picture : pictures->as_array()) {
            if (!picture.is_object()) continue;
            auto pic_url = turl(picture, "URL");
            if (!pic_url) continue;
            Value t = Value::object({});
            t.set("url", Value(*pic_url));
            std::string pic_size = jstr(picture, "PicSize").value_or("");
            auto width = rx_opt(ctx, {R"RE((\d+)[xX](\d+))RE"}, pic_size, "width");
            auto height =
                rx_opt(ctx, {R"RE(\d+[xX](\d+))RE"}, pic_size, "height");
            if (width && height) {
                t.set("width", ll_or_null(int_or_none(Value(*width))));
                t.set("height", ll_or_null(int_or_none(Value(*height))));
            }
            thumbnails.push_back(t);
        }
    }
    auto counter = [&](const std::string& prefix) {
        const Value* f = jget(*info, prefix + "Counter");
        if (!f || !f->truthy()) {
            std::string lower = prefix;
            std::transform(lower.begin(), lower.end(), lower.begin(),
                           [](unsigned char c) { return std::tolower(c); });
            f = jget(*info, lower + "_counter");
        }
        return f ? int_or_none(*f) : std::nullopt;
    };
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(*info, "MediaName")));
    auto desc = jstr(*info, "Description");
    out.set("description",
            desc ? str_or_null(strip_or_none(Value(*desc))) : Value());
    const Value* duration = jget(*info, "Duration");
    out.set("duration", duration ? ll_or_null(int_or_none(*duration)) : Value());
    auto created = jstr(*info, "CreationDate");
    out.set("timestamp",
            created ? ll_or_null(parse_iso8601(*created)) : Value());
    const Value* rating = jget(*info, "Rating");
    out.set("average_rating",
            rating ? ll_or_null(int_or_none(*rating)) : Value());
    out.set("view_count", ll_or_null(counter("View")));
    out.set("like_count", ll_or_null(counter("Like")));
    out.set("thumbnails", Value(thumbnails));
    out.set("formats", Value(formats));
    return out;
IE_END

IE_CLASS(MeWatchIE, "mewatch",
         R"RE(https?://(?:(?:www|live)\.)?mewatch\.sg/watch/[^/?#&]+-(?P<id>[0-9]+))RE")
    std::string item_id = *match_id(url);
    auto data = ctx.json("https://cdn.mewatch.sg/api/items/" + item_id, item_id,
                         true, std::nullopt, {{"segments", "all"}});
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    std::string custom_id = jstr_or_num(*data, "customId").value_or("");
    return url_result("toggle:" + custom_id, std::string("toggle"), custom_id);
IE_END

// ---- getcourseru.py ----
// Deviation: login flow not ported; page must already be accessible.
// Negative lookaheads encoded without lookahead (player02 host and
// pl//teach/ path prefixes excluded); player registers first.
IE_CLASS(GetCourseRuPlayerIE, "GetCourseRuPlayer",
         R"RE(https?://(?:player02\.getcourse\.ru|cf-api-2\.vhcdn\.com)/sign-player/?\?(?:[^#]+&)?json=[^#&]+)RE")
    auto webpage = ctx.webpage(url, std::nullopt);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value config = search_json(R"RE(window\.configs\s*=)RE", *webpage, "config",
                               std::nullopt);
    std::string video_id = jstr_or_num(config, "gcFileId").value_or("");
    auto [formats, subtitles] = ctx.m3u8_formats_and_subtitles(
        jstr(config, "masterPlaylistUrl").value_or(""), video_id);
    Value out = Value::object({});
    out.set("title", str_or_null(jstr(config, "videoHash")));
    out.set("thumbnail", str_or_null(turl(config, "previewUrl")));
    const Value* duration = jget(config, "videoDuration");
    out.set("duration", duration ? ll_or_null(int_or_none(*duration)) : Value());
    out.set("id", Value(video_id));
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    out.set("subtitles", subtitles);
    return out;
IE_END

IE_CLASS(GetCourseRuIE, "GetCourseRu",
         R"RE(https?://(?:(?:[a-zA-Z0-9-]{1,7}|[a-zA-Z0-9-]{9,}|[a-oq-zA-Z0-9-][a-zA-Z0-9-]{7}|p[a-km-zA-Z0-9-][a-zA-Z0-9-]{6}|pl[b-zA-Z0-9-][a-zA-Z0-9-]{4}|pla[a-xzA-Z0-9-][a-zA-Z0-9-]{4}|play[a-df-zA-Z0-9-][a-zA-Z0-9-]{3}|playe[a-qs-zA-Z0-9-][a-zA-Z0-9-]{2}|player[a-zA-Z1-9-][a-zA-Z0-9-]|player0[a-zA-Z013-9-])\.getcourse\.(?:ru|io)|academymel\.online|marafon\.mani-beauty\.com|on\.psbook\.ru)/(?:(?:pl/)?teach/control/lesson/view\?(?:[^#]+&)?id=(?P<lesson_id>\d+)|(?P<id>(?:[^pt?#][^?#]*|p(?:[^l?#][^?#]*|l(?:[^/?#][^?#]*|)|)|t(?:[^e?#][^?#]*|e(?:[^a?#][^?#]*|a(?:[^c?#][^?#]*|c(?:[^h?#][^?#]*|h(?:[^/?#][^?#]*|)|)|)|)|)|))(?:[?#]|$)))RE")
    auto [named, groups] = match_valid_url(url);
    std::string display_id = named.count("lesson_id") &&
                                     !named["lesson_id"].empty()
                                 ? named["lesson_id"]
                                 : named["id"];
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string playlist_id =
        rx_opt(ctx, {R"RE(window\.(?:lessonId|gcsObjectId)\s*=\s*(\d+))RE"},
               *webpage, "playlist id")
            .value_or(display_id);
    SearchOpts o; o.fatal = false;
    std::optional<std::string> title = og_search_title(*webpage, o);
    if (!title) title = html_extract_title(*webpage, "title", o);
    Value::Array entries;
    static const std::regex re(
        R"RE(<iframe[^>]+\bsrc=['"](https?://(?:player02\.getcourse\.ru|cf-api-2\.vhcdn\.com)/sign-player/?\?(?:[^#]+&)?json=[^#&]+[^'"]*))RE");
    for (auto it = std::sregex_iterator(webpage->begin(), webpage->end(), re);
         it != std::sregex_iterator(); ++it) {
        Value entry = url_result((*it)[1].str(),
                                 std::string("GetCourseRuPlayer"),
                                 std::nullopt, title, true);
        entries.push_back(entry);
    }
    Value extra = Value::object({});
    extra.set("display_id", Value(display_id));
    return playlist_result(Value(entries), playlist_id, title, std::nullopt,
                           false, extra);
IE_END

// ---- rtvslo.py ----
IE_CLASS(RTVSLOIE, "rtvslo.si",
         R"RE(https?://(?:(?:365|4d)\.rtvslo\.si/arhiv/[^/?#&;]+|(?:www\.)?rtvslo\.si/rtv365/arhiv)/(?P<id>\d+))RE")
    std::string v_id = *match_id(url);
    std::string api_base =
        "https://api.rtvslo.si/ava/{}/{}?client_id=82013fb3a531d5414f478747c1aca622";
    auto api_url = [&](const std::string& method) {
        std::string out = api_base;
        out.replace(out.find("{}"), 2, method);
        out.replace(out.find("{}"), 2, v_id);
        return out;
    };
    auto meta_data = ctx.json(api_url("getRecordingDrm"), v_id);
    if (!meta_data) throw ExtractorError("Unable to download JSON metadata");
    const Value* meta = jget(*meta_data, "response");
    if (!meta) throw ExtractorError("Unable to extract metadata");
    Value::Array thumbs;
    if (const Value* images = jget(*meta, "images");
        images && images->is_object()) {
        for (const auto& [k, v] : images->as_object()) {
            Value t = Value::object({});
            t.set("id", Value(k));
            t.set("url", v);
            Value headers = Value::object({});
            headers.set("Accept", Value("image/jpeg"));
            t.set("http_headers", headers);
            thumbs.push_back(t);
        }
    }
    Value subs = Value::object({});
    const Value* subs_obj = jget(*meta, "subs");
    const Value* subtitles_list =
        subs_obj ? jget(*subs_obj, "subtitles") : nullptr;
    if (subtitles_list && subtitles_list->is_array()) {
        for (const auto& s : subtitles_list->as_array()) {
            std::string lang = jstr(s, "language").value_or("und");
            if (lang == "Slovenski") lang = "sl";
            Value entry = Value::object({});
            entry.set("url", str_or_null(turl(s, "file")));
            std::string format = jstr(s, "format").value_or("");
            std::transform(format.begin(), format.end(), format.begin(),
                           [](unsigned char c) { return std::tolower(c); });
            entry.set("ext", format.empty() ? Value() : Value(format));
            Value::Array existing;
            if (const Value* cur = subs.find(lang); cur && cur->is_array())
                existing = cur->as_array();
            existing.push_back(entry);
            subs.set(lang, Value(existing));
        }
    }
    auto jwt = jstr(*meta, "jwt");
    if (!jwt)
        throw ExtractorError(
            "Site did not provide an authentication token, cannot proceed.");
    auto media_data = ctx.json(api_url("getMedia"), v_id, true, std::nullopt,
                               {{"jwt", *jwt}});
    if (!media_data) throw ExtractorError("Unable to download JSON metadata");
    const Value* media = jget(*media_data, "response");
    if (!media) throw ExtractorError("Unable to extract media");
    Value::Array formats;
    auto wowza = [&](const std::string& adaptive_url) {
        return ctx.wowza_formats(adaptive_url, v_id, "m3u8_native",
                                 {"smil", "f4m", "dash"});
    };
    if (const Value* adaptive = jget(*media, "addaptiveMedia")) {
        if (auto adaptive_url = turl(*adaptive, "hls_sec"))
            for (auto& f : wowza(*adaptive_url)) formats.push_back(f);
    }
    if (const Value* adaptive = jget(*media, "addaptiveMedia_sl")) {
        if (auto adaptive_url = turl(*adaptive, "hls_sec")) {
            for (auto f : wowza(*adaptive_url)) {
                f.set("format_id",
                      Value("sign-" + jstr(f, "format_id").value_or("")));
                f.set("format_note", Value("Sign language interpretation"));
                f.set("preference", Value(-10));
                if (jstr(f, "language").value_or("") == "eng" &&
                    jstr(f, "acodec").value_or("") != "none")
                    f.set("language", Value("slv"));
                formats.push_back(f);
            }
        }
    }
    if (const Value* media_files = jget(*media, "mediaFiles");
        media_files && media_files->is_array()) {
        for (const auto& mediafile : media_files->as_array()) {
            const Value* streams = jget(mediafile, "streams");
            if (!streams) continue;
            if (auto https_url = turl(*streams, "https")) {
                Value f = Value::object({});
                f.set("url", Value(*https_url));
                std::string media_type = jstr(mediafile, "mediaType").value_or("");
                std::transform(media_type.begin(), media_type.end(),
                               media_type.begin(),
                               [](unsigned char c) { return std::tolower(c); });
                f.set("ext", media_type.empty() ? Value() : Value(media_type));
                auto set_int = [&](const char* key, const char* field) {
                    const Value* v = jget(mediafile, field);
                    f.set(key, v ? ll_or_null(int_or_none(*v)) : Value());
                };
                set_int("width", "width");
                set_int("height", "height");
                set_int("tbr", "bitrate");
                set_int("filesize", "filesize");
                formats.push_back(f);
            }
            if (auto hls_url = turl(*streams, "hls_sec"))
                for (auto& f : wowza(*hls_url)) formats.push_back(f);
        }
    }
    for (const auto& f : formats) {
        if (jstr(f, "url").value_or("").find("intermission.mp4") !=
            std::string::npos)
            throw ExtractorError("This video is only available in SI");
        if (jstr(f, "manifest_url").value_or("").find("dummy_720p.mp4") !=
                std::string::npos &&
            jstr(*meta, "stub").value_or("") == "error")
            throw ExtractorError("rtvslo.si said: Clip not available");
    }
    std::string webpage_url;
    if (const Value* canonical = jget(*meta, "canonical")) {
        webpage_url = jstr(*canonical, "domain").value_or("") +
                      jstr(*canonical, "path").value_or("");
    }
    std::optional<std::string> broadcast = jstr(*meta, "broadcastDate");
    if (!broadcast) {
        if (const Value* dates = jget(*meta, "broadcastDates");
            dates && dates->is_array() && !dates->as_array().empty() &&
            dates->as_array()[0].is_string())
            broadcast = dates->as_array()[0].as_string();
    }
    Value out = Value::object({});
    out.set("id", Value(v_id));
    out.set("webpage_url", Value(webpage_url));
    out.set("title", str_or_null(jstr(*meta, "title")));
    out.set("formats", Value(formats));
    out.set("subtitles", subs);
    out.set("thumbnails", Value(thumbs));
    out.set("description", str_or_null(jstr(*meta, "description")));
    out.set("timestamp",
            broadcast ? ll_or_null(unified_timestamp(*broadcast)) : Value());
    auto recording = jstr(*meta, "recordingDate");
    out.set("release_timestamp",
            recording ? ll_or_null(unified_timestamp(*recording)) : Value());
    const Value* duration = jget(*meta, "duration");
    if (duration && duration->truthy()) {
        out.set("duration", *duration);
    } else {
        auto length = jstr(*meta, "length");
        auto parsed = length ? parse_duration(*length) : std::nullopt;
        out.set("duration", parsed ? Value(*parsed) : Value());
    }
    const Value* genre = jget(*meta, "genre");
    out.set("tags", genre ? *genre : Value());
    out.set("series", str_or_null(jstr(*meta, "showName")));
    out.set("series_id", str_or_null(jstr_or_num(*meta, "showId")));
    return out;
IE_END

IE_CLASS(RTVSLOShowIE, "rtvslo.si:show",
         R"RE(https?://(?:365|4d)\.rtvslo\.si/oddaja/[^/?#&]+/(?P<id>\d+))RE")
    std::string playlist_id = *match_id(url);
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value::Array entries;
    static const std::regex re(R"RE(<a [^>]*\bhref="(/arhiv/[^"]+)")RE");
    for (auto it = std::sregex_iterator(webpage->begin(), webpage->end(), re);
         it != std::sregex_iterator(); ++it) {
        auto entry_url = urljoin("https://365.rtvslo.si", (*it)[1].str());
        if (entry_url)
            entries.push_back(url_result(*entry_url, std::string("rtvslo.si")));
    }
    SearchOpts o; o.fatal = false;
    Value extra = Value::object({});
    if (auto thumb = og_search_thumbnail(*webpage, o))
        extra.set("thumbnail", Value(*thumb));
    return playlist_result(Value(entries), playlist_id,
                           html_extract_title(*webpage, "title", o),
                           og_search_description(*webpage, o), false, extra);
IE_END

// ---- sbscokr.py ----
std::optional<Value> sbs_api(ExtractContext& ctx, const std::string& video_id,
                             const std::string& rscuse = "") {
    return ctx.json("https://api.play.sbs.co.kr/1.0/sbs_vodall/" + video_id,
                    video_id, true, std::nullopt,
                    {{"platform", "pcweb"},
                     {"protocol", "download"},
                     {"absolute_show", "Y"},
                     {"service", "program"},
                     {"ssl", "Y"},
                     {"rscuse", rscuse}});
}

IE_CLASS(SBSCoKrIE, "sbs.co.kr",
         R"RE(https?://(?:allvod\.sbs\.co\.kr/allvod/vod(?:Package)?EndPage\.do\?(?:[^#]+&)?mdaId=(?P<id>\d+)|programs\.sbs\.co\.kr/(?:enter|drama|culture|sports|plus|mtv|kth)/[a-z0-9]+/(?:vod|clip|movie)/\d+/(?P<id2>(?:OC)?\d+)))RE")
    auto [named, groups] = match_valid_url(url);
    std::string video_id = named.count("id") && !named["id"].empty()
                               ? named["id"]
                               : named["id2"];
    auto details = sbs_api(ctx, video_id);
    if (!details) throw ExtractorError("Unable to download JSON metadata");
    const Value* vod = jget(*details, "vod");
    const Value* source_obj = vod ? jget(*vod, "source") : nullptr;
    const Value* source = source_obj ? jget(*source_obj, "mediasource") : nullptr;
    Value empty = Value::object({});
    if (!source) source = &empty;
    Value::Array formats;
    std::vector<Value> streams;
    if (source_obj) {
        if (const Value* list = jget(*source_obj, "mediasourcelist");
            list && list->is_array()) {
            for (const auto& s : list->as_array())
                if (jstr(s, "mediaurl") || jstr(s, "mediarscuse"))
                    streams.push_back(s);
        }
    }
    if (streams.empty()) streams.push_back(*source);
    for (auto stream : streams) {
        if (!jstr(stream, "mediaurl")) {
            std::string rscuse = jstr(stream, "mediarscuse").value_or("");
            auto new_details = sbs_api(ctx, video_id, rscuse);
            const Value* new_vod = new_details ? jget(*new_details, "vod") : nullptr;
            const Value* new_source_obj =
                new_vod ? jget(*new_vod, "source") : nullptr;
            const Value* new_source =
                new_source_obj ? jget(*new_source_obj, "mediasource") : nullptr;
            if (!new_source) continue;
            if (jstr(*new_source, "mediarscuse") == jstr(*source, "mediarscuse") ||
                !jstr(*new_source, "mediaurl"))
                continue;
            stream = *new_source;
        }
        Value f = Value::object({});
        f.set("url", str_or_null(turl(stream, "mediaurl")));
        f.set("format_id", str_or_null(jstr(stream, "mediarscuse")));
        f.set("format_note", str_or_null(jstr(stream, "medianame")));
        for (const auto& [k, v] : parse_resolution(jstr(stream, "quality").value_or("")))
            f.set(k, Value(static_cast<double>(v)));
        const Value* rscuse = jget(stream, "mediarscuse");
        f.set("preference", rscuse ? ll_or_null(int_or_none(*rscuse)) : Value());
        formats.push_back(f);
    }
    auto caption_url = source_obj ? turl(*source_obj, "subtitle") : std::nullopt;
    const Value* info = vod ? jget(*vod, "info") : nullptr;
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", info ? str_or_null(jstr(*info, "title")) : Value());
    auto set_int = [&](const char* key, const char* field) {
        const Value* f = info ? jget(*info, field) : nullptr;
        out.set(key, f ? ll_or_null(int_or_none(*f)) : Value());
    };
    set_int("duration", "duration");
    set_int("view_count", "viewcount");
    set_int("like_count", "likecount");
    auto synopsis = info ? jstr(*info, "synopsis") : std::nullopt;
    out.set("description",
            synopsis ? str_or_null(clean_html(*synopsis)) : Value());
    const Value* content = info ? jget(*info, "content") : nullptr;
    std::optional<std::string> episode;
    if (content) {
        episode = jstr(*content, "contenttitle");
        if (!episode) episode = jstr(*content, "title");
    }
    out.set("episode", str_or_null(episode));
    const Value* number = content ? jget(*content, "number") : nullptr;
    out.set("episode_number", number ? ll_or_null(int_or_none(*number)) : Value());
    std::optional<std::string> series;
    if (info) {
        if (const Value* program = jget(*info, "program"))
            series = jstr(*program, "programtitle");
    }
    out.set("series", str_or_null(series));
    set_int("age_limit", "targetage");
    auto broaddate = info ? jstr(*info, "broaddate") : std::nullopt;
    out.set("release_timestamp",
            broaddate ? ll_or_null(parse_iso8601(*broaddate)) : Value());
    std::optional<std::string> thumbnail;
    if (source_obj) {
        if (const Value* thumb = jget(*source_obj, "thumbnail"))
            thumbnail = turl(*thumb, "origin");
    }
    out.set("thumbnail", str_or_null(thumbnail));
    out.set("formats", Value(formats));
    if (caption_url) {
        Value sub_entry = Value::object({});
        sub_entry.set("url", Value(*caption_url));
        Value subs = Value::object({});
        subs.set("ko", Value(Value::Array{sub_entry}));
        out.set("subtitles", subs);
    } else {
        out.set("subtitles", Value());
    }
    return out;
IE_END

IE_CLASS(SBSCoKrAllvodProgramIE, "sbs.co.kr:allvod_program",
         R"RE(https?://allvod\.sbs\.co\.kr/allvod/vod(?:Free)?ProgramDetail\.do\?(?:[^#]+&)?pgmId=(?P<id>P?\d+))RE")
    std::string program_id = *match_id(url);
    auto details = ctx.json(
        "https://allvod.sbs.co.kr/allvod/vodProgramDetail/"
        "vodProgramDetailAjax.do",
        program_id, true, std::nullopt,
        {{"pgmId", program_id}, {"currentCount", "10000"}});
    if (!details) throw ExtractorError("Unable to download JSON metadata");
    Value::Array entries;
    if (const Value* list = jget(*details, "list");
        list && list->is_array()) {
        for (const auto& item : list->as_array()) {
            auto video_id = jstr_or_num(item, "mdaId");
            if (!video_id) continue;
            entries.push_back(url_result(
                "https://allvod.sbs.co.kr/allvod/vodEndPage.do?mdaId=" +
                    *video_id,
                std::string("sbs.co.kr")));
        }
    }
    return playlist_result(Value(entries), program_id);
IE_END

IE_CLASS(SBSCoKrProgramsVodIE, "sbs.co.kr:programs_vod",
         R"RE(https?://programs\.sbs\.co\.kr/(?:enter|drama|culture|sports|plus|mtv)/(?P<id>[a-z0-9]+)/vods)RE")
    std::string program_slug = *match_id(url);
    auto data = ctx.json(
        "https://static.apis.sbs.co.kr/program-api/1.0/menu/" + program_slug,
        program_slug);
    if (!data) throw ExtractorError("Unable to download JSON metadata");
    const Value* program = jget(*data, "program");
    std::string program_id =
        program ? jstr_or_num(*program, "programid").value_or("") : "";
    return url_result(
        "https://allvod.sbs.co.kr/allvod/vodProgramDetail.do?pgmId=" +
            program_id,
        std::string("sbs.co.kr:allvod_program"));
IE_END

}  // namespace

void register_group57_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<GettrIE>());
    out.push_back(std::make_shared<GettrStreamingIE>());
    out.push_back(std::make_shared<ToggleIE>());
    out.push_back(std::make_shared<MeWatchIE>());
    out.push_back(std::make_shared<GetCourseRuPlayerIE>());
    out.push_back(std::make_shared<GetCourseRuIE>());
    out.push_back(std::make_shared<RTVSLOIE>());
    out.push_back(std::make_shared<RTVSLOShowIE>());
    out.push_back(std::make_shared<SBSCoKrIE>());
    out.push_back(std::make_shared<SBSCoKrAllvodProgramIE>());
    out.push_back(std::make_shared<SBSCoKrProgramsVodIE>());
}

}  // namespace ytdlp
