// Site extractors, group 64. See extractors_group64.hpp.
#include "extractors_group64.hpp"

#include <algorithm>
#include <cctype>
#include <ctime>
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

// Deviations: MediaStream geo check kept, WinSports json-ld title
// reduced to og:title; Le geo headers omitted, m3u8 decryption kept.

std::optional<std::string> query_param(const std::string& url,
                                       const std::string& key) {
    return rx_opt({R"RE([?&])RE" + key + R"RE(=([^&#]+))RE"}, url, key);
}
Value merge_subs(Value target, const Value& subs) {
    if (subs.is_object())
        for (auto& kv : subs.as_object()) {
            Value::Array list;
            const Value* cur = target.find(kv.first);
            if (cur && cur->is_array()) list = cur->as_array();
            if (kv.second.is_array())
                for (auto& e : kv.second.as_array()) list.push_back(e);
            target.set(kv.first, Value(list));
        }
    return target;
}
// ---- redbulltv.py ----
// RedBull negative lookahead dropped (std::regex); AP-/rrn: URLs are
// claimed by RedBullTV/RedBullTVRrnContent registered earlier.
Value redbull_extract_info(ExtractContext& ctx, const std::string& video_id) {
    auto session = ctx.json("https://api.redbull.tv/v3/session", video_id,
                            true, std::nullopt,
                            {{"category", "personal_computer"},
                             {"os_family", "http"}});
    Value session_v = session.value_or(Value::object({}));
    if (jstr(session_v, "code").value_or("") == "error")
        throw ExtractorError("RedBullTV said: " +
                             jstr(session_v, "message").value_or(""));
    std::string token = jstr(session_v, "token").value_or("");
    auto video = ctx.json("https://api.redbull.tv/v3/products/" + video_id,
                          video_id, true, std::nullopt, {},
                          {{"Authorization", token}});
    Value video_v = video.value_or(Value::object({}));
    std::string title = jstr(video_v, "title").value_or("");
    size_t b = title.find_first_not_of(" \t\n");
    size_t e = title.find_last_not_of(" \t\n");
    if (b != std::string::npos) title = title.substr(b, e - b + 1);
    M3u8Opts o;
    o.ext = std::string("mp4");
    o.m3u8_id = std::string("hls");
    auto [formats, subtitles] = ctx.m3u8_formats_and_subtitles(
        "https://dms.redbull.tv/v3/" + video_id + "/" + token +
            "/playlist.m3u8",
        video_id, o);
    const Value* resources = jget(video_v, "resources");
    if (resources && resources->is_array())
        for (auto& r : resources->as_array()) {
            if (!r.is_string()) continue;
            std::string resource = r.as_string();
            if (resource.rfind("closed_caption_", 0) != 0) continue;
            std::vector<std::string> parts;
            std::string rest = resource;
            while (true) {
                auto pos = rest.find('_');
                parts.push_back(rest.substr(0, pos));
                if (pos == std::string::npos) break;
                rest = rest.substr(pos + 1);
            }
            if (parts.size() > 2 && !parts[2].empty()) {
                Value entry = Value::object({});
                entry.set("url", Value("https://resources.redbull.tv/" +
                                       video_id + "/" + resource));
                entry.set("ext", Value(parts[2]));
                Value::Array list;
                const Value* cur = subtitles.find("en");
                if (cur && cur->is_array()) list = cur->as_array();
                list.push_back(entry);
                subtitles.set("en", Value(list));
            }
        }
    auto subheading = jstr(video_v, "subheading");
    if (subheading && !subheading->empty())
        title += " - " + *subheading;
    auto desc = jstr(video_v, "long_description");
    if (!desc || desc->empty()) desc = jstr(video_v, "short_description");
    const Value* dur = jget(video_v, "duration");
    auto duration = dur ? float_or_none(*dur, 1000) : std::nullopt;
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("title", Value(title));
    info.set("description", str_or_null(desc));
    info.set("duration", duration ? Value(*duration) : Value());
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    return info;
}
IE_CLASS(RedBullTVIE, "RedBullTV",
         R"RE(https?://(?:www\.)?redbull(?:\.tv|\.com(?:/[^/]+)?(?:/tv)?)(?:/events/[^/]+)?/(?:videos?|live|(?:film|episode)s)/(?P<id>AP-\w+))RE")
    return redbull_extract_info(ctx, match_id(url).value_or(""));
