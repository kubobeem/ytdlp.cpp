// Site extractors, group 69. See extractors_group69.hpp.
#include "extractors_group69.hpp"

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




// Deviations: PlaySuisse login omitted (injected fetcher assumed
// authenticated, no id_token appended), GraphQL POST query-ized;
// NaverLive HMAC signing (msgpad/md) omitted; CeskaTelevize POST
// bodies query-ized, redirect final_url unavailable (input url path
// used); Known* error styling (_format_err) plain; ERTFlix POST data
// query-ized; GoogleDrive source-file request / confirmation page
// omitted (fetcher returns no headers), hard-coded api key not
// embedded (empty key), folder batch POST query-ized.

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

// ---- playsuisse.py ----
Value playsuisse_single(ExtractContext& ctx, const Value& media_data) {
    Value::Array thumbs;
    if (media_data.is_object())
        for (auto& kv : media_data.as_object())
            if (kv.first.rfind("thumbnail", 0) == 0 && kv.second.is_object()) {
                Value t = info_obj();
                set_str(t, "id", jstr_or_num(kv.second, "id"));
                set_str(t, "url", jstr(kv.second, "url"));
                thumbs.push_back(t);
            }
    std::vector<Value> formats;
    Value subtitles = info_obj();
    const Value* medias = jget(media_data, "medias");
    std::string mid = jstr_or_num(media_data, "id").value_or("");
    if (medias && medias->is_array())
        for (auto& media : medias->as_array()) {
            auto u = jstr(media, "url");
            if (!u || jstr(media, "type").value_or("") != "HLS") continue;
            add_m3u8(ctx, *u, mid, formats, subtitles);
        }
    Value info = info_obj();
    info.set("thumbnails", Value(thumbs));
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    set_str(info, "id", jstr_or_num(media_data, "id"));
    set_str(info, "title", jstr(media_data, "name"));
    auto desc = jstr(media_data, "descriptionLong");
    if (!desc) desc = jstr(media_data, "description");
    set_str(info, "description", desc);
    info.set("genres", str_array(media_data, "contentTypes"));
    info.set("creators", str_array(media_data, "directors"));
    info.set("cast", str_array(media_data, "mainCast"));
    Value::Array countries;
    const Value* pc = jget(media_data, "productionCountries");
    if (pc && pc->is_array())
        for (auto& e : pc->as_array())
            if (e.is_string()) countries.push_back(e);
    std::string loc;
    for (size_t i = 0; i < countries.size(); ++i) {
        if (i) loc += "; ";
        loc += countries[i].as_string();
    }
    set_str(info, "location",
            loc.empty() ? std::nullopt : std::optional<std::string>(loc));
    auto year = jstr_or_num(media_data, "year");
    set_ll(info, "release_year",
           year && year->size() >= 4
               ? int_or_none(Value(year->substr(0, 4)))
               : std::nullopt);
    set_ll(info, "duration", jll(media_data, "duration"));
    set_str(info, "series", jstr(media_data, "seriesName"));
    set_ll(info, "season_number", jll(media_data, "seasonNumber"));
    auto ep_num = jll(media_data, "episodeNumber");
    set_str(info, "episode",
            ep_num ? jstr(media_data, "name") : std::nullopt);
    set_ll(info, "episode_number", ep_num);
    return info;
}
IE_CLASS(PlaySuisseIE, "PlaySuisse",
         R"RE(https?://(?:www\.)?playsuisse\.ch/(?:watch|detail)/(?:[^#]*[?&]episodeId=)?(?P<id>[0-9]+))RE")
    std::string media_id = match_id(url).value_or("");
    auto locale = qs_first(url, "locale").value_or("de");
    auto r = ctx.json("https://www.playsuisse.ch/api/graphql", media_id,
                      true, std::nullopt,
                      {{"operationName", "AssetWatch"},
                       {"assetId", media_id}},
                      {{"Content-Type", "application/json"},
                       {"locale", locale}});
    Value resp = r ? *r : info_obj();
    const Value* data = jget(resp, "data");
    const Value* asset = data ? jget(*data, "assetV2") : nullptr;
    Value media_data = asset ? *asset : info_obj();
    Value info = playsuisse_single(ctx, media_data);
    const Value* episodes = jget(media_data, "episodes");
    if (episodes && episodes->is_array() && !episodes->as_array().empty()) {
        Value::Array entries;
        for (auto& ep : episodes->as_array())
            entries.push_back(playsuisse_single(ctx, ep));
        info.set("_type", Value("playlist"));
        info.set("entries", Value(entries));
    }
    return info;
IE_END

