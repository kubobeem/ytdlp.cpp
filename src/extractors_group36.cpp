// Site extractors, group 36: NBC (nbc.py, NBCIE excluded -- already
// ported/registered in extractors_group23.cpp) + SkyIt (skyit.py).
// See extractor_base.hpp / extractors_group1.hpp for the conventions.
// Deviations from Python are noted at each extractor. No hardcoded
// secret/credential/API-key values are transcribed (group28
// precedent): NBC AdobePass software-statement and SkyIt _TOKEN_MAP
// values are placeholders, each noted inline.

#include "extractors_group36.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <memory>
#include <optional>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "traversal.hpp"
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

// extractors_group36.cpp (or rename register_nbc_extractors to the
// group36 registration entry and merge with the other group36 parts).
// NBCIE is NOT here: already ported/registered in
// extractors_group23.cpp (do not duplicate).
//
// Classes: NBCSportsVPlayer, NBCSports, NBCSportsStream, NBCNews,
// NBCOlympics, NBCOlympicsStream, NBCStations, BravoTV, Syfy.
// NBCUniversalBaseIE is a plain struct (not registered), following
// the group32/34 base-struct precedent; BravoTV/Syfy inherit
// InfoExtractor + NBCUniversalBase.
//
// Duplication note: group23 already has a minimal theplatform +
// NBCUniversalBase/NBC implementation, but it lives in that file's
// anonymous namespace and cannot be reused, so the theplatform
// metadata parse / SMIL m3u8 / nbcu formats logic is reimplemented
// theplatform helper, this copy and group23's can both go away.
// Differences from group23's copy, deliberately: report_drm() raises
// (upstream raise_no_formats) instead of being omitted, SMIL query
// values are percent-encoded, categories with a missing label are
// kept (upstream label in ['category', None]), and the SMIL
// exception message uses ref/@abstract with expected=(Expired).
//
// AdobePass: there is NO AdobePassIE base in the tree (checked:
// only stub/throw mentions in groups 14/19/23/24/26). The MVPD
// login/MSO flow is therefore stubbed: nbc36_mvpd_auth() returns a
// placeholder token and the downstream tokenization/SMIL request is
// still made, so a real service will reject it and locked content
// fails at that request (expected-ish ExtractorError from the
// fetcher/token endpoint), while the rest of each extractor stays
// exercised by canned fixtures. _get_mvpd_resource() IS ported
// (pure XML string building, from adobepass.py) since the token
// endpoints take it base64-encoded. No login/cookie/MSO credential
// handling exists in the injected-fetcher model; geo_verification
// headers are likewise not sent (no cookie/geo support in ctx).
//
// Secrets: NO hardcoded secret/credential/API-key values are
// transcribed (group28 precedent). Placeholders, each noted inline:
//  1. NBCSportsStreamIE: upstream passes a literal software-
//     statement JWT to _extract_mvpd_auth -> kNbc36PlaceholderSoftware
//     Statement. (The statement is not otherwise used by the stub.)
//  2. NBCOlympicsStreamIE: upstream passes None as the software
//     statement (its own XXX comment) -> same placeholder constant.
//  3. NBCUniversalBaseIE auth branch: software statement/requestor
//     come from the page's drupal settings (not hardcoded upstream);
//     only the resulting MVPD auth token is the placeholder.
// Public identifiers that are not credentials are kept as upstream:
// theplatform account pids (e.g. NBCStations' default pdkAcct),
// fwNetworkID default, requestor/resource ids from pages/APIs.
//
// Other deviations (also noted inline):
//  - _EMBED_REGEX (NBCSportsVPlayer/NBCNews) is not ported; there is
//    no embed-extraction machinery in the tree (group34 precedent).
//    NBCSportsIE still uses the VPlayer embed pattern internally,
//    which is what upstream _extract_url does there.
//  - suitable() is non-virtual and PyRegex has no lookaround:
//    NBCSportsIE's (?!vplayer/) is dropped, so registration order is
//    load-bearing: NBCSportsVPlayer MUST precede NBCSports or
//    nbcsports.com/vplayer/... URLs dispatch to NBCSports. The other
//    hosts are disjoint, so upstream file order is otherwise safe
//    (see register_nbc_extractors). NBCNews/NBCStations patterns are
//    keep them after any more specific extractor for the same hosts
//    if one is ever added (none exists in the tree today).
//  - (?x) in NBCNewsIE's pattern is flattened (PyRegex rejects (?x)).
//  - Null-valued keys Python would emit are dropped (description,
//    thumbnail, duration, timestamp, channel_id, uploader, is_live
//    when unknown, format width/height/tbr, _old_archive_ids when
//    absent); 'formats'/'subtitles' are always present where
//    upstream sets them. Python KeyError paths become ExtractorError
//    or empty-object handling instead of crashing.
//  - Pagination/comments: nbc.py has neither; nothing eager needed.
//  - Fetcher has no HTTP status/method: NBCStations' live HEAD check
//    is a plain injected fetch; failure -> UserNotLive, as upstream.
//  - report_drm/raise_no_formats honour ignore_no_formats_error /
//    wait_for_video params (warn + continue), as upstream.


// Placeholder for every AdobePass software statement / MVPD auth
// token (see header). Deliberately not a real credential: real
// token endpoints will reject it.
const char* kNbc36PlaceholderSoftwareStatement =
    "PLACEHOLDER_ADOBEPASS_SOFTWARE_STATEMENT";
const char* kNbc36PlaceholderMvpdAuth = "PLACEHOLDER_ADOBEPASS_AUTH";

// ---- small Value helpers (nbc36_-prefixed) ----

