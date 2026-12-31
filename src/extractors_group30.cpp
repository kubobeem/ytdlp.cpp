// Site extractors, group 30: Soundcloud / Twitch / OpenRec (mellowfan).
// See extractors_group30.hpp. Deviations from Python are noted inline
// at each site section.
#include "extractors_group30.hpp"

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

#include "cookies.hpp"
#include "extractor_common.hpp"
#include "extractor_manifests.hpp"
#include "extractor_net.hpp"
#include "extractor_search.hpp"
#include "pp_metadataparser.hpp"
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

// ---- soundcloud.py: SoundcloudEmbedIE / SoundcloudIE / SoundcloudSetIE /
// SoundcloudUserIE / SoundcloudUserPermalinkIE / SoundcloudTrackStationIE /
// SoundcloudRelatedIE / SoundcloudPlaylistIE / SoundcloudSearchIE ----
//
// DRAFT for extractors_group30.cpp: paste inside `namespace ytdlp {
// namespace { ... } }`. Assumes the group28-style include block
// (<algorithm> <cctype> <map> <regex> <set> <string> <utility> <vector>,
// extractor_common.hpp, extractor_net.hpp, extractor_search.hpp,
// traversal.hpp, utils_date.hpp, utils_errors.hpp, utils_misc.hpp,
// utils_parse.hpp, utils_url.hpp). All helpers are sc_-prefixed so they
// cannot collide with the other group30 parts. Registration lines are at
// the bottom of this fragment (commented out).
//
// Deviations from Python (also noted inline):
//  - client_id is NOT hardcoded upstream; it is scraped from the homepage
//    JS assets (_update_client_id) and cached on disk. Here it is scraped
//    the same way but cached only per extractor instance (no cache file,
//    no 401/403 refresh: the injected fetcher reports no HTTP status, so
//    _call_api cannot tell 401/403/404/429/502 apart). Consequently the
//    RetryManager loops (429 in SoundcloudIE, 502 in paged playlists) and
//    the status-specific warnings for the original-download format are
//    not ported; a failed transcoding/download lookup is warned about
//    and skipped instead of only skipping on 404.
//  - Login is not ported: _real_initialize/_perform_login need cookie /
//    netrc access and an Authorization header, neither of which
//    ExtractContext carries. sign() is only referenced from commented-out
//    Python code and is omitted. _HEADERS is therefore always empty.
//  - Browser impersonation for paged playlists
//    (_browser_impersonate_target, Datadome workaround) is not available
//    through ExtractContext and is omitted.
//  - HEAD requests (original-download check, "original" thumbnail ext
//    check) go through request_webpage (a plain fetch); the final URL is
//    used like Python's urlh.url, but response headers are unavailable,
//    so the download format has no filesize and its ext comes from
//    determine_ext(final_url) instead of urlhandle_detect_ext(headers).
//  - HLS transcodings are emitted as a single format with protocol
//    'm3u8_native' exactly like Python; _extract_m3u8_formats is NOT
//    called (upstream never expands the playlist at extract time).
//  - Comments: Python returns a __post_extractor callable, which a Value
//    cannot carry. Here comments are fetched eagerly into 'comments'
//    when params['get_comments'] is truthy (and not for flat entries).
//  - Null-valued keys Python would emit (acodec/abr/container/
//    format_note/preference/thumbnails/...) are dropped, per group28
//    convention. 'formats' is always present (null for flat entries,
//    mirroring Python's extract_flat result).
//  - Paged-playlist entries Python would yield as None (no permalink
//    anywhere) are skipped instead of yielded as null entries.
//  - SoundcloudBaseIE / SoundcloudPlaylistBaseIE /
//    SoundcloudPagedPlaylistBaseIE are plain structs (not InfoExtractor
//    subclasses) so SoundcloudSearchIE can inherit both the base helpers
//    and SearchInfoExtractor without a diamond.

const char* const sc_api_v2_base = "https://api-v2.soundcloud.com/";
const char* const sc_base_url = "https://soundcloud.com/";

// ---- small Value helpers (sc_-prefixed copies of the group28 ones) ----

