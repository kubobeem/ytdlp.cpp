// Site extractors, group 39: GameJolt / JioSaavn / Kuwo.
// See extractors_group39.hpp for the list.
//
// Deviations from Python (also noted inline):
//  - Lazy generators / PagedLists are materialized eagerly: all pages
//    are fetched up front, so playlistend-style short-circuiting does
//    not save requests.
//  - GameJolt __post_extractor cannot hold a callable: it is null, and
//    when the getcomments param is set the comments are fetched
//    eagerly into 'comments' (what the core would produce by calling
//    the post extractor).
//  - Kuwo geo_verification_headers() is not ported (no header state).
#include "extractors_group39.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <map>
#include <optional>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "extractor_common.hpp"
#include "extractor_net.hpp"
#include "iso639_map.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

// ---- shared helpers (same shapes as group28) ----

std::optional<std::string> rx_opt(ExtractContext& ctx,
                                  const std::vector<std::string>& pats,
                                  const std::string& text, const std::string& name) {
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
std::optional<std::string> html_rx_opt(ExtractContext& ctx,
                                       const std::vector<std::string>& pats,
                                       const std::string& text,
                                       const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    auto v = html_search_regex(pats, text, name, o);
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
const Value* jget(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
Value jval_or_null(const Value* v) { return v ? *v : Value(); }
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    return str_or_none(*f);
}
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::vector<std::string> split_str(const std::string& s, const std::string& sep) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (true) {
        size_t at = s.find(sep, pos);
        out.push_back(at == std::string::npos ? s.substr(pos)
                                              : s.substr(pos, at - pos));
        if (at == std::string::npos) break;
        pos = at + sep.size();
    }
    return out;
}
std::string lower_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
// Python truthiness of an optional JSON field.
bool jtruthy(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    return f && f->truthy();
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_CLASS_NW(name, key, valid)                                 \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        bool working() const override { return false; }             \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_END } };

// ================= gamejolt.py =================

const char* kGjApiBase = "https://gamejolt.com/site-api/";

// GameJoltBaseIE._call_api: download JSON, return ['payload'].
// fatal=False in Python still subscripts the result, so a failed
// download raises TypeError there; here it returns nullopt and the
// caller treats it as empty (the evident intent of fatal=False).
std::optional<Value> gj_call_api(ExtractContext& ctx, const std::string& endpoint,
                                const std::optional<std::string>& video_id,
                                bool fatal = true,
                                const std::optional<std::string>& data = std::nullopt) {
    auto resp = download_json(ctx.fetch, std::string(kGjApiBase) + endpoint, video_id,
                              std::nullopt, fatal, data,
                              {{"Accept", "image/webp,*/*"}}, {}, nullptr, ctx.warn);
    if (!resp) {
        if (fatal) throw ExtractorError("Unable to download API JSON");
        return std::nullopt;
    }
    const Value* payload = jget(*resp, "payload");
    if (!payload) {
        if (fatal) throw ExtractorError("Unable to extract payload");
        return std::nullopt;
    }
    return *payload;
}

// GameJoltBaseIE._parse_content_as_text
std::string gj_content_text(const Value& content) {
    std::vector<std::string> joined;
    const Value* outer = jget(content, "content");
    if (outer && outer->is_array()) {
        for (const auto& outer_content : outer->as_array()) {
            if (!outer_content.is_object() ||
                jstr(outer_content, "type").value_or("") != "paragraph") {
                joined.push_back(gj_content_text(outer_content));
                continue;
            }
            std::string text;
            const Value* inner = jget(outer_content, "content");
            if (inner && inner->is_array()) {
                for (const auto& inner_content : inner->as_array()) {
                    if (!inner_content.is_object()) continue;
                    auto t = jstr(inner_content, "text");
                    if (t && !t->empty()) text += *t;
                    else if (jstr(inner_content, "type").value_or("") == "hardBreak")
                        text += "\n";
                }
            }
            joined.push_back(text);
        }
    }
    std::string out;
    for (size_t i = 0; i < joined.size(); ++i) {
        if (i) out += "\n";
        out += joined[i];
    }
    return out;
}

// _parse_json(text, id, fatal=False) or {} / fatal variant.
Value gj_parse_json_str(const std::optional<std::string>& text,
                        const std::string& video_id, bool fatal) {
    if (!text) {
        if (fatal) throw ExtractorError("Unable to parse JSON");
        return Value::object({});
    }
    auto parsed = parse_json_ie(*text, video_id, nullptr, fatal);
    if (!parsed || !parsed->truthy()) return Value::object({});
    return *parsed;
}

// GameJoltBaseIE._get_comments (eager; see header deviation note).
// Python's traverse_obj((('comments', 'childComments'), ...)) yields
// only the top-level comments (childComments is an alternative key at
// the top level, not a recursion), so replies are not yielded.
Value gj_get_comments(ExtractContext& ctx, const Value& post_num_id,
                      const std::string& post_hash_id) {
    auto sort_args = configuration_arg(ctx.params, "comment_sort", "GameJolt",
                                       std::vector<std::string>{"hot"});
    std::string sort_by = sort_args.empty() ? "hot" : sort_args[0];
    bool is_scrolled = sort_by == "new" || sort_by == "you";
    std::string num_id = str_or_none(post_num_id).value_or("");
    Value comments = Value::array({});
    long long scroll_id = -1;
    for (long long page = 1;; ++page) {
        std::string endpoint = "comments/Fireside_Post/" + num_id + "/" + sort_by +
                               "?" + (is_scrolled ? "scroll_id" : "page") + "=" +
                               std::to_string(is_scrolled ? scroll_id : page);
        auto data = gj_call_api(ctx, endpoint, post_hash_id);
        if (!data) break;
        const Value* list = jget(*data, "comments");
        if (!list || !list->is_array() || list->as_array().empty()) break;
        for (const auto& comment : list->as_array()) {
            if (!comment.is_object()) continue;
            Value c = Value::object({});
            c.set("id", jval_or_null(jget(comment, "id")));
            Value content = gj_parse_json_str(jstr(comment, "comment_content"),
                                              post_hash_id, true);
            c.set("text", Value(gj_content_text(content)));
            const Value* posted = jget(comment, "posted_on");
            c.set("timestamp",
                  posted ? ll_or_null(int_or_none(*posted, 1000)) : Value());
            c.set("like_count", jval_or_null(jget(comment, "votes")));
            const Value* user = jget(comment, "user");
            std::optional<std::string> author, author_id, author_thumb;
            if (user && user->is_object()) {
                author = jstr(*user, "display_name");
                if (!author) author = jstr(*user, "name");
                author_id = jstr(*user, "username");
                author_thumb = jstr(*user, "image_avatar");
            }
            c.set("author", str_or_null(author));
            c.set("author_id", str_or_null(author_id));
            c.set("author_thumbnail", str_or_null(author_thumb));
            const Value* parent = jget(comment, "parent_id");
            c.set("parent", (parent && parent->truthy()) ? *parent : Value());
            comments.as_array().push_back(c);
        }
        const Value& last = list->as_array().back();
        const Value* posted = jget(last, "posted_on");
        auto sid = posted ? int_or_none(*posted) : std::nullopt;
        scroll_id = sid.value_or(0);
    }
    return comments;
}

