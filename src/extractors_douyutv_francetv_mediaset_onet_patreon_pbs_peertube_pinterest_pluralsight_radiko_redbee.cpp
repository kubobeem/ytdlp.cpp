// Site extractors, name-based batch 5: DouyuTV + FranceTVSite +
// Mediaset + OnetChannel/OnetPl + Patreon + PBS + PeerTube +
// Pinterest + Pluralsight + Radiko + ParliamentLiveUK/RTBF
// (22 classes). Integration assigns the group number later.
// See extractor_base.hpp for conventions. Deviations noted at
// each extractor; no hardcoded secrets transcribed
// (placeholders where upstream has key material). Registration
// order is load-bearing for Patreon<PatreonCampaign (part B)
// and Pinterest<PinterestCollection (part C); do not sort by
// ie_key, manifest generation must preserve order.
#include "extractors_douyutv_francetv_mediaset_onet_patreon_pbs_peertube_pinterest_pluralsight_radiko_redbee.hpp"

// Site extractors, name-based batch5 (draft part A): douyutv
// (douyutv.py, 308 lines upstream) + francetv (francetv.py, 489
// lines upstream) + mediaset (mediaset.py, 320 lines upstream) +
// onet (onet.py, 259 lines upstream; OnetChannel/OnetPl only).
// See extractor_base.hpp and the batch4 group file
// (extractors_redgifs_rtvcplay_safari_weibo_wistia_abematv_
// archiveorg_cbs.cpp, part A) for the conventions. Deviations
// from Python are noted inline and in the header blocks below.
// All network access goes through the injected fetcher; tests
// serve canned fixtures only, no real site is contacted.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the
// batch5 group file inside `namespace ytdlp { namespace { ... } }`
// (splitting at the four site banners if other parts land
// between them) and declaring register_batch5_a_extractors() in
// the group header. It includes only public helper headers; no
// core/shared files were edited for this draft. Helper names are
// a_-prefixed to avoid collisions with the other batch5 parts.
//
// Classes (8 registered; definitions in upstream file order):
//   douyutv.py: DouyuTV, DouyuShow.
//     DouyuBaseIE is a plain struct (not registered).
//   francetv.py: FranceTVSite, FranceTVInfo.
//     FranceTVBaseInfoExtractor is a plain struct (not
//     registered). FranceTVIE itself is NOT ported/registered
//     here (per assignment): Site/Info only return a url_result
//     with ie_key hint "FranceTV", exactly as the existing
//     LumniIE (group12) does. Whoever registers FranceTVIE must
//     keep that hint working (francetv:<id> smuggled hostname).
//   mediaset.py: Mediaset, MediasetShow.
//     Mediaset subclasses ThePlatformBaseIE upstream; the
//     theplatform helpers are reimplemented file-locally here
//     (a_theplatform_*), duplicating the group23/group36/batch4
//     CBS copies, which live in anonymous namespaces and cannot
//     be reused. If a shared theplatform helper is ever
//     extracted, all copies can go away. MediasetShow subclasses
//     MediasetIE upstream (XXX there too); here it is a sibling
//     class sharing the MediasetBase plain struct.
//   onet.py: OnetChannel, OnetPl ONLY. Onet/OnetMVP are already
//     registered in extractors_group19.cpp and are not ported
//     again; OnetChannel/OnetPl return url_result hints "Onet" /
//     "OnetMVP" for them. OnetBaseIE is a plain struct here
//     (a_-prefixed helpers; group19's onet_* free functions are
//     file-local there, so no name collision either way).
// ie_key() is the class name without 'IE' everywhere, NOT
// IE_NAME (so FranceTVSite/FranceTVInfo, not
// 'francetv:site'/'franceinfo'; OnetChannel/OnetPl, not
// 'onet.tv:channel'/'onet.pl'); url_result ie_key hints use the
// same convention ("FranceTV", "Dailymotion", "Onet",
// "OnetMVP"), as in batch1-4.
//
// Registration order is NOT load-bearing within this part:
//   DouyuTV, DouyuShow, FranceTVSite, FranceTVInfo,
//   Mediaset, MediasetShow, OnetChannel, OnetPl
// (upstream file order per site). The eight patterns are
// pairwise disjoint: douyu(tv)?.com vs v(mobile)?.douyu.com
// (DouyuTV's host allows only an optional www.), france.tv
// *.html vs france(tv)?info.fr, mediaset.it
// video|on-demand|movie|player paths (or mediaset:) vs
// fiction|programmi-tv|serie-tv|kids ..._SE paths, and
// onet.tv/onet100.vod.pl channel URLs (anchored at [?#]|$)
// vs *.onet.pl/businessinsider.com.pl/plejada.pl article URLs.
// The oracle proves this: every dispatch case matches exactly
// one of the eight C++ patterns, and dispatching in reversed
// order gives the same extractor. Cross-group: OnetChannel is
// also disjoint from group19's Onet (which requires
// /<cat>/<display>/<id> after the channel segment, where
// OnetChannel requires [?#] or end) and OnetMVP (onetmvp:);
// FranceTVSite/Info hosts do not collide with Lumni
// (lumni.fr). No douyu/francetv-site/franceinfo/mediaset/
// onet-channel/onet-pl extractor exists elsewhere in the tree
// (grep over src/tests/scripts: only group12's FranceTV hint,
// group19's Onet/OnetMVP, and comments noting Douyu was
// skipped in group20/21). Keep the patterns otherwise
// verbatim: the unanchored tails are upstream's. The (?x)
// verbose patterns in mediaset.py (and Dailymotion's (?ix)
// embed pattern, inlined for FranceTVInfo) are flattened to
// their exact non-verbose equivalents (PyRegex does not
// implement verbose mode; batch3/4 precedent). The one
// lookahead that had to go is in that inlined Dailymotion
// pattern (swf/(?!video) -> swf/; see francetv header); no
// _VALID_URL here uses lookahead/lookbehind, so no pattern
// widening and no order emulation is needed for dispatch.
// _EMBED_REGEX is not ported: only MediasetIE defines one
// upstream (the other seven classes define none).
//
// Secrets: no hardcoded secret/key/token is transcribed.
// DouyuTV's room-info auth salt and the theplatform f4m_params
// 'g' value are PLACEHOLDER_* constants below and must be
// filled from upstream at integration time (batch4 CBS kept
// the f4m 'g' verbatim as a public client constant; this draft
// follows the stricter batch5 instruction). Public identifiers
// kept verbatim: Mediaset's theplatform provider/account ids
// in the tp_path/feed URLs (they are in every public feed URL).
// Douyu's JS sign function is scraped from the page / signing
// API at runtime exactly as upstream; tests use a canned sign
// function. FranceTVInfo's Dailymotion embed URLs and Onet's
// mvp ids are scraped at runtime.
//
// Fetcher limits: the injected fetcher carries url / video_id /
// data / query / headers and returns body + final_url, but has
// no HTTP status, method, cookies or geo. Consequences, noted
// at each site: Douyu signing runs through JSInterpreter with a
// native CryptoJS.MD5 instead of PhantomJS + a downloaded
// CryptoJS (no cache); FranceTV geo/DRM/HEAD handling lives in
// the unported FranceTVIE, so nothing here needs it; Mediaset
// geo verification headers and the hdnea2 cookie rewrite are
// not ported (GeoLocationBlocked SMIL errors still raise
// GeoRestrictedError); OnetPl's pulsembed page is fetched with
// the protocol-relative URL as-is, as upstream passes it.
// Login/cookie/OAuth is not ported anywhere here (DouyuShow's
// login hint is dropped from its screen message). Null-valued
// keys Python would emit are dropped throughout (null-drop
// convention); always-present upstream keys (id, formats,
// entries, is_live, subtitles, ...) stay. Pagination that is
// lazy upstream (MediasetShow's OnDemandPagedList) is eager
// here with a 1000-page safety cap.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH5_A_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch5_draft_a.cpp batch5_draft_a_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch5_a
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "jsinterp.hpp"
#include "pp_metadataparser.hpp"  // PyRegex (findall / subn)
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include "xml_mini.hpp"
#include <algorithm>
#include <chrono>
#include <exception>
#include <map>
#include <memory>
#include <openssl/evp.h>
#include <optional>
#include <random>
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
Value a_field(const Value& v, const std::string& key) {
    const Value* p = a_get(v, key);
    return p ? p->deep_copy() : Value();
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
// Python parent[key] where the result is subscripted/iterated:
// KeyError/TypeError/AttributeError -> ExtractorError.
const Value& a_require(const Value& parent, const char* key,
                       const std::string& video_id) {
    const Value* v = a_get(parent, key);
    if (!v)
        throw ExtractorError(std::string("Unable to extract ") + key,
                             false, "", video_id);
    return *v;
}
std::string a_require_str(const Value& parent, const char* key,
                          const std::string& video_id) {
    const Value& v = a_require(parent, key, video_id);
    if (!v.is_string())
        throw ExtractorError(std::string("Unable to extract ") + key,
                             false, "", video_id);
    return v.as_string();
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
std::optional<std::string> a_str_field(const Value& v,
                                       const std::string& key) {
    const Value* p = a_get(v, key);
    if (!p || !p->is_string()) return std::nullopt;
    return p->as_string();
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
SearchOpts a_opts(ExtractContext& ctx, bool fatal) {
    SearchOpts o;
    o.fatal = fatal;
    if (!fatal) o.default_value = Value();  // Python default=None
    o.warn = ctx.warn;
    return o;
}
// Python _search_regex(patterns, text, name, default=None):
// first non-null group.
std::optional<std::string> a_rx(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::optional<std::string>& text, const std::string& name) {
    auto hit = search_regex(patterns, text, name, a_opts(ctx, false));
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
// Python _search_regex(..., fatal default): throws
// RegexNotFoundError on no match.
std::string a_rx_fatal(ExtractContext& ctx,
                       const std::vector<std::string>& patterns,
                       const std::string& text,
                       const std::string& name) {
    auto hit = search_regex(patterns, text, name, a_opts(ctx, true));
    if (!hit || !hit->is_string())
        throw RegexNotFoundError("Unable to extract " + name);
    return hit->as_string();
}
// Python _search_regex(..., group='id'): named group, fatal or
// default=None.
std::optional<std::string> a_rx_group(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::string& text, const std::string& name,
    const std::string& group, bool fatal) {
    auto hit = search_regex_group(patterns, text, name, group,
                                  a_opts(ctx, fatal));
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
// md5 hex digest, like hashlib.md5(s.encode()).hexdigest()
// (group16/17/21 precedent).
std::string a_md5_hex(const std::string& s) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_Digest(s.data(), s.size(), digest, &len, EVP_md5(), nullptr);
    static const char* h = "0123456789abcdef";
    std::string out;
    for (unsigned int i = 0; i < len; ++i) {
        out += h[digest[i] >> 4];
        out += h[digest[i] & 15];
    }
    return out;
}
long long a_now_seconds() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}
// Python uuid.uuid4().hex (32 lowercase hex chars).
std::string a_uuid_hex() {
    std::random_device rd;
    std::mt19937_64 gen((static_cast<uint64_t>(rd()) << 32) ^ rd());
    static const char* h = "0123456789abcdef";
    std::string out;
    for (int i = 0; i < 32; ++i) out += h[gen() & 15];
    return out;
}
// Python urlencode_postdata(dict) as a string body; pairs keep
// dict insertion order.
std::string a_postdata(
    const std::vector<std::pair<std::string, std::string>>& form) {
    std::vector<std::pair<std::string, std::vector<std::string>>> params;
    for (const auto& kv : form) params.push_back({kv.first, {kv.second}});
    auto bytes = urlencode_postdata(params);
    return std::string(bytes.begin(), bytes.end());
}

// ===== douyutv =====
// Deviations from Python (also noted inline):
//  - Signing: upstream downloads CryptoJS MD5 JS (cached),
//    concatenates it with the scraped sign function and runs
//    ub98484234(a, uuid, time) through PhantomJS. There is no
//    PhantomJS/cache in the injected-fetcher model, so the sign
//    function is evaluated with the ported JSInterpreter and a
//    native CryptoJS.MD5 object injected (its return value is
//    an object whose toString() is the hex digest, like
//    CryptoJS's WordArray). Sign functions using JS the
//    interpreter does not support (e.g. String.substring) raise
//    ExtractorError here where PhantomJS would succeed; that is
//    the main fidelity risk of this port (generic-helper
//    request in the report). The CryptoJS download URLs are
//    not fetched at all.
//  - DouyuTV's room-info auth salt is a PLACEHOLDER_* constant
//    (fill from upstream at integration). The room-info request
//    is fatal=False upstream, so with the placeholder the
//    metadata (display_id/title/description/uploader/thumbnail)
//    simply drops out and extraction continues, as upstream
//    does when that request fails.
//  - Null keys dropped: format format_id/quality/format/tbr
//    (TV), format/quality/width/height (Show, unknown format
//    names), room/show metadata when absent. Always present:
//    id, formats, is_live (TV).
//  - Python crashes become ExtractorError/skip: sign-function
//    API payload without data.room<id> string, video_info
//    without ROOM.point_id, non-string rtmp_url/rtmp_live or
//    multirates entries without 'rate' (skipped, where upstream
//    urljoin/lambda would raise), thumb_video values that are
//    not dicts (treated as no URL -> login screen message).
//  - The per-rate getH5Play loop is capped at 100 extra rates
//    (upstream is bounded only by the multirates list length).
//  - DouyuShow's login hint (_login_hint()) is not ported; the
//    screen message keeps the rest of the upstream text.
//  - _EMBED_REGEX: neither class defines one upstream.

// Fill from upstream douyutv.py at integration time (auth salt
// appended to the room-info MD5 input; not transcribed here).
const char* kAPlaceholderDouyuAuthSalt = "PLACEHOLDER_DOUYU_AUTH_SALT";

struct DouyuBase {
    // Python: _search_js_sign_func. The greedy (?:<script.*)?
    // prefix is upstream's (it makes the last possible script
    // tag match); '.' does not cross newlines, as upstream.
    static std::optional<std::string> search_js_sign_func(
        ExtractContext& ctx, const std::string& webpage, bool fatal) {
        const std::string pattern =
            R"RE((?:<script.*)?<script[^>]*>(.*?ub98484234.*?)</script>)RE";
        if (fatal)
            return a_rx_fatal(ctx, {pattern}, webpage, "JS sign func");
        return a_rx(ctx, {pattern}, webpage, "JS sign func");
    }

    // Python: _calc_sign. Returns the sign query params in
    // parse_qs order ({i: v[0]} upstream; blank values dropped
    // by parse_qs on both sides). See the header for the
    // PhantomJS/CryptoJS deviation.
    static std::vector<std::pair<std::string, std::string>> calc_sign(
        const std::string& sign_func, const std::string& video_id,
        const std::string& a) {
        std::string b = a_uuid_hex();           // uuid.uuid4().hex
        long long c = a_now_seconds();          // round(time.time())
        auto md5_fn = std::make_shared<JSFunction>();
        md5_fn->call = [](const std::vector<JSValue>& args,
                          const std::map<std::string, JSValue>&, int) {
            std::string hex =
                a_md5_hex(args.empty() ? "" : args[0].js_str());
            auto to_string = std::make_shared<JSFunction>();
            to_string->call =
                [hex](const std::vector<JSValue>&,
                      const std::map<std::string, JSValue>&, int) {
                    return JSValue::string(hex);
                };
            return JSValue::object(
                {{"toString", JSValue::function(to_string)}});
        };
        JSValue crypto_js = JSValue::object(
            {{"MD5", JSValue::function(md5_fn)}});
        std::string result;
        try {
            JSInterpreter jsi(sign_func, {{"CryptoJS", crypto_js}});
            JSValue r = jsi.call_function(
                "ub98484234",
                {JSValue::string(a), JSValue::string(b),
                 JSValue::string(std::to_string(c))});
            result = a_strip(r.js_str());
        } catch (const std::exception& e) {
            throw ExtractorError(
                std::string("Unable to execute JS signing script: ") +
                    e.what(),
                false, "", video_id);
        }
        QueryParams qs = parse_qs("https://example.com/?" + result);
        std::vector<std::pair<std::string, std::string>> out;
        for (const auto& kv : qs.items)
            if (!kv.second.empty()) out.push_back({kv.first, kv.second[0]});
        return out;
    }
};

class DouyuTVIE : public InfoExtractor, public DouyuBase {
public:
    std::string ie_key() const override { return "DouyuTV"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?douyu(?:tv)?\.com/(topic/\w+\?rid=|(?:[^/]+/))*(?P<id>[A-Za-z0-9]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        std::string room_id = a_rx_fatal(
            ctx, {R"RE(\$ROOM\.room_id\s*=\s*(\d+))RE"}, *webpage,
            "room id");
        if (a_rx(ctx, {R"RE("videoLoop"\s*:\s*(\d+))RE"}, *webpage,
                 "loop") == std::optional<std::string>("1")) {
            UserNotLive e("The channel is auto-playing VODs");
            e.video_id = video_id;
            throw e;
        }
        if (a_rx(ctx, {R"RE(\$ROOM\.show_status\s*=\s*(\d+))RE"},
                 *webpage, "status") ==
            std::optional<std::string>("2")) {
            UserNotLive e;
            e.video_id = video_id;
            throw e;
        }

        // Grab metadata from API (fatal=False upstream).
        long long now = a_now_seconds();
        std::string auth_input =
            "room/" + room_id +
            "?aid=wp&client_sys=wp&time=" + std::to_string(now) +
            kAPlaceholderDouyuAuthSalt;
        auto room_resp = ctx.json(
            "http://www.douyutv.com/api/v1/room/" + room_id, video_id,
            false, std::nullopt,
            {{"aid", "wp"},
             {"auth", a_md5_hex(auth_input)},
             {"client_sys", "wp"},
             {"time", std::to_string(now)}});
        const Value* room =
            room_resp ? a_get(*room_resp, "data") : nullptr;
        // 1 = live, 2 = offline (string comparison, as upstream).
        if (room && a_str_field(*room, "show_status") ==
                        std::optional<std::string>("2")) {
            UserNotLive e;
            e.video_id = video_id;
            throw e;
        }

        std::optional<std::string> js_sign_func =
            search_js_sign_func(ctx, *webpage, false);
        if (!js_sign_func) js_sign_func = get_sign_func(ctx, room_id,
                                                        video_id);
        std::vector<std::pair<std::string, std::string>> form_data = {
            {"rate", "0"}};
        for (auto& kv : calc_sign(*js_sign_func, video_id, room_id))
            form_data.push_back(kv);

        std::vector<Value> stream_formats;
        stream_formats.push_back(download_stream(ctx, room_id, video_id,
                                                 form_data));
        // One extra request per other multirate (capped; see
        // header). traverse_obj(..., 'data', 'multirates', ...,
        // 'rate') vs traverse_obj(..., 'data', 'rate').
        const Value* first_data = a_path(stream_formats[0], {"data"});
        const Value* multirates =
            first_data ? a_get(*first_data, "multirates") : nullptr;
        const Value* own_rate =
            first_data ? a_get(*first_data, "rate") : nullptr;
        int extra = 0;
        if (multirates && multirates->is_array()) {
            for (const Value& entry : multirates->as_array()) {
                const Value* rate_id = a_get(entry, "rate");
                if (!rate_id) continue;
                if (own_rate && *rate_id == *own_rate) continue;
                if (++extra > 100)
                    throw ExtractorError(
                        "Too many multirates (safety cap)", false, "",
                        video_id);
                form_data[0].second = a_py_str(rate_id);
                stream_formats.push_back(download_stream(
                    ctx, room_id, video_id, form_data));
            }
        }

        Value out = Value::object({});
        out.set("id", Value(room_id));
        out.set("formats", extract_stream_formats(stream_formats));
        out.set("is_live", Value(true));
        if (room && room->is_object()) {
            // traverse_obj(room, {...}) with {str} type checks.
            if (auto v = a_str_field(*room, "url"))
                out.set("display_id",
                        Value(v->empty() ? "" : v->substr(1)));
            if (auto v = a_str_field(*room, "room_name"))
                out.set("title", Value(unescape_html(*v)));
            a_set_str(out, "description",
                      a_str_field(*room, "show_details"));
            a_set_str(out, "uploader", a_str_field(*room, "nickname"));
            if (auto v = a_str_field(*room, "room_src"))
                a_set_str(out, "thumbnail", url_or_none(*v));
        }
        return out;
    }

private:
    // Python: _get_sign_func.
    static std::string get_sign_func(ExtractContext& ctx,
                                     const std::string& room_id,
                                     const std::string& video_id) {
        auto resp = ctx.json(
            "https://www.douyu.com/swf_api/homeH5Enc?rids=" + room_id,
            video_id);
        const Value* fn =
            resp ? a_path(*resp, {"data"}) : nullptr;
        std::optional<std::string> sign;
        if (fn) sign = a_str_field(*fn, "room" + room_id);
        if (!sign)
            throw ExtractorError("Unable to extract JS sign func",
                                 false, "", video_id);
        return *sign;
    }
    static Value download_stream(
        ExtractContext& ctx, const std::string& room_id,
        const std::string& video_id,
        const std::vector<std::pair<std::string, std::string>>& form) {
        auto resp = download_json(
            ctx.fetch,
            "https://www.douyu.com/lapi/live/getH5Play/" + room_id,
            video_id, std::nullopt, true, a_postdata(form), {}, {},
            nullptr, ctx.warn);
        if (!resp)
            throw ExtractorError("Unable to download livestream format",
                                 false, "", video_id);
        return *resp;
    }
    // Python: _extract_stream_formats.
    static Value extract_stream_formats(
        const std::vector<Value>& stream_formats) {
        Value formats = Value::array({});
        for (const Value& item : stream_formats) {
            const Value* stream_info = a_get(item, "data");
            if (!stream_info || !stream_info->is_object()) continue;
            auto stream_url = urljoin_opt(
                a_str_field(*stream_info, "rtmp_url"),
                a_str_field(*stream_info, "rtmp_live"));
            if (!stream_url) continue;
            std::optional<long long> rate_id =
                a_int_field(*stream_info, "rate");
            // traverse_obj(stream_info, ('multirates', lambda
            // _, v: v['rate'] == rate_id), get_all=False).
            const Value* rate_info = nullptr;
            if (const Value* rates = a_get(*stream_info, "multirates");
                rates && rates->is_array()) {
                for (const Value& entry : rates->as_array()) {
                    const Value* r = a_get(entry, "rate");
                    if (!r) continue;  // upstream KeyError; skip
                    bool equal = rate_id
                                     ? (r->is_number() &&
                                        r->as_number() ==
                                            static_cast<double>(*rate_id))
                                     : r->is_null();
                    if (equal) {
                        rate_info = &entry;
                        break;
                    }
                }
            }
            std::string ext = determine_ext(*stream_url)
                                  .value_or("unknown_video");
            Value fmt = Value::object({});
            fmt.set("url", Value(*stream_url));
            if (rate_id)
                fmt.set("format_id", Value(std::to_string(*rate_id)));
            fmt.set("ext", Value(ext == "m3u8" ? "mp4" : ext));
            fmt.set("protocol",
                    Value(ext == "m3u8" ? "m3u8_native" : "https"));
            if (rate_id) {
                // Python rate_id % -10000 (sign of the divisor).
                long long r = *rate_id;
                long long q = r / -10000;
                if (r % -10000 != 0 && ((r < 0) != (-10000 < 0))) --q;
                fmt.set("quality", Value(r - q * -10000));
            }
            if (rate_info) {
                a_set_str(fmt, "format",
                          a_str_field(*rate_info, "name"));
                a_set_ll(fmt, "tbr", a_int_field(*rate_info, "bit"));
            }
            formats.as_array().push_back(std::move(fmt));
        }
        return formats;
    }
};

class DouyuShowIE : public InfoExtractor, public DouyuBase {
public:
    std::string ie_key() const override { return "DouyuShow"; }
    std::string valid_url() const override {
        return R"RE(https?://v(?:mobile)?\.douyu\.com/show/(?P<id>[0-9a-zA-Z]+))RE";
    }
    Value real_extract(const std::string& url_in,
                       ExtractContext& ctx) override {
        std::string url = a_replace_all(url_in, "vmobile.", "v.");
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        Value video_info = search_json(
            R"RE(<script>\s*window\.\$DATA\s*=)RE", *webpage,
            "video info", video_id, "", R"({(?s:.+)})", true,
            std::nullopt,
            [](const std::string& s) { return js_to_json(s); },
            ctx.warn);
        std::string js_sign_func =
            search_js_sign_func(ctx, *webpage, true).value_or("");
        const Value* point_id = a_path(video_info, {"ROOM", "point_id"});
        if (!point_id)
            throw ExtractorError("Unable to extract point_id", false,
                                 "", video_id);
        std::vector<std::pair<std::string, std::string>> form_data = {
            {"vid", video_id}};
        for (auto& kv :
             calc_sign(js_sign_func, video_id, a_py_str(point_id)))
            form_data.push_back(kv);
        auto url_info = download_json(
            ctx.fetch, "https://v.douyu.com/api/stream/getStreamUrl",
            video_id, std::nullopt, true, a_postdata(form_data), {},
            {}, nullptr, ctx.warn);
        if (!url_info)
            throw ExtractorError("Unable to download video formats",
                                 false, "", video_id);

        // _FORMATS / _QUALITIES / _RESOLUTIONS, upstream order.
        static const std::map<std::string, std::string> kFormats = {
            {"super", "原画"}, {"high", "超清"}, {"normal", "高清"}};
        static const std::map<std::string, long long> kQualities = {
            {"super", -1}, {"high", -2}, {"normal", -3}};
        static const std::map<std::string, std::string> kResolutions = {
            {"super", "1920x1080"},
            {"high", "1280x720"},
            {"normal", "852x480"}};
        Value formats = Value::array({});
        const Value* thumb = a_path(*url_info, {"data", "thumb_video"});
        if (thumb && thumb->is_object()) {
            for (const auto& [name, entry] : thumb->as_object()) {
                std::optional<std::string> video_url;
                if (auto u = a_str_field(entry, "url"))
                    video_url = url_or_none(*u);
                if (video_url) {
                    std::string ext = determine_ext(*video_url)
                                          .value_or("unknown_video");
                    Value fmt = Value::object({});
                    auto fit = kFormats.find(name);
                    if (fit != kFormats.end())
                        fmt.set("format", Value(fit->second));
                    fmt.set("format_id", Value(name));
                    fmt.set("url", Value(*video_url));
                    auto qit = kQualities.find(name);
                    if (qit != kQualities.end())
                        fmt.set("quality", Value(qit->second));
                    fmt.set("ext", Value(ext == "m3u8" ? "mp4" : ext));
                    fmt.set("protocol", Value(ext == "m3u8"
                                                  ? "m3u8_native"
                                                  : "https"));
                    auto rit = kResolutions.find(name);
                    if (rit != kResolutions.end())
                        for (const auto& [k, v] :
                             parse_resolution(rit->second))
                            fmt.set(k, Value(v));
                    formats.as_array().push_back(std::move(fmt));
                } else if (ctx.screen) {
                    // _login_hint() not ported (see header).
                    auto fit = kFormats.find(name);
                    ctx.screen(
                        "\"" +
                        (fit != kFormats.end() ? fit->second : name) +
                        "\" format may require logging in.");
                }
            }
        }

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("formats", std::move(formats));
        const Value* data = a_get(video_info, "DATA");
        if (data && data->is_object()) {
            const Value* content = a_get(*data, "content");
            if (content && content->is_object()) {
                a_set_str(out, "title", a_str_field(*content, "title"));
                a_set_str(out, "uploader",
                          a_str_field(*content, "author"));
                if (const Value* v = a_get(*content, "up_id"))
                    a_set_str(out, "uploader_id", str_or_none(*v));
                a_set_ll(out, "duration",
                         a_int_field(*content, "video_duration"));
                if (auto v = a_str_field(*content, "video_pic"))
                    a_set_str(out, "thumbnail", url_or_none(*v));
                a_set_ll(out, "timestamp",
                         a_int_field(*content, "create_time"));
                a_set_ll(out, "view_count",
                         a_int_field(*content, "view_num"));
            }
            // tags: ('videoTag', ..., 'tagName', {str}).
            if (const Value* tags = a_get(*data, "videoTag");
                tags && tags->is_array()) {
                Value out_tags = Value::array({});
                for (const Value& tag : tags->as_array())
                    if (auto n = a_str_field(tag, "tagName"))
                        out_tags.as_array().push_back(Value(*n));
                if (!out_tags.as_array().empty())
                    out.set("tags", std::move(out_tags));
            }
        }
        return out;
    }
};

// ===== francetv =====
// Deviations from Python (also noted inline):
//  - FranceTVIE (francetv:<id>) is not ported/registered here
//    (see file header); Site/Info return its url_result with
//    the smuggled hostname exactly as upstream
//    FranceTVBaseInfoExtractor._make_url_result builds it, with
//    ie_key hint "FranceTV" (class-name convention; upstream
//    hint is 'francetv'). Its geo-restriction (_GEO_COUNTRIES
//    FR), DRM, tokenized-manifest and HEAD geo checks are
//    therefore not in this draft at all.
//  - FranceTVInfo inlines DailymotionIE._extract_embed_urls
//    (Dailymotion is registered in group21, but its embed
//    helper is file-local there). The (?ix) embed pattern is
//    flattened and its swf/(?!video) negative lookahead is
//    dropped (PyRegex has no lookahead), so an iframe pointing
//    at dailymotion.*/swf/video or .../swf/videofoo is yielded
//    here where upstream's suitable() check rejects it (the
//    embed regex itself still matches upstream, then
//    suitable() drops it; swf/video/<id> matches both via the
//    swf/video/ branch). The script-player pattern's tempered dot
//    (?:(?!\1).)+ becomes [^"']* (excludes both quotes, not
//    just the matching one). update_url(query=...) is
//    replicated as replace-the-query-string, keeping any
//    fragment.
//  - find_element(tag='(button|div)', attr='data-cy',
//    value='francetv-player-wrapper') is replicated by scanning
//    button/div tags in document order and checking
//    extract_attributes; only the first matching element is
//    consulted, as upstream, and a missing id falls through to
//    the regex chain.
//  - Null keys dropped: playlist title/id on the Dailymotion
//    playlist_result (upstream passes neither). Always
//    present: _type/url/ie_key/id on url_results.
//  - _EMBED_REGEX: neither class defines one upstream.

// Python urllib.parse.urlparse(url).hostname: lowercased host
// without userinfo/port; "" when there is no netloc (upstream
// None, which smuggle_url would serialize as null; the page
// URLs here always have a host).
std::string a_hostname(const std::string& url) {
    size_t start = url.find("://");
    start = start == std::string::npos ? 0 : start + 3;
    size_t end = url.find_first_of("/?#", start);
    std::string netloc = url.substr(
        start, end == std::string::npos ? std::string::npos
                                        : end - start);
    size_t at = netloc.rfind('@');
    if (at != std::string::npos) netloc = netloc.substr(at + 1);
    if (!netloc.empty() && netloc[0] == '[') {
        size_t close = netloc.find(']');
        netloc = close == std::string::npos
                     ? netloc
                     : netloc.substr(1, close - 1);
    } else {
        size_t colon = netloc.find(':');
        if (colon != std::string::npos) netloc = netloc.substr(0, colon);
    }
    for (char& c : netloc)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return netloc;
}

struct FranceTVBase {
    // Python: FranceTVBaseInfoExtractor._make_url_result.
    static Value make_url_result(
        const std::string& video_id_in,
        const std::optional<std::string>& url = std::nullopt) {
        // for compat with old @catalog IDs
        std::string video_id = video_id_in.substr(
            0, video_id_in.find('@'));
        std::string full_id = "francetv:" + video_id;
        if (url) {
            Value data = Value::object(
                {{"hostname", Value(a_hostname(*url))}});
            full_id = smuggle_url(full_id, data);
        }
        return url_result(full_id, std::string("FranceTV"), video_id);
    }
};

// DailymotionIE._VALID_URL flattened from (?ix), with the
// swf/(?!video) lookahead dropped (see header). Used only for
// the suitable() check in the embed scan below.
const char* kADailymotionValid =
    R"RE((?i)(?:https?:)?//(?:dai\.ly/|(?:(?:(?:www|touch|geo)\.)?dailymotion\.[a-z]{2,3}|(?:www\.)?lequipe\.fr)/(?:swf/|(?:(?:crawler|embed|swf)/)?video/|player(?:/[\da-z]+)?\.html\?(?:video|(?P<is_playlist>playlist))=))(?P<id>[^/?_&#]+)(?:[\w-]*\?playlist=(?P<playlist_id>x[0-9a-z]+))?)RE";

// Python: DailymotionIE._extract_embed_urls(url, webpage),
// inlined (see header). Order: _EMBED_REGEX matches, then
// DM.player ids, then script-player data-video/data-playlist.
std::vector<std::string> a_dailymotion_embed_urls(
    const std::string& url, const std::string& webpage) {
    std::vector<std::string> out;
    // super()._extract_embed_urls: _EMBED_REGEX is
    // rf'(?ix)<(?:(?:embed|iframe)[^>]+?src=|input[^>]+id=
    // [\'"]dmcloudUrlEmissionSelect[\'"][^>]+value=)["\']
    // (?P<url>{_VALID_URL[5:]})' flattened. The url group is
    // capture 1; the nested is_playlist/id/playlist_id groups
    // follow it.
    std::string embed_pattern =
        std::string(
            R"RE((?i)<(?:(?:embed|iframe)[^>]+?src=|input[^>]+id=['"]dmcloudUrlEmissionSelect['"][^>]+value=)["'](?P<url>)RE") +
        // _VALID_URL[5:] with (?i) already applied and the
        // lookahead dropped: same body as kADailymotionValid
        // minus its (?i) prefix.
        std::string(kADailymotionValid).substr(4) + ")";
    PyRegex suitable_rx(std::string("^") + kADailymotionValid);
    for (const auto& m : findall_regex(embed_pattern, webpage)) {
        if (m.size() < 2 || m[1].empty()) continue;
        // urljoin(url, unescapeHTML(embed_url)); suitable check.
        auto joined = urljoin(url, unescape_html(m[1]));
        std::string embed_url = joined ? *joined : unescape_html(m[1]);
        RegexMatch sm;
        if (suitable_rx.search_match(embed_url, sm))
            out.push_back(embed_url);
    }
    for (const auto& m : findall_regex(
             R"RE((?s)DM\.player\([^,]+,\s*{.*?video['"]?\s*:\s*["']?(?P<id>[0-9a-zA-Z]+).+?}\s*\);)RE",
             webpage)) {
        if (m.size() < 2 || m[1].empty()) continue;
        out.push_back("https://www.dailymotion.com/embed/video/" + m[1]);
    }
    for (const auto& m : findall_regex(
             R"RE((?s)<script [^>]*\bsrc=(["'])(?:https?:)?//[\w-]+\.dailymotion\.com/player/[^"']*\1[^>]*>)RE",
             webpage)) {
        if (m.empty()) continue;
        Value attrs = extract_attributes(m[0]);
        auto src = a_str_field(attrs, "src");
        std::optional<std::string> player_url =
            src ? url_or_none(*src) : std::nullopt;
        if (!player_url) continue;
        std::string p = a_replace_all(*player_url, ".js", ".html");
        if (a_startswith(p, "//")) p = "https:" + p;
        std::optional<std::string> query;
        if (auto v = a_str_field(attrs, "data-video"); v && !v->empty())
            query = "video=" + *v;
        else if (auto v = a_str_field(attrs, "data-playlist");
                 v && !v->empty())
            query = "playlist=" + *v;
        else
            continue;
        // update_url(player_url, query=query_string).
        std::string fragment;
        if (size_t hash = p.find('#'); hash != std::string::npos) {
            fragment = p.substr(hash);
            p = p.substr(0, hash);
        }
        if (size_t q = p.find('?'); q != std::string::npos)
            p = p.substr(0, q);
        out.push_back(p + "?" + *query + fragment);
    }
    return out;
}

class FranceTVSiteIE : public InfoExtractor, public FranceTVBase {
public:
    std::string ie_key() const override { return "FranceTVSite"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www\.)?france\.tv|mobile\.france\.tv)/(?:[^/]+/)*(?P<id>[^/]+)\.html)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string display_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", display_id);
        Value nextjs_data =
            search_nextjs_v13_data(*webpage, display_id, true, ctx.warn);
        // get_first(nextjs_data, ('options', 'id', {str})):
        // traverse_obj(nextjs_data, (..., 'options', 'id',
        // {str}), get_all=False) -- the ... branches over the
        // flight segments, so 'options' sits inside a segment.
        std::optional<std::string> video_id;
        if (nextjs_data.is_object()) {
            for (const auto& [segment_key, segment] :
                 nextjs_data.as_object()) {
                (void)segment_key;
                const Value* options = a_get(segment, "options");
                if (!options) continue;
                if (auto id = a_str_field(*options, "id")) {
                    video_id = id;
                    break;
                }
            }
        }
        if (!video_id || video_id->empty())
            throw ExtractorError("Unable to extract video ID");
        return make_url_result(*video_id, url);
    }
};

