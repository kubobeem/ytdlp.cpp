// Site extractors, group 41: microsoftembed.py / nba.py / qqmusic.py.
// See extractors_group41.hpp for the list.
#include "extractors_group41.hpp"

#include <algorithm>
#include <cctype>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "cookies.hpp"  // base64_decode_str
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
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

// ---- small helpers (same shapes as group28) ----

std::optional<std::string> rx_opt(ExtractContext& ctx,
                                  const std::vector<std::string>& pats,
                                  const std::string& text,
                                  const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    auto v = ctx.search(pats, text, name, o);
    if (v && v->is_string()) return v->as_string();
    auto g0 = search_regex_group(pats, text, name, 0, o);
    if (!g0 || !g0->is_string()) return std::nullopt;
    return g0->as_string();
}
std::string rx_fatal(ExtractContext& ctx, const std::vector<std::string>& pats,
                     const std::string& text, const std::string& name) {
    auto v = rx_opt(ctx, pats, text, name);
    if (!v) throw RegexNotFoundError("Unable to extract " + name);
    return *v;
}
SearchOpts nonfatal_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    return o;
}
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
Value num_or_null(const std::optional<double>& d) {
    return d ? Value(*d) : Value();
}
const Value* jget(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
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
    if (f->is_number())
        return std::to_string(static_cast<long long>(f->as_number()));
    return std::nullopt;
}
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string trim_ws(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::string replace_all(std::string s, const std::string& from,
                        const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
// traverse_obj(..., {str}) / ({url_or_none}) style leaf accessors.
std::optional<std::string> trav_str(const Value* v) {
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
std::optional<std::string> trav_url(const Value* v) {
    auto s = trav_str(v);
    if (!s) return std::nullopt;
    return url_or_none(*s);
}
std::optional<long long> trav_int(const Value* v) {
    if (!v) return std::nullopt;
    return int_or_none(*v);
}
std::optional<long long> trav_iso8601(const Value* v) {
    auto s = trav_str(v);
    if (!s) return std::nullopt;
    return parse_iso8601(*s);
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

// Python _WORKING = False (all of nba.py).
#define IE_CLASS_NW(name, key, valid)                                 \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        bool working() const override { return false; }             \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_END } };

// =====================================================================
// microsoftembed.py
// =====================================================================

// MicrosoftMediusBaseIE._sub_to_dict: group subtitle dicts by 'tag'
// (default 'und'), popping the tag.
Value sub_to_dict(const std::vector<Value>& subtitle_list) {
    Value subtitles = Value::object({});
    for (Value sub : subtitle_list) {
        std::string tag = "und";
        if (sub.is_object()) {
            if (auto t = jstr(sub, "tag")) tag = *t;
            sub.erase("tag");
        }
        Value* arr = subtitles.find(tag);
        if (!arr) {
            subtitles.set(tag, Value::array({}));
            arr = subtitles.find(tag);
        }
        arr->as_array().push_back(sub);
    }
    return subtitles;
}

// MicrosoftMediusBaseIE._extract_ism.
std::vector<Value> medius_extract_ism(ExtractContext& ctx,
                                      const std::string& ism_url,
                                      const std::string& video_id,
                                      bool fatal = true) {
    ManifestOpts o;
    o.fatal = fatal;
    auto formats = ctx.ism_formats(ism_url, video_id, o);
    for (auto& fmt : formats) {
        auto lang = jstr(fmt, "language");
        auto fid = jstr(fmt, "format_id").value_or("");
        if ((!lang || *lang != "eng") && !contains(fid, "English"))
            fmt.set("language_preference", Value(-10));
    }
    return formats;
}

IE_CLASS(MicrosoftEmbedIE, "MicrosoftEmbed",
         R"RE(https?://(?:www\.)?microsoft\.com/(?:[^/]+/)?videoplayer/embed/(?P<id>[a-z0-9A-Z]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto metadata = ctx.json(
        "https://prod-video-cms-rt-microsoft-com.akamaized.net/vhs/api/videos/" +
            video_id,
        video_id);
    if (!metadata) throw ExtractorError("Unable to download metadata");

    Value formats = Value::array({});
    const Value* streams = jget(*metadata, "streams");
    if (streams && streams->is_object()) {
        for (const auto& [source_type, source] : streams->as_object()) {
            auto source_url = jstr(source, "url").value_or("");
            if (source_type == "smooth_Streaming") {
                ManifestOpts o;
                o.ism_id = std::string("mss");
                o.fatal = false;
                for (auto& f : ctx.ism_formats(source_url, video_id, o))
                    formats.as_array().push_back(f);
            } else if (source_type == "apple_HTTP_Live_Streaming") {
                M3u8Opts o;
                o.ext = std::string("mp4");
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(source_url, video_id, o))
                    formats.as_array().push_back(f);
            } else if (source_type == "mPEG_DASH") {
                ManifestOpts o;
                o.fatal = false;
                for (auto& f : ctx.mpd_formats(source_url, video_id, o))
                    formats.as_array().push_back(f);
            } else {
                Value fmt = Value::object({});
                fmt.set("format_id", Value(source_type));
                fmt.set("url", Value(source_url));
                const Value* h = jget(source, "heightPixels");
                fmt.set("height", h ? *h : Value());
                const Value* w = jget(source, "widthPixels");
                fmt.set("width", w ? *w : Value());
                formats.as_array().push_back(fmt);
            }
        }
    }

    Value subtitles = Value::object({});
    const Value* captions = jget(*metadata, "captions");
    if (captions && captions->is_object()) {
        for (const auto& [lang, data] : captions->as_object()) {
            Value sub = Value::object({});
            sub.set("url", str_or_null(jstr(data, "url")));
            sub.set("ext", Value("vtt"));
            subtitles.set(lang, Value::array({sub}));
        }
    }

    Value thumbnails = Value::array({});
    const Value* snippet = jget(*metadata, "snippet");
    const Value* thumbs = snippet ? jget(*snippet, "thumbnails") : nullptr;
    if (thumbs && thumbs->is_array()) {
        for (const auto& thumb : thumbs->as_array()) {
            Value t = Value::object({});
            t.set("url", str_or_null(jstr(thumb, "url")));
            const Value* w = jget(thumb, "width");
            t.set("width", (w && w->truthy()) ? *w : Value());
            const Value* h = jget(thumb, "height");
            t.set("height", (h && h->truthy()) ? *h : Value());
            thumbnails.as_array().push_back(t);
        }
    }
    remove_duplicate_formats(thumbnails);

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title",
             str_or_null(snippet ? jstr(*snippet, "title") : std::nullopt));
    std::optional<long long> timestamp;
    if (snippet) {
        if (auto d = jstr(*snippet, "activeStartDate"))
            timestamp = unified_timestamp(*d);
    }
    info.set("timestamp", ll_or_null(timestamp));
    long long age_limit = 0;
    if (snippet) {
        if (const Value* a = jget(*snippet, "minimumAge"))
            age_limit = int_or_none(*a).value_or(0);
    }
    info.set("age_limit", Value(static_cast<double>(age_limit)));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    info.set("thumbnails", thumbnails);
    return info;
IE_END

IE_CLASS(MicrosoftMediusIE, "MicrosoftMedius",
         R"RE(https?://medius\.microsoft\.com/Embed/(?:Video\?id=|video-nc/|VideoDetails/)(?P<id>[\da-f-]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(
        "https://medius.microsoft.com/Embed/video-nc/" + video_id, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");

    // _extract_subtitle
    std::vector<Value> captions;
    Value config = search_json(R"RE(const\s+captionsConfiguration\s*=)RE",
                               *webpage, "captions", video_id, "",
                               R"RE({(?s:.+)})RE", false, Value(), nullptr,
                               ctx.warn);
    const Value* lang_list = jget(config, "languageList");
    if (lang_list && lang_list->is_array()) {
        for (const auto& entry : lang_list->as_array()) {
            auto sub_url = trav_url(jget(entry, "src"));
            if (!sub_url) continue;
            Value sub = Value::object({});
            sub.set("url", Value(*sub_url));
            if (auto tag = jstr(entry, "srclang")) sub.set("tag", Value(*tag));
            if (auto name = jstr(entry, "kind")) sub.set("name", Value(*name));
            captions.push_back(sub);
        }
    }
    if (captions.empty()) {
        for (const auto& groups : findall_regex(
                 R"RE(var\s+file\s+=\s+\{[^}]+\'(https://[^\']+\.vtt\?[^\']+))RE",
                 *webpage)) {
            if (groups.size() < 2) continue;
            const std::string& sub_url = groups[1];
            std::string base = url_basename(sub_url);
            size_t vtt = base.find(".vtt");
            if (vtt != std::string::npos) base = base.substr(0, vtt);
            size_t us = base.rfind('_');
            std::string tag =
                us == std::string::npos ? base : base.substr(us + 1);
            Value sub = Value::object({});
            sub.set("url", Value(sub_url));
            sub.set("tag", Value(tag));
            captions.push_back(sub);
        }
    }

    std::string ism_url = rx_fatal(
        ctx, {R"RE(StreamUrl\s*=\s*"([^"]+manifest)")RE"}, *webpage, "ism url");
    Value formats = Value::array({});
    for (auto& f : medius_extract_ism(ctx, ism_url, video_id))
        formats.as_array().push_back(f);

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", str_or_null(og_search_title(*webpage, nonfatal_opts(ctx))));
    info.set("description",
             str_or_null(og_search_description(*webpage, nonfatal_opts(ctx))));
    info.set("formats", formats);
    info.set("thumbnail",
             str_or_null(og_search_thumbnail(*webpage, nonfatal_opts(ctx))));
    info.set("subtitles", sub_to_dict(captions));
    return info;
IE_END

IE_CLASS(MicrosoftLearnPlaylistIE, "MicrosoftLearnPlaylist",
         R"RE(https?://learn\.microsoft\.com/(?:[\w-]+/)?(?P<type>shows|events)/(?P<id>[\w-]+)/?(?:[?#]|$))RE")
    auto groups = match_valid_url(url).first;
    std::string playlist_id = groups.at("id");
    std::string playlist_type = groups.at("type");
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto title = og_search_title(*webpage, nonfatal_opts(ctx));
    auto description = og_search_description(*webpage, nonfatal_opts(ctx));
    std::string sub_type = playlist_type == "shows" ? "episodes" : "sessions";
    std::string url_base = "https://learn.microsoft.com/api/contentbrowser/search/" +
                           playlist_type + "/" + playlist_id + "/" + sub_type;
    // Python _entries is a generator; materialized eagerly here, with
    // the same paging stop condition.
    Value entries = Value::array({});
    long long skip = 0;
    while (true) {
        auto playlist_info = ctx.json(
            url_base, playlist_id, true,
            std::string("Downloading entries ") + std::to_string(skip),
            {{"locale", "en-us"}, {"$skip", std::to_string(skip)}});
        if (!playlist_info) throw ExtractorError("Unable to download entries");
        std::vector<std::string> url_paths;
        const Value* results = jget(*playlist_info, "results");
        if (results && results->is_array()) {
            for (const auto& r : results->as_array())
                if (auto p = jstr(r, "url")) url_paths.push_back(*p);
        }
        for (const auto& path : url_paths)
            entries.as_array().push_back(
                url_result("https://learn.microsoft.com/en-us" + path));
        skip += static_cast<long long>(url_paths.size());
        long long count = 0;
        if (const Value* c = jget(*playlist_info, "count"))
            count = int_or_none(*c).value_or(0);
        if (skip >= count || url_paths.empty()) break;
    }
    return playlist_result(entries, playlist_id, title, description);
IE_END

IE_CLASS(MicrosoftLearnEpisodeIE, "MicrosoftLearnEpisode",
         R"RE(https?://learn\.microsoft\.com/(?:[\w-]+/)?shows/[\w-]+/(?P<id>[^?#/]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    SearchOpts fatal_opts;
    fatal_opts.warn = ctx.warn;
    auto entry_id =
        html_search_meta({"entryId"}, *webpage, std::string("entryId"), fatal_opts);
    if (!entry_id) throw RegexNotFoundError("Unable to extract entryId");
    auto video_info = ctx.json(
        "https://learn.microsoft.com/api/video/public/v1/entries/" + *entry_id,
        video_id);
    if (!video_info) throw ExtractorError("Unable to download video info");
    const Value* pub = jget(*video_info, "publicVideo");
    Value empty_obj = Value::object({});
    const Value& public_video = pub ? *pub : empty_obj;

    Value formats = Value::array({});
    if (auto ism_url = trav_url(jget(public_video, "adaptiveVideoUrl"))) {
        for (auto& f : medius_extract_ism(ctx, *ism_url, video_id, false))
            formats.as_array().push_back(f);
    }
    if (auto hls_url = trav_url(jget(public_video, "adaptiveVideoHLSUrl"))) {
        M3u8Opts o;
        o.ext = std::string("mp4");
        o.m3u8_id = std::string("hls");
        o.fatal = false;
        for (auto& f : ctx.m3u8_formats(*hls_url, video_id, o))
            formats.as_array().push_back(f);
    }
    if (auto mpd_url = trav_url(jget(public_video, "adaptiveVideoDashUrl"))) {
        ManifestOpts o;
        o.mpd_id = std::string("dash");
        o.fatal = false;
        for (auto& f : ctx.mpd_formats(*mpd_url, video_id, o))
            formats.as_array().push_back(f);
    }
    for (const char* key : {"low", "medium", "high"}) {
        auto video_url =
            trav_url(jget(public_video, std::string(key) + "QualityVideoUrl"));
        if (!video_url) continue;
        Value fmt = Value::object({});
        fmt.set("url", Value(*video_url));
        fmt.set("format_id", Value(std::string("video-http-") + key));
        fmt.set("acodec", Value("none"));
        for (const auto& [k, v] : parse_resolution(*video_url))
            fmt.set(k, Value(static_cast<double>(v)));
        formats.as_array().push_back(fmt);
    }
    if (auto audio_url = trav_url(jget(public_video, "audioUrl"))) {
        Value fmt = Value::object({});
        fmt.set("url", Value(*audio_url));
        fmt.set("format_id", Value("audio-http"));
        fmt.set("vcodec", Value("none"));
        formats.as_array().push_back(fmt);
    }

    std::vector<Value> captions;
    const Value* caps = jget(public_video, "captions");
    if (caps && caps->is_array()) {
        for (const auto& cap : caps->as_array()) {
            auto cap_url = trav_url(jget(cap, "url"));
            if (!cap_url) continue;
            Value sub = Value::object({});
            if (auto lang = jstr(cap, "language")) sub.set("tag", Value(*lang));
            sub.set("url", Value(*cap_url));
            captions.push_back(sub);
        }
    }

    Value info = Value::object({});
    info.set("id", Value(*entry_id));
    info.set("formats", formats);
    info.set("subtitles", sub_to_dict(captions));
    info.set("title", str_or_null(og_search_title(*webpage, nonfatal_opts(ctx))));
    info.set("description",
             str_or_null(og_search_description(*webpage, nonfatal_opts(ctx))));
    if (auto ts = trav_iso8601(jget(*video_info, "createTime")))
        info.set("timestamp", ll_or_null(ts));
    // Python traverse: thumbnailOtherSizes is a list of URL strings;
    // entries failing url_or_none are dropped, and the key is omitted
    // when the list is missing/empty after filtering.
    Value thumbnails = Value::array({});
    const Value* sizes = jget(public_video, "thumbnailOtherSizes");
    if (sizes && sizes->is_array()) {
        for (const auto& s : sizes->as_array()) {
            if (auto u = trav_url(&s)) {
                Value t = Value::object({});
                t.set("url", Value(*u));
                thumbnails.as_array().push_back(t);
            }
        }
    }
    if (!thumbnails.as_array().empty()) info.set("thumbnails", thumbnails);
    return info;
IE_END

IE_CLASS(MicrosoftLearnSessionIE, "MicrosoftLearnSession",
         R"RE(https?://learn\.microsoft\.com/(?:[\w-]+/)?events/[\w-]+/(?P<id>[^?#/]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value extra = Value::object({});
    extra.set("title",
              str_or_null(og_search_title(*webpage, nonfatal_opts(ctx))));
    extra.set("description",
              str_or_null(og_search_description(*webpage, nonfatal_opts(ctx))));
    auto start_date = html_search_meta({"startDate"}, *webpage,
                                       std::string("startDate"),
                                       nonfatal_opts(ctx));
    extra.set("timestamp",
              ll_or_null(start_date ? parse_iso8601(*start_date) : std::nullopt));
    SearchOpts fatal_opts;
    fatal_opts.warn = ctx.warn;
    auto video_url = html_search_meta({"externalVideoUrl"}, *webpage,
                                      std::string("videoUrl"), fatal_opts);
    if (!video_url) throw RegexNotFoundError("Unable to extract videoUrl");
    return url_result(*video_url, std::string("MicrosoftMedius"), std::nullopt,
                      std::nullopt, true, extra);
IE_END

// Python _VALID_URL is a list of two patterns; combined into one
// alternation here (the 'sessions' playlist id lands in id2).
IE_CLASS(MicrosoftBuildIE, "MicrosoftBuild",
         R"RE(https?://build\.microsoft\.com/[\w-]+/(?:sessions/(?P<id>[\da-f-]+)|(?P<id2>sessions)/?(?:[?#]|$)))RE")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups.count("id") && !groups.at("id").empty()
                               ? groups.at("id")
                               : groups.at("id2");
    auto sessions = ctx.json(
        "https://api-v2.build.microsoft.com/api/session/all/en-US", video_id);
    if (!sessions) throw ExtractorError("Unable to download video info");
    Value entries = Value::array({});
    if (sessions->is_array()) {
        for (const auto& video_info : sessions->as_array()) {
            auto on_demand = jstr(video_info, "onDemand");
            if (!on_demand) continue;
            Value extra = Value::object({});
            if (auto id = jstr_or_num(video_info, "sessionId"))
                extra.set("id", Value(*id));
            if (auto title = jstr(video_info, "title"))
                extra.set("title", Value(*title));
            if (auto desc = jstr(video_info, "description"))
                extra.set("description", Value(*desc));
            if (auto ts = trav_iso8601(jget(video_info, "startDateTime")))
                extra.set("timestamp", ll_or_null(ts));
            entries.as_array().push_back(url_result(
                *on_demand, std::string("MicrosoftMedius"), std::nullopt,
                std::nullopt, true, extra));
        }
    }
    if (video_id == "sessions") return playlist_result(entries, video_id);
    for (const auto& entry : entries.as_array()) {
        if (jstr(entry, "id").value_or("") == video_id) return entry;
    }
    // Python traverse_obj(..., get_all=False) returns None here.
    return Value();
IE_END

// =====================================================================
// nba.py (+ the TurnerBaseIE._extract_cvp_info subset it needs;
// turner.py itself is not ported as a group)
// =====================================================================

// TurnerBaseIE._extract_cvp_info with NBA's path_data
// ({default: http://nba.cdn.turner.com/nba/big,
//   m3u8: http://nbavod-f.akamaihd.net}) and no AdobePass data.
// Deviations: the Akamai SPE tokenizer (_add_akamai_spe_token) is not
// ported; '/secure/' files are skipped, exactly as Python does when
// path_data has no 'secure' entry (NBA never provides one).
// '/mp4:protected/' files are skipped, as in Python.
Value extract_nba_cvp_info(ExtractContext& ctx, const std::string& path,
                           const std::string& video_id_in, bool fatal) {
    std::string data_src = "http://secure.nba.com/" + path;
    auto xml_text = ctx.webpage(data_src, video_id_in, fatal);
    if (!xml_text) return Value::object({});
    auto doc = parse_xml(trim_ws(fix_xml_ampersands(*xml_text)));
    if (!doc) {
        if (fatal) throw ExtractorError("Unable to parse XML");
        return Value::object({});
    }
    auto video_id = doc->attr("id");
    if (!video_id) throw ExtractorError("Unable to extract video id");
    auto title = doc->xpath_text({"headline"});
    if (!title) throw RegexNotFoundError("Unable to extract headline");
    std::string content_id = doc->xpath_text({"contentId"}).value_or(*video_id);
    (void)content_id;

    std::vector<std::string> urls;
    Value formats = Value::array({});
    Value thumbnails = Value::array({});
    Value subtitles = Value::object({});
    auto add_sub = [&subtitles](const std::string& lang, const Value& sub) {
        Value* arr = subtitles.find(lang);
        if (!arr) {
            subtitles.set(lang, Value::array({}));
            arr = subtitles.find(lang);
        }
        arr->as_array().push_back(sub);
    };

    for (const XmlNode* video_file : doc->findall_path(".//file")) {
        auto raw_url = url_or_none(trim_ws(video_file->text));
        if (!raw_url) continue;
        std::string video_url = *raw_url;
        std::string ext = determine_ext(video_url).value_or("unknown_video");
        if (starts_with(video_url, "/mp4:protected/")) {
            continue;
        } else if (starts_with(video_url, "/secure/")) {
            continue;  // no 'secure' path_data for NBA (see above)
        } else if (!starts_with(video_url, "http://") &&
                   !starts_with(video_url, "https://")) {
            std::string media_src = ext == "m3u8"
                                        ? "http://nbavod-f.akamaihd.net"
                                        : "http://nba.cdn.turner.com/nba/big";
            video_url = media_src + video_url;
        }
        if (std::find(urls.begin(), urls.end(), video_url) != urls.end())
            continue;
        urls.push_back(video_url);
        auto format_id = video_file->attr("bitrate");
        if (ext == "scc" || ext == "srt" || ext == "vtt") {
            Value sub = Value::object({});
            sub.set("ext", Value(ext));
            sub.set("url", Value(video_url));
            add_sub("en", sub);
        } else if (ext == "png") {
            Value t = Value::object({});
            t.set("id", str_or_null(format_id));
            t.set("url", Value(video_url));
            thumbnails.as_array().push_back(t);
        } else if (ext == "smil") {
            ManifestOpts o;
            o.fatal = false;
            for (auto& f : ctx.smil_formats(video_url, *video_id, o))
                formats.as_array().push_back(f);
        } else if (std::regex_search(
                       video_url,
                       std::regex(R"(https?://[^/]+\.akamaihd\.net/[iz]/)"))) {
            for (auto& f : ctx.akamai_formats(
                     video_url, *video_id,
                     {{"http", "pmd.cdn.turner.com"}}))
                formats.as_array().push_back(f);
        } else if (ext == "m3u8") {
            M3u8Opts o;
            o.ext = std::string("mp4");
            o.m3u8_id = format_id ? *format_id : std::string("hls");
            o.fatal = false;
            auto m3u8_formats = ctx.m3u8_formats(video_url, *video_id, o);
            if (contains(video_url, "/secure/") &&
                contains(video_url, "?hdnea=")) {
                for (auto& f : m3u8_formats) {
                    Value dl = Value::object({});
                    dl.set("ffmpeg_args",
                           Value::array({Value("-seekable"), Value("0")}));
                    f.set("downloader_options", dl);
                }
            }
            for (auto& f : m3u8_formats) formats.as_array().push_back(f);
        } else if (ext == "f4m") {
            ManifestOpts o;
            o.f4m_id = format_id ? *format_id : std::string("hds");
            o.fatal = false;
            std::string f4m_url = update_url_query(
                video_url, {{"hdcore", {"3.7.0"}}});
            for (auto& f : ctx.f4m_formats(f4m_url, *video_id, o))
                formats.as_array().push_back(f);
        } else {
            Value fmt = Value::object({});
            fmt.set("format_id", str_or_null(format_id));
            fmt.set("url", Value(video_url));
            fmt.set("ext", Value(ext));
            std::smatch m;
            if (std::regex_search(
                    video_url, m,
                    std::regex(R"(([0-9]+)x([0-9]+)(?:_([0-9]+))?)"))) {
                fmt.set("width", Value(std::stod(m[1].str())));
                fmt.set("height", Value(std::stod(m[2].str())));
                fmt.set("tbr", m[3].matched
                                   ? Value(std::stod(m[3].str()))
                                   : Value());
            } else if (format_id) {
                bool digits = !format_id->empty() &&
                              std::all_of(format_id->begin(), format_id->end(),
                                          [](unsigned char c) {
                                              return std::isdigit(c);
                                          });
                if (digits) {
                    fmt.set("tbr", Value(std::stod(*format_id)));
                } else if (std::regex_match(
                               *format_id, m,
                               std::regex(R"(ios_(audio|[0-9]+))"))) {
                    if (m[1].str() == "audio") {
                        fmt.set("vcodec", Value("none"));
                        fmt.set("ext", Value("m4a"));
                    } else {
                        fmt.set("tbr", Value(std::stod(m[1].str())));
                    }
                }
            }
            formats.as_array().push_back(fmt);
        }
    }

    for (const XmlNode* source : doc->findall_path("closedCaptions/source")) {
        for (const XmlNode* track : source->find_children("track")) {
            auto track_url = track->attr("url");
            std::optional<std::string> checked =
                track_url ? url_or_none(*track_url) : std::nullopt;
            if (!checked) continue;
            const std::string& turl = *checked;
            if (turl.size() >= 4 &&
                turl.compare(turl.size() - 4, 4, "/big") == 0)
                continue;
            std::string lang = track->attr("lang").value_or(
                track->attr("label").value_or("en"));
            auto src_format = source->attr("format").value_or("");
            std::optional<std::string> sub_ext;
            if (src_format == "scc") sub_ext = "scc";
            else if (src_format == "webvtt") sub_ext = "vtt";
            else if (src_format == "smptett") sub_ext = "tt";
            Value sub = Value::object({});
            sub.set("url", Value(turl));
            sub.set("ext", str_or_null(sub_ext));
            add_sub(lang, sub);
        }
    }

    for (const XmlNode* image : doc->findall_path("images/image")) {
        Value t = Value::object({});
        auto id = image->attr("cut");
        if (!id) id = image->attr("name");
        t.set("id", str_or_null(id));
        t.set("url", image->text.empty() ? Value() : Value(image->text));
        auto w = image->attr("width");
        t.set("width", w ? ll_or_null(int_or_none(Value(*w))) : Value());
        auto h = image->attr("height");
        t.set("height", h ? ll_or_null(int_or_none(Value(*h))) : Value());
        thumbnails.as_array().push_back(t);
    }

    Value info = Value::object({});
    info.set("id", Value(*video_id));
    info.set("title", Value(*title));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    info.set("thumbnails", thumbnails);
    info.set("thumbnail", str_or_null(doc->xpath_text({"poster"})));
    auto desc = doc->xpath_text({"description"});
    info.set("description",
             desc ? str_or_null(strip_or_none(Value(*desc))) : Value());
    auto length = doc->xpath_text({"length"});
    if (!length) length = doc->xpath_text({"trt"});
    info.set("duration",
             length ? num_or_null(parse_duration(*length)) : Value());
    std::optional<long long> timestamp;
    if (const XmlNode* dc = doc->find_child("dateCreated")) {
        if (auto uts = dc->attr("uts")) timestamp = int_or_none(Value(*uts));
    }
    info.set("timestamp", ll_or_null(timestamp));
    std::optional<std::string> upload_date;
    if (const XmlNode* metas = doc->find_child("metas"))
        upload_date = metas->attr("version");
    info.set("upload_date", str_or_null(upload_date));
    info.set("series", str_or_null(doc->xpath_text({"showTitle"})));
    auto season = doc->xpath_text({"seasonNumber"});
    info.set("season_number",
             season ? ll_or_null(int_or_none(Value(*season))) : Value());
    auto episode = doc->xpath_text({"episodeNumber"});
    info.set("episode_number",
             episode ? ll_or_null(int_or_none(Value(*episode))) : Value());
    info.set("is_live",
             Value(doc->xpath_text({"isLive"}).value_or("") == "true"));
    return info;
}

// NBAWatchBaseIE._extract_video.
Value nba_watch_extract_video(ExtractContext& ctx,
                              const std::string& filter_key,
                              const std::string& filter_value) {
    auto search = ctx.json(
        "https://neulionscnbav2-a.akamaihd.net/solr/nbad_program/usersearch",
        filter_value, true, std::nullopt,
        {{"fl", "description,image,name,pid,releaseDate,runtime,tags,seoName"},
         {"q", filter_key + ":" + filter_value},
         {"wt", "json"}});
    if (!search) throw ExtractorError("Unable to download video info");
    const Value* response = jget(*search, "response");
    const Value* docs = response ? jget(*response, "docs") : nullptr;
    if (!docs || !docs->is_array() || docs->as_array().empty())
        throw ExtractorError("Unable to extract video info");
    const Value& video = docs->as_array()[0];
    std::string video_id = jstr_or_num(video, "pid").value_or("");
    std::string title = jstr(video, "name").value_or("");

    Value formats = Value::array({});
    auto publish = ctx.json(
        "https://watch.nba.com/service/publishpoint", video_id, false,
        std::nullopt,
        {{"type", "video"}, {"format", "json"}, {"id", video_id}},
        {{"User-Agent",
          "Mozilla/5.0 (iPhone; CPU iPhone OS 11_0_1 like Mac OS X) "
          "AppleWebKit/604.1.38 (KHTML, like Gecko) Version/11.0 "
          "Mobile/15A402 Safari/604.1"}});
    std::optional<std::string> m3u8_url;
    if (publish) m3u8_url = jstr(*publish, "path");
    if (m3u8_url && !m3u8_url->empty()) {
        // Python: re.sub(r'_(?:pc|iphone)\.', '.', m3u8_url)
        std::string cleaned = replace_all(*m3u8_url, "_pc.", ".");
        cleaned = replace_all(cleaned, "_iphone.", ".");
        M3u8Opts o;
        o.ext = std::string("mp4");
        o.entry_protocol = "m3u8_native";
        o.m3u8_id = std::string("hls");
        o.fatal = false;
        auto m3u8_formats = ctx.m3u8_formats(cleaned, video_id, o);
        for (auto& f : m3u8_formats) formats.as_array().push_back(f);
        for (const auto& f : m3u8_formats) {
            Value http_f = f.deep_copy();
            http_f.set("format_id",
                       Value(replace_all(jstr(f, "format_id").value_or(""),
                                         "hls-", "http-")));
            http_f.set("protocol", Value("http"));
            http_f.set("url", Value(replace_all(jstr(f, "url").value_or(""),
                                                ".m3u8", "")));
            formats.as_array().push_back(http_f);
        }
    }

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", Value(title));
    auto image = jstr(video, "image");
    info.set("thumbnail",
             image ? str_or_null(urljoin(
                         "https://nbadsdmt.akamaized.net/media/nba/nba/thumbs/",
                         *image))
                   : Value());
    info.set("description", str_or_null(jstr(video, "description")));
    info.set("duration", ll_or_null(trav_int(jget(video, "runtime"))));
    info.set("timestamp", ll_or_null(trav_iso8601(jget(video, "releaseDate"))));
    const Value* tags = jget(video, "tags");
    info.set("tags", tags ? *tags : Value());

    auto seo_name = jstr(video, "seoName");
    if (seo_name &&
        std::regex_search(*seo_name, std::regex(R"(\d{4}/\d{2}/\d{2}/)"))) {
        std::string base_path;
        if (starts_with(*seo_name, "teams/")) {
            size_t slash = seo_name->find('/', 6);
            base_path += seo_name->substr(6, slash - 6) + "/";
        }
        base_path += "video/";
        Value cvp_info =
            extract_nba_cvp_info(ctx, base_path + *seo_name + ".xml", video_id,
                                 false);
        if (cvp_info.is_object() && !cvp_info.as_object().empty()) {
            const Value* cvp_formats = jget(cvp_info, "formats");
            if (cvp_formats && cvp_formats->is_array())
                for (const auto& f : cvp_formats->as_array())
                    formats.as_array().push_back(f);
            info = merge_dicts({info, cvp_info});
        }
    }
    info.set("formats", formats);
    return info;
}

IE_CLASS_NW(NBAWatchEmbedIE, "NBAWatchEmbed",
            R"RE(https?://(?:(?:www\.)?nba\.com(?:/watch)?|watch\.nba\.com)/embed\?.*?\bid=(?P<id>\d+))RE")
    return nba_watch_extract_video(ctx, "pid", match_id(url).value_or(""));
IE_END

// Python's id pattern uses a lookahead for /index.html, which PyRegex
// cannot express; the id is captured whole and the suffix stripped in
// real_extract (match_id therefore differs for those URLs).
IE_CLASS_NW(NBAWatchIE, "NBAWatch",
            R"RE(https?://(?:(?:www\.)?nba\.com(?:/watch)?|watch\.nba\.com)/(?:nba/)?video/(?P<id>(?:[^/]+/)*[^/?#&]+))RE")
    std::string display_id = match_id(url).value_or("");
    const std::string suffix = "/index.html";
    if (display_id.size() > suffix.size() &&
        display_id.compare(display_id.size() - suffix.size(), suffix.size(),
                           suffix) == 0)
        display_id = display_id.substr(0, display_id.size() - suffix.size());
    auto qs = parse_qs(url);
    const std::vector<std::string>* collection = qs.get("collection");
    std::optional<std::string> collection_id;
    if (collection && !collection->empty()) collection_id = collection->front();
    if (yes_playlist(ctx.params, collection_id, display_id, Value(), "playlist",
                     "video", ctx.screen)) {
        return url_result(
            "https://www.nba.com/watch/list/collection/" + *collection_id,
            std::string("NBAWatchCollection"), collection_id);
    }
    return nba_watch_extract_video(ctx, "seoName", display_id);
IE_END

IE_CLASS_NW(NBAWatchCollectionIE, "NBAWatchCollection",
            R"RE(https?://(?:(?:www\.)?nba\.com(?:/watch)?|watch\.nba\.com)/list/collection/(?P<id>[^/?#&]+))RE")
    std::string collection_id = match_id(url).value_or("");
    // Python OnDemandPagedList(page_size=100), materialized eagerly.
    Value entries = Value::array({});
    for (int page = 0;; ++page) {
        auto data = ctx.json(
            "https://content-api-prod.nba.com/public/1/endeavor/video-list/"
            "collection/" +
                collection_id,
            collection_id, true,
            std::string("Downloading page ") + std::to_string(page + 1) +
                " JSON metadata",
            {{"count", "100"}, {"page", std::to_string(page + 1)}});
        if (!data) throw ExtractorError("Unable to download collection");
        const Value* results = jget(*data, "results");
        const Value* videos = results ? jget(*results, "videos") : nullptr;
        size_t yielded = 0;
        if (videos && videos->is_array()) {
            for (const auto& video : videos->as_array()) {
                const Value* program = jget(video, "program");
                Value empty_obj = Value::object({});
                const Value& prog = program ? *program : empty_obj;
                auto seo_name = jstr(prog, "seoName");
                if (!seo_name) seo_name = jstr(prog, "slug");
                if (!seo_name || seo_name->empty()) continue;
                Value entry = Value::object({});
                entry.set("_type", Value("url"));
                const Value* pid = jget(prog, "id");
                entry.set("id", pid ? *pid : Value());
                auto title = jstr(prog, "title");
                if (!title) title = jstr(video, "title");
                entry.set("title", str_or_null(title));
                entry.set("url",
                          Value("https://www.nba.com/watch/video/" + *seo_name));
                entry.set("thumbnail", str_or_null(jstr(video, "image")));
                auto desc = jstr(prog, "description");
                if (!desc) desc = jstr(video, "description");
                entry.set("description", str_or_null(desc));
                const Value* runtime = jget(prog, "runtimeHours");
                entry.set("duration",
                          runtime ? num_or_null(parse_duration(*runtime))
                                  : Value());
                entry.set("timestamp",
                          ll_or_null(trav_iso8601(jget(video, "releaseDate"))));
                entries.as_array().push_back(entry);
                ++yielded;
            }
        }
        if (yielded < 100) break;
    }
    return playlist_result(entries, collection_id);
IE_END

const char* kNbaTeamPattern =
    R"RE(https?://(?:www\.)?nba\.com/(?P<team>blazers|bucks|bulls|cavaliers|celtics|clippers|grizzlies|hawks|heat|hornets|jazz|kings|knicks|lakers|magic|mavericks|nets|nuggets|pacers|pelicans|pistons|raptors|rockets|sixers|spurs|suns|thunder|timberwolves|warriors|wizards)(?:/play#)?/)RE";

Value nba_embed_url_result(const std::string& team,
                           const std::string& content_id) {
    return url_result(
        update_url_query(
            "https://secure.nba.com/assets/amp/include/video/iframe.html",
            {{"contentId", {content_id}}, {"team", {team}}}),
        std::string("NBAEmbed"));
}

// NBABaseIE._call_api. Deviation: the accessToken header value is a
// hardcoded secret in nba.py and is not transcribed; a placeholder is
// sent, so this fails against the real API until filled in.
Value nba_call_api(ExtractContext& ctx, const std::string& team,
                   const std::string& content_id,
                   const std::map<std::string, std::string>& query,
                   const std::string& resource) {
    auto data = ctx.json("https://api.nba.net/2/" + team +
                             "/video,imported_video,wsc/",
                         content_id, true,
                         "Download " + resource + " JSON metadata", query,
                         {{"accessToken", "internal|PLACEHOLDER"}});
    if (!data) throw ExtractorError("Unable to download API data");
    const Value* response = jget(*data, "response");
    const Value* result = response ? jget(*response, "result") : nullptr;
    if (!result) throw ExtractorError("Unable to extract API result");
    return *result;
}

// NBABaseIE._extract_video.
Value nba_team_extract_video(ExtractContext& ctx, const Value& video,
                             const std::string& team_in, bool extract_all) {
    std::string video_id = jstr_or_num(video, "nid").value_or("");
    std::string team = jstr(video, "brand").value_or(team_in);
    Value info = Value::object({});
    info.set("id", Value(video_id));
    auto title = jstr(video, "title");
    if (!title) title = jstr(video, "headline");
    if (!title) title = jstr(video, "shortHeadline");
    info.set("title", str_or_null(title));
    info.set("description", str_or_null(jstr(video, "description")));
    info.set("timestamp", ll_or_null(trav_iso8601(jget(video, "published"))));

    Value subtitles = Value::object({});
    const Value* captions = jget(video, "videoCaptions");
    const Value* sidecars = captions ? jget(*captions, "sidecars") : nullptr;
    if (sidecars && sidecars->is_object()) {
        Value en = Value::array({});
        for (const auto& [lang, caption_url] : sidecars->as_object()) {
            (void)lang;
            Value sub = Value::object({});
            sub.set("url", caption_url);
            en.as_array().push_back(sub);
        }
        if (!en.as_array().empty()) subtitles.set("en", en);
    }

    Value formats = Value::array({});
    if (auto mp4_url = jstr(video, "mp4")) {
        Value fmt = Value::object({});
        fmt.set("url", Value(*mp4_url));
        formats.as_array().push_back(fmt);
    }

    if (extract_all) {
        auto source_url = jstr(video, "videoSource");
        if (source_url && !starts_with(*source_url, "s3://") &&
            is_valid_url(ctx.fetch, *source_url, video_id, "source")) {
            Value fmt = Value::object({});
            fmt.set("format_id", Value("source"));
            fmt.set("url", Value(*source_url));
            fmt.set("quality", Value(1));
            formats.as_array().push_back(fmt);
        }
        if (auto m3u8_url = jstr(video, "m3u8")) {
            if (contains(*m3u8_url, ".akamaihd.net/i/")) {
                for (auto& f : ctx.akamai_formats(
                         *m3u8_url, video_id,
                         {{"http", "pmd.cdn.turner.com"}}))
                    formats.as_array().push_back(f);
            } else {
                M3u8Opts o;
                o.ext = std::string("mp4");
                o.entry_protocol = "m3u8_native";
                o.m3u8_id = std::string("hls");
                o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*m3u8_url, video_id, o))
                    formats.as_array().push_back(f);
            }
        }
        auto content_xml = jstr(video, "contentXml");
        if (!team.empty() && content_xml) {
            Value cvp_info = extract_nba_cvp_info(
                ctx, team + *content_xml, video_id, false);
            if (cvp_info.is_object() && !cvp_info.as_object().empty()) {
                const Value* cvp_formats = jget(cvp_info, "formats");
                if (cvp_formats && cvp_formats->is_array())
                    for (const auto& f : cvp_formats->as_array())
                        formats.as_array().push_back(f);
                const Value* cvp_subs = jget(cvp_info, "subtitles");
                subtitles = merge_subtitles(
                    {subtitles, cvp_subs ? *cvp_subs : Value::object({})});
                info = merge_dicts({info, cvp_info});
            }
        }
    } else {
        Value embed = nba_embed_url_result(
            team, jstr_or_num(video, "videoId").value_or(""));
        for (const auto& [k, v] : embed.as_object()) info.set(k, v);
    }
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    return info;
}

// NBABaseIE._real_extract shared head: resolve (team, display_id).
std::pair<std::string, std::string> nba_resolve_display_id(
    ExtractContext& ctx, const std::string& url,
    const std::map<std::string, std::string>& groups,
    const std::string& content_id_regex) {
    std::string team = groups.at("team");
    std::string display_id = groups.at("id");
    if (contains(url, "/play#/")) {
        display_id = url_unquote(display_id);
    } else {
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        display_id = rx_fatal(
            ctx, {content_id_regex + R"RE(\s*:\s*"([^"]+)")RE"}, *webpage,
            "video id");
    }
    return {team, display_id};
}

IE_CLASS_NW(NBAEmbedIE, "NBAEmbed",
            R"RE(https?://secure\.nba\.com/assets/amp/include/video/(?:topI|i)frame\.html\?.*?\bcontentId=(?P<id>[^?#&]+))RE")
    auto qs = parse_qs(url);
    const std::vector<std::string>* content = qs.get("contentId");
    std::string content_id =
        (content && !content->empty()) ? content->front() : "";
    const std::vector<std::string>* team_q = qs.get("team");
    std::optional<std::string> team;
    if (team_q && !team_q->empty() && !team_q->front().empty())
        team = team_q->front();
    if (!team) {
        return url_result("https://watch.nba.com/video/" + content_id,
                          std::string("NBAWatch"));
    }
    Value result = nba_call_api(ctx, *team, content_id,
                                {{"videoid", content_id}}, "video");
    if (!result.is_array() || result.as_array().empty())
        throw ExtractorError("Unable to extract video info");
    return nba_team_extract_video(ctx, result.as_array()[0], *team, true);
IE_END

// Python's (?!video/channel|series) lookahead cannot be expressed
// in PyRegex, so it is reproduced in suitable() below; NBAChannelIE
// is also registered first so channel/series URLs route there.
class NBAIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NBA"; }
    bool working() const override { return false; }
    std::string valid_url() const override {
        return std::string(kNbaTeamPattern) +
               R"RE(video/(?P<id>(?:[^/]+/)*[^/?#&]+))RE";
    }
    bool suitable(const std::string& url) const override {
        // The lookahead sits right before the literal 'video/', so
        // its 'series' alternative can never match there; it only
        // excludes ids starting with 'channel' (a prefix match, so
        // e.g. 'channelfoo' is excluded too, exactly as upstream).
        // match_valid_url, not match_id: match_id calls suitable().
        if (!InfoExtractor::suitable(url)) return false;
        auto named = match_valid_url(url).first;
        auto it = named.find("id");
        return it == named.end() || it->second.rfind("channel", 0) != 0;
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto [team, display_id] = nba_resolve_display_id(
            ctx, url, match_valid_url(url).first, "videoID");
        return nba_embed_url_result(team, display_id);
    }
};

class NBAChannelIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NBAChannel"; }
    bool working() const override { return false; }
    std::string valid_url() const override {
        return std::string(kNbaTeamPattern) +
               R"RE((?:video/channel|series)/(?P<id>[^/?#&]+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto [team, channel] = nba_resolve_display_id(
            ctx, url, match_valid_url(url).first, "videoSubCategory");
        // Python OnDemandPagedList(page_size=100), materialized eagerly.
        Value entries = Value::array({});
        for (int page = 0;; ++page) {
            Value results = nba_call_api(
                ctx, team, channel,
                {{"channels", channel},
                 {"count", "100"},
                 {"offset", std::to_string(page * 100)}},
                "page " + std::to_string(page + 1));
            size_t yielded = 0;
            if (results.is_array()) {
                for (const auto& video : results.as_array()) {
                    entries.as_array().push_back(
                        nba_team_extract_video(ctx, video, team, false));
                    ++yielded;
                }
            }
            if (yielded < 100) break;
        }
        return playlist_result(entries, std::nullopt, channel);
    }
};

// =====================================================================
// qqmusic.py
// =====================================================================
// Deviations: there is no cookie store in ExtractContext, so
// _get_cookie always misses: uin is 0 and is_logged_in is false
// (logged-in-only songs therefore raise the login-required error).
// _m_r_get_ruin's random guid is fixed to "0".
// geo_verification_headers() is not ported (no header state), as in
// earlier groups.

Value qq_make_fcu_req(ExtractContext& ctx, const Value& req_dict,
                      const std::string& mid,
                      const std::map<std::string, std::string>& headers = {}) {
    Value body = Value::object({});
    Value comm = Value::object({});
    comm.set("cv", Value(0));
    comm.set("ct", Value(24));
    comm.set("format", Value("json"));
    comm.set("uin", Value(0));
    body.set("comm", comm);
    if (req_dict.is_object())
        for (const auto& [k, v] : req_dict.as_object()) body.set(k, v);
    auto data = download_json(ctx.fetch,
                              "https://u.y.qq.com/cgi-bin/musicu.fcg", mid,
                              std::nullopt, true, body.dump(), headers, {},
                              nullptr, ctx.warn);
    if (!data) throw ExtractorError("Unable to download QQ Music data");
    return *data;
}

// QQMusicBaseIE._download_init_data (fatal=False path returns null).
Value qq_download_init_data(ExtractContext& ctx, const std::string& url,
                            const std::string& mid, bool fatal) {
    auto webpage = ctx.webpage(url, mid, fatal);
    if (!webpage) return Value();
    return search_json(R"RE(window\.__INITIAL_DATA__\s*=)RE", *webpage,
                       "init data", mid, "", R"RE({(?s:.+)})RE", fatal,
                       Value(),
                       [](const std::string& s) { return js_to_json(s); },
                       ctx.warn);
}

Value qq_req(const std::string& key, const std::string& module,
             const std::string& method, const Value& param) {
    Value inner = Value::object({});
    inner.set("module", Value(module));
    inner.set("method", Value(method));
    inner.set("param", param);
    Value req = Value::object({});
    req.set(key, inner);
    return req;
}

// QQPlaylistBaseIE._extract_entries.
Value qq_extract_entries(const std::vector<const Value*>& songs) {
    Value entries = Value::array({});
    for (const Value* song : songs) {
        auto song_mid = jstr(*song, "songmid");
        if (!song_mid || song_mid->empty()) continue;
        entries.as_array().push_back(url_result(
            "https://y.qq.com/n/ryqq/songDetail/" + *song_mid,
            std::string("QQMusic"), song_mid, jstr(*song, "songname")));
    }
    return entries;
}

IE_CLASS(QQMusicIE, "QQMusic",
         R"RE(https?://y\.qq\.com/n/ryqq/songDetail/(?P<id>[0-9A-Za-z]+))RE")
    std::string mid = match_id(url).value_or("");
    Value init_data = qq_download_init_data(ctx, url, mid, false);

    Value info_param = Value::object({});
    info_param.set("song_mid", Value(mid));
    info_param.set("song_type", Value(0));
    Value info_resp = qq_make_fcu_req(
        ctx,
        qq_req("info", "music.pf_song_detail_svr", "get_song_detail_yqq",
               info_param),
        mid);
    const Value* info_node = jget(info_resp, "info");
    const Value* info_data_node = info_node ? jget(*info_node, "data") : nullptr;
    const Value* track =
        info_data_node ? jget(*info_data_node, "track_info") : nullptr;
    if (!track) throw ExtractorError("Unable to extract track info");
    const Value& info_data = *track;
    const Value* file_node = jget(info_data, "file");
    std::string media_mid =
        file_node ? jstr(*file_node, "media_mid").value_or("") : "";

    struct FormatInfo {
        const char* name;
        const char* prefix;
        const char* ext;
        int preference;
        std::optional<int> abr;
    };
    static const FormatInfo kFormats[] = {
        {"flac", "F000", "flac", 60, std::nullopt},
        {"ape", "A000", "ape", 50, std::nullopt},
        {"320mp3", "M800", "mp3", 40, 320},
        {"128mp3", "M500", "mp3", 30, 128},
        {"96aac", "C400", "m4a", 20, 96},
        {"48aac", "C200", "m4a", 20, 48},
    };
    Value vkey_param = Value::object({});
    vkey_param.set("guid", Value("0"));  // Python: random (see header note)
    Value songmids = Value::array({});
    Value songtypes = Value::array({});
    Value filenames = Value::array({});
    for (const auto& f : kFormats) {
        songmids.as_array().push_back(Value(mid));
        songtypes.as_array().push_back(Value(0));
        filenames.as_array().push_back(
            Value(std::string(f.prefix) + media_mid + "." + f.ext));
    }
    vkey_param.set("songmid", songmids);
    vkey_param.set("songtype", songtypes);
    vkey_param.set("uin", Value("0"));
    vkey_param.set("loginflag", Value(1));
    vkey_param.set("platform", Value("20"));
    vkey_param.set("filename", filenames);
    Value lyric_param = Value::object({});
    lyric_param.set("songMID", Value(mid));
    Value req = qq_req("req_1", "vkey.GetVkeyServer", "CgiGetVkey", vkey_param);
    Value lyric_req =
        qq_req("req_2", "music.musichallSong.PlayLyricInfo",
               "GetPlayLyricInfo", lyric_param);
    for (const auto& [k, v] : lyric_req.as_object()) req.set(k, v);
    Value data = qq_make_fcu_req(ctx, req, mid);

    const Value* req1 = jget(data, "req_1");
    std::optional<long long> code =
        req1 ? trav_int(jget(*req1, "code")) : std::nullopt;
    if (!code || *code != 0) {
        throw ExtractorError(
            "Failed to download format info, error code " +
            (code && *code != 0 ? std::to_string(*code)
                                : std::string("unknown")));
    }
    Value formats = Value::array({});
    const Value* req1_data = req1 ? jget(*req1, "data") : nullptr;
    const Value* midurlinfo =
        req1_data ? jget(*req1_data, "midurlinfo") : nullptr;
    if (midurlinfo && midurlinfo->is_array()) {
        for (const auto& media_info : midurlinfo->as_array()) {
            if (jstr(media_info, "songmid").value_or("") != mid) continue;
            auto purl = jstr(media_info, "purl");
            if (!purl || purl->empty()) continue;
            auto filename = jstr(media_info, "filename").value_or("");
            std::string format_key = filename.substr(0, 4);
            const FormatInfo* format_info = nullptr;
            for (const auto& f : kFormats)
                if (format_key == f.prefix) format_info = &f;
            Value fmt = Value::object({});
            fmt.set("url",
                    str_or_null(urljoin("https://dl.stream.qqmusic.qq.com",
                                        *purl)));
            fmt.set("format",
                    format_info ? Value(format_info->name) : Value());
            fmt.set("format_id",
                    format_info ? Value(format_info->name) : Value());
            std::optional<long long> filesize;
            if (format_info && file_node)
                filesize = trav_int(
                    jget(*file_node, std::string("size_") + format_info->name));
            fmt.set("filesize", ll_or_null(filesize));
            fmt.set("quality",
                    format_info ? Value(format_info->preference) : Value());
            fmt.set("abr", (format_info && format_info->abr)
                               ? Value(*format_info->abr)
                               : Value());
            fmt.set("ext", format_info ? Value(format_info->ext) : Value());
            fmt.set("vcodec", Value("none"));
            formats.as_array().push_back(fmt);
        }
    }
    if (formats.as_array().empty()) {
        // Python raise_login_required() (never logged in here).
        throw ExtractorError(
            "This video is only available for registered users. Use "
            "--cookies-from-browser or --cookies for the authentication. "
            "See  https://github.com/yt-dlp/yt-dlp/wiki/FAQ#how-do-i-pass-"
            "cookies-to-yt-dlp  for how to manually pass cookies",
            true);
    }

    const Value* req2 = jget(data, "req_2");
    const Value* req2_code = req2 ? jget(*req2, "code") : nullptr;
    if (req2_code && req2_code->truthy() && ctx.warn) {
        ctx.warn("Failed to download lyric, error " + req2_code->dump());
    }
    std::optional<std::string> lrc_content;
    const Value* req2_data = req2 ? jget(*req2, "data") : nullptr;
    if (req2_data) {
        if (auto lyric_b64 = jstr(*req2_data, "lyric")) {
            try {
                lrc_content = base64_decode_str(*lyric_b64);
            } catch (...) {
                lrc_content = std::nullopt;
            }
        }
    }

    Value info = Value::object({});
    info.set("id", Value(mid));
    info.set("formats", formats);
    if (auto title = jstr(info_data, "title")) info.set("title", Value(*title));
    const Value* album = jget(info_data, "album");
    if (album) {
        if (auto album_title = jstr(*album, "title");
            album_title && !album_title->empty())
            info.set("album", Value(*album_title));
    }
    if (auto release = jstr(info_data, "time_public")) {
        std::string cleaned = replace_all(*release, "-", "");
        if (!cleaned.empty()) info.set("release_date", Value(cleaned));
    }
    Value creators = Value::array({});
    const Value* singers = jget(info_data, "singer");
    if (singers && singers->is_array()) {
        for (const auto& singer : singers->as_array())
            if (auto name = jstr(singer, "name"))
                creators.as_array().push_back(Value(*name));
    }
    if (!creators.as_array().empty()) info.set("creators", creators);
    if (auto alt = jstr(info_data, "subtitle"); alt && !alt->empty())
        info.set("alt_title", Value(*alt));
    if (auto duration = trav_int(jget(info_data, "interval")))
        info.set("duration", ll_or_null(duration));

    const Value* detail = jget(init_data, "detail");
    std::optional<std::string> description;
    if (detail) {
        if (auto thumb = trav_url(jget(*detail, "picurl")))
            info.set("thumbnail", Value(*thumb));
        const Value* detail_info = jget(*detail, "info");
        if (detail_info) {
            const Value* intro = jget(*detail_info, "intro");
            const Value* intro_content =
                intro ? jget(*intro, "content") : nullptr;
            if (intro_content && intro_content->is_array() &&
                !intro_content->as_array().empty())
                description = jstr(intro_content->as_array()[0], "value");
            Value genres = Value::array({});
            const Value* genre = jget(*detail_info, "genre");
            const Value* genre_content =
                genre ? jget(*genre, "content") : nullptr;
            if (genre_content && genre_content->is_array()) {
                for (const auto& g : genre_content->as_array())
                    if (auto v = jstr(g, "value"))
                        genres.as_array().push_back(Value(*v));
                info.set("genres", genres);
            }
        }
    }
    if (description) info.set("description", Value(*description));
    if (lrc_content && !lrc_content->empty()) {
        Value sub = Value::object({});
        sub.set("ext", Value("lrc"));
        sub.set("data", Value(*lrc_content));
        Value subtitles = Value::object({});
        subtitles.set("origin", Value::array({sub}));
        info.set("subtitles", subtitles);
        info.set("description",
                 Value(join_nonempty({description, lrc_content}, "\n")));
    }
    return info;
IE_END

IE_CLASS(QQMusicSingerIE, "QQMusicSinger",
         R"RE(https?://y\.qq\.com/n/ryqq/singer/(?P<id>[0-9A-Za-z]+))RE")
    std::string mid = match_id(url).value_or("");
    Value init_data = qq_download_init_data(ctx, url, mid, false);
    // Python OnDemandPagedList(page_size=50), materialized eagerly.
    Value entries = Value::array({});
    for (int page = 0;; ++page) {
        Value param = Value::object({});
        param.set("sort", Value(5));
        param.set("singermid", Value(mid));
        param.set("sin", Value(page * 50));
        param.set("num", Value(50));
        Value data = qq_make_fcu_req(
            ctx,
            qq_req("req_1", "music.web_singer_info_svr",
                   "get_singer_detail_info", param),
            mid);
        const Value* req1 = jget(data, "req_1");
        const Value* req1_data = req1 ? jget(*req1, "data") : nullptr;
        const Value* songlist =
            req1_data ? jget(*req1_data, "songlist") : nullptr;
        size_t yielded = 0;
        if (songlist && songlist->is_array()) {
            for (const auto& song : songlist->as_array()) {
                auto song_mid = jstr(song, "mid");
                if (!song_mid) continue;
                entries.as_array().push_back(url_result(
                    "https://y.qq.com/n/ryqq/songDetail/" + *song_mid,
                    std::string("QQMusic"), song_mid, jstr(song, "title")));
                ++yielded;
            }
        }
        if (yielded < 50) break;
    }
    const Value* singer_detail = jget(init_data, "singerDetail");
    std::optional<std::string> title, description, thumbnail;
    if (singer_detail) {
        const Value* basic = jget(*singer_detail, "basic_info");
        if (basic) title = jstr(*basic, "name");
        const Value* ex = jget(*singer_detail, "ex_info");
        if (ex) description = jstr(*ex, "desc");
        const Value* pic = jget(*singer_detail, "pic");
        if (pic) thumbnail = trav_url(jget(*pic, "pic"));
    }
    Value extra = Value::object({});
    if (thumbnail) extra.set("thumbnail", Value(*thumbnail));
    return playlist_result(entries, mid, title, description, false, extra);
IE_END

IE_CLASS(QQMusicAlbumIE, "QQMusicAlbum",
         R"RE(https?://y\.qq\.com/n/ryqq/albumDetail/(?P<id>[0-9A-Za-z]+))RE")
    std::string mid = match_id(url).value_or("");
    auto album_resp = ctx.json(
        "http://i.y.qq.com/v8/fcg-bin/fcg_v8_album_info_cp.fcg", mid, true,
        std::string("Download album page"),
        {{"albummid", mid}, {"format", "json"}});
    if (!album_resp) throw ExtractorError("Unable to download album");
    const Value* album_json = jget(*album_resp, "data");
    if (!album_json) throw ExtractorError("Unable to extract album data");
    std::vector<const Value*> songs;
    const Value* list = jget(*album_json, "list");
    if (list && list->is_array())
        for (const auto& song : list->as_array()) songs.push_back(&song);
    auto desc = jstr(*album_json, "desc");
    return playlist_result(qq_extract_entries(songs), mid,
                           jstr(*album_json, "name"),
                           desc ? std::optional<std::string>(trim_ws(*desc))
                                : std::nullopt);
IE_END

IE_CLASS(QQMusicToplistIE, "QQMusicToplist",
         R"RE(https?://y\.qq\.com/n/ryqq/toplist/(?P<id>[0-9]+))RE")
    std::string list_id = match_id(url).value_or("");
    auto toplist_json = ctx.json(
        "http://i.y.qq.com/v8/fcg-bin/fcg_v8_toplist_cp.fcg", list_id, true,
        std::string("Download toplist page"),
        {{"type", "toplist"}, {"topid", list_id}, {"format", "json"}});
    if (!toplist_json) throw ExtractorError("Unable to download toplist");
    std::vector<const Value*> songs;
    const Value* songlist = jget(*toplist_json, "songlist");
    if (songlist && songlist->is_array()) {
        for (const auto& item : songlist->as_array())
            if (const Value* song = jget(item, "data")) songs.push_back(song);
    }
    const Value* topinfo = jget(*toplist_json, "topinfo");
    std::optional<std::string> list_name =
        topinfo ? jstr(*topinfo, "ListName") : std::nullopt;
    std::string title = join_nonempty(
        {list_name, jstr(*toplist_json, "update_time")}, " ");
    return playlist_result(
        qq_extract_entries(songs), list_id,
        title.empty() ? std::nullopt : std::optional<std::string>(title),
        topinfo ? jstr(*topinfo, "info") : std::nullopt);
IE_END

IE_CLASS(QQMusicPlaylistIE, "QQMusicPlaylist",
         R"RE(https?://y\.qq\.com/n/ryqq/playlist/(?P<id>[0-9]+))RE")
    std::string list_id = match_id(url).value_or("");
    auto list_json = download_json(
        ctx.fetch,
        "http://i.y.qq.com/qzone-music/fcg-bin/fcg_ucc_getcdinfo_byids_cp.fcg",
        list_id, std::string("Download list page"), true, std::nullopt,
        {{"Referer", url}},
        {{"type", "1"},
         {"json", "1"},
         {"utf8", "1"},
         {"onlysong", "0"},
         {"disstid", list_id}},
        [](const std::string& s) { return strip_jsonp(s); }, ctx.warn);
    if (!list_json) throw ExtractorError("Unable to download playlist");
    const Value* cdlist = jget(*list_json, "cdlist");
    if (!cdlist || !cdlist->is_array() || cdlist->as_array().empty()) {
        std::string code_part = join_nonempty(
            {jstr_or_num(*list_json, "code"),
             jstr_or_num(*list_json, "subcode")},
            "-");
        throw ExtractorError(join_nonempty(
            {std::optional<std::string>("Unable to get playlist info"),
             code_part.empty() ? std::nullopt
                               : std::optional<std::string>(code_part),
             jstr(*list_json, "msg")},
            ": "));
    }
    const Value& cd = cdlist->as_array()[0];
    std::vector<const Value*> songs;
    const Value* songlist = jget(cd, "songlist");
    if (songlist && songlist->is_array())
        for (const auto& song : songlist->as_array()) songs.push_back(&song);
    std::optional<std::string> description;
    if (auto desc = jstr(cd, "desc")) description = clean_html(*desc);
    return playlist_result(qq_extract_entries(songs), list_id,
                           jstr(cd, "dissname"), description);
IE_END

IE_CLASS(QQMusicVideoIE, "QQMusicVideo",
         R"RE(https?://y\.qq\.com/n/ryqq/mv/(?P<id>[0-9A-Za-z]+))RE")
    std::string video_id = match_id(url).value_or("");
    Value mv_info_param = Value::object({});
    mv_info_param.set("vidlist", Value::array({Value(video_id)}));
    Value required = Value::array({});
    for (const char* field :
         {"vid", "type", "sid", "cover_pic", "duration", "singers",
          "video_pay", "hint", "code", "msg", "name", "desc", "playcnt",
          "pubdate", "play_forbid_reason"})
        required.as_array().push_back(Value(field));
    mv_info_param.set("required", required);
    Value mv_url_param = Value::object({});
    mv_url_param.set("vids", Value::array({Value(video_id)}));
    Value req = qq_req("mvInfo", "music.video.VideoData",
                       "get_video_info_batch", mv_info_param);
    Value url_req =
        qq_req("mvUrl", "music.stream.MvUrlProxy", "GetMvUrls", mv_url_param);
    for (const auto& [k, v] : url_req.as_object()) req.set(k, v);
    Value video_info = qq_make_fcu_req(ctx, req, video_id);

    const Value* mv_info = jget(video_info, "mvInfo");
    const Value* mv_info_data = mv_info ? jget(*mv_info, "data") : nullptr;
    const Value* mv = mv_info_data ? jget(*mv_info_data, video_id) : nullptr;
    Value empty_obj = Value::object({});
    const Value& mv_data = mv ? *mv : empty_obj;
    if (trav_int(jget(mv_data, "play_forbid_reason")).value_or(0) == 3) {
        throw GeoRestrictedError(
            "This video is not available from your location due to geo "
            "restriction");
    }

    Value formats = Value::array({});
    const Value* mv_url = jget(video_info, "mvUrl");
    const Value* mv_url_data = mv_url ? jget(*mv_url, "data") : nullptr;
    const Value* url_data =
        mv_url_data ? jget(*mv_url_data, video_id) : nullptr;
    const Value* mp4_list = url_data ? jget(*url_data, "mp4") : nullptr;
    if (mp4_list && mp4_list->is_array()) {
        for (const auto& item : mp4_list->as_array()) {
            const Value* freeflow = jget(item, "freeflow_url");
            if (!freeflow || !freeflow->truthy()) continue;
            std::optional<std::string> fmt_url;
            if (freeflow->is_array() && !freeflow->as_array().empty())
                fmt_url = trav_url(&freeflow->as_array()[0]);
            Value fmt = Value::object({});
            fmt.set("url", str_or_null(fmt_url));
            fmt.set("filesize", ll_or_null(trav_int(jget(item, "fileSize"))));
            const Value* file_type = jget(item, "newFileType");
            fmt.set("format_id",
                    file_type ? str_or_null(str_or_none(*file_type)) : Value());
            formats.as_array().push_back(fmt);
        }
    }

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", formats);
    if (auto title = jstr(mv_data, "name")) info.set("title", Value(*title));
    if (auto desc = jstr(mv_data, "desc"))
        info.set("description", Value(*desc));
    if (auto thumb = trav_url(jget(mv_data, "cover_pic")))
        info.set("thumbnail", Value(*thumb));
    if (auto ts = trav_int(jget(mv_data, "pubdate")))
        info.set("release_timestamp", ll_or_null(ts));
    if (auto duration = trav_int(jget(mv_data, "duration")))
        info.set("duration", ll_or_null(duration));
    Value creators = Value::array({});
    const Value* singers = jget(mv_data, "singers");
    if (singers && singers->is_array()) {
        for (const auto& singer : singers->as_array())
            if (auto name = jstr(singer, "name"))
                creators.as_array().push_back(Value(*name));
    }
    if (!creators.as_array().empty()) info.set("creators", creators);
    if (auto views = trav_int(jget(mv_data, "playcnt")))
        info.set("view_count", ll_or_null(views));
    return info;
IE_END

}  // namespace

void register_group41_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<MicrosoftEmbedIE>());
    out.push_back(std::make_shared<MicrosoftMediusIE>());
    out.push_back(std::make_shared<MicrosoftLearnPlaylistIE>());
    out.push_back(std::make_shared<MicrosoftLearnEpisodeIE>());
    out.push_back(std::make_shared<MicrosoftLearnSessionIE>());
    out.push_back(std::make_shared<MicrosoftBuildIE>());
    out.push_back(std::make_shared<NBAWatchEmbedIE>());
    out.push_back(std::make_shared<NBAWatchCollectionIE>());
    out.push_back(std::make_shared<NBAWatchIE>());
    out.push_back(std::make_shared<NBAEmbedIE>());
    // Channel before NBA (belt-and-braces; NBAIE::suitable now
    // reproduces the upstream negative lookahead, see NBAIE).
    out.push_back(std::make_shared<NBAChannelIE>());
    out.push_back(std::make_shared<NBAIE>());
    out.push_back(std::make_shared<QQMusicIE>());
    out.push_back(std::make_shared<QQMusicSingerIE>());
    out.push_back(std::make_shared<QQMusicAlbumIE>());
    out.push_back(std::make_shared<QQMusicToplistIE>());
    out.push_back(std::make_shared<QQMusicPlaylistIE>());
    out.push_back(std::make_shared<QQMusicVideoIE>());
}

}  // namespace ytdlp
