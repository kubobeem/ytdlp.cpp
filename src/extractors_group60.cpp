// Site extractors, group 60. See extractors_group60.hpp.
#include "extractors_group60.hpp"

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

// Deviations: Streaks SSAI session + DRM reporting simplified; Peloton
// login/token flow and VidsIo password flow not ported (injected fetcher
// assumed authenticated; Peloton token fetched from subscription endpoint
// without login). AmericasTestKitchen season listing stops at first
// failed season instead of only HTTP 404.

// ---- streaks.py ----
Value streaks_extract(ExtractContext& ctx, const std::string& project_id,
                      const std::string& media_id,
                      const std::map<std::string, std::string>& extra_headers = {}) {
    std::map<std::string, std::string> headers{
        {"Accept", "application/json"},
        {"Origin", "https://players.streaks.jp"}};
    for (auto& kv : extra_headers) headers[kv.first] = kv.second;
    auto resp = ctx.json("https://playback.api.streaks.jp/v1/projects/" +
                             project_id + "/medias/" + media_id,
                         media_id, true, std::nullopt, {}, headers);
    Value response = resp.value_or(Value::object({}));
    std::string type = jstr(response, "type").value_or("");
    std::optional<std::string> live_status;
    if (type == "clip") live_status = "was_live";
    else if (type == "file") live_status = "not_live";
    else if (type == "linear" || type == "live") live_status = "is_live";
    Value::Array formats;
    Value subtitles = Value::object({});
    const Value* sources = jget(response, "sources");
    if (sources && sources->is_array())
        for (const auto& source : sources->as_array()) {
            auto src = jstr(source, "src");
            if (!src || !url_or_none(*src)) continue;
            if (jget(source, "key_systems")) continue;  // DRM, skipped
            std::string ext = determine_ext(*src, std::nullopt).value_or("");
            std::string mime = jstr(source, "type").value_or("");
            if (ext != "m3u8" && mime.find("mpegurl") == std::string::npos)
                continue;
            M3u8Opts o;
            o.m3u8_id = "hls";
            o.fatal = false;
            auto [fmts, subs] =
                ctx.m3u8_formats_and_subtitles(*src, media_id, o);
            for (auto& f : fmts) formats.push_back(f);
            if (subs.is_object())
                for (auto& kv : subs.as_object())
                    if (!subtitles.find(kv.first))
                        subtitles.set(kv.first, kv.second);
        }
    const Value* tracks = jget(response, "tracks");
    if (tracks && tracks->is_array())
        for (const auto& track : tracks->as_array()) {
            std::string kind = jstr(track, "kind").value_or("");
            auto src = jstr(track, "src");
            if ((kind != "captions" && kind != "subtitles") || !src ||
                !url_or_none(*src))
                continue;
            std::string lang = jstr(track, "srclang").value_or("ja");
            std::transform(lang.begin(), lang.end(), lang.begin(),
                           [](unsigned char c) { return std::tolower(c); });
            Value entry = Value::object({});
            entry.set("url", Value(*src));
            const Value* existing = subtitles.find(lang);
            Value::Array list = existing && existing->is_array()
                                    ? existing->as_array()
                                    : Value::Array{};
            list.push_back(entry);
            subtitles.set(lang, Value(list));
        }
    Value out = Value::object({});
    out.set("id", str_or_null(jstr_or_num(response, "id")));
    out.set("display_id", Value(media_id));
    out.set("formats", Value(formats));
    out.set("live_status", str_or_null(live_status));
    out.set("subtitles", subtitles);
    out.set("uploader_id", Value(project_id));
    auto name = jstr(response, "name");
    out.set("title", name ? str_or_null(clean_html(*name)) : Value());
    auto desc = jstr(response, "description");
    out.set("description", desc ? str_or_null(clean_html(*desc)) : Value());
    const Value* dur = jget(response, "duration");
    auto duration = dur ? float_or_none(*dur) : std::nullopt;
    out.set("duration", duration ? Value(*duration) : Value());
    auto updated = jstr(response, "updated_at");
    out.set("modified_timestamp",
            updated ? ll_or_null(parse_iso8601(*updated)) : Value());
    auto created = jstr(response, "created_at");
    out.set("timestamp",
            created ? ll_or_null(parse_iso8601(*created)) : Value());
    Value::Array tags;
    const Value* tag_list = jget(response, "tags");
    if (tag_list && tag_list->is_array())
        for (const auto& t : tag_list->as_array())
            if (t.is_string())
                if (auto c = clean_html(t.as_string()))
                    if (!c->empty()) tags.push_back(Value(*c));
    out.set("tags", Value(tags));
    std::optional<std::string> thumbnail;
    for (const char* key : {"thumbnail", "poster"}) {
        const Value* thumb = jget(response, key);
        if (thumb) thumbnail = jstr(*thumb, "src");
        if (thumbnail) break;
    }
    out.set("thumbnail",
            thumbnail ? str_or_null(url_or_none(*thumbnail)) : Value());
    return out;
}

