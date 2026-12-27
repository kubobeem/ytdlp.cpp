// Name-based batch 2 (see header). Parts: A tnaflix+amazonminitv,
// B hotstar+ign+iqiyi, C iwara+lbry.
#include "extractors_tnaflix_amazonminitv_hotstar_ign_iqiyi_iwara_lbry.hpp"
#include "pp_metadataparser.hpp"  // PyRegex (linear-time engine)

// Site extractors, name-based batch2 (draft part A): tnaflix
// (tnaflix.py, 335 lines upstream) + amazonminitv
// (amazonminitv.py, 294 lines upstream). See extractor_base.hpp /
// extractors_rtlnl_fourtube_linkedin_mxplayer_rokfin.cpp (batch1)
// for the conventions. Deviations from Python are noted inline
// and in the header blocks below. No hardcoded secrets are
// transcribed: the Amazon guest session-id cookie value is a
// placeholder stub (see amazonminitv header), and the public
// deviceType/clientId constants upstream sends from every web
// client are kept verbatim. All network access goes through the
// injected fetcher; tests serve canned fixtures only.
//
// Coordinator: this draft is a self-contained translation unit.
// Merge by moving the anonymous-namespace contents into the
// batch2 group file inside `namespace ytdlp { namespace { ... } }`
// (splitting at the two site banners if part B lands between
// them) and declaring
// register_tnaflix_amazonminitv_extractors() in the group header.
// It includes only public helper headers; no core/shared files
// were edited for this draft. No tnaflix/amazonminitv extractor
// exists elsewhere in the tree (grep over src/tests/scripts/
// CMakeLists.txt for tnaflix|amazonminitv|amazon.?mini: no hits),
// so there is no cross-group ordering constraint beyond the
// relative order below.
//
// Classes (7 registered; definitions in upstream file order):
//   tnaflix.py: TNAFlixNetworkEmbed, TNAFlix, EMPFlix, MovieFap.
//     TNAFlixNetworkBaseIE and TNAEMPFlixBaseIE are plain structs
//     (not registered), following the batch1 base-struct
//     precedent; the concrete classes inherit InfoExtractor + the
//     base struct and share its real_extract_base(). The
//     TNAEMPFlix regex overrides are applied in the TNAFlix /
//     EMPFlix constructors.
//   amazonminitv.py: AmazonMiniTV, AmazonMiniTVSeason,
//     AmazonMiniTVSeries. AmazonMiniTVBaseIE is a plain struct
//     (not registered) holding initialize()/call_api().
// ie_key() is the class name without 'IE' everywhere, NOT
// IE_NAME (so AmazonMiniTVSeason/Series, not
// 'amazonminitv:season'/'amazonminitv:series'); the url_result
// ie_key hints use the same convention, as in batch1.
//
// Registration order is NOT load-bearing here (unlike batch1
// rtlnl/linkedin/mxplayer): no suitable() override exists
// upstream, and the seven _VALID_URL patterns are anchored to
// disjoint hosts/prefixes -- player.(tna|emp)flix.com,
// (www.)tnaflix.com, (www.)empflix.com, (www.)moviefap.com,
// amazon.in/minitv/tp/ and the amazonminitv: /
// amazonminitv:season: / amazonminitv:series: prefixes (the
// plain amazonminitv: pattern cannot swallow season:/series:
// because its id class [a-f0-9-]+ excludes 's'... and the ':'
// after it). No URL can match two of them in any order; the
// oracle proves dispatch in reversed order too.
// register_tnaflix_amazonminitv_extractors() therefore uses
// _extractors.py order within each site (EMPFlix, MovieFap,
// TNAFlix, TNAFlixNetworkEmbed; AmazonMiniTV, AmazonMiniTVSeason,
// AmazonMiniTVSeries) with the sites in task order. Keep the
// patterns verbatim anyway: the unanchored tails are upstream's
// (re.match prefix semantics via suitable()).
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH2_A_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch2_draft_a.cpp batch2_draft_a_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch2_a
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "traversal.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"
#include "xml_mini.hpp"
#include <algorithm>
#include <cctype>
#include <map>
#include <memory>
#include <optional>
#include <regex>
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
void a_set_value(Value& out, const char* key, const Value& v) {
    if (!v.is_null()) out.set(key, v.deep_copy());
}
void a_set_str(Value& out, const char* key,
               const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void a_set_ll(Value& out, const char* key,
              const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
// Python _search_regex/_html_search_regex(..., default=None).
SearchOpts a_default_none_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.default_value = Value();
    o.warn = ctx.warn;
    return o;
}
std::optional<std::string> a_opt_string(
    const std::optional<Value>& v) {
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
// Python str.strip() for ASCII whitespace (unicode whitespace is
// not stripped here; batch1 ft_trim precedent).
std::string a_trim(const std::string& s) {
    size_t b = 0, e = s.size();
    auto ws = [](char c) {
        return c == ' ' || c == '\t' || c == '\n' || c == '\r' ||
               c == '\f' || c == '\v';
    };
    while (b < e && ws(s[b])) ++b;
    while (e > b && ws(s[e - 1])) --e;
    return s.substr(b, e - b);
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

// ===== tnaflix =====
// Deviations from Python (also noted inline):
//  - _EMBED_REGEX (TNAFlixNetworkEmbedIE) is not ported: there
//    is no embed registry API (batch1 precedent).
//  - _CONFIG_REGEX[2]'s tempered-greedy backreference pattern
//    config\s*=\s*(["'])(?P<url>(?:https?:)?//(?:(?!\1).)+)\1
//    uses a negative lookahead PyRegex cannot express, so it is
//    rewritten as the equivalent alternation
//    config\s*=\s*(?:"((?:https?:)?//[^"\n]+)"|'((?:https?:)?//[^'\n]+)')
//    (first non-null group wins via html_search_regex; '.' excludes
//    newline upstream, hence the \n in the classes). The other
//    quote character may appear inside, exactly as upstream.
//    The first two patterns keep their capture as group 1 instead
//    of the named 'url' group; the searched value is the same.
//  - _download_xml(transform_source=fix_xml_ampersands,
//    headers={'Referer': url}, query=query): ExtractContext::xml
//    takes neither headers nor query, so this goes through the
//    public download_xml(ctx.fetch, ...) free function and
//    fix_xml_ampersands is applied to the raw text before
//    parse_xml (xml_mini; no ElementTree port). Malformed XML
//    becomes ExtractorError (Python: ParseError wrapped by
//    _download_xml_handle). XmlNode text_before stands in for
//    ElementTree's .text (identical for leaf elements).
//  - _search_json_ld has no shared port; a local a_-prefixed
//    subset is included covering only the fields tnaflix reads
//    (title/description/duration/uploader), following the
//    group6/batch1-linkedin local-copy precedent. Helper
//    request: promote yield_json_ld/search_json_ld to
//    extractor_common.
//  - Null-valued keys Python would emit are dropped (title /
//    description / duration / uploader / view_count /
//    comment_count / average_rating, format url/format_id/
//    height/ext, thumbnail url/width/height, and thumbnails
//    itself in the EMPFlix-JSON branch where upstream sets it to
//    None). Always-present upstream keys stay: id, display_id,
//    formats, age_limit, categories -- including the upstream
//    quirk that a missing categories block yields [''] (the
//    ''.split(',') result), kept verbatim. A startThumb-less
//    config still appends its thumbnail entry, as {} after the
//    null url is dropped.
//  - Python KeyError/TypeError/AttributeError paths become
//    ExtractorError instead of crashing: EMPFlix ajax response
//    not an object or its 'html' not a string. Values Python
//    copies verbatim stay verbatim where the Value type allows.
//  - Timeline thumbnails: first/last must be ASCII digits
//    (Python str.isdigit also accepts unicode digits, not
//    replicated) and the generated range is capped at 100000
//    entries (ExtractorError beyond; upstream would build the
//    unbounded list). '#' in the pattern is replaced everywhere,
//    as upstream str.replace does.
//  - _hidden_inputs duplicate names: Python's dict keeps the
//    last value; the shared helper's Value object may keep both
//    and find() returns the first. Helper-level deviation, not
//    worked around here.

// ---- local JSON-LD subset (see header) ----

bool a_json_ld_is_type(const Value& e,
                       const std::vector<std::string>& types) {
    const Value* t = a_get(e, "@type");
    if (!t) return false;
    if (t->is_string())
        return std::find(types.begin(), types.end(),
                         t->as_string()) != types.end();
    if (t->is_array())
        for (const Value& v : t->as_array())
            if (v.is_string() &&
                std::find(types.begin(), types.end(),
                          v.as_string()) != types.end())
                return true;
    return false;
}

// Python _search_json_ld(webpage, display_id, default={}):
// first VideoObject/AudioObject with @context (@graph descended
// into), reduced to title/description/duration/uploader.
Value a_search_json_ld(const std::string& html,
                       const std::string& video_id) {
    std::vector<Value> items;
    try {
        for (const std::string& block : ld_json_blocks(html)) {
            auto parsed =
                parse_json_ie(block, video_id, nullptr, false);
            if (!parsed) continue;
            if (parsed->is_array()) {
                for (const Value& e : parsed->as_array())
                    if (e.is_object()) items.push_back(e);
            } else if (parsed->is_object()) {
                items.push_back(*parsed);
            }
        }
    } catch (const std::regex_error&) {
    }
    const Value* found = nullptr;
    for (const Value& e : items) {
        if (!a_get(e, "@context")) continue;
        if (const Value* graph = a_get(e, "@graph")) {
            if (graph->is_array())
                for (const Value& g : graph->as_array())
                    if (a_json_ld_is_type(
                            g, {"VideoObject", "AudioObject"})) {
                        found = &g;
                        break;
                    }
            if (found) break;
            continue;
        }
        if (a_json_ld_is_type(e, {"VideoObject", "AudioObject"})) {
            found = &e;
            break;
        }
    }
    Value info = Value::object({});
    if (!found) return info;
    // Python: unescapeHTML(e.get('name'/'description')) -- None
    // stays None (dropped here); a non-string would assert
    // upstream and is dropped here (group6 precedent).
    if (const Value* name = a_get(*found, "name"))
        if (name->is_string())
            info.set("title", Value(unescape_html(name->as_string())));
    if (const Value* desc = a_get(*found, "description"))
        if (desc->is_string())
            info.set("description",
                     Value(unescape_html(desc->as_string())));
    if (const Value* d = a_get(*found, "duration"))
        if (auto dur = parse_duration(*d))
            info.set("duration", Value(*dur));
    if (const Value* author = a_get(*found, "author")) {
        if (author->is_object()) {
            if (const Value* n = a_get(*author, "name"))
                a_set_value(info, "uploader", *n);
        } else if (author->is_string()) {
            info.set("uploader", Value(author->as_string()));
        }
    }
    return info;
}

// ---- TNAFlixNetworkBaseIE (plain struct, not registered) ----
// The regex members are the Python class attributes; concrete
// classes override them in their constructors (TNAEMPFlixBaseIE
// values for TNAFlix/EMPFlix, MovieFap's own overrides).
struct TNAFlixNetworkBase {
    std::vector<std::string> config_regexes = {
        R"RE(flashvars\.config\s*=\s*escape\("([^"]+)")RE",
        R"RE(<input[^>]+name="config\d?" value="([^"]+)")RE",
        // Tempered-greedy original rewritten (see header).
        R"RE(config\s*=\s*(?:"((?:https?:)?//[^"\n]+)"|'((?:https?:)?//[^'\n]+)'))RE",
    };
    std::optional<std::string> title_regex =
        R"RE(<input[^>]+name="title" value="([^"]+)")RE";
    std::optional<std::string> description_regex =
        R"RE(<input[^>]+name="description" value="([^"]+)")RE";
    std::optional<std::string> uploader_regex =
        R"RE(<input[^>]+name="username" value="([^"]+)")RE";
    std::optional<std::string> view_count_regex;
    std::optional<std::string> comment_count_regex;
    std::optional<std::string> average_rating_regex;
    std::optional<std::string> categories_regex =
        R"RE(<li[^>]*>\s*<span[^>]+class="infoTitle"[^>]*>Categories:</span>\s*<span[^>]+class="listView"[^>]*>(.+?)</span>\s*</li>)RE";

    // Python _extract_thumbnails. Returns nullopt where upstream
    // returns None (no timeline/pattern/first/last, non-digit or
    // first > last).
    static std::optional<std::vector<Value>> extract_thumbnails(
        const XmlNode& cfg_xml, const std::string& video_id) {
        const XmlNode* timeline =
            cfg_xml.find_child_any({"timeline", "rolloverBarImage"});
        if (!timeline) return std::nullopt;
        const XmlNode* pattern_el =
            timeline->find_child_any({"imagePattern", "pattern"});
        if (!pattern_el || pattern_el->text_before.empty())
            return std::nullopt;
        const XmlNode* first_el =
            timeline->find_child_any({"imageFirst", "first"});
        const XmlNode* last_el =
            timeline->find_child_any({"imageLast", "last"});
        if (!first_el || !last_el) return std::nullopt;
        auto is_digits = [](const std::string& s) {
            return !s.empty() &&
                   std::all_of(s.begin(), s.end(), [](char c) {
                       return c >= '0' && c <= '9';
                   });
        };
        if (!is_digits(first_el->text_before) ||
            !is_digits(last_el->text_before))
            return std::nullopt;
        long long first, last;
        try {
            first = std::stoll(first_el->text_before);
            last = std::stoll(last_el->text_before);
        } catch (...) {
            return std::nullopt;
        }
        if (first > last) return std::nullopt;
        if (last - first >= 100000)
            throw ExtractorError("Unable to extract thumbnails",
                                 false, "", video_id);
        auto width = int_or_none(Value(
            timeline->xpath_text({"./imageWidth"}).value_or("")));
        auto height = int_or_none(Value(
            timeline->xpath_text({"./imageHeight"}).value_or("")));
        // int_or_none('') is None upstream too, so the value_or
        // above preserves the missing-element case.
        std::vector<Value> out;
        for (long long i = first; i <= last; ++i) {
            std::string url = pattern_el->text_before;
            std::string num = std::to_string(i);
            for (size_t p = url.find('#'); p != std::string::npos;
                 p = url.find('#', p + num.size()))
                url.replace(p, 1, num);
            Value thumb = Value::object({});
            thumb.set("url",
                      Value(proto_relative_url(url, "http:")));
            a_set_ll(thumb, "width", width);
            a_set_ll(thumb, "height", height);
            out.push_back(std::move(thumb));
        }
        return out;
    }

    Value real_extract_base(InfoExtractor& self,
                            const std::string& url,
                            ExtractContext& ctx) {
        auto [groups, positional] = self.match_valid_url(url);
        (void)positional;
        std::string video_id = groups["id"];
        std::string host = groups["host"];
        // Python: first truthy of display_id/display_id_2 among
        // the groups the pattern defines, else the video id.
        // match_valid_url only reports participating groups,
        // which is equivalent here (a defined-but-unmatched
        // group is falsy upstream and falls through the same).
        std::string display_id = video_id;
        for (const char* key : {"display_id", "display_id_2"}) {
            auto it = groups.find(key);
            if (it != groups.end() && !it->second.empty()) {
                display_id = it->second;
                break;
            }
        }

        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage",
                                 false, "", display_id);
        Value inputs = hidden_inputs(*webpage);
        auto input = [&](const char* key)
            -> std::optional<std::string> {
            const Value* v = a_get(inputs, key);
            if (v && v->is_string() && !v->as_string().empty())
                return v->as_string();
            return std::nullopt;
        };
        std::map<std::string, std::string> query;

        // check for MovieFap-style config
        std::optional<std::string> cfg_url;
        if (auto got = a_opt_string(html_search_regex(
                config_regexes, *webpage, "flashvars.config",
                a_default_none_opts(ctx))))
            if (!got->empty())
                cfg_url = proto_relative_url(*got, "http:");
        if (!cfg_url) cfg_url = input("config");

        // check for TNAFlix-style config
        if (!cfg_url && input("vkey") && input("nkey")) {
            cfg_url = "http://cdn-fck." + host + ".com/" + host +
                      "/" + *input("vkey") + ".fid";
            query = {{"key", *input("nkey")},
                     {"VID", video_id},
                     {"premium", "1"},
                     {"vip", "1"},
                     {"alpha", ""}};
        }

        std::vector<Value> formats;
        Value json_ld = Value::object({});
        // thumbnails stays nullopt only in the EMPFlix-JSON
        // branch with no poster (upstream None -> key dropped).
        std::optional<std::vector<Value>> thumbnails;

        if (cfg_url) {
            // TNAFlix and MovieFap extraction. Deviation:
            // download_xml free function + fix_xml_ampersands
            // applied here (see header).
            auto cfg_text = download_xml(
                ctx.fetch, *cfg_url, display_id,
                "Downloading metadata", true, std::nullopt,
                {{"Referer", url}}, query,
                ctx.shared_manifest_budget(), ctx.warn);
            if (!cfg_text)
                throw ExtractorError("Unable to download XML",
                                     false, "", display_id);
            auto cfg_xml = parse_xml(fix_xml_ampersands(*cfg_text));
            if (!cfg_xml)
                throw ExtractorError("Unable to parse XML", false,
                                     "", display_id);

            auto extract_video_url = [](const XmlNode& vl)
                -> std::optional<std::string> {
                // Any URL modification now results in HTTP
                // Error 403: Forbidden (upstream comment).
                if (vl.text_before.empty()) return std::nullopt;
                return unescape_html(vl.text_before);
            };

            if (const XmlNode* video_link =
                    cfg_xml->find_child("videoLink")) {
                Value format = Value::object({});
                a_set_str(format, "url",
                          extract_video_url(*video_link));
                format.set(
                    "ext",
                    Value(cfg_xml
                              ->xpath_text({"./videoConfig/type"})
                              .value_or("flv")));
                formats.push_back(std::move(format));
            }
            for (const XmlNode* item :
                 cfg_xml->findall_path("./quality/item")) {
                const XmlNode* video_link =
                    item->find_child("videoLink");
                if (!video_link) continue;
                const XmlNode* res = item->find_child("res");
                std::optional<std::string> format_id;
                if (res && !res->text_before.empty())
                    format_id = res->text_before;
                std::optional<long long> height;
                if (format_id)
                    if (auto h = a_opt_string(search_regex(
                            {R"RE(^(\d+)[pP])RE"}, *format_id,
                            "height", a_default_none_opts(ctx))))
                        height = int_or_none(Value(*h));
                Value format = Value::object({});
                if (auto u = extract_video_url(*video_link))
                    format.set(
                        "url",
                        Value(proto_relative_url(*u, "http:")));
                a_set_str(format, "format_id", format_id);
                a_set_ll(format, "height", height);
                formats.push_back(std::move(format));
            }

            thumbnails = extract_thumbnails(*cfg_xml, display_id)
                             .value_or(std::vector<Value>{});
            Value start_thumb = Value::object({});
            if (auto st = cfg_xml->xpath_text({"./startThumb"}))
                start_thumb.set(
                    "url",
                    Value(proto_relative_url(*st, "http:")));
            thumbnails->push_back(std::move(start_thumb));
        } else {
            // check for EMPFlix-style JSON and extract
            auto resp = ctx.json(
                "http://www." + host + ".com/ajax/video-player/" +
                    video_id,
                video_id, true, std::nullopt, {},
                {{"Referer", url}});
            if (!resp || !resp->is_object())
                throw ExtractorError("Unable to extract html",
                                     false, "", video_id);
            std::string player;
            if (const Value* html = a_get(*resp, "html")) {
                if (!html->is_string())
                    throw ExtractorError("Unable to extract html",
                                         false, "", video_id);
                player = html->as_string();
            }
            for (const auto& m : findall_regex(
                     R"RE(<source src="(?P<src>[^"]+)")RE", player)) {
                if (m.size() < 2) continue;
                const std::string& video_url = m[1];
                std::string basename = url_basename(video_url);
                auto height_s = a_opt_string(search_regex(
                    {R"RE(-(\d+)p\.)RE"}, basename, "height",
                    a_default_none_opts(ctx)));
                auto split_dot = [&](bool last) {
                    size_t p = last ? basename.rfind('.')
                                    : basename.find('.');
                    if (p == std::string::npos) return basename;
                    return last ? basename.substr(p + 1)
                                : basename.substr(0, p);
                };
                Value format = Value::object({});
                format.set(
                    "url",
                    Value(proto_relative_url(video_url, "http:")));
                format.set("ext", Value(split_dot(true)));
                a_set_ll(format, "height",
                         height_s ? int_or_none(Value(*height_s))
                                  : std::nullopt);
                format.set("format_id",
                           Value(height_s ? *height_s + "p"
                                          : split_dot(false)));
                formats.push_back(std::move(format));
            }
            auto thumbnail = a_opt_string(search_regex(
                {R"RE(data-poster="([^"]+)")RE"}, player,
                "thumbnail", a_default_none_opts(ctx)));
            if (thumbnail && !thumbnail->empty()) {
                Value thumb = Value::object({});
                thumb.set("url", Value(proto_relative_url(
                                     *thumbnail, "http:")));
                thumbnails = std::vector<Value>{std::move(thumb)};
            }
            json_ld = a_search_json_ld(*webpage, display_id);
        }

        auto extract_field =
            [&](const std::optional<std::string>& pattern,
                const char* name) -> std::optional<std::string> {
            if (!pattern) return std::nullopt;
            return a_opt_string(html_search_regex(
                {*pattern}, *webpage, name,
                a_default_none_opts(ctx)));
        };
        auto json_ld_str = [&](const char* key)
            -> std::optional<std::string> {
            const Value* v = a_get(json_ld, key);
            if (v && v->is_string() && !v->as_string().empty())
                return v->as_string();
            return std::nullopt;
        };
        auto first_str =
            [](std::initializer_list<std::optional<std::string>>
                   opts) -> std::optional<std::string> {
            for (const auto& o : opts)
                if (o && !o->empty()) return o;
            return std::nullopt;
        };

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("display_id", Value(display_id));
        a_set_str(out, "title",
                  first_str({extract_field(title_regex, "title"),
                             og_search_title(
                                 *webpage,
                                 a_default_none_opts(ctx)),
                             json_ld_str("title")}));
        a_set_str(out, "description",
                  first_str({extract_field(description_regex,
                                           "description"),
                             json_ld_str("description")}));
        if (thumbnails)
            out.set("thumbnails",
                    Value(Value::Array(thumbnails->begin(),
                                       thumbnails->end())));
        std::optional<double> duration;
        if (auto meta = html_search_meta(
                {"duration"}, *webpage, "duration",
                a_default_none_opts(ctx)))
            duration = parse_duration(*meta);
        if (!duration || *duration == 0)
            if (const Value* d = a_get(json_ld, "duration"))
                if (d->is_number() && d->as_number() != 0)
                    duration = d->as_number();
        if (duration && *duration != 0)
            out.set("duration", Value(*duration));
        auto age_limit = rta_search(*webpage);
        out.set("age_limit",
                Value(age_limit && *age_limit != 0 ? *age_limit
                                                   : 18));
        a_set_str(out, "uploader",
                  first_str({extract_field(uploader_regex,
                                           "uploader"),
                             json_ld_str("uploader")}));
        a_set_ll(out, "view_count",
                 str_to_int(extract_field(view_count_regex,
                                          "view count")
                                .value_or("")));
        a_set_ll(out, "comment_count",
                 str_to_int(extract_field(comment_count_regex,
                                          "comment count")
                                .value_or("")));
        if (auto rating = extract_field(average_rating_regex,
                                        "average rating"))
            if (auto r = float_or_none(Value(*rating)))
                out.set("average_rating", Value(*r));
        // Upstream quirk kept verbatim: a missing categories
        // block yields [''].
        std::string categories_s =
            extract_field(categories_regex, "categories")
                .value_or("");
        Value::Array categories;
        for (size_t start = 0;;) {
            size_t comma = categories_s.find(',', start);
            categories.push_back(Value(a_trim(categories_s.substr(
                start, comma == std::string::npos
                           ? std::string::npos
                           : comma - start))));
            if (comma == std::string::npos) break;
            start = comma + 1;
        }
        out.set("categories", Value(std::move(categories)));
        out.set("formats",
                Value(Value::Array(formats.begin(), formats.end())));
        return out;
    }
};

// TNAEMPFlixBaseIE regex overrides, applied by TNAFlix/EMPFlix.
void a_apply_tnaempflix_regexes(TNAFlixNetworkBase& base) {
    base.description_regex =
        R"RE((?s)>Description:</[^>]+>(.+?)<)RE";
    base.uploader_regex =
        R"RE(<span>by\s*<a[^>]+\bhref=["']/profile/[^>]+>([^<]+)<)RE";
    base.categories_regex =
        R"RE((?s)<span[^>]*>Categories:</span>(.+?)</div>)RE";
}

class TNAFlixNetworkEmbedIE : public InfoExtractor {
public:
    std::string ie_key() const override {
        return "TNAFlixNetworkEmbed";
    }
    std::string valid_url() const override {
        return R"RE(https?://player\.(?P<host>tnaflix|empflix)\.com/video/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& /*ctx*/) override {
        auto [groups, positional] = match_valid_url(url);
        (void)positional;
        return url_result("http://www." + groups["host"] +
                          ".com/category/" + groups["id"] +
                          "/video" + groups["id"]);
    }
};

class TNAFlixIE : public InfoExtractor,
                  public TNAFlixNetworkBase {
public:
    TNAFlixIE() {
        a_apply_tnaempflix_regexes(*this);
        title_regex =
            R"RE(<title>(.+?) - (?:TNAFlix Porn Videos|TNAFlix\.com)</title>)RE";
    }
    std::string ie_key() const override { return "TNAFlix"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?(?P<host>tnaflix)\.com/[^/]+/(?P<display_id>[^/]+)/video(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return real_extract_base(*this, url, ctx);
    }
};

class EMPFlixIE : public InfoExtractor,
                  public TNAFlixNetworkBase {
public:
    EMPFlixIE() { a_apply_tnaempflix_regexes(*this); }
    std::string ie_key() const override { return "EMPFlix"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?(?P<host>empflix)\.com/(?:videos/(?P<display_id>.+?)-|[^/]+/(?P<display_id_2>[^/]+)/video)(?P<id>[0-9]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return real_extract_base(*this, url, ctx);
    }
};

class MovieFapIE : public InfoExtractor,
                   public TNAFlixNetworkBase {
public:
    MovieFapIE() {
        view_count_regex =
            R"RE(<br>Views\s*<strong>([\d,.]+)</strong>)RE";
        comment_count_regex =
            R"RE(<span[^>]+id="comCount"[^>]*>([\d,.]+)</span>)RE";
        average_rating_regex =
            R"RE(Current Rating\s*<br>\s*<strong>([\d.]+)</strong>)RE";
        categories_regex =
            R"RE((?s)<div[^>]+id="vid_info"[^>]*>\s*<div[^>]*>.+?</div>(.*?)<br>)RE";
    }
    std::string ie_key() const override { return "MovieFap"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?(?P<host>moviefap)\.com/videos/(?P<id>[0-9a-f]+)/(?P<display_id>[^/]+)\.html)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        return real_extract_base(*this, url, ctx);
    }
};

// ===== amazonminitv =====
// Deviations from Python (also noted inline):
//  - _real_initialize fetches https://www.amazon.in/minitv for
//    guest session cookies and reads the session-id cookie into
//    a class variable shared by all three classes. The injected
//    fetcher has no cookie jar and FetchResult exposes no
//    Set-Cookie, so the page fetch is kept (once per extractor
//    instance; upstream once per instance with the value shared
//    via the class variable) but sessionIdToken carries a
//    placeholder (kAmazonMiniTVPlaceholderSessionId), following
//    the batch1 LinkedIn JSESSIONID stub precedent. On a real
//    service this fails at the GraphQL call instead of using a
//    real guest session -- a deliberate, noted deviation. The
//    placeholder is not a transcribed credential; no upstream
//    secret exists in amazonminitv.py. Helper request: expose
//    response cookies (or a cookie jar) on FetchResult /
//    ExtractContext so _get_cookies can be ported.
//  - _call_api POSTs the GraphQL body (data=); ExtractContext::
//    json has no data parameter, so it goes through the public
//    download_json(ctx.fetch, ...) free function (batch1
//    fourtube precedent). The body is Value::dump() of the same
//    dict upstream json.dumps; key order follows insertion
//    (operationName, variables, query; variables updated with
//    contentType/sessionIdToken/clientId/deviceLocale), which
//    JSON consumers do not observe.
//  - Season/Series _entries are generators upstream (lazy);
//    here the playlist entries are built eagerly from the
//    already-downloaded API response. No pagination exists
//    upstream, so no eager cap is needed.
//  - Null-valued keys Python would emit are dropped (title /
//    language / description / release_timestamp / duration /
//    series(_id) / season_number / season_id / episode /
//    episode_number / episode_id). Always-present upstream keys
//    stay: id, formats, subtitles ({} included), thumbnails
//    ([] included), chapters ([] included; the End Credits
//    chapter has start_time/title only, no end_time, as
//    upstream).
//  - Python KeyError/IndexError/TypeError/AttributeError paths
//    become ExtractorError instead of crashing: resp not an
//    object, errors present but malformed, data/operationName
//    missing, playbackAssets missing/not an object, a truthy
//    non-string manifestUrl, images truthy but not an object,
//    episodes/seasons missing/not a list, an entry without a
//    scalar contentId/seasonId (upstream would f-string a
//    missing key's KeyError / a None/dict repr into the URL).
//    Values Python copies verbatim stay verbatim (title,
//    language, duration, series/season/episode fields,
//    thumbnail urls). try_get divisions (endCreditsTime,
//    publicReleaseDateUTC) accept numbers (and bools, as
//    upstream) only; a string there is None upstream too.
//  - Unknown playback asset types warn via ctx.warn; Python's
//    report_warning bug-report suffix is not added (shared
//    helper convention). m3u8/dash manifest extraction is
//    fatal=False upstream and kept so via M3u8Opts/ManifestOpts.

// Placeholder for the session-id cookie value sent as
// sessionIdToken (see header). Not an upstream secret; a real
// service will reject it, which is the noted cookie-stub
// deviation.
const char* kAmazonMiniTVPlaceholderSessionId =
    "placeholder-session-id";

// ---- AmazonMiniTVBaseIE (plain struct, not registered) ----
struct AmazonMiniTVBase {
    bool initialized_ = false;

    // Python _real_initialize. Deviation: cookie read stubbed
    // (see header); the guest-session page fetch is kept.
    void initialize(ExtractContext& ctx) {
        if (initialized_) return;
        auto page = ctx.webpage("https://www.amazon.in/minitv",
                                std::nullopt);
        if (!page)
            throw ExtractorError("Unable to download webpage");
        initialized_ = true;
    }

    // Python _call_api. data is the GraphQL payload dict, or
    // nullopt for the PRS playback-info GET.
    Value call_api(ExtractContext& ctx, const std::string& asin,
                   std::optional<Value> data, const char* note) {
        initialize(ctx);
        std::string operation_name;
        if (data) {
            const Value* op = a_get(*data, "operationName");
            if (op && op->is_string())
                operation_name = op->as_string();
            Value* variables =
                data->is_object() ? data->find("variables")
                                  : nullptr;
            if (!variables || !variables->is_object())
                throw ExtractorError("Unable to extract variables",
                                     false, "", asin);
            variables->set("contentType", Value("VOD"));
            variables->set(
                "sessionIdToken",
                Value(kAmazonMiniTVPlaceholderSessionId));
            variables->set("clientId", Value("ATVIN"));
            variables->set("deviceLocale", Value("en_GB"));
        }
        std::map<std::string, std::string> query;
        if (!data)
            query = {{"deviceType", "A1WMMUXPCUJL4N"},
                     {"contentId", asin},
                     {"clientId", "ATVIN"},
                     {"deviceLocale", "en_GB"}};
        auto resp = download_json(
            ctx.fetch,
            std::string("https://www.amazon.in/minitv/api/web/") +
                (data ? "graphql" : "prs"),
            asin, note, true,
            data ? std::optional<std::string>(data->dump())
                 : std::nullopt,
            {{"Content-Type", "application/json"},
             {"currentpageurl", "/"},
             {"currentplatform", "dWeb"}},
            query, nullptr, ctx.warn);
        if (!resp || !resp->is_object())
            throw ExtractorError("Unable to extract API response",
                                 false, "", asin);
        if (const Value* errors = a_get(*resp, "errors"))
            if (errors->truthy()) {
                std::string message;
                if (errors->is_array() &&
                    !errors->as_array().empty())
                    if (const Value* m =
                            a_get(errors->as_array()[0], "message"))
                        if (m->is_string())
                            message = m->as_string();
                if (message.empty())
                    throw ExtractorError(
                        "Unable to extract error message", false,
                        "", asin);
                throw ExtractorError("MiniTV said: " + message,
                                     false, "", asin);
            }
        if (!data) return *resp;
        const Value& data_obj = a_require(*resp, "data", asin);
        return a_require(data_obj, operation_name.c_str(), asin)
            .deep_copy();
    }

    // Python f'{asin}'-style scalar for entry ids; missing or
    // non-scalar is an ExtractorError here (see header).
    static std::string entry_id(const Value& entry,
                                const char* key,
                                const std::string& asin) {
        const Value& v = a_require(entry, key, asin);
        auto s = str_or_none(v);
        if (!s)
            throw ExtractorError(
                std::string("Unable to extract ") + key, false,
                "", asin);
        return *s;
    }
};

class AmazonMiniTVIE : public InfoExtractor,
                       public AmazonMiniTVBase {
public:
    std::string ie_key() const override {
        return "AmazonMiniTV";
    }
    std::string valid_url() const override {
        return R"RE((?:https?://(?:www\.)?amazon\.in/minitv/tp/|amazonminitv:(?:amzn1\.dv\.gti\.)?)(?P<id>[a-f0-9-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string asin =
            "amzn1.dv.gti." + match_id(url).value_or("");
        Value prs = call_api(ctx, asin, std::nullopt,
                             "Downloading playback info");

        std::vector<Value> formats;
        Value subtitles = Value::object({});
        const Value& assets =
            a_require(prs, "playbackAssets", asin);
        if (!assets.is_object())
            throw ExtractorError(
                "Unable to extract playbackAssets", false, "",
                asin);
        for (const auto& [type, asset] : assets.as_object()) {
            Value manifest =
                traverse_obj(asset, TravKey::str_key("manifestUrl"));
            if (!manifest.truthy()) continue;
            if (!manifest.is_string())
                throw ExtractorError(
                    "Unable to extract manifestUrl", false, "",
                    asin);
            if (type == "hls") {
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.entry_protocol = "m3u8_native";
                opts.m3u8_id = type;
                opts.fatal = false;
                auto [fmts, subs] =
                    ctx.m3u8_formats_and_subtitles(
                        manifest.as_string(), asin, opts);
                formats.insert(formats.end(), fmts.begin(),
                               fmts.end());
                subtitles = merge_subtitles({subs}, subtitles);
            } else if (type == "dash") {
                ManifestOpts opts;
                opts.mpd_id = type;
                opts.fatal = false;
                auto [fmts, subs] =
                    ctx.mpd_formats_and_subtitles(
                        manifest.as_string(), asin, opts);
                formats.insert(formats.end(), fmts.begin(),
                               fmts.end());
                subtitles = merge_subtitles({subs}, subtitles);
            } else if (ctx.warn) {
                ctx.warn("Unknown asset type: " + type);
            }
        }

        Value payload = Value::object({
            {"operationName", Value("content")},
            {"variables",
             Value::object({{"contentId", Value(asin)}})},
            {"query", Value(kGraphQLQueryContent)},
        });
        Value title_info =
            call_api(ctx, asin, payload, "Downloading title info");
        if (!title_info.is_object())
            throw ExtractorError("Unable to extract title info",
                                 false, "", asin);

        // try_get(title_info, lambda x:
        // x['timecode']['endCreditsTime'] / 1000)
        std::optional<double> credits_time;
        if (const Value* tc = a_get(title_info, "timecode"))
            if (const Value* ect = a_get(*tc, "endCreditsTime")) {
                if (ect->is_number())
                    credits_time = ect->as_number() / 1000;
                else if (ect->is_bool())
                    credits_time = (ect->as_bool() ? 1 : 0) / 1000.0;
            }
        const Value* vod_type = a_get(title_info, "vodType");
        bool is_episode = vod_type && vod_type->is_string() &&
                          vod_type->as_string() == "EPISODE";

        Value out = Value::object({});
        out.set("id", Value(asin));
        if (const Value* name = a_get(title_info, "name"))
            a_set_value(out, "title", *name);
        out.set("formats",
                Value(Value::Array(formats.begin(), formats.end())));
        out.set("subtitles", subtitles);
        a_set_value(
            out, "language",
            traverse_obj(title_info,
                         TravPath{TravKey::str_key("audioTracks"),
                                  TravKey::int_key(0)}));
        Value::Array thumbnails;
        if (const Value* images = a_get(title_info, "images")) {
            if (images->truthy() && !images->is_object())
                throw ExtractorError("Unable to extract images",
                                     false, "", asin);
            if (images->is_object())
                for (const auto& [type, image_url] :
                     images->as_object()) {
                    Value thumb = Value::object({});
                    thumb.set("id", Value(type));
                    a_set_value(thumb, "url", image_url);
                    thumbnails.push_back(std::move(thumb));
                }
        }
        out.set("thumbnails", Value(std::move(thumbnails)));
        a_set_value(
            out, "description",
            traverse_obj(title_info,
                         TravPath{TravKey::str_key("description"),
                                  TravKey::str_key("synopsis")}));
        // int_or_none(try_get(... publicReleaseDateUTC / 1000))
        if (const Value* rel =
                a_get(title_info, "publicReleaseDateUTC")) {
            std::optional<double> seconds;
            if (rel->is_number())
                seconds = rel->as_number() / 1000;
            else if (rel->is_bool())
                seconds = (rel->as_bool() ? 1 : 0) / 1000.0;
            if (seconds)
                a_set_ll(out, "release_timestamp",
                         int_or_none(Value(*seconds)));
        }
        a_set_value(
            out, "duration",
            traverse_obj(
                title_info,
                TravPath{TravKey::str_key("description"),
                         TravKey::str_key(
                             "contentLengthInSeconds")}));
        Value::Array chapters;
        if (credits_time && *credits_time != 0)
            chapters.push_back(Value::object({
                {"start_time", Value(*credits_time)},
                {"title", Value("End Credits")},
            }));
        out.set("chapters", Value(std::move(chapters)));
        if (const Value* v = a_get(title_info, "seriesName"))
            a_set_value(out, "series", *v);
        if (const Value* v = a_get(title_info, "seriesId"))
            a_set_value(out, "series_id", *v);
        if (const Value* v = a_get(title_info, "seasonNumber"))
            a_set_value(out, "season_number", *v);
        if (const Value* v = a_get(title_info, "seasonId"))
            a_set_value(out, "season_id", *v);
        if (is_episode) {
            if (const Value* name = a_get(title_info, "name"))
                a_set_value(out, "episode", *name);
            out.set("episode_id", Value(asin));
        }
        if (const Value* v = a_get(title_info, "episodeNumber"))
            a_set_value(out, "episode_number", *v);
        return out;
    }

private:
    // Upstream _GRAPHQL_QUERY_CONTENT, verbatim.
    static constexpr const char* kGraphQLQueryContent = R"GQL(
query content($sessionIdToken: String!, $deviceLocale: String, $contentId: ID!, $contentType: ContentType!, $clientId: String) {
  content(
    applicationContextInput: {deviceLocale: $deviceLocale, sessionIdToken: $sessionIdToken, clientId: $clientId}
    contentId: $contentId
    contentType: $contentType
  ) {
    contentId
    name
    ... on Episode {
      contentId
      vodType
      name
      images
      description {
        synopsis
        contentLengthInSeconds
      }
      publicReleaseDateUTC
      audioTracks
      seasonId
      seriesId
      seriesName
      seasonNumber
      episodeNumber
      timecode {
        endCreditsTime
      }
    }
    ... on MovieContent {
      contentId
      vodType
      name
      description {
        synopsis
        contentLengthInSeconds
      }
      images
      publicReleaseDateUTC
      audioTracks
    }
  }
})GQL";
};

class AmazonMiniTVSeasonIE : public InfoExtractor,
                             public AmazonMiniTVBase {
public:
    std::string ie_key() const override {
        return "AmazonMiniTVSeason";
    }
    std::string valid_url() const override {
        return R"RE(amazonminitv:season:(?:amzn1\.dv\.gti\.)?(?P<id>[a-f0-9-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string asin =
            "amzn1.dv.gti." + match_id(url).value_or("");
        Value payload = Value::object({
            {"operationName", Value("getEpisodes")},
            {"variables",
             Value::object({{"episodeOrSeasonId", Value(asin)}})},
            {"query", Value(kGraphQLQuery)},
        });
        Value season_info = call_api(ctx, asin, payload,
                                     "Downloading season info");
        const Value& episodes =
            a_require(season_info, "episodes", asin);
        if (!episodes.is_array())
            throw ExtractorError("Unable to extract episodes",
                                 false, "", asin);
        Value::Array entries;
        for (const Value& episode : episodes.as_array()) {
            std::string content_id =
                entry_id(episode, "contentId", asin);
            entries.push_back(url_result(
                "amazonminitv:" + content_id, "AmazonMiniTV",
                content_id));
        }
        return playlist_result(Value(std::move(entries)), asin);
    }

private:
    // Upstream _GRAPHQL_QUERY, verbatim.
    static constexpr const char* kGraphQLQuery = R"GQL(
query getEpisodes($sessionIdToken: String!, $clientId: String, $episodeOrSeasonId: ID!, $deviceLocale: String) {
  getEpisodes(
    applicationContextInput: {sessionIdToken: $sessionIdToken, deviceLocale: $deviceLocale, clientId: $clientId}
    episodeOrSeasonId: $episodeOrSeasonId
  ) {
    episodes {
      ... on Episode {
        contentId
        name
        images
        seriesName
        seasonId
        seriesId
        seasonNumber
        episodeNumber
        description {
          synopsis
          contentLengthInSeconds
        }
        publicReleaseDateUTC
      }
    }
  }
}
)GQL";
};

class AmazonMiniTVSeriesIE : public InfoExtractor,
                             public AmazonMiniTVBase {
public:
    std::string ie_key() const override {
        return "AmazonMiniTVSeries";
    }
    std::string valid_url() const override {
        return R"RE(amazonminitv:series:(?:amzn1\.dv\.gti\.)?(?P<id>[a-f0-9-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string asin =
            "amzn1.dv.gti." + match_id(url).value_or("");
        Value payload = Value::object({
            {"operationName", Value("getSeasons")},
            {"variables",
             Value::object(
                 {{"episodeOrSeasonOrSeriesId", Value(asin)}})},
            {"query", Value(kGraphQLQuery)},
        });
        Value series_info = call_api(ctx, asin, payload,
                                     "Downloading series info");
        const Value& seasons =
            a_require(series_info, "seasons", asin);
        if (!seasons.is_array())
            throw ExtractorError("Unable to extract seasons",
                                 false, "", asin);
        Value::Array entries;
        for (const Value& season : seasons.as_array()) {
            std::string season_id =
                entry_id(season, "seasonId", asin);
            entries.push_back(url_result(
                "amazonminitv:season:" + season_id,
                "AmazonMiniTVSeason", season_id));
        }
        return playlist_result(Value(std::move(entries)), asin);
    }

private:
    // Upstream _GRAPHQL_QUERY, verbatim.
    static constexpr const char* kGraphQLQuery = R"GQL(
query getSeasons($sessionIdToken: String!, $deviceLocale: String, $episodeOrSeasonOrSeriesId: ID!, $clientId: String) {
  getSeasons(
    applicationContextInput: {deviceLocale: $deviceLocale, sessionIdToken: $sessionIdToken, clientId: $clientId}
    episodeOrSeasonOrSeriesId: $episodeOrSeasonOrSeriesId
  ) {
    seasons {
      seasonId
    }
  }
}
)GQL";
};

}  // namespace

// Registration order: _extractors.py order within each site,
// sites in task order. NOT load-bearing (disjoint hosts/prefixes;
// see header) -- do not rely on it, but keep the patterns
// verbatim.
void register_tnaflix_amazonminitv_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<EMPFlixIE>());
    out.push_back(std::make_shared<MovieFapIE>());
    out.push_back(std::make_shared<TNAFlixIE>());
    out.push_back(std::make_shared<TNAFlixNetworkEmbedIE>());
    out.push_back(std::make_shared<AmazonMiniTVIE>());
    out.push_back(std::make_shared<AmazonMiniTVSeasonIE>());
    out.push_back(std::make_shared<AmazonMiniTVSeriesIE>());
}

}  // namespace ytdlp

// Site extractors, name-based batch2 part B (draft): hotstar.py +
// ign.py + iqiyi.py (9 registered classes). Coordinator: paste the
// anonymous-namespace body into the batch2 group file inside
// `namespace ytdlp { namespace { ... } }`, declare
// register_hotstar_ign_iqiyi_extractors() in the group header and
// call it from the group registration. Self-contained TU; only
// public helper headers; no core/shared files edited. Canned
// fixtures only in tests; no real site is contacted.
//
// Classes (upstream file order; ie_key is class name minus 'IE',
// NOT IE_NAME):
//   hotstar.py: HotStar ('hotstar'), HotStarPrefix (IE_DESC False),
//     HotStarSeries ('hotstar:series'); HotStarBaseIE is a plain
//     struct (not registered), group32+/batch1 base-struct precedent.
//   ign.py: IGN ('ign.com'), IGNVideo, IGNArticle (no IE_NAME
//     override on the latter two); IGNBaseIE is a plain struct.
//   iqiyi.py: Iqiyi ('iqiyi'), Iq ('iq.com'), IqAlbum
//     ('iq.com:album'); no base class upstream.
// No HotStar/IGN/Iqiyi/Iq extractor exists elsewhere in the tree
// (grepped src/ + tests/ + CMakeLists), so no cross-group ordering
// constraint beyond the relative order below.
//
// Registration order follows _extractors.py (HotStar, HotStarPrefix,
// HotStarSeries, IGN, IGNArticle, IGNVideo, IqAlbum, Iq, Iqiyi) and
// IS load-bearing for IGN: IGN's /videos/<id> pattern (id is .+?)
// also matches IGNVideo-shaped www.ign.com/videos/112203/video/x
// and IGNArticle-shaped www.ign.com/videos/feature/123/slug, so IGN
// must precede both, as upstream. HotStar/HotStarSeries are
// disjoint (series is tv|shows/<slug>/<id> anchored to ?/#/$;
// HotStar needs one more segment before its 10-digit id, or a bare
// <slug>/<id10> whose slug is not tv/shows followed by more path),
// HotStarPrefix is a disjoint scheme, IqAlbum/Iq are album/ vs
// play/, Iqiyi is iqiyi.com/pps.tv vs iq.com. Do not sort by ie_key.
//
// Secrets / signing (placeholders, nothing transcribed):
//  - HotStar _AKAMAI_ENCRYPTION_KEY (HMAC-SHA256 hotstarauth) and
//    Iqiyi get_raw_data key + src are replaced by placeholder
//    constants below; the signing *shape* is preserved so fixtures
//    can pin it, but a real service will reject the signatures.
//  - Iq cmd5x is not a secret: it is extracted from the player JS
//    at runtime upstream (via PhantomJS). Here the extracted
//    factory is evaluated with the ported JSInterpreter and the
//    _DASH_JS query construction is replicated in C++ (see Iq).
//
// Deviations from Python (also noted inline):
//  - Cookies/login: injected fetcher has no cookie jar (batch1
//    LinkedIn precedent). HotStar's userUP presence check /
//    raise_login_required is stubbed as present, subscription
//    detection (_has_active_subscription, JWT decode) always
//    returns false, so FREE headers are sent, x-hs-usertoken is
//    omitted (filter_dict drops None upstream), x-hs-device-id is
//    a placeholder instead of cookie/uuid4, and the no-formats
//    branch always takes raise_no_formats(expected=True) when not
//    geo/DRM. Iq cookie reads (I00002/mod/lang/QC005/dfp) take
//    their upstream absent-cookie defaults (uid=0, intl, en_us,
//    '', ''), so the VIP vtype call never happens and ut=['0'].
//  - No HTTP status / response headers on FetchResult: HotStar's
//    x-origin-date server time cannot be read (the /in request is
//    still made, fatal as upstream; local time is used for st),
//    manifest 403/474 -> geo_restricted never fires (errors are
//    swallowed like upstream's write_debug branch), IGN 404
//    'Content not found: expired?' becomes the generic fetch
//    ExtractorError, and IGNArticle's 503-only webpage fallback
//    fires on any API fetch failure (404 included). Helper
//    request: status + headers on FetchResult.
//  - HotStar _VALID_URL: (?x) flattened; the (?(tv)...) conditional
//    and (?!in/) lookahead (PyRegex has neither) are rewritten as
//    three alternation branches (typed / tv|shows / bare) with the
//    bare slug excluding exactly 'in'. Duplicate named groups
//    become type/type2 and id/id2/id3 (batch1 LinkedIn precedent),
//    so match_id() returns nullopt for tv|shows and bare URLs
//    where Python returns the id; real_extract reads all three.
//    suitable() equivalence is pinned in the oracle.
//  - Null-valued keys Python would emit are dropped; always-present
//    upstream keys stay (id/formats/subtitles where upstream sets
//    them, IGN thumbnails/tags even when empty, playlist
//    id/entries). traverse_obj {str}/{int} type filters and
//    int_or_none/str_or_none transforms are replicated manually.
//  - Python KeyError/IndexError/TypeError crash sites become
//    ExtractorError (noted inline). One upstream crash is guarded
//    instead: HotStar direct (non-manifest) formats have no
//    format_id, which upstream subscripts unconditionally in the
//    audio-channel branch; here it reads as ''.
//  - Pagination/entries are eager (group convention) with safety
//    caps upstream lacks: HotStarSeries 1000 pages / 10000 entries,
//    Iqiyi album pages 1000, IqAlbum follows totalPageRange as-is.
//    A failed page aborts the playlist instead of yielding the
//    preceding entries first. Iqiyi's _sleep(5) between raw-data
//    retries is dropped (5 attempts kept).
//  - Iq player-JS cache is an instance member, not the on-disk
//    extractor cache; bid iteration preserves first-seen order
//    where upstream iterates a set (nondeterministic). k_uid is
//    generated locally with the upstream shape (32 hex chars 0-e).
//  - _EMBED_REGEX: none of the nine classes defines one upstream.
//  - Helper request: JSInterpreter does not mutate objects passed
//    as function arguments (e.cmd5x = ... is lost), so Iq rewrites
//    the factory's <exports>.cmd5x assignment to a local variable
//    before evaluating; Object.defineProperty-style exports would
//    still fail. js_to_json mangles numeric object keys
//    ({0:"a"} -> {"0"::"a"}), which Iq's webpack/bid-tag maps need;
//    b2b_js_to_json pre-quotes numeric keys before calling it,
//    matching upstream Python js_to_json output.
//  - write_debug / report_warning prefixes: warnings go through
//    ctx.warn with the bare message (extractor_common convention).
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH2B_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch2_draft_b.cpp batch2_draft_b_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch2b
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "jsinterp.hpp"
#include "traversal.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include "xml_mini.hpp"
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <algorithm>
#include <chrono>
#include <cctype>
#include <cstdio>
#include <ctime>
#include <map>
#include <memory>
#include <optional>
#include <random>
#include <regex>
#include <string>
#include <utility>
#include <vector>

namespace ytdlp {
namespace {

// Placeholder secrets (see header). NOT transcribed upstream values.
const char* kB2bHotStarPlaceholderAkamaiKey = "placeholder-akamai-key";
const char* kB2bHotStarPlaceholderDeviceId = "placeholder-device-id";
const char* kB2bIqiyiPlaceholderKey = "placeholder-iqiyi-key";
const char* kB2bIqiyiPlaceholderSrc = "placeholder-iqiyi-src";

// ---- small Value helpers (b2b_-prefixed) ----

const Value* b2b_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
const Value* b2b_path(const Value& v,
                      const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = b2b_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
// Python parent[key] where the value is then subscripted/called:
// KeyError/TypeError -> ExtractorError.
Value b2b_require_obj(const Value& parent, const std::string& key,
                      const std::string& video_id) {
    const Value* v = b2b_get(parent, key);
    if (!v || !v->is_object())
        throw ExtractorError("Unable to extract " + key, false, "",
                             video_id);
    return v->deep_copy();
}
Value b2b_require_value(const Value& parent, const std::string& key,
                        const std::string& video_id) {
    const Value* v = b2b_get(parent, key);
    if (!v)
        throw ExtractorError("Unable to extract " + key, false, "",
                             video_id);
    return v->deep_copy();
}
// traverse {str}: only actual strings survive.
std::optional<std::string> b2b_str_field(const Value& v,
                                         const std::string& key) {
    const Value* f = b2b_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// traverse {int} then {str_or_none}: JSON numbers that are integral
// (Python bool is an int subclass: true -> 'True' via str_or_none).
std::optional<std::string> b2b_int_str_field(const Value& v,
                                             const std::string& key) {
    const Value* f = b2b_get(v, key);
    if (!f) return std::nullopt;
    if (f->is_bool()) return str_or_none(*f);
    if (f->is_number() &&
        f->as_number() == static_cast<long long>(f->as_number()))
        return str_or_none(*f);
    return std::nullopt;
}
std::optional<long long> b2b_int_field(const Value& v,
                                       const std::string& key,
                                       double scale = 1) {
    const Value* f = b2b_get(v, key);
    if (!f || f->is_null()) return std::nullopt;
    return int_or_none(*f, scale);
}
void b2b_set_str(Value& out, const std::string& key,
                 const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void b2b_set_ll(Value& out, const std::string& key,
                const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
void b2b_set_non_null(Value& out, const std::string& key, Value v) {
    if (!v.is_null()) out.set(key, std::move(v));
}
bool b2b_param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* v = b2b_get(ctx.params, key);
    return v && v->truthy();
}
void b2b_warn(ExtractContext& ctx, const std::string& msg) {
    if (ctx.warn) ctx.warn(msg);
}
// Python raise_no_formats(msg, expected=True, video_id): softened to
// a warning by ignore_no_formats_error / wait_for_video.
void b2b_raise_no_formats(ExtractContext& ctx, const std::string& msg,
                          const std::string& video_id) {
    if (b2b_param_truthy(ctx, "ignore_no_formats_error") ||
        b2b_param_truthy(ctx, "wait_for_video")) {
        b2b_warn(ctx, msg);
        return;
    }
    throw ExtractorError(msg, true, "", video_id);
}
// Python report_drm(video_id).
void b2b_report_drm(ExtractContext& ctx, const std::string& video_id) {
    b2b_raise_no_formats(ctx, "This video is DRM protected", video_id);
}
// Python raise_geo_restricted(countries, metadata_available).
void b2b_raise_geo(ExtractContext& ctx,
                   const std::vector<std::string>& countries,
                   bool metadata_available) {
    const std::string msg =
        "This video is not available from your location due to geo "
        "restriction";
    if (metadata_available &&
        (b2b_param_truthy(ctx, "ignore_no_formats_error") ||
         b2b_param_truthy(ctx, "wait_for_video"))) {
        b2b_warn(ctx, msg);
        return;
    }
    throw GeoRestrictedError(msg, countries);
}
SearchOpts b2b_opts(ExtractContext& ctx, bool fatal) {
    SearchOpts o;
    o.fatal = fatal;
    if (!fatal) o.default_value = Value();  // Python default=None
    o.warn = ctx.warn;
    return o;
}
// Python _search_regex(pattern, text, name, default=None).
std::optional<std::string> b2b_rx(ExtractContext& ctx,
                                  const std::string& pattern,
                                  const std::string& text,
                                  const std::string& name) {
    auto hit = search_regex({pattern}, text, name, b2b_opts(ctx, false));
    if (!hit || !hit->is_string()) return std::nullopt;
    return hit->as_string();
}
// Python _search_regex(pattern, text, name) fatal.
std::string b2b_rx_fatal(ExtractContext& ctx,
                         const std::string& pattern,
                         const std::string& text,
                         const std::string& name) {
    auto hit = search_regex({pattern}, text, name, b2b_opts(ctx, true));
    if (!hit || !hit->is_string())
        throw ExtractorError("Unable to extract " + name);
    return hit->as_string();
}
std::string b2b_hex(const unsigned char* p, unsigned int n) {
    static const char* h = "0123456789abcdef";
    std::string s;
    for (unsigned int i = 0; i < n; ++i) {
        s += h[p[i] >> 4];
        s += h[p[i] & 15];
    }
    return s;
}
std::string b2b_md5_hex(const std::string& s) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_Digest(s.data(), s.size(), digest, &len, EVP_md5(), nullptr);
    return b2b_hex(digest, len);
}
long long b2b_now_ms() {
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}
// js_to_json with numeric keys pre-quoted (see header).
std::string b2b_js_to_json(const std::string& s) {
    try {
        static const std::regex numeric_key(
            R"RE(([{,]\s*)(\d+)(\s*:))RE");
        return js_to_json(
            std::regex_replace(s, numeric_key, "$1\"$2\"$3"));
    } catch (const std::regex_error&) {
        return js_to_json(s);
    }
}
std::string b2b_trim(const std::string& s) {
    size_t a = 0, b = s.size();
    while (a < b && std::isspace((unsigned char)s[a])) ++a;
    while (b > a && std::isspace((unsigned char)s[b - 1])) --b;
    return s.substr(a, b - a);
}

// ===== hotstar.py =====

// ---- HotStarBaseIE (plain struct, not registered) ----
struct HotStarBase {
    static constexpr const char* kBaseUrl = "https://www.hotstar.com";
    static constexpr const char* kApiUrl = "https://api.hotstar.com";
    static constexpr const char* kApiUrlV2 =
        "https://www.hotstar.com/api/internal/bff/v2";
    static constexpr long long kPageSize = 100;  // HotStarSeriesIE

    // Deviation: no cookie jar, so subscription detection always
    // returns false (see header); FREE headers are always sent.
    static bool has_active_subscription() { return false; }

    // Python _call_api_v1.
    static std::optional<Value> call_api_v1(
        ExtractContext& ctx, const std::string& path,
        const std::string& video_id, bool fatal,
        const std::map<std::string, std::string>& query) {
        return ctx.json(std::string(kApiUrl) + "/o/v1/" + path, video_id,
                        fatal, std::nullopt, query,
                        {{"x-country-code", "IN"},
                         {"x-platform-code", "PCTV"}});
    }

    // Python _call_api_impl. Deviation: placeholder Akamai key,
    // no x-hs-usertoken, placeholder device id, FREE headers (see
    // header). st is local time (x-origin-date unreadable).
    static Value call_api_impl(
        ExtractContext& ctx, const std::string& path,
        const std::string& video_id,
        const std::map<std::string, std::string>& query) {
        long long st = static_cast<long long>(std::time(nullptr));
        long long exp = st + 6000;
        std::string auth = "st=" + std::to_string(st) +
                           "~exp=" + std::to_string(exp) + "~acl=/*";
        unsigned char digest[EVP_MAX_MD_SIZE];
        unsigned int len = 0;
        std::string key = kB2bHotStarPlaceholderAkamaiKey;
        HMAC(EVP_sha256(), key.data(), static_cast<int>(key.size()),
             reinterpret_cast<const unsigned char*>(auth.data()),
             auth.size(), digest, &len);
        auth += "~hmac=" + b2b_hex(digest, len);
        auto response = ctx.json(
            std::string(kApiUrlV2) + "/" + path, video_id, true,
            std::nullopt, query,
            {{"user-agent",
              "Hotstar;in.startv.hotstar/25.06.30.0.11580 (Android/12)"},
             {"x-hs-client",
              "platform:android;app_id:in.startv.hotstar;"
              "app_version:25.06.30.0;os:Android;os_version:12;"
              "schema_version:0.0.1523"},
             {"x-hs-platform", "android"},
             {"hotstarauth", auth},
             {"x-hs-device-id", kB2bHotStarPlaceholderDeviceId},
             {"content-type", "application/json"}});
        const Value* success =
            response ? b2b_get(*response, "success") : nullptr;
        if (!success || !success->is_object())
            throw ExtractorError("API call was unsuccessful", false, "",
                                 video_id);
        return success->deep_copy();
    }

    // Python _call_api_v2 (query values are JSON dumps with
    // separators=(',', ':') upstream; written out verbatim).
    static Value call_api_v2(ExtractContext& ctx,
                             const std::string& path,
                             const std::string& video_id,
                             const std::string& content_type) {
        return call_api_impl(
            ctx, path, video_id,
            {{"content_id", video_id},
             {"filters", "content_type=" + content_type},
             {"client_capabilities",
              "{\"package\":[\"dash\",\"hls\"],\"container\":[\"fmp4\","
              "\"fmp4br\",\"ts\"],\"ads\":[\"non_ssai\",\"ssai\"],"
              "\"audio_channel\":[\"stereo\",\"dolby51\",\"atmos\"],"
              "\"encryption\":[\"plain\",\"widevine\"],"
              "\"video_codec\":[\"h264\",\"h265\"],"
              "\"video_codec_non_secure\":[\"h264\",\"h265\",\"vp9\"],"
              "\"ladder\":[\"phone\",\"tv\",\"full\"],"
              "\"resolution\":[\"hd\",\"4k\"],"
              "\"true_resolution\":[\"hd\",\"4k\"],"
              "\"dynamic_range\":[\"sdr\",\"hdr\"]}"},
             {"drm_parameters",
              "{\"widevine_security_level\":[\"SW_SECURE_DECODE\","
              "\"SW_SECURE_CRYPTO\"],\"hdcp_version\":[\"HDCP_V2_2\","
              "\"HDCP_V2_1\",\"HDCP_V2\",\"HDCP_V1\"]}"}});
    }

    // Python _parse_metadata_v1 (traverse dict; nulls dropped).
    static Value parse_metadata_v1(const Value& video_data) {
        Value out = Value::object({});
        b2b_set_str(out, "id", b2b_str_field(video_data, "contentId"));
        b2b_set_str(out, "title", b2b_str_field(video_data, "title"));
        b2b_set_str(out, "description",
                    b2b_str_field(video_data, "description"));
        b2b_set_ll(out, "duration",
                   b2b_int_field(video_data, "duration"));
        // (('broadcastDate', 'startDate'), {int_or_none}, any):
        // first branch yielding a non-null int.
        auto ts = b2b_int_field(video_data, "broadcastDate");
        if (!ts) ts = b2b_int_field(video_data, "startDate");
        b2b_set_ll(out, "timestamp", ts);
        b2b_set_ll(out, "release_year",
                   b2b_int_field(video_data, "year"));
        b2b_set_str(out, "channel",
                    b2b_str_field(video_data, "channelName"));
        b2b_set_str(out, "channel_id",
                    b2b_int_str_field(video_data, "channelId"));
        b2b_set_str(out, "series",
                    b2b_str_field(video_data, "showName"));
        b2b_set_str(out, "season",
                    b2b_str_field(video_data, "seasonName"));
        b2b_set_ll(out, "season_number",
                   b2b_int_field(video_data, "seasonNo"));
        b2b_set_str(out, "season_id",
                    b2b_int_str_field(video_data, "seasonId"));
        b2b_set_str(out, "episode", b2b_str_field(video_data, "title"));
        b2b_set_ll(out, "episode_number",
                   b2b_int_field(video_data, "episodeNo"));
        return out;
    }

    static std::string video_url(const std::string& video_id,
                                 const std::optional<std::string>& type,
                                 const std::optional<std::string>& root) {
        std::string r;
        if (root) {
            r = *root;
        } else {
            r = join_nonempty({std::string(kBaseUrl), type}, "/");
        }
        return r + "/ignore_me/" + video_id;
    }

    // Python _fetch_page (one page; eager, see header caps).
    static std::vector<Value> fetch_page(
        ExtractContext& ctx, const std::string& path,
        const std::string& item_id,
        std::map<std::string, std::string> query,
        const std::string& root, long long page) {
        query["tao"] = std::to_string(page * kPageSize);
        query["tas"] = std::to_string(kPageSize);
        auto resp = call_api_v1(ctx, path, item_id, true, query);
        const Value* results =
            resp ? b2b_path(*resp, {"body", "results"}) : nullptr;
        if (!results || !results->is_object())
            throw ExtractorError("Unable to extract results", false, "",
                                 item_id);
        // traverse (('assets', None), 'items', lambda v:
        // v['contentId']): items under results.assets first, then
        // results.items; keep items with a truthy contentId.
        std::vector<Value> entries;
        std::vector<const Value*> containers;
        if (const Value* assets = b2b_get(*results, "assets"))
            containers.push_back(assets);
        containers.push_back(results);
        for (const Value* c : containers) {
            const Value* items = b2b_get(*c, "items");
            if (!items || !items->is_array()) continue;
            for (const Value& video : items->as_array()) {
                const Value* cid = b2b_get(video, "contentId");
                if (!cid || !cid->truthy()) continue;
                auto cid_str = str_or_none(*cid);
                if (!cid_str) continue;
                Value meta = parse_metadata_v1(video);
                entries.push_back(url_result(
                    video_url(*cid_str, std::nullopt, root), "HotStar",
                    b2b_str_field(meta, "id"),
                    b2b_str_field(meta, "title"), false, meta));
            }
        }
        return entries;
    }
};

// ---- HotStarIE ----
class HotStarIE : public InfoExtractor, public HotStarBase {
public:
    std::string ie_key() const override { return "HotStar"; }
    std::string valid_url() const override {
        // (?x) flattened, conditional/lookahead rewritten (header).
        return R"RE(https?://(?:www\.)?hotstar\.com/(?:in/)?(?:(?P<type>movies|sports|clips|episode)/[^?#]*[^/?#]+/(?P<id>\d{10})|(?P<type2>tv|shows)/(?:[^/?#]+/){2}[^/?#]+/(?P<id2>\d{10})|(?:[^/?#i][^/?#]*|i(?:[^n/?#][^/?#]*)?|in[^/?#]+)/(?P<id3>\d{10})))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        auto grp = [&](const char* k) -> std::optional<std::string> {
            auto it = named.find(k);
            if (it == named.end() || it->second.empty())
                return std::nullopt;
            return it->second;
        };
        std::string video_id =
            grp("id").value_or(grp("id2").value_or(grp("id3").value_or("")));
        std::optional<std::string> raw_type =
            grp("type") ? grp("type") : grp("type2");
        static const std::map<std::string, std::string> kType = {
            {"movies", "movie"}, {"sports", "match"},
            {"episode", "episode"}, {"tv", "episode"},
            {"shows", "episode"}, {"clips", "content"}};
        std::string video_type =
            raw_type ? kType.at(*raw_type) : "content";
        // Deviation: cookie/login check stubbed as present.
        auto detail = call_api_v1(
            ctx, video_type + "/detail", video_id, false,
            {{"tas", "5"}, {"contentId", video_id}});
        Value video_data = Value::object({});
        if (detail) {
            if (const Value* item =
                    b2b_path(*detail, {"body", "results", "item"}))
                if (item->is_object()) video_data = item->deep_copy();
        }
        if (const Value* drm = b2b_get(video_data, "drmProtected"))
            if (drm->truthy()) b2b_report_drm(ctx, video_id);

        bool geo_restricted = false;  // never set: no HTTP status
        bool has_drm = false;
        std::vector<Value> formats;
        Value subs = Value::object({});
        std::map<std::string, std::string> headers = {
            {"Referer", std::string(kBaseUrl) + "/in"}};
        static const std::map<std::string, std::string> kContentType = {
            {"movie", "MOVIE"}, {"episode", "EPISODE"},
            {"match", "SPORT"}, {"content", "CLIPS"}};
        std::string content_type =
            b2b_str_field(video_data, "contentType")
                .value_or(kContentType.at(video_type));

        // Fetching server time: request kept (fatal), header
        // unreadable, local time used in call_api_impl.
        if (!ctx.webpage(std::string(kBaseUrl) + "/in", video_id))
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        Value watch =
            call_api_v2(ctx, "pages/watch", video_id, content_type);
        // traverse page.spaces.player.widget_wrappers[template ==
        // 'PlayerWidget'].widget.data.player_config, any, require.
        std::optional<Value> player_config;
        const Value* wrappers = b2b_path(
            watch, {"page", "spaces", "player", "widget_wrappers"});
        if (wrappers && wrappers->is_array()) {
            for (const Value& w : wrappers->as_array()) {
                if (b2b_str_field(w, "template") !=
                    std::optional<std::string>("PlayerWidget"))
                    continue;
                const Value* pc =
                    b2b_path(w, {"widget", "data", "player_config"});
                if (pc && pc->is_object()) {
                    player_config = pc->deep_copy();
                    break;
                }
            }
        }
        if (!player_config)
            throw ExtractorError("Unable to extract player config",
                                 false, "", video_id);

        // traverse (('media_asset','media_asset_v2'),
        // ('primary','fallback'), all, url_or_none(content_url)).
        std::vector<Value> playback_sets;
        for (const char* asset_key : {"media_asset", "media_asset_v2"}) {
            const Value* asset = b2b_get(*player_config, asset_key);
            if (!asset) continue;
            for (const char* sub_key : {"primary", "fallback"}) {
                const Value* sub = b2b_get(*asset, sub_key);
                if (!sub) continue;
                std::vector<const Value*> items;
                if (sub->is_array()) {
                    for (const Value& e : sub->as_array())
                        items.push_back(&e);
                } else {
                    items.push_back(sub);
                }
                for (const Value* e : items) {
                    auto cu = b2b_str_field(*e, "content_url");
                    if (cu && url_or_none(*cu))
                        playback_sets.push_back(e->deep_copy());
                }
            }
        }

        static const std::map<std::string, std::string> kIgnoreMap = {
            {"res", "resolution"},
            {"vcodec", "video_codec"},
            {"dr", "dynamic_range"}};
        static const std::map<std::string, std::string> kTagFields = {
            {"language", "language"},
            {"acodec", "audio_codec"},
            {"vcodec", "video_codec"}};

        for (const Value& playback_set : playback_sets) {
            std::string tags =
                b2b_str_field(playback_set, "playback_tags").value_or("");
            bool ignored = false;
            for (const auto& [key, prefix] : kIgnoreMap) {
                for (const std::string& ignore :
                     configuration_arg(ctx.params, key, "HotStar")) {
                    if (tags.find(prefix + ":" + ignore) !=
                        std::string::npos)
                        ignored = true;
                }
            }
            if (ignored) continue;
            std::map<std::string, std::optional<std::string>> tag_dict;
            size_t pos = 0;
            while (pos <= tags.size()) {
                size_t semi = tags.find(';', pos);
                std::string t = tags.substr(
                    pos, semi == std::string::npos ? std::string::npos
                                                   : semi - pos);
                size_t colon = t.find(':');
                if (colon == std::string::npos) {
                    tag_dict[t] = std::nullopt;
                } else {
                    tag_dict[t.substr(0, colon)] =
                        t.substr(colon + 1);
                }
                if (semi == std::string::npos) break;
                pos = semi + 1;
            }
            auto tag = [&](const std::string& k)
                -> std::optional<std::string> {
                auto it = tag_dict.find(k);
                return it == tag_dict.end() ? std::nullopt : it->second;
            };
            auto encryption = tag("encryption");
            if (encryption && *encryption != "plain") {
                has_drm = true;
                continue;
            }
            std::string format_url =
                *b2b_str_field(playback_set, "content_url");
            // re.sub(r'(?<=//staragvod)(\d)', r'web\1', url)
            const std::string marker = "//staragvod";
            size_t mp = format_url.find(marker);
            if (mp != std::string::npos &&
                mp + marker.size() < format_url.size() &&
                std::isdigit(
                    (unsigned char)format_url[mp + marker.size()])) {
                format_url.insert(mp + marker.size(), "web");
            }
            std::string ext = determine_ext(format_url).value_or("");
            std::vector<Value> current_formats;
            Value current_subs = Value::object({});
            try {
                if (tags.find("package:hls") != std::string::npos ||
                    ext == "m3u8") {
                    M3u8Opts opts;
                    opts.ext = "mp4";
                    auto [f, s] = ctx.m3u8_formats_and_subtitles(
                        format_url, video_id, opts);
                    current_formats = std::move(f);
                    current_subs = std::move(s);
                } else if (tags.find("package:dash") !=
                               std::string::npos ||
                           ext == "mpd") {
                    auto [f, s] = ctx.mpd_formats_and_subtitles(
                        format_url, video_id, ManifestOpts{});
                    current_formats = std::move(f);
                    current_subs = std::move(s);
                } else if (ext == "f4m") {
                    // XXX: produce broken files (upstream pass)
                } else {
                    Value f = Value::object({{"url", Value(format_url)}});
                    b2b_set_ll(f, "width",
                               b2b_int_field(playback_set, "width"));
                    b2b_set_ll(f, "height",
                               b2b_int_field(playback_set, "height"));
                    current_formats.push_back(std::move(f));
                }
            } catch (const ExtractorError&) {
                // Upstream: 403/474 -> geo_restricted, else
                // write_debug. No status here (see header).
                continue;
            }
            for (Value& f : current_formats) {
                for (const auto& [k, v] : kTagFields) {
                    const Value* cur = b2b_get(f, k);
                    if (!cur || !cur->truthy())
                        b2b_set_str(f, k, tag(v));
                }
                auto vcodec = b2b_str_field(f, "vcodec");
                if (vcodec != std::optional<std::string>("none") &&
                    !b2b_get(f, "dynamic_range"))
                    b2b_set_str(f, "dynamic_range",
                                tag("dynamic_range"));
                auto acodec = b2b_str_field(f, "acodec");
                bool has_audio =
                    acodec != std::optional<std::string>("none");
                if (has_audio && !b2b_get(f, "audio_channels")) {
                    auto channel = tag("audio_channel");
                    std::optional<long long> channels;
                    if (channel == std::optional<std::string>("stereo"))
                        channels = 2;
                    else if (channel ==
                             std::optional<std::string>("dolby51"))
                        channels = 6;
                    b2b_set_ll(f, "audio_channels", channels);
                    // Guarded upstream KeyError (see header).
                    std::string fid =
                        b2b_str_field(f, "format_id").value_or("");
                    std::string note =
                        b2b_str_field(f, "format_note").value_or("");
                    if (fid.find("Audio_Description") !=
                            std::string::npos ||
                        note.find("Audio Description") !=
                            std::string::npos) {
                        double pref = -1;
                        if (const Value* p =
                                b2b_get(f, "source_preference"))
                            if (p->is_number()) pref = p->as_number();
                        f.set("source_preference", Value(-99 + pref));
                    }
                }
                std::string note = join_nonempty(
                    {tag("ladder"),
                     has_audio ? tag("audio_channel") : std::nullopt,
                     b2b_str_field(f, "format_note")},
                    ", ");
                if (!note.empty())
                    f.set("format_note", Value(note));
                else
                    f.erase("format_note");
            }
            for (auto& f : current_formats)
                formats.push_back(std::move(f));
            subs = merge_subtitles({subs, current_subs});
        }

        if (formats.empty()) {
            if (geo_restricted) {
                b2b_raise_geo(ctx, {"IN"}, true);
            } else if (has_drm) {
                b2b_report_drm(ctx, video_id);
            } else if (!has_active_subscription()) {
                b2b_raise_no_formats(
                    ctx,
                    "Your account does not have access to this "
                    "content",
                    video_id);
            }
        }
        Value formats_arr = Value::array({});
        for (auto& f : formats) formats_arr.as_array().push_back(f);
        remove_duplicate_formats(formats_arr);
        for (Value& f : formats_arr.as_array()) {
            Value hdrs = Value::object({});
            if (const Value* h = b2b_get(f, "http_headers"))
                if (h->is_object()) hdrs = h->deep_copy();
            for (const auto& [k, v] : headers) hdrs.set(k, Value(v));
            f.set("http_headers", hdrs);
        }
        Value out = parse_metadata_v1(video_data);
        out.set("id", Value(video_id));
        out.set("formats", formats_arr);
        out.set("subtitles", subs);
        return out;
    }
};

// ---- HotStarPrefixIE ----
class HotStarPrefixIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "HotStarPrefix"; }
    std::string valid_url() const override {
        return R"RE(hotstar:(?:(?P<type>\w+):)?(?P<id>\d+)$)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        (void)ctx;
        auto [named, groups] = match_valid_url(url);
        std::string video_id = named.count("id") ? named["id"] : "";
        std::optional<std::string> type;
        if (named.count("type") && !named["type"].empty())
            type = named["type"];
        return url_result(
            HotStarBase::video_url(video_id, type, std::nullopt),
            "HotStar", video_id);
    }
};

// ---- HotStarSeriesIE ----
class HotStarSeriesIE : public InfoExtractor, public HotStarBase {
public:
    std::string ie_key() const override { return "HotStarSeries"; }
    std::string valid_url() const override {
        return R"RE((?P<url>https?://(?:www\.)?hotstar\.com(?:/in)?/(?:tv|shows)/[^/]+/(?P<id>\d+))/?(?:[#?]|$))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        std::string series_url = named["url"];
        std::string series_id = named["id"];
        auto detail = call_api_v1(ctx, "show/detail", series_id, true,
                                  {{"contentId", series_id}});
        const Value* eid_v =
            detail ? b2b_path(*detail, {"body", "results", "item", "id"})
                   : nullptr;
        auto eid = eid_v ? str_or_none(*eid_v) : std::nullopt;
        if (!eid)
            throw ExtractorError("Unable to extract id", false, "",
                                 series_id);
        // OnDemandPagedList, eager + capped (see header). Upstream
        // stops when a page yields fewer than _PAGE_SIZE entries.
        std::vector<Value> entries;
        for (long long page = 0; page < 1000; ++page) {
            auto page_entries = fetch_page(
                ctx, "tray/g/1/items", series_id,
                {{"etid", "0"}, {"eid", *eid}}, series_url, page);
            size_t got = page_entries.size();
            for (auto& e : page_entries) {
                if (entries.size() >= 10000) break;
                entries.push_back(std::move(e));
            }
            if (got < static_cast<size_t>(kPageSize)) break;
            if (entries.size() >= 10000) {
                b2b_warn(ctx, "HotStarSeries entries truncated at "
                              "10000 (safety cap)");
                break;
            }
            if (page == 999)
                b2b_warn(ctx, "HotStarSeries pages truncated at 1000 "
                              "(safety cap)");
        }
        Value arr = Value::array({});
        for (auto& e : entries) arr.as_array().push_back(std::move(e));
        return playlist_result(arr, series_id);
    }
};

// ===== ign.py =====

// ---- IGNBaseIE (plain struct, not registered) ----
struct IGNBase {
    // Python _call_api. Deviation: no HTTP status, so the 404
    // 'Content not found: expired?' mapping in _checked_call_api
    // cannot fire; failures throw the generic fetch error.
    static Value call_api(ExtractContext& ctx,
                          const std::string& page_type,
                          const std::string& slug, bool fatal = true) {
        auto resp = ctx.json("http://apis.ign.com/" + page_type + "/v3/" +
                                 page_type + "s/slug/" + slug,
                             slug, fatal);
        if (!resp)
            throw ExtractorError("Unable to download JSON", false, "",
                                 slug);
        return *resp;
    }

    // Python _extract_video_info (fatal arg is unused upstream).
    static Value extract_video_info(ExtractContext& ctx,
                                    const Value& video) {
        Value id_v = b2b_require_value(video, "videoId", "");
        auto video_id = str_or_none(id_v);
        if (!video_id)
            throw ExtractorError("Unable to extract videoId");
        std::vector<Value> formats;
        Value refs = Value::object({});
        if (const Value* r = b2b_get(video, "refs"))
            if (r->is_object()) refs = r->deep_copy();
        if (auto m3u8_url = b2b_str_field(refs, "m3uUrl")) {
            if (url_or_none(*m3u8_url)) {
                M3u8Opts opts;
                opts.ext = "mp4";
                opts.entry_protocol = "m3u8_native";
                opts.m3u8_id = "hls";
                opts.fatal = false;
                auto f = ctx.m3u8_formats(*m3u8_url, *video_id, opts);
                for (auto& e : f) formats.push_back(std::move(e));
            }
        }
        if (auto f4m_url = b2b_str_field(refs, "f4mUrl")) {
            if (url_or_none(*f4m_url)) {
                ManifestOpts opts;
                opts.f4m_id = "hds";
                opts.fatal = false;
                auto f = ctx.f4m_formats(*f4m_url, *video_id, opts);
                for (auto& e : f) formats.push_back(std::move(e));
            }
        }
        if (const Value* assets = b2b_get(video, "assets")) {
            if (assets->is_array()) {
                for (const Value& asset : assets->as_array()) {
                    auto asset_url = b2b_str_field(asset, "url");
                    if (!asset_url || !url_or_none(*asset_url))
                        continue;
                    Value f = Value::object(
                        {{"url", Value(*asset_url)}});
                    b2b_set_ll(f, "tbr",
                               b2b_int_field(asset, "bitrate", 1000));
                    b2b_set_ll(f, "fps", b2b_int_field(asset, "frame_rate"));
                    b2b_set_ll(f, "height",
                               b2b_int_field(asset, "height"));
                    b2b_set_ll(f, "width", b2b_int_field(asset, "width"));
                    formats.push_back(std::move(f));
                }
            }
        }
        if (const Value* mezz =
                b2b_path(video, {"system", "mezzanineUrl"})) {
            if (mezz->is_string() && url_or_none(mezz->as_string())) {
                formats.push_back(Value::object({
                    {"ext", Value(determine_ext(mezz->as_string(), "mp4")
                                      .value_or("mp4"))},
                    {"format_id", Value("mezzanine")},
                    {"quality", Value(1)},
                    {"url", Value(mezz->as_string())},
                }));
            }
        }
        Value thumbnails = Value::array({});
        if (const Value* thumbs = b2b_get(video, "thumbnails")) {
            if (thumbs->is_array()) {
                for (const Value& t : thumbs->as_array()) {
                    auto u = b2b_str_field(t, "url");
                    if (u && url_or_none(*u))
                        thumbnails.as_array().push_back(
                            Value::object({{"url", Value(*u)}}));
                }
            }
        }
        Value tags = Value::array({});
        if (const Value* tag_list = b2b_get(video, "tags")) {
            if (tag_list->is_array()) {
                for (const Value& t : tag_list->as_array()) {
                    auto name = b2b_str_field(t, "displayName");
                    if (!name) continue;
                    std::string stripped = b2b_trim(*name);
                    if (!stripped.empty())
                        tags.as_array().push_back(Value(stripped));
                }
            }
        }
        Value metadata = Value::object({});
        if (const Value* m = b2b_get(video, "metadata"))
            if (m->is_object()) metadata = m->deep_copy();
        std::optional<std::string> title;
        for (const char* k : {"longTitle", "title", "name"}) {
            auto v = b2b_str_field(metadata, k);
            if (v && !b2b_trim(*v).empty()) {
                title = b2b_trim(*v);
                break;
            }
        }
        Value out = Value::object({{"id", Value(*video_id)}});
        b2b_set_str(out, "title", title);
        if (const Value* d = b2b_get(metadata, "description"))
            b2b_set_str(out, "description", strip_or_none(*d));
        if (auto pd = b2b_str_field(metadata, "publishDate"))
            b2b_set_ll(out, "timestamp", parse_iso8601(*pd));
        b2b_set_ll(out, "duration", b2b_int_field(metadata, "duration"));
        out.set("thumbnails", thumbnails);
        Value formats_arr = Value::array({});
        for (auto& f : formats) formats_arr.as_array().push_back(f);
        out.set("formats", formats_arr);
        out.set("tags", tags);
        return out;
    }
};

// ---- IGNIE ----
class IGNIE : public InfoExtractor, public IGNBase {
public:
    std::string ie_key() const override { return "IGN"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:.+?\.ign|www\.pcmag)\.com/videos(?:/(?:\d{4}/\d{2}/\d{2}/)?(?P<id>.+?)(?:[/?&#]|$)|(?:/?\?(?P<filt>[^&#]+))?))RE";
    }
    // Python _extract_embed_urls (classmethod).
    static std::vector<std::string> extract_embed_urls(
        const std::string& url, const std::string& webpage) {
        std::vector<std::string> out;
        std::string grid;
        try {
            // Linear engine (was std::regex over the whole page);
            // the (?!\B|-) lookahead after content-feed-grid is
            // approximated by \b.
            static const PyRegex section_re(
                R"RE((?s)<section\b[^>]+\bclass\s*=\s*['"](?:[\w-]+\s+)*?content-feed-grid\b[^>]*>(.+?)</section[^>]*>)RE");
            RegexMatch m;
            if (section_re.search_match(webpage, m))
                grid = m[1].str();
        } catch (const std::exception&) {
        }
        if (grid.empty()) return out;
        try {
            static const PyRegex anchor_re(
                R"RE(<a\b[^>]+\bhref\s*=\s*('|")(/videos(?:/(?:\d{4}/\d{2}/\d{2}/)?(?:.+?)))\1)RE");
            RegexMatch m;
            size_t off = 0;
            auto budget = PyRegex::make_budget(
                grid.size(), std::chrono::seconds(20));
            while (anchor_re.search_match_from(grid, off, m, &budget)) {
                auto joined = urljoin(url, m[2].str());
                if (joined && !joined->empty()) out.push_back(*joined);
                off = static_cast<size_t>(m.position()) + m.length() +
                      (m.length() == 0 ? 1 : 0);
            }
        } catch (const std::regex_error&) {
        }
        return out;
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(url);
        std::string display_id =
            named.count("id") ? named["id"] : "";
        std::string filt = named.count("filt") ? named["filt"] : "";
        if (!display_id.empty()) {
            Value video = call_api(ctx, "video", display_id);
            Value info = extract_video_info(ctx, video);
            return merge_dicts(
                {Value::object({{"display_id", Value(display_id)}}),
                 info});
        }
        std::string playlist_id = filt.empty() ? "all" : filt;
        auto webpage = ctx.webpage(url, playlist_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", playlist_id);
        Value entries = Value::array({});
        for (const std::string& u : extract_embed_urls(url, *webpage))
            entries.as_array().push_back(url_result(u, "IGN"));
        return playlist_result(entries, playlist_id);
    }
};

// ---- IGNVideoIE ----
class IGNVideoIE : public InfoExtractor, public IGNBase {
public:
    std::string ie_key() const override { return "IGNVideo"; }
    std::string valid_url() const override {
        return R"RE(https?://.+?\.ign\.com/(?:[a-z]{2}/)?[^/]+/(?P<id>\d+)/(?:video|trailer)/)RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        // embed_url: path with last segment replaced by 'embed',
        // query/fragment preserved (urlunparse _replace(path=...)).
        std::string embed_url = url;
        size_t scheme_end = url.find("://");
        size_t path_start = scheme_end == std::string::npos
                                ? std::string::npos
                                : url.find('/', scheme_end + 3);
        if (path_start != std::string::npos) {
            size_t path_end = url.find_first_of("?#", path_start);
            std::string path = url.substr(
                path_start, path_end == std::string::npos
                                ? std::string::npos
                                : path_end - path_start);
            size_t last_slash = path.rfind('/');
            std::string new_path =
                (last_slash == std::string::npos
                     ? std::string()
                     : path.substr(0, last_slash)) +
                "/embed";
            embed_url = url.substr(0, path_start) + new_path +
                        (path_end == std::string::npos
                             ? std::string()
                             : url.substr(path_end));
        }
        auto resp = request_webpage(ctx.fetch, embed_url, video_id);
        if (!resp)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        std::string webpage = resp->content;
        std::string new_url = resp->final_url.empty() ? embed_url
                                                      : resp->final_url;
        auto qs = parse_qs(new_url);
        if (const std::vector<std::string>* url_param = qs.get("url")) {
            if (!url_param->empty() && !url_param->back().empty())
                return url_result(url_param->back(), "IGN");
        }
        auto video_elem = b2b_rx(
            ctx, R"RE((<div\b[^>]+\bdata-video-id\s*=\s*[^>]+>))RE",
            webpage, "video element");
        if (!video_elem) {
            if (new_url == url)
                throw ExtractorError("Redirect loop: " + url, false, "",
                                     video_id);
            return url_result(new_url);
        }
        Value attrs = extract_attributes(*video_elem);
        std::string video_data_str =
            b2b_str_field(attrs, "data-settings").value_or("{}");
        auto parsed = parse_json_ie(video_data_str, video_id);
        if (!parsed)
            throw ExtractorError("Unable to extract video", false, "",
                                 video_id);
        Value video = b2b_require_obj(*parsed, "video", video_id);
        Value info = extract_video_info(ctx, video);
        return merge_dicts(
            {Value::object({{"display_id", Value(video_id)}}), info});
    }
};

// ---- IGNArticleIE ----
class IGNArticleIE : public InfoExtractor, public IGNBase {
public:
    std::string ie_key() const override { return "IGNArticle"; }
    std::string valid_url() const override {
        return R"RE(https?://.+?\.ign\.com/(?:articles(?:/\d{4}/\d{2}/\d{2})?|(?:[a-z]{2}/)?(?:[\w-]+/)*?feature/\d+)/(?P<id>[^/?&#]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string display_id = match_id(url).value_or("");
        // Deviation: any API failure takes the 503 webpage fallback
        // (no HTTP status; see header).
        std::optional<Value> article;
        try {
            article = call_api(ctx, "article", display_id, false);
        } catch (const ExtractorError&) {
            article = std::nullopt;
        }
        if (article && article->truthy()) {
            Value entries = Value::array({});
            const Value* relations =
                b2b_get(*article, "mediaRelations");
            if (relations && relations->is_array() &&
                !relations->as_array().empty()) {
                const Value* media_url_v = b2b_path(
                    relations->as_array()[0],
                    {"media", "metadata", "url"});
                if (media_url_v && media_url_v->is_string() &&
                    url_or_none(media_url_v->as_string()))
                    entries.as_array().push_back(
                        url_result(media_url_v->as_string(), "IGN"));
            }
            if (const Value* content = b2b_get(*article, "content")) {
                if (content->is_array()) {
                    for (const Value& c : content->as_array()) {
                        if (!c.is_string()) continue;
                        for (auto& m : findall_regex(
                                 R"RE((?:\[(?:ignvideo\s+url|youtube\s+clip_id)|<iframe[^>]+src)="([^"]+)")RE",
                                 c.as_string())) {
                            if (m.size() > 1 && url_or_none(m[1]))
                                entries.as_array().push_back(
                                    url_result(m[1]));
                        }
                    }
                }
            }
            std::optional<std::string> playlist_id;
            if (const Value* aid = b2b_get(*article, "articleId"))
                playlist_id = str_or_none(*aid);
            std::optional<std::string> title;
            if (const Value* headline =
                    b2b_path(*article, {"metadata", "headline"})) {
                if (headline->is_string() &&
                    !b2b_trim(headline->as_string()).empty())
                    title = b2b_trim(headline->as_string());
            }
            return playlist_result(entries, playlist_id, title);
        }

        auto webpage = ctx.webpage(url, display_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", display_id);
        SearchOpts meta_opts = b2b_opts(ctx, false);
        auto playlist_id =
            html_search_meta({"dable:item_id"}, *webpage, std::nullopt,
                             meta_opts);
        Value entries = Value::array({});
        if (playlist_id) {
            try {
                static const std::regex object_re(
                    R"RE(<object\b[^>]+\bclass\s*=\s*("|')ign-videoplayer\1[^>]*>([\s\S]+?)</object)RE");
                auto begin = std::sregex_iterator(webpage->begin(),
                                                  webpage->end(),
                                                  object_re);
                for (auto it = begin; it != std::sregex_iterator();
                     ++it) {
                    std::string params = (*it)[2].str();
                    auto flashvars_elem = b2b_rx(
                        ctx,
                        R"RE((<param\b[^>]+\bname\s*=\s*("|')flashvars\2[^>]*>))RE",
                        params, "flashvars");
                    Value attrs = extract_attributes(
                        flashvars_elem.value_or(""));
                    std::string value =
                        b2b_str_field(attrs, "value").value_or("");
                    auto fv = parse_qs("?" + value);
                    if (const auto* v_url = fv.get("url")) {
                        if (!v_url->empty() &&
                            url_or_none(v_url->back()))
                            entries.as_array().push_back(
                                url_result(v_url->back()));
                    }
                }
            } catch (const std::regex_error&) {
            }
        } else {
            playlist_id = b2b_rx(
                ctx, R"RE(\bdata-post-id\s*=\s*("|')(?P<id>[\da-f]+)\1)RE",
                *webpage, "id");
            // b2b_rx returns first group (the quote); re-search for
            // the id group explicitly.
            auto id_hit = search_regex_group(
                {R"RE(\bdata-post-id\s*=\s*("|')(?P<id>[\da-f]+)\1)RE"},
                *webpage, "id", "id", b2b_opts(ctx, false));
            playlist_id =
                (id_hit && id_hit->is_string())
                    ? std::optional<std::string>(id_hit->as_string())
                    : std::nullopt;
            Value nextjs = search_nextjs_data(*webpage, display_id,
                                              true, std::nullopt,
                                              ctx.warn);
            const Value* root_query =
                b2b_path(nextjs, {"props", "apolloState", "ROOT_QUERY"});
            const Value* apollo =
                b2b_path(nextjs, {"props", "apolloState"});
            if (root_query && root_query->is_object() && apollo) {
                for (const auto& [key, val] :
                     root_query->as_object()) {
                    if (key.rfind("videoPlayerProps(", 0) != 0)
                        continue;
                    auto ref = b2b_str_field(val, "__ref");
                    if (!ref) continue;
                    std::string modern = *ref;
                    size_t pp = modern.find("PlayerProps");
                    if (pp != std::string::npos)
                        modern.replace(pp, std::string("PlayerProps").size(),
                                       "ModernContent");
                    const Value* modern_v = b2b_get(*apollo, modern);
                    if (modern_v && modern_v->is_object()) continue;
                    const Value* video_v = b2b_get(*apollo, *ref);
                    Value video = (video_v && video_v->is_object())
                                      ? video_v->deep_copy()
                                      : Value::object({});
                    // Upstream _extract_video_info(video,
                    // fatal=False); videoId KeyError would crash
                    // there, here the entry is skipped.
                    if (!b2b_get(video, "videoId")) continue;
                    Value info = extract_video_info(ctx, video);
                    entries.as_array().push_back(merge_dicts(
                        {Value::object(
                             {{"display_id", Value(display_id)}}),
                         info}));
                }
            }
        }
        std::string title =
            og_search_title(*webpage, b2b_opts(ctx, false)).value_or("");
        try {
            static const std::regex ign_suffix(R"(\s+-\s+IGN\s*$)");
            title = std::regex_replace(title, ign_suffix, "");
        } catch (const std::regex_error&) {
        }
        return playlist_result(
            entries,
            playlist_id ? playlist_id
                        : std::optional<std::string>(display_id),
            title.empty() ? std::nullopt
                          : std::optional<std::string>(title));
    }
};

// ===== iqiyi.py =====

// ---- IqiyiIE ----
class IqiyiIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Iqiyi"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:[^.]+\.)?iqiyi\.com|www\.pps\.tv)/.+\.html)RE";
    }
private:
    // Python get_raw_data. Deviation: placeholder key/src (see
    // header), no geo-verification headers.
    Value get_raw_data(ExtractContext& ctx, const std::string& tvid,
                       const std::string& video_id) {
        long long tm = b2b_now_ms();
        std::string sc = b2b_md5_hex(std::to_string(tm) +
                                     kB2bIqiyiPlaceholderKey + tvid);
        auto resp = download_json(
            ctx.fetch,
            "http://cache.m.iqiyi.com/jp/tmts/" + tvid + "/" +
                video_id + "/",
            video_id, std::nullopt, true, std::nullopt, {},
            {{"tvid", tvid},
             {"vid", video_id},
             {"src", kB2bIqiyiPlaceholderSrc},
             {"sc", sc},
             {"t", std::to_string(tm)}},
            [](const std::string& s) {
                return remove_start(s, "var tvInfoJs=");
            },
            ctx.warn);
        if (!resp)
            throw ExtractorError("Unable to download JSON", false, "",
                                 video_id);
        return *resp;
    }
    // Python _extract_playlist (nullopt when no links).
    std::optional<Value> extract_playlist(ExtractContext& ctx,
                                          const std::string& webpage) {
        const long long kPageSize = 50;
        std::vector<std::string> links;
        for (auto& m : findall_regex(
                 R"RE(<a[^>]+class="site-piclist_pic_link"[^>]+href="(http://www\.iqiyi\.com/.+\.html)")RE",
                 webpage)) {
            if (m.size() > 1) links.push_back(m[1]);
        }
        if (links.empty()) return std::nullopt;
        std::string album_id = b2b_rx_fatal(
            ctx, R"RE(albumId\s*:\s*(\d+),)RE", webpage, "album ID");
        auto album_title = b2b_rx(
            ctx, R"RE(data-share-title="([^"]+)")RE", webpage,
            "album title");
        Value entries = Value::array({});
        for (const std::string& link : links)
            entries.as_array().push_back(url_result(link));
        // Start from 2: first page links are already on webpage.
        // Eager + capped at 1000 pages (see header).
        for (long long page_num = 2; page_num < 1002; ++page_num) {
            auto pagelist_page = ctx.webpage(
                "http://cache.video.qiyi.com/jp/avlist/" + album_id +
                    "/" + std::to_string(page_num) + "/" +
                    std::to_string(kPageSize) + "/",
                album_id);
            if (!pagelist_page)
                throw ExtractorError(
                    "Failed to download playlist page " +
                        std::to_string(page_num),
                    false, "", album_id);
            auto pagelist = parse_json_ie(
                remove_start(*pagelist_page, "var tvInfoJs="), album_id);
            const Value* vlist =
                pagelist ? b2b_path(*pagelist, {"data", "vlist"})
                         : nullptr;
            if (!vlist || !vlist->is_array())
                throw ExtractorError("Unable to extract vlist", false,
                                     "", album_id);
            for (const Value& item : vlist->as_array()) {
                auto vurl = b2b_str_field(item, "vurl");
                if (!vurl)
                    throw ExtractorError("Unable to extract vurl",
                                         false, "", album_id);
                entries.as_array().push_back(url_result(*vurl));
            }
            if (static_cast<long long>(vlist->as_array().size()) <
                kPageSize)
                break;
            if (page_num == 1001)
                b2b_warn(ctx, "Iqiyi playlist pages truncated at 1000 "
                              "(safety cap)");
        }
        return playlist_result(entries, album_id, album_title);
    }
public:
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        auto webpage = ctx.webpage(url, "temp_id");
        if (!webpage)
            throw ExtractorError("Unable to download webpage");
        auto tvid = b2b_rx(
            ctx, R"RE(data-(?:player|shareplattrigger)-tvid\s*=\s*['"](\d+))RE",
            *webpage, "tvid");
        if (!tvid) {
            if (auto playlist = extract_playlist(ctx, *webpage))
                return *playlist;
            throw ExtractorError("Can't find any video");
        }
        std::string video_id = b2b_rx_fatal(
            ctx,
            R"RE(data-(?:player|shareplattrigger)-videoid\s*=\s*['"]([a-f\d]+))RE",
            *webpage, "video_id");
        static const std::map<std::string, long long> kFormatsMap = {
            {"96", 1}, {"1", 2}, {"2", 3}, {"21", 4},
            {"4", 5},  {"17", 5}, {"5", 6}, {"18", 7}};
        Value formats = Value::array({});
        for (int attempt = 0; attempt < 5; ++attempt) {
            Value raw_data = get_raw_data(ctx, *tvid, video_id);
            auto code = b2b_str_field(raw_data, "code");
            if (!code)
                throw ExtractorError("Unable to extract code", false,
                                     "", video_id);
            if (*code != "A00000") {
                if (*code == "A00111") b2b_raise_geo(ctx, {}, false);
                throw ExtractorError(
                    "Unable to load data. Error code: " + *code, false,
                    "", video_id);
            }
            Value data = b2b_require_obj(raw_data, "data", video_id);
            const Value* vidl = b2b_get(data, "vidl");
            if (!vidl || !vidl->is_array())
                throw ExtractorError("Unable to extract vidl", false,
                                     "", video_id);
            for (const Value& stream : vidl->as_array()) {
                auto m3utx = b2b_str_field(stream, "m3utx");
                if (!m3utx) continue;
                Value vd_v = b2b_require_value(stream, "vd", video_id);
                auto vd = str_or_none(vd_v);
                if (!vd)
                    throw ExtractorError("Unable to extract vd", false,
                                         "", video_id);
                long long quality = -1;
                auto qit = kFormatsMap.find(*vd);
                if (qit != kFormatsMap.end()) quality = qit->second;
                formats.as_array().push_back(Value::object({
                    {"url", Value(*m3utx)},
                    {"format_id", Value(*vd)},
                    {"ext", Value("mp4")},
                    {"quality", Value(static_cast<double>(quality))},
                    {"protocol", Value("m3u8_native")},
                }));
            }
            if (!formats.as_array().empty()) break;
            // Deviation: _sleep(5, video_id) dropped.
        }
        std::optional<std::string> title =
            get_element_by_id("widget-videotitle", *webpage);
        if (!title || title->empty()) {
            auto by_class = get_element_by_attribute(
                "class", "mod-play-tit", *webpage);
            title = clean_html(by_class);
        }
        if (!title || title->empty()) {
            auto hit = html_search_regex(
                {R"RE(<span[^>]+data-videochanged-title="word"[^>]*>([^<]+)</span>)RE"},
                *webpage, "title", b2b_opts(ctx, true));
            if (hit && hit->is_string()) title = hit->as_string();
        }
        Value out = Value::object({{"id", Value(video_id)}});
        b2b_set_str(out, "title", title);
        out.set("formats", formats);
        return out;
    }
};

// ---- IqIE ----
class IqIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Iq"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?iq\.com/play/(?:[\w%-]*-)?(?P<id>\w+))RE";
    }
private:
    // Instance cache for player JS (deviation: not on-disk cache)
    // and possibly-updated bid tags (upstream mutates _BID_TAGS).
    mutable std::optional<std::string> player_js_cache_;
    mutable std::vector<std::pair<std::string, std::string>> bid_tags_ =
        {{"100", "240P"}, {"200", "360P"}, {"300", "480P"},
         {"500", "720P"}, {"600", "1080P"}, {"610", "1080P50"},
         {"700", "2K"},   {"800", "4K"}};
    std::string bid_tag(const std::string& bid) const {
        for (const auto& [k, v] : bid_tags_)
            if (k == bid) return v;
        return "";
    }
    std::vector<std::string> bid_keys() const {
        std::vector<std::string> keys;
        for (const auto& [k, v] : bid_tags_) keys.push_back(k);
        return keys;
    }

    // Python _extract_vms_player_js.
    std::string extract_vms_player_js(ExtractContext& ctx,
                                      const std::string& webpage,
                                      const std::string& video_id) const {
        if (player_js_cache_) return *player_js_cache_;
        std::string webpack_js_url = proto_relative_url(b2b_rx_fatal(
            ctx,
            R"RE(<script src="((?:https?:)?//stc\.iqiyipic\.com/_next/static/chunks/webpack-\w+\.js)")RE",
            webpage, "webpack URL"));
        auto webpack_js = ctx.webpage(webpack_js_url, video_id);
        if (!webpack_js)
            throw ExtractorError("Unable to download webpack JS",
                                 false, "", video_id);
        Value webpack_map = search_json(
            R"RE(["']\s*\+\s*)RE", *webpack_js, "JS locations", video_id,
            R"RE(\[\w+\]\+["']\.js)RE",
            R"RE({\s*(?:\d+\s*:\s*["'][\da-f]+["']\s*,?\s*)+})RE", true,
            std::nullopt,
            [](const std::string& s) { return b2b_js_to_json(s); },
            ctx.warn);
        Value replacement_map = search_json(
            R"RE(["']\s*\+\(\s*)RE", *webpack_js, "replacement map",
            video_id, R"RE(\[\w+\]\|\|\w+\)\+["']\.)RE",
            R"RE({\s*(?:\d+\s*:\s*["'][\w.-]+["']\s*,?\s*)+})RE", false,
            Value::object({}),
            [](const std::string& s) { return b2b_js_to_json(s); },
            ctx.warn);
        if (!webpack_map.is_object())
            throw ExtractorError("Unable to extract JS locations",
                                 false, "", video_id);
        // reversed(webpack_map): insertion order reversed.
        std::vector<std::pair<std::string, Value>> modules(
            webpack_map.as_object().begin(),
            webpack_map.as_object().end());
        for (auto it = modules.rbegin(); it != modules.rend(); ++it) {
            std::string real_module = it->first;
            if (auto repl = b2b_str_field(replacement_map, it->first))
                real_module = *repl;
            auto hash = str_or_none(it->second);
            if (!hash) continue;
            auto module_js = ctx.webpage(
                "https://stc.iqiyipic.com/_next/static/chunks/" +
                    real_module + "." + *hash + ".js",
                video_id, false);
            std::string js = module_js.value_or("");
            if (js.find("vms request") != std::string::npos) {
                player_js_cache_ = js;
                return js;
            }
        }
        throw ExtractorError("Unable to extract player JS", false, "",
                             video_id);
    }
    // Python _extract_cmd5x_function.
    std::string extract_cmd5x_function(ExtractContext& ctx,
                                       const std::string& webpage,
                                       const std::string& video_id) const {
        return b2b_rx_fatal(
            ctx,
            R"RE(,\s*(function\s*\([^\)]*\)\s*{\s*var _qda.+_qdc\(\)\s*})\s*,)RE",
            extract_vms_player_js(ctx, webpage, video_id),
            "signature function");
    }
    // Python _update_bid_tags.
    void update_bid_tags(ExtractContext& ctx,
                         const std::string& webpage,
                         const std::string& video_id) {
        Value extracted = search_json(
            R"RE(function\s*\([^)]*\)\s*\{\s*"use strict";?\s*var \w\s*=\s*)RE",
            extract_vms_player_js(ctx, webpage, video_id), "video tags",
            video_id, R"RE(\s*,\s*\w\s*=\s*\{\s*getNewVd)RE",
            R"RE({\s*\d+\s*:\s*\{\s*nbid\s*:.+}\s*})RE", false,
            Value(), [](const std::string& s) { return b2b_js_to_json(s); },
            ctx.warn);
        if (!extracted.is_object() || extracted.as_object().empty())
            return;
        std::vector<std::pair<std::string, std::string>> updated;
        for (const auto& [bid, entry] : extracted.as_object()) {
            std::string tag = bid_tag(bid);
            if (auto v = b2b_str_field(entry, "value")) tag = *v;
            updated.push_back({bid, tag});
        }
        bid_tags_ = std::move(updated);
    }
    // _DASH_JS replicated in C++ with cmd5x from JSInterpreter
    // (deviation: no PhantomJS; see header).
    std::map<std::string, std::string> dash_paths(
        ExtractContext& ctx, const std::string& webpage,
        const std::string& video_id, const std::string& tvid,
        const std::string& vid, const std::string& src) {
        std::string factory = extract_cmd5x_function(ctx, webpage,
                                                     video_id);
        // Rewrite <exports>.cmd5x to a local (see header: jsinterp
        // does not mutate argument objects). The exports parameter
        // is the factory's second parameter.
        {
            std::smatch pm;
            static const std::regex params_re(
                R"RE(function\s*\(\s*[\w$]*\s*,\s*([\w$]+))RE");
            if (std::regex_search(factory, pm, params_re)) {
                std::string exports = pm[1].str();
                std::regex assign_re(
                    "\\b" + exports +
                    "\\s*(?:\\.\\s*cmd5x|\\[\\s*['\"]cmd5x['\"]"
                    "\\s*\\])");
                factory = std::regex_replace(factory, assign_re,
                                             "__b2b_cmd5x");
            }
        }
        std::shared_ptr<JSFunction> cmd5x;
        // Interpreter must outlive cmd5x calls below (its scopes
        // back the extracted function).
        std::optional<JSInterpreter> jsi;
        try {
            jsi.emplace(
                "function __b2b_make_cmd5x() { var __b2b_cmd5x = "
                "null; var factory = " +
                factory +
                "; factory({}, {}, {}); return __b2b_cmd5x; }");
            JSValue fn = jsi->call_function("__b2b_make_cmd5x");
            if (!fn.is_function())
                throw ExtractorError("Unable to extract cmd5x", false,
                                     "", video_id);
            cmd5x = fn.fn_;
        } catch (const ExtractorError& e) {
            if (std::string(e.what()) == "Unable to extract cmd5x")
                throw;
            throw ExtractorError(
                std::string("Unable to evaluate cmd5x: ") + e.what(),
                false, "", video_id);
        } catch (const std::exception& e) {
            throw ExtractorError(
                std::string("Unable to evaluate cmd5x: ") + e.what(),
                false, "", video_id);
        }
        auto sign = [&](const std::string& s) -> std::string {
            JSValue r = cmd5x->call({JSValue::string(s)}, {}, 100);
            return r.js_str();
        };
        long long tm = b2b_now_ms();
        std::string auth_key =
            sign(sign("") + std::to_string(tm) + tvid);
        // k_uid: 32 chars, Math.floor(Math.random()*15) hex (0-e).
        std::string k_uid;
        {
            std::random_device rd;
            std::mt19937 gen(rd());
            std::uniform_int_distribution<int> dist(0, 14);
            static const char* h = "0123456789abcde";
            for (int i = 0; i < 32; ++i) k_uid += h[dist(gen)];
        }
        auto enc = [](const std::string& s) {
            // JS encodeURIComponent.
            return url_quote(s, "-_.!~*'()");
        };
        std::map<std::string, std::string> paths;
        std::vector<std::string> bids = {"0"};
        for (const auto& k : bid_keys()) bids.push_back(k);
        for (const std::string& bid : bids) {
            // Query object in _DASH_JS insertion order; uid=0,
            // dfp='', mode='intl', lang='en_us' (absent cookies).
            std::vector<std::pair<std::string, std::string>> query = {
                {"tvid", tvid}, {"bid", bid}, {"ds", "1"},
                {"vid", vid}, {"src", src}, {"vt", "0"},
                {"rs", "1"}, {"uid", "0"}, {"ori", "pcw"},
                {"ps", "1"}, {"k_uid", k_uid}, {"pt", "0"},
                {"d", "0"}, {"s", ""}, {"lid", ""}, {"slid", "0"},
                {"cf", ""}, {"ct", ""}, {"authKey", auth_key},
                {"k_tag", "1"}, {"ost", "0"}, {"ppt", "0"},
                {"dfp", ""},
                {"prio", "{\"ff\":\"f4v\",\"code\":2}"},
                {"k_err_retries", "0"}, {"up", ""}, {"su", "2"},
                {"applang", "en_us"}, {"sver", "2"},
                {"X-USER-MODE", "intl"}, {"qd_v", "2"},
                {"tm", std::to_string(tm)}, {"qdy", "a"},
                {"qds", "0"}, {"k_ft1", "143486267424900"},
                {"k_ft4", "1572868"}, {"k_ft7", "4"},
                {"k_ft5", "1"},
                {"bop", "{\"version\":\"10.0\",\"dfp\":\"\"}"},
            };
            std::vector<std::string> enc_params;
            for (const auto& [k, v] : query)
                enc_params.push_back(enc(k) + "=" + enc(v));
            enc_params.push_back("ut=0");
            std::string dash_path = "/dash?";
            for (size_t i = 0; i < enc_params.size(); ++i) {
                if (i) dash_path += "&";
                dash_path += enc_params[i];
            }
            dash_path += "&vf=" + sign(dash_path);
            paths[bid] = dash_path;
        }
        return paths;
    }
