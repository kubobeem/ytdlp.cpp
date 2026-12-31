// Site extractors, group 29: vimeo.py / kick.py / nebula.py.
// See extractors_group29.hpp for the list and the excluded machinery.
//
// Shared deviations (the injected fetcher carries no HTTP status, no
// cookie jar and no cache, and there is no initialize/login hook):
//  - Branches keyed on an HTTP status in Python (Vimeo 403/429 TLS
//    block, 400 password-required, 404 error_code 5460, album paging
//    400 = end of pages, event 400/403 error_code, password 401/418,
//    Kick expected_status=404 bodies, Nebula 401/403 reauthorize
//    retries) collapse into the fetcher's generic failure. Error
//    bodies that Python reads from a *successful* response (Kick
//    playback/clip errors) are still handled.
//  - Login flows (_perform_login, netrc, cookies) are not ported.
//    Vimeo is therefore never "logged in": the original/source format
//    (_extract_original_format) is always skipped, and
//    VimeoWatchLater always raises login-required, as Python does
//    when unauthenticated. The android client's hardcoded OAuth
//    secret is NOT transcribed; requesting client=android is an
//    error. For the default web client, Python raises
//    login-required in _call_videos_api when unauthenticated; the
//    port instead sends the viewer JWT (the same token the album /
//    event APIs use unauthenticated) so unlisted/API extraction
//    remains usable. The oracle neutralizes the same gate.
//  - Kick's session_token cookie is absent, so no Authorization
//    header is sent. Nebula's apiToken cookie/login is absent; the
//    unauthenticated authorization request is still made and its
//    token used for API/manifest calls. mark_watched only runs when
//    the mark_watched param is set (as in Python) and is sent as a
//    POST body because the fetcher has no PATCH method.
#include "extractors_group29.hpp"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <ctime>
#include <map>
#include <set>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include "cookies.hpp"  // base64_encode_bytes
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "pp_metadataparser.hpp"  // PyRegex (re.sub)
#include "traversal.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