class FranceTVInfoIE : public InfoExtractor, public FranceTVBase {
public:
    std::string ie_key() const override { return "FranceTVInfo"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www|mobile|france3-regions)\.france(?:tv)?info.fr/(?:[^/?#]+/)*(?P<id>[^/?#&.]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string display_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", display_id);
        std::vector<std::string> dailymotion_urls =
            a_dailymotion_embed_urls(url, *webpage);
        if (!dailymotion_urls.empty()) {
            Value entries = Value::array({});
            for (const std::string& u : dailymotion_urls)
                entries.as_array().push_back(
                    url_result(u, std::string("Dailymotion")));
            return playlist_result(entries);
        }
        std::optional<std::string> video_id =
            player_wrapper_id(*webpage);
        if (!video_id) {
            video_id = a_rx_fatal(
                ctx,
                {R"RE(player\.load[^;]+src:\s*["']([^"']+))RE",
                 R"RE(id-video=([^@]+@[^"]+))RE",
                 R"RE(<a[^>]+href="(?:https?:)?//videos\.francetv\.fr/video/([^@]+@[^"]+)")RE",
                 R"RE((?:data-id|<figure[^<]+\bid)=["']([\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12}))RE"},
                *webpage, "video id");
        }
        return make_url_result(*video_id, url);
    }

private:
    // traverse_obj(webpage, ({find_element(tag='(button|div)',
    // attr='data-cy', value='francetv-player-wrapper', html=True,
    // regex=True)}, {extract_attributes}, 'id')).
    static std::optional<std::string> player_wrapper_id(
        const std::string& webpage) {
        for (const auto& m :
             findall_regex(R"RE(<(?:button|div)\b[^>]*>)RE", webpage)) {
            if (m.empty()) continue;
            Value attrs = extract_attributes(m[0]);
            if (a_str_field(attrs, "data-cy") !=
                std::optional<std::string>("francetv-player-wrapper"))
                continue;
            // First matching element only, as upstream.
            return a_str_field(attrs, "id");
        }
        return std::nullopt;
    }
};

// ===== mediaset =====
// Deviations from Python (also noted inline):
//  - MediasetIE subclasses ThePlatformBaseIE upstream
//    (_TP_TLD='eu'); those helpers are reimplemented here
//    (a_theplatform_smil / a_parse_theplatform_metadata,
//    following the batch4 CBS copy, which followed group36).
//    Duplication is unavoidable while the other copies are
//    file-local; see the file header.
//  - Geo verification headers are not sent and the hdnea2
//    cookie rewrite of m3u8 format URLs is not ported (no
//    cookie/geo support in the injected fetcher; group23/
//    group36/batch4 precedent). GeoLocationBlocked still
//    raises GeoRestrictedError with the SMIL ref abstract, and
//    Mediaset's geo-vs-first error precedence is preserved.
//  - The f4m_params 'g' value is a PLACEHOLDER_* constant
//    (fill from theplatform.py at integration; batch4 CBS kept
//    it verbatim, this draft follows the stricter batch5
//    instruction). transform_rtmp_url (mp4: prefix) is not
//    supported by the shared SMIL parser and is dropped.
//  - Mediaset's _parse_smil_formats_and_subtitles override
//    (vod05t-...mpd src rewrite) IS ported: the SMIL tree is
//    copied and <video src> attributes rewritten before the
//    shared parser runs. Namespace-agnostic local-name
//    matching (upstream restricts to the SMIL default
//    namespace; group36/batch4 precedent). A <video> without
//    src is skipped where upstream raises KeyError.
//  - _EMBED_REGEX (MediasetIE) is not ported.
//  - Null keys dropped: metadata title/episode/description/
//    thumbnail/duration/timestamp/uploader/creators/
//    categories/tags/age_limit/season_number/episode_number/
//    series/location/media_type, caption ext, and the feed
//    update fields when None upstream (description/uploader/
//    uploader_id/view_count/thumbnail, episode fields).
//    Always present: id, formats, subtitles (metadata parse
//    always sets subtitles, then Mediaset overwrites it with
//    the merged SMIL subtitles, as upstream).
//  - Python crashes become ExtractorError/skip: SMIL error
//    <ref> without abstract/src, feed thumbnails/publishInfo
//    values that are not dicts (skipped), MediasetShow feed
//    entries without guid/subBrandDescription, show page
//    without a <title>.
//  - MediasetShow's OnDemandPagedList is eager here: pages of
//    25 are fetched until a short page, capped at 1000 pages
//    (ExtractorError past that; upstream is lazy and uncapped,
//    bounded only by playlist slicing). The playlist title
//    still comes from the first entry's playlist_title.

// Fill from upstream theplatform.py at integration time
// (f4m_params 'g'; not transcribed here).
const char* kAPlaceholderTheplatformF4mG =
    "PLACEHOLDER_THEPLATFORM_F4M_G";

// ---- theplatform.py bits (reimplemented; group23/group36/
// batch4 copies are file-local, see header) ----

// Python re.split(r'[;,]\s?', x) with empty parts filtered by
// the caller (tags traverse filter).
std::vector<std::string> a_split_keywords(const std::string& s) {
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
Value a_parse_theplatform_metadata(const Value& tp) {
    Value info = Value::object({});
    if (!tp.is_object()) {
        info.set("subtitles", Value::object({}));
        return info;
    }
    auto set_str = [&](const std::string& key,
                       const std::string& field) {
        if (auto v = a_str_field(tp, field))
            info.set(key, Value(*v));
    };
    set_str("title", "title");
    set_str("episode", "title");
    set_str("description", "description");
    if (auto t = a_str_field(tp, "defaultThumbnailUrl"))
        a_set_str(info, "thumbnail", url_or_none(*t));
    a_set_num(info, "duration",
              float_or_none(a_field(tp, "duration"), 1000));
    a_set_num(info, "timestamp",
              float_or_none(a_field(tp, "pubDate"), 1000));
    set_str("uploader", "billingCode");
    if (auto a = a_str_field(tp, "author"); a && !a->empty())
        info.set("creators", Value::array({Value(*a)}));
    if (const Value* cats = a_get(tp, "categories");
        cats && cats->is_array()) {
        Value out = Value::array({});
        for (const auto& c : cats->as_array()) {
            if (!c.is_object()) continue;
            auto label = a_str_field(c, "label");
            // Upstream: label in ['category', None].
            if (label && *label != "category") continue;
            if (auto n = a_str_field(c, "name"); n && !n->empty())
                out.as_array().push_back(Value(*n));
        }
        if (!out.as_array().empty()) info.set("categories", out);
    }
    if (auto kw = a_str_field(tp, "keywords"); kw && !kw->empty()) {
        Value tags = Value::array({});
        for (auto& p : a_split_keywords(*kw))
            tags.as_array().push_back(Value(p));
        if (!tags.as_array().empty()) info.set("tags", tags);
    }
    if (const Value* ratings = a_get(tp, "ratings");
        ratings && ratings->is_array()) {
        for (const auto& r : ratings->as_array()) {
            if (!r.is_object()) continue;
            const Value* rating = a_get(r, "rating");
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
        a_set_ll(info, "season_number", int_or_none(*v));
    if (const Value* v = site_field({"episodeNumber", "airOrder"}))
        a_set_ll(info, "episode_number", int_or_none(*v));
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
    if (const Value* chapters = a_get(tp, "chapters");
        chapters && chapters->is_array()) {
        Value out = Value::array({});
        for (const auto& c : chapters->as_array()) {
            if (!c.is_object()) continue;
            Value e = Value::object({});
            a_set_num(e, "start_time",
                      float_or_none(a_field(c, "startTime"), 1000));
            a_set_num(e, "end_time",
                      float_or_none(a_field(c, "endTime"), 1000));
            out.as_array().push_back(e);
        }
        // Ignore pointless single chapters from short videos
        // that span the entire video's duration.
        bool keep = out.as_array().size() > 1;
        if (!keep && !out.as_array().empty()) {
            const Value* en = a_get(out.as_array()[0], "end_time");
            keep = en && en->truthy();
        }
        if (keep) info.set("chapters", out);
    }
    Value subs = Value::object({});
    if (const Value* caps = a_get(tp, "captions");
        caps && caps->is_array()) {
        for (const auto& cap : caps->as_array()) {
            if (!cap.is_object()) continue;
            auto src = a_str_field(cap, "src");
            if (!src || !url_or_none(*src)) continue;
            std::string lang = a_str_field(cap, "lang").value_or("en");
            if (lang.empty()) lang = "en";
            Value* arr = subs.find(lang);
            if (!arr) {
                subs.set(lang, Value::array({}));
                arr = subs.find(lang);
            }
            Value e = Value::object({{"url", Value(*src)}});
            // Upstream emits ext=None when unknown; dropped here.
            a_set_str(e, "ext",
                      mimetype2ext(a_str_field(cap, "type")));
            arr->as_array().push_back(e);
        }
    }
    info.set("subtitles", subs);
    return info;
}

// Recursive SMIL element search by local name (namespace-
// agnostic; see header).
void a_smil_collect(const XmlNode& node, const std::string& local,
                    std::vector<const XmlNode*>& out) {
    for (const auto& c : node.children) {
        if (c.local == local) out.push_back(&c);
        a_smil_collect(c, local, out);
    }
}
std::vector<const XmlNode*> a_smil_find_all(const XmlNode& root,
                                            const std::string& local) {
    std::vector<const XmlNode*> out;
    if (root.local == local) out.push_back(&root);
    a_smil_collect(root, local, out);
    return out;
}

// MediasetIE._parse_smil_formats_and_subtitles override: strip
// the query (and the vod05 't') from Akamai mpd <video src>s
// before the shared parser runs. Mutates a copy of the tree.
void a_mediaset_rewrite_smil(XmlNode& node) {
    if (node.local == "video") {
        auto it = node.attrib.find("src");
        if (it != node.attrib.end()) {
            static const PyRegex rx(
                R"RE((https?://vod05)t(-mediaset-it\.akamaized\.net/.+?\.mpd)\?.+)RE");
            it->second = rx.subn(R"(\1\2)", it->second).first;
        }
    }
    for (auto& c : node.children) a_mediaset_rewrite_smil(c);
}

// Python ThePlatformBaseIE._extract_theplatform_smil with
// _TP_TLD='eu' and Mediaset's src rewrite. Geo headers /
// hdnea2 cookie rewrite not ported (see header).
std::pair<std::vector<Value>, Value> a_theplatform_smil(
    ExtractContext& ctx, const std::string& smil_url,
    const std::string& video_id) {
    std::string url = update_url_query(smil_url, {{"format", {"SMIL"}}});
    auto doc = download_xml_doc(ctx.fetch, url, video_id, true, false, ctx.shared_manifest_budget(), ctx.warn);
    if (!doc)
        throw ExtractorError("Unable to download SMIL data", false, "",
                             video_id);
    XmlNode meta = doc->first;
    // Error <ref src=...>: exception <param> decides.
    for (const XmlNode* ref : a_smil_find_all(meta, "ref")) {
        if (!ref->attr("src")) continue;
        std::optional<std::string> exception;
        for (const XmlNode* param : a_smil_find_all(*ref, "param")) {
            auto name = param->attr("name");
            if (name && *name == "exception") {
                exception = param->attr("value");
                break;
            }
        }
        if (exception) {
            std::string abstract = ref->attr("abstract").value_or("");
            if (*exception == "GeoLocationBlocked")
                throw GeoRestrictedError(abstract, {});
            auto src = ref->attr("src");
            if (src && a_startswith(
                           *src, "http://link.theplatform.eu/s/"
                                 "errorFiles/Unavailable."))
                throw ExtractorError(abstract, true, "", video_id);
        }
        break;  // find_xpath_attr: first ref with src only
    }
    a_mediaset_rewrite_smil(meta);
    ManifestDeps deps = ctx.manifest_deps();
    ManifestOpts opts;
    // the parameters are from syfy.com, other sites may use
    // others, they also work for nbc.com (theplatform.py).
    opts.f4m_params = {{"g", kAPlaceholderTheplatformF4mG},
                       {"hdcore", "3.0.3"}};
    return parse_smil_formats_and_subtitles(meta, smil_url, video_id,
                                            deps, opts);
}

// Python ThePlatformBaseIE._extract_theplatform_metadata with
// _TP_TLD='eu'.
Value a_extract_theplatform_metadata(ExtractContext& ctx,
                                     const std::string& tp_path,
                                     const std::string& video_id) {
    auto data = download_json(ctx.fetch,
                              "https://link.theplatform.eu/s/" + tp_path,
                              video_id, std::nullopt, true,
                              std::nullopt, {}, {{"format", "preview"}},
                              nullptr, ctx.warn);
    return a_parse_theplatform_metadata(
        data ? *data : Value::object({}));
}

struct MediasetBase {
    // Python: MediasetIE._check_drm_formats. Mutates tp_formats
    // (has_drm flags) and may append nodrm m3u8 formats.
    static void check_drm_formats(ExtractContext& ctx,
                                  std::vector<Value>& tp_formats,
                                  const std::string& video_id) {
        bool has_nondrm = false;
        std::string drm_manifest;
        for (Value& f : tp_formats) {
            auto manifest = a_str_field(f, "manifest_url");
            if (manifest && a_contains(*manifest, "_sampleaes/")) {
                if (drm_manifest.empty()) drm_manifest = *manifest;
                f.set("has_drm", Value(true));
            }
            const Value* has_drm = a_get(f, "has_drm");
            if (!(has_drm && has_drm->truthy()) && manifest &&
                !manifest->empty())
                has_nondrm = true;
        }
        static const PyRegex rx(R"RE(_sampleaes/(\w+)_fp_)RE");
        std::string nodrm_manifest =
            rx.subn(R"(/\1_no_)", drm_manifest).first;
        if (has_nondrm || nodrm_manifest == drm_manifest) return;
        M3u8Opts opts;
        opts.m3u8_id = "hls";
        opts.fatal = false;
        auto fmts = ctx.m3u8_formats(nodrm_manifest, video_id, opts);
        tp_formats.insert(tp_formats.end(), fmts.begin(), fmts.end());
    }
};

class MediasetIE : public InfoExtractor, public MediasetBase {
public:
    std::string ie_key() const override { return "Mediaset"; }
    std::string valid_url() const override {
        // (?x) flattened; _GUID_RE = F[0-9A-Z]{15}.
        return R"RE((?:mediaset:|https?://(?:\w+\.)+mediaset\.it/(?:(?:video|on-demand|movie)/(?:[^/]+/)+[^/]+_|player/(?:v\d+/)?index\.html\?\S*?\bprogramGuid=))(?P<id>F[0-9A-Z]{15}))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string guid = match_id(url).value_or("");
        std::string tp_path = "PR1GhC/media/guid/2702976343/" + guid;
        Value info = a_extract_theplatform_metadata(ctx, tp_path, guid);

        std::vector<Value> formats;
        Value subtitles = Value::object({});
        // first_e / geo_e, preserving type + expected flag for
        // the re-raise (upstream rethrows the error object,
        // with orig_msg rewritten for the DRM case).
        struct StoredError {
            bool set = false;
            bool geo = false;
            bool expected = false;
            std::string msg;
            std::vector<std::string> countries;
        };
        StoredError first_e, geo_e;
        const std::string asset_type =
            "geoNo:HD,browser,geoIT|geoNo:HD,geoIT|geoNo:SD,browser,"
            "geoIT|geoNo:SD,geoIT|geoNo|HD|SD";
        // TODO: fixup ISM+none manifest URLs (upstream TODO)
        for (const char* f : {"MPEG4", "MPEG-DASH", "M3U"}) {
            std::pair<std::vector<Value>, Value> result;
            try {
                result = a_theplatform_smil(
                    ctx,
                    update_url_query(
                        "http://link.theplatform.eu/s/" + tp_path,
                        {{"mbr", {"true"}},
                         {"formats", {f}},
                         {"assetTypes", {asset_type}}}),
                    guid);
            } catch (const GeoRestrictedError& e) {
                StoredError stored{true, true, e.expected, e.what(),
                                   e.countries};
                if (stored.msg ==
                    "None of the available releases match the "
                    "specified AssetType, ProtectionScheme, and/or "
                    "Format preferences")
                    stored.msg = "This video is DRM protected";
                if (!geo_e.set) geo_e = stored;
                if (!first_e.set) first_e = stored;
                continue;
            } catch (const ExtractorError& e) {
                StoredError stored{true, false, e.expected, e.what(),
                                   {}};
                if (stored.msg ==
                    "None of the available releases match the "
                    "specified AssetType, ProtectionScheme, and/or "
                    "Format preferences")
                    stored.msg = "This video is DRM protected";
                if (!first_e.set) first_e = stored;
                continue;
            }
            check_drm_formats(ctx, result.first, guid);
            formats.insert(formats.end(), result.first.begin(),
                           result.first.end());
            subtitles = merge_subtitles({subtitles, result.second});
        }
        if ((first_e.set || geo_e.set) && formats.empty()) {
            const StoredError& e = geo_e.set ? geo_e : first_e;
            if (e.geo) throw GeoRestrictedError(e.msg, e.countries);
            throw ExtractorError(e.msg, e.expected, "", guid);
        }

        auto feed_data = ctx.json(
            "https://feed.entertainment.tv.theplatform.eu/f/PR1GhC/"
            "mediaset-prod-all-programs-v2/guid/-/" +
                guid,
            guid, false);
        if (feed_data && feed_data->truthy() &&
            feed_data->is_object()) {
            const Value* publish_info =
                a_get(*feed_data, "mediasetprogram$publishInfo");
            const Value* thumbnails = a_get(*feed_data, "thumbnails");
            std::optional<std::string> thumbnail;
            if (thumbnails && thumbnails->is_object()) {
                for (const auto& [key, value] :
                     thumbnails->as_object()) {
                    if (a_startswith(key, "image_keyframe_poster-")) {
                        thumbnail = a_str_field(value, "url");
                        break;
                    }
                }
            }
            // info.update({...}) with null-drop (a_update_drop).
            const Value* description = a_get(info, "description");
            if (!(description && description->truthy()))
                description = a_get(*feed_data, "description");
            if (!(description && description->truthy()))
                description = a_get(*feed_data, "longDescription");
            // Copy before updating: description may point into
            // info itself.
            Value description_copy =
                description ? description->deep_copy() : Value();
            a_update_drop(info, "description",
                          description_copy.is_null()
                              ? nullptr
                              : &description_copy);
            a_update_drop(info, "uploader",
                          publish_info
                              ? a_get(*publish_info, "description")
                              : nullptr);
            a_update_drop(info, "uploader_id",
                          publish_info
                              ? a_get(*publish_info, "channel")
                              : nullptr);
            if (auto v = a_int_field(
                    *feed_data, "mediasetprogram$numberOfViews"))
                info.set("view_count", Value(*v));
            else
                info.erase("view_count");
            if (thumbnail)
                info.set("thumbnail", Value(*thumbnail));
            else
                info.erase("thumbnail");

            if (a_str_field(*feed_data, "programType") ==
                std::optional<std::string>("episode")) {
                if (auto v =
                        a_int_field(*feed_data, "tvSeasonEpisodeNumber"))
                    info.set("episode_number", Value(*v));
                else
                    info.erase("episode_number");
                if (auto v = a_int_field(*feed_data, "tvSeasonNumber"))
                    info.set("season_number", Value(*v));
                else
                    info.erase("season_number");
                a_update_drop(
                    info, "series",
                    a_get(*feed_data, "mediasetprogram$brandTitle"));
            }
        }

        Value formats_value = Value::array({});
        for (auto& f : formats)
            formats_value.as_array().push_back(std::move(f));
        info.set("id", Value(guid));
        info.set("formats", std::move(formats_value));
        info.set("subtitles", std::move(subtitles));
        return info;
    }
};

class MediasetShowIE : public InfoExtractor, public MediasetBase {
public:
    std::string ie_key() const override { return "MediasetShow"; }
    std::string valid_url() const override {
        // (?x) flattened; note the trailing $ anchor upstream.
        return R"RE(https?://(\w+\.)+mediaset\.it/(?:fiction|programmi-tv|serie-tv|kids)/(?:.+?/)?(?:[a-z-]+)_SE(?P<id>\d{12})(?:,ST(?P<st>\d{12}))?(?:,sb(?P<sb>\d{9}))?$)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        std::string playlist_id = named["id"];
        std::optional<std::string> st, sb;
        if (auto it = named.find("st"); it != named.end()) st = it->second;
        if (auto it = named.find("sb"); it != named.end()) sb = it->second;
        if (!sb) {
            std::string page_id = st ? *st : playlist_id;
            auto page = ctx.webpage(url, page_id);
            if (!page)
                throw ExtractorError("Unable to download webpage",
                                     false, "", page_id);
            Value entries = Value::array({});
            for (const auto& m : findall_regex(
                     R"RE(href="([^<>=]+SE\d{12},ST\d{12},sb\d{9})">[^<]+<)RE",
                     *page)) {
                if (m.size() < 2) continue;
                auto joined = urljoin(
                    "https://mediasetinfinity.mediaset.it", m[1]);
                entries.as_array().push_back(
                    url_result(joined ? *joined : m[1]));
            }
            auto raw_title = html_extract_title(*page);
            if (!raw_title)
                throw ExtractorError("Unable to extract title", false,
                                     "", page_id);
            std::string title =
                a_strip(raw_title->substr(0, raw_title->find('|')));
            return playlist_result(entries, page_id, title);
        }
        // OnDemandPagedList, eager + capped (see header).
        Value entries = Value::array({});
        for (int page = 0; page < 1000; ++page) {
            std::vector<Value> page_entries =
                fetch_page(ctx, *sb, page);
            size_t n = page_entries.size();
            for (auto& e : page_entries)
                entries.as_array().push_back(std::move(e));
            if (static_cast<int>(n) < kPageSize) {
                // try_get(entries, lambda x: x[0]['playlist_title'])
                std::optional<std::string> title;
                if (!entries.as_array().empty())
                    title = a_str_field(entries.as_array()[0],
                                        "playlist_title");
                return playlist_result(entries, *sb, title);
            }
        }
        throw ExtractorError(
            "Pagination exceeded 1000 pages (safety cap)", false, "",
            *sb);
    }

private:
    static constexpr int kPageSize = 25;  // _PAGE_SIZE
    // Python: _fetch_page (one page of url_results).
    static std::vector<Value> fetch_page(ExtractContext& ctx,
                                         const std::string& sb,
                                         int page) {
        long long lower = static_cast<long long>(page) * kPageSize + 1;
        long long upper = lower + kPageSize - 1;
        std::string url =
            "https://feed.entertainment.tv.theplatform.eu/f/PR1GhC/"
            "mediaset-prod-all-programs-v2?byCustomValue={subBrandId}{" +
            sb +
            "}&sort=:publishInfo_lastPublished|desc,"
            "tvSeasonEpisodeNumber|desc&range=" +
            std::to_string(lower) + "-" + std::to_string(upper);
        auto content = ctx.json(url, sb);
        if (!content)
            throw ExtractorError("Unable to download feed JSON", false,
                                 "", sb);
        std::vector<Value> entries;
        const Value* list = a_get(*content, "entries");
        if (list && list->is_array()) {
            for (const Value& entry : list->as_array()) {
                std::string guid = a_require_str(entry, "guid", sb);
                std::string sub_brand = a_require_str(
                    entry, "mediasetprogram$subBrandDescription", sb);
                Value extra = Value::object(
                    {{"playlist_title", Value(sub_brand)}});
                entries.push_back(url_result("mediaset:" + guid,
                                             std::nullopt, std::nullopt,
                                             std::nullopt, false,
                                             extra));
            }
        }
        return entries;
    }
};

// ===== onet (OnetChannel + OnetPl only) =====
// Deviations from Python (also noted inline):
//  - Onet/OnetMVP are already registered in group19 and are
//    not ported again (see file header); OnetChannel's entries
//    hint "Onet" and OnetPl hints "OnetMVP" (class-name
//    convention; upstream ie_key()s are 'onet.tv'/'onetmvp').
//    OnetBaseIE's helpers are reimplemented here as a plain
//    struct (group19's onet_* copies are file-local there;
//    this copy follows upstream more closely where group19
//    diverged: no url_or_none filter on format URLs, og title/
//    description fallback order, raw duration value).
//  - _extract_from_id's error prefix is the instance IE_NAME
//    upstream ('onet.tv:channel said: ...' for OnetChannel);
//    kept verbatim here even though ie_key() differs.
//  - Null keys dropped: description/duration/timestamp when
//    None upstream, format abr/height/width/vbr, playlist
//    title/description. Always present: id, title, formats
//    (single video), _type/entries (channel playlist).
//  - Python crashes become ExtractorError/skip: API error
//    payload without message, response without result['0'] /
//    formats dict / meta dict / title (og and meta both
//    missing), format entries that are not dicts or whose url
//    is not a string (skipped), currentClip without string
//    ckmId/url.
//  - No pagination upstream (channel entries come from the
//    single channel page); _yes_playlist uses the shared
//    helper with ctx.params (noplaylist) and ctx.screen.
//  - _EMBED_REGEX: neither class defines one upstream.

struct OnetBase {
    // Python: OnetBaseIE._search_mvp_id (fatal).
    static std::string search_mvp_id(ExtractContext& ctx,
                                     const std::string& webpage) {
        auto id = a_rx_group(ctx, {R"RE(id=(["'])mvp:(?P<id>.+?)\1)RE"},
                             webpage, "mvp id", "id", true);
        if (!id) throw RegexNotFoundError("Unable to extract mvp id");
        return *id;
    }

    // Python: OnetBaseIE._extract_from_id. ie_name is the
    // upstream IE_NAME used in the error prefix.
    static Value extract_from_id(
        ExtractContext& ctx, const std::string& video_id,
        const std::optional<std::string>& webpage = std::nullopt,
        const std::string& ie_name = "onet.tv:channel") {
        auto response = ctx.json(
            "http://qi.ckm.onetapi.pl/", video_id, true, std::nullopt,
            {{"body[id]", video_id},
             {"body[jsonrpc]", "2.0"},
             {"body[method]", "get_asset_detail"},
             {"body[params][ID_Publikacji]", video_id},
             {"body[params][Service]", "www.onet.pl"},
             {"content-type", "application/jsonp"},
             {"x-onet-app", "player.front.onetapi.pl"}});
        if (!response)
            throw ExtractorError("Unable to download asset JSON", false,
                                 "", video_id);
        if (const Value* error = a_get(*response, "error");
            error && error->truthy()) {
            auto msg = a_str_field(*error, "message");
            throw ExtractorError(
                ie_name + " said: " + (msg ? *msg : a_py_str(error)),
                true, "", video_id);
        }
        const Value* video = nullptr;
        if (const Value* result = a_get(*response, "result"))
            video = a_get(*result, "0");
        if (!video || !video->is_object())
            throw ExtractorError("Unable to extract video data", false,
                                 "", video_id);

        Value formats = Value::array({});
        const Value* formats_dicts = a_get(*video, "formats");
        if (!formats_dicts || !formats_dicts->is_object())
            throw ExtractorError("Unable to extract formats", false,
                                 "", video_id);
        for (const auto& [format_type, formats_dict] :
             formats_dicts->as_object()) {
            if (!formats_dict.is_object()) continue;
            for (const auto& [format_id, format_list] :
                 formats_dict.as_object()) {
                if (!format_list.is_array()) continue;
                for (const Value& f : format_list.as_array()) {
                    auto video_url = a_str_field(f, "url");
                    if (!video_url || video_url->empty()) continue;
                    std::string ext = determine_ext(*video_url)
                                          .value_or("unknown_video");
                    if (a_startswith(format_id, "ism")) {
                        ManifestOpts opts;
                        opts.ism_id = "mss";
                        opts.fatal = false;
                        auto fmts =
                            ctx.ism_formats(*video_url, video_id, opts);
                        for (auto& fmt : fmts)
                            formats.as_array().push_back(std::move(fmt));
                    } else if (ext == "mpd") {
                        ManifestOpts opts;
                        opts.mpd_id = "dash";
                        opts.fatal = false;
                        auto fmts =
                            ctx.mpd_formats(*video_url, video_id, opts);
                        for (auto& fmt : fmts)
                            formats.as_array().push_back(std::move(fmt));
                    } else if (a_startswith(format_id, "hls")) {
                        M3u8Opts opts;
                        opts.ext = "mp4";
                        opts.entry_protocol = "m3u8_native";
                        opts.m3u8_id = "hls";
                        opts.fatal = false;
                        auto fmts =
                            ctx.m3u8_formats(*video_url, video_id, opts);
                        for (auto& fmt : fmts)
                            formats.as_array().push_back(std::move(fmt));
                    } else {
                        Value http_f = Value::object({});
                        http_f.set("url", Value(*video_url));
                        http_f.set("format_id", Value(format_id));
                        a_set_num(http_f, "abr",
                                  float_or_none(
                                      a_field(f, "audio_bitrate")));
                        if (format_type == "audio") {
                            http_f.set("vcodec", Value("none"));
                        } else {
                            a_set_ll(http_f, "height",
                                     a_int_field(
                                         f, "vertical_resolution"));
                            a_set_ll(http_f, "width",
                                     a_int_field(
                                         f, "horizontal_resolution"));
                            a_set_num(http_f, "vbr",
                                      float_or_none(
                                          a_field(f, "video_bitrate")));
                        }
                        formats.as_array().push_back(std::move(http_f));
                    }
                }
            }
        }

        const Value* meta = a_get(*video, "meta");
        Value empty_meta = Value::object({});
        if (!meta || !meta->is_object()) meta = &empty_meta;

        SearchOpts og_opts;
        og_opts.fatal = false;
        og_opts.default_value = Value();  // default=None
        og_opts.warn = ctx.warn;
        std::optional<std::string> title, description;
        if (webpage) {
            title = og_search_title(*webpage, og_opts);
            description =
                og_search_description(*webpage, og_opts);
        }
        if (!title || title->empty()) title = a_str_field(*meta, "title");
        if (!title)
            throw ExtractorError("Unable to extract title", false, "",
                                 video_id);
        if (!description || description->empty())
            description = a_str_field(*meta, "description");
        // duration = meta.get('length') or meta.get('lenght')
        const Value* duration = a_get(*meta, "length");
        if (!(duration && duration->truthy()))
            duration = a_get(*meta, "lenght");
        std::optional<long long> timestamp;
        if (auto add_date = a_str_field(*meta, "addDate"))
            timestamp = parse_iso8601(*add_date, ' ');

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("title", Value(*title));
        a_set_str(out, "description", description);
        a_set_value(out, "duration", duration);
        a_set_ll(out, "timestamp", timestamp);
        out.set("formats", std::move(formats));
        return out;
    }
};

class OnetChannelIE : public InfoExtractor, public OnetBase {
public:
    std::string ie_key() const override { return "OnetChannel"; }
    std::string valid_url() const override {
        // OnetBaseIE._URL_BASE_RE + r'(?P<id>[a-z]+)(?:[?#]|$)'
        return R"RE(https?://(?:(?:www\.)?onet\.tv|onet100\.vod\.pl)/[a-z]/(?P<id>[a-z]+)(?:[?#]|$))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string channel_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, channel_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", channel_id);
        std::string clip_json = a_rx_fatal(
            ctx, {R"RE(var\s+currentClip\s*=\s*({[^}]+}))RE"}, *webpage,
            "video info");
        // js_to_json(re.sub(r"'\s*\+\s*'", '', s))
        auto parsed = parse_json_ie(
            clip_json, channel_id,
            [](const std::string& s) {
                static const PyRegex concat(R"RE('\s*\+\s*')RE");
                return js_to_json(concat.subn("", s).first);
            },
            true, "", false, ctx.warn);
        if (!parsed || !parsed->is_object())
            throw ExtractorError("Unable to extract video info", false,
                                 "", channel_id);
        std::string video_id = remove_start(
            a_require_str(*parsed, "ckmId", channel_id), "mvp:");
        std::string video_name =
            url_basename(a_require_str(*parsed, "url", channel_id));

        if (!yes_playlist(ctx.params, channel_id, video_name, Value(),
                          "channel", "video", ctx.screen))
            return extract_from_id(ctx, video_id, webpage);

        Value entries = Value::array({});
        for (const auto& m : findall_regex(
                 R"RE(<a[^>]+href=['"](https?://(?:(?:www\.)?onet\.tv|onet100\.vod\.pl)/[a-z]/[a-z]+/[0-9a-z-]+/[0-9a-z]+))RE",
                 *webpage)) {
            if (m.size() < 2) continue;
            entries.as_array().push_back(
                url_result(m[1], std::string("Onet")));
        }
        auto channel_title = get_element_by_class("o_channelName",
                                                  *webpage);
        auto channel_description =
            get_element_by_class("o_channelDesc", *webpage);
        return playlist_result(
            entries, channel_id,
            channel_title ? strip_or_none(Value(*channel_title))
                          : std::nullopt,
            channel_description
                ? strip_or_none(Value(*channel_description))
                : std::nullopt);
    }
};

class OnetPlIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "OnetPl"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:[^/]+\.)?(?:onet|businessinsider\.com|plejada)\.pl/(?:[^/]+/)+(?P<id>[0-9a-z]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        std::optional<std::string> mvp_id =
            search_mvp_id(ctx, *webpage, false);
        if (!mvp_id) {
            std::string pulsembed_url = a_rx_group(
                                            ctx,
                                            {R"RE(data-src=(["'])(?P<url>(?:https?:)?//pulsembed\.eu/.+?)\1)RE"},
                                            *webpage, "pulsembed url",
                                            "url", true)
                                            .value_or("");
            auto pulsembed_page =
                ctx.webpage(pulsembed_url, video_id);
            if (!pulsembed_page)
                throw ExtractorError(
                    "Unable to download pulsembed webpage", false, "",
                    video_id);
            mvp_id = search_mvp_id(ctx, *pulsembed_page, true);
        }
        return url_result("onetmvp:" + *mvp_id,
                          std::string("OnetMVP"), *mvp_id);
    }

private:
    // Python: OnetPlIE._search_mvp_id (note: different pattern
    // from OnetBaseIE's).
    static std::optional<std::string> search_mvp_id(
        ExtractContext& ctx, const std::string& webpage, bool fatal) {
        if (fatal)
            return a_rx_fatal(
                ctx, {R"RE(data-(?:params-)?mvp=["'](\d+\.\d+))RE"},
                webpage, "mvp id");
        return a_rx(ctx, {R"RE(data-(?:params-)?mvp=["'](\d+\.\d+))RE"},
                    webpage, "mvp id");
    }
};

}  // namespace

void register_batch5_a_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Order is not load-bearing (pairwise disjoint; see header).
    out.push_back(std::make_shared<DouyuTVIE>());
    out.push_back(std::make_shared<DouyuShowIE>());
    out.push_back(std::make_shared<FranceTVSiteIE>());
    out.push_back(std::make_shared<FranceTVInfoIE>());
    out.push_back(std::make_shared<MediasetIE>());
    out.push_back(std::make_shared<MediasetShowIE>());
    out.push_back(std::make_shared<OnetChannelIE>());
    out.push_back(std::make_shared<OnetPlIE>());
}

}  // namespace ytdlp

// Site extractors, name-based batch5 (draft part B): patreon
// (patreon.py, 751 lines upstream) + pbs (pbs.py, 814 lines) +
// pluralsight (pluralsight.py, 484 lines). See extractor_base.hpp
// and the batch4 group file
// (extractors_redgifs_rtvcplay_safari_weibo_wistia_abematv_
// archiveorg_cbs.cpp) for the conventions. Deviations from
// Python are noted inline and in the header blocks below. All
// network access goes through the injected fetcher; tests serve
// canned fixtures only, no real site is contacted.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the
// batch5 group file inside `namespace ytdlp { namespace { ... } }`
// (splitting at the three site banners if other parts land
// between them) and declaring register_batch5_b_extractors() in
// the group header. It includes only public helper headers; no
// core/shared files were edited for this draft. Helper names
// are b_-prefixed to avoid collisions with the other batch5
// parts.
//
// Classes (6 registered; definitions in upstream file order):
//   patreon.py: Patreon, PatreonCampaign.
//     PatreonBaseIE is a plain struct (not registered).
//   pbs.py: PBS, PBSKids.
//   pluralsight.py: Pluralsight, PluralsightCourse.
//     PluralsightBaseIE is a plain struct (not registered).
// ie_key() is the class name without 'IE' everywhere, NOT
// IE_NAME (so PatreonCampaign / PBSKids / PluralsightCourse,
// not 'patreon:campaign' / 'pbskids' / 'pluralsight:course');
// url_result ie_key hints use the same convention, as in
// batch1-4. Upstream PatreonCampaignIE yields url_result(...,
// PatreonIE) (hint 'patreon'), PBSIE yields url_result(...,
// 'PBS', ...) (already matching), and PluralsightCourseIE
// yields ie_key=PluralsightIE.ie_key() ('pluralsight'); here
// those hints are 'Patreon' / 'PBS' / 'Pluralsight'. Patreon's
// Vimeo embed hint is 'Vimeo', matching upstream VimeoIE.
//
// Registration order IS load-bearing for patreon, and only
// there:
//   Patreon, PatreonCampaign, PBS, PBSKids,
//   Pluralsight, PluralsightCourse
// PatreonCampaign's upstream _VALID_URL guards the vanity with
// the negative lookahead (?!creation[?/]|posts/|rss[?/]), which
// PyRegex cannot express, so the lookahead is dropped here
// (the (?x) pattern is flattened equivalently). The widened
// pattern also matches creation?hid=<id> (vanity 'creation'
// followed by '?'), which is Patreon's own URL form, so
// Patreon must register before PatreonCampaign. That is also
// upstream definition order; upstream _extractors.py order
// was not consulted and the lookahead makes it moot there.
// Side effects of dropping the lookahead: patreon.com/rss?x,
// patreon.com/creation/<x> (vanity 'creation', then /posts
// fails and the end anchor fails, so actually no match) and
// patreon.com/posts/<slug> (vanity 'posts', end anchor fails,
// no match) -- only the [?#]-terminated forms widen:
// creation?... and rss?... match PatreonCampaign here where
// upstream rejects them (posts?... matches upstream too, the
// lookahead being posts/); creation?hid=<digits> is
// claimed by Patreon first. Proven in the oracle by
// dispatching the overlap in the wrong order.
// Everything else is disjoint: Patreon posts/creation vs the
// campaign m//api/campaigns/vanity forms (a posts/<id> tail
// fails the campaign end anchor), PBS station hosts vs
// pbskids.org, Pluralsight player? vs courses/, and the three
// sites' hosts against each other. PBS's (?x) _VALID_URL is
// flattened and its 136-entry _STATIONS host alternation is
// inlined verbatim (station display names feed only IE_DESC
// upstream, which has no C++ counterpart, so they are not
// ported). No _EMBED_REGEX exists in any of the three
// modules, so none is ported.
//
// Secrets: no hardcoded secret exists in these three modules
// and none is transcribed. Patreon's session cookie, PBS's
// localization cookie and Pluralsight's login credentials are
// runtime/user material and are never requested (login not
// ported, see site headers); test fixtures use placeholder
// values only.
//
// Fetcher limits: the injected fetcher carries url / video_id /
// data / query / headers and returns body + final_url, but has
// no HTTP status, method, cookies or geo. Consequences, noted
// at each site: Patreon mobile-UA/impersonation and its
// HTTP-error-JSON 'Patreon said:' path are not ported, and
// its embed status check (403/429) collapses to fetch
// success/failure; PBS geo verification headers, the
// localization-cookie _real_initialize and _GEO_COUNTRIES
// enforcement are not ported (the 403 payload branch still
// raises GeoRestrictedError); Pluralsight login
// (_perform_login/_NETRC_MACHINE) is not ported and its
// anti-throttling random sleep is dropped. Null-valued keys
// Python would emit are dropped throughout (null-drop
// convention); always-present upstream keys (formats,
// entries, subtitles, age_limit, chapters, ...) stay.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH5_B_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch5_draft_b.cpp batch5_draft_b_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch5_b
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "utils_date.hpp"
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
#include <regex>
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
// traverse_obj(parent, (k1, k2, ...)): nullptr when any step is
// missing or not a dict.
const Value* b_path(const Value& parent,
                    std::initializer_list<const char*> keys) {
    const Value* cur = &parent;
    for (const char* key : keys) {
        cur = b_get(*cur, key);
        if (!cur) return nullptr;
    }
    return cur;
}
// Elements of a list value (traverse_obj '...' over a list);
// anything else yields nothing.
std::vector<const Value*> b_items(const Value* v) {
    std::vector<const Value*> out;
    if (v && v->is_array())
        for (const Value& e : v->as_array()) out.push_back(&e);
    return out;
}
bool b_truthy(const Value* v) { return v && v->truthy(); }
// Python str(v) for a JSON scalar ({str} in traverse_obj);
// null/missing -> nullopt (traverse drops None before applying).
std::optional<std::string> b_str_of(const Value* v) {
    if (!v || v->is_null()) return std::nullopt;
    if (v->is_string()) return v->as_string();
    return str_or_none(*v);
}
std::optional<std::string> b_str_field(const Value& parent,
                                       const char* key) {
    const Value* v = b_get(parent, key);
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}
// Python url_or_none(d.get(key)): non-string crashes upstream;
// here it yields nullopt.
std::optional<std::string> b_url_field(const Value& parent,
                                       const char* key) {
    auto s = b_str_field(parent, key);
    if (!s) return std::nullopt;
    return url_or_none(*s);
}
std::optional<long long> b_int_field(const Value& parent,
                                     const char* key) {
    const Value* v = b_get(parent, key);
    if (!v) return std::nullopt;
    return int_or_none(*v);
}
std::string b_lower(std::string s) {
    for (char& c : s)
        if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
    return s;
}
std::string b_trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n\f\v");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n\f\v");
    return s.substr(a, b - a + 1);
}
bool b_param_truthy(ExtractContext& ctx, const char* key) {
    const Value* v = b_get(ctx.params, key);
    return v && v->truthy();
}
std::optional<std::string> b_param_str(ExtractContext& ctx,
                                       const char* key) {
    const Value* v = b_get(ctx.params, key);
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}
// Python raise_no_formats(msg, expected=True, video_id=...):
// softened to a warning by ignore_no_formats_error /
// wait_for_video. Returns true when softened.
bool b_raise_no_formats(ExtractContext& ctx, const std::string& msg,
                        const std::string& video_id) {
    if (b_param_truthy(ctx, "ignore_no_formats_error") ||
        b_param_truthy(ctx, "wait_for_video")) {
        if (ctx.warn) ctx.warn(msg);
        return true;
    }
    throw ExtractorError(msg, true, "", video_id);
}
// Python _search_regex(..., default=None): first non-null group.
std::optional<std::string> b_rx(ExtractContext& ctx,
                                const std::vector<std::string>& patterns,
                                const std::optional<std::string>& text,
                                const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.default_value = Value();
    o.warn = ctx.warn;
    auto hit = search_regex(patterns, text, name, o);
    if (hit && hit->is_string()) return hit->as_string();
    return std::nullopt;
}
// utils KNOWN_EXTENSIONS = video + audio + manifests.
// Case-sensitive, as upstream's `ext in KNOWN_EXTENSIONS`.
bool b_known_extension(const std::string& ext) {
    static const std::set<std::string> kKnown = {
        "3g2", "3gp", "f4v", "mk3d", "divx", "mpg", "ogv", "m4v",
        "wmv", "avi", "flv", "mkv", "mov", "mp4", "webm",
        "aac", "ape", "asf", "f4a", "f4b", "m4b", "m4r", "oga",
        "ogx", "spx", "vorbis", "wma", "weba", "aiff", "alac",
        "flac", "m4a", "mka", "mp3", "ogg", "opus", "wav",
        "f4f", "f4m", "m3u8", "smil", "mpd",
    };
    return kKnown.count(ext) != 0;
}
// Merge src keys into dst (Python dict.update), deep-copied.
void b_update(Value& dst, const Value& src) {
    if (!src.is_object()) return;
    for (const auto& [k, v] : src.as_object()) dst.set(k, v.deep_copy());
}
Value b_array_of(std::vector<Value>&& items) {
    return Value(Value::Array(std::move(items)));
}

