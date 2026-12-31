// Site extractors, group 55. See extractors_group55.hpp.
#include "extractors_group55.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "cookies.hpp"
#include "extractor_common.hpp"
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

std::optional<std::string> rx_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                  const std::string& text, const std::string& name,
                                  const std::string& group = "1") {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    std::optional<Value> v;
    bool numeric = !group.empty() &&
                   std::all_of(group.begin(), group.end(),
                               [](unsigned char c) { return std::isdigit(c); });
    if (numeric) v = search_regex_group(pats, text, name, std::stoi(group), o);
    else v = search_regex_group(pats, text, name, group, o);
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}
std::string rx_fatal(ExtractContext& ctx, const std::vector<std::string>& pats,
                     const std::string& text, const std::string& name,
                     const std::string& group = "1") {
    auto v = rx_opt(ctx, pats, text, name, group);
    if (!v) throw RegexNotFoundError("Unable to extract " + name);
    return *v;
}
std::optional<std::string> meta_opt(const std::vector<std::string>& names,
                                    const std::string& html) {
    SearchOpts o;
    o.fatal = false;
    return html_search_meta(names, html, std::nullopt, o);
}
Value str_or_null(const std::optional<std::string>& s) { return s ? Value(*s) : Value(); }
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
const Value* jget(const Value& v, const std::string& key) {
    return v.is_object() ? v.find(key) : nullptr;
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
    if (f->is_number()) return std::to_string(static_cast<long long>(f->as_number()));
    return std::nullopt;
}
std::optional<std::string> turl(const Value& v, const std::string& key) {
    auto s = jstr(v, key);
    return s ? url_or_none(*s) : std::nullopt;
}
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::string archive_id(const std::string& ie_key, const std::string& video_id) {
    std::string k = ie_key;
    std::transform(k.begin(), k.end(), k.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return k + " " + video_id;
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {
#define IE_END } };

// ---- simplecast.py ----
// Deviation: search API POST body is query-encoded (fetcher has no POST
// through ExtractContext::json); negative lookaheads dropped, specific
// extractors register before the podcast catch-all.
Value simplecast_parse_episode(ExtractContext& ctx, const Value& episode) {
    std::string episode_id = jstr_or_num(episode, "id").value_or("");
    std::string title = trim(jstr(episode, "title").value_or(""));
    const Value* audio = jget(episode, "audio_file");
    auto audio_url = audio ? turl(*audio, "url") : std::nullopt;
    if (!audio_url) audio_url = turl(episode, "audio_file_url");
    if (!audio_url) audio_url = turl(episode, "enclosure_url");
    const Value* season = jget(episode, "season");
    std::optional<std::string> season_id;
    if (season) {
        if (auto href = jstr(*season, "href"))
            season_id = rx_opt(
                ctx,
                {R"RE(https?://api\.simplecast\.com/seasons/([\da-f]{8}-(?:[\da-f]{4}-){3}[\da-f]{12}))RE"},
                *href, "season id");
    }
    auto webpage_url = turl(episode, "episode_url");
    std::optional<std::string> channel_url;
    if (webpage_url)
        channel_url = rx_opt(
            ctx, {R"RE((https?://[^/]+\.simplecast\.com))RE"}, *webpage_url,
            "channel url");
    Value out = Value::object({});
    out.set("id", Value(episode_id));
    out.set("display_id", str_or_null(jstr(episode, "slug")));
    out.set("title", Value(title));
    out.set("url", audio_url ? Value(clean_podcast_url(*audio_url)) : Value());
    out.set("webpage_url", str_or_null(webpage_url));
    out.set("channel_url", str_or_null(channel_url));
    std::optional<std::string> series;
    if (const Value* podcast = jget(episode, "podcast"))
        series = jstr(*podcast, "title");
    out.set("series", str_or_null(series));
    const Value* season_number = season ? jget(*season, "number") : nullptr;
    out.set("season_number",
            season_number ? ll_or_null(int_or_none(*season_number)) : Value());
    out.set("season_id", str_or_null(season_id));
    out.set("thumbnail", str_or_null(turl(episode, "image_url")));
    out.set("episode_id", Value(episode_id));
    auto set_int = [&](const char* key, const char* field) {
        const Value* f = jget(episode, field);
        out.set(key, f ? ll_or_null(int_or_none(*f)) : Value());
    };
    set_int("episode_number", "number");
    auto desc = jstr(episode, "description");
    out.set("description",
            desc ? str_or_null(strip_or_none(Value(*desc))) : Value());
    auto published = jstr(episode, "published_at");
    out.set("timestamp",
            published ? ll_or_null(parse_iso8601(*published)) : Value());
    set_int("duration", "duration");
    const Value* size = audio ? jget(*audio, "size") : nullptr;
    if (!size || !size->truthy()) size = jget(episode, "audio_file_size");
    out.set("filesize", size ? ll_or_null(int_or_none(*size)) : Value());
    return out;
}
std::optional<Value> simplecast_search(ExtractContext& ctx,
                                       const std::string& resource,
                                       const std::string& resource_id,
                                       const std::string& resource_url) {
    return ctx.json("https://api.simplecast.com/" + resource + "s/search",
                    resource_id, true, std::nullopt, {{"url", resource_url}});
}

IE_CLASS(SimplecastIE, "simplecast",
         R"RE(https?://(?:api\.simplecast\.com/episodes|player\.simplecast\.com)/(?P<id>[\da-f]{8}-(?:[\da-f]{4}-){3}[\da-f]{12}))RE")
    std::string episode_id = *match_id(url);
    auto episode = ctx.json("https://api.simplecast.com/episodes/" + episode_id,
                            episode_id);
    if (!episode) throw ExtractorError("Unable to download JSON metadata");
    return simplecast_parse_episode(ctx, *episode);
IE_END

// Upstream guards these with negative lookaheads PyRegex cannot
// express: Episode excludes the api. host prefix, Podcast excludes
// api/cdn/embed/feeds/player host prefixes and /episodes/<id> paths
// (the latter normally dispatch to Episode, registered first).
// suitable() overrides restore them; without them e.g.
// https://feeds.simplecast.com/<id> was claimed as a podcast whose
// subdomain is "feeds".
bool simplecast_host_has_prefix(const std::string& url,
                                const std::vector<std::string>& prefixes) {
    size_t begin = url.find("://");
    if (begin == std::string::npos) return false;
    begin += 3;
    for (const auto& p : prefixes)
        if (url.compare(begin, p.size(), p) == 0) return true;
    return false;
}

class SimplecastEpisodeIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "simplecast:episode"; }
    std::string valid_url() const override {
        return R"RE(https?://[^/]+\.simplecast\.com/episodes/(?P<id>[^/?&#]+))RE";
    }
    bool suitable(const std::string& url) const override {
        if (simplecast_host_has_prefix(url, {"api."})) return false;
        return InfoExtractor::suitable(url);
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    auto [named, groups] = match_valid_url(url);
    auto episode = simplecast_search(ctx, "episode", named["id"], groups[0]);
    if (!episode) throw ExtractorError("Unable to download JSON metadata");
    return simplecast_parse_episode(ctx, *episode);
IE_END

class SimplecastPodcastIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "simplecast:podcast"; }
    std::string valid_url() const override {
        return R"RE(https?://(?P<id>[^/]+)\.simplecast\.com)RE";
    }
    bool suitable(const std::string& url) const override {
        if (simplecast_host_has_prefix(
                url, {"api.", "cdn.", "embed.", "feeds.", "player."}))
            return false;
        // (?!/episodes/[^/?&#]+) after the host; the first
        // ".simplecast.com" is the one regex backtracking can use.
        size_t host_end = url.find(".simplecast.com");
        if (host_end != std::string::npos) {
            std::string rest = url.substr(host_end + 15);
            const std::string ep = "/episodes/";
            if (rest.compare(0, ep.size(), ep) == 0 &&
                rest.size() > ep.size() &&
                std::string("/?&#").find(rest[ep.size()]) ==
                    std::string::npos)
                return false;
        }
        return InfoExtractor::suitable(url);
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    std::string subdomain = *match_id(url);
    auto site = simplecast_search(ctx, "site", subdomain, url);
    if (!site) throw ExtractorError("Unable to download JSON metadata");
    const Value* podcast = jget(*site, "podcast");
    if (!podcast) throw ExtractorError("Unable to extract podcast");
    std::string podcast_id = jstr_or_num(*podcast, "id").value_or("");
    auto podcast_title = jstr(*podcast, "title");
    auto episodes = ctx.json(
        "https://api.simplecast.com/podcasts/" + podcast_id + "/episodes",
        podcast_id);
    if (!episodes) throw ExtractorError("Unable to download JSON metadata");
    Value::Array entries;
    if (const Value* collection = jget(*episodes, "collection");
        collection && collection->is_array()) {
        for (const auto& episode : collection->as_array()) {
            Value info = simplecast_parse_episode(ctx, episode);
            info.set("series", str_or_null(podcast_title));
            entries.push_back(info);
        }
    }
    return playlist_result(Value(entries), podcast_id, podcast_title);
IE_END

// ---- peekvids.py ----
// Deviation: JSON-LD merge is reduced to title/description/thumbnail
// string fields from the first ld+json block.
Value peekvids_extract(ExtractContext& ctx, const std::string& url,
                       const std::string& domain,
                       const std::string& display_id) {
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    if (webpage->find(">Rate Limit Exceeded") != std::string::npos)
        throw ExtractorError(
            "You are suspected as a bot. Wait, or pass the captcha on the "
            "site and provide cookies.");
    auto title = rx_opt(ctx, {R"RE(<h1\b[^>]*>(.+?)</h1>)RE"}, *webpage, "title");
    if (title) title = clean_html(*title);
    std::string video_id = rx_fatal(
        ctx, {R"RE(<video\b[^>]+\bdata-id\s*=\s*["']?([\w-]+))RE"}, *webpage,
        "short video ID");
    auto srcs = ctx.json("https://www." + domain + "/v-alt/" + video_id,
                         video_id);
    if (!srcs) throw ExtractorError("Unable to download JSON metadata");
    Value::Array formats;
    if (srcs->is_object()) {
        for (const auto& [k, v] : srcs->as_object()) {
            if (!v.is_string()) continue;
            auto f_url = url_or_none(v.as_string());
            if (!f_url) continue;
            auto height = rx_opt(ctx, {R"RE(^data-src(\d{3,})$)RE"}, k, "height");
            if (!height) continue;
            Value f = Value::object({});
            f.set("url", Value(*f_url));
            f.set("format_id", Value(*height));
            f.set("height", ll_or_null(int_or_none(Value(*height))));
            formats.push_back(f);
        }
        if (formats.empty()) {
            for (const auto& [k, v] : srcs->as_object()) {
                if (!v.is_string()) continue;
                Value f = Value::object({});
                f.set("url", Value(v.as_string()));
                formats.push_back(f);
            }
        }
    }
    std::optional<std::string> ld_title, ld_desc, ld_thumb;
    if (auto ld = rx_opt(
            ctx,
            {R"RE(<script[^>]+type="application/ld\+json"[^>]*>(.+?)</script>)RE"},
            *webpage, "json-ld")) {
        if (auto parsed = parse_json_ie(*ld, video_id, nullptr, false)) {
            ld_title = jstr(*parsed, "name");
            if (!ld_title) ld_title = jstr(*parsed, "title");
            ld_desc = jstr(*parsed, "description");
            ld_thumb = turl(*parsed, "thumbnailUrl");
            if (!ld_thumb) ld_thumb = turl(*parsed, "thumbnail");
        }
    }
    std::string detail =
        get_element_by_class("detail-video-block", *webpage)
            .value_or(get_element_by_class("detail-block", *webpage).value_or(""));
    std::optional<std::string> description;
    if (!detail.empty()) {
        auto d = rx_opt(ctx, {R"RE((.+?)(?:\s*<|<ul\b))RE"}, detail,
                        "description");
        if (d) description = clean_html(*d);
    }
    std::string final_title = ld_title.value_or(title.value_or(""));
    // Python: strip trailing ",- ..." suffix.
    {
        static const std::regex suffix_re(R"RE(\s*[,-][^,-]+$)RE");
        std::string stripped = std::regex_replace(final_title, suffix_re, "");
        if (!stripped.empty()) final_title = stripped;
    }
    auto cat_tags = [&](const std::string& name) {
        Value::Array out;
        auto l = rx_opt(
            ctx,
            {"<span\\b[^>]*>\\s*" + name + "\\s*:\\s*</span>(.+?)</li>"},
            detail, name);
        if (l) {
            auto cleaned = clean_html(*l).value_or("");
            std::istringstream iss(cleaned);
            std::string tok;
            while (iss >> tok) out.push_back(Value(tok));
        }
        return out;
    };
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("display_id", Value(display_id));
    out.set("age_limit", Value(18));
    out.set("formats", Value(formats));
    out.set("categories", Value(cat_tags("Categories")));
    out.set("tags", Value(cat_tags("Tags")));
    auto uploader = rx_opt(ctx, {R"RE([Uu]ploaded\s+by\s(.+?)")RE"}, *webpage,
                           "uploader");
    if (uploader) uploader = clean_html(*uploader);
    out.set("uploader", str_or_null(uploader));
    out.set("title", Value(final_title));
    out.set("description", str_or_null(description ? description : ld_desc));
    SearchOpts so; so.fatal = false;
    out.set("thumbnail",
            str_or_null(ld_thumb ? ld_thumb : og_search_thumbnail(*webpage, so)));
    return out;
}

IE_CLASS(PeekVidsIE, "PeekVids",
         R"RE(https?://(?:www\.)?(?P<domain>peekvids\.com)/(?:(?:[^/?#]+/){2}|embed/?\?(?:[^#]*&)?v=)(?P<id>[^/?&#]*))RE")
    auto [named, groups] = match_valid_url(url);
    return peekvids_extract(ctx, url, named["domain"], named["id"]);
IE_END

IE_CLASS(PlayVidsIE, "PlayVids",
         R"RE(https?://(?:www\.)?(?P<domain>playvids\.com)/(?:embed/|\w\w?/)?(?P<id>[^/?#]*))RE")
    auto [named, groups] = match_valid_url(url);
    return peekvids_extract(ctx, url, named["domain"], named["id"]);
IE_END

// ---- platzi.py ----
// Deviation: login flow not ported (fetcher has no session); page must
// already be accessible.
IE_CLASS(PlatziIE, "Platzi",
         R"RE(https?://(?:platzi\.com/clases|courses\.platzi\.com/classes)/[^/]+/(?P<id>\d+)-[^/?#&]+)RE")
    std::string lecture_id = *match_id(url);
    auto webpage = ctx.webpage(url, lecture_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto json_str = rx_opt(
        ctx,
        {R"RE(client_data\s*=\s*(\{.+?\})\s*;\s*\n)RE",
         R"RE(client_data\s*=\s*(\{.+?\})\s*;)RE"},
        *webpage, "client data");
    if (!json_str) throw RegexNotFoundError("Unable to extract client data");
    auto data = parse_json_ie(*json_str, lecture_id);
    if (!data) throw ExtractorError("Unable to parse client data");
    const Value* state = jget(*data, "initialState");
    const Value* material = state ? jget(*state, "material") : nullptr;
    if (!material) throw ExtractorError("Unable to extract material");
    const Value* desc = jget(*material, "description");
    Value::Array formats;
    if (const Value* videos = jget(*material, "videos");
        videos && videos->is_object()) {
        for (const auto& [server_id, server] : videos->as_object()) {
            if (!server.is_object()) continue;
            if (auto hls = turl(server, "hls")) {
                M3u8Opts o; o.ext = "mp4"; o.m3u8_id = "hls"; o.fatal = false;
                auto fmts = ctx.m3u8_formats(*hls, lecture_id, o);
                for (auto& f : fmts) formats.push_back(f);
            }
            if (auto dash = turl(server, "dash")) {
                ManifestOpts o; o.mpd_id = "dash"; o.fatal = false;
                auto fmts = ctx.mpd_formats(*dash, lecture_id, o);
                for (auto& f : fmts) formats.push_back(f);
            }
        }
    }
    std::optional<std::string> description;
    if (desc) {
        if (auto content = jstr(*desc, "content")) {
            try {
                description = clean_html(base64_decode_str(*content));
            } catch (...) {
                description = std::nullopt;
            }
        }
    }
    Value out = Value::object({});
    out.set("id", Value(lecture_id));
    out.set("title", str_or_null(desc ? jstr(*desc, "title") : std::nullopt));
    out.set("description", str_or_null(description));
    const Value* duration = jget(*material, "duration");
    out.set("duration",
            duration ? ll_or_null(int_or_none(*duration, 1.0 / 60))
                     : Value());
    out.set("formats", Value(formats));
    return out;
IE_END

IE_CLASS(PlatziCourseIE, "PlatziCourse",
         R"RE(https?://(?:platzi\.com/clases|courses\.platzi\.com/classes)/(?P<id>[^/?#&]+))RE")
    std::string course_name = *match_id(url);
    auto webpage = ctx.webpage(url, course_name);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto json_str = rx_opt(ctx, {R"RE(data\s*=\s*(\{.+?\})\s*;)RE"}, *webpage,
                           "data");
    if (!json_str) throw RegexNotFoundError("Unable to extract data");
    auto data = parse_json_ie(*json_str, course_name);
    if (!data) throw ExtractorError("Unable to parse data");
    const Value* props = jget(*data, "initialProps");
    if (!props) throw ExtractorError("Unable to extract initialProps");
    Value::Array entries;
    if (const Value* concepts = jget(*props, "concepts");
        concepts && concepts->is_array()) {
        int chapter_num = 0;
        for (const auto& chapter : concepts->as_array()) {
            ++chapter_num;
            if (!chapter.is_object()) continue;
            const Value* materials = jget(chapter, "materials");
            if (!materials || !materials->is_array()) continue;
            for (const auto& material : materials->as_array()) {
                if (!material.is_object()) continue;
                if (jstr(material, "material_type").value_or("") != "video")
                    continue;
                auto mat_url = jstr(material, "url");
                if (!mat_url) continue;
                auto video_url = urljoin(url, *mat_url);
                if (!video_url) continue;
                Value entry = Value::object({});
                entry.set("_type", Value("url_transparent"));
                entry.set("url", Value(*video_url));
                entry.set("title", str_or_null(jstr(material, "name")));
                entry.set("id", str_or_null(jstr_or_num(material, "id")));
                entry.set("ie_key", Value("Platzi"));
                entry.set("chapter", str_or_null(jstr(chapter, "title")));
                entry.set("chapter_number", Value(chapter_num));
                entry.set("chapter_id", str_or_null(jstr_or_num(chapter, "id")));
                entries.push_back(entry);
            }
        }
    }
    const Value* course = jget(*props, "course");
    std::string course_id =
        course ? jstr_or_num(*course, "id").value_or("None") : "None";
    return playlist_result(Value(entries), course_id,
                           course ? jstr(*course, "name") : std::nullopt);
IE_END

// ---- mave.py ----
Value mave_entry(const std::string& channel_id, const Value& channel_meta,
                 const Value& episode_meta) {
    const Value* code = jget(episode_meta, "code");
    auto episode_code = code ? int_or_none(*code) : std::nullopt;
    if (!episode_code) throw ExtractorError("Unable to extract episode code");
    std::string code_str = std::to_string(*episode_code);
    Value out = Value::object({});
    out.set("display_id", Value(channel_id + "-" + code_str));
    out.set("extractor_key", Value("mave"));
    out.set("extractor", Value("mave"));
    out.set("webpage_url",
            Value("https://" + channel_id + ".mave.digital/ep-" + code_str));
    out.set("channel_id", Value(channel_id));
    out.set("channel_url", Value("https://" + channel_id + ".mave.digital/"));
    out.set("vcodec", Value("none"));
    out.set("id", str_or_null(jstr_or_num(episode_meta, "id")));
    auto audio = jstr(episode_meta, "audio");
    out.set("url", audio ? str_or_null(urljoin(
                               "https://store.cloud.mts.ru/mave/", *audio))
                         : Value());
    out.set("title", str_or_null(jstr(episode_meta, "title")));
    auto desc = jstr(episode_meta, "description");
    out.set("description", desc ? str_or_null(clean_html(*desc)) : Value());
    auto image = jstr(episode_meta, "image");
    out.set("thumbnail", image ? str_or_null(urljoin(
                                     "https://store.cloud.mts.ru/mave/", *image))
                               : Value());
    auto set_int = [&](const char* key, const char* field) {
        const Value* f = jget(episode_meta, field);
        out.set(key, f ? ll_or_null(int_or_none(*f)) : Value());
    };
    set_int("duration", "duration");
    set_int("season_number", "season");
    set_int("episode_number", "number");
    set_int("view_count", "listenings");
    auto reaction = [&](const std::string& type) -> std::optional<long long> {
        const Value* reactions = jget(episode_meta, "reactions");
        if (!reactions || !reactions->is_array()) return std::nullopt;
        for (const auto& r : reactions->as_array()) {
            if (jstr(r, "type").value_or("") == type) {
                const Value* count = jget(r, "count");
                return count ? int_or_none(*count) : std::nullopt;
            }
        }
        return std::nullopt;
    };
    out.set("like_count", ll_or_null(reaction("like")));
    out.set("dislike_count", ll_or_null(reaction("dislike")));
    const Value* explicit_flag = jget(episode_meta, "is_explicit");
    out.set("age_limit",
            explicit_flag && explicit_flag->is_bool() && explicit_flag->as_bool()
                ? Value(18)
                : Value());
    auto published = jstr(episode_meta, "publish_date");
    out.set("timestamp",
            published ? ll_or_null(parse_iso8601(*published)) : Value());
    out.set("series_id", str_or_null(jstr_or_num(channel_meta, "id")));
    out.set("series", str_or_null(jstr(channel_meta, "title")));
    out.set("channel", str_or_null(jstr(channel_meta, "title")));
    out.set("uploader", str_or_null(jstr(channel_meta, "author")));
    return out;
}
std::optional<Value> mave_channel_meta(ExtractContext& ctx,
                                       const std::string& channel_id,
                                       const std::string& display_id) {
    auto data = ctx.json("https://api.mave.digital/v1/website/" + channel_id + "/",
                         display_id);
    if (!data) return std::nullopt;
    const Value* podcast = jget(*data, "podcast");
    if (!podcast) return std::nullopt;
    return *podcast;
}

IE_CLASS(MaveIE, "mave",
         R"RE(https?://(?P<channel_id>[\w-]+)\.mave\.digital/ep-(?P<episode_code>\d+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string channel_id = named["channel_id"];
    std::string episode_code = named["episode_code"];
    std::string display_id = channel_id + "-" + episode_code;
    auto channel_meta = mave_channel_meta(ctx, channel_id, display_id);
    if (!channel_meta) throw ExtractorError("Unable to download channel metadata");
    auto episode_meta = ctx.json("https://api.mave.digital/v1/website/" +
                                     channel_id + "/episodes/" + episode_code,
                                 display_id);
    if (!episode_meta) throw ExtractorError("Unable to download episode metadata");
    return mave_entry(channel_id, *channel_meta, *episode_meta);
IE_END

IE_CLASS(MaveChannelIE, "mave:channel",
         R"RE(https?://(?P<id>[\w-]+)\.mave\.digital/?(?:$|[?#]))RE")
    std::string channel_id = *match_id(url);
    auto channel_meta = mave_channel_meta(ctx, channel_id, channel_id);
    if (!channel_meta) throw ExtractorError("Unable to download channel metadata");
    const Value* count = jget(*channel_meta, "episodes_count");
    long long total = count ? int_or_none(*count).value_or(0) : 0;
    long long pages = (total + 49) / 50;
    Value::Array entries;
    // Deviation: InAdvancePagedList is eager here.
    for (long long page = 1; page <= pages; ++page) {
        auto page_data = ctx.json(
            "https://api.mave.digital/v1/website/" + channel_id + "/episodes",
            channel_id, true, std::nullopt,
            {{"view", "all"},
             {"page", std::to_string(page)},
             {"sort", "newest"},
             {"format", "all"}});
        if (!page_data) throw ExtractorError("Unable to download JSON metadata");
        if (const Value* episodes = jget(*page_data, "episodes");
            episodes && episodes->is_array()) {
            for (const auto& ep : episodes->as_array()) {
                if (!jstr(ep, "audio") || !jget(ep, "id")) continue;
                entries.push_back(mave_entry(channel_id, *channel_meta, ep));
            }
        }
    }
    Value out = Value::object({});
    out.set("_type", Value("playlist"));
    out.set("id", Value(channel_id));
    out.set("title", str_or_null(jstr(*channel_meta, "title")));
    out.set("description", str_or_null(jstr(*channel_meta, "description")));
    out.set("entries", Value(entries));
    return out;
IE_END

// ---- hungama.py ----
// Deviation: POST body is query-encoded (fetcher has no POST through
// ExtractContext::json).
Value hungama_api(ExtractContext& ctx, const std::string& path,
                  const std::string& content_id, bool fatal) {
    auto data = ctx.json("https://cpage.api.hungama.com/v2/page/content/" +
                             content_id + "/" + path + "/detail",
                         content_id, fatal, std::nullopt,
                         {{"device", "web"}, {"platform", "a"}, {"storeId", "1"}});
    if (!data) return Value::object({});
    const Value* inner = jget(*data, "data");
    return inner && inner->is_object() ? *inner : Value::object({});
}

IE_CLASS(HungamaIE, "Hungama",
         R"RE(https?://(?:www\.|un\.)?hungama\.com/(?:(?:video|movie|short-film)/[^/]+/|tv-show/(?:[^/]+/){2}\d+/episode/[^/]+/)(?P<id>\d+))RE")
    std::string video_id = *match_id(url);
    auto video_json = ctx.json(
        "https://www.hungama.com/index.php", video_id, true, std::nullopt,
        {{"c", "common"}, {"m", "get_video_mdn_url"}, {"content_id", video_id}},
        {{"Content-Type", "application/x-www-form-urlencoded; charset=UTF-8"},
         {"X-Requested-With", "XMLHttpRequest"}});
    if (!video_json) throw ExtractorError("Unable to download JSON metadata");
    M3u8Opts o; o.ext = "mp4"; o.m3u8_id = "hls";
    auto formats = ctx.m3u8_formats(jstr(*video_json, "stream_url").value_or(""),
                                    video_id, o);
    Value metadata = hungama_api(ctx, "movie", video_id, false);
    const Value* head = jget(metadata, "head");
    const Value* head_data = head ? jget(*head, "data") : nullptr;
    Value empty = Value::object({});
    if (!head_data) head_data = &empty;
    const Value* misc = jget(*head_data, "misc");
    Value out = Value::object({});
    out.set("title", str_or_null(jstr(*head_data, "title")));
    out.set("description",
            misc ? str_or_null(jstr(*misc, "description")) : Value());
    const Value* duration = jget(*head_data, "duration");
    out.set("duration", duration && duration->is_number() ? *duration : Value());
    auto released = jstr(*head_data, "releasedate");
    out.set("timestamp",
            released ? ll_or_null(unified_timestamp(*released)) : Value());
    const Value* playcount = misc ? jget(*misc, "playcount") : nullptr;
    out.set("view_count",
            playcount ? ll_or_null(int_or_none(*playcount)) : Value());
    out.set("thumbnail", str_or_null(turl(*head_data, "image")));
    Value::Array tags;
    if (misc) {
        if (const Value* keywords = jget(*misc, "keywords");
            keywords && keywords->is_array()) {
            for (const auto& k : keywords->as_array())
                if (k.is_string()) tags.push_back(k);
        }
    }
    out.set("tags", Value(tags));
    out.set("id", Value(video_id));
    out.set("formats", Value(Value::Array(formats.begin(), formats.end())));
    if (auto sub = jstr(*video_json, "sub_title")) {
        Value sub_entry = Value::object({});
        sub_entry.set("url", Value(*sub));
        sub_entry.set("ext", Value("vtt"));
        Value subs = Value::object({});
        subs.set("en", Value(Value::Array{sub_entry}));
        out.set("subtitles", subs);
    } else {
        out.set("subtitles", Value());
    }
    return out;
IE_END

IE_CLASS(HungamaSongIE, "HungamaSong",
         R"RE(https?://(?:www\.|un\.)?hungama\.com/song/[^/]+/(?P<id>\d+))RE")
    std::string audio_id = *match_id(url);
    auto data = ctx.json(
        "https://www.hungama.com/audio-player-data/track/" + audio_id, audio_id,
        true, std::nullopt, {{"_country", "IN"}});
    if (!data || !data->is_array() || data->as_array().empty())
        throw ExtractorError("Unable to download JSON metadata");
    const Value& track_data = data->as_array()[0];
    std::string track = jstr(track_data, "song_name").value_or("");
    auto artist = jstr(track_data, "singer_name");
    std::string media_api = jstr(track_data, "file").value_or(
        jstr(track_data, "preview_link").value_or(""));
    auto media_json = ctx.json(media_api, audio_id);
    Value::Array formats;
    if (media_json) {
        const Value* response = jget(*media_json, "response");
        if (response) {
            auto media_url = turl(*response, "media_url");
            auto media_type = jstr(*response, "type");
            if (media_url) {
                Value f = Value::object({});
                f.set("url", Value(*media_url));
                f.set("ext", str_or_null(media_type));
                f.set("vcodec", Value("none"));
                f.set("acodec", str_or_null(media_type));
                formats.push_back(f);
            }
        }
    }
    Value out = Value::object({});
    out.set("id", Value(audio_id));
    out.set("title", Value(artist ? *artist + " - " + track : track));
    auto thumb = turl(track_data, "img_src");
    if (!thumb) thumb = turl(track_data, "album_image");
    out.set("thumbnail", str_or_null(thumb));
    out.set("track", Value(track));
    out.set("artist", str_or_null(artist));
    auto album = jstr(track_data, "album_name");
    out.set("album", album && !album->empty() ? Value(*album) : Value());
    const Value* date = jget(track_data, "date");
    out.set("release_year", date ? ll_or_null(int_or_none(*date)) : Value());
    out.set("formats", Value(formats));
    return out;
IE_END

IE_CLASS(HungamaAlbumPlaylistIE, "HungamaAlbumPlaylist",
         R"RE(https?://(?:www\.|un\.)?hungama\.com/(?P<path>playlists|album)/[^/]+/(?P<id>\d+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string playlist_id = named["id"];
    std::string path = named["path"];
    if (!path.empty() && path.back() == 's') path.pop_back();
    Value data = hungama_api(ctx, path, playlist_id, true);
    Value::Array entries;
    const Value* body = jget(data, "body");
    const Value* rows = body ? jget(*body, "rows") : nullptr;
    if (rows && rows->is_array()) {
        for (const auto& row : rows->as_array()) {
            const Value* row_data = jget(row, "data");
            const Value* misc = row_data ? jget(*row_data, "misc") : nullptr;
            auto share = misc ? turl(*misc, "share") : std::nullopt;
            if (share)
                entries.push_back(
                    url_result(*share, std::string("HungamaSong")));
        }
    }
    return playlist_result(Value(entries), playlist_id);
IE_END

}  // namespace

void register_group55_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<SimplecastIE>());
    out.push_back(std::make_shared<SimplecastEpisodeIE>());
    out.push_back(std::make_shared<SimplecastPodcastIE>());
    out.push_back(std::make_shared<PeekVidsIE>());
    out.push_back(std::make_shared<PlayVidsIE>());
    out.push_back(std::make_shared<PlatziIE>());
    out.push_back(std::make_shared<PlatziCourseIE>());
    out.push_back(std::make_shared<MaveIE>());
    out.push_back(std::make_shared<MaveChannelIE>());
    out.push_back(std::make_shared<HungamaIE>());
    out.push_back(std::make_shared<HungamaSongIE>());
    out.push_back(std::make_shared<HungamaAlbumPlaylistIE>());
}

}  // namespace ytdlp
