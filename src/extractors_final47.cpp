// Site extractors, group 47: rtve.py / tvp.py / telequebec.py.
// See extractors_final47.hpp for the list.
#include "extractors_final47.hpp"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <map>
#include <optional>
#include <regex>
#include <string>
#include <utility>
#include <vector>

#include "cookies.hpp"  // base64_decode_bytes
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

namespace ytdlp {
namespace {

// ---- small helpers (same shapes as group41) ----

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
bool param_bool(ExtractContext& ctx, const std::string& key) {
    const Value* v = ctx.params.is_object() ? ctx.params.find(key) : nullptr;
    return v && v->truthy();
}
// traverse_obj(..., {str}) / ({url_or_none}) / ({int_or_none}) leaves.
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
// Python dict_get(d, keys): first truthy value, else None.
const Value* dict_get(const Value& d, const std::vector<std::string>& keys) {
    for (const auto& k : keys) {
        const Value* v = jget(d, k);
        if (v && v->truthy()) return v;
    }
    return nullptr;
}
Value raw_or_null(const Value* v) { return v ? *v : Value(); }

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_END } };

// =====================================================================
// rtve.py (RTVEBaseIE helpers)
// =====================================================================

// RTVEBaseIE._get_alphabet / _get_url / _decrypt_url: the thumbnail
// "PNG" is base64; its tEXt chunks carry alphabet#quality%%url_data
// with NUL bytes sprinkled in. Bytes are handled as iso-8859-1, like
// Python. Deviation: truncated/corrupt chunks raise ExtractorError
// here where Python raises struct.error / ValueError / IndexError.
std::string rtve_get_alphabet(const std::string& alphabet_data) {
    std::string alphabet;
    int e = 0, d = 0;
    for (char c : alphabet_data) {
        if (d == 0) {
            alphabet += c;
            d = e = (e + 1) % 4;
        } else {
            d -= 1;
        }
    }
    return alphabet;
}
std::string rtve_get_url(const std::string& alphabet,
                         const std::string& url_data) {
    std::string url;
    int f = 0, e = 3, b = 1, l = 0;
    for (char c : url_data) {
        if (f == 0) {
            if (!std::isdigit(static_cast<unsigned char>(c)))
                throw ExtractorError("Invalid RTVE url data");
            l = (c - '0') * 10;
            f = 1;
        } else {
            if (e == 0) {
                if (!std::isdigit(static_cast<unsigned char>(c)))
                    throw ExtractorError("Invalid RTVE url data");
                l += c - '0';
                if (l < 0 || static_cast<size_t>(l) >= alphabet.size())
                    throw ExtractorError("Invalid RTVE url data");
                url += alphabet[static_cast<size_t>(l)];
                e = (b + 3) % 4;
                f = 0;
                b += 1;
            } else {
                e -= 1;
            }
        }
    }
    return url;
}
std::vector<std::pair<std::string, std::string>> rtve_decrypt_url(
    const std::string& png_b64) {
    Bytes raw = base64_decode_bytes(png_b64);
    std::vector<std::pair<std::string, std::string>> out;
    size_t pos = 8;  // PNG signature
    auto need = [&](size_t n) {
        if (pos + n > raw.size())
            throw ExtractorError("Truncated RTVE thumbnail data");
    };
    while (true) {
        need(8);
        uint32_t length = (static_cast<uint32_t>(raw[pos]) << 24) |
                          (static_cast<uint32_t>(raw[pos + 1]) << 16) |
                          (static_cast<uint32_t>(raw[pos + 2]) << 8) |
                          static_cast<uint32_t>(raw[pos + 3]);
        std::string chunk_type(reinterpret_cast<const char*>(&raw[pos + 4]), 4);
        pos += 8;
        if (chunk_type == "IEND") break;
        need(length);
        std::string data(reinterpret_cast<const char*>(&raw[pos]), length);
        pos += length;
        if (chunk_type == "tEXt") {
            std::string filtered;
            for (char c : data)
                if (c != '\0') filtered += c;
            size_t hash = filtered.find('#');
            std::string alphabet_data = filtered.substr(0, hash);
            std::string rest =
                hash == std::string::npos ? "" : filtered.substr(hash + 1);
            size_t pct = rest.rfind("%%");
            std::string quality_str =
                pct == std::string::npos ? "" : rest.substr(0, pct);
            std::string url_data =
                pct == std::string::npos ? rest : rest.substr(pct + 2);
            out.emplace_back(
                quality_str,
                rtve_get_url(rtve_get_alphabet(alphabet_data), url_data));
        }
        need(4);  // CRC
        pos += 4;
    }
    return out;
}

// RTVEBaseIE._extract_png_formats_and_subtitles.
std::pair<Value, Value> rtve_png_formats_and_subtitles(
    ExtractContext& ctx, const std::string& video_id,
    const std::string& media_type = "videos") {
    Value formats = Value::array({});
    Value subtitles = Value::object({});
    const std::vector<std::string> quality_ids = {"Media", "Alta", "HQ",
                                                  "HD_READY", "HD_FULL"};
    for (const char* manager : {"rtveplayw", "default"}) {
        auto png = ctx.webpage(
            "http://www.rtve.es/ztnr/movil/thumbnail/" + std::string(manager) +
                "/" + media_type + "/" + video_id + ".png",
            video_id, false, std::string("Downloading url information"),
            {{"q", "v2"}});
        if (!png || png->empty()) continue;
        for (const auto& [quality, video_url] : rtve_decrypt_url(*png)) {
            auto ext = determine_ext(video_url);
            if (ext && *ext == "m3u8") {
                M3u8Opts o;
                o.ext = std::string("mp4");
                o.m3u8_id = std::string("hls");
                o.fatal = false;
                auto [fmts, subs] =
                    ctx.m3u8_formats_and_subtitles(video_url, video_id, o);
                for (auto& f : fmts) formats.as_array().push_back(f);
                subtitles = merge_subtitles({subs}, subtitles);
            } else if (ext && *ext == "mpd") {
                ManifestOpts o;
                o.mpd_id = std::string("dash");
                o.fatal = false;
                auto [fmts, subs] =
                    ctx.mpd_formats_and_subtitles(video_url, video_id, o);
                for (auto& f : fmts) formats.as_array().push_back(f);
                subtitles = merge_subtitles({subs}, subtitles);
            } else {
                Value fmt = Value::object({});
                fmt.set("format_id", Value(quality));
                fmt.set("quality",
                        Value(qualities_quality(quality_ids, quality)));
                fmt.set("url", Value(video_url));
                formats.as_array().push_back(fmt);
            }
        }
    }
    return {formats, subtitles};
}

