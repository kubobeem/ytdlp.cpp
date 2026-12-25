// Site extractors, group 71. See extractors_group71.hpp.
#include "extractors_group71.hpp"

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





// Deviations: FOX/NatGeo login+device registration and hardcoded API
// key omitted (empty key, POST body query-ized); SRMediathek ARD base
// _extract_media_info simplified to player JSON url search; HRTi login
// omitted, search URI guessed from clientapi shape, token empty;
// ThisVid pagination capped at 50 pages, private-video login error is
// plain ExtractorError; Idagio negative lookahead dropped (Track
// registered before Recording, Playlist personal/ guard via order).

Value obj_or_empty(const Value* v) {
    return v && v->is_object() ? *v : info_obj();
}
Value jobj(const Value& v, const std::string& key) {
    return obj_or_empty(jget(v, key));
}
std::optional<long long> jll_scaled(const Value& v, const std::string& key,
                                    double scale) {
    const Value* f = jget(v, key);
    return f ? int_or_none(*f, scale) : std::nullopt;
}
Value names_array(const Value& v) {
    Value::Array out;
    if (v.is_array())
        for (auto& e : v.as_array()) {
            auto n = jstr(e, "name");
            if (n) out.push_back(Value(*n));
        }
    else {
        auto n = jstr(v, "name");
        if (n) out.push_back(Value(*n));
    }
    return Value(out);
}
void append_names(Value::Array& out, const Value& v) {
    Value names = names_array(v);
    for (auto& e : names.as_array()) out.push_back(e);
}
Value entries_value(std::vector<Value>& entries) {
    Value::Array arr;
    for (auto& e : entries) arr.push_back(e);
    return Value(arr);
}

Value fox_extract(ExtractContext& ctx, const std::string& video_id) {
    auto resp = ctx.json("https://api3.fox.com/v2.0/watch", video_id, true,
                         std::nullopt,
                         {{"streamId", video_id}, {"streamType", "vod"}},
                         {{"X-Api-Key", ""}});
    Value video = resp ? *resp : info_obj();
    std::vector<Value> formats;
    Value subtitles = info_obj();
    auto release_url = jstr(video, "url");
    if (release_url) {
        auto play = ctx.json(*release_url, video_id, false);
        if (play) {
            auto m3u8_url = jstr(*play, "playURL");
            if (m3u8_url) add_m3u8(ctx, *m3u8_url, video_id, formats, subtitles);
        }
    }
    Value data = jobj(jobj(video, "trackingData"), "properties");
    const Value* docs = jget(video, "documentReleases");
    if (docs && docs->is_array())
        for (auto& d : docs->as_array()) {
            auto u = jstr(d, "url");
            if (u && jstr(d, "format") == std::optional<std::string>("SCC")) {
                Value sub = info_obj();
                sub.set("url", Value(*u));
                sub.set("ext", Value("scc"));
                subtitles.set("en", Value(Value::Array{sub}));
                break;
            }
        }
    Value info = info_obj();
    info.set("id", Value(video_id));
    set_str(info, "title", jstr(video, "name"));
    info.set("formats", formats_value(formats));
    set_str(info, "description", jstr(video, "description"));
    auto dur = jll(video, "durationInSeconds");
    if (!dur) dur = jll(video, "duration");
    set_ll(info, "duration", dur);
    auto published = jstr(video, "datePublished");
    set_ll(info, "timestamp",
           published ? unified_timestamp(*published) : std::nullopt);
    const Value* rating = jget(video, "contentRating");
    auto age = rating ? parse_age_limit(*rating) : std::nullopt;
    info.set("age_limit", age ? Value(*age) : Value());
    auto creator = jstr(data, "brand");
    if (!creator) creator = jstr(data, "network");
    if (!creator) creator = jstr(video, "network");
    set_str(info, "creator", creator);
    auto series = jstr(video, "seriesName");
    if (!series) series = jstr(data, "seriesName");
    if (!series) series = jstr(data, "show");
    set_str(info, "series", series);
    set_ll(info, "season_number", jll(video, "seasonNumber"));
    set_str(info, "episode", jstr(video, "name"));
    set_ll(info, "episode_number", jll(video, "episodeNumber"));
    set_str(info, "thumbnail", jstr(jobj(jobj(video, "images"), "still"), "raw"));
    set_ll(info, "release_year", jll(video, "releaseYear"));
    info.set("subtitles", subtitles);
    return info;
}