const Value* nbc36_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> nbc36_str(const Value& v,
                                     const std::string& key) {
    const Value* f = nbc36_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python dict.get(key) used as a string even when numeric (pids).
std::optional<std::string> nbc36_str_or_num(const Value& v,
                                            const std::string& key) {
    const Value* f = nbc36_get(v, key);
    if (!f) return std::nullopt;
    return str_or_none(*f);
}
bool nbc36_truthy(const Value& v, const std::string& key) {
    const Value* f = nbc36_get(v, key);
    return f && f->truthy();
}
const Value* nbc36_path(const Value& v,
                        const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = nbc36_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
std::optional<std::string> nbc36_path_str(
    const Value& v, const std::vector<std::string>& keys) {
    const Value* f = nbc36_path(v, keys);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
void nbc36_set_str(Value& out, const std::string& key,
                   const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void nbc36_set_ll(Value& out, const std::string& key,
                  const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
void nbc36_set_double(Value& out, const std::string& key,
                      const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
bool nbc36_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string nbc36_replace_all(std::string s, const std::string& from,
                              const std::string& to) {
    if (from.empty()) return s;
    size_t p = 0;
    while ((p = s.find(from, p)) != std::string::npos) {
        s.replace(p, from.size(), to);
        p += to.size();
    }
    return s;
}
// Python parse_duration on a JSON value (string or number; the C++
// parse_duration(Value) overload only handles strings).
std::optional<double> nbc36_duration(const Value* v) {
    if (!v) return std::nullopt;
    if (v->is_number()) return v->as_number();
    return parse_duration(*v);
}
// First regex group (1-based index or named), fatal or not.
std::optional<std::string> nbc36_rx_group(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::string& text, const std::string& name,
    const std::string& group, bool fatal = true) {
    SearchOpts opts;
    opts.fatal = fatal;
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
std::string nbc36_rx_fatal(ExtractContext& ctx,
                           const std::vector<std::string>& patterns,
                           const std::string& text,
                           const std::string& name,
                           const std::string& group = "1") {
    auto hit = nbc36_rx_group(ctx, patterns, text, name, group, false);
    if (!hit) throw RegexNotFoundError("Unable to extract " + name);
    return *hit;
}
// Python base64.b64encode(s.encode()).decode()
std::string nbc36_b64encode(const std::string& s) {
    static const char* kTable =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    for (size_t i = 0; i < s.size(); i += 3) {
        unsigned int n = static_cast<unsigned char>(s[i]) << 16;
        int rem = static_cast<int>(s.size() - i);
        if (rem > 1) n |= static_cast<unsigned char>(s[i + 1]) << 8;
        if (rem > 2) n |= static_cast<unsigned char>(s[i + 2]);
        out += kTable[(n >> 18) & 63];
        out += kTable[(n >> 12) & 63];
        out += rem > 1 ? kTable[(n >> 6) & 63] : '=';
        out += rem > 2 ? kTable[n & 63] : '=';
    }
    return out;
}
bool nbc36_param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* v = nbc36_get(ctx.params, key);
    return v && v->truthy();
}
// Python raise_no_formats(msg, expected=True, video_id).
void nbc36_raise_no_formats(ExtractContext& ctx, const std::string& msg,
                            const std::string& video_id) {
    if (nbc36_param_truthy(ctx, "ignore_no_formats_error") ||
        nbc36_param_truthy(ctx, "wait_for_video")) {
        if (ctx.warn) ctx.warn(msg);
        return;
    }
    throw ExtractorError(msg, true, "", video_id);
}
// Python report_drm(video_id).
void nbc36_report_drm(ExtractContext& ctx, const std::string& video_id) {
    nbc36_raise_no_formats(ctx, "This video is DRM protected", video_id);
}
// Python make_archive_id(ie_key, video_id): lowercased ie_key + space.
std::string nbc36_archive_id(const std::string& ie_key,
                             const std::string& video_id) {
    std::string key = ie_key;
    for (char& c : key)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return key + " " + video_id;
}
Value nbc36_formats_array(const std::vector<Value>& formats) {
    Value out = Value::array({});
    for (const auto& f : formats) out.as_array().push_back(f);
    return out;
}

// ---- AdobePassIE stub (adobepass.py; no base in tree, see header) ----

// Python AdobePassIE._get_mvpd_resource: pure RSS/XML string build.
// ElementTree escapes text nodes; escape_html covers & < > here
// (quotes in text nodes are not escaped by ElementTree either way
// that matters for the token endpoint).
std::string nbc36_mvpd_resource(const std::string& provider_id,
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
// Python AdobePassIE._extract_mvpd_auth: STUB. Upstream runs the
// MSO login redirect/form flow with the user's ap_mso credentials
// and returns a media token; none of that machinery (login,
// cookies, credentials) exists here. Returns a placeholder so the
// caller's tokenization request is still attempted and fails there
// on a real service. Arguments are kept to mirror upstream call
// sites (and to make a future real port a drop-in).
std::string nbc36_mvpd_auth(ExtractContext& /*ctx*/,
                            const std::string& /*url*/,
                            const std::string& /*video_id*/,
                            const std::string& /*requestor_id*/,
                            const std::string& /*resource*/,
                            const std::string& /*software_statement*/) {
    return kNbc36PlaceholderMvpdAuth;
}

// ---- theplatform.py bits (reimplemented; group23 copy is file-local) ----

// Python ThePlatformBaseIE._download_theplatform_metadata.
Value nbc36_theplatform_metadata(ExtractContext& ctx,
                                 const std::string& tp_path,
                                 const std::string& video_id,
                                 bool fatal = true) {
    auto data = download_json(
        ctx.fetch, "https://link.theplatform.com/s/" + tp_path, video_id,
        std::nullopt, fatal, std::nullopt, {}, {{"format", "preview"}});
    return data ? *data : Value::object({});
}
// Python re.split(r'[;,]\s?', x) with empty parts filtered by caller.
std::vector<std::string> nbc36_split_keywords(const std::string& s) {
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
Value nbc36_parse_theplatform_metadata(const Value& tp) {
    Value info = Value::object({});
    if (!tp.is_object()) return info;
    auto set_str = [&](const std::string& key, const std::string& field) {
        if (auto v = nbc36_str(tp, field)) info.set(key, Value(*v));
    };
    set_str("title", "title");
    set_str("episode", "title");
    set_str("description", "description");
    if (auto t = nbc36_str(tp, "defaultThumbnailUrl")) {
        if (auto ok = url_or_none(*t)) info.set("thumbnail", Value(*ok));
    }
    if (const Value* d = nbc36_get(tp, "duration")) {
        if (auto v = float_or_none(*d, 1000))
            info.set("duration", Value(*v));
    }
    if (const Value* d = nbc36_get(tp, "pubDate")) {
        if (auto v = float_or_none(*d, 1000))
            info.set("timestamp", Value(*v));
    }
    set_str("uploader", "billingCode");
    if (auto a = nbc36_str(tp, "author"); a && !a->empty())
        info.set("creators", Value::array({Value(*a)}));
    if (const Value* cats = nbc36_get(tp, "categories");
        cats && cats->is_array()) {
        Value out = Value::array({});
        for (const auto& c : cats->as_array()) {
            if (!c.is_object()) continue;
            auto label = nbc36_str(c, "label");
            // Upstream: label in ['category', None].
            if (label && *label != "category") continue;
            if (auto n = nbc36_str(c, "name"); n && !n->empty())
                out.as_array().push_back(Value(*n));
        }
        if (!out.as_array().empty()) info.set("categories", out);
    }
    if (auto kw = nbc36_str(tp, "keywords"); kw && !kw->empty()) {
        Value tags = Value::array({});
        for (auto& p : nbc36_split_keywords(*kw))
            tags.as_array().push_back(Value(p));
        if (!tags.as_array().empty()) info.set("tags", tags);
    }
    if (const Value* ratings = nbc36_get(tp, "ratings");
        ratings && ratings->is_array()) {
        for (const auto& r : ratings->as_array()) {
            if (!r.is_object()) continue;
            const Value* rating = nbc36_get(r, "rating");
            if (!rating) continue;
            if (auto al = parse_age_limit(*rating)) {
                info.set("age_limit",
                         Value(static_cast<double>(*al)));
                break;
            }
        }
    }
    // site_specific_filter: truthy values whose key ends with
    // '$<field>' (first match in object order, as upstream traverse).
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
    if (const Value* v = site_field({"seasonNumber"})) {
        if (auto n = int_or_none(*v))
            info.set("season_number", Value(static_cast<double>(*n)));
    }
    if (const Value* v = site_field({"episodeNumber", "airOrder"})) {
        if (auto n = int_or_none(*v))
            info.set("episode_number", Value(static_cast<double>(*n)));
    }
    if (const Value* v =
            site_field({"show", "seriesTitle", "seriesShortTitle"})) {
        // Upstream (None, ...): the value itself, or list elements.
        if (v->is_string() && !v->as_string().empty())
            info.set("series", Value(v->as_string()));
        else if (v->is_array()) {
            for (const auto& e : v->as_array()) {
                if (e.is_string() && !e.as_string().empty()) {
                    info.set("series", Value(e.as_string()));
                    break;
                }
            }
        }
    }
    if (const Value* v = site_field({"region"}); v && v->is_string())
        info.set("location", Value(v->as_string()));
    if (const Value* v = site_field({"programmingType", "type"});
        v && v->is_string())
        info.set("media_type", Value(v->as_string()));
    if (const Value* chapters = nbc36_get(tp, "chapters");
        chapters && chapters->is_array()) {
        Value out = Value::array({});
        for (const auto& c : chapters->as_array()) {
            if (!c.is_object()) continue;
            Value e = Value::object({});
            if (const Value* s = nbc36_get(c, "startTime")) {
                if (auto v = float_or_none(*s, 1000))
                    e.set("start_time", Value(*v));
            }
            if (const Value* en = nbc36_get(c, "endTime")) {
                if (auto v = float_or_none(*en, 1000))
                    e.set("end_time", Value(*v));
            }
            out.as_array().push_back(e);
        }
        // Ignore pointless single chapters spanning the whole video.
        bool keep = out.as_array().size() > 1;
        if (!keep && !out.as_array().empty()) {
            const Value* en = nbc36_get(out.as_array()[0], "end_time");
            keep = en && en->truthy();
        }
        if (keep) info.set("chapters", out);
    }
    Value subs = Value::object({});
    if (const Value* caps = nbc36_get(tp, "captions");
        caps && caps->is_array()) {
        for (const auto& cap : caps->as_array()) {
            if (!cap.is_object()) continue;
            auto src = nbc36_str(cap, "src");
            if (!src || !url_or_none(*src)) continue;
            std::string lang = nbc36_str(cap, "lang").value_or("en");
            if (lang.empty()) lang = "en";
            Value* arr = subs.find(lang);
            if (!arr) {
                subs.set(lang, Value::array({}));
                arr = subs.find(lang);
            }
            Value e = Value::object({{"url", Value(*src)}});
            // Upstream emits ext=None when unknown; dropped here.
            if (auto ext = mimetype2ext(nbc36_str(cap, "type")))
                e.set("ext", Value(*ext));
            arr->as_array().push_back(e);
        }
    }
    info.set("subtitles", subs);
    return info;
}

// Recursive SMIL element search by local name (namespace-agnostic;
// upstream uses //{default_ns}video etc. — real theplatform SMIL is
// namespaced, canned/plain SMIL is not; both are accepted here).
void nbc36_smil_collect(const XmlNode& node, const std::string& local,
                        std::vector<const XmlNode*>& out) {
    for (const auto& c : node.children) {
        if (c.local == local) out.push_back(&c);
        nbc36_smil_collect(c, local, out);
    }
}
std::vector<const XmlNode*> nbc36_smil_find_all(const XmlNode& root,
                                                const std::string& local) {
    std::vector<const XmlNode*> out;
    if (root.local == local) out.push_back(&root);
    nbc36_smil_collect(root, local, out);
    return out;
}

// ---- NBCUniversalBaseIE (plain struct, not registered) ----

struct NBCUniversalBase {
    // Python _GEO_COUNTRIES / _GEO_BYPASS=False (geo headers not
    // sent: no cookie/geo support in the injected fetcher).
    static std::vector<std::string> geo_countries() { return {"US"}; }

    // Python _download_nbcu_smil_and_extract_m3u8_url.
    static std::string download_nbcu_smil_and_extract_m3u8_url(
        ExtractContext& ctx, const std::string& tp_path,
        const std::string& video_id,
        const std::map<std::string, std::string>& query) {
        std::map<std::string, std::string> q = query;
        q["format"] = "SMIL";  // XXX: not "formats"
        q["manifest"] = "m3u";
        q["switch"] = "HLSServiceSecure";
        std::string url = "https://link.theplatform.com/s/" + tp_path;
        char sep = '?';
        for (const auto& kv : q) {
            url += sep + url_quote(kv.first, "") + "=" +
                   url_quote(kv.second, "");
            sep = '&';
        }
        auto doc = download_xml_doc(ctx.fetch, url, video_id, true,
                                    false, ctx.shared_manifest_budget(), ctx.warn);
        if (!doc)
            throw ExtractorError("Failed to download SMIL manifest",
                                 false, "", video_id);
        for (const XmlNode* video :
             nbc36_smil_find_all(doc->first, "video")) {
            auto src = video->attr("src");
            if (src && determine_ext(*src) == "m3u8") return *src;
        }
        std::optional<std::string> exc;
        for (const XmlNode* param :
             nbc36_smil_find_all(doc->first, "param")) {
            auto name = param->attr("name");
            if (name && *name == "exception") {
                exc = param->attr("value");
                break;
            }
        }
        if (exc && *exc == "GeoLocationBlocked") {
            throw GeoRestrictedError(
                "This video is not available from your location due "
                "to geo restriction",
                geo_countries());
        }
        std::optional<std::string> abstract;
        for (const XmlNode* ref : nbc36_smil_find_all(doc->first, "ref")) {
            abstract = ref->attr("abstract");
            if (abstract) break;
        }
        throw ExtractorError(
            abstract.value_or("Unable to extract m3u8 URL from SMIL"),
            exc && *exc == "Expired", "", video_id);
    }

    // Python _extract_nbcu_formats_and_subtitles.
    static std::pair<std::vector<Value>, Value>
    extract_nbcu_formats_and_subtitles(
        ExtractContext& ctx, const std::string& tp_path,
        const std::string& video_id,
        std::map<std::string, std::string> query) {
        // formats='mpeg4' returns a working m3u8 or a template for
        // non-DRM HLS; 'm3u+none,mpeg4' may return DRM HLS with the
        // "folders" needed for the non-DRM template.
        query["formats"] = "m3u+none,mpeg4";
        std::string orig_m3u8_url =
            download_nbcu_smil_and_extract_m3u8_url(ctx, tp_path,
                                                    video_id, query);
        std::string m3u8_url = orig_m3u8_url;
        // Python _M3U8_RE, fullmatch.
        static const std::regex kM3u8Re(
            R"(https?://[^/?#]+/prod/[\w-]+/([^?#]+/)cmaf/mpeg_(?:cbcs|cenc)\w*/master_cmaf\w*\.m3u8)");
        std::smatch m;
        if (std::regex_match(m3u8_url, m, kM3u8Re)) {
            query["formats"] = "mpeg4";
            std::string tmpl = download_nbcu_smil_and_extract_m3u8_url(
                ctx, tp_path, video_id, query);
            // e.g. https://vod-.../prod/video/{folders}master_hls.m3u8
            // Python str.format(folders=...) would also choke on any
            // other {...} in the template; only {folders} is
            // substituted here.
            m3u8_url = nbc36_replace_all(tmpl, "{folders}", m[1].str());
        }
        if (nbc36_contains(m3u8_url, "/mpeg_cenc") ||
            nbc36_contains(m3u8_url, "/mpeg_cbcs")) {
            nbc36_report_drm(ctx, video_id);
        }
        M3u8Opts opts;
        opts.ext = "mp4";
        opts.m3u8_id = "hls";
        opts.fatal = false;
        auto res = ctx.m3u8_formats_and_subtitles(m3u8_url, video_id,
                                                  opts);
        if (res.first.empty() && m3u8_url != orig_m3u8_url) {
            auto orig = ctx.m3u8_formats_and_subtitles(orig_m3u8_url,
                                                       video_id, opts);
            std::vector<Value> kept;
            for (const auto& f : orig.first) {
                const Value* drm = nbc36_get(f, "has_drm");
                if (!drm || !drm->truthy()) kept.push_back(f);
            }
            if (!orig.first.empty() && kept.empty())
                nbc36_report_drm(ctx, video_id);
            res.first = kept;
            res.second = orig.second;
        }
        return res;
    }

    // Python _extract_nbcu_video (BravoTV/Syfy; NBCIE has its own
    // GraphQL path in group23 and does not use this).
    static Value extract_nbcu_video(ExtractContext& ctx,
                                    const std::string& url,
                                    const std::string& display_id,
                                    const std::optional<std::string>&
                                        old_ie_key = std::nullopt) {
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", display_id);
        Value settings = search_json(
            R"RE(<script[^>]+data-drupal-selector="drupal-settings-json"[^>]*>)RE",
            *webpage, "settings", display_id);
        std::map<std::string, std::string> query;
        std::string account_pid, account_id, video_id;
        Value metadata = Value::object({});
        Value tve = extract_attributes(
            get_element_html_by_class("tve-video-deck-app", *webpage)
                .value_or(""));
        if (tve.is_object() && !tve.as_object().empty()) {
            account_pid =
                nbc36_str(tve, "data-mpx-media-account-pid")
                    .value_or(nbc36_str(tve, "data-mpx-account-pid")
                                  .value_or(""));
            account_id =
                nbc36_str(tve, "data-mpx-media-account-id").value_or("");
            auto parsed = parse_json_ie(
                nbc36_str(tve, "data-normalized-video").value_or(""),
                display_id,
                [](const std::string& s) { return unescape_html(s); },
                false, "", false, ctx.warn);
            if (parsed && parsed->is_object()) metadata = *parsed;
            video_id = nbc36_str(tve, "data-guid")
                           .value_or(nbc36_str(metadata, "guid")
                                         .value_or(""));
            if (nbc36_str(tve, "data-entitlement").value_or("") ==
                "auth") {
                // AdobePass branch: requestor/resource/software
                // statement come from the page settings (not
                // hardcoded); the MVPD auth itself is the stub.
                const Value* auth = nbc36_get(settings, "tve_adobe_auth");
                Value auth_obj =
                    auth && auth->is_object() ? *auth : Value::object({});
                std::string release_pid =
                    nbc36_str(tve, "data-release-pid").value_or("");
                std::string resource = nbc36_mvpd_resource(
                    nbc36_str(tve, "data-adobe-pass-resource-id")
                        .value_or(nbc36_str(auth_obj,
                                            "adobePassResourceId")
                                      .value_or("")),
                    nbc36_str(tve, "data-title").value_or(""),
                    release_pid,
                    nbc36_str(tve, "data-rating").value_or(""));
                query["auth"] = nbc36_mvpd_auth(
                    ctx, url, release_pid,
                    nbc36_str(auth_obj, "adobePassRequestorId")
                        .value_or(""),
                    resource,
                    nbc36_str(auth_obj, "adobePassSoftwareStatement")
                        .value_or(kNbc36PlaceholderSoftwareStatement));
            }
        } else {
            // ls_playlist: first entry with a truthy defaultGuid
            // (upstream traverse require('LS playlist')).
            const Value* ls = nbc36_get(settings, "ls_playlist");
            const Value* ls_playlist = nullptr;
            if (ls && ls->is_array()) {
                for (const auto& e : ls->as_array()) {
                    if (e.is_object() && nbc36_truthy(e, "defaultGuid")) {
                        ls_playlist = &e;
                        break;
                    }
                }
            }
            if (!ls_playlist)
                throw ExtractorError("Unable to extract LS playlist",
                                     false, "", display_id);
            video_id =
                nbc36_str_or_num(*ls_playlist, "defaultGuid").value_or("");
            account_pid =
                nbc36_str(*ls_playlist, "mpxMediaAccountPid")
                    .value_or(nbc36_str(*ls_playlist, "mpxAccountPid")
                                  .value_or(""));
            account_id =
                nbc36_str_or_num(*ls_playlist, "mpxMediaAccountId")
                    .value_or("");
            if (const Value* videos = nbc36_get(*ls_playlist, "videos");
                videos && videos->is_array()) {
                for (const auto& v : videos->as_array()) {
                    if (v.is_object() &&
                        nbc36_str_or_num(v, "guid").value_or("") ==
                            video_id) {
                        metadata = v.deep_copy();
                        break;
                    }
                }
            }
        }
        if (video_id.empty() || account_pid.empty() ||
            account_id.empty())
            throw ExtractorError(
                "Unable to extract theplatform account/video id",
                false, "", display_id);
        std::string tp_path = account_pid + "/media/guid/" + account_id +
                              "/" + video_id;
        auto fmts_subs = extract_nbcu_formats_and_subtitles(
            ctx, tp_path, video_id, query);
        Value tp_metadata =
            nbc36_theplatform_metadata(ctx, tp_path, video_id, false);
        Value parsed_info = nbc36_parse_theplatform_metadata(tp_metadata);
        Value subtitles = fmts_subs.second;
        if (const Value* tp_subs = nbc36_get(parsed_info, "subtitles"))
            subtitles = merge_subtitles({*tp_subs}, subtitles);
        // {**parsed_info, **metadata traverse, id, display_id, ...}
        Value out = parsed_info;
        nbc36_set_str(out, "title", nbc36_str(metadata, "title"));
        nbc36_set_str(out, "description",
                      nbc36_str(metadata, "description"));
        if (const Value* d = nbc36_get(metadata, "durationInSeconds"))
            nbc36_set_ll(out, "duration", int_or_none(*d));
        if (auto air = nbc36_str(metadata, "airDate"))
            nbc36_set_ll(out, "timestamp", parse_iso8601(*air));
        if (auto thumb = nbc36_str(metadata, "thumbnailUrl")) {
            if (auto ok = url_or_none(*thumb))
                out.set("thumbnail", Value(*ok));
        }
        if (const Value* n = nbc36_get(metadata, "seasonNumber"))
            nbc36_set_ll(out, "season_number", int_or_none(*n));
        if (const Value* n = nbc36_get(metadata, "episodeNumber"))
            nbc36_set_ll(out, "episode_number", int_or_none(*n));
        nbc36_set_str(out, "episode",
                      nbc36_str(metadata, "episodeTitle"));
        nbc36_set_str(out, "series", nbc36_str(metadata, "show"));
        out.set("id", Value(video_id));
        out.set("display_id", Value(display_id));
        out.set("formats", nbc36_formats_array(fmts_subs.first));
        out.set("subtitles", subtitles);
        if (old_ie_key) {
            out.set("_old_archive_ids",
                    Value::array({Value(nbc36_archive_id(*old_ie_key,
                                                         video_id))}));
        }
        return out;
    }
};

// ---- NBCSportsVPlayerIE (_WORKING=False) ----
// Deviation: _EMBED_REGEX not ported (no embed machinery); the
// pattern itself is reused by NBCSportsIE below, as upstream.
class NBCSportsVPlayerIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NBCSportsVPlayer"; }
    bool working() const override { return false; }
    std::string valid_url() const override {
        return R"RE(https?://(?:vplayer\.nbcsports\.com|(?:www\.)?nbcsports\.com/vplayer)/(?:[^/]+/)+(?P<id>[0-9a-zA-Z_]+))RE";
    }
    // Python _extract_url(webpage) via _EMBED_REGEX, used by
    // NBCSportsIE. Returns nullopt when no embed is present.
    static std::optional<std::string> extract_embed_url(
        ExtractContext& ctx, const std::string& webpage) {
        return nbc36_rx_group(
            ctx,
            {R"RE((?:iframe[^>]+|var video|div[^>]+data-(?:mpx-)?)[sS]rc\s?=\s?"(?P<url>https?://(?:vplayer\.nbcsports\.com|(?:www\.)?nbcsports\.com/vplayer)/[^"]+))RE"},
            webpage, "vplayer url", "url", false);
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        // Python _html_search_regex (clean_html is a no-op on a URL).
        std::string theplatform_url = nbc36_rx_fatal(
            ctx, {R"RE(tp:releaseUrl="(.+?)")RE"}, *webpage, "url");
        return url_result(theplatform_url, std::string("ThePlatform"));
    }
};

// ---- NBCSportsIE (_WORKING=False) ----
// Deviation: upstream (?!vplayer/) negative lookahead dropped
// (PyRegex has no lookaround); NBCSportsVPlayerIE must be registered
// before this class (see register_nbc_extractors).
class NBCSportsIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NBCSports"; }
    bool working() const override { return false; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?nbcsports\.com//?(?:[^/]+/)+(?P<id>[0-9a-z-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        auto vplayer_url =
            NBCSportsVPlayerIE::extract_embed_url(ctx, *webpage);
        if (!vplayer_url)
            throw RegexNotFoundError("Unable to extract vplayer url");
        return url_result(*vplayer_url,
                          std::string("NBCSportsVPlayer"));
    }
};

// ---- NBCSportsStreamIE (AdobePassIE, _WORKING=False) ----
// Deviation: AdobePass MVPD auth stubbed (placeholder token +
// placeholder software statement; upstream's literal software-
// statement JWT is NOT transcribed). The playmaker tokenization
// POST is still made with the placeholder, so real locked streams
// fail there. Note upstream tokenizes video_source['sourceUrl']
// directly even when another *Url field won the selection loop;
// that quirk is preserved (missing sourceUrl -> ExtractorError
// instead of Python KeyError).
class NBCSportsStreamIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NBCSportsStream"; }
    bool working() const override { return false; }
    std::string valid_url() const override {
        return R"RE(https?://stream\.nbcsports\.com/.+?\bpid=(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto live_source = ctx.json(
            "http://stream.nbcsports.com/data/live_sources_" + video_id +
                ".json",
            video_id);
        if (!live_source || !live_source->is_object())
            throw ExtractorError("Unable to download live source data",
                                 false, "", video_id);
        const Value* sources = nbc36_get(*live_source, "videoSources");
        if (!sources || !sources->is_array() ||
            sources->as_array().empty() ||
            !sources->as_array()[0].is_object())
            throw ExtractorError("Unable to extract video source",
                                 false, "", video_id);
        const Value& video_source = sources->as_array()[0];
        std::string title =
            nbc36_str(video_source, "title").value_or("");
        std::optional<std::string> source_url;
        for (const char* k : {"source", "msl4source", "iossource",
                              "hlsv4"}) {
            std::string sk = std::string(k) + "Url";
            source_url = nbc36_str(video_source, sk);
            if (!source_url || source_url->empty())
                source_url = nbc36_str(video_source, sk + "Alt");
            if (source_url && !source_url->empty()) break;
            source_url = std::nullopt;
        }
        if (!source_url)
            source_url = nbc36_str(video_source, "ottStreamUrl");
        bool is_live =
            nbc36_str(video_source, "type").value_or("") == "live" ||
            nbc36_str(video_source, "status").value_or("") == "Live";
        std::string resource =
            nbc36_mvpd_resource("nbcsports", title, video_id, "");
        std::string token = nbc36_mvpd_auth(
            ctx, url, video_id, "nbcsports", resource,
            kNbc36PlaceholderSoftwareStatement);
        auto raw_source_url = nbc36_str(video_source, "sourceUrl");
        if (!raw_source_url)
            throw ExtractorError("Unable to extract sourceUrl", false,
                                 "", video_id);
        Value body = Value::object({
            {"requestorId", Value("nbcsports")},
            {"pid", Value(video_id)},
            {"application", Value("NBCSports")},
            {"version", Value("v1")},
            {"platform", Value("desktop")},
            {"cdn", Value("akamai")},
            {"url", Value(*raw_source_url)},
            {"token", Value(nbc36_b64encode(token))},
            {"resourceId", Value(nbc36_b64encode(resource))},
        });
        auto tokenized = download_json(
            ctx.fetch, "https://token.playmakerservices.com/cdn",
            video_id, std::nullopt, true, body.dump());
        auto tokenized_url =
            tokenized ? nbc36_str(*tokenized, "tokenizedUrl")
                      : std::nullopt;
        if (!tokenized_url)
            throw ExtractorError("Unable to extract tokenizedUrl",
                                 false, "", video_id);
        M3u8Opts opts;
        opts.ext = "mp4";
        auto formats = ctx.m3u8_formats(*tokenized_url, video_id, opts);
        Value out = Value::object({
            {"id", Value(video_id)},
            {"title", Value(title)},
            {"formats", nbc36_formats_array(formats)},
            {"is_live", Value(is_live)},
        });
        nbc36_set_str(out, "description",
                      nbc36_str(*live_source, "description"));
        return out;
    }
};

// ---- NBCNewsIE (ThePlatformIE upstream; no theplatform use in
// _real_extract itself) ----
// Deviations: (?x) flattened; _EMBED_REGEX not ported. The pattern
// is greedy on nbcnews/today/msnbc hosts exactly as upstream (id is
// the last path segment, or the part after the last '-' in it).
class NBCNewsIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NBCNews"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?(?:nbcnews|today|msnbc)\.com/([^/]+/)*(?:.*-)?(?P<id>[^/?]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        Value nextjs = search_nextjs_data(*webpage, video_id, true,
                                          std::nullopt, ctx.warn);
        const Value* initial = nbc36_path(
            nextjs, {"props", "initialState"});
        if (!initial || !initial->is_object())
            throw ExtractorError("Unable to extract Next.js data",
                                 false, "", video_id);
        const Value* video_data =
            nbc36_path(*initial, {"video", "current"});
        if (!video_data || !video_data->is_object()) {
            const Value* content =
                nbc36_path(*initial, {"article", "content"});
            video_data = nullptr;
            if (content && content->is_array() &&
                !content->as_array().empty()) {
                video_data = nbc36_path(
                    content->as_array()[0], {"primaryMedia", "video"});
            }
        }
        if (!video_data || !video_data->is_object())
            throw ExtractorError("Unable to extract video data", false,
                                 "", video_id);
        std::string title =
            nbc36_path_str(*video_data, {"headline", "primary"})
                .value_or("");
        if (title.empty())
            throw ExtractorError("Unable to extract title", false, "",
                                 video_id);
        std::vector<Value> formats;
        if (const Value* assets = nbc36_get(*video_data, "videoAssets");
            assets && assets->is_array()) {
            for (const auto& va : assets->as_array()) {
                if (!va.is_object()) continue;
                auto public_url = nbc36_str(va, "publicUrl");
                if (!public_url || public_url->empty()) continue;
                if (nbc36_contains(*public_url,
                                   "://link.theplatform.com/")) {
                    *public_url = update_url_query(
                        *public_url, {{"format", {"redirect"}}});
                }
                auto format_id = nbc36_str(va, "format");
                if (format_id && *format_id == "M3U") {
                    M3u8Opts opts;
                    opts.ext = "mp4";
                    opts.entry_protocol = "m3u8_native";
                    opts.m3u8_id = "M3U";
                    opts.fatal = false;
                    auto fmts = ctx.m3u8_formats(*public_url, video_id,
                                                 opts);
                    formats.insert(formats.end(), fmts.begin(),
                                   fmts.end());
                    continue;
                }
                std::optional<long long> tbr;
                if (const Value* b = nbc36_get(va, "bitrate"))
                    tbr = int_or_none(*b, 1000);
                Value f = Value::object({
                    {"url", Value(*public_url)},
                    {"ext", Value("mp4")},
                });
                // Python join_nonempty(format_id, tbr) with '-'.
                std::string fid = join_nonempty(
                    {format_id,
                     tbr ? std::optional<std::string>(
                               std::to_string(*tbr))
                         : std::nullopt});
                if (!fid.empty()) f.set("format_id", Value(fid));
                if (const Value* w = nbc36_get(va, "width"))
                    nbc36_set_ll(f, "width", int_or_none(*w));
                if (const Value* h = nbc36_get(va, "height"))
                    nbc36_set_ll(f, "height", int_or_none(*h));
                nbc36_set_ll(f, "tbr", tbr);
                formats.push_back(f);
            }
        }
        Value subtitles = Value::object({});
        if (const Value* cc = nbc36_get(*video_data, "closedCaptioning");
            cc && cc->is_object()) {
            Value en = Value::array({});
            for (const auto& kv : cc->as_object()) {
                if (kv.second.is_string() &&
                    !kv.second.as_string().empty()) {
                    en.as_array().push_back(Value::object(
                        {{"url", Value(kv.second.as_string())}}));
                }
            }
            if (!en.as_array().empty()) subtitles.set("en", en);
        }
        Value out = Value::object({
            {"id", Value(video_id)},
            {"title", Value(title)},
            {"formats", nbc36_formats_array(formats)},
            {"subtitles", subtitles},
        });
        nbc36_set_str(out, "description",
                      nbc36_path_str(*video_data,
                                     {"description", "primary"}));
        nbc36_set_str(out, "thumbnail",
                      nbc36_path_str(*video_data,
                                     {"primaryImage", "url", "primary"}));
        nbc36_set_double(out, "duration",
                         nbc36_duration(nbc36_get(*video_data,
                                                  "duration")));
        if (auto published = nbc36_str(*video_data, "datePublished"))
            nbc36_set_ll(out, "timestamp",
                         unified_timestamp(*published));
        return out;
    }
};

// ---- NBCOlympicsIE (IE_NAME='nbcolympics') ----
// Deviation: the embedUrl fallback pattern's backreferences
// (["'])...\1...\2 are dropped (PyRegex); mismatched quotes are
// accepted and the value stops at the first quote instead of
// upstream's greedy .+ to the last quote on the line.
class NBCOlympicsIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "nbcolympics"; }
    std::string valid_url() const override {
        return R"RE(https?://www\.nbcolympics\.com/videos?/(?P<id>[0-9a-z-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string display_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", display_id);
        std::optional<std::string> theplatform_url;
        auto drupal_json = nbc36_rx_group(
            ctx,
            {R"RE(jQuery\.extend\(Drupal\.settings\s*,\s*({.+?})\);)RE"},
            *webpage, "drupal settings", "1", false);
        if (drupal_json) {
            auto drupal = parse_json_ie(*drupal_json, display_id,
                                        nullptr, false, "", false,
                                        ctx.warn);
            if (drupal) {
                if (auto iframe = nbc36_path_str(
                        *drupal, {"vod", "iframe_url"})) {
                    theplatform_url = nbc36_replace_all(
                        *iframe, "vplayer.nbcolympics.com",
                        "player.theplatform.com");
                }
            }
        }
        if (!theplatform_url) {
            theplatform_url = nbc36_rx_group(
                ctx,
                {R"RE(["']embedUrl["']\s*:\s*["']([^"']+)["'])RE"},
                *webpage, "embedding URL", "1", false);
        }
        if (!theplatform_url)
            throw RegexNotFoundError("Unable to extract embedding URL");
        // Python url_transparent result with display_id.
        Value extra = Value::object(
            {{"display_id", Value(display_id)}});
        return url_result(*theplatform_url, std::string("ThePlatform"),
                          std::nullopt, std::nullopt, true, extra);
    }
};

