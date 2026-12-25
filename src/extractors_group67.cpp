// Site extractors, group 67. See extractors_group67.hpp.
#include "extractors_group67.hpp"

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

// Deviations: FrontendMasters/SonyLIV login omitted (injected fetcher
// assumed authenticated); TarangPlus json-ld reduced to title/description/
// thumbnail; Ted http-bitrate probing omitted.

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

// Deviations: POST bodies (ITV playlist API, Loom GraphQL/url APIs) are
// query-ized for the injected fetcher; ITV JSON-LD breadcrumb fallback
// and subtitle featureset re-call simplified; Nova legacy player path
// reduced to tracks parsing; Sohu geo headers omitted; Loom split-HLS
// acodec fixup and query propagation simplified.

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

// ---- err.py ----
IE_CLASS(ERRJupiterIE, "ERRJupiter",
         R"RE(https?://(?:jupiter(?:pluss)?|lasteekraan)\.err\.ee/(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto resp = ctx.json(
        "https://services.err.ee/api/v2/vodContent/getContentPageData",
        video_id, true, std::nullopt, {{"contentId", video_id}});
    Value data = info_obj();
    if (resp) {
        const Value* d = jget(*resp, "data");
        if (d) { const Value* m = jget(*d, "mainContent"); if (m) data = *m; }
    }
    Value media = info_obj();
    const Value* medias = jget(data, "medias");
    if (medias && medias->is_array() && !medias->as_array().empty())
        media = medias->as_array()[0];
    const Value* restr = jget(media, "restrictions");
    if (restr) {
        const Value* drm = jget(*restr, "drm");
        if (drm && drm->is_bool() && drm->as_bool())
            throw ExtractorError("This video is DRM protected");
    }
    std::vector<Value> formats;
    Value subtitles = info_obj();
    const Value* src = jget(media, "src");
    if (src) {
        std::set<std::string> seen;
        for (auto k : {"hls", "hls2", "hlsNew"}) {
            auto u = jstr(*src, k);
            if (u && url_or_none(*u) && seen.insert(*u).second)
                add_m3u8(ctx, *u, video_id, formats, subtitles);
        }
        seen.clear();
        for (auto k : {"dash", "dashNew"}) {
            auto u = jstr(*src, k);
            if (u && url_or_none(*u) && seen.insert(*u).second)
                add_mpd(ctx, *u, video_id, formats, subtitles);
        }
        auto file = jstr(*src, "file");
        if (file && url_or_none(*file)) {
            Value f = info_obj();
            f.set("url", Value(*file));
            f.set("format_id", Value("http"));
            formats.push_back(f);
        }
    }
    Value info = info_obj();
    info.set("id", Value(video_id));
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    set_str(info, "title", jstr(data, "heading"));
    set_str(info, "alt_title", jstr(data, "subHeading"));
    auto desc = jstr(data, "lead");
    if (!desc || desc->empty()) desc = jstr(data, "body");
    set_str(info, "description", desc ? clean_html(desc) : std::nullopt);
    set_ll(info, "timestamp", jll(data, "created"));
    set_ll(info, "modified_timestamp", jll(data, "updated"));
    auto rel = jll(data, "scheduleStart");
    if (!rel) rel = jll(data, "publicStart");
    set_ll(info, "release_timestamp", rel);
    set_ll(info, "release_year", jll(data, "year"));
    if (jstr(data, "type").value_or("") == "episode") {
        set_str(info, "series", jstr(data, "heading"));
        set_str(info, "series_id", jstr_or_num(data, "rootContentId"));
        set_str(info, "episode", jstr(data, "subHeading"));
        set_ll(info, "season_number", jll(data, "season"));
        set_ll(info, "episode_number", jll(data, "episode"));
        set_str(info, "episode_id", jstr_or_num(data, "id"));
    }
    return info;
IE_END

IE_CLASS(ERRArhiivIE, "ERRArhiiv",
         R"RE(https://arhiiv\.err\.ee/video/(?:vaata/)?(?P<id>[^/?#]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto resp = ctx.json("https://arhiiv.err.ee/api/v1/content/video/" + video_id,
                         video_id);
    Value data = resp ? *resp : info_obj();
    std::vector<Value> formats;
    Value subtitles = info_obj();
    const Value* media = jget(data, "media");
    const Value* src = media ? jget(*media, "src") : nullptr;
    if (src) {
        auto hls = jstr(*src, "hls");
        if (hls && url_or_none(*hls))
            add_m3u8(ctx, *hls, video_id, formats, subtitles);
        auto dash = jstr(*src, "dash");
        if (dash && url_or_none(*dash))
            add_mpd(ctx, *dash, video_id, formats, subtitles);
    }
    Value info = info_obj();
    info.set("id", Value(video_id));
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    const Value* inf = jget(data, "info");
    Value iv = inf ? *inf : info_obj();
    set_str(info, "title", jstr(iv, "title"));
    set_str(info, "series", jstr(iv, "seriesTitle"));
    set_str(info, "series_id", jstr(iv, "seriesId"));
    set_str(info, "episode_id", jstr(iv, "episode"));
    set_str(info, "description", jstr(iv, "synopsis"));
    auto ts = [&](const char* k) -> std::optional<long long> {
        auto s = jstr(iv, k);
        return s ? parse_iso8601(*s) : std::nullopt;
    };
    set_ll(info, "timestamp", ts("uploadDate"));
    set_ll(info, "modified_timestamp", ts("dateModified"));
    set_ll(info, "release_timestamp", ts("date"));
    set_ll(info, "release_year", jll(iv, "year"));
    return info;
