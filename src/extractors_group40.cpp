// Site extractors, group 40: RadioFrance + Tencent + ESPN.
// See extractors_group40.hpp. Merged from per-site drafts; each part
// keeps its own anonymous namespace and register_<site>_extractors
// helper, called in order by register_group40_extractors below.
#include "extractors_group40.hpp"

#include "aes.hpp"
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "traversal.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_networking.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include <algorithm>
#include <cctype>
#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <regex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {

// ===== radiofrance =====
// DRAFT group40: radiofrance.py portion (6 registered classes +
// RadioFranceBaseIE / RadioFrancePlaylistBaseIE as plain structs).
// Coordinator: paste the anonymous-namespace body into
// extractors_group40.cpp and rename register_radiofrance_extractors
// to / merge it into the group40 registration entry; declare it in
// extractors_group40.hpp. Do not edit shared tree files from here.
//
// Classes (upstream file order): RadioFrance, FranceCulture,
// RadioFranceLive, RadioFrancePodcast, RadioFranceProfile,
// RadioFranceProgramSchedule. RadioFranceBase /
// RadioFrancePlaylistBase are plain structs (not registered),
// following the group32/34/36/38 base-struct precedent; concrete
// classes inherit InfoExtractor + the base struct. ie_key() is the
// class name without IE (so RadioFrance, not its IE_NAME
// 'radiofrance'); the only ie= url_result (ProgramSchedule entries)
// uses ie_key 'FranceCulture', matching upstream ie=FranceCultureIE.
//
// Deviations from Python (also noted inline):
//  - (?x) verbose _VALID_URL patterns are flattened (PyRegex has no
//    (?x)); no lookaround / suitable() override exists upstream, so
//    the flattened patterns are otherwise verbatim. Registration
//    order is load-bearing in ONE place: FranceCulture MUST precede
//    RadioFrancePodcast, because
//    /<station>/podcasts/<slug>-<6+ digits> (single segment) matches
//    both (FranceCulture display_id/id, Podcast id=<slug>-<digits>)
//    and upstream resolves it to FranceCulture. All other patterns
//    are mutually disjoint (Live/Schedule/Podcast/Profile paths
//    cannot overlap: Live is anchored to end/?/# right after the
//    station or radio-* substation; maison.radiofrance.fr is a
//    different host). Keep upstream file order; do not register
//    RadioFrancePodcast before FranceCulture.
//  - Pagination is eager: RadioFrancePlaylistBaseIE.
//    _generate_playlist_entries is a lazy generator upstream; here
//    all pages are fetched up front (accepted group convention).
//    A 1000-page safety cap (first page included) stops a server
//    that always returns a next cursor (upstream would loop
//    forever); hitting it warns via ctx.warn.
//  - Null-valued keys Python would emit are dropped (description /
//    uploader / vcodec / duration / thumbnail / upload_date /
//    abr / entry title/description/timestamp/thumbnail /
//    series_id / series, playlist extra fields). Always-present
//    upstream keys stay: formats, subtitles ({} when none),
//    is_live, and Live title ('' when neither legend nor now-lines
//    exist, matching join_nonempty of nothing).
//  - Python KeyError/TypeError paths become ExtractorError instead
//    of crashing: FranceCulture missing contentUrl, playlist
//    metadata missing content/id/<metadata key>, a page without an
//    items list. A playlist entry without a usable 'path' is
//    skipped with a warning instead of aborting the playlist
//    (upstream KeyError); likewise a ProgramSchedule step without
//    expression.path is filtered, as upstream's traverse lambda
//    already does.
//  - Non-string ids/cursors are stringified (str_or_none) where the
//    C++ result builders / fetcher query map need strings;
//    upstream would keep e.g. a numeric playlist id numeric and
//    pass a numeric cursor through urlencoding. A dict/list cursor
//    stops pagination here (upstream would urlencode it oddly).
//  - traverse_obj branch/filter corners are replicated manually:
//    Live sources try now.media.sources then media.sources (an
//    empty/all-filtered first branch falls through, as traverse
//    would); next-cursor tries pagination.next then next, where a
//    present-but-falsy pagination.next (''/0) stops instead of
//    falling through (traverse filters only None/{}).
//  - No login/auth and no hardcoded secrets exist upstream in
//    radiofrance.py; no placeholders needed.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -I<tree>/src -I<tree>/tests
//     group40_draft_radiofrance.cpp
//     group40_draft_radiofrance_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_radiofrance40
// (with RADIOFRANCE40_STANDALONE_MAIN defined for the test main()).