// ---- naver.py (NaverLive only; Naver already ported) ----
IE_CLASS(NaverLiveIE, "Naver:live",
         R"RE(https?://(?:m\.)?tv(?:cast)?\.naver\.com/l/(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto r = ctx.json("https://apis.naver.com/now_web2/now_web_api/v1"
                      "/live-end/normal/" + video_id +
                          "/play-info?renewLastPlayDate=true",
                      video_id);
    Value resp = r ? *r : info_obj();
    const Value* result = jget(resp, "result");
    Value data = result ? *result : resp;
    const Value* live = jget(data, "live");
    Value live_v = live ? *live : info_obj();
    auto status = jstr(live_v, "liveStatus");
    if (status && *status == "CLOSED")
        throw ExtractorError("Stream is offline.");
    if (!status || *status != "OPENED")
        throw ExtractorError("Unknown status " +
                             (status ? *status : std::string("None")));
    std::vector<Value> formats;
    auto body = jstr(data, "playbackBody");
    if (body) {
        auto parsed = parse_json_ie(*body, video_id, nullptr, false);
        if (parsed) {
            const Value* media = jget(*parsed, "media");
            if (media && media->is_array() && !media->as_array().empty())
                if (auto path = jstr(media->as_array()[0], "path")) {
                    M3u8Opts o; o.ext = std::string("mp4");
                    o.live = true; o.fatal = false;
                    formats = ctx.m3u8_formats(*path, video_id, o);
                }
        }
    }
    Value info = info_obj();
    info.set("id", Value(video_id));
    info.set("formats", formats_value(formats));
    set_str(info, "title", jstr(live_v, "title"));
    set_str(info, "channel", jstr(live_v, "channelName"));
    set_str(info, "channel_id", jstr_or_num(live_v, "channelId"));
    set_str(info, "description", jstr(live_v, "description"));
    auto likes = jll(live_v, "likeCount");
    if (!likes) likes = jll(live_v, "likeItCount");
    set_ll(info, "like_count", likes);
    auto thumb = jstr(live_v, "thumbnailImageUrl");
    set_str(info, "thumbnail",
            thumb && url_or_none(*thumb) ? thumb : std::nullopt);
    auto start = jstr(live_v, "startTime");
    if (!start) start = jstr(live_v, "startDateTime");
    if (!start) start = jstr(live_v, "startYmdt");
    set_ll(info, "start_time",
           start ? parse_iso8601(*start) : std::nullopt);
    info.set("is_live", Value(true));
    return info;
IE_END