IE_END

// ---- itv.py ----
IE_CLASS(ITVIE, "ITV",
         R"RE(https?://(?:www\.)?itv\.com/hub/[^/]+/(?P<id>[0-9a-zA-Z]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string tag = rx_fatal({R"RE((<[^>]+id="video"[^>]*>))RE"}, *webpage,
                               "params");
    auto attr = [&](const std::string& name) {
        return rx_opt({name + R"RE(="([^"]*)")RE"}, tag, name);
    };
    auto variants_s = attr("data-video-variants").value_or("{}");
    // unescape &quot; etc.
    std::string un = variants_s;
    for (auto [a, b] : {std::pair<std::string, std::string>{"&quot;", "\""},
                        {"&amp;", "&"}}) {
        size_t p = 0;
        while ((p = un.find(a, p)) != std::string::npos) {
            un.replace(p, a.size(), b); p += b.size();
        }
    }
    Value variants = info_obj();
    if (auto v = parse_json_ie(un, video_id, nullptr, false)) variants = *v;
    // last featureset with {aes,hls}; remember subtitle featureset too
    std::string platform_tag, featureset_str, subs_platform, subs_featureset;
    if (variants.is_object()) {
        auto items = variants.as_object();
        for (auto it = items.rbegin(); it != items.rend(); ++it) {
            if (!it->second.is_array()) continue;
            for (auto& fs : it->second.as_array()) {
                if (!fs.is_array()) continue;
                std::vector<std::string> parts;
                for (auto& e : fs.as_array())
                    if (e.is_string()) parts.push_back(e.as_string());
                std::set<std::string> first2(parts.begin(),
                    parts.begin() + std::min<size_t>(2, parts.size()));
                if (platform_tag.empty() &&
                    first2 == std::set<std::string>{"aes", "hls"}) {
                    platform_tag = it->first;
                    featureset_str = parts.empty() ? "" : parts[0];
                    for (size_t i = 1; i < parts.size(); ++i)
                        featureset_str += "," + parts[i];
                }
                if (subs_platform.empty() && parts.size() > 2 &&
                    parts[2] == "outband-webvtt") {
                    subs_platform = it->first;
                    subs_featureset = parts[0];
                    for (size_t i = 1; i < parts.size(); ++i)
                        subs_featureset += "," + parts[i];
                }
            }
        }
    }
    if (platform_tag.empty())
        throw ExtractorError("No downloads available");
    std::string playlist_url = attr("data-video-playlist")
        .value_or(attr("data-video-id").value_or(""));
    std::string hmac = attr("data-video-hmac").value_or("");
    for (auto& c : hmac) c = std::toupper((unsigned char)c);
    auto call_api = [&](const std::string& pt, const std::string& fs,
                        bool fatal) -> std::optional<Value> {
        return ctx.json(playlist_url, video_id, fatal, std::nullopt,
                        {{"platformTag", pt}, {"featureset", fs}},
                        {{"Accept", "application/vnd.itv.vod.playlist.v2+json"},
                         {"Content-Type", "application/json"},
                         {"hmac", hmac}});
    };
    auto playlist = call_api(platform_tag, featureset_str, true);
    Value video_data = info_obj();
    if (playlist) {
        const Value* pl = jget(*playlist, "Playlist");
        const Value* vd = pl ? jget(*pl, "Video") : nullptr;
        if (vd) video_data = *vd;
    }
    auto base = jstr(video_data, "Base");
    std::vector<Value> formats;
    const Value* mfs = jget(video_data, "MediaFiles");
    if (mfs && mfs->is_array())
        for (auto& mf : mfs->as_array()) {
            auto href = jstr(mf, "Href");
            if (!href || href->empty()) continue;
            std::string full = base ? *base + *href : *href;
            if (determine_ext(full).value_or("") == "m3u8") {
                M3u8Opts o; o.ext = std::string("mp4");
                o.m3u8_id = std::string("hls"); o.fatal = false;
                o.entry_protocol = std::string("m3u8_native");
                for (auto& f : ctx.m3u8_formats(full, video_id, o))
                    formats.push_back(f);
            } else {
                Value f = info_obj(); f.set("url", Value(full));
                formats.push_back(f);
            }
        }
    Value subtitles = info_obj();
    if (!subs_platform.empty()) {
        auto sp = call_api(subs_platform, subs_featureset, false);
        if (sp) {
            const Value* pl = jget(*sp, "Playlist");
            const Value* vd = pl ? jget(*pl, "Video") : nullptr;
            const Value* subs = vd ? jget(*vd, "Subtitles") : nullptr;
            Value::Array en;
            if (subs && subs->is_array())
                for (auto& s : subs->as_array()) {
                    auto href = jstr(s, "Href");
                    if (href && url_or_none(*href)) {
                        Value e = info_obj(); e.set("url", Value(*href));
                        en.push_back(e);
                    }
                }
            if (!en.empty()) subtitles.set("en", Value(en));
        }
    }
    Value::Array thumbs;
    if (auto poster = attr("data-video-posterframe")) {
        std::string big = *poster;
        for (auto [a, b] : {std::pair<std::string, std::string>{"{width}", "1920"},
                            {"{height}", "1080"}, {"{quality}", "100"},
                            {"{blur}", "0"}, {"{bg}", "false"}}) {
            size_t p = 0;
            while ((p = big.find(a, p)) != std::string::npos) {
                big.replace(p, a.size(), b); p += b.size();
            }
        }
        Value t = info_obj();
        t.set("url", Value(big)); t.set("width", Value(1920.0));
        t.set("height", Value(1080.0));
        thumbs.push_back(t);
    }
    if (auto og = meta_opt2({"og:image", "twitter:image"}, *webpage)) {
        Value t = info_obj(); t.set("url", Value(*og));
        thumbs.push_back(t);
    }
    Value info = info_obj();
    info.set("id", Value(video_id));
    set_str(info, "title", meta_opt2({"og:title", "twitter:title"}, *webpage));
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    auto dur_s = jstr(video_data, "Duration");
    auto dur = dur_s ? parse_duration(*dur_s) : std::nullopt;
    info.set("duration", dur ? Value(*dur) : Value());
    auto syn = rx_opt(
        {R"RE(class="[^"]*episode-info__synopsis[^"]*"[^>]*>(.*?)</)RE"},
        *webpage, "synopsis");
    set_str(info, "description", syn ? clean_html(syn) : std::nullopt);
    info.set("thumbnails", Value(thumbs));
    return info;
IE_END

IE_CLASS(ITVBTCCIE, "ITV:BTCC",
         R"RE(https?://(?:www\.)?itv\.com/(?:news|btcc)/(?:[^/]+/)*(?P<id>[^/?#&]+))RE")
    std::string playlist_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value next = search_nextjs_data(*webpage, playlist_id, false,
                                    Value(info_obj()));
    Value::Array entries;
    const Value* props = jget(next, "props");
    const Value* pp = props ? jget(*props, "pageProps") : nullptr;
    const Value* article = pp ? jget(*pp, "article") : nullptr;
    const Value* body = article ? jget(*article, "body") : nullptr;
    const Value* content = body ? jget(*body, "content") : nullptr;
    if (content && content->is_array())
        for (auto& video : content->as_array()) {
            const Value* d = jget(video, "data");
            if (!d) continue;
            if (jstr(*d, "name").value_or("") != "Brightcove" &&
                jstr(*d, "type").value_or("") != "Brightcove")
                continue;
            auto vid = jstr_or_num(*d, "id");
            auto account = jstr_or_num(*d, "accountId");
            auto player = jstr_or_num(*d, "playerId");
            if (!vid || !account || !player) continue;
            std::string bc = "http://players.brightcove.net/" + *account +
                             "/" + *player + "_default/index.html?videoId=" +
                             *vid;
            entries.push_back(url_result(bc, std::string("BrightcoveNew"),
                                         vid));
        }
    return playlist_result(Value(entries), playlist_id,
                           og_opt("title", *webpage));
IE_END

// ---- nova.py ----
void nova_process(ExtractContext& ctx, const Value& fl,
                  const std::string& format_id, const std::string& video_id,
                  std::vector<Value>& formats, bool& has_drm) {
    std::vector<Value> list;
    if (fl.is_array()) list = fl.as_array(); else list = {fl};
    for (auto& fd : list) {
        if (!fd.is_object()) continue;
        const Value* drm = jget(fd, "drm");
        if (drm && jstr(*drm, "keySystem")) { has_drm = true; continue; }
        auto furl = jstr(fd, "src");
        if (!furl || !url_or_none(*furl)) continue;
        auto ftype = jstr(fd, "type").value_or("");
        std::string ext = determine_ext(*furl).value_or("");
        if (ftype == "application/x-mpegURL" || format_id == "HLS" ||
            ext == "m3u8") {
            M3u8Opts o; o.ext = std::string("mp4");
            o.m3u8_id = std::string("hls"); o.fatal = false;
            o.entry_protocol = std::string("m3u8_native");
            for (auto& f : ctx.m3u8_formats(*furl, video_id, o))
                formats.push_back(f);
        } else if (ftype == "application/dash+xml" || format_id == "DASH" ||
                   ext == "mpd") {
            ManifestOpts o; o.mpd_id = std::string("dash"); o.fatal = false;
            for (auto& f : ctx.mpd_formats(*furl, video_id, o))
                formats.push_back(f);
        } else {
            Value f = info_obj(); f.set("url", Value(*furl));
            formats.push_back(f);
        }
    }
}

IE_CLASS(NovaEmbedIE, "Nova:embed",
         R"RE(https?://media(?:tn)?\.cms\.nova\.cz/embed/(?P<id>[^/?#&]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    bool has_drm = false;
    std::optional<long long> duration;
    std::vector<Value> formats;
    Value player = search_json("player:", *webpage, "player", video_id,
                               R"RE(;\s*</script>)RE", R"RE({(?s:.+)})RE",
                               false, Value(info_obj()));
    const Value* lib = jget(player, "lib");
    const Value* source = lib ? jget(*lib, "source") : nullptr;
    const Value* sources = source ? jget(*source, "sources") : nullptr;
    if (sources && sources->is_array())
        for (auto& s : sources->as_array())
            nova_process(ctx, s, "", video_id, formats, has_drm);
    const Value* si = jget(player, "sourceInfo");
    if (si) duration = jll(*si, "duration");
    if (formats.empty() && !has_drm) {
        // legacy path reduced: tracks object in Player.init(...)
        Value legacy = search_json(R"RE(Player\.init\s*\([^,]+,)RE", *webpage,
                                   "player", video_id, "", R"RE({(?s:.+)})RE",
                                   false, Value(info_obj()));
        const Value* tracks = jget(legacy, "tracks");
        if (tracks && tracks->is_object())
            for (auto& kv : tracks->as_object())
                nova_process(ctx, kv.second, kv.first, video_id, formats,
                             has_drm);
        if (!duration) duration = jll(legacy, "duration");
    }
    if (formats.empty() && has_drm)
        throw ExtractorError("This video is DRM protected");
    auto title = og_opt("title", *webpage);
    if (!title)
        title = rx_opt({R"RE(<value>([^<]+))RE",
                        R"RE(videoTitle\s*:\s*"([^"]+))RE",
                        R"RE(videoTitle\s*:\s*'([^']+))RE"},
                       *webpage, "title");
    auto thumbnail = og_opt("image", *webpage);
    if (!thumbnail)
        thumbnail = rx_opt({R"RE(poster\s*:\s*"([^"]+))RE",
                            R"RE(poster\s*:\s*'([^']+))RE"},
                           *webpage, "thumbnail");
    if (auto d = rx_opt({R"RE(videoDuration\s*:\s*(\d+))RE"}, *webpage,
                        "duration"))
        duration = int_or_none(Value(*d));
    Value info = info_obj();
    info.set("id", Value(video_id));
    set_str(info, "title", title);
    set_str(info, "thumbnail", thumbnail);
    set_ll(info, "duration", duration);
    info.set("formats", formats_value(formats));
    return info;
IE_END

IE_CLASS(NovaIE, "Nova",
         R"RE(https?://(?:[^.]+\.)?(?P<site>tv(?:noviny)?|tn|novaplus|vymena|fanda|krasna|doma|prask)\.nova\.cz/(?:[^/]+/)+(?P<id>[^/]+?)(?:\.html|/|$))RE")
    std::string display_id = match_id(url).value_or("");
    auto site = rx_opt(
        {R"RE(https?://(?:[^.]+\.)?(tv(?:noviny)?|tn|novaplus|vymena|fanda|krasna|doma|prask)\.nova\.cz/)RE"},
        url, "site").value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto description = og_opt("description", *webpage);
    if (description) description = clean_html(description);
    std::optional<std::string> upload_date;
    if (site == "novaplus") {
        auto d = rx_opt({R"RE((\d{1,2}-\d{1,2}-\d{4})$)RE"}, display_id,
                        "upload date");
        if (d) upload_date = unified_strdate(*d);
    } else if (site == "fanda") {
        auto d = rx_opt(
            {R"RE(<span class="date_time">(\d{1,2}\.\d{1,2}\.\d{4}))RE"},
            *webpage, "upload date");
        if (d) upload_date = unified_strdate(*d);
    }
    auto embed_id = rx_opt(
        {R"RE(<iframe[^>]+\bsrc=["'](?:https?:)?//media(?:tn)?\.cms\.nova\.cz/embed/([^/?#&"']+))RE"},
        *webpage, "embed url");
    if (embed_id) {
        Value extra = info_obj();
        set_str(extra, "description", description);
        set_str(extra, "upload_date", upload_date);
        return url_result("https://media.cms.nova.cz/embed/" + *embed_id,
                          std::string("Nova:embed"), embed_id, std::nullopt,
                          true, extra);
    }
    std::string video_id = rx_fatal(
        {R"RE((?:media|video_id)\s*:\s*'(\d+)')RE", R"RE(media=(\d+))RE",
         R"RE(id="article_video_(\d+)")RE", R"RE(id="player_(\d+)")RE"},
        *webpage, "video id");
    auto config_url = rx_opt(
        {R"RE(src="(https?://(?:tn|api)\.nova\.cz/bin/player/videojs/config\.php\?[^"]+)")RE"},
        *webpage, "config url");
    std::map<std::string, std::string> config_params;
    if (!config_url) {
        std::string site_id = rx_opt({R"RE(site=(\d+))RE"}, *webpage,
                                     "site id")
            .value_or((site == "fanda" || site == "tn" || site == "doma")
                          ? "30" : "23000");
        config_url = "https://api.nova.cz/bin/player/videojs/config.php";
        config_params = {{"site", site_id}, {"media", video_id},
                         {"quality", "3"}, {"version", "1"}};
    }
    auto config = ctx.json(*config_url, display_id, true, std::nullopt,
                           config_params);
    Value cfg = config ? *config : info_obj();
    const Value* mf = jget(cfg, "mediafile");
    Value mediafile = mf ? *mf : info_obj();
    std::string video_url = jstr(mediafile, "src").value_or("");
    std::vector<Value> formats;
    auto rtmp = rx_opt({R"RE(^(rtmpe?://[^/]+/[^/]+?)/&*(.+)$)RE"}, video_url,
                       "rtmp");
    if (rtmp) {
        Value f = info_obj();
        f.set("url", Value(*rtmp));
        set_str(f, "app",
                rx_opt({R"RE(^rtmpe?://[^/]+/([^/]+?)/)RE"}, video_url, "app"));
        set_str(f, "play_path",
                rx_opt({R"RE(^rtmpe?://[^/]+/[^/]+?/&*(.+)$)RE"}, video_url,
                       "playpath"));
        f.set("player_path", Value(
            "http://tvnoviny.nova.cz/static/shared/app/videojs/video-js.swf"));
        f.set("ext", Value("flv"));
        formats.push_back(f);
    } else {
        Value f = info_obj(); f.set("url", Value(video_url));
        formats.push_back(f);
    }
    const Value* meta = jget(mediafile, "meta");
    auto title = meta ? jstr(*meta, "title") : std::nullopt;
    if (!title || title->empty()) title = og_opt("title", *webpage);
    Value info = info_obj();
    info.set("id", Value(video_id));
    info.set("display_id", Value(display_id));
    set_str(info, "title", title);
    set_str(info, "description", description);
    set_str(info, "upload_date", upload_date);
    set_str(info, "thumbnail", jstr(cfg, "poster"));
    info.set("formats", formats_value(formats));
    return info;
IE_END

// ---- sohu.py ----
IE_CLASS(SohuIE, "Sohu",
         R"RE(https?://(?P<mytv>my\.)?tv\.sohu\.com/.+?/(?:n)?(?P<id>\d+)\.shtml.*?)RE")
    // conditional (?(mytv)|n) dropped; mytv detected from host
    bool mytv = url.find("://my.tv.sohu.com") != std::string::npos;
    std::string video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    std::string title = og_opt("title", *webpage).value_or("");
    for (auto suffix : {" - 搜狐视频"}) {
        std::string s = suffix;
        if (title.size() >= s.size() &&
            title.compare(title.size() - s.size(), s.size(), s) == 0)
            title = title.substr(0, title.size() - s.size());
    }
    std::string vid = rx_fatal({R"RE(var vid ?= ?"(\d+)")RE",
                                R"RE(var vid ?= ?'(\d+)')RE"},
                               *webpage, "video path");
    auto fetch_data = [&](const std::string& vid_id) -> Value {
        std::string base = mytv
            ? "http://my.tv.sohu.com/play/videonew.do?vid="
            : "http://hot.vrs.sohu.com/vrs_flash.action?vid=";
        auto r = ctx.json(base + vid_id, video_id);
        return r ? *r : info_obj();
    };
    Value vid_data = fetch_data(vid);
    if (jll(vid_data, "play").value_or(0) != 1) {
        if (jll(vid_data, "status").value_or(0) == 12)
            throw ExtractorError("Sohu said: There's something wrong in the video.");
        throw ExtractorError(
            "Sohu said: The video is only licensed to users in Mainland China.");
    }
    const Value* data_p = jget(vid_data, "data");
    Value data = data_p ? *data_p : info_obj();
    std::map<std::string, Value> formats_json;
    for (auto fid : {"nor", "high", "super", "ori", "h2644k", "h2654k"}) {
        auto vid_id = jstr_or_num(data, std::string(fid) + "Vid");
        if (!vid_id || *vid_id == "0") continue;
        formats_json[fid] = (*vid_id == vid) ? vid_data : fetch_data(*vid_id);
    }
    long long part_count = jll(data, "totalBlocks").value_or(0);
    Value::Array playlist;
    for (long long i = 0; i < part_count; ++i) {
        std::vector<Value> formats;
        for (auto& [format_id, format_data] : formats_json) {
            std::string allot = jstr(format_data, "allot").value_or("");
            const Value* fd_p = jget(format_data, "data");
            Value fd = fd_p ? *fd_p : info_obj();
            std::optional<std::string> clip_url;
            for (auto k : {"clipsURL", "mp4PlayUrl"}) {
                const Value* arr = jget(fd, k);
                if (arr && arr->is_array() &&
                    i < (long long)arr->as_array().size()) {
                    auto& e = arr->as_array()[i];
                    if (e.is_string() && url_or_none(e.as_string()))
                        clip_url = e.as_string();
                }
                if (clip_url) break;
            }
            if (!clip_url)
                throw ExtractorError("Unable to extract url for clip " +
                                     std::to_string(i));
            std::string su_i;
            const Value* su = jget(fd, "su");
            if (su && su->is_array() && i < (long long)su->as_array().size() &&
                su->as_array()[i].is_string())
                su_i = su->as_array()[i].as_string();
            std::string video_url = "newflv.sohu.ccgslb.net";
            std::optional<std::string> cdn_id;
            int retries = 0;
            while (video_url.find("newflv.sohu.ccgslb.net") !=
                   std::string::npos) {
                std::map<std::string, std::string> params = {
                    {"prot", "9"}, {"file", *clip_url}, {"new", su_i},
                    {"prod", "h5n"}, {"rb", "1"}};
                if (cdn_id) params["idc"] = *cdn_id;
                auto part = ctx.json("http://" + allot + "/", video_id, true,
                                     std::nullopt, params);
                Value pv = part ? *part : info_obj();
                video_url = jstr(pv, "url").value_or("");
                cdn_id = jstr(pv, "nid");
                if (++retries > 5)
                    throw ExtractorError("Failed to get video URL");
            }
            Value f = info_obj();
            f.set("url", Value(video_url));
            f.set("format_id", Value(format_id));
            const Value* bytes = jget(fd, "clipsBytes");
            std::optional<long long> fsize;
            if (bytes && bytes->is_array() &&
                i < (long long)bytes->as_array().size())
                fsize = int_or_none(bytes->as_array()[i]);
            set_ll(f, "filesize", fsize);
            set_ll(f, "width", jll(fd, "width"));
            set_ll(f, "height", jll(fd, "height"));
            set_ll(f, "fps", jll(fd, "fps"));
            formats.push_back(f);
        }
        Value entry = info_obj();
        entry.set("id", Value(video_id + "_part" + std::to_string(i + 1)));
        entry.set("title", Value(title));
        const Value* durs = jget(data, "clipsDuration");
        Value dur;
        if (durs && durs->is_array() && i < (long long)durs->as_array().size())
            dur = durs->as_array()[i];
        entry.set("duration", dur);
        entry.set("formats", formats_value(formats));
        playlist.push_back(entry);
    }
    Value info = info_obj();
    if (playlist.size() == 1) {
        info = playlist[0];
        info.set("id", Value(video_id));
    } else {
        info.set("_type", Value("multi_video"));
        info.set("entries", Value(playlist));
        info.set("id", Value(video_id));
        info.set("title", Value(title));
        const Value* td = jget(data, "totalDuration");
        info.set("duration", td ? *td : Value());
    }
    std::optional<long long> publish;
    if (mytv) {
        auto pt = rx_opt(
            {R"RE(publishTime:\s*"(\d+-\d+-\d+ \d+:\d+)")RE",
             R"RE(publishTime:\s*'(\d+-\d+-\d+ \d+:\d+)')RE"},
            *webpage, "publish time");
        if (pt) publish = parse_iso8601(*pt, ' ');
    } else {
        auto tat = jstr(vid_data, "tv_application_time");
        if (tat) publish = parse_iso8601(*tat);
    }
    info.set("timestamp",
             publish ? Value((double)(*publish - 8 * 3600)) : Value());
    set_str(info, "alt_title", jstr(data, "subName"));
    const Value* wm = jget(vid_data, "wm_data");
    set_str(info, "uploader", wm ? jstr(*wm, "wm_username") : std::nullopt);
    auto thumb = jstr(data, "coverImg");
    set_str(info, "thumbnail",
            thumb && url_or_none(*thumb) ? thumb : std::nullopt);
    Value::Array tags;
    if (auto tag = jstr(data, "tag")) {
        std::string rest = *tag;
        while (!rest.empty()) {
            auto sp = rest.find(' ');
            std::string t = rest.substr(0, sp);
            if (!t.empty()) tags.push_back(Value(t));
            if (sp == std::string::npos) break;
            rest = rest.substr(sp + 1);
        }
    }
    info.set("tags", Value(tags));
    return info;
IE_END

IE_CLASS(SohuVIE, "Sohu:v",
         R"RE(https?://tv\.sohu\.com/v/(?P<id>[\w=-]+)\.html(?:$|[#?]))RE")
    std::string encoded_id = match_id(url).value_or("");
    std::string b64 = encoded_id;
    for (auto& c : b64) {
        if (c == '-') c = '+';
        if (c == '_') c = '/';
    }
    while (b64.size() % 4) b64 += "=";
    std::string path = base64_decode_str(b64);
    bool numeric = rx_opt({R"RE(^\d+/n\d+\.shtml)RE"}, path, "path").has_value();
    std::string subdomain = numeric ? "tv" : "my.tv";
    auto target = urljoin("http://" + subdomain + ".sohu.com/", path);
    return url_result(target.value_or(path), std::string("Sohu"));
IE_END

// ---- loom.py ----
Value loom_graphql(ExtractContext& ctx, const std::string& op,
                   const std::string& video_id, bool fatal) {
    auto r = ctx.json("https://www.loom.com/graphql", video_id, fatal,
                      std::nullopt,
                      {{"operationName", op}, {"videoId", video_id}},
                      {{"Accept", "application/json"},
                       {"Content-Type", "application/json"},
                       {"graphql-operation-name", op},
                       {"Origin", "https://www.loom.com"}});
    return r ? *r : info_obj();
}

IE_CLASS(LoomIE, "loom",
         R"RE(https?://(?:www\.)?loom\.com/(?:share|embed)/(?P<id>[\da-f]{32}))RE")
    std::string video_id = match_id(url).value_or("");
    Value meta_resp = loom_graphql(ctx, "GetVideoSSR", video_id, false);
    Value metadata = info_obj();
    {
        const Value* d = jget(meta_resp, "data");
        const Value* gv = d ? jget(*d, "getVideo") : nullptr;
        if (gv) metadata = *gv;
    }
    if (jstr(metadata, "__typename").value_or("") ==
        "VideoPasswordMissingOrIncorrect")
        throw ExtractorError(
            "This video is password-protected, use the --video-password option");
    Value video_data = loom_graphql(ctx, "GetVideoSource", video_id, true);
    Value chapter_data = loom_graphql(ctx, "FetchChapters", video_id, false);
    const Value* vp = jget(metadata, "video_properties");
    Value vprops = vp ? *vp : info_obj();
    auto duration = jll(vprops, "duration");

    std::vector<Value> formats;
    auto add_format = [&](const std::optional<std::string>& furl,
                          const std::string& fid, long long quality) {
        if (!furl || !url_or_none(*furl)) return;
        std::string ext = determine_ext(*furl).value_or("");
        if (ext == "m3u8") {
            std::string fixed = *furl;
            auto p = fixed.find("-split.m3u8");
            if (p != std::string::npos) fixed.replace(p, 11, ".m3u8");
            M3u8Opts o; o.ext = std::string("mp4");
            o.m3u8_id = "hls-" + fid; o.fatal = false;
            for (auto& f : ctx.m3u8_formats(fixed, video_id, o))
                formats.push_back(f);
        } else if (ext == "mpd") {
            ManifestOpts o; o.mpd_id = "dash-" + fid; o.fatal = false;
            for (auto& f : ctx.mpd_formats(*furl, video_id, o)) {
                f.set("quality", Value((double)quality));
                formats.push_back(f);
            }
        } else {
            Value f = info_obj();
            f.set("url", Value(*furl));
            f.set("ext", Value(ext));
            f.set("format_id", Value("http-" + fid));
            f.set("quality", Value((double)quality));
            set_ll(f, "width", jll(vprops, "width"));
            set_ll(f, "height", jll(vprops, "height"));
            const Value* mic = jget(vprops, "microphone_enabled");
            if (mic && mic->is_bool() && !mic->as_bool())
                f.set("acodec", Value("none"));
            formats.push_back(f);
        }
    };
    auto url_api = [&](const std::string& endpoint) {
        auto r = ctx.json("https://www.loom.com/api/campaigns/sessions/" +
                              video_id + "/" + endpoint,
                          video_id, false);
        return r ? jstr(*r, "url") : std::nullopt;
    };
    auto raw_url = url_api("raw-url");
    add_format(raw_url, "raw", 1);
    auto transcoded_url = url_api("transcoded-url");
    add_format(transcoded_url, "transcoded", -1);
    std::optional<std::string> cdn_url;
    {
        const Value* d = jget(video_data, "data");
        const Value* gv = d ? jget(*d, "getVideo") : nullptr;
        const Value* cdn = gv ? jget(*gv, "nullableRawCdnUrl") : nullptr;
        if (cdn) cdn_url = jstr(*cdn, "url");
    }
    auto strip_query = [](const std::string& u) {
        return u.substr(0, u.find('?'));
    };
    if (cdn_url && url_or_none(*cdn_url) &&
        (!raw_url || strip_query(*cdn_url) != strip_query(*raw_url)) &&
        (!transcoded_url ||
         strip_query(*cdn_url) != strip_query(*transcoded_url)))
        add_format(cdn_url, "cdn", 0);

    Value subtitles = info_obj();
    {
        Value subs_data = loom_graphql(ctx, "FetchVideoTranscript", video_id,
                                       false);
        const Value* d = jget(subs_data, "data");
        const Value* tr = d ? jget(*d, "fetchVideoTranscript") : nullptr;
        Value::Array en;
        if (tr) {
            for (auto k : {"source_url", "captions_source_url"}) {
                auto u = jstr(*tr, k);
                if (u && url_or_none(*u)) {
                    Value e = info_obj(); e.set("url", Value(*u));
                    en.push_back(e);
                }
            }
        }
        if (!en.empty()) subtitles.set("en", Value(en));
    }
    Value info = info_obj();
    info.set("id", Value(video_id));
    set_ll(info, "duration", duration);
    std::optional<std::string> chapter_text;
    {
        const Value* d = jget(chapter_data, "data");
        const Value* ch = d ? jget(*d, "fetchVideoChapters") : nullptr;
        if (ch) chapter_text = jstr(*ch, "content");
    }
    std::optional<double> dur_d;
    if (duration) dur_d = (double)*duration;
    auto chapters = chapter_text
        ? extract_chapters_from_description(*chapter_text, dur_d)
        : std::nullopt;
    info.set("chapters", chapters ? *chapters : Value());
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    set_str(info, "title", jstr(metadata, "name"));
    set_str(info, "description", jstr(metadata, "description"));
    const Value* owner = jget(metadata, "owner");
    set_str(info, "uploader",
            owner ? jstr(*owner, "display_name") : std::nullopt);
    auto created = jstr(metadata, "createdAt");
    set_ll(info, "timestamp",
           created ? parse_iso8601(*created) : std::nullopt);
    return info;
IE_END

void loom_folder_entries(ExtractContext& ctx, const std::string& folder_id,
                         const Value* initial, Value::Array& entries) {
    Value data;
    if (initial) {
        data = *initial;
    } else {
        auto r = ctx.json("https://www.loom.com/v1/folders/" + folder_id,
                          folder_id, true, std::nullopt,
                          {{"limit", "10000"}});
        data = r ? *r : info_obj();
    }
    const Value* videos = jget(data, "videos");
    if (videos && videos->is_array())
        for (auto& v : videos->as_array()) {
            auto vid = jstr_or_num(v, "id");
            if (!vid) continue;
            entries.push_back(url_result(
                "https://www.loom.com/share/" + *vid, std::string("loom"),
                vid, jstr(v, "name")));
        }
    const Value* folders = jget(data, "folders");
    if (folders && folders->is_array())
        for (auto& f : folders->as_array()) {
            auto sub = jstr_or_num(f, "id");
            if (sub && *sub != folder_id)
                loom_folder_entries(ctx, *sub, nullptr, entries);
        }
}

IE_CLASS(LoomFolderIE, "loom:folder",
         R"RE(https?://(?:www\.)?loom\.com/share/folder/(?P<id>[\da-f]{32}))RE")
    std::string playlist_id = match_id(url).value_or("");
    auto r = ctx.json("https://www.loom.com/v1/folders/" + playlist_id,
                      playlist_id, true, std::nullopt, {{"limit", "10000"}});
    Value data = r ? *r : info_obj();
    Value::Array entries;
    loom_folder_entries(ctx, playlist_id, &data, entries);
    const Value* folder = jget(data, "folder");
    auto name = folder ? jstr(*folder, "name") : std::nullopt;
    return playlist_result(Value(entries), playlist_id, name);
IE_END

}  // namespace

void register_group67_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<ERRJupiterIE>());
    out.push_back(std::make_shared<ERRArhiivIE>());
    out.push_back(std::make_shared<ITVIE>());
    out.push_back(std::make_shared<ITVBTCCIE>());
    out.push_back(std::make_shared<NovaEmbedIE>());
    out.push_back(std::make_shared<NovaIE>());
    out.push_back(std::make_shared<SohuIE>());
    out.push_back(std::make_shared<SohuVIE>());
    out.push_back(std::make_shared<LoomFolderIE>());  // before Loom share
    out.push_back(std::make_shared<LoomIE>());
}

}  // namespace ytdlp
