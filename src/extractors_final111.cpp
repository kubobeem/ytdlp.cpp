// Site extractors, group 111: safari.py(3) + francetv.py(3) +
// weibo.py(3) + abematv.py(2) + archiveorg.py(2) + cbs.py(2) +
// douyutv.py(2) = 17 classes. All network access through injected
// ExtractContext fetcher; fixtures in tests/test_extractors_group111.cpp,
// oracle in scripts/oracle_group111.py (25 cases: 24 success, 1 error).
//
// Deviations: login/cookie/impersonation not ported. Safari login +
// kaltura session only when params safari_kaltura_session supplied
// (upstream LOGGED_IN path); partner/uiconf defaults are upstream
// public player ids. FranceTV geo/HEAD-status branches collapse to
// generic fetch failure; Dailymotion embed extraction replicated
// locally (regex shape of dailymotion.py). Weibo visitor-cookie flow
// not ported (passport redirect collapses to parse failure). Abema
// secret-key AKS/device-token generation and license request handler
// NOT ported/transcribed: bearer token from params abema_token
// (default PLACEHOLDER) or POST /v1/users when params
// abema_application_key_secret supplied; premium HLS key acquisition
// unavailable. ArchiveOrg logged-in cookie check omitted (private
// formats skipped); YoutubeWebArchive metadata extraction is the
// modern ytInitialPlayerResponse + title/meta subset (legacy page
// layouts partially covered), check_all config honoured for
// thumbnails/captures. CBS ThePlatform metadata/SMIL folded in
// locally (geo headers/cookies omitted); _WORKING=False preserved.
// Douyu JS signing (PhantomJS/crypto-js) and auth salt NOT
// transcribed: sign params from params douyu_sign (object) and auth
// from params douyu_auth (default PLACEHOLDER), time from params
// douyu_time or now. Lazy paged lists materialized eagerly.
// suitable() exclusions (SafariCourse, FranceTVInfo dailymotion)
// by registration order. _VALID_URL (?x) flattened; YoutubeWebArchive
// conditional-group pattern rewritten without (?(prefix)...).
// Python KeyError etc. surface as ExtractorError with key name.
#include "extractors_final111.hpp"
#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>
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
namespace ytdlp {
namespace {
const Value* g111_get(const Value& v, const std::string& k) {
    return v.is_object() ? v.find(k) : nullptr;
}
Value g111_gv(const Value& v, const std::string& k) {
    const Value* f = g111_get(v, k); return f ? *f : Value();
}
const Value& g111_req(const Value& v, const char* k) {
    const Value* f = g111_get(v, k);
    if (!f) throw ExtractorError("'" + std::string(k) + "'");
    return *f;
}
std::optional<std::string> g111_gs(const Value& v, const std::string& k) {
    const Value* f = g111_get(v, k);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
bool g111_truthy(const Value& v, const std::string& k) {
    const Value* f = g111_get(v, k); return f && f->truthy();
}
Value g111_ov(const std::optional<std::string>& s) { return s ? Value(*s) : Value(); }
Value g111_olv(const std::optional<long long>& n) { return n ? Value(*n) : Value(); }
Value g111_odv(const std::optional<double>& n) { return n ? Value(*n) : Value(); }
std::string g111_pystr(const Value& v) {
    if (v.is_string()) return v.as_string();
    if (v.is_bool()) return v.as_bool() ? "True" : "False";
    if (v.is_null()) return "None";
    if (v.is_number()) {
        double d = v.as_number();
        if (d == std::floor(d) && std::fabs(d) < 1e15)
            return std::to_string(static_cast<long long>(d));
    }
    return v.dump();
}
std::vector<Value> g111_items(const Value& v) {
    if (v.is_array()) return v.as_array();
    std::vector<Value> out;
    if (v.is_object()) for (auto& kv : v.as_object()) out.push_back(kv.second);
    return out;
}
Value g111_arr(const std::vector<Value>& xs) {
    Value out = Value::array({});
    for (auto& x : xs) out.as_array().push_back(x);
    return out;
}
std::optional<long long> g111_int(const Value& v, const std::string& k) {
    const Value* f = g111_get(v, k);
    return f ? int_or_none(*f) : std::nullopt;
}
std::string g111_lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower((unsigned char)c));
    return s;
}
std::string g111_replace(std::string s, const std::string& a, const std::string& b) {
    if (a.empty()) return s;
    size_t p = 0;
    while ((p = s.find(a, p)) != std::string::npos) { s.replace(p, a.size(), b); p += b.size(); }
    return s;
}
bool g111_contains(const std::string& s, const std::string& n) {
    return s.find(n) != std::string::npos;
}
void g111_warn(ExtractContext& ctx, const std::string& m) { if (ctx.warn) ctx.warn(m); }
std::optional<std::string> g111_param(ExtractContext& ctx, const std::string& k) {
    const Value* v = ctx.params.find(k);
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
bool g111_param_bool(ExtractContext& ctx, const std::string& k) {
    const Value* v = ctx.params.find(k); return v && v->truthy();
}
SearchOpts g111_opts(ExtractContext& ctx, bool def_none) {
    SearchOpts o; o.warn = ctx.warn;
    if (def_none) o.default_value = Value();
    return o;
}
std::optional<std::string> g111_rx(ExtractContext& ctx,
        const std::vector<std::string>& pats, const std::string& text,
        const std::string& name) {
    auto v = ctx.search(pats, text, name, g111_opts(ctx, true));
    if (!v || !v->is_string()) return std::nullopt;
    return v->as_string();
}
std::string g111_rx_fatal(ExtractContext& ctx,
        const std::vector<std::string>& pats, const std::string& text,
        const std::string& name) {
    auto v = ctx.search(pats, text, name, g111_opts(ctx, false));
    if (!v || !v->is_string()) throw RegexNotFoundError("Unable to extract " + name);
    return v->as_string();
}
std::optional<std::string> g111_rxg(ExtractContext& ctx,
        const std::vector<std::string>& pats, const std::string& text,
        const std::string& name, const std::string& group,
        const std::optional<std::string>& def = std::nullopt) {
    SearchOpts o = g111_opts(ctx, true);
    if (def) o.default_value = Value(*def);
    auto v = search_regex_group(pats, text, name, group, o);
    if (!v || !v->is_string()) return def;
    return v->as_string();
}
Value g111_playlist(const std::vector<Value>& entries,
        const std::optional<std::string>& id = std::nullopt,
        const std::optional<std::string>& title = std::nullopt,
        const std::optional<std::string>& desc = std::nullopt,
        const Value& extra = Value::object({})) {
    return playlist_result(g111_arr(entries), id, title, desc, false, extra);
}
std::optional<Value> g111_post_json(ExtractContext& ctx, const std::string& url,
        const std::optional<std::string>& id, const std::string& body,
        const std::map<std::string, std::string>& headers = {},
        const std::map<std::string, std::string>& query = {},
        bool fatal = true) {
    return download_json(ctx.fetch, url, id, std::nullopt, fatal, body,
                         headers, query, nullptr, ctx.warn);
}
// Python json.dumps default separators for the small bodies built here:
// Value::dump is compact; fixtures compare parsed fields, not bytes,
// except where the oracle log shows the body (noted deviation).
std::string g111_dumps(const Value& v) { return v.dump(); }


// ---- safari.py ----
class SafariIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Safari"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?(?:safaribooksonline|(?:learning\.)?oreilly)\.com/(?:library/view/[^/]+/(?P<course_id>[^/]+)/(?P<part>[^/?\#&]+)\.html|videos/[^/]+/[^/]+/(?P<reference_id>[^-]+-[^/?\#&]+)))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto m = match_valid_url(url);
        auto grp = [&](const char* k) -> std::optional<std::string> {
            auto it = m.first.find(k);
            if (it == m.first.end() || it->second.empty()) return std::nullopt;
            return it->second;
        };
        auto reference_id = grp("reference_id");
        std::string video_id, partner_id = "1926081", ui_id = "29375172";
        if (reference_id) {
            video_id = *reference_id;
        } else {
            video_id = grp("course_id").value_or("") + "-" +
                       grp("part").value_or("");
            auto fetched = request_webpage(ctx.fetch, url, video_id);
            if (!fetched) throw ExtractorError("Unable to download webpage");
            std::string webpage = fetched->content;
            // redirect target may itself be a videos/ URL
            if (!fetched->final_url.empty() && fetched->final_url != url) {
                try {
                    auto rm = match_valid_url(fetched->final_url);
                    if (rm.first.count("reference_id") &&
                        !rm.first["reference_id"].empty())
                        reference_id = rm.first["reference_id"];
                } catch (...) {}
            }
            if (!reference_id) {
                reference_id = g111_rxg(ctx,
                    {R"(data-reference-id=["'](?P<id>[^"']+)["'])"},
                    webpage, "kaltura reference id", "id");
                if (!reference_id)
                    throw RegexNotFoundError("Unable to extract kaltura reference id");
            }
            partner_id = g111_rxg(ctx,
                {R"(data-partner-id=["'](?P<id>[^"']+)["'])"},
                webpage, "kaltura widget id", "id", partner_id)
                .value_or(partner_id);
            ui_id = g111_rxg(ctx,
                {R"(data-ui-id=["'](?P<id>[^"']+)["'])"},
                webpage, "kaltura uiconf id", "id", ui_id).value_or(ui_id);
        }
        std::map<std::string, std::vector<std::string>> query = {
            {"wid", {"_" + partner_id}}, {"uiconf_id", {ui_id}},
            {"flashvars[referenceId]", {*reference_id}}};
        if (auto session = g111_param(ctx, "safari_kaltura_session")) {
            // Upstream only when LOGGED_IN: fetch session JSON.
            auto resp = ctx.json(
                "https://learning.oreilly.com/api/v1/player/kaltura_session/"
                "?reference_id=" + *reference_id,
                video_id, false, std::nullopt, {},
                {{"Accept", "application/json"}});
            std::optional<std::string> sess;
            if (resp) sess = g111_gs(*resp, "session");
            query["flashvars[ks]"] = {sess ? *sess : *session};
        }
        return url_result(update_url_query(
            "https://cdnapisec.kaltura.com/html5/html5lib/v2.37.1/"
            "mwEmbedFrame.php", query), std::string("Kaltura"));
    }
};
class SafariApiIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "SafariApi"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?(?:safaribooksonline|(?:learning\.)?oreilly)\.com/api/v1/book/(?P<course_id>[^/]+)/chapter(?:-content)?/(?P<part>[^/?#&]+)\.html)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto m = match_valid_url(url);
        auto part = ctx.json(url, m.first["course_id"] + "/" + m.first["part"]);
        if (!part) throw ExtractorError("Unable to download JSON metadata");
        std::string web_url = g111_pystr(g111_req(*part, "web_url"));
        if (g111_contains(web_url, "library/view")) {
            web_url = g111_replace(web_url, "library/view", "videos");
            const Value& keys = g111_req(*part, "natural_key");
            auto items = g111_items(keys);
            std::string second = items.size() > 1 ? g111_pystr(items[1]) : "";
            if (second.size() >= 5) second = second.substr(0, second.size() - 5);
            size_t slash = web_url.rfind('/');
            web_url = web_url.substr(0, slash) + "/" +
                      (items.empty() ? "" : g111_pystr(items[0])) + "-" + second;
        }
        return url_result(web_url, std::string("Safari"));
    }
};
class SafariCourseIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "SafariCourse"; }
    std::string valid_url() const override {
        return R"(https?://(?:(?:www\.)?(?:safaribooksonline|(?:learning\.)?oreilly)\.com/(?:library/view/[^/]+|api/v1/book|videos/[^/]+)|techbus\.safaribooksonline\.com)/(?P<id>[^/]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto course_id = match_id(url);
        if (!course_id) throw UnsupportedError(url);
        auto course = ctx.json(
            "https://learning.oreilly.com/api/v1/book/" + *course_id +
                "/?override_format=json", course_id);
        if (!course) throw ExtractorError("Unable to download JSON metadata");
        const Value* chapters = g111_get(*course, "chapters");
        if (!chapters)
            throw ExtractorError("No chapters found for course " + *course_id, true);
        std::vector<Value> entries;
        for (auto& chapter : g111_items(*chapters))
            entries.push_back(url_result(g111_pystr(chapter),
                                         std::string("SafariApi")));
        return g111_playlist(entries, course_id,
                             g111_gs(*course, "title"));
    }
};