public:
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", video_id);
        update_bid_tags(ctx, *webpage, video_id);
        Value next_data = search_nextjs_data(*webpage, video_id, true,
                                             std::nullopt, ctx.warn);
        const Value* props = b2b_get(next_data, "props");
        if (!props)
            throw ExtractorError("Unable to extract props", false, "",
                                 video_id);
        Value page_data = Value::object({});
        if (const Value* pd =
                b2b_path(*props, {"initialState", "play"})) {
            if (pd->is_object()) page_data = pd->deep_copy();
        }
        Value video_info = b2b_require_obj(page_data, "curVideoInfo",
                                           video_id);
        // Deviation: uid=0 (no cookies), VIP call skipped, ut=['0'].
        std::string tvid =
            str_or_none(b2b_require_value(video_info, "tvId", video_id))
                .value_or("");
        std::string vid =
            str_or_none(b2b_require_value(video_info, "vid", video_id))
                .value_or("");
        std::string src = "04022001010011000000";
        if (const Value* ptid = b2b_path(
                *props, {"initialProps", "pageProps", "ptid"})) {
            if (ptid->is_string()) src = ptid->as_string();
        }
        auto paths = dash_paths(ctx, *webpage, video_id, tvid, vid, src);
        auto initial_resp = ctx.json(
            urljoin("https://cache-video.iq.com", paths["0"])
                .value_or(""),
            video_id);
        Value initial_format_data = Value::object({});
        if (initial_resp) {
            if (const Value* d = b2b_get(*initial_resp, "data"))
                if (d->is_object())
                    initial_format_data = d->deep_copy();
        }
        // previewTime/rtime under boss_ts.data or boss_ts.
        std::optional<double> preview_time;
        for (const auto& base :
             {std::vector<std::string>{"boss_ts", "data"},
              std::vector<std::string>{"boss_ts"}}) {
            const Value* node = b2b_path(initial_format_data, base);
            if (!node) continue;
            for (const char* k : {"previewTime", "rtime"}) {
                if (const Value* v = b2b_get(*node, k)) {
                    preview_time = float_or_none(*v);
                    if (preview_time) break;
                }
            }
            if (preview_time) break;
        }
        if (const Value* prv =
                b2b_path(initial_format_data, {"boss_ts", "data", "prv"})) {
            if (auto prv_int = int_or_none(*prv)) {
                if (*prv_int) {
                    std::string msg = "This preview video is limited";
                    if (preview_time) {
                        char buf[64];
                        std::snprintf(buf, sizeof(buf), " to %g seconds",
                                      *preview_time);
                        msg += buf;
                    }
                    b2b_warn(ctx, msg);
                }
            }
        }
        // Bids in first-seen order (upstream: set iteration).
        std::vector<std::string> bids;
        if (const Value* videos =
                b2b_path(initial_format_data, {"program", "video"})) {
            if (videos->is_array()) {
                for (const Value& v : videos->as_array()) {
                    const Value* bid_v = b2b_get(v, "bid");
                    auto bid = bid_v ? str_or_none(*bid_v)
                                     : std::nullopt;
                    if (bid &&
                        std::find(bids.begin(), bids.end(), *bid) ==
                            bids.end())
                        bids.push_back(*bid);
                }
            }
        }
        Value formats = Value::array({});
        for (const std::string& bid : bids) {
            auto path_it = paths.find(bid);
            if (path_it == paths.end()) {
                b2b_warn(ctx, "Unknown format id: " + bid +
                                  ". It is currently not being "
                                  "extracted");
                continue;
            }
            auto format_resp = ctx.json(
                urljoin("https://cache-video.iq.com", path_it->second)
                    .value_or(""),
                video_id, false);
            Value format_data = Value::object({});
            if (format_resp) {
                if (const Value* d = b2b_get(*format_resp, "data"))
                    if (d->is_object()) format_data = d->deep_copy();
            }
            Value video_format = Value::object({});
            if (const Value* videos =
                    b2b_path(format_data, {"program", "video"})) {
                if (videos->is_array()) {
                    for (const Value& v : videos->as_array()) {
                        const Value* bid_v = b2b_get(v, "bid");
                        auto b = bid_v ? str_or_none(*bid_v)
                                       : std::nullopt;
                        if (b && *b == bid && v.is_object()) {
                            video_format = v.deep_copy();
                            break;
                        }
                    }
                }
            }
            std::string dm3u8 =
                b2b_str_field(format_data, "dm3u8")
                    .value_or("https://cache-m.iq.com/dc/dt/");
            std::vector<Value> extracted;
            if (auto m3u8_url = b2b_str_field(video_format, "m3u8Url")) {
                if (!m3u8_url->empty()) {
                    M3u8Opts opts;
                    opts.ext = "mp4";
                    opts.m3u8_id = bid;
                    opts.fatal = false;
                    auto f = ctx.m3u8_formats(
                        urljoin(dm3u8, *m3u8_url).value_or(*m3u8_url),
                        video_id, opts);
                    for (auto& e : f) extracted.push_back(std::move(e));
                }
            }
            if (auto mpd_url = b2b_str_field(video_format, "mpdUrl")) {
                if (!mpd_url->empty()) {
                    ManifestOpts opts;
                    opts.mpd_id = bid;
                    opts.fatal = false;
                    auto f = ctx.mpd_formats(
                        urljoin(dm3u8, *mpd_url).value_or(*mpd_url),
                        video_id, opts);
                    for (auto& e : f) extracted.push_back(std::move(e));
                }
            }
            if (auto m3u8 = b2b_str_field(video_format, "m3u8")) {
                if (!m3u8->empty()) {
                    std::string ff =
                        b2b_str_field(video_format, "ff").value_or("ts");
                    if (ff == "ts") {
                        M3u8Opts opts;
                        opts.ext = "mp4";
                        opts.m3u8_id = bid;
                        opts.fatal = false;
                        auto [f, s] = parse_m3u8_formats_and_subtitles(
                            *m3u8, std::nullopt, opts, nullptr, ctx.warn);
                        for (auto& e : f)
                            extracted.push_back(std::move(e));
                    } else if (ff == "m4s") {
                        auto parsed = parse_json_ie(*m3u8, video_id,
                                                    nullptr, false);
                        std::vector<std::string> mpd_datas;
                        if (parsed) {
                            if (const Value* payload =
                                    b2b_get(*parsed, "payload")) {
                                if (payload->is_array()) {
                                    for (const Value& e :
                                         payload->as_array()) {
                                        if (auto d =
                                                b2b_str_field(e, "data"))
                                            mpd_datas.push_back(*d);
                                    }
                                }
                            }
                        }
                        if (!mpd_datas.empty()) {
                            // Python _parse_mpd_formats_and_subtitles
                            // (mpd_data, bid, dm3u8 base).
                            if (auto doc = parse_xml(mpd_datas[0])) {
                                ManifestDeps deps = ctx.manifest_deps();
                                auto [f, subs2] =
                                    parse_mpd_formats_and_subtitles(
                                        *doc, bid, dm3u8, std::nullopt,
                                        deps, ManifestOpts{});
                                (void)subs2;
                                for (auto& e : f)
                                    extracted.push_back(std::move(e));
                            }
                        }
                    } else {
                        b2b_warn(ctx, ff + " formats are currently not "
                                           "supported");
                    }
                }
            }
            if (extracted.empty()) {
                const Value* s = b2b_get(video_format, "s");
                if (s && s->truthy()) {
                    b2b_warn(ctx, bid_tag(bid) + " format is restricted");
                } else {
                    b2b_warn(ctx, "Unable to extract " + bid_tag(bid) +
                                      " format");
                }
            }
            auto resolution =
                parse_resolution(b2b_str_field(video_format, "scrsz")
                                     .value_or(""));
            for (Value& f : extracted) {
                f.set("quality",
                      Value(static_cast<double>(
                          qualities_quality(bid_keys(), bid))));
                f.set("format_note", Value(bid_tag(bid)));
                for (const auto& [k, v] : resolution)
                    f.set(k, Value(static_cast<double>(v)));
                formats.as_array().push_back(std::move(f));
            }
        }
        static const std::map<std::string, std::string> kLidTags = {
            {"1", "zh_CN"}, {"2", "zh_TW"}, {"3", "en"},
            {"4", "ko"},    {"5", "ja"},    {"18", "th"},
            {"21", "my"},   {"23", "vi"},   {"24", "id"},
            {"26", "es"},   {"27", "pt"},   {"28", "ar"}};
        Value subtitles = Value::object({});
        std::string dstl =
            b2b_str_field(initial_format_data, "dstl")
                .value_or("http://meta.video.iqiyi.com");
        if (const Value* stl =
                b2b_path(initial_format_data, {"program", "stl"})) {
            if (stl->is_array()) {
                for (const Value& sub : stl->as_array()) {
                    if (!sub.is_object()) continue;
                    std::optional<std::string> lang;
                    if (const Value* lid = b2b_get(sub, "lid")) {
                        auto lid_str = str_or_none(*lid);
                        if (lid_str) {
                            auto it = kLidTags.find(*lid_str);
                            if (it != kLidTags.end()) lang = it->second;
                        }
                    }
                    if (!lang) lang = b2b_str_field(sub, "_name");
                    if (!lang) continue;
                    Value list = Value::array({});
                    if (const Value* cur = b2b_get(subtitles, *lang))
                        list = cur->deep_copy();
                    for (const auto& [key, ext] :
                         {std::pair<const char*, const char*>{"srt",
                                                              "srt"},
                          {"webvtt", "vtt"}}) {
                        if (auto u = b2b_str_field(sub, key)) {
                            if (!u->empty())
                                list.as_array().push_back(
                                    Value::object({
                                        {"ext", Value(ext)},
                                        {"url", Value(urljoin(dstl, *u)
                                                          .value_or(*u))},
                                    }));
                        }
                    }
                    subtitles.set(*lang, list);
                }
            }
        }
        Value extra_metadata = video_info;
        const Value* album_id_v = b2b_get(video_info, "albumId");
        const Value* album_info = b2b_get(page_data, "albumInfo");
        if (album_id_v && album_id_v->truthy() && album_info &&
            album_info->truthy() && album_info->is_object())
            extra_metadata = album_info->deep_copy();
        Value out = Value::object({{"id", Value(video_id)}});
        Value title_v = b2b_require_value(video_info, "name", video_id);
        out.set("title", title_v);
        out.set("formats", formats);
        out.set("subtitles", subtitles);
        b2b_set_str(out, "description",
                    b2b_str_field(video_info, "mergeDesc"));
        if (const Value* len = b2b_get(video_info, "len")) {
            if (auto d = parse_duration(*len))
                out.set("duration", Value(*d));
        }
        if (const Value* rating = b2b_get(video_info, "rating")) {
            if (auto age = parse_age_limit(*rating))
                out.set("age_limit", Value(*age));
        }
        if (const Value* score =
                b2b_path(page_data, {"playScoreInfo", "score"})) {
            if (auto s = float_or_none(*score))
                out.set("average_rating", Value(*s));
        }
        if (auto iso = b2b_str_field(video_info, "isoUploadDate"))
            b2b_set_ll(out, "timestamp", parse_iso8601(*iso));
        // categories: videoTagMap ... ... name (nested flatten).
        {
            Value cats = Value::array({});
            std::function<void(const Value&)> walk =
                [&](const Value& v) {
                    if (v.is_object()) {
                        if (auto name = b2b_str_field(v, "name"))
                            cats.as_array().push_back(Value(*name));
                        for (const auto& [k, child] : v.as_object())
                            if (k != "name") walk(child);
                    } else if (v.is_array()) {
                        for (const Value& e : v.as_array()) walk(e);
                    }
                };
            if (const Value* tag_map =
                    b2b_get(extra_metadata, "videoTagMap"))
                walk(*tag_map);
            if (!cats.as_array().empty())
                out.set("categories", cats);
        }
        {
            Value cast = Value::array({});
            if (const Value* actors =
                    b2b_get(extra_metadata, "actorArr")) {
                if (actors->is_array()) {
                    for (const Value& a : actors->as_array())
                        if (auto name = b2b_str_field(a, "name"))
                            cast.as_array().push_back(Value(*name));
                }
            }
            if (!cast.as_array().empty()) out.set("cast", cast);
        }
        if (auto ep = b2b_int_field(video_info, "order")) {
            if (*ep) b2b_set_ll(out, "episode_number", ep);
        }
        b2b_set_str(out, "series",
                    b2b_str_field(video_info, "albumName"));
        return out;
    }
};

