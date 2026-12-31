// Site extractors, group 38: PolskieRadio + Rutube + Weverse.
// See extractors_group38.hpp. Merged from per-site drafts; each part
// keeps its own anonymous namespace and register_<site>_extractors
// helper, called in order by register_group38_extractors below.
#include "extractors_group38.hpp"

#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_legacy.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {

// ===== polskie =====
// Site extractors, group 38 (PolskieRadio portion): polskieradio.py.
// DRAFT fragment for the group38 coordinator: paste into
// extractors_group38.cpp (or rename register_polskie_extractors to the
// group38 registration entry and merge with the other group38 parts).
// See extractor_base.hpp / extractors_group1.hpp for the conventions.
//
// Classes (7 registered, upstream file order):
//   PolskieRadioLegacy   (IE_NAME polskieradio:legacy)
//   PolskieRadio         (no IE_NAME override upstream)
//   PolskieRadioAudition (IE_NAME polskieradio:audition)
//   PolskieRadioCategory (IE_NAME polskieradio:category)
//   PolskieRadioPlayer   (IE_NAME polskieradio:player)
//   PolskieRadioPodcastList (IE_NAME polskieradio:podcast:list)
//   PolskieRadioPodcast  (IE_NAME polskieradio:podcast)
// ie_key() returns the class name without 'IE' (extractor_base.hpp
// convention), NOT IE_NAME; url_result ie_keys match that.
// PolskieRadioBase / PolskieRadioPodcastBase are plain structs (not
// registered), following the group32/34/36 base-struct precedent.
//
// Registration order is LOAD-BEARING (see register_polskie_extractors):
// PolskieRadioCategoryIE.suitable() upstream returns False for
// PolskieRadioLegacyIE URLs, but suitable() is non-virtual here, and
// the category pattern DOES match legacy URLs (www.polskieradio.pl/
// 8/2382/Artykul/2534482 matches category with id=2382). Legacy must
// therefore be registered before Category; upstream file order does
// this, alphabetical ie_key order would not. All other host/path
// combinations are disjoint (artykul vs audycj[ae] vs anteny vs
// podcast/track vs numeric/Tag category paths).
//
// Secrets: NO hardcoded secret/credential/API-key values are
// transcribed (group28/36 precedent). PolskieRadioAuditionIE's lp3
// 'x-api-key' header value is a placeholder (kPolskiePlaceholderLp3
// ApiKey below); a real service will reject it, so audition episode/
// article listing fails at that request against the real site while
// everything else stays exercised by canned fixtures.
//
// Other deviations (also noted inline at each extractor):
//  - Pagination is eager (accepted deviation): audition episode/
//    article lists, category next-page/postback/billennium-tab
//    walks and the podcast InAdvancePagedList are materialised in
//    full. Safety caps (kPolskieMaxPages) guard against a fetcher/
//    API that never terminates; upstream generators are unbounded.
//  - Null-valued keys Python would emit are dropped (description,
//    thumbnail, timestamp, duration, vcodec, filesize, series,
//    uploader, ...). Python KeyError/IndexError paths (missing
//    article_data['title'/'content'], attachment['file'], episode
//    guid/url/title, empty podcast audio response) become dropped
//    keys / empty entries / ExtractorError instead of crashing.
//  - PyRegex has no lookaround/backreferences: the category
//    next-page href pattern's (["'])...(?!\1)...\1 is rewritten to
//    ["']([^"']+)["'] (mismatched quotes accepted, group36
//    precedent). The postback target pattern's backreferences are
//    checked exactly by capturing both quote chars and comparing.
//  - search_json has no close_objects parameter: the billennium-tab
//    TB_LoadTab(...) argument list is closed by the transform
//    (scan to the call's top-level ')', wrap in [ ]), equivalent
//    for well-formed calls to upstream close_objects=1.
//  - POST bodies are compact JSON (Value::dump) where upstream
//    json.dumps emits spaces; semantically identical.
//  - No login/cookie handling exists in the injected-fetcher model;
//    polskieradio.py needs none.