// RTVEBaseIE._parse_metadata (traverse_obj: missing/None leaves drop).
Value rtve_parse_metadata(const Value& metadata) {
    Value info = Value::object({});
    if (auto t = jstr(metadata, "title"))
        info.set("title", Value(trim_ws(*t)));
    if (auto t = jstr(metadata, "alt"))
        info.set("alt_title", Value(trim_ws(*t)));
    if (auto d = clean_html(jstr(metadata, "description")))
        info.set("description", Value(*d));
    auto iso = [&](const char* key, const char* field) {
        if (auto s = jstr(metadata, key)) {
            if (auto ts = parse_iso8601(*s, ' '))
                info.set(field, Value(static_cast<double>(*ts)));
        }
    };
    iso("dateOfEmission", "timestamp");
    iso("publicationDate", "release_timestamp");
    iso("modificationDate", "modified_timestamp");
    for (const char* key : {"thumbnail", "image", "imageSEO"}) {
        if (auto u = trav_url(jget(metadata, key))) {
            info.set("thumbnail", Value(*u));
            break;
        }
    }
    if (const Value* d = jget(metadata, "duration")) {
        if (auto dur = float_or_none(*d, 1000))
            info.set("duration", Value(*dur));
    }
    if (const Value* live = jget(metadata, "live"))
        info.set("is_live", Value(live->truthy()));
    // series: (('programTitle', ('programInfo', 'title')), clean_html, any)
    std::optional<std::string> series = clean_html(jstr(metadata, "programTitle"));
    if (!series) {
        const Value* pi = jget(metadata, "programInfo");
        if (pi) series = clean_html(jstr(*pi, "title"));
    }
    if (series) info.set("series", Value(*series));
    return info;
}

void merge_into(Value& info, const Value& extra) {
    if (!extra.is_object()) return;
    for (const auto& [k, v] : extra.as_object()) info.set(k, v);
}