// ---- francetv.py ----
Value g111_francetv_url_result(const std::string& video_id_in,
                               const std::optional<std::string>& url) {
    std::string video_id = video_id_in.substr(0, video_id_in.find('@'));
    std::string full_id = "francetv:" + video_id;
    if (url) {
        auto host = get_domain(*url);
        // get_domain returns registrable domain; upstream uses hostname.
        std::string hostname;
        auto mm = findall_regex(R"(^https?://([^/]+))", *url);
        if (!mm.empty() && mm[0].size() > 1) hostname = mm[0][1];
        else if (host) hostname = *host;
        full_id = smuggle_url(full_id, Value::object({
            {"hostname", Value(hostname)}}));
    }
    return url_result(full_id, std::string("FranceTV"), video_id);
}
class FranceTVIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "FranceTV"; }
    std::string valid_url() const override {
        return R"(francetv:(?P<id>[^@#]+))";
    }
    Value real_extract(const std::string& url_in, ExtractContext& ctx) override {
        auto uns = unsmuggle_url(url_in, Value::object({}));
        auto video_id = match_id(uns.first);
        if (!video_id) throw UnsupportedError(url_in);
        std::string hostname = "www.france.tv";
        if (uns.second) {
            auto h = g111_gs(*uns.second, "hostname");
            if (h) hostname = *h;
        }
        std::optional<bool> is_live;
        std::vector<Value> videos;
        bool drm_formats = false;
        std::optional<std::string> title, subtitle, image;
        std::optional<std::string> episode_number, season_number;
        Value duration;
        std::optional<long long> timestamp;
        Value spritesheets;
        for (auto& db : std::vector<std::pair<std::string, std::string>>{
                {"desktop", "chrome"}, {"mobile", "safari"}}) {
            auto dinfo = ctx.json("https://k7.ftven.fr/videos/" + *video_id,
                video_id, false, std::nullopt,
                {{"device_type", db.first}, {"browser", db.second},
                 {"domain", hostname}});
            if (!dinfo || !dinfo->truthy()) continue;
            const Value* video = g111_get(*dinfo, "video");
            if (video && video->is_object() && !video->as_object().empty()) {
                videos.push_back(*video);
                if (duration.is_null()) duration = g111_gv(*video, "duration");
                if (!is_live && g111_gv(*video, "is_live").is_bool())
                    is_live = g111_gv(*video, "is_live").as_bool();
                if (spritesheets.is_null())
                    spritesheets = g111_gv(*video, "spritesheets");
            } else if (auto code = g111_int(*dinfo, "code")) {
                if (*code == 2009)
                    throw GeoRestrictedError(
                        "This video is not available from your location "
                        "due to geo restriction", {"FR"});
                if (*code == 2015 || *code == 2017 || *code == 2019) {
                    drm_formats = true;
                    continue;
                }
                auto msg = clean_html(g111_gs(*dinfo, "message"));
                g111_warn(ctx, "francetv said: " + std::to_string(*code) +
                          " \"" + (msg ? *msg : "None") + "\"");
                continue;
            }
            const Value* meta = g111_get(*dinfo, "meta");
            if (meta && meta->is_object() && !meta->as_object().empty()) {
                if (!title) title = g111_gs(*meta, "title");
                auto pre = g111_gs(*meta, "pre_title");
                auto groups = search_regex_groups({R"(S(?P<season>\d+)\s*E(?P<episode>\d+))"},
                    pre, "episode info", {"season", "episode"},
                    [] { SearchOpts o; o.default_value = Value(); return o; }());
                if (groups && groups->is_array() &&
                    groups->as_array().size() >= 2 &&
                    groups->as_array()[0].is_string()) {
                    season_number = groups->as_array()[0].as_string();
                    episode_number = groups->as_array()[1].as_string();
                }
                if (!subtitle) subtitle = g111_gs(*meta, "additional_title");
                if (!image) image = g111_gs(*meta, "image_url");
                if (!timestamp) {
                    auto b = g111_gs(*meta, "broadcasted_at");
                    if (b) timestamp = parse_iso8601(*b);
                }
            }
        }
        if (videos.empty() && drm_formats)
            throw ExtractorError("This video is DRM protected", true);
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        std::optional<std::string> last_video_url;
        for (auto& video : videos) {
            auto vurl = g111_gs(video, "url");
            if (!vurl || !url_or_none(*vurl)) continue;
            std::string video_url = *vurl;
            last_video_url = video_url;
            auto format_id = g111_gs(video, "format");
            const Value* token = g111_get(video, "token");
            std::optional<std::string> token_url;
            if (token && token->is_object())
                token_url = g111_gs(*token, "akamai");
            else if (token && token->is_string())
                token_url = token->as_string();
            if (token_url && url_or_none(*token_url)) {
                auto signed_resp = ctx.json(*token_url, video_id, false,
                    std::nullopt,
                    {{"format", "json"}, {"url", video_url}});
                if (signed_resp) {
                    auto su = g111_gs(*signed_resp, "url");
                    if (su && url_or_none(*su)) video_url = *su;
                }
            }
            auto ext = determine_ext(video_url);
            ManifestOpts mo; mo.fatal = false;
            if (ext && *ext == "f4m") {
                mo.f4m_id = format_id ? *format_id : *ext;
                auto fs = ctx.f4m_formats(video_url, video_id, mo);
                formats.insert(formats.end(), fs.begin(), fs.end());
            } else if (ext && *ext == "m3u8") {
                std::string fid = format_id ? *format_id : "hls";
                M3u8Opts m3; m3.ext = "mp4"; m3.m3u8_id = fid; m3.fatal = false;
                auto pair = ctx.m3u8_formats_and_subtitles(video_url,
                                                           video_id, m3);
                for (auto& f : pair.first) {
                    if (g111_gs(f, "vcodec") ==
                            std::optional<std::string>("none") &&
                        g111_gv(f, "tbr").is_null()) {
                        auto mm = findall_regex(
                            fid + R"(-[Aa]udio-\w+-(\d+))",
                            g111_gs(f, "format_id").value_or(""));
                        if (!mm.empty() && mm[0].size() > 1) {
                            f.set("tbr", g111_olv(int_or_none(
                                Value(mm[0][1]))));
                            f.set("acodec", Value("mp4a"));
                        }
                    }
                }
                formats.insert(formats.end(), pair.first.begin(), pair.first.end());
                subtitles = merge_subtitles({subtitles, pair.second});
            } else if (ext && *ext == "mpd") {
                mo.mpd_id = format_id ? *format_id : "dash";
                auto pair = ctx.mpd_formats_and_subtitles(video_url,
                                                          video_id, mo);
                formats.insert(formats.end(), pair.first.begin(), pair.first.end());
                subtitles = merge_subtitles({subtitles, pair.second});
            } else if (video_url.rfind("rtmp", 0) == 0) {
                formats.push_back(Value::object({
                    {"url", Value(video_url)},
                    {"format_id", Value(join_nonempty(
                        {std::optional<std::string>("rtmp"), format_id}))},
                    {"ext", Value("flv")}}));
            } else if (is_valid_url(ctx.fetch, video_url, video_id,
                                    format_id ? *format_id : "video")) {
                formats.push_back(Value::object({
                    {"url", Value(video_url)},
                    {"format_id", g111_ov(format_id)}}));
            }
        }
        for (auto& f : formats) {
            auto lang = g111_gs(f, "language");
            if (g111_gs(f, "acodec") != std::optional<std::string>("none") &&
                lang && (*lang == "qtz" || *lang == "qad")) {
                f.set("language_preference", Value(-10));
                auto note = g111_gs(f, "format_note");
                f.set("format_note", Value("audio description" +
                    (note ? ", " + *note : "")));
            }
        }
        if (spritesheets.truthy()) {
            std::vector<Value> fragments;
            for (auto& sheet : g111_items(spritesheets)) {
                if (!sheet.is_string() || !url_or_none(sheet.as_string()))
                    continue;
                fragments.push_back(Value::object({
                    {"url", sheet}, {"duration", Value(200)}}));
            }
            formats.push_back(Value::object({
                {"format_id", Value("spritesheets")},
                {"format_note", Value("storyboard")},
                {"acodec", Value("none")}, {"vcodec", Value("none")},
                {"ext", Value("mhtml")}, {"protocol", Value("mhtml")},
                {"url", Value("about:invalid")},
                {"fragments", g111_arr(fragments)}}));
        }
        std::string full_title = join_nonempty({title, subtitle}, " - ");
        // strip
        size_t b = full_title.find_first_not_of(" \t\n");
        size_t e = full_title.find_last_not_of(" \t\n");
        full_title = b == std::string::npos ? ""
                     : full_title.substr(b, e - b + 1);
        return Value::object({
            {"id", Value(*video_id)}, {"title", Value(full_title)},
            {"thumbnail", g111_ov(image)}, {"duration", duration},
            {"timestamp", g111_olv(timestamp)},
            {"is_live", is_live ? Value(*is_live) : Value()},
            {"formats", g111_arr(formats)}, {"subtitles", subtitles},
            {"episode", episode_number ? g111_ov(subtitle) : Value()},
            {"series", episode_number ? g111_ov(title) : Value()},
            {"episode_number", episode_number
                ? g111_olv(int_or_none(Value(*episode_number))) : Value()},
            {"season_number", season_number
                ? g111_olv(int_or_none(Value(*season_number))) : Value()},
            {"_format_sort_fields", Value::array(
                {Value("res"), Value("tbr"), Value("proto")})}});
    }
};
class FranceTVSiteIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "FranceTVSite"; }
    std::string valid_url() const override {
        return R"(https?://(?:(?:www\.)?france\.tv|mobile\.france\.tv)/(?:[^/]+/)*(?P<id>[^/]+)\.html)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto display_id = match_id(url);
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value nextjs = search_nextjs_v13_data(*webpage, display_id, true,
                                              ctx.warn);
        // get_first(nextjs, ('options','id')): first options.id anywhere.
        std::optional<std::string> video_id;
        std::vector<Value> stack = {nextjs};
        while (!stack.empty() && !video_id) {
            Value cur = stack.back(); stack.pop_back();
            if (cur.is_object()) {
                const Value* options = g111_get(cur, "options");
                if (options && options->is_object()) {
                    video_id = g111_gs(*options, "id");
                    if (video_id) break;
                }
                for (auto& kv : cur.as_object()) stack.push_back(kv.second);
            } else if (cur.is_array()) {
                for (auto& item : cur.as_array()) stack.push_back(item);
            }
        }
        if (!video_id) throw ExtractorError("Unable to extract video ID");
        return g111_francetv_url_result(*video_id, url);
    }
};
class FranceTVInfoIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "FranceTVInfo"; }
    std::string valid_url() const override {
        return R"(https?://(?:www|mobile|france3-regions)\.france(?:tv)?info.fr/(?:[^/?#]+/)*(?P<id>[^/?#&.]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto display_id = match_id(url);
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        // DailymotionIE._extract_embed_urls (local replica)
        auto embeds = findall_regex(
            R"((?i)<(?:(?:embed|iframe)[^>]+?src=|input[^>]+id=['"]dmcloudUrlEmissionSelect['"][^>]+value=)["']((?:https?:)?//(?:dai\.ly/|(?:(?:(?:www|touch|geo)\.)?dailymotion\.[a-z]{2,3}|(?:www\.)?lequipe\.fr)/(?:swf/|(?:(?:crawler|embed|swf)/)?video/|player(?:/[\da-z]+)?\.html\?(?:video|playlist)=))[^/?_&#]+(?:[\w-]*\?playlist=x[0-9a-z]+)?))",
            *webpage);
        std::vector<Value> entries;
        for (auto& e : embeds) {
            if (e.size() < 2) continue;
            auto joined = urljoin(url, unescape_html(e[1]));
            entries.push_back(url_result(joined ? *joined : e[1],
                                         std::string("Dailymotion")));
        }
        if (!entries.empty()) return g111_playlist(entries);
        std::optional<std::string> video_id;
        // find_element button/div data-cy=francetv-player-wrapper -> id
        auto elems = findall_regex(
            R"(<(?:button|div)[^>]*data-cy=["']francetv-player-wrapper["'][^>]*>)",
            *webpage);
        if (!elems.empty()) {
            Value attrs = extract_attributes(elems[0][0]);
            video_id = g111_gs(attrs, "id");
        }
        if (!video_id) {
            video_id = g111_rx(ctx,
                {R"(player\.load[^;]+src:\s*["']([^"']+))",
                 R"(id-video=([^@]+@[^"]+))",
                 R"X(<a[^>]+href="(?:https?:)?//videos\.francetv\.fr/video/([^@]+@[^"]+)")X",
                 R"((?:data-id|<figure[^<]+\bid)=["']([\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12}))"},
                *webpage, "video id");
            if (!video_id)
                throw RegexNotFoundError("Unable to extract video id");
        }
        return g111_francetv_url_result(*video_id, url);
    }
};