// ---- ceskatelevize.py ----
std::string ceska_fix_subs(const std::string& subs) {
    auto tc = [](long long msec) {
        long long c[4];
        long long divs[4] = {1000, 60, 60, 100};
        for (int i = 0; i < 4; ++i) { c[i] = msec % divs[i]; msec /= divs[i]; }
        char buf[32];
        snprintf(buf, sizeof(buf), "%02lld:%02lld:%02lld,%03lld",
                 c[3], c[2], c[1], c[0]);
        return std::string(buf);
    };
    std::string out;
    std::string rest = subs;
    bool first = true;
    while (true) {
        auto nl = rest.find('\n');
        std::string line = nl == std::string::npos ? rest : rest.substr(0, nl);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        auto m1 = rx_opt({R"RE(^\s*([0-9]+);\s*([0-9]+)\s+([0-9]+)\s*$)RE"},
                         line, "sub", "1");
        std::string emit = line;
        if (m1) {
            auto m2 = rx_opt({R"RE(^\s*[0-9]+;\s*([0-9]+)\s+)RE"}, line,
                             "sub", "1");
            auto m3 = rx_opt({R"RE(\s+([0-9]+)\s*$)RE"}, line, "sub", "1");
            if (m2 && m3)
                emit = *m1 + "\r\n" + tc(std::stoll(*m2)) + " --> " +
                       tc(std::stoll(*m3));
        }
        if (!first) out += "\r\n";
        out += emit;
        first = false;
        if (nl == std::string::npos) break;
        rest = rest.substr(nl + 1);
    }
    return out;
}
IE_CLASS(CeskaTelevizeIE, "CeskaTelevize",
         R"RE(https?://(?:www\.)?ceskatelevize\.cz/(?:ivysilani|porady|zive)/(?:[^/?#&]+/)*(?P<id>[^/#?]+))RE")
    std::string playlist_id = match_id(url).value_or("");
    auto page_r = ctx.webpage(url, playlist_id);
    std::string webpage = page_r ? *page_r : "";
    std::string path = rx_opt({R"RE(https?://[^/]+(/[^?#]*))RE"}, url,
                              "path").value_or(url);
    SearchOpts nofatal; nofatal.fatal = false;
    auto site_name = og_search_property({"site_name"}, webpage,
                                        std::nullopt, nofatal);
    if (!site_name) site_name = "Česká televize";
    auto playlist_title = og_search_title(webpage, nofatal);
    if (site_name && playlist_title) {
        for (const char* sep : {" — ", " | "}) {
            std::string needle = std::string(sep) + *site_name;
            auto pos = playlist_title->find(needle);
            if (pos != std::string::npos) {
                *playlist_title = playlist_title->substr(0, pos);
                break;
            }
        }
    }
    auto playlist_description =
        og_search_description(webpage, nofatal);
    if (playlist_description) {
        std::string d;
        for (size_t i = 0; i < playlist_description->size();) {
            if (playlist_description->compare(i, 2, "\xc2\xa0") == 0) {
                d += ' '; i += 2;
            } else d += (*playlist_description)[i++];
        }
        playlist_description = d;
    }
    std::string type_ = "IDEC";
    std::string idec;
    if (path.rfind("/porady", 0) == 0 ||
        path.find("/zive/") != std::string::npos) {
        Value nd = search_nextjs_data(webpage, playlist_id, false,
                                      Value::object({}));
        auto dig = [&](std::vector<std::string> keys) {
            const Value* cur = &nd;
            for (auto& k : keys) {
                cur = cur ? jget(*cur, k) : nullptr;
                if (!cur) return std::optional<std::string>();
            }
            return cur->is_string()
                       ? std::optional<std::string>(cur->as_string())
                       : jstr_or_num(Value::object({{"x", *cur}}), "x");
        };
        std::optional<std::string> found;
        if (path.find("/zive/") != std::string::npos) {
            found = dig({"props", "pageProps", "data", "liveBroadcast",
                         "current", "idec"});
        } else {
            found = dig({"props", "pageProps", "data", "show", "idec"});
            if (!found)
                found = dig({"props", "pageProps", "data", "mediaMeta",
                             "idec"});
            if (!found) {
                found = dig({"props", "pageProps", "data",
                             "videobonusDetail", "bonusId"});
                if (found) type_ = "bonus";
            }
        }
        if (!found) throw ExtractorError("Failed to find IDEC id");
        idec = *found;
        auto hash_r = ctx.webpage(
            "https://www.ceskatelevize.cz/v-api/iframe-hash/",
            playlist_id);
        std::string iframe_hash = hash_r ? *hash_r : "";
        auto player_r = ctx.webpage(
            "https://www.ceskatelevize.cz/ivysilani/embed/iFramePlayer.php",
            playlist_id, true, std::nullopt,
            {{"hash", iframe_hash}, {"origin", "iVysilani"},
             {"autoStart", "true"}, {type_, idec}});
        webpage = player_r ? *player_r : "";
    }
    const std::string not_avail =
        "This content is not available at your territory due to limited "
        "copyright.";
    if (webpage.find(not_avail + "</p>") != std::string::npos)
        throw ExtractorError(not_avail);
    if (webpage.find("Neplatný parametr pro videopřehrávač") !=
            std::string::npos ||
        webpage.find("IDEC nebyl nalezen") != std::string::npos)
        throw ExtractorError("no video with IDEC available");
    std::optional<std::string> pl_type, episode_id;
    auto pl_json = rx_opt({R"RE(getPlaylistUrl\(\[(\{.+?\})\])RE"}, webpage,
                          "playlist");
    if (pl_json) {
        auto parsed = parse_json_ie(*pl_json, playlist_id, nullptr, false);
        if (parsed) {
            pl_type = jstr(*parsed, "type");
            episode_id = jstr_or_num(*parsed, "id");
        }
    }
    if (!pl_type)
        pl_type = rx_opt(
            {R"RE(getPlaylistUrl\(\[\{"type":"(.+?)","id":".+?"\}\],)RE"},
            webpage, "type");
    if (!episode_id)
        episode_id = rx_opt(
            {R"RE(getPlaylistUrl\(\[\{"type":".+?","id":"(.+?)"\}\],)RE"},
            webpage, "episode_id");
    Value::Array entries;
    const char* uas[2] = {nullptr,
        "Mozilla/5.0 (X11; Linux x86_64; rv:10.0) AppleWebKit/533.20.25 "
        "(KHTML, like Gecko) Version/5.0.4 Safari/533.20.27"};
    for (int pass = 0; pass < 2; ++pass) {
        std::map<std::string, std::string> headers = {
            {"Content-type", "application/x-www-form-urlencoded"},
            {"x-addr", "127.0.0.1"},
            {"X-Requested-With", "XMLHttpRequest"},
            {"Referer", url}};
        if (uas[pass]) headers["User-Agent"] = uas[pass];
        auto r = ctx.json(
            "https://www.ceskatelevize.cz/ivysilani/ajax/"
            "get-client-playlist/",
            playlist_id, false, std::nullopt,
            {{"playlist[0][type]", pl_type.value_or("")},
             {"playlist[0][id]", episode_id.value_or("")},
             {"requestUrl", path},
             {"requestSource", "iVysilani"}},
            headers);
        if (!r) continue;
        auto playlist_url = jstr(*r, "url");
        if (!playlist_url) continue;
        if (*playlist_url == "error_region")
            throw ExtractorError(not_avail);
        auto r2 = ctx.json(url_unquote(*playlist_url), playlist_id, false,
                           std::nullopt, {}, {{"Referer", url}});
        if (!r2) continue;
        const Value* playlist = jget(*r2, "playlist");
        if (!playlist || !playlist->is_array()) continue;
        size_t playlist_len = playlist->as_array().size();
        size_t num = 0;
        for (auto& item : playlist->as_array()) {
            bool is_live = jstr(item, "type").value_or("") == "LIVE";
            std::vector<Value> formats;
            const Value* stream_urls = jget(item, "streamUrls");
            if (stream_urls && stream_urls->is_object())
                for (auto& kv : stream_urls->as_object()) {
                    if (!kv.second.is_string()) continue;
                    std::string stream_url = kv.second.as_string();
                    std::vector<Value> sf;
                    if (stream_url.find("playerType=flash") !=
                        std::string::npos) {
                        M3u8Opts o; o.ext = std::string("mp4");
                        o.m3u8_id = "hls-" + kv.first; o.fatal = false;
                        sf = ctx.m3u8_formats(stream_url, playlist_id, o);
                    } else {
                        ManifestOpts o; o.mpd_id = "dash-" + kv.first;
                        o.fatal = false;
                        sf = ctx.mpd_formats(stream_url, playlist_id, o);
                    }
                    for (auto& f : sf) {
                        if (stream_url.find("drmOnly=true") !=
                            std::string::npos)
                            f.set("has_drm", Value(true));
                        if (kv.first == "audioDescription")
                            f.set("source_preference", Value(-10.0));
                        formats.push_back(f);
                    }
                }
            if (uas[pass] && entries.size() == playlist_len &&
                num < entries.size()) {
                Value e = entries[num];
                const Value* cur = jget(e, "formats");
                Value::Array merged =
                    cur && cur->is_array() ? cur->as_array() : Value::Array{};
                for (auto& f : formats) merged.push_back(f);
                e.set("formats", Value(merged));
                entries[num] = e;
                ++num;
                continue;
            }
            auto item_id = jstr_or_num(item, "id");
            if (!item_id) item_id = jstr_or_num(item, "assetId");
            std::string title = jstr(item, "title").value_or("");
            Value subtitles = info_obj();
            if (jstr(item, "type").value_or("") == "VOD") {
                const Value* subs = jget(item, "subtitles");
                if (subs && subs->is_array() && !subs->as_array().empty())
                    if (auto sub_url = jstr(subs->as_array()[0], "url")) {
                        auto orig = ctx.webpage(
                            *sub_url, episode_id.value_or(playlist_id));
                        if (orig) {
                            Value e = info_obj();
                            e.set("ext", Value("srt"));
                            e.set("data", Value(ceska_fix_subs(*orig)));
                            subtitles.set("cs",
                                          Value(Value::Array{e}));
                        }
                    }
            }
            std::string final_title =
                playlist_len == 1
                    ? playlist_title.value_or(title)
                    : playlist_title.value_or("") + " (" + title + ")";
            Value e = info_obj();
            set_str(e, "id", item_id);
            e.set("title", Value(final_title));
            set_str(e, "description",
                    playlist_len == 1 ? playlist_description
                                      : std::nullopt);
            set_str(e, "thumbnail", jstr(item, "previewImageUrl"));
            const Value* dur = jget(item, "duration");
            auto dur_f = dur ? float_or_none(*dur) : std::nullopt;
            e.set("duration", dur_f ? Value(*dur_f) : Value());
            e.set("formats", formats_value(formats));
            e.set("subtitles", subtitles);
            e.set("is_live", Value(is_live));
            entries.push_back(e);
            ++num;
        }
    }
    if (entries.size() == 1) return entries[0];
    return playlist_result(Value(entries), playlist_id, playlist_title,
                           playlist_description);