// tags: traverse_obj(lead_content,
//   ('content', ..., 'content', ..., 'marks', ..., 'attrs', 'tag'))
void gj_collect_tags(const Value& node, int stage, Value& out) {
    // stage 0: looking for content list; 1: inner content list;
    // 2: marks list; then attrs.tag
    if (stage == 3) {
        const Value* attrs = jget(node, "attrs");
        if (attrs && attrs->is_object()) {
            if (auto tag = jstr(*attrs, "tag")) out.as_array().push_back(Value(*tag));
        }
        return;
    }
    const char* key = stage == 2 ? "marks" : "content";
    const Value* list = jget(node, key);
    if (!list || !list->is_array()) return;
    for (const auto& el : list->as_array()) gj_collect_tags(el, stage + 1, out);
}

// GameJoltBaseIE._parse_post
Value gj_parse_post(ExtractContext& ctx, const Value& post_data) {
    std::string post_id = jstr_or_num(post_data, "hash").value_or("");
    Value lead_content = gj_parse_json_str(
        jstr(post_data, "lead_content").value_or("{}"), post_id, false);
    std::optional<std::string> description = jstr(post_data, "leadStr");
    if (!description || description->empty()) {
        Value parsed = gj_parse_json_str(jstr(post_data, "lead_content"), post_id, true);
        description = gj_content_text(parsed);
    }
    std::optional<std::string> full_description;
    if (jtruthy(post_data, "has_article")) {
        std::optional<std::string> article = jstr(post_data, "article_content");
        if (!article || article->empty()) {
            std::string article_id =
                jstr_or_num(post_data, "id").value_or(post_id);
            auto resp = gj_call_api(ctx, "web/posts/article/" + article_id, post_id,
                                    false);
            if (resp) article = jstr(*resp, "article");
        }
        Value parsed = gj_parse_json_str(article, post_id, false);
        full_description = gj_content_text(parsed);
    }

    const Value* user_data = jget(post_data, "user");
    Value empty_obj = Value::object({});
    const Value& user = (user_data && user_data->is_object()) ? *user_data : empty_obj;

    Value info = Value::object({});
    info.set("extractor_key", Value("GameJolt"));
    info.set("extractor", Value("GameJolt"));
    std::optional<std::string> webpage_url;
    if (const Value* u = jget(post_data, "url")) webpage_url = str_or_none(*u);
    info.set("webpage_url",
             Value(webpage_url.value_or("https://gamejolt.com/p/" + post_id)));
    info.set("id", Value(post_id));
    info.set("title", str_or_null(description));
    info.set("description",
             str_or_null(full_description && !full_description->empty()
                             ? full_description
                             : description));
    info.set("display_id", jval_or_null(jget(post_data, "slug")));
    std::optional<std::string> uploader = jstr(user, "display_name");
    if (!uploader || uploader->empty()) uploader = jstr(user, "name");
    info.set("uploader", str_or_null(uploader));
    info.set("uploader_id", jval_or_null(jget(user, "username")));
    // format_field(user, 'url', 'https://gamejolt.com%s') -> '' if absent
    info.set("uploader_url",
             Value(format_field(user, Value("url"), "https://gamejolt.com%s")));
    Value categories = Value::array({});
    const Value* communities = jget(post_data, "communities");
    if (communities && communities->is_array()) {
        for (const auto& category : communities->as_array()) {
            // try_get: malformed entries become None in Python.
            const Value* community = jget(category, "community");
            const Value* channel = jget(category, "channel");
            auto cname = community ? jstr(*community, "name") : std::nullopt;
            std::optional<std::string> ch_title;
            if (channel) {
                ch_title = jstr(*channel, "display_title");
                if (!ch_title || ch_title->empty()) ch_title = jstr(*channel, "title");
            }
            if (cname && ch_title)
                categories.as_array().push_back(Value(*cname + " - " + *ch_title));
            else
                categories.as_array().push_back(Value());
        }
    }
    info.set("categories", categories);
    Value tags = Value::array({});
    gj_collect_tags(lead_content, 0, tags);
    info.set("tags", tags);
    const Value* like = jget(post_data, "like_count");
    info.set("like_count", like ? ll_or_null(int_or_none(*like)) : Value());
    const Value* comment_count = jget(post_data, "comment_count");
    info.set("comment_count",
             comment_count ? ll_or_null(int_or_none(*comment_count, 1, 0))
                           : Value(0));
    const Value* added = jget(post_data, "added_on");
    info.set("timestamp", added ? ll_or_null(int_or_none(*added, 1000)) : Value());
    const Value* published = jget(post_data, "published_on");
    info.set("release_timestamp",
             published ? ll_or_null(int_or_none(*published, 1000)) : Value());
    info.set("__post_extractor", Value());
    const Value* getcomments = jget(ctx.params, "getcomments");
    if (getcomments && getcomments->truthy()) {
        const Value* num_id = jget(post_data, "id");
        info.set("comments", gj_get_comments(
                                 ctx, num_id ? *num_id : Value(), post_id));
    }

    // TODO in Python: handle multiple videos/embeds (first video only).
    const Value* videos = jget(post_data, "videos");
    Value empty_video = Value::object({});
    const Value* video_data = &empty_video;
    if (videos && videos->is_array()) {
        for (const auto& v : videos->as_array()) {
            if (v.is_object()) { video_data = &v; break; }
        }
    }
    Value formats = Value::array({});
    Value subtitles = Value::object({});
    Value thumbnails = Value::array({});
    const Value* media_list = jget(*video_data, "media");
    if (media_list && media_list->is_array()) {
        for (const auto& media : media_list->as_array()) {
            std::string media_url = jstr(media, "img_url").value_or("");
            std::string mimetype = jstr(media, "filetype").value_or("");
            std::string ext = determine_ext(media_url, std::nullopt).value_or("");
            std::optional<std::string> media_id = jstr(media, "type");
            if (mimetype == "application/vnd.apple.mpegurl" || ext == "m3u8") {
                M3u8Opts o;
                o.ext = std::string("mp4");
                o.m3u8_id = media_id;
                auto [hls_formats, hls_subs] =
                    ctx.m3u8_formats_and_subtitles(media_url, post_id, o);
                for (auto& f : hls_formats) formats.as_array().push_back(f);
                if (hls_subs.is_object())
                    for (const auto& [k, v] : hls_subs.as_object())
                        subtitles.set(k, v);
            } else if (mimetype == "application/dash+xml" || ext == "mpd") {
                ManifestOpts o;
                o.mpd_id = media_id;
                auto [dash_formats, dash_subs] =
                    ctx.mpd_formats_and_subtitles(media_url, post_id, o);
                for (auto& f : dash_formats) formats.as_array().push_back(f);
                if (dash_subs.is_object())
                    for (const auto& [k, v] : dash_subs.as_object())
                        subtitles.set(k, v);
            } else if (contains(mimetype, "image")) {
                Value t = Value::object({});
                t.set("id", str_or_null(media_id));
                t.set("url", Value(media_url));
                t.set("width", jval_or_null(jget(media, "width")));
                t.set("height", jval_or_null(jget(media, "height")));
                t.set("filesize", jval_or_null(jget(media, "filesize")));
                thumbnails.as_array().push_back(t);
            } else {
                Value f = Value::object({});
                f.set("format_id", str_or_null(media_id));
                f.set("url", Value(media_url));
                f.set("width", jval_or_null(jget(media, "width")));
                f.set("height", jval_or_null(jget(media, "height")));
                f.set("filesize", jval_or_null(jget(media, "filesize")));
                f.set("acodec", contains(media_url, "video-card")
                                    ? Value("none")
                                    : Value());
                formats.as_array().push_back(f);
            }
        }
    }
    if (!formats.as_array().empty()) {
        Value out = info;
        out.set("formats", formats);
        out.set("subtitles", subtitles);
        out.set("thumbnails", thumbnails);
        const Value* views = jget(*video_data, "view_count");
        out.set("view_count", views ? ll_or_null(int_or_none(*views)) : Value());
        return out;
    }

    Value gif_entries = Value::array({});
    const Value* post_media = jget(post_data, "media");
    if (post_media && post_media->is_array()) {
        for (const auto& media : post_media->as_array()) {
            std::string img_url = jstr(media, "img_url").value_or("");
            if (determine_ext(img_url, std::nullopt).value_or("") != "gif" ||
                !contains(jstr(media, "filetype").value_or(""), "gif"))
                continue;
            std::string filename = jstr(media, "filename").value_or("");
            Value entry = Value::object({});
            entry.set("id", jval_or_null(jget(media, "hash")));
            entry.set("title", Value(split_str(filename, ".")[0]));
            Value entry_formats = Value::array({});
            for (const char* url_key : {"img_url", "mediaserver_url",
                                        "mediaserver_url_mp4",
                                        "mediaserver_url_webm"}) {
                auto u = jstr(media, url_key);
                if (!u || u->empty()) continue;
                bool is_img = std::string(url_key) == "img_url";
                Value f = Value::object({});
                f.set("format_id", Value(url_key));
                f.set("url", Value(*u));
                f.set("width", is_img ? jval_or_null(jget(media, "width")) : Value());
                f.set("height",
                      is_img ? jval_or_null(jget(media, "height")) : Value());
                f.set("filesize",
                      is_img ? jval_or_null(jget(media, "filesize")) : Value());
                f.set("acodec", Value("none"));
                entry_formats.as_array().push_back(f);
            }
            entry.set("formats", entry_formats);
            gif_entries.as_array().push_back(entry);
        }
    }
    if (!gif_entries.as_array().empty()) {
        Value out = Value::object({});
        out.set("_type", Value("playlist"));
        for (const auto& [k, v] : info.as_object()) out.set(k, v);
        out.set("entries", gif_entries);
        return out;
    }

    const Value* embeds = jget(post_data, "embeds");
    if (embeds && embeds->is_array()) {
        for (const auto& embed : embeds->as_array()) {
            if (auto u = jstr(embed, "url")) return url_result(*u);
        }
    }
    return info;
}