IE_CLASS(FOXIE, "FOX",
         R"(https?://(?:www\.)?fox(?:sports)?\.com/(?:watch|replay)/(?P<id>[\da-fA-F]+))")
    return fox_extract(ctx, match_id(url).value_or(""));
IE_END

IE_CLASS(NationalGeographicTVIE, "NationalGeographicTV",
         R"(https?://(?:www\.)?nationalgeographic\.com/tv/watch/(?P<id>[\da-fA-F]+))")
    return fox_extract(ctx, match_id(url).value_or(""));
IE_END

IE_CLASS(SRMediathekIE, "sr:mediathek",
         R"(https?://(?:www\.)?sr-mediathek\.de/index\.php\?.*?&id=(?P<id>\d+))")
    std::string video_id = match_id(url).value_or("");
    auto page = ctx.webpage(url, video_id);
    std::string webpage = page ? *page : "";
    SearchOpts o; o.fatal = false;
    auto description = og_search_description(webpage, o);
    if (description &&
        *description == "Der gewünschte Beitrag ist leider nicht mehr vorhanden.")
        throw ExtractorError("Video " + video_id + " is no longer available", true);
    auto player_url = rx_opt(
        {R"(data-mediacollection-ardplayer=["']([^"']+))"}, webpage, "player URL");
    std::vector<Value> formats;
    Value subtitles = info_obj();
    if (player_url) {
        std::string pu = *player_url;
        if (pu.rfind("//", 0) == 0) pu = "https:" + pu;
        auto media = ctx.json(pu, video_id, false);
        if (media) {
            for (const char* key : {"url", "stream", "hls", "mp4"}) {
                auto u = jstr(*media, key);
                if (u && url_or_none(*u)) {
                    if (determine_ext(*u).value_or("") == "m3u8")
                        add_m3u8(ctx, *u, video_id, formats, subtitles);
                    else {
                        Value f = info_obj();
                        f.set("url", Value(*u));
                        formats.push_back(f);
                    }
                    break;
                }
            }
        }
    }
    auto article = rx_opt({R"((?s)article__content.*?<p[^>]*>(.*?)</p>)"},
                          webpage, "article");
    std::string article_text = article ? *article : webpage;
    auto clean1 = [&](const std::string& pat) {
        auto v = rx_opt({pat}, webpage, "field");
        return v ? clean_html(*v) : std::nullopt;
    };
    Value info = info_obj();
    info.set("id", Value(video_id));
    info.set("formats", formats_value(formats));
    info.set("subtitles", subtitles);
    set_str(info, "title",
            clean1(R"((?s)class="[^"]*ardplayer-title[^"]*"[^>]*>(.*?)</)"));
    auto channel = clean1(
        R"((?s)teaser__image__caption__text--subheadline[^>]*>(.*?)</)");
    if (channel) {
        auto pos = channel->find('|');
        if (pos != std::string::npos) channel = channel->substr(0, pos);
        channel = clean_html(*channel);
    }
    set_str(info, "channel", channel);
    set_str(info, "description", description);
    auto dur_s = rx_opt({R"((\d{2}:\d{2}:\d{2}))"}, article_text, "duration");
    auto dur = dur_s ? parse_duration(*dur_s) : std::nullopt;
    info.set("duration", dur ? Value(*dur) : Value());
    auto rel = rx_opt({R"((\d{2}\.\d{2}\.\d{4}))"}, article_text, "release_date");
    set_str(info, "release_date", rel ? unified_strdate(*rel) : std::nullopt);
    set_str(info, "series",
            clean1(R"((?s)teaser__image__caption__text--headline[^>]*>(.*?)</)"));
    auto href = rx_opt({R"re(class="[^"]*teaser__link[^"]*"[^>]*href="([^"]+))re",
                        R"re(href="([^"]+)"[^>]*class="[^"]*teaser__link)re"},
                       webpage, "series_id");
    std::optional<std::string> series_id;
    if (href) {
        auto q = parse_qs(*href);
        const auto* v = q.get("sen");
        if (v && !v->empty()) series_id = (*v)[0];
    }
    set_str(info, "series_id", series_id);
    set_str(info, "thumbnail", og_search_thumbnail(webpage, o));
    return info;
IE_END

const char* kHrtiSearch = "http://clientapi.hrt.hr/client_api.php/vod_catalog/search/hr/all_in_one";

IE_CLASS(HRTiIE, "HRTi",
         R"((?:hrti:(?P<short_id>[0-9]+)|https?://hrti\.hrt\.hr/(?:#/)?video/show/(?P<id>[0-9]+)/(?P<display_id>[^/]+)?))")
    auto groups = match_valid_url(url).first;
    std::string video_id = groups.count("short_id") && !groups["short_id"].empty()
                               ? groups["short_id"] : groups["id"];
    std::string display_id =
        groups.count("display_id") && !groups["display_id"].empty()
            ? groups["display_id"] : video_id;
    auto resp = ctx.json(std::string(kHrtiSearch) + "/video_id/" + video_id +
                             "/format/json",
                         display_id);
    Value root = resp ? *resp : info_obj();
    Value video = info_obj();
    const Value* vids = jget(root, "video");
    if (vids && vids->is_array() && !vids->as_array().empty())
        video = vids->as_array()[0];
    Value title_info = jobj(video, "title");
    Value movie = info_obj();
    const Value* movies = jget(jobj(video, "video_assets"), "movie");
    if (movies && movies->is_array() && !movies->as_array().empty())
        movie = movies->as_array()[0];
    std::vector<Value> formats;
    Value subtitles = info_obj();
    auto m3u8_url = jstr(movie, "url");
    if (m3u8_url) {
        std::string u = *m3u8_url;
        auto pos = u.find("{TOKEN}");
        if (pos != std::string::npos) u.replace(pos, 7, "");
        add_m3u8(ctx, u, display_id, formats, subtitles);
    }
    Value info = info_obj();
    info.set("id", Value(video_id));
    info.set("display_id", Value(display_id));
    set_str(info, "title", jstr(title_info, "title_long"));
    auto summary = jstr(title_info, "summary_long");
    set_str(info, "description", summary ? clean_html(*summary) : std::nullopt);
    set_ll(info, "duration", jll(movie, "duration"));
    set_ll(info, "view_count", jll(video, "views"));
    set_ll(info, "average_rating", jll(video, "user_rating"));
    const Value* rating = jget(jobj(video, "parental_control"), "rating");
    auto age = rating ? parse_age_limit(*rating) : std::nullopt;
    info.set("age_limit", age ? Value(*age) : Value());
    info.set("formats", formats_value(formats));
    return info;
IE_END

IE_CLASS(HRTiPlaylistIE, "HRTiPlaylist",
         R"(https?://hrti\.hrt\.hr/(?:#/)?video/list/category/(?P<id>[0-9]+)/(?P<display_id>[^/]+)?)")
    auto groups = match_valid_url(url).first;
    std::string category_id = groups["id"];
    std::string display_id =
        groups.count("display_id") && !groups["display_id"].empty()
            ? groups["display_id"] : category_id;
    auto resp = ctx.json(std::string(kHrtiSearch) + "/category_id/" +
                             category_id + "/format/json",
                         display_id);
    Value root = resp ? *resp : info_obj();
    std::vector<Value> entries;
    const Value* listings = jget(root, "video_listings");
    bool got = false;
    if (listings && listings->is_array() && !listings->as_array().empty()) {
        const Value* alts = jget(listings->as_array()[0], "alternatives");
        if (alts && alts->is_array() && !alts->as_array().empty()) {
            const Value* list = jget(alts->as_array()[0], "list");
            if (list && list->is_array()) {
                got = true;
                for (auto& e : list->as_array()) {
                    auto id = e.is_string() ? std::optional<std::string>(e.as_string())
                                            : jstr_or_num(e, "id");
                    if (id) entries.push_back(url_result("hrti:" + *id, "HRTi"));
                }
            }
        }
    }
    if (!got) {
        const Value* vids = jget(root, "videos");
        if (vids && vids->is_array())
            for (auto& v : vids->as_array()) {
                auto id = jstr_or_num(v, "id");
                if (id) entries.push_back(url_result("hrti:" + *id, "HRTi"));
            }
    }
    return playlist_result(entries_value(entries), category_id, display_id);
IE_END

std::vector<std::string> thisvid_find_urls(const std::string& html,
                                           bool playlist) {
    std::vector<std::string> out;
    std::string pat = playlist
        ? R"(<a\b[^>]+href=["'](https?://thisvid\.com/playlist/\d+/video/[A-Za-z0-9-]+)[^>]*>)"
        : R"(<a\b[^>]+href=["'](https?://(?:www\.)?thisvid\.com/(?:videos|embed)/[A-Za-z0-9-]+)[^>]*>)";
    for (auto& u : find_all(pat, html)) out.push_back(u);
    return out;
}
Value thisvid_playlist(ExtractContext& ctx, const std::string& url,
                       const std::string& playlist_id, bool playlist) {
    auto page = ctx.webpage(url, playlist_id);
    std::string html = page ? *page : "";
    SearchOpts o; o.fatal = false;
    auto title = og_search_title(html, o);
    if (!title) title = html_extract_title(html, "title", o);
    if (title) {
        auto pos = title->rfind(" | ThisVid.com");
        if (pos != std::string::npos) title = title->substr(0, pos);
    }
    std::vector<Value> entries;
    std::string page_url = url;
    std::string cur = html;
    for (int p = 0; p < 50; p++) {
        for (auto& u : thisvid_find_urls(cur, playlist)) {
            std::string entry_url = u;
            if (playlist) {
                auto vid = rx_opt({R"(/video/([A-Za-z0-9-]+))"}, u, "video_id");
                if (vid) entry_url = "https://thisvid.com/videos/" + *vid + "/";
            }
            entries.push_back(url_result(entry_url, "ThisVid"));
        }
        auto next = rx_opt(
            {R"((?s)pagination-next.*?<a\b[^>]+href=["']([^"'#][^"']*))"}, cur,
            "next");
        if (!next) break;
        page_url = next->rfind("http", 0) == 0
                       ? *next : "https://thisvid.com" + *next;
        auto np = ctx.webpage(page_url, playlist_id, false);
        if (!np || np->empty()) break;
        cur = *np;
    }
    return playlist_result(entries_value(entries), playlist_id, title);
}

IE_CLASS(ThisVidIE, "ThisVid",
         R"(https?://(?:www\.)?thisvid\.com/(?P<type>videos|embed)/(?P<id>[A-Za-z0-9-]+))")
    auto groups = match_valid_url(url).first;
    std::string main_id = groups["id"];
    auto page = ctx.webpage(url, main_id);
    std::string webpage = page ? *page : "";
    auto title = rx_opt(
        {R"(<title\b[^>]*?>(?:Video:\s+)?(.+?)(?:\s+-\s+ThisVid(?:\.com| tube))?</title>)"},
        webpage, "title");
    if (groups["type"] == "embed") {
        auto alt = rx_opt(
            {R"(video_alt_url\s*:\s+'(https?://(?:www\.)?thisvid\.com/(?:videos|embed)/[A-Za-z0-9-]+/)',)"},
            webpage, "video_alt_url");
        if (alt && *alt != url) {
            auto p2 = ctx.webpage(*alt, main_id, false);
            if (p2) webpage = *p2;
        }
    }
    if (webpage.find(">This video is a private video") != std::string::npos)
        throw ExtractorError("Private video", true);
    auto uploader_raw = rx_opt(
        {R"((?s)<span\b[^>]*>Added by:\s*</span><a\b[^>]+class\s*=\s*["']author\b[^>]+href\s*=\s*["']https://thisvid\.com/members/([0-9]+/.{3,}?)\s*</a>)"},
        webpage, "uploader");
    std::optional<std::string> uploader, uploader_id;
    if (uploader_raw) {
        auto pos = uploader_raw->find('/');
        if (pos != std::string::npos) {
            uploader_id = uploader_raw->substr(0, pos);
            std::string rest = uploader_raw->substr(pos + 1);
            auto q = rest.find_first_of("\"'>");
            if (q != std::string::npos) rest = rest.substr(q + 1);
            auto lt = rest.find('<');
            if (lt != std::string::npos) rest = rest.substr(0, lt);
            if (!rest.empty()) uploader = rest;
        }
    }
    Value extra = info_obj();
    extra.set("age_limit", Value(18));
    set_str(extra, "uploader", uploader);
    set_str(extra, "uploader_id", uploader_id);
    return url_result(url, "Generic", std::nullopt, title, true, extra);
IE_END

IE_CLASS(ThisVidMemberIE, "ThisVidMember",
         R"(https?://thisvid\.com/members/(?P<id>\d+))")
    return thisvid_playlist(ctx, url, match_id(url).value_or(""), false);
IE_END

IE_CLASS(ThisVidPlaylistIE, "ThisVidPlaylist",
         R"(https?://thisvid\.com/playlist/(?P<id>\d+)/video/(?P<video_id>[A-Za-z0-9-]+))")
    auto groups = match_valid_url(url).first;
    const Value* nopl = ctx.params.find("noplaylist");
    if (nopl && nopl->truthy())
        return url_result("https://thisvid.com/videos/" + groups["video_id"] + "/",
                          "ThisVid");
    Value result = thisvid_playlist(ctx, url, groups["id"], true);
    auto title = jstr(result, "title");
    if (title && title->size() > 5 && title->size() % 2 == 1) {
        size_t half = title->size() / 2;
        if ((*title)[half] == '-') {
            std::string a = title->substr(0, half), b = title->substr(half + 1);
            auto trim = [](std::string s) {
                auto f = s.find_first_not_of(" \t");
                auto l = s.find_last_not_of(" \t");
                return f == std::string::npos ? std::string()
                                              : s.substr(f, l - f + 1);
            };
            if (!trim(a).empty() && trim(a) == trim(b))
                result.set("title", Value(trim(a)));
        }
    }
    return result;
IE_END

Value idagio_entries(const Value& playlist_info) {
    std::vector<Value> entries;
    const Value* tracks = jget(playlist_info, "tracks");
    if (tracks && tracks->is_array())
        for (auto& t : tracks->as_array()) {
            auto track_id = jstr_or_num(t, "id");
            auto rec_id = jstr_or_num(jobj(t, "recording"), "id");
            if (track_id && rec_id)
                entries.push_back(url_result(
                    "https://app.idagio.com/recordings/" + *rec_id +
                        "?trackId=" + *track_id,
                    "IdagioTrack", track_id));
        }
    return entries_value(entries);
}
Value idagio_playlist(ExtractContext& ctx, const std::string& api_url,
                      const std::string& playlist_id, bool display_id_key,
                      int kind) {
    auto resp = ctx.json(api_url, playlist_id);
    Value root = resp ? *resp : info_obj();
    Value info_data = jobj(root, "result");
    if (info_data.as_object().empty()) info_data = root;
    Value extra = info_obj();
    if (kind == 0) {  // recording
        Value work = jobj(info_data, "work");
        set_str(extra, "title", jstr(work, "title"));
        set_ll(extra, "timestamp", jll_scaled(info_data, "created_at", 1000));
        set_ll(extra, "modified_timestamp",
               jll_scaled(info_data, "created_at", 1000));
        set_str(extra, "location", jstr(info_data, "location"));
        Value::Array artists;
        append_names(artists, jobj(info_data, "conductor"));
        const Value* ens = jget(info_data, "ensembles");
        if (ens) append_names(artists, *ens);
        const Value* sol = jget(info_data, "soloists");
        if (sol) append_names(artists, *sol);
        extra.set("artists", Value(artists));
        extra.set("composers", names_array(jobj(work, "composer")));
        Value::Array genres;
        for (const char* k : {"genre", "subgenre"}) {
            auto t = jstr(jobj(work, k), "title");
            if (t) genres.push_back(Value(*t));
        }
        extra.set("genres", Value(genres));
        const Value* tags = jget(info_data, "tags");
        extra.set("tags", tags && tags->is_array() ? *tags
                                                   : Value(Value::Array{}));
    } else if (kind == 1) {  // album
        set_str(extra, "id", jstr_or_num(info_data, "id"));
        set_str(extra, "title", jstr(info_data, "title"));
        auto pub = jstr(info_data, "publishDate");
        set_ll(extra, "timestamp", pub ? unified_timestamp(*pub) : std::nullopt);
        auto mod = jstr(info_data, "lastModified");
        set_ll(extra, "modified_timestamp",
               mod ? unified_timestamp(*mod) : std::nullopt);
        set_str(extra, "thumbnail", jstr(info_data, "imageUrl"));
        set_str(extra, "description", jstr(info_data, "description"));
        const Value* parts = jget(info_data, "participants");
        extra.set("artists", parts ? names_array(*parts) : Value(Value::Array{}));
        const Value* tags = jget(info_data, "tags");
        extra.set("tags", tags && tags->is_array() ? *tags
                                                   : Value(Value::Array{}));
    } else if (kind == 2) {  // playlist
        set_str(extra, "id", jstr_or_num(info_data, "id"));
        set_str(extra, "title", jstr(info_data, "title"));
        set_str(extra, "thumbnail", jstr(info_data, "imageUrl"));
        set_str(extra, "description", jstr(info_data, "description"));
        extra.set("creators", names_array(jobj(info_data, "curator")));
    } else {  // personal
        set_str(extra, "title", jstr(info_data, "title"));
        set_str(extra, "thumbnail", jstr(info_data, "image_url"));
        Value::Array creators;
        auto uid = jstr_or_num(info_data, "user_id");
        if (uid) creators.push_back(Value(*uid));
        extra.set("creators", Value(creators));
        set_ll(extra, "timestamp", jll_scaled(info_data, "created_at", 1000));
        set_ll(extra, "modified_timestamp",
               jll_scaled(info_data, "updated_at", 1000));
    }
    Value result = playlist_result(idagio_entries(info_data),
                                   display_id_key ? std::nullopt
                                                  : std::optional<std::string>(playlist_id),
                                   jstr(extra, "title"), std::nullopt, false,
                                   extra);
    if (display_id_key) result.set("display_id", Value(playlist_id));
    return result;
}

IE_CLASS(IdagioTrackIE, "IdagioTrack",
         R"(https?://(?:www\.)?app\.idagio\.com(?:/[a-z]{2})?/recordings/\d+\?(?:[^#]+&)?trackId=(?P<id>\d+))")
    std::string track_id = match_id(url).value_or("");
    auto meta = ctx.json("https://api.idagio.com/v2.0/metadata/tracks/" + track_id,
                         track_id, false);
    Value track_info = meta ? *meta : info_obj();
    if (jstr(track_info, "error_code") ==
        std::optional<std::string>("idagio.error.blocked.location"))
        throw GeoRestrictedError("Geo restricted");
    auto content = ctx.json("https://api.idagio.com/v1.8/content/track/" + track_id,
                            track_id, true, std::nullopt,
                            {{"quality", "0"}, {"format", "2"}, {"client_type", "web-4"}});
    Value result = jobj(track_info, "result");
    Value piece = jobj(result, "piece");
    Value recording = jobj(result, "recording");
    Value work = jobj(jobj(piece, "workpart"), "work");
    Value info = info_obj();
    info.set("ext", Value("mp3"));
    info.set("vcodec", Value("none"));
    info.set("id", Value(track_id));
    set_str(info, "url", content ? jstr(*content, "url") : std::nullopt);
    set_str(info, "title", jstr(piece, "title"));
    set_str(info, "track", jstr(piece, "title"));
    set_ll(info, "timestamp", jll_scaled(recording, "created_at", 1000));
    set_str(info, "location", jstr(recording, "location"));
    set_ll(info, "duration", jll(result, "duration"));
    Value::Array artists;
    append_names(artists, jobj(recording, "conductor"));
    const Value* ens = jget(recording, "ensembles");
    if (ens) append_names(artists, *ens);
    const Value* sol = jget(recording, "soloists");
    if (sol) append_names(artists, *sol);
    info.set("artists", Value(artists));
    info.set("composers", names_array(jobj(work, "composer")));
    Value::Array genres;
    for (const char* k : {"genre", "subgenre"}) {
        auto t = jstr(jobj(work, k), "title");
        if (t) genres.push_back(Value(*t));
    }
    info.set("genres", Value(genres));
    return info;
IE_END

IE_CLASS(IdagioRecordingIE, "IdagioRecording",
         R"(https?://(?:www\.)?app\.idagio\.com(?:/[a-z]{2})?/recordings/(?P<id>\d+))")
    std::string id = match_id(url).value_or("");
    return idagio_playlist(ctx, "https://api.idagio.com/v2.0/metadata/recordings/" + id,
                           id, false, 0);
IE_END

IE_CLASS(IdagioAlbumIE, "IdagioAlbum",
         R"(https?://(?:www\.)?app\.idagio\.com(?:/[a-z]{2})?/albums/(?P<id>[\w-]+))")
    std::string id = match_id(url).value_or("");
    return idagio_playlist(ctx, "https://api.idagio.com/v2.0/metadata/albums/" + id,
                           id, true, 1);
IE_END

IE_CLASS(IdagioPersonalPlaylistIE, "IdagioPersonalPlaylist",
         R"(https?://(?:www\.)?app\.idagio\.com(?:/[a-z]{2})?/playlists/personal/(?P<id>[\da-f-]+))")
    std::string id = match_id(url).value_or("");
    return idagio_playlist(ctx, "https://api.idagio.com/v1.0/personal-playlists/" + id,
                           id, false, 3);
IE_END

IE_CLASS(IdagioPlaylistIE, "IdagioPlaylist",
         R"(https?://(?:www\.)?app\.idagio\.com(?:/[a-z]{2})?/playlists/(?P<id>[\w-]+))")
    std::string id = match_id(url).value_or("");
    return idagio_playlist(ctx, "https://api.idagio.com/v2.0/playlists/" + id,
                           id, true, 2);
IE_END

}  // namespace

void register_group71_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<FOXIE>());
    out.push_back(std::make_shared<NationalGeographicTVIE>());
    out.push_back(std::make_shared<SRMediathekIE>());
    out.push_back(std::make_shared<HRTiIE>());
    out.push_back(std::make_shared<HRTiPlaylistIE>());
    out.push_back(std::make_shared<ThisVidPlaylistIE>());
    out.push_back(std::make_shared<ThisVidMemberIE>());
    out.push_back(std::make_shared<ThisVidIE>());
    out.push_back(std::make_shared<IdagioTrackIE>());
    out.push_back(std::make_shared<IdagioRecordingIE>());
    out.push_back(std::make_shared<IdagioAlbumIE>());
    out.push_back(std::make_shared<IdagioPersonalPlaylistIE>());
    out.push_back(std::make_shared<IdagioPlaylistIE>());
}

}  // namespace ytdlp
