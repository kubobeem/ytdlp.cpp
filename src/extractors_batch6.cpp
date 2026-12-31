// Site extractors, name-based batch 6: roosterteeth + spwn +
// teachable + teamcoco + wrestleuniverse + amp + anvato + aws +
// caracoltv + common + daum + go + goplay + naver + reddit +
// rtp + slideslive. Integration assigns the group number later.
// See extractor_base.hpp for conventions. Deviations noted at
// each extractor; no hardcoded secrets transcribed (placeholders
// where upstream has key material).
//
// 20 classes registered (not 22): caracoltv CaracolTvPlay is
// already ported in group19 (C++ CaracolTV, ie_key
// "CaracolTvPlay") and daum DaumListIE is a base class with no
// _VALID_URL (subclasses already in group20), so neither is
// re-registered here. AMP/AWS are upstream base classes with no
// _VALID_URL/_real_extract and are not in _extractors.py; they
// are registered with empty valid_url (never suitable) so
// explicit ie_key/hint dispatch can reach the ported feed/SigV4
// helpers -- see part B header.
//
// Registration order is load-bearing: Teachable before
// TeachableCourse, and UnsupportedURL (pattern '.*') MUST be
// last in the whole registry, after Generic and every other
// group (core has no enabled flag; position is the only
// safeguard -- see part C header). Do not sort by ie_key;
// manifest generation must preserve order.