// GameJoltPostListBaseIE._entries (eager)
Value gj_entries(ExtractContext& ctx, const std::string& endpoint,
                 const std::string& list_id,
                 const std::optional<Value>& initial_items = std::nullopt) {
    Value entries = Value::array({});
    std::optional<Value> items = initial_items;
    if (!items) {
        auto resp = gj_call_api(ctx, endpoint, list_id);
        if (resp) {
            const Value* it = jget(*resp, "items");
            if (it) items = *it;
        }
    }
    while (items && items->is_array() && !items->as_array().empty()) {
        for (const auto& item : items->as_array()) {
            const Value* model = jget(item, "action_resource_model");
            if (model) entries.as_array().push_back(gj_parse_post(ctx, *model));
        }
        const Value& last = items->as_array().back();
        const Value* scroll = jget(last, "scroll_id");
        std::string body = "{\"scrollDirection\": \"from\", \"scrollId\": " +
                           (scroll ? scroll->dump() : std::string("null")) + "}";
        auto resp = gj_call_api(ctx, endpoint, list_id, true, body);
        items = std::nullopt;
        if (resp) {
            const Value* it = jget(*resp, "items");
            if (it) items = *it;
        }
    }
    return entries;
}

IE_CLASS(GameJoltIE, "GameJolt",
         R"RE(https?://(?:www\.)?gamejolt\.com/p/(?:[\w-]*-)?(?P<id>\w{8}))RE")
    std::string post_id = match_id(url).value_or("");
    auto resp = gj_call_api(ctx, "web/posts/view/" + post_id, post_id);
    const Value* post = resp ? jget(*resp, "post") : nullptr;
    if (!post) throw ExtractorError("Unable to extract post");
    return gj_parse_post(ctx, *post);
IE_END

IE_CLASS(GameJoltUserIE, "GameJoltUser",
         R"RE(https?://(?:www\.)?gamejolt\.com/@(?P<id>[\w-]+))RE")
    std::string user_id = match_id(url).value_or("");
    auto resp = gj_call_api(ctx, "web/profile/@" + user_id, user_id);
    const Value* user_data = resp ? jget(*resp, "user") : nullptr;
    if (!user_data) throw ExtractorError("Unable to extract user");
    Value bio_json = gj_parse_json_str(
        jstr(*user_data, "bio_content").value_or("{}"), user_id, false);
    std::string bio = gj_content_text(bio_json);
    std::optional<std::string> title = jstr(*user_data, "display_name");
    if (!title || title->empty()) title = jstr(*user_data, "name");
    return playlist_result(
        gj_entries(ctx, "web/posts/fetch/user/@" + user_id + "?tab=active", user_id),
        jstr_or_num(*user_data, "id"), title, bio);
IE_END

IE_CLASS(GameJoltGameIE, "GameJoltGame",
         R"RE(https?://(?:www\.)?gamejolt\.com/games/[\w-]+/(?P<id>\d+))RE")
    std::string game_id = match_id(url).value_or("");
    auto resp = gj_call_api(ctx, "web/discover/games/" + game_id, game_id);
    const Value* game_data = resp ? jget(*resp, "game") : nullptr;
    if (!game_data) throw ExtractorError("Unable to extract game");
    Value desc_json = gj_parse_json_str(
        jstr(*game_data, "description_content").value_or("{}"), game_id, false);
    return playlist_result(
        gj_entries(ctx, "web/posts/fetch/game/" + game_id, game_id), game_id,
        jstr(*game_data, "title"), gj_content_text(desc_json));
IE_END

IE_CLASS(GameJoltGameSoundtrackIE, "GameJoltGameSoundtrack",
         R"RE(https?://(?:www\.)?gamejolt\.com/get/soundtrack(?:\?|\#!?)(?:.*?[&;])??game=(?P<id>(?:\d+)+))RE")
    std::string game_id = match_id(url).value_or("");
    auto overview = gj_call_api(ctx, "web/discover/games/overview/" + game_id,
                                game_id);
    if (!overview) throw ExtractorError("Unable to download soundtrack info");
    Value entries = Value::array({});
    const Value* songs = jget(*overview, "songs");
    if (songs && songs->is_array()) {
        for (const auto& song : songs->as_array()) {
            Value entry = Value::object({});
            entry.set("id", str_or_null(jstr_or_num(song, "id")));
            entry.set("title", str_or_null(jstr(song, "title")));
            entry.set("url", str_or_null(jstr(song, "url")));
            const Value* posted = jget(song, "posted_on");
            entry.set("release_timestamp",
                      posted ? ll_or_null(int_or_none(*posted, 1000)) : Value());
            entries.as_array().push_back(entry);
        }
    }
    std::optional<std::string> title;
    const Value* microdata = jget(*overview, "microdata");
    if (microdata) title = jstr(*microdata, "name");
    if (!title) {
        for (const char* key : {"twitter", "fb"}) {
            const Value* node = jget(*overview, key);
            if (node && (title = jstr(*node, "title"))) break;
        }
    }
    return playlist_result(entries, game_id, title);
