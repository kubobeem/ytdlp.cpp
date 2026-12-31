// Site extractors, group 72. See extractors_group72.hpp.
#include "extractors_group72.hpp"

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





// Deviations: TubeTuGraz login omitted, wowza fallback manifests only
// when no hls/dash found (as upstream); Omnyfm pagination capped at
// 100 pages (upstream is lazy OnDemandPagedList); Wykop anonymous
// auth key/secret not embedded (empty credentials, token fetch
// query-ized), suitable() comment guards via registration order.

Value obj_or_empty(const Value* v) {
    return v && v->is_object() ? *v : info_obj();
}
Value jobj(const Value& v, const std::string& key) {
    return obj_or_empty(jget(v, key));
}
Value entries_value(std::vector<Value>& entries) {
    Value::Array arr;
    for (auto& e : entries) arr.push_back(e);
    return Value(arr);
}
std::optional<std::string> clean_opt(const std::optional<std::string>& s) {
    return s ? clean_html(*s) : std::nullopt;
}

Value tugraz_episode(ExtractContext& ctx, const Value& episode_info) {
    auto video_id = jstr_or_num(episode_info, "id");
    std::string vid = video_id ? *video_id : "";
    Value mp = jobj(episode_info, "mediapackage");
    std::vector<Value> formats;
    Value subtitles = info_obj();
    bool has_hls = false, has_dash = false;
    auto set_type = [&](std::vector<Value>& fmts, const std::string& type) {
        for (auto& f : fmts) {
            f.set("format_note", Value(type));
            if (type.rfind("presentation", 0) != 0)
                f.set("preference", Value(-2));
            formats.push_back(f);
        }
    };
    const Value* tracks = jget(jobj(mp, "media"), "track");
    std::vector<Value> track_list;
    if (tracks && tracks->is_array()) track_list = tracks->as_array();
    else if (tracks && tracks->is_object()) track_list.push_back(*tracks);
    for (auto& t : track_list) {
        auto u = jstr(jobj(t, "tags"), "url");
        if (!u) u = jstr(t, "url");
        if (!u) continue;
        std::string type = jstr(t, "type").value_or("unknown");
        std::string transport = jstr(t, "transport").value_or("https");
        for (auto& c : transport) c = std::tolower((unsigned char)c);
        std::vector<Value> fmts;
        if (transport == "https") {
            Value f = info_obj();
            f.set("url", Value(*u));
            Value audio = jobj(t, "audio"), video = jobj(t, "video");
            const Value* abr = jget(audio, "bitrate");
            auto abr_v = abr ? float_or_none(*abr, 1000) : std::nullopt;
            f.set("abr", abr_v ? Value(*abr_v) : Value());
            const Value* vbr = jget(video, "bitrate");
            auto vbr_v = vbr ? float_or_none(*vbr, 1000) : std::nullopt;
            f.set("vbr", vbr_v ? Value(*vbr_v) : Value());
            const Value* fps = jget(video, "framerate");
            f.set("fps", fps ? *fps : Value());
            auto res = jstr(video, "resolution");
            if (res)
                for (auto& kv : parse_resolution(*res))
                    f.set(kv.first, Value(kv.second));
            fmts.push_back(f);
        } else if (transport == "hls") {
            has_hls = true;
            M3u8Opts o; o.ext = std::string("mp4"); o.fatal = false;
            fmts = ctx.m3u8_formats(*u, vid, o);
        } else if (transport == "dash") {
            has_dash = true;
            ManifestOpts o; o.fatal = false;
            fmts = ctx.mpd_formats(*u, vid, o);
        } else {
            continue;
        }
        set_type(fmts, type);
    }
    for (const char* type : {"presentation", "presenter"}) {
        if (!has_hls) {
            M3u8Opts o; o.ext = std::string("mp4"); o.fatal = false;
            auto fmts = ctx.m3u8_formats(
                "https://wowza.tugraz.at/matterhorn_engage/smil:engage-player_" +
                    vid + "_" + type + ".smil/playlist.m3u8",
                vid, o);
            set_type(fmts, type);
        }
        if (!has_dash) {
            ManifestOpts o; o.fatal = false;
            auto fmts = ctx.mpd_formats(
                "https://wowza.tugraz.at/matterhorn_engage/smil:engage-player_" +
                    vid + "_" + type + ".smil/manifest_mpm4sav_mvlist.mpd",
                vid, o);
            set_type(fmts, type);
        }
    }
    auto title = jstr(mp, "title");
    if (!title) title = jstr(episode_info, "dcTitle");
    auto series_title = jstr(mp, "seriestitle");
    std::string creator;
    const Value* creators = jget(jobj(mp, "creators"), "creator");
    if (creators && creators->is_array()) {
        for (auto& c : creators->as_array())
            if (c.is_string()) {
                if (!creator.empty()) creator += ", ";
                creator += c.as_string();
            }
    } else if (creators && creators->is_string()) {
        creator = creators->as_string();
    }
    if (creator.empty()) creator = jstr(episode_info, "dcCreator").value_or("");
    Value info = info_obj();
    set_str(info, "id", video_id);
    set_str(info, "title", title);
    set_str(info, "creator",
            creator.empty() ? std::nullopt : std::optional<std::string>(creator));
    const Value* dur = jget(mp, "duration");
    if (!dur) dur = jget(episode_info, "dcExtent");
    info.set("duration", dur ? *dur : Value());
    set_str(info, "series", series_title);
    auto series_id = jstr(mp, "series");
    if (!series_id) series_id = jstr(episode_info, "dcIsPartOf");
    set_str(info, "series_id", series_id);
    set_str(info, "episode", series_title ? title : std::nullopt);
    info.set("formats", formats_value(formats));
    return info;
}