// ---- weibo.py ----
Value g111_weibo_json(ExtractContext& ctx, const std::string& url,
        const std::string& video_id,
        const std::optional<std::string>& data = std::nullopt,
        const std::map<std::string, std::string>& headers_in = {},
        const std::map<std::string, std::string>& query = {}) {
    std::map<std::string, std::string> headers = {{"Referer", "https://weibo.com/"}};
    for (auto& kv : headers_in) headers[kv.first] = kv.second;
    auto resp = download_json(ctx.fetch, url, video_id, std::nullopt, true,
                              data, headers, query, nullptr, ctx.warn);
    if (!resp) throw ExtractorError("Unable to download JSON metadata");
    return *resp;
}
std::vector<Value> g111_weibo_formats(ExtractContext& ctx, const Value& info) {
    const Value* page_info = g111_get(info, "page_info");
    const Value* media = page_info ? g111_get(*page_info, "media_info") : nullptr;
    std::vector<Value> formats;
    if (!media) return formats;
    const Value* playlist = g111_get(*media, "playback_list");
    if (playlist) for (auto& item : g111_items(*playlist)) {
        const Value* play = g111_get(item, "play_info");
        if (!play) continue;
        auto u = g111_gs(*play, "url");
        if (!u || !url_or_none(*u)) continue;
        Value f = Value::object({{"url", Value(*u)}});
        auto set_str = [&](const char* out, const char* in) {
            auto v = g111_gs(*play, in);
            if (v) f.set(out, Value(*v));
        };
        auto set_int = [&](const char* out, const char* in, bool filter = false) {
            auto v = g111_int(*play, in);
            if (v && (!filter || *v != 0)) f.set(out, Value(*v));
        };
        set_str("format", "quality_desc");
        set_str("format_id", "label");
        if (auto ext = mimetype2ext(g111_gs(*play, "mime")))
            f.set("ext", Value(*ext));
        set_int("tbr", "bitrate", true);
        set_str("vcodec", "video_codecs");
        set_int("fps", "fps"); set_int("width", "width");
        set_int("height", "height"); set_int("filesize", "size");
        set_str("acodec", "audio_codecs");
        set_int("asr", "audio_sample_rate");
        set_int("audio_channels", "audio_channels");
        formats.push_back(f);
    }
    if (formats.empty()) {
        // fallback: any url with label= in media_info (recursive)
        std::set<std::string> urls;
        std::vector<Value> stack = {*media};
        while (!stack.empty()) {
            Value cur = stack.back(); stack.pop_back();
            if (cur.is_string() && url_or_none(cur.as_string()))
                urls.insert(cur.as_string());
            else if (cur.is_array())
                for (auto& x : cur.as_array()) stack.push_back(x);
            else if (cur.is_object())
                for (auto& kv : cur.as_object()) stack.push_back(kv.second);
        }
        for (auto& u : urls) {
            if (!g111_contains(u, "label=")) continue;
            auto groups = search_regex_groups(
                {R"(label=(?P<label>\w+)&template=(?P<template>\d+x\d+))"},
                u, "format info", {"label", "template"}, g111_opts(ctx, true));
            std::optional<std::string> fid, resolution;
            if (groups && groups->is_array() && groups->as_array().size() >= 2 &&
                groups->as_array()[0].is_string()) {
                fid = groups->as_array()[0].as_string();
                resolution = groups->as_array()[1].as_string();
            }
            Value f = Value::object({
                {"url", Value(u)}, {"format_id", g111_ov(fid)}});
            if (resolution)
                for (auto& kv : parse_resolution(*resolution))
                    f.set(kv.first, Value(kv.second));
            const Value* details = g111_get(*media, "video_details");
            if (details && fid) for (auto& d : g111_items(*details)) {
                auto label = g111_gs(d, "label");
                if (label && label->rfind(*fid, 0) == 0) {
                    if (auto v = g111_int(d, "size")) f.set("filesize", Value(*v));
                    if (auto v = g111_int(d, "bitrate")) f.set("tbr", Value(*v));
                    break;
                }
            }
            formats.push_back(f);
        }
    }
    return formats;
}
Value g111_weibo_parse(ExtractContext& ctx, const Value& info) {
    std::optional<std::string> video_id;
    for (auto& key : {"id", "id_str", "mid"}) {
        video_id = str_or_none(g111_gv(info, key));
        if (video_id) break;
    }
    Value out = Value::object({
        {"id", g111_ov(video_id)},
        {"extractor_key", Value("Weibo")}, {"extractor", Value("Weibo")},
        {"formats", g111_arr(g111_weibo_formats(ctx, info))},
        {"http_headers", Value::object({
            {"Referer", Value("https://weibo.com/")}})},
        {"_old_archive_ids", Value::array({Value(
            "weibomobile " + (video_id ? *video_id : "None"))})}});
    auto set_opt = [&](const char* key, const std::optional<std::string>& v) {
        if (v) out.set(key, Value(*v));
    };
    auto set_int = [&](const char* key, const std::optional<long long>& v) {
        if (v) out.set(key, Value(*v));
    };
    set_opt("display_id", str_or_none(g111_gv(info, "mblogid")));
    const Value* page_info = g111_get(info, "page_info");
    const Value* media = page_info ? g111_get(*page_info, "media_info") : nullptr;
    std::optional<std::string> raw_title;
    if (media) for (auto& key : {"video_title", "kol_title", "name"}) {
        raw_title = g111_gs(*media, key);
        if (raw_title && !raw_title->empty()) break;
        raw_title = std::nullopt;
    }
    if (raw_title) {
        std::string flat = g111_replace(*raw_title, "\n", " ");
        std::string truncated = truncate_string(flat, 72);
        if (!truncated.empty()) out.set("title", Value(truncated));
        out.set("alt_title", Value(*raw_title));
    }
    set_opt("description", g111_gs(info, "text_raw"));
    if (media) {
        set_int("duration", g111_int(*media, "duration"));
        set_int("timestamp", g111_int(*media, "video_publish_time"));
        set_int("view_count", g111_int(*media, "online_users_number"));
    }
    if (page_info) {
        auto pic = g111_gs(*page_info, "page_pic");
        if (pic && url_or_none(*pic)) out.set("thumbnail", Value(*pic));
    }
    const Value* user = g111_get(info, "user");
    if (user) {
        set_opt("uploader", g111_gs(*user, "screen_name"));
        auto uid = str_or_none(g111_gv(*user, "id"));
        if (!uid) uid = str_or_none(g111_gv(*user, "id_str"));
        set_opt("uploader_id", uid);
        auto profile = g111_gs(*user, "profile_url");
        if (profile) {
            auto joined = urljoin("https://weibo.com/", *profile);
            if (joined) out.set("uploader_url", Value(*joined));
        }
    }
    set_int("like_count", g111_int(info, "attitudes_count"));
    set_int("repost_count", g111_int(info, "reposts_count"));
    std::vector<Value> tags;
    const Value* topics = g111_get(info, "topic_struct");
    if (topics) for (auto& t : g111_items(*topics)) {
        auto title = g111_gs(t, "topic_title");
        if (title) tags.push_back(Value(*title));
    }
    out.set("tags", tags.empty() ? Value() : g111_arr(tags));
    return out;
}
class WeiboIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Weibo"; }
    std::string valid_url() const override {
        return R"(https?://(?:m\.weibo\.cn/(?:status|detail)|(?:www\.)?weibo\.com/\d+)/(?P<id>[a-zA-Z0-9]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto video_id = match_id(url);
        if (!video_id) throw UnsupportedError(url);
        Value meta = g111_weibo_json(ctx,
            "https://weibo.com/ajax/statuses/show", *video_id,
            std::nullopt, {}, {{"id", *video_id}});
        const Value* mix = g111_get(meta, "mix_media_info");
        const Value* items = mix ? g111_get(*mix, "items") : nullptr;
        if (!items || g111_items(*items).empty())
            return g111_weibo_parse(ctx, meta);
        std::vector<Value> entries;
        for (auto& media_info : g111_items(*items)) {
            if (g111_gs(media_info, "type") ==
                    std::optional<std::string>("pic")) continue;
            const Value* data = g111_get(media_info, "data");
            Value entry_info = Value::object({
                {"id", data ? g111_gv(*data, "object_id") : Value()},
                {"page_info", Value::object({{"media_info",
                    data ? g111_gv(*data, "media_info") : Value()}})}});
            entries.push_back(g111_weibo_parse(ctx, entry_info));
        }
        return g111_playlist(entries, video_id);
    }
};
class WeiboVideoIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "WeiboVideo"; }
    std::string valid_url() const override {
        // upstream _VALID_URL is a list of two patterns; combined here.
        return R"(https?://(?:(?:www\.)?weibo\.com/tv/show/(?P<id>\d+:(?:[\da-f]{32}|\d{16,}))|video\.weibo\.com/show/?\?(?:[^#]+&)?fid=(?P<id2>\d+:(?:[\da-f]{32}|\d{16,}))))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto m = match_valid_url(url);
        std::string video_id = m.first.count("id") && !m.first["id"].empty()
            ? m.first["id"] : m.first["id2"];
        std::string post = "data={\"Component_Play_Playinfo\":{\"oid\":\"" +
                           video_id + "\"}}";
        Value resp = g111_weibo_json(ctx, "https://weibo.com/tv/api/component",
            video_id, post, {{"Referer", url}},
            {{"page", "/tv/show/" + video_id}});
        const Value& data = g111_req(resp, "data");
        const Value& playinfo = g111_req(data, "Component_Play_Playinfo");
        return url_result("https://weibo.com/0/" +
                          g111_pystr(g111_req(playinfo, "mid")),
                          std::string("Weibo"));
    }
};
class WeiboUserIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "WeiboUser"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?weibo\.com/u/(?P<id>\d+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto uid = match_id(url);
        if (!uid) throw UnsupportedError(url);
        auto qp = parse_qs(url);
        auto param = [&](const char* k) -> std::optional<std::string> {
            const auto* v = qp.get(k);
            if (v && !v->empty()) return v->back();
            return std::nullopt;
        };
        std::optional<std::string> video_id;
        if (param("tabtype") == std::optional<std::string>("newVideo"))
            video_id = param("layerid");
        if (!yes_playlist(ctx.params, uid, video_id)) {
            return url_result("https://weibo.com/" + *uid + "/" +
                              (video_id ? *video_id : ""),
                              std::string("Weibo"), video_id);
        }
        auto fetch_page = [&](const std::string& cursor) {
            Value resp = g111_weibo_json(ctx,
                "https://weibo.com/ajax/profile/getWaterFallContent", *uid,
                std::nullopt, {}, {{"uid", *uid}, {"cursor", cursor}});
            return g111_req(resp, "data");
        };
        Value first = fetch_page("0");
        std::optional<std::string> uploader;
        const Value* list = g111_get(first, "list");
        if (list) for (auto& item : g111_items(*list)) {
            const Value* user = g111_get(item, "user");
            if (user) uploader = g111_gs(*user, "screen_name");
            if (uploader) break;
        }
        std::vector<Value> entries;
        Value response = first;
        std::string cursor = "0";
        for (long long page = 1;; ++page) {
            if (page > 1) response = fetch_page(cursor);
            const Value* items = g111_get(response, "list");
            if (items) for (auto& item : g111_items(*items))
                if (item.is_object())
                    entries.push_back(g111_weibo_parse(ctx, item));
            Value next = g111_gv(response, "next_cursor");
            auto next_int = int_or_none(next);
            if (!next_int || *next_int < 0) break;
            cursor = g111_pystr(next);
        }
        Value extra = Value::object({});
        if (uploader) {
            extra.set("title", Value(*uploader + "的视频"));
            extra.set("description", Value(*uploader + "的全部视频"));
            extra.set("uploader", Value(*uploader));
        }
        return g111_playlist(entries, uid, std::nullopt, std::nullopt, extra);
    }
};

