// Site extractors, group 57: pornhub.py / instagram.py / vk.py.
// See extractors_final57.hpp for the list.
#include "extractors_final57.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include <openssl/evp.h>

#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "jsinterp.hpp"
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

// ---- small helpers (same shapes as group55) ----

SearchOpts nonfatal_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    return o;
}
std::optional<std::string> rx_opt(ExtractContext& ctx,
                                  const std::vector<std::string>& pats,
                                  const std::string& text,
                                  const std::string& name) {
    auto v = ctx.search(pats, text, name, nonfatal_opts(ctx));
    if (v && v->is_string()) return v->as_string();
    auto g0 = search_regex_group(pats, text, name, 0, nonfatal_opts(ctx));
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
                                       const std::string& name,
                                       const std::string& group = "") {
    std::optional<Value> v;
    if (group.empty())
        v = html_search_regex(pats, text, name, nonfatal_opts(ctx));
    else
        v = html_search_regex_group(pats, text, name, group, nonfatal_opts(ctx));
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
Value num_or_null(const std::optional<double>& d) {
    return d ? Value(*d) : Value();
}
const Value* jget(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
std::optional<std::string> jstr_or_num(const Value& v, const std::string& key) {
    const Value* f = jget(v, key);
    if (!f) return std::nullopt;
    auto s = str_or_none(*f);
    if (s && !s->empty()) return s;
    return std::nullopt;
}
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string trim(const std::string& s) {
    size_t b = 0, e = s.size();
    while (b < e && std::isspace(static_cast<unsigned char>(s[b]))) ++b;
    while (e > b && std::isspace(static_cast<unsigned char>(s[e - 1]))) --e;
    return s.substr(b, e - b);
}
std::vector<std::string> split_str(const std::string& s, char delim) {
    std::vector<std::string> out;
    size_t start = 0;
    while (true) {
        size_t pos = s.find(delim, start);
        if (pos == std::string::npos) {
            out.push_back(s.substr(start));
            break;
        }
        out.push_back(s.substr(start, pos - start));
        start = pos + 1;
    }
    return out;
}
std::string replace_all(std::string s, const std::string& from,
                        const std::string& to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
// traverse_obj leaf accessors: nullopt means "key omitted".
std::optional<std::string> trav_str(const Value* v) {
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
std::optional<std::string> trav_url(const Value* v) {
    auto s = trav_str(v);
    if (!s) return std::nullopt;
    return url_or_none(*s);
}
std::optional<long long> trav_int(const Value* v) {
    if (!v) return std::nullopt;
    return int_or_none(*v);
}
std::optional<double> trav_float(const Value* v) {
    if (!v) return std::nullopt;
    return float_or_none(*v);
}
void set_if(Value& info, const std::string& key,
            const std::optional<std::string>& v) {
    if (v) info.set(key, Value(*v));
}
void set_if_ll(Value& info, const std::string& key,
               const std::optional<long long>& v) {
    if (v) info.set(key, Value(static_cast<double>(*v)));
}
void set_if_num(Value& info, const std::string& key,
                const std::optional<double>& v) {
    if (v) info.set(key, Value(*v));
}
// POST through the injected fetcher (Python _download_json(data=...);
// ExtractContext::json has no body parameter, so use the free function).
std::optional<Value> post_json(ExtractContext& ctx, const std::string& url,
                               const std::optional<std::string>& video_id,
                               const std::string& body, bool fatal = true,
                               const std::map<std::string, std::string>& headers = {},
                               const std::map<std::string, std::string>& query = {}) {
    return download_json(ctx.fetch, url, video_id, std::nullopt, fatal, body,
                         headers, query, nullptr, ctx.warn);
}
// Python urlencode_postdata for a flat string dict (insertion order kept).
std::string form_body(
    const std::vector<std::pair<std::string, std::string>>& params) {
    std::string out;
    for (const auto& [k, v] : params) {
        if (!out.empty()) out += '&';
        out += url_quote_plus(k) + '=' + url_quote_plus(v);
    }
    return out;
}
std::string md5_hex(const std::string& s) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_Digest(s.data(), s.size(), digest, &len, EVP_md5(), nullptr);
    static const char* hex = "0123456789abcdef";
    std::string out;
    for (unsigned int i = 0; i < len; ++i) {
        out += hex[digest[i] >> 4];
        out += hex[digest[i] & 15];
    }
    return out;
}
// Python raise_login_required: msg + '. ' + _login_hint().
// method "cookies" is Instagram's (no netrc machine); "any" is VK's.
[[noreturn]] void raise_login_required(const std::string& msg,
                                       const std::string& method,
                                       const std::string& netrc = "") {
    std::string hint;
    const std::string cookies_hint =
        "See  https://github.com/yt-dlp/yt-dlp/wiki/FAQ#how-do-i-pass-cookies-to-yt-dlp  "
        "for how to manually pass cookies";
    if (method == "cookies") {
        hint = "Use --cookies-from-browser or --cookies for the authentication. " +
               cookies_hint;
    } else {
        hint = "Use --cookies, --cookies-from-browser, --username and --password, "
               "--netrc-cmd, or --netrc (" +
               netrc + ") to provide account credentials. " + cookies_hint;
    }
    throw ExtractorError(msg + ". " + hint, true);
}

// ---- JSON-LD (Python _search_json_ld; no shared core port yet, so
// copied in the same shape as group13 — a shared helper is wanted) ----

std::vector<Value> yield_json_ld(const std::string& html,
                                 const std::optional<std::string>& video_id) {
    std::vector<Value> out;
    for (const auto& m : findall_regex(
             R"RE(<script[^>]+type=(["'])application/ld\+json\1[^>]*>([\s\S]*?)</script>)RE",
             html)) {
        if (m.size() < 3) continue;
        auto parsed = parse_json_ie(m[2], video_id, nullptr, false);
        if (!parsed) continue;
        if (parsed->is_array()) {
            for (const Value& e : parsed->as_array())
                if (e.is_object()) out.push_back(e);
        } else if (parsed->is_object()) {
            out.push_back(*parsed);
        }
    }
    return out;
}
bool json_ld_is_type(const Value& e, const std::vector<std::string>& types) {
    const Value* t = jget(e, "@type");
    if (!t) return false;
    if (t->is_string())
        return std::find(types.begin(), types.end(), t->as_string()) != types.end();
    if (t->is_array()) {
        for (const Value& v : t->as_array())
            if (v.is_string() &&
                std::find(types.begin(), types.end(), v.as_string()) != types.end())
                return true;
    }
    return false;
}
Value json_ld_video_object(const Value& e) {
    Value info = Value::object({});
    if (auto u = jstr(e, "contentUrl")) {
        if (auto ok = url_or_none(*u)) info.set("url", Value(*ok));
    }
    if (auto enc = jstr(e, "encodingFormat")) {
        if (auto ext = mimetype2ext(*enc)) info.set("ext", Value(*ext));
    }
    if (auto name = jstr(e, "name")) info.set("title", Value(unescape_html(*name)));
    if (auto desc = jstr(e, "description"))
        info.set("description", Value(unescape_html(*desc)));
    for (const char* key : {"thumbnailUrl", "thumbnailURL", "thumbnail_url"}) {
        const Value* tv = jget(e, key);
        if (!tv || tv->is_null()) continue;
        std::vector<Value> items =
            tv->is_array() ? tv->as_array() : std::vector<Value>{*tv};
        Value thumbs = Value::array({});
        for (const Value& item : items) {
            std::optional<std::string> u;
            if (item.is_string()) u = item.as_string();
            else if (item.is_object()) u = jstr(item, "url");
            if (!u) continue;
            std::string url = proto_relative_url(unescape_html(*u), "https:");
            if (auto ok = url_or_none(url))
                thumbs.as_array().push_back(Value::object({{"url", Value(*ok)}}));
        }
        if (!thumbs.as_array().empty()) info.set("thumbnails", thumbs);
        break;
    }
    if (const Value* d = jget(e, "duration")) {
        if (auto dur = parse_duration(*d)) info.set("duration", Value(*dur));
    }
    if (auto up = jstr(e, "uploadDate")) {
        if (auto ts = unified_timestamp(*up))
            info.set("timestamp", Value(static_cast<double>(*ts)));
    }
    if (const Value* author = jget(e, "author")) {
        if (author->is_object()) {
            if (auto n = jstr(*author, "name")) info.set("uploader", Value(*n));
        } else if (author->is_string()) {
            info.set("uploader", Value(author->as_string()));
        }
    }
    if (const Value* by = jget(e, "byArtist")) {
        if (auto n = jstr(*by, "name")) info.set("artist", Value(*n));
    }
    if (const Value* cs = jget(e, "contentSize")) {
        if (auto f = float_or_none(*cs))
            if (auto i = int_or_none(Value(*f)))
                info.set("filesize", Value(static_cast<double>(*i)));
    }
    if (const Value* b = jget(e, "bitrate")) {
        if (auto i = int_or_none(*b)) info.set("tbr", Value(static_cast<double>(*i)));
    }
    if (const Value* w = jget(e, "width")) {
        if (auto i = int_or_none(*w)) info.set("width", Value(static_cast<double>(*i)));
    }
    if (const Value* h = jget(e, "height")) {
        if (auto i = int_or_none(*h)) info.set("height", Value(static_cast<double>(*i)));
    }
    if (const Value* ic = jget(e, "interactionCount")) {
        if (auto i = int_or_none(*ic))
            info.set("view_count", Value(static_cast<double>(*i)));
    }
    if (auto kw = jstr(e, "keywords")) {
        Value tags = Value::array({});
        for (const std::string& part : split_str(*kw, ',')) {
            std::string tag = trim(part);
            if (!tag.empty()) tags.as_array().push_back(Value(tag));
        }
        if (!tags.as_array().empty()) info.set("tags", tags);
    }
    if (json_ld_is_type(e, {"AudioObject"})) {
        info.set("vcodec", Value("none"));
        if (const Value* b = jget(e, "bitrate")) {
            if (auto i = int_or_none(*b))
                info.set("abr", Value(static_cast<double>(*i)));
        }
    }
    static const std::vector<std::pair<std::string, std::string>> kInteraction = {
        {"CommentAction", "comment"}, {"AgreeAction", "like"},
        {"DisagreeAction", "dislike"}, {"LikeAction", "like"},
        {"DislikeAction", "dislike"}, {"ListenAction", "view"},
        {"WatchAction", "view"}, {"ViewAction", "view"},
    };
    if (const Value* stats = jget(e, "interactionStatistic")) {
        std::vector<Value> list =
            stats->is_array() ? stats->as_array() : std::vector<Value>{*stats};
        for (const Value& s : list) {
            if (!json_ld_is_type(s, {"InteractionCounter"})) continue;
            std::optional<std::string> itype;
            if (const Value* it = jget(s, "interactionType")) {
                if (it->is_string()) itype = it->as_string();
                else if (it->is_object()) itype = jstr(*it, "@type");
            }
            if (!itype) continue;
            std::string last = itype->substr(itype->find_last_of('/') + 1);
            std::string kind;
            for (const auto& [k, v] : kInteraction)
                if (k == last) kind = v;
            if (kind.empty()) continue;
            std::string count_key = kind + "_count";
            if (info.contains(count_key)) continue;
            if (const Value* c = jget(s, "userInteractionCount")) {
                std::optional<long long> n;
                if (c->is_string()) n = str_to_int(c->as_string());
                else n = int_or_none(*c);
                if (n) info.set(count_key, Value(static_cast<double>(*n)));
            }
        }
    }
    if (const Value* parts = jget(e, "hasPart")) {
        std::vector<Value> clips;
        std::vector<Value> arr =
            parts->is_array() ? parts->as_array() : std::vector<Value>{*parts};
        for (const Value& p : arr)
            if (p.is_object() && json_ld_is_type(p, {"Clip"})) clips.push_back(p);
        if (!clips.empty()) {
            Value chapters = Value::array({});
            std::optional<double> prev_end;
            for (size_t i = 0; i < clips.size(); ++i) {
                const Value& c = clips[i];
                std::optional<double> start =
                    jget(c, "startOffset") ? float_or_none(*jget(c, "startOffset"))
                                           : std::nullopt;
                std::optional<double> end =
                    jget(c, "endOffset") ? float_or_none(*jget(c, "endOffset"))
                                         : std::nullopt;
                if (!end && i + 1 < clips.size() && jget(clips[i + 1], "startOffset"))
                    end = float_or_none(*jget(clips[i + 1], "startOffset"));
                if (!end && i + 1 == clips.size()) {
                    if (const Value* dur = info.find("duration"))
                        end = float_or_none(*dur);
                }
                if (!start) start = prev_end;
                if (!start || !end) {
                    chapters = Value::array({});
                    break;
                }
                prev_end = end;
                chapters.as_array().push_back(Value::object({
                    {"title", str_or_null(jstr(c, "name"))},
                    {"start_time", Value(*start)},
                    {"end_time", Value(*end)},
                }));
            }
            if (!chapters.as_array().empty()) info.set("chapters", chapters);
        }
    }
    return info;
}
Value search_json_ld(const std::string& html,
                     const std::optional<std::string>& video_id) {
    for (const Value& e : yield_json_ld(html, video_id)) {
        if (!jget(e, "@context")) continue;
        if (const Value* graph = jget(e, "@graph")) {
            if (graph->is_array()) {
                for (const Value& g : graph->as_array())
                    if (json_ld_is_type(g, {"VideoObject", "AudioObject"}))
                        return json_ld_video_object(g);
            }
            continue;
        }
        if (json_ld_is_type(e, {"VideoObject", "AudioObject"}))
            return json_ld_video_object(e);
    }
    return Value::object({});
}

#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {
#define IE_END } };

// =====================================================================
// pornhub.py
// =====================================================================

// PornHubBaseIE: _login (netrc credentials), _set_age_cookies and the
// PhantomJS RNKEY challenge in _download_webpage_handle are not
// ported (no login/cookie machinery); extraction proceeds logged-out,
// like the oracle. Impersonation is likewise assumed away: requests
// go through the injected fetcher as-is.
const std::string kPornHubHostRe =
    R"RE((?:(?P<host>pornhub(?:premium)?\.(?:com|net|org))|pornhubvybmsymdol4iibwgwtkpwmeyd6luq2gxajgjzfjvotyt5zhyd\.onion))RE";

std::map<std::string, std::string> pornhub_headers(const std::string& host) {
    return {{"Origin", "https://www." + host},
            {"Referer", "https://www." + host + "/"}};
}
std::string pornhub_host(const std::map<std::string, std::string>& named) {
    auto it = named.find("host");
    // Python leaves host=None for the onion mirror (and then crashes
    // in _login / builds www.None URLs); default like PornHubIE does.
    return it != named.end() ? it->second : "pornhub.com";
}
std::optional<long long> pornhub_count(ExtractContext& ctx,
                                       const std::vector<std::string>& pats,
                                       const std::string& webpage,
                                       const std::string& name) {
    auto v = rx_opt(ctx, pats, webpage, name + " count");
    if (!v) return std::nullopt;
    return str_to_int(*v);
}

// PornHubPlaylistBaseIE._extract_page / _extract_entries.
std::optional<long long> pornhub_extract_page(ExtractContext& ctx,
                                              const std::string& url) {
    auto v = rx_opt(ctx, {R"RE(\bpage=(\d+))RE"}, url, "page");
    if (!v) return std::nullopt;
    return int_or_none(Value(*v));
}
Value pornhub_extract_entries(ExtractContext& ctx, const std::string& webpage,
                              const std::string& host) {
    std::string container =
        rx_opt(ctx, {R"RE((?s)(<div[^>]+class=["']container.+))RE"}, webpage,
               "container")
            .value_or(webpage);
    Value entries = Value::array({});
    std::set<std::pair<std::string, std::string>> seen;
    for (const auto& m : findall_regex(
             R"RE(href="/?(view_video\.php\?.*\bviewkey=[\da-z]+[^"]*)"[^>]*\s+title="([^"]+)")RE",
             container)) {
        if (m.size() < 3) continue;
        if (!seen.insert({m[1], m[2]}).second) continue;  // orderedSet
        entries.as_array().push_back(url_result(
            "http://www." + host + "/" + m[1], std::string("PornHub"),
            std::nullopt, m[2]));
    }
    return entries;
}
bool pornhub_has_more(ExtractContext& ctx, const std::string& webpage) {
    return rx_opt(ctx,
                  {R"RE(<li[^>]+\bclass=["']page_next)RE",
                   R"RE(<link[^>]+\brel=["']next)RE",
                   R"RE(<button[^>]+\bid=["']moreDataBtn)RE"},
                  webpage, "has more")
        .has_value();
}
// PornHubPagedPlaylistBaseIE._entries + _real_extract. Python breaks /
// falls back only on HTTP 404; the injected fetcher reports no status,
// so any fetch failure is treated as the 404 case (deviation).
Value pornhub_paged_extract(ExtractContext& ctx, const std::string& url,
                            const std::string& host,
                            const std::string& item_id) {
    auto page = pornhub_extract_page(ctx, url);
    const std::string videos = "/videos";
    std::string base_url = url;
    bool has_page = page.has_value();
    long long first_page = has_page ? *page : 1;
    Value entries = Value::array({});
    for (long long page_num = first_page;; ++page_num) {
        auto download_page = [&](const std::string& base, long long num) {
            return request_webpage(ctx.fetch, base, item_id, std::nullopt,
                                   false, std::nullopt, {},
                                   {{"page", std::to_string(num)}});
        };
        auto res = download_page(base_url, page_num);
        if (!res && page_num == first_page && contains(base_url, videos)) {
            base_url = replace_all(base_url, videos, "");
            res = download_page(base_url, page_num);
        }
        if (!res) {
            if (page_num != first_page) break;
            throw ExtractorError("Unable to download webpage", false, "",
                                 item_id);
        }
        Value page_entries =
            pornhub_extract_entries(ctx, res->content, host);
        if (page_entries.as_array().empty()) break;
        for (auto& e : page_entries.as_array())
            entries.as_array().push_back(e);
        if (has_page || !pornhub_has_more(ctx, res->content)) break;
    }
    return playlist_result(entries, item_id);
}

IE_CLASS(PornHubIE, "PornHub",
         std::string(R"RE(https?://(?:(?:[a-zA-Z0-9.-]+\.)?)RE") +
             kPornHubHostRe +
             R"RE(/(?:(?:view_video\.php|video/show)\?viewkey=|embed/)|(?:www\.)?thumbzilla\.com/video/)(?P<id>[\da-z]+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string host = pornhub_host(named);
    std::string video_id = named["id"];

    auto dl_webpage = [&](const std::string& platform) {
        (void)platform;  // platform cookie not ported (see header note)
        auto res = request_webpage(
            ctx.fetch,
            "https://www." + host + "/view_video.php?viewkey=" + video_id,
            video_id, std::nullopt, true);
        std::string final_viewkey;
        QueryParams final_qs = parse_qs(res->final_url);
        if (const auto* vk = final_qs.get("viewkey"); vk && !vk->empty())
            final_viewkey = vk->back();
        if (final_viewkey != video_id)
            throw ExtractorError(
                "Redirection detected; the video may be deleted or require login",
                true);
        return res->content;
    };
    std::string webpage = dl_webpage("pc");

    // Python's tempered-greedy (?:(?!\1).)* is rewritten as [^"']*
    // (PyRegex has no lookahead); equivalent unless the other quote
    // character appears inside the class attribute.
    auto error_msg = html_rx_opt(
        ctx,
        {R"RE((?s)<div[^>]+class=(["'])[^"']*\b(?:removed|userMessageSection)\b[^"']*\1[^>]*>(?P<error>.+?)</div>)RE",
         R"RE((?s)<section[^>]+class=["']noVideo["'][^>]*>(?P<error>.+?)</section>)RE"},
        webpage, "error message", "error");
    if (error_msg) {
        std::string collapsed;
        bool in_space = false;
        for (char c : *error_msg) {
            if (std::isspace(static_cast<unsigned char>(c))) {
                if (!in_space) collapsed += ' ';
                in_space = true;
            } else {
                collapsed += c;
                in_space = false;
            }
        }
        throw ExtractorError("PornHub said: " + collapsed, true, "", video_id);
    }
    if (rx_opt(ctx,
               {R"RE(class=["']geoBlocked["'])RE",
                R"RE(>\s*This content is unavailable in your country)RE"},
               webpage, "geo blocked")) {
        throw GeoRestrictedError(
            "This video is not available from your location due to geo restriction");
    }

    auto title = html_search_meta({"twitter:title"}, webpage, std::nullopt,
                                  nonfatal_opts(ctx));
    if (!title) {
        title = html_rx_opt(
            ctx,
            {R"RE((?s)<h1[^>]+class=["']title["'][^>]*>(?P<title>.+?)</h1>)RE",
             R"RE(<div[^>]+data-video-title=(["'])(?P<title>[^"']+)\1)RE",
             R"RE(shareTitle["']\s*[=:]\s*(["'])(?P<title>[^"']+)\1)RE"},
            webpage, "title", "title");
        if (!title) throw RegexNotFoundError("Unable to extract title");
    }

    std::vector<std::pair<std::string, std::optional<long long>>> video_urls;
    std::set<std::string> video_urls_set;
    Value subtitles = Value::object({});
    std::optional<std::string> thumbnail;
    std::optional<long long> duration;

    std::string flashvars_str =
        rx_opt(ctx, {R"RE(var\s+flashvars_\d+\s*=\s*({.+?});)RE"}, webpage,
               "flashvars")
            .value_or("{}");
    auto flashvars = parse_json_ie(flashvars_str, video_id);
    if (flashvars && flashvars->truthy()) {
        if (auto subtitle_url = trav_url(jget(*flashvars, "closedCaptionsFile"))) {
            subtitles.set("en", Value::array({Value::object({
                                    {"url", Value(*subtitle_url)},
                                    {"ext", Value("srt")},
                                })}));
        }
        thumbnail = jstr(*flashvars, "image_url");
        duration = trav_int(jget(*flashvars, "video_duration"));
        if (const Value* defs = jget(*flashvars, "mediaDefinitions");
            defs && defs->is_array()) {
            for (const Value& definition : defs->as_array()) {
                if (!definition.is_object()) continue;
                auto video_url = jstr(definition, "videoUrl");
                if (!video_url || video_url->empty()) continue;
                if (!video_urls_set.insert(*video_url).second) continue;
                video_urls.push_back(
                    {*video_url, trav_int(jget(definition, "quality"))});
            }
        }
    }

    auto extract_js_vars = [&](const std::string& page,
                               const std::string& pattern,
                               bool fatal) {
        std::map<std::string, std::string> js_vars;
        std::vector<std::string> order;
        auto assignments = rx_opt(ctx, {pattern}, page, "encoded url");
        if (!assignments) {
            if (fatal) throw RegexNotFoundError("Unable to extract encoded url");
            return std::pair(js_vars, order);
        }
        std::function<std::string(const std::string&)> parse_js_value =
            [&](const std::string& inp0) -> std::string {
            std::string inp = inp0;
            // re.sub(r'/\*(?:(?!\*/).)*?\*/', '', inp): manual scan.
            std::string stripped;
            for (size_t i = 0; i < inp.size();) {
                if (inp.compare(i, 2, "/*") == 0) {
                    size_t end = inp.find("*/", i + 2);
                    if (end == std::string::npos) break;
                    i = end + 2;
                } else {
                    stripped += inp[i++];
                }
            }
            inp = stripped;
            if (contains(inp, "+")) {
                std::string out;
                for (const std::string& part : split_str(inp, '+'))
                    out += parse_js_value(part);
                return out;
            }
            inp = trim(inp);
            auto it = js_vars.find(inp);
            if (it != js_vars.end()) return it->second;
            return remove_quotes(inp);
        };
        for (std::string assn : split_str(*assignments, ';')) {
            assn = trim(assn);
            if (assn.empty()) continue;
            if (starts_with(assn, "var ")) assn = trim(assn.substr(4));
            size_t eq = assn.find('=');
            if (eq == std::string::npos) continue;  // Python raises ValueError
            std::string vname = assn.substr(0, eq);
            if (!js_vars.count(vname)) order.push_back(vname);
            js_vars[vname] = parse_js_value(assn.substr(eq + 1));
        }
        return std::pair(js_vars, order);
    };
    auto add_video_url = [&](const std::optional<std::string>& video_url) {
        if (!video_url) return;
        auto v_url = url_or_none(*video_url);
        if (!v_url) return;
        if (!video_urls_set.insert(*v_url).second) return;
        video_urls.push_back({*v_url, std::nullopt});
    };

    if (video_urls.empty()) {
        auto [js_vars, order] = extract_js_vars(
            webpage, R"RE((var\s+(?:media|quality|qualityItems)_.+))RE", false);
        for (const std::string& key : order) {
            const std::string& format_url = js_vars[key];
            if (starts_with(key, "qualityItems")) {
                auto q_items = parse_json_ie(format_url, video_id, nullptr,
                                             false, "", false, ctx.warn);
                if (q_items && q_items->is_array()) {
                    for (const Value& item : q_items->as_array())
                        if (item.is_object()) add_video_url(jstr(item, "url"));
                }
            } else if (starts_with(key, "media") || starts_with(key, "quality")) {
                add_video_url(format_url);
            }
        }
        if (video_urls.empty() &&
            rx_opt(ctx, {R"RE(<[^>]+\bid=["']lockedPlayer)RE"}, webpage,
                   "locked player")) {
            throw ExtractorError("Video " + video_id + " is locked", true);
        }
    }
    if (video_urls.empty()) {
        auto [js_vars, order] = extract_js_vars(
            dl_webpage("tv"), R"RE((var.+?mediastring.+?)</script>)RE", true);
        auto it = js_vars.find("mediastring");
        add_video_url(it != js_vars.end()
                          ? std::optional<std::string>(it->second)
                          : std::nullopt);
    }
    // Tempered-greedy href value rewritten as [^"']+ (see error_msg).
    for (const auto& m : findall_regex(
             R"RE(<a[^>]+\bclass=["']downloadBtn\b[^>]+\bhref=(["'])(?P<url>[^"']+)\1)RE",
             webpage)) {
        if (m.size() < 3) continue;
        if (video_urls_set.insert(m[2]).second)
            video_urls.push_back({m[2], std::nullopt});
    }

    std::optional<std::string> upload_date;
    Value formats = Value::array({});
    auto add_format = [&](const std::string& format_url,
                          std::optional<long long> height) {
        auto headers = pornhub_headers(host);
        auto ext = determine_ext(format_url);
        if (ext && *ext == "mpd") {
            ManifestOpts opts;
            opts.mpd_id = "dash";
            opts.fatal = false;
            opts.headers = headers;
            for (auto& f : ctx.mpd_formats(format_url, video_id, opts))
                formats.as_array().push_back(f);
            return;
        }
        if (ext && *ext == "m3u8") {
            M3u8Opts opts;
            opts.ext = "mp4";
            opts.entry_protocol = "m3u8_native";
            opts.m3u8_id = "hls";
            opts.fatal = false;
            for (auto& f : extract_m3u8_formats(ctx.fetch, format_url,
                                                video_id, opts, std::nullopt,
                                                std::nullopt, headers, {},
                                                ctx.warn))
                formats.as_array().push_back(f);
            return;
        }
        if (!height) {
            auto h = rx_opt(ctx, {R"RE((?P<height>\d+)[pP]?_\d+[kK])RE"},
                            format_url, "height");
            if (h) height = int_or_none(Value(*h));
        }
        formats.as_array().push_back(Value::object({
            {"url", Value(format_url)},
            {"format_id",
             Value(height ? std::to_string(*height) + "p" : std::string(""))},
            {"height", ll_or_null(height)},
        }));
    };
    for (auto [video_url, height] : video_urls) {
        if (!upload_date) {
            upload_date = rx_opt(ctx, {R"RE(/(\d{6}/\d{2})/)RE"}, video_url,
                                 "upload data");
            if (upload_date) upload_date = replace_all(*upload_date, "/", "");
        }
        if (contains(video_url, "/video/get_media")) {
            auto medias = ctx.json(video_url, video_id, false);
            if (medias && medias->is_array()) {
                for (const Value& media : medias->as_array()) {
                    if (!media.is_object()) continue;
                    auto media_url = trav_url(jget(media, "videoUrl"));
                    if (!media_url) continue;
                    add_format(*media_url, trav_int(jget(media, "quality")));
                }
            }
            continue;
        }
        add_format(video_url, height);
    }

    Value model_profile = search_json(R"RE(var\s+MODEL_PROFILE\s*=)RE", webpage,
                                      "model profile", video_id, "",
                                      R"({(?s:.+)})", false,
                                      Value::object({}), nullptr, ctx.warn);
    auto video_uploader = html_rx_opt(
        ctx,
        {R"RE((?s)From:&nbsp;.+?<(?:a\b[^>]+\bhref=["']/(?:(?:user|channel)s|model|pornstar)/|span\b[^>]+\bclass=["']username)[^>]+>(.+?)<)RE"},
        webpage, "uploader");
    if (!video_uploader) video_uploader = jstr(model_profile, "username");
    auto extract_vote_count = [&](const std::string& kind,
                                  const std::string& name) {
        return pornhub_count(
            ctx,
            {"<span[^>]+\\bclass=\"votes" + kind + "\"[^>]*>([\\d,\\.]+)</span>",
             "<span[^>]+\\bclass=[\"']votes" + kind +
                 "[\"'][^>]*\\bdata-rating=[\"'](\\d+)"},
            webpage, name);
    };
    auto view_count = pornhub_count(
        ctx, {R"RE(<span class="count">([\d,\.]+)</span> [Vv]iews)RE"}, webpage,
        "view");
    auto like_count = extract_vote_count("Up", "like");
    auto dislike_count = extract_vote_count("Down", "dislike");
    auto comment_count = pornhub_count(
        ctx, {R"RE(All Comments\s*<span>\(([\d,.]+)\))RE"}, webpage, "comment");

    Value info_ld = search_json_ld(webpage, video_id);
    info_ld.set("description", Value());  // JSON-LD description is irrelevant

    Value main_info = Value::object({
        {"id", Value(video_id)},
        {"uploader", str_or_null(video_uploader)},
        {"uploader_id",
         str_or_null(jstr(model_profile, "modelProfileLink")
                         ? std::optional<std::string>(remove_start(
                               *jstr(model_profile, "modelProfileLink"),
                               "/model/"))
                         : std::nullopt)},
        {"upload_date", str_or_null(upload_date)},
        {"title", str_or_null(title)},
        {"thumbnail", str_or_null(thumbnail)},
        {"duration", ll_or_null(duration)},
        {"view_count", ll_or_null(view_count)},
        {"like_count", ll_or_null(like_count)},
        {"dislike_count", ll_or_null(dislike_count)},
        {"comment_count", ll_or_null(comment_count)},
        {"formats", formats},
        {"age_limit", Value(18)},
    });
    // traverse_obj(webpage, {tags/categories/cast: find_elements + clean_html})
    for (const auto& [key, label] :
         {std::pair("tags", "tag"), std::pair("categories", "category"),
          std::pair("cast", "pornstar")}) {
        Value items = Value::array({});
        for (const std::string& text :
             get_elements_by_attribute("data-label", label, webpage)) {
            if (auto cleaned = clean_html(text); cleaned && !cleaned->empty())
                items.as_array().push_back(Value(*cleaned));
        }
        if (!items.as_array().empty()) main_info.set(key, items);
    }
    main_info.set("subtitles", subtitles);
    Value headers = Value::object({});
    for (const auto& [k, v] : pornhub_headers(host)) headers.set(k, Value(v));
    main_info.set("http_headers", headers);
    return merge_dicts({main_info, info_ld});