// ---- IqAlbumIE ----
class IqAlbumIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "IqAlbum"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?iq\.com/album/(?:[\w%-]*-)?(?P<id>\w+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string album_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, album_id);
        if (!webpage)
            throw ExtractorError("Unable to download webpage", false,
                                 "", album_id);
        Value next_data = search_nextjs_data(*webpage, album_id, true,
                                             std::nullopt, ctx.warn);
        const Value* album_data_v = b2b_path(
            next_data,
            {"props", "initialState", "album", "videoAlbumInfo"});
        if (!album_data_v || !album_data_v->is_object())
            throw ExtractorError("Unable to extract videoAlbumInfo",
                                 false, "", album_id);
        Value album_data = album_data_v->deep_copy();
        if (b2b_str_field(album_data, "videoType") ==
            std::optional<std::string>("singleVideo")) {
            return url_result("https://www.iq.com/play/" + album_id,
                              "Iq");
        }
        std::string album_id_num =
            str_or_none(b2b_require_value(album_data, "albumId",
                                         album_id))
                .value_or("");
        const Value* ranges = b2b_get(album_data, "totalPageRange");
        if (!ranges || !ranges->is_array())
            throw ExtractorError("Unable to extract totalPageRange",
                                 false, "", album_id);
        std::optional<std::string> mode_code, lang_code;
        if (const Value* v = b2b_path(
                next_data, {"props", "initialProps", "pageProps",
                            "modeCode"}))
            mode_code = str_or_none(*v);
        if (const Value* v = b2b_path(
                next_data, {"props", "initialProps", "pageProps",
                            "langCode"}))
            lang_code = str_or_none(*v);
        // _entries, eager (see header).
        Value entries = Value::array({});
        for (const Value& range : ranges->as_array()) {
            std::map<std::string, std::string> query = {
                {"platformId", "3"}};
            if (mode_code) query["modeCode"] = *mode_code;
            if (lang_code) query["langCode"] = *lang_code;
            auto to = b2b_get(range, "to");
            auto from = b2b_get(range, "from");
            if (to) query["endOrder"] = str_or_none(*to).value_or("");
            if (from)
                query["startOrder"] = str_or_none(*from).value_or("");
            auto page = ctx.json(
                "https://pcw-api.iq.com/api/episodeListSource/" +
                    album_id_num,
                album_id, true, std::nullopt, query);
            const Value* epg =
                page ? b2b_path(*page, {"data", "epg"}) : nullptr;
            if (!epg || !epg->is_array())
                throw ExtractorError("Unable to extract epg", false,
                                     "", album_id);
            for (const Value& video : epg->as_array()) {
                auto suffix = b2b_str_field(video, "playLocSuffix");
                auto qipu = b2b_str_field(video, "qipuIdStr");
                std::string play_id = suffix && !suffix->empty()
                                          ? *suffix
                                          : qipu.value_or("");
                entries.as_array().push_back(url_result(
                    "https://www.iq.com/play/" + play_id, "Iq", qipu,
                    b2b_str_field(video, "name")));
            }
        }
        return playlist_result(entries, album_id,
                               b2b_str_field(album_data, "name"),
                               b2b_str_field(album_data, "desc"));
    }
};

}  // namespace

