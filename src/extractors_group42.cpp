// Site extractors, group 42: Facebook + GlobalPlayer + Idagio.
// See extractors_group42.hpp. Merged from per-site drafts; each part
// keeps its own anonymous namespace and register_<site>_extractors
// helper, called in order by register_group42_extractors below.
#include "extractors_group42.hpp"

#include "extractor_base.hpp"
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
#include <algorithm>
#include <cctype>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <regex>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {

// ===== facebook =====
// DRAFT group42: facebook.py portion (5 registered classes +
// FacebookBaseIE as a plain struct). Coordinator: paste the
// anonymous-namespace body into extractors_group42.cpp and call
// register_facebook_extractors() from the group registration;
// declare it in extractors_group42.hpp. Do not edit shared tree
// files from here.
//
// Classes (upstream file order): Facebook, FacebookPluginsVideo,
// FacebookRedirectURL, FacebookReel, FacebookAds. FacebookBaseIE is
// a plain struct (not registered), following the group32/34/36/38/40
// base-struct precedent. ie_key() is the class name without IE
// (Facebook, FacebookPluginsVideo, ...), not IE_NAME ('facebook',
// 'facebook:reel', 'facebook:ads'); url_result ie= arguments use
// ie_key form to match ('Facebook').
//
// Deviations from Python (also noted inline):
//  - (?x) verbose Facebook _VALID_URL is flattened (PyRegex has no
//    (?x)); otherwise verbatim, including the .onion host and the
//    facebook:<id> form. No lookaround / suitable() override exists
//    upstream in facebook.py. Registration order is NOT load-bearing
//    among these five: the patterns are mutually disjoint
//    (plugins/video.php, flx/warn, reel/<digits> and
//    ads/library?id= match none of Facebook's alternatives --
//    [^/]+/videos/, [^/]+/posts/, watch, video.php?... etc. -- and
//    vice versa; proven in the oracle dispatch section, including
//    under reversed order). Upstream file order is kept anyway; do
//    not rely on this if a future upstream pattern grows overlap.
//  - _EMBED_REGEX (FacebookIE) is not ported: there is no embed
//    registry API (group28/30/34/36/38 precedent; generic embed
//    handling already hardcodes the Facebook patterns elsewhere).
//  - Login/cookies: _is_logged_in needs the cookie jar, which the
//    injected-fetcher model does not expose. It is stubbed to false
//    (fb_is_logged_in). Consequences: tahoe fallback does not
//    require impersonation (impersonate='chrome-99' /
//    require_impersonation have no fetcher counterpart either, so
//    the tahoe POST is a plain injected-fetcher POST), the
//    "No video found" error takes the not-logged-in branch (with a
//    plain login hint instead of _login_hint()/bug_reports_message
//    text), and raise_login_required becomes ExtractorError with
//    the same message, expected=true. The Ads client-challenge
//    (_rd_verify) flow needs the HTTP status/reason of a failed
//    fetch, which FetchResult does not carry; it is stubbed out
//    (a 403 challenge page is treated as the webpage and extraction
//    then fails with 'Unable to extract ad data').
//  - No hardcoded secrets exist upstream in facebook.py (doc_id,
//    fb_dtsg/lsd are read from the page, not literals); no
//    placeholders needed. The tahoe defaults 'PHASED:DEFAULT' /
//    '3944515' are upstream non-secret fallbacks, kept verbatim.
//  - _search_json_ld has no shared port; a local fb_-prefixed copy
//    of the group6/7 subset is included (helper request: promote
//    search_json_ld + meta_regex to extractor_common).
//  - _parse_mpd_formats (inline DASH manifest XML) uses
//    parse_xml + parse_mpd_formats with ManifestDeps{ctx.fetch};
//    a malformed manifest yields no formats where Python would
//    raise from ElementTree.fromstring. mpd_url is passed as the
//    base URL (Python passes it as mpd_url= for relative segment
//    resolution; parse_mpd_formats takes mpd_base_url + mpd_url).
//  - Null-valued keys Python would emit are dropped (description /
//    uploader / uploader_id / timestamp / thumbnail / view_count /
//    concurrent_view_count / like/comment/repost_count, format
//    height/format_note, entry fields, Ads fields). Always-present
//    upstream keys stay: id, title, formats, subtitles /
//    automatic_captions ({} when none, relay path), http_headers /
//    downloader_options added by process_formats.
//  - Python KeyError/TypeError/IndexError paths become
//    ExtractorError or are skipped like traverse_obj's try_call
//    would (noted inline): e.g. VideoConfig items without
//    videoData, watchparty response without data.living_room,
//    Ads markup without a matching __html.
//  - traverse_obj paths are replicated with the traversal.hpp port
//    where practical and manually where the lambda filters need
//    Python truthiness on arbitrary shapes (noted inline). The
//    depth-exact ScheduledServerJS/RelayPrefetchedStreamCache
//    traversals (..., 'require', ..., ..., ..., '__bbox', ...)
//    are replaced by recursive searches for __bbox.result.data
//    (restricted to RelayPrefetchedStreamCache subtrees for the
//    relay path), which accept both the upstream nesting depth
//    and shallower variants.
//  - No pagination exists upstream in facebook.py (watchparty /
//    Ads cards are single-response lists), so no eager-pagination
//    cap is needed; list walks are bounded by the response size.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DFACEBOOK42_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests group42_draft_facebook.cpp
//     group42_draft_facebook_test.cpp -L<tree>/build -lytdlp_cpp
//     -lcrypto -o /tmp/test_facebook42