namespace {

// Placeholder for the lp3 x-api-key header (see header). Deliberately
// not a real credential: the real API will reject it.
const char* kPolskiePlaceholderLp3ApiKey = "PLACEHOLDER_LP3_API_KEY";

// Eager-pagination safety cap (see header).
const int kPolskieMaxPages = 10000;

// ---- small Value helpers (polskie_-prefixed) ----

const Value* polskie_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> polskie_str(const Value& v,
                                       const std::string& key) {
    const Value* f = polskie_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
bool polskie_truthy(const Value& v, const std::string& key) {
    const Value* f = polskie_get(v, key);
    return f && f->truthy();
}
const Value* polskie_path(const Value& v,
                          const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = polskie_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
std::optional<std::string> polskie_path_str(
    const Value& v, const std::vector<std::string>& keys) {
    const Value* f = polskie_path(v, keys);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
void polskie_set_str(Value& out, const std::string& key,
                     const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void polskie_set_ll(Value& out, const std::string& key,
                    const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
// Python str(value) for JSON scalars (ids): strings as-is, integral
// numbers without a decimal point, bools as True/False. nullopt for
// None/containers (upstream str(media['id']) on a container would
// produce its repr; no fixture/real payload does that).
std::optional<std::string> polskie_str_value(const Value* v) {
    if (!v) return std::nullopt;
    if (v->is_string()) return v->as_string();
    if (v->is_bool()) return v->as_bool() ? "True" : "False";
    if (v->is_number()) {
        double d = v->as_number();
        if (d == std::floor(d) && std::fabs(d) < 1e15)
            return std::to_string(static_cast<long long>(d));
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%g", d);
        return buf;
    }
    return std::nullopt;
}
std::optional<std::string> polskie_id_str(const Value& v,
                                          const std::string& key) {
    return polskie_str_value(polskie_get(v, key));
}
// Python strip_or_none(value): trimmed string, else None. The C++
// strip_or_none takes a Value; a missing key is None upstream.
std::optional<std::string> polskie_strip_or_none(const Value& v,
                                                 const std::string& key) {
    const Value* f = polskie_get(v, key);
    if (!f) return std::nullopt;
    return strip_or_none(*f);
}
// Python int_or_none(value) on a possibly-missing key.
std::optional<long long> polskie_int_or_none(const Value& v,
                                             const std::string& key) {
    const Value* f = polskie_get(v, key);
    if (!f) return std::nullopt;
    return int_or_none(*f);
}
// Python parse_iso8601(value): None/non-string -> None.
std::optional<long long> polskie_parse_iso8601(const Value& v,
                                               const std::string& key) {
    auto s = polskie_str(v, key);
    if (!s) return std::nullopt;
    return parse_iso8601(*s);
}
bool polskie_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
bool polskie_endswith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}
std::string polskie_replace_all(std::string s, const std::string& from,
                                const std::string& to) {
    if (from.empty()) return s;
    size_t p = 0;
    while ((p = s.find(from, p)) != std::string::npos) {
        s.replace(p, from.size(), to);
        p += to.size();
    }
    return s;
}
// First regex group (1-based index or named), fatal or not.
// Python _search_regex(..., group=..., default=None).
std::optional<std::string> polskie_rx_group(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::string& text, const std::string& name,
    const std::string& group, bool fatal = true) {
    SearchOpts opts;
    opts.fatal = fatal;
    if (!fatal) opts.default_value = Value();  // default=None
    opts.warn = ctx.warn;
    std::optional<Value> hit;
    bool numeric = !group.empty() &&
                   std::all_of(group.begin(), group.end(),
                               [](unsigned char c) {
                                   return std::isdigit(c);
                               });
    if (numeric)
        hit = search_regex_group(patterns, text, name,
                                 std::stoi(group), opts);
    else
        hit = search_regex_group(patterns, text, name, group, opts);
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
// Python _html_search_regex(..., default=None) / fatal=False.
std::optional<std::string> polskie_html_rx(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::string& text, const std::string& name, bool fatal) {
    SearchOpts opts;
    opts.fatal = fatal;
    if (!fatal) opts.default_value = Value();
    opts.warn = ctx.warn;
    auto hit = html_search_regex(patterns, text, name, opts);
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
// playlist_result title/description: upstream only sets truthy ones.
std::optional<std::string> polskie_playlist_field(
    const std::optional<std::string>& v) {
    if (v && !v->empty()) return v;
    return std::nullopt;
}

// ---- PolskieRadioBaseIE (plain struct, not registered) ----

struct PolskieRadioBase {
    // Python _extract_webpage_player_entries(webpage, playlist_id,
    // base_data), materialised eagerly into `out`.
    static void extract_webpage_player_entries(
        ExtractContext& ctx, const std::string& webpage,
        const std::string& playlist_id, const Value& base_data,
        Value& out) {
        std::set<std::string> media_urls;
        for (const auto& m : findall_regex(
                 R"RE(<[^>]+data-media="?({[^>]+})"?)RE", webpage)) {
            if (m.size() < 2) continue;
            // _parse_json(..., transform_source=unescapeHTML,
            // fatal=False): failure -> {} upstream.
            auto media = parse_json_ie(
                m[1], playlist_id,
                [](const std::string& s) { return unescape_html(s); },
                /*fatal=*/false, "", false, ctx.warn);
            if (!media || !media->is_object()) continue;
            auto file = polskie_str(*media, "file");
            auto desc = polskie_str(*media, "desc");
            if (!file || file->empty() || !desc || desc->empty())
                continue;
            std::string media_url = proto_relative_url(*file);
            if (!media_urls.insert(media_url).second) continue;
            Value entry = base_data.deep_copy();
            // Python str(media['id']): KeyError when absent; the id
            // key is dropped here instead (see header).
            polskie_set_str(entry, "id", polskie_id_str(*media, "id"));
            entry.set("url", Value(media_url));
            polskie_set_ll(entry, "duration",
                           polskie_int_or_none(*media, "length"));
            if (polskie_str(*media, "provider") == "audio")
                entry.set("vcodec", Value("none"));
            std::string entry_title = url_unquote(*desc);
            if (!entry_title.empty())
                entry.set("title", Value(entry_title));
            out.as_array().push_back(entry);
        }
    }
};

// Class definition order differs from registration order below:
// Legacy/Category need complete PolskieRadio/Audition types for
// their redirect suitable() checks. Registration order (upstream
// file order) is what dispatch sees.

// ---- PolskieRadioIE (new next.js sites) ----

class PolskieRadioIE : public InfoExtractor, public PolskieRadioBase {
public:
    std::string ie_key() const override { return "PolskieRadio"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:[^/]+\.)?(?:polskieradio(?:24)?|radiokierowcow)\.pl/artykul/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, playlist_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", playlist_id);

        Value nextjs = search_nextjs_data(*webpage, playlist_id, true,
                                          std::nullopt, ctx.warn);
        // traverse_obj(nextjs, ('props', 'pageProps',
        //   (('data', 'articleData'), 'post', 'data')), get_all=False):
        // first present alternative wins.
        const Value* page_props =
            polskie_path(nextjs, {"props", "pageProps"});
        Value article_data = Value::object({});
        if (page_props) {
            const Value* found = nullptr;
            if (const Value* v =
                    polskie_path(*page_props, {"data", "articleData"});
                v && !v->is_null())
                found = v;
            else if (const Value* v = polskie_get(*page_props, "post");
                     v && !v->is_null())
                found = v;
            else if (const Value* v = polskie_get(*page_props, "data");
                     v && !v->is_null())
                found = v;
            if (found && found->is_object())
                article_data = found->deep_copy();
        }

        // Python strip_or_none(article_data['title']): KeyError when
        // absent; dropped (nullopt) here.
        auto title = polskie_strip_or_none(article_data, "title");
        auto description = polskie_strip_or_none(article_data, "lead");

        Value entries = Value::array({});
        if (const Value* attachments =
                polskie_get(article_data, "attachments");
            attachments && attachments->is_array()) {
            for (const auto& entry : attachments->as_array()) {
                if (!entry.is_object()) continue;
                if (polskie_str(entry, "fileType") != "Audio") continue;
                // Python entry['file']: KeyError when absent; the
                // entry is skipped here instead.
                auto file = polskie_str(entry, "file");
                if (!file) continue;
                Value out = Value::object({});
                out.set("url", Value(*file));
                // determine_ext(entry.get('fileName')): None ->
                // 'unknown_video' upstream.
                auto file_name = polskie_str(entry, "fileName");
                out.set("ext",
                        Value(determine_ext(file_name.value_or(""))
                                  .value_or("unknown_video")));
                auto entry_id = polskie_rx_group(
                    ctx,
                    {R"RE(([a-f\d]{8}-(?:[a-f\d]{4}-){3}[a-f\d]{12}))RE"},
                    *file, "entry id", "1");
                polskie_set_str(out, "id", entry_id);
                auto entry_title =
                    polskie_strip_or_none(entry, "description");
                if (!entry_title || entry_title->empty())
                    entry_title = title;
                polskie_set_str(out, "title", entry_title);
                entries.as_array().push_back(out);
            }
        }
        if (entries.as_array().empty()) {
            // Some legacy articles have no json attachments, but
            // players in body. Python article_data['content']:
            // KeyError when absent; empty playlist here.
            auto content = polskie_str(article_data, "content");
            Value base_data = Value::object({});
            polskie_set_str(base_data, "title", title);
            extract_webpage_player_entries(
                ctx, content.value_or(""), playlist_id, base_data,
                entries);
        }
        return playlist_result(entries, playlist_id,
                               polskie_playlist_field(title),
                               polskie_playlist_field(description));
    }
};

// ---- PolskieRadioAuditionIE (new next.js sites) ----

class PolskieRadioAuditionIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "PolskieRadioAudition";
    }
    std::string valid_url() const override {
        return R"RE(https?://(?:[^/]+\.)?polskieradio\.pl/audycj[ae]/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, playlist_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", playlist_id);
        Value nextjs = search_nextjs_data(*webpage, playlist_id, true,
                                          std::nullopt, ctx.warn);
        // traverse_obj(nextjs, ('props', 'pageProps', ('data', None)),
        // get_all=False): pageProps.data, else pageProps itself.
        Value page_props = Value::object({});
        if (const Value* pp =
                polskie_path(nextjs, {"props", "pageProps"})) {
            const Value* data = polskie_get(*pp, "data");
            page_props = (data && !data->is_null() ? *data : *pp)
                             .deep_copy();
        }
        bool has_episodes = false;
        if (const Value* audios =
                polskie_path(page_props, {"episodes", "audios"}))
            has_episodes = audios->truthy();
        bool has_articles = polskie_truthy(page_props, "articles");

        Value entries = Value::array({});
        // Python _entries generator, materialised eagerly (header).
        // Note upstream 'skip' is the page index, not an offset.
        if (has_episodes) {
            for (int i = 0; i < kPolskieMaxPages; ++i) {
                auto page = call_lp3(
                    ctx, "AudioArticle/GetListByCategoryId",
                    {{"categoryId", playlist_id},
                     {"PageSize", "10"},
                     {"skip", std::to_string(i)},
                     {"format", "400"}},
                    playlist_id);
                const Value* data =
                    page ? polskie_get(*page, "data") : nullptr;
                if (!data || !data->truthy() || !data->is_array())
                    break;
                for (const auto& episode : data->as_array()) {
                    if (!episode.is_object()) continue;
                    Value out = Value::object({});
                    polskie_set_str(out, "id",
                                    polskie_id_str(episode, "id"));
                    polskie_set_str(out, "url",
                                    polskie_str(episode, "file"));
                    polskie_set_str(out, "title",
                                    polskie_str(episode, "title"));
                    polskie_set_ll(
                        out, "duration",
                        polskie_int_or_none(episode, "duration"));
                    polskie_set_ll(
                        out, "timestamp",
                        polskie_parse_iso8601(episode, "datePublic"));
                    entries.as_array().push_back(out);
                }
            }
        }
        if (has_articles) {
            for (int i = 0; i < kPolskieMaxPages; ++i) {
                auto page = call_lp3(
                    ctx, "Article/GetListByCategoryId",
                    {{"categoryId", playlist_id},
                     {"PageSize", "9"},
                     {"skip", std::to_string(i)},
                     {"format", "400"}},
                    playlist_id);
                const Value* data =
                    page ? polskie_get(*page, "data") : nullptr;
                if (!data || !data->truthy() || !data->is_array())
                    break;
                for (const auto& article : data->as_array()) {
                    if (!article.is_object()) continue;
                    Value extra = Value::object({});
                    polskie_set_str(
                        extra, "description",
                        polskie_path_str(article,
                                         {"description", "lead"}));
                    polskie_set_ll(
                        extra, "timestamp",
                        polskie_parse_iso8601(article, "datePublic"));
                    // url_result(..., url_transparent=True); a
                    // missing url is '' here (KeyError upstream).
                    entries.as_array().push_back(url_result(
                        polskie_str(article, "url").value_or(""),
                        std::nullopt, polskie_id_str(article, "id"),
                        polskie_str(article, "shortTitle"),
                        /*url_transparent=*/true, extra));
                }
            }
        }

        Value extra = Value::object({});
        polskie_set_str(extra, "thumbnail",
                        polskie_path_str(page_props,
                                         {"details", "photo"}));
        return playlist_result(
            entries, playlist_id,
            polskie_playlist_field(
                polskie_path_str(page_props, {"details", "name"})),
            polskie_playlist_field(polskie_path_str(
                page_props, {"details", "description", "lead"})),
            false, extra);
    }

private:
    // Python _call_lp3(path, query, video_id, note). The x-api-key
    // value is a placeholder, not the upstream literal (header).
    static std::optional<Value> call_lp3(
        ExtractContext& ctx, const std::string& path,
        const std::map<std::string, std::string>& query,
        const std::string& playlist_id) {
        return ctx.json("https://lp3test.polskieradio.pl/" + path,
                        playlist_id, true, std::nullopt, query,
                        {{"x-api-key", kPolskiePlaceholderLp3ApiKey}});
    }
};

// ---- PolskieRadioLegacyIE (legacy sites) ----

class PolskieRadioLegacyIE : public InfoExtractor,
                             public PolskieRadioBase {
public:
    std::string ie_key() const override {
        return "PolskieRadioLegacy";
    }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?polskieradio(?:24)?\.pl/\d+/\d+/[Aa]rtykul/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");

        // Python _download_webpage_handle: body + final URL.
        auto urlh = request_webpage(ctx.fetch, url, playlist_id);
        if (!urlh)
            throw ExtractorError("Unable to download webpage", false,
                                 "", playlist_id);
        std::string webpage = urlh->content;
        std::string final_url =
            urlh->final_url.empty() ? url : urlh->final_url;
        if (PolskieRadioIE().suitable(final_url))
            return url_result(final_url,
                              std::string("PolskieRadio"), playlist_id);

        auto content = polskie_rx_group(
            ctx,
            {R"RE((?s)<div[^>]+class="\s*this-article\s*"[^>]*>(.+?)<div[^>]+class="tags"[^>]*>)RE"},
            webpage, "content", "1", /*fatal=*/false);

        auto timestamp_str = polskie_html_rx(
            ctx,
            {R"RE((?s)<span[^>]+id="datetime2"[^>]*>(.+?)</span>)RE"},
            webpage, "timestamp", /*fatal=*/false);
        std::optional<long long> timestamp;
        if (timestamp_str) timestamp = unified_timestamp(*timestamp_str);

        SearchOpts og_opts;
        og_opts.warn = ctx.warn;
        auto thumbnail_url = og_search_thumbnail(webpage, og_opts);
        // Python _og_search_title(webpage).strip(): fatal=False, so a
        // missing og:title crashes upstream; empty string here.
        std::string title;
        if (auto og_title = og_search_title(webpage, og_opts))
            title = strip_or_none(Value(*og_title)).value_or("");
        std::optional<std::string> description;
        if (auto og_desc = og_search_description(webpage, og_opts))
            description = strip_or_none(Value(*og_desc));
        if (description)
            // Python description.replace('\xa0', ' '): U+00A0 in
            // UTF-8 webpage text is the two bytes C2 A0.
            description = polskie_replace_all(*description,
                                              "\xC2\xA0", " ");

        if (!content || content->empty()) {
            auto record_url = polskie_rx_group(
                ctx, {R"RE(source:\s*'(//static\.prsa\.pl/[^']+)')RE"},
                webpage, "audition record url", "1");
            Value out = Value::object({});
            out.set("id", Value(playlist_id));
            out.set("url",
                    Value(proto_relative_url(record_url.value_or(""))));
            out.set("title", Value(title));
            polskie_set_str(out, "description", description);
            polskie_set_ll(out, "timestamp", timestamp);
            polskie_set_str(out, "thumbnail", thumbnail_url);
            return out;
        }

        Value base_data = Value::object({});
        base_data.set("title", Value(title));
        polskie_set_ll(base_data, "timestamp", timestamp);
        polskie_set_str(base_data, "thumbnail", thumbnail_url);
        Value entries = Value::array({});
        extract_webpage_player_entries(ctx, *content, playlist_id,
                                       base_data, entries);
        return playlist_result(
            entries, playlist_id,
            polskie_playlist_field(title),
            polskie_playlist_field(description));
    }
};

// ---- PolskieRadioCategoryIE (legacy sites) ----
// Python suitable() excludes PolskieRadioLegacyIE URLs (the
// category pattern also matches legacy URLs with id=<section id>).

class PolskieRadioCategoryIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "PolskieRadioCategory";
    }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?polskieradio\.pl/(?:\d+(?:,[^/]+)?/|[^/]+/Tag)(?P<id>\d+))RE";
    }
    bool suitable(const std::string& url) const override {
        return !PolskieRadioLegacyIE().suitable(url) &&
               InfoExtractor::suitable(url);
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string category_id = match_id(url).value_or("");
        auto urlh = request_webpage(ctx.fetch, url, category_id);
        if (!urlh)
            throw ExtractorError("Unable to download webpage", false,
                                 "", category_id);
        std::string webpage = urlh->content;
        std::string final_url =
            urlh->final_url.empty() ? url : urlh->final_url;
        if (PolskieRadioAuditionIE().suitable(final_url))
            return url_result(final_url,
                              std::string("PolskieRadioAudition"),
                              category_id);
        auto title = polskie_html_rx(
            ctx,
            {R"RE(<title>([^<]+)(?: - [^<]+ - [^<]+| w [Pp]olskie[Rr]adio\.pl\s*)</title>)RE"},
            webpage, "title", /*fatal=*/false);
        Value entries = Value::array({});
        extract_entries(ctx, url, webpage, category_id, entries);
        return playlist_result(entries, category_id,
                               polskie_playlist_field(title));
    }