IE_END

IE_CLASS(GameJoltCommunityIE, "GameJoltCommunity",
         R"RE(https?://(?:www\.)?gamejolt\.com/c/(?P<id>(?P<community>[\w-]+)(?:/(?P<channel>[\w-]+))?)(?:(?:\?|\#!?)(?:.*?[&;])??sort=(?P<sort>\w+))?)RE")
    auto m = match_valid_url(url);
    std::string display_id = m.first.at("id");
    std::string community_id = m.first.at("community");
    std::string channel_id = m.first.count("channel") ? m.first.at("channel")
                                                       : "featured";
    std::string sort_by = m.first.count("sort") ? m.first.at("sort") : "new";
    auto resp = gj_call_api(ctx, "web/communities/view/" + community_id, display_id);
    const Value* community_data = resp ? jget(*resp, "community") : nullptr;
    if (!community_data) throw ExtractorError("Unable to extract community");
    auto channel_resp = gj_call_api(
        ctx, "web/communities/view-channel/" + community_id + "/" + channel_id,
        display_id, false);
    Value empty_obj = Value::object({});
    const Value* channel_data =
        channel_resp ? jget(*channel_resp, "channel") : nullptr;
    if (!channel_data || !channel_data->is_object()) channel_data = &empty_obj;
    std::string title = jstr(*community_data, "name").value_or(community_id) +
                        " - " +
                        jstr(*channel_data, "display_title").value_or(channel_id);
    Value desc_json = gj_parse_json_str(
        jstr(*community_data, "description_content").value_or("{}"), display_id,
        false);
    return playlist_result(
        gj_entries(ctx,
                   "web/posts/fetch/community/" + community_id +
                       "?channels[]=" + sort_by + "&channels[]=" + channel_id,
                   display_id),
        community_id + "/" + channel_id, title, gj_content_text(desc_json));
IE_END

IE_CLASS(GameJoltSearchIE, "GameJoltSearch",
         R"RE(https?://(?:www\.)?gamejolt\.com/search(?:/(?P<filter>communities|users|games))?(?:\?|\#!?)(?:.*?[&;])??q=(?P<id>(?:[^&#]+)+))RE")
    auto m = match_valid_url(url);
    std::string query = m.first.at("id");
    std::string display_query = url_unquote(query);
    if (!m.first.count("filter")) {
        auto initial = gj_call_api(ctx, "web/search?q=" + query, display_query);
        const Value* posts = initial ? jget(*initial, "posts") : nullptr;
        return playlist_result(
            gj_entries(ctx, "web/posts/fetch/search/" + query, display_query,
                       posts ? std::optional<Value>(*posts) : std::nullopt),
            display_query, display_query);
    }
    std::string filter_mode = m.first.at("filter");
    auto initial = gj_call_api(ctx, "web/search/" + filter_mode + "?q=" + query,
                               display_query);
    if (!initial) throw ExtractorError("Unable to download search list");
    const Value* count = jget(*initial, "count");
    if (!count) count = jget(*initial, filter_mode + "Count");
    auto entries_num = count ? int_or_none(*count) : std::nullopt;
    Value entries = Value::array({});
    if (entries_num && *entries_num) {
        const Value* per_page = jget(*initial, "perPage");
        auto per = per_page ? int_or_none(*per_page) : std::nullopt;
        long long pages = per && *per
                              ? static_cast<long long>(std::ceil(
                                    static_cast<double>(*entries_num) / *per))
                              : 0;
        for (long long page = 1; page <= pages; ++page) {
            auto results = gj_call_api(
                ctx,
                "web/search/" + filter_mode + "?q=" + query +
                    "&page=" + std::to_string(page),
                display_query);
            const Value* list = results ? jget(*results, filter_mode) : nullptr;
            if (!list || !list->is_array()) continue;
            for (const auto& result : list->as_array()) {
                std::string entry_url;
                if (filter_mode == "users")
                    entry_url = "https://gamejolt.com/@" +
                                jstr_or_num(result, "username").value_or("");
                else if (filter_mode == "communities")
                    entry_url = "https://gamejolt.com/c/" +
                                jstr_or_num(result, "path").value_or("");
                else
                    entry_url = "https://gamejolt.com/games/" +
                                jstr_or_num(result, "slug").value_or("") + "/" +
                                jstr_or_num(result, "id").value_or("");
                entries.as_array().push_back(url_result(entry_url));
            }
        }
    }
    return playlist_result(entries, display_query, display_query);
IE_END

// ================= jiosaavn.py =================

const char* kJsApiUrl = "https://www.jiosaavn.com/api.php";

// JioSaavnBaseIE.requested_bitrates. Python raises ValueError for an
// invalid bitrate; here ExtractorError with the same message.
std::vector<std::string> js_requested_bitrates(ExtractContext& ctx) {
    auto requested = configuration_arg(ctx.params, "bitrate", "JioSaavn",
                                       std::vector<std::string>{"128", "320"});
    static const std::set<std::string> kValid = {"16", "32", "64", "128", "320"};
    std::vector<std::string> invalid;
    for (const auto& b : requested)
        if (!kValid.count(b)) invalid.push_back(b);
    if (!invalid.empty()) {
        std::string msg = "Invalid bitrate(s): ";
        for (size_t i = 0; i < invalid.size(); ++i) {
            if (i) msg += ", ";
            msg += invalid[i];
        }
        msg += ". Valid bitrates are: 16, 32, 64, 128, 320";
        throw ExtractorError(msg);
    }
    return requested;
}

// JioSaavnBaseIE._extract_formats
Value js_extract_formats(ExtractContext& ctx, const Value& item_data_in) {
    Value item_data = item_data_in;
    const Value* more_info = jget(item_data, "more_info");
    if (more_info) {
        if (auto enc = jstr(*more_info, "encrypted_media_url")) {
            if (!jget(item_data, "encrypted_media_url"))
                item_data.set("encrypted_media_url", Value(*enc));
        }
    }
    std::string item_id = jstr_or_num(item_data, "id").value_or("");
    std::string encrypted = jstr(item_data, "encrypted_media_url").value_or("");
    Value formats = Value::array({});
    for (const auto& bitrate : js_requested_bitrates(ctx)) {
        auto post = urlencode_postdata({
            {"__call", {"song.generateAuthToken"}},
            {"_format", {"json"}},
            {"bitrate", {bitrate}},
            {"url", {encrypted}},
        });
        std::string body(post.begin(), post.end());
        auto media_data = download_json(ctx.fetch, kJsApiUrl, item_id, std::nullopt,
                                        false, body, {}, {}, nullptr, ctx.warn);
        std::optional<std::string> auth_url;
        if (media_data) {
            if (auto u = jstr(*media_data, "auth_url")) auth_url = url_or_none(*u);
        }
        if (!auth_url) {
            if (ctx.warn)
                ctx.warn("Unable to extract format info for " + bitrate);
            continue;
        }
        std::optional<std::string> ext = jstr(*media_data, "type");
        Value f = Value::object({});
        f.set("url", Value(*auth_url));
        f.set("ext", ext && *ext == "mp4" ? Value("m4a") : str_or_null(ext));
        f.set("format_id", Value(bitrate));
        f.set("abr", Value(std::stoi(bitrate)));
        f.set("vcodec", Value("none"));
        formats.as_array().push_back(f);
    }
    return formats;
}