// Registration order is _extractors.py order and load-bearing for
// IGN before IGNArticle/IGNVideo (see header). Do not sort.
void register_hotstar_ign_iqiyi_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<HotStarIE>());
    out.push_back(std::make_shared<HotStarPrefixIE>());
    out.push_back(std::make_shared<HotStarSeriesIE>());
    out.push_back(std::make_shared<IGNIE>());
    out.push_back(std::make_shared<IGNArticleIE>());
    out.push_back(std::make_shared<IGNVideoIE>());
    out.push_back(std::make_shared<IqAlbumIE>());
    out.push_back(std::make_shared<IqIE>());
    out.push_back(std::make_shared<IqiyiIE>());
}

}  // namespace ytdlp

// DRAFT batch2 (name-based) part C: iwara.py + lbry.py portion
// (3 + 3 registered classes; IwaraBaseIE / LBRYBaseIE are plain
// structs, not registered, following the batch1 base-struct
// precedent). Coordinator: paste the anonymous-namespace body into
// the batch2 group file inside `namespace ytdlp { namespace {...} }`
// and call register_iwara_lbry_extractors() from the group
// registration; declare it in the group header. Do not edit shared
// tree files from here. Canned fixtures only in tests; no real
// site was contacted while drafting.
//
// Classes (upstream file order): Iwara ('iwara'), IwaraUser
// ('iwara:user'), IwaraPlaylist ('iwara:playlist'); LBRY ('lbry'),
// LBRYChannel ('lbry:channel'), LBRYPlaylist ('lbry:playlist').
// ie_key() is the class name without 'IE', not IE_NAME. Entry
// ie_key values use ie_key form ('LBRY', as upstream hardcodes it).
//
// Registration order follows _extractors.py (Iwara, IwaraPlaylist,
// IwaraUser, LBRY, LBRYChannel, LBRYPlaylist), NOT upstream file
// order. It is NOT load-bearing within either file: the iwara
// patterns are path-disjoint (video(s)/ vs profile/ vs playlist/),
// and the lbry patterns are disjoint too (a bare '@channel' does
// not match LBRY, whose claim name cannot start with '@' and whose
// optional '@channel/' prefix requires a following claim; the
// '$/playlist'/'$/list' forms cannot match LBRY because '$' is
// excluded from its claim name, and '$/download|embed' is not a
// playlist form). The oracle proves dispatch is identical under
// file order and _extractors.py order on the overlap-shaped cases.
// Keep the _extractors.py order anyway so a future upstream pattern
// change fails loudly here rather than silently re-dispatching.
// No Iwara/LBRY extractor exists elsewhere in the tree (checked
// extractors_group*.cpp / batch1; the only 'iwara' hit is a
// category string in a group26 test fixture), so there is no
// cross-group ordering constraint.
//
// Secrets: upstream iwara.py hardcodes the X-Version SHA1 salt in
// _extract_formats. It is NOT transcribed; kIwaraPlaceholderSalt
// below is a placeholder, so the X-Version header computed here
// will not validate against the real service (deliberate, noted
// deviation; coordinator/owner to decide how the real value is
// supplied, if at all). No other hardcoded secret exists in
// iwara.py / lbry.py. Login credentials and tokens are never
// hardcoded: they come from ctx.params / the API at runtime.
//
// Deviations from Python (also noted inline):
//  - Iwara login: username/password come from ctx.params
//    'username'/'password' (upstream _get_login_info's primary
//    source; group21 precedent). The netrc fallback and the
//    on-disk token cache (self.cache.load/store) have no injected-
//    context counterpart and are not ported; user/media tokens are
//    cached on the extractor instance instead of the Python class
//    variables IwaraBaseIE._USERTOKEN/_MEDIATOKEN (so tokens are
//    not shared across extractor instances or playlist entries).
//    _perform_login is subsumed: _get_media_token logs in on
//    demand, exactly as upstream's call sites do. Non-string
//    username/password params are treated as absent (Python would
//    JSON-serialise them). raise_login_required keeps upstream's
//    message and expected=True; the login-hint suffix is dropped
//    and ignore_no_formats_error does NOT soften it
//    (metadata_available=False upstream). raise_no_formats
//    (LBRY live) keeps the ignore_no_formats_error /
//    wait_for_video warning-and-continue behaviour via ctx.params.
//  - LBRY auth: the 'auth_token' cookie for odysee.com
//    (_get_cookies) has no cookie-jar counterpart, so the
//    x-lbry-auth-token header is simply omitted (anonymous API
//    access; fee/auth-gated claims may fail upstream-side).
//  - impersonate=True (iwara _call_api / _extract_formats) and
//    expected_status=lambda x: True (iwara login / video) cannot
//    be expressed through the injected fetcher: a transport/HTTP
//    failure throws ExtractorError instead of returning the error
//    body for the message checks. Fixtures serve error JSON as a
//    successful body, which is the path upstream's checks handle.
//  - LBRY HEADRequest (streaming redirect probe) becomes a plain
//    request_webpage through the injected fetcher (GET-shaped;
//    group7/8/34 precedent); the final URL is used the same way.
//    urlhandle_detect_ext (header sniffing: Content-Disposition /
//    x-amz-* / Content-Type) has no counterpart because
//    FetchResult carries no headers; the 'original' format check
//    approximates it with determine_ext(final_url) != 'm3u8'.
//    That differs from upstream when the redirect target's
//    extension disagrees with its Content-Type (e.g. an .m3u8 URL
//    serving video/mp4 is added upstream, skipped here).
//  - Pagination is eager: OnDemandPagedList (iwara user/playlist
//    _PER_PAGE=32, lbry claim_search _PAGE_SIZE=50) is
//    materialised up front, so a failed later page aborts the
//    whole playlist instead of yielding earlier entries first.
//    The stop rule is upstream's: a page yielding fewer than the
//    page size of surviving entries ends pagination (an exact
//    multiple costs one extra empty-page fetch). Safety caps
//    upstream lacks: kIwlbMaxPages / kIwlbMaxEntries, truncating
//    with a ctx.warn warning (mxplayer batch1 precedent).
//  - LBRY (?x) verbose _VALID_URLs are flattened (PyRegex has no
//    (?x)); otherwise verbatim, including unanchored tails.
//  - Null-valued keys Python would emit are dropped, except where
//    traverse_obj already decides: iwara thumbnail is ALWAYS
//    present (the {str} transform stringifies a missing file.id
//    to 'None', upstream bug kept verbatim), iwara format quality
//    is always present (-1 when name is missing/unknown, via
//    qualities()), and lbry format ext is always present
//    (determine_ext(None) == 'unknown_video' wins the branch over
//    media_type, upstream bug kept verbatim). Always-present
//    upstream keys stay: iwara id/age_limit/formats, playlist
//    id/entries, lbry id/formats/is_live/http_headers. Playlist
//    title follows playlist_result (falsy title omitted);
//    description is kept when present-and-non-null, '' included.
//  - Python KeyError/IndexError/TypeError/AttributeError paths
//    become ExtractorError instead of crashing (noted inline):
//    non-object API responses, missing result/claim_id/
//    streaming_url/accessToken, fileUrl without expires=, invalid
//    lbry order/duration query values, non-array iwara files /
//    results shapes. Values Python copies or f-string-stringifies
//    stay that way for scalars (str_or_none is Python-shaped,
//    'True'/'False' included); a dict/list where Python would
//    repr it throws here instead.
//  - traverse_obj paths are replicated manually (iwlb_-prefixed
//    helpers) rather than via traversal.hpp, because the {str} /
//    {func} / branch / filter semantics on None and non-string
//    scalars need to be exact (see the thumbnail/quality/ext
//    notes above); the oracle pins each replicated rule.
//
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH2C_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch2_draft_c.cpp batch2_draft_c_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch2_c
#include "extractor_base.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"
#include <algorithm>
#include <ctime>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <utility>
#include <vector>
#include <openssl/sha.h>