namespace {

// ---- small Value helpers (fb_-prefixed) ----

const Value* fb_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> fb_str(const Value& v, const std::string& key) {
    const Value* f = fb_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python str_or_none(v.get(key)) / int_or_none / float_or_none.
std::optional<std::string> fb_str_or_none(const Value& v,
                                          const std::string& key) {
    const Value* f = fb_get(v, key);
    if (!f || f->is_null()) return std::nullopt;
    return str_or_none(*f);
}
std::optional<long long> fb_int_or_none(const Value& v,
                                        const std::string& key) {
    const Value* f = fb_get(v, key);
    if (!f || f->is_null()) return std::nullopt;
    return int_or_none(*f);
}
const Value* fb_path(const Value& v,
                     const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = fb_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
void fb_set_str(Value& out, const std::string& key,
                const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void fb_set_ll(Value& out, const std::string& key,
               const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
void fb_set_num(Value& out, const std::string& key,
                const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
// Set key from a JSON value unless absent/null (null-drop convention).
void fb_set_value(Value& out, const std::string& key, const Value* v) {
    if (v && !v->is_null()) out.set(key, v->deep_copy());
}
std::string fb_trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}
bool fb_starts_with(const std::string& s, const std::string& prefix) {
    return s.size() >= prefix.size() &&
           s.compare(0, prefix.size(), prefix) == 0;
}
std::string fb_replace_all(std::string s, const std::string& from,
                           const std::string& to) {
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

// ---- regex / meta helpers ----

SearchOpts fb_opts(ExtractContext& ctx, bool fatal) {
    SearchOpts o;
    o.fatal = fatal;
    if (!fatal) o.default_value = Value();  // Python default=None
    o.warn = ctx.warn;
    return o;
}
// Python _search_regex(patterns, text, name, default=None).
std::optional<std::string> fb_rx(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::string& text, const std::string& name) {
    auto hit = search_regex(patterns, text, name, fb_opts(ctx, false));
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
// Python _html_search_regex(..., group='content', default=None):
// clean_html applied by html_search_regex_group.
std::optional<std::string> fb_html_rx_group(
    ExtractContext& ctx, const std::string& pattern,
    const std::string& text, const std::string& name) {
    auto hit = html_search_regex_group({pattern}, text, name, "content",
                                       fb_opts(ctx, false));
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
// Python _html_search_meta(names, webpage, name, default=None).
std::optional<std::string> fb_meta(
    ExtractContext& ctx, const std::vector<std::string>& names,
    const std::string& webpage, const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    return html_search_meta(names, webpage, name, o);
}
// Python _meta_regex(name) inside _html_search_regex: approximated
// by html_search_meta + clean_html (no shared meta_regex port).
std::optional<std::string> fb_meta_clean(ExtractContext& ctx,
                                         const std::string& name,
                                         const std::string& webpage) {
    auto v = fb_meta(ctx, {name}, webpage, "title");
    if (!v) return std::nullopt;
    return clean_html(v);
}

std::string fb_webpage(ExtractContext& ctx, const std::string& url,
                       const std::string& video_id) {
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage)
        throw ExtractorError("Unable to download webpage", false, "",
                             video_id);
    return *webpage;
}

// ---- traverse_obj shorthands ----

TravKey fb_k(const char* s) { return TravKey::str_key(s); }
TravKey fb_ell() { return TravKey::ellipsis(); }
TravKey fb_types(std::vector<std::string> names) {
    return TravKey::types(std::move(names));
}
TravKey fb_func(std::function<bool(const Value&, const Value&)> f) {
    return TravKey::func_key(std::move(f));
}
// traverse_obj(obj, path, expected_type=dict) -> array (possibly
// empty); Python `or []` when the result is falsy.
Value fb_trav_dicts(const Value& obj, const TravPath& path) {
    TraverseOptions o;
    o.expected_type_name = "dict";
    Value r = traverse_obj(obj, path, o);
    if (!r.truthy()) return Value::array({});
    if (r.is_array()) return r;
    return Value::array({r});
}

// ---- _search_json_ld (local copy of the group6/7 subset) ----

std::vector<Value> fb_yield_json_ld(const std::string& html,
                                    const std::string& video_id) {
    std::vector<Value> out;
    try {
        std::regex re(
            R"RE(<script[^>]+type=(["'])application/ld\+json\1[^>]*>([\s\S]*?)</script>)RE");
        auto begin = std::sregex_iterator(html.begin(), html.end(), re);
        for (auto it = begin; it != std::sregex_iterator(); ++it) {
            auto parsed =
                parse_json_ie((*it)[2].str(), video_id, nullptr, false);
            if (!parsed) continue;
            if (parsed->is_array()) {
                for (const Value& e : parsed->as_array())
                    if (e.is_object()) out.push_back(e);
            } else if (parsed->is_object()) {
                out.push_back(*parsed);
            }
        }
    } catch (const std::regex_error&) {
    }
    return out;
}
bool fb_json_ld_is_type(const Value& e,
                        const std::vector<std::string>& types) {
    const Value* t = fb_get(e, "@type");
    if (!t) return false;
    if (t->is_string())
        return std::find(types.begin(), types.end(), t->as_string()) !=
               types.end();
    if (t->is_array()) {
        for (const Value& v : t->as_array())
            if (v.is_string() &&
                std::find(types.begin(), types.end(), v.as_string()) !=
                    types.end())
                return true;
    }
    return false;
}
Value fb_json_ld_video_object(const Value& e) {
    Value info = Value::object({});
    if (auto u = fb_str(e, "contentUrl"))
        if (auto ok = url_or_none(*u)) info.set("url", Value(*ok));
    if (auto enc = fb_str(e, "encodingFormat"))
        if (auto ext = mimetype2ext(*enc)) info.set("ext", Value(*ext));
    if (auto name = fb_str(e, "name"))
        info.set("title", Value(unescape_html(*name)));
    if (auto desc = fb_str(e, "description"))
        info.set("description", Value(unescape_html(*desc)));
    for (const char* key :
         {"thumbnailUrl", "thumbnailURL", "thumbnail_url"}) {
        const Value* tv = fb_get(e, key);
        if (!tv || tv->is_null()) continue;
        std::vector<Value> items =
            tv->is_array() ? tv->as_array() : std::vector<Value>{*tv};
        Value thumbs = Value::array({});
        for (const Value& item : items) {
            std::optional<std::string> u;
            if (item.is_string()) u = item.as_string();
            else if (item.is_object()) u = fb_str(item, "url");
            if (!u) continue;
            std::string url =
                proto_relative_url(unescape_html(*u), "https:");
            if (auto ok = url_or_none(url))
                thumbs.as_array().push_back(
                    Value::object({{"url", Value(*ok)}}));
        }
        if (!thumbs.as_array().empty()) info.set("thumbnails", thumbs);
        break;
    }
    if (const Value* d = fb_get(e, "duration"))
        if (auto dur = parse_duration(*d)) info.set("duration", Value(*dur));
    if (auto up = fb_str(e, "uploadDate"))
        if (auto ts = unified_timestamp(*up))
            info.set("timestamp", Value(static_cast<double>(*ts)));
    if (const Value* author = fb_get(e, "author")) {
        if (author->is_object()) {
            if (auto n = fb_str(*author, "name"))
                info.set("uploader", Value(*n));
        } else if (author->is_string()) {
            info.set("uploader", Value(author->as_string()));
        }
    }
    if (const Value* by = fb_get(e, "byArtist"))
        if (auto n = fb_str(*by, "name")) info.set("artist", Value(*n));
    if (const Value* cs = fb_get(e, "contentSize"))
        if (auto f = float_or_none(*cs))
            if (auto i = int_or_none(Value(*f)))
                info.set("filesize", Value(static_cast<double>(*i)));
    if (const Value* b = fb_get(e, "bitrate"))
        if (auto i = int_or_none(*b))
            info.set("tbr", Value(static_cast<double>(*i)));
    if (const Value* w = fb_get(e, "width"))
        if (auto i = int_or_none(*w))
            info.set("width", Value(static_cast<double>(*i)));
    if (const Value* h = fb_get(e, "height"))
        if (auto i = int_or_none(*h))
            info.set("height", Value(static_cast<double>(*i)));
    if (const Value* ic = fb_get(e, "interactionCount"))
        if (auto i = int_or_none(*ic))
            info.set("view_count", Value(static_cast<double>(*i)));
    if (auto kw = fb_str(e, "keywords")) {
        Value tags = Value::array({});
        size_t start = 0;
        while (start <= kw->size()) {
            size_t comma = kw->find(',', start);
            std::string tag = fb_trim(kw->substr(
                start, comma == std::string::npos ? std::string::npos
                                                  : comma - start));
            if (!tag.empty()) tags.as_array().push_back(Value(tag));
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        if (!tags.as_array().empty()) info.set("tags", tags);
    }
    if (fb_json_ld_is_type(e, {"AudioObject"})) {
        info.set("vcodec", Value("none"));
        if (const Value* b = fb_get(e, "bitrate"))
            if (auto i = int_or_none(*b))
                info.set("abr", Value(static_cast<double>(*i)));
    }
    static const std::vector<std::pair<std::string, std::string>>
        kInteraction = {
            {"CommentAction", "comment"}, {"AgreeAction", "like"},
            {"DisagreeAction", "dislike"}, {"LikeAction", "like"},
            {"DislikeAction", "dislike"}, {"ListenAction", "view"},
            {"WatchAction", "view"},      {"ViewAction", "view"},
        };
    if (const Value* stats = fb_get(e, "interactionStatistic")) {
        std::vector<Value> list =
            stats->is_array() ? stats->as_array()
                              : std::vector<Value>{*stats};
        for (const Value& s : list) {
            if (!fb_json_ld_is_type(s, {"InteractionCounter"})) continue;
            std::optional<std::string> itype;
            if (const Value* it = fb_get(s, "interactionType")) {
                if (it->is_string()) itype = it->as_string();
                else if (it->is_object()) itype = fb_str(*it, "@type");
            }
            if (!itype) continue;
            std::string last = itype->substr(itype->find_last_of('/') + 1);
            std::string kind;
            for (const auto& [k, v] : kInteraction)
                if (k == last) kind = v;
            if (kind.empty()) continue;
            std::string count_key = kind + "_count";
            if (info.contains(count_key)) continue;
            if (const Value* c = fb_get(s, "userInteractionCount"))
                if (auto n = str_to_int(*c))
                    info.set(count_key, Value(static_cast<double>(*n)));
        }
    }
    if (const Value* parts = fb_get(e, "hasPart")) {
        std::vector<Value> clips;
        std::vector<Value> arr =
            parts->is_array() ? parts->as_array() : std::vector<Value>{*parts};
        for (const Value& p : arr)
            if (p.is_object() && fb_json_ld_is_type(p, {"Clip"}))
                clips.push_back(p);
        if (!clips.empty()) {
            Value chapters = Value::array({});
            std::optional<double> prev_end;
            for (size_t i = 0; i < clips.size(); ++i) {
                const Value& c = clips[i];
                std::optional<double> start =
                    fb_get(c, "startOffset")
                        ? float_or_none(*fb_get(c, "startOffset"))
                        : std::nullopt;
                std::optional<double> end =
                    fb_get(c, "endOffset")
                        ? float_or_none(*fb_get(c, "endOffset"))
                        : std::nullopt;
                if (!end && i + 1 < clips.size() &&
                    fb_get(clips[i + 1], "startOffset"))
                    end = float_or_none(*fb_get(clips[i + 1], "startOffset"));
                if (!end && i + 1 == clips.size())
                    if (const Value* dur = info.find("duration"))
                        end = float_or_none(*dur);
                if (!start) start = prev_end;
                if (!start || !end) {
                    chapters = Value::array({});
                    break;
                }
                prev_end = end;
                Value ch = Value::object({});
                fb_set_str(ch, "title", fb_str(c, "name"));
                ch.set("start_time", Value(*start));
                ch.set("end_time", Value(*end));
                chapters.as_array().push_back(ch);
            }
            if (!chapters.as_array().empty())
                info.set("chapters", chapters);
        }
    }
    return info;
}
// Python _search_json_ld(webpage, video_id, default={}).
Value fb_search_json_ld(const std::string& html,
                        const std::string& video_id) {
    for (const Value& e : fb_yield_json_ld(html, video_id)) {
        if (!fb_get(e, "@context")) continue;
        if (const Value* graph = fb_get(e, "@graph")) {
            if (graph->is_array())
                for (const Value& g : graph->as_array())
                    if (fb_json_ld_is_type(g, {"VideoObject", "AudioObject"}))
                        return fb_json_ld_video_object(g);
            continue;
        }
        if (fb_json_ld_is_type(e, {"VideoObject", "AudioObject"}))
            return fb_json_ld_video_object(e);
    }
    return Value::object({});
}

// ---- FacebookBaseIE (plain struct, not registered) ----
struct FacebookBase {
    // Python _is_logged_in: c_user + xs cookies. Stubbed to false:
    // no cookie jar in the injected-fetcher model (see header).
    static bool is_logged_in() { return false; }

    // Python raise_login_required(msg): ExtractorError, expected.
    [[noreturn]] static void raise_login_required(
        const std::string& msg = "This video is only available for "
                                 "registered users who follow this "
                                 "account. Use --cookies-from-browser "
                                 "or --cookies for the authentication") {
        throw ExtractorError(msg, true);
    }

    // Python _parse_all_data_sjs: every data-sjs script containing
    // ScheduledServerJS, json.loads'd (failures dropped, as
    // traverse_obj's try_call would).
    static Value parse_all_data_sjs(const std::string& webpage,
                                    const std::string& video_id) {
        Value out = Value::array({});
        for (const auto& m : findall_regex(
                 R"RE(data-sjs>({.*?ScheduledServerJS.*?})</script>)RE",
                 webpage)) {
            if (m.size() < 2) continue;
            auto parsed = parse_json_ie(m[1], video_id, nullptr, false);
            if (parsed) out.as_array().push_back(*parsed);
        }
        return out;
    }
};


// ---- recursive collectors (manual traverse lambda equivalents) ----

// All values stored under `key` anywhere in root, document order.
void fb_collect_key(const Value& root, const std::string& key,
                    std::vector<Value>& out) {
    if (root.is_object()) {
        for (const auto& [k, v] : root.as_object()) {
            if (k == key) out.push_back(v);
            fb_collect_key(v, key, out);
        }
    } else if (root.is_array()) {
        for (const Value& e : root.as_array()) fb_collect_key(e, key, out);
    }
}
std::vector<Value> fb_collect_key(const Value& root,
                                  const std::string& key) {
    std::vector<Value> out;
    fb_collect_key(root, key, out);
    return out;
}

// All __bbox.result.data dicts under root, document order.
// in_relay tracks RelayPrefetchedStreamCache ancestry when
// relay_only is set (see header deviation note).
void fb_collect_result_data(const Value& root, bool relay_only,
                            bool in_relay, std::vector<Value>& out) {
    if (root.is_array()) {
        bool relay = in_relay;
        if (!root.as_array().empty() && root.as_array()[0].is_string() &&
            fb_starts_with(root.as_array()[0].as_string(),
                           "RelayPrefetchedStreamCache"))
            relay = true;
        for (const Value& e : root.as_array())
            fb_collect_result_data(e, relay_only, relay, out);
        return;
    }
    if (!root.is_object()) return;
    if (const Value* data =
            fb_path(root, {"__bbox", "result", "data"});
        data && data->is_object() && (!relay_only || in_relay))
        out.push_back(*data);
    for (const auto& [k, v] : root.as_object())
        fb_collect_result_data(v, relay_only, in_relay, out);
}

// ---- FacebookIE ----
// Deviations: see header (flattened (?x), _EMBED_REGEX not ported,
// _is_logged_in stubbed false, impersonation not expressible,
// _search_json_ld local copy, inline-MPD malformed-manifest
// handling, KeyError paths -> ExtractorError/skip, null-drop).
struct FacebookImpl {
    ExtractContext& ctx;
    std::string url;
    std::string video_id;
    std::string webpage;
    // Python _api_config (mutated by the watchparty branch).
    std::string api_graph_uri = "/api/graphql/";

    static constexpr const char* kVideoPageTemplate =
        "https://www.facebook.com/video/video.php?v=%s";
    static constexpr const char* kTahoeTemplate =
        "https://www.facebook.com/video/tahoe/async/%s/"
        "?chain=true&isvideo=true&payloadtype=primary";
    static constexpr const char* kSupportedPagelets =
        "(?:pagelet_group_mall|permalink_video_pagelet|"
        "hyperfeed_story_id_[0-9a-f]+)";

    std::string video_page_url(const std::string& id) const {
        return fb_replace_all(kVideoPageTemplate, "%s", id);
    }

    // Python extract_metadata(webpage) closure.
    Value extract_metadata() {
        Value post_data =
            FacebookBase::parse_all_data_sjs(webpage, video_id);
        // post = traverse_obj(post_data, (..., 'require', ..., ...,
        // ..., '__bbox', 'require', ..., ..., ..., '__bbox',
        // 'result', 'data'), expected_type=dict) or []
        Value post = Value::array({});
        {
            std::vector<Value> datas;
            fb_collect_result_data(post_data, false, false, datas);
            for (const Value& d : datas) post.as_array().push_back(d);
        }
        // media = traverse_obj(post, (..., 'attachments', ...,
        // lambda k, v: k == 'media' and str(v['id']) == video_id
        // and v['__typename'] == 'Video'), expected_type=dict)
        Value media = fb_trav_dicts(
            post, {fb_ell(), fb_k("attachments"), fb_ell(),
                   fb_func([this](const Value& k, const Value& v) {
                       if (!k.is_string() || k.as_string() != "media" ||
                           !v.is_object())
                           return false;
                       auto id = fb_str_or_none(v, "id");
                       return id && *id == video_id &&
                              fb_str(v, "__typename") ==
                                  std::optional<std::string>("Video");
                   })});
        std::vector<Value> media_list =
            media.is_array() ? media.as_array() : std::vector<Value>{};
        // title = get_first(media, ('title', 'text'))
        std::optional<std::string> title;
        for (const Value& m : media_list) {
            if (const Value* t = fb_path(m, {"title", "text"});
                t && t->is_string()) {
                title = t->as_string();
                break;
            }
        }
        // description = get_first(media, ('creation_story',
        // 'comet_sections', 'message', 'story', 'message', 'text'))
        // or traverse_obj(post, (lambda _, v: video_id in
        // traverse_obj(v, ('attachments', ..., 'media', 'id',
        // {str_or_none})), 'message', 'text', {str.strip}, filter,
        // any))
        std::optional<std::string> description;
        for (const Value& m : media_list) {
            if (const Value* t = fb_path(
                    m, {"creation_story", "comet_sections", "message",
                        "story", "message", "text"});
                t && t->is_string() && !t->as_string().empty()) {
                description = t->as_string();
                break;
            }
        }
        if (!description && post.is_array()) {
            for (const Value& p : post.as_array()) {
                bool has_video = false;
                for (const Value& att :
                     fb_collect_key(p, "attachments")) {
                    for (const Value& med :
                         fb_collect_key(att, "media")) {
                        auto id = fb_str_or_none(med, "id");
                        if (id && *id == video_id) has_video = true;
                    }
                }
                if (!has_video) continue;
                if (const Value* t = fb_path(p, {"message", "text"});
                    t && t->is_string()) {
                    std::string stripped = fb_trim(t->as_string());
                    if (!stripped.empty()) {
                        description = stripped;
                        break;
                    }
                }
            }
        }
        // page_title = title or _html_search_regex((h2, span,
        // _meta_regex('og:title'), _meta_regex('twitter:title'),
        // <title>), ..., group='content')
        std::optional<std::string> page_title = title;
        if (!page_title)
            page_title = fb_html_rx_group(
                ctx,
                R"RE(<h2\s+[^>]*class="uiHeaderTitle"[^>]*>(?P<content>[^<]*)</h2>)RE",
                webpage, "title");
        if (!page_title)
            page_title = fb_html_rx_group(
                ctx,
                R"RE((?s)<span class="fbPhotosPhotoCaption".*?id="fbPhotoPageCaption"><span class="hasCaption">(?P<content>.*?)</span>)RE",
                webpage, "title");
        if (!page_title) page_title = fb_meta_clean(ctx, "og:title", webpage);
        if (!page_title)
            page_title = fb_meta_clean(ctx, "twitter:title", webpage);
        if (!page_title)
            page_title = fb_html_rx_group(
                ctx, R"RE(<title>(?P<content>.+?)</title>)RE", webpage,
                "title");
        if (!description)
            description = fb_meta(
                ctx, {"description", "og:description", "twitter:description"},
                webpage, "description");
        // uploader_data alternatives (see upstream); replicated
        // manually in the same priority order.
        Value uploader_data = Value::object({});
        auto owner_with_name = [](const Value& v) -> std::optional<Value> {
            const Value* owner = fb_get(v, "owner");
            if (owner && owner->is_object() && fb_str(*owner, "name") &&
                !fb_str(*owner, "name")->empty())
                return *owner;
            return std::nullopt;
        };
        for (const Value& m : media_list) {
            if (const Value* owner = fb_get(m, "owner");
                owner && owner->is_object()) {
                uploader_data = *owner;
                break;
            }
        }
        if (!uploader_data.truthy() && post.is_array()) {
            // ('video', 'creation_story', 'attachments', ..., 'media',
            // lambda owner-with-name)
            for (const Value& p : post.as_array()) {
                const Value* cs =
                    fb_path(p, {"video", "creation_story"});
                if (!cs) continue;
                for (const Value& med : fb_collect_key(*cs, "media"))
                    if (auto o = owner_with_name(med)) {
                        uploader_data = *o;
                        break;
                    }
                if (uploader_data.truthy()) break;
            }
        }
        if (!uploader_data.truthy()) {
            // (..., 'video', lambda owner-with-name)
            for (const Value& vid : fb_collect_key(post, "video"))
                if (auto o = owner_with_name(vid)) {
                    uploader_data = *o;
                    break;
                }
        }
        if (!uploader_data.truthy() && post.is_array()) {
            for (const Value& p : post.as_array()) {
                if (const Value* actors = fb_path(p, {"node", "actors"});
                    actors && actors->is_array()) {
                    for (const Value& a : actors->as_array())
                        if (a.is_object()) {
                            uploader_data = a;
                            break;
                        }
                }
                if (uploader_data.truthy()) break;
                if (const Value* creator =
                        fb_path(p, {"event", "event_creator"});
                    creator && creator->is_object()) {
                    uploader_data = *creator;
                    break;
                }
                if (const Value* owner = fb_path(
                        p, {"video", "creation_story",
                            "short_form_video_context", "video_owner"});
                    owner && owner->is_object()) {
                    uploader_data = *owner;
                    break;
                }
            }
        }
        std::optional<std::string> uploader = fb_str(uploader_data, "name");
        if (!uploader || uploader->empty()) {
            uploader = clean_html(
                get_element_by_id("fbPhotoPageAuthorName", webpage));
            if (!uploader) {
                std::vector<std::string> patterns = {
                    R"RE(ownerName\s*:\s*"([^"]+)")RE"};
                for (const auto& p : og_regexes("title"))
                    patterns.push_back(p);
                uploader = fb_rx(ctx, patterns, webpage, "uploader");
            }
        }
        std::optional<long long> timestamp;
        if (auto ts = fb_rx(ctx, {R"RE(<abbr[^>]+data-utime=["'](\d+))RE"},
                            webpage, "timestamp"))
            timestamp = int_or_none(Value(*ts));
        std::optional<std::string> thumbnail =
            fb_meta(ctx, {"og:image", "twitter:image"}, webpage,
                    "thumbnail");
        if (thumbnail &&
            !std::regex_search(*thumbnail,
                               std::regex(R"RE(\.(?:jpg|png))RE")))
            thumbnail = std::nullopt;
        Value info = Value::object({});
        fb_set_str(info, "description", description);
        fb_set_str(info, "uploader", uploader);
        fb_set_value(info, "uploader_id", fb_get(uploader_data, "id"));
        fb_set_ll(info, "timestamp", timestamp);
        fb_set_str(info, "thumbnail", thumbnail);
        if (auto vc = fb_rx(ctx,
                            {R"RE(\bviewCount\s*:\s*["']([\d,.]+))RE",
                             R"RE(video_view_count["']\s*:\s*(\d+))RE"},
                            webpage, "view count"))
            fb_set_ll(info, "view_count", parse_count(*vc));
        // concurrent_view_count = get_first(post, (('video',
        // (..., ..., 'attachments', ..., 'media')),
        // 'liveViewerCount', {int_or_none}))
        for (const Value& med : fb_collect_key(post, "media")) {
            if (auto n = fb_int_or_none(med, "liveViewerCount")) {
                fb_set_ll(info, "concurrent_view_count", n);
                break;
            }
        }
        // feedback counts: traverse_obj(post, (lambda _, v:
        // video_id in v['url'], 'feedback', {...}), get_all=False)
        if (post.is_array()) {
            for (const Value& p : post.as_array()) {
                auto purl = fb_str(p, "url");
                const Value* feedback = fb_get(p, "feedback");
                if (!purl || purl->find(video_id) == std::string::npos ||
                    !feedback || !feedback->is_object())
                    continue;
                if (const Value* likers = fb_path(*feedback, {"likers", "count"}))
                    if (auto n = int_or_none(*likers))
                        info.set("like_count",
                                 Value(static_cast<double>(*n)));
                fb_set_ll(info, "comment_count",
                          fb_int_or_none(*feedback, "total_comment_count"));
                if (auto sc = fb_str_or_none(*feedback, "share_count_reduced"))
                    fb_set_ll(info, "repost_count", parse_count(*sc));
                break;
            }
        }
        Value info_json_ld = fb_search_json_ld(webpage, video_id);
        std::string ld_title;
        {
            std::string base = title ? *title
                               : fb_str(info_json_ld, "title")
                                     ? *fb_str(info_json_ld, "title")
                                     : page_title ? *page_title : "";
            // re.sub(r'\s*\|\s*Facebook$', '', base)
            base = std::regex_replace(
                base, std::regex(R"RE(\s*\|\s*Facebook$)RE"), "");
            if (!base.empty()) ld_title = base;
            else if (description && !description->empty())
                ld_title = fb_replace_all(*description, "\n", " ");
            else
                ld_title = "Facebook video #" + video_id;
        }
        info_json_ld.set("title", Value(ld_title));
        return merge_dicts({info_json_ld, info});
    }

    // Python extract_video_data(instances).
    static std::vector<Value> extract_video_data(const Value& instances) {
        std::vector<Value> out;
        if (!instances.is_array()) return out;
        for (const Value& item : instances.as_array()) {
            // try_get(item, lambda x: x[1][0]) == 'VideoConfig'
            if (!item.is_array() || item.as_array().size() < 3) continue;
            const Value& kind = item.as_array()[1];
            if (!kind.is_array() || kind.as_array().empty() ||
                !kind.as_array()[0].is_string() ||
                kind.as_array()[0].as_string() != "VideoConfig")
                continue;
            const Value& holder = item.as_array()[2];
            if (!holder.is_array() || holder.as_array().empty() ||
                !holder.as_array()[0].is_object())
                continue;
            const Value& video_item = holder.as_array()[0];
            const Value* vid = fb_get(video_item, "video_id");
            if (!vid || !vid->truthy()) continue;
            const Value* data = fb_get(video_item, "videoData");
            if (!data) continue;  // Python KeyError; skip (deviation)
            out.push_back(*data);
        }
        return out;
    }
    static std::vector<Value> extract_from_jsmods_instances(
        const Value& js_data) {
        if (!js_data.truthy()) return {};
        const Value* instances = fb_path(js_data, {"jsmods", "instances"});
        if (!instances || !instances->is_array()) return {};
        return extract_video_data(*instances);
    }

    // Python extract_dash_manifest(vid_data, formats, mpd_url).
    void extract_dash_manifest(const Value& vid_data,
                               std::vector<Value>& formats,
                               const std::optional<std::string>& mpd_url =
                                   std::nullopt) {
        const Value* manifest = fb_path(
            vid_data, {"dash_manifest", "playlist",
                       "dash_manifest_xml_string", "manifest_xml"});
        if (!manifest || !manifest->is_string()) return;
        std::string xml = url_unquote_plus(manifest->as_string());
        auto doc = parse_xml(xml);
        if (!doc) return;  // Python raises; deviation (see header)
        std::optional<std::string> base =
            fb_str(vid_data, "dash_manifest_url")
                ? url_or_none(*fb_str(vid_data, "dash_manifest_url"))
                : mpd_url;
        ManifestDeps deps;
        deps.fetch = ctx.fetch;
        deps.warn = ctx.warn;
        auto fmts = parse_mpd_formats(*doc, std::nullopt,
                                      base ? *base : "", base, deps);
        formats.insert(formats.end(), fmts.begin(), fmts.end());
    }

    // Python process_formats(info).
    static void process_formats(Value& info) {
        Value* formats = info.find("formats");
        if (!formats || !formats->is_array()) return;
        for (Value& f : formats->as_array()) {
            if (!f.is_object()) continue;
            Value* headers = f.find("http_headers");
            if (!headers) {
                f.set("http_headers", Value::object({}));
                headers = f.find("http_headers");
            }
            if (headers->is_object() && !headers->contains("User-Agent"))
                headers->set("User-Agent", Value("facebookexternalhit/1.1"));
            Value* opts = f.find("downloader_options");
            if (!opts) {
                f.set("downloader_options", Value::object({}));
                opts = f.find("downloader_options");
            }
            if (opts->is_object() && !opts->contains("http_chunk_size"))
                opts->set("http_chunk_size",
                          Value(static_cast<double>(250 << 20)));
        }
    }

    // Python yield_all_relay_data(_filter) / extract_relay_data.
    std::vector<Value> yield_all_relay_data(const std::string& filter) {
        std::vector<Value> out;
        std::string pattern = "data-sjs>({.*?" + filter + ".*?})</script>";
        for (const auto& m : findall_regex(pattern, webpage)) {
            if (m.size() < 2) continue;
            auto parsed = parse_json_ie(m[1], video_id, nullptr, false);
            out.push_back(parsed ? *parsed : Value::object({}));
        }
        return out;
    }
    Value extract_relay_data(const std::string& filter) {
        for (const Value& v : yield_all_relay_data(filter))
            if (v.truthy()) return v;
        return Value::object({});
    }
    // Python extract_relay_prefetched_data(_filter, target_keys).
    // Recursive-search replacement for the depth-exact traverse
    // (see header): first __bbox.result.data dict inside a
    // RelayPrefetchedStreamCache subtree, filtered by target_keys.
    Value extract_relay_prefetched_data(
        const std::string& filter,
        const std::vector<std::string>& target_keys = {}) {
        for (const Value& relay : yield_all_relay_data(filter)) {
            std::vector<Value> datas;
            fb_collect_result_data(relay, true, false, datas);
            for (const Value& data : datas) {
                if (target_keys.empty()) return data;
                for (const auto& t : target_keys)
                    if (data.contains(t)) return data;
            }
        }
        return Value::object({});
    }

    // Python parse_graphql_video(video) closure; appends to entries
    // only when formats were found.
    void parse_graphql_video(Value video, std::vector<Value>& entries) {
        std::string v_id = fb_str_or_none(video, "videoId")
                               ? *fb_str_or_none(video, "videoId")
                           : fb_str_or_none(video, "id")
                               ? *fb_str_or_none(video, "id")
                               : video_id;
        const Value* reel_info = fb_path(
            video, {"creation_story", "short_form_video_context",
                    "playback_video"});
        if (reel_info && reel_info->is_object()) {
            Value story = *fb_get(video, "creation_story");
            const Value* owner = fb_path(
                story, {"short_form_video_context", "video_owner"});
            if (owner) story.set("owner", owner->deep_copy());
            for (const auto& [k, v] : reel_info->as_object())
                story.set(k, v.deep_copy());
            video = story;
        }
        std::vector<Value> formats;
        auto quality = [](const std::optional<std::string>& fid) {
            return qualities_quality({"sd", "hd"}, fid ? *fid : "") - 3;
        };
        // Legacy formats.
        const Value* legacy = fb_get(video, "videoDeliveryLegacyFields");
        const Value& fmt_data =
            legacy && legacy->is_object() ? *legacy : video;
        static const std::vector<std::pair<std::string, std::string>>
            kLegacy = {{"playable_url", "sd"},
                       {"playable_url_quality_hd", "hd"},
                       {"playable_url_dash", ""},
                       {"browser_native_hd_url", "hd"},
                       {"browser_native_sd_url", "sd"}};
        for (const auto& [key, format_id] : kLegacy) {
            auto playable_url = fb_str(fmt_data, key);
            if (!playable_url || playable_url->empty()) continue;
            if (determine_ext(*playable_url) ==
                std::optional<std::string>("mpd")) {
                ManifestOpts opts;
                opts.fatal = false;
                auto fmts =
                    ctx.mpd_formats(*playable_url, video_id, opts);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
            } else {
                Value f = Value::object({});
                f.set("format_id", Value(format_id));
                f.set("quality", Value(quality(format_id)));
                f.set("url", Value(*playable_url));
                formats.push_back(f);
            }
        }
        extract_dash_manifest(fmt_data, formats);
        // New videoDeliveryResponse formats.
        const Value* resp = fb_path(
            video, {"videoDeliveryResponseFragment",
                    "videoDeliveryResponseResult"});
        if (resp && resp->is_object()) {
            std::vector<std::optional<std::string>> mpd_urls;
            if (const Value* urls = fb_get(*resp, "dash_manifest_urls");
                urls && urls->is_array())
                for (const Value& u : urls->as_array()) {
                    auto mu = fb_str(u, "manifest_url");
                    mpd_urls.push_back(mu ? url_or_none(*mu)
                                          : std::nullopt);
                }
            std::vector<Value> dash_manifests;
            if (const Value* dms = fb_get(*resp, "dash_manifests");
                dms && dms->is_array())
                for (const Value& dm : dms->as_array()) {
                    const Value* mx = fb_get(dm, "manifest_xml");
                    if (mx && mx->truthy()) dash_manifests.push_back(dm);
                }
            for (size_t i = 0; i < dash_manifests.size(); ++i)
                extract_dash_manifest(
                    dash_manifests[i], formats,
                    i < mpd_urls.size() ? mpd_urls[i] : std::nullopt);
            if (dash_manifests.empty()) {
                for (const auto& mpd_url : mpd_urls) {
                    if (!mpd_url) continue;
                    ManifestOpts opts;
                    opts.fatal = false;
                    auto fmts =
                        ctx.mpd_formats(*mpd_url, video_id, opts);
                    formats.insert(formats.end(), fmts.begin(), fmts.end());
                }
            }
            if (const Value* progs = fb_get(*resp, "progressive_urls");
                progs && progs->is_array()) {
                for (const Value& prog : progs->as_array()) {
                    auto purl = fb_str(prog, "progressive_url");
                    if (!purl || purl->empty()) continue;
                    std::optional<std::string> format_id;
                    if (auto q = fb_path(prog, {"metadata", "quality"});
                        q && q->is_string()) {
                        format_id = q->as_string();
                        std::transform(format_id->begin(), format_id->end(),
                                       format_id->begin(),
                                       [](unsigned char c) {
                                           return std::tolower(c);
                                       });
                    }
                    Value f = Value::object({});
                    fb_set_str(f, "format_id", format_id);
                    f.set("quality", Value(quality(format_id)));
                    f.set("url", Value(*purl));
                    formats.push_back(f);
                }
            }
            if (const Value* hls = fb_get(*resp, "hls_playlist_urls");
                hls && hls->is_array()) {
                for (const Value& h : hls->as_array()) {
                    auto hurl = fb_str(h, "hls_playlist_url");
                    if (!hurl) continue;
                    auto ok = url_or_none(*hurl);
                    if (!ok) continue;
                    M3u8Opts opts;
                    opts.ext = "mp4";
                    opts.fatal = false;
                    opts.m3u8_id = "hls";
                    auto fmts = ctx.m3u8_formats(*ok, video_id, opts);
                    formats.insert(formats.end(), fmts.begin(), fmts.end());
                }
            }
        }
        if (formats.empty()) return;
        // Captions.
        Value automatic_captions = Value::object({});
        Value subtitles = Value::object({});
        bool is_broadcast = false;
        if (const Value* b = fb_get(video, "is_video_broadcast"))
            is_broadcast = b->truthy();
        if (const Value* locales =
                fb_get(video, "video_available_captions_locales");
            locales && locales->is_array()) {
            std::vector<Value> captions;
            for (const Value& c : locales->as_array())
                if (c.is_object() && fb_str(c, "locale")) captions.push_back(c);
            std::sort(captions.begin(), captions.end(),
                      [](const Value& a, const Value& b) {
                          return *fb_str(a, "locale") <
                                 *fb_str(b, "locale");
                      });
            for (const Value& caption : captions) {
                auto curl = fb_str(caption, "captions_url");
                if (!curl || !url_or_none(*curl)) continue;
                std::string lang =
                    fb_str(caption, "localized_language")
                        ? *fb_str(caption, "localized_language")
                        : "und";
                Value subs = Value::object({});
                subs.set("url", Value(*curl));
                subs.set("name",
                         Value(format_field(caption,
                                            Value("localized_country"),
                                            lang + " (%s)",
                                            std::nullopt, lang)));
                Value& target =
                    ((fb_get(caption, "localized_creation_method") &&
                      fb_get(caption, "localized_creation_method")
                          ->truthy()) ||
                     is_broadcast)
                        ? automatic_captions
                        : subtitles;
                std::string locale = *fb_str(caption, "locale");
                if (!target.contains(locale))
                    target.set(locale, Value::array({}));
                target.find(locale)->as_array().push_back(subs);
            }
        }
        auto captions_url = fb_str(video, "captions_url");
        if (captions_url && url_or_none(*captions_url) &&
            !automatic_captions.truthy() && !subtitles.truthy()) {
            std::string locale =
                fb_meta(ctx, {"og:locale", "twitter:locale"}, webpage,
                        "locale")
                    .value_or("en_US");
            Value& target = is_broadcast ? automatic_captions : subtitles;
            target.set(locale, Value::array({Value::object(
                                   {{"url", Value(*captions_url)}})}));
        }
        Value info = Value::object({});
        info.set("id", Value(v_id));
        Value fmts = Value::array({});
        for (const Value& f : formats) fmts.as_array().push_back(f);
        info.set("formats", fmts);
        if (const Value* thumb = fb_path(video, {"thumbnailImage", "uri"});
            thumb && thumb->is_string())
            info.set("thumbnail", *thumb);
        else if (const Value* thumb =
                     fb_path(video, {"preferred_thumbnail", "image", "uri"});
                 thumb && thumb->is_string())
            info.set("thumbnail", *thumb);
        fb_set_str(info, "uploader_id",
                   fb_path(video, {"owner", "id"})
                       ? str_or_none(*fb_path(video, {"owner", "id"}))
                       : std::nullopt);
        std::optional<long long> ts;
        if (const Value* p = fb_get(video, "publish_time")) ts = int_or_none(*p);
        if (!ts)
            if (const Value* p = fb_get(video, "creation_time"))
                ts = int_or_none(*p);
        fb_set_ll(info, "timestamp", ts);
        std::optional<double> duration;
        if (const Value* d = fb_get(video, "playable_duration_in_ms"))
            duration = float_or_none(*d, 1000);
        if (!duration || *duration == 0)
            if (const Value* d = fb_get(video, "length_in_second"))
                duration = float_or_none(*d);
        fb_set_num(info, "duration", duration);
        info.set("automatic_captions", automatic_captions);
        info.set("subtitles", subtitles);
        process_formats(info);
        std::optional<std::string> description;
        if (const Value* d = fb_path(video, {"savable_description", "text"});
            d && d->is_string())
            description = d->as_string();
        if (auto name = fb_str(video, "name"); name && !name->empty()) {
            info.set("title", Value(*name));
            fb_set_str(info, "description", description);
        } else {
            info.set("title",
                     Value(description && !description->empty()
                               ? *description
                               : "Facebook video #" + v_id));
        }
        entries.push_back(info);
    }

    // Python parse_attachment(attachment, key='media').
    void parse_attachment(const Value& attachment,
                          std::vector<Value>& entries,
                          const std::string& key = "media") {
        const Value* media = fb_get(attachment, key);
        if (media && media->is_object() &&
            fb_str(*media, "__typename") ==
                std::optional<std::string>("Video"))
            parse_graphql_video(*media, entries);
    }

    // Relay-prefetched branch of _extract_from_url. Returns the
    // result when prefetched data was found, else nullopt.
    std::optional<Value> extract_relay() {
        Value data = extract_relay_prefetched_data(
            R"FB("(?:dash_manifest|playable_url(?:_quality_hd)?))FB",
            {"video", "event", "nodes", "node", "mediaset"});
        if (!data.truthy()) return std::nullopt;
        std::vector<Value> entries;
        // nodes = variadic(traverse_obj(data, 'nodes', 'node') or [])
        Value nodes = Value::array({});
        if (const Value* n = fb_get(data, "nodes");
            n && n->truthy()) {
            if (n->is_array()) nodes = *n;
            else nodes.as_array().push_back(*n);
        } else if (const Value* n = fb_get(data, "node");
                   n && n->truthy()) {
            if (n->is_array()) nodes = *n;
            else nodes.as_array().push_back(*n);
        }
        // attachments = traverse_obj(nodes, (..., 'comet_sections',
        // 'content', 'story', (None, 'attached_story'),
        // 'attachments', ..., ('styles', 'style_type_renderer',
        // ('throwbackStyles', 'attachment_target_renderer')),
        // 'attachment', {dict}))
        Value attachments = fb_trav_dicts(
            nodes,
            {fb_ell(), fb_k("comet_sections"), fb_k("content"),
             fb_k("story"),
             TravKey::branch({{TravKey::null_key()},
                              {fb_k("attached_story")}}),
             fb_k("attachments"), fb_ell(),
             TravKey::branch({{fb_k("styles")},
                              {fb_k("style_type_renderer")},
                              {fb_k("throwbackStyles"),
                               fb_k("attachment_target_renderer")}}),
             fb_k("attachment"), fb_types({"dict"})});
        if (attachments.is_array()) {
            for (const Value& attachment : attachments.as_array()) {
                Value ns = fb_trav_dicts(
                    attachment,
                    {fb_k("all_subattachments"), fb_k("nodes"), fb_ell(),
                     fb_types({"dict"})});
                if (!ns.truthy())
                    ns = fb_trav_dicts(
                        attachment,
                        {fb_k("target"), fb_k("attachments"), fb_ell(),
                         fb_k("styles"), fb_k("attachment"),
                         fb_types({"dict"})});
                if (ns.is_array())
                    for (const Value& n : ns.as_array())
                        parse_attachment(n, entries);
                parse_attachment(attachment, entries);
            }
        }
        // mediaset edges.
        if (const Value* edges =
                fb_path(data, {"mediaset", "currMedia", "edges"});
            edges && edges->is_array())
            for (const Value& edge : edges->as_array())
                parse_attachment(edge, entries, "node");
        // event cover video / data.video.
        Value video = Value::object({});
        if (const Value* v = fb_path(
                data, {"event", "cover_media_renderer", "cover_video"});
            v && v->is_object() && v->truthy())
            video = *v;
        else if (const Value* v = fb_get(data, "video");
                 v && v->is_object())
            video = *v;
        if (video.truthy()) {
            const Value* atts = fb_path(video, {"story", "attachments"});
            if (!atts || !atts->is_array())
                atts = fb_path(video, {"creation_story", "attachments"});
            if (atts && atts->is_array())
                for (const Value& att : atts->as_array())
                    parse_attachment(att, entries);
            if (entries.empty()) parse_graphql_video(video, entries);
        }
        if (entries.size() > 1) {
            Value arr = Value::array({});
            for (const Value& e : entries) arr.as_array().push_back(e);
            return playlist_result(arr, video_id);
        }
        Value video_info = entries.empty()
                               ? Value::object({{"id", Value(video_id)}})
                               : entries[0];
        Value webpage_info = extract_metadata();
        if (const Value* d = video_info.find("duration");
            d && d->truthy())
            webpage_info.set("duration", *d);
        if (const Value* t = video_info.find("thumbnail");
            t && t->truthy())
            webpage_info.set("thumbnail", *t);
        return merge_dicts({webpage_info, video_info});
    }

    // Python watchparty branch.
    Value extract_watchparty() {
        std::vector<std::pair<std::string, std::vector<std::string>>>
            post_data = {
                {"doc_id", {"3731964053542869"}},
                {"variables",
                 {Value::object({{"livingRoomID", Value(video_id)}})
                      .dump()}}};
        Value prefetched =
            extract_relay_prefetched_data(R"RE("login_data"\s*:\s*{)RE");
        if (prefetched.truthy()) {
            if (const Value* lsd = fb_path(prefetched, {"login_data", "lsd"});
                lsd && lsd->is_object()) {
                auto name = fb_str(*lsd, "name");
                auto value = fb_str_or_none(*lsd, "value");
                if (name && value) post_data.push_back({*name, {*value}});
            }
        }
        Value relay_data =
            extract_relay_data(R"RE(\[\s*"RelayAPIConfigDefaults"\s*,)RE");
        if (const Value* define = fb_get(relay_data, "define");
            define && define->is_array()) {
            for (const Value& d : define->as_array()) {
                if (!d.is_array() || d.as_array().size() < 3) continue;
                if (d.as_array()[0].is_string() &&
                    d.as_array()[0].as_string() ==
                        "RelayAPIConfigDefaults") {
                    if (auto uri = fb_str(d.as_array()[2], "graphURI"))
                        api_graph_uri = *uri;
                }
            }
        }
        auto bytes = urlencode_postdata(post_data);
        std::string body(bytes.begin(), bytes.end());
        auto resp = download_json(
            ctx.fetch, urljoin(url, api_graph_uri).value_or(url), video_id,
            std::nullopt, true, body);
        const Value* living_room =
            resp ? fb_path(*resp, {"data", "living_room"}) : nullptr;
        if (!living_room)
            throw ExtractorError("Unable to extract living room data",
                                 false, "", video_id);
        Value entries = Value::array({});
        if (const Value* edges = fb_path(
                *living_room, {"recap", "watched_content", "edges"});
            edges && edges->is_array()) {
            for (const Value& edge : edges->as_array()) {
                const Value* video = fb_path(edge, {"node", "video"});
                if (!video || !video->is_object()) continue;
                auto v_id = fb_str_or_none(*video, "id");
                if (!v_id || v_id->empty()) continue;
                entries.as_array().push_back(url_result(
                    video_page_url(*v_id), std::string("Facebook"), *v_id,
                    fb_str(*video, "name")));
            }
        }
        return playlist_result(entries, video_id);
    }

    // Python _extract_from_url(url, video_id).
    Value extract_from_url() {
        webpage = fb_webpage(
            ctx, fb_replace_all(url, "://m.facebook.com/",
                                "://www.facebook.com/"),
            video_id);
        std::vector<Value> video_data;
        // handleServerJS / s.handle
        {
            auto src = fb_rx(
                ctx,
                {R"FB(handleServerJS\(({.+})(?:\);|,"))FB",
                 R"RE(\bs\.handle\(({.+?})\);)RE"},
                webpage, "server js data");
            auto server_js = parse_json_ie(src.value_or("{}"), video_id,
                                           nullptr, false);
            if (server_js && server_js->truthy()) {
                const Value* instances = fb_get(*server_js, "instances");
                if (instances)
                    video_data = extract_video_data(*instances);
            }
        }
        // bigPipe pagelets.
        if (video_data.empty()) {
            std::string p1 =
                R"RE(bigPipe\.onPageletArrive\(({.+?})\)\s*;\s*}\s*\)\s*,\s*["']onPageletArrive\s+)RE" +
                std::string(kSupportedPagelets);
            std::string p2 =
                R"RE(bigPipe\.onPageletArrive\(({.*?id\s*:\s*")RE" +
                std::string(kSupportedPagelets) + R"RE(".*?\})\);)RE";
            auto src = fb_rx(ctx, {p1, p2}, webpage, "js data");
            auto server_js = parse_json_ie(
                src.value_or("{}"), video_id,
                [](const std::string& s) { return js_to_json(s); }, false);
            if (server_js)
                video_data = extract_from_jsmods_instances(*server_js);
        }
        // Relay prefetched data.
        if (video_data.empty()) {
            if (auto result = extract_relay()) return *result;
        }
        if (video_data.empty()) {
            auto m = fb_rx(
                ctx,
                {R"RE(class="[^"]*uiInterstitialContent[^"]*"><div>(.*?)</div>)RE"},
                webpage, "interstitial");
            if (m)
                throw ExtractorError(
                    "The video is not available, Facebook said: \"" + *m +
                        "\"",
                    true, "", video_id);
            if (webpage.find(">You must log in to continue") !=
                    std::string::npos ||
                webpage.find("id=\"login_form\"") != std::string::npos ||
                webpage.find("id=\"loginbutton\"") != std::string::npos)
                FacebookBase::raise_login_required();
        }
        if (video_data.empty() &&
            url.find("/watchparty/") != std::string::npos)
            return extract_watchparty();
        // Tahoe fallback. Deviation: impersonate='chrome-99' /
        // require_impersonation=_is_logged_in not expressible; plain
        // injected-fetcher POST (see header).
        if (video_data.empty()) {
            std::string tahoe_url =
                fb_replace_all(kTahoeTemplate, "%s", video_id);
            std::vector<std::pair<std::string, std::vector<std::string>>>
                post = {
                    {"__a", {"1"}},
                    {"__pc",
                     {fb_rx(ctx,
                            {R"RE(pkg_cohort["']\s*:\s*["'](.+?)["'])RE"},
                            webpage, "pkg cohort")
                          .value_or("PHASED:DEFAULT")}},
                    {"__rev",
                     {fb_rx(ctx,
                            {R"RE(client_revision["']\s*:\s*(\d+),)RE"},
                            webpage, "client revision")
                          .value_or("3944515")}},
                    {"fb_dtsg",
                     {fb_rx(ctx,
                            {R"RE("DTSGInitialData"\s*,\s*\[\]\s*,\s*{\s*"token"\s*:\s*"([^"]+)")RE"},
                            webpage, "dtsg token")
                          .value_or("")}}};
            auto bytes = urlencode_postdata(post);
            std::string body(bytes.begin(), bytes.end());
            auto tahoe_data = download_webpage(
                ctx.fetch, tahoe_url, video_id, std::nullopt, true, body,
                {{"Content-Type", "application/x-www-form-urlencoded"}});
            if (!tahoe_data)
                throw ExtractorError("Unable to download webpage", false,
                                     "", video_id);
            auto src = fb_rx(ctx, {R"RE(for\s+\(\s*;\s*;\s*\)\s*;(.+))RE"},
                             *tahoe_data, "tahoe js data");
            auto tahoe_js = parse_json_ie(src.value_or("{}"), video_id,
                                          nullptr, false);
            if (tahoe_js)
                video_data = extract_from_jsmods_instances(*tahoe_js);
        }
        if (video_data.empty()) {
            if (FacebookBase::is_logged_in())
                throw ExtractorError("No video found", false, "", video_id);
            Value post_data =
                FacebookBase::parse_all_data_sjs(webpage, video_id);
            TraverseOptions o;
            o.get_all = false;
            Value age_gated = traverse_obj(
                post_data,
                TravPath{fb_k("require"), fb_ell(), fb_ell(), fb_ell(),
                         fb_k("__bbox"), fb_k("require"), fb_ell(),
                         fb_ell(), fb_ell(), fb_k("initialRouteInfo"),
                         fb_k("route"), fb_k("rootView"), fb_k("props"),
                         fb_k("is_age_gated"), fb_types({"bool"})},
                o);
            bool gated = age_gated.is_bool() && age_gated.as_bool();
            if (!gated) {
                // Manual fallback for shallower nestings of the
                // same flag (traverse path is depth-exact).
                for (const Value& v :
                     fb_collect_key(post_data, "is_age_gated"))
                    if (v.is_bool() && v.as_bool()) gated = true;
            }
            if (gated)
                FacebookBase::raise_login_required(
                    "This video is age-restricted and requires "
                    "authentication");
            throw ExtractorError(
                "No video found. Check if this post is accessible in "
                "your browser without being logged-in. If it is not, "
                "then use --cookies-from-browser or --cookies for "
                "the authentication. Otherwise, if the post is "
                "accessible in browser without being logged-in, "
                "please report this issue",
                true, "", video_id);
        }
        if (video_data.size() > 1) {
            Value entries = Value::array({});
            for (const Value& v : video_data) {
                if (!v.is_array() || v.as_array().empty() ||
                    !v.as_array()[0].is_object())
                    continue;
                auto video_url = fb_str(v.as_array()[0], "video_url");
                if (!video_url || video_url->empty()) continue;
                entries.as_array().push_back(url_result(
                    urljoin(url, *video_url).value_or(*video_url),
                    std::string("Facebook"),
                    fb_str_or_none(v.as_array()[0], "video_id")));
            }
            return playlist_result(entries, video_id);
        }
        // Single VideoConfig videoData list.
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        const Value& data_list = video_data[0];
        if (data_list.is_array()) {
            for (const Value& f_in : data_list.as_array()) {
                if (!f_in.is_object()) continue;
                // format_id = f['stream_type'] (KeyError upstream;
                // missing -> skipped, deviation)
                auto format_id = fb_str(f_in, "stream_type");
                if (!format_id) continue;
                for (const char* quality : {"sd", "hd"}) {
                    for (const char* src_type : {"src", "src_no_ratelimit"}) {
                        auto src = fb_str(
                            f_in, std::string(quality) + "_" + src_type);
                        if (!src || src->empty()) continue;
                        int preference =
                            *format_id == "progressive" ? -10 : -3;
                        if (std::string(quality) == "hd") preference += 1;
                        Value f = Value::object({});
                        f.set("format_id",
                              Value(*format_id + "_" + quality + "_" +
                                    src_type));
                        f.set("url", Value(*src));
                        f.set("quality", Value(preference));
                        if (std::string(quality) == "hd")
                            f.set("height", Value(720));
                        formats.push_back(f);
                    }
                }
                extract_dash_manifest(f_in, formats);
                if (auto subs = fb_str(f_in, "subtitles_src");
                    subs && !subs->empty()) {
                    if (!subtitles.contains("en"))
                        subtitles.set("en", Value::array({}));
                    subtitles.find("en")->as_array().push_back(
                        Value::object({{"url", Value(*subs)}}));
                }
            }
        }
        Value info = Value::object({});
        info.set("id", Value(video_id));
        Value fmts = Value::array({});
        for (const Value& f : formats) fmts.as_array().push_back(f);
        info.set("formats", fmts);
        info.set("subtitles", subtitles);
        process_formats(info);
        // info_dict.update(extract_metadata(webpage)): metadata
        // keys win, except id/formats/subtitles which metadata
        // does not carry (title always present there).
        Value metadata = extract_metadata();
        if (metadata.is_object())
            for (const auto& [k, v] : metadata.as_object())
                info.set(k, v.deep_copy());
        return info;
    }
};

class FacebookIE : public InfoExtractor, public FacebookBase {
public:
    std::string ie_key() const override { return "Facebook"; }
    std::string valid_url() const override {
        // Flattened (?x) upstream pattern, otherwise verbatim.
        return R"RE((?:https?://(?:[\w-]+\.)?(?:facebook\.com|facebookwkhpilnemxj7asaniu7vnjjbiltxjqhye3mhbshg7kx5tfyd\.onion)/(?:[^#]*?\#!/)?(?:(?:permalink\.php|video/video\.php|photo\.php|video\.php|video/embed|story\.php|watch(?:/live)?/?)\?(?:.*?)(?:v|video_id|story_fbid)=|[^/]+/videos/(?:[^/]+/)?|[^/]+/posts/|events/(?:[^/]+/)?|groups/[^/]+/(?:permalink|posts)/(?:[\da-f]+/)?|watchparty/)|facebook:)(?P<id>pfbid[A-Za-z0-9]+|\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto video_id = match_id(url);
        if (!video_id) throw UnsupportedError(url);
        std::string real_url =
            fb_starts_with(url, "facebook:")
                ? fb_replace_all(FacebookImpl::kVideoPageTemplate, "%s",
                                 *video_id)
                : url;
        FacebookImpl impl{ctx, real_url, *video_id, ""};
        return impl.extract_from_url();
    }
};

// ---- FacebookPluginsVideoIE ----
// Deviation: none beyond ie_key-form url_result ('Facebook' for
// FacebookIE.ie_key()).
class FacebookPluginsVideoIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "FacebookPluginsVideo"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:[\w-]+\.)?facebook\.com/plugins/video\.php\?.*?\bhref=(?P<id>https.+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext&) override {
        auto id = match_id(url);
        if (!id) throw UnsupportedError(url);
        // urllib.parse.unquote (not unquote_plus: '+' stays).
        return url_result(url_unquote(*id), std::string("Facebook"));
    }
};

// ---- FacebookRedirectURLIE ----
// Deviation: none. IE_DESC=False (do not list) has no registry
// counterpart; registration is unaffected.
class FacebookRedirectURLIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "FacebookRedirectURL"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:[\w-]+\.)?facebook\.com/flx/warn[/?])RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext&) override {
        // parse_qs(url).get('u', [None])[-1], url_or_none.
        std::optional<std::string> redirect;
        QueryParams qs = parse_qs(url);
        if (const auto* u = qs.get("u"); u && !u->empty())
            redirect = url_or_none(u->back());
        if (!redirect)
            throw ExtractorError("Invalid facebook redirect URL", true);
        return url_result(*redirect);
    }
};

// ---- FacebookReelIE ----
// Deviation: none beyond ie_key-form url_result.
class FacebookReelIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "FacebookReel"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:[\w-]+\.)?facebook\.com/reel/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext&) override {
        auto video_id = match_id(url);
        if (!video_id) throw UnsupportedError(url);
        return url_result(
            "https://m.facebook.com/watch/?v=" + *video_id + "&_rdr",
            std::string("Facebook"), *video_id);
    }
};