private:
    // Python _entries generator, materialised eagerly (header).
    static void extract_entries(ExtractContext& ctx,
                                const std::string& url,
                                const std::string& page,
                                const std::string& category_id,
                                Value& out) {
        std::string content = page;
        bool is_billennium_tabs =
            polskie_contains(page, "onclick=\"TB_LoadTab(");
        bool is_post_back =
            polskie_contains(page, "onclick=\"__doPostBack(");
        std::optional<std::string> pagination;
        if (is_billennium_tabs) pagination = page;

        for (int page_num = 2; page_num < 2 + kPolskieMaxPages;
             ++page_num) {
            for (const auto& m : findall_regex(
                     R"RE((?s)<article[^>]+>.*?(<a[^>]+href=["'](?:(?:https?)?://[^/]+)?/\d+/\d+/Artykul/(\d+)[^>]+>).*?</article>)RE",
                     content)) {
                if (m.size() < 3) continue;
                Value entry = extract_attributes(m[1]);
                auto href = polskie_str(entry, "href");
                if (!href || href->empty()) continue;
                auto joined = urljoin(url, *href);
                out.as_array().push_back(url_result(
                    joined.value_or(*href),
                    std::string("PolskieRadioLegacy"), m[2],
                    polskie_str(entry, "title")));
            }
            for (const auto& m : findall_regex(
                     R"RE(<span data-media=({[^ ]+}))RE", content)) {
                if (m.size() < 2) continue;
                // _parse_json fatal=True upstream; a malformed
                // data-media raises there, skips the entry here.
                auto media = parse_json_ie(m[1], category_id, nullptr,
                                           /*fatal=*/false, "", false,
                                           ctx.warn);
                if (!media || !media->is_object()) continue;
                // traverse_obj(media, {'url': 'file', 'id': 'uid',
                // 'duration': 'length', 'title': ('title',
                // {unquote}), 'description': ('desc', {unquote})});
                // traverse drops None values.
                Value entry = Value::object({});
                if (const Value* v = polskie_get(*media, "file");
                    v && !v->is_null())
                    entry.set("url", v->deep_copy());
                if (const Value* v = polskie_get(*media, "uid");
                    v && !v->is_null())
                    entry.set("id", v->deep_copy());
                if (const Value* v = polskie_get(*media, "length");
                    v && !v->is_null())
                    entry.set("duration", v->deep_copy());
                if (auto v = polskie_str(*media, "title"))
                    entry.set("title", Value(url_unquote(*v)));
                if (auto v = polskie_str(*media, "desc"))
                    entry.set("description", Value(url_unquote(*v)));
                out.as_array().push_back(entry);
            }

            if (is_billennium_tabs) {
                // _search_json(next-div TB_LoadTab(, pagination,
                // default=None, close_objects=1,
                // contains_pattern='.+', transform_source=
                // lambda x: f'[{js_to_json(unescapeHTML(x))}').
                // search_json has no close_objects: the transform
                // closes the argument list itself (header).
                Value params = search_json(
                    R"RE(<div[^>]+class=["']next["'][^>]*>\s*<a[^>]+onclick=["']TB_LoadTab\()RE",
                    pagination, "next page params", category_id, "",
                    ".+", /*fatal=*/false, Value(),
                    [](const std::string& s) {
                        return "[" +
                               close_tab_call(js_to_json(
                                   unescape_html(s))) +
                               "]";
                    },
                    ctx.warn);
                if (!params.truthy() || !params.is_array()) break;
                static const char* kKeys[] = {
                    "boxInstanceId", "tabId", "categoryType",
                    "sectionId", "categoryId", "pagerMode",
                    "subjectIds", "tagIndexId", "queryString", "name",
                    "openArticlesInParentTemplate", "idSectionFromUrl",
                    "maxDocumentAge", "showCategoryForArticle",
                    "pageNumber",
                };
                Value body = Value::object({});
                size_t n = std::min(params.as_array().size(),
                                    sizeof(kKeys) / sizeof(kKeys[0]));
                for (size_t i = 0; i < n; ++i)
                    body.set(kKeys[i],
                             params.as_array()[i].deep_copy());
                auto tab = download_json(
                    ctx.fetch,
                    "https://www.polskieradio.pl/CMS/"
                    "TemplateBoxesManagement/TemplateBoxTabContent."
                    "aspx/GetTabContent",
                    category_id, std::nullopt, true, body.dump(),
                    {{"content-type", "application/json"}}, {},
                    nullptr, ctx.warn);
                const Value* d =
                    tab ? polskie_get(*tab, "d") : nullptr;
                if (!d || !d->is_object()) break;
                content = polskie_str(*d, "Content").value_or("");
                pagination = polskie_str(*d, "PagerContent");
            } else if (is_post_back) {
                auto target = postback_target(content);
                if (!target) break;
                // urlencode({**_hidden_inputs(content),
                // '__EVENTTARGET': target,
                // '__EVENTARGUMENT': 'Next'})
                std::vector<std::pair<std::string,
                                      std::vector<std::string>>>
                    form;
                bool have_target = false, have_argument = false;
                Value hidden = hidden_inputs(content);
                if (hidden.is_object()) {
                    for (const auto& [k, v] : hidden.as_object()) {
                        if (!v.is_string()) continue;
                        if (k == "__EVENTTARGET") {
                            form.push_back({k, {*target}});
                            have_target = true;
                        } else if (k == "__EVENTARGUMENT") {
                            form.push_back({k, {"Next"}});
                            have_argument = true;
                        } else {
                            form.push_back({k, {v.as_string()}});
                        }
                    }
                }
                if (!have_target)
                    form.push_back({"__EVENTTARGET", {*target}});
                if (!have_argument)
                    form.push_back({"__EVENTARGUMENT", {"Next"}});
                auto next = download_webpage(
                    ctx.fetch, url, category_id, std::nullopt, true,
                    url_encode(form), {}, {});
                if (!next) break;
                content = *next;
            } else {
                // Backreference/lookahead in the upstream href
                // pattern dropped (header): mismatched quotes are
                // accepted.
                auto next_href = polskie_rx_group(
                    ctx,
                    {R"RE(<div[^>]+class=["']next["'][^>]*>\s*<a[^>]+href=["'](?P<url>[^"']+)["'])RE"},
                    content, "next page url", "url",
                    /*fatal=*/false);
                std::optional<std::string> next_url;
                if (next_href) next_url = urljoin(url, *next_href);
                if (!next_url || next_url->empty()) break;
                auto next = ctx.webpage(*next_url, category_id);
                if (!next) break;
                content = *next;
            }
        }
    }

    // Python search_regex(onclick=(["'])__doPostBack\((?P<q1>["'])
    // (?P<target>[\w$]+)(?P=q1)\s*,\s*(?P<q2>["'])Next(?P=q2),
    // group='target', default=None). PyRegex has no backreferences,
    // so both quote chars are captured and compared exactly.
    static std::optional<std::string> postback_target(
        const std::string& content) {
        for (const auto& m : findall_regex(
                 R"RE(onclick=["']__doPostBack\((["'])([\w$]+)(["'])\s*,\s*(["'])Next(["']))RE",
                 content)) {
            if (m.size() < 6) continue;
            if (m[1] == m[3] && m[4] == m[5]) return m[2];
        }
        return std::nullopt;
    }

    // Cut a TB_LoadTab argument list at its top-level ')' (strings
    // and nested []/{} respected), replacing upstream
    // close_objects=1 leniency (see header).
    static std::string close_tab_call(const std::string& s) {
        int depth = 0;
        bool in_str = false;
        char quote = 0;
        bool esc = false;
        for (size_t i = 0; i < s.size(); ++i) {
            char c = s[i];
            if (in_str) {
                if (esc)
                    esc = false;
                else if (c == '\\')
                    esc = true;
                else if (c == quote)
                    in_str = false;
                continue;
            }
            if (c == '"' || c == '\'') {
                in_str = true;
                quote = c;
            } else if (c == '[' || c == '{' || c == '(') {
                if (c == '(' && depth == 0) return s.substr(0, i);
                ++depth;
            } else if (c == ']' || c == '}' || c == ')') {
                if (depth == 0) return s.substr(0, i);
                --depth;
            }
        }
        return s;
    }
};

// ---- PolskieRadioPlayerIE ----

class PolskieRadioPlayerIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "PolskieRadioPlayer";
    }
    std::string valid_url() const override {
        return R"RE(https?://player\.polskieradio\.pl/anteny/(?P<id>[^/]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string channel_url = match_id(url).value_or("");
        Value channel_list = get_channel_list(ctx, channel_url);

        const Value* channel = nullptr;
        if (channel_list.is_array()) {
            for (const auto& c : channel_list.as_array()) {
                if (c.is_object() &&
                    polskie_str(c, "url") == channel_url) {
                    channel = &c;
                    break;
                }
            }
        }
        if (!channel) throw ExtractorError("Channel not found");

        auto station_list = ctx.json(
            "https://apipr.polskieradio.pl/api/stacje", channel_url,
            true, std::nullopt, {},
            {{"Accept", "application/json"},
             {"Referer", url},
             {"Origin", "https://player.polskieradio.pl"}});
        // channel.get('streamName') or channel.get('name')
        auto stream_name = polskie_str(*channel, "streamName");
        std::optional<std::string> wanted =
            (stream_name && !stream_name->empty())
                ? stream_name
                : polskie_str(*channel, "name");
        const Value* station = nullptr;
        if (station_list && station_list->is_array()) {
            for (const auto& s : station_list->as_array()) {
                if (s.is_object() &&
                    polskie_str(s, "Name") == wanted) {
                    station = &s;
                    break;
                }
            }
        }
        if (!station)
            throw ExtractorError(
                "Station not found even though we extracted channel");

        Value formats = Value::array({});
        if (const Value* streams = polskie_get(*station, "Streams");
            streams && streams->is_array()) {
            for (const auto& s : streams->as_array()) {
                if (!s.is_string()) continue;
                std::string stream_url =
                    proto_relative_url(s.as_string());
                std::vector<Value> fmts;
                if (polskie_endswith(stream_url, "/playlist.m3u8")) {
                    M3u8Opts opts;
                    opts.live = true;
                    fmts = ctx.m3u8_formats(stream_url, channel_url,
                                            opts);
                } else if (polskie_endswith(stream_url,
                                            "/manifest.f4m")) {
                    // Upstream calls _extract_mpd_formats here
                    // (not f4m); kept verbatim.
                    fmts = ctx.mpd_formats(stream_url, channel_url);
                } else if (polskie_endswith(stream_url,
                                            "/Manifest")) {
                    fmts = ctx.ism_formats(stream_url, channel_url);
                } else {
                    Value f = Value::object({});
                    f.set("url", Value(stream_url));
                    fmts.push_back(f);
                }
                for (auto& f : fmts)
                    formats.as_array().push_back(std::move(f));
            }
        }

        Value out = Value::object({});
        // Python str(channel['id']): KeyError when absent; dropped
        // here.
        polskie_set_str(out, "id", polskie_id_str(*channel, "id"));
        out.set("formats", formats);
        // channel.get('name') or channel.get('streamName')
        auto name = polskie_str(*channel, "name");
        polskie_set_str(out, "title",
                        (name && !name->empty()) ? name : stream_name);
        out.set("display_id", Value(channel_url));
        out.set("thumbnail",
                Value("https://player.polskieradio.pl/images/" +
                      channel_url + "-color-logo.png"));
        out.set("is_live", Value(true));
        return out;
    }

private:
    // Python _get_channel_list(channel_url).
    static Value get_channel_list(ExtractContext& ctx,
                                  const std::string& channel_url) {
        auto player_code = ctx.webpage(
            "https://player.polskieradio.pl/main.bundle.js",
            channel_url);
        if (!player_code)
            throw ExtractorError("Unable to download webpage", false,
                                 "", channel_url);
        auto channel_list = polskie_rx_group(
            ctx, {R"RE(;var r="anteny",a=(\[.+?\])},)RE"}, *player_code,
            "channel list", "1");
        auto parsed = parse_json_ie(
            js_to_json(channel_list.value_or("")), channel_url,
            nullptr, /*fatal=*/true, "", false, ctx.warn);
        return parsed ? *parsed : Value::array({});
    }
};

// ---- PolskieRadioPodcastBaseIE (plain struct, not registered) ----

struct PolskieRadioPodcastBase {
    static const char* api_base() {
        return "https://apipodcasts.polskieradio.pl/api";
    }
    // Python _parse_episode(data). Missing guid/url/title are
    // KeyErrors upstream; those keys are dropped here.
    static Value parse_episode(const Value& data) {
        Value format = Value::object({});
        polskie_set_str(format, "url", polskie_str(data, "url"));
        polskie_set_ll(format, "filesize",
                       polskie_int_or_none(data, "fileSize"));
        Value out = Value::object({});
        polskie_set_str(out, "id", polskie_str(data, "guid"));
        out.set("formats", Value::array({format}));
        polskie_set_str(out, "title", polskie_str(data, "title"));
        polskie_set_str(out, "description",
                        polskie_str(data, "description"));
        polskie_set_ll(out, "duration",
                       polskie_int_or_none(data, "length"));
        polskie_set_ll(out, "timestamp",
                       polskie_parse_iso8601(data, "publishDate"));
        std::optional<std::string> thumbnail;
        if (auto image = polskie_str(data, "image"))
            thumbnail = url_or_none(*image);
        polskie_set_str(out, "thumbnail", thumbnail);
        polskie_set_str(out, "series",
                        polskie_str(data, "podcastTitle"));
        polskie_set_str(out, "episode", polskie_str(data, "title"));
        return out;
    }
};

// ---- PolskieRadioPodcastListIE ----

class PolskieRadioPodcastListIE : public InfoExtractor,
                                  public PolskieRadioPodcastBase {
public:
    std::string ie_key() const override {
        return "PolskieRadioPodcastList";
    }
    std::string valid_url() const override {
        return R"RE(https?://podcasty\.polskieradio\.pl/podcast/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string podcast_id = match_id(url).value_or("");
        auto data = call_api(ctx, podcast_id, 1);
        if (!data || !data->is_object())
            throw ExtractorError("Unable to download podcast list",
                                 false, "", podcast_id);

        // InAdvancePagedList(get_page, ceil(itemCount / 10), 10),
        // materialised eagerly (header). itemCount missing/0 -> no
        // pages (KeyError upstream when missing).
        long long item_count =
            polskie_int_or_none(*data, "itemCount").value_or(0);
        long long pages =
            item_count > 0 ? (item_count + kPageSize - 1) / kPageSize
                           : 0;
        Value entries = Value::array({});
        for (long long page_num = 0; page_num < pages; ++page_num) {
            Value page_data;
            if (page_num == 0) {
                page_data = *data;
            } else {
                auto next = call_api(
                    ctx, podcast_id,
                    static_cast<int>(page_num + 1));
                if (!next) break;
                page_data = *next;
            }
            if (const Value* items = polskie_get(page_data, "items");
                items && items->is_array()) {
                for (const auto& ep : items->as_array()) {
                    if (ep.is_object())
                        entries.as_array().push_back(
                            parse_episode(ep));
                }
            }
        }

        Value out = Value::object({});
        out.set("_type", Value("playlist"));
        out.set("entries", entries);
        polskie_set_str(out, "id", polskie_id_str(*data, "id"));
        polskie_set_str(out, "title", polskie_str(*data, "title"));
        polskie_set_str(out, "description",
                        polskie_str(*data, "description"));
        polskie_set_str(out, "uploader",
                        polskie_str(*data, "announcer"));
        return out;
    }

private:
    static constexpr int kPageSize = 10;
    // Python _call_api(podcast_id, page): query embedded in the URL.
    static std::optional<Value> call_api(ExtractContext& ctx,
                                         const std::string& podcast_id,
                                         int page) {
        return ctx.json(std::string(api_base()) + "/Podcasts/" +
                            podcast_id + "/?pageSize=" +
                            std::to_string(kPageSize) +
                            "&page=" + std::to_string(page),
                        podcast_id);
    }
};

// ---- PolskieRadioPodcastIE ----