namespace ytdlp {
namespace {

// Eager-pagination safety caps (see header). Page sizes are
// upstream's (_PER_PAGE / _PAGE_SIZE); the caps are not.
const size_t kIwlbMaxPages = 1000;
const size_t kIwlbMaxEntries = 10000;

// Placeholder for the hardcoded X-Version SHA1 salt in upstream
// iwara.py _extract_formats. NOT the upstream value (see header);
// the header computed from it will not validate for real.
const char* kIwaraPlaceholderSalt = "placeholder-iwara-x-version-salt";

// ---- small Value helpers (iwlb_-prefixed) ----

const Value* iwlb_get(const Value& v, const std::string& key) {
    return v.is_object() ? v.find(key) : nullptr;
}
// traverse_obj (parent, key): missing / non-object parent -> null.
Value iwlb_field(const Value& v, const std::string& key) {
    const Value* p = iwlb_get(v, key);
    return p ? p->deep_copy() : Value();
}
// traverse_obj (parent, (k1, k2)).
Value iwlb_field2(const Value& v, const std::string& k1,
                  const std::string& k2) {
    const Value* p = iwlb_get(v, k1);
    return p ? iwlb_field(*p, k2) : Value();
}
// traverse_obj (parent, key, {str}): type filter, strings only
// ('' kept; missing / non-string -> nullopt).
std::optional<std::string> iwlb_str_field(const Value& v,
                                          const std::string& key) {
    const Value* p = iwlb_get(v, key);
    if (p && p->is_string()) return p->as_string();
    return std::nullopt;
}
std::optional<std::string> iwlb_str_field2(const Value& v,
                                           const std::string& k1,
                                           const std::string& k2) {
    const Value* p = iwlb_get(v, k1);
    return p ? iwlb_str_field(*p, k2) : std::nullopt;
}
// Set key unless the value is null (null-drop convention).
void iwlb_set_non_null(Value& out, const std::string& key, Value v) {
    if (!v.is_null()) out.set(key, std::move(v));
}
void iwlb_set_str(Value& out, const std::string& key,
                  const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void iwlb_set_ll(Value& out, const std::string& key,
                 const std::optional<long long>& v) {
    if (v) out.set(key, Value(*v));
}
// Python f-string / str() of a scalar; nullopt for null and for
// dict/list (Python would repr those; see header deviation).
std::optional<std::string> iwlb_py_str(const Value& v) {
    return str_or_none(v);
}
// Python str() in an f-string slot where None renders as 'None'.
std::string iwlb_py_str_or_none_literal(const Value& v) {
    if (v.is_null()) return "None";
    auto s = str_or_none(v);
    return s ? *s : v.dump();
}
// traverse_obj ellipsis over an array (elements) or object
// (values); anything else branches to nothing.
std::vector<Value> iwlb_ellipsis(const Value* v) {
    std::vector<Value> out;
    if (!v) return out;
    if (v->is_array()) {
        for (const auto& e : v->as_array()) out.push_back(e.deep_copy());
    } else if (v->is_object()) {
        for (const auto& kv : v->as_object())
            out.push_back(kv.second.deep_copy());
    }
    return out;
}
// get_param(name) as a non-empty string (login params; see header).
std::optional<std::string> iwlb_param_str(ExtractContext& ctx,
                                          const std::string& name) {
    const Value* v = ctx.params.find(name);
    if (v && v->is_string() && !v->as_string().empty())
        return v->as_string();
    return std::nullopt;
}
bool iwlb_param_truthy(ExtractContext& ctx, const std::string& name) {
    const Value* v = ctx.params.find(name);
    return v && v->truthy();
}
// Python raise_login_required(msg, method='password'):
// ExtractorError(expected=True), login hint dropped, and
// ignore_no_formats_error does not soften it (see header).
[[noreturn]] void iwlb_raise_login_required(const std::string& msg) {
    throw ExtractorError(msg, /*expected=*/true);
}
// Python raise_no_formats(msg, expected=True, video_id): downgraded
// to a warning when ignore_no_formats_error / wait_for_video is set.
void iwlb_raise_no_formats(ExtractContext& ctx, const std::string& msg,
                           const std::optional<std::string>& video_id) {
    if (iwlb_param_truthy(ctx, "ignore_no_formats_error") ||
        iwlb_param_truthy(ctx, "wait_for_video")) {
        if (ctx.warn) ctx.warn(msg);
        return;
    }
    throw ExtractorError(msg, /*expected=*/true, "", video_id);
}
// playlist_result title slot: Python keeps a truthy title only.
// Scalars are stringified; containers are dropped (see header).
std::optional<std::string> iwlb_playlist_title(const Value& v) {
    if (!v.truthy()) return std::nullopt;
    return iwlb_py_str(v);
}
// playlist_result description slot: kept when present and
// non-null ('' included); scalars stringified.
std::optional<std::string> iwlb_playlist_description(const Value& v) {
    if (v.is_null()) return std::nullopt;
    return iwlb_py_str(v);
}
std::string iwlb_replace_all(std::string s, const std::string& from,
                             const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
std::string iwlb_sha1_hex(const std::string& s) {
    unsigned char digest[SHA_DIGEST_LENGTH];
    SHA1(reinterpret_cast<const unsigned char*>(s.data()), s.size(),
         digest);
    static const char* hex = "0123456789abcdef";
    std::string out;
    out.reserve(SHA_DIGEST_LENGTH * 2);
    for (unsigned char b : digest) {
        out += hex[b >> 4];
        out += hex[b & 15];
    }
    return out;
}
// First value of a query key (parse_qs(...).get(key, [None])[0]).
std::optional<std::string> iwlb_qs_first(const QueryParams& qs,
                                         const std::string& key) {
    const std::vector<std::string>* v = qs.get(key);
    if (v && !v->empty()) return (*v)[0];
    return std::nullopt;
}
// Eager-pagination cap warning (shared wording).
void iwlb_warn_truncated(ExtractContext& ctx, const char* what) {
    if (ctx.warn)
        ctx.warn(std::string("Truncating ") + what +
                 " entries at the eager-pagination safety cap");
}

// ================= iwara.py =================

// IwaraBaseIE as a plain struct (not registered). Tokens are
// instance-cached instead of Python's class variables + disk
// cache (see header).
struct IwaraBase {
    mutable std::optional<std::string> user_token_;
    mutable std::optional<std::string> media_token_;

    // Python: _call_api. impersonate / expected_status cannot be
    // expressed through the fetcher (see header).
    Value call_api(ExtractContext& ctx, const std::string& path,
                   const std::optional<std::string>& video_id,
                   const std::map<std::string, std::string>& query = {},
                   const std::map<std::string, std::string>& headers = {},
                   const std::optional<std::string>& data = std::nullopt)
        const {
        auto res = download_json(ctx.fetch, "https://api.iwara.tv/" + path,
                                 video_id, std::nullopt, /*fatal=*/true,
                                 data, headers, query, nullptr, ctx.warn);
        if (!res)
            throw ExtractorError("Unable to download JSON", false, "",
                                 video_id);
        return *res;
    }

    // Python: _is_token_expired. A malformed token / missing or
    // non-numeric exp counts as expired (try_call upstream; the
    // non-numeric-exp TypeError upstream becomes 'expired' here).
    bool is_token_expired(ExtractContext& ctx, const std::string& token,
                          const char* token_type) const {
        long long exp = 0;
        try {
            Value payload = jwt_decode_hs256(token);
            const Value* e = iwlb_get(payload, "exp");
            if (e && e->is_number())
                exp = static_cast<long long>(e->as_number());
        } catch (const std::exception&) {
            exp = 0;
        }
        if (exp <= static_cast<long long>(std::time(nullptr)) - 120) {
            if (ctx.screen)
                ctx.screen(std::string(token_type) +
                           " token has expired");
            return true;
        }
        return false;
    }

    // Python: _get_user_token (params credentials only; no netrc,
    // no disk cache -- see header).
    void get_user_token(ExtractContext& ctx) const {
        auto username = iwlb_param_str(ctx, "username");
        auto password = iwlb_param_str(ctx, "password");
        if (!username || !password) return;
        if (user_token_ &&
            !is_token_expired(ctx, *user_token_, "User"))
            return;
        Value body = Value::object({{"email", Value(*username)},
                                    {"password", Value(*password)}});
        Value response = call_api(
            ctx, "user/login", std::nullopt, {},
            {{"Content-Type", "application/json"}}, body.dump());
        // traverse_obj(response, ('token', {str}))
        auto token = iwlb_str_field(response, "token");
        if (!token || token->empty()) {
            // traverse_obj(response, ('message', {str})); upstream
            // `'invalidLogin' in error` TypeErrors when message is
            // missing/non-string, so 'nothing' is only reachable
            // for message == '' (kept; the crash becomes
            // ExtractorError here).
            auto error = iwlb_str_field(response, "message");
            if (!error)
                throw ExtractorError("Iwara API said: nothing");
            if (error->find("invalidLogin") != std::string::npos)
                throw ExtractorError("Invalid login credentials",
                                     /*expected=*/true);
            throw ExtractorError("Iwara API said: " +
                                 (error->empty() ? std::string("nothing")
                                                 : *error));
        }
        user_token_ = *token;
    }

    // Python: _get_media_token. Returns the Authorization header
    // map, or an empty map when no credentials were passed
    // (upstream returns None, i.e. no headers).
    std::map<std::string, std::string> get_media_token(
        ExtractContext& ctx) const {
        get_user_token(ctx);
        if (!user_token_) return {};
        if (!media_token_ ||
            is_token_expired(ctx, *media_token_, "Media")) {
            Value response = call_api(
                ctx, "user/token", std::nullopt, {},
                {{"Authorization", "Bearer " + *user_token_},
                 {"Content-Type", "application/json"}},
                std::string(""));  // data=b'' upstream
            // response['accessToken']: KeyError upstream.
            const Value* at = iwlb_get(response, "accessToken");
            auto token = at ? iwlb_py_str(*at) : std::nullopt;
            if (!token)
                throw ExtractorError("Unable to extract accessToken");
            media_token_ = *token;
        }
        return {{"Authorization", "Bearer " + *media_token_}};
    }

    // One page of iwara video url_results: traverse_obj(videos,
    // ('results', ..., 'id')) mapped to https://iwara.tv/video/{x}.
    // Elements without a non-null id are dropped by traverse, so
    // the surviving count drives the pagination stop rule.
    static std::vector<Value> entries_from_page(const Value& videos) {
        std::vector<Value> out;
        for (const auto& item :
             iwlb_ellipsis(iwlb_get(videos, "results"))) {
            Value id = iwlb_field(item, "id");
            if (id.is_null()) continue;
            auto id_str = iwlb_py_str(id);
            if (!id_str)
                throw ExtractorError("Unable to extract video id");
            out.push_back(
                url_result("https://iwara.tv/video/" + *id_str));
        }
        return out;
    }
};

// ---- IwaraIE (IE_NAME 'iwara') ----
class IwaraIE : public InfoExtractor, public IwaraBase {
public:
    std::string ie_key() const override { return "Iwara"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.|ecchi\.)?iwara\.tv/videos?/(?P<id>[a-zA-Z0-9]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        // username, _ = _get_login_info() (params only, see header).
        auto username = iwlb_param_str(ctx, "username");
        Value video_data = call_api(ctx, "video/" + video_id, video_id, {},
                                    get_media_token(ctx));
        if (!video_data.is_object())
            throw ExtractorError("Unable to extract video data", false,
                                 "", video_id);
        // errmsg = video_data.get('message')
        Value errmsg = iwlb_field(video_data, "message");
        if (errmsg.is_string() &&
            errmsg.as_string() == "errors.privateVideo") {
            iwlb_raise_login_required(
                "Private video. Login if you have permissions to watch");
        } else if (errmsg.is_string() &&
                   errmsg.as_string() == "errors.notFound" && !username) {
            iwlb_raise_login_required("Video may need login to view");
        } else if (errmsg.truthy()) {
            auto msg = iwlb_py_str(errmsg);
            if (!msg)
                throw ExtractorError("Unable to extract message", false,
                                     "", video_id);
            throw ExtractorError("Iwara says: " + *msg);
        }

        const Value* file_url = iwlb_get(video_data, "fileUrl");
        if (!file_url || !file_url->truthy()) {
            const Value* embed = iwlb_get(video_data, "embedUrl");
            if (embed && embed->truthy()) {
                auto embed_url = iwlb_py_str(*embed);
                if (!embed_url)
                    throw ExtractorError("Unable to extract embedUrl",
                                         false, "", video_id);
                return url_result(*embed_url);
            }
            throw ExtractorError("This video is unplayable",
                                 /*expected=*/true, "", video_id);
        }
        auto file_url_str = iwlb_py_str(*file_url);
        if (!file_url_str)
            throw ExtractorError("Unable to extract fileUrl", false, "",
                                 video_id);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        const Value* rating = iwlb_get(video_data, "rating");
        out.set("age_limit",
                Value(rating && rating->is_string() &&
                              rating->as_string() == "ecchi"
                          ? 18
                          : 0));
        // traverse_obj(video_data, {...}): plain paths verbatim,
        // null results dropped.
        iwlb_set_non_null(out, "title", iwlb_field(video_data, "title"));
        iwlb_set_non_null(out, "description",
                          iwlb_field(video_data, "body"));
        iwlb_set_non_null(out, "uploader",
                          iwlb_field2(video_data, "user", "name"));
        iwlb_set_non_null(out, "uploader_id",
                          iwlb_field2(video_data, "user", "username"));
        // ('tags', ..., 'id'): branched; empty result dropped.
        {
            Value::Array tags;
            for (const auto& tag :
                 iwlb_ellipsis(iwlb_get(video_data, "tags"))) {
                Value id = iwlb_field(tag, "id");
                if (!id.is_null()) tags.push_back(id);
            }
            if (!tags.empty()) out.set("tags", Value(tags));
        }
        iwlb_set_non_null(out, "like_count",
                          iwlb_field(video_data, "numLikes"));
        iwlb_set_non_null(out, "view_count",
                          iwlb_field(video_data, "numViews"));
        iwlb_set_non_null(out, "comment_count",
                          iwlb_field(video_data, "numComments"));
        // ('createdAt', {unified_timestamp}): non-string -> None.
        for (const auto& [key, src] :
             {std::pair<const char*, const char*>{"timestamp",
                                                  "createdAt"},
              {"modified_timestamp", "updatedAt"}}) {
            auto raw = iwlb_str_field(video_data, src);
            if (raw) iwlb_set_ll(out, key, unified_timestamp(*raw));
        }
        // ('file', 'id', {str}, {lambda x: .../thumbnail/{x}/...}):
        // {str} is the str() transform, so a missing file.id
        // stringifies to 'None' and the thumbnail is always
        // present (upstream bug, kept verbatim; see header).
        {
            Value file_id = iwlb_field2(video_data, "file", "id");
            std::string id_str = iwlb_py_str_or_none_literal(file_id);
            out.set("thumbnail",
                    Value("https://files.iwara.tv/image/thumbnail/" +
                          id_str + "/thumbnail-00.jpg"));
        }
        out.set("formats", extract_formats(ctx, video_id, *file_url_str));
        return out;
    }

private:
    // Python: _extract_formats. The X-Version salt is a
    // placeholder (see header), so the header will not validate
    // against the real service.
    Value extract_formats(ExtractContext& ctx,
                          const std::string& video_id,
                          const std::string& fileurl) const {
        // urllib.parse.urlparse(fileurl): path / query split.
        std::string no_frag = fileurl.substr(0, fileurl.find('#'));
        std::string path = no_frag.substr(0, no_frag.find('?'));
        size_t scheme = path.find("://");
        if (scheme != std::string::npos) {
            size_t slash = path.find('/', scheme + 3);
            path = slash == std::string::npos ? "" : path.substr(slash);
        }
        // paths = up.path.rstrip('/').split('/'); paths[-1]
        while (!path.empty() && path.back() == '/') path.pop_back();
        size_t slash = path.rfind('/');
        std::string last =
            slash == std::string::npos ? path : path.substr(slash + 1);
        // q['expires'][0]: KeyError upstream when absent.
        auto expires = iwlb_qs_first(parse_qs(fileurl), "expires");
        if (!expires)
            throw ExtractorError("Unable to extract expires", false, "",
                                 video_id);
        std::string x_version = iwlb_sha1_hex(
            last + "_" + *expires + "_" + kIwaraPlaceholderSalt);

        auto files = download_json(
            ctx.fetch, fileurl, video_id, std::nullopt, /*fatal=*/true,
            std::nullopt, {{"X-Version", x_version}}, {}, nullptr,
            ctx.warn);
        if (!files || !files->is_array())
            throw ExtractorError("Unable to extract formats", false, "",
                                 video_id);
        Value::Array formats;
        for (const auto& fmt : files->as_array()) {
            // traverse_obj(fmt, {...}, get_all=False), null-dropped.
            Value out = Value::object({});
            iwlb_set_non_null(out, "format_id", iwlb_field(fmt, "name"));
            // ('src', ('view', 'download'), {_proto_relative_url}):
            // first branch whose transform succeeds (non-string /
            // missing values fail the transform and are filtered).
            {
                const Value* src = iwlb_get(fmt, "src");
                if (src) {
                    for (const char* branch : {"view", "download"}) {
                        const Value* v = iwlb_get(*src, branch);
                        if (v && v->is_string()) {
                            out.set("url",
                                    Value(proto_relative_url(
                                        v->as_string())));
                            break;
                        }
                    }
                }
            }
            // ('type', {mimetype2ext})
            iwlb_set_str(out, "ext",
                         mimetype2ext(iwlb_str_field(fmt, "type")));
            // ('name', {qualities(['preview','360','540','Source'])}):
            // always present (-1 for missing/unknown) unless name
            // is unhashable (dict/list), where try_call drops it.
            {
                Value name = iwlb_field(fmt, "name");
                if (!name.is_array() && !name.is_object()) {
                    int q = name.is_string()
                                ? qualities_quality(
                                      {"preview", "360", "540", "Source"},
                                      name.as_string())
                                : -1;
                    out.set("quality", Value(q));
                }
                // ('name', {int_or_none})
                iwlb_set_ll(out, "height", int_or_none(name));
            }
            formats.push_back(out);
        }
        return Value(formats);
    }
};

// ---- IwaraUserIE (IE_NAME 'iwara:user') ----
class IwaraUserIE : public InfoExtractor, public IwaraBase {
public:
    std::string ie_key() const override { return "IwaraUser"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?iwara\.tv/profile/(?P<id>[^/?#&]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        // Note: no media-token headers on the profile call upstream.
        Value user_info =
            call_api(ctx, "profile/" + playlist_id, playlist_id);
        Value user_id = iwlb_field2(user_info, "user", "id");
        // query user=user_id; urlencode renders None as 'None'.
        std::string user_query = iwlb_py_str_or_none_literal(user_id);

        // OnDemandPagedList(_entries, _PER_PAGE=32), eager here.
        Value::Array entries;
        for (size_t page = 0;; ++page) {
            if (page >= kIwlbMaxPages ||
                entries.size() >= kIwlbMaxEntries) {
                iwlb_warn_truncated(ctx, "iwara:user");
                break;
            }
            Value videos = call_api(
                ctx, "videos", playlist_id,
                {{"page", std::to_string(page)},
                 {"sort", "date"},
                 {"user", user_query},
                 {"limit", "32"}},
                get_media_token(ctx));
            auto page_entries = entries_from_page(videos);
            for (auto& e : page_entries) entries.push_back(e);
            if (page_entries.size() < 32) break;
        }
        return playlist_result(
            Value(entries), playlist_id,
            iwlb_playlist_title(iwlb_field2(user_info, "user", "name")));
    }
};

// ---- IwaraPlaylistIE (IE_NAME 'iwara:playlist') ----
class IwaraPlaylistIE : public InfoExtractor, public IwaraBase {
public:
    std::string ie_key() const override { return "IwaraPlaylist"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?iwara\.tv/playlist/(?P<id>[0-9a-f-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        Value page_0 = call_api(ctx, "playlist/" + playlist_id,
                                playlist_id,
                                {{"page", "0"}, {"limit", "32"}},
                                get_media_token(ctx));
        // OnDemandPagedList(_entries, _PER_PAGE=32), eager here.
        // Page 0 reuses the playlist response; later pages query
        // 'videos' with only page/limit -- no playlist filter
        // upstream (kept verbatim, likely an upstream bug).
        Value::Array entries;
        for (size_t page = 0;; ++page) {
            if (page >= kIwlbMaxPages ||
                entries.size() >= kIwlbMaxEntries) {
                iwlb_warn_truncated(ctx, "iwara:playlist");
                break;
            }
            Value videos =
                page == 0
                    ? page_0
                    : call_api(ctx, "videos", playlist_id,
                               {{"page", std::to_string(page)},
                                {"limit", "32"}},
                               get_media_token(ctx));
            auto page_entries = entries_from_page(videos);
            for (auto& e : page_entries) entries.push_back(e);
            if (page_entries.size() < 32) break;
        }
        // traverse_obj(page_0, ('title', 'name')) is a path
        // (title.name), not a branch: a plain string title yields
        // no playlist title upstream (kept verbatim).
        return playlist_result(
            Value(entries), playlist_id,
            iwlb_playlist_title(iwlb_field2(page_0, "title", "name")));
    }
};

// ================= lbry.py =================

// LBRYBaseIE as a plain struct (not registered). ie_name is
// passed in because upstream's error message uses self.IE_NAME,
// which differs per subclass.
struct LBRYBase {
    // Python: _call_api_proxy. The auth_token cookie header is
    // omitted (no cookie jar; see header).
    Value call_api_proxy(ExtractContext& ctx, const std::string& ie_name,
                         const std::string& method,
                         const std::optional<std::string>& display_id,
                         const Value& params,
                         const std::string& /*resource*/) const {
        Value body = Value::object({{"method", Value(method)},
                                    {"params", params.deep_copy()}});
        auto response = download_json(
            ctx.fetch, "https://api.lbry.tv/api/v1/proxy", display_id,
            std::nullopt, /*fatal=*/true, body.dump(),
            {{"Content-Type", "application/json-rpc"}}, {}, nullptr,
            ctx.warn);
        if (!response || !response->is_object())
            throw ExtractorError("Unable to extract API response",
                                 false, "", display_id);
        const Value* err = iwlb_get(*response, "error");
        if (err && err->truthy()) {
            if (!err->is_object())
                throw ExtractorError("Unable to extract API error",
                                     false, "", display_id);
            // f'{IE_NAME} said: {err.get("code")} - {err.get("message")}'
            throw ExtractorError(
                ie_name + " said: " +
                    iwlb_py_str_or_none_literal(iwlb_field(*err, "code")) +
                    " - " +
                    iwlb_py_str_or_none_literal(
                        iwlb_field(*err, "message")),
                /*expected=*/true, "", display_id);
        }
        // response['result']: KeyError upstream.
        const Value* result = iwlb_get(*response, "result");
        if (!result)
            throw ExtractorError("Unable to extract result", false, "",
                                 display_id);
        return result->deep_copy();
    }

    // Python: _resolve_url -> _call_api_proxy('resolve', ...)[url]
    Value resolve_url(ExtractContext& ctx, const std::string& ie_name,
                      const std::string& url,
                      const std::optional<std::string>& display_id,
                      const std::string& resource) const {
        Value result = call_api_proxy(
            ctx, ie_name, "resolve", display_id,
            Value::object({{"urls", Value(url)}}), resource);
        const Value* claim = iwlb_get(result, url);
        if (!claim)
            throw ExtractorError("Unable to extract claim", false, "",
                                 display_id);
        return claim->deep_copy();
    }

    // Python: _permanent_url. urljoin may return None upstream;
    // nullopt here (the key is then dropped, see header).
    static std::optional<std::string> permanent_url(
        const std::string& url, const std::string& claim_name,
        const std::string& claim_id) {
        return urljoin(iwlb_replace_all(url, "lbry://",
                                        "https://lbry.tv/"),
                       "/" + claim_name + ":" + claim_id);
    }

    // Python: _parse_stream (traverse_obj dict replicated; {str}
    // is a type filter, int_or_none/url_or_none transforms, tags
    // ellipsis+filter, duration via value[stream_type] where a
    // missing stream_type is the None key, i.e. value.duration).
    static Value parse_stream(const Value& stream,
                              const std::string& url) {
        auto stream_type = iwlb_str_field2(stream, "value", "stream_type");
        Value info = Value::object({});
        iwlb_set_str(info, "title",
                     iwlb_str_field2(stream, "value", "title"));
        {
            const Value* thumb = iwlb_get(stream, "value");
            auto thumb_url =
                thumb ? iwlb_str_field2(*thumb, "thumbnail", "url")
                      : std::nullopt;
            // ('value','thumbnail','url',{url_or_none}): a
            // non-string url also yields None upstream.
            if (thumb_url) iwlb_set_str(info, "thumbnail",
                                        url_or_none(*thumb_url));
        }
        iwlb_set_str(info, "description",
                     iwlb_str_field2(stream, "value", "description"));
        iwlb_set_str(info, "license",
                     iwlb_str_field2(stream, "value", "license"));
        iwlb_set_ll(info, "timestamp",
                    int_or_none(iwlb_field(stream, "timestamp")));
        iwlb_set_ll(info, "release_timestamp",
                    int_or_none(iwlb_field2(stream, "value",
                                            "release_time")));
        // ('value','tags',...,filter): truthy elements verbatim;
        // an empty result is dropped by traverse.
        {
            const Value* value = iwlb_get(stream, "value");
            Value::Array tags;
            for (const auto& tag :
                 iwlb_ellipsis(value ? iwlb_get(*value, "tags")
                                     : nullptr)) {
                if (tag.truthy()) tags.push_back(tag);
            }
            if (!tags.empty()) info.set("tags", Value(tags));
        }
        {
            const Value* value = iwlb_get(stream, "value");
            Value duration;
            if (value) {
                if (stream_type) {
                    duration = iwlb_field2(*value, *stream_type,
                                           "duration");
                } else {
                    // ('value', None, 'duration'): None returns the
                    // current object, so this is value.duration.
                    duration = iwlb_field(*value, "duration");
                }
            }
            iwlb_set_ll(info, "duration", int_or_none(duration));
        }
        {
            const Value* sc = iwlb_get(stream, "signing_channel");
            if (sc)
                iwlb_set_str(info, "channel",
                             iwlb_str_field2(*sc, "value", "title"));
        }
        auto channel_id =
            iwlb_str_field2(stream, "signing_channel", "claim_id");
        auto uploader_id =
            iwlb_str_field2(stream, "signing_channel", "name");
        iwlb_set_str(info, "channel_id", channel_id);
        iwlb_set_str(info, "uploader_id", uploader_id);
        if (uploader_id && channel_id) {
            // Upstream assigns even a None urljoin result; the
            // null is dropped here (see header).
            iwlb_set_str(info, "channel_url",
                         permanent_url(url, *uploader_id, *channel_id));
        }
        return info;
    }

    // Python: _playlist_entries (+ _fetch_page, eager here).
    // claim_param is merged last, as upstream's **claim_param.
    Value playlist_entries(ExtractContext& ctx,
                           const std::string& ie_name,
                           const std::string& url,
                           const std::string& display_id,
                           const Value& claim_param,
                           const Value& metadata) const {
        QueryParams qs = parse_qs(url);
        Value params = Value::object({});
        params.set("fee_amount",
                   Value(iwlb_qs_first(qs, "fee_amount")
                             .value_or(">=0")));
        {
            // order_by mapping; an unknown order is a KeyError
            // upstream.
            std::string order = iwlb_qs_first(qs, "order").value_or("new");
            Value::Array order_by;
            if (order == "new") {
                order_by.push_back(Value("release_time"));
            } else if (order == "top") {
                order_by.push_back(Value("effective_amount"));
            } else if (order == "trending") {
                order_by.push_back(Value("trending_group"));
                order_by.push_back(Value("trending_mixed"));
            } else {
                throw ExtractorError("Unable to extract order", false,
                                     "", display_id);
            }
            params.set("order_by", Value(order_by));
        }
        params.set("claim_type", Value("stream"));
        {
            auto content = iwlb_qs_first(qs, "content");
            Value::Array stream_types;
            if (content && (*content == "audio" || *content == "video")) {
                stream_types.push_back(Value(*content));
            } else {
                // _SUPPORTED_STREAM_TYPES
                stream_types.push_back(Value("video"));
                stream_types.push_back(Value("audio"));
            }
            params.set("stream_types", Value(stream_types));
        }
        if (claim_param.is_object()) {
            for (const auto& kv : claim_param.as_object())
                params.set(kv.first, kv.second.deep_copy());
        }
        if (auto duration = iwlb_qs_first(qs, "duration")) {
            if (*duration == "long") {
                params.set("duration", Value(">=1200"));
            } else if (*duration == "short") {
                params.set("duration", Value("<=240"));
            } else {
                throw ExtractorError("Unable to extract duration",
                                     false, "", display_id);
            }
        }
        {
            std::string language =
                iwlb_qs_first(qs, "language").value_or("all");
            if (language != "all") {
                Value::Array languages;
                languages.push_back(Value(language));
                if (language == "en") languages.push_back(Value("none"));
                params.set("any_languages", Value(languages));
            }
        }

        // OnDemandPagedList(_fetch_page, _PAGE_SIZE=50), eager
        // here; _fetch_page increments to 1-based page numbers.
        Value::Array entries;
        for (size_t page = 0;; ++page) {
            if (page >= kIwlbMaxPages ||
                entries.size() >= kIwlbMaxEntries) {
                iwlb_warn_truncated(ctx, ie_name.c_str());
                break;
            }
            Value page_params = params.deep_copy();
            page_params.set("no_totals", Value(true));
            page_params.set("page", Value(static_cast<long long>(page + 1)));
            page_params.set("page_size", Value(50));
            Value result = call_api_proxy(ctx, ie_name, "claim_search",
                                          display_id, page_params,
                                          "page " +
                                              std::to_string(page + 1));
            size_t surviving = 0;
            // traverse_obj(result, ('items', lambda _, v:
            // v['name'] and v['claim_id'])): items failing the
            // filter (incl. missing keys, via try_call) drop out.
            for (const auto& item :
                 iwlb_ellipsis(iwlb_get(result, "items"))) {
                Value name = iwlb_field(item, "name");
                Value claim_id = iwlb_field(item, "claim_id");
                if (!name.truthy() || !claim_id.truthy()) continue;
                auto name_str = iwlb_py_str(name);
                auto claim_str = iwlb_py_str(claim_id);
                if (!name_str || !claim_str) continue;
                Value entry = parse_stream(item, url);
                entry.set("_type", Value("url"));
                entry.set("id", claim_id);
                iwlb_set_str(entry, "url",
                             permanent_url(url, *name_str, *claim_str));
                entry.set("ie_key", Value("LBRY"));
                entries.push_back(entry);
                ++surviving;
            }
            if (surviving < 50) break;
        }
        // traverse_obj(metadata, ('value', {'title': 'title',
        // 'description': 'description'})): verbatim values.
        return playlist_result(
            Value(entries), display_id,
            iwlb_playlist_title(iwlb_field2(metadata, "value", "title")),
            iwlb_playlist_description(
                iwlb_field2(metadata, "value", "description")));
    }
};

// Flattened (?x) base shared by the three lbry patterns (see
// header): (?:https?://(?:www\.)?(?:lbry\.tv|odysee\.com)/|lbry://)
const char* kLbryBaseUrlRegex =
    R"RE((?:https?://(?:www\.)?(?:lbry\.tv|odysee\.com)/|lbry://))RE";

// ---- LBRYIE (IE_NAME 'lbry', IE_DESC 'odysee.com') ----
class LBRYIE : public InfoExtractor, public LBRYBase {
public:
    std::string ie_key() const override { return "LBRY"; }
    std::string valid_url() const override {
        // _OPT_CLAIM_ID = [^$@:/?#&]+(?:[:#][0-9a-f]{1,40})?
        return std::string(kLbryBaseUrlRegex) +
               R"RE((?:\$/(?:download|embed)/)?(?P<id>[^$@:/?#]+/[0-9a-f]{1,40}|(?:@[^$@:/?#&]+(?:[:#][0-9a-f]{1,40})?/)?[^$@:/?#&]+(?:[:#][0-9a-f]{1,40})?))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string display_id = match_id(url).value_or("");
        if (!display_id.empty() && display_id[0] == '@') {
            display_id = iwlb_replace_all(display_id, ":", "#");
        } else {
            display_id = iwlb_replace_all(display_id, "/", ":");
        }
        display_id = url_unquote(display_id);
        std::string uri = "lbry://" + display_id;
        Value result =
            resolve_url(ctx, "lbry", uri, display_id, "stream");
        std::map<std::string, std::string> headers = {
            {"Referer", "https://odysee.com/"}};

        Value::Array formats;
        auto stream_type = iwlb_str_field2(result, "value", "stream_type");
        Value claim_id;
        bool is_live = false;
        std::optional<std::string> final_url;

        if (stream_type &&
            (*stream_type == "video" || *stream_type == "audio")) {
            // _SUPPORTED_STREAM_TYPES; result['claim_id'] KeyErrors
            // upstream when absent.
            const Value* cid = iwlb_get(result, "claim_id");
            if (!cid)
                throw ExtractorError("Unable to extract claim_id",
                                     false, "", display_id);
            claim_id = cid->deep_copy();
            is_live = false;
            Value get_params = Value::object({{"uri", Value(uri)}});
            // traverse_obj(parse_qs(url), {'signature':
            // ('signature', 0), 'signature_ts': ('signature_ts', 0)})
            QueryParams qs = parse_qs(url);
            for (const char* key : {"signature", "signature_ts"}) {
                if (auto v = iwlb_qs_first(qs, key))
                    get_params.set(key, Value(*v));
            }
            Value get_result = call_api_proxy(
                ctx, "lbry", "get",
                iwlb_py_str(claim_id).value_or(display_id), get_params,
                "streaming url");
            const Value* streaming = iwlb_get(get_result, "streaming_url");
            auto streaming_url =
                streaming ? iwlb_py_str(*streaming) : std::nullopt;
            if (!streaming_url)
                throw ExtractorError("Unable to extract streaming_url",
                                     false, "", display_id);

            // re.sub(r'/api/v\d+/', '/api/v3/', streaming_url)
            std::string direct_url = *streaming_url;
            for (size_t pos = 0;;) {
                size_t api = direct_url.find("/api/v", pos);
                if (api == std::string::npos) break;
                size_t digit = api + 6;
                size_t end = digit;
                while (end < direct_url.size() &&
                       direct_url[end] >= '0' && direct_url[end] <= '9')
                    ++end;
                if (end > digit && end < direct_url.size() &&
                    direct_url[end] == '/') {
                    direct_url.replace(api, end - api + 1, "/api/v3/");
                    pos = api + 8;
                } else {
                    pos = api + 6;
                }
            }
            // Checking for original quality (fatal=False). The
            // urlhandle_detect_ext header sniff is approximated by
            // the final URL's extension (see header).
            auto urlh = request_webpage(ctx.fetch, direct_url, display_id,
                                        std::nullopt, /*fatal=*/false,
                                        std::nullopt, headers);
            if (urlh &&
                determine_ext(urlh->final_url, std::nullopt) !=
                    std::optional<std::string>("m3u8")) {
                Value fmt = Value::object({});
                fmt.set("url", Value(direct_url));
                fmt.set("format_id", Value("original"));
                fmt.set("quality", Value(1));
                // traverse_obj(result, ('value', {...}),
                // get_all=False). ext branch: source.name
                // {determine_ext} wins over source.media_type
                // {mimetype2ext} whenever name is a string or
                // missing (determine_ext(None) == 'unknown_video');
                // only a non-string name falls through (see
                // header).
                const Value* value = iwlb_get(result, "value");
                const Value* source =
                    value ? iwlb_get(*value, "source") : nullptr;
                {
                    std::optional<std::string> ext;
                    const Value* name =
                        source ? iwlb_get(*source, "name") : nullptr;
                    if (!name || name->is_null()) {
                        // determine_ext(None) == 'unknown_video'.
                        ext = std::string("unknown_video");
                    } else if (name->is_string()) {
                        ext = determine_ext(name->as_string(),
                                            "unknown_video");
                    } else {
                        ext = mimetype2ext(
                            source ? iwlb_str_field(*source, "media_type")
                                   : std::nullopt);
                    }
                    iwlb_set_str(fmt, "ext", ext);
                }
                iwlb_set_ll(fmt, "filesize",
                            int_or_none(source ? iwlb_field(*source, "size")
                                               : Value()));
                iwlb_set_ll(fmt, "width",
                            int_or_none(value ? iwlb_field2(*value, "video",
                                                            "width")
                                              : Value()));
                iwlb_set_ll(fmt, "height",
                            int_or_none(value ? iwlb_field2(*value, "video",
                                                            "height")
                                              : Value()));
                if (*stream_type == "audio")
                    fmt.set("vcodec", Value("none"));
                formats.push_back(fmt);
            }

            // HEADRequest(streaming_url) upstream; plain fetch
            // here (see header), fatal=False.
            auto head = request_webpage(ctx.fetch, *streaming_url,
                                        display_id, std::nullopt,
                                        /*fatal=*/false, std::nullopt,
                                        headers);
            if (head) final_url = head->final_url;
        } else if (iwlb_field(result, "value_type").is_string() &&
                   iwlb_field(result, "value_type").as_string() ==
                       "stream" &&
                   !(stream_type && *stream_type == "binary")) {
            // Live stream: result['signing_channel']['claim_id']
            Value cid = iwlb_field2(result, "signing_channel", "claim_id");
            if (cid.is_null())
                throw ExtractorError("Unable to extract claim_id",
                                     false, "", display_id);
            claim_id = cid;
            is_live = true;
            auto claim_str = iwlb_py_str(claim_id);
            if (!claim_str)
                throw ExtractorError("Unable to extract claim_id",
                                     false, "", display_id);
            Value live = download_json(
                ctx.fetch, "https://api.odysee.live/livestream/is_live",
                *claim_str, std::nullopt, /*fatal=*/true, std::nullopt,
                {}, {{"channel_claim_id", *claim_str}}, nullptr, ctx.warn)
                             .value_or(Value());
            // ['data'] KeyError upstream when absent.
            const Value* data = iwlb_get(live, "data");
            if (!data || !data->is_object())
                throw ExtractorError("Unable to extract live data",
                                     false, "", *claim_str);
            auto video_url = iwlb_str_field(*data, "VideoURL");
            final_url = video_url;
            const Value* live_flag = iwlb_get(*data, "Live");
            if (!live_flag || !live_flag->truthy()) {
                final_url = std::nullopt;
                iwlb_raise_no_formats(ctx, "This stream is not live",
                                      *claim_str);
            }
        } else {
            throw UnsupportedError(url);
        }

        // determine_ext(final_url) == 'm3u8' (None -> unknown_video)
        if (final_url &&
            determine_ext(*final_url, "unknown_video") ==
                std::optional<std::string>("m3u8")) {
            M3u8Opts opts;
            opts.ext = "mp4";
            opts.m3u8_id = "hls";
            opts.live = is_live;
            opts.fatal = true;
            for (auto& fmt : extract_m3u8_formats(
                     ctx.fetch, *final_url, display_id, opts,
                     std::nullopt, std::nullopt, headers, {}, ctx.warn))
                formats.push_back(fmt);
        }

        Value out = parse_stream(result, url);
        out.set("id", claim_id);
        out.set("formats", Value(formats));
        out.set("is_live", Value(is_live));
        out.set("http_headers",
                Value::object({{"Referer", Value("https://odysee.com/")}}));
        return out;
    }
};

// ---- LBRYChannelIE (IE_NAME 'lbry:channel') ----
class LBRYChannelIE : public InfoExtractor, public LBRYBase {
public:
    std::string ie_key() const override { return "LBRYChannel"; }
    std::string valid_url() const override {
        return std::string(kLbryBaseUrlRegex) +
               R"RE((?P<id>@[^$@:/?#&]+(?:[:#][0-9a-f]{1,40})?)/?(?:[?&]|$))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string display_id =
            iwlb_replace_all(match_id(url).value_or(""), ":", "#");
        Value result = resolve_url(ctx, "lbry:channel",
                                   "lbry://" + display_id, display_id,
                                   "channel");
        // result['claim_id']: KeyError upstream when absent.
        const Value* cid = iwlb_get(result, "claim_id");
        if (!cid)
            throw ExtractorError("Unable to extract claim_id", false, "",
                                 display_id);
        Value claim_id = cid->deep_copy();
        auto claim_str = iwlb_py_str(claim_id);
        if (!claim_str)
            throw ExtractorError("Unable to extract claim_id", false, "",
                                 display_id);
        Value claim_param = Value::object(
            {{"channel_ids", Value::array({claim_id})}});
        return playlist_entries(ctx, "lbry:channel", url, *claim_str,
                                claim_param, result);
    }
};

// ---- LBRYPlaylistIE (IE_NAME 'lbry:playlist') ----
class LBRYPlaylistIE : public InfoExtractor, public LBRYBase {
public:
    std::string ie_key() const override { return "LBRYPlaylist"; }
    std::string valid_url() const override {
        return std::string(kLbryBaseUrlRegex) +
               R"RE(\$/(?:play)?list/(?P<id>[0-9a-f-]+))RE";
    }
    Value real_extract(const std::string& url,
                       ExtractContext& ctx) override {
        std::string display_id = match_id(url).value_or("");
        Value search = call_api_proxy(
            ctx, "lbry:playlist", "claim_search", display_id,
            Value::object(
                {{"claim_ids", Value::array({Value(display_id)})},
                 {"no_totals", Value(true)},
                 {"page", Value(1)},
                 {"page_size", Value(50)}}),
            "playlist");
        // traverse_obj(..., ('items', 0)): missing/empty -> None.
        Value result;
        const Value* items = iwlb_get(search, "items");
        if (items && items->is_array() && !items->as_array().empty())
            result = items->as_array()[0].deep_copy();
        // {'claim_ids': traverse_obj(result, ('value','claims',
        // ..., {str}))}: None when no string claims survive.
        Value::Array claim_ids;
        const Value* value = iwlb_get(result, "value");
        for (const auto& claim :
             iwlb_ellipsis(value ? iwlb_get(*value, "claims") : nullptr)) {
            if (claim.is_string()) claim_ids.push_back(claim);
        }
        Value claim_param = Value::object({});
        if (claim_ids.empty()) {
            claim_param.set("claim_ids", Value());
        } else {
            claim_param.set("claim_ids", Value(claim_ids));
        }
        return playlist_entries(ctx, "lbry:playlist", url, display_id,
                                claim_param, result);
    }
};

}  // namespace

// Registration order: _extractors.py order (Iwara, IwaraPlaylist,
// IwaraUser, LBRY, LBRYChannel, LBRYPlaylist). Not load-bearing
// within either file (patterns are disjoint; see header and the
// oracle dispatch proof), but kept so upstream pattern changes
// surface here. Do NOT sort by ie_key.
void register_iwara_lbry_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<IwaraIE>());
    out.push_back(std::make_shared<IwaraPlaylistIE>());
    out.push_back(std::make_shared<IwaraUserIE>());
    out.push_back(std::make_shared<LBRYIE>());
    out.push_back(std::make_shared<LBRYChannelIE>());
    out.push_back(std::make_shared<LBRYPlaylistIE>());
}

}  // namespace ytdlp

namespace ytdlp {
void register_tnaflix_amazonminitv_hotstar_ign_iqiyi_iwara_lbry_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    register_tnaflix_amazonminitv_extractors(out);
    register_hotstar_ign_iqiyi_extractors(out);
    register_iwara_lbry_extractors(out);
}
}  // namespace ytdlp