// ---- NBCOlympicsStreamIE (AdobePassIE, _WORKING=False,
// IE_NAME='nbcolympics:stream') ----
// Deviation: AdobePass MVPD auth stubbed as in NBCSportsStreamIE;
// upstream passes None as the software statement (its XXX), here
// the placeholder constant. Only the cdnToken branch needs auth;
// plain streams work exactly as upstream. is_live is dropped when
// eventStatus is neither 'live' nor 'replay' (Python None).
class NBCOlympicsStreamIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "nbcolympics:stream";
    }
    bool working() const override { return false; }
    std::string valid_url() const override {
        return R"RE(https?://stream\.nbcolympics\.com/(?P<id>[0-9a-z-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string display_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", display_id);
        std::string pid = nbc36_rx_fatal(
            ctx, {R"RE(pid\s*=\s*(\d+);)RE"}, *webpage, "pid");
        auto event_resp = ctx.json(
            "http://stream.nbcolympics.com/data/event_config_" + pid +
                ".json",
            pid, true, "Downloading event config");
        const Value* event_config =
            event_resp ? nbc36_get(*event_resp, "eventConfig") : nullptr;
        if (!event_config || !event_config->is_object())
            throw ExtractorError("Unable to extract event config",
                                 false, "", pid);
        std::string title =
            nbc36_str(*event_config, "eventTitle").value_or("");
        std::optional<bool> is_live;
        auto status = nbc36_str(*event_config, "eventStatus");
        if (status && *status == "live") is_live = true;
        else if (status && *status == "replay") is_live = false;
        auto leap = ctx.json(
            "https://api-leap.nbcsports.com/feeds/assets/" + pid +
                "?application=NBCOlympics&platform=desktop&format="
                "nbc-player&env=staging",
            pid, true, "Downloading leap config");
        std::optional<std::string> source_url;
        if (leap) {
            const Value* vs = nbc36_get(*leap, "videoSources");
            if (vs && vs->is_array() && !vs->as_array().empty()) {
                const Value* primary = nbc36_path(
                    vs->as_array()[0], {"cdnSources", "primary"});
                if (primary && primary->is_array() &&
                    !primary->as_array().empty()) {
                    source_url = nbc36_str(primary->as_array()[0],
                                           "sourceUrl");
                }
            }
        }
        if (!source_url)
            throw ExtractorError("Unable to extract sourceUrl", false,
                                 "", pid);
        if (nbc36_truthy(*event_config, "cdnToken")) {
            // Python re.sub(r'[^\w\d ]+', '', eventTitle).
            std::string clean_title;
            for (unsigned char c : title) {
                if (std::isalnum(c) || c == '_' || c == ' ' ||
                    c >= 0x80)
                    clean_title += static_cast<char>(c);
            }
            std::string ap_resource = nbc36_mvpd_resource(
                nbc36_str(*event_config, "resourceId")
                    .value_or("NBCOlympics"),
                clean_title, pid,
                nbc36_str(*event_config, "ratingId")
                    .value_or("NO VALUE"));
            std::string media_token = nbc36_mvpd_auth(
                ctx, url, pid, "NBCOlympics", ap_resource,
                kNbc36PlaceholderSoftwareStatement);
            Value body = Value::object({
                {"application", Value("NBCSports")},
                {"authentication-type", Value("adobe-pass")},
                {"cdn", Value("akamai")},
                {"pid", Value(pid)},
                {"platform", Value("desktop")},
                {"requestorId", Value("NBCOlympics")},
                {"resourceId", Value(nbc36_b64encode(ap_resource))},
                {"token", Value(nbc36_b64encode(media_token))},
                {"url", Value(*source_url)},
                {"version", Value("v1")},
            });
            auto tokenized = download_json(
                ctx.fetch, "https://tokens.playmakerservices.com/", pid,
                "Retrieving tokenized URL", true, body.dump());
            std::optional<std::string> tokenized_url;
            if (tokenized) {
                const Value* akamai = nbc36_get(*tokenized, "akamai");
                if (akamai && akamai->is_array() &&
                    !akamai->as_array().empty())
                    tokenized_url =
                        nbc36_str(akamai->as_array()[0], "tokenizedUrl");
            }
            if (!tokenized_url)
                throw ExtractorError("Unable to extract tokenizedUrl",
                                     false, "", pid);
            source_url = tokenized_url;
        }
        M3u8Opts opts;
        opts.ext = "mp4";
        opts.live = is_live.value_or(false);
        auto formats = ctx.m3u8_formats(*source_url, pid, opts);
        for (auto& f : formats) {
            // -http_seekable requires ffmpeg 4.3+; upstream sets
            // this on every format.
            f.set("downloader_options",
                  Value::object({{"ffmpeg_args",
                                  Value::array({Value("-seekable"),
                                                Value("0"),
                                                Value("-http_seekable"),
                                                Value("0"),
                                                Value("-icy"),
                                                Value("0")})}}));
        }
        Value out = Value::object({
            {"id", Value(pid)},
            {"display_id", Value(display_id)},
            {"title", Value(title)},
            {"formats", nbc36_formats_array(formats)},
        });
        if (is_live) out.set("is_live", Value(*is_live));
        return out;
    }
};