IE_CLASS(StreaksIE, "Streaks",
         R"RE(https?://(?:players\.streaks\.jp/(?P<project_id>[\w-]+)/(?P<api_key>[\da-f]+)/index\.html\?(?:[^#]+&)?m=(?P<id>(?:ref:)?[\w-]+)|playback\.api\.streaks\.jp/v1/projects/(?P<project_id2>[\w-]+)/medias/(?P<id2>(?:ref:)?[\w-]+)))RE")
    auto [named, groups] = match_valid_url(url);
    std::string project_id =
        named.count("project_id") && !named["project_id"].empty()
            ? named["project_id"]
            : named["project_id2"];
    std::string media_id =
        named.count("id") && !named["id"].empty() ? named["id"] : named["id2"];
    std::map<std::string, std::string> headers;
    if (named.count("api_key") && !named["api_key"].empty())
        headers["X-Streaks-Api-Key"] = named["api_key"];
    return streaks_extract(ctx, project_id, media_id, headers);
IE_END

// Falcor helpers for tbsjp / ntvcojp window.app JSON.
const Value* nav(const Value& v, std::initializer_list<const char*> keys) {
    const Value* cur = &v;
    for (const char* k : keys) {
        if (!cur) return nullptr;
        cur = jget(*cur, k);
    }
    return cur;
}
std::optional<std::string> first_value_str(const Value& v,
                                           const std::string& key,
                                           bool non_phonetic_only = false) {
    const Value* list = jget(v, key);
    if (!list) return std::nullopt;
    if (list->is_string()) return list->as_string();
    if (!list->is_array()) return std::nullopt;
    for (const auto& e : list->as_array()) {
        if (e.is_string()) return e.as_string();
        if (non_phonetic_only) {
            const Value* ph = jget(e, "is_phonetic");
            if (ph && ph->is_bool() && ph->as_bool()) continue;
        }
        if (auto s = jstr(e, "value")) return s;
    }
    return std::nullopt;
}
Value str_list(const Value& v, const std::string& key) {
    Value::Array out;
    const Value* list = jget(v, key);
    if (list && list->is_array())
        for (const auto& e : list->as_array())
            if (e.is_string() && !e.as_string().empty())
                out.push_back(e);
    return Value(out);
}
Value window_app(ExtractContext& ctx, const std::string& url,
                 const std::string& id, bool fatal = true) {
    std::string webpage = ctx.webpage(url, id).value_or("");
    return search_json(R"RE(window\.app\s*=)RE", webpage, "video info", id,
                       "", R"RE({(?s:.+)})RE", fatal, Value::object({}));
}

