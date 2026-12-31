// Site extractors, group 37: Twitter / A+E Networks / BBC.
// See extractors_group37.hpp for the list and the credential policy.
#include "extractors_group37.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <map>
#include <regex>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <openssl/hmac.h>

#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "jsinterp.hpp"  // js_number_to_string (syndication token)
#include "pp_metadataparser.hpp"  // PyRegex (re.sub)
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

// Non-fatal search returning the matched string, or nullopt.
// (Same local helpers as group 28.)
std::optional<std::string> rx_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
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
std::optional<std::string> rx_group_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                        const std::string& text, const std::string& name,
                                        const std::string& group = "1") {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    bool numeric = !group.empty() &&
                   std::all_of(group.begin(), group.end(),
                               [](unsigned char c) { return std::isdigit(c); });
    std::optional<Value> v;
    if (numeric) v = search_regex_group(pats, text, name, std::stoi(group), o);
    else v = search_regex_group(pats, text, name, group, o);
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}
std::optional<std::string> html_rx_opt(ExtractContext& ctx, const std::vector<std::string>& pats,
                                       const std::string& text, const std::string& name) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    auto v = html_search_regex(pats, text, name, o);
    if (v && v->is_string()) {
        auto c = clean_html(v->as_string());
        return c ? c : v->as_string();
    }
    auto g0 = search_regex_group(pats, text, name, 0, o);
    if (!g0 || !g0->is_string()) return std::nullopt;
    auto c = clean_html(g0->as_string());
    return c ? c : g0->as_string();
}
std::string rx_fatal(ExtractContext& ctx, const std::vector<std::string>& pats,
                     const std::string& text, const std::string& name) {
    auto v = rx_opt(ctx, pats, text, name);
    if (!v) throw RegexNotFoundError("Unable to extract " + name);
    return *v;
}
Value str_or_null(const std::optional<std::string>& s) { return s ? Value(*s) : Value(); }
Value num_or_null(const std::optional<double>& d) { return d ? Value(*d) : Value(); }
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
    if (f->is_string()) return f->as_string();
    if (f->is_number()) {
        std::ostringstream oss;
        oss << static_cast<long long>(f->as_number());
        return oss.str();
    }
    return std::nullopt;
}
std::optional<long long> jint_opt(const Value* v) {
    return v ? int_or_none(*v) : std::nullopt;
}
std::optional<double> fnum_opt(const Value* v) {
    return v ? float_or_none(*v) : std::nullopt;
}
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string trim_ws(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::string lower_str(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
std::string replace_all(std::string s, const std::string& from, const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
std::vector<std::string> split_char(const std::string& s, char sep) {
    std::vector<std::string> out;
    size_t pos = 0;
    while (pos <= s.size()) {
        size_t comma = s.find(sep, pos);
        out.push_back(comma == std::string::npos ? s.substr(pos)
                                                  : s.substr(pos, comma - pos));
        if (comma == std::string::npos) break;
        pos = comma + 1;
    }
    return out;
}
std::string py_sub(const std::string& pattern, const std::string& replacement,
                   const std::string& text) {
    PyRegex re(pattern);
    return re.subn(replacement, text).first;
}
std::string with_query(const std::string& url, const std::string& query) {
    if (query.empty()) return url;
    return url + (url.find('?') == std::string::npos ? "?" : "&") + query;
}
std::string update_query(const std::string& url,
                         const std::map<std::string, std::string>& query) {
    std::map<std::string, std::vector<std::string>> q;
    for (const auto& kv : query) q[kv.first] = {kv.second};
    return update_url_query(url, q);
}
std::optional<std::string> qs_last(const std::string& url, const std::string& key) {
    auto qs = parse_qs(url);
    const auto* vals = qs.get(key);
    if (!vals || vals->empty()) return std::nullopt;
    return vals->back();
}
std::optional<std::string> qs_first(const std::string& url, const std::string& key) {
    auto qs = parse_qs(url);
    const auto* vals = qs.get(key);
    if (!vals || vals->empty()) return std::nullopt;
    return vals->front();
}
// Python make_archive_id: f'{ie_key.lower()} {video_id}'.
std::string archive_id(const std::string& ie_key, const std::string& video_id) {
    return lower_str(ie_key) + " " + video_id;
}
// Python {**a, **b}: later dict wins, including nulls.
Value merge_py(const Value& a, const Value& b) {
    Value out = a.is_object() ? a.deep_copy() : Value::object({});
    if (b.is_object()) {
        for (const auto& kv : b.as_object()) out.set(kv.first, kv.second);
    }
    return out;
}
void merge_subs_into(Value& target, const Value& subs) {
    if (!subs.is_object()) return;
    if (!target.is_object()) target = Value::object({});
    for (const auto& kv : subs.as_object()) {
        const Value* existing = target.find(kv.first);
        if (existing && existing->is_array() && kv.second.is_array()) {
            Value arr = *existing;
            for (const auto& x : kv.second.as_array()) arr.as_array().push_back(x);
            target.set(kv.first, arr);
        } else {
            target.set(kv.first, kv.second);
        }
    }
}
bool param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* v = ctx.params.find(key);
    return v && v->truthy();
}
// Python: raise_no_formats(msg, expected=True). Returns true when the
// error was downgraded to a warning (ignore_no_formats_error /
// wait_for_video), in which case the caller returns its metadata dict.
bool raise_no_formats(ExtractContext& ctx, const std::string& msg) {
    if (param_truthy(ctx, "ignore_no_formats_error") ||
        param_truthy(ctx, "wait_for_video")) {
        if (ctx.warn) ctx.warn(msg);
        return true;
    }
    throw ExtractorError(msg, true);
}
// Python: raise_login_required(msg) for an extractor without password
// login (cookies hint). No cookie store is available to the port, so
// this always raises.
[[noreturn]] void raise_login_required(const std::string& msg) {
    throw ExtractorError(
        msg + ". Use --cookies-from-browser or --cookies for the authentication. "
              "See  https://github.com/yt-dlp/yt-dlp/wiki/FAQ#how-do-i-pass-cookies-to-yt-dlp"
              "  for how to manually pass cookies",
        true);
}
SearchOpts nonfatal_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    return o;
}
std::optional<Value> parse_json_opt(ExtractContext& ctx, const std::string& text,
                                    const std::optional<std::string>& video_id = std::nullopt,
                                    bool js_transform = false) {
    JsonTransform tr = nullptr;
    if (js_transform) tr = [](const std::string& s) { return js_to_json(s); };
    return parse_json_ie(text, video_id, tr, false, "", false, ctx.warn);
}
// traverse_obj(obj, (k1, k2, ..., {str})) equivalent for plain paths.
const Value* trav_path(const Value& obj, const std::vector<std::string>& path) {
    const Value* cur = &obj;
    for (const auto& k : path) {
        if (!cur || !cur->is_object()) return nullptr;
        cur = cur->find(k);
    }
    return cur;
}
std::optional<std::string> trav_str_path(const Value& obj,
                                         const std::vector<std::string>& path) {
    const Value* v = trav_path(obj, path);
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}

// Boilerplate for the common one-class-per-file extractors.
#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_END } };

// ---- JSON-LD (copy of the group28 port, needed by BBCIE) ----

bool json_ld_is_type(const Value& e, const std::string& type) {
    if (!e.is_object()) return false;
    const Value* t = e.find("@type");
    if (!t) return false;
    if (t->is_string()) return t->as_string() == type;
    if (t->is_array()) {
        for (const auto& x : t->as_array()) {
            if (x.is_string() && x.as_string() == type) return true;
        }
    }
    return false;
}
Value json_ld_video_object(const Value& e) {
    Value info = Value::object({});
    auto add = [&info](const std::string& k, const Value& v) {
        if (!v.is_null()) info.set(k, v);
    };
    if (const Value* name = e.find("name")) add("title", *name);
    if (const Value* desc = e.find("description")) add("description", *desc);
    if (const Value* dur = e.find("duration"))
        add("duration", num_or_null(parse_duration(*dur)));
    if (const Value* up = e.find("uploadDate"); up && up->is_string()) {
        auto ts = parse_iso8601(up->as_string());
        if (!ts && up->as_string().size() == 10)
            ts = parse_iso8601(up->as_string() + "T00:00:00Z");
        add("timestamp", ll_or_null(ts));
    }
    if (const Value* author = e.find("author")) {
        if (author->is_object()) {
            if (const Value* an = author->find("name")) add("uploader", *an);
        } else if (author->is_string()) {
            add("uploader", *author);
        }
    }
    return info;
}
Value search_json_ld_opt(const std::string& webpage, const std::string& video_id) {
    std::vector<std::string> pats = {
        R"(<script[^>]+type=(["'])application/ld\+json\1[^>]*>(?P<json_ld>.+?)</script>)"};
    std::string rest = webpage;
    while (true) {
        SearchOpts o;
        o.fatal = false;
        o.dotall = true;
        auto v = search_regex_group(pats, rest, "json ld", "json_ld", o);
        if (!v || !v->is_string()) break;
        std::string js = v->as_string();
        size_t adv = rest.find(js);
        if (adv == std::string::npos) break;
        rest = rest.substr(adv + js.size());
        auto parsed = parse_json_ie(js, video_id, nullptr, false);
        if (!parsed) continue;
        std::vector<Value> items;
        if (parsed->is_array()) items = parsed->as_array();
        else items.push_back(*parsed);
        for (const auto& e : items) {
            // Python _json_ld skips top-level entries without @context.
            if (!e.is_object() || !e.contains("@context")) continue;
            if (json_ld_is_type(e, "VideoObject")) return json_ld_video_object(e);
        }
    }
    return Value::object({});
}

}  // namespace

namespace {

// ---- twitter.py ----
// Deviations: the hardcoded bearer tokens (_AUTH/_LEGACY_AUTH) are not
// transcribed; a placeholder is sent instead, so guest-token/API calls
// will fail against the real site. There is no cookie store, so
// is_logged_in is always false (logged-in-only tweets raise
// login-required, like Python logged out) and the x-csrf-token header
// is never sent. The fetcher carries no HTTP status, so the 429 ->
// syndication fallback in _extract_status cannot trigger; syndication
// is reachable via the twitter:api extractor arg. write_debug /
// only_once warnings go through ctx.warn without deduplication.
const char* kTwitterBaseRegex =
    R"RE(https?://(?:(?:www|m(?:obile)?)\.)?(?:(?:twitter|x)\.com|twitter3e4tixl4xyajtrzo62zg5vztmjuricljdp2c5kshju4avyoid\.onion)/)RE";
const char* kTwitterApiBase = "https://api.x.com/1.1/";
const char* kTwitterGraphqlBase = "https://x.com/i/api/graphql/";

std::string twitter_selected_api(ExtractContext& ctx) {
    auto args = configuration_arg(ctx.params, "api", "Twitter",
                                  std::vector<std::string>{"graphql"});
    return args.empty() ? "graphql" : args[0];
}
std::map<std::string, std::string> twitter_base_headers(bool /*legacy*/) {
    // Placeholder bearer token (see header comment); Python picks
    // _LEGACY_AUTH for the legacy API, _AUTH otherwise.
    return {{"Authorization", "Bearer PLACEHOLDER_TWITTER_BEARER_TOKEN"}};
}
std::string twitter_fetch_guest_token(ExtractContext& ctx,
                                      const std::optional<std::string>& display_id) {
    auto result = download_json(
        ctx.fetch, std::string(kTwitterApiBase) + "guest/activate.json", display_id,
        std::nullopt, true, std::string(""),
        twitter_base_headers(display_id && twitter_selected_api(ctx) == "legacy"), {},
        nullptr, ctx.warn);
    std::optional<std::string> token;
    if (result) token = jstr(*result, "guest_token");
    if (!token) throw ExtractorError("Could not retrieve guest token");
    return *token;
}
Value twitter_call_api(ExtractContext& ctx, const std::string& path,
                       const std::optional<std::string>& video_id,
                       const std::map<std::string, std::string>& query = {},
                       bool graphql = false) {
    auto headers = twitter_base_headers(!graphql && twitter_selected_api(ctx) == "legacy");
    // is_logged_in is always false (no cookie store): guest token path.
    headers["x-guest-token"] = twitter_fetch_guest_token(ctx, video_id);
    auto result = download_json(
        ctx.fetch, (graphql ? kTwitterGraphqlBase : kTwitterApiBase) + path, video_id,
        std::nullopt, true, std::nullopt, headers, query, nullptr, ctx.warn);
    if (!result) throw ExtractorError("Unable to download API JSON");
    // errors[].message, deduplicated (Python: set(...); order here is
    // first-seen instead of set order).
    std::vector<std::string> messages;
    if (const Value* errors = jget(*result, "errors");
        errors && errors->is_array()) {
        for (const auto& e : errors->as_array()) {
            if (auto m = jstr(e, "message")) {
                if (std::find(messages.begin(), messages.end(), *m) == messages.end())
                    messages.push_back(*m);
            }
        }
    }
    std::string error_msg;
    for (size_t i = 0; i < messages.size(); ++i) {
        if (i) error_msg += ", ";
        error_msg += messages[i];
    }
    if (!error_msg.empty()) {
        std::string low = lower_str(error_msg);
        if (low == "dependency: unspecified") {
            if (ctx.warn) ctx.warn("Ignoring Twitter API error: \"" + error_msg + "\"");
        } else if (contains(low, "not authorized")) {
            raise_login_required(remove_end(error_msg, "."));
        } else {
            throw ExtractorError("Error(s) while querying API: " + error_msg);
        }
    }
    return *result;
}
Value twitter_call_graphql(ExtractContext& ctx, const std::string& endpoint,
                           const std::string& media_id, const Value& query_data) {
    std::map<std::string, std::string> query;
    if (query_data.is_object()) {
        for (const auto& kv : query_data.as_object()) query[kv.first] = kv.second.dump();
    }
    Value result = twitter_call_api(ctx, endpoint, media_id, query, true);
    const Value* data = jget(result, "data");
    return data ? *data : Value();
}

void twitter_search_dimensions(Value& fmt, const std::string& video_url) {
    SearchOpts o;
    o.fatal = false;
    auto w = search_regex_group({R"RE(/(?P<width>\d+)x(?P<height>\d+)/)RE"}, video_url,
                                "dimensions", "width", o);
    auto h = search_regex_group({R"RE(/(?P<width>\d+)x(?P<height>\d+)/)RE"}, video_url,
                                "dimensions", "height", o);
    if (w && w->is_string() && h && h->is_string()) {
        fmt.set("width", Value(static_cast<double>(std::stoll(w->as_string()))));
        fmt.set("height", Value(static_cast<double>(std::stoll(h->as_string()))));
    }
}
// TwitterBaseIE._extract_variant_formats
std::pair<std::vector<Value>, Value> twitter_variant_formats(
    ExtractContext& ctx, const Value& variant, const std::string& video_id) {
    auto variant_url = jstr(variant, "url");
    if (!variant_url || variant_url->empty()) return {{}, Value::object({})};
    if (contains(*variant_url, ".m3u8")) {
        M3u8Opts o;
        o.ext = "mp4";
        o.entry_protocol = "m3u8_native";
        o.m3u8_id = "hls";
        o.fatal = false;
        auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(*variant_url, video_id, o);
        for (auto& f : fmts) {
            const Value* vcodec = jget(f, "vcodec");
            const Value* tbr = jget(f, "tbr");
            if (!vcodec || !vcodec->is_string() || vcodec->as_string() != "none") continue;
            if (tbr && !tbr->is_null()) continue;
            auto fid = jstr(f, "format_id");
            if (!fid) continue;
            SearchOpts so;
            so.fatal = false;
            auto bitrate = search_regex_group(
                {R"RE(^hls-[Aa]udio-(?P<bitrate>\d{4,}))RE"}, *fid, "bitrate", "bitrate", so);
            if (bitrate && bitrate->is_string()) {
                if (auto t = int_or_none(*bitrate, 1000))
                    f.set("tbr", Value(static_cast<double>(*t)));
            }
        }
        return {fmts, subs};
    }
    const Value* br = jget(variant, "bitrate");
    if (!br || !br->truthy()) br = jget(variant, "bit_rate");
    std::optional<long long> tbr;
    if (br) tbr = int_or_none(*br, 1000);
    if (tbr && *tbr == 0) tbr = std::nullopt;  // Python: ... or None
    Value f = Value::object({});
    f.set("url", Value(*variant_url));
    f.set("format_id",
          Value(tbr ? "http-" + std::to_string(*tbr) : std::string("http")));
    f.set("tbr", ll_or_null(tbr));
    twitter_search_dimensions(f, *variant_url);
    return {{f}, Value::object({})};
}
// TwitterBaseIE._extract_formats_from_vmap_url
std::pair<std::vector<Value>, Value> twitter_vmap_formats(
    ExtractContext& ctx, const std::optional<std::string>& vmap_url_in,
    const std::string& video_id) {
    if (!vmap_url_in) return {{}, Value::object({})};
    auto vmap_url = url_or_none(*vmap_url_in);
    if (!vmap_url) return {{}, Value::object({})};
    auto doc = download_xml_doc(ctx.fetch, *vmap_url, video_id, true, false, ctx.shared_manifest_budget(), ctx.warn);
    if (!doc) throw ExtractorError("Unable to download VMAP data");
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    std::vector<std::string> urls;
    for (const XmlNode* variant :
         doc->first.findall_path(".//{http://twitter.com/schema/videoVMapV2.xsd}videoVariant")) {
        auto raw_url = variant->attr("url");
        if (!raw_url) continue;  // Python would KeyError; skip instead
        std::string decoded = url_unquote(*raw_url);
        urls.push_back(decoded);
        Value v = Value::object({});
        for (const auto& kv : variant->attrib) v.set(kv.first, Value(kv.second));
        v.set("url", Value(decoded));
        auto [fmts, subs] = twitter_variant_formats(ctx, v, video_id);
        formats.insert(formats.end(), fmts.begin(), fmts.end());
        merge_subs_into(subtitles, subs);
    }
    std::optional<std::string> video_url;
    if (auto t = doc->first.xpath_text({".//MediaFile"})) {
        std::string trimmed = trim_ws(*t);
        if (!trimmed.empty()) video_url = trimmed;
    }
    if (!video_url || std::find(urls.begin(), urls.end(), *video_url) == urls.end()) {
        Value v = Value::object({});
        if (video_url) v.set("url", Value(*video_url));
        auto [fmts, subs] = twitter_variant_formats(ctx, v, video_id);
        formats.insert(formats.end(), fmts.begin(), fmts.end());
        merge_subs_into(subtitles, subs);
    }
    return {formats, subtitles};
}

IE_CLASS(TwitterCardIE, "TwitterCard",
         std::string(kTwitterBaseRegex) +
             R"RE(i/(?:cards/tfw/v1|videos(?:/tweet)?)/(?P<id>\d+))RE")
    auto status_id = match_id(url).value_or("");
    return url_result("https://twitter.com/statuses/" + status_id,
                      std::string("Twitter"), status_id);
IE_END

// TwitterIE._graphql_to_legacy
Value twitter_graphql_to_legacy(ExtractContext& ctx, const Value& data,
                                const std::string& twid) {
    const Value* result_p = trav_path(data, {"tweetResult", "result"});
    Value result = (result_p && result_p->is_object()) ? result_p->deep_copy()
                                                       : Value::object({});
    auto typename_ = jstr(result, "__typename");
    static const std::set<std::string> kKnown = {
        "Tweet", "TweetWithVisibilityResults", "TweetTombstone", "TweetUnavailable"};
    if (typename_ && !kKnown.count(*typename_) && ctx.warn)
        ctx.warn("Unknown typename: " + *typename_);
    if (result.contains("tombstone")) {
        auto cause = trav_str_path(result, {"tombstone", "text", "text"});
        std::string msg = cause ? remove_end(*cause, ". Learn more") : "";
        throw ExtractorError("Twitter API says: " +
                                 (msg.empty() ? std::string("Unknown error") : msg),
                             true);
    }
    if (typename_ && *typename_ == "TweetUnavailable") {
        auto reason = jstr(result, "reason");
        if (reason && (*reason == "NsfwLoggedOut" || *reason == "NsfwViewerHasNoStatedAge"))
            raise_login_required("NSFW tweet requires authentication");
        if (reason && *reason == "Protected")
            raise_login_required("You are not authorized to view this protected tweet");
        throw ExtractorError(reason.value_or("Requested tweet is unavailable"), true);
    }
    if (typename_ && *typename_ == "TweetWithVisibilityResults") {
        const Value* tweet = jget(result, "tweet");
        result = (tweet && tweet->is_object()) ? tweet->deep_copy() : Value::object({});
    }
    const Value* legacy = jget(result, "legacy");
    Value status = (legacy && legacy->is_object()) ? legacy->deep_copy()
                                                   : Value::object({});
    auto set_from = [&](const std::string& key, const std::vector<std::string>& path) {
        const Value* v = trav_path(result, path);
        if (v && !v->is_null()) status.set(key, v->deep_copy());
    };
    set_from("user", {"core", "user_results", "result", "legacy"});
    set_from("card", {"card", "legacy"});
    set_from("quoted_status", {"quoted_status_result", "result", "legacy"});
    set_from("retweeted_status",
             {"legacy", "retweeted_status_result", "result", "legacy"});
    if (const Value* rt = jget(status, "retweeted_status");
        rt && rt->is_object() && rt->truthy()) {
        const Value* user = trav_path(
            status, {"retweeted_status_result", "result", "core", "user_results",
                     "result", "legacy"});
        Value rt_copy = rt->deep_copy();
        rt_copy.set("user", (user && user->is_object()) ? user->deep_copy()
                                                        : Value::object({}));
        status.set("retweeted_status", rt_copy);
    }
    // card.binding_values: list of {key, value} -> dict
    if (const Value* card = jget(status, "card"); card && card->is_object()) {
        if (const Value* bvs = jget(*card, "binding_values");
            bvs && bvs->is_array()) {
            Value binding = Value::object({});
            for (const auto& bv : bvs->as_array()) {
                if (!bv.is_object()) continue;
                auto key = jstr(bv, "key");
                const Value* val = jget(bv, "value");
                if (key) binding.set(*key, val ? val->deep_copy() : Value());
            }
            if (binding.truthy()) {
                Value card_copy = card->deep_copy();
                card_copy.set("binding_values", binding);
                status.set("card", card_copy);
            }
        }
    }
    if (const Value* count = trav_path(result, {"views", "count"})) {
        if (auto vc = int_or_none(*count))
            status.set("view_count", Value(static_cast<double>(*vc)));
    }
    (void)twid;
    return status;
}
Value twitter_graphql_query(const std::string& media_id) {
    return Value::object({
        {"variables", Value::object({{"tweetId", Value(media_id)},
                                     {"withCommunity", Value(false)},
                                     {"includePromotedContent", Value(false)},
                                     {"withVoice", Value(false)}})},
        {"features", Value::object({
                         {"creator_subscriptions_tweet_preview_api_enabled", Value(true)},
                         {"tweetypie_unmention_optimization_enabled", Value(true)},
                         {"responsive_web_edit_tweet_api_enabled", Value(true)},
                         {"graphql_is_translatable_rweb_tweet_is_translatable_enabled", Value(true)},
                         {"view_counts_everywhere_api_enabled", Value(true)},
                         {"longform_notetweets_consumption_enabled", Value(true)},
                         {"responsive_web_twitter_article_tweet_consumption_enabled", Value(false)},
                         {"tweet_awards_web_tipping_enabled", Value(false)},
                         {"freedom_of_speech_not_reach_fetch_enabled", Value(true)},
                         {"standardized_nudges_misinfo", Value(true)},
                         {"tweet_with_visibility_results_prefer_gql_limited_actions_policy_enabled", Value(true)},
                         {"longform_notetweets_rich_text_read_enabled", Value(true)},
                         {"longform_notetweets_inline_media_enabled", Value(true)},
                         {"responsive_web_graphql_exclude_directive_enabled", Value(true)},
                         {"verified_phone_label_enabled", Value(false)},
                         {"responsive_web_media_download_video_enabled", Value(false)},
                         {"responsive_web_graphql_skip_user_profile_image_extensions_enabled", Value(false)},
                         {"responsive_web_graphql_timeline_navigation_enabled", Value(true)},
                         {"responsive_web_enhance_cards_enabled", Value(false)},
                     })},
        {"fieldToggles", Value::object({{"withArticleRichContentState", Value(false)}})},
    });
}
std::string twitter_syndication_token(const std::string& twid) {
    double v = (std::stod(twid) / 1e15) * 3.14159265358979323846;
    std::string token = js_number_to_string(v, 36);
    token.erase(std::remove_if(token.begin(), token.end(),
                               [](char c) { return c == '0' || c == '.'; }),
                token.end());
    return token;
}
Value twitter_call_syndication(ExtractContext& ctx, const std::string& twid) {
    if (ctx.warn)
        ctx.warn("Not all metadata or media is available via syndication endpoint");
    auto status_opt = download_json(
        ctx.fetch, "https://cdn.syndication.twimg.com/tweet-result", twid, std::nullopt,
        true, std::nullopt, {{"User-Agent", "Googlebot"}},
        {{"id", twid}, {"token", twitter_syndication_token(twid)}}, nullptr, ctx.warn);
    if (!status_opt || !status_opt->truthy())
        throw ExtractorError("Syndication endpoint returned empty JSON response");
    Value status = status_opt->deep_copy();
    Value media = Value::array({});
    auto collect = [&](const Value& holder) {
        const Value* details = jget(holder, "mediaDetails");
        if (!details || !details->is_array()) return;
        for (const auto& detail_in : details->as_array()) {
            if (!detail_in.is_object()) continue;
            Value detail = detail_in.deep_copy();
            std::optional<std::string> media_id;
            if (const Value* variants = trav_path(detail, {"video_info", "variants"});
                variants && variants->is_array()) {
                for (const auto& variant : variants->as_array()) {
                    auto vurl = jstr(variant, "url");
                    if (!vurl) continue;
                    auto found = rx_group_opt(ctx, {R"RE(_video/(\d+)/)RE"}, *vurl,
                                              "media id");
                    if (found) { media_id = found; break; }
                }
            }
            detail.set("id_str", Value(media_id.value_or(twid)));
            media.as_array().push_back(detail);
        }
    };
    collect(status);
    if (const Value* quoted = jget(status, "quoted_tweet");
        quoted && quoted->is_object())
        collect(*quoted);
    status.set("extended_entities", Value::object({{"media", media}}));
    return status;
}
Value twitter_extract_status(ExtractContext& ctx, const std::string& twid) {
    std::string api = twitter_selected_api(ctx);
    if (api != "graphql" && api != "legacy" && api != "syndication")
        throw ExtractorError("'" + api + "' is not a valid API selection", true);
    Value status = Value::object({});
    // is_logged_in is always false (no cookie store).
    if (api == "graphql") {
        status = twitter_graphql_to_legacy(
            ctx,
            twitter_call_graphql(ctx, "2ICDjqPd81tulZcYrtpTuQ/TweetResultByRestId", twid,
                                 twitter_graphql_query(twid)),
            twid);
    } else if (api == "legacy") {
        status = twitter_call_api(ctx, "statuses/show/" + twid + ".json", twid,
                                  {{"cards_platform", "Web-12"},
                                   {"include_cards", "1"},
                                   {"include_reply_count", "1"},
                                   {"include_user_entities", "0"},
                                   {"tweet_mode", "extended"}});
    }
    if (api == "syndication") status = twitter_call_syndication(ctx, twid);
    const Value* rt = jget(status, "retweeted_status");
    if (rt && rt->is_object() && rt->truthy()) return rt->deep_copy();
    return status;
}

// Python unified_timestamp parses Twitter's "Wed Oct 10 20:19:24 +0000
// 2018" created_at format; the C++ unified_timestamp helper does not
// (tz token is not at the end), so fall back to a manual parse.
std::optional<long long> twitter_timestamp(const std::string& created) {
    if (auto ts = unified_timestamp(created)) return ts;
    static const std::regex re(
        R"(^\w{3} ([A-Za-z]{3}) (\d{1,2}) (\d{2}):(\d{2}):(\d{2}) ([+-]\d{4}) (\d{4})$)");
    std::smatch m;
    if (!std::regex_match(created, m, re)) return std::nullopt;
    static const char* kMonths[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun",
                                    "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    int month = 0;
    for (int i = 0; i < 12; ++i)
        if (m[1].str() == kMonths[i]) month = i + 1;
    if (!month) return std::nullopt;
    DateTime dt;
    dt.month = month;
    dt.day = std::stoi(m[2].str());
    dt.hour = std::stoi(m[3].str());
    dt.minute = std::stoi(m[4].str());
    dt.second = std::stoi(m[5].str());
    dt.year = std::stoi(m[7].str());
    std::string tz = m[6].str();
    long long offset = std::stoi(tz.substr(1, 2)) * 3600LL +
                       std::stoi(tz.substr(3, 2)) * 60LL;
    if (tz[0] == '-') offset = -offset;
    return dt.to_unix() - offset;
}

IE_CLASS(TwitterIE, "Twitter",
         std::string(kTwitterBaseRegex) +
             R"RE((?:(?:i/web|[^/]+)/status|statuses)/(?P<id>\d+)(?:/(?:video|photo)/(?P<index>\d+))?)RE")
    auto named = match_valid_url(url).first;
    std::string twid = named["id"];
    std::optional<std::string> selected_index;
    if (auto it = named.find("index"); it != named.end()) selected_index = it->second;
    Value status = twitter_extract_status(ctx, twid);

    std::optional<std::string> text = jstr(status, "full_text");
    if (!text) text = jstr(status, "text");
    std::string description = text ? replace_all(*text, "\n", " ") : "";
    std::string title = truncate_string(
        py_sub(R"RE(\s+(https?://[^ ]+))RE", "", description), 72);
    const Value* user_p = jget(status, "user");
    Value user = (user_p && user_p->is_object()) ? *user_p : Value::object({});
    auto uploader = jstr(user, "name");
    if (uploader && !uploader->empty()) title = *uploader + " - " + title;
    auto uploader_id = jstr(user, "screen_name");
    std::optional<std::string> channel_id;
    if (const Value* v = jget(status, "user_id_str")) channel_id = str_or_none(*v);
    if (!channel_id) {
        if (const Value* v = jget(user, "id_str")) channel_id = str_or_none(*v);
    }
    Value tags = Value::array({});
    if (const Value* hashtags = trav_path(status, {"entities", "hashtags"});
        hashtags && hashtags->is_array()) {
        for (const auto& h : hashtags->as_array()) {
            if (auto t = jstr(h, "text")) tags.as_array().push_back(Value(*t));
        }
    }
    std::optional<long long> timestamp;
    if (auto created = jstr(status, "created_at")) timestamp = twitter_timestamp(*created);
    Value info = Value::object({});
    info.set("id", Value(twid));
    info.set("title", Value(title));
    info.set("description", Value(description));
    info.set("uploader", str_or_null(uploader));
    info.set("timestamp", ll_or_null(timestamp));
    info.set("channel_id", str_or_null(channel_id));
    info.set("uploader_id", str_or_null(uploader_id));
    info.set("uploader_url",
             uploader_id ? Value("https://twitter.com/" + *uploader_id) : Value());
    info.set("view_count", ll_or_null(jint_opt(jget(status, "view_count"))));
    info.set("like_count", ll_or_null(jint_opt(jget(status, "favorite_count"))));
    info.set("repost_count", ll_or_null(jint_opt(jget(status, "retweet_count"))));
    info.set("comment_count", ll_or_null(jint_opt(jget(status, "reply_count"))));
    const Value* sensitive = jget(status, "possibly_sensitive");
    info.set("age_limit", Value(sensitive && sensitive->truthy() ? 18 : 0));
    info.set("tags", tags);

    auto extract_from_video_info = [&](const Value& media) -> Value {
        std::optional<std::string> media_id;
        if (const Value* v = jget(media, "id_str")) media_id = str_or_none(*v);
        if (!media_id) {
            if (const Value* v = jget(media, "id")) media_id = str_or_none(*v);
        }
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        if (const Value* variants = trav_path(media, {"video_info", "variants"});
            variants && variants->is_array()) {
            for (const auto& variant : variants->as_array()) {
                if (!variant.is_object()) continue;
                auto [fmts, subs] = twitter_variant_formats(ctx, variant, twid);
                merge_subs_into(subtitles, subs);
                formats.insert(formats.end(), fmts.begin(), fmts.end());
            }
        }
        Value thumbnails = Value::array({});
        auto media_url = jstr(media, "media_url_https");
        if (!media_url) media_url = jstr(media, "media_url");
        if (media_url) {
            auto add_thumbnail = [&](const std::string& name, const Value& size) {
                Value t = Value::object({});
                t.set("id", Value(name));
                t.set("url", Value(update_query(*media_url, {{"name", name}})));
                const Value* w = jget(size, "w");
                if (!w || !w->truthy()) w = jget(size, "width");
                const Value* h = jget(size, "h");
                if (!h || !h->truthy()) h = jget(size, "height");
                t.set("width", ll_or_null(jint_opt(w)));
                t.set("height", ll_or_null(jint_opt(h)));
                thumbnails.as_array().push_back(t);
            };
            if (const Value* sizes = jget(media, "sizes");
                sizes && sizes->is_object()) {
                for (const auto& kv : sizes->as_object()) add_thumbnail(kv.first, kv.second);
            }
            const Value* orig = jget(media, "original_info");
            add_thumbnail("orig", orig ? *orig : Value::object({}));
        }
        Value out = Value::object({});
        out.set("id", str_or_null(media_id));
        Value fmts = Value::array({});
        for (auto& f : formats) fmts.as_array().push_back(f);
        out.set("formats", fmts);
        out.set("subtitles", subtitles);
        out.set("thumbnails", thumbnails);
        std::optional<double> duration;
        if (const Value* dm = trav_path(media, {"video_info", "duration_millis"}))
            duration = float_or_none(*dm, 1000);
        out.set("duration", num_or_null(duration));
        out.set("_format_sort_fields",
                Value::array({Value("res"), Value("proto:m3u8"), Value("br"),
                              Value("size")}));
        return out;
    };

    std::function<std::vector<Value>(const Value&)> extract_from_card_info =
        [&](const Value& card) -> std::vector<Value> {
        if (!card.is_object() || !card.truthy()) return {};
        auto card_name_full = jstr(card, "name").value_or("");
        auto parts = split_char(card_name_full, ':');
        std::string card_name = parts.empty() ? "" : parts.back();
        const Value* binding_p = jget(card, "binding_values");
        Value binding = (binding_p && binding_p->is_object()) ? *binding_p
                                                              : Value::object({});
        auto get_binding_value = [&](const std::string& k) -> const Value* {
            const Value* o = jget(binding, k);
            if (!o || !o->is_object()) return nullptr;
            auto type = jstr(*o, "type");
            if (!type) return nullptr;
            return jget(*o, lower_str(*type) + "_value");
        };
        auto binding_str = [&](const std::string& k) -> std::optional<std::string> {
            const Value* v = get_binding_value(k);
            if (v && v->is_string()) return v->as_string();
            return std::nullopt;
        };
        if (card_name == "player") {
            return {url_result(binding_str("player_url").value_or(""))};
        }
        if (card_name == "broadcast") {
            return {url_result(binding_str("broadcast_url").value_or(""),
                               std::string("TwitterBroadcast"))};
        }
        if (card_name == "audiospace") {
            return {url_result("https://twitter.com/i/spaces/" +
                                   binding_str("id").value_or(""),
                               std::string("TwitterSpaces"))};
        }
        if (card_name == "summary") {
            return {url_result(binding_str("card_url").value_or(""))};
        }
        if (card_name == "unified_card") {
            std::vector<Value> out;
            auto unified_str = binding_str("unified_card");
            if (!unified_str) return out;
            auto unified = parse_json_opt(ctx, *unified_str, twid);
            if (!unified) return out;
            if (const Value* entities = jget(*unified, "media_entities");
                entities && entities->is_object()) {
                for (const auto& kv : entities->as_object()) {
                    if (!kv.second.is_object()) continue;
                    auto type = jstr(kv.second, "type");
                    if (type && *type == "video")
                        out.push_back(extract_from_video_info(kv.second));
                }
            }
            return out;
        }
        bool is_amplify = card_name == "amplify";
        auto vmap_url = binding_str(is_amplify ? "amplify_url_vmap"
                                               : "player_stream_url");
        auto content_id = binding_str((is_amplify ? card_name : std::string("player")) +
                                      "_content_id");
        auto [formats, subtitles] =
            twitter_vmap_formats(ctx, vmap_url, content_id.value_or(twid));
        Value thumbnails = Value::array({});
        for (const char* suffix : {"_small", "", "_large", "_x_large", "_original"}) {
            const Value* image = get_binding_value(std::string("player_image") + suffix);
            if (!image || !image->is_object()) continue;
            auto image_url = jstr(*image, "url");
            if (!image_url || contains(*image_url, "/player-placeholder")) continue;
            Value t = Value::object({});
            t.set("id", Value(suffix[0] ? std::string(suffix + 1)
                                        : std::string("medium")));
            t.set("url", Value(*image_url));
            t.set("width", ll_or_null(jint_opt(jget(*image, "width"))));
            t.set("height", ll_or_null(jint_opt(jget(*image, "height"))));
            thumbnails.as_array().push_back(t);
        }
        Value entry = Value::object({});
        Value fmts = Value::array({});
        for (auto& f : formats) fmts.as_array().push_back(f);
        entry.set("formats", fmts);
        entry.set("subtitles", subtitles);
        entry.set("thumbnails", thumbnails);
        const Value* dur = get_binding_value("content_duration_seconds");
        entry.set("duration", ll_or_null(jint_opt(dur)));
        return {entry};
    };

    // videos: (status, quoted_status).extended_entities.media[type != photo]
    std::vector<Value> videos;
    // Python traverse (None, 'quoted_status') keeps the two media
    // lists separate for index selection: media[index-1] of the
    // status first, then media[index-1] of the quoted status.
    std::vector<Value> status_media, quoted_media;
    auto collect_media = [&](const Value& holder, std::vector<Value>& mine) {
        const Value* media = trav_path(holder, {"extended_entities", "media"});
        if (!media || !media->is_array()) return;
        for (const auto& m : media->as_array()) {
            if (!m.is_object()) continue;
            mine.push_back(m);
            auto type = jstr(m, "type");
            if (!type || *type != "photo") videos.push_back(m);
        }
    };
    collect_media(status, status_media);
    if (const Value* quoted = jget(status, "quoted_status");
        quoted && quoted->is_object())
        collect_media(*quoted, quoted_media);

    if (yes_playlist(ctx.params, twid, selected_index, Value(), "playlist",
                     "URL-specified video number", ctx.screen)) {
        std::vector<Value> selected;
        for (const auto& v : videos) selected.push_back(extract_from_video_info(v));
        const Value* card = jget(status, "card");
        if (card) {
            auto card_entries = extract_from_card_info(*card);
            selected.insert(selected.end(), card_entries.begin(), card_entries.end());
        }
        std::vector<Value> entries;
        for (auto& data : selected) {
            Value entry = merge_py(info, data);
            entry.set("display_id", Value(twid));
            entries.push_back(entry);
        }
        if (entries.empty()) {
            std::optional<std::string> expanded_url;
            if (const Value* urls = trav_path(status, {"entities", "urls"});
                urls && urls->is_array() && !urls->as_array().empty()) {
                if (auto u = jstr(urls->as_array()[0], "expanded_url"))
                    expanded_url = url_or_none(*u);
            }
            if (!expanded_url || *expanded_url == url) {
                raise_no_formats(ctx, "No video could be found in this tweet");
                return info;
            }
            Value extra = info.deep_copy();
            extra.set("display_id", Value(twid));
            return url_result(*expanded_url, std::nullopt, std::nullopt, std::nullopt,
                              false, extra);
        }
        entries[0].set("_old_archive_ids",
                       Value::array({Value(archive_id("Twitter", twid))}));
        if (entries.size() == 1) return entries[0];
        Value entries_arr = Value::array({});
        for (size_t i = 0; i < entries.size(); ++i) {
            auto t = jstr(entries[i], "title").value_or("");
            entries[i].set("title", Value(t + " #" + std::to_string(i + 1)));
            entries_arr.as_array().push_back(entries[i]);
        }
        return playlist_result(entries_arr, std::nullopt, std::nullopt, std::nullopt,
                               false, info);
    }

    // Single selected video/photo index.
    size_t index = static_cast<size_t>(std::stoll(selected_index.value_or("1")));
    const Value* desired_p = nullptr;
    if (index >= 1 && index <= status_media.size())
        desired_p = &status_media[index - 1];
    else if (index >= 1 && index <= quoted_media.size())
        desired_p = &quoted_media[index - 1];
    if (!desired_p)
        throw ExtractorError("Video #" + selected_index.value_or("") + " is unavailable",
                             true);
    Value desired = *desired_p;
    auto desired_type = jstr(desired, "type");
    if (!desired_type || *desired_type != "video")
        throw ExtractorError("Media #" + selected_index.value_or("") + " is not a video",
                             true);
    auto desired_id = jstr_or_num(desired, "id");
    for (size_t i = 0; i < videos.size(); ++i) {
        if (jstr_or_num(videos[i], "id") != desired_id) continue;
        if (i == 0)
            info.set("_old_archive_ids",
                     Value::array({Value(archive_id("Twitter", twid))}));
        if (videos.size() != 1) {
            auto t = jstr(info, "title").value_or("");
            info.set("title", Value(t + " #" + std::to_string(i + 1)));
        }
        break;
    }
    Value out = merge_py(info, extract_from_video_info(desired));
    out.set("display_id", Value(twid));
    return out;
IE_END

IE_CLASS(TwitterAmplifyIE, "TwitterAmplify",
         R"RE(https?://amp\.twimg\.com/v/(?P<id>[0-9a-f\-]{36}))RE")
    auto video_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, video_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto vmap_url = html_search_meta({"twitter:amplify:vmap"}, *webpage,
                                     std::string("vmap url"), nonfatal_opts(ctx));
    if (!vmap_url) throw RegexNotFoundError("Unable to extract vmap url");
    auto [formats, subs] = twitter_vmap_formats(ctx, vmap_url, video_id);
    (void)subs;
    Value thumbnails = Value::array({});
    auto thumbnail = html_search_meta({"twitter:image:src"}, *webpage,
                                      std::string("thumbnail"), nonfatal_opts(ctx));
    auto find_dimension = [&](const std::string& target) {
        auto w = html_search_meta({"twitter:" + target + ":width"}, *webpage,
                                  std::nullopt, nonfatal_opts(ctx));
        auto h = html_search_meta({"twitter:" + target + ":height"}, *webpage,
                                  std::nullopt, nonfatal_opts(ctx));
        return std::pair<std::optional<long long>, std::optional<long long>>{
            w ? int_or_none(Value(*w)) : std::nullopt,
            h ? int_or_none(Value(*h)) : std::nullopt};
    };
    if (thumbnail) {
        auto [w, h] = find_dimension("image");
        Value t = Value::object({});
        t.set("url", Value(*thumbnail));
        t.set("width", ll_or_null(w));
        t.set("height", ll_or_null(h));
        thumbnails.as_array().push_back(t);
    }
    auto [video_w, video_h] = find_dimension("player");
    if (!formats.empty()) {
        formats[0].set("width", ll_or_null(video_w));
        formats[0].set("height", ll_or_null(video_h));
    }
    // Python would IndexError on formats[0] when empty; here an empty
    // formats list is returned instead.
    Value out = Value::object({});
    out.set("id", Value(video_id));
    out.set("title", Value("Twitter Video"));
    Value fmts = Value::array({});
    for (auto& f : formats) fmts.as_array().push_back(f);
    out.set("formats", fmts);
    out.set("thumbnails", thumbnails);
    return out;
IE_END

IE_CLASS(TwitterBroadcastIE, "TwitterBroadcast",
         std::string(kTwitterBaseRegex) + R"RE(i/broadcasts/(?P<id>\w+))RE")
    auto [clean_url, smuggled] = unsmuggle_url(url, Value::object({}));
    auto display_id = match_id(clean_url).value_or("");
    Value graphql = twitter_call_graphql(
        ctx, "0THBwNgta8LrS-cno61adw/BroadcastQuery", display_id,
        Value::object({{"variables",
                        Value::object({{"id", Value(display_id)}})}}));
    const Value* broadcast_p = jget(graphql, "broadcast");
    Value broadcast = (broadcast_p && broadcast_p->is_object()) ? *broadcast_p
                                                                : Value::object({});
    auto broadcast_id = jstr(broadcast, "broadcast_id");
    static const std::map<std::string, std::string> kLiveStatus = {
        {"notstarted", "is_upcoming"}, {"prepublished", "is_upcoming"},
        {"running", "is_live"},        {"canceled", "was_live"},
        {"ended", "was_live"},         {"timedout", "was_live"}};
    std::optional<std::string> live_status;
    if (auto state = jstr(broadcast, "state")) {
        auto it = kLiveStatus.find(lower_str(*state));
        if (it != kLiveStatus.end()) live_status = it->second;
    }
    const Value* replay = jget(broadcast, "available_for_replay");
    if (!broadcast_id ||
        (live_status && *live_status == "was_live" && !(replay && replay->truthy())))
        throw ExtractorError("This broadcast is no longer available", true);
    std::optional<long long> release_timestamp;
    if (const Value* v = jget(broadcast, "scheduled_start_time"))
        release_timestamp = int_or_none(*v, 1000);
    if (live_status && *live_status == "is_upcoming") {
        std::string msg;
        if (release_timestamp) {
            // Python formats in local time; the port uses the process
            // local timezone the same way (strftime %Z).
            std::time_t tt = static_cast<std::time_t>(*release_timestamp);
            std::tm tmv{};
            localtime_r(&tt, &tmv);
            char buf[64];
            std::strftime(buf, sizeof(buf), "%Y-%m-%d %H:%M:%S %Z", &tmv);
            msg = std::string("This broadcast is scheduled to start at ") + buf;
        } else {
            msg = "This broadcast has not yet started";
        }
        raise_no_formats(ctx, msg);
        Value out = Value::object({});
        out.set("id", Value(*broadcast_id));
        out.set("live_status", str_or_null(live_status));
        out.set("release_timestamp", ll_or_null(release_timestamp));
        return out;
    }
    auto media_key = jstr(broadcast, "media_key");
    if (!media_key || media_key->empty())
        throw ExtractorError("Unable to extract media key");
    Value stream = twitter_call_api(ctx, "live_video_stream/status/" + *media_key,
                                    broadcast_id);
    std::optional<std::string> m3u8_url;
    if (const Value* source = jget(stream, "source"); source && source->is_object()) {
        auto u = jstr(*source, "noRedirectPlaybackUrl");
        if (!u) u = jstr(*source, "location");
        if (u) m3u8_url = url_or_none(*u);
    }
    if (m3u8_url && contains(*m3u8_url, "/live_video_stream/geoblocked/"))
        throw GeoRestrictedError(
            "This video is not available from your location due to geo restriction");
    M3u8Opts o;
    o.ext = "mp4";
    if (m3u8_url) o.m3u8_id = qs_last(*m3u8_url, "type");
    std::vector<Value> formats;
    if (m3u8_url) formats = ctx.m3u8_formats(*m3u8_url, broadcast_id, o);
    if (formats.size() == 1) {
        for (const char* key : {"height", "width"}) {
            const Value* cur = jget(formats[0], key);
            if (!cur || !cur->truthy()) {
                if (auto v = jint_opt(jget(broadcast, key)))
                    formats[0].set(key, Value(static_cast<double>(*v)));
            }
        }
    }
    Value out = Value::object({});
    out.set("id", Value(*broadcast_id));
    std::optional<std::string> smuggled_display;
    if (smuggled && smuggled->is_object()) smuggled_display = jstr(*smuggled, "display_id");
    out.set("display_id", Value(smuggled_display.value_or(display_id)));
    Value fmts = Value::array({});
    for (auto& f : formats) fmts.as_array().push_back(f);
    out.set("formats", fmts);
    out.set("live_status", str_or_null(live_status));
    out.set("release_timestamp", ll_or_null(release_timestamp));
    // user_results.result.core traverse (title/uploader/...)
    const Value* core = trav_path(broadcast, {"user_results", "result", "core"});
    if (core && core->is_object()) {
        std::optional<std::string> name;
        if (auto n = jstr(*core, "name")) name = clean_html(*n);
        if (name) {
            out.set("title", Value(name->empty() ? std::string("X Broadcast")
                                                 : *name + " - X Broadcast"));
            if (!name->empty()) out.set("uploader", Value(*name));
        }
        if (auto sn = jstr(*core, "screen_name"); sn && !sn->empty()) {
            out.set("uploader_id", Value(*sn));
            if (auto joined = urljoin("https://x.com/", *sn))
                out.set("uploader_url", Value(*joined));
        }
    }
    if (auto status_text = jstr(broadcast, "status")) {
        if (auto cleaned = clean_html(*status_text); cleaned && !cleaned->empty())
            out.set("title", Value(*cleaned));
    }
    if (auto v = jint_opt(jget(broadcast, "total_watching")))
        out.set("concurrent_view_count", Value(static_cast<double>(*v)));
    {
        Value thumbs = Value::array({});
        for (const char* key : {"image_url_small", "image_url_medium", "image_url"}) {
            if (auto u = jstr(broadcast, key)) {
                if (auto ok = url_or_none(*u))
                    thumbs.as_array().push_back(
                        Value::object({{"url", Value(*ok)}}));
            }
        }
        if (!thumbs.as_array().empty()) out.set("thumbnails", thumbs);
    }
    if (const Value* v = jget(broadcast, "start_time")) {
        if (auto ts = int_or_none(*v, 1000))
            out.set("timestamp", Value(static_cast<double>(*ts)));
    }
    if (auto v = jint_opt(jget(broadcast, "total_watched")))
        out.set("view_count", Value(static_cast<double>(*v)));
    return out;
IE_END

IE_CLASS(TwitterEventIE, "TwitterEvent",
         std::string(kTwitterBaseRegex) + R"RE(i/events/(?P<id>\d+))RE")
    auto event_id = match_id(url).value_or("");
    Value timeline = twitter_call_api(
        ctx, "live_event/1/" + event_id + "/timeline.json", event_id);
    const Value* objects_p = jget(timeline, "twitter_objects");
    Value objects = (objects_p && objects_p->is_object()) ? *objects_p
                                                          : Value::object({});
    std::vector<std::string> tweet_ids;
    if (const Value* tweets = jget(objects, "tweets");
        tweets && tweets->is_array()) {
        for (const auto& t : tweets->as_array()) {
            if (auto id = jstr(t, "id_str")) tweet_ids.push_back(*id);
        }
    }
    if (!tweet_ids.empty()) {
        std::optional<std::string> event_title;
        if (auto t = trav_str_path(objects, {"live_events", event_id, "title"}))
            event_title = clean_html(*t);
        Value entries = Value::array({});
        for (const auto& tweet_id : tweet_ids) {
            entries.as_array().push_back(url_result(
                "https://x.com/i/web/status/" + tweet_id, std::string("Twitter")));
        }
        return playlist_result(entries, event_id, event_title);
    }
    std::optional<std::string> broadcast_id;
    if (const Value* broadcasts = jget(objects, "broadcasts");
        broadcasts && broadcasts->is_array()) {
        for (const auto& b : broadcasts->as_array()) {
            auto id = jstr(b, "id");
            if (!id) id = jstr(b, "broadcast_id");
            if (id) { broadcast_id = id; break; }
        }
    }
    if (!broadcast_id) throw ExtractorError("Unable to extract broadcast ID");
    return url_result(smuggle_url("https://x.com/i/broadcasts/" + *broadcast_id,
                                  Value::object({{"display_id", Value(event_id)}})),
                      std::string("TwitterBroadcast"));
IE_END

IE_CLASS(TwitterSpacesIE, "TwitterSpaces",
         std::string(kTwitterBaseRegex) + R"RE(i/spaces/(?P<id>[0-9a-zA-Z]{13,}))RE")
    auto space_id = match_id(url).value_or("");
    Value query = Value::object({
        {"variables", Value::object({{"id", Value(space_id)},
                                     {"isMetatagsQuery", Value(true)},
                                     {"withDownvotePerspective", Value(false)},
                                     {"withReactionsMetadata", Value(false)},
                                     {"withReactionsPerspective", Value(false)},
                                     {"withReplays", Value(true)},
                                     {"withSuperFollowsUserFields", Value(true)},
                                     {"withSuperFollowsTweetFields", Value(true)}})},
        {"features", Value::object({
                         {"dont_mention_me_view_api_enabled", Value(true)},
                         {"interactive_text_enabled", Value(true)},
                         {"responsive_web_edit_tweet_api_enabled", Value(true)},
                         {"responsive_web_enhance_cards_enabled", Value(true)},
                         {"responsive_web_uc_gql_enabled", Value(true)},
                         {"spaces_2022_h2_clipping", Value(true)},
                         {"spaces_2022_h2_spaces_communities", Value(false)},
                         {"standardized_nudges_misinfo", Value(true)},
                         {"tweet_with_visibility_results_prefer_gql_limited_actions_policy_enabled", Value(false)},
                         {"vibe_api_enabled", Value(true)},
                     })},
    });
    Value data = twitter_call_graphql(ctx, "zm3JmUpYWDXIUsf_33-ZrA/AudioSpaceById",
                                      space_id, query);
    const Value* space_p = jget(data, "audioSpace");
    if (!space_p || !space_p->truthy())
        throw ExtractorError("Twitter Space not found", true);
    Value space_data = *space_p;
    const Value* metadata_p = jget(space_data, "metadata");
    Value metadata = (metadata_p && metadata_p->is_object()) ? *metadata_p
                                                             : Value::object({});
    static const std::map<std::string, std::string> kSpaceStatus = {
        {"notstarted", "is_upcoming"},
        {"ended", "was_live"},
        {"running", "is_live"},
        {"timedout", "post_live"}};
    std::optional<std::string> live_status;
    if (auto state = jstr(metadata, "state")) {
        auto it = kSpaceStatus.find(lower_str(*state));
        if (it != kSpaceStatus.end()) live_status = it->second;
    }
    bool is_live = live_status && *live_status == "is_live";
    std::vector<Value> formats;
    std::map<std::string, std::string> headers = {{"Referer", "https://twitter.com/"}};
    const Value* replay = jget(metadata, "is_space_available_for_replay");
    auto media_key = jstr(metadata, "media_key");
    if (live_status && *live_status == "is_upcoming") {
        raise_no_formats(ctx, "Twitter Space not started yet");
    } else if (!is_live && !(replay && replay->truthy())) {
        raise_no_formats(ctx, "Twitter Space ended and replay is disabled");
    } else if (media_key && !media_key->empty()) {
        Value stream = twitter_call_api(
            ctx, "live_video_stream/status/" + *media_key, media_key);
        std::optional<std::string> source;
        if (const Value* src = jget(stream, "source"); src && src->is_object()) {
            auto u = jstr(*src, "noRedirectPlaybackUrl");
            if (!u) u = jstr(*src, "location");
            if (u) source = url_or_none(*u);
        }
        bool is_audio_space = source && contains(*source, "audio-space");
        if (source) {
            M3u8Opts o;
            o.ext = is_audio_space ? "m4a" : "mp4";
            o.entry_protocol = is_audio_space ? "m3u8" : "m3u8_native";
            o.live = is_live;
            o.fatal = false;
            formats = extract_m3u8_formats(ctx.fetch, *source, media_key, o,
                                           std::nullopt, std::nullopt, headers, {},
                                           ctx.warn);
        }
        if (is_audio_space) {
            for (auto& fmt : formats) {
                fmt.set("vcodec", Value("none"));
                fmt.set("acodec", Value("aac"));
                if (!is_live) fmt.set("container", Value("m4a_dash"));
            }
        }
    }
    std::vector<std::string> participants;
    if (const Value* speakers = trav_path(space_data, {"participants", "speakers"});
        speakers && speakers->is_array()) {
        for (const auto& s : speakers->as_array()) {
            if (auto n = jstr(s, "display_name")) participants.push_back(*n);
        }
    }
    std::string participants_str;
    for (size_t i = 0; i < participants.size(); ++i) {
        if (i) participants_str += ", ";
        participants_str += participants[i];
    }
    if (participants_str.empty()) participants_str = "nobody yet";
    if (formats.empty() && live_status && *live_status == "post_live")
        raise_no_formats(ctx, "Twitter Space ended but not downloadable yet");
    Value out = Value::object({});
    out.set("id", Value(space_id));
    out.set("description", Value("Twitter Space participated by " + participants_str));
    Value fmts = Value::array({});
    for (auto& f : formats) fmts.as_array().push_back(f);
    out.set("formats", fmts);
    out.set("http_headers",
            Value::object({{"Referer", Value("https://twitter.com/")}}));
    out.set("live_status", str_or_null(live_status));
    if (auto t = jstr(metadata, "title")) out.set("title", Value(*t));
    {
        std::optional<long long> release;
        for (const char* key : {"started_at", "scheduled_start"}) {
            if (const Value* v = jget(metadata, key)) {
                release = int_or_none(*v, 1000);
                if (release) break;
            }
        }
        if (release) out.set("release_timestamp", Value(static_cast<double>(*release)));
    }
    if (const Value* v = jget(metadata, "created_at")) {
        if (auto ts = int_or_none(*v, 1000))
            out.set("timestamp", Value(static_cast<double>(*ts)));
    }
    if (const Value* creator = trav_path(metadata, {"creator_results", "result"});
        creator && creator->is_object()) {
        if (auto n = trav_str_path(*creator, {"core", "name"}))
            out.set("uploader", Value(*n));
        if (const Value* sn = trav_path(*creator, {"core", "screen_name"})) {
            if (auto s = str_or_none(*sn)) out.set("uploader_id", Value(*s));
        }
        if (auto img = trav_str_path(*creator, {"avatar", "image_url"})) {
            std::string replaced = replace_all(*img, "_normal", "_400x400");
            if (auto ok = url_or_none(replaced)) out.set("thumbnail", Value(*ok));
        }
    }
    return out;
IE_END

IE_CLASS(TwitterShortenerIE, "TwitterShortener",
         R"RE(https?://t\.co/(?P<id>[^?#]+)|tco:(?P<eid>[^?#]+))RE")
    auto named = match_valid_url(url).first;
    std::string shortcode;
    std::string request_url = url;
    if (auto it = named.find("eid"); it != named.end()) {
        shortcode = it->second;
        request_url = "https://t.co/" + shortcode;
    } else {
        shortcode = named["id"];
    }
    auto response = request_webpage(ctx.fetch, request_url, shortcode, std::nullopt,
                                    true, std::nullopt, {{"User-Agent", "curl"}});
    if (!response) throw ExtractorError("Unable to download webpage");
    std::string new_url = response->final_url;
    const std::string unsafe = "https://twitter.com/safety/unsafe_link_warning?unsafe_link=";
    if (starts_with(new_url, unsafe)) new_url = replace_all(new_url, unsafe, "");
    return url_result(new_url);
IE_END

}  // namespace

namespace {

// ---- theplatform.py (copy of group24's minimal port: SMIL + metadata) ----
std::string with_query_tp(const std::string& url, const std::string& query) {
    return with_query(url, query);
}
std::pair<std::vector<Value>, Value> theplatform_smil(ExtractContext& ctx,
                                                      const std::string& smil_url,
                                                      const std::string& video_id) {
    auto doc = download_xml_doc(ctx.fetch, with_query_tp(smil_url, "format=SMIL"),
                                video_id, true, false, ctx.shared_manifest_budget(), ctx.warn);
    if (!doc) throw ExtractorError("Unable to download SMIL data");
    const XmlNode& meta = doc->first;
    std::function<const XmlNode*(const XmlNode&)> find_ref =
        [&](const XmlNode& n) -> const XmlNode* {
        for (const auto& c : n.children) {
            if (c.tag == "ref" || c.tag == "{http://www.w3.org/2005/SMIL21/Language}ref")
                return &c;
            if (auto r = find_ref(c)) return r;
        }
        return nullptr;
    };
    if (const XmlNode* ref = find_ref(meta)) {
        std::function<const XmlNode*(const XmlNode&)> find_param =
            [&](const XmlNode& n) -> const XmlNode* {
            for (const auto& c : n.children) {
                if (c.tag == "param" ||
                    c.tag == "{http://www.w3.org/2005/SMIL21/Language}param") {
                    auto name = c.attr("name");
                    if (name && *name == "exception") return &c;
                }
                if (auto r = find_param(c)) return r;
            }
            return nullptr;
        };
        if (const XmlNode* exc = find_param(*ref)) {
            auto val = exc->attr("value");
            if (val && *val == "GeoLocationBlocked")
                throw GeoRestrictedError("Geo-restricted content");
            auto src = ref->attr("src");
            if (src && starts_with(*src,
                                   "http://link.theplatform.com/s/errorFiles/Unavailable.")) {
                auto abs_ = ref->attr("abstract");
                throw ExtractorError(abs_.value_or("Content unavailable"), true, "",
                                     video_id);
            }
        }
    }
    ManifestDeps deps = ctx.manifest_deps();
    ManifestOpts opts;
    opts.f4m_params = {{"g", "UXWGVKRWHFSP"}, {"hdcore", "3.0.3"}};
    return parse_smil_formats_and_subtitles(meta, smil_url, video_id, deps, opts);
}
std::optional<Value> theplatform_metadata(ExtractContext& ctx, const std::string& path,
                                          const std::string& video_id) {
    return download_json(ctx.fetch, "https://link.theplatform.com/s/" + path, video_id,
                         std::nullopt, true, std::nullopt, {},
                         {{"format", "preview"}}, nullptr, ctx.warn);
}
std::vector<std::string> split_keywords(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    for (size_t i = 0; i <= s.size(); ++i) {
        if (i == s.size() || s[i] == ';' || s[i] == ',') {
            std::string part = trim_ws(s.substr(start, i - start));
            if (!part.empty()) out.push_back(part);
            start = i + 1;
            while (start < s.size() && s[start] == ' ') ++start;
        }
    }
    return out;
}
Value parse_theplatform_metadata(const Value& tp) {
    Value info = Value::object({});
    if (!tp.is_object()) return info;
    auto set_str = [&](const std::string& key, const std::string& field) {
        if (auto v = jstr(tp, field)) info.set(key, Value(*v));
    };
    set_str("title", "title");
    set_str("episode", "title");
    set_str("description", "description");
    if (auto t = jstr(tp, "defaultThumbnailUrl")) {
        if (auto ok = url_or_none(*t)) info.set("thumbnail", Value(*ok));
    }
    if (auto d = float_or_none(jval_or_null(jget(tp, "duration")), 1000))
        info.set("duration", Value(*d));
    if (auto t = float_or_none(jval_or_null(jget(tp, "pubDate")), 1000))
        info.set("timestamp", Value(*t));
    set_str("uploader", "billingCode");
    if (auto a = jstr(tp, "author")) {
        if (!a->empty()) info.set("creators", Value::array({Value(*a)}));
    }
    if (const Value* cats = jget(tp, "categories");
        cats && cats->is_array()) {
        Value out = Value::array({});
        for (const auto& c : cats->as_array()) {
            if (!c.is_object()) continue;
            auto label = jstr(c, "label");
            if (label && *label != "category") continue;
            if (auto n = jstr(c, "name")) out.as_array().push_back(Value(*n));
        }
        if (!out.as_array().empty()) info.set("categories", out);
    }
    if (auto kw = jstr(tp, "keywords")) {
        Value tags = Value::array({});
        for (auto& p : split_keywords(*kw)) tags.as_array().push_back(Value(p));
        if (!tags.as_array().empty()) info.set("tags", tags);
    }
    if (const Value* ratings = jget(tp, "ratings");
        ratings && ratings->is_array()) {
        for (const auto& r : ratings->as_array()) {
            if (!r.is_object()) continue;
            if (auto al = parse_age_limit(jval_or_null(jget(r, "rating")))) {
                info.set("age_limit", Value(static_cast<double>(*al)));
                break;
            }
        }
    }
    auto site_field = [&](const std::vector<std::string>& fields) -> const Value* {
        for (const auto& kv : tp.as_object()) {
            for (const auto& f : fields) {
                if (kv.first.size() >= f.size() + 1 &&
                    kv.first.compare(kv.first.size() - f.size() - 1, f.size() + 1,
                                     "$" + f) == 0)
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
    if (const Value* v = site_field({"show", "seriesTitle", "seriesShortTitle"})) {
        if (v->is_string()) info.set("series", Value(v->as_string()));
        else if (v->is_array()) {
            for (const auto& e : v->as_array()) {
                if (e.is_string()) {
                    info.set("series", Value(e.as_string()));
                    break;
                }
            }
        }
    }
    if (const Value* v = site_field({"region"})) {
        if (v->is_string()) info.set("location", Value(v->as_string()));
    }
    if (const Value* v = site_field({"programmingType", "type"})) {
        if (v->is_string()) info.set("media_type", Value(v->as_string()));
    }
    if (const Value* chapters = jget(tp, "chapters");
        chapters && chapters->is_array()) {
        Value out = Value::array({});
        for (const auto& c : chapters->as_array()) {
            if (!c.is_object()) continue;
            Value e = Value::object({});
            if (auto s = float_or_none(jval_or_null(jget(c, "startTime")), 1000))
                e.set("start_time", Value(*s));
            if (auto en = float_or_none(jval_or_null(jget(c, "endTime")), 1000))
                e.set("end_time", Value(*en));
            out.as_array().push_back(e);
        }
        bool keep = out.as_array().size() > 1;
        if (!keep && !out.as_array().empty()) {
            const Value* en = jget(out.as_array()[0], "end_time");
            keep = en && !en->is_null();
        }
        if (keep) info.set("chapters", out);
    }
    Value subs = Value::object({});
    if (const Value* caps = jget(tp, "captions"); caps && caps->is_array()) {
        for (const auto& cap : caps->as_array()) {
            if (!cap.is_object()) continue;
            auto src = jstr(cap, "src");
            if (!src || !url_or_none(*src)) continue;
            std::string lang = jstr(cap, "lang").value_or("en");
            Value* arr = subs.find(lang);
            if (!arr) {
                subs.set(lang, Value::array({}));
                arr = subs.find(lang);
            }
            Value e = Value::object({{"url", Value(*src)}});
            if (auto mt = jstr(cap, "type")) {
                if (auto ext = mimetype2ext(*mt)) e.set("ext", Value(*ext));
            }
            arr->as_array().push_back(e);
        }
    }
    info.set("subtitles", subs);
    return info;
}

// ---- aenetworks.py ----
// Deviations: _THEPLATFORM_KEY/_THEPLATFORM_SECRET and the AdobePass
// software statements in _DOMAIN_MAP are not transcribed (placeholders
// are used for SMIL signing), and MVPD/AdobePass auth is not ported:
// behind-wall content raises login-required instead of attempting the
// AdobePass flow. The GraphQL request bodies are sent through the
// injected fetcher like Python's data= payloads.
const char* kAenBaseRegex =
    R"RE(https?://(?:(?:www|play|watch)\.)?(?P<domain>(?:history(?:vault)?|aetv|mylifetime|lifetimemovieclub)\.com|fyi\.tv)/)RE";
struct AenDomain {
    std::optional<std::string> requestor_id;
    std::string brand;
};
const std::map<std::string, AenDomain>& aen_domain_map() {
    static const std::map<std::string, AenDomain> kMap = {
        {"history.com", {"HISTORY", "history"}},
        {"aetv.com", {"AETV", "aetv"}},
        {"mylifetime.com", {"LIFETIME", "lifetime"}},
        {"fyi.tv", {"FYI", "fyi"}},
        {"lifetimemovieclub.com", {"LIFETIMEMOVIECLUB", "lmc"}},
        {"historyvault.com", {std::nullopt, "historyvault"}},
        {"biography.com", {std::nullopt, "biography"}},
    };
    return kMap;
}
std::string hex_encode(const std::string& s) {
    static const char* h = "0123456789abcdef";
    std::string out;
    for (unsigned char c : s) {
        out += h[c >> 4];
        out += h[c & 15];
    }
    return out;
}
std::string hmac_sha1_hex(const std::string& key, const std::string& msg) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    HMAC(EVP_sha1(), key.data(), static_cast<int>(key.size()),
         reinterpret_cast<const unsigned char*>(msg.data()), msg.size(), digest, &len);
    return hex_encode(std::string(reinterpret_cast<char*>(digest), len));
}
// ThePlatformIE._sign_url with placeholder key/secret (see above).
std::string theplatform_sign_url(const std::string& url) {
    const std::string sig_key = "PLACEHOLDER_THEPLATFORM_KEY";
    const std::string sig_secret = "PLACEHOLDER_THEPLATFORM_SECRET";
    std::string flags = "00";
    char exp_buf[32];
    std::snprintf(exp_buf, sizeof(exp_buf), "%llx",
                  static_cast<long long>(std::time(nullptr)) + 600);
    std::string expiration = exp_buf;
    SearchOpts o;
    o.fatal = false;
    auto rel = search_regex_group({R"RE(^https?://link\.theplatform\.com/s/([^?]+))RE"},
                                  url, "relative path", 1, o);
    std::string relative_path = (rel && rel->is_string()) ? rel->as_string() : "";
    // clear_text = bytes.fromhex(flags + expiration + hex(relative_path))
    std::string hex_text = flags + expiration + hex_encode(relative_path);
    std::string clear_text;
    for (size_t i = 0; i + 1 < hex_text.size(); i += 2) {
        clear_text += static_cast<char>(
            std::stoi(hex_text.substr(i, 2), nullptr, 16));
    }
    std::string checksum = hmac_sha1_hex(sig_key, clear_text);
    std::string sig = flags + expiration + checksum + hex_encode(sig_secret);
    return url + "&sig=" + sig;
}
// AENetworksBaseIE._extract_aen_smil
Value aen_extract_smil(ExtractContext& ctx, const std::string& smil_url,
                       const std::string& video_id,
                       const std::optional<std::string>& auth = std::nullopt) {
    std::map<std::string, std::string> query = {
        {"mbr", "true"}, {"formats", "M3U+none,MPEG-DASH+none,MPEG4,MP3"}};
    if (auth) query["auth"] = *auth;
    std::vector<std::map<std::string, std::string>> tp_queries = {
        {{"assetTypes", "high_video_ak"}, {"switch", "hls_high_ak"}},
        {{"assetTypes", "high_video_s3"}},
        {{"assetTypes", "high_video_s3"}, {"switch", "hls_high_fastly"}},
    };
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    std::optional<std::string> last_error;
    bool last_expected = false;
    for (auto q : tp_queries) {
        for (const auto& kv : query) q[kv.first] = kv.second;
        std::string m_url = theplatform_sign_url(update_query(smil_url, q));
        try {
            auto [tp_formats, tp_subtitles] = theplatform_smil(ctx, m_url, video_id);
            formats.insert(formats.end(), tp_formats.begin(), tp_formats.end());
            merge_subs_into(subtitles, tp_subtitles);
        } catch (const GeoRestrictedError&) {
            throw;
        } catch (const ExtractorError& e) {
            last_error = e.what();
            last_expected = e.expected;
            continue;
        }
    }
    if (last_error && formats.empty())
        throw ExtractorError(*last_error, last_expected);
    Value out = Value::object({});
    out.set("id", Value(video_id));
    Value fmts = Value::array({});
    for (auto& f : formats) fmts.as_array().push_back(f);
    out.set("formats", fmts);
    out.set("subtitles", subtitles);
    return out;
}
const char* kAenGraphqlQuery = R"GQL(
        query getUserVideo($videoId: ID!) {
            video(id: $videoId) {
                title
                publicUrl
                programId
                tvSeasonNumber
                tvSeasonEpisodeNumber
                series {
                    title
                }
            }
        })GQL";
// AENetworksBaseIE._extract_aetn_info
Value aen_extract_info(ExtractContext& ctx, const std::string& domain,
                       const std::string& filter_key, const std::string& filter_value,
                       const std::string& url,
                       const std::string& ie_key = "AENetworks") {
    auto it = aen_domain_map().find(domain);
    if (it == aen_domain_map().end())
        throw ExtractorError("Unknown A+E domain: " + domain);
    const AenDomain& domain_info = it->second;
    std::string graphql_video_id;
    if (filter_key == "canonical") {
        auto webpage = ctx.webpage(url, filter_value);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        auto found = rx_group_opt(
            ctx, {R"RE(<meta\b[^>]+\bcontent="[^"]*\btpid/(\d+)")RE"}, *webpage, "id");
        if (found) {
            graphql_video_id = *found;
        } else {
            auto meta = html_search_meta({"videoId"}, *webpage,
                                         std::string("GraphQL video ID"),
                                         nonfatal_opts(ctx));
            if (!meta)
                throw RegexNotFoundError("Unable to extract GraphQL video ID");
            graphql_video_id = *meta;
        }
    } else {
        graphql_video_id = filter_value;
    }
    Value body = Value::object({
        {"operationName", Value("getUserVideo")},
        {"variables", Value::object({{"videoId", Value(graphql_video_id)}})},
        {"query", Value(kAenGraphqlQuery)},
    });
    auto result_opt = download_json(
        ctx.fetch, "https://yoga.appsvcs.aetnd.com/", graphql_video_id, std::nullopt,
        true, body.dump(), {{"Content-Type", "application/json"}},
        {{"brand", domain_info.brand}, {"mode", "live"}, {"platform", "web"}},
        nullptr, ctx.warn);
    if (!result_opt) throw ExtractorError("Unable to download GraphQL JSON");
    const Value* video_p = trav_path(*result_opt, {"data", "video"});
    Value result = (video_p && video_p->is_object()) ? *video_p : Value::object({});
    std::optional<std::string> media_url;
    if (auto u = jstr(result, "publicUrl")) media_url = url_or_none(*u);
    if (!media_url) {
        throw ExtractorError("Show not found in A&E feed (too new?)", true, "",
                             remove_start(filter_value, "/"));
    }
    auto title = jstr(result, "title");
    auto video_id = jstr_or_num(result, "programId").value_or("");
    auto tp_path = rx_group_opt(
        ctx, {R"RE(https?://link\.theplatform\.com/s/([^?]+))RE"}, *media_url,
        "theplatform_path");
    if (!tp_path) throw RegexNotFoundError("Unable to extract theplatform_path");
    auto theplatform_metadata_value = theplatform_metadata(ctx, *tp_path, video_id);
    if (!theplatform_metadata_value)
        throw ExtractorError("Unable to download ThePlatform metadata");
    Value info = parse_theplatform_metadata(*theplatform_metadata_value);
    const Value* behind_wall = jget(*theplatform_metadata_value, "AETN$isBehindWall");
    if (behind_wall && behind_wall->truthy()) {
        // MVPD/AdobePass auth is not ported (see header comment).
        (void)domain_info.requestor_id;
        raise_login_required(
            "This content requires a valid, unexpired auth token (MVPD auth is "
            "not ported)");
    }
    info = merge_py(info, aen_extract_smil(ctx, *media_url, video_id));
    // info.update({...}) — traverse_obj dict omits missing values, but
    // title/display_id/_old_archive_ids are always set.
    info.set("title", str_or_null(title));
    info.set("display_id", Value(graphql_video_id));
    info.set("_old_archive_ids",
             Value::array({Value(archive_id(ie_key, graphql_video_id))}));
    if (auto series = trav_str_path(result, {"series", "title"}))
        info.set("series", Value(*series));
    if (auto n = jint_opt(jget(result, "tvSeasonNumber")))
        info.set("season_number", Value(static_cast<double>(*n)));
    if (auto n = jint_opt(jget(result, "tvSeasonEpisodeNumber")))
        info.set("episode_number", Value(static_cast<double>(*n)));
    return info;
}

IE_CLASS(AENetworksIE, "AENetworks",
         std::string(kAenBaseRegex) +
             R"RE((?P<id>shows/[^/?#]+/season-\d+/episode-\d+|(?P<type>movie|special)s/[^/?#]+(?P<extra>/[^/?#]+)?|(?:shows/[^/?#]+/)?videos/[^/?#]+))RE")
    auto named = match_valid_url(url).first;
    std::string domain = named["domain"];
    std::string canonical = named["id"];
    std::optional<std::string> url_type, extra;
    if (auto i = named.find("type"); i != named.end()) url_type = i->second;
    if (auto i = named.find("extra"); i != named.end()) extra = i->second;
    if (url_type && (*url_type == "movie" || *url_type == "special") && !extra)
        canonical += "/full-" + *url_type;
    return aen_extract_info(ctx, domain, "canonical", "/" + canonical, url);
IE_END

// AENetworksListBaseIE._real_extract (collection/show variants)
Value aen_extract_list(ExtractContext& ctx, const std::string& domain,
                       const std::string& slug, const std::string& resource,
                       const std::string& fields, const std::string& items_key,
                       const std::string& title_key,
                       const std::optional<std::string>& description_key,
                       bool doc_nested) {
    auto it = aen_domain_map().find(domain);
    if (it == aen_domain_map().end())
        throw ExtractorError("Unknown A+E domain: " + domain);
    std::string query_text = "{\n  " + resource + "(slug: \"" + slug + "\") {\n    " +
                             fields + "\n  }\n}";
    Value body = Value::object({{"query", Value(query_text)}});
    auto result = download_json(
        ctx.fetch, "https://yoga.appsvcs.aetnd.com/graphql", slug, std::nullopt, true,
        body.dump(), {{"Content-Type", "application/json"}},
        {{"brand", it->second.brand}}, nullptr, ctx.warn);
    if (!result) throw ExtractorError("Unable to download GraphQL JSON");
    const Value* playlist_p = trav_path(*result, {"data", resource});
    Value playlist = (playlist_p && playlist_p->is_object()) ? *playlist_p
                                                             : Value::object({});
    std::string base_url = "https://watch." + domain;
    Value entries = Value::array({});
    if (const Value* items = jget(playlist, items_key);
        items && items->is_array()) {
        for (const auto& item : items->as_array()) {
            Value doc = item;
            if (doc_nested) {
                const Value* d = jget(item, "doc");
                doc = (d && d->is_object()) ? *d : Value::object({});
            }
            auto canonical = jstr(doc, "canonical");
            if (!canonical || canonical->empty()) continue;
            entries.as_array().push_back(url_result(
                base_url + *canonical, std::string("AENetworks"),
                jstr_or_num(doc, "id")));
        }
    }
    std::optional<std::string> description;
    if (description_key) description = jstr(playlist, *description_key);
    return playlist_result(entries, jstr_or_num(playlist, "id"),
                           jstr(playlist, title_key), description);
}

IE_CLASS(AENetworksCollectionIE, "AENetworksCollection",
         std::string(kAenBaseRegex) +
             R"RE((?:[^/]+/)*(?:list|collections)/(?P<id>[^/?#&]+)/?(?:[?#&]|$))RE")
    auto named = match_valid_url(url).first;
    return aen_extract_list(
        ctx, named["domain"], named["id"], "list",
        "id\n    display_title\n    items {\n      ... on ListVideoItem {\n"
        "        doc {\n          canonical\n          id\n        }\n      }\n    }",
        "items", "display_title", std::nullopt, true);
IE_END

IE_CLASS(AENetworksShowIE, "AENetworksShow",
         std::string(kAenBaseRegex) + R"RE(shows/(?P<id>[^/?#&]+)/?(?:[?#&]|$))RE")
    auto named = match_valid_url(url).first;
    return aen_extract_list(
        ctx, named["domain"], named["id"], "series",
        "description\n    id\n    title\n    episodes {\n      canonical\n"
        "      id\n    }",
        "episodes", "title", std::string("description"), false);
IE_END

IE_CLASS(HistoryTopicIE, "HistoryTopic",
         R"RE(https?://(?:www\.)?history\.com/topics/[^/]+/(?P<id>[\w+-]+?)-video)RE")
    auto display_id = match_id(url).value_or("");
    return url_result("http://www.history.com/videos/" + display_id,
                      std::string("AENetworks"));
IE_END

IE_CLASS(HistoryPlayerIE, "HistoryPlayer",
         R"RE(https?://(?:www\.)?(?P<domain>(?:history|biography)\.com)/player/(?P<id>\d+))RE")
    auto named = match_valid_url(url).first;
    return aen_extract_info(ctx, named["domain"], "id", named["id"], url,
                            "HistoryPlayer");
IE_END

IE_CLASS(BiographyIE, "Biography",
         R"RE(https?://(?:www\.)?biography\.com/video/(?P<id>[^/?#&]+))RE")
    auto display_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto player_url = rx_group_opt(
        ctx,
        {R"RE(<phoenix-iframe[^>]+src="(https?://(?:www\.)?(?:history|biography)\.com/player/\d+))RE"},
        *webpage, "player URL");
    if (!player_url) throw RegexNotFoundError("Unable to extract player URL");
    return url_result(*player_url, std::string("HistoryPlayer"));
IE_END

}  // namespace

namespace {

// ---- bbc.py ----
// Deviations: BBC login (_perform_login, netrc) is not ported; there is
// no cookie/credential store. The fetcher carries no HTTP status, so
// expected_status=(403, 404) on the media selector and the 404-only
// playlist.json -> legacy fallback / 500-only playlist.sxml retry are
// approximated: a failed fetch is treated the same regardless of
// status. BBCIE.suitable's exclusion of the more specific BBC
// extractors cannot override the non-virtual InfoExtractor::suitable;
// instead registration order puts the specific extractors first, so
// dispatch matches even though BBC::suitable() alone returns true for
// excluded URLs. Likewise BBCCoUk's _VALID_URL negative lookaheads
// ((?!articles/) and the trailing episodes/broadcasts/clips exclusion)
// cannot be expressed in std::regex (PyRegex throws on lookaround), so
// they are dropped and the more specific BBC extractors are registered
// before BBCCoUk; the articles/ case cannot match anyway because the
// id charset excludes a leading 'a'. OnDemandPagedList entries are
// fetched eagerly.
const char* kBbcIdRegex = R"RE((?:[pbml][\da-z]{7}|w[\da-z]{7,14}))RE";
const char* kBbcEmpNs = "http://bbc.co.uk/2008/emp/playlist";

struct BbcMediaSelectionError {
    std::string id;
};
struct BbcPlaylistInfo {
    std::optional<std::string> programme_id;
    std::optional<std::string> title;
    std::optional<std::string> description;
    std::optional<long long> duration;
    std::vector<Value> formats;
    Value subtitles = Value::object({});
};

std::vector<std::string> bbc_extract_asx(ExtractContext& ctx, const Value& connection,
                                         const std::optional<std::string>& programme_id) {
    auto href = jstr(connection, "href");
    if (!href) return {};
    auto doc = download_xml_doc(ctx.fetch, *href, programme_id, true, false, ctx.shared_manifest_budget(), ctx.warn);
    if (!doc) throw ExtractorError("Unable to download ASX playlist");
    std::vector<std::string> out;
    for (const XmlNode* ref : doc->first.findall_path("./Entry/ref")) {
        if (auto h = ref->attr("href")) out.push_back(*h);
    }
    return out;
}
// BBCCoUkIE._get_subtitles, gated like extract_subtitles.
Value bbc_get_subtitles(ExtractContext& ctx, const Value& media,
                        const std::optional<std::string>& programme_id) {
    if (!param_truthy(ctx, "writesubtitles") && !param_truthy(ctx, "listsubtitles"))
        return Value::object({});
    const Value* connections = jget(media, "connection");
    if (!connections || !connections->is_array()) return Value::object({});
    for (const auto& connection : connections->as_array()) {
        auto href = jstr(connection, "href");
        if (!href || !url_or_none(*href)) continue;
        auto captions = download_xml_doc(ctx.fetch, *href, programme_id, false, false, ctx.shared_manifest_budget(), ctx.warn);
        if (!captions) continue;
        return Value::object({{"en", Value::array({Value::object(
                                          {{"url", Value(*href)},
                                           {"ext", Value("ttml")}})})}});
    }
    return Value::object({});
}
// BBCCoUkIE._process_media_selector. Subtitles are nullopt when no
// captions media was seen (Python: None).
std::pair<std::vector<Value>, std::optional<Value>> bbc_process_media_selector(
    ExtractContext& ctx, const Value& media_selection,
    const std::optional<std::string>& programme_id) {
    if (auto error = jstr(media_selection, "result"); error && !error->empty())
        throw BbcMediaSelectionError{*error};
    std::vector<Value> formats;
    std::optional<Value> subtitles;
    std::vector<std::string> urls;
    const Value* medias = jget(media_selection, "media");
    if (!medias || !medias->is_array()) return {formats, subtitles};
    for (const auto& media : medias->as_array()) {
        if (!media.is_object()) continue;
        auto kind = jstr(media, "kind");
        if (kind && (*kind == "video" || *kind == "audio")) {
            auto bitrate = jint_opt(jget(media, "bitrate"));
            auto encoding = jstr(media, "encoding");
            auto width = jint_opt(jget(media, "width"));
            auto height = jint_opt(jget(media, "height"));
            auto file_size = jint_opt(jget(media, "media_file_size"));
            const Value* connections = jget(media, "connection");
            if (!connections || !connections->is_array()) continue;
            for (const auto& connection : connections->as_array()) {
                auto href = jstr(connection, "href");
                if (href && std::find(urls.begin(), urls.end(), *href) != urls.end())
                    continue;
                if (href) urls.push_back(*href);
                auto conn_kind = jstr(connection, "kind");
                auto protocol = jstr(connection, "protocol");
                auto supplier = jstr(connection, "supplier");
                auto transfer_format = jstr(connection, "transferFormat");
                std::optional<std::string> format_id = supplier;
                if (!format_id) format_id = conn_kind;
                if (!format_id) format_id = protocol;
                if (supplier && *supplier == "asx") {
                    auto refs = bbc_extract_asx(ctx, connection, programme_id);
                    for (size_t i = 0; i < refs.size(); ++i) {
                        Value f = Value::object({});
                        f.set("url", Value(refs[i]));
                        f.set("format_id",
                              Value("ref" + std::to_string(i) + "_" +
                                    format_id.value_or("")));
                        formats.push_back(f);
                    }
                } else if (transfer_format && *transfer_format == "dash") {
                    if (!href) continue;
                    ManifestOpts o;
                    o.mpd_id = format_id;
                    o.fatal = false;
                    auto fmts = ctx.mpd_formats(*href, programme_id, o);
                    formats.insert(formats.end(), fmts.begin(), fmts.end());
                } else if (transfer_format && *transfer_format == "hls") {
                    if (!href) continue;
                    M3u8Opts o;
                    o.ext = "mp4";
                    o.entry_protocol = "m3u8_native";
                    o.m3u8_id = format_id;
                    o.fatal = false;
                    auto fmts = ctx.m3u8_formats(*href, programme_id, o);
                    formats.insert(formats.end(), fmts.begin(), fmts.end());
                } else if (transfer_format && *transfer_format == "hds") {
                    if (!href) continue;
                    ManifestOpts o;
                    o.f4m_id = format_id;
                    o.fatal = false;
                    auto fmts = ctx.f4m_formats(*href, programme_id, o);
                    formats.insert(formats.end(), fmts.begin(), fmts.end());
                } else {
                    if (!supplier && bitrate && format_id)
                        format_id = *format_id + "-" + std::to_string(*bitrate);
                    Value fmt = Value::object({});
                    fmt.set("format_id", str_or_null(format_id));
                    fmt.set("filesize", ll_or_null(file_size));
                    if (*kind == "video") {
                        fmt.set("width", ll_or_null(width));
                        fmt.set("height", ll_or_null(height));
                        fmt.set("tbr", ll_or_null(bitrate));
                        fmt.set("vcodec", str_or_null(encoding));
                    } else {
                        fmt.set("abr", ll_or_null(bitrate));
                        fmt.set("acodec", str_or_null(encoding));
                        fmt.set("vcodec", Value("none"));
                    }
                    if (protocol && (*protocol == "http" || *protocol == "https")) {
                        fmt.set("url", str_or_null(href));
                    } else if (protocol && *protocol == "rtmp") {
                        auto application =
                            jstr(connection, "application").value_or("ondemand");
                        auto auth_string = jstr(connection, "authString");
                        auto identifier = jstr(connection, "identifier");
                        auto server = jstr(connection, "server");
                        fmt.set("url", Value(*protocol + "://" + server.value_or("") +
                                             "/" + application + "?" +
                                             auth_string.value_or("")));
                        fmt.set("play_path", str_or_null(identifier));
                        fmt.set("app",
                                Value(application + "?" + auth_string.value_or("")));
                        fmt.set("page_url", Value("http://www.bbc.co.uk"));
                        fmt.set("player_url",
                                Value("http://www.bbc.co.uk/emp/releases/iplayer/"
                                      "revisions/617463_618125_4/617463_618125_4_emp.swf"));
                        fmt.set("rtmp_live", Value(false));
                        fmt.set("ext", Value("flv"));
                    } else {
                        continue;
                    }
                    formats.push_back(fmt);
                }
            }
        } else if (kind && *kind == "captions") {
            subtitles = bbc_get_subtitles(ctx, media, programme_id);
        }
    }
    return {formats, subtitles};
}
// BBCCoUkIE._download_media_selector
std::pair<std::vector<Value>, Value> bbc_download_media_selector(
    ExtractContext& ctx, const std::optional<std::string>& programme_id,
    const std::vector<std::string>& media_sets, const std::string& ie_name) {
    std::optional<BbcMediaSelectionError> last_exception;
    std::vector<Value> formats;
    Value subtitles = Value::object({});
    for (const auto& media_set : media_sets) {
        std::string url = "https://open.live.bbc.co.uk/mediaselector/6/select/"
                          "version/2.0/mediaset/" +
                          media_set + "/vpid/" + programme_id.value_or("");
        try {
            auto media_selection = ctx.json(url, programme_id);
            if (!media_selection)
                throw ExtractorError("Unable to download media selection JSON");
            auto [fmts, subs] =
                bbc_process_media_selector(ctx, *media_selection, programme_id);
            formats.insert(formats.end(), fmts.begin(), fmts.end());
            if (subs) merge_subs_into(subtitles, *subs);
        } catch (const BbcMediaSelectionError& e) {
            if (e.id == "notukerror" || e.id == "geolocation" ||
                e.id == "selectionunavailable") {
                last_exception = e;
                continue;
            }
            throw ExtractorError(ie_name + " returned error: " + e.id, true);
        }
    }
    if (last_exception) {
        if (!formats.empty() || subtitles.truthy()) {
            if (ctx.warn)
                ctx.warn(ie_name + " returned error: " + last_exception->id);
        } else {
            throw ExtractorError(ie_name + " returned error: " + last_exception->id,
                                 true);
        }
    }
    return {formats, subtitles};
}
BbcPlaylistInfo bbc_extract_from_legacy_playlist(ExtractContext& ctx,
                                                 const XmlNode& playlist,
                                                 const std::string& playlist_id,
                                                 const std::vector<std::string>& media_sets,
                                                 const std::string& ie_name);
BbcPlaylistInfo bbc_process_legacy_playlist_url(
    ExtractContext& ctx, const std::string& url, const std::string& display_id,
    const std::vector<std::string>& media_sets, const std::string& ie_name) {
    auto doc = download_xml_doc(ctx.fetch, url, display_id, true, false, ctx.shared_manifest_budget(), ctx.warn);
    if (!doc) throw ExtractorError("Unable to download legacy playlist XML");
    return bbc_extract_from_legacy_playlist(ctx, doc->first, display_id, media_sets,
                                            ie_name);
}
BbcPlaylistInfo bbc_extract_from_legacy_playlist(ExtractContext& ctx,
                                                 const XmlNode& playlist,
                                                 const std::string& playlist_id,
                                                 const std::vector<std::string>& media_sets,
                                                 const std::string& ie_name) {
    std::string ns = std::string("{") + kBbcEmpNs + "}";
    if (const XmlNode* no_items = playlist.find_child(ns + "noItems")) {
        auto reason = no_items->attr("reason");
        std::string msg;
        if (reason && *reason == "preAvailability")
            msg = "Episode " + playlist_id + " is not yet available";
        else if (reason && *reason == "postAvailability")
            msg = "Episode " + playlist_id + " is no longer available";
        else if (reason && *reason == "noMedia")
            msg = "Episode " + playlist_id + " is not currently available";
        else
            msg = "Episode " + playlist_id + " is not available: " + reason.value_or("");
        throw ExtractorError(msg, true);
    }
    BbcPlaylistInfo info;
    bool found = false;
    for (const XmlNode* item : playlist.find_children(ns + "item")) {
        auto kind = item->attr("kind");
        if (!kind || (*kind != "programme" && *kind != "radioProgramme")) continue;
        found = true;
        const XmlNode* title_el = playlist.find_child(ns + "title");
        info.title = title_el ? std::optional<std::string>(title_el->text_before)
                              : std::nullopt;
        const XmlNode* desc_el = playlist.find_child(ns + "summary");
        info.description = desc_el ? std::optional<std::string>(desc_el->text_before)
                                   : std::nullopt;
        auto get_from_attributes = [](const XmlNode& node)
            -> std::optional<std::string> {
            for (const char* p : {"identifier", "group"}) {
                auto value = node.attr(p);
                if (value) {
                    SearchOpts o;
                    o.fatal = false;
                    auto m = search_regex_group({R"RE(^[pb][\da-z]{7}$)RE"}, *value,
                                                "programme id", 0, o);
                    if (m && m->is_string()) return value;
                }
            }
            return std::nullopt;
        };
        std::optional<std::string> programme_id = get_from_attributes(*item);
        if (!programme_id) {
            if (const XmlNode* mediator = item->find_child(ns + "mediator"))
                programme_id = get_from_attributes(*mediator);
        }
        info.duration = item->attr("duration")
                            ? int_or_none(Value(*item->attr("duration")))
                            : std::nullopt;
        if (programme_id) {
            auto [formats, subtitles] =
                bbc_download_media_selector(ctx, programme_id, media_sets, ie_name);
            info.formats = formats;
            info.subtitles = subtitles;
            info.programme_id = programme_id;
        } else {
            // Python passes the XML item element as media_selection;
            // .get('media')/.get('result') read attributes, so this
            // yields no formats unless a result attribute is present.
            if (auto result = item->attr("result"); result && !result->empty())
                throw ExtractorError(ie_name + " returned error: " + *result, true);
            info.formats = {};
            info.subtitles = Value();
            info.programme_id = playlist_id;
        }
    }
    if (!found) throw ExtractorError("No programme item in legacy playlist");
    return info;
}
// BBCCoUkIE._download_playlist
BbcPlaylistInfo bbc_download_playlist(ExtractContext& ctx,
                                      const std::string& playlist_id,
                                      const std::vector<std::string>& media_sets,
                                      const std::string& ie_name) {
    try {
        auto playlist = ctx.json(
            "http://www.bbc.co.uk/programmes/" + playlist_id + "/playlist.json",
            playlist_id);
        if (!playlist) throw ExtractorError("Unable to download playlist JSON");
        BbcPlaylistInfo info;
        const Value* versions = jget(*playlist, "allAvailableVersions");
        if (versions && versions->is_array()) {
            for (const auto& version : versions->as_array()) {
                const Value* smp = jget(version, "smpConfig");
                if (!smp || !smp->is_object()) continue;
                info.title = jstr(*smp, "title");
                info.description = jstr(*smp, "summary");
                const Value* items = jget(*smp, "items");
                if (!items || !items->is_array()) continue;
                for (const auto& item : items->as_array()) {
                    auto kind = jstr(item, "kind");
                    if (!kind || (*kind != "programme" && *kind != "radioProgramme"))
                        continue;
                    info.programme_id = jstr(item, "vpid");
                    info.duration = jint_opt(jget(item, "duration"));
                    auto [version_formats, version_subtitles] =
                        bbc_download_media_selector(ctx, info.programme_id, media_sets,
                                                    ie_name);
                    std::vector<std::string> types;
                    if (const Value* t = jget(version, "types");
                        t && t->is_array()) {
                        for (const auto& x : t->as_array()) {
                            if (x.is_string()) types.push_back(x.as_string());
                        }
                    }
                    std::string note;
                    for (size_t i = 0; i < types.size(); ++i) {
                        if (i) note += ", ";
                        note += types[i];
                    }
                    bool audio_described = false;
                    for (const auto& t : types) {
                        if (contains(t, "AudioDescribed")) audio_described = true;
                    }
                    for (auto& f : version_formats) {
                        f.set("format_note", Value(note));
                        if (audio_described)
                            f.set("language_preference", Value(-10));
                    }
                    info.formats.insert(info.formats.end(), version_formats.begin(),
                                        version_formats.end());
                    merge_subs_into(info.subtitles, version_subtitles);
                }
            }
        }
        return info;
    } catch (const ExtractorError&) {
        // Python only falls back on HTTP 404; the fetcher has no
        // status, so any download failure falls back (see header).
    }
    return bbc_process_legacy_playlist_url(
        ctx, "http://www.bbc.co.uk/iplayer/playlist/" + playlist_id, playlist_id,
        media_sets, ie_name);
}
Value bbc_playlist_info_to_value(const BbcPlaylistInfo& info) {
    Value out = Value::object({});
    out.set("id", str_or_null(info.programme_id));
    out.set("title", str_or_null(info.title));
    out.set("description", str_or_null(info.description));
    out.set("duration", ll_or_null(info.duration));
    Value fmts = Value::array({});
    for (const auto& f : info.formats) fmts.as_array().push_back(f);
    out.set("formats", fmts);
    out.set("subtitles", info.subtitles);
    return out;
}

IE_CLASS(BBCCoUkIE, "BBCCoUk",
         std::string(R"RE(https?://(?:www\.)?bbc\.co\.uk/(?:programmes/|iplayer(?:/[^/]+)?/(?:episode/|playlist/)|music/(?:clips|audiovideo/popular)[/#]|radio/player/|events/[^/]+/play/[^/]+/)(?P<id>)RE") +
             kBbcIdRegex + R"RE())RE")
    auto group_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, group_id);
    if (!webpage) throw ExtractorError("Unable to download video page");
    auto error = rx_group_opt(
        ctx,
        {R"RE(<div\b[^>]+\bclass=["'](?:smp|playout)__message delta["'][^>]*>\s*([^<]+?)\s*<)RE"},
        *webpage, "error");
    if (error) throw ExtractorError(*error, true);
    std::optional<std::string> programme_id;
    std::optional<long long> duration;
    auto tviplayer = rx_group_opt(
        ctx, {R"RE(mediator\.bind\(({.+?})\s*,\s*document\.getElementById)RE"},
        *webpage, "player");
    if (tviplayer) {
        if (auto player_json = parse_json_opt(ctx, *tviplayer, group_id)) {
            const Value* player = jget(*player_json, "player");
            if (player && player->is_object()) {
                duration = jint_opt(jget(*player, "duration"));
                programme_id = jstr(*player, "vpid");
            }
        }
    }
    if (!programme_id) {
        programme_id = rx_group_opt(
            ctx, {std::string(R"RE("vpid"\s*:\s*")RE") + "(" + kBbcIdRegex + ")\""},
            *webpage, "vpid");
    }
    const std::vector<std::string> media_sets = {"iptv-all", "pc"};
    if (programme_id) {
        auto [formats, subtitles] =
            bbc_download_media_selector(ctx, programme_id, media_sets, "bbc.co.uk");
        auto title = og_search_title(*webpage, nonfatal_opts(ctx));
        if (!title) {
            title = html_rx_opt(
                ctx,
                {R"RE(<h2[^>]+id="parent-title"[^>]*>(.+?)</h2>)RE",
                 R"RE(<div[^>]+class="info"[^>]*>\s*<h1>(.+?)</h1>)RE"},
                *webpage, "title");
            if (!title) throw RegexNotFoundError("Unable to extract title");
        }
        auto description = rx_opt(
            ctx,
            {R"RE(<p class="[^"]*medium-description[^"]*">([^<]+)</p>)RE",
             R"RE(<div[^>]+class="info_+synopsis"[^>]*>([^<]+)</div>)RE"},
            *webpage, "description");
        if (!description) {
            description = html_search_meta({"description"}, *webpage, std::nullopt,
                                           nonfatal_opts(ctx));
            if (!description)
                throw RegexNotFoundError("Unable to extract description");
        }
        Value out = Value::object({});
        out.set("id", Value(*programme_id));
        out.set("title", str_or_null(title));
        out.set("description", str_or_null(description));
        out.set("thumbnail",
                str_or_null(og_search_thumbnail(*webpage, nonfatal_opts(ctx))));
        out.set("duration", ll_or_null(duration));
        Value fmts = Value::array({});
        for (auto& f : formats) fmts.as_array().push_back(f);
        out.set("formats", fmts);
        out.set("subtitles", subtitles);
        return out;
    }
    BbcPlaylistInfo info =
        bbc_download_playlist(ctx, group_id, media_sets, "bbc.co.uk");
    Value out = Value::object({});
    out.set("id", str_or_null(info.programme_id));
    out.set("title", str_or_null(info.title));
    out.set("description", str_or_null(info.description));
    out.set("thumbnail",
            str_or_null(og_search_thumbnail(*webpage, nonfatal_opts(ctx))));
    out.set("duration", ll_or_null(info.duration));
    Value fmts = Value::array({});
    for (auto& f : info.formats) fmts.as_array().push_back(f);
    out.set("formats", fmts);
    out.set("subtitles", info.subtitles);
    return out;
IE_END

}  // namespace

namespace {

// BBCIE helpers. The many page-shape branches of BBCIE._real_extract
// are ported in order; traverse_obj paths with filter lambdas are
// expressed as explicit walks over the same structures.
const std::vector<std::string> kBbcMediaSets = {"pc", "mobile-tablet-main"};

std::pair<std::vector<Value>, Value> bbc_extract_from_media_meta(
    ExtractContext& ctx, const Value& media_meta, const std::string& video_id) {
    const Value* source_files = jget(media_meta, "sourceFiles");
    if (source_files && source_files->is_object() && source_files->truthy()) {
        std::vector<Value> formats;
        for (const auto& kv : source_files->as_object()) {
            if (!kv.second.is_object()) continue;
            auto furl = jstr(kv.second, "url");
            if (!furl || furl->empty()) continue;
            Value f = Value::object({});
            f.set("url", Value(*furl));
            f.set("format_id", Value(kv.first));
            f.set("ext", str_or_null(jstr(kv.second, "encoding")));
            std::optional<double> tbr;
            if (const Value* b = jget(kv.second, "bitrate"))
                tbr = float_or_none(*b, 1000);
            f.set("tbr", num_or_null(tbr));
            f.set("filesize", ll_or_null(jint_opt(jget(kv.second, "filesize"))));
            formats.push_back(f);
        }
        return {formats, Value::array({})};
    }
    if (auto programme_id = jstr(media_meta, "externalId")) {
        auto [formats, subtitles] =
            bbc_download_media_selector(ctx, programme_id, kBbcMediaSets, "bbc");
        return {formats, subtitles};
    }
    if (auto href = jstr(media_meta, "href")) {
        BbcPlaylistInfo info = bbc_process_legacy_playlist_url(
            ctx, *href, video_id, kBbcMediaSets, "bbc");
        return {info.formats, info.subtitles};
    }
    return {{}, Value::array({})};
}
Value bbc_extract_from_playlist_sxml(ExtractContext& ctx, const std::string& url,
                                     const std::string& playlist_id,
                                     const std::optional<long long>& timestamp) {
    BbcPlaylistInfo info = bbc_process_legacy_playlist_url(ctx, url, playlist_id,
                                                           kBbcMediaSets, "bbc");
    Value out = bbc_playlist_info_to_value(info);
    out.set("timestamp", ll_or_null(timestamp));
    return out;
}
// model.blocks[type=X].model.blocks[type=Y].model
std::optional<Value> bbc_model_from_blocks(const Value& holder,
                                           const std::string& type1,
                                           const std::string& type2) {
    const Value* blocks = trav_path(holder, {"model", "blocks"});
    if (!blocks || !blocks->is_array()) {
        blocks = jget(holder, "blocks");
        if (!blocks || !blocks->is_array()) return std::nullopt;
    }
    for (const auto& block : blocks->as_array()) {
        if (jstr(block, "type") != std::optional<std::string>(type1)) continue;
        const Value* inner_blocks = trav_path(block, {"model", "blocks"});
        if (!inner_blocks || !inner_blocks->is_array()) continue;
        for (const auto& inner : inner_blocks->as_array()) {
            if (jstr(inner, "type") != std::optional<std::string>(type2)) continue;
            const Value* model = jget(inner, "model");
            if (model && model->is_object()) return *model;
        }
    }
    return std::nullopt;
}
std::optional<Value> bbc_parse_model(ExtractContext& ctx, const Value& model,
                                     const std::string& page_url) {
    if (!model.is_object()) return std::nullopt;
    std::optional<std::string> item_id;
    if (const Value* versions = jget(model, "versions");
        versions && versions->is_array() && !versions->as_array().empty())
        item_id = jstr(versions->as_array()[0], "versionId");
    if (!item_id) return std::nullopt;
    auto [formats, subtitles] =
        bbc_download_media_selector(ctx, item_id, kBbcMediaSets, "bbc");
    Value out = Value::object({});
    out.set("id", Value(*item_id));
    Value fmts = Value::array({});
    for (auto& f : formats) fmts.as_array().push_back(f);
    out.set("formats", fmts);
    out.set("subtitles", subtitles);
    if (auto t = jstr(model, "title")) out.set("title", Value(*t));
    if (auto img = jstr(model, "imageUrl")) {
        std::string replaced = replace_all(*img, "$recipe", "raw");
        if (auto joined = urljoin(page_url, replaced))
            out.set("thumbnail", Value(*joined));
    }
    if (const Value* synopses = jget(model, "synopses");
        synopses && synopses->is_object()) {
        for (const char* key : {"long", "medium", "short"}) {
            if (auto s = jstr(*synopses, key); s && !s->empty()) {
                out.set("description", Value(*s));
                break;
            }
        }
    }
    if (const Value* versions = jget(model, "versions");
        versions && versions->is_array() && !versions->as_array().empty()) {
        const Value& v0 = versions->as_array()[0];
        if (auto d = jint_opt(jget(v0, "duration")))
            out.set("duration", Value(static_cast<double>(*d)));
        if (const Value* af = jget(v0, "availableFrom")) {
            if (auto ts = int_or_none(*af, 1000))
                out.set("timestamp", Value(static_cast<double>(*ts)));
        }
    }
    return out;
}
void bbc_collect_dicts(const Value& v,
                       const std::function<bool(const Value&)>& pred,
                       std::vector<Value>& out) {
    if (v.is_object()) {
        if (pred(v)) out.push_back(v);
        for (const auto& kv : v.as_object()) bbc_collect_dicts(kv.second, pred, out);
    } else if (v.is_array()) {
        for (const auto& e : v.as_array()) bbc_collect_dicts(e, pred, out);
    }
}
bool bbc_is_type(const Value& v, const std::vector<std::string>& types) {
    auto t = jstr(v, "type");
    return t && std::find(types.begin(), types.end(), *t) != types.end();
}

IE_CLASS(BBCIE, "BBC",
         R"RE(https?://(?:www\.)?(?:bbc\.(?:com|co\.uk)|bbcnewsd73hkzno2ini43t4gblxvycyac5aw4gnv7t2rccijh7745uqd\.onion|bbcweb3hytmzhn5d532owbu6oqadra5z3ar726vq5kgwwn6aucdccrad\.onion)/(?:[^/]+/)+(?P<id>[^/#?]+))RE")
    auto playlist_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    Value json_ld = search_json_ld_opt(*webpage, playlist_id);
    std::optional<long long> timestamp = jint_opt(jget(json_ld, "timestamp"));
    std::optional<std::string> playlist_title = jstr(json_ld, "title");
    if (!playlist_title) {
        auto generic = generic_title("", *webpage, std::string(""));
        std::string stripped = trim_ws(
            py_sub(R"RE((.+)\s*-\s*BBC.*?$)RE", "$1", generic.value_or("")));
        if (!stripped.empty()) playlist_title = stripped;
    }
    std::optional<std::string> playlist_description = jstr(json_ld, "description");
    if (!playlist_description)
        playlist_description = og_search_description(*webpage, nonfatal_opts(ctx));
    if (!timestamp) {
        auto date = rx_group_opt(
            ctx,
            {R"RE(<meta[^>]+property="article:published_time"[^>]+content="([^"]+)")RE",
             R"RE(itemprop="datePublished"[^>]+datetime="([^"]+)")RE",
             R"RE("datePublished":\s*"([^"]+))RE"},
            *webpage, "date");
        if (date) timestamp = parse_iso8601(*date);
    }
    std::vector<Value> entries;

    // playlist.sxml embeds
    std::vector<std::string> playlists;
    for (auto& m : findall_regex(R"RE(<param[^>]+name="playlist"[^>]+value="([^"]+)")RE",
                                 *webpage)) {
        if (m.size() > 1) playlists.push_back(m[1]);
    }
    for (auto& m : findall_regex(R"RE(data-media-id="([^"]+/playlist\.sxml)")RE",
                                 *webpage)) {
        if (m.size() > 1) playlists.push_back(m[1]);
    }
    for (const auto& playlist_url : playlists) {
        entries.push_back(
            bbc_extract_from_playlist_sxml(ctx, playlist_url, playlist_id, timestamp));
    }
    // data-playable embeds
    for (auto& m : findall_regex(R"RE(data-playable=(["'])({.+?})\1)RE", *webpage)) {
        if (m.size() < 3) continue;
        auto data_playable = parse_json_opt(ctx, unescape_html(m[2]), playlist_id);
        if (!data_playable || !data_playable->truthy()) continue;
        const Value* settings_p = jget(*data_playable, "settings");
        Value settings = (settings_p && settings_p->is_object()) ? *settings_p
                                                                 : Value::object({});
        if (!settings.truthy()) continue;
        const Value* playlist_object_p = jget(settings, "playlistObject");
        Value playlist_object = (playlist_object_p && playlist_object_p->is_object())
                                    ? *playlist_object_p
                                    : Value::object({});
        if (playlist_object.truthy()) {
            const Value* items = jget(playlist_object, "items");
            if (items && items->is_array() && !items->as_array().empty()) {
                const Value& item0 = items->as_array()[0];
                auto programme_id = jstr(item0, "vpid");
                auto [formats, subtitles] = bbc_download_media_selector(
                    ctx, programme_id, kBbcMediaSets, "bbc");
                Value entry = Value::object({});
                entry.set("id", str_or_null(programme_id));
                entry.set("title", str_or_null(jstr(playlist_object, "title")));
                entry.set("description",
                          str_or_null(jstr(playlist_object, "summary")));
                entry.set("timestamp", ll_or_null(timestamp));
                entry.set("duration", ll_or_null(jint_opt(jget(item0, "duration"))));
                Value fmts = Value::array({});
                for (auto& f : formats) fmts.as_array().push_back(f);
                entry.set("formats", fmts);
                entry.set("subtitles", subtitles);
                entries.push_back(entry);
            }
        } else {
            const Value* playlist_p =
                trav_path(*data_playable, {"otherSettings", "playlist"});
            Value playlist = (playlist_p && playlist_p->is_object()) ? *playlist_p
                                                                     : Value::object({});
            if (playlist.truthy()) {
                std::optional<Value> entry;
                for (const char* key : {"streaming", "progressiveDownload"}) {
                    auto playlist_url = jstr(playlist, std::string(key) + "Url");
                    if (!playlist_url) continue;
                    try {
                        Value info = bbc_extract_from_playlist_sxml(
                            ctx, *playlist_url, playlist_id, timestamp);
                        if (!entry) {
                            entry = info;
                        } else {
                            entry->set("title", jval_or_null(jget(info, "title")));
                            Value fmts = jval_or_null(jget(*entry, "formats"));
                            if (!fmts.is_array()) fmts = Value::array({});
                            if (const Value* more = jget(info, "formats");
                                more && more->is_array()) {
                                for (const auto& f : more->as_array())
                                    fmts.as_array().push_back(f);
                            }
                            entry->set("formats", fmts);
                        }
                    } catch (const ExtractorError&) {
                        // Python only retries on HTTP 500; the fetcher
                        // has no status, so any failure is skipped here.
                        continue;
                    }
                }
                if (entry) entries.push_back(*entry);
            }
        }
    }
    if (!entries.empty()) {
        Value arr = Value::array({});
        for (auto& e : entries) arr.as_array().push_back(e);
        return playlist_result(arr, playlist_id, playlist_title, playlist_description);
    }

    auto group_id = rx_group_opt(
        ctx,
        {std::string(R"RE(<div[^>]+\bclass=["']video["'][^>]+\bdata-pid=["']()RE") +
         kBbcIdRegex + ")"},
        *webpage, "group id");
    if (group_id) {
        return url_result("https://www.bbc.co.uk/programmes/" + *group_id,
                          std::string("BBCCoUk"));
    }
    auto programme_id = rx_group_opt(
        ctx,
        {std::string(R"RE(data-(?:video-player|media)-vpid="()RE") + kBbcIdRegex +
             ")\"",
         std::string(R"RE(<param[^>]+name="externalIdentifier"[^>]+value="()RE") +
             kBbcIdRegex + ")\"",
         std::string(R"RE(videoId\s*:\s*["']()RE") + kBbcIdRegex + ")"},
        *webpage, "vpid");
    if (programme_id) {
        auto [formats, subtitles] =
            bbc_download_media_selector(ctx, programme_id, kBbcMediaSets, "bbc");
        auto digital_data_str = rx_group_opt(
            ctx, {R"RE(var\s+digitalData\s*=\s*({.+?});?\n)RE"}, *webpage,
            "digital data");
        Value digital_data = Value::object({});
        if (digital_data_str) {
            if (auto parsed = parse_json_opt(ctx, *digital_data_str, programme_id))
                digital_data = *parsed;
        }
        const Value* page_info_p = trav_path(digital_data, {"page", "pageInfo"});
        Value page_info = (page_info_p && page_info_p->is_object()) ? *page_info_p
                                                                    : Value::object({});
        auto title = jstr(page_info, "pageName");
        if (!title) title = og_search_title(*webpage, nonfatal_opts(ctx));
        auto description = jstr(page_info, "description");
        if (!description)
            description = og_search_description(*webpage, nonfatal_opts(ctx));
        if (auto pub = jstr(page_info, "publicationDate")) {
            if (auto ts = parse_iso8601(*pub)) timestamp = ts;
        }
        Value out = Value::object({});
        out.set("id", Value(*programme_id));
        out.set("title", str_or_null(title));
        out.set("description", str_or_null(description));
        out.set("timestamp", ll_or_null(timestamp));
        Value fmts = Value::array({});
        for (auto& f : formats) fmts.as_array().push_back(f);
        out.set("formats", fmts);
        out.set("subtitles", subtitles);
        return out;
    }

    // BBC Reel initial-data
    {
        SearchOpts o = nonfatal_opts(ctx);
        auto initial_str = html_search_regex_group(
            {R"RE(<script[^>]+id=(["'])initial-data\1[^>]+data-json=(["'])(?P<json>.+?)\2)RE"},
            *webpage, "initial data", "json", o);
        Value initial_data = Value::object({});
        if (initial_str && initial_str->is_string()) {
            if (auto parsed =
                    parse_json_opt(ctx, initial_str->as_string(), playlist_id))
                initial_data = *parsed;
        }
        if (initial_data.truthy()) {
            const Value* items = trav_path(initial_data, {"initData", "items"});
            Value init_data = Value::object({});
            if (items && items->is_array() && !items->as_array().empty() &&
                items->as_array()[0].is_object())
                init_data = items->as_array()[0];
            const Value* smp_p = jget(init_data, "smpData");
            Value smp_data = (smp_p && smp_p->is_object()) ? *smp_p : Value::object({});
            Value clip_data = Value::object({});
            if (const Value* clip_items = jget(smp_data, "items");
                clip_items && clip_items->is_array() &&
                !clip_items->as_array().empty() &&
                clip_items->as_array()[0].is_object())
                clip_data = clip_items->as_array()[0];
            auto version_id = jstr(clip_data, "versionID");
            if (version_id) {
                auto [formats, subtitles] =
                    bbc_download_media_selector(ctx, version_id, kBbcMediaSets, "bbc");
                Value out = Value::object({});
                out.set("id", Value(*version_id));
                out.set("title", str_or_null(jstr(smp_data, "title")));
                Value fmts = Value::array({});
                for (auto& f : formats) fmts.as_array().push_back(f);
                out.set("formats", fmts);
                out.set("alt_title", str_or_null(jstr(init_data, "shortTitle")));
                auto image_url = jstr(smp_data, "holdingImageURL");
                out.set("thumbnail",
                        image_url ? Value(replace_all(*image_url, "$recipe", "raw"))
                                  : Value());
                auto description = jstr(smp_data, "summary");
                if (!description) description = jstr(init_data, "shortSummary");
                out.set("description", str_or_null(description));
                auto display_date = jstr(init_data, "displayDate");
                out.set("upload_date",
                        display_date ? Value(replace_all(*display_date, "-", ""))
                                     : Value());
                out.set("subtitles", subtitles);
                out.set("duration",
                        ll_or_null(jint_opt(jget(clip_data, "duration"))));
                auto topic_title = jstr(init_data, "topicTitle");
                out.set("categories",
                        topic_title ? Value::array({Value(*topic_title)}) : Value());
                return out;
            }
        }
    }

    // Morph payload
    {
        Value morph_payload = search_json(
            R"RE(\bMorph\s*\.\s*setPayload\s*\([^,]+,)RE", *webpage, "morph payload",
            playlist_id, "",
            R"RE({(?s:.*?(?:\"leadMedia\"|\\\"videoData\\\")\s*:.+)})RE",
            true, Value::object({}), nullptr, ctx.warn);
        if (morph_payload.truthy()) {
            if (const Value* components =
                    trav_path(morph_payload, {"body", "components"});
                components && components->is_array()) {
                for (const auto& component : components->as_array()) {
                    const Value* lead = trav_path(component, {"props", "leadMedia"});
                    if (!lead || !lead->is_object()) continue;
                    std::optional<std::string> lead_id;
                    if (const Value* ids = jget(*lead, "identifiers");
                        ids && ids->is_object()) {
                        lead_id = jstr(*ids, "vpid");
                        if (!lead_id) lead_id = jstr(*ids, "playablePid");
                    }
                    if (!lead_id) continue;
                    auto [formats, subtitles] = bbc_download_media_selector(
                        ctx, lead_id, kBbcMediaSets, "bbc");
                    Value out = Value::object({});
                    out.set("id", Value(*lead_id));
                    auto title = jstr(*lead, "title");
                    if (!title) title = og_search_title(*webpage, nonfatal_opts(ctx));
                    out.set("title", str_or_null(title));
                    if (auto s = jstr(*lead, "summary"))
                        out.set("description", Value(*s));
                    if (const Value* dur = jget(*lead, "duration")) {
                        std::optional<double> parsed;
                        if (dur->is_object()) {
                            for (const char* key :
                                 {"rawDuration", "formattedDuration", "spokenDuration"}) {
                                if (const Value* v = jget(*dur, key)) {
                                    parsed = parse_duration(*v);
                                    if (parsed) break;
                                }
                            }
                        } else {
                            parsed = parse_duration(*dur);
                        }
                        // Upstream traverse returns a one-element list here.
                        if (parsed)
                            out.set("duration", Value::array({Value(*parsed)}));
                    }
                    if (auto s = jstr(*lead, "masterBrand"))
                        out.set("uploader", Value(*s));
                    if (auto s = jstr(*lead, "mid")) out.set("uploader_id", Value(*s));
                    Value fmts = Value::array({});
                    for (auto& f : formats) fmts.as_array().push_back(f);
                    out.set("formats", fmts);
                    out.set("subtitles", subtitles);
                    return out;
                }
            }
            std::optional<Value> body;
            if (auto body_str = trav_str_path(
                    morph_payload, {"body", "content", "article", "body"}))
                body = parse_json_opt(ctx, *body_str, playlist_id);
            if (body) {
                std::vector<Value> video_datas;
                bbc_collect_dicts(
                    *body,
                    [](const Value& v) {
                        const Value* vd = jget(v, "videoData");
                        return vd && vd->is_object() && jstr(*vd, "pid").has_value();
                    },
                    video_datas);
                for (const auto& holder : video_datas) {
                    const Value* vd_p = jget(holder, "videoData");
                    Value video_data = *vd_p;
                    Value entry;
                    std::string video_id;
                    if (auto vpid = jstr(video_data, "vpid")) {
                        video_id = *vpid;
                        auto [formats, subtitles] = bbc_download_media_selector(
                            ctx, video_id, kBbcMediaSets, "bbc");
                        entry = Value::object({});
                        entry.set("id", Value(video_id));
                        Value fmts = Value::array({});
                        for (auto& f : formats) fmts.as_array().push_back(f);
                        entry.set("formats", fmts);
                        entry.set("subtitles", subtitles);
                    } else {
                        video_id = jstr(video_data, "pid").value_or("");
                        entry = url_result(
                            "https://www.bbc.co.uk/programmes/" + video_id,
                            std::string("BBCCoUk"), video_id, std::nullopt, true);
                    }
                    if (auto dt = trav_str_path(
                            morph_payload,
                            {"body", "content", "article", "dateTimeInfo", "dateTime"})) {
                        if (auto ts = parse_iso8601(*dt))
                            entry.set("timestamp", Value(static_cast<double>(*ts)));
                    }
                    for (const char* key : {"iChefImage", "image"}) {
                        if (auto img = jstr(video_data, key)) {
                            if (auto ok = url_or_none(*img)) {
                                entry.set("thumbnail", Value(*ok));
                                break;
                            }
                        }
                    }
                    for (const char* key : {"title", "caption"}) {
                        if (auto t = jstr(video_data, key)) {
                            entry.set("title", Value(*t));
                            break;
                        }
                    }
                    if (const Value* dur = jget(video_data, "duration")) {
                        if (auto parsed = parse_duration(*dur))
                            entry.set("duration", Value(*parsed));
                    }
                    const Value* is_lead = jget(video_data, "isLead");
                    if (is_lead && is_lead->truthy() &&
                        !yes_playlist(ctx.params, playlist_id, video_id)) {
                        return entry;
                    }
                    entries.push_back(entry);
                }
                if (!entries.empty()) {
                    if (auto headline = trav_str_path(
                            morph_payload,
                            {"body", "content", "article", "headline"}))
                        playlist_title = headline;
                    Value arr = Value::array({});
                    for (auto& e : entries) arr.as_array().push_back(e);
                    return playlist_result(arr, playlist_id, playlist_title,
                                           playlist_description);
                }
            }
        }
    }

    // PRELOADED_STATE
    {
        Value preload_state = search_json(
            R"RE(window\.__(?:PWA_)?PRELOADED_STATE__\s*=)RE", *webpage,
            "preload state", playlist_id, "", R"RE({(?s:.+)})RE", true,
            Value::object({}),
            [](const std::string& s) { return js_to_json(s); }, ctx.warn);
        const Value* current_p = trav_path(preload_state, {"programmes", "current"});
        Value current = (current_p && current_p->is_object()) ? *current_p
                                                              : Value::object({});
        auto current_id = jstr(current, "id");
        auto current_type = jstr(current, "type");
        if (current_id && current_type && *current_type == "playable_item") {
            std::optional<std::string> title;
            if (const Value* titles = jget(current, "titles");
                titles && titles->is_object()) {
                title = jstr(*titles, "tertiary");
                if (!title) title = jstr(*titles, "secondary");
            }
            if (!title) title = playlist_title;
            auto [formats, subtitles] =
                bbc_download_media_selector(ctx, current_id, kBbcMediaSets, "bbc");
            Value out = Value::object({});
            out.set("id", Value(*current_id));
            out.set("title", str_or_null(title));
            Value fmts = Value::array({});
            for (auto& f : formats) fmts.as_array().push_back(f);
            out.set("formats", fmts);
            if (const Value* synopses = jget(current, "synopses");
                synopses && synopses->is_object()) {
                for (const char* key : {"long", "medium", "short"}) {
                    if (auto s = jstr(*synopses, key)) {
                        out.set("description", Value(*s));
                        break;
                    }
                }
            }
            if (auto img = jstr(current, "image_url")) {
                if (auto ok = url_or_none(replace_all(*img, "{recipe}", "raw")))
                    out.set("thumbnail", Value(*ok));
            }
            if (const Value* dur = trav_path(current, {"duration", "value"})) {
                if (auto d = int_or_none(*dur))
                    out.set("duration", Value(static_cast<double>(*d)));
            }
            if (auto s = trav_str_path(current, {"network", "short_title"}))
                out.set("uploader", Value(*s));
            if (auto s = trav_str_path(current, {"network", "id"}))
                out.set("uploader_id", Value(*s));
            {
                std::optional<long long> ts;
                if (auto s = trav_str_path(current, {"availability", "from"}))
                    ts = parse_iso8601(*s);
                if (!ts) {
                    if (auto s = trav_str_path(current, {"release", "date"}))
                        ts = parse_iso8601(*s);
                }
                if (ts) out.set("timestamp", Value(static_cast<double>(*ts)));
            }
            if (auto s = trav_str_path(current, {"titles", "primary"}))
                out.set("series", Value(*s));
            out.set("subtitles", subtitles);
            // chapters from tracklist
            Value chapters = Value::array({});
            if (const Value* tracks = trav_path(preload_state, {"tracklist", "tracks"});
                tracks && tracks->is_array()) {
                // Upstream traverse filter is float(offset.start):
                // tracks starting at 0 are dropped, order is kept.
                std::vector<Value> sorted;
                for (const auto& track : tracks->as_array()) {
                    const Value* start = trav_path(track, {"offset", "start"});
                    double start_value =
                        start ? float_or_none(*start).value_or(0) : 0;
                    if (start_value != 0) sorted.push_back(track);
                }
                for (const auto& track : sorted) {
                    Value chapter = Value::object({});
                    if (const Value* titles = jget(track, "titles");
                        titles && titles->is_object()) {
                        std::string joined = join_nonempty(
                            {jstr(*titles, "primary"), jstr(*titles, "secondary"),
                             jstr(*titles, "tertiary")},
                            " - ");
                        if (!joined.empty()) chapter.set("title", Value(joined));
                    }
                    if (const Value* start = trav_path(track, {"offset", "start"})) {
                        if (auto v = float_or_none(*start))
                            chapter.set("start_time", Value(*v));
                    }
                    if (const Value* end = trav_path(track, {"offset", "end"})) {
                        if (auto v = float_or_none(*end))
                            chapter.set("end_time", Value(*v));
                    }
                    chapters.as_array().push_back(chapter);
                }
            }
            out.set("chapters", chapters);
            return out;
        }
        // PWA article video asset
        std::optional<std::string> asset_id;
        if (const Value* articles = trav_path(preload_state, {"entities", "articles"});
            articles && articles->is_object()) {
            for (const auto& kv : articles->as_object()) {
                auto pos = kv.first.rfind('/');
                std::string suffix = pos == std::string::npos
                                         ? kv.first
                                         : kv.first.substr(pos + 1);
                if (suffix != playlist_id) continue;
                if (const Value* asset = jget(kv.second, "assetVideo");
                    asset && asset->is_array() && !asset->as_array().empty() &&
                    asset->as_array()[0].is_string())
                    asset_id = asset->as_array()[0].as_string();
                break;
            }
        }
        if (asset_id) {
            std::optional<std::string> video_id;
            if (const Value* videos = trav_path(preload_state, {"entities", "videos"});
                videos && videos->is_object()) {
                if (const Value* video = jget(*videos, *asset_id))
                    video_id = jstr(*video, "vpid");
            }
            if (video_id) {
                std::optional<Value> article;
                if (const Value* articles =
                        trav_path(preload_state, {"entities", "articles"});
                    articles && articles->is_object()) {
                    for (const auto& kv : articles->as_object()) {
                        if (const Value* asset = jget(kv.second, "assetVideo");
                            asset && asset->is_array() &&
                            !asset->as_array().empty() &&
                            asset->as_array()[0].is_string() &&
                            asset->as_array()[0].as_string() == *asset_id) {
                            article = kv.second;
                            break;
                        }
                    }
                }
                auto image_url = [&](const std::string& image_id)
                    -> std::optional<std::string> {
                    if (const Value* images =
                            trav_path(preload_state, {"entities", "images"});
                        images && images->is_object()) {
                        if (const Value* image = jget(*images, image_id)) {
                            if (auto u = jstr(*image, "url"))
                                return url_or_none(replace_all(*u, "$recipe", "raw"));
                        }
                    }
                    return std::nullopt;
                };
                auto [formats, subtitles] =
                    bbc_download_media_selector(ctx, video_id, kBbcMediaSets, "bbc");
                Value out = Value::object({});
                out.set("id", Value(*video_id));
                if (const Value* videos =
                        trav_path(preload_state, {"entities", "videos"});
                    videos && videos->is_object()) {
                    if (const Value* video = jget(*videos, *asset_id);
                        video && video->is_object()) {
                        if (auto t = jstr(*video, "title"))
                            out.set("title", Value(*t));
                        for (const char* key :
                             {"synopsisLong", "synopsisMedium", "synopsisShort"}) {
                            if (auto s = jstr(*video, key)) {
                                out.set("description", Value(*s));
                                break;
                            }
                        }
                        if (const Value* thumb = jget(*video, "thumbnail");
                            thumb && thumb->is_array() &&
                            !thumb->as_array().empty() &&
                            thumb->as_array()[0].is_string()) {
                            if (auto u = image_url(thumb->as_array()[0].as_string()))
                                out.set("thumbnail", Value(*u));
                        }
                        if (auto d = jint_opt(jget(*video, "duration")))
                            out.set("duration", Value(static_cast<double>(*d)));
                    }
                }
                Value fmts = Value::array({});
                for (auto& f : formats) fmts.as_array().push_back(f);
                out.set("formats", fmts);
                out.set("subtitles", subtitles);
                if (article) {
                    if (auto display = jstr(*article, "displayDate")) {
                        if (auto ts = parse_iso8601(*display))
                            out.set("timestamp", Value(static_cast<double>(*ts)));
                    }
                }
                return out;
            }
            Value extra = Value::object({});
            extra.set("display_id", Value(playlist_id));
            if (playlist_description)
                extra.set("description", Value(*playlist_description));
            return url_result("https://www.bbc.co.uk/programmes/" + *asset_id,
                              std::string("BBCCoUk"), asset_id, playlist_title, false,
                              extra);
        }
    }

    // bbcthree config
    {
        auto config_str = rx_group_opt(
            ctx, {R"RE((?s)bbcthreeConfig\s*=\s*({.+?})\s*;\s*<)RE"}, *webpage,
            "bbcthree config");
        Value bbc3_config = Value::object({});
        if (config_str) {
            if (auto parsed = parse_json_opt(ctx, *config_str, playlist_id, true))
                bbc3_config = *parsed;
        }
        const Value* payload_p = jget(bbc3_config, "payload");
        Value payload = (payload_p && payload_p->is_object()) ? *payload_p
                                                              : Value::object({});
        if (payload.truthy()) {
            const Value* clip_p = jget(payload, "currentClip");
            Value clip = (clip_p && clip_p->is_object()) ? *clip_p : Value::object({});
            auto clip_vpid = jstr(clip, "vpid");
            auto clip_title = jstr(clip, "title");
            if (clip_vpid && clip_title) {
                auto [formats, subtitles] =
                    bbc_download_media_selector(ctx, clip_vpid, kBbcMediaSets, "bbc");
                Value out = Value::object({});
                out.set("id", Value(*clip_vpid));
                out.set("title", Value(*clip_title));
                std::optional<std::string> poster;
                if (const Value* p = jget(clip, "poster"); p && p->is_object())
                    poster = jstr(*p, "imageUrl");
                out.set("thumbnail", str_or_null(poster));
                out.set("description", str_or_null(jstr(clip, "description")));
                std::optional<double> dur;
                if (const Value* d = jget(clip, "duration")) dur = parse_duration(*d);
                out.set("duration", num_or_null(dur));
                Value fmts = Value::array({});
                for (auto& f : formats) fmts.as_array().push_back(f);
                out.set("formats", fmts);
                out.set("subtitles", subtitles);
                return out;
            }
            const Value* bbc3_playlist_p =
                trav_path(payload, {"content", "bbcMedia", "playlist"});
            if (bbc3_playlist_p && bbc3_playlist_p->is_object()) {
                Value bbc3_playlist = *bbc3_playlist_p;
                if (auto t = jstr(bbc3_playlist, "title")) playlist_title = t;
                auto thumbnail = jstr(bbc3_playlist, "holdingImageURL");
                std::vector<Value> bbc3_entries;
                if (const Value* items = jget(bbc3_playlist, "items");
                    items && items->is_array()) {
                    for (const auto& item : items->as_array()) {
                        auto pid = jstr(item, "versionID");
                        if (!pid) continue;
                        auto [formats, subtitles] = bbc_download_media_selector(
                            ctx, pid, kBbcMediaSets, "bbc");
                        Value entry = Value::object({});
                        entry.set("id", Value(*pid));
                        entry.set("title", str_or_null(playlist_title));
                        entry.set("thumbnail", str_or_null(thumbnail));
                        entry.set("timestamp", ll_or_null(timestamp));
                        Value fmts = Value::array({});
                        for (auto& f : formats) fmts.as_array().push_back(f);
                        entry.set("formats", fmts);
                        entry.set("subtitles", subtitles);
                        bbc3_entries.push_back(entry);
                    }
                }
                Value arr = Value::array({});
                for (auto& e : bbc3_entries) arr.as_array().push_back(e);
                return playlist_result(arr, playlist_id, playlist_title,
                                       playlist_description);
            }
        }
    }

    // __INITIAL_DATA__
    {
        std::optional<std::string> initial_str = rx_group_opt(
            ctx, {R"RE(window\.__INITIAL_DATA__\s*=\s*("{.+?}")\s*;)RE"}, *webpage,
            "quoted preload state");
        Value initial_data;
        if (!initial_str) {
            initial_str = rx_group_opt(
                ctx, {R"RE(window\.__INITIAL_DATA__\s*=\s*({.+?})\s*;)RE"}, *webpage,
                "preload state");
            if (!initial_str) initial_str = "{}";
        } else {
            if (auto parsed = parse_json_opt(ctx, *initial_str, playlist_id)) {
                if (parsed->is_string()) initial_str = parsed->as_string();
                else initial_str = "{}";
            } else {
                initial_str = "{}";
            }
        }
        if (auto parsed = parse_json_opt(ctx, *initial_str, playlist_id))
            initial_data = *parsed;
        if (initial_data.truthy()) {
            if (const Value* content = trav_path(
                    initial_data, {"stores", "article", "articleBodyContent"});
                content && content->is_array()) {
                for (const auto& video_data : content->as_array()) {
                    if (!bbc_is_type(video_data, {"video"})) continue;
                    auto model = bbc_model_from_blocks(video_data, "aresMedia",
                                                       "aresMediaMetadata");
                    if (!model) continue;
                    if (auto entry = bbc_parse_model(ctx, *model, url))
                        entries.push_back(*entry);
                }
            }
            if (!entries.empty()) {
                Value arr = Value::array({});
                for (auto& e : entries) arr.as_array().push_back(e);
                return playlist_result(arr, playlist_id, playlist_title,
                                       playlist_description);
            }
            auto parse_media = [&](const Value& media) {
                if (!media.is_object() || !media.truthy()) return;
                const Value* items = trav_path(media, {"media", "items"});
                if (!items || !items->is_array()) return;
                for (const auto& item : items->as_array()) {
                    auto item_id = jstr(item, "id");
                    auto item_title = jstr(item, "title");
                    if (!item_id || !item_title) continue;
                    auto [formats, subtitles] = bbc_download_media_selector(
                        ctx, item_id, kBbcMediaSets, "bbc");
                    std::optional<std::string> item_desc;
                    if (const Value* blocks =
                            trav_path(media, {"summary", "blocks"});
                        blocks && blocks->is_array()) {
                        std::vector<std::string> summary;
                        for (const auto& block : blocks->as_array()) {
                            if (auto text = trav_str_path(block, {"model", "text"}))
                                summary.push_back(*text);
                        }
                        if (!summary.empty()) {
                            std::string joined;
                            for (size_t i = 0; i < summary.size(); ++i) {
                                if (i) joined += "\n\n";
                                joined += summary[i];
                            }
                            item_desc = joined;
                        }
                    }
                    std::optional<long long> item_time;
                    if (const Value* meta_items =
                            trav_path(media, {"metadata", "items"});
                        meta_items && meta_items->is_array()) {
                        for (const auto& meta : meta_items->as_array()) {
                            if (jstr(meta, "label") ==
                                std::optional<std::string>("Published")) {
                                if (auto ts_str = jstr(meta, "timestamp"))
                                    item_time = unified_timestamp(*ts_str);
                                break;
                            }
                        }
                    }
                    Value entry = Value::object({});
                    entry.set("id", Value(*item_id));
                    entry.set("title", Value(*item_title));
                    entry.set("thumbnail",
                              str_or_null(jstr(item, "holdingImageUrl")));
                    Value fmts = Value::array({});
                    for (auto& f : formats) fmts.as_array().push_back(f);
                    entry.set("formats", fmts);
                    entry.set("subtitles", subtitles);
                    entry.set("timestamp", ll_or_null(item_time));
                    std::optional<std::string> stripped_desc;
                    if (item_desc) {
                        std::string t = trim_ws(*item_desc);
                        if (!t.empty()) stripped_desc = t;
                    }
                    entry.set("description", str_or_null(stripped_desc));
                    entry.set("duration",
                              ll_or_null(jint_opt(jget(item, "duration"))));
                    entries.push_back(entry);
                }
            };
            if (const Value* data = jget(initial_data, "data");
                data && data->is_object()) {
                for (const auto& kv : data->as_object()) {
                    const Value& resp = kv.second;
                    if (!resp.is_object()) continue;
                    auto name = jstr(resp, "name");
                    if (!name) continue;
                    if (*name == "media-experience") {
                        if (const Value* media_item = trav_path(
                                resp, {"data", "initialItem", "mediaItem"});
                            media_item && media_item->is_object())
                            parse_media(*media_item);
                    } else if (*name == "article") {
                        const Value* blocks = trav_path(resp, {"data", "content", "model", "blocks"});
                        if (!blocks || !blocks->is_array())
                            blocks = trav_path(resp, {"data", "model", "blocks"});
                        if (blocks && blocks->is_array()) {
                            for (const auto& block : blocks->as_array()) {
                                if (!bbc_is_type(block, {"media", "video"})) continue;
                                if (const Value* model = jget(block, "model");
                                    model && model->is_object())
                                    parse_media(*model);
                            }
                        }
                    }
                }
            }
            Value arr = Value::array({});
            for (auto& e : entries) arr.as_array().push_back(e);
            return playlist_result(arr, playlist_id, playlist_title,
                                   playlist_description);
        }
    }

    // SIMORGH_DATA
    {
        Value simorgh = search_json(R"RE(window\s*\.\s*SIMORGH_DATA\s*=)RE", *webpage,
                                    "simorgh data", playlist_id, "",
                                    R"RE({(?s:.+)})RE", true, Value::object({}),
                                    nullptr, ctx.warn);
        if (simorgh.truthy()) {
            bool done = false;
            if (const Value* blocks = trav_path(
                    simorgh, {"pageData", "content", "model", "blocks"});
                blocks && blocks->is_array()) {
                for (const auto& video_data : blocks->as_array()) {
                    if (!bbc_is_type(video_data, {"video", "legacyMedia"})) continue;
                    auto model = bbc_model_from_blocks(video_data, "aresMedia",
                                                       "aresMediaMetadata");
                    if (!model) continue;
                    std::optional<Value> entry;
                    if (jstr(video_data, "type") ==
                        std::optional<std::string>("video")) {
                        entry = bbc_parse_model(ctx, *model, url);
                    } else {
                        auto block_id = jstr(*model, "blockId");
                        std::optional<Value> media_data;
                        if (const Value* promo_media =
                                trav_path(simorgh, {"pageData", "promo", "media"})) {
                            // Python's traverse applies the id filter to
                            // the media value itself (a dict); a list of
                            // candidates is accepted too.
                            if (promo_media->is_object() &&
                                jstr(*promo_media, "id") == block_id) {
                                media_data = *promo_media;
                            } else if (promo_media->is_array()) {
                                for (const auto& candidate : promo_media->as_array()) {
                                    if (jstr(candidate, "id") == block_id) {
                                        media_data = candidate;
                                        break;
                                    }
                                }
                            }
                        }
                        Value formats = Value::array({});
                        if (media_data) {
                            if (const Value* playlist = jget(*media_data, "playlist");
                                playlist && playlist->is_array()) {
                                for (const auto& item : playlist->as_array()) {
                                    auto furl = jstr(item, "url");
                                    if (!furl || !url_or_none(*furl)) continue;
                                    Value f = Value::object({});
                                    f.set("url", Value(*url_or_none(*furl)));
                                    if (auto ext = jstr(item, "format"))
                                        f.set("ext", Value(*ext));
                                    if (const Value* br = jget(item, "bitrate")) {
                                        if (auto tbr = int_or_none(*br, 1000))
                                            f.set("tbr",
                                                  Value(static_cast<double>(*tbr)));
                                    }
                                    formats.as_array().push_back(f);
                                }
                            }
                        }
                        if (!formats.as_array().empty()) {
                            entry = Value::object({});
                            entry->set("id", str_or_null(block_id));
                            entry->set("display_id", Value(playlist_id));
                            entry->set("formats", formats);
                            if (auto s = trav_str_path(
                                    simorgh, {"pageData", "promo", "summary"}))
                                entry->set("description", Value(*s));
                            if (auto t = jstr(*model, "title"))
                                entry->set("title", Value(*t));
                            if (auto img = jstr(*model, "imageUrl")) {
                                if (auto joined = urljoin(
                                        url, replace_all(*img, "$recipe", "raw")))
                                    entry->set("thumbnail", Value(*joined));
                            }
                            if (const Value* synopses = jget(*model, "synopses");
                                synopses && synopses->is_object()) {
                                for (const char* key : {"long", "medium", "short"}) {
                                    if (auto s = jstr(*synopses, key)) {
                                        entry->set("description", Value(*s));
                                        break;
                                    }
                                }
                            }
                            if (const Value* fp = jget(*model, "firstPublished")) {
                                if (auto ts = int_or_none(*fp, 1000))
                                    entry->set("timestamp",
                                               Value(static_cast<double>(*ts)));
                            }
                            done = true;
                        }
                    }
                    if (entry) entries.push_back(*entry);
                    if (done) break;
                }
            }
            if (!entries.empty()) {
                Value arr = Value::array({});
                for (auto& e : entries) arr.as_array().push_back(e);
                return playlist_result(arr, playlist_id, playlist_title,
                                       playlist_description);
            }
        }
    }

    // Next.js data
    {
        Value next_data_all = search_nextjs_data(*webpage, playlist_id, true,
                                                 Value::object({}), ctx.warn);
        const Value* page = trav_path(next_data_all, {"props", "pageProps", "page"});
        if (page) {
            std::vector<Value> video_blocks;
            bbc_collect_dicts(
                *page,
                [](const Value& v) {
                    return bbc_is_type(v, {"video"}) &&
                           trav_path(v, {"model", "blocks"}) != nullptr;
                },
                video_blocks);
            for (const auto& block : video_blocks) {
                auto model = bbc_model_from_blocks(block, "media", "mediaMetadata");
                if (!model) continue;
                auto entry = bbc_parse_model(ctx, *model, url);
                if (!entry) continue;
                if (!jget(*entry, "timestamp")) {
                    std::vector<Value> ts_blocks;
                    bbc_collect_dicts(
                        *page,
                        [](const Value& v) { return bbc_is_type(v, {"timestamp"}); },
                        ts_blocks);
                    for (const auto& ts_block : ts_blocks) {
                        if (const Value* ts =
                                trav_path(ts_block, {"model", "timestamp"})) {
                            if (auto parsed = int_or_none(*ts, 1000)) {
                                entry->set("timestamp",
                                           Value(static_cast<double>(*parsed)));
                                break;
                            }
                        }
                    }
                }
                entries.push_back(*entry);
                Value arr = Value::array({});
                for (auto& e : entries) arr.as_array().push_back(e);
                return playlist_result(arr, playlist_id, playlist_title,
                                       playlist_description);
            }
        }
    }

    // SMP embeds / setPlaylist
    {
        std::string embed_url_re =
            std::string(R"RE(https?://(?:www\.)?bbc\.co\.uk/(?:[^/]+/)+)RE") +
            kBbcIdRegex + R"RE((?:\b[^"]+)?)RE";
        std::vector<std::string> embed_entries;
        for (auto& m : findall_regex(R"RE(new\s+SMP\(({.+?})\))RE", *webpage)) {
            if (m.size() < 2) continue;
            auto match = parse_json_opt(ctx, m[1], playlist_id);
            if (!match) continue;
            auto embed_url =
                trav_str_path(*match, {"playerSettings", "externalEmbedUrl"});
            if (!embed_url) continue;
            SearchOpts o;
            o.fatal = false;
            auto hit = search_regex_group({"^" + embed_url_re}, *embed_url,
                                          "embed url", 0, o);
            if (hit && hit->is_string()) embed_entries.push_back(*embed_url);
        }
        for (auto& m : findall_regex(
                 R"RE(setPlaylist\("()RE" + embed_url_re + R"RE("\)))RE", *webpage)) {
            if (m.size() > 1) embed_entries.push_back(m[1]);
        }
        if (!embed_entries.empty()) {
            Value arr = Value::array({});
            for (const auto& e : embed_entries)
                arr.as_array().push_back(url_result(e, std::string("BBCCoUk")));
            return playlist_result(arr, playlist_id, playlist_title,
                                   playlist_description);
        }
    }

    // data-media-meta / mediaAssetPage / vxp-playlist
    std::vector<Value> medias;
    for (auto& m : findall_regex(R"RE(data-media-meta='({[^']+})')RE", *webpage)) {
        if (m.size() < 2) continue;
        if (auto parsed = parse_json_opt(ctx, m[1], playlist_id))
            medias.push_back(*parsed);
    }
    if (medias.empty()) {
        auto media_asset = rx_group_opt(
            ctx, {R"RE(mediaAssetPage\.init\(\s*({.+?}), "/)RE"}, *webpage,
            "media asset");
        if (media_asset) {
            if (auto page_json = parse_json_opt(ctx, *media_asset, playlist_id)) {
                if (const Value* videos = jget(*page_json, "videos");
                    videos && videos->is_object()) {
                    for (const auto& kv : videos->as_object()) {
                        if (kv.second.is_object()) {
                            for (const auto& inner : kv.second.as_object())
                                medias.push_back(inner.second);
                        }
                    }
                }
            }
        }
    }
    if (medias.empty()) {
        auto vxp_str = rx_group_opt(
            ctx,
            {R"RE(<script[^>]+class="vxp-playlist-data"[^>]+type="application/json"[^>]*>([^<]+)</script>)RE"},
            *webpage, "playlist data");
        if (!vxp_str) throw RegexNotFoundError("Unable to extract playlist data");
        auto vxp = parse_json_opt(ctx, *vxp_str, playlist_id);
        if (!vxp) throw ExtractorError("Unable to parse playlist data");
        std::vector<Value> playlist_medias;
        if (vxp->is_array()) {
            for (const auto& item : vxp->as_array()) {
                const Value* media = jget(item, "media");
                if (!media || !media->truthy()) continue;
                playlist_medias.push_back(*media);
                auto asset_id = trav_str_path(item, {"advert", "assetId"});
                if (asset_id && *asset_id == playlist_id) {
                    medias = {*media};
                    break;
                }
            }
        }
        if (medias.empty()) medias = playlist_medias;
    }
    entries.clear();
    for (size_t i = 0; i < medias.size(); ++i) {
        const Value& media_meta = medias[i];
        auto [formats, subtitles] =
            bbc_extract_from_media_meta(ctx, media_meta, playlist_id);
        if (formats.empty() && !param_truthy(ctx, "ignore_no_formats")) continue;
        auto video_id = jstr(media_meta, "externalId");
        if (!video_id) {
            video_id = medias.size() == 1
                           ? playlist_id
                           : playlist_id + "-" + std::to_string(i + 1);
        }
        auto title = jstr(media_meta, "caption");
        if (!title) {
            title = medias.size() == 1
                        ? playlist_title
                        : std::optional<std::string>(
                              playlist_title.value_or("") + " - Video " +
                              std::to_string(i + 1));
        }
        std::optional<double> duration;
        if (auto d = jint_opt(jget(media_meta, "durationInSeconds")))
            duration = static_cast<double>(*d);
        if (!duration) {
            if (const Value* d = jget(media_meta, "duration"))
                duration = parse_duration(*d);
        }
        std::vector<Value> images;
        if (const Value* images_obj = jget(media_meta, "images");
            images_obj && images_obj->is_object()) {
            for (const auto& kv : images_obj->as_object()) {
                if (kv.second.is_object()) {
                    for (const auto& inner : kv.second.as_object())
                        images.push_back(inner.second);
                }
            }
        }
        if (const Value* image = jget(media_meta, "image")) images.push_back(*image);
        Value thumbnails = Value::array({});
        for (const auto& image : images) {
            Value t = Value::object({});
            t.set("url", str_or_null(jstr(image, "href")));
            t.set("width", ll_or_null(jint_opt(jget(image, "width"))));
            t.set("height", ll_or_null(jint_opt(jget(image, "height"))));
            thumbnails.as_array().push_back(t);
        }
        Value entry = Value::object({});
        entry.set("id", str_or_null(video_id));
        entry.set("title", str_or_null(title));
        entry.set("thumbnails", thumbnails);
        entry.set("duration", num_or_null(duration));
        entry.set("timestamp", ll_or_null(timestamp));
        Value fmts = Value::array({});
        for (auto& f : formats) fmts.as_array().push_back(f);
        entry.set("formats", fmts);
        entry.set("subtitles", subtitles);
        entries.push_back(entry);
    }
    Value arr = Value::array({});
    for (auto& e : entries) arr.as_array().push_back(e);
    return playlist_result(arr, playlist_id, playlist_title, playlist_description);
IE_END

IE_CLASS(BBCCoUkArticleIE, "BBCCoUkArticle",
         R"RE(https?://(?:www\.)?bbc\.co\.uk/programmes/articles/(?P<id>[a-zA-Z0-9]+))RE")
    auto playlist_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto title = og_search_title(*webpage, nonfatal_opts(ctx));
    if (!title) throw RegexNotFoundError("Unable to extract title");
    auto description = og_search_description(*webpage, nonfatal_opts(ctx));
    if (!description) throw RegexNotFoundError("Unable to extract description");
    Value entries = Value::array({});
    for (auto& m : findall_regex(
             R"RE(<div[^>]+typeof="Clip"[^>]+resource="([^"]+)")RE", *webpage)) {
        if (m.size() > 1) entries.as_array().push_back(url_result(m[1]));
    }
    return playlist_result(entries, playlist_id, title,
                           trim_ws(*description));
IE_END

// BBCCoUkIPlayerPlaylistBaseIE (episodes/group variants)
struct BbcIPlayerConfig {
    int page_size;
    std::string description_key;
    bool episodes;  // true: graph API; false: group API
};
Value bbc_iplayer_call_api(ExtractContext& ctx, const BbcIPlayerConfig& cfg,
                           const std::string& pid, int per_page, int page = 1,
                           const std::optional<std::string>& series_id = std::nullopt) {
    if (cfg.episodes) {
        Value variables = Value::object({{"id", Value(pid)},
                                         {"page", Value(page)},
                                         {"perPage", Value(per_page)}});
        if (series_id) variables.set("sliceId", Value(*series_id));
        Value body = Value::object({
            {"id", Value("5692d93d5aac8d796a0305e895e61551")},
            {"variables", variables},
        });
        auto result = download_json(ctx.fetch, "https://graph.ibl.api.bbc.co.uk/", pid,
                                    std::nullopt, true, body.dump(),
                                    {{"Content-Type", "application/json"}}, {},
                                    nullptr, ctx.warn);
        if (!result) throw ExtractorError("Unable to download GraphQL JSON");
        const Value* programme = trav_path(*result, {"data", "programme"});
        return programme ? *programme : Value::object({});
    }
    auto result = ctx.json("http://ibl.api.bbc.co.uk/ibl/v1/groups/" + pid + "/episodes",
                           pid, true, std::nullopt,
                           {{"page", std::to_string(page)},
                            {"per_page", std::to_string(per_page)}});
    if (!result) throw ExtractorError("Unable to download group episodes");
    const Value* group_episodes = jget(*result, "group_episodes");
    return group_episodes ? *group_episodes : Value::object({});
}
std::optional<std::string> bbc_get_default(const Value& episode,
                                           const std::string& key,
                                           const std::string& default_key = "default") {
    return trav_str_path(episode, {key, default_key});
}
std::optional<std::string> bbc_iplayer_description(const BbcIPlayerConfig& cfg,
                                                   const Value& data) {
    const Value* synopsis = jget(data, cfg.description_key);
    if (!synopsis || !synopsis->is_object()) return std::nullopt;
    for (const char* key : {"large", "medium", "small"}) {
        if (auto s = jstr(*synopsis, key)) return s;
    }
    return std::nullopt;
}
std::vector<Value> bbc_iplayer_fetch_page(ExtractContext& ctx,
                                          const BbcIPlayerConfig& cfg,
                                          const std::string& pid, int per_page,
                                          const std::optional<std::string>& series_id,
                                          int page) {
    Value data = bbc_iplayer_call_api(ctx, cfg, pid, per_page, page + 1, series_id);
    std::vector<Value> elements;
    if (cfg.episodes) {
        if (const Value* results = trav_path(data, {"entities", "results"});
            results && results->is_array())
            elements = results->as_array();
    } else {
        if (const Value* els = jget(data, "elements"); els && els->is_array())
            elements = els->as_array();
    }
    std::vector<Value> entries;
    for (const auto& element : elements) {
        Value episode = element;
        if (cfg.episodes) {
            const Value* ep = jget(element, "episode");
            episode = (ep && ep->is_object()) ? *ep : Value::object({});
        }
        auto episode_id = jstr(episode, "id");
        if (!episode_id) continue;
        std::optional<std::string> thumbnail;
        std::optional<std::string> image =
            cfg.episodes ? bbc_get_default(episode, "image")
                         : bbc_get_default(episode, "images", "standard");
        if (image) thumbnail = replace_all(*image, "{recipe}", "raw");
        auto category = bbc_get_default(episode, "labels", "category");
        auto episode_field = [&](const std::string& field) {
            return cfg.episodes ? bbc_get_default(episode, field)
                                : jstr(episode, field);
        };
        Value entry = Value::object({});
        entry.set("_type", Value("url"));
        entry.set("id", Value(*episode_id));
        entry.set("title", str_or_null(episode_field("subtitle")));
        entry.set("url",
                  Value("https://www.bbc.co.uk/iplayer/episode/" + *episode_id));
        entry.set("thumbnail", str_or_null(thumbnail));
        entry.set("description", str_or_null(bbc_iplayer_description(cfg, episode)));
        entry.set("categories",
                  category ? Value::array({Value(*category)}) : Value());
        entry.set("series", str_or_null(episode_field("title")));
        entry.set("ie_key", Value("BBCCoUk"));
        entries.push_back(entry);
    }
    return entries;
}
Value bbc_iplayer_extract(ExtractContext& ctx, const BbcIPlayerConfig& cfg,
                          const std::string& url, const std::string& pid) {
    auto series_id = qs_first(url, "seriesId");
    auto page = qs_first(url, "page");
    int per_page = page ? 36 : cfg.page_size;
    std::vector<Value> entries;
    if (page) {
        entries = bbc_iplayer_fetch_page(ctx, cfg, pid, per_page, series_id,
                                         std::stoi(*page) - 1);
    } else {
        // OnDemandPagedList is lazy in Python; fetched eagerly here
        // until a short/empty page.
        for (int page_num = 0;; ++page_num) {
            auto page_entries =
                bbc_iplayer_fetch_page(ctx, cfg, pid, per_page, series_id, page_num);
            size_t count = page_entries.size();
            entries.insert(entries.end(), page_entries.begin(), page_entries.end());
            if (count < static_cast<size_t>(cfg.page_size)) break;
        }
    }
    Value playlist_data_raw = bbc_iplayer_call_api(ctx, cfg, pid, 1);
    Value playlist_data = playlist_data_raw;
    if (!cfg.episodes) {
        const Value* group = jget(playlist_data_raw, "group");
        playlist_data = (group && group->is_object()) ? *group : Value::object({});
    }
    auto title = cfg.episodes ? bbc_get_default(playlist_data, "title")
                              : jstr(playlist_data, "title");
    Value arr = Value::array({});
    for (auto& e : entries) arr.as_array().push_back(e);
    return playlist_result(arr, pid, title,
                           bbc_iplayer_description(cfg, playlist_data));
}

IE_CLASS(BBCCoUkIPlayerEpisodesIE, "BBCCoUkIPlayerEpisodes",
         std::string(R"RE(https?://(?:www\.)?bbc\.co\.uk/iplayer/episodes/(?P<id>)RE") +
             kBbcIdRegex + ")")
    return bbc_iplayer_extract(ctx, {100, "synopsis", true}, url,
                               match_id(url).value_or(""));
IE_END

IE_CLASS(BBCCoUkIPlayerGroupIE, "BBCCoUkIPlayerGroup",
         std::string(R"RE(https?://(?:www\.)?bbc\.co\.uk/iplayer/group/(?P<id>)RE") +
             kBbcIdRegex + ")")
    return bbc_iplayer_extract(ctx, {200, "synopses", false}, url,
                               match_id(url).value_or(""));
IE_END

IE_CLASS(BBCCoUkPlaylistIE, "BBCCoUkPlaylist",
         std::string(R"RE(https?://(?:www\.)?bbc\.co\.uk/programmes/(?P<id>)RE") +
             kBbcIdRegex + R"RE()/(?:episodes|broadcasts|clips))RE")
    auto playlist_id = match_id(url).value_or("");
    auto webpage = ctx.webpage(url, playlist_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto title = og_search_title(*webpage, nonfatal_opts(ctx));
    auto description = og_search_description(*webpage, nonfatal_opts(ctx));
    if (!description) throw RegexNotFoundError("Unable to extract description");
    bool single_page = qs_first(url, "page").has_value();
    Value entries = Value::array({});
    std::string current_page = *webpage;
    std::string current_url = url;
    for (int page_num = 2;; ++page_num) {
        for (auto& m : findall_regex(
                 std::string(R"RE(data-pid=["']()RE") + kBbcIdRegex + ")",
                 current_page)) {
            if (m.size() > 1) {
                entries.as_array().push_back(url_result(
                    "http://www.bbc.co.uk/programmes/" + m[1],
                    std::string("BBCCoUk")));
            }
        }
        if (single_page) break;
        auto next_page = rx_group_opt(
            ctx,
            {R"RE(<li[^>]+class=(["'])pagination_+next\1[^>]*><a[^>]+href=["'](?P<url>[^"']+)["'])RE"},
            current_page, "next page url", "url");
        if (!next_page) break;
        auto next_url = urljoin(current_url, *next_page);
        if (!next_url) break;
        auto next_webpage = ctx.webpage(*next_url, playlist_id);
        if (!next_webpage) throw ExtractorError("Unable to download next page");
        current_page = *next_webpage;
        current_url = *next_url;
        (void)page_num;
    }
    return playlist_result(entries, playlist_id, title, description);
IE_END

}  // namespace

void register_group37_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<TwitterCardIE>());
    out.push_back(std::make_shared<TwitterIE>());
    out.push_back(std::make_shared<TwitterAmplifyIE>());
    out.push_back(std::make_shared<TwitterBroadcastIE>());
    out.push_back(std::make_shared<TwitterEventIE>());
    out.push_back(std::make_shared<TwitterSpacesIE>());
    out.push_back(std::make_shared<TwitterShortenerIE>());
    out.push_back(std::make_shared<AENetworksIE>());
    out.push_back(std::make_shared<AENetworksCollectionIE>());
    out.push_back(std::make_shared<AENetworksShowIE>());
    out.push_back(std::make_shared<HistoryTopicIE>());
    out.push_back(std::make_shared<HistoryPlayerIE>());
    out.push_back(std::make_shared<BiographyIE>());
    // Specific BBC extractors before BBCIE: Python's BBCIE.suitable
    // excludes them, registration order reproduces that dispatch.
    out.push_back(std::make_shared<BBCCoUkArticleIE>());
    out.push_back(std::make_shared<BBCCoUkIPlayerEpisodesIE>());
    out.push_back(std::make_shared<BBCCoUkIPlayerGroupIE>());
    out.push_back(std::make_shared<BBCCoUkPlaylistIE>());
    out.push_back(std::make_shared<BBCCoUkIE>());
    out.push_back(std::make_shared<BBCIE>());
}

}  // namespace ytdlp