// JioSaavnBaseIE._call_api
Value js_call_api(ExtractContext& ctx, const std::string& type,
                  const std::string& token,
                  const std::map<std::string, std::string>& params = {}) {
    std::map<std::string, std::string> query = {
        {"__call", "webapi.get"}, {"_format", "json"}, {"_marker", "0"},
        {"ctx", "web6dot0"},      {"token", token},    {"type", type},
    };
    for (const auto& [k, v] : params) query[k] = v;
    auto resp = ctx.json(kJsApiUrl, token, true, std::nullopt, query);
    if (!resp) throw ExtractorError("Unable to download API JSON");
    return *resp;
}

// traverse ((None, 'more_info'), key, ..., any): top level first,
// then more_info.
const Value* js_any(const Value& data, const std::string& key) {
    if (const Value* v = jget(data, key)) return v;
    const Value* more_info = jget(data, "more_info");
    return more_info ? jget(*more_info, key) : nullptr;
}
std::optional<std::string> js_any_str(const Value& data, const std::string& key) {
    // traverse {str} converts numbers to strings.
    const Value* v = js_any(data, key);
    if (v) return str_or_none(*v);
    return std::nullopt;
}
std::optional<std::string> js_clean(const std::optional<std::string>& s) {
    if (!s) return std::nullopt;
    return clean_html(*s);
}

// JioSaavnBaseIE._extract_song (traverse_obj dict spec: None values
// are dropped, except 'artists' which is assigned afterwards and may
// be null).
Value js_extract_song(const Value& song_data,
                      const std::optional<std::string>& url = std::nullopt) {
    Value info = Value::object({});
    if (auto id = jstr(song_data, "id")) info.set("id", Value(*id));
    std::optional<std::string> title = js_clean(jstr(song_data, "song"));
    if (!title) title = js_clean(jstr(song_data, "title"));
    if (title) info.set("title", Value(*title));
    if (auto album = js_clean(js_any_str(song_data, "album")))
        info.set("album", Value(*album));
    if (const Value* d = js_any(song_data, "duration")) {
        if (auto n = int_or_none(*d)) info.set("duration", ll_or_null(n));
    }
    if (auto channel = js_any_str(song_data, "label"))
        info.set("channel", Value(*channel));
    if (auto channel_id = js_any_str(song_data, "label_id"))
        info.set("channel_id", Value(*channel_id));
    if (auto label_url = js_any_str(song_data, "label_url")) {
        if (auto joined = urljoin("https://www.jiosaavn.com/", *label_url))
            info.set("channel_url", Value(*joined));
    }
    if (auto release = js_any_str(song_data, "release_date")) {
        if (auto d = unified_strdate(*release)) info.set("release_date", Value(*d));
    }
    if (const Value* year = jget(song_data, "year")) {
        if (auto n = int_or_none(*year)) info.set("release_year", ll_or_null(n));
    }
    if (auto image = jstr(song_data, "image")) {
        if (auto thumb = url_or_none(*image)) {
            // re.sub(r'-\d+x\d+\.', '-500x500.', thumb)
            std::string t = *thumb;
            for (size_t i = 0; i < t.size(); ++i) {
                if (t[i] != '-') continue;
                size_t j = i + 1;
                while (j < t.size() && std::isdigit(static_cast<unsigned char>(t[j])))
                    ++j;
                if (j == i + 1 || j >= t.size() || t[j] != 'x') continue;
                size_t k = j + 1;
                while (k < t.size() && std::isdigit(static_cast<unsigned char>(t[k])))
                    ++k;
                if (k == j + 1 || k >= t.size() || t[k] != '.') continue;
                t = t.substr(0, i) + "-500x500." + t.substr(k + 1);
                break;
            }
            info.set("thumbnail", Value(t));
        }
    }
    if (const Value* plays = jget(song_data, "play_count")) {
        if (auto n = int_or_none(*plays)) info.set("view_count", ll_or_null(n));
    }
    if (auto language = jstr(song_data, "language")) {
        std::string code = iso639_short2long(lower_str(*language));
        info.set("language", Value(code.empty() ? "und" : code));
    }
    std::optional<std::string> webpage_url;
    if (auto perma = jstr(song_data, "perma_url")) webpage_url = url_or_none(*perma);
    if (webpage_url) info.set("webpage_url", Value(*webpage_url));

    std::vector<std::string> artists;
    const Value* more_info = jget(song_data, "more_info");
    const Value* artist_map = more_info ? jget(*more_info, "artistMap") : nullptr;
    const Value* primary =
        artist_map ? jget(*artist_map, "primary_artists") : nullptr;
    if (primary && primary->is_array()) {
        for (const auto& artist : primary->as_array()) {
            if (auto name = jstr(artist, "name")) artists.push_back(*name);
        }
    }
    std::optional<std::string> display_url = webpage_url ? webpage_url : url;
    if (display_url) {
        std::string display_id = url_basename(*display_url);
        info.set("display_id", Value(display_id));
        info.set("_old_archive_ids",
                 Value::array({Value("jiosaavnsong " + display_id)}));
    }
    if (auto primary_artists = jstr(song_data, "primary_artists")) {
        if (!primary_artists->empty())
            for (const auto& a : split_str(*primary_artists, ", "))
                artists.push_back(a);
    }
    if (auto featured = jstr(song_data, "featured_artists")) {
        if (!featured->empty())
            for (const auto& a : split_str(*featured, ", ")) artists.push_back(a);
    }
    std::vector<std::string> unique_artists = ordered_set(artists);
    if (unique_artists.empty()) {
        info.set("artists", Value());
    } else {
        Value arr = Value::array({});
        for (const auto& a : unique_artists) arr.as_array().push_back(Value(a));
        info.set("artists", arr);
    }
    return info;
}

// JioSaavnBaseIE._extract_episode
Value js_extract_episode(const Value& episode_data,
                         const std::optional<std::string>& url = std::nullopt) {
    Value info = js_extract_song(episode_data, url);
    info.erase("_old_archive_ids");
    const Value* more_info = jget(episode_data, "more_info");
    if (more_info && more_info->is_object()) {
        if (auto s = jstr_or_num(*more_info, "description"))
            info.set("description", Value(*s));
        if (auto s = jstr(*more_info, "release_time")) {
            if (auto ts = unified_timestamp(*s)) info.set("timestamp", ll_or_null(ts));
        }
        if (auto s = jstr_or_num(*more_info, "show_title")) info.set("series", Value(*s));
        if (auto s = jstr_or_num(*more_info, "show_id")) info.set("series_id", Value(*s));
        if (auto s = jstr_or_num(*more_info, "season_title"))
            info.set("season", Value(*s));
        if (const Value* v = jget(*more_info, "season_no")) {
            if (auto n = int_or_none(*v)) info.set("season_number", ll_or_null(n));
        }
        if (auto s = jstr_or_num(*more_info, "season_id"))
            info.set("season_id", Value(*s));
        if (const Value* v = jget(*more_info, "episode_number")) {
            if (auto n = int_or_none(*v)) info.set("episode_number", ll_or_null(n));
        }
    }
    if (auto starring = jstr(episode_data, "starring")) {
        if (!starring->empty()) {
            Value cast = Value::array({});
            for (const auto& c : split_str(*starring, ", "))
                cast.as_array().push_back(Value(c));
            info.set("cast", cast);
        }
    }
    return info;
}