const Value* sc_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> sc_str(const Value& v, const std::string& key) {
    const Value* f = sc_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python {str_or_none} on a possibly numeric field.
std::optional<std::string> sc_str_or_num(const Value& v, const std::string& key) {
    const Value* f = sc_get(v, key);
    if (!f) return std::nullopt;
    return str_or_none(*f);
}
bool sc_truthy(const Value& v, const std::string& key) {
    const Value* f = sc_get(v, key);
    return f && f->truthy();
}
bool sc_starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
bool sc_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
void sc_warn(ExtractContext& ctx, const std::string& msg) {
    if (ctx.warn) ctx.warn(msg);
}
// traverse_obj(..., {url_or_none}) on a string field.
std::optional<std::string> sc_url_field(const Value& v, const std::string& key) {
    auto s = sc_str(v, key);
    if (!s) return std::nullopt;
    return url_or_none(*s);
}
// traverse_obj(..., {unified_timestamp}) on a string field.
std::optional<long long> sc_timestamp_field(const Value& v, const std::string& key) {
    auto s = sc_str(v, key);
    if (!s) return std::nullopt;
    return unified_timestamp(*s);
}
void sc_set_str(Value& out, const std::string& key,
                const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void sc_set_ll(Value& out, const std::string& key,
               const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
// _TAGS_RE.findall(tag_list): '"quoted tag"|bare', empties filtered
// (traverse_obj(..., ..., filter) in Python).
Value sc_parse_tags(const Value& info) {
    Value tags = Value::array({});
    auto tag_list = sc_str(info, "tag_list");
    if (!tag_list) return tags;
    for (const auto& m : findall_regex(R"RE("([^"]+)"|([^ ]+))RE", *tag_list)) {
        std::string tag = (m.size() > 1 && !m[1].empty()) ? m[1]
                        : (m.size() > 2 ? m[2] : std::string());
        if (!tag.empty()) tags.as_array().push_back(Value(tag));
    }
    return tags;
}
// traverse_obj(info, {'genres': ('genre', {str}, filter, all, filter)})
Value sc_parse_genres(const Value& info) {
    Value genres = Value::array({});
    if (auto genre = sc_str(info, "genre"); genre && !genre->empty())
        genres.as_array().push_back(Value(*genre));
    return genres;
}
// Python str.capitalize() for the ASCII resource/relation names.
std::string sc_capitalize(std::string s) {
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = static_cast<unsigned char>(s[i]);
        s[i] = static_cast<char>(i == 0 ? std::toupper(c) : std::tolower(c));
    }
    return s;
}
// SoundcloudSetIE / SoundcloudRelatedIE 'errors' check.
void sc_check_errors(const Value& info, const std::string& prefix) {
    const Value* errors = sc_get(info, "errors");
    if (!errors || !errors->is_array() || errors->as_array().empty()) return;
    std::string msgs;
    for (const auto& err : errors->as_array()) {
        if (!msgs.empty()) msgs += ",";
        if (auto m = sc_str(err, "error_message")) msgs += *m;
    }
    throw ExtractorError(prefix + msgs, true);
}

struct SoundcloudBaseIE {
    // Python _CLIENT_ID, scraped lazily (see header note).
    mutable std::optional<std::string> sc_client_id_cache;

    // Python: _update_client_id + _initialize_pre_login (minus disk cache).
    std::string sc_client_id(ExtractContext& ctx) const {
        if (sc_client_id_cache) return *sc_client_id_cache;
        auto webpage = ctx.webpage(sc_base_url, std::nullopt);
        if (!webpage) throw ExtractorError("Unable to download main page");
        auto scripts = findall_regex(R"RE(<script[^>]+src="([^"]+)")RE", *webpage);
        // Python iterates reversed(findall(...)).
        for (auto it = scripts.rbegin(); it != scripts.rend(); ++it) {
            if (it->size() < 2) continue;
            auto script = ctx.webpage((*it)[1], std::nullopt, false);
            if (!script) continue;
            SearchOpts o;
            o.fatal = false;
            o.warn = ctx.warn;
            auto client_id = ctx.search_group(
                {R"RE(client_id\s*:\s*"(?P<g>[0-9a-zA-Z]{32})")RE"}, *script,
                "client id", "g", o);
            if (client_id) {
                sc_client_id_cache = *client_id;
                return *client_id;
            }
        }
        throw ExtractorError("Unable to extract client id");
    }

    // Python: _call_api (minus the 401/403 client_id refresh; see header).
    // fatal=false mirrors Python's fatal=False: warn and return nullopt
    // (Python returns False).
    std::optional<Value> sc_call_api(
        ExtractContext& ctx, const std::string& url,
        const std::optional<std::string>& video_id,
        std::map<std::string, std::string> query = {}, bool fatal = true) const {
        query["client_id"] = sc_client_id(ctx);
        auto result = ctx.json(url, video_id, fatal, std::nullopt, query);
        if (!result && !fatal)
            sc_warn(ctx, "Unable to download API page: " + url);
        return result;
    }

    static std::string sc_resolv_url(const std::string& url) {
        return std::string(sc_api_v2_base) + "resolve?url=" + url;
    }

    // Python: _is_requested, from --extractor-args
    // soundcloud:formats=... (default: _DEFAULT_FORMATS). Patterns are
    // globs ('*' -> '.*') matched in full against '<protocol>_<preset>'.
    bool sc_is_requested(ExtractContext& ctx, const std::string& short_id) const {
        static const std::vector<std::string> kDefaultFormats = {
            "http_aac", "hls_aac", "http_opus",
            "hls_opus", "http_mp3", "hls_mp3"};
        auto patterns = configuration_arg(
            ctx.params, "formats", "Soundcloud",
            std::vector<std::string>{"default"});
        for (const auto& pattern : patterns) {
            std::vector<std::string> expanded =
                pattern == "default" ? kDefaultFormats
                                     : std::vector<std::string>{pattern};
            for (const auto& pat : expanded) {
                std::string rx;
                for (char c : pat) {
                    if (c == '*') rx += ".*";
                    else if (std::string(".+?^$()[]{}|\\").find(c) !=
                             std::string::npos) {
                        rx += '\\';
                        rx += c;
                    } else rx += c;
                }
                try {
                    if (std::regex_match(short_id, std::regex(rx))) return true;
                } catch (const std::regex_error&) {
                    // Python would raise re.error; treat as non-matching.
                }
            }
        }
        return false;
    }

    // Python: _extract_thumbnails. Returns nullopt where Python returns
    // None. The 'original' HEAD check is a plain fetch (see header).
    std::optional<Value> sc_extract_thumbnails(ExtractContext& ctx,
                                               const Value& info) const {
        auto artwork_url = sc_url_field(info, "artwork_url");
        std::optional<std::string> thumbnail_url = artwork_url;
        if (!thumbnail_url) {
            if (const Value* user = sc_get(info, "user"); user && user->is_object())
                thumbnail_url = sc_url_field(*user, "avatar_url");
        }
        if (!thumbnail_url) return std::nullopt;

        static const std::vector<std::pair<std::string, int>> kArtworkMap = {
            {"mini", 16}, {"tiny", 20}, {"small", 32}, {"badge", 47},
            {"t67x67", 67}, {"large", 100}, {"t300x300", 300},
            {"crop", 400}, {"t500x500", 500}, {"original", 0}};
        // _IMAGE_REPL_RE = r'-[0-9a-z]+\.(?P<ext>jpg|png)'
        std::smatch m;
        std::regex repl_re(R"RE(-[0-9a-z]+\.(jpg|png))RE");
        Value thumbnails = Value::array({});
        if (!std::regex_search(*thumbnail_url, m, repl_re)) {
            thumbnails.as_array().push_back(
                Value::object({{"url", Value(*thumbnail_url)}}));
            return thumbnails;
        }
        std::string prefix = m.prefix().str();
        std::string suffix = m.suffix().str();
        std::string orig_ext = m[1].str();
        auto track_id = sc_str_or_num(info, "id");
        for (const auto& [image_id, size] : kArtworkMap) {
            // Soundcloud serves JPEG regardless of URL's ext *except*
            // for "original" thumb.
            std::string ext = image_id == "original" ? orig_ext : "jpg";
            Value thumb = Value::object({});
            thumb.set("id", Value(image_id));
            thumb.set("url", Value(prefix + "-" + image_id + "." + ext + suffix));
            int thumb_size = size;
            if (image_id == "tiny" && !artwork_url) thumb_size = 18;
            if (image_id == "original") {
                thumb.set("preference", Value(10));
                auto req = request_webpage(ctx.fetch, thumb.get_string("url"),
                                           track_id, std::nullopt, false);
                if (!req) {
                    // If "original" thumb doesn't exist, assume other ext.
                    ext = ext == "png" ? "jpg" : "png";
                    thumb.set("url", Value(prefix + "-" + image_id + "." + ext +
                                           suffix));
                }
            }
            if (thumb_size) {
                thumb.set("width", Value(thumb_size));
                thumb.set("height", Value(thumb_size));
            }
            thumbnails.as_array().push_back(thumb);
        }
        return thumbnails;
    }

    // Python: _get_comments (eager; see header note on __post_extractor).
    Value sc_get_comments(ExtractContext& ctx, const std::string& track_id) const {
        static const std::vector<std::string> kFilters = {
            "newest", "oldest", "track-timestamp"};
        auto sort_args = configuration_arg(ctx.params, "comments_sort_by",
                                           "soundcloud",
                                           std::vector<std::string>{""});
        std::string sort_by = sort_args.empty() ? "" : sort_args[0];
        if (sort_by.empty()) {
            sort_by = kFilters[0];
        } else if (std::find(kFilters.begin(), kFilters.end(), sort_by) ==
                   kFilters.end()) {
            throw ExtractorError("Invalid comments_sort_by filter: " + sort_by,
                                 true);
        }
        std::string next_url = update_url_query(
            std::string(sc_api_v2_base) + "tracks/" + track_id + "/comments",
            {{"sort", {sort_by}},
             {"limit", {"20"}},
             {"offset", {"0"}},
             {"threaded", {"1"}}});
        Value comments = Value::array({});
        std::set<std::string> seen_urls;
        while (!next_url.empty() && seen_urls.insert(next_url).second) {
            auto page = sc_call_api(ctx, next_url, track_id);
            if (!page) break;
            const Value* collection = sc_get(*page, "collection");
            if (collection && collection->is_array()) {
                for (const auto& c : collection->as_array()) {
                    const Value* cid = sc_get(c, "id");
                    if (!cid || !cid->is_number()) continue;
                    Value comment = Value::object({});
                    sc_set_str(comment, "id", str_or_none(*cid));
                    if (const Value* user = sc_get(c, "user");
                        user && user->is_object()) {
                        if (const Value* uid = sc_get(*user, "id");
                            uid && uid->is_number())
                            sc_set_str(comment, "author_id", str_or_none(*uid));
                        sc_set_str(comment, "author", sc_str(*user, "username"));
                        sc_set_str(comment, "author_thumbnail",
                                   sc_url_field(*user, "avatar_url"));
                        sc_set_str(comment, "author_url",
                                   sc_url_field(*user, "permalink_url"));
                        if (const Value* verified = sc_get(*user, "verified");
                            verified && verified->is_bool())
                            comment.set("author_is_verified", *verified);
                    }
                    sc_set_ll(comment, "timestamp",
                              sc_timestamp_field(c, "created_at"));
                    sc_set_str(comment, "text", sc_str(c, "body"));
                    if (const Value* ts = sc_get(c, "timestamp")) {
                        if (auto start = float_or_none(*ts, 1000)) {
                            comment.set("start_time", Value(*start));
                            comment.set("end_time", Value(*start));
                        }
                    }
                    comments.as_array().push_back(comment);
                }
            }
            auto next = sc_str(*page, "next_href");
            next_url = next ? *next : "";
        }
        return comments;
    }

    // Python: _extract_info_dict(info, full_title, secret_token,
    // extract_flat). full_title is only used for download notes in
    // Python, so it is not taken here.
    Value sc_extract_info_dict(ExtractContext& ctx, const Value& info,
                               const std::optional<std::string>& secret_token,
                               bool extract_flat = false) const {
        auto track_id_opt = sc_str_or_num(info, "id");
        if (!track_id_opt) throw ExtractorError("Unable to extract track id");
        std::string track_id = *track_id_opt;

        std::set<std::string> format_urls;
        Value formats = Value::array({});
        bool has_drm = false;
        std::map<std::string, std::string> query = {
            {"client_id", sc_client_id(ctx)}};
        if (secret_token) query["secret_token"] = *secret_token;

        if (!extract_flat && sc_truthy(info, "downloadable") &&
            sc_truthy(info, "has_downloads_left")) {
            // Do not use _call_api(); HTTP error codes have different
            // meanings for this request (statuses unavailable here, see
            // header note: any failure just warns and skips).
            auto download_data = ctx.json(
                std::string(sc_api_v2_base) + "tracks/" + track_id + "/download",
                track_id, false, std::nullopt, query);
            std::optional<std::string> redirect_url;
            if (download_data) redirect_url = sc_url_field(*download_data,
                                                           "redirectUri");
            if (!download_data)
                sc_warn(ctx, "Original download format is not available");
            if (redirect_url) {
                auto urlh = request_webpage(ctx.fetch, *redirect_url, track_id,
                                            std::nullopt, false);
                if (urlh) {
                    std::string format_url =
                        urlh->final_url.empty() ? *redirect_url : urlh->final_url;
                    format_urls.insert(format_url);
                    Value f = Value::object({});
                    f.set("format_id", Value("download"));
                    sc_set_str(f, "ext", determine_ext(format_url, std::nullopt));
                    // filesize: Content-Length unavailable (see header).
                    f.set("url", Value(format_url));
                    f.set("quality", Value(10));
                    f.set("format_note", Value("Original"));
                    f.set("vcodec", Value("none"));
                    formats.as_array().push_back(f);
                }
            }
        }

        // New API: media.transcodings, filtered to url_or_none(url) and
        // a truthy preset (traverse_obj lambda in Python).
        const Value* media = sc_get(info, "media");
        const Value* transcodings =
            media && media->is_object() ? sc_get(*media, "transcodings") : nullptr;
        if (!extract_flat && transcodings && transcodings->is_array()) {
            for (const auto& t : transcodings->as_array()) {
                if (!t.is_object()) continue;
                auto format_url = sc_url_field(t, "url");
                auto preset = sc_str(t, "preset");
                if (!format_url || !preset || preset->empty()) continue;
                std::string preset_base = preset->substr(0, preset->find('_'));

                std::string protocol = "http";
                if (const Value* fmt = sc_get(t, "format");
                    fmt && fmt->is_object()) {
                    // Python: protocol or 'http' (empty falls back).
                    if (auto p = sc_str(*fmt, "protocol"); p && !p->empty())
                        protocol = *p;
                }
                if (sc_starts_with(protocol, "ctr-") ||
                    sc_starts_with(protocol, "cbc-")) {
                    has_drm = true;
                    continue;
                }
                if (protocol == "progressive") protocol = "http";
                if (protocol != "hls" && sc_contains(*format_url, "/hls"))
                    protocol = "hls";
                if (protocol == "encrypted-hls" ||
                    sc_contains(*format_url, "/encrypted-hls"))
                    protocol = "hls-aes";

                std::string short_identifier = protocol + "_" + preset_base;
                if (preset_base == "abr") continue;  // broken format
                if (!sc_is_requested(ctx, short_identifier)) continue;

                // Python skips only on 404 and re-raises the rest; with
                // no status codes any failure skips (see header note).
                auto stream = sc_call_api(ctx, *format_url, track_id, query,
                                          false);
                std::optional<std::string> stream_url;
                if (stream) stream_url = sc_url_field(*stream, "url");
                if (!stream_url || format_urls.count(*stream_url)) continue;
                format_urls.insert(*stream_url);

                std::optional<std::string> mime_type;
                if (const Value* fmt = sc_get(t, "format");
                    fmt && fmt->is_object())
                    mime_type = sc_str(*fmt, "mime_type");
                std::optional<std::string> codec;
                if (mime_type) {
                    SearchOpts o;
                    o.fatal = false;
                    o.warn = ctx.warn;
                    codec = ctx.search_group({R"RE(codecs="(?P<g>[^"]+)")RE"},
                                             *mime_type, "codec", "g", o);
                }
                std::optional<std::string> ext;
                if (codec) {
                    std::string codec4 = codec->substr(0, 4);
                    if (codec4 == "mp4a") ext = "m4a";
                    else if (codec4 == "opus") ext = "opus";
                }
                if (!ext) ext = mimetype2ext(mime_type, std::nullopt);
                if (!ext || *ext == "m3u8") ext = preset_base;

                bool is_premium = sc_str(t, "quality").value_or("") == "hq";
                std::optional<long long> abr;
                {
                    SearchOpts o;
                    o.fatal = false;
                    o.warn = ctx.warn;
                    auto from_preset = ctx.search_group(
                        {R"RE((?P<g>\d+)k$)RE"}, *preset, "abr", "g", o);
                    auto from_url = ctx.search_group(
                        {R"RE(\.(?P<g>\d+)\.(?:opus|mp3)[/?])RE"}, *stream_url,
                        "abr", "g", o);
                    if (from_preset) abr = int_or_none(Value(*from_preset));
                    else if (from_url) abr = int_or_none(Value(*from_url));
                    else if (is_premium && sc_contains(*preset, "aac"))
                        abr = 256;
                }

                bool is_preview = sc_truthy(t, "snipped") ||
                                  sc_contains(*format_url, "/preview/") ||
                                  std::regex_search(
                                      *stream_url,
                                      std::regex(R"RE(/(?:preview|playlist)/0/30/)RE"));

                Value f = Value::object({});
                f.set("format_id",
                      Value(join_nonempty({protocol, *preset,
                                           is_preview
                                               ? std::optional<std::string>("preview")
                                               : std::nullopt},
                                          "_")));
                f.set("url", Value(*stream_url));
                f.set("ext", Value(*ext));
                sc_set_str(f, "acodec", codec);
                f.set("vcodec", Value("none"));
                sc_set_ll(f, "abr", abr);
                // Python emits the HLS playlist URL directly with
                // protocol m3u8_native; it is not expanded here.
                f.set("protocol", Value(protocol == "hls" || protocol == "hls-aes"
                                            ? "m3u8_native"
                                            : "http"));
                if (*ext == "m4a") f.set("container", Value("m4a_dash"));
                f.set("quality", Value(is_premium ? 5
                                       : (abr && *abr >= 160) ? 0 : -1));
                if (is_premium) f.set("format_note", Value("Premium"));
                if (is_preview) f.set("preference", Value(-10));
                formats.as_array().push_back(f);
            }
        }

        if (formats.as_array().empty()) {
            if (has_drm)
                throw ExtractorError("This video is DRM protected", true);
            if (sc_str(info, "policy").value_or("") == "BLOCK")
                throw GeoRestrictedError(
                    "This video is not available in your country");
        }

        // traverse_obj dict spec; keys with None/empty values are dropped.
        Value out = Value::object({});
        const Value* user = sc_get(info, "user");
        bool has_user = user && user->is_object();
        if (has_user) {
            sc_set_str(out, "uploader", sc_str(*user, "username"));
            // ('user', ('id', 'permalink'), {str_or_none}, any)
            auto uploader_id = sc_str_or_num(*user, "id");
            if (!uploader_id) uploader_id = sc_str_or_num(*user, "permalink");
            sc_set_str(out, "uploader_id", uploader_id);
            sc_set_str(out, "uploader_url", sc_url_field(*user, "permalink_url"));
        }
        sc_set_ll(out, "timestamp", sc_timestamp_field(info, "created_at"));
        sc_set_str(out, "title", sc_str(info, "title"));
        sc_set_str(out, "track", sc_str(info, "title"));
        sc_set_str(out, "description", sc_str(info, "description"));
        if (const Value* duration = sc_get(info, "duration")) {
            if (auto d = float_or_none(*duration, 1000))
                out.set("duration", Value(*d));
        }
        sc_set_str(out, "webpage_url", sc_url_field(info, "permalink_url"));
        sc_set_str(out, "license", sc_str(info, "license"));
        if (const Value* v = sc_get(info, "playback_count"))
            sc_set_ll(out, "view_count", int_or_none(*v));
        // (('favoritings_count', 'likes_count'), {int_or_none}, any)
        {
            std::optional<long long> like_count;
            if (const Value* v = sc_get(info, "favoritings_count"))
                like_count = int_or_none(*v);
            if (!like_count) {
                if (const Value* v = sc_get(info, "likes_count"))
                    like_count = int_or_none(*v);
            }
            sc_set_ll(out, "like_count", like_count);
        }
        if (const Value* v = sc_get(info, "comment_count"))
            sc_set_ll(out, "comment_count", int_or_none(*v));
        if (const Value* v = sc_get(info, "reposts_count"))
            sc_set_ll(out, "repost_count", int_or_none(*v));
        sc_set_ll(out, "release_timestamp",
                  sc_timestamp_field(info, "release_date"));
        sc_set_ll(out, "modified_timestamp",
                  sc_timestamp_field(info, "last_modified"));
        Value genres = sc_parse_genres(info);
        if (!genres.as_array().empty()) out.set("genres", genres);
        Value tags = sc_parse_tags(info);
        if (!tags.as_array().empty()) out.set("tags", tags);
        if (const Value* pm = sc_get(info, "publisher_metadata");
            pm && pm->is_object()) {
            if (auto artist = sc_str(*pm, "artist"); artist && !artist->empty())
                out.set("artists", Value::array({Value(*artist)}));
        }
        out.set("id", Value(track_id));
        if (auto thumbnails = sc_extract_thumbnails(ctx, info))
            out.set("thumbnails", *thumbnails);
        if (extract_flat) out.set("formats", Value());
        else out.set("formats", formats);
        // Python: '__post_extractor': self.extract_comments(track_id)
        // (eager here, see header note).
        if (!extract_flat) {
            const Value* get_comments = ctx.params.find("get_comments");
            if (get_comments && get_comments->truthy())
                out.set("comments", sc_get_comments(ctx, track_id));
        }
        return out;
    }
};

// ---- SoundcloudEmbedIE ----
// _EMBED_REGEX (generic-page embed discovery) is not ported; only the
// player URL itself is handled, like the other group ports.
class SoundcloudEmbedIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "SoundcloudEmbed"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:w|player|p)\.soundcloud\.com/player/?.*?\burl=(?P<id>.+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        (void)ctx;
        QueryParams query = parse_qs(url);
        const auto* api_urls = query.get("url");
        if (!api_urls || api_urls->empty())
            throw ExtractorError("Unable to extract embed url");
        std::string api_url = (*api_urls)[0];
        if (const auto* secret_token = query.get("secret_token");
            secret_token && !secret_token->empty()) {
            api_url = update_url_query(
                api_url, {{"secret_token", {(*secret_token)[0]}}});
        }
        return url_result(api_url);
    }
};

// ---- SoundcloudIE ----
// Python's (?x) verbose pattern, flattened. Its negative lookaheads
// (stations/track, reserved user resources, albums|sets|recommended
// token) cannot be expressed: PyRegex rejects lookaround. The pattern
// below drops them and suitable() applies the exclusions instead;
// registration order (Set / Related / TrackStation / User before
// Soundcloud) also keeps dispatch routing.
class SoundcloudIE : public InfoExtractor, public SoundcloudBaseIE {
public:
    std::string ie_key() const override { return "Soundcloud"; }
    std::string valid_url() const override {
        return R"RE(^(?:https?://)?(?:(?:(?:www\.|m\.)?soundcloud\.com/(?P<uploader>[\w\d-]+)/(?P<title>[\w\d-]+)(?:/(?P<token>[^?]+?))?(?:[?].*)?$)|(?:api(?:-v2)?\.soundcloud\.com/tracks/(?:soundcloud%3Atracks%3A)?(?P<track_id>\d+)(?:/?\?secret_token=(?P<secret_token>[^&]+))?)))RE";
    }
    bool suitable(const std::string& url) const override {
        if (!InfoExtractor::suitable(url)) return false;
        std::map<std::string, std::string> named;
        try { named = match_valid_url(url).first; } catch (...) { return false; }
        if (named.count("track_id") && !named["track_id"].empty())
            return true;  // api tracks branch
        // Path after soundcloud.com/ (scheme/host variants all end so).
        size_t host = url.find("soundcloud.com/");
        if (host == std::string::npos) return true;
        std::string path = url.substr(host + 15);
        // (?!stations/track) before the uploader.
        if (path.rfind("stations/track", 0) == 0) return false;
        std::string uploader =
            named.count("uploader") ? named["uploader"] : "";
        if (path.size() <= uploader.size() ||
            path.compare(0, uploader.size(), uploader) != 0)
            return true;
        std::string rest = path.substr(uploader.size() + 1);
        // (?!(?:tracks|albums|sets(?:/.+?)?|reposts|likes|spotlight|
        // comments)/?(?:$|[?#])) before the title. sets/... is
        // excluded at any depth; the others only as the whole rest.
        if (rest == "sets" || rest.rfind("sets/", 0) == 0 ||
            rest.rfind("sets?", 0) == 0 || rest.rfind("sets#", 0) == 0)
            return false;
        for (const char* word : {"tracks", "albums", "reposts", "likes",
                                 "spotlight", "comments"}) {
            std::string w = word;
            if (rest == w || rest == w + "/" ||
                rest.rfind(w + "?", 0) == 0 ||
                rest.rfind(w + "#", 0) == 0 ||
                rest.rfind(w + "/?", 0) == 0 ||
                rest.rfind(w + "/#", 0) == 0)
                return false;
        }
        // Token: (?!(?:albums|sets|recommended)) prefix exclusion.
        if (named.count("token")) {
            const std::string& token = named["token"];
            for (const char* word : {"albums", "sets", "recommended"})
                if (token.rfind(word, 0) == 0) return false;
        }
        return true;
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        auto group = [&groups](const std::string& name)
            -> std::optional<std::string> {
            auto it = groups.find(name);
            if (it == groups.end()) return std::nullopt;
            return it->second;
        };
        std::string info_json_url;
        std::string full_title;
        std::optional<std::string> token;
        std::map<std::string, std::string> query;
        if (auto track_id = group("track_id")) {
            info_json_url = std::string(sc_api_v2_base) + "tracks/" + *track_id;
            full_title = *track_id;
            token = group("secret_token");
            if (token) query["secret_token"] = *token;
        } else {
            std::string resolve_title =
                group("uploader").value_or("") + "/" + group("title").value_or("");
            full_title = resolve_title;
            token = group("token");
            if (token) resolve_title += "/" + *token;
            info_json_url = sc_resolv_url(std::string(sc_base_url) + resolve_title);
        }
        auto info = sc_call_api(ctx, info_json_url, full_title, query);
        if (!info) throw ExtractorError("Unable to download info JSON");
        // Python wraps this in a RetryManager for HTTP 429 (rate limit);
        // statuses are unavailable here, so no retry (see header note).
        return sc_extract_info_dict(ctx, *info, token);
    }
};

// ---- SoundcloudPlaylistBaseIE (shared by Set / Playlist) ----
struct SoundcloudPlaylistBaseIE : SoundcloudBaseIE {
    // Python: _extract_set(playlist, token)
    Value sc_extract_set(ExtractContext& ctx, const Value& playlist,
                         const std::optional<std::string>& token) const {
        auto playlist_id_opt = sc_str_or_num(playlist, "id");
        if (!playlist_id_opt) throw ExtractorError("Unable to extract playlist id");
        std::string playlist_id = *playlist_id_opt;

        std::vector<Value> tracks;
        if (const Value* t = sc_get(playlist, "tracks"); t && t->is_array())
            tracks = t->as_array();
        bool all_permalinks = true;
        for (const auto& track : tracks) {
            if (!sc_truthy(track, "permalink_url")) all_permalinks = false;
        }
        if (!all_permalinks && token) {
            std::string ids;
            for (const auto& track : tracks) {
                if (!ids.empty()) ids += ",";
                ids += sc_str_or_num(track, "id").value_or("");
            }
            auto fetched = sc_call_api(
                ctx, std::string(sc_api_v2_base) + "tracks", playlist_id,
                {{"ids", ids},
                 {"playlistId", playlist_id},
                 {"playlistSecretToken", *token}});
            if (fetched && fetched->is_array()) tracks = fetched->as_array();
        }

        Value album_info = Value::object({});
        sc_set_str(album_info, "album", sc_str(playlist, "title"));
        if (const Value* user = sc_get(playlist, "user");
            user && user->is_object())
            sc_set_str(album_info, "album_artist", sc_str(*user, "username"));
        // ('set_type', {str}, {lambda x: x or 'playlist'})
        {
            auto set_type = sc_str(playlist, "set_type");
            album_info.set("album_type",
                           Value(set_type && !set_type->empty() ? *set_type
                                                                : "playlist"));
        }

        Value entries = Value::array({});
        for (const auto& track : tracks) {
            auto track_id = sc_str_or_num(track, "id");
            auto track_url = sc_str(track, "permalink_url");
            if (!track_url || track_url->empty()) {
                if (!track_id) continue;
                track_url = std::string(sc_api_v2_base) + "tracks/" + *track_id;
                if (token) *track_url += "?secret_token=" + *token;
            }
            entries.as_array().push_back(url_result(
                *track_url, std::string("Soundcloud"), track_id, std::nullopt,
                true, album_info));
        }

        Value extra = album_info;
        if (const Value* user = sc_get(playlist, "user");
            user && user->is_object()) {
            sc_set_str(extra, "uploader", sc_str(*user, "username"));
            sc_set_str(extra, "uploader_id", sc_str_or_num(*user, "id"));
            sc_set_str(extra, "uploader_url", sc_url_field(*user, "permalink_url"));
        }
        sc_set_ll(extra, "timestamp", sc_timestamp_field(playlist, "created_at"));
        // (('release_date', 'published_at'), {unified_timestamp}, any)
        {
            auto release = sc_timestamp_field(playlist, "release_date");
            if (!release) release = sc_timestamp_field(playlist, "published_at");
            sc_set_ll(extra, "release_timestamp", release);
        }
        sc_set_ll(extra, "modified_timestamp",
                  sc_timestamp_field(playlist, "last_modified"));
        if (const Value* duration = sc_get(playlist, "duration")) {
            if (auto d = float_or_none(*duration, 1000))
                extra.set("duration", Value(*d));
        }
        sc_set_str(extra, "license", sc_str(playlist, "license"));
        if (const Value* v = sc_get(playlist, "likes_count"))
            sc_set_ll(extra, "like_count", int_or_none(*v));
        if (const Value* v = sc_get(playlist, "reposts_count"))
            sc_set_ll(extra, "repost_count", int_or_none(*v));
        Value genres = sc_parse_genres(playlist);
        if (!genres.as_array().empty()) extra.set("genres", genres);
        Value tags = sc_parse_tags(playlist);
        if (!tags.as_array().empty()) extra.set("tags", tags);
        if (auto thumbnails = sc_extract_thumbnails(ctx, playlist))
            extra.set("thumbnails", *thumbnails);

        return playlist_result(entries, playlist_id, sc_str(playlist, "title"),
                               sc_str(playlist, "description"), false, extra);
    }
};

// ---- SoundcloudSetIE ----
class SoundcloudSetIE : public InfoExtractor, public SoundcloudPlaylistBaseIE {
public:
    std::string ie_key() const override { return "SoundcloudSet"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|m)\.)?soundcloud\.com/(?P<uploader>[\w\d-]+)/sets/(?P<slug_title>[:\w\d-]+)(?:/(?P<token>[^?/]+))?)RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string full_title = groups.at("uploader") + "/sets/" +
                                 groups.at("slug_title");
        std::optional<std::string> token;
        if (auto it = groups.find("token"); it != groups.end()) {
            token = it->second;
            full_title += "/" + *token;
        }
        auto info = sc_call_api(
            ctx, sc_resolv_url(std::string(sc_base_url) + full_title), full_title);
        if (!info) throw ExtractorError("Unable to download set info");
        sc_check_errors(*info, "unable to download video webpage: ");
        return sc_extract_set(ctx, *info, token);
    }
};

// ---- SoundcloudPagedPlaylistBaseIE (User / UserPermalink /
// TrackStation / Related) ----
struct SoundcloudPagedPlaylistBaseIE : SoundcloudBaseIE {
    // Python: _extract_playlist(base_url, playlist_id, playlist_title)
    Value sc_extract_playlist(ExtractContext& ctx, const std::string& base_url,
                              const std::optional<std::string>& playlist_id,
                              const std::optional<std::string>& playlist_title) const {
        Value entries = Value::array({});
        for (auto& entry : sc_entries(ctx, base_url, playlist_id))
            entries.as_array().push_back(entry);
        return playlist_result(entries, playlist_id, playlist_title);
    }

    // Python: _entries(url, playlist_id) with next_href pagination.
    // Impersonation and the 502 RetryManager are not ported (header).
    std::vector<Value> sc_entries(
        ExtractContext& ctx, const std::string& base_url,
        const std::optional<std::string>& playlist_id) const {
        std::vector<Value> out;
        std::string url = base_url;
        // Per the SoundCloud documentation, the maximum limit for a
        // linked partitioning query is 200.
        std::map<std::string, std::string> query = {
            {"limit", "200"}, {"linked_partitioning", "1"}, {"offset", "0"}};
        std::set<std::string> seen_urls;
        while (!url.empty() && seen_urls.insert(url).second) {
            auto response = sc_call_api(ctx, url, playlist_id, query);
            if (!response) break;
            const Value* collection = sc_get(*response, "collection");
            if (collection && collection->is_array()) {
                for (const auto& e : collection->as_array()) {
                    if (auto entry = sc_resolve_entry(e)) out.push_back(*entry);
                    // Python yields None when nothing resolves; skipped
                    // here (see header note).
                }
            }
            auto next = sc_str(*response, "next_href");
            url = next ? *next : "";
            query.erase("offset");
        }
        return out;
    }

    // Python: resolve_entry(e, e.get('track'), e.get('playlist'))
    static std::optional<Value> sc_resolve_entry(const Value& e) {
        std::vector<const Value*> candidates = {&e};
        if (const Value* track = sc_get(e, "track")) candidates.push_back(track);
        if (const Value* playlist = sc_get(e, "playlist"))
            candidates.push_back(playlist);
        for (const Value* cand : candidates) {
            if (!cand->is_object()) continue;
            auto permalink_url = sc_url_field(*cand, "permalink_url");
            if (!permalink_url) continue;
            // SoundcloudIE.suitable(permalink_url) decides the ie_key.
            std::optional<std::string> ie_key;
            // SoundcloudIE::valid_url dropped Python's lookaheads (see
            // there), so re-apply its exclusions here: reserved user
            // resources and albums|sets|recommended token segments.
            static const std::regex kReserved(
                R"RE(soundcloud\.com/(?:stations/track|[^/]+/(?:tracks|albums|sets|reposts|likes|spotlight|comments)(?:/|$|[?#])|[^/]+/[^/]+/(?:albums|sets|recommended)(?:/|$|[?#])))RE");
            if (SoundcloudIE().suitable(*permalink_url) &&
                !std::regex_search(*permalink_url, kReserved))
                ie_key = "Soundcloud";
            return url_result(*permalink_url, ie_key,
                              sc_str_or_num(*cand, "id"),
                              sc_str(*cand, "title"));
        }
        return std::nullopt;
    }
};

// ---- SoundcloudUserIE ----
// Python's (?x) verbose pattern, flattened.
class SoundcloudUserIE : public InfoExtractor,
                        public SoundcloudPagedPlaylistBaseIE {
public:
    std::string ie_key() const override { return "SoundcloudUser"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|m)\.)?soundcloud\.com/(?P<user>[^/]+)(?:/(?P<rsrc>tracks|albums|sets|reposts|likes|spotlight|comments))?/?(?:[?#].*)?$)RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string uploader = groups.at("user");
        auto user = sc_call_api(
            ctx, sc_resolv_url(std::string(sc_base_url) + uploader), uploader);
        if (!user) throw ExtractorError("Unable to download user info");
        auto user_id = sc_str_or_num(*user, "id");
        if (!user_id) throw ExtractorError("Unable to extract user id");
        std::string resource = "all";
        if (auto it = groups.find("rsrc"); it != groups.end())
            resource = it->second;
        static const std::map<std::string, std::string> kBaseUrlMap = {
            {"all", "stream/users/%s"},   {"tracks", "users/%s/tracks"},
            {"albums", "users/%s/albums"}, {"sets", "users/%s/playlists"},
            {"reposts", "stream/users/%s/reposts"},
            {"likes", "users/%s/likes"},  {"spotlight", "users/%s/spotlight"},
            {"comments", "users/%s/comments"}};
        std::string path = kBaseUrlMap.at(resource);
        path.replace(path.find("%s"), 2, *user_id);
        std::string title = sc_str(*user, "username").value_or("") + " (" +
                            sc_capitalize(resource) + ")";
        return sc_extract_playlist(ctx, std::string(sc_api_v2_base) + path,
                                   user_id, title);
    }
};

// ---- SoundcloudUserPermalinkIE ----
class SoundcloudUserPermalinkIE : public InfoExtractor,
                                 public SoundcloudPagedPlaylistBaseIE {
public:
    std::string ie_key() const override { return "SoundcloudUserPermalink"; }
    std::string valid_url() const override {
        return R"RE(https?://api\.soundcloud\.com/users/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string user_id = match_id(url).value_or("");
        auto user = sc_call_api(ctx, sc_resolv_url(url), user_id);
        if (!user) throw ExtractorError("Unable to download user info");
        auto resolved_id = sc_str_or_num(*user, "id");
        if (!resolved_id) throw ExtractorError("Unable to extract user id");
        return sc_extract_playlist(
            ctx, std::string(sc_api_v2_base) + "users/" + *resolved_id + "/tracks",
            resolved_id, sc_str(*user, "username"));
    }
};

// ---- SoundcloudTrackStationIE ----
class SoundcloudTrackStationIE : public InfoExtractor,
                                public SoundcloudPagedPlaylistBaseIE {
public:
    std::string ie_key() const override { return "SoundcloudTrackStation"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|m)\.)?soundcloud\.com/stations/track/[^/]+/(?P<id>[^/?#&]+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string track_name = match_id(url).value_or("");
        auto track = sc_call_api(ctx, sc_resolv_url(url), track_name);
        if (!track) throw ExtractorError("Unable to download track station info");
        auto station_id = sc_str(*track, "id");
        if (!station_id) throw ExtractorError("Unable to extract station id");
        SearchOpts o;
        o.fatal = true;
        o.warn = ctx.warn;
        auto track_id = ctx.search_group(
            {R"RE(soundcloud:track-stations:(?P<g>\d+))RE"}, *station_id,
            "track id", "g", o);
        if (!track_id) throw ExtractorError("Unable to extract track id");
        return sc_extract_playlist(
            ctx,
            std::string(sc_api_v2_base) + "stations/" + *station_id + "/tracks",
            track_id,
            "Track station: " + sc_str(*track, "title").value_or(""));
    }
};

// ---- SoundcloudRelatedIE ----
class SoundcloudRelatedIE : public InfoExtractor,
                           public SoundcloudPagedPlaylistBaseIE {
public:
    std::string ie_key() const override { return "SoundcloudRelated"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|m)\.)?soundcloud\.com/(?P<slug>[\w\d-]+/[\w\d-]+)/(?P<relation>albums|sets|recommended))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string slug = groups.at("slug");
        std::string relation = groups.at("relation");
        auto track = sc_call_api(
            ctx, sc_resolv_url(std::string(sc_base_url) + slug), slug);
        if (!track) throw ExtractorError("Unable to download track info");
        sc_check_errors(*track, "soundcloud:related said: ");
        auto track_id = sc_str_or_num(*track, "id");
        if (!track_id) throw ExtractorError("Unable to extract track id");
        static const std::map<std::string, std::string> kBaseUrlMap = {
            {"albums", "tracks/%s/albums"},
            {"sets", "tracks/%s/playlists_without_albums"},
            {"recommended", "tracks/%s/related"}};
        std::string path = kBaseUrlMap.at(relation);
        path.replace(path.find("%s"), 2, *track_id);
        std::string title = sc_str(*track, "title").value_or(slug) + " (" +
                            sc_capitalize(relation) + ")";
        return sc_extract_playlist(ctx, std::string(sc_api_v2_base) + path,
                                   track_id, title);
    }
};