class PolskieRadioPodcastIE : public InfoExtractor,
                              public PolskieRadioPodcastBase {
public:
    std::string ie_key() const override {
        return "PolskieRadioPodcast";
    }
    std::string valid_url() const override {
        return R"RE(https?://podcasty\.polskieradio\.pl/track/(?P<id>[a-f\d]{8}(?:-[a-f\d]{4}){4}[a-f\d]{8}))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string podcast_id = match_id(url).value_or("");
        Value body = Value::object(
            {{"guids", Value::array({Value(podcast_id)})}});
        auto data = download_json(
            ctx.fetch, std::string(api_base()) + "/audio", podcast_id,
            std::nullopt, true, body.dump(),
            {{"Content-Type", "application/json"}}, {}, nullptr,
            ctx.warn);
        // Python _parse_episode(data[0]): IndexError on an empty
        // response; ExtractorError here.
        if (!data || !data->is_array() || data->as_array().empty() ||
            !data->as_array()[0].is_object())
            throw ExtractorError("Podcast episode not found", true, "",
                                 podcast_id);
        return parse_episode(data->as_array()[0]);
    }
};

}  // namespace

// Registration order is load-bearing in one place (see header):
// PolskieRadioLegacy before PolskieRadioCategory, because the
// category pattern also matches legacy article URLs and upstream's
// suitable() exclusion cannot be expressed (non-virtual). Upstream
// file order satisfies this; do NOT sort by ie_key (alphabetical
// order puts Category before Legacy and steals legacy URLs with
// id=<section id>). All other patterns are host/path-disjoint.
void register_polskie_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<PolskieRadioLegacyIE>());
    out.push_back(std::make_shared<PolskieRadioIE>());
    out.push_back(std::make_shared<PolskieRadioAuditionIE>());
    out.push_back(std::make_shared<PolskieRadioCategoryIE>());
    out.push_back(std::make_shared<PolskieRadioPlayerIE>());
    out.push_back(std::make_shared<PolskieRadioPodcastListIE>());
    out.push_back(std::make_shared<PolskieRadioPodcastIE>());
}

// ===== rutube =====
// DRAFT group38: rutube.py portion (7 registered classes +
// RutubeBaseIE / RutubePlaylistBaseIE as plain structs).
// Coordinator: paste the anonymous-namespace body into
// extractors_group38.cpp and rename register_rutube_extractors to /
// merge it into the group38 registration entry; declare it in
// extractors_group38.hpp. Do not edit shared tree files from here.
//
// Classes: Rutube, RutubeEmbed, RutubeTags, RutubeMovie,
// RutubePerson, RutubePlaylist, RutubeChannel.
// RutubeBase / RutubePlaylistBase are plain structs (not
// registered), following the group32/34/36 base-struct precedent;
// concrete classes inherit InfoExtractor + the base struct.
//
// Deviations from Python (also noted inline):
//  - _EMBED_REGEX (RutubeIE) is not ported; there is no
//    embed-extraction machinery in the tree (group34/36 precedent).
//    Its backreference (\1) would also exceed PyRegex anyway.
//  - suitable() is non-virtual and PyRegex has no lookaround, but
//    rutube.py's _VALID_URL patterns contain no lookaround, so they
//    are transcribed verbatim. Registration order is still
//    load-bearing in one corner: Rutube MUST precede RutubeEmbed,
//    because play/embed/<32 digits>/ matches both patterns
//    (Rutube: (?:play/)?embed/[\da-z]{32}; RutubeEmbed:
//    (?:video|play)/embed/[0-9]+(?:[?#/]|$)) and upstream resolves
//    it to Rutube. All other patterns are mutually disjoint
//    (video/person/<digits> cannot match video/<32 chars>, etc.),
//    so upstream file order is otherwise safe. Do NOT sort by
//    ie_key without keeping Rutube before RutubeEmbed (plain
//    alphabetical order happens to preserve that pair).
//  - Pagination is eager: RutubePlaylistBaseIE._entries is a lazy
//    generator upstream; here all pages are fetched up front
//    (accepted group convention). A 1000-page safety cap stops a
//    server that always returns has_next/next (upstream would
//    loop forever); hitting it warns via ctx.warn.
//  - Null-valued keys Python would emit are dropped (description,
//    thumbnail, duration, uploader, uploader_id, timestamp,
//    categories, age_limit, view_count, comment_count, is_live,
//    chapters when duration is missing, playlist title when
//    absent). 'formats'/'subtitles' are always present where
//    upstream sets them, and chapters=[] is kept when duration is
//    known (upstream _TESTS expect it).
//  - Python KeyError paths become ExtractorError (missing title
//    when required, missing video_balancer, missing
//    effective_video, missing redux channel_id) instead of
//    crashing; a playlist entry without an 'id' is skipped with a
//    warning instead of aborting the whole playlist.
//  - parse_qs query forwarding: upstream passes the whole
//    {key: [values]} dict to _download_json (doseq). The injected
//    fetcher query map is single-valued, so the first value of
//    each key wins; blank values are dropped by parse_qs in both
//    implementations. Private-video token (p=...) is forwarded
//    this way, as upstream.
//  - geo_verification_headers() (options request) is not sent:
//    no cookie/geo support in the injected fetcher (group36
//    precedent).
//  - No login/auth exists upstream in rutube.py; nothing stubbed.
//    No hardcoded secrets upstream either; no placeholders needed.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -I<tree>/src -I<tree>/tests
//     group38_draft_rutube.cpp group38_draft_rutube_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_rutube38
// (with RUTUBE38_STANDALONE_MAIN defined for the test main()).