// JioSaavnBaseIE._extract_jiosaavn_result
Value js_extract_result(ExtractContext& ctx, InfoExtractor& ie,
                        const std::string& url, const std::string& endpoint,
                        const std::string& response_key, bool episode) {
    auto [clean_url, smuggled] = unsmuggle_url(url, std::nullopt);
    Value data = Value::object({});
    Value result = Value::object({});
    std::optional<std::string> smuggled_id, smuggled_enc;
    if (smuggled && smuggled->is_object()) {
        smuggled_id = jstr(*smuggled, "id");
        smuggled_enc = jstr(*smuggled, "encrypted_media_url");
    }
    if (smuggled_id && smuggled_enc) {
        data.set("id", Value(*smuggled_id));
        data.set("encrypted_media_url", Value(*smuggled_enc));
        result.set("id", Value(*smuggled_id));
    } else {
        std::string token = ie.match_id(clean_url).value_or("");
        Value resp = js_call_api(ctx, endpoint, token);
        const Value* list = jget(resp, response_key);
        if (!list || !list->is_array() || list->as_array().empty())
            throw ExtractorError("Unable to extract " + response_key);
        data = list->as_array()[0];
        result = episode ? js_extract_episode(data, clean_url)
                         : js_extract_song(data, clean_url);
    }
    result.set("formats", js_extract_formats(ctx, data));
    return result;
}

// JioSaavnBaseIE._yield_items (eager). Items without a truthy id and
// perma_url are skipped.
Value js_yield_items(const Value& playlist_data,
                     const std::optional<std::string>& key,
                     const std::string& entry_ie_key, bool episode) {
    Value entries = Value::array({});
    std::vector<Value> items;
    if (key) {
        const Value* list = jget(playlist_data, *key);
        if (list && list->is_array())
            for (const auto& item : list->as_array()) items.push_back(item);
    } else if (playlist_data.is_array()) {
        for (const auto& item : playlist_data.as_array()) items.push_back(item);
    }
    for (const auto& item_data : items) {
        if (!item_data.is_object()) continue;
        const Value* id = jget(item_data, "id");
        const Value* perma = jget(item_data, "perma_url");
        if (!id || !id->truthy() || !perma || !perma->truthy()) continue;
        Value info = episode ? js_extract_episode(item_data)
                             : js_extract_song(item_data);
        std::optional<std::string> webpage_url = jstr(info, "webpage_url");
        if (!webpage_url) continue;
        Value smuggled = Value::object({});
        if (auto sid = jstr(item_data, "id")) smuggled.set("id", Value(*sid));
        std::optional<std::string> enc = jstr(item_data, "encrypted_media_url");
        if (!enc) {
            const Value* more_info = jget(item_data, "more_info");
            if (more_info) enc = jstr(*more_info, "encrypted_media_url");
        }
        if (enc) smuggled.set("encrypted_media_url", Value(*enc));
        entries.as_array().push_back(url_result(smuggle_url(*webpage_url, smuggled),
                                                entry_ie_key, std::nullopt,
                                                std::nullopt, true, info));
    }
    return entries;
}
void js_append_entries(Value& dst, const Value& src) {
    for (const auto& e : src.as_array()) dst.as_array().push_back(e);
}

IE_CLASS(JioSaavnSongIE, "JioSaavnSong",
         R"RE(https?://(?:www\.)?(?:jio)?saavn\.com(?:/song/[^/?#]+/|/s/song/(?:[^/?#]+/){3})(?P<id>[^/?#]+))RE")
    return js_extract_result(ctx, *this, url, "song", "songs", false);
IE_END

IE_CLASS(JioSaavnShowIE, "JioSaavnShow",
         R"RE(https?://(?:www\.)?(?:jio)?saavn\.com/shows/[^/?#]+/(?P<id>[^/?#]{11,})/?(?:$|[?#]))RE")
    return js_extract_result(ctx, *this, url, "episode", "episodes", true);
IE_END

IE_CLASS(JioSaavnAlbumIE, "JioSaavnAlbum",
         R"RE(https?://(?:www\.)?(?:jio)?saavn\.com/album/[^/?#]+/(?P<id>[^/?#]+))RE")
    std::string display_id = match_id(url).value_or("");
    Value album_data = js_call_api(ctx, "album", display_id);
    return playlist_result(
        js_yield_items(album_data, std::string("songs"), "JioSaavnSong", false),
        display_id, jstr_or_num(album_data, "title"));
IE_END

IE_CLASS(JioSaavnPlaylistIE, "JioSaavnPlaylist",
         R"RE(https?://(?:www\.)?(?:jio)?saavn\.com/(?:s/playlist/(?:[^/?#]+/){2}|featured/[^/?#]+/)(?P<id>[^/?#]+))RE")
    std::string display_id = match_id(url).value_or("");
    auto fetch_page = [&](long long page) {
        return js_call_api(ctx, "playlist", display_id,
                           {{"p", std::to_string(page)}, {"n", "50"}});
    };
    Value first_page = fetch_page(1);
    const Value* list_count = jget(first_page, "list_count");
    long long total = list_count ? int_or_none(*list_count).value_or(0) : 0;
    long long total_pages =
        static_cast<long long>(std::ceil(static_cast<double>(total) / 50));
    Value entries = Value::array({});
    for (long long page = 0; page < total_pages; ++page) {
        Value page_data = page == 0 ? first_page : fetch_page(page + 1);
        js_append_entries(
            entries,
            js_yield_items(page_data, std::string("songs"), "JioSaavnSong", false));
    }
    return playlist_result(entries, display_id, jstr_or_num(first_page, "listname"));
IE_END

IE_CLASS(JioSaavnShowPlaylistIE, "JioSaavnShowPlaylist",
         R"RE(https?://(?:www\.)?(?:jio)?saavn\.com/shows/(?P<show>[^#/?]+)/(?P<season>\d+)/[^/?#]+)RE")
    auto m = match_valid_url(url);
    std::string show_slug = m.first.at("show");
    std::string season_id = m.first.at("season");
    std::string playlist_id = show_slug + "-" + season_id;
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value initial = search_json(R"RE(window\.__INITIAL_DATA__\s*=)RE", *webpage,
                                "initial data", playlist_id, "",
                                R"RE({(?s:.+)})RE", true, std::nullopt,
                                [](const std::string& s) { return js_to_json(s); },
                                ctx.warn);
    const Value* show_info = jget(initial, "showView");
    if (!show_info) throw ExtractorError("Unable to extract show info");
    std::string show_id = jstr_or_num(*show_info, "current_id").value_or("");
    Value entries = Value::array({});
    // OnDemandPagedList(page_size=10): stop after a non-full page.
    for (long long page = 1;; ++page) {
        Value page_data = js_call_api(ctx, "show", show_id,
                                      {{"p", std::to_string(page)},
                                       {"__call", "show.getAllEpisodes"},
                                       {"show_id", show_id},
                                       {"season_number", season_id},
                                       {"api_version", "4"},
                                       {"sort_order", "desc"}});
        Value page_entries =
            js_yield_items(page_data, std::nullopt, "JioSaavnShow", true);
        size_t count = page_entries.as_array().size();
        js_append_entries(entries, page_entries);
        if (count < 10) break;
    }
    std::optional<std::string> title;
    const Value* show = jget(*show_info, "show");
    const Value* show_title = show ? jget(*show, "title") : nullptr;
    if (show_title) title = jstr_or_num(*show_title, "text");
    return playlist_result(entries, playlist_id, title);