// ---- SoundcloudPlaylistIE ----
class SoundcloudPlaylistIE : public InfoExtractor,
                            public SoundcloudPlaylistBaseIE {
public:
    std::string ie_key() const override { return "SoundcloudPlaylist"; }
    std::string valid_url() const override {
        return R"RE(https?://api(?:-v2)?\.soundcloud\.com/playlists/(?:soundcloud(?:%3A|:)playlists(?:%3A|:))?(?P<id>[0-9]+)(?:/?\?secret_token=(?P<token>[^&]+?))?$)RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string playlist_id = groups.at("id");
        std::optional<std::string> token;
        std::map<std::string, std::string> query;
        if (auto it = groups.find("token"); it != groups.end()) {
            token = it->second;
            query["secret_token"] = *token;
        }
        auto data = sc_call_api(
            ctx, std::string(sc_api_v2_base) + "playlists/" + playlist_id,
            playlist_id, query);
        if (!data) throw ExtractorError("Unable to download playlist");
        return sc_extract_set(ctx, *data, token);
    }
};

// ---- SoundcloudSearchIE ----
// Python: _get_collection('search/tracks', ...) + _get_n_results, via
// SearchInfoExtractor (scsearch[N|all]:query). Entries are url_results
// carrying the flat info dict (_extract_info_dict(extract_flat=True)).
class SoundcloudSearchIE : public SearchInfoExtractor, public SoundcloudBaseIE {
public:
    std::string ie_key() const override { return "SoundcloudSearch"; }
    std::string search_key() const override { return "scsearch"; }

    std::vector<Value> search_results(const std::string& query,
                                      ExtractContext& ctx,
                                      long long limit) override {
        // _MAX_RESULTS_PER_PAGE = 200, _DEFAULT_RESULTS_PER_PAGE = 50;
        // Python passes limit=n, so per-page limit is min(n, 200)
        // (n=inf for scsearchall -> 200; limit<0 here means all).
        long long per_page = limit < 0 ? 200 : std::min(limit, 200LL);
        std::map<std::string, std::string> page_query = {
            {"limit", std::to_string(per_page)},
            {"q", query},
            {"linked_partitioning", "1"},
            {"offset", "0"}};
        std::string next_url = update_url_query(
            std::string(sc_api_v2_base) + "search/tracks",
            {{"limit", {page_query["limit"]}},
             {"q", {query}},
             {"linked_partitioning", {"1"}},
             {"offset", {"0"}}});
        std::vector<Value> out;
        std::set<std::string> seen_urls;
        while (!next_url.empty() && seen_urls.insert(next_url).second) {
            if (limit >= 0 && static_cast<long long>(out.size()) >= limit)
                break;
            auto response = sc_call_api(ctx, next_url, query);
            if (!response) break;
            const Value* collection = sc_get(*response, "collection");
            if (collection && collection->is_array()) {
                for (const auto& item : collection->as_array()) {
                    if (!item.truthy() || !item.is_object()) continue;
                    if (limit >= 0 &&
                        static_cast<long long>(out.size()) >= limit)
                        break;
                    auto uri = sc_str(item, "uri");
                    if (!uri) continue;
                    Value flat = sc_extract_info_dict(ctx, item, std::nullopt,
                                                      true);
                    out.push_back(url_result(*uri, std::string("Soundcloud"),
                                             std::nullopt, std::nullopt, false,
                                             flat));
                }
            }
            auto next = sc_str(*response, "next_href");
            next_url = next ? *next : "";
        }
        return out;
    }
};

// Registration (paste into register_group30_extractors, in this order;
// the _VALID_URL exclusions make the order mostly non-load-bearing, but
// SoundcloudUserIE must not precede the more specific user sub-paths):
//   out.push_back(std::make_shared<SoundcloudEmbedIE>());
//   out.push_back(std::make_shared<SoundcloudIE>());
//   out.push_back(std::make_shared<SoundcloudSetIE>());
//   out.push_back(std::make_shared<SoundcloudUserIE>());
//   out.push_back(std::make_shared<SoundcloudUserPermalinkIE>());
//   out.push_back(std::make_shared<SoundcloudTrackStationIE>());
//   out.push_back(std::make_shared<SoundcloudRelatedIE>());
//   out.push_back(std::make_shared<SoundcloudPlaylistIE>());
//   out.push_back(std::make_shared<SoundcloudSearchIE>());

// ---- twitch.py: TwitchBaseIE / TwitchVodIE / TwitchCollectionIE /
// TwitchPlaylistBaseIE / TwitchVideosBaseIE / TwitchVideosIE /
// TwitchVideosClipsIE / TwitchVideosCollectionsIE / TwitchStreamIE /
// TwitchClipsIE ----
//
// DRAFT for extractors_group30.cpp: paste inside
//   namespace ytdlp { namespace { ... } }
// Assumes the group file already includes (group28 set):
//   <algorithm> <cctype> <cmath> <map> <regex> <string> <utility> <vector>
//   "extractor_common.hpp" "extractor_manifests.hpp" "extractor_net.hpp"
//   "traversal.hpp" "utils_date.hpp" "utils_errors.hpp" "utils_misc.hpp"
//   "utils_parse.hpp" "utils_str.hpp" "utils_url.hpp"
// (extractor_base.hpp comes via the group header.) All helpers defined
// here are tw_-prefixed so they cannot collide with the group's copies
// of the group28 helpers (jget/jstr/...); this fragment does not use
// those copies.
//
// Registration order matters and replaces Python's suitable()
// overrides (InfoExtractor::suitable is non-virtual in the C++ base,
// and TwitchVideosIE/TwitchStreamIE override suitable() upstream to
// exclude the more specific extractors). Register in this order:
//   TwitchVodIE, TwitchCollectionIE, TwitchVideosClipsIE,
//   TwitchVideosCollectionsIE, TwitchVideosIE, TwitchClipsIE,
//   TwitchStreamIE   (stream last: its _VALID_URL matches any channel)
// TwitchBaseIE/TwitchPlaylistBaseIE/TwitchVideosBaseIE are abstract
// bases and are not registered.
//
// Deviations from Python (also noted inline):
//  - _perform_login (netrc username/password + TFA) is not ported:
//    there is no credential flow in the C++ base (Onsen precedent).
//  - The GQL Client-ID default is a placeholder, not the upstream
//    constant (Skeb/Loco precedent for credential-like constants);
//    --extractor-args "twitch:client_id=..." still overrides it via
//    configuration_arg. Fill the placeholder in from twitch.py for
//    the GQL requests to succeed against the real API. The persisted
//    -query operation hashes below are not credentials and are kept.
//  - The 'auth-token' cookie -> 'Authorization: OAuth ...' header is
//    not sent: the injected fetcher carries no cookie store, so
//    logged-in/subscriber-only content cannot be unlocked here.
//    Upstream sends no Client-Integrity header in this version; if
//    Twitch starts requiring one, the fetcher cannot supply it either
//    (it would need a real browser/integrity token source).
//  - The usher 403 subscriber-only error mapping is not ported: the
//    fetcher reports failure without HTTP status/body, so a 403 from
//    usher surfaces as a generic m3u8 download ExtractorError instead
//    of the login-required / no-entitlement messages.
//  - Playlist entries are materialized eagerly (no lazy generator);
//    a max-entries cap keeps TwitchStreamIE's live_from_start probe
//    to a single page like Python's next().
//  - The usher 'p' query param is fixed instead of random
//    (Loco DEVICE-ID precedent) so fixtures are deterministic.
//  - TwitchVodIE._extract_info (dead Kraken-era code, unused upstream)
//    is not ported.


// ---- tw_ helpers ----