IE_END

IE_CLASS(RedBullEmbedIE, "RedBullEmbed",
         R"RE(https?://(?:www\.)?redbull\.com/embed/(?P<id>rrn:content:[^:]+:[\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12}:[a-z]{2}-[A-Z]{2,3}))RE")
    std::string rrn_id = match_id(url).value_or("");
    std::string query =
        "{\n  resource(id: \"" + rrn_id +
        "\", enforceGeoBlocking: false) {\n    ... on LiveVideo {\n"
        "      videoEssence {\n        attributes\n      }\n    }\n"
        "    ... on VideoResource {\n      videoEssence {\n"
        "        attributes\n      }\n    }\n  }\n}";
    auto resp = ctx.json(
        "https://edge-graphql.crepo-production.redbullaws.com/v1/graphql",
        rrn_id, true, std::nullopt, {{"query", query}},
        {{"Accept", "application/json"},
         {"API-KEY", "e90a1ff11335423998b100c929ecc866"}});
    std::string asset_id;
    if (resp) {
        const Value* data = jget(*resp, "data");
        const Value* resource = data ? jget(*data, "resource") : nullptr;
        const Value* essence =
            resource ? jget(*resource, "videoEssence") : nullptr;
        const Value* attrs = essence ? jget(*essence, "attributes") : nullptr;
        if (attrs) asset_id = jstr(*attrs, "assetId").value_or("");
    }
    if (asset_id.empty()) throw ExtractorError("Unable to extract assetId");
    return redbull_extract_info(ctx, asset_id);
IE_END

IE_CLASS(RedBullTVRrnContentIE, "RedBullTVRrnContent",
         R"RE(https?://(?:www\.)?redbull\.com/(?P<region>[a-z]{2,3})-(?P<lang>[a-z]{2})/tv/(?:video|live|film)/(?P<id>rrn:content:[^:]+:[\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12}))RE")
    auto [named, groups] = match_valid_url(url);
    std::string region = named["region"];
    for (auto& c : region) c = std::toupper(static_cast<unsigned char>(c));
    std::string rrn_id = named["id"] + ":" + named["lang"] + "-" + region;
    return url_result("https://www.redbull.com/embed/" + rrn_id,
                      std::string("RedBullEmbed"), rrn_id);
IE_END