namespace {

// ---- small Value helpers (rutube_-prefixed) ----

const Value* rutube_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> rutube_str(const Value& v,
                                      const std::string& key) {
    const Value* f = rutube_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
const Value* rutube_path(const Value& v,
                         const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = rutube_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
void rutube_set_str(Value& out, const std::string& key,
                    const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void rutube_set_ll(Value& out, const std::string& key,
                   const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
// Set key from a JSON value unless absent/null (null-drop convention).
void rutube_set_value(Value& out, const std::string& key,
                      const Value* v) {
    if (v && !v->is_null()) out.set(key, v->deep_copy());
}

// Python parse_qs(url) as a fetcher query map (first value wins;
// see header deviation note).
std::map<std::string, std::string> rutube_query_map(
    const std::string& url) {
    std::map<std::string, std::string> out;
    for (const auto& kv : parse_qs(url).items) {
        if (!kv.second.empty()) out[kv.first] = kv.second[0];
    }
    return out;
}

// ---- RutubeBaseIE (plain struct, not registered) ----
struct RutubeBase {
    // Python _download_api_info.
    static Value download_api_info(
        ExtractContext& ctx, const std::string& video_id,
        std::map<std::string, std::string> query) {
        query["format"] = "json";
        auto resp = ctx.json("https://rutube.ru/api/video/" + video_id +
                                 "/",
                             video_id, true,
                             std::string("Unable to download video JSON"),
                             query);
        if (!resp || !resp->is_object())
            throw ExtractorError("Unable to download video JSON", false,
                                 "", video_id);
        return *resp;
    }

    // Python _extract_info. video_id empty means None upstream.
    static Value extract_info(ExtractContext& ctx, const Value& video,
                              const std::optional<std::string>& video_id,
                              bool require_title = true) {
        Value out = Value::object({});

        // 'id': video.get('id') or video_id if video_id else video['id']
        // (conditional expression binds loosest upstream).
        const Value* id_v = rutube_get(video, "id");
        if (video_id && !video_id->empty()) {
            if (id_v && id_v->truthy())
                out.set("id", id_v->deep_copy());
            else
                out.set("id", Value(*video_id));
        } else {
            if (!id_v || id_v->is_null())
                throw ExtractorError("Unable to extract video id");
            out.set("id", id_v->deep_copy());
        }

        const Value* title = rutube_get(video, "title");
        if (require_title && !title)
            throw ExtractorError("Unable to extract title", false, "",
                                 video_id);
        rutube_set_value(out, "title", title);

        const Value* description = rutube_get(video, "description");
        rutube_set_value(out, "description", description);
        rutube_set_value(out, "thumbnail",
                         rutube_get(video, "thumbnail_url"));

        std::optional<long long> duration;
        if (const Value* d = rutube_get(video, "duration"))
            duration = int_or_none(*d);
        rutube_set_ll(out, "duration", duration);

        // try_get(video, lambda x: x['author']['name'/'id'])
        rutube_set_value(out, "uploader",
                         rutube_path(video, {"author", "name"}));
        if (const Value* uid = rutube_path(video, {"author", "id"});
            uid && uid->truthy()) {
            rutube_set_str(out, "uploader_id", str_or_none(*uid));
        }

        // unified_timestamp: non-string input is None upstream.
        if (auto created = rutube_str(video, "created_ts"))
            rutube_set_ll(out, "timestamp", unified_timestamp(*created));

        if (const Value* category =
                rutube_path(video, {"category", "name"});
            category && category->truthy()) {
            out.set("categories",
                    Value::array({category->deep_copy()}));
        }

        // age_limit: 18 if is_adult is True else 0, when not None.
        // (Identity check upstream: 1 / "true" give 0, not 18.)
        if (const Value* adult = rutube_get(video, "is_adult");
            adult && !adult->is_null()) {
            out.set("age_limit",
                    Value(adult->is_bool() && adult->as_bool() ? 18 : 0));
        }

        if (const Value* hits = rutube_get(video, "hits"))
            rutube_set_ll(out, "view_count", int_or_none(*hits));
        if (const Value* cc = rutube_get(video, "comments_count"))
            rutube_set_ll(out, "comment_count", int_or_none(*cc));
        if (const Value* live = rutube_get(video, "is_livestream")) {
            if (auto b = bool_or_none(*live))
                out.set("is_live", Value(*b));
        }

        // _extract_chapters_from_description(description, duration);
        // None upstream when duration is falsy -> dropped here.
        std::string desc_str =
            description && description->is_string()
                ? description->as_string()
                : std::string();
        std::optional<double> dur_d;
        if (duration && *duration != 0)
            dur_d = static_cast<double>(*duration);
        if (auto chapters = extract_chapters_from_description(
                desc_str, dur_d, ctx.warn)) {
            out.set("chapters", *chapters);
        }
        return out;
    }

    // Python _download_and_extract_info.
    static Value download_and_extract_info(
        ExtractContext& ctx, const std::string& video_id,
        const std::map<std::string, std::string>& query) {
        return extract_info(ctx,
                            download_api_info(ctx, video_id, query),
                            video_id);
    }

    // Python _download_api_options. Deviation: geo verification
    // headers are not sent (no cookie/geo support in ctx).
    static Value download_api_options(
        ExtractContext& ctx, const std::string& video_id,
        std::map<std::string, std::string> query) {
        query["format"] = "json";
        query["no_404"] = "true";
        auto resp = ctx.json(
            "https://rutube.ru/api/play/options/" + video_id + "/",
            video_id, true,
            std::string("Unable to download options JSON"), query);
        if (!resp || !resp->is_object())
            throw ExtractorError("Unable to download options JSON",
                                 false, "", video_id);
        // traverse_obj(resp, ('detail', 'type')) == 'blocking_rule'
        if (auto type = rutube_path(*resp, {"detail", "type"});
            type && type->is_string() &&
            type->as_string() == "blocking_rule") {
            // traverse_obj(resp, ('detail', 'languages', ..., 'title',
            // {str}, any)): first string title among the language
            // entries (list items or dict values).
            std::optional<std::string> title;
            if (const Value* langs =
                    rutube_path(*resp, {"detail", "languages"})) {
                std::vector<const Value*> items;
                if (langs->is_array()) {
                    for (const auto& e : langs->as_array())
                        items.push_back(&e);
                } else if (langs->is_object()) {
                    for (const auto& kv : langs->as_object())
                        items.push_back(&kv.second);
                }
                for (const Value* e : items) {
                    if (auto t = rutube_str(*e, "title")) {
                        title = t;
                        break;
                    }
                }
            }
            throw ExtractorError(
                title.value_or(
                    "Request is blocked for unknown reasons"),
                true, "", video_id);
        }
        return *resp;
    }

    // Python _extract_formats_and_subtitles.
    static std::pair<std::vector<Value>, Value>
    extract_formats_and_subtitles(ExtractContext& ctx,
                                  const Value& options,
                                  const std::string& video_id) {
        std::vector<Value> formats;
        Value subtitles = Value::object({});

        // options['video_balancer'].items() (insertion order kept).
        const Value* balancer = rutube_get(options, "video_balancer");
        if (!balancer || !balancer->is_object())
            throw ExtractorError("Unable to extract video balancer",
                                 false, "", video_id);
        for (const auto& kv : balancer->as_object()) {
            const std::string& format_id = kv.first;
            if (!kv.second.is_string()) continue;  // upstream crashes
            const std::string& format_url = kv.second.as_string();
            std::optional<std::string> ext = determine_ext(format_url);
            if (ext && *ext == "m3u8") {
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.m3u8_id = format_id;
                opts.fatal = false;
                auto res = ctx.m3u8_formats_and_subtitles(
                    format_url, video_id, opts);
                formats.insert(formats.end(), res.first.begin(),
                               res.first.end());
                subtitles = merge_subtitles({res.second}, subtitles);
            } else if (ext && *ext == "f4m") {
                ManifestOpts opts;
                opts.f4m_id = format_id;
                opts.fatal = false;
                auto fmts =
                    ctx.f4m_formats(format_url, video_id, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
            } else {
                formats.push_back(Value::object(
                    {{"url", Value(format_url)},
                     {"format_id", Value(format_id)}}));
            }
        }

        // traverse_obj(options, ('live_streams', 'hls', ..., 'url',
        // {url_or_none}))
        if (const Value* hls =
                rutube_path(options, {"live_streams", "hls"});
            hls && hls->is_array()) {
            for (const auto& entry : hls->as_array()) {
                auto raw = rutube_str(entry, "url");
                if (!raw) continue;
                auto hls_url = url_or_none(*raw);
                if (!hls_url) continue;
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.m3u8_id = "hls";
                opts.fatal = false;
                auto res = ctx.m3u8_formats_and_subtitles(
                    *hls_url, video_id, opts);
                formats.insert(formats.end(), res.first.begin(),
                               res.first.end());
                subtitles = merge_subtitles({res.second}, subtitles);
            }
        }

        // Captions: traverse_obj(options, ('captions', ..., {
        //   'id': 'code', 'url': 'file',
        //   'name': ('langTitle', {str})}, all,
        //   {subs_list_to_dict(lang='ru')}))
        Value caption_subs = Value::object({});
        if (const Value* captions = rutube_get(options, "captions");
            captions && captions->is_array()) {
            for (const auto& cap : captions->as_array()) {
                if (!cap.is_object()) continue;
                // subs_list_to_dict drops entries without a valid
                // url (and no 'data', which traverse never sets).
                auto file = rutube_str(cap, "file");
                if (!file || !url_or_none(*file)) continue;
                Value sub = Value::object({{"url", Value(*file)}});
                rutube_set_str(sub, "name",
                               rutube_str(cap, "langTitle"));
                // 'id' (from 'code') is popped by subs_list_to_dict
                // and used as the language key; non-string/empty
                // falls back to lang='ru'.
                std::string lang = "ru";
                if (auto code = rutube_str(cap, "code");
                    code && !code->empty())
                    lang = *code;
                Value* bucket = caption_subs.find(lang);
                if (!bucket) {
                    caption_subs.set(lang, Value::array({}));
                    bucket = caption_subs.find(lang);
                }
                bucket->as_array().push_back(sub);
            }
        }
        subtitles = merge_subtitles({caption_subs}, subtitles);
        return {formats, subtitles};
    }

    // Python _download_and_extract_formats_and_subtitles.
    static std::pair<std::vector<Value>, Value>
    download_and_extract_formats_and_subtitles(
        ExtractContext& ctx, const std::string& video_id,
        const std::map<std::string, std::string>& query) {
        return extract_formats_and_subtitles(
            ctx, download_api_options(ctx, video_id, query), video_id);
    }
};

Value rutube_formats_array(const std::vector<Value>& formats) {
    Value arr = Value::array({});
    for (const auto& f : formats) arr.as_array().push_back(f);
    return arr;
}

// ---- RutubeIE ----
// Deviation: _EMBED_REGEX not ported (see header).
class RutubeIE : public InfoExtractor, public RutubeBase {
public:
    std::string ie_key() const override { return "Rutube"; }
    std::string valid_url() const override {
        return R"RE(https?://rutube\.ru/(?:(?:live/)?video(?:/private)?|(?:play/)?embed)/(?P<id>[\da-z]{32}))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto query = rutube_query_map(url);
        Value info = download_and_extract_info(ctx, video_id, query);
        auto fmts_subs = download_and_extract_formats_and_subtitles(
            ctx, video_id, query);
        info.set("formats", rutube_formats_array(fmts_subs.first));
        info.set("subtitles", fmts_subs.second);
        return info;
    }
};

// ---- RutubeEmbedIE ----
class RutubeEmbedIE : public InfoExtractor, public RutubeBase {
public:
    std::string ie_key() const override { return "RutubeEmbed"; }
    std::string valid_url() const override {
        return R"RE(https?://rutube\.ru/(?:video|play)/embed/(?P<id>[0-9]+)(?:[?#/]|$))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string embed_id = match_id(url).value_or("");
        // Query may contain private videos token and should be
        // passed to API requests (see #19163).
        auto query = rutube_query_map(url);
        Value options = download_api_options(ctx, embed_id, query);
        // options['effective_video']
        const Value* effective = rutube_get(options, "effective_video");
        std::optional<std::string> video_id;
        if (effective) video_id = str_or_none(*effective);
        if (!video_id || video_id->empty())
            throw ExtractorError("Unable to extract effective video",
                                 false, "", embed_id);
        auto fmts_subs = extract_formats_and_subtitles(ctx, options,
                                                       *video_id);
        Value info = download_and_extract_info(ctx, *video_id, query);
        info.set("extractor_key", Value("Rutube"));
        info.set("formats", rutube_formats_array(fmts_subs.first));
        info.set("subtitles", fmts_subs.second);
        return info;
    }
};

// ---- RutubePlaylistBaseIE (plain struct, not registered) ----
// Eager pagination (see header). Subclasses supply the page URL
// template (Python _PAGE_TEMPLATE / _next_page_url) as a callable
// (playlist_id, page_num) -> url.
struct RutubePlaylistBase : public RutubeBase {
    using PageUrlFn = std::function<std::string(const std::string&,
                                                long long)>;

    // Python _entries (eager) + _extract_playlist.
    static Value extract_playlist(
        ExtractContext& ctx, const std::string& playlist_id,
        const PageUrlFn& page_url,
        const std::optional<std::string>& playlist_name = std::nullopt) {
        Value entries = Value::array({});
        std::optional<std::string> next_page_url;
        // Safety cap only; upstream iterates until has_next/next
        // runs out (see header deviation note).
        const long long kMaxPages = 1000;
        for (long long pagenum = 1;; ++pagenum) {
            if (pagenum > kMaxPages) {
                if (ctx.warn)
                    ctx.warn("Rutube playlist page cap reached for " +
                             playlist_id);
                break;
            }
            std::string url = next_page_url
                                  ? *next_page_url
                                  : page_url(playlist_id, pagenum);
            auto page = ctx.json(
                url, playlist_id, true,
                std::string("Downloading page ") +
                    std::to_string(pagenum));
            if (!page || !page->is_object())
                throw ExtractorError("Unable to download playlist page",
                                     false, "", playlist_id);
            const Value* results = rutube_get(*page, "results");
            if (!results || !results->is_array() ||
                results->as_array().empty())
                break;
            for (const auto& result : results->as_array()) {
                if (!result.is_object()) continue;  // upstream crashes
                auto raw_url = rutube_str(result, "video_url");
                if (!raw_url) continue;
                auto video_url = url_or_none(*raw_url);
                if (!video_url) continue;
                Value entry;
                try {
                    entry = extract_info(ctx, result, std::nullopt,
                                         false);
                } catch (const ExtractorError&) {
                    // Deviation: upstream KeyErrors on a missing
                    // 'id' and loses the whole playlist.
                    if (ctx.warn)
                        ctx.warn(
                            "Skipping Rutube playlist entry without id");
                    continue;
                }
                entry.set("_type", Value("url"));
                entry.set("url", Value(*video_url));
                entry.set("ie_key", Value("Rutube"));
                entries.as_array().push_back(entry);
            }
            next_page_url = rutube_str(*page, "next");
            const Value* has_next = rutube_get(*page, "has_next");
            if (!next_page_url || next_page_url->empty() ||
                !has_next || !has_next->truthy())
                break;
        }
        return playlist_result(entries, playlist_id, playlist_name);
    }

    // Python RutubePlaylistBaseIE._real_extract for the simple
    // template-only subclasses.
    static Value extract_by_template(
        ExtractContext& ctx, const std::string& playlist_id,
        const std::string& page_template) {
        // page_template holds two %s: playlist_id, page_num.
        return extract_playlist(
            ctx, playlist_id,
            [page_template](const std::string& id, long long page) {
                std::string out;
                size_t pos = 0;
                int which = 0;
                while (pos < page_template.size()) {
                    size_t hit = page_template.find("%s", pos);
                    if (hit == std::string::npos) {
                        out += page_template.substr(pos);
                        break;
                    }
                    out += page_template.substr(pos, hit - pos);
                    out += which++ == 0 ? id : std::to_string(page);
                    pos = hit + 2;
                }
                return out;
            });
    }
};

// ---- RutubeTagsIE ----
class RutubeTagsIE : public InfoExtractor, public RutubePlaylistBase {
public:
    std::string ie_key() const override { return "RutubeTags"; }
    std::string valid_url() const override {
        return R"RE(https?://rutube\.ru/tags/video/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return extract_by_template(
            ctx, match_id(url).value_or(""),
            "https://rutube.ru/api/tags/video/%s/?page=%s&format=json");
    }
};

// ---- RutubeMovieIE ----
class RutubeMovieIE : public InfoExtractor, public RutubePlaylistBase {
public:
    std::string ie_key() const override { return "RutubeMovie"; }
    std::string valid_url() const override {
        return R"RE(https?://rutube\.ru/metainfo/tv/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string movie_id = match_id(url).value_or("");
        auto movie = ctx.json(
            "https://rutube.ru/api/metainfo/tv/" + movie_id +
                "/?format=json",
            movie_id, true, std::string("Downloading movie JSON"));
        if (!movie || !movie->is_object())
            throw ExtractorError("Unable to download movie JSON", false,
                                 "", movie_id);
        // _extract_playlist(movie_id, playlist_name=movie.get('name'))
        return extract_playlist(
            ctx, movie_id,
            [](const std::string& id, long long page) {
                return "https://rutube.ru/api/metainfo/tv/" + id +
                       "/video?page=" + std::to_string(page) +
                       "&format=json";
            },
            rutube_str(*movie, "name"));
    }
};

// ---- RutubePersonIE ----
class RutubePersonIE : public InfoExtractor, public RutubePlaylistBase {
public:
    std::string ie_key() const override { return "RutubePerson"; }
    std::string valid_url() const override {
        return R"RE(https?://rutube\.ru/video/person/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return extract_by_template(
            ctx, match_id(url).value_or(""),
            "https://rutube.ru/api/video/person/%s/?page=%s&format=json");
    }
};

// ---- RutubePlaylistIE ----
class RutubePlaylistIE : public InfoExtractor,
                         public RutubePlaylistBase {
public:
    std::string ie_key() const override { return "RutubePlaylist"; }
    std::string valid_url() const override {
        return R"RE(https?://rutube\.ru/plst/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return extract_by_template(
            ctx, match_id(url).value_or(""),
            "https://rutube.ru/api/playlist/custom/%s/videos?page=%s"
            "&format=json");
    }
};

// ---- RutubeChannelIE ----
class RutubeChannelIE : public InfoExtractor,
                        public RutubePlaylistBase {
public:
    std::string ie_key() const override { return "RutubeChannel"; }
    std::string valid_url() const override {
        return R"RE(https?://rutube\.ru/(?:channel/(?P<id>\d+)|u/(?P<slug>\w+))(?:/(?P<section>videos|shorts|playlists))?)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        auto group = [&groups](const char* key)
            -> std::optional<std::string> {
            auto it = groups.find(key);
            if (it == groups.end() || it->second.empty())
                return std::nullopt;
            return it->second;
        };
        std::optional<std::string> playlist_id = group("id");
        std::optional<std::string> slug = group("slug");
        std::optional<std::string> section = group("section");
        if (section && *section == "playlists")
            throw UnsupportedError(url);
        if (slug) {
            auto webpage = ctx.webpage(url, *slug);
            if (!webpage)
                throw ExtractorError("Unable to download webpage",
                                     false, "", *slug);
            // _search_json(r'window\.reduxState\s*=', webpage,
            // 'redux state', slug, transform_source=js_to_json)
            Value redux_state = search_json(
                R"RE(window\.reduxState\s*=)RE", *webpage,
                "redux state", *slug, "", R"({(?s:.+)})", true,
                std::nullopt,
                [](const std::string& s) { return js_to_json(s); },
                ctx.warn);
            // traverse_obj(redux_state, ('api', 'queries',
            //   lambda k, _: k.startswith('channelIdBySlug'),
            //   'data', 'channel_id', {int}, {str_or_none}, any))
            playlist_id = std::nullopt;
            if (const Value* queries =
                    rutube_path(redux_state, {"api", "queries"});
                queries && queries->is_object()) {
                const std::string prefix = "channelIdBySlug";
                for (const auto& kv : queries->as_object()) {
                    if (kv.first.rfind(prefix, 0) != 0) continue;
                    const Value* channel_id =
                        rutube_path(kv.second, {"data", "channel_id"});
                    if (!channel_id) continue;
                    if (auto as_int = int_or_none(*channel_id)) {
                        playlist_id = std::to_string(*as_int);
                        break;
                    }
                }
            }
            if (!playlist_id)
                throw ExtractorError("Unable to extract channel id",
                                     false, "", *slug);
        }
        if (!playlist_id)
            throw ExtractorError("Unable to extract channel id", false,
                                 "", url);
        // _next_page_url: origin__type by section.
        std::string origin_type;
        if (section && *section == "videos")
            origin_type = "rtb,rst,ifrm,rspa";
        else if (section && *section == "shorts")
            origin_type = "rshorts";
        Value playlist = extract_playlist(
            ctx, *playlist_id,
            [origin_type](const std::string& id, long long page) {
                return "https://rutube.ru/api/video/person/" + id +
                       "/?page=" + std::to_string(page) +
                       "&format=json&origin__type=" + origin_type;
            });
        if (section)
            playlist.set("id",
                         Value(*playlist_id + "_" + *section));
        return playlist;
    }
};

}  // namespace

// Registration order: upstream file order. Load-bearing only for
// Rutube before RutubeEmbed (32-digit play/embed id matches both;
// see header). All other rutube.ru patterns are disjoint.
void register_rutube_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<RutubeIE>());
    out.push_back(std::make_shared<RutubeEmbedIE>());
    out.push_back(std::make_shared<RutubeTagsIE>());
    out.push_back(std::make_shared<RutubeMovieIE>());
    out.push_back(std::make_shared<RutubePersonIE>());
    out.push_back(std::make_shared<RutubePlaylistIE>());
    out.push_back(std::make_shared<RutubeChannelIE>());
}