// Site extractors, name-based batch6 (draft part A):
// roosterteeth.py (352 lines upstream) + wrestleuniverse.py
// (335) + spwn.py (307) + teachable.py (295) + teamcoco.py
// (281). See extractor_base.hpp and the batch5 draft
// (batch5_drafts/batch5_draft_a.cpp) for the conventions.
// Deviations from Python are noted inline and in the header
// blocks below. All network access goes through the injected
// fetcher; tests serve canned fixtures only, no real site is
// contacted.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the
// batch6 group file inside `namespace ytdlp { namespace { ... } }`
// and declaring register_batch6_a_extractors() in the group
// header. Helper names are a_-prefixed to avoid collisions with
// the other batch6 parts. No core/shared files were edited.
//
// Classes (10 registered; definitions in the assignment's site
// order, upstream file order within each site):
//   roosterteeth.py: RoosterTeeth, RoosterTeethSeries.
//     RoosterTeethBaseIE is a plain struct (not registered).
//   wrestleuniverse.py: WrestleUniverseVOD, WrestleUniversePPV
//     (upstream IE_NAME 'wrestleuniverse:vod' /
//     'wrestleuniverse:ppv'). WrestleUniverseBaseIE is a plain
//     struct (not registered).
//   spwn.py: SPWN, SPWNCrew. SPWNBaseIE inherits
//     WrestleUniverseBaseIE upstream; here SPWNBase is a plain
//     struct deriving from the WrestleUniverseBase plain struct,
//     sharing the token/API helpers.
//   teachable.py: Teachable (_WORKING=False upstream, on
//     TeachableIE itself, not the base), TeachableCourse.
//     TeachableBaseIE is a plain struct (not registered).
//   teamcoco.py: Teamcoco, ConanClassic (_WORKING=False
//     upstream, on ConanClassicIE itself). TeamcocoBaseIE
//     inherits TurnerBaseIE/AdobePassIE upstream; there is no
//     AdobePass base in the tree, so the Turner helpers
//     (_extract_ngtv_info, _add_akamai_spe_token) are
//     reimplemented file-locally and the MVPD auth is stubbed
//     (group36 NBC precedent).
// ie_key() is the class name without 'IE' everywhere, NOT
// IE_NAME (so WrestleUniverseVOD/WrestleUniversePPV, not
// 'wrestleuniverse:vod'/'wrestleuniverse:ppv'), as in
// batch1-5; url_result ie_key hints use the same convention
// ("RoosterTeeth", "Teachable", "Wistia", "BrightcoveNew").
//
// Registration order: Teachable MUST precede TeachableCourse
// (load-bearing). Upstream TeachableCourseIE.suitable() yields
// to TeachableIE; the C++ suitable() is non-virtual, so order
// emulates it: a lecture URL
// (.../courses/<slug>/lectures/<id>) also matches the course
// pattern (id=<slug>). The oracle proves flipping that pair
// changes dispatch, and that every other pair is disjoint
// (reversed order minus that pair dispatches identically).
// Do NOT sort the registry by ie_key (or any other key):
// first-match dispatch is the suitable() emulation, and
// sorting would silently break load-bearing pairs like this
// one in general. SPWNCrew's upstream _VALID_URL is a list of
// two patterns; the single C++ pattern is their alternation
// with the second branch's groups renamed id2/brand_slug2
// (duplicate named groups are not allowed); the two branches
// are host-disjoint, so branch order does not matter.
// Teachable's (?x) verbose patterns are flattened to their
// exact non-verbose equivalents (PyRegex has no verbose mode;
// batch3/4/5 precedent). No _VALID_URL here needs
// lookahead/lookbehind, so no pattern is widened.
// _EMBED_REGEX is not ported: none of the ten classes defines
// one upstream (TeachableIE._extract_embed_urls, used by
// Wistia's webpage scan, is likewise not ported; the Wistia
// embed scan Teachable itself needs is inlined file-locally).
//
// Secrets: no hardcoded secret/credential/token/API-key value
// is transcribed. PLACEHOLDER_* constants below, to be filled
// from upstream at integration time:
//   - RoosterTeeth OAuth client_id (login not ported, so the
//     placeholder is currently unused except as a marker).
//   - WrestleUniverse / SPWN Firebase login API keys
//     (_LOGIN_QUERY['key']) and the auth/refresh tokens and
//     RSA-encrypted token (login/token flow not ported; the
//     placeholder Bearer token is sent so canned fixtures can
//     exercise the rest, a real service will reject it).
//   - AdobePass software statement / MVPD auth token
//     (group36 precedent; ConanClassic passes None upstream).
// Public identifiers kept verbatim: RoosterTeeth's Brightcove
// account id default (in every public player URL), the
// WrestleUniverse Firebase gmpid header value (public web-app
// identifier), SPWN's Firestore project / crew API hostnames,
// Teachable's notable-sites table.
//
// Fetcher limits: the injected fetcher carries url / video_id /
// data / query / headers and returns body + final_url, but has
// no HTTP status, method, cookies or geo. Consequences, noted
// at each site: HTTP-status branches (RoosterTeeth 403 FIRST /
// Brightcove fallback, WrestleUniverse 400 encrypted-API
// fallback) trigger on any fetch failure instead; login /
// cookie / OAuth flows are not ported anywhere (RoosterTeeth
// password grant, WrestleUniverse/SPWN Firebase login + token
// refresh + RSA-OAEP encrypted API, Teachable form login,
// AdobePass MVPD); SPWN's CloudFront cookies are validated but
// cannot be set on the fetcher; ConanClassic's geo bypass is
// not ported. Null-valued keys Python would emit are dropped
// throughout (null-drop convention); always-present upstream
// keys (id, formats, entries, subtitles, thumbnails, ...)
// stay. Lazy pagination/playlists upstream (RoosterTeethSeries
// LazyList) are eager here with safety caps.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH6_A_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch6_draft_a.cpp batch6_draft_a_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch6_a
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include <algorithm>
#include <chrono>
#include <ctime>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {
namespace {

// ---- placeholders (fill from upstream at integration) ----
const char* kAPlaceholderRoosterTeethClientId =
    "PLACEHOLDER_ROOSTERTEETH_OAUTH_CLIENT_ID";
const char* kAPlaceholderWrestleUniverseLoginKey =
    "PLACEHOLDER_WRESTLEUNIVERSE_FIREBASE_API_KEY";
const char* kAPlaceholderSpwnLoginKey =
    "PLACEHOLDER_SPWN_FIREBASE_API_KEY";
const char* kAPlaceholderAuthToken = "PLACEHOLDER_AUTH_TOKEN";
const char* kAPlaceholderEncryptedToken =
    "PLACEHOLDER_RSA_ENCRYPTED_TOKEN";
const char* kAPlaceholderSoftwareStatement =
    "PLACEHOLDER_ADOBEPASS_SOFTWARE_STATEMENT";
const char* kAPlaceholderMvpdAuth = "PLACEHOLDER_ADOBEPASS_AUTH";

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
void a_set_num(Value& out, const char* key,
               const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
// Python dict.update({key: value}) + null-drop: a null/missing
// value overwrites (erases) any previous key.
void a_update_drop(Value& out, const char* key, const Value* v) {
    if (v && !v->is_null())
        out.set(key, v->deep_copy());
    else
        out.erase(key);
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
// traverse_obj(parent, 'k1', 'k2') / (('k1', 'k2'), ...): first
// non-null alternative.
const Value* a_alt(const Value& parent,
                   std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        const Value* v = a_get(parent, key);
        if (v && !v->is_null()) return v;
    }
    return nullptr;
}
std::optional<std::string> a_str_field(const Value& v,
                                       const std::string& key) {
    const Value* p = a_get(v, key);
    if (!p || !p->is_string()) return std::nullopt;
    return p->as_string();
}
// traverse_obj(parent, (key, {str})): string only.
std::optional<std::string> a_trav_str(const Value& parent,
                                      const char* key) {
    return a_str_field(parent, key);
}
// traverse_obj(parent, (key, {str}, filter)): non-empty string.
std::optional<std::string> a_trav_str_filter(const Value& parent,
                                             const char* key) {
    auto s = a_str_field(parent, key);
    if (s && !s->empty()) return s;
    return std::nullopt;
}
// traverse_obj(parent, (key, {url_or_none})).
std::optional<std::string> a_trav_url(const Value& parent,
                                      const char* key) {
    auto s = a_str_field(parent, key);
    if (!s) return std::nullopt;
    return url_or_none(*s);
}
// Python int_or_none(d.get(key)).
std::optional<long long> a_int_field(const Value& parent,
                                     const char* key) {
    const Value* v = a_get(parent, key);
    if (!v) return std::nullopt;
    return int_or_none(*v);
}
// traverse_obj(parent, (key, {int})): integral numbers only
// (Python isinstance(v, int), bool excluded).
std::optional<long long> a_trav_int(const Value& parent,
                                    const char* key) {
    const Value* v = a_get(parent, key);
    if (!v || !v->is_number()) return std::nullopt;
    double d = v->as_number();
    if (d != static_cast<long long>(d)) return std::nullopt;
    return static_cast<long long>(d);
}
bool a_truthy(const Value* v) { return v && v->truthy(); }
bool a_bool_field(const Value& parent, const char* key) {
    const Value* v = a_get(parent, key);
    return v && v->is_bool() && v->as_bool();
}
// Python str(v) for f-string interpolation of a JSON scalar.
std::string a_py_str(const Value* v) {
    if (!v || v->is_null()) return "None";
    if (v->is_string()) return v->as_string();
    if (auto s = str_or_none(*v)) return *s;
    return "None";
}
bool a_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
bool a_startswith(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
std::string a_replace_all(std::string s, const std::string& from,
                          const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
std::string a_strip(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\n\r\f\v");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\n\r\f\v");
    return s.substr(b, e - b + 1);
}
void a_warn(ExtractContext& ctx, const std::string& msg) {
    if (ctx.warn) ctx.warn(msg);
}
// Python raise_login_required / raise_no_formats: expected
// ExtractorError with the upstream message (no login machinery
// exists in the injected-fetcher model).
[[noreturn]] void a_raise_expected(const std::string& msg,
                                   const std::string& video_id) {
    throw ExtractorError(msg, true, "", video_id);
}
SearchOpts a_opts(ExtractContext& ctx, bool fatal) {
    SearchOpts o;
    o.fatal = fatal;
    if (!fatal) o.default_value = Value();  // Python default=None
    o.warn = ctx.warn;
    return o;
}
// Python _search_regex(patterns, text, name, default=None).
std::optional<std::string> a_rx(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::optional<std::string>& text, const std::string& name) {
    auto hit = search_regex(patterns, text, name, a_opts(ctx, false));
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
std::string a_rx_fatal(ExtractContext& ctx,
                       const std::vector<std::string>& patterns,
                       const std::string& text,
                       const std::string& name) {
    auto hit = search_regex(patterns, text, name, a_opts(ctx, true));
    if (!hit || !hit->is_string())
        throw RegexNotFoundError("Unable to extract " + name);
    return hit->as_string();
}
// Python _html_search_regex(..., default=None): clean_html'd.
std::optional<std::string> a_html_rx(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::optional<std::string>& text, const std::string& name) {
    auto hit =
        html_search_regex(patterns, text, name, a_opts(ctx, false));
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
// POST JSON (Python _download_json(..., data=json.dumps(...))):
// ExtractContext::json carries no body, so use the free helper.
std::optional<Value> a_post_json(
    ExtractContext& ctx, const std::string& url,
    const std::optional<std::string>& video_id, const Value& body,
    const std::map<std::string, std::string>& headers = {},
    bool fatal = true) {
    return download_json(ctx.fetch, url, video_id, std::nullopt, fatal,
                         body.dump(), headers, {}, nullptr, ctx.warn);
}
// Python uuid.uuid4() text form (device id generation).
std::string a_uuid4() {
    std::random_device rd;
    std::mt19937_64 gen((static_cast<uint64_t>(rd()) << 32) ^ rd());
    static const char* h = "0123456789abcdef";
    std::string out;
    for (int i = 0; i < 36; ++i) {
        if (i == 8 || i == 13 || i == 18 || i == 23)
            out += '-';
        else if (i == 14)
            out += '4';
        else if (i == 19)
            out += h[8 + (gen() & 3)];
        else
            out += h[gen() & 15];
    }
    return out;
}
// parse_qs(url)[key][index] (index -1 = last), nullopt if absent.
std::optional<std::string> a_qs(const std::string& url,
                                const std::string& key, int index) {
    QueryParams qs = parse_qs(url);
    const std::vector<std::string>* vals = qs.get(key);
    if (!vals || vals->empty()) return std::nullopt;
    if (index < 0) return vals->back();
    if (static_cast<size_t>(index) >= vals->size())
        return std::nullopt;
    return (*vals)[index];
}

// ===== roosterteeth =====
// Deviations from Python (also noted inline):
//  - Login not ported: _perform_login (OAuth password grant,
//    client_id placeholder above) and the rt_access_token
//    cookie check are dropped; FIRST-only content fails at the
//    API request instead of raising the login-required message
//    (the fetcher has no HTTP status, so the 403/access=False
//    branch cannot be detected).
//  - Brightcove fallback: upstream catches the direct-m3u8 403
//    and merges BrightcoveNew's formats/subtitles into the
//    result. There is no cross-extractor invocation in
//    ExtractContext, so on any m3u8 failure for a brightcove
//    video this returns a url_transparent url_result hinting
//    "BrightcoveNew" (smuggled referrer, as upstream) with the
//    episode metadata attached as extra keys; the episode JSON
//    is fetched in that path too, just after the failure
//    instead of before the merge. Non-brightcove m3u8 failures
//    rethrow, as upstream.
//  - Null keys dropped: video-info fields, slug display_id
//    (the URL display_id then survives, where upstream's
//    **info would overwrite it with None). Always present:
//    id (may be dropped if both ids missing), formats,
//    subtitles, thumbnails.
//  - Python crashes become ExtractorError/skip: API payload
//    without data[0] dict, attributes.url missing/non-string,
//    included.images not a list / image entries not dicts
//    (skipped), series entries without canonical_links.self
//    (skipped, as upstream's traverse filter does), empty
//    series playlist (upstream entries[0] IndexError; title
//    falls back to the season suffix / null).
//  - RoosterTeethSeries is eager (upstream LazyList) with
//    1000-season / 10000-entry safety caps.
//  - _EMBED_REGEX: neither class defines one upstream.

struct RoosterTeethBase {
    static constexpr const char* kApiBase =
        "https://svod-be.roosterteeth.com";
    static constexpr const char* kApiBaseUrl =
        "https://svod-be.roosterteeth.com/api/v1";

    // Python: RoosterTeethBaseIE._extract_video_info.
    static Value extract_video_info(const Value& data) {
        Value::Array thumbnails;
        const Value* images = a_path(data, {"included", "images"});
        if (images && images->is_array()) {
            for (const Value& image : images->as_array()) {
                auto type = a_str_field(image, "type");
                if (type != std::optional<std::string>(
                                "episode_image") &&
                    type != std::optional<std::string>(
                                "bonus_feature_image"))
                    continue;
                const Value* attrs = a_get(image, "attributes");
                if (!attrs || !attrs->is_object()) continue;
                for (const auto& [name, url] : attrs->as_object()) {
                    if (!url.is_string() || !url_or_none(url.as_string()))
                        continue;
                    thumbnails.push_back(Value::object(
                        {{"id", Value(name)}, {"url", url.deep_copy()}}));
                }
            }
        }
        const Value* attrs_p = a_get(data, "attributes");
        Value attributes = attrs_p && attrs_p->is_object()
                               ? attrs_p->deep_copy()
                               : Value::object({});
        const Value* title = a_alt(attributes, {"title", "display_title"});
        const Value* sub_only_v = a_get(attributes, "is_sponsors_only");
        std::optional<bool> sub_only;
        if (sub_only_v) sub_only = bool_or_none(*sub_only_v);

        std::optional<std::string> episode_id;
        if (const Value* v = a_get(data, "uuid"))
            episode_id = str_or_none(*v);
        std::optional<std::string> video_id;
        if (const Value* v = a_get(data, "id"))
            video_id = str_or_none(*v);
        if (video_id && a_get(attributes, "parent_content_id")) {
            // parent_content_id is a bonus-only key; bonus ids
            // collide with regular ids upstream.
            video_id = *video_id + "-bonus";
        } else if (!video_id) {
            video_id = episode_id;
        }

        Value out = Value::object({});
        a_set_str(out, "id", video_id);
        a_set_value(out, "display_id", a_get(attributes, "slug"));
        a_set_value(out, "title", title);
        a_set_value(out, "description",
                    a_alt(attributes, {"description", "caption"}));
        a_set_value(out, "series",
                    a_alt(attributes,
                          {"show_title", "parent_content_title"}));
        a_set_ll(out, "season_number",
                 a_int_field(attributes, "season_number"));
        std::optional<std::string> season_id;
        if (const Value* v = a_get(attributes, "season_id"))
            season_id = str_or_none(*v);
        a_set_str(out, "season_id", season_id);
        a_set_value(out, "episode", title);
        a_set_ll(out, "episode_number",
                 a_int_field(attributes, "number"));
        a_set_str(out, "episode_id", episode_id);
        a_set_value(out, "channel_id", a_get(attributes, "channel_id"));
        a_set_ll(out, "duration", a_int_field(attributes, "length"));
        std::optional<long long> release_ts;
        if (auto s = a_str_field(attributes, "original_air_date"))
            release_ts = parse_iso8601(*s);
        a_set_ll(out, "release_timestamp", release_ts);
        out.set("thumbnails", Value(std::move(thumbnails)));
        // _availability(needs_premium=sub_only,
        // needs_subscription=sub_only, needs_auth=sub_only,
        // is_private=False, is_unlisted=False).
        a_set_str(out, "availability",
                  availability(false, sub_only, sub_only, sub_only,
                               false));
        a_set_value(out, "tags", a_get(attributes, "genres"));
        return out;
    }

    // data[0] of an API payload (upstream ['data'][0]).
    static Value data_first(const std::optional<Value>& resp,
                            const std::string& video_id) {
        const Value* data =
            resp ? a_get(*resp, "data") : nullptr;
        if (!data || !data->is_array() || data->as_array().empty() ||
            !data->as_array()[0].is_object())
            throw ExtractorError("Unable to extract data[0]", false, "",
                                 video_id);
        return data->as_array()[0].deep_copy();
    }
};

class RoosterTeethIE : public InfoExtractor, public RoosterTeethBase {
public:
    std::string ie_key() const override { return "RoosterTeeth"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:.+?\.)?roosterteeth\.com/(?:bonus-feature|episode|watch)/(?P<id>[^/?#&]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string display_id = match_id(url).value_or("");
        std::string api_episode_url =
            std::string(kApiBaseUrl) + "/watch/" + display_id;

        // Web client-type yields ad-free streams upstream.
        Value video_data = data_first(
            ctx.json(api_episode_url + "/videos", display_id, true,
                     std::nullopt, {}, {{"Client-Type", "web"}}),
            display_id);
        const Value* attrs = a_get(video_data, "attributes");
        auto m3u8_url =
            attrs ? a_str_field(*attrs, "url") : std::nullopt;
        if (!m3u8_url)
            throw ExtractorError("Unable to extract m3u8 URL", false,
                                 "", display_id);
        bool is_brightcove =
            attrs && a_str_field(*attrs, "encoding_pipeline") ==
                         std::optional<std::string>("brightcove");
        std::optional<std::string> bc_id;
        if (attrs) bc_id = a_str_field(*attrs, "uid");

        M3u8Opts opts;
        opts.ext = "mp4";
        opts.entry_protocol = "m3u8_native";
        opts.m3u8_id = "hls";
        std::vector<Value> formats;
        Value subtitles;
        try {
            auto fs = ctx.m3u8_formats_and_subtitles(*m3u8_url,
                                                     display_id, opts);
            formats = std::move(fs.first);
            subtitles = std::move(fs.second);
        } catch (const ExtractorError&) {
            if (!is_brightcove || !bc_id) throw;
            // See header: url_result hint instead of merging
            // BrightcoveNew formats (no status, so any m3u8
            // failure lands here, not only HTTP 403).
            a_warn(ctx,
                   "Direct m3u8 URL failed; retrying with "
                   "Brightcove extraction");
            std::string account_id =
                a_rx(ctx, {R"RE(/accounts/(\d+)/videos/)RE"}, *m3u8_url,
                     "account id")
                    .value_or(kBrightcoveAccountId);
            Value episode = data_first(
                ctx.json(api_episode_url, display_id), display_id);
            Value extra = extract_video_info(episode);
            if (!a_get(extra, "display_id"))
                extra.set("display_id", Value(display_id));
            std::string bc_url =
                smuggle_url("https://players.brightcove.net/" +
                                account_id +
                                "/default_default/index.html?videoId=" +
                                *bc_id,
                            Value::object({{"referrer", Value(url)}}));
            return url_result(bc_url, std::string("BrightcoveNew"),
                              std::nullopt, std::nullopt, true, extra);
        }

        Value episode = data_first(ctx.json(api_episode_url, display_id),
                                   display_id);
        Value out = Value::object({});
        out.set("display_id", Value(display_id));
        out.set("formats", Value(Value::Array(formats)));
        out.set("subtitles", subtitles.deep_copy());
        // **_extract_video_info(episode): its display_id (slug)
        // overwrites the URL one when present.
        Value info = extract_video_info(episode);
        for (const auto& [k, v] : info.as_object())
            out.set(k, v.deep_copy());
        return out;
    }

private:
    // _BRIGHTCOVE_ACCOUNT_ID upstream (public player account id).
    static constexpr const char* kBrightcoveAccountId = "6203312018001";
};

class RoosterTeethSeriesIE : public InfoExtractor,
                            public RoosterTeethBase {
public:
    std::string ie_key() const override {
        return "RoosterTeethSeries";
    }
    std::string valid_url() const override {
        return R"RE(https?://(?:.+?\.)?roosterteeth\.com/series/(?P<id>[^/?#&]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string series_id = match_id(url).value_or("");
        std::optional<long long> season_number;
        if (auto s = a_qs(url, "season", 0))
            season_number = int_or_none(Value(*s));
        std::optional<std::string> season_str;
        if (season_number) season_str = std::to_string(*season_number);
        std::string display_id =
            join_nonempty({series_id, season_str});

        Value::Array entries;
        auto yield_episodes = [&](const std::optional<Value>& data) {
            const Value* list =
                data ? a_get(*data, "data") : nullptr;
            if (!list || !list->is_array()) return;
            for (const Value& episode : list->as_array()) {
                const Value* self =
                    a_path(episode, {"canonical_links", "self"});
                if (!a_truthy(self) || !self->is_string()) continue;
                if (entries.size() >= 10000)
                    throw ExtractorError(
                        "Too many series entries (safety cap)", false,
                        "", display_id);
                auto entry_url = urljoin("https://www.roosterteeth.com",
                                         self->as_string());
                if (!entry_url) continue;
                entries.push_back(url_result(
                    *entry_url, std::string("RoosterTeeth"),
                    std::nullopt, std::nullopt, false,
                    extract_video_info(episode)));
            }
        };

        auto series_data = ctx.json(
            std::string(kApiBaseUrl) + "/shows/" + series_id +
                "/seasons",
            display_id, true, std::nullopt,
            {{"order", "asc"}, {"order_by", ""}});
        const Value* seasons =
            series_data ? a_get(*series_data, "data") : nullptr;
        int season_count = 0;
        if (seasons && seasons->is_array()) {
            for (const Value& season_data : seasons->as_array()) {
                const Value* episodes_link =
                    a_path(season_data, {"links", "episodes"});
                if (!a_truthy(episodes_link) ||
                    !episodes_link->is_string())
                    continue;
                if (++season_count > 1000)
                    throw ExtractorError(
                        "Too many seasons (safety cap)", false, "",
                        display_id);
                const Value* idx_v =
                    a_path(season_data, {"attributes", "number"});
                std::optional<long long> idx;
                if (idx_v) idx = int_or_none(*idx_v);
                if (season_number && idx != season_number) continue;
                auto episodes_url =
                    urljoin(kApiBase, episodes_link->as_string());
                if (!episodes_url) continue;
                yield_episodes(ctx.json(*episodes_url, display_id, true,
                                        std::nullopt,
                                        {{"per_page", "1000"}}));
            }
        }
        if (!season_number) {
            // Series-level bonus features (fatal=False upstream).
            yield_episodes(ctx.json(
                std::string(kApiBaseUrl) + "/shows/" + series_id +
                    "/bonus_features",
                display_id, false, std::nullopt,
                {{"order", "asc"},
                 {"order_by", ""},
                 {"per_page", "1000"}}));
        }

        std::optional<std::string> first_series;
        if (!entries.empty())
            first_series = a_str_field(entries[0], "series");
        std::string title =
            join_nonempty({first_series, season_str}, " - Season ");
        return playlist_result(
            Value(entries), display_id,
            title.empty() ? std::nullopt
                          : std::optional<std::string>(title));
    }
};

// ===== wrestleuniverse + spwn (shared base) =====
// Deviations from Python (also noted inline):
//  - Login/token flow not ported: Firebase sign-in, refresh
//    token, cookie token extraction, JWT expiry handling and
//    the RSA-2048/PKCS1-OAEP encrypted API (_call_encrypted_api
//    generates a keypair and decrypts the HLS AES key/iv) have
//    no counterpart in the injected-fetcher model. The base
//    sends PLACEHOLDER_AUTH_TOKEN as the Bearer token and
//    PLACEHOLDER_RSA_ENCRYPTED_TOKEN as the encrypted-API
//    token; a real service will reject both, so locked content
//    fails at that request while canned fixtures exercise the
//    rest. The HLS AES decrypt step is the identity here
//    (upstream RSA-decrypts base64), so hls_aes key/iv are the
//    raw API strings, NOT usable keys, until a real RSA port
//    lands. Login API keys are placeholders (see header).
//  - Device id: _configuration_arg('device_id') is honoured;
//    the cache load/store is not ported, so otherwise a fresh
//    uuid4 is generated per extraction (upstream persists it).
//  - WrestleUniverseVOD's encrypted-API fallback triggers on
//    any :watch failure (upstream: only HTTP 400; the fetcher
//    has no status).
//  - SPWN CloudFront cookies are validated (require, as
//    upstream) but cannot be set on the fetcher, so the m3u8
//    fetch goes out without them and a real CDN may 403.
//  - Null keys dropped; always present: id, formats (WU/SPWN
//    video), entries (SPWN playlist). Empty categories/tags
//    lists are kept when the source array is present, as
//    upstream's traverse_obj(..., all, filter) emits them.
//  - Python crashes become ExtractorError/skip: metadata /
//    content payloads that are not dicts (treated as {}),
//    chapters without integral start (skipped, upstream filter
//    would crash on missing 'start'), SPWN videoIds entries
//    that are not strings (skipped), crew content without
//    planContent dict ({}), upcoming-stream message formatted
//    in UTC (upstream: local timezone).
//  - _EMBED_REGEX: none of the four classes defines one.

struct WrestleUniverseBase {
    static constexpr const char* kApiHost = "api.wrestle-universe.com";

    // Python: _TOKEN property (stub; see header). SPWN overrides
    // the login hint upstream; the stub token is the same.
    static std::string token() { return kAPlaceholderAuthToken; }

    // Python: _real_initialize device id (no cache; see header).
    static std::string device_id(ExtractContext& ctx,
                                 const std::string& ie_key) {
        auto args = configuration_arg(ctx.params, "device_id", ie_key);
        if (!args.empty() && !args[0].empty()) return args[0];
        return a_uuid4();
    }

    // Python: WrestleUniverseBaseIE._call_api.
    static std::optional<Value> call_api(
        ExtractContext& ctx, const std::string& api_path,
        const std::string& video_id, const std::string& param = "",
        const std::optional<Value>& data = std::nullopt,
        const std::map<std::string, std::string>& query = {},
        bool auth = true, bool fatal = true) {
        std::map<std::string, std::string> headers{{"CA-CID", ""}};
        std::optional<std::string> body;
        if (data) {
            headers["Content-Type"] = "application/json;charset=utf-8";
            body = data->dump();
        }
        if (auth) headers["Authorization"] = "Bearer " + token();
        return download_json(
            ctx.fetch,
            "https://" + std::string(kApiHost) + "/v1/" + api_path +
                "/" + video_id + param,
            video_id, std::nullopt, fatal, body, headers, query,
            nullptr, ctx.warn);
    }

    // Python: _call_encrypted_api (RSA stub; see header).
    // Returns the API JSON; decrypt is the identity.
    static std::optional<Value> call_encrypted_api(
        ExtractContext& ctx, const std::string& api_path,
        const std::string& video_id, const std::string& device,
        const std::string& param, const Value& extra_data) {
        Value data = Value::object(
            {{"deviceId", Value(device)},
             {"token", Value(kAPlaceholderEncryptedToken)}});
        if (extra_data.is_object())
            for (const auto& [k, v] : extra_data.as_object())
                data.set(k, v.deep_copy());
        return call_api(ctx, api_path, video_id, param, data);
    }

    // Python: _download_metadata. props_key is the Next.js
    // pageProps fallback key ('videoEpisodeFallbackData' /
    // 'eventFallbackData').
    static Value download_metadata(ExtractContext& ctx,
                                   const std::string& api_path,
                                   const std::string& url,
                                   const std::string& video_id,
                                   const std::optional<std::string>& lang,
                                   const std::string& props_key) {
        auto metadata = call_api(ctx, api_path, video_id, "",
                                 std::nullopt,
                                 {{"al", lang.value_or("ja")}},
                                 /*auth=*/false, /*fatal=*/false);
        if (metadata && metadata->truthy() && metadata->is_object())
            return metadata->deep_copy();
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        Value nextjs = search_nextjs_data(*webpage, video_id, false,
                                          Value(), ctx.warn);
        const Value* props =
            a_path(nextjs, {"props", "pageProps", props_key.c_str()});
        if (props && props->is_object()) return props->deep_copy();
        return Value::object({});
    }

    // Python: _get_formats. hls_url is the already-traversed
    // manifest URL (nullopt when absent/invalid).
    static std::vector<Value> get_formats(
        ExtractContext& ctx, const Value& data,
        const std::optional<std::string>& hls_url,
        const std::string& video_id) {
        if (!hls_url) {
            if (!a_bool_field(data, "canWatch"))
                a_raise_expected(
                    "This account does not have access to the "
                    "requested content",
                    video_id);
            a_raise_expected("No supported formats found", video_id);
        }
        M3u8Opts opts;
        opts.ext = "mp4";
        opts.m3u8_id = "hls";
        opts.live = true;
        return ctx.m3u8_formats(*hls_url, video_id, opts);
    }

    // Python: _extract_hls_aes_info (decrypt = identity stub).
    static void extract_hls_aes_info(ExtractContext& ctx, Value& out,
                                     const Value& video_data) {
        auto key = a_path(video_data, {"hls", "key"});
        if (key && key->is_string() && !key->as_string().empty()) {
            Value aes = Value::object({{"key", key->deep_copy()}});
            a_set_value(aes, "iv", a_path(video_data, {"hls", "iv"}));
            out.set("hls_aes", aes);
            return;
        }
        const Value* enc = a_path(video_data, {"hls", "encryptType"});
        if (enc && enc->is_number() && enc->as_number() != 0)
            a_warn(ctx,
                   "HLS AES-128 key was not found in API response");
    }

    // Shared WU metadata fields (VOD/PPV traverse_obj dicts).
    static void set_common_metadata(Value& out, const Value& metadata,
                                    const char* timestamp_key) {
        a_set_str(out, "title", a_trav_str(metadata, "displayName"));
        a_set_str(out, "description",
                  a_trav_str(metadata, "description"));
        const Value* labels = a_get(metadata, "labels");
        if (labels && labels->is_object()) {
            a_set_str(out, "channel", a_trav_str(*labels, "group"));
            a_set_str(out, "location", a_trav_str(*labels, "venue"));
        }
        a_set_ll(out, "timestamp",
                 a_int_field(metadata, timestamp_key));
    }
};

class WrestleUniverseVODIE : public InfoExtractor,
                             public WrestleUniverseBase {
public:
    std::string ie_key() const override {
        return "WrestleUniverseVOD";
    }
    std::string valid_url() const override {
        // _VALID_URL_TMPL % 'videos' (IE_NAME wrestleuniverse:vod).
        return R"RE(https?://(?:www\.)?wrestle-universe\.com/(?:(?P<lang>\w{2})/)?videos/(?P<id>\w+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::optional<std::string> lang;
        if (auto it = groups.find("lang"); it != groups.end())
            lang = it->second;
        std::string video_id = groups["id"];
        Value metadata = download_metadata(
            ctx, "videoEpisodes", url, video_id, lang,
            "videoEpisodeFallbackData");
        std::string device = device_id(ctx, "wrestleuniverse");

        std::optional<Value> video_data;
        try {
            video_data = call_api(
                ctx, "videoEpisodes", video_id, ":watch",
                Value::object({{"deviceId", Value(device)}}));
        } catch (const ExtractorError&) {
            // Upstream: only on HTTP 400 (see header).
            video_data = call_encrypted_api(
                ctx, "videoEpisodes", video_id, device, ":watch",
                Value::object({{"method", Value(1)}}));
        }
        Value data = video_data && video_data->is_object()
                         ? video_data->deep_copy()
                         : Value::object({});
        std::optional<std::string> hls_url;
        if (const Value* p = a_path(data, {"protocolHls", "url"});
            p && p->is_string())
            hls_url = url_or_none(p->as_string());

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("formats",
                Value(Value::Array(
                    get_formats(ctx, data, hls_url, video_id))));
        extract_hls_aes_info(ctx, out, data);
        set_common_metadata(out, metadata, "watchStartTime");
        a_set_str(out, "thumbnail",
                  a_trav_url(metadata, "keyVisualUrl"));
        // cast: ('casts', ..., 'displayName', {str})
        if (const Value* casts = a_get(metadata, "casts");
            casts && casts->is_array()) {
            Value::Array cast;
            for (const Value& c : casts->as_array())
                if (auto name = a_trav_str(c, "displayName"))
                    cast.push_back(Value(*name));
            out.set("cast", Value(std::move(cast)));
        }
        a_set_ll(out, "duration", a_trav_int(metadata, "duration"));
        // chapters: filter start is int; title/start/end typed.
        if (const Value* chapters = a_get(metadata, "videoChapters");
            chapters && chapters->is_array()) {
            Value::Array out_chapters;
            for (const Value& ch : chapters->as_array()) {
                auto start = a_trav_int(ch, "start");
                if (!start) continue;
                Value chapter = Value::object({});
                a_set_str(chapter, "title",
                          a_trav_str(ch, "displayName"));
                chapter.set("start_time", Value(*start));
                a_set_ll(chapter, "end_time", a_trav_int(ch, "end"));
                out_chapters.push_back(chapter);
            }
            out.set("chapters", Value(std::move(out_chapters)));
        }
        return out;
    }
};

class WrestleUniversePPVIE : public InfoExtractor,
                             public WrestleUniverseBase {
public:
    std::string ie_key() const override {
        return "WrestleUniversePPV";
    }
    std::string valid_url() const override {
        // _VALID_URL_TMPL % 'lives' (IE_NAME wrestleuniverse:ppv).
        return R"RE(https?://(?:www\.)?wrestle-universe\.com/(?:(?P<lang>\w{2})/)?lives/(?P<id>\w+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::optional<std::string> lang;
        if (auto it = groups.find("lang"); it != groups.end())
            lang = it->second;
        std::string video_id = groups["id"];
        Value metadata = download_metadata(ctx, "events", url, video_id,
                                           lang, "eventFallbackData");
        std::string device = device_id(ctx, "wrestleuniverse");

        Value out = Value::object({});
        out.set("id", Value(video_id));
        set_common_metadata(out, metadata, "startTime");
        // thumbnails: (('keyVisualUrl', 'alterKeyVisualUrl',
        // 'heroKeyVisualUrl'), {'url': {url_or_none}})
        {
            Value::Array thumbs;
            for (const char* key : {"keyVisualUrl", "alterKeyVisualUrl",
                                    "heroKeyVisualUrl"})
                if (auto u = a_trav_url(metadata, key))
                    thumbs.push_back(
                        Value::object({{"url", Value(*u)}}));
            if (!thumbs.empty())
                out.set("thumbnails", Value(std::move(thumbs)));
        }
        auto ended = a_int_field(metadata, "endedTime");
        const Value* ts = a_get(out, "timestamp");
        if (ts && ts->is_number() && ended)
            out.set("duration",
                    Value(*ended -
                          static_cast<long long>(ts->as_number())));

        auto video_data = call_encrypted_api(
            ctx, "events", video_id, device, ":watchArchive",
            Value::object({{"method", Value(1)}}));
        Value data = video_data && video_data->is_object()
                         ? video_data->deep_copy()
                         : Value::object({});
        // ('hls', (('urls', ...), 'url'), {url_or_none}), first.
        std::optional<std::string> hls_url;
        if (const Value* urls = a_path(data, {"hls", "urls"});
            urls && urls->is_array()) {
            for (const Value& entry : urls->as_array()) {
                if (auto u = a_trav_url(entry, "url")) {
                    hls_url = u;
                    break;
                }
            }
        }
        std::vector<Value> formats =
            get_formats(ctx, data, hls_url, video_id);
        for (Value& f : formats) {
            // Bitrates are exaggerated in PPV playlists upstream.
            if (const Value* tbr = a_get(f, "tbr");
                tbr && tbr->is_number() && tbr->as_number() != 0)
                f.set("tbr",
                      Value(static_cast<long long>(tbr->as_number() /
                                                   2.5)));
            auto f_url = a_str_field(f, "url");
            if (!f_url) continue;
            std::string base = url_basename(*f_url);
            std::string format_id = base.substr(0, base.find('.'));
            f.set("format_id", Value(format_id));
            // Prefer variants sharing the master playlist
            // basename (avoid partial streams).
            if (auto manifest = a_str_field(f, "manifest_url")) {
                std::string mbase = url_basename(*manifest);
                std::string mstem = mbase.substr(0, mbase.find('.'));
                if (!a_startswith(format_id, mstem))
                    f.set("preference", Value(-10));
            }
        }
        out.set("formats", Value(Value::Array(formats)));
        extract_hls_aes_info(ctx, out, data);
        return out;
    }
};

// SPWNBaseIE(WrestleUniverseBaseIE) upstream: plain struct
// deriving from the WrestleUniverseBase plain struct.
struct SPWNBase : WrestleUniverseBase {
    static constexpr const char* kBaseUrl = "https://spwn.jp";

    // Python: SPWNBaseIE._call_api (Firestore document fields).
    static Value firestore_fields(ExtractContext& ctx,
                                  const std::string& path,
                                  const std::string& item_id) {
        auto data = ctx.json(
            "https://firestore.googleapis.com/v1/projects/"
            "spwn-balus/databases/(default)/documents/" +
                path,
            item_id, false);
        const Value* fields = data ? a_get(*data, "fields") : nullptr;
        if (fields && fields->is_object()) return fields->deep_copy();
        return Value::object({});
    }

    // Firestore stringValue -> clean_html, filter non-empty:
    // traverse_obj(d, (key, 'stringValue', {clean_html}, filter)).
    static std::optional<std::string> fs_clean(const Value& fields,
                                               const char* key) {
        const Value* v = a_path(fields, {key, "stringValue"});
        if (!v || !v->is_string()) return std::nullopt;
        auto cleaned = clean_html(v->as_string());
        if (cleaned && !cleaned->empty()) return cleaned;
        return std::nullopt;
    }
    // ('key', 'arrayValue', 'values', ..., 'stringValue',
    // {clean_html}, filter, all, filter); nullopt if no array.
    static std::optional<Value> fs_clean_list(const Value& fields,
                                              const char* key) {
        const Value* values =
            a_path(fields, {key, "arrayValue", "values"});
        if (!values || !values->is_array()) return std::nullopt;
        Value::Array out;
        for (const Value& entry : values->as_array()) {
            const Value* v = a_get(entry, "stringValue");
            if (!v || !v->is_string()) continue;
            auto cleaned = clean_html(v->as_string());
            if (cleaned && !cleaned->empty())
                out.push_back(Value(*cleaned));
        }
        return Value(std::move(out));
    }
    // ('parts', 'arrayValue', 'values', ..., 'mapValue',
    // 'fields', any, {...timestampValue parse_iso8601...}):
    // first part yielding either timestamp.
    static void fs_parts_timestamps(Value& out, const Value& fields) {
        const Value* values =
            a_path(fields, {"parts", "arrayValue", "values"});
        if (!values || !values->is_array()) return;
        for (const Value& part : values->as_array()) {
            const Value* part_fields =
                a_path(part, {"mapValue", "fields"});
            if (!part_fields || !part_fields->is_object()) continue;
            std::optional<long long> release_ts, ts;
            if (const Value* v =
                    a_path(*part_fields, {"openTime", "timestampValue"});
                v && v->is_string())
                release_ts = parse_iso8601(v->as_string());
            if (const Value* v = a_path(
                    *part_fields, {"startTime", "timestampValue"});
                v && v->is_string())
                ts = parse_iso8601(v->as_string());
            if (!release_ts && !ts) continue;
            a_set_ll(out, "release_timestamp", release_ts);
            a_set_ll(out, "timestamp", ts);
            return;
        }
    }

    // Python: SPWNBaseIE._extract_formats. CloudFront cookies
    // are required (as upstream) but cannot be set (see header).
    static std::vector<Value> extract_formats(
        ExtractContext& ctx, const Value& content_data,
        const std::string& video_id, bool crew) {
        std::string key;
        std::optional<std::string> content_type;
        const Value* playback = nullptr;
        if (crew) {
            key = "streamingSource";
            content_type = a_trav_str_filter(content_data, "type");
            playback = a_get(content_data, "details");
        } else {
            key = video_id;
            playback = a_get(content_data, "cookies");
        }
        Value playback_obj = playback && playback->is_object()
                                 ? playback->deep_copy()
                                 : Value::object({});

        std::map<std::string, std::string> cookies;
        std::optional<std::string> m3u8_url;
        if (!crew || content_type ==
                         std::optional<std::string>("streaming")) {
            const Value* def = a_path(playback_obj, {key.c_str(),
                                                     "default"});
            Value def_obj = def && def->is_object()
                                ? def->deep_copy()
                                : Value::object({});
            const Value* cookie = a_get(def_obj, "cookie");
            if (cookie && cookie->is_object()) {
                for (const auto& [name, value] : cookie->as_object()) {
                    // (name, (None, 'value'), {str}, any)
                    if (value.is_string())
                        cookies[name] = value.as_string();
                    else if (auto inner = a_str_field(value, "value"))
                        cookies[name] = *inner;
                }
            }
            m3u8_url = a_trav_url(def_obj, "url");
        } else if (content_type ==
                   std::optional<std::string>("video")) {
            // LenientSimpleCookie over signedCookies headers.
            if (const Value* signed_cookies =
                    a_get(playback_obj, "signedCookies");
                signed_cookies && signed_cookies->is_array()) {
                for (const Value& header : signed_cookies->as_array()) {
                    if (!header.is_string()) continue;
                    std::string h = header.as_string();
                    size_t pos = 0;
                    while (pos < h.size()) {
                        size_t semi = h.find(';', pos);
                        std::string pair = a_strip(h.substr(
                            pos, semi == std::string::npos
                                     ? std::string::npos
                                     : semi - pos));
                        size_t eq = pair.find('=');
                        if (eq != std::string::npos)
                            cookies[a_strip(pair.substr(0, eq))] =
                                a_strip(pair.substr(eq + 1));
                        if (semi == std::string::npos) break;
                        pos = semi + 1;
                    }
                }
            }
            m3u8_url = a_trav_url(playback_obj, "videoURL");
        } else {
            throw ExtractorError("Unsupported content type: " +
                                     content_type.value_or("None"),
                                 false, "", video_id);
        }
        if (!m3u8_url)
            throw ExtractorError("m3u8 URL is required", false, "",
                                 video_id);
        for (const char* name : {"CloudFront-Key-Pair-Id",
                                 "CloudFront-Policy",
                                 "CloudFront-Signature"}) {
            auto it = cookies.find(name);
            if (it == cookies.end() || it->second.empty())
                throw ExtractorError(std::string(name) + " is required",
                                     false, "", video_id);
            // Upstream _set_cookie('.spwn.jp', name, value,
            // secure=True): not ported (see header).
        }
        M3u8Opts opts;
        opts.ext = "mp4";
        return ctx.m3u8_formats(*m3u8_url, video_id, opts);
    }
};

class SPWNIE : public InfoExtractor, public SPWNBase {
public:
    std::string ie_key() const override { return "SPWN"; }
    std::string valid_url() const override {
        return R"RE(https?://spwn\.jp/events/(?P<id>[^/?#]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string event_id = match_id(url).value_or("");
        auto content_resp = a_post_json(
            ctx,
            "https://us-central1-spwn-balus.cloudfunctions.net/"
            "getStreamingKeyV2/",
            event_id,
            Value::object({{"eid", Value(event_id)}}),
            {{"Authorization", "Bearer " + token()},
             {"Content-Type", "application/json"},
             {"Origin", kBaseUrl}});
        Value content_data = content_resp && content_resp->is_object()
                                 ? content_resp->deep_copy()
                                 : Value::object({});
        if (a_bool_field(content_data, "isError")) {
            std::optional<std::string> err_msg;
            if (auto msg = a_str_field(content_data, "msg")) {
                auto cleaned = clean_html(*msg);
                if (cleaned && !cleaned->empty()) err_msg = cleaned;
            }
            throw ExtractorError(
                err_msg.value_or("API returned an error response"),
                err_msg.has_value(), "", event_id);
        }

        Value event_data =
            firestore_fields(ctx, "events/" + event_id, event_id);
        auto event_title = fs_clean(event_data, "title");

        auto video_id = a_qs(url, "vid", -1);
        if (video_id && video_id->empty()) video_id = std::nullopt;
        if (!video_id) {
            Value::Array entries;
            if (const Value* vids = a_get(content_data, "videoIds");
                vids && vids->is_array()) {
                for (const Value& vid_v : vids->as_array()) {
                    auto vid = str_or_none(vid_v);
                    if (!vid || vid->empty()) continue;
                    if (entries.size() >= 10000)
                        throw ExtractorError(
                            "Too many entries (safety cap)", false, "",
                            event_id);
                    entries.push_back(url_result(update_url_query(
                        std::string(kBaseUrl) + "/events/" + event_id +
                            "/streaming",
                        {{"vid", {*vid}}})));
                }
            }
            return playlist_result(Value(entries), event_id, event_title);
        }

        Value video_data = firestore_fields(
            ctx, "streaming/" + event_id + "/videos/" + *video_id,
            *video_id);
        Value out = Value::object({});
        out.set("id", Value(*video_id));
        a_set_str(out, "title",
                  fs_clean(video_data, "name").has_value()
                      ? fs_clean(video_data, "name")
                      : event_title);
        out.set("formats",
                Value(Value::Array(extract_formats(
                    ctx, content_data, *video_id, false))));
        a_set_str(out, "series", event_title);
        out.set("series_id", Value(event_id));
        if (auto cats = fs_clean_list(event_data, "categories"))
            out.set("categories", *cats);
        a_set_str(out, "description", fs_clean(event_data, "description"));
        if (auto tags = fs_clean_list(event_data, "twitterHashTag"))
            out.set("tags", *tags);
        if (const Value* v =
                a_path(event_data, {"defaultImg", "stringValue"});
            v && v->is_string())
            a_set_str(out, "thumbnail", url_or_none(v->as_string()));
        fs_parts_timestamps(out, event_data);
        return out;
    }
};

class SPWNCrewIE : public InfoExtractor, public SPWNBase {
public:
    std::string ie_key() const override { return "SPWNCrew"; }
    std::string valid_url() const override {
        // Upstream list of two patterns, alternated; second
        // branch groups renamed (see header).
        return R"RE(https?://spwn\.jp/streams/(?P<id>\w+)\?(?:[^#]+&)?crewBrandSlug=(?P<brand_slug>\w+)|https?://crew\.spwn\.jp/(?P<brand_slug2>\w+)/contents/(?P<id2>\w+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        auto group = [&](const char* a, const char* b) {
            auto it = groups.find(a);
            if (it != groups.end() && !it->second.empty())
                return it->second;
            return groups[b];
        };
        std::string display_id = group("id", "id2");
        std::string brand_slug = group("brand_slug", "brand_slug2");
        std::string plan_content_id;
        if (a_startswith(url, "https://spwn.jp/") ||
            a_startswith(url, "http://spwn.jp/")) {
            auto pcid = a_qs(url, "planContentId", -1);
            if (!pcid || pcid->empty())
                throw ExtractorError("plan content ID is required",
                                     false, "", display_id);
            plan_content_id = *pcid;
        } else {
            plan_content_id = display_id;
        }

        auto webpage = ctx.webpage("https://crew.spwn.jp/" + brand_slug,
                                   brand_slug);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", display_id);
        Value nextjs =
            search_nextjs_data(*webpage, brand_slug, true, Value(),
                               ctx.warn);
        const Value* brand_metadata = a_path(
            nextjs, {"props", "pageProps", "brandMetadata"});
        std::optional<std::string> tenant_id;
        if (brand_metadata && brand_metadata->is_object())
            tenant_id = a_trav_str(*brand_metadata, "tenantId");
        if (!tenant_id)
            throw ExtractorError("tenant ID is required", false, "",
                                 display_id);

        auto content_resp = a_post_json(
            ctx,
            "https://prod-crew-api-vllpz7fe5q-an.a.run.app/public/"
            "fanclub/getPublicPlanContent",
            display_id,
            Value::object(
                {{"planContentId", Value(plan_content_id)},
                 {"tenantId", Value(*tenant_id)}}),
            {{"Authorization", "Bearer " + token()},
             {"Content-Type", "application/json"},
             {"Origin", kBaseUrl}});
        Value content = content_resp && content_resp->is_object()
                            ? content_resp->deep_copy()
                            : Value::object({});
        if (!a_bool_field(content, "ok")) {
            auto status = a_trav_str_filter(content, "status");
            throw ExtractorError(
                status.value_or("API returned an error response"),
                status.has_value(), "", display_id);
        }
        const Value* content_p = a_get(content, "planContent");
        Value content_data = content_p && content_p->is_object()
                                 ? content_p->deep_copy()
                                 : Value::object({});

        Value metadata = Value::object({});
        std::optional<std::string> event_id;
        if (const Value* details = a_get(content_data, "details");
            details && details->is_object())
            event_id = a_trav_str_filter(*details, "eventId");
        if (event_id) {
            Value event_data =
                firestore_fields(ctx, "events/" + *event_id, *event_id);
            // Upstream title traverse is ('title', {clean_html})
            // without stringValue (kept verbatim).
            if (auto t = a_str_field(event_data, "title")) {
                auto cleaned = clean_html(*t);
                if (cleaned && !cleaned->empty())
                    metadata.set("title", Value(*cleaned));
            }
            a_set_str(metadata, "description",
                      fs_clean(event_data, "description"));
            if (const Value* v =
                    a_path(event_data, {"defaultImg", "stringValue"});
                v && v->is_string())
                a_set_str(metadata, "thumbnail",
                          url_or_none(v->as_string()));
            fs_parts_timestamps(metadata, event_data);

            std::optional<std::string> streaming_status;
            if (const Value* details = a_get(content_data, "details");
                details && details->is_object())
                streaming_status =
                    a_trav_str_filter(*details, "streamingStatus");
            std::optional<std::string> live_status;
            if (streaming_status) {
                static const std::map<std::string, std::string> kMap{
                    {"beforeLive", "is_upcoming"},
                    {"beforeVOD", "post_live"},
                    {"ended", "was_live"},
                    {"live", "is_live"},
                    {"vod", "was_live"}};
                auto it = kMap.find(*streaming_status);
                if (it != kMap.end()) live_status = it->second;
            }
            a_set_str(metadata, "live_status", live_status);
            if (live_status ==
                std::optional<std::string>("is_upcoming")) {
                const Value* release =
                    a_get(metadata, "release_timestamp");
                long long now = std::chrono::duration_cast<
                                    std::chrono::seconds>(
                                    std::chrono::system_clock::now()
                                        .time_since_epoch())
                                    .count();
                if (release && release->is_number() &&
                    now < static_cast<long long>(release->as_number())) {
                    // Upstream formats in local time; UTC here.
                    std::time_t t = static_cast<std::time_t>(
                        release->as_number());
                    char buf[64];
                    std::strftime(buf, sizeof(buf),
                                  "%Y-%m-%d %H:%M:%S UTC",
                                  std::gmtime(&t));
                    a_raise_expected(
                        std::string("This livestream is scheduled to "
                                    "start at ") +
                            buf,
                        plan_content_id);
                }
            }
        }

        Value out = Value::object({});
        out.set("id", Value(plan_content_id));
        out.set("channel_id", Value(brand_slug));
        out.set("display_id", Value(display_id));
        out.set("formats",
                Value(Value::Array(extract_formats(
                    ctx, content_data, plan_content_id, true))));
        // traverse_obj(content_data, {...})
        if (auto t = a_str_field(content_data, "planContentName")) {
            auto cleaned = clean_html(*t);
            if (cleaned && !cleaned->empty())
                out.set("title", Value(*cleaned));
        }
        if (const Value* brand = a_get(content_data, "brand");
            brand && brand->is_object()) {
            if (auto n = a_str_field(*brand, "name")) {
                auto cleaned = clean_html(*n);
                if (cleaned && !cleaned->empty())
                    out.set("channel", Value(*cleaned));
            }
        }
        a_set_ll(out, "comment_count",
                 a_int_field(content_data, "countOfComments"));
        a_set_ll(out, "like_count",
                 a_int_field(content_data, "countOfLoves"));
        a_set_str(out, "media_type",
                  a_trav_str_filter(content_data, "type"));
        if (const Value* published = a_get(content_data, "publishedAt"))
            a_set_ll(out, "timestamp",
                     int_or_none(*published, 1000));
        // traverse_obj(content_data, ('details', {...}))
        if (const Value* details = a_get(content_data, "details");
            details && details->is_object()) {
            // ('text', 'content', ..., 'content', ..., 'text',
            // {clean_html}, all, join '\n', filter)
            std::vector<std::string> texts;
            if (const Value* blocks =
                    a_path(*details, {"text", "content"});
                blocks && blocks->is_array()) {
                for (const Value& block : blocks->as_array()) {
                    const Value* inner = a_get(block, "content");
                    if (!inner || !inner->is_array()) continue;
                    for (const Value& span : inner->as_array()) {
                        auto text = a_str_field(span, "text");
                        if (!text) continue;
                        auto cleaned = clean_html(*text);
                        if (cleaned) texts.push_back(*cleaned);
                    }
                }
            }
            if (!texts.empty()) {
                std::string joined;
                for (size_t i = 0; i < texts.size(); ++i) {
                    if (i) joined += "\n";
                    joined += texts[i];
                }
                if (!joined.empty())
                    out.set("description", Value(joined));
            }
            a_set_str(out, "thumbnail",
                      a_trav_url(*details, "videoThumbnail"));
        }
        // **metadata overwrites (null-drop: absent keys keep the
        // content values, where upstream None would overwrite).
        for (const auto& [k, v] : metadata.as_object())
            out.set(k, v.deep_copy());
        return out;
    }
};

// ===== teachable =====
// Deviations from Python (also noted inline):
//  - Login not ported: TeachableBaseIE._login (netrc form login
//    per site) is dropped; locked lectures raise the upstream
//    login-required message, other locked content fails at the
//    webpage/Wistia step.
//  - WistiaIE._extract_embed_urls is inlined file-locally
//    (iframe/meta embed regex + wistia_async scan +
//    data-wistia-id scan + wmediaid URL fallback), including
//    its upstream quirk of reusing the last async/data match id
//    in the fallback; the WistiaChannel embed check that gates
//    the fallback is approximated by the wistia_channel async
//    type / embed/channel URL scan. TeachableIE's own
//    _extract_embed_urls/_is_teachable (generic embed scan) is
//    not ported.
//  - TeachableCourse suitable() yields to Teachable via
//    registration order (see header; load-bearing).
//  - The course <li> scan is a manual <li>...</li> chunk scan
//    (upstream regex uses a backreference + negative lookahead
//    PyRegex cannot express); it matches the same items for
//    well-formed lists: opening tag class contains
//    'section-item', chunk ends at the first </li>. Lecture
//    href/title extraction uses quote-class patterns instead of
//    backreference patterns (equivalent for quoted attributes).
//  - Null keys dropped: entry title/chapter/chapter_number,
//    course title. Always present: entries, id.
//  - Python crashes become skip/ExtractorError: chapter_number
//    0 (upstream sections[-1]) yields no chapter; section-title
//    list with an empty entry clears chapters, as upstream.
//  - Entries capped at 10000 (upstream unbounded).
//  - _EMBED_REGEX: neither class defines one upstream.

struct TeachableBase {
    static constexpr const char* kUrlPrefix = "teachable:";
    // _SITES keys, in upstream order (regex alternation).
    static std::string sites_regex() {
        return "v1\\.upskillcourses\\.com|gns3\\.teachable\\.com|"
               "academyhacker\\.com|stackskills\\.com|"
               "market\\.saleshacker\\.com|learnability\\.org|"
               "edurila\\.com|courses\\.workitdaily\\.com";
    }
    static std::string valid_url_prefix() {
        return "(?:teachable:https?://(?P<site_t>[a-zA-Z0-9.-]+)|"
               "https?://(?:www\\.)?(?P<site>" +
               sites_regex() + "))";
    }

    // WistiaIE._extract_embed_urls inlined (see header).
    static std::vector<std::string> wistia_embed_urls(
        const std::string& url, const std::string& webpage) {
        std::vector<std::string> urls;
        // _EMBED_REGEX (flattened (?x)): meta content /
        // iframe|script src wistia embed URLs, urljoin'd and
        // suitable-checked upstream (pattern already ensures).
        for (const auto& m : findall_regex(
                 R"RE(<(?:meta[^>]+?content|(?:iframe|script)[^>]+?src)=["']((?:https?:)?//(?:fast\.)?wistia\.(?:net|com)/embed/(?:iframe|medias)/[a-z0-9]{10}))RE",
                 webpage)) {
            if (m.size() > 1 && !m[1].empty()) {
                auto joined = urljoin(url, m[1]);
                urls.push_back(joined.value_or(m[1]));
            }
        }
        std::optional<std::string> last_id;
        bool has_channel = false;
        // _extract_wistia_async_embed (backreference/lookahead
        // dropped: class value scanned to the closing quote by
        // [^"']* on each side).
        for (const auto& m : findall_regex(
                 R"RE(<(?:div|section)[^>]+class=["'][^"']*?(wistia[a-z_0-9]+)\s*\bwistia_async_([a-z0-9]{10})\b[^"']*?["'])RE",
                 webpage)) {
            if (m.size() <= 2) continue;
            last_id = m[2];
            if (m[1] == "wistia_channel")
                has_channel = true;
            else
                urls.push_back("wistia:" + m[2]);
        }
        for (const auto& m : findall_regex(
                 R"RE((?:data-wistia-?id=["']|Wistia\.embed\(["']|id=["']wistia_)([a-z0-9]{10}))RE",
                 webpage)) {
            if (m.size() <= 1) continue;
            last_id = m[1];
            urls.push_back("wistia:" + m[1]);
        }
        if (!has_channel &&
            !a_contains(webpage, "wistia.com/embed/channel/") &&
            !a_contains(webpage, "wistia.net/embed/channel/")) {
            // _extract_url_media_id fallback; upstream appends
            // the last match's id (bug kept when a match exists,
            // guarded when none does).
            auto media = findall_regex(
                R"RE((?:wmediaid|wvideo(?:id)?)]?=([a-z0-9]{10}))RE",
                url_unquote_plus(url));
            if (!media.empty() && media[0].size() > 1)
                urls.push_back("wistia:" +
                               last_id.value_or(media[0][1]));
        }
        return urls;
    }
};

class TeachableIE : public InfoExtractor, public TeachableBase {
public:
    std::string ie_key() const override { return "Teachable"; }
    bool working() const override { return false; }  // _WORKING
    std::string valid_url() const override {
        return valid_url_prefix() +
               R"RE(/courses/[^/]+/lectures/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string video_id = groups["id"];
        std::string page_url = url;
        if (a_startswith(page_url, kUrlPrefix))
            page_url = page_url.substr(std::string(kUrlPrefix).size());
        auto webpage = ctx.webpage(page_url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);

        std::vector<std::string> wistia_urls =
            wistia_embed_urls(page_url, *webpage);
        if (wistia_urls.empty()) {
            // Capture groups: search_regex returns group 1, so a
            // group-less pattern never reports a match.
            for (const char* pattern :
                 {R"RE((class=["']lecture-contents-locked))RE",
                  R"RE((>\s*Lecture contents locked))RE",
                  R"RE((id=["']lecture-locked))RE",
                  R"RE((class=["'](?:inner-)?lesson-locked))RE",
                  R"RE((>LESSON LOCKED<))RE"}) {
                if (a_rx(ctx, {pattern}, *webpage, "locked"))
                    a_raise_expected("Lecture contents locked",
                                     video_id);
            }
            throw ExtractorError("Unable to find video URL", false, "",
                                 video_id);
        }

        SearchOpts og_opts = a_opts(ctx, false);
        auto title = og_search_title(*webpage, og_opts);

        std::optional<std::string> chapter;
        std::optional<long long> chapter_number;
        auto section_item = a_rx(
            ctx,
            {"(?s)(<li[^>]+\\bdata-lecture-id=[\"']" + video_id +
             "[^>]+>.+?</li>)"},
            *webpage, "section item");
        if (section_item) {
            auto pos = a_rx(ctx, {R"RE(data-ss-position=["'](\d+))RE"},
                            *section_item, "section id");
            if (pos) chapter_number = int_or_none(Value(*pos));
            if (chapter_number) {
                std::vector<std::string> sections;
                for (const auto& m : findall_regex(
                         R"RE((?s)<div[^>]+\bclass=["']section-title[^>]+>(.+?)</div>)RE",
                         *webpage)) {
                    if (m.size() <= 1) continue;
                    auto section = clean_html(m[1]);
                    std::string stripped =
                        section ? a_strip(*section) : "";
                    if (stripped.empty()) {
                        sections.clear();
                        break;
                    }
                    sections.push_back(stripped);
                }
                if (*chapter_number >= 1 &&
                    *chapter_number <=
                        static_cast<long long>(sections.size()))
                    chapter = sections[*chapter_number - 1];
            }
        }

        Value::Array entries;
        for (const std::string& wistia_url : wistia_urls) {
            Value extra = Value::object({});
            a_set_str(extra, "title", title);
            a_set_str(extra, "chapter", chapter);
            a_set_ll(extra, "chapter_number", chapter_number);
            entries.push_back(url_result(wistia_url,
                                         std::string("Wistia"),
                                         std::nullopt, std::nullopt,
                                         true, extra));
        }
        return playlist_result(Value(entries), video_id, title);
    }
};

class TeachableCourseIE : public InfoExtractor, public TeachableBase {
public:
    std::string ie_key() const override { return "TeachableCourse"; }
    std::string valid_url() const override {
        return valid_url_prefix() +
               R"RE(/(?:courses|p)/(?:enrolled/)?(?P<id>[^/?#&]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string site = groups.count("site") && !groups["site"].empty()
                               ? groups["site"]
                               : groups["site_t"];
        std::string course_id = groups["id"];
        bool prefixed = a_startswith(url, kUrlPrefix);
        std::string page_url =
            prefixed ? url.substr(std::string(kUrlPrefix).size()) : url;
        auto webpage = ctx.webpage(page_url, course_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", course_id);
        std::string url_base = "https://" + site + "/";

        Value::Array entries;
        // Manual <li>...</li> scan (see header).
        size_t pos = 0;
        while (true) {
            size_t li_start = webpage->find("<li", pos);
            if (li_start == std::string::npos) break;
            size_t tag_end = webpage->find('>', li_start);
            size_t li_end = webpage->find("</li>", li_start);
            if (tag_end == std::string::npos ||
                li_end == std::string::npos)
                break;
            std::string open_tag =
                webpage->substr(li_start, tag_end - li_start + 1);
            std::string li =
                webpage->substr(li_start, li_end + 5 - li_start);
            pos = li_end + 5;
            auto class_attr = a_rx(
                ctx, {R"RE(class=["']([^"']*)["'])RE"}, open_tag,
                "class");
            if (!class_attr ||
                !a_contains(*class_attr, "section-item"))
                continue;
            if (!a_contains(li, "fa-youtube-play") &&
                !a_rx(ctx, {R"RE((\d{1,2}:\d{2}))RE"}, li, "duration"))
                continue;
            auto lecture_url = a_rx(
                ctx, {R"RE(<a[^>]+href=["']([^"']+)["'])RE"}, li,
                "lecture url");
            if (!lecture_url) continue;
            auto lecture_id = a_rx(ctx, {R"RE(/lectures/(\d+))RE"},
                                   *lecture_url, "lecture id");
            auto title = a_html_rx(
                ctx,
                {R"RE(<span[^>]+class=["']lecture-name[^>]+>([^<]+))RE"},
                li, "title");
            auto entry_url = urljoin(url_base, *lecture_url);
            if (!entry_url) continue;
            std::string final_url =
                prefixed ? std::string(kUrlPrefix) + *entry_url
                         : *entry_url;
            if (entries.size() >= 10000)
                throw ExtractorError(
                    "Too many entries (safety cap)", false, "",
                    course_id);
            entries.push_back(url_result(final_url,
                                         std::string("Teachable"),
                                         lecture_id, title));
        }

        auto course_title = a_html_rx(
            ctx,
            {R"RE((?s)<img[^>]+class=["']course-image[^>]+>\s*<h\d>(.+?)</h)RE",
             R"RE((?s)<h\d[^>]+class=["']course-title[^>]+>(.+?)</h)RE"},
            *webpage, "course title");
        return playlist_result(Value(entries), course_id, course_title);
    }
};

// ===== teamcoco (Turner/AdobePass helpers file-local) =====
// Deviations from Python (also noted inline):
//  - AdobePass MVPD auth stubbed (group36 precedent): the
//    placeholder token is sent to the Akamai tokenizer, which a
//    real service will reject; _initialize_geo_bypass (US) is
//    not ported (no geo in the fetcher). ConanClassic's
//    software_statement is None upstream (its own TODO); the
//    placeholder constant stands in.
//  - Turner _extract_cvp_info / _extract_timestamp are not
//    ported: neither Teamcoco class calls them upstream (only
//    _extract_ngtv_info + _add_akamai_spe_token are reachable).
//  - Null keys dropped: title/description/timestamp/thumbnail,
//    format ext when undeterminable, ngtv duration/chapters
//    update erases a previous duration when null (upstream
//    dict.update semantics). Always present: id, display_id,
//    formats, subtitles (Teamcoco / ConanClassic fallback),
//    _old_archive_ids (ConanClassic).
//  - Python crashes become ExtractorError/skip: Next.js
//    pageData path missing, blocks/props not dicts (skipped),
//    src entries without string label/src (skipped; upstream
//    re.match on None), thumbnail missing (video_id falls back
//    to display_id; upstream parse_qs(None) crashes), ngtv
//    media.tv path missing, GraphQL findRecord missing ({}).
//  - _EMBED_REGEX: neither class defines one upstream.

struct TeamcocoBase {
    // Python AdobePassIE._extract_mvpd_auth: STUB (see header).
    static std::string mvpd_auth() { return kAPlaceholderMvpdAuth; }

    // Python: TurnerBaseIE._add_akamai_spe_token. ap_data is
    // empty for ConanClassic, so the MVPD branch is dormant;
    // tokenizer_query carries the Turner accessToken upstream.
    static std::string add_akamai_spe_token(
        ExtractContext& ctx, const std::string& tokenizer_src,
        const std::string& video_url, const std::string& content_id,
        const std::map<std::string, std::string>& tokenizer_query) {
        std::string secure_path =
            a_rx_fatal(ctx, {R"RE(https?://[^/]+(.+/))RE"}, video_url,
                       "secure path") +
            "*";
        static std::map<std::string, std::string> cache;
        auto cached = cache.find(secure_path);
        std::string token =
            cached == cache.end() ? "" : cached->second;
        if (token.empty()) {
            std::map<std::string, std::string> query{
                {"path", secure_path}};
            if (!tokenizer_query.empty())
                for (const auto& [k, v] : tokenizer_query)
                    query[k] = v;
            else
                query["videoId"] = content_id;
            auto auth = download_xml(ctx.fetch, tokenizer_src, content_id,
                                     std::nullopt, true, std::nullopt,
                                     {}, query,
                                     ctx.shared_manifest_budget(),
                                     ctx.warn);
            if (!auth)
                throw ExtractorError("Unable to download tokenizer XML",
                                     false, "", content_id);
            if (auto err = a_rx(ctx,
                                {R"RE((?s)<error>.*?<msg>(.*?)</msg>)RE"},
                                *auth, "error")) {
                auto cleaned = clean_html(*err);
                throw ExtractorError(cleaned.value_or(*err), true, "",
                                     content_id);
            }
            if (auto tok = xml_find_text(*auth, "token")) token = *tok;
            if (token.empty()) return video_url;
            cache[secure_path] = token;
        }
        return video_url + "?hdnea=" + token;
    }

    // Python: TurnerBaseIE._extract_ngtv_info (ap_data empty:
    // is_live unknown, no MVPD auth).
    static Value extract_ngtv_info(
        ExtractContext& ctx, const std::string& media_id,
        const std::map<std::string, std::string>& tokenizer_query) {
        auto resp = ctx.json(
            "https://medium.ngtv.io/media/" + media_id + "/tv",
            media_id);
        const Value* streams =
            resp ? a_path(*resp, {"media", "tv"}) : nullptr;
        if (!streams || !streams->is_object())
            throw ExtractorError("Unable to extract media.tv", false,
                                 "", media_id);
        std::vector<Value> formats;
        Value::Array chapters;
        std::optional<double> duration;
        for (const char* supported_type : {"unprotected", "bulkaes"}) {
            const Value* stream = a_get(*streams, supported_type);
            if (!stream || !stream->is_object()) continue;
            auto m3u8_url = a_alt(*stream, {"secureUrl", "url"});
            if (!m3u8_url || !m3u8_url->is_string()) continue;
            std::string url = m3u8_url->as_string();
            if (a_str_field(*stream, "playlistProtection") ==
                std::optional<std::string>("spe"))
                url = add_akamai_spe_token(
                    ctx, "https://token.ngtv.io/token/token_spe", url,
                    media_id, tokenizer_query);
            M3u8Opts opts;
            opts.ext = "mp4";
            opts.m3u8_id = "hls";
            opts.fatal = false;
            auto fmts = ctx.m3u8_formats(url, media_id, opts);
            formats.insert(formats.end(), fmts.begin(), fmts.end());
            if (const Value* runtime = a_get(*stream, "totalRuntime"))
                duration = float_or_none(*runtime);
            if (chapters.empty()) {
                if (const Value* segments =
                        a_get(*stream, "contentSegments");
                    segments && segments->is_array()) {
                    for (const Value& segment : segments->as_array()) {
                        std::optional<double> start, seg_duration;
                        if (const Value* v = a_get(segment, "start"))
                            start = float_or_none(*v);
                        if (const Value* v = a_get(segment, "duration"))
                            seg_duration = float_or_none(*v);
                        if (!start || !seg_duration) continue;
                        chapters.push_back(Value::object(
                            {{"start_time", Value(*start)},
                             {"end_time",
                              Value(*start + *seg_duration)}}));
                    }
                }
            }
        }
        Value out = Value::object({});
        out.set("formats", Value(Value::Array(formats)));
        out.set("chapters", Value(std::move(chapters)));
        a_set_num(out, "duration", duration);
        return out;
    }

    // Python: TeamcocoBaseIE._get_formats_and_subtitles.
    static std::pair<std::vector<Value>, Value>
    get_formats_and_subtitles(ExtractContext& ctx, const Value& info,
                              const std::string& video_id) {
        static const std::map<std::string, std::pair<int, int>>
            kQualities{{"low", {480, 272}},
                       {"sd", {640, 360}},
                       {"hd", {1280, 720}},
                       {"uhd", {1920, 1080}}};
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        const Value* srcs = a_get(info, "src");
        if (!srcs || !srcs->is_array()) return {formats, subtitles};
        for (const Value& src : srcs->as_array()) {
            auto format_id = a_str_field(src, "label");
            auto src_url = a_str_field(src, "src");
            if (!format_id || !src_url) continue;
            // re.match(r'https?:/[^/]', src_url) fix-up upstream.
            if (a_rx(ctx, {R"RE((^https?:/[^/]))RE"}, *src_url, "src")) {
                size_t p = src_url->find(":/");
                if (p != std::string::npos)
                    src_url->replace(p, 2, "://");
            }
            auto ext = determine_ext(
                *src_url, mimetype2ext(a_str_field(src, "type")));
            if (*format_id == "hls" ||
                ext == std::optional<std::string>("m3u8")) {
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.m3u8_id = *format_id;
                opts.fatal = false;
                auto fs = ctx.m3u8_formats_and_subtitles(*src_url,
                                                         video_id, opts);
                formats.insert(formats.end(), fs.first.begin(),
                               fs.first.end());
                subtitles = merge_subtitles({fs.second}, subtitles);
            } else if (auto it = kQualities.find(*format_id);
                       it != kQualities.end()) {
                if (a_startswith(*src_url, "/mp4:protected/"))
                    continue;  // TODO upstream
                Value format = Value::object({});
                format.set("url", Value(*src_url));
                a_set_str(format, "ext", ext);
                format.set("format_id", Value(*format_id));
                format.set("width", Value(it->second.first));
                format.set("height", Value(it->second.second));
                formats.push_back(format);
            }
        }
        return {formats, subtitles};
    }

    // Next.js props.pageProps.pageData (both classes upstream).
    static Value page_data(ExtractContext& ctx,
                           const std::string& webpage,
                           const std::string& video_id) {
        Value nextjs =
            search_nextjs_data(webpage, video_id, true, Value(),
                               ctx.warn);
        const Value* data =
            a_path(nextjs, {"props", "pageProps", "pageData"});
        if (!data || !data->is_object())
            throw ExtractorError("Unable to extract pageData", false,
                                 "", video_id);
        return data->deep_copy();
    }
};

class TeamcocoIE : public InfoExtractor, public TeamcocoBase {
public:
    std::string ie_key() const override { return "Teamcoco"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?teamcoco\.com/(?P<id>([^/]+/)*[^/?#]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string display_id =
            a_replace_all(match_id(url).value_or(""), "/", "_");
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", display_id);
        Value data = page_data(ctx, *webpage, display_id);
        // merge_dicts(*traverse_obj(data, ('blocks', name in
        // (...), 'props', {dict})))
        Value info = Value::object({});
        if (const Value* blocks = a_get(data, "blocks");
            blocks && blocks->is_array()) {
            for (const Value& block : blocks->as_array()) {
                auto name = a_str_field(block, "name");
                if (name != std::optional<std::string>("meta-tags") &&
                    name != std::optional<std::string>("video-player") &&
                    name != std::optional<std::string>("video-info"))
                    continue;
                const Value* props = a_get(block, "props");
                if (!props || !props->is_object()) continue;
                for (const auto& [k, v] : props->as_object())
                    info.set(k, v.deep_copy());
            }
        }
        std::optional<std::string> thumbnail;
        if (const Value* thumb = a_alt(info, {"image", "poster"});
            thumb && thumb->is_string())
            thumbnail = urljoin("https://teamcoco.com/",
                                thumb->as_string());
        std::string video_id = display_id;
        if (thumbnail)
            if (auto id = a_qs(*thumbnail, "id", 0)) video_id = *id;

        auto [formats, subtitles] =
            get_formats_and_subtitles(ctx, info, video_id);
        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("display_id", Value(display_id));
        out.set("formats", Value(Value::Array(formats)));
        out.set("subtitles", subtitles.deep_copy());
        a_set_str(out, "thumbnail", thumbnail);
        a_set_value(out, "title", a_get(info, "title"));
        if (const Value* desc =
                a_alt(info, {"descriptionHtml", "description"});
            desc && desc->is_string())
            a_set_str(out, "description", clean_html(desc->as_string()));
        if (const Value* published = a_get(info, "publishedOn");
            published && !published->is_null())
            a_set_ll(out, "timestamp",
                     unified_timestamp(a_py_str(published) + " 12:00AM"));
        return out;
    }
};

class ConanClassicIE : public InfoExtractor, public TeamcocoBase {
public:
    std::string ie_key() const override { return "ConanClassic"; }
    bool working() const override { return false; }  // _WORKING
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www\.)?conanclassic|conan25\.teamcoco)\.com/(?P<id>([^/]+/)*[^/?#]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string display_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", display_id);
        Value data = page_data(ctx, *webpage, display_id);
        std::optional<std::string> video_id;
        if (const Value* blocks = a_get(data, "blocks");
            blocks && blocks->is_array()) {
            for (const Value& block : blocks->as_array()) {
                const Value* props = a_get(block, "props");
                if (!props || !props->is_object()) continue;
                if (const Value* defs = a_get(*props, "fieldDefs");
                    defs && defs->is_array()) {
                    for (const Value& def : defs->as_array()) {
                        if (a_str_field(def, "name") ==
                            std::optional<std::string>(
                                "incomingVideoId")) {
                            if (const Value* v = a_get(def, "value"))
                                video_id = str_or_none(*v);
                        }
                    }
                }
                if (!video_id) {
                    if (const Value* v = a_path(
                            *props,
                            {"fields", "incomingVideoRecord", "id"}))
                        video_id = str_or_none(*v);
                }
                if (video_id) break;
            }
        }
        if (!video_id)
            a_raise_expected(
                "Unable to extract video ID from webpage", display_id);

        auto response = a_post_json(
            ctx, "https://conanclassic.com/api/legacy/graphql",
            *video_id,
            Value::object(
                {{"query", Value(kGraphqlQuery)},
                 {"variables",
                  Value::object({{"id", Value(*video_id)}})}}),
            {{"Content-Type", "application/json"}});
        Value resp = response && response->is_object()
                         ? response->deep_copy()
                         : Value::object({});
        const Value* find_record = a_path(resp, {"data", "findRecord"});
        Value record = find_record && find_record->is_object()
                           ? find_record->deep_copy()
                           : Value::object({});
        const Value* metadata =
            a_path(resp, {"data", "findRecordVideoMetadata"});
        Value metadata_obj = metadata && metadata->is_object()
                                 ? metadata->deep_copy()
                                 : Value::object({});

        Value info = Value::object({});
        a_set_value(info, "title", a_get(record, "title"));
        a_set_value(info, "description", a_get(record, "teaser"));
        if (const Value* preview =
                a_path(record, {"thumb", "preview"});
            preview && preview->is_string())
            a_set_str(info, "thumbnail",
                      url_or_none(preview->as_string()));
        if (const Value* duration = a_get(record, "duration"))
            a_set_num(info, "duration", parse_duration(*duration));
        if (const Value* publish = a_get(record, "publishOn");
            publish && publish->is_string())
            a_set_ll(info, "timestamp",
                     unified_timestamp(publish->as_string()));

        auto media_id = a_alt_str(record, metadata_obj,
                                  "turnerMediaId");
        if (media_id) {
            auto auth_token = a_alt_str(record, metadata_obj,
                                        "turnerMediaAuthToken");
            if (!auth_token)
                throw ExtractorError(
                    "No Turner Media auth token found in API response",
                    false, "", *video_id);
            // _initialize_geo_bypass({'countries': ['US']}) and
            // the AdobePass software statement (None upstream):
            // not ported / placeholder (see header).
            (void)kAPlaceholderSoftwareStatement;
            Value ngtv = extract_ngtv_info(
                ctx, *media_id,
                {{"accessToken", *auth_token},
                 {"accessTokenType", "jws"}});
            // info.update(ngtv): null duration erases previous.
            a_update_drop(info, "formats", a_get(ngtv, "formats"));
            a_update_drop(info, "chapters", a_get(ngtv, "chapters"));
            a_update_drop(info, "duration", a_get(ngtv, "duration"));
        } else {
            auto [formats, subtitles] = get_formats_and_subtitles(
                ctx, metadata_obj, *video_id);
            info.set("formats", Value(Value::Array(formats)));
            info.set("subtitles", subtitles.deep_copy());
        }

        Value out = Value::object({});
        out.set("id", Value(*video_id));
        out.set("display_id", Value(display_id));
        // make_archive_id('Teamcoco', video_id)
        out.set("_old_archive_ids",
                Value::array({Value("teamcoco " + *video_id)}));
        for (const auto& [k, v] : info.as_object())
            out.set(k, v.deep_copy());
        return out;
    }

private:
    // traverse_obj(response, ('data', ('findRecord',
    // 'findRecordVideoMetadata'), key), get_all=False)
    static std::optional<std::string> a_alt_str(const Value& a,
                                                const Value& b,
                                                const char* key) {
        if (auto s = a_str_field(a, key)) return s;
        return a_str_field(b, key);
    }
    static constexpr const char* kGraphqlQuery =
        "query find($id: ID!) {\n"
        "  findRecord(id: $id) {\n\n"
        "... on MetaInterface {\n"
        "  id\n  title\n  teaser\n  publishOn\n  slug\n  thumb {\n\n"
        "... on FileInterface {\n"
        "  id\n  path\n  preview\n  mime\n}\n\n  }\n}\n\n"
        "... on Video {\n"
        "  videoType\n  duration\n  isLive\n  youtubeId\n"
        "  turnerMediaId\n  turnerMediaAuthToken\n  airDate\n}\n\n"
        "... on Episode {\n"
        "  airDate\n  seasonNumber\n  episodeNumber\n  guestNames\n"
        "}\n\n  }\n"
        "  findRecordVideoMetadata(id: $id) {\n"
        "    turnerMediaId\n    turnerMediaAuthToken\n"
        "    duration\n    src\n  }\n}";
};

}  // namespace

void register_batch6_a_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Teachable before TeachableCourse is load-bearing (see
    // header); do not sort by ie_key.
    out.push_back(std::make_shared<RoosterTeethIE>());
    out.push_back(std::make_shared<RoosterTeethSeriesIE>());
    out.push_back(std::make_shared<WrestleUniverseVODIE>());
    out.push_back(std::make_shared<WrestleUniversePPVIE>());
    out.push_back(std::make_shared<SPWNIE>());
    out.push_back(std::make_shared<SPWNCrewIE>());
    out.push_back(std::make_shared<TeachableIE>());
    out.push_back(std::make_shared<TeachableCourseIE>());
    out.push_back(std::make_shared<TeamcocoIE>());
    out.push_back(std::make_shared<ConanClassicIE>());
}

}  // namespace ytdlp

// Site extractors, name-based batch6 (draft part B): amp.py +
// anvato.py + aws.py + go.py + goplay.py + rtp.py. See
// extractor_base.hpp and batch5_drafts/ for conventions.
// Deviations noted inline. All network access goes through the
// injected fetcher; tests serve canned fixtures only.
//
// Coordinator: self-contained TU. Merge anonymous-namespace
// contents into the batch6 group file; declare
// register_batch6_b_extractors() in the group header. Helpers
// are b_-prefixed. No core files edited.
//
// Classes (6 registered, task order):
//   AMP, Anvato, AWS, Go, GoPlay, RTP
// ie_key() is class name without 'IE' (GoPlay, not IE_NAME
// 'play.tv'; RTP, not 'rtp').
//
// Registration order is NOT load-bearing within this part:
// AMP/AWS have no upstream _VALID_URL (base classes; not in
// upstream _extractors.py, no 'AMP'/'AWS' url_result hint in
// tree -- checked) so valid_url() is empty = never suitable,
// and the other four patterns are pairwise disjoint
// (anvato: scheme, go hosts, play.tv, rtp.pt). Oracle proves
// dispatch is invariant under reversal. Do NOT sort by ie_key
// anyway (batch convention; order above is file/task order).
//
// Secrets: NO upstream secret/token/key is transcribed.
// Placeholders (fill from upstream at merge time if policy
// allows): Anvato _AUTH_KEY + _ANVACK_TABLE +
// _MCP_TO_ACCESS_KEY_TABLE (empty here, so anvstk falls back
// to anvstk2='default' and MCP names pass through unresolved),
// Go software_statement JWTs, GoPlay Cognito pool/client id +
// id token (AwsIdp/login not ported), RTP rtp-play-auth-hash,
// AWS _AWS_PROXY_HOST/_AWS_API_KEY (subclass attrs upstream).
// Login/cookie/OAuth not ported anywhere. No _EMBED_REGEX in
// any of the six modules. Null keys dropped.
#include "aes.hpp"
#include "cookies.hpp"
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include <algorithm>
#include <cctype>
#include <ctime>
#include <map>
#include <memory>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {
namespace {

// ---- small Value helpers (b_-prefixed) ----
const Value* b_get(const Value& v, const std::string& key) {
    return v.is_object() ? v.find(key) : nullptr;
}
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
const Value* b_path(const Value& parent,
                    std::initializer_list<const char*> keys) {
    const Value* cur = &parent;
    for (const char* k : keys) {
        cur = b_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
std::optional<std::string> b_str(const Value* v) {
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
std::optional<std::string> b_str_field(const Value& v, const char* k) {
    return b_str(b_get(v, k));
}
// Python truthiness for the shapes we meet.
bool b_truthy(const Value* v) {
    if (!v || v->is_null()) return false;
    if (v->is_string()) return !v->as_string().empty();
    if (v->is_array()) return !v->as_array().empty();
    if (v->is_object()) return !v->as_object().empty();
    if (v->is_number()) return v->as_number() != 0;
    return true;
}
std::vector<const Value*> b_items(const Value* v) {
    std::vector<const Value*> out;
    if (v && v->is_array())
        for (const auto& e : v->as_array()) out.push_back(&e);
    return out;
}
Value b_array_of(std::vector<Value> items) {
    Value out = Value::array({});
    for (auto& i : items) out.as_array().push_back(std::move(i));
    return out;
}
std::string b_lower(std::string s) {
    for (char& c : s) c = std::tolower((unsigned char)c);
    return s;
}
std::string b_hex(const unsigned char* p, size_t n) {
    static const char* h = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) { s += h[p[i] >> 4]; s += h[p[i] & 15]; }
    return s;
}
std::string b_md5_hex(const std::string& s) {
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    EVP_Digest(s.data(), s.size(), d, &n, EVP_md5(), nullptr);
    return b_hex(d, n);
}
std::string b_sha256_hex(const std::string& s) {
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    EVP_Digest(s.data(), s.size(), d, &n, EVP_sha256(), nullptr);
    return b_hex(d, n);
}
std::string b_hmac_sha256_raw(const std::string& key,
                              const std::string& msg) {
    unsigned char d[EVP_MAX_MD_SIZE];
    unsigned int n = 0;
    HMAC(EVP_sha256(), key.data(), (int)key.size(),
         (const unsigned char*)msg.data(), msg.size(), d, &n);
    return std::string((const char*)d, n);
}
// Subtitles dict append: subs[lang].append(item)
// search_regex_group returns optional<Value>; unwrap string.
std::optional<std::string> b_search_group_str(
    const std::vector<std::string>& patterns,
    const std::optional<std::string>& text, const std::string& name,
    int group, const SearchOpts& opts) {
    auto v = search_regex_group(patterns, text, name, group, opts);
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
void b_add_sub(Value& subs, const std::string& lang, Value item) {
    Value* list = subs.find(lang);
    if (!list) {
        subs.set(lang, Value::array({}));
        list = subs.find(lang);
    }
    list->as_array().push_back(std::move(item));
}

// ================= amp.py =================
// Upstream AMPIE is a base class (subclassed by abcnews /
// bleacherreport / foxnews): no _VALID_URL, no _real_extract,
// only _extract_feed_info(feed_url). Registered here per task
// with empty valid_url (never suitable); real_extract treats
// the URL as the feed URL so a url_result hint 'AMP' would
// work. Deviation: upstream would raise NotImplementedError.
class AMPIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "AMP"; }
    std::string valid_url() const override { return ""; }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        return extract_feed_info(url, ctx);
    }
    static Value extract_feed_info(const std::string& url,
                                   ExtractContext& ctx) {
        auto feed = download_json(ctx.fetch, url, std::nullopt,
                                  std::string("Unable to download Akamai AMP feed"),
                                  true, std::nullopt, {}, {},
                                  [](const std::string& s) { return strip_jsonp(s); },
                                  ctx.warn);
        if (!feed) throw ExtractorError("Unable to download Akamai AMP feed");
        const Value* item = b_path(*feed, {"channel", "item"});
        if (!b_truthy(item)) {
            // Upstream: feed['error'] (KeyError if absent; guarded).
            auto err = b_str_field(*feed, "error").value_or("");
            throw ExtractorError("amp said: " + err, true);
        }
        // Upstream item['guid'] (KeyError guarded).
        std::string video_id = b_str_field(*item, "guid").value_or("");
        auto get_media_node = [&](const std::string& name) -> const Value* {
            std::string media_name = "media-" + name;
            const Value* group = b_get(*item, "media-group");
            if (!b_truthy(group)) group = item;
            if (const Value* v = b_get(*group, media_name); b_truthy(v)) return v;
            if (const Value* v = b_get(*item, media_name); b_truthy(v)) return v;
            return b_get(*item, name);
        };
        auto as_list = [](const Value* v) {
            std::vector<const Value*> out;
            if (!v) return out;
            if (v->is_array()) return b_items(v);
            out.push_back(v);
            return out;
        };
        std::vector<Value> thumbnails;
        for (const Value* td : as_list(get_media_node("thumbnail"))) {
            const Value* attrs = b_get(*td, "@attributes");
            if (!attrs) continue;
            auto turl = b_str_field(*attrs, "url");
            turl = turl ? url_or_none(*turl) : std::nullopt;
            if (!turl) continue;
            Value t = Value::object({});
            t.set("url", Value(proto_relative_url(*turl, "http:")));
            b_set_ll(t, "width", int_or_none(b_get(*attrs, "width") ? *b_get(*attrs, "width") : Value()));
            b_set_ll(t, "height", int_or_none(b_get(*attrs, "height") ? *b_get(*attrs, "height") : Value()));
            thumbnails.push_back(std::move(t));
        }
        Value subtitles = Value::object({});
        for (const Value* sd : as_list(get_media_node("subTitle"))) {
            const Value* attrs = b_get(*sd, "@attributes");
            if (!attrs) continue;
            auto href = b_str_field(*attrs, "href");
            href = href ? url_or_none(*href) : std::nullopt;
            if (!href) continue;
            Value s = Value::object({});
            s.set("url", Value(*href));
            auto ext = mimetype2ext(b_str_field(*attrs, "type"));
            if (!ext) ext = determine_ext(*href);
            b_set_str(s, "ext", ext);
            b_add_sub(subtitles, b_str_field(*attrs, "lang").value_or("en"),
                      std::move(s));
        }
        std::vector<Value> formats;
        auto media_content = as_list(get_media_node("content"));
        for (const Value* md : media_content) {
            const Value* attrs = b_get(*md, "@attributes");
            if (!attrs) continue;
            auto murl = b_str_field(*attrs, "url");
            murl = murl ? url_or_none(*murl) : std::nullopt;
            if (!murl) continue;
            auto ext = mimetype2ext(b_str_field(*attrs, "type"));
            if (!ext) ext = determine_ext(*murl);
            if (ext && *ext == "f4m") {
                ManifestOpts opts; opts.f4m_id = "hds"; opts.fatal = false;
                auto fmts = ctx.f4m_formats(
                    *murl + "?hdcore=3.4.0&plugin=aasp-3.4.0.132.124",
                    video_id, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
            } else if (ext && *ext == "m3u8") {
                M3u8Opts opts; opts.ext = "mp4"; opts.m3u8_id = "hls";
                opts.fatal = false;
                auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                    *murl, video_id, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
                subtitles = merge_subtitles({subs}, subtitles);
            } else {
                Value f = Value::object({});
                b_set_str(f, "format_id",
                          b_path(*md, {"media-category", "@attributes", "label"})
                              ? b_str(b_path(*md, {"media-category", "@attributes", "label"}))
                              : std::nullopt);
                f.set("url", Value(*murl));
                b_set_ll(f, "tbr", int_or_none(b_get(*attrs, "bitrate") ? *b_get(*attrs, "bitrate") : Value()));
                b_set_ll(f, "filesize", int_or_none(b_get(*attrs, "fileSize") ? *b_get(*attrs, "fileSize") : Value()));
                b_set_str(f, "ext", ext);
                formats.push_back(std::move(f));
            }
        }
        Value out = Value::object({});
        out.set("id", Value(video_id));
        b_set_str(out, "title", b_str(get_media_node("title")));
        b_set_str(out, "description", b_str(get_media_node("description")));
        out.set("thumbnails", b_array_of(std::move(thumbnails)));
        std::optional<long long> ts;
        if (auto pub = b_str_field(*item, "pubDate")) ts = unified_timestamp(*pub);
        if (!ts)
            if (auto dc = b_str_field(*item, "dc-date")) ts = parse_iso8601(*dc);
        b_set_ll(out, "timestamp", ts);
        // Upstream media_content[0] crashes when empty; guarded.
        if (!media_content.empty()) {
            const Value* attrs = b_get(*media_content[0], "@attributes");
            if (attrs && b_get(*attrs, "duration"))
                b_set_ll(out, "duration", int_or_none(*b_get(*attrs, "duration")));
        }
        out.set("subtitles", std::move(subtitles));
        out.set("formats", b_array_of(std::move(formats)));
        return out;
    }
};

// ================= anvato.py =================
// Placeholders: _AUTH_KEY (8 bytes), _ANVACK_TABLE and
// _MCP_TO_ACCESS_KEY_TABLE are credential/token tables
// upstream; not transcribed. Fill from anvato.py at merge.
const std::vector<uint8_t> kBAnvatoAuthKeyPlaceholder = {
    'P', 'L', 'A', 'C', 'E', 'H', 'O', 'L'};  // 8 bytes like upstream
const std::map<std::string, std::string> kBAnvackTablePlaceholder = {};
const std::map<std::string, std::string> kBMcpToAccessKeyPlaceholder = {};

class AnvatoIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Anvato"; }
    std::string valid_url() const override {
        return R"(anvato:(?P<access_key_or_mcp>[^:]+):(?P<id>\d+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto [clean, smuggled] = unsmuggle_url(url, Value::object({}));
        // _initialize_geo_bypass(geo_countries): not ported.
        auto [groups, pos] = match_valid_url(clean);
        std::string access_key = groups["access_key_or_mcp"];
        std::string video_id = groups["id"];
        if (!kBAnvackTablePlaceholder.count(access_key)) {
            auto it = kBMcpToAccessKeyPlaceholder.find(access_key);
            if (it != kBMcpToAccessKeyPlaceholder.end()) access_key = it->second;
        }
        std::optional<std::string> token;
        if (smuggled) token = b_str_field(*smuggled, "token");
        return get_anvato_videos(access_key, video_id, token, ctx);
    }

private:
    static long long server_time(const std::string& access_key,
                                 const std::string& video_id,
                                 ExtractContext& ctx) {
        auto resp = ctx.json("https://tkx.mp.lura.live/rest/v2/server_time",
                             video_id, false, std::nullopt,
                             {{"anvack", access_key}});
        if (resp)
            if (auto st = int_or_none(b_get(*resp, "server_time")
                                          ? *b_get(*resp, "server_time") : Value()))
                return *st;
        return (long long)std::time(nullptr);
    }
    static Value get_video_json(const std::string& access_key,
                                const std::string& video_id,
                                const std::optional<std::string>& token,
                                ExtractContext& ctx) {
        std::string video_data_url =
            "https://tkx.mp.lura.live/rest/v2/mcp/video/" + video_id +
            "?anvack=" + access_key;
        long long st = server_time(access_key, video_id, ctx);
        std::string input_data = std::to_string(st) + "~" +
                                 b_md5_hex(video_data_url) + "~" +
                                 b_md5_hex(std::to_string(st));
        // aes_encrypt(list(input[:64]), list(_AUTH_KEY)) verbatim;
        // key is the placeholder above.
        List data(input_data.begin(),
                  input_data.begin() + std::min<size_t>(64, input_data.size()));
        List secret = aes_encrypt(data, kBAnvatoAuthKeyPlaceholder);
        std::map<std::string, std::string> query = {
            {"X-Anvato-Adst-Auth", base64_encode_bytes(secret)},
            {"rtyp", "fp"},
        };
        // anvrid = md5(time*1000*random)[:30]; nondeterministic
        // upstream, seeded from clock here.
        std::string anvrid = b_md5_hex(
            std::to_string((long long)std::time(nullptr) * 1000) + access_key)
            .substr(0, 30);
        Value api = Value::object({});
        api.set("anvrid", Value(anvrid));
        api.set("anvts", Value(st));
        if (token) {
            api.set("anvstk2", Value(*token));
        } else if (kBAnvackTablePlaceholder.count(access_key)) {
            api.set("anvstk", Value(b_md5_hex(
                access_key + "|" + anvrid + "|" + std::to_string(st) + "|" +
                kBAnvackTablePlaceholder.at(access_key))));
        } else {
            api.set("anvstk2", Value("default"));
        }
        Value body = Value::object({});
        body.set("api", std::move(api));
        auto resp = download_json(
            ctx.fetch, video_data_url, video_id, std::nullopt, true,
            body.dump(), {}, query,
            [](const std::string& s) { return strip_jsonp(s); }, ctx.warn);
        if (!resp) throw ExtractorError("Unable to download Anvato video JSON");
        return *resp;
    }
    static Value get_anvato_videos(const std::string& access_key,
                                   const std::string& video_id,
                                   const std::optional<std::string>& token,
                                   ExtractContext& ctx) {
        Value video_data = get_video_json(access_key, video_id, token, ctx);
        std::vector<Value> formats;
        // Upstream vtt_subs/hls_subs are (re)bound inside the
        // loop, so only the last iteration's survive; replicated.
        Value vtt_subs = Value::object({}), hls_subs = Value::object({});
        // Upstream video_data['published_urls'] KeyError guarded.
        for (const Value* pu : b_items(b_get(video_data, "published_urls"))) {
            vtt_subs = Value::object({});
            hls_subs = Value::object({});
            auto video_url = b_str_field(*pu, "embed_url");
            if (!video_url || video_url->empty()) continue;
            auto media_format = b_str_field(*pu, "format");
            auto ext = determine_ext(*video_url);
            if ((ext && *ext == "smil") ||
                (media_format && *media_format == "smil")) {
                auto fmts = ctx.smil_formats(*video_url, video_id);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
                continue;
            }
            auto tbr = int_or_none(b_get(*pu, "kbps") ? *b_get(*pu, "kbps") : Value());
            Value a_format = Value::object({});
            a_format.set("url", Value(*video_url));
            a_format.set("format_id", Value(b_lower(join_nonempty(
                {std::optional<std::string>("http"),
                 b_str_field(*pu, "cdn_name")}))));
            if (tbr && *tbr) a_format.set("tbr", Value(*tbr));
            if (media_format && *media_format == "vtt") {
                M3u8Opts opts; opts.m3u8_id = "vtt"; opts.fatal = false;
                auto [fmts, subs] =
                    ctx.m3u8_formats_and_subtitles(*video_url, video_id, opts);
                vtt_subs = std::move(subs);
                continue;  // upstream drops the format itself
            } else if (media_format && *media_format == "m3u8" && tbr) {
                a_format.set("format_id", Value(join_nonempty(
                    {std::optional<std::string>("hls"),
                     std::optional<std::string>(std::to_string(*tbr))})));
                a_format.set("ext", Value("mp4"));
            } else if ((media_format && *media_format == "m3u8-variant") ||
                       (ext && *ext == "m3u8")) {
                auto manifest_json = ctx.json(*video_url, video_id, false);
                if (manifest_json && b_truthy(&*manifest_json)) {
                    auto master = b_str_field(*manifest_json, "master_m3u8");
                    if (!master || master->empty()) continue;
                    video_url = master;
                }
                M3u8Opts opts; opts.ext = "mp4"; opts.m3u8_id = "hls";
                opts.fatal = false;
                auto [fmts, subs] =
                    ctx.m3u8_formats_and_subtitles(*video_url, video_id, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
                hls_subs = std::move(subs);
                continue;
            } else if ((ext && *ext == "mp3") ||
                       (media_format && *media_format == "mp3")) {
                a_format.set("vcodec", Value("none"));
            } else {
                b_set_ll(a_format, "width",
                         int_or_none(b_get(*pu, "width") ? *b_get(*pu, "width") : Value()));
                b_set_ll(a_format, "height",
                         int_or_none(b_get(*pu, "height") ? *b_get(*pu, "height") : Value()));
            }
            formats.push_back(std::move(a_format));
        }
        Value subtitles = Value::object({});
        for (const Value* cap : b_items(b_get(video_data, "captions"))) {
            auto curl = b_str_field(*cap, "url");
            auto lang = b_str_field(*cap, "language");
            if (!curl || !lang) continue;  // upstream KeyError; guarded
            Value c = Value::object({});
            c.set("url", Value(*curl));
            if (b_str_field(*cap, "format") == std::optional<std::string>("SMPTE-TT"))
                c.set("ext", Value("tt"));
            b_add_sub(subtitles, *lang, std::move(c));
        }
        subtitles = merge_subtitles({hls_subs, vtt_subs}, subtitles);
        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("formats", b_array_of(std::move(formats)));
        b_set_str(out, "title", b_str_field(video_data, "def_title"));
        b_set_str(out, "description", b_str_field(video_data, "def_description"));
        // def_tags.split(',') -- '' yields [''] upstream.
        {
            std::string tags = b_str_field(video_data, "def_tags").value_or("");
            Value arr = Value::array({});
            size_t start = 0;
            while (true) {
                size_t comma = tags.find(',', start);
                arr.as_array().push_back(Value(tags.substr(
                    start, comma == std::string::npos ? comma : comma - start)));
                if (comma == std::string::npos) break;
                start = comma + 1;
            }
            out.set("tags", std::move(arr));
        }
        b_set_value(out, "categories", b_get(video_data, "categories"));
        auto thumb = b_str_field(video_data, "src_image_url");
        if (!thumb || thumb->empty()) thumb = b_str_field(video_data, "thumbnail");
        b_set_str(out, "thumbnail", thumb);
        const Value* ts_v = b_get(video_data, "ts_published");
        if (!b_truthy(ts_v)) ts_v = b_get(video_data, "ts_added");
        b_set_ll(out, "timestamp", int_or_none(ts_v ? *ts_v : Value()));
        b_set_str(out, "uploader", b_str_field(video_data, "mcp_id"));
        b_set_ll(out, "duration",
                 int_or_none(b_get(video_data, "duration") ? *b_get(video_data, "duration") : Value()));
        out.set("subtitles", std::move(subtitles));
        return out;
    }
};
// _extract_from_webpage (data-anvp embed scan) not ported: no
// embed-extraction machinery in tree; generic embed handling
// would need it. _ANVP_RE upstream:
// <script[^>]+\bdata-anvp\s*=\s*(["'])(?P<anvp>(?:(?!\1).)+)\1

// ================= aws.py =================
// Base class upstream (scrippsnetworks/shahid subclass it):
// no _VALID_URL/_real_extract, only SigV4 _aws_execute_api.
// _AWS_PROXY_HOST/_AWS_API_KEY are subclass attrs upstream;
// placeholders here. Registered with empty valid_url;
// real_extract throws (upstream NotImplementedError).
const char* kBAwsProxyHostPlaceholder = "PLACEHOLDER_AWS_PROXY_HOST";
const char* kBAwsApiKeyPlaceholder = "PLACEHOLDER_AWS_API_KEY";

struct BAwsDict {
    std::string uri, access_key, secret_key;
    std::optional<std::string> session_token;
};
// Python AWSIE._aws_execute_api (SigV4, execute-api, us-east-1).
// File-local until a subclass (scripps/shahid) is ported.
[[maybe_unused]] Value b_aws_execute_api(
    ExtractContext& ctx, const BAwsDict& aws_dict,
    const std::optional<std::string>& video_id,
    const std::map<std::string, std::string>& query = {}) {
    std::time_t now = std::time(nullptr);
    char buf[32];
    std::strftime(buf, sizeof buf, "%Y%m%dT%H%M%SZ", std::gmtime(&now));
    std::string amz_date = buf, date = amz_date.substr(0, 8);
    std::map<std::string, std::string> headers = {
        {"Accept", "application/json"},
        {"Host", kBAwsProxyHostPlaceholder},
        {"X-Amz-Date", amz_date},
        {"X-Api-Key", kBAwsApiKeyPlaceholder},
    };
    if (aws_dict.session_token)
        headers["X-Amz-Security-Token"] = *aws_dict.session_token;
    std::vector<std::pair<std::string, std::vector<std::string>>> qpairs;
    for (const auto& [k, v] : query) qpairs.push_back({k, {v}});
    std::string canonical_querystring = url_encode(qpairs);
    std::string canonical_headers, signed_headers;
    for (const auto& [k, v] : headers) {  // map is sorted, as upstream
        canonical_headers += b_lower(k) + ":" + v + "\n";
        if (!signed_headers.empty()) signed_headers += ";";
        signed_headers += b_lower(k);
    }
    std::string canonical_request =
        "GET\n" + aws_dict.uri + "\n" + canonical_querystring + "\n" +
        canonical_headers + "\n" + signed_headers + "\n" + b_sha256_hex("");
    std::vector<std::string> scope = {date, "us-east-1", "execute-api",
                                      "aws4_request"};
    std::string credential_scope = date + "/us-east-1/execute-api/aws4_request";
    std::string string_to_sign = "AWS4-HMAC-SHA256\n" + amz_date + "\n" +
                                 credential_scope + "\n" +
                                 b_sha256_hex(canonical_request);
    std::string k_signing = "AWS4" + aws_dict.secret_key;
    for (const auto& v : scope) k_signing = b_hmac_sha256_raw(k_signing, v);
    std::string signature =
        b_hex((const unsigned char*)b_hmac_sha256_raw(k_signing, string_to_sign).data(), 32);
    headers["Authorization"] = "AWS4-HMAC-SHA256 Credential=" +
                               aws_dict.access_key + "/" + credential_scope +
                               ", SignedHeaders=" + signed_headers +
                               ", Signature=" + signature;
    std::string url = "https://" + std::string(kBAwsProxyHostPlaceholder) +
                      aws_dict.uri +
                      (canonical_querystring.empty()
                           ? ""
                           : "?" + canonical_querystring);
    auto resp = ctx.json(url, video_id, true, std::nullopt, {}, headers);
    if (!resp) throw ExtractorError("Unable to execute AWS API request");
    return *resp;
}

class AWSIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "AWS"; }
    std::string valid_url() const override { return ""; }
    Value real_extract(const std::string&, ExtractContext&) override {
        throw ExtractorError(
            "AWS is a base extractor (aws.py); use a subclass", true);
    }
};

// ================= go.py =================
// Inherits AdobePassIE upstream; no AdobePass base in tree.
// MVPD auth stubbed like group36 precedent: placeholder token,
// software_statement JWTs are placeholders (fill from go.py).
const char* kBGoPlaceholderSoftwareStatement =
    "PLACEHOLDER_ADOBEPASS_SOFTWARE_STATEMENT";
const char* kBGoPlaceholderMvpdAuth = "PLACEHOLDER_ADOBEPASS_AUTH";

struct BGoSite {
    const char* brand;
    const char* requestor_id;
    const char* provider_id;
    const char* resource_id;  // nullptr = derive via MVPD resource
};
const std::map<std::string, BGoSite> kBGoSites = {
    {"abc", {"001", "dtci", "ABC", nullptr}},
    {"freeform", {"002", "ABCFamily", "ABCFamily", nullptr}},
    {"disneynow", {"011", "DisneyChannels", "DisneyChannels", "Disney"}},
    {"fxnetworks", {"025", "dtci", "fx", nullptr}},
    {"nationalgeographic", {"026", "dtci", "ngc", nullptr}},
};
// AdobePassIE._get_mvpd_resource: pure XML build (group36 port).
std::string b_go_mvpd_resource(const std::string& provider_id,
                               const std::string& title,
                               const std::string& video_id) {
    return "<rss version=\"2.0\" xmlns:media=\"http://search.yahoo.com/mrss/\">"
           "<channel><title>" + provider_id + "</title><item><title>" + title +
           "</title><guid>" + video_id +
           "</guid><media:content/></item></channel></rss>";
}

class GoIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Go"; }
    // Upstream _VALID_URL is a list of 5 patterns; the tree
    // takes one regex, so this is a widened union (fxnow./www.
    // and tv/ optional for every site). real_extract re-checks
    // the strict upstream forms and rejects widened-only URLs.
    std::string valid_url() const override {
        return R"(https?://(?:www\.|fxnow\.)?(?P<site>abc|freeform|disneynow|fxnetworks|nationalgeographic)\.com/(?:tv/)?(?:video|episode|movies-and-specials)/(?P<id>[\da-f]{8}-(?:[\da-f]{4}-){3}[\da-f]{12}))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        static const std::regex strict(
            R"(^https?://(?:(?:www\.)?(abc|freeform|disneynow)\.com|fxnow\.(fxnetworks)\.com|(?:www\.)?(nationalgeographic)\.com/tv)/(?:video|episode|movies-and-specials)/([\da-f]{8}-(?:[\da-f]{4}-){3}[\da-f]{12}))");
        std::smatch m;
        if (!std::regex_search(url, m, strict))
            throw UnsupportedError("Unsupported URL: " + url);
        std::string site = m[1].matched ? m[1].str()
                           : m[2].matched ? m[2].str() : m[3].str();
        std::string display_id = m[4].str();
        auto webpage = ctx.webpage(url, display_id, true);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value config = search_json(
            R"RE(window\[["']__CONFIG__["']\]\s*=)RE", webpage,
            "__CONFIG__ JSON", display_id, "", R"({(?s:.+)})", true,
            std::nullopt, nullptr, ctx.warn);
        std::string global_var =
            b_str_field(config, "globalVar").value_or("__DATA__");
        // re.escape(global_var) approximated: names are word chars.
        Value data = search_json(
            "window\\[[\"']" + global_var + "[\"']\\]\\s*=", webpage,
            global_var + " JSON", display_id, "", R"({(?s:.+)})", true,
            std::nullopt, nullptr, ctx.warn);
        std::optional<std::string> video_id;
        if (const Value* layout = b_path(data, {"page", "content", "video", "layout"})) {
            video_id = b_str(b_path(*layout, {"video", "id"}));
            if (!video_id) video_id = b_str_field(*layout, "videoid");
        }
        if (!video_id || video_id->empty()) {
            video_id = b_search_group_str(
                {R"(data-(?:track-)?video[_-]id(?:_code)?=["']*((?:vdka|VDKA)\d+))",
                 R"(\bvideoIdCode["']\s*:\s*["']((?:vdka|VDKA)\d+))"},
                webpage, "video ID", 1, SearchOpts{std::nullopt, true, false, false, ctx.warn});
        }
        if (!video_id) throw ExtractorError("Unable to extract video ID");
        const BGoSite& site_info = kBGoSites.at(site);
        std::string brand = site_info.brand;
        auto videos_resp = ctx.json(
            "http://api.contents.watchabc.go.com/vp2/ws/contents/3000/videos/" +
                brand + "/001/-1/-1/-1/" + *video_id + "/-1/-1.json",
            *video_id, true);
        const Value* videos =
            videos_resp ? b_get(*videos_resp, "video") : nullptr;
        if (!videos || !videos->is_array() || videos->as_array().empty()) {
            // report_drm upstream.
            throw ExtractorError("This video is DRM protected", true);
        }
        const Value& vd = videos->as_array()[0];
        std::string vid = b_str_field(vd, "id").value_or(*video_id);
        std::string title = b_str_field(vd, "title").value_or("");
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        const Value* assets = b_path(vd, {"assets", "asset"});
        for (const Value* asset : b_items(assets)) {
            auto asset_url = b_str_field(*asset, "value");
            if (!asset_url || asset_url->empty()) continue;
            auto format_id = b_str_field(*asset, "format");
            auto ext = determine_ext(*asset_url);
            if (ext && *ext == "m3u8") {
                std::vector<std::pair<std::string, std::vector<std::string>>> form = {
                    {"video_id", {vid}},
                    {"video_type", {b_str_field(vd, "type").value_or("")}},
                    {"brand", {brand}},
                    {"device", {"001"}},
                    {"app_name", {"webplayer-abc"}},
                };
                if (b_str_field(vd, "accesslevel") ==
                    std::optional<std::string>("1")) {
                    // AdobePass MVPD flow stubbed (see header).
                    std::string software_statement =
                        kBGoPlaceholderSoftwareStatement;
                    if (const Value* app = b_get(data, "app")) {
                        auto ss = b_str(b_path(*app, {"config", "features",
                                                      "auth", "softwareStatement"}));
                        if (!ss)
                            ss = b_str(b_path(*app, {"config", "tvAuth",
                                                     "SOFTWARE_STATEMENTS",
                                                     "PRODUCTION"}));
                        if (ss) software_statement = *ss;
                    }
                    (void)software_statement;  // would go to MVPD auth
                    std::string resource =
                        site_info.resource_id
                            ? site_info.resource_id
                            : b_go_mvpd_resource(site_info.provider_id, title, vid);
                    (void)resource;
                    form.push_back({"token", {kBGoPlaceholderMvpdAuth}});
                    form.push_back({"token_type", {"ap"}});
                    form.push_back({"adobe_requestor_id", {site_info.provider_id}});
                }
                // else _initialize_geo_bypass(US): not ported.
                auto post = urlencode_postdata(form);
                auto entitlement = download_json(
                    ctx.fetch,
                    "https://prod.gatekeeper.us-abc.symphony.edgedatg.go.com"
                    "/vp2/ws-secure/entitlement/2020/playmanifest_secure.json",
                    vid, std::nullopt, true,
                    std::string(post.begin(), post.end()), {}, {}, nullptr,
                    ctx.warn);
                if (!entitlement)
                    throw ExtractorError("Unable to download entitlement");
                std::vector<std::string> error_messages;
                const Value* errors = b_path(*entitlement, {"errors", "errors"});
                for (const Value* e : b_items(errors)) {
                    auto code = int_or_none(b_get(*e, "code") ? *b_get(*e, "code") : Value());
                    auto msg = b_str_field(*e, "message").value_or("");
                    if (code && *code == 1002)
                        throw GeoRestrictedError(msg, {"US"});
                    error_messages.push_back(msg);
                }
                if (!error_messages.empty()) {
                    std::string joined;
                    for (size_t i = 0; i < error_messages.size(); ++i) {
                        if (i) joined += ", ";
                        joined += error_messages[i];
                    }
                    throw ExtractorError("go said: " + joined, true);
                }
                auto session_key = b_str(b_path(
                    *entitlement, {"entitlement", "uplynkData", "sessionKey"}));
                if (!session_key)
                    throw ExtractorError("Unable to extract session key");
                std::string full_url = *asset_url + "?" + *session_key;
                M3u8Opts opts; opts.ext = "mp4";
                opts.m3u8_id = format_id.value_or("hls");
                opts.fatal = false;
                auto [fmts, subs] =
                    ctx.m3u8_formats_and_subtitles(full_url, vid, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
                subtitles = merge_subtitles({subs}, subtitles);
            } else {
                Value f = Value::object({});
                b_set_str(f, "format_id", format_id);
                f.set("url", Value(*asset_url));
                b_set_str(f, "ext", ext);
                static const std::regex source_re(R"((?:/mp4/source/|_source\.mp4))");
                static const std::regex res_re(R"(/(\d+)x(\d+)/)");
                std::smatch rm;
                if (std::regex_search(*asset_url, source_re)) {
                    f.set("format_id", Value((format_id ? *format_id + "-" : "") +
                                             "SOURCE"));
                    f.set("quality", Value(1));
                } else if (std::regex_search(*asset_url, rm, res_re)) {
                    long long w = std::stoll(rm[1].str());
                    long long h = std::stoll(rm[2].str());
                    f.set("format_id", Value(join_nonempty(
                        {format_id,
                         std::optional<std::string>(std::to_string(h) + "P")})));
                    f.set("width", Value(w));
                    f.set("height", Value(h));
                }
                formats.push_back(std::move(f));
            }
        }
        for (const Value* cc : b_items(b_path(vd, {"closedcaption", "src"}))) {
            auto cc_url = b_str_field(*cc, "value");
            if (!cc_url || cc_url->empty()) continue;
            auto ext = determine_ext(*cc_url);
            if (ext && *ext == "xml") ext = "ttml";
            Value s = Value::object({});
            s.set("url", Value(*cc_url));
            b_set_str(s, "ext", ext);
            b_add_sub(subtitles, b_str_field(*cc, "lang").value_or(""),
                      std::move(s));
        }
        std::vector<Value> thumbnails;
        for (const Value* t : b_items(b_path(vd, {"thumbnails", "thumbnail"}))) {
            auto turl = b_str_field(*t, "value");
            if (!turl || turl->empty()) continue;
            Value th = Value::object({});
            th.set("url", Value(*turl));
            b_set_ll(th, "width", int_or_none(b_get(*t, "width") ? *b_get(*t, "width") : Value()));
            b_set_ll(th, "height", int_or_none(b_get(*t, "height") ? *b_get(*t, "height") : Value()));
            thumbnails.push_back(std::move(th));
        }
        Value out = Value::object({});
        out.set("id", Value(vid));
        out.set("title", Value(title));
        auto desc = b_str_field(vd, "longdescription");
        if (!desc || desc->empty()) desc = b_str_field(vd, "description");
        b_set_str(out, "description", desc);
        const Value* dur = b_path(vd, {"duration", "value"});
        b_set_ll(out, "duration", int_or_none(dur ? *dur : Value(), 1000));
        const Value* rating = b_path(vd, {"tvrating", "rating"});
        if (rating)
            if (auto age = parse_age_limit(*rating)) out.set("age_limit", Value(*age));
        b_set_ll(out, "episode_number",
                 int_or_none(b_get(vd, "episodenumber") ? *b_get(vd, "episodenumber") : Value()));
        b_set_str(out, "series", b_str(b_path(vd, {"show", "title"})));
        const Value* season_num = b_path(vd, {"season", "num"});
        b_set_ll(out, "season_number", int_or_none(season_num ? *season_num : Value()));
        out.set("thumbnails", b_array_of(std::move(thumbnails)));
        out.set("formats", b_array_of(std::move(formats)));
        out.set("subtitles", std::move(subtitles));
        const Value* airdate = nullptr;
        if (const Value* airdates = b_path(vd, {"airdates", "airdate"}))
            if (airdates->is_array() && !airdates->as_array().empty())
                airdate = &airdates->as_array()[0];
        if (auto ad = b_str(airdate)) b_set_ll(out, "timestamp", unified_timestamp(*ad));
        return out;
    }
};

// ================= goplay.py =================
// IE_NAME 'play.tv' upstream; ie_key 'GoPlay' here. Login
// (_perform_login/AwsIdp Cognito SRP, pool/client id) not
// ported: _real_initialize's login-required raise is dropped
// and the API call carries a placeholder Bearer token.
// InvalidLoginException/AuthenticationException not ported.
const char* kBGoPlayPlaceholderIdToken = "PLACEHOLDER_GO_PLAY_ID_TOKEN";
// Placeholders for AwsIdp(pool_id, client_id) upstream.
const char* kBGoPlayPlaceholderPoolId = "PLACEHOLDER_COGNITO_POOL_ID";
const char* kBGoPlayPlaceholderClientId = "PLACEHOLDER_COGNITO_CLIENT_ID";

// Recursive get_first: first (key in {video,meta}, dict with
// path == url_path) value, depth-first. Upstream get_first
// walks traverse order; exact order may differ on duplicates.
const Value* b_goplay_find_meta(const Value& v, const std::string& path,
                                int depth) {
    if (depth > 64) return nullptr;
    if (v.is_object()) {
        for (const auto& [k, val] : v.as_object()) {
            if ((k == "video" || k == "meta") && val.is_object() &&
                b_str_field(val, "path") == std::optional<std::string>(path))
                return &val;
        }
        for (const auto& [k, val] : v.as_object())
            if (const Value* r = b_goplay_find_meta(val, path, depth + 1))
                return r;
    } else if (v.is_array()) {
        for (const auto& e : v.as_array())
            if (const Value* r = b_goplay_find_meta(e, path, depth + 1))
                return r;
    }
    return nullptr;
}
// traverse_obj(nextjs, (..., 'playlists', ..., {dict})):
// collect dict items of every 'playlists' list, capped.
void b_goplay_collect_playlists(const Value& v,
                                std::vector<const Value*>& out, int depth) {
    if (depth > 64 || out.size() >= 1000) return;
    if (v.is_object()) {
        for (const auto& [k, val] : v.as_object()) {
            if (k == "playlists")
                for (const Value* item : b_items(&val))
                    if (item->is_object()) out.push_back(item);
            b_goplay_collect_playlists(val, out, depth + 1);
        }
    } else if (v.is_array()) {
        for (const auto& e : v.as_array())
            b_goplay_collect_playlists(e, out, depth + 1);
    }
}
std::string b_url_path(const std::string& url) {
    size_t scheme = url.find("://");
    size_t start = scheme == std::string::npos ? 0 : url.find('/', scheme + 3);
    if (start == std::string::npos) return "/";
    size_t end = url.find_first_of("?#", start);
    return url.substr(start, end == std::string::npos ? end : end - start);
}

class GoPlayIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "GoPlay"; }
    std::string valid_url() const override {
        return R"(https?://(www\.)?play\.tv/video/([^/?#]+/[^/?#]+/|)(?P<id>[^/#]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        (void)kBGoPlayPlaceholderPoolId;
        (void)kBGoPlayPlaceholderClientId;
        auto display_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, display_id, true);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value nextjs = search_nextjs_v13_data(*webpage, display_id, true,
                                              ctx.warn);
        const Value* meta = b_goplay_find_meta(nextjs, b_url_path(url), 0);
        if (!meta) throw ExtractorError("Unable to extract video metadata");
        // meta['uuid'] KeyError guarded.
        std::string video_id = b_str_field(*meta, "uuid").value_or("");
        if (video_id.empty()) throw ExtractorError("Unable to extract video ID");
        Value out = Value::object({});
        b_set_str(out, "title", b_str_field(*meta, "title"));
        if (auto desc = b_str_field(*meta, "description")) {
            size_t a = desc->find_first_not_of(" \t\r\n");
            size_t b = desc->find_last_not_of(" \t\r\n");
            b_set_str(out, "description",
                      a == std::string::npos
                          ? std::optional<std::string>("")
                          : std::optional<std::string>(desc->substr(a, b - a + 1)));
        }
        if (b_str(b_path(*meta, {"program", "subtype"})) !=
            std::optional<std::string>("movie")) {
            std::vector<const Value*> seasons;
            b_goplay_collect_playlists(nextjs, seasons, 0);
            for (const Value* season_data : seasons) {
                const Value* episode_data = nullptr;
                for (const Value* v : b_items(b_get(*season_data, "videos")))
                    if (b_str_field(*v, "videoId") ==
                        std::optional<std::string>(video_id)) {
                        episode_data = v;
                        break;
                    }
                if (!episode_data) continue;
                auto season_number = int_or_none(
                    b_get(*season_data, "season") ? *b_get(*season_data, "season")
                                                  : Value());
                b_set_str(out, "episode", b_str_field(*episode_data, "episodeTitle"));
                b_set_ll(out, "episode_number",
                         int_or_none(b_get(*episode_data, "episodeNumber")
                                         ? *b_get(*episode_data, "episodeNumber")
                                         : Value()));
                b_set_ll(out, "season_number", season_number);
                // _search_regex('^(.+)? - S<n> - ', title, default=None)
                if (season_number)
                    if (auto t = b_str_field(out, "title")) {
                        std::regex re("^(.+)? - S" +
                                      std::to_string(*season_number) + " - ");
                        std::smatch mm;
                        if (std::regex_search(*t, mm, re) && mm[1].matched)
                            out.set("series", Value(mm[1].str()));
                    }
                break;
            }
        }
        auto api = ctx.json(
            "https://api.play.tv/web/v1/videos/long-form/" + video_id, video_id,
            true, std::nullopt, {},
            {{"Authorization",
              std::string("Bearer ") + kBGoPlayPlaceholderIdToken}});
        // geo_verification_headers not ported.
        if (!api) throw ExtractorError("Unable to download video API");
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        if (b_get(*api, "manifestUrls")) {
            auto hls = b_str(b_path(*api, {"manifestUrls", "hls"}));
            if (!hls) throw ExtractorError("Unable to extract HLS manifest");
            M3u8Opts opts; opts.ext = "mp4"; opts.m3u8_id = "HLS";
            auto [fmts, subs] =
                ctx.m3u8_formats_and_subtitles(*hls, video_id, opts);
            formats = std::move(fmts);
            subtitles = std::move(subs);
        } else {
            if (!b_get(*api, "ssai"))
                throw ExtractorError("expecting Google SSAI stream", true);
            auto csid = b_str(b_path(*api, {"ssai", "contentSourceID"}));
            auto svid = b_str(b_path(*api, {"ssai", "videoID"}));
            if (!csid || !svid)
                throw ExtractorError("Unable to extract SSAI IDs");
            auto dai = download_json(
                ctx.fetch,
                "https://dai.google.com/ondemand/dash/content/" + *csid +
                    "/vid/" + *svid + "/streams",
                video_id, std::nullopt, true,
                std::string("{\"api-key\":\"null\"}"),
                {{"content-type", "application/json"}}, {}, nullptr, ctx.warn);
            auto manifest = dai ? b_str_field(*dai, "stream_manifest")
                                : std::nullopt;
            if (!manifest) throw ExtractorError("Unable to extract DAI manifest");
            ManifestDeps deps = ctx.manifest_deps();
            auto periods = extract_mpd_periods(ctx.fetch, *manifest, video_id,
                                               deps);
            std::vector<MpdPeriod> kept;
            for (auto& p : periods)
                if (p.id.find("-ad-") == std::string::npos)
                    kept.push_back(std::move(p));
            auto [fmts, subs] = merge_mpd_periods(kept, ctx.warn);
            formats = std::move(fmts);
            subtitles = std::move(subs);
        }
        out.set("id", Value(video_id));
        out.set("formats", b_array_of(std::move(formats)));
        out.set("subtitles", std::move(subtitles));
        return out;
    }
};