// ===== patreon =====
// Deviations from Python (also noted inline):
//  - Login/cookie not ported: patreon_user_agent (session_id
//    cookie -> mobile UA) and impersonate=... in _call_api are
//    dropped; no User-Agent header is sent. Locked-post m3u8
//    quality may therefore differ upstream, but extraction
//    shape is unchanged.
//  - _call_api's HTTP-error branch (parse error JSON body,
//    raise 'Patreon said: <detail>') is not ported: the
//    fetcher reports no status and no error body, so a failed
//    API call is a plain fetch failure (fatal) or nullopt
//    (fatal=False), exactly like upstream's non-JSON-error
//    re-raise path.
//  - Embed check: upstream _request_webpage(expected_status=
//    (403, 429)) appends the embed unless it 403s and is not a
//    vids.io embed. The fetcher has no status, so success
//    appends and failure skips; a 403 vids.io embed (appended
//    upstream) and a 403/429 other embed (appended upstream)
//    are skipped here, and a 404 (skipped upstream) is also
//    skipped. VimeoIE.suitable is approximated by a simplified
//    pattern (see b_vimeo_suitable); the player.vimeo.com URL
//    this code constructs always matches it.
//  - Comments: Python returns a __post_extractor callable,
//    gated by extract_comments on params['getcomments']. Here
//    comments are fetched eagerly and stored under 'comments'
//    when getcomments is truthy (batch3/4 convention), capped
//    at 1000 pages (ExtractorError past that; upstream lazy
//    and uncapped). Campaign entries likewise eager, capped
//    at 1000 pages.
//  - Null keys dropped throughout; always present: playlist
//    _type/entries, campaign age_limit, media-entry id, and
//    (single-entry) post id.
//  - Python crashes become ExtractorError/skip: post without
//    data.attributes, included items without 'type' (skipped;
//    upstream KeyError), post_file without string url when a
//    branch needs it, campaign search without a matching
//    campaign-document (upstream require()).
//  - Inline-media scan: upstream find_elements(attr=
//    'data-media-id', value=r'\d+', regex=True, html=True) is
//    approximated by a data-media-id attribute regex; quoted
//    and unquoted digit values match, values merely containing
//    digits do not (upstream's value regex is a search, so
//    data-media-id="x123" would match upstream and yield
//    'x123', which then fails the media API; here it is not
//    picked up at all).

struct PatreonBase {
    // Python: PatreonIE._HTTP_HEADERS (referer smuggled to
    // Generic/SproutVideo/Vimeo; also sent on m3u8 fetches).
    static std::map<std::string, std::string> http_headers() {
        return {{"referer", "https://www.patreon.com/"}};
    }
    static Value http_headers_value() {
        return Value::object(
            {{"referer", Value("https://www.patreon.com/")}});
    }

    // Python: _call_api. query gains json-api-version=1.0 when
    // non-empty (upstream mutates the caller's dict; the map
    // here is by value). No UA/impersonation (see header).
    static std::optional<Value> call_api(
        ExtractContext& ctx, const std::string& ep,
        const std::string& item_id,
        std::map<std::string, std::string> query = {},
        const std::map<std::string, std::string>& headers = {},
        bool fatal = true) {
        if (!query.empty()) query["json-api-version"] = "1.0";
        return ctx.json("https://www.patreon.com/api/" + ep, item_id,
                        fatal, std::nullopt, query, headers);
    }
};

// Simplified VimeoIE.suitable: upstream's pattern has
// lookaheads/conditionals PyRegex cannot express. Covers the
// forms Patreon embeds produce (player.vimeo.com/video/<id>,
// vimeo.com/<id>[/<hash>], vimeo.com/video/<id>); exotic
// vimeo paths (user/<name>/<id>, moogaloop, ...) that upstream
// accepts fall through to the generic smuggled url_result.
bool b_vimeo_suitable(const std::string& url) {
    static const std::regex re(
        R"(^https?://(?:(?:www|player)\.)?vimeo\.com/(?:videos?/)?[0-9]+(?:/[0-9a-f]+)?(?:[?#].*)?$)");
    return std::regex_match(url, re);
}
// VidsIoIE.suitable (sproutvideo.py), verbatim pattern.
bool b_vidsio_suitable(const std::string& url) {
    static const std::regex re(
        R"(^https?://[\w-]+\.vids\.io/videos/[\da-f]+/[\w-]+)");
    return std::regex_search(url, re);
}

class PatreonIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Patreon"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?patreon\.com/(?:creation\?hid=|(?:[^/?#]+/)?posts/(?:[\w-]+-)?)(?P<id>\d+))RE";
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto post = PatreonBase::call_api(
            ctx, "posts/" + video_id, video_id,
            {{"fields[media]",
              "download_url,mimetype,size_bytes,file_name"},
             {"fields[post]",
              "comment_count,content,content_teaser_text,"
              "cleaned_teaser_text,embed,image,like_count,"
              "post_file,published_at,title,current_user_can_view"},
             {"fields[user]", "full_name,url"},
             {"fields[post_tag]", "value"},
             {"fields[campaign]", "url,name,patron_count"},
             {"json-api-use-default-includes", "false"},
             {"include",
              "audio,user,user_defined_tags,campaign,"
              "attachments_media"}});
        const Value* attributes =
            post ? b_path(*post, {"data", "attributes"}) : nullptr;
        if (!attributes || !attributes->is_object())
            throw ExtractorError("Unable to extract post attributes",
                                 false, "", video_id);
        const Value& attrs = *attributes;

        Value info = Value::object({});
        if (auto title = b_str_field(attrs, "title"))
            info.set("title", Value(b_trim(*title)));
        // (content, content_teaser_text, cleaned_teaser_text)
        // with clean_html, any: first that cleans to non-None.
        for (const char* key :
             {"content", "content_teaser_text", "cleaned_teaser_text"}) {
            auto raw = b_str_field(attrs, key);
            if (!raw) continue;
            if (auto cleaned = clean_html(raw)) {
                info.set("description", Value(*cleaned));
                break;
            }
        }
        if (const Value* image = b_get(attrs, "image")) {
            auto thumb = b_url_field(*image, "large_url");
            if (!thumb) thumb = b_url_field(*image, "url");
            b_set_str(info, "thumbnail", thumb);
        }
        if (auto ts = b_str_field(attrs, "published_at"))
            b_set_ll(info, "timestamp", parse_iso8601(*ts));
        b_set_ll(info, "like_count", b_int_field(attrs, "like_count"));
        b_set_ll(info, "comment_count",
                 b_int_field(attrs, "comment_count"));

        std::set<std::string> seen_media_ids;
        std::vector<Value> entries;
        long long idx = 0;
        for (const Value* include : b_items(b_get(*post, "included"))) {
            auto include_type = b_str_field(*include, "type");
            if (!include_type || include_type->empty()) continue;
            if (*include_type == "media") {
                const Value* ma = b_get(*include, "attributes");
                Value empty = Value::object({});
                const Value& media_attrs =
                    (ma && ma->is_object()) ? *ma : empty;
                auto download_url =
                    b_url_field(media_attrs, "download_url");
                auto ext = mimetype2ext(
                    b_str_field(media_attrs, "mimetype"));
                auto size_bytes =
                    b_int_field(media_attrs, "size_bytes");
                if (download_url && ext && b_known_extension(*ext) &&
                    size_bytes) {
                    ++idx;
                    Value entry = Value::object({});
                    entry.set("id",
                              Value(video_id + "-" +
                                    std::to_string(idx)));
                    entry.set("ext", Value(*ext));
                    entry.set("filesize", Value(*size_bytes));
                    entry.set("url", Value(*download_url));
                    b_set_str(entry, "alt_title",
                              b_str_of(b_get(media_attrs, "file_name")));
                    entries.push_back(std::move(entry));
                }
                if (auto media_id = b_str_of(b_get(*include, "id")))
                    seen_media_ids.insert(*media_id);
            } else if (*include_type == "user") {
                const Value* ua = b_get(*include, "attributes");
                if (ua) {
                    b_set_str(info, "uploader",
                              b_str_of(b_get(*ua, "full_name")));
                    b_set_str(info, "uploader_url",
                              b_url_field(*ua, "url"));
                }
                const Value* uid = b_get(*include, "id");
                if (uid) b_set_str(info, "uploader_id", str_or_none(*uid));
            } else if (*include_type == "post_tag") {
                const Value* ta = b_get(*include, "attributes");
                auto tag = ta ? b_str_of(b_get(*ta, "value"))
                              : std::nullopt;
                if (tag && !tag->empty()) {
                    Value* tags = info.find("tags");
                    if (!tags) {
                        info.set("tags", Value::array({}));
                        tags = info.find("tags");
                    }
                    tags->as_array().push_back(Value(*tag));
                }
            } else if (*include_type == "campaign") {
                const Value* ca = b_get(*include, "attributes");
                if (ca) {
                    // Upstream reads attributes.title (not name);
                    // preserved verbatim.
                    b_set_str(info, "channel",
                              b_str_of(b_get(*ca, "title")));
                    b_set_str(info, "channel_url",
                              b_url_field(*ca, "url"));
                    b_set_ll(info, "channel_follower_count",
                             b_int_field(*ca, "patron_count"));
                }
                const Value* cid = b_get(*include, "id");
                if (cid) b_set_str(info, "channel_id", str_or_none(*cid));
            }
        }

        if (const Value* embed = b_get(attrs, "embed")) {
            if (auto embed_url = b_url_field(*embed, "url")) {
                SearchOpts o;
                o.fatal = false;
                o.default_value = Value::array({Value(), Value()});
                o.warn = ctx.warn;
                auto groups = search_regex_groups(
                    {R"(//vimeo\.com/(?P<vid>\d+)(?:/(?P<hash>[\da-f]+))?)"},
                    embed_url, "vimeo id", {"vid", "hash"}, o);
                std::optional<std::string> vimeo_id, vimeo_hash;
                if (groups && groups->is_array() &&
                    groups->as_array().size() == 2) {
                    vimeo_id = b_str_of(&groups->as_array()[0]);
                    vimeo_hash = b_str_of(&groups->as_array()[1]);
                }
                if (vimeo_id) {
                    std::map<std::string, std::vector<std::string>> q;
                    q["h"] = vimeo_hash
                                 ? std::vector<std::string>{*vimeo_hash}
                                 : std::vector<std::string>{};
                    *embed_url = update_url_query(
                        "https://player.vimeo.com/video/" + *vimeo_id, q);
                }
                Value entry;
                if (b_vimeo_suitable(*embed_url)) {
                    entry = url_result(
                        smuggle_url(*embed_url,
                                    PatreonBase::http_headers_value()),
                        std::string("Vimeo"), std::nullopt,
                        std::nullopt, true);
                } else {
                    entry = url_result(smuggle_url(
                        *embed_url, PatreonBase::http_headers_value()));
                }
                // Fetcher has no status: success appends, failure
                // skips (see header; upstream also appends on
                // 403/429, and 403 vids.io embeds).
                auto handle = request_webpage(
                    ctx.fetch, *embed_url, video_id, std::nullopt,
                    false, std::nullopt, PatreonBase::http_headers());
                if (handle) entries.push_back(std::move(entry));
                (void)b_vidsio_suitable;  // status-less: see above
            }
        }

        if (const Value* post_file = b_get(attrs, "post_file");
            post_file && post_file->is_object() && post_file->truthy()) {
            auto name = b_str_field(*post_file, "name");
            auto ext = name ? determine_ext(*name) : std::nullopt;
            auto file_url = b_str_field(*post_file, "url");
            if (ext && b_known_extension(*ext)) {
                if (!file_url)
                    throw ExtractorError("Unable to extract post file url",
                                         false, "", video_id);
                Value entry = Value::object({});
                entry.set("id", Value(video_id));
                entry.set("ext", Value(*ext));
                entry.set("url", Value(*file_url));
                entries.push_back(std::move(entry));
            } else if ((name && *name == "video") ||
                       (file_url &&
                        determine_ext(*file_url).value_or("") == "m3u8")) {
                if (!file_url)
                    throw ExtractorError("Unable to extract post file url",
                                         false, "", video_id);
                M3u8Opts opts;  // fatal=True upstream
                auto [formats, subtitles] =
                    extract_m3u8_formats_and_subtitles(
                        ctx.fetch, *file_url, video_id, opts,
                        std::nullopt, std::nullopt,
                        PatreonBase::http_headers(), {}, ctx.warn);
                for (auto& f : formats)
                    f.set("http_headers",
                          PatreonBase::http_headers_value());
                Value entry = Value::object({});
                entry.set("id", Value(video_id));
                entry.set("formats", b_array_of(std::move(formats)));
                entry.set("subtitles", std::move(subtitles));
                entries.push_back(std::move(entry));
            }
            if (auto media_id = b_int_field(*post_file, "media_id"))
                seen_media_ids.insert(std::to_string(*media_id));
            const Value* dur = b_get(*post_file, "full_content_duration");
            auto duration =
                dur ? float_or_none(*dur) : std::nullopt;
            if (duration)
                info.set("duration", Value(*duration));
            else
                info.erase("duration");
        }

        if (auto content = b_str_field(attrs, "content")) {
            for (const auto& groups : findall_regex(
                     R"RE(data-media-id\s*=\s*["']?(\d+))RE", *content)) {
                if (groups.size() < 2) continue;
                const std::string& media_id = groups[1];
                if (seen_media_ids.count(media_id)) continue;
                if (auto media = extract_from_media_api(ctx, media_id)) {
                    entries.push_back(std::move(*media));
                    seen_media_ids.insert(media_id);
                }
            }
        }

        const Value* can_view = b_get(attrs, "current_user_can_view");
        std::optional<Value> comments;
        if (b_truthy(can_view) && b_truthy(b_get(info, "comment_count")) &&
            b_param_truthy(ctx, "getcomments"))
            comments = get_comments(ctx, video_id);

        if (entries.empty()) {
            bool can_view_false =
                can_view && can_view->is_bool() && !can_view->as_bool();
            b_raise_no_formats(
                ctx,
                can_view_false
                    ? "You do not have access to this post"
                    : "No supported media found in this post",
                video_id);
            // Softened by ignore_no_formats_error: fall through
            // with info only (upstream returns info likewise).
            info.set("id", Value(video_id));
            if (comments) info.set("comments", std::move(*comments));
            return info;
        }
        if (entries.size() > 1) {
            for (auto& entry : entries) b_update(entry, info);
            Value extra = info.deep_copy();
            if (comments) extra.set("comments", std::move(*comments));
            return playlist_result(b_array_of(std::move(entries)),
                                   video_id, std::nullopt, std::nullopt,
                                   false, extra);
        }
        b_update(info, entries[0]);
        info.set("id", Value(video_id));
        if (comments) info.set("comments", std::move(*comments));
        return info;
    }

private:
    // Python: _extract_from_media_api.
    static std::optional<Value> extract_from_media_api(
        ExtractContext& ctx, const std::string& media_id) {
        auto response = PatreonBase::call_api(
            ctx, "media/" + media_id, media_id, {}, {}, false);
        const Value* attributes =
            response ? b_path(*response, {"data", "attributes"})
                     : nullptr;
        if (!attributes || !attributes->is_object() ||
            !attributes->truthy())
            return std::nullopt;
        const Value& attrs = *attributes;

        Value info = Value::object({});
        if (auto file_name = b_str_field(attrs, "file_name")) {
            // rpartition('.')[0]: '' when there is no dot.
            size_t dot = file_name->rfind('.');
            info.set("title",
                     Value(dot == std::string::npos
                               ? std::string()
                               : file_name->substr(0, dot)));
        }
        if (auto created = b_str_field(attrs, "created_at"))
            b_set_ll(info, "timestamp", parse_iso8601(*created));
        if (const Value* display = b_get(attrs, "display")) {
            const Value* dur = b_get(*display, "duration");
            if (dur) b_set_double(info, "duration", float_or_none(*dur));
        }
        info.set("id", Value(media_id));

        std::optional<std::string> playback_url;
        if (const Value* display = b_get(attrs, "display")) {
            playback_url = b_url_field(*display, "url");
            if (!playback_url) {
                if (const Value* viewer =
                        b_get(*display, "viewer_playback_data"))
                    playback_url = b_url_field(*viewer, "url");
            }
        }
        auto download_url = b_url_field(attrs, "download_url");

        if (playback_url &&
            mimetype2ext(b_str_field(attrs, "mimetype"))
                    .value_or("") == "m3u8") {
            M3u8Opts opts;
            opts.ext = "mp4";
            opts.fatal = false;
            auto [formats, subtitles] =
                extract_m3u8_formats_and_subtitles(
                    ctx.fetch, *playback_url, media_id, opts,
                    std::nullopt, std::nullopt,
                    PatreonBase::http_headers(), {}, ctx.warn);
            for (auto& f : formats)
                f.set("http_headers", PatreonBase::http_headers_value());
            if (const Value* display = b_get(attrs, "display")) {
                if (auto transcript =
                        b_url_field(*display, "transcript_url")) {
                    if (!subtitles.is_object())
                        subtitles = Value::object({});
                    Value* en = subtitles.find("en");
                    if (!en) {
                        subtitles.set("en", Value::array({}));
                        en = subtitles.find("en");
                    }
                    en->as_array().push_back(Value::object(
                        {{"url", Value(*transcript)},
                         {"ext", Value("vtt")}}));
                }
            }
            info.set("formats", b_array_of(std::move(formats)));
            info.set("subtitles", std::move(subtitles));
        } else if (playback_url || download_url) {
            Value format = Value::object({});
            format.set("url",
                       Value(playback_url ? *playback_url : *download_url));
            auto media_type = b_str_field(attrs, "media_type");
            if (!media_type || *media_type != "video")
                format.set("vcodec", Value("none"));
            info.set("formats",
                     b_array_of(std::vector<Value>{std::move(format)}));
        }
        const Value* formats = b_get(info, "formats");
        if (!formats || !formats->truthy()) return std::nullopt;
        return info;
    }

    // Python: _get_comments (eager; see header note).
    static Value get_comments(ExtractContext& ctx,
                              const std::string& post_id) {
        std::vector<Value> comments;
        std::optional<std::string> cursor;
        long long count = 0;
        for (int page = 1;; ++page) {
            if (page > 1000)
                throw ExtractorError("Too many comment pages", false, "",
                                     post_id);
            std::map<std::string, std::string> params = {
                {"page[count]", "50"},
                {"include",
                 "parent.commenter.campaign,parent.post.user,"
                 "parent.post.campaign.creator,"
                 "parent.replies.parent,"
                 "parent.replies.commenter.campaign,"
                 "parent.replies.post.user,"
                 "parent.replies.post.campaign.creator,"
                 "commenter.campaign,post.user,"
                 "post.campaign.creator,replies.parent,"
                 "replies.commenter.campaign,replies.post.user,"
                 "replies.post.campaign.creator,"
                 "on_behalf_of_campaign"},
                {"fields[comment]", "body,created,is_by_creator"},
                {"fields[user]", "image_url,full_name,url"},
                {"filter[flair]", "image_tiny_url,name"},
                {"sort", "-created"},
                {"json-api-version", "1.0"},
                {"json-api-use-default-includes", "false"},
            };
            if (cursor) params["page[cursor]"] = *cursor;
            auto response = PatreonBase::call_api(
                ctx, "posts/" + post_id + "/comments", post_id, params);
            if (!response)
                throw ExtractorError("Unable to download comments",
                                     false, "", post_id);
            cursor = std::nullopt;
            // traverse (('data', 'included'), type == 'comment')
            std::vector<const Value*> pool;
            for (const Value* c : b_items(b_get(*response, "data")))
                pool.push_back(c);
            for (const Value* c : b_items(b_get(*response, "included")))
                pool.push_back(c);
            for (const Value* comment : pool) {
                if (b_str_field(*comment, "type").value_or("") !=
                        "comment" ||
                    !b_truthy(b_get(*comment, "id")))
                    continue;
                ++count;
                const Value* author_id = b_path(
                    *comment, {"relationships", "commenter", "data", "id"});
                Value out = Value::object({});
                const Value* cid = b_get(*comment, "id");
                if (cid) b_set_str(out, "id", str_or_none(*cid));
                const Value* cattrs = b_get(*comment, "attributes");
                if (cattrs) {
                    b_set_str(out, "text",
                              b_str_of(b_get(*cattrs, "body")));
                    if (auto created =
                            b_str_field(*cattrs, "created"))
                        b_set_ll(out, "timestamp",
                                 parse_iso8601(*created));
                    if (const Value* by_creator =
                            b_get(*cattrs, "is_by_creator");
                        by_creator && !by_creator->is_null())
                        out.set("author_is_uploader",
                                Value(by_creator->truthy()));
                }
                const Value* parent_id = b_path(
                    *comment, {"relationships", "parent", "data", "id"});
                out.set("parent",
                        Value(parent_id && !parent_id->is_null()
                                  ? b_str_of(parent_id).value_or("root")
                                  : std::string("root")));
                for (const Value* inc :
                     b_items(b_get(*response, "included"))) {
                    const Value* inc_id = b_get(*inc, "id");
                    bool same_author =
                        author_id && inc_id &&
                        *inc_id == *author_id;
                    if (!same_author ||
                        b_str_field(*inc, "type").value_or("") != "user")
                        continue;
                    if (const Value* uattrs = b_get(*inc, "attributes")) {
                        b_set_str(out, "author",
                                  b_str_of(b_get(*uattrs, "full_name")));
                        b_set_str(out, "author_thumbnail",
                                  b_url_field(*uattrs, "image_url"));
                    }
                    break;  // get_all=False
                }
                b_set_value(out, "author_id", author_id);
                comments.push_back(std::move(out));
            }
            const Value* meta_count = b_path(*response, {"meta", "count"});
            auto total = meta_count ? int_or_none(*meta_count)
                                    : std::nullopt;
            if (total && count < *total) {
                const Value* data = b_get(*response, "data");
                if (data && data->is_array() && !data->as_array().empty())
                    cursor = b_str_of(
                        b_get(data->as_array().back(), "id"));
            }
            if (!cursor) break;
        }
        return b_array_of(std::move(comments));
    }
};

class PatreonCampaignIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "PatreonCampaign"; }
    std::string valid_url() const override {
        // (?x) flattened; (?!creation[?/]|posts/|rss[?/])
        // lookahead dropped (PyRegex) -- registration order
        // emulates it for creation?hid=<id> (see file header).
        return R"RE(https?://(?:www\.)?patreon\.com/(?:(?:m|api/campaigns)/(?P<campaign_id>\d+)|(?:cw?/)?(?P<vanity>[\w-]+))(?:/posts)?/?(?:$|[?#]))RE";
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        (void)groups;
        std::optional<std::string> campaign_id, vanity;
        if (auto it = named.find("campaign_id"); it != named.end())
            campaign_id = it->second;
        if (auto it = named.find("vanity"); it != named.end())
            vanity = it->second;
        if (!campaign_id) {
            std::string vanity_str = vanity.value_or("");
            auto search = PatreonBase::call_api(
                ctx, "search", vanity_str,
                {{"q", vanity_str}, {"page[size]", "5"}});
            const Value* results =
                search ? b_get(*search, "data") : nullptr;
            if (!results || !results->is_array())
                throw ExtractorError("Unable to extract campaign ID",
                                     false, "", vanity_str);
            std::string suffix = "/" + b_lower(vanity_str);
            for (const Value* result : b_items(results)) {
                if (b_str_field(*result, "type").value_or("") !=
                    "campaign-document")
                    continue;
                const Value* rattrs = b_get(*result, "attributes");
                auto result_url =
                    rattrs ? b_str_field(*rattrs, "url") : std::nullopt;
                if (!result_url) continue;
                std::string lowered = b_lower(*result_url);
                if (lowered.size() < suffix.size() ||
                    lowered.compare(lowered.size() - suffix.size(),
                                    suffix.size(), suffix) != 0)
                    continue;
                auto id = b_str_of(b_get(*result, "id"));
                if (!id) continue;
                // trim_str(start='campaign_')
                const std::string prefix = "campaign_";
                if (id->rfind(prefix, 0) == 0)
                    *id = id->substr(prefix.size());
                if (!id->empty()) {
                    campaign_id = *id;
                    break;  // any
                }
            }
            if (!campaign_id)
                throw ExtractorError("Unable to extract campaign ID",
                                     false, "", vanity_str);
        }

        auto campaign_response = PatreonBase::call_api(
            ctx, "campaigns/" + *campaign_id, *campaign_id,
            {{"json-api-use-default-includes", "false"},
             {"fields[user]", "full_name,url"},
             {"fields[campaign]",
              "name,summary,url,patron_count,creation_count,"
              "is_nsfw,avatar_photo_url"},
             {"include", "creator"}},
            {}, false);
        Value empty = Value::object({});
        const Value* campaign_info_ptr =
            campaign_response ? b_get(*campaign_response, "data")
                              : nullptr;
        const Value& campaign_info =
            (campaign_info_ptr && campaign_info_ptr->is_object() &&
             campaign_info_ptr->truthy())
                ? *campaign_info_ptr
                : empty;
        const Value* cattrs = b_get(campaign_info, "attributes");
        auto channel_name =
            cattrs ? b_str_field(*cattrs, "name") : std::nullopt;
        const Value* user_info = nullptr;
        if (campaign_response) {
            for (const Value* inc :
                 b_items(b_get(*campaign_response, "included"))) {
                if (b_str_field(*inc, "type").value_or("") == "user") {
                    user_info = inc;
                    break;  // get_all=False
                }
            }
        }

        Value out = Value::object({});
        out.set("_type", Value("playlist"));
        out.set("id", Value(*campaign_id));
        b_set_str(out, "title", channel_name);
        out.set("entries", entries(ctx, *campaign_id));
        if (cattrs) {
            if (auto summary = b_str_field(*cattrs, "summary"))
                b_set_str(out, "description", clean_html(summary));
            b_set_str(out, "channel_url", b_str_field(*cattrs, "url"));
            b_set_ll(out, "channel_follower_count",
                     b_int_field(*cattrs, "patron_count"));
        }
        out.set("channel_id", Value(*campaign_id));
        b_set_str(out, "channel", channel_name);
        if (user_info) {
            if (const Value* uattrs = b_get(*user_info, "attributes")) {
                b_set_str(out, "uploader_url",
                          b_str_field(*uattrs, "url"));
                b_set_str(out, "uploader",
                          b_str_field(*uattrs, "full_name"));
            }
            const Value* uid = b_get(*user_info, "id");
            if (uid) b_set_str(out, "uploader_id", str_or_none(*uid));
        }
        if (cattrs) {
            b_set_value(out, "playlist_count",
                        b_get(*cattrs, "creation_count"));
            out.set("age_limit",
                    Value(b_truthy(b_get(*cattrs, "is_nsfw")) ? 18 : 0));
            b_set_str(out, "thumbnail",
                      b_url_field(*cattrs, "avatar_photo_url"));
        } else {
            out.set("age_limit", Value(0));
        }
        return out;
    }