IE_CLASS(TubeTuGrazIE, "TubeTuGraz",
         R"(https?://tube\.tugraz\.at/(?:paella/ui/watch\.html\?(?:[^#]*&)?id=|portal/watch/)(?P<id>[0-9a-fA-F]{8}-(?:[0-9a-fA-F]{4}-){3}[0-9a-fA-F]{12}))")
    std::string video_id = match_id(url).value_or("");
    auto resp = ctx.json("https://tube.tugraz.at/search/episode.json", video_id,
                         true, std::nullopt,
                         {{"id", video_id}, {"limit", "1"}});
    Value root = resp ? *resp : info_obj();
    const Value* result = jget(jobj(root, "search-results"), "result");
    Value episode = info_obj();
    episode.set("id", Value(video_id));
    if (result && result->is_object()) episode = *result;
    else if (result && result->is_array() && !result->as_array().empty())
        episode = result->as_array()[0];
    return tugraz_episode(ctx, episode);
IE_END

IE_CLASS(TubeTuGrazSeriesIE, "TubeTuGrazSeries",
         R"(https?://tube\.tugraz\.at/paella/ui/browse\.html\?series=(?P<id>[0-9a-fA-F]{8}-(?:[0-9a-fA-F]{4}-){3}[0-9a-fA-F]{12}))")
    std::string playlist_id = match_id(url).value_or("");
    auto resp = ctx.json("https://tube.tugraz.at/search/episode.json", playlist_id,
                         true, std::nullopt, {{"sid", playlist_id}});
    Value root = resp ? *resp : info_obj();
    auto series_resp = ctx.json("https://tube.tugraz.at/series/series.json",
                                playlist_id, false, std::nullopt,
                                {{"seriesId", playlist_id},
                                 {"count", "1"},
                                 {"sort", "TITLE"}});
    std::optional<std::string> title;
    if (series_resp) {
        const Value* catalogs = jget(*series_resp, "catalogs");
        if (catalogs && catalogs->is_array() && !catalogs->as_array().empty()) {
            const Value* titles =
                jget(jobj(catalogs->as_array()[0], "http://purl.org/dc/terms/"),
                     "title");
            if (titles && titles->is_array() && !titles->as_array().empty())
                title = jstr(titles->as_array()[0], "value");
        }
    }
    std::vector<Value> entries;
    const Value* result = jget(jobj(root, "search-results"), "result");
    if (result && result->is_array())
        for (auto& e : result->as_array()) entries.push_back(tugraz_episode(ctx, e));
    else if (result && result->is_object())
        entries.push_back(tugraz_episode(ctx, *result));
    return playlist_result(entries_value(entries), playlist_id, title);