// ================= rtp.py =================
// Guest auth token fetched upstream with a hardcoded
// rtp-play-auth-hash; placeholder here (fill from rtp.py).
const char* kBRtpPlaceholderAuthHash = "PLACEHOLDER_RTP_PLAY_AUTH_HASH";
const char* kBRtpUserAgent =
    "rtpplay/2.0.66 (pt.rtp.rtpplay; build:2066; iOS 15.8.3) Alamofire/5.9.1";

class RTPIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "RTP"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?rtp\.pt/play/(?:[^/#?]+/)?(?P<program_id>p\d+)/(?P<episode_id>e\d+)(?:/[^/#?]+/(?P<asset_id>\d+))?)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto [groups, pos] = match_valid_url(url);
        std::string program_id = groups["program_id"];
        std::string episode_id = groups["episode_id"];
        std::optional<std::string> asset_id;
        if (groups.count("asset_id") && !groups["asset_id"].empty())
            asset_id = groups["asset_id"];
        auto from_api = extract_from_api(program_id, episode_id, asset_id, ctx);
        if (from_api) return *from_api;
        return extract_from_html(url, program_id, episode_id, asset_id, ctx);
    }

private:
    static std::optional<std::string> fetch_auth_token(ExtractContext& ctx) {
        // Class-level _AUTH_TOKEN cache upstream; not cached here
        // (stateless extractor), token refetched per extract.
        auto resp = ctx.json(
            "https://rtpplayapi.rtp.pt/play/api/2/token-manager", std::nullopt,
            false, std::nullopt, {},
            {{"Accept", "*/*"},
             {"rtp-play-auth", "RTPPLAY_MOBILE_IOS"},
             {"rtp-play-auth-hash", kBRtpPlaceholderAuthHash},
             {"rtp-play-auth-timestamp", "2145973229682"},
             {"User-Agent", kBRtpUserAgent}});
        if (!resp) return std::nullopt;
        return b_str(b_path(*resp, {"token", "token"}));
    }
    static std::optional<std::string> cleanup_media_url(const std::string& url) {
        // netloc == streaming-ondemand.rtp.pt -> None
        size_t scheme = url.find("://");
        std::string rest = scheme == std::string::npos
                               ? url
                               : url.substr(scheme + 3);
        std::string netloc = rest.substr(0, rest.find_first_of("/?#"));
        if (netloc == "streaming-ondemand.rtp.pt") return std::nullopt;
        std::string out = url;
        auto replace_all = [](std::string s, const std::string& from,
                              const std::string& to) {
            size_t p = 0;
            while ((p = s.find(from, p)) != std::string::npos) {
                s.replace(p, from.size(), to);
                p += to.size();
            }
            return s;
        };
        out = replace_all(out, "/drm-fps/", "/hls/");
        out = replace_all(out, "/drm-dash/", "/dash/");
        return out;
    }
    static std::pair<std::vector<Value>, Value> extract_formats(
        const std::vector<std::string>& media_urls,
        const std::string& display_id, ExtractContext& ctx) {
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        // Upstream iterates a set() of cleaned urls; std::set
        // dedups and sorts (order deviation, deterministic).
        std::set<std::string> cleaned;
        for (const auto& u : media_urls)
            if (auto c = cleanup_media_url(u)) cleaned.insert(*c);
        for (const auto& media_url : cleaned) {
            auto ext = determine_ext(media_url);
            if (ext && *ext == "m3u8") {
                M3u8Opts opts; opts.m3u8_id = "hls"; opts.fatal = false;
                auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                    media_url, display_id, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
                subtitles = merge_subtitles({subs}, subtitles);
            } else if (ext && *ext == "mpd") {
                ManifestOpts opts; opts.mpd_id = "dash"; opts.fatal = false;
                auto [fmts, subs] = ctx.mpd_formats_and_subtitles(
                    media_url, display_id, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
                subtitles = merge_subtitles({subs}, subtitles);
            } else {
                Value f = Value::object({});
                f.set("url", Value(media_url));
                f.set("format_id", Value("http"));
                formats.push_back(std::move(f));
            }
        }
        return {formats, subtitles};
    }
    static Value extract_asset(const Value& asset_data,
                               const std::string& episode_id,
                               const Value& episode_info,
                               bool archive_compat, ExtractContext& ctx) {
        std::string asset_id = b_str_field(asset_data, "asset_id").value_or("");
        const Value* asset_urls = b_get(asset_data, "asset_url");
        std::vector<std::string> media_urls;
        if (asset_urls && asset_urls->is_object()) {
            for (const char* k : {"hls", "dash"})
                if (auto u = b_str(b_path(*asset_urls, {k, "stream_url"})))
                    if (url_or_none(*u)) media_urls.push_back(*u);
            for (const char* k : {"url_hls", "url_dash"})
                if (auto u = b_str(b_path(*asset_urls, {"multibitrate", k})))
                    if (url_or_none(*u)) media_urls.push_back(*u);
        }
        auto [formats, subtitles] = extract_formats(media_urls, asset_id, ctx);
        if (asset_urls)
            for (const Value* sub :
                 b_items(b_path(*asset_urls, {"subtitles", "vtt_list"}))) {
                auto file = b_str_field(*sub, "file");
                if (!file || !url_or_none(*file)) continue;
                Value s = Value::object({});
                s.set("url", Value(*file));
                b_set_str(s, "name", b_str_field(*sub, "language"));
                b_add_sub(subtitles, b_str_field(*sub, "code").value_or("pt"),
                          std::move(s));
            }
        Value out = episode_info.deep_copy();
        out.set("id", Value(asset_id));
        out.set("episode_id", Value(episode_id));
        if (archive_compat) {
            Value old = Value::array({});
            old.as_array().push_back(Value("rtp " + episode_id));
            out.set("_old_archive_ids", std::move(old));
        }
        out.set("formats", b_array_of(std::move(formats)));
        out.set("subtitles", std::move(subtitles));
        if (auto t = b_str_field(asset_data, "asset_thumbnail"))
            b_set_str(out, "thumbnail", url_or_none(*t));
        if (const Value* d = b_get(asset_data, "asset_duration"))
            if (auto dur = parse_duration(*d)) out.set("duration", Value(*dur));
        if (auto w = b_str(b_path(asset_data, {"web", "url"})))
            b_set_str(out, "webpage_url", url_or_none(*w));
        return out;
    }
    static void warn_fallback(ExtractContext& ctx, const std::string& what) {
        if (ctx.warn)
            ctx.warn(what + " not found in API response; falling back to "
                            "web extraction");
    }
    static std::optional<Value> extract_from_api(
        const std::string& program_id, const std::string& episode_id,
        const std::optional<std::string>& asset_id, ExtractContext& ctx) {
        auto auth_token = fetch_auth_token(ctx);
        if (!auth_token) {
            warn_fallback(ctx, "Auth token");
            return std::nullopt;
        }
        auto resp = ctx.json(
            "https://www.rtp.pt/play/api/1/get-episode/" +
                program_id.substr(1) + "/" + episode_id.substr(1),
            asset_id.value_or(episode_id), false, std::nullopt,
            {{"include_assets", "true"}, {"include_webparams", "true"}},
            {{"Accept", "*/*"},
             {"Authorization", "Bearer " + *auth_token},
             {"User-Agent", kBRtpUserAgent}});
        const Value* episode_data = resp ? b_get(*resp, "result") : nullptr;
        if (!episode_data || !episode_data->is_object() ||
            episode_data->as_object().empty()) {
            warn_fallback(ctx, "Episode data");
            return std::nullopt;
        }
        Value episode_info = Value::object({});
        episode_info.set("id", Value(episode_id));
        episode_info.set("episode_id", Value(episode_id));
        episode_info.set("series_id", Value(program_id));
        if (const Value* ep = b_get(*episode_data, "episode")) {
            auto first_str = [&](std::initializer_list<const char*> keys) {
                for (const char* k : keys) {
                    auto s = b_str_field(*ep, k);
                    if (s && !s->empty()) return s;
                }
                return std::optional<std::string>();
            };
            b_set_str(episode_info, "title",
                      first_str({"episode_title", "program_title"}));
            b_set_str(episode_info, "alt_title", first_str({"episode_subtitle"}));
            b_set_str(episode_info, "description",
                      first_str({"episode_description", "episode_summary"}));
            if (auto d = b_str_field(*ep, "episode_air_date"))
                b_set_ll(episode_info, "timestamp", parse_iso8601(*d, ' '));
            if (auto d = b_str_field(*ep, "episode_lastchanged"))
                b_set_ll(episode_info, "modified_timestamp",
                         parse_iso8601(*d, ' '));
            if (const Value* d = b_get(*ep, "episode_duration_complete"))
                if (auto dur = parse_duration(*d))
                    episode_info.set("duration", Value(*dur));
            b_set_str(episode_info, "episode", first_str({"episode_title"}));
            b_set_ll(episode_info, "episode_number",
                     int_or_none(b_get(*ep, "episode_number")
                                     ? *b_get(*ep, "episode_number") : Value()));
            b_set_str(episode_info, "season", first_str({"program_season"}));
            b_set_str(episode_info, "series", first_str({"program_title"}));
        }
        std::vector<const Value*> assets;
        for (const Value* a : b_items(b_get(*episode_data, "assets")))
            if (b_truthy(b_get(*a, "asset_id"))) assets.push_back(a);
        if (assets.empty()) {
            warn_fallback(ctx, "Asset IDs");
            return std::nullopt;
        }
        if (asset_id) {
            for (const Value* a : assets)
                if (b_str_field(*a, "asset_id") == asset_id)
                    return extract_asset(*a, episode_id, episode_info, false, ctx);
            warn_fallback(ctx, "Asset " + *asset_id);
            return std::nullopt;
        }
        if (assets.size() > 1 &&
            yes_playlist(ctx.params, episode_id,
                         b_str_field(*assets[0], "asset_id"), Value(),
                         "multi-part episode", "individual part", ctx.screen)) {
            // Eager entries, capped (upstream lazy generator).
            std::vector<Value> entries;
            for (size_t i = 0; i < assets.size() && i < 100; ++i)
                entries.push_back(extract_asset(*assets[i], episode_id,
                                                episode_info, i == 0, ctx));
            Value extra = episode_info.deep_copy();
            return playlist_result(b_array_of(std::move(entries)), episode_id,
                                   b_str_field(episode_info, "title"),
                                   std::nullopt, false, extra);
        }
        return extract_asset(*assets[0], episode_id, episode_info, true, ctx);
    }
    // atob(decodeURIComponent([...].join(""))) unobfuscation.
    static std::string unobfuscate(const std::string& data) {
        static const std::regex re(
            R"(atob\s*\(\s*decodeURIComponent\s*\(\s*(\[[0-9A-Za-z%,'"]*\])\s*\.join\(\s*(?:""|'')\s*\)\s*\)\s*\))");
        std::string out;
        size_t last = 0;
        for (std::sregex_iterator it(data.begin(), data.end(), re), end;
             it != end; ++it) {
            auto m = *it;
            out += data.substr(last, m.position() - last);
            auto arr = parse_json_ie(m[1].str(), std::nullopt, nullptr, false);
            std::string joined;
            if (arr)
                for (const Value* e : b_items(&*arr))
                    if (auto s = b_str(e)) joined += *s;
            std::string decoded;
            try {
                decoded = base64_decode_str(url_unquote(joined));
            } catch (...) {
                decoded = "";
            }
            // json.dumps(decoded) approx: quote + escape.
            std::string quoted = "\"";
            for (char c : decoded) {
                if (c == '"' || c == '\\') quoted += '\\';
                quoted += c;
            }
            quoted += "\"";
            out += quoted;
            last = m.position() + m.length();
        }
        out += data.substr(last);
        return out;
    }
    static void collect_strings(const Value& v,
                                std::vector<std::string>& out, int depth) {
        if (depth > 16 || out.size() >= 100) return;
        if (v.is_string()) out.push_back(v.as_string());
        else if (v.is_array())
            for (const auto& e : v.as_array()) collect_strings(e, out, depth + 1);
        else if (v.is_object())
            for (const auto& [k, val] : v.as_object())
                collect_strings(val, out, depth + 1);
    }
    static Value extract_from_html(const std::string& url,
                                   const std::string& program_id,
                                   const std::string& episode_id,
                                   std::optional<std::string> asset_id,
                                   ExtractContext& ctx) {
        auto webpage = ctx.webpage(url, asset_id.value_or(episode_id), true);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        bool archive_compat = false;
        if (!asset_id) {
            asset_id = b_search_group_str(
                {R"RE(\basset_id\s*:\s*"(\d+)")RE"}, webpage, "asset ID", 1,
                SearchOpts{std::nullopt, true, false, false, ctx.warn});
            archive_compat = true;
        }
        if (!asset_id) throw ExtractorError("Unable to extract asset ID");
        // Last var f= / RTPPlayer({file: match only (upstream [-1]).
        auto matches = findall_regex(
            R"((?:var\s+f\s*=|RTPPlayer\(\{[^}]+file:)\s*({[^}]+}|"[^"]+"))",
            *webpage);
        std::vector<std::string> media_urls;
        if (!matches.empty()) {
            std::string raw = matches.back().size() > 1 ? matches.back()[1] : "";
            std::string cleaned = unobfuscate(raw);
            auto parsed = parse_json_ie(
                cleaned, *asset_id,
                [](const std::string& s) { return js_to_json(s); }, false);
            if (parsed) {
                if (parsed->is_string()) {
                    auto inner = parse_json_ie(parsed->as_string(), *asset_id,
                                               nullptr, false);
                    if (inner) collect_strings(*inner, media_urls, 0);
                    else media_urls.push_back(parsed->as_string());
                } else {
                    collect_strings(*parsed, media_urls, 0);
                }
            }
        }
        // traverse_obj(..., {url_or_none}) filter.
        std::vector<std::string> valid_urls;
        for (const auto& u : media_urls)
            if (url_or_none(u)) valid_urls.push_back(u);
        auto [formats, subtitles] = extract_formats(valid_urls, *asset_id, ctx);
        Value out = Value::object({});
        out.set("id", Value(*asset_id));
        out.set("episode_id", Value(episode_id));
        out.set("series_id", Value(program_id));
        out.set("formats", b_array_of(std::move(formats)));
        out.set("subtitles", std::move(subtitles));
        SearchOpts meta_opts;
        meta_opts.default_value = Value();
        meta_opts.warn = ctx.warn;
        b_set_str(out, "description",
                  html_search_meta({"og:description", "twitter:description"},
                                   *webpage, std::nullopt, meta_opts));
        b_set_str(out, "thumbnail",
                  html_search_meta({"og:image", "twitter:image"}, *webpage,
                                   std::nullopt, meta_opts));
        // _search_json_ld simplified: description/thumbnail/
        // timestamp from the first ld+json block (full json_ld
        // mapping not in tree; og: tags above win for title).
        {
            auto ld = b_search_group_str(
                {R"RE(<script[^>]+type=["']application/ld\+json["'][^>]*>(.+?)</script>)RE"},
                webpage, "JSON-LD", 1,
                SearchOpts{Value(), false, true, false, ctx.warn});
            if (ld && !ld->empty()) {
                auto parsed = parse_json_ie(*ld, *asset_id, nullptr, false);
                if (parsed && parsed->is_object()) {
                    if (!out.find("description"))
                        b_set_str(out, "description",
                                  b_str_field(*parsed, "description"));
                    if (!out.find("thumbnail")) {
                        auto img = b_str_field(*parsed, "thumbnailUrl");
                        if (!img) img = b_str_field(*parsed, "image");
                        b_set_str(out, "thumbnail", img);
                    }
                    if (auto d = b_str_field(*parsed, "uploadDate"))
                        b_set_ll(out, "timestamp", parse_iso8601(*d));
                }
            }
        }
        b_set_str(out, "title",
                  html_search_meta({"og:title", "twitter:title"}, *webpage,
                                   std::nullopt, meta_opts));
        if (archive_compat) {
            Value old = Value::array({});
            old.as_array().push_back(Value("rtp " + episode_id));
            out.set("_old_archive_ids", std::move(old));
        }
        return out;
    }
};

}  // namespace

