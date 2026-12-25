// Site extractors, group 59: orf.py / smotrim.py / wykop.py /
// frontendmasters.py. See extractors_final59.hpp for the list.
#include "extractors_final59.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <tuple>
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

namespace ytdlp {
namespace {

// ---- small helpers (same shapes as group55) ----

SearchOpts nonfatal_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    return o;
}
std::optional<std::string> rx_opt(ExtractContext& ctx,
                                  const std::vector<std::string>& pats,
                                  const std::string& text,
                                  const std::string& name) {
    auto v = ctx.search(pats, text, name, nonfatal_opts(ctx));
    if (v && v->is_string()) return v->as_string();
    auto g0 = search_regex_group(pats, text, name, 0, nonfatal_opts(ctx));
    if (!g0 || !g0->is_string()) return std::nullopt;
    return g0->as_string();
}
std::string rx_fatal(ExtractContext& ctx, const std::vector<std::string>& pats,
                     const std::string& text, const std::string& name) {
    auto v = rx_opt(ctx, pats, text, name);
    if (!v) throw RegexNotFoundError("Unable to extract " + name);
    return *v;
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
// Python str_or_none(x) or None, for ids that may be numbers.
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    auto s = str_or_none(*f);
    if (s && !s->empty()) return s;
    return std::nullopt;
}
bool truthy_field(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    return f && f->truthy();
}
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string lower_ascii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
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
// traverse_obj leaf accessors: nullopt means "key omitted".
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
void set_if(Value& info, const std::string& key,
            const std::optional<std::string>& v) {
    if (v) info.set(key, Value(*v));
}
void set_if_ll(Value& info, const std::string& key,
               const std::optional<long long>& v) {
    if (v) info.set(key, Value(static_cast<double>(*v)));
}
void set_if_num(Value& info, const std::string& key,
                const std::optional<double>& v) {
    if (v) info.set(key, Value(*v));
}
// Python clean_html(x) as a traverse leaf: omitted when it cleans to
// nothing (the `filter` step in the upstream traverse paths).
std::optional<std::string> trav_clean(const Value* v) {
    auto s = trav_str(v);
    if (!s) return std::nullopt;
    auto cleaned = clean_html(s);
    if (!cleaned || cleaned->empty()) return std::nullopt;
    return cleaned;
}
// Python make_archive_id: f'{ie_key.lower()} {video_id}'.
std::string make_archive_id(const std::string& ie, const std::string& id) {
    return lower_ascii(ie) + " " + id;
}
// POST JSON through the injected fetcher (Python _download_json(data=...);
// ExtractContext::json has no body parameter, so use the free function).
std::optional<Value> post_json(ExtractContext& ctx, const std::string& url,
                               const std::optional<std::string>& video_id,
                               const std::string& body, bool fatal = true,
                               const std::map<std::string, std::string>& headers = {}) {
    return download_json(ctx.fetch, url, video_id, std::nullopt, fatal, body,
                         headers, {}, nullptr, ctx.warn);
}
std::string base64_encode(const std::string& in) {
    static const char* kTable =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    size_t i = 0;
    while (i + 3 <= in.size()) {
        uint32_t n = (static_cast<uint8_t>(in[i]) << 16) |
                     (static_cast<uint8_t>(in[i + 1]) << 8) |
                     static_cast<uint8_t>(in[i + 2]);
        out += kTable[(n >> 18) & 63];
        out += kTable[(n >> 12) & 63];
        out += kTable[(n >> 6) & 63];
        out += kTable[n & 63];
        i += 3;
    }
    if (in.size() - i == 1) {
        uint32_t n = static_cast<uint8_t>(in[i]) << 16;
        out += kTable[(n >> 18) & 63];
        out += kTable[(n >> 12) & 63];
        out += "==";
    } else if (in.size() - i == 2) {
        uint32_t n = (static_cast<uint8_t>(in[i]) << 16) |
                     (static_cast<uint8_t>(in[i + 1]) << 8);
        out += kTable[(n >> 18) & 63];
        out += kTable[(n >> 12) & 63];
        out += kTable[(n >> 6) & 63];
        out += "=";
    }
    return out;
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {
#define IE_END } };

// =====================================================================
// orf.py
// =====================================================================

// ORFRadioIE.STATION_INFO: station -> (api_station, loop_station, old_ie).
struct OrfStation {
    const char* api;
    const char* loop;
    const char* old_ie;
};
const std::map<std::string, OrfStation>& orf_stations() {
    static const std::map<std::string, OrfStation> kStations = {
        {"fm4", {"fm4", "fm4", "orffm4"}},
        {"noe", {"noe", "oe2n", "orfnoe"}},
        {"wien", {"wie", "oe2w", "orfwie"}},
        {"burgenland", {"bgl", "oe2b", "orfbgl"}},
        {"ooe", {"ooe", "oe2o", "orfooe"}},
        {"steiermark", {"stm", "oe2st", "orfstm"}},
        {"kaernten", {"ktn", "oe2k", "orfktn"}},
        {"salzburg", {"sbg", "oe2s", "orfsbg"}},
        {"tirol", {"tir", "oe2t", "orftir"}},
        {"vorarlberg", {"vbg", "oe2v", "orfvbg"}},
        {"oe3", {"oe3", "oe3", "orfoe3"}},
        {"oe1", {"oe1", "oe1", "orfoe1"}},
    };
    return kStations;
}

// Python's (?x) verbose pattern, flattened (PyRegex has no (?x)).
IE_CLASS(ORFRadioIE, "ORFRadio",
         R"RE(https?://(?:(?P<station>fm4|noe|wien|burgenland|ooe|steiermark|kaernten|salzburg|tirol|vorarlberg|oe3|oe1)\.orf\.at/player|radiothek\.orf\.at/(?P<station2>fm4|noe|wien|burgenland|ooe|steiermark|kaernten|salzburg|tirol|vorarlberg|oe3|oe1))/(?P<date>[0-9]+)/(?P<show>\w+))RE")
    auto [named, groups] = match_valid_url(url);
    auto group = [&](const char* name) -> std::string {
        auto it = named.find(name);
        return it == named.end() ? "" : it->second;
    };
    std::string station = group("station");
    if (station.empty()) station = group("station2");
    std::string show_date = group("date");
    std::string show_id = group("show");
    const OrfStation& info_station = orf_stations().at(station);
    auto data_opt = ctx.json("http://audioapi.orf.at/" +
                                 std::string(info_station.api) +
                                 "/api/json/current/broadcast/" + show_id +
                                 "/" + show_date,
                             show_id);
    if (!data_opt) throw ExtractorError("Unable to download API data");
    const Value& data = *data_opt;

    Value entries = Value::array({});
    const Value* streams = jget(data, "streams");
    if (streams && streams->is_array()) {
        for (const Value& stream : streams->as_array()) {
            auto item_id = jstr(stream, "loopStreamId");
            if (!item_id || item_id->empty()) continue;
            std::string video_id = replace_all(*item_id, ".mp3", "");
            Value entry = Value::object({});
            entry.set("id", Value(video_id));
            entry.set("ext", Value("mp3"));
            entry.set("url", Value("https://loopstream01.apa.at/?channel=" +
                                   std::string(info_station.loop) +
                                   "&id=" + *item_id));
            entry.set("_old_archive_ids",
                      Value::array({Value(make_archive_id(
                          info_station.old_ie, video_id))}));
            entry.set("title", str_or_null(jstr(data, "title")));
            entry.set("description",
                      str_or_null(clean_html(jstr(data, "subtitle"))));
            // try_call(lambda: (end - start) / 1000): null on bad input.
            std::optional<double> duration;
            const Value* start = jget(stream, "start");
            const Value* end = jget(stream, "end");
            if (start && end && start->is_number() && end->is_number())
                duration = (end->as_number() - start->as_number()) / 1000;
            entry.set("duration", num_or_null(duration));
            entry.set("timestamp",
                      ll_or_null(start ? int_or_none(*start, 1000)
                                       : std::nullopt));
            entry.set("series", str_or_null(jstr(data, "programTitle")));
            entries.as_array().push_back(entry);
        }
    }
    return playlist_result(entries, show_id, jstr(data, "title"),
                           clean_html(jstr(data, "subtitle")));
IE_END

IE_CLASS(ORFPodcastIE, "ORFPodcast",
         R"RE(https?://sound\.orf\.at/podcast/(?P<station>bgl|fm4|ktn|noe|oe1|oe3|ooe|sbg|stm|tir|tv|vbg|wie)/(?P<show>[\w-]+)/(?P<id>[\w-]+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string station = named["station"];
    std::string show = named["show"];
    std::string show_id = named["id"];
    auto data_opt = ctx.json(
        "https://audioapi.orf.at/radiothek/api/2.0/podcast/" + station + "/" +
            show + "/" + show_id,
        show_id);
    if (!data_opt) throw ExtractorError("Unable to download API data");
    const Value* payload = jget(*data_opt, "payload");

    Value info = Value::object({});
    info.set("id", Value(show_id));
    info.set("ext", Value("mp3"));
    info.set("vcodec", Value("none"));
    if (payload) {
        const Value* enclosures = jget(*payload, "enclosures");
        const Value* enclosure0 =
            (enclosures && enclosures->is_array() &&
             !enclosures->as_array().empty())
                ? &enclosures->as_array()[0]
                : nullptr;
        if (enclosure0) {
            // traverse_obj overrides the literal ext when present.
            set_if(info, "url", trav_str(jget(*enclosure0, "url")));
            set_if(info, "ext", mimetype2ext(jstr(*enclosure0, "type")));
        }
        set_if(info, "title", trav_str(jget(*payload, "title")));
        set_if(info, "description",
               clean_html(jstr(*payload, "description")));
        const Value* duration = jget(*payload, "duration");
        set_if_num(info, "duration",
                   duration ? float_or_none(*duration, 1000) : std::nullopt);
        const Value* podcast = jget(*payload, "podcast");
        if (podcast) set_if(info, "series", trav_str(jget(*podcast, "title")));
    }
    return info;
IE_END

// Shared by ORFIPTVIE / ORFFM4StoryIE: bits.orf.at data + load balancer
// rendition redirect -> formats.
Value orf_bits_formats(ExtractContext& ctx, const std::string& video_id,
                       const std::string& source_key,
                       std::optional<double>& duration,
                       std::optional<std::string>& thumbnail) {
    auto data_opt = ctx.json(
        "http://bits.orf.at/filehandler/static-api/json/current/data.json?file=" +
            video_id,
        video_id);
    if (!data_opt || !data_opt->is_array() || data_opt->as_array().empty())
        throw ExtractorError("Unable to download video data");
    const Value& data = data_opt->as_array()[0];
    const Value* duration_v = jget(data, "duration");
    duration = duration_v ? float_or_none(*duration_v, 1000) : std::nullopt;

    const Value* sources = jget(data, "sources");
    const Value* video = sources ? jget(*sources, source_key) : nullptr;
    if (!video) throw ExtractorError("Unable to extract video source");
    std::string load_balancer_url = jstr(*video, "loadBalancerUrl").value_or("");
    thumbnail = jstr(*video, "preview");

    auto rendition_opt = download_json(
        ctx.fetch, load_balancer_url, video_id, std::nullopt, true,
        std::nullopt, {}, {},
        [](const std::string& s) { return strip_jsonp(s); }, ctx.warn);
    if (!rendition_opt) throw ExtractorError("Unable to download rendition");
    const Value* redirect = jget(*rendition_opt, "redirect");

    Value formats = Value::array({});
    if (redirect && redirect->is_object()) {
        for (const auto& [format_id, format_url_v] : redirect->as_object()) {
            if (!format_url_v.is_string()) continue;
            std::string format_url = format_url_v.as_string();
            if (format_id == "rtmp") {
                Value fmt = Value::object({});
                fmt.set("abr", ll_or_null(trav_int(jget(*video, "audioBitrate"))));
                fmt.set("vbr", ll_or_null(trav_int(jget(*video, "bitrate"))));
                fmt.set("fps", ll_or_null(trav_int(jget(*video, "videoFps"))));
                fmt.set("width", ll_or_null(trav_int(jget(*video, "videoWidth"))));
                fmt.set("height",
                        ll_or_null(trav_int(jget(*video, "videoHeight"))));
                fmt.set("url", Value(format_url));
                fmt.set("format_id", Value(format_id));
                formats.as_array().push_back(fmt);
            } else if (determine_ext(format_url).value_or("") == "f4m") {
                ManifestOpts o;
                o.f4m_id = format_id;
                for (auto& f : ctx.f4m_formats(format_url, video_id, o))
                    formats.as_array().push_back(f);
            } else if (determine_ext(format_url).value_or("") == "m3u8") {
                M3u8Opts o;
                o.ext = std::string("mp4");
                o.m3u8_id = format_id;
                for (auto& f : ctx.m3u8_formats(format_url, video_id, o))
                    formats.as_array().push_back(f);
            }
        }
    }
    return formats;
}

IE_CLASS(ORFIPTVIE, "ORFIPTV",
         R"RE(https?://iptv\.orf\.at/(?:#/)?stories/(?P<id>\d+))RE")
    std::string story_id = match_id(url).value_or("");
    auto webpage =
        ctx.webpage("http://iptv.orf.at/stories/" + story_id, story_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string video_id = rx_fatal(
        ctx, {R"RE(data-video(?:id)?="(\d+)")RE"}, *webpage, "video id");

    std::optional<double> duration;
    std::optional<std::string> thumbnail;
    Value formats =
        orf_bits_formats(ctx, video_id, "default", duration, thumbnail);

    auto og_title = og_search_title(*webpage, nonfatal_opts(ctx));
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", str_or_null(
                          og_title ? std::optional<std::string>(remove_end(
                                         *og_title, " - iptv.ORF.at"))
                                   : std::nullopt));
    info.set("description",
             str_or_null(og_search_description(*webpage, nonfatal_opts(ctx))));
    info.set("duration", num_or_null(duration));
    info.set("thumbnail", str_or_null(thumbnail));
    auto dc_date =
        html_search_meta({"dc.date"}, *webpage, std::string("upload date"),
                         nonfatal_opts(ctx));
    info.set("upload_date",
             str_or_null(dc_date ? unified_strdate(*dc_date) : std::nullopt));
    info.set("formats", formats);
    return info;
IE_END

IE_CLASS(ORFFM4StoryIE, "ORFFM4Story",
         R"RE(https?://fm4\.orf\.at/stories/(?P<id>\d+))RE")
    std::string story_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, story_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");

    std::vector<std::string> all_ids;
    for (const auto& match :
         findall_regex(R"RE(data-video(?:id)?="(\d+)")RE", *webpage)) {
        if (match.size() > 1) all_ids.push_back(match[1]);
    }
    all_ids = ordered_set(all_ids);

    Value entries = Value::array({});
    for (size_t idx = 0; idx < all_ids.size(); ++idx) {
        const std::string& video_id = all_ids[idx];
        std::optional<double> duration;
        std::optional<std::string> thumbnail;
        Value formats =
            orf_bits_formats(ctx, video_id, "q8c", duration, thumbnail);
        auto og_title = og_search_title(*webpage, nonfatal_opts(ctx));
        std::string title =
            og_title ? remove_end(*og_title, " - fm4.ORF.at") : "";
        if (idx >= 1) title += " (" + std::to_string(idx + 1) + ")";
        Value entry = Value::object({});
        entry.set("id", Value(video_id));
        entry.set("title", Value(title));
        entry.set("description", str_or_null(og_search_description(
                                     *webpage, nonfatal_opts(ctx))));
        entry.set("duration", num_or_null(duration));
        entry.set("thumbnail", str_or_null(thumbnail));
        auto dc_date = html_search_meta({"dc.date"}, *webpage,
                                        std::string("upload date"),
                                        nonfatal_opts(ctx));
        entry.set("upload_date", str_or_null(
                                     dc_date ? unified_strdate(*dc_date)
                                             : std::nullopt));
        entry.set("formats", formats);
        entries.as_array().push_back(entry);
    }
    return playlist_result(entries);
IE_END

// ORFONIE._parse_metadata (traverse_obj, get_all=False: the first
// present alternative wins; missing leaves are omitted).
Value orf_on_metadata(const Value& api_json) {
    Value info = Value::object({});
    const Value* id = jget(api_json, "id");
    if (id) {
        // ('id', {int}, {str_or_none})
        if (auto as_int = int_or_none(*id))
            set_if(info, "id", str_or_none(Value(static_cast<double>(*as_int))));
    }
    const Value* age = jget(api_json, "age_classification");
    if (age) {
        if (auto parsed = parse_age_limit(*age))
            info.set("age_limit", Value(static_cast<double>(*parsed)));
    }
    const Value* duration = jget(api_json, "exact_duration");
    set_if_num(info, "duration",
               duration ? float_or_none(*duration, 1000) : std::nullopt);
    // (('title', 'headline'), {str}): str() of the first present value.
    for (const char* key : {"title", "headline"}) {
        if (const Value* v = jget(api_json, key)) {
            if (auto s = str_or_none(*v)) {
                info.set("title", Value(*s));
                break;
            }
        }
    }
    for (const char* key : {"description", "teaser_text"}) {
        if (const Value* v = jget(api_json, key)) {
            if (auto s = str_or_none(*v)) {
                info.set("description", Value(*s));
                break;
            }
        }
    }
    if (const Value* v = jget(api_json, "video_type")) {
        if (auto s = str_or_none(*v)) info.set("media_type", Value(*s));
    }
    const Value* embedded = jget(api_json, "_embedded");
    const Value* image = embedded ? jget(*embedded, "image") : nullptr;
    const Value* public_urls = image ? jget(*image, "public_urls") : nullptr;
    const Value* teaser =
        public_urls ? jget(*public_urls, "highlight_teaser") : nullptr;
    if (teaser) set_if(info, "thumbnail", trav_url(jget(*teaser, "url")));
    for (const char* key : {"date", "episode_date"}) {
        if (auto s = jstr(api_json, key)) {
            if (auto ts = parse_iso8601(*s)) {
                info.set("timestamp", Value(static_cast<double>(*ts)));
                break;
            }
        }
    }
    if (auto s = jstr(api_json, "release_date")) {
        if (auto ts = parse_iso8601(*s))
            info.set("release_timestamp", Value(static_cast<double>(*ts)));
    }
    if (auto s = jstr(api_json, "updated_at")) {
        if (auto ts = parse_iso8601(*s))
            info.set("modified_timestamp", Value(static_cast<double>(*ts)));
    }
    return info;
}

// ORFONIE._extract_video_info.
Value orf_on_video_info(ExtractContext& ctx, const std::string& video_id,
                        const Value& api_json) {
    Value formats = Value::array({});
    Value subtitles = Value::object({});
    const Value* sources = jget(api_json, "sources");
    if (sources && sources->is_object()) {
        for (const auto& [manifest_type, manifest_list] :
             sources->as_object()) {
            if (manifest_type != "hls" && manifest_type != "dash") continue;
            if (!manifest_list.is_array()) continue;
            for (const Value& manifest : manifest_list.as_array()) {
                auto manifest_url = trav_url(jget(manifest, "src"));
                if (!manifest_url) continue;
                std::vector<Value> fmts;
                Value subs;
                if (manifest_type == "hls") {
                    M3u8Opts o;
                    o.fatal = false;
                    o.m3u8_id = std::string("hls");
                    std::tie(fmts, subs) = ctx.m3u8_formats_and_subtitles(
                        *manifest_url, video_id, o);
                } else {
                    ManifestOpts o;
                    o.fatal = false;
                    o.mpd_id = std::string("dash");
                    std::tie(fmts, subs) = ctx.mpd_formats_and_subtitles(
                        *manifest_url, video_id, o);
                }
                for (auto& f : fmts) formats.as_array().push_back(f);
                subtitles = merge_subtitles({subs}, subtitles);
            }
        }
    }
    const Value* embedded = jget(api_json, "_embedded");
    const Value* subtitle = embedded ? jget(*embedded, "subtitle") : nullptr;
    if (subtitle) {
        for (const char* key :
             {"xml_url", "sami_url", "stl_url", "ttml_url", "srt_url",
              "vtt_url"}) {
            if (auto sub_url = trav_url(jget(*subtitle, key))) {
                Value de = Value::object(
                    {{"de", Value::array({Value::object(
                                {{"url", Value(*sub_url)}})})}});
                subtitles = merge_subtitles({de}, subtitles);
            }
        }
    }

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    info.set("_old_archive_ids",
             Value::array({Value(make_archive_id("ORFTVthek", video_id))}));
    // **_parse_metadata overrides (including id).
    Value metadata = orf_on_metadata(api_json);
    for (const auto& [k, v] : metadata.as_object()) info.set(k, v);
    return info;
}

// The upstream encrypted-id prefix is a hardcoded key and is not
// transcribed; a placeholder prefix is base64-encoded instead, so the
// real API would reject the request (deviation, like other groups'
// placeholder credentials).
const char* kOrfOnIdPrefix = "PLACEHOLDER";

IE_CLASS(ORFONIE, "ORFON",
         R"RE(https?://on\.orf\.at/video/(?P<id>\d+)(?:/(?P<segment>\d+))?)RE")
    auto [named, groups] = match_valid_url(url);
    std::string video_id = named["id"];
    std::string segment_id;
    auto seg_it = named.find("segment");
    if (seg_it != named.end()) segment_id = seg_it->second;

    std::string encrypted_id =
        base64_encode(std::string(kOrfOnIdPrefix) + video_id);
    auto api_opt = ctx.json(
        "https://api-tvthek.orf.at/api/v4.3/public/episode/encrypted/" +
            encrypted_id,
        video_id);
    if (!api_opt) throw ExtractorError("Unable to download API data");
    const Value& api_json = *api_opt;

    if (truthy_field(api_json, "is_drm_protected")) {
        // report_drm -> raise_no_formats(expected=True). The
        // ignore_no_formats_error / wait_for_video params that would
        // downgrade this to a warning are not honoured (deviation).
        throw ExtractorError(video_id + ": This video is DRM protected", true);
    }

    // traverse_obj(..., ('_embedded', 'segments', lambda _, v: v['id'])):
    // segments whose id is truthy.
    std::vector<const Value*> segments;
    const Value* embedded = jget(api_json, "_embedded");
    const Value* segment_list = embedded ? jget(*embedded, "segments") : nullptr;
    if (segment_list && segment_list->is_array()) {
        for (const Value& segment : segment_list->as_array()) {
            const Value* id = jget(segment, "id");
            if (id && id->truthy()) segments.push_back(&segment);
        }
    }
    const Value* selected_segment = nullptr;
    if (!segment_id.empty()) {
        for (const Value* segment : segments) {
            if (jstr_or_num(*segment, "id").value_or("") == segment_id) {
                selected_segment = segment;
                break;
            }
        }
    }

    if (selected_segment &&
        !yes_playlist(ctx.params, video_id, segment_id, Value(),
                      "episode", "segment", ctx.screen)) {
        return orf_on_video_info(ctx, segment_id, *selected_segment);
    }

    bool has_sources = false;
    const Value* sources = jget(api_json, "sources");
    if (sources && sources->is_object()) {
        for (const auto& [type, list] : sources->as_object()) {
            if (!list.is_array()) continue;
            for (const Value& manifest : list.as_array()) {
                if (trav_url(jget(manifest, "src"))) has_sources = true;
            }
        }
    }
    bool prefer_segments =
        !configuration_arg(ctx.params, "prefer_segments_playlist", "ORFON")
             .empty();
    if (prefer_segments || !has_sources) {
        Value entries = Value::array({});
        for (const Value* segment : segments) {
            entries.as_array().push_back(orf_on_video_info(
                ctx, jstr_or_num(*segment, "id").value_or(""), *segment));
        }
        // playlist_result(entries, video_id, **_parse_metadata,
        // multi_video=True): metadata keys ride along as extra.
        return playlist_result(entries, video_id, std::nullopt, std::nullopt,
                               true, orf_on_metadata(api_json));
    }
    return orf_on_video_info(ctx, video_id, api_json);
IE_END

// =====================================================================
// smotrim.py
// =====================================================================

// Python's _json_ld / _search_json_ld, VideoObject/AudioObject subset
// (common.py), copied in the shape of group6's local port. Only fields
// that survive filter_dict (non-None) are set; thumbnails is always
// set (possibly []), like Python. Episode/Movie/Article branches are
// not ported (deviation): Smotrim pages carry VideoObject JSON-LD.
std::vector<Value> yield_json_ld(const std::string& html,
                                 const std::optional<std::string>& video_id) {
    std::vector<Value> out;
    try {
        std::regex re(
            R"RE(<script[^>]+type=(["'])application/ld\+json\1[^>]*>([\s\S]*?)</script>)RE");
        auto begin = std::sregex_iterator(html.begin(), html.end(), re);
        for (auto it = begin; it != std::sregex_iterator(); ++it) {
            auto parsed = parse_json_ie((*it)[2].str(), video_id, nullptr, false);
            if (!parsed) continue;
            if (parsed->is_array()) {
                for (const Value& e : parsed->as_array())
                    if (e.is_object()) out.push_back(e);
            } else if (parsed->is_object()) {
                out.push_back(*parsed);
            }
        }
    } catch (const std::regex_error&) {
    }
    return out;
}

bool json_ld_is_type(const Value& e, const std::vector<std::string>& types) {
    const Value* t = jget(e, "@type");
    if (!t) return false;
    if (t->is_string())
        return std::find(types.begin(), types.end(), t->as_string()) !=
               types.end();
    if (t->is_array()) {
        for (const Value& v : t->as_array()) {
            if (v.is_string() &&
                std::find(types.begin(), types.end(), v.as_string()) !=
                    types.end())
                return true;
        }
    }
    return false;
}

Value json_ld_video_object(const Value& e) {
    Value info = Value::object({});
    set_if(info, "url", trav_url(jget(e, "contentUrl")));
    set_if(info, "ext", mimetype2ext(jstr(e, "encodingFormat")));
    if (auto name = jstr(e, "name"))
        info.set("title", Value(unescape_html(*name)));
    if (auto desc = jstr(e, "description"))
        info.set("description", Value(unescape_html(*desc)));
    // thumbnails: traverse (('thumbnailUrl', ...), (None, ...), {'url': ...})
    // -- always present, [] when nothing usable.
    Value thumbs = Value::array({});
    for (const char* key : {"thumbnailUrl", "thumbnailURL", "thumbnail_url"}) {
        const Value* tv = jget(e, key);
        if (!tv || tv->is_null()) continue;
        std::vector<Value> items =
            tv->is_array() ? tv->as_array() : std::vector<Value>{*tv};
        for (const Value& item : items) {
            std::optional<std::string> u;
            if (item.is_string()) u = item.as_string();
            else if (item.is_object()) u = jstr(item, "url");
            if (!u) continue;
            std::string thumb_url =
                proto_relative_url(unescape_html(*u), "https:");
            if (auto ok = url_or_none(thumb_url))
                thumbs.as_array().push_back(
                    Value::object({{"url", Value(*ok)}}));
        }
        break;
    }
    info.set("thumbnails", thumbs);
    if (const Value* d = jget(e, "duration")) {
        if (auto dur = parse_duration(*d)) info.set("duration", Value(*dur));
    }
    if (auto up = jstr(e, "uploadDate")) {
        if (auto ts = unified_timestamp(*up))
            info.set("timestamp", Value(static_cast<double>(*ts)));
    }
    if (const Value* author = jget(e, "author")) {
        if (author->is_object()) set_if(info, "uploader", jstr(*author, "name"));
        else if (author->is_string()) info.set("uploader", *author);
    }
    if (const Value* by = jget(e, "byArtist"))
        set_if(info, "artist", trav_str(jget(*by, "name")));
    if (const Value* cs = jget(e, "contentSize")) {
        if (auto f = float_or_none(*cs)) {
            if (auto i = int_or_none(Value(*f)))
                info.set("filesize", Value(static_cast<double>(*i)));
        }
    }
    set_if_ll(info, "tbr", trav_int(jget(e, "bitrate")));
    set_if_ll(info, "width", trav_int(jget(e, "width")));
    set_if_ll(info, "height", trav_int(jget(e, "height")));
    set_if_ll(info, "view_count", trav_int(jget(e, "interactionCount")));
    if (auto kw = jstr(e, "keywords")) {
        // Python: keywords.split(',') verbatim (no trimming).
        Value tags = Value::array({});
        size_t start = 0;
        while (true) {
            size_t comma = kw->find(',', start);
            tags.as_array().push_back(Value(kw->substr(
                start, comma == std::string::npos ? std::string::npos
                                                  : comma - start)));
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        info.set("tags", tags);
    }
    if (json_ld_is_type(e, {"AudioObject"})) {
        info.set("vcodec", Value("none"));
        set_if_ll(info, "abr", trav_int(jget(e, "bitrate")));
    }
    // interactionStatistic -> {like,dislike,view,comment}_count.
    static const std::vector<std::pair<std::string, std::string>> kInteraction = {
        {"CommentAction", "comment"}, {"AgreeAction", "like"},
        {"DisagreeAction", "dislike"}, {"LikeAction", "like"},
        {"DislikeAction", "dislike"}, {"ListenAction", "view"},
        {"WatchAction", "view"}, {"ViewAction", "view"},
    };
    if (const Value* stats = jget(e, "interactionStatistic")) {
        std::vector<Value> list =
            stats->is_array() ? stats->as_array() : std::vector<Value>{*stats};
        for (const Value& s : list) {
            if (!json_ld_is_type(s, {"InteractionCounter"})) continue;
            std::optional<std::string> itype;
            if (const Value* it = jget(s, "interactionType")) {
                if (it->is_string()) itype = it->as_string();
                else if (it->is_object()) itype = jstr(*it, "@type");
            }
            if (!itype) continue;
            std::string last = itype->substr(itype->find_last_of('/') + 1);
            std::string kind;
            for (const auto& [k, v] : kInteraction)
                if (k == last) kind = v;
            if (kind.empty()) continue;
            std::string count_key = kind + "_count";
            if (info.contains(count_key)) continue;
            if (const Value* c = jget(s, "userInteractionCount")) {
                if (auto n = str_to_int(*c))
                    info.set(count_key, Value(static_cast<double>(*n)));
            }
        }
    }
    // hasPart Clip chapters.
    if (const Value* parts = jget(e, "hasPart")) {
        std::vector<Value> clips;
        std::vector<Value> arr =
            parts->is_array() ? parts->as_array() : std::vector<Value>{*parts};
        for (const Value& p : arr) {
            if (p.is_object() && json_ld_is_type(p, {"Clip"}))
                clips.push_back(p);
        }
        if (!clips.empty()) {
            Value chapters = Value::array({});
            std::optional<double> prev_end;
            bool broken = false;
            for (size_t i = 0; i < clips.size(); ++i) {
                const Value& c = clips[i];
                std::optional<double> start =
                    jget(c, "startOffset")
                        ? float_or_none(*jget(c, "startOffset"))
                        : std::nullopt;
                std::optional<double> end =
                    jget(c, "endOffset")
                        ? float_or_none(*jget(c, "endOffset"))
                        : std::nullopt;
                if (!end && i + 1 < clips.size() &&
                    jget(clips[i + 1], "startOffset"))
                    end = float_or_none(*jget(clips[i + 1], "startOffset"));
                if (!end && i + 1 == clips.size()) {
                    if (const Value* dur = info.find("duration"))
                        end = float_or_none(*dur);
                }
                if (!start) start = prev_end;
                if (!start || !end) {
                    broken = true;
                    break;
                }
                prev_end = end;
                chapters.as_array().push_back(Value::object({
                    {"title", str_or_null(jstr(c, "name"))},
                    {"start_time", Value(*start)},
                    {"end_time", Value(*end)},
                }));
            }
            if (!broken && !chapters.as_array().empty())
                info.set("chapters", chapters);
        }
    }
    return info;
}

// Python: _search_json_ld (fatal by default; @context required at the
// top level, @graph descended into only when it is the sole other key).
Value search_json_ld(const std::string& html,
                     const std::optional<std::string>& video_id) {
    auto items = yield_json_ld(html, video_id);
    for (const Value& e : items) {
        if (!jget(e, "@context")) continue;
        const Value* graph = jget(e, "@graph");
        if (graph && e.as_object().size() == 2) {
            if (graph->is_array()) {
                for (const Value& g : graph->as_array()) {
                    if (json_ld_is_type(g, {"VideoObject", "AudioObject"}))
                        return json_ld_video_object(g);
                }
            }
            continue;
        }
        if (json_ld_is_type(e, {"VideoObject", "AudioObject"}))
            return json_ld_video_object(e);
        if (const Value* video = jget(e, "video")) {
            if (video->is_object() && json_ld_is_type(*video, {"VideoObject"}))
                return json_ld_video_object(*video);
        }
    }
    throw RegexNotFoundError("Unable to extract JSON-LD");
}

// SmotrimBaseIE._extract_from_smotrim_api.
Value smotrim_extract(ExtractContext& ctx, const std::string& typ,
                      const std::string& item_id) {
    std::string path = "data" + replace_all(typ, "-", "") + "/" +
                       (typ == "live" ? "uid" : "id");
    auto data_opt = ctx.json("https://player.smotrim.ru/iframe/" + path + "/" +
                                 item_id + "/sid/smotrim",
                             item_id);
    if (!data_opt) throw ExtractorError("Unable to download API data");
    const Value& data = *data_opt;
    const Value* data_obj = jget(data, "data");
    const Value* playlist = data_obj ? jget(*data_obj, "playlist") : nullptr;
    const Value* medialist = playlist ? jget(*playlist, "medialist") : nullptr;
    const Value* media =
        (medialist && medialist->is_array() && !medialist->as_array().empty() &&
         medialist->as_array().back().is_object())
            ? &medialist->as_array().back()
            : nullptr;
    if (!media) throw ExtractorError("Unable to extract media data");

    if (truthy_field(*media, "locked")) {
        // raise_login_required(): login/cookie machinery is not ported,
        // so this always raises like Python without credentials.
        throw ExtractorError(
            "This video is only available for registered users. Use "
            "--cookies-from-browser or --cookies for the authentication. "
            "See  https://github.com/yt-dlp/yt-dlp/wiki/FAQ#how-do-i-pass-"
            "cookies-to-yt-dlp  for how to manually pass cookies",
            true);
    }
    if (auto error_msg = trav_clean(jget(*media, "errors"))) {
        throw GeoRestrictedError(*error_msg, {"RU"});
    }

    const Value* templ = data_obj ? jget(*data_obj, "template") : nullptr;
    auto webpage_url =
        templ ? trav_url(jget(*templ, "share_url")) : std::nullopt;
    if (!webpage_url) throw ExtractorError("Unable to extract webpage URL");
    auto webpage = ctx.webpage(*webpage_url, item_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");

    Value common = Value::object({});
    common.set("thumbnail",
               str_or_null(html_search_meta({"og:image", "twitter:image"},
                                            *webpage, std::nullopt,
                                            nonfatal_opts(ctx))));
    set_if(common, "id", jstr_or_num(*media, "id"));
    // (('episodeTitle', 'title'), {clean_html}, filter, any)
    auto title = trav_clean(jget(*media, "episodeTitle"));
    if (!title) title = trav_clean(jget(*media, "title"));
    set_if(common, "title", title);
    set_if(common, "channel_id", jstr_or_num(*media, "channelId"));
    set_if(common, "description", trav_clean(jget(*media, "anons")));
    set_if(common, "season", trav_clean(jget(*media, "season")));
    auto series = trav_clean(jget(*media, "brand_title"));
    if (!series) series = trav_clean(jget(*media, "brandTitle"));
    set_if(common, "series", series);
    set_if(common, "series_id", jstr_or_num(*media, "brand_id"));

    Value metadata = Value::object({});
    if (typ == "audio") {
        Value bookmark = search_json(
            R"RE(class="bookmark"[^>]+value\s*=\s*")RE", *webpage, "bookmark",
            item_id, "", R"({(?s:.+)})", false, Value::object({}),
            [](const std::string& s) { return unescape_html(s); }, ctx.warn);
        metadata.set("vcodec", Value("none"));
        for (const auto& [k, v] : common.as_object()) metadata.set(k, v);
        if (auto audio_url = jstr(*media, "audio_url")) {
            set_if(metadata, "ext",
                   determine_ext(*audio_url, std::string("mp3")));
            set_if(metadata, "url", url_or_none(*audio_url));
        }
        set_if_ll(metadata, "duration", trav_int(jget(*media, "duration")));
        if (bookmark.is_object()) {
            if (auto subtitle = jstr(bookmark, "subtitle"))
                metadata.set("title", str_or_null(clean_html(subtitle)));
            if (auto published = jstr(bookmark, "published")) {
                if (auto ts = parse_iso8601(*published))
                    metadata.set("timestamp",
                                 Value(static_cast<double>(*ts)));
            }
        }
    } else if (typ == "audio-live") {
        metadata.set("ext", Value("mp3"));
        const Value* source = jget(*media, "source");
        metadata.set("url", str_or_null(source ? trav_url(jget(*source, "auto"))
                                               : std::nullopt));
        metadata.set("vcodec", Value("none"));
        for (const auto& [k, v] : common.as_object()) metadata.set(k, v);
    } else {
        Value formats = Value::array({});
        Value subtitles = Value::object({});
        // traverse ('sources', 'm3u8', {dict.values}, ..., {url_or_none})
        std::vector<std::string> m3u8_urls;
        const Value* sources = jget(*media, "sources");
        const Value* m3u8 = sources ? jget(*sources, "m3u8") : nullptr;
        std::function<void(const Value&)> collect = [&](const Value& v) {
            if (v.is_string()) {
                if (auto u = url_or_none(v.as_string())) m3u8_urls.push_back(*u);
            } else if (v.is_array()) {
                for (const Value& item : v.as_array()) collect(item);
            } else if (v.is_object()) {
                for (const auto& [k, item] : v.as_object()) collect(item);
            }
        };
        if (m3u8 && m3u8->is_object()) {
            for (const auto& [k, v] : m3u8->as_object()) collect(v);
        }
        for (const std::string& m3u8_url : m3u8_urls) {
            M3u8Opts o;
            o.ext = std::string("mp4");
            o.m3u8_id = std::string("hls");
            o.fatal = false;
            auto [fmts, subs] =
                ctx.m3u8_formats_and_subtitles(m3u8_url, item_id, o);
            for (auto& f : fmts) formats.as_array().push_back(f);
            subtitles = merge_subtitles({subs}, subtitles);
        }
        metadata.set("formats", formats);
        metadata.set("subtitles", subtitles);
        Value json_ld = search_json_ld(*webpage, item_id);
        for (const auto& [k, v] : json_ld.as_object()) metadata.set(k, v);
        for (const auto& [k, v] : common.as_object()) metadata.set(k, v);
    }

    Value info = Value::object({});
    const Value* age = data_obj ? jget(*data_obj, "age_restrictions") : nullptr;
    info.set("age_limit", ll_or_null(age ? int_or_none(*age) : std::nullopt));
    info.set("is_live", Value(typ == "audio-live" || typ == "live"));
    // tags: find_elements(cls='tags-list__link') cleaned + filtered;
    // an empty result traverses to None.
    Value tags = Value::array({});
    for (const std::string& element :
         get_elements_by_class("tags-list__link", *webpage)) {
        if (auto cleaned = clean_html(element)) {
            if (!cleaned->empty()) tags.as_array().push_back(Value(*cleaned));
        }
    }
    info.set("tags", tags.as_array().empty() ? Value() : tags);
    info.set("webpage_url", Value(*webpage_url));
    for (const auto& [k, v] : metadata.as_object()) info.set(k, v);
    return info;
}

IE_CLASS(SmotrimIE, "Smotrim",
         R"RE((?:https?:)?//(?:(?:player|www)\.)?smotrim\.ru(?:/iframe)?/video(?:/id)?/(?P<id>\d+))RE")
    return smotrim_extract(ctx, "video", match_id(url).value_or(""));
IE_END

IE_CLASS(SmotrimAudioIE, "SmotrimAudio",
         R"RE(https?://(?:(?:player|www)\.)?smotrim\.ru(?:/iframe)?/audio(?:/id)?/(?P<id>\d+))RE")
    return smotrim_extract(ctx, "audio", match_id(url).value_or(""));
IE_END

// Python's (?x:...) verbose pattern, flattened (PyRegex has no (?x)).
IE_CLASS(SmotrimLiveIE, "SmotrimLive",
         R"RE((?:https?:)?//(?:(?:(?:test)?player|www)\.)?(?:smotrim\.ru|vgtrk\.com)(?:/iframe)?/(?P<type>channel|(?:audio-)?live)(?:/u?id)?/(?P<id>[\da-f-]+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string typ = named["type"];
    std::string display_id = named["id"];
    std::string current_url = url;

    bool numeric = !display_id.empty() &&
                   std::all_of(display_id.begin(), display_id.end(),
                               [](unsigned char c) { return std::isdigit(c); });
    if (typ == "live" && numeric) {
        // _request_webpage(url).url: follow the redirect target.
        auto response = request_webpage(ctx.fetch, current_url, display_id);
        if (!response) throw ExtractorError("Unable to download webpage");
        current_url = response->final_url;
        auto [named2, groups2] = match_valid_url(current_url);
        typ = named2["type"];
    }

    std::string video_id;
    if (typ == "channel") {
        auto webpage = ctx.webpage(current_url, display_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        // traverse any-of: main-player__frame src, else the
        // audio-play-button value (unquoted JSON) 'source'.
        std::optional<std::string> src_url;
        if (auto frame = get_element_html_by_class("main-player__frame",
                                                   *webpage)) {
            src_url = jstr(extract_attributes(*frame), "src");
        }
        if (!src_url) {
            if (auto button = get_element_html_by_class("audio-play-button",
                                                        *webpage)) {
                if (auto value = jstr(extract_attributes(*button), "value")) {
                    auto parsed = parse_json_ie(url_unquote(*value), display_id,
                                                nullptr, false);
                    if (parsed) src_url = jstr(*parsed, "source");
                }
            }
        }
        if (src_url) src_url = url_or_none(proto_relative_url(*src_url));
        if (!src_url)
            throw ExtractorError("Unable to extract src URL");
        auto [named2, groups2] = match_valid_url(*src_url);
        typ = named2["type"];
        video_id = named2["id"];
    } else {
        video_id = display_id;
    }

    Value info = Value::object({});
    info.set("display_id", Value(display_id));
    Value extracted = smotrim_extract(ctx, typ, video_id);
    for (const auto& [k, v] : extracted.as_object()) info.set(k, v);
    return info;
IE_END

IE_CLASS(SmotrimPlaylistIE, "SmotrimPlaylist",
         R"RE(https?://smotrim\.ru/(?P<type>brand|podcast)/(?P<id>\d+)/?(?P<season>[\w-]+)?)RE")
    auto [named, groups] = match_valid_url(url);
    std::string playlist_type = named["type"];
    std::string playlist_id = named["id"];
    std::string season;
    auto season_it = named.find("season");
    if (season_it != named.end()) season = season_it->second;
    std::string key = playlist_type == "podcast" ? "rubricId" : "brandId";
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto playlist_title = html_search_meta({"og:title", "twitter:title"},
                                           *webpage, std::nullopt,
                                           nonfatal_opts(ctx));

    if (!season.empty()) {
        // find_elements(tag='a', attr='href', value=r'/video/\d+',
        // regex=True) -> hrefs, urljoin'ed, deduped by
        // playlist_from_matches. The season kwarg rides along as extra.
        std::vector<std::string> matches;
        for (const auto& match : findall_regex(
                 R"RE(<a\b[^>]*\bhref=(["'])(.*?)\1)RE", *webpage)) {
            if (match.size() < 3) continue;
            const std::string& href = match[2];
            if (findall_regex(R"RE(/video/\d+)RE", href).empty()) continue;
            if (auto joined = urljoin("https://smotrim.ru", href))
                matches.push_back(*joined);
        }
        Value extra = Value::object({});
        auto season_name = clean_html(
            get_element_by_class("seasons__item--selected", *webpage));
        extra.set("season", str_or_null(season_name));
        return playlist_from_matches(matches, playlist_id, playlist_title,
                                     std::string("Smotrim"),
                                     Value::object({}), extra);
    }

    std::string endpoint = "audios";
    if (auto videos = clean_html(
            get_element_by_class("brand-main-item__videos", *webpage))) {
        if (!videos->empty()) endpoint = "videos";
    }

    // Python: OnDemandPagedList(_fetch_page, 15), lazy. The C++ port
    // fetches pages eagerly until a short page (deviation shared with
    // other groups); entries are the same url_results.
    const int kPageSize = 15;
    Value entries = Value::array({});
    for (int page = 1;; ++page) {
        auto items_opt = ctx.json(
            "https://smotrim.ru/api/" + endpoint, playlist_id, true,
            std::nullopt,
            {{key, playlist_id},
             {"limit", std::to_string(kPageSize)},
             {"page", std::to_string(page)}});
        if (!items_opt) throw ExtractorError("Unable to download API data");
        // traverse ('contents', -1, 'list', ..., 'link', {str})
        std::vector<std::string> links;
        const Value* contents = jget(*items_opt, "contents");
        if (contents && contents->is_array() && !contents->as_array().empty()) {
            const Value* list = jget(contents->as_array().back(), "list");
            if (list && list->is_array()) {
                for (const Value& item : list->as_array()) {
                    if (auto link = jstr(item, "link")) links.push_back(*link);
                }
            }
        }
        for (const std::string& link : links) {
            auto joined = urljoin("https://smotrim.ru", link);
            entries.as_array().push_back(
                url_result(joined.value_or(link)));
        }
        if (static_cast<int>(links.size()) < kPageSize) break;
    }
    return playlist_result(entries, playlist_id, playlist_title);
IE_END

// =====================================================================
// wykop.py
// =====================================================================

// WykopBaseIE._get_token: the frontend key/secret hardcoded upstream
// are not transcribed; placeholders are sent instead, so the real API
// would reject the auth request (deviation). The token cache
// (self.cache) is not ported either: a fresh token is fetched on every
// _call_api, and the 403 force-refresh retry needs an HTTP status the
// injected fetcher does not expose, so it is not ported (deviation).
const char* kWykopKey = "PLACEHOLDER";
const char* kWykopSecret = "PLACEHOLDER";

Value wykop_do_call_api(ExtractContext& ctx, const std::string& path,
                        const std::string& video_id,
                        const std::optional<std::string>& body = std::nullopt,
                        std::map<std::string, std::string> headers = {}) {
    if (body) headers["Content-Type"] = "application/json";
    auto data = download_json(ctx.fetch, "https://wykop.pl/api/v3/" + path,
                              video_id, std::nullopt, true, body, headers, {},
                              nullptr, ctx.warn);
    if (!data) throw ExtractorError("Unable to download API data");
    return *data;
}

std::string wykop_get_token(ExtractContext& ctx) {
    Value auth_data = Value::object(
        {{"data", Value::object({{"key", Value(kWykopKey)},
                                 {"secret", Value(kWykopSecret)}})}});
    Value response = wykop_do_call_api(ctx, "auth", "", auth_data.dump());
    const Value* data = jget(response, "data");
    auto token = data ? jstr(*data, "token") : std::nullopt;
    if (!token) throw ExtractorError("Unable to extract auth token");
    return *token;
}

Value wykop_call_api(ExtractContext& ctx, const std::string& path,
                     const std::string& video_id) {
    std::string token = wykop_get_token(ctx);
    Value response = wykop_do_call_api(
        ctx, path, video_id, std::nullopt,
        {{"Authorization", "Bearer " + token}});
    const Value* data = jget(response, "data");
    if (!data) throw ExtractorError("Unable to extract API data");
    return *data;
}

// WykopBaseIE._common_data_extract. Dict-literal keys are always
// present (null when the traverse finds nothing).
Value wykop_common(const Value& data) {
    const Value* author_obj = jget(data, "author");
    auto author = author_obj ? trav_str(jget(*author_obj, "username"))
                             : std::nullopt;
    const Value* media = jget(data, "media");
    const Value* embed = media ? jget(*media, "embed") : nullptr;
    const Value* photo = media ? jget(*media, "photo") : nullptr;
    const Value* source = jget(data, "source");
    // traverse any-of with expected_type=url_or_none.
    auto url = embed ? trav_url(jget(*embed, "url")) : std::nullopt;
    if (!url && source) url = trav_url(jget(*source, "url"));
    auto thumbnail = photo ? trav_url(jget(*photo, "url")) : std::nullopt;
    if (!thumbnail && embed) thumbnail = trav_url(jget(*embed, "thumbnail"));
    const Value* votes = jget(data, "votes");
    const Value* comments = jget(data, "comments");

    Value info = Value::object({});
    info.set("_type", Value("url_transparent"));
    info.set("display_id", str_or_null(jstr(data, "slug")));
    info.set("url", str_or_null(url));
    info.set("thumbnail", str_or_null(thumbnail));
    info.set("uploader", str_or_null(author));
    info.set("uploader_id", str_or_null(author));
    info.set("uploader_url",
             author ? Value("https://wykop.pl/ludzie/" + *author) : Value());
    auto created = jstr(data, "created_at");
    info.set("timestamp",
             ll_or_null(created ? parse_iso8601(*created, ' ') : std::nullopt));
    info.set("like_count",
             ll_or_null(votes ? trav_int(jget(*votes, "up")) : std::nullopt));
    info.set("dislike_count",
             ll_or_null(votes ? trav_int(jget(*votes, "down")) : std::nullopt));
    info.set("comment_count",
             ll_or_null(comments ? trav_int(jget(*comments, "count"))
                                 : std::nullopt));
    info.set("age_limit", Value(truthy_field(data, "adult") ? 18 : 0));
    const Value* tags = jget(data, "tags");
    info.set("tags", tags ? *tags : Value());
    return info;
}

std::string wykop_author(const Value& data) {
    const Value* author_obj = jget(data, "author");
    if (!author_obj) return "";
    return jstr(*author_obj, "username").value_or("");
}

// WykopDigIE.suitable() excludes comment URLs; InfoExtractor::suitable
// is not virtual in the port, so WykopDigCommentIE is registered first
// and routing is equivalent (deviation noted in register function).
IE_CLASS(WykopDigIE, "WykopDig",
         R"RE(https?://(?:www\.)?wykop\.pl/link/(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    Value data = wykop_call_api(ctx, "links/" + video_id, video_id);
    Value info = wykop_common(data);
    info.set("id", Value(video_id));
    info.set("title", str_or_null(jstr(data, "title")));
    info.set("description", str_or_null(jstr(data, "description")));
    auto published = jstr(data, "published_at");
    info.set("release_timestamp",
             ll_or_null(published ? parse_iso8601(*published, ' ')
                                  : std::nullopt));
    return info;
IE_END

IE_CLASS(WykopDigCommentIE, "WykopDigComment",
         R"RE(https?://(?:www\.)?wykop\.pl/link/(?P<dig_id>\d+)/[^/]+/komentarz/(?P<id>\d+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string dig_id = named["dig_id"];
    std::string comment_id = named["id"];
    Value data = wykop_call_api(
        ctx, "links/" + dig_id + "/comments/" + comment_id, comment_id);
    Value info = wykop_common(data);
    info.set("id", Value(comment_id));
    info.set("title", Value(wykop_author(data) + " - " +
                            jstr(data, "content").value_or("")));
    info.set("description", str_or_null(jstr(data, "content")));
    return info;
IE_END

// WykopPostIE.suitable() excludes comment URLs; registration order
// (WykopPostCommentIE first) makes routing equivalent, as above.
IE_CLASS(WykopPostIE, "WykopPost",
         R"RE(https?://(?:www\.)?wykop\.pl/wpis/(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    Value data = wykop_call_api(ctx, "entries/" + video_id, video_id);
    Value info = wykop_common(data);
    info.set("id", Value(video_id));
    info.set("title", Value(wykop_author(data) + " - " +
                            jstr(data, "content").value_or("")));
    info.set("description", str_or_null(jstr(data, "content")));
    return info;
IE_END

IE_CLASS(WykopPostCommentIE, "WykopPostComment",
         R"RE(https?://(?:www\.)?wykop\.pl/wpis/(?P<post_id>\d+)/[^/#]+#(?P<id>\d+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string post_id = named["post_id"];
    std::string comment_id = named["id"];
    Value data = wykop_call_api(
        ctx, "entries/" + post_id + "/comments/" + comment_id, comment_id);
    Value info = wykop_common(data);
    info.set("id", Value(comment_id));
    info.set("title", Value(wykop_author(data) + " - " +
                            jstr(data, "content").value_or("")));
    info.set("description", str_or_null(jstr(data, "content")));
    return info;
IE_END

// =====================================================================
// frontendmasters.py
// =====================================================================

// FrontendMastersBaseIE._perform_login (netrc credentials, login form,
// cookie session) is not ported: the API is assumed to answer without
// a login session, like the oracle fixtures (deviation). The login
// error regex upstream uses a \1 backreference inside a tempered
// greedy token, which PyRegex cannot express; it goes away with the
// unported login flow.
const char* kFmApiBase = "https://api.frontendmasters.com/v1/kabuki";

// FrontendMastersPageBaseIE._download_course.
Value fm_download_course(ExtractContext& ctx, const std::string& course_name,
                         const std::string& url) {
    auto course = ctx.json(std::string(kFmApiBase) + "/courses/" + course_name,
                           course_name, true, std::nullopt, {},
                           {{"Referer", url}});
    if (!course) throw ExtractorError("Unable to download course JSON");
    return *course;
}

// FrontendMastersPageBaseIE._extract_chapters: only lessonElements
// that are valid URLs survive url_or_none.
std::vector<std::string> fm_extract_chapters(const Value& course) {
    std::vector<std::string> chapters;
    const Value* elements = jget(course, "lessonElements");
    if (elements && elements->is_array()) {
        for (const Value& element : elements->as_array()) {
            if (element.is_string()) {
                if (auto chapter = url_or_none(element.as_string()))
                    chapters.push_back(*chapter);
            }
        }
    }
    return chapters;
}

// FrontendMastersPageBaseIE._extract_lesson. Python crashes with
// TypeError when chapter_number is None (index/elementIndex missing
// or index >= elementIndex); the port emits chapter/chapter_number
// as null instead (deviation).
Value fm_extract_lesson(const std::vector<std::string>& chapters,
                        const std::string& lesson_id, const Value& lesson) {
    std::optional<long long> chapter_number;
    auto index = trav_int(jget(lesson, "index"));
    auto element_index = trav_int(jget(lesson, "elementIndex"));
    // Python isinstance(..., int): bool is an int subclass there; JSON
    // bools land as Value bool here and trav_int rejects them.
    const Value* index_v = jget(lesson, "index");
    const Value* element_index_v = jget(lesson, "elementIndex");
    bool both_int = index_v && element_index_v && index_v->is_number() &&
                    element_index_v->is_number() &&
                    std::floor(index_v->as_number()) == index_v->as_number() &&
                    std::floor(element_index_v->as_number()) ==
                        element_index_v->as_number();
    if (both_int && index && element_index && *index < *element_index)
        chapter_number = *element_index - *index;
    std::optional<std::string> chapter;
    if (chapter_number && *chapter_number - 1 <
                               static_cast<long long>(chapters.size()) &&
        *chapter_number >= 1)
        chapter = chapters[*chapter_number - 1];

    std::optional<double> duration;
    if (auto timestamp = jstr(lesson, "timestamp")) {
        auto matches = findall_regex(
            R"RE((\d{1,2}:\d{1,2}:\d{1,2})\s*-(\s*\d{1,2}:\d{1,2}:\d{1,2}))RE",
            *timestamp);
        if (!matches.empty() && matches[0].size() >= 3) {
            auto start = parse_duration(matches[0][1]);
            auto end = parse_duration(matches[0][2]);
            if (start && end) duration = *end - *start;
        }
    }

    Value info = Value::object({});
    info.set("_type", Value("url_transparent"));
    info.set("url", Value("frontendmasters:" + lesson_id));
    info.set("ie_key", Value("FrontendMasters"));
    info.set("id", Value(lesson_id));
    info.set("display_id", str_or_null(jstr(lesson, "slug")));
    auto title = jstr(lesson, "title");
    info.set("title", Value(title && !title->empty() ? *title : lesson_id));
    info.set("description", str_or_null(jstr(lesson, "description")));
    info.set("thumbnail", str_or_null(jstr(lesson, "thumbnail")));
    info.set("duration", num_or_null(duration));
    info.set("chapter", str_or_null(chapter));
    info.set("chapter_number", ll_or_null(chapter_number));
    return info;
}

IE_CLASS(FrontendMastersIE, "FrontendMasters",
         R"RE((?:frontendmasters:|https?://api\.frontendmasters\.com/v\d+/kabuki/video/)(?P<id>[^/]+))RE")
    std::string lesson_id = match_id(url).value_or("");
    std::string source_url =
        std::string(kFmApiBase) + "/video/" + lesson_id + "/source";

    // _QUALITIES, in Python's iteration order.
    static const std::vector<std::tuple<const char*, int, int>> kQualities = {
        {"low", 480, 360}, {"mid", 1280, 720}, {"high", 1920, 1080}};
    Value formats = Value::array({});
    for (const char* ext : {"webm", "mp4"}) {
        for (const auto& [quality, width, height] : kQualities) {
            std::string format_id = std::string(ext) + "-" + quality;
            auto source = ctx.json(source_url, lesson_id, false, std::nullopt,
                                   {{"f", ext},
                                    {"r", std::to_string(height)}},
                                   {{"Referer", url}});
            // Python: fatal=False, then ['url'] on the result -- a
            // failed fetch (False) or a missing 'url' key raises
            // TypeError/KeyError there. The port skips the format
            // instead (deviation); a null/empty url skips in both.
            if (!source) continue;
            auto format_url = jstr(*source, "url");
            if (!format_url || format_url->empty()) continue;
            Value fmt = Value::object({});
            fmt.set("width", Value(width));
            fmt.set("height", Value(height));
            fmt.set("url", Value(*format_url));
            fmt.set("ext", Value(ext));
            fmt.set("format_id", Value(format_id));
            formats.as_array().push_back(fmt);
        }
    }

    Value info = Value::object({});
    info.set("id", Value(lesson_id));
    info.set("title", Value(lesson_id));
    info.set("formats", formats);
    info.set("subtitles",
             Value::object({{"en", Value::array({Value::object(
                                        {{"url", Value(std::string(kFmApiBase) +
                                                        "/transcripts/" +
                                                        lesson_id + ".vtt")}})})}}));
    return info;
IE_END

IE_CLASS(FrontendMastersLessonIE, "FrontendMastersLesson",
         R"RE(https?://(?:www\.)?frontendmasters\.com/courses/(?P<course_name>[^/]+)/(?P<lesson_name>[^/]+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string course_name = named["course_name"];
    std::string lesson_name = named["lesson_name"];
    Value course = fm_download_course(ctx, course_name, url);

    const Value* lesson_data = jget(course, "lessonData");
    if (lesson_data && lesson_data->is_object()) {
        for (const auto& [lesson_id, lesson] : lesson_data->as_object()) {
            if (jstr(lesson, "slug").value_or("") == lesson_name &&
                jget(lesson, "slug") && jget(lesson, "slug")->is_string()) {
                return fm_extract_lesson(fm_extract_chapters(course),
                                         lesson_id, lesson);
            }
        }
    }
    // Python: next(...) raises StopIteration; the port raises a named
    // ExtractorError instead (deviation).
    throw ExtractorError("Unable to extract lesson: " + lesson_name);
IE_END

// FrontendMastersCourseIE.suitable() defers to the lesson extractor;
// registration order (lesson first) makes routing equivalent.
IE_CLASS(FrontendMastersCourseIE, "FrontendMastersCourse",
         R"RE(https?://(?:www\.)?frontendmasters\.com/courses/(?P<id>[^/]+))RE")
    std::string course_name = match_id(url).value_or("");
    Value course = fm_download_course(ctx, course_name, url);
    auto chapters = fm_extract_chapters(course);

    std::vector<const Value*> lessons;
    const Value* lesson_data = jget(course, "lessonData");
    if (lesson_data && lesson_data->is_object()) {
        for (const auto& [lesson_id, lesson] : lesson_data->as_object())
            lessons.push_back(&lesson);
    }
    // sorted(..., key=lambda data: data['index']): stable in both.
    std::stable_sort(lessons.begin(), lessons.end(),
                     [](const Value* a, const Value* b) {
                         return trav_int(jget(*a, "index")).value_or(0) <
                                trav_int(jget(*b, "index")).value_or(0);
                     });

    Value entries = Value::array({});
    for (const Value* lesson : lessons) {
        auto lesson_name = jstr(*lesson, "slug");
        auto lesson_id = jstr_or_num(*lesson, "hash");
        if (!lesson_id) lesson_id = jstr_or_num(*lesson, "statsId");
        if (!lesson_id || !lesson_name || lesson_name->empty()) continue;
        entries.as_array().push_back(
            fm_extract_lesson(chapters, *lesson_id, *lesson));
    }
    return playlist_result(entries, course_name, jstr(course, "title"),
                           jstr(course, "description"));
IE_END

}  // namespace

void register_final59_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<ORFRadioIE>());
    out.push_back(std::make_shared<ORFPodcastIE>());
    out.push_back(std::make_shared<ORFIPTVIE>());
    out.push_back(std::make_shared<ORFFM4StoryIE>());
    out.push_back(std::make_shared<ORFONIE>());
    out.push_back(std::make_shared<SmotrimIE>());
    out.push_back(std::make_shared<SmotrimAudioIE>());
    out.push_back(std::make_shared<SmotrimLiveIE>());
    out.push_back(std::make_shared<SmotrimPlaylistIE>());
    // Comment extractors before their parents: Python's suitable()
    // overrides exclude comment URLs from WykopDig/WykopPost, and
    // suitable() is not virtual in the port, so order decides.
    out.push_back(std::make_shared<WykopDigCommentIE>());
    out.push_back(std::make_shared<WykopDigIE>());
    out.push_back(std::make_shared<WykopPostCommentIE>());
    out.push_back(std::make_shared<WykopPostIE>());
    // Lesson before course, likewise (FrontendMastersCourseIE.suitable
    // defers to FrontendMastersLessonIE).
    out.push_back(std::make_shared<FrontendMastersIE>());
    out.push_back(std::make_shared<FrontendMastersLessonIE>());
    out.push_back(std::make_shared<FrontendMastersCourseIE>());
}

}  // namespace ytdlp