IE_END

// Python's /(?!videos) trailing lookahead is rewritten as an explicit
// not-"videos" alternation (PyRegex has no lookahead), so /videos URLs
// still fall through to PornHubPagedVideoList / PornHubUserVideosUpload.
IE_CLASS(PornHubUserIE, "PornHubUser",
         std::string(R"RE((?P<url>https?://(?:[a-zA-Z0-9.-]+\.)?)RE") +
             kPornHubHostRe +
             R"RE(/(?:(?:user|channel)s|model|pornstar)/(?P<id>[^/?#&]+))(?:[?#&]|/(?:$|[^v]|v$|v[^i]|vi$|vi[^d]|vid$|vid[^e]|vide$|vide[^o]|video$|video[^s])|$))RE")
    auto [named, groups] = match_valid_url(url);
    std::string videos_url = named["url"] + "/videos";
    if (auto page = pornhub_extract_page(ctx, url)) {
        videos_url = update_url_query(
            videos_url, {{"page", {std::to_string(*page)}}});
    }
    return url_result(videos_url, std::string("PornHubPagedVideoList"),
                      named["id"]);
IE_END

IE_CLASS(PornHubUserVideosUploadIE, "PornHubUserVideosUpload",
         std::string(R"RE((?P<url>https?://(?:[^/]+\.)?)RE") + kPornHubHostRe +
             R"RE(/(?:(?:user|channel)s|model|pornstar)/(?P<id>[^/]+)/videos/upload))RE")
    auto [named, groups] = match_valid_url(url);
    return pornhub_paged_extract(ctx, url, pornhub_host(named), named["id"]);