// ---- abematv.py ----
struct G111Abema {
    std::optional<std::string> token;
    std::string device_token(ExtractContext& ctx) {
        if (token) return *token;
        if (auto t = g111_param(ctx, "abema_token")) {
            token = t;
            return *token;
        }
        if (auto aks = g111_param(ctx, "abema_application_key_secret")) {
            std::string device_id = g111_param(ctx, "abema_device_id")
                .value_or("PLACEHOLDER");
            Value body = Value::object({
                {"deviceId", Value(device_id)},
                {"applicationKeySecret", Value(*aks)}});
            auto resp = g111_post_json(ctx, "https://api.abema.io/v1/users",
                std::nullopt, g111_dumps(body),
                {{"Content-Type", "application/json"}});
            if (!resp) throw ExtractorError("Unable to download JSON metadata");
            token = g111_pystr(g111_req(*resp, "token"));
            return *token;
        }
        token = "PLACEHOLDER";
        return *token;
    }
    Value call_api(ExtractContext& ctx, const std::string& endpoint,
                   const std::string& video_id,
                   const std::map<std::string, std::string>& query = {}) {
        auto resp = ctx.json("https://api.abema.io/" + endpoint, video_id,
            true, std::nullopt, query,
            {{"Authorization", "bearer " + device_token(ctx)}});
        if (!resp) throw ExtractorError("Unable to download JSON metadata");
        return *resp;
    }
};
std::vector<std::string> g111_abema_breadcrumb(ExtractContext& ctx,
        const std::string& webpage, const std::string& video_id) {
    auto blocks = findall_regex(
        R"((?is)</span></li></ul><script[^>]+type=["']?application/ld\+json["']?[^>]*>(.+?)</script>)",
        webpage);
    for (auto& b : blocks) {
        if (b.size() < 2) continue;
        auto jsonld = parse_json_ie(b[1], video_id, nullptr, false, "",
                                    false, ctx.warn);
        if (!jsonld) continue;
        if (g111_gs(*jsonld, "@type") !=
                std::optional<std::string>("BreadcrumbList")) continue;
        std::vector<std::string> items;
        const Value* list = g111_get(*jsonld, "itemListElement");
        if (list) for (auto& item : g111_items(*list)) {
            auto name = g111_gs(item, "name");
            if (name) items.push_back(*name);
        }
        if (!items.empty()) return items;
    }
    return {};
}
class AbemaTVIE : public InfoExtractor {
    G111Abema api_;
    std::optional<Value> timetable_;
public:
    std::string ie_key() const override { return "AbemaTV"; }
    std::string valid_url() const override {
        return R"(https?://abema\.tv/(?P<type>now-on-air|video/episode|channels/.+?/slots)/(?P<id>[^?/]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto m = match_valid_url(url);
        std::string video_id = m.first["id"], type = m.first["type"];
        std::map<std::string, std::string> headers = {
            {"Authorization", "Bearer " + api_.device_token(ctx)}};
        size_t slash = type.rfind('/');
        if (slash != std::string::npos) type = type.substr(slash + 1);
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        std::string canonical = g111_rx(ctx,
            {R"X(<link\s+rel="canonical"\s*href="(.+?)")X"}, *webpage,
            "canonical URL").value_or(url);
        // _search_json_ld subset: first ld+json block's fields used below
        // are series/episode (breadcrumb) and season/episode numbers;
        // upstream info dict starts as the json-ld info.
        Value info = Value::object({});
        auto title = g111_rx(ctx,
            {R"(<span\s*class=".+?EpisodeTitleBlock__title">(.+?)</span>)"},
            *webpage, "title");
        if (!title) {
            auto blocks = findall_regex(
                R"((?is)<span\s*class="com-m-Thumbnail__image">(?:</span>)?<script[^>]+type=["']?application/ld\+json["']?[^>]*>(.+?)</script>)",
                *webpage);
            for (auto& b : blocks) {
                if (b.size() < 2) continue;
                auto jsonld = parse_json_ie(b[1], video_id, nullptr, false,
                                            "", false, ctx.warn);
                if (jsonld && jsonld->truthy()) {
                    title = g111_gs(*jsonld, "caption");
                    break;
                }
            }
        }
        if (!title && type == "now-on-air") {
            if (!timetable_) {
                timetable_ = ctx.json(
                    "https://api.abema.io/v1/timetable/dataSet?debug=false",
                    video_id, true, std::nullopt, {}, headers);
            }
            long long now = (long long)std::time(nullptr) + 9 * 3600;
            if (timetable_) {
                const Value* slots = g111_get(*timetable_, "slots");
                if (slots) for (auto& slot : g111_items(*slots)) {
                    if (g111_gs(slot, "channelId") !=
                            std::optional<std::string>(video_id)) continue;
                    auto start = g111_int(slot, "startAt");
                    auto end = g111_int(slot, "endAt");
                    if (start && end && *start <= now && now < *end) {
                        title = g111_gs(slot, "title");
                        break;
                    }
                }
            }
        }
        auto breadcrumb = g111_abema_breadcrumb(ctx, *webpage, video_id);
        if (breadcrumb.size() >= 2) {
            info.set("series", Value(breadcrumb[breadcrumb.size() - 2]));
            info.set("episode", Value(breadcrumb.back()));
            if (!title) title = breadcrumb.back();
        }
        SearchOpts o; o.warn = ctx.warn; o.default_value = Value();
        auto desc_v = html_search_regex(
            {R"(<p\s+class="com-video-EpisodeDetailsBlock__content"><span\s+class=".+?">(.+?)</span></p><div)",
             R"(<span\s+class=".+?SlotSummary.+?">(.+?)</span></div><div)"},
            webpage, "description", o);
        std::optional<std::string> description;
        if (desc_v && desc_v->is_string()) description = desc_v->as_string();
        if (!description) {
            g111_warn(ctx, "unable to extract description; please report "
                      "this issue on https://github.com/yt-dlp/yt-dlp/issues");
            auto og = html_search_meta(
                {"description", "og:description", "twitter:description"},
                *webpage, std::nullopt, o);
            if (og) {
                // strip ABEMA boilerplate suffix (upstream regex)
                std::string d = *og;
                for (auto& marker : {"アニメの動画を無料で見るならABEMA！", "等、"}) {
                    size_t p = d.find(marker);
                    if (p != std::string::npos && p > 0) {
                        // upstream keeps group 1 before the marker line
                        size_t nl = d.rfind('\n', p);
                        if (nl != std::string::npos) d = d.substr(0, nl);
                        break;
                    }
                }
                description = d;
            }
        }
        auto season_ep = findall_regex(R"(s(\d+)_p(\d+)$)", canonical);
        if (!season_ep.empty() && season_ep[0].size() >= 3) {
            auto seri = int_or_none(Value(season_ep[0][1]));
            auto epis = int_or_none(Value(season_ep[0][2]));
            info.set("season_number",
                     seri && *seri < 100 ? Value(*seri) : Value());
            info.set("episode_number",
                     epis && *epis < 2000 ? Value(*epis) : Value());
        }
        bool is_live = false;
        std::optional<std::string> m3u8_url;
        std::string availability = "public";
        if (type == "now-on-air") {
            is_live = true;
            std::string channel_url = "https://api.abema.io/v1/channels";
            if (video_id == "news-global")
                channel_url = update_url_query(channel_url,
                                               {{"division", {"1"}}});
            auto channels = ctx.json(channel_url, video_id);
            if (!channels) throw ExtractorError("Unable to download JSON metadata");
            for (auto& ch : g111_items(g111_req(*channels, "channels"))) {
                if (g111_gs(ch, "id") == std::optional<std::string>(video_id)) {
                    const Value* playback = g111_get(ch, "playback");
                    if (playback) m3u8_url = g111_gs(*playback, "hls");
                    break;
                }
            }
            if (!m3u8_url)
                throw ExtractorError("Cannot find on-air " + video_id +
                                     " channel.", true);
        } else if (type == "episode") {
            auto resp = ctx.json(
                "https://api.abema.io/v1/video/programs/" + video_id,
                video_id, true, std::nullopt, {}, headers);
            if (!resp) throw ExtractorError("Unable to download JSON metadata");
            const Value* label = g111_get(*resp, "label");
            bool free_ = label && g111_truthy(*label, "free");
            if (!free_) {
                g111_warn(ctx, "This is a premium-only stream");
                availability = "premium_only";
            }
            const Value* series = g111_get(*resp, "series");
            const Value* season = g111_get(*resp, "season");
            const Value* episode = g111_get(*resp, "episode");
            if (series && g111_get(*series, "title"))
                info.set("series", g111_gv(*series, "title"));
            if (season && g111_get(*season, "name"))
                info.set("season", g111_gv(*season, "name"));
            if (season && g111_get(*season, "sequence"))
                info.set("season_number", g111_gv(*season, "sequence"));
            if (episode && g111_get(*episode, "number"))
                info.set("episode_number", g111_gv(*episode, "number"));
            if (!title && episode) title = g111_gs(*episode, "title");
            if (!description && episode)
                description = g111_gs(*episode, "content");
            m3u8_url = "https://vod-abematv.akamaized.net/program/" +
                       video_id + "/playlist.m3u8";
        } else if (type == "slots") {
            auto resp = ctx.json(
                "https://api.abema.io/v1/media/slots/" + video_id,
                video_id, true, std::nullopt, {}, headers);
            if (!resp) throw ExtractorError("Unable to download JSON metadata");
            const Value* slot = g111_get(*resp, "slot");
            const Value* flags = slot ? g111_get(*slot, "flags") : nullptr;
            if (!flags || !g111_truthy(*flags, "timeshiftFree")) {
                g111_warn(ctx, "This is a premium-only stream");
                availability = "premium_only";
            }
            m3u8_url = "https://vod-abematv.akamaized.net/slot/" +
                       video_id + "/playlist.m3u8";
        } else {
            throw ExtractorError("Unreachable");
        }
        if (is_live) {
            g111_warn(ctx, "This is a livestream; yt-dlp doesn't support "
                      "downloading natively, but FFmpeg cannot handle m3u8 "
                      "manifests from AbemaTV");
            g111_warn(ctx, "Please consider using Streamlink to download "
                      "these streams (https://github.com/streamlink/streamlink)");
        }
        M3u8Opts mo; mo.ext = "mp4"; mo.live = is_live;
        auto pair = ctx.m3u8_formats_and_subtitles(*m3u8_url, video_id, mo);
        info.set("id", Value(video_id));
        info.set("title", g111_ov(title));
        info.set("description", g111_ov(description));
        info.set("formats", g111_arr(pair.first));
        info.set("subtitles", pair.second);
        info.set("is_live", Value(is_live));
        info.set("availability", Value(availability));
        SearchOpts og_o; og_o.warn = ctx.warn; og_o.default_value = Value("");
        auto thumb = og_search_thumbnail(*webpage, og_o);
        if (thumb && !thumb->empty()) {
            std::string clean = thumb->substr(0, thumb->find('?'));
            if (!clean.empty())
                info.set("thumbnails", g111_arr({Value::object({
                    {"url", Value(clean)}})}));
        }
        return info;
    }
};
class AbemaTVTitleIE : public InfoExtractor {
    G111Abema api_;
public:
    std::string ie_key() const override { return "AbemaTVTitle"; }
    std::string valid_url() const override {
        return R"(https?://abema\.tv/video/title/(?P<id>[^?/#]+)/?(?:\?(?:[^#]+&)?s=(?P<season>[^&#]+))?)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto m = match_valid_url(url);
        std::string playlist_id = m.first["id"];
        std::optional<std::string> season_id;
        if (m.first.count("season") && !m.first["season"].empty())
            season_id = m.first["season"];
        Value series = api_.call_api(ctx, "v1/video/series/" + playlist_id,
                                     playlist_id);
        std::string version = g111_pystr(g111_req(series, "version"));
        std::vector<Value> entries;
        for (long long page = 0;; ++page) {
            std::map<std::string, std::string> query = {
                {"seriesVersion", version},
                {"offset", std::to_string(page * 25)},
                {"order", "seq"}, {"limit", "25"}};
            if (season_id) query["seasonId"] = *season_id;
            Value programs = api_.call_api(ctx,
                "v1/video/series/" + playlist_id + "/programs",
                playlist_id, query);
            const Value* list = g111_get(programs, "programs");
            size_t count = 0;
            if (list) for (auto& p : g111_items(*list)) {
                ++count;
                auto id = g111_gs(p, "id");
                if (id) entries.push_back(url_result(
                    "https://abema.tv/video/episode/" + *id));
            }
            if (count < 25) break;
        }
        return g111_playlist(entries, playlist_id,
                             g111_gs(series, "title"),
                             g111_gs(series, "content"));
    }
};