// ---- NBCStationsIE ----
// Deviations: data-videos/data-meta are read as HTML attributes and
// unescaped+parsed directly instead of _search_json with an
// array-start pattern (equivalent for the escaped-JSON attribute
// form these pages use; a literal '"' inside the JSON would end
// the attribute in HTML anyway). The live HEAD check is a plain
// injected fetch (no method/status in the fetcher). SMIL subtitle
// parsing uses the shared parse_smil_subtitles with the SMIL
// namespace, as upstream _parse_smil_subtitles(smil, default_ns).
class NBCStationsIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "NBCStations"; }
    std::string valid_url() const override {
        // _DOMAIN_RE expanded (re.escape of the 16 station domains).
        return R"RE(https?://(?:www\.)?(?P<site>nbcbayarea|nbcboston|nbcchicago|nbcconnecticut|nbcdfw|nbclosangeles|nbcmiami|nbcnewyork|nbcphiladelphia|nbcsandiego|nbcwashington|necn|telemundo52|telemundoarizona|telemundochicago|telemundonuevainglaterra)\.com/(?:[^/?#]+/)*(?P<id>[^/?#]+)/?(?:$|[#?]))RE";
    }

private:
    // _RESOLUTIONS: height -> width.
    static std::optional<long long> resolution_width(
        const std::optional<std::string>& height) {
        if (!height) return std::nullopt;
        static const std::map<std::string, long long> kResolutions = {
            {"1080", 1920}, {"720", 1280}, {"540", 960},
            {"360", 640},   {"234", 416},
        };
        auto it = kResolutions.find(*height);
        if (it == kResolutions.end()) return std::nullopt;
        return it->second;
    }
    // attr="&quot;...&quot;" JSON attribute -> object ({} on any
    // failure, like upstream default={}).
    static Value attr_json(ExtractContext& ctx,
                           const std::string& webpage,
                           const std::string& attr,
                           const std::string& video_id) {
        std::string needle = attr + "=\"";
        size_t p = webpage.find(needle);
        if (p == std::string::npos) return Value::object({});
        size_t start = p + needle.size();
        size_t end = webpage.find('"', start);
        if (end == std::string::npos) return Value::object({});
        std::string raw = unescape_html(
            webpage.substr(start, end - start));
        auto parsed = parse_json_ie(raw, video_id, nullptr, false, "",
                                    false, ctx.warn);
        if (!parsed) return Value::object({});
        if (parsed->is_array()) {
            // data-videos="[{...}]": upstream _search_json returns
            // the first object.
            if (!parsed->as_array().empty() &&
                parsed->as_array()[0].is_object())
                return parsed->as_array()[0].deep_copy();
            return Value::object({});
        }
        return parsed->is_object() ? *parsed : Value::object({});
    }
    // traverse ((None, ('video','meta')), keys...) get_all=False:
    // top-level keys first, then video.meta keys.
    static std::optional<std::string> video_meta_str(
        const Value& video_data,
        const std::vector<std::string>& keys) {
        for (const auto& k : keys) {
            if (auto v = nbc36_str_or_num(video_data, k);
                v && !v->empty())
                return v;
        }
        const Value* meta = nbc36_path(video_data, {"video", "meta"});
        if (meta && meta->is_object()) {
            for (const auto& k : keys) {
                if (auto v = nbc36_str_or_num(*meta, k);
                    v && !v->empty())
                    return v;
            }
        }
        return std::nullopt;
    }