// ---- FacebookAdsIE ----
// Deviations: _download_fb_webpage_and_verify client-challenge
// (_rd_verify) flow stubbed out -- the injected fetcher does not
// surface HTTP status/reason (see header). Markup/title/description
// traverse lambdas replicated manually; null keys dropped; an
// entry list of 0 keeps only the page-level info (upstream: id +
// title/description/uploader... with no formats/entries).
class FacebookAdsIE : public InfoExtractor, public FacebookBase {
public:
    std::string ie_key() const override { return "FacebookAds"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:[\w-]+\.)?facebook\.com/ads/library/?\?(?:[^#]+&)?id=(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto video_id = match_id(url);
        if (!video_id) throw UnsupportedError(url);
        std::string webpage = fb_webpage(ctx, url, *video_id);
        Value post_data = parse_all_data_sjs(webpage, *video_id);
        // data = get_first(post_data, ('require', ..., ..., ...,
        // '__bbox', 'require', ..., ..., ..., (('__bbox', 'result',
        // 'data', 'ad_library_main', 'deeplink_ad_archive_result',
        // 'deeplink_ad_archive'), ('entryPointRoot', 'otherProps',
        // 'deeplinkAdCard')), 'snapshot', {dict}))
        Value data;
        {
            auto snapshots = fb_trav_dicts(
                post_data,
                {fb_ell(), fb_k("require"), fb_ell(), fb_ell(), fb_ell(),
                 fb_k("__bbox"), fb_k("require"), fb_ell(), fb_ell(),
                 fb_ell(),
                 TravKey::branch(
                     {{fb_k("__bbox"), fb_k("result"), fb_k("data"),
                       fb_k("ad_library_main"),
                       fb_k("deeplink_ad_archive_result"),
                       fb_k("deeplink_ad_archive")},
                      {fb_k("entryPointRoot"), fb_k("otherProps"),
                       fb_k("deeplinkAdCard")}}),
                 fb_k("snapshot")});
            if (snapshots.is_array() && !snapshots.as_array().empty())
                data = snapshots.as_array()[0];
        }
        if (!data.truthy()) {
            // Manual fallback: any deeplink_ad_archive / deeplinkAdCard
            // snapshot dict (traverse path is depth-exact).
            for (const char* key :
                 {"deeplink_ad_archive", "deeplinkAdCard"}) {
                for (const Value& holder : fb_collect_key(post_data, key)) {
                    if (const Value* snap = fb_get(holder, "snapshot");
                        snap && snap->is_object() && snap->truthy()) {
                        data = *snap;
                        break;
                    }
                }
                if (data.truthy()) break;
            }
        }
        if (!data.truthy())
            throw ExtractorError("Unable to extract ad data", false, "",
                                 *video_id);
        std::optional<std::string> title = fb_str(data, "title");
        if (!title || title->empty() || *title == "{{product.name}}") {
            // join_nonempty('display_format', 'page_name',
            // delim=' by ', from_dict=data)
            std::string joined = join_nonempty(
                {fb_str_or_none(data, "display_format"),
                 fb_str_or_none(data, "page_name")},
                " by ");
            title = joined.empty() ? std::nullopt
                                   : std::optional<std::string>(joined);
        }
        // markup: body.__m id -> post_data ... '__bbox' 'markup'
        // lambda k startswith markup_id, ..., '__html' clean_html,
        // not startswith '{{product.'
        std::optional<std::string> markup;
        if (const Value* mid = fb_path(data, {"body", "__m"});
            mid && mid->is_string()) {
            for (const Value& markup_obj :
                 fb_collect_key(post_data, "markup")) {
                if (!markup_obj.is_object()) continue;
                for (const auto& [k, v] : markup_obj.as_object()) {
                    if (!fb_starts_with(k, mid->as_string())) continue;
                    for (const Value& html :
                         fb_collect_key(v, "__html")) {
                        if (!html.is_string()) continue;
                        auto cleaned = clean_html(html.as_string());
                        if (cleaned && !cleaned->empty() &&
                            !fb_starts_with(*cleaned, "{{product.")) {
                            markup = cleaned;
                            break;
                        }
                    }
                    if (markup) break;
                }
                if (markup) break;
            }
        }
        Value info = Value::object({});
        fb_set_str(info, "title", title);
        fb_set_str(info, "description", markup);
        // merge_dicts({title, description: markup}, traverse(data,
        // {description: ((body.text, link_description), filter
        // not {{product.), uploader: page_name, ...})): first
        // non-None wins, '' replaced by later string.
        Value rest = Value::object({});
        {
            std::optional<std::string> desc;
            if (const Value* t = fb_path(data, {"body", "text"});
                t && t->is_string())
                desc = t->as_string();
            if (!desc || fb_starts_with(*desc, "{{product.")) {
                auto ld = fb_str(data, "link_description");
                desc = (ld && !fb_starts_with(*ld, "{{product."))
                           ? ld
                           : std::nullopt;
            }
            fb_set_str(rest, "description", desc);
        }
        fb_set_str(rest, "uploader", fb_str(data, "page_name"));
        fb_set_str(rest, "uploader_id", fb_str_or_none(data, "page_id"));
        if (auto uri = fb_str(data, "page_profile_uri"))
            fb_set_str(rest, "uploader_url", url_or_none(*uri));
        fb_set_ll(rest, "like_count",
                  fb_int_or_none(data, "page_like_count"));
        info = merge_dicts({info, rest});
        // entries from videos/cards with any format URL.
        static const std::vector<
            std::tuple<std::string, std::string, std::optional<std::string>>>
            kFormatsMap = {
                {"watermarked_video_sd_url", "sd-wmk", "SD, watermarked"},
                {"video_sd_url", "sd", std::nullopt},
                {"watermarked_video_hd_url", "hd-wmk", "HD, watermarked"},
                {"video_hd_url", "hd", std::nullopt},
            };
        auto extract_formats = [&](const Value& video_dict) {
            Value formats = Value::array({});
            if (!video_dict.is_object()) return formats;
            // traverse dict.items filtered to _FORMATS_MAP keys with
            // url_or_none values: entry insertion order preserved.
            for (const auto& [key, value] : video_dict.as_object()) {
                for (size_t i = 0; i < kFormatsMap.size(); ++i) {
                    if (std::get<0>(kFormatsMap[i]) != key) continue;
                    if (!value.is_string() || !url_or_none(value.as_string()))
                        continue;
                    Value f = Value::object({});
                    f.set("format_id", Value(std::get<1>(kFormatsMap[i])));
                    fb_set_str(f, "format_note",
                               std::get<2>(kFormatsMap[i]));
                    f.set("url", Value(value.as_string()));
                    f.set("ext", Value("mp4"));
                    f.set("quality", Value(static_cast<int>(i)));
                    formats.as_array().push_back(f);
                }
            }
            return formats;
        };
        std::vector<Value> entries;
        {
            const Value* list = fb_get(data, "videos");
            if (!list || !list->is_array() || list->as_array().empty())
                list = fb_get(data, "cards");
            if (list && list->is_array()) {
                int idx = 0;
                for (const Value& entry : list->as_array()) {
                    bool any_url = false;
                    for (const auto& [key, fid, note] : kFormatsMap) {
                        (void)fid;
                        (void)note;
                        if (auto u = fb_str(entry, key);
                            u && url_or_none(*u))
                            any_url = true;
                    }
                    if (!any_url) continue;
                    ++idx;
                    Value e = Value::object({});
                    e.set("id", Value(*video_id + "_" +
                                      std::to_string(idx)));
                    auto etitle = fb_str(entry, "title");
                    fb_set_str(e, "title",
                               etitle && !etitle->empty() ? etitle : title);
                    std::optional<std::string> edesc;
                    if (const Value* t = fb_path(entry, {"body"});
                        t && t->is_string())
                        edesc = t->as_string();
                    if (!edesc)
                        edesc = fb_str(entry, "link_description");
                    if (!edesc) edesc = fb_str(info, "description");
                    fb_set_str(e, "description", edesc);
                    if (auto thumb =
                            fb_str(entry, "video_preview_image_url"))
                        fb_set_str(e, "thumbnail", url_or_none(*thumb));
                    e.set("formats", extract_formats(entry));
                    entries.push_back(e);
                }
            }
        }
        if (entries.size() == 1) {
            for (const auto& [k, v] : entries[0].as_object())
                info.set(k, v.deep_copy());
        } else if (entries.size() > 1) {
            fb_set_str(info, "title", fb_str(entries[0], "title"));
            Value arr = Value::array({});
            for (const Value& e : entries) arr.as_array().push_back(e);
            info.set("entries", arr);
            info.set("_type", Value("playlist"));
        }
        info.set("id", Value(*video_id));
        return info;
    }
};

}  // namespace