// Compact _search_json_ld (VideoObject/AudioObject subset, as copied
// in group6; hasPart chapters and interactionStatistic are omitted).
Value rtve_search_json_ld(const std::string& html,
                          const std::optional<std::string>& video_id) {
    std::vector<Value> items;
    try {
        std::regex re(
            R"RE(<script[^>]+type=(["'])application/ld\+json\1[^>]*>([\s\S]*?)</script>)RE");
        auto begin = std::sregex_iterator(html.begin(), html.end(), re);
        for (auto it = begin; it != std::sregex_iterator(); ++it) {
            auto parsed =
                parse_json_ie((*it)[2].str(), video_id, nullptr, false);
            if (!parsed) continue;
            if (parsed->is_array()) {
                for (const Value& e : parsed->as_array())
                    if (e.is_object()) items.push_back(e);
            } else if (parsed->is_object()) {
                items.push_back(*parsed);
            }
        }
    } catch (const std::regex_error&) {
    }
    auto is_type = [](const Value& e) {
        const Value* t = jget(e, "@type");
        if (!t) return false;
        if (t->is_string())
            return t->as_string() == "VideoObject" ||
                   t->as_string() == "AudioObject";
        if (t->is_array()) {
            for (const Value& v : t->as_array())
                if (v.is_string() &&
                    (v.as_string() == "VideoObject" ||
                     v.as_string() == "AudioObject"))
                    return true;
        }
        return false;
    };
    for (const Value& top : items) {
        if (!jget(top, "@context")) continue;
        std::vector<Value> candidates;
        if (const Value* graph = jget(top, "@graph")) {
            if (graph->is_array()) candidates = graph->as_array();
        } else {
            candidates = {top};
        }
        for (const Value& e : candidates) {
            if (!e.is_object() || !is_type(e)) continue;
            Value info = Value::object({});
            if (auto u = jstr(e, "contentUrl")) {
                if (auto ok = url_or_none(*u)) info.set("url", Value(*ok));
            }
            if (auto enc = jstr(e, "encodingFormat")) {
                if (auto ext = mimetype2ext(*enc))
                    info.set("ext", Value(*ext));
            }
            if (auto name = jstr(e, "name"))
                info.set("title", Value(unescape_html(*name)));
            if (auto desc = jstr(e, "description"))
                info.set("description", Value(unescape_html(*desc)));
            for (const char* key :
                 {"thumbnailUrl", "thumbnailURL", "thumbnail_url"}) {
                const Value* tv = jget(e, key);
                if (!tv || tv->is_null()) continue;
                std::vector<Value> thumbs_in =
                    tv->is_array() ? tv->as_array() : std::vector<Value>{*tv};
                Value thumbs = Value::array({});
                for (const Value& item : thumbs_in) {
                    std::optional<std::string> u;
                    if (item.is_string()) u = item.as_string();
                    else if (item.is_object()) u = jstr(item, "url");
                    if (!u) continue;
                    std::string url =
                        proto_relative_url(unescape_html(*u), "https:");
                    if (auto ok = url_or_none(url))
                        thumbs.as_array().push_back(
                            Value::object({{"url", Value(*ok)}}));
                }
                if (!thumbs.as_array().empty())
                    info.set("thumbnails", thumbs);
                break;
            }
            if (const Value* d = jget(e, "duration")) {
                if (auto dur = parse_duration(*d))
                    info.set("duration", Value(*dur));
            }
            if (auto up = jstr(e, "uploadDate")) {
                if (auto ts = unified_timestamp(*up))
                    info.set("timestamp", Value(static_cast<double>(*ts)));
            }
            if (const Value* author = jget(e, "author")) {
                if (author->is_object()) {
                    if (auto n = jstr(*author, "name"))
                        info.set("uploader", Value(*n));
                } else if (author->is_string()) {
                    info.set("uploader", Value(author->as_string()));
                }
            }
            if (const Value* by = jget(e, "byArtist")) {
                if (auto n = jstr(*by, "name"))
                    info.set("artist", Value(*n));
            }
            if (const Value* w = jget(e, "width")) {
                if (auto i = int_or_none(*w))
                    info.set("width", Value(static_cast<double>(*i)));
            }
            if (const Value* h = jget(e, "height")) {
                if (auto i = int_or_none(*h))
                    info.set("height", Value(static_cast<double>(*i)));
            }
            if (const Value* ic = jget(e, "interactionCount")) {
                if (auto i = int_or_none(*ic))
                    info.set("view_count", Value(static_cast<double>(*i)));
            }
            return info;
        }
    }
    return Value::object({});
}

// Deviation: Python's (?!directo) lookahead is dropped (PyRegex has no
// lookahead); RTVELiveIE is registered first so directo URLs with a
// numeric tail still go to the live extractor.
IE_CLASS(RTVEALaCartaIE, "RTVEALaCarta",
         R"RE(https?://(?:www\.)?rtve\.es/(?:(?:m/)?(?:(?:alacarta|play)/videos|filmoteca)/(?:[^/?#]+/){2}|infantil/serie/[^/?#]+/video/[^/?#]+/)(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto metadata_json = ctx.json(
        "http://www.rtve.es/api/videos/" + video_id +
            "/config/alacarta_videos.json",
        video_id);
    if (!metadata_json) throw ExtractorError("Unable to download metadata");
    const Value* page = jget(*metadata_json, "page");
    const Value* items = page ? jget(*page, "items") : nullptr;
    if (!items || !items->is_array() || items->as_array().empty())
        throw ExtractorError("Unable to extract metadata");
    const Value& metadata = items->as_array()[0];
    if (jstr(metadata, "state").value_or("") == "DESPU")
        throw ExtractorError("The video is no longer available", true);
    auto [formats, subtitles] = rtve_png_formats_and_subtitles(ctx, video_id);

    // extract_subtitles: _get_subtitles runs only when subtitles are
    // requested (writesubtitles/listsubtitles), as in common.py.
    if (param_bool(ctx, "writesubtitles") ||
        param_bool(ctx, "listsubtitles")) {
        auto subtitle_data = ctx.json(
            "https://api2.rtve.es/api/videos/" + video_id + "/subtitulos.json",
            video_id, true, std::string("Downloading subtitles info"));
        Value extra = Value::object({});
        const Value* spage =
            subtitle_data ? jget(*subtitle_data, "page") : nullptr;
        const Value* sitems = spage ? jget(*spage, "items") : nullptr;
        if (sitems && sitems->is_array()) {
            // subs_list_to_dict(lang='es')
            for (const Value& item : sitems->as_array()) {
                auto sub_url = trav_url(jget(item, "src"));
                if (!sub_url) continue;
                std::string lang = trav_str(jget(item, "lang")).value_or("es");
                Value* arr = extra.find(lang);
                if (!arr) {
                    extra.set(lang, Value::array({}));
                    arr = extra.find(lang);
                }
                arr->as_array().push_back(
                    Value::object({{"url", Value(*sub_url)}}));
            }
        }
        subtitles = merge_subtitles({extra}, subtitles);
    }

    // urllib.parse.urlparse(url).path.startswith('/infantil/')
    bool is_infantil = false;
    if (size_t scheme = url.find("://"); scheme != std::string::npos) {
        if (size_t slash = url.find('/', scheme + 3);
            slash != std::string::npos)
            is_infantil = starts_with(url.substr(slash), "/infantil/");
    }

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    merge_into(info, rtve_parse_metadata(metadata));
    if (is_infantil) {
        // make_archive_id('rtveinfantil', video_id)
        info.set("_old_archive_ids",
                 Value::array({Value("rtveinfantil " + video_id)}));
    } else {
        info.set("_old_archive_ids", Value());
    }
    return info;
IE_END

IE_CLASS(RTVEAudioIE, "RTVEAudio",
         R"RE(https?://(?:www\.)?rtve\.es/(?:alacarta|play)/audios/(?:[^/?#]+/){2}(?P<id>\d+))RE")
    std::string audio_id = match_id(url).value_or("");
    auto metadata_json = ctx.json(
        "https://www.rtve.es/api/audios/" + audio_id + ".json", audio_id);
    if (!metadata_json) throw ExtractorError("Unable to download metadata");
    const Value* page = jget(*metadata_json, "page");
    const Value* items = page ? jget(*page, "items") : nullptr;
    if (!items || !items->is_array() || items->as_array().empty())
        throw ExtractorError("Unable to extract metadata");
    const Value& metadata = items->as_array()[0];
    auto [formats, subtitles] =
        rtve_png_formats_and_subtitles(ctx, audio_id, "audios");
    Value info = Value::object({});
    info.set("id", Value(audio_id));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    merge_into(info, rtve_parse_metadata(metadata));
    return info;
IE_END

IE_CLASS(RTVELiveIE, "RTVELive",
         R"RE(https?://(?:www\.)?rtve\.es/(?:directo/|play/videos/directo/[^/?#]+/)(?P<id>[a-zA-Z0-9-]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value data_setup = search_json(
        R"RE(<div[^>]+class="[^"]*videoPlayer[^"]*"[^>]*data-setup=')RE",
        *webpage, "data_setup", video_id, "", R"RE({(?s:.+)})RE", true,
        std::nullopt, nullptr, ctx.warn);
    std::string asset_id = jstr_or_num(data_setup, "idAsset").value_or("");
    auto [formats, subtitles] = rtve_png_formats_and_subtitles(ctx, asset_id);

    Value info = Value::object({});
    info.set("id", Value(video_id));
    merge_into(info, rtve_search_json_ld(*webpage, video_id));
    info.set("title",
             str_or_null(html_extract_title(*webpage, "title",
                                            nonfatal_opts(ctx))));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    info.set("is_live", Value(true));
    return info;
IE_END

IE_CLASS(RTVETelevisionIE, "RTVETelevision",
         R"RE(https?://(?:www\.)?rtve\.es/television/[^/?#]+/[^/?#]+/(?P<id>\d+)\.shtml)RE")
    std::string page_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, page_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto play_url = html_search_meta({"contentUrl"}, *webpage, std::nullopt,
                                     nonfatal_opts(ctx));
    if (!play_url)
        throw ExtractorError("The webpage doesn't contain any video", true);
    return url_result(*play_url, std::string("RTVEALaCarta"));
IE_END

IE_CLASS(RTVEProgramIE, "RTVEProgram",
         R"RE(https?://(?:www\.)?rtve\.es/play/videos/(?P<id>[\w-]+)/?(?:[?#]|$))RE")
    std::string program_slug = match_id(url).value_or("");
    auto program_page = ctx.webpage(url, program_slug);
    if (!program_page) throw ExtractorError("Unable to download webpage");
    SearchOpts fatal_opts;
    fatal_opts.warn = ctx.warn;
    auto program_id = html_search_meta({"DC.identifier"}, *program_page,
                                       std::string("Program ID"), fatal_opts);
    if (!program_id) throw RegexNotFoundError("Unable to extract Program ID");

    auto fetch_page = [&](long long page_num) -> Value {
        auto page_data = ctx.json(
            "https://www.rtve.es/api/programas/" + *program_id + "/videos",
            *program_id, true,
            std::string("Downloading page ") + std::to_string(page_num),
            {{"type", "39816"},
             {"page", std::to_string(page_num)},
             {"size", "60"}});
        if (!page_data) throw ExtractorError("Unable to download page");
        return *page_data;
    };
    auto entries_of = [](const Value& page_data) {
        Value entries = Value::array({});
        const Value* page = jget(page_data, "page");
        const Value* items = page ? jget(*page, "items") : nullptr;
        if (!items || !items->is_array()) return entries;
        for (const Value& video : items->as_array()) {
            auto html_url = trav_url(jget(video, "htmlUrl"));
            if (!html_url) continue;
            Value extra = Value::object({});
            if (auto v = trav_str(jget(video, "id"))) extra.set("id", Value(*v));
            if (auto v = trav_str(jget(video, "longTitle")))
                extra.set("title", Value(*v));
            if (auto v = trav_str(jget(video, "shortDescription")))
                extra.set("description", Value(*v));
            if (const Value* d = jget(video, "duration")) {
                if (auto dur = float_or_none(*d, 1000))
                    extra.set("duration", Value(*dur));
            }
            // series: (('programInfo', 'title'), {str}, any) — upstream
            // alternatives: programInfo (a dict, fails {str}) or title.
            if (auto v = trav_str(jget(video, "programInfo")))
                extra.set("series", Value(*v));
            else if (auto v = trav_str(jget(video, "title")))
                extra.set("series", Value(*v));
            if (auto v = trav_int(jget(video, "temporadaOrden")))
                extra.set("season_number", Value(static_cast<double>(*v)));
            if (auto v = trav_str(jget(video, "temporadaId")))
                extra.set("season_id", Value(*v));
            if (auto v = trav_str(jget(video, "temporada")))
                extra.set("season", Value(*v));
            if (auto v = trav_int(jget(video, "episode")))
                extra.set("episode_number", Value(static_cast<double>(*v)));
            if (auto v = trav_str(jget(video, "title")))
                extra.set("episode", Value(*v));
            if (auto v = trav_url(jget(video, "thumbnail")))
                extra.set("thumbnail", Value(*v));
            entries.as_array().push_back(url_result(
                *html_url, std::string("RTVEALaCarta"), std::nullopt,
                std::nullopt, true, extra));
        }
        return entries;
    };

    Value first_page = fetch_page(1);
    long long page_count = 1;
    if (const Value* page = jget(first_page, "page")) {
        if (auto total = trav_int(jget(*page, "totalPages")))
            page_count = *total;
    }
    if (page_count < 1) page_count = 1;
    // Python: InAdvancePagedList(page_count, _PAGE_SIZE=60), lazy.
    // Materialized eagerly here, stopping after a short page like
    // iterating the paged list does.
    Value entries = Value::array({});
    for (long long page_num = 1; page_num <= page_count; ++page_num) {
        Value page_entries =
            entries_of(page_num == 1 ? first_page : fetch_page(page_num));
        size_t count = page_entries.as_array().size();
        for (auto& e : page_entries.as_array())
            entries.as_array().push_back(e);
        if (count < 60) break;
    }
    return playlist_result(
        entries, *program_id,
        html_extract_title(*program_page, "title", nonfatal_opts(ctx)));
IE_END

// =====================================================================
// tvp.py (TVPVODBaseIE helpers)
// =====================================================================

// TVPVODBaseIE._call_api. Deviation: Python passes
// expected_status=2xx-or-4xx and raises
// 'Woronicza said: {code} (HTTP {status})' for 4xx bodies; the
// injected fetcher carries no HTTP status, so a 4xx is a generic
// download failure here.
Value tvp_vod_call_api(ExtractContext& ctx, const std::string& resource,
                       const std::string& video_id,
                       const std::map<std::string, std::string>& query = {}) {
    std::map<std::string, std::string> q = {{"lang", "pl"},
                                            {"platform", "BROWSER"}};
    for (const auto& [k, v] : query) q[k] = v;
    auto doc = ctx.json("https://vod.tvp.pl/api/products/" + resource,
                        video_id, true, std::nullopt, q);
    if (!doc) throw ExtractorError("Unable to download API response");
    return *doc;
}

// TVPVODBaseIE._parse_video.
Value tvp_vod_parse_video(const Value& video, bool with_url = true) {
    Value info = Value::object({});
    if (const Value* id = jget(video, "id")) {
        if (auto s = str_or_none(*id)) info.set("id", Value(*s));
    }
    if (const Value* title = jget(video, "title")) {
        if (!title->is_null()) info.set("title", *title);
    }
    if (auto v = trav_int(jget(video, "rating")))
        info.set("age_limit", Value(static_cast<double>(*v)));
    if (auto v = trav_int(jget(video, "duration")))
        info.set("duration", Value(static_cast<double>(*v)));
    if (auto v = trav_int(jget(video, "number")))
        info.set("episode_number", Value(static_cast<double>(*v)));
    const Value* season = jget(video, "season");
    const Value* serial = season ? jget(*season, "serial") : nullptr;
    if (serial) {
        if (auto s = trav_str(jget(*serial, "title")))
            info.set("series", Value(*s));
        else if (const Value* t = jget(*serial, "title")) {
            if (auto sn = str_or_none(*t)) info.set("series", Value(*sn));
        }
    }
    // thumbnails: ('images', ..., ..., {'url': ('url', {url_or_none})})
    Value thumbnails = Value::array({});
    const Value* images = jget(video, "images");
    if (images && images->is_array()) {
        for (const Value& group : images->as_array()) {
            if (!group.is_array()) continue;
            for (const Value& image : group.as_array()) {
                if (auto u = trav_url(jget(image, "url")))
                    thumbnails.as_array().push_back(
                        Value::object({{"url", Value(*u)}}));
            }
        }
    }
    if (!thumbnails.as_array().empty()) info.set("thumbnails", thumbnails);
    const Value* desc = dict_get(video, {"lead", "description"});
    info.set("description",
             str_or_null(clean_html(desc && desc->is_string()
                                        ? std::optional<std::string>(
                                              desc->as_string())
                                        : std::nullopt)));
    if (with_url) {
        info.set("_type", Value("url"));
        info.set("url", str_or_null(jstr(video, "webUrl")));
        info.set("ie_key", Value("TVPVODVideo"));
    }
    return info;
}

// Deviation: Python's (?<!-odcinki) lookbehind is dropped (PyRegex has
// no lookbehind); TVPVODSeriesIE is registered first so series URLs
// are not swallowed here.
IE_CLASS(TVPVODVideoIE, "TVPVODVideo",
         R"RE(https?://vod\.tvp\.pl/(?P<category>[a-z\d-]+,\d+)/[a-z\d-]+(?:-odcinki,\d+/odcinek--?\d+,S-?\d+E-?\d+)?,(?P<id>\d+)/?(?:[?#]|$))RE")
    auto groups = match_valid_url(url).first;
    std::string category = groups.at("category");
    std::string video_id = groups.at("id");
    bool is_live = category == "live,1";
    std::string entity = is_live ? "lives" : "vods";
    Value info = tvp_vod_parse_video(
        tvp_vod_call_api(ctx, entity + "/" + video_id, video_id), false);

    Value playlist = tvp_vod_call_api(
        ctx, video_id + "/videos/playlist", video_id,
        {{"videoType", "MOVIE"}});
    Value formats = Value::array({});
    const Value* sources = jget(playlist, "sources");
    auto manifest_srcs = [&](const char* kind) {
        std::vector<std::string> out;
        const Value* list = sources ? jget(*sources, kind) : nullptr;
        if (list && list->is_array()) {
            for (const Value& item : list->as_array())
                if (auto src = jstr(item, "src")) out.push_back(*src);
        }
        return out;
    };
    for (const auto& manifest_url : manifest_srcs("HLS")) {
        M3u8Opts o;
        o.fatal = false;
        for (auto& f : ctx.m3u8_formats(manifest_url, video_id, o))
            formats.as_array().push_back(f);
    }
    for (const auto& manifest_url : manifest_srcs("DASH")) {
        ManifestOpts o;
        o.fatal = false;
        for (auto& f : ctx.mpd_formats(manifest_url, video_id, o))
            formats.as_array().push_back(f);
    }
    info.set("formats", formats);

    Value subtitles = Value::object({});
    const Value* subs = jget(playlist, "subtitles");
    if (subs && subs->is_array()) {
        for (const Value& sub : subs->as_array()) {
            auto sub_url = jstr(sub, "url");
            if (!sub_url) continue;  // Python: KeyError
            std::string lang = jstr(sub, "language").value_or("und");
            if (lang.empty()) lang = "und";
            Value* arr = subtitles.find(lang);
            if (!arr) {
                subtitles.set(lang, Value::array({}));
                arr = subtitles.find(lang);
            }
            arr->as_array().push_back(Value::object(
                {{"url", Value(*sub_url)}, {"ext", Value("ttml")}}));
        }
    }
    info.set("subtitles", subtitles);
    info.set("is_live", Value(is_live));
    return info;
IE_END

IE_CLASS(TVPVODSeriesIE, "TVPVODSeries",
         R"RE(https?://vod\.tvp\.pl/[a-z\d-]+,\d+/[a-z\d-]+-odcinki,(?P<id>\d+)(?:\?[^#]+)?(?:#.+)?$)RE")
    std::string playlist_id = match_id(url).value_or("");
    Value metadata =
        tvp_vod_call_api(ctx, "vods/serials/" + playlist_id, playlist_id);
    Value seasons = tvp_vod_call_api(
        ctx, "vods/serials/" + playlist_id + "/seasons", playlist_id);
    // Python _entries is a generator; materialized eagerly here.
    Value entries = Value::array({});
    if (seasons.is_array()) {
        for (const Value& season : seasons.as_array()) {
            std::string season_id = jstr_or_num(season, "id").value_or("");
            Value episodes = tvp_vod_call_api(
                ctx,
                "vods/serials/" + playlist_id + "/seasons/" + season_id +
                    "/episodes",
                playlist_id);
            if (episodes.is_array()) {
                for (const Value& episode : episodes.as_array())
                    entries.as_array().push_back(tvp_vod_parse_video(episode));
            }
        }
    }
    Value extra = Value::object({});
    const Value* main_category = jget(metadata, "mainCategory");
    Value categories = Value::array({});
    categories.as_array().push_back(
        main_category ? raw_or_null(jget(*main_category, "name")) : Value());
    extra.set("categories", categories);
    extra.set("age_limit", ll_or_null(trav_int(jget(metadata, "rating"))));
    // Python: clean_html(traverse_obj(metadata, ('description', 'lead'),
    // expected_type=strip_or_none)) — the tuple is a path, so this only
    // yields a value when description is an object with a lead string.
    std::optional<std::string> description;
    const Value* desc_obj = jget(metadata, "description");
    if (desc_obj && desc_obj->is_object()) {
        if (const Value* lead = jget(*desc_obj, "lead"))
            description = clean_html(strip_or_none(*lead));
    }
    std::optional<std::string> title;
    if (const Value* t = jget(metadata, "title")) title = strip_or_none(*t);
    return playlist_result(entries, playlist_id, title, description, false,
                           extra);
IE_END

IE_CLASS(TVPStreamIE, "TVPStream",
         R"RE((?:tvpstream:|https?://(?:tvpstream\.vod|stream)\.tvp\.pl/(?:\?(?:[^&]+[&;])*channel_id=)?)(?P<id>\d*))RE")
    std::string channel_id = match_id(url).value_or("");
    std::string channel_url =
        proto_relative_url("//stream.tvp.pl/?channel_id=" + channel_id);
    auto webpage = ctx.webpage(channel_url,
                               channel_id.empty() ? std::string("default")
                                                  : channel_id,
                               true,
                               std::string("Downloading channel webpage"));
    if (!webpage) throw ExtractorError("Unable to download channel webpage");
    Value channels = search_json(R"RE(window\.__channels\s*=)RE", *webpage,
                                 "channel list", channel_id, "",
                                 R"RE(\[\s*{(?s:.+)}\s*])RE", true,
                                 std::nullopt, nullptr, ctx.warn);
    const Value* channel = nullptr;
    if (channels.is_array() && !channels.as_array().empty()) {
        if (channel_id.empty()) {
            channel = &channels.as_array()[0];
        } else {
            for (const Value& c : channels.as_array()) {
                if (jstr_or_num(c, "id").value_or("") == channel_id) {
                    channel = &c;
                    break;
                }
            }
        }
    }
    if (!channel) throw ExtractorError("Unable to extract channel");
    const Value* audition = nullptr;
    const Value* items = jget(*channel, "items");
    if (items && items->is_array()) {
        for (const Value& item : items->as_array()) {
            const Value* live = jget(item, "is_live");
            if (live && live->is_bool() && live->as_bool()) {
                audition = &item;
                break;
            }
        }
    }
    if (!audition) throw ExtractorError("Unable to extract live audition");
    Value info = Value::object({});
    info.set("_type", Value("url_transparent"));
    if (channel_id.empty())
        info.set("id", raw_or_null(jget(*channel, "id")));
    else
        info.set("id", Value(channel_id));
    info.set("url",
             Value("tvp:" + jstr_or_num(*audition, "video_id").value_or("")));
    info.set("title", raw_or_null(jget(*audition, "title")));
    info.set("alt_title", raw_or_null(jget(*channel, "title")));
    info.set("is_live", Value(true));
    info.set("ie_key", Value("TVPEmbed"));
    return info;
IE_END

IE_CLASS(TVPEmbedIE, "TVPEmbed",
         R"RE((?:tvp:|https?://(?:[^/]+\.)?(?:tvp(?:parlament)?\.pl|tvp\.info|tvpworld\.com|swipeto\.pl)/(?:sess/(?:tvplayer\.php\?.*?object_id|TVPlayer2/(?:embed|api)\.php\?.*[Ii][Dd])|shared/details\.php\?.*?object_id)=)(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    // Python picks a random callback name from a fixed list (any valid
    // JS function name works); a fixed neutral name is used here.
    const std::string callback = "tvp_callback";
    auto webpage = ctx.webpage(
        "https://www.tvp.pl/sess/TVPlayer2/api.php?id=" + video_id +
            "&@method=getTvpConfig&@callback=" + callback,
        video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    // stripping JSONP padding: webpage[15 + len(callback):-3]
    size_t prefix = 15 + callback.size();
    if (webpage->size() < prefix + 3)
        throw ExtractorError("unexpected JSON error");
    std::string datastr =
        webpage->substr(prefix, webpage->size() - prefix - 3);
    if (starts_with(datastr, "null,")) {
        auto error = parse_json_ie(datastr.substr(5), video_id, nullptr,
                                   false, "", false, ctx.warn);
        std::optional<std::string> error_desc;
        if (error && error->is_array() && !error->as_array().empty())
            error_desc = jstr(error->as_array()[0], "desc");
        if (error_desc && *error_desc == "Obiekt wymaga płatności")
            throw ExtractorError(
                "Video requires payment and log-in, but log-in is not "
                "implemented");
        throw ExtractorError(error_desc.value_or("unexpected JSON error"));
    }
    auto parsed = parse_json_ie(datastr, video_id, nullptr, true, "", false,
                                ctx.warn);
    if (!parsed) throw ExtractorError("Unable to parse JSON");
    const Value* content = jget(*parsed, "content");
    if (!content) throw ExtractorError("Unable to extract content");
    const Value* info_ptr = jget(*content, "info");
    Value empty_obj = Value::object({});
    const Value& info = info_ptr ? *info_ptr : empty_obj;
    std::optional<bool> is_live;
    if (const Value* live = jget(info, "isLive")) is_live = live->truthy();

    if (const Value* geo = jget(info, "isGeoBlocked")) {
        if (geo->truthy()) {
            // raise_geo_restricted(countries=['PL'])
            throw GeoRestrictedError(
                "This video is not available from your location due to "
                "geo restriction",
                {"PL"});
        }
    }

    Value formats = Value::array({});
    const Value* files = jget(*content, "files");
    if (files && files->is_array()) {
        for (const Value& file : files->as_array()) {
            auto video_url = trav_url(jget(file, "url"));
            if (!video_url) continue;
            auto ext = determine_ext(*video_url, std::nullopt);
            if (ext && *ext == "m3u8") {
                M3u8Opts o;
                o.m3u8_id = std::string("hls");
                o.fatal = false;
                o.live = is_live.value_or(false);
                for (auto& f : ctx.m3u8_formats(*video_url, video_id, o))
                    formats.as_array().push_back(f);
            } else if (ext && *ext == "mpd") {
                if (is_live.value_or(false)) continue;
                ManifestOpts o;
                o.mpd_id = std::string("dash");
                o.fatal = false;
                for (auto& f : ctx.mpd_formats(*video_url, video_id, o))
                    formats.as_array().push_back(f);
            } else if (ext && *ext == "f4m") {
                ManifestOpts o;
                o.f4m_id = std::string("hds");
                o.fatal = false;
                for (auto& f : ctx.f4m_formats(*video_url, video_id, o))
                    formats.as_array().push_back(f);
            } else if (video_url->size() >= 13 &&
                       video_url->substr(video_url->size() - 13) ==
                           ".ism/manifest") {
                ManifestOpts o;
                o.ism_id = std::string("mss");
                o.fatal = false;
                for (auto& f : ctx.ism_formats(*video_url, video_id, o))
                    formats.as_array().push_back(f);
            } else {
                const Value* quality = jget(file, "quality");
                auto qint = [&](const char* key, double scale = 1) {
                    if (!quality) return std::optional<long long>();
                    const Value* v = jget(*quality, key);
                    if (!v) return std::optional<long long>();
                    return int_or_none(*v, scale);
                };
                Value fmt = Value::object({});
                fmt.set("format_id", Value("direct"));
                fmt.set("url", Value(*video_url));
                if (ext)
                    fmt.set("ext", Value(*ext));
                else
                    fmt.set("ext", raw_or_null(jget(file, "type")));
                fmt.set("fps", ll_or_null(qint("fps")));
                fmt.set("tbr", ll_or_null(qint("bitrate", 1000)));
                fmt.set("width", ll_or_null(qint("width")));
                fmt.set("height", ll_or_null(qint("height")));
                formats.as_array().push_back(fmt);
            }
        }
    }

    const Value* title = dict_get(info, {"subtitle", "title", "seoTitle"});
    const Value* description =
        dict_get(info, {"description", "seoDescription"});
    Value thumbnails = Value::array({});
    const Value* posters = jget(*content, "posters");
    if (posters && posters->is_array()) {
        for (const Value& thumb : posters->as_array()) {
            auto thumb_url = jstr(thumb, "src");
            if (!thumb_url || contains(*thumb_url, "{width}") ||
                contains(*thumb_url, "{height}"))
                continue;
            Value t = Value::object({});
            t.set("url", Value(*thumb_url));
            t.set("width", raw_or_null(jget(thumb, "width")));
            t.set("height", raw_or_null(jget(thumb, "height")));
            thumbnails.as_array().push_back(t);
        }
    }
    std::optional<long long> age_limit;
    const Value* age_group = jget(info, "ageGroup");
    if (age_group) {
        if (const Value* min_age = jget(*age_group, "minAge"))
            age_limit = int_or_none(*min_age);
    }
    if (age_limit && *age_limit == 1) age_limit = 0;
    std::optional<long long> duration;
    if (!is_live.value_or(false)) {
        if (const Value* d = jget(info, "duration"))
            duration = int_or_none(*d);
    }

    Value subtitles = Value::object({});
    const Value* subs = jget(*content, "subtitles");
    if (subs && subs->is_array()) {
        for (const Value& sub : subs->as_array()) {
            auto sub_url = jstr(sub, "url");
            if (!sub_url || sub_url->empty()) continue;
            // Python: subtitles.setdefault(sub['lang'], ...)
            std::string lang = jstr(sub, "lang").value_or("und");
            Value* arr = subtitles.find(lang);
            if (!arr) {
                subtitles.set(lang, Value::array({}));
                arr = subtitles.find(lang);
            }
            Value entry = Value::object({});
            entry.set("url", Value(*sub_url));
            entry.set("ext", raw_or_null(jget(sub, "type")));
            arr->as_array().push_back(entry);
        }
    }

    Value info_dict = Value::object({});
    info_dict.set("id", Value(video_id));
    info_dict.set("title", raw_or_null(title));
    info_dict.set("description", raw_or_null(description));
    info_dict.set("thumbnails", thumbnails);
    info_dict.set("age_limit", ll_or_null(age_limit));
    info_dict.set("is_live",
                  is_live ? Value(*is_live) : Value());
    info_dict.set("duration", ll_or_null(duration));
    info_dict.set("formats", formats);
    info_dict.set("subtitles", subtitles);

    if (jstr(info, "vortalName").value_or("") == "vod") {
        auto py_str = [](const Value* v) {
            if (!v || v->is_null()) return std::string("None");
            if (v->is_string()) return v->as_string();
            return str_or_none(*v).value_or("None");
        };
        info_dict.set("title", Value(py_str(jget(info, "title")) + ", " +
                                     py_str(jget(info, "subtitle"))));
        info_dict.set("series", raw_or_null(jget(info, "title")));
        info_dict.set("season", raw_or_null(jget(info, "season")));
        info_dict.set("episode_number", raw_or_null(jget(info, "episode")));
    }
    return info_dict;
IE_END

// TVPIE._extract_vue_video.
Value tvp_extract_vue_video(ExtractContext& ctx, const Value& video_data_in,
                            const std::optional<std::string>& page_id) {
    const Value& video_data = video_data_in;
    Value thumbnails = Value::array({});
    const Value* image = jget(video_data, "image");
    if (image && image->truthy()) {
        std::vector<Value> thumbs =
            image->is_array() ? image->as_array() : std::vector<Value>{*image};
        for (const Value& thumb : thumbs) {
            const Value* u = jget(thumb, "url");
            if (!u) continue;
            if (auto s = str_or_none(*u))
                thumbnails.as_array().push_back(
                    Value::object({{"url", Value(*s)}}));
        }
    }
    bool is_website = jstr(video_data, "type").value_or("") == "website";
    const Value* raw_id = jget(video_data, "_id");
    std::optional<std::string> id_str;
    if (raw_id && raw_id->truthy()) id_str = str_or_none(*raw_id);
    if (!id_str) id_str = page_id;
    std::string url;
    if (is_website) {
        url = jstr(video_data, "url").value_or("");
    } else {
        // Python: 'tvp:' + str_or_none(...) raises TypeError on None.
        if (!id_str) throw ExtractorError("Unable to extract video id");
        url = "tvp:" + *id_str;
    }
    Value info = Value::object({});
    info.set("_type", Value("url_transparent"));
    info.set("id", str_or_null(id_str));
    info.set("url", Value(url));
    info.set("ie_key", Value(is_website ? "TVP" : "TVPEmbed"));
    const Value* title = jget(video_data, "title");
    info.set("title", title ? str_or_null(str_or_none(*title)) : Value());
    const Value* lead = jget(video_data, "lead");
    info.set("description", lead ? str_or_null(str_or_none(*lead)) : Value());
    info.set("timestamp",
             ll_or_null(trav_int(jget(video_data, "release_date_long"))));
    info.set("duration", ll_or_null(trav_int(jget(video_data, "duration"))));
    info.set("thumbnails", thumbnails);
    (void)ctx;
    return info;
}

// TVPIE._parse_vue_website_data. Python's _search_regex is fatal here
// (no default), so a missing blob raises RegexNotFoundError.
Value tvp_parse_vue_website_data(ExtractContext& ctx,
                                 const std::string& webpage,
                                 const std::string& page_id) {
    std::string website_data = rx_fatal(
        ctx,
        {R"RE(window\.__(?:website|directory)Data\s*=\s*({(?:.|\s)+?});)RE"},
        webpage, "website data");
    auto parsed = parse_json_ie(
        website_data, page_id,
        [](const std::string& s) { return js_to_json(s); }, true, "", false,
        ctx.warn);
    if (!parsed) throw ExtractorError("Unable to parse website data");
    return *parsed;
}

// Deviation: Python's (?!\d+/) lookahead in the path-segment
// repetition is dropped (PyRegex has no lookahead). TVPVODSeriesIE,
// TVPVODVideoIE, TVPStreamIE and TVPEmbedIE are registered first.
IE_CLASS(TVPIE, "TVP",
         R"RE(https?://(?:[^/]+\.)?(?:tvp(?:parlament)?\.(?:pl|info)|tvpworld\.com|swipeto\.pl)/(?:[^/]+/)*(?P<id>\d+)(?:[/?#]|$))RE")
    std::string page_id = match_id(url).value_or("");
    auto resp = request_webpage(ctx.fetch, url, page_id);
    if (!resp) throw ExtractorError("Unable to download webpage");
    const std::string& webpage = resp->content;

    // The URL may redirect to a VOD.
    {
        TVPVODSeriesIE series_ie;
        if (series_ie.suitable(resp->final_url))
            return url_result(resp->final_url, std::string("TVPVODSeries"),
                              page_id);
        TVPVODVideoIE video_ie;
        if (video_ie.suitable(resp->final_url))
            return url_result(resp->final_url, std::string("TVPVODVideo"),
                              page_id);
    }

    if (rx_opt(ctx,
               {R"RE(window\.__(?:video|news|website|directory)Data\s*=)RE"},
               webpage, "vue data")) {
        // _handle_vuejs_page
        auto video_data_str = rx_opt(
            ctx,
            {R"RE(window\.__(?:news|video)Data\s*=\s*({(?:.|\s)+?})\s*;)RE"},
            webpage, "video data");
        if (video_data_str) {
            auto parsed = parse_json_ie(
                *video_data_str, page_id,
                [](const std::string& s) { return js_to_json(s); }, true, "",
                false, ctx.warn);
            if (!parsed) throw ExtractorError("Unable to parse video data");
            return tvp_extract_vue_video(ctx, *parsed, page_id);
        }
        Value website_data =
            tvp_parse_vue_website_data(ctx, webpage, page_id);
        // _vuejs_entries (generator in Python; materialized eagerly)
        Value entries = Value::array({});
        auto extract_videos = [&](const Value& wd) {
            if (const Value* latest = jget(wd, "latestVideo")) {
                if (latest->truthy())
                    entries.as_array().push_back(
                        tvp_extract_vue_video(ctx, *latest, std::nullopt));
            }
            for (const char* key : {"videos", "items"}) {
                const Value* list = jget(wd, key);
                if (list && list->is_array()) {
                    for (const Value& video : list->as_array())
                        entries.as_array().push_back(tvp_extract_vue_video(
                            ctx, video, std::nullopt));
                }
            }
        };
        extract_videos(website_data);
        auto total = trav_int(jget(website_data, "items_total_count"));
        auto per_page = trav_int(jget(website_data, "items_per_page"));
        if (total && per_page && *total > *per_page) {
            for (long long page = 2;; ++page) {
                auto page_webpage = ctx.webpage(
                    url, page_id, true,
                    std::string("Downloading page #") +
                        std::to_string(page),
                    {{"page", std::to_string(page)}});
                if (!page_webpage)
                    throw ExtractorError("Unable to download webpage");
                Value page_data =
                    tvp_parse_vue_website_data(ctx, *page_webpage, page_id);
                const Value* videos = jget(page_data, "videos");
                const Value* items = jget(page_data, "items");
                bool has_videos = videos && videos->truthy();
                bool has_items = items && items->truthy();
                if (!has_videos && !has_items) break;
                extract_videos(page_data);
            }
        }
        Value info = Value::object({});
        info.set("_type", Value("playlist"));
        info.set("id", Value(page_id));
        const Value* title = jget(website_data, "title");
        info.set("title", title ? str_or_null(str_or_none(*title)) : Value());
        const Value* lead = jget(website_data, "lead");
        info.set("description",
                 lead ? str_or_null(str_or_none(*lead)) : Value());
        info.set("entries", entries);
        return info;
    }

    // classic server-side rendered sites
    std::string video_id =
        rx_opt(ctx,
               {R"RE(<iframe[^>]+src="[^"]*?embed\.php\?(?:[^&]+&)*ID=(\d+))RE",
                R"RE(<iframe[^>]+src="[^"]*?object_id=(\d+))RE",
                R"RE(object_id\s*:\s*'(\d+)')RE",
                R"RE(data-video-id="(\d+)")RE",
                R"RE(<script>\s*tvpabc\.video\.init\(\s*\d+,\s*(\d+)\s*\)\s*</script>)RE"},
               webpage, "video id")
            .value_or(page_id);
    std::optional<std::string> description =
        og_search_description(webpage, nonfatal_opts(ctx));
    if (!description && contains(webpage, "//s.tvp.pl/files/portal/v")) {
        description = html_search_meta({"description"}, webpage,
                                       std::nullopt, nonfatal_opts(ctx));
    }
    Value info = Value::object({});
    info.set("_type", Value("url_transparent"));
    info.set("url", Value("tvp:" + video_id));
    info.set("description", str_or_null(description));
    info.set("thumbnail",
             str_or_null(og_search_thumbnail(webpage, nonfatal_opts(ctx))));
    info.set("ie_key", Value("TVPEmbed"));
    return info;
IE_END

// =====================================================================
// telequebec.py (TeleQuebecBaseIE helper)
// =====================================================================

// TeleQuebecBaseIE._brightcove_result.
Value tq_brightcove_result(const std::string& brightcove_id,
                           const std::string& player_id,
                           const std::string& account_id = "6150020952001") {
    Value smuggled = Value::object({});
    smuggled.set("geo_countries", Value::array({Value("CA")}));
    Value info = Value::object({});
    info.set("_type", Value("url_transparent"));
    info.set("url", Value(smuggle_url(
                        "http://players.brightcove.net/" + account_id + "/" +
                            player_id + "_default/index.html?videoId=" +
                            brightcove_id,
                        smuggled)));
    info.set("ie_key", Value("BrightcoveNew"));
    return info;
}

IE_CLASS(TeleQuebecIE, "TeleQuebec",
         R"RE(https?://(?:zonevideo\.telequebec\.tv/media|coucou\.telequebec\.tv/videos)/(?P<id>\d+))RE")
    std::string media_id = match_id(url).value_or("");
    auto doc = ctx.json(
        "https://mnmedias.api.telequebec.tv/api/v3/media/" + media_id,
        media_id);
    if (!doc) throw ExtractorError("Unable to download media info");
    const Value* media = jget(*doc, "media");
    if (!media) throw ExtractorError("Unable to extract media info");
    std::optional<std::string> source_id;
    const Value* stream_infos = jget(*media, "streamInfos");
    if (stream_infos && stream_infos->is_array()) {
        for (const Value& source_info : stream_infos->as_array()) {
            if (jstr(source_info, "source").value_or("") == "Brightcove") {
                source_id = jstr_or_num(source_info, "sourceId");
                break;
            }
        }
    }
    if (!source_id) throw ExtractorError("Unable to extract Brightcove id");
    Value info = tq_brightcove_result(*source_id, "22gPKdt7f");
    const Value* product = jget(*media, "product");
    Value empty_obj = Value::object({});
    const Value& product_v =
        (product && product->truthy()) ? *product : empty_obj;
    const Value* season = jget(product_v, "season");
    const Value& season_v =
        (season && season->truthy()) ? *season : empty_obj;
    std::optional<std::string> description;
    const Value* descriptions = jget(*media, "descriptions");
    if (descriptions && descriptions->is_array() &&
        !descriptions->as_array().empty()) {
        // try_get(media, lambda x: x['descriptions'][-1]['text'], str)
        description = trav_str(
            jget(descriptions->as_array().back(), "text"));
    }
    info.set("description", str_or_null(description));
    const Value* serie = jget(season_v, "serie");
    info.set("series",
             serie ? raw_or_null(jget(*serie, "titre")) : Value());
    info.set("season", raw_or_null(jget(season_v, "name")));
    info.set("season_number",
             ll_or_null(trav_int(jget(season_v, "seasonNo"))));
    info.set("episode", raw_or_null(jget(product_v, "titre")));
    info.set("episode_number",
             ll_or_null(trav_int(jget(product_v, "episodeNo"))));
    return info;
IE_END

IE_CLASS(TeleQuebecSquatIE, "TeleQuebecSquat",
         R"RE(https?://squat\.telequebec\.tv/videos/(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto video = ctx.json(
        "https://squat.api.telequebec.tv/v1/videos/" + video_id, video_id);
    if (!video) throw ExtractorError("Unable to download video info");
    std::string media_id = jstr_or_num(*video, "sourceId").value_or("");
    std::optional<long long> timestamp;
    if (auto date = jstr(*video, "datePublication"))
        timestamp = unified_timestamp(*date);
    Value info = Value::object({});
    info.set("_type", Value("url_transparent"));
    info.set("url", Value("http://zonevideo.telequebec.tv/media/" + media_id));
    info.set("ie_key", Value("TeleQuebec"));
    info.set("id", raw_or_null(jget(*video, "sourceId")));
    info.set("title", raw_or_null(jget(*video, "titre")));
    info.set("description", raw_or_null(jget(*video, "description")));
    info.set("timestamp", ll_or_null(timestamp));
    info.set("series", raw_or_null(jget(*video, "container")));
    info.set("season", raw_or_null(jget(*video, "saison")));
    info.set("season_number", ll_or_null(trav_int(jget(*video, "noSaison"))));
    info.set("episode_number", ll_or_null(trav_int(jget(*video, "episode"))));
    return info;
IE_END

// Registered last among the TeleQuebec extractors: the
// (?:www\.)?telequebec.tv/ alternative is very broad.
IE_CLASS(TeleQuebecEmissionIE, "TeleQuebecEmission",
         R"RE(https?://(?:[^/]+\.telequebec\.tv/emissions/|(?:www\.)?telequebec\.tv/)(?P<id>[^?#&]+))RE")
    std::string display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string media_id =
        rx_fatal(ctx, {R"RE(mediaId\s*:\s*(\d+))RE"}, *webpage, "media id");
    return url_result("http://zonevideo.telequebec.tv/media/" + media_id,
                      std::string("TeleQuebec"));
IE_END

IE_CLASS(TeleQuebecLiveIE, "TeleQuebecLive",
         R"RE(https?://zonevideo\.telequebec\.tv/(?P<id>endirect))RE")
    return tq_brightcove_result("6159095684001", "skCsmi2Uw");
IE_END

IE_CLASS(TeleQuebecVideoIE, "TeleQuebecVideo",
         R"RE(https?://video\.telequebec\.tv/player(?:-live)?/(?P<id>\d+))RE")
    std::string asset_id = match_id(url).value_or("");
    auto call_api = [&](const std::string& path) -> Value {
        auto doc = ctx.json(
            "http://beacon.playback.api.brightcove.com/telequebec/api/"
            "assets/" +
                path,
            asset_id, true, std::nullopt,
            {{"device_layout", "web"}, {"device_type", "web"}});
        if (!doc) throw ExtractorError("Unable to download asset info");
        const Value* data = jget(*doc, "data");
        return data ? *data : Value::object({});
    };
    Value asset_data = call_api(asset_id);
    const Value* asset = jget(asset_data, "asset");
    if (!asset) throw ExtractorError("Unable to extract asset");
    std::string stream_id;
    const Value* streams = jget(*asset, "streams");
    if (streams && streams->is_array() && !streams->as_array().empty())
        stream_id = jstr_or_num(streams->as_array()[0], "id").value_or("");
    Value stream_data = call_api(asset_id + "/streams/" + stream_id);
    const Value* stream = jget(stream_data, "stream");
    if (!stream) throw ExtractorError("Unable to extract stream");
    std::string stream_url = jstr_or_num(*stream, "url").value_or("");
    std::string account_id = "6101674910001";
    const Value* provider = jget(*stream, "video_provider_details");
    if (provider) {
        if (auto acc = jstr_or_num(*provider, "account_id"))
            account_id = *acc;
    }
    Value info = tq_brightcove_result(stream_url, "default", account_id);
    const Value* description = dict_get(
        *asset, {"long_description", "short_description"});
    info.set("description", raw_or_null(description));
    info.set("series", raw_or_null(jget(*asset, "series_original_name")));
    info.set("season_number",
             ll_or_null(trav_int(jget(*asset, "season_number"))));
    info.set("episode", raw_or_null(jget(*asset, "original_name")));
    info.set("episode_number",
             ll_or_null(trav_int(jget(*asset, "episode_number"))));
    return info;
IE_END

}  // namespace

void register_final47_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Live before ALaCarta: the dropped (?!directo) lookahead would
    // otherwise swallow directo URLs (see RTVEALaCartaIE).
    out.push_back(std::make_shared<RTVELiveIE>());
    out.push_back(std::make_shared<RTVEALaCartaIE>());
    out.push_back(std::make_shared<RTVEAudioIE>());
    out.push_back(std::make_shared<RTVETelevisionIE>());
    out.push_back(std::make_shared<RTVEProgramIE>());
    // Series before Video (dropped lookbehind, see TVPVODVideoIE);
    // VOD/Stream/Embed before TVP (its pattern is the broadest).
    out.push_back(std::make_shared<TVPVODSeriesIE>());
    out.push_back(std::make_shared<TVPVODVideoIE>());
    out.push_back(std::make_shared<TVPStreamIE>());
    out.push_back(std::make_shared<TVPEmbedIE>());
    out.push_back(std::make_shared<TVPIE>());
    out.push_back(std::make_shared<TeleQuebecLiveIE>());
    out.push_back(std::make_shared<TeleQuebecIE>());
    out.push_back(std::make_shared<TeleQuebecSquatIE>());
    out.push_back(std::make_shared<TeleQuebecVideoIE>());
    // Emission last: its www.telequebec.tv alternative is very broad.
    out.push_back(std::make_shared<TeleQuebecEmissionIE>());
}

}  // namespace ytdlp