public:
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto m = match_valid_url(url);
        std::string channel =
            m.first.count("site") ? m.first.at("site") : "";
        std::string video_id = m.first.count("id") ? m.first.at("id") : "";
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        Value nbc_data = search_json(
            R"RE((?:<script>\s*var\s+nbc\s*=|Object\.assign\(nbc,))RE",
            *webpage, "NBC JSON data", video_id);
        std::string pdk_acct =
            nbc36_str(nbc_data, "pdkAcct").value_or("Yh1nAC");
        auto fw_ssid = nbc36_path_str(nbc_data, {"video", "fwSSID"});
        Value video_data =
            attr_json(ctx, *webpage, "data-videos", video_id);
        Value meta = attr_json(ctx, *webpage, "data-meta", video_id);
        for (const auto& kv : meta.as_object())
            video_data.set(kv.first, kv.second);
        if (video_data.as_object().empty())
            throw ExtractorError("No video metadata found in webpage",
                                 true, "", video_id);
        Value info = Value::object({});
        std::vector<Value> formats;
        bool is_live = false;
        if (const Value* live = nbc36_get(video_data,
                                          "mpx_is_livestream"))
            is_live = int_or_none(*live).value_or(0) == 1;
        std::map<std::string, std::string> query = {
            {"formats", "MPEG-DASH none,M3U none,MPEG-DASH none,"
                        "MPEG4,MP3"},
            {"format", "SMIL"},
            {"fwNetworkID",
             nbc36_path_str(nbc_data, {"video", "fwNetworkID"})
                 .value_or("382114")},
            {"pprofile", "ots_desktop_html"},
            {"sensitive", "false"},
            {"w", "1920"},
            {"h", "1080"},
            {"mode", is_live ? "LIVE" : "on-demand"},
            {"vpaid", "script"},
            {"schema", "2.0"},
            {"sdk", "PDK 6.1.3"},
        };
        if (fw_ssid) query["fwsitesection"] = *fw_ssid;
        std::optional<std::string> player_id;
        if (is_live) {
            player_id = video_meta_str(
                video_data,
                {"mpx_m3upid", "mpx_pid", "pid_streaming_web_medium"});
            info.set("title", Value(channel + " livestream"));
        } else {
            player_id = video_meta_str(
                video_data, {"pid_streaming_web_high", "mpx_pid"});
            std::optional<std::string> date_string =
                nbc36_str(video_data, "date_string");
            if (!date_string || date_string->empty())
                date_string = nbc36_str(video_data, "date_gmt");
            if (date_string && !date_string->empty()) {
                date_string = nbc36_rx_group(
                    ctx, {R"RE(datetime="([^"]+)")RE"}, *date_string,
                    "date string", "1", false);
            } else {
                for (const char* k : {"prop70", "eVar70", "eVar59"}) {
                    date_string = nbc36_path_str(
                        nbc_data, {"dataLayer", "adobe", k});
                    if (date_string && !date_string->empty()) break;
                    date_string = std::nullopt;
                }
            }
            if (auto video_url = video_meta_str(video_data,
                                                {"mp4_url"})) {
                auto ext = determine_ext(*video_url);
                auto height = nbc36_rx_group(
                    ctx, {R"RE(\d+-(\d+)p)RE"}, url_basename(*video_url),
                    "height", "1", false);
                Value f = Value::object({
                    {"url", Value(*video_url)},
                    {"format_id",
                     Value("http-" + ext.value_or("unknown_video"))},
                });
                if (ext) f.set("ext", Value(*ext));
                nbc36_set_ll(f, "width", resolution_width(height));
                nbc36_set_ll(f, "height",
                             height ? int_or_none(Value(*height))
                                    : std::nullopt);
                formats.push_back(f);
            }
            std::optional<std::string> title =
                nbc36_str(video_data, "title");
            if (!title || title->empty()) {
                // dataLayer (None|adobe) (contenttitle|title|prop22)
                for (const auto& base : {std::vector<std::string>{
                                             "dataLayer"},
                                         std::vector<std::string>{
                                             "dataLayer", "adobe"}}) {
                    for (const char* k :
                         {"contenttitle", "title", "prop22"}) {
                        std::vector<std::string> path = base;
                        path.push_back(k);
                        title = nbc36_path_str(nbc_data, path);
                        if (title && !title->empty()) break;
                        title = std::nullopt;
                    }
                    if (title) break;
                }
            }
            nbc36_set_str(info, "title", title);
            std::optional<std::string> description;
            for (const char* k :
                 {"summary", "excerpt", "video_hero_text"}) {
                description = nbc36_str(video_data, k);
                if (description && !description->empty()) break;
                description = std::nullopt;
            }
            if (!description) {
                description = clean_html(nbc36_path_str(
                    nbc_data, {"dataLayer", "summary"}));
            }
            nbc36_set_str(info, "description", description);
            if (date_string)
                nbc36_set_ll(info, "timestamp",
                             unified_timestamp(*date_string));
        }
        Value subtitles = Value::object({});
        if (player_id && fw_ssid) {
            std::string smil_url = "https://link.theplatform.com/s/" +
                                   pdk_acct + "/" + *player_id;
            char sep = '?';
            for (const auto& kv : query) {
                smil_url += sep + url_quote(kv.first, "") + "=" +
                            url_quote(kv.second, "");
                sep = '&';
            }
            // fatal=is_live upstream; a non-XML response becomes
            // smil=None there, here download_xml_doc returns nullopt
            // (or throws when fatal).
            auto doc = download_xml_doc(ctx.fetch, smil_url, video_id,
                                        is_live, false, ctx.shared_manifest_budget(), ctx.warn);
            if (doc) {
                subtitles = parse_smil_subtitles(
                    doc->first,
                    std::string(
                        "http://www.w3.org/2005/SMIL21/Language"));
                for (const XmlNode* video :
                     nbc36_smil_find_all(doc->first, "video")) {
                    if (auto dur = video->attr("dur")) {
                        if (auto d = float_or_none(
                                Value(remove_end(*dur, "ms")), 1000))
                            info.set("duration", Value(*d));
                    }
                    auto src = video->attr("src");
                    auto ext = mimetype2ext(
                        video->attr("type"),
                        src ? determine_ext(*src) : std::nullopt);
                    if (ext && *ext == "m3u8" && src) {
                        M3u8Opts opts;
                        opts.ext = "mp4";
                        opts.m3u8_id = "hls";
                        opts.fatal = is_live;
                        opts.live = is_live;
                        auto res = ctx.m3u8_formats_and_subtitles(
                            *src, video_id, opts);
                        formats.insert(formats.end(), res.first.begin(),
                                       res.first.end());
                        subtitles =
                            merge_subtitles({res.second}, subtitles);
                    } else if (src && !src->empty()) {
                        Value f = Value::object({
                            {"url", Value(*src)},
                            {"format_id",
                             Value("https-" +
                                   ext.value_or("unknown_video"))},
                        });
                        if (ext) f.set("ext", Value(*ext));
                        if (auto w = video->attr("width"))
                            nbc36_set_ll(f, "width",
                                         int_or_none(Value(*w)));
                        if (auto h = video->attr("height"))
                            nbc36_set_ll(f, "height",
                                         int_or_none(Value(*h)));
                        formats.push_back(f);
                    }
                }
            }
        }
        if (formats.empty()) {
            nbc36_raise_no_formats(
                ctx, "No video content found in webpage", video_id);
        } else if (is_live) {
            // Upstream HEADs formats[0] to check live status; the
            // injected fetcher has no method, so this is a plain
            // fetch (deviation: body is downloaded/discarded).
            const Value* first_url = nbc36_get(formats[0], "url");
            std::optional<FetchResult> check;
            if (first_url && first_url->is_string()) {
                FetchRequest req;
                req.url = first_url->as_string();
                req.video_id = video_id;
                check = ctx.fetch(req);
            }
            if (!check) throw UserNotLive(channel);
        }
        Value out = Value::object({
            {"id", Value(video_id)},
            {"channel", Value(channel)},
            {"formats", nbc36_formats_array(formats)},
            {"subtitles", subtitles},
            {"is_live", Value(is_live)},
        });
        nbc36_set_str(out, "channel_id",
                      nbc36_str(nbc_data, "callLetters"));
        nbc36_set_str(out, "uploader",
                      nbc36_str(nbc_data, "on_air_name"));
        for (const auto& kv : info.as_object())
            out.set(kv.first, kv.second);
        return out;
    }
};