IE_END

// ---- unsupported.py ----
#define UNSUPPORTED_CLASS(name, key, valid, msg)                     \
    IE_CLASS(name, key, valid)                                       \
        (void)url; (void)ctx;                                        \
        throw ExtractorError(msg);                                   \
    IE_END
UNSUPPORTED_CLASS(KnownDRMIE, "DRM",
    R"RE(https?://(?:www\.)?(?:play\.hbomax\.com|channel(?:4|5)\.com|peacocktv\.com|(?:[\w.]+\.)?disneyplus\.com|open\.spotify\.com|tvnz\.co\.nz|oneplus\.ch|artstation\.com/learning/courses|philo\.com|(?:[\w.]+\.)?mech-plus\.com|aha\.video|mubi\.com|vootkids\.com|nowtv\.it/watch|tv\.apple\.com|primevideo\.com|hulu\.com|resource\.inkryptvideos\.com|joyn\.de|amazon\.(?:\w{2}\.)?\w+/gp/video|music\.amazon\.(?:\w{2}\.)?\w+|(?:watch|front)\.njpwworld\.com|qub\.ca/vrai|(?:beta\.)?crunchyroll\.com|viki\.com|deezer\.com|b-ch\.com|ctv\.ca|noovo\.ca|tsn\.ca|paramountplus\.com|(?:m\.)?(?:sony)?crackle\.com|cw(?:tv(?:pr)?|seed)\.com|6play\.fr|rtlplay\.be|play\.rtl\.hr|rtlmost\.hu|plus\.rtl\.de|mediasetinfinity\.es|tv5mondeplus\.com|tv\.rakuten\.co\.jp|watch\.telusoriginals\.com|video\.unext\.jp|www\.web\.nhk|fod\.fujitv\.co\.jp|zee5\.com))RE",
    "The requested site is known to use DRM protection. It will NOT be "
    "supported.\n       Please DO NOT open an issue, unless you have "
    "evidence that the video is not DRM protected")