// Registration order: upstream file order. NOT load-bearing among
// these five (patterns mutually disjoint; see header + oracle
// dispatch proof, including reversed order). Coordinator: call
// from register_group42_extractors.
void register_facebook_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<FacebookIE>());
    out.push_back(std::make_shared<FacebookPluginsVideoIE>());
    out.push_back(std::make_shared<FacebookRedirectURLIE>());
    out.push_back(std::make_shared<FacebookReelIE>());
    out.push_back(std::make_shared<FacebookAdsIE>());
}

// ===== globalplayer =====
// Site extractors, group 42 (draft portion): GlobalPlayer
// (globalplayer.py, 243 lines upstream).
// See extractor_base.hpp / extractors_group40.cpp for the conventions.
// Deviations from Python are noted inline and in the header block
// below. No hardcoded secrets and no login/auth exist upstream in
// globalplayer.py; no placeholders are needed. The
// bff-web-guacamole.musicradio.com host is a public API host sent by
// every web client, kept as upstream.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into
// extractors_group42.cpp inside `namespace ytdlp { namespace { ... } }`
// and calling register_globalplayer_extractors() from
// register_group42_extractors(). It includes only public helper
// headers; no core/shared files were edited for this draft. No
// GlobalPlayer extractor exists elsewhere in the tree (checked
// extractors_group*.cpp), so there is no cross-group ordering
// constraint beyond the relative order below.
//
// Classes (5 registered, upstream file order; verified against
// yt_dlp/extractor/_extractors.py, which lists the same five):
//   GlobalPlayerLive          (no IE_NAME override upstream)
//   GlobalPlayerLivePlaylist  (no IE_NAME override upstream)
//   GlobalPlayerAudio         (no IE_NAME override upstream)
//   GlobalPlayerAudioEpisode  (no IE_NAME override upstream)
//   GlobalPlayerVideo         (no IE_NAME override upstream)
// GlobalPlayerBaseIE is a plain struct (not registered), following
// the group32/34/36/38/40 base-struct precedent; concrete classes
// inherit InfoExtractor + the base struct. ie_key() is the class
// name without 'IE'; since upstream has no IE_NAME override,
// IE_NAME == ie_key() for every class here, so the Audio entries'
// extractor / extractor_key pair are both
// 'GlobalPlayerAudioEpisode', exactly as upstream emits.
//
// Registration order is NOT load-bearing among these five (unlike
// group38/40): no suitable() override and no lookaround exist
// upstream, and the _VALID_URL patterns are mutually disjoint.
// The first path segment already separates Live (live/),
// LivePlaylist (playlists/) and Video (videos/) from Audio /
// AudioEpisode (podcasts/ or catchup/<station>/<region>/), and
// Audio vs AudioEpisode are separated by Audio's trailing
// /?(?:$|[?#]) anchor: /podcasts/episodes/<id> and
// /catchup/lbc/uk/episodes/<id> would need Audio's id group to be
// 'episodes' followed by end/?/#, but a further /<id> follows, so
// only AudioEpisode matches. Dropping that anchor WOULD make order
// load-bearing (Audio would steal episode URLs with id='episodes');
// keep the patterns verbatim. Upstream file order is kept anyway.
// The oracle proves dispatch in both Audio/AudioEpisode orders.
// Note the unanchored tails are upstream's: Live requires a second
// segment (/live/<station>/<region>, region not captured; a bare
// /live/<station>/ does not match), while LivePlaylist / Video
// match a prefix (/videos/<id>/anything still matches, re.match
// semantics via suitable()).
//
// Other deviations (also noted inline at each extractor):
//  - Audio entries are eager: upstream _entries() is a lazy
//    generator fetching one playables JSON per block on consumption;
//    here all entries are fetched up front (accepted group
//    convention). A kGpMaxEntries safety cap (10000) truncates a
//    pathological blocks list with a warning via ctx.warn; upstream
//    has no cap. There is no pagination upstream to cap.
//  - Because entries are eager, a bad block (missing/non-scalar id,
//    failed playables fetch, no usable playback URL) aborts the
//    whole playlist with ExtractorError; upstream would yield the
//    preceding entries first and raise only when the bad entry is
//    consumed. No partial playlist is returned here.
//  - Null-valued keys Python would emit are dropped (thumbnail /
//    description / title everywhere, Video url, LivePlaylist url
//    when streamUrl is null). traverse_obj dict paths already drop
//    None results; the manual merges below do the same. Always-
//    present upstream keys stay: id, ext/vcodec/is_live where
//    upstream sets them, entries, webpage_url/extractor pair.
//  - Python KeyError/IndexError/TypeError paths become
//    ExtractorError instead of crashing: missing/non-object
//    props/pageProps, station/playlistData/podcastInfo/catchup*/
//    podcastEpisode/catchupEpisode containers, station id,
//    streamUrl, metadata/blocks keys, blocks[1].items not a list
//    of >= 2 blocks, entry id. Containers Python only traverses
//    (metadata, videoData, playables JSON) are NOT required to be
//    objects, matching traverse_obj on a non-dict (fields drop /
//    playback require fires).
//  - Non-string scalar ids (station id, entry id) are stringified
//    (str_or_none) where the playables URL / result id need a
//    string; upstream would keep a numeric id numeric in the result
//    and f-string it into the URL (same URL). A dict/list id throws
//    here; upstream would f-string its repr into the URL. An empty-
//    string id is kept, as upstream would fetch playables/ .
//  - LivePlaylist streamUrl is copied verbatim (no url_or_none,
//    as upstream): a relative/invalid/empty string stays, and a
//    non-string scalar stays as-is; only null is dropped (above).
//  - _get_playback_url keeps upstream's exact filter: canUse must
//    be the string 'true' (bool true / 'True' do not count), the
//    first canUse entry whose url survives url_or_none wins, and
//    no usable entry raises ExtractorError('Unable to extract
//    playback URL') via traverse require, as upstream. Junk
//    playback entries (non-dicts) are skipped by the filter, as
//    upstream's lambda exceptions are swallowed by traverse_obj.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DGP42_STANDALONE_MAIN -I<tree>/src -I<tree>/tests
//     group42_draft_globalplayer.cpp
//     group42_draft_globalplayer_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_globalplayer42