const Value* tw_get(const Value& v, const std::string& key) {
    return v.is_object() ? v.find(key) : nullptr;
}
// Object-key path lookup; nullptr when any step is missing/not object.
const Value* tw_path(const Value& v, const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = tw_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
const Value* tw_at(const Value& v, size_t i) {
    if (!v.is_array() || i >= v.as_array().size()) return nullptr;
    return &v.as_array()[i];
}
std::optional<std::string> tw_str(const Value& v, const std::string& key) {
    const Value* f = tw_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
std::optional<std::string> tw_str_or_num(const Value& v, const std::string& key) {
    const Value* f = tw_get(v, key);
    if (!f) return std::nullopt;
    if (f->is_string()) return f->as_string();
    if (f->is_number())
        return std::to_string(static_cast<long long>(f->as_number()));
    return std::nullopt;
}
Value tw_str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value tw_ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
Value tw_num_or_null(const std::optional<double>& d) {
    return d ? Value(*d) : Value();
}
// Python dict fields that are present even when None.
void tw_set_int_or_null(Value& out, const Value& src, const char* out_key,
                        const char* src_key, double scale = 1) {
    const Value* v = tw_get(src, src_key);
    out.set(out_key, tw_ll_or_null(v ? int_or_none(*v, scale) : std::nullopt));
}
bool tw_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
std::string tw_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}
std::string tw_upper(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
    return s;
}
bool tw_param_bool(ExtractContext& ctx, const char* key) {
    const Value* v = ctx.params.find(key);
    return v && v->truthy();
}
// Python _get_thumbnails: full-size (0x0) variant first, preference 1.
Value tw_thumbnails(const std::optional<std::string>& thumbnail) {
    if (!thumbnail) return Value();
    std::string full = *thumbnail;
    // re.sub(r'\d+x\d+(\.\w+)($|(?=[?#]))', r'0x0\g<1>', thumbnail):
    // last "<w>x<h>.<ext>" immediately before end/'?'/'#'.
    static const std::regex kSize(R"((\d+)x(\d+)(\.\w+))");
    std::smatch m;
    std::string rest = full;
    size_t offset = 0;
    std::optional<std::pair<size_t, size_t>> hit;  // pos, len of WxH part
    std::string ext;
    while (std::regex_search(rest, m, kSize)) {
        size_t pos = offset + static_cast<size_t>(m.position());
        size_t after = pos + static_cast<size_t>(m.length());
        if (after == full.size() || full[after] == '?' || full[after] == '#') {
            hit = std::make_pair(pos, static_cast<size_t>(m[1].length() + 1 +
                                                         m[2].length()));
            ext = m[3].str();
        }
        offset = pos + static_cast<size_t>(m.length());
        rest = full.substr(offset);
    }
    if (hit) full = full.substr(0, hit->first) + "0x0" + ext +
                    full.substr(hit->first + hit->second + ext.size());
    return Value::array({
        Value::object({{"url", Value(full)}, {"preference", Value(1)}}),
        Value::object({{"url", Value(*thumbnail)}}),
    });
}
// Python _make_video_result (module-level in twitch.py).
std::optional<Value> tw_make_video_result(const Value& node) {
    if (!node.is_object()) return std::nullopt;
    auto video_id = tw_str_or_num(node, "id");
    if (!video_id || video_id->empty()) return std::nullopt;
    Value out = Value::object({});
    out.set("_type", Value("url_transparent"));
    out.set("ie_key", Value("TwitchVod"));
    out.set("id", Value("v" + *video_id));
    out.set("url", Value("https://www.twitch.tv/videos/" + *video_id));
    out.set("title", tw_str_or_null(tw_str(node, "title")));
    out.set("thumbnail", tw_str_or_null(tw_str(node, "previewThumbnailURL")));
    const Value* len = tw_get(node, "lengthSeconds");
    out.set("duration", tw_num_or_null(len ? float_or_none(*len) : std::nullopt));
    tw_set_int_or_null(out, node, "view_count", "viewCount");
    return out;
}

// ---- TwitchBaseIE ----

class TwitchBaseIE : public InfoExtractor {
public:
    // Abstract base: not registered, never matches on its own.
    std::string ie_key() const override { return "TwitchBase"; }
    std::string valid_url() const override { return ""; }

protected:
    // Python _CLIENT_ID: extractor-arg override, placeholder default
    // (see header note; upstream default omitted).
    static std::string tw_client_id(ExtractContext& ctx) {
        auto args = configuration_arg(
            ctx.params, "client_id", "Twitch",
            std::vector<std::string>{"<redacted>"}, /*casesense=*/true);
        return args.empty() ? std::string("<redacted>") : args[0];
    }

    // Python _OPERATION_HASHES (persisted-query sha256 hashes).
    static const char* tw_operation_hash(const std::string& name) {
        static const std::map<std::string, const char*> kHashes = {
            {"CollectionSideBar",
             "016e1e4ccee0eb4698eb3bf1a04dc1c077fb746c78c82bac9a8f0289658fbd1a"},
            {"FilterableVideoTower_Videos",
             "67004f7881e65c297936f32c75246470629557a393788fb5a69d6d9a25a8fd5f"},
            {"ClipsCards__User",
             "1cd671bfa12cec480499c087319f26d21925e9695d1f80225aae6a4354f23088"},
            {"ShareClipRenderStatus",
             "2db6a3b20eabf510bd3cf465ae2408834b59eb6b8af89ca73ab1486cacecfb63"},
            {"ChannelCollectionsContent",
             "5247910a19b1cd2b760939bf4cba4dcbd3d13bdf8c266decd16956f6ef814077"},
            {"StreamMetadata",
             "ad022ca32220d5523d03a23cbcb5beaa1e0999889c1f8f78f9f2520dafb5cae6"},
            {"ComscoreStreamingQuery",
             "e1edae8122517d013405f237ffcc124515dc6ded82480a88daef69c83b53ac01"},
            {"VideoPreviewOverlay",
             "9515480dee68a77e667cb19de634739d33f243572b007e98e67184b1a5d8369f"},
            {"VideoMetadata",
             "45111672eea2e507f8ba44d101a61862f9c56b11dee09a15634cb75cb9b9084d"},
            {"VideoPlayer_ChapterSelectButtonVideo",
             "71835d5ef425e154bf282453a926d99b328cdc5e32f36d3a209d0f4778b41203"},
            {"VideoPlayer_VODSeekbarPreviewVideo",
             "07e99e4d56c5a7c67117a154777b0baf85a5ffefa393b213f4bc712ccaf85dd6"},
        };
        auto it = kHashes.find(name);
        return it == kHashes.end() ? "" : it->second;
    }

    // Python _download_base_gql. POSTs ops (array, or a single object
    // for the access-token query) to https://gql.twitch.tv/gql.
    // Deviation: no 'Authorization: OAuth <auth-token cookie>' header
    // (no cookie store behind the fetcher; see header note).
    // ctx.json has no POST-body parameter, so this calls download_json
    // with ctx.fetch and `data` directly (group28 Murrtube pattern).
    static std::optional<Value> tw_download_base_gql(ExtractContext& ctx,
                                                     const std::string& video_id,
                                                     const Value& ops,
                                                     const std::string& note,
                                                     bool fatal = true) {
        return download_json(
            ctx.fetch, "https://gql.twitch.tv/gql", video_id, note, fatal,
            ops.dump(),
            {{"Content-Type", "text/plain;charset=UTF-8"},
             {"Client-ID", tw_client_id(ctx)}},
            {}, nullptr, ctx.warn);
    }

    // Python _download_gql: attach persistedQuery extensions per op.
    // Upstream bug kept: its `fatal` argument is dropped and the base
    // call is always fatal, so playlist pagination (fatal=False in
    // Python) still throws on a failed page here too.
    static Value tw_download_gql(ExtractContext& ctx, const std::string& video_id,
                                 Value ops, const std::string& note) {
        for (auto& op : ops.as_array()) {
            auto name = tw_str(op, "operationName").value_or("");
            op.set("extensions",
                   Value::object({{"persistedQuery",
                                   Value::object({
                                       {"version", Value(1)},
                                       {"sha256Hash",
                                        Value(tw_operation_hash(name))},
                                   })}}));
        }
        auto result = tw_download_base_gql(ctx, video_id, ops, note, true);
        if (!result) throw ExtractorError("Unable to download GraphQL data");
        return *result;
    }

    // Python _download_access_token: returns {value, signature}.
    static Value tw_download_access_token(ExtractContext& ctx,
                                          const std::string& video_id,
                                          const std::string& token_kind,
                                          const std::string& param_name) {
        std::string method = token_kind + "PlaybackAccessToken";
        // Upstream interpolates video_id unescaped into the query;
        // callers pass a numeric VOD id or a lowercased channel login.
        std::string query =
            "{ " + method + "(" + param_name + ": \"" + video_id +
            "\", params: { platform: \"web\", playerBackend: \"mediaplayer\", "
            "playerType: \"site\" }) { value signature } }";
        Value ops = Value::object({{"query", Value(query)}});
        auto result = tw_download_base_gql(
            ctx, video_id, ops,
            "Downloading " + token_kind + " access token GraphQL");
        const Value* token =
            result ? tw_path(*result, {"data", method}) : nullptr;
        // Python would TypeError on a null token (e.g. integrity/login
        // gate); surface a clear expected error instead.
        if (!token || !token->is_object() || !tw_str(*token, "value") ||
            !tw_str(*token, "signature"))
            throw ExtractorError("Unable to download " + token_kind +
                                     " access token",
                                 true);
        return *token;
    }

    // Python _prefer_source.
    static void tw_prefer_source(Value& formats) {
        for (auto& f : formats.as_array()) {
            if (tw_str(f, "format_id").value_or("") == "Source") {
                f.set("quality", Value(10));
                return;
            }
        }
        for (auto& f : formats.as_array()) {
            if (tw_contains(tw_str(f, "url").value_or(""), "/chunked/")) {
                f.set("quality", Value(10));
                f.set("format_note", Value("Source"));
            }
        }
    }

    // Python _extract_twitch_m3u8_formats (usher). Deviation: the 403
    // subscriber-only mapping needs status/body the fetcher does not
    // expose (see header note); 'p' is fixed, not random.
    static Value tw_m3u8_formats(ExtractContext& ctx, const std::string& path,
                                 const std::string& video_id,
                                 const std::string& token,
                                 const std::string& signature,
                                 bool live_from_start = false) {
        M3u8Opts opts;
        opts.ext = std::string("mp4");
        // ctx.m3u8_formats has no query parameter; call the free
        // function with the usher query directly.
        auto formats = extract_m3u8_formats(
            ctx.fetch,
            "https://usher.ttvnw.net/" + path + "/" + video_id + ".m3u8",
            video_id, opts, std::nullopt, std::nullopt, {},
            {{"allow_source", "true"},
             {"allow_audio_only", "true"},
             {"allow_spectre", "true"},
             {"p", "1234567"},
             {"platform", "web"},
             {"player", "twitchweb"},
             {"supported_codecs", "av1,h265,h264"},
             {"playlist_include_framerate", "true"},
             {"sig", signature},
             {"token", token}},
            ctx.warn);
        Value out = Value::array({});
        for (auto& f : formats) {
            auto vcodec = tw_str(f, "vcodec").value_or("");
            bool av1 = vcodec.rfind("av01", 0) == 0;
            if (av1 || live_from_start) {
                const Value* existing = tw_get(f, "downloader_options");
                Value dl = (existing && existing->is_object())
                               ? existing->deep_copy()
                               : Value::object({});
                if (av1)
                    dl.set("ffmpeg_args_out",
                           Value::array({Value("-f"), Value("mp4")}));
                if (live_from_start) {
                    dl.set("ffmpeg_args", Value::array({Value("-live_start_index"),
                                                        Value("0")}));
                    f.set("is_from_start", Value(true));
                }
                f.set("downloader_options", dl);
            }
            out.as_array().push_back(f);
        }
        return out;
    }
};

// ---- TwitchVodIE ----

class TwitchVodIE : public TwitchBaseIE {
public:
    std::string ie_key() const override { return "TwitchVod"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:(?:www|go|m)\.)?twitch\.tv/(?:[^/]+/v(?:ideo)?|videos)/|player\.twitch\.tv/\?.*?\bvideo=v?|www\.twitch\.tv/[^/]+/schedule\?vodID=)(?P<id>\d+))RE";
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string vod_id = match_id(url).value_or("");
        Value video = tw_download_info(ctx, vod_id);
        Value info = tw_extract_info_gql(ctx, video, vod_id);
        Value access_token =
            tw_download_access_token(ctx, vod_id, "video", "id");
        Value formats = tw_m3u8_formats(
            ctx, "vod", vod_id, tw_str(access_token, "value").value_or(""),
            tw_str(access_token, "signature").value_or(""),
            tw_param_bool(ctx, "live_from_start"));
        Value storyboard = tw_extract_storyboard(ctx, vod_id, video, info);
        for (auto& f : storyboard.as_array())
            formats.as_array().push_back(f);
        tw_prefer_source(formats);
        info.set("formats", formats);
        // ?t=5m10s start offset.
        QueryParams qs = parse_qs(url);
        if (const auto* t = qs.get("t"); t && !t->empty())
            info.set("start_time", tw_num_or_null(parse_duration((*t)[0])));
        return info;
    }

private:
    // Python _download_info: 3-op GQL batch; video from the first
    // response carrying data.video, moments/storyboard merged in from
    // whichever response carries them (traverse_obj '...' semantics).
    static Value tw_download_info(ExtractContext& ctx,
                                  const std::string& item_id) {
        Value ops = Value::array({
            Value::object(
                {{"operationName", Value("VideoMetadata")},
                 {"variables",
                  Value::object({{"channelLogin", Value("")},
                                 {"videoID", Value(item_id)}})}}),
            Value::object(
                {{"operationName",
                  Value("VideoPlayer_ChapterSelectButtonVideo")},
                 {"variables",
                  Value::object({{"includePrivate", Value(false)},
                                 {"videoID", Value(item_id)}})}}),
            Value::object(
                {{"operationName",
                  Value("VideoPlayer_VODSeekbarPreviewVideo")},
                 {"variables",
                  Value::object({{"includePrivate", Value(false)},
                                 {"videoID", Value(item_id)}})}}),
        });
        Value data = tw_download_gql(ctx, item_id, ops,
                                     "Downloading stream metadata GraphQL");
        std::optional<Value> video;
        Value moments = Value::array({});
        std::optional<std::string> storyboard;
        if (data.is_array()) {
            for (const auto& resp : data.as_array()) {
                const Value* v = tw_path(resp, {"data", "video"});
                if (!v || !v->is_object()) continue;
                if (!video) video = v->deep_copy();
                const Value* edges = tw_path(*v, {"moments", "edges"});
                if (edges && edges->is_array()) {
                    for (const auto& edge : edges->as_array()) {
                        const Value* node = tw_get(edge, "node");
                        if (node) moments.as_array().push_back(*node);
                    }
                }
                if (!storyboard) {
                    if (auto u = tw_str(*v, "seekPreviewsURL"))
                        storyboard = url_or_none(*u);
                }
            }
        }
        if (!video)
            throw ExtractorError("Video " + item_id + " does not exist", true);
        video->set("moments", moments);
        video->set("storyboard", tw_str_or_null(storyboard));
        return *video;
    }

    // Python _extract_chapters.
    static Value tw_extract_chapters(ExtractContext& ctx, const Value& info,
                                     const std::string& item_id) {
        Value chapters = Value::array({});
        const Value* moments = tw_get(info, "moments");
        if (!moments || !moments->is_array() || moments->as_array().empty()) {
            const Value* game = tw_path(info, {"game", "displayName"});
            if (game && game->is_string() && !game->as_string().empty())
                chapters.as_array().push_back(
                    Value::object({{"title", *game}}));
            return chapters;
        }
        for (const auto& moment : moments->as_array()) {
            const Value* pos = tw_get(moment, "positionMilliseconds");
            const Value* dur = tw_get(moment, "durationMilliseconds");
            auto start = pos ? int_or_none(*pos, 1000) : std::nullopt;
            auto duration = dur ? int_or_none(*dur, 1000) : std::nullopt;
            auto name = tw_str(moment, "description");
            if (!start || !duration) {
                if (ctx.warn)
                    ctx.warn("Important chapter information missing for "
                             "chapter " +
                             name.value_or("None"));
                continue;
            }
            chapters.as_array().push_back(Value::object({
                {"start_time", Value(static_cast<double>(*start))},
                {"end_time", Value(static_cast<double>(*start + *duration))},
                {"title", tw_str_or_null(name)},
            }));
        }
        (void)item_id;
        return chapters;
    }

    // Python _extract_info_gql.
    static Value tw_extract_info_gql(ExtractContext& ctx, const Value& info,
                                     const std::string& item_id) {
        std::string vod_id = tw_str_or_num(info, "id").value_or(item_id);
        if (vod_id.empty() || vod_id[0] != 'v') vod_id = "v" + vod_id;
        std::optional<std::string> thumbnail;
        if (auto t = tw_str(info, "previewThumbnailURL"))
            thumbnail = url_or_none(*t);
        std::optional<bool> is_live;
        if (thumbnail) {
            static const std::regex kProcessing(
                R"(/404_processing_[^.?#]+\.png)");
            if (std::regex_search(*thumbnail, kProcessing)) {
                // False positive for HIGHLIGHT; see upstream issue 14455.
                is_live = tw_str(info, "broadcastType").value_or("") ==
                          "ARCHIVE";
                thumbnail = std::nullopt;
            } else {
                is_live = false;
            }
        }
        Value out = Value::object({});
        out.set("id", Value(vod_id));
        auto title = tw_str(info, "title");
        out.set("title", Value(title && !title->empty()
                                   ? *title
                                   : std::string("Untitled Broadcast")));
        out.set("description", tw_str_or_null(tw_str(info, "description")));
        tw_set_int_or_null(out, info, "duration", "lengthSeconds");
        out.set("thumbnails", tw_thumbnails(thumbnail));
        const Value* owner = tw_get(info, "owner");
        out.set("uploader",
                owner ? tw_str_or_null(tw_str(*owner, "displayName"))
                      : Value());
        out.set("uploader_id",
                owner ? tw_str_or_null(tw_str(*owner, "login")) : Value());
        auto published = tw_str(info, "publishedAt");
        out.set("timestamp",
                tw_ll_or_null(published ? unified_timestamp(*published)
                                        : std::nullopt));
        tw_set_int_or_null(out, info, "view_count", "viewCount");
        out.set("chapters", tw_extract_chapters(ctx, info, item_id));
        out.set("is_live", is_live ? Value(*is_live) : Value());
        out.set("was_live", Value(true));
        return out;
    }

    // Python _extract_storyboard.
    static Value tw_extract_storyboard(ExtractContext& ctx,
                                       const std::string& item_id,
                                       const Value& video,
                                       const Value& info) {
        Value out = Value::array({});
        const Value* dur_v = tw_get(info, "duration");
        auto duration = dur_v ? float_or_none(*dur_v) : std::nullopt;
        auto storyboard_url = tw_str(video, "storyboard");
        if (!duration || *duration == 0 || !storyboard_url) return out;
        auto spec = ctx.json(*storyboard_url, item_id, /*fatal=*/false);
        if (!spec || !spec->is_array()) return out;
        std::vector<Value> entries = spec->as_array();
        // Highest quality first: sb0 is the largest (YouTube ordering).
        std::stable_sort(entries.begin(), entries.end(),
                         [](const Value& a, const Value& b) {
                             const Value* wa = tw_get(a, "width");
                             const Value* wb = tw_get(b, "width");
                             long long ia = wa ? int_or_none(*wa).value_or(0) : 0;
                             long long ib = wb ? int_or_none(*wb).value_or(0) : 0;
                             return ia > ib;
                         });
        std::string base;
        try {
            base = base_url(*storyboard_url);
        } catch (const std::exception&) {
            return out;  // Python base_url would raise; drop storyboards
        }
        for (size_t i = 0; i < entries.size(); ++i) {
            const Value& s = entries[i];
            const Value* count_v = tw_get(s, "count");
            auto count = count_v ? int_or_none(*count_v) : std::nullopt;
            const Value* images = tw_get(s, "images");
            if (!images || !images->is_array() || images->as_array().empty() ||
                !count || *count == 0)
                continue;
            double fragment_duration =
                *duration / static_cast<double>(images->as_array().size());
            Value fragments = Value::array({});
            for (const auto& path : images->as_array()) {
                if (!path.is_string()) continue;
                auto frag_url = urljoin(base, path.as_string());
                fragments.as_array().push_back(Value::object({
                    {"url", tw_str_or_null(frag_url)},
                    {"duration", Value(fragment_duration)},
                }));
            }
            const Value* first = tw_at(*images, 0);
            auto first_url =
                (first && first->is_string())
                    ? urljoin(base, first->as_string())
                    : std::nullopt;
            Value f = Value::object({});
            f.set("format_id", Value("sb" + std::to_string(i)));
            f.set("format_note", Value("storyboard"));
            f.set("ext", Value("mhtml"));
            f.set("protocol", Value("mhtml"));
            f.set("acodec", Value("none"));
            f.set("vcodec", Value("none"));
            f.set("url", tw_str_or_null(first_url));
            tw_set_int_or_null(f, s, "width", "width");
            tw_set_int_or_null(f, s, "height", "height");
            f.set("fps", Value(static_cast<double>(*count) / *duration));
            tw_set_int_or_null(f, s, "rows", "rows");
            tw_set_int_or_null(f, s, "columns", "cols");
            f.set("fragments", fragments);
            out.as_array().push_back(f);
        }
        return out;
    }
};