UNSUPPORTED_CLASS(KnownPiracyIE, "Piracy",
    R"RE(https?://(?:www\.)?(?:dood\.(?:to|watch|so|pm|wf|re)|viewsb\.com|filemoon\.sx|hentai\.animestigma\.com|thisav\.com|gounlimited\.to|highstream\.tv|uqload\.com|vedbam\.xyz|vadbam\.net|vidlo\.us|wolfstream\.tv|xvideosharing\.com|(?:\w+\.)?viidshar\.com|sxyprn\.com|jable\.tv|91porn\.com|einthusan\.(?:tv|com|ca)|yourupload\.com|xanimu\.com|musicdex\.org|duboku\.io|gofile\.io))RE",
    "This website is no longer supported since it has been determined "
    "to be primarily used for piracy.\n       DO NOT open issues for it")
UNSUPPORTED_CLASS(KnownLiabilityIE, "Liability",
    R"RE(https?://(?:www\.)?(?:motherless\.\w+|suno\.com|udio\.com))RE",
    "This website is not supported and will not be supported.\n       "
    "DO NOT open issues for it")
#undef UNSUPPORTED_CLASS

// ---- ertgr.py ----
std::optional<Value> ert_call_api(ExtractContext& ctx,
                                  const std::string& video_id,
                                  const std::string& method, int version,
                                  std::map<std::string, std::string> params,
                                  bool has_data) {
    if (!has_data) params["platformCodename"] = "www";
    params["$headers"] =
        "{\"X-Api-Date-Format\": \"iso\", \"X-Api-Camel-Case\": false}";
    auto r = ctx.json("https://api.app.ertflix.gr/v" +
                          std::to_string(version) + "/" + method,
                      video_id, false, std::nullopt, params,
                      has_data ? std::map<std::string, std::string>{
                                     {"Content-Type",
                                      "application/json;charset=utf-8"}}
                               : std::map<std::string, std::string>{});
    if (!r) return std::nullopt;
    const Value* result = jget(*r, "Result");
    if (result && jbool(*result, "Success")) return r;
    return std::nullopt;
}
std::optional<long long> ert_age(const Value& info) {
    auto rating = jstr(info, "AgeRating");
    if (rating) {
        auto v = parse_age_limit(Value(*rating));
        if (v) return *v;
    }
    if (jbool(info, "IsAdultContent")) return 18;
    if (jbool(info, "IsKidsContent")) return 0;
    return std::nullopt;
}
Value ert_episode(const Value& episode) {
    auto codename = jstr(episode, "Codename");
    auto title = jstr(episode, "Title");
    if (!codename || !title ||
        !jbool(episode, "HasPlayableStream", true))
        return Value();
    auto desc = jstr(episode, "ShortDescription");
    if (!desc) desc = jstr(episode, "TinyDescription");
    std::optional<std::string> thumbnail;
    const Value* images = jget(episode, "Images");
    if (!images) images = jget(episode, "Image");
    std::vector<Value> image_list;
    if (images && images->is_array()) image_list = images->as_array();
    else if (images && images->is_object()) image_list = {*images};
    for (auto& thumb : image_list)
        if (jbool(thumb, "IsMain")) {
            auto u = jstr(thumb, "Url");
            if (u && url_or_none(*u)) thumbnail = u;
            break;
        }
    Value e = info_obj();
    e.set("_type", Value("url_transparent"));
    set_str(e, "thumbnail", thumbnail);
    e.set("id", Value(*codename));
    const Value* eid = jget(episode, "Id");
    e.set("episode_id", eid ? *eid : Value());
    e.set("title", Value(*title));
    set_str(e, "alt_title", jstr(episode, "Subtitle"));
    auto cleaned = desc ? clean_html(desc) : std::nullopt;
    set_str(e, "description", cleaned);
    auto pub = jstr(episode, "PublishDate");
    set_ll(e, "timestamp", pub ? parse_iso8601(*pub) : std::nullopt);
    const Value* dur = jget(episode, "DurationSeconds");
    e.set("duration", dur ? *dur : Value());
    set_ll(e, "age_limit", ert_age(episode));
    e.set("url", Value("ertflix:" + *codename));
    return e;
}
IE_CLASS(ERTFlixCodenameIE, "ertflix:codename",
         R"RE(ertflix:(?P<id>[\w-]+))RE")
    std::string video_id = match_id(url).value_or("");
    auto media_info = ert_call_api(ctx, video_id,
                                   "Player/AcquireContent", 1,
                                   {{"codename", video_id}}, false);
    std::vector<Value> formats;
    Value subtitles = info_obj();
    if (media_info) {
        const Value* files = jget(*media_info, "MediaFiles");
        if (files && files->is_array())
            for (auto& media : files->as_array()) {
                if (jstr(media, "RoleCodename").value_or("") != "main")
                    continue;
                const Value* fmts = jget(media, "Formats");
                if (!fmts || !fmts->is_array()) continue;
                for (auto& fmt : fmts->as_array()) {
                    auto fmt_url = jstr(fmt, "Url");
                    if (!fmt_url || !url_or_none(*fmt_url)) continue;
                    std::string ext =
                        determine_ext(*fmt_url).value_or("");
                    if (ext == "m3u8") {
                        add_m3u8(ctx, *fmt_url, video_id, formats,
                                 subtitles);
                    } else if (ext == "mpd") {
                        add_mpd(ctx, *fmt_url, video_id, formats,
                                subtitles);
                    } else {
                        Value f = info_obj();
                        f.set("url", Value(*fmt_url));
                        set_str(f, "format_id",
                                jstr_or_num(fmt, "Id"));
                        formats.push_back(f);
                    }
                }
            }
    }
    if (!formats.empty()) {
        Value info = info_obj();
        info.set("id", Value(video_id));
        info.set("formats", formats_value(formats));
        info.set("subtitles", subtitles);
        auto title = generic_title(url, "");
        set_str(info, "title", title);
        return info;
    }
    return Value();