IE_END

IE_CLASS(PornHubPlaylistIE, "PornHubPlaylist",
         std::string(R"RE((?P<url>https?://(?:[^/]+\.)?)RE") + kPornHubHostRe +
             R"RE(/playlist/(?P<id>[^/?#&]+)))RE")
    auto [named, groups] = match_valid_url(url);
    std::string host = pornhub_host(named);
    std::string item_id = named["id"];
    std::string webpage =
        ctx.webpage(named["url"], item_id).value_or("");
    std::string playlist_id = rx_fatal(
        ctx, {R"RE(var\s+playlistId\s*=\s*"([^"]+)")RE"}, webpage, "playlist_id");
    auto video_count_str = rx_fatal(
        ctx, {R"RE(var\s+itemsCount\s*=\s*([0-9]+)\s*\|\|)RE"}, webpage,
        "video_count");
    auto video_count = int_or_none(Value(video_count_str));
    if (!video_count) throw ExtractorError("Unable to extract video_count");
    std::string token =
        rx_fatal(ctx, {R"RE(var\s+token\s*=\s*"([^"]+)")RE"}, webpage, "token");
    long long page_count =
        static_cast<long long>(std::ceil((*video_count - 36) / 40.0)) + 1;
    Value entries = Value::array({});
    Value page_entries = pornhub_extract_entries(ctx, webpage, host);
    for (long long page_num = 1; page_num <= page_count; ++page_num) {
        if (page_num > 1) {
            std::string chunk =
                ctx.webpage("https://www." + host + "/playlist/viewChunked",
                            item_id, true, std::nullopt,
                            {{"id", playlist_id},
                             {"page", std::to_string(page_num)},
                             {"token", token}})
                    .value_or("");
            page_entries = pornhub_extract_entries(ctx, chunk, host);
        }
        if (page_entries.as_array().empty()) break;
        for (auto& e : page_entries.as_array())
            entries.as_array().push_back(e);
    }
    return playlist_result(entries, item_id);
IE_END

// Python's (?!playlist/) lookahead is dropped and its suitable()
// override (exclude PornHub / PornHubUser / PornHubUserVideosUpload)
// is reproduced by registration order: those three and
// PornHubPlaylist are registered before this class.
IE_CLASS(PornHubPagedVideoListIE, "PornHubPagedVideoList",
         std::string(R"RE(https?://(?:[^/]+\.)?)RE") + kPornHubHostRe +
             R"RE(/(?P<id>(?:[^/]+/)*[^/?#&]+))RE")
    auto [named, groups] = match_valid_url(url);
    return pornhub_paged_extract(ctx, url, pornhub_host(named), named["id"]);
IE_END

// =====================================================================
// instagram.py
// =====================================================================

// InstagramBaseIE: login cookies (sessionid), _real_initialize's LSD
// token fetch and impersonation availability are not ported. The
// logged-out flow is taken with placeholder LSD/CSRF tokens and
// impersonation assumed available, like the oracle presets; the
// logged-in _extract_product API path and cookie invalidation are
// therefore not exercised. X-IG-App-ID / X-ASBD-ID are hardcoded app
// ids upstream and are sent as placeholders.
const char* kInstagramAppId = "PLACEHOLDER";
const char* kInstagramAsbdId = "PLACEHOLDER";
const char* kInstagramLsdToken = "PLACEHOLDER";
const char* kInstagramCsrfToken = "PLACEHOLDER";
const std::string kInstagramApiBase = "https://www.instagram.com/api/v1";

std::map<std::string, std::string> instagram_api_headers() {
    return {{"X-IG-App-ID", kInstagramAppId},
            {"X-ASBD-ID", kInstagramAsbdId},
            {"X-IG-WWW-Claim", "0"},
            {"Origin", "https://www.instagram.com"},
            {"Accept", "*/*"}};
}

// _pk_to_id / _id_to_pk with arbitrary precision (decimal string <->
// base64-ish table), since media ids exceed 64 bits. Note pk values
// arriving as JSON numbers still pass through core Value (double), so
// a pk above 2^53 loses precision before it reaches here (deviation
// of the core JSON type, not of this conversion).
const std::string kInstagramEncodingChars =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
std::string instagram_pk_to_id(const std::string& media_id) {
    std::string digits = media_id.substr(0, media_id.find('_'));
    // Strip sign / leading zeros; pk is non-negative in practice.
    size_t nz = digits.find_first_not_of("0");
    if (nz == std::string::npos) return std::string(1, kInstagramEncodingChars[0]);
    digits = digits.substr(nz);
    std::string out;
    while (!digits.empty() && digits != "0") {
        std::string quotient;
        int rem = 0;
        for (char c : digits) {
            int cur = rem * 10 + (c - '0');
            int q = cur / 64;
            rem = cur % 64;
            if (!quotient.empty() || q) quotient += static_cast<char>('0' + q);
        }
        out += kInstagramEncodingChars[rem];
        digits = quotient;
    }
    std::reverse(out.begin(), out.end());
    return out;
}
std::string instagram_id_to_pk(std::string shortcode) {
    if (shortcode.size() > 28) shortcode = shortcode.substr(0, shortcode.size() - 28);
    std::string digits = "0";
    for (char c : shortcode) {
        size_t idx = kInstagramEncodingChars.find(c);
        if (idx == std::string::npos) continue;  // Python decode_base_n raises
        int carry = static_cast<int>(idx);
        for (int i = static_cast<int>(digits.size()) - 1; i >= 0; --i) {
            int cur = (digits[i] - '0') * 64 + carry;
            digits[i] = static_cast<char>('0' + cur % 10);
            carry = cur / 10;
        }
        while (carry) {
            digits.insert(digits.begin(), static_cast<char>('0' + carry % 10));
            carry /= 10;
        }
    }
    return digits;
}
std::optional<std::string> instagram_pk_id_of(const Value* pk) {
    if (!pk) return std::nullopt;
    auto s = str_or_none(*pk);
    if (!s || s->empty()) return std::nullopt;
    return instagram_pk_to_id(*s);
}

// InstagramBaseIE._get_count / _get_dimension.
std::optional<long long> instagram_get_count(
    const Value& media, const std::string& kind,
    const std::vector<std::string>& keys) {
    if (const Value* k = jget(media, kind))
        if (auto c = trav_int(jget(*k, "count"))) return c;
    for (const std::string& key : keys) {
        if (const Value* e = jget(media, "edge_media_" + key))
            if (auto c = trav_int(jget(*e, "count"))) return c;
    }
    return std::nullopt;
}
std::optional<long long> instagram_get_dimension(ExtractContext& ctx,
                                                 const std::string& name,
                                                 const Value& media,
                                                 const std::string& webpage = "") {
    if (const Value* dims = jget(media, "dimensions"))
        if (auto d = trav_int(jget(*dims, name))) return d;
    auto meta = html_search_meta({"og:video:" + name, "video:" + name}, webpage,
                                 std::nullopt, nonfatal_opts(ctx));
    if (!meta) return std::nullopt;
    return int_or_none(Value(*meta));
}

// InstagramBaseIE._extract_nodes.
Value instagram_extract_nodes(ExtractContext& ctx, const Value& nodes,
                              bool is_direct = false) {
    Value entries = Value::array({});
    if (!nodes.is_array()) return entries;
    int idx = 0;
    for (const Value& node : nodes.as_array()) {
        ++idx;
        if (!node.is_object()) continue;
        bool is_video = jstr(node, "__typename").value_or("") == "GraphVideo" ||
                        (jget(node, "is_video") && jget(node, "is_video")->is_bool() &&
                         jget(node, "is_video")->as_bool());
        if (!is_video) continue;
        auto video_id = jstr(node, "shortcode");
        Value info = Value::object({});
        if (is_direct) {
            info.set("id", str_or_null(video_id ? video_id
                                                : jstr_or_num(node, "id")));
            info.set("url", str_or_null(jstr(node, "video_url")));
            info.set("width",
                     ll_or_null(instagram_get_dimension(ctx, "width", node)));
            info.set("height",
                     ll_or_null(instagram_get_dimension(ctx, "height", node)));
            info.set("http_headers",
                     Value::object({{"Referer", Value("https://www.instagram.com/")}}));
        } else if (!video_id) {
            continue;
        } else {
            info.set("_type", Value("url"));
            info.set("ie_key", Value("Instagram"));
            info.set("id", Value(*video_id));
            info.set("url", Value("https://instagram.com/p/" + *video_id));
        }
        auto title = jstr(node, "title");
        if (!title && is_direct) title = "Video " + std::to_string(idx);
        info.set("title", str_or_null(title));
        std::optional<std::string> description;
        if (const Value* cap = jget(node, "edge_media_to_caption"))
            if (const Value* edges = jget(*cap, "edges");
                edges && edges->is_array() && !edges->as_array().empty())
                if (const Value* n = jget(edges->as_array()[0], "node"))
                    description = jstr(*n, "text");
        info.set("description", str_or_null(description));
        std::optional<std::string> thumbnail;
        for (const char* key : {"display_url", "thumbnail_src", "display_src"}) {
            thumbnail = trav_url(jget(node, key));
            if (thumbnail) break;
        }
        info.set("thumbnail", str_or_null(thumbnail));
        info.set("duration", num_or_null(trav_float(jget(node, "video_duration"))));
        info.set("timestamp",
                 ll_or_null(trav_int(jget(node, "taken_at_timestamp"))));
        info.set("view_count",
                 ll_or_null(trav_int(jget(node, "video_view_count"))));
        info.set("comment_count",
                 ll_or_null(instagram_get_count(
                     node, "comments",
                     {"preview_comment", "to_comment", "to_parent_comment"})));
        info.set("like_count",
                 ll_or_null(instagram_get_count(node, "likes", {"preview_like"})));
        entries.as_array().push_back(info);
    }
    return entries;
}

// InstagramBaseIE._extract_product_media.
Value instagram_extract_product_media(ExtractContext& ctx,
                                      const Value& product_media) {
    auto video_id = instagram_pk_id_of(jget(product_media, "pk"));
    Value formats = Value::array({});
    if (const Value* versions = jget(product_media, "video_versions");
        versions && versions->is_array()) {
        for (const Value& v : versions->as_array()) {
            if (!v.is_object()) continue;
            auto url = trav_url(jget(v, "url"));
            if (!url) continue;
            Value fmt = Value::object({{"url", Value(*url)}});
            // format_id: ('id', {str}) else ('type', {int}, {str_or_none})
            std::optional<std::string> format_id;
            if (const Value* idv = jget(v, "id"); idv && idv->is_string())
                format_id = idv->as_string();
            if (!format_id) {
                if (auto t = trav_int(jget(v, "type")))
                    format_id = std::to_string(*t);
            }
            set_if(fmt, "format_id", format_id);
            set_if_ll(fmt, "width", trav_int(jget(v, "width")));
            set_if_ll(fmt, "height", trav_int(jget(v, "height")));
            formats.as_array().push_back(fmt);
        }
    }
    // format_info applied to every format (vcodec / acodec).
    std::optional<std::string> vcodec = jstr(product_media, "video_codec");
    std::optional<std::string> acodec;
    if (const Value* ha = jget(product_media, "has_audio");
        ha && ha->is_bool() && !ha->as_bool())
        acodec = "none";
    for (Value& fmt : formats.as_array()) {
        set_if(fmt, "vcodec", vcodec);
        set_if(fmt, "acodec", acodec);
    }
    if (auto dash = jstr(product_media, "video_dash_manifest")) {
        if (auto doc = parse_xml(*dash)) {
            ManifestOpts opts;
            opts.mpd_id = "dash";
            for (auto& f : parse_mpd_formats(*doc, "dash", "", std::nullopt,
                                            ctx.manifest_deps(),
                                            opts))
                formats.as_array().push_back(f);
        }
    }
    Value info = Value::object({});
    info.set("id", str_or_null(video_id));
    info.set("formats", formats);
    set_if_num(info, "duration", trav_float(jget(product_media, "video_duration")));
    Value thumbnails = Value::array({});
    if (const Value* iv = jget(product_media, "image_versions2"))
        if (const Value* cands = jget(*iv, "candidates");
            cands && cands->is_array()) {
            for (const Value& c : cands->as_array()) {
                if (!c.is_object()) continue;
                auto url = trav_url(jget(c, "url"));
                if (!url) continue;
                Value thumb = Value::object({{"url", Value(*url)}});
                set_if_ll(thumb, "width", trav_int(jget(c, "width")));
                // 'height': 'height' is a plain traverse (no int cast).
                if (const Value* h = jget(c, "height")) thumb.set("height", *h);
                thumbnails.as_array().push_back(thumb);
            }
        }
    std::reverse(thumbnails.as_array().begin(), thumbnails.as_array().end());
    info.set("thumbnails", thumbnails);
    return info;
}

// InstagramBaseIE._get_comments.
Value instagram_get_comments(ExtractContext& ctx, const std::string& video_id) {
    auto comments_info = ctx.json(
        kInstagramApiBase + "/media/" + instagram_id_to_pk(video_id) +
            "/comments/?can_support_threading=true&permalink_enabled=false",
        video_id, false, std::string("Comments extraction failed"), {},
        instagram_api_headers());
    Value comments = Value::array({});
    if (!comments_info) return comments;
    const Value* comment_data = nullptr;
    if (const Value* e = jget(*comments_info, "edge_media_to_parent_comment"))
        comment_data = jget(*e, "edges");
    if (!comment_data) comment_data = jget(*comments_info, "comments");
    if (!comment_data || !comment_data->is_array()) return comments;
    for (const Value& cd : comment_data->as_array()) {
        if (!cd.is_object()) continue;
        const Value* node = jget(cd, "node");
        const Value* user = jget(cd, "user");
        auto pick_str = [&](const std::string& node_key,
                            const std::string& user_key) {
            if (node)
                if (const Value* owner = jget(*node, "owner"))
                    if (auto s = jstr(*owner, node_key)) return s;
            if (user) return jstr(*user, user_key);
            return std::optional<std::string>();
        };
        Value comment = Value::object({});
        comment.set("author", str_or_null(pick_str("username", "username")));
        std::optional<std::string> author_id;
        if (node)
            if (const Value* owner = jget(*node, "owner"))
                author_id = jstr_or_num(*owner, "id");
        if (!author_id && user) author_id = jstr_or_num(*user, "pk");
        comment.set("author_id", str_or_null(author_id));
        auto author_thumb = pick_str("profile_pic_url", "profile_pic_url");
        comment.set("author_thumbnail",
                    str_or_null(author_thumb ? url_or_none(*author_thumb)
                                             : std::nullopt));
        std::optional<std::string> cid;
        if (node) cid = jstr_or_num(*node, "id");
        if (!cid) cid = jstr_or_num(cd, "pk");
        comment.set("id", str_or_null(cid));
        std::optional<std::string> text;
        if (node) text = jstr(*node, "text");
        if (!text) text = jstr(cd, "text");
        comment.set("text", str_or_null(text));
        std::optional<long long> like_count;
        if (node)
            if (const Value* liked = jget(*node, "edge_liked_by"))
                like_count = trav_int(jget(*liked, "count"));
        if (!like_count) like_count = trav_int(jget(cd, "comment_like_count"));
        comment.set("like_count", ll_or_null(like_count));
        std::optional<long long> timestamp;
        if (node) timestamp = trav_int(jget(*node, "created_at"));
        if (!timestamp) timestamp = trav_int(jget(cd, "created_at"));
        comment.set("timestamp", ll_or_null(timestamp));
        comments.as_array().push_back(comment);
    }
    return comments;
}

// InstagramBaseIE._extract_product. The '__post_extractor' lazy
// comments callable is not ported (omitted); carousel comments are
// fetched eagerly when getcomments is set, like Python.
Value instagram_extract_product(ExtractContext& ctx, Value product_info,
                                const std::optional<std::string>& video_id,
                                bool get_comments = true) {
    if (product_info.is_array() && !product_info.as_array().empty())
        product_info = product_info.as_array()[0];
    Value info = Value::object({});
    info.set("id", str_or_null(video_id));
    const Value* user = jget(product_info, "user");
    std::optional<std::string> username = user ? jstr(*user, "username")
                                               : std::nullopt;
    info.set("title",
             str_or_null(username ? std::optional<std::string>(
                                        "Video by " + *username)
                                  : std::nullopt));
    // traverse_obj overrides / fills.
    if (auto id = instagram_pk_id_of(jget(product_info, "pk")))
        info.set("id", Value(*id));
    set_if(info, "title", jstr(product_info, "title"));
    if (const Value* caption = jget(product_info, "caption"))
        set_if(info, "description", jstr(*caption, "text"));
    set_if(info, "channel", username);
    if (user) {
        set_if(info, "uploader_id", jstr_or_num(*user, "pk"));
        set_if(info, "uploader", jstr(*user, "full_name"));
    }
    set_if_ll(info, "timestamp", trav_int(jget(product_info, "taken_at")));
    set_if_ll(info, "view_count", trav_int(jget(product_info, "view_count")));
    set_if_ll(info, "like_count", trav_int(jget(product_info, "like_count")));
    set_if_ll(info, "comment_count",
              trav_int(jget(product_info, "comment_count")));
    info.set("http_headers",
             Value::object({{"Referer", Value("https://www.instagram.com/")}}));

    const Value* carousel = jget(product_info, "carousel_media");
    if (carousel && carousel->is_array() && !carousel->as_array().empty()) {
        std::optional<Value> comments;
        bool want_comments = false;
        if (const Value* gc = ctx.params.find("getcomments"))
            want_comments = gc->truthy();
        if (get_comments && want_comments) {
            auto id = jstr(info, "id");
            comments = instagram_get_comments(ctx, id.value_or(""));
        }
        Value entries = Value::array({});
        for (const Value& media : carousel->as_array()) {
            if (!media.is_object()) continue;
            Value entry = info.shallow_copy();
            Value media_info = instagram_extract_product_media(ctx, media);
            for (const auto& [k, v] : media_info.as_object()) entry.set(k, v);
            entry.set("comments", comments ? *comments : Value());
            entries.as_array().push_back(entry);
        }
        Value playlist = Value::object({{"_type", Value("playlist")}});
        for (const auto& [k, v] : info.as_object()) playlist.set(k, v);
        auto channel = jstr(info, "channel");
        playlist.set("title",
                     str_or_null(channel ? std::optional<std::string>(
                                               "Post by " + *channel)
                                         : std::nullopt));
        playlist.set("entries", entries);
        return playlist;
    }
    Value media_info = instagram_extract_product_media(ctx, product_info);
    for (const auto& [k, v] : media_info.as_object()) info.set(k, v);
    return info;
}

IE_CLASS(InstagramIOSIE, "InstagramIOS",
         R"RE(instagram://media\?id=(?P<id>[\d_]+))RE")
    std::string video_id = instagram_pk_to_id(match_id(url).value_or(""));
    return url_result("http://instagram.com/tv/" + video_id,
                      std::string("Instagram"), video_id);
IE_END

// Python's (?!share/) and reels?(?!/audio/) lookaheads are rewritten
// as explicit not-"share" / not-"audio" segment alternations
// (PyRegex has no lookahead). The reel id lands in id2/id3, so
// InfoExtractor::match_id (which reads the 'id' group) returns
// nullopt for reel URLs, unlike Python's single id group.
IE_CLASS(InstagramIE, "Instagram",
         R"IG((?P<url>https?://(?:www\.)?instagram\.com(?:/(?:[^/?#]{1,4}|[^/?#]{6,}|[^/?#s][^/?#]{4}|s[^/?#h][^/?#]{3}|sh[^/?#a][^/?#]{2}|sha[^/?#r][^/?#]|shar[^/?#e]))?/(?:(?:p|tv)/(?P<id>[^/?#&]+)|reels?/(?:(?P<id2>[^/?#&]{1,4}|[^/?#&]{6,}|[^/?#&a][^/?#&]{4}|a[^/?#&u][^/?#&]{3}|au[^/?#&d][^/?#&]{2}|aud[^/?#&i][^/?#&]|audi[^/?#&o])(?:[/?#&]|$)|(?P<id3>audio)(?:[?#&]|$)))))IG")
    auto [named, groups] = match_valid_url(url);
    std::string video_id = named.count("id") ? named["id"]
                             : named.count("id2") ? named["id2"] : named["id3"];
    std::string post_url = named["url"];
    std::string media_id = instagram_id_to_pk(video_id);

    auto api_check = ctx.json(
        kInstagramApiBase + "/web/get_ruling_for_content/", video_id, false,
        std::nullopt, {{"content_type", "MEDIA"}, {"target_id", media_id}},
        instagram_api_headers());
    Value api_check_obj = api_check ? *api_check : Value::object({});
    // Placeholder csrftoken assumed (see header note); Python warns and
    // drops it when api_check status is not ok.
    std::optional<std::string> csrf_token = kInstagramCsrfToken;
    if (jstr(api_check_obj, "status").value_or("") != "ok") csrf_token.reset();

    auto headers = instagram_api_headers();
    headers["X-FB-Friendly-Name"] =
        "PolarisLoggedOutDesktopWWWPostRootContentQuery";
    if (csrf_token) headers["X-CSRFToken"] = *csrf_token;
    headers["X-FB-LSD"] = kInstagramLsdToken;
    headers["X-Requested-With"] = "XMLHttpRequest";
    headers["Referer"] = post_url;
    Value variables = Value::object({{"media_id", Value(media_id)}});
    auto response = post_json(
        ctx, "https://www.instagram.com/api/graphql", video_id,
        form_body({{"lsd", kInstagramLsdToken},
                   {"fb_api_caller_class", "RelayModern"},
                   {"fb_api_req_friendly_name",
                    "PolarisLoggedOutDesktopWWWPostRootContentQuery"},
                   {"server_timestamps", "true"},
                   {"variables", variables.dump()},
                   {"doc_id", "27130156389949648"}}),
        false, headers);

    const Value* media = nullptr;
    const Value* product_info = nullptr;
    auto pick_product = [&](const Value* media_v) {
        media = media_v;
        product_info = media_v ? jget(*media_v, "if_not_gated_logged_out")
                               : nullptr;
        if (product_info && !product_info->is_object()) product_info = nullptr;
    };
    if (response)
        if (const Value* data = jget(*response, "data"))
            pick_product(jget(*data, "xig_polaris_media"));

    Value media_holder;
    if (!product_info) {
        std::string error = join_nonempty(
            {jstr(api_check_obj, "title"), jstr(api_check_obj, "description")},
            ": ");
        if (contains(error, "Restricted Video"))
            raise_login_required(error, "cookies");
        if (!error.empty()) throw ExtractorError(error, true);
        if (video_id.size() > 28)
            raise_login_required(
                "This content is only available for registered users who follow "
                "this account",
                "cookies");
        auto res = request_webpage(
            ctx.fetch, "https://www.instagram.com/p/" + video_id, video_id,
            std::nullopt, true);
        // _is_login_redirect(final_url)
        std::string final_path = res->final_url;
        if (size_t scheme = final_path.find("://"); scheme != std::string::npos) {
            size_t slash = final_path.find('/', scheme + 3);
            final_path = slash == std::string::npos ? "/"
                                                    : final_path.substr(slash);
        }
        std::string path_only = final_path.substr(0, final_path.find_first_of("?#"));
        if (starts_with(path_only, "/accounts/login") || path_only == "/")
            raise_login_required(
                "The webpage request was redirected to the login page. "
                "You have exceeded the rate-limit for accessing posts anonymously",
                "cookies");
        // SJS data: Python traverses an exact RelayPrefetchedStreamCache
        // path; here every data-sjs script is parsed and searched
        // recursively for xig_polaris_media (deviation: a media dict
        // elsewhere in the payload would also be found).
        std::function<const Value*(const Value&)> find_media =
            [&](const Value& v) -> const Value* {
            if (v.is_object()) {
                if (const Value* m = jget(v, "xig_polaris_media");
                    m && m->is_object())
                    return m;
                for (const auto& [k, child] : v.as_object())
                    if (const Value* found = find_media(child)) return found;
            } else if (v.is_array()) {
                for (const Value& child : v.as_array())
                    if (const Value* found = find_media(child)) return found;
            }
            return nullptr;
        };
        for (const auto& m : findall_regex(
                 R"RE(<script\b[^>]+\bdata-sjs>(\{.+?\})</script>)RE",
                 res->content)) {
            if (m.size() < 2) continue;
            auto parsed = parse_json_ie(m[1], video_id, nullptr, false);
            if (!parsed) continue;
            if (const Value* found = find_media(*parsed)) {
                media_holder = *found;
                pick_product(&media_holder);
                break;
            }
        }
    }
    if (!product_info) {
        throw ExtractorError(
            "Instagram sent an empty media response. Check if this post is "
            "accessible in your browser without being logged-in. If it is not, "
            "then use --cookies-from-browser or --cookies for the "
            "authentication. See  "
            "https://github.com/yt-dlp/yt-dlp/wiki/FAQ#how-do-i-pass-cookies-to-yt-dlp  "
            "for how to manually pass cookies. Otherwise, if the post is "
            "accessible in browser without being logged-in, please report "
            "this issue on  https://github.com/yt-dlp/yt-dlp/issues?q= , "
            "filling out the appropriate issue template. Confirm you are on "
            "the latest version using  yt-dlp -U",
            true);
    }
    Value info = instagram_extract_product(ctx, *product_info, video_id, false);
    bool is_playlist = jstr(info, "_type").value_or("") == "playlist";
    const Value* formats = jget(info, "formats");
    if (!is_playlist && (!formats || !formats->truthy())) {
        bool ignore = false;
        if (const Value* v = ctx.params.find("ignore_no_formats_error"))
            ignore = v->truthy();
        if (!ignore)
            throw ExtractorError("There is no video in this post", true);
    }
    Value comments = Value::array({});
    if (media)
        if (const Value* conn = jget(*media, "comments_connection"))
            if (const Value* edges = jget(*conn, "edges");
                edges && edges->is_array()) {
                for (const Value& edge : edges->as_array()) {
                    const Value* node = jget(edge, "node");
                    if (!node || !node->is_object()) continue;
                    if (!jstr(*node, "text")) continue;
                    const Value* user = jget(*node, "user");
                    Value comment = Value::object({});
                    set_if(comment, "author",
                           user ? jstr(*user, "username") : std::nullopt);
                    set_if(comment, "author_id",
                           user ? jstr_or_num(*user, "pk") : std::nullopt);
                    set_if(comment, "id", jstr_or_num(*node, "pk"));
                    set_if(comment, "text", jstr(*node, "text"));
                    set_if_ll(comment, "timestamp",
                              trav_int(jget(*node, "created_at")));
                    set_if_ll(comment, "like_count",
                              trav_int(jget(*node, "comment_like_count")));
                    comments.as_array().push_back(comment);
                }
            }
    if (is_playlist) {
        if (Value* entries = info.find("entries"))
            for (Value& entry : entries->as_array())
                entry.set("comments", comments);
    } else {
        info.set("comments", comments);
    }
    return info;
IE_END

// InstagramPlaylistBaseIE shared by InstagramUser / InstagramTag.
// Python retries GIS templates only on HTTP 403; the injected fetcher
// reports no status, so any fetch failure retries the next template
// (deviation). The rhx_gis fallback hash is a hardcoded value
// upstream and is replaced by a placeholder.
Value instagram_playlist_extract(ExtractContext& ctx, const std::string& url,
                                 const std::string& item_id,
                                 const std::string& query_hash, bool is_tag) {
    std::string webpage = ctx.webpage(url, item_id).value_or("");
    std::string shared = rx_fatal(
        ctx, {R"RE(sharedData\s*=\s*({.+?})\s*;\s*[<\n])RE"}, webpage, "data");
    auto data_opt = parse_json_ie(shared, item_id);
    Value data = data_opt ? *data_opt : Value::object({});
    std::string csrf_token;
    if (const Value* config = jget(data, "config"))
        csrf_token = jstr(*config, "csrf_token").value_or("");
    std::string rhx_gis = jstr(data, "rhx_gis").value_or("PLACEHOLDER");

    Value query_vars = Value::object({});
    if (const Value* entry_data = jget(data, "entry_data")) {
        if (is_tag) {
            if (const Value* pages = jget(*entry_data, "TagPage");
                pages && pages->is_array() && !pages->as_array().empty())
                if (const Value* gql = jget(pages->as_array()[0], "graphql"))
                    if (const Value* hashtag = jget(*gql, "hashtag"))
                        set_if(query_vars, "tag_name", jstr(*hashtag, "name"));
        } else {
            if (const Value* pages = jget(*entry_data, "ProfilePage");
                pages && pages->is_array() && !pages->as_array().empty())
                if (const Value* gql = jget(pages->as_array()[0], "graphql"))
                    if (const Value* user = jget(*gql, "user"))
                        if (const Value* id = jget(*user, "id"))
                            query_vars.set("id", *id);
        }
    }

    std::string user_agent = "PLACEHOLDER";
    if (const Value* hh = ctx.params.find("http_headers"))
        if (auto ua = jstr(*hh, "User-Agent")) user_agent = *ua;

    Value entries = Value::array({});
    std::string cursor;
    std::optional<std::string> gis_tmpl_cached;
    for (int page_num = 1;; ++page_num) {
        Value variables = Value::object({
            {"first", Value(12)},
            {"after", Value(cursor)},
        });
        for (const auto& [k, v] : query_vars.as_object()) variables.set(k, v);
        std::string variables_str = variables.dump();
        std::vector<std::string> gis_tmpls =
            gis_tmpl_cached
                ? std::vector<std::string>{*gis_tmpl_cached}
                : std::vector<std::string>{
                      rhx_gis, "", rhx_gis + ":" + csrf_token,
                      rhx_gis + ":" + csrf_token + ":" + user_agent};
        const Value* media = nullptr;
        Value json_holder;
        for (size_t i = 0; i < gis_tmpls.size(); ++i) {
            auto json_data = ctx.json(
                "https://www.instagram.com/graphql/query/", item_id, false,
                std::nullopt,
                {{"query_hash", query_hash}, {"variables", variables_str}},
                {{"X-Requested-With", "XMLHttpRequest"},
                 {"X-Instagram-GIS",
                  md5_hex(gis_tmpls[i] + ":" + variables_str)}});
            if (!json_data) {
                if (i + 1 < gis_tmpls.size()) continue;
                throw ExtractorError("Unable to download webpage", false, "",
                                     item_id);
            }
            json_holder = *json_data;
            if (const Value* d = jget(json_holder, "data")) {
                if (is_tag) {
                    if (const Value* hashtag = jget(*d, "hashtag"))
                        media = jget(*hashtag, "edge_hashtag_to_media");
                } else {
                    if (const Value* user = jget(*d, "user"))
                        media = jget(*user, "edge_owner_to_timeline_media");
                }
            }
            gis_tmpl_cached = gis_tmpls[i];
            break;
        }
        Value nodes = Value::array({});
        if (media)
            if (const Value* edges = jget(*media, "edges");
                edges && edges->is_array())
                for (const Value& edge : edges->as_array())
                    if (const Value* node = jget(edge, "node");
                        node && node->is_object())
                        nodes.as_array().push_back(*node);
        if (nodes.as_array().empty()) break;
        Value page_entries = instagram_extract_nodes(ctx, nodes);
        for (auto& e : page_entries.as_array())
            entries.as_array().push_back(e);
        bool has_next = false;
        std::optional<std::string> end_cursor;
        if (media)
            if (const Value* page_info = jget(*media, "page_info")) {
                if (const Value* hnp = jget(*page_info, "has_next_page"))
                    has_next = hnp->truthy();
                end_cursor = jstr(*page_info, "end_cursor");
            }
        if (!has_next || !end_cursor) break;
        cursor = *end_cursor;
    }
    return playlist_result(entries, item_id, item_id);
}

class InstagramUserIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "InstagramUser"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?instagram\.com/(?P<id>[^/]{2,})/?(?:$|[?#]))RE";
    }
    bool working() const override { return false; }  // _WORKING = False
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string item_id = match_id(url).value_or("");
        // _QUERY_HASH is a 1-tuple upstream; urlencode doseq flattens it.
        return instagram_playlist_extract(
            ctx, url, item_id, "42323d64886122307be10013ad2dcc44", false);
    }
};

IE_CLASS(InstagramTagIE, "InstagramTag",
         R"RE(https?://(?:www\.)?instagram\.com/explore/tags/(?P<id>[^/]+))RE")
    std::string item_id = match_id(url).value_or("");
    return instagram_playlist_extract(
        ctx, url, item_id, "f92f56d47dc7a55b606908374b43a314", true);
IE_END

IE_CLASS(InstagramStoryIE, "InstagramStory",
         R"RE(https?://(?:www\.)?instagram\.com/stories/(?P<user>[^/?#]+)(?:/(?P<id>\d+))?)RE")
    auto [named, groups] = match_valid_url(url);
    std::string username = named["user"];
    std::optional<std::string> story_id;
    if (named.count("id")) story_id = named["id"];
    if (username == "highlights" && !story_id)
        throw ExtractorError("Input URL is missing a highlight ID", true);
    std::string display_id = story_id.value_or(username);
    std::string story_info = ctx.webpage(url, display_id).value_or("");
    Value user_info = search_json(R"RE("user":)RE", story_info, "user info",
                                  display_id, "", R"({(?s:.+)})", false,
                                  Value(), nullptr, ctx.warn);
    if (!user_info.truthy()) raise_login_required("This content is unreachable",
                                                  "cookies");
    std::optional<std::string> user_id;
    if (user_info.is_object()) {
        user_id = jstr_or_num(user_info, "pk");
        if (!user_id) user_id = jstr_or_num(user_info, "id");
    }
    std::string story_info_url;
    if (username == "highlights") {
        story_info_url = "highlight:" + story_id.value_or("");
    } else {
        if (!user_id) throw ExtractorError("Unable to extract user id");
        story_info_url = *user_id;
    }
    auto reels_resp = ctx.json(
        kInstagramApiBase + "/feed/reels_media/?reel_ids=" + story_info_url,
        display_id, false, std::string(""), {}, instagram_api_headers());
    const Value* videos = reels_resp ? jget(*reels_resp, "reels") : nullptr;
    if (!videos || !videos->truthy())
        raise_login_required("You need to log in to access this content",
                             "cookies");
    Value videos_holder = *videos;
    auto reel_for = [&](const std::string& key) -> const Value* {
        return jget(videos_holder, key);
    };
    Value reel_user = Value::object({});
    if (user_id)
        if (const Value* reel = reel_for(*user_id))
            if (const Value* u = jget(*reel, "user"); u && u->is_object())
                reel_user = *u;
    std::optional<std::string> full_name;
    if (story_id)
        if (const Value* reel = reel_for("highlight:" + *story_id))
            if (const Value* u = jget(*reel, "user"))
                full_name = jstr(*u, "full_name");
    if (!full_name && user_id)
        if (const Value* reel = reel_for(*user_id))
            if (const Value* u = jget(*reel, "user"))
                full_name = jstr(*u, "full_name");
    std::optional<std::string> story_title;
    if (story_id)
        if (const Value* reel = reel_for("highlight:" + *story_id))
            story_title = jstr(*reel, "title");
    if (!story_title) story_title = "Story by " + username;
    const Value* highlights = nullptr;
    if (story_id)
        if (const Value* reel = reel_for("highlight:" + *story_id))
            highlights = jget(*reel, "items");
    if (!highlights && user_id)
        if (const Value* reel = reel_for(*user_id))
            highlights = jget(*reel, "items");
    Value info_data = Value::array({});
    if (highlights && highlights->is_array()) {
        for (Value highlight : highlights->as_array()) {
            if (!highlight.is_object()) continue;
            Value merged_user = Value::object({});
            if (const Value* u = jget(highlight, "user"); u && u->is_object())
                merged_user = *u;
            for (const auto& [k, v] : reel_user.as_object())
                merged_user.set(k, v);
            highlight.set("user", merged_user);
            Value highlight_data =
                instagram_extract_product(ctx, highlight, std::nullopt);
            const Value* formats = jget(highlight_data, "formats");
            if (formats && formats->truthy()) {
                Value entry = Value::object({
                    {"uploader", str_or_null(full_name)},
                    {"uploader_id", str_or_null(user_id)},
                });
                Value filtered = filter_dict(highlight_data);
                for (const auto& [k, v] : filtered.as_object())
                    entry.set(k, v);
                info_data.as_array().push_back(entry);
            }
        }
    }
    if (username != "highlights" && story_id &&
        !yes_playlist(ctx.params, username, story_id)) {
        std::string wanted = instagram_pk_to_id(*story_id);
        for (const Value& entry : info_data.as_array())
            if (jstr(entry, "id").value_or("") == wanted) return entry;
        return Value();
    }
    return playlist_result(info_data, story_id, story_title);
IE_END

// =====================================================================
// vk.py
// =====================================================================

// VKBaseIE._perform_login (netrc credentials, cp1251 form) is not
// ported; extraction proceeds logged-out, like the oracle. The JS
// challenge in _download_webpage_handle is ported via jsinterp.
std::optional<FetchResult> vk_download_handle(
    ExtractContext& ctx, const std::string& url,
    const std::optional<std::string>& video_id, bool fatal = true,
    const std::optional<std::string>& data = std::nullopt,
    const std::map<std::string, std::string>& headers = {},
    const std::map<std::string, std::string>& query = {}) {
    auto res = request_webpage(ctx.fetch, url, video_id, std::nullopt, false,
                               data, headers, query);
    if (!res) {
        if (fatal)
            throw ExtractorError("Unable to download webpage", false, "",
                                 video_id);
        return std::nullopt;
    }
    std::string challenge_url = res->final_url;
    std::string path = challenge_url;
    if (size_t scheme = path.find("://"); scheme != std::string::npos) {
        size_t slash = path.find('/', scheme + 3);
        path = slash == std::string::npos ? "/" : path.substr(slash);
    }
    path = path.substr(0, path.find_first_of("?#"));
    if (path != "/challenge.html") return res;

    std::string challenge_hash;
    QueryParams challenge_qs = parse_qs(challenge_url);
    if (const auto* h = challenge_qs.get("hash429"); h && !h->empty())
        challenge_hash = h->back();
    if (challenge_hash.empty())
        throw ExtractorError("Unable to extract challenge hash");
    std::string func_code = rx_fatal(
        ctx,
        {R"RE((?s)var\s+salt\s*=\s*\(\s*function\s*\(\)\s*(\{.+?\})\s*\)\(\);\s*var\s+hash)RE"},
        res->content, "JS challenge salt function");
    JSInterpreter jsi("function salt() " + func_code);
    std::string salt = jsi.call_function("salt").js_str();
    std::string key_hash = md5_hex(challenge_hash + ":" + salt);
    request_webpage(ctx.fetch,
                    update_url_query(challenge_url, {{"key", {key_hash}}}),
                    video_id, std::nullopt, true);
    return request_webpage(ctx.fetch, url, video_id, std::nullopt, true, data,
                           headers, query);
}
std::optional<std::string> vk_webpage(ExtractContext& ctx,
                                      const std::string& url,
                                      const std::optional<std::string>& video_id,
                                      bool fatal = true) {
    auto res = vk_download_handle(ctx, url, video_id, fatal);
    if (!res) return std::nullopt;
    return res->content;
}
// VKBaseIE._download_payload.
Value vk_download_payload(
    ExtractContext& ctx, const std::string& path,
    const std::optional<std::string>& video_id,
    std::vector<std::pair<std::string, std::string>> data, bool fatal = true) {
    std::string endpoint = "https://vk.com/" + path + ".php";
    data.push_back({"al", "1"});
    auto res = vk_download_handle(
        ctx, endpoint, video_id, fatal, form_body(data),
        {{"Referer", endpoint}, {"X-Requested-With", "XMLHttpRequest"}});
    if (!res) return Value();
    auto parsed = parse_json_ie(res->content, video_id, nullptr, fatal);
    if (!parsed) return Value();
    const Value* payload_tuple = jget(*parsed, "payload");
    if (!payload_tuple || !payload_tuple->is_array() ||
        payload_tuple->as_array().size() < 2)
        throw ExtractorError("Unable to extract payload");
    const Value& code = payload_tuple->as_array()[0];
    Value payload = payload_tuple->as_array()[1];
    if (code.is_string() && code.as_string() == "3")
        raise_login_required("This video is only available for registered users",
                             "any", "vk");
    if (code.is_string() && code.as_string() == "8") {
        std::string msg;
        if (payload.is_array() && !payload.as_array().empty() &&
            payload.as_array()[0].is_string()) {
            std::string raw = payload.as_array()[0].as_string();
            if (raw.size() >= 2) raw = raw.substr(1, raw.size() - 2);
            msg = clean_html(raw).value_or("");
        }
        throw ExtractorError(msg, true);
    }
    return payload;
}

// Embed detection for VKIE: the _EMBED_REGEXes of Youtube / Vimeo /
// Dailymotion / Odnoklassniki / Sibnet, reduced to their main forms
// (those extractors are not exposed as core helpers). Smuggled
// referrer data (Vimeo / Odnoklassniki) is not reproduced.
std::optional<std::string> vk_embed_url(
    ExtractContext& ctx, const std::vector<std::string>& patterns,
    const std::string& webpage, size_t group = 2) {
    for (const std::string& pat : patterns) {
        for (const auto& m : findall_regex(pat, webpage)) {
            if (m.size() > group && !m[group].empty())
                return unescape_html(m[group]);
        }
    }
    (void)ctx;
    return std::nullopt;
}

IE_CLASS(VKIE, "VK",
         R"RE(https?://(?:(?:(?:(?:m|new|vksport)\.)?vk(?:(?:video)?\.ru|\.com)/video_|(?:www\.)?daxab\.com/)ext\.php\?(?P<embed_query>.*?\boid=(?P<oid>-?\d+).*?\bid=(?P<id>\d+).*)|(?:(?:(?:m|new|vksport)\.)?vk(?:(?:video)?\.ru|\.com)/(?:.+?\?.*?z=)?(?:video|clip)|(?:www\.)?daxab\.com/embed/)(?P<videoid>-?\d+_\d+)(?:.*\blist=(?P<list_id>([\da-f]+)|(ln-[\da-zA-Z]+)))?))RE")
    auto [named, groups] = match_valid_url(url);
    std::string video_id;
    std::string info_page;
    Value mv_data = Value::object({});
    Value player = Value::object({});
    if (named.count("videoid")) {
        video_id = named["videoid"];
        std::vector<std::pair<std::string, std::string>> data = {
            {"act", "show"}, {"video", video_id}};
        if (named.count("list_id")) data.push_back({"list", named["list_id"]});
        Value payload = vk_download_payload(ctx, "al_video", video_id, data);
        if (!payload.is_array() || payload.as_array().size() < 2)
            throw ExtractorError("Unable to extract payload");
        info_page = payload.as_array()[1].is_string()
                        ? payload.as_array()[1].as_string()
                        : "";
        const Value& opts = payload.as_array().back();
        if (const Value* mv = jget(opts, "mvData"); mv && mv->is_object())
            mv_data = *mv;
        if (const Value* pl = jget(opts, "player"); pl && pl->is_object())
            player = *pl;
    } else {
        video_id = named["oid"] + "_" + named["id"];
        info_page = vk_webpage(ctx,
                               "https://vk.com/video_ext.php?" +
                                   named["embed_query"],
                               video_id)
                        .value_or("");
        auto error_message = html_rx_opt(
            ctx,
            {R"RE((?s)<!><div[^>]+class="video_layer_message"[^>]*>(.+?)</div>)RE",
             R"RE((?s)<div[^>]+id="video_ext_msg"[^>]*>(.+?)</div>)RE"},
            info_page, "error message");
        if (error_message) throw ExtractorError(*error_message, true);
        if (rx_opt(ctx, {R"RE(<!>/login\.php\?.*\bact=security_check)RE"},
                   info_page, "security check")) {
            throw ExtractorError(
                "You are trying to log in from an unusual location. You should "
                "confirm ownership at vk.com to log in with this IP.",
                true);
        }
        static const std::vector<std::pair<std::string, std::string>> kErrors = {
            {R"RE(>Видеозапись .*? была изъята из публичного доступа в связи с обращением правообладателя.<)RE",
             "Video %s has been removed from public access due to rightholder complaint."},
            {R"RE(>The video .*? was removed from public access by request of the copyright holder.<)RE",
             "Video %s has been removed from public access due to rightholder complaint."},
            {R"RE(<!>Please log in or <)RE",
             "Video %s is only available for registered users, use --username "
             "and --password options to provide account credentials."},
            {R"RE(<!>Unknown error)RE", "Video %s does not exist."},
            {R"RE(<!>Видео временно недоступно)RE",
             "Video %s is temporarily unavailable."},
            {R"RE(<!>Access denied)RE", "Access denied to video %s."},
            {R"RE(<!>Видеозапись недоступна, так как её автор был заблокирован.)RE",
             "Video %s is no longer available, because its author has been blocked."},
            {R"RE(<!>This video is no longer available, because its author has been blocked.)RE",
             "Video %s is no longer available, because its author has been blocked."},
            {R"RE(<!>This video is no longer available, because it has been deleted.)RE",
             "Video %s is no longer available, because it has been deleted."},
            {R"RE(<!>The video .+? is not available in your region.)RE",
             "Video %s is not available in your region."},
        };
        for (const auto& [error_re, error_msg] : kErrors) {
            if (rx_opt(ctx, {error_re}, info_page, "error")) {
                throw ExtractorError(replace_all(error_msg, "%s", video_id),
                                     true);
            }
        }
        std::string player_params = rx_fatal(
            ctx, {R"RE(var\s+playerParams\s*=\s*({.+?})\s*;\s*\n)RE"}, info_page,
            "player params");
        auto parsed = parse_json_ie(player_params, video_id);
        if (parsed && parsed->is_object()) player = *parsed;
    }

    if (auto youtube_url = vk_embed_url(
            ctx,
            {R"RE((?:<(?:[0-9A-Za-z-]+?)?iframe[^>]+?src=|data-video-url=|<embed[^>]+?src=|embedSWF\(\s*|<object[^>]+data=|new\s+SWFObject\()(["'])(?P<url>(?:https?:)?//(?:www\.)?youtube(?:-nocookie)?\.com/(?:embed|v|p)/[0-9A-Za-z_-]{11}.*?)\1)RE",
             R"RE((?s)<a\s[^>]*\bhref="(?P<url>https://www\.youtube\.com/watch\?v=[0-9A-Za-z_-]{11})"\s[^>]*\bclass="[^"]*\blazy-load-youtube)RE"},
            info_page))
        return url_result(*youtube_url, std::string("Youtube"));
    if (auto vimeo_url = vk_embed_url(
            ctx,
            {R"RE(<iframe[^>]+?src=(["'])(?P<url>(?:https?:)?//player\.vimeo\.com/video/\d+.*?)\1)RE",
             R"RE(<embed[^>]+?src=(["'])(?P<url>(?:https?:)?//(?:www\.)?vimeo\.com/moogaloop\.swf.+?)\1)RE",
             R"RE(<video[^>]+src=(["'])(?P<url>(?:https?:)?//(?:www\.)?vimeo\.com/[0-9]+)\1)RE"},
            info_page))
        return url_result(*vimeo_url, std::string("Vimeo"));
    if (auto rutube = rx_opt(
            ctx,
            {R"RE(\ssrc="((?:https?:)?//rutube\.ru\\?/(?:video|play)\\?/embed(?:.*?))\\?")RE"},
            info_page, "rutube")) {
        return url_result(proto_relative_url(replace_all(*rutube, "\\", "")));
    }
    if (auto dailymotion_url = vk_embed_url(
            ctx,
            {R"RE(<(?:embed|iframe)[^>]+?src=(["'])(?P<url>(?:https?:)?//(?:www\.)?dailymotion\.com/(?:embed/video|video)/[0-9a-zA-Z]+[^"']*)\1)RE"},
            info_page))
        return url_result(*dailymotion_url, std::string("Dailymotion"));
    if (auto dm_id = rx_opt(
            ctx,
            {R"RE((?s)DM\.player\([^,]+,\s*{.*?video['"]?\s*:\s*["']?(?P<id>[0-9a-zA-Z]+).+?}\s*\);)RE"},
            info_page, "dailymotion")) {
        return url_result("https://www.dailymotion.com/embed/video/" + *dm_id,
                          std::string("Dailymotion"));
    }
    if (auto ok_url = vk_embed_url(
            ctx,
            {R"RE(<iframe[^>]+src=(["'])(?P<url>(?:https?:)?//(?:odnoklassniki|ok)\.ru/videoembed/.+?)\1)RE"},
            info_page))
        return url_result(*ok_url, std::string("Odnoklassniki"));
    if (auto sibnet_url = vk_embed_url(
            ctx,
            {R"RE(<iframe\b[^>]+\bsrc=(["'])(?P<url>(?:https?:)?//video\.sibnet\.ru/shell\.php\?.*?\bvideoid=\d+.*?)\1)RE"},
            info_page))
        return url_result(*sibnet_url);
    if (auto opts_str = rx_opt(ctx, {R"RE((?s)var\s+opts\s*=\s*({.+?});)RE"},
                               info_page, "opts")) {
        for (const auto& m :
             findall_regex(R"RE(url\s*:\s*'([^']+))RE", *opts_str)) {
            if (m.size() < 2) continue;
            std::string opts_url = m[1];
            // Python's (?!/\b): skip '/<word>' urls.
            if (opts_url.size() > 1 && opts_url[0] == '/' &&
                (std::isalnum(static_cast<unsigned char>(opts_url[1])) ||
                 opts_url[1] == '_'))
                continue;
            if (starts_with(opts_url, "//")) opts_url = "https:" + opts_url;
            return url_result(opts_url);
        }
    }

    const Value* params = jget(player, "params");
    Value data = Value::object({});
    if (params && params->is_array() && !params->as_array().empty() &&
        params->as_array()[0].is_object())
        data = params->as_array()[0];
    bool is_live = false;
    if (const Value* live = jget(data, "live");
        live && live->is_number() && live->as_number() == 2)
        is_live = true;

    std::optional<long long> timestamp;
    if (auto date_str = html_rx_opt(
            ctx, {R"RE(class=["']mv_info_date[^>]+>([^<]+)(?:<|from))RE"},
            info_page, "upload date"))
        timestamp = unified_timestamp(*date_str);
    if (!timestamp) timestamp = trav_int(jget(data, "date"));
    std::optional<long long> view_count;
    if (auto vc = rx_opt(ctx, {R"RE(class=["']mv_views_count[^>]+>\s*([\d,.]+))RE"},
                         info_page, "view count"))
        view_count = str_to_int(*vc);

    Value formats = Value::array({});
    Value subtitles = Value::object({});
    for (const auto& [format_id, format_value] : data.as_object()) {
        auto format_url = trav_url(&format_value);
        if (!format_url) continue;
        if (!starts_with(*format_url, "http") &&
            !starts_with(*format_url, "//") &&
            !starts_with(*format_url, "rtmp"))
            continue;
        if (starts_with(format_id, "url") || starts_with(format_id, "cache") ||
            format_id == "extra_data" || format_id == "live_mp4" ||
            format_id == "postlive_mp4") {
            std::optional<long long> height;
            if (auto h = rx_opt(ctx, {R"RE(^(?:url|cache)(\d+))RE"}, format_id,
                                "height"))
                height = int_or_none(Value(*h));
            formats.as_array().push_back(Value::object({
                {"format_id", Value(format_id)},
                {"url", Value(*format_url)},
                {"ext", Value("mp4")},
                {"source_preference", Value(1)},
                {"height", ll_or_null(height)},
            }));
        } else if (starts_with(format_id, "hls") &&
                   format_id != "hls_live_playback") {
            M3u8Opts opts;
            opts.ext = "mp4";
            opts.entry_protocol = "m3u8_native";
            opts.m3u8_id = format_id;
            opts.fatal = false;
            opts.live = is_live;
            auto [fmts, subs] = extract_m3u8_formats_and_subtitles(
                ctx.fetch, *format_url, video_id, opts, std::nullopt,
                std::nullopt, {}, {}, ctx.warn);
            for (auto& f : fmts) formats.as_array().push_back(f);
            subtitles = merge_subtitles({subs}, subtitles);
        } else if (starts_with(format_id, "dash") &&
                   format_id != "dash_live_playback" && format_id != "dash_uni") {
            ManifestOpts opts;
            opts.mpd_id = format_id;
            opts.fatal = false;
            auto [fmts, subs] = ctx.mpd_formats_and_subtitles(*format_url,
                                                              video_id, opts);
            for (auto& f : fmts) formats.as_array().push_back(f);
            subtitles = merge_subtitles({subs}, subtitles);
        } else if (format_id == "rtmp") {
            formats.as_array().push_back(Value::object({
                {"format_id", Value(format_id)},
                {"url", Value(*format_url)},
                {"ext", Value("flv")},
            }));
        }
    }
    if (const Value* subs = jget(data, "subs"); subs && subs->is_array()) {
        for (const Value& sub : subs->as_array()) {
            if (!sub.is_object()) continue;
            std::string lang = jstr(sub, "lang").value_or("en");
            std::string title = jstr(sub, "title").value_or(".srt");
            std::string ext = title.substr(title.find_last_of('.') + 1);
            Value entry = Value::object({
                {"ext", Value(ext)},
                {"url", str_or_null(trav_url(jget(sub, "url")))},
            });
            Value* arr = subtitles.find(lang);
            if (!arr) {
                subtitles.set(lang, Value::array({}));
                arr = subtitles.find(lang);
            }
            arr->as_array().push_back(entry);
        }
    }

    Value info = Value::object({
        {"id", Value(video_id)},
        {"formats", formats},
        {"subtitles", subtitles},
    });
    // traverse_obj(mv_data, {...})
    set_if(info, "title",
           jstr(mv_data, "title")
               ? std::optional<std::string>(unescape_html(*jstr(mv_data, "title")))
               : std::nullopt);
    if (auto desc = clean_html(jstr(mv_data, "desc")); desc && !desc->empty())
        info.set("description", Value(*desc));
    set_if_ll(info, "duration", trav_int(jget(mv_data, "duration")));
    set_if_ll(info, "like_count", trav_int(jget(mv_data, "likes")));
    set_if_ll(info, "comment_count", trav_int(jget(mv_data, "commcount")));
    // traverse_obj(data, {...}) overrides mv_data where present.
    set_if(info, "title",
           jstr(data, "md_title")
               ? std::optional<std::string>(unescape_html(*jstr(data, "md_title")))
               : std::nullopt);
    if (auto desc = clean_html(jstr(data, "description"));
        desc && !desc->empty())
        info.set("description", Value(*desc));
    set_if(info, "thumbnail", trav_url(jget(data, "jpg")));
    set_if(info, "uploader",
           jstr(data, "md_author")
               ? std::optional<std::string>(unescape_html(*jstr(data, "md_author")))
               : std::nullopt);
    std::optional<std::string> uploader_id = jstr_or_num(data, "author_id");
    if (!uploader_id) uploader_id = jstr_or_num(data, "authorId");
    set_if(info, "uploader_id", uploader_id);
    set_if_ll(info, "duration", trav_int(jget(data, "duration")));
    if (const Value* time_codes = jget(data, "time_codes");
        time_codes && time_codes->is_array()) {
        Value chapters = Value::array({});
        for (const Value& tc : time_codes->as_array()) {
            if (!tc.is_object()) continue;
            const Value* time = jget(tc, "time");
            if (!time || !time->is_number() ||
                std::floor(time->as_number()) != time->as_number())
                continue;
            Value chapter = Value::object({});
            set_if(chapter, "title",
                   jstr(tc, "text")
                       ? std::optional<std::string>(unescape_html(*jstr(tc, "text")))
                       : std::nullopt);
            chapter.set("start_time", *time);
            chapters.as_array().push_back(chapter);
        }
        if (!chapters.as_array().empty()) info.set("chapters", chapters);
    }
    info.set("timestamp", ll_or_null(timestamp));
    info.set("view_count", ll_or_null(view_count));
    info.set("is_live", Value(is_live));
    info.set("_format_sort_fields",
             Value::array({Value("res"), Value("source")}));
    return info;
IE_END

// Python's _VALID_URL is a list of two patterns; combined here with
// the second id group renamed (so match_id returns nullopt for
// @user URLs, unlike Python). The second pattern's
// (?!\?.*\bz=video) lookahead is restored in suitable() below.
class VKUserVideosIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "VKUserVideos"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:m|new)\.)?vk(?:video\.ru|\.com/video)(?:/playlist/(?P<id>-?\d+_-?\d+)|/(?P<id2>@[^/?#]+)(?:/all)?/?(?:[?#]|$)))RE";
    }
    bool suitable(const std::string& url) const override {
        if (!InfoExtractor::suitable(url)) return false;
        // Only the @user branch carries the lookahead; playlist
        // URLs are unaffected. \bz=video: 'z' at a word boundary.
        if (url.find("/playlist/") != std::string::npos) return true;
        size_t q = url.find('?');
        size_t hash = url.find('#');
        if (q == std::string::npos ||
            (hash != std::string::npos && hash < q))
            return true;
        for (size_t i = q + 1; i + 7 <= url.size(); ++i) {
            if (url.compare(i, 7, "z=video") != 0) continue;
            char prev = url[i - 1];
            bool word = (prev >= 'a' && prev <= 'z') ||
                        (prev >= 'A' && prev <= 'Z') ||
                        (prev >= '0' && prev <= '9') || prev == '_';
            if (!word) return false;
        }
        return true;
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    auto [named, groups] = match_valid_url(url);
    std::string u_id = named.count("id") ? named["id"] : named["id2"];
    std::string webpage = vk_webpage(ctx, url, u_id).value_or("");
    std::string page_id, section;
    if (starts_with(u_id, "@")) {
        Value cursor_data = search_json(R"RE(\bvar newCur\s*=)RE", webpage,
                                        "cursor data", u_id);
        auto oid = trav_int(jget(cursor_data, "oid"));
        if (!oid) throw ExtractorError("Unable to extract page id");
        page_id = std::to_string(*oid);
        section = "all";
        QueryParams url_qs = parse_qs(url);
        if (const auto* sec = url_qs.get("section");
            sec && !sec->empty() && !sec->front().empty())
            section = sec->front();
    } else {
        size_t underscore = u_id.find('_');
        page_id = u_id.substr(0, underscore);
        section = "playlist_" + u_id.substr(underscore + 1);
    }
    auto playlist_title =
        clean_html(get_element_by_class("VideoInfoPanel__title", webpage));

    Value entries = Value::array({});
    auto load_videos = [&](long long offset) {
        Value payload = vk_download_payload(
            ctx, "al_video", page_id,
            {{"act", "load_videos_silent"},
             {"offset", std::to_string(offset)},
             {"oid", page_id},
             {"section", section}});
        if (!payload.is_array() || payload.as_array().empty())
            throw ExtractorError("Unable to extract payload");
        const Value* section_data = jget(payload.as_array()[0], section);
        if (!section_data || !section_data->is_object())
            throw ExtractorError("Unable to extract payload");
        return *section_data;
    };
    Value video_list_json = load_videos(0);
    long long count = trav_int(jget(video_list_json, "count")).value_or(0);
    long long total = trav_int(jget(video_list_json, "total")).value_or(0);
    while (true) {
        if (const Value* list = jget(video_list_json, "list");
            list && list->is_array()) {
            for (const Value& video : list->as_array()) {
                if (!video.is_array() || video.as_array().size() < 2) continue;
                auto owner = int_or_none(video.as_array()[0]);
                auto vid = int_or_none(video.as_array()[1]);
                if (!owner || !vid) continue;
                std::string video_id =
                    std::to_string(*owner) + "_" + std::to_string(*vid);
                entries.as_array().push_back(url_result(
                    "https://vk.com/video" + video_id, std::string("VK"),
                    video_id));
            }
        }
        if (count >= total) break;
        video_list_json = load_videos(count);
        long long new_count =
            trav_int(jget(video_list_json, "count")).value_or(0);
        if (!new_count) break;  // Python to_screen()s the skipped count
        count += new_count;
    }
    return playlist_result(entries, page_id + "_" + section, playlist_title);
    }
};

// VKWallPostIE._decode / _unmask_url are dead code upstream (the
// audio url is used directly); ported for completeness.
[[maybe_unused]] std::string vk_wall_decode(const std::string& enc) {
    static const std::string kBase64Chars =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMN0PQRSTUVWXYZO123456789+/=";
    std::string dec;
    long long e = 0;
    int n = 0;
    for (char c : enc) {
        size_t r = kBase64Chars.find(c);
        if (r == std::string::npos) continue;
        int cond = n % 4;
        e = cond ? 64 * e + static_cast<long long>(r)
                 : static_cast<long long>(r);
        ++n;
        if (cond) dec += static_cast<char>(255 & (e >> ((-2 * n) & 6)));
    }
    return dec;
}
[[maybe_unused]] std::string vk_wall_unmask_url(std::string mask_url,
                                                long long vk_id) {
    if (contains(mask_url, "audio_api_unavailable")) {
        std::string extra = mask_url.substr(mask_url.find("?extra=") + 7);
        auto parts = split_str(extra, '#');
        if (parts.size() < 2) return mask_url;
        std::string decoded_base = vk_wall_decode(parts[1]);
        size_t sep = decoded_base.find('\v');
        long long base = std::stoll(decoded_base.substr(sep + 1));
        std::string unmasked = vk_wall_decode(parts[0]);
        long long url_len = static_cast<long long>(unmasked.size());
        std::vector<long long> indexes(url_len, 0);
        long long index = base ^ vk_id;
        for (long long n = url_len - 1; n >= 0; --n) {
            index = ((url_len * (n + 1)) ^ (index + n)) % url_len;
            indexes[n] = index;
        }
        for (long long n = 1; n < url_len; ++n) {
            char c = unmasked[n];
            long long idx = indexes[url_len - 1 - n];
            unmasked[n] = unmasked[idx];
            unmasked[idx] = c;
        }
        mask_url = unmasked;
    }
    return mask_url;
}

IE_CLASS(VKWallPostIE, "VKWallPost",
         R"RE(https?://(?:(?:m|new)\.)?vk\.com/(?:[^?]+\?.*\bw=)?wall(?P<id>-?\d+_\d+))RE")
    std::string post_id = match_id(url).value_or("");
    Value payload = vk_download_payload(ctx, "wkview", post_id,
                                        {{"act", "show"}, {"w", "wall" + post_id}});
    std::string webpage;
    if (payload.is_array() && payload.as_array().size() >= 2 &&
        payload.as_array()[1].is_string())
        webpage = payload.as_array()[1].as_string();
    auto uploader = clean_html(
        get_element_by_class("PostHeaderTitle__authorName", webpage));

    Value entries = Value::array({});
    for (const auto& m : findall_regex(R"RE(data-audio="([^"]+))RE", webpage)) {
        if (m.size() < 2) continue;
        auto audio_opt = parse_json_ie(unescape_html(m[1]), post_id);
        if (!audio_opt || !audio_opt->is_object()) continue;
        const Value& audio = *audio_opt;
        auto audio_url = jstr(audio, "url");
        if (!audio_url || audio_url->empty()) continue;
        auto title = jstr(audio, "title")
                         ? std::optional<std::string>(
                               unescape_html(*jstr(audio, "title")))
                         : std::nullopt;
        auto artist = jstr(audio, "artist")
                          ? std::optional<std::string>(
                                unescape_html(*jstr(audio, "artist")))
                          : std::nullopt;
        Value entry = Value::object({});
        entry.set("id", Value(jstr_or_num(audio, "owner_id").value_or("") +
                              "_" + jstr_or_num(audio, "id").value_or("")));
        entry.set("title",
                  Value(join_nonempty({artist, title}, " - ")));
        if (auto cover = jstr(audio, "coverUrl")) {
            Value thumbs = Value::array({});
            for (const std::string& u : split_str(*cover, ','))
                thumbs.as_array().push_back(
                    Value::object({{"url", Value(u)}}));
            entry.set("thumbnails", thumbs);
        } else {
            entry.set("thumbnails", Value());
        }
        entry.set("duration", ll_or_null(trav_int(jget(audio, "duration"))));
        entry.set("uploader", str_or_null(uploader));
        entry.set("artist", str_or_null(artist));
        entry.set("track", str_or_null(title));
        entry.set("formats", Value::array({Value::object({
                                 {"url", Value(*audio_url)},
                                 {"ext", Value("m4a")},
                                 {"vcodec", Value("none")},
                                 {"acodec", Value("mp3")},
                                 {"container", Value("m4a_dash")},
                             })}));
        entries.as_array().push_back(entry);
    }
    std::string post_body =
        get_element_html_by_id("wl_post_body", webpage).value_or("");
    std::set<std::string> video_links;  // Python set(); sorted for determinism
    for (const auto& m : findall_regex(
             R"RE(<a[^>]+href=(?:["'])(/video(?:-?[\d_]+)[^"']*))RE", post_body)) {
        if (m.size() >= 2) video_links.insert(m[1]);
    }
    for (const std::string& entry : video_links) {
        auto joined = urljoin(url, entry);
        entries.as_array().push_back(
            url_result(joined.value_or(entry), std::string("VK")));
    }
    return playlist_result(
        entries, post_id,
        join_nonempty({uploader, "Wall post " + post_id}, " - "),
        clean_html(get_element_by_class("wall_post_text", webpage)));
IE_END

// VKPlayBaseIE helpers.
Value vkplay_extract_from_initial_state(ExtractContext& ctx,
                                        const std::string& url,
                                        const std::string& video_id,
                                        const std::vector<std::string>& path) {
    std::string webpage = ctx.webpage(url, video_id).value_or("");
    Value state = search_json(R"RE(<script[^>]+\bid="initial-state"[^>]*>)RE",
                              webpage, "initial state", video_id);
    const Value* cur = &state;
    for (const std::string& key : path) {
        cur = cur ? jget(*cur, key) : nullptr;
        if (!cur) break;
    }
    if (!cur || !cur->is_object())
        throw ExtractorError(
            "Unable to extract video info from html inline initial state");
    return *cur;
}
Value vkplay_extract_formats(ExtractContext& ctx, const Value& stream_info,
                             const std::string& video_id) {
    static const std::map<std::string, std::string> kResolutions = {
        {"tiny", "256x144"},   {"lowest", "426x240"}, {"low", "640x360"},
        {"medium", "852x480"}, {"high", "1280x720"},  {"full_hd", "1920x1080"},
        {"quad_hd", "2560x1440"},
    };
    Value formats = Value::array({});
    const Value* player_urls = nullptr;
    if (const Value* data = jget(stream_info, "data");
        data && data->is_array() && !data->as_array().empty())
        player_urls = jget(data->as_array()[0], "playerUrls");
    if (!player_urls || !player_urls->is_array()) return formats;
    for (const Value& stream : player_urls->as_array()) {
        if (!stream.is_object()) continue;
        auto stream_url = trav_url(jget(stream, "url"));
        auto format_id = jstr_or_num(stream, "type");
        if (!stream_url || !format_id || format_id->empty()) continue;
        if (*format_id == "hls" || *format_id == "live_hls" ||
            *format_id == "live_playback_hls" ||
            contains(*stream_url, ".m3u8")) {
            M3u8Opts opts;
            opts.m3u8_id = *format_id;
            opts.fatal = false;
            for (auto& f : ctx.m3u8_formats(*stream_url, video_id, opts))
                formats.as_array().push_back(f);
        } else if (*format_id == "dash") {
            ManifestOpts opts;
            opts.mpd_id = *format_id;
            opts.fatal = false;
            for (auto& f : ctx.mpd_formats(*stream_url, video_id, opts))
                formats.as_array().push_back(f);
        } else if (*format_id == "live_dash" ||
                   *format_id == "live_playback_dash") {
            continue;  // unsupported format (Python write_debug)
        } else {
            Value fmt = Value::object({
                {"url", Value(*stream_url)},
                {"ext", Value("mp4")},
                {"format_id", Value(*format_id)},
            });
            auto it = kResolutions.find(*format_id);
            if (it != kResolutions.end()) {
                for (const auto& [k, v] : parse_resolution(it->second))
                    fmt.set(k, Value(static_cast<double>(v)));
            }
            formats.as_array().push_back(fmt);
        }
    }
    return formats;
}
Value vkplay_common_meta(const Value& stream_info) {
    Value info = Value::object({});
    set_if(info, "id", jstr_or_num(stream_info, "id"));
    set_if(info, "title", jstr(stream_info, "title"));
    set_if_ll(info, "release_timestamp",
              trav_int(jget(stream_info, "startTime")));
    set_if(info, "thumbnail", trav_url(jget(stream_info, "previewUrl")));
    if (const Value* count = jget(stream_info, "count")) {
        set_if_ll(info, "view_count", trav_int(jget(*count, "views")));
        set_if_ll(info, "like_count", trav_int(jget(*count, "likes")));
        set_if_ll(info, "concurrent_view_count",
                  trav_int(jget(*count, "viewers")));
    }
    if (const Value* category = jget(stream_info, "category"))
        if (auto title = jstr(*category, "title"); title && !title->empty())
            info.set("categories", Value::array({Value(*title)}));
    const Value* user = jget(stream_info, "user");
    const Value* owner = nullptr;
    if (const Value* blog = jget(stream_info, "blog")) owner = jget(*blog, "owner");
    std::optional<std::string> uploader, uploader_id;
    if (user) {
        uploader = jstr(*user, "nick");
        uploader_id = jstr_or_num(*user, "id");
    }
    if (!uploader && owner) uploader = jstr(*owner, "nick");
    if (!uploader_id && owner) uploader_id = jstr_or_num(*owner, "id");
    set_if(info, "uploader", uploader);
    set_if(info, "uploader_id", uploader_id);
    set_if_ll(info, "duration", trav_int(jget(stream_info, "duration")));
    if (const Value* online = jget(stream_info, "isOnline");
        online && online->is_bool())
        info.set("is_live", Value(online->as_bool()));
    return info;
}

IE_CLASS(VKPlayIE, "VKPlay",
         R"RE(https?://(?:vkplay\.live|live\.vk(?:play|video)\.ru)/(?P<username>[^/#?]+)/record/(?P<id>[\da-f-]+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string username = named["username"];
    std::string video_id = named["id"];
    Value record_info;
    bool have_record = false;
    auto api = ctx.json("https://api.vkplay.live/v1/blog/" + username +
                            "/public_video_stream/record/" + video_id,
                        video_id, false);
    if (api)
        if (const Value* data = jget(*api, "data"))
            if (const Value* record = jget(*data, "record");
                record && record->is_object()) {
                record_info = *record;
                have_record = true;
            }
    if (!have_record) {
        record_info = vkplay_extract_from_initial_state(
            ctx, url, video_id, {"record", "currentRecord", "data"});
    }
    Value info = vkplay_common_meta(record_info);
    info.set("id", Value(video_id));
    info.set("formats", vkplay_extract_formats(ctx, record_info, video_id));
    return info;
IE_END

IE_CLASS(VKPlayLiveIE, "VKPlayLive",
         R"RE(https?://(?:vkplay\.live|live\.vk(?:play|video)\.ru)/(?P<id>[^/#?]+)/?(?:[#?]|$))RE")
    std::string username = match_id(url).value_or("");
    Value stream_info;
    bool have_info = false;
    auto api = ctx.json("https://api.vkplay.live/v1/blog/" + username +
                            "/public_video_stream",
                        username, false);
    if (api && api->truthy()) {
        stream_info = *api;
        have_info = true;
    }
    if (!have_info) {
        stream_info = vkplay_extract_from_initial_state(
            ctx, url, username, {"stream", "stream", "data", "stream"});
    }
    Value formats = vkplay_extract_formats(ctx, stream_info, username);
    const Value* online = jget(stream_info, "isOnline");
    bool is_online = online && online->is_bool() && online->as_bool();
    if (formats.as_array().empty() && !is_online)
        throw UserNotLive(username + ": The channel is not currently live");
    Value info = vkplay_common_meta(stream_info);
    info.set("formats", formats);
    return info;
IE_END

}  // namespace

void register_final57_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Order matters where lookaheads were dropped (see each class):
    // PornHub / PornHubUserVideosUpload / PornHubPlaylist /
    // PornHubUser before the catch-all PornHubPagedVideoList;
    // InstagramStory / InstagramTag before InstagramUser; VK before
    // VKUserVideos (z=video URLs).
    out.push_back(std::make_shared<PornHubIE>());
    out.push_back(std::make_shared<PornHubUserVideosUploadIE>());
    out.push_back(std::make_shared<PornHubPlaylistIE>());
    out.push_back(std::make_shared<PornHubUserIE>());
    out.push_back(std::make_shared<PornHubPagedVideoListIE>());
    out.push_back(std::make_shared<InstagramIOSIE>());
    out.push_back(std::make_shared<InstagramIE>());
    out.push_back(std::make_shared<InstagramStoryIE>());
    out.push_back(std::make_shared<InstagramTagIE>());
    out.push_back(std::make_shared<InstagramUserIE>());
    out.push_back(std::make_shared<VKIE>());
    out.push_back(std::make_shared<VKUserVideosIE>());
    out.push_back(std::make_shared<VKWallPostIE>());
    out.push_back(std::make_shared<VKPlayIE>());
    out.push_back(std::make_shared<VKPlayLiveIE>());
}

}  // namespace ytdlp
