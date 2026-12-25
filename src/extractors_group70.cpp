// Site extractors, group 70. See extractors_group70.hpp.
#include "extractors_group70.hpp"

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
Value info_obj() { return Value::object({}); }
void set_str(Value& v, const char* k, const std::optional<std::string>& s) {
    v.set(k, str_or_null(s));
}
void set_ll(Value& v, const char* k, const std::optional<long long>& s) {
    v.set(k, ll_or_null(s));
}
std::optional<long long> jll(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    return f ? int_or_none(*f) : std::nullopt;
}
void add_m3u8(ExtractContext& ctx, const std::string& u,
              const std::string& id, std::vector<Value>& formats,
              Value& subtitles) {
    M3u8Opts o; o.ext = std::string("mp4"); o.m3u8_id = std::string("hls");
    o.fatal = false;
    auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(u, id, o);
    for (auto& f : fmts) formats.push_back(f);
    subtitles = merge_subs(subtitles, subs);
}
void add_mpd(ExtractContext& ctx, const std::string& u,
             const std::string& id, std::vector<Value>& formats,
             Value& subtitles) {
    ManifestOpts o; o.mpd_id = std::string("dash"); o.fatal = false;
    auto [fmts, subs] = ctx.mpd_formats_and_subtitles(u, id, o);
    for (auto& f : fmts) formats.push_back(f);
    subtitles = merge_subs(subtitles, subs);
}





// Deviations: TV2/Katsomo playback POST query-ized, 401 geo/login
// error mapping omitted (fatal=False, empty formats); TV2Article
// negative lookahead dropped (registered after TV2); Rozhlas retry
// on 429 omitted; SVTSeries suitable() guard via registration order
// (SVTPlay first), SVTPage dedup via set.

std::optional<std::string> qs_first(const std::string& url,
                                    const std::string& key) {
    auto q = parse_qs(url);
    const auto* v = q.get(key);
    return v && !v->empty() ? std::optional<std::string>((*v)[0])
                            : std::nullopt;
}
Value str_array(const Value& v, const std::string& key) {
    Value::Array out;
    const Value* f = jget(v, key);
    if (f && f->is_array())
        for (auto& e : f->as_array())
            if (e.is_string()) out.push_back(e);
    return Value(out);
}
bool jbool(const Value& v, const std::string& key, bool def = false) {
    const Value* f = jget(v, key);
    return f && f->is_bool() ? f->as_bool() : def;
}


std::optional<std::string> strip_opt(std::optional<std::string> s) {
    if (!s) return std::nullopt;
    auto b = s->find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return std::nullopt;
    auto e = s->find_last_not_of(" \t\r\n");
    return s->substr(b, e - b + 1);
}
Value split_categories(const std::optional<std::string>& s) {
    Value::Array out;
    if (s) {
        std::string rest = *s;
        while (true) {
            auto pos = rest.find(',');
            out.push_back(Value(pos == std::string::npos
                                    ? rest
                                    : rest.substr(0, pos)));
            if (pos == std::string::npos) break;
            rest = rest.substr(pos + 1);
        }
    }
    return Value(out);
}
// Shared TV2/Katsomo stream handling.
void tv2_streams(ExtractContext& ctx, const std::string& video_id,
                 const Value& items, const std::string& protocol,
                 bool drm, bool is_live, const std::string& type_key,
                 bool katsomo, std::vector<Value>& formats,
                 std::vector<std::string>& format_urls,
                 std::string& last_url) {
    if (!items.is_array()) return;
    for (auto& item : items.as_array()) {
        if (!item.is_object()) continue;
        auto video_url = jstr(item, "url");
        if (!video_url || !url_or_none(*video_url)) continue;
        if (std::find(format_urls.begin(), format_urls.end(),
                      *video_url) != format_urls.end())
            continue;
        std::string format_id =
            protocol + "-" + jstr_or_num(item, type_key).value_or("");
        format_urls.push_back(*video_url);
        last_url = *video_url;
        std::string ext = determine_ext(*video_url).value_or("");
        if (ext == "f4m") {
            ManifestOpts o; o.f4m_id = format_id; o.fatal = false;
            for (auto& f : ctx.f4m_formats(*video_url, video_id, o))
                formats.push_back(f);
        } else if (ext == "m3u8") {
            if (!drm) {
                M3u8Opts o; o.ext = std::string("mp4"); o.live = is_live;
                o.m3u8_id = format_id; o.fatal = false;
                for (auto& f : ctx.m3u8_formats(*video_url, video_id, o))
                    formats.push_back(f);
            }
        } else if (ext == "mpd") {
            ManifestOpts o; o.mpd_id = format_id; o.fatal = false;
            for (auto& f : ctx.mpd_formats(*video_url, video_id, o))
                formats.push_back(f);
        } else if (ext == "ism" ||
                   (video_url->size() >= 13 &&
                    video_url->compare(video_url->size() - 13, 13,
                                       ".ism/Manifest") == 0)) {
            continue;
        } else {
            Value f = info_obj();
            f.set("url", Value(*video_url));
            f.set("format_id", Value(format_id));
            if (katsomo) {
                set_ll(f, "tbr", jll(item, "bitrate"));
                set_ll(f, "filesize", jll(item, "fileSize"));
            }
            formats.push_back(f);
        }
    }
}