// ---- archiveorg.py ----
Value g111_merge_dicts(const Value& a, const Value& b) {
    // Python merge_dicts(a, b): a wins, nested dicts merged recursively.
    if (!a.is_object() || !b.is_object()) return a;
    Value out = b.shallow_copy();
    for (auto& kv : a.as_object()) {
        const Value* existing = out.find(kv.first);
        if (existing && existing->is_object() && kv.second.is_object())
            out.set(kv.first, g111_merge_dicts(kv.second, *existing));
        else out.set(kv.first, kv.second);
    }
    return out;
}
std::optional<std::string> g111_clean_join(const Value& v) {
    std::optional<std::string> text;
    if (v.is_string()) text = v.as_string();
    else if (v.is_array()) {
        std::string joined;
        for (auto& x : v.as_array()) {
            if (!x.is_string()) return std::nullopt;
            if (!joined.empty()) joined += " ";
            joined += x.as_string();
        }
        text = joined;
    }
    if (!text) return std::nullopt;
    auto cleaned = clean_html(text);
    if (!cleaned || cleaned->empty()) return std::nullopt;
    return cleaned;
}
std::vector<Value> g111_creators(const Value& v) {
    std::vector<Value> out;
    if (v.is_string()) out.push_back(v);
    else if (v.is_array())
        for (auto& x : v.as_array()) if (x.is_string() && x.truthy())
            out.push_back(x);
    return out;
}
class ArchiveOrgIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "ArchiveOrg"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?archive\.org/(?:details|embed)/(?P<id>[^?#]+)(?:[?].*)?$)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto raw = match_id(url);
        if (!raw) throw UnsupportedError(url);
        std::string video_id = url_unquote_plus(*raw);
        size_t slash = video_id.find('/');
        std::string identifier = video_id.substr(0, slash);
        std::string entry_id = slash == std::string::npos
            ? "" : video_id.substr(slash + 1);
        auto embed = ctx.webpage("https://archive.org/embed/" + identifier,
                                 identifier);
        if (!embed) throw ExtractorError("Unable to download webpage");
        auto play_av = get_element_text_and_html_by_tag("play-av", *embed);
        Value attrs = extract_attributes(play_av.second);
        auto playlist_text = g111_gs(attrs, "playlist");
        if (!playlist_text) throw ExtractorError("'playlist'");
        // Untrusted playlist attribute: capped parse (same
        // budget as parse_json_ie), not plain parse_json.
        Value playlist = parse_json_capped(*playlist_text);
        std::vector<std::pair<std::string, Value>> entries;
        auto find_entry = [&](const std::string& key) -> Value* {
            for (auto& kv : entries) if (kv.first == key) return &kv.second;
            return nullptr;
        };
        for (auto& p : g111_items(playlist)) {
            std::string orig = g111_pystr(g111_req(p, "orig"));
            if (!entry_id.empty() && orig != entry_id) continue;
            Value entry = Value::object({
                {"formats", Value::array({})},
                {"thumbnails", Value::array({})},
                {"artist", g111_gv(p, "artist")},
                {"track", g111_gv(p, "title")},
                {"subtitles", Value::object({})}});
            const Value* tracks = g111_get(p, "tracks");
            if (tracks) for (auto& track : g111_items(*tracks)) {
                if (g111_gs(track, "kind") !=
                        std::optional<std::string>("subtitles")) continue;
                std::string file = g111_pystr(g111_req(track, "file"));
                size_t pos = file.find_first_not_of('/');
                entry.set(g111_pystr(g111_req(track, "label")),
                    Value::object({{"url", Value("https://archive.org/" +
                        (pos == std::string::npos ? "" : file.substr(pos)))}}));
            }
            entries.push_back({orig, entry});
        }
        auto metadata = ctx.json("https://archive.org/metadata/" + identifier,
                                 identifier);
        if (!metadata) throw ExtractorError("Unable to download JSON metadata");
        const Value& meta = g111_req(*metadata, "metadata");
        identifier = g111_pystr(g111_req(meta, "identifier"));
        Value info = Value::object({});
        if (auto v = g111_gs(meta, "title")) info.set("title", Value(*v));
        if (auto v = g111_clean_join(g111_gv(meta, "description")))
            info.set("description", Value(*v));
        auto uploader = g111_gs(meta, "uploader");
        if (!uploader) uploader = g111_gs(meta, "adder");
        if (uploader) info.set("uploader", Value(*uploader));
        auto creators = g111_creators(g111_gv(meta, "creator"));
        if (!creators.empty()) info.set("creators", g111_arr(creators));
        auto license = g111_gs(meta, "licenseurl");
        if (license && url_or_none(*license))
            info.set("license", Value(*license));
        auto date = g111_gs(meta, "date");
        if (date) if (auto v = unified_strdate(*date))
            info.set("release_date", Value(*v));
        for (auto& key : {"publicdate", "addeddate"}) {
            auto v = g111_gs(meta, key);
            if (v) if (auto ts = unified_timestamp(*v)) {
                info.set("timestamp", Value(*ts));
                break;
            }
        }
        if (auto v = g111_gs(meta, "venue")) info.set("location", Value(*v));
        if (auto v = g111_int(meta, "year")) info.set("release_year", Value(*v));
        info.set("id", Value(identifier));
        info.set("webpage_url",
                 Value("https://archive.org/details/" + identifier));
        static const std::set<std::string> kKnownExt = {
            "mp4","m4v","mov","webm","mkv","avi","mpg","mpeg","wmv","flv",
            "3gp","mp3","m4a","aac","ogg","opus","flac","wav","aiff","wma"};
        for (auto& f : g111_items(g111_req(*metadata, "files"))) {
            std::string name = g111_pystr(g111_req(f, "name"));
            Value* entry = find_entry(name);
            if (entry) {
                Value merged = g111_merge_dicts(*entry, Value::object({
                    {"id", Value(identifier + "/" + name)}}));
                auto title = g111_gs(f, "title");
                if (!title) title = g111_gs(f, "name");
                if (title) merged.set("title", Value(*title));
                if (auto v = g111_gs(f, "name"))
                    merged.set("display_id", Value(*v));
                if (auto v = g111_clean_join(g111_gv(f, "description")))
                    merged.set("description", Value(*v));
                auto fc = g111_creators(g111_gv(f, "creator"));
                if (!fc.empty()) merged.set("creators", g111_arr(fc));
                auto length = g111_gv(f, "length");
                auto dur = parse_duration(length);
                if (dur) merged.set("duration", Value(*dur));
                if (auto v = g111_int(f, "track"))
                    merged.set("track_number", Value(*v));
                if (auto v = g111_gs(f, "album")) merged.set("album", Value(*v));
                if (auto v = g111_int(f, "disc"))
                    merged.set("discnumber", Value(*v));
                if (auto v = g111_int(f, "year"))
                    merged.set("release_year", Value(*v));
                *entry = merged;
            } else {
                auto original = g111_gs(f, "original");
                entry = original ? find_entry(*original) : nullptr;
                if (!entry) continue;
            }
            if (g111_gs(f, "format") == std::optional<std::string>("Thumbnail")) {
                Value thumbs = g111_gv(*entry, "thumbnails");
                thumbs.as_array().push_back(Value::object({
                    {"id", Value(name)},
                    {"url", Value("https://archive.org/download/" +
                                  identifier + "/" + name)},
                    {"width", g111_olv(g111_int(f, "width"))},
                    {"height", g111_olv(g111_int(f, "width"))},
                    {"filesize", g111_olv(g111_int(f, "size"))}}));
                entry->set("thumbnails", thumbs);
            }
            std::optional<std::string> extension;
            size_t dot = name.rfind('.');
            if (dot != std::string::npos)
                extension = g111_lower(name.substr(dot + 1));
            bool is_private = g111_truthy(f, "private");
            if (extension && kKnownExt.count(*extension) && !is_private) {
                Value formats = g111_gv(*entry, "formats");
                formats.as_array().push_back(Value::object({
                    {"url", Value("https://archive.org/download/" +
                                  identifier + "/" + url_quote(name, "/"))},
                    {"format", g111_gv(f, "format")},
                    {"width", g111_olv(g111_int(f, "width"))},
                    {"height", g111_olv(g111_int(f, "height"))},
                    {"filesize", g111_olv(g111_int(f, "size"))},
                    {"protocol", Value("https")},
                    {"source_preference", Value(
                        g111_gs(f, "source") ==
                            std::optional<std::string>("original") ? 0 : -1)},
                    {"format_note", g111_gv(f, "source")}}));
                entry->set("formats", formats);
            }
        }
        for (auto& kv : entries)
            kv.second.set("_format_sort_fields",
                          Value::array({Value("source")}));
        if (entries.size() == 1) {
            info = entry_id.empty()
                ? g111_merge_dicts(info, entries[0].second)
                : g111_merge_dicts(entries[0].second, info);
        } else {
            std::vector<Value> list;
            for (auto& kv : entries) list.push_back(kv.second);
            info.set("_type", Value("playlist"));
            info.set("entries", g111_arr(list));
        }
        const Value* reviews = g111_get(*metadata, "reviews");
        if (reviews && reviews->truthy()) {
            std::vector<Value> comments;
            for (auto& review : g111_items(*reviews)) {
                std::string text;
                for (auto& key : {"reviewtitle", "reviewbody"}) {
                    auto v = g111_gs(review, key);
                    if (v && !v->empty()) {
                        if (!text.empty()) text += "\n\n";
                        text += *v;
                    }
                }
                auto created = g111_gs(review, "createdate");
                comments.push_back(Value::object({
                    {"id", g111_gv(review, "review_id")},
                    {"author", g111_gv(review, "reviewer")},
                    {"text", Value(text)},
                    {"timestamp", created
                        ? g111_olv(unified_timestamp(*created)) : Value()},
                    {"parent", Value("root")}}));
            }
            info.set("comments", g111_arr(comments));
        }
        return info;
    }
};
class YoutubeWebArchiveIE : public InfoExtractor {
    Value cdx(ExtractContext& ctx, const std::string& video_id,
              const std::string& url,
              const std::vector<std::string>& filters,
              const std::vector<std::string>& collapse,
              const std::map<std::string, std::string>& extra_query) {
        // query values that are lists upstream are joined by fetcher map;
        // fixture router keys on base URL.
        std::map<std::string, std::string> query = {
            {"url", url}, {"output", "json"},
            {"fl", "original,mimetype,length,timestamp"}, {"limit", "500"}};
        std::string filter_joined, collapse_joined;
        for (auto& f : filters) {
            if (!filter_joined.empty()) filter_joined += ",";
            filter_joined += f;
        }
        for (auto& c : collapse) {
            if (!collapse_joined.empty()) collapse_joined += ",";
            collapse_joined += c;
        }
        query["filter"] = filter_joined;
        query["collapse"] = collapse_joined;
        for (auto& kv : extra_query) query[kv.first] = kv.second;
        auto resp = ctx.json("https://web.archive.org/cdx/search/cdx",
                             video_id, false, std::nullopt, query);
        if (!resp || !resp->is_array()) return Value();
        auto rows = resp->as_array();
        if (rows.size() < 2) {
            if (!rows.empty())
                g111_warn(ctx, "Error while parsing CDX API response");
            return Value();
        }
        std::vector<Value> out;
        auto header = g111_items(rows[0]);
        for (size_t i = 1; i < rows.size(); ++i) {
            Value obj = Value::object({});
            auto row = g111_items(rows[i]);
            for (size_t k = 0; k < header.size() && k < row.size(); ++k)
                obj.set(g111_pystr(header[k]), row[k]);
            out.push_back(obj);
        }
        return g111_arr(out);
    }
    bool check_all(ExtractContext& ctx, const std::string& what) {
        auto args = configuration_arg(ctx.params, "check_all",
                                      "YoutubeWebArchive",
                                      std::vector<std::string>{});
        return std::find(args.begin(), args.end(), what) != args.end();
    }
public:
    std::string ie_key() const override { return "YoutubeWebArchive"; }
    std::string valid_url() const override {
        return R"((?:(?P<prefix>ytarchive:)|(?:https?://)?web\.archive\.org/(?:web/)?(?:(?P<date>[0-9]{14})?[0-9A-Za-z_*]*/)?(?:https?(?::|%3[Aa])//)?(?:(?:\w+\.)?youtube\.com(?::(?:80|443))?/watch(?:\.php)?(?:\?|%3[fF])(?:[^\#]+(?:&|%26))?v(?:=|%3[dD])|(?:wayback-fakeurl\.archive\.org/yt/)))(?P<id>[0-9A-Za-z_-]{11})(?::(?P<date2>[0-9]{14}))?(?:%26|[#&]|$))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto m = match_valid_url(url);
        std::string video_id = m.first["id"];
        std::optional<long long> url_date;
        for (auto& key : {"date", "date2"}) {
            if (m.first.count(key) && !m.first[key].empty())
                url_date = int_or_none(Value(m.first[key]));
            if (url_date) break;
        }
        auto video_info = ctx.json("https://web.archive.org/__wb/videoinfo",
            video_id, true, std::nullopt,
            {{"vtype", "youtube"}, {"vid", video_id}});
        if (!video_info) throw ExtractorError("Unable to download JSON metadata");
        const Value* formats_v = g111_get(*video_info, "formats");
        if (!formats_v || !formats_v->truthy())
            throw ExtractorError(
                "The requested video is not archived or indexed", true);
        // capture dates
        std::vector<long long> all_captures;
        Value cdx_resp = cdx(ctx, video_id,
            "https://www.youtube.com/watch?v=" + video_id,
            {"statuscode:200", "mimetype:text/html"},
            {"timestamp:6", "digest"}, {{"matchType", "prefix"}});
        if (cdx_resp.is_array())
            for (auto& r : cdx_resp.as_array())
                if (auto ts = g111_int(r, "timestamp"))
                    all_captures.push_back(*ts);
        std::sort(all_captures.begin(), all_captures.end());
        std::vector<long long> modern;
        for (auto c : all_captures)
            if (c >= 20200701000000LL) modern.push_back(c);
        std::vector<long long> capture_dates;
        if (!modern.empty()) capture_dates.push_back(modern[0]);
        if (url_date) capture_dates.push_back(*url_date);
        if (!all_captures.empty()) capture_dates.push_back(all_captures[0]);
        if (check_all(ctx, "captures")) {
            capture_dates.insert(capture_dates.end(), modern.begin(), modern.end());
            capture_dates.insert(capture_dates.end(), all_captures.begin(),
                                 all_captures.end());
        }
        capture_dates.push_back(20050214000000LL);
        capture_dates.push_back(20500101000000LL);
        std::vector<long long> dedup;
        for (auto c : capture_dates)
            if (c && std::find(dedup.begin(), dedup.end(), c) == dedup.end())
                dedup.push_back(c);
        Value info = Value::object({{"id", Value(video_id)}});
        for (auto capture : dedup) {
            auto webpage = ctx.webpage(
                "https://web.archive.org/web/" + std::to_string(capture) +
                    "if_/http://www.youtube.com/watch?v=" + video_id,
                video_id, false);
            std::string page = webpage ? *webpage : "";
            Value current = Value::object({});
            Value player = search_json(
                R"((?:window\s*\[\s*["']ytInitialPlayerResponse["']\s*\]|ytInitialPlayerResponse)\s*=[(\s]*)",
                page, "initial player response", video_id, "",
                R"({(?s:.+)})", false, Value::object({}), nullptr, ctx.warn);
            const Value* details = g111_get(player, "videoDetails");
            const Value* micro = g111_get(player, "microformat");
            const Value* micro_r = micro
                ? g111_get(*micro, "playerMicroformatRenderer") : nullptr;
            auto text_of = [&](const Value* obj, const char* key) {
                if (!obj) return std::optional<std::string>{};
                const Value* v = g111_get(*obj, key);
                if (!v) return std::optional<std::string>{};
                if (v->is_string()) return std::optional<std::string>(v->as_string());
                if (v->is_object()) {
                    if (auto s = g111_gs(*v, "simpleText")) return s;
                    const Value* runs = g111_get(*v, "runs");
                    if (runs) {
                        std::string joined;
                        for (auto& run : g111_items(*runs))
                            joined += g111_gs(run, "text").value_or("");
                        if (!joined.empty())
                            return std::optional<std::string>(joined);
                    }
                }
                return std::optional<std::string>{};
            };
            auto title = details ? g111_gs(*details, "title") : std::nullopt;
            if (!title) title = text_of(micro_r, "title");
            if (!title) {
                SearchOpts o; o.warn = ctx.warn; o.default_value = Value("");
                auto page_title = html_extract_title(page, "title", o);
                if (page_title) {
                    auto t = g111_rx(ctx,
                        {R"((?:YouTube\s*-\s*(.*)$)|(?:(.*)\s*-\s*YouTube$))"},
                        *page_title, "title");
                    if (t) title = t;
                }
            }
            if (!title) {
                SearchOpts o; o.warn = ctx.warn; o.default_value = Value();
                title = html_search_meta(
                    {"og:title", "twitter:title", "title"}, page,
                    std::nullopt, o);
            }
            if (title) current.set("title", Value(*title));
            auto description = details ? g111_gs(*details, "shortDescription")
                                       : std::nullopt;
            if (!description) description = text_of(micro_r, "description");
            if (description) current.set("description", Value(*description));
            std::optional<std::string> upload_date;
            if (micro_r) for (auto& key : {"uploadDate", "publishDate"}) {
                auto v = g111_gs(*micro_r, key);
                if (v) upload_date = unified_strdate(*v);
                if (upload_date) break;
            }
            if (upload_date) current.set("upload_date", Value(*upload_date));
            auto uploader = details ? g111_gs(*details, "author") : std::nullopt;
            if (uploader) current.set("uploader", Value(*uploader));
            auto channel_id = details ? str_or_none(g111_gv(*details, "channelId"))
                                      : std::nullopt;
            if (!channel_id && micro_r)
                channel_id = str_or_none(g111_gv(*micro_r, "externalChannelId"));
            if (channel_id) {
                current.set("channel_id", Value(*channel_id));
                current.set("channel_url", Value(
                    "https://www.youtube.com/channel/" + *channel_id));
            }
            std::optional<long long> duration;
            if (details) duration = g111_int(*details, "lengthSeconds");
            if (!duration && micro_r)
                duration = g111_int(*micro_r, "lengthSeconds");
            if (duration) current.set("duration", Value(*duration));
            auto owner = micro_r ? g111_gs(*micro_r, "ownerProfileUrl")
                                 : std::nullopt;
            std::optional<std::string> uploader_id;
            if (owner) {
                auto mm = findall_regex(R"(user/([^/#&?]+))", *owner);
                if (!mm.empty() && mm[0].size() > 1) uploader_id = mm[0][1];
            }
            if (uploader_id) {
                current.set("uploader_id", Value(*uploader_id));
                current.set("uploader_url", Value(
                    "https://www.youtube.com/user/" + *uploader_id));
            }
            if (g111_get(current, "title")) {
                info = g111_merge_dicts(info, current);
                if (!check_all(ctx, "captures")) break;
            }
        }
        // thumbnails
        bool try_all = check_all(ctx, "thumbnails");
        std::vector<std::string> servers = {"i.ytimg.com"};
        if (try_all) {
            servers = {"i.ytimg.com", "img.youtube.com"};
            for (char c : {'i', 's'})
                for (int n : {0, 1, 2, 3, 4, 9})
                    servers.push_back(std::string(1, c) +
                        (n ? std::to_string(n) : "") + ".ytimg.com");
        }
        std::vector<Value> thumbnails;
        for (auto& server : servers) {
            for (auto& ext : try_all ? std::vector<std::string>{"jpg", "webp"}
                                     : std::vector<std::string>{"jpg"}) {
                std::string thumb_url = "http://" + server +
                    (ext == "webp" ? "/vi_webp/" : "/vi/") + video_id;
                Value resp = cdx(ctx, video_id, thumb_url,
                    {"statuscode:200", "mimetype:image/(?:webp|jpeg)"},
                    {"urlkey"}, {{"matchType", "prefix"}});
                if (!resp.is_array() || resp.as_array().empty()) continue;
                for (auto& t : resp.as_array()) {
                    long long ts = g111_int(t, "timestamp")
                        .value_or(20050214000000LL);
                    thumbnails.push_back(Value::object({
                        {"url", Value("https://web.archive.org/web/" +
                                      std::to_string(ts) + "if_/" +
                                      g111_pystr(g111_gv(t, "original")))},
                        {"filesize", g111_olv(g111_int(t, "length"))},
                        {"preference", g111_olv(g111_int(t, "length"))}}));
                }
                if (!try_all) break;
            }
            if (!try_all && !thumbnails.empty()) break;
        }
        Value thumbs_arr = g111_arr(thumbnails);
        remove_duplicate_formats(thumbs_arr);
        info.set("thumbnails", thumbs_arr);
        // formats (itag table subset: common itags; unknown itags keep
        // only format_id/url/ext/filesize like upstream _FORMATS.get)
        static const std::map<std::string, Value> kFormats = {
            {"18", Value::object({{"ext",Value("mp4")},{"width",Value(640)},{"height",Value(360)},{"acodec",Value("aac")},{"vcodec",Value("h264")}})},
            {"22", Value::object({{"ext",Value("mp4")},{"width",Value(1280)},{"height",Value(720)},{"acodec",Value("aac")},{"vcodec",Value("h264")}})},
            {"37", Value::object({{"ext",Value("mp4")},{"width",Value(1920)},{"height",Value(1080)},{"acodec",Value("aac")},{"vcodec",Value("h264")}})},
            {"43", Value::object({{"ext",Value("webm")},{"width",Value(640)},{"height",Value(360)},{"acodec",Value("vorbis")},{"vcodec",Value("vp8")}})},
            {"140", Value::object({{"ext",Value("m4a")},{"acodec",Value("aac")},{"vcodec",Value("none")}})},
            {"251", Value::object({{"ext",Value("webm")},{"acodec",Value("opus")},{"vcodec",Value("none")}})},
            {"137", Value::object({{"ext",Value("mp4")},{"height",Value(1080)},{"vcodec",Value("h264")},{"acodec",Value("none")}})},
            {"248", Value::object({{"ext",Value("webm")},{"height",Value(1080)},{"vcodec",Value("vp9")},{"acodec",Value("none")}})},
        };
        auto parse_fmt = [&](const Value& fmt,
                             const Value& extra) -> std::optional<Value> {
            auto u = g111_gs(fmt, "url");
            if (!u || !url_or_none(*u)) return std::nullopt;
            auto qp = parse_qs(*u);
            const auto* itag = qp.get("itag");
            std::optional<std::string> format_id =
                itag && !itag->empty()
                    ? std::optional<std::string>((*itag)[0]) : std::nullopt;
            Value out = Value::object({{"format_id", g111_ov(format_id)}});
            if (format_id && kFormats.count(*format_id))
                for (auto& kv : kFormats.at(*format_id).as_object())
                    out.set(kv.first, kv.second);
            out.set("url", Value("https://web.archive.org/web/2id_/" + *u));
            if (auto ext = g111_gs(fmt, "ext")) out.set("ext", Value(*ext));
            const auto* clen = qp.get("clen");
            if (clen && !clen->empty())
                out.set("filesize",
                        g111_olv(int_or_none(Value((*clen)[0]))));
            for (auto& kv : extra.as_object()) out.set(kv.first, kv.second);
            return out;
        };
        std::vector<Value> formats;
        if (g111_truthy(*video_info, "dmux")) {
            const Value* vf = g111_get(*formats_v, "video");
            const Value* af = g111_get(*formats_v, "audio");
            if (vf) for (auto& f : g111_items(*vf))
                if (auto parsed = parse_fmt(f, Value::object({
                        {"acodec", Value("none")}}))) formats.push_back(*parsed);
            if (af) for (auto& f : g111_items(*af))
                if (auto parsed = parse_fmt(f, Value::object({
                        {"vcodec", Value("none")}}))) formats.push_back(*parsed);
        } else {
            for (auto& f : g111_items(*formats_v))
                if (auto parsed = parse_fmt(f, Value::object({})))
                    formats.push_back(*parsed);
        }
        info.set("formats", g111_arr(formats));
        return info;
    }
};