private:
    // Python: _entries (eager, capped; see header note).
    static Value entries(ExtractContext& ctx,
                         const std::string& campaign_id) {
        std::vector<Value> out;
        std::optional<std::string> cursor;
        for (int page = 1;; ++page) {
            if (page > 1000)
                throw ExtractorError("Too many posts pages", false, "",
                                     campaign_id);
            std::map<std::string, std::string> params = {
                {"fields[post]", "patreon_url,url"},
                {"filter[campaign_id]", campaign_id},
                {"filter[is_draft]", "false"},
                {"sort", "-published_at"},
                {"json-api-use-default-includes", "false"},
            };
            if (cursor) params["page[cursor]"] = *cursor;
            auto posts_json = PatreonBase::call_api(
                ctx, "posts", campaign_id, params);
            if (!posts_json)
                throw ExtractorError("Unable to download posts", false,
                                     "", campaign_id);
            cursor = std::nullopt;
            if (const Value* next = b_path(
                    *posts_json,
                    {"meta", "pagination", "cursors", "next"}))
                cursor = b_str_of(next);
            for (const Value* post : b_items(b_get(*posts_json, "data"))) {
                const Value* pattrs = b_get(*post, "attributes");
                auto post_url = pattrs
                                    ? b_str_field(*pattrs, "patreon_url")
                                    : std::nullopt;
                if (!post_url) continue;
                auto joined =
                    urljoin("https://www.patreon.com/", *post_url);
                out.push_back(url_result(joined.value_or(*post_url),
                                         std::string("Patreon")));
            }
            if (!cursor) break;
        }
        return b_array_of(std::move(out));
    }
};

// ===== pbs =====
// Deviations from Python (also noted inline):
//  - Geo/cookie not ported: _real_initialize (localization
//    cookie -> pbsol.station cookie), geo_verification_headers
//    on the redirect-info request, and _GEO_COUNTRIES
//    enforcement have no fetcher counterpart. The redirect
//    payload's 403 branch still raises GeoRestrictedError
//    with countries=['US'], as upstream.
//  - The iframe partnerplayer scan rewrites upstream's
//    backreference pattern src=(["'])(?P<url>...)\1 as two
//    quote-specific patterns (PyRegex has no backreferences
//    in search patterns here); same matches for well-formed
//    iframes.
//  - Null keys dropped; always present: id, display_id,
//    title, formats, subtitles, chapters (possibly [] / {}).
//  - Python crashes become ExtractorError/skip: webpage whose
//    og:url / iframe URL does not re-match _VALID_URL or
//    matches only presumptively, player page without video
//    id/contentID, info without title, redirect payload
//    without status/message fields, chapters/encodings with
//    non-dict items (skipped).
//  - Upstream bug preserved: the http-format derivation
//    filters formats by protocol == 'm3u8', but
//    _extract_m3u8_formats_and_subtitles emits protocol
//    'm3u8_native' (entry_protocol default), so the loop body
//    (including _is_valid_url) never runs and no http-<bitrate>
//    formats are ever added. Pinned in tests/oracle.
//  - hls_subs is overwritten by each m3u8 redirect (only the
//    last one's subtitles merge), as upstream.

class PBSIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "PBS"; }
    std::string valid_url() const override {
        // (?x) flattened; the station alternation is upstream
        // _STATIONS' host patterns joined with '|' verbatim.
        static const std::string kPattern =
            R"RE(https?://(?:(?:video|player)\.pbs\.org/(?:widget/)?partnerplayer/(?P<player_id>[^/?#]+)|(?:)RE" +
            std::string(kStations) +
            R"RE()/(?:(?:(?:vir|port)alplayer|video)/(?P<id>[0-9]+)(?:[?/#]|$)|(?:[^/?#]+/){1,5}(?P<presumptive_id>[^/?#]+?)(?:\.html)?/?(?:$|[?#]))))RE";
        return kPattern;
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        WebpageResult page = extract_webpage(ctx, url);
        if (page.is_list) {
            std::vector<Value> entries;
            for (const auto& vid : page.tabbed)
                entries.push_back(url_result(
                    "http://video.pbs.org/video/" + vid,
                    std::string("PBS"), vid));
            return playlist_result(b_array_of(std::move(entries)),
                                   page.display_id);
        }
        const std::string& video_id = page.video_id;
        const std::string& display_id = page.display_id;

        Value info = Value::object({});
        std::vector<Value> redirects;
        std::set<std::string> redirect_urls;
        auto extract_redirect_urls = [&](const Value& video_info) {
            for (const char* name :
                 {"recommended_encoding", "alternate_encoding"}) {
                const Value* redirect = b_get(video_info, name);
                if (!redirect || !redirect->truthy() ||
                    !redirect->is_object())
                    continue;
                auto redirect_url = b_str_field(*redirect, "url");
                if (redirect_url && !redirect_url->empty() &&
                    !redirect_urls.count(*redirect_url)) {
                    redirects.push_back(redirect->deep_copy());
                    redirect_urls.insert(*redirect_url);
                }
            }
            for (const Value* encoding :
                 b_items(b_get(video_info, "encodings"))) {
                if (!encoding->is_string()) continue;
                auto encoding_url = url_or_none(encoding->as_string());
                if (encoding_url && !redirect_urls.count(*encoding_url)) {
                    redirects.push_back(Value::object(
                        {{"url", Value(*encoding_url)}}));
                    redirect_urls.insert(*encoding_url);
                }
            }
        };

        std::vector<Value> chapters;
        for (const char* page_name :
             {"widget/partnerplayer", "portalplayer"}) {
            auto player = ctx.webpage(
                std::string("http://player.pbs.org/") + page_name +
                    "/" + video_id,
                display_id, false);
            if (!player) continue;
            Value video_info =
                extract_video_data(ctx, *player, display_id, false);
            if (video_info.truthy()) {
                extract_redirect_urls(video_info);
                if (!info.truthy()) info = video_info.deep_copy();
            }
            if (!chapters.empty()) continue;
            std::vector<Value> raw_chapters;
            if (const Value* raw = b_get(video_info, "chapters");
                raw && raw->is_array())
                for (const Value& c : raw->as_array())
                    raw_chapters.push_back(c.deep_copy());
            if (raw_chapters.empty()) {
                for (const auto& groups : findall_regex(
                         R"RE((?s)chapters\.push\((\{.*?\})\))RE",
                         *player)) {
                    if (groups.size() < 2) continue;
                    auto chapter = parse_json_ie(
                        groups[1], video_id,
                        [](const std::string& s) { return js_to_json(s); },
                        false, "", false, ctx.warn);
                    if (!chapter || !chapter->truthy()) continue;
                    raw_chapters.push_back(std::move(*chapter));
                }
            }
            for (const Value& chapter : raw_chapters) {
                if (!chapter.is_object()) continue;
                const Value* start_v = b_get(chapter, "start_time");
                const Value* dur_v = b_get(chapter, "duration");
                auto start_time =
                    start_v ? float_or_none(*start_v, 1000)
                            : std::nullopt;
                auto duration =
                    dur_v ? float_or_none(*dur_v, 1000) : std::nullopt;
                if (!start_time || !duration) continue;
                Value out = Value::object({});
                out.set("start_time", Value(*start_time));
                out.set("end_time", Value(*start_time + *duration));
                b_set_value(out, "title", b_get(chapter, "title"));
                chapters.push_back(std::move(out));
            }
        }

        std::vector<Value> formats;
        std::optional<std::string> http_url;
        Value hls_subs = Value::object({});
        for (size_t num = 0; num < redirects.size(); ++num) {
            const Value& redirect = redirects[num];
            auto redirect_id = b_str_of(b_get(redirect, "eeid"));
            auto redirect_url = b_str_field(redirect, "url");
            if (!redirect_url) continue;
            // geo_verification_headers() not ported (see header).
            auto redirect_info = ctx.json(*redirect_url + "?format=json",
                                          display_id, true);
            if (!redirect_info || !redirect_info->is_object())
                throw ExtractorError("Unable to extract redirect info",
                                     false, "", display_id);
            if (b_str_field(*redirect_info, "status").value_or("") ==
                "error") {
                auto http_code =
                    b_int_field(*redirect_info, "http_code");
                std::string message = error_message(http_code);
                if (message.empty())
                    message = b_str_of(b_get(*redirect_info, "message"))
                                  .value_or("");
                if (http_code && *http_code == 403)
                    throw GeoRestrictedError(message, {"US"});
                // IE_NAME is 'pbs' upstream; preserved in text.
                throw ExtractorError("pbs said: " + message, true, "",
                                     display_id);
            }
            auto format_url = b_str_field(*redirect_info, "url");
            if (!format_url || format_url->empty()) continue;
            if (determine_ext(*format_url).value_or("") == "m3u8") {
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.m3u8_id = "hls";
                opts.fatal = false;
                auto [hls_formats, subs] =
                    ctx.m3u8_formats_and_subtitles(*format_url,
                                                   display_id, opts);
                for (auto& f : hls_formats)
                    formats.push_back(std::move(f));
                hls_subs = std::move(subs);  // overwritten, upstream
            } else {
                Value format = Value::object({});
                format.set("url", Value(*format_url));
                b_set_str(format, "format_id", redirect_id);
                formats.push_back(std::move(format));
                static const std::regex http_re(
                    R"(^https?://.*(?:\d+k|baseline))");
                if (std::regex_search(*format_url, http_re))
                    http_url = *format_url;
            }
        }
        Value formats_value = b_array_of(std::move(formats));
        remove_duplicate_formats(formats_value);
        formats = formats_value.as_array();

        if (http_url) {
            std::vector<Value> extra;
            for (const Value& f : formats) {
                // protocol == 'm3u8' never holds for m3u8_native
                // formats; preserved verbatim (see header).
                if (b_str_field(f, "protocol").value_or("") != "m3u8" ||
                    b_str_field(f, "vcodec").value_or("") == "none")
                    continue;
                auto bitrate = b_rx(ctx, {R"((\d+)k)"},
                                    b_str_field(f, "url"), "bitrate");
                if (!bitrate) continue;
                long long kbps = 0;
                try {
                    kbps = std::stoll(*bitrate);
                } catch (...) {
                    continue;
                }
                if (kbps < 400) continue;
                std::string f_url = std::regex_replace(
                    *http_url, std::regex(R"(\d+k|baseline)"),
                    *bitrate + "k");
                if (!is_valid_url(ctx.fetch, f_url, display_id,
                                  "http-" + *bitrate + "k video"))
                    continue;
                Value copy = f.deep_copy();
                copy.set("url", Value(f_url));
                auto fid = b_str_field(f, "format_id");
                if (fid) {
                    std::string replaced = *fid;
                    if (size_t pos = replaced.find("hls");
                        pos != std::string::npos)
                        replaced.replace(pos, 3, "http");
                    copy.set("format_id", Value(replaced));
                }
                copy.set("protocol", Value("http"));
                extra.push_back(std::move(copy));
            }
            for (auto& f : extra) formats.push_back(std::move(f));
        }
        for (auto& f : formats) {
            auto note = b_str_field(f, "format_note").value_or("");
            if (note.size() >= 3 &&
                note.compare(note.size() - 3, 3, " AD") == 0)
                f.set("language_preference", Value(-10));
        }

        std::optional<long long> age_limit;
        if (auto rating = b_str_field(info, "rating")) {
            size_t dash = rating->rfind('-');
            std::string rating_str = dash == std::string::npos
                                         ? *rating
                                         : rating->substr(dash + 1);
            age_limit = us_rating(rating_str);
        }

        Value subtitles = Value::object({});
        if (const Value* captions = b_get(info, "cc");
            captions && captions->is_object()) {
            std::vector<Value> en;
            for (const auto& [lang, caption_url] :
                 captions->as_object()) {
                (void)lang;
                if (!caption_url.is_null())
                    en.push_back(Value::object(
                        {{"url", caption_url.deep_copy()}}));
            }
            if (!en.empty())
                subtitles.set("en", b_array_of(std::move(en)));
        }
        subtitles = merge_subtitles({subtitles, hls_subs});

        auto title = b_str_field(info, "title");
        if (!title)
            throw ExtractorError("Unable to extract title", false, "",
                                 display_id);
        const Value* program = b_get(info, "program");
        if (program) {
            if (auto alt_title = b_str_field(*program, "title");
                alt_title && !alt_title->empty()) {
                std::string rest = *title;
                try {
                    // Upstream interpolates alt_title unescaped
                    // into the regex; preserved.
                    rest = std::regex_replace(
                        rest,
                        std::regex("^" + *alt_title + R"([\s\-:]+)"),
                        "");
                } catch (const std::regex_error&) {
                    // Non-regex alt title: literal strip fallback.
                    if (rest.rfind(*alt_title, 0) == 0) {
                        size_t i = alt_title->size();
                        while (i < rest.size() &&
                               std::string(" \t\r\n-:").find(rest[i]) !=
                                   std::string::npos)
                            ++i;
                        rest = rest.substr(i);
                    }
                }
                *title = *alt_title + " - " + rest;
            }
        }
        std::optional<std::string> description =
            b_str_field(info, "description");
        if (!description || description->empty()) {
            description = program ? b_str_field(*program, "description")
                                  : std::nullopt;
        }
        if (!description || description->empty())
            description = page.description;

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("display_id", Value(display_id));
        out.set("title", Value(*title));
        b_set_str(out, "description", description);
        b_set_value(out, "thumbnail", b_get(info, "image_url"));
        b_set_ll(out, "duration", b_int_field(info, "duration"));
        b_set_ll(out, "age_limit", age_limit);
        b_set_str(out, "upload_date", page.upload_date);
        out.set("formats", b_array_of(std::move(formats)));
        out.set("subtitles", std::move(subtitles));
        out.set("chapters", b_array_of(std::move(chapters)));
        return out;
    }

private:
    static constexpr const char* kStations =
        R"RE((?:video|www|player)\.pbs\.org|video\.aptv\.org|video\.gpb\.org|video\.mpbonline\.org|video\.wnpt\.org|video\.wfsu\.org|video\.wsre\.org|video\.wtcitv\.org|video\.pba\.org|video\.alaskapublic\.org|video\.azpbs\.org|portal\.knme\.org|video\.vegaspbs\.org|watch\.aetn\.org|video\.ket\.org|video\.wkno\.org|video\.lpb\.org|videos\.oeta\.tv|video\.optv\.org|watch\.wsiu\.org|video\.keet\.org|pbs\.kixe\.org|video\.kpbs\.org|video\.kqed\.org|vids\.kvie\.org|(?:video\.|www\.)pbssocal\.org|video\.valleypbs\.org|video\.cptv\.org|watch\.knpb\.org|video\.soptv\.org|video\.rmpbs\.org|video\.kenw\.org|video\.kued\.org|video\.wyomingpbs\.org|video\.cpt12\.org|video\.kbyueleven\.org|(?:video\.|www\.)thirteen\.org|video\.wgbh\.org|video\.wgby\.org|watch\.njtvonline\.org|watch\.wliw\.org|video\.mpt\.tv|watch\.weta\.org|video\.whyy\.org|video\.wlvt\.org|video\.wvpt\.net|video\.whut\.org|video\.wedu\.org|video\.wgcu\.org|video\.wpbt2\.org|video\.wucftv\.org|video\.wuft\.org|watch\.wxel\.org|video\.wlrn\.org|video\.wusf\.usf\.edu|video\.scetv\.org|video\.unctv\.org|video\.pbshawaii\.org|video\.idahoptv\.org|video\.ksps\.org|watch\.opb\.org|watch\.nwptv\.org|video\.will\.illinois\.edu|video\.networkknowledge\.tv|video\.wttw\.com|video\.iptv\.org|video\.ninenet\.org|video\.wfwa\.org|video\.wfyi\.org|video\.mptv\.org|video\.wnin\.org|video\.wnit\.org|video\.wpt\.org|video\.wvut\.org|video\.weiu\.net|video\.wqpt\.org|video\.wycc\.org|video\.wipb\.org|video\.indianapublicmedia\.org|watch\.cetconnect\.org|video\.thinktv\.org|video\.wbgu\.org|video\.wgvu\.org|video\.netnebraska\.org|video\.pioneer\.org|watch\.sdpb\.org|video\.tpt\.org|watch\.ksmq\.org|watch\.kpts\.org|watch\.ktwu\.org|watch\.easttennesseepbs\.org|video\.wcte\.tv|video\.wljt\.org|video\.wosu\.org|video\.woub\.org|video\.wvpublic\.org|video\.wkyupbs\.org|video\.kera\.org|video\.mpbn\.net|video\.mountainlake\.org|video\.nhptv\.org|video\.vpt\.org|video\.witf\.org|watch\.wqed\.org|video\.wmht\.org|video\.deltabroadcasting\.org|video\.dptv\.org|video\.wcmu\.org|video\.wkar\.org|wnmuvideo\.nmu\.edu|video\.wdse\.org|video\.wgte\.org|video\.lptv\.org|video\.kmos\.org|watch\.montanapbs\.org|video\.krwg\.org|video\.kacvtv\.org|video\.kcostv\.org|video\.wcny\.org|video\.wned\.org|watch\.wpbstv\.org|video\.wskg\.org|video\.wxxi\.org|video\.wpsu\.org|on-demand\.wvia\.org|video\.wtvi\.org|video\.westernreservepublicmedia\.org|video\.ideastream\.org|video\.kcts9\.org|video\.basinpbs\.org|video\.houstonpbs\.org|video\.klrn\.org|video\.klru\.tv|video\.wtjx\.org|video\.ideastations\.org|video\.kbtc\.org)RE";

    struct WebpageResult {
        bool is_list = false;
        std::vector<std::string> tabbed;
        std::string video_id;
        std::string display_id;
        std::optional<std::string> upload_date;
        std::optional<std::string> description;
    };

    static std::string error_message(
        const std::optional<long long>& http_code) {
        if (!http_code) return "";
        switch (*http_code) {
            case 101:
                return "We're sorry, but this video is not yet "
                       "available.";
            case 403:
                return "We're sorry, but this video is not available "
                       "in your region due to right restrictions.";
            case 404:
                return "We are experiencing technical difficulties "
                       "that are preventing us from playing the video "
                       "at this time. Please check back again soon.";
            case 410:
                return "This video has expired and is no longer "
                       "available for online streaming.";
            default:
                return "";
        }
    }
    // utils US_RATINGS, exact keys (case-sensitive upstream).
    static std::optional<long long> us_rating(const std::string& s) {
        static const std::map<std::string, long long> kRatings = {
            {"G", 0}, {"PG", 10}, {"PG-13", 13}, {"R", 17},
            {"NC-17", 18}, {"TV-G", 0}, {"TV-Y", 0}, {"TV-Y7", 7},
            {"TV-PG", 10}, {"TV-14", 14}, {"TV-MA", 17},
        };
        auto it = kRatings.find(s);
        if (it == kRatings.end()) return std::nullopt;
        return it->second;
    }

    // Python: _extract_video_data.
    static Value extract_video_data(ExtractContext& ctx,
                                    const std::string& string,
                                    const std::string& video_id,
                                    bool fatal) {
        SearchOpts o;
        o.fatal = false;
        o.default_value = Value("{}");
        o.warn = ctx.warn;
        auto hit = search_regex(
            {R"RE((?s)PBS\.videoData\s*=\s*({.+?});\n)RE",
             R"RE(window\.videoBridge\s*=\s*({.+?});)RE"},
            string, "video data", o);
        std::string json_text =
            (hit && hit->is_string()) ? hit->as_string() : "{}";
        auto parsed = parse_json_ie(
            json_text, video_id,
            [](const std::string& s) { return js_to_json(s); }, fatal,
            "", false, ctx.warn);
        return parsed ? std::move(*parsed) : Value::object({});
    }

    // Python: _extract_webpage.
    WebpageResult extract_webpage(ExtractContext& ctx,
                                  const std::string& url_in) {
        std::string url = url_in;
        auto [named, groups] = match_valid_url(url);
        (void)groups;
        WebpageResult result;
        std::optional<std::string> presumptive_id;
        if (auto it = named.find("presumptive_id"); it != named.end())
            presumptive_id = it->second;
        result.display_id = presumptive_id.value_or("");

        if (presumptive_id) {
            auto webpage = ctx.webpage(url, *presumptive_id, true);
            if (!webpage)
                throw ExtractorError("Unable to download webpage", false,
                                     "", *presumptive_id);
            SearchOpts nonfatal;
            nonfatal.fatal = false;
            nonfatal.default_value = Value();
            nonfatal.warn = ctx.warn;
            auto description =
                og_search_description(*webpage, nonfatal);
            if (!description || description->empty())
                description = html_search_meta({"description"}, *webpage,
                                               std::nullopt, nonfatal);
            if (description)
                result.description = strip_or_none(Value(*description));
            auto air_date = b_rx(
                ctx,
                {R"RE(<input type="hidden" id="air_date_[0-9]+" value="([^"]+)")RE"},
                *webpage, "upload date");
            if (air_date) result.upload_date = unified_strdate(*air_date);

            static const char* kMultiPart[] = {
                R"RE(<div[^>]+class="videotab[^"]*"[^>]+vid="(\d+)")RE",
                R"RE(<a[^>]+href=["']#(?:video-|part)\d+["'][^>]+data-cove[Ii]d=["'](\d+))RE",
            };
            for (const char* pattern : kMultiPart) {
                std::vector<std::string> tabbed;
                std::set<std::string> seen;
                for (const auto& g : findall_regex(pattern, *webpage)) {
                    if (g.size() >= 2 && !seen.count(g[1])) {
                        seen.insert(g[1]);
                        tabbed.push_back(g[1]);
                    }
                }
                if (!tabbed.empty()) {
                    result.is_list = true;
                    result.tabbed = std::move(tabbed);
                    return result;
                }
            }

            auto media_id = b_rx(
                ctx,
                {R"RE(div\s*:\s*'videoembed'\s*,\s*mediaid\s*:\s*'(\d+)')RE",
                 R"RE(class="coveplayerid">([^<]+)<)RE",
                 R"RE(<section[^>]+data-coveid="(\d+)")RE",
                 R"RE(\sclass="passportcoveplayer"[^>]*\sdata-media="(\d+))RE",
                 R"RE(<input type="hidden" id="pbs_video_id_[0-9]+" value="([0-9]+)"/>)RE",
                 R"RE((?s)window\.PBS\.playerConfig\s*=\s*{.*?id\s*:\s*'([0-9]+)',)RE",
                 R"RE(<div[^>]+\bdata-cove-id=["'](\d+)")RE",
                 R"RE(<iframe[^>]+\bsrc=["'](?:https?:)?//video\.pbs\.org/widget/partnerplayer/(\d+))RE",
                 R"RE(\\"videoTPMediaId\\":\\"(\d+)\\")RE",
                 R"RE(\bhttps?://player\.pbs\.org/[\w-]+player/(\d+))RE"},
                *webpage, "media ID");
            if (media_id && !media_id->empty()) {
                result.video_id = *media_id;
                return result;
            }

            auto flp_id = b_rx(
                ctx, {R"RE(videoid\s*:\s*"([\d+a-z]{7,})")RE"}, *webpage,
                "videoid");
            if (flp_id) {
                std::string prg_id = flp_id->substr(7);
                if (size_t q = prg_id.find('q');
                    q != std::string::npos)
                    prg_id = prg_id.substr(q + 1);
                long long prg_num = 0;
                try {
                    prg_num = std::stoll(prg_id, nullptr, 16);
                } catch (...) {
                    throw ExtractorError("Unable to extract videoid",
                                         false, "", *presumptive_id);
                }
                auto getdir = download_json(
                    ctx.fetch,
                    "http://www.pbs.org/wgbh/pages/frontline/.json/"
                    "getdir/getdir" +
                        std::to_string(prg_num) + ".json",
                    *presumptive_id, std::nullopt, true, std::nullopt,
                    {}, {},
                    [](const std::string& s) { return strip_jsonp(s); },
                    ctx.warn);
                const Value* mid =
                    getdir ? b_get(*getdir, "mid") : nullptr;
                auto mid_str = b_str_of(mid);
                if (!mid_str)
                    throw ExtractorError("Unable to extract mid", false,
                                         "", *presumptive_id);
                result.video_id = *mid_str;
                return result;
            }

            std::optional<std::string> iframe_url;
            for (const auto& g : findall_regex(
                     R"RE((?s)<iframe(.+?)></iframe>)RE", *webpage)) {
                if (g.size() < 2) continue;
                iframe_url = b_rx(
                    ctx,
                    {R"RE(src="(?P<url>.+?partnerplayer.+?)")RE",
                     R"RE(src='(?P<url>.+?partnerplayer.+?)')RE"},
                    g[1], "player URL");
                // b_rx returns the first group; the named group
                // is group 1 in both patterns.
                if (iframe_url) break;
            }
            std::string next_url;
            if (iframe_url) {
                next_url = *iframe_url;
            } else {
                // _og_search_url is fatal upstream.
                SearchOpts fatal_opts;
                fatal_opts.warn = ctx.warn;
                auto og_url = og_search_url(*webpage, fatal_opts);
                if (!og_url)
                    throw ExtractorError("Unable to extract og:url",
                                         false, "", *presumptive_id);
                next_url = *og_url;
            }
            url = proto_relative_url(b_trim(next_url));
            if (!suitable(url))
                throw ExtractorError("Unable to extract video id", false,
                                     "", *presumptive_id);
            auto rematch = match_valid_url(url);
            named = rematch.first;
        }

        std::optional<std::string> player_id;
        if (auto it = named.find("player_id"); it != named.end())
            player_id = it->second;
        if (result.display_id.empty())
            result.display_id = player_id.value_or("");
        if (player_id) {
            auto player_page = ctx.webpage(url, result.display_id, true);
            if (!player_page)
                throw ExtractorError("Could not download player page",
                                     false, "", result.display_id);
            auto video_id = b_rx(
                ctx, {R"RE(<div\s+id=["']video_(\d+))RE"}, *player_page,
                "video ID");
            if (!video_id) {
                Value video_info = extract_video_data(
                    ctx, *player_page, result.display_id, true);
                const Value* id_v = b_get(video_info, "id");
                if (!b_truthy(id_v)) id_v = b_get(video_info, "contentID");
                video_id = b_str_of(id_v);
                if (!video_id)
                    throw ExtractorError("Unable to extract video id",
                                         false, "", result.display_id);
            }
            result.video_id = *video_id;
        } else {
            auto it = named.find("id");
            if (it == named.end())
                throw ExtractorError("Unable to extract video id", false,
                                     "", result.display_id);
            result.video_id = it->second;
            result.display_id = result.video_id;
        }
        return result;
    }
};

class PBSKidsIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "PBSKids"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?pbskids\.org/video/[\w-]+/(?P<id>\d+))RE";
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id, true);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false, "",
                                 video_id);
        Value meta = search_json(R"RE(window\._PBS_KIDS_DEEPLINK\s*=)RE",
                                 *webpage, "video info", video_id);
        const Value* video_obj = b_get(meta, "video_obj");
        auto uri = video_obj ? b_url_field(*video_obj, "URI")
                             : std::nullopt;
        if (!uri)
            throw ExtractorError("Unable to extract video URI", false,
                                 "", video_id);
        M3u8Opts opts;
        opts.ext = "mp4";
        auto [formats, subtitles] =
            ctx.m3u8_formats_and_subtitles(*uri, video_id, opts);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("formats", b_array_of(std::move(formats)));
        out.set("subtitles", std::move(subtitles));
        if (video_obj) {
            if (auto video_type =
                    b_str_of(b_get(*video_obj, "video_type"));
                video_type && !video_type->empty())
                out.set("categories",
                        b_array_of(std::vector<Value>{Value(*video_type)}));
            b_set_str(out, "description",
                      b_str_of(b_get(*video_obj, "description")));
            b_set_ll(out, "duration", b_int_field(*video_obj, "duration"));
            b_set_str(out, "series",
                      b_str_of(b_get(*video_obj, "program_title")));
            b_set_str(out, "title",
                      b_str_of(b_get(*video_obj, "title")));
            if (auto air_date = b_str_field(*video_obj, "air_date"))
                b_set_str(out, "upload_date", unified_strdate(*air_date));
        }
        b_set_str(out, "channel", b_str_of(b_get(meta, "show_slug")));
        return out;
    }
};

// ===== pluralsight =====
// Deviations from Python (also noted inline):
//  - Login not ported: _perform_login / _LOGIN_URL /
//    _NETRC_MACHINE are dropped; extraction relies on whatever
//    session the fetcher carries. The anti-throttling
//    random 5-10s sleep before each viewClip call is also
//    dropped (no sleep hook in ExtractContext), so
//    listformats mode issues its calls back-to-back.
//  - POST bodies: the fetcher's data field carries the same
//    JSON/form payloads upstream sends (method is implied by
//    data presence, as elsewhere in the port); JSON is dumped
//    compactly where Python json.dumps adds spaces --
//    semantically identical, byte-different. Query-string
//    order in course entry URLs follows std::map (alphabetical)
//    where upstream update_url_query preserves insertion
//    order.
//  - Subtitles follow extract_subtitles gating
//    (writesubtitles/listsubtitles params); when gated on,
//    _get_subtitles is eager as upstream. Its json subtitle
//    'data' is compact JSON (see above); the srt conversion
//    is verbatim, including 0-based cue numbers.
//  - Null keys dropped (duration, source_preference, chapter,
//    chapter_id); always present: id, title, creator,
//    formats, subtitles (possibly [] / {}), playlist entries.
//  - Python crashes become ExtractorError/skip: course
//    without modules/title/name, clip without title, GraphQL
//    course response without error.message, viewClip response
//    without data.viewClip (upstream KeyError, NOT caught by
//    its ExtractorError fallback -- preserved: only a failed
//    download falls back to the legacy viewclip endpoint).
//  - Upstream quirks preserved: clip search does not break
//    out of the module loop, so a later matching module/clip
//    overwrites an earlier one; widescreen appends
//    'high-widescreen' to both webm and mp4 quality lists;
//    duration falls back to formattedDuration when the raw
//    duration is 0/missing.

struct PluralsightBase {
    static constexpr const char* kApiBase =
        "https://app.pluralsight.com";
    static constexpr const char* kGraphqlEp =
        "https://app.pluralsight.com/player/api/graphql";

    // Python: _GRAPHQL_COURSE_TMPL (%s = course id).
    static std::string graphql_course_query(
        const std::string& course_id) {
        return std::string(R"GQL(
query BootstrapPlayer {
  rpc {
    bootstrapPlayer {
      profile {
        firstName
        lastName
        email
        username
        userHandle
        authed
        isAuthed
        plan
      }
      course(courseId: ")GQL") +
               course_id + R"GQL(") {
        name
        title
        courseHasCaptions
        translationLanguages {
          code
          name
        }
        supportsWideScreenVideoFormats
        timestamp
        modules {
          name
          title
          duration
          formattedDuration
          author
          authorized
          clips {
            authorized
            clipId
            duration
            formattedDuration
            id
            index
            moduleIndex
            moduleTitle
            name
            title
            watched
          }
        }
      }
    }
  }
})GQL";
    }

    // Python: _download_course_rpc. ie_name is the subclass
    // IE_NAME, used only in the error text.
    static Value download_course_rpc(ExtractContext& ctx,
                                     const std::string& course_id,
                                     const std::string& display_id,
                                     const std::string& ie_name) {
        Value body = Value::object(
            {{"query", Value(graphql_course_query(course_id))},
             {"variables", Value::object({})}});
        auto response = download_json(
            ctx.fetch, kGraphqlEp, display_id, std::nullopt, true,
            body.dump(),
            {{"Content-Type", "application/json;charset=UTF-8"}}, {},
            nullptr, ctx.warn);
        const Value* course =
            response ? b_path(*response, {"data", "rpc",
                                          "bootstrapPlayer", "course"})
                     : nullptr;
        if (course && course->is_object() && course->truthy())
            return course->deep_copy();
        std::string message;
        if (response) {
            if (const Value* err = b_path(*response, {"error", "message"}))
                message = b_str_of(err).value_or("");
        }
        throw ExtractorError(ie_name + " said: " + message, true, "",
                             display_id);
    }

    // Python: _download_course (GraphQL, legacy fallback).
    static Value download_course(ExtractContext& ctx,
                                 const std::string& course_id,
                                 const std::string& url,
                                 const std::string& display_id,
                                 const std::string& ie_name) {
        try {
            return download_course_rpc(ctx, course_id, display_id,
                                       ie_name);
        } catch (const ExtractorError&) {
            auto data = urlencode_postdata(
                {{"courseId", {course_id}}});
            auto response = download_json(
                ctx.fetch,
                "https://app.pluralsight.com/player/user/api/v1/"
                "player/payload",
                display_id, std::nullopt, true,
                std::string(data.begin(), data.end()),
                {{"Referer", url}}, {}, nullptr, ctx.warn);
            if (!response)
                throw ExtractorError("Unable to download course", false,
                                     "", display_id);
            return std::move(*response);
        }
    }
};

class PluralsightIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Pluralsight"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|app)\.)?pluralsight\.com/(?:training/)?player\?)RE";
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        QueryParams qs = parse_qs(url);
        auto param = [&](const char* key) -> std::optional<std::string> {
            const auto* values = qs.get(key);
            if (!values || values->empty()) return std::nullopt;
            return (*values)[0];
        };
        auto author = param("author");
        auto name = param("name");
        auto clip_idx = param("clip");
        auto course_name = param("course");
        if (!author || author->empty() || !name || name->empty() ||
            !clip_idx || clip_idx->empty() || !course_name ||
            course_name->empty())
            throw ExtractorError("Invalid URL", true);
        std::string display_id = *name + "-" + *clip_idx;

        Value course = PluralsightBase::download_course(
            ctx, *course_name, url, display_id, "pluralsight");
        const Value* modules = b_get(course, "modules");
        if (!modules || !modules->is_array())
            throw ExtractorError("Unable to extract course modules",
                                 false, "", display_id);

        const Value* clip = nullptr;
        for (const Value* module_ : b_items(modules)) {
            auto module_name = b_str_field(*module_, "moduleName");
            auto plain_name = b_str_field(*module_, "name");
            if (*name != module_name.value_or("") &&
                *name != plain_name.value_or(""))
                continue;
            for (const Value* clip_ :
                 b_items(b_get(*module_, "clips"))) {
                const Value* clip_index = b_get(*clip_, "clipIndex");
                if (!clip_index || clip_index->is_null())
                    clip_index = b_get(*clip_, "index");
                if (!clip_index || clip_index->is_null()) continue;
                if (b_str_of(clip_index).value_or("") == *clip_idx) {
                    clip = clip_;
                    break;
                }
            }
            // No outer break upstream: later matches overwrite.
        }
        if (!clip)
            throw ExtractorError("Unable to resolve clip", false, "",
                                 display_id);
        auto title = b_str_field(*clip, "title");
        if (!title)
            throw ExtractorError("Unable to extract clip title", false,
                                 "", display_id);
        const Value* clip_id_v = b_get(*clip, "clipName");
        if (!b_truthy(clip_id_v)) clip_id_v = b_get(*clip, "name");
        if (!b_truthy(clip_id_v)) clip_id_v = b_get(*clip, "clipId");
        if (!clip_id_v || clip_id_v->is_null())
            throw ExtractorError("Unable to extract clip id", false, "",
                                 display_id);
        Value clip_id = clip_id_v->deep_copy();

        struct Quality {
            const char* name;
            int width;
            int height;
        };
        static const std::map<std::string, Quality> kQualities = {
            {"low", {"low", 640, 480}},
            {"medium", {"medium", 848, 640}},
            {"high", {"high", 1024, 768}},
            {"high-widescreen", {"high-widescreen", 1280, 720}},
        };
        static const std::vector<std::string> kPreference = {
            "low", "medium", "high", "high-widescreen"};

        struct Allowed {
            std::string ext;
            std::vector<std::string> qualities;
        };
        std::vector<Allowed> allowed_qualities = {
            {"webm", {"high"}},
            {"mp4", {"low", "medium", "high"}},
        };
        bool widescreen =
            b_get(course, "supportsWideScreenVideoFormats") &&
            b_get(course, "supportsWideScreenVideoFormats")->is_bool() &&
            b_get(course, "supportsWideScreenVideoFormats")->as_bool();
        std::string best_quality =
            widescreen ? "high-widescreen" : "high";
        if (widescreen)
            for (auto& allowed : allowed_qualities)
                allowed.qualities.push_back(best_quality);

        if (!b_param_truthy(ctx, "listformats")) {
            std::vector<Allowed> guessed;
            std::string req_format =
                b_param_str(ctx, "format").value_or("best");
            size_t dash = req_format.find('-');
            bool matched = false;
            if (dash != std::string::npos) {
                std::string req_ext = req_format.substr(0, dash);
                std::string rest = req_format.substr(dash + 1);
                // '-'.join(req_quality.split('-')[:2])
                size_t dash2 = rest.find('-');
                std::string req_quality = rest;
                if (dash2 != std::string::npos) {
                    size_t dash3 = rest.find('-', dash2 + 1);
                    if (dash3 != std::string::npos)
                        req_quality = rest.substr(0, dash3);
                }
                for (const auto& allowed : allowed_qualities) {
                    if (req_ext == allowed.ext &&
                        std::find(allowed.qualities.begin(),
                                  allowed.qualities.end(),
                                  req_quality) != allowed.qualities.end()) {
                        guessed = {{req_ext, {req_quality}}};
                        matched = true;
                        break;
                    }
                }
            }
            if (!matched) {
                std::string req_ext =
                    b_param_truthy(ctx, "prefer_free_formats") ? "webm"
                                                               : "mp4";
                guessed = {{req_ext, {best_quality}}};
            }
            allowed_qualities = std::move(guessed);
        }

        long long clip_index_num = 0;
        try {
            clip_index_num = std::stoll(*clip_idx);
        } catch (...) {
            throw ExtractorError("Invalid URL", true);
        }

        std::vector<Value> formats;
        for (const auto& allowed : allowed_qualities) {
            for (const std::string& quality : allowed.qualities) {
                const Quality& q = kQualities.at(quality);
                std::string format_id = allowed.ext + "-" + quality;
                std::string quality_str = std::to_string(q.width) + "x" +
                                          std::to_string(q.height);
                std::optional<Value> viewclip;
                Value body = Value::object(
                    {{"query",
                      Value(graphql_viewclip_query(
                          *author, clip_index_num, *course_name, *name,
                          allowed.ext, quality_str))},
                     {"variables", Value::object({})}});
                try {
                    auto response = download_json(
                        ctx.fetch, PluralsightBase::kGraphqlEp,
                        display_id, std::nullopt, true, body.dump(),
                        {{"Content-Type",
                          "application/json;charset=UTF-8"}},
                        {}, nullptr, ctx.warn);
                    const Value* vc =
                        response ? b_path(*response, {"data", "viewClip"})
                                 : nullptr;
                    if (!vc)
                        throw ExtractorError(
                            "Unable to extract viewClip", false, "",
                            display_id);
                    viewclip = vc->deep_copy();
                } catch (const ExtractorError& e) {
                    // Upstream catches only download ExtractorError;
                    // a missing data.viewClip crashes there. The
                    // marker message keeps that distinction.
                    if (std::string(e.what()) ==
                        "Unable to extract viewClip")
                        throw;
                    Value clip_post = Value::object(
                        {{"author", Value(*author)},
                         {"includeCaptions", Value("false")},
                         {"clipIndex", Value(clip_index_num)},
                         {"courseName", Value(*course_name)},
                         {"locale", Value("en")},
                         {"moduleName", Value(*name)},
                         {"mediaType", Value(allowed.ext)},
                         {"quality", Value(quality_str)}});
                    viewclip = download_json(
                        ctx.fetch,
                        std::string(PluralsightBase::kApiBase) +
                            "/video/clips/viewclip",
                        display_id, std::nullopt, false, clip_post.dump(),
                        {{"Content-Type",
                          "application/json;charset=utf-8"}},
                        {}, nullptr, ctx.warn);
                }
                // Anti-throttling sleep dropped (see header).
                if (!viewclip || !viewclip->truthy() ||
                    !viewclip->is_object())
                    continue;
                const Value* clip_urls = b_get(*viewclip, "urls");
                if (!clip_urls || !clip_urls->is_array()) continue;
                for (const Value* url_data : b_items(clip_urls)) {
                    auto clip_url = b_str_field(*url_data, "url");
                    if (!clip_url || clip_url->empty()) continue;
                    auto cdn = b_str_field(*url_data, "cdn");
                    Value format = Value::object({});
                    format.set("width", Value(q.width));
                    format.set("height", Value(q.height));
                    format.set("url", Value(*clip_url));
                    format.set("ext", Value(allowed.ext));
                    format.set("format_id",
                               Value(cdn && !cdn->empty()
                                         ? format_id + "-" + *cdn
                                         : format_id));
                    format.set("quality",
                               Value(qualities_quality(kPreference,
                                                       quality)));
                    b_set_ll(format, "source_preference",
                             b_int_field(*url_data, "rank"));
                    formats.push_back(std::move(format));
                }
            }
        }

        std::optional<double> duration;
        if (auto raw = b_int_field(*clip, "duration");
            raw && *raw != 0)
            duration = static_cast<double>(*raw);
        else if (const Value* formatted =
                     b_get(*clip, "formattedDuration"))
            duration = parse_duration(*formatted);

        Value subtitles = Value::object({});
        if (b_param_truthy(ctx, "writesubtitles") ||
            b_param_truthy(ctx, "listsubtitles")) {
            const Value* raw_clip_id = b_get(*clip, "clipId");
            auto subs = get_subtitles(
                ctx, *author, *clip_idx,
                raw_clip_id ? b_str_of(raw_clip_id) : std::nullopt,
                "en", *name, duration, display_id);
            if (subs) subtitles = std::move(*subs);
        }

        Value out = Value::object({});
        out.set("id", std::move(clip_id));
        out.set("title", Value(*title));
        b_set_double(out, "duration", duration);
        out.set("creator", Value(*author));
        out.set("formats", b_array_of(std::move(formats)));
        out.set("subtitles", std::move(subtitles));
        return out;
    }

private:
    // Python: GRAPHQL_VIEWCLIP_TMPL with clip_post substituted.
    static std::string graphql_viewclip_query(
        const std::string& author, long long clip_index,
        const std::string& course_name, const std::string& module_name,
        const std::string& media_type, const std::string& quality) {
        return "\nquery viewClip {\n  viewClip(input: {\n    author: \"" +
               author +
               "\",\n    clipIndex: " + std::to_string(clip_index) +
               ",\n    courseName: \"" + course_name +
               "\",\n    includeCaptions: false,\n    locale: \"en\","
               "\n    mediaType: \"" +
               media_type +
               "\",\n    moduleName: \"" + module_name +
               "\",\n    quality: \"" + quality +
               "\"\n  }) {\n    urls {\n      url\n      cdn\n      "
               "rank\n      source\n    },\n    status\n  }\n}";
    }

    // Python: _convert_subtitles (0-based cue numbers kept).
    static std::string convert_subtitles(
        const std::optional<double>& duration, const Value& subs) {
        std::string srt;
        if (!subs.is_array()) return srt;
        const auto& items = subs.as_array();
        auto offset_of = [](const Value& item) {
            const Value* v = b_get(item, "displayTimeOffset");
            if (!v || v->is_null()) v = b_get(item, "DisplayTimeOffset");
            return v ? float_or_none(*v) : std::nullopt;
        };
        for (size_t num = 0; num < items.size(); ++num) {
            auto start = offset_of(items[num]);
            const Value* text_v = b_get(items[num], "text");
            if (!text_v || text_v->is_null())
                text_v = b_get(items[num], "Text");
            auto text = b_str_of(text_v);
            if (!start || !text) continue;
            std::optional<double> end =
                num == items.size() - 1 ? duration
                                        : offset_of(items[num + 1]);
            if (!end) continue;
            srt += std::to_string(num) + "\n" +
                   srt_subtitles_timecode(*start) + " --> " +
                   srt_subtitles_timecode(*end) + "\n" + *text + "\n\n";
        }
        return srt;
    }

    // Python: _get_subtitles.
    static std::optional<Value> get_subtitles(
        ExtractContext& ctx, const std::string& author,
        const std::string& clip_idx,
        const std::optional<std::string>& clip_id,
        const std::string& lang, const std::string& name,
        const std::optional<double>& duration,
        const std::string& video_id) {
        std::optional<Value> captions;
        if (clip_id && !clip_id->empty())
            captions = ctx.json(
                std::string(PluralsightBase::kApiBase) +
                    "/transcript/api/v1/caption/json/" + *clip_id + "/" +
                    lang,
                video_id, false);
        if (!captions || !captions->truthy()) {
            long long clip_index_num = 0;
            try {
                clip_index_num = std::stoll(clip_idx);
            } catch (...) {
                return std::nullopt;
            }
            Value post = Value::object({{"a", Value(author)},
                                        {"cn", Value(clip_index_num)},
                                        {"lc", Value(lang)},
                                        {"m", Value(name)}});
            captions = download_json(
                ctx.fetch,
                std::string(PluralsightBase::kApiBase) +
                    "/player/retrieve-captions",
                video_id, std::nullopt, false, post.dump(),
                {{"Content-Type", "application/json;charset=utf-8"}},
                {}, nullptr, ctx.warn);
        }
        if (!captions || !captions->truthy()) return std::nullopt;
        Value out = Value::object({});
        out.set(lang,
                b_array_of(std::vector<Value>{
                    Value::object({{"ext", Value("json")},
                                   {"data", Value(captions->dump())}}),
                    Value::object(
                        {{"ext", Value("srt")},
                         {"data", Value(convert_subtitles(duration,
                                                           *captions))}}),
                }));
        return out;
    }
};

class PluralsightCourseIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "PluralsightCourse";
    }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|app)\.)?pluralsight\.com/(?:library/)?courses/(?P<id>[^/]+))RE";
    }

    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string course_id = match_id(url).value_or("");
        Value course = PluralsightBase::download_course(
            ctx, course_id, url, course_id, "pluralsight:course");
        auto title = b_str_field(course, "title");
        auto course_name = b_str_field(course, "name");
        const Value* modules = b_get(course, "modules");
        if (!title || !course_name || !modules || !modules->is_array())
            throw ExtractorError("Unable to extract course", false, "",
                                 course_id);
        auto description = b_str_field(course, "description");
        if (!description || description->empty())
            description = b_str_field(course, "shortDescription");

        std::vector<Value> entries;
        long long num = 0;
        for (const Value* module_ : b_items(modules)) {
            ++num;
            auto author = b_str_field(*module_, "author");
            auto module_name = b_str_field(*module_, "name");
            if (!author || author->empty() || !module_name ||
                module_name->empty())
                continue;
            for (const Value* clip : b_items(b_get(*module_, "clips"))) {
                auto clip_index = b_int_field(*clip, "index");
                if (!clip_index) continue;
                std::map<std::string, std::vector<std::string>> query = {
                    {"mode", {"live"}},
                    {"course", {*course_name}},
                    {"author", {*author}},
                    {"name", {*module_name}},
                    {"clip", {std::to_string(*clip_index)}},
                };
                Value entry = Value::object({});
                entry.set("_type", Value("url_transparent"));
                entry.set("url",
                          Value(update_url_query(
                              std::string(PluralsightBase::kApiBase) +
                                  "/player",
                              query)));
                entry.set("ie_key", Value("Pluralsight"));
                b_set_value(entry, "chapter", b_get(*module_, "title"));
                entry.set("chapter_number", Value(num));
                b_set_value(entry, "chapter_id",
                            b_get(*module_, "moduleRef"));
                entries.push_back(std::move(entry));
            }
        }
        return playlist_result(b_array_of(std::move(entries)),
                               course_id, title, description);
    }
};

}  // namespace

void register_batch5_b_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Order is load-bearing for Patreon before PatreonCampaign
    // (dropped lookahead; see file header). Do not sort.
    out.push_back(std::make_shared<PatreonIE>());
    out.push_back(std::make_shared<PatreonCampaignIE>());
    out.push_back(std::make_shared<PBSIE>());
    out.push_back(std::make_shared<PBSKidsIE>());
    out.push_back(std::make_shared<PluralsightIE>());
    out.push_back(std::make_shared<PluralsightCourseIE>());
}

}  // namespace ytdlp