// ===== weverse =====
// Site extractors, group 38 (draft portion): Weverse (weverse.py).
// See extractor_base.hpp / extractors_group36.cpp for the conventions.
// Deviations from Python are noted inline and in the header block
// below. No hardcoded secret/credential values are transcribed
// (group28/36 precedent): the API signing key is a placeholder and
// the OAuth app secret is not transcribed at all (login not ported).
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into
// extractors_group38.cpp inside `namespace ytdlp { namespace { ... } }`
// and calling register_weverse_extractors() from
// register_group38_extractors(). It includes only public helper
// headers; no core/shared files were edited for this draft.
//
// Classes (all 6 registered upstream classes):
//   Weverse, WeverseMedia, WeverseMoment, WeverseLiveTab,
//   WeverseMediaTab, WeverseLive.
// WeverseBaseIE / WeverseTabBaseIE are plain structs (not
// registered), following the group32/34/36 base-struct precedent;
// concrete classes inherit InfoExtractor + the base struct.
//
// Login/auth: NOT ported. Upstream _perform_login / OAuth refresh /
// cookie tokens / _get_authorization_header / 401-retry / 403
// login_required mapping have no counterpart in the injected-fetcher
// model (no cookie jar, no HTTP status). Consequences, deliberately:
//   - _call_post_api always takes the logged-out '/preview' path.
//   - No Authorization header is ever sent; _call_api makes a single
//     attempt (upstream retries once after a 401 token refresh).
//   - _device_id is a fresh random uuid4 per process instead of the
//     we2_device_id cookie value (upstream falls back to uuid4 too).
//   - X-ACC-APP-SECRET (OAuth header) is not transcribed; the whole
//     accountapi.weverse.io flow is absent.
// Secrets: upstream _SIGNING_KEY (HMAC-SHA1 key for wmd) is replaced
// by kWeversePlaceholderSigningKey below, so the wmd signature is
// well-formed but a real server will reject it. The appId query
// value is a public app identifier sent by every web client (like
// the public pids kept in group36), so it is kept as upstream.
// serviceId default '2070' is likewise a public identifier.
//
// Other deviations (also noted inline):
//   - suitable() is non-virtual and PyRegex has no lookaround, but
//     none of the six upstream patterns uses lookaround, so all
//     patterns are verbatim except (?:[?#]|$) -> (?:$|[?#])
//     (group36 precedent). The patterns are mutually disjoint
//     (specific /live/<id>, /media/<id>, /moment/.../post/<id>,
//     tab roots, then the bare-channel WeverseLive root), so
//     registration order is not load-bearing; upstream file order is
//     kept anyway, with WeverseLive last so a future loosening of
//     its pattern cannot shadow the specific extractors.
//   - Pagination (tabs) is eager: all pages are fetched during
//     real_extract instead of lazily via a generator. A repeated
//     'after' cursor breaks the loop (upstream would loop forever).
//   - Null-valued keys Python would emit are dropped (title,
//     description, uploader, thumbnail, duration, timestamps,
//     counts, format width/height/vbr/abr/filesize/format_id, ...);
//     'formats', 'subtitles' and 'automatic_captions' are always
//     present where upstream sets them, and subtitle entries keep
//     'name' even when empty (upstream join_nonempty returns '').
//   - Python KeyError paths (missing extension.video.videoId,
//     lipPlayback, inKey, playInfo, communityId, caption source,
//     ...) become ExtractorError or skipped entries instead of
//     crashing.
//   - Query-parameter order in signed/extra-param URLs follows
//     std::map (alphabetical) where Python dicts keep insertion
//     order; values are identical.
//   - raise_no_formats/report_drm honour ignore_no_formats_error /
//     wait_for_video params when expected=True, as upstream.