namespace {

// Eager-entries safety cap (see header). No pagination upstream.
const size_t kGpMaxEntries = 10000;
// Python: f'https://bff-web-guacamole.musicradio.com/playables/{id}'
const char* kGpPlayablesBase =
    "https://bff-web-guacamole.musicradio.com/playables/";

// ---- small Value helpers (gp_-prefixed) ----

const Value* gp_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
// Named group of _VALID_URL, nullopt when absent/unmatched/empty.
std::optional<std::string> gp_group(
    const std::map<std::string, std::string>& groups, const char* key) {
    auto it = groups.find(key);
    if (it == groups.end() || it->second.empty()) return std::nullopt;
    return it->second;
}
// Python parent[key] where the result is subscripted again:
// KeyError/TypeError -> ExtractorError (see header).
Value gp_require_obj(const Value& parent, const std::string& key,
                     const std::string& video_id) {
    const Value* v = gp_get(parent, key);
    if (!v || !v->is_object())
        throw ExtractorError("Unable to extract " + key, false, "",
                             video_id);
    return v->deep_copy();
}
// Python parent[key] where the result is only traversed / copied.
Value gp_require_value(const Value& parent, const std::string& key,
                       const std::string& video_id) {
    const Value* v = gp_get(parent, key);
    if (!v)
        throw ExtractorError("Unable to extract " + key, false, "",
                             video_id);
    return v->deep_copy();
}
// Scalar id -> string for the playables URL / result id. Missing or
// dict/list -> ExtractorError (see header); '' is kept.
std::string gp_id_str(const Value& parent, const std::string& key,
                      const std::string& video_id) {
    const Value* v = gp_get(parent, key);
    auto s = v ? str_or_none(*v) : std::nullopt;
    if (!s)
        throw ExtractorError("Unable to extract " + key, false, "",
                             video_id);
    return *s;
}

// {url_or_none} as a traverse transform.
TravKey gp_url_or_none_key() {
    return TravKey::transform(
        [](const Value& v) -> std::optional<Value> {
            if (!v.is_string()) return std::nullopt;
            auto u = url_or_none(v.as_string());
            if (!u) return std::nullopt;
            return Value(*u);
        });
}
// traverse_obj(meta, {result_key: path, ...}) merged into out.
// The dict traverse already drops None results (null-drop
// convention); an all-None dict merges nothing.
void gp_merge_traversed(
    Value& out, const Value& meta,
    const std::vector<std::pair<std::string, TravPath>>& fields) {
    std::vector<std::pair<Value, TravPath>> entries;
    for (const auto& f : fields)
        entries.push_back({Value(f.first), f.second});
    Value got = traverse_obj(
        meta, TravPath{TravKey::dict_key(std::move(entries))});
    if (!got.is_object()) return;
    for (const auto& kv : got.as_object())
        out.set(kv.first, kv.second.deep_copy());
}
// The thumbnail/description/title triple shared by Audio (playlist
// and entries), AudioEpisode and Video:
//   thumbnail: ('image', 'url', {url_or_none})
//   description: ('description', {str}), title: ('title', {str})
void gp_merge_image_meta(Value& out, const Value& meta) {
    gp_merge_traversed(out, meta,
                       {{"thumbnail",
                         {TravKey::str_key("image"),
                          TravKey::str_key("url"),
                          gp_url_or_none_key()}},
                        {"description",
                         {TravKey::str_key("description"),
                          TravKey::types({"str"})}},
                        {"title",
                         {TravKey::str_key("title"),
                          TravKey::types({"str"})}}});
}

// ---- GlobalPlayerBaseIE (plain struct, not registered) ----
struct GlobalPlayerBase {
    // Python _get_page_props: download webpage, then
    // _search_nextjs_data(...)['props']['pageProps'].
    static Value get_page_props(ExtractContext& ctx,
                                const std::string& url,
                                const std::string& video_id) {
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        Value nextjs = search_nextjs_data(*webpage, video_id, true,
                                          std::nullopt, ctx.warn);
        Value props = gp_require_obj(nextjs, "props", video_id);
        return gp_require_obj(props, "pageProps", video_id);
    }