IE_CLASS(RedBullIE, "RedBull",
         R"RE(https?://(?:www\.)?redbull\.com/(?P<region>[a-z]{2,3})-(?P<lang>[a-z]{2})/(?P<type>(?:episode|film|(?:(?:recap|trailer)-)?video)s|live)/(?P<id>[^/?#&]+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string region = named["region"], lang = named["lang"];
    std::string filter_type = named["type"], display_id = named["id"];
    if (filter_type == "episodes") filter_type = "episode-videos";
    else if (filter_type == "live") filter_type = "live-videos";
    std::string region_up = region;
    for (auto& c : region_up) c = std::toupper(static_cast<unsigned char>(c));
    std::vector<std::string> regions{region_up};
    if (region != "int") {
        for (auto& lat : {"ar", "bo", "car", "cl", "co", "mx", "pe"})
            if (region == lat) regions.push_back("LAT");
        for (auto& l : {"de", "en", "es", "fr"})
            if (lang == l) regions.push_back("INT");
    }
    std::string locale;
    for (size_t i = 0; i < regions.size(); ++i) {
        if (i) locale += ">";
        locale += lang + "-" + regions[i];
    }
    auto resp = ctx.json(
        "https://www.redbull.com/v3/api/graphql/v1/v3/query/" + locale,
        display_id, true, std::nullopt,
        {{"filter[type]", filter_type},
         {"filter[uriSlug]", display_id},
         {"rb3Schema", "v1:hero"}});
    std::string rrn_id;
    if (resp) {
        const Value* data = jget(*resp, "data");
        if (data) rrn_id = jstr(*data, "id").value_or("");
    }
    if (rrn_id.empty()) throw ExtractorError("Unable to extract rrn id");
    return url_result("https://www.redbull.com/embed/" + rrn_id,
                      std::string("RedBullEmbed"), rrn_id);
IE_END

// ---- mediastream.py ----
std::vector<std::string> mediastream_urls(const std::string& webpage) {
    std::vector<std::string> out;
    for (auto& vid : find_all(
             R"RE(<script[^>]+>[^>]*playerMdStream\.mdstreamVideo\(\s*['"](\w+))RE",
             webpage))
        out.push_back("https://mdstrm.com/embed/" + vid);
    for (auto& u : find_all(
             R"RE(<iframe[^>]+\bsrc="(https?://mdstrm\.com/(?:embed|live-stream)/\w+))RE",
             webpage))
        out.push_back(u);
    for (auto& vid : find_all(
             R"RE(data-video-id="(\w+)")RE", webpage))
        out.push_back("https://mdstrm.com/embed/" + vid);
    return out;
}
IE_CLASS(MediaStreamIE, "MediaStream",
         R"RE(https?://mdstrm\.com/(?:embed|live-stream)/(?P<id>\w+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    for (auto& message :
         {"Debido a tu ubicación no puedes ver el contenido",
          "You are not allowed to watch this video: Geo Fencing Restriction",
          "Este contenido no está disponible en tu zona geográfica.",
          "El contenido sólo está disponible dentro de"})
        if (webpage->find(message) != std::string::npos)
            throw ExtractorError("This video is geo restricted");
    Value player_config = search_json(R"RE(window\.MDSTRM\.OPTIONS\s*=)RE",
                                      webpage, "metadata", video_id);
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    const Value* src = jget(player_config, "src");
    if (src && src->is_object())
        for (auto& kv : src->as_object()) {
            if (!kv.second.is_string()) continue;
            std::string format_url = kv.second.as_string();
            if (kv.first == "hls") {
                std::map<std::string, std::vector<std::string>> params;
                params["at"] = {"web-app"};
                if (auto tok = query_param(url, "access_token"))
                    params["access_token"] = {*tok};
                for (auto& [name, key] :
                     std::vector<std::pair<std::string, std::string>>{
                         {"MDSTRMUID", "uid"},
                         {"MDSTRMSID", "sid"},
                         {"MDSTRMPID", "pid"},
                         {"VERSION", "av"}}) {
                    auto v = rx_opt(
                        {R"RE(window\.)RE" + name +
                         R"RE(\s*=\s*["']([^"']+)["'];)RE"},
                        *webpage, key);
                    if (v) params[key] = {*v};
                }
                M3u8Opts o;
                auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                    update_url_query(format_url, params), video_id, o);
                for (auto& f : fmts) formats.push_back(f);
                subtitles = merge_subs(subtitles, subs);
            } else if (kv.first == "mpd") {
                ManifestOpts o;
                auto [fmts, subs] =
                    ctx.mpd_formats_and_subtitles(format_url, video_id, o);
                for (auto& f : fmts) formats.push_back(f);
                subtitles = merge_subs(subtitles, subs);
            } else {
                Value f = Value::object({});
                f.set("url", Value(format_url));
                formats.push_back(f);
            }
        }
    Value info = Value::object({});
    info.set("id", Value(video_id));
    auto title = og_opt("title", *webpage);
    if (!title || title->empty()) title = jstr(player_config, "title");
    info.set("title", str_or_null(title));
    info.set("description", str_or_null(og_opt("description", *webpage)));
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    info.set("is_live",
             Value(jstr(player_config, "type").value_or("") == "live"));
    SearchOpts so;
    so.fatal = false;
    info.set("thumbnail",
             str_or_null(og_search_thumbnail(*webpage, so)));
    return info;