// ---- tbsjp.py ----
IE_CLASS(TBSJPEpisodeIE, "TBSJPEpisode",
         R"RE(https?://cu\.tbs\.co\.jp/episode/(?P<id>[\d_]+))RE")
    std::string video_id = match_id(url).value_or("");
    Value meta = window_app(ctx, url, video_id, false);
    const Value* ep = nav(meta, {"falcorCache", "catalog", "episode"});
    const Value* ep_id = ep ? jget(*ep, video_id) : nullptr;
    Value episode = ep_id && jget(*ep_id, "value") ? *jget(*ep_id, "value")
                                                   : Value::object({});
    Value out = streaks_extract(ctx, "tbs", "ref:" + video_id,
                                {{"Origin", "https://cu.tbs.co.jp"}});
    auto title = first_value_str(episode, "title", true);
    if (title) out.set("title", Value(*title));
    out.set("episode", str_or_null(title));
    auto desc = first_value_str(episode, "description");
    if (desc) out.set("description", str_or_null(clean_html(*desc)));
    out.set("categories", str_list(episode, "keywords"));
    out.set("genres", str_list(episode, "genre"));
    out.set("tags", str_list(episode, "tags"));
    out.set("episode_id", str_or_null(jstr_or_num(episode, "content_id")));
    const Value* tv = jget(episode, "tv_episode_info");
    if (tv) {
        const Value* dur = jget(*tv, "duration");
        if (dur) out.set("duration", ll_or_null(int_or_none(*dur)));
        const Value* num = jget(*tv, "episode_number");
        if (num) out.set("episode_number", ll_or_null(int_or_none(*num)));
        out.set("series_id", str_or_null(jstr_or_num(*tv, "show_content_id")));
    }
    const Value* custom = jget(episode, "custom_data");
    if (custom) out.set("series", str_or_null(jstr(*custom, "program_name")));
    auto pub = jstr(episode, "pub_date");
    if (pub) out.set("release_timestamp", ll_or_null(unified_timestamp(*pub)));
    auto created = jstr(episode, "created_at");
    if (created) out.set("timestamp", ll_or_null(unified_timestamp(*created)));
    const Value* artwork = jget(episode, "artwork");
    if (artwork && artwork->is_array())
        for (const auto& a : artwork->as_array())
            if (auto u = jstr(a, "url")) {
                out.set("thumbnail", str_or_null(url_or_none(*u)));
                break;
            }
    out.set("id", Value(video_id));
    return out;
IE_END

IE_CLASS(TBSJPProgramIE, "TBSJPProgram",
         R"RE(https?://cu\.tbs\.co\.jp/program/(?P<id>\d+))RE")
    std::string programme_id = match_id(url).value_or("");
    Value meta = window_app(ctx, url, programme_id);
    const Value* prog = nav(meta, {"falcorCache", "catalog", "program"});
    const Value* p_id = prog ? jget(*prog, programme_id) : nullptr;
    const Value* p_false = p_id ? jget(*p_id, "false") : nullptr;
    Value programme = p_false && jget(*p_false, "value")
                          ? *jget(*p_false, "value")
                          : Value::object({});
    Value::Array entries;
    const Value* custom = jget(programme, "custom_data");
    const Value* series_list = custom ? jget(*custom, "seriesList") : nullptr;
    const Value* codes =
        series_list ? jget(*series_list, "episodeCode") : nullptr;
    if (codes && codes->is_array())
        for (const auto& code : codes->as_array()) {
            std::string vid = code.is_string()
                                  ? code.as_string()
                                  : std::to_string(static_cast<long long>(
                                        code.as_number()));
            entries.push_back(url_result(
                "https://cu.tbs.co.jp/episode/" + vid, "TBSJPEpisode", vid));
        }
    Value extra = Value::object({});
    extra.set("categories", str_list(programme, "keywords"));
    if (custom) {
        extra.set("description",
                  str_or_null(jstr(*custom, "program_description")));
        extra.set("series", str_or_null(jstr(*custom, "program_name")));
    }
    const Value* tv = jget(programme, "tv_episode_info");
    std::string pid = tv ? jstr_or_num(*tv, "show_content_id")
                               .value_or(programme_id)
                         : programme_id;
    return playlist_result(
        Value(entries), pid,
        custom ? jstr(*custom, "program_name") : std::nullopt, std::nullopt,
        false, extra);
IE_END

IE_CLASS(TBSJPPlaylistIE, "TBSJPPlaylist",
         R"RE(https?://cu\.tbs\.co\.jp/playlist/(?P<id>[\da-f]+))RE")
    std::string playlist_id = match_id(url).value_or("");
    Value meta = window_app(ctx, url, playlist_id);
    const Value* pl = nav(meta, {"falcorCache", "playList"});
    Value playlist =
        pl && jget(*pl, playlist_id) ? *jget(*pl, playlist_id)
                                     : Value::object({});
    Value::Array entries;
    const Value* catalogs = jget(playlist, "catalogs");
    const Value* values = catalogs ? jget(*catalogs, "value") : nullptr;
    if (values && values->is_array())
        for (const auto& entry : values->as_array()) {
            auto content_id = jstr_or_num(entry, "content_id");
            if (!content_id) continue;
            std::string type = jstr(entry, "content_type").value_or("");
            if (type == "tv_show")
                entries.push_back(url_result(
                    "https://cu.tbs.co.jp/program/" + *content_id,
                    "TBSJPProgram", *content_id));
            else if (type == "tv_episode")
                entries.push_back(url_result(
                    "https://cu.tbs.co.jp/episode/" + *content_id,
                    "TBSJPEpisode", *content_id));
        }
    const Value* display = jget(playlist, "display_name");
    return playlist_result(Value(entries), playlist_id,
                           display ? jstr(*display, "value") : std::nullopt);