    // Python _get_playback_url: traverse_obj(data, ('playback',
    // lambda _, v: v['canUse'] == 'true', 'url', {url_or_none},
    // any, {require('playback URL')})). traverse_obj converts the
    // require failure to ExtractorError, as upstream.
    static std::string get_playback_url(const Value& data) {
        Value got = traverse_obj(
            data,
            TravPath{TravKey::str_key("playback"),
                     TravKey::func_key(
                         [](const Value&, const Value& v) {
                             const Value* can_use = gp_get(v, "canUse");
                             return can_use && can_use->is_string() &&
                                    can_use->as_string() == "true";
                         }),
                     TravKey::str_key("url"), gp_url_or_none_key(),
                     TravKey::any_key(),
                     TravKey::transform(make_require("playback URL"))});
        if (!got.is_string())
            throw ExtractorError("Unable to extract playback URL");
        return got.as_string();
    }

    // Python _download_json(f'.../playables/{id}', video_id[, note]).
    // The id is interpolated verbatim, as upstream's f-string does.
    static Value download_playables(
        ExtractContext& ctx, const std::string& playable_id,
        const std::string& video_id,
        const std::optional<std::string>& errnote = std::nullopt) {
        auto data = ctx.json(kGpPlayablesBase + playable_id, video_id,
                             true, errnote);
        if (!data)
            throw ExtractorError("Unable to download JSON", false, "",
                                 video_id);
        return *data;
    }
};

// ---- GlobalPlayerLiveIE ----
// Deviation: none beyond the header (station id stringified,
// null-drop on thumbnail/description/title).
class GlobalPlayerLiveIE : public InfoExtractor,
                           public GlobalPlayerBase {
public:
    std::string ie_key() const override {
        return "GlobalPlayerLive";
    }
    std::string valid_url() const override {
        return R"RE(https?://www\.globalplayer\.com/live/(?P<id>\w+)/\w+)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        // video_id is the station slug; the result id is the
        // station id from pageProps, as upstream.
        std::string video_id = match_id(url).value_or("");
        Value props = get_page_props(ctx, url, video_id);
        Value meta = gp_require_obj(props, "station", video_id);
        std::string station_id = gp_id_str(meta, "id", video_id);
        Value data = download_playables(ctx, station_id, video_id);

        Value out = Value::object({});
        out.set("id", Value(station_id));
        out.set("url", Value(get_playback_url(data)));
        out.set("ext", Value("aac"));
        out.set("vcodec", Value("none"));
        out.set("is_live", Value(true));
        gp_merge_traversed(
            out, meta,
            {{"thumbnail",
              {TravKey::str_key("brandLogo"), gp_url_or_none_key()}},
             {"description",
              {TravKey::str_key("tagline"), TravKey::types({"str"})}},
             {"title",
              {TravKey::str_key("name"), TravKey::types({"str"})}}});
        return out;
    }
};

// ---- GlobalPlayerLivePlaylistIE ----
// Deviation: streamUrl copied verbatim, null dropped (see header).
class GlobalPlayerLivePlaylistIE : public InfoExtractor,
                                   public GlobalPlayerBase {
public:
    std::string ie_key() const override {
        return "GlobalPlayerLivePlaylist";
    }
    std::string valid_url() const override {
        return R"RE(https?://www\.globalplayer\.com/playlists/(?P<id>\w+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        Value props = get_page_props(ctx, url, video_id);
        Value meta = gp_require_obj(props, "playlistData", video_id);
        Value stream_url =
            gp_require_value(meta, "streamUrl", video_id);

        Value out = Value::object({});
        if (!stream_url.is_null()) out.set("url", stream_url);
        out.set("ext", Value("aac"));
        out.set("vcodec", Value("none"));
        out.set("id", Value(video_id));
        out.set("is_live", Value(true));
        gp_merge_traversed(
            out, meta,
            {{"thumbnail",
              {TravKey::str_key("image"), gp_url_or_none_key()}},
             {"description",
              {TravKey::str_key("description"),
               TravKey::types({"str"})}},
             {"title",
              {TravKey::str_key("title"), TravKey::types({"str"})}}});
        return out;
    }
};

// ---- GlobalPlayerAudioIE ----
// Deviation: entries eager + capped, bad block aborts (see header).
class GlobalPlayerAudioIE : public InfoExtractor,
                            public GlobalPlayerBase {
public:
    std::string ie_key() const override {
        return "GlobalPlayerAudio";
    }
    std::string valid_url() const override {
        return R"RE(https?://www\.globalplayer\.com/(?P<path>(?P<podcast>podcasts)/|catchup/\w+/\w+/)(?P<id>\w+)/?(?:$|[?#]))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string video_id = gp_group(groups, "id").value_or("");
        std::string path = gp_group(groups, "path").value_or("");
        bool podcast = gp_group(groups, "podcast").has_value();

        Value props = get_page_props(ctx, url, video_id);
        Value container;
        if (podcast) {
            container =
                gp_require_obj(props, "podcastInfo", video_id);
        } else if (props.contains("catchupShow")) {
            // Key presence decides, as upstream: a present-but-null
            // catchupShow does not fall back to catchupInfo.
            container =
                gp_require_obj(props, "catchupShow", video_id);
        } else {
            container =
                gp_require_obj(props, "catchupInfo", video_id);
        }
        Value meta = gp_require_value(container, "metadata", video_id);
        // blocks[1]['items']; blocks[0] is ignored, as upstream.
        Value blocks = gp_require_value(container, "blocks", video_id);
        if (!blocks.is_array() || blocks.as_array().size() < 2 ||
            !blocks.as_array()[1].is_object())
            throw ExtractorError("Unable to extract blocks", false, "",
                                 video_id);
        Value items = gp_require_value(blocks.as_array()[1], "items",
                                       video_id);
        if (!items.is_array())
            throw ExtractorError("Unable to extract items", false, "",
                                 video_id);

        Value::Array entries;
        size_t count = items.as_array().size();
        if (count > kGpMaxEntries) {
            if (ctx.warn)
                ctx.warn("GlobalPlayerAudio: truncating entries at " +
                         std::to_string(kGpMaxEntries) +
                         " (safety cap)");
            count = kGpMaxEntries;
        }
        for (size_t i = 0; i < count; ++i) {
            const Value& block = items.as_array()[i];
            std::string entry_id = gp_id_str(block, "id", video_id);
            Value data = download_playables(
                ctx, entry_id, video_id,
                "Downloading metadata JSON for " + entry_id);
            Value entry = Value::object({});
            entry.set("id", Value(entry_id));
            entry.set("url", Value(get_playback_url(data)));
            entry.set("vcodec", Value("none"));
            // IE_NAME == ie_key() upstream (no override).
            entry.set("extractor", Value("GlobalPlayerAudioEpisode"));
            entry.set("extractor_key",
                      Value("GlobalPlayerAudioEpisode"));
            entry.set("webpage_url",
                      Value("https://www.globalplayer.com/" + path +
                            "episodes/" + entry_id));
            gp_merge_image_meta(entry, block);
            entries.push_back(std::move(entry));
        }

        Value out = Value::object({});
        out.set("_type", Value("playlist"));
        out.set("id", Value(video_id));
        out.set("entries", Value(std::move(entries)));
        gp_merge_image_meta(out, meta);
        return out;
    }
};

// ---- GlobalPlayerAudioEpisodeIE ----
// Deviation: none beyond the header. No ext upstream (the mp3/m4a
// in upstream tests is derived downstream from the URL).
class GlobalPlayerAudioEpisodeIE : public InfoExtractor,
                                   public GlobalPlayerBase {
public:
    std::string ie_key() const override {
        return "GlobalPlayerAudioEpisode";
    }
    std::string valid_url() const override {
        return R"RE(https?://www\.globalplayer\.com/(?:(?P<podcast>podcasts)|catchup/\w+/\w+)/episodes/(?P<id>\w+)/?(?:$|[?#]))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        std::string video_id = gp_group(groups, "id").value_or("");
        bool podcast = gp_group(groups, "podcast").has_value();

        Value props = get_page_props(ctx, url, video_id);
        Value container = gp_require_obj(
            props, podcast ? "podcastEpisode" : "catchupEpisode",
            video_id);
        Value meta = gp_require_value(container, "metadata", video_id);
        Value data = download_playables(ctx, video_id, video_id);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("url", Value(get_playback_url(data)));
        out.set("vcodec", Value("none"));
        gp_merge_image_meta(out, meta);
        return out;
    }
};

// ---- GlobalPlayerVideoIE ----
// Deviation: none beyond the header. url is traverse-only upstream,
// so a missing/invalid url drops the key instead of raising; no
// vcodec/ext upstream.
class GlobalPlayerVideoIE : public InfoExtractor,
                            public GlobalPlayerBase {
public:
    std::string ie_key() const override {
        return "GlobalPlayerVideo";
    }
    std::string valid_url() const override {
        return R"RE(https?://www\.globalplayer\.com/videos/(?P<id>\w+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        Value props = get_page_props(ctx, url, video_id);
        Value meta = gp_require_value(props, "videoData", video_id);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        gp_merge_traversed(
            out, meta,
            {{"url",
              {TravKey::str_key("url"), gp_url_or_none_key()}},
             {"thumbnail",
              {TravKey::str_key("image"), TravKey::str_key("url"),
               gp_url_or_none_key()}},
             {"description",
              {TravKey::str_key("description"),
               TravKey::types({"str"})}},
             {"title",
              {TravKey::str_key("title"), TravKey::types({"str"})}}});
        return out;
    }
};

}  // namespace