void register_batch6_b_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Order not load-bearing (see header); do not sort by ie_key.
    out.push_back(std::make_shared<AMPIE>());
    out.push_back(std::make_shared<AnvatoIE>());
    out.push_back(std::make_shared<AWSIE>());
    out.push_back(std::make_shared<GoIE>());
    out.push_back(std::make_shared<GoPlayIE>());
    out.push_back(std::make_shared<RTPIE>());
}

}  // namespace ytdlp

// Site extractors, name-based batch6 (draft part C): common.py
// UnsupportedURLIE only + naver.py (NaverIE) + reddit.py
// (RedditIE) + slideslive.py (SlidesLiveIE). See
// extractor_base.hpp and the batch5 group file
// (extractors_douyutv_francetv_mediaset_onet_patreon_pbs_
// peertube_pinterest_pluralsight_radiko_redbee.cpp) for the
// conventions. Deviations from Python are noted inline and in
// the header blocks below. All network access goes through the
// injected fetcher; tests serve canned fixtures only, no real
// site is contacted.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the
// batch6 group file inside `namespace ytdlp { namespace { ... } }`
// and declaring register_batch6_c_extractors() in the group
// header -- EXCEPT UnsupportedURL, which must NOT stay wherever
// part C lands in the group order (see the load-bearing warning
// below). It includes only public helper headers; no core/shared
// files were edited for this draft. Helper names are c_-prefixed
// to avoid collisions with the other batch6 parts.
//
// Classes (4 registered):
//   naver.py:      Naver       (ie_key "naver", upstream IE_NAME;
//                               NOT the class-name convention)
//   reddit.py:     Reddit
//   slideslive.py: SlidesLive  (satisfies the existing group4
//                               VideoKenPlayer url_result hint
//                               "SlidesLive")
//   common.py:     UnsupportedURL (registered LAST, see below)
//
// EXCLUDED from this part (per assignment, do not implement):
//   caracoltv.py CaracolTvPlayIE -- already ported in group19 as
//     C++ CaracolTV with ie_key "CaracolTvPlay"; a second copy
//     here would be a duplicate registration.
//   daum.py DaumListIE -- a base class with no _VALID_URL of its
//     own; its subclasses DaumPlaylist/DaumUser are already in
//     group20. Plain-struct note only: nothing to register, and
//     no DaumList struct is needed by any class in this part.
//
// Registration order IS load-bearing, entirely because of
// UnsupportedURL:
//   Naver, Reddit, SlidesLive, UnsupportedURL
// Naver/Reddit/SlidesLive are pairwise disjoint (m.naver.com
// shorts vs reddit(media).com comments vs slideslive.com/<id>;
// proven in the oracle). UnsupportedURL's _VALID_URL is '.*',
// which matches EVERY URL, so it must be the very last
// extractor in the whole registry -- after Generic (not yet
// ported in this tree; no GenericIE class exists, only
// url_result hints) and after every other group. Upstream
// achieves this two ways: _ENABLED=False keeps it out of the
// default extractor list, and YoutubeDL.add_default_info_
// extractors() additionally parks an instance under the 'end'
// key so an explicit allowed_extractors ending in 'end' gets
// it last. The C++ core has NO enabled flag: InfoExtractor has
// only working() (extractor_base.hpp), find_extractor() and
// YoutubeDL::extract_info() both dispatch to the FIRST
// suitable() extractor, and working() is only consulted to
// print a "marked as broken" warning in extract_info -- it
// never skips. There is also no allowed_extractors filtering
// of the registry (the param is only read to phrase the
// no-suitable-extractor error). So in this port registration
// position is the ONLY thing keeping UnsupportedURL from
// swallowing all dispatch. INTEGRATION WARNING: register it
// after Generic/last overall, never sort the registry by
// ie_key, and make manifest generation preserve order; if it
// lands anywhere else, every URL after it becomes
// "Unsupported URL". working()=false below is the closest
// available mapping of _ENABLED=False (deviation: upstream
// _WORKING is True; the false here only buys the broken-site
// warning if it ever does dispatch, it does not prevent
// dispatch). The pattern is kept verbatim '.*' rather than
// emptied (which suitable() treats as never-matching): with
// last-place registration '.*' is exactly upstream's 'end'
// semantics -- unmatched URLs raise UnsupportedError(url),
// same as extract_url()'s no-match path -- and explicit
// ie_key lookup of "UnsupportedURL" keeps working. An empty
// pattern would be safer against misplacement but would break
// suitable()/explicit-extraction fidelity; position, not the
// pattern, is the safeguard, as upstream.
//
// Secrets: none. reddit.py has no client id/secret (checked:
// anonymous .json API only), naver/slideslive have no key
// material; nothing is placeholdered. Login/cookie/OAuth is
// not ported anywhere (Reddit's session setup, see its header).
// _EMBED_REGEX / _extract_embed_urls is not ported (only
// SlidesLive defines _extract_embed_urls upstream; naver and
// reddit define neither). Null-valued keys Python would emit
// are dropped throughout (null-drop convention); always-present
// upstream keys (formats, thumbnails, chapters, subtitles,
// is_live, entries, ...) stay. Lazy upstream iteration
// (SlidesLive video-slide entries) is eager here with a cap.
//
// Fetcher limits: the injected fetcher carries url / video_id /
// data / query / headers and returns body + final_url, but has
// no HTTP status, method, response headers or cookies.
// Consequences are noted at each site (Reddit expected_status
// and cookie session; SlidesLive redirect handling uses
// final_url, which the fetcher does carry).
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH6_C_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch6_draft_c.cpp batch6_draft_c_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o ./test_batch6_c_bin
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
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
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <map>
#include <memory>
#include <optional>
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
// Copy verbatim, dropping null (null-drop convention).
void c_set_value(Value& out, const char* key, const Value* v) {
    if (v && !v->is_null()) out.set(key, v->deep_copy());
}
void c_set_str(Value& out, const char* key,
               const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void c_set_ll(Value& out, const char* key,
              const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
void c_set_double(Value& out, const char* key,
                  const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
// traverse_obj(parent, (k1, k2, ...)): nullptr when any step is
// missing or not a dict.
const Value* c_path(const Value& parent,
                    std::initializer_list<const char*> keys) {
    const Value* cur = &parent;
    for (const char* key : keys) {
        cur = c_get(*cur, key);
        if (!cur) return nullptr;
    }
    return cur;
}
// Elements traverse_obj's `...` step would yield: list items, or
// dict values in insertion order; anything else yields nothing.
std::vector<const Value*> c_items(const Value* v) {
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
// Python int_or_none(d.get(key)) / float_or_none(d.get(key)).
std::optional<long long> c_int_field(const Value& parent,
                                     const char* key,
                                     double scale = 1) {
    const Value* v = c_get(parent, key);
    if (!v) return std::nullopt;
    return int_or_none(*v, scale);
}
std::optional<double> c_float_field(const Value& parent,
                                    const char* key,
                                    double scale = 1) {
    const Value* v = c_get(parent, key);
    if (!v) return std::nullopt;
    return float_or_none(*v, scale);
}
// traverse_obj(..., ('key', {str})): Python str(v) for a JSON
// scalar; dict/list would repr() upstream and are skipped here
// (crash guard), as is a missing/null value.
std::optional<std::string> c_str_field(const Value& parent,
                                       const char* key) {
    const Value* v = c_get(parent, key);
    if (!v || v->is_null() || v->is_array() || v->is_object())
        return std::nullopt;
    if (v->is_string()) return v->as_string();
    return str_or_none(*v);  // True -> 'True', 42 -> '42', ...
}
// String-only field (no str() coercion).
std::optional<std::string> c_string_field(const Value& parent,
                                          const char* key) {
    const Value* v = c_get(parent, key);
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
// Python str(v) for f-string interpolation of a JSON scalar.
std::string c_py_str(const Value* v) {
    if (!v || v->is_null()) return "None";
    if (v->is_string()) return v->as_string();
    if (auto s = str_or_none(*v)) return *s;
    return "None";
}
std::string c_lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
std::string c_strip(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}
bool c_contains(const std::string& s, const char* sub) {
    return s.find(sub) != std::string::npos;
}
// Python get_param(name) truthiness via ctx.params.
bool c_param_truthy(ExtractContext& ctx, const char* key) {
    const Value* v = ctx.params.find(key);
    return v && v->truthy();
}
// Python raise_no_formats(msg, expected=True, video_id): warns
// and returns true (caller returns the metadata-only dict) when
// ignore_no_formats_error / wait_for_video is set, else throws.
bool c_raise_no_formats(ExtractContext& ctx, const std::string& msg,
                        const std::string& video_id) {
    if (c_param_truthy(ctx, "ignore_no_formats_error") ||
        c_param_truthy(ctx, "wait_for_video")) {
        if (ctx.warn) ctx.warn(msg);
        return true;
    }
    throw ExtractorError(msg, true, "", video_id);
}
// urllib.parse.urlparse(url).netloc / .path (no userinfo/port
// stripping: netloc is verbatim, as upstream compares it).
std::pair<std::string, std::string> c_url_host_path(
    const std::string& url) {
    // urlparse: no scheme -> empty netloc, whole string is path;
    // protocol-relative '//host/path' -> netloc is host.
    size_t scheme = url.find("://");
    size_t host_begin;
    if (scheme != std::string::npos) {
        host_begin = scheme + 3;
    } else if (url.rfind("//", 0) == 0) {
        host_begin = 2;
    } else {
        std::string path = url;
        size_t cut = path.find_first_of("?#");
        if (cut != std::string::npos) path = path.substr(0, cut);
        return {"", path};
    }
    size_t path_begin = url.find('/', host_begin);
    if (path_begin == std::string::npos)
        return {url.substr(host_begin), ""};
    std::string path = url.substr(path_begin);
    size_t cut = path.find_first_of("?#");
    if (cut != std::string::npos) path = path.substr(0, cut);
    return {url.substr(host_begin, path_begin - host_begin), path};
}
Value c_formats_value(std::vector<Value>&& formats) {
    Value out = Value::array({});
    for (Value& f : formats)
        out.as_array().push_back(std::move(f));
    return out;
}

// Boilerplate for the common one-class-per-file extractors
// (group20 style). UnsupportedURL below is explicit because
// working() cannot be declared inside IE_CLASS.
#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {
#define IE_END } };

// ===== naver.py =====
// Deviations from Python (also noted inline):
//  - ie_key is "naver" (upstream IE_NAME), per assignment; the
//    _old_archive_ids prefix is therefore "naver <contentId>",
//    matching upstream make_archive_id(self, x).
//  - Title/description length limits are byte-based here
//    (limit_length), code-point-based upstream; multibyte
//    titles can be truncated earlier. Same for reddit.
//  - Null keys dropped: title/channel*/description/duration/
//    thumbnail/timestamp/view_count/comment_count/like_count/
//    _old_archive_ids and format protocol/asr/fps/height/tbr/
//    width/vcodec/acodec/... when None upstream. Always
//    present: id, formats. channel_is_verified is present
//    (true OR false) whenever profile.official is present,
//    as upstream ({bool} keeps False).
//  - Python crashes become ExtractorError/skip: card payload
//    without body.card.content dict yields empty metadata
//    (traverse_obj upstream yields {} / [] there too);
//    non-scalar {str} fields are dropped instead of repr()d;
//    a representation whose BaseURL/@nvod:m3u is not a string
//    is treated as missing.

const std::map<std::string, std::string>& c_naver_service_types() {
    static const std::map<std::string, std::string> m = {
        {"BLOG", "BLOG"},           {"CHZZK", "CHZZK"},
        {"CLIP", "CLIP"},           {"ENTER", "ENTER"},
        {"KNOWLEDGE", "KNOWLEDGE"}, {"KNOWLEDGE_PLUS", "KNOWLEDGE_PLUS"},
        {"MOMENT", "BLOG"},         {"MYPLACE", "MY_PLACE"},
        {"MY_PLACE", "MY_PLACE"},   {"NAVER_TV", "NAVER_TV"},
        {"NEWS", "NEWS"},           {"NOW", "NAVER_TV"},
        {"NTV", "NAVER_TV"},        {"SHOPPING", "SHOPPING"},
        {"SHOPPINGLIVE", "SHOPPING"}, {"SPORTS", "SPORTS"},
    };
    return m;
}

// traverse_obj(content, ('vod','playback','MPD',...,'Period',...,
// 'AdaptationSet',...,'Representation',...,{dict})): recursive
// walk where "..." expands list items / dict values.
void c_naver_collect(const Value* node,
                     const std::vector<const char*>& path, size_t at,
                     std::vector<const Value*>& out) {
    if (!node) return;
    if (at == path.size()) {
        if (node->is_object()) out.push_back(node);
        return;
    }
    if (std::string(path[at]) == "...") {
        for (const Value* item : c_items(node))
            c_naver_collect(item, path, at + 1, out);
    } else {
        c_naver_collect(c_get(*node, path[at]), path, at + 1, out);
    }
}

// Python: NaverIE._extract_formats.
Value c_naver_formats(ExtractContext& ctx, const Value& content,
                      const std::string& video_id) {
    std::vector<const Value*> representations;
    c_naver_collect(&content,
                    {"vod", "playback", "MPD", "...", "Period", "...",
                     "AdaptationSet", "...", "Representation", "..."},
                    0, representations);
    std::vector<Value> formats;
    bool warned = false;
    for (const Value* rep : representations) {
        ParseCodecsResult codecs;
        if (auto cs = c_string_field(*rep, "@codecs"))
            codecs = parse_codecs(*cs);
        std::optional<std::string> source_url;
        if (const Value* base = c_get(*rep, "BaseURL")) {
            std::vector<const Value*> items = c_items(base);
            if (!items.empty() && items[0]->is_string())
                source_url = url_or_none(items[0]->as_string());
            else if (base->is_string())
                source_url = url_or_none(base->as_string());
        }
        std::string ext = source_url
                              ? determine_ext(*source_url).value_or(
                                    "unknown_video")
                              : "unknown_video";
        std::string prefix;
        std::optional<std::string> protocol;
        if (ext == "mp4" || ext == "m4v" || ext == "m4a") {
            prefix = "http";
            if (ext == "m4v") ext = "mp4";
        } else if (auto m3u = c_string_field(*rep, "@nvod:m3u");
                   m3u && (source_url = url_or_none(*m3u))) {
            prefix = "hls";
            protocol = "m3u8_native";
            // Python parse_codecs fills vcodec='none' when only
            // audio/subtitle codecs are present; the C++ helper
            // leaves it nullopt, so apply the default here.
            ext = (codecs.present && !codecs.vcodec) ? "m4a" : "mp4";
        } else {
            // report_warning(..., only_once=True)
            if (!warned && ctx.warn) {
                ctx.warn("Skipping formats with missing or "
                         "unsupported URLs");
                warned = true;
            }
            continue;
        }
        Value fmt = Value::object({});
        fmt.set("ext", Value(ext));
        std::optional<std::string> rep_id;
        if (const Value* id = c_get(*rep, "@id");
            id && !id->is_null() && !id->is_array() && !id->is_object())
            rep_id = c_py_str(id);
        fmt.set("format_id",
                Value(join_nonempty({prefix, rep_id}, "-")));
        c_set_str(fmt, "protocol", protocol);
        fmt.set("url", Value(source_url.value_or("")));
        if (codecs.present || codecs.two_unknown) {
            // Python: {'vcodec': vcodec or 'none', 'acodec':
            // acodec or 'none', ...}; C++ helper leaves nullopt.
            c_set_str(fmt, "vcodec",
                      codecs.vcodec.value_or("none"));
            c_set_str(fmt, "acodec",
                      codecs.acodec.value_or("none"));
            c_set_str(fmt, "scodec", codecs.scodec);
            c_set_str(fmt, "dynamic_range", codecs.dynamic_range);
        }
        c_set_ll(fmt, "asr", c_int_field(*rep, "@audioSamplingRate"));
        c_set_double(fmt, "fps", c_float_field(*rep, "@frameRate"));
        c_set_ll(fmt, "height", c_int_field(*rep, "@height"));
        c_set_double(fmt, "tbr",
                     c_float_field(*rep, "@bandwidth", 1000));
        c_set_ll(fmt, "width", c_int_field(*rep, "@width"));
        formats.push_back(std::move(fmt));
    }
    Value out = c_formats_value(std::move(formats));
    remove_duplicate_formats(out);
    return out;
}

IE_CLASS(NaverIE, "naver",
         R"RE(https?://m\.naver\.com/shorts(?:/oembed)?/?\?(?:[^#]+&)?seedMediaId=(?P<id>[0-9A-Fa-f]+)(?:[&#]|$))RE")
    std::string video_id = match_id(url).value_or("");
    QueryParams query = parse_qs(url);
    std::optional<std::string> service_type;
    if (const auto* values = query.get("serviceType");
        values && !values->empty()) {
        auto it = c_naver_service_types().find(values->back());
        if (it != c_naver_service_types().end())
            service_type = it->second;
    }
    if (!service_type)
        throw ExtractorError("Missing or unsupported serviceType",
                             query.get("serviceType") == nullptr, "",
                             video_id);
    auto card = ctx.json(
        "https://creatorhub-api.naver.com/api/v9.0/clipviewer/card",
        video_id, true, std::nullopt,
        {{"seedMediaId", video_id}, {"serviceType", *service_type}});
    Value empty = Value::object({});
    const Value* content_ptr =
        card ? c_path(*card, {"body", "card", "content"}) : nullptr;
    const Value& content =
        (content_ptr && content_ptr->is_object()) ? *content_ptr : empty;
    if (const Value* error = c_get(content, "error");
        error && error->is_object()) {
        auto err_code = c_str_field(*error, "errorCode");
        std::optional<std::string> err_msg;
        if (auto t = c_string_field(*error, "errorTitle"))
            err_msg = clean_html(t);
        if (err_code || err_msg)
            throw ExtractorError(
                join_nonempty({err_code, err_msg}, ": "), false, "",
                video_id);
    }

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("formats", c_naver_formats(ctx, content, video_id));
    // title: first of title/description surviving clean_html +
    // filter, limited to 72.
    for (const char* key : {"title", "description"}) {
        auto raw = c_string_field(content, key);
        if (!raw) continue;
        auto cleaned = clean_html(raw);
        if (cleaned && !cleaned->empty()) {
            info.set("title", Value(limit_length(*cleaned, 72)));
            break;
        }
    }
    if (const Value* profile = c_get(content, "profile");
        profile && profile->is_object()) {
        if (const Value* official = c_get(*profile, "official"))
            info.set("channel_is_verified",
                     Value(official->truthy()));
    }
    if (auto desc = c_string_field(content, "description")) {
        std::string stripped = c_strip(*desc);
        if (!stripped.empty()) info.set("description", Value(stripped));
    }
    if (const Value* vq = c_get(content, "videoQuality");
        vq && vq->is_object())
        c_set_double(info, "duration", c_float_field(*vq, "duration"));
    if (auto thumb = c_string_field(content, "thumbnailImageUrl"))
        c_set_str(info, "thumbnail", url_or_none(*thumb));
    if (auto published = c_string_field(content, "publishedTime"))
        c_set_ll(info, "timestamp", parse_iso8601(*published));
    c_set_ll(info, "view_count", c_int_field(content, "count"));
    if (c_string_field(content, "serviceType") ==
        std::optional<std::string>("NTV")) {
        if (auto content_id = c_str_field(content, "contentId");
            content_id && !content_id->empty())
            info.set("_old_archive_ids",
                     Value::array({Value("naver " + *content_id)}));
    }
    // channel, then interaction, then profile (profile wins,
    // as upstream's successive **traverse_obj merges).
    if (const Value* channel = c_get(content, "channel");
        channel && channel->is_object()) {
        if (auto name = c_string_field(*channel, "channelName")) {
            auto cleaned = clean_html(name);
            if (cleaned && !cleaned->empty())
                info.set("channel", Value(*cleaned));
        }
        if (auto id = c_str_field(*channel, "channelId");
            id && !id->empty())
            info.set("channel_id", Value(*id));
        if (auto home = c_string_field(*channel, "homePcUrl"))
            c_set_str(info, "channel_url", url_or_none(*home));
    }
    if (const Value* interaction = c_get(content, "interaction");
        interaction && interaction->is_object()) {
        if (const Value* comment = c_get(*interaction, "comment");
            comment && comment->is_object())
            c_set_ll(info, "comment_count",
                     c_int_field(*comment, "count"));
        if (const Value* like = c_get(*interaction, "like");
            like && like->is_object()) {
            for (const Value* reaction :
                 c_items(c_get(*like, "reactions"))) {
                if (!reaction->is_object()) continue;
                if (c_string_field(*reaction, "reactionType") !=
                    std::optional<std::string>("like"))
                    continue;
                if (auto count = c_int_field(*reaction, "count")) {
                    info.set("like_count", Value(*count));
                    break;  // traverse_obj `any`
                }
            }
        }
    }
    if (const Value* profile = c_get(content, "profile");
        profile && profile->is_object()) {
        if (auto nick = c_string_field(*profile, "nickname")) {
            auto cleaned = clean_html(nick);
            if (cleaned && !cleaned->empty())
                info.set("channel", Value(*cleaned));
        }
        if (auto id = c_str_field(*profile, "clipId");
            id && !id->empty())
            info.set("channel_id", Value(*id));
        if (auto end = c_string_field(*profile, "endUrl"))
            c_set_str(info, "channel_url", url_or_none(*end));
    }
    return info;
IE_END

// ===== reddit.py =====
// Deviations from Python (also noted inline):
//  - No hardcoded secret exists upstream (no client id/secret;
//    anonymous .json API), so nothing is placeholdered.
//  - Login/cookie handling is NOT ported: _real_initialize
//    (old.reddit session request for the loid cookie, over18
//    and gated-subreddit opt-in cookies), the shreddit session
//    fallback, and _is_logged_in. The fetcher has no cookies.
//    Consequence: only the anonymous .json fetch happens;
//    quarantined/private/gated posts surface as the 403
//    handling below instead of succeeding with a session.
//  - expected_status=403 has no fetcher equivalent (no HTTP
//    status); a 403 JSON body ({"error":403,"reason":...})
//    delivered by the fetcher is handled exactly as upstream.
//    A non-JSON 403 body (upstream: JSONDecodeError -> login
//    required / IP-blocked message) surfaces as the core
//    download_json ExtractorError instead; the core does not
//    expose the decode-error cause to distinguish it.
//  - raise_login_required's login hint suffix is dropped
//    (no cookie/password machinery to hint at); message and
//    expected=True are preserved.
//  - extract_subtitles honours writesubtitles/listsubtitles
//    params exactly as upstream common.py: without them the
//    caption-URL validity check is not made and subtitles is
//    {} (when manifest subtitles are also empty).
//  - Null keys dropped: age_limit/title/alt_title/description/
//    timestamp/uploader/channel_id/like_count/dislike_count/
//    comment_count/duration and thumbnail width/height when
//    None upstream. Always present: thumbnails (possibly []),
//    formats/subtitles on the reddit-hosted path, entries on
//    the text-post playlist path.
//  - Python crashes become ExtractorError/skip: data payload
//    not [ {data:{children:[{data:{...}}]}} ], missing/non-
//    string data.url or reddit_video.fallback_url, non-dict
//    preview/media_metadata entries (upstream guards some of
//    these already), non-scalar {str} fields dropped.

IE_CLASS(RedditIE, "Reddit",
         R"RE(https?://(?:\w+\.)?reddit(?:media)?\.com/(?P<slug>(?:(?:r|user)/[^/]+/)?comments/(?P<id>[^/?#&]+)))RE")
    auto [named, groups] = match_valid_url(url);
    (void)groups;
    std::string slug = named.count("slug") ? named.at("slug") : "";
    std::string video_id = named.count("id") ? named.at("id") : "";

    auto data_opt = ctx.json("https://www.reddit.com/" + slug + "/.json",
                             video_id);
    if (!data_opt)
        throw ExtractorError("Unable to download JSON metadata", false,
                             "", video_id);
    const Value& payload = *data_opt;
    if (const Value* error = c_get(payload, "error");
        error && error->is_number() && error->as_number() == 403) {
        std::string reason = c_py_str(c_get(payload, "reason"));
        const Value* reason_v = c_get(payload, "reason");
        if (reason_v && reason_v->is_string() &&
            reason_v->as_string() == "quarantined")
            throw ExtractorError(
                "Quarantined subreddit; an account that has opted "
                "in is required",
                true, "", video_id);
        if (reason_v && reason_v->is_string() &&
            reason_v->as_string() == "private")
            throw ExtractorError(
                "Private subreddit; an account that has been "
                "approved is required",
                true, "", video_id);
        throw ExtractorError(
            "HTTP Error 403 Forbidden; reason given: " + reason,
            false, "", video_id);
    }
    // data = data[0]['data']['children'][0]['data']
    const Value* data_ptr = nullptr;
    if (payload.is_array() && !payload.as_array().empty()) {
        const Value* children =
            c_path(payload.as_array()[0], {"data", "children"});
        if (children && children->is_array() &&
            !children->as_array().empty())
            data_ptr = c_get(children->as_array()[0], "data");
    }
    if (!data_ptr || !data_ptr->is_object())
        throw ExtractorError("Unable to extract post data", false, "",
                             video_id);
    const Value& data = *data_ptr;
    auto video_url_opt = c_string_field(data, "url");
    if (!video_url_opt)
        throw ExtractorError("Unable to extract video URL", false, "",
                             video_id);
    const std::string& video_url = *video_url_opt;

    Value thumbnails = Value::array({});
    auto add_thumbnail = [&](const Value* src) {
        if (!src || !src->is_object()) return;
        auto thumb_url = c_string_field(*src, "url");
        if (!thumb_url || !url_or_none(*thumb_url)) return;
        Value thumb = Value::object({});
        thumb.set("url", Value(unescape_html(*thumb_url)));
        c_set_ll(thumb, "width", c_int_field(*src, "width"));
        c_set_ll(thumb, "height", c_int_field(*src, "height"));
        thumb.set("http_headers",
                  Value::object({{"Accept", Value("*/*")}}));
        thumbnails.as_array().push_back(std::move(thumb));
    };
    if (const Value* images = c_path(data, {"preview", "images"})) {
        for (const Value* image : c_items(images)) {
            if (!image->is_object()) continue;
            add_thumbnail(c_get(*image, "source"));
            if (const Value* resolutions = c_get(*image, "resolutions");
                resolutions && resolutions->is_array())
                for (const Value& res : resolutions->as_array())
                    add_thumbnail(&res);
        }
    }

    Value info = Value::object({});
    info.set("thumbnails", thumbnails);
    if (const Value* over_18 = c_get(data, "over_18");
        over_18 && over_18->is_bool())
        info.set("age_limit", Value(over_18->as_bool() ? 18 : 0));
    if (auto title = c_string_field(data, "title"))
        info.set("title", Value(truncate_string(*title, 72)));
    c_set_str(info, "alt_title", c_str_field(data, "title"));
    if (auto desc = c_str_field(data, "selftext");
        desc && !desc->empty())
        info.set("description", Value(*desc));
    c_set_double(info, "timestamp", c_float_field(data, "created_utc"));
    c_set_str(info, "uploader", c_str_field(data, "author"));
    c_set_str(info, "channel_id", c_str_field(data, "subreddit"));
    c_set_ll(info, "like_count", c_int_field(data, "ups"));
    c_set_ll(info, "dislike_count", c_int_field(data, "downs"));
    c_set_ll(info, "comment_count", c_int_field(data, "num_comments"));

    auto [netloc, path] = c_url_host_path(video_url);

    // Embeds in text posts (or avoid recursing into ourselves).
    if (c_contains(netloc, "reddit.com") &&
        c_contains(path, ("/" + video_id + "/").c_str())) {
        std::vector<Value> entries;
        for (const Value* media :
             c_items(c_get(data, "media_metadata"))) {
            if (!media->is_object()) continue;
            const Value* media_id = c_get(*media, "id");
            if (!media_id || !media_id->truthy()) continue;
            if (c_string_field(*media, "e") !=
                std::optional<std::string>("RedditVideo"))
                continue;
            std::vector<Value> formats;
            if (auto hls = c_string_field(*media, "hlsUrl");
                hls && !hls->empty()) {
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.m3u8_id = "hls";
                opts.fatal = false;
                auto fmts = ctx.m3u8_formats(unescape_html(*hls),
                                             video_id, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
            }
            if (auto dash = c_string_field(*media, "dashUrl");
                dash && !dash->empty()) {
                ManifestOpts opts;
                opts.mpd_id = "dash";
                opts.fatal = false;
                auto fmts = ctx.mpd_formats(unescape_html(*dash),
                                            video_id, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
            }
            if (!formats.empty()) {
                Value entry = Value::object({});
                entry.set("id", media_id->deep_copy());
                entry.set("display_id", Value(video_id));
                entry.set("formats",
                          c_formats_value(std::move(formats)));
                for (const auto& [k, v] : info.as_object())
                    entry.set(k, v.deep_copy());
                entries.push_back(std::move(entry));
            }
        }
        if (!entries.empty()) {
            Value entries_value = Value::array({});
            for (Value& e : entries)
                entries_value.as_array().push_back(std::move(e));
            std::optional<std::string> title;
            if (const Value* t = info.find("title");
                t && t->is_string())
                title = t->as_string();
            return playlist_result(entries_value, video_id, title,
                                   std::nullopt, false, info);
        }
        c_raise_no_formats(ctx, "No media found", video_id);
        info.set("id", Value(video_id));
        return info;
    }

    // Reddit-hosted media (possibly crossposted).
    const Value* reddit_video = nullptr;
    {
        std::vector<const Value*> candidates = {&data};
        for (const Value* parent :
             c_items(c_get(data, "crosspost_parent_list")))
            candidates.push_back(parent);
        for (const Value* cand : candidates) {
            if (reddit_video) break;
            if (!cand->is_object()) continue;
            for (const char* key : {"secure_media", "media"}) {
                const Value* rv = c_path(*cand, {key, "reddit_video"});
                if (rv && rv->is_object() && rv->truthy()) {
                    reddit_video = rv;
                    break;
                }
            }
        }
    }
    if (reddit_video) {
        auto fallback_url = c_string_field(*reddit_video, "fallback_url");
        if (!fallback_url)
            throw ExtractorError("Unable to extract fallback URL",
                                 false, "", video_id);
        std::optional<std::string> dash_url, hls_url;
        if (auto u = c_string_field(*reddit_video, "dash_url"))
            dash_url = unescape_html(*u);
        if (auto u = c_string_field(*reddit_video, "hls_url"))
            hls_url = unescape_html(*u);
        std::string display_id = video_id;
        auto id_opt = ctx.search_group(
            {R"RE(https?://v\.redd\.it/(?P<id>[^/?#&]+))RE"},
            *fallback_url, "video_id", "id",
            SearchOpts{Value(display_id), false});
        video_id = id_opt.value_or(display_id);
        // Python: playlist_urls[i] or constructed URL (empty falls back).
        std::string dash_playlist_url =
            dash_url && !dash_url->empty()
                ? *dash_url
                : "https://v.redd.it/" + video_id + "/DASHPlaylist.mpd";
        std::string hls_playlist_url =
            hls_url && !hls_url->empty()
                ? *hls_url
                : "https://v.redd.it/" + video_id + "/HLSPlaylist.m3u8";
        QueryParams hls_qs = parse_qs(hls_playlist_url);
        if (const auto* f = hls_qs.get("f"); f && !f->empty()) {
            std::string joined =
                f->front().empty() ? "hd,subsAll"
                                   : f->front() + ",subsAll";
            hls_playlist_url = update_url_query(
                hls_playlist_url, {{"f", {joined}}});
        }
        std::vector<Value> formats;
        Value fallback = Value::object({});
        fallback.set("url", Value(unescape_html(*fallback_url)));
        c_set_ll(fallback, "height",
                 c_int_field(*reddit_video, "height"));
        c_set_ll(fallback, "width", c_int_field(*reddit_video, "width"));
        c_set_ll(fallback, "tbr",
                 c_int_field(*reddit_video, "bitrate_kbps"));
        fallback.set("acodec", Value("none"));
        fallback.set("vcodec", Value("h264"));
        fallback.set("ext", Value("mp4"));
        fallback.set("format_id", Value("fallback"));
        fallback.set("format_note", Value("DASH video, mp4_dash"));
        formats.push_back(std::move(fallback));

        M3u8Opts hls_opts;
        hls_opts.ext = "mp4";
        hls_opts.m3u8_id = "hls";
        hls_opts.fatal = false;
        auto [hls_fmts, subtitles] = ctx.m3u8_formats_and_subtitles(
            hls_playlist_url, display_id, hls_opts);
        formats.insert(formats.end(), hls_fmts.begin(), hls_fmts.end());
        ManifestOpts dash_opts;
        dash_opts.mpd_id = "dash";
        dash_opts.fatal = false;
        auto [dash_fmts, dash_subs] = ctx.mpd_formats_and_subtitles(
            dash_playlist_url, display_id, dash_opts);
        formats.insert(formats.end(), dash_fmts.begin(), dash_fmts.end());
        subtitles = merge_subtitles({dash_subs}, subtitles);

        Value out = info;
        out.set("id", Value(video_id));
        out.set("display_id", Value(display_id));
        out.set("formats", c_formats_value(std::move(formats)));
        if (subtitles.truthy()) {
            out.set("subtitles", subtitles);
        } else if (c_param_truthy(ctx, "writesubtitles") ||
                   c_param_truthy(ctx, "listsubtitles")) {
            // _get_subtitles: caption URL validity check.
            std::string caption_url =
                "https://v.redd.it/" + video_id + "/wh_ben_en.vtt";
            if (is_valid_url(ctx.fetch, caption_url, video_id,
                             "subtitles", {}, ctx.screen))
                out.set("subtitles",
                        Value::object({{"en", Value::array({Value::object(
                            {{"url", Value(caption_url)}})})}}));
            // else upstream returns None: key dropped (null-drop).
        } else {
            out.set("subtitles", Value::object({}));
        }
        c_set_ll(out, "duration", c_int_field(*reddit_video, "duration"));
        return out;
    }

    if (netloc == "v.redd.it") {
        c_raise_no_formats(ctx, "This video is processing", video_id);
        // parsed_url.path.split('/')[1]
        std::string first_segment;
        size_t begin = path.find_first_not_of('/');
        if (begin != std::string::npos) {
            size_t end = path.find('/', begin);
            first_segment = path.substr(
                begin, end == std::string::npos ? std::string::npos
                                                : end - begin);
        }
        info.set("id", Value(first_segment));
        info.set("display_id", Value(video_id));
        return info;
    }

    // Not hosted on reddit: continue extraction elsewhere.
    info.set("display_id", Value(video_id));
    info.set("_type", Value("url_transparent"));
    info.set("url", Value(video_url));
    return info;
IE_END

// ===== slideslive.py =====
// Deviations from Python (also noted inline):
//  - _extract_embed_urls (SlidesLiveEmbed presentationId
//    sniffing) is not ported, per convention. The embed /
//    embed/presentation URL forms are in _VALID_URL verbatim,
//    so the group4 VideoKenPlayer hint URL still dispatches.
//  - The video-slide entries() generator is eager here: the
//    slides_video_service_data fetch and per-slide manifest
//    fetches happen during real_extract, capped at 1000 video
//    slides (upstream is lazy and uncapped, bounded only by
//    playlist slicing). Entry order/content are unchanged.
//  - _download_embed_webpage_handle's redirect is read from
//    the fetcher's final_url; the domain_not_allowed retry is
//    preserved. Headers/query are exactly upstream's
//    (Referer/Origin from embed_parent_url/
//    embed_container_origin, mirrored into the query).
//  - XML slides keep upstream's 0-based enumerate bug (first
//    slide is Slide 000 / thumbnail 000); JSON slides are
//    1-based. Preserved deliberately, pinned in tests/oracle.
//  - Null keys dropped: timestamp/duration and chapter
//    start_time when None upstream. Always present: id,
//    title ('' fallback), is_live, thumbnails, chapters,
//    subtitles; formats on the yoda path; entries on the
//    video-slide playlist path.
//  - Python crashes become ExtractorError/skip: missing
//    service_name/service_id in the player data, unknown
//    service_name (upstream assert), yoda with no usable
//    video_servers[0], non-dict slides/subtitle entries,
//    slides JSON/XML fetch failure (fatal=False upstream,
//    preserved), malformed slides XML (parse_xml nullopt ==
//    upstream non-Element).

// Python: SlidesLiveIE._extract_custom_m3u8_info.
std::map<std::string, std::string> c_slideslive_player_info(
    const std::string& player_data) {
    static const std::map<std::string, std::string> lookup = {
        {"PRESENTATION-TITLE", "title"},
        {"PRESENTATION-UPDATED-AT", "timestamp"},
        {"PRESENTATION-THUMBNAIL", "thumbnail"},
        {"PLAYLIST-TYPE", "playlist_type"},
        {"VOD-VIDEO-SERVICE-NAME", "service_name"},
        {"VOD-VIDEO-ID", "service_id"},
        {"VOD-VIDEO-SERVERS", "video_servers"},
        {"VOD-SUBTITLES", "subtitles"},
        {"VOD-SLIDES-JSON-URL", "slides_json_url"},
        {"VOD-SLIDES-XML-URL", "slides_xml_url"},
    };
    std::map<std::string, std::string> out;
    size_t pos = 0;
    while (pos <= player_data.size()) {
        size_t nl = player_data.find('\n', pos);
        std::string line = player_data.substr(
            pos, nl == std::string::npos ? std::string::npos : nl - pos);
        if (!line.empty() && line.back() == '\r') line.pop_back();
        pos = nl == std::string::npos ? player_data.size() + 1 : nl + 1;
        if (line.rfind("#EXT-SL-", 0) != 0) continue;
        size_t colon = line.find(':');
        std::string tag = line.substr(
            0, colon == std::string::npos ? std::string::npos : colon);
        std::string value = colon == std::string::npos
                                ? ""
                                : line.substr(colon + 1);
        auto it = lookup.find(tag.substr(8));
        if (it != lookup.end()) out[it->second] = value;
    }
    return out;
}
// Stringified-JSON player values (video_servers / subtitles):
// _parse_json(..., fatal=False) or [].
Value c_slideslive_json_list(ExtractContext& ctx,
                             const std::map<std::string, std::string>& info,
                             const char* key) {
    auto it = info.find(key);
    if (it == info.end()) return Value::array({});
    auto parsed = parse_json_ie(it->second, std::nullopt, nullptr,
                                false, "", false, ctx.warn);
    if (!parsed || !parsed->is_array()) return Value::array({});
    return *parsed;
}

// Python: SlidesLiveIE._extract_formats_and_duration.
std::pair<std::vector<Value>, std::optional<long long>>
c_slideslive_formats_and_duration(ExtractContext& ctx,
                                  const std::string& cdn_hostname,
                                  const std::string& path,
                                  const std::string& video_id,
                                  bool skip_duration = false) {
    std::vector<Value> formats;
    std::optional<long long> duration;
    M3u8Opts hls_opts;
    hls_opts.ext = "mp4";
    hls_opts.m3u8_id = "hls";
    hls_opts.fatal = false;
    hls_opts.live = true;
    auto hls_formats = ctx.m3u8_formats(
        "https://" + cdn_hostname + "/" + path + "/master.m3u8",
        video_id, hls_opts);
    if (!hls_formats.empty()) {
        if (!skip_duration) {
            // _extract_m3u8_vod_duration(hls_formats[0]['url'])
            if (auto first_url =
                    c_string_field(hls_formats[0], "url")) {
                auto doc = ctx.webpage(*first_url, video_id, false,
                                       std::string("Failed to "
                                                   "download VOD "
                                                   "manifest"));
                if (auto parsed = parse_m3u8_vod_duration(
                        doc.value_or(""), video_id, ctx.warn);
                    parsed && static_cast<long long>(*parsed) != 0)
                    duration = static_cast<long long>(*parsed);
            }
        }
        formats.insert(formats.end(), hls_formats.begin(),
                       hls_formats.end());
    }
    ManifestOpts dash_opts;
    dash_opts.mpd_id = "dash";
    dash_opts.fatal = false;
    std::string mpd_url =
        "https://" + cdn_hostname + "/" + path + "/master.mpd";
    auto dash_formats = ctx.mpd_formats(mpd_url, video_id, dash_opts);
    if (!dash_formats.empty()) {
        if (!duration && !skip_duration) {
            ManifestDeps deps = ctx.manifest_deps();
            duration =
                extract_mpd_vod_duration(ctx.fetch, mpd_url, video_id,
                                         deps);
        }
        formats.insert(formats.end(), dash_formats.begin(),
                       dash_formats.end());
    }
    return {formats, duration};
}

IE_CLASS(SlidesLiveIE, "SlidesLive",
         R"RE(https?://slideslive\.com/(?:embed/(?:presentation/)?)?(?P<id>[0-9]+))RE")
    std::string video_id = match_id(url).value_or("");
    // _download_embed_webpage_handle with Referer/Origin taken
    // from the embed_parent_url/embed_container_origin query.
    auto download_embed =
        [&](const std::map<std::string, std::string>& headers) {
            std::map<std::string, std::string> query;
            if (auto it = headers.find("Referer");
                it != headers.end())
                query["embed_parent_url"] = it->second;
            if (auto it = headers.find("Origin"); it != headers.end())
                query["embed_container_origin"] = it->second;
            auto res = request_webpage(
                ctx.fetch,
                "https://slideslive.com/embed/presentation/" + video_id,
                video_id, std::nullopt, true, std::nullopt, headers,
                query);
            if (!res)
                throw ExtractorError("Unable to download embed webpage",
                                     false, "", video_id);
            return *res;
        };
    std::map<std::string, std::string> headers;
    {
        QueryParams qs = parse_qs(url);
        if (const auto* v = qs.get("embed_parent_url");
            v && !v->empty())
            headers["Referer"] = v->back();
        if (const auto* v = qs.get("embed_container_origin");
            v && !v->empty())
            headers["Origin"] = v->back();
    }
    FetchResult embed = download_embed(headers);
    std::string webpage = embed.content;
    if (c_contains(embed.final_url, "domain_not_allowed")) {
        QueryParams redirect_qs = parse_qs(embed.final_url);
        const auto* domains = redirect_qs.get("allowed_domains[]");
        if (!domains || domains->empty() || domains->front().empty())
            throw ExtractorError(
                "This is an embed-only presentation. Try passing "
                "--referer",
                true, "", video_id);
        std::string domain = domains->front();
        webpage = download_embed({{"Referer", "https://" + domain + "/"},
                                  {"Origin", "https://" + domain}})
                      .content;
    }
    std::optional<std::string> player_token;
    if (auto token_value = ctx.search(
            {R"RE(data-player-token="([^"]+)")RE"}, webpage,
            "player token");
        token_value && token_value->is_string())
        player_token = token_value->as_string();
    if (!player_token)
        throw ExtractorError("Unable to extract player token", false,
                             "", video_id);
    auto player_data = ctx.webpage(
        "https://slideslive.com/player/" + video_id, video_id, true,
        std::nullopt, {{"player_token", *player_token}});
    if (!player_data)
        throw ExtractorError("Unable to download player info", false,
                             "", video_id);
    auto player_info = c_slideslive_player_info(*player_data);
    auto player_get = [&](const char* key)
        -> std::optional<std::string> {
        auto it = player_info.find(key);
        if (it == player_info.end()) return std::nullopt;
        return it->second;
    };
    auto service_name_raw = player_get("service_name");
    auto service_id = player_get("service_id");
    if (!service_name_raw || !service_id)
        throw ExtractorError("Unable to extract service name/id",
                             false, "", video_id);
    std::string service_name = c_lower(*service_name_raw);
    if (service_name != "url" && service_name != "yoda" &&
        service_name != "vimeo" && service_name != "youtube")
        throw ExtractorError("Unknown service name: " + service_name,
                             false, "", video_id);

    std::string slide_url_template =
        "https://slides.slideslive.com/%s/slides/original/%s%s";
    Value slides = Value::object({});
    struct SlideInfo {
        long long id;
        std::optional<std::string> path;
        std::string ext;
        std::optional<long long> start_time;
    };
    std::vector<SlideInfo> slides_info;
    if (auto slides_json_url = player_get("slides_json_url");
        slides_json_url && !slides_json_url->empty()) {
        auto downloaded = ctx.json(*slides_json_url, video_id, false);
        slides = (downloaded && downloaded->is_object())
                     ? *downloaded
                     : Value::object({});
        std::string slide_ext_default = ".png";
        std::optional<std::string> slide_quality;
        if (const Value* qualities = c_get(slides, "slide_qualities")) {
            std::vector<const Value*> items = c_items(qualities);
            if (!items.empty() && items[0]->truthy())
                slide_quality = c_py_str(items[0]);
        }
        if (slide_quality) {
            slide_ext_default = ".jpg";
            slide_url_template =
                "https://cdn.slideslive.com/data/presentations/%s/"
                "slides/" +
                *slide_quality + "/%s%s";
        }
        long long slide_id = 0;
        for (const Value* slide :
             c_items(c_get(slides, "slides"))) {
            if (!slide->is_object()) continue;  // expected_type=dict
            ++slide_id;
            std::optional<std::string> name, extname;
            if (const Value* image = c_get(*slide, "image");
                image && image->is_object()) {
                if (const Value* n = c_get(*image, "name");
                    n && n->truthy())
                    name = c_py_str(n);
                extname = c_string_field(*image, "extname");
            }
            slides_info.push_back(
                {slide_id, name, extname.value_or(slide_ext_default),
                 c_int_field(*slide, "time", 1000)});
        }
    }
    if (!slides.truthy()) {
        if (auto slides_xml_url = player_get("slides_xml_url");
            slides_xml_url && !slides_xml_url->empty()) {
            auto xml = ctx.xml(*slides_xml_url, video_id, false,
                               std::string("Failed to download "
                                           "slides info"));
            if (xml) {
                if (auto doc = parse_xml(*xml)) {
                    slide_url_template =
                        "https://cdn.slideslive.com/data/"
                        "presentations/%s/slides/big/%s%s";
                    long long slide_id = 0;  // upstream: 0-based
                    for (const XmlNode* slide :
                         doc->findall_path("./slide")) {
                        auto xpath_or_attr =
                            [&](const char* tag, const char* attr)
                            -> std::optional<std::string> {
                            if (const XmlNode* child =
                                    slide->find_child(tag);
                                child && !child->text.empty())
                                return child->text;
                            return slide->attr(attr);
                        };
                        std::optional<long long> start_time;
                        if (auto t = xpath_or_attr("timeSec", "time"))
                            start_time = int_or_none(Value(*t));
                        slides_info.push_back(
                            {slide_id++, xpath_or_attr("slideName",
                                                       "name"),
                             ".jpg", start_time});
                    }
                }
            }
        }
    }

    Value chapters = Value::array({});
    Value thumbnails = Value::array({});
    if (auto thumb = player_get("thumbnail");
        thumb && url_or_none(*thumb))
        thumbnails.as_array().push_back(Value::object(
            {{"id", Value("cover")}, {"url", Value(*thumb)}}));
    for (const SlideInfo& slide : slides_info) {
        char id_buf[32];
        std::snprintf(id_buf, sizeof(id_buf), "%03lld", slide.id);
        if (slide.path && !slide.path->empty()) {
            // slide_url_template % (video_id, slide_path, ext)
            std::string thumb_url = slide_url_template;
            for (const std::string& part :
                 {video_id, *slide.path, slide.ext}) {
                size_t at = thumb_url.find("%s");
                if (at != std::string::npos)
                    thumb_url.replace(at, 2, part);
            }
            thumbnails.as_array().push_back(Value::object(
                {{"id", Value(std::string(id_buf))},
                 {"url", Value(thumb_url)}}));
        }
        Value chapter = Value::object({});
        chapter.set("title", Value(std::string("Slide ") + id_buf));
        c_set_ll(chapter, "start_time", slide.start_time);
        chapters.as_array().push_back(std::move(chapter));
    }

    Value subtitles = Value::object({});
    Value subtitle_list =
        c_slideslive_json_list(ctx, player_info, "subtitles");
    for (const Value* sub : c_items(&subtitle_list)) {
        if (!sub->is_object()) continue;
        auto webvtt_url = c_string_field(*sub, "webvtt_url");
        if (!webvtt_url || !url_or_none(*webvtt_url)) continue;
        std::string language = "en";
        if (const Value* lang = c_get(*sub, "language");
            lang && lang->truthy())
            language = c_py_str(lang);
        Value entry = Value::object(
            {{"url", Value(*webvtt_url)}, {"ext", Value("vtt")}});
        if (Value* existing = subtitles.find(language))
            existing->as_array().push_back(std::move(entry));
        else
            subtitles.set(language, Value::array({std::move(entry)}));
    }

    Value info = Value::object({});
    info.set("id", Value(video_id));
    std::string title = player_get("title").value_or("");
    if (title.empty()) {
        SearchOpts opts;
        opts.default_value = Value("");
        title = html_search_meta({"title"}, webpage, "title", opts)
                    .value_or("");
    }
    info.set("title", Value(title));
    if (auto ts = player_get("timestamp"))
        c_set_ll(info, "timestamp", unified_timestamp(*ts));
    info.set("is_live",
             Value(player_get("playlist_type") !=
                   std::optional<std::string>("vod")));
    info.set("thumbnails", thumbnails);
    info.set("chapters", chapters);
    info.set("subtitles", subtitles);

    if (service_name == "url") {
        info.set("url", Value(*service_id));
    } else if (service_name == "yoda") {
        Value servers =
            c_slideslive_json_list(ctx, player_info, "video_servers");
        std::optional<std::string> cdn_hostname;
        if (!servers.as_array().empty() &&
            servers.as_array()[0].is_string() &&
            !servers.as_array()[0].as_string().empty())
            cdn_hostname = servers.as_array()[0].as_string();
        if (!cdn_hostname)
            throw ExtractorError("Unable to extract video server",
                                 false, "", video_id);
        auto [formats, duration] = c_slideslive_formats_and_duration(
            ctx, *cdn_hostname, *service_id, video_id);
        c_set_ll(info, "duration", duration);
        info.set("formats", c_formats_value(std::move(formats)));
    } else {
        info.set("_type", Value("url_transparent"));
        std::string service_url = *service_id;
        if (service_name == "vimeo")
            service_url = smuggle_url(
                "https://player.vimeo.com/video/" + *service_id,
                Value::object({{"referer", Value(url)}}));
        info.set("url", Value(service_url));
        std::string ie_key = service_name;
        ie_key[0] = static_cast<char>(
            std::toupper(static_cast<unsigned char>(ie_key[0])));
        info.set("ie_key", Value(ie_key));  // Vimeo / Youtube
        info.set("display_id", Value(video_id));
    }

    // Video slides -> playlist of main entry + slide entries.
    std::vector<std::string> video_slides;
    for (const Value* slide : c_items(c_get(slides, "slides"))) {
        const Value* id = c_path(*slide, {"video", "id"});
        if (id && id->truthy()) video_slides.push_back(c_py_str(id));
    }
    if (video_slides.empty()) return info;

    std::vector<Value> entries;
    entries.push_back(info);
    std::string videos_query;
    for (size_t i = 0; i < video_slides.size(); ++i) {
        if (i) videos_query += ",";
        videos_query += video_slides[i];
    }
    auto service_data_opt = ctx.json(
        "https://slideslive.com/player/" + video_id +
            "/slides_video_service_data",
        video_id, false,
        std::string("Failed to download video slides info"),
        {{"player_token", *player_token}, {"videos", videos_query}});
    Value service_data = (service_data_opt &&
                          service_data_opt->is_object())
                             ? *service_data_opt
                             : Value::object({});
    long long slide_id = 0;
    for (const Value* slide : c_items(c_get(slides, "slides"))) {
        ++slide_id;
        if (entries.size() > 1000) break;  // eager cap (see header)
        const Value* video = c_get(*slide, "video");
        if (!video || !video->is_object()) continue;
        if (c_string_field(*video, "service") !=
            std::optional<std::string>("yoda"))
            continue;
        auto video_path = c_string_field(*video, "id");
        std::optional<std::string> cdn_hostname;
        if (video_path) {
            if (const Value* per_video =
                    c_get(service_data, *video_path);
                per_video && per_video->is_object()) {
                std::vector<const Value*> servers =
                    c_items(c_get(*per_video, "video_servers"));
                if (!servers.empty() && servers[0]->truthy())
                    cdn_hostname = c_py_str(servers[0]);
            }
        }
        if (!cdn_hostname || !video_path || video_path->empty())
            continue;
        auto [formats, unused_duration] =
            c_slideslive_formats_and_duration(ctx, *cdn_hostname,
                                              *video_path, video_id,
                                              true);
        (void)unused_duration;
        if (formats.empty()) continue;
        char id_buf[32];
        std::snprintf(id_buf, sizeof(id_buf), "%03lld", slide_id);
        Value entry = Value::object({});
        entry.set("id", Value(video_id + "-" + id_buf));
        entry.set("title",
                  Value(title + " - Slide " + id_buf));
        c_set_value(entry, "timestamp", info.find("timestamp"));
        c_set_ll(entry, "duration",
                 c_int_field(*video, "duration_ms", 1000));
        entry.set("formats", c_formats_value(std::move(formats)));
        entries.push_back(std::move(entry));
    }
    Value entries_value = Value::array({});
    for (Value& e : entries)
        entries_value.as_array().push_back(std::move(e));
    return playlist_result(entries_value, video_id + "-playlist", title);
IE_END

// ===== common.py: UnsupportedURLIE only =====
// Explicit class (working() cannot be declared in IE_CLASS).
// See the file header for the full dispatch analysis: core has
// no _ENABLED, working() never skips, so LAST registration is
// the only safeguard. Do not move this earlier, do not sort.
class UnsupportedURLIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "UnsupportedURL"; }
    std::string valid_url() const override { return ".*"; }
    // Deviation: upstream _WORKING=True, _ENABLED=False. Core
    // has no enabled flag; working()=false is the closest
    // signal available (broken-site warning on dispatch). It
    // does NOT prevent dispatch -- position does that.
    bool working() const override { return false; }
    Value real_extract(const std::string& url,
                       ExtractContext& /*ctx*/) override {
        throw UnsupportedError(url);
    }
};

#undef IE_CLASS
#undef IE_END

}  // namespace

void register_batch6_c_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Naver/Reddit/SlidesLive are disjoint; UnsupportedURL
    // ('.*') MUST stay last here and last overall at
    // integration (after Generic). See file header.
    out.push_back(std::make_shared<NaverIE>());
    out.push_back(std::make_shared<RedditIE>());
    out.push_back(std::make_shared<SlidesLiveIE>());
    out.push_back(std::make_shared<UnsupportedURLIE>());
}

}  // namespace ytdlp

namespace ytdlp {

void register_roosterteeth_spwn_teachable_teamcoco_wrestleuniverse_amp_anvato_aws_caracoltv_common_daum_go_goplay_naver_reddit_rtp_slideslive_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    register_batch6_a_extractors(out);
    register_batch6_b_extractors(out);
    register_batch6_c_extractors(out);  // UnsupportedURL last
}

}  // namespace ytdlp