IE_END

IE_CLASS(ERTFlixIE, "ertflix",
         R"RE(https?://www\.ertflix\.gr/(?:[^/]+/)?(?:series|vod)/(?P<id>[a-z]{3}\.\d+))RE")
    std::string video_id = match_id(url).value_or("");
    if (video_id.rfind("ser.", 0) != 0) {
        auto tiles = ert_call_api(
            ctx, video_id, "Tile/GetTiles", 2,
            {{"RequestedTiles", "[{\"Id\": \"" + video_id + "\"}]"},
             {"platformCodename", "www"}},
            true);
        if (tiles) {
            const Value* list = jget(*tiles, "Tiles");
            if (list && list->is_array())
                for (auto& tile : list->as_array())
                    if (jstr_or_num(tile, "Id").value_or("") == video_id)
                        return ert_episode(tile);
        }
        throw ExtractorError("No matching tile found");
    }
    std::vector<std::string> season_titles;
    std::vector<long long> season_numbers;
    auto season_param = qs_first(url, "season");
    if (season_param) {
        auto n = int_or_none(Value(*season_param));
        if (n) season_numbers.push_back(*n);
        else season_titles.push_back(*season_param);
    }
    auto media_info = ert_call_api(ctx, video_id,
                                   "Tile/GetSeriesDetails", 1,
                                   {{"id", video_id}}, false);
    Value mi = media_info ? *media_info : info_obj();
    const Value* series_p = jget(mi, "Series");
    Value series = series_p ? *series_p : info_obj();
    if (!season_numbers.empty()) {
        const Value* seasons = jget(series, "Seasons");
        if (seasons && seasons->is_array())
            for (auto& season : seasons->as_array()) {
                auto num = jll(season, "SeasonNumber");
                auto title = jstr(season, "Title");
                if (num && title &&
                    std::find(season_numbers.begin(),
                              season_numbers.end(),
                              *num) != season_numbers.end())
                    season_titles.push_back(*title);
            }
    }
    Value::Array entries;
    const Value* groups = jget(mi, "EpisodeGroups");
    if (groups && groups->is_array())
        for (auto& group : groups->as_array()) {
            auto gtitle = jstr(group, "Title");
            if (!season_titles.empty() &&
                (!gtitle ||
                 std::find(season_titles.begin(), season_titles.end(),
                           *gtitle) == season_titles.end()))
                continue;
            const Value* episodes = jget(group, "Episodes");
            if (!episodes || !episodes->is_array() ||
                episodes->as_array().empty())
                continue;
            std::vector<std::pair<long long, Value>> numbered;
            bool sortable = true;
            for (auto& ep : episodes->as_array()) {
                auto n = jll(ep, "EpisodeNumber");
                if (!n) { sortable = false; break; }
                numbered.push_back({*n, ep});
            }
            if (!sortable) {
                numbered.clear();
                long long i = 1;
                for (auto& ep : episodes->as_array())
                    numbered.push_back({i++, ep});
            } else {
                std::stable_sort(numbered.begin(), numbered.end(),
                                 [](auto& a, auto& b) {
                                     return a.first < b.first;
                                 });
            }
            for (auto& [n, ep] : numbered) {
                Value info = ert_episode(ep);
                if (!info.is_object()) continue;
                info.set("episode_number", Value((double)n));
                set_str(info, "season", gtitle);
                set_ll(info, "season_number",
                       jll(group, "SeasonNumber"));
                entries.push_back(info);
            }
        }
    Value extra = info_obj();
    set_ll(extra, "age_limit", ert_age(series));
    auto sdesc = jstr(series, "ShortDescription");
    if (!sdesc) sdesc = jstr(series, "TinyDescription");
    set_str(extra, "description", sdesc);
    return playlist_result(Value(entries), video_id,
                           jstr(series, "Title"), std::nullopt, false,
                           extra);
IE_END