// ---- tv2.py ----
IE_CLASS(TV2IE, "TV2",
         R"RE(https?://(?:www\.)?tv2\.no/v(?:ideo)?\d*/(?:[^?#]+/)*(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto asset_r = ctx.json("https://sumo.tv2.no/rest/assets/" + video_id,
                            video_id);
    Value asset = asset_r ? *asset_r : info_obj();
    bool is_live = jbool(asset, "live");
    std::vector<Value> formats;
    std::vector<std::string> format_urls;
    std::string last_url;
    bool drm = false;
    for (const char* protocol : {"HLS", "DASH"}) {
        auto r = ctx.json("https://api.sumo.tv2.no/play/" + video_id +
                              "?stream=" + protocol,
                          video_id, false, std::nullopt,
                          {{"device_id", "1-1-1"}},
                          {{"content-type", "application/json"}});
        if (!r) continue;
        const Value* pb = jget(*r, "playback");
        Value data = pb ? *pb : info_obj();
        drm = jbool(data, "drmProtected");
        const Value* streams = jget(data, "streams");
        std::string proto_lower = protocol;
        for (auto& c : proto_lower) c = std::tolower((unsigned char)c);
        tv2_streams(ctx, video_id,
                    streams ? *streams : Value(Value::Array{}),
                    proto_lower, drm, is_live, "type", false, formats,
                    format_urls, last_url);
    }
    Value::Array thumbs;
    const Value* images = jget(asset, "images");
    if (images && images->is_object())
        for (auto& kv : images->as_object()) {
            Value t = info_obj();
            t.set("id", Value(kv.first));
            t.set("url", kv.second);
            thumbs.push_back(t);
        }
    Value info = info_obj();
    info.set("id", Value(video_id));
    set_str(info, "url",
            last_url.empty() ? std::nullopt
                             : std::optional<std::string>(last_url));
    set_str(info, "title", jstr(asset, "title"));
    set_str(info, "description", strip_opt(jstr(asset, "description")));
    info.set("thumbnails", Value(thumbs));
    auto ts = jstr(asset, "live_broadcast_time");
    if (!ts) ts = jstr(asset, "update_time");
    set_ll(info, "timestamp", ts ? parse_iso8601(*ts) : std::nullopt);
    const Value* dur = jget(asset, "accurateDuration");
    if (!dur || (dur->is_number() && dur->as_number() == 0))
        dur = jget(asset, "duration");
    auto dur_f = dur ? float_or_none(*dur) : std::nullopt;
    info.set("duration", dur_f ? Value(*dur_f) : Value());
    set_ll(info, "view_count", jll(asset, "views"));
    info.set("categories", split_categories(jstr(asset, "tags")));
    info.set("formats", formats_value(formats));
    info.set("is_live", Value(is_live));
    return info;
IE_END