IE_END

IE_CLASS(WinSportsVideoIE, "WinSportsVideo",
         R"RE(https?://www\.winsports\.co/videos/(?P<id>[\w-]+))RE")
    std::string display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value data = search_json(
        R"RE(<script\s*[^>]+data-drupal-selector="drupal-settings-json">)RE",
        webpage, "data", display_id, "", R"({(?s:.+)})", false,
        Value::object({}));
    std::optional<std::string> mediastream_id;
    const Value* settings = jget(data, "settings");
    const Value* formatter =
        settings ? jget(*settings, "mediastream_formatter") : nullptr;
    if (formatter && formatter->is_object())
        for (auto& kv : formatter->as_object()) {
            mediastream_id = jstr(kv.second, "mediastream_id");
            if (!mediastream_id) mediastream_id = jstr(kv.second, "url");
            if (mediastream_id) break;
        }
    std::string mediastream_url;
    if (mediastream_id) {
        if (mediastream_id->rfind("http", 0) == 0)
            mediastream_url = *mediastream_id;
        else
            mediastream_url = "https://mdstrm.com/embed/" + *mediastream_id;
    } else {
        auto urls = mediastream_urls(*webpage);
        if (!urls.empty()) mediastream_url = urls[0];
    }
    if (mediastream_url.empty())
        throw ExtractorError("No MediaStream embed found in webpage");
    auto title = og_opt("title", *webpage);
    std::optional<std::string> clean_title;
    if (title) {
        std::string t = remove_end_str(title, "| Win Sports");
        clean_title = clean_html(t);
    }
    Value extra = Value::object({});
    extra.set("display_id", Value(display_id));
    return url_result(mediastream_url, std::string("MediaStream"),
                      display_id, clean_title, true, extra);
IE_END