IE_END

IE_CLASS(JioSaavnArtistIE, "JioSaavnArtist",
         R"RE(https?://(?:www\.)?(?:jio)?saavn\.com/artist/[^/?#]+/(?P<id>[^/?#]+))RE")
    std::string artist_id = match_id(url).value_or("");
    auto fetch_page = [&](long long page) {
        return js_call_api(ctx, "artist", artist_id,
                           {{"p", std::to_string(page)},
                            {"n_song", "50"},
                            {"n_album", "50"},
                            {"sub_type", ""},
                            {"includeMetaTags", ""},
                            {"api_version", "4"},
                            {"category", "alphabetical"},
                            {"sort_order", "asc"}});
    };
    Value first_page = fetch_page(0);
    Value entries = Value::array({});
    for (long long page = 0;; ++page) {
        Value page_data = page == 0 ? first_page : fetch_page(page);
        const Value* top_songs = jget(page_data, "topSongs");
        bool any = false;
        if (top_songs && top_songs->is_array())
            for (const auto& s : top_songs->as_array())
                if (s.is_object()) any = true;
        if (!any) break;
        js_append_entries(entries, js_yield_items(page_data,
                                                  std::string("topSongs"),
                                                  "JioSaavnSong", false));
    }
    return playlist_result(entries, artist_id, jstr_or_num(first_page, "name"));
IE_END

// ================= kuwo.py (all _WORKING = False) =================

struct KuwoFormat {
    const char* format;
    const char* ext;
    const char* br;  // nullptr = absent
    std::optional<int> abr;
    int preference;
};
const std::vector<KuwoFormat>& kuwo_formats(bool mv) {
    static const std::vector<KuwoFormat> kBase = {
        {"ape", "ape", nullptr, std::nullopt, 100},
        {"mp3-320", "mp3", "320kmp3", 320, 80},
        {"mp3-192", "mp3", "192kmp3", 192, 70},
        {"mp3-128", "mp3", "128kmp3", 128, 60},
        {"wma", "wma", nullptr, std::nullopt, 20},
        {"aac", "aac", nullptr, 48, 10},
    };
    static const std::vector<KuwoFormat> kMv = [] {
        std::vector<KuwoFormat> v = kBase;
        v.push_back({"mkv", "mkv", nullptr, std::nullopt, 250});
        v.push_back({"mp4", "mp4", nullptr, std::nullopt, 200});
        return v;
    }();
    return mv ? kMv : kBase;
}

// KuwoBaseIE._get_formats. Deviation: geo_verification_headers() is
// not ported, so no X-Forwarded-For is sent.
Value kuwo_get_formats(ExtractContext& ctx, const std::string& song_id, bool mv,
                       bool tolerate_ip_deny = false) {
    Value formats = Value::array({});
    for (const auto& file_format : kuwo_formats(mv)) {
        std::map<std::string, std::string> query = {
            {"format", file_format.ext},
            {"br", file_format.br ? file_format.br : ""},
            {"rid", "MUSIC_" + song_id},
            {"type", "convert_url"},
            {"response", "url"},
        };
        auto song_url = download_webpage(ctx.fetch, "http://antiserver.kuwo.cn/anti.s",
                                         song_id, std::nullopt, true, std::nullopt,
                                         {}, query);
        if (!song_url) throw ExtractorError("Unable to download format url");
        if (*song_url == "IPDeny" && !tolerate_ip_deny)
            throw ExtractorError("This song is blocked in this region", true);
        if (starts_with(*song_url, "http://") ||
            starts_with(*song_url, "https://")) {
            Value f = Value::object({});
            f.set("url", Value(*song_url));
            f.set("format_id", Value(file_format.format));
            f.set("format", Value(file_format.format));
            f.set("quality", Value(file_format.preference));
            f.set("abr", file_format.abr ? Value(*file_format.abr) : Value());
            formats.as_array().push_back(f);
        }
    }
    return formats;
}