// ---- BravoTVIE (NBCUniversalBaseIE) ----
// No _old_archive_ids upstream (old_ie_key=None).
class BravoTVIE : public InfoExtractor, public NBCUniversalBase {
public:
    std::string ie_key() const override { return "BravoTV"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?(?:bravotv|oxygen)\.com/(?:[^/?#]+/)+(?P<id>[^/?#]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return extract_nbcu_video(ctx, url,
                                  match_id(url).value_or(""));
    }
};

// ---- SyfyIE (NBCUniversalBaseIE) ----
class SyfyIE : public InfoExtractor, public NBCUniversalBase {
public:
    std::string ie_key() const override { return "Syfy"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?syfy\.com/[^/?#]+/(?:season-\d+/episode-\d+/(?:videos/)?|videos/)(?P<id>[^/?#]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return extract_nbcu_video(ctx, url,
                                  match_id(url).value_or(""),
                                  std::string("ThePlatform"));
    }
};


// ---- skyit.py (group36): SkyItPlayer / SkyItVideo / SkyItVideoLive /
// SkyIt / SkyItArte / CieloTVIt / TV8It / TV8ItLive / TV8ItPlaylist
// (9 registered classes) + SkyItBaseIE as a plain struct ----
//
// namespace { ... } }` and merge register_skyit_extractors() into
// register_group36_extractors(). Headers follow extractors_group34.cpp;
// the first include is extractor_base.hpp here so the draft compiles
// (which includes extractor_base.hpp, like group34's header).
// All free helpers are skyit_-prefixed to avoid collisions with the
// other group36 parts. No existing skyit/peacock code in the tree
// (grep: only a USANetwork peacock-trailers URL in group23 tests), so
// nothing is duplicated.
//
// SkyItBase is a plain struct (not an InfoExtractor, not registered),
// following the group32/34 base precedent; concrete classes inherit
// InfoExtractor + SkyItBase. Upstream subclasses concrete IEs
// (SkyItArteIE/CieloTVItIE from SkyItIE, TV8ItIE from SkyItVideoIE,
// all marked "XXX: Do not subclass"); here the shared bodies are
// SkyItBase::page_extract() / SkyItBase::player_url_result() with the
// per-class _DOMAIN / _VIDEO_ID_REGEX passed in, so no concrete IE is
// subclassed and suitable() (non-virtual in C++) is never overridden.
// TV8ItPlaylistIE inherits InfoExtractor directly upstream (not
// SkyItBaseIE) and does so here too.
//
// Deviations from Python (also noted inline):
//  - PLACEHOLDER SECRETS: upstream SkyItBaseIE._TOKEN_MAP holds 8
//    hardcoded API tokens (cielo, hotclub, mtv8, salesforce,
//    sitocommerciale, sky, skyarte, theupfront). None is transcribed
//    here; each value is a "PLACEHOLDER_TOKEN_<DOMAIN>" string the
//    coordinator must replace from upstream skyit.py (or a config
//    source) before this can talk to the real API. The map keys and
//    the dict_get(domain, 'sky') fallback are preserved exactly, so
//    tests pin which token slot each domain selects.
//  - Login/cookies: skyit.py has no login flow; nothing to port.
//  - Geo: _GEO_BYPASS=False / geo_verification_headers() have no
//    plumbing in ExtractContext, so no Ytdl-request-proxy header is
//    sent. raise_geo_restricted(countries=['IT']) becomes
//    GeoRestrictedError with countries={'IT'} and the same message
//    (metadata_available defaults to False upstream here, so the
//    ignore_no_formats_error/wait_for_video warning path does not
//    apply).
//  - TV8ItPlaylistIE's (?!video) negative lookahead is expressed as
//    an exact prefix-trie alternation (PyRegex has no lookaround;
//    group34 RaiNews precedent), so tv8.it/video/<anything> and
//    tv8.it/videos/... never match the playlist pattern, exactly as
//    upstream. Registration order still matters for showvideo/ and
//    streaming/<x> (see bottom).
//  - Null-valued keys Python would emit are dropped (title,
//    thumbnail, description, timestamp, duration); 'id', 'formats'
//    and 'is_live' are always present (is_live=false is kept, as
//    upstream filter_dict only drops None).
//  - Python crash sites guarded instead of replicated:
//    _parse_video with no hls/streaming URL and no geo flag would
//    pass None to _extract_m3u8_formats (here: ExtractorError);
//    SkyItVideoLiveIE asset_id missing (KeyError upstream; here:
//    ExtractorError); TV8ItLiveIE metadata download failing or
//    lacking 'info' makes traverse_obj return None and the upstream
//    **-merge raise TypeError (here: livestream title/description
//    are kept); TV8ItPlaylistIE cards missing 'href' (KeyError in
//    the traverse lambda upstream; here: card skipped) and missing
//    lastContent/cards (TypeError iterating None upstream; here:
//    empty entries).
//  - Pagination: none upstream (playlist is a single Next.js page);
//    entries are materialised eagerly into the 'entries' array
//    (group28/30/32/34 convention).
//  - _download_json note strings ('Downloading manifest JSON') are
//    passed as the download errnote; only error text differs.


// ---- small Value helpers (skyit_-prefixed) ----

const Value* skyit_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> skyit_str(const Value& v, const std::string& key) {
    const Value* f = skyit_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
bool skyit_truthy(const Value& v, const std::string& key) {
    const Value* f = skyit_get(v, key);
    return f && f->truthy();
}
void skyit_set_str(Value& out, const std::string& key,
                   const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
// traverse_obj(v, ('a', 'b', 'c')) as a pointer, nullptr when absent.
const Value* skyit_path(const Value& v,
                        const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = skyit_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
std::optional<std::string> skyit_path_str(
    const Value& v, const std::vector<std::string>& keys) {
    const Value* f = skyit_path(v, keys);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python traverse_obj(..., {str}): string values only.
std::optional<std::string> skyit_traverse_str(
    const Value& v, const std::vector<std::string>& keys) {
    return skyit_path_str(v, keys);
}
// Python traverse_obj(..., {clean_html}).
std::optional<std::string> skyit_traverse_clean_html(
    const Value& v, const std::vector<std::string>& keys) {
    auto raw = skyit_path_str(v, keys);
    if (!raw) return std::nullopt;
    return clean_html(raw);
}
// Python traverse_obj(..., {url_or_none}).
std::optional<std::string> skyit_traverse_url(
    const Value& v, const std::vector<std::string>& keys) {
    auto raw = skyit_path_str(v, keys);
    if (!raw) return std::nullopt;
    return url_or_none(*raw);
}

// ---- SkyItBaseIE (plain struct, not registered) ----

struct SkyItBase {
    // Python _DOMAIN default; subclasses override (skyarte/cielo/mtv8).
    static constexpr const char* kDefaultDomain = "sky";
    // Python _PLAYER_TMPL.
    static std::string player_url(const std::string& video_id,
                                  const std::string& domain) {
        return "https://player.sky.it/player/external.html?id=" + video_id +
               "&domain=" + domain;
    }

    // Python _TOKEN_MAP: keys verbatim, values are PLACEHOLDERS (see
    // header note). The coordinator fills these from upstream skyit.py;
    // do not commit real tokens from this draft.
    static const std::map<std::string, std::string>& token_map() {
        static const std::map<std::string, std::string> kMap = {
            {"cielo", "PLACEHOLDER_TOKEN_CIELO"},
            {"hotclub", "PLACEHOLDER_TOKEN_HOTCLUB"},
            {"mtv8", "PLACEHOLDER_TOKEN_MTV8"},
            {"salesforce", "PLACEHOLDER_TOKEN_SALESFORCE"},
            {"sitocommerciale", "PLACEHOLDER_TOKEN_SITOCOMMERCIALE"},
            {"sky", "PLACEHOLDER_TOKEN_SKY"},
            {"skyarte", "PLACEHOLDER_TOKEN_SKYARTE"},
            {"theupfront", "PLACEHOLDER_TOKEN_THEUPFRONT"},
        };
        return kMap;
    }
    // Python dict_get(self._TOKEN_MAP, (domain, 'sky')): first truthy
    // value wins, so an unknown/absent domain falls back to 'sky'.
    static std::string token_for(const std::optional<std::string>& domain) {
        if (domain) {
            auto it = token_map().find(*domain);
            if (it != token_map().end() && !it->second.empty())
                return it->second;
        }
        return token_map().at(kDefaultDomain);
    }

    // Python _player_url_result.
    static Value player_url_result(const std::string& video_id,
                                   const std::string& domain) {
        return url_result(player_url(video_id, domain),
                          std::string("SkyItPlayer"), video_id);
    }

    // Python raise_geo_restricted(countries=['IT']).
    [[noreturn]] static void raise_geo_restricted() {
        throw GeoRestrictedError(
            "This video is not available from your location due to geo "
            "restriction",
            {"IT"});
    }

    // Python _parse_video.
    static Value parse_video(ExtractContext& ctx, const Value& video,
                             const std::string& video_id) {
        bool is_live = skyit_str(video, "type").value_or("") == "live";
        auto hls_url =
            skyit_str(video, is_live ? "streaming_url" : "hls_url");
        if (!hls_url || hls_url->empty()) {
            if (skyit_truthy(video, is_live ? "geoblock" : "geob"))
                raise_geo_restricted();
            // Deviation: upstream passes None to _extract_m3u8_formats
            // and crashes; fail cleanly instead.
            throw ExtractorError(
                "Unable to extract HLS URL", false, "", video_id);
        }
        M3u8Opts opts;
        opts.ext = "mp4";  // Python _extract_m3u8_formats(..., 'mp4')
        auto formats = ctx.m3u8_formats(*hls_url, video_id, opts);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        skyit_set_str(out, "title", skyit_str(video, "title"));
        Value formats_arr = Value::array({});
        for (auto& f : formats) formats_arr.as_array().push_back(f);
        out.set("formats", formats_arr);
        // Python dict_get(video, ('video_still', 'video_still_medium',
        // 'thumb')): first truthy value (skip_false_values=True).
        for (const char* key : {"video_still", "video_still_medium",
                                "thumb"}) {
            auto thumb = skyit_str(video, key);
            if (thumb && !thumb->empty()) {
                out.set("thumbnail", Value(*thumb));
                break;
            }
        }
        // Python video.get('short_desc') or None.
        auto desc = skyit_str(video, "short_desc");
        if (desc && !desc->empty()) out.set("description", Value(*desc));
        // Python unified_timestamp(video.get('create_date')): non-string
        // input yields None upstream, hence skyit_str first.
        if (auto create_date = skyit_str(video, "create_date")) {
            if (auto ts = unified_timestamp(*create_date))
                out.set("timestamp", Value(static_cast<double>(*ts)));
        }
        // Python int_or_none(duration_sec) or parse_duration(duration):
        // a 0 duration_sec falls through to the duration string.
        std::optional<double> duration;
        if (const Value* sec = skyit_get(video, "duration_sec")) {
            if (auto n = int_or_none(*sec); n && *n != 0)
                duration = static_cast<double>(*n);
        }
        if (!duration) {
            if (const Value* dur = skyit_get(video, "duration"))
                duration = parse_duration(*dur);
        }
        if (duration) out.set("duration", Value(*duration));
        out.set("is_live", Value(is_live));
        return out;
    }

    // Shared SkyItIE._real_extract body (SkyIt / SkyItArte / CieloTVIt
    // differ only in _VIDEO_ID_REGEX and _DOMAIN upstream).
    static Value page_extract(ExtractContext& ctx, const std::string& url,
                              const std::string& display_id,
                              const std::string& video_id_regex,
                              const std::string& domain) {
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false, "",
                                 display_id);
        SearchOpts opts;
        opts.warn = ctx.warn;
        auto video_id = search_regex_group({video_id_regex}, webpage,
                                           "video id", 1, opts);
        if (!video_id || !video_id->is_string())
            throw RegexNotFoundError("Unable to extract video id");
        return player_url_result(video_id->as_string(), domain);
    }
};

// ---- SkyItPlayerIE (player.sky.it) ----

class SkyItPlayerIE : public InfoExtractor, public SkyItBase {
public:
    std::string ie_key() const override { return "SkyItPlayer"; }
    std::string valid_url() const override {
        return R"(https?://player\.sky\.it/player/(?:external|social)\.html\?.*?\bid=(?P<id>\d+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        // Python parse_qs(urlparse(url).query).get('domain', [None])[0].
        std::optional<std::string> domain;
        auto qs = parse_qs(url);
        if (const auto* values = qs.get("domain");
            values && !values->empty())
            domain = (*values)[0];
        // Deviation: geo_verification_headers() is empty (no geo
        // plumbing in ExtractContext), so no headers are passed.
        auto video = ctx.json("https://apid.sky.it/vdp/v1/getVideoData",
                              video_id, true, std::nullopt,
                              {{"caller", "sky"},
                               {"id", video_id},
                               {"token", token_for(domain)}});
        if (!video)
            throw ExtractorError("Unable to download video data", false, "",
                                 video_id);
        return parse_video(ctx, *video, video_id);
    }
};

// ---- SkyItVideoIE (video.sky.it) ----

class SkyItVideoIE : public InfoExtractor, public SkyItBase {
public:
    std::string ie_key() const override { return "SkyItVideo"; }
    std::string valid_url() const override {
        return R"(https?://(?:masterchef|video|xfactor)\.sky\.it(?:/[^/]+)*/video/[0-9a-z-]+-(?P<id>\d+))";
    }
    Value real_extract(const std::string& url, ExtractContext& /*ctx*/) override {
        return player_url_result(match_id(url).value_or(""),
                                 kDefaultDomain);
    }
};

// ---- SkyItVideoLiveIE (video.sky.it:live) ----

class SkyItVideoLiveIE : public InfoExtractor, public SkyItBase {
public:
    std::string ie_key() const override { return "SkyItVideoLive"; }
    std::string valid_url() const override {
        return R"(https?://video\.sky\.it/diretta/(?P<id>[^/?&#]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string display_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false, "",
                                 display_id);
        // Python _search_nextjs_data(...)['props']['initialState']
        // ['livePage']['content']['asset_id'], stringified.
        Value data = search_nextjs_data(*webpage, display_id, true,
                                        std::nullopt, ctx.warn);
        const Value* asset = skyit_path(
            data, {"props", "initialState", "livePage", "content",
                   "asset_id"});
        // Deviation: upstream KeyErrors (or str(None)='None') when
        // asset_id is absent/null; fail cleanly instead.
        auto asset_id = asset ? str_or_none(*asset) : std::nullopt;
        if (!asset_id)
            throw ExtractorError("Unable to extract asset id", false, "",
                                 display_id);
        auto livestream = ctx.json(
            "https://apid.sky.it/vdp/v1/getLivestream", *asset_id, true,
            std::nullopt, {{"id", *asset_id}});
        if (!livestream)
            throw ExtractorError("Unable to download livestream data",
                                 false, "", *asset_id);
        return parse_video(ctx, *livestream, *asset_id);
    }
};

// ---- SkyItIE (sky.it) ----

class SkyItIE : public InfoExtractor, public SkyItBase {
public:
    std::string ie_key() const override { return "SkyIt"; }
    std::string valid_url() const override {
        return R"(https?://(?:sport|tg24)\.sky\.it(?:/[^/]+)*/\d{4}/\d{2}/\d{2}/(?P<id>[^/?&#]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        // Python _VIDEO_ID_REGEX = r'data-videoid="(\d+)"', _DOMAIN='sky'.
        return page_extract(ctx, url, match_id(url).value_or(""),
                            R"RE(data-videoid="(\d+)")RE", kDefaultDomain);
    }
};

// ---- SkyItArteIE (arte.sky.it) ----

class SkyItArteIE : public InfoExtractor, public SkyItBase {
public:
    std::string ie_key() const override { return "SkyItArte"; }
    std::string valid_url() const override {
        return R"(https?://arte\.sky\.it/video/(?P<id>[^/?&#]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        // Python _DOMAIN='skyarte', _VIDEO_ID_REGEX =
        // r'"embedUrl"\s*:\s*"(?:https:)?//player\.sky\.it/player/'
        // r'external\.html\?[^"]*\bid=(\d+)'.
        return page_extract(
            ctx, url, match_id(url).value_or(""),
            R"("embedUrl"\s*:\s*"(?:https:)?//player\.sky\.it/player/external\.html\?[^"]*\bid=(\d+))",
            "skyarte");
    }
};

// ---- CieloTVItIE (cielotv.it) ----

class CieloTVItIE : public InfoExtractor, public SkyItBase {
public:
    std::string ie_key() const override { return "CieloTVIt"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?cielotv\.it/video/(?P<id>[^.]+)\.html)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        // Python _DOMAIN='cielo', _VIDEO_ID_REGEX = r'videoId\s*=\s*"(\d+)"'.
        return page_extract(ctx, url, match_id(url).value_or(""),
                            R"RE(videoId\s*=\s*"(\d+)")RE", "cielo");
    }
};

// ---- TV8ItIE (tv8.it) ----

class TV8ItIE : public InfoExtractor, public SkyItBase {
public:
    std::string ie_key() const override { return "TV8It"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?tv8\.it/(?:show)?video/(?:[0-9a-z-]+-)?(?P<id>\d+))";
    }
    Value real_extract(const std::string& url, ExtractContext& /*ctx*/) override {
        // Python _DOMAIN='mtv8' (inherited _player_url_result).
        return player_url_result(match_id(url).value_or(""), "mtv8");
    }
};

// ---- TV8ItLiveIE (tv8.it:live) ----

class TV8ItLiveIE : public InfoExtractor, public SkyItBase {
public:
    std::string ie_key() const override { return "TV8ItLive"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?tv8\.it/streaming)";
    }
    Value real_extract(const std::string& /*url*/,
                       ExtractContext& ctx) override {
        const std::string video_id = "tv8";
        auto livestream = ctx.json(
            "https://apid.sky.it/vdp/v1/getLivestream", video_id, true,
            std::string("Downloading manifest JSON"), {{"id", "7"}});
        if (!livestream)
            throw ExtractorError("Unable to download livestream data",
                                 false, "", video_id);
        // Python _download_json(..., fatal=False): failure is not fatal.
        auto metadata = ctx.json("https://tv8.it/api/getStreaming",
                                 video_id, false);
        Value out = parse_video(ctx, *livestream, video_id);
        // Python {**_parse_video(...), **traverse_obj(metadata,
        // ('info', {'title': ('title', 'text', {str}),
        //           'description': ('description', 'html',
        //                           {clean_html})}))}:
        // traverse drops None values, so only present metadata fields
        // override. Deviation: when metadata/info is absent upstream
        // traverse_obj returns None and the **-merge crashes; here the
        // livestream title/description are simply kept.
        if (metadata) {
            if (const Value* info = skyit_get(*metadata, "info")) {
                skyit_set_str(out, "title",
                              skyit_traverse_str(*info, {"title", "text"}));
                skyit_set_str(out, "description",
                              skyit_traverse_clean_html(
                                  *info, {"description", "html"}));
            }
        }
        return out;
    }
};