IE_END

// ---- ntvcojp.py ----
// Upstream _VALID_URL has a (?!program-list|search) negative
// lookahead on the id that PyRegex cannot express; suitable()
// restores it exactly (any id starting with either prefix).
class NTVCoJpCUIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "cu.ntv.co.jp"; }
    std::string valid_url() const override {
        return R"RE(https?://cu\.ntv\.co\.jp/(?P<id>[\w-]+)/?(?:[?#]|$))RE";
    }
    bool suitable(const std::string& url) const override {
        if (!InfoExtractor::suitable(url)) return false;
        size_t host = url.find("cu.ntv.co.jp/");
        if (host == std::string::npos) return false;
        std::string rest = url.substr(host + 13);
        return rest.rfind("program-list", 0) != 0 &&
               rest.rfind("search", 0) != 0;
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    std::string display_id = match_id(url).value_or("");
    if (display_id.rfind("program-list", 0) == 0 ||
        display_id.rfind("search", 0) == 0)
        throw UnsupportedError(url);
    Value meta = window_app(ctx, url, display_id);
    const Value* ep = nav(meta, {"falcorCache", "catalog", "episode"});
    const Value* ep_id = ep ? jget(*ep, display_id) : nullptr;
    Value info = ep_id && jget(*ep_id, "value") ? *jget(*ep_id, "value")
                                                : Value::object({});
    const Value* streaks = jget(info, "streaks_data");
    auto media_id = streaks ? jstr_or_num(*streaks, "mediaid") : std::nullopt;
    if (!media_id) throw ExtractorError("Streaks media ID not found");
    Value out = streaks_extract(
        ctx, "ntv-tada", *media_id,
        {{"X-Streaks-Api-Key", "df497719056b44059a0483b8faad1f4a"}});
    out.set("id", str_or_null(jstr_or_num(info, "content_id")));
    auto title = first_value_str(info, "title", true);
    if (title) out.set("title", Value(*title));
    const Value* adult = jget(info, "is_adult_only_content");
    out.set("age_limit",
            adult && adult->is_bool() && adult->as_bool() ? Value(18)
                                                          : Value());
    out.set("genres", str_list(info, "genre"));
    out.set("tags", str_list(info, "tags"));
    auto pub = jstr(info, "pub_date");
    if (pub)
        out.set("release_timestamp", ll_or_null(parse_iso8601(*pub)));
    const Value* artwork = jget(info, "artwork");
    if (artwork && artwork->is_array())
        for (const auto& a : artwork->as_array())
            if (auto u = jstr(a, "url")) {
                out.set("thumbnail", str_or_null(url_or_none(*u)));
                break;
            }
    const Value* tv = jget(info, "tv_episode_info");
    if (tv) {
        const Value* dur = jget(*tv, "duration");
        if (dur) out.set("duration", ll_or_null(int_or_none(*dur)));
        const Value* num = jget(*tv, "episode_number");
        if (num) out.set("episode_number", ll_or_null(int_or_none(*num)));
        out.set("series", str_or_null(first_value_str(*tv, "parent_show_title", true)));
        out.set("series_id", str_or_null(jstr_or_num(*tv, "show_content_id")));
    }
    const Value* custom = jget(info, "custom_data");
    if (custom) {
        out.set("description", str_or_null(jstr(*custom, "program_detail")));
        out.set("episode", str_or_null(jstr(*custom, "episode_title")));
        out.set("episode_id", str_or_null(jstr_or_num(*custom, "episode_id")));
        out.set("uploader", str_or_null(jstr(*custom, "network_name")));
        out.set("uploader_id", str_or_null(jstr_or_num(*custom, "network_id")));
    }
    return out;
IE_END

// ---- sproutvideo.py ----
IE_CLASS(SproutVideoIE, "SproutVideo",
         R"RE(https?://videos\.sproutvideo\.com/embed/(?P<id>[\da-f]+)/[\da-f]+)RE")
    std::string video_id = match_id(url).value_or("");
    std::string webpage = ctx.webpage(url, video_id).value_or("");
    Value data = search_json(
        R"RE((?:window\.|(?:var|const|let)\s+)(?:dat|(?:player|video)Info|)\s*=\s*["'])RE",
        webpage, "player info", video_id, R"RE(["'];)RE",
        R"RE([A-Za-z0-9+/=]+)RE", true, std::nullopt,
        [](const std::string& s) { return base64_decode_str(s); });
    std::string video_uid = jstr_or_num(data, "videoUid").value_or("");
    if (video_id != video_uid)
        throw ExtractorError("SproutVideo sent the wrong video data (" +
                             video_uid + ")");
    Value::Array formats;
    Value subtitles = Value::object({});
    Value headers = Value::object({});
    headers.set("Accept", Value("*/*"));
    headers.set("Origin", Value("https://videos.sproutvideo.com"));
    headers.set("Referer", Value(url));
    auto policy_qs = [&](const std::string& key) {
        std::map<std::string, std::string> query;
        const Value* sigs = jget(data, "signatures");
        const Value* sig = sigs ? jget(*sigs, key) : nullptr;
        if (sig && sig->is_object())
            for (auto& kv : sig->as_object()) {
                std::string k = kv.first;
                const std::string prefix = "CloudFront-";
                if (k.rfind(prefix, 0) == 0) k = k.substr(prefix.size());
                if (kv.second.is_string()) query[k] = kv.second.as_string();
            }
        if (auto session = jstr_or_num(data, "sessionID"))
            query["sessionID"] = *session;
        return query;
    };
    const Value* hls = jget(data, "hls");
    if (hls && !(hls->is_bool() && !hls->as_bool()) && !hls->is_null()) {
        std::string manifest_url =
            "https://" + jstr(data, "base").value_or("") +
            ".videos.sproutvideo.com/" +
            jstr(data, "s3_user_hash").value_or("") + "/" +
            jstr(data, "s3_video_hash").value_or("") + "/video/index.m3u8";
        M3u8Opts o;
        o.m3u8_id = "hls";
        for (auto& kv : policy_qs("m"))
            manifest_url += (manifest_url.find('?') == std::string::npos ? "?" : "&") + kv.first + "=" + kv.second;
        for (auto& f : ctx.m3u8_formats(manifest_url, video_id, o))
            formats.push_back(f);
    }
    const Value* downloads = jget(data, "downloads");
    if (downloads && downloads->is_object()) {
        static const std::map<std::string, int> kQuality{
            {"hd", 0}, {"uhd", 1}, {"source", 2}};
        const Value* has_audio = jget(data, "has_audio");
        for (auto& kv : downloads->as_object()) {
            if (!kv.second.is_string() || !url_or_none(kv.second.as_string()))
                continue;
            Value f = Value::object({});
            f.set("format_id", Value(kv.first));
            f.set("url", kv.second);
            f.set("ext", Value("mp4"));
            auto q = kQuality.find(kv.first);
            f.set("quality",
                  q == kQuality.end() ? Value() : Value(q->second));
            f.set("acodec",
                  has_audio && has_audio->is_bool() && !has_audio->as_bool()
                      ? Value("none")
                      : Value());
            formats.push_back(f);
        }
    }
    const Value* sub_data = jget(data, "subtitleData");
    if (sub_data && sub_data->is_array())
        for (const auto& sub : sub_data->as_array()) {
            auto src = jstr(sub, "src");
            if (!src || !url_or_none(*src)) continue;
            std::string lang = jstr(sub, "srclang").value_or("en");
            Value entry = Value::object({});
            entry.set("url", Value(*src));
            const Value* existing = subtitles.find(lang);
            Value::Array list = existing && existing->is_array()
                                    ? existing->as_array()
                                    : Value::Array{};
            list.push_back(entry);
            subtitles.set(lang, Value(list));
        }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("formats", Value(formats));
    out.set("subtitles", subtitles);
    out.set("http_headers", headers);
    out.set("title", str_or_null(jstr(data, "title")));
    const Value* dur = jget(data, "duration");
    out.set("duration", dur ? ll_or_null(int_or_none(*dur)) : Value());
    auto thumb = jstr(data, "posterframe_url");
    out.set("thumbnail", thumb ? str_or_null(url_or_none(*thumb)) : Value());
    return out;
IE_END

IE_CLASS(VidsIoIE, "vids.io",
         R"RE(https?://[\w-]+\.vids\.io/videos/(?P<id>[\da-f]+)/(?P<display_id>[\w-]+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string video_id = named["id"];
    std::string display_id = named["display_id"];
    std::string webpage = ctx.webpage(url, display_id).value_or("");
    auto embed = rx_opt(
        {R"RE(<iframe [^>]*\bsrc=["'](?P<url>(?:https?:)?//videos\.sproutvideo\.com/embed/[\da-f]+/[\da-f]+[^"']*)["'])RE"},
        webpage, "embed url", "url");
    if (!embed)
        throw ExtractorError("Unable to extract any SproutVideo embed url");
    std::string embed_url = *embed;
    if (embed_url.rfind("//", 0) == 0) embed_url = "https:" + embed_url;
    return url_result(embed_url, "SproutVideo", video_id);
IE_END

// ---- americastestkitchen.py ----
IE_CLASS(AmericasTestKitchenIE, "AmericasTestKitchen",
         R"RE(https?://(?:www\.)?(?:americastestkitchen|cooks(?:country|illustrated))\.com/(?:cooks(?:country|illustrated)/)?(?P<resource_type>episode|videos)/(?P<id>\d+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string resource_type = named["resource_type"];
    std::string video_id = named["id"];
    bool is_episode = resource_type == "episode";
    if (is_episode) resource_type = "episodes";
    auto resp = ctx.json("https://www.americastestkitchen.com/api/v6/" +
                             resource_type + "/" + video_id,
                         video_id);
    Value resource = resp.value_or(Value::object({}));
    const Value* video_ptr = is_episode ? jget(resource, "video") : &resource;
    Value video = video_ptr ? *video_ptr : Value::object({});
    const Value* episode_ptr =
        is_episode ? &resource : jget(resource, "episode");
    Value episode = episode_ptr ? *episode_ptr : Value::object({});
    Value extra = Value::object({});
    auto desc = jstr(video, "description");
    extra.set("description", desc ? str_or_null(clean_html(*desc)) : Value());
    auto publish = jstr(video, "publishDate");
    extra.set("timestamp",
              publish ? ll_or_null(unified_timestamp(*publish)) : Value());
    extra.set("release_date",
              publish ? str_or_null(unified_strdate(*publish)) : Value());
    const Value* num = jget(episode, "number");
    extra.set("episode_number", num ? ll_or_null(int_or_none(*num)) : Value());
    const Value* season = jget(episode, "season");
    extra.set("season_number",
              season ? ll_or_null(int_or_none(*season)) : Value());
    const Value* show = jget(episode, "show");
    extra.set("series", show ? str_or_null(jstr(*show, "title")) : Value());
    extra.set("episode", str_or_null(jstr(episode, "title")));
    return url_result(
        "https://player.zype.com/embed/" +
            jstr_or_num(video, "zypeId").value_or("") +
            ".js?api_key=<redacted>",
        "Zype", std::nullopt, std::nullopt, true, extra);
IE_END

IE_CLASS(AmericasTestKitchenSeasonIE, "AmericasTestKitchenSeason",
         R"RE(https?://(?:www\.)?(?P<domain>americastestkitchen|cookscountry|cooksillustrated)\.com(?:/(?P<path>cookscountry|cooksillustrated))?(?:/episodes(?:/browse)?/season[-_](?P<season>\d+))?/?(?:[?#]|$))RE")
    auto [named, groups] = match_valid_url(url);
    std::string domain = named["domain"];
    std::string url_path = named.count("path") ? named["path"] : "";
    std::string season_str = named.count("season") ? named["season"] : "";
    static const std::map<std::string, std::pair<std::string, std::string>>
        kShows{{"americastestkitchen", {"", "America's Test Kitchen"}},
               {"cookscountry", {"/cookscountry", "Cook's Country"}},
               {"cooksillustrated",
                {"/cooksillustrated", "Cook's Illustrated"}}};
    auto show_it = kShows.find(url_path.empty() ? domain : url_path);
    std::string show_path = show_it->second.first;
    std::string title = show_it->second.second;
    auto season_entries = [&](long long season_number) {
        Value::Array entries;
        auto page = ctx.webpage(
            "https://www.americastestkitchen.com" + show_path +
                "/episodes/season-" + std::to_string(season_number),
            "season-" + std::to_string(season_number), false);
        if (!page) return entries;
        // Scan anchors manually: std::regex finditer equivalent.
        std::string rest = *page;
        std::set<std::string> seen;
        while (true) {
            auto path = rx_opt(
                {R"RE(<a [^>]*\bhref="(?P<path>/(?:cookscountry/|cooksillustrated/)?episode/(?P<id>\d+)-[^"]+)"[^>]*>\s*<h3[^>]*>(?P<title>[^<]+)</h3>)RE"},
                rest, "episode", "path");
            if (!path) break;
            auto ep_id = rx_opt(
                {R"RE(<a [^>]*\bhref="(?P<path>/(?:cookscountry/|cooksillustrated/)?episode/(?P<id>\d+)-[^"]+)"[^>]*>\s*<h3[^>]*>(?P<title>[^<]+)</h3>)RE"},
                rest, "episode", "id");
            auto ep_title = rx_opt(
                {R"RE(<a [^>]*\bhref="(?P<path>/(?:cookscountry/|cooksillustrated/)?episode/(?P<id>\d+)-[^"]+)"[^>]*>\s*<h3[^>]*>(?P<title>[^<]+)</h3>)RE"},
                rest, "episode", "title");
            auto pos = rest.find(*path);
            rest = pos == std::string::npos ? "" : rest.substr(pos + path->size());
            if (seen.count(*path)) continue;
            seen.insert(*path);
            Value extra = Value::object({});
            extra.set("season_number",
                      Value(static_cast<double>(season_number)));
            entries.push_back(url_result(
                "https://www.americastestkitchen.com" + *path,
                "AmericasTestKitchen", ep_id,
                ep_title ? clean_html(*ep_title) : std::nullopt, false,
                extra));
        }
        return entries;
    };
    if (!season_str.empty()) {
        long long season = std::stoll(season_str);
        return playlist_result(Value(season_entries(season)),
                               "season_" + season_str,
                               "Season " + season_str);
    }
    Value::Array entries;
    for (long long season_number = 1;; ++season_number) {
        auto season = season_entries(season_number);
        if (season.empty()) break;
        for (auto& e : season) entries.push_back(e);
    }
    return playlist_result(Value(entries),
                           url_path.empty() ? domain : url_path, title);
IE_END

// ---- peloton.py (login not ported) ----
IE_CLASS(PelotonIE, "peloton",
         R"RE(https?://members\.onepeloton\.com/classes/player/(?P<id>[a-f0-9]+))RE")
    std::string video_id = match_id(url).value_or("");
    ctx.webpage("https://api.onepeloton.com/api/started_client_session",
                video_id, false);
    auto metadata_resp = ctx.json(
        "https://api.onepeloton.com/api/ride/" + video_id +
            "/details?stream_source=multichannel",
        video_id);
    Value metadata = metadata_resp.value_or(Value::object({}));
    const Value* ride_ptr = jget(metadata, "ride");
    if (!ride_ptr) throw ExtractorError("Missing stream metadata");
    Value ride = *ride_ptr;
    auto token_resp = ctx.json(
        "https://api.onepeloton.com/api/subscription/stream", video_id,
        false);
    std::string token =
        token_resp ? jstr(*token_resp, "token").value_or("") : "";
    Value::Array formats;
    Value subtitles = Value::object({});
    bool is_live = false;
    if (jstr(ride, "content_format").value_or("") == "audio") {
        Value f = Value::object({});
        f.set("url", Value(jstr(ride, "vod_stream_url").value_or("") +
                           "?hdnea=" + token));
        f.set("ext", Value("m4a"));
        f.set("format_id", Value("audio"));
        f.set("vcodec", Value("none"));
        formats.push_back(f);
    } else {
        std::string manifest_url;
        if (auto vod = jstr(ride, "vod_stream_url")) {
            std::string captions;
            const Value* caps = jget(ride, "captions");
            if (caps && caps->is_array())
                for (const auto& c : caps->as_array())
                    if (c.is_string()) {
                        std::string lang = c.as_string();
                        auto dash = lang.find('-');
                        if (dash != std::string::npos)
                            lang = lang.substr(0, dash);
                        if (!captions.empty()) captions += ",";
                        captions += lang;
                    }
            manifest_url =
                "https://members.onepeloton.com/.netlify/functions/"
                "m3u8-proxy?displayLanguage=en&acceptedSubtitles=" +
                captions + "&url=" + *vod + "?hdnea=" + token;
        } else if (auto live = jstr(ride, "live_stream_url")) {
            manifest_url = *live + "?hdnea=" + token;
            is_live = true;
        } else {
            throw ExtractorError("Missing video URL");
        }
        auto [fmts, subs] =
            ctx.m3u8_formats_and_subtitles(manifest_url, video_id);
        for (auto& f : fmts) formats.push_back(f);
        subtitles = subs;
    }
    Value::Array chapters;
    const Value* segments = jget(metadata, "segments");
    const Value* segment_list =
        segments ? jget(*segments, "segment_list") : nullptr;
    if (segment_list && segment_list->is_array())
        for (const auto& segment : segment_list->as_array()) {
            Value chapter = Value::object({});
            const Value* start = jget(segment, "start_time_offset");
            const Value* length = jget(segment, "length");
            chapter.set("start_time", start ? *start : Value());
            chapter.set("end_time",
                        start && length && start->is_number() &&
                                length->is_number()
                            ? Value(start->as_number() + length->as_number())
                            : Value());
            chapter.set("title", str_or_null(jstr(segment, "name")));
            chapters.push_back(chapter);
        }
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", str_or_null(jstr(ride, "title")));
    out.set("formats", Value(formats));
    auto thumb = jstr(ride, "image_url");
    out.set("thumbnail", thumb ? str_or_null(url_or_none(*thumb)) : Value());
    out.set("description", str_or_null(jstr(ride, "description")));
    const Value* instructor = jget(ride, "instructor");
    out.set("creator",
            instructor ? str_or_null(jstr(*instructor, "name")) : Value());
    const Value* air = jget(ride, "original_air_time");
    out.set("release_timestamp", air ? *air : Value());
    out.set("timestamp", air ? *air : Value());
    out.set("subtitles", subtitles);
    const Value* length = jget(ride, "length");
    auto duration = length ? float_or_none(*length) : std::nullopt;
    out.set("duration", duration ? Value(*duration) : Value());
    Value::Array categories;
    if (auto category = jstr(ride, "fitness_discipline_display_name"))
        categories.push_back(Value(*category));
    out.set("categories", Value(categories));
    Value::Array tags;
    const Value* equipment = jget(ride, "equipment_tags");
    if (equipment && equipment->is_array())
        for (const auto& t : equipment->as_array())
            if (auto name = jstr(t, "name")) tags.push_back(Value(*name));
    out.set("tags", Value(tags));
    out.set("is_live", Value(is_live));
    out.set("chapters", Value(chapters));
    return out;
IE_END

IE_CLASS(PelotonLiveIE, "peloton:live",
         R"RE(https?://members\.onepeloton\.com/player/live/(?P<id>[a-f0-9]+))RE")
    std::string workout_id = match_id(url).value_or("");
    auto resp = ctx.json("https://api.onepeloton.com/api/peloton/" + workout_id,
                         workout_id);
    Value peloton = resp.value_or(Value::object({}));
    auto ride_id = jstr_or_num(peloton, "ride_id");
    if (!ride_id) throw ExtractorError("Missing video ID");
    const Value* live = jget(peloton, "is_live");
    const Value* encore = jget(peloton, "is_encore");
    bool is_live = live && live->is_bool() && live->as_bool();
    bool is_encore = encore && encore->is_bool() && encore->as_bool();
    if (!is_live || is_encore ||
        jstr(peloton, "status").value_or("") != "PRE_START")
        return url_result(
            "https://members.onepeloton.com/classes/player/" + *ride_id,
            "peloton");
    throw ExtractorError("Ride has not started");
IE_END

}  // namespace

void register_group60_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<StreaksIE>());
    out.push_back(std::make_shared<TBSJPEpisodeIE>());
    out.push_back(std::make_shared<TBSJPProgramIE>());
    out.push_back(std::make_shared<TBSJPPlaylistIE>());
    out.push_back(std::make_shared<NTVCoJpCUIE>());
    out.push_back(std::make_shared<SproutVideoIE>());
    out.push_back(std::make_shared<VidsIoIE>());
    out.push_back(std::make_shared<AmericasTestKitchenIE>());
    out.push_back(std::make_shared<AmericasTestKitchenSeasonIE>());
    out.push_back(std::make_shared<PelotonIE>());
    out.push_back(std::make_shared<PelotonLiveIE>());
}

}  // namespace ytdlp