namespace {

// Placeholder for upstream WeverseBaseIE._SIGNING_KEY (see header).
// Deliberately not a real credential: real API servers will reject
// the resulting wmd signature.
const char* kWeversePlaceholderSigningKey =
    "PLACEHOLDER_WEVVERSE_SIGNING_KEY";
// Public app identifier (upstream _call_api appId query value).
const char* kWeverseAppId = "be4d79eb8fc7bd008ee82c8ec4ff6fd4";

// ---- small Value helpers (wv38_-prefixed) ----

const Value* wv38_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> wv38_str(const Value& v,
                                    const std::string& key) {
    const Value* f = wv38_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python str(value) for ids that may be numeric (communityId, postId).
std::optional<std::string> wv38_str_or_num(const Value& v,
                                           const std::string& key) {
    const Value* f = wv38_get(v, key);
    if (!f || f->is_null()) return std::nullopt;
    return str_or_none(*f);
}
const Value* wv38_path(const Value& v,
                       const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = wv38_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
std::optional<std::string> wv38_path_str(
    const Value& v, const std::vector<std::string>& keys) {
    const Value* f = wv38_path(v, keys);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
std::optional<std::string> wv38_path_str_or_num(
    const Value& v, const std::vector<std::string>& keys) {
    const Value* f = wv38_path(v, keys);
    if (!f || f->is_null()) return std::nullopt;
    return str_or_none(*f);
}
bool wv38_truthy(const Value& v, const std::string& key) {
    const Value* f = wv38_get(v, key);
    return f && f->truthy();
}
void wv38_set_str(Value& out, const std::string& key,
                  const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void wv38_set_ll(Value& out, const std::string& key,
                 const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
void wv38_set_double(Value& out, const std::string& key,
                     const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
void wv38_merge(Value& out, const Value& extra) {
    if (!extra.is_object()) return;
    for (const auto& [k, v] : extra.as_object()) out.set(k, v);
}
std::string wv38_lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::optional<long long> wv38_int_field(const Value& v,
                                        const std::string& key,
                                        double scale = 1) {
    const Value* f = wv38_get(v, key);
    if (!f) return std::nullopt;
    return int_or_none(*f, scale);
}
std::optional<long long> wv38_path_int(
    const Value& v, const std::vector<std::string>& keys,
    double scale = 1) {
    const Value* f = wv38_path(v, keys);
    if (!f) return std::nullopt;
    return int_or_none(*f, scale);
}
std::optional<double> wv38_path_float(
    const Value& v, const std::vector<std::string>& keys) {
    const Value* f = wv38_path(v, keys);
    if (!f) return std::nullopt;
    return float_or_none(*f);
}
bool wv38_param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* v = wv38_get(ctx.params, key);
    return v && v->truthy();
}
// Python raise_no_formats(msg, expected, video_id): the ignore
// params only apply when expected is True.
void wv38_raise_no_formats(ExtractContext& ctx, const std::string& msg,
                           const std::string& video_id,
                           bool expected = true) {
    if (expected && (wv38_param_truthy(ctx, "ignore_no_formats_error") ||
                     wv38_param_truthy(ctx, "wait_for_video"))) {
        if (ctx.warn) ctx.warn(msg);
        return;
    }
    throw ExtractorError(msg, expected, "", video_id);
}
// Python report_drm(video_id).
void wv38_report_drm(ExtractContext& ctx, const std::string& video_id) {
    wv38_raise_no_formats(ctx, "This video is DRM protected", video_id);
}
long long wv38_now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}
// Python base64.b64encode(digest).decode()
std::string wv38_b64encode(const unsigned char* data, size_t size) {
    static const char* kTable =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < size; i += 3) {
        unsigned int n = data[i] << 16;
        int rem = static_cast<int>(size - i);
        if (rem > 1) n |= data[i + 1] << 8;
        if (rem > 2) n |= data[i + 2];
        out += kTable[(n >> 18) & 63];
        out += kTable[(n >> 12) & 63];
        out += rem > 1 ? kTable[(n >> 6) & 63] : '=';
        out += rem > 2 ? kTable[n & 63] : '=';
    }
    return out;
}
// Python base64.b64encode(hmac.HMAC(key, msg, hashlib.sha1).digest())
std::string wv38_hmac_sha1_b64(const std::string& key,
                               const std::string& msg) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    HMAC(EVP_sha1(), key.data(), static_cast<int>(key.size()),
         reinterpret_cast<const unsigned char*>(msg.data()), msg.size(),
         digest, &len);
    return wv38_b64encode(digest, len);
}
// Python urllib.parse.urlencode(query) for the extra segment params.
std::string wv38_urlencode(
    const std::map<std::string, std::string>& query) {
    std::string out;
    for (const auto& [k, v] : query) {
        if (!out.empty()) out += '&';
        out += url_quote_plus(k) + '=' + url_quote_plus(v);
    }
    return out;
}

// ---- WeverseBaseIE (plain struct, not registered) ----

struct WeverseBase {
    // Python _API_HEADERS.
    static std::map<std::string, std::string> api_headers() {
        return {{"Accept", "application/json"},
                {"Origin", "https://weverse.io"},
                {"Referer", "https://weverse.io/"}};
    }
    // Python _device_id: cookie value or uuid4. No cookie jar in the
    // injected model, so a fresh uuid4 per process (see header).
    static const std::string& device_id() {
        static const std::string id = random_uuidv4();
        return id;
    }

    // Python _call_api(ep, video_id, data=None, note=...). Single
    // attempt, no Authorization header (login not ported).
    static Value call_api(ExtractContext& ctx, const std::string& ep,
                          const std::string& video_id,
                          const std::optional<std::string>& data =
                              std::nullopt,
                          const std::string& note =
                              "Downloading API JSON") {
        std::string api_path = update_url_query(
            ep, {{"appId", {kWeverseAppId}},
                 {"language", {"en"}},
                 {"os", {"WEB"}},
                 {"platform", {"WEB"}},
                 {"wpf", {"pc"}}});
        long long wmsgpad = wv38_now_ms();
        // Python: f'{api_path[:255]}{wmsgpad}' signed with the
        // (placeholder) signing key.
        std::string wmd = wv38_hmac_sha1_b64(
            kWeversePlaceholderSigningKey,
            api_path.substr(0, 255) + std::to_string(wmsgpad));
        auto headers = api_headers();
        headers["WEV-device-Id"] = device_id();
        if (data) headers["Content-Type"] = "application/json";
        auto resp = download_json(
            ctx.fetch,
            "https://global.apis.naver.com/weverse/wevweb" + api_path,
            video_id, note, true, data, headers,
            {{"wmsgpad", std::to_string(wmsgpad)}, {"wmd", wmd}},
            nullptr, ctx.warn);
        if (!resp)
            throw ExtractorError("Unable to download API JSON", false,
                                 "", video_id);
        return *resp;
    }

    // Python _call_post_api: logged-out '/preview' path always.
    static Value call_post_api(ExtractContext& ctx,
                               const std::string& video_id) {
        return call_api(ctx,
                        "/post/v1.0/post-" + video_id +
                            "/preview?fieldSet=postV1",
                        video_id);
    }

    // Python _get_community_id(channel): str(...['communityId']).
    static std::string get_community_id(ExtractContext& ctx,
                                        const std::string& channel) {
        Value resp = call_api(
            ctx,
            "/community/v1.0/communityIdUrlPathByUrlPathArtistCode"
            "?keyword=" +
                channel,
            channel, std::nullopt, "Fetching community ID");
        auto id = wv38_str_or_num(resp, "communityId");
        if (!id)
            throw ExtractorError("Unable to extract community ID",
                                 false, "", channel);
        return *id;
    }

    // Python _get_formats(data, video_id).
    static std::vector<Value> get_formats(ExtractContext& ctx,
                                          const Value& data,
                                          const std::string& video_id) {
        std::vector<Value> formats;
        // traverse_obj(data, ('videos', 'list', lambda _, v:
        // url_or_none(v['source']), {...}))
        const Value* videos = wv38_path(data, {"videos", "list"});
        if (videos && videos->is_array()) {
            for (const auto& video : videos->as_array()) {
                auto source = wv38_str(video, "source");
                if (!source || !url_or_none(*source)) continue;
                Value fmt = Value::object({});
                fmt.set("url", Value(*source));
                wv38_set_ll(fmt, "width",
                            wv38_path_int(video,
                                          {"encodingOption", "width"}));
                wv38_set_ll(fmt, "height",
                            wv38_path_int(video,
                                          {"encodingOption", "height"}));
                // 'vcodec': 'type' (copied as-is when present).
                if (const Value* type = wv38_get(video, "type");
                    type && !type->is_null())
                    fmt.set("vcodec", *type);
                wv38_set_ll(fmt, "vbr",
                            wv38_path_int(video, {"bitrate", "video"}));
                wv38_set_ll(fmt, "abr",
                            wv38_path_int(video, {"bitrate", "audio"}));
                wv38_set_ll(fmt, "filesize",
                            wv38_int_field(video, "size"));
                wv38_set_str(fmt, "format_id",
                             wv38_path_str_or_num(
                                 video, {"encodingOption", "id"}));
                formats.push_back(fmt);
            }
        }
        // traverse_obj(data, ('streams', lambda _, v:
        // v['type'] == 'HLS' and url_or_none(v['source'])))
        const Value* streams = wv38_get(data, "streams");
        if (streams && streams->is_array()) {
            for (const auto& stream : streams->as_array()) {
                if (wv38_str(stream, "type") !=
                    std::optional<std::string>("HLS"))
                    continue;
                auto source = wv38_str(stream, "source");
                if (!source || !url_or_none(*source)) continue;
                std::map<std::string, std::string> query;
                if (const Value* keys = wv38_get(stream, "keys");
                    keys && keys->is_array()) {
                    for (const auto& param : keys->as_array()) {
                        if (wv38_str(param, "type") !=
                            std::optional<std::string>("param"))
                            continue;
                        auto name = wv38_str(param, "name");
                        if (!name || name->empty()) continue;
                        query[*name] =
                            wv38_str_or_num(param, "value").value_or("");
                    }
                }
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.m3u8_id = "hls";
                opts.fatal = false;
                auto fmts = extract_m3u8_formats(
                    ctx.fetch, *source, video_id, opts, std::nullopt,
                    std::nullopt, {}, query, ctx.warn);
                if (!query.empty()) {
                    std::map<std::string, std::vector<std::string>>
                        query_update;
                    for (const auto& [k, v] : query)
                        query_update[k] = {v};
                    std::string extra = wv38_urlencode(query);
                    for (auto& fmt : fmts) {
                        if (auto url = wv38_str(fmt, "url"))
                            fmt.set("url",
                                    Value(update_url_query(
                                        *url, query_update)));
                        fmt.set("extra_param_to_segment_url",
                                Value(extra));
                    }
                }
                formats.insert(formats.end(), fmts.begin(), fmts.end());
            }
        }
        return formats;
    }

    // Python _extract_subtitles(play_info).
    static Value extract_subtitles(const Value& play_info) {
        Value subtitles = Value::object({});
        Value automatic = Value::object({});
        std::map<std::string, int> fan_counters;
        const Value* captions = wv38_path(play_info, {"captions", "list"});
        if (captions && captions->is_array()) {
            for (const auto& caption : captions->as_array()) {
                auto source = wv38_str(caption, "source");
                if (!source || source->empty()) continue;
                auto caption_type = wv38_str(caption, "type");
                Value& tracks =
                    (caption_type &&
                     *caption_type == "auto")
                        ? automatic
                        : subtitles;
                // lang = locale or join_nonempty(language, country)
                //        or 'und'
                std::string lang =
                    wv38_str(caption, "locale").value_or("");
                if (lang.empty())
                    lang = join_nonempty(
                        {wv38_str_or_num(caption, "language"),
                         wv38_str_or_num(caption, "country")});
                if (lang.empty()) lang = "und";
                if (caption_type && *caption_type == "fan") {
                    int& next = fan_counters[lang];
                    if (next == 0) next = 1;
                    std::string candidate;
                    do {
                        candidate =
                            lang + "_fan" + std::to_string(next++);
                    } while (tracks.find(candidate));
                    lang = candidate;
                }
                // .ttml/.vtt sources expand to both extensions,
                // keeping any query/fragment (update_url path=...).
                std::vector<std::string> urls;
                std::string path = *source, suffix;
                size_t cut = path.find_first_of("?#");
                if (cut != std::string::npos) {
                    suffix = path.substr(cut);
                    path = path.substr(0, cut);
                }
                auto ends_with = [&](const std::string& ext) {
                    return path.size() >= ext.size() &&
                           path.compare(path.size() - ext.size(),
                                        ext.size(), ext) == 0;
                };
                if (ends_with(".ttml") || ends_with(".vtt")) {
                    std::string stem =
                        path.substr(0, path.rfind('.'));
                    urls = {stem + ".ttml" + suffix,
                            stem + ".vtt" + suffix};
                } else {
                    urls = {*source};
                }
                std::string name = join_nonempty(
                    {wv38_str_or_num(caption, "label"),
                     wv38_str_or_num(caption, "fanName")},
                    " - ");
                Value* track = tracks.find(lang);
                if (!track) {
                    tracks.set(lang, Value::array({}));
                    track = tracks.find(lang);
                }
                for (const auto& url : urls)
                    track->as_array().push_back(Value::object(
                        {{"url", Value(url)}, {"name", Value(name)}}));
            }
        }
        return Value::object({{"subtitles", subtitles},
                              {"automatic_captions", automatic}});
    }

    // Python _parse_post_meta(metadata).
    static Value parse_post_meta(const Value& metadata) {
        Value out = Value::object({});
        auto first_str =
            [&](const std::vector<std::vector<std::string>>& paths) {
                for (const auto& p : paths)
                    if (auto v = wv38_path_str(metadata, p)) return v;
                return std::optional<std::string>();
            };
        wv38_set_str(out, "title",
                     first_str({{"extension", "mediaInfo", "title"},
                                {"title"}}));
        wv38_set_str(out, "description",
                     first_str({{"extension", "mediaInfo", "body"},
                                {"body"}}));
        wv38_set_str(out, "uploader",
                     wv38_path_str(metadata,
                                   {"author", "profileName"}));
        wv38_set_str(out, "uploader_id",
                     wv38_path_str(metadata, {"author", "memberId"}));
        if (auto name = wv38_path_str(
                metadata, {"community", "communityName"}))
            out.set("creators",
                    Value::array({Value(*name)}));
        // (('community', 'author'), 'communityId', {str_or_none})
        auto channel_id = wv38_path_str_or_num(
            metadata, {"community", "communityId"});
        if (!channel_id)
            channel_id = wv38_path_str_or_num(
                metadata, {"author", "communityId"});
        wv38_set_str(out, "channel_id", channel_id);
        wv38_set_double(
            out, "duration",
            wv38_path_float(metadata,
                            {"extension", "video", "playTime"}));
        wv38_set_ll(out, "timestamp",
                    wv38_int_field(metadata, "publishedAt", 1000));
        wv38_set_ll(out, "release_timestamp",
                    wv38_path_int(metadata,
                                  {"extension", "video", "onAirStartAt"},
                                  1000));
        auto thumbnail = wv38_path_str(
            metadata, {"extension", "mediaInfo", "thumbnail", "url"});
        if (!thumbnail)
            thumbnail = wv38_path_str(
                metadata, {"extension", "video", "thumb"});
        if (thumbnail && url_or_none(*thumbnail))
            out.set("thumbnail", Value(*thumbnail));
        wv38_set_ll(out, "view_count",
                    wv38_path_int(metadata,
                                  {"extension", "video", "playCount"}));
        wv38_set_ll(out, "like_count",
                    wv38_path_int(metadata,
                                  {"extension", "video", "likeCount"}));
        wv38_set_ll(out, "comment_count",
                    wv38_int_field(metadata, "commentCount"));
        return out;
    }

    // Python _extract_availability(data).
    static std::optional<std::string> extract_availability(
        const Value& data) {
        const Value* video = wv38_path(data, {"extension", "video"});
        auto bool_field = [&](const std::string& key) {
            std::optional<bool> result;
            if (video) {
                if (const Value* f = wv38_get(*video, key);
                    f && f->is_bool())
                    result = f->as_bool();
            }
            return result;
        };
        // _availability(needs_premium=paid,
        //               needs_subscription=membershipOnly,
        //               needs_auth=True)
        return availability(std::nullopt, bool_field("paid"),
                            bool_field("membershipOnly"), true,
                            std::nullopt);
    }

    // Python _extract_live_status(data).
    static std::string extract_live_status(const Value& data) {
        const Value* video = wv38_path(data, {"extension", "video"});
        Value empty = Value::object({});
        if (!video || !video->is_object()) video = &empty;
        if (wv38_str(*video, "type") ==
            std::optional<std::string>("LIVE")) {
            auto status = wv38_str(*video, "status");
            if (status) {
                if (*status == "ONAIR") return "is_live";
                if (*status == "DONE") return "post_live";
                if (*status == "STANDBY" || *status == "DELAY")
                    return "is_upcoming";
            }
            return "is_live";
        }
        return wv38_truthy(*video, "liveToVod") ? "was_live"
                                                : "not_live";
    }
};

// ---- WeverseIE (/live/<id>) ----

class WeverseIE : public InfoExtractor, public WeverseBase {
public:
    std::string ie_key() const override { return "Weverse"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.|m\.)?weverse\.io/(?P<artist>[^/?#]+)/live/(?P<id>[\d-]+))";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string channel = groups["artist"];
        std::string video_id = groups["id"];
        Value post = call_post_api(ctx, video_id);
        auto api_video_id = wv38_path_str_or_num(
            post, {"extension", "video", "videoId"});
        if (!api_video_id)
            throw ExtractorError("Unable to extract video ID", false,
                                 "", video_id);
        auto avail = extract_availability(post);
        std::string live_status = extract_live_status(post);
        Value video_info = Value::object({});
        std::vector<Value> formats;

        if (live_status == "is_upcoming") {
            wv38_raise_no_formats(ctx,
                                  "Livestream has not yet started",
                                  video_id);
        } else if (live_status == "is_live") {
            video_info = call_api(
                ctx,
                "/video/v1.3/lives/" + *api_video_id +
                    "/playInfo?preview.format=json&preview.version=v2",
                video_id, std::nullopt, "Downloading live JSON");
            auto lip = wv38_str(video_info, "lipPlayback");
            if (!lip)
                throw ExtractorError("Unable to extract lipPlayback",
                                     false, "", video_id);
            auto playback = parse_json_ie(*lip, video_id, nullptr, true,
                                          "", false, ctx.warn);
            std::optional<std::string> m3u8_url;
            if (playback) {
                if (const Value* media = wv38_get(*playback, "media");
                    media && media->is_array()) {
                    for (const auto& entry : media->as_array()) {
                        if (wv38_str(entry, "protocol") !=
                            std::optional<std::string>("HLS"))
                            continue;
                        auto path = wv38_str(entry, "path");
                        if (path && url_or_none(*path)) {
                            m3u8_url = path;
                            break;
                        }
                    }
                }
            }
            if (!m3u8_url)
                throw ExtractorError("Unable to extract HLS URL",
                                     false, "", video_id);
            // Live subtitles are not downloadable; upstream discards
            // them too (formats, _ = ..._and_subtitles).
            M3u8Opts opts;
            opts.ext = "mp4";
            opts.m3u8_id = "hls";
            opts.live = true;
            formats = ctx.m3u8_formats_and_subtitles(*m3u8_url,
                                                     video_id, opts)
                          .first;
        } else if (live_status == "post_live") {
            if (avail && (*avail == "premium_only" ||
                          *avail == "subscriber_only"))
                wv38_report_drm(ctx, video_id);
            wv38_raise_no_formats(
                ctx,
                "Livestream has ended and downloadable VOD is not "
                "available",
                video_id);
        } else {
            auto infra_video_id = wv38_path_str_or_num(
                post, {"extension", "video", "infraVideoId"});
            if (!infra_video_id)
                throw ExtractorError("Unable to extract infraVideoId",
                                     false, "", video_id);
            Value in_key_resp = call_api(
                ctx,
                "/video/v1.1/vod/" + *api_video_id +
                    "/inKey?preview=false",
                video_id, std::string("{}"),
                "Downloading VOD API key");
            auto in_key = wv38_str(in_key_resp, "inKey");
            if (!in_key)
                throw ExtractorError("Unable to extract inKey", false,
                                     "", video_id);
            auto sid = wv38_path_str_or_num(
                           post, {"extension", "video", "serviceId"})
                           .value_or("2070");
            auto vod = download_json(
                ctx.fetch,
                "https://global.apis.naver.com/rmcnmv/rmcnmv/vod/"
                "play/v2.0/" +
                    *infra_video_id,
                video_id, "Downloading VOD JSON", true, std::nullopt,
                {},
                {{"key", *in_key},
                 {"sid", sid},
                 {"pid", random_uuidv4()},
                 {"nonce", std::to_string(wv38_now_ms())},
                 {"devt", "html5_pc"},
                 {"prv", wv38_truthy(post, "membershipOnly") ? "Y"
                                                             : "N"},
                 {"aup", "N"},
                 {"stpb", "N"},
                 {"cpl", "en"},
                 {"env", "prod"},
                 {"lc", "en"},
                 {"adi", "[{\"adSystem\":\"null\"}]"},
                 {"adu", "/"}},
                nullptr, ctx.warn);
            if (!vod)
                throw ExtractorError("Unable to download VOD JSON",
                                     false, "", video_id);
            video_info = *vod;
            formats = get_formats(ctx, video_info, video_id);
            auto provider = wv38_path_str(
                video_info, {"meta", "provider", "name"});
            bool has_drm = provider &&
                           wv38_lower(*provider) == "drm";
            if (has_drm && !formats.empty()) {
                if (ctx.warn)
                    ctx.warn(
                        "Requested content is DRM-protected, only a "
                        "30-second preview is available");
            } else if (has_drm) {
                wv38_report_drm(ctx, video_id);
            }
        }

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("channel", Value(channel));
        out.set("channel_url",
                Value("https://weverse.io/" + channel));
        Value formats_arr = Value::array({});
        for (const auto& fmt : formats)
            formats_arr.as_array().push_back(fmt);
        out.set("formats", formats_arr);
        wv38_set_str(out, "availability", avail);
        out.set("live_status", Value(live_status));
        wv38_merge(out, parse_post_meta(post));
        wv38_merge(out, extract_subtitles(video_info));
        return out;
    }
};

// ---- WeverseMediaIE (/media/<id>) ----

class WeverseMediaIE : public InfoExtractor, public WeverseBase {
public:
    std::string ie_key() const override { return "WeverseMedia"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.|m\.)?weverse\.io/(?P<artist>[^/?#]+)/media/(?P<id>[\d-]+))";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string channel = groups["artist"];
        std::string video_id = groups["id"];
        Value post = call_post_api(ctx, video_id);
        auto media_type = wv38_path_str(
            post, {"extension", "mediaInfo", "mediaType"});
        if (media_type) media_type = wv38_lower(*media_type);
        auto youtube_id = wv38_path_str(
            post, {"extension", "youtube", "youtubeVideoId"});

        if (media_type && *media_type == "vod") {
            return url_result("https://weverse.io/" + channel +
                                  "/live/" + video_id,
                              std::string("Weverse"));
        } else if (media_type && *media_type == "youtube" &&
                   youtube_id) {
            // Upstream passes the bare YouTube id as the URL.
            return url_result(*youtube_id, std::string("Youtube"));
        } else if (media_type && *media_type == "image") {
            wv38_raise_no_formats(
                ctx, "No video content found in webpage", video_id,
                true);
            // Upstream falls through to the non-expected raise below
            // when ignore_no_formats_error swallowed the first one.
        } else if (media_type && !media_type->empty()) {
            throw ExtractorError("Unsupported media type \"" +
                                     *media_type + "\"",
                                 false, "", video_id);
        }
        wv38_raise_no_formats(ctx, "No video content found in webpage",
                              video_id, false);
        throw ExtractorError("No video content found in webpage",
                             false, "", video_id);  // unreachable
    }
};

// ---- WeverseMomentIE (/moment/<uid>/post/<id>) ----

class WeverseMomentIE : public InfoExtractor, public WeverseBase {
public:
    std::string ie_key() const override { return "WeverseMoment"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.|m\.)?weverse\.io/(?P<artist>[^/?#]+)/moment/(?P<uid>[\da-f]+)/post/(?P<id>[\d-]+))";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string channel = groups["artist"];
        std::string uploader_id = groups["uid"];
        std::string video_id = groups["id"];
        Value post = call_post_api(ctx, video_id);
        auto api_video_id = wv38_path_str_or_num(
            post, {"extension", "moment", "video", "videoId"});
        if (!api_video_id)
            throw ExtractorError("Unable to extract video ID", false,
                                 "", video_id);
        Value resp = call_api(
            ctx,
            "/cvideo/v1.0/cvideo-" + *api_video_id +
                "/playInfo?videoId=" + *api_video_id,
            video_id, std::nullopt, "Downloading moment JSON");
        const Value* play_info = wv38_get(resp, "playInfo");
        if (!play_info)
            throw ExtractorError("Unable to extract playInfo", false,
                                 "", video_id);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("channel", Value(channel));
        out.set("uploader_id", Value(uploader_id));
        Value formats_arr = Value::array({});
        for (const auto& fmt : get_formats(ctx, *play_info, video_id))
            formats_arr.as_array().push_back(fmt);
        out.set("formats", formats_arr);
        wv38_set_str(out, "availability",
                     extract_availability(post));

        // traverse_obj(post, {...}, get_all=False)
        auto title = wv38_path_str(post, {"extension", "moment", "body"});
        if (!title) title = wv38_str(post, "body");
        wv38_set_str(out, "title", title);
        wv38_set_str(out, "uploader",
                     wv38_path_str(post, {"author", "profileName"}));
        auto creator =
            wv38_path_str(post, {"community", "communityName"});
        if (!creator)
            creator = wv38_path_str(post, {"author", "communityName"});
        wv38_set_str(out, "creator", creator);
        auto channel_id = wv38_path_str_or_num(
            post, {"community", "communityId"});
        if (!channel_id)
            channel_id =
                wv38_path_str_or_num(post, {"author", "communityId"});
        wv38_set_str(out, "channel_id", channel_id);
        wv38_set_double(
            out, "duration",
            wv38_path_float(post, {"extension", "moment", "video",
                                   "uploadInfo", "playTime"}));
        wv38_set_ll(out, "timestamp",
                    wv38_int_field(post, "publishedAt", 1000));
        auto thumbnail = wv38_path_str(
            post, {"extension", "moment", "video", "uploadInfo",
                   "imageUrl"});
        if (thumbnail && url_or_none(*thumbnail))
            out.set("thumbnail", Value(*thumbnail));
        wv38_set_ll(out, "like_count",
                    wv38_int_field(post, "emotionCount"));
        wv38_set_ll(out, "comment_count",
                    wv38_int_field(post, "commentCount"));
        wv38_merge(out, extract_subtitles(*play_info));
        return out;
    }
};

// ---- WeverseTabBaseIE (plain struct, not registered) ----

struct WeverseTabBase : public WeverseBase {
    // Python _entries + _real_extract with _ENDPOINT/_PATH/_QUERY/
    // _RESULT_IE passed in. Pagination is eager (see header).
    static Value tab_extract(ExtractContext& ctx,
                             const std::string& channel,
                             const std::string& endpoint_template,
                             const std::string& path,
                             const std::map<std::string, std::string>&
                                 base_query,
                             const std::string& result_ie_key) {
        std::string channel_id = get_community_id(ctx, channel);
        std::string endpoint = endpoint_template;
        if (size_t pos = endpoint.find("%s"); pos != std::string::npos)
            endpoint.replace(pos, 2, channel_id);

        auto fetch_page = [&](const std::map<std::string, std::string>&
                                  query,
                              int page) {
            std::map<std::string, std::vector<std::string>> update;
            for (const auto& [k, v] : query) update[k] = {v};
            return call_api(ctx, update_url_query(endpoint, update),
                            channel, std::nullopt,
                            "Downloading " + path + " tab page " +
                                std::to_string(page));
        };

        Value first_page = fetch_page(base_query, 1);
        Value entries = Value::array({});
        std::map<std::string, std::string> query = base_query;
        std::set<std::string> seen_cursors;
        Value posts = first_page;
        for (int page = 1;; ++page) {
            if (const Value* data = wv38_get(posts, "data");
                data && data->is_array()) {
                for (const auto& post : data->as_array()) {
                    auto post_id = wv38_str_or_num(post, "postId");
                    if (!post_id || post_id->empty()) continue;
                    Value extra = parse_post_meta(post);
                    extra.set("channel", Value(channel));
                    extra.set("channel_url",
                               Value("https://weverse.io/" + channel));
                    wv38_set_str(extra, "availability",
                                 extract_availability(post));
                    extra.set("live_status",
                              Value(extract_live_status(post)));
                    entries.as_array().push_back(url_result(
                        "https://weverse.io/" + channel + "/" + path +
                            "/" + *post_id,
                        result_ie_key, post_id, std::nullopt, false,
                        extra));
                }
            }
            auto after = wv38_path_str(
                posts, {"paging", "nextParams", "after"});
            if (!after || after->empty()) break;
            // Deviation: a repeated cursor would loop forever
            // upstream; stop instead.
            if (!seen_cursors.insert(*after).second) break;
            query["after"] = *after;
            posts = fetch_page(query, page + 1);
        }

        // traverse_obj(first_page, ('data', ..., {
        //   'playlist_title': ('community', 'communityName', {str}),
        //   'thumbnail': ('author', 'profileImageUrl', {url_or_none})}),
        //   get_all=False): first data element. playlist_title is
        // passed as playlist_result's title argument (raw upstream
        // keeps the 'playlist_title' key until YoutubeDL renames it).
        std::optional<std::string> playlist_title;
        Value extra = Value::object({});
        if (const Value* data = wv38_get(first_page, "data");
            data && data->is_array() && !data->as_array().empty()) {
            const Value& first = data->as_array()[0];
            playlist_title =
                wv38_path_str(first, {"community", "communityName"});
            auto thumbnail =
                wv38_path_str(first, {"author", "profileImageUrl"});
            if (thumbnail && url_or_none(*thumbnail))
                extra.set("thumbnail", Value(*thumbnail));
        }
        return playlist_result(entries, channel + "-" + path,
                               playlist_title, std::nullopt, false,
                               extra);
    }
};

// ---- WeverseLiveTabIE (/<channel>/live) ----

class WeverseLiveTabIE : public InfoExtractor, public WeverseTabBase {
public:
    std::string ie_key() const override { return "WeverseLiveTab"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.|m\.)?weverse\.io/(?P<id>[^/?#]+)/live/?(?:$|[?#]))";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return tab_extract(ctx, match_id(url).value_or(""),
                           "/post/v1.0/community-%s/liveTabPosts",
                           "live", {{"fieldSet", "postsV1"}},
                           "Weverse");
    }
};

// ---- WeverseMediaTabIE (/<channel>/media[/all|/new]) ----

class WeverseMediaTabIE : public InfoExtractor, public WeverseTabBase {
public:
    std::string ie_key() const override { return "WeverseMediaTab"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.|m\.)?weverse\.io/(?P<id>[^/?#]+)/media(?:/|/all|/new)?(?:$|[?#]))";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return tab_extract(ctx, match_id(url).value_or(""),
                           "/media/v1.0/community-%s/more", "media",
                           {{"fieldSet", "postsV1"},
                            {"filterType", "RECENT"}},
                           "WeverseMedia");
    }
};

// ---- WeverseLiveIE (/<channel> root: current/upcoming live) ----

class WeverseLiveIE : public InfoExtractor, public WeverseBase {
public:
    std::string ie_key() const override { return "WeverseLive"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.|m\.)?weverse\.io/(?P<id>[^/?#]+)/?(?:$|[?#]))";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string channel = match_id(url).value_or("");
        std::string channel_id = get_community_id(ctx, channel);
        std::string ep = update_url_query(
            "/post/v1.0/community-" + channel_id + "/liveTab",
            {{"debugMessage", {"true"}},
             {"fields",
              {"onAirLivePosts.fieldSet(postsV1).limit(10),"
               "reservedLivePosts.fieldSet(postsV1).limit(10)"}}});
        Value resp = call_api(ctx, ep, channel, std::nullopt,
                              "Downloading live JSON");
        // traverse_obj(resp, (('onAirLivePosts',
        // 'reservedLivePosts'), 'data', lambda _, v:
        // live_status in ('is_live', 'is_upcoming'), 'postId'),
        // get_all=False)
        std::optional<std::string> video_id;
        for (const char* key :
             {"onAirLivePosts", "reservedLivePosts"}) {
            const Value* data = wv38_path(resp, {key, "data"});
            if (!data || !data->is_array()) continue;
            for (const auto& post : data->as_array()) {
                std::string status = extract_live_status(post);
                if (status != "is_live" && status != "is_upcoming")
                    continue;
                if (auto post_id = wv38_str(post, "postId")) {
                    video_id = post_id;
                    break;
                }
            }
            if (video_id) break;
        }
        if (!video_id) throw UserNotLive(channel);
        return url_result("https://weverse.io/" + channel + "/live/" +
                              *video_id,
                          std::string("Weverse"));
    }
};

}  // namespace

// Registration order: upstream file order. The six patterns are
// mutually disjoint (see header), so the order is not load-bearing
// today; WeverseLive (bare channel root) stays last regardless.
void register_weverse_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<WeverseIE>());
    out.push_back(std::make_shared<WeverseMediaIE>());
    out.push_back(std::make_shared<WeverseMomentIE>());
    out.push_back(std::make_shared<WeverseLiveTabIE>());
    out.push_back(std::make_shared<WeverseMediaTabIE>());
    out.push_back(std::make_shared<WeverseLiveIE>());
}

void register_group38_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    register_polskie_extractors(out);
    register_rutube_extractors(out);
    register_weverse_extractors(out);
}

}  // namespace ytdlp