// ---- TV8ItPlaylistIE (tv8.it:playlist) ----
// Upstream inherits InfoExtractor directly, not SkyItBaseIE.

class TV8ItPlaylistIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "TV8ItPlaylist"; }
    std::string valid_url() const override {
        // Upstream r'https?://(?:www\.)?tv8\.it/(?!video)[^/#?]+/'
        // r'(?P<id>[^/#?]+)': the (?!video) lookahead is rewritten as
        // an exact prefix trie over the first path segment (PyRegex
        // has no lookaround; group34 rai_not_articoli_prefix
        // precedent). The segment alternatives consume [^/#?]+ but
        // never a string starting with 'video'.
        return R"(https?://(?:www\.)?tv8\.it/(?:[^v/#?][^/#?]*|v(?:[^i/#?][^/#?]*)?|vi(?:[^d/#?][^/#?]*)?|vid(?:[^e/#?][^/#?]*)?|vide(?:[^o/#?][^/#?]*)?)/(?P<id>[^/#?]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, playlist_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false, "",
                                 playlist_id);
        // Python _search_nextjs_data(...)['props']['pageProps']['data'].
        Value nextjs = search_nextjs_data(*webpage, playlist_id, true,
                                          std::nullopt, ctx.warn);
        const Value* data =
            skyit_path(nextjs, {"props", "pageProps", "data"});
        Value empty = Value::object({});
        if (!data) data = &empty;

        // Python traverse_obj(data, ('lastContent', 'cards',
        // lambda _, v: v['href'])): cards with a truthy href.
        // Deviation: a card without 'href' KeyErrors upstream; here
        // non-object cards and missing/empty/non-string hrefs are
        // skipped, and a missing cards list yields no entries.
        Value entries = Value::array({});
        const Value* cards = skyit_path(*data, {"lastContent", "cards"});
        if (cards && cards->is_array()) {
            for (const auto& card : cards->as_array()) {
                auto href = skyit_str(card, "href");
                if (!href || href->empty()) continue;
                // Python url_result(urljoin('https://tv8.it',
                // card['href']), ie=TV8ItIE, **traverse_obj(card, {
                //   'description': ('extraData', 'videoDesc', {str}),
                //   'id': ('extraData', 'asset_id', {str}),
                //   'thumbnail': ('image', 'src', {url_or_none}),
                //   'title': ('title', 'typography', 'text', {str})}))
                // traverse drops None values; note {str} on asset_id
                // means a numeric asset_id is dropped, not stringified.
                Value extra = Value::object({});
                skyit_set_str(extra, "description",
                              skyit_traverse_str(
                                  card, {"extraData", "videoDesc"}));
                skyit_set_str(extra, "id",
                              skyit_traverse_str(
                                  card, {"extraData", "asset_id"}));
                skyit_set_str(extra, "thumbnail",
                              skyit_traverse_url(card, {"image", "src"}));
                skyit_set_str(extra, "title",
                              skyit_traverse_str(
                                  card, {"title", "typography", "text"}));
                auto joined = urljoin("https://tv8.it", *href);
                entries.as_array().push_back(url_result(
                    joined.value_or(*href), std::string("TV8It"),
                    std::nullopt, std::nullopt, false, extra));
            }
        }

        // Python playlist_result(entries, playlist_id,
        // **traverse_obj(data, ('card', 'desktop', {
        //   'description': ('description', 'html', {clean_html}),
        //   'thumbnail': ('image', 'src', {url_or_none}),
        //   'title': ('title', 'text', {str})})))
        Value extra = Value::object({});
        if (const Value* desktop = skyit_path(*data, {"card", "desktop"})) {
            skyit_set_str(extra, "description",
                          skyit_traverse_clean_html(
                              *desktop, {"description", "html"}));
            skyit_set_str(extra, "thumbnail",
                          skyit_traverse_url(*desktop, {"image", "src"}));
            skyit_set_str(extra, "title",
                          skyit_traverse_str(*desktop, {"title", "text"}));
        }
        return playlist_result(entries, playlist_id, std::nullopt,
                               std::nullopt, false, extra);
    }
};


}  // namespace