// ---- faulio.py ----
std::string faulio_api_base(ExtractContext& ctx, const std::string& url,
                            const std::string& video_id) {
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value config = search_json(R"RE(window\.__NUXT__\.config=)RE", webpage,
                               "config", video_id, "", R"({(?s:.+)})", true,
                               std::nullopt,
                               [](const std::string& s) {
                                   return js_to_json(s);
                               });
    const Value* pub = jget(config, "public");
    auto base = pub ? jstr(*pub, "TRANSLATIONS_API_URL") : std::nullopt;
    if (!base) throw ExtractorError("Unable to extract API base");
    return *base;
}
std::map<std::string, std::string> faulio_headers(const std::string& url) {
    std::string origin =
        rx_opt({R"RE(https?://[^/]+)RE"}, url, "origin", "0").value_or("");
    return {{"Referer", url}, {"Origin", origin}};
}
std::string hostname_of(const std::string& url) {
    return rx_opt({R"RE(https?://([^/]+))RE"}, url, "hostname").value_or("");
}
void faulio_formats(ExtractContext& ctx, const std::optional<std::string>& hls,
                    const std::optional<std::string>& mpd,
                    const std::string& video_id, bool live,
                    std::vector<Value>& formats, Value& subtitles) {
    if (hls && url_or_none(*hls)) {
        M3u8Opts o;
        o.ext = std::string("mp4");
        o.m3u8_id = std::string("hls");
        o.fatal = false;
        auto [fmts, subs] =
            ctx.m3u8_formats_and_subtitles(*hls, video_id, o);
        for (auto& f : fmts) formats.push_back(f);
        subtitles = merge_subs(subtitles, subs);
    }
    if (mpd && url_or_none(*mpd)) {
        ManifestOpts o;
        o.mpd_id = std::string("dash");
        o.fatal = false;
        auto [fmts, subs] =
            ctx.mpd_formats_and_subtitles(*mpd, video_id, o);
        for (auto& f : fmts) formats.push_back(f);
        subtitles = merge_subs(subtitles, subs);
    }
    (void)live;
}
IE_CLASS(FaulioIE, "Faulio",
         R"RE(https?://(?:aloula\.sba\.sa|bahry\.com|maraya\.sba\.net\.ae|sat7plus\.org)/(?:(?:ar|en|fa)/)?(?:episode|media)/(?P<id>[a-zA-Z0-9-]+))RE")
    std::string video_id = match_id(url).value_or("");
    std::string api_base = faulio_api_base(ctx, url, video_id);
    auto video_info = ctx.json(api_base + "/video/" + video_id, video_id,
                               false);
    auto player_info =
        ctx.json(api_base + "/video/" + video_id + "/player", video_id);
    auto headers = faulio_headers(url);
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    std::optional<std::string> hls, mpd;
    if (player_info) {
        const Value* settings = jget(*player_info, "settings");
        const Value* protocols =
            settings ? jget(*settings, "protocols") : nullptr;
        if (protocols) {
            hls = jstr(*protocols, "hls");
            mpd = jstr(*protocols, "dash");
        }
    }
    faulio_formats(ctx, hls, mpd, video_id, false, formats, subtitles);
    Value info = Value::object({});
    info.set("id", Value(hostname_of(api_base) + "_" + video_id));
    Value block = Value::object({});
    if (video_info) {
        const Value* blocks = jget(*video_info, "blocks");
        if (blocks && blocks->is_array() && !blocks->as_array().empty())
            block = blocks->as_array()[0];
    }
    info.set("display_id", str_or_null(jstr(block, "slug")));
    info.set("title", str_or_null(jstr(block, "title")));
    info.set("episode", str_or_null(jstr(block, "title")));
    info.set("description", str_or_null(jstr(block, "description")));
    info.set("series", str_or_null(jstr(block, "program_title")));
    const Value* sn = jget(block, "season_number");
    info.set("season_number", sn ? ll_or_null(int_or_none(*sn)) : Value());
    const Value* en = jget(block, "episode");
    info.set("episode_number", en ? ll_or_null(int_or_none(*en)) : Value());
    auto image = jstr(block, "image");
    info.set("thumbnail",
             image ? str_or_null(url_or_none(*image)) : Value());
    const Value* dur = jget(block, "duration");
    const Value* total = dur ? jget(*dur, "total") : nullptr;
    info.set("duration", total ? ll_or_null(int_or_none(*total)) : Value());
    const Value* age = jget(block, "age_rating");
    info.set("age_limit", age ? ll_or_null(int_or_none(*age)) : Value());
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    Value http_headers = Value::object({});
    for (auto& kv : headers) http_headers.set(kv.first, Value(kv.second));
    info.set("http_headers", http_headers);
    return info;
IE_END

IE_CLASS(FaulioLiveIE, "FaulioLive",
         R"RE(https?://(?:aloula\.sba\.sa|bahry\.com|maraya\.sba\.net\.ae|sat7plus\.org)/(?:(?:ar|en|fa)/)?live/(?P<id>[a-zA-Z0-9-]+))RE")
    std::string video_id = match_id(url).value_or("");
    std::string api_base = faulio_api_base(ctx, url, video_id);
    auto channels = ctx.json(api_base + "/channels", video_id);
    Value channel = Value::object({});
    if (channels && channels->is_array())
        for (auto& c : channels->as_array())
            if (jstr(c, "url").value_or("") == video_id) {
                channel = c;
                break;
            }
    auto headers = faulio_headers(url);
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    const Value* streams = jget(channel, "streams");
    std::optional<std::string> hls, mpd;
    if (streams) {
        hls = jstr(*streams, "hls");
        mpd = jstr(*streams, "mpd");
    }
    faulio_formats(ctx, hls, mpd, video_id, true, formats, subtitles);
    Value info = Value::object({});
    info.set("id", Value(hostname_of(api_base) + "_" + video_id));
    info.set("title", str_or_null(jstr(channel, "title")));
    info.set("description", str_or_null(jstr(channel, "description")));
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    Value http_headers = Value::object({});
    for (auto& kv : headers) http_headers.set(kv.first, Value(kv.second));
    info.set("http_headers", http_headers);
    info.set("is_live", Value(true));
    return info;