IE_CLASS(ERTWebtvEmbedIE, "ertwebtv:embed",
         R"RE(https?://www\.ert\.gr/webtv/live-uni/vod/dt-uni-vod\.php\?([^#]+&)?f=(?P<id>[^#&]+))RE")
    std::string video_id = match_id(url).value_or("");
    std::vector<Value> formats;
    Value subtitles = info_obj();
    add_m3u8(ctx,
             "https://mediastream.ert.gr/vodedge/_definst_/mp4:"
             "dvrorigin/" + video_id + "/playlist.m3u8",
             video_id, formats, subtitles);
    auto thumbnail_id = qs_first(url, "bgimg");
    if (thumbnail_id && thumbnail_id->rfind("http", 0) != 0)
        thumbnail_id = "https://program.ert.gr" + *thumbnail_id;
    Value info = info_obj();
    info.set("id", Value(video_id));
    info.set("title", Value("VOD - " + video_id));
    set_str(info, "thumbnail", thumbnail_id);
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    return info;
IE_END

// ---- googledrive.py ----
IE_CLASS(GoogleDriveIE, "GoogleDrive",
         R"RE(https?://(?:(?:docs|drive|drive\.usercontent)\.google\.com/(?:(?:uc|open|download)\?.*?id=|file/d/)|video\.google\.com/get_player\?.*?docid=)(?P<id>[a-zA-Z0-9_-]{28,}))RE")
    std::string video_id = match_id(url).value_or("");
    auto r = ctx.json("https://content-workspacevideo-pa.googleapis.com"
                      "/v1/drive/media/" + video_id + "/playback",
                      video_id, true, std::nullopt, {{"key", ""}},
                      {{"Referer", "https://drive.google.com/"}});
    Value video_info = r ? *r : info_obj();
    std::vector<Value> formats;
    const Value* msd = jget(video_info, "mediaStreamingData");
    const Value* fsd = msd ? jget(*msd, "formatStreamingData") : nullptr;
    for (const char* kind : {"adaptiveTranscodes",
                             "progressiveTranscodes"}) {
        const Value* list = fsd ? jget(*fsd, kind) : nullptr;
        if (!list || !list->is_array()) continue;
        for (auto& fmt : list->as_array()) {
            auto fmt_url = jstr(fmt, "url");
            if (!fmt_url || !url_or_none(*fmt_url)) continue;
            Value f = info_obj();
            f.set("url", Value(*fmt_url));
            set_str(f, "format_id", jstr_or_num(fmt, "itag"));
            const Value* meta = jget(fmt, "transcodeMetadata");
            Value meta_v = meta ? *meta : info_obj();
            auto ext = mimetype2ext(jstr(meta_v, "mimeType"));
            set_str(f, "ext", ext);
            set_ll(f, "width", jll(meta_v, "width"));
            set_ll(f, "height", jll(meta_v, "height"));
            set_ll(f, "fps", jll(meta_v, "videoFps"));
            set_ll(f, "filesize", jll(meta_v, "contentLength"));
            set_str(f, "vcodec",
                    jstr(meta_v, "videoCodecString").value_or("none"));
            set_str(f, "acodec",
                    jstr(meta_v, "audioCodecString").value_or("none"));
            Value dl = info_obj();
            dl.set("http_chunk_size", Value((double)(10 << 20)));
            f.set("downloader_options", dl);
            formats.push_back(f);
        }
    }
    const Value* meta = jget(video_info, "mediaMetadata");
    Value meta_v = meta ? *meta : info_obj();
    Value info = info_obj();
    info.set("id", Value(video_id));
    set_str(info, "title", jstr(meta_v, "title"));
    const Value* dur = jget(meta_v, "duration");
    auto dur_f = dur ? parse_duration(*dur) : std::nullopt;
    info.set("duration", dur_f ? Value(*dur_f) : Value());
    Value::Array thumbs;
    const Value* thumb_list = jget(video_info, "thumbnails");
    if (thumb_list && thumb_list->is_array())
        for (auto& t : thumb_list->as_array()) {
            auto u = jstr(t, "url");
            if (!u || !url_or_none(*u)) continue;
            Value e = info_obj();
            e.set("url", Value(*u));
            set_str(e, "ext", mimetype2ext(jstr(t, "mimeType")));
            set_ll(e, "width", jll(t, "width"));
            set_ll(e, "height", jll(t, "height"));
            thumbs.push_back(e);
        }
    info.set("thumbnails", Value(thumbs));
    info.set("formats", formats_value(formats));
    // subtitles: timedTextDetails list XML
    Value subtitles = info_obj();
    const Value* ttd = jget(video_info, "timedTextDetails");
    auto base_url = ttd ? jstr(*ttd, "timedTextBaseUrl") : std::nullopt;
    if (base_url && url_or_none(*base_url)) {
        auto xml_r = ctx.webpage(
            update_url_query(*base_url,
                             {{"hl", {"en-US"}}, {"type", {"list"}},
                              {"tlangs", {"1"}}, {"v", {video_id}},
                              {"vssids", {"1"}}}),
            video_id, false);
        if (xml_r) {
            std::vector<std::string> sub_formats;
            for (auto& code : find_all(
                     R"RE(<format[^>]+fmt_code="([^"]+)")RE", *xml_r))
                sub_formats.push_back(code);
            // track tags
            std::string rest = *xml_r;
            while (true) {
                auto pos = rest.find("<track");
                if (pos == std::string::npos) break;
                auto end = rest.find('>', pos);
                if (end == std::string::npos) break;
                std::string tag = rest.substr(pos, end - pos);
                rest = rest.substr(end + 1);
                auto lang = rx_opt({R"RE(lang_code="([^"]+)")RE"}, tag,
                                   "lang");
                if (!lang) continue;
                auto kind = rx_opt({R"RE(kind="([^"]+)")RE"}, tag,
                                   "kind");
                auto name = rx_opt({R"RE(lang_original="([^"]+)")RE"},
                                   tag, "name");
                Value::Array list;
                const Value* cur = jget(subtitles, *lang);
                if (cur && cur->is_array()) list = cur->as_array();
                for (auto& sub_fmt : sub_formats) {
                    std::map<std::string, std::vector<std::string>> q = {
                        {"hl", {"en-US"}}, {"v", {video_id}},
                        {"type", {"track"}}, {"lang", {*lang}},
                        {"fmt", {sub_fmt}}};
                    if (kind) q["kind"] = {*kind};
                    Value e = info_obj();
                    e.set("url",
                          Value(update_url_query(*base_url, q)));
                    set_str(e, "name", name);
                    e.set("ext", Value(sub_fmt));
                    list.push_back(e);
                }
                subtitles.set(*lang, Value(list));
            }
        }
    }
    info.set("subtitles", subtitles);
    return info;
IE_END

IE_CLASS(GoogleDriveFolderIE, "GoogleDrive:Folder",
         R"RE(https?://(?:docs|drive)\.google\.com/drive/folders/(?P<id>[\w-]{28,}))RE")
    std::string folder_id = match_id(url).value_or("");
    auto page_r = ctx.webpage(url, folder_id);
    std::string webpage = page_r ? *page_r : "";
    auto key = rx_fatal({R"RE("(\w{39})")RE"}, webpage, "key");
    auto call_api = [&](const std::string& request, bool fatal) {
        auto r = ctx.webpage(
            "https://clients6.google.com/batch/drive/v2beta", folder_id,
            fatal, std::nullopt,
            {{"$ct", "multipart/mixed; boundary="
                     "\"=====vc17a3rwnndj=====\""},
             {"key", key},
             {"request", request}},
            {{"Content-Type", "text/plain;charset=UTF-8;"},
             {"Origin", "https://drive.google.com"}});
        if (!r) return info_obj();
        auto parsed = parse_json_ie(*r, folder_id, nullptr, false,
                                    "", true);
        return parsed ? *parsed : info_obj();
    };
    Value folder_info = call_api(
        "/drive/v2beta/files/" + folder_id + " HTTP/1.1", false);
    Value::Array entries;
    std::string page_token;
    bool first_page = true;
    for (int guard = 0; guard < 1000; ++guard) {
        if (!first_page && page_token.empty()) break;
        first_page = false;
        std::string request =
            "/drive/v2beta/files?openDrive=true&reason=102&syncType=0"
            "&errorRecovery=false&q=trashed%20%3D%20false%20and%20'" +
            folder_id +
            "'%20in%20parents&fields=kind%2CnextPageToken%2Citems"
            "(kind%2Ctitle%2Cid%2CmimeType)&incompleteSearch"
            "&appDataFilter=NO_APP_DATA&spaces=drive&pageToken=" +
            page_token +
            "&maxResults=50&supportsTeamDrives=true"
            "&includeItemsFromAllDrives=true&corpora=default"
            "&orderBy=folder%2Ctitle_natural%20asc&retryCount=0&key=" +
            key + " HTTP/1.1";
        Value page = call_api(request, true);
        const Value* items = jget(page, "items");
        if (items && items->is_array())
            for (auto& item : items->as_array()) {
                auto item_id = jstr(item, "id");
                if (!item_id) continue;
                entries.push_back(url_result(
                    "https://drive.google.com/file/d/" + *item_id,
                    std::string("GoogleDrive")));
            }
        page_token = jstr(page, "nextPageToken").value_or("");
    }
    return playlist_result(Value(entries), folder_id,
                           jstr(folder_info, "title"));
IE_END

}  // namespace

void register_group69_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<PlaySuisseIE>());
    out.push_back(std::make_shared<NaverLiveIE>());
    out.push_back(std::make_shared<CeskaTelevizeIE>());
    out.push_back(std::make_shared<KnownDRMIE>());
    out.push_back(std::make_shared<KnownPiracyIE>());
    out.push_back(std::make_shared<KnownLiabilityIE>());
    out.push_back(std::make_shared<ERTFlixCodenameIE>());
    out.push_back(std::make_shared<ERTFlixIE>());
    out.push_back(std::make_shared<ERTWebtvEmbedIE>());
    out.push_back(std::make_shared<GoogleDriveFolderIE>());
    out.push_back(std::make_shared<GoogleDriveIE>());
}

}  // namespace ytdlp