// Non-fatal search returning the matched string, or nullopt.
// (Copied from group28, as each group is self-contained.)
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
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value num_or_null(const std::optional<double>& d) {
    return d ? Value(*d) : Value();
}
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
bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string lower_ascii(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
std::string trim_ws(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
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
std::string replace_all(std::string s, const std::string& from, const std::string& to) {
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

// Boilerplate for the common one-class-per-file extractors.
#define IE_CLASS(name, key, valid)                                    \
    class name : public InfoExtractor {                              \
    public:                                                          \
        std::string ie_key() const override { return key; }         \
        std::string valid_url() const override { return valid; }    \
        Value real_extract(const std::string& url, ExtractContext& ctx) override {

#define IE_END } };

SearchOpts nonfatal_opts(ExtractContext& ctx) {
    SearchOpts o;
    o.fatal = false;
    o.warn = ctx.warn;
    return o;
}

// ---- downloader params (Python: get_param) ----
std::optional<std::string> param_str(ExtractContext& ctx, const std::string& key) {
    const Value* v = ctx.params.is_object() ? ctx.params.find(key) : nullptr;
    if (v && v->is_string()) return v->as_string();
    return std::nullopt;
}
bool param_bool(ExtractContext& ctx, const std::string& key) {
    const Value* v = ctx.params.is_object() ? ctx.params.find(key) : nullptr;
    return v && v->truthy();
}
std::map<std::string, std::string> param_headers(ExtractContext& ctx) {
    std::map<std::string, std::string> out;
    const Value* v = ctx.params.is_object() ? ctx.params.find("http_headers") : nullptr;
    if (v && v->is_object()) {
        for (const auto& [k, val] : v->as_object()) {
            if (val.is_string()) out[k] = val.as_string();
        }
    }
    return out;
}

// Python: raise_login_required. The hint text is abbreviated (the
// full cookies/netrc hint is not reproduced).
void raise_login_required(ExtractContext& ctx,
                          const std::string& msg = "This video is only available for registered users",
                          bool metadata_available = false) {
    if (metadata_available &&
        (param_bool(ctx, "ignore_no_formats_error") || param_bool(ctx, "wait_for_video"))) {
        if (ctx.warn) ctx.warn(msg);
        return;
    }
    throw ExtractorError(msg, true);
}
// Python: raise_no_formats(msg, expected=True).
void raise_no_formats(ExtractContext& ctx, const std::string& msg) {
    if (param_bool(ctx, "ignore_no_formats_error") || param_bool(ctx, "wait_for_video")) {
        if (ctx.warn) ctx.warn(msg);
        return;
    }
    throw ExtractorError(msg, true);
}

// Python: _get_video_password.
std::string get_video_password(ExtractContext& ctx) {
    auto password = param_str(ctx, "videopassword");
    if (!password) {
        throw ExtractorError(
            "This video is protected by a password, use the --video-password option", true);
    }
    return *password;
}

std::string urlencode_body(
    const std::vector<std::pair<std::string, std::vector<std::string>>>& params) {
    auto bytes = urlencode_postdata(params);
    return std::string(bytes.begin(), bytes.end());
}

// traverse_obj(..., {str}, filter): a non-empty string field.
std::optional<std::string> trav_str_field(const Value& obj, const std::string& key) {
    auto s = jstr(obj, key);
    if (s && !s->empty()) return s;
    return std::nullopt;
}
// traverse_obj(..., {clean_html}, filter).
std::optional<std::string> trav_clean_field(const Value& obj, const std::string& key) {
    auto s = jstr(obj, key);
    if (!s) return std::nullopt;
    auto c = clean_html(*s);
    if (c && !c->empty()) return c;
    return std::nullopt;
}
void set_if(Value& info, const std::string& key, const std::optional<std::string>& v) {
    if (v) info.set(key, Value(*v));
}
void set_if_ll(Value& info, const std::string& key, const std::optional<long long>& v) {
    if (v) info.set(key, Value(static_cast<double>(*v)));
}
// Python dict from traverse_obj: keys whose value is None are dropped.
void set_traverse_str(Value& info, const std::string& key, const Value& obj,
                      const std::string& field) {
    set_if(info, key, trav_str_field(obj, field));
}

// ---- JSON-LD (simplified copy of the group28 port) ----
// Python's _json_ld also extracts url/ext/artist/filesize/tags/etc.;
// only the fields below are ported (same approximation as group28).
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
    if (const Value* dur = e.find("duration")) add("duration", num_or_null(parse_duration(*dur)));
    if (const Value* up = e.find("uploadDate"); up && up->is_string()) {
        add("timestamp", ll_or_null(unified_timestamp(up->as_string())));
    }
    const Value* author = e.find("author");
    if (author && author->is_object()) {
        if (const Value* an = author->find("name")) add("uploader", *an);
    } else if (author && author->is_string()) {
        add("uploader", *author);
    }
    Value thumbs = Value::array({});
    for (const char* key : {"thumbnail", "thumbnailUrl"}) {
        const Value* thumb = e.find(key);
        if (!thumb) continue;
        if (thumb->is_string()) {
            thumbs.as_array().push_back(Value::object({{"url", Value(thumb->as_string())}}));
        } else if (thumb->is_array()) {
            for (const auto& th : thumb->as_array()) {
                if (th.is_string())
                    thumbs.as_array().push_back(Value::object({{"url", Value(th.as_string())}}));
            }
        }
    }
    if (!thumbs.as_array().empty()) add("thumbnails", thumbs);
    return info;
}
Value search_json_ld(const std::string& webpage, const std::string& video_id) {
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
        if (parsed->is_array()) {
            for (const auto& el : parsed->as_array()) items.push_back(el);
        } else {
            items.push_back(*parsed);
        }
        for (const auto& e : items) {
            if (json_ld_is_type(e, "VideoObject")) return json_ld_video_object(e);
        }
    }
    return Value::object({});
}

// ================= vimeo.py =================

// Python: VimeoBaseInfoExtractor._smuggle_referrer / _unsmuggle_headers.
// http_headers param is honoured; a smuggled referer wins.
std::string smuggle_referrer(const std::string& url, const std::string& referrer_url) {
    return smuggle_url(url, Value::object({{"referer", Value(referrer_url)}}));
}
struct Unsmuggled {
    std::string url;
    Value data = Value::object({});
    std::map<std::string, std::string> headers;
};
Unsmuggled unsmuggle_headers(ExtractContext& ctx, const std::string& url) {
    Unsmuggled out;
    auto [clean, data] = unsmuggle_url(url, Value::object({}));
    out.url = clean;
    if (data && data->is_object()) out.data = *data;
    out.headers = param_headers(ctx);
    if (auto referer = jstr(out.data, "referer")) out.headers["Referer"] = *referer;
    return out;
}

// Python: _fetch_viewer_info (class-level cache + JWT expiry check).
Value fetch_viewer_info(ExtractContext& ctx, const std::optional<std::string>& display_id) {
    static std::optional<Value> viewer_cache;
    if (viewer_cache) {
        auto jwt = jstr(*viewer_cache, "jwt");
        bool expired = true;
        if (jwt) {
            try {
                Value payload = jwt_decode_hs256(*jwt);
                const Value* exp = payload.find("exp");
                if (exp && exp->is_number()) {
                    expired = exp->as_number() - static_cast<double>(std::time(nullptr)) < 120;
                }
            } catch (const std::exception&) {
                expired = true;
            }
        }
        if (!expired) return *viewer_cache;
    }
    auto viewer = download_json(ctx.fetch, "https://vimeo.com/_next/viewer", display_id,
                                std::string("Failed to download web token info"), true,
                                std::nullopt, {{"Accept", "application/json"}}, {},
                                nullptr, ctx.warn);
    if (!viewer) throw ExtractorError("Failed to download web token info");
    viewer_cache = *viewer;
    return *viewer;
}

// Python: _verify_video_password. The 418 wrong-password branch needs
// an HTTP status the fetcher does not carry (see file header).
void verify_video_password(ExtractContext& ctx, const std::string& video_id,
                           const std::optional<std::string>& path = std::nullopt) {
    std::string password = get_video_password(ctx);
    Value viewer = fetch_viewer_info(ctx, video_id);
    std::string token = jstr(viewer, "xsrft").value_or("");
    std::string url = join_nonempty({"https://vimeo.com", path, video_id}, "/");
    Value body = Value::object({{"password", Value(password)}, {"token", Value(token)}});
    auto resp = request_webpage(ctx.fetch, url + "/password", video_id, std::nullopt, true,
                                body.dump(),
                                {{"Accept", "*/*"},
                                 {"Content-Type", "application/json"},
                                 {"Referer", url}});
    if (!resp) throw ExtractorError("Unable to submit video password");
}

// Python: _extract_config_url.
std::optional<std::string> extract_config_url(ExtractContext& ctx, const std::string& webpage,
                                              bool fatal = true) {
    auto v = html_rx_opt(ctx, {R"RE(\bdata-config-url="([^"]+)")RE"}, webpage, "config URL");
    if (!v && fatal) throw RegexNotFoundError("Unable to extract config URL");
    return v;
}
// Python: _extract_vimeo_config (default=None in the caller).
std::optional<Value> extract_vimeo_config(ExtractContext& ctx, const std::string& webpage,
                                          const std::string& video_id) {
    auto v = rx_opt(ctx,
                    {R"RE(vimeo\.config\s*=\s*(?:({.+?})|_extend\([^,]+,\s+({.+?})\));)RE"},
                    webpage, "vimeo config");
    if (!v) return std::nullopt;
    return parse_json_ie(*v, video_id, nullptr, true, "", false, ctx.warn);
}

// Python: _parse_config.
Value parse_vimeo_config(ExtractContext& ctx, const Value& config,
                         const std::string& video_id) {
    const Value* video_data = jget(config, "video");
    if (!video_data || !video_data->is_object()) {
        // Python: config['video'] raises KeyError.
        throw ExtractorError("Unable to extract video data from config");
    }
    auto video_title = jstr(*video_data, "title");
    const Value* live_event = jget(*video_data, "live_event");
    Value empty_obj = Value::object({});
    if (!live_event || !live_event->is_object()) live_event = &empty_obj;
    std::optional<std::string> live_status;
    if (auto st = jstr(*live_event, "status")) {
        if (*st == "pending" || *st == "active") live_status = "is_upcoming";
        else if (*st == "started") live_status = "is_live";
        else if (*st == "ended") live_status = "post_live";
    }
    bool is_live = live_status && *live_status == "is_live";
    const Value* request = jget(config, "request");
    if (!request || !request->is_object()) request = &empty_obj;

    Value formats = Value::array({});
    Value subtitles = Value::object({});

    const Value* config_files = jget(*video_data, "files");
    if (!config_files || !config_files->truthy()) config_files = jget(*request, "files");
    if (!config_files || !config_files->is_object()) config_files = &empty_obj;

    if (const Value* progressive = jget(*config_files, "progressive");
        progressive && progressive->is_array()) {
        for (const auto& f : progressive->as_array()) {
            if (!f.is_object()) continue;
            auto video_url = jstr(f, "url");
            if (!video_url || video_url->empty()) continue;
            Value fmt = Value::object({});
            fmt.set("url", Value(*video_url));
            fmt.set("format_id",
                    Value("http-" + jstr_or_num(f, "quality").value_or("None")));
            fmt.set("source_preference", Value(10));
            fmt.set("width", ll_or_null(int_or_none(jval_or_null(jget(f, "width")))));
            fmt.set("height", ll_or_null(int_or_none(jval_or_null(jget(f, "height")))));
            fmt.set("fps", ll_or_null(int_or_none(jval_or_null(jget(f, "fps")))));
            fmt.set("tbr", ll_or_null(int_or_none(jval_or_null(jget(f, "bitrate")))));
            formats.as_array().push_back(fmt);
        }
    }

    const std::vector<std::string> kQualities = {"low", "medium", "high"};
    for (const char* files_type : {"hls", "dash"}) {
        const Value* typed = jget(*config_files, files_type);
        const Value* cdns = typed ? jget(*typed, "cdns") : nullptr;
        if (!cdns || !cdns->is_object()) continue;
        for (const auto& [cdn_name, cdn_data] : cdns->as_object()) {
            if (!cdn_data.is_object()) continue;
            auto manifest_url = jstr(cdn_data, "url");
            if (!manifest_url || manifest_url->empty()) continue;
            std::string format_id = std::string(files_type) + "-" + cdn_name;
            std::vector<std::pair<std::string, std::string>> sep_urls;
            if (contains(*manifest_url, "/sep/video/")) {
                sep_urls.push_back(
                    {format_id, replace_all(*manifest_url, "/sep/video/", "/video/")});
                sep_urls.push_back({format_id + "_sep", *manifest_url});
            } else {
                sep_urls.push_back({format_id, *manifest_url});
            }
            for (const auto& [f_id, m_url] : sep_urls) {
                if (std::string(files_type) == "hls") {
                    M3u8Opts opts;
                    opts.ext = std::string("mp4");
                    opts.live = is_live;
                    opts.m3u8_id = f_id;
                    opts.fatal = false;
                    auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(m_url, video_id, opts);
                    for (auto& f : fmts) {
                        auto fid = jstr(f, "format_id").value_or("");
                        auto q = rx_group_opt(ctx, {R"RE(audio-(low|medium|high))RE"}, fid,
                                              "audio quality");
                        if (q) f.set("quality", Value(qualities_quality(kQualities, *q)));
                        formats.as_array().push_back(f);
                    }
                    subtitles = merge_subtitles({subtitles, subs});
                } else {
                    std::string real_url = m_url;
                    if (contains(real_url, "json=1")) {
                        auto real = download_json(ctx.fetch, real_url, video_id, std::nullopt,
                                                  false, std::nullopt, {}, {}, nullptr, ctx.warn);
                        if (real) {
                            if (auto u = jstr(*real, "url")) real_url = *u;
                        }
                    }
                    ManifestOpts opts;
                    opts.mpd_id = f_id;
                    opts.fatal = false;
                    auto [fmts, subs] = ctx.mpd_formats_and_subtitles(
                        replace_all(real_url, "/master.json", "/master.mpd"), video_id, opts);
                    for (auto& f : fmts) formats.as_array().push_back(f);
                    subtitles = merge_subtitles({subtitles, subs});
                }
            }
        }
    }

    const Value* live_archive = jget(*live_event, "archive");
    if (live_archive && live_archive->is_object()) {
        auto source_url = jstr(*live_archive, "source_url");
        if (source_url && jstr(*live_archive, "status").value_or("") == "done") {
            formats.as_array().push_back(Value::object({
                {"format_id", Value("live-archive-source")},
                {"url", Value(*source_url)},
                {"quality", Value(10)},
            }));
        }
    }

    if (const Value* text_tracks = jget(*request, "text_tracks");
        text_tracks && text_tracks->is_array()) {
        for (const auto& tt : text_tracks->as_array()) {
            if (!tt.is_object()) continue;
            auto lang = jstr(tt, "lang");
            auto tt_url = jstr(tt, "url");
            if (!lang || !tt_url) continue;  // Python: KeyError
            Value entry = Value::object({
                {"ext", Value("vtt")},
                {"url", Value(urljoin("https://player.vimeo.com/", *tt_url).value_or(*tt_url))},
            });
            Value* arr = subtitles.find(*lang);
            if (!arr) {
                subtitles.set(*lang, Value::array({entry}));
            } else if (arr->is_array()) {
                arr->as_array().push_back(entry);
            }
        }
    }

    Value thumbnails = Value::array({});
    if (!is_live) {
        if (const Value* thumbs = jget(*video_data, "thumbs");
            thumbs && thumbs->is_object()) {
            for (const auto& [key, thumb] : thumbs->as_object()) {
                Value t = Value::object({});
                t.set("id", Value(key));
                t.set("width", ll_or_null(int_or_none(Value(key))));
                t.set("url", thumb);
                thumbnails.as_array().push_back(t);
            }
        }
        for (const char* key : {"thumbnail", "thumbnail_url"}) {
            auto thumb = jstr(*video_data, key);
            if (thumb && url_or_none(*thumb)) {
                thumbnails.as_array().push_back(
                    Value::object({{"url", Value(*thumb)}}));
            }
        }
    }

    const Value* owner = jget(*video_data, "owner");
    if (!owner || !owner->is_object()) owner = &empty_obj;
    auto uploader_url = jstr(*owner, "url");

    // chapters: embed.chapters with int(timecode), sorted by start_time.
    Value chapters = Value::array({});
    if (const Value* embed = jget(config, "embed"); embed && embed->is_object()) {
        if (const Value* chs = jget(*embed, "chapters"); chs && chs->is_array()) {
            for (const auto& ch : chs->as_array()) {
                if (!ch.is_object()) continue;
                auto start = int_or_none(jval_or_null(jget(ch, "timecode")));
                if (!start) continue;
                Value c = Value::object({});
                if (auto t = jstr(ch, "title")) c.set("title", Value(*t));
                c.set("start_time", Value(static_cast<double>(*start)));
                chapters.as_array().push_back(c);
            }
        }
    }
    std::sort(chapters.as_array().begin(), chapters.as_array().end(),
              [](const Value& a, const Value& b) {
                  const Value* sa = a.find("start_time");
                  const Value* sb = b.find("start_time");
                  return (sa ? sa->as_number() : 0) < (sb ? sb->as_number() : 0);
              });

    std::optional<long long> release_timestamp;
    if (const Value* ingest = jget(*live_event, "ingest");
        ingest && ingest->is_object()) {
        if (auto sched = jstr(*ingest, "scheduled_start_time")) {
            release_timestamp = parse_iso8601(*sched);
        }
        if (!release_timestamp) {
            release_timestamp = int_or_none(jval_or_null(jget(*ingest, "start_time")));
        }
    }

    Value info = Value::object({});
    auto id_str = str_or_none(jval_or_null(jget(*video_data, "id")));
    info.set("id", Value(id_str && !id_str->empty() ? *id_str : video_id));
    info.set("title", str_or_null(video_title));
    info.set("uploader", jval_or_null(jget(*owner, "name")));
    std::optional<std::string> uploader_id;
    if (uploader_url && !uploader_url->empty()) {
        auto parts = split_char(*uploader_url, '/');
        uploader_id = parts.back();
    }
    info.set("uploader_id", str_or_null(uploader_id));
    info.set("uploader_url", str_or_null(uploader_url));
    info.set("thumbnails", thumbnails);
    info.set("duration", ll_or_null(int_or_none(jval_or_null(jget(*video_data, "duration")))));
    info.set("chapters", chapters.as_array().empty() ? Value() : chapters);
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    info.set("live_status", str_or_null(live_status));
    info.set("release_timestamp", ll_or_null(release_timestamp));
    info.set("_format_sort_fields",
             Value::array({Value("quality"), Value("res"), Value("fps"), Value("hdr:12"),
                           Value("source")}));
    return info;
}

// Python: _get_requested_client. Only the web client is ported (see
// file header); the extractor-arg lookup uses ie_key 'Vimeo'.
std::string get_requested_client(ExtractContext& ctx) {
    auto args = configuration_arg(ctx.params, "client", "Vimeo",
                                  std::vector<std::string>{""});
    std::string client = args.empty() ? "" : args[0];
    if (!client.empty()) {
        if (client != "web" && client != "android") {
            throw ExtractorError("Unsupported API client \"" + client +
                                     "\" requested. Supported clients are: android, web",
                                 true);
        }
        if (client == "android") {
            throw ExtractorError(
                "The android client is not ported (its OAuth secret and cached-token "
                "flow are not transcribed)",
                true);
        }
        return client;
    }
    return "web";
}

// Python: _call_videos_api. Deviation: no login gate, viewer JWT is
// sent as the Authorization token (see file header).
Value call_videos_api(ExtractContext& ctx, const std::string& video_id,
                      const std::optional<std::string>& unlisted_hash = std::nullopt,
                      const std::optional<std::string>& path = std::nullopt,
                      const std::map<std::string, std::string>& extra_query = {},
                      bool fatal = true) {
    get_requested_client(ctx);  // validates the client extractor-arg
    static const char* kWebFields =
        "config_url,created_time,description,license,"
        "metadata.connections.comments.total,metadata.connections.likes.total,"
        "release_time,stats.plays";
    std::map<std::string, std::string> query = {{"fields", kWebFields}};
    for (const auto& [k, v] : extra_query) query[k] = v;
    Value viewer = fetch_viewer_info(ctx, video_id);
    std::string jwt = jstr(viewer, "jwt").value_or("");
    std::string url = join_nonempty(
        {"https://api.vimeo.com/videos",
         join_nonempty({video_id, unlisted_hash}, ":"), path},
        "/");
    auto result = download_json(
        ctx.fetch, url, video_id, std::string("Unable to download web API JSON"), fatal,
        std::nullopt,
        {{"Authorization", "jwt " + jwt},
         {"Accept", "application/vnd.vimeo.*+json; version=3.4.10"},
         {"Accept-Language", "en"}},
        query, nullptr, ctx.warn);
    if (!result) {
        if (fatal) throw ExtractorError("Unable to download web API JSON");
        return Value();
    }
    return *result;
}

// Python: _get_embed_params.
std::map<std::string, std::string> get_embed_params(bool is_embed,
                                                    const std::optional<std::string>& referer) {
    std::string hostname;
    if (referer && is_embed) {
        // urllib.parse.urlparse(referer).hostname
        std::string rest = *referer;
        if (auto p = rest.find("://"); p != std::string::npos) rest = rest.substr(p + 3);
        hostname = lower_ascii(rest.substr(0, rest.find_first_of("/:?#")));
    }
    return {{"is_embed", is_embed ? "true" : "false"}, {"referrer", hostname}};
}

// Python: _get_album_data_and_hashed_pass. The 401 wrong-password
// branch needs an HTTP status (see file header).
std::pair<Value, std::optional<std::string>> get_album_data_and_hashed_pass(
    ExtractContext& ctx, const std::string& album_id, bool is_embed,
    const std::optional<std::string>& referer) {
    Value viewer = fetch_viewer_info(ctx, album_id);
    std::string jwt = jstr(viewer, "jwt").value_or("");
    auto query = get_embed_params(is_embed, referer);
    query["fields"] = "description,name,privacy";
    auto album = download_json(ctx.fetch, "https://api.vimeo.com/albums/" + album_id, album_id,
                               std::nullopt, true, std::nullopt,
                               {{"Authorization", "jwt " + jwt},
                                {"Accept", "application/json"}},
                               query, nullptr, ctx.warn);
    if (!album) throw ExtractorError("Unable to download album data");
    std::optional<std::string> hashed_pass;
    const Value* privacy = jget(*album, "privacy");
    if (privacy && jstr(*privacy, "view").value_or("") == "password") {
        auto password = param_str(ctx, "videopassword");
        if (!password) {
            throw ExtractorError(
                "This album is protected by a password, use the --video-password option",
                true);
        }
        auto auth = download_json(
            ctx.fetch, "https://vimeo.com/showcase/" + album_id + "/auth", album_id,
            std::nullopt, true,
            urlencode_body({{"password", {*password}},
                            {"token", {jstr(viewer, "xsrft").value_or("")}}}),
            {{"X-Requested-With", "XMLHttpRequest"}}, {}, nullptr, ctx.warn);
        if (auth) hashed_pass = jstr(*auth, "hashed_pass");
    }
    return {*album, hashed_pass};
}

// Python: VimeoIE._get_subtitles (only called via extract_subtitles
// when writesubtitles/listsubtitles is set, as in common.py).
Value vimeo_get_subtitles(ExtractContext& ctx, const std::string& video_id,
                          const std::optional<std::string>& unlisted_hash) {
    Value subs = Value::object({});
    Value text_tracks = call_videos_api(
        ctx, video_id, unlisted_hash, std::string("texttracks"),
        {{"include_transcript", "true"},
         {"fields", "active,display_language,id,language,link,name,type,uri"}},
        false);
    const Value* data = text_tracks.is_object() ? jget(text_tracks, "data") : nullptr;
    if (data && data->is_array()) {
        for (const auto& tt : data->as_array()) {
            if (!tt.is_object()) continue;
            auto link = jstr(tt, "link");
            if (!link || !url_or_none(*link)) continue;
            auto lang = jstr(tt, "language");
            std::string key = lang ? *lang : "None";  // Python: None key
            Value entry = Value::object({{"url", Value(*link)},
                                         {"ext", Value("vtt")},
                                         {"name", jval_or_null(jget(tt, "display_language"))}});
            Value* arr = subs.find(key);
            if (!arr) subs.set(key, Value::array({entry}));
            else if (arr->is_array()) arr->as_array().push_back(entry);
        }
    }
    return subs;
}

// Python: VimeoIE._parse_api_response.
Value vimeo_parse_api_response(ExtractContext& ctx, const Value& video,
                               const std::string& video_id,
                               const std::optional<std::string>& unlisted_hash) {
    Value formats = Value::array({});
    Value subtitles = Value::object({});
    std::set<std::string> seen_urls;
    auto duration = int_or_none(jval_or_null(jget(video, "duration")));

    // traverse_obj(video, (('play', (None, 'progressive')), 'files',
    // 'download'), link filter): play's dict values first (hls/dash),
    // then play.progressive, then files, then download.
    std::vector<Value> files;
    auto collect = [&files](const Value* list) {
        if (list && list->is_array()) {
            for (const auto& f : list->as_array()) files.push_back(f);
        }
    };
    if (const Value* play = jget(video, "play"); play && play->is_object()) {
        for (const auto& [k, v] : play->as_object()) {
            if (v.is_object()) files.push_back(v);
        }
        collect(jget(*play, "progressive"));
    }
    collect(jget(video, "files"));
    collect(jget(video, "download"));

    for (const auto& file : files) {
        if (!file.is_object()) continue;
        auto format_url = jstr(file, "link");
        if (!format_url || !url_or_none(*format_url)) continue;
        if (seen_urls.count(*format_url)) continue;
        seen_urls.insert(*format_url);
        auto quality = jstr(file, "quality");
        auto ext = determine_ext(*format_url, std::nullopt);
        if ((quality && *quality == "hls") || (ext && *ext == "m3u8")) {
            M3u8Opts opts;
            opts.ext = std::string("mp4");
            opts.m3u8_id = std::string("hls");
            opts.fatal = false;
            auto [fmts, subs] = ctx.m3u8_formats_and_subtitles(*format_url, video_id, opts);
            for (auto& f : fmts) formats.as_array().push_back(f);
            subtitles = merge_subtitles({subtitles, subs});
        } else if ((quality && *quality == "dash") || (ext && *ext == "mpd")) {
            ManifestOpts opts;
            opts.mpd_id = std::string("dash");
            opts.fatal = false;
            auto [fmts, subs] = ctx.mpd_formats_and_subtitles(*format_url, video_id, opts);
            for (auto& f : fmts) {
                // fmt['format_id'] = join_nonempty(*id.split('-', 2)[:2], tbr)
                std::string fid = jstr(f, "format_id").value_or("");
                std::vector<std::optional<std::string>> parts;
                size_t first = fid.find('-');
                if (first == std::string::npos) {
                    parts.push_back(fid);
                } else {
                    parts.push_back(fid.substr(0, first));
                    size_t second = fid.find('-', first + 1);
                    parts.push_back(second == std::string::npos
                                        ? fid.substr(first + 1)
                                        : fid.substr(first + 1, second - first - 1));
                }
                auto tbr = int_or_none(jval_or_null(jget(f, "tbr")));
                parts.push_back(tbr ? std::optional<std::string>(std::to_string(*tbr))
                                    : std::nullopt);
                f.set("format_id", Value(join_nonempty(parts, "-")));
                formats.as_array().push_back(f);
            }
            subtitles = merge_subtitles({subtitles, subs});
        } else {
            Value fmt = Value::object({});
            auto type = jstr(file, "type");
            if (auto e = mimetype2ext(type, std::string("mp4"))) fmt.set("ext", Value(*e));
            if (auto codec = jstr(file, "codec")) fmt.set("vcodec", Value(lower_ascii(*codec)));
            set_if_ll(fmt, "width", int_or_none(jval_or_null(jget(file, "width"))));
            set_if_ll(fmt, "height", int_or_none(jval_or_null(jget(file, "height"))));
            auto filesize = int_or_none(jval_or_null(jget(file, "size")));
            set_if_ll(fmt, "filesize", filesize);
            set_if_ll(fmt, "fps", int_or_none(jval_or_null(jget(file, "fps"))));
            fmt.set("url", Value(*format_url));
            auto public_name = jstr(file, "public_name");
            if (!public_name) public_name = jstr(file, "rendition");
            fmt.set("format_id",
                    Value(join_nonempty({"http", public_name, quality}, "-")));
            std::optional<double> tbr;
            if (filesize && duration && *duration != 0) {
                tbr = static_cast<double>(*filesize) * 8 / *duration / 1024;
            }
            fmt.set("tbr", num_or_null(tbr));
            formats.as_array().push_back(fmt);
        }
    }

    const Value* metadata = jget(video, "metadata");
    const Value* connections = metadata ? jget(*metadata, "connections") : nullptr;
    const Value* texttracks = connections ? jget(*connections, "texttracks") : nullptr;
    auto total = texttracks ? int_or_none(jval_or_null(jget(*texttracks, "total")))
                            : std::nullopt;
    if (total && *total != 0 &&
        (param_bool(ctx, "writesubtitles") || param_bool(ctx, "listsubtitles"))) {
        subtitles = merge_subtitles(
            {subtitles, vimeo_get_subtitles(ctx, video_id, unlisted_hash)});
    }

    Value info = Value::object({});
    set_traverse_str(info, "title", video, "name");
    if (const Value* user = jget(video, "user"); user && user->is_object()) {
        set_traverse_str(info, "uploader", *user, "name");
        if (auto link = jstr(*user, "link")) {
            std::string base = url_basename(*link);
            if (!base.empty()) info.set("uploader_id", Value(base));
            if (url_or_none(*link)) info.set("uploader_url", Value(*link));
        }
    }
    if (const Value* live = jget(video, "live"); live && live->is_object()) {
        set_if_ll(info, "release_timestamp",
                  int_or_none(jval_or_null(jget(*live, "scheduled_start_time"))));
    }
    if (const Value* pictures = jget(video, "pictures");
        pictures && pictures->is_object()) {
        if (const Value* sizes = jget(*pictures, "sizes");
            sizes && sizes->is_array()) {
            Value thumbs = Value::array({});
            for (const auto& s : sizes->as_array()) {
                if (!s.is_object()) continue;
                auto link = jstr(s, "link");
                if (!link || !url_or_none(*link)) continue;
                Value t = Value::object({{"url", Value(*link)}});
                set_if_ll(t, "width", int_or_none(jval_or_null(jget(s, "width"))));
                set_if_ll(t, "height", int_or_none(jval_or_null(jget(s, "height"))));
                thumbs.as_array().push_back(t);
            }
            if (!thumbs.as_array().empty()) info.set("thumbnails", thumbs);
        }
    }
    info.set("id", Value(video_id));
    info.set("duration", ll_or_null(duration));
    info.set("formats", formats);
    info.set("subtitles", subtitles);
    std::optional<std::string> live_status;
    if (const Value* live = jget(video, "live"); live && live->is_object()) {
        auto st = jstr(*live, "status");
        if (st && *st == "streaming") live_status = "is_live";
        else if (st && *st == "done") live_status = "was_live";
    }
    info.set("live_status", str_or_null(live_status));
    return info;
}

// Python: VimeoIE._extract_from_api. The 400-password / 404-geo
// retries need HTTP status + error body (see file header); the
// original/source format needs login and is skipped.
Value vimeo_extract_from_api(ExtractContext& ctx, const std::string& video_id,
                             const std::optional<std::string>& unlisted_hash = std::nullopt) {
    Value video = call_videos_api(ctx, video_id, unlisted_hash);
    Value info;
    auto config_url = jstr(video, "config_url");
    if (config_url && url_or_none(*config_url)) {
        auto config = ctx.json(*config_url, video_id);
        if (!config) throw ExtractorError("Unable to download config JSON");
        info = parse_vimeo_config(ctx, *config, video_id);
    } else {
        info = vimeo_parse_api_response(ctx, video, video_id, unlisted_hash);
    }
    auto get_timestamp = [&video](const std::string& key) -> std::optional<long long> {
        auto s = jstr(video, key + "_time");
        if (!s) return std::nullopt;
        return parse_iso8601(*s);
    };
    info.set("description", jval_or_null(jget(video, "description")));
    info.set("license", jval_or_null(jget(video, "license")));
    info.set("release_timestamp", ll_or_null(get_timestamp("release")));
    info.set("timestamp", ll_or_null(get_timestamp("created")));
    const Value* stats = jget(video, "stats");
    info.set("view_count",
             ll_or_null(stats ? int_or_none(jval_or_null(jget(*stats, "plays")))
                              : std::nullopt));
    const Value* metadata = jget(video, "metadata");
    const Value* connections = metadata ? jget(*metadata, "connections") : nullptr;
    for (const char* k : {"comment", "like"}) {
        const Value* entry = connections ? jget(*connections, std::string(k) + "s") : nullptr;
        info.set(std::string(k) + "_count",
                 ll_or_null(entry ? int_or_none(jval_or_null(jget(*entry, "total")))
                                  : std::nullopt));
    }
    return info;
}

// Python: VimeoIE._verify_player_video_password. checked is the
// config dict, or False for a wrong password.
Value verify_player_video_password(ExtractContext& ctx, const std::string& url,
                                   const std::string& video_id,
                                   std::map<std::string, std::string> headers) {
    std::string password = get_video_password(ctx);
    std::vector<unsigned char> pw_bytes(password.begin(), password.end());
    std::string data = urlencode_body(
        {{"password", {base64_encode_bytes(pw_bytes)}}});
    headers["Content-Type"] = "application/x-www-form-urlencoded";
    std::string base = url.substr(0, url.find('?'));
    auto checked = download_json(ctx.fetch, base + "/check-password", video_id, std::nullopt,
                                 true, data, headers, {}, nullptr, ctx.warn);
    if (!checked) throw ExtractorError("Unable to verify the password");
    if (checked->is_bool() && !checked->as_bool()) {
        throw ExtractorError("Wrong video password", true);
    }
    return *checked;
}

// Python: VimeoIE._extract_embed_urls (first match, referrer smuggled).
// The three _EMBED_REGEX patterns are split by quote kind because
// PyRegex has no backreferences (same approach as group28); collecting
// double-quoted matches first can reorder mixed-quote pages.
std::optional<std::string> vimeo_extract_embed_url(const std::string& url,
                                                   const std::string& webpage) {
    const std::vector<std::string> patterns = {
        R"RE(<iframe[^>]+?src="(?P<url>(?:https?:)?//player\.vimeo\.com/video/\d+.*?)")RE",
        R"RE(<iframe[^>]+?src='(?P<url>(?:https?:)?//player\.vimeo\.com/video/\d+.*?)')RE",
        R"RE(<embed[^>]+?src="(?P<url>(?:https?:)?//(?:www\.)?vimeo\.com/moogaloop\.swf.*?)")RE",
        R"RE(<embed[^>]+?src='(?P<url>(?:https?:)?//(?:www\.)?vimeo\.com/moogaloop\.swf.*?)')RE",
        R"RE(<video[^>]+src="(?P<url>(?:https?:)?//(?:www\.)?vimeo\.com/[0-9]+)")RE",
        R"RE(<video[^>]+src='(?P<url>(?:https?:)?//(?:www\.)?vimeo\.com/[0-9]+)')RE",
    };
    // Python yields matches pattern by pattern; _extract_url takes the
    // first, so pattern order (not document order) decides.
    for (const auto& pat : patterns) {
        SearchOpts o;
        o.fatal = false;
        auto v = search_regex_group({pat}, webpage, "embed url", "url", o);
        if (v && v->is_string() && !v->as_string().empty()) {
            return smuggle_referrer(v->as_string(), url);
        }
    }
    return std::nullopt;
}

// Python: VimeoIE._real_extract (also inherited by VimeoOndemandIE).
// The 403/429 impersonation/TLS error handling needs HTTP status and
// is not ported; the original/source format needs login (skipped).
Value vimeo_real_extract(ExtractContext& ctx, const std::string& raw_url,
                         const std::map<std::string, std::string>& named) {
    auto un = unsmuggle_headers(ctx, raw_url);
    std::string url = un.url;
    auto headers = un.headers;
    if (!headers.count("Referer")) headers["Referer"] = url;

    std::string video_id = named.count("id") ? named.at("id") : "";
    std::optional<std::string> unlisted_hash;
    if (named.count("unlisted_hash") && !named.at("unlisted_hash").empty()) {
        unlisted_hash = named.at("unlisted_hash");
    }
    if (unlisted_hash) return vimeo_extract_from_api(ctx, video_id, unlisted_hash);

    if (contains(url, "play_redirect_hls") || contains(url, "moogaloop.swf")) {
        url = "https://vimeo.com/" + video_id;
    }

    auto album_id = rx_group_opt(ctx, {R"RE(vimeo\.com/(?:album|showcase)/([0-9]+)/)RE"}, url,
                                 "album id");
    if (album_id) {
        // Detect password-protected showcase video (sets cookies in
        // Python; here only the password check itself runs).
        get_album_data_and_hashed_pass(ctx, *album_id, false, std::nullopt);
    }

    auto resp = request_webpage(ctx.fetch, url, video_id, std::nullopt, true, std::nullopt,
                                headers);
    if (!resp) throw ExtractorError("Unable to download webpage");
    const std::string& webpage = resp->content;
    std::string redirect_url = resp->final_url.empty() ? url : resp->final_url;

    bool is_player = contains(url, "://player.vimeo.com/");
    if (is_player) {
        Value config = search_json(R"RE(\b(?:playerC|c)onfig\s*=)RE", webpage,
                                   "info section", video_id);
        const Value* view = jget(config, "view");
        if (view && view->is_number() && view->as_number() == 4) {
            config = verify_player_video_password(ctx, redirect_url, video_id, headers);
        }
        return parse_vimeo_config(ctx, config, video_id);
    }

    if (auto vimeo_config = extract_vimeo_config(ctx, webpage, video_id)) {
        const Value* seed = jget(*vimeo_config, "seed_status");
        if (seed && jstr(*seed, "state").value_or("") == "failed") {
            throw ExtractorError("vimeo said: " + jstr(*seed, "title").value_or(""), true);
        }
    }

    std::optional<std::string> cc_license;
    std::optional<Value> timestamp;
    std::optional<std::string> video_description;
    Value info_dict = Value::object({});
    std::optional<std::string> config_url;

    auto channel_id = rx_group_opt(ctx, {R"RE(vimeo\.com/channels/([^/?#]+))RE"}, url,
                                   "channel id");
    if (channel_id) {
        config_url = extract_config_url(ctx, webpage, false);
        auto desc_elem = get_element_by_class("description", webpage);
        if (desc_elem) video_description = clean_html(*desc_elem);
        info_dict.set("channel_id", Value(*channel_id));
        info_dict.set("channel_url", Value("https://vimeo.com/channels/" + *channel_id));
    }
    if (!config_url) {
        auto page_config_str = rx_group_opt(
            ctx, {R"RE(vimeo\.(?:clip|vod_title)_page_config\s*=\s*({.+?});)RE"}, webpage,
            "page config");
        auto page_config = parse_json_ie(page_config_str.value_or("{}"), video_id, nullptr,
                                         false, "", false, ctx.warn);
        if (!page_config || !page_config->truthy()) {
            return vimeo_extract_from_api(ctx, video_id);
        }
        const Value* player = jget(*page_config, "player");
        config_url = player ? jstr(*player, "config_url") : std::nullopt;
        if (!config_url) throw ExtractorError("Unable to extract config URL");
        cc_license = jstr(*page_config, "cc_license");
        const Value* clip = jget(*page_config, "clip");
        if (clip && clip->is_object()) {
            if (const Value* up = jget(*clip, "uploaded_on")) timestamp = *up;
            auto desc = jstr(*clip, "description");
            if (!desc || desc->empty()) desc = jstr(*page_config, "description_html_escaped");
            if (desc) video_description = clean_html(*desc);
        } else {
            if (auto desc = jstr(*page_config, "description_html_escaped")) {
                video_description = clean_html(*desc);
            }
        }
    }
    auto config = ctx.json(*config_url, video_id);
    if (!config) throw ExtractorError("Unable to download config JSON");
    const Value* video = jget(*config, "video");
    const Value* vod = video ? jget(*video, "vod") : nullptr;

    auto is_rented = [&]() {
        if (contains(webpage, ">You rented this title.<")) return true;
        const Value* user = jget(*config, "user");
        if (user) {
            const Value* purchased = jget(*user, "purchased");
            if (purchased && purchased->truthy()) return true;
        }
        if (vod && vod->is_object()) {
            if (const Value* options = jget(*vod, "purchase_options");
                options && options->is_array()) {
                for (const auto& option : options->as_array()) {
                    if (!option.is_object()) continue;
                    const Value* purchased = jget(option, "purchased");
                    if (purchased && purchased->truthy()) return true;
                    auto label = jstr(option, "label_string");
                    if (label && (starts_with(*label, "You rented this") ||
                                  (label->size() >= 10 &&
                                   label->substr(label->size() - 10) == " remaining"))) {
                        return true;
                    }
                }
            }
        }
        return false;
    };
    if (vod && vod->is_object() && is_rented()) {
        const Value* is_trailer = jget(*vod, "is_trailer");
        if (is_trailer && is_trailer->truthy()) {
            auto feature_id = jstr_or_num(*vod, "feature_id");
            const Value* force = jget(un.data, "force_feature_id");
            if (feature_id && !(force && force->truthy())) {
                std::string feature_url = smuggle_url(
                    "https://player.vimeo.com/player/" + *feature_id,
                    Value::object({{"force_feature_id", Value(true)}}));
                return url_result(feature_url, std::string("Vimeo"));
            }
        }
    }

    if (!video_description) {
        SearchOpts o = nonfatal_opts(ctx);
        o.dotall = true;
        auto v = html_search_regex(
            {R"RE(<div\s+class="[^"]*description[^"]*"[^>]*>(.*?)</div>)RE"}, webpage,
            "description", o);
        if (v && v->is_string()) video_description = v->as_string();
    }
    if (!video_description) {
        video_description = html_search_meta(
            {"description", "og:description", "twitter:description"}, webpage, std::nullopt,
            nonfatal_opts(ctx));
    }
    if (!video_description && ctx.warn) ctx.warn("Cannot find video description");

    if (!timestamp) {
        auto ts = rx_group_opt(ctx, {R"RE(<time[^>]+datetime="([^"]+)")RE"}, webpage,
                               "timestamp");
        if (ts) timestamp = Value(*ts);
    }

    auto view_count = int_or_none(Value(
        rx_group_opt(ctx, {R"RE(UserPlays:(\d+))RE"}, webpage, "view count").value_or("")));
    auto like_count = int_or_none(Value(
        rx_group_opt(ctx, {R"RE(UserLikes:(\d+))RE"}, webpage, "like count").value_or("")));
    auto comment_count = int_or_none(Value(
        rx_group_opt(ctx, {R"RE(UserComments:(\d+))RE"}, webpage, "comment count").value_or("")));

    Value info_dict_config = parse_vimeo_config(ctx, *config, video_id);
    info_dict.set("_format_sort_fields",
                  jval_or_null(jget(info_dict_config, "_format_sort_fields")));

    Value json_ld = search_json_ld(webpage, video_id);

    if (!cc_license) {
        // Python's pattern uses a backreference; split by quote kind.
        cc_license = rx_group_opt(
            ctx,
            {R"RE(<link[^>]+rel=["']license["'][^>]+href="(?P<license>[^"]+)")RE",
             R"RE(<link[^>]+rel=["']license["'][^>]+href='(?P<license>[^']+)')RE"},
            webpage, "license", "license");
    }

    std::optional<long long> ts_value;
    if (timestamp) {
        if (timestamp->is_number()) ts_value = static_cast<long long>(timestamp->as_number());
        else if (timestamp->is_string()) ts_value = unified_timestamp(timestamp->as_string());
    }
    info_dict.set("formats", jval_or_null(jget(info_dict_config, "formats")));
    info_dict.set("timestamp", ll_or_null(ts_value));
    info_dict.set("description", str_or_null(video_description));
    info_dict.set("webpage_url", Value(url));
    info_dict.set("view_count", ll_or_null(view_count));
    info_dict.set("like_count", ll_or_null(like_count));
    info_dict.set("comment_count", ll_or_null(comment_count));
    info_dict.set("license", str_or_null(cc_license));

    return merge_dicts({info_dict, info_dict_config, json_ld});
}

// Python's _VALID_URL is a verbose (?x) pattern with (?(u)...)/(?(q)...)
// conditionals and negative lookaheads, which PyRegex (std::regex)
// cannot express. This flattened version is a superset: it also
// accepts a /slug suffix after a plain video id and a bare user<id>
// URL without the slug. The lookahead exclusions (channel/album/
// showcase lists, review, ondemand, event) are instead handled by
// registering those extractors before VimeoIE; list URLs without a
// numeric id do not match here anyway.
const char* kVimeoValidUrl =
    R"RE(https?://(?:(?:www|player)\.)?vimeo\.com/(?:(?P<u>user)|(?:album|showcase)/[0-9]+/(?:videos?/)?|(?:[^/?#]+/)*?(?P<q>(?:play_redirect_hls|moogaloop\.swf)\?clip_id=)?(?:videos?/)?)(?P<id>[0-9]+)(?:/(?P<unlisted_hash>[\da-f]{10})|/[^/?#]+/?)?(?:[?&#].*)?$)RE";

class VimeoIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Vimeo"; }
    std::string valid_url() const override { return kVimeoValidUrl; }
    // Python's conditionals: (u) requires a slug that is not
    // videos/likes; otherwise only an unlisted_hash suffix is
    // allowed (a plain /slug or bare user<id> does not match).
    bool suitable(const std::string& url) const override {
        if (!InfoExtractor::suitable(url)) return false;
        std::map<std::string, std::string> named;
        try { named = match_valid_url(url).first; } catch (...) { return false; }
        bool is_user = named.count("u") && !named["u"].empty();
        bool is_query = named.count("q") && !named["q"].empty();
        // Path suffix after the numeric id.
        std::string id = named["id"];
        size_t pos = url.find(id);
        std::string rest = pos == std::string::npos ? "" : url.substr(pos + id.size());
        size_t cut = rest.find_first_of("?#&");
        if (cut != std::string::npos) rest = rest.substr(0, cut);
        if (is_user) {
            // /(?!videos|likes)[^/?#]+/? required
            if (rest.size() < 2 || rest[0] != '/') return false;
            std::string slug = rest.substr(1);
            if (!slug.empty() && slug.back() == '/') slug.pop_back();
            return !slug.empty() && slug.find('/') == std::string::npos &&
                   slug != "videos" && slug != "likes";
        }
        if (is_query) return true;
        if (rest.empty() || rest == "/") return true;
        // Only /<unlisted_hash> (10 hex) may follow.
        std::string suf = rest[0] == '/' ? rest.substr(1) : rest;
        if (!suf.empty() && suf.back() == '/') suf.pop_back();
        if (suf.size() != 10) return false;
        for (char c : suf)
            if (!std::isxdigit(static_cast<unsigned char>(c))) return false;
        return true;
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto [named, groups] = match_valid_url(unsmuggle_headers(ctx, url).url);
        return vimeo_real_extract(ctx, url, named);
    }
};

IE_CLASS(VimeoOndemandIE, "VimeoOndemand",
         R"RE(https?://(?:www\.)?vimeo\.com/ondemand/(?:[^/]+/)?(?P<id>[^/?#&]+))RE")
    // Inherits VimeoIE._real_extract in Python. Note the ondemand id
    // is not necessarily numeric; the page-config path is used.
    auto [named, groups] = match_valid_url(url);
    return vimeo_real_extract(ctx, url, named);
IE_END

// Python: VimeoChannelIE._title_and_entries / _extract_videos, shared
// by VimeoUserIE / VimeoGroupsIE / VimeoLikesIE / VimeoWatchLaterIE.
// The generator is materialized eagerly (no lazy playlist support).
struct VimeoListSpec {
    std::string title_re;
    std::optional<std::string> fixed_title;
    bool videos_page = true;  // {base}/videos/page:N/ vs {base}/page:N/
    bool xhr_header = false;  // WatchLater's X-Requested-With
};
Value vimeo_extract_videos(ExtractContext& ctx, const std::string& list_id,
                           const std::string& base_url, const VimeoListSpec& spec) {
    std::optional<std::string> list_title = spec.fixed_title;
    Value entries = Value::array({});
    for (int pagenum = 1;; ++pagenum) {
        std::string page_url = base_url + (spec.videos_page ? "/videos/page:" : "/page:") +
                               std::to_string(pagenum) + "/";
        std::map<std::string, std::string> headers;
        if (spec.xhr_header) headers["X-Requested-With"] = "XMLHttpRequest";
        auto webpage = ctx.webpage(page_url, list_id, true, std::nullopt, {}, headers);
        if (!webpage) throw ExtractorError("Unable to download page");
        if (pagenum == 1 && !list_title) {
            list_title = html_rx_opt(ctx, {spec.title_re}, *webpage, "list title");
        }
        // clips = re.findall(r'id="clip_(\d+)"[^>]*>\s*<a[^>]+href="'
        //                    r'(/(?:[^/]+/)*\1)(?:[^>]+title="([^"]+)")?')
        // PyRegex has no backreferences, so this is a manual scan.
        struct Clip { std::string id, href, title; bool has_title = false; };
        std::vector<Clip> clips;
        const std::string& html = *webpage;
        size_t pos = 0;
        while (true) {
            size_t at = html.find("id=\"clip_", pos);
            if (at == std::string::npos) break;
            size_t digit_at = at + 9;
            size_t digit_end = digit_at;
            while (digit_end < html.size() &&
                   std::isdigit(static_cast<unsigned char>(html[digit_end]))) {
                ++digit_end;
            }
            pos = digit_end;
            if (digit_end == digit_at || digit_end >= html.size() || html[digit_end] != '"') {
                continue;
            }
            std::string clip_id = html.substr(digit_at, digit_end - digit_at);
            size_t tag_end = html.find('>', digit_end);
            if (tag_end == std::string::npos) break;
            size_t p = tag_end + 1;
            while (p < html.size() && std::isspace(static_cast<unsigned char>(html[p]))) ++p;
            if (html.compare(p, 2, "<a") != 0) continue;
            size_t a_end = html.find('>', p);
            if (a_end == std::string::npos) break;
            std::string a_tag = html.substr(p, a_end - p);
            auto href = rx_group_opt(ctx, {R"RE(href="([^"]+)")RE"}, a_tag, "href");
            if (!href) continue;
            // href must be /(?:[^/]+/)*<clip_id>
            std::string suffix = "/" + clip_id;
            bool href_ok = href->size() >= suffix.size() &&
                           href->substr(href->size() - suffix.size()) == suffix &&
                           (*href)[0] == '/';
            if (href_ok) {
                std::string prefix = href->substr(0, href->size() - clip_id.size());
                href_ok = prefix.find_first_of("?#") == std::string::npos;
            }
            if (!href_ok) continue;
            Clip clip;
            clip.id = clip_id;
            clip.href = *href;
            if (auto title = rx_group_opt(ctx, {R"RE(title="([^"]+)")RE"}, a_tag, "title")) {
                // Python only captures title= after href= in the tag.
                if (a_tag.find("title=\"") > a_tag.find("href=\"")) {
                    clip.title = *title;
                    clip.has_title = true;
                }
            }
            clips.push_back(clip);
            pos = a_end;
        }
        if (!clips.empty()) {
            for (const auto& clip : clips) {
                std::string joined = urljoin(base_url, clip.href).value_or(clip.href);
                // Python passes video_title='' when the anchor has
                // no title attribute (regex group defaults to '').
                entries.as_array().push_back(url_result(
                    joined, std::string("Vimeo"), clip.id,
                    std::optional<std::string>(clip.has_title ? clip.title : "")));
            }
        } else {
            for (const auto& m : findall_regex(R"RE(id=["']clip_(\d+))RE", html)) {
                if (m.size() > 1 && !m[1].empty()) {
                    entries.as_array().push_back(url_result(
                        "https://vimeo.com/" + m[1], std::string("Vimeo"), m[1]));
                }
            }
        }
        // _MORE_PAGES_INDICATOR = r'<a.+?rel="next"' with DOTALL.
        SearchOpts o = nonfatal_opts(ctx);
        o.dotall = true;
        auto more = search_regex_group({R"RE(<a.+?rel="next")RE"}, html, "more pages", 0, o);
        if (!more) break;
    }
    return playlist_result(entries, list_id,
                           (list_title && !list_title->empty()) ? list_title : std::nullopt);
}

const char* kVimeoChannelTitleRe = R"RE(<link rel="alternate"[^>]+?title="(.*?)")RE";

IE_CLASS(VimeoChannelIE, "VimeoChannel",
         R"RE(https://vimeo\.com/channels/(?P<id>[^/?#]+)/?(?:$|[?#]))RE")
    std::string channel_id = match_id(url).value_or("");
    VimeoListSpec spec;
    spec.title_re = kVimeoChannelTitleRe;
    return vimeo_extract_videos(ctx, channel_id, "https://vimeo.com/channels/" + channel_id,
                                spec);
IE_END

class VimeoUserIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "VimeoUser"; }
    std::string valid_url() const override {
        return R"RE(https://vimeo\.com/(?P<id>[^/?#]+?)(?:/videos)?/?(?:$|[?#]))RE";
    }
    // Python: (?!(?:[0-9]+|watchlater)(?:$|[?#/]))
    bool suitable(const std::string& url) const override {
        if (!InfoExtractor::suitable(url)) return false;
        std::string id;
        try { id = match_valid_url(url).first["id"]; } catch (...) { return false; }
        if (id == "watchlater") return false;
        return id.find_first_not_of("0123456789") != std::string::npos;
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    std::string user_id = match_id(url).value_or("");
    // Python excludes only an all-digit id and 'watchlater' via
    // negative lookahead, which PyRegex cannot express. Digit-led
    // usernames (e.g. '9lives') are valid; the excluded ids are
    // rejected here instead (dispatch normally reaches Vimeo /
    // VimeoWatchLater first, as they register before VimeoUser).
    if (user_id == "watchlater" ||
        (!user_id.empty() &&
         std::all_of(user_id.begin(), user_id.end(),
                     [](unsigned char c) { return std::isdigit(c); })))
        throw UnsupportedError(url);
    VimeoListSpec spec;
    spec.title_re = R"RE(<a[^>]+?class="user">([^<>]+?)</a>)RE";
    return vimeo_extract_videos(ctx, user_id, "https://vimeo.com/" + user_id, spec);
IE_END

class VimeoGroupsIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "VimeoGroups"; }
    std::string valid_url() const override {
        return R"RE(https://vimeo\.com/groups/(?P<id>[^/?#]+)(?:/.*)?$)RE";
    }
    // Python: (?:/(?!videos?/\d+)|$) after the group id.
    bool suitable(const std::string& url) const override {
        if (!InfoExtractor::suitable(url)) return false;
        std::string id;
        try { id = match_valid_url(url).first["id"]; } catch (...) { return false; }
        std::string marker = "/groups/" + id;
        size_t pos = url.find(marker);
        if (pos == std::string::npos) return false;
        std::string rest = url.substr(pos + marker.size());
        for (const char* pre : {"/videos/", "/video/"}) {
            std::string p = pre;
            if (rest.rfind(p, 0) == 0 && rest.size() > p.size() &&
                std::isdigit(static_cast<unsigned char>(rest[p.size()])))
                return false;
        }
        return true;
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    std::string group_id = match_id(url).value_or("");
    // Python's suffix is (?:/(?!videos?/\d+)|$): any suffix except
    // /video(s)/<digits>, which belongs to VimeoIE. PyRegex has no
    // lookahead, so suitable() above spells that exclusion out;
    // /groups/<id>/videos/<digits> therefore falls through to
    // VimeoIE instead of matching here.
    VimeoListSpec spec;
    spec.title_re = kVimeoChannelTitleRe;
    return vimeo_extract_videos(ctx, group_id, "https://vimeo.com/groups/" + group_id, spec);
IE_END

IE_CLASS(VimeoWatchLaterIE, "VimeoWatchLater",
         R"RE(https://vimeo\.com/(?:home/)?watchlater|:vimeowatchlater)RE")
    // _LOGIN_REQUIRED = True and there is no login in the port, so
    // this always raises, as Python does when unauthenticated.
    (void)url;
    raise_login_required(ctx);
    return Value();
IE_END

IE_CLASS(VimeoLikesIE, "VimeoLikes",
         R"RE(https://(?:www\.)?vimeo\.com/(?P<id>[^/]+)/likes/?(?:$|[?#]|sort:))RE")
    std::string user_id = match_id(url).value_or("");
    VimeoListSpec spec;
    spec.title_re = kVimeoChannelTitleRe;
    spec.videos_page = false;
    return vimeo_extract_videos(ctx, user_id, "https://vimeo.com/" + user_id + "/likes",
                                spec);
IE_END

IE_CLASS(VimeoAlbumIE, "VimeoAlbum",
         R"RE(https://vimeo\.com/(?:album|showcase)/(?P<id>[^/?#]+)(?:$|[?#]|(?P<is_embed>/embed)))RE")
    // Python: OnDemandPagedList(_fetch_page, 100), materialized here.
    // A 400 from the videos API ends paging in Python; the fetcher
    // has no status, so a failed page is fatal here (deviation).
    auto un = unsmuggle_headers(ctx, url);
    auto [named, groups] = match_valid_url(un.url);
    std::string album_id = named.count("id") ? named["id"] : "";
    bool is_embed = named.count("is_embed") && !named["is_embed"].empty();
    std::optional<std::string> referer;
    if (un.headers.count("Referer")) referer = un.headers["Referer"];

    bool numeric = !album_id.empty() &&
                   std::all_of(album_id.begin(), album_id.end(),
                               [](unsigned char c) { return std::isdigit(c); });
    if (!numeric) {
        auto auth_info = download_json(
            ctx.fetch, "https://vimeo.com/showcase/" + album_id + "/auth", album_id,
            std::nullopt, true, std::nullopt, {{"X-Requested-With", "XMLHttpRequest"}}, {},
            nullptr, ctx.warn);
        const Value* metadata = auth_info ? jget(*auth_info, "metadata") : nullptr;
        auto numeric_id = metadata ? int_or_none(jval_or_null(jget(*metadata, "id")))
                                   : std::nullopt;
        if (!numeric_id) throw ExtractorError("Unable to extract album ID");
        album_id = std::to_string(*numeric_id);
    }

    auto [album, hashed_pass] = get_album_data_and_hashed_pass(ctx, album_id, is_embed, referer);

    Value entries = Value::array({});
    const int kPageSize = 100;
    for (int page = 0;; ++page) {
        int api_page = page + 1;
        auto query = get_embed_params(is_embed, referer);
        query["fields"] = "link,uri";
        query["page"] = std::to_string(api_page);
        query["per_page"] = std::to_string(kPageSize);
        if (hashed_pass) query["_hashed_pass"] = *hashed_pass;
        Value viewer = fetch_viewer_info(ctx, album_id);
        auto videos = download_json(
            ctx.fetch, "https://api.vimeo.com/albums/" + album_id + "/videos", album_id,
            std::nullopt, true, std::nullopt,
            {{"Authorization", "jwt " + jstr(viewer, "jwt").value_or("")},
             {"Accept", "application/json"}},
            query, nullptr, ctx.warn);
        if (!videos) throw ExtractorError("Unable to download album videos");
        const Value* data = jget(*videos, "data");
        size_t count = 0;
        if (data && data->is_array()) {
            count = data->as_array().size();
            for (const auto& video : data->as_array()) {
                if (!video.is_object()) continue;
                auto link = jstr(video, "link");
                if (!link || link->empty()) continue;
                auto uri = jstr(video, "uri");
                std::optional<std::string> video_id;
                if (uri) {
                    video_id = rx_group_opt(ctx, {R"RE(/videos/(\d+))RE"}, *uri, "id");
                }
                if (is_embed) {
                    if (!video_id) {
                        if (ctx.warn) ctx.warn("Skipping due to missing video ID: " + *link);
                        continue;
                    }
                    link = "https://player.vimeo.com/video/" + *video_id;
                    if (referer) link = smuggle_referrer(*link, *referer);
                }
                entries.as_array().push_back(
                    url_result(*link, std::string("Vimeo"), video_id));
            }
        }
        if (count < static_cast<size_t>(kPageSize)) break;
    }
    auto title = jstr(album, "name");
    auto description = jstr(album, "description");
    return playlist_result(entries, album_id,
                           (title && !title->empty()) ? title : std::nullopt, description);
IE_END

IE_CLASS(VimeoReviewIE, "VimeoReview",
         R"RE(https?://vimeo\.com/(?P<user>[^/?#]+)/review/(?P<id>\d+)/(?P<hash>[\da-f]{10}))RE")
    auto [named, groups] = match_valid_url(url);
    std::string user = named["user"];
    std::string video_id = named["id"];
    std::string review_hash = named["hash"];
    std::string data_url =
        "https://vimeo.com/" + user + "/review/data/" + video_id + "/" + review_hash;
    auto data = ctx.json(data_url, video_id);
    if (!data) throw ExtractorError("Unable to download review data");
    const Value* is_locked = jget(*data, "isLocked");
    if (is_locked && is_locked->is_bool() && is_locked->as_bool()) {
        verify_video_password(ctx, video_id);
        data = ctx.json(data_url, video_id);
        if (!data) throw ExtractorError("Unable to download review data");
    }
    const Value* clip_data = jget(*data, "clipData");
    if (!clip_data || !clip_data->is_object()) {
        throw ExtractorError("Unable to extract clip data");
    }
    auto config_url = jstr(*clip_data, "configUrl");
    if (!config_url) throw ExtractorError("Unable to extract config URL");
    auto config = ctx.json(*config_url, video_id);
    if (!config) throw ExtractorError("Unable to download config JSON");
    Value info = parse_vimeo_config(ctx, *config, video_id);
    // _extract_original_format needs login: skipped (see header).
    auto desc = jstr(*clip_data, "description");
    info.set("description", desc ? str_or_null(clean_html(*desc)) : Value());
    return info;
IE_END

IE_CLASS(VHXEmbedIE, "VHXEmbed", R"RE(https?://embed\.vhx\.tv/videos/(?P<id>\d+))RE")
    std::string video_id = match_id(url).value_or("");
    auto un = unsmuggle_headers(ctx, url);
    auto webpage = ctx.webpage(un.url, video_id, true, std::nullopt, {}, un.headers);
    if (!webpage) throw ExtractorError("Unable to download webpage");
    auto ott = rx_group_opt(ctx, {R"RE(window\.OTTData\s*=\s*({.+}))RE"}, *webpage, "ott data");
    if (!ott) throw RegexNotFoundError("Unable to extract ott data");
    auto ott_data = parse_json_ie(
        *ott, video_id, [](const std::string& s) { return js_to_json(s); }, true, "", false,
        ctx.warn);
    auto config_url = ott_data ? jstr(*ott_data, "config_url") : std::nullopt;
    if (!config_url) throw ExtractorError("Unable to extract config URL");
    auto config = ctx.json(*config_url, video_id);
    if (!config) throw ExtractorError("Unable to download config JSON");
    Value info = parse_vimeo_config(ctx, *config, video_id);
    info.set("id", Value(video_id));
    return info;
IE_END

IE_CLASS(VimeoProIE, "VimeoPro",
         R"RE(https?://(?:www\.)?vimeopro\.com/[^/?#]+/(?P<slug>[^/?#]+)(?:(?:/videos?/(?P<id>[0-9]+)))?)RE")
    auto [named, groups] = match_valid_url(url);
    std::string display_id = named.count("slug") ? named["slug"] : "";
    std::optional<std::string> video_id;
    if (named.count("id") && !named["id"].empty()) video_id = named["id"];
    if (video_id) display_id = *video_id;
    auto webpage = ctx.webpage(url, display_id);
    if (!webpage) throw ExtractorError("Unable to download webpage");

    SearchOpts o = nonfatal_opts(ctx);
    o.dotall = true;
    o.icase = true;
    auto password_form = search_regex_group(
        {R"RE(<form[^>]+?method=["']post["'][^>]*>(.+?password.+?)</form>)RE"}, *webpage,
        "password form", 1, o);
    if (password_form && password_form->is_string()) {
        std::vector<std::pair<std::string, std::vector<std::string>>> params;
        params.push_back({"password", {get_video_password(ctx)}});
        Value inputs = hidden_inputs(password_form->as_string());
        if (inputs.is_object()) {
            for (const auto& [k, v] : inputs.as_object()) {
                if (v.is_string()) params.push_back({k, {v.as_string()}});
            }
        }
        // The 418 wrong-password branch needs an HTTP status.
        auto logged_in = download_webpage(ctx.fetch, url, display_id, std::nullopt, true,
                                          urlencode_body(params));
        if (!logged_in) throw ExtractorError("Unable to log in with video password");
        webpage = logged_in;
    }

    std::optional<std::string> description;
    auto vimeo_url = vimeo_extract_embed_url(url, *webpage);
    if (vimeo_url) {
        description = html_search_meta({"description"}, *webpage, std::nullopt,
                                       nonfatal_opts(ctx));
    } else if (video_id) {
        vimeo_url = "https://vimeo.com/" + *video_id;
    } else {
        throw ExtractorError("No Vimeo embed or video ID could be found in VimeoPro page",
                             true);
    }
    Value extra = Value::object({});
    extra.set("description", str_or_null(description));
    return url_result(*vimeo_url, std::string("Vimeo"), video_id, std::nullopt, true, extra);
IE_END

// Python: VimeoEventIE._call_events_api / _extract_video_id_and_unlisted_hash
// / _vimeo_url_result. The 400/403 error_code handling (password,
// referer hint) needs HTTP status + error body and is not ported.
Value call_events_api(ExtractContext& ctx, const std::string& event_id,
                      const std::optional<std::string>& ep,
                      const std::optional<std::string>& unlisted_hash,
                      const std::string& fields,
                      const std::optional<std::string>& referrer,
                      const std::map<std::string, std::string>& extra_query,
                      const std::string& accept) {
    std::map<std::string, std::string> query;
    if (!fields.empty()) query["fields"] = fields;
    if (referrer) query["referrer"] = *referrer;
    for (const auto& [k, v] : extra_query) query[k] = v;
    Value viewer = fetch_viewer_info(ctx, event_id);
    std::map<std::string, std::string> headers = {
        {"Accept", accept},
        {"Authorization", "jwt " + jstr(viewer, "jwt").value_or("")},
    };
    if (referrer) headers["Referer"] = *referrer;
    std::string url = join_nonempty(
        {"https://api.vimeo.com/live_events",
         join_nonempty({event_id, unlisted_hash}, ":"), ep},
        "/");
    auto result = download_json(ctx.fetch, url, event_id, std::nullopt, true, std::nullopt,
                                headers, query, nullptr, ctx.warn);
    if (!result) throw ExtractorError("Failed to download event API JSON");
    return *result;
}
std::pair<std::optional<std::string>, std::optional<std::string>>
extract_video_id_and_unlisted_hash(const Value& video) {
    auto uri = jstr(video, "uri");
    if (!uri || !starts_with(*uri, "/videos/")) return {std::nullopt, std::nullopt};
    std::string rest = uri->substr(8);
    size_t colon = rest.find(':');
    if (colon == std::string::npos) return {rest, std::nullopt};
    std::string hash = rest.substr(colon + 1);
    return {rest.substr(0, colon),
            hash.empty() ? std::nullopt : std::optional<std::string>(hash)};
}
Value vimeo_event_url_result(const std::string& video_id,
                             const std::optional<std::string>& unlisted_hash,
                             const std::string& event_id) {
    Value extra = Value::object({{"display_id", Value(event_id)},
                                 {"live_status", Value("was_live")}});
    return url_result(join_nonempty({"https://vimeo.com", video_id, unlisted_hash}, "/"),
                      std::string("Vimeo"), video_id, std::nullopt, true, extra);
}

// Python's _VALID_URL is verbose (?x); this is the flattened form.
IE_CLASS(VimeoEventIE, "VimeoEvent",
         R"RE(https?://(?:www\.)?vimeo\.com/event/(?P<id>\d+)(?:/(?:(?:embed/)?(?P<unlisted_hash>[\da-f]{10})|videos/(?P<video_id>\d+)))?)RE")
    auto un = unsmuggle_headers(ctx, url);
    std::optional<std::string> referrer;
    if (un.headers.count("Referer")) referrer = un.headers["Referer"];
    auto [named, groups] = match_valid_url(un.url);
    std::string event_id = named.count("id") ? named["id"] : "";
    std::optional<std::string> unlisted_hash, video_id;
    if (named.count("unlisted_hash") && !named["unlisted_hash"].empty()) {
        unlisted_hash = named["unlisted_hash"];
    }
    if (named.count("video_id") && !named["video_id"].empty()) video_id = named["video_id"];

    Value live_event_data = call_events_api(
        ctx, event_id, std::nullopt, unlisted_hash,
        "title,uri,schedule,stream_description,stream_privacy.embed,stream_privacy.view,"
        "clip_to_play.name,clip_to_play.uri,clip_to_play.config_url,clip_to_play.live.status,"
        "clip_to_play.privacy.embed,clip_to_play.privacy.view,clip_to_play.password,"
        "streamable_clip.name,streamable_clip.uri,streamable_clip.config_url,"
        "streamable_clip.live.status",
        referrer, {{"clip_to_play_id", video_id.value_or("0")}},
        "application/vnd.vimeo.*+json;version=3.4.9");

    const Value* stream_privacy = jget(live_event_data, "stream_privacy");
    std::string view_policy =
        stream_privacy ? jstr(*stream_privacy, "view").value_or("") : "";
    if (view_policy == "nobody") {
        throw ExtractorError("This event has not been made available to anyone", true);
    }

    const Value* clip_data_ptr = jget(live_event_data, "clip_to_play");
    Value clip_data = (clip_data_ptr && clip_data_ptr->is_object()) ? *clip_data_ptr
                                                                    : Value::object({});
    const Value* clip_live = jget(clip_data, "live");
    auto clip_status = clip_live ? jstr(*clip_live, "status") : std::nullopt;
    const Value* schedule = jget(live_event_data, "schedule");
    auto start_time = schedule ? jstr(*schedule, "start_time") : std::nullopt;
    auto release_timestamp = start_time ? parse_iso8601(*start_time) : std::nullopt;

    std::optional<std::string> live_status;
    std::optional<std::string> config_url;
    if (clip_status && *clip_status == "unavailable" && release_timestamp &&
        *release_timestamp > static_cast<long long>(std::time(nullptr))) {
        raise_no_formats(ctx, "This live event is scheduled for " + start_time.value_or(""));
        live_status = "is_upcoming";
    } else if (view_policy == "embed_only") {
        std::string embed_url = join_nonempty(
            {"https://vimeo.com/event", event_id, std::string("embed"), unlisted_hash}, "/");
        auto webpage = ctx.webpage(embed_url, event_id, true, std::nullopt, {}, un.headers);
        if (!webpage) throw ExtractorError("Unable to download embed iframe webpage");
        live_status = "was_live";
        config_url = extract_config_url(ctx, *webpage, true);
    } else {
        if (video_id) {
            auto [clip_id, clip_hash] = extract_video_id_and_unlisted_hash(clip_data);
            if (clip_id && *video_id == *clip_id && clip_status && *clip_status == "done" &&
                (clip_hash || view_policy != "unlisted")) {
                return vimeo_event_url_result(*clip_id, clip_hash, event_id);
            }
        }
        std::optional<Value> video;
        for (int page = 1;; ++page) {
            Value videos_data = call_events_api(
                ctx, event_id, std::string("videos"), unlisted_hash,
                "items,uri,name,config_url,duration,live.status", referrer,
                {{"page", std::to_string(page)}}, "application/vnd.vimeo.*;version=3.4.1");
            const Value* data = jget(videos_data, "data");
            if (data && data->is_array()) {
                for (const auto& candidate : data->as_array()) {
                    if (!candidate.is_object()) continue;
                    bool match;
                    if (video_id) {
                        auto [cid, chash] = extract_video_id_and_unlisted_hash(candidate);
                        match = cid && *cid == *video_id;
                    } else {
                        const Value* live = jget(candidate, "live");
                        auto st = live ? jstr(*live, "status") : std::nullopt;
                        match = !st || *st != "unavailable";
                    }
                    if (match) {
                        video = candidate;
                        break;
                    }
                }
            }
            const Value* paging = jget(videos_data, "paging");
            auto next = paging ? jstr(*paging, "next") : std::nullopt;
            if (video || !next || next->empty()) break;
        }
        if (!video) throw ExtractorError("This event video is unavailable", true);
        const Value* live = jget(*video, "live");
        auto st = live ? jstr(*live, "status") : std::nullopt;
        if (st && *st == "streaming") live_status = "is_live";
        else if (!st || *st == "done") live_status = "was_live";
        if (live_status && *live_status == "was_live") {
            auto [vid, hash] = extract_video_id_and_unlisted_hash(*video);
            return vimeo_event_url_result(vid.value_or(""), hash, event_id);
        }
        config_url = jstr(*video, "config_url");
        if (!config_url) throw ExtractorError("Unable to extract config URL");
    }

    Value info;
    if (config_url) {
        auto config = ctx.json(*config_url, event_id);
        if (!config) throw ExtractorError("Unable to download config JSON");
        info = filter_dict(parse_vimeo_config(ctx, *config, event_id));
    } else {
        info = Value::object({{"id", Value(event_id)}});
    }
    if (jstr(info, "live_status").value_or("") == "post_live" && ctx.warn) {
        ctx.warn("This live event recently ended and some formats may not yet be available");
    }

    Value out = Value::object({});
    set_traverse_str(out, "title", live_event_data, "title");
    set_traverse_str(out, "description", live_event_data, "stream_description");
    out.set("display_id", Value(event_id));
    out.set("live_status", str_or_null(live_status));
    out.set("release_timestamp", ll_or_null(release_timestamp));
    if (info.is_object()) {
        for (const auto& [k, v] : info.as_object()) out.set(k, v);
    }
    return out;
IE_END

// ================= kick.py =================

// Python: KickBaseIE._call_api. The session_token cookie is absent in
// the port, so no Authorization header is sent (see file header).
Value kick_call_api(ExtractContext& ctx, const std::string& path,
                    const std::string& display_id,
                    const std::map<std::string, std::string>& headers = {},
                    const std::optional<std::string>& data = std::nullopt,
                    const std::map<std::string, std::string>& query = {}) {
    std::string version = path.substr(0, path.find('/'));
    std::string domain = version == "v1" ? "web.kick.com" : "kick.com";
    auto result = download_json(ctx.fetch, "https://" + domain + "/api/" + path, display_id,
                                std::nullopt, true, data, headers, query, nullptr, ctx.warn);
    if (!result) throw ExtractorError("Unable to download API JSON");
    return *result;
}

// Python: KickBaseIE._get_creator_info.
std::pair<std::string, std::optional<std::string>> kick_get_creator_info(
    ExtractContext& ctx, const std::string& channel_slug) {
    Value channel_data =
        kick_call_api(ctx, "v2/channels/" + channel_slug, channel_slug);
    auto creator = int_or_none(jval_or_null(jget(channel_data, "id")));
    if (!creator) throw ExtractorError("Unable to extract creator ID");
    std::optional<std::string> username;
    if (const Value* user = jget(channel_data, "user"); user && user->is_object()) {
        username = trav_str_field(*user, "username");
    }
    return {std::to_string(*creator), username};
}

void set_age_limit(Value& info, const Value& data) {
    const Value* mature = jget(data, "is_mature");
    if (mature && mature->is_bool() && mature->as_bool()) {
        info.set("age_limit", Value(18));
    }
}
void set_categories_name(Value& info, const Value& data) {
    const Value* category = jget(data, "category");
    if (category && category->is_object()) {
        if (auto name = trav_clean_field(*category, "name")) {
            info.set("categories", Value::array({Value(*name)}));
        }
    }
}
void set_tags(Value& info, const Value& data) {
    const Value* tags = jget(data, "tags");
    if (!tags || !tags->is_array()) return;
    Value out = Value::array({});
    for (const auto& tag : tags->as_array()) {
        if (!tag.is_string()) continue;
        auto cleaned = clean_html(tag.as_string());
        if (cleaned && !cleaned->empty()) out.as_array().push_back(Value(*cleaned));
    }
    if (!out.as_array().empty()) info.set("tags", out);
}

// Python: KickBaseIE._extract_vod_metadata.
Value kick_vod_metadata(const Value& video_data) {
    Value info = Value::object({});
    std::optional<std::string> availability;
    if (video_data.is_object()) {
        auto status = jstr(video_data, "status");
        if (status && *status == "sub_only") availability = "subscriber_only";
        else if (status && *status == "private") availability = "private";
        else if (status && *status == "public") availability = "public";
    }
    info.set("availability", str_or_null(availability));
    if (!video_data.is_object()) return info;
    set_if(info, "title", trav_clean_field(video_data, "title"));
    set_age_limit(info, video_data);
    set_categories_name(info, video_data);
    set_if_ll(info, "duration", int_or_none(jval_or_null(jget(video_data, "duration"))));
    if (const Value* is_live = jget(video_data, "is_live");
        is_live && is_live->is_bool()) {
        info.set("is_live", Value(is_live->as_bool()));
    }
    set_tags(info, video_data);
    if (const Value* thumbnail = jget(video_data, "thumbnail");
        thumbnail && thumbnail->is_object()) {
        if (auto src_set = jstr(*thumbnail, "srcSet")) {
            Value thumbs = Value::array({});
            for (const auto& part : split_char(*src_set, ',')) {
                std::string item = trim_ws(part);
                if (item.empty()) continue;
                // rsplit(maxsplit=1): (url, descriptor)
                size_t space = item.find_last_of(" \t");
                std::string thumb_url = space == std::string::npos ? item : item.substr(0, space);
                std::string descriptor =
                    space == std::string::npos ? "" : trim_ws(item.substr(space + 1));
                Value t = Value::object({});
                if (url_or_none(thumb_url)) t.set("url", Value(thumb_url));
                auto resolution = parse_resolution(descriptor, true);
                if (resolution.count("width")) {
                    t.set("width", Value(static_cast<double>(resolution["width"])));
                }
                std::string base = url_basename(thumb_url);
                auto height = int_or_none(Value(base.substr(0, base.find('.'))));
                if (height) t.set("height", Value(static_cast<double>(*height)));
                thumbs.as_array().push_back(t);
            }
            if (!thumbs.as_array().empty()) info.set("thumbnails", thumbs);
        }
    }
    if (auto start = jstr(video_data, "start_time")) {
        set_if_ll(info, "timestamp", parse_iso8601(*start));
    }
    set_if_ll(info, "view_count", int_or_none(jval_or_null(jget(video_data, "viewer_count"))));
    if (const Value* channel = jget(video_data, "channel");
        channel && channel->is_object()) {
        set_if(info, "channel", trav_str_field(*channel, "username"));
        set_if(info, "uploader", trav_str_field(*channel, "username"));
        set_if(info, "uploader_id", trav_str_field(*channel, "slug"));
    }
    return info;
}

// Python: KickBaseIE._extract_clip_metadata.
Value kick_clip_metadata(const Value& clip_data) {
    Value info = Value::object({});
    if (!clip_data.is_object()) return info;
    set_if(info, "title", trav_clean_field(clip_data, "title"));
    set_age_limit(info, clip_data);
    set_categories_name(info, clip_data);
    set_if_ll(info, "duration", int_or_none(jval_or_null(jget(clip_data, "duration"))));
    for (const char* key : {"likes_count", "likes"}) {
        if (auto v = int_or_none(jval_or_null(jget(clip_data, key)))) {
            info.set("like_count", Value(static_cast<double>(*v)));
            break;
        }
    }
    if (auto thumb = jstr(clip_data, "thumbnail_url"); thumb && url_or_none(*thumb)) {
        info.set("thumbnail", Value(*thumb));
    }
    if (auto created = jstr(clip_data, "created_at")) {
        set_if_ll(info, "timestamp", parse_iso8601(*created));
    }
    for (const char* key : {"views_count", "view_count", "views"}) {
        if (auto v = int_or_none(jval_or_null(jget(clip_data, key)))) {
            info.set("view_count", Value(static_cast<double>(*v)));
            break;
        }
    }
    if (const Value* channel = jget(clip_data, "channel");
        channel && channel->is_object()) {
        set_if(info, "channel", trav_str_field(*channel, "username"));
        if (auto cid = int_or_none(jval_or_null(jget(*channel, "id")))) {
            info.set("channel_id", Value(std::to_string(*cid)));
        }
        set_if(info, "uploader", trav_str_field(*channel, "username"));
        set_if(info, "uploader_id", trav_str_field(*channel, "slug"));
    }
    return info;
}

Value kick_m3u8_formats(ExtractContext& ctx, const std::string& m3u8_url,
                        const std::string& video_id) {
    M3u8Opts opts;
    opts.ext = std::string("mp4");
    Value formats = Value::array({});
    for (auto& f : ctx.m3u8_formats(m3u8_url, video_id, opts)) {
        formats.as_array().push_back(f);
    }
    return formats;
}

// Python _VALID_URL excludes reserved first segments
// (video|categories|search|auth followed by [/?#] or end) via
// lookahead; PyRegex has none, so it lives in suitable().
// Python also overrides suitable() to defer to the VOD/clip/
// videos/clips extractors; registration order covers dispatch,
// but suitable() alone still claims those URLs (known limit).
class KickIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Kick"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?kick\.com/(?P<id>[\w-]+))RE";
    }
    bool suitable(const std::string& url) const override {
        size_t host = url.find("://");
        size_t path = host == std::string::npos
                          ? std::string::npos
                          : url.find('/', host + 3);
        if (path != std::string::npos) {
            size_t begin = path + 1;
            size_t end = url.find_first_of("/?#", begin);
            std::string seg = url.substr(
                begin, end == std::string::npos ? end : end - begin);
            if (seg == "video" || seg == "categories" ||
                seg == "search" || seg == "auth")
                return false;
        }
        return InfoExtractor::suitable(url);
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
    std::string channel_slug = lower_ascii(match_id(url).value_or(""));
    Value channel_data = kick_call_api(ctx, "v2/channels/" + channel_slug, channel_slug);
    const Value* livestream = jget(channel_data, "livestream");
    if (!livestream || !livestream->is_object()) {
        throw UserNotLive(channel_slug + " is not live");
    }
    auto m3u8_url = jstr(channel_data, "playback_url");
    if (!m3u8_url || !url_or_none(*m3u8_url)) {
        throw ExtractorError("Unable to extract m3u8 URL");
    }
    Value info = Value::object({});
    info.set("formats", kick_m3u8_formats(ctx, *m3u8_url, channel_slug));
    info.set("is_live", Value(true));
    info.set("uploader_id", Value(channel_slug));
    set_if_ll(info, "channel_follower_count",
              int_or_none(jval_or_null(jget(channel_data, "followers_count"))));
    if (auto cid = int_or_none(jval_or_null(jget(channel_data, "id")))) {
        info.set("channel_id", Value(std::to_string(*cid)));
    }
    if (const Value* verified = jget(channel_data, "verified");
        verified && verified->is_bool()) {
        info.set("channel_is_verified", Value(verified->as_bool()));
    }
    if (auto id = str_or_none(jval_or_null(jget(*livestream, "id")))) {
        info.set("id", Value(*id));
    }
    set_if(info, "title", trav_clean_field(*livestream, "session_title"));
    set_age_limit(info, *livestream);
    if (const Value* categories = jget(*livestream, "categories");
        categories && categories->is_array()) {
        Value out = Value::array({});
        for (const auto& category : categories->as_array()) {
            if (!category.is_object()) continue;
            if (auto name = trav_clean_field(category, "name")) {
                out.as_array().push_back(Value(*name));
            }
        }
        if (!out.as_array().empty()) info.set("categories", out);
    }
    set_if_ll(info, "concurrent_view_count",
              int_or_none(jval_or_null(jget(*livestream, "viewer_count"))));
    if (auto start = jstr(*livestream, "start_time")) {
        set_if_ll(info, "release_timestamp", unified_timestamp(*start));
    }
    set_tags(info, *livestream);
    if (const Value* thumbnail = jget(*livestream, "thumbnail");
        thumbnail && thumbnail->is_object()) {
        auto thumb_url = jstr(*thumbnail, "url");
        if (thumb_url && url_or_none(*thumb_url)) info.set("thumbnail", Value(*thumb_url));
    }
    if (auto created = jstr(*livestream, "created_at")) {
        set_if_ll(info, "timestamp", unified_timestamp(*created));
    }
    if (const Value* user = jget(channel_data, "user"); user && user->is_object()) {
        set_if(info, "channel", trav_str_field(*user, "username"));
        set_if(info, "description", trav_clean_field(*user, "bio"));
        set_if(info, "uploader", trav_str_field(*user, "username"));
    }
    return info;
IE_END

IE_CLASS(KickVODIE, "KickVOD",
         R"RE(https?://(?:www\.)?kick\.com/[\w-]+/videos/(?P<id>[\da-f]{8}-(?:[\da-f]{4}-){3}[\da-f]{12}))RE")
    auto [clean_url, smuggled] = unsmuggle_url(url, Value::object({}));
    std::string video_id = match_id(clean_url).value_or("");
    // expected_status=404 in Python (error body); the fetcher has no
    // status, so a 404 is a generic failure here (deviation).
    Value playback = kick_call_api(
        ctx, "v1/stream/" + video_id + "/playback", video_id,
        {{"Content-Type", "application/json"}},
        std::string(R"({"video_player":{"player":{}},"video_session":{},"user_session":{"non_personalised_ads":true}})"));
    if (const Value* data = jget(playback, "data"); data && data->is_object()) {
        std::string err = join_nonempty({jstr(*data, "type"), jstr(*data, "details")}, ": ");
        throw ExtractorError(err.empty() ? "API returned an error response" : err, true);
    }
    const Value* session = jget(playback, "video_session");
    auto creator_id = session ? jstr(*session, "creator_id") : std::nullopt;
    if (!creator_id) throw ExtractorError("Unable to extract creator ID");

    Value metadata = Value::object({});
    std::optional<std::string> availability;
    const Value* smuggled_availability =
        (smuggled && smuggled->is_object()) ? smuggled->find("availability") : nullptr;
    if (smuggled_availability) {
        if (smuggled_availability->is_string()) availability = smuggled_availability->as_string();
    } else {
        Value videos = kick_call_api(ctx, "v1/channels/" + *creator_id + "/videos", *creator_id);
        Value video_data;
        if (const Value* data = jget(videos, "data"); data && data->is_array()) {
            for (const auto& candidate : data->as_array()) {
                if (candidate.is_object() &&
                    jstr_or_num(candidate, "id").value_or("") == video_id) {
                    video_data = candidate;
                    break;
                }
            }
        }
        metadata = kick_vod_metadata(video_data);
        availability = jstr(metadata, "availability");
    }

    const Value* playback_url = jget(playback, "playback_url");
    auto m3u8_url = playback_url ? jstr(*playback_url, "vod") : std::nullopt;
    if (m3u8_url && !url_or_none(*m3u8_url)) m3u8_url = std::nullopt;
    if (!m3u8_url) {
        if (availability && *availability == "subscriber_only") {
            // _is_subscribed (Python caches per instance; fetched once here).
            Value me = kick_call_api(ctx, "v1/channels/" + *creator_id + "/me", *creator_id);
            const Value* data = jget(me, "data");
            const Value* subscription = data ? jget(*data, "subscription") : nullptr;
            bool subscribed = subscription && subscription->is_object();
            if (!subscribed) {
                raise_login_required(ctx, "This video requires a channel subscription", true);
            }
        }
        // Python passes None to _extract_m3u8_formats, which fails.
        throw ExtractorError("Unable to extract m3u8 URL");
    }

    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("channel_id", Value(*creator_id));
    info.set("formats", kick_m3u8_formats(ctx, *m3u8_url, video_id));
    for (const auto& [k, v] : metadata.as_object()) info.set(k, v);
    return info;
IE_END

IE_CLASS(KickClipIE, "KickClip",
         R"RE(https?://(?:www\.)?kick\.com/[\w-]+(?:/clips/|/?\?(?:[^#]+&)?clip=)(?P<id>clip_[\w-]+))RE")
    std::string clip_id = match_id(url).value_or("");
    // expected_status=404 in Python; see KickVOD note.
    Value clip = kick_call_api(ctx, "v2/clips/" + clip_id, clip_id);
    if (auto message = trav_clean_field(clip, "message")) {
        throw ExtractorError(*message, true);
    }
    const Value* clip_data = jget(clip, "clip");
    if (!clip_data || !clip_data->is_object()) {
        throw ExtractorError("Unable to extract clip data");
    }
    std::optional<std::string> clip_url;
    for (const char* key : {"playback_url", "clip_url", "video_url"}) {
        auto candidate = jstr(*clip_data, key);
        if (candidate && url_or_none(*candidate)) {
            clip_url = candidate;
            break;
        }
    }
    if (!clip_url) throw ExtractorError("Unable to extract clip source URL");
    Value formats;
    if (determine_ext(*clip_url, std::nullopt).value_or("") == "m3u8") {
        formats = kick_m3u8_formats(ctx, *clip_url, clip_id);
    } else {
        formats = Value::array({Value::object({{"url", Value(*clip_url)}})});
    }
    Value info = Value::object({});
    info.set("id", Value(clip_id));
    info.set("formats", formats);
    Value metadata = kick_clip_metadata(*clip_data);
    for (const auto& [k, v] : metadata.as_object()) info.set(k, v);
    return info;
IE_END

std::optional<std::string> last_query_value(const std::string& url, const std::string& key) {
    auto qs = parse_qs(url);
    const auto* values = qs.get(key);
    if (!values || values->empty() || values->back().empty()) return std::nullopt;
    return values->back();
}

IE_CLASS(KickVideosIE, "KickVideos",
         R"RE(https?://(?:www\.)?kick\.com/(?P<id>[\w-]+)/videos/?(?:[?#]|$))RE")
    std::string channel_slug = lower_ascii(match_id(url).value_or(""));
    auto [creator_id, username] = kick_get_creator_info(ctx, channel_slug);
    auto sort_param = last_query_value(url, "sort");
    std::string sort_label = (sort_param && *sort_param == "views") ? "Views" : "Date";

    Value videos = kick_call_api(ctx, "v1/channels/" + creator_id + "/videos", channel_slug);
    std::vector<Value> video_list;
    if (const Value* data = jget(videos, "data"); data && data->is_array()) {
        for (const auto& v : data->as_array()) video_list.push_back(v);
    }
    if (sort_param && *sort_param == "views") {
        std::stable_sort(video_list.begin(), video_list.end(),
                         [](const Value& a, const Value& b) {
                             auto va = int_or_none(jval_or_null(jget(a, "viewer_count")));
                             auto vb = int_or_none(jval_or_null(jget(b, "viewer_count")));
                             return va.value_or(0) > vb.value_or(0);
                         });
    }
    Value entries = Value::array({});
    for (const auto& video_data : video_list) {
        if (!video_data.is_object()) continue;
        auto video_id = str_or_none(jval_or_null(jget(video_data, "id")));
        if (!video_id) continue;
        Value metadata = kick_vod_metadata(video_data);
        Value smuggled = Value::object(
            {{"availability", jval_or_null(jget(metadata, "availability"))}});
        std::string entry_url = smuggle_url(
            "https://kick.com/" + channel_slug + "/videos/" + *video_id, smuggled);
        entries.as_array().push_back(url_result(entry_url, std::string("KickVOD"), *video_id,
                                                std::nullopt, true, metadata));
    }
    return playlist_result(entries, channel_slug,
                           (username ? *username : channel_slug) +
                               " - Videos sorted by " + sort_label);
IE_END

IE_CLASS(KickClipsIE, "KickClips",
         R"RE(https?://(?:www\.)?kick\.com/(?P<id>[\w-]+)/clips/?(?:[?#]|$))RE")
    std::string channel_slug = lower_ascii(match_id(url).value_or(""));
    auto [creator_id, username] = kick_get_creator_info(ctx, channel_slug);
    auto sort_param = last_query_value(url, "sort").value_or("");
    if (sort_param != "view" && sort_param != "date") sort_param = "view";
    auto range_param = last_query_value(url, "range").value_or("");
    if (range_param != "day" && range_param != "week" && range_param != "month" &&
        range_param != "all") {
        range_param = "week";
    }
    std::string sort_label = sort_param == "view" ? "Views" : "Date";
    std::string range_label = range_param == "day"    ? "Last Day"
                              : range_param == "month" ? "Last Month"
                              : range_param == "all"   ? "All Time"
                                                       : "Last Week";

    std::map<std::string, std::string> query = {
        {"sort", sort_param == "view" ? "views" : "date"},
        {"time", range_param},
    };
    Value entries = Value::array({});
    while (true) {
        Value clips = kick_call_api(ctx, "v1/channels/" + creator_id + "/clips", channel_slug,
                                    {}, std::nullopt, query);
        const Value* data = jget(clips, "data");
        const Value* clip_list = data ? jget(*data, "clips") : nullptr;
        if (clip_list && clip_list->is_array()) {
            for (const auto& clip_data : clip_list->as_array()) {
                if (!clip_data.is_object()) continue;
                auto clip_id = str_or_none(jval_or_null(jget(clip_data, "id")));
                if (!clip_id) continue;
                entries.as_array().push_back(url_result(
                    "https://kick.com/" + channel_slug + "/clips/" + *clip_id,
                    std::string("KickClip"), *clip_id, std::nullopt, false,
                    kick_clip_metadata(clip_data)));
            }
        }
        auto cursor = data ? trav_str_field(*data, "cursor") : std::nullopt;
        if (!cursor) break;
        query["cursor"] = *cursor;
    }
    return playlist_result(entries, channel_slug,
                           (username ? *username : channel_slug) + " - Clips sorted by " +
                               sort_label + " (" + range_label + ")");
IE_END

// ================= nebula.py =================

// Python: NebulaBaseIE._real_initialize without login/cookie token:
// POST the authorization endpoint and keep the returned token. The
// 401/403 reauthorize retry in _call_api needs an HTTP status and is
// not ported.
std::string nebula_authorize(ExtractContext& ctx) {
    auto result = download_json(
        ctx.fetch, "https://users.api.nebula.app/api/v1/authorization/", std::nullopt,
        std::nullopt, true, std::string(""), {}, {}, nullptr, ctx.warn);
    auto token = result ? jstr(*result, "token") : std::nullopt;
    if (!token) throw ExtractorError("Unable to authorize to Nebula");
    return *token;
}
Value nebula_call_api(ExtractContext& ctx, const std::string& token, const std::string& url,
                      const std::optional<std::string>& display_id) {
    auto result = download_json(ctx.fetch, url, display_id, std::nullopt, true, std::nullopt,
                                {{"Authorization", "Bearer " + token}}, {}, nullptr, ctx.warn);
    if (!result) throw ExtractorError("Unable to download API JSON");
    return *result;
}
// Python: mark_watched gate (common.py) + NebulaBaseIE._mark_watched.
// Sent as a POST body; the fetcher has no PATCH method.
void nebula_mark_watched(ExtractContext& ctx, const std::string& token,
                         const std::string& content_id, const std::string& slug) {
    if (!param_bool(ctx, "mark_watched")) return;
    std::string kind = content_id.substr(0, content_id.find(':'));
    download_json(ctx.fetch,
                  "https://content.api.nebula.app/" + kind + "s/" + content_id + "/progress/",
                  slug, std::string("Unable to mark watched"), false,
                  std::string(R"({"completed":true})"),
                  {{"Authorization", "Bearer " + token},
                   {"content-type", "application/json"}},
                  {}, nullptr, ctx.warn);
}
// Python: NebulaBaseIE._extract_formats. The 401 login-required and
// 403 reauthorize branches need HTTP status (see file header).
Value nebula_extract_formats(ExtractContext& ctx, const std::string& token,
                             const std::string& content_id, const std::string& slug) {
    std::string kind = content_id.substr(0, content_id.find(':'));
    M3u8Opts opts;
    opts.ext = std::string("mp4");
    auto [fmts, subs] = extract_m3u8_formats_and_subtitles(
        ctx.fetch,
        "https://content.api.nebula.app/" + kind + "s/" + content_id + "/manifest.m3u8", slug,
        opts, std::nullopt, std::nullopt, {},
        {{"token", token}, {"app_version", "23.10.0"}, {"platform", "ios"}}, ctx.warn);
    nebula_mark_watched(ctx, token, content_id, slug);
    Value formats = Value::array({});
    for (auto& f : fmts) formats.as_array().push_back(f);
    return Value::object({{"formats", formats}, {"subtitles", subs}});
}
// Python: NebulaBaseIE._extract_video_metadata.
Value nebula_video_metadata(const Value& episode) {
    Value info = Value::object({});
    std::string raw_id = jstr_or_num(episode, "id").value_or("");
    size_t colon = raw_id.find(':');
    info.set("id", Value(colon == std::string::npos ? "" : raw_id.substr(colon + 1)));
    auto copy_field = [&info, &episode](const std::string& key, const std::string& field) {
        const Value* v = jget(episode, field);
        if (v && !v->is_null()) info.set(key, *v);
    };
    copy_field("display_id", "slug");
    copy_field("title", "title");
    copy_field("description", "description");
    if (auto published = jstr(episode, "published_at")) {
        set_if_ll(info, "timestamp", parse_iso8601(*published));
    }
    set_if_ll(info, "duration", int_or_none(jval_or_null(jget(episode, "duration"))));
    copy_field("channel_id", "channel_slug");
    copy_field("uploader_id", "channel_slug");
    copy_field("channel", "channel_title");
    copy_field("uploader", "channel_title");
    copy_field("series", "channel_title");
    copy_field("creator", "channel_title");
    if (const Value* images = jget(episode, "images"); images && images->is_object()) {
        if (const Value* thumb = jget(*images, "thumbnail");
            thumb && thumb->is_object()) {
            auto src = jstr(*thumb, "src");
            if (src && url_or_none(*src)) info.set("thumbnail", Value(*src));
        }
    }
    set_if_ll(info, "episode_number", int_or_none(jval_or_null(jget(episode, "order"))));
    if (auto zype = jstr_or_num(episode, "zype_id"); zype && !zype->empty()) {
        info.set("_old_archive_ids",
                 Value::array({Value("nebula " + *zype),
                               Value("nebulasubscriptions " + *zype)}));
    }
    std::optional<std::string> channel_url;
    auto slug = jstr(episode, "channel_slug");
    if (!slug) slug = jstr(episode, "class_slug");
    if (slug) channel_url = urljoin("https://nebula.tv/", *slug);
    info.set("channel_url", str_or_null(channel_url));
    info.set("uploader_url", str_or_null(channel_url));
    return info;
}
Value nebula_merge_formats(Value info, const Value& formats) {
    for (const auto& [k, v] : formats.as_object()) info.set(k, v);
    return info;
}

IE_CLASS(NebulaIE, "Nebula",
         R"RE(https?://(?:www\.|beta\.)?(?:watchnebula\.com|nebula\.app|nebula\.tv)/videos/(?P<id>[\w-]+))RE")
    std::string slug = match_id(url).value_or("");
    auto [clean_url, smuggled] = unsmuggle_url(url, Value::object({}));
    std::string token = nebula_authorize(ctx);
    auto smuggled_id = (smuggled && smuggled->is_object()) ? jstr(*smuggled, "id")
                                                           : std::nullopt;
    if (smuggled_id && !smuggled_id->empty()) {
        Value info = Value::object({{"id", Value(*smuggled_id)},
                                    {"display_id", Value(slug)},
                                    {"title", Value("")}});
        return nebula_merge_formats(info, nebula_extract_formats(ctx, token, *smuggled_id, slug));
    }
    Value metadata = nebula_call_api(
        ctx, token, "https://content.api.nebula.app/content/videos/" + slug, slug);
    std::string content_id = jstr(metadata, "id").value_or("");
    return nebula_merge_formats(nebula_video_metadata(metadata),
                                nebula_extract_formats(ctx, token, content_id, slug));
IE_END

IE_CLASS(NebulaClassIE, "NebulaClass",
         R"RE(https?://(?:www\.|beta\.)?(?:watchnebula\.com|nebula\.app|nebula\.tv)/(?P<id>[\w-]+)/(?P<ep>[\w-]+)/?(?:$|[?#]))RE")
    auto [named, groups] = match_valid_url(url);
    std::string slug = named.count("id") ? named["id"] : "";
    std::string episode = named.count("ep") ? named["ep"] : "";
    auto [clean_url, smuggled] = unsmuggle_url(url, Value::object({}));
    std::string token = nebula_authorize(ctx);
    auto smuggled_id = (smuggled && smuggled->is_object()) ? jstr(*smuggled, "id")
                                                           : std::nullopt;
    if (smuggled_id && !smuggled_id->empty()) {
        Value info = Value::object({{"id", Value(*smuggled_id)},
                                    {"display_id", Value(slug)},
                                    {"title", Value("")}});
        return nebula_merge_formats(info, nebula_extract_formats(ctx, token, *smuggled_id, slug));
    }
    Value metadata = nebula_call_api(
        ctx, token,
        "https://content.api.nebula.app/content/" + slug + "/" + episode + "/?include=lessons",
        slug);
    auto content_type = jstr(metadata, "type");
    if (content_type && *content_type == "lesson") {
        std::string content_id = jstr(metadata, "id").value_or("");
        return nebula_merge_formats(nebula_video_metadata(metadata),
                                    nebula_extract_formats(ctx, token, content_id, slug));
    }
    if (content_type && *content_type == "podcast_episode") {
        auto episode_url = jstr(metadata, "episode_url");
        const Value* premium = jget(metadata, "premium");
        if ((!episode_url || episode_url->empty()) && premium && premium->truthy()) {
            raise_login_required(ctx);
        }
        nebula_mark_watched(ctx, token, jstr(metadata, "id").value_or(""), slug);
        // Art19IE.suitable(episode_url)
        SearchOpts o = nonfatal_opts(ctx);
        auto art19 = search_regex_group(
            {R"RE(^https?://(?:www\.)?art19\.com/shows/[^/#?]+/episodes/[\da-f]{8}-?[\da-f]{4}-?[\da-f]{4}-?[\da-f]{4}-?[\da-f]{12})RE",
             R"RE(^https?://rss\.art19\.com/episodes/[\da-f]{8}-?[\da-f]{4}-?[\da-f]{4}-?[\da-f]{4}-?[\da-f]{12}\.mp3)RE"},
            episode_url.value_or(""), "art19 url", 0, o);
        if (episode_url && art19) {
            return url_result(*episode_url, std::string("Art19"));
        }
        Value info = Value::object({});
        set_traverse_str(info, "id", metadata, "id");
        if (episode_url && url_or_none(*episode_url)) info.set("url", Value(*episode_url));
        set_traverse_str(info, "title", metadata, "title");
        set_traverse_str(info, "description", metadata, "description");
        if (auto published = jstr(metadata, "published_at")) {
            set_if_ll(info, "timestamp", parse_iso8601(*published));
        }
        set_if_ll(info, "duration", int_or_none(jval_or_null(jget(metadata, "duration"))));
        set_traverse_str(info, "channel_id", metadata, "channel_id");
        // 'chnanel' is a typo in upstream nebula.py, kept as-is.
        set_traverse_str(info, "chnanel", metadata, "channel_title");
        if (const Value* assets = jget(metadata, "assets");
            assets && assets->is_object()) {
            auto regular = jstr(*assets, "regular");
            if (regular && url_or_none(*regular)) info.set("thumbnail", Value(*regular));
        }
        return info;
    }
    throw ExtractorError("Unexpected content type '" + content_type.value_or("None") + "'");
IE_END

IE_CLASS(NebulaSubscriptionsIE, "NebulaSubscriptions",
         R"RE(https?://(?:www\.|beta\.)?(?:watchnebula\.com|nebula\.app|nebula\.tv)/(?P<id>myshows|library/latest-videos)/?(?:$|[?#]))RE")
    (void)url;
    std::string token = nebula_authorize(ctx);
    std::string next_url = update_url_query(
        "https://content.api.nebula.app/video_episodes/",
        {{"following", {"true"}}, {"include", {"engagement"}}, {"ordering", {"-published_at"}}});
    Value entries = Value::array({});
    while (true) {
        Value channel = nebula_call_api(ctx, token, next_url, std::string("myshows"));
        if (const Value* results = jget(channel, "results");
            results && results->is_array()) {
            for (const auto& episode : results->as_array()) {
                if (!episode.is_object()) continue;
                Value metadata = nebula_video_metadata(episode);
                std::string display_id = jstr(metadata, "display_id").value_or("");
                std::string entry_url = smuggle_url(
                    "https://nebula.tv/videos/" + display_id,
                    Value::object({{"id", jval_or_null(jget(episode, "id"))}}));
                entries.as_array().push_back(url_result(entry_url, std::string("Nebula"),
                                                        std::nullopt, std::nullopt, true,
                                                        metadata));
            }
        }
        auto next = jstr(channel, "next");
        if (!next || next->empty()) break;
        next_url = *next;
    }
    return playlist_result(entries, std::string("myshows"));
IE_END

IE_CLASS(NebulaChannelIE, "NebulaChannel",
         R"RE(https?://(?:www\.|beta\.)?(?:watchnebula\.com|nebula\.app|nebula\.tv)/(?P<id>[\w-]+)/?(?:$|[?#]))RE")
    std::string collection_slug = match_id(url).value_or("");
    std::string token = nebula_authorize(ctx);
    Value channel = nebula_call_api(
        ctx, token,
        "https://content.api.nebula.app/content/" + collection_slug + "/?include=lessons",
        collection_slug);
    Value entries = Value::array({});
    auto channel_type = jstr(channel, "type");
    std::string collection_id = jstr_or_num(channel, "id").value_or("");
    if (channel_type && *channel_type == "class") {
        if (const Value* lessons = jget(channel, "lessons");
            lessons && lessons->is_array()) {
            for (const auto& lesson : lessons->as_array()) {
                if (!lesson.is_object()) continue;
                Value metadata = nebula_video_metadata(lesson);
                auto share_url = jstr(lesson, "share_url");
                std::string entry_url;
                if (share_url && !share_url->empty()) {
                    entry_url = *share_url;
                } else {
                    // Python reads metadata['class_slug'] / ['slug'],
                    // which _extract_video_metadata does not set; it
                    // raises KeyError without a share_url. The port
                    // falls back to the lesson's own fields instead.
                    entry_url = "https://nebula.tv/" +
                                jstr(lesson, "class_slug").value_or(collection_slug) + "/" +
                                jstr(lesson, "slug").value_or("");
                }
                entry_url = smuggle_url(
                    entry_url, Value::object({{"id", jval_or_null(jget(lesson, "id"))}}));
                entries.as_array().push_back(url_result(entry_url, std::string("NebulaClass"),
                                                        std::nullopt, std::nullopt, true,
                                                        metadata));
            }
        }
    } else if (channel_type && *channel_type == "podcast_channel") {
        std::string next_url = "https://content.api.nebula.app/podcast_channels/" +
                               collection_id +
                               "/podcast_episodes/?ordering=-published_at&premium=true";
        while (true) {
            Value episodes = nebula_call_api(ctx, token, next_url, collection_slug);
            if (const Value* results = jget(episodes, "results");
                results && results->is_array()) {
                for (const auto& episode : results->as_array()) {
                    if (!episode.is_object()) continue;
                    auto share_url = jstr(episode, "share_url");
                    if (!share_url || !url_or_none(*share_url)) continue;
                    entries.as_array().push_back(
                        url_result(*share_url, std::string("NebulaClass")));
                }
            }
            auto next = jstr(episodes, "next");
            if (!next || next->empty()) break;
            next_url = *next;
        }
    } else {
        std::string next_url = "https://content.api.nebula.app/video_channels/" +
                               collection_id + "/video_episodes/?ordering=-published_at";
        while (true) {
            Value episodes = nebula_call_api(ctx, token, next_url, collection_slug);
            if (const Value* results = jget(episodes, "results");
                results && results->is_array()) {
                for (const auto& episode : results->as_array()) {
                    if (!episode.is_object()) continue;
                    Value metadata = nebula_video_metadata(episode);
                    auto share_url = jstr(episode, "share_url");
                    std::string entry_url =
                        (share_url && !share_url->empty())
                            ? *share_url
                            : "https://nebula.tv/videos/" +
                                  jstr(metadata, "display_id").value_or("");
                    entry_url = smuggle_url(
                        entry_url,
                        Value::object({{"id", jval_or_null(jget(episode, "id"))}}));
                    entries.as_array().push_back(url_result(
                        entry_url, std::string("Nebula"), std::nullopt, std::nullopt, true,
                        metadata));
                }
            }
            auto next = jstr(episodes, "next");
            if (!next || next->empty()) break;
            next_url = *next;
        }
    }
    auto title = jstr(channel, "title");
    auto description = jstr(channel, "description");
    return playlist_result(entries, collection_slug,
                           (title && !title->empty()) ? title : std::nullopt, description);
IE_END

IE_CLASS(NebulaSeasonIE, "NebulaSeason",
         R"RE(https?://(?:www\.|beta\.)?(?:watchnebula\.com|nebula\.app|nebula\.tv)/(?P<series>[\w-]+)/season/(?P<season_number>[\w-]+))RE")
    auto [named, groups] = match_valid_url(url);
    std::string series = named.count("series") ? named["series"] : "";
    std::string season_id = named.count("season_number") ? named["season_number"] : "";
    std::string playlist_id = series + "_" + season_id;
    std::string token = nebula_authorize(ctx);
    Value data = nebula_call_api(
        ctx, token,
        "https://content.api.nebula.app/content/" + series + "/season/" + season_id,
        playlist_id);

    auto build_url_result = [](const Value& item) {
        auto share_url = jstr(item, "share_url");
        std::optional<std::string> entry_url;
        if (share_url && url_or_none(*share_url)) entry_url = share_url;
        if (!entry_url) {
            auto app_path = jstr(item, "app_path");
            if (app_path) entry_url = urljoin("https://nebula.tv/", *app_path);
        }
        if (!entry_url) {
            entry_url = "https://nebula.tv/videos/" + jstr(item, "slug").value_or("");
        }
        std::string smuggled = smuggle_url(
            *entry_url, Value::object({{"id", jval_or_null(jget(item, "id"))}}));
        return url_result(smuggled, std::string("Nebula"), std::nullopt, std::nullopt, true,
                          nebula_video_metadata(item));
    };

    Value entries = Value::array({});
    if (const Value* episodes = jget(data, "episodes"); episodes && episodes->is_array()) {
        for (const auto& episode : episodes->as_array()) {
            if (!episode.is_object()) continue;
            const Value* video = jget(episode, "video");
            if (!video || !video->is_object()) continue;
            if (!jget(*video, "id") || !jget(*video, "id")->truthy()) continue;
            entries.as_array().push_back(build_url_result(*video));
        }
    }
    if (const Value* extras = jget(data, "extras"); extras && extras->is_array()) {
        for (const auto& extra : extras->as_array()) {
            if (!extra.is_object()) continue;
            const Value* items = jget(extra, "items");
            if (!items || !items->is_array()) continue;
            for (const auto& item : items->as_array()) {
                if (!item.is_object()) continue;
                if (!jget(item, "id") || !jget(item, "id")->truthy()) continue;
                entries.as_array().push_back(build_url_result(item));
            }
        }
    }
    if (const Value* trailers = jget(data, "trailers"); trailers && trailers->is_array()) {
        for (const auto& trailer : trailers->as_array()) {
            if (!trailer.is_object()) continue;
            if (!jget(trailer, "id") || !jget(trailer, "id")->truthy()) continue;
            entries.as_array().push_back(build_url_result(trailer));
        }
    }

    Value extra = Value::object({});
    set_traverse_str(extra, "title", data, "title");
    set_traverse_str(extra, "description", data, "description");
    return playlist_result(entries, playlist_id, std::nullopt, std::nullopt, false, extra);
IE_END

}  // namespace

void register_group29_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Specific Vimeo/Kick/Nebula patterns before the generic ones
    // that would also match (KickIE.suitable in Python; VimeoUser /
    // NebulaClass overlaps). Within that constraint, file order.
    out.push_back(std::make_shared<VimeoOndemandIE>());
    out.push_back(std::make_shared<VimeoChannelIE>());
    out.push_back(std::make_shared<VimeoAlbumIE>());
    out.push_back(std::make_shared<VimeoGroupsIE>());
    out.push_back(std::make_shared<VimeoReviewIE>());
    out.push_back(std::make_shared<VimeoWatchLaterIE>());
    out.push_back(std::make_shared<VimeoLikesIE>());
    out.push_back(std::make_shared<VimeoEventIE>());
    out.push_back(std::make_shared<VimeoIE>());
    out.push_back(std::make_shared<VimeoUserIE>());
    out.push_back(std::make_shared<VHXEmbedIE>());
    out.push_back(std::make_shared<VimeoProIE>());
    out.push_back(std::make_shared<KickVODIE>());
    out.push_back(std::make_shared<KickClipIE>());
    out.push_back(std::make_shared<KickVideosIE>());
    out.push_back(std::make_shared<KickClipsIE>());
    out.push_back(std::make_shared<KickIE>());
    out.push_back(std::make_shared<NebulaIE>());
    out.push_back(std::make_shared<NebulaSeasonIE>());
    out.push_back(std::make_shared<NebulaSubscriptionsIE>());
    out.push_back(std::make_shared<NebulaClassIE>());
    out.push_back(std::make_shared<NebulaChannelIE>());
}

}  // namespace ytdlp