namespace {

// ---- small Value helpers (rf_-prefixed) ----

const Value* rf_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> rf_str(const Value& v,
                                  const std::string& key) {
    const Value* f = rf_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
const Value* rf_path(const Value& v,
                     const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = rf_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
void rf_set_str(Value& out, const std::string& key,
                const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void rf_set_ll(Value& out, const std::string& key,
               const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
// Set key from a JSON value unless absent/null (null-drop convention).
void rf_set_value(Value& out, const std::string& key, const Value* v) {
    if (v && !v->is_null()) out.set(key, v->deep_copy());
}
// Named group of _VALID_URL, nullopt when absent/unmatched/empty.
std::optional<std::string> rf_group(
    const std::map<std::string, std::string>& groups, const char* key) {
    auto it = groups.find(key);
    if (it == groups.end() || it->second.empty()) return std::nullopt;
    return it->second;
}
// Python _html_search_regex(..., default=None) / fatal=False, and
// the fatal form. Result is clean_html'd by html_search_regex.
std::optional<std::string> rf_html_rx(ExtractContext& ctx,
                                      const std::string& pattern,
                                      const std::string& text,
                                      const std::string& name,
                                      bool fatal) {
    SearchOpts opts;
    opts.fatal = fatal;
    if (!fatal) opts.default_value = Value();  // default=None
    opts.warn = ctx.warn;
    auto hit = html_search_regex({pattern}, text, name, opts);
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
// Python _search_regex(..., fatal=False) (no clean_html).
std::optional<std::string> rf_rx(ExtractContext& ctx,
                                 const std::string& pattern,
                                 const std::string& text,
                                 const std::string& name, bool fatal) {
    SearchOpts opts;
    opts.fatal = fatal;
    if (!fatal) opts.default_value = Value();
    opts.warn = ctx.warn;
    auto hit = search_regex({pattern}, text, name, opts);
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
std::string rf_webpage(ExtractContext& ctx, const std::string& url,
                       const std::string& video_id) {
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage)
        throw ExtractorError("Unable to download webpage", false, "",
                             video_id);
    return *webpage;
}
Value rf_json_obj(ExtractContext& ctx, const std::string& url,
                  const std::string& video_id,
                  const std::map<std::string, std::string>& query = {}) {
    auto resp = ctx.json(url, video_id, true, std::nullopt, query);
    if (!resp || !resp->is_object())
        throw ExtractorError("Unable to download JSON", false, "",
                             video_id);
    return *resp;
}

// ---- RadioFranceBaseIE (plain struct, not registered) ----
struct RadioFranceBase {
    // Python _VALID_URL_BASE / _STATIONS_RE (re.escape'd names).
    static const char* valid_url_base() {
        return R"RE(https?://(?:www\.)?radiofrance\.fr)RE";
    }
    static const char* stations_re() {
        return "franceculture|franceinfo|franceinter|francemusique|"
               "fip|mouv";
    }

    // Python _extract_data_from_webpage: search_json for
    // `const data = [{...}]` (js_to_json), then
    // traverse_obj(..., (..., 'data', key, {dict}), get_all=False)
    // or {}: first top-level element whose data.<key> is a dict.
    static Value extract_data_from_webpage(ExtractContext& ctx,
                                           const std::string& webpage,
                                           const std::string& display_id,
                                           const std::string& key) {
        Value data = search_json(
            R"RE(\bconst\s+data\s*=)RE", webpage, key, display_id, "",
            R"RE(\[\{(?s:.+)\}\])RE", true, std::nullopt,
            [](const std::string& s) { return js_to_json(s); },
            ctx.warn);
        if (data.is_array()) {
            for (const auto& item : data.as_array()) {
                const Value* found = rf_path(item, {"data", key});
                if (found && found->is_object())
                    return found->deep_copy();
            }
        }
        return Value::object({});
    }
};

// ---- RadioFranceIE ----
// Deviation: none beyond null-drop (description/uploader).
class RadioFranceIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "RadioFrance"; }
    std::string valid_url() const override {
        return R"RE(https?://maison\.radiofrance\.fr/radiovisions/(?P<id>[^?#]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        std::string webpage = rf_webpage(ctx, url, video_id);
        auto title = rf_html_rx(ctx, R"RE(<h1>(.*?)</h1>)RE", webpage,
                                "title", true);
        auto description = rf_html_rx(
            ctx,
            R"RE(<div class="bloc_page_wrapper"><div class="text">(.*?)</div>)RE",
            webpage, "description", false);
        auto uploader = rf_html_rx(
            ctx,
            R"RE(<div class="credit">&nbsp;&nbsp;&copy;&nbsp;(.*?)</div>)RE",
            webpage, "uploader", false);
        auto formats_str = rf_html_rx(
            ctx, R"RE(class="jp-jplayer[^"]*" data-source="([^"]+)">)RE",
            webpage, "audio URLs", true);

        Value formats = Value::array({});
        int i = 0;
        for (const auto& fm : findall_regex(
                 R"RE(([a-z0-9]+)\s*:\s*'([^']+)')RE",
                 formats_str.value_or(""))) {
            if (fm.size() < 3) continue;
            formats.as_array().push_back(Value::object({
                {"format_id", Value(fm[1])},
                {"url", Value(fm[2])},
                {"vcodec", Value("none")},
                {"quality", Value(i++)},
            }));
        }

        Value out = Value::object({});
        out.set("id", Value(video_id));
        rf_set_str(out, "title", title);
        out.set("formats", formats);
        rf_set_str(out, "description", description);
        rf_set_str(out, "uploader", uploader);
        return out;
    }
};

// ---- FranceCultureIE ----
// Deviations: null-drop (vcodec unless mp3, duration, title when
// neither h1 nor og:title, description, thumbnail, uploader,
// upload_date); missing contentUrl -> ExtractorError (upstream
// KeyError). Title default is _og_search_title evaluated either
// way upstream; here it is only consulted when the h1 is absent,
// which is observationally the same (fatal=False, no side effect).
class FranceCultureIE : public InfoExtractor, public RadioFranceBase {
public:
    std::string ie_key() const override { return "FranceCulture"; }
    std::string valid_url() const override {
        return std::string(valid_url_base()) + "/(?:" + stations_re() +
               R"RE()/podcasts/(?:[^?#]+/)?(?P<display_id>[^?#]+)-(?P<id>\d{6,})(?:$|[?#]))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string video_id = rf_group(groups, "id").value_or("");
        std::string display_id =
            rf_group(groups, "display_id").value_or("");
        std::string webpage = rf_webpage(ctx, url, display_id);

        // _search_json('', webpage, 'audio data', display_id,
        // contains_pattern=r'{\s*"@type"\s*:\s*"AudioObject".+}')
        Value video_data = search_json(
            "", webpage, "audio data", display_id, "",
            R"RE({\s*"@type"\s*:\s*"AudioObject".+})RE", true,
            std::nullopt, nullptr, ctx.warn);
        const Value* content_url = rf_get(video_data, "contentUrl");
        if (!content_url || content_url->is_null())
            throw ExtractorError("Unable to extract contentUrl", false,
                                 "", display_id);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("display_id", Value(display_id));
        out.set("url", content_url->deep_copy());
        if (rf_str(video_data, "encodingFormat") == "mp3")
            out.set("vcodec", Value("none"));
        if (const Value* d = rf_get(video_data, "duration")) {
            if (auto dur = parse_duration(*d))
                out.set("duration", Value(*dur));
        }
        auto title = rf_html_rx(
            ctx,
            R"RE((?s)<h1[^>]*itemprop="[^"]*name[^"]*"[^>]*>(.+?)</h1>)RE",
            webpage, "title", false);
        if (!title) {
            SearchOpts og_opts;
            og_opts.warn = ctx.warn;
            title = og_search_title(webpage, og_opts);
        }
        rf_set_str(out, "title", title);
        rf_set_str(out, "description",
                   rf_html_rx(ctx,
                              R"RE((?s)<meta name="description"\s*content="([^"]+))RE",
                              webpage, "description", false));
        SearchOpts og_opts;
        og_opts.warn = ctx.warn;
        rf_set_str(out, "thumbnail",
                   og_search_thumbnail(webpage, og_opts));
        rf_set_str(out, "uploader",
                   rf_html_rx(ctx,
                              R"RE((?s)<span class="author">(.*?)</span>)RE",
                              webpage, "uploader", false));
        auto date_published = rf_rx(
            ctx, R"RE("datePublished"\s*:\s*"([^"]+))RE", webpage,
            "timestamp", false);
        if (date_published)
            rf_set_str(out, "upload_date",
                       unified_strdate(*date_published));
        return out;
    }
};

// ---- RadioFranceLiveIE ----
// Deviations: null-drop (abr); title '' kept when nothing found
// (upstream join_nonempty result); a media source whose url is
// present but not a string is skipped (upstream would pass it to
// the m3u8 extractor / format dict verbatim).
class RadioFranceLiveIE : public InfoExtractor,
                          public RadioFranceBase {
public:
    std::string ie_key() const override { return "RadioFranceLive"; }
    std::string valid_url() const override {
        return std::string(R"RE(https?://(?:www\.)?radiofrance\.fr/)RE") +
               "(?P<id>" + stations_re() +
               R"RE()/?(?P<substation_id>radio-[\w-]+)?(?:[#?]|$))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string station_id = rf_group(groups, "id").value_or("");
        auto substation_id = rf_group(groups, "substation_id");

        Value api_response;
        if (substation_id) {
            std::string webpage = rf_webpage(ctx, url, station_id);
            api_response = extract_data_from_webpage(
                ctx, webpage, station_id, "webRadioData");
        } else {
            api_response = rf_json_obj(
                ctx,
                "https://www.radiofrance.fr/" + station_id + "/api/live",
                station_id);
        }

        // traverse_obj(api, (('now', None), 'media', 'sources',
        // lambda _, v: v['url'])): sources with a truthy url, from
        // now.media first, else top-level media.
        auto collect_sources = [](const Value* sources) {
            std::vector<const Value*> kept;
            if (sources && sources->is_array()) {
                for (const auto& src : sources->as_array()) {
                    const Value* u = rf_get(src, "url");
                    if (u && u->truthy() && u->is_string())
                        kept.push_back(&src);
                }
            }
            return kept;
        };
        auto sources = collect_sources(
            rf_path(api_response, {"now", "media", "sources"}));
        if (sources.empty())
            sources = collect_sources(
                rf_path(api_response, {"media", "sources"}));

        std::vector<Value> formats;
        Value subtitles = Value::object({});
        for (const Value* src : sources) {
            std::string media_url = rf_str(*src, "url").value_or("");
            if (rf_str(*src, "format") == "hls") {
                M3u8Opts opts;
                opts.fatal = false;
                auto res = ctx.m3u8_formats_and_subtitles(
                    media_url, station_id, opts);
                formats.insert(formats.end(), res.first.begin(),
                               res.first.end());
                subtitles = merge_subtitles({res.second}, subtitles);
            } else {
                Value fmt = Value::object({{"url", Value(media_url)}});
                rf_set_value(fmt, "abr", rf_get(*src, "bitrate"));
                formats.push_back(fmt);
            }
        }

        Value out = Value::object({});
        out.set("id",
                Value(join_nonempty({station_id, substation_id})));
        // traverse_obj(api, ('visual', 'legend')) or join_nonempty(
        // ('now','firstLine','title'), ('now','secondLine','title'),
        // from_dict=api, delim=' - ')
        const Value* legend = rf_path(api_response, {"visual", "legend"});
        if (legend && legend->truthy()) {
            out.set("title", legend->deep_copy());
        } else {
            auto line = [&api_response](const char* which)
                -> std::optional<std::string> {
                const Value* t =
                    rf_path(api_response, {"now", which, "title"});
                if (!t || !t->truthy()) return std::nullopt;
                return str_or_none(*t);
            };
            out.set("title",
                    Value(join_nonempty(
                        {line("firstLine"), line("secondLine")}, " - ")));
        }
        Value formats_arr = Value::array({});
        for (auto& f : formats) formats_arr.as_array().push_back(f);
        out.set("formats", formats_arr);
        out.set("subtitles", subtitles);
        out.set("is_live", Value(true));
        return out;
    }
};

// ---- RadioFrancePlaylistBaseIE (plain struct, not registered) ----
// Subclasses set the metadata key and the _call_api equivalent.
struct RadioFrancePlaylistBase : RadioFranceBase {
    using CallApi = std::function<Value(ExtractContext&,
                                        const std::string& content_id,
                                        const std::string& cursor,
                                        long long page_num)>;

    // traverse_obj(resp, (('pagination', None), 'next'),
    // get_all=False): pagination.next if present and not None/{},
    // else top-level next likewise. A present-but-falsy value is
    // returned as-is (caller stops), it does not fall through.
    static const Value* next_cursor_value(const Value& resp) {
        if (const Value* v = rf_path(resp, {"pagination", "next"});
            v && !v->is_null() &&
            !(v->is_object() && v->as_object().empty()))
            return v;
        if (const Value* v = rf_get(resp, "next");
            v && !v->is_null() &&
            !(v->is_object() && v->as_object().empty()))
            return v;
        return nullptr;
    }

    // Python _generate_playlist_entries, eager with a 1000-page cap
    // (see header). content_response is the first page (from the
    // metadata); further pages come from call_api(page_num=2, ...).
    static Value generate_playlist_entries(ExtractContext& ctx,
                                           const std::string& content_id,
                                           Value content_response,
                                           const CallApi& call_api) {
        Value entries = Value::array({});
        for (long long page_num = 2;; ++page_num) {
            const Value* items = rf_get(content_response, "items");
            if (!items || !items->is_array())
                throw ExtractorError("Unable to extract playlist items",
                                     false, "", content_id);
            for (const auto& entry : items->as_array()) {
                auto path = rf_str(entry, "path");
                if (!path || path->empty()) {
                    // Upstream: entry['path'] KeyError aborts.
                    if (ctx.warn)
                        ctx.warn("Skipping playlist entry without path");
                    continue;
                }
                Value extra = Value::object({});
                rf_set_value(extra, "title", rf_get(entry, "title"));
                rf_set_value(extra, "description",
                             rf_get(entry, "standFirst"));
                if (const Value* pub = rf_get(entry, "publishedDate"))
                    rf_set_ll(extra, "timestamp", int_or_none(*pub));
                rf_set_value(extra, "thumbnail",
                             rf_path(entry, {"visual", "src"}));
                // url_result(f'https://www.radiofrance.fr/{path}',
                // url_transparent=True, **traverse...) - no ie_key.
                entries.as_array().push_back(url_result(
                    "https://www.radiofrance.fr/" + *path, std::nullopt,
                    std::nullopt, std::nullopt, true, extra));
            }
            const Value* cursor_v = next_cursor_value(content_response);
            if (!cursor_v || !cursor_v->truthy()) break;
            auto cursor = str_or_none(*cursor_v);
            if (!cursor) break;  // dict/list cursor: see header
            if (page_num > 1000) {
                if (ctx.warn)
                    ctx.warn("Stopping playlist pagination at 1000 "
                             "pages (safety cap)");
                break;
            }
            content_response =
                call_api(ctx, content_id, *cursor, page_num);
        }
        return entries;
    }

    // Python _real_extract: metadata from /api/v2.1/path?value=<path>,
    // then playlist_result(entries, content_id, display_id=...,
    // **{title/description/thumbnail, overridden by name/role}).
    static Value real_extract_playlist(ExtractContext& ctx,
                                       const std::string& url,
                                       const std::string& display_id,
                                       const std::string& metadata_key,
                                       const CallApi& call_api) {
        Value metadata_resp = rf_json_obj(
            ctx, "https://www.radiofrance.fr/api/v2.1/path", display_id,
            {{"value", url_parse(url).path}});
        const Value* metadata = rf_get(metadata_resp, "content");
        if (!metadata || !metadata->is_object())
            throw ExtractorError("Unable to extract playlist metadata",
                                 false, "", display_id);
        const Value* id_v = rf_get(*metadata, "id");
        auto content_id =
            id_v ? str_or_none(*id_v) : std::nullopt;
        if (!content_id || content_id->empty())
            throw ExtractorError("Unable to extract playlist id", false,
                                 "", display_id);
        const Value* first_page = rf_get(*metadata, metadata_key);
        if (!first_page || !first_page->is_object())
            throw ExtractorError("Unable to extract playlist content",
                                 false, "", display_id);

        Value entries = generate_playlist_entries(
            ctx, *content_id, first_page->deep_copy(), call_api);

        Value extra = Value::object({});
        extra.set("display_id", Value(display_id));
        rf_set_value(extra, "title", rf_get(*metadata, "title"));
        rf_set_value(extra, "description",
                     rf_get(*metadata, "standFirst"));
        rf_set_value(extra, "thumbnail",
                     rf_path(*metadata, {"visual", "src"}));
        // Second traverse dict overrides the first where present.
        rf_set_value(extra, "title", rf_get(*metadata, "name"));
        rf_set_value(extra, "description", rf_get(*metadata, "role"));
        return playlist_result(entries, *content_id, std::nullopt,
                               std::nullopt, false, extra);
    }
};

// ---- RadioFrancePodcastIE ----
// Deviations: playlist-base ones (eager pagination, cap, null-drop,
// entry-without-path skip, ExtractorError for missing metadata).
class RadioFrancePodcastIE : public InfoExtractor,
                             public RadioFrancePlaylistBase {
public:
    std::string ie_key() const override {
        return "RadioFrancePodcast";
    }
    std::string valid_url() const override {
        return std::string(valid_url_base()) + "/(?:" + stations_re() +
               R"RE()/podcasts/(?P<id>[\w-]+)/?(?:[?#]|$))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return real_extract_playlist(
            ctx, url, match_id(url).value_or(""), "expressions",
            [](ExtractContext& c, const std::string& podcast_id,
               const std::string& cursor, long long /*page_num*/) {
                return rf_json_obj(
                    c,
                    "https://www.radiofrance.fr/api/v2.1/concepts/" +
                        podcast_id + "/expressions",
                    podcast_id, {{"pageCursor", cursor}});
            });
    }
};

// ---- RadioFranceProfileIE ----
// Deviations: playlist-base ones. Note _call_api overwrites
// resp['next'] with pagination.next (None when absent), so a
// top-level-only next on later pages does NOT paginate; replicated.
class RadioFranceProfileIE : public InfoExtractor,
                             public RadioFrancePlaylistBase {
public:
    std::string ie_key() const override {
        return "RadioFranceProfile";
    }
    std::string valid_url() const override {
        return std::string(valid_url_base()) +
               R"RE(/personnes/(?P<id>[\w-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return real_extract_playlist(
            ctx, url, match_id(url).value_or(""), "documents",
            [](ExtractContext& c, const std::string& profile_id,
               const std::string& cursor, long long /*page_num*/) {
                Value resp = rf_json_obj(
                    c,
                    "https://www.radiofrance.fr/api/v2.1/taxonomy/" +
                        profile_id + "/documents",
                    profile_id,
                    {{"relation", "personality"}, {"cursor", cursor}});
                const Value* next =
                    rf_path(resp, {"pagination", "next"});
                resp.set("next", next ? next->deep_copy() : Value());
                return resp;
            });
    }
};

// ---- RadioFranceProgramScheduleIE ----
// Deviations: null-drop (upload_date when grid date is
// missing/invalid, entry fields); a string grid date must be
// YYYYMMDD (upstream strptime), a numeric one is a unix timestamp
// (UTC, as upstream compat_datetime_from_timestamp / C++
// strftime_or_none). Missing grid data yields an empty playlist
// with id '<station>-program', as upstream ({} from the base).
class RadioFranceProgramScheduleIE : public InfoExtractor,
                                     public RadioFranceBase {
public:
    std::string ie_key() const override {
        return "RadioFranceProgramSchedule";
    }
    std::string valid_url() const override {
        return std::string(valid_url_base()) + "/(?P<station>" +
               stations_re() + R"RE()/grille-programmes)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string station = rf_group(groups, "station").value_or("");
        std::string webpage = rf_webpage(ctx, url, station);
        Value grid_data =
            extract_data_from_webpage(ctx, webpage, station, "grid");

        // strftime_or_none(grid_data.get('date'), '%Y%m%d')
        std::optional<std::string> upload_date;
        if (const Value* date = rf_get(grid_data, "date")) {
            if (date->is_number()) {
                upload_date = strftime_or_none(
                    static_cast<long long>(date->as_number()), "%Y%m%d");
            } else if (date->is_string()) {
                if (auto dt = date_from_str(date->as_string(),
                                            "%Y%m%d", true))
                    upload_date = strftime_dt(*dt, "%Y%m%d");
            }
        }

        // traverse_obj(grid, ('steps',
        // lambda _, v: v['expression']['path'])): steps with a
        // truthy expression.path only.
        Value entries = Value::array({});
        if (const Value* steps = rf_get(grid_data, "steps");
            steps && steps->is_array()) {
            for (const auto& entry : steps->as_array()) {
                const Value* expr = rf_get(entry, "expression");
                auto path = expr ? rf_str(*expr, "path") : std::nullopt;
                if (!path || path->empty()) continue;
                Value extra = Value::object({});
                rf_set_value(extra, "title", rf_get(*expr, "title"));
                rf_set_value(extra, "thumbnail",
                             rf_path(*expr, {"visual", "src"}));
                if (const Value* start = rf_get(entry, "startTime"))
                    rf_set_ll(extra, "timestamp", int_or_none(*start));
                rf_set_value(extra, "series_id",
                             rf_path(entry, {"concept", "id"}));
                rf_set_value(extra, "series",
                             rf_path(entry, {"concept", "title"}));
                // url_result(urljoin(url, f'/{path}'),
                // ie=FranceCultureIE, url_transparent=True, ...)
                std::string entry_url =
                    urljoin(url, "/" + *path)
                        .value_or("https://www.radiofrance.fr/" + *path);
                entries.as_array().push_back(url_result(
                    entry_url, std::string("FranceCulture"),
                    std::nullopt, std::nullopt, true, extra));
            }
        }

        Value extra = Value::object({});
        rf_set_str(extra, "upload_date", upload_date);
        return playlist_result(
            entries,
            join_nonempty({station, std::string("program"),
                           upload_date}),
            std::nullopt, std::nullopt, false, extra);
    }
};

}  // namespace

// Registration order: upstream file order. Load-bearing only for
// FranceCulture before RadioFrancePodcast (single-segment
// podcasts/<slug>-<6+ digits> matches both; see header). All other
// patterns are disjoint.
void register_radiofrance_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<RadioFranceIE>());
    out.push_back(std::make_shared<FranceCultureIE>());
    out.push_back(std::make_shared<RadioFranceLiveIE>());
    out.push_back(std::make_shared<RadioFrancePodcastIE>());
    out.push_back(std::make_shared<RadioFranceProfileIE>());
    out.push_back(std::make_shared<RadioFranceProgramScheduleIE>());
}

// ===== tencent =====
// Site extractors, group 40 (draft portion): Tencent (tencent.py).
// See extractor_base.hpp / extractors_group38.cpp for the conventions.
// Deviations from Python are noted inline and in the header block
// below. No hardcoded secret/credential values are transcribed
// (group28/36/38 precedent): the AES key/IV used to build the cKey
// query value are placeholders, so the cKey is well-formed (AES-CBC,
// whitespace padding, uppercase hex) but a real server will reject
// it. The other payload constants (app versions, platform ids, host
// / referer values, the 'mg3c3b04ba' protocol tag) are public
// identifiers sent by every web client, so they are kept as upstream.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into
// extractors_group40.cpp inside `namespace ytdlp { namespace { ... } }`
// and calling register_tencent_extractors() from
// register_group40_extractors(). It includes only public helper
// headers; no core/shared files were edited for this draft.
//
// Classes (all 6 registered upstream classes, upstream file order):
//   VQQVideo    (IE_NAME vqq:video)
//   VQQSeries   (IE_NAME vqq:series)
//   WeTvEpisode (IE_NAME wetv:episode)
//   WeTvSeries  (no IE_NAME override upstream)
//   IflixEpisode (IE_NAME iflix:episode)
//   IflixSeries (no IE_NAME override upstream)
// ie_key() returns the class name without 'IE' (extractor_base.hpp
// convention), NOT IE_NAME; url_result ie_keys match that.
// TencentBase / VQQBase / WeTvBase / IflixBase are plain structs (not
// registered), following the group32/34/36/38 base-struct precedent;
// concrete classes inherit InfoExtractor + the base struct. Upstream
// IflixBaseIE inherits WeTvBaseIE and only overrides the config
// constants (_API_URL/_PLATFORM/_HOST/_REFERER and the URL base), so
// the shared episode/series bodies live on WeTvBase and take the
// per-site config + already-matched ids as arguments (group36 SkyIt
// decomposition precedent); IflixBase likewise derives from WeTvBase
// here and only supplies its own config.
//
// Registration order is NOT load-bearing: no suitable() overrides and
// no lookarounds upstream, and the six patterns are mutually
// disjoint. VQQVideo (/x/page/<id> or /x/cover/<series>/<id>) cannot
// match a VQQSeries URL (/x/cover/<id>.html, anchored) and vice
// versa; within wetv.vip / iflix.com the episode pattern needs a
// second path segment while the series pattern is anchored after
// the first (its optional slug cannot cross '/'), so neither
// swallows the other; the three hosts are distinct. The only
// pattern change is (?:[?#]|$) -> (?:$|[?#]) (group36/38
// precedent). Upstream file order is kept anyway; the oracle proves
// reversed order dispatches the fixture URLs identically.
//
// Other deviations (also noted inline):
//   - Secrets: upstream _get_ckey AES-CBC key/IV literals are
//     replaced by kTencentPlaceholderAesKey / ...Iv below.
//   - _get_ckey reads the User-Agent from ctx.params
//     ['http_headers']['User-Agent'] when present; upstream relies on
//     YoutubeDL's default http_headers always providing one, so a
//     missing value falls back to "" here instead of KeyError.
//   - guid/flowid are random [0-9a-z] strings of the same lengths
//     (16/32) via std::mt19937_64 instead of Python's random.choices.
//   - Query-parameter order follows std::map (alphabetical) where
//     Python dicts keep insertion order; values are identical. A
//     missing series_id omits 'cid' (Python passes cid=None, which
//     yt-dlp's query handling drops).
//   - Quality fan-out in _extract_all_video_formats_and_subtitles is
//     eager (as upstream) but capped at 32 extra quality requests;
//     upstream would request every name in fl.fi.
//   - Null-valued keys Python would emit are dropped (title,
//     description, thumbnail, series, duration, episode_number,
//     playlist description, format width/height/abr/vbr/fps/format/
//     format_id/format_note); 'formats'/'subtitles' are always
//     present, and dynamic_range/has_drm are always set on formats
//     (upstream defaults 'sdr'/False). A null common_info value
//     erases the manifest-provided key, matching Python's
//     f.update(common_info) + null-dropping downstream.
//   - Python KeyError/AttributeError paths (missing vl.vi[0],
//     ul.ui entry url, subtitle lang/url, webpage_metadata that is
//     not a dict, ...) become ExtractorError or skipped entries
//     instead of crashing.
//   - playlist_from_matches has no description parameter in C++;
//     the description is passed through its `extra` object (omitted
//     when null), which lands on the same 'description' key.



namespace {

// Placeholders for the upstream _get_ckey AES-CBC key/IV (see
// header). Deliberately not real credentials: real API servers will
// reject the resulting cKey. Both are 16 bytes, like upstream's.
const char* kTencentPlaceholderAesKey = "PLACEHOLDER_KEY!";
const char* kTencentPlaceholderAesIv = "PLACEHOLDER_IV!!";

// ---- small Value helpers (tc40_-prefixed) ----

const Value* tc40_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> tc40_str(const Value& v,
                                    const std::string& key) {
    const Value* f = tc40_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
const Value* tc40_path(const Value& v,
                       const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = tc40_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
std::optional<std::string> tc40_path_str(
    const Value& v, const std::vector<std::string>& keys) {
    const Value* f = tc40_path(v, keys);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
void tc40_set_str(Value& out, const std::string& key,
                  const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
std::string tc40_lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string tc40_strip(const std::string& s) {
    size_t b = 0, e = s.size();
    auto space = [](unsigned char c) { return std::isspace(c) != 0; };
    while (b < e && space(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && space(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}
// Python s[:n] counts code points; truncate on a UTF-8 boundary.
std::string tc40_truncate_cp(const std::string& s, size_t n) {
    size_t i = 0, count = 0;
    while (i < s.size() && count < n) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        size_t len = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
        if (i + len > s.size()) break;
        i += len;
        ++count;
    }
    return s.substr(0, i);
}
// Python sum(map(ord, s)) over code points.
long long tc40_ord_sum(const std::string& s) {
    long long total = 0;
    size_t i = 0;
    while (i < s.size()) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        if (c < 0x80) {
            total += c;
            i += 1;
        } else if ((c & 0xE0) == 0xC0 && i + 1 < s.size()) {
            total += ((c & 0x1F) << 6) |
                     (static_cast<unsigned char>(s[i + 1]) & 0x3F);
            i += 2;
        } else if ((c & 0xF0) == 0xE0 && i + 2 < s.size()) {
            total += ((c & 0x0F) << 12) |
                     ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 6) |
                     (static_cast<unsigned char>(s[i + 2]) & 0x3F);
            i += 3;
        } else if ((c & 0xF8) == 0xF0 && i + 3 < s.size()) {
            total += ((c & 0x07) << 18) |
                     ((static_cast<unsigned char>(s[i + 1]) & 0x3F) << 12) |
                     ((static_cast<unsigned char>(s[i + 2]) & 0x3F) << 6) |
                     (static_cast<unsigned char>(s[i + 3]) & 0x3F);
            i += 4;
        } else {
            total += c;  // invalid byte: count it as-is
            i += 1;
        }
    }
    return total;
}
// Python ''.join(random.choices(string.digits + string.ascii_lowercase, k=n))
std::string tc40_random_id(size_t n) {
    static const char* kAlphabet = "0123456789abcdefghijklmnopqrstuvwxyz";
    static std::mt19937_64 rng(
        std::random_device{}() ^
        static_cast<uint64_t>(
            std::chrono::system_clock::now().time_since_epoch().count()));
    std::uniform_int_distribution<size_t> dist(0, 35);
    std::string out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) out += kAlphabet[dist(rng)];
    return out;
}
SearchOpts tc40_og_opts(ExtractContext& ctx) {
    SearchOpts opts;
    opts.warn = ctx.warn;
    return opts;
}
// playlist_from_matches + description via extra (see header).
Value tc40_playlist(const std::vector<std::string>& matches,
                    const std::string& playlist_id,
                    const std::optional<std::string>& title,
                    const std::string& ie_key,
                    const std::optional<std::string>& description) {
    Value extra = Value::object({});
    if (description) extra.set("description", Value(*description));
    return playlist_from_matches(matches, playlist_id, title, ie_key,
                                 Value::object({}), extra);
}

// Per-site constants (upstream _API_URL/_APP_VERSION/_PLATFORM/_HOST/
// _REFERER class attributes).
struct TencentConfig {
    const char* api_url;
    const char* app_version;
    const char* platform;
    const char* host;
    const char* referer;
};

// ---- TencentBaseIE (plain struct, not registered) ----
struct TencentBase {
    // Python: _check_api_response. Geo messages raise
    // GeoRestrictedError with raise_geo_restricted's default message.
    static void check_api_response(const Value& api_response) {
        auto msg = tc40_str(api_response, "msg");
        const Value* code = tc40_get(api_response, "code");
        bool code_ok = code && code->is_string() &&
                       code->as_string() == "0.0";
        if (!code_ok && msg) {
            if (*msg == "您所在区域暂无此内容版权（如设置VPN请关闭后重试）" ||
                *msg == "This content is not available in your area due "
                        "to copyright restrictions. Please choose other "
                        "videos.") {
                throw GeoRestrictedError(
                    "This video is not available from your location due "
                    "to geo restriction");
            }
            throw ExtractorError("Tencent said: " + *msg);
        }
    }

    // Python: _get_ckey (placeholder AES key/IV, see header).
    static std::string get_ckey(ExtractContext& ctx,
                                const TencentConfig& cfg,
                                const std::string& video_id,
                                const std::string& url,
                                const std::string& guid) {
        std::string ua;
        if (const Value* headers = tc40_get(ctx.params, "http_headers")) {
            if (auto v = tc40_str(*headers, "User-Agent")) ua = *v;
        }
        long long now = static_cast<long long>(
            std::chrono::duration_cast<std::chrono::seconds>(
                std::chrono::system_clock::now().time_since_epoch())
                .count());
        std::string payload = video_id + "|" + std::to_string(now) +
                              "|mg3c3b04ba|" + cfg.app_version + "|" +
                              guid + "|" + cfg.platform + "|" +
                              tc40_truncate_cp(url, 48) + "|" +
                              tc40_truncate_cp(tc40_lower(ua), 48) +
                              "||Mozilla|Netscape|Windows x86_64|00|";
        std::string plain = "|" + std::to_string(tc40_ord_sum(payload)) +
                            "|" + payload;
        Bytes data(plain.begin(), plain.end());
        Bytes key(kTencentPlaceholderAesKey,
                  kTencentPlaceholderAesKey + 16);
        Bytes iv(kTencentPlaceholderAesIv, kTencentPlaceholderAesIv + 16);
        Bytes encrypted =
            aes_cbc_encrypt_bytes(data, key, iv, "whitespace");
        static const char* kHex = "0123456789ABCDEF";
        std::string out;
        out.reserve(encrypted.size() * 2);
        for (uint8_t b : encrypted) {
            out += kHex[b >> 4];
            out += kHex[b & 15];
        }
        return out;
    }

    // Python: _get_video_api_response.
    static Value get_video_api_response(
        ExtractContext& ctx, const TencentConfig& cfg,
        const std::string& video_url, const std::string& video_id,
        const std::optional<std::string>& series_id,
        const std::string& subtitle_format,
        const std::string& video_format,
        const std::string& video_quality) {
        std::string guid = tc40_random_id(16);
        std::map<std::string, std::string> query = {
            {"vid", video_id},
            {"cKey", get_ckey(ctx, cfg, video_id, video_url, guid)},
            {"encryptVer", "8.1"},
            {"spcaptiontype", subtitle_format == "vtt" ? "1" : "0"},
            {"sphls", video_format == "hls" ? "2" : "0"},
            {"dtype", video_format == "hls" ? "3" : "0"},
            {"defn", video_quality},
            {"spsrt", "2"},    // Enable subtitles
            {"sphttps", "1"},  // Enable HTTPS
            {"otype", "json"},
            {"spwm", "1"},
            {"hevclv", "28"},  // Enable HEVC
            {"drm", "40"},     // Enable DRM
            {"spvideo", "4"},  // For HDR
            {"spsfrhdr", "100"},
            {"host", cfg.host},        // For SHD
            {"referer", cfg.referer},
            {"ehost", video_url},
            {"appVer", cfg.app_version},
            {"platform", cfg.platform},
            {"guid", guid},  // For VQQ
            {"flowid", tc40_random_id(32)},
        };
        if (series_id) query["cid"] = *series_id;
        auto webpage = ctx.webpage(cfg.api_url, video_id, true,
                                   std::nullopt, query);
        return search_json(R"(QZOutputJson=)", webpage, "api_response",
                           video_id, "", R"({(?s:.+)})", true,
                           std::nullopt, nullptr, ctx.warn);
    }

    // Python: _extract_video_formats_and_subtitles.
    static std::pair<std::vector<Value>, Value>
    extract_video_formats_and_subtitles(ExtractContext& ctx,
                                        const Value& api_response,
                                        const std::string& video_id) {
        const Value* vi = tc40_path(api_response, {"vl", "vi"});
        if (!vi || !vi->is_array() || vi->as_array().empty() ||
            !vi->as_array()[0].is_object()) {
            // Python: KeyError/IndexError on api_response['vl']['vi'][0].
            throw ExtractorError("Unable to extract video info", false,
                                 "", video_id);
        }
        const Value& video_response = vi->as_array()[0];

        std::vector<Value> formats;
        Value subtitles = Value::object({});
        const Value* ui = tc40_path(video_response, {"ul", "ui"});
        if (ui && ui->is_array()) {
            for (const auto& video_format : ui->as_array()) {
                auto fmt_url = tc40_str(video_format, "url");
                if (!fmt_url) continue;  // Python: KeyError
                const Value* hls = tc40_get(video_format, "hls");
                auto ext = determine_ext(*fmt_url);
                if ((hls && hls->truthy()) ||
                    (ext && *ext == "m3u8")) {
                    std::string pt =
                        tc40_path_str(video_format, {"hls", "pt"})
                            .value_or("");
                    M3u8Opts opts;
                    opts.ext = "mp4";
                    opts.fatal = false;
                    auto res = ctx.m3u8_formats_and_subtitles(
                        *fmt_url + pt, video_id, opts);
                    formats.insert(formats.end(), res.first.begin(),
                                   res.first.end());
                    subtitles = merge_subtitles({res.second}, subtitles);
                } else {
                    Value f = Value::object({});
                    f.set("url", Value(*fmt_url +
                                       tc40_str(video_response, "fn")
                                           .value_or("") +
                                       "?vkey=" +
                                       tc40_str(video_response, "fvkey")
                                           .value_or("")));
                    f.set("ext", Value("mp4"));
                    formats.push_back(std::move(f));
                }
            }
        }

        // format_response: first fl.fi entry with br == video br.
        Value format_response = Value::object({});
        const Value* identifier = tc40_get(video_response, "br");
        const Value* fi = tc40_path(api_response, {"fl", "fi"});
        if (fi && fi->is_array()) {
            for (const auto& entry : fi->as_array()) {
                const Value* br = tc40_get(entry, "br");
                if (br && identifier && *br == *identifier) {
                    format_response = entry;
                    break;
                }
            }
        }

        // common_info, applied to every format (null erases, see
        // header). dynamic_range/has_drm always present upstream.
        auto apply_raw = [&](Value& f, const char* key,
                             const Value* v) {
            if (v && !v->is_null())
                f.set(key, *v);
            else
                f.erase(key);
        };
        auto apply_double = [&](Value& f, const char* key,
                                const std::optional<double>& v) {
            if (v)
                f.set(key, Value(*v));
            else
                f.erase(key);
        };
        const Value* abr_v = tc40_get(format_response, "audiobandwidth");
        const Value* vbr_v = tc40_get(format_response, "bandwidth");
        auto abr = abr_v ? float_or_none(*abr_v, 1000) : std::nullopt;
        auto vbr = vbr_v ? float_or_none(*vbr_v, 1000) : std::nullopt;
        auto fmt_name = tc40_str(format_response, "name");
        const Value* drm = tc40_get(format_response, "drm");
        bool has_drm = drm && !(drm->is_number() &&
                                drm->as_number() == 0) &&
                       !(drm->is_bool() && !drm->as_bool());
        for (auto& f : formats) {
            apply_raw(f, "width", tc40_get(video_response, "vw"));
            apply_raw(f, "height", tc40_get(video_response, "vh"));
            apply_double(f, "abr", abr);
            apply_double(f, "vbr", vbr);
            apply_raw(f, "fps", tc40_get(format_response, "vfps"));
            apply_raw(f, "format", tc40_get(format_response, "sname"));
            apply_raw(f, "format_id", tc40_get(format_response, "name"));
            apply_raw(f, "format_note",
                      tc40_get(format_response, "resolution"));
            f.set("dynamic_range",
                  Value(fmt_name && *fmt_name == "hdr10" ? "hdr10"
                                                         : "sdr"));
            f.set("has_drm", Value(has_drm));
        }
        return {std::move(formats), std::move(subtitles)};
    }

    // Python: _extract_video_native_subtitles.
    static Value extract_video_native_subtitles(
        const Value& api_response) {
        Value subtitles = Value::object({});
        const Value* fi = tc40_path(api_response, {"sfl", "fi"});
        if (!fi || !fi->is_array()) return subtitles;
        for (const auto& subtitle : fi->as_array()) {
            auto lang = tc40_str(subtitle, "lang");
            auto url = tc40_str(subtitle, "url");
            if (!lang || !url) continue;  // Python: KeyError
            const Value* caption_type =
                tc40_get(subtitle, "captionType");
            bool is_srt = caption_type && caption_type->is_number() &&
                          caption_type->as_number() == 1;
            auto ext = determine_ext(*url);
            Value entry = Value::object({});
            entry.set("url", Value(*url));
            entry.set("ext", Value(is_srt ? "srt" : "vtt"));
            entry.set("protocol",
                      Value(ext && *ext == "m3u8" ? "m3u8_native"
                                                  : "http"));
            std::string key = tc40_lower(*lang);
            Value* track = subtitles.find(key);
            if (!track) {
                subtitles.set(key, Value::array({}));
                track = subtitles.find(key);
            }
            track->as_array().push_back(std::move(entry));
        }
        return subtitles;
    }

    // Python: _extract_all_video_formats_and_subtitles (quality
    // fan-out capped, see header).
    static std::pair<std::vector<Value>, Value>
    extract_all_video_formats_and_subtitles(
        ExtractContext& ctx, const TencentConfig& cfg,
        const std::string& url, const std::string& video_id,
        const std::optional<std::string>& series_id) {
        std::vector<Value> api_responses;
        api_responses.push_back(get_video_api_response(
            ctx, cfg, url, video_id, series_id, "srt", "hls", "hd"));
        check_api_response(api_responses[0]);

        std::vector<std::string> qualities;
        const Value* fi = tc40_path(api_responses[0], {"fl", "fi"});
        if (fi && fi->is_array()) {
            for (const auto& entry : fi->as_array()) {
                if (auto name = tc40_str(entry, "name"))
                    qualities.push_back(*name);
            }
        }
        if (qualities.empty()) qualities = {"shd", "fhd"};

        size_t extra = 0;
        for (const auto& q : qualities) {
            if (q == "ld" || q == "sd" || q == "hd") continue;
            if (++extra > 32) break;  // safety cap (see header)
            api_responses.push_back(get_video_api_response(
                ctx, cfg, url, video_id, series_id, "vtt", "hls", q));
            check_api_response(api_responses.back());
        }

        std::vector<Value> formats;
        Value subtitles = Value::object({});
        for (const auto& api_response : api_responses) {
            auto res = extract_video_formats_and_subtitles(
                ctx, api_response, video_id);
            Value native = extract_video_native_subtitles(api_response);
            formats.insert(formats.end(), res.first.begin(),
                           res.first.end());
            subtitles =
                merge_subtitles({res.second, native}, subtitles);
        }
        return {std::move(formats), std::move(subtitles)};
    }

    // Python: _get_clean_title.
    static std::optional<std::string> get_clean_title(
        const std::optional<std::string>& title) {
        static const std::regex kSuffixRe(
            R"(\s*[_\-]\s*(?:Watch online|Watch HD Video Online|WeTV|腾讯视频|(?:高清)?1080P在线观看平台).*?$)");
        std::string cleaned = tc40_strip(std::regex_replace(
            title.value_or(""), kSuffixRe, ""));
        if (cleaned.empty()) return std::nullopt;
        return cleaned;
    }
};

// ---- VQQBaseIE (plain struct, not registered) ----
struct VQQBase : TencentBase {
    static const TencentConfig& config() {
        static const TencentConfig cfg{"https://h5vv6.video.qq.com/getvinfo",
                                       "3.5.57", "10901", "v.qq.com",
                                       "v.qq.com"};
        return cfg;
    }
    // Python: _get_webpage_metadata (pinia data, fatal=False).
    static Value get_webpage_metadata(ExtractContext& ctx,
                                      const std::string& webpage,
                                      const std::string& video_id) {
        return search_json(
            R"(<script[^>]*>[^<]*window\.__(?:pinia|PINIA__)\s*=)",
            webpage, "pinia data", video_id, "", R"({(?s:.+)})", false,
            std::nullopt,
            [](const std::string& s) { return js_to_json(s); }, ctx.warn);
    }
};

// ---- WeTvBaseIE (plain struct, not registered) ----
// Shared episode/series bodies; Iflix reuses them with its config.
struct WeTvBase : TencentBase {
    static const TencentConfig& config() {
        static const TencentConfig cfg{"https://play.wetv.vip/getvinfo",
                                       "3.5.57", "4830201", "wetv.vip",
                                       "wetv.vip"};
        return cfg;
    }
    // Python: _get_webpage_metadata (Next.js data -> pageProps.data,
    // itself a JSON string, parsed fatal=False).
    static Value get_webpage_metadata(ExtractContext& ctx,
                                      const std::string& webpage,
                                      const std::string& video_id) {
        Value nextjs = search_nextjs_data(webpage, video_id, true,
                                          std::nullopt, ctx.warn);
        auto data = tc40_path_str(nextjs, {"props", "pageProps", "data"});
        if (!data) return Value::object({});
        auto parsed = parse_json_ie(*data, video_id, nullptr, false, "",
                                    false, ctx.warn);
        return parsed ? *parsed : Value::object({});
    }

    // Python: _extract_episode.
    static Value extract_episode(ExtractContext& ctx,
                                 const TencentConfig& cfg,
                                 const std::string& url,
                                 const std::string& video_id,
                                 const std::string& series_id) {
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false, "",
                                 video_id);
        Value metadata = get_webpage_metadata(ctx, *webpage, video_id);
        auto res = extract_all_video_formats_and_subtitles(
            ctx, cfg, url, video_id, series_id);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        auto og_title = og_search_title(*webpage, tc40_og_opts(ctx));
        tc40_set_str(out, "title",
                     get_clean_title(og_title ? og_title
                                              : tc40_path_str(metadata,
                                                              {"coverInfo", "title"})));
        auto description =
            tc40_path_str(metadata, {"coverInfo", "description"});
        if (!description)
            description =
                og_search_description(*webpage, tc40_og_opts(ctx));
        tc40_set_str(out, "description", description);
        Value formats = Value::array({});
        for (auto& f : res.first) formats.as_array().push_back(f);
        out.set("formats", std::move(formats));
        out.set("subtitles", res.second);
        tc40_set_str(out, "thumbnail",
                     og_search_thumbnail(*webpage, tc40_og_opts(ctx)));
        if (const Value* duration =
                tc40_path(metadata, {"videoInfo", "duration"})) {
            if (auto d = int_or_none(*duration))
                out.set("duration", Value(*d));
        }
        tc40_set_str(out, "series",
                     tc40_path_str(metadata, {"coverInfo", "title"}));
        if (const Value* episode =
                tc40_path(metadata, {"videoInfo", "episode"})) {
            if (auto e = int_or_none(*episode))
                out.set("episode_number", Value(*e));
        }
        return out;
    }

    // Python: _extract_series.
    static Value extract_series(ExtractContext& ctx,
                                const std::string& url,
                                const std::string& series_id,
                                const std::string& episode_ie_key) {
        auto webpage = ctx.webpage(url, series_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false, "",
                                 series_id);
        Value metadata = get_webpage_metadata(ctx, *webpage, series_id);

        std::vector<std::string> episode_paths;
        const Value* video_list = tc40_get(metadata, "videoList");
        if (video_list && video_list->is_array() &&
            !video_list->as_array().empty()) {
            for (const auto& episode : video_list->as_array()) {
                if (auto vid = tc40_str(episode, "vid"))
                    episode_paths.push_back("/play/" + series_id + "/" +
                                            *vid);
            }
        }
        if (episode_paths.empty()) {
            // Python: `[...] or re.findall(...)` — the fallback also
            // runs when videoList exists but yields no paths here
            // (upstream would KeyError on a missing 'vid' instead).
            for (const auto& m : findall_regex(
                     R"RE(<a[^>]+class="play-video__link"[^>]+href="(?P<path>[^"]+))RE",
                     *webpage)) {
                if (m.size() > 1) episode_paths.push_back(m[1]);
            }
        }
        std::vector<std::string> matches;
        for (const auto& path : episode_paths) {
            if (auto joined = urljoin(url, path))
                matches.push_back(*joined);
        }
        auto title = tc40_path_str(metadata, {"coverInfo", "title"});
        if (!title) title = og_search_title(*webpage, tc40_og_opts(ctx));
        auto description =
            tc40_path_str(metadata, {"coverInfo", "description"});
        if (!description)
            description =
                og_search_description(*webpage, tc40_og_opts(ctx));
        return tc40_playlist(matches, series_id, get_clean_title(title),
                             episode_ie_key, description);
    }
};

// ---- IflixBaseIE (plain struct, not registered) ----
// Upstream inherits WeTvBaseIE, overriding only the config below
// (and the URL base in the concrete patterns).
struct IflixBase : WeTvBase {
    static const TencentConfig& config() {
        static const TencentConfig cfg{"https://vplay.iflix.com/getvinfo",
                                       "3.5.57", "330201", "www.iflix.com",
                                       "www.iflix.com"};
        return cfg;
    }
};

// ---- VQQVideoIE ----
class VQQVideoIE : public InfoExtractor, public VQQBase {
public:
    std::string ie_key() const override { return "VQQVideo"; }
    std::string valid_url() const override {
        return R"(https?://v\.qq\.com/x/(?:page|cover/(?P<series_id>\w+))/(?P<id>\w+))";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string video_id = groups["id"];
        std::optional<std::string> series_id;
        auto it = groups.find("series_id");
        if (it != groups.end() && !it->second.empty())
            series_id = it->second;
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false, "",
                                 video_id);
        Value metadata = get_webpage_metadata(ctx, *webpage, video_id);
        auto res = extract_all_video_formats_and_subtitles(
            ctx, config(), url, video_id, series_id);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        auto og_title = og_search_title(*webpage, tc40_og_opts(ctx));
        tc40_set_str(out, "title",
                     get_clean_title(og_title ? og_title
                                              : tc40_path_str(metadata,
                                                              {"global", "videoInfo", "title"})));
        auto description = og_search_description(*webpage, tc40_og_opts(ctx));
        if (!description)
            description =
                tc40_path_str(metadata, {"global", "videoInfo", "desc"});
        tc40_set_str(out, "description", description);
        Value formats = Value::array({});
        for (auto& f : res.first) formats.as_array().push_back(f);
        out.set("formats", std::move(formats));
        out.set("subtitles", res.second);
        auto thumbnail = og_search_thumbnail(*webpage, tc40_og_opts(ctx));
        if (!thumbnail)
            thumbnail = tc40_path_str(
                metadata, {"global", "videoInfo", "pic160x90"});
        tc40_set_str(out, "thumbnail", thumbnail);
        tc40_set_str(out, "series",
                     tc40_path_str(metadata,
                                   {"global", "coverInfo", "title"}));
        return out;
    }
};

// ---- VQQSeriesIE ----
class VQQSeriesIE : public InfoExtractor, public VQQBase {
public:
    std::string ie_key() const override { return "VQQSeries"; }
    std::string valid_url() const override {
        return R"(https?://v\.qq\.com/x/cover/(?P<id>\w+)\.html/?(?:$|[?#]))";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string series_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, series_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false, "",
                                 series_id);
        Value metadata = get_webpage_metadata(ctx, *webpage, series_id);

        std::vector<std::string> matches;
        for (const auto& m : findall_regex(
                 R"RE(<div[^>]+data-vid="(?P<video_id>[^"]+)"[^>]+class="[^"]+episode-item-rect--number)RE",
                 *webpage)) {
            if (m.size() <= 1) continue;
            std::string path =
                "/x/cover/" + series_id + "/" + m[1] + ".html";
            if (auto joined = urljoin(url, path))
                matches.push_back(*joined);
        }
        auto title = tc40_path_str(metadata, {"coverInfo", "title"});
        if (!title) title = og_search_title(*webpage, tc40_og_opts(ctx));
        auto description =
            tc40_path_str(metadata, {"coverInfo", "description"});
        if (!description)
            description =
                og_search_description(*webpage, tc40_og_opts(ctx));
        return tc40_playlist(matches, series_id, get_clean_title(title),
                             "VQQVideo", description);
    }
};

// ---- WeTvEpisodeIE ----
class WeTvEpisodeIE : public InfoExtractor, public WeTvBase {
public:
    std::string ie_key() const override { return "WeTvEpisode"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?wetv\.vip/(?:[^?#]+/)?play/(?P<series_id>\w+)(?:-[^?#]+)?/(?P<id>\w+)(?:-[^?#]+)?)";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        return extract_episode(ctx, config(), url, groups["id"],
                               groups["series_id"]);
    }
};

// ---- WeTvSeriesIE ----
class WeTvSeriesIE : public InfoExtractor, public WeTvBase {
public:
    std::string ie_key() const override { return "WeTvSeries"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?wetv\.vip/(?:[^?#]+/)?play/(?P<id>\w+)(?:-[^/?#]+)?/?(?:$|[?#]))";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return extract_series(ctx, url, match_id(url).value_or(""),
                              "WeTvEpisode");
    }
};

// ---- IflixEpisodeIE ----
class IflixEpisodeIE : public InfoExtractor, public IflixBase {
public:
    std::string ie_key() const override { return "IflixEpisode"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?iflix\.com/(?:[^?#]+/)?play/(?P<series_id>\w+)(?:-[^?#]+)?/(?P<id>\w+)(?:-[^?#]+)?)";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        // IflixBase::config (not WeTvBase::config) — the only
        // difference from WeTvEpisode upstream.
        return extract_episode(ctx, IflixBase::config(), url,
                               groups["id"], groups["series_id"]);
    }
};

// ---- IflixSeriesIE ----
class IflixSeriesIE : public InfoExtractor, public IflixBase {
public:
    std::string ie_key() const override { return "IflixSeries"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?iflix\.com/(?:[^?#]+/)?play/(?P<id>\w+)(?:-[^/?#]+)?/?(?:$|[?#]))";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return extract_series(ctx, url, match_id(url).value_or(""),
                              "IflixEpisode");
    }
};

}  // namespace

// Registration order: upstream file order. The six patterns are
// mutually disjoint (see header), so the order is not load-bearing.
void register_tencent_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<VQQVideoIE>());
    out.push_back(std::make_shared<VQQSeriesIE>());
    out.push_back(std::make_shared<WeTvEpisodeIE>());
    out.push_back(std::make_shared<WeTvSeriesIE>());
    out.push_back(std::make_shared<IflixEpisodeIE>());
    out.push_back(std::make_shared<IflixSeriesIE>());
}

// ===== espn =====
// Site extractors, group 40 (draft portion): ESPN (espn.py, 427 lines).
// See extractor_base.hpp / extractors_group36.cpp / group38 drafts for
// the conventions. Deviations from Python are noted inline and in the
// header block below. No hardcoded secret/credential values are
// transcribed (group28/36/38 precedent): every upstream literal key /
// statement / token below is a placeholder, so real servers will
// reject the affected requests while the rest of each extractor stays
// exercised by canned fixtures.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into
// extractors_group40.cpp inside `namespace ytdlp { namespace { ... } }`
// and calling register_espn_extractors() from
// register_group40_extractors(). It includes only public helper
// headers; no core/shared files were edited for this draft.
//
// Classes (all 5 registered upstream classes):
//   ESPN, ESPNArticle, FiveThirtyEight, ESPNCricInfo, WatchESPN.
// ie_key() is the class name without IE, as everywhere in the tree;
// url_result ie_keys match that ('ESPN', 'AbcNewsVideo' -- the latter
// is already registered in extractors_group10.cpp).
//
// ESPNArticleIE overrides suitable() upstream to exclude ESPNIE and
// WatchESPNIE URLs; that override is ported below (InfoExtractor::
// suitable is virtual), so dispatch no longer depends on
// registration order. ESPN and WatchESPN are still registered
// BEFORE ESPNArticle, deviating from upstream file order (ESPN,
// ESPNArticle, FiveThirtyEight, ESPNCricInfo, WatchESPN), as a
// belt-and-braces measure: ESPNArticle's pattern
// (espn.com/(?:[^/]+/)*(?P<id>[^/]+)) otherwise swallows both
// espn.com/video/clip?id=... (id='clip?id=...') and
// espn.com/watch/player/_/id/<uuid> (id='<uuid>'). FiveThirtyEight (fivethirtyeight.com) and ESPNCricInfo
// (espncricinfo.com; 'espn' not followed by '.com') are host-disjoint
// from the other three and from each other. No ESPN-family extractor
// exists elsewhere in the tree (checked extractors_group*.cpp), so
// there is no cross-group ordering constraint beyond keeping this
// relative order wherever the coordinator places the group; note
// ESPNArticle is greedy on espn.com/espn.go.com exactly as upstream,
// so keep it after any future more-specific extractor for those
// hosts.
//
// AdobePass / login: there is NO AdobePassIE base in the tree
// (group36 precedent). WatchESPN's three branches:
//   - TV-provider (else) branch: _get_mvpd_resource is ported (pure
//     XML string building, as in group36) and _extract_mvpd_auth is
//     stubbed to a placeholder token; the downstream asset POST is
//     still made with base64(placeholder), so a real service rejects
//     it there. No MSO login/cookie/credential handling exists in
//     the injected-fetcher model.
//   - ESPN+ DTC branch: upstream reads the ESPN-ONESITE.WEB-PROD.token
//     cookie (raise_login_required when absent), extracts the JWT,
//     refreshes it at registerdisney, then runs the bamgrid
//     device/account token exchange. There is no cookie jar in
//     ExtractContext, so the cookie/JWT step is stubbed with a
//     placeholder refresh token and ALL downstream requests
//     (refresh-auth, devices, token, accounts/grant, token,
//     playback) are still executed, mirroring the MVPD stub. On a
//     real service this fails at refresh-auth instead of raising
//     login-required up front -- a deliberate, noted deviation.
//   - ESPN_FREE branch: no login upstream; ported as-is except the
//     asset apikey placeholder below.
// Secrets: NO hardcoded secret/credential/API-key values are
// transcribed. Placeholders, each noted inline:
//   1. WatchESPNIE._API_KEY (bamgrid Bearer) ->
//      kEspn40PlaceholderApiKey.
//   2. WatchESPNIE._SOFTWARE_STATEMENT (AdobePass JWT) ->
//      kEspn40PlaceholderSoftwareStatement (passed to the MVPD stub,
//      otherwise unused).
//   3. watch.auth asset 'apikey' query value (FREE and MVPD branches)
//      -> kEspn40PlaceholderAssetApiKey.
//   4. DTC cookie refresh token -> kEspn40PlaceholderRefreshToken,
//      and the MVPD auth token -> kEspn40PlaceholderMvpdAuth.
// Public identifiers that are not credentials are kept as upstream:
// the ESPN-ONESITE.WEB-PROD client id, the 'espn1' AdobePass
// requestor id, and all host/path strings.
//
// Other deviations (also noted inline):
//   - ESPNIE's (?x) verbose pattern is flattened (PyRegex rejects
//     (?x), group36 precedent); the flattened pattern was probed
//     against the upstream _TESTS URLs (incl. the empty-alternative
//     watch/player?id= case and espnfc) and matches identically.
//     ESPNArticle's \1 backreference in the video-play-button regex
//     works in PyRegex (probed), so that pattern is verbatim. No
//     pattern uses lookaround.
//   - Null-valued keys Python would emit are emitted as null
//     (description, thumbnail, timestamp, duration, title where
//     .get() is used, format_id when the source id is None), via
//     espn40_set_str/espn40_set_ll; 'formats', 'subtitles'
//     and 'http_headers' are always present where upstream sets
//     them (http_headers is {} for the FREE/MVPD branches, as
//     upstream). Python KeyError/TypeError paths (missing
//     videos[0]/headline/playbackState/sourceId/stream/complete[0],
//     non-string sourceId for the 'DTC' in-check) become
//     ExtractorError instead of crashing.
//   - ESPN links traversal is recursive as upstream, with a depth
//     cap of 32 (upstream would recurse until Python's limit on a
//     pathological nesting; real payloads are 2-3 deep). The
//     source_id semantics are upstream's exactly, including the
//     quirk that a top-level string leaf gets format_id=None and
//     'mezzanine' quality=1 only when 'mezzanine' is the parent
//     dict key of the leaf's dict.
//   - POST bodies: ExtractContext::json has no data parameter, so
//     POSTs go through the public download_json(ctx.fetch, ...)
//     free function (group30/36/38 precedent). JSON bodies are
//     compact (Value::dump) where Python json.dumps emits spaces
//     after ':' and ','; form bodies use url_encode in upstream
//     dict insertion order. Helper request: a data parameter on
//     ExtractContext::json/webpage would remove this asymmetry.
//   - WatchESPN videoHref.format(scenario='browser~ssai') is a
//     literal {scenario} substitution; other {...} placeholders, if
//     any ever appear, are left untouched (Python would KeyError).
//   - No pagination anywhere in espn.py; nothing eager needed.
//   - _EMBED_REGEX: none of the five classes defines one upstream.



namespace {

// Placeholders for upstream hardcoded credentials (see header).
// Deliberately not real credentials: real servers will reject them.
const char* kEspn40PlaceholderApiKey = "PLACEHOLDER_ESPN_API_KEY";
const char* kEspn40PlaceholderSoftwareStatement =
    "PLACEHOLDER_ADOBEPASS_SOFTWARE_STATEMENT";
const char* kEspn40PlaceholderAssetApiKey =
    "PLACEHOLDER_ESPN_ASSET_APIKEY";
const char* kEspn40PlaceholderRefreshToken =
    "PLACEHOLDER_ESPN_REFRESH_TOKEN";
const char* kEspn40PlaceholderMvpdAuth = "PLACEHOLDER_ADOBEPASS_AUTH";

// ---- small Value helpers (espn40_-prefixed) ----

const Value* espn40_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> espn40_str(const Value& v,
                                      const std::string& key) {
    const Value* f = espn40_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
const Value* espn40_path(const Value& v,
                         const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = espn40_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
std::optional<std::string> espn40_path_str(
    const Value& v, const std::vector<std::string>& keys) {
    const Value* f = espn40_path(v, keys);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python dict literals emit None-valued keys; mirror that instead
// of dropping the key (null when the value is absent).
void espn40_set_str(Value& out, const std::string& key,
                    const std::optional<std::string>& v) {
    out.set(key, v ? Value(*v) : Value());
}
void espn40_set_ll(Value& out, const std::string& key,
                   const std::optional<long long>& v) {
    out.set(key, v ? Value(*v) : Value());
}
// Python dict[key] / list[0] KeyError paths -> ExtractorError.
const Value& espn40_require(const Value& v, const std::string& key,
                            const std::string& what) {
    const Value* f = espn40_get(v, key);
    if (!f) throw ExtractorError("Missing " + what + " ('" + key + "')");
    return *f;
}
std::string espn40_require_str(const Value& v, const std::string& key,
                               const std::string& what) {
    auto s = espn40_str(v, key);
    if (!s) throw ExtractorError("Missing " + what + " ('" + key + "')");
    return *s;
}
Value espn40_formats_array(const std::vector<Value>& formats) {
    Value out = Value::array({});
    for (const auto& f : formats) out.as_array().push_back(f);
    return out;
}
// POST JSON/form through the injected fetcher. ExtractContext::json
// has no data parameter (see header), so this uses the public
// download_json free function with ctx.fetch / ctx.warn.
Value espn40_post_json(ExtractContext& ctx, const std::string& url,
                       const std::optional<std::string>& video_id,
                       const std::string& body,
                       const std::map<std::string, std::string>& headers,
                       const std::optional<std::string>& errnote =
                           std::nullopt) {
    auto data = download_json(ctx.fetch, url, video_id, errnote, true,
                              body, headers, {}, nullptr, ctx.warn);
    // fatal=true: download_json throws on failure, so data is set.
    return data ? *data : Value::object({});
}
std::string espn40_replace_all(std::string s, const std::string& from,
                               const std::string& to) {
    size_t p = 0;
    while ((p = s.find(from, p)) != std::string::npos) {
        s.replace(p, from.size(), to);
        p += to.size();
    }
    return s;
}
// Python base64.b64encode(s.encode()).decode()
std::string espn40_b64encode(const std::string& s) {
    static const char* kTable =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < s.size(); i += 3) {
        size_t rem = s.size() - i;
        unsigned int n = static_cast<unsigned char>(s[i]) << 16;
        if (rem > 1) n |= static_cast<unsigned char>(s[i + 1]) << 8;
        if (rem > 2) n |= static_cast<unsigned char>(s[i + 2]);
        out += kTable[(n >> 18) & 63];
        out += kTable[(n >> 12) & 63];
        out += rem > 1 ? kTable[(n >> 6) & 63] : '=';
        out += rem > 2 ? kTable[n & 63] : '=';
    }
    return out;
}

// ---- AdobePassIE stub (adobepass.py; no base in tree, see header) ----

// Python AdobePassIE._get_mvpd_resource: pure RSS/XML string build
// (same port as group36's nbc36_mvpd_resource). Upstream WatchESPN
// passes rating=None, which ElementTree renders as an empty
// media:rating element; callers pass "" for that here.
std::string espn40_mvpd_resource(const std::string& provider_id,
                                 const std::string& title,
                                 const std::string& guid,
                                 const std::string& rating) {
    return "<rss version=\"2.0\" "
           "xmlns:media=\"http://search.yahoo.com/mrss/\">"
           "<channel><title>" +
           escape_html(provider_id) + "</title><item><title>" +
           escape_html(title) + "</title><guid>" + escape_html(guid) +
           "</guid><media:rating scheme=\"urn:v-chip\">" +
           escape_html(rating) +
           "</media:rating></item></channel></rss>";
}
// Python AdobePassIE._extract_mvpd_auth: STUB (group36 precedent).
// Upstream runs the MSO login redirect/form flow with the user's
// ap_mso credentials and returns a media token; none of that
// machinery exists here. Returns a placeholder so the caller's
// asset request is still attempted and fails there on a real
// service. Arguments mirror upstream call sites.
std::string espn40_mvpd_auth(ExtractContext& /*ctx*/,
                             const std::string& /*url*/,
                             const std::string& /*video_id*/,
                             const std::string& /*requestor_id*/,
                             const std::string& /*resource*/,
                             const std::string& /*software_statement*/) {
    return kEspn40PlaceholderMvpdAuth;
}

// ---- ESPNIE ----
// Deviation: (?x) flattened (see header). links traversal depth cap
// 32; manifest branches fatal=False exactly as upstream.
class ESPNIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "ESPN"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:(?:(?:\w+\.)+)?espn\.go|(?:www\.)?espn)\.com/(?:(?:video/(?:clip|iframe/twitter)|)(?:.*?\?.*?\bid=|/_/id/)|[^/]+/video/)|(?:www\.)espnfc\.(?:com|us)/(?:video/)?[^/]+/\d+/video/)(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto resp = ctx.json(
            "http://api-app.espn.com/v1/video/clips/" + video_id,
            video_id);
        const Value videos =
            espn40_require(*resp, "videos", "videos list");
        if (!videos.is_array() || videos.as_array().empty())
            throw ExtractorError("Missing clip (videos[0])");
        const Value clip = videos.as_array()[0];
        // Python clip['headline'] (KeyError -> ExtractorError).
        std::string title =
            espn40_require_str(clip, "headline", "headline");

        std::set<std::string> format_urls;
        std::vector<Value> formats;
        // Python extract_source(source_url, source_id=None).
        auto extract_source = [&](const std::string& source_url,
                                  const std::optional<std::string>&
                                      source_id) {
            if (format_urls.count(source_url)) return;
            format_urls.insert(source_url);
            std::string ext =
                determine_ext(source_url).value_or("unknown_video");
            if (ext == "smil") {
                ManifestOpts opts;
                opts.fatal = false;
                auto fmts = ctx.smil_formats(source_url, video_id, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
            } else if (ext == "f4m") {
                ManifestOpts opts;
                opts.fatal = false;
                opts.f4m_id = source_id;
                auto fmts = ctx.f4m_formats(source_url, video_id, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
            } else if (ext == "m3u8") {
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.entry_protocol = "m3u8_native";
                opts.m3u8_id = source_id;
                opts.fatal = false;
                auto fmts = ctx.m3u8_formats(source_url, video_id, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
            } else {
                Value f = Value::object({{"url", Value(source_url)}});
                espn40_set_str(f, "format_id", source_id);
                // Python re.search(r'(\d+)p(\d+)_(\d+)k\.', source_url)
                auto m = findall_regex(R"((\d+)p(\d+)_(\d+)k\.)",
                                       source_url);
                if (!m.empty() && m[0].size() >= 4) {
                    f.set("height",
                          Value(std::stoll(m[0][1])));
                    f.set("fps", Value(std::stoll(m[0][2])));
                    f.set("tbr", Value(std::stoll(m[0][3])));
                }
                if (source_id && *source_id == "mezzanine")
                    f.set("quality", Value(1));
                formats.push_back(f);
            }
        };
        // Python traverse_source(source, base_source_id=None),
        // recursive; 'alert' keys skipped at every level, string
        // leaves take the *parent* base id (see header quirk note),
        // non-str/non-dict leaves ignored as upstream.
        std::function<void(const Value&,
                           const std::optional<std::string>&, int)>
            traverse_source = [&](const Value& source,
                                  const std::optional<std::string>&
                                      base_source_id,
                                  int depth) {
                if (!source.is_object() || depth > 32) return;
                for (const auto& [src_id, src_item] :
                     source.as_object()) {
                    if (src_id == "alert") continue;
                    if (src_item.is_string()) {
                        extract_source(src_item.as_string(),
                                       base_source_id);
                    } else if (src_item.is_object()) {
                        traverse_source(
                            src_item,
                            base_source_id
                                ? std::optional<std::string>(
                                      *base_source_id + "-" + src_id)
                                : std::optional<std::string>(src_id),
                            depth + 1);
                    }
                }
            };
        const Value* links = espn40_get(clip, "links");
        if (links) {
            if (const Value* source = espn40_get(*links, "source"))
                traverse_source(*source, std::nullopt, 0);
            if (const Value* mobile = espn40_get(*links, "mobile"))
                traverse_source(*mobile, std::nullopt, 0);
        }

        Value out = Value::object({
            {"id", Value(video_id)},
            {"title", Value(title)},
            {"formats", espn40_formats_array(formats)},
        });
        // Python clip.get('caption') or clip.get('description').
        auto description = espn40_str(clip, "caption");
        if (!description || description->empty())
            description = espn40_str(clip, "description");
        espn40_set_str(out, "description", description);
        espn40_set_str(out, "thumbnail",
                       espn40_str(clip, "thumbnail"));
        // Python unified_timestamp(clip.get('originalPublishDate'))
        // / int_or_none(clip.get('duration')): null when absent.
        auto publish_date = espn40_str(clip, "originalPublishDate");
        espn40_set_ll(out, "timestamp",
                      publish_date ? unified_timestamp(*publish_date)
                                   : std::nullopt);
        const Value* duration_value = espn40_get(clip, "duration");
        espn40_set_ll(out, "duration",
                      duration_value ? int_or_none(*duration_value)
                                     : std::nullopt);
        return out;
    }
};

// ---- ESPNArticleIE ----
// Upstream suitable() override (exclude ESPN/WatchESPN) is ported;
// the definition sits after WatchESPNIE, which it references.
class ESPNArticleIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "ESPNArticle"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:espn\.go|(?:www\.)?espn)\.com/(?:[^/]+/)*(?P<id>[^/]+))RE";
    }
    bool suitable(const std::string& url) const override;
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        auto found = ctx.search_group(
            {R"RE(class=(["']).*?video-play-button.*?\1[^>]+data-id=["'](?P<id>\d+))RE"},
            webpage, "video id", "id");
        if (!found)
            throw ExtractorError("Unable to extract video id");
        return url_result(
            "http://espn.go.com/video/clip?id=" + *found,
            std::string("ESPN"));
    }
};

// ---- FiveThirtyEightIE ----
// No deviation beyond null-drop conventions (none apply: the result
// is a bare url_result to AbcNewsVideo, group10).
class FiveThirtyEightIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "FiveThirtyEight"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?fivethirtyeight\.com/features/(?P<id>[^/?#]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        auto embed_url = ctx.search(
            {R"RE(<iframe[^>]+src=["'](https?://fivethirtyeight\.abcnews\.go\.com/video/embed/\d+/\d+))RE"},
            webpage, "embed url");
        if (!embed_url || !embed_url->is_string())
            throw ExtractorError("Unable to extract embed url");
        return url_result(embed_url->as_string(),
                          std::string("AbcNewsVideo"));
    }
};

// ---- ESPNCricInfoIE ----
// Deviation: HLS manifest fetch keeps upstream's fatal=True default.
// duration is passed through raw as upstream (null when absent).
class ESPNCricInfoIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "ESPNCricInfo"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?espncricinfo\.com/(?:cricket-)?videos?/[^#$&?/]+-(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto resp = ctx.json(
            "https://hs-consumer-api.espncricinfo.com/v1/pages/video/"
            "video-details?videoId=" +
                video_id,
            video_id);
        const Value data =
            espn40_require(*resp, "video", "video data");
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        if (const Value* playbacks = espn40_get(data, "playbacks");
            playbacks && playbacks->is_array()) {
            for (const auto& item : playbacks->as_array()) {
                auto type = espn40_str(item, "type");
                auto item_url = espn40_str(item, "url");
                if (!type || !item_url || item_url->empty()) continue;
                if (*type == "HLS") {
                    auto res = ctx.m3u8_formats_and_subtitles(
                        *item_url, video_id);
                    formats.insert(formats.end(), res.first.begin(),
                                   res.first.end());
                    subtitles =
                        merge_subtitles({res.second}, subtitles);
                } else if (*type == "AUDIO") {
                    formats.push_back(Value::object({
                        {"url", Value(*item_url)},
                        {"vcodec", Value("none")},
                    }));
                }
            }
        }
        Value out = Value::object({
            {"id", Value(video_id)},
            {"formats", espn40_formats_array(formats)},
            {"subtitles", subtitles},
        });
        espn40_set_str(out, "title", espn40_str(data, "title"));
        espn40_set_str(out, "description",
                       espn40_str(data, "summary"));
        // Python unified_strdate(dict_get(data, ('publishedAt',
        // 'recordedAt'))) -- dict_get skips falsey values.
        Value date = dict_get(
            data, {Value("publishedAt"), Value("recordedAt")});
        espn40_set_str(out, "upload_date",
                       date.is_string()
                           ? unified_strdate(date.as_string())
                           : std::nullopt);
        // Python 'duration': data_json.get('duration') (raw value,
        // null when absent).
        const Value* duration_value = espn40_get(data, "duration");
        out.set("duration", duration_value ? *duration_value : Value());
        return out;
    }
};

// ---- WatchESPNIE (AdobePassIE upstream; stubbed, see header) ----
// Deviations: MVPD auth + DTC cookie/JWT stubbed with placeholders,
// downstream requests still executed; _API_KEY / _SOFTWARE_STATEMENT
// / asset apikey are placeholders; JSON POST bodies compact.
class WatchESPNIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "WatchESPN"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?espn\.com/(?:watch|espnplus)/player/_/id/(?P<id>[0-9a-f]{8}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{4}-[0-9a-f]{12}))RE";
    }

    // Python _call_bamgrid_api(path, video_id, payload, headers):
    // Bearer placeholder API key unless Authorization already set;
    // 'token' payload is form-encoded, everything else JSON.
    Value call_bamgrid_api(
        ExtractContext& ctx, const std::string& path,
        const std::string& video_id,
        const std::vector<std::pair<std::string, Value>>& payload,
        std::map<std::string, std::string> headers) {
        if (!headers.count("Authorization"))
            headers["Authorization"] =
                std::string("Bearer ") + kEspn40PlaceholderApiKey;
        std::string body;
        if (path == "token") {
            std::vector<std::pair<std::string, std::vector<std::string>>>
                pairs;
            for (const auto& [k, v] : payload)
                pairs.push_back(
                    {k, {v.is_string() ? v.as_string() : v.dump()}});
            body = url_encode(pairs);
        } else {
            Value obj = Value::object({});
            for (const auto& [k, v] : payload) obj.set(k, v);
            body = obj.dump();
        }
        return espn40_post_json(
            ctx, "https://espn.api.edge.bamgrid.com/" + path, video_id,
            body, headers);
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto cdn_resp = ctx.json(
            "https://watch-cdn.product.api.espn.com/api/product/v3/"
            "watchespn/web/playback/event?id=" +
                video_id,
            video_id);
        const Value cdn_data = *cdn_resp;
        const Value video_data =
            espn40_require(cdn_data, "playbackState", "playback state");
        // Python 'DTC' in video_data.get('sourceId') TypeErrors when
        // sourceId is missing/non-string -> ExtractorError here.
        auto source_id = espn40_str(video_data, "sourceId");
        if (!source_id)
            throw ExtractorError("Missing sourceId");
        std::string m3u8_url;
        Value http_headers = Value::object({});

        if (source_id->find("DTC") != std::string::npos) {
            // ESPN+ subscription branch. Deviation: cookie/JWT
            // stubbed (see header); refresh + bamgrid exchange +
            // playback requests still executed with placeholders.
            Value refresh = espn40_post_json(
                ctx,
                "https://registerdisney.go.com/jgc/v6/client/"
                "ESPN-ONESITE.WEB-PROD/guest/refresh-auth",
                std::nullopt,
                Value::object({{"refreshToken",
                                Value(kEspn40PlaceholderRefreshToken)}})
                    .dump(),
                {{"Content-Type", "application/json"}},
                std::string("Refreshing token"));
            std::string id_token = espn40_path_str(
                                       refresh,
                                       {"data", "token", "id_token"})
                                       .value_or("");
            if (id_token.empty())
                throw ExtractorError("Missing id_token");
            Value assertion_resp = call_bamgrid_api(
                ctx, "devices", video_id,
                {{"deviceFamily", Value("android")},
                 {"applicationRuntime", Value("android")},
                 {"deviceProfile", Value("tv")},
                 {"attributes", Value::object({})}},
                {{"Content-Type",
                  "application/json; charset=UTF-8"}});
            std::string assertion = espn40_require_str(
                assertion_resp, "assertion", "device assertion");
            Value token_resp = call_bamgrid_api(
                ctx, "token", video_id,
                {{"subject_token", Value(assertion)},
                 {"subject_token_type",
                  Value("urn:bamtech:params:oauth:token-type:device")},
                 {"platform", Value("android")},
                 {"grant_type",
                  Value("urn:ietf:params:oauth:grant-type:token-"
                        "exchange")}},
                {});
            std::string token = espn40_require_str(
                token_resp, "access_token", "access token");
            assertion_resp = call_bamgrid_api(
                ctx, "accounts/grant", video_id,
                {{"id_token", Value(id_token)}},
                {{"Authorization", token},
                 {"Content-Type",
                  "application/json; charset=UTF-8"}});
            assertion = espn40_require_str(assertion_resp, "assertion",
                                           "account assertion");
            token_resp = call_bamgrid_api(
                ctx, "token", video_id,
                {{"subject_token", Value(assertion)},
                 {"subject_token_type",
                  Value("urn:bamtech:params:oauth:token-type:account")},
                 {"platform", Value("android")},
                 {"grant_type",
                  Value("urn:ietf:params:oauth:grant-type:token-"
                        "exchange")}},
                {});
            token = espn40_require_str(token_resp, "access_token",
                                       "access token");
            std::string video_href = espn40_require_str(
                video_data, "videoHref", "video href");
            // Python videoHref.format(scenario='browser~ssai').
            std::string playback_url = espn40_replace_all(
                video_href, "{scenario}", "browser~ssai");
            auto playback = ctx.json(
                playback_url, video_id, true, std::nullopt, {},
                {{"Accept",
                  "application/vnd.media-service+json; version=5"},
                 {"Authorization", token}});
            const Value* complete =
                espn40_path(*playback, {"stream", "complete"});
            if (!complete || !complete->is_array() ||
                complete->as_array().empty())
                throw ExtractorError("Missing stream.complete[0]");
            m3u8_url = espn40_require_str(complete->as_array()[0],
                                          "url", "stream url");
            http_headers.set("authorization", Value(token));
        } else if (*source_id == "ESPN_FREE") {
            // No login required. Deviation: asset apikey placeholder.
            auto asset = ctx.json(
                "https://watch.auth.api.espn.com/video/auth/media/" +
                    video_id + "/asset?apikey=" +
                    kEspn40PlaceholderAssetApiKey,
                video_id);
            m3u8_url =
                espn40_require_str(*asset, "stream", "stream url");
        } else {
            // TV provider required. Deviation: AdobePass MVPD auth
            // stubbed (placeholder token + placeholder software
            // statement); asset POST still made, real service
            // rejects it. rating=None upstream -> "" here.
            std::string resource = espn40_mvpd_resource(
                "espn1", espn40_str(video_data, "name").value_or(""),
                video_id, "");
            std::string auth = espn40_mvpd_auth(
                ctx, url, video_id, "ESPN", resource,
                kEspn40PlaceholderSoftwareStatement);
            // Python data=f'adobeToken={quote_plus(b64encode(auth))}'
            // '&drmSupport=HLS'
            std::string body =
                "adobeToken=" +
                url_quote_plus(espn40_b64encode(auth)) +
                "&drmSupport=HLS";
            Value asset = espn40_post_json(
                ctx,
                "https://watch.auth.api.espn.com/video/auth/media/" +
                    video_id + "/asset?apikey=" +
                    kEspn40PlaceholderAssetApiKey,
                video_id, body, {});
            m3u8_url =
                espn40_require_str(asset, "stream", "stream url");
        }

        M3u8Opts opts;
        opts.ext = "mp4";
        opts.m3u8_id = "hls";
        auto res =
            ctx.m3u8_formats_and_subtitles(m3u8_url, video_id, opts);
        Value out = Value::object({
            {"id", Value(video_id)},
            {"formats", espn40_formats_array(res.first)},
            {"subtitles", res.second},
            {"http_headers", http_headers},
        });
        espn40_set_str(out, "title", espn40_str(video_data, "name"));
        espn40_set_str(out, "thumbnail",
                       espn40_str(video_data, "posterHref"));
        // Python traverse_obj(cdn_data, ('tracking', 'duration')).
        Value duration = traverse_obj(
            cdn_data,
            TravPath{TravKey::str_key("tracking"),
                     TravKey::str_key("duration")});
        out.set("duration", duration);  // null when absent, as upstream
        return out;
    }
};