// ---- cbs.py ----
Value g111_tp_metadata(ExtractContext& ctx, const std::string& path,
                       const std::string& video_id) {
    auto resp = ctx.json("https://link.theplatform.com/s/" + path, video_id,
                         true, std::nullopt, {{"format", "preview"}});
    Value meta = resp ? *resp : Value::object({});
    Value info = Value::object({});
    auto set_str = [&](const char* out, const char* in) {
        auto v = g111_gs(meta, in);
        if (v) info.set(out, Value(*v));
    };
    set_str("title", "title"); set_str("episode", "title");
    set_str("description", "description");
    auto thumb = g111_gs(meta, "defaultThumbnailUrl");
    if (thumb && url_or_none(*thumb)) info.set("thumbnail", Value(*thumb));
    if (auto v = float_or_none(g111_gv(meta, "duration"), 1000))
        info.set("duration", Value(*v));
    if (auto v = float_or_none(g111_gv(meta, "pubDate"), 1000))
        info.set("timestamp", Value(*v));
    set_str("uploader", "billingCode");
    auto author = g111_gs(meta, "author");
    if (author && !author->empty())
        info.set("creators", g111_arr({Value(*author)}));
    std::vector<Value> categories;
    const Value* cats = g111_get(meta, "categories");
    if (cats) for (auto& c : g111_items(*cats)) {
        auto label = g111_gs(c, "label");
        if (!label || *label == "category") {
            auto name = g111_gs(c, "name");
            if (name && !name->empty()) categories.push_back(Value(*name));
        }
    }
    if (!categories.empty()) info.set("categories", g111_arr(categories));
    auto keywords = g111_gs(meta, "keywords");
    if (keywords && !keywords->empty()) {
        std::vector<Value> tags;
        std::string cur;
        for (size_t i = 0; i <= keywords->size(); ++i) {
            if (i == keywords->size() || (*keywords)[i] == ';' ||
                (*keywords)[i] == ',') {
                size_t b = cur.find_first_not_of(" ");
                if (b != std::string::npos) tags.push_back(Value(cur.substr(b)));
                cur.clear();
                if (i < keywords->size() && i + 1 < keywords->size() &&
                    (*keywords)[i + 1] == ' ') ++i;
            } else cur += (*keywords)[i];
        }
        if (!tags.empty()) info.set("tags", g111_arr(tags));
    }
    const Value* ratings = g111_get(meta, "ratings");
    if (ratings) for (auto& r : g111_items(*ratings)) {
        auto rating = g111_gv(r, "rating");
        if (auto age = parse_age_limit(rating)) {
            info.set("age_limit", Value(*age));
            break;
        }
    }
    auto site_field = [&](std::vector<std::string> suffixes) {
        for (auto& kv : meta.as_object())
            for (auto& suffix : suffixes)
                if (kv.first.size() > suffix.size() &&
                    kv.first.compare(kv.first.size() - suffix.size(),
                                     suffix.size(), suffix) == 0 &&
                    kv.second.truthy())
                    return std::optional<Value>(kv.second);
        return std::optional<Value>{};
    };
    if (auto v = site_field({"$seasonNumber"}))
        if (auto n = int_or_none(*v)) info.set("season_number", Value(*n));
    if (auto v = site_field({"$episodeNumber", "$airOrder"}))
        if (auto n = int_or_none(*v)) info.set("episode_number", Value(*n));
    if (auto v = site_field({"$show", "$seriesTitle", "$seriesShortTitle"})) {
        if (v->is_string()) info.set("series", *v);
        else if (v->is_array())
            for (auto& x : v->as_array())
                if (x.is_string()) { info.set("series", x); break; }
    }
    if (auto v = site_field({"$region"}))
        if (v->is_string()) info.set("location", *v);
    if (auto v = site_field({"$programmingType", "$type"}))
        if (v->is_string()) info.set("media_type", *v);
    std::vector<Value> chapters;
    const Value* ch = g111_get(meta, "chapters");
    if (ch) for (auto& c : g111_items(*ch)) {
        Value chapter = Value::object({});
        if (auto v = float_or_none(g111_gv(c, "startTime"), 1000))
            chapter.set("start_time", Value(*v));
        if (auto v = float_or_none(g111_gv(c, "endTime"), 1000))
            chapter.set("end_time", Value(*v));
        chapters.push_back(chapter);
    }
    if (chapters.size() > 1 ||
        (!chapters.empty() && g111_get(chapters[0], "end_time")))
        info.set("chapters", g111_arr(chapters));
    Value subtitles = Value::object({});
    const Value* captions = g111_get(meta, "captions");
    if (captions) for (auto& c : g111_items(*captions)) {
        auto src = g111_gs(c, "src");
        if (!src || !url_or_none(*src)) continue;
        std::string lang = g111_gs(c, "lang").value_or("en");
        Value list = subtitles.find(lang) ? *subtitles.find(lang)
                                          : Value::array({});
        list.as_array().push_back(Value::object({
            {"url", Value(*src)},
            {"ext", g111_ov(mimetype2ext(g111_gs(c, "type")))}}));
        subtitles.set(lang, list);
    }
    info.set("subtitles", subtitles);
    return info;
}
std::pair<std::vector<Value>, Value> g111_tp_smil(ExtractContext& ctx,
        const std::string& smil_url, const std::string& video_id) {
    auto xml = download_xml(ctx.fetch, smil_url, video_id, std::nullopt,
                            true, std::nullopt, {},
                            {{"format", "SMIL"}},
                            ctx.shared_manifest_budget(), ctx.warn);
    if (!xml) throw ExtractorError("Unable to download XML metadata");
    // error ref check (theplatform)
    auto refs = findall_regex(R"(<ref[^>]+src=["']([^"']+)["'][^>]*>)", *xml);
    for (auto& r : refs) {
        if (r.size() < 2) continue;
        auto params = findall_regex(
            R"(<param[^>]+name=["']exception["'][^>]+value=["']([^"']+)["'])",
            *xml);
        if (!params.empty() && params[0].size() > 1) {
            if (params[0][1] == "GeoLocationBlocked")
                throw GeoRestrictedError("Geo restricted");
            if (r[1].rfind("http://link.theplatform.com/s/errorFiles/"
                           "Unavailable.", 0) == 0)
                throw ExtractorError("Unavailable", true);
        }
    }
    ManifestOpts mo;
    mo.f4m_params = {{"g", "UXWGVKRWHFSP"}, {"hdcore", "3.0.3"}};
    // ctx.smil_formats fetches again; serve via manifest opts is not
    // possible for already-fetched xml, so refetch through ctx (fixture
    // router is idempotent). Deviation: extra fetch.
    ManifestDeps deps = ctx.manifest_deps();
    auto pair = extract_smil_formats_and_subtitles(ctx.fetch, smil_url,
                                                   video_id, deps, mo);
    // CBS _parse_smil_subtitles params
    Value subtitles = pair.second;
    for (auto& ke : std::vector<std::pair<std::string, std::string>>{
            {"sMPTE-TTCCURL", "tt"}, {"ClosedCaptionURL", "ttml"},
            {"webVTTCaptionURL", "vtt"}}) {
        auto mm = findall_regex(
            "<param[^>]+name=[\"']" + ke.first +
                "[\"'][^>]+value=[\"']([^\"']+)[\"']", *xml);
        if (mm.empty() || mm[0].size() < 2 || mm[0][1].empty()) continue;
        Value list = subtitles.find("en") ? *subtitles.find("en")
                                          : Value::array({});
        list.as_array().push_back(Value::object({
            {"ext", Value(ke.second)}, {"url", Value(mm[0][1])}}));
        subtitles.set("en", list);
    }
    return {pair.first, subtitles};
}
class CBSIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "CBS"; }
    bool working() const override { return false; }
    std::string valid_url() const override {
        return R"((?:cbs:|https?://(?:www\.)?(?:cbs\.com/(?:shows|movies)/(?:video|[^/]+/video|[^/]+)/|colbertlateshow\.com/(?:video|podcasts)/))(?P<id>[\w-]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto content_id = match_id(url);
        if (!content_id) throw UnsupportedError(url);
        auto xml = download_xml(ctx.fetch,
            "https://can.cbs.com/thunder/player/videoPlayerService.php",
            content_id, std::nullopt, true, std::nullopt, {},
            {{"partner", "cbs"}, {"contentId", *content_id}},
            ctx.shared_manifest_budget(), ctx.warn);
        if (!xml) throw ExtractorError("Unable to download XML metadata");
        auto items = findall_regex(R"((?s)<item>(.*?)</item>)", *xml);
        std::string first_item = items.empty() ? "" : items[0][1];
        auto xpath_text = [&](const std::string& item, const char* tag) {
            return xml_find_text(item, tag);
        };
        auto title = xpath_text(first_item, "videoTitle");
        if (!title) title = xpath_text(first_item, "videotitle");
        std::vector<std::pair<std::string, std::map<std::string, std::string>>>
            asset_types;
        bool has_drm = false;
        auto add_asset = [&](const std::string& type,
                             std::map<std::string, std::string> query) {
            for (auto& kv : asset_types) if (kv.first == type) return;
            asset_types.push_back({type, query});
        };
        if (items.empty()) {
            add_asset("fallback", {{"mbr", "true"},
                {"formats", "M3U+none,MPEG4,M3U+appleHlsEncryption,MP3"}});
        }
        for (auto& item_m : items) {
            std::string item = item_m[1];
            auto asset_type = xpath_text(item, "assetType");
            std::map<std::string, std::string> query = {{"mbr", "true"}};
            std::string type;
            if (!asset_type || asset_type->empty()) {
                type = "fallback";
                query["formats"] = "M3U+none,MPEG4,M3U+appleHlsEncryption,MP3";
            } else {
                type = *asset_type;
                query["assetTypes"] = type;
                bool excluded = false;
                for (auto& ex : {"HLS_FPS", "DASH_CENC", "OnceURL"})
                    if (g111_contains(type, ex)) excluded = true;
                if (excluded) {
                    if (g111_contains(type, "DASH_CENC")) has_drm = true;
                    continue;
                }
                if (type.rfind("HLS", 0) == 0 ||
                    g111_contains(type, "StreamPack"))
                    query["formats"] = "MPEG4,M3U";
                else if (type == "RTMP" || type == "WIFI" || type == "3G")
                    query["formats"] = "MPEG4,FLV";
            }
            add_asset(type, query);
        }
        if (asset_types.empty() && has_drm)
            throw ExtractorError("This video is DRM protected", true);
        std::string tp_path = "dJ5BDC/media/guid/2198311517/" + *content_id;
        std::string tp_release = "https://link.theplatform.com/s/" + tp_path;
        Value info = g111_tp_metadata(ctx, tp_path, *content_id);
        std::vector<Value> formats;
        Value subtitles = Value::object({});
        std::optional<std::string> last_error;
        for (auto& at : asset_types) {
            std::map<std::string, std::vector<std::string>> q;
            for (auto& kv : at.second) q[kv.first] = {kv.second};
            try {
                auto pair = g111_tp_smil(ctx, update_url_query(tp_release, q),
                                         *content_id);
                formats.insert(formats.end(), pair.first.begin(), pair.first.end());
                subtitles = merge_subtitles({subtitles, pair.second});
            } catch (const ExtractorError& e) {
                last_error = e.what();
                if (at.first != "fallback") continue;
                q["formats"] = {""};
                try {
                    auto pair = g111_tp_smil(ctx,
                        update_url_query(tp_release, q), *content_id);
                    formats.insert(formats.end(), pair.first.begin(),
                                   pair.first.end());
                    subtitles = merge_subtitles({subtitles, pair.second});
                } catch (const ExtractorError& e2) {
                    last_error = e2.what();
                    continue;
                }
            }
        }
        if (last_error && formats.empty())
            throw ExtractorError(*last_error, true);
        Value extra = Value::object({
            {"title", g111_ov(title)},
            {"series", g111_ov(xpath_text(first_item, "seriesTitle"))},
            {"season_number", g111_olv(int_or_none(Value(
                xpath_text(first_item, "seasonNumber").value_or(""))))},
            {"episode_number", g111_olv(int_or_none(Value(
                xpath_text(first_item, "episodeNumber").value_or(""))))},
            {"duration", g111_olv(int_or_none(Value(
                xpath_text(first_item, "videoLength").value_or("")), 1000))},
            {"thumbnail", Value()},
            {"id", Value(*content_id)},
            {"formats", g111_arr(formats)},
            {"subtitles", subtitles}});
        auto preview = xpath_text(first_item, "previewImageURL");
        if (preview && url_or_none(*preview))
            extra.set("thumbnail", Value(*preview));
        for (auto& kv : extra.as_object())
            if (!kv.second.is_null()) info.set(kv.first, kv.second);
        return info;
    }
};
class ParamountPressExpressIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "ParamountPressExpress"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?paramountpressexpress\.com(?:/[\w-]+)+/(?P<yt>yt-)?video/?\?watch=(?P<id>[\w-]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto m = match_valid_url(url);
        std::string display_id = m.first["id"];
        if (m.first.count("yt") && !m.first["yt"].empty())
            return url_result(display_id, std::string("Youtube"));
        auto webpage = ctx.webpage(url, display_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        std::string video_id = g111_rx_fatal(ctx,
            {R"(\bvideo_id\s*=\s*["'](\d+)["']\s*,)"}, *webpage,
            "Brightcove ID");
        std::string token = g111_rx_fatal(ctx,
            {R"(\btoken\s*=\s*["']([\w.-]+)["'])"}, *webpage, "token");
        auto player_html = get_element_html_by_id("vcbrightcoveplayer",
                                                  *webpage);
        Value player = extract_attributes(player_html ? *player_html : "");
        std::string account = g111_gs(player, "data-account")
            .value_or("6055873637001");
        std::string player_id = g111_gs(player, "data-player")
            .value_or("OtLKgXlO9F");
        std::string embed = g111_gs(player, "data-embed").value_or("default");
        return url_result(smuggle_url(
            "https://players.brightcove.net/" + account + "/" + player_id +
                "_" + embed + "/index.html?videoId=" + video_id,
            Value::object({{"token", Value(token)}})),
            std::string("BrightcoveNew"));
    }
};