// Registration order: upstream file order. Not load-bearing (the
// five patterns are mutually disjoint; see header), but keep the
// Audio trailing anchor verbatim or Audio would steal episode URLs.
void register_globalplayer_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<GlobalPlayerLiveIE>());
    out.push_back(std::make_shared<GlobalPlayerLivePlaylistIE>());
    out.push_back(std::make_shared<GlobalPlayerAudioIE>());
    out.push_back(std::make_shared<GlobalPlayerAudioEpisodeIE>());
    out.push_back(std::make_shared<GlobalPlayerVideoIE>());
}

// ===== idagio =====
// Site extractors, group 42 (draft portion): Idagio (idagio.py).
// See extractor_base.hpp / extractors_group40.cpp for the conventions.
// Deviations from Python are noted inline and in the header block
// below. No hardcoded secrets exist upstream in idagio.py (no login,
// no API key, no token), so no placeholders are needed; nothing here
// contacts a real site -- all fetching goes through the injected
// ExtractContext::fetch and tests serve canned fixtures.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into
// extractors_group42.cpp inside `namespace ytdlp { namespace { ... } }`
// and calling register_idagio_extractors() from
// register_group42_extractors(); declare register_idagio_extractors
// in the group42 header. It includes only public helper headers; no
// core/shared files were edited for this draft.
//
// Classes (5 registered upstream classes; IdagioPlaylistBaseIE is a
// plain struct, not registered, following the group32/34/36/38/40
// base-struct precedent; concrete playlist classes inherit
// InfoExtractor + the base struct):
//   IdagioTrack, IdagioRecording, IdagioAlbum, IdagioPlaylist,
//   IdagioPersonalPlaylist   (upstream file order)
// ie_key() is the class name without IE, as everywhere in the tree;
// the only ie= url_result (playlist entries) uses ie_key
// 'IdagioTrack', matching upstream ie=IdagioTrackIE.
//
// Registration order is LOAD-BEARING in two places, and therefore
// deliberately deviates from upstream file order in one of them
// (see register_idagio_extractors):
//   1. IdagioTrack MUST precede IdagioRecording. Upstream Recording
//      excludes track URLs with the negative lookahead
//      (?![^#]*[&?]trackId=\d+); PyRegex has no lookaround, so the
//      lookahead is dropped and the Recording pattern also matches
//      every track URL (as a prefix). suitable() is non-virtual and
//      first match wins, so Track-first dispatch restores the
//      upstream result for all well-formed track URLs.
//   2. IdagioPersonalPlaylist MUST precede IdagioPlaylist. Upstream
//      Playlist excludes personal playlists with (?!personal/);
//      dropped here, its pattern matches
//      /playlists/personal/<uuid> with id='personal'. Upstream file
//      order has Playlist before PersonalPlaylist and relies on the
//      lookahead, so this port registers PersonalPlaylist first.
// Album is path-disjoint from the other four and may sit anywhere;
// upstream relative order is kept for it. Do NOT sort by ie_key:
// IdagioAlbum, IdagioPersonalPlaylist, IdagioPlaylist,
// IdagioRecording, IdagioTrack would misdispatch every track URL to
// IdagioRecording. The oracle proves both overlaps in both orders.
// No Idagio-family extractor exists elsewhere in the tree (checked
// extractors_group*.cpp), so there is no cross-group ordering
// constraint beyond keeping this relative order wherever the
// coordinator places the group.
//
// Residual suitable() deviations from the dropped lookaheads (no
// registration order can fix these; pinned in tests/oracle):
//   - IdagioRecording::suitable() is true for track URLs taken in
//     isolation (dispatch is still correct, see above).
//   - /playlists/personal/<non-hex-or-uppercase> matches nothing
//     upstream (Playlist lookahead blocks it, PersonalPlaylist
//     requires [\da-f-]+); here it dispatches to IdagioPlaylist
//     with id='personal' and would fetch .../playlists/personal.
//     Likewise /playlists/personal/<uuid>/extra: upstream
//     PersonalPlaylist matches (prefix), and so does this port.
//   - /playlists/personal (no trailing /<id>) is IdagioPlaylist
//     with id='personal' both upstream and here, as is
//     /playlists/personalXYZ (id='personalXYZ').
//
// Other deviations (also noted inline):
//   - expected_status=406 on the track-metadata request cannot be
//     expressed: the injected fetcher reports no HTTP status
//     (group30/34 precedent). A fetcher that returns the 406 JSON
//     body gets the upstream behaviour exactly (error_code check,
//     then metadata fields); a fetcher that reports failure yields
//     fatal=False semantics (no metadata, content still fetched).
//     Helper request: an HTTP status (and expected_status) on
//     FetchResult / ExtractContext::json would remove this.
//   - Null-valued keys Python would emit are dropped (track 'url'
//     when content url is missing/invalid). traverse_obj dict specs
//     already drop None values upstream, so all metadata fields
//     behave identically, including the corners: empty strings from
//     {str} paths are KEPT (album description '', recording
//     location ''), {str}+all fields (composers/creators) are
//     present as [] when the source is missing and [''] when it is
//     '', while branching fields (artists/genres/tags) are absent
//     when they produce no values. Track artists/genres/composers
//     carry an extra `filter`, so empty strings are removed there
//     (recording artists/genres have no filter and keep '').
//   - Python KeyError paths become ExtractorError instead of
//     crashing: a playlist API response without a 'result' key.
//     A present-but-null 'result' is NOT an error upstream
//     (entries=[] and empty metadata, plus the all-fields []), and
//     is reproduced as such. A non-object playlist/track payload
//     likewise yields empty metadata/entries, as traverse_obj
//     would. Entry filtering reproduces the upstream lambda
//     (v['id'] and v['recording']['id'], exceptions swallowed by
//     traverse_obj's try_call): entries with a missing/falsy id or
//     recording id are skipped, including non-object entries.
//   - Entry ids are stringified with str_or_none for the url_result
//     video_id exactly as upstream; the entry URL interpolates
//     str(id)/str(recording id) as upstream's f-string does (for
//     JSON scalars; a dict/list id would interpolate Python repr
//     upstream and str_or_none's rendering here -- not a real
//     payload shape).
//   - No pagination anywhere in idagio.py: playlist entries come
//     from the single API response's 'tracks' list, so nothing is
//     eager-paginated and no safety cap is needed. Entries are
//     materialised eagerly into a Value array (upstream yields a
//     lazy generator); the list is bounded by the response size.
//   - The content request query is passed as a std::map, so its
//     wire order is alphabetical (client_type, format, quality)
//     rather than upstream dict order (quality, format,
//     client_type); the parameter set is identical.
//   - _EMBED_REGEX: none of the five classes defines one upstream.
//   - Login/subscription: none upstream. Personal playlists are
//     fetched from the public personal-playlists endpoint with no
//     auth in the Python code, so there is nothing to stub.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DIDAGIO42_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests group42_draft_idagio.cpp
//     group42_draft_idagio_test.cpp -L<tree>/build
//     -lytdlp_cpp -lcrypto -o /tmp/test_idagio42