// Site extractors, name-based batch5 (draft part C): peertube
// (peertube.py, 1772 lines upstream, mostly the instance list) +
// pinterest (pinterest.py, 266 lines) + radiko (radiko.py, 263
// lines) + redbee (redbee.py, 380 lines). See extractor_base.hpp
// and the batch4 group file
// (extractors_redgifs_rtvcplay_safari_weibo_wistia_abematv_
// archiveorg_cbs.cpp) for the conventions. Deviations from
// Python are noted inline and in the header blocks below. All
// network access goes through the injected fetcher; tests serve
// canned fixtures only, no real site is contacted.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the
// batch5 group file inside `namespace ytdlp { namespace { ... } }`
// (splitting at the four site banners if other parts land
// between them) and declaring register_batch5_c_extractors() in
// the group header. It includes only public helper headers; no
// core/shared files were edited for this draft. No peertube /
// pinterest / radiko / parliamentlive / rtbf extractor exists
// elsewhere in the tree (grep over src/tests/scripts for
// PeerTube|Pinterest|Radiko|ParliamentLive|RTBF: no hits), so
// there is no cross-group ordering constraint beyond the
// relative order below. Helper names are c_-prefixed to avoid
// collisions with the other batch5 parts.
//
// Classes (8 registered; definitions in upstream file order):
//   peertube.py: PeerTube, PeerTubePlaylist.
//   pinterest.py: Pinterest, PinterestCollection.
//     PinterestBaseIE is a plain struct (not registered).
//   radiko.py: Radiko, RadikoRadio.
//     RadikoBaseIE is a plain struct (not registered).
//   redbee.py: ParliamentLiveUK, RTBF.
//     RedBeeBaseIE is a plain struct (not registered).
// ie_key() is the class name without 'IE' everywhere, NOT
// IE_NAME (so PeerTubePlaylist, not 'PeerTube:Playlist', and
// ParliamentLiveUK, not 'parliamentlive.tv'); the url_result
// ie_key hints use the same convention, as in batch1-4.
// PeerTubePlaylist's hint 'PeerTube', Pinterest's extractor_key
// 'Pinterest' and RTBF's provider hints
// 'Youtube'/'Dailymotion'/'Vimeo' already match upstream.
//
// Registration order IS load-bearing for exactly one pair:
//   PeerTube, PeerTubePlaylist,
//   Pinterest, PinterestCollection,
//   Radiko, RadikoRadio,
//   ParliamentLiveUK, RTBF
// PinterestCollection's pattern /<username>/<id> also matches
// /pin/<digits> (username='pin'), so Pinterest must register
// first. Upstream _extractors.py order is the reverse
// (PinterestCollectionIE before PinterestIE) and only works
// because PinterestCollectionIE.suitable() yields to
// PinterestIE; the C++ suitable() is non-virtual, so do not
// "fix" this back to upstream order. Everything else is
// disjoint on the oracle case set (each case URL matches
// exactly one pattern, except pin URLs which match both
// pinterest patterns): PeerTube video paths
// (videos/watch|embed, api/vN/videos, w/<uuid>) vs playlist
// paths (a|c|w/p/<id>) on the same instance hosts, radiko
// #!/ts/ vs #!/live/, parliamentlive.tv vs rtbf.be, and the
// four sites' hosts against each other (none of
// pinterest.*/radiko.jp/parliamentlive.tv/rtbf.be is a
// PeerTube instance). All proven in the oracle, including
// dispatching the pin case in the wrong order. Keep the
// patterns otherwise verbatim: the unanchored tails are
// upstream's. The (?x) verbose patterns (peertube, pinterest
// base, rtbf) are flattened to their exact non-verbose
// equivalents (PyRegex does not implement verbose mode; batch3
// precedent). PeerTube's _EMBED_REGEX / _extract_embed_urls
// (including the og:platform PeerTube sniffing) is not ported,
// per convention; no other module here has an _EMBED_REGEX.
//
// Secrets: no hardcoded secret is transcribed. Radiko's
// fallback full key and RTBF's Gigya API key are
// PLACEHOLDER_* constants below (fill from upstream at
// integration time if those paths are ever enabled). Runtime
// tokens (radiko auth token, RedBee sessionToken, RTBF
// login_token/JWT) are only forwarded; tests use placeholder
// fixture values. Public identifiers kept verbatim: the
// PeerTube instance host list, RedBee customer/business-unit
// names (UKParliament/ParliamentLive, RTBF/Auvio), radiko app
// headers.
//
// Fetcher limits: the injected fetcher carries url / video_id /
// data / query / headers and returns body + final_url, but has
// no HTTP status, method, response headers, cookies or geo.
// Consequences, noted at each site: radiko's auth1 negotiation
// (token + key length/offset arrive as response headers)
// cannot complete, so cached auth is injected via ctx.params
// instead; RTBF login/cookie handling (_perform_login,
// _NETRC_MACHINE, cookie jar) is not ported, with the
// login_token/JWT likewise injectable via ctx.params; no
// extractor here needs geo beyond radiko's area check, which
// is kept. POST bodies go through the free download_json()
// because ExtractContext::json has no data parameter, and
// manifest calls that need headers use the free
// extract_m3u8_formats() / extract_ism_formats_and_subtitles()
// for the same reason (generic-helper requests in the report).
// json.dumps bodies/queries are compact (Value::dump) where
// Python emits spaces; semantically identical. Null-valued
// keys Python would emit are dropped throughout (null-drop
// convention); always-present upstream keys (formats,
// entries, thumbnails, subtitles, is_live, http_headers, ...)
// stay.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH5_C_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch5_draft_c.cpp batch5_draft_c_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o ./test_batch5_c_bin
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
#include <chrono>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <memory>
#include <optional>
#include <random>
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
// Python parent[key] where the result is subscripted/iterated:
// KeyError/TypeError/AttributeError -> ExtractorError.
const Value& c_require(const Value& parent, const char* key,
                       const std::string& video_id) {
    const Value* v = c_get(parent, key);
    if (!v)
        throw ExtractorError(
            std::string("Unable to extract ") + key, false, "",
            video_id);
    return *v;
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
                                     const char* key) {
    const Value* v = c_get(parent, key);
    if (!v) return std::nullopt;
    return int_or_none(*v);
}
std::optional<double> c_float_field(const Value& parent,
                                    const char* key) {
    const Value* v = c_get(parent, key);
    if (!v) return std::nullopt;
    return float_or_none(*v);
}
// traverse_obj(..., ('key', {str})): only strings survive.
std::optional<std::string> c_str_field(const Value& parent,
                                       const char* key) {
    const Value* v = c_get(parent, key);
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
// Python str(v) for f-string interpolation of a JSON scalar
// (None -> 'None', True -> 'True' via str_or_none).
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
std::optional<std::string> c_opt_string(
    const std::optional<Value>& v) {
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
// traverse_obj(data, 'a', 'b', ...): first usable value, or
// nullptr (Python then applies its default). traverse_obj
// discards unhelpful values (None and {}), so both are skipped.
const Value* c_first_nonnull(
    const Value& parent, std::initializer_list<const char*> keys) {
    for (const char* key : keys) {
        const Value* v = c_get(parent, key);
        if (v && !v->is_null() &&
            !(v->is_object() && v->as_object().empty()))
            return v;
    }
    return nullptr;
}
// Python unified_timestamp(v): epoch numbers pass through,
// strings are parsed, anything else is None. (Value numbers are
// doubles, so an integral float timestamp is indistinguishable
// from an int here.)
std::optional<long long> c_unified_ts(const Value* v,
                                      bool day_first = true) {
    if (!v || v->is_null()) return std::nullopt;
    if (v->is_number())
        return static_cast<long long>(v->as_number());
    if (v->is_string()) return unified_timestamp(v->as_string(),
                                                 day_first);
    return std::nullopt;
}
// Python get_param(name) truthiness / string value via ctx.params.
bool c_param_truthy(ExtractContext& ctx, const char* key) {
    const Value* v = ctx.params.find(key);
    return v && v->truthy();
}
std::optional<std::string> c_param_str(ExtractContext& ctx,
                                       const char* key) {
    const Value* v = ctx.params.find(key);
    if (v && v->is_string() && !v->as_string().empty())
        return v->as_string();
    return std::nullopt;
}
Value c_formats_value(std::vector<Value>&& formats) {
    Value out = Value::array({});
    for (Value& f : formats)
        out.as_array().push_back(std::move(f));
    return out;
}
bool c_starts_with(const std::string& s, const char* prefix) {
    return s.rfind(prefix, 0) == 0;
}

// ===== peertube =====
// Deviations from Python (also noted inline):
//  - _EMBED_REGEX / _extract_embed_urls / _extract_peertube_url
//    (og:platform sniffing for unknown instances) not ported.
//    Unknown instances are still reachable via the explicit
//    peertube:<host>:<id> form, as upstream.
//  - OnDemandPagedList is eager here: playlist pages are
//    fetched until a short page (< 30 entries), capped at 1000
//    pages (ExtractorError past that; upstream is lazy and
//    uncapped, bounded only by the caller's playlist slicing).
//  - extract_subtitles honours writesubtitles/listsubtitles
//    params exactly as upstream common.py: without them,
//    subtitles is {} and no captions request is made. When
//    captions are requested but the payload is not a dict with
//    a data list, upstream returns None, so the subtitles key
//    is dropped here (null-drop).
//  - Upstream bug preserved: `if nsfw is bool:` compares the
//    value to the bool type and is always False, so age_limit
//    is always None upstream and always dropped here, even for
//    nsfw=true videos.
//  - Description length is measured in bytes here, code points
//    upstream (the >= 250 full-description refetch can trigger
//    earlier for multibyte text).
//  - Null keys dropped: description/thumbnail/timestamp/
//    uploader*/channel*/language/license/duration/view_count/
//    like_count/dislike_count/age_limit/tags/categories and
//    format format_id/filesize/fps when None upstream. Always
//    present: id, title, formats, is_live, webpage_url,
//    http_headers ({} without a videopassword), subtitles
//    (unless the captions payload was unusable, see above),
//    playlist entries/id/thumbnail ('' when no thumbnailPath,
//    format_field's default, as upstream).
//  - Python crashes become ExtractorError/skip: video payload
//    not a dict or without 'name', playlist info fetch failure
//    or non-dict payload (upstream info.get on None), playlist
//    page payload not a dict; non-dict caption/file/playlist
//    entries and non-list files/streamingPlaylists are skipped
//    where upstream would raise AttributeError/TypeError.
//    try_get(..., int) id fields accept any integral JSON
//    number here (Value cannot tell 3 from 3.0).

// Python: PeerTubeIE._INSTANCES_RE, verbatim (1292 hosts,
// including upstream's duplicated canard.tube), flattened from
// (?x) form. Taken from
// https://instances.joinpeertube.org/instances upstream.
const std::string& c_peertube_instances_re() {
    static const std::string re =
        "(?:"
        R"RE(0ch\.tv|3dctube\.3dcandy\.social|all\.electric\.kitchen|)RE"
        R"RE(alterscope\.fr|anarchy\.tube|apathy\.tv|)RE"
        R"RE(apertatube\.net|archive\.nocopyrightintended\.tv|archive\.reclaim\.tv|)RE"
        R"RE(area51\.media|astrotube-ufe\.obspm\.fr|astrotube\.obspm\.fr|)RE"
        R"RE(audio\.freediverse\.com|azxtube\.youssefc\.tn|bark\.video|)RE"
        R"RE(battlepenguin\.video|bava\.tv|bee-tube\.fr|)RE"
        R"RE(beetoons\.tv|biblion\.refchat\.net|biblioteca\.theowlclub\.net|)RE"
        R"RE(bideoak\.argia\.eus|bideoteka\.eus|birdtu\.be|)RE"
        R"RE(bitcointv\.com|bonn\.video|breeze\.tube|)RE"
        R"RE(brioco\.live|brocosoup\.fr|canal\.facil\.services|)RE"
        R"RE(canard\.tube|cdn01\.tilvids\.com|celluloid-media\.huma-num\.fr|)RE"
        R"RE(chicago1\.peertube\.support|cliptube\.org|cloudtube\.ise\.fraunhofer\.de|)RE"
        R"RE(comf\.tube|comics\.peertube\.biz|commons\.tube|)RE"
        R"RE(communitymedia\.video|conspiracydistillery\.com|crank\.recoil\.org|)RE"
        R"RE(dalek\.zone|dalliance\.network|dangly\.parts|)RE"
        R"RE(darkvapor\.nohost\.me|daschauher\.aksel\.rocks|digitalcourage\.video|)RE"
        R"RE(displayeurope\.video|ds106\.tv|dud-video\.inf\.tu-dresden\.de|)RE"
        R"RE(dud175\.inf\.tu-dresden\.de|dytube\.com|ebildungslabor\.video|)RE"
        R"RE(evangelisch\.video|fair\.tube|fedi\.video|)RE"
        R"RE(fedimovie\.com|fediverse\.tv|film\.k-prod\.fr|)RE"
        R"RE(flipboard\.video|foss\.video|fossfarmers\.company|)RE"
        R"RE(fotogramas\.politicaconciencia\.org|freediverse\.com|freesoto-u2151\.vm\.elestio\.app|)RE"
        R"RE(freesoto\.tv|garr\.tv|greatview\.video|)RE"
        R"RE(grypstube\.uni-greifswald\.de|habratube\.site|ilbjach\.ru|)RE"
        R"RE(infothema\.net|itvplus\.iiens\.net|johnydeep\.net|)RE"
        R"RE(juggling\.digital|jupiter\.tube|kadras\.live|)RE"
        R"RE(kino\.kompot\.si|kino\.schuerz\.at|kinowolnosc\.pl|)RE"
        R"RE(kirche\.peertube-host\.de|kiwi\.froggirl\.club|kodcast\.com|)RE"
        R"RE(kolektiva\.media|kpop\.22x22\.ru|kumi\.tube|)RE"
        R"RE(la2\.peertube\.support|la3\.peertube\.support|la4\.peertube\.support|)RE"
        R"RE(lastbreach\.tv|lawsplaining\.peertube\.biz|leopard\.tube|)RE"
        R"RE(live\.codinglab\.ch|live\.libratoi\.org|live\.oldskool\.fi|)RE"
        R"RE(live\.solari\.com|lucarne\.balsamine\.be|luxtube\.lu|)RE"
        R"RE(makertube\.net|media\.econoalchemist\.com|media\.exo\.cat|)RE"
        R"RE(media\.fsfe\.org|media\.gzevd\.de|media\.interior\.edu\.uy|)RE"
        R"RE(media\.krashboyz\.org|media\.mzhd\.de|media\.smz-ma\.de|)RE"
        R"RE(media\.theplattform\.net|media\.undeadnetwork\.de|medias\.debrouillonet\.org|)RE"
        R"RE(medias\.pingbase\.net|mediatube\.fermalo\.fr|melsungen\.peertube-host\.de|)RE"
        R"RE(merci-la-police\.fr|mindlyvideos\.com|mirror\.peertube\.metalbanana\.net|)RE"
        R"RE(mirrored\.rocks|mix\.video|mountaintown\.video|)RE"
        R"RE(movies\.metricsmaster\.eu|mtube\.mooo\.com|mytube\.kn-cloud\.de|)RE"
        R"RE(mytube\.le5emeaxe\.fr|mytube\.madzel\.de|nadajemy\.com|)RE"
        R"RE(nanawel-peertube\.dyndns\.org|neat\.tube|nethack\.tv|)RE"
        R"RE(nicecrew\.tv|nightshift\.minnix\.dev|nolog\.media|)RE"
        R"RE(nyltube\.nylarea\.com|ocfedtest\.hosted\.spacebear\.ee|openmedia\.edunova\.it|)RE"
        R"RE(p2ptv\.ru|p\.eertu\.be|p\.lu|)RE"
        R"RE(pastafriday\.club|patriottube\.sonsofliberty\.red|pcbu\.nl|)RE"
        R"RE(peer\.azurs\.fr|peer\.d0g4\.me|peer\.lukeog\.com|)RE"
        R"RE(peer\.madiator\.cloud|peer\.raise-uav\.com|peershare\.togart\.de|)RE"
        R"RE(peertube-blablalinux\.be|peertube-demo\.learning-hub\.fr|peertube-docker\.cpy\.re|)RE"
        R"RE(peertube-eu\.howlround\.com|peertube-u5014\.vm\.elestio\.app|peertube-us\.howlround\.com|)RE"
        R"RE(peertube\.020\.pl|peertube\.0x5e\.eu|peertube\.1984\.cz|)RE"
        R"RE(peertube\.2i2l\.net|peertube\.adjutor\.xyz|peertube\.adresse\.data\.gouv\.fr|)RE"
        R"RE(peertube\.alpharius\.io|peertube\.am-networks\.fr|peertube\.anduin\.net|)RE"
        R"RE(peertube\.anti-logic\.com|peertube\.arch-linux\.cz|peertube\.art3mis\.de|)RE"
        R"RE(peertube\.artsrn\.ualberta\.ca|peertube\.askan\.info|peertube\.astral0pitek\.synology\.me|)RE"
        R"RE(peertube\.atsuchan\.page|peertube\.automat\.click|peertube\.b38\.rural-it\.org|)RE"
        R"RE(peertube\.be|peertube\.beeldengeluid\.nl|peertube\.bgzashtita\.es|)RE"
        R"RE(peertube\.bike|peertube\.bildung-ekhn\.de|peertube\.biz|)RE"
        R"RE(peertube\.br0\.fr|peertube\.bridaahost\.ynh\.fr|peertube\.bubbletea\.dev|)RE"
        R"RE(peertube\.bubuit\.net|peertube\.cabaal\.net|peertube\.chatinbit\.com|)RE"
        R"RE(peertube\.chaunchy\.com|peertube\.chir\.rs|peertube\.christianpacaud\.com|)RE"
        R"RE(peertube\.chtisurel\.net|peertube\.chuggybumba\.com|peertube\.cipherbliss\.com|)RE"
        R"RE(peertube\.cirkau\.art|peertube\.cloud\.nerdraum\.de|peertube\.cloud\.sans\.pub|)RE"
        R"RE(peertube\.coko\.foundation|peertube\.communecter\.org|peertube\.concordia\.social|)RE"
        R"RE(peertube\.corrigan\.xyz|peertube\.cpge-brizeux\.fr|peertube\.ctseuro\.com|)RE"
        R"RE(peertube\.cuatrolibertades\.org|peertube\.cube4fun\.net|peertube\.dair-institute\.org|)RE"
        R"RE(peertube\.davigge\.com|peertube\.dc\.pini\.fr|peertube\.deadtom\.me|)RE"
        R"RE(peertube\.debian\.social|peertube\.delta0189\.xyz|peertube\.demonix\.fr|)RE"
        R"RE(peertube\.designersethiques\.org|peertube\.desmu\.fr|peertube\.devol\.it|)RE"
        R"RE(peertube\.dk|peertube\.doesstuff\.social|peertube\.eb8\.org|)RE"
        R"RE(peertube\.education-forum\.com|peertube\.elforcer\.ru|peertube\.em\.id\.lv|)RE"
        R"RE(peertube\.ethibox\.fr|peertube\.eu\.org|peertube\.european-pirates\.eu|)RE"
        R"RE(peertube\.eus|peertube\.euskarabildua\.eus|peertube\.expi\.studio|)RE"
        R"RE(peertube\.familie-berner\.de|peertube\.familleboisteau\.fr|peertube\.fedihost\.website|)RE"
        R"RE(peertube\.fenarinarsa\.com|peertube\.festnoz\.de|peertube\.forteza\.fr|)RE"
        R"RE(peertube\.freestorm\.online|peertube\.functional\.cafe|peertube\.gaminglinux\.fr|)RE"
        R"RE(peertube\.gargantia\.fr|peertube\.geekgalaxy\.fr|peertube\.gemlog\.ca|)RE"
        R"RE(peertube\.genma\.fr|peertube\.get-racing\.de|peertube\.ghis94\.ovh|)RE"
        R"RE(peertube\.gidikroon\.eu|peertube\.giftedmc\.com|peertube\.grosist\.fr|)RE"
        R"RE(peertube\.gruntwerk\.org|peertube\.gsugambit\.com|peertube\.hackerfoo\.com|)RE"
        R"RE(peertube\.hellsite\.net|peertube\.helvetet\.eu|peertube\.histoirescrepues\.fr|)RE"
        R"RE(peertube\.home\.x0r\.fr|peertube\.hyperfreedom\.org|peertube\.ichigo\.everydayimshuflin\.com|)RE"
        R"RE(peertube\.ifwo\.eu|peertube\.in\.ua|peertube\.inapurna\.org|)RE"
        R"RE(peertube\.informaction\.info|peertube\.interhop\.org|peertube\.it|)RE"
        R"RE(peertube\.it-arts\.net|peertube\.jensdiemer\.de|peertube\.johntheserg\.al|)RE"
        R"RE(peertube\.kaleidos\.net|peertube\.kalua\.im|peertube\.kcore\.org|)RE"
        R"RE(peertube\.keazilla\.net|peertube\.klaewyss\.fr|peertube\.kleph\.eu|)RE"
        R"RE(peertube\.kodein\.be|peertube\.kooperatywa\.tech|peertube\.kriom\.net|)RE"
        R"RE(peertube\.kx\.studio|peertube\.kyriog\.eu|peertube\.la-famille-muller\.fr|)RE"
        R"RE(peertube\.labeuropereunion\.eu|peertube\.lagvoid\.com|peertube\.lhc\.net\.br|)RE"
        R"RE(peertube\.libresolutions\.network|peertube\.libretic\.fr|peertube\.librosphere\.fr|)RE"
        R"RE(peertube\.logilab\.fr|peertube\.lon\.tv|peertube\.louisematic\.site|)RE"
        R"RE(peertube\.luckow\.org|peertube\.luga\.at|peertube\.lyceeconnecte\.fr|)RE"
        R"RE(peertube\.madixam\.xyz|peertube\.magicstone\.dev|peertube\.marienschule\.de|)RE"
        R"RE(peertube\.marud\.fr|peertube\.maxweiss\.io|peertube\.miguelcr\.me|)RE"
        R"RE(peertube\.mikemestnik\.net|peertube\.mobilsicher\.de|peertube\.monlycee\.net|)RE"
        R"RE(peertube\.mxinfo\.fr|peertube\.naln1\.ca|peertube\.netzbegruenung\.de|)RE"
        R"RE(peertube\.nicolastissot\.fr|peertube\.nogafam\.fr|peertube\.normalgamingcommunity\.cz|)RE"
        R"RE(peertube\.nz|peertube\.offerman\.com|peertube\.ohioskates\.com|)RE"
        R"RE(peertube\.onionstorm\.net|peertube\.opencloud\.lu|peertube\.otakufarms\.com|)RE"
        R"RE(peertube\.paladyn\.org|peertube\.pix-n-chill\.fr|peertube\.r2\.enst\.fr|)RE"
        R"RE(peertube\.r5c3\.fr|peertube\.redpill-insight\.com|peertube\.researchinstitute\.at|)RE"
        R"RE(peertube\.revelin\.fr|peertube\.rlp\.schule|peertube\.rokugan\.fr|)RE"
        R"RE(peertube\.rougevertbleu\.tv|peertube\.roundpond\.net|peertube\.rural-it\.org|)RE"
        R"RE(peertube\.satoshishop\.de|peertube\.scyldings\.com|peertube\.securitymadein\.lu|)RE"
        R"RE(peertube\.semperpax\.com|peertube\.semweb\.pro|peertube\.sensin\.eu|)RE"
        R"RE(peertube\.sidh\.bzh|peertube\.skorpil\.cz|peertube\.smertrios\.com|)RE"
        R"RE(peertube\.sqweeb\.net|peertube\.stattzeitung\.org|peertube\.stream|)RE"
        R"RE(peertube\.su|peertube\.swrs\.net|peertube\.takeko\.cyou|)RE"
        R"RE(peertube\.taxinachtegel\.de|peertube\.teftera\.com|peertube\.teutronic-services\.de|)RE"
        R"RE(peertube\.ti-fr\.com|peertube\.tiennot\.net|peertube\.tmp\.rcp\.tf|)RE"
        R"RE(peertube\.tspu\.edu\.ru|peertube\.tv|peertube\.tweb\.tv|)RE"
        R"RE(peertube\.underworld\.fr|peertube\.vapronva\.pw|peertube\.veen\.world|)RE"
        R"RE(peertube\.vesdia\.eu|peertube\.virtual-assembly\.org|peertube\.viviers-fibre\.net|)RE"
        R"RE(peertube\.vlaki\.cz|peertube\.wiesbaden\.social|peertube\.wivodaim\.net|)RE"
        R"RE(peertube\.wtf|peertube\.wtfayla\.net|peertube\.xrcb\.cat|)RE"
        R"RE(peertube\.xwiki\.com|peertube\.zd\.do|peertube\.zetamc\.net|)RE"
        R"RE(peertube\.zmuuf\.org|peertube\.zoz-serv\.org|peertube\.zwindler\.fr|)RE"
        R"RE(peervideo\.ru|periscope\.numenaute\.org|pete\.warpnine\.de|)RE"
        R"RE(petitlutinartube\.fr|phijkchu\.com|phoenixproject\.group|)RE"
        R"RE(piraten\.space|pirtube\.calut\.fr|pityu\.flaki\.hu|)RE"
        R"RE(play\.mittdata\.se|player\.ojamajo\.moe|podlibre\.video|)RE"
        R"RE(portal\.digilab\.nfa\.cz|private\.fedimovie\.com|pt01\.lehrerfortbildung-bw\.de|)RE"
        R"RE(pt\.diaspodon\.fr|pt\.freedomwolf\.cc|pt\.gordons\.gen\.nz|)RE"
        R"RE(pt\.ilyamikcoder\.com|pt\.irnok\.net|pt\.mezzo\.moe|)RE"
        R"RE(pt\.na4\.eu|pt\.netcraft\.ch|pt\.rwx\.ch|)RE"
        R"RE(pt\.sfunk1x\.com|pt\.thishorsie\.rocks|pt\.vern\.cc|)RE"
        R"RE(ptb\.lunarviews\.net|ptube\.de|ptube\.ranranhome\.info|)RE"
        R"RE(puffy\.tube|puppet\.zone|qtube\.qlyoung\.net|)RE"
        R"RE(quantube\.win|rankett\.net|replay\.jres\.org|)RE"
        R"RE(review\.peertube\.biz|sdmtube\.fr|secure\.direct-live\.net|)RE"
        R"RE(secure\.scanovid\.com|seka\.pona\.la|serv3\.wiki-tube\.de|)RE"
        R"RE(skeptube\.fr|social\.fedimovie\.com|socpeertube\.ru|)RE"
        R"RE(sovran\.video|special\.videovortex\.tv|spectra\.video|)RE"
        R"RE(stl1988\.peertube-host\.de|stream\.biovisata\.lt|stream\.conesphere\.cloud|)RE"
        R"RE(stream\.elven\.pw|stream\.jurnalfm\.md|stream\.k-prod\.fr|)RE"
        R"RE(stream\.litera\.tools|stream\.nuemedia\.se|stream\.rlp-media\.de|)RE"
        R"RE(stream\.vrse\.be|studios\.racer159\.com|styxhexenhammer666\.com|)RE"
        R"RE(syrteplay\.obspm\.fr|t\.0x0\.st|tbh\.co-shaoghal\.net|)RE"
        R"RE(test-fab\.ynh\.fr|testube\.distrilab\.fr|tgi\.hosted\.spacebear\.ee|)RE"
        R"RE(theater\.ethernia\.net|thecool\.tube|thevideoverse\.com|)RE"
        R"RE(tilvids\.com|tinkerbetter\.tube|tinsley\.video|)RE"
        R"RE(trailers\.ddigest\.com|tube-action-educative\.apps\.education\.fr|tube-arts-lettres-sciences-humaines\.apps\.education\.fr|)RE"
        R"RE(tube-cycle-2\.apps\.education\.fr|tube-cycle-3\.apps\.education\.fr|tube-education-physique-et-sportive\.apps\.education\.fr|)RE"
        R"RE(tube-enseignement-professionnel\.apps\.education\.fr|tube-institutionnel\.apps\.education\.fr|tube-langues-vivantes\.apps\.education\.fr|)RE"
        R"RE(tube-maternelle\.apps\.education\.fr|tube-numerique-educatif\.apps\.education\.fr|tube-sciences-technologies\.apps\.education\.fr|)RE"
        R"RE(tube-test\.apps\.education\.fr|tube1\.perron-service\.de|tube\.9minuti\.it|)RE"
        R"RE(tube\.abolivier\.bzh|tube\.alado\.space|tube\.amic37\.fr|)RE"
        R"RE(tube\.area404\.cloud|tube\.arthack\.nz|tube\.asulia\.fr|)RE"
        R"RE(tube\.awkward\.company|tube\.azbyka\.ru|tube\.azkware\.net|)RE"
        R"RE(tube\.bartrip\.me\.uk|tube\.belowtoxic\.media|tube\.bingle\.plus|)RE"
        R"RE(tube\.bit-friends\.de|tube\.bstly\.de|tube\.chosto\.me|)RE"
        R"RE(tube\.cms\.garden|tube\.communia\.org|tube\.cyberia\.club|)RE"
        R"RE(tube\.cybershock\.life|tube\.dembased\.xyz|tube\.dev\.displ\.eu|)RE"
        R"RE(tube\.digitalesozialearbeit\.de|tube\.distrilab\.fr|tube\.doortofreedom\.org|)RE"
        R"RE(tube\.dsocialize\.net|tube\.e-jeremy\.com|tube\.ebin\.club|)RE"
        R"RE(tube\.elemac\.fr|tube\.erzbistum-hamburg\.de|tube\.exozy\.me|)RE"
        R"RE(tube\.fdn\.fr|tube\.fedi\.quebec|tube\.fediverse\.at|)RE"
        R"RE(tube\.felinn\.org|tube\.flokinet\.is|tube\.foad\.me\.uk|)RE"
        R"RE(tube\.freepeople\.fr|tube\.friloux\.me|tube\.froth\.zone|)RE"
        R"RE(tube\.fulda\.social|tube\.futuretic\.fr|tube\.g1zm0\.de|)RE"
        R"RE(tube\.g4rf\.net|tube\.gaiac\.io|tube\.geekyboo\.net|)RE"
        R"RE(tube\.genb\.de|tube\.ghk-academy\.info|tube\.gi-it\.de|)RE"
        R"RE(tube\.grap\.coop|tube\.graz\.social|tube\.grin\.hu|)RE"
        R"RE(tube\.hokai\.lol|tube\.int5\.net|tube\.interhacker\.space|)RE"
        R"RE(tube\.invisible\.ch|tube\.io18\.top|tube\.itsg\.host|)RE"
        R"RE(tube\.jeena\.net|tube\.kh-berlin\.de|tube\.kockatoo\.org|)RE"
        R"RE(tube\.kotur\.org|tube\.koweb\.fr|tube\.la-dina\.net|)RE"
        R"RE(tube\.lab\.nrw|tube\.lacaveatonton\.ovh|tube\.laurent-malys\.fr|)RE"
        R"RE(tube\.leetdreams\.ch|tube\.linkse\.media|tube\.lokad\.com|)RE"
        R"RE(tube\.lucie-philou\.com|tube\.media-techport\.de|tube\.morozoff\.pro|)RE"
        R"RE(tube\.neshweb\.net|tube\.nestor\.coop|tube\.network\.europa\.eu|)RE"
        R"RE(tube\.nicfab\.eu|tube\.nieuwwestbrabant\.nl|tube\.nogafa\.org|)RE"
        R"RE(tube\.novg\.net|tube\.nox-rhea\.org|tube\.nuagelibre\.fr|)RE"
        R"RE(tube\.numerique\.gouv\.fr|tube\.nuxnik\.com|tube\.nx12\.net|)RE"
        R"RE(tube\.octaplex\.net|tube\.oisux\.org|tube\.okcinfo\.news|)RE"
        R"RE(tube\.onlinekirche\.net|tube\.opportunis\.me|tube\.oraclefilms\.com|)RE"
        R"RE(tube\.org\.il|tube\.pacapime\.ovh|tube\.parinux\.org|)RE"
        R"RE(tube\.pastwind\.top|tube\.picasoft\.net|tube\.pilgerweg-21\.de|)RE"
        R"RE(tube\.pmj\.rocks|tube\.pol\.social|tube\.ponsonaille\.fr|)RE"
        R"RE(tube\.portes-imaginaire\.org|tube\.public\.apolut\.net|tube\.pustule\.org|)RE"
        R"RE(tube\.pyngu\.com|tube\.querdenken-711\.de|tube\.rebellion\.global|)RE"
        R"RE(tube\.reseau-canope\.fr|tube\.rhythms-of-resistance\.org|tube\.risedsky\.ovh|)RE"
        R"RE(tube\.rooty\.fr|tube\.rsi\.cnr\.it|tube\.ryne\.moe|)RE"
        R"RE(tube\.schleuss\.online|tube\.schule\.social|tube\.sekretaerbaer\.net|)RE"
        R"RE(tube\.shanti\.cafe|tube\.shela\.nu|tube\.skrep\.in|)RE"
        R"RE(tube\.sleeping\.town|tube\.sp-codes\.de|tube\.spdns\.org|)RE"
        R"RE(tube\.systerserver\.net|tube\.systest\.eu|tube\.tappret\.fr|)RE"
        R"RE(tube\.techeasy\.org|tube\.thierrytalbert\.fr|tube\.tinfoil-hat\.net|)RE"
        R"RE(tube\.toldi\.eu|tube\.tpshd\.de|tube\.trax\.im|)RE"
        R"RE(tube\.troopers\.agency|tube\.ttk\.is|tube\.tuxfriend\.fr|)RE"
        R"RE(tube\.tylerdavis\.xyz|tube\.ullihome\.de|tube\.ulne\.be|)RE"
        R"RE(tube\.undernet\.uy|tube\.vrpnet\.org|tube\.wolfe\.casa|)RE"
        R"RE(tube\.xd0\.de|tube\.xn--baw-joa\.social|tube\.xy-space\.de|)RE"
        R"RE(tube\.yapbreak\.fr|tubedu\.org|tubulus\.openlatin\.org|)RE"
        R"RE(turtleisland\.video|tututu\.tube|tv\.adast\.dk|)RE"
        R"RE(tv\.adn\.life|tv\.arns\.lt|tv\.atmx\.ca|)RE"
        R"RE(tv\.based\.quest|tv\.farewellutopia\.com|tv\.filmfreedom\.net|)RE"
        R"RE(tv\.gravitons\.org|tv\.io\.seg\.br|tv\.lumbung\.space|)RE"
        R"RE(tv\.pirateradio\.social|tv\.pirati\.cz|tv\.santic-zombie\.ru|)RE"
        R"RE(tv\.undersco\.re|tv\.zonepl\.net|tvox\.ru|)RE"
        R"RE(twctube\.twc-zone\.eu|twobeek\.com|urbanists\.video|)RE"
        R"RE(v\.9tail\.net|v\.basspistol\.org|v\.j4\.lc|)RE"
        R"RE(v\.kisombrella\.top|v\.koa\.im|v\.kyaru\.xyz|)RE"
        R"RE(v\.lor\.sh|v\.mkp\.ca|v\.posm\.gay|)RE"
        R"RE(v\.slaycer\.top|veedeo\.org|vhs\.absturztau\.be|)RE"
        R"RE(vid\.cthos\.dev|vid\.kinuseka\.us|vid\.mkp\.ca|)RE"
        R"RE(vid\.nocogabriel\.fr|vid\.norbipeti\.eu|vid\.northbound\.online|)RE"
        R"RE(vid\.ohboii\.de|vid\.plantplotting\.co\.uk|vid\.pretok\.tv|)RE"
        R"RE(vid\.prometheus\.systems|vid\.soafen\.love|vid\.twhtv\.club|)RE"
        R"RE(vid\.wildeboer\.net|video-cave-v2\.de|video-liberty\.com|)RE"
        R"RE(video\.076\.ne\.jp|video\.1146\.nohost\.me|video\.9wd\.eu|)RE"
        R"RE(video\.abraum\.de|video\.ados\.accoord\.fr|video\.amiga-ng\.org|)RE"
        R"RE(video\.anartist\.org|video\.asgardius\.company|video\.audiovisuel-participatif\.org|)RE"
        R"RE(video\.bards\.online|video\.barkoczy\.social|video\.benetou\.fr|)RE"
        R"RE(video\.beyondwatts\.social|video\.bgeneric\.net|video\.bilecik\.edu\.tr|)RE"
        R"RE(video\.blast-info\.fr|video\.bmu\.cloud|video\.catgirl\.biz|)RE"
        R"RE(video\.causa-arcana\.com|video\.chasmcity\.net|video\.chbmeyer\.de|)RE"
        R"RE(video\.cigliola\.com|video\.citizen4\.eu|video\.clumsy\.computer|)RE"
        R"RE(video\.cnnumerique\.fr|video\.cnr\.it|video\.cnt\.social|)RE"
        R"RE(video\.coales\.co|video\.comune\.trento\.it|video\.coyp\.us|)RE"
        R"RE(video\.csc49\.fr|video\.davduf\.net|video\.davejansen\.com|)RE"
        R"RE(video\.dlearning\.nl|video\.dnfi\.no|video\.dresden\.network|)RE"
        R"RE(video\.drgnz\.club|video\.dudenas\.lt|video\.eientei\.org|)RE"
        R"RE(video\.ellijaymakerspace\.org|video\.emergeheart\.info|video\.eradicatinglove\.xyz|)RE"
        R"RE(video\.everythingbagel\.me|video\.extremelycorporate\.ca|video\.fabiomanganiello\.com|)RE"
        R"RE(video\.fedi\.bzh|video\.fhtagn\.org|video\.firehawk-systems\.com|)RE"
        R"RE(video\.fox-romka\.ru|video\.fuss\.bz\.it|video\.glassbeadcollective\.org|)RE"
        R"RE(video\.graine-pdl\.org|video\.gyt\.is|video\.hainry\.fr|)RE"
        R"RE(video\.hardlimit\.com|video\.hostux\.net|video\.igem\.org|)RE"
        R"RE(video\.infojournal\.fr|video\.internet-czas-dzialac\.pl|video\.interru\.io|)RE"
        R"RE(video\.ipng\.ch|video\.ironsysadmin\.com|video\.islameye\.com|)RE"
        R"RE(video\.jacen\.moe|video\.jadin\.me|video\.jeffmcbride\.net|)RE"
        R"RE(video\.jigmedatse\.com|video\.kuba-orlik\.name|video\.lacalligramme\.fr|)RE"
        R"RE(video\.lanceurs-alerte\.fr|video\.laotra\.red|video\.lapineige\.fr|)RE"
        R"RE(video\.laraffinerie\.re|video\.lavolte\.net|video\.liberta\.vip|)RE"
        R"RE(video\.libreti\.net|video\.licentia\.net|video\.linc\.systems|)RE"
        R"RE(video\.linux\.it|video\.linuxtrent\.it|video\.liveitlive\.show|)RE"
        R"RE(video\.lono\.space|video\.lrose\.de|video\.lunago\.net|)RE"
        R"RE(video\.lundi\.am|video\.lycee-experimental\.org|video\.maechler\.cloud|)RE"
        R"RE(video\.marcorennmaus\.de|video\.mass-trespass\.uk|video\.matomocamp\.org|)RE"
        R"RE(video\.medienzentrum-harburg\.de|video\.mentality\.rip|video\.metaversum\.wtf|)RE"
        R"RE(video\.midreality\.com|video\.mttv\.it|video\.mugoreve\.fr|)RE"
        R"RE(video\.mxtthxw\.art|video\.mycrowd\.ca|video\.niboe\.info|)RE"
        R"RE(video\.nogafam\.es|video\.nstr\.no|video\.occm\.cc|)RE"
        R"RE(video\.off-investigation\.fr|video\.olos311\.org|video\.ordinobsolete\.fr|)RE"
        R"RE(video\.osvoj\.ru|video\.ourcommon\.cloud|video\.ozgurkon\.org|)RE"
        R"RE(video\.pcf\.fr|video\.pcgaldo\.com|video\.phyrone\.de|)RE"
        R"RE(video\.poul\.org|video\.publicspaces\.net|video\.pullopen\.xyz|)RE"
        R"RE(video\.r3s\.nrw|video\.rainevixen\.com|video\.resolutions\.it|)RE"
        R"RE(video\.retroedge\.tech|video\.rhizome\.org|video\.rlp-media\.de|)RE"
        R"RE(video\.rs-einrich\.de|video\.rubdos\.be|video\.sadmin\.io|)RE"
        R"RE(video\.sftblw\.moe|video\.shitposter\.club|video\.simplex-software\.ru|)RE"
        R"RE(video\.slipfox\.xyz|video\.snug\.moe|video\.software-fuer-engagierte\.de|)RE"
        R"RE(video\.soi\.ch|video\.sonet\.ws|video\.surazal\.net|)RE"
        R"RE(video\.taskcards\.eu|video\.team-lcbs\.eu|video\.techforgood\.social|)RE"
        R"RE(video\.telemillevaches\.net|video\.thepolarbear\.co\.uk|video\.thinkof\.name|)RE"
        R"RE(video\.tii\.space|video\.tkz\.es|video\.trankil\.info|)RE"
        R"RE(video\.triplea\.fr|video\.tum\.social|video\.turbo\.chat|)RE"
        R"RE(video\.uriopss-pdl\.fr|video\.ustim\.ru|video\.ut0pia\.org|)RE"
        R"RE(video\.vaku\.org\.ua|video\.vegafjord\.me|video\.veloma\.org|)RE"
        R"RE(video\.violoncello\.ch|video\.voidconspiracy\.band|video\.wakkeren\.nl|)RE"
        R"RE(video\.windfluechter\.org|video\.ziez\.eu|videos-passages\.huma-num\.fr|)RE"
        R"RE(videos\.aadtp\.be|videos\.ahp-numerique\.fr|videos\.alamaisondulibre\.org|)RE"
        R"RE(videos\.archigny\.net|videos\.aroaduntraveled\.com|videos\.b4tech\.org|)RE"
        R"RE(videos\.benjaminbrady\.ie|videos\.bik\.opencloud\.lu|videos\.cloudron\.io|)RE"
        R"RE(videos\.codingotaku\.com|videos\.coletivos\.org|videos\.collate\.social|)RE"
        R"RE(videos\.danksquad\.org|videos\.digitaldragons\.eu|videos\.dromeadhere\.fr|)RE"
        R"RE(videos\.explain-it\.org|videos\.factsonthegroundshow\.com|videos\.foilen\.com|)RE"
        R"RE(videos\.fsci\.in|videos\.gamercast\.net|videos\.gianmarco\.gg|)RE"
        R"RE(videos\.globenet\.org|videos\.grafo\.zone|videos\.hauspie\.fr|)RE"
        R"RE(videos\.hush\.is|videos\.hyphalfusion\.network|videos\.icum\.to|)RE"
        R"RE(videos\.im\.allmendenetz\.de|videos\.jacksonchen666\.com|videos\.john-livingston\.fr|)RE"
        R"RE(videos\.knazarov\.com|videos\.kuoushi\.com|videos\.laliguepaysdelaloire\.org|)RE"
        R"RE(videos\.lemouvementassociatif-pdl\.org|videos\.leslionsfloorball\.fr|videos\.librescrum\.org|)RE"
        R"RE(videos\.mastodont\.cat|videos\.metus\.ca|videos\.miolo\.org|)RE"
        R"RE(videos\.offroad\.town|videos\.openmandriva\.org|videos\.parleur\.net|)RE"
        R"RE(videos\.pcorp\.us|videos\.pop\.eu\.com|videos\.rampin\.org|)RE"
        R"RE(videos\.rauten\.co\.za|videos\.ritimo\.org|videos\.sarcasmstardust\.com|)RE"
        R"RE(videos\.scanlines\.xyz|videos\.shmalls\.pw|videos\.stadtfabrikanten\.org|)RE"
        R"RE(videos\.supertuxkart\.net|videos\.testimonia\.org|videos\.thinkerview\.com|)RE"
        R"RE(videos\.torrenezzi10\.xyz|videos\.trom\.tf|videos\.utsukta\.org|)RE"
        R"RE(videos\.viorsan\.com|videos\.wherelinux\.xyz|videos\.wikilibriste\.fr|)RE"
        R"RE(videos\.yesil\.club|videos\.yeswiki\.net|videotube\.duckdns\.org|)RE"
        R"RE(vids\.capypara\.de|vids\.roshless\.me|vids\.stary\.pc\.pl|)RE"
        R"RE(vids\.tekdmn\.me|vidz\.julien\.ovh|views\.southfox\.me|)RE"
        R"RE(virtual-girls-are\.definitely-for\.me|viste\.pt|vnchich\.com|)RE"
        R"RE(vnop\.org|vod\.newellijay\.tv|voluntarytube\.com|)RE"
        R"RE(vtr\.chikichiki\.tube|vulgarisation-informatique\.fr|watch\.easya\.solutions|)RE"
        R"RE(watch\.goodluckgabe\.life|watch\.ignorance\.eu|watch\.jimmydore\.com|)RE"
        R"RE(watch\.libertaria\.space|watch\.nuked\.social|watch\.ocaml\.org|)RE"
        R"RE(watch\.thelema\.social|watch\.tubelab\.video|web-fellow\.de|)RE"
        R"RE(webtv\.vandoeuvre\.net|wetubevid\.online|wikileaks\.video|)RE"
        R"RE(wiwi\.video|wow\.such\.disappointment\.fail|www\.jvideos\.net|)RE"
        R"RE(www\.kotikoff\.net|www\.makertube\.net|www\.mypeer\.tube|)RE"
        R"RE(www\.nadajemy\.com|www\.neptube\.io|www\.rocaguinarda\.tv|)RE"
        R"RE(www\.vnshow\.net|xxivproduction\.video|yt\.orokoro\.ru|)RE"
        R"RE(ytube\.retronerd\.at|zumvideo\.de|peertube\.rainbowswingers\.net|)RE"
        R"RE(tube\.stanisic\.nl|peer\.suiri\.us|medias\.libox\.fr|)RE"
        R"RE(videomensoif\.ynh\.fr|peertube\.travelpandas\.eu|peertube\.rachetjay\.fr|)RE"
        R"RE(peertube\.montecsys\.fr|tube\.eskuero\.me|peer\.tube|)RE"
        R"RE(peertube\.umeahackerspace\.se|tube\.nx-pod\.de|video\.monsieurbidouille\.fr|)RE"
        R"RE(tube\.openalgeria\.org|vid\.lelux\.fi|video\.anormallostpod\.ovh|)RE"
        R"RE(tube\.crapaud-fou\.org|peertube\.stemy\.me|lostpod\.space|)RE"
        R"RE(exode\.me|peertube\.snargol\.com|vis\.ion\.ovh|)RE"
        R"RE(videosdulib\.re|v\.mbius\.io|videos\.judrey\.eu|)RE"
        R"RE(peertube\.osureplayviewer\.xyz|peertube\.mathieufamily\.ovh|www\.videos-libr\.es|)RE"
        R"RE(fightforinfo\.com|peertube\.fediverse\.ru|peertube\.oiseauroch\.fr|)RE"
        R"RE(video\.nesven\.eu|v\.bearvideo\.win|video\.qoto\.org|)RE"
        R"RE(justporn\.cc|video\.vny\.fr|peervideo\.club|)RE"
        R"RE(tube\.taker\.fr|peertube\.chantierlibre\.org|tube\.ipfixe\.info|)RE"
        R"RE(tube\.kicou\.info|tube\.dodsorf\.as|videobit\.cc|)RE"
        R"RE(video\.yukari\.moe|videos\.elbinario\.net|hkvideo\.live|)RE"
        R"RE(pt\.tux\.tf|www\.hkvideo\.live|FIGHTFORINFO\.com|)RE"
        R"RE(pt\.765racing\.com|peertube\.gnumeria\.eu\.org|nordenmedia\.com|)RE"
        R"RE(peertube\.co\.uk|tube\.darfweb\.eu|tube\.kalah-france\.org|)RE"
        R"RE(0ch\.in|vod\.mochi\.academy|film\.node9\.org|)RE"
        R"RE(peertube\.hatthieves\.es|video\.fitchfamily\.org|peertube\.ddns\.net|)RE"
        R"RE(video\.ifuncle\.kr|video\.fdlibre\.eu|tube\.22decembre\.eu|)RE"
        R"RE(peertube\.harmoniescreatives\.com|tube\.fabrigli\.fr|video\.thedwyers\.co|)RE"
        R"RE(video\.bruitbruit\.com|peertube\.foxfam\.club|peer\.philoxweb\.be|)RE"
        R"RE(videos\.bugs\.social|peertube\.malbert\.xyz|peertube\.bilange\.ca|)RE"
        R"RE(libretube\.net|diytelevision\.com|peertube\.fedilab\.app|)RE"
        R"RE(libre\.video|video\.mstddntfdn\.online|us\.tv|)RE"
        R"RE(peertube\.sl-network\.fr|peertube\.dynlinux\.io|peertube\.david\.durieux\.family|)RE"
        R"RE(peertube\.linuxrocks\.online|peerwatch\.xyz|v\.kretschmann\.social|)RE"
        R"RE(tube\.otter\.sh|yt\.is\.nota\.live|tube\.dragonpsi\.xyz|)RE"
        R"RE(peertube\.boneheadmedia\.com|videos\.funkwhale\.audio|watch\.44con\.com|)RE"
        R"RE(peertube\.gcaillaut\.fr|peertube\.icu|pony\.tube|)RE"
        R"RE(spacepub\.space|tube\.stbr\.io|v\.mom-gay\.faith|)RE"
        R"RE(tube\.port0\.xyz|peertube\.simounet\.net|play\.jergefelt\.se|)RE"
        R"RE(peertube\.zeteo\.me|tube\.danq\.me|peertube\.kerenon\.com|)RE"
        R"RE(tube\.fab-l3\.org|tube\.calculate\.social|peertube\.mckillop\.org|)RE"
        R"RE(tube\.netzspielplatz\.de|vod\.ksite\.de|peertube\.laas\.fr|)RE"
        R"RE(tube\.govital\.net|peertube\.stephenson\.cc|bistule\.nohost\.me|)RE"
        R"RE(peertube\.kajalinifi\.de|video\.ploud\.jp|video\.omniatv\.com|)RE"
        R"RE(peertube\.ffs2play\.fr|peertube\.leboulaire\.ovh|peertube\.tronic-studio\.com|)RE"
        R"RE(peertube\.public\.cat|peertube\.metalbanana\.net|video\.1000i100\.fr|)RE"
        R"RE(peertube\.alter-nativ-voll\.de|tube\.pasa\.tf|tube\.worldofhauru\.xyz|)RE"
        R"RE(pt\.kamp\.site|peertube\.teleassist\.fr|videos\.mleduc\.xyz|)RE"
        R"RE(conf\.tube|media\.privacyinternational\.org|pt\.forty-two\.nl|)RE"
        R"RE(video\.halle-leaks\.de|video\.grosskopfgames\.de|peertube\.schaeferit\.de|)RE"
        R"RE(peertube\.jackbot\.fr|tube\.extinctionrebellion\.fr|peertube\.f-si\.org|)RE"
        R"RE(video\.subak\.ovh|videos\.koweb\.fr|peertube\.zergy\.net|)RE"
        R"RE(peertube\.roflcopter\.fr|peertube\.floss-marketing-school\.com|vloggers\.social|)RE"
        R"RE(peertube\.iriseden\.eu|videos\.ubuntu-paris\.org|peertube\.mastodon\.host|)RE"
        R"RE(armstube\.com|peertube\.s2s\.video|peertube\.lol|)RE"
        R"RE(tube\.open-plug\.eu|open\.tube|peertube\.ch|)RE"
        R"RE(peertube\.normandie-libre\.fr|peertube\.slat\.org|video\.lacaveatonton\.ovh|)RE"
        R"RE(peertube\.uno|peertube\.servebeer\.com|peertube\.fedi\.quebec|)RE"
        R"RE(tube\.h3z\.jp|tube\.plus200\.com|peertube\.eric\.ovh|)RE"
        R"RE(tube\.metadocs\.cc|tube\.unmondemeilleur\.eu|gouttedeau\.space|)RE"
        R"RE(video\.antirep\.net|nrop\.cant\.at|tube\.ksl-bmx\.de|)RE"
        R"RE(tube\.plaf\.fr|tube\.tchncs\.de|video\.devinberg\.com|)RE"
        R"RE(hitchtube\.fr|peertube\.kosebamse\.com|yunopeertube\.myddns\.me|)RE"
        R"RE(peertube\.varney\.fr|peertube\.anon-kenkai\.com|tube\.maiti\.info|)RE"
        R"RE(tubee\.fr|videos\.dinofly\.com|toobnix\.org|)RE"
        R"RE(videotape\.me|voca\.tube|video\.heromuster\.com|)RE"
        R"RE(video\.lemediatv\.fr|video\.up\.edu\.ph|balafon\.video|)RE"
        R"RE(video\.ivel\.fr|thickrips\.cloud|pt\.laurentkruger\.fr|)RE"
        R"RE(video\.monarch-pass\.net|peertube\.artica\.center|video\.alternanet\.fr|)RE"
        R"RE(indymotion\.fr|fanvid\.stopthatimp\.net|video\.farci\.org|)RE"
        R"RE(v\.lesterpig\.com|video\.okaris\.de|tube\.pawelko\.net|)RE"
        R"RE(peertube\.mablr\.org|tube\.fede\.re|pytu\.be|)RE"
        R"RE(evertron\.tv|devtube\.dev-wiki\.de|raptube\.antipub\.org|)RE"
        R"RE(video\.selea\.se|peertube\.mygaia\.org|video\.oh14\.de|)RE"
        R"RE(peertube\.livingutopia\.org|peertube\.the-penguin\.de|tube\.thechangebook\.org|)RE"
        R"RE(tube\.anjara\.eu|pt\.pube\.tk|video\.samedi\.pm|)RE"
        R"RE(mplayer\.demouliere\.eu|widemus\.de|peertube\.me|)RE"
        R"RE(peertube\.zapashcanon\.fr|video\.latavernedejohnjohn\.fr|peertube\.pcservice46\.fr|)RE"
        R"RE(peertube\.mazzonetto\.eu|video\.irem\.univ-paris-diderot\.fr|video\.livecchi\.cloud|)RE"
        R"RE(alttube\.fr|video\.coop\.tools|video\.cabane-libre\.org|)RE"
        R"RE(peertube\.openstreetmap\.fr|videos\.alolise\.org|irrsinn\.video|)RE"
        R"RE(video\.antopie\.org|scitech\.video|tube2\.nemsia\.org|)RE"
        R"RE(video\.amic37\.fr|peertube\.freeforge\.eu|video\.arbitrarion\.com|)RE"
        R"RE(video\.datsemultimedia\.com|stoptrackingus\.tv|peertube\.ricostrongxxx\.com|)RE"
        R"RE(docker\.videos\.lecygnenoir\.info|peertube\.togart\.de|tube\.postblue\.info|)RE"
        R"RE(videos\.domainepublic\.net|peertube\.cyber-tribal\.com|video\.gresille\.org|)RE"
        R"RE(peertube\.dsmouse\.net|cinema\.yunohost\.support|tube\.theocevaer\.fr|)RE"
        R"RE(repro\.video|tube\.4aem\.com|quaziinc\.com|)RE"
        R"RE(peertube\.metawurst\.space|videos\.wakapo\.com|video\.ploud\.fr|)RE"
        R"RE(video\.freeradical\.zone|tube\.valinor\.fr|refuznik\.video|)RE"
        R"RE(pt\.kircheneuenburg\.de|peertube\.asrun\.eu|peertube\.lagob\.fr|)RE"
        R"RE(videos\.side-ways\.net|91video\.online|video\.valme\.io|)RE"
        R"RE(video\.taboulisme\.com|videos-libr\.es|tv\.mooh\.fr|)RE"
        R"RE(nuage\.acostey\.fr|video\.monsieur-a\.fr|peertube\.librelois\.fr|)RE"
        R"RE(videos\.pair2jeux\.tube|videos\.pueseso\.club|peer\.mathdacloud\.ovh|)RE"
        R"RE(media\.assassinate-you\.net|vidcommons\.org|ptube\.rousset\.nom\.fr|)RE"
        R"RE(tube\.cyano\.at|videos\.squat\.net|video\.iphodase\.fr|)RE"
        R"RE(peertube\.makotoworkshop\.org|peertube\.serveur\.slv-valbonne\.fr|vault\.mle\.party|)RE"
        R"RE(hostyour\.tv|videos\.hack2g2\.fr|libre\.tube|)RE"
        R"RE(pire\.artisanlogiciel\.net|videos\.numerique-en-commun\.fr|video\.netsyms\.com|)RE"
        R"RE(video\.die-partei\.social|video\.writeas\.org|peertube\.swarm\.solvingmaz\.es|)RE"
        R"RE(tube\.pericoloso\.ovh|watching\.cypherpunk\.observer|videos\.adhocmusic\.com|)RE"
        R"RE(tube\.rfc1149\.net|peertube\.librelabucm\.org|videos\.numericoop\.fr|)RE"
        R"RE(peertube\.koehn\.com|peertube\.anarchmusicall\.net|tube\.kampftoast\.de|)RE"
        R"RE(vid\.y-y\.li|peertube\.xtenz\.xyz|diode\.zone|)RE"
        R"RE(tube\.egf\.mn|peertube\.nomagic\.uk|visionon\.tv|)RE"
        R"RE(videos\.koumoul\.com|video\.rastapuls\.com|video\.mantlepro\.com|)RE"
        R"RE(video\.deadsuperhero\.com|peertube\.musicstudio\.pro|peertube\.we-keys\.fr|)RE"
        R"RE(artitube\.artifaille\.fr|peertube\.ethernia\.net|tube\.midov\.pl|)RE"
        R"RE(peertube\.fr|watch\.snoot\.tube|peertube\.donnadieu\.fr|)RE"
        R"RE(argos\.aquilenet\.fr|tube\.nemsia\.org|tube\.bruniau\.net|)RE"
        R"RE(videos\.darckoune\.moe|tube\.traydent\.info|dev\.videos\.lecygnenoir\.info|)RE"
        R"RE(peertube\.nayya\.org|peertube\.live|peertube\.mofgao\.space|)RE"
        R"RE(video\.lequerrec\.eu|peertube\.amicale\.net|aperi\.tube|)RE"
        R"RE(tube\.ac-lyon\.fr|video\.lw1\.at|www\.yiny\.org|)RE"
        R"RE(videos\.pofilo\.fr|tube\.lou\.lt|choob\.h\.etbus\.ch|)RE"
        R"RE(tube\.hoga\.fr|peertube\.heberge\.fr|video\.obermui\.de|)RE"
        R"RE(videos\.cloudfrancois\.fr|betamax\.video|video\.typica\.us|)RE"
        R"RE(tube\.piweb\.be|video\.blender\.org|peertube\.cat|)RE"
        R"RE(tube\.kdy\.ch|pe\.ertu\.be|peertube\.social|)RE"
        R"RE(videos\.lescommuns\.org|tv\.datamol\.org|videonaute\.fr|)RE"
        R"RE(dialup\.express|peertube\.nogafa\.org|megatube\.lilomoino\.fr|)RE"
        R"RE(peertube\.tamanoir\.foucry\.net|peertube\.devosi\.org|peertube\.1312\.media|)RE"
        R"RE(tube\.bootlicker\.party|skeptikon\.fr|video\.blueline\.mg|)RE"
        R"RE(tube\.homecomputing\.fr|tube\.ouahpiti\.info|video\.tedomum\.net|)RE"
        R"RE(video\.g3l\.org|fontube\.fr|peertube\.gaialabs\.ch|)RE"
        R"RE(tube\.kher\.nl|peertube\.qtg\.fr|video\.migennes\.net|)RE"
        R"RE(tube\.p2p\.legal|troll\.tv|videos\.iut-orsay\.fr|)RE"
        R"RE(peertube\.solidev\.net|videos\.cemea\.org|video\.passageenseine\.fr|)RE"
        R"RE(videos\.festivalparminous\.org|peertube\.touhoppai\.moe|sikke\.fi|)RE"
        R"RE(peer\.hostux\.social|share\.tube|peertube\.walkingmountains\.fr|)RE"
        R"RE(videos\.benpro\.fr|peertube\.parleur\.net|peertube\.heraut\.eu|)RE"
        R"RE(tube\.aquilenet\.fr|peertube\.gegeweb\.eu|framatube\.org|)RE"
        R"RE(thinkerview\.video|tube\.conferences-gesticulees\.net|peertube\.datagueule\.tv|)RE"
        R"RE(video\.lqdn\.fr|tube\.mochi\.academy|media\.zat\.im|)RE"
        R"RE(video\.colibris-outilslibres\.org|tube\.svnet\.fr|peertube\.video|)RE"
        R"RE(peertube2\.cpy\.re|peertube3\.cpy\.re|videos\.tcit\.fr|)RE"
        R"RE(peertube\.cpy\.re|canard\.tube)RE"
        ")";
    return re;
}
const char* kCPeerTubeUuidRe =
    R"RE([\da-zA-Z]{22}|[\da-fA-F]{8}-[\da-fA-F]{4}-[\da-fA-F]{4}-[\da-fA-F]{4}-[\da-fA-F]{12})RE";

// Python: PeerTubeIE._get_headers. filter_dict drops only None,
// so an empty-string videopassword header is kept, as upstream.
std::map<std::string, std::string> c_peertube_headers(
    ExtractContext& ctx) {
    std::map<std::string, std::string> headers;
    const Value* pw = ctx.params.find("videopassword");
    if (pw && !pw->is_null())
        headers["x-peertube-video-password"] = c_py_str(pw);
    return headers;
}

// Python: PeerTubeIE._call_api.
std::optional<Value> c_peertube_call_api(
    ExtractContext& ctx, const std::string& host,
    const std::string& video_id, const std::string& path,
    bool fatal = true) {
    return ctx.json("https://" + host + "/api/v1/videos/" +
                        video_id + "/" + path,
                    video_id, fatal, std::nullopt, {},
                    c_peertube_headers(ctx));
}

// Python: PeerTubeIE._get_subtitles. nullopt is upstream's
// None return (captions payload unusable).
std::optional<Value> c_peertube_get_subtitles(
    ExtractContext& ctx, const std::string& host,
    const std::string& video_id) {
    auto captions = c_peertube_call_api(ctx, host, video_id,
                                        "captions", false);
    if (!captions || !captions->is_object()) return std::nullopt;
    const Value* data = c_get(*captions, "data");
    if (!data || !data->is_array()) return std::nullopt;
    Value subtitles = Value::object({});
    for (const Value& e : data->as_array()) {
        if (!e.is_object()) continue;  // upstream: e.get crash
        auto language_id =
            c_path(e, {"language", "id"});
        std::string lang =
            (language_id && language_id->is_string() &&
             !language_id->as_string().empty())
                ? language_id->as_string()
                : "en";
        const Value* caption_path = c_get(e, "captionPath");
        if (!caption_path || !caption_path->is_string()) continue;
        auto caption_url =
            urljoin("https://" + host, caption_path->as_string());
        if (!caption_url) continue;
        Value* arr = subtitles.find(lang);
        if (!arr) {
            subtitles.set(lang, Value::array({}));
            arr = subtitles.find(lang);
        }
        arr->as_array().push_back(
            Value::object({{"url", Value(*caption_url)}}));
    }
    return subtitles;
}

class PeerTubeIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "PeerTube"; }
    std::string valid_url() const override {
        return "(?:peertube:(?P<host>[^:]+):|https?://(?P<host_2>" +
               c_peertube_instances_re() +
               ")/(?:videos/(?:watch|embed)|api/v\\d/videos|w)/)"
               "(?P<id>" +
               kCPeerTubeUuidRe + ")";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string host = groups.count("host") && !groups["host"].empty()
                               ? groups["host"]
                               : groups["host_2"];
        std::string video_id = groups["id"];

        auto video_opt =
            c_peertube_call_api(ctx, host, video_id, "");
        if (!video_opt || !video_opt->is_object())
            throw ExtractorError("Unable to extract video JSON",
                                 false, "", video_id);
        const Value& video = *video_opt;
        const Value& title = c_require(video, "name", video_id);

        std::vector<Value> formats;
        bool is_live = false;
        // files = video.get('files') or []; playlist files are
        // appended to it upstream (mutating the payload list).
        std::vector<const Value*> files;
        if (const Value* f = c_get(video, "files");
            f && f->is_array())
            for (const Value& e : f->as_array()) files.push_back(&e);
        if (const Value* playlists =
                c_get(video, "streamingPlaylists");
            playlists && playlists->is_array()) {
            for (const Value& playlist : playlists->as_array()) {
                if (!playlist.is_object()) continue;
                const Value* playlist_url_v =
                    c_get(playlist, "playlistUrl");
                auto playlist_url =
                    (playlist_url_v && playlist_url_v->is_string())
                        ? url_or_none(playlist_url_v->as_string())
                        : std::nullopt;
                if (playlist_url) {
                    is_live = true;
                    M3u8Opts opts;
                    opts.fatal = false;
                    opts.live = true;
                    // headers=_get_headers(): the free function
                    // is used because ExtractContext::m3u8_
                    // formats takes no headers.
                    auto fmts = extract_m3u8_formats(
                        ctx.fetch, *playlist_url, video_id, opts,
                        std::nullopt, std::nullopt,
                        c_peertube_headers(ctx), {}, ctx.warn);
                    for (Value& f : fmts)
                        formats.push_back(std::move(f));
                }
                const Value* playlist_files =
                    c_get(playlist, "files");
                if (playlist_files && playlist_files->is_array() &&
                    playlist_files->truthy())
                    for (const Value& e : playlist_files->as_array())
                        files.push_back(&e);
            }
        }
        for (const Value* file_p : files) {
            const Value& file_ = *file_p;
            if (!file_.is_object()) continue;
            const Value* file_url_v = c_get(file_, "fileUrl");
            auto file_url =
                (file_url_v && file_url_v->is_string())
                    ? url_or_none(file_url_v->as_string())
                    : std::nullopt;
            if (!file_url) continue;
            const Value* label =
                c_path(file_, {"resolution", "label"});
            std::optional<std::string> format_id;
            if (label && label->is_string())
                format_id = label->as_string();
            Value fmt = Value::object({});
            // parse_resolution(format_id): {} for None/labels
            // without a resolution, as upstream.
            if (format_id)
                for (const auto& [k, v] :
                     parse_resolution(*format_id))
                    fmt.set(k, Value(v));
            fmt.set("url", Value(*file_url));
            c_set_str(fmt, "format_id", format_id);
            c_set_ll(fmt, "filesize", c_int_field(file_, "size"));
            if (format_id && *format_id == "0p") {
                fmt.set("vcodec", Value("none"));
            } else {
                c_set_ll(fmt, "fps", c_int_field(file_, "fps"));
            }
            is_live = false;
            formats.push_back(std::move(fmt));
        }

        std::optional<std::string> description =
            c_str_field(video, "description");
        // A non-string description is copied verbatim upstream
        // (len() on it would crash first if truthy and sized;
        // keep the value, skip the refetch).
        const Value* description_v = c_get(video, "description");
        if (description && description->size() >= 250) {
            auto full = c_peertube_call_api(
                ctx, host, video_id, "description", false);
            if (full && full->is_object()) {
                if (auto d = c_str_field(*full, "description");
                    d && !d->empty())
                    description = d;
            }
        }

        // extract_subtitles: {} unless subtitles were requested.
        std::optional<Value> subtitles = Value::object({});
        if (c_param_truthy(ctx, "writesubtitles") ||
            c_param_truthy(ctx, "listsubtitles"))
            subtitles =
                c_peertube_get_subtitles(ctx, host, video_id);

        auto data_str = [&](const char* section,
                            const char* field)
            -> std::optional<std::string> {
            const Value* v = c_path(video, {section, field});
            if (v && v->is_string()) return v->as_string();
            return std::nullopt;
        };
        auto data_id = [&](const char* section)
            -> std::optional<std::string> {
            const Value* v = c_path(video, {section, "id"});
            if (!v || !v->is_number()) return std::nullopt;
            return str_or_none(Value(
                static_cast<long long>(v->as_number())));
        };
        auto category = data_str("category", "label");
        std::string webpage_url =
            "https://" + host + "/videos/watch/" + video_id;

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("title", title.deep_copy());
        if (description)
            out.set("description", Value(*description));
        else
            c_set_value(out, "description", description_v);
        if (const Value* thumb = c_get(video, "thumbnailPath");
            thumb && thumb->is_string())
            c_set_str(out, "thumbnail",
                      urljoin(webpage_url, thumb->as_string()));
        c_set_ll(out, "timestamp",
                 c_unified_ts(c_get(video, "publishedAt")));
        c_set_str(out, "uploader", data_str("account", "displayName"));
        c_set_str(out, "uploader_id", data_id("account"));
        if (auto u = data_str("account", "url"))
            c_set_str(out, "uploader_url", url_or_none(*u));
        c_set_str(out, "channel", data_str("channel", "displayName"));
        c_set_str(out, "channel_id", data_id("channel"));
        if (auto u = data_str("channel", "url"))
            c_set_str(out, "channel_url", url_or_none(*u));
        c_set_str(out, "language", data_str("language", "id"));
        c_set_str(out, "license", data_str("licence", "label"));
        c_set_ll(out, "duration", c_int_field(video, "duration"));
        c_set_ll(out, "view_count", c_int_field(video, "views"));
        c_set_ll(out, "like_count", c_int_field(video, "likes"));
        c_set_ll(out, "dislike_count",
                 c_int_field(video, "dislikes"));
        // age_limit: always None upstream (`nsfw is bool` bug,
        // see header), so never set here.
        if (const Value* tags = c_get(video, "tags");
            tags && tags->is_array())
            out.set("tags", tags->deep_copy());
        if (category && !category->empty())
            out.set("categories",
                    Value::array({Value(*category)}));
        out.set("formats", c_formats_value(std::move(formats)));
        if (subtitles) out.set("subtitles", std::move(*subtitles));
        out.set("is_live", Value(is_live));
        out.set("webpage_url", Value(webpage_url));
        Value http_headers = Value::object({});
        for (const auto& [k, v] : c_peertube_headers(ctx))
            http_headers.set(k, Value(v));
        out.set("http_headers", std::move(http_headers));
        return out;
    }
};

class PeerTubePlaylistIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "PeerTubePlaylist";
    }
    std::string valid_url() const override {
        // _TYPES keys in upstream dict order: a, c, w/p.
        return "https?://(?P<host>" + c_peertube_instances_re() +
               ")/(?P<type>a|c|w/p)/(?P<id>[^/]+)";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string host = groups["host"];
        std::string playlist_id = groups["id"];
        // _TYPES: a -> accounts, c -> video-channels,
        // w/p -> video-playlists.
        std::string playlist_type =
            groups["type"] == "a"
                ? "accounts"
                : groups["type"] == "c" ? "video-channels"
                                        : "video-playlists";
        return extract_playlist(ctx, host, playlist_type,
                                playlist_id);
    }

private:
    static constexpr int kPageSize = 30;  // _PAGE_SIZE

    // Python: call_api.
    static std::optional<Value> call_api(
        ExtractContext& ctx, const std::string& host,
        const std::string& name, const std::string& path,
        const std::string& base, bool fatal = true) {
        return ctx.json("https://" + host + "/api/v1/" + base +
                            "/" + name + path,
                        name, fatal);
    }

    // Python: _extract_playlist (entries eager, see header).
    static Value extract_playlist(ExtractContext& ctx,
                                  const std::string& host,
                                  const std::string& playlist_type,
                                  const std::string& playlist_id) {
        auto info_opt = call_api(ctx, host, playlist_id, "",
                                 playlist_type, false);
        if (!info_opt || !info_opt->is_object())
            throw ExtractorError(
                "Unable to extract playlist information", false,
                "", playlist_id);
        const Value& info = *info_opt;

        Value extra = Value::object({});
        c_set_ll(extra, "timestamp",
                 c_unified_ts(c_get(info, "createdAt")));
        // channel = ownerAccount.name or displayName.
        const Value* channel_v =
            c_path(info, {"ownerAccount", "name"});
        if (!channel_v || !channel_v->truthy())
            channel_v = c_get(info, "displayName");
        c_set_value(extra, "channel", channel_v);
        // channel_id = str_or_none(ownerAccount.id or id).
        const Value* channel_id_v =
            c_path(info, {"ownerAccount", "id"});
        if (!channel_id_v || !channel_id_v->truthy())
            channel_id_v = c_get(info, "id");
        if (channel_id_v && !channel_id_v->is_null())
            c_set_str(extra, "channel_id",
                      str_or_none(*channel_id_v));
        // thumbnail = format_field(info, 'thumbnailPath',
        // 'https://<host>%s'): '' when absent, as upstream.
        extra.set("thumbnail",
                  Value(format_field(
                      info, Value("thumbnailPath"),
                      "https://" + host + "%s")));

        Value entries = Value::array({});
        for (int page = 0;; ++page) {
            if (page >= 1000)
                throw ExtractorError(
                    "PeerTube playlist pagination exceeded 1000 "
                    "pages",
                    false, "", playlist_id);
            // fetch_page: page is 0-based here, 1-based in the
            // upstream note; start = PAGE_SIZE * page.
            std::string path =
                "/videos?sort=-createdAt&start=" +
                std::to_string(kPageSize * page) +
                "&count=" + std::to_string(kPageSize) +
                "&nsfw=both";
            auto page_opt = call_api(ctx, host, playlist_id, path,
                                     playlist_type);
            if (!page_opt || !page_opt->is_object())
                throw ExtractorError(
                    "Unable to extract playlist page", false, "",
                    playlist_id);
            const Value* data = c_get(*page_opt, "data");
            std::vector<const Value*> videos;
            if (data && data->is_array())
                for (const Value& v : data->as_array())
                    videos.push_back(&v);
            // data missing/non-list: upstream .get('data', [])
            // then iterates it (a dict would iterate keys and
            // crash on .get); here it ends pagination.
            for (const Value* video_p : videos) {
                const Value& video = *video_p;
                if (!video.is_object()) continue;
                const Value* short_uuid =
                    c_get(video, "shortUUID");
                if (!short_uuid || !short_uuid->truthy())
                    short_uuid =
                        c_path(video, {"video", "shortUUID"});
                const Value* video_title = c_get(video, "name");
                if (!video_title || !video_title->truthy())
                    video_title = c_path(video, {"video", "name"});
                entries.as_array().push_back(url_result(
                    "https://" + host + "/w/" +
                        c_py_str(short_uuid),
                    std::string("PeerTube"),
                    (short_uuid && short_uuid->is_string())
                        ? std::optional<std::string>(
                              short_uuid->as_string())
                        : std::nullopt,
                    (video_title && video_title->is_string())
                        ? std::optional<std::string>(
                              video_title->as_string())
                        : std::nullopt));
            }
            if (static_cast<int>(videos.size()) < kPageSize) break;
        }
        return playlist_result(
            entries, playlist_id,
            c_str_field(info, "displayName"),
            c_str_field(info, "description"), false,
            std::move(extra));
    }
};

// ===== pinterest =====
// Deviations from Python (also noted inline):
//  - PinterestCollectionIE.suitable() yields to PinterestIE
//    upstream; emulated by registering Pinterest first (see
//    the file header). Do not reorder.
//  - BoardFeed pagination is eager with a 1000-page safety cap
//    (ExtractorError past that; upstream loops while a bookmark
//    is returned, uncapped, so a repeating bookmark would loop
//    forever upstream).
//  - The api query 'data' JSON is compact (Value::dump) where
//    Python json.dumps emits spaces; semantically identical.
//  - Null keys dropped: title/description/timestamp/uploader/
//    uploader_id/repost_count/comment_count/categories/tags/
//    duration and thumbnail/format width/height/duration when
//    None upstream. Always present: thumbnails, and for
//    non-embed pins id/formats/webpage_url/extractor_key/
//    extractor; embed pins return url_transparent with only
//    url + the info fields, as upstream (title dropped when
//    empty, matching upstream's explicit None).
//  - Python crashes become ExtractorError/skip: api payload
//    without resource_response/data, pin/board payload not a
//    dict or without 'id', board_feed payload not a dict; a
//    non-string domain is treated as '' for the embed check
//    (upstream domain.lower() AttributeError), non-dict
//    thumbnail/format/board items are skipped as upstream.
//    Playlist title/board_id are stringified/dropped when
//    non-string (playlist_result takes strings).

// Python: PinterestBaseIE._VALID_URL_BASE, flattened from (?x).
const char* kCPinterestBaseRe =
    R"RE(https?://(?:[^/]+\.)?pinterest\.(?:com|fr|de|ch|jp|cl|ca|it|co\.uk|nz|ru|com\.au|at|pt|co\.kr|es|com\.mx|dk|ph|th|com\.uy|co|nl|info|kr|ie|vn|com\.vn|ec|mx|in|pe|co\.at|hu|co\.in|co\.nz|id|com\.ec|com\.py|tw|be|uk|com\.bo|com\.pe))RE";

struct PinterestBase {
    // Python: _call_api. Returns resource_response.
    static Value call_api(ExtractContext& ctx,
                          const std::string& resource,
                          const std::string& video_id,
                          const Value& options) {
        Value data = Value::object(
            {{"options", options.deep_copy()}});
        auto response = ctx.json(
            "https://www.pinterest.com/resource/" + resource +
                "Resource/get/",
            video_id, true, std::nullopt,
            {{"data", data.dump()}},
            {{"X-Pinterest-PWS-Handler", "www/[username].js"}});
        if (!response || !response->is_object())
            throw ExtractorError(
                "Unable to extract resource_response", false, "",
                video_id);
        return c_require(*response, "resource_response", video_id)
            .deep_copy();
    }

    // Python: _extract_video.
    static Value extract_video(ExtractContext& ctx,
                               const Value& data,
                               bool extract_formats = true) {
        if (!data.is_object())
            throw ExtractorError("Unable to extract pin data");
        std::string no_id;
        const Value& video_id_v = c_require(data, "id", no_id);
        std::string video_id = c_py_str(&video_id_v);

        Value thumbnails = Value::array({});
        if (const Value* images = c_get(data, "images");
            images && images->is_object()) {
            for (const auto& [k, thumbnail] : images->as_object()) {
                (void)k;
                if (!thumbnail.is_object()) continue;
                const Value* url_v = c_get(thumbnail, "url");
                auto thumbnail_url =
                    (url_v && url_v->is_string())
                        ? url_or_none(url_v->as_string())
                        : std::nullopt;
                if (!thumbnail_url) continue;
                Value thumb = Value::object({});
                thumb.set("url", Value(*thumbnail_url));
                c_set_ll(thumb, "width",
                         c_int_field(thumbnail, "width"));
                c_set_ll(thumb, "height",
                         c_int_field(thumbnail, "height"));
                thumbnails.as_array().push_back(std::move(thumb));
            }
        }

        Value info = Value::object({});
        // title = strip_or_none(traverse_obj(data, 'title',
        // 'grid_title', default='')).
        if (const Value* t =
                c_first_nonnull(data, {"title", "grid_title"}))
            c_set_str(info, "title", strip_or_none(*t));
        c_set_value(info, "description",
                    c_first_nonnull(
                        data, {"seo_description", "description"}));
        c_set_ll(info, "timestamp",
                 c_unified_ts(c_get(data, "created_at")));
        info.set("thumbnails", std::move(thumbnails));
        c_set_value(info, "uploader",
                    c_path(data, {"closeup_attribution",
                                  "full_name"}));
        if (const Value* uid =
                c_path(data, {"closeup_attribution", "id"});
            uid && !uid->is_null())
            c_set_str(info, "uploader_id", str_or_none(*uid));
        c_set_ll(info, "repost_count",
                 c_int_field(data, "repin_count"));
        c_set_ll(info, "comment_count",
                 c_int_field(data, "comment_count"));
        if (const Value* cats =
                c_path(data, {"pin_join", "visual_annotation"});
            cats && cats->is_array())
            info.set("categories", cats->deep_copy());
        if (const Value* tags = c_get(data, "hashtags");
            tags && tags->is_array())
            info.set("tags", tags->deep_copy());

        std::vector<Value> formats;
        std::optional<double> duration;
        std::string domain =
            c_str_field(data, "domain").value_or("");
        const Value* embed_src = c_path(data, {"embed", "src"});
        if (c_lower(domain) != "uploaded by user" && embed_src &&
            embed_src->truthy()) {
            // url_transparent; an empty title becomes None
            // upstream, i.e. dropped here.
            if (const Value* t = c_get(info, "title");
                !t || !t->truthy())
                info.erase("title");
            Value out = Value::object({});
            out.set("_type", Value("url_transparent"));
            out.set("url", embed_src->deep_copy());
            for (const auto& [k, v] : info.as_object())
                out.set(k, v.deep_copy());
            return out;
        }
        if (extract_formats) {
            // video_list = traverse_obj(data,
            //   ('videos', 'video_list'),
            //   ('story_pin_data', 'pages', ..., 'blocks', ...,
            //    'video', 'video_list'),
            //   expected_type=dict, get_all=False, default={})
            // traverse_obj discards unhelpful values ({}, None),
            // so an empty video_list falls through to the next
            // path/candidate, as upstream.
            const Value* video_list =
                c_path(data, {"videos", "video_list"});
            if (!video_list || !video_list->is_object() ||
                !video_list->truthy()) {
                video_list = nullptr;
                for (const Value* page : c_items(c_path(
                         data, {"story_pin_data", "pages"}))) {
                    for (const Value* block :
                         c_items(c_get(*page, "blocks"))) {
                        const Value* candidate = c_path(
                            *block, {"video", "video_list"});
                        if (candidate && candidate->is_object() &&
                            candidate->truthy()) {
                            video_list = candidate;
                            break;
                        }
                    }
                    if (video_list) break;
                }
            }
            std::set<std::string> urls;
            if (video_list) {
                for (const auto& [format_id, format_dict] :
                     video_list->as_object()) {
                    if (!format_dict.is_object()) continue;
                    const Value* url_v =
                        c_get(format_dict, "url");
                    auto format_url =
                        (url_v && url_v->is_string())
                            ? url_or_none(url_v->as_string())
                            : std::nullopt;
                    if (!format_url ||
                        urls.count(*format_url))
                        continue;
                    urls.insert(*format_url);
                    // Overwritten per format; the last one wins,
                    // as upstream (also in the m3u8 branch).
                    const Value* dur =
                        c_get(format_dict, "duration");
                    duration = dur ? float_or_none(*dur, 1000)
                                   : std::nullopt;
                    auto ext = determine_ext(*format_url);
                    if (c_lower(format_id).find("hls") !=
                            std::string::npos ||
                        (ext && *ext == "m3u8")) {
                        M3u8Opts opts;
                        opts.ext = "mp4";
                        opts.entry_protocol = "m3u8_native";
                        opts.m3u8_id = format_id;
                        opts.fatal = false;
                        auto fmts = ctx.m3u8_formats(
                            *format_url, video_id, opts);
                        for (Value& f : fmts)
                            formats.push_back(std::move(f));
                    } else {
                        Value fmt = Value::object({});
                        fmt.set("url", Value(*format_url));
                        fmt.set("format_id", Value(format_id));
                        c_set_ll(fmt, "width",
                                 c_int_field(format_dict, "width"));
                        c_set_ll(
                            fmt, "height",
                            c_int_field(format_dict, "height"));
                        c_set_double(fmt, "duration", duration);
                        formats.push_back(std::move(fmt));
                    }
                }
            }
        }

        Value out = Value::object({});
        out.set("id", video_id_v.deep_copy());
        out.set("formats", c_formats_value(std::move(formats)));
        c_set_double(out, "duration", duration);
        out.set("webpage_url",
                Value("https://www.pinterest.com/pin/" + video_id +
                      "/"));
        out.set("extractor_key", Value("Pinterest"));
        out.set("extractor", Value("Pinterest"));
        for (const auto& [k, v] : info.as_object())
            out.set(k, v.deep_copy());
        return out;
    }
};

class PinterestIE : public InfoExtractor, public PinterestBase {
public:
    std::string ie_key() const override { return "Pinterest"; }
    std::string valid_url() const override {
        return std::string(kCPinterestBaseRe) +
               R"RE(/pin/(?:[\w-]+--)?(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        Value response = call_api(
            ctx, "Pin", video_id,
            Value::object(
                {{"field_set_key",
                  Value("unauth_react_main_pin")},
                 {"id", Value(video_id)}}));
        const Value& data =
            c_require(response, "data", video_id);
        return extract_video(ctx, data);
    }
};

class PinterestCollectionIE : public InfoExtractor,
                              public PinterestBase {
public:
    std::string ie_key() const override {
        return "PinterestCollection";
    }
    std::string valid_url() const override {
        // Also matches /pin/<digits>; PinterestIE must be
        // registered first (see file header).
        return std::string(kCPinterestBaseRe) +
               R"RE(/(?P<username>[^/]+)/(?P<id>[^/?#&]+))RE";
    }
    // Python: suitable() is False when PinterestIE matches.
    bool suitable(const std::string& url) const override {
        return !PinterestIE().suitable(url) &&
               InfoExtractor::suitable(url);
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string username = groups["username"];
        std::string slug = groups["id"];
        Value board_response = call_api(
            ctx, "Board", slug,
            Value::object({{"slug", Value(slug)},
                           {"username", Value(username)}}));
        const Value& board =
            c_require(board_response, "data", slug);
        if (!board.is_object())
            throw ExtractorError("Unable to extract board data",
                                 false, "", slug);
        const Value& board_id_v = c_require(board, "id", slug);
        std::string board_id = c_py_str(&board_id_v);

        Value options = Value::object(
            {{"board_id", board_id_v.deep_copy()},
             {"page_size", Value(250)}});
        Value entries = Value::array({});
        std::optional<Value> bookmark;
        for (int page = 0;; ++page) {
            if (page >= 1000)
                throw ExtractorError(
                    "Pinterest board pagination exceeded 1000 "
                    "pages",
                    false, "", board_id);
            if (bookmark && bookmark->truthy())
                options.set(
                    "bookmarks",
                    Value::array({bookmark->deep_copy()}));
            Value board_feed =
                call_api(ctx, "BoardFeed", board_id, options);
            if (!board_feed.is_object())
                throw ExtractorError(
                    "Unable to extract board feed", false, "",
                    board_id);
            if (const Value* items = c_get(board_feed, "data");
                items && items->is_array()) {
                for (const Value& item : items->as_array()) {
                    if (!item.is_object()) continue;
                    const Value* type = c_get(item, "type");
                    if (!type || !type->is_string() ||
                        type->as_string() != "pin")
                        continue;
                    const Value* pin_id = c_get(item, "id");
                    if (pin_id && pin_id->truthy())
                        entries.as_array().push_back(
                            extract_video(ctx, item));
                }
            }
            const Value* next = c_get(board_feed, "bookmark");
            bookmark = next ? std::optional<Value>(next->deep_copy())
                            : std::nullopt;
            if (!bookmark || !bookmark->truthy()) break;
        }
        return playlist_result(
            entries, board_id, c_str_field(board, "name"));
    }
};

// ===== radiko =====
// Deviations from Python (also noted inline):
//  - Auth negotiation cannot complete through the injected
//    fetcher: _negotiate_token reads the auth token, key length
//    and key offset from auth1 *response headers*, which
//    FetchResult does not carry. The auth1 request is still
//    made (with upstream's headers) and then ExtractorError is
//    raised. Cached auth (upstream self.cache 'radiko'
//    auth_data, also not ported) can instead be injected via
//    ctx.params 'radiko_auth_token' + 'radiko_area_id'; when
//    present, the upstream auth_check request is made and the
//    pair is used iff it answers 'OK' (expected_status=401 is
//    not expressible through the fetcher, so any non-'OK' body
//    or fetch failure falls through to negotiation, where
//    upstream would only do so on a non-'OK' 401 response).
//    An injected area_id of 'OUT' raises GeoRestrictedError
//    (countries=['JP']), preserving _negotiate_token's geo
//    check. Helper request: response headers on FetchResult
//    would let negotiation (and the cache) be ported as-is.
//  - _extract_full_key is ported (playerCommon.js search, with
//    the quote backreferences rewritten as alternations, which
//    also accepts mismatched quotes) but is currently
//    unreachable because negotiation stops at the missing
//    response headers. Its hardcoded fallback key is a
//    PLACEHOLDER (fill from upstream at integration time).
//  - _GEO_BYPASS=False upstream; no geo machinery is ported.
//  - lsid is 32 random hex chars from std::mt19937 seeded by
//    std::random_device (upstream random.choices); the value
//    is unobservable upstream too, only its shape matters.
//  - Null keys dropped: title/cast/description/uploader when
//    None upstream. Always present: id, uploader_id, timestamp,
//    is_live (True even for timefree, as upstream), formats;
//    duration for Radiko. RadikoRadio's title/description/
//    uploader are direct .find().text upstream, so a missing
//    element is ExtractorError here where Radiko's try_call
//    versions drop the key -- the difference is preserved.
//  - Python crashes become ExtractorError/skip: unparseable
//    timestring, malformed weekly/stream XML, no program
//    covering the cursor ('Cannot identify radio program to
//    download!', upstream's message); prog elements without
//    ft/to or with unparseable times and playlist_create_url
//    elements without text are skipped where upstream would
//    raise KeyError/TypeError.

struct RadikoBase {
    // Python: _HOSTS_FOR_TIME_FREE_FFMPEG_UNSUPPORTED /
    // _HOSTS_FOR_TIME_FREE_FFMPEG_SUPPORTED (defined upstream
    // but never consulted) / _HOSTS_FOR_LIVE.
    static constexpr const char* kHostsTimeFreeUnsupported[] = {
        "https://c-rpaa.smartstream.ne.jp",
        "https://si-c-radiko.smartstream.ne.jp",
        "https://tf-f-rpaa-radiko.smartstream.ne.jp",
        "https://tf-c-rpaa-radiko.smartstream.ne.jp",
        "https://si-f-radiko.smartstream.ne.jp",
        "https://rpaa.smartstream.ne.jp",
    };
    static constexpr const char* kHostsTimeFreeSupported[] = {
        "https://rd-wowza-radiko.radiko-cf.com",
        "https://radiko.jp",
        "https://f-radiko.smartstream.ne.jp",
    };
    static constexpr const char* kHostsForLive[] = {
        "https://c-radiko.smartstream.ne.jp",
    };
    // PLACEHOLDER: upstream's fallback full key is key material
    // and is not transcribed; fill from radiko.py
    // _extract_full_key at integration time if negotiation is
    // ever enabled (see header).
    static constexpr const char* kPlaceholderFullKey =
        "PLACEHOLDER_RADIKO_FULL_KEY";

    std::optional<std::string> c_full_key;  // _FULL_KEY

    static bool starts_with_any(
        const std::string& s,
        const char* const* prefixes, size_t count) {
        for (size_t i = 0; i < count; ++i)
            if (c_starts_with(s, prefixes[i])) return true;
        return false;
    }

    // Python: _extract_full_key. Currently unreachable (see
    // header); kept so negotiation can be completed once the
    // fetcher exposes response headers.
    std::string extract_full_key(ExtractContext& ctx) {
        if (c_full_key) return *c_full_key;
        auto jscode = ctx.webpage(
            "https://radiko.jp/apps/js/playerCommon.js",
            std::nullopt);
        std::optional<std::string> full_key;
        if (jscode) {
            SearchOpts opts;
            opts.default_value = Value();
            opts.warn = ctx.warn;
            full_key = ctx.search_group(
                {R"RE(RadikoJSPlayer\([^,]*,\s*(?:'|")pc_html5(?:'|"),\s*(?:'|")(?P<fullkey>[0-9a-f]+)(?:'|"),\s*\{)RE"},
                jscode, "full key", "fullkey", opts);
        }
        c_full_key = full_key.value_or(kPlaceholderFullKey);
        return *c_full_key;
    }