IE_END

// ---- leeco.py ----
uint32_t le_ror(uint32_t param1, int param2) {
    for (int i = 0; i < param2; ++i)
        param1 = (param1 >> 1) + ((param1 & 1) << 31);
    return param1;
}
std::string le_decrypt_m3u8(const std::string& data) {
    if (data.size() < 5) return data;
    std::string head = data.substr(0, 5);
    for (auto& c : head) c = std::tolower(static_cast<unsigned char>(c));
    if (head != "vc_01") return data;
    std::string enc = data.substr(5);
    std::vector<unsigned char> loc4(2 * enc.size());
    for (size_t i = 0; i < enc.size(); ++i) {
        unsigned char b = static_cast<unsigned char>(enc[i]);
        loc4[2 * i] = b / 16;
        loc4[2 * i + 1] = b % 16;
    }
    size_t idx = loc4.size() - 11;
    std::vector<unsigned char> rotated(loc4.begin() + idx, loc4.end());
    rotated.insert(rotated.end(), loc4.begin(), loc4.begin() + idx);
    std::string out(enc.size(), '\0');
    for (size_t i = 0; i < enc.size(); ++i)
        out[i] = static_cast<char>(rotated[2 * i] * 16 + rotated[2 * i + 1]);
    return out;
}
IE_CLASS(LeIE, "Le",
         R"RE(https?://(?:www\.le\.com/ptv/vplay|(?:sports\.le|(?:www\.)?lesports)\.com/(?:match|video))/(?P<id>\d+)\.html)RE")
    std::string media_id = match_id(url).value_or("");
    auto page = ctx.webpage(url, media_id);
    if (!page) throw ExtractorError("Unable to download webpage");
    uint32_t tkey = le_ror(static_cast<uint32_t>(std::time(nullptr)),
                           185025305 % 17) ^
                    185025305u;
    auto play_json = ctx.json(
        "http://player-pc.le.com/mms/out/video/playJson", media_id, true,
        std::nullopt,
        {{"id", media_id},
         {"platid", "1"},
         {"splatid", "105"},
         {"format", "1"},
         {"source", "1000"},
         {"tkey", std::to_string(tkey)},
         {"domain", "www.le.com"},
         {"region", "cn"}});
    Value play_v = play_json.value_or(Value::object({}));
    const Value* msgs = jget(play_v, "msgs");
    Value msgs_v = msgs ? *msgs : Value::object({});
    const Value* playstatus = jget(msgs_v, "playstatus");
    if (playstatus) {
        const Value* status = jget(*playstatus, "status");
        if (status && int_or_none(*status).value_or(-1) == 0) {
            const Value* flag = jget(*playstatus, "flag");
            long long f = flag ? int_or_none(*flag).value_or(0) : 0;
            if (f == 1) throw ExtractorError("This video is geo restricted");
            throw ExtractorError("Generic error. flag = " +
                                 std::to_string(f));
        }
    }
    const Value* playurl = jget(msgs_v, "playurl");
    Value playurl_v = playurl ? *playurl : Value::object({});
    std::string play_domain;
    const Value* domain = jget(playurl_v, "domain");
    if (domain && domain->is_array() && !domain->as_array().empty() &&
        domain->as_array()[0].is_string())
        play_domain = domain->as_array()[0].as_string();
    std::vector<Value> formats;
    std::set<std::string> extracted;
    const Value* dispatch = jget(playurl_v, "dispatch");
    if (dispatch && dispatch->is_object())
        for (auto& kv : dispatch->as_object()) {
            std::string format_id = kv.first;
            if (extracted.count(format_id)) continue;
            extracted.insert(format_id);
            if (!kv.second.is_array() || kv.second.as_array().size() < 2)
                continue;
            std::string media_url =
                play_domain + kv.second.as_array()[0].as_string();
            auto nodes = ctx.json(media_url, media_id, true, std::nullopt,
                                  {{"m3v", "1"},
                                   {"format", "1"},
                                   {"expect", "3"},
                                   {"tss", "ios"}});
            std::string location;
            if (nodes) {
                const Value* nodelist = jget(*nodes, "nodelist");
                if (nodelist && nodelist->is_array() &&
                    !nodelist->as_array().empty())
                    location =
                        jstr(nodelist->as_array()[0], "location").value_or("");
            }
            auto m3u8_resp = ctx.webpage(location, media_id);
            std::string m3u8_data =
                le_decrypt_m3u8(m3u8_resp.value_or(""));
            Value f = Value::object({});
            f.set("url", Value("data:application/vnd.apple.mpegurl;base64," +
                               base64_encode_bytes(Bytes(m3u8_data.begin(), m3u8_data.end()))));
            auto ext = determine_ext(kv.second.as_array()[1].as_string(),
                                     std::nullopt);
            f.set("ext", str_or_null(ext));
            f.set("format_id", Value("hls-" + format_id));
            f.set("protocol", Value("m3u8_native"));
            f.set("quality",
                  ll_or_null(int_or_none(Value(format_id))));
            if (!format_id.empty() && format_id.back() == 'p')
                f.set("height", ll_or_null(int_or_none(
                                    Value(format_id.substr(
                                        0, format_id.size() - 1)))));
            formats.push_back(f);
        }
    auto publish = rx_opt(
        {R"RE(发布时间&nbsp;([^<>]+) )RE"}, *page, "publish time");
    Value info = Value::object({});
    info.set("id", Value(media_id));
    info.set("formats", formats_value(formats));
    info.set("title", str_or_null(jstr(playurl_v, "title")));
    info.set("thumbnail", str_or_null(jstr(playurl_v, "pic")));
    info.set("description", str_or_null(meta_opt2({"description"}, *page)));
    info.set("timestamp",
             publish ? ll_or_null(parse_iso8601(*publish, ' ')) : Value());
    Value::Array sort_fields;
    sort_fields.push_back(Value("res"));
    sort_fields.push_back(Value("quality"));
    info.set("_format_sort_fields", Value(sort_fields));
    return info;