// ---- TwitchCollectionIE ----

class TwitchCollectionIE : public TwitchBaseIE {
public:
    std::string ie_key() const override { return "TwitchCollection"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|go|m)\.)?twitch\.tv/collections/(?P<id>[^/]+))RE";
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string collection_id = match_id(url).value_or("");
        Value ops = Value::array({Value::object({
            {"operationName", Value("CollectionSideBar")},
            {"variables",
             Value::object({{"collectionID", Value(collection_id)}})},
        })});
        Value data = tw_download_gql(ctx, collection_id, ops,
                                     "Downloading collection GraphQL");
        const Value* first = tw_at(data, 0);
        const Value* collection =
            first ? tw_path(*first, {"data", "collection"}) : nullptr;
        if (!collection || !collection->is_object())
            throw ExtractorError("Collection " + collection_id +
                                     " does not exist",
                                 true);
        Value entries = Value::array({});
        const Value* edges = tw_path(*collection, {"items", "edges"});
        if (edges && edges->is_array()) {
            for (const auto& edge : edges->as_array()) {
                const Value* node = tw_get(edge, "node");
                if (!node || !node->is_object()) continue;
                if (auto video = tw_make_video_result(*node))
                    entries.as_array().push_back(*video);
            }
        }
        return playlist_result(entries, collection_id,
                               tw_str(*collection, "title"));
    }
};

// ---- TwitchPlaylistBaseIE / TwitchVideosBaseIE ----

// Cursor-paginated channel listings. Subclasses set the operation /
// entry / edge / node kinds and extract one entry per node, mirroring
// the Python class attributes + _make_variables/_extract_entry.
class TwitchPlaylistBaseIE : public TwitchBaseIE {
protected:
    virtual const char* tw_operation_name() const = 0;
    virtual const char* tw_entry_kind() const = 0;  // "video"/"clip"/...
    virtual const char* tw_edge_kind() const = 0;   // __typename of edge
    virtual const char* tw_node_kind() const = 0;   // __typename of node
    virtual int tw_page_limit() const { return 100; }
    virtual std::optional<Value> tw_extract_entry(const Value& node) const = 0;

    // Python _entries generator, materialized. max_entries > 0 stops
    // after that many entries (TwitchStreamIE live_from_start probe).
    Value tw_entries(ExtractContext& ctx, const std::string& channel_name,
                     const Value& variables_common,
                     size_t max_entries = 0) const {
        Value entries = Value::array({});
        std::string entries_key = std::string(tw_entry_kind()) + "s";
        std::optional<std::string> cursor;
        for (int page_num = 1;; ++page_num) {
            Value variables = variables_common.deep_copy();
            variables.set("limit", Value(tw_page_limit()));
            if (cursor) variables.set("cursor", Value(*cursor));
            Value ops = Value::array({Value::object({
                {"operationName", Value(tw_operation_name())},
                {"variables", variables},
            })});
            // Python passes fatal=False here, but _download_gql drops
            // it (see tw_download_gql), so a failed page throws.
            Value page = tw_download_gql(
                ctx, channel_name, ops,
                "Downloading " + std::string(tw_node_kind()) +
                    "s GraphQL page " + std::to_string(page_num));
            const Value* first = tw_at(page, 0);
            // Avoid extracting random/unrelated entries when the
            // channel does not exist (upstream issue 15450).
            const Value* user_id =
                first ? tw_path(*first, {"data", "user", "id"}) : nullptr;
            if (user_id && user_id->is_string() && user_id->as_string().empty())
                throw ExtractorError("Channel \"" + channel_name +
                                         "\" not found",
                                     true);
            const Value* user =
                first ? tw_path(*first, {"data", "user"}) : nullptr;
            const Value* edges = nullptr;
            if (user) {
                const Value* bucket = tw_get(*user, entries_key);
                if (bucket) edges = tw_get(*bucket, "edges");
            }
            if (!edges || !edges->is_array() || edges->as_array().empty())
                break;
            std::optional<std::string> prev_cursor = cursor;
            for (const auto& edge : edges->as_array()) {
                if (!edge.is_object()) continue;
                if (tw_str(edge, "__typename").value_or("") != tw_edge_kind())
                    continue;
                const Value* node = tw_get(edge, "node");
                if (!node || !node->is_object()) continue;
                if (tw_str(*node, "__typename").value_or("") != tw_node_kind())
                    continue;
                if (auto entry = tw_extract_entry(*node)) {
                    cursor = tw_str(edge, "cursor");
                    entries.as_array().push_back(*entry);
                    if (max_entries &&
                        entries.as_array().size() >= max_entries)
                        return entries;
                }
            }
            // Python only advances the cursor on a yielded entry and
            // would re-request the same page forever if a page yields
            // nothing; break instead (deviation, avoids an infinite
            // loop on malformed/empty pages).
            if (!cursor || cursor->empty() || cursor == prev_cursor) break;
        }
        return entries;
    }
};

class TwitchVideosBaseIE : public TwitchPlaylistBaseIE {
protected:
    const char* tw_operation_name() const override {
        return "FilterableVideoTower_Videos";
    }
    const char* tw_entry_kind() const override { return "video"; }
    const char* tw_edge_kind() const override { return "VideoEdge"; }
    const char* tw_node_kind() const override { return "Video"; }
    std::optional<Value> tw_extract_entry(const Value& node) const override {
        return tw_make_video_result(node);
    }
    // Python _make_variables(channel, broadcast_type, sort);
    // broadcast_type nullopt is Python None (all videos).
    static Value tw_make_video_variables(
        const std::string& channel_name,
        const std::optional<std::string>& broadcast_type,
        const std::string& sort) {
        return Value::object({
            {"channelOwnerLogin", Value(channel_name)},
            {"broadcastType", tw_str_or_null(broadcast_type)},
            {"videoSort", Value(tw_upper(sort))},
        });
    }
};

// ---- TwitchVideosIE ----
class TwitchVideosIE : public TwitchVideosBaseIE {
public:
    std::string ie_key() const override { return "TwitchVideos"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|go|m)\.)?twitch\.tv/(?P<id>[^/]+)/(?:videos|profile))RE";
    }
    // Python suitable() excludes clips/collections listings
    // (defined below; checked by pattern here to avoid a
    // forward-reference cycle in class order).
    bool suitable(const std::string& url) const override;

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string channel_name = match_id(url).value_or("");
        QueryParams qs = parse_qs(url);
        std::string filter = "all";
        if (const auto* f = qs.get("filter"); f && !f->empty()) filter = (*f)[0];
        std::string sort = "time";
        if (const auto* s = qs.get("sort"); s && !s->empty()) sort = (*s)[0];
        // _BROADCASTS / _SORTED_BY.
        std::optional<std::string> broadcast_type;
        std::string label = "All Videos";
        if (filter == "archives") {
            broadcast_type = "ARCHIVE";
            label = "Past Broadcasts";
        } else if (filter == "highlights") {
            broadcast_type = "HIGHLIGHT";
            label = "Highlights";
        } else if (filter == "uploads") {
            broadcast_type = "UPLOAD";
            label = "Uploads";
        } else if (filter == "past_premieres") {
            broadcast_type = "PAST_PREMIERE";
            label = "Past Premieres";
        }
        std::string sorted_by = sort == "views" ? "Popular" : "Date";
        Value entries = tw_entries(
            ctx, channel_name,
            tw_make_video_variables(channel_name, broadcast_type, sort));
        return playlist_result(entries, channel_name,
                               channel_name + " - " + label +
                                   " sorted by " + sorted_by);
    }
};

// ---- TwitchVideosClipsIE ----

class TwitchVideosClipsIE : public TwitchPlaylistBaseIE {
public:
    std::string ie_key() const override { return "TwitchVideosClips"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|go|m)\.)?twitch\.tv/(?P<id>[^/]+)/(?:clips|videos/*?\?.*?\bfilter=clips))RE";
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string channel_name = match_id(url).value_or("");
        QueryParams qs = parse_qs(url);
        std::string range = "7d";
        if (const auto* r = qs.get("range"); r && !r->empty()) range = (*r)[0];
        // _RANGE; default LAST_WEEK / "Top 7D".
        std::string filter = "LAST_WEEK";
        std::string label = "Top 7D";
        if (range == "24hr") {
            filter = "LAST_DAY";
            label = "Top 24H";
        } else if (range == "30d") {
            filter = "LAST_MONTH";
            label = "Top 30D";
        } else if (range == "all") {
            filter = "ALL_TIME";
            label = "Top All";
        }
        Value variables = Value::object({
            {"login", Value(channel_name)},
            {"criteria", Value::object({{"filter", Value(filter)}})},
        });
        Value entries = tw_entries(ctx, channel_name, variables);
        return playlist_result(entries, channel_name,
                               channel_name + " - Clips " + label);
    }

protected:
    // NB: values other than 20 result in skipped videos (upstream).
    int tw_page_limit() const override { return 20; }
    const char* tw_operation_name() const override {
        return "ClipsCards__User";
    }
    const char* tw_entry_kind() const override { return "clip"; }
    const char* tw_edge_kind() const override { return "ClipEdge"; }
    const char* tw_node_kind() const override { return "Clip"; }
    std::optional<Value> tw_extract_entry(const Value& node) const override {
        auto clip_url = tw_str(node, "url");
        if (!clip_url || !url_or_none(*clip_url)) return std::nullopt;
        Value out = Value::object({});
        out.set("_type", Value("url_transparent"));
        out.set("ie_key", Value("TwitchClips"));
        out.set("id", tw_str_or_null(tw_str_or_num(node, "id")));
        out.set("url", Value(*clip_url));
        out.set("title", tw_str_or_null(tw_str(node, "title")));
        out.set("thumbnail", tw_str_or_null(tw_str(node, "thumbnailURL")));
        const Value* dur = tw_get(node, "durationSeconds");
        out.set("duration",
                tw_num_or_null(dur ? float_or_none(*dur) : std::nullopt));
        auto created = tw_str(node, "createdAt");
        out.set("timestamp",
                tw_ll_or_null(created ? unified_timestamp(*created)
                                      : std::nullopt));
        tw_set_int_or_null(out, node, "view_count", "viewCount");
        out.set("language", tw_str_or_null(tw_str(node, "language")));
        return out;
    }
};

// ---- TwitchVideosCollectionsIE ----

class TwitchVideosCollectionsIE : public TwitchPlaylistBaseIE {
public:
    std::string ie_key() const override {
        return "TwitchVideosCollections";
    }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:www|go|m)\.)?twitch\.tv/(?P<id>[^/]+)/videos/*?\?.*?\bfilter=collections)RE";
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string channel_name = match_id(url).value_or("");
        Value variables = Value::object(
            {{"ownerLogin", Value(channel_name)}});
        Value entries = tw_entries(ctx, channel_name, variables);
        return playlist_result(entries, channel_name,
                               channel_name + " - Collections");
    }

protected:
    const char* tw_operation_name() const override {
        return "ChannelCollectionsContent";
    }
    const char* tw_entry_kind() const override { return "collection"; }
    const char* tw_edge_kind() const override {
        return "CollectionsItemEdge";
    }
    const char* tw_node_kind() const override { return "Collection"; }
    std::optional<Value> tw_extract_entry(const Value& node) const override {
        auto collection_id = tw_str_or_num(node, "id");
        if (!collection_id || collection_id->empty()) return std::nullopt;
        Value out = Value::object({});
        out.set("_type", Value("url_transparent"));
        out.set("ie_key", Value("TwitchCollection"));
        out.set("id", Value(*collection_id));
        out.set("url",
                Value("https://www.twitch.tv/collections/" + *collection_id));
        out.set("title", tw_str_or_null(tw_str(node, "title")));
        out.set("thumbnail", tw_str_or_null(tw_str(node, "thumbnailURL")));
        const Value* len = tw_get(node, "lengthSeconds");
        out.set("duration",
                tw_num_or_null(len ? float_or_none(*len) : std::nullopt));
        auto updated = tw_str(node, "updatedAt");
        out.set("timestamp",
                tw_ll_or_null(updated ? unified_timestamp(*updated)
                                      : std::nullopt));
        tw_set_int_or_null(out, node, "view_count", "viewCount");
        return out;
    }
};

// ---- TwitchStreamIE ----
class TwitchStreamIE : public TwitchVideosBaseIE {
public:
    std::string ie_key() const override { return "TwitchStream"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:(?:(?:www|go|m)\.)?twitch\.tv/|player\.twitch\.tv/\?.*?\bchannel=)(?P<id>[^/#?]+))RE";
    }
    // Python suitable() excludes VOD/collection/videos/clips
    // URLs (defined after TwitchClipsIE below).
    bool suitable(const std::string& url) const override;

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string channel_name = tw_lower(match_id(url).value_or(""));
        Value ops = Value::array({
            Value::object(
                {{"operationName", Value("StreamMetadata")},
                 {"variables",
                  Value::object({{"channelLogin", Value(channel_name)},
                                 {"includeIsDJ", Value(true)}})}}),
            Value::object(
                {{"operationName", Value("ComscoreStreamingQuery")},
                 {"variables",
                  Value::object({{"channel", Value(channel_name)},
                                 {"clipSlug", Value("")},
                                 {"isClip", Value(false)},
                                 {"isLive", Value(true)},
                                 {"isVodOrCollection", Value(false)},
                                 {"vodID", Value("")}})}}),
            Value::object(
                {{"operationName", Value("VideoPreviewOverlay")},
                 {"variables",
                  Value::object({{"login", Value(channel_name)}})}}),
        });
        Value gql = tw_download_gql(ctx, channel_name, ops,
                                    "Downloading stream GraphQL");
        const Value* first = tw_at(gql, 0);
        const Value* user =
            first ? tw_path(*first, {"data", "user"}) : nullptr;
        if (!user || !user->is_object())
            throw ExtractorError(channel_name + " does not exist", true);
        const Value* stream = tw_get(*user, "stream");
        if (!stream || !stream->is_object())
            // Python UserNotLive(video_id=channel): expected=True,
            // default message; C++ UserNotLive carries only a message.
            throw UserNotLive("The channel is not currently live");
        auto created = tw_str(*stream, "createdAt");
        auto timestamp =
            created ? unified_timestamp(*created) : std::nullopt;

        if (tw_param_bool(ctx, "live_from_start")) {
            if (ctx.screen)
                ctx.screen(channel_name +
                           ": Extracting VOD to download live from start");
            Value entries = tw_entries(
                ctx, channel_name,
                tw_make_video_variables(channel_name, std::nullopt, "time"),
                /*max_entries=*/1);
            if (!entries.as_array().empty()) {
                Value entry = entries.as_array()[0].deep_copy();
                const Value* ts = tw_get(entry, "timestamp");
                double entry_ts =
                    (ts && ts->is_number()) ? ts->as_number() : 0;
                // Python: entry.pop('timestamp') >= (timestamp or inf)
                bool fresh = timestamp && entry_ts >=
                                              static_cast<double>(*timestamp);
                entry.erase("timestamp");
                if (fresh) return entry;
            }
            if (ctx.warn)
                ctx.warn("Unable to extract the VOD associated with this "
                         "livestream");
        }

        Value access_token =
            tw_download_access_token(ctx, channel_name, "stream",
                                     "channelName");
        std::string stream_id =
            tw_str_or_num(*stream, "id").value_or(channel_name);
        if (stream_id.empty()) stream_id = channel_name;
        Value formats = tw_m3u8_formats(
            ctx, "api/channel/hls", channel_name,
            tw_str(access_token, "value").value_or(""),
            tw_str(access_token, "signature").value_or(""));
        tw_prefer_source(formats);

        const Value* second = tw_at(gql, 1);
        const Value* sq_user =
            second ? tw_path(*second, {"data", "user"}) : nullptr;
        std::optional<std::string> uploader;
        std::optional<std::string> description;
        if (sq_user && sq_user->is_object()) {
            uploader = tw_str(*sq_user, "displayName");
            const Value* settings = tw_get(*sq_user, "broadcastSettings");
            if (settings) description = tw_str(*settings, "title");
        }
        const Value* third = tw_at(gql, 2);
        std::optional<std::string> thumbnail;
        if (third) {
            const Value* preview = tw_path(
                *third, {"data", "user", "stream", "previewImageURL"});
            if (preview && preview->is_string())
                thumbnail = url_or_none(preview->as_string());
        }
        std::string title = uploader.value_or(channel_name);
        auto stream_type = tw_str(*stream, "type");
        if (stream_type && (*stream_type == "rerun" ||
                            *stream_type == "live"))
            title += " (" + *stream_type + ")";

        Value out = Value::object({});
        out.set("id", Value(stream_id));
        out.set("display_id", Value(channel_name));
        out.set("title", Value(title));
        out.set("description", tw_str_or_null(description));
        out.set("thumbnails", tw_thumbnails(thumbnail));
        out.set("uploader", tw_str_or_null(uploader));
        out.set("uploader_id", Value(channel_name));
        out.set("timestamp", tw_ll_or_null(timestamp));
        tw_set_int_or_null(out, *stream, "view_count", "viewers");
        out.set("formats", formats);
        out.set("is_live",
                Value(stream_type && *stream_type == "live"));
        return out;
    }