IE_CLASS(TV2ArticleIE, "TV2Article",
         R"RE(https?://(?:www\.)?tv2\.no/[^?#]+/(?P<id>\d+))RE")
    std::string playlist_id = match_id(url).value_or("");
    auto page_r = ctx.webpage(url, playlist_id);
    std::string webpage = page_r ? *page_r : "";
    std::vector<std::string> assets =
        find_all(R"RE(data-assetid=["'](\d+))RE", webpage);
    if (assets.empty()) {
        for (auto& v : find_all(
                 R"RE((?:TV2ContentboxVideo|TV2\.TV2Video)\((\{.+?\})\))RE",
                 webpage)) {
            auto parsed = parse_json_ie(
                v, playlist_id,
                [](const std::string& s) { return js_to_json(s); },
                false);
            if (!parsed) continue;
            if (auto asset = jstr_or_num(*parsed, "assetId"))
                assets.push_back(*asset);
        }
    }
    Value::Array entries;
    for (auto& asset_id : assets)
        entries.push_back(url_result("http://www.tv2.no/v/" + asset_id,
                                     std::string("TV2")));
    SearchOpts nofatal; nofatal.fatal = false;
    auto title = og_search_title(webpage, nofatal);
    auto description = og_search_description(webpage, nofatal);
    return playlist_result(Value(entries), playlist_id,
                           remove_end_str(title, " - TV2.no").empty() &&
                                   !title
                               ? std::nullopt
                               : std::optional<std::string>(
                                     remove_end_str(title, " - TV2.no")),
                           description
                               ? std::optional<std::string>(remove_end_str(
                                     description, " - TV2.no"))
                               : std::nullopt);
IE_END

IE_CLASS(KatsomoIE, "Katsomo",
         R"RE(https?://(?:www\.)?(?:katsomo|mtv(?:uutiset)?)\.fi/(?:sarja/[0-9a-z-]+-\d+/[0-9a-z-]+-|(?:#!/)?jakso/(?:\d+/[^/]+/)?|video/prog)(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    std::string api_base =
        "http://api.katsomo.fi/api/web/asset/" + video_id;
    auto asset_r = ctx.json(api_base + ".json", video_id);
    Value asset_wrap = asset_r ? *asset_r : info_obj();
    const Value* asset_p = jget(asset_wrap, "asset");
    Value asset = asset_p ? *asset_p : info_obj();
    auto title = jstr(asset, "subtitle");
    if (!title) title = jstr(asset, "title");
    bool is_live = jbool(asset, "live");
    std::vector<Value> formats;
    std::vector<std::string> format_urls;
    std::string last_url;
    for (const char* protocol : {"HLS", "MPD"}) {
        auto r = ctx.json(api_base + "/play.json?protocol=" + protocol +
                              "&videoFormat=SMIL+ISMUSP",
                          video_id, false);
        if (!r) continue;
        const Value* pb = jget(*r, "playback");
        Value data = pb ? *pb : info_obj();
        const Value* items_p = jget(data, "items");
        const Value* item_p = items_p ? jget(*items_p, "item") : nullptr;
        if (!item_p) continue;
        Value items = item_p->is_array()
                          ? *item_p
                          : Value(Value::Array{*item_p});
        std::string proto_lower = protocol;
        for (auto& c : proto_lower) c = std::tolower((unsigned char)c);
        tv2_streams(ctx, video_id, items, proto_lower,
                    jbool(data, "drmProtected"), is_live, "mediaFormat",
                    true, formats, format_urls, last_url);
    }
    Value::Array thumbs;
    const Value* versions = jget(asset, "imageVersions");
    if (versions && versions->is_object())
        for (auto& kv : versions->as_object()) {
            Value t = info_obj();
            set_str(t, "id", jstr(kv.second, "@type"));
            set_str(t, "url", jstr(kv.second, "url"));
            thumbs.push_back(t);
        }
    Value info = info_obj();
    info.set("id", Value(video_id));
    set_str(info, "url",
            last_url.empty() ? std::nullopt
                             : std::optional<std::string>(last_url));
    set_str(info, "title", title);
    set_str(info, "description", strip_opt(jstr(asset, "description")));
    info.set("thumbnails", Value(thumbs));
    auto ts = jstr(asset, "createTime");
    set_ll(info, "timestamp", ts ? parse_iso8601(*ts) : std::nullopt);
    const Value* dur = jget(asset, "accurateDuration");
    if (!dur || (dur->is_number() && dur->as_number() == 0))
        dur = jget(asset, "duration");
    auto dur_f = dur ? float_or_none(*dur) : std::nullopt;
    info.set("duration", dur_f ? Value(*dur_f) : Value());
    set_ll(info, "view_count", jll(asset, "views"));
    info.set("categories", split_categories(jstr(asset, "keywords")));
    info.set("formats", formats_value(formats));
    info.set("is_live", Value(is_live));
    return info;
IE_END

IE_CLASS(MTVUutisetArticleIE, "MTVUutisetArticle",
         R"RE(https?://(?:www\.)mtvuutiset\.fi/artikkeli/[^/]+/(?P<id>\d+))RE")
    std::string article_id = match_id(url).value_or("");
    auto r = ctx.json("http://api.mtvuutiset.fi/mtvuutiset/api/json/" +
                          article_id,
                      article_id);
    Value article = r ? *r : info_obj();
    Value::Array entries;
    const Value* videos = jget(article, "videos");
    if (videos && videos->is_array())
        for (auto& video : videos->as_array()) {
            auto video_type = jstr(video, "videotype");
            auto video_url = jstr(video, "url");
            if (!video_url || !video_type ||
                (*video_type != "katsomo" && *video_type != "youtube"))
                continue;
            std::string ie = *video_type;
            ie[0] = std::toupper((unsigned char)ie[0]);
            entries.push_back(url_result(
                *video_url, ie, jstr_or_num(video, "video_id")));
        }
    return playlist_result(Value(entries), article_id,
                           jstr(article, "title"),
                           jstr(article, "description"));
IE_END

// ---- rozhlas.py ----
IE_CLASS(RozhlasIE, "Rozhlas",
         R"RE(https?://(?:www\.)?prehravac\.rozhlas\.cz/audio/(?P<id>[0-9]+))RE")
    std::string audio_id = match_id(url).value_or("");
    auto page_r = ctx.webpage(
        "http://prehravac.rozhlas.cz/audio/" + audio_id, audio_id);
    std::string webpage = page_r ? *page_r : "";
    auto title = rx_opt(
        {R"RE(<h3>(.+?)</h3>\s*<p[^>]*>.*?</p>\s*<div[^>]+id=["']player-track)RE"},
        webpage, "title");
    if (title) title = clean_html(title);
    if (!title) {
        SearchOpts nofatal; nofatal.fatal = false;
        title = og_search_title(webpage, nofatal);
        if (title && title->rfind("Radio Wave - ", 0) == 0)
            title = title->substr(13);
    }
    auto description = rx_opt(
        {R"RE(<p[^>]+title=["']([^"']+)["'][^>]*>.*?</p>\s*<div[^>]+id=["']player-track)RE"},
        webpage, "description");
    auto duration = rx_opt({R"RE(data-duration=["'](\d+))RE"}, webpage,
                           "duration");
    Value info = info_obj();
    info.set("id", Value(audio_id));
    info.set("url",
             Value("http://media.rozhlas.cz/_audio/" + audio_id + ".mp3"));
    set_str(info, "title", title);
    set_str(info, "description", description);
    set_ll(info, "duration",
           duration ? int_or_none(Value(*duration)) : std::nullopt);
    info.set("vcodec", Value("none"));
    return info;
IE_END

std::vector<Value> rozhlas_formats(ExtractContext& ctx,
                                   const Value& entry,
                                   const std::string& audio_id) {
    std::vector<Value> formats;
    const Value* links = jget(entry, "audioLinks");
    if (!links || !links->is_array()) return formats;
    for (auto& audio : links->as_array()) {
        auto audio_url = jstr(audio, "url");
        if (!audio_url || !url_or_none(*audio_url)) continue;
        auto ext = jstr(audio, "variant");
        if (ext && *ext == "dash") {
            ManifestOpts o; o.mpd_id = std::string("dash");
            o.fatal = false;
            for (auto& f : ctx.mpd_formats(*audio_url, audio_id, o))
                formats.push_back(f);
        } else if (ext && *ext == "hls") {
            M3u8Opts o; o.ext = std::string("m4a");
            o.m3u8_id = std::string("hls"); o.fatal = false;
            for (auto& f : ctx.m3u8_formats(*audio_url, audio_id, o))
                formats.push_back(f);
        } else {
            Value f = info_obj();
            f.set("url", Value(*audio_url));
            set_str(f, "ext", ext);
            set_str(f, "format_id", ext);
            set_ll(f, "abr", jll(audio, "bitrate"));
            set_str(f, "acodec", ext);
            f.set("vcodec", Value("none"));
            formats.push_back(f);
        }
    }
    return formats;
}
const Value* dig_ga(const Value& entry, const std::string& key) {
    const Value* meta = jget(entry, "meta");
    const Value* ga = meta ? jget(*meta, "ga") : nullptr;
    return ga ? jget(*ga, key) : nullptr;
}
std::optional<std::string> ga_str(const Value& entry,
                                  const std::string& key) {
    const Value* v = dig_ga(entry, key);
    return v && v->is_string() ? std::optional<std::string>(v->as_string())
                               : std::nullopt;
}
Value rozhlas_vltava_video(ExtractContext& ctx, const Value& entry) {
    std::string audio_id = ga_str(entry, "contentId").value_or("");
    const Value* part = dig_ga(entry, "contentSerialPart");
    auto chapter_number = part ? int_or_none(*part) : std::nullopt;
    Value info = info_obj();
    info.set("id", Value(audio_id));
    set_str(info, "chapter",
            chapter_number ? ga_str(entry, "contentNameShort")
                           : std::nullopt);
    set_ll(info, "chapter_number", chapter_number);
    auto fmts = rozhlas_formats(ctx, entry, audio_id);
    info.set("formats", formats_value(fmts));
    set_str(info, "title", ga_str(entry, "contentName"));
    set_str(info, "description", jstr(entry, "title"));
    set_ll(info, "duration", jll(entry, "duration"));
    set_str(info, "artist", ga_str(entry, "contentAuthor"));
    set_str(info, "channel_id", ga_str(entry, "contentCreator"));
    return info;
}
IE_CLASS(RozhlasVltavaIE, "RozhlasVltava",
         R"RE(https?://(?:\w+\.rozhlas|english\.radio)\.cz/[\w-]+-(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto page_r = ctx.webpage(url, video_id);
    std::string webpage = page_r ? *page_r : "";
    auto player = rx_fatal(
        {R"RE(data-player='([^']+)')RE"}, webpage, "player");
    auto parsed = parse_json_ie(player, video_id);
    Value data = info_obj();
    if (parsed) {
        const Value* d = jget(*parsed, "data");
        if (d) data = *d;
    }
    Value::Array entries;
    const Value* playlist = jget(data, "playlist");
    if (playlist && playlist->is_array())
        for (auto& entry : playlist->as_array())
            entries.push_back(rozhlas_vltava_video(ctx, entry));
    const Value* series = jget(data, "series");
    Value info = info_obj();
    info.set("_type", Value("playlist"));
    info.set("id", Value(jstr_or_num(data, "embedId").value_or(video_id)));
    set_str(info, "title",
            series ? jstr(*series, "title") : std::nullopt);
    info.set("entries", Value(entries));
    return info;
IE_END

Value mujrozhlas_entry(ExtractContext& ctx, const Value& entry) {
    std::string audio_id = ga_str(entry, "contentId").value_or("");
    const Value* attrs_p = jget(entry, "attributes");
    Value attrs = attrs_p ? *attrs_p : info_obj();
    Value info = info_obj();
    info.set("id", Value(audio_id));
    auto fmts = rozhlas_formats(ctx, attrs, audio_id);
    info.set("formats", formats_value(fmts));
    set_str(info, "title", jstr(attrs, "title"));
    set_str(info, "description", jstr(attrs, "description"));
    const Value* part = jget(attrs, "part");
    info.set("episode_number", part ? *part : Value());
    const Value* show = jget(attrs, "mirroredShow");
    set_str(info, "series", show ? jstr(*show, "title") : std::nullopt);
    const Value* serial = jget(attrs, "mirroredSerial");
    set_str(info, "chapter",
            serial ? jstr(*serial, "title") : std::nullopt);
    set_str(info, "artist", ga_str(entry, "contentAuthor"));
    set_str(info, "channel_id", ga_str(entry, "contentCreator"));
    auto since = jstr(attrs, "since");
    set_ll(info, "timestamp",
           since ? unified_timestamp(*since) : std::nullopt);
    auto updated = jstr(attrs, "updated");
    set_ll(info, "modified_timestamp",
           updated ? unified_timestamp(*updated) : std::nullopt);
    const Value* asset = jget(attrs, "asset");
    auto thumb = asset ? jstr(*asset, "url") : std::nullopt;
    set_str(info, "thumbnail",
            thumb && url_or_none(*thumb) ? thumb : std::nullopt);
    return info;
}
IE_CLASS(MujRozhlasIE, "MujRozhlas",
         R"RE(https?://(?:www\.)?mujrozhlas\.cz/(?:[^/]+/)*(?P<id>[^/?#&]+))RE")
    std::string display_id = match_id(url).value_or("");
    auto page_r = ctx.webpage(url, display_id);
    std::string webpage = page_r ? *page_r : "";
    Value info_json = search_json(R"RE(\bvar\s+dl\s*=)RE", webpage,
                                  "info json", display_id);
    std::string entity = jstr(info_json, "siteEntityBundle").value_or("");
    auto call_api = [&](const std::string& path,
                        const std::string& item_id) {
        auto r = ctx.json("https://api.mujrozhlas.cz/" + path + "/" +
                              item_id,
                          item_id);
        Value resp = r ? *r : info_obj();
        const Value* d = jget(resp, "data");
        return d ? *d : info_obj();
    };
    if (entity == "episode" || entity == "serialPart") {
        return mujrozhlas_entry(
            ctx, call_api("episodes",
                          jstr_or_num(info_json, "contentId")
                              .value_or("")));
    }
    if (entity == "show" || entity == "serial") {
        std::string playlist_id;
        if (entity == "show") {
            auto show = jstr(info_json, "contentShow").value_or("");
            playlist_id = show.substr(0, show.find(':'));
        } else {
            playlist_id =
                jstr_or_num(info_json, "contentId").value_or("");
        }
        Value data = call_api(entity + "s", playlist_id);
        const Value* rel = jget(data, "relationships");
        const Value* eps = rel ? jget(*rel, "episodes") : nullptr;
        const Value* links = eps ? jget(*eps, "links") : nullptr;
        auto api_url = links ? jstr(*links, "related") : std::nullopt;
        Value::Array entries;
        for (int guard = 0; guard < 1000 && api_url; ++guard) {
            auto r = ctx.json(*api_url, playlist_id, false);
            if (!r) break;
            const Value* list = jget(*r, "data");
            if (list && list->is_array())
                for (auto& episode : list->as_array())
                    if (ga_str(episode, "contentId"))
                        entries.push_back(
                            mujrozhlas_entry(ctx, episode));
            const Value* next_links = jget(*r, "links");
            auto next = next_links ? jstr(*next_links, "next")
                                   : std::nullopt;
            api_url = next && url_or_none(*next) ? next : std::nullopt;
        }
        const Value* attrs = jget(data, "attributes");
        return playlist_result(
            Value(entries), playlist_id,
            attrs ? jstr(*attrs, "title") : std::nullopt,
            attrs ? jstr(*attrs, "description") : std::nullopt);
    }
    throw ExtractorError("Unsupported entity type \"" + entity + "\"");
IE_END

// ---- svt.py ----
Value svt_video(ExtractContext& ctx, const Value& video_info,
                const std::string& video_id) {
    bool is_live = jbool(video_info, "live") ||
                   jbool(video_info, "simulcast");
    std::vector<Value> formats;
    Value subtitles = info_obj();
    const Value* refs = jget(video_info, "videoReferences");
    if (refs && refs->is_array())
        for (auto& vr : refs->as_array()) {
            auto player_type = jstr(vr, "playerType");
            if (!player_type) player_type = jstr(vr, "format");
            auto vurl = jstr(vr, "url");
            if (!vurl) continue;
            std::string ext = determine_ext(*vurl).value_or("");
            if (ext == "m3u8") {
                M3u8Opts o; o.ext = std::string("mp4");
                o.entry_protocol =
                    is_live ? "m3u8" : "m3u8_native";
                o.m3u8_id = player_type; o.fatal = false;
                auto [fmts, subs] =
                    ctx.m3u8_formats_and_subtitles(*vurl, video_id, o);
                for (auto& f : fmts) formats.push_back(f);
                subtitles = merge_subs(subtitles, subs);
            } else if (ext == "f4m") {
                ManifestOpts o; o.f4m_id = player_type; o.fatal = false;
                for (auto& f : ctx.f4m_formats(*vurl + "?hdcore=3.3.0",
                                               video_id, o))
                    formats.push_back(f);
            } else if (ext == "mpd") {
                ManifestOpts o; o.mpd_id = player_type; o.fatal = false;
                auto [fmts, subs] =
                    ctx.mpd_formats_and_subtitles(*vurl, video_id, o);
                for (auto& f : fmts) formats.push_back(f);
                subtitles = merge_subs(subtitles, subs);
            } else {
                Value f = info_obj();
                set_str(f, "format_id", player_type);
                f.set("url", Value(*vurl));
                formats.push_back(f);
            }
        }
    const Value* rights_p = jget(video_info, "rights");
    Value rights = rights_p ? *rights_p : info_obj();
    if (formats.empty() && jbool(rights, "geoBlockedSweden"))
        throw ExtractorError(
            "This video is only available in Sweden");
    const Value* sub_refs = jget(video_info, "subtitleReferences");
    if (!sub_refs) {
        const Value* subs_o = jget(video_info, "subtitles");
        sub_refs = subs_o ? jget(*subs_o, "subtitleReferences") : nullptr;
    }
    if (sub_refs && sub_refs->is_array())
        for (auto& sr : sub_refs->as_array()) {
            auto sub_url = jstr(sr, "url");
            if (!sub_url) continue;
            std::string lang = jstr(sr, "language").value_or("sv");
            Value sub = info_obj();
            sub.set("url", Value(*sub_url));
            if (determine_ext(*sub_url).value_or("") == "m3u8")
                sub.set("ext", Value("vtt"));
            Value::Array list;
            const Value* cur = jget(subtitles, lang);
            if (cur && cur->is_array()) list = cur->as_array();
            list.push_back(sub);
            subtitles.set(lang, Value(list));
        }
    // fixup: text-open -> -forced
    Value fixed = info_obj();
    if (subtitles.is_object())
        for (auto& kv : subtitles.as_object()) {
            if (!kv.second.is_array()) continue;
            for (auto& sub : kv.second.as_array()) {
                auto sub_url = jstr(sub, "url").value_or("");
                std::string lang =
                    sub_url.find("text-open") != std::string::npos
                        ? kv.first + "-forced"
                        : kv.first;
                Value::Array list;
                const Value* cur = jget(fixed, lang);
                if (cur && cur->is_array()) list = cur->as_array();
                list.push_back(sub);
                fixed.set(lang, Value(list));
            }
        }
    Value info = info_obj();
    info.set("id", Value(video_id));
    set_str(info, "title", jstr(video_info, "title"));
    info.set("formats", formats_value(formats));
    info.set("subtitles", fixed);
    auto duration = jll(video_info, "materialLength");
    if (!duration) duration = jll(video_info, "contentDuration");
    set_ll(info, "duration", duration);
    auto valid_from = jstr(rights, "validFrom");
    set_ll(info, "timestamp",
           valid_from ? unified_timestamp(*valid_from) : std::nullopt);
    std::optional<long long> age_limit;
    const Value* adult = jget(video_info, "inappropriateForChildren");
    if (!adult) adult = jget(video_info, "blockedForChildren");
    if (adult && adult->is_bool())
        age_limit = adult->as_bool() ? 18 : 0;
    set_ll(info, "age_limit", age_limit);
    set_str(info, "series", jstr(video_info, "programTitle"));
    set_ll(info, "season_number", jll(video_info, "season"));
    set_str(info, "episode", jstr(video_info, "episodeTitle"));
    set_ll(info, "episode_number", jll(video_info, "episodeNumber"));
    info.set("is_live", Value(is_live));
    return info;
}
IE_CLASS(SVTPlayIE, "svt:play",
         R"RE((?:(?:svt:|https?://(?:www\.)?svt\.se/barnkanalen/barnplay/[^/]+/)(?P<svt_id>[^/?#&]+)|https?://(?:www\.)?(?:svtplay|oppetarkiv)\.se/(?:video|klipp|kanaler)/(?P<id>[^/?#&]+)(?:.*?(?:modalId|id)=(?P<modal_id>[\da-zA-Z-]+))?))RE")
    auto video_id = match_id(url);
    auto svt_id = rx_opt({R"RE(^svt:([^/?#&]+))RE"}, url, "svt_id");
    if (!svt_id)
        svt_id = rx_opt(
            {R"RE(svt\.se/barnkanalen/barnplay/[^/]+/([^/?#&]+))RE"},
            url, "svt_id");
    if (!svt_id)
        svt_id = rx_opt({R"RE((?:modalId|id)=([\da-zA-Z-]+))RE"}, url,
                        "modal_id");
    auto page_r = ctx.webpage(url, video_id, !svt_id.has_value());
    std::string webpage = page_r ? *page_r : "";
    if (!svt_id) {
        Value data = search_json(
            R"RE(URQL_DATA\s*=)RE", webpage, "json data", video_id, "",
            R"RE({(?s:.+)})RE", true, std::nullopt,
            [](const std::string& s) { return js_to_json(s); });
        // walk: values -> ... -> data (json string) -> detailsPageByPath
        // -> smartStart -> videoSvtId
        std::vector<Value> stack{data};
        for (size_t i = 0; i < stack.size() && !svt_id; ++i) {
            Value cur = stack[i];
            if (cur.is_object()) {
                if (auto vid = jstr(cur, "videoSvtId")) {
                    svt_id = vid;
                    break;
                }
                for (auto& kv : cur.as_object()) {
                    if (kv.second.is_string()) {
                        auto parsed = parse_json_ie(kv.second.as_string(),
                                                    video_id, nullptr,
                                                    false);
                        if (parsed) stack.push_back(*parsed);
                    } else {
                        stack.push_back(kv.second);
                    }
                }
            } else if (cur.is_array()) {
                for (auto& e : cur.as_array()) stack.push_back(e);
            }
        }
        if (!svt_id) throw ExtractorError("Unable to extract SVT ID");
    }
    auto r = ctx.json("https://api.svt.se/videoplayer-api/video/" +
                          *svt_id,
                      *svt_id);
    Value data = r ? *r : info_obj();
    Value info = svt_video(ctx, data, *svt_id);
    const Value* title_v = jget(info, "title");
    if (!title_v || !title_v->is_string() ||
        title_v->as_string().empty()) {
        auto ep = jstr(info, "episode");
        if (!ep) ep = jstr(info, "series");
        set_str(info, "title", ep);
    }
    title_v = jget(info, "title");
    SearchOpts nofatal; nofatal.fatal = false;
    if ((!title_v || !title_v->is_string() ||
         title_v->as_string().empty()) && !webpage.empty()) {
        auto og = og_search_title(webpage, nofatal);
        if (og) {
            auto pos = og->find(" | ");
            set_str(info, "title",
                    pos == std::string::npos
                        ? og
                        : std::optional<std::string>(og->substr(0, pos)));
        }
    }
    if (!jstr(info, "description") && !webpage.empty())
        set_str(info, "description",
                og_search_description(webpage, nofatal));
    set_str(info, "thumbnail",
            webpage.empty() ? std::nullopt
                            : og_search_thumbnail(webpage, nofatal));
    return info;
IE_END

IE_CLASS(SVTSeriesIE, "svt:play:series",
         R"RE(https?://(?:www\.)?svtplay\.se/(?P<id>[^/?&#]+)(?:.+?\btab=(?P<season_slug>[^&#]+))?)RE")
    std::string series_slug = match_id(url).value_or("");
    auto season_id = qs_first(url, "tab");
    std::string query =
        "{\n  listablesBySlug(slugs: [\"" + series_slug +
        "\"]) {\n    associatedContent(include: [productionPeriod, "
        "season]) {\n      items {\n        item {\n          ... on "
        "Episode {\n            videoSvtId\n          }\n        }\n      "
        "}\n      id\n      name\n    }\n    id\n    longDescription\n    "
        "name\n    shortDescription\n  }\n}";
    auto r = ctx.json("https://api.svt.se/contento/graphql", series_slug,
                      true, std::nullopt, {{"query", query}});
    Value resp = r ? *r : info_obj();
    const Value* data = jget(resp, "data");
    const Value* listables =
        data ? jget(*data, "listablesBySlug") : nullptr;
    Value series = info_obj();
    if (listables && listables->is_array() &&
        !listables->as_array().empty())
        series = listables->as_array()[0];
    std::optional<std::string> season_name;
    Value::Array entries;
    const Value* content = jget(series, "associatedContent");
    if (content && content->is_array())
        for (auto& season : content->as_array()) {
            if (!season.is_object()) continue;
            if (season_id) {
                if (jstr_or_num(season, "id").value_or("") != *season_id)
                    continue;
                season_name = jstr(season, "name");
            }
            const Value* items = jget(season, "items");
            if (!items || !items->is_array()) continue;
            for (auto& item : items->as_array()) {
                const Value* video = jget(item, "item");
                if (!video) continue;
                auto content_id = jstr(*video, "videoSvtId");
                if (!content_id) continue;
                entries.push_back(url_result("svt:" + *content_id,
                                             std::string("svt:play"),
                                             *content_id));
            }
        }
    auto title = jstr(series, "name");
    if (!season_name) season_name = season_id;
    if (title && season_name) title = *title + " - " + *season_name;
    else if (season_id) title = season_id;
    auto desc = jstr(series, "longDescription");
    if (!desc) desc = jstr(series, "shortDescription");
    return playlist_result(
        Value(entries),
        season_id ? season_id : jstr_or_num(series, "id"), title, desc);
IE_END

IE_CLASS(SVTPageIE, "svt:page",
         R"RE(https?://(?:www\.)?svt\.se/(?:[^/?#]+/)*(?P<id>[^/?&#]+))RE")
    std::string display_id = match_id(url).value_or("");
    auto page_r = ctx.webpage(url, display_id);
    std::string webpage = page_r ? *page_r : "";
    SearchOpts nofatal; nofatal.fatal = false;
    auto title = og_search_title(webpage, nofatal);
    Value urql = search_json(R"RE(urqlState\s*[=:])RE", webpage,
                             "json data", display_id);
    Value data = info_obj();
    std::vector<Value> stack{urql};
    for (size_t i = 0; i < stack.size(); ++i) {
        Value cur = stack[i];
        if (cur.is_object()) {
            const Value* d = jget(cur, "data");
            if (d && d->is_string()) {
                auto parsed = parse_json_ie(d->as_string(), display_id,
                                            nullptr, false);
                if (parsed) { data = *parsed; break; }
            }
            for (auto& kv : cur.as_object()) stack.push_back(kv.second);
        } else if (cur.is_array()) {
            for (auto& e : cur.as_array()) stack.push_back(e);
        }
    }
    std::set<std::string> video_ids;
    const Value* page = jget(data, "page");
    if (page) {
        const Value* top = jget(*page, "topMedia");
        if (top)
            if (auto vid = jstr(*top, "svtId")) video_ids.insert(*vid);
        const Value* body = jget(*page, "body");
        std::vector<Value> stack2;
        if (body) stack2.push_back(*body);
        for (size_t i = 0; i < stack2.size(); ++i) {
            Value cur = stack2[i];
            if (cur.is_object()) {
                const Value* video = jget(cur, "video");
                if (video)
                    if (auto vid = jstr(*video, "svtId"))
                        video_ids.insert(*vid);
                for (auto& kv : cur.as_object())
                    stack2.push_back(kv.second);
            } else if (cur.is_array()) {
                for (auto& e : cur.as_array()) stack2.push_back(e);
            }
        }
    }
    Value::Array entries;
    for (auto& video_id : video_ids) {
        auto r = ctx.json("https://api.svt.se/video/" + video_id,
                          video_id);
        Value vdata = r ? *r : info_obj();
        Value info = svt_video(ctx, vdata, video_id);
        set_str(info, "title", title);
        entries.push_back(info);
    }
    return playlist_result(Value(entries), display_id, title);
IE_END

}  // namespace

void register_group70_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<TV2IE>());
    out.push_back(std::make_shared<TV2ArticleIE>());
    out.push_back(std::make_shared<KatsomoIE>());
    out.push_back(std::make_shared<MTVUutisetArticleIE>());
    out.push_back(std::make_shared<RozhlasIE>());
    out.push_back(std::make_shared<RozhlasVltavaIE>());
    out.push_back(std::make_shared<MujRozhlasIE>());
    out.push_back(std::make_shared<SVTPlayIE>());
    out.push_back(std::make_shared<SVTSeriesIE>());
    out.push_back(std::make_shared<SVTPageIE>());
}

}  // namespace ytdlp