IE_END

IE_CLASS(LePlaylistIE, "LePlaylist",
         R"RE(https?://[a-z]+\.le\.com/[a-z]+/(?P<id>[a-z0-9_]+))RE")
    std::string playlist_id = match_id(url).value_or("");
    auto page = ctx.webpage(url, playlist_id);
    if (!page) throw ExtractorError("Unable to download webpage");
    Value::Array entries;
    std::set<std::string> seen;
    for (auto& mid : find_all(
             R"RE(<a[^>]+href="http://www\.letv\.com/ptv/vplay/(\d+)\.html)RE",
             *page)) {
        if (seen.count(mid)) continue;
        seen.insert(mid);
        entries.push_back(url_result(
            "http://www.le.com/ptv/vplay/" + mid + ".html",
            std::string("Le")));
    }
    auto keywords = meta_opt2({"keywords"}, *page).value_or("");
    std::string title = keywords.substr(0, keywords.find("，"));
    return playlist_result(Value(entries), playlist_id, title,
                           meta_opt2({"description"}, *page));
IE_END

}  // namespace

void register_group64_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<RedBullTVIE>());
    out.push_back(std::make_shared<RedBullEmbedIE>());
    out.push_back(std::make_shared<RedBullTVRrnContentIE>());
    out.push_back(std::make_shared<RedBullIE>());
    out.push_back(std::make_shared<MediaStreamIE>());
    out.push_back(std::make_shared<WinSportsVideoIE>());
    out.push_back(std::make_shared<FaulioIE>());
    out.push_back(std::make_shared<FaulioLiveIE>());
    out.push_back(std::make_shared<LeIE>());
    out.push_back(std::make_shared<LePlaylistIE>());
}

}  // namespace ytdlp