// Python: False if (ESPNIE.suitable(url) or
// WatchESPNIE.suitable(url)) else super().suitable(url).
bool ESPNArticleIE::suitable(const std::string& url) const {
    if (ESPNIE().suitable(url) || WatchESPNIE().suitable(url))
        return false;
    return InfoExtractor::suitable(url);
}

}  // namespace

// Registration order (proposed; coordinator merges with group40):
// ESPN and WatchESPN precede ESPNArticle. With the suitable()
// override above this is no longer load-bearing, but the order is
// kept: it deviates from upstream file order, where WatchESPN
// comes last, and first-match dispatch stays correct even if the
// override is ever dropped. FiveThirtyEight / ESPNCricInfo are
// host-disjoint (fivethirtyeight.com / espncricinfo.com) and may
// sit anywhere; upstream relative order is kept for them.
void register_espn_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<ESPNIE>());
    out.push_back(std::make_shared<WatchESPNIE>());
    out.push_back(std::make_shared<ESPNArticleIE>());
    out.push_back(std::make_shared<FiveThirtyEightIE>());
    out.push_back(std::make_shared<ESPNCricInfoIE>());
}

void register_group40_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    register_radiofrance_extractors(out);
    register_tencent_extractors(out);
    register_espn_extractors(out);
}

}  // namespace ytdlp