namespace {

// ---- small Value helpers (idagio_-prefixed) ----

const Value* idagio_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
const Value* idagio_path(const Value& v,
                         const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = idagio_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
// traverse_obj(v, (..., {str})): string values only, '' kept.
std::optional<std::string> idagio_str_at(
    const Value& v, const std::vector<std::string>& keys) {
    const Value* f = idagio_path(v, keys);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
void idagio_set_str(Value& out, const std::string& key,
                    const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void idagio_set_ll(Value& out, const std::string& key,
                   const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
void idagio_set_str_list(Value& out, const std::string& key,
                         const std::vector<std::string>& vs) {
    Value::Array arr;
    for (const auto& s : vs) arr.push_back(Value(s));
    out.set(key, Value(std::move(arr)));
}
// traverse_obj(v, (path..., {int_or_none(scale=1000)})) and the
// unscaled {int_or_none} form.
std::optional<long long> idagio_int_at(
    const Value& v, const std::vector<std::string>& keys, double scale) {
    const Value* f = idagio_path(v, keys);
    if (!f) return std::nullopt;
    return int_or_none(*f, scale);
}
// traverse_obj(v, (path..., {url_or_none})): non-strings and
// non-URLs become absent, as upstream.
std::optional<std::string> idagio_url_at(
    const Value& v, const std::vector<std::string>& keys) {
    auto s = idagio_str_at(v, keys);
    if (!s) return std::nullopt;
    return url_or_none(*s);
}
// traverse_obj(v, (path..., {unified_timestamp})): non-strings
// become absent (Python unified_timestamp returns None for them).
std::optional<long long> idagio_unified_at(
    const Value& v, const std::vector<std::string>& keys) {
    auto s = idagio_str_at(v, keys);
    if (!s) return std::nullopt;
    return unified_timestamp(*s);
}

// Values branched over by traverse_obj's `...`: array elements, or
// object values; anything else (incl. strings) branches to nothing.
std::vector<const Value*> idagio_branch_values(const Value* v) {
    std::vector<const Value*> out;
    if (!v) return out;
    if (v->is_array()) {
        for (const auto& item : v->as_array()) out.push_back(&item);
    } else if (v->is_object()) {
        for (const auto& kv : v->as_object()) out.push_back(&kv.second);
    }
    return out;
}

// (('conductor', ('ensembles', ...), ('soloists', ...)), 'name',
// {str}[, filter]) relative to a recording-shaped object. With
// filter_empty (track artists) '' names are removed; without it
// (recording artists) they are kept, matching upstream.
std::vector<std::string> idagio_artist_names(const Value& recording,
                                             bool filter_empty) {
    std::vector<std::string> out;
    auto add_name = [&](const Value* person) {
        if (!person) return;
        if (auto name = idagio_str_at(*person, {"name"})) {
            if (!filter_empty || !name->empty()) out.push_back(*name);
        }
    };
    add_name(idagio_get(recording, "conductor"));
    for (const Value* p :
         idagio_branch_values(idagio_get(recording, "ensembles")))
        add_name(p);
    for (const Value* p :
         idagio_branch_values(idagio_get(recording, "soloists")))
        add_name(p);
    return out;
}

// (('genre', 'subgenre'), 'title', {str}[, filter]) relative to a
// work-shaped object.
std::vector<std::string> idagio_genre_titles(const Value& work,
                                             bool filter_empty) {
    std::vector<std::string> out;
    for (const char* key : {"genre", "subgenre"}) {
        const Value* genre = idagio_get(work, key);
        if (!genre) continue;
        if (auto title = idagio_str_at(*genre, {"title"})) {
            if (!filter_empty || !title->empty())
                out.push_back(*title);
        }
    }
    return out;
}

// ('tags', ..., {str}) / ('participants', ..., 'name', {str}):
// branching list of strings; '' kept, non-strings dropped. The
// caller drops the key entirely when this is empty (branching
// traverse with no results is None upstream).
std::vector<std::string> idagio_str_list_at(
    const Value& v, const std::string& key,
    const std::optional<std::string>& subkey) {
    std::vector<std::string> out;
    for (const Value* item : idagio_branch_values(idagio_get(v, key))) {
        std::optional<std::string> s =
            subkey ? idagio_str_at(*item, {*subkey})
                   : (item->is_string()
                          ? std::optional<std::string>(item->as_string())
                          : std::nullopt);
        if (s) out.push_back(*s);
    }
    return out;
}

// (path..., {str}, all): always a list -- [value] when the string
// is present ('' included), [] when it is not. Upstream `all`
// resets branching, so the empty list survives the dict-spec
// None-drop; callers therefore always set the key.
std::vector<std::string> idagio_all_str_at(
    const Value& v, const std::vector<std::string>& keys) {
    if (auto s = idagio_str_at(v, keys)) return {*s};
    return {};
}

// ---- IdagioTrackIE ----
// Deviation: expected_status=406 unexpressible (see header); null
// 'url' dropped.
class IdagioTrackIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "IdagioTrack"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?app\.idagio\.com(?:/[a-z]{2})?/recordings/\d+\?(?:[^#]+&)?trackId=(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string track_id = match_id(url).value_or("");
        // Python: _download_json(..., fatal=False,
        // expected_status=406). A returned body is parsed and
        // checked exactly as upstream; a failed fetch is the
        // fatal=False path (track_info is False upstream, and every
        // traverse over it yields nothing).
        auto track_info = ctx.json(
            "https://api.idagio.com/v2.0/metadata/tracks/" + track_id,
            track_id, /*fatal=*/false);
        if (track_info) {
            // traverse_obj(track_info, 'error_code')
            if (auto code = idagio_str_at(*track_info, {"error_code"});
                code && *code == "idagio.error.blocked.location") {
                // Python: raise_geo_restricted() with defaults.
                throw GeoRestrictedError(
                    "This video is not available from your location "
                    "due to geo restriction");
            }
        }

        auto content_info = ctx.json(
            "https://api.idagio.com/v1.8/content/track/" + track_id,
            track_id, /*fatal=*/true, std::nullopt,
            std::map<std::string, std::string>{
                {"quality", "0"},
                {"format", "2"},
                {"client_type", "web-4"},
            });
        if (!content_info)
            throw ExtractorError("Unable to download JSON", false, "",
                                 track_id);

        Value out = Value::object({
            {"ext", Value("mp3")},
            {"vcodec", Value("none")},
            {"id", Value(track_id)},
        });
        // 'url': traverse_obj(content_info, ('url', {url_or_none}));
        // dropped when null (null-drop convention).
        idagio_set_str(out, "url", idagio_url_at(*content_info, {"url"}));

        // **traverse_obj(track_info, ('result', {...})): absent /
        // non-object result contributes no keys ({} upstream).
        const Value* result =
            track_info ? idagio_get(*track_info, "result") : nullptr;
        if (result && result->is_object()) {
            const Value& r = *result;
            idagio_set_str(out, "title",
                           idagio_str_at(r, {"piece", "title"}));
            idagio_set_ll(out, "timestamp",
                          idagio_int_at(r, {"recording", "created_at"},
                                        1000));
            idagio_set_str(out, "location",
                           idagio_str_at(r, {"recording", "location"}));
            idagio_set_ll(out, "duration",
                          idagio_int_at(r, {"duration"}, 1));
            idagio_set_str(out, "track",
                           idagio_str_at(r, {"piece", "title"}));
            // artists: filter removes '' names (track only).
            if (const Value* recording = idagio_get(r, "recording")) {
                auto artists = idagio_artist_names(*recording, true);
                if (!artists.empty())
                    idagio_set_str_list(out, "artists", artists);
            }
            // composers: ({str}, filter, all, filter) -- present
            // only as [name] with a non-empty name.
            if (auto composer = idagio_str_at(
                    r, {"piece", "workpart", "work", "composer", "name"});
                composer && !composer->empty()) {
                idagio_set_str_list(out, "composers", {*composer});
            }
            // genres: filter removes '' titles (track only).
            if (const Value* work =
                    idagio_path(r, {"piece", "workpart", "work"})) {
                auto genres = idagio_genre_titles(*work, true);
                if (!genres.empty())
                    idagio_set_str_list(out, "genres", genres);
            }
        }
        return out;
    }
};

// ---- IdagioPlaylistBaseIE (plain struct, not registered) ----
// Subclasses set the API URL template, the playlist id key ('id'
// vs 'display_id') and the metadata parser, as upstream.
struct IdagioPlaylistBase {
    // Python _entries: traverse_obj(playlist_info, ('tracks',
    // lambda _, v: v['id'] and v['recording']['id'])), then a
    // url_result per surviving track. The lambda's exceptions are
    // swallowed by traverse_obj (try_call), so malformed entries
    // are skipped rather than aborting the playlist.
    static Value entries(const Value& playlist_info) {
        Value::Array out;
        for (const Value* track :
             idagio_branch_values(idagio_get(playlist_info, "tracks"))) {
            const Value* track_id = idagio_get(*track, "id");
            const Value* recording_id =
                idagio_path(*track, {"recording", "id"});
            // v['id'] and v['recording']['id'] (truthiness).
            if (!track_id || !track_id->truthy() || !recording_id ||
                !recording_id->truthy())
                continue;
            auto track_id_str = str_or_none(*track_id);
            auto recording_id_str = str_or_none(*recording_id);
            if (!track_id_str || !recording_id_str) continue;
            out.push_back(url_result(
                "https://app.idagio.com/recordings/" + *recording_id_str +
                    "?trackId=" + *track_id_str,
                std::string("IdagioTrack"), track_id_str));
        }
        return Value(std::move(out));
    }

    // Python _real_extract of the base class. api_url is the
    // _API_URL_TMPL with the playlist id substituted;
    // parse_metadata is _parse_playlist_metadata.
    static Value extract_playlist(
        ExtractContext& ctx, const std::string& playlist_id,
        const std::string& api_url, const std::string& playlist_id_key,
        const std::function<Value(const Value&)>& parse_metadata) {
        auto resp = ctx.json(api_url, playlist_id);
        if (!resp)
            throw ExtractorError("Unable to download JSON", false, "",
                                 playlist_id);
        // ['result']: a missing key is a Python KeyError ->
        // ExtractorError here; a present null is reproduced
        // (empty entries/metadata).
        const Value* result = idagio_get(*resp, "result");
        if (!result)
            throw ExtractorError("Unable to extract playlist info",
                                 false, "", playlist_id);
        Value playlist_info = result->deep_copy();

        Value out = Value::object({
            {"_type", Value("playlist")},
            {playlist_id_key, Value(playlist_id)},
            {"entries", entries(playlist_info)},
        });
        // **_parse_playlist_metadata(playlist_info): metadata keys
        // are set after entries, in upstream dict order; a metadata
        // 'id' (album/playlist) coexists with 'display_id'.
        Value metadata = parse_metadata(playlist_info);
        if (metadata.is_object()) {
            for (const auto& kv : metadata.as_object())
                out.set(kv.first, kv.second.deep_copy());
        }
        return out;
    }
};

// ---- IdagioRecordingIE ----
// Deviation: the (?![^#]*[&?]trackId=\d+) lookahead is dropped
// (PyRegex has no lookaround); IdagioTrack must register first.
class IdagioRecordingIE : public InfoExtractor,
                          public IdagioPlaylistBase {
public:
    std::string ie_key() const override { return "IdagioRecording"; }
    std::string valid_url() const override {
        // Upstream: .../recordings/(?P<id>\d+)(?![^#]*[&?]trackId=\d+)
        return R"RE(https?://(?:www\.)?app\.idagio\.com(?:/[a-z]{2})?/recordings/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        return extract_playlist(
            ctx, playlist_id,
            "https://api.idagio.com/v2.0/metadata/recordings/" +
                playlist_id,
            "id", [](const Value& info) {
                Value out = Value::object({});
                idagio_set_str(out, "title",
                               idagio_str_at(info, {"work", "title"}));
                auto created =
                    idagio_int_at(info, {"created_at"}, 1000);
                idagio_set_ll(out, "timestamp", created);
                idagio_set_ll(out, "modified_timestamp", created);
                idagio_set_str(out, "location",
                               idagio_str_at(info, {"location"}));
                // artists: no filter upstream -- '' names kept.
                auto artists = idagio_artist_names(info, false);
                if (!artists.empty())
                    idagio_set_str_list(out, "artists", artists);
                // composers: ({str}, all) -- [] when missing.
                idagio_set_str_list(
                    out, "composers",
                    idagio_all_str_at(
                        info, {"work", "composer", "name"}));
                // genres: no filter upstream -- '' titles kept.
                if (const Value* work = idagio_get(info, "work")) {
                    auto genres = idagio_genre_titles(*work, false);
                    if (!genres.empty())
                        idagio_set_str_list(out, "genres", genres);
                }
                auto tags = idagio_str_list_at(info, "tags", std::nullopt);
                if (!tags.empty()) idagio_set_str_list(out, "tags", tags);
                return out;
            });
    }
};

// ---- IdagioAlbumIE ----
class IdagioAlbumIE : public InfoExtractor, public IdagioPlaylistBase {
public:
    std::string ie_key() const override { return "IdagioAlbum"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?app\.idagio\.com(?:/[a-z]{2})?/albums/(?P<id>[\w-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        return extract_playlist(
            ctx, playlist_id,
            "https://api.idagio.com/v2.0/metadata/albums/" + playlist_id,
            "display_id", [](const Value& info) {
                Value out = Value::object({});
                idagio_set_str(out, "id", idagio_str_at(info, {"id"}));
                idagio_set_str(out, "title",
                               idagio_str_at(info, {"title"}));
                idagio_set_ll(out, "timestamp",
                              idagio_unified_at(info, {"publishDate"}));
                idagio_set_ll(out, "modified_timestamp",
                              idagio_unified_at(info, {"lastModified"}));
                idagio_set_str(out, "thumbnail",
                               idagio_url_at(info, {"imageUrl"}));
                // description '' is kept ({str} path, not None).
                idagio_set_str(out, "description",
                               idagio_str_at(info, {"description"}));
                auto artists =
                    idagio_str_list_at(info, "participants",
                                       std::string("name"));
                if (!artists.empty())
                    idagio_set_str_list(out, "artists", artists);
                auto tags = idagio_str_list_at(info, "tags", std::nullopt);
                if (!tags.empty()) idagio_set_str_list(out, "tags", tags);
                return out;
            });
    }
};

// ---- IdagioPlaylistIE ----
// Deviation: the (?!personal/) lookahead is dropped (PyRegex has
// no lookaround); IdagioPersonalPlaylist must register first.
class IdagioPlaylistIE : public InfoExtractor,
                         public IdagioPlaylistBase {
public:
    std::string ie_key() const override { return "IdagioPlaylist"; }
    std::string valid_url() const override {
        // Upstream: .../playlists/(?!personal/)(?P<id>[\w-]+)
        return R"RE(https?://(?:www\.)?app\.idagio\.com(?:/[a-z]{2})?/playlists/(?P<id>[\w-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        return extract_playlist(
            ctx, playlist_id,
            "https://api.idagio.com/v2.0/playlists/" + playlist_id,
            "display_id", [](const Value& info) {
                Value out = Value::object({});
                idagio_set_str(out, "id", idagio_str_at(info, {"id"}));
                idagio_set_str(out, "title",
                               idagio_str_at(info, {"title"}));
                idagio_set_str(out, "thumbnail",
                               idagio_url_at(info, {"imageUrl"}));
                idagio_set_str(out, "description",
                               idagio_str_at(info, {"description"}));
                // creators: ({str}, all) -- [] when missing.
                idagio_set_str_list(
                    out, "creators",
                    idagio_all_str_at(info, {"curator", "name"}));
                return out;
            });
    }
};

// ---- IdagioPersonalPlaylistIE ----
class IdagioPersonalPlaylistIE : public InfoExtractor,
                                 public IdagioPlaylistBase {
public:
    std::string ie_key() const override {
        return "IdagioPersonalPlaylist";
    }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?app\.idagio\.com(?:/[a-z]{2})?/playlists/personal/(?P<id>[\da-f-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        return extract_playlist(
            ctx, playlist_id,
            "https://api.idagio.com/v1.0/personal-playlists/" +
                playlist_id,
            "id", [](const Value& info) {
                Value out = Value::object({});
                idagio_set_str(out, "title",
                               idagio_str_at(info, {"title"}));
                idagio_set_str(out, "thumbnail",
                               idagio_url_at(info, {"image_url"}));
                // creators: ({str}, all) -- [] when missing,
                // [''] when user_id is ''.
                idagio_set_str_list(
                    out, "creators",
                    idagio_all_str_at(info, {"user_id"}));
                idagio_set_ll(out, "timestamp",
                              idagio_int_at(info, {"created_at"}, 1000));
                idagio_set_ll(out, "modified_timestamp",
                              idagio_int_at(info, {"updated_at"}, 1000));
                return out;
            });
    }
};

}  // namespace

// Registration order: LOAD-BEARING (see header). IdagioTrack before
// IdagioRecording (dropped trackId lookahead) and
// IdagioPersonalPlaylist before IdagioPlaylist (dropped
// (?!personal/) lookahead; this deviates from upstream file order,
// where Playlist precedes PersonalPlaylist). IdagioAlbum is
// path-disjoint and keeps its upstream relative position. Do NOT
// sort by ie_key.
void register_idagio_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<IdagioTrackIE>());
    out.push_back(std::make_shared<IdagioRecordingIE>());
    out.push_back(std::make_shared<IdagioAlbumIE>());
    out.push_back(std::make_shared<IdagioPersonalPlaylistIE>());
    out.push_back(std::make_shared<IdagioPlaylistIE>());
}

void register_group42_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    register_facebook_extractors(out);
    register_globalplayer_extractors(out);
    register_idagio_extractors(out);
}

}  // namespace ytdlp