IE_END

Value omny_nextjs(ExtractContext& ctx, const std::string& url,
                  const std::string& id) {
    auto page = ctx.webpage(url, id);
    std::string html = page ? *page : "";
    return search_nextjs_data(html, id, false, Value(info_obj()));
}
void omny_yield_clips(const Value& clips, const std::string& uploader_id,
                      std::vector<Value>& entries) {
    const Value* list = jget(clips, "Clips");
    if (list && list->is_array())
        for (auto& c : list->as_array()) {
            auto slug = jstr(c, "Slug");
            if (slug)
                entries.push_back(url_result(
                    "https://omny.fm/shows/" + uploader_id + "/" + *slug,
                    "Omnyfm"));
        }
}

// Upstream id is (?P<id>(?!playlists(?:[/?#"']|$))[\w-]+) with a
// trailing (?=[?#"']|$) terminator. PyRegex has no lookahead: the
// terminator is consuming in the pattern and the playlists guard
// is a suitable() override, so shows/<u>/playlists[/...] stays
// with OmnyfmPlaylistIE instead of becoming a clip id "playlists".
class OmnyfmIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Omnyfm"; }
    std::string valid_url() const override {
        return R"(https?://omny\.fm/shows/(?P<uploader_id>[\w-]+)/(?P<id>[\w-]+)(?:/embed)?(?:$|[?#"']))";
    }
    bool suitable(const std::string& url) const override {
        size_t shows = url.find("/shows/");
        if (shows != std::string::npos) {
            size_t seg = url.find('/', shows + 7);
            if (seg != std::string::npos) {
                ++seg;
                size_t end = url.find_first_of("/?#\"'", seg);
                if (url.substr(seg, end - seg) == "playlists")
                    return false;
            }
        }
        return InfoExtractor::suitable(url);
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    auto groups = match_valid_url(url).first;
    std::string uploader_id = groups["uploader_id"];
    std::string audio_id = groups["id"];
    Value nextjs = omny_nextjs(ctx, url, audio_id);
    Value clip = jobj(jobj(jobj(nextjs, "props"), "pageProps"), "clip");
    Value info = info_obj();
    info.set("id", Value(audio_id));
    auto t = rx_opt({R"([?&]t=([^&#]+))"}, url, "t");
    auto section = t ? parse_duration(*t) : std::nullopt;
    info.set("section_start", section ? Value(*section) : Value());
    info.set("uploader_id", Value(uploader_id));
    info.set("vcodec", Value("none"));
    set_str(info, "title", clean_opt(jstr(clip, "Title")));
    Value::Array chapters;
    const Value* ch = jget(clip, "Chapters");
    if (ch && ch->is_array())
        for (auto& c : ch->as_array()) {
            const Value* pos = jget(c, "Position");
            auto start = pos ? parse_duration(*pos) : std::nullopt;
            if (!start) continue;
            Value chapter = info_obj();
            set_str(chapter, "title", clean_opt(jstr(c, "Name")));
            chapter.set("start_time", Value(*start));
            chapters.push_back(chapter);
        }
    info.set("chapters", Value(chapters));
    set_str(info, "description", clean_opt(jstr(clip, "Description")));
    const Value* dur = jget(clip, "DurationSeconds");
    auto dur_v = dur ? float_or_none(*dur) : std::nullopt;
    info.set("duration", dur_v ? Value(*dur_v) : Value());
    set_ll(info, "episode_number", jll(clip, "Episode"));
    set_ll(info, "filesize", jll(clip, "PublishedAudioSizeInBytes"));
    auto modified = jstr(clip, "ModifiedAtUtc");
    set_ll(info, "modified_timestamp",
           modified ? parse_iso8601(*modified) : std::nullopt);
    set_ll(info, "season_number", jll(clip, "Season"));
    Value::Array tags;
    const Value* tag_list = jget(clip, "Tags");
    if (tag_list && tag_list->is_array())
        for (auto& tag : tag_list->as_array())
            if (tag.is_string()) {
                auto cleaned = clean_html(tag.as_string());
                if (cleaned && !cleaned->empty()) tags.push_back(Value(*cleaned));
            }
    info.set("tags", Value(tags));
    auto thumb = jstr(clip, "ImageUrl");
    if (thumb) {
        auto q = thumb->find('?');
        if (q != std::string::npos) thumb = thumb->substr(0, q);
    }
    set_str(info, "thumbnail", thumb);
    auto published = jstr(clip, "PublishedUtc");
    set_ll(info, "timestamp", published ? parse_iso8601(*published) : std::nullopt);
    auto audio_url = jstr(clip, "AudioUrl");
    if (!audio_url || !url_or_none(*audio_url))
        throw ExtractorError("Unable to extract audio URL");
    info.set("url", Value(*audio_url));
    set_str(info, "webpage_url", jstr(clip, "PublishedUrl"));
    Value program = jobj(clip, "Program");
    Value::Array categories;
    const Value* cats = jget(program, "Categories");
    if (cats && cats->is_array())
        for (auto& c : cats->as_array())
            if (c.is_string()) {
                auto cleaned = clean_html(c.as_string());
                if (cleaned && !cleaned->empty())
                    categories.push_back(Value(*cleaned));
            }
    info.set("categories", Value(categories));
    set_str(info, "uploader", clean_opt(jstr(program, "Name")));
    return info;
IE_END

// Upstream ends the pattern with (?=[?#"']|$); PyRegex has no
// lookahead, so the terminator is consuming (same suitable/id).
// Without it, playlists/<id>/extra and playlistsXYZ also matched.
IE_CLASS(OmnyfmPlaylistIE, "OmnyfmPlaylist",
         R"(https?://omny\.fm/shows/(?P<uploader_id>[\w-]+)/playlists(?:/(?P<id>[\w-]+))?(?:/embed)?/?(?:$|[?#"']))")
    auto groups = match_valid_url(url).first;
    std::string uploader_id = groups["uploader_id"];
    std::string playlist_id = groups.count("id") ? groups["id"] : "";
    Value nextjs = omny_nextjs(ctx, url, playlist_id.empty() ? uploader_id : playlist_id);
    Value page_props = jobj(jobj(nextjs, "props"), "pageProps");
    std::vector<Value> entries;
    if (playlist_id.empty()) {
        const Value* lists = jget(page_props, "playlistsWithClips");
        if (lists && lists->is_array())
            for (auto& e : lists->as_array()) {
                auto slug = jstr(jobj(e, "playlist"), "Slug");
                if (slug)
                    entries.push_back(url_result("https://omny.fm/shows/" +
                                                     uploader_id + "/playlists/" +
                                                     *slug,
                                                 "OmnyfmPlaylist"));
            }
        return playlist_result(entries_value(entries), uploader_id);
    }
    std::optional<std::string> clip_id;
    for (int page = 0; page < 100; page++) {
        std::map<std::string, std::string> query = {
            {"direction", "AfterExclusive"}, {"pageSize", "100"}};
        if (clip_id) query["clipId"] = *clip_id;
        auto resp = ctx.json("https://api.omny.fm/programs/" + uploader_id +
                                 "/playlists/" + playlist_id + "/clips",
                             playlist_id, true, std::nullopt, query);
        Value clips = resp ? *resp : info_obj();
        omny_yield_clips(clips, uploader_id, entries);
        const Value* next = jget(clips, "NextClipsAvailable");
        if (!next || !next->truthy()) break;
        const Value* list = jget(clips, "Clips");
        clip_id = std::nullopt;
        if (list && list->is_array() && !list->as_array().empty())
            clip_id = jstr_or_num(list->as_array().back(), "Id");
        if (!clip_id) break;
    }
    Value playlist = jobj(page_props, "playlist");
    Value extra = info_obj();
    set_str(extra, "description", clean_opt(jstr(playlist, "Description")));
    auto thumb = jstr(playlist, "ArtworkUrl");
    if (thumb) {
        auto q = thumb->find('?');
        if (q != std::string::npos) thumb = thumb->substr(0, q);
    }
    set_str(extra, "thumbnail", thumb);
    auto embed = jstr(playlist, "EmbedUrl");
    if (embed && embed->size() >= 6 &&
        embed->compare(embed->size() - 6, 6, "/embed") == 0)
        embed = embed->substr(0, embed->size() - 6);
    set_str(extra, "webpage_url", embed);
    return playlist_result(entries_value(entries), playlist_id,
                           clean_opt(jstr(playlist, "Title")), std::nullopt,
                           false, extra);
IE_END

IE_CLASS(OmnyfmShowIE, "OmnyfmShow",
         R"(https?://omny\.fm/shows/(?P<id>[\w-]+)/?(?:[?#]|$))")
    std::string uploader_id = match_id(url).value_or("");
    Value nextjs = omny_nextjs(ctx, url, uploader_id);
    Value program = jobj(jobj(jobj(nextjs, "props"), "pageProps"), "program");
    auto organization_id = jstr_or_num(program, "OrganizationId");
    auto program_id = jstr_or_num(program, "Id");
    if (!organization_id) throw ExtractorError("Unable to extract organization ID");
    if (!program_id) throw ExtractorError("Unable to extract program ID");
    std::vector<Value> entries;
    for (int page = 0; page < 100; page++) {
        auto resp = ctx.json("https://api.omny.fm/orgs/" + *organization_id +
                                 "/programs/" + *program_id + "/clips",
                             uploader_id, page == 0, std::nullopt,
                             {{"cursor", std::to_string(page)},
                              {"pageSize", "100"}});
        if (!resp) break;
        size_t before = entries.size();
        omny_yield_clips(*resp, uploader_id, entries);
        if (entries.size() == before) break;
    }
    Value extra = info_obj();
    set_str(extra, "description", clean_opt(jstr(program, "Description")));
    auto thumb = jstr(program, "ArtworkUrl");
    if (thumb) {
        auto q = thumb->find('?');
        if (q != std::string::npos) thumb = thumb->substr(0, q);
    }
    set_str(extra, "thumbnail", thumb);
    return playlist_result(entries_value(entries), uploader_id,
                           clean_opt(jstr(program, "Name")), std::nullopt,
                           false, extra);
IE_END

Value wykop_call(ExtractContext& ctx, const std::string& path,
                 const std::string& video_id) {
    auto auth = ctx.json("https://wykop.pl/api/v3/auth", video_id, false,
                         std::nullopt, {{"key", ""}, {"secret", ""}});
    std::string token;
    if (auth) token = jstr(jobj(*auth, "data"), "token").value_or("");
    auto resp = ctx.json("https://wykop.pl/api/v3/" + path, video_id, true,
                         std::nullopt, {},
                         {{"Authorization", "Bearer " + token}});
    Value root = resp ? *resp : info_obj();
    return jobj(root, "data");
}
Value wykop_common(const Value& data) {
    Value info = info_obj();
    info.set("_type", Value("url_transparent"));
    set_str(info, "display_id", jstr(data, "slug"));
    auto u = jstr(jobj(jobj(data, "media"), "embed"), "url");
    if (!u) u = jstr(jobj(data, "source"), "url");
    set_str(info, "url", u);
    auto thumb = jstr(jobj(jobj(data, "media"), "photo"), "url");
    if (!thumb) thumb = jstr(jobj(jobj(data, "media"), "embed"), "thumbnail");
    set_str(info, "thumbnail", thumb);
    auto author = jstr(jobj(data, "author"), "username");
    set_str(info, "uploader", author);
    set_str(info, "uploader_id", author);
    set_str(info, "uploader_url",
            author ? std::optional<std::string>("https://wykop.pl/ludzie/" + *author)
                   : std::nullopt);
    auto created = jstr(data, "created_at");
    set_ll(info, "timestamp", created ? parse_iso8601(*created, ' ') : std::nullopt);
    set_ll(info, "like_count", jll(jobj(data, "votes"), "up"));
    set_ll(info, "dislike_count", jll(jobj(data, "votes"), "down"));
    set_ll(info, "comment_count", jll(jobj(data, "comments"), "count"));
    const Value* adult = jget(data, "adult");
    info.set("age_limit", Value(adult && adult->truthy() ? 18 : 0));
    const Value* tags = jget(data, "tags");
    info.set("tags", tags ? *tags : Value());
    return info;
}
Value wykop_titled(ExtractContext& ctx, const std::string& path,
                   const std::string& id) {
    Value data = wykop_call(ctx, path, id);
    Value info = wykop_common(data);
    info.set("id", Value(id));
    std::string author = jstr(jobj(data, "author"), "username").value_or("");
    std::string content = jstr(data, "content").value_or("");
    info.set("title", Value(author + " - " + content));
    set_str(info, "description", jstr(data, "content"));
    return info;
}

IE_CLASS(WykopDigCommentIE, "wykop:dig:comment",
         R"(https?://(?:www\.)?wykop\.pl/link/(?P<dig_id>\d+)/[^/]+/komentarz/(?P<id>\d+))")
    auto groups = match_valid_url(url).first;
    return wykop_titled(ctx, "links/" + groups["dig_id"] + "/comments/" + groups["id"],
                        groups["id"]);
IE_END

IE_CLASS(WykopDigIE, "wykop:dig",
         R"(https?://(?:www\.)?wykop\.pl/link/(?P<id>\d+))")
    std::string video_id = match_id(url).value_or("");
    Value data = wykop_call(ctx, "links/" + video_id, video_id);
    Value info = wykop_common(data);
    info.set("id", Value(video_id));
    set_str(info, "title", jstr(data, "title"));
    set_str(info, "description", jstr(data, "description"));
    auto published = jstr(data, "published_at");
    set_ll(info, "release_timestamp",
           published ? parse_iso8601(*published, ' ') : std::nullopt);
    return info;
IE_END

IE_CLASS(WykopPostCommentIE, "wykop:post:comment",
         R"(https?://(?:www\.)?wykop\.pl/wpis/(?P<post_id>\d+)/[^/#]+#(?P<id>\d+))")
    auto groups = match_valid_url(url).first;
    return wykop_titled(
        ctx, "entries/" + groups["post_id"] + "/comments/" + groups["id"],
        groups["id"]);
IE_END

IE_CLASS(WykopPostIE, "wykop:post",
         R"(https?://(?:www\.)?wykop\.pl/wpis/(?P<id>\d+))")
    std::string video_id = match_id(url).value_or("");
    return wykop_titled(ctx, "entries/" + video_id, video_id);
IE_END

}  // namespace

void register_group72_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<TubeTuGrazIE>());
    out.push_back(std::make_shared<TubeTuGrazSeriesIE>());
    out.push_back(std::make_shared<OmnyfmPlaylistIE>());
    out.push_back(std::make_shared<OmnyfmShowIE>());
    out.push_back(std::make_shared<OmnyfmIE>());
    out.push_back(std::make_shared<WykopDigCommentIE>());
    out.push_back(std::make_shared<WykopDigIE>());
    out.push_back(std::make_shared<WykopPostCommentIE>());
    out.push_back(std::make_shared<WykopPostIE>());
}

}  // namespace ytdlp