// Registration order is load-bearing in two places (see the nbc.py /
// skyit.py section comments above for the full reasoning):
//  - NBCSportsVPlayer before NBCSports (dropped (?!vplayer/)
//    lookahead; do NOT sort by ie_key).
//  - TV8It and TV8ItLive before TV8ItPlaylist (showvideo /
//    streaming/<x> overlap), which is upstream alphabetical order.
// NBC hosts and SkyIt hosts are disjoint, so the two blocks do not
// interact. NBCIE (nbc.com) stays registered from group23.
void register_group36_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // nbc.py (upstream file order)
    out.push_back(std::make_shared<NBCSportsVPlayerIE>());
    out.push_back(std::make_shared<NBCSportsIE>());
    out.push_back(std::make_shared<NBCSportsStreamIE>());
    out.push_back(std::make_shared<NBCNewsIE>());
    out.push_back(std::make_shared<NBCOlympicsIE>());
    out.push_back(std::make_shared<NBCOlympicsStreamIE>());
    out.push_back(std::make_shared<NBCStationsIE>());
    out.push_back(std::make_shared<BravoTVIE>());
    out.push_back(std::make_shared<SyfyIE>());
    // skyit.py (upstream alphabetical order)
    out.push_back(std::make_shared<CieloTVItIE>());
    out.push_back(std::make_shared<SkyItArteIE>());
    out.push_back(std::make_shared<SkyItIE>());
    out.push_back(std::make_shared<SkyItPlayerIE>());
    out.push_back(std::make_shared<SkyItVideoIE>());
    out.push_back(std::make_shared<SkyItVideoLiveIE>());
    out.push_back(std::make_shared<TV8ItIE>());
    out.push_back(std::make_shared<TV8ItLiveIE>());
    out.push_back(std::make_shared<TV8ItPlaylistIE>());
}

}  // namespace ytdlp