IE_CLASS_NW(KuwoIE, "Kuwo",
            R"RE(https?://(?:www\.)?kuwo\.cn/yinyue/(?P<id>\d+))RE")
    std::string song_id = match_id(url).value_or("");
    auto res = request_webpage(ctx.fetch, url, song_id);
    if (!res) throw ExtractorError("Unable to get song detail info");
    const std::string& webpage = res->content;
    if (!contains(res->final_url, song_id) ||
        contains(webpage,
                 "对不起，该歌曲由于版权问题已被下线，将返回网站首页"))
        throw ExtractorError(
            "this song has been offline because of copyright issues", true);
    std::string song_name = rx_fatal(
        ctx, {R"RE(<p[^>]+id="lrcName">([^<]+)</p>)RE"}, webpage, "song name");
    std::optional<std::string> singer_name;
    if (auto singer = html_rx_opt(
            ctx,
            {R"RE(<a[^>]+href="http://www\.kuwo\.cn/artist/content\?name=([^"]+)">)RE"},
            webpage, "singer name"))
        singer_name = remove_start(*singer, "歌手");
    std::optional<std::string> lrc_content;
    if (auto el = get_element_by_id("lrcContent", webpage))
        lrc_content = clean_html(*el);
    if (lrc_content && *lrc_content == "暂无") lrc_content = std::nullopt;

    Value formats = kuwo_get_formats(ctx, song_id, false);

    std::optional<std::string> publish_time;
    auto album_id = rx_opt(
        ctx, {R"RE(<a[^>]+href="http://www\.kuwo\.cn/album/(\d+)/")RE"}, webpage,
        "album id");
    if (album_id) {
        auto album_page = ctx.webpage("http://www.kuwo.cn/album/" + *album_id + "/",
                                      song_id);
        if (!album_page) throw ExtractorError("Unable to get album detail info");
        if (auto t = rx_opt(ctx,
                            {R"RE(发行时间：(\d{4}-\d{2}-\d{2}))RE"}, *album_page,
                            "publish time")) {
            std::string cleaned;
            for (char c : *t)
                if (c != '-') cleaned += c;
            publish_time = cleaned;
        }
    }
    Value out = Value::object({});
    out.set("id", Value(song_id));
    out.set("title", Value(song_name));
    out.set("creator", str_or_null(singer_name));
    out.set("upload_date", str_or_null(publish_time));
    out.set("description", str_or_null(lrc_content));
    out.set("formats", formats);
    return out;
IE_END

IE_CLASS_NW(KuwoAlbumIE, "KuwoAlbum",
            R"RE(https?://(?:www\.)?kuwo\.cn/album/(?P<id>\d+?)/)RE")
    std::string album_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, album_id);
    if (!webpage) throw ExtractorError("Unable to get album info");
    std::string album_name = rx_fatal(
        ctx, {R"RE(<div[^>]+class="comm"[^<]+<h1[^>]+title="([^"]+)")RE"}, *webpage,
        "album name");
    std::optional<std::string> album_intro;
    if (auto el = get_element_by_id("intro", *webpage)) {
        if (auto cleaned = clean_html(*el))
            album_intro = remove_start(*cleaned, album_name + "简介：");
    }
    Value entries = Value::array({});
    for (const auto& match : findall_regex(
             R"RE(<p[^>]+class="listen"><a[^>]+href="(http://www\.kuwo\.cn/yinyue/\d+/)")RE",
             *webpage)) {
        if (match.size() > 1)
            entries.as_array().push_back(
                url_result(match[1], std::string("Kuwo")));
    }
    return playlist_result(entries, album_id, album_name, album_intro);
IE_END

IE_CLASS_NW(KuwoChartIE, "KuwoChart",
            R"RE(https?://yinyue\.kuwo\.cn/billboard_(?P<id>[^.]+).htm)RE")
    std::string chart_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, chart_id);
    if (!webpage) throw ExtractorError("Unable to get chart info");
    Value entries = Value::array({});
    for (const auto& match : findall_regex(
             R"RE(<a[^>]+href="(http://www\.kuwo\.cn/yinyue/\d+))RE", *webpage)) {
        if (match.size() > 1)
            entries.as_array().push_back(
                url_result(match[1], std::string("Kuwo")));
    }
    return playlist_result(entries, chart_id);
IE_END

IE_CLASS_NW(KuwoSingerIE, "KuwoSinger",
            R"RE(https?://(?:www\.)?kuwo\.cn/mingxing/(?P<id>[^/]+))RE")
    std::string singer_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, singer_id);
    if (!webpage) throw ExtractorError("Unable to get singer info");
    std::string singer_name =
        rx_fatal(ctx, {R"RE(<h1>([^<]+)</h1>)RE"}, *webpage, "singer name");
    std::string artist_id =
        rx_fatal(ctx, {R"RE(data-artistid="(\d+)")RE"}, *webpage, "artist id");
    long long page_count = std::stoll(
        rx_fatal(ctx, {R"RE(data-page="(\d+)")RE"}, *webpage, "page count"));
    Value entries = Value::array({});
    for (long long page_num = 0; page_num < page_count; ++page_num) {
        auto page = download_webpage(
            ctx.fetch, "http://www.kuwo.cn/artist/contentMusicsAjax", singer_id,
            std::nullopt, true, std::nullopt, {},
            {{"artistId", artist_id},
             {"pn", std::to_string(page_num)},
             {"rn", "15"}});
        if (!page) throw ExtractorError("Unable to get song list page");
        for (const auto& match : findall_regex(
                 R"RE(<div[^>]+class="name"><a[^>]+href="(/yinyue/\d+))RE",
                 *page)) {
            if (match.size() > 1) {
                auto joined = urljoin(url, match[1]);
                entries.as_array().push_back(
                    url_result(joined.value_or(match[1]), std::string("Kuwo")));
            }
        }
    }
    return playlist_result(entries, singer_id, singer_name);
IE_END

IE_CLASS_NW(KuwoCategoryIE, "KuwoCategory",
            R"RE(https?://yinyue\.kuwo\.cn/yy/cinfo_(?P<id>\d+?).htm)RE")
    std::string category_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, category_id);
    if (!webpage) throw ExtractorError("Unable to get category info");
    std::string category_name = rx_fatal(
        ctx, {R"RE(<h1[^>]+title="([^<>]+?)">[^<>]+?</h1>)RE"}, *webpage,
        "category name");
    std::optional<std::string> category_desc;
    if (auto el = get_element_by_id("intro", *webpage)) {
        std::string trimmed = *el;
        size_t a = trimmed.find_first_not_of(" \t\r\n");
        size_t b = trimmed.find_last_not_of(" \t\r\n");
        trimmed = a == std::string::npos ? "" : trimmed.substr(a, b - a + 1);
        category_desc = remove_start(trimmed, category_name + "简介：");
        if (*category_desc == "暂无") category_desc = std::nullopt;
    }
    std::string jsonm_text = rx_fatal(
        ctx, {R"RE(var\s+jsonm\s*=\s*([^;]+);)RE"}, *webpage, "category songs");
    auto jsonm = parse_json_ie(jsonm_text, category_id, nullptr, true);
    Value entries = Value::array({});
    const Value* musiclist = jsonm ? jget(*jsonm, "musiclist") : nullptr;
    if (musiclist && musiclist->is_array()) {
        for (const auto& song : musiclist->as_array()) {
            entries.as_array().push_back(url_result(
                "http://www.kuwo.cn/yinyue/" +
                    jstr_or_num(song, "musicrid").value_or("") + "/",
                std::string("Kuwo")));
        }
    }
    return playlist_result(entries, category_id, category_name, category_desc);
IE_END

IE_CLASS_NW(KuwoMvIE, "KuwoMv",
            R"RE(https?://(?:www\.)?kuwo\.cn/mv/(?P<id>\d+?)/)RE")
    std::string song_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, song_id);
    if (!webpage) throw ExtractorError("Unable to get mv detail info");
    auto groups = search_regex_groups(
        {R"RE(<h1[^>]+title="(?P<song>[^"]+)">[^<]+<span[^>]+title="(?P<singer>[^"]+)")RE"},
        *webpage, "song and singer names", {"song", "singer"},
        SearchOpts{std::nullopt, false, false, false, ctx.warn});
    if (!groups || !groups->is_array() || groups->as_array().size() < 2 ||
        !groups->as_array()[0].is_string() ||
        !groups->as_array()[1].is_string())
        throw ExtractorError("Unable to find song or singer names");
    std::string song_name = groups->as_array()[0].as_string();
    std::string singer_name = groups->as_array()[1].as_string();
    Value formats = kuwo_get_formats(ctx, song_id, true, true);
    auto mv_url = ctx.webpage(
        "http://www.kuwo.cn/yy/st/mvurl?rid=MUSIC_" + song_id, song_id);
    if (!mv_url) throw ExtractorError("Unable to download MV URL");
    Value mv_format = Value::object({});
    mv_format.set("url", Value(*mv_url));
    mv_format.set("format_id", Value("mv"));
    formats.as_array().push_back(mv_format);
    Value out = Value::object({});
    out.set("id", Value(song_id));
    out.set("title", Value(song_name));
    out.set("creator", Value(singer_name));
    out.set("formats", formats);
    return out;
IE_END

}  // namespace

void register_group39_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<GameJoltIE>());
    out.push_back(std::make_shared<GameJoltUserIE>());
    out.push_back(std::make_shared<GameJoltGameIE>());
    out.push_back(std::make_shared<GameJoltGameSoundtrackIE>());
    out.push_back(std::make_shared<GameJoltCommunityIE>());
    out.push_back(std::make_shared<GameJoltSearchIE>());
    out.push_back(std::make_shared<JioSaavnSongIE>());
    out.push_back(std::make_shared<JioSaavnShowIE>());
    out.push_back(std::make_shared<JioSaavnAlbumIE>());
    out.push_back(std::make_shared<JioSaavnPlaylistIE>());
    out.push_back(std::make_shared<JioSaavnShowPlaylistIE>());
    out.push_back(std::make_shared<JioSaavnArtistIE>());
    out.push_back(std::make_shared<KuwoIE>());
    out.push_back(std::make_shared<KuwoAlbumIE>());
    out.push_back(std::make_shared<KuwoChartIE>());
    out.push_back(std::make_shared<KuwoSingerIE>());
    out.push_back(std::make_shared<KuwoCategoryIE>());
    out.push_back(std::make_shared<KuwoMvIE>());
}

}  // namespace ytdlp