    // Python: _negotiate_token. The auth1 response headers
    // (X-Radiko-AuthToken / -KeyLength / -KeyOffset) are not
    // available through the fetcher, so after making the
    // request this raises instead of deriving the partial key
    // (base64 of full_key[key_offset:key_offset+key_length])
    // and calling auth2. See header.
    [[noreturn]] static void negotiate_token(ExtractContext& ctx) {
        ctx.webpage(
            "https://radiko.jp/v2/api/auth1", std::nullopt, true,
            std::nullopt, {},
            {{"x-radiko-app", "pc_html5"},
             {"x-radiko-app-version", "0.0.1"},
             {"x-radiko-device", "pc"},
             {"x-radiko-user", "dummy_user"}});
        throw ExtractorError(
            "Radiko auth negotiation needs the auth1 response "
            "headers (X-Radiko-AuthToken/-KeyLength/-KeyOffset), "
            "which the injected fetcher does not provide; "
            "inject cached auth via the radiko_auth_token / "
            "radiko_area_id params instead",
            true);
    }

    // Python: _auth_client, with the cache replaced by params
    // injection (see header). Returns (auth_token, area_id).
    static std::pair<std::string, std::string> auth_client(
        ExtractContext& ctx) {
        auto auth_token = c_param_str(ctx, "radiko_auth_token");
        auto area_id = c_param_str(ctx, "radiko_area_id");
        if (auth_token && area_id) {
            auto response = ctx.webpage(
                "https://radiko.jp/v2/api/auth_check",
                std::nullopt, false, std::nullopt, {},
                {{"X-Radiko-AuthToken", *auth_token},
                 {"X-Radiko-AreaId", *area_id}});
            if (response && *response == "OK") {
                if (*area_id == "OUT")
                    throw GeoRestrictedError(
                        "This video is not available in your "
                        "country",
                        {"JP"});
                return {*auth_token, *area_id};
            }
        }
        negotiate_token(ctx);
    }

    struct Program {
        const XmlNode* prog = nullptr;
        long long ft = 0;
        std::string ft_str;
        std::string to_str;
    };

    // Python: _find_program. The parsed document is returned
    // via doc_out so the prog pointer stays valid.
    static Program find_program(ExtractContext& ctx,
                                const std::string& video_id,
                                const std::string& station,
                                long long cursor,
                                std::optional<XmlNode>& doc_out) {
        auto xml = ctx.xml(
            "https://radiko.jp/v3/program/station/weekly/" +
                station + ".xml",
            video_id);
        if (!xml)
            throw ExtractorError(
                "Unable to download radio program", false, "",
                video_id);
        doc_out = parse_xml(*xml);
        if (!doc_out)
            throw ExtractorError(
                "Unable to parse radio program XML", false, "",
                video_id);
        for (const XmlNode* p :
             doc_out->findall_path(".//prog")) {
            auto ft_str = p->attr("ft");
            auto to_str = p->attr("to");
            if (!ft_str || !to_str) continue;
            auto ft = unified_timestamp(*ft_str, false);
            auto to = unified_timestamp(*to_str, false);
            if (!ft || !to) continue;
            if (*ft <= cursor && cursor < *to)
                return Program{p, *ft, *ft_str, *to_str};
        }
        throw ExtractorError(
            "Cannot identify radio program to download!", false,
            "", video_id);
    }

    // Python: _extract_performers. traverse_obj(prog,
    // ('pfm/text()', ..., split, ..., strip)) or None.
    static std::optional<Value> extract_performers(
        const XmlNode& prog) {
        const XmlNode* pfm = prog.find_child("pfm");
        if (!pfm || pfm->text_before.empty()) return std::nullopt;
        // re.split(r'[/／、　,，]', x): ASCII / and , plus
        // U+FF0F, U+3001, U+3000, U+FF0C as UTF-8 sequences.
        static const char* kDelims[] = {
            "/", ",", "\xef\xbc\x8f", "\xe3\x80\x81",
            "\xe3\x80\x80", "\xef\xbc\x8c",
        };
        const std::string& text = pfm->text_before;
        std::vector<std::string> parts;
        std::string cur;
        for (size_t i = 0; i < text.size();) {
            bool matched = false;
            for (const char* d : kDelims) {
                size_t len = std::char_traits<char>::length(d);
                if (text.compare(i, len, d) == 0) {
                    parts.push_back(cur);
                    cur.clear();
                    i += len;
                    matched = true;
                    break;
                }
            }
            if (!matched) cur += text[i++];
        }
        parts.push_back(cur);
        Value cast = Value::array({});
        for (std::string& part : parts) {
            // str.strip(): ASCII whitespace and U+3000 here.
            size_t b = 0, e = part.size();
            auto is_space_at = [&](size_t pos, size_t& len) {
                char c = part[pos];
                if (c == ' ' || c == '\t' || c == '\n' ||
                    c == '\r' || c == '\f' || c == '\v') {
                    len = 1;
                    return true;
                }
                if (part.compare(pos, 3, "\xe3\x80\x80") == 0) {
                    len = 3;
                    return true;
                }
                return false;
            };
            size_t len = 0;
            while (b < e && is_space_at(b, len)) b += len;
            while (e > b) {
                if (e >= b + 3 &&
                    part.compare(e - 3, 3, "\xe3\x80\x80") == 0)
                    e -= 3;
                else if (is_space_at(e - 1, len) && len == 1)
                    --e;
                else
                    break;
            }
            cast.as_array().push_back(
                Value(part.substr(b, e - b)));
        }
        if (cast.as_array().empty()) return std::nullopt;
        return cast;
    }

    // Python: _extract_formats.
    static Value extract_formats(
        ExtractContext& ctx, const std::string& video_id,
        const std::string& station, bool is_onair, long long ft,
        long long cursor, const std::string& auth_token,
        const std::string& area_id,
        const std::map<std::string, std::string>& query) {
        auto xml = ctx.xml(
            "https://radiko.jp/v3/station/stream/pc_html5/" +
                station + ".xml",
            video_id);
        if (!xml)
            throw ExtractorError(
                "Unable to download stream information", false,
                "", video_id);
        auto doc = parse_xml(*xml);
        if (!doc)
            throw ExtractorError(
                "Unable to parse stream information XML", false,
                "", video_id);

        Value formats = Value::array({});
        std::set<std::string> found;
        std::string timefree = is_onair ? "0" : "1";
        // .//url[@timefree="N"]/playlist_create_url, walked
        // manually (xml_mini paths have no attribute predicates).
        std::vector<const XmlNode*> url_nodes;
        {
            std::vector<const XmlNode*> stack{&*doc};
            while (!stack.empty()) {
                const XmlNode* node = stack.back();
                stack.pop_back();
                if (node->local == "url" &&
                    node->attr("timefree").value_or("") == timefree)
                    url_nodes.push_back(node);
                // Push reversed to keep document order.
                for (auto it = node->children.rbegin();
                     it != node->children.rend(); ++it)
                    stack.push_back(&*it);
            }
        }
        std::mt19937 rng{std::random_device{}()};
        for (const XmlNode* url_node : url_nodes) {
            for (const XmlNode* pcu_node :
                 url_node->find_children("playlist_create_url")) {
                std::string pcu = pcu_node->text_before;
                if (pcu.empty() || found.count(pcu)) continue;
                found.insert(pcu);
                std::string lsid;
                const char* hex = "0123456789abcdef";
                for (int i = 0; i < 32; ++i)
                    lsid += hex[rng() % 16];
                std::map<std::string, std::vector<std::string>>
                    query_update;
                query_update["station_id"] = {station};
                for (const auto& [k, v] : query)
                    query_update[k] = {v};
                query_update["l"] = {"15"};
                query_update["lsid"] = {lsid};
                query_update["type"] = {"b"};
                std::string playlist_url =
                    update_url_query(pcu, query_update);
                long long time_to_skip =
                    is_onair ? 0 : cursor - ft;
                // domain = urlparse(playlist_url).netloc
                std::string domain;
                if (size_t p = playlist_url.find("://");
                    p != std::string::npos) {
                    size_t start = p + 3;
                    size_t end =
                        playlist_url.find_first_of("/?#", start);
                    domain = playlist_url.substr(
                        start, end == std::string::npos
                                   ? std::string::npos
                                   : end - start);
                }
                M3u8Opts opts;
                opts.ext = "m4a";
                opts.live = true;
                opts.fatal = false;
                opts.m3u8_id = domain;
                // headers=...: free function, as in peertube.
                auto subformats = extract_m3u8_formats(
                    ctx.fetch, playlist_url, video_id, opts,
                    std::nullopt, std::nullopt,
                    {{"X-Radiko-AreaId", area_id},
                     {"X-Radiko-AuthToken", auth_token}},
                    {}, ctx.warn);
                for (Value& sf : subformats) {
                    bool live_host = starts_with_any(
                        pcu, kHostsForLive,
                        sizeof(kHostsForLive) /
                            sizeof(kHostsForLive[0]));
                    bool unsupported = starts_with_any(
                        pcu, kHostsTimeFreeUnsupported,
                        sizeof(kHostsTimeFreeUnsupported) /
                            sizeof(kHostsTimeFreeUnsupported[0]));
                    if ((is_onair ^ live_host) ||
                        (!is_onair && unsupported)) {
                        sf.set("preference", Value(-100));
                        sf.set("format_note",
                               Value("not preferred"));
                    }
                    if (!is_onair && time_to_skip) {
                        sf.set(
                            "downloader_options",
                            Value::object(
                                {{"ffmpeg_args",
                                  Value::array(
                                      {Value("-ss"),
                                       Value(std::to_string(
                                           time_to_skip))})}}));
                    }
                    formats.as_array().push_back(std::move(sf));
                }
            }
        }
        return formats;
    }

    // Direct-child text, or nullopt (try_call(lambda:
    // prog.find(tag).text)); empty text counts as present
    // upstream (''), so distinguish missing element only.
    static std::optional<std::string> child_text(
        const XmlNode& node, const char* tag) {
        const XmlNode* child = node.find_child(tag);
        if (!child) return std::nullopt;
        return child->text_before;
    }
    // station_program.find('.//name').text, try_call version.
    static std::optional<std::string> station_name(
        const XmlNode& doc) {
        const XmlNode* name = doc.find_path(".//name");
        if (!name) return std::nullopt;
        return name->text_before;
    }
};

class RadikoIE : public InfoExtractor, public RadikoBase {
public:
    std::string ie_key() const override { return "Radiko"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?radiko\.jp/#!/ts/(?P<station>[A-Z0-9-]+)/(?P<timestring>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string station = groups["station"];
        std::string timestring = groups["timestring"];
        std::string video_id =
            join_nonempty({station, timestring});
        auto vid_int = unified_timestamp(timestring, false);
        if (!vid_int)
            throw ExtractorError("Unable to parse timestring",
                                 false, "", video_id);
        std::optional<XmlNode> doc;
        Program program =
            find_program(ctx, video_id, station, *vid_int, doc);
        auto [auth_token, area_id] = auth_client(ctx);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        c_set_str(out, "title",
                  child_text(*program.prog, "title"));
        if (auto cast = extract_performers(*program.prog))
            out.set("cast", std::move(*cast));
        c_set_str(out, "description",
                  clean_html(child_text(*program.prog, "info")));
        c_set_str(out, "uploader", station_name(*doc));
        out.set("uploader_id", Value(station));
        out.set("timestamp", Value(*vid_int));
        auto radio_end = unified_timestamp(program.to_str, false);
        auto radio_begin =
            unified_timestamp(program.ft_str, false);
        if (radio_end && radio_begin)
            out.set("duration",
                    Value(*radio_end - *radio_begin));
        out.set("is_live", Value(true));
        out.set("formats",
                extract_formats(
                    ctx, video_id, station, false, program.ft,
                    *vid_int, auth_token, area_id,
                    {{"start_at", program.ft_str},
                     {"ft", program.ft_str},
                     {"end_at", program.to_str},
                     {"to", program.to_str},
                     {"seek", timestring}}));
        return out;
    }
};

class RadikoRadioIE : public InfoExtractor, public RadikoBase {
public:
    std::string ie_key() const override { return "RadikoRadio"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?radiko\.jp/#!/live/(?P<id>[A-Z0-9-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string station = match_id(url).value_or("");
        if (ctx.warn)
            ctx.warn(
                "Downloader will not stop at the end of the "
                "program! Press Ctrl+C to stop");
        auto [auth_token, area_id] = auth_client(ctx);
        // vid_now = time_seconds(hours=9): epoch + 9h, compared
        // against JST wall-clock program times parsed as UTC.
        long long vid_now =
            static_cast<long long>(std::time(nullptr)) + 9 * 3600;
        std::optional<XmlNode> doc;
        Program program =
            find_program(ctx, station, station, vid_now, doc);

        // Direct .find().text upstream: missing elements crash
        // there, ExtractorError here (unlike RadikoIE).
        auto title = child_text(*program.prog, "title");
        auto info = child_text(*program.prog, "info");
        auto name = station_name(*doc);
        // An empty element has .text None upstream, not a
        // crash; only a missing element crashes.
        if (!program.prog->find_child("title") ||
            !program.prog->find_child("info") ||
            !doc->find_path(".//name"))
            throw ExtractorError(
                "Unable to extract program information", false,
                "", station);
        Value out = Value::object({});
        out.set("id", Value(station));
        if (title && !title->empty())
            out.set("title", Value(*title));
        if (auto cast = extract_performers(*program.prog))
            out.set("cast", std::move(*cast));
        if (info && !info->empty())
            c_set_str(out, "description", clean_html(info));
        if (name && !name->empty())
            out.set("uploader", Value(*name));
        out.set("uploader_id", Value(station));
        out.set("timestamp", Value(program.ft));
        out.set("formats",
                extract_formats(ctx, station, station, true,
                                program.ft, vid_now, auth_token,
                                area_id, {}));
        out.set("is_live", Value(true));
        return out;
    }
};

// ===== redbee =====
// Deviations from Python (also noted inline):
//  - RTBF login/cookie handling is not ported: _perform_login,
//    _NETRC_MACHINE and the cookie jar (glt_<key> login_token
//    cookie, rtbf_jwt cookie) have no counterpart here, and
//    the Gigya API key is a PLACEHOLDER (fill from upstream at
//    integration time). The RedBee fallback therefore raises
//    login-required exactly as upstream does without a login
//    cookie, unless a token is injected via ctx.params:
//    'rtbf_jwt' is used directly as the session JWT (upstream
//    rtbf_jwt cookie), else 'rtbf_login_token' is exchanged at
//    accounts.getJWT (upstream login_token cookie; the request
//    carries the placeholder APIKey, so only fixtures can
//    answer it until the key is filled in).
//  - _DEVICE_ID is a uuid4 generated once per process here
//    (upstream: once per import, as a class attribute shared
//    by both extractors). The value is random either way.
//  - POST bodies are compact JSON (Value::dump) where Python
//    json.dumps emits spaces; semantically identical. The
//    bearer-token POST goes through the free download_json()
//    because ExtractContext::json has no data parameter, and
//    ISM through the free extract_ism_formats_and_subtitles()
//    because ExtractContext has no ism *_and_subtitles method.
//  - RTBF's expired/login div checks use a negative lookahead
//    upstream (class="(?![^"]*hidden)); PyRegex cannot express
//    it, so the class attribute is captured and checked for
//    'hidden' manually, with upstream's id-before-class
//    attribute order kept.
//  - Null keys dropped: title/thumbnail/timestamp (parliament)
//    and title/description/thumbnail/duration/timestamp/
//    series/is_live/format height (rtbf) when None upstream.
//    Always present: id, formats, subtitles,
//    _format_sort_fields (['res', 'proto']).
//  - Python crashes become ExtractorError/skip: auth payload
//    without sessionToken, entitlement payload without a
//    formats list, RTBF media data not a dict or provider
//    payload without 'url', getJWT payload without id_token;
//    non-dict format/track entries and m3u8 formats without
//    format_id are skipped where upstream would raise
//    AttributeError/KeyError. ParliamentLiveUK's GetShareVideo
//    is fatal=False upstream and a failure/non-dict payload
//    simply drops the metadata keys here (traverse_obj on
//    None upstream).

struct RedBeeBase {
    std::string c_customer;       // _REDBEE_CUSTOMER
    std::string c_business_unit;  // _REDBEE_BUSINESS_UNIT

    RedBeeBase(std::string customer, std::string business_unit)
        : c_customer(std::move(customer)),
          c_business_unit(std::move(business_unit)) {}

    // Python: _DEVICE_ID = str(uuid.uuid4()), a class attribute.
    static const std::string& device_id() {
        static const std::string id = [] {
            std::mt19937_64 rng{std::random_device{}()};
            uint64_t a = rng(), b = rng();
            a = (a & ~0xF000ULL) | 0x4000ULL;             // v4
            b = (b & ~0xC000000000000000ULL) |
                0x8000000000000000ULL;                    // variant
            char buf[40];
            std::snprintf(
                buf, sizeof(buf),
                "%08x-%04x-%04x-%04x-%012llx",
                static_cast<unsigned>(a >> 32),
                static_cast<unsigned>((a >> 16) & 0xFFFF),
                static_cast<unsigned>(a & 0xFFFF),
                static_cast<unsigned>(b >> 48),
                static_cast<unsigned long long>(
                    b & 0xFFFFFFFFFFFFULL));
            return std::string(buf);
        }();
        return id;
    }

    // Python: _API_URL property.
    std::string api_url() const {
        return "https://exposure.api.redbee.live/v2/customer/" +
               c_customer + "/businessunit/" + c_business_unit;
    }

    // Python: _get_bearer_token.
    std::string get_bearer_token(
        ExtractContext& ctx, const std::string& asset_id,
        const std::optional<std::string>& jwt = std::nullopt) {
        Value request = Value::object(
            {{"deviceId", Value(device_id())},
             {"device",
              Value::object(
                  {{"deviceId", Value(device_id())},
                   {"name", Value("Mozilla Firefox 102")},
                   {"type", Value("WEB")}})}});
        if (jwt) request.set("jwt", Value(*jwt));
        auto response = download_json(
            ctx.fetch,
            api_url() + "/auth/" +
                (jwt ? "gigyaLogin" : "anonymous"),
            asset_id, std::nullopt, true, request.dump(),
            {{"Content-Type", "application/json;charset=utf-8"}},
            {}, nullptr, ctx.warn);
        if (!response || !response->is_object())
            throw ExtractorError("Unable to extract sessionToken",
                                 false, "", asset_id);
        const Value& token =
            c_require(*response, "sessionToken", asset_id);
        return c_py_str(&token);
    }

    // Python: _get_formats_and_subtitles.
    std::pair<std::vector<Value>, Value> get_formats_and_subtitles(
        ExtractContext& ctx, const std::string& asset_id,
        const std::optional<std::string>& jwt = std::nullopt) {
        std::string bearer_token =
            get_bearer_token(ctx, asset_id, jwt);
        auto api_response = ctx.json(
            api_url() + "/entitlement/" + asset_id + "/play",
            asset_id, true, std::nullopt, {},
            {{"Authorization", "Bearer " + bearer_token},
             {"Accept", "application/json, text/plain, */*"}});
        if (!api_response || !api_response->is_object())
            throw ExtractorError("Unable to extract formats",
                                 false, "", asset_id);
        const Value& format_list =
            c_require(*api_response, "formats", asset_id);
        if (!format_list.is_array())
            throw ExtractorError("Unable to extract formats",
                                 false, "", asset_id);

        std::vector<Value> formats;
        Value subtitles = Value::object({});
        for (const Value& format_data : format_list.as_array()) {
            if (!format_data.is_object()) continue;
            const Value* locator =
                c_get(format_data, "mediaLocator");
            if (!locator || !locator->truthy() ||
                !locator->is_string())
                continue;
            std::vector<Value> fmts;
            Value subs = Value::object({});
            std::string format =
                c_str_field(format_data, "format").value_or("");
            ManifestOpts opts;
            opts.fatal = false;
            if (format == "DASH") {
                std::tie(fmts, subs) =
                    ctx.mpd_formats_and_subtitles(
                        locator->as_string(), asset_id, opts);
            } else if (format == "SMOOTHSTREAMING") {
                ManifestDeps deps = ctx.manifest_deps();
                std::tie(fmts, subs) =
                    extract_ism_formats_and_subtitles(
                        ctx.fetch, locator->as_string(), asset_id,
                        deps, opts);
            } else if (format == "HLS") {
                M3u8Opts mopts;
                mopts.fatal = false;
                std::tie(fmts, subs) =
                    ctx.m3u8_formats_and_subtitles(
                        locator->as_string(), asset_id, mopts);
            }
            if (const Value* drm = c_get(format_data, "drm");
                drm && drm->truthy())
                for (Value& f : fmts) f.set("has_drm", Value(true));
            for (Value& f : fmts)
                formats.push_back(std::move(f));
            subtitles = merge_subtitles({subs}, subtitles);
        }
        return {std::move(formats), std::move(subtitles)};
    }
};

class ParliamentLiveUKIE : public InfoExtractor,
                           public RedBeeBase {
public:
    ParliamentLiveUKIE()
        : RedBeeBase("UKParliament", "ParliamentLive") {}
    std::string ie_key() const override {
        return "ParliamentLiveUK";
    }
    std::string valid_url() const override {
        return R"RE((?i)https?://(?:www\.)?parliamentlive\.tv/Event/Index/(?P<id>[\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12}))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto [formats, subtitles] =
            get_formats_and_subtitles(ctx, video_id);
        auto video_info = ctx.json(
            "https://www.parliamentlive.tv/Event/GetShareVideo/" +
                video_id,
            video_id, false);
        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("formats", c_formats_value(std::move(formats)));
        out.set("subtitles", std::move(subtitles));
        if (video_info && video_info->is_object()) {
            c_set_value(out, "title",
                        c_path(*video_info, {"event", "title"}));
            c_set_value(out, "thumbnail",
                        c_get(*video_info, "thumbnailUrl"));
            c_set_ll(out, "timestamp",
                     c_unified_ts(c_path(
                         *video_info,
                         {"event", "publishedStartTime"})));
        }
        out.set("_format_sort_fields",
                Value::array({Value("res"), Value("proto")}));
        return out;
    }
};

class RTBFIE : public InfoExtractor, public RedBeeBase {
public:
    RTBFIE() : RedBeeBase("RTBF", "Auvio") {}
    std::string ie_key() const override { return "RTBF"; }
    bool working() const override { return false; }  // _WORKING
    std::string valid_url() const override {
        // Flattened from (?x).
        return R"RE(https?://(?:www\.)?rtbf\.be/(?:video/[^?]+\?.*\bid=|ouftivi/(?:[^/]+/)*[^?]+\?.*\bvideoId=|auvio/[^/]+\?.*\b(?P<live>l)?id=)(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        bool live = groups.count("live") &&
                    !groups["live"].empty();
        std::string media_id = groups["id"];
        auto embed_page = ctx.webpage(
            "https://www.rtbf.be/auvio/embed/" +
                std::string(live ? "direct" : "media"),
            media_id, true, std::nullopt, {{"id", media_id}});
        if (!embed_page)
            throw ExtractorError("Unable to download embed page",
                                 false, "", media_id);

        SearchOpts opts;
        opts.default_value = Value();
        opts.warn = ctx.warn;
        auto media_data = c_opt_string(html_search_regex_group(
            {R"RE(data-media="(?P<data>[^"]+)")RE"}, *embed_page,
            "media data", "data", opts));
        if (!media_data) {
            if (div_without_hidden(*embed_page,
                                   "js-error-expired"))
                throw ExtractorError("Livestream has ended.", true,
                                     "", media_id);
            if (div_without_hidden(*embed_page, "js-sso-connect"))
                throw ExtractorError(
                    "This video is only available for registered "
                    "users",
                    true, "", media_id);
            throw ExtractorError("Could not find media data",
                                 false, "", media_id);
        }
        auto data_opt = parse_json_ie(*media_data, media_id);
        if (!data_opt || !data_opt->is_object())
            throw ExtractorError("Unable to extract media data",
                                 false, "", media_id);
        const Value& data = *data_opt;
        if (const Value* error = c_get(data, "error");
            error && error->truthy())
            throw ExtractorError(
                "RTBF said: " + c_py_str(error), true, "",
                media_id);

        // _PROVIDERS: YOUTUBE/Dailymotion/Vimeo url_results.
        static const std::map<std::string, std::string> kProviders{
            {"YOUTUBE", "Youtube"},
            {"DAILYMOTION", "Dailymotion"},
            {"VIMEO", "Vimeo"},
        };
        if (auto provider = c_str_field(data, "provider");
            provider && kProviders.count(*provider)) {
            const Value& provider_url =
                c_require(data, "url", media_id);
            return url_result(c_py_str(&provider_url),
                              kProviders.at(*provider));
        }

        const Value* is_live_v = c_get(data, "isLive");
        bool is_live = is_live_v && is_live_v->truthy();
        std::vector<Value> formats;
        Value subtitles = Value::object({});

        // The old api's livestream manifests are fake (upstream
        // comment), so m3u8/mpd are suppressed when live.
        const Value* m3u8_url_v =
            is_live ? nullptr
                    : c_first_nonnull(
                          data, {"urlHlsAes128", "urlHls"});
        if (m3u8_url_v && m3u8_url_v->truthy() &&
            m3u8_url_v->is_string()) {
            M3u8Opts mopts;
            mopts.ext = "mp4";
            mopts.m3u8_id = "hls";
            mopts.fatal = false;
            auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(
                m3u8_url_v->as_string(), media_id, mopts);
            for (Value& f : fmts) formats.push_back(std::move(f));
            subtitles = merge_subtitles({subs}, subtitles);
        }

        auto fix_url = [](std::string x) {
            // x.replace('//rtbf-vod.', '//rtbf.') if
            // '/geo/drm/' in x else x; Python replace is global.
            if (x.find("/geo/drm/") == std::string::npos) return x;
            const std::string from = "//rtbf-vod.";
            const std::string to = "//rtbf.";
            for (size_t p = 0;
                 (p = x.find(from, p)) != std::string::npos;
                 p += to.size())
                x.replace(p, from.size(), to);
            return x;
        };
        auto height_of = [&](const std::string& s)
            -> std::optional<long long> {
            SearchOpts hopts;
            hopts.default_value = Value();
            hopts.warn = ctx.warn;
            auto h = ctx.search_group(
                {R"RE(-(?P<height>\d+)p\.)RE"}, s, "height",
                "height", hopts);
            if (!h) return std::nullopt;
            return int_or_none(Value(*h));
        };

        auto http_url = c_str_field(data, "url");
        if (!formats.empty() && http_url && height_of(*http_url)) {
            std::string fixed = fix_url(*http_url);
            std::vector<Value> snapshot = formats;
            for (const Value& m3u8_f : snapshot) {
                const Value* height = c_get(m3u8_f, "height");
                if (!height || !height->truthy()) continue;
                const Value* format_id =
                    c_get(m3u8_f, "format_id");
                if (!format_id || !format_id->is_string())
                    continue;
                Value f = m3u8_f.deep_copy();
                f.erase("protocol");
                std::string new_id = format_id->as_string();
                const std::string from = "hls-";
                for (size_t p = 0;
                     (p = new_id.find(from, p)) !=
                     std::string::npos;
                     p += 5)
                    new_id.replace(p, from.size(), "http-");
                f.set("format_id", Value(new_id));
                // re.sub(height_re, '-%dp.' % height, http_url)
                std::string new_url = fixed;
                std::string replacement =
                    "-" +
                    std::to_string(static_cast<long long>(
                        height->as_number())) +
                    "p.";
                for (size_t p = 0; p < new_url.size();) {
                    size_t dash = new_url.find('-', p);
                    if (dash == std::string::npos) break;
                    size_t q = dash + 1;
                    while (q < new_url.size() &&
                           new_url[q] >= '0' && new_url[q] <= '9')
                        ++q;
                    if (q > dash + 1 && q + 1 < new_url.size() &&
                        new_url[q] == 'p' &&
                        new_url[q + 1] == '.') {
                        new_url.replace(dash, q + 2 - dash,
                                        replacement);
                        p = dash + replacement.size();
                    } else {
                        p = dash + 1;
                    }
                }
                f.set("url", Value(new_url));
                formats.push_back(std::move(f));
            }
        } else {
            // _QUALITIES: mobile/SD, web/MD, high/HD.
            static const std::pair<const char*, const char*>
                kQualities[] = {{"mobile", "SD"},
                                {"web", "MD"},
                                {"high", "HD"}};
            const Value* sources = c_get(data, "sources");
            for (const auto& [key, format_id] : kQualities) {
                const Value* format_url_v =
                    sources ? c_get(*sources, key) : nullptr;
                if (!format_url_v || !format_url_v->truthy() ||
                    !format_url_v->is_string())
                    continue;
                Value fmt = Value::object({});
                fmt.set("format_id", Value(format_id));
                fmt.set("url",
                        Value(fix_url(format_url_v->as_string())));
                c_set_ll(fmt, "height",
                         height_of(format_url_v->as_string()));
                formats.push_back(std::move(fmt));
            }
        }

        const Value* mpd_url_v =
            is_live ? nullptr : c_get(data, "urlDash");
        const Value* drm_v = c_get(data, "drm");
        if (mpd_url_v && mpd_url_v->truthy() &&
            mpd_url_v->is_string() &&
            (c_param_truthy(ctx, "allow_unplayable_formats") ||
             !(drm_v && drm_v->truthy()))) {
            ManifestOpts mopts;
            mopts.mpd_id = "dash";
            mopts.fatal = false;
            auto [fmts, subs] = ctx.mpd_formats_and_subtitles(
                mpd_url_v->as_string(), media_id, mopts);
            for (Value& f : fmts) formats.push_back(std::move(f));
            subtitles = merge_subtitles({subs}, subtitles);
        }

        if (const Value* audio_url = c_get(data, "urlAudio");
            audio_url && audio_url->truthy()) {
            Value fmt = Value::object({});
            fmt.set("format_id", Value("audio"));
            fmt.set("url", audio_url->deep_copy());
            fmt.set("vcodec", Value("none"));
            formats.push_back(std::move(fmt));
        }

        if (const Value* tracks = c_get(data, "tracks");
            tracks && tracks->is_object()) {
            for (const auto& [k, track] : tracks->as_object()) {
                (void)k;
                if (!track.is_object()) continue;
                const Value* sub_url = c_get(track, "url");
                if (!sub_url || !sub_url->truthy()) continue;
                std::string lang =
                    c_str_field(track, "lang").value_or("");
                if (lang.empty()) lang = "fr";
                Value* arr = subtitles.find(lang);
                if (!arr) {
                    subtitles.set(lang, Value::array({}));
                    arr = subtitles.find(lang);
                }
                arr->as_array().push_back(Value::object(
                    {{"url", sub_url->deep_copy()}}));
            }
        }

        if (formats.empty()) {
            auto [fmts, subs] = get_formats_and_subtitles_rtbf(
                ctx, url,
                is_live ? "live_" + media_id : media_id);
            for (Value& f : fmts) formats.push_back(std::move(f));
            subtitles = merge_subtitles({subs}, subtitles);
        }

        Value out = Value::object({});
        out.set("id", Value(media_id));
        out.set("formats", c_formats_value(std::move(formats)));
        c_set_value(out, "title",
                    c_first_nonnull(data, {"subtitle", "title"}));
        if (const Value* desc = c_get(data, "description"))
            c_set_str(out, "description", strip_or_none(*desc));
        c_set_value(out, "thumbnail", c_get(data, "thumbnail"));
        c_set_double(out, "duration",
                     c_float_field(data, "realDuration"));
        c_set_ll(out, "timestamp",
                 c_int_field(data, "liveFrom"));
        c_set_value(out, "series", c_get(data, "programLabel"));
        out.set("subtitles", std::move(subtitles));
        c_set_value(out, "is_live", is_live_v);
        out.set("_format_sort_fields",
                Value::array({Value("res"), Value("proto")}));
        return out;
    }

private:
    // PLACEHOLDER: upstream's Gigya API key is key material and
    // is not transcribed; fill from redbee.py RTBFIE at
    // integration time (see header). _LOGIN_COOKIE_ID upstream
    // is 'glt_' + this key.
    static constexpr const char* kPlaceholderGigyaApiKey =
        "PLACEHOLDER_GIGYA_API_KEY";

    // Upstream: re.search(r'<div[^>]+id="<id>"[^>]+class="'
    // r'(?![^"]*hidden)', page). The lookahead is emulated by
    // capturing the class value and rejecting 'hidden' in it.
    static bool div_without_hidden(const std::string& page,
                                   const std::string& id) {
        std::string pattern =
            "<div[^>]+id=\"" + id +
            "\"[^>]+class=\"([^\"]*)\"";
        for (const auto& groups : findall_regex(pattern, page))
            if (groups.size() > 1 &&
                groups[1].find("hidden") == std::string::npos)
                return true;
        return false;
    }

    // Python: RTBFIE._get_formats_and_subtitles. Login/cookies
    // not ported; tokens are params-injected (see header).
    std::pair<std::vector<Value>, Value>
    get_formats_and_subtitles_rtbf(ExtractContext& ctx,
                                   const std::string& url,
                                   const std::string& media_id) {
        auto session_jwt = c_param_str(ctx, "rtbf_jwt");
        if (!session_jwt) {
            auto login_token =
                c_param_str(ctx, "rtbf_login_token");
            if (!login_token)
                throw ExtractorError(
                    "This video is only available for registered "
                    "users",
                    true, "", media_id);
            auto response = ctx.json(
                "https://login.rtbf.be/accounts.getJWT", media_id,
                true, std::nullopt,
                {{"login_token", *login_token},
                 {"APIKey", kPlaceholderGigyaApiKey},
                 {"sdk", "js_latest"},
                 {"authMode", "cookie"},
                 {"pageURL", url},
                 {"sdkBuild", "13273"},
                 {"format", "json"}});
            if (!response || !response->is_object())
                throw ExtractorError("Unable to extract id_token",
                                     false, "", media_id);
            const Value& id_token =
                c_require(*response, "id_token", media_id);
            session_jwt = c_py_str(&id_token);
        }
        return RedBeeBase::get_formats_and_subtitles(
            ctx, media_id, session_jwt);
    }
};

}  // namespace

void register_batch5_c_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Pinterest before PinterestCollection is load-bearing (see
    // file header); the rest is upstream file order within each
    // site, sites in task order.
    out.push_back(std::make_shared<PeerTubeIE>());
    out.push_back(std::make_shared<PeerTubePlaylistIE>());
    out.push_back(std::make_shared<PinterestIE>());
    out.push_back(std::make_shared<PinterestCollectionIE>());
    out.push_back(std::make_shared<RadikoIE>());
    out.push_back(std::make_shared<RadikoRadioIE>());
    out.push_back(std::make_shared<ParliamentLiveUKIE>());
    out.push_back(std::make_shared<RTBFIE>());
}

}  // namespace ytdlp

namespace ytdlp {

void register_douyutv_francetv_mediaset_onet_patreon_pbs_peertube_pinterest_pluralsight_radiko_redbee_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    register_batch5_a_extractors(out);
    register_batch5_b_extractors(out);
    register_batch5_c_extractors(out);
}

}  // namespace ytdlp