// ---- douyutv.py ----
std::map<std::string, std::string> g111_douyu_sign(ExtractContext& ctx) {
    std::map<std::string, std::string> out;
    const Value* sign = ctx.params.find("douyu_sign");
    if (sign && sign->is_object())
        for (auto& kv : sign->as_object())
            out[kv.first] = g111_pystr(kv.second);
    if (out.empty()) out["sign"] = "PLACEHOLDER";
    return out;
}
std::string g111_postdata(
        const std::vector<std::pair<std::string, std::string>>& params) {
    std::vector<std::pair<std::string, std::vector<std::string>>> q;
    for (auto& kv : params) q.push_back({kv.first, {kv.second}});
    auto bytes = urlencode_postdata(q);
    return std::string(bytes.begin(), bytes.end());
}
class DouyuTVIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "DouyuTV"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?douyu(?:tv)?\.com/(topic/\w+\?rid=|(?:[^/]+/))*(?P<id>[A-Za-z0-9]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto video_id = match_id(url);
        if (!video_id) throw UnsupportedError(url);
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        std::string room_id = g111_rx_fatal(ctx,
            {R"(\$ROOM\.room_id\s*=\s*(\d+))"}, *webpage, "room id");
        if (g111_rx(ctx, {R"("videoLoop"\s*:\s*(\d+))"}, *webpage, "loop")
                .value_or("") == "1")
            throw UserNotLive("The channel is auto-playing VODs");
        if (g111_rx(ctx, {R"(\$ROOM\.show_status\s*=\s*(\d+))"}, *webpage,
                    "status").value_or("") == "2")
            throw UserNotLive();
        long long now = g111_param(ctx, "douyu_time")
            ? std::stoll(*g111_param(ctx, "douyu_time"))
            : (long long)std::time(nullptr);
        std::map<std::string, std::string> query = {
            {"aid", "wp"}, {"client_sys", "wp"},
            {"time", std::to_string(now)},
            {"auth", g111_param(ctx, "douyu_auth").value_or("PLACEHOLDER")}};
        auto room_resp = ctx.json(
            "http://www.douyutv.com/api/v1/room/" + room_id, video_id,
            false, std::nullopt, query);
        Value room = room_resp ? g111_gv(*room_resp, "data") : Value();
        if (room.is_object() &&
            g111_gs(room, "show_status") == std::optional<std::string>("2"))
            throw UserNotLive();
        // JS sign func presence checked like upstream (fatal=False here,
        // then _get_sign_func); signing itself from params.
        auto sign_func = g111_rx(ctx,
            {R"((?:<script.*)?<script[^>]*>(.*?ub98484234.*?)</script>)"},
            *webpage, "JS sign func");
        if (!sign_func) {
            auto resp = ctx.json(
                "https://www.douyu.com/swf_api/homeH5Enc?rids=" + room_id,
                video_id);
            if (!resp) throw ExtractorError("Unable to download JSON metadata");
            const Value& data = g111_req(*resp, "data");
            (void)g111_req(data, ("room" + room_id).c_str());
        }
        auto sign = g111_douyu_sign(ctx);
        auto fetch_rate = [&](long long rate) {
            std::vector<std::pair<std::string, std::string>> form = {
                {"rate", std::to_string(rate)}};
            for (auto& kv : sign) form.push_back(kv);
            auto resp = download_json(ctx.fetch,
                "https://www.douyu.com/lapi/live/getH5Play/" + room_id,
                video_id, std::nullopt, true, g111_postdata(form),
                {}, {}, nullptr, ctx.warn);
            if (!resp) throw ExtractorError("Unable to download JSON metadata");
            return *resp;
        };
        std::vector<Value> stream_formats = {fetch_rate(0)};
        const Value* first_data = g111_get(stream_formats[0], "data");
        std::optional<long long> first_rate =
            first_data ? g111_int(*first_data, "rate") : std::nullopt;
        const Value* multirates =
            first_data ? g111_get(*first_data, "multirates") : nullptr;
        if (multirates) for (auto& mr : g111_items(*multirates)) {
            auto rate = g111_int(mr, "rate");
            if (rate && rate != first_rate)
                stream_formats.push_back(fetch_rate(*rate));
        }
        std::vector<Value> formats;
        for (auto& sf : stream_formats) {
            const Value* data = g111_get(sf, "data");
            if (!data) continue;
            auto rtmp_url = g111_gs(*data, "rtmp_url");
            auto rtmp_live = g111_gs(*data, "rtmp_live");
            std::optional<std::string> stream_url;
            if (rtmp_url && rtmp_live)
                stream_url = urljoin(*rtmp_url, *rtmp_live);
            if (!stream_url) continue;
            auto rate_id = g111_int(*data, "rate");
            const Value* rates = g111_get(*data, "multirates");
            std::optional<Value> rate_info;
            if (rates) for (auto& mr : g111_items(*rates))
                if (g111_int(mr, "rate") == rate_id) { rate_info = mr; break; }
            auto ext = determine_ext(*stream_url);
            Value f = Value::object({
                {"url", Value(*stream_url)},
                {"format_id", g111_ov(rate_id
                    ? std::optional<std::string>(std::to_string(*rate_id))
                    : std::nullopt)},
                {"ext", ext && *ext == "m3u8" ? Value("mp4") : g111_ov(ext)},
                {"protocol", Value(ext && *ext == "m3u8"
                                       ? "m3u8_native" : "https")},
                {"quality", rate_id ? Value(*rate_id == 0 ? 0 : (*rate_id % 10000) - 10000) : Value()}});
            if (rate_info) {
                if (auto name = g111_gs(*rate_info, "name"))
                    f.set("format", Value(*name));
                if (auto bit = g111_int(*rate_info, "bit"))
                    f.set("tbr", Value(*bit));
            }
            formats.push_back(f);
        }
        Value out = Value::object({
            {"id", Value(room_id)}, {"formats", g111_arr(formats)},
            {"is_live", Value(true)}});
        if (room.is_object()) {
            auto room_url = g111_gs(room, "url");
            if (room_url && room_url->size() > 1)
                out.set("display_id", Value(room_url->substr(1)));
            auto room_name = g111_gs(room, "room_name");
            if (room_name) out.set("title", Value(unescape_html(*room_name)));
            if (auto v = g111_gs(room, "show_details"))
                out.set("description", Value(*v));
            if (auto v = g111_gs(room, "nickname"))
                out.set("uploader", Value(*v));
            auto thumb = g111_gs(room, "room_src");
            if (thumb && url_or_none(*thumb))
                out.set("thumbnail", Value(*thumb));
        }
        return out;
    }
};
class DouyuShowIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "DouyuShow"; }
    std::string valid_url() const override {
        return R"(https?://v(?:mobile)?\.douyu\.com/show/(?P<id>[0-9a-zA-Z]+))";
    }
    Value real_extract(const std::string& url_in, ExtractContext& ctx) override {
        std::string url = g111_replace(url_in, "vmobile.", "v.");
        auto video_id = match_id(url);
        if (!video_id) throw UnsupportedError(url);
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value video_info = search_json(R"(<script>\s*window\.\$DATA\s*=)",
            webpage, "video info", video_id, "", R"({(?s:.+)})", true,
            std::nullopt,
            [](const std::string& s) { return js_to_json(s); }, ctx.warn);
        auto sign_func = g111_rx(ctx,
            {R"((?:<script.*)?<script[^>]*>(.*?ub98484234.*?)</script>)"},
            *webpage, "JS sign func");
        if (!sign_func)
            throw RegexNotFoundError("Unable to extract JS sign func");
        const Value& room = g111_req(video_info, "ROOM");
        (void)g111_req(room, "point_id");
        std::vector<std::pair<std::string, std::string>> form = {
            {"vid", *video_id}};
        for (auto& kv : g111_douyu_sign(ctx)) form.push_back(kv);
        auto url_info = download_json(ctx.fetch,
            "https://v.douyu.com/api/stream/getStreamUrl", video_id,
            std::nullopt, true, g111_postdata(form), {}, {}, nullptr,
            ctx.warn);
        if (!url_info) throw ExtractorError("Unable to download JSON metadata");
        static const std::map<std::string, std::string> kNames = {
            {"super", "原画"}, {"high", "超清"}, {"normal", "高清"}};
        static const std::map<std::string, long long> kQuality = {
            {"super", -1}, {"high", -2}, {"normal", -3}};
        static const std::map<std::string, std::string> kRes = {
            {"super", "1920x1080"}, {"high", "1280x720"},
            {"normal", "852x480"}};
        std::vector<Value> formats;
        const Value* data = g111_get(*url_info, "data");
        const Value* thumb_video = data ? g111_get(*data, "thumb_video")
                                        : nullptr;
        if (thumb_video && thumb_video->is_object()) {
            for (auto& kv : thumb_video->as_object()) {
                const std::string& name = kv.first;
                auto vurl = kv.second.is_object()
                    ? g111_gs(kv.second, "url") : std::nullopt;
                if (vurl && url_or_none(*vurl)) {
                    auto ext = determine_ext(*vurl);
                    Value f = Value::object({
                        {"format", kNames.count(name)
                            ? Value(kNames.at(name)) : Value()},
                        {"format_id", Value(name)},
                        {"url", Value(*vurl)},
                        {"quality", kQuality.count(name)
                            ? Value(kQuality.at(name)) : Value()},
                        {"ext", ext && *ext == "m3u8" ? Value("mp4")
                                                      : g111_ov(ext)},
                        {"protocol", Value(ext && *ext == "m3u8"
                                               ? "m3u8_native" : "https")}});
                    if (kRes.count(name))
                        for (auto& rk : parse_resolution(kRes.at(name)))
                            f.set(rk.first, Value(rk.second));
                    formats.push_back(f);
                } else if (ctx.screen) {
                    ctx.screen("\"" + (kNames.count(name) ? kNames.at(name)
                                                         : name) +
                               "\" format may require logging in.");
                }
            }
        }
        Value out = Value::object({
            {"id", Value(*video_id)}, {"formats", g111_arr(formats)}});
        const Value* data_v = g111_get(video_info, "DATA");
        if (data_v) {
            const Value* content = g111_get(*data_v, "content");
            if (content) {
                if (auto v = g111_gs(*content, "title"))
                    out.set("title", Value(*v));
                if (auto v = g111_gs(*content, "author"))
                    out.set("uploader", Value(*v));
                if (auto v = str_or_none(g111_gv(*content, "up_id")))
                    out.set("uploader_id", Value(*v));
                if (auto v = g111_int(*content, "video_duration"))
                    out.set("duration", Value(*v));
                auto thumb = g111_gs(*content, "video_pic");
                if (thumb && url_or_none(*thumb))
                    out.set("thumbnail", Value(*thumb));
                if (auto v = g111_int(*content, "create_time"))
                    out.set("timestamp", Value(*v));
                if (auto v = g111_int(*content, "view_num"))
                    out.set("view_count", Value(*v));
            }
            std::vector<Value> tags;
            const Value* tag_list = g111_get(*data_v, "videoTag");
            if (tag_list) for (auto& t : g111_items(*tag_list)) {
                auto name = g111_gs(t, "tagName");
                if (name) tags.push_back(Value(*name));
            }
            if (!tags.empty()) out.set("tags", g111_arr(tags));
        }
        return out;
    }
};
}  // namespace
void register_final111_extractors(
        std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // SafariIE/Api before Course (suitable exclusion upstream).
    out.push_back(std::make_shared<SafariIE>());
    out.push_back(std::make_shared<SafariApiIE>());
    out.push_back(std::make_shared<SafariCourseIE>());
    out.push_back(std::make_shared<FranceTVIE>());
    out.push_back(std::make_shared<FranceTVSiteIE>());
    out.push_back(std::make_shared<FranceTVInfoIE>());
    out.push_back(std::make_shared<WeiboIE>());
    out.push_back(std::make_shared<WeiboVideoIE>());
    out.push_back(std::make_shared<WeiboUserIE>());
    out.push_back(std::make_shared<AbemaTVIE>());
    out.push_back(std::make_shared<AbemaTVTitleIE>());
    out.push_back(std::make_shared<ArchiveOrgIE>());
    out.push_back(std::make_shared<YoutubeWebArchiveIE>());
    out.push_back(std::make_shared<CBSIE>());
    out.push_back(std::make_shared<ParamountPressExpressIE>());
    out.push_back(std::make_shared<DouyuTVIE>());
    out.push_back(std::make_shared<DouyuShowIE>());
}
}  // namespace ytdlp
