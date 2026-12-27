// Site extractors, name-based batch 4: RedGifs + RTVCPlay +
// Safari + Weibo + Wistia + AbemaTV + ArchiveOrg +
// YoutubeWebArchive + CBS + ParamountPressExpress (21 classes).
// Integration assigns the group number later. See
// extractor_base.hpp for conventions. Deviations noted at each
// extractor; no hardcoded secrets transcribed (placeholders
// where upstream has key material). Registration order is
// load-bearing within rtvcplay/safari (see part A); do not
// sort by ie_key.
#include "extractors_redgifs_rtvcplay_safari_weibo_wistia_abematv_archiveorg_cbs.hpp"

// Site extractors, name-based batch4 (draft part A): redgifs
// (redgifs.py, 286 lines upstream) + rtvcplay (rtvcplay.py, 286
// lines upstream) + safari (safari.py, 255 lines upstream). See
// extractor_base.hpp and the batch3 group file
// (extractors_lsm_mailru_mediasite_niconicochannelplus_panopto_
// rcs_rcti.cpp) for the conventions. Deviations from Python are
// noted inline and in the header blocks below. All network access
// goes through the injected fetcher; tests serve canned fixtures
// only, no real site is contacted.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the
// batch4 group file inside `namespace ytdlp { namespace { ... } }`
// (splitting at the three site banners if other parts land
// between them) and declaring register_batch4_a_extractors() in
// the group header. It includes only public helper headers; no
// core/shared files were edited for this draft. No redgifs /
// rtvcplay / safari extractor exists elsewhere in the tree (grep
// over src/tests/scripts for redgifs|rtvcplay|safaribooksonline:
// no hits; the Safari url_result below points at the existing
// Kaltura extractor by ie_key hint only), so there is no
// cross-group ordering constraint beyond the relative order
// below. Helper names are a_-prefixed to avoid collisions with
// the other batch4 parts.
//
// Classes (9 registered; definitions in upstream file order):
//   redgifs.py: RedGifs, RedGifsSearch, RedGifsUser.
//     RedGifsBaseIE is a plain struct (not registered).
//   rtvcplay.py: RTVCPlay, RTVCPlayEmbed, RTVCKaltura.
//     RTVCPlayBaseIE is a plain struct (not registered).
//   safari.py: Safari, SafariApi, SafariCourse.
//     SafariBaseIE is a plain struct (not registered).
// ie_key() is the class name without 'IE' everywhere, NOT
// IE_NAME (so Safari/SafariApi/SafariCourse, not
// 'safari'/'safari:api'/'safari:course'); the url_result ie_key
// hints use the same convention, as in batch1-3. Upstream
// SafariApiIE returns SafariIE.ie_key() == 'safari' and
// SafariCourseIE returns SafariApiIE.ie_key() == 'safari:api';
// here those hints are 'Safari' / 'SafariApi' to match the
// registered keys. RedGifs' extractor_key 'RedGifs' and Safari's
// 'Kaltura' hint already match upstream.
//
// Registration order IS load-bearing here, and it is NOT plain
// _extractors.py order for safari (see below):
//   RedGifs, RedGifsSearch, RedGifsUser,
//   RTVCKaltura, RTVCPlayEmbed, RTVCPlay,
//   SafariApi, Safari, SafariCourse
// The overlaps that make order matter, all proven in the oracle:
//   - RTVCPlay's upstream _VALID_URL guards the category with
//     the negative lookahead (?!embed), which PyRegex cannot
//     express, so the lookahead is dropped here. The widened
//     pattern also matches /embed/<id> (category 'embed'), so
//     RTVCPlayEmbed must register before RTVCPlay. That is also
//     upstream _extractors.py order (RTVCKaltura, RTVCPlayEmbed,
//     RTVCPlay), where the lookahead makes the order moot.
//     Side effect of dropping the lookahead: a category merely
//     starting with 'embed' (e.g. /embedfoo/<id>), which
//     upstream rejects outright, matches RTVCPlay here.
//   - SafariCourseIE.suitable() upstream returns False whenever
//     SafariIE or SafariApiIE matches, because the course
//     pattern overlaps both: library/view/<slug>/<course>/
//     <part>.html matches SafariCourse with id=<course>,
//     api/v1/book/<course>/chapter/<part>.html matches it with
//     id=<course>, and videos/<slug>/<course>/<reference>
//     matches it with id=<course>. The C++ suitable() is
//     non-virtual, so the override is emulated by registering
//     SafariCourse AFTER SafariApi and Safari (upstream
//     _extractors.py order is SafariApi, SafariCourse, Safari,
//     which only works because of the suitable() override; do
//     not "fix" this back to upstream order).
// Everything else is disjoint: the three redgifs paths
// (watch|ifr / browse? / users/), RTVCKaltura's media.rtvc.gov.co
// host vs rtvcplay.co, Safari vs SafariApi (library/view|videos
// vs api/v1/book), and the three sites' hosts against each
// other. Keep the patterns otherwise verbatim: the unanchored
// tails are upstream's. The (?x) verbose patterns in safari.py
// are flattened to their exact non-verbose equivalents (PyRegex
// does not implement verbose mode; batch3 precedent). No
// _EMBED_REGEX exists in any of the three modules, so none is
// ported.
//
// Secrets: no hardcoded secret is transcribed. The RedGifs
// temporary OAuth token is runtime-issued and merely forwarded
// as an Authorization header (tests use a PLACEHOLDER_TOKEN
// fixture value). Safari's _PARTNER_ID/_UICONF_ID are public
// Kaltura widget identifiers that upstream embeds in the
// mwEmbedFrame URL itself, not credentials, so they are kept
// verbatim; the kaltura_session token Safari would fetch when
// logged in is never requested (login not ported, see safari
// header).
//
// Fetcher limits: the injected fetcher carries url / video_id /
// data / query / headers and returns body + final_url, but has
// no HTTP status, method, cookies or geo. Consequences, noted
// at each site: RedGifs' retry-on-401 becomes retry-once-on-any-
// fetch-failure with a token refresh; Safari login/cookie
// handling (_perform_login, _NETRC_MACHINE, cookie jar) is not
// ported at all; no extractor here needs geo or a non-GET
// method upstream, so nothing else is approximated. Null-valued
// keys Python would emit are dropped throughout (null-drop
// convention); always-present upstream keys (formats, entries,
// categories, age_limit, is_live, ...) stay.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH4_A_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch4_draft_a.cpp batch4_draft_a_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o ./test_batch4_a_bin
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {
namespace {

// ---- small Value helpers (a_-prefixed) ----

const Value* a_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
// Copy verbatim, dropping null (null-drop convention).
void a_set_value(Value& out, const char* key, const Value* v) {
    if (v && !v->is_null()) out.set(key, v->deep_copy());
}
void a_set_str(Value& out, const char* key,
               const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void a_set_ll(Value& out, const char* key,
              const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
// Python parent[key] where the result is subscripted/iterated:
// KeyError/TypeError/AttributeError -> ExtractorError.
const Value& a_require(const Value& parent, const char* key,
                       const std::string& video_id) {
    const Value* v = a_get(parent, key);
    if (!v)
        throw ExtractorError(
            std::string("Unable to extract ") + key, false, "",
            video_id);
    return *v;
}
// traverse_obj(parent, (k1, k2, ...)): nullptr when any step is
// missing or not a dict.
const Value* a_path(const Value& parent,
                    std::initializer_list<const char*> keys) {
    const Value* cur = &parent;
    for (const char* key : keys) {
        cur = a_get(*cur, key);
        if (!cur) return nullptr;
    }
    return cur;
}
// Elements traverse_obj's `...` step would yield: list items, or
// dict values in insertion order; anything else yields nothing.
std::vector<const Value*> a_traverse_items(const Value* v) {
    std::vector<const Value*> out;
    if (!v) return out;
    if (v->is_array())
        for (const Value& e : v->as_array()) out.push_back(&e);
    else if (v->is_object())
        for (const auto& [k, e] : v->as_object()) {
            (void)k;
            out.push_back(&e);
        }
    return out;
}
// Python int_or_none(d.get(key)).
std::optional<long long> a_int_field(const Value& parent,
                                     const char* key) {
    const Value* v = a_get(parent, key);
    if (!v) return std::nullopt;
    return int_or_none(*v);
}
// Python str(v) for f-string interpolation of a JSON scalar
// (None -> 'None', True -> 'True' via str_or_none).
std::string a_py_str(const Value* v) {
    if (!v || v->is_null()) return "None";
    if (v->is_string()) return v->as_string();
    if (auto s = str_or_none(*v)) return *s;
    return "None";
}
std::string a_lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
std::optional<std::string> a_opt_string(
    const std::optional<Value>& v) {
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}

// ===== redgifs =====
// Deviations from Python (also noted inline):
//  - The temporary-token cache is per extractor instance here;
//    upstream _API_HEADERS is a class attribute shared by all
//    three RedGifs extractors (and mutated in place), so a token
//    fetched by RedGifs is reused by RedGifsSearch upstream but
//    re-fetched here. Within one extractor the caching matches.
//  - _call_api retries once only on HTTP 401 upstream. The
//    fetcher reports no status, so any fetch failure on the
//    first attempt triggers the token refresh + one retry here
//    (a 404/network error is retried once where upstream would
//    raise immediately; the second failure propagates either
//    way). An 'error' payload is not a fetch failure and is not
//    retried, as upstream.
//  - OnDemandPagedList is eager here: pages are fetched until a
//    short page (< _PAGE_SIZE entries), capped at 1000 pages
//    (ExtractorError past that; upstream is lazy and uncapped,
//    bounded only by the caller's playlist slicing). A ?page=N
//    query still fetches exactly one page, and the upstream
//    off-by-one is kept verbatim: _paged_entries passes N to
//    _fetch_page, which requests API page N+1 (so ?page=2 reads
//    API page 3; ?page=0 is falsy and pages from the start).
//  - Null keys dropped: id/uploader/timestamp/duration/
//    view_count/like_count/tags and format width/height when
//    None upstream. Always present: webpage_url, extractor_key,
//    extractor, title ('RedGifs' fallback), categories ([] when
//    no tags), age_limit, formats.
//  - Python crashes become ExtractorError: gif_data not a dict,
//    urls missing/not a dict, a format URL present while height
//    is missing/non-numeric (upstream min(None, ...)), tags a
//    list with non-string items (upstream ' '.join TypeError),
//    auth/data payloads not dicts, gifs missing/not a list.
//    A string tags value keeps upstream's ' '.join-over-chars
//    title (byte-wise here, code-point-wise upstream).

struct RedGifsBase {
    static constexpr int kPageSize = 80;  // _PAGE_SIZE

    // Python: _API_HEADERS['authorization'], once fetched.
    std::optional<std::string> a_token;

    // Python: _parse_gif_data.
    Value parse_gif_data(const Value& gif_data) {
        if (!gif_data.is_object())
            throw ExtractorError("Unable to extract gif data");
        const Value* video_id = a_get(gif_data, "id");
        std::optional<long long> orig_height =
            a_int_field(gif_data, "height");
        // try_get(gif_data, lambda x: x['width'] / orig_height):
        // only a numeric width over a non-zero height survives.
        std::optional<double> aspect_ratio;
        const Value* width = a_get(gif_data, "width");
        if (width && width->is_number() && orig_height &&
            *orig_height != 0)
            aspect_ratio =
                width->as_number() / static_cast<double>(*orig_height);

        const Value& urls = a_require(gif_data, "urls",
                                      a_py_str(video_id));
        if (!urls.is_object())
            throw ExtractorError("Unable to extract urls", false, "",
                                 a_py_str(video_id));
        // _FORMATS, in upstream dict order; quality() is the
        // index in ('gif', 'sd', 'hd').
        static const std::pair<const char*, std::optional<long long>>
            kFormats[] = {{"gif", 250}, {"sd", 480}, {"hd", std::nullopt}};
        Value formats = Value::array({});
        for (const auto& [format_id, cap] : kFormats) {
            const Value* video_url = a_get(urls, format_id);
            if (!video_url || !video_url->truthy()) continue;
            if (!orig_height)
                throw ExtractorError(
                    "Unable to extract height", false, "",
                    a_py_str(video_id));
            long long height =
                std::min(*orig_height, cap.value_or(*orig_height));
            Value fmt = Value::object({});
            fmt.set("url", video_url->deep_copy());
            fmt.set("format_id", Value(format_id));
            if (aspect_ratio)
                a_set_ll(fmt, "width",
                         int_or_none(Value(height * *aspect_ratio)));
            fmt.set("height", Value(height));
            fmt.set("quality",
                    Value(qualities_quality({"gif", "sd", "hd"},
                                            format_id)));
            formats.as_array().push_back(std::move(fmt));
        }

        const Value* tags = a_get(gif_data, "tags");
        std::string title;
        if (tags && tags->is_array()) {
            for (const Value& tag : tags->as_array()) {
                if (!tag.is_string())
                    throw ExtractorError(
                        "Unable to extract tags", false, "",
                        a_py_str(video_id));
                if (!title.empty()) title += " ";
                title += tag.as_string();
            }
        } else if (tags && tags->is_string()) {
            // ' '.join('ab') == 'a b' upstream.
            for (char c : tags->as_string()) {
                if (!title.empty()) title += " ";
                title += c;
            }
        } else if (tags && tags->truthy()) {
            throw ExtractorError("Unable to extract tags", false, "",
                                 a_py_str(video_id));
        }
        if (title.empty()) title = "RedGifs";

        Value out = Value::object({});
        a_set_value(out, "id", video_id);
        out.set("webpage_url",
                Value("https://redgifs.com/watch/" +
                      a_py_str(video_id)));
        out.set("extractor_key", Value("RedGifs"));
        out.set("extractor", Value("RedGifs"));
        out.set("title", Value(title));
        a_set_ll(out, "timestamp", a_int_field(gif_data, "createDate"));
        a_set_value(out, "uploader", a_get(gif_data, "userName"));
        a_set_ll(out, "duration", a_int_field(gif_data, "duration"));
        a_set_ll(out, "view_count", a_int_field(gif_data, "views"));
        a_set_ll(out, "like_count", a_int_field(gif_data, "likes"));
        // categories: tags or [] (always present).
        out.set("categories",
                (tags && tags->truthy()) ? tags->deep_copy()
                                         : Value::array({}));
        a_set_value(out, "tags", tags);
        out.set("age_limit", Value(18));
        out.set("formats", std::move(formats));
        return out;
    }

    // Python: _fetch_oauth_token. The token is runtime-issued;
    // nothing secret is hardcoded (fixtures use a placeholder).
    void fetch_oauth_token(ExtractContext& ctx,
                           const std::string& video_id) {
        auto auth = ctx.json(
            "https://api.redgifs.com/v2/auth/temporary", video_id);
        const Value* token =
            auth ? a_get(*auth, "token") : nullptr;
        if (!token || !token->truthy())
            throw ExtractorError("Unable to get temporary token",
                                 false, "", video_id);
        a_token = a_py_str(token);
    }

    // Python: _call_api. See the header for the 401-retry
    // approximation (no HTTP status through the fetcher).
    Value call_api(ExtractContext& ctx, const std::string& ep,
                   const std::string& video_id,
                   const std::map<std::string, std::string>& query = {}) {
        std::optional<Value> data;
        for (bool first_attempt : {true, false}) {
            if (!a_token) fetch_oauth_token(ctx, video_id);
            std::map<std::string, std::string> headers = {
                {"referer", "https://www.redgifs.com/"},
                {"origin", "https://www.redgifs.com"},
                {"content-type", "application/json"},
                {"authorization", "Bearer " + *a_token},
                {"x-customheader",
                 "https://www.redgifs.com/watch/" + video_id},
            };
            try {
                data = ctx.json("https://api.redgifs.com/v2/" + ep,
                                video_id, true, std::nullopt, query,
                                headers);
                break;
            } catch (const ExtractorError&) {
                if (!first_attempt) throw;
                a_token.reset();  // refresh the token, retry once
            }
        }
        if (!data || !data->is_object())
            throw ExtractorError("Unable to extract API response",
                                 false, "", video_id);
        if (const Value* error = a_get(*data, "error"))
            throw ExtractorError(
                "RedGifs said: " + a_py_str(error), true, "",
                video_id);
        return *data;
    }

    // Python: _fetch_page (page is 0-based; the API page is
    // page + 1, which is also where the ?page=N off-by-one
    // comes from).
    std::vector<Value> fetch_page(
        ExtractContext& ctx, const std::string& ep,
        const std::string& item_id,
        std::map<std::string, std::string> query, long long page) {
        query["page"] = std::to_string(page + 1);
        Value data = call_api(ctx, ep, item_id, query);
        const Value& gifs = a_require(data, "gifs", item_id);
        if (!gifs.is_array())
            throw ExtractorError("Unable to extract gifs", false, "",
                                 item_id);
        std::vector<Value> entries;
        for (const Value& entry : gifs.as_array())
            entries.push_back(parse_gif_data(entry));
        return entries;
    }

    // Python: _prepare_api_query + _paged_entries (eager, capped;
    // see header). fields are (name, default) in upstream order;
    // a field with neither query value nor default is dropped.
    Value paged_entries(
        ExtractContext& ctx, const std::string& ep,
        const std::string& item_id, const QueryParams& query,
        const std::vector<std::pair<std::string,
                                    std::optional<std::string>>>&
            fields) {
        std::map<std::string, std::string> api_query;
        for (const auto& [field_name, def] : fields) {
            const auto* values = query.get(field_name);
            std::optional<std::string> val =
                (values && !values->empty())
                    ? std::optional<std::string>((*values)[0])
                    : def;
            if (val) api_query[field_name] = *val;
        }
        std::optional<long long> page;
        if (const auto* values = query.get("page");
            values && !values->empty())
            page = int_or_none(Value((*values)[0]));
        Value entries = Value::array({});
        auto append = [&](std::vector<Value>&& page_entries) {
            size_t n = page_entries.size();
            for (Value& e : page_entries)
                entries.as_array().push_back(std::move(e));
            return n;
        };
        if (page && *page != 0) {
            append(fetch_page(ctx, ep, item_id, api_query, *page));
            return entries;
        }
        for (int p = 0; p < 1000; ++p) {
            size_t n =
                append(fetch_page(ctx, ep, item_id, api_query, p));
            if (static_cast<int>(n) < kPageSize) return entries;
        }
        throw ExtractorError(
            "Pagination exceeded 1000 pages (safety cap)", false,
            "", item_id);
    }
};

class RedGifsIE : public InfoExtractor, public RedGifsBase {
public:
    std::string ie_key() const override { return "RedGifs"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www\.)?redgifs\.com/(?:watch|ifr)/|thumbs2\.redgifs\.com/)(?P<id>[^-/?#\.]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id =
            a_lower(match_id(url).value_or(""));
        Value video_info = call_api(
            ctx, "gifs/" + video_id + "?views=yes", video_id);
        return parse_gif_data(a_require(video_info, "gif", video_id));
    }
};

class RedGifsSearchIE : public InfoExtractor, public RedGifsBase {
public:
    std::string ie_key() const override { return "RedGifsSearch"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?redgifs\.com/browse\?(?P<query>[^#]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        std::string query_str = named["query"];
        // parse_qs takes a URL here; wrap the bare query string
        // (batch3 precedent). Blank values drop, as upstream.
        QueryParams query =
            parse_qs("https://example.com/?" + query_str);
        const auto* tags_values = query.get("tags");
        if (!tags_values || tags_values->empty() ||
            (*tags_values)[0].empty())
            throw ExtractorError("Invalid query tags", true);
        std::string tags = (*tags_values)[0];
        const auto* order_values = query.get("order");
        std::string order = (order_values && !order_values->empty())
                                ? (*order_values)[0]
                                : "trending";
        query.set("search_text", {tags});
        Value entries = paged_entries(
            ctx, "gifs/search", query_str, query,
            {{"search_text", std::nullopt},
             {"order", std::string("trending")},
             {"type", std::nullopt}});
        return playlist_result(
            entries, query_str, tags,
            "RedGifs search for " + tags + ", ordered by " + order);
    }
};

class RedGifsUserIE : public InfoExtractor, public RedGifsBase {
public:
    std::string ie_key() const override { return "RedGifsUser"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?redgifs\.com/users/(?P<username>[^/?#]+)(?:\?(?P<query>[^#]+))?)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        std::string username = named["username"];
        auto query_it = named.find("query");
        std::string playlist_id =
            query_it != named.end()
                ? username + "?" + query_it->second
                : username;
        QueryParams query = parse_qs(
            "https://example.com/?" +
            (query_it != named.end() ? query_it->second : ""));
        const auto* order_values = query.get("order");
        std::string order = (order_values && !order_values->empty())
                                ? (*order_values)[0]
                                : "recent";
        Value entries = paged_entries(
            ctx, "users/" + username + "/search", playlist_id, query,
            {{"order", std::string("recent")},
             {"type", std::nullopt}});
        return playlist_result(
            entries, playlist_id, username,
            "RedGifs user " + username + ", ordered by " + order);
    }
};

// ===== rtvcplay =====
// Deviations from Python (also noted inline):
//  - RTVCPlay's (?!embed) category lookahead is dropped (PyRegex
//    has no lookahead); RTVCPlayEmbed registering first keeps
//    /embed/<id> dispatch identical, at the cost of also
//    matching embed-prefixed categories upstream rejects (see
//    file header).
//  - Null keys dropped: title/description/thumbnail metadata,
//    url_result season/episode fields, format ext when
//    mimetype2ext and determine_ext both come back None.
//    Always present: id, formats, subtitles, is_live (Play and
//    Kaltura; Embed has no is_live upstream either).
//  - Python crashes become ExtractorError: hydration
//    content/currentContent missing, asset_id present but
//    base_url_hls missing/not a string or asset_id not a string
//    (upstream .replace TypeError), hls_url truthy but not a
//    string, podcast episode file / season episode slug missing
//    or not a string. Malformed containers traverse_obj would
//    skip upstream are skipped the same way (sources without a
//    valid url, widgets that are not seasonList, ...); a
//    seasons/audios value that is not a list is treated as
//    absent where upstream would iterate its keys/chars.
//  - urljoin is the shared helper: a protocol-relative episode
//    slug gains the base scheme here, where upstream yt-dlp
//    urljoin returns it verbatim ('//host/...'). Helper-level
//    deviation, not worked around here.
//  - RTVCKaltura with no channel hls skips the m3u8 fetch;
//    upstream calls _extract_m3u8_formats_and_subtitles(None,
//    fatal=False), which returns ([], {}) without fetching.

struct RTVCPlayBase {
    // Python: re.sub(r'"\s*\+\s*"', '', webpage) in
    // _extract_player_config (joins "a" + "b" string literals).
    static std::string remove_string_concat(const std::string& s) {
        std::string out;
        out.reserve(s.size());
        for (size_t i = 0; i < s.size();) {
            if (s[i] == '"') {
                size_t j = i + 1;
                while (j < s.size() &&
                       (s[j] == ' ' || s[j] == '\t' || s[j] == '\n' ||
                        s[j] == '\r' || s[j] == '\f' || s[j] == '\v'))
                    ++j;
                if (j < s.size() && s[j] == '+') {
                    size_t k = j + 1;
                    while (k < s.size() &&
                           (s[k] == ' ' || s[k] == '\t' ||
                            s[k] == '\n' || s[k] == '\r' ||
                            s[k] == '\f' || s[k] == '\v'))
                        ++k;
                    if (k < s.size() && s[k] == '"') {
                        i = k + 1;  // drop the whole '" + "'
                        continue;
                    }
                }
            }
            out += s[i++];
        }
        return out;
    }

    // Python: _extract_player_config.
    Value extract_player_config(ExtractContext& ctx,
                                const std::string& webpage,
                                const std::string& video_id) {
        return search_json(
            R"RE(<script\b[^>]*>[^<]*(?:var|let|const)\s+config\s*=)RE",
            remove_string_concat(webpage), "player_config", video_id,
            "", R"({(?s:.+)})", true, std::nullopt,
            [](const std::string& s) { return js_to_json(s); },
            ctx.warn);
    }

    // Python: _extract_formats_and_subtitles_player_config.
    std::pair<std::vector<Value>, Value>
    extract_formats_and_subtitles_player_config(
        ExtractContext& ctx, const Value& player_config,
        const std::string& video_id) {
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        // traverse_obj(player_config, ('sources', ..., lambda
        // _, v: url_or_none(v['url']))): sources without a valid
        // url are filtered out.
        for (const Value* source :
             a_traverse_items(a_get(player_config, "sources"))) {
            const Value* raw_url = a_get(*source, "url");
            if (!raw_url || !raw_url->is_string()) continue;
            auto source_url = url_or_none(raw_url->as_string());
            if (!source_url) continue;
            const Value* mimetype = a_get(*source, "mimetype");
            auto ext = mimetype2ext(
                (mimetype && mimetype->is_string())
                    ? std::optional<std::string>(mimetype->as_string())
                    : std::nullopt,
                determine_ext(*source_url));
            if (ext && *ext == "m3u8") {
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.fatal = false;
                auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                    *source_url, video_id, opts);
                for (Value& f : fmts)
                    formats.push_back(std::move(f));
                subtitles = merge_subtitles({subs}, subtitles);
            } else {
                Value fmt = Value::object({});
                fmt.set("url", Value(*source_url));
                if (ext) fmt.set("ext", Value(*ext));
                formats.push_back(std::move(fmt));
            }
        }
        return {std::move(formats), std::move(subtitles)};
    }

    static Value formats_value(std::vector<Value>&& formats) {
        Value out = Value::array({});
        for (Value& f : formats)
            out.as_array().push_back(std::move(f));
        return out;
    }
};

class RTVCPlayIE : public InfoExtractor, public RTVCPlayBase {
public:
    std::string ie_key() const override { return "RTVCPlay"; }
    std::string valid_url() const override {
        // Upstream category is (?P<category>(?!embed)[^/]+); the
        // lookahead is dropped (see header), so RTVCPlayEmbed
        // must be registered first.
        return R"RE(https?://(?:www\.)?rtvcplay\.co/(?P<category>[^/]+)/(?:[^?#]+/)?(?P<id>[\w-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        std::string video_id = named["id"];
        std::string category = named["category"];
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage",
                                 false, "", video_id);
        Value state = search_json(
            R"RE(window\.__RTVCPLAY_STATE__\s*=)RE", *webpage,
            "hydration", video_id, "", R"({(?s:.+)})", true,
            std::nullopt,
            [](const std::string& s) { return js_to_json(s); },
            ctx.warn);
        const Value* hydration_ptr =
            a_path(state, {"content", "currentContent"});
        if (!hydration_ptr)
            throw ExtractorError(
                "Unable to extract currentContent", false, "",
                video_id);
        const Value& hydration = *hydration_ptr;

        std::optional<std::string> hls_url;
        const Value* asset_id = a_path(hydration, {"video", "assetid"});
        if (asset_id && asset_id->truthy()) {
            const Value* base = a_get(hydration, "base_url_hls");
            if (!base || !base->is_string() ||
                !asset_id->is_string())
                throw ExtractorError(
                    "Unable to extract base_url_hls", false, "",
                    video_id);
            std::string replaced = base->as_string();
            const std::string placeholder = "[node:field_asset_id]";
            for (size_t pos = replaced.find(placeholder);
                 pos != std::string::npos;
                 pos = replaced.find(placeholder, pos))
                replaced.replace(pos, placeholder.size(),
                                 asset_id->as_string());
            hls_url = replaced;
        } else if (const Value* hls =
                       a_path(hydration, {"channel", "hls"});
                   hls && hls->truthy()) {
            if (!hls->is_string())
                throw ExtractorError("Unable to extract hls", false,
                                     "", video_id);
            hls_url = hls->as_string();
        }

        // traverse_obj(hydration, {...}, get_all=False): the
        // thumbnail tries channel/image/logo/path first, then
        // resource/image/cover_desktop/path.
        Value metadata = Value::object({});
        a_set_value(metadata, "title", a_get(hydration, "title"));
        a_set_value(metadata, "description",
                    a_get(hydration, "description"));
        const Value* thumbnail =
            a_path(hydration, {"channel", "image", "logo", "path"});
        if (!thumbnail || thumbnail->is_null())
            thumbnail = a_path(
                hydration,
                {"resource", "image", "cover_desktop", "path"});
        a_set_value(metadata, "thumbnail", thumbnail);

        // Probably it's a program's page.
        if (!hls_url) {
            // traverse_obj(hydration, ('widgets', lambda _, y:
            // y['type'] == 'seasonList', 'contents'),
            // get_all=False): first seasonList widget's contents.
            const Value* seasons = nullptr;
            for (const Value* widget :
                 a_traverse_items(a_get(hydration, "widgets"))) {
                const Value* type = a_get(*widget, "type");
                if (type && type->is_string() &&
                    type->as_string() == "seasonList") {
                    seasons = a_get(*widget, "contents");
                    break;
                }
            }
            if (!seasons || !seasons->is_array() ||
                seasons->as_array().empty()) {
                const Value* podcast_episodes =
                    a_get(hydration, "audios");
                if (!podcast_episodes ||
                    !podcast_episodes->is_array() ||
                    podcast_episodes->as_array().empty())
                    throw ExtractorError(
                        "Could not find asset_id nor program "
                        "playlist nor podcast episodes",
                        false, "", video_id);
                Value entries = Value::array({});
                for (const Value& episode :
                     podcast_episodes->as_array()) {
                    const Value* file = a_get(episode, "file");
                    if (!file || !file->is_string())
                        throw ExtractorError(
                            "Unable to extract file", false, "",
                            video_id);
                    Value extra = Value::object({});
                    a_set_value(extra, "title",
                                a_get(episode, "title"));
                    // ('description', {clean_html})
                    const Value* description =
                        a_get(episode, "description");
                    if (description && description->is_string())
                        a_set_str(extra, "description",
                                  clean_html(description->as_string()));
                    // ('chapter_number', {float_or_none},
                    //  {int_or_none})
                    if (const Value* chapter =
                            a_get(episode, "chapter_number")) {
                        if (auto f = float_or_none(*chapter))
                            a_set_ll(extra, "episode_number",
                                     int_or_none(Value(*f)));
                    }
                    a_set_ll(extra, "season_number",
                             a_int_field(episode, "season"));
                    entries.as_array().push_back(url_result(
                        file->as_string(), std::nullopt, std::nullopt,
                        std::nullopt, true, extra));
                }
                return playlist_result(entries, video_id, std::nullopt,
                                       std::nullopt, false, metadata);
            }

            Value entries = Value::array({});
            for (const Value& season : seasons->as_array()) {
                // traverse_obj(season, ('contents', ...))
                for (const Value* episode : a_traverse_items(
                         a_get(season, "contents"))) {
                    const Value* slug = a_get(*episode, "slug");
                    if (!slug || !slug->is_string())
                        throw ExtractorError(
                            "Unable to extract slug", false, "",
                            video_id);
                    auto episode_url =
                        urljoin(url, slug->as_string());
                    if (!episode_url)
                        throw ExtractorError(
                            "Unable to extract slug", false, "",
                            video_id);
                    Value extra = Value::object({});
                    a_set_value(extra, "season",
                                a_get(season, "title"));
                    a_set_ll(extra, "season_number",
                             a_int_field(season, "season"));
                    a_set_value(extra, "title",
                                a_get(*episode, "title"));
                    a_set_value(extra, "thumbnail",
                                a_path(*episode, {"image", "cover",
                                                  "path"}));
                    a_set_ll(extra, "episode_number",
                             a_int_field(*episode, "chapter_number"));
                    entries.as_array().push_back(url_result(
                        *episode_url, std::nullopt, std::nullopt,
                        std::nullopt, true, extra));
                }
            }
            return playlist_result(entries, video_id, std::nullopt,
                                   std::nullopt, false, metadata);
        }

        M3u8Opts opts;
        opts.ext = "mp4";  // fatal=True upstream here
        auto [formats, subtitles] =
            ctx.m3u8_formats_and_subtitles(*hls_url, video_id, opts);
        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("formats", formats_value(std::move(formats)));
        out.set("subtitles", std::move(subtitles));
        out.set("is_live", Value(category == "en-vivo"));
        for (const auto& [k, v] : metadata.as_object())
            out.set(k, v.deep_copy());
        return out;
    }
};

class RTVCPlayEmbedIE : public InfoExtractor, public RTVCPlayBase {
public:
    std::string ie_key() const override { return "RTVCPlayEmbed"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?rtvcplay\.co/embed/(?P<id>[\w-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage",
                                 false, "", video_id);
        Value player_config =
            extract_player_config(ctx, *webpage, video_id);
        auto [formats, subtitles] =
            extract_formats_and_subtitles_player_config(
                ctx, player_config, video_id);

        Value metadata = Value::object({});
        const Value* asset_id =
            a_path(player_config, {"rtvcplay", "assetid"});
        if (asset_id && asset_id->truthy()) {
            auto fetched = ctx.json(
                "https://cms.rtvcplay.co/api/v1/video/asset-id/" +
                    a_py_str(asset_id),
                video_id, false);
            if (fetched) metadata = *fetched;
        }

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("formats", formats_value(std::move(formats)));
        out.set("subtitles", std::move(subtitles));
        a_set_value(out, "title", a_get(metadata, "title"));
        a_set_value(out, "description",
                    a_get(metadata, "description"));
        // ('image', ..., 'thumbnail', 'path'), get_all=False:
        // first image entry that has a thumbnail path.
        for (const Value* image :
             a_traverse_items(a_get(metadata, "image"))) {
            const Value* thumbnail =
                a_path(*image, {"thumbnail", "path"});
            if (thumbnail && !thumbnail->is_null()) {
                a_set_value(out, "thumbnail", thumbnail);
                break;
            }
        }
        return out;
    }
};

class RTVCKalturaIE : public InfoExtractor, public RTVCPlayBase {
public:
    std::string ie_key() const override { return "RTVCKaltura"; }
    std::string valid_url() const override {
        return R"RE(https?://media\.rtvc\.gov\.co/kalturartvc/(?P<id>[\w-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage",
                                 false, "", video_id);
        Value player_config =
            extract_player_config(ctx, *webpage, video_id);
        auto [formats, subtitles] =
            extract_formats_and_subtitles_player_config(
                ctx, player_config, video_id);

        Value metadata = Value::object({});
        const Value* channel_id =
            a_path(player_config, {"rtvcplay", "channelId"});
        if (channel_id && channel_id->truthy()) {
            auto fetched = ctx.json(
                "https://cms.rtvcplay.co/api/v1/taxonomy_term/"
                "streaming/" +
                    a_py_str(channel_id),
                video_id, false);
            if (fetched) metadata = *fetched;
        }

        // Upstream fetches this even with no metadata (url None,
        // fatal=False -> no formats); skip the fetch instead.
        const Value* hls = a_path(metadata, {"channel", "hls"});
        if (hls && hls->is_string() && !hls->as_string().empty()) {
            M3u8Opts opts;
            opts.ext = "mp4";
            opts.fatal = false;
            auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                hls->as_string(), video_id, opts);
            for (Value& f : fmts) formats.push_back(std::move(f));
            subtitles = merge_subtitles({subs}, subtitles);
        }

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("formats", formats_value(std::move(formats)));
        out.set("subtitles", std::move(subtitles));
        out.set("is_live", Value(true));
        a_set_value(out, "title", a_get(metadata, "title"));
        a_set_value(out, "description",
                    a_get(metadata, "description"));
        a_set_value(out, "thumbnail",
                    a_path(metadata,
                           {"channel", "image", "logo", "path"}));
        return out;
    }
};

// ===== safari =====
// Deviations from Python (also noted inline):
//  - Login/cookie handling is NOT ported: _perform_login,
//    _LOGIN_URL, _NETRC_MACHINE and LOGGED_IN have no equivalent
//    through the injected fetcher (no cookies, no redirect
//    handling beyond FetchResult::final_url, no POST login
//    flow). LOGGED_IN is therefore always false and the
//    kaltura_session request (flashvars[ks]) is never made; a
//    caller whose fetcher carries a logged-in session still
//    gets the anonymous Kaltura URL. SafariCourse upstream
//    tests are marked 'Requires safaribooksonline account
//    credentials'; the API calls themselves are ported as-is.
//  - SafariCourseIE.suitable() is emulated by registration
//    order (SafariCourse last), not by a suitable() override
//    (see file header). A direct real_extract call on a Safari
//    or SafariApi URL would still run the course path here.
//  - The data-reference-id / data-partner-id / data-ui-id
//    patterns use a tempered-greedy backreference upstream
//    ((["\'])(?P<id>(?:(?!\1).)+)\1); PyRegex cannot express
//    it, so each is rewritten as two quoted-string alternatives
//    (double-quoted first, then single-quoted). Upstream takes
//    the first attribute in the page regardless of quote style;
//    here a double-quoted attribute later in the page wins over
//    a single-quoted one earlier. Values containing the other
//    quote character still work in both.
//  - update_url_query takes a std::map, so the Kaltura query
//    keys come out sorted (flashvars[referenceId], uiconf_id,
//    wid) instead of upstream's insertion order (wid,
//    uiconf_id, flashvars[referenceId]). Same parameters.
//  - Python crashes become ExtractorError: the library/view
//    redirect target not matching _VALID_URL at all (upstream
//    mobj.group on None), SafariApi web_url / natural_key
//    missing or malformed, SafariCourse chapters missing (that
//    one is an upstream ExtractorError already), chapters not a
//    list of strings, title missing. Null title dropped.

struct SafariBase {
    // _API_BASE / _API_FORMAT. _LOGIN_URL / _NETRC_MACHINE /
    // LOGGED_IN are not ported (see header).
    static constexpr const char* kApiBase =
        "https://learning.oreilly.com/api/v1";
    static constexpr const char* kApiFormat = "json";
};

class SafariIE : public InfoExtractor, public SafariBase {
public:
    std::string ie_key() const override { return "Safari"; }
    std::string valid_url() const override {
        // Upstream (?x) pattern, flattened.
        return R"RE(https?://(?:www\.)?(?:safaribooksonline|(?:learning\.)?oreilly)\.com/(?:library/view/[^/]+/(?P<course_id>[^/]+)/(?P<part>[^/?#&]+)\.html|videos/[^/]+/[^/]+/(?P<reference_id>[^-]+-[^/?#&]+)))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        // Public Kaltura widget ids, embedded in the result URL
        // upstream too; not credentials (see file header).
        static constexpr const char* kPartnerId = "1926081";
        static constexpr const char* kUiconfId = "29375172";

        auto [named, groups] = match_valid_url(url);
        std::string reference_id;
        std::string partner_id = kPartnerId;
        std::string ui_id = kUiconfId;
        auto reference_it = named.find("reference_id");
        if (reference_it != named.end()) {
            reference_id = reference_it->second;
        } else {
            std::string video_id =
                named["course_id"] + "-" + named["part"];
            // _download_webpage_handle: body + final URL.
            auto handle = request_webpage(ctx.fetch, url, video_id);
            if (!handle)
                throw ExtractorError("Unable to download webpage",
                                     false, "", video_id);
            std::map<std::string, std::string> redirect_named;
            try {
                redirect_named =
                    match_valid_url(handle->final_url).first;
            } catch (const UnsupportedError&) {
                // Upstream: re.match(...) is None and .group()
                // raises AttributeError.
                throw ExtractorError(
                    "Unable to extract kaltura reference id", false,
                    "", video_id);
            }
            auto redirect_reference =
                redirect_named.find("reference_id");
            if (redirect_reference != redirect_named.end()) {
                reference_id = redirect_reference->second;
            } else {
                reference_id = search_attr(handle->content,
                                           "data-reference-id",
                                           "kaltura reference id",
                                           ctx, std::nullopt)
                                   .value_or("");
            }
            partner_id = search_attr(handle->content,
                                     "data-partner-id",
                                     "kaltura widget id", ctx,
                                     std::string(kPartnerId))
                             .value_or(kPartnerId);
            ui_id = search_attr(handle->content, "data-ui-id",
                                "kaltura uiconf id", ctx,
                                std::string(kUiconfId))
                        .value_or(kUiconfId);
        }

        // LOGGED_IN is always false (login not ported), so the
        // kaltura_session / flashvars[ks] branch never runs.
        std::map<std::string, std::vector<std::string>> query = {
            {"wid", {"_" + partner_id}},
            {"uiconf_id", {ui_id}},
            {"flashvars[referenceId]", {reference_id}},
        };
        return url_result(
            update_url_query(
                "https://cdnapisec.kaltura.com/html5/html5lib/"
                "v2.37.1/mwEmbedFrame.php",
                query),
            std::string("Kaltura"));
    }

private:
    // _search_regex(r'data-...-id=(["\'])(?P<id>(?:(?!\1).)+)\1',
    // ..., group='id'), rewritten as two alternatives (see
    // header). fatal when no default is given, as upstream.
    static std::optional<std::string> search_attr(
        const std::string& webpage, const std::string& attr,
        const std::string& name, ExtractContext& ctx,
        const std::optional<std::string>& def) {
        SearchOpts opts;
        opts.warn = ctx.warn;
        if (def) opts.default_value = Value(*def);
        return a_opt_string(search_regex_group(
            {attr + R"RE(="(?P<id>[^"]+)")RE",
             attr + R"RE(='(?P<id>[^']+)')RE"},
            webpage, name, "id", opts));
    }
};

class SafariApiIE : public InfoExtractor, public SafariBase {
public:
    std::string ie_key() const override { return "SafariApi"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?(?:safaribooksonline|(?:learning\.)?oreilly)\.com/api/v1/book/(?P<course_id>[^/]+)/chapter(?:-content)?/(?P<part>[^/?#&]+)\.html)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        std::string video_id =
            named["course_id"] + "/" + named["part"];
        auto part = ctx.json(url, video_id);
        if (!part)
            throw ExtractorError("Unable to download part JSON",
                                 false, "", video_id);
        const Value& web_url_value =
            a_require(*part, "web_url", video_id);
        if (!web_url_value.is_string())
            throw ExtractorError("Unable to extract web_url", false,
                                 "", video_id);
        std::string web_url = web_url_value.as_string();
        if (web_url.find("library/view") != std::string::npos) {
            // str.replace replaces every occurrence upstream.
            const std::string from = "library/view";
            for (size_t pos = web_url.find(from);
                 pos != std::string::npos;
                 pos = web_url.find(from, pos))
                web_url.replace(pos, from.size(), "videos");
            const Value& natural_keys =
                a_require(*part, "natural_key", video_id);
            if (!natural_keys.is_array() ||
                natural_keys.as_array().size() < 2)
                throw ExtractorError(
                    "Unable to extract natural_key", false, "",
                    video_id);
            std::string second =
                a_py_str(&natural_keys.as_array()[1]);
            // natural_keys[1][:-5] (drops the '.html' suffix).
            if (second.size() > 5)
                second.resize(second.size() - 5);
            else
                second.clear();
            // f'{web_url.rsplit("/", 1)[0]}/...'
            size_t slash = web_url.rfind('/');
            std::string head = slash == std::string::npos
                                   ? web_url
                                   : web_url.substr(0, slash);
            web_url = head + "/" +
                      a_py_str(&natural_keys.as_array()[0]) + "-" +
                      second;
        }
        // Upstream hint is SafariIE.ie_key() == 'safari'; the
        // registered key here is 'Safari' (see file header).
        return url_result(web_url, std::string("Safari"));
    }
};

class SafariCourseIE : public InfoExtractor, public SafariBase {
public:
    std::string ie_key() const override { return "SafariCourse"; }
    std::string valid_url() const override {
        // Upstream (?x) pattern, flattened. Overlaps Safari and
        // SafariApi; registered last to emulate suitable().
        return R"RE(https?://(?:(?:www\.)?(?:safaribooksonline|(?:learning\.)?oreilly)\.com/(?:library/view/[^/]+|api/v1/book|videos/[^/]+)|techbus\.safaribooksonline\.com)/(?P<id>[^/]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string course_id = match_id(url).value_or("");
        auto course_json = ctx.json(
            std::string(kApiBase) + "/book/" + course_id +
                "/?override_format=" + kApiFormat,
            course_id);
        if (!course_json)
            throw ExtractorError("Unable to download course JSON",
                                 false, "", course_id);
        const Value* chapters = a_get(*course_json, "chapters");
        if (!chapters)
            throw ExtractorError(
                "No chapters found for course " + course_id, true,
                "", course_id);
        if (!chapters->is_array())
            throw ExtractorError("Unable to extract chapters",
                                 false, "", course_id);
        Value entries = Value::array({});
        for (const Value& chapter : chapters->as_array()) {
            if (!chapter.is_string())
                throw ExtractorError("Unable to extract chapters",
                                     false, "", course_id);
            // Upstream hint is SafariApiIE.ie_key() ==
            // 'safari:api'; registered key here is 'SafariApi'.
            entries.as_array().push_back(url_result(
                chapter.as_string(), std::string("SafariApi")));
        }
        const Value& course_title =
            a_require(*course_json, "title", course_id);
        Value extra = Value::object({});
        a_set_value(extra, "title", &course_title);
        return playlist_result(entries, course_id, std::nullopt,
                               std::nullopt, false, extra);
    }
};

}  // namespace

void register_batch4_a_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Order is load-bearing (see header): RTVCPlayEmbed before
    // RTVCPlay (dropped (?!embed) lookahead), SafariCourse last
    // (suitable() emulation). RedGifs trio and RTVCKaltura are
    // upstream _extractors.py order; SafariApi before Safari is
    // too, and they are disjoint anyway.
    out.push_back(std::make_shared<RedGifsIE>());
    out.push_back(std::make_shared<RedGifsSearchIE>());
    out.push_back(std::make_shared<RedGifsUserIE>());
    out.push_back(std::make_shared<RTVCKalturaIE>());
    out.push_back(std::make_shared<RTVCPlayEmbedIE>());
    out.push_back(std::make_shared<RTVCPlayIE>());
    out.push_back(std::make_shared<SafariApiIE>());
    out.push_back(std::make_shared<SafariIE>());
    out.push_back(std::make_shared<SafariCourseIE>());
}

}  // namespace ytdlp

// Site extractors, name-based batch4 part B (draft): weibo.py
// (370 lines upstream) + wistia.py (423 lines upstream) +
// abematv.py (496 lines upstream), 8 registered classes.
// Coordinator: paste the anonymous-namespace body into the batch4
// group file inside `namespace ytdlp { namespace { ... } }`,
// declare register_batch4_b_extractors() in the group header and
// call it from the group registration. Self-contained TU; only
// public helper headers; no core/shared files edited. All network
// access goes through the injected fetcher; tests serve canned
// fixtures only, no real site is contacted. None of the eight
// classes exists elsewhere in the tree (grep over src/tests/
// scripts/CMakeLists.txt: only a group15 comment deferring Weibo
// for its visitor-cookie flow), so there is no cross-group
// ordering constraint beyond the relative order below.
//
// Classes (definitions in task/file order; ie_key is the class
// name minus 'IE', NOT IE_NAME -- identical here since none of
// the three files overrides IE_NAME; url_result ie_key hints and
// extractor_key use the same convention, as in batch1-3):
//   weibo.py: Weibo, WeiboVideo, WeiboUser.
//     WeiboBaseIE is a plain struct (not registered), following
//     the batch1/batch2 base-struct precedent; concrete classes
//     inherit InfoExtractor + the base struct.
//   wistia.py: Wistia, WistiaPlaylist, WistiaChannel.
//     WistiaBaseIE is a plain struct (not registered).
//   abematv.py: AbemaTV, AbemaTVTitle.
//     AbemaTVBaseIE is a plain struct (not registered).
//     AbemaLicenseRH is NOT an extractor: upstream it is a
//     networking RequestHandler for the abematv-license://
//     scheme that turns HLS key URIs into decrypted video keys.
//     It is represented here only by the AbemaLicenseRHStub
//     struct below (never registered, never called); see the
//     secrets note.
//
// Registration order follows upstream _extractors.py global
// dispatch order: AbemaTV, AbemaTVTitle, Weibo, WeiboUser,
// WeiboVideo, WistiaChannel, Wistia, WistiaPlaylist (note
// WeiboUser before WeiboVideo and WistiaChannel first, unlike
// file order). The order is NOT load-bearing among these eight:
// no suitable() override exists upstream in any of the three
// modules, and the patterns are pairwise disjoint -- weibo.com
// /\d+/ (Weibo) vs /u/\d+ (WeiboUser) vs /tv/show/ and
// video.weibo.com/show?fid= (WeiboVideo); wistia medias/iframe
// vs playlists vs channel path segments and the wistia: vs
// wistiachannel: schemes; abema.tv video/episode|now-on-air|
// channels/.../slots vs video/title; and the three sites' hosts
// are disjoint. The oracle proves dispatch is unchanged under
// reversed registration. Keep upstream order anyway for fidelity
// when merging with the other batch4 parts. Patterns are kept
// verbatim, including unanchored tails (re.match prefix
// semantics via suitable()); WeiboVideo's two _VALID_URL patterns
// are joined by factoring the common id group (equivalent, and
// avoids a duplicate named group, which PyRegex rejects).
//
// Secrets: NO hardcoded secret is transcribed. abematv.py
// hardcodes key material upstream (the AbemaTVBaseIE application
// -key-secret HMAC key and the AbemaLicenseRH HMAC key / base-N
// table); all of it is replaced by PLACEHOLDER constants below
// and the code paths that need the real values are stubbed:
//   - _generate_aks (the HMAC chain deriving
//     applicationKeySecret) returns a placeholder; the algorithm
//     is not ported because it is useless without the real key.
//   - _get_device_token / _get_media_token return placeholder
//     tokens and perform no network call; _perform_login, the
//     auth cache and netrc handling are not ported (login/cookie
//     flows are out of scope for the injected fetcher, which has
//     no cookie jar, status, method or geo). API calls therefore
//     carry 'Authorization: bearer PLACEHOLDER_DEVICE_TOKEN'.
//     A real deployment must inject real tokens some other way;
//     with placeholders the Abema API calls will be rejected.
//   - AbemaLicenseRHStub::get_videokey_from_ticket throws; the
//     license endpoint is never called and no key is decrypted,
//     so Abema HLS segments keyed via abematv-license:// cannot
//     be downloaded through this port. Format extraction from
//     the manifest itself is unaffected.
// weibo.py and wistia.py hardcode no secrets. The Wistia
// video_password is a user-supplied downloader param upstream
// and is read from ctx.params the same way (never hardcoded).
// Test fixtures use obviously fake values throughout.
//
// Deviations from Python (also noted inline):
//  - _EMBED_REGEX / _extract_embed_urls are not ported (Wistia,
//    WistiaChannel, incl. the wistia_async embed scan, the
//    Teachable exclusion and _extract_from_webpage): there is
//    no embed registry API (batch1 precedent).
//  - Weibo visitor-cookie flow (_update_visitor_cookies) is not
//    ported: the fetcher cannot read/set cookies. When the
//    final URL lands on passport.weibo.com, _weibo_download_json
//    retries the request once without the cookie update (same
//    request count as upstream) and parses whatever returns.
//  - Wistia _get_real_ext cannot issue the HEAD request (the
//    fetcher has no method/status/headers): an asset URL with
//    no determinable extension stays 'bin' (mov still maps to
//    mp4) instead of being sniffed via Content-Type.
//  - Pagination/entries are eager (group convention) with
//    safety caps upstream lacks: 1000 pages for WeiboUser and
//    AbemaTVTitle. A failed page aborts the playlist instead of
//    yielding preceding entries first. The AbemaTV timetable is
//    refetched per extraction instead of cached in a class var.
//  - Null-valued keys Python would emit are dropped (null-drop
//    convention); always-present upstream keys stay (Weibo
//    id/extractor_key/extractor/formats/http_headers/
//    _old_archive_ids, Wistia id/title/formats/thumbnails/
//    subtitles, Abema id/formats/subtitles/is_live/
//    availability). Where upstream info.update() overwrites an
//    earlier value with None (Abema title/description and the
//    episode series/season fields), the key is erased rather
//    than keeping the earlier value. traverse_obj {str} type
//    filters and int_or_none/float_or_none/str_or_none/
//    url_or_none/mimetype2ext transforms are replicated
//    manually. The Weibo title truncation counts UTF-8 code
//    points like Python (the shared truncate_string counts
//    bytes, so it is not used here).
//  - Python KeyError/TypeError/AttributeError crash sites become
//    ExtractorError (noted inline): WeiboVideo mid missing,
//    Wistia media/hashedId/name/assets missing or of the wrong
//    type, an m3u8 asset without a type, Abema channels/
//    playback/hls, series version, a one-item breadcrumb.
//    Values Python copies verbatim stay verbatim where the
//    Value type allows (numbers are doubles, so int/float
//    distinction is lost). playlist_result/url_result helpers
//    take strings, so a non-string Wistia channel/series title
//    or Abema series title/content is stringified (b_py_str).
//  - Weibo fallback formats iterate a set() of URLs upstream
//    (nondeterministic order); here first-seen order is kept,
//    deduped the same. JSON POST bodies are byte-identical to
//    upstream for WeiboVideo (hand-built like upstream); query/
//    header maps are std::map (sorted keys) where Python dicts
//    keep insertion order; the fetcher interface imposes this.
//    write_debug/to_screen are dropped (yes_playlist's screen
//    sink is ctx.screen); report_warning goes through ctx.warn
//    with the bare message (extractor_common convention).
//  - _search_json_ld is a local subset (VideoObject/AudioObject
//    + average_rating + interaction counts, group6 precedent);
//    the TVEpisode/Movie/Article branches and hasPart chapters
//    are not ported. Abema overwrites title/description/id/
//    formats/subtitles/is_live/availability afterwards anyway.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH4_B_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch4_draft_b.cpp batch4_draft_b_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch4_b
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_net.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"
#include <algorithm>
#include <ctime>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {
namespace {

// ---- small Value helpers (b_-prefixed) ----

const Value* b_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
const Value* b_path(const Value& v,
                    const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = b_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
bool b_truthy(const Value* v) { return v && v->truthy(); }
// Copy verbatim, dropping null (null-drop convention).
void b_set_value(Value& out, const char* key, const Value* v) {
    if (v && !v->is_null()) out.set(key, v->deep_copy());
}
void b_set_str(Value& out, const char* key,
               const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void b_set_ll(Value& out, const char* key,
              const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
void b_set_double(Value& out, const char* key,
                  const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
void b_warn(ExtractContext& ctx, const std::string& msg) {
    if (ctx.warn) ctx.warn(msg);
}
// Python _search_regex/_html_search_regex(..., default=None).
SearchOpts b_default_none_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.default_value = Value();
    o.warn = ctx.warn;
    return o;
}
std::optional<std::string> b_opt_string(
    const std::optional<Value>& v) {
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
// Python str(v) for the JSON-shaped values f-strings interpolate.
std::string b_py_str(const Value& v) {
    if (v.is_null()) return "None";
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_string()) return v.as_string();
    if (v.is_number()) {
        double d = v.as_number();
        if (d == static_cast<long long>(d) &&
            d < 9007199254740992.0 && d > -9007199254740992.0)
            return std::to_string(static_cast<long long>(d));
        char buf[64];
        std::snprintf(buf, sizeof(buf), "%.17g", d);
        return buf;
    }
    return v.dump();
}
std::string b_py_str_opt(const Value* v) {
    return v ? b_py_str(*v) : std::string("None");
}
// traverse_obj(..., ('key', {str})): only strings survive.
std::optional<std::string> b_str_field(const Value& v,
                                       const char* key) {
    const Value* p = b_get(v, key);
    if (p && p->is_string()) return p->as_string();
    return std::nullopt;
}
// traverse_obj(..., ('key', {int_or_none})) / int_or_none(v.get()).
std::optional<long long> b_int_field(const Value& v,
                                     const char* key) {
    const Value* p = b_get(v, key);
    if (!p) return std::nullopt;
    return int_or_none(*p);
}
std::optional<double> b_float_field(const Value& v,
                                    const char* key) {
    const Value* p = b_get(v, key);
    if (!p) return std::nullopt;
    return float_or_none(*p);
}
// traverse_obj `...` step: list items, or dict values in
// insertion order; anything else yields nothing.
std::vector<const Value*> b_ellipsis(const Value* v) {
    std::vector<const Value*> out;
    if (!v) return out;
    if (v->is_array())
        for (const Value& e : v->as_array()) out.push_back(&e);
    else if (v->is_object())
        for (const auto& kv : v->as_object())
            out.push_back(&kv.second);
    return out;
}
// Python parent[key] where the result is subscripted/iterated:
// KeyError/TypeError/AttributeError -> ExtractorError.
const Value& b_require(const Value& parent, const char* key,
                       const std::string& video_id) {
    const Value* v = b_get(parent, key);
    if (!v)
        throw ExtractorError(
            std::string("Unable to extract ") + key, false, "",
            video_id);
    return *v;
}
// Python str.replace(old, new): all occurrences.
std::string b_replace_all(std::string s, const std::string& from,
                          const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
bool b_starts_with(const std::string& s, const std::string& p) {
    return s.size() >= p.size() && s.compare(0, p.size(), p) == 0;
}
bool b_ends_with(const std::string& s, const std::string& p) {
    return s.size() >= p.size() &&
           s.compare(s.size() - p.size(), p.size(), p) == 0;
}
// Host part of a URL (Python urlparse(url).netloc, port stripped).
std::string b_host_of(const std::string& url) {
    size_t begin = url.find("://");
    begin = begin == std::string::npos ? 0 : begin + 3;
    size_t end = url.find_first_of("/?#", begin);
    std::string host = url.substr(
        begin, end == std::string::npos ? std::string::npos
                                        : end - begin);
    size_t at = host.rfind('@');
    if (at != std::string::npos) host = host.substr(at + 1);
    size_t colon = host.find(':');
    if (colon != std::string::npos) host = host.substr(0, colon);
    return host;
}

// ===== weibo =====
// Deviations specific to this site are in the file header.

struct WeiboBase {
    // Python: _weibo_download_json. The visitor-cookie update on
    // a passport.weibo.com redirect is not ported (see header);
    // the request is retried once without it.
    static Value weibo_download_json(
        ExtractContext& ctx, const std::string& url,
        const std::string& video_id,
        const std::map<std::string, std::string>& query = {},
        const std::map<std::string, std::string>& headers = {},
        const std::optional<std::string>& data = std::nullopt) {
        std::map<std::string, std::string> merged{
            {"Referer", "https://weibo.com/"}};
        for (const auto& kv : headers) merged[kv.first] = kv.second;
        auto result = request_webpage(ctx.fetch, url, video_id,
                                      std::nullopt, true, data,
                                      merged, query);
        if (!result)
            throw ExtractorError("Unable to download JSON", false,
                                 "", video_id);
        if (b_host_of(result->final_url) ==
            "passport.weibo.com") {
            // Upstream: _update_visitor_cookies(final_url) then
            // re-download. Cookies cannot be set through the
            // fetcher, so this is a bare retry.
            result = request_webpage(ctx.fetch, url, video_id,
                                     std::nullopt, true, data,
                                     merged, query);
            if (!result)
                throw ExtractorError("Unable to download JSON",
                                     false, "", video_id);
        }
        auto parsed = parse_json_ie(result->content, video_id,
                                    nullptr, true, "", false,
                                    ctx.warn);
        if (!parsed)
            throw ExtractorError("Unable to parse JSON", false,
                                 "", video_id);
        return *parsed;
    }

    // Python truncate_string(s, left=72), counting code points.
    static std::string truncate72(const std::string& s) {
        size_t count = 0;
        size_t cut = s.size();
        for (size_t i = 0; i < s.size();) {
            if (count == 69) cut = i;
            unsigned char c = static_cast<unsigned char>(s[i]);
            i += c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
            ++count;
        }
        if (count <= 72) return s;
        return s.substr(0, cut) + "...";
    }

    // traverse_obj(media_info, (..., {url_or_none})): every URL
    // string nested anywhere in the value, first-seen order
    // (upstream collects into a set; see header).
    static void collect_urls(const Value& v,
                             std::vector<std::string>& out,
                             std::set<std::string>& seen) {
        if (v.is_string()) {
            if (auto u = url_or_none(v.as_string()))
                if (seen.insert(*u).second) out.push_back(*u);
        } else if (v.is_array()) {
            for (const Value& e : v.as_array())
                collect_urls(e, out, seen);
        } else if (v.is_object()) {
            for (const auto& kv : v.as_object())
                collect_urls(kv.second, out, seen);
        }
    }

    // Python: _extract_formats.
    static Value extract_formats(ExtractContext& ctx,
                                 const Value& video_info) {
        const Value* media_info =
            b_path(video_info, {"page_info", "media_info"});
        Value empty = Value::object({});
        const Value& media = media_info ? *media_info : empty;

        Value formats = Value::array({});
        // traverse_obj(media_info, ('playback_list',
        //   lambda _, v: url_or_none(v['play_info']['url']),
        //   'play_info', {...})): the filter lambda's KeyError /
        // TypeError is swallowed upstream, dropping the item.
        for (const Value* item :
             b_ellipsis(b_get(media, "playback_list"))) {
            const Value* play_info = b_get(*item, "play_info");
            if (!play_info || !play_info->is_object()) continue;
            const Value* url_v = b_get(*play_info, "url");
            if (!url_v || !url_v->is_string() ||
                !url_or_none(url_v->as_string()))
                continue;
            Value f = Value::object({});
            f.set("url", Value(url_v->as_string()));
            b_set_str(f, "format",
                      b_str_field(*play_info, "quality_desc"));
            b_set_str(f, "format_id",
                      b_str_field(*play_info, "label"));
            // ('mime', {mimetype2ext}): non-string mime yields
            // None upstream (mimetype2ext returns the default).
            if (auto mime = b_str_field(*play_info, "mime"))
                b_set_str(f, "ext", mimetype2ext(mime));
            // ('bitrate', {int_or_none}, filter): 0 is dropped.
            if (auto tbr = b_int_field(*play_info, "bitrate"))
                if (*tbr != 0) f.set("tbr", Value(*tbr));
            b_set_str(f, "vcodec",
                      b_str_field(*play_info, "video_codecs"));
            b_set_ll(f, "fps", b_int_field(*play_info, "fps"));
            b_set_ll(f, "width", b_int_field(*play_info, "width"));
            b_set_ll(f, "height",
                     b_int_field(*play_info, "height"));
            b_set_ll(f, "filesize",
                     b_int_field(*play_info, "size"));
            b_set_str(f, "acodec",
                      b_str_field(*play_info, "audio_codecs"));
            b_set_ll(f, "asr",
                     b_int_field(*play_info, "audio_sample_rate"));
            b_set_ll(f, "audio_channels",
                     b_int_field(*play_info, "audio_channels"));
            formats.as_array().push_back(std::move(f));
        }
        if (!formats.as_array().empty()) return formats;

        // Fallback, should be barely used (upstream comment).
        std::vector<std::string> urls;
        std::set<std::string> seen;
        collect_urls(media, urls, seen);
        for (const std::string& url : urls) {
            if (url.find("label=") == std::string::npos) continue;
            SearchOpts opts;
            opts.default_value =
                Value::array({Value(), Value()});
            opts.warn = ctx.warn;
            auto groups = search_regex_groups(
                {R"RE(label=(?P<fid>\w+)&template=(?P<res>\d+x\d+))RE"},
                url, "format info", {"fid", "res"}, opts);
            std::optional<std::string> format_id, resolution;
            if (groups && groups->is_array() &&
                groups->as_array().size() == 2) {
                format_id = b_opt_string(groups->as_array()[0]);
                resolution = b_opt_string(groups->as_array()[1]);
            }
            Value f = Value::object({});
            f.set("url", Value(url));
            b_set_str(f, "format_id", format_id);
            if (resolution)
                for (const auto& kv :
                     parse_resolution(*resolution))
                    f.set(kv.first, Value(kv.second));
            // traverse_obj(media_info, ('video_details',
            //   lambda _, v: v['label'].startswith(format_id),
            //   {...}), get_all=False): first matching detail;
            // a missing/non-string label (or format_id) makes
            // the lambda raise upstream, dropping the item.
            if (format_id) {
                for (const Value* detail :
                     b_ellipsis(b_get(media, "video_details"))) {
                    auto label = b_str_field(*detail, "label");
                    if (!label ||
                        !b_starts_with(*label, *format_id))
                        continue;
                    b_set_ll(f, "filesize",
                             b_int_field(*detail, "size"));
                    b_set_ll(f, "tbr",
                             b_int_field(*detail, "bitrate"));
                    break;
                }
            }
            formats.as_array().push_back(std::move(f));
        }
        return formats;
    }

    // Python: _parse_video_info.
    static Value parse_video_info(ExtractContext& ctx,
                                  const Value& video_info) {
        // traverse_obj(video_info,
        //   (('id', 'id_str', 'mid'), {str_or_none}, any))
        std::optional<std::string> video_id;
        for (const char* key : {"id", "id_str", "mid"}) {
            const Value* v = b_get(video_info, key);
            if (v && !v->is_null())
                if (auto s = str_or_none(*v)) {
                    video_id = s;
                    break;
                }
        }
        Value out = Value::object({});
        b_set_str(out, "id", video_id);
        out.set("extractor_key", Value("Weibo"));
        out.set("extractor", Value("Weibo"));
        out.set("formats", extract_formats(ctx, video_info));
        out.set("http_headers",
                Value::object(
                    {{"Referer", Value("https://weibo.com/")}}));
        // [make_archive_id('WeiboMobile', video_id)]: the id is
        // interpolated even when None upstream.
        out.set("_old_archive_ids",
                Value::array({Value(
                    "weibomobile " +
                    (video_id ? *video_id : std::string("None")))}));
        b_set_str(out, "display_id",
                  [&]() -> std::optional<std::string> {
                      const Value* v = b_get(video_info, "mblogid");
                      if (!v) return std::nullopt;
                      return str_or_none(*v);
                  }());
        const Value* media_info =
            b_path(video_info, {"page_info", "media_info"});
        // title: first of video_title/kol_title/name that is a
        // non-empty string, newlines flattened, truncated to 72.
        // alt_title: same source, {str} filter, unmodified.
        std::optional<std::string> title, alt_title;
        if (media_info) {
            for (const char* key :
                 {"video_title", "kol_title", "name"}) {
                auto s = b_str_field(*media_info, key);
                if (!alt_title && s && !s->empty()) alt_title = s;
                if (!title && s) {
                    std::string flat =
                        b_replace_all(*s, "\n", " ");
                    std::string truncated = truncate72(flat);
                    if (!truncated.empty()) title = truncated;
                }
                if (title && alt_title) break;
            }
        }
        b_set_str(out, "title", title);
        b_set_str(out, "alt_title", alt_title);
        b_set_str(out, "description",
                  b_str_field(video_info, "text_raw"));
        if (media_info) {
            b_set_ll(out, "duration",
                     b_int_field(*media_info, "duration"));
            b_set_ll(out, "timestamp",
                     b_int_field(*media_info,
                                 "video_publish_time"));
            b_set_ll(out, "view_count",
                     b_int_field(*media_info,
                                 "online_users_number"));
        }
        const Value* page_info = b_get(video_info, "page_info");
        if (page_info) {
            const Value* pic = b_get(*page_info, "page_pic");
            if (pic && pic->is_string())
                b_set_str(out, "thumbnail",
                          url_or_none(pic->as_string()));
        }
        const Value* user = b_get(video_info, "user");
        if (user) {
            b_set_str(out, "uploader",
                      b_str_field(*user, "screen_name"));
            for (const char* key : {"id", "id_str"}) {
                const Value* v = b_get(*user, key);
                if (v && !v->is_null())
                    if (auto s = str_or_none(*v)) {
                        out.set("uploader_id", Value(*s));
                        break;
                    }
            }
            // ('profile_url', {urljoin('https://weibo.com/')})
            if (auto profile =
                    b_str_field(*user, "profile_url"))
                b_set_str(out, "uploader_url",
                          urljoin("https://weibo.com/", *profile));
        }
        b_set_ll(out, "like_count",
                 b_int_field(video_info, "attitudes_count"));
        b_set_ll(out, "repost_count",
                 b_int_field(video_info, "reposts_count"));
        // 'tags': traverse_obj(..., ('topic_struct', ...,
        // 'topic_title', {str})) or None
        Value tags = Value::array({});
        for (const Value* topic :
             b_ellipsis(b_get(video_info, "topic_struct")))
            if (auto t = b_str_field(*topic, "topic_title"))
                tags.as_array().push_back(Value(*t));
        if (!tags.as_array().empty()) out.set("tags", tags);
        return out;
    }
};

class WeiboIE : public InfoExtractor, public WeiboBase {
public:
    std::string ie_key() const override { return "Weibo"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:m\.weibo\.cn/(?:status|detail)|(?:www\.)?weibo\.com/\d+)/(?P<id>[a-zA-Z0-9]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        Value meta = weibo_download_json(
            ctx, "https://weibo.com/ajax/statuses/show", video_id,
            {{"id", video_id}});
        // traverse_obj(meta, ('mix_media_info', 'items', ...))
        std::vector<const Value*> mix_media_info = b_ellipsis(
            b_path(meta, {"mix_media_info", "items"}));
        if (mix_media_info.empty())
            return parse_video_info(ctx, meta);
        Value entries = Value::array({});
        for (const Value* media_info : mix_media_info) {
            // traverse_obj(mix_media_info,
            //   lambda _, v: v['type'] != 'pic'): a missing
            // type raises in the lambda upstream and the item
            // is dropped.
            auto type = b_str_field(*media_info, "type");
            if (!type || *type == "pic") continue;
            // traverse_obj(media_info, {'id': ('data',
            // 'object_id'), 'page_info': {'media_info':
            // ('data', 'media_info', {dict})}})
            Value entry_info = Value::object({});
            const Value* data = b_get(*media_info, "data");
            if (data) {
                b_set_value(entry_info, "id",
                            b_get(*data, "object_id"));
                const Value* inner =
                    b_get(*data, "media_info");
                if (inner && inner->is_object())
                    entry_info.set(
                        "page_info",
                        Value::object({{"media_info",
                                        inner->deep_copy()}}));
            }
            entries.as_array().push_back(
                parse_video_info(ctx, entry_info));
        }
        return playlist_result(entries, video_id);
    }
};

class WeiboVideoIE : public InfoExtractor, public WeiboBase {
public:
    std::string ie_key() const override { return "WeiboVideo"; }
    std::string valid_url() const override {
        // Upstream _VALID_URL is a list of two patterns sharing
        // _VIDEO_ID_RE = \d+:(?:[\da-f]{32}|\d{16,}); joined by
        // factoring the id group (see header).
        return R"RE(https?://(?:(?:www\.)?weibo\.com/tv/show/|video\.weibo\.com/show/?\?(?:[^#]+&)?fid=)(?P<id>\d+:(?:[\da-f]{32}|\d{16,})))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        std::string post_data =
            "data={\"Component_Play_Playinfo\":{\"oid\":\"" +
            video_id + "\"}}";
        Value response = weibo_download_json(
            ctx, "https://weibo.com/tv/api/component", video_id,
            {{"page", "/tv/show/" + video_id}},
            {{"Referer", url}}, post_data);
        // ['data']['Component_Play_Playinfo'] then ['mid']:
        // KeyError upstream -> ExtractorError here.
        const Value& playinfo = b_require(
            b_require(response, "data", video_id),
            "Component_Play_Playinfo", video_id);
        const Value* mid = b_get(playinfo, "mid");
        if (!mid || mid->is_null())
            throw ExtractorError("Unable to extract mid", false,
                                 "", video_id);
        return url_result(
            "https://weibo.com/0/" + b_py_str(*mid),
            std::string("Weibo"));
    }
};

class WeiboUserIE : public InfoExtractor, public WeiboBase {
public:
    std::string ie_key() const override { return "WeiboUser"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?weibo\.com/u/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string uid = match_id(url).value_or("");
        // params = {k: v[-1] for k, v in parse_qs(url).items()}
        QueryParams query = parse_qs(url);
        auto last_param =
            [&](const char* key) -> std::optional<std::string> {
            const std::vector<std::string>* values =
                query.get(key);
            if (!values || values->empty()) return std::nullopt;
            return values->back();
        };
        std::optional<std::string> video_id;
        if (last_param("tabtype") ==
            std::optional<std::string>("newVideo"))
            video_id = last_param("layerid");
        if (!yes_playlist(ctx.params, uid, video_id,
                          Value::object({}), "playlist", "video",
                          ctx.screen))
            return url_result("https://weibo.com/" + uid + "/" +
                                  video_id.value_or(""),
                              std::string("Weibo"), video_id);

        Value first_page = fetch_page(ctx, uid, "0");
        // traverse_obj(first_page, ('list', ..., 'user',
        // 'screen_name', {str}), get_all=False)
        std::optional<std::string> uploader;
        for (const Value* item :
             b_ellipsis(b_get(first_page, "list"))) {
            const Value* user = b_get(*item, "user");
            if (!user) continue;
            if (auto name = b_str_field(*user, "screen_name")) {
                uploader = name;
                break;
            }
        }
        Value extra = Value::object({});
        std::optional<std::string> title, description;
        if (uploader && !uploader->empty()) {
            title = *uploader + "的视频";
            description = *uploader + "的全部视频";
            extra.set("uploader", Value(*uploader));
        }
        // Eager _entries with a 1000-page cap (see header).
        Value entries = Value::array({});
        std::string cursor = "0";
        for (int page = 1;; ++page) {
            if (page > 1000)
                throw ExtractorError(
                    "Pagination exceeded 1000 pages", false, "",
                    uid);
            Value response =
                page == 1 ? first_page
                          : fetch_page(ctx, uid, cursor);
            // traverse_obj(response, ('list', ..., {dict}))
            for (const Value* item :
                 b_ellipsis(b_get(response, "list")))
                if (item->is_object())
                    entries.as_array().push_back(
                        parse_video_info(ctx, *item));
            // cursor = response.get('next_cursor');
            // if (int_or_none(cursor) or -1) < 0: break
            const Value* next = b_get(response, "next_cursor");
            std::optional<long long> next_int;
            if (next) next_int = int_or_none(*next);
            if (!next_int || *next_int <= 0) break;
            cursor = b_py_str(*next);
        }
        return playlist_result(entries, uid, title, description,
                               false, extra);
    }

private:
    // Python: _fetch_page(...)['data'].
    static Value fetch_page(ExtractContext& ctx,
                            const std::string& uid,
                            const std::string& cursor) {
        Value response = weibo_download_json(
            ctx,
            "https://weibo.com/ajax/profile/getWaterFallContent",
            uid, {{"uid", uid}, {"cursor", cursor}});
        return b_require(response, "data", uid).deep_copy();
    }
};

// ===== wistia =====
// Deviations specific to this site are in the file header.
// _EMBED_REGEX / _extract_embed_urls / _extract_from_webpage
// (incl. the wistia_async scan and Teachable exclusion) are not
// ported; _extract_url_media_id is, since WistiaChannel uses it.

struct WistiaBase {
    static constexpr const char* kEmbedBaseUrl =
        "http://fast.wistia.net/embed/";

    // Python: _download_embed_config.
    static Value download_embed_config(
        ExtractContext& ctx, const std::string& config_type,
        const std::string& config_id,
        const std::string& referer) {
        std::string base_url = std::string(kEmbedBaseUrl) +
                               config_type + "/" + config_id;
        // video_password = get_param('video_password'); the
        // query is filter_dict({'password': video_password}),
        // which drops only None.
        std::map<std::string, std::string> query;
        std::optional<std::string> video_password;
        const Value* password_param =
            b_get(ctx.params, "video_password");
        if (password_param && !password_param->is_null()) {
            video_password = b_py_str(*password_param);
            query["password"] = *video_password;
        }
        auto embed_config = ctx.json(
            base_url + ".json", config_id, true, std::nullopt,
            query,
            {{"Referer", b_starts_with(referer, "http")
                             ? referer
                             : base_url}});
        if (!embed_config)
            throw ExtractorError("Unable to download embed config",
                                 false, "", config_id);
        const Value* error = b_get(*embed_config, "error");
        if (b_truthy(error))
            throw ExtractorError(
                "Error while getting the playlist: " +
                    b_py_str(*error),
                true, "", config_id);
        // traverse_obj(embed_config, ('media',
        //   ('embed_options', 'embedOptions'), 'plugin',
        //   'passwordProtectedVideo', 'on', any)) == 'true'
        bool password_protected = false;
        const Value* media = b_get(*embed_config, "media");
        if (media)
            for (const char* options_key :
                 {"embed_options", "embedOptions"}) {
                const Value* on = b_path(
                    *media, {options_key, "plugin",
                             "passwordProtectedVideo", "on"});
                if (on && on->is_string() &&
                    on->as_string() == "true")
                    password_protected = true;
            }
        if (password_protected) {
            if (video_password && !video_password->empty())
                throw ExtractorError("Invalid video password",
                                     true, "", config_id);
            throw ExtractorError(
                "This content is password-protected. Use the "
                "--video-password option",
                true, "", config_id);
        }
        return *embed_config;
    }

    // Python: _get_real_ext, minus the HEAD request (see
    // header): 'bin' stays 'bin', 'mov' maps to 'mp4'.
    static std::string get_real_ext(const std::string& url) {
        std::string ext =
            determine_ext(url, std::string("bin"))
                .value_or("bin");
        return ext == "mov" ? "mp4" : ext;
    }

    // Python: _extract_media.
    static Value extract_media(const Value& embed_config) {
        // data = embed_config['media']; video_id =
        // data['hashedId']; title = data['name']
        const Value* media = b_get(embed_config, "media");
        if (!media || !media->is_object())
            throw ExtractorError("Unable to extract media");
        const Value& data = *media;
        const Value* hashed_id = b_get(data, "hashedId");
        const Value* name = b_get(data, "name");
        if (!hashed_id || hashed_id->is_null() || !name ||
            name->is_null())
            throw ExtractorError("Unable to extract hashedId");
        std::string video_id = b_py_str(*hashed_id);

        Value formats = Value::array({});
        Value thumbnails = Value::array({});
        // for a in data['assets']: a missing/non-list assets
        // raises upstream (KeyError/TypeError).
        const Value* assets = b_get(data, "assets");
        if (!assets || !assets->is_array())
            throw ExtractorError("Unable to extract assets",
                                 false, "", video_id);
        for (const Value& a : assets->as_array()) {
            auto aurl = b_str_field(a, "url");
            if (!aurl || aurl->empty()) continue;
            const Value* astatus = b_get(a, "status");
            auto atype = b_str_field(a, "type");
            // (astatus is not None and astatus != 2): a string
            // '2' is != 2 upstream and is skipped too.
            bool status_ok =
                !astatus || astatus->is_null() ||
                (astatus->is_number() &&
                 astatus->as_number() == 2);
            if (!status_ok || atype == std::optional<std::string>(
                                  "preview") ||
                atype == std::optional<std::string>(
                             "storyboard"))
                continue;
            if (atype == std::optional<std::string>("still") ||
                atype ==
                    std::optional<std::string>("still_image")) {
                Value thumb = Value::object({});
                thumb.set("url",
                          Value(b_replace_all(
                              *aurl, ".bin",
                              "." + get_real_ext(*aurl))));
                b_set_ll(thumb, "width", b_int_field(a, "width"));
                b_set_ll(thumb, "height",
                         b_int_field(a, "height"));
                b_set_ll(thumb, "filesize",
                         b_int_field(a, "size"));
                thumbnails.as_array().push_back(std::move(thumb));
                continue;
            }
            // aext = a.get('ext') or self._get_real_ext(aurl)
            const Value* ext_v = b_get(a, "ext");
            std::optional<std::string> aext;
            if (b_truthy(ext_v))
                aext = ext_v->is_string()
                           ? ext_v->as_string()
                           : b_py_str(*ext_v);
            else
                aext = get_real_ext(*aurl);
            const Value* display_name_v =
                b_get(a, "display_name");
            std::optional<std::string> display_name;
            if (b_truthy(display_name_v))
                display_name = b_py_str(*display_name_v);
            std::optional<std::string> format_id = atype;
            if (atype && b_ends_with(*atype, "_video") &&
                display_name)
                format_id = atype->substr(0, atype->size() - 6) +
                            "-" + *display_name;
            Value f = Value::object({});
            b_set_str(f, "format_id", format_id);
            f.set("url", Value(*aurl));
            // 'tbr': int_or_none(a.get('bitrate')) or None
            if (auto tbr = b_int_field(a, "bitrate"))
                if (*tbr != 0) f.set("tbr", Value(*tbr));
            if (atype == std::optional<std::string>("original"))
                f.set("quality", Value(1));
            if (display_name ==
                std::optional<std::string>("Audio")) {
                f.set("vcodec", Value("none"));
            } else {
                b_set_ll(f, "width", b_int_field(a, "width"));
                b_set_ll(f, "height", b_int_field(a, "height"));
                b_set_value(f, "vcodec", b_get(a, "codec"));
            }
            auto container = b_str_field(a, "container");
            if (container ==
                    std::optional<std::string>("m3u8") ||
                aext == std::optional<std::string>("m3u8")) {
                // ts_f['format_id'] = f['format_id'].replace(
                // 'hls-', 'ts-'): AttributeError upstream when
                // the asset has no type.
                if (!format_id)
                    throw ExtractorError(
                        "Unable to extract format_id", false, "",
                        video_id);
                Value ts_f = f.deep_copy();
                ts_f.set("ext", Value("ts"));
                ts_f.set("format_id",
                         Value(b_replace_all(*format_id, "hls-",
                                             "ts-")));
                ts_f.set("url", Value(b_replace_all(
                                    *aurl, ".bin", ".ts")));
                formats.as_array().push_back(std::move(ts_f));
                f.set("ext", Value("mp4"));
                f.set("protocol", Value("m3u8_native"));
            } else {
                b_set_value(f, "container",
                            b_get(a, "container"));
                b_set_str(f, "ext", aext);
                b_set_ll(f, "filesize", b_int_field(a, "size"));
            }
            formats.as_array().push_back(std::move(f));
        }

        Value subtitles = Value::object({});
        for (const Value* caption :
             b_ellipsis(b_get(data, "captions"))) {
            const Value* language_v = b_get(*caption, "language");
            if (!b_truthy(language_v)) continue;
            std::string language = b_py_str(*language_v);
            subtitles.set(
                language,
                Value::array({Value::object(
                    {{"url",
                      Value(std::string(kEmbedBaseUrl) +
                            "captions/" + video_id +
                            ".vtt?language=" + language)}})}));
        }

        Value out = Value::object({});
        out.set("id", hashed_id->deep_copy());
        out.set("title", name->deep_copy());
        b_set_value(out, "description",
                    b_get(data, "seoDescription"));
        out.set("formats", formats);
        out.set("thumbnails", thumbnails);
        b_set_double(out, "duration",
                     b_float_field(data, "duration"));
        b_set_ll(out, "timestamp",
                 b_int_field(data, "createdAt"));
        out.set("subtitles", subtitles);
        return out;
    }

    // Python: _extract_url_media_id.
    static std::optional<std::string> extract_url_media_id(
        ExtractContext& ctx, const std::string& url) {
        return b_opt_string(search_regex_group(
            {R"RE((?:wmediaid|wvideo(?:id)?)]?=(?P<id>[a-z0-9]{10}))RE"},
            url_unquote_plus(url), "media id", "id",
            b_default_none_opts(ctx)));
    }
};

class WistiaIE : public InfoExtractor, public WistiaBase {
public:
    std::string ie_key() const override { return "Wistia"; }
    std::string valid_url() const override {
        // _VALID_URL_BASE + (?:iframe|medias)/ + _VALID_ID_REGEX
        return R"RE((?:wistia:|https?://(?:\w+\.)?wistia\.(?:net|com)/(?:embed/)?(?:iframe|medias)/)(?P<id>[a-z0-9]{10}))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        Value embed_config =
            download_embed_config(ctx, "medias", video_id, url);
        return extract_media(embed_config);
    }
};

class WistiaPlaylistIE : public InfoExtractor, public WistiaBase {
public:
    std::string ie_key() const override {
        return "WistiaPlaylist";
    }
    std::string valid_url() const override {
        return R"RE(https?://(?:\w+\.)?wistia\.(?:net|com)/(?:embed/)?playlists/(?P<id>[a-z0-9]{10}))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        Value playlist = download_embed_config(
            ctx, "playlists", playlist_id, url);
        Value entries = Value::array({});
        // try_get(playlist, lambda x: x[0]['medias']) or []:
        // a non-list playlist (or missing medias) yields [].
        const Value* medias = nullptr;
        if (playlist.is_array() &&
            !playlist.as_array().empty())
            medias = b_get(playlist.as_array()[0], "medias");
        for (const Value* media : b_ellipsis(medias)) {
            const Value* embed_config =
                b_get(*media, "embed_config");
            if (!b_truthy(embed_config)) continue;
            entries.as_array().push_back(
                extract_media(*embed_config));
        }
        return playlist_result(entries, playlist_id);
    }
};

class WistiaChannelIE : public InfoExtractor, public WistiaBase {
public:
    std::string ie_key() const override {
        return "WistiaChannel";
    }
    std::string valid_url() const override {
        return R"RE((?:wistiachannel:|https?://(?:\w+\.)?wistia\.(?:net|com)/(?:embed/)?channel/)(?P<id>[a-z0-9]{10}))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string channel_id = match_id(url).value_or("");
        std::optional<std::string> media_id =
            extract_url_media_id(ctx, url);
        if (!yes_playlist(ctx.params, channel_id, media_id,
                          Value::object({}), "channel", "video",
                          ctx.screen))
            return url_result("wistia:" + media_id.value_or(""),
                              std::string("Wistia"));

        Value data;
        try {
            data = download_embed_config(ctx, "channel",
                                         channel_id, url);
        } catch (const ExtractorError&) {
            // Some channels give a 403 from the JSON API
            // (upstream comment). HTTPError cannot be told apart
            // from other fetch failures here; both surface as
            // ExtractorError, as upstream catches both.
            b_warn(ctx,
                   "Failed to download channel data from API, "
                   "falling back to webpage.");
            auto webpage = ctx.webpage(
                "https://fast.wistia.net/embed/channel/" +
                    channel_id,
                channel_id);
            if (!webpage)
                throw ExtractorError(
                    "Unable to download webpage", false, "",
                    channel_id);
            auto jsonp = b_opt_string(search_regex_group(
                {"wchanneljsonp-" + channel_id +
                 R"RE('\]\s*=[^"]*"(?P<jsonp>[A-Za-z0-9=/]*))RE"},
                *webpage, "jsonp", "jsonp",
                SearchOpts{std::nullopt, true, false, false,
                           ctx.warn}));
            if (!jsonp)
                throw ExtractorError("Unable to extract jsonp",
                                     false, "", channel_id);
            // transform_source: unquote_plus(b64decode(x))
            auto parsed = parse_json_ie(
                url_unquote_plus(b_base64_decode(*jsonp)),
                channel_id, nullptr, true, "", false, ctx.warn);
            if (!parsed)
                throw ExtractorError("Unable to parse JSON",
                                     false, "", channel_id);
            data = *parsed;
        }

        // series = traverse_obj(data, ('series', 0), default={})
        Value series = Value::object({});
        const Value* series_list = b_get(data, "series");
        if (series_list && series_list->is_array() &&
            !series_list->as_array().empty() &&
            series_list->as_array()[0].is_object())
            series = series_list->as_array()[0].deep_copy();

        Value entries = Value::array({});
        // traverse_obj(series, ('sections', ...,
        //   ('videos', 'episodes'), lambda _, v: v['hashedId']))
        for (const Value* section :
             b_ellipsis(b_get(series, "sections")))
            for (const char* key : {"videos", "episodes"})
                for (const Value* video :
                     b_ellipsis(b_get(*section, key))) {
                    const Value* hashed_id =
                        b_get(*video, "hashedId");
                    if (!b_truthy(hashed_id)) continue;
                    const Value* video_name =
                        b_get(*video, "name");
                    entries.as_array().push_back(url_result(
                        "wistia:" + b_py_str(*hashed_id),
                        std::string("Wistia"), std::nullopt,
                        video_name && !video_name->is_null()
                            ? std::optional<std::string>(
                                  b_py_str(*video_name))
                            : std::nullopt));
                }
        const Value* series_title = b_get(series, "title");
        const Value* series_description =
            b_get(series, "description");
        return playlist_result(
            entries, channel_id,
            series_title && !series_title->is_null()
                ? std::optional<std::string>(
                      b_py_str(*series_title))
                : std::nullopt,
            series_description && !series_description->is_null()
                ? std::optional<std::string>(
                      b_py_str(*series_description))
                : std::nullopt);
    }

private:
    // base64.b64decode with validate=False: non-alphabet bytes
    // are discarded before decoding. Bad padding raises
    // binascii.Error upstream -> ExtractorError here.
    static std::string b_base64_decode(const std::string& in) {
        std::string clean;
        for (char c : in)
            if ((c >= 'A' && c <= 'Z') ||
                (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == '+' || c == '/' ||
                c == '=')
                clean += c;
        auto value_of = [](char c) -> int {
            if (c >= 'A' && c <= 'Z') return c - 'A';
            if (c >= 'a' && c <= 'z') return c - 'a' + 26;
            if (c >= '0' && c <= '9') return c - '0' + 52;
            if (c == '+') return 62;
            if (c == '/') return 63;
            return -1;
        };
        std::string out;
        for (size_t i = 0; i + 4 <= clean.size(); i += 4) {
            int v[4];
            int pad = 0;
            for (int j = 0; j < 4; ++j) {
                if (clean[i + j] == '=') {
                    v[j] = 0;
                    ++pad;
                } else {
                    v[j] = value_of(clean[i + j]);
                }
            }
            unsigned triple = (static_cast<unsigned>(v[0]) << 18) |
                              (static_cast<unsigned>(v[1]) << 12) |
                              (static_cast<unsigned>(v[2]) << 6) |
                              static_cast<unsigned>(v[3]);
            out += static_cast<char>((triple >> 16) & 0xFF);
            if (pad < 2)
                out += static_cast<char>((triple >> 8) & 0xFF);
            if (pad < 1)
                out += static_cast<char>(triple & 0xFF);
        }
        if (clean.size() % 4 != 0)
            throw ExtractorError("Invalid base64 padding");
        return out;
    }
};

// ===== abematv =====
// Deviations specific to this site are in the file header. In
// particular: no upstream key material is transcribed -- every
// secret-shaped constant below is a placeholder and the paths
// needing the real values are stubbed.

struct AbemaLicenseRHStub {
    // Upstream AbemaLicenseRH is a networking RequestHandler
    // (RH_NAME 'abematv_license', scheme 'abematv-license'),
    // not an InfoExtractor, so it is never registered here. Its
    // job -- POST the ticket to the license endpoint, base-N
    // decode the response and AES-ECB-decrypt the video key
    // with an HMAC-derived key -- needs hardcoded key material
    // that is deliberately not transcribed (placeholder below),
    // so the stub only documents the shape and throws.
    static constexpr const char* kScheme = "abematv-license";
    static constexpr const char* kHkeyPlaceholder =
        "PLACEHOLDER_LICENSE_HKEY";
    static std::string get_videokey_from_ticket(
        const std::string& /*ticket*/) {
        throw ExtractorError(
            "AbemaLicenseRH is not ported: license key material "
            "is a placeholder in this draft",
            true);
    }
};

struct AbemaTVBase {
    // Placeholders for upstream hardcoded secrets / runtime
    // tokens. See the file header: _generate_aks, device/media
    // token acquisition, login and the auth cache are stubbed,
    // so these values are what API calls carry.
    static constexpr const char* kSecretKeyPlaceholder =
        "PLACEHOLDER_SECRET_KEY";
    static constexpr const char* kDeviceTokenPlaceholder =
        "PLACEHOLDER_DEVICE_TOKEN";
    static constexpr const char* kMediaTokenPlaceholder =
        "PLACEHOLDER_MEDIA_TOKEN";
    static constexpr const char* kAksPlaceholder =
        "PLACEHOLDER_APPLICATION_KEY_SECRET";

    // Python: _generate_aks. Not ported: the HMAC chain is keyed
    // by the hardcoded secret replaced above.
    static std::string generate_aks(
        const std::string& /*device_id*/) {
        return kAksPlaceholder;
    }
    // Python: _get_device_token / _get_media_token /
    // _perform_login. Not ported (login/cookie/cache flow);
    // placeholder tokens, no network call.
    static std::string get_device_token() {
        return kDeviceTokenPlaceholder;
    }
    static std::string get_media_token() {
        return kMediaTokenPlaceholder;
    }

    // Python: _call_api.
    static Value call_api(
        ExtractContext& ctx, const std::string& endpoint,
        const std::string& video_id,
        const std::map<std::string, std::string>& query = {}) {
        auto response = ctx.json(
            "https://api.abema.io/" + endpoint, video_id, true,
            std::nullopt, query,
            {{"Authorization",
              std::string("bearer ") + get_device_token()}});
        if (!response)
            throw ExtractorError("Unable to download JSON",
                                 false, "", video_id);
        return *response;
    }

    // Python: _extract_breadcrumb_list. Returns the item names
    // of the first BreadcrumbList JSON-LD block that follows a
    // breadcrumb </span></li></ul>, or [].
    static std::vector<Value> extract_breadcrumb_list(
        ExtractContext& ctx, const std::string& webpage,
        const std::string& video_id) {
        for (const auto& groups : findall_regex(
                 R"RE((?is)</span></li></ul><script[^>]+type=(["']?)application/ld\+json\1[^>]*>(?P<json_ld>.+?)</script>)RE",
                 webpage)) {
            // groups: 0 whole, 1 quote, 2 json_ld.
            if (groups.size() < 3) continue;
            auto jsonld = parse_json_ie(groups[2], video_id,
                                        nullptr, false, "",
                                        false, ctx.warn);
            if (!jsonld) continue;
            const Value* type = b_get(*jsonld, "@type");
            if (!type || !type->is_string() ||
                type->as_string() != "BreadcrumbList")
                continue;
            // traverse_obj(jsonld, ('itemListElement', ...,
            // 'name'))
            std::vector<Value> items;
            for (const Value* item : b_ellipsis(
                     b_get(*jsonld, "itemListElement")))
                if (const Value* name = b_get(*item, "name"))
                    if (!name->is_null())
                        items.push_back(name->deep_copy());
            if (!items.empty()) return items;
        }
        return {};
    }

    // Local _search_json_ld subset (see header): first
    // VideoObject/AudioObject with @context (or inside @graph).
    static Value search_json_ld_subset(
        ExtractContext& ctx, const std::string& webpage,
        const std::string& video_id) {
        std::vector<Value> items;
        for (const auto& groups : findall_regex(
                 R"RE(<script[^>]+type=(["'])application/ld\+json\1[^>]*>([\s\S]*?)</script>)RE",
                 webpage)) {
            if (groups.size() < 3) continue;
            auto parsed = parse_json_ie(groups[2], video_id,
                                        nullptr, false, "",
                                        false, ctx.warn);
            if (!parsed) continue;
            if (parsed->is_array()) {
                for (const Value& e : parsed->as_array())
                    if (e.is_object()) items.push_back(e);
            } else if (parsed->is_object()) {
                items.push_back(*parsed);
            }
        }
        for (const Value& e : items) {
            if (!b_get(e, "@context")) continue;
            std::vector<const Value*> candidates;
            const Value* graph = b_get(e, "@graph");
            if (graph && graph->is_array()) {
                for (const Value& g : graph->as_array())
                    candidates.push_back(&g);
            } else {
                candidates.push_back(&e);
            }
            for (const Value* candidate : candidates) {
                const Value* type = b_get(*candidate, "@type");
                std::vector<std::string> types;
                if (type && type->is_string())
                    types.push_back(type->as_string());
                else if (type && type->is_array())
                    for (const Value& t : type->as_array())
                        if (t.is_string())
                            types.push_back(t.as_string());
                bool is_video =
                    std::find(types.begin(), types.end(),
                              "VideoObject") != types.end();
                bool is_audio =
                    std::find(types.begin(), types.end(),
                              "AudioObject") != types.end();
                if (!is_video && !is_audio) continue;
                return json_ld_video_object(*candidate, is_audio);
            }
        }
        return Value::object({});
    }

    static Value json_ld_video_object(const Value& e,
                                      bool is_audio) {
        Value info = Value::object({});
        if (auto url = b_str_field(e, "contentUrl"))
            b_set_str(info, "url", url_or_none(*url));
        if (auto mime = b_str_field(e, "encodingFormat"))
            b_set_str(info, "ext", mimetype2ext(mime));
        if (auto title = b_str_field(e, "name"))
            info.set("title", Value(unescape_html(*title)));
        if (auto desc = b_str_field(e, "description"))
            info.set("description",
                     Value(unescape_html(*desc)));
        // thumbnails from thumbnailUrl/thumbnailURL/
        // thumbnail_url (string or list of strings).
        for (const char* key : {"thumbnailUrl", "thumbnailURL",
                                "thumbnail_url"}) {
            const Value* tv = b_get(e, key);
            if (!tv || tv->is_null()) continue;
            Value thumbs = Value::array({});
            std::vector<const Value*> entries;
            if (tv->is_array()) {
                for (const Value& item : tv->as_array())
                    entries.push_back(&item);
            } else {
                entries.push_back(tv);
            }
            for (const Value* entry : entries) {
                if (!entry->is_string()) continue;
                std::string url = proto_relative_url(
                    unescape_html(entry->as_string()));
                if (auto ok = url_or_none(url))
                    thumbs.as_array().push_back(Value::object(
                        {{"url", Value(*ok)}}));
            }
            if (!thumbs.as_array().empty())
                info.set("thumbnails", thumbs);
            break;
        }
        const Value* duration = b_get(e, "duration");
        if (duration)
            b_set_double(info, "duration",
                         parse_duration(*duration));
        if (auto upload = b_str_field(e, "uploadDate"))
            b_set_ll(info, "timestamp",
                     unified_timestamp(*upload));
        const Value* author = b_get(e, "author");
        if (author && author->is_object())
            b_set_value(info, "uploader",
                        b_get(*author, "name"));
        else if (author && author->is_string())
            info.set("uploader", author->deep_copy());
        const Value* by_artist = b_get(e, "byArtist");
        if (by_artist)
            b_set_str(info, "artist",
                      b_str_field(*by_artist, "name"));
        if (auto size = b_float_field(e, "contentSize"))
            info.set("filesize",
                     Value(static_cast<long long>(*size)));
        b_set_ll(info, "tbr", b_int_field(e, "bitrate"));
        b_set_ll(info, "width", b_int_field(e, "width"));
        b_set_ll(info, "height", b_int_field(e, "height"));
        b_set_ll(info, "view_count",
                 b_int_field(e, "interactionCount"));
        if (auto keywords = b_str_field(e, "keywords")) {
            Value tags = Value::array({});
            size_t begin = 0;
            while (true) {
                size_t comma = keywords->find(',', begin);
                tags.as_array().push_back(Value(keywords->substr(
                    begin, comma == std::string::npos
                               ? std::string::npos
                               : comma - begin)));
                if (comma == std::string::npos) break;
                begin = comma + 1;
            }
            info.set("tags", tags);
        }
        if (is_audio) {
            info.set("vcodec", Value("none"));
            b_set_ll(info, "abr", b_int_field(e, "bitrate"));
        }
        const Value* rating =
            b_path(e, {"aggregateRating", "ratingValue"});
        if (rating)
            b_set_double(info, "average_rating",
                         float_or_none(*rating));
        // interactionStatistic counts (first per kind wins).
        static const std::map<std::string, std::string> kMap = {
            {"CommentAction", "comment"},
            {"AgreeAction", "like"},
            {"DisagreeAction", "dislike"},
            {"LikeAction", "like"},
            {"DislikeAction", "dislike"},
            {"ListenAction", "view"},
            {"WatchAction", "view"},
            {"ViewAction", "view"},
        };
        const Value* stats = b_get(e, "interactionStatistic");
        std::vector<const Value*> stat_list;
        if (stats && stats->is_object())
            stat_list.push_back(stats);
        else
            stat_list = b_ellipsis(stats);
        for (const Value* stat : stat_list) {
            const Value* stat_type = b_get(*stat, "@type");
            if (!stat_type || !stat_type->is_string() ||
                stat_type->as_string() != "InteractionCounter")
                continue;
            const Value* interaction =
                b_get(*stat, "interactionType");
            std::optional<std::string> interaction_type;
            if (interaction && interaction->is_object())
                interaction_type =
                    b_str_field(*interaction, "@type");
            else if (interaction)
                interaction_type = str_or_none(*interaction);
            if (!interaction_type) continue;
            const Value* count =
                b_get(*stat, "userInteractionCount");
            std::optional<long long> count_value;
            if (count) count_value = str_to_int(*count);
            if (!count_value) continue;
            std::string kind = *interaction_type;
            size_t slash = kind.rfind('/');
            if (slash != std::string::npos)
                kind = kind.substr(slash + 1);
            auto it = kMap.find(kind);
            if (it == kMap.end()) continue;
            std::string key = it->second + "_count";
            if (!b_get(info, key))
                info.set(key, Value(*count_value));
        }
        return info;
    }
};

class AbemaTVIE : public InfoExtractor, public AbemaTVBase {
public:
    std::string ie_key() const override { return "AbemaTV"; }
    std::string valid_url() const override {
        return R"RE(https?://abema\.tv/(?P<type>now-on-air|video/episode|channels/.+?/slots)/(?P<id>[^?/]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        std::string video_id = named.count("id") ? named.at("id")
                                                 : "";
        std::string video_type =
            named.count("type") ? named.at("type") : "";
        // video_type = video_type.split('/')[-1]
        size_t slash = video_type.rfind('/');
        if (slash != std::string::npos)
            video_type = video_type.substr(slash + 1);
        std::map<std::string, std::string> headers{
            {"Authorization",
             std::string("Bearer ") + get_device_token()}};

        auto webpage_opt = ctx.webpage(url, video_id);
        if (!webpage_opt)
            throw ExtractorError("Unable to download webpage",
                                 false, "", video_id);
        const std::string& webpage = *webpage_opt;
        std::string canonical_url =
            b_opt_string(ctx.search(
                             {R"RE(<link\s+rel="canonical"\s*href="(.+?)")RE"},
                             webpage, "canonical URL",
                             SearchOpts{Value(url), false, false,
                                        false, ctx.warn}))
                .value_or(url);
        Value info =
            search_json_ld_subset(ctx, webpage, video_id);

        std::optional<std::string> title = b_opt_string(
            ctx.search(
                {R"RE(<span\s*class=".+?EpisodeTitleBlock__title">(.+?)</span>)RE"},
                webpage, "title", b_default_none_opts(ctx)));
        if (!title || title->empty()) {
            // First JSON-LD block after a thumbnail span; its
            // 'caption' is the title.
            for (const auto& groups : findall_regex(
                     R"RE((?is)<span\s*class="com-m-Thumbnail__image">(?:</span>)?<script[^>]+type=(["']?)application/ld\+json\1[^>]*>(?P<json_ld>.+?)</script>)RE",
                     webpage)) {
                if (groups.size() < 3) continue;
                auto jsonld = parse_json_ie(
                    groups[2], video_id, nullptr, false, "",
                    false, ctx.warn);
                if (jsonld && jsonld->truthy()) {
                    if (auto caption =
                            b_str_field(*jsonld, "caption"))
                        title = caption;
                    break;
                }
            }
        }
        if ((!title || title->empty()) &&
            video_type == "now-on-air") {
            // Timetable refetched per extraction (upstream
            // caches it in a class var; see header).
            auto timetable = ctx.json(
                "https://api.abema.io/v1/timetable/dataSet"
                "?debug=false",
                video_id, true, std::nullopt, {}, headers);
            if (!timetable)
                throw ExtractorError(
                    "Unable to download timetable", false, "",
                    video_id);
            // now = time_seconds(hours=9)
            long long now =
                static_cast<long long>(std::time(nullptr)) +
                9 * 3600;
            for (const Value* slot :
                 b_ellipsis(b_get(*timetable, "slots"))) {
                auto channel_id =
                    b_str_field(*slot, "channelId");
                if (!channel_id || *channel_id != video_id)
                    continue;
                auto start = b_int_field(*slot, "startAt");
                auto end = b_int_field(*slot, "endAt");
                // slot['startAt'] KeyError upstream when the
                // channel matches but the times are missing.
                if (!start || !end)
                    throw ExtractorError(
                        "Unable to extract startAt", false, "",
                        video_id);
                if (*start <= now && now < *end) {
                    title = b_str_field(*slot, "title");
                    break;
                }
            }
        }

        std::vector<Value> breadcrumb =
            extract_breadcrumb_list(ctx, webpage, video_id);
        if (!breadcrumb.empty()) {
            // breadcrumb[-2] is the series, [-1] the episode;
            // a one-item list IndexErrors upstream.
            if (breadcrumb.size() < 2)
                throw ExtractorError(
                    "Unable to extract breadcrumb", false, "",
                    video_id);
            info.set("series",
                     breadcrumb[breadcrumb.size() - 2]
                         .deep_copy());
            info.set("episode",
                     breadcrumb[breadcrumb.size() - 1]
                         .deep_copy());
            if (!title || title->empty()) {
                const Value& episode = breadcrumb.back();
                if (episode.is_string())
                    title = episode.as_string();
            }
        }

        std::optional<std::string> description = b_opt_string(
            html_search_regex(
                {R"RE(<p\s+class="com-video-EpisodeDetailsBlock__content"><span\s+class=".+?">(.+?)</span></p><div)RE",
                 R"RE(<span\s+class=".+?SlotSummary.+?">(.+?)</span></div><div)RE"},
                webpage, "description",
                b_default_none_opts(ctx)));
        if (!description || description->empty()) {
            auto og_desc = html_search_meta(
                {"description", "og:description",
                 "twitter:description"},
                webpage, std::nullopt,
                b_default_none_opts(ctx));
            if (og_desc) {
                // re.sub(r'(?sx)^(.+?)(?:アニメの動画を無料で
                // 見るならABEMA！|等、.+)?$', r'\1', og_desc)
                description = b_opt_string(search_regex_group(
                    {R"RE((?s)^(?P<desc>.+?)(?:アニメの動画を無料で見るならABEMA！|等、.+)?$)RE"},
                    *og_desc, "description", "desc",
                    SearchOpts{Value(*og_desc), false, false,
                               false, ctx.warn}))
                                  .value_or(*og_desc);
            }
        }

        // Canonical URL may contain season/episode numbers.
        auto season_episode = search_regex_groups(
            {R"RE(s(?P<season>\d+)_p(?P<episode>\d+)$)RE"},
            canonical_url, "season and episode",
            {"season", "episode"},
            SearchOpts{Value::array({Value(), Value()}), false,
                       false, false, ctx.warn});
        if (season_episode && season_episode->is_array() &&
            season_episode->as_array().size() == 2 &&
            season_episode->as_array()[0].is_string()) {
            long long seri = int_or_none(
                                 season_episode->as_array()[0])
                                 .value_or(0);
            long long epis = int_or_none(
                                 season_episode->as_array()[1])
                                 .value_or(0);
            // info[...] = seri if seri < 100 else None (and
            // epis < 2000): erase rather than keep an earlier
            // JSON-LD value when out of range.
            info.erase("season_number");
            info.erase("episode_number");
            if (seri < 100)
                info.set("season_number", Value(seri));
            if (epis < 2000)
                info.set("episode_number", Value(epis));
        }

        bool is_live = false;
        std::optional<std::string> m3u8_url;
        std::string availability = "public";
        if (video_type == "now-on-air") {
            is_live = true;
            std::map<std::string, std::string> query;
            if (video_id == "news-global")
                query["division"] = "1";
            auto onair_channels = ctx.json(
                "https://api.abema.io/v1/channels", video_id,
                true, std::nullopt, query, {});
            if (!onair_channels)
                throw ExtractorError(
                    "Unable to download channels", false, "",
                    video_id);
            for (const Value* channel : b_ellipsis(
                     b_get(*onair_channels, "channels"))) {
                auto channel_id = b_str_field(*channel, "id");
                if (!channel_id || *channel_id != video_id)
                    continue;
                const Value* hls =
                    b_path(*channel, {"playback", "hls"});
                if (!hls || !hls->is_string())
                    throw ExtractorError(
                        "Unable to extract hls", false, "",
                        video_id);
                m3u8_url = hls->as_string();
                break;
            }
            if (!m3u8_url)
                throw ExtractorError(
                    "Cannot find on-air " + video_id +
                        " channel.",
                    true, "", video_id);
        } else if (video_type == "episode") {
            auto api_response = ctx.json(
                "https://api.abema.io/v1/video/programs/" +
                    video_id,
                video_id, true, std::nullopt, {}, headers);
            if (!api_response)
                throw ExtractorError(
                    "Unable to download program info", false, "",
                    video_id);
            // traverse_obj(api_response, ('label', 'free',
            // {bool})): bool() of the value when present.
            const Value* free_v =
                b_path(*api_response, {"label", "free"});
            if (!b_truthy(free_v)) {
                b_warn(ctx, "This is a premium-only stream");
                availability = "premium_only";
            }
            // info.update(traverse_obj(api_response, {...})):
            // all four keys are overwritten, None included.
            const std::pair<const char*, std::vector<std::string>>
                fields[] = {
                    {"series", {"series", "title"}},
                    {"season", {"season", "name"}},
                    {"season_number", {"season", "sequence"}},
                    {"episode_number", {"episode", "number"}},
                };
            for (const auto& field : fields) {
                info.erase(field.first);
                b_set_value(info, field.first,
                            b_path(*api_response, field.second));
            }
            if (!title || title->empty())
                title = [&]() -> std::optional<std::string> {
                    const Value* v =
                        b_path(*api_response,
                               {"episode", "title"});
                    if (v && v->is_string())
                        return v->as_string();
                    return std::nullopt;
                }();
            if (!description || description->empty())
                description =
                    [&]() -> std::optional<std::string> {
                    const Value* v =
                        b_path(*api_response,
                               {"episode", "content"});
                    if (v && v->is_string())
                        return v->as_string();
                    return std::nullopt;
                }();
            m3u8_url =
                "https://vod-abematv.akamaized.net/program/" +
                video_id + "/playlist.m3u8";
        } else if (video_type == "slots") {
            auto api_response = ctx.json(
                "https://api.abema.io/v1/media/slots/" +
                    video_id,
                video_id, true, std::nullopt, {}, headers);
            if (!api_response)
                throw ExtractorError(
                    "Unable to download slot info", false, "",
                    video_id);
            const Value* timeshift_free = b_path(
                *api_response,
                {"slot", "flags", "timeshiftFree"});
            if (!b_truthy(timeshift_free)) {
                b_warn(ctx, "This is a premium-only stream");
                availability = "premium_only";
            }
            m3u8_url =
                "https://vod-abematv.akamaized.net/slot/" +
                video_id + "/playlist.m3u8";
        } else {
            throw ExtractorError("Unreachable", false, "",
                                 video_id);
        }

        if (is_live) {
            b_warn(ctx,
                   "This is a livestream; yt-dlp doesn't "
                   "support downloading natively, but FFmpeg "
                   "cannot handle m3u8 manifests from AbemaTV");
            b_warn(ctx,
                   "Please consider using Streamlink to "
                   "download these streams "
                   "(https://github.com/streamlink/streamlink)");
        }
        M3u8Opts m3u8_opts;
        m3u8_opts.ext = "mp4";
        m3u8_opts.live = is_live;
        auto [formats, subtitles] =
            ctx.m3u8_formats_and_subtitles(*m3u8_url, video_id,
                                           m3u8_opts);
        Value formats_value = Value::array({});
        for (Value& f : formats)
            formats_value.as_array().push_back(std::move(f));

        info.set("id", Value(video_id));
        info.erase("title");
        b_set_str(info, "title", title);
        info.erase("description");
        b_set_str(info, "description", description);
        info.set("formats", formats_value);
        info.set("subtitles", subtitles);
        info.set("is_live", Value(is_live));
        info.set("availability", Value(availability));

        // thumbnail = update_url(_og_search_thumbnail(webpage,
        // default=''), query=None): query string stripped.
        auto thumbnail = og_search_thumbnail(
            webpage, b_default_none_opts(ctx));
        if (thumbnail && !thumbnail->empty()) {
            std::string stripped = *thumbnail;
            size_t q = stripped.find('?');
            if (q != std::string::npos)
                stripped = stripped.substr(0, q);
            if (!stripped.empty())
                info.set("thumbnails",
                         Value::array({Value::object(
                             {{"url", Value(stripped)}})}));
        }
        return info;
    }
};

class AbemaTVTitleIE : public InfoExtractor, public AbemaTVBase {
public:
    std::string ie_key() const override {
        return "AbemaTVTitle";
    }
    std::string valid_url() const override {
        return R"RE(https?://abema\.tv/video/title/(?P<id>[^?/#]+)/?(?:\?(?:[^#]+&)?s=(?P<season>[^&#]+))?)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        std::string playlist_id =
            named.count("id") ? named.at("id") : "";
        std::optional<std::string> season_id;
        if (named.count("season") && !named.at("season").empty())
            season_id = named.at("season");
        Value series_info = call_api(
            ctx, "v1/video/series/" + playlist_id, playlist_id);
        // series_info['version']: KeyError upstream.
        const Value* version = b_get(series_info, "version");
        if (!version || version->is_null())
            throw ExtractorError("Unable to extract version",
                                 false, "", playlist_id);
        std::string series_version = b_py_str(*version);

        // Eager OnDemandPagedList with a 1000-page cap: stop
        // when a page yields fewer than _PAGE_SIZE entries.
        Value entries = Value::array({});
        for (int page = 0;; ++page) {
            if (page >= 1000)
                throw ExtractorError(
                    "Pagination exceeded 1000 pages", false, "",
                    playlist_id);
            std::map<std::string, std::string> query{
                {"seriesVersion", series_version},
                {"offset", std::to_string(page * kPageSize)},
                {"order", "seq"},
                {"limit", std::to_string(kPageSize)},
            };
            if (season_id) query["seasonId"] = *season_id;
            Value programs = call_api(
                ctx,
                "v1/video/series/" + playlist_id + "/programs",
                playlist_id, query);
            size_t yielded = 0;
            // traverse_obj(programs, ('programs', ..., 'id'))
            for (const Value* program :
                 b_ellipsis(b_get(programs, "programs"))) {
                const Value* id = b_get(*program, "id");
                if (!id || id->is_null()) continue;
                entries.as_array().push_back(url_result(
                    "https://abema.tv/video/episode/" +
                    b_py_str(*id)));
                ++yielded;
            }
            if (static_cast<int>(yielded) < kPageSize) break;
        }
        const Value* series_title = b_get(series_info, "title");
        const Value* series_content =
            b_get(series_info, "content");
        return playlist_result(
            entries, playlist_id,
            series_title && !series_title->is_null()
                ? std::optional<std::string>(
                      b_py_str(*series_title))
                : std::nullopt,
            series_content && !series_content->is_null()
                ? std::optional<std::string>(
                      b_py_str(*series_content))
                : std::nullopt);
    }

private:
    static constexpr int kPageSize = 25;  // _PAGE_SIZE
};

}  // namespace

// Registration order is upstream _extractors.py dispatch order
// and is not load-bearing among these eight (patterns are
// pairwise disjoint; see header). Do not sort by ie_key.
void register_batch4_b_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<AbemaTVIE>());
    out.push_back(std::make_shared<AbemaTVTitleIE>());
    out.push_back(std::make_shared<WeiboIE>());
    out.push_back(std::make_shared<WeiboUserIE>());
    out.push_back(std::make_shared<WeiboVideoIE>());
    out.push_back(std::make_shared<WistiaChannelIE>());
    out.push_back(std::make_shared<WistiaIE>());
    out.push_back(std::make_shared<WistiaPlaylistIE>());
}

}  // namespace ytdlp

// Site extractors, name-based batch4 (draft part C): archiveorg.py
// (1134 lines upstream; ArchiveOrg + YoutubeWebArchive) + cbs.py
// (280 lines upstream; CBS + ParamountPressExpress, CBSBaseIE is a
// plain struct). See extractor_base.hpp and the batch3 group file
// (extractors_lsm_mailru_mediasite_niconicochannelplus_panopto_
// rcs_rcti.cpp) for the conventions. Deviations from Python are
// noted inline and in the per-site header blocks below. All
// network access goes through the injected fetcher; tests serve
// canned fixtures only, no real site is contacted.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the batch4
// group file inside `namespace ytdlp { namespace { ... } }` and
// declaring register_batch4_c_extractors() in the group header.
// It includes only public helper headers; no core/shared files
// were edited for this draft. All helpers are c_-prefixed to
// avoid collisions with batch4 parts A/B.
//
// Classes (4 registered, upstream file order within each site,
// sites in task order):
//   archiveorg.py: ArchiveOrg (IE_NAME 'archive.org'),
//     YoutubeWebArchive (IE_NAME 'web.archive:youtube').
//   cbs.py: CBS (_WORKING=False, preserved), ParamountPressExpress.
// ie_key() is the class name without 'IE' everywhere, NOT IE_NAME
// (group10 already dispatches url_results to ie_key "ArchiveOrg",
// which pins this). url_result ie_key hints likewise: "Youtube"
// (ParamountPressExpress yt- branch) and "BrightcoveNew".
//
// Registration order: no overlap inside this part, so the order
// below is not load-bearing among these four. ArchiveOrg
// (archive.org/details|embed) and YoutubeWebArchive
// (web.archive.org/...youtube watch / ytarchive:) are host-
// disjoint; CBS (cbs.com/colbertlateshow.com/cbs:) and
// ParamountPressExpress (paramountpressexpress.com) are host-
// disjoint; the two sites are disjoint from each other. Cross-
// group notes for the coordinator: no ArchiveOrg/YoutubeWeb-
// Archive/CBS/ParamountPressExpress extractor exists elsewhere in
// the tree (grep over src/tests for the ie_keys: only url_result
// hints to "ArchiveOrg"), so nothing here shadows or is shadowed
// by an existing registration. YoutubeWebArchive URLs contain a
// youtube.com/watch URL but are anchored at web.archive.org /
// ytarchive:, so they cannot collide with a Youtube extractor
// anchored at youtube.com. Keep these four in this relative
// order anyway (upstream file order); the oracle proves pairwise
// disjointness on the upstream only_matching cases.
//
// theplatform duplication note (CBS): CBSBaseIE subclasses
// ThePlatformFeedIE upstream, but only uses ThePlatformBaseIE
// helpers (_extract_theplatform_smil / _extract_theplatform_
// metadata) plus its own _parse_smil_subtitles override; it never
// uses the feed _real_extract. ThePlatform/ThePlatformFeed are
// already registered in extractors_group24.cpp, and group23 /
// group36 each carry a file-local (anonymous-namespace) minimal
// theplatform port (SMIL + metadata parse) that cannot be reused
// from here. This draft therefore reimplements those two helpers
// locally a third time (c_theplatform_smil /
// c_parse_theplatform_metadata, following the group36 copy, which
// is the most faithful), adapted for CBS's subtitle override.
// If a shared theplatform helper is ever extracted, this copy and
// group23's/group36's can all go away. No ThePlatformFeed class
// is registered here (group24's stays the only one).
//
// No hardcoded secrets are transcribed and there are no
// placeholder stubs in this part: the only literal identifiers
// are public client constants upstream sends from every web
// client (the theplatform f4m_params 'g' value from
// theplatform.py, kept verbatim following the group23/group36
// precedent; CBS's theplatform provider id 'dJ5BDC' and mpx
// account id; ParamountPressExpress's default Brightcove
// account/player ids, which upstream itself uses as fallbacks).
// The Brightcove token is scraped from the page at runtime
// exactly as upstream. None of these are credentials.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH4_C_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch4_draft_c.cpp batch4_draft_c_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch4_c
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "pp_metadataparser.hpp"  // PyRegex (findall in metadata)
#include "traversal.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include "xml_mini.hpp"
#include <algorithm>
#include <cctype>
#include <exception>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {
namespace {

// ---- small Value helpers (c_-prefixed) ----

const Value* c_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
Value c_field(const Value& v, const std::string& key) {
    const Value* p = c_get(v, key);
    return p ? p->deep_copy() : Value();
}
// Copy verbatim, dropping null (null-drop convention).
void c_set_value(Value& out, const char* key, const Value& v) {
    if (!v.is_null()) out.set(key, v.deep_copy());
}
void c_set_str(Value& out, const char* key,
               const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void c_set_num(Value& out, const char* key,
               const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
void c_set_int(Value& out, const char* key,
               const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
// Python `a or b` on JSON values.
Value c_or(const Value& a, const Value& b) {
    return a.truthy() ? a.deep_copy() : b.deep_copy();
}
// Python str() for JSON scalars (f-string interpolation); nullopt
// for containers (Python would interpolate the repr, which no
// real payload shape here relies on).
std::optional<std::string> c_py_str(const Value& v) {
    if (v.is_string()) return v.as_string();
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_null()) return std::string("None");
    if (v.is_number()) {
        double d = v.as_number();
        long long i = static_cast<long long>(d);
        if (static_cast<double>(i) == d) return std::to_string(i);
        return v.dump();
    }
    return std::nullopt;
}
std::optional<std::string> c_str_field(const Value& v,
                                       const std::string& key) {
    const Value* p = c_get(v, key);
    if (!p || !p->is_string()) return std::nullopt;
    return p->as_string();
}
// Python parent[key] where the result is subscripted/iterated:
// KeyError/TypeError -> ExtractorError instead of crashing.
const Value& c_require(const Value& parent, const char* key,
                       const std::string& video_id) {
    const Value* v = c_get(parent, key);
    if (!v)
        throw ExtractorError(std::string("Unable to extract ") + key,
                             false, "", video_id);
    return *v;
}
std::string c_require_str(const Value& parent, const char* key,
                          const std::string& video_id) {
    const Value& v = c_require(parent, key, video_id);
    if (!v.is_string())
        throw ExtractorError(std::string("Unable to extract ") + key,
                             false, "", video_id);
    return v.as_string();
}
bool c_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
bool c_startswith(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
void c_warn(ExtractContext& ctx, const std::string& msg) {
    if (ctx.warn) ctx.warn(msg);
}
bool c_param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* v = c_get(ctx.params, key);
    return v && v->truthy();
}
// Python raise_no_formats(msg, expected=True, video_id=...):
// softened to a warning by ignore_no_formats_error /
// wait_for_video. Returns true when softened (caller continues).
bool c_raise_no_formats(ExtractContext& ctx, const std::string& msg,
                        const std::string& video_id) {
    if (c_param_truthy(ctx, "ignore_no_formats_error") ||
        c_param_truthy(ctx, "wait_for_video")) {
        c_warn(ctx, msg);
        return true;
    }
    throw ExtractorError(msg, true, "", video_id);
}
SearchOpts c_opts(ExtractContext& ctx, bool fatal) {
    SearchOpts o;
    o.fatal = fatal;
    if (!fatal) o.default_value = Value();  // Python default=None
    o.warn = ctx.warn;
    return o;
}
// Python _search_regex(pattern, text, name, default=None): first
// non-null group.
std::optional<std::string> c_rx(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::optional<std::string>& text, const std::string& name) {
    auto hit = search_regex(patterns, text, name, c_opts(ctx, false));
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
// Python _search_regex(..., fatal default): throws
// RegexNotFoundError on no match.
std::string c_rx_fatal(ExtractContext& ctx,
                       const std::vector<std::string>& patterns,
                       const std::string& text,
                       const std::string& name) {
    auto hit = search_regex(patterns, text, name, c_opts(ctx, true));
    if (!hit || !hit->is_string())
        throw RegexNotFoundError("Unable to extract " + name);
    return hit->as_string();
}
// Python _html_search_regex(..., default=None).
std::optional<std::string> c_html_rx(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::optional<std::string>& text, const std::string& name) {
    auto hit =
        html_search_regex(patterns, text, name, c_opts(ctx, false));
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
// traverse_obj (keys..., {str}, any): first string value among
// the keys (any = first not in (None, {}), so '' counts).
std::optional<std::string> c_first_str(
    const Value& obj, const std::vector<const char*>& keys) {
    for (const char* k : keys)
        if (auto v = c_str_field(obj, k)) return v;
    return std::nullopt;
}
// traverse_obj ('creator', (None, ...), {str}, filter, all,
// filter): the value itself or its list elements, strings only,
// truthy only; absent when the result would be empty.
std::optional<Value> c_creators(const Value& obj) {
    const Value* v = c_get(obj, "creator");
    if (!v) return std::nullopt;
    Value out = Value::array({});
    auto push = [&](const Value& e) {
        if (e.is_string() && !e.as_string().empty())
            out.as_array().push_back(e.deep_copy());
    };
    if (v->is_array()) {
        for (const auto& e : v->as_array()) push(e);
    } else {
        push(*v);
    }
    if (out.as_array().empty()) return std::nullopt;
    return out;
}
// traverse_obj ('description', ({str}, (..., all, {' '.join})),
// {clean_html}, filter, any): a string, or a list of strings
// joined with ' ', then clean_html; absent when empty/None.
std::optional<std::string> c_description(const Value& obj) {
    const Value* v = c_get(obj, "description");
    if (!v) return std::nullopt;
    std::optional<std::string> raw;
    if (v->is_string()) {
        raw = v->as_string();
    } else if (v->is_array()) {
        std::string joined;
        bool ok = true;
        for (size_t i = 0; i < v->as_array().size(); ++i) {
            const Value& e = v->as_array()[i];
            if (!e.is_string()) {
                ok = false;
                break;
            }
            if (i) joined += ' ';
            joined += e.as_string();
        }
        if (ok) raw = joined;
    }
    if (!raw) return std::nullopt;
    auto cleaned = clean_html(raw);
    if (!cleaned || cleaned->empty()) return std::nullopt;
    return cleaned;
}

// ===== archiveorg.py: ArchiveOrgIE =====
// Deviations from Python (also noted inline):
//  - Login/cookie not ported: is_logged_in is always false, so
//    private formats are always skipped (upstream keeps them
//    when a logged-in-sig cookie is present; there is no cookie
//    access in the injected-fetcher model).
//  - _EMBED_REGEX: ArchiveOrgIE defines none upstream.
//  - Null-valued keys Python would emit are dropped (entry
//    artist/track, info title/description/uploader/creators/
//    license/release_date/timestamp/location/release_year,
//    format format/width/height/filesize/format_note, thumbnail
//    width/height/filesize, comment id/author/timestamp).
//    Always-present upstream keys stay: id, webpage_url, entry
//    formats/thumbnails/subtitles/_format_sort_fields, comment
//    text/parent, playlist _type/entries.
//  - Two upstream bugs are preserved verbatim (pinned in tests/
//    oracle): subtitle tracks are stored under
//    entry[track['label']] instead of entry['subtitles'][label]
//    (so 'subtitles' stays {}), and thumbnail 'height' is
//    int_or_none(f['width']).
//  - Python KeyError/TypeError/AttributeError paths become
//    ExtractorError instead of crashing: embed page without a
//    <play-av> playlist attribute or with non-JSON/non-list
//    playlist, playlist entries without string 'orig' (or
//    subtitle tracks without string label/file), metadata
//    without object 'metadata'/'files' or string identifier,
//    file entries without string 'name'.
//  - No pagination upstream (embed playlist + metadata JSON are
//    single documents); entries are eager as upstream.

const char* kCArchiveOrgValidUrl =
    R"RE(https?://(?:www\.)?archive\.org/(?:details|embed)/(?P<id>[^?#]+)(?:[?].*)?$)RE";

// utils KNOWN_EXTENSIONS = video + audio + manifests
// (MEDIA_EXTENSIONS with common_* folded in). Case-sensitive,
// exactly as upstream's `extension in KNOWN_EXTENSIONS`.
bool c_known_extension(const std::string& ext) {
    static const std::set<std::string> kKnown = {
        // video (+ common_video)
        "3g2", "3gp", "f4v", "mk3d", "divx", "mpg", "ogv", "m4v",
        "wmv", "avi", "flv", "mkv", "mov", "mp4", "webm",
        // audio (+ common_audio)
        "aac", "ape", "asf", "f4a", "f4b", "m4b", "m4r", "oga",
        "ogx", "spx", "vorbis", "wma", "weba", "aiff", "alac",
        "flac", "m4a", "mka", "mp3", "ogg", "opus", "wav",
        // manifests
        "f4f", "f4m", "m3u8", "smil", "mpd",
    };
    return kKnown.count(ext) != 0;
}

class ArchiveOrgIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "ArchiveOrg"; }
    std::string valid_url() const override {
        return kCArchiveOrgValidUrl;
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id =
            url_unquote_plus(match_id(url).value_or(""));
        std::string identifier = video_id, entry_id;
        if (size_t slash = video_id.find('/');
            slash != std::string::npos) {
            identifier = video_id.substr(0, slash);
            entry_id = video_id.substr(slash + 1);
        }

        // Archive.org metadata API doesn't clearly demarcate
        // playlist entries or subtitle tracks, so we get them
        // from the embeddable player.
        auto embed_page = ctx.webpage(
            "https://archive.org/embed/" + identifier, identifier);
        if (!embed_page)
            throw ExtractorError("Unable to download embed webpage",
                                 false, "", identifier);
        Value playlist = c_playlist_data(*embed_page, identifier);

        // Ordered entries dict (Python dict insertion order).
        std::vector<std::pair<std::string, Value>> entries;
        auto find_entry = [&](const std::string& name) -> Value* {
            for (auto& kv : entries)
                if (kv.first == name) return &kv.second;
            return nullptr;
        };
        for (const auto& p : playlist.as_array()) {
            std::string orig = c_require_str(p, "orig", identifier);
            // If the user specified a playlist entry in the URL,
            // ignore the rest of the playlist.
            if (!entry_id.empty() && orig != entry_id) continue;
            Value entry = Value::object({});
            entry.set("formats", Value::array({}));
            entry.set("thumbnails", Value::array({}));
            c_set_value(entry, "artist", c_field(p, "artist"));
            c_set_value(entry, "track", c_field(p, "title"));
            entry.set("subtitles", Value::object({}));
            entries.emplace_back(orig, entry);
            Value* stored = find_entry(orig);
            const Value* tracks = c_get(p, "tracks");
            if (tracks && tracks->is_array()) {
                for (const auto& track : tracks->as_array()) {
                    if (c_str_field(track, "kind") !=
                        std::optional<std::string>("subtitles"))
                        continue;
                    std::string label =
                        c_require_str(track, "label", identifier);
                    std::string file =
                        c_require_str(track, "file", identifier);
                    size_t first = file.find_first_not_of('/');
                    std::string rel = first == std::string::npos
                                          ? ""
                                          : file.substr(first);
                    // Upstream bug, preserved: this sets
                    // entry[label], not entry['subtitles'][label].
                    stored->set(label,
                                Value::object({{"url",
                                                Value("https://"
                                                      "archive.org/" +
                                                      rel)}}));
                }
            }
        }

        auto metadata = ctx.json(
            "https://archive.org/metadata/" + identifier, identifier);
        if (!metadata || !metadata->is_object())
            throw ExtractorError("Unable to extract metadata", false,
                                 "", identifier);
        const Value& m = c_require(*metadata, "metadata", identifier);
        if (!m.is_object())
            throw ExtractorError("Unable to extract metadata", false,
                                 "", identifier);
        identifier = c_require_str(m, "identifier", identifier);

        Value info = Value::object({});
        c_set_str(info, "title", c_str_field(m, "title"));
        c_set_str(info, "description", c_description(m));
        c_set_str(info, "uploader",
                  c_first_str(m, {"uploader", "adder"}));
        if (auto creators = c_creators(m))
            info.set("creators", *creators);
        if (auto license = c_str_field(m, "licenseurl"))
            c_set_str(info, "license", url_or_none(*license));
        if (auto date = c_str_field(m, "date"))
            c_set_str(info, "release_date", unified_strdate(*date));
        // (('publicdate', 'addeddate'), {unified_timestamp}, any)
        for (const char* k : {"publicdate", "addeddate"}) {
            auto v = c_str_field(m, k);
            if (!v) continue;
            if (auto ts = unified_timestamp(*v)) {
                info.set("timestamp",
                         Value(static_cast<double>(*ts)));
                break;
            }
        }
        c_set_str(info, "location", c_str_field(m, "venue"));
        c_set_int(info, "release_year",
                  int_or_none(c_field(m, "year")));
        info.set("id", Value(identifier));
        info.set("webpage_url",
                 Value("https://archive.org/details/" + identifier));

        const Value& files = c_require(*metadata, "files", identifier);
        if (!files.is_array())
            throw ExtractorError("Unable to extract files", false, "",
                                 identifier);
        for (const auto& f : files.as_array()) {
            std::string name = c_require_str(f, "name", identifier);
            Value* entry = nullptr;
            if (Value* hit = find_entry(name)) {
                Value file_info = Value::object({});
                file_info.set("id", Value(identifier + "/" + name));
                c_set_str(file_info, "title",
                          c_first_str(f, {"title", "name"}));
                c_set_str(file_info, "display_id",
                          c_str_field(f, "name"));
                c_set_str(file_info, "description",
                          c_description(f));
                if (auto creators = c_creators(f))
                    file_info.set("creators", *creators);
                c_set_num(file_info, "duration",
                          parse_duration(c_field(f, "length")));
                c_set_int(file_info, "track_number",
                          int_or_none(c_field(f, "track")));
                c_set_str(file_info, "album", c_str_field(f, "album"));
                c_set_int(file_info, "discnumber",
                          int_or_none(c_field(f, "disc")));
                c_set_int(file_info, "release_year",
                          int_or_none(c_field(f, "year")));
                *hit = merge_dicts({*hit, file_info});
                entry = hit;
            } else if (auto original = c_str_field(f, "original")) {
                entry = find_entry(*original);
                if (!entry) continue;
            } else {
                continue;
            }

            if (c_str_field(f, "format") ==
                std::optional<std::string>("Thumbnail")) {
                Value thumb = Value::object({});
                thumb.set("id", Value(name));
                thumb.set("url", Value("https://archive.org/download/" +
                                       identifier + "/" + name));
                c_set_int(thumb, "width",
                          int_or_none(c_field(f, "width")));
                // Upstream bug, preserved: height from 'width'.
                c_set_int(thumb, "height",
                          int_or_none(c_field(f, "width")));
                c_set_int(thumb, "filesize",
                          int_or_none(c_field(f, "size")));
                entry->find("thumbnails")
                    ->as_array()
                    .push_back(thumb);
            }

            std::optional<std::string> extension;
            if (size_t dot = name.rfind('.');
                dot != std::string::npos)
                extension = name.substr(dot + 1);

            // Private formats are skipped: login/cookie is not
            // ported, so is_logged_in is always false (see header).
            const Value* priv = c_get(f, "private");
            bool is_private = priv && priv->truthy();
            if (extension && c_known_extension(*extension) &&
                !is_private) {
                Value format = Value::object({});
                // urllib.parse.quote(name) with default safe='/',
                // which url_quote's default also is.
                format.set("url",
                           Value("https://archive.org/download/" +
                                 identifier + "/" + url_quote(name)));
                c_set_value(format, "format", c_field(f, "format"));
                c_set_int(format, "width",
                          int_or_none(c_field(f, "width")));
                c_set_int(format, "height",
                          int_or_none(c_field(f, "height")));
                c_set_int(format, "filesize",
                          int_or_none(c_field(f, "size")));
                format.set("protocol", Value("https"));
                auto source = c_str_field(f, "source");
                format.set("source_preference",
                           Value(source && *source == "original"
                                     ? 0
                                     : -1));
                c_set_value(format, "format_note",
                            c_field(f, "source"));
                entry->find("formats")->as_array().push_back(format);
            }
        }

        for (auto& kv : entries)
            kv.second.set("_format_sort_fields",
                          Value::array({Value("source")}));

        if (entries.size() == 1) {
            // If there's only one item, use it as the main info
            // dict. merge_dicts: first dict wins per key.
            const Value& only_video = entries[0].second;
            info = entry_id.empty()
                       ? merge_dicts({info, only_video})
                       : merge_dicts({only_video, info});
        } else {
            // Otherwise, we have a playlist (including the
            // zero-entry case when entry_id matched nothing,
            // exactly as upstream).
            info.set("_type", Value("playlist"));
            Value list = Value::array({});
            for (auto& kv : entries)
                list.as_array().push_back(kv.second.deep_copy());
            info.set("entries", list);
        }

        const Value* reviews = c_get(*metadata, "reviews");
        if (reviews && reviews->truthy()) {
            Value comments = Value::array({});
            if (reviews->is_array()) {
                for (const auto& review : reviews->as_array()) {
                    Value comment = Value::object({});
                    c_set_value(comment, "id",
                                c_field(review, "review_id"));
                    c_set_value(comment, "author",
                                c_field(review, "reviewer"));
                    // join_nonempty('reviewtitle', 'reviewbody',
                    // from_dict=review, delim='\n\n')
                    std::vector<std::optional<std::string>> parts;
                    for (const char* k :
                         {"reviewtitle", "reviewbody"}) {
                        Value v = c_field(review, k);
                        if (v.truthy()) parts.push_back(c_py_str(v));
                        else parts.push_back(std::nullopt);
                    }
                    comment.set("text",
                                Value(join_nonempty(parts, "\n\n")));
                    if (auto created =
                            c_str_field(review, "createdate"))
                        c_set_int(comment, "timestamp",
                                  unified_timestamp(*created));
                    comment.set("parent", Value("root"));
                    comments.as_array().push_back(comment);
                }
            }
            info.set("comments", comments);
        }

        return info;
    }

private:
    // ArchiveOrgIE._playlist_data
    static Value c_playlist_data(const std::string& webpage,
                                 const std::string& identifier) {
        std::string element;
        try {
            element =
                get_element_text_and_html_by_tag("play-av", webpage)
                    .second;
        } catch (const std::exception&) {
            // Python: IndexError from [1] on a missing element.
            throw ExtractorError("Unable to extract playlist", false,
                                 "", identifier);
        }
        Value attrs = extract_attributes(element);
        auto playlist = c_str_field(attrs, "playlist");
        if (!playlist)
            throw ExtractorError("Unable to extract playlist", false,
                                 "", identifier);
        auto parsed = parse_json_ie(*playlist, identifier, nullptr,
                                    false);
        if (!parsed || !parsed->is_array())
            throw ExtractorError("Unable to extract playlist", false,
                                 "", identifier);
        return *parsed;
    }
};

// ===== archiveorg.py: YoutubeWebArchiveIE =====
// Deviations from Python (also noted inline):
//  - _VALID_URL: (?x) flattened and the (?(prefix)...) conditional
//    (PyRegex has no conditional groups) rewritten as two
//    alternation branches, following the batch2 HotStar
//    precedent: ytarchive: branch first (id2/date2), then the
//    web.archive.org branch (id/date). suitable() is equivalent
//    to upstream (pinned in tests/oracle on all upstream
//    only_matching cases); the only residual deviation is
//    match_id(), which returns nullopt for ytarchive: URLs where
//    Python returns the id (real_extract reads id/id2).
//  - _EMBED_REGEX: none defined upstream.
//  - write_debug('Captures to try: ...') is dropped (no debug
//    sink in ExtractContext; batch precedent).
//  - CDX API query: the fetcher's query map cannot repeat keys,
//    and _call_cdx_api sends repeated filter/collapse params, so
//    the query string is built into the URL (same parameter
//    order/encoding as upstream's urlencode(doseq=True)) and no
//    query map is passed. Observable only in the request log
//    shape, not in results.
//  - Pagination/eager caps: CDX limit=500 is upstream's own.
//    Capture webpage attempts are capped at 100 (upstream is
//    unbounded under the 'captures' check_all extractor arg;
//    without check_all at most 5 captures are tried, so the cap
//    only bites pathological check_all runs). Thumbnail CDX
//    calls are bounded by the server list (1, or 26 under
//    check_all) exactly as upstream.
//  - Null-valued keys Python would emit are dropped (metadata
//    title/description/upload_date/uploader/channel_id/
//    channel_url/duration/uploader_url/uploader_id, format
//    format_id/ext/filesize, thumbnail filesize/preference).
//    Always-present upstream keys stay: id, thumbnails (possibly
//    empty), formats (possibly empty after a softened
//    raise_no_formats).
//  - Python KeyError/TypeError paths become ExtractorError or
//    empty-object handling instead of crashing: videoinfo /
//    player-response / initial-data payloads that are not
//    objects, CDX rows missing timestamp/original, format
//    entries without a usable url (filtered exactly as
//    upstream's url_or_none traverse filter).

// Each branch is wrapped in its own (?:...): the unwrapped
// (?:A|B) form makes libstdc++ std::regex throw "Mismatched
// '(' and ')'" for this pattern (verified while drafting).
const char* kCYoutubeWebArchiveValidUrl =
    R"RE((?:(?:(?P<prefix>ytarchive:)(?P<id2>[0-9A-Za-z_-]{11})(?::(?P<date2>[0-9]{14}))?$)|(?:(?:https?://)?web\.archive\.org/(?:web/)?(?:(?P<date>[0-9]{14})?[0-9A-Za-z_*]*/)?(?:https?(?::|%3[Aa])//)?(?:(?:\w+\.)?youtube\.com(?::(?:80|443))?/watch(?:\.php)?(?:\?|%3[fF])(?:[^\#]+(?:&|%26))?v(?:=|%3[dD])|(?:wayback-fakeurl\.archive\.org/yt/))(?P<id>[0-9A-Za-z_-]{11})(?:%26|[#&]|$))))RE";

// YoutubeBaseInfoExtractor regexes, inlined (the youtube package
// is not ported as a shared header). _YT_INITIAL_PLAYER_
// RESPONSE_RE here is YoutubeWebArchiveIE's override, which
// prepends the window[...] alternative to the base pattern.
const char* kCYtInitialDataRe =
    R"RE((?:window\s*\[\s*["']ytInitialData["']\s*\]|ytInitialData)\s*=)RE";
const char* kCYtInitialPlayerResponseRe =
    R"RE((?:window\s*\[\s*["']ytInitialPlayerResponse["']\s*\]|ytInitialPlayerResponse)\s*=[(\s]*|ytInitialPlayerResponse\s*=)RE";

const long long kCOldestCaptureDate = 20050214000000LL;
const long long kCNewestCaptureDate = 20500101000000LL;
// Eager cap on capture webpage attempts (see header).
const size_t kCMaxCaptureAttempts = 100;

// YoutubeWebArchiveIE._FORMATS (itag -> format dict), verbatim.
const std::map<std::string, Value>& c_yt_archive_formats() {
    static const std::map<std::string, Value> kFormats = {
        {"5", Value::object({{"ext", Value("flv")}, {"width", Value(400)}, {"height", Value(240)}, {"acodec", Value("mp3")}, {"vcodec", Value("h263")}})},
        {"6", Value::object({{"ext", Value("flv")}, {"width", Value(450)}, {"height", Value(270)}, {"acodec", Value("mp3")}, {"vcodec", Value("h263")}})},
        {"13", Value::object({{"ext", Value("3gp")}, {"acodec", Value("aac")}, {"vcodec", Value("mp4v")}})},
        {"17", Value::object({{"ext", Value("3gp")}, {"width", Value(176)}, {"height", Value(144)}, {"acodec", Value("aac")}, {"vcodec", Value("mp4v")}})},
        {"18", Value::object({{"ext", Value("mp4")}, {"width", Value(640)}, {"height", Value(360)}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"22", Value::object({{"ext", Value("mp4")}, {"width", Value(1280)}, {"height", Value(720)}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"34", Value::object({{"ext", Value("flv")}, {"width", Value(640)}, {"height", Value(360)}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"35", Value::object({{"ext", Value("flv")}, {"width", Value(854)}, {"height", Value(480)}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"36", Value::object({{"ext", Value("3gp")}, {"width", Value(320)}, {"acodec", Value("aac")}, {"vcodec", Value("mp4v")}})},
        {"37", Value::object({{"ext", Value("mp4")}, {"width", Value(1920)}, {"height", Value(1080)}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"38", Value::object({{"ext", Value("mp4")}, {"width", Value(4096)}, {"height", Value(3072)}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"43", Value::object({{"ext", Value("webm")}, {"width", Value(640)}, {"height", Value(360)}, {"acodec", Value("vorbis")}, {"vcodec", Value("vp8")}})},
        {"44", Value::object({{"ext", Value("webm")}, {"width", Value(854)}, {"height", Value(480)}, {"acodec", Value("vorbis")}, {"vcodec", Value("vp8")}})},
        {"45", Value::object({{"ext", Value("webm")}, {"width", Value(1280)}, {"height", Value(720)}, {"acodec", Value("vorbis")}, {"vcodec", Value("vp8")}})},
        {"46", Value::object({{"ext", Value("webm")}, {"width", Value(1920)}, {"height", Value(1080)}, {"acodec", Value("vorbis")}, {"vcodec", Value("vp8")}})},
        {"59", Value::object({{"ext", Value("mp4")}, {"width", Value(854)}, {"height", Value(480)}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"78", Value::object({{"ext", Value("mp4")}, {"width", Value(854)}, {"height", Value(480)}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"82", Value::object({{"ext", Value("mp4")}, {"height", Value(360)}, {"format_note", Value("3D")}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}, {"preference", Value(-20)}})},
        {"83", Value::object({{"ext", Value("mp4")}, {"height", Value(480)}, {"format_note", Value("3D")}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}, {"preference", Value(-20)}})},
        {"84", Value::object({{"ext", Value("mp4")}, {"height", Value(720)}, {"format_note", Value("3D")}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}, {"preference", Value(-20)}})},
        {"85", Value::object({{"ext", Value("mp4")}, {"height", Value(1080)}, {"format_note", Value("3D")}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}, {"preference", Value(-20)}})},
        {"100", Value::object({{"ext", Value("webm")}, {"height", Value(360)}, {"format_note", Value("3D")}, {"acodec", Value("vorbis")}, {"vcodec", Value("vp8")}, {"preference", Value(-20)}})},
        {"101", Value::object({{"ext", Value("webm")}, {"height", Value(480)}, {"format_note", Value("3D")}, {"acodec", Value("vorbis")}, {"vcodec", Value("vp8")}, {"preference", Value(-20)}})},
        {"102", Value::object({{"ext", Value("webm")}, {"height", Value(720)}, {"format_note", Value("3D")}, {"acodec", Value("vorbis")}, {"vcodec", Value("vp8")}, {"preference", Value(-20)}})},
        {"91", Value::object({{"ext", Value("mp4")}, {"height", Value(144)}, {"format_note", Value("HLS")}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"92", Value::object({{"ext", Value("mp4")}, {"height", Value(240)}, {"format_note", Value("HLS")}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"93", Value::object({{"ext", Value("mp4")}, {"height", Value(360)}, {"format_note", Value("HLS")}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"94", Value::object({{"ext", Value("mp4")}, {"height", Value(480)}, {"format_note", Value("HLS")}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"95", Value::object({{"ext", Value("mp4")}, {"height", Value(720)}, {"format_note", Value("HLS")}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"96", Value::object({{"ext", Value("mp4")}, {"height", Value(1080)}, {"format_note", Value("HLS")}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"132", Value::object({{"ext", Value("mp4")}, {"height", Value(240)}, {"format_note", Value("HLS")}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"151", Value::object({{"ext", Value("mp4")}, {"height", Value(72)}, {"format_note", Value("HLS")}, {"acodec", Value("aac")}, {"vcodec", Value("h264")}})},
        {"133", Value::object({{"ext", Value("mp4")}, {"height", Value(240)}, {"vcodec", Value("h264")}, {"acodec", Value("none")}})},
        {"134", Value::object({{"ext", Value("mp4")}, {"height", Value(360)}, {"vcodec", Value("h264")}, {"acodec", Value("none")}})},
        {"135", Value::object({{"ext", Value("mp4")}, {"height", Value(480)}, {"vcodec", Value("h264")}, {"acodec", Value("none")}})},
        {"136", Value::object({{"ext", Value("mp4")}, {"height", Value(720)}, {"vcodec", Value("h264")}, {"acodec", Value("none")}})},
        {"137", Value::object({{"ext", Value("mp4")}, {"height", Value(1080)}, {"vcodec", Value("h264")}, {"acodec", Value("none")}})},
        {"138", Value::object({{"ext", Value("mp4")}, {"vcodec", Value("h264")}, {"acodec", Value("none")}})},
        {"160", Value::object({{"ext", Value("mp4")}, {"height", Value(144)}, {"vcodec", Value("h264")}, {"acodec", Value("none")}})},
        {"212", Value::object({{"ext", Value("mp4")}, {"height", Value(480)}, {"vcodec", Value("h264")}, {"acodec", Value("none")}})},
        {"264", Value::object({{"ext", Value("mp4")}, {"height", Value(1440)}, {"vcodec", Value("h264")}, {"acodec", Value("none")}})},
        {"298", Value::object({{"ext", Value("mp4")}, {"height", Value(720)}, {"vcodec", Value("h264")}, {"fps", Value(60)}, {"acodec", Value("none")}})},
        {"299", Value::object({{"ext", Value("mp4")}, {"height", Value(1080)}, {"vcodec", Value("h264")}, {"fps", Value(60)}, {"acodec", Value("none")}})},
        {"266", Value::object({{"ext", Value("mp4")}, {"height", Value(2160)}, {"vcodec", Value("h264")}, {"acodec", Value("none")}})},
        {"139", Value::object({{"ext", Value("m4a")}, {"acodec", Value("aac")}, {"vcodec", Value("none")}})},
        {"140", Value::object({{"ext", Value("m4a")}, {"acodec", Value("aac")}, {"vcodec", Value("none")}})},
        {"141", Value::object({{"ext", Value("m4a")}, {"acodec", Value("aac")}, {"vcodec", Value("none")}})},
        {"256", Value::object({{"ext", Value("m4a")}, {"acodec", Value("aac")}, {"vcodec", Value("none")}})},
        {"258", Value::object({{"ext", Value("m4a")}, {"acodec", Value("aac")}, {"vcodec", Value("none")}})},
        {"325", Value::object({{"ext", Value("m4a")}, {"acodec", Value("dtse")}, {"vcodec", Value("none")}})},
        {"328", Value::object({{"ext", Value("m4a")}, {"acodec", Value("ec-3")}, {"vcodec", Value("none")}})},
        {"167", Value::object({{"ext", Value("webm")}, {"height", Value(360)}, {"width", Value(640)}, {"vcodec", Value("vp8")}})},
        {"168", Value::object({{"ext", Value("webm")}, {"height", Value(480)}, {"width", Value(854)}, {"vcodec", Value("vp8")}})},
        {"169", Value::object({{"ext", Value("webm")}, {"height", Value(720)}, {"width", Value(1280)}, {"vcodec", Value("vp8")}})},
        {"170", Value::object({{"ext", Value("webm")}, {"height", Value(1080)}, {"width", Value(1920)}, {"vcodec", Value("vp8")}})},
        {"218", Value::object({{"ext", Value("webm")}, {"height", Value(480)}, {"width", Value(854)}, {"vcodec", Value("vp8")}})},
        {"219", Value::object({{"ext", Value("webm")}, {"height", Value(480)}, {"width", Value(854)}, {"vcodec", Value("vp8")}})},
        {"278", Value::object({{"ext", Value("webm")}, {"height", Value(144)}, {"vcodec", Value("vp9")}, {"acodec", Value("none")}})},
        {"242", Value::object({{"ext", Value("webm")}, {"height", Value(240)}, {"vcodec", Value("vp9")}, {"acodec", Value("none")}})},
        {"243", Value::object({{"ext", Value("webm")}, {"height", Value(360)}, {"vcodec", Value("vp9")}, {"acodec", Value("none")}})},
        {"244", Value::object({{"ext", Value("webm")}, {"height", Value(480)}, {"vcodec", Value("vp9")}, {"acodec", Value("none")}})},
        {"245", Value::object({{"ext", Value("webm")}, {"height", Value(480)}, {"vcodec", Value("vp9")}, {"acodec", Value("none")}})},
        {"246", Value::object({{"ext", Value("webm")}, {"height", Value(480)}, {"vcodec", Value("vp9")}, {"acodec", Value("none")}})},
        {"247", Value::object({{"ext", Value("webm")}, {"height", Value(720)}, {"vcodec", Value("vp9")}, {"acodec", Value("none")}})},
        {"248", Value::object({{"ext", Value("webm")}, {"height", Value(1080)}, {"vcodec", Value("vp9")}, {"acodec", Value("none")}})},
        {"271", Value::object({{"ext", Value("webm")}, {"height", Value(1440)}, {"vcodec", Value("vp9")}, {"acodec", Value("none")}})},
        {"272", Value::object({{"ext", Value("webm")}, {"height", Value(2160)}, {"vcodec", Value("vp9")}, {"acodec", Value("none")}})},
        {"302", Value::object({{"ext", Value("webm")}, {"height", Value(720)}, {"vcodec", Value("vp9")}, {"fps", Value(60)}, {"acodec", Value("none")}})},
        {"303", Value::object({{"ext", Value("webm")}, {"height", Value(1080)}, {"vcodec", Value("vp9")}, {"fps", Value(60)}, {"acodec", Value("none")}})},
        {"308", Value::object({{"ext", Value("webm")}, {"height", Value(1440)}, {"vcodec", Value("vp9")}, {"fps", Value(60)}, {"acodec", Value("none")}})},
        {"313", Value::object({{"ext", Value("webm")}, {"height", Value(2160)}, {"vcodec", Value("vp9")}, {"acodec", Value("none")}})},
        {"315", Value::object({{"ext", Value("webm")}, {"height", Value(2160)}, {"vcodec", Value("vp9")}, {"fps", Value(60)}, {"acodec", Value("none")}})},
        {"171", Value::object({{"ext", Value("webm")}, {"acodec", Value("vorbis")}, {"vcodec", Value("none")}})},
        {"172", Value::object({{"ext", Value("webm")}, {"acodec", Value("vorbis")}, {"vcodec", Value("none")}})},
        {"249", Value::object({{"ext", Value("webm")}, {"acodec", Value("opus")}, {"vcodec", Value("none")}})},
        {"250", Value::object({{"ext", Value("webm")}, {"acodec", Value("opus")}, {"vcodec", Value("none")}})},
        {"251", Value::object({{"ext", Value("webm")}, {"acodec", Value("opus")}, {"vcodec", Value("none")}})},
        {"394", Value::object({{"ext", Value("mp4")}, {"height", Value(144)}, {"vcodec", Value("av01.0.00M.08")}, {"acodec", Value("none")}})},
        {"395", Value::object({{"ext", Value("mp4")}, {"height", Value(240)}, {"vcodec", Value("av01.0.00M.08")}, {"acodec", Value("none")}})},
        {"396", Value::object({{"ext", Value("mp4")}, {"height", Value(360)}, {"vcodec", Value("av01.0.01M.08")}, {"acodec", Value("none")}})},
        {"397", Value::object({{"ext", Value("mp4")}, {"height", Value(480)}, {"vcodec", Value("av01.0.04M.08")}, {"acodec", Value("none")}})},
        {"398", Value::object({{"ext", Value("mp4")}, {"height", Value(720)}, {"vcodec", Value("av01.0.05M.08")}, {"acodec", Value("none")}})},
        {"399", Value::object({{"ext", Value("mp4")}, {"height", Value(1080)}, {"vcodec", Value("av01.0.08M.08")}, {"acodec", Value("none")}})},
        {"400", Value::object({{"ext", Value("mp4")}, {"height", Value(1440)}, {"vcodec", Value("av01.0.12M.08")}, {"acodec", Value("none")}})},
        {"401", Value::object({{"ext", Value("mp4")}, {"height", Value(2160)}, {"vcodec", Value("av01.0.12M.08")}, {"acodec", Value("none")}})},
    };
    return kFormats;
}

// YoutubeWebArchiveIE._call_cdx_api. Returns nullopt where
// Python returns None (empty/unparseable response), warning on
// a malformed response exactly as upstream (bug_reports_message
// suffix dropped, extractor_common convention).
std::optional<std::vector<Value>> c_call_cdx_api(
    ExtractContext& ctx, const std::string& item_id,
    const std::string& url,
    const std::vector<std::string>& filters = {},
    const std::vector<std::string>& collapse = {},
    const std::vector<std::pair<std::string, std::string>>& query = {},
    bool fatal = false) {
    // Ordered query pairs; `query` overrides by key like
    // upstream's dict update, new keys append at the end.
    std::vector<std::pair<std::string, std::string>> pairs = {
        {"url", url},
        {"output", "json"},
        {"fl", "original,mimetype,length,timestamp"},
        {"limit", "500"},
        {"filter", "statuscode:200"},
    };
    for (const auto& f : filters) pairs.emplace_back("filter", f);
    for (const auto& c : collapse) pairs.emplace_back("collapse", c);
    for (const auto& kv : query) {
        bool replaced = false;
        for (auto& p : pairs) {
            if (p.first == kv.first) {
                p.second = kv.second;
                replaced = true;
            }
        }
        if (!replaced) pairs.push_back(kv);
    }
    std::string full = "https://web.archive.org/cdx/search/cdx";
    char sep = '?';
    for (const auto& kv : pairs) {
        full += sep + url_quote_plus(kv.first) + "=" +
                url_quote_plus(kv.second);
        sep = '&';
    }
    auto res = download_json(ctx.fetch, full, item_id, std::nullopt,
                             fatal, std::nullopt, {}, {}, nullptr,
                             ctx.warn);
    if (res && res->is_array() && res->as_array().size() >= 2) {
        // [header, row, ...] -> list of dicts (zip semantics:
        // short rows miss trailing keys, long rows truncate).
        const Value& header = res->as_array()[0];
        std::vector<Value> out;
        for (size_t i = 1; i < res->as_array().size(); ++i) {
            const Value& row = res->as_array()[i];
            Value dict = Value::object({});
            if (header.is_array() && row.is_array()) {
                size_t n = std::min(header.as_array().size(),
                                    row.as_array().size());
                for (size_t j = 0; j < n; ++j) {
                    if (auto key = c_py_str(header.as_array()[j]))
                        dict.set(*key,
                                 row.as_array()[j].deep_copy());
                }
            }
            out.push_back(dict);
        }
        return out;
    }
    if (!res || !res->is_array() || !res->as_array().empty())
        c_warn(ctx, "Error while parsing CDX API response");
    return std::nullopt;
}

// YoutubeBaseInfoExtractor._get_text(data, key) for a single key:
// {simpleText} or {runs: [{text}, ...]} (or a bare runs list).
std::optional<std::string> c_yt_get_text(const Value& data,
                                         const char* key) {
    const Value* item = c_get(data, key);
    if (!item) return std::nullopt;
    if (item->is_object()) {
        if (auto simple = c_str_field(*item, "simpleText");
            simple && !simple->empty())
            return simple;
        const Value* runs = c_get(*item, "runs");
        if (runs && runs->is_array()) {
            std::string text;
            for (const auto& run : runs->as_array())
                if (auto t = c_str_field(run, "text")) text += *t;
            if (!text.empty()) return text;
        }
    } else if (item->is_array()) {
        std::string text;
        for (const auto& run : item->as_array())
            if (auto t = c_str_field(run, "text")) text += *t;
        if (!text.empty()) return text;
    }
    return std::nullopt;
}

// First truthy string among the candidates (Python `a or b or
// ...` where every operand is str-or-None).
std::optional<std::string> c_first_truthy(
    const std::vector<std::optional<std::string>>& candidates) {
    for (const auto& c : candidates)
        if (c && !c->empty()) return c;
    return std::nullopt;
}

class YoutubeWebArchiveIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "YoutubeWebArchive";
    }
    std::string valid_url() const override {
        return kCYoutubeWebArchiveValidUrl;
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        (void)groups;
        auto group = [&](const char* name)
            -> std::optional<std::string> {
            auto it = named.find(name);
            if (it == named.end() || it->second.empty())
                return std::nullopt;
            return it->second;
        };
        // id is the web.archive.org branch, id2 the ytarchive:
        // branch (see header); date/date2 likewise.
        std::string video_id =
            group("id").value_or(group("id2").value_or(""));
        std::optional<std::string> url_date =
            group("date") ? group("date") : group("date2");

        auto video_info = ctx.json(
            "https://web.archive.org/__wb/videoinfo", video_id, true,
            std::nullopt,
            {{"vtype", "youtube"}, {"vid", video_id}});
        if (!video_info || !video_info->is_object())
            throw ExtractorError("Unable to extract video info",
                                 false, "", video_id);
        const Value* formats_field = c_get(*video_info, "formats");
        if (!formats_field || !formats_field->truthy()) {
            // Softened by ignore_no_formats_error/wait_for_video;
            // otherwise throws (expected=True upstream).
            c_raise_no_formats(
                ctx,
                "The requested video is not archived or indexed",
                video_id);
        }

        std::vector<long long> capture_dates = c_get_capture_dates(
            ctx, video_id,
            url_date ? int_or_none(Value(*url_date)) : std::nullopt);
        Value info = Value::object({{"id", Value(video_id)}});
        size_t attempts = 0;
        for (long long capture : capture_dates) {
            if (++attempts > kCMaxCaptureAttempts) break;
            std::string capture_url =
                "https://web.archive.org/web/" +
                std::to_string(capture) +
                "if_/http://www.youtube.com/watch?v=" + video_id;
            auto webpage = ctx.webpage(
                capture_url, video_id, false,
                "unable to download capture webpage (it may not be "
                "archived)");
            Value current =
                c_extract_metadata(ctx, video_id, webpage.value_or(""));
            // Try avoid getting deleted video metadata.
            const Value* title = c_get(current, "title");
            if (title && title->truthy()) {
                info = merge_dicts({info, current});
                if (!c_check_all(ctx, "captures")) break;
            }
        }

        info.set("thumbnails", c_extract_thumbnails(ctx, video_id));

        Value formats = Value::array({});
        const Value* dmux = c_get(*video_info, "dmux");
        if (dmux && dmux->truthy()) {
            const Value* by_kind = c_get(*video_info, "formats");
            if (by_kind && by_kind->is_object()) {
                if (const Value* vf = c_get(*by_kind, "video");
                    vf && vf->is_array())
                    for (const auto& fmt : vf->as_array())
                        if (c_usable_fmt(fmt))
                            formats.as_array().push_back(c_parse_fmt(
                                fmt, {{"acodec", Value("none")}}));
                if (const Value* af = c_get(*by_kind, "audio");
                    af && af->is_array())
                    for (const auto& fmt : af->as_array())
                        if (c_usable_fmt(fmt))
                            formats.as_array().push_back(c_parse_fmt(
                                fmt, {{"vcodec", Value("none")}}));
            }
        } else if (formats_field && formats_field->is_array()) {
            for (const auto& fmt : formats_field->as_array())
                if (c_usable_fmt(fmt))
                    formats.as_array().push_back(
                        c_parse_fmt(fmt, {}));
        }
        info.set("formats", formats);
        return info;
    }

private:
    // 'check_all' in self._configuration_arg('check_all') style:
    // _configuration_arg(key) with ie_key YoutubeWebArchive.
    static bool c_check_all(ExtractContext& ctx, const char* what) {
        auto args = configuration_arg(ctx.params, "check_all",
                                      "YoutubeWebArchive");
        return std::find(args.begin(), args.end(), what) !=
               args.end();
    }

    // traverse_obj(formats, lambda _, v: url_or_none(v['url']))
    static bool c_usable_fmt(const Value& fmt) {
        auto url = c_str_field(fmt, "url");
        return url && url_or_none(*url).has_value();
    }

    // YoutubeWebArchiveIE._parse_fmt
    static Value c_parse_fmt(
        const Value& fmt,
        const std::vector<std::pair<std::string, Value>>& extra) {
        std::string url = c_str_field(fmt, "url").value_or("");
        QueryParams qs = parse_qs(url);
        auto qs_first = [&](const char* key)
            -> std::optional<std::string> {
            const auto* values = qs.get(key);
            if (!values || values->empty()) return std::nullopt;
            return (*values)[0];
        };
        auto format_id = qs_first("itag");
        Value out = Value::object({});
        c_set_str(out, "format_id", format_id);
        if (format_id) {
            auto it = c_yt_archive_formats().find(*format_id);
            if (it != c_yt_archive_formats().end())
                for (const auto& kv : it->second.as_object())
                    out.set(kv.first, kv.second.deep_copy());
        }
        out.set("url",
                Value("https://web.archive.org/web/2id_/" + url));
        // traverse 'ext' {str} overrides the _FORMATS ext only
        // when present (dict unpacking order upstream).
        c_set_str(out, "ext", c_str_field(fmt, "ext"));
        if (auto clen = qs_first("clen"))
            c_set_int(out, "filesize", int_or_none(Value(*clen)));
        for (const auto& kv : extra) out.set(kv.first, kv.second);
        return out;
    }

    // YoutubeWebArchiveIE._extract_thumbnails
    static Value c_extract_thumbnails(ExtractContext& ctx,
                                      const std::string& video_id) {
        bool try_all = c_check_all(ctx, "thumbnails");
        // _YT_DEFAULT_THUMB_SERVERS / _YT_ALL_THUMB_SERVERS
        // (orderedSet: i.ytimg.com first, then img.youtube.com,
        // then i/s x 0..4,9, duplicates removed).
        std::vector<std::string> servers = {"i.ytimg.com"};
        if (try_all) {
            servers.push_back("img.youtube.com");
            for (char c : {'i', 's'})
                for (const char* n : {"", "1", "2", "3", "4", "9"})
                    servers.push_back(std::string(1, c) + n +
                                      ".ytimg.com");
            servers = ordered_set(servers);
        }
        Value thumbnails = Value::array({});
        for (const auto& server : servers) {
            for (const char* ext :
                 (try_all ? std::vector<const char*>{"jpg", "webp"}
                          : std::vector<const char*>{"jpg"})) {
                std::string base = "http://" + server + "/vi" +
                                   (std::string(ext) == "webp"
                                        ? "_webp"
                                        : "") +
                                   "/" + video_id;
                auto response = c_call_cdx_api(
                    ctx, video_id, base,
                    {"mimetype:image/(?:webp|jpeg)"}, {"urlkey"},
                    {{"matchType", "prefix"}});
                if (!response || response->empty()) continue;
                for (const auto& thumb : *response) {
                    Value entry = Value::object({});
                    auto ts = int_or_none(c_field(thumb, "timestamp"));
                    long long stamp =
                        (ts && *ts) ? *ts : kCOldestCaptureDate;
                    entry.set(
                        "url",
                        Value("https://web.archive.org/web/" +
                              std::to_string(stamp) + "if_/" +
                              c_str_field(thumb, "original")
                                  .value_or("")));
                    c_set_int(entry, "filesize",
                              int_or_none(c_field(thumb, "length")));
                    c_set_int(entry, "preference",
                              int_or_none(c_field(thumb, "length")));
                    thumbnails.as_array().push_back(entry);
                }
                if (!try_all) break;
            }
            if (!try_all && !thumbnails.as_array().empty()) break;
        }
        remove_duplicate_formats(thumbnails);
        return thumbnails;
    }

    // YoutubeWebArchiveIE._get_capture_dates
    static std::vector<long long> c_get_capture_dates(
        ExtractContext& ctx, const std::string& video_id,
        std::optional<long long> url_date) {
        // Note: CDX API will not find watch pages with extra
        // params in the url.
        auto response = c_call_cdx_api(
            ctx, video_id,
            "https://www.youtube.com/watch?v=" + video_id,
            {"mimetype:text/html"}, {"timestamp:6", "digest"},
            {{"matchType", "prefix"}});
        std::vector<long long> all_captures;
        if (response) {
            for (const auto& row : *response)
                if (auto ts = int_or_none(c_field(row, "timestamp")))
                    all_captures.push_back(*ts);
        }
        std::sort(all_captures.begin(), all_captures.end());

        // Prefer the new polymer UI captures as we support
        // extracting more metadata from them. WBM captures seem
        // to all switch to this layout ~July 2020.
        std::vector<long long> modern;
        for (long long ts : all_captures)
            if (ts >= 20200701000000LL) modern.push_back(ts);

        std::vector<long long> capture_dates;
        if (!modern.empty()) capture_dates.push_back(modern[0]);
        if (url_date) capture_dates.push_back(*url_date);
        if (!all_captures.empty())
            capture_dates.push_back(all_captures[0]);
        if (c_check_all(ctx, "captures")) {
            capture_dates.insert(capture_dates.end(), modern.begin(),
                                 modern.end());
            capture_dates.insert(capture_dates.end(),
                                 all_captures.begin(),
                                 all_captures.end());
        }
        // Fallbacks if any of the above fail.
        capture_dates.push_back(kCOldestCaptureDate);
        capture_dates.push_back(kCNewestCaptureDate);
        // orderedSet(filter(None, capture_dates))
        std::vector<long long> nonzero;
        for (long long ts : capture_dates)
            if (ts) nonzero.push_back(ts);
        return ordered_set(nonzero);
    }

    // YoutubeWebArchiveIE._extract_webpage_title
    static std::optional<std::string> c_extract_webpage_title(
        ExtractContext& ctx, const std::string& webpage) {
        SearchOpts title_opts = c_opts(ctx, false);
        title_opts.default_value = Value("");
        std::string page_title =
            html_extract_title(webpage, "title", title_opts)
                .value_or("");
        // YouTube video pages appear to always have either
        // 'YouTube -' as prefix or '- YouTube' as suffix.
        auto hit = html_search_regex(
            {R"RE((?:YouTube\s*-\s*(.*)$)|(?:(.*)\s*-\s*YouTube$))RE"},
            page_title, "title", title_opts);
        if (hit && hit->is_string() && !hit->as_string().empty())
            return hit->as_string();
        return std::nullopt;
    }

    // YoutubeWebArchiveIE._extract_metadata
    static Value c_extract_metadata(ExtractContext& ctx,
                                    const std::string& video_id,
                                    const std::string& webpage) {
        auto search_meta = [&](const std::vector<std::string>& names)
            -> std::optional<std::string> {
            if (webpage.empty()) return std::nullopt;
            return html_search_meta(names, webpage, std::nullopt,
                                    c_opts(ctx, false));
        };
        Value player_response = search_json(
            kCYtInitialPlayerResponseRe, webpage,
            "initial player response", video_id, "",
            R"({(?s:.+)})", false, Value::object({}), nullptr,
            ctx.warn);
        Value initial_data = search_json(
            kCYtInitialDataRe, webpage, "initial data", video_id, "",
            R"({(?s:.+)})", false, Value::object({}), nullptr,
            ctx.warn);
        if (!player_response.is_object())
            player_response = Value::object({});
        if (!initial_data.is_object())
            initial_data = Value::object({});

        Value ytcfg = Value::object({});
        for (const auto& groups : findall_regex(
                 R"RE(yt\.setConfig\(\s*(\{\s*(?s:.+?)\s*\})\s*\);)RE",
                 webpage)) {
            if (groups.size() < 2) continue;
            auto parsed = parse_json_ie(
                groups[1], video_id,
                [](const std::string& s) { return js_to_json(s); },
                false, "", true, ctx.warn);
            if (parsed && parsed->is_object())
                for (const auto& kv : parsed->as_object())
                    ytcfg.set(kv.first, kv.second.deep_copy());
        }

        // XXX: this also may contain a 'ptchn' key.
        Value player_config = search_json(
            R"RE((?:yt\.playerConfig|ytplayer\.config|swfConfig)\s*=)RE",
            webpage, "player config", video_id, "", R"({(?s:.+)})",
            false, Value(), nullptr, ctx.warn);
        if (!player_config.truthy())
            player_config = c_field(ytcfg, "PLAYER_CONFIG");
        if (!player_config.is_object())
            player_config = Value::object({});

        // XXX: this may also contain a 'creator' key.
        Value swf_args = search_json(
            R"RE(swfArgs\s*=)RE", webpage, "swf config", video_id, "",
            R"({(?s:.+)})", false, Value::object({}), nullptr,
            ctx.warn);
        if (swf_args.truthy() && !c_get(player_config, "args"))
            player_config.set("args", swf_args.deep_copy());

        if (!player_response.truthy()) {
            // April 2020: player response inside player config.
            std::string raw = "{}";
            if (const Value* args = c_get(player_config, "args"))
                if (auto pr = c_str_field(*args, "player_response");
                    pr && !pr->empty())
                    raw = *pr;
            auto parsed = parse_json_ie(raw, video_id, nullptr, false);
            player_response =
                parsed && parsed->is_object() ? *parsed
                                              : Value::object({});
        }

        // initial_data contents/.../videoPrimaryInfoRenderer
        Value initial_data_video = Value::object({});
        if (const Value* contents = c_get(initial_data, "contents"))
            if (const Value* two_col =
                    c_get(*contents, "twoColumnWatchNextResults"))
                if (const Value* results = c_get(*two_col, "results"))
                    if (const Value* inner =
                            c_get(*results, "results"))
                        if (const Value* list =
                                c_get(*inner, "contents");
                            list && list->is_array())
                            for (const auto& item : list->as_array())
                                if (const Value* renderer = c_get(
                                        item,
                                        "videoPrimaryInfoRenderer");
                                    renderer &&
                                    renderer->is_object()) {
                                    initial_data_video =
                                        renderer->deep_copy();
                                    break;
                                }

        Value video_details = c_field(player_response, "videoDetails");
        if (!video_details.is_object())
            video_details = Value::object({});
        Value microformats = Value::object({});
        if (const Value* micro = c_get(player_response, "microformat"))
            if (const Value* renderer =
                    c_get(*micro, "playerMicroformatRenderer");
                renderer && renderer->is_object())
                microformats = renderer->deep_copy();
        Value config_args = c_field(player_config, "args");
        if (!config_args.is_object())
            config_args = Value::object({});

        auto video_title = c_first_truthy({
            c_str_field(video_details, "title"),
            c_yt_get_text(microformats, "title"),
            c_yt_get_text(initial_data_video, "title"),
            c_str_field(config_args, "title"),
            c_extract_webpage_title(ctx, webpage),
            search_meta({"og:title", "twitter:title", "title"}),
        });

        auto id_from_url = [&](const std::optional<std::string>& url,
                               const char* type)
            -> std::optional<std::string> {
            if (!url) return std::nullopt;
            return c_rx(ctx,
                        {std::string("(?:") + type +
                         R"RE()/([^/#&?]+))RE"},
                        *url, std::string(type) + " id");
        };

        const std::string channel_href =
            R"RE(href="[^"]*(?P<url>https?://www\.youtube\.com/(?:user|channel)/[^"]+)")RE";
        std::optional<std::string> uploader_or_channel_url;
        {
            auto hit = search_regex_group(
                {R"RE(<(?:link\s*itemprop="url"|a\s*id="watch-username").*?\b)RE" +
                     channel_href + ">",
                 R"RE(<div\s*id="(?:watch-channel-stats|watch-headline-user-info)"[^>]*>\s*<a[^>]*\b)RE" +
                     channel_href},
                webpage, "uploader or channel url", "url",
                c_opts(ctx, false));
            if (hit && hit->is_string())
                uploader_or_channel_url = hit->as_string();
        }

        std::optional<std::string> owner_profile_url;
        if (auto raw = c_str_field(microformats, "ownerProfileUrl"))
            owner_profile_url = url_or_none(*raw);

        // Uploader refers to the /user/ id ONLY.
        auto uploader_id = c_first_truthy({
            id_from_url(owner_profile_url, "user"),
            id_from_url(uploader_or_channel_url, "user"),
            c_str_field(ytcfg, "VIDEO_USERNAME"),
        });
        std::optional<std::string> uploader_url;
        if (uploader_id)
            uploader_url =
                "https://www.youtube.com/user/" + *uploader_id;

        // XXX: do we want to differentiate uploader and channel?
        auto uploader = c_first_truthy({
            c_rx(ctx,
                 {R"RE(<a\s*id="watch-username"[^>]*>\s*<strong>([^<]+)</strong>)RE",
                  R"RE(var\s*watchUsername\s*=\s*'(.+?)';)RE",
                  R"RE(<div\s*\bid="watch-channel-stats"[^>]*>\s*<a[^>]*>\s*(.+?)\s*</a)RE",
                  R"RE(<a\s*id="watch-userbanner"[^>]*title="\s*(.+?)\s*")RE"},
                 webpage, "uploader"),
            c_html_rx(
                ctx,
                {R"RE((?s)<div\s*class="yt-user-info".*?<a[^>]*[^>]*>\s*(.*?)\s*</a)RE",
                 R"RE((?s)<a[^>]*yt-user-name[^>]*>\s*(.*?)\s*</a)RE"},
                get_element_by_id("watch7-user-header", webpage),
                "uploader"),
            c_html_rx(
                ctx,
                {R"RE(<button\s*href="/user/[^>]*>\s*<span[^>]*>\s*(.+?)\s*<)RE"},
                get_element_by_id("watch-headline-user-info", webpage),
                "uploader"),
            c_str_field(config_args, "creator"),
            c_str_field(video_details, "author"),
        });

        // data-channel-external-id quote backreference rewritten
        // as a double/single-quote alternation (PyRegex has no
        // backreferences); first non-null group wins.
        Value channel_raw = c_or(
            c_or(c_field(video_details, "channelId"),
                 c_field(microformats, "externalChannelId")),
            Value());
        if (!channel_raw.truthy()) {
            if (auto meta = search_meta({"channelId"}))
                channel_raw = Value(*meta);
        }
        if (!channel_raw.truthy()) {
            if (auto hit = c_rx(
                    ctx,
                    {R"RE(data-channel-external-id=(?:"((?:[^"])+)"|'((?:[^'])+)'))RE"},
                    webpage, "channel id"))
                channel_raw = Value(*hit);
        }
        if (!channel_raw.truthy()) {
            if (auto hit = id_from_url(owner_profile_url, "channel"))
                channel_raw = Value(*hit);
        }
        if (!channel_raw.truthy()) {
            if (auto hit =
                    id_from_url(uploader_or_channel_url, "channel"))
                channel_raw = Value(*hit);
        }
        if (!channel_raw.truthy())
            channel_raw = c_field(config_args, "ucid");
        auto channel_id = str_or_none(channel_raw);
        if (channel_id && channel_id->empty()) channel_id.reset();
        std::optional<std::string> channel_url;
        if (channel_id)
            channel_url =
                "https://www.youtube.com/channel/" + *channel_id;

        Value duration_raw = c_or(
            c_or(c_field(video_details, "lengthSeconds"),
                 c_field(microformats, "lengthSeconds")),
            c_or(c_field(config_args, "length_seconds"),
                 c_field(config_args, "l")));
        std::optional<long long> duration;
        if (duration_raw.truthy()) {
            duration = int_or_none(duration_raw);
        } else if (auto meta = search_meta({"duration"})) {
            if (auto parsed = parse_duration(*meta))
                duration = int_or_none(Value(*parsed));
        }

        std::optional<std::string> eow_description;
        if (auto element =
                get_element_by_id("eow-description", webpage))
            eow_description = clean_html(element);
        auto description = c_first_truthy({
            c_str_field(video_details, "shortDescription"),
            c_yt_get_text(microformats, "description"),
            eow_description,
            search_meta({"description", "og:description",
                         "twitter:description"}),
        });

        // dict_get(microformats, ('uploadDate', 'publishDate'))
        // skips false values, then meta, then page regexes.
        auto upload_date_raw = c_first_truthy({
            c_str_field(microformats, "uploadDate"),
            c_str_field(microformats, "publishDate"),
            search_meta({"uploadDate", "datePublished"}),
            c_rx(ctx,
                 {R"RE((?s)id="eow-date.*?>\s*(.*?)\s*</span>)RE",
                  R"RE((?:id="watch-uploader-info".*?>.*?|["']simpleText["']\s*:\s*["'])(?:Published|Uploaded|Streamed live|Started) on (.+?)[<"'])RE",
                  R"RE(class\s*=\s*"(?:watch-video-date|watch-video-added post-date)"[^>]*>\s*([^<]+?)\s*<)RE"},
                 webpage, "upload date"),
        });
        std::optional<std::string> upload_date;
        if (upload_date_raw)
            upload_date = unified_strdate(*upload_date_raw);

        Value out = Value::object({});
        c_set_str(out, "title", video_title);
        c_set_str(out, "description", description);
        c_set_str(out, "upload_date", upload_date);
        c_set_str(out, "uploader", uploader);
        c_set_str(out, "channel_id", channel_id);
        c_set_str(out, "channel_url", channel_url);
        c_set_int(out, "duration", duration);
        c_set_str(out, "uploader_url", uploader_url);
        c_set_str(out, "uploader_id", uploader_id);
        return out;
    }
};

// ===== cbs.py (CBSBaseIE + CBSIE + ParamountPressExpressIE) =====
// Deviations from Python (also noted inline):
//  - CBSBaseIE subclasses ThePlatformFeedIE upstream but only
//    uses ThePlatformBaseIE helpers; those are reimplemented
//    locally (see the duplication note in the file header).
//    CBSBase is a plain struct (not registered), following the
//    batch1/batch2/batch3 base-struct precedent.
//  - CBS _parse_smil_subtitles override IS ported and wins over
//    the shared SMIL parser's textstream subtitles, exactly as
//    Python's virtual dispatch does: the shared parser's
//    subtitles are discarded and replaced with the <param>
//    caption URLs. (Namespace-agnostic local-name matching,
//    group36 precedent: upstream restricts to the SMIL default
//    namespace, real theplatform SMIL is namespaced, canned
//    plain SMIL is not; both are accepted here.)
//  - Geo verification headers are not sent and the hdnea2
//    cookie rewrite of m3u8 format URLs is not ported (no
//    cookie/geo support in the injected fetcher; group23/group36
//    precedent). GeoLocationBlocked still raises
//    GeoRestrictedError with the SMIL ref abstract as message.
//  - _EMBED_REGEX: neither CBSIE nor ParamountPressExpressIE
//    defines one upstream (ThePlatformIE's is group24's).
//  - Null-valued keys Python would emit are dropped (metadata
//    title/episode/description/thumbnail/duration/timestamp/
//    uploader/creators/categories/tags/age_limit/season_number/
//    episode_number/series/location/media_type, caption ext,
//    CBS extra title/series/season_number/episode_number/
//    duration/thumbnail). Always-present upstream keys stay:
//    id, formats, subtitles (metadata parse always sets
//    subtitles, CBS always overwrites it with the merged SMIL
//    subtitles).
//  - Python KeyError/AttributeError paths become ExtractorError
//    instead of crashing: videoPlayerService XML without any
//    <item> (upstream xpath_text(None, ...) crashes), malformed
//    XML, SMIL error <ref> without abstract/src attributes.
//  - No pagination upstream; asset types are eager as upstream.

// ---- theplatform.py bits (reimplemented; group23/group36 copies
// are file-local, see header) ----

// Python re.split(r'[;,]\s?', x) with empty parts filtered by
// the caller (tags traverse filter).
std::vector<std::string> c_split_keywords(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == ';' || s[i] == ',') {
            std::string part = s.substr(start, i - start);
            if (!part.empty()) out.push_back(part);
            start = i + 1;
            if (start < s.size() && s[start] == ' ') ++start;
        }
    }
    return out;
}

// Python ThePlatformBaseIE._parse_theplatform_metadata.
Value c_parse_theplatform_metadata(const Value& tp) {
    Value info = Value::object({});
    if (!tp.is_object()) {
        info.set("subtitles", Value::object({}));
        return info;
    }
    auto set_str = [&](const std::string& key,
                       const std::string& field) {
        if (auto v = c_str_field(tp, field))
            info.set(key, Value(*v));
    };
    set_str("title", "title");
    set_str("episode", "title");
    set_str("description", "description");
    if (auto t = c_str_field(tp, "defaultThumbnailUrl"))
        c_set_str(info, "thumbnail", url_or_none(*t));
    c_set_num(info, "duration",
              float_or_none(c_field(tp, "duration"), 1000));
    c_set_num(info, "timestamp",
              float_or_none(c_field(tp, "pubDate"), 1000));
    set_str("uploader", "billingCode");
    if (auto a = c_str_field(tp, "author"); a && !a->empty())
        info.set("creators", Value::array({Value(*a)}));
    if (const Value* cats = c_get(tp, "categories");
        cats && cats->is_array()) {
        Value out = Value::array({});
        for (const auto& c : cats->as_array()) {
            if (!c.is_object()) continue;
            auto label = c_str_field(c, "label");
            // Upstream: label in ['category', None].
            if (label && *label != "category") continue;
            if (auto n = c_str_field(c, "name"); n && !n->empty())
                out.as_array().push_back(Value(*n));
        }
        if (!out.as_array().empty()) info.set("categories", out);
    }
    if (auto kw = c_str_field(tp, "keywords"); kw && !kw->empty()) {
        Value tags = Value::array({});
        for (auto& p : c_split_keywords(*kw))
            tags.as_array().push_back(Value(p));
        if (!tags.as_array().empty()) info.set("tags", tags);
    }
    if (const Value* ratings = c_get(tp, "ratings");
        ratings && ratings->is_array()) {
        for (const auto& r : ratings->as_array()) {
            if (!r.is_object()) continue;
            const Value* rating = c_get(r, "rating");
            if (!rating) continue;
            if (auto al = parse_age_limit(*rating)) {
                info.set("age_limit",
                         Value(static_cast<double>(*al)));
                break;
            }
        }
    }
    // site_specific_filter: truthy values whose key ends with
    // '$<field>' (first match in object order, as upstream
    // traverse).
    auto site_field =
        [&](const std::vector<std::string>& fields) -> const Value* {
        for (const auto& kv : tp.as_object()) {
            if (!kv.second.truthy()) continue;
            for (const auto& f : fields) {
                if (kv.first.size() > f.size() + 1 &&
                    kv.first.compare(kv.first.size() - f.size() - 1,
                                     f.size() + 1, "$" + f) == 0)
                    return &kv.second;
            }
        }
        return nullptr;
    };
    if (const Value* v = site_field({"seasonNumber"}))
        c_set_int(info, "season_number", int_or_none(*v));
    if (const Value* v = site_field({"episodeNumber", "airOrder"}))
        c_set_int(info, "episode_number", int_or_none(*v));
    if (const Value* v =
            site_field({"show", "seriesTitle", "seriesShortTitle"})) {
        // Upstream (None, ...): the value itself, or list
        // elements; first string (any).
        if (v->is_string())
            info.set("series", Value(v->as_string()));
        else if (v->is_array())
            for (const auto& e : v->as_array())
                if (e.is_string()) {
                    info.set("series", Value(e.as_string()));
                    break;
                }
    }
    if (const Value* v = site_field({"region"});
        v && v->is_string())
        info.set("location", Value(v->as_string()));
    if (const Value* v = site_field({"programmingType", "type"});
        v && v->is_string())
        info.set("media_type", Value(v->as_string()));
    if (const Value* chapters = c_get(tp, "chapters");
        chapters && chapters->is_array()) {
        Value out = Value::array({});
        for (const auto& c : chapters->as_array()) {
            if (!c.is_object()) continue;
            Value e = Value::object({});
            c_set_num(e, "start_time",
                      float_or_none(c_field(c, "startTime"), 1000));
            c_set_num(e, "end_time",
                      float_or_none(c_field(c, "endTime"), 1000));
            out.as_array().push_back(e);
        }
        // Ignore pointless single chapters from short videos
        // that span the entire video's duration.
        bool keep = out.as_array().size() > 1;
        if (!keep && !out.as_array().empty()) {
            const Value* en = c_get(out.as_array()[0], "end_time");
            keep = en && en->truthy();
        }
        if (keep) info.set("chapters", out);
    }
    Value subs = Value::object({});
    if (const Value* caps = c_get(tp, "captions");
        caps && caps->is_array()) {
        for (const auto& cap : caps->as_array()) {
            if (!cap.is_object()) continue;
            auto src = c_str_field(cap, "src");
            if (!src || !url_or_none(*src)) continue;
            std::string lang = c_str_field(cap, "lang").value_or("en");
            if (lang.empty()) lang = "en";
            Value* arr = subs.find(lang);
            if (!arr) {
                subs.set(lang, Value::array({}));
                arr = subs.find(lang);
            }
            Value e = Value::object({{"url", Value(*src)}});
            // Upstream emits ext=None when unknown; dropped here.
            c_set_str(e, "ext",
                      mimetype2ext(c_str_field(cap, "type")));
            arr->as_array().push_back(e);
        }
    }
    info.set("subtitles", subs);
    return info;
}

// Recursive SMIL element search by local name (namespace-
// agnostic; see header).
void c_smil_collect(const XmlNode& node, const std::string& local,
                    std::vector<const XmlNode*>& out) {
    for (const auto& c : node.children) {
        if (c.local == local) out.push_back(&c);
        c_smil_collect(c, local, out);
    }
}
std::vector<const XmlNode*> c_smil_find_all(const XmlNode& root,
                                            const std::string& local) {
    std::vector<const XmlNode*> out;
    if (root.local == local) out.push_back(&root);
    c_smil_collect(root, local, out);
    return out;
}

// CBSBaseIE._parse_smil_subtitles (the override; see header).
Value c_cbs_parse_smil_subtitles(const XmlNode& smil) {
    Value subtitles = Value::object({});
    auto params = c_smil_find_all(smil, "param");
    for (const auto& [name, ext] :
         {std::pair<const char*, const char*>{"sMPTE-TTCCURL", "tt"},
          {"ClosedCaptionURL", "ttml"},
          {"webVTTCaptionURL", "vtt"}}) {
        for (const XmlNode* param : params) {
            auto param_name = param->attr("name");
            if (!param_name || *param_name != name) continue;
            auto cc_url = param->attr("value");
            if (cc_url && !cc_url->empty()) {
                Value* arr = subtitles.find("en");
                if (!arr) {
                    subtitles.set("en", Value::array({}));
                    arr = subtitles.find("en");
                }
                arr->as_array().push_back(Value::object({
                    {"ext", Value(ext)},
                    {"url", Value(*cc_url)},
                }));
            }
            break;  // find_xpath_attr: first match only
        }
    }
    return subtitles;
}

// Python ThePlatformBaseIE._extract_theplatform_smil, with CBS's
// subtitle override applied. Geo headers / hdnea2 cookie rewrite
// not ported (see header).
std::pair<std::vector<Value>, Value> c_theplatform_smil(
    ExtractContext& ctx, const std::string& smil_url,
    const std::string& video_id) {
    std::string url = update_url_query(
        smil_url, {{"format", {"SMIL"}}});
    auto doc = download_xml_doc(ctx.fetch, url, video_id, true,
                                false, ctx.shared_manifest_budget(), ctx.warn);
    if (!doc)
        throw ExtractorError("Unable to download SMIL data", false,
                             "", video_id);
    const XmlNode& meta = doc->first;
    // Error <ref src=...>: exception <param> decides.
    for (const XmlNode* ref : c_smil_find_all(meta, "ref")) {
        if (!ref->attr("src")) continue;
        std::optional<std::string> exception;
        for (const XmlNode* param : c_smil_find_all(*ref, "param")) {
            auto name = param->attr("name");
            if (name && *name == "exception") {
                exception = param->attr("value");
                break;
            }
        }
        if (exception) {
            std::string abstract =
                ref->attr("abstract").value_or("");
            if (*exception == "GeoLocationBlocked")
                throw GeoRestrictedError(abstract, {});
            auto src = ref->attr("src");
            if (src && c_startswith(
                           *src, "http://link.theplatform.com/s/"
                                 "errorFiles/Unavailable."))
                throw ExtractorError(abstract, true, "", video_id);
        }
        break;  // find_xpath_attr: first ref with src only
    }
    ManifestDeps deps = ctx.manifest_deps();
    ManifestOpts opts;
    // the parameters are from syfy.com, other sites may use
    // others, they also work for nbc.com (theplatform.py).
    opts.f4m_params = {{"g", "UXWGVKRWHFSP"}, {"hdcore", "3.0.3"}};
    auto [formats, shared_subtitles] =
        parse_smil_formats_and_subtitles(meta, smil_url, video_id,
                                         deps, opts);
    (void)shared_subtitles;  // CBS override replaces these
    return {formats, c_cbs_parse_smil_subtitles(meta)};
}

// Python ThePlatformBaseIE._extract_theplatform_metadata.
Value c_extract_theplatform_metadata(ExtractContext& ctx,
                                     const std::string& tp_path,
                                     const std::string& video_id) {
    auto data = download_json(
        ctx.fetch, "https://link.theplatform.com/s/" + tp_path,
        video_id, std::nullopt, true, std::nullopt, {},
        {{"format", "preview"}});
    return c_parse_theplatform_metadata(
        data ? *data : Value::object({}));
}

// CBSBaseIE (plain struct, not registered).
struct CBSBase {
    // CBSBaseIE._extract_common_video_info. asset_types keeps
    // Python dict insertion order.
    static Value extract_common_video_info(
        ExtractContext& ctx, const std::string& content_id,
        std::vector<std::pair<std::string,
                              std::map<std::string, std::string>>>
            asset_types,
        long long mpx_acc, Value extra_info) {
        std::string tp_path = "dJ5BDC/media/guid/" +
                              std::to_string(mpx_acc) + "/" +
                              content_id;
        std::string tp_release_url =
            "https://link.theplatform.com/s/" + tp_path;
        Value info =
            c_extract_theplatform_metadata(ctx, tp_path, content_id);

        std::vector<Value> formats;
        Value subtitles = Value::object({});
        // exception_ptr, not ExtractorError: upstream rethrows
        // the original error object, preserving e.g.
        // GeoRestrictedError's type.
        std::exception_ptr last_e;
        std::string last_e_msg;
        for (auto& [asset_type, query] : asset_types) {
            std::pair<std::vector<Value>, Value> result;
            auto try_smil = [&]() {
                std::map<std::string, std::vector<std::string>> q;
                for (const auto& kv : query) q[kv.first] = {kv.second};
                return c_theplatform_smil(
                    ctx, update_url_query(tp_release_url, q),
                    content_id);
            };
            try {
                result = try_smil();
            } catch (const ExtractorError& e) {
                last_e = std::current_exception();
                last_e_msg = e.what();
                if (asset_type != "fallback") continue;
                query["formats"] = "";  // blank query to check if
                                        // expired
                try {
                    result = try_smil();
                } catch (const ExtractorError& e2) {
                    last_e = std::current_exception();
                    last_e_msg = e2.what();
                    continue;
                }
            }
            formats.insert(formats.end(), result.first.begin(),
                           result.first.end());
            subtitles = merge_subtitles({subtitles, result.second});
        }
        if (last_e && formats.empty()) {
            // raise_no_formats(last_e, True, content_id)
            if (c_param_truthy(ctx, "ignore_no_formats_error") ||
                c_param_truthy(ctx, "wait_for_video"))
                c_warn(ctx, last_e_msg);
            else
                std::rethrow_exception(last_e);
        }

        Value formats_value = Value::array({});
        for (auto& f : formats)
            formats_value.as_array().push_back(std::move(f));
        extra_info.set("id", Value(content_id));
        extra_info.set("formats", formats_value);
        extra_info.set("subtitles", subtitles);
        // info.update({k: v for k, v in extra_info.items()
        //              if v is not None})
        for (const auto& kv : extra_info.as_object())
            if (!kv.second.is_null())
                info.set(kv.first, kv.second.deep_copy());
        return info;
    }
};

const char* kCCbsValidUrl =
    R"RE((?:cbs:|https?://(?:www\.)?(?:cbs\.com/(?:shows|movies)/(?:video|[^/]+/video|[^/]+)/|colbertlateshow\.com/(?:video|podcasts)/))(?P<id>[\w-]+))RE";

class CBSIE : public InfoExtractor, public CBSBase {
public:
    std::string ie_key() const override { return "CBS"; }
    std::string valid_url() const override { return kCCbsValidUrl; }
    bool working() const override { return false; }  // _WORKING
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return extract_video_info(ctx,
                                  match_id(url).value_or(""));
    }

private:
    // CBSIE._extract_video_info (site='cbs', mpx_acc=2198311517
    // defaults; no other caller upstream).
    static Value extract_video_info(ExtractContext& ctx,
                                    const std::string& content_id) {
        auto items_xml = download_xml(
            ctx.fetch,
            "https://can.cbs.com/thunder/player/"
            "videoPlayerService.php",
            content_id, std::nullopt, true, std::nullopt, {},
            {{"partner", "cbs"}, {"contentId", content_id}},
            ctx.shared_manifest_budget(), ctx.warn);
        if (!items_xml)
            throw ExtractorError("Unable to download XML", false, "",
                                 content_id);
        auto doc = parse_xml(*items_xml);
        if (!doc)
            throw ExtractorError("Unable to parse XML", false, "",
                                 content_id);
        auto items = c_smil_find_all(*doc, "item");
        if (items.empty())
            // Upstream crashes on xpath_text(None, ...).
            throw ExtractorError("Unable to extract video data",
                                 false, "", content_id);
        const XmlNode* video_data = items[0];
        auto xpath = [](const XmlNode* node, const char* tag) {
            return node->xpath_text({tag});
        };
        auto title = xpath(video_data, "videoTitle");
        if (!title || title->empty())
            title = xpath(video_data, "videotitle");

        std::vector<std::pair<std::string,
                              std::map<std::string, std::string>>>
            asset_types;
        auto has_asset_type = [&](const std::string& name) {
            for (const auto& kv : asset_types)
                if (kv.first == name) return true;
            return false;
        };
        bool has_drm = false;
        for (const XmlNode* item : items) {
            auto asset_type = xpath(item, "assetType");
            std::map<std::string, std::string> query = {
                {"mbr", "true"},
                {"assetTypes", asset_type.value_or("")},
            };
            std::string type = asset_type.value_or("");
            if (type.empty()) {
                // fallback for content_ids that
                // videoPlayerService doesn't return anything for
                type = "fallback";
                query["formats"] =
                    "M3U+none,MPEG4,M3U+appleHlsEncryption,MP3";
                query.erase("assetTypes");
            }
            if (has_asset_type(type)) {
                continue;
            } else if (c_contains(type, "HLS_FPS") ||
                       c_contains(type, "DASH_CENC") ||
                       c_contains(type, "OnceURL")) {
                if (c_contains(type, "DASH_CENC")) has_drm = true;
                continue;
            }
            if (c_startswith(type, "HLS") ||
                c_contains(type, "StreamPack")) {
                query["formats"] = "MPEG4,M3U";
            } else if (type == "RTMP" || type == "WIFI" ||
                       type == "3G") {
                query["formats"] = "MPEG4,FLV";
            }
            asset_types.emplace_back(type, query);
        }

        if (asset_types.empty() && has_drm) {
            // report_drm: raise_no_formats('This video is DRM
            // protected', expected=True); softened by
            // ignore_no_formats_error/wait_for_video, in which
            // case extraction continues with no asset types.
            c_raise_no_formats(ctx, "This video is DRM protected",
                               content_id);
        }

        Value extra = Value::object({});
        c_set_str(extra, "title", title);
        c_set_str(extra, "series", xpath(video_data, "seriesTitle"));
        auto int_field = [&](const char* tag, double scale = 1) {
            auto v = xpath(video_data, tag);
            return v ? int_or_none(Value(*v), scale) : std::nullopt;
        };
        c_set_int(extra, "season_number", int_field("seasonNumber"));
        c_set_int(extra, "episode_number",
                  int_field("episodeNumber"));
        c_set_int(extra, "duration", int_field("videoLength", 1000));
        if (auto thumb = xpath(video_data, "previewImageURL"))
            c_set_str(extra, "thumbnail", url_or_none(*thumb));
        return extract_common_video_info(ctx, content_id, asset_types,
                                         2198311517LL, extra);
    }
};

const char* kCParamountPressExpressValidUrl =
    R"RE(https?://(?:www\.)?paramountpressexpress\.com(?:/[\w-]+)+/(?P<yt>yt-)?video/?\?watch=(?P<id>[\w-]+))RE";

class ParamountPressExpressIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "ParamountPressExpress";
    }
    std::string valid_url() const override {
        return kCParamountPressExpressValidUrl;
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        (void)groups;
        std::string display_id =
            named.count("id") ? named["id"] : "";
        bool is_youtube = named.count("yt") && !named["yt"].empty();
        if (is_youtube)
            return url_result(display_id, std::string("Youtube"));

        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", display_id);
        std::string video_id = c_rx_fatal(
            ctx, {R"RE(\bvideo_id\s*=\s*["'](\d+)["']\s*,)RE"},
            *webpage, "Brightcove ID");
        std::string token = c_rx_fatal(
            ctx, {R"RE(\btoken\s*=\s*["']([\w.-]+)["'])RE"}, *webpage,
            "token");

        Value player = extract_attributes(
            get_element_html_by_id("vcbrightcoveplayer", *webpage)
                .value_or(""));
        auto attr_or = [&](const char* name, const char* fallback) {
            auto v = c_str_field(player, name);
            return (v && !v->empty()) ? *v : std::string(fallback);
        };
        // Default account/player ids are upstream's own public
        // fallbacks, not credentials (see header).
        std::string account_id =
            attr_or("data-account", "6055873637001");
        std::string player_id = attr_or("data-player", "OtLKgXlO9F");
        std::string embed = attr_or("data-embed", "default");

        return url_result(
            smuggle_url("https://players.brightcove.net/" +
                            account_id + "/" + player_id + "_" +
                            embed + "/index.html?videoId=" + video_id,
                        Value::object({{"token", Value(token)}})),
            std::string("BrightcoveNew"));
    }
};

}  // namespace

void register_batch4_c_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Upstream file order within each site, sites in task order.
    // No overlap inside this part (see header); keep this
    // relative order when merging with batch4 parts A/B.
    out.push_back(std::make_shared<ArchiveOrgIE>());
    out.push_back(std::make_shared<YoutubeWebArchiveIE>());
    out.push_back(std::make_shared<CBSIE>());
    out.push_back(std::make_shared<ParamountPressExpressIE>());
}

}  // namespace ytdlp

namespace ytdlp {

void register_redgifs_rtvcplay_safari_weibo_wistia_abematv_archiveorg_cbs_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    register_batch4_a_extractors(out);
    register_batch4_b_extractors(out);
    register_batch4_c_extractors(out);
}

}  // namespace ytdlp