protected:
    int tw_page_limit() const override { return 1; }
    // _extract_entry override: url (not url_transparent) to the VOD
    // that is currently recording, for live_from_start.
    std::optional<Value> tw_extract_entry(const Value& node) const override {
        auto video_id = tw_str_or_num(node, "id");
        if (!video_id || video_id->empty()) return std::nullopt;
        auto published = tw_str(node, "publishedAt");
        auto ts = published ? unified_timestamp(*published) : std::nullopt;
        Value out = Value::object({});
        out.set("_type", Value("url"));
        out.set("ie_key", Value("TwitchVod"));
        out.set("id", Value("v" + *video_id));
        out.set("url", Value("https://www.twitch.tv/videos/" + *video_id));
        out.set("title", tw_str_or_null(tw_str(node, "title")));
        out.set("timestamp",
                Value(static_cast<double>(ts.value_or(0))));
        return out;
    }
};

// ---- TwitchClipsIE ----

class TwitchClipsIE : public TwitchBaseIE {
public:
    std::string ie_key() const override { return "TwitchClips"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:clips\.twitch\.tv/(?:embed\?.*?\bclip=|(?:[^/]+/)*)|(?:(?:www|go|m)\.)?twitch\.tv/(?:[^/]+/)?clip/)(?P<id>[^/?#&]+))RE";
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string slug = match_id(url).value_or("");
        Value ops = Value::array({Value::object({
            {"operationName", Value("ShareClipRenderStatus")},
            {"variables", Value::object({{"slug", Value(slug)}})},
        })});
        Value data = tw_download_gql(ctx, slug, ops,
                                     "Downloading clip GraphQL");
        const Value* first = tw_at(data, 0);
        const Value* clip_ptr =
            first ? tw_path(*first, {"data", "clip"}) : nullptr;
        if (!clip_ptr || !clip_ptr->is_object())
            throw ExtractorError("This clip is no longer available", true);
        const Value& clip = *clip_ptr;

        const Value* token = tw_get(clip, "playbackAccessToken");
        std::map<std::string, std::vector<std::string>> access_query;
        if (token) {
            if (auto sig = tw_str(*token, "signature"))
                access_query["sig"] = {*sig};
            if (auto val = tw_str(*token, "value"))
                access_query["token"] = {*val};
        }
        const Value* assets = tw_get(clip, "assets");
        const Value* asset_default = assets ? tw_at(*assets, 0) : nullptr;
        const Value* asset_portrait = assets ? tw_at(*assets, 1) : nullptr;

        Value formats = Value::array({});
        auto add_qualities = [&](const Value* asset, bool portrait) {
            if (!asset || !asset->is_object()) return;
            const Value* ar = tw_get(*asset, "aspectRatio");
            auto aspect = ar ? float_or_none(*ar) : std::nullopt;
            const Value* qualities = tw_get(*asset, "videoQualities");
            if (!qualities || !qualities->is_array()) return;
            for (const auto& source : qualities->as_array()) {
                auto source_url = tw_str(source, "sourceURL");
                if (!source_url || !url_or_none(*source_url)) continue;
                Value f = Value::object({});
                f.set("url", Value(update_url_query(*source_url,
                                                    access_query)));
                auto quality = tw_str(source, "quality");
                if (portrait) {
                    // join_nonempty('portrait', quality)
                    f.set("format_id",
                          Value(join_nonempty(
                              {std::optional<std::string>("portrait"),
                               quality})));
                } else if (quality) {
                    // traverse {str}: non-string quality is dropped.
                    f.set("format_id", Value(*quality));
                }
                // traverse_obj dict spec drops None values.
                const Value* qv = tw_get(source, "quality");
                if (qv) {
                    if (auto h = int_or_none(*qv))
                        f.set("height", tw_ll_or_null(h));
                }
                const Value* fr = tw_get(source, "frameRate");
                if (fr) {
                    if (auto fps = float_or_none(*fr))
                        f.set("fps", Value(*fps));
                }
                if (aspect) f.set("aspect_ratio", Value(*aspect));
                if (portrait) f.set("quality", Value(-2));
                formats.as_array().push_back(f);
            }
        };
        add_qualities(asset_default, false);
        add_qualities(asset_portrait, true);

        Value thumbnails = Value::array({});
        std::optional<std::string> thumb_default_asset;
        if (asset_default) {
            if (auto t = tw_str(*asset_default, "thumbnailURL"))
                thumb_default_asset = url_or_none(*t);
        }
        if (thumb_default_asset)
            thumbnails.as_array().push_back(Value::object({
                {"id", Value("default")},
                {"url", Value(*thumb_default_asset)},
                {"preference", Value(0)},
            }));
        if (asset_portrait) {
            if (auto t = tw_str(*asset_portrait, "thumbnailURL")) {
                if (auto u = url_or_none(*t))
                    thumbnails.as_array().push_back(Value::object({
                        {"id", Value("portrait")},
                        {"url", Value(*u)},
                        {"preference", Value(-1)},
                    }));
            }
        }
        if (auto t = tw_str(clip, "thumbnailURL")) {
            if (auto u = url_or_none(*t);
                u && u != thumb_default_asset)
                thumbnails.as_array().push_back(Value::object({
                    {"id", Value("small")},
                    {"url", Value(*u)},
                    {"preference", Value(-2)},
                }));
        }

        // old_id from the last format URL (Python indexes formats[-1]
        // unguarded; an empty format list is tolerated here).
        std::optional<std::string> old_id;
        if (!formats.as_array().empty()) {
            std::string last_url =
                tw_str(formats.as_array().back(), "url").value_or("");
            static const std::regex kOldId(R"(%7C(\d+)(?:-\d+)?.mp4)");
            std::smatch m;
            if (std::regex_search(last_url, m, kOldId)) old_id = m[1].str();
        }

        Value out = Value::object({});
        out.set("id", Value(tw_str_or_num(clip, "id").value_or(slug)));
        if (old_id)
            out.set("_old_archive_ids",
                    Value::array({Value("twitchclips " + *old_id)}));
        out.set("display_id", Value(slug));
        out.set("formats", formats);
        out.set("thumbnails", thumbnails);
        // traverse_obj dict spec: None / empty-list values are dropped.
        if (auto s = tw_str(clip, "title")) out.set("title", Value(*s));
        tw_set_int_or_null(out, clip, "duration", "durationSeconds");
        if (out.find("duration")->is_null()) out.erase("duration");
        tw_set_int_or_null(out, clip, "view_count", "viewCount");
        if (out.find("view_count")->is_null()) out.erase("view_count");
        if (auto created = tw_str(clip, "createdAt")) {
            if (auto ts = parse_iso8601(*created))
                out.set("timestamp", tw_ll_or_null(ts));
        }
        const Value* broadcaster = tw_get(clip, "broadcaster");
        if (broadcaster && broadcaster->is_object()) {
            if (auto s = tw_str(*broadcaster, "displayName");
                s && !s->empty()) {
                out.set("creators", Value::array({Value(*s)}));
                out.set("channel", Value(*s));
            }
            if (auto s = tw_str(*broadcaster, "id"))
                out.set("channel_id", Value(*s));
            const Value* followers = tw_get(*broadcaster, "followers");
            if (followers) {
                const Value* total = tw_get(*followers, "totalCount");
                if (total) {
                    if (auto n = int_or_none(*total))
                        out.set("channel_follower_count",
                                tw_ll_or_null(n));
                }
            }
            const Value* partner = tw_get(*broadcaster, "isPartner");
            if (partner && partner->is_bool())
                out.set("channel_is_verified", Value(partner->as_bool()));
        }
        const Value* curator = tw_get(clip, "curator");
        if (curator && curator->is_object()) {
            if (auto s = tw_str(*curator, "displayName"))
                out.set("uploader", Value(*s));
            if (auto s = tw_str(*curator, "id"))
                out.set("uploader_id", Value(*s));
        }
        const Value* game = tw_get(clip, "game");
        if (game && game->is_object()) {
            if (auto s = tw_str(*game, "displayName"); s && !s->empty())
                out.set("categories", Value::array({Value(*s)}));
        }
        return out;
    }
};


// Python suitable() overrides (see declarations above).
inline bool TwitchVideosIE::suitable(const std::string& url) const {
    return !TwitchVideosClipsIE().suitable(url) &&
           !TwitchVideosCollectionsIE().suitable(url) &&
           InfoExtractor::suitable(url);
}
inline bool TwitchStreamIE::suitable(const std::string& url) const {
    return !TwitchVodIE().suitable(url) &&
           !TwitchCollectionIE().suitable(url) &&
           !TwitchVideosIE().suitable(url) &&
           !TwitchVideosClipsIE().suitable(url) &&
           !TwitchVideosCollectionsIE().suitable(url) &&
           !TwitchClipsIE().suitable(url) &&
           InfoExtractor::suitable(url);
}

// ---- openrec.py: OpenRecBaseIE / OpenRecIE / OpenRecCaptureIE /
// OpenRecMovieIE / OpenRecPlaylistIE / OpenRecChannelIE /
// OpenRecChannelSearchIE (IE_NAMEs: mellowfan, mellowfan:capture,
// mellowfan:movie, mellowfan:playlist, mellowfan:channel,
// mellowfan:channel:search) ----
//
// Draft for extractors_group30.cpp: paste inside
// namespace ytdlp { namespace { ... } } (the registration helper at the
// bottom goes outside the anonymous namespace). Self-contained apart
// from the public headers: extractor_base.hpp, extractor_common.hpp,
// extractor_net.hpp, infodict.hpp, traversal.hpp, utils_date.hpp,
// utils_errors.hpp, utils_html.hpp, utils_misc.hpp, utils_parse.hpp,
// utils_url.hpp. All local helpers are orec_-prefixed so they cannot
// collide with the group30 file's shared helpers.
//
// Deviations from Python (also noted inline):
//  - Login is not ported: _perform_login (netrc email/password POST to
//    /apiv5/email/login) and _real_initialize (api headers harvested
//    from access-token/random/token/uuid cookies) have no counterpart
//    in the injected-fetcher port (no cookie store, no credential
//    flow). No credential-like constant exists upstream to placeholder.
//    _call_api therefore sends no auth headers, and gated content
//    (premium/subscription/PPV) always hits the login-required path
//    unless ignore_no_formats_error / wait_for_video is set, in which
//    case extraction continues with whatever the anonymous API gave.
//  - _call_api uses expected_status=401 upstream: a 401 body is still
//    parsed and the caller proceeds (login-required check, playlist
//    webpage fallback). The fetcher reports failure without a status,
//    so any _call_api failure is treated like that 401 body (empty
//    object). This masks genuine API/network errors on those two
//    endpoints, but keeps the anonymous main paths working.
//  - expected_status=404 on the live webpage is likewise unavailable:
//    a 404 body cannot be parsed, so the movieStore.notFound branch is
//    only reachable when the page is served with a success status.
//  - raise_login_required's login hint suffix is dropped (no netrc
//    method is known); the ignore_no_formats_error / wait_for_video
//    warning-and-continue behaviour is kept via ctx.params.
//  - Lazy generators / InAdvancePagedList are materialised eagerly
//    (channel, channel search, chat pagination), with a page cap as a
//    runaway guard where upstream loops until an empty page.
//  - OpenRecPlaylistIE._entries upstream traverses to the entry *ids*
//    and then subscripts them as dicts (movie['movie']['id']), which
//    raises TypeError for any non-empty authenticated playlist. The
//    port implements the intended object iteration instead; entries
//    without a usable id are skipped (upstream would have produced a
//    .../None URL in the paths that do not crash).
//  - Empty traverse lists (tags/cast/categories) are dropped rather
//    than emitted as [], following the group28 convention.
//  - The upcoming-stream message formats the start time in UTC;
//    upstream uses the local timezone.
//  - Chat subtitle JSON is pretty-printed like
//    json.dumps(indent=2, ensure_ascii=False), except that integral
//    floats lose their ".0" (Value does not distinguish int/float).


// ---- small local helpers (orec_ prefix) ----

const Value* orec_jget(const Value& v, const std::string& key) {
    return v.is_object() ? v.find(key) : nullptr;
}
std::optional<std::string> orec_jstr(const Value& v, const std::string& key) {
    const Value* f = orec_jget(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
Value orec_str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
Value orec_ll_or_null(const std::optional<long long>& v) {
    return v ? Value(static_cast<double>(*v)) : Value();
}
// Python: traverse {clean_html}, filter -- cleaned, non-empty, or nullopt.
// clean_html on a non-string raises upstream and traverse drops it.
std::optional<std::string> orec_clean(const Value* v) {
    if (!v || !v->is_string()) return std::nullopt;
    auto c = clean_html(v->as_string());
    if (!c || c->empty()) return std::nullopt;
    return c;
}
std::optional<std::string> orec_clean_str(const std::optional<std::string>& s) {
    if (!s) return std::nullopt;
    auto c = clean_html(*s);
    if (!c || c->empty()) return std::nullopt;
    return c;
}
// Python: get_param(name) truthiness.
bool orec_param_truthy(ExtractContext& ctx, const std::string& name) {
    const Value* v = ctx.params.find(name);
    return v && v->truthy();
}
// Python: raise_login_required / raise_no_formats(expected=True) are
// downgraded to a warning when either param is set.
bool orec_ignore_no_formats(ExtractContext& ctx) {
    return orec_param_truthy(ctx, "ignore_no_formats_error") ||
           orec_param_truthy(ctx, "wait_for_video");
}
// Python traverse ellipsis: array elements, or dict values.
std::vector<Value> orec_ellipsis(const Value* v) {
    std::vector<Value> out;
    if (!v) return out;
    if (v->is_array()) {
        for (const auto& e : v->as_array()) out.push_back(e);
    } else if (v->is_object()) {
        for (const auto& kv : v->as_object()) out.push_back(kv.second);
    }
    return out;
}
// data.items of an apiv5 response, as a list of values (usually dicts).
std::vector<Value> orec_api_items(const Value& resp) {
    const Value* data = orec_jget(resp, "data");
    if (!data) return {};
    return orec_ellipsis(orec_jget(*data, "items"));
}
// traverse (..., key, {bool}, any) over a list of dicts, `or False`.
bool orec_any_bool(const std::vector<Value>& items, const std::string& key) {
    for (const auto& item : items) {
        const Value* f = orec_jget(item, key);
        if (f && f->is_bool() && f->as_bool()) return true;
    }
    return false;
}
std::string orec_format_ts(long long ts, const char* suffix) {
    DateTime dt = DateTime::from_unix(ts);
    char buf[64];
    std::snprintf(buf, sizeof buf, "%04d-%02d-%02dT%02d:%02d:%02d%s", dt.year,
                  dt.month, dt.day, dt.hour, dt.minute, dt.second, suffix);
    return buf;
}
// json.dumps(obj, indent=2, ensure_ascii=False).
void orec_json_pretty_into(const Value& v, std::string& out, int depth) {
    std::string pad(static_cast<size_t>(depth) * 2, ' ');
    std::string pad2(static_cast<size_t>(depth + 1) * 2, ' ');
    if (v.is_array() && !v.as_array().empty()) {
        out += "[\n";
        bool first = true;
        for (const auto& e : v.as_array()) {
            if (!first) out += ",\n";
            first = false;
            out += pad2;
            orec_json_pretty_into(e, out, depth + 1);
        }
        out += "\n" + pad + "]";
    } else if (v.is_object() && !v.as_object().empty()) {
        out += "{\n";
        bool first = true;
        for (const auto& kv : v.as_object()) {
            if (!first) out += ",\n";
            first = false;
            out += pad2 + json_escape(kv.first) + ": ";
            orec_json_pretty_into(kv.second, out, depth + 1);
        }
        out += "\n" + pad + "}";
    } else {
        out += v.dump();  // scalar, or [] / {} (Python keeps them inline)
    }
}
std::string orec_json_pretty(const Value& v) {
    std::string out;
    orec_json_pretty_into(v, out, 0);
    return out;
}
// xml.etree.ElementTree escaping: text escapes & < >, attribute values
// additionally escape the quote and whitespace control characters.
std::string orec_xml_escape(const std::string& s, bool attr) {
    std::string out;
    for (char c : s) {
        switch (c) {
            case '&': out += "&amp;"; break;
            case '<': out += "&lt;"; break;
            case '>': out += "&gt;"; break;
            case '"': out += attr ? "&quot;" : "\""; break;
            case '\n': out += attr ? "&#10;" : "\n"; break;
            case '\r': out += attr ? "&#13;" : "\r"; break;
            case '\t': out += attr ? "&#09;" : "\t"; break;
            default: out += c; break;
        }
    }
    return out;
}

class OpenRecBaseIE : public InfoExtractor {
protected:
    // Python: _API_BASE / _BASE_URL / _PUBLIC_API_BASE / _HEADERS.
    static constexpr const char* kApiBase = "https://apiv5.mellow-fan.com/api/v5";
    static constexpr const char* kBaseUrl = "https://www.mellow-fan.com";
    static constexpr const char* kPublicApiBase =
        "https://public.mellow-fan.com/external/api/v5";
    static std::map<std::string, std::string> orec_headers() {
        return {{"Referer", std::string(kBaseUrl) + "/"}};
    }
    static Value orec_http_headers() {
        return Value::object({{"Referer", Value(std::string(kBaseUrl) + "/")}});
    }

    // Python: _extract_pagestore. The encoded form's (?P=q) backreference
    // is not supported by PyRegex, so one pattern per quote character is
    // used; together they are equivalent.
    Value orec_extract_pagestore(ExtractContext& ctx, const std::string& webpage,
                                 const std::string& video_id) {
        SearchOpts o;
        o.fatal = false;
        o.warn = [](const std::string&) {};  // Python: default=None, no warning
        auto store = ctx.search_group(
            {R"RE(window\.pageStore\s*=\s*JSON\.parse\s*\(\s*decodeURIComponent\s*\(\s*"(?P<json>.*?)"\s*\)\s*\))RE",
             R"RE(window\.pageStore\s*=\s*JSON\.parse\s*\(\s*decodeURIComponent\s*\(\s*'(?P<json>.*?)'\s*\)\s*\))RE"},
            webpage, "encoded window pagestore", "json", o);
        if (store) {
            auto parsed = parse_json_ie(
                *store, video_id,
                [](const std::string& s) { return url_unquote(s); }, true, "",
                false, ctx.warn);
            if (!parsed) throw ExtractorError("Unable to parse window pagestore");
            return *parsed;
        }
        return search_json(R"(window\.pageStore\s*=)", webpage, "window pagestore",
                           video_id, "", R"({(?s:.+)})", true, std::nullopt,
                           nullptr, ctx.warn);
    }

    // Python: _call_api (expected_status=401, api headers from cookies).
    // Deviation: no auth headers; any fetch failure yields an empty
    // object, like parsing a 401 body with no data.items.
    Value orec_call_api(ExtractContext& ctx, const std::string& path,
                        const std::string& item_id) {
        auto resp = ctx.json(std::string(kApiBase) + "/" + path, item_id, false,
                             std::nullopt, {}, {});
        return resp ? *resp : Value::object({});
    }

    struct OrecMetadata {
        Value info;      // page_store v8.movie ({} when absent)
        Value detail;    // movies/{id}/detail response
        Value metadata;  // the info-dict fragment
    };

    // Python: _parse_openrec_metadata.
    OrecMetadata orec_parse_metadata(ExtractContext& ctx, const Value& page_store,
                                     const std::string& video_id) {
        Value info = Value::object({});
        if (const Value* v8 = orec_jget(page_store, "v8")) {
            if (const Value* movie = orec_jget(*v8, "movie");
                movie && movie->is_object())
                info = *movie;
        }

        // targetMembers ..., type, {str}, filter, any: first truthy type.
        std::optional<std::string> target_members;
        for (const auto& member : orec_ellipsis(orec_jget(info, "targetMembers"))) {
            if (auto t = orec_jstr(member, "type"); t && !t->empty()) {
                target_members = t;
                break;
            }
        }
        bool needs_subscription = target_members && *target_members == "subscription";
        bool needs_auth = target_members && *target_members == "ppv";

        Value me = orec_call_api(ctx, "users/me", video_id);
        bool needs_premium = false;
        if (auto pt = orec_jstr(info, "publicType"))
            needs_premium = *pt == "premium";
        bool is_premium = orec_any_bool(orec_api_items(me), "is_premium");

        Value detail = orec_call_api(ctx, "movies/" + video_id + "/detail", video_id);
        auto detail_items = orec_api_items(detail);
        bool is_member = false;
        bool has_ppv = false;
        for (const auto& item : detail_items) {
            if (const Value* membership = orec_jget(item, "membership")) {
                const Value* active = orec_jget(*membership, "is_active");
                if (active && active->is_bool() && active->as_bool())
                    is_member = true;
            }
            // ppv_ticket_products ..., {dict}, any
            for (const auto& product :
                 orec_ellipsis(orec_jget(item, "ppv_ticket_products"))) {
                if (product.is_object() && product.truthy()) has_ppv = true;
            }
        }

        std::optional<std::string> need;
        if (needs_premium && !is_premium)
            need = "premium membership";
        else if (needs_subscription && !is_member)
            need = "channel subscription";
        else if (needs_auth && !has_ppv)
            need = "PPV purchase";
        if (need) {
            // Python: raise_login_required(..., metadata_available=True).
            std::string msg = "This content requires a " + *need;
            if (orec_ignore_no_formats(ctx)) {
                if (ctx.warn) ctx.warn(msg);
            } else {
                throw ExtractorError(msg, true);
            }
        }

        Value metadata = Value::object({});
        metadata.set("id", Value(video_id));
        auto avail = availability(std::nullopt, needs_premium, needs_subscription,
                                  needs_auth, std::nullopt);
        metadata.set("availability", Value(avail ? *avail : "public"));
        metadata.set("http_headers", orec_http_headers());
        // movieStore.tags ..., {clean_html}, filter, all, filter
        Value tags = Value::array({});
        if (const Value* store = orec_jget(page_store, "movieStore")) {
            for (const auto& tag : orec_ellipsis(orec_jget(*store, "tags"))) {
                if (auto t = orec_clean(&tag)) tags.as_array().push_back(Value(*t));
            }
        }
        if (!tags.as_array().empty()) metadata.set("tags", tags);
        // traverse_obj(info, {...}): None / empty-list values are dropped.
        if (auto t = orec_clean(orec_jget(info, "title")))
            metadata.set("title", Value(*t));
        Value cast = Value::array({});
        for (const auto& c : orec_ellipsis(orec_jget(info, "casts"))) {
            if (auto name = orec_clean(orec_jget(c, "name")))
                cast.as_array().push_back(Value(*name));
        }
        if (!cast.as_array().empty()) metadata.set("cast", cast);
        if (const Value* game = orec_jget(info, "game")) {
            if (auto cat = orec_clean(orec_jget(*game, "title")))
                metadata.set("categories", Value::array({Value(*cat)}));
        }
        if (auto d = orec_clean(orec_jget(info, "introduction")))
            metadata.set("description", Value(*d));
        if (const Value* play_time = orec_jget(info, "playTime")) {
            if (const Value* v = orec_jget(*play_time, "value")) {
                if (auto dur = int_or_none(*v, 1000))
                    metadata.set("duration", orec_ll_or_null(dur));
            }
        }
        // (lThumbnailUrl, thumbnailUrl), {url_or_none}, any
        for (const char* key : {"lThumbnailUrl", "thumbnailUrl"}) {
            auto raw = orec_jstr(info, key);
            if (raw) {
                if (auto thumb = url_or_none(*raw)) {
                    metadata.set("thumbnail", Value(*thumb));
                    break;
                }
            }
        }
        if (const Value* started = orec_jget(info, "startedAt")) {
            if (const Value* v = orec_jget(*started, "time")) {
                if (auto ts = int_or_none(*v, 1000))
                    metadata.set("timestamp", orec_ll_or_null(ts));
            }
        }
        if (const Value* v = orec_jget(info, "totalViews")) {
            if (auto views = int_or_none(*v))
                metadata.set("view_count", orec_ll_or_null(views));
        }
        // channel.user traverse
        const Value* channel = orec_jget(info, "channel");
        const Value* user = channel ? orec_jget(*channel, "user") : nullptr;
        if (user) {
            if (const Value* v = orec_jget(*user, "followers")) {
                if (auto n = int_or_none(*v))
                    metadata.set("channel_follower_count", orec_ll_or_null(n));
            }
            if (const Value* v = orec_jget(*user, "id")) {
                if (auto s = str_or_none(*v))
                    metadata.set("channel_id", Value(*s));
            }
            if (auto name = orec_clean(orec_jget(*user, "name")))
                metadata.set("channel", Value(*name));
            if (const Value* v = orec_jget(*user, "isOfficial");
                v && v->is_bool())
                metadata.set("channel_is_verified", Value(v->as_bool()));
        }
        return {info, detail, metadata};
    }

    // Python: _extract_m3u8_formats(url, video_id, 'mp4', headers=_HEADERS).
    // ctx.m3u8_formats cannot carry headers, so the free function is used.
    // ignore_no_formats_error makes the manifest fetch non-fatal upstream.
    std::vector<Value> orec_m3u8_formats(ExtractContext& ctx,
                                         const std::string& m3u8_url,
                                         const std::string& video_id) {
        M3u8Opts o;
        o.ext = std::string("mp4");
        o.fatal = !orec_param_truthy(ctx, "ignore_no_formats_error");
        return extract_m3u8_formats(ctx.fetch, m3u8_url, video_id, o, std::nullopt,
                                    std::nullopt, orec_headers(), {}, ctx.warn);
    }
    // Append formats for each usable URL in `urls`, in order.
    void orec_extend_m3u8(ExtractContext& ctx, Value& formats,
                          const std::vector<std::string>& urls,
                          const std::string& video_id, bool is_dvr = false) {
        for (const auto& m3u8_url : urls) {
            for (auto& fmt : orec_m3u8_formats(ctx, m3u8_url, video_id)) {
                if (is_dvr) {
                    Value opts = Value::object({});
                    if (const Value* cur = fmt.find("downloader_options");
                        cur && cur->is_object())
                        opts = *cur;
                    opts.set("ffmpeg_args",
                             Value::array({Value("-live_start_index"), Value("0")}));
                    fmt.set("downloader_options", opts);
                    fmt.set("is_from_start", Value(true));
                }
                formats.as_array().push_back(fmt);
            }
        }
    }
    // detail data.items ... (sources...) (keys...), {url_or_none}
    static std::vector<std::string> orec_detail_media_urls(
        const Value& detail, const std::vector<std::string>& sources,
        const std::vector<std::string>& keys) {
        std::vector<std::string> urls;
        for (const auto& item : orec_api_items(detail)) {
            for (const auto& source : sources) {
                const Value* media = orec_jget(item, source);
                if (!media) continue;
                for (const auto& key : keys) {
                    if (auto raw = orec_jstr(*media, key)) {
                        if (auto u = url_or_none(*raw)) urls.push_back(*u);
                    }
                }
            }
        }
        return urls;
    }
};

class OpenRecIE : public OpenRecBaseIE {
public:
    std::string ie_key() const override { return "mellowfan"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?(?:mellow-fan\.com|openrec\.tv)/(?:m/)?live/(?P<id>[^/?#]+))";
    }

    // Python: _json2xml (chat JSON -> niconico-style XML packet).
    static std::string orec_json2xml(const Value& subs, long long started_at) {
        auto posted_of = [](const Value& s) -> std::optional<long long> {
            auto raw = orec_jstr(s, "posted_at");
            return raw ? parse_iso8601(*raw) : std::nullopt;
        };
        // total counts every sub (including filtered-out ones), keyed by
        // posted_at; order counts only the emitted ones.
        std::map<std::optional<long long>, long long> total, order;
        std::vector<Value> all = orec_ellipsis(&subs);
        for (const auto& s : all) total[posted_of(s)] += 1;

        std::string out = "<?xml version='1.0' encoding='utf-8'?>\n<packet";
        long long i = 0;
        bool any_chat = false;
        for (const auto& s : all) {
            // filter_valid: clean_html(message) and not stamp. A missing
            // message/stamp key raises in the upstream lambda and the
            // item is dropped by traverse.
            const Value* message = orec_jget(s, "message");
            const Value* stamp = orec_jget(s, "stamp");
            auto text = orec_clean(message);
            if (!text || !stamp || stamp->truthy()) continue;
            ++i;
            auto posted_at = posted_of(s);
            double offset = 1.0;
            if (total[posted_at] != 0)
                offset = static_cast<double>(order[posted_at]) /
                             static_cast<double>(total[posted_at]) +
                         1;
            order[posted_at] += 1;
            std::optional<long long> vpos;
            if (posted_at) {
                vpos = int_or_none(
                    Value((static_cast<double>(*posted_at - started_at) + offset) *
                          100));
            }
            // filter_dict({**user traverse, no, vpos, date}): None values
            // (and an empty nickname, via filter) are dropped, order kept.
            std::vector<std::pair<std::string, std::string>> attrs;
            const Value* user = orec_jget(s, "user");
            if (user) {
                if (const Value* p = orec_jget(*user, "is_premium");
                    p && p->is_bool())
                    attrs.emplace_back("premium", p->as_bool() ? "1" : "0");
                if (const Value* id = orec_jget(*user, "id")) {
                    if (auto uid = str_or_none(*id))
                        attrs.emplace_back("user_id", *uid);
                }
                if (auto name = orec_jstr(*user, "nickname");
                    name && !name->empty())
                    attrs.emplace_back("name", *name);
            }
            attrs.emplace_back("no", std::to_string(i));
            if (vpos) attrs.emplace_back("vpos", std::to_string(*vpos));
            if (posted_at) attrs.emplace_back("date", std::to_string(*posted_at));

            if (!any_chat) {
                out += ">\n";
                any_chat = true;
            }
            out += "  <chat";
            for (const auto& [k, v] : attrs)
                out += " " + k + "=\"" + orec_xml_escape(v, true) + "\"";
            out += ">" + orec_xml_escape(*text, false) + "</chat>\n";
        }
        out += any_chat ? "</packet>" : " />";
        return out;
    }

    // Python: _get_subtitles (chat log as json + xml "subtitles").
    Value orec_get_subtitles(ExtractContext& ctx, long long duration,
                             long long started_at, const std::string& video_id) {
        long long ended_at = started_at + duration;
        long long timestamp = started_at;
        Value subs = Value::array({});
        // Upstream loops until an empty page or past the end (sleeping
        // 0.1s between pages; the sleep is dropped). The cap only guards
        // against a page source that never advances.
        for (int page = 1; page <= 10000; ++page) {
            // from_created_at is JST (+09:00), strftime %Y-%m-%dT%H:%M:%S%z.
            std::string created_at = orec_format_ts(timestamp + 9 * 3600, "+0900");
            auto chats = ctx.json(
                std::string(kPublicApiBase) + "/movies/" + video_id + "/chats",
                video_id, true, std::nullopt,
                {{"from_created_at", created_at},
                 {"is_including_system_message", "true"}},
                {});
            if (!chats) throw ExtractorError("Unable to download chats");
            if (!chats->truthy()) break;
            std::vector<Value> page_chats = orec_ellipsis(&*chats);
            for (const auto& chat : page_chats) subs.as_array().push_back(chat);
            if (page_chats.empty()) break;
            auto last_raw = orec_jstr(page_chats.back(), "posted_at");
            auto last_posted_at =
                last_raw ? parse_iso8601(*last_raw) : std::nullopt;
            if (!last_posted_at)
                throw ExtractorError("Unable to extract chat posted_at");
            if (ended_at < *last_posted_at) break;
            timestamp = *last_posted_at + 1;
        }
        Value entries = Value::array({
            Value::object({{"data", Value(orec_json_pretty(subs))},
                           {"ext", Value("json")}}),
            Value::object({{"data", Value(orec_json2xml(subs, started_at))},
                           {"ext", Value("xml")}}),
        });
        return Value::object({{"chats", entries}});
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        // Python: _download_webpage(url, video_id, expected_status=404).
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value page_store = orec_extract_pagestore(ctx, *webpage, video_id);
        if (const Value* store = orec_jget(page_store, "movieStore")) {
            const Value* not_found = orec_jget(*store, "notFound");
            if (not_found && not_found->is_bool() && not_found->as_bool())
                throw ExtractorError("This video in no longer available", true);
        }

        OrecMetadata parsed = orec_parse_metadata(ctx, page_store, video_id);
        const Value& info = parsed.info;
        std::optional<std::string> live_status;
        if (auto status = orec_jstr(info, "onAirStatus")) {
            if (*status == "ARCHIVE")
                live_status = "was_live";
            else if (*status == "COMING_UP")
                live_status = "is_upcoming";
            else if (*status == "LIVE_STREAMING")
                live_status = "is_live";
            else if (*status == "UPLOADED")
                live_status = "not_live";
        }
        std::optional<long long> release_timestamp;
        if (const Value* store = orec_jget(page_store, "movieStore")) {
            if (auto raw = orec_jstr(*store, "willStartAt"))
                release_timestamp = parse_iso8601(*raw);
        }
        if (live_status && *live_status == "is_upcoming") {
            std::string msg;
            if (release_timestamp) {
                // Deviation: UTC instead of the local timezone.
                std::string start = orec_format_ts(*release_timestamp, " UTC");
                start[10] = ' ';
                msg = "This livestream is scheduled to start at " + start;
            } else {
                msg = "This livestream has not yet started";
            }
            // Python: raise_no_formats(msg, expected=True), then a bare
            // metadata dict when the error is ignored.
            if (!orec_ignore_no_formats(ctx)) throw ExtractorError(msg, true);
            if (ctx.warn) ctx.warn(msg);
            return Value::object({
                {"id", Value(video_id)},
                {"live_status", Value(*live_status)},
                {"release_timestamp", orec_ll_or_null(release_timestamp)},
            });
        }

        // Python: metadata['duration'] / metadata['timestamp'] (KeyError
        // when absent).
        const Value* duration_v = parsed.metadata.find("duration");
        const Value* timestamp_v = parsed.metadata.find("timestamp");
        if (!duration_v || !duration_v->is_number() || !timestamp_v ||
            !timestamp_v->is_number())
            throw ExtractorError("Unable to extract duration/timestamp");
        long long duration = static_cast<long long>(duration_v->as_number());
        long long started_at = static_cast<long long>(timestamp_v->as_number());

        Value chapters = Value::array({});
        for (const auto& chapter : orec_ellipsis(orec_jget(info, "chapters"))) {
            const Value* chapter_at = orec_jget(chapter, "chapterAt");
            const Value* time_v = chapter_at ? orec_jget(*chapter_at, "time")
                                             : nullptr;
            // Filter: int_or_none(chapterAt.time) must be truthy.
            if (!time_v || !int_or_none(*time_v) || *int_or_none(*time_v) == 0)
                continue;
            auto at = int_or_none(*time_v, 1000);
            if (!at) continue;
            chapters.as_array().push_back(Value::object({
                {"start_time", Value(static_cast<double>(*at - started_at))},
                {"title", orec_str_or_null(orec_clean(orec_jget(chapter, "title")))},
            }));
        }

        Value formats = Value::array({});
        bool is_dvr = live_status && *live_status == "is_live" &&
                      orec_param_truthy(ctx, "live_from_start");
        auto media_urls = orec_detail_media_urls(
            parsed.detail, {"media", "subs_trial_media"},
            is_dvr ? std::vector<std::string>{"url_dvr", "url_dvr_audio"}
                   : std::vector<std::string>{"url", "url_audio"});
        orec_extend_m3u8(ctx, formats, media_urls, video_id, is_dvr);

        std::optional<long long> comment_count;
        if (const Value* store = orec_jget(page_store, "commentStore")) {
            if (const Value* v = orec_jget(*store, "commentCount"))
                comment_count = int_or_none(*v);
        }
        // Python: extract_subtitles -- only writesubtitles/listsubtitles.
        Value subtitles = Value::object({});
        if (orec_param_truthy(ctx, "writesubtitles") ||
            orec_param_truthy(ctx, "listsubtitles"))
            subtitles = orec_get_subtitles(ctx, duration, started_at, video_id);

        Value out = Value::object({});
        out.set("chapters",
                chapters.as_array().empty() ? Value() : chapters);
        out.set("comment_count", orec_ll_or_null(comment_count));
        out.set("formats", formats);
        out.set("live_status", orec_str_or_null(live_status));
        out.set("release_timestamp", orec_ll_or_null(release_timestamp));
        out.set("subtitles", subtitles);
        for (const auto& [k, v] : parsed.metadata.as_object()) out.set(k, v);
        return out;
    }
};

class OpenRecCaptureIE : public OpenRecBaseIE {
public:
    std::string ie_key() const override { return "mellowfan:capture"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?(?:mellow-fan\.com|openrec\.tv)/(?:m/)?capture/(?P<id>[^/?#]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value page_store = orec_extract_pagestore(ctx, *webpage, video_id);

        const Value* capture = orec_jget(page_store, "capture");
        if (!capture || !capture->is_object())
            throw ExtractorError("Unable to extract capture data");
        std::optional<std::string> m3u8_url;
        if (auto raw = orec_jstr(*capture, "source")) m3u8_url = url_or_none(*raw);
        if (!m3u8_url)
            throw ExtractorError("Failed to obtain m3u8 URL", false, "",
                                 video_id);
        Value formats = Value::array({});
        orec_extend_m3u8(ctx, formats, {*m3u8_url}, video_id);

        Value out = Value::object({});
        out.set("id", Value(video_id));
        out.set("formats", formats);
        out.set("http_headers", orec_http_headers());
        const Value* movie = orec_jget(page_store, "movie");
        const Value* channel = movie ? orec_jget(*movie, "channel") : nullptr;
        if (channel) {
            if (auto name = orec_clean(orec_jget(*channel, "name")))
                out.set("channel", Value(*name));
            // {str}: type check only, an empty string is kept.
            if (auto id = orec_jstr(*channel, "id"))
                out.set("channel_id", Value(*id));
        }
        if (auto title = orec_clean(orec_jget(*capture, "title")))
            out.set("title", Value(*title));
        // duration: int_or_none(endTime) - int_or_none(startTime); a
        // missing side raises in the upstream lambda and is dropped.
        const Value* end_v = orec_jget(*capture, "endTime");
        const Value* start_v = orec_jget(*capture, "startTime");
        if (end_v && start_v) {
            auto end = int_or_none(*end_v);
            auto start = int_or_none(*start_v);
            if (end && start)
                out.set("duration", Value(static_cast<double>(*end - *start)));
        }
        if (auto raw = orec_jstr(*capture, "thumbnailUrl")) {
            if (auto thumb = url_or_none(*raw)) out.set("thumbnail", Value(*thumb));
        }
        if (auto raw = orec_jstr(*capture, "publishedAt")) {
            if (auto ts = parse_iso8601(*raw))
                out.set("timestamp", orec_ll_or_null(ts));
        }
        return out;
    }
};

class OpenRecMovieIE : public OpenRecBaseIE {
public:
    std::string ie_key() const override { return "mellowfan:movie"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?(?:mellow-fan\.com|openrec\.tv)/(?:m/)?movie/(?P<id>[^/?#]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, video_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value page_store = orec_extract_pagestore(ctx, *webpage, video_id);
        OrecMetadata parsed = orec_parse_metadata(ctx, page_store, video_id);

        Value formats = Value::array({});
        // Unlike the live extractor, subs_trial_media is not consulted.
        orec_extend_m3u8(
            ctx, formats,
            orec_detail_media_urls(parsed.detail, {"media"}, {"url", "url_audio"}),
            video_id);

        Value out = Value::object({});
        out.set("formats", formats);
        for (const auto& [k, v] : parsed.metadata.as_object()) out.set(k, v);
        return out;
    }
};

class OpenRecPlaylistIE : public OpenRecBaseIE {
public:
    std::string ie_key() const override { return "mellowfan:playlist"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?(?:mellow-fan\.com|openrec\.tv)/(?:m/)?user/[^/?#]+/playlist/(?P<id>[^/?#]+))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        Value me = orec_call_api(ctx, "users/me/playlists/" + playlist_id,
                                 playlist_id);
        // data.items ..., {dict}, any: first non-empty dict.
        std::optional<Value> items;
        for (const auto& item : orec_api_items(me)) {
            if (item.is_object() && item.truthy()) {
                items = item;
                break;
            }
        }
        if (items) {
            Value entries = Value::array({});
            // Deviation: upstream _entries traverses to the ids and then
            // subscripts them as dicts (TypeError); this is the intended
            // iteration over the playlist objects.
            for (const auto& entry :
                 orec_ellipsis(orec_jget(*items, "playlist_movies"))) {
                const Value* movie = orec_jget(entry, "movie");
                if (!movie) continue;
                const Value* id_v = orec_jget(*movie, "id");
                auto movie_id = id_v ? str_or_none(*id_v) : std::nullopt;
                if (!movie_id || movie_id->empty()) continue;
                const Value* live_v = orec_jget(*movie, "is_live");
                bool is_live = live_v && live_v->is_bool() && live_v->as_bool();
                entries.as_array().push_back(url_result(
                    std::string(kBaseUrl) + (is_live ? "/live/" : "/movie/") +
                        *movie_id,
                    std::string(is_live ? "mellowfan" : "mellowfan:movie")));
            }
            for (const auto& entry :
                 orec_ellipsis(orec_jget(*items, "playlist_captures"))) {
                const Value* relation = orec_jget(entry, "capture_relation");
                const Value* capture =
                    relation ? orec_jget(*relation, "capture") : nullptr;
                if (!capture) continue;
                const Value* id_v = orec_jget(*capture, "id");
                auto capture_id = id_v ? str_or_none(*id_v) : std::nullopt;
                if (!capture_id || capture_id->empty()) continue;
                entries.as_array().push_back(url_result(
                    std::string(kBaseUrl) + "/capture/" + *capture_id,
                    std::string("mellowfan:capture")));
            }
            return playlist_result(
                entries, playlist_id,
                orec_clean(orec_jget(*items, "title")));
        }

        auto webpage = ctx.webpage(url, playlist_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        // find_element(cls='sc-1ak77bz-10'), {clean_html}, filter
        std::optional<std::string> playlist_title;
        auto title_el = find_element(std::nullopt, std::nullopt,
                                     std::string("sc-1ak77bz-10"), std::nullopt,
                                     std::nullopt)(Value(*webpage));
        if (title_el && title_el->is_string())
            playlist_title = orec_clean_str(title_el->as_string());
        // find_elements(cls='sc-vc0xhn-0') ..., find_element(
        // cls='sc-1ddd11y-0', html=True), extract_attributes, href, {str}
        std::vector<std::string> matches;
        auto containers = find_elements(std::nullopt, std::string("sc-vc0xhn-0"),
                                        std::nullopt, std::nullopt)(Value(*webpage));
        if (containers && containers->is_array()) {
            for (const auto& container : containers->as_array()) {
                if (!container.is_string()) continue;
                auto inner = find_element(std::nullopt, std::nullopt,
                                          std::string("sc-1ddd11y-0"),
                                          std::nullopt, std::nullopt,
                                          true)(container);
                if (!inner || !inner->is_string()) continue;
                Value attrs = extract_attributes(inner->as_string());
                auto href = orec_jstr(attrs, "href");
                if (!href) continue;
                // playlist_from_matches getter=urljoin(f'{_BASE_URL}/')
                auto joined = urljoin(std::string(kBaseUrl) + "/", *href);
                if (joined) matches.push_back(*joined);
            }
        }
        return playlist_from_matches(matches, playlist_id, playlist_title);
    }
};

class OpenRecChannelIE : public OpenRecBaseIE {
public:
    std::string ie_key() const override { return "mellowfan:channel"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?(?:mellow-fan\.com|openrec\.tv)/(?:m/)?user/(?P<id>[^/?#]+)$)";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string channel_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, channel_id);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value page_store = orec_extract_pagestore(ctx, *webpage, channel_id);

        const Value* state = orec_jget(page_store, "state");
        const Value* channel = state ? orec_jget(*state, "_channel") : nullptr;
        std::optional<long long> movie_count;
        std::optional<std::string> title;
        if (channel && channel->is_object()) {
            if (const Value* v = orec_jget(*channel, "movieCount"))
                movie_count = int_or_none(*v);
            if (const Value* user = orec_jget(*channel, "user"))
                title = orec_clean(orec_jget(*user, "name"));
        }
        // Python: math.ceil(movie_count / 40) (TypeError when missing).
        if (!movie_count)
            throw ExtractorError("Unable to extract channel movie count");
        constexpr long long kPageSize = 40;  // Python: _PAGE_SIZE
        long long page_count =
            *movie_count <= 0 ? 0 : (*movie_count + kPageSize - 1) / kPageSize;

        // InAdvancePagedList(_fetch_page, page_count, 40), materialised.
        Value entries = Value::array({});
        for (long long page = 1; page <= page_count; ++page) {
            auto search_movies = ctx.json(
                std::string(kPublicApiBase) + "/search-movies", channel_id, true,
                std::nullopt,
                {{"channel_ids", channel_id},
                 {"include_live", "true"},
                 {"include_upload", "true"},
                 {"onair_status", "2"},
                 {"include_deleted", "true"},
                 {"sort", "published_at"},
                 {"page", std::to_string(page)}},
                {});
            if (!search_movies)
                throw ExtractorError("Unable to download channel page");
            for (const auto& movie : orec_ellipsis(&*search_movies)) {
                // Filter: str_or_none(movie_type) and str_or_none(id),
                // both truthy. The live check compares the raw value
                // against the string '1' upstream.
                const Value* type_v = orec_jget(movie, "movie_type");
                const Value* id_v = orec_jget(movie, "id");
                auto type_s = type_v ? str_or_none(*type_v) : std::nullopt;
                auto id_s = id_v ? str_or_none(*id_v) : std::nullopt;
                if (!type_s || type_s->empty() || !id_s || id_s->empty())
                    continue;
                bool is_live = type_v->is_string() && type_v->as_string() == "1";
                entries.as_array().push_back(url_result(
                    std::string(kBaseUrl) + (is_live ? "/live/" : "/movie/") +
                        *id_s,
                    std::string(is_live ? "mellowfan" : "mellowfan:movie")));
            }
        }
        return playlist_result(entries, channel_id, title);
    }
};

class OpenRecChannelSearchIE : public OpenRecBaseIE {
public:
    std::string ie_key() const override { return "mellowfan:channel:search"; }
    std::string valid_url() const override {
        return R"(https?://(?:www\.)?(?:mellow-fan\.com|openrec\.tv)/(?:m/)?user/(?P<id>[^/?#]+)/search(?:/(?P<type>capture|movie))?(?:[/?#]|$))";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto named = match_valid_url(url).first;
        std::string channel_id = named.count("id") ? named.at("id") : "";
        std::string search_type = named.count("type") ? named.at("type") : "";
        // parse_qs, 'search_query', -1, {str}, filter, require(...)
        std::optional<std::string> search_query;
        QueryParams qs = parse_qs(url);
        if (const auto* values = qs.get("search_query");
            values && !values->empty() && !values->back().empty())
            search_query = values->back();
        if (!search_query)
            throw ExtractorError("Unable to extract search query", true);

        if (search_type.empty()) {
            Value entries = Value::array({});
            for (const char* type : {"capture", "movie"}) {
                std::string search_url = update_url_query(
                    std::string(kBaseUrl) + "/user/" + channel_id + "/search/" +
                        type,
                    {{"search_query", {*search_query}}});
                entries.as_array().push_back(
                    url_result(search_url, std::string("mellowfan:channel:search")));
            }
            return playlist_result(
                entries, channel_id,
                join_nonempty({channel_id, *search_query}, ":"));
        }

        // _entries: pages of search-{type}s until an empty page.
        Value entries = Value::array({});
        for (int page = 1; page <= 10000; ++page) {
            auto search_items = ctx.json(
                std::string(kPublicApiBase) + "/search-" + search_type + "s",
                channel_id, true, std::nullopt,
                {{"channel_ids", channel_id},
                 {"page", std::to_string(page)},
                 {"search_query", *search_query}},
                {});
            if (!search_items)
                throw ExtractorError("Unable to download search page");
            if (!search_items->truthy()) break;
            for (const auto& item : orec_ellipsis(&*search_items)) {
                const Value* live_v = orec_jget(item, "is_live");
                bool is_live = search_type == "movie" && live_v &&
                               live_v->is_bool() && live_v->as_bool();
                std::string item_type = is_live ? "live" : search_type;
                // ((None, 'capture'), 'id', {str_or_none}, any)
                std::optional<std::string> item_id;
                if (const Value* id_v = orec_jget(item, "id"))
                    item_id = str_or_none(*id_v);
                if (!item_id || item_id->empty()) {
                    if (const Value* capture = orec_jget(item, "capture")) {
                        if (const Value* id_v = orec_jget(*capture, "id"))
                            item_id = str_or_none(*id_v);
                    }
                }
                if (!item_id || item_id->empty()) continue;
                std::string ie = item_type == "live"    ? "mellowfan"
                                 : item_type == "movie" ? "mellowfan:movie"
                                                        : "mellowfan:capture";
                entries.as_array().push_back(url_result(
                    std::string(kBaseUrl) + "/" + item_type + "/" + *item_id, ie));
            }
        }
        return playlist_result(
            entries, channel_id,
            join_nonempty({channel_id, *search_query, search_type}, ":"));
    }
};



// Registration helper: call from register_group30_extractors. Playlist
// and channel-search precede channel so their longer URLs win even
// though the channel pattern is $-anchored.
void register_openrec_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<OpenRecIE>());
    out.push_back(std::make_shared<OpenRecCaptureIE>());
    out.push_back(std::make_shared<OpenRecMovieIE>());
    out.push_back(std::make_shared<OpenRecPlaylistIE>());
    out.push_back(std::make_shared<OpenRecChannelSearchIE>());
    out.push_back(std::make_shared<OpenRecChannelIE>());
}


}  // namespace

void register_group30_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Soundcloud (order per soundcloud draft: specific before generic user)
    out.push_back(std::make_shared<SoundcloudEmbedIE>());
    out.push_back(std::make_shared<SoundcloudSetIE>());
    out.push_back(std::make_shared<SoundcloudRelatedIE>());
    out.push_back(std::make_shared<SoundcloudTrackStationIE>());
    out.push_back(std::make_shared<SoundcloudUserIE>());
    out.push_back(std::make_shared<SoundcloudUserPermalinkIE>());
    out.push_back(std::make_shared<SoundcloudPlaylistIE>());
    out.push_back(std::make_shared<SoundcloudIE>());
    out.push_back(std::make_shared<SoundcloudSearchIE>());
    // Twitch (specific listings/clips before stream, whose _VALID_URL
    // matches any channel; replaces Python suitable() overrides)
    out.push_back(std::make_shared<TwitchVodIE>());
    out.push_back(std::make_shared<TwitchCollectionIE>());
    out.push_back(std::make_shared<TwitchVideosClipsIE>());
    out.push_back(std::make_shared<TwitchVideosCollectionsIE>());
    out.push_back(std::make_shared<TwitchVideosIE>());
    out.push_back(std::make_shared<TwitchClipsIE>());
    out.push_back(std::make_shared<TwitchStreamIE>());
    // OpenRec
    register_openrec_extractors(out);
}

}  // namespace ytdlp
