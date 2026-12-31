// Site extractors, group 32: Bilibili (bilibili.py, 22 classes).
// See extractors_group32.hpp. Deviations from Python are noted inline
// at each part section.
#include "extractors_group32.hpp"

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

#include <openssl/evp.h>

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

// ---- bilibili.py part A: BilibiliBaseIE / BiliBiliIE /
// BiliBiliBangumiIE / BiliBiliBangumiMediaIE / BiliBiliBangumiSeasonIE /
// BilibiliCheeseBaseIE / BilibiliCheeseIE / BilibiliCheeseSeasonIE ----
//
// DRAFT for extractors_group32.cpp: paste inside `namespace ytdlp {
// namespace { ... } }`. Assumes the group30-style include block
// (<algorithm> <cctype> <cmath> <cstdio> <cstdlib> <cstring> <ctime>
// <map> <regex> <set> <sstream> <string> <utility> <vector>,
// extractor_common.hpp, extractor_net.hpp, traversal.hpp,
// utils_date.hpp, utils_errors.hpp, utils_html.hpp, utils_misc.hpp,
// utils_parse.hpp, utils_str.hpp, utils_url.hpp) PLUS <openssl/evp.h>
// (precedent: group2/16/17/21/22/25/26) for WBI MD5 signing. All free
// helpers are bb_-prefixed. Registration lines are at the bottom
// (commented out). BilibiliBase is a plain struct (not an
// InfoExtractor) so later group32 parts can reuse it next to
// SearchInfoExtractor without a diamond; the extractor classes inherit
// both InfoExtractor and BilibiliBase (Cheese via BilibiliCheeseBase).
//
// Deviations from Python (also noted inline):
//  - Login/cookies are not ported: is_logged_in() is always false
//    (ExtractContext carries no cookie jar), so _download_playinfo
//    always keeps try_look, embedded __playinfo__ is always refreshed
//    via the playurl API when possible, and login-required paths
//    always raise. _login_hint() is the fixed 'cookies' hint text.
//  - geo_verification_headers() is empty (no geo_verification_proxy
//    param plumbing); the fetcher reports no HTTP status, so
//    status-specific handling is limited to the JSON 'code' fields
//    upstream itself checks.
//  - _dm_params uses deterministic fixed fingerprint values instead
//    of random ones, so signed URLs are stable in tests.
//  - Comments: Python returns a __post_extractor callable; here they
//    are fetched eagerly into 'comments' (+ 'comment_count') when
//    params getcomments/get_comments is truthy (group30 convention).
//  - Subtitles follow extract_subtitles gating (writesubtitles /
//    listsubtitles params); otherwise 'subtitles' is {} like Python.
//    The need_login_subtitle warning is not only_once (no per-instance
//    printed-message set in ExtractContext).
//  - Null-valued keys Python would emit are dropped (group28/30
//    convention); 'formats'/'subtitles' are always present.
//  - The WBI mixin-key cache is per BilibiliBase instance (upstream:
//    class-level dict shared across extractors), 30s timeout kept.
//  - BiliBiliBangumiSeasonIE _VALID_URL drops Python's (?x) verbose
//    flag (pattern has no whitespace/comments, so it is equivalent).

// ---- small Value helpers (bb_-prefixed) ----

const Value* bb_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> bb_str(const Value& v, const std::string& key) {
    const Value* f = bb_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python {str_or_none} on a possibly numeric field.
std::optional<std::string> bb_str_or_num(const Value& v, const std::string& key) {
    const Value* f = bb_get(v, key);
    if (!f) return std::nullopt;
    return str_or_none(*f);
}
std::optional<long long> bb_int(const Value& v, const std::string& key) {
    const Value* f = bb_get(v, key);
    if (!f) return std::nullopt;
    return int_or_none(*f);
}
bool bb_truthy(const Value& v, const std::string& key) {
    const Value* f = bb_get(v, key);
    return f && f->truthy();
}
bool bb_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
void bb_warn(ExtractContext& ctx, const std::string& msg) {
    if (ctx.warn) ctx.warn(msg);
}
bool bb_param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* f = ctx.params.find(key);
    return f && f->truthy();
}
void bb_set_str(Value& out, const std::string& key,
                const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void bb_set_ll(Value& out, const std::string& key,
               const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
void bb_set_double(Value& out, const std::string& key,
                   const std::optional<double>& v) {
    if (v) out.set(key, Value(*v));
}
// Copy a raw field when present and non-null (nulls dropped, see header).
void bb_set_raw(Value& out, const std::string& key, const Value& src,
                const std::string& src_key) {
    const Value* f = bb_get(src, src_key);
    if (f && !f->is_null()) out.set(key, f->deep_copy());
}
std::string bb_lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::string bb_md5_hex(const std::string& s) {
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
// urllib.parse.urlencode (quote_plus, safe=''): space -> '+',
// unreserved [A-Za-z0-9_.-~] kept, everything else %XX uppercase.
std::string bb_quote_plus(const std::string& s) {
    static const char* hex = "0123456789ABCDEF";
    std::string out;
    for (unsigned char c : s) {
        if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '.' || c == '-' ||
            c == '~') {
            out += static_cast<char>(c);
        } else if (c == ' ') {
            out += '+';
        } else {
            out += '%';
            out += hex[c >> 4];
            out += hex[c & 15];
        }
    }
    return out;
}
// Python _login_hint() with method='cookies' (no login support, header).
std::string bb_login_hint() {
    return "Use --cookies-from-browser or --cookies for the authentication. "
           "See  https://github.com/yt-dlp/yt-dlp/wiki/FAQ#how-do-i-pass-cookies-to-yt-dlp  "
           "for how to manually pass cookies";
}
// Python raise_login_required (metadata_available=False path).
[[noreturn]] void bb_raise_login_required(
    const std::string& msg = "This video is only available for registered users") {
    throw ExtractorError(msg + ". " + bb_login_hint(), true);
}
// traverse_obj(v, ('a', 'b', 'c')) as a pointer, nullptr when absent.
const Value* bb_path(const Value& v, const std::vector<std::string>& keys) {
    const Value* cur = &v;
    for (const auto& k : keys) {
        cur = bb_get(*cur, k);
        if (!cur) return nullptr;
    }
    return cur;
}
// First present string among alternative keys (traverse get_all=False).
std::optional<std::string> bb_first_str(const Value& v,
                                        const std::vector<std::string>& keys) {
    for (const auto& k : keys) {
        if (auto s = bb_str(v, k)) return s;
    }
    return std::nullopt;
}

// ---- BilibiliBaseIE ----

struct BilibiliBase {
    // Python _WBI_KEY_CACHE_TIMEOUT / _wbi_key_cache (per instance, header).
    mutable std::optional<std::string> bb_wbi_key_cache;
    mutable long long bb_wbi_key_ts = 0;

    // Python _HEADERS.
    static std::map<std::string, std::string> headers() {
        return {{"Referer", "https://www.bilibili.com/"}};
    }
    // Python _DL_OPTS (CDN rejects unranged/open-ended range requests).
    static Value dl_opts() {
        return Value::object(
            {{"http_chunk_size", Value(static_cast<double>(10 << 20))}});
    }
    // Login/cookies not ported (header note).
    bool is_logged_in() const { return false; }

    // Python _check_missing_formats.
    void check_missing_formats(const Value& play_info, const Value& formats,
                               ExtractContext& ctx) const {
        std::set<long long> parsed_qualities;
        if (formats.is_array()) {
            for (const auto& f : formats.as_array()) {
                if (auto q = bb_int(f, "quality")) parsed_qualities.insert(*q);
            }
        }
        std::vector<std::optional<std::string>> missing;
        const Value* support = bb_get(play_info, "support_formats");
        if (support && support->is_array()) {
            for (const auto& fmt : support->as_array()) {
                auto q = bb_int(fmt, "quality");
                if (q && parsed_qualities.count(*q)) continue;
                // traverse_obj(fmt, 'new_description', 'display_desc', 'quality')
                auto name = bb_first_str(fmt, {"new_description", "display_desc"});
                if (!name && q) name = std::to_string(*q);
                missing.push_back(name);
            }
        }
        std::string missing_formats = join_nonempty(missing, ", ");
        if (!missing_formats.empty() && ctx.screen) {
            ctx.screen("Format(s) " + missing_formats +
                       " are missing; you have to become a premium member "
                       "to download them. " +
                       bb_login_hint());
        }
    }

    // Python extract_formats. Returns the formats array.
    Value extract_formats(const Value& play_info, ExtractContext& ctx) const {
        Value formats = Value::array({});
        if (!play_info.is_object()) return formats;

        std::map<long long, std::string> format_names;
        if (const Value* support = bb_get(play_info, "support_formats");
            support && support->is_array()) {
            for (const auto& r : support->as_array()) {
                auto q = bb_int(r, "quality");
                if (!q) continue;
                if (auto name = bb_first_str(r, {"new_description", "display_desc"}))
                    format_names[*q] = *name;
            }
        }

        // audios = dash.audio + dash.dolby.audio, then dash.flac.audio.
        std::vector<const Value*> audios;
        const Value* dash = bb_get(play_info, "dash");
        auto collect_audio = [&](const Value* container) {
            const Value* arr = container ? bb_get(*container, "audio") : nullptr;
            if (arr && arr->is_array()) {
                for (const auto& a : arr->as_array())
                    if (a.is_object()) audios.push_back(&a);
            }
        };
        collect_audio(dash);
        collect_audio(dash ? bb_get(*dash, "dolby") : nullptr);
        if (dash) {
            if (const Value* flac = bb_path(*dash, {"flac", "audio"});
                flac && flac->truthy() && flac->is_object())
                audios.push_back(flac);
        }

        for (const Value* audio : audios) {
            Value fmt = Value::object({});
            bb_set_str(fmt, "url", bb_first_str(*audio, {"baseUrl", "base_url", "url"}));
            bb_set_str(fmt, "ext",
                       mimetype2ext(bb_first_str(*audio, {"mimeType", "mime_type"})));
            if (auto codecs = bb_str(*audio, "codecs"))
                fmt.set("acodec", Value(bb_lower(*codecs)));
            fmt.set("vcodec", Value("none"));
            if (const Value* bw = bb_get(*audio, "bandwidth"))
                bb_set_double(fmt, "tbr", float_or_none(*bw, 1000));
            bb_set_ll(fmt, "filesize", bb_int(*audio, "size"));
            bb_set_str(fmt, "format_id", bb_str_or_num(*audio, "id"));
            fmt.set("downloader_options", dl_opts());
            formats.as_array().push_back(fmt);
        }

        const Value* videos = dash ? bb_get(*dash, "video") : nullptr;
        if (videos && videos->is_array()) {
            for (const auto& video : videos->as_array()) {
                if (!video.is_object()) continue;
                Value fmt = Value::object({});
                auto base_url = bb_first_str(video, {"baseUrl", "base_url"});
                bb_set_str(fmt, "url",
                           base_url ? base_url : bb_str(video, "url"));
                bb_set_str(fmt, "ext",
                           mimetype2ext(bb_first_str(video, {"mimeType", "mime_type"})));
                if (auto fr = bb_first_str(video, {"frameRate", "frame_rate"}))
                    bb_set_double(fmt, "fps", float_or_none(Value(*fr)));
                else if (const Value* frv = bb_get(video, "frameRate"))
                    bb_set_double(fmt, "fps", float_or_none(*frv));
                else if (const Value* frv = bb_get(video, "frame_rate"))
                    bb_set_double(fmt, "fps", float_or_none(*frv));
                bb_set_ll(fmt, "width", bb_int(video, "width"));
                bb_set_ll(fmt, "height", bb_int(video, "height"));
                bb_set_str(fmt, "vcodec", bb_str(video, "codecs"));
                if (!audios.empty()) fmt.set("acodec", Value("none"));
                auto vid = bb_int(video, "id");
                if (vid && *vid == 126) fmt.set("dynamic_range", Value("DV"));
                else if (vid && *vid == 125) fmt.set("dynamic_range", Value("HDR10"));
                if (const Value* bw = bb_get(video, "bandwidth"))
                    bb_set_double(fmt, "tbr", float_or_none(*bw, 1000));
                bb_set_ll(fmt, "filesize", bb_int(video, "size"));
                bb_set_ll(fmt, "quality", vid);
                // _FORMAT_ID_RE = r'-(\d+)\.m4s\?' on baseUrl/base_url,
                // falling back to str_or_none(id).
                std::optional<std::string> format_id;
                if (base_url) {
                    static const std::regex kFormatIdRe(R"RE(-(\d+)\.m4s\?)RE");
                    std::smatch m;
                    if (std::regex_search(*base_url, m, kFormatIdRe))
                        format_id = m[1].str();
                }
                if (!format_id) format_id = bb_str_or_num(video, "id");
                bb_set_str(fmt, "format_id", format_id);
                if (vid) {
                    auto it = format_names.find(*vid);
                    if (it != format_names.end()) fmt.set("format", Value(it->second));
                }
                fmt.set("downloader_options", dl_opts());
                formats.as_array().push_back(fmt);
            }
        }

        if (!formats.as_array().empty())
            check_missing_formats(play_info, formats, ctx);

        // Legacy durl fragments.
        Value fragments = Value::array({});
        if (const Value* durl = bb_get(play_info, "durl");
            durl && durl->is_array()) {
            for (const auto& frag : durl->as_array()) {
                auto frag_url = bb_str(frag, "url");
                if (!frag_url || !url_or_none(*frag_url)) continue;
                Value f = Value::object({});
                f.set("url", Value(*url_or_none(*frag_url)));
                if (const Value* len = bb_get(frag, "length"))
                    bb_set_double(f, "duration", float_or_none(*len, 1000));
                bb_set_ll(f, "filesize", bb_int(frag, "size"));
                fragments.as_array().push_back(f);
            }
        }
        if (!fragments.as_array().empty()) {
            Value fmt = Value::object({});
            fmt.set("url", Value(bb_str(fragments.as_array()[0], "url").value_or("")));
            long long total_size = 0;
            bool any_size = false;
            for (const auto& f : fragments.as_array()) {
                if (auto s = bb_int(f, "filesize")) {
                    total_size += *s;
                    any_size = true;
                }
            }
            // Python sum(...) is 0 when no sizes; keep the key either way.
            fmt.set("filesize", Value(static_cast<double>(any_size ? total_size : 0)));
            fmt.set("downloader_options", dl_opts());
            if (fragments.as_array().size() > 1) {
                fmt.set("fragments", fragments.deep_copy());
                fmt.set("protocol", Value("http_dash_segments"));
            }
            auto quality = bb_int(play_info, "quality");
            bb_set_ll(fmt, "quality", quality);
            if (quality) fmt.set("format_id", Value(std::to_string(*quality)));
            std::optional<std::string> note;
            if (quality) {
                auto it = format_names.find(*quality);
                if (it != format_names.end()) note = it->second;
            }
            bb_set_str(fmt, "format_note", note);
            if (const Value* tl = bb_get(play_info, "timelength"))
                bb_set_double(fmt, "duration", float_or_none(*tl, 1000));
            if (note) {
                for (const auto& [k, v] : parse_resolution(*note))
                    fmt.set(k, Value(static_cast<double>(v)));
            }
            formats.as_array().push_back(fmt);
        }
        return formats;
    }

    // Python _get_wbi_key.
    std::string get_wbi_key(ExtractContext& ctx, const std::string& video_id) const {
        long long now = static_cast<long long>(std::time(nullptr));
        if (bb_wbi_key_cache && now < bb_wbi_key_ts + 30) return *bb_wbi_key_cache;

        auto session_data = ctx.json("https://api.bilibili.com/x/web-interface/nav",
                                     video_id, true);
        std::string lookup;
        if (session_data) {
            for (const char* key : {"img_url", "sub_url"}) {
                const Value* wbi_img = bb_path(*session_data, {"data", "wbi_img"});
                auto url = wbi_img ? bb_str(*wbi_img, key) : std::nullopt;
                if (!url) continue;
                // x.rpartition('/')[2].partition('.')[0]
                std::string tail = url->substr(url->rfind('/') + 1);
                lookup += tail.substr(0, tail.find('.'));
            }
        }
        // from getMixinKey() in the vendor js
        static const int mixin_key_enc_tab[] = {
            46, 47, 18, 2, 53, 8, 23, 32, 15, 50, 10, 31, 58, 3, 45, 35, 27, 43, 5, 49,
            33, 9, 42, 19, 29, 28, 14, 39, 12, 38, 41, 13, 37, 48, 7, 16, 24, 55, 40,
            61, 26, 17, 0, 1, 60, 51, 30, 4, 22, 25, 54, 21, 56, 59, 6, 63, 57, 62, 11,
            36, 20, 34, 44, 52,
        };
        if (lookup.size() < 64)
            throw ExtractorError("Unable to extract wbi sign");
        std::string key;
        for (int i : mixin_key_enc_tab) key += lookup[static_cast<size_t>(i)];
        bb_wbi_key_cache = key.substr(0, 32);
        bb_wbi_key_ts = now;
        return *bb_wbi_key_cache;
    }

    // Python _sign_wbi: wts, strip !'()*, sorted, urlencode, md5.
    std::map<std::string, std::string> sign_wbi(
        ExtractContext& ctx, std::map<std::string, std::string> params,
        const std::string& video_id) const {
        params["wts"] = std::to_string(
            static_cast<long long>(std::llround(static_cast<double>(std::time(nullptr)))));
        std::map<std::string, std::string> stripped;
        for (const auto& [k, v] : params) {
            std::string clean;
            for (char c : v)
                if (c != '!' && c != '\'' && c != '(' && c != ')' && c != '*')
                    clean += c;
            stripped[k] = clean;
        }
        std::string query;
        for (const auto& [k, v] : stripped) {
            if (!query.empty()) query += '&';
            query += bb_quote_plus(k) + '=' + bb_quote_plus(v);
        }
        stripped["w_rid"] = bb_md5_hex(query + get_wbi_key(ctx, video_id));
        return stripped;
    }

    // Python _dm_params, deterministic fixed values (header note).
    // wh = get_wh(1920, 1080) with rnd=0; of = get_of(10, 0) with rnd=0.
    static std::map<std::string, std::string> dm_params() {
        return {
            {"dm_img_list", "[]"},
            {"dm_img_str", "QUJDREVGR0hJSktMTU5PUFFSU1Q"},
            {"dm_cover_img_str", "QUJDREVGR0hJSktMTU5PUFFSU1RVVldYWVphYmNkZWZnaGlqa2xtbm9w"},
            {"dm_img_inter", R"({"ds":[],"wh":[6000,6600,0],"of":[30,40,0]})"},
        };
    }

    // Python _download_playinfo. Returns data, or nullopt after warning
    // when fatal=false and the API code is non-zero.
    std::optional<Value> download_playinfo(
        ExtractContext& ctx, const std::string& bvid, const std::string& cid,
        const std::map<std::string, std::string>& hdrs = {},
        const std::map<std::string, std::string>& query = {},
        bool fatal = true) const {
        std::map<std::string, std::string> params = {
            {"bvid", bvid}, {"cid", cid}, {"fnval", "4048"}};
        for (const auto& [k, v] : dm_params()) params[k] = v;
        for (const auto& [k, v] : query) params[k] = v;
        if (is_logged_in()) params.erase("try_look");  // never, see header

        auto playurl_raw = ctx.json("https://api.bilibili.com/x/player/wbi/playurl",
                                    bvid, true, std::nullopt,
                                    sign_wbi(ctx, params, bvid), hdrs);
        if (!playurl_raw) return std::nullopt;
        // code = traverse_obj(playurl_raw, ('code', {lambda x: x * -1}))
        std::optional<long long> code;
        if (auto raw_code = bb_int(*playurl_raw, "code")) code = -*raw_code;
        if (code && *code == 0) {
            const Value* data = bb_get(*playurl_raw, "data");
            return data ? data->deep_copy() : Value::object({});
        }
        std::string msg = join_nonempty(
            {"Unable to download video info",
             code ? std::optional<std::string>(std::to_string(*code)) : std::nullopt,
             bb_str_or_num(*playurl_raw, "message")},
            ": ");
        bool expected = code && (*code == 401 || *code == 352);
        if (expected) msg += ", please wait and try later";
        if (fatal) throw ExtractorError(msg, expected);
        bb_warn(ctx, msg);
        return std::nullopt;
    }

    // Python json2srt.
    static std::string json2srt(const Value& json_data) {
        std::string srt_data;
        const Value* body = bb_get(json_data, "body");
        if (!body || !body->is_array()) return srt_data;
        size_t idx = 0;
        for (const auto& line : body->as_array()) {
            ++idx;
            double from = 0, to = 0;
            if (const Value* f = bb_get(line, "from"))
                from = float_or_none(*f).value_or(0);
            if (const Value* t = bb_get(line, "to"))
                to = float_or_none(*t).value_or(0);
            srt_data += std::to_string(idx) + "\n" + srt_subtitles_timecode(from) +
                        " --> " + srt_subtitles_timecode(to) + "\n" +
                        bb_str(line, "content").value_or("") + "\n\n";
        }
        return srt_data;
    }

    // Python _get_subtitles. aid may be nullopt (then bvid=video_id).
    Value get_subtitles(ExtractContext& ctx, const std::string& video_id,
                        const std::string& cid,
                        const std::optional<std::string>& aid) const {
        Value subtitles = Value::object({});
        subtitles.set("danmaku", Value::array({Value::object({
            {"ext", Value("xml")},
            {"url", Value("https://comment.bilibili.com/" + cid + ".xml")},
        })}));
        std::map<std::string, std::string> query =
            aid ? std::map<std::string, std::string>{{"aid", *aid}, {"cid", cid}}
                : std::map<std::string, std::string>{{"bvid", video_id}, {"cid", cid}};
        auto video_info = ctx.json("https://api.bilibili.com/x/player/wbi/v2",
                                   video_id, true, std::nullopt, query, headers());
        if (!video_info) return subtitles;
        if (const Value* need = bb_path(*video_info, {"data", "need_login_subtitle"});
            need && need->truthy()) {
            bb_warn(ctx, "Subtitles are only available when logged in. " +
                             bb_login_hint());
        }
        const Value* subs = bb_path(*video_info, {"data", "subtitle", "subtitles"});
        if (subs && subs->is_array()) {
            for (const auto& s : subs->as_array()) {
                auto subtitle_url = bb_str(s, "subtitle_url");
                auto lan = bb_str(s, "lan");
                if (!subtitle_url || subtitle_url->empty() || !lan || lan->empty())
                    continue;
                auto sub_json = ctx.json(*subtitle_url, video_id, true);
                Value entry = Value::object({});
                entry.set("ext", Value("srt"));
                entry.set("data", Value(sub_json ? json2srt(*sub_json) : ""));
                Value* arr = subtitles.find(*lan);
                if (!arr) {
                    subtitles.set(*lan, Value::array({}));
                    arr = subtitles.find(*lan);
                }
                arr->as_array().push_back(entry);
            }
        }
        return subtitles;
    }

    // Python extract_subtitles gating (writesubtitles/listsubtitles).
    Value extract_subtitles(ExtractContext& ctx, const std::string& video_id,
                            const std::string& cid,
                            const std::optional<std::string>& aid = std::nullopt) const {
        if (bb_param_truthy(ctx, "writesubtitles") ||
            bb_param_truthy(ctx, "listsubtitles"))
            return get_subtitles(ctx, video_id, cid, aid);
        return Value::object({});
    }

    // Python _get_chapters.
    std::optional<Value> get_chapters(ExtractContext& ctx, const std::string& aid,
                                      const std::string& cid) const {
        if (aid.empty() || cid.empty()) return std::nullopt;
        auto chapters_json = ctx.json(
            "https://api.bilibili.com/x/player/wbi/v2", aid, false, std::nullopt,
            {{"aid", aid}, {"cid", cid}}, headers());
        if (!chapters_json) return std::nullopt;
        const Value* points = bb_path(*chapters_json, {"data", "view_points"});
        if (!points || !points->is_array() || points->as_array().empty())
            return std::nullopt;
        Value chapters = Value::array({});
        for (const auto& p : points->as_array()) {
            Value ch = Value::object({});
            bb_set_raw(ch, "title", p, "content");
            bb_set_raw(ch, "start_time", p, "from");
            bb_set_raw(ch, "end_time", p, "to");
            chapters.as_array().push_back(ch);
        }
        return chapters;
    }

    // Python _get_all_children (recursive flattening).
    void bb_collect_children(const Value& reply, Value& out) const {
        Value comment = Value::object({});
        if (const Value* member = bb_get(reply, "member")) {
            bb_set_raw(comment, "author", *member, "uname");
            bb_set_raw(comment, "author_id", *member, "mid");
        }
        bb_set_raw(comment, "id", reply, "rpid");
        if (const Value* content = bb_get(reply, "content"))
            bb_set_raw(comment, "text", *content, "message");
        bb_set_raw(comment, "timestamp", reply, "ctime");
        const Value* parent = bb_get(reply, "parent");
        if (parent && parent->truthy())
            comment.set("parent", parent->deep_copy());
        else
            comment.set("parent", Value("root"));
        out.as_array().push_back(comment);
        if (const Value* replies = bb_get(reply, "replies");
            replies && replies->is_array()) {
            for (const auto& child : replies->as_array())
                bb_collect_children(child, out);
        }
    }

    // Python _get_comments, eager array (header note).
    Value get_comments(ExtractContext& ctx, const std::string& aid) const {
        Value comments = Value::array({});
        for (long long idx = 1;; ++idx) {
            std::string url =
                "https://api.bilibili.com/x/v2/reply?pn=" + std::to_string(idx) +
                "&oid=" + aid + "&type=1&jsonp=jsonp&sort=2&_=1567227301685";
            auto page = ctx.json(url, aid, false);
            const Value* replies = page ? bb_path(*page, {"data", "replies"}) : nullptr;
            if (!replies || !replies->is_array() || replies->as_array().empty())
                break;
            for (const auto& reply : replies->as_array())
                bb_collect_children(reply, comments);
        }
        return comments;
    }

    // Python extract_comments/__post_extractor, eager (header note).
    void bb_attach_comments(ExtractContext& ctx, Value& out,
                            const std::optional<std::string>& aid) const {
        if (!aid || aid->empty()) return;
        if (!bb_param_truthy(ctx, "getcomments") &&
            !bb_param_truthy(ctx, "get_comments"))
            return;
        Value comments = get_comments(ctx, *aid);
        out.set("comment_count",
                Value(static_cast<double>(comments.as_array().size())));
        out.set("comments", comments);
    }

    // Python _get_episodes_from_season. geo headers omitted (header).
    Value get_episodes_from_season(ExtractContext& ctx, const std::string& ss_id,
                                   const std::string& url) const {
        auto season_info = ctx.json(
            "https://api.bilibili.com/pgc/web/season/section", ss_id, true,
            std::nullopt, {{"season_id", ss_id}}, {{"Referer", url}});
        Value entries = Value::array({});
        if (!season_info) return entries;
        const Value* episodes =
            bb_path(*season_info, {"result", "main_section", "episodes"});
        if (episodes && episodes->is_array()) {
            for (const auto& entry : episodes->as_array()) {
                auto share_url = bb_str(entry, "share_url");
                const Value* id = bb_get(entry, "id");
                if (!share_url || !url_or_none(*share_url) || !id || !id->truthy())
                    continue;
                entries.as_array().push_back(url_result(
                    *share_url, std::string("BiliBiliBangumi"),
                    bb_str_or_num(entry, "id")));
            }
        }
        return entries;
    }

    // Python _get_divisions. edges/cid_edges are objects keyed by the
    // stringified int ids (as json.dumps would emit them).
    void get_divisions(ExtractContext& ctx, const std::string& video_id,
                       const std::optional<long long>& graph_version,
                       Value& edges, long long edge_id, Value& cid_edges) const {
        std::map<std::string, std::string> query = {
            {"edge_id", std::to_string(edge_id)}, {"bvid", video_id}};
        if (graph_version) query["graph_version"] = std::to_string(*graph_version);
        auto division_data = ctx.json("https://api.bilibili.com/x/stein/edgeinfo_v2",
                                      video_id, true, std::nullopt, query);
        std::string edge_key = std::to_string(edge_id);
        if (!edges.find(edge_key)) edges.set(edge_key, Value::object({}));
        Value edge = edges.find(edge_key)->deep_copy();
        if (!division_data) {
            edges.set(edge_key, edge);
            return;
        }
        const Value* data = bb_get(*division_data, "data");
        if (data) {
            if (const Value* story = bb_get(*data, "story_list");
                story && story->is_array()) {
                for (const auto& item : story->as_array()) {
                    auto item_edge = bb_int(item, "edge_id");
                    if (!item_edge || *item_edge != edge_id) continue;
                    bb_set_str(edge, "title", bb_str_or_num(item, "title"));
                    bb_set_ll(edge, "cid", bb_int(item, "cid"));
                    break;
                }
            }
            bb_set_str(edge, "title", bb_str_or_num(*data, "title"));
            Value choices = Value::array({});
            const Value* questions = bb_path(*data, {"edges", "questions"});
            if (questions && questions->is_array()) {
                for (const auto& question : questions->as_array()) {
                    const Value* qchoices = bb_get(question, "choices");
                    if (!qchoices || !qchoices->is_array()) continue;
                    for (const auto& choice : qchoices->as_array()) {
                        Value c = Value::object({});
                        bb_set_ll(c, "edge_id", bb_int(choice, "id"));
                        bb_set_ll(c, "cid", bb_int(choice, "cid"));
                        bb_set_str(c, "text", bb_str_or_num(choice, "option"));
                        choices.as_array().push_back(c);
                    }
                }
            }
            edge.set("choices", choices);
        }
        edges.set(edge_key, edge.deep_copy());
        auto cid = bb_int(edge, "cid");
        if (cid) {
            std::string cid_key = std::to_string(*cid);
            if (!cid_edges.find(cid_key)) cid_edges.set(cid_key, Value::object({}));
            cid_edges.find(cid_key)->set(edge_key, edge.deep_copy());
        }
        if (const Value* choices = bb_get(edge, "choices");
            choices && choices->is_array()) {
            for (const auto& choice : choices->as_array()) {
                auto choice_edge = bb_int(choice, "edge_id");
                if (!choice_edge) continue;
                std::string choice_key = std::to_string(*choice_edge);
                if (!edges.find(choice_key)) {
                    Value stub = Value::object({});
                    bb_set_ll(stub, "cid", bb_int(choice, "cid"));
                    edges.set(choice_key, stub);
                    get_divisions(ctx, video_id, graph_version, edges,
                                  *choice_edge, cid_edges);
                }
            }
        }
    }

    // Python _get_interactive_entries.
    Value get_interactive_entries(
        ExtractContext& ctx, const std::string& video_id, const std::string& cid,
        const Value& metainfo,
        const std::map<std::string, std::string>& hdrs = {}) const {
        auto graph_json = ctx.json("https://api.bilibili.com/x/player/wbi/v2",
                                   video_id, true, std::nullopt,
                                   {{"bvid", video_id}, {"cid", cid}}, hdrs);
        std::optional<long long> graph_version;
        if (graph_json) {
            if (const Value* gv =
                    bb_path(*graph_json, {"data", "interaction", "graph_version"}))
                graph_version = int_or_none(*gv);
        }
        Value edges = Value::object({});
        Value first = Value::object({});
        if (auto cid_num = int_or_none(Value(cid)))
            first.set("cid", Value(static_cast<double>(*cid_num)));
        else
            first.set("cid", Value(cid));
        edges.set("1", first);
        Value cid_edges = Value::object({});
        get_divisions(ctx, video_id, graph_version, edges, 1, cid_edges);

        Value entries = Value::array({});
        for (const auto& [cid_key, cid_edge_map] : cid_edges.as_object()) {
            auto play_info = download_playinfo(ctx, video_id, cid_key, hdrs,
                                               {{"try_look", "1"}});
            Value entry = metainfo.deep_copy();
            entry.set("id", Value(video_id + "_" + cid_key));
            std::string edge_title;
            if (cid_edge_map.is_object() && !cid_edge_map.as_object().empty())
                edge_title = bb_str(cid_edge_map.as_object()[0].second, "title")
                                 .value_or("");
            entry.set("title", Value(bb_str(metainfo, "title").value_or("") +
                                     " - " + edge_title));
            entry.set("formats",
                      play_info ? extract_formats(*play_info, ctx)
                                : Value::array({}));
            entry.set("description",
                      Value(cid_edge_map.dump() + "\n" +
                            bb_str(metainfo, "description").value_or("")));
            if (play_info) {
                if (const Value* tl = bb_get(*play_info, "timelength"))
                    bb_set_double(entry, "duration", float_or_none(*tl, 1000));
            }
            entry.set("subtitles", extract_subtitles(ctx, video_id, cid_key));
            entries.as_array().push_back(entry);
        }
        return entries;
    }
};

// ---- BiliBiliIE ----

class BiliBiliIE : public InfoExtractor, public BilibiliBase {
public:
    std::string ie_key() const override { return "BiliBili"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?bilibili\.com/(?:video/|festival/[^/?#]+\?(?:[^#]*&)?bvid=)(?P<prefix>[aAbB][vV])(?P<id>[^/?#&]+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string video_id = groups.at("id");
        std::string prefix = groups.at("prefix");
        // geo_verification_headers() is empty (header note).
        auto urlh = request_webpage(ctx.fetch, url, video_id, std::nullopt, true);
        if (!urlh) throw ExtractorError("Unable to download webpage");
        std::string webpage = urlh->content;
        std::string final_url = urlh->final_url.empty() ? url : urlh->final_url;
        if (!suitable(final_url)) return url_result(final_url);

        std::map<std::string, std::string> hdrs = {
            {"Referer", "https://www.bilibili.com/"},
            {"Origin", "https://www.bilibili.com"},
        };

        Value initial_state = search_json(R"RE(window\.__INITIAL_STATE__\s*=)RE",
                                          webpage, "initial state", video_id, "",
                                          R"({(?s:.+)})", false, Value());
        if (!initial_state.truthy()) {
            Value risk = search_json(R"RE(\bwindow\._riskdata_\s*=)RE", webpage,
                                     "risk", video_id, "", R"({(?s:.+)})", false,
                                     Value::object({}));
            if (bb_truthy(risk, "v_voucher"))
                throw ExtractorError(
                    "You have exceeded the rate limit. Try again later", true);
            std::map<std::string, std::string> query = {{"platform", "web"}};
            std::string upper_prefix = prefix;
            for (char& c : upper_prefix)
                c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
            if (upper_prefix == "BV") query["bvid"] = upper_prefix + video_id;
            else if (upper_prefix == "AV") query["aid"] = video_id;
            auto detail = ctx.json(
                "https://api.bilibili.com/x/web-interface/wbi/view/detail", video_id,
                true, std::string("Failed to download redirection URL"),
                sign_wbi(ctx, query, video_id), hdrs);
            std::optional<std::string> new_url;
            if (detail) {
                if (const Value* redirect =
                        bb_path(*detail, {"data", "View", "redirect_url"}))
                    if (redirect->is_string()) new_url = url_or_none(redirect->as_string());
            }
            if (new_url) {
                // BiliBiliBangumiIE.suitable(new_url); class defined below,
                // so match its pattern directly.
                static const std::regex kBangumiRe(
                    R"RE(https?://(?:www\.)?bilibili\.com/bangumi/play/ep\d+)RE");
                if (std::regex_search(*new_url, kBangumiRe))
                    return url_result(*new_url, std::string("BiliBiliBangumi"));
            }
            throw ExtractorError("Unable to extract initial state");
        }

        if (const Value* true_code = bb_path(initial_state, {"error", "trueCode"})) {
            auto code = int_or_none(*true_code);
            if (code && *code == -403) bb_raise_login_required();
            if (code && *code == -404)
                throw ExtractorError(
                    "This video may be deleted or geo-restricted. "
                    "You might want to try a VPN or a proxy server (with --proxy)",
                    true);
        }

        bool is_festival = !initial_state.contains("videoData");
        const Value* video_data_ptr =
            bb_get(initial_state, is_festival ? "videoInfo" : "videoData");
        if (!video_data_ptr || !video_data_ptr->is_object())
            throw ExtractorError("Unable to extract initial state");
        Value video_data = video_data_ptr->deep_copy();
        video_id = bb_str(video_data, "bvid").value_or(video_id);
        std::string title = bb_str(video_data, "title").value_or("");

        // Anthologies: all parts share the anthology video ID.
        Value page_list = Value::array({});
        if (!is_festival) {
            auto pagelist = ctx.json("https://api.bilibili.com/x/player/pagelist",
                                     video_id, false, std::nullopt,
                                     {{"bvid", video_id}, {"jsonp", "jsonp"}}, hdrs);
            if (pagelist) {
                if (const Value* data = bb_get(*pagelist, "data");
                    data && data->is_array())
                    page_list = data->deep_copy();
            }
        }
        bool is_anthology = page_list.as_array().size() > 1;

        std::optional<long long> part_id;
        QueryParams url_qs = parse_qs(url);
        if (const auto* p_values = url_qs.get("p");
            p_values && !p_values->empty())
            part_id = int_or_none(Value(p_values->back()));
        if (part_id && *part_id == 0) part_id = std::nullopt;  // ?p=0 is falsy upstream

        if (is_anthology && !part_id &&
            yes_playlist(ctx.params, video_id, video_id, Value(), "playlist",
                         "video", ctx.screen)) {
            std::vector<std::string> matches;
            for (const auto& entry : page_list.as_array()) {
                auto page = bb_int(entry, "page");
                if (!page) continue;
                matches.push_back("https://www.bilibili.com/video/" + video_id +
                                  "?p=" + std::to_string(*page));
            }
            return playlist_from_matches(matches, video_id, title,
                                         std::string("BiliBili"));
        }

        if (is_anthology) {
            part_id = part_id.value_or(1);
            std::string part_title;
            if (*part_id >= 1 &&
                static_cast<size_t>(*part_id) <= page_list.as_array().size())
                part_title = bb_str(page_list.as_array()[*part_id - 1], "part")
                                 .value_or("");
            char buf[32];
            std::snprintf(buf, sizeof buf, " p%02lld ", *part_id);
            title += buf + part_title;
        }

        std::optional<std::string> aid = bb_str_or_num(video_data, "aid");
        std::optional<std::string> old_video_id;
        if (aid)
            old_video_id = *aid + "_part" + std::to_string(part_id.value_or(1));
        std::optional<std::string> cid;
        if (part_id) {
            if (const Value* pages = bb_get(video_data, "pages");
                pages && pages->is_array() && *part_id >= 1 &&
                static_cast<size_t>(*part_id) <= pages->as_array().size())
                cid = bb_str_or_num(pages->as_array()[*part_id - 1], "cid");
        } else {
            cid = bb_str_or_num(video_data, "cid");
        }
        std::string cid_str = cid.value_or("");

        Value metainfo = Value::object({});
        if (const Value* up = bb_get(initial_state, "upData")) {
            bb_set_str(metainfo, "uploader", bb_str(*up, "name"));
            bb_set_str(metainfo, "uploader_id", bb_str_or_num(*up, "mid"));
        }
        if (const Value* stat = bb_path(initial_state, {"videoData", "stat"}))
            bb_set_ll(metainfo, "like_count", bb_int(*stat, "like"));
        if (const Value* tags = bb_get(initial_state, "tags");
            tags && tags->is_array()) {
            Value tag_list = Value::array({});
            for (const auto& tag : tags->as_array())
                if (auto name = bb_str(tag, "tag_name"))
                    tag_list.as_array().push_back(Value(*name));
            metainfo.set("tags", tag_list);
        }
        if (auto pic = bb_str(video_data, "pic"))
            bb_set_str(metainfo, "thumbnail", url_or_none(*pic));
        if (is_festival) {
            if (const Value* info = bb_get(initial_state, "videoInfo")) {
                bb_set_str(metainfo, "uploader", bb_str(*info, "upName"));
                bb_set_str(metainfo, "uploader_id", bb_str_or_num(*info, "upMid"));
            }
            if (const Value* status = bb_get(initial_state, "videoStatus"))
                bb_set_ll(metainfo, "like_count", bb_int(*status, "like"));
            if (const Value* episodes = bb_get(initial_state, "sectionEpisodes");
                episodes && episodes->is_array()) {
                for (const auto& ep : episodes->as_array()) {
                    if (bb_str(ep, "bvid").value_or("") == video_id) {
                        bb_set_str(metainfo, "thumbnail", bb_str(ep, "cover"));
                        break;
                    }
                }
            }
        }
        bb_set_str(metainfo, "description", bb_str(video_data, "desc"));
        bb_set_ll(metainfo, "timestamp", bb_int(video_data, "pubdate"));
        std::optional<long long> view_count = bb_int(video_data, "viewCount");
        if (!view_count) {
            if (const Value* stat = bb_get(video_data, "stat"))
                view_count = bb_int(*stat, "view");
        }
        bb_set_ll(metainfo, "view_count", view_count);
        if (const Value* stat = bb_get(video_data, "stat"))
            bb_set_ll(metainfo, "comment_count", bb_int(*stat, "reply"));
        metainfo.set("id", Value(video_id + (part_id ? "_p" + std::to_string(*part_id)
                                                     : "")));
        if (old_video_id) {
            // make_archive_id(self, old_video_id) = 'bilibili <id>'
            metainfo.set("_old_archive_ids",
                         Value::array({Value("bilibili " + *old_video_id)}));
        }
        metainfo.set("title", Value(title));
        metainfo.set("http_headers",
                     Value::object({{"Referer", Value(url)}}));

        bool is_interactive = false;
        if (const Value* rights = bb_get(video_data, "rights"))
            is_interactive = bb_truthy(*rights, "is_stein_gate");
        if (is_interactive) {
            Value entries =
                get_interactive_entries(ctx, video_id, cid_str, metainfo, hdrs);
            Value extra = metainfo.deep_copy();
            bb_set_ll(extra, "duration",
                      bb_int(initial_state.contains("videoData")
                                 ? *bb_get(initial_state, "videoData")
                                 : video_data,
                             "duration"));
            bb_attach_comments(ctx, extra, aid);
            return playlist_result(entries, bb_str(metainfo, "id"),
                                   bb_str(metainfo, "title"), std::nullopt, false,
                                   extra);
        }

        Value play_info = Value::object({});
        Value embedded = search_json(R"RE(window\.__playinfo__\s*=)RE", webpage,
                                     "play info", video_id, "", R"({(?s:.+)})",
                                     false, Value());
        if (const Value* data = bb_get(embedded, "data");
            data && data->is_object())
            play_info = data->deep_copy();
        if (!is_logged_in() || !play_info.truthy()) {
            if (auto dl = download_playinfo(ctx, video_id, cid_str, hdrs,
                                            {{"try_look", "1"}}, false))
                play_info = *dl;
        }
        Value formats = extract_formats(play_info, ctx);

        if (bb_truthy(video_data, "is_upower_exclusive")) {
            std::string high_title, high_sub;
            if (const Value* high =
                    bb_path(initial_state, {"elecFullInfo", "show_info", "high_level"})) {
                high_title = bb_str(*high, "title").value_or("");
                high_sub = bb_str(*high, "sub_title").value_or("");
            }
            std::string msg = join_nonempty(
                {high_title.empty() ? std::nullopt
                                    : std::optional<std::string>(high_title),
                 high_sub.empty() ? std::nullopt
                                  : std::optional<std::string>(high_sub)},
                "，") + ". " + bb_login_hint();
            if (formats.as_array().empty())
                throw ExtractorError("This is a supporter-only video: " + msg, true);
            bool is_preview = false;
            if (const Value* accept = bb_get(play_info, "accept_description");
                accept && accept->is_array()) {
                for (const auto& desc : accept->as_array())
                    if (desc.is_string() && bb_contains(desc.as_string(), "试看"))
                        is_preview = true;
            }
            if (is_preview)
                bb_warn(ctx, "This is a supporter-only video, only the preview "
                             "will be extracted: " +
                                 msg);
        }

        if (!bb_truthy(play_info, "dash")) {
            // Legacy formats only: fetch each missing quality.
            auto has_qn = [&](long long qn) {
                for (const auto& f : formats.as_array())
                    if (bb_int(f, "quality").value_or(-1) == qn) return true;
                return false;
            };
            if (const Value* accept = bb_get(play_info, "accept_quality");
                accept && accept->is_array()) {
                std::vector<long long> missing_qns;
                for (const auto& q : accept->as_array())
                    if (auto qn = int_or_none(q); qn && !has_qn(*qn))
                        missing_qns.push_back(*qn);
                for (long long qn : missing_qns) {
                    auto qn_info = download_playinfo(
                        ctx, video_id, cid_str, hdrs,
                        {{"qn", std::to_string(qn)}});
                    if (!qn_info) continue;
                    Value extra_formats = extract_formats(*qn_info, ctx);
                    for (const auto& f : extra_formats.as_array()) {
                        auto fq = bb_int(f, "quality");
                        if (fq && !has_qn(*fq))
                            formats.as_array().push_back(f.deep_copy());
                    }
                }
            }
            check_missing_formats(play_info, formats, ctx);
            Value flv_formats = Value::array({});
            for (const auto& f : formats.as_array())
                if (bb_truthy(f, "fragments"))
                    flv_formats.as_array().push_back(f.deep_copy());
            if (!flv_formats.as_array().empty() &&
                flv_formats.as_array().size() < formats.as_array().size()) {
                auto prefer = configuration_arg(ctx.params, "prefer_multi_flv",
                                                "BiliBili");
                if (prefer.empty()) {
                    std::string dropped;
                    for (const auto& f : flv_formats.as_array()) {
                        if (!dropped.empty()) dropped += ", ";
                        dropped += bb_str(f, "format_note").value_or("") + " (" +
                                   bb_str(f, "format_id").value_or("") + ")";
                    }
                    Value kept = Value::array({});
                    for (const auto& f : formats.as_array())
                        if (!bb_truthy(f, "fragments"))
                            kept.as_array().push_back(f.deep_copy());
                    formats = kept;
                    if (!dropped.empty() && ctx.screen)
                        ctx.screen(
                            "Dropping incompatible flv format(s) " + dropped +
                            " since mp4 is available. To extract flv, pass "
                            "--extractor-args \"bilibili:prefer_multi_flv\"");
                } else {
                    long long want = int_or_none(Value(prefer[0])).value_or(-1);
                    Value kept = Value::array({});
                    for (const auto& f : formats.as_array())
                        if (bb_int(f, "quality").value_or(-2) == want)
                            kept.as_array().push_back(f.deep_copy());
                    if (kept.as_array().empty()) {
                        const Value* best = nullptr;
                        for (const auto& f : flv_formats.as_array())
                            if (!best || bb_int(f, "quality").value_or(-1) >
                                             bb_int(*best, "quality").value_or(-1))
                                best = &f;
                        if (best) kept.as_array().push_back(best->deep_copy());
                    }
                    formats = kept;
                }
            }
        }

        if (!formats.as_array().empty() &&
            bb_truthy(formats.as_array()[0], "fragments")) {
            // multi_video workaround for flv fragments (see upstream).
            Value entries = Value::array({});
            const Value* fragments = bb_get(formats.as_array()[0], "fragments");
            size_t idx = 0;
            if (fragments && fragments->is_array()) {
                for (const auto& fragment : fragments->as_array()) {
                    Value entry = Value::object({});
                    entry.set("id", Value(bb_str(metainfo, "id").value_or("") +
                                          "_" + std::to_string(idx)));
                    entry.set("title", Value(title));
                    if (const Value* hh = bb_get(metainfo, "http_headers"))
                        entry.set("http_headers", hh->deep_copy());
                    Value frag_format = fragment.deep_copy();
                    frag_format.set("downloader_options", dl_opts());
                    bb_set_str(frag_format, "format_id",
                               bb_str(formats.as_array()[0], "format_id"));
                    entry.set("formats", Value::array({frag_format}));
                    if (idx == 0) {
                        entry.set("subtitles",
                                  extract_subtitles(ctx, video_id, cid_str));
                        bb_attach_comments(ctx, entry, aid);
                    }
                    entries.as_array().push_back(entry);
                    ++idx;
                }
            }
            Value out = metainfo.deep_copy();
            out.set("_type", Value("multi_video"));
            out.set("entries", entries);
            if (const Value* tl = bb_get(play_info, "timelength"))
                bb_set_double(out, "duration", float_or_none(*tl, 1000));
            return out;
        }

        Value out = metainfo.deep_copy();
        out.set("formats", formats);
        if (const Value* tl = bb_get(play_info, "timelength"))
            bb_set_double(out, "duration", float_or_none(*tl, 1000));
        if (auto chapters = get_chapters(ctx, aid.value_or(""), cid_str))
            out.set("chapters", *chapters);
        out.set("subtitles", extract_subtitles(ctx, video_id, cid_str));
        bb_attach_comments(ctx, out, aid);
        return out;
    }
};

// ---- BiliBiliBangumiIE ----

class BiliBiliBangumiIE : public InfoExtractor, public BilibiliBase {
public:
    std::string ie_key() const override { return "BiliBiliBangumi"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?bilibili\.com/bangumi/play/ep(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string episode_id = match_id(url).value_or("");
        // geo_verification_headers() is empty (header note).
        auto webpage = ctx.webpage(url, episode_id, true);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        if (bb_contains(*webpage, "您所在的地区无法观看本片"))
            throw GeoRestrictedError("This video is restricted");
        if (bb_contains(*webpage, "正在观看预览，大会员免费看全片"))
            bb_raise_login_required("This video is for premium members only");

        std::map<std::string, std::string> hdrs = {{"Referer", url}};

        Value play_info = search_json(R"RE(playurlSSRData\s*=)RE", *webpage,
                                      "embedded page info", episode_id, "\n",
                                      R"({(?s:.+)})", false, Value());
        if (!play_info.truthy()) {
            auto api = ctx.json("https://api.bilibili.com/pgc/player/web/v2/playurl",
                                episode_id, true, std::nullopt,
                                {{"fnval", "12240"}, {"ep_id", episode_id}}, hdrs);
            play_info = api ? *api : Value::object({});
        }

        // Three known nestings (result/raw.data/data.result), see upstream.
        std::optional<long long> status_code = bb_int(play_info, "code");
        if (const Value* raw = bb_get(play_info, "raw"); raw && raw->is_object())
            play_info = raw->deep_copy();
        if (const Value* data = bb_get(play_info, "data"); data && data->is_object())
            play_info = data->deep_copy();
        if (!status_code) status_code = bb_int(play_info, "code");
        if (const Value* result = bb_get(play_info, "result");
            result && result->is_object())
            play_info = result->deep_copy();

        bool geo_blocked = false;
        if (const Value* plugins = bb_get(play_info, "plugins");
            plugins && plugins->is_array()) {
            for (const auto& plugin : plugins->as_array()) {
                if (bb_str(plugin, "name").value_or("") != "AreaLimitPanel") continue;
                if (const Value* config = bb_get(plugin, "config"))
                    if (bb_truthy(*config, "is_block")) geo_blocked = true;
            }
        }
        bool premium_only = status_code && *status_code == -10403;

        Value video_info = Value::object({});
        if (const Value* vi = bb_get(play_info, "video_info");
            vi && vi->is_object())
            video_info = vi->deep_copy();
        Value formats = extract_formats(video_info, ctx);

        if (formats.as_array().empty()) {
            if (geo_blocked)
                throw GeoRestrictedError(
                    "This video is not available from your location due to geo "
                    "restriction");
            if (premium_only || bb_contains(*webpage, "成为大会员抢先看") ||
                bb_contains(*webpage, "开通大会员观看"))
                bb_raise_login_required(
                    "This video is for premium members only");
        }

        // Python: play_check.play_detail == 'PLAY_PREVIEW' or
        // play_video_type == 'preview'.
        bool is_preview = false;
        if (const Value* check = bb_get(play_info, "play_check");
            check && bb_str(*check, "play_detail").value_or("") == "PLAY_PREVIEW")
            is_preview = true;
        if (bb_str(play_info, "play_video_type").value_or("") == "preview")
            is_preview = true;
        if (is_preview)
            bb_warn(ctx, "Only preview format is available, you have to become "
                         "a premium member to access full video. " +
                             bb_login_hint());

        auto bangumi_json = ctx.json("https://api.bilibili.com/pgc/view/web/season",
                                     episode_id, true, std::nullopt,
                                     {{"ep_id", episode_id}}, hdrs);
        Value bangumi_info = Value::object({});
        if (bangumi_json) {
            if (const Value* result = bb_get(*bangumi_json, "result");
                result && result->is_object())
                bangumi_info = result->deep_copy();
        }

        long long episode_number = 1;
        Value episode_info = Value::object({});
        {
            long long idx = 0;
            bool found = false;
            auto scan = [&](const Value* episodes) {
                if (found || !episodes || !episodes->is_array()) return;
                for (const auto& ep : episodes->as_array()) {
                    if (!ep.is_object()) continue;
                    ++idx;
                    if (bb_str_or_num(ep, "id").value_or("") == episode_id) {
                        episode_number = idx;
                        episode_info = ep.deep_copy();
                        found = true;
                        return;
                    }
                }
            };
            scan(bb_get(bangumi_info, "episodes"));
            if (const Value* sections = bb_get(bangumi_info, "section");
                sections && sections->is_array()) {
                for (const auto& section : sections->as_array())
                    scan(bb_get(section, "episodes"));
            }
        }

        std::optional<long long> season_id = bb_int(bangumi_info, "season_id");
        std::optional<long long> season_number;
        std::optional<std::string> season_title;
        if (season_id) {
            if (const Value* seasons = bb_get(bangumi_info, "seasons");
                seasons && seasons->is_array()) {
                long long idx = 0;
                for (const auto& season : seasons->as_array()) {
                    ++idx;
                    if (bb_int(season, "season_id") == season_id) {
                        season_number = idx;
                        season_title = bb_str(season, "season_title");
                        break;
                    }
                }
            }
        }

        std::optional<std::string> aid = bb_str_or_num(episode_info, "aid");

        Value out = Value::object({});
        out.set("id", Value(episode_id));
        out.set("formats", formats);
        if (const Value* series = bb_get(bangumi_info, "series")) {
            bb_set_str(out, "series", bb_str(*series, "series_title"));
            bb_set_str(out, "series_id", bb_str_or_num(*series, "series_id"));
        }
        if (auto cover = bb_str(bangumi_info, "square_cover"))
            bb_set_str(out, "thumbnail", url_or_none(*cover));
        bb_set_str(out, "episode", bb_str(episode_info, "long_title"));
        auto ep_num = bb_int(episode_info, "title");
        out.set("episode_number",
                Value(static_cast<double>(ep_num && *ep_num ? *ep_num
                                                            : episode_number)));
        bb_set_ll(out, "timestamp", bb_int(episode_info, "pub_time"));
        std::string ep_title = join_nonempty(
            {bb_str_or_num(episode_info, "title"),
             bb_str(episode_info, "long_title")},
            " ");
        if (!ep_title.empty()) out.set("title", Value(ep_title));
        out.set("episode_id", Value(episode_id));
        bb_set_str(out, "season", season_title);
        if (season_id) out.set("season_id", Value(std::to_string(*season_id)));
        bb_set_ll(out, "season_number", season_number);
        if (const Value* tl = bb_get(video_info, "timelength"))
            bb_set_double(out, "duration", float_or_none(*tl, 1000));
        out.set("subtitles",
                extract_subtitles(ctx, episode_id,
                                  bb_str_or_num(episode_info, "cid").value_or(""),
                                  aid));
        bb_attach_comments(ctx, out, aid);
        out.set("http_headers", Value::object({{"Referer", Value(url)}}));
        return out;
    }
};

// ---- BiliBiliBangumiMediaIE ----

class BiliBiliBangumiMediaIE : public InfoExtractor, public BilibiliBase {
public:
    std::string ie_key() const override { return "BiliBiliBangumiMedia"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?bilibili\.com/bangumi/media/md(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string media_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, media_id, true);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value initial_state = search_json(R"RE(window\.__INITIAL_STATE__\s*=)RE",
                                          *webpage, "initial_state", media_id);
        const Value* media_info = bb_get(initial_state, "mediaInfo");
        std::string ss_id =
            media_info ? bb_str_or_num(*media_info, "season_id").value_or("") : "";
        Value entries = get_episodes_from_season(ctx, ss_id, url);
        std::optional<std::string> title, description;
        if (media_info) {
            title = bb_str(*media_info, "title");
            description = bb_str(*media_info, "evaluate");
        }
        return playlist_result(entries, media_id, title, description);
    }
};

// ---- BiliBiliBangumiSeasonIE ----

class BiliBiliBangumiSeasonIE : public InfoExtractor, public BilibiliBase {
public:
    std::string ie_key() const override { return "BiliBiliBangumiSeason"; }
    std::string valid_url() const override {
        // Python (?x) verbose flag dropped (header note).
        return R"RE(https?://(?:www\.)?bilibili\.com/bangumi/play/ss(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string ss_id = match_id(url).value_or("");
        auto webpage = ctx.webpage(url, ss_id, true);
        if (!webpage) throw ExtractorError("Unable to download webpage");
        Value ld_json = search_json(
            R"RE(<script[^>]+type="application/ld\+json"[^>]*>)RE", *webpage,
            "info", ss_id);
        std::optional<std::string> title, description;
        if (const Value* items = bb_get(ld_json, "itemListElement");
            items && items->is_array()) {
            for (const auto& item : items->as_array()) {
                if (!item.is_object()) continue;
                title = bb_str(item, "name");
                description = bb_str(item, "description");
                break;
            }
        }
        Value entries = get_episodes_from_season(ctx, ss_id, url);
        return playlist_result(entries, ss_id, title, description);
    }
};

// ---- BilibiliCheeseBaseIE ----

struct BilibiliCheeseBase : BilibiliBase {
    // Python _extract_episode.
    Value cheese_extract_episode(ExtractContext& ctx, const Value& season_info,
                                 const std::string& ep_id) const {
        Value episode_info = Value::object({});
        if (const Value* episodes = bb_get(season_info, "episodes");
            episodes && episodes->is_array()) {
            auto want = int_or_none(Value(ep_id));
            for (const auto& ep : episodes->as_array()) {
                if (want && bb_int(ep, "id") == want) {
                    episode_info = ep.deep_copy();
                    break;
                }
            }
        }
        std::string aid = bb_str_or_num(episode_info, "aid").value_or("");
        std::string cid = bb_str_or_num(episode_info, "cid").value_or("");

        if (bb_int(episode_info, "ep_status").value_or(0) == -1)
            throw ExtractorError("This course episode is not yet available.", true);
        if (!bb_truthy(episode_info, "playable"))
            bb_raise_login_required(
                "You need to purchase the course to download this episode");

        auto play_json = ctx.json(
            "https://api.bilibili.com/pugv/player/web/playurl", ep_id, true,
            std::nullopt,
            {{"avid", aid}, {"cid", cid}, {"ep_id", ep_id},
             {"fnval", "16"}, {"fourk", "1"}},
            headers());
        Value play_info = Value::object({});
        if (play_json) {
            if (const Value* data = bb_get(*play_json, "data");
                data && data->is_object())
                play_info = data->deep_copy();
        }

        Value out = Value::object({});
        out.set("id", Value(ep_id));
        out.set("episode_id", Value(ep_id));
        out.set("formats", extract_formats(play_info, ctx));
        out.set("extractor_key", Value("BilibiliCheese"));
        out.set("extractor", Value("BilibiliCheese"));
        out.set("webpage_url",
                Value("https://www.bilibili.com/cheese/play/ep" + ep_id));
        bb_set_str(out, "episode", bb_str(episode_info, "title"));
        std::string title = join_nonempty(
            {bb_str_or_num(episode_info, "index"), bb_str(episode_info, "title")},
            " - ");
        if (!title.empty()) out.set("title", Value(title));
        bb_set_str(out, "alt_title", bb_str(episode_info, "subtitle"));
        bb_set_ll(out, "duration", bb_int(episode_info, "duration"));
        bb_set_ll(out, "episode_number", bb_int(episode_info, "index"));
        if (auto cover = bb_str(episode_info, "cover"))
            bb_set_str(out, "thumbnail", url_or_none(*cover));
        bb_set_ll(out, "timestamp", bb_int(episode_info, "release_date"));
        bb_set_ll(out, "view_count", bb_int(episode_info, "play"));
        if (const Value* up = bb_get(season_info, "up_info")) {
            bb_set_str(out, "uploader", bb_str(*up, "uname"));
            bb_set_str(out, "uploader_id", bb_str_or_num(*up, "mid"));
        }
        out.set("subtitles", extract_subtitles(ctx, ep_id, cid,
                                               aid.empty() ? std::nullopt
                                                           : std::optional<std::string>(aid)));
        bb_attach_comments(ctx, out,
                           aid.empty() ? std::nullopt
                                       : std::optional<std::string>(aid));
        Value hdrs = Value::object({});
        for (const auto& [k, v] : headers()) hdrs.set(k, Value(v));
        out.set("http_headers", hdrs);
        return out;
    }

    // Python _download_season_info.
    Value cheese_download_season_info(ExtractContext& ctx,
                                      const std::string& query_key,
                                      const std::string& video_id) const {
        auto season_json = ctx.json(
            "https://api.bilibili.com/pugv/view/web/season?" + query_key + "=" +
                video_id,
            video_id, true, std::nullopt, {}, headers());
        if (season_json) {
            if (const Value* data = bb_get(*season_json, "data");
                data && data->is_object())
                return data->deep_copy();
        }
        return Value::object({});
    }
};

// ---- BilibiliCheeseIE ----

class BilibiliCheeseIE : public InfoExtractor, public BilibiliCheeseBase {
public:
    std::string ie_key() const override { return "BilibiliCheese"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?bilibili\.com/cheese/play/ep(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string ep_id = match_id(url).value_or("");
        return cheese_extract_episode(
            ctx, cheese_download_season_info(ctx, "ep_id", ep_id), ep_id);
    }
};

// ---- BilibiliCheeseSeasonIE ----

class BilibiliCheeseSeasonIE : public InfoExtractor, public BilibiliCheeseBase {
public:
    std::string ie_key() const override { return "BilibiliCheeseSeason"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?bilibili\.com/cheese/play/ss(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string season_id = match_id(url).value_or("");
        Value season_info =
            cheese_download_season_info(ctx, "season_id", season_id);
        Value entries = Value::array({});
        if (const Value* episodes = bb_get(season_info, "episodes");
            episodes && episodes->is_array()) {
            for (const auto& ep : episodes->as_array()) {
                if (!bb_truthy(ep, "episode_can_view")) continue;
                auto ep_id = bb_str_or_num(ep, "id");
                if (!ep_id) continue;
                entries.as_array().push_back(
                    cheese_extract_episode(ctx, season_info, *ep_id));
            }
        }
        return playlist_result(entries, season_id, bb_str(season_info, "title"),
                               bb_str(season_info, "subtitle"));
    }
};

// Registration (integrator: uncomment inside all_extractors(), upstream
// order; 6 extractors in this part):
//   std::make_shared<BiliBiliIE>(),
//   std::make_shared<BiliBiliBangumiIE>(),
//   std::make_shared<BiliBiliBangumiMediaIE>(),
//   std::make_shared<BiliBiliBangumiSeasonIE>(),
//   std::make_shared<BilibiliCheeseIE>(),
//   std::make_shared<BilibiliCheeseSeasonIE>(),

// ---- bilibili.py part B (upstream lines 1331-2119): BilibiliSpaceBaseIE /
// BilibiliSpaceVideoIE / BilibiliSpaceAudioIE / BilibiliSpaceListBaseIE /
// BilibiliCollectionListIE / BilibiliSeriesListIE / BilibiliFavoritesListIE /
// BilibiliWatchlaterIE / BilibiliPlaylistIE / BilibiliCategoryIE /
// BiliBiliSearchIE / BilibiliAudioBaseIE / BilibiliAudioIE /
// BilibiliAudioAlbumIE / BiliBiliPlayerIE / BiliBiliDynamicIE ----
//
// DRAFT fragment for extractors_group32.cpp: paste inside
// `namespace ytdlp { namespace { ... } }`, after part A. Assumes the
// group30 include block (<algorithm> <cmath> <map> <regex> <set> <string>
// <utility> <vector>, extractor_common.hpp, extractor_net.hpp,
// extractor_search.hpp, traversal.hpp, utils_*.hpp) and part A's
// BilibiliBase in the same anonymous namespace:
//   static headers(); extract_formats(play_info, ctx);
//   download_playinfo(ctx, bvid, cid, headers, query, fatal);
//   sign_wbi(ctx, params, video_id); get_subtitles(ctx, video_id, cid, aid);
//   get_chapters(ctx, aid, cid); get_comments(ctx, aid); is_logged_in().
// Part B only uses sign_wbi() (SpaceVideo) of those. All free helpers are
// bb2_-prefixed. Registration lines are at the bottom (commented out).
// Registered extractors in this part: 13 (SpaceVideo, SpaceAudio,
// CollectionList, SeriesList, FavoritesList, Watchlater, Playlist,
// Category, Search, Audio, AudioAlbum, Player, Dynamic). The three bases
// (SpaceBase, SpaceListBase, AudioBase) are plain structs, not registered.
//
// Deviations from Python (also noted inline):
//  - Pagination is EAGER: InAdvancePagedList (space/collection/series)
//    and OnDemandPagedList (category) become "fetch every page now and
//    return all entries". Playlist slicing (playlist_items/playlistend)
//    therefore happens after all pages are fetched, unlike Python.
//    Category additionally reuses its page-1 response for the entries
//    (Python fetches page 1 twice: once for the count, once as entries).
//  - The injected fetcher reports no HTTP status, so SpaceVideo's
//    HTTP-412 branch cannot be distinguished; the JSON `code` branches
//    (-401/-352/other) are ported as-is.
//  - No cookie jar in ExtractContext: Watchlater's playlist id is always
//    Python's no-cookie default 'watchlater' (never the DedeUserID
//    cookie value), and Search does not set the buvid3 cookie Python
//    synthesizes when absent (a real deployment needs the fetcher's
//    cookie handling to supply buvid3, or search may be rejected).
//  - Login-required paths (private favorites -403, watchlater -101,
//    playlist -400/-403) throw ExtractorError(expected=true) with
//    Python's message; there is no raise_login_required / login hint.
//    Whether they succeed at all depends on cookies the fetcher carries.
//  - _dm_params (random browser fingerprint) is not part of the assumed
//    BilibiliBase surface; SpaceVideo sends fixed-shape dm_* values
//    instead of randomized ones (see bb2_dm_params).
//  - InfoExtractor::suitable() is not virtual, so CollectionList cannot
//    reproduce Python's suitable() exclusion of SeriesList URLs;
//    registration order must put SeriesList before CollectionList
//    (see registration note at the bottom).
//  - Null-valued keys Python would emit are dropped (group convention);
//    entries Python would crash on (missing bvid/arcurl/id) are skipped.
//  - Search stops as soon as `limit` entries are collected and does not
//    fetch further pages (Python's generator + islice is equivalent in
//    entries, but may fetch one page less/more at exact boundaries).

// ---- small Value helpers (bb2_-prefixed) ----

const Value* bb2_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> bb2_str(const Value& v, const std::string& key) {
    const Value* f = bb2_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python {str_or_none} on a possibly numeric field.
std::optional<std::string> bb2_str_or_num(const Value& v,
                                          const std::string& key) {
    const Value* f = bb2_get(v, key);
    if (!f) return std::nullopt;
    return str_or_none(*f);
}
// Python {int_or_none} on a field.
std::optional<long long> bb2_int(const Value& v, const std::string& key) {
    const Value* f = bb2_get(v, key);
    if (!f) return std::nullopt;
    return int_or_none(*f);
}
// Python {str} on a field (only strings survive; traverse_obj drops the
// rest). Same as bb2_str; kept separate for readability at call sites.
std::optional<std::string> bb2_str_only(const Value& v,
                                        const std::string& key) {
    return bb2_str(v, key);
}
std::optional<std::string> bb2_url_field(const Value& v,
                                         const std::string& key) {
    auto s = bb2_str(v, key);
    if (!s) return std::nullopt;
    return url_or_none(*s);
}
void bb2_set_str(Value& out, const std::string& key,
                 const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void bb2_set_ll(Value& out, const std::string& key,
                const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
// traverse_obj(page_data, {...}) metadata dict -> playlist_result extra.
Value bb2_playlist(const Value& entries, const std::string& playlist_id,
                   const Value& metadata = Value::object({})) {
    return playlist_result(entries, playlist_id, std::nullopt, std::nullopt,
                           false, metadata);
}
// math.ceil(entry_count / page_size); page_size<=0 is a hard error here
// (Python would ZeroDivisionError / crash on the missing keys).
long long bb2_page_count(long long entry_count, long long page_size) {
    if (page_size <= 0)
        throw ExtractorError("Failed to calculate page count");
    if (entry_count <= 0) return 0;
    return (entry_count + page_size - 1) / page_size;
}
// response['data'] of an API envelope; throws when absent (Python KeyError).
Value bb2_data(const std::optional<Value>& response) {
    if (!response) throw ExtractorError("Unable to download API response");
    const Value* data = bb2_get(*response, "data");
    if (!data) throw ExtractorError("API response has no data");
    return data->deep_copy();
}
// response['code'] as long long (nullopt when absent/non-numeric).
std::optional<long long> bb2_code(const Value& response) {
    return bb2_int(response, "code");
}
// Fixed-shape stand-in for BilibiliBaseIE._dm_params (randomized upstream;
// see header note). Keys/shapes match Python's dict.
std::map<std::string, std::string> bb2_dm_params() {
    return {
        {"dm_img_list", "[]"},
        {"dm_img_str", "Rml4ZWREbUluZ1N0cg"},
        {"dm_cover_img_str", "Rml4ZWREbUNvdmVySW1nU3Ry"},
        {"dm_img_inter",
         "{\"ds\":[],\"wh\":[6000,4920,0],\"of\":[30,30,0]}"},
    };
}
// _match_valid_url(url).group(name) with a hard error when absent.
std::string bb2_group(const std::map<std::string, std::string>& groups,
                      const std::string& name) {
    auto it = groups.find(name);
    if (it == groups.end())
        throw ExtractorError("Unable to extract " + name);
    return it->second;
}

// ---- BilibiliSpaceBaseIE ----
// Python _extract_playlist(fetch_page, get_metadata, get_entries) with
// InAdvancePagedList; eager here (see header note). fetch_page(0) is
// fetched once and reused for page 0's entries, like Python.
struct BilibiliSpaceBase : BilibiliBase {
    using FetchPage = std::function<Value(long long)>;
    using GetMetadata = std::function<Value(const Value&)>;
    using GetEntries = std::function<Value(const Value&)>;

    std::pair<Value, Value> bb2_extract_playlist(
        const FetchPage& fetch_page, const GetMetadata& get_metadata,
        const GetEntries& get_entries) {
        Value first_page = fetch_page(0);
        Value metadata = get_metadata(first_page);
        long long page_count = bb2_int(metadata, "page_count").value_or(0);
        Value entries = Value::array({});
        for (long long idx = 0; idx < page_count; ++idx) {
            Value page_entries =
                get_entries(idx == 0 ? first_page : fetch_page(idx));
            if (page_entries.is_array())
                for (const auto& e : page_entries.as_array())
                    entries.as_array().push_back(e);
        }
        return {metadata, entries};
    }
};

// ---- BilibiliSpaceVideoIE ----
class BilibiliSpaceVideoIE : public InfoExtractor, public BilibiliSpaceBase {
public:
    std::string ie_key() const override { return "BilibiliSpaceVideo"; }
    std::string valid_url() const override {
        return R"RE(https?://space\.bilibili\.com/(?P<id>\d+)(?P<video>(?:/upload)?/video)?/?(?:[?#]|$))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        std::string playlist_id = bb2_group(groups, "id");
        bool is_video_url = groups.count("video") != 0;
        if (!is_video_url && ctx.screen)
            ctx.screen(
                "A channel URL was given. Only the channel's videos will "
                "be downloaded. To download audios, add a "
                "\"/upload/audio\" to the URL");
        std::string order = "pubdate";
        QueryParams qs = parse_qs(url);
        if (const auto* o = qs.get("order"); o && !o->empty() && !(*o)[0].empty())
            order = (*o)[0];

        auto fetch_page = [&](long long page_idx) -> Value {
            std::map<std::string, std::string> query = {
                {"keyword", ""},
                {"mid", playlist_id},
                {"order", order},
                {"order_avoided", "true"},
                {"platform", "web"},
                {"pn", std::to_string(page_idx + 1)},
                {"ps", "30"},
                {"tid", "0"},
                {"web_location", "333.1387"},
                {"special_type", ""},
                {"index", "0"},
            };
            for (const auto& [k, v] : bb2_dm_params()) query[k] = v;
            // Python also maps HTTP 412 to a blocked message; the fetcher
            // reports no status, so only the JSON code branches remain.
            auto response = ctx.json(
                "https://api.bilibili.com/x/space/wbi/arc/search",
                playlist_id, true, std::nullopt,
                sign_wbi(ctx, query, playlist_id),
                {{"Referer", url},
                 {"Origin", "https://space.bilibili.com"},
                 {"Accept-Language", "en,zh-CN;q=0.9,zh;q=0.8"}});
            if (!response)
                throw ExtractorError("Unable to download space page");
            long long status_code = bb2_code(*response).value_or(0);
            if (status_code == -401)
                throw ExtractorError(
                    "Request is blocked by server (401), please wait and "
                    "try later.",
                    true);
            if (status_code == -352)
                throw ExtractorError("Request is rejected by server (352)",
                                     true);
            if (status_code != 0)
                throw ExtractorError(
                    "Request failed (" + std::to_string(status_code) +
                    "): " +
                    bb2_str(*response, "message").value_or("Unknown error"));
            return bb2_data(response);
        };
        auto get_metadata = [](const Value& page_data) {
            const Value* page = bb2_get(page_data, "page");
            long long page_size = page ? bb2_int(*page, "ps").value_or(0) : 0;
            long long entry_count =
                page ? bb2_int(*page, "count").value_or(0) : 0;
            Value metadata = Value::object({});
            metadata.set("page_count",
                         Value(static_cast<double>(
                             bb2_page_count(entry_count, page_size))));
            metadata.set("page_size",
                         Value(static_cast<double>(page_size)));
            return metadata;
        };
        auto get_entries = [](const Value& page_data) {
            Value entries = Value::array({});
            const Value* list = bb2_get(page_data, "list");
            const Value* vlist = list ? bb2_get(*list, "vlist") : nullptr;
            if (!vlist || !vlist->is_array()) return entries;
            for (const auto& entry : vlist->as_array()) {
                if (!entry.is_object()) continue;
                const Value* meta = bb2_get(entry, "meta");
                std::optional<long long> attribute =
                    meta ? bb2_int(*meta, "attribute") : std::nullopt;
                if (attribute && *attribute == 156) {
                    // Hidden-mode collection: extract as playlist instead.
                    auto mid = bb2_str_or_num(entry, "mid");
                    auto meta_id =
                        meta ? bb2_str_or_num(*meta, "id") : std::nullopt;
                    if (!mid || !meta_id) continue;
                    entries.as_array().push_back(url_result(
                        "https://space.bilibili.com/" + *mid + "/lists/" +
                            *meta_id + "?type=season",
                        std::string("BilibiliCollectionList"),
                        *mid + "_" + *meta_id));
                } else {
                    auto bvid = bb2_str(entry, "bvid");
                    if (!bvid) continue;
                    entries.as_array().push_back(url_result(
                        "https://www.bilibili.com/video/" + *bvid,
                        std::string("BiliBili"), *bvid));
                }
            }
            return entries;
        };

        auto [metadata, entries] =
            bb2_extract_playlist(fetch_page, get_metadata, get_entries);
        (void)metadata;
        return bb2_playlist(entries, playlist_id);
    }
};

// ---- BilibiliSpaceAudioIE ----
class BilibiliSpaceAudioIE : public InfoExtractor, public BilibiliSpaceBase {
public:
    std::string ie_key() const override { return "BilibiliSpaceAudio"; }
    std::string valid_url() const override {
        return R"RE(https?://space\.bilibili\.com/(?P<id>\d+)/(?:upload/)?audio)RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string playlist_id = match_id(url).value_or("");
        auto fetch_page = [&](long long page_idx) -> Value {
            auto response = ctx.json(
                "https://api.bilibili.com/audio/music-service/web/song/upper",
                playlist_id, true, std::nullopt,
                {{"uid", playlist_id},
                 {"pn", std::to_string(page_idx + 1)},
                 {"ps", "30"},
                 {"order", "1"},
                 {"jsonp", "jsonp"}});
            return bb2_data(response);
        };
        auto get_metadata = [](const Value& page_data) {
            Value metadata = Value::object({});
            metadata.set("page_count",
                         Value(static_cast<double>(
                             bb2_int(page_data, "pageCount").value_or(0))));
            metadata.set("page_size",
                         Value(static_cast<double>(
                             bb2_int(page_data, "pageSize").value_or(0))));
            return metadata;
        };
        auto get_entries = [](const Value& page_data) {
            Value entries = Value::array({});
            // data is None when the playlist is empty.
            const Value* data = bb2_get(page_data, "data");
            if (!data || !data->is_array()) return entries;
            for (const auto& entry : data->as_array()) {
                auto id = bb2_str_or_num(entry, "id");
                if (!id) continue;
                entries.as_array().push_back(url_result(
                    "https://www.bilibili.com/audio/au" + *id,
                    std::string("BilibiliAudio"), *id));
            }
            return entries;
        };
        auto [metadata, entries] =
            bb2_extract_playlist(fetch_page, get_metadata, get_entries);
        (void)metadata;
        return bb2_playlist(entries, playlist_id);
    }
};

// ---- BilibiliSpaceListBaseIE ----
struct BilibiliSpaceListBase : BilibiliSpaceBase {
    // Python _get_entries(page_data, bvid_keys, ending_key='bvid'):
    // traverse to the list at bvid_keys, yield a BiliBili url_result per
    // string ending_key. Non-string/missing ids are skipped (Python's
    // {str} filter drops them too).
    Value bb2_get_entries(const Value& page_data,
                          const std::vector<std::string>& bvid_keys,
                          const std::string& ending_key = "bvid") {
        Value entries = Value::array({});
        const Value* node = &page_data;
        for (const auto& key : bvid_keys) {
            node = node ? bb2_get(*node, key) : nullptr;
            if (!node) return entries;
        }
        if (!node->is_array()) return entries;
        for (const auto& item : node->as_array()) {
            auto bvid = bb2_str(item, ending_key);
            if (!bvid) continue;
            entries.as_array().push_back(url_result(
                "https://www.bilibili.com/video/" + *bvid,
                std::string("BiliBili"), *bvid));
        }
        return entries;
    }

    // Python _get_uploader(uid, playlist_id): space page <title> scrape,
    // fatal=False. Named group replaces Python's positional group 1.
    std::optional<std::string> bb2_get_uploader(ExtractContext& ctx,
                                                const std::string& uid,
                                                const std::string& playlist_id) {
        auto webpage = ctx.webpage("https://space.bilibili.com/" + uid,
                                   playlist_id, false);
        if (!webpage) return std::nullopt;
        SearchOpts opts;
        opts.fatal = false;
        opts.warn = ctx.warn;
        return ctx.search_group(
            {R"RE((?s)<title\b[^>]*>(?P<uploader>[^<]+)的个人空间-)RE"},
            webpage, "uploader", "uploader", opts);
    }

    // Python _extract_playlist override: page_count/page_size are popped
    // from the metadata before it becomes playlist fields.
    std::pair<Value, Value> bb2_extract_list_playlist(
        const FetchPage& fetch_page, const GetMetadata& get_metadata,
        const GetEntries& get_entries) {
        auto [metadata, entries] =
            bb2_extract_playlist(fetch_page, get_metadata, get_entries);
        metadata.erase("page_count");
        metadata.erase("page_size");
        return {metadata, entries};
    }
};

// ---- BilibiliCollectionListIE ----
// Python has two _VALID_URL patterns; joined with '|' (duplicate named
// groups mid/sid). Python's suitable() exclusion of SeriesList URLs
// cannot be ported (suitable is not virtual): register SeriesList first.
class BilibiliCollectionListIE : public InfoExtractor,
                                 public BilibiliSpaceListBase {
public:
    std::string ie_key() const override { return "BilibiliCollectionList"; }
    std::string valid_url() const override {
        return R"RE(https?://space\.bilibili\.com/(?P<mid>\d+)/channel/collectiondetail/?\?sid=(?P<sid>\d+)|https?://space\.bilibili\.com/(?P<mid2>\d+)/lists/(?P<sid2>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        // Second pattern branch uses mid2/sid2 (PyRegex named groups
        // must be unique; duplicate names made branch 1 unusable).
        auto pick = [&groups](const char* a, const char* b) {
            auto it = groups.find(a);
            if (it != groups.end() && !it->second.empty()) return it->second;
            return bb2_group(groups, b);
        };
        std::string mid = pick("mid", "mid2");
        std::string sid = pick("sid", "sid2");
        std::string playlist_id = mid + "_" + sid;

        auto fetch_page = [&](long long page_idx) -> Value {
            auto response = ctx.json(
                "https://api.bilibili.com/x/polymer/web-space/"
                "seasons_archives_list",
                playlist_id, true, std::nullopt,
                {{"mid", mid},
                 {"season_id", sid},
                 {"page_num", std::to_string(page_idx + 1)},
                 {"page_size", "30"}},
                {{"Referer", url}});
            return bb2_data(response);
        };
        auto get_metadata = [&](const Value& page_data) {
            const Value* page = bb2_get(page_data, "page");
            long long page_size =
                page ? bb2_int(*page, "page_size").value_or(0) : 0;
            long long entry_count =
                page ? bb2_int(*page, "total").value_or(0) : 0;
            Value metadata = Value::object({});
            metadata.set("page_count",
                         Value(static_cast<double>(
                             bb2_page_count(entry_count, page_size))));
            metadata.set("page_size",
                         Value(static_cast<double>(page_size)));
            bb2_set_str(metadata, "uploader",
                        bb2_get_uploader(ctx, mid, playlist_id));
            const Value* meta = bb2_get(page_data, "meta");
            if (meta) {
                bb2_set_str(metadata, "title", bb2_str_only(*meta, "name"));
                bb2_set_str(metadata, "description",
                            bb2_str_only(*meta, "description"));
                bb2_set_str(metadata, "uploader_id",
                            bb2_str_or_num(*meta, "mid"));
                bb2_set_ll(metadata, "timestamp", bb2_int(*meta, "ptime"));
                bb2_set_str(metadata, "thumbnail",
                            bb2_url_field(*meta, "cover"));
            }
            return metadata;
        };
        auto get_entries = [&](const Value& page_data) {
            return bb2_get_entries(page_data, {"archives"});
        };
        auto [metadata, entries] =
            bb2_extract_list_playlist(fetch_page, get_metadata, get_entries);
        return bb2_playlist(entries, playlist_id, metadata);
    }
};

// ---- BilibiliSeriesListIE ----
class BilibiliSeriesListIE : public InfoExtractor,
                             public BilibiliSpaceListBase {
public:
    std::string ie_key() const override { return "BilibiliSeriesList"; }
    std::string valid_url() const override {
        return R"RE(https?://space\.bilibili\.com/(?P<mid>\d+)/channel/seriesdetail/?\?\bsid=(?P<sid>\d+)|https?://space\.bilibili\.com/(?P<mid2>\d+)/lists/(?P<sid2>\d+)/?\?(?:[^#]+&)?type=series(?:[&#]|$))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        // Second pattern branch uses mid2/sid2 (PyRegex named groups
        // must be unique; duplicate names made branch 1 unusable).
        auto pick = [&groups](const char* a, const char* b) {
            auto it = groups.find(a);
            if (it != groups.end() && !it->second.empty()) return it->second;
            return bb2_group(groups, b);
        };
        std::string mid = pick("mid", "mid2");
        std::string sid = pick("sid", "sid2");
        std::string playlist_id = mid + "_" + sid;

        // Playlist meta is fetched separately, fatal=False upstream.
        Value playlist_meta = Value::object({});
        auto meta_response = ctx.json(
            "https://api.bilibili.com/x/series/series?series_id=" + sid,
            playlist_id, false);
        if (meta_response) {
            const Value* data = bb2_get(*meta_response, "data");
            const Value* meta = data ? bb2_get(*data, "meta") : nullptr;
            if (meta) {
                bb2_set_str(playlist_meta, "title",
                            bb2_str_only(*meta, "name"));
                bb2_set_str(playlist_meta, "description",
                            bb2_str_only(*meta, "description"));
                bb2_set_str(playlist_meta, "uploader_id",
                            bb2_str_or_num(*meta, "mid"));
                bb2_set_ll(playlist_meta, "timestamp",
                           bb2_int(*meta, "ctime"));
                bb2_set_ll(playlist_meta, "modified_timestamp",
                           bb2_int(*meta, "mtime"));
            }
        }

        auto fetch_page = [&](long long page_idx) -> Value {
            auto response = ctx.json(
                "https://api.bilibili.com/x/series/archives", playlist_id,
                true, std::nullopt,
                {{"mid", mid},
                 {"series_id", sid},
                 {"pn", std::to_string(page_idx + 1)},
                 {"ps", "30"}},
                {{"Referer", url}});
            return bb2_data(response);
        };
        auto get_metadata = [&](const Value& page_data) {
            const Value* page = bb2_get(page_data, "page");
            long long page_size =
                page ? bb2_int(*page, "size").value_or(0) : 0;
            long long entry_count =
                page ? bb2_int(*page, "total").value_or(0) : 0;
            Value metadata = Value::object({});
            metadata.set("page_count",
                         Value(static_cast<double>(
                             bb2_page_count(entry_count, page_size))));
            metadata.set("page_size",
                         Value(static_cast<double>(page_size)));
            bb2_set_str(metadata, "uploader",
                        bb2_get_uploader(ctx, mid, playlist_id));
            for (const auto& [k, v] : playlist_meta.as_object())
                metadata.set(k, v);
            return metadata;
        };
        auto get_entries = [&](const Value& page_data) {
            return bb2_get_entries(page_data, {"archives"});
        };
        auto [metadata, entries] =
            bb2_extract_list_playlist(fetch_page, get_metadata, get_entries);
        return bb2_playlist(entries, playlist_id, metadata);
    }
};

// ---- BilibiliFavoritesListIE ----
class BilibiliFavoritesListIE : public InfoExtractor,
                                public BilibiliSpaceListBase {
public:
    std::string ie_key() const override { return "BilibiliFavoritesList"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:space\.bilibili\.com/\d+/favlist/?\?fid=|(?:www\.)?bilibili\.com/medialist/detail/ml)(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string fid = match_id(url).value_or("");
        auto list_info = ctx.json(
            "https://api.bilibili.com/x/v3/fav/resource/list?media_id=" +
                fid + "&pn=1&ps=20",
            fid);
        if (!list_info)
            throw ExtractorError("Unable to download favlist metadata");
        if (bb2_code(*list_info).value_or(0) == -403)
            throw ExtractorError(
                "This is a private favorites list. You need to log in as "
                "its owner",
                true);
        auto ids_response = ctx.json(
            "https://api.bilibili.com/x/v3/fav/resource/ids?media_id=" + fid,
            fid);
        if (!ids_response)
            throw ExtractorError("Unable to download favlist entries");
        Value entries = bb2_get_entries(*ids_response, {"data"});

        Value metadata = Value::object({});
        const Value* data = bb2_get(*list_info, "data");
        const Value* info = data ? bb2_get(*data, "info") : nullptr;
        if (info) {
            bb2_set_str(metadata, "title", bb2_str_only(*info, "title"));
            bb2_set_str(metadata, "description",
                        bb2_str_only(*info, "intro"));
            const Value* upper = bb2_get(*info, "upper");
            if (upper) {
                bb2_set_str(metadata, "uploader",
                            bb2_str_only(*upper, "name"));
                bb2_set_str(metadata, "uploader_id",
                            bb2_str_or_num(*upper, "mid"));
            }
            bb2_set_ll(metadata, "timestamp", bb2_int(*info, "ctime"));
            bb2_set_ll(metadata, "modified_timestamp",
                       bb2_int(*info, "mtime"));
            bb2_set_str(metadata, "thumbnail",
                        bb2_url_field(*info, "cover"));
            const Value* cnt = bb2_get(*info, "cnt_info");
            if (cnt) {
                bb2_set_ll(metadata, "view_count", bb2_int(*cnt, "play"));
                bb2_set_ll(metadata, "like_count",
                           bb2_int(*cnt, "thumb_up"));
            }
        }
        return bb2_playlist(entries, fid, metadata);
    }
};

// ---- BilibiliWatchlaterIE ----
// Playlist id: Python uses the DedeUserID cookie, defaulting to
// 'watchlater'; no cookie jar here, so always the default (header note).
class BilibiliWatchlaterIE : public InfoExtractor,
                              public BilibiliSpaceListBase {
public:
    std::string ie_key() const override { return "BilibiliWatchlater"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?bilibili\.com/watchlater/?(?:[?#]|$))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        (void)url;
        std::string list_id = "watchlater";
        auto info = ctx.json(
            "https://api.bilibili.com/x/v2/history/toview/web?jsonp=jsonp",
            list_id);
        if (!info) throw ExtractorError("Unable to download watchlater list");
        if (bb2_code(*info).value_or(0) == -101)
            throw ExtractorError(
                "You need to login to access your watchlater list", true);
        Value entries = bb2_get_entries(*info, {"data", "list"});
        return playlist_result(entries, list_id,
                               std::string("稍后再看"));
    }
};

// ---- BilibiliPlaylistIE ----
class BilibiliPlaylistIE : public InfoExtractor,
                           public BilibiliSpaceListBase {
public:
    std::string ie_key() const override { return "BilibiliPlaylist"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?bilibili\.com/(?:medialist/play|list)/(?P<id>\w+))RE";
    }

    // Python _extract_medialist: cursor pagination via last entry's id,
    // ending_key='bv_id'; eager here.
    Value bb2_extract_medialist(ExtractContext& ctx,
                                std::map<std::string, std::string> query,
                                const std::string& list_id) {
        Value entries = Value::array({});
        for (long long page_num = 1;; ++page_num) {
            auto response = ctx.json(
                "https://api.bilibili.com/x/v2/medialist/resource/list",
                list_id, true, std::nullopt, query);
            Value page_data = bb2_data(response);
            Value page_entries =
                bb2_get_entries(page_data, {"media_list"}, "bv_id");
            for (const auto& e : page_entries.as_array())
                entries.as_array().push_back(e);
            const Value* media_list = bb2_get(page_data, "media_list");
            if (media_list && media_list->is_array() &&
                !media_list->as_array().empty()) {
                auto last_id =
                    bb2_str_or_num(media_list->as_array().back(), "id");
                if (last_id) query["oid"] = *last_id;
            }
            const Value* has_more = bb2_get(page_data, "has_more");
            if (!has_more || !has_more->truthy()) break;
        }
        return entries;
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string list_id = match_id(url).value_or("");
        std::optional<std::string> bvid;
        QueryParams qs = parse_qs(url);
        if (const auto* b = qs.get("bvid"); b && !b->empty() && !(*b)[0].empty())
            bvid = (*b)[0];
        if (!yes_playlist(ctx.params, list_id, bvid, Value(), "playlist",
                          "video", ctx.screen))
            return url_result("https://www.bilibili.com/video/" +
                                  bvid.value_or(""),
                              std::string("BiliBili"));

        auto webpage = ctx.webpage(url, list_id);
        if (!webpage) throw ExtractorError("Unable to download playlist page");
        Value initial_state = search_json(
            R"RE(window\.__INITIAL_STATE__\s*=)RE", webpage, "initial state",
            list_id, "", R"({(?s:.+)})", true, std::nullopt, nullptr,
            ctx.warn);

        // traverse_obj(initial_state, (('error', 'listError'), all,
        // lambda _, v: v['code'], any)): first of error/listError with a
        // truthy code.
        const Value* error = nullptr;
        for (const char* key : {"error", "listError"}) {
            const Value* candidate = bb2_get(initial_state, key);
            if (candidate && candidate->is_object()) {
                auto code = bb2_code(*candidate);
                if (code && *code != 0) {
                    error = candidate;
                    break;
                }
            }
        }
        if (error && bb2_code(*error).value_or(0) != 200) {
            auto error_code = bb2_int(*error, "trueCode");
            if (error_code && *error_code == -400 && list_id == "watchlater")
                throw ExtractorError(
                    "You need to login to access your watchlater playlist",
                    true);
            if (error_code && *error_code == -403)
                throw ExtractorError(
                    "This is a private playlist. You need to login as its "
                    "owner",
                    true);
            if (error_code && *error_code == 11010)
                throw ExtractorError("Playlist is no longer available", true);
            throw ExtractorError(
                "Could not access playlist: " +
                (error_code ? std::to_string(*error_code)
                            : std::string("None")) +
                " " + bb2_str(*error, "message").value_or("None"));
        }

        const Value* playlist = bb2_get(initial_state, "playlist");
        auto type = playlist ? bb2_int(*playlist, "type") : std::nullopt;
        auto biz_id = playlist ? bb2_int(*playlist, "id") : std::nullopt;
        std::map<std::string, std::string> query = {
            {"ps", "20"}, {"with_current", "False"}};
        if (type) query["type"] = std::to_string(*type);
        if (biz_id) query["biz_id"] = std::to_string(*biz_id);
        if (auto tid = bb2_int(initial_state, "tid"))
            query["tid"] = std::to_string(*tid);
        if (auto sort_field = bb2_int(initial_state, "sortFiled"))
            query["sort_field"] = std::to_string(*sort_field);
        // ('desc', {bool_or_none}, {str_or_none}, {str.lower})
        if (const Value* desc = bb2_get(initial_state, "desc")) {
            if (auto b = bool_or_none(*desc))
                query["desc"] = *b ? "true" : "false";
        }
        if (!type || !biz_id)
            throw ExtractorError("Unable to extract playlist type/id");

        Value metadata = Value::object({});
        metadata.set("id", Value(std::to_string(*type) + "_" +
                                 std::to_string(*biz_id)));
        const Value* info = bb2_get(initial_state, "mediaListInfo");
        if (info) {
            bb2_set_str(metadata, "title", bb2_str_only(*info, "title"));
            const Value* upper = bb2_get(*info, "upper");
            if (upper) {
                bb2_set_str(metadata, "uploader",
                            bb2_str_only(*upper, "name"));
                bb2_set_str(metadata, "uploader_id",
                            bb2_str_or_num(*upper, "mid"));
            }
            // ('ctime', {int_or_none}, filter): 0 is dropped.
            if (auto ctime = bb2_int(*info, "ctime"); ctime && *ctime != 0)
                metadata.set("timestamp",
                             Value(static_cast<double>(*ctime)));
            bb2_set_str(metadata, "thumbnail",
                        bb2_url_field(*info, "cover"));
        }
        Value entries = bb2_extract_medialist(ctx, query, list_id);
        return playlist_result(entries, std::nullopt, std::nullopt,
                               std::nullopt, false, metadata);
    }
};

// ---- BilibiliCategoryIE ----
// Python IE_NAME='Bilibili category extractor'; ie_key stays the class
// name minus IE per port convention. OnDemandPagedList -> eager.
class BilibiliCategoryIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "BilibiliCategory"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?bilibili\.com/v/[a-zA-Z]+/[a-zA-Z]+)RE";
    }

    Value bb2_fetch_page(ExtractContext& ctx, const std::string& api_url,
                         const std::string& query, long long page_num,
                         long long num_pages) {
        (void)num_pages;  // only used in Python's download note
        auto response = ctx.json(api_url, query, true, std::nullopt,
                                 {{"Search_key", query},
                                  {"pn", std::to_string(page_num)}});
        if (!response)
            throw ExtractorError("Unable to download category page");
        const Value* data = bb2_get(*response, "data");
        const Value* archives = data ? bb2_get(*data, "archives") : nullptr;
        if (!archives || !archives->is_array() ||
            archives->as_array().empty())
            throw ExtractorError("Failed to retrieve video list for page " +
                                 std::to_string(page_num));
        Value entries = Value::array({});
        for (const auto& video : archives->as_array()) {
            auto bvid = bb2_str(video, "bvid");
            if (!bvid) continue;
            entries.as_array().push_back(url_result(
                "https://www.bilibili.com/video/" + *bvid,
                std::string("BiliBili"), *bvid));
        }
        return entries;
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        // urllib.parse.urlparse(url).path.split('/')[2:4]
        std::string path = url;
        size_t scheme = path.find("://");
        if (scheme != std::string::npos) {
            size_t slash = path.find('/', scheme + 3);
            path = slash == std::string::npos ? "/" : path.substr(slash);
        }
        size_t qmark = path.find_first_of("?#");
        if (qmark != std::string::npos) path = path.substr(0, qmark);
        std::vector<std::string> parts;
        size_t start = 0;
        while (start <= path.size()) {
            size_t slash = path.find('/', start);
            parts.push_back(path.substr(
                start, slash == std::string::npos ? std::string::npos
                                                  : slash - start));
            if (slash == std::string::npos) break;
            start = slash + 1;
        }
        if (parts.size() < 4)
            throw ExtractorError("Unable to extract category");
        std::string category = parts[2];
        std::string subcategory = parts[3];
        std::string query = category + ": " + subcategory;

        // rid_map: categories -> subcategories -> RIDs (upstream, only
        // kichiku is supported).
        static const std::map<std::string,
                              std::map<std::string, long long>>
            rid_map = {{"kichiku",
                        {{"mad", 26},
                         {"manual_vocaloid", 126},
                         {"guide", 22},
                         {"theatre", 216},
                         {"course", 127}}}};
        auto cat_it = rid_map.find(category);
        if (cat_it == rid_map.end())
            throw ExtractorError("The category " + category +
                                 " isn't supported. Supported categories: "
                                 "['kichiku']");
        auto sub_it = cat_it->second.find(subcategory);
        if (sub_it == cat_it->second.end())
            throw ExtractorError(
                "The subcategory " + subcategory +
                " isn't supported for this category. Supported "
                "subcategories: ['mad', 'manual_vocaloid', 'guide', "
                "'theatre', 'course']");
        long long rid_value = sub_it->second;

        std::string api_url =
            "https://api.bilibili.com/x/web-interface/newlist?rid=" +
            std::to_string(rid_value) + "&type=1&ps=20&jsonp=jsonp";
        auto page_json = ctx.json(api_url, query, true, std::nullopt,
                                  {{"Search_key", query}, {"pn", "1"}});
        if (!page_json)
            throw ExtractorError("Unable to download category page");
        const Value* data = bb2_get(*page_json, "data");
        const Value* page = data ? bb2_get(*data, "page") : nullptr;
        std::optional<long long> count =
            page ? bb2_int(*page, "count") : std::nullopt;
        std::optional<long long> size =
            page ? bb2_int(*page, "size") : std::nullopt;
        if (!count || !size || *size == 0)
            throw ExtractorError(
                "Failed to calculate either page count or size");
        long long num_pages = bb2_page_count(*count, *size);

        // Eager: fetch all pages now. Page 1's response is reused for its
        // entries (Python's OnDemandPagedList refetches it).
        Value entries = Value::array({});
        for (long long page_num = 1; page_num <= num_pages; ++page_num) {
            Value page_entries;
            if (page_num == 1) {
                const Value* archives =
                    data ? bb2_get(*data, "archives") : nullptr;
                if (!archives || !archives->is_array() ||
                    archives->as_array().empty())
                    throw ExtractorError(
                        "Failed to retrieve video list for page 1");
                page_entries = Value::array({});
                for (const auto& video : archives->as_array()) {
                    auto bvid = bb2_str(video, "bvid");
                    if (!bvid) continue;
                    page_entries.as_array().push_back(url_result(
                        "https://www.bilibili.com/video/" + *bvid,
                        std::string("BiliBili"), *bvid));
                }
            } else {
                page_entries =
                    bb2_fetch_page(ctx, api_url, query, page_num, num_pages);
            }
            for (const auto& e : page_entries.as_array())
                entries.as_array().push_back(e);
        }
        return playlist_result(entries, query, query);
    }
};

// ---- BiliBiliSearchIE ----
// SearchInfoExtractor: bilisearch[N|all]:query. Python synthesizes a
// buvid3 cookie when absent; no cookie jar here (see header note).
class BiliBiliSearchIE : public SearchInfoExtractor {
public:
    std::string ie_key() const override { return "BiliBiliSearch"; }
    std::string search_key() const override { return "bilisearch"; }
    double max_results() const override { return 100000; }

    std::vector<Value> search_results(const std::string& query,
                                      ExtractContext& ctx,
                                      long long limit) override {
        std::vector<Value> out;
        for (long long page_num = 1;; ++page_num) {
            if (limit >= 0 && static_cast<long long>(out.size()) >= limit)
                break;
            auto response = ctx.json(
                "https://api.bilibili.com/x/web-interface/search/type",
                query, true, std::nullopt,
                {{"Search_key", query},
                 {"keyword", query},
                 {"page", std::to_string(page_num)},
                 {"context", ""},
                 {"duration", "0"},
                 {"tids_2", ""},
                 {"__refresh__", "true"},
                 {"search_type", "video"},
                 {"tids", "0"},
                 {"highlight", "1"}});
            if (!response) break;
            const Value* data = bb2_get(*response, "data");
            const Value* videos = data ? bb2_get(*data, "result") : nullptr;
            if (!videos || !videos->is_array() ||
                videos->as_array().empty())
                break;
            for (const auto& video : videos->as_array()) {
                if (limit >= 0 &&
                    static_cast<long long>(out.size()) >= limit)
                    break;
                auto arcurl = bb2_str(video, "arcurl");
                auto aid = bb2_str_or_num(video, "aid");
                if (!arcurl || !aid) continue;
                out.push_back(url_result(*arcurl, std::string("BiliBili"),
                                         *aid));
            }
        }
        return out;
    }
};

// ---- BilibiliAudioBaseIE ----
struct BilibiliAudioBase : BilibiliBase {
    // Python _call_api(path, sid, query=None)['data'].
    Value bb2_call_api(ExtractContext& ctx, const std::string& path,
                       const std::string& sid,
                       std::map<std::string, std::string> query = {}) {
        if (query.empty()) query = {{"sid", sid}};
        auto response = ctx.json(
            "https://www.bilibili.com/audio/music-service-c/web/" + path,
            sid, true, std::nullopt, query);
        return bb2_data(response);
    }
};

// ---- BilibiliAudioIE ----
class BilibiliAudioIE : public InfoExtractor, public BilibiliAudioBase {
public:
    std::string ie_key() const override { return "BilibiliAudio"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?bilibili\.com/audio/au(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string au_id = match_id(url).value_or("");
        Value play_data = bb2_call_api(ctx, "url", au_id);
        const Value* cdns = bb2_get(play_data, "cdns");
        if (!cdns || !cdns->is_array() || cdns->as_array().empty() ||
            !cdns->as_array()[0].is_string())
            throw ExtractorError("Unable to extract audio URL");
        Value format = Value::object({});
        format.set("url", cdns->as_array()[0]);
        bb2_set_ll(format, "filesize", bb2_int(play_data, "size"));
        format.set("vcodec", Value("none"));
        // BilibiliBaseIE._DL_OPTS = {'http_chunk_size': 10 << 20}
        format.set("downloader_options",
                   Value::object({{"http_chunk_size",
                                   Value(static_cast<double>(10 << 20))}}));
        format.set("http_headers",
                   Value::object({{"Referer", Value(url)}}));
        Value formats = Value::array({format});

        Value song = bb2_call_api(ctx, "song/info", au_id);
        auto title = bb2_str(song, "title");
        if (!title) throw ExtractorError("Unable to extract song title");
        const Value* statistic = bb2_get(song, "statistic");

        Value out = Value::object({});
        out.set("id", Value(au_id));
        out.set("title", Value(*title));
        out.set("formats", formats);
        bb2_set_str(out, "artist", bb2_str(song, "author"));
        if (statistic)
            bb2_set_ll(out, "comment_count",
                       bb2_int(*statistic, "comment"));
        bb2_set_str(out, "description", bb2_str(song, "intro"));
        bb2_set_ll(out, "duration", bb2_int(song, "duration"));
        if (auto lyric = bb2_str(song, "lyric"); lyric && !lyric->empty()) {
            // Python emits {'origin': [{'url': lyric}]} with no ext; the
            // framework fills ext='lrc' later.
            out.set("subtitles",
                    Value::object(
                        {{"origin",
                          Value::array({Value::object(
                              {{"url", Value(*lyric)}})})}}));
        }
        bb2_set_str(out, "thumbnail", bb2_str(song, "cover"));
        bb2_set_ll(out, "timestamp", bb2_int(song, "passtime"));
        bb2_set_str(out, "uploader", bb2_str(song, "uname"));
        if (statistic)
            bb2_set_ll(out, "view_count", bb2_int(*statistic, "play"));
        return out;
    }
};

// ---- BilibiliAudioAlbumIE ----
class BilibiliAudioAlbumIE : public InfoExtractor, public BilibiliAudioBase {
public:
    std::string ie_key() const override { return "BilibiliAudioAlbum"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?bilibili\.com/audio/am(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string am_id = match_id(url).value_or("");
        Value songs = bb2_call_api(ctx, "song/of-menu", am_id,
                                   {{"sid", am_id}, {"pn", "1"}, {"ps", "100"}});
        // _call_api already unwrapped ['data']; Python then takes ['data']
        // again: song/of-menu's data is {'data': [songs]}.
        const Value* song_list = bb2_get(songs, "data");
        Value entries = Value::array({});
        if (song_list && song_list->is_array()) {
            for (const auto& song : song_list->as_array()) {
                auto sid = bb2_str_or_num(song, "id");
                if (!sid) continue;
                entries.as_array().push_back(url_result(
                    "https://www.bilibili.com/audio/au" + *sid,
                    std::string("BilibiliAudio"), *sid));
            }
        }
        if (!entries.as_array().empty()) {
            Value album_data = bb2_call_api(ctx, "menu/info", am_id);
            auto album_title = bb2_str(album_data, "title");
            if (album_title && !album_title->empty()) {
                for (auto& entry : entries.as_array())
                    entry.set("album", Value(*album_title));
                return playlist_result(entries, am_id, album_title,
                                       bb2_str(album_data, "intro"));
            }
        }
        return playlist_result(entries, am_id);
    }
};

// ---- BiliBiliPlayerIE ----
class BiliBiliPlayerIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "BiliBiliPlayer"; }
    std::string valid_url() const override {
        return R"RE(https?://player\.bilibili\.com/player\.html\?.*?\baid=(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        (void)ctx;
        std::string video_id = match_id(url).value_or("");
        return url_result("http://www.bilibili.tv/video/av" + video_id + "/",
                          std::string("BiliBili"), video_id);
    }
};

// ---- BiliBiliDynamicIE ----
class BiliBiliDynamicIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "BiliBiliDynamic"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:t\.bilibili\.com|(?:www\.)?bilibili\.com/opus)/(?P<id>\d+))RE";
    }
    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string post_id = match_id(url).value_or("");
        auto post_data = ctx.json(
            "https://api.bilibili.com/x/polymer/web-dynamic/v1/detail",
            post_id, true, std::nullopt, {{"id", post_id}});
        if (!post_data)
            throw ExtractorError("Unable to download dynamic post");
        // traverse_obj(post_data, ('data', 'item', (None, 'orig'),
        //   'modules', 'module_dynamic',
        //   (('major', ('archive', 'pgc')),
        //    ('additional', ('reserve', 'common'))),
        //   'jump_url', {url_or_none}, any, {proto_relative_url}))
        std::optional<std::string> video_url;
        const Value* data = bb2_get(*post_data, "data");
        const Value* item = data ? bb2_get(*data, "item") : nullptr;
        std::vector<const Value*> nodes;
        if (item) {
            nodes.push_back(item);
            if (const Value* orig = bb2_get(*item, "orig"))
                nodes.push_back(orig);
        }
        const std::pair<const char*, std::vector<const char*>> branches[] = {
            {"major", {"archive", "pgc"}},
            {"additional", {"reserve", "common"}},
        };
        for (const Value* node : nodes) {
            if (video_url) break;
            const Value* modules = bb2_get(*node, "modules");
            const Value* dynamic =
                modules ? bb2_get(*modules, "module_dynamic") : nullptr;
            if (!dynamic) continue;
            for (const auto& [branch, kinds] : branches) {
                if (video_url) break;
                const Value* branch_v = bb2_get(*dynamic, branch);
                if (!branch_v) continue;
                for (const char* kind : kinds) {
                    const Value* kind_v = bb2_get(*branch_v, kind);
                    if (!kind_v) continue;
                    if (auto jump = bb2_url_field(*kind_v, "jump_url")) {
                        video_url = proto_relative_url(*jump);
                        break;
                    }
                }
            }
        }
        if (!video_url ||
            (suitable(*video_url) &&
             match_id(*video_url).value_or("") == post_id))
            throw ExtractorError("No valid video URL found", true);
        return url_result(*video_url);
    }
};

// Registration (upstream order; paste into register_group32_extractors).
// NOTE: BilibiliSeriesListIE must actually be registered BEFORE
// BilibiliCollectionListIE in C++ — Python relies on CollectionList's
// suitable() override to reject series URLs, which cannot be ported
// (suitable() is not virtual), and CollectionList's lists/<sid> pattern
// also matches series URLs.
//   out.push_back(std::make_shared<BilibiliSpaceVideoIE>());
//   out.push_back(std::make_shared<BilibiliSpaceAudioIE>());
//   out.push_back(std::make_shared<BilibiliCollectionListIE>());
//   out.push_back(std::make_shared<BilibiliSeriesListIE>());
//   out.push_back(std::make_shared<BilibiliFavoritesListIE>());
//   out.push_back(std::make_shared<BilibiliWatchlaterIE>());
//   out.push_back(std::make_shared<BilibiliPlaylistIE>());
//   out.push_back(std::make_shared<BilibiliCategoryIE>());
//   out.push_back(std::make_shared<BiliBiliSearchIE>());
//   out.push_back(std::make_shared<BilibiliAudioIE>());
//   out.push_back(std::make_shared<BilibiliAudioAlbumIE>());
//   out.push_back(std::make_shared<BiliBiliPlayerIE>());
//   out.push_back(std::make_shared<BiliBiliDynamicIE>());

// ---- bilibili.py (part C, upstream lines 2120-2677):
// BiliIntlBaseIE / BiliIntlIE / BiliIntlSeriesIE / BiliLiveIE ----
//
// DRAFT fragment for extractors_group32.cpp: paste inside
// `namespace ytdlp { namespace { ... } }`. Assumes the group30 include
// block (<algorithm> <cctype> <cmath> <cstdio> <cstdlib> <cstring>
// <ctime> <map> <regex> <set> <sstream> <string> <utility> <vector>,
// extractor_common.hpp, extractor_net.hpp, traversal.hpp,
// utils_date.hpp, utils_errors.hpp, utils_html.hpp, utils_misc.hpp,
// utils_parse.hpp, utils_str.hpp, utils_url.hpp) and extractor_base.hpp
// via the group header. All helpers are bb3_-prefixed so they cannot
// collide with parts A/B. BiliIntl/BiliLive do NOT inherit the part-A
// BilibiliBase upstream, so nothing from it is used here. Registration
// lines are at the bottom (commented out, upstream order).
//
// Scope notes / deviations from Python:
//  - No appkey/appsecret signing exists in this upstream range (the
//    intl gateway and live APIs are called unsigned), so there is no
//    credential constant to placeholder. _perform_login (netrc +
//    RSA-encrypted password POST to passport.bilibili.tv) is NOT
//    ported: ExtractContext carries no credentials/cookies. Login-
//    required API codes still raise, geo codes still raise
//    GeoRestrictedError; authenticated extraction is unavailable.
//  - _call_api fatal handling is two-layered upstream and kept so:
//    the download itself is fatal unless fatal=False was passed,
//    while a nonzero API `code` only raises when fatal=True was
//    passed (no caller in this range passes it, so code errors warn
//    and `data` is still returned). Where Python would then crash on
//    None (e.g. _get_formats indexing ['playurl']), this port throws
//    ExtractorError with the errnote instead.
//  - The injected fetcher reports no HTTP status, so download
//    failures are indistinguishable (404 vs geo-block vs network).
//  - Comments: Python returns a __post_extractor callable, which a
//    Value cannot carry. Here comments are fetched eagerly into
//    'comments' when params['getcomments'] (or 'get_comments') is
//    truthy, mirroring extract_comments' gating. Pagination is
//    capped at 100 pages per level (Python recurses unboundedly).
//  - Subtitles follow extract_subtitles gating: only fetched when
//    params['writesubtitles'] or params['listsubtitles'] is truthy;
//    otherwise 'subtitles' is {} (group30 precedent).
//  - _search_json_ld has no shared port yet and is omitted from the
//    webpage-metadata merge (title/description fallbacks from
//    bstar-meta classes / og: meta are kept). _search_nuxt_data is
//    called with its default traverse (Python passes traverse=None
//    with context '__initialState'); the __INITIAL_DATA__/__STATE__
//    path is tried first exactly like upstream.
//  - Null-valued keys Python would emit are dropped (group28/30
//    convention), except 'chapters' which stays null when absent.
//  - BiliLive formats are emitted exactly as upstream builds them
//    (host + base_url + extra, ext = format_name, e.g. flv/ts);
//    upstream does NOT expand HLS via _extract_m3u8_formats and has
//    no danmaku subtitle in this range, so neither is added here.
//    'timestamp' comes from the LAST getRoomPlayInfo response
//    (qn=30000), as upstream reuses the loop variable.
//  - _HEADERS (Referer) is sent on intl API/webpage fetches and
//    returned as http_headers, like upstream.

const char* const bb3_intl_api_url = "https://api.bilibili.tv/intl/gateway";

// ---- small Value helpers (bb3_-prefixed) ----

const Value* bb3_get(const Value& v, const std::string& key) {
    if (!v.is_object()) return nullptr;
    return v.find(key);
}
std::optional<std::string> bb3_str(const Value& v, const std::string& key) {
    const Value* f = bb3_get(v, key);
    if (f && f->is_string()) return f->as_string();
    return std::nullopt;
}
// Python `d.get(k) or fallback` on a string field.
std::optional<std::string> bb3_str_or(const Value& v, const std::string& key) {
    auto s = bb3_str(v, key);
    if (s && !s->empty()) return s;
    return std::nullopt;
}
bool bb3_truthy(const Value& v, const std::string& key) {
    const Value* f = bb3_get(v, key);
    return f && f->truthy();
}
void bb3_warn(ExtractContext& ctx, const std::string& msg) {
    if (ctx.warn) ctx.warn(msg);
}
void bb3_set_str(Value& out, const std::string& key,
                 const std::optional<std::string>& v) {
    if (v) out.set(key, Value(*v));
}
void bb3_set_ll(Value& out, const std::string& key,
                const std::optional<long long>& v) {
    if (v) out.set(key, Value(static_cast<double>(*v)));
}
// Copy a field verbatim when present and non-null (Python dict value).
void bb3_copy(Value& out, const Value& src, const std::string& src_key,
              const std::string& dst_key) {
    const Value* f = bb3_get(src, src_key);
    if (f && !f->is_null()) out.set(dst_key, f->deep_copy());
}
void bb3_copy(Value& out, const Value& src, const std::string& key) {
    bb3_copy(out, src, key, key);
}
// unified_timestamp() on a string-or-number field.
std::optional<long long> bb3_timestamp(const Value& v, const std::string& key) {
    const Value* f = bb3_get(v, key);
    if (!f || f->is_null()) return std::nullopt;
    if (f->is_number()) return int_or_none(*f);
    if (f->is_string() && !f->as_string().empty())
        return unified_timestamp(f->as_string());
    return std::nullopt;
}
bool bb3_param_truthy(ExtractContext& ctx, const std::string& key) {
    const Value* f = ctx.params.find(key);
    return f && f->truthy();
}
std::map<std::string, std::string> bb3_intl_headers() {
    return {{"Referer", "https://www.bilibili.tv/"}};
}

// ---- BiliIntlBaseIE (plain struct, not registered) ----

struct BiliIntlBaseIE {
    // Python: _call_api. download_fatal mirrors _download_json's fatal
    // (True unless fatal=False was passed); code_fatal mirrors
    // kwargs.get('fatal') for the nonzero-code branch. Returns `data`
    // (nullopt when absent/null or the non-fatal download failed).
    std::optional<Value> bb3_call_api(
        ExtractContext& ctx, const std::string& ie_name,
        const std::string& endpoint,
        const std::optional<std::string>& video_id,
        const std::map<std::string, std::string>& query = {},
        bool download_fatal = true, bool code_fatal = false,
        const std::string& errnote = "Unable to download JSON metadata") const {
        auto json = ctx.json(std::string(bb3_intl_api_url) + endpoint, video_id,
                             download_fatal, errnote, query,
                             bb3_intl_headers());
        if (!json) return std::nullopt;  // non-fatal download failure
        const Value* code_v = bb3_get(*json, "code");
        std::optional<long long> code =
            code_v ? int_or_none(*code_v) : std::nullopt;
        if (code && *code != 0) {
            if (*code == 10004004 || *code == 10004005 || *code == 10023006)
                throw ExtractorError("Login required", true, "", video_id,
                                     ie_name);
            if (*code == 10004001)
                throw GeoRestrictedError(
                    "This video is not available from your location due to "
                    "geo restriction");
            auto message = bb3_str_or(*json, "message");
            std::string errmsg = errnote;
            if (message && std::to_string(*code) != *message)
                errmsg = errnote + ": " + ie_name + " said: " + *message;
            if (code_fatal) throw ExtractorError(errmsg, false, "", video_id);
            bb3_warn(ctx, errmsg);
        }
        const Value* data = bb3_get(*json, "data");
        if (!data || data->is_null()) return std::nullopt;
        return data->deep_copy();
    }

    // Python: json2srt. Lines with falsy content/from/to are dropped
    // (note: from=0 is falsy upstream and is dropped too).
    static std::string bb3_json2srt(const Value& json) {
        std::string out;
        const Value* body = bb3_get(json, "body");
        if (!body || !body->is_array()) return out;
        int i = 0;
        for (const auto& line : body->as_array()) {
            if (!bb3_truthy(line, "content") || !bb3_truthy(line, "from") ||
                !bb3_truthy(line, "to"))
                continue;
            const Value* from_v = bb3_get(line, "from");
            const Value* to_v = bb3_get(line, "to");
            auto from = from_v ? float_or_none(*from_v) : std::nullopt;
            auto to = to_v ? float_or_none(*to_v) : std::nullopt;
            auto content = bb3_str(line, "content");
            if (!from || !to || !content) continue;
            if (!out.empty()) out += "\n\n";
            out += std::to_string(++i) + "\n" + srt_subtitles_timecode(*from) +
                   " --> " + srt_subtitles_timecode(*to) + "\n" + *content;
        }
        return out;
    }

    // Python: _get_subtitles(ep_id=..., aid=...).
    Value bb3_get_subtitles(ExtractContext& ctx, const std::string& ie_name,
                            const std::optional<std::string>& ep_id,
                            const std::optional<std::string>& aid) const {
        std::optional<std::string> video_id = ep_id ? ep_id : aid;
        std::map<std::string, std::string> query = {
            {"platform", "web"}, {"s_locale", "en_US"}};
        if (ep_id) query["episode_id"] = *ep_id;
        if (aid) query["aid"] = *aid;
        auto sub_json = bb3_call_api(ctx, ie_name, "/web/v2/subtitle", video_id,
                                     query, /*download_fatal=*/false, false,
                                     "Unable to download subtitles list");
        Value subtitles = Value::object({});
        if (!sub_json) return subtitles;
        std::set<std::string> fetched_urls;
        // traverse_obj(sub_json, (('subtitles', 'video_subtitle'), ...))
        for (const char* list_key : {"subtitles", "video_subtitle"}) {
            const Value* list = bb3_get(*sub_json, list_key);
            if (!list || !list->is_array()) continue;
            for (const auto& sub : list->as_array()) {
                if (!sub.is_object()) continue;
                // traverse_obj(sub, ((None, 'ass', 'srt'), 'url', {url_or_none}))
                std::vector<std::optional<std::string>> urls;
                urls.push_back(bb3_str(sub, "url"));
                for (const char* sub_key : {"ass", "srt"}) {
                    const Value* nested = bb3_get(sub, sub_key);
                    urls.push_back(nested ? bb3_str(*nested, "url")
                                          : std::nullopt);
                }
                for (const auto& raw_url : urls) {
                    if (!raw_url) continue;
                    auto url = url_or_none(*raw_url);
                    if (!url || fetched_urls.count(*url)) continue;
                    fetched_urls.insert(*url);
                    std::string sub_ext =
                        determine_ext(*url).value_or("unknown_video");
                    std::string sub_lang =
                        bb3_str_or(sub, "lang_key").value_or("en");
                    Value* lang_list = subtitles.find(sub_lang);
                    if (!lang_list) {
                        subtitles.set(sub_lang, Value::array({}));
                        lang_list = subtitles.find(sub_lang);
                    }
                    if (sub_ext == "ass") {
                        Value entry = Value::object({});
                        entry.set("ext", Value("ass"));
                        entry.set("url", Value(*url));
                        lang_list->as_array().push_back(entry);
                    } else if (sub_ext == "json") {
                        auto sub_data = ctx.json(
                            *url, video_id, /*fatal=*/false,
                            std::string("Unable to download subtitles"), {},
                            bb3_intl_headers());
                        if (sub_data) {
                            Value entry = Value::object({});
                            entry.set("ext", Value("srt"));
                            entry.set("data", Value(bb3_json2srt(*sub_data)));
                            lang_list->as_array().push_back(entry);
                        }
                    } else {
                        bb3_warn(ctx, "Unexpected subtitle extension");
                    }
                }
            }
        }
        return subtitles;
    }

    // Python: _get_formats(ep_id=..., aid=...). Separate video/audio
    // mp4 formats (dash-style), no HLS expansion upstream.
    Value bb3_get_formats(ExtractContext& ctx, const std::string& ie_name,
                          const std::optional<std::string>& ep_id,
                          const std::optional<std::string>& aid) const {
        std::optional<std::string> video_id = ep_id ? ep_id : aid;
        std::map<std::string, std::string> query = {{"platform", "web"}};
        if (ep_id) query["ep_id"] = *ep_id;
        if (aid) query["aid"] = *aid;
        auto data = bb3_call_api(ctx, ie_name, "/web/playurl", video_id, query,
                                 true, false, "Unable to download video formats");
        const Value* playurl = data ? bb3_get(*data, "playurl") : nullptr;
        if (!playurl || !playurl->is_object())
            throw ExtractorError("Unable to download video formats", false, "",
                                 video_id);
        Value formats = Value::array({});
        if (const Value* videos = bb3_get(*playurl, "video");
            videos && videos->is_array()) {
            for (const auto& vid : videos->as_array()) {
                const Value* res = bb3_get(vid, "video_resource");
                const Value* info = bb3_get(vid, "stream_info");
                if (!res || !bb3_truthy(*res, "url")) continue;
                Value fmt = Value::object({});
                bb3_copy(fmt, *res, "url");
                fmt.set("ext", Value("mp4"));
                if (info) bb3_copy(fmt, *info, "desc_words", "format_note");
                bb3_copy(fmt, *res, "width");
                bb3_copy(fmt, *res, "height");
                bb3_copy(fmt, *res, "bandwidth", "vbr");
                fmt.set("acodec", Value("none"));
                bb3_copy(fmt, *res, "codecs", "vcodec");
                bb3_copy(fmt, *res, "size", "filesize");
                formats.as_array().push_back(fmt);
            }
        }
        if (const Value* audios = bb3_get(*playurl, "audio_resource");
            audios && audios->is_array()) {
            for (const auto& aud : audios->as_array()) {
                if (!bb3_truthy(aud, "url")) continue;
                Value fmt = Value::object({});
                bb3_copy(fmt, aud, "url");
                fmt.set("ext", Value("mp4"));
                bb3_copy(fmt, aud, "bandwidth", "abr");
                bb3_copy(fmt, aud, "codecs", "acodec");
                fmt.set("vcodec", Value("none"));
                bb3_copy(fmt, aud, "size", "filesize");
                formats.as_array().push_back(fmt);
            }
        }
        return formats;
    }

    // Python: _parse_video_metadata.
    static Value bb3_parse_video_metadata(const Value& video_data) {
        Value out = Value::object({});
        auto title = bb3_str_or(video_data, "title_display");
        if (!title) title = bb3_str(video_data, "title");
        bb3_set_str(out, "title", title);
        bb3_copy(out, video_data, "desc", "description");
        bb3_copy(out, video_data, "cover", "thumbnail");
        bb3_set_ll(out, "timestamp",
                   bb3_timestamp(video_data, "formatted_pub_date"));
        // int_or_none(_search_regex(r'^E(\d+)(?:$| - )', title_display))
        std::string title_display =
            bb3_str(video_data, "title_display").value_or("");
        static const std::regex ep_re(R"(^E(\d+)(?:$| - ))");
        std::smatch m;
        if (std::regex_search(title_display, m, ep_re))
            out.set("episode_number",
                    Value(static_cast<double>(std::stoll(m[1].str()))));
        return out;
    }

    // Python: _entries' episode list fetch, shared by BiliIntlIE's
    // non-Bstation fallback and BiliIntlSeriesIE._entries.
    std::optional<Value> bb3_episodes(ExtractContext& ctx,
                                      const std::string& ie_name,
                                      const std::string& season_id,
                                      const std::string& video_id) const {
        return bb3_call_api(
            ctx, ie_name,
            "/web/v2/ogv/play/episodes?season_id=" + season_id +
                "&platform=web",
            video_id);
    }
    // traverse_obj(data, ('sections', ..., 'episodes', ...), dict)
    static std::vector<Value> bb3_episode_list(const Value& data) {
        std::vector<Value> episodes;
        const Value* sections = bb3_get(data, "sections");
        if (!sections || !sections->is_array()) return episodes;
        for (const auto& section : sections->as_array()) {
            const Value* eps = bb3_get(section, "episodes");
            if (!eps || !eps->is_array()) continue;
            for (const auto& ep : eps->as_array())
                if (ep.is_object()) episodes.push_back(ep.deep_copy());
        }
        return episodes;
    }
};

// ---- BiliIntlIE ----

class BiliIntlIE : public InfoExtractor, public BiliIntlBaseIE {
public:
    std::string ie_key() const override { return "BiliIntl"; }
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?bili(?:bili\.tv|intl\.com)/(?:[a-zA-Z]{2}/)?(play/(?P<season_id>\d+)/(?P<ep_id>\d+)|video/(?P<aid>\d+)))RE";
    }

    // Python: _make_url (also used by BiliIntlSeriesIE._entries).
    static std::string bb3_make_url(const std::string& video_id,
                                    const std::optional<std::string>& series_id) {
        if (series_id)
            return "https://www.bilibili.tv/en/play/" + *series_id + "/" +
                   video_id;
        return "https://www.bilibili.tv/en/video/" + video_id;
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        auto groups = match_valid_url(url).first;
        auto group = [&groups](const std::string& name)
            -> std::optional<std::string> {
            auto it = groups.find(name);
            if (it == groups.end() || it->second.empty()) return std::nullopt;
            return it->second;
        };
        auto season_id = group("season_id");
        auto ep_id = group("ep_id");
        auto aid = group("aid");
        std::string video_id = ep_id ? *ep_id : aid.value_or("");

        Value chapters;  // null unless skip info present
        if (ep_id) {
            auto intro = bb3_call_api(
                ctx, ie_key(),
                "/web/v2/ogv/play/episode?episode_id=" + *ep_id +
                    "&platform=web",
                video_id, {}, /*download_fatal=*/false);
            const Value* skip = intro ? bb3_get(*intro, "skip") : nullptr;
            if (skip && skip->truthy()) {
                // float_or_none(ms, 1000): milliseconds -> seconds.
                auto secs = [&skip](const std::string& key) {
                    const Value* f = bb3_get(*skip, key);
                    return f ? float_or_none(*f, 1000) : std::nullopt;
                };
                auto chapter = [&secs](const std::string& start_key,
                                       const std::string& end_key,
                                       const std::string& title) {
                    Value ch = Value::object({});
                    if (auto s = secs(start_key)) ch.set("start_time", Value(*s));
                    if (auto e = secs(end_key)) ch.set("end_time", Value(*e));
                    ch.set("title", Value(title));
                    return ch;
                };
                chapters = Value::array({
                    chapter("opening_start_time", "opening_end_time", "Intro"),
                    chapter("ending_start_time", "ending_end_time", "Outro"),
                });
            }
        }

        Value out = Value::object({});
        out.set("id", Value(video_id));
        Value metadata = bb3_extract_video_metadata(ctx, url, video_id, season_id);
        for (const auto& kv : metadata.as_object()) out.set(kv.first, kv.second);
        out.set("formats", bb3_get_formats(ctx, ie_key(), ep_id, aid));
        // Python: extract_subtitles (gated; see header note).
        Value subtitles = Value::object({});
        if (bb3_param_truthy(ctx, "writesubtitles") ||
            bb3_param_truthy(ctx, "listsubtitles"))
            subtitles = bb3_get_subtitles(ctx, ie_key(), ep_id, aid);
        out.set("subtitles", subtitles);
        out.set("chapters", chapters);
        // Python: __post_extractor = extract_comments(...) (eager; see
        // header note).
        if (bb3_param_truthy(ctx, "getcomments") ||
            bb3_param_truthy(ctx, "get_comments"))
            out.set("comments", bb3_get_comments(ctx, video_id, ep_id));
        Value headers = Value::object({});
        headers.set("Referer", Value("https://www.bilibili.tv/"));
        out.set("http_headers", headers);
        return out;
    }

private:
    // Python: _extract_video_metadata.
    Value bb3_extract_video_metadata(
        ExtractContext& ctx, const std::string& url,
        const std::string& video_id,
        const std::optional<std::string>& season_id) const {
        auto [clean_url, smuggled] = unsmuggle_url(url, Value::object({}));
        if (smuggled && bb3_truthy(*smuggled, "title"))
            return smuggled->deep_copy();

        auto webpage = ctx.webpage(clean_url, video_id, true, std::nullopt, {},
                                   bb3_intl_headers());
        std::string page = webpage.value_or("");
        Value initial_data = search_json(
            R"(window\.__INITIAL_(?:DATA|STATE)__\s*=)", page, "preload state",
            video_id, "", R"({(?s:.+)})", /*fatal=*/false,
            Value::object({}), nullptr, nullptr);
        if (!initial_data.truthy()) {
            // Python: _search_nuxt_data(..., '__initialState',
            // fatal=False, traverse=None); see header note.
            try {
                initial_data = search_nuxt_data(page, video_id,
                                                "__initialState", false,
                                                nullptr);
            } catch (const ExtractorError&) {
                initial_data = Value::object({});
            }
        }
        Value video_data = Value::object({});
        // traverse_obj(initial_data, ('OgvVideo', 'epDetail'),
        //              ('UgcVideo', 'videoData'), ('ugc', 'archive'))
        const char* paths[][2] = {{"OgvVideo", "epDetail"},
                                  {"UgcVideo", "videoData"},
                                  {"ugc", "archive"}};
        for (const auto& path : paths) {
            const Value* outer = bb3_get(initial_data, path[0]);
            const Value* inner = outer ? bb3_get(*outer, path[1]) : nullptr;
            if (inner && inner->is_object() && inner->truthy()) {
                video_data = inner->deep_copy();
                break;
            }
        }

        if (season_id && !video_data.truthy()) {
            // Non-Bstation layout, read through episode list.
            auto season_json =
                bb3_episodes(ctx, ie_key(), *season_id, video_id);
            if (season_json) {
                for (const auto& episode : bb3_episode_list(*season_json)) {
                    const Value* ep = bb3_get(episode, "episode_id");
                    auto ep_str = ep ? str_or_none(*ep) : std::nullopt;
                    if (ep_str && *ep_str == video_id) {
                        video_data = episode;
                        break;
                    }
                }
            }
        }

        // merge_dicts(_parse_video_metadata(video_data),
        //             {bstar-meta / og: fallbacks},
        //             _search_json_ld(...)  // omitted, see header)
        Value fallback = Value::object({});
        SearchOpts o;
        o.fatal = false;
        o.warn = nullptr;
        auto title = get_element_by_class("bstar-meta__title", page);
        if (!title || title->empty())
            title = html_search_meta({"og:title"}, page, std::nullopt, o);
        bb3_set_str(fallback, "title", title);
        auto description = get_element_by_class("bstar-meta__desc", page);
        if (!description || description->empty())
            description =
                html_search_meta({"og:description"}, page, std::nullopt, o);
        bb3_set_str(fallback, "description", description);
        return merge_dicts({bb3_parse_video_metadata(video_data), fallback});
    }

    // One comment dict from a reply object (root or nested reply).
    static Value bb3_comment(const Value& reply, bool is_root) {
        Value out = Value::object({});
        const Value* member = bb3_get(reply, "member");
        const Value* content = bb3_get(reply, "content");
        if (member) {
            bb3_copy(out, *member, "name", "author");
            bb3_copy(out, *member, "mid", "author_id");
            bb3_copy(out, *member, "face", "author_thumbnail");
        }
        if (content) bb3_copy(out, *content, "message", "text");
        bb3_copy(out, reply, "rpid", "id");
        const Value* like = bb3_get(reply, "like_count");
        bb3_set_ll(out, "like_count", like ? int_or_none(*like) : std::nullopt);
        if (!is_root) bb3_copy(out, reply, "parent");
        bb3_set_ll(out, "timestamp", bb3_timestamp(reply, "ctime_text"));
        if (is_root)
            out.set("author_is_uploader",
                    Value(member && bb3_truthy(*member, "type")));
        return out;
    }

    // Python: _get_comments_reply (recursive, capped; see header).
    void bb3_comments_reply(ExtractContext& ctx, Value& comments,
                            const std::string& root_id, long long next_id,
                            const std::string& display_id, int depth) const {
        if (depth > 100) return;
        auto raw = ctx.json(
            "https://api.bilibili.tv/reply/web/detail", display_id, true,
            std::nullopt,
            {{"platform", "web"},
             {"ps", "20"},
             {"root", root_id},
             {"next", std::to_string(next_id)}},
            bb3_intl_headers());
        if (!raw) return;
        const Value* data = bb3_get(*raw, "data");
        const Value* replies = data ? bb3_get(*data, "replies") : nullptr;
        if (replies && replies->is_array())
            for (const auto& reply : replies->as_array())
                comments.as_array().push_back(bb3_comment(reply, false));
        const Value* cursor = data ? bb3_get(*data, "cursor") : nullptr;
        if (cursor && !bb3_truthy(*cursor, "is_end")) {
            const Value* next = bb3_get(*cursor, "next");
            auto next_ll = next ? int_or_none(*next) : std::nullopt;
            bb3_comments_reply(ctx, comments, root_id, next_ll.value_or(0),
                               display_id, depth + 1);
        }
    }

    // Python: _get_comments.
    Value bb3_get_comments(ExtractContext& ctx, const std::string& video_id,
                           const std::optional<std::string>& ep_id) const {
        Value comments = Value::array({});
        for (int page = 0; page < 100; ++page) {
            auto raw = ctx.json(
                "https://api.bilibili.tv/reply/web/root", video_id, true,
                std::nullopt,
                {{"platform", "web"},
                 {"pn", std::to_string(page)},
                 {"ps", "20"},
                 {"oid", video_id},
                 {"type", ep_id ? "3" : "1"},  // 1: UGC, 3: series
                 {"sort_type", "1"}},          // 1: best, 2: recent
                bb3_intl_headers());
            if (!raw) break;
            const Value* data = bb3_get(*raw, "data");
            const Value* replies = data ? bb3_get(*data, "replies") : nullptr;
            if (replies && replies->is_array()) {
                for (const auto& reply : replies->as_array()) {
                    comments.as_array().push_back(bb3_comment(reply, true));
                    if (bb3_truthy(reply, "count")) {
                        const Value* rpid = bb3_get(reply, "rpid");
                        auto root_id = rpid ? str_or_none(*rpid) : std::nullopt;
                        if (root_id)
                            bb3_comments_reply(ctx, comments, *root_id, 0,
                                               video_id, 0);
                    }
                }
            }
            const Value* cursor = data ? bb3_get(*data, "cursor") : nullptr;
            if (!cursor || bb3_truthy(*cursor, "is_end")) break;
        }
        return comments;
    }
};

// ---- BiliIntlSeriesIE ----

class BiliIntlSeriesIE : public InfoExtractor, public BiliIntlBaseIE {
public:
    std::string ie_key() const override { return "BiliIntlSeries"; }  // IE_NAME is biliIntl:series
    std::string valid_url() const override {
        return R"RE(https?://(?:www\.)?bili(?:bili\.tv|intl\.com)/(?:[a-zA-Z]{2}/)?(?:play|media)/(?P<id>\d+)/?(?:[?#]|$))RE";
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string series_id = match_id(url).value_or("");
        auto data = bb3_call_api(ctx, ie_key(),
                                 "/web/v2/ogv/play/season_info?season_id=" +
                                     series_id + "&platform=web",
                                 series_id);
        Value season = Value::object({});
        if (data) {
            const Value* s = bb3_get(*data, "season");
            if (s && s->is_object()) season = s->deep_copy();
        }
        // _entries: episode list -> smuggled url_results.
        Value entries = Value::array({});
        auto episodes_data = bb3_episodes(ctx, ie_key(), series_id, series_id);
        if (episodes_data) {
            for (const auto& episode : bb3_episode_list(*episodes_data)) {
                const Value* ep = bb3_get(episode, "episode_id");
                auto episode_id = ep ? str_or_none(*ep) : std::nullopt;
                if (!episode_id) continue;  // Python would KeyError
                entries.as_array().push_back(url_result(
                    smuggle_url(BiliIntlIE::bb3_make_url(*episode_id, series_id),
                                bb3_parse_video_metadata(episode)),
                    std::string("BiliIntl"), *episode_id));
            }
        }
        Value extra = Value::object({});
        Value categories = Value::array({});
        if (const Value* styles = bb3_get(season, "styles");
            styles && styles->is_array()) {
            for (const auto& style : styles->as_array()) {
                const Value* t = bb3_get(style, "title");
                auto title = t ? str_or_none(*t) : std::nullopt;
                if (title) categories.as_array().push_back(Value(*title));
            }
        }
        extra.set("categories", categories);
        auto thumbnail = bb3_str(season, "horizontal_cover");
        bb3_set_str(extra, "thumbnail",
                    thumbnail ? url_or_none(*thumbnail) : std::nullopt);
        // parse_count(series_info.get('view'))
        std::optional<long long> view_count;
        if (const Value* view = bb3_get(season, "view")) {
            if (view->is_string()) view_count = parse_count(view->as_string());
            else view_count = int_or_none(*view);
        }
        bb3_set_ll(extra, "view_count", view_count);
        return playlist_result(entries, series_id, bb3_str(season, "title"),
                               bb3_str(season, "description"), false, extra);
    }
};

// ---- BiliLiveIE ----

class BiliLiveIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "BiliLive"; }
    std::string valid_url() const override {
        return R"RE(https?://live\.bilibili\.com/(?:blanc/)?(?P<id>\d+))RE";
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string room_id = match_id(url).value_or("");
        Value room_data = bb3_live_call_api(ctx, "room/v1/Room/get_info",
                                            room_id, {{"id", room_id}});
        const Value* live_status = bb3_get(room_data, "live_status");
        auto status = live_status ? int_or_none(*live_status) : std::nullopt;
        if (status && *status == 0)
            throw ExtractorError("Streamer is not live", true, "", room_id);

        Value formats = Value::array({});
        Value stream_data = Value::object({});
        for (const auto& lf : bb3_live_formats()) {
            const int qn = lf.qn;
            stream_data = bb3_live_call_api(
                ctx, "xlive/web-room/v2/index/getRoomPlayInfo", room_id,
                {{"room_id", room_id},
                 {"qn", std::to_string(qn)},
                 {"codec", "0,1"},
                 {"format", "0,2"},
                 {"mask", "0"},
                 {"no_playurl", "0"},
                 {"platform", "web"},
                 {"protocol", "0,1"}});
            // traverse_obj(stream_data, ('playurl_info', 'playurl',
            //              'stream', ..., 'format', ...))
            const Value* info = bb3_get(stream_data, "playurl_info");
            const Value* playurl = info ? bb3_get(*info, "playurl") : nullptr;
            const Value* streams = playurl ? bb3_get(*playurl, "stream") : nullptr;
            if (!streams || !streams->is_array()) continue;
            for (const auto& stream : streams->as_array()) {
                const Value* fmts = bb3_get(stream, "format");
                if (!fmts || !fmts->is_array()) continue;
                for (const auto& fmt : fmts->as_array())
                    bb3_live_parse_formats(formats, qn, lf.format_id, lf.format_note,
                                           fmt);
            }
        }

        Value out = Value::object({});
        out.set("id", Value(room_id));
        bb3_copy(out, room_data, "title");
        bb3_copy(out, room_data, "description");
        bb3_copy(out, room_data, "user_cover", "thumbnail");
        // stream_data is the last (qn=30000) response, as upstream.
        bb3_copy(out, stream_data, "live_time", "timestamp");
        out.set("formats", formats);
        out.set("is_live", Value(true));
        Value headers = Value::object({});
        headers.set("Referer", Value(url));
        out.set("http_headers", headers);
        return out;
    }

private:
    // Python: _FORMATS (insertion order = quality order).
    struct Bb3LiveFormat { int qn; const char* format_id; const char* format_note; };
    static const std::vector<Bb3LiveFormat>& bb3_live_formats() {
        static const std::vector<Bb3LiveFormat> f = {
            {80, "low", "流畅"},
            {150, "high_res", "高清"},
            {250, "ultra_high_res", "超清"},
            {400, "blue_ray", "蓝光"},
            {10000, "source", "原画"},
            {20000, "4K", "4K"},
            {30000, "dolby", "杜比"},
        };
        return f;
    }
    // Python: _quality = qualities(list(_FORMATS)) -> index of qn.
    static int bb3_live_quality(int qn) {
        std::vector<std::string> ids;
        for (const auto& lf : bb3_live_formats())
            ids.push_back(std::to_string(lf.qn));
        return qualities_quality(ids, std::to_string(qn));
    }

    // Python: _call_api. Returns data or {}.
    static Value bb3_live_call_api(
        ExtractContext& ctx, const std::string& path,
        const std::string& room_id,
        const std::map<std::string, std::string>& query) {
        auto result = ctx.json("https://api.live.bilibili.com/" + path, room_id,
                               true, std::nullopt, query, {});
        if (!result) throw ExtractorError("Unable to download JSON metadata");
        const Value* code_v = bb3_get(*result, "code");
        auto code = code_v ? int_or_none(*code_v) : std::nullopt;
        if (!code || *code != 0)
            throw ExtractorError(
                bb3_str_or(*result, "message")
                    .value_or("Unable to download JSON metadata"),
                false, "", room_id);
        const Value* data = bb3_get(*result, "data");
        if (!data || !data->truthy()) return Value::object({});
        return data->deep_copy();
    }

    // Python: _parse_formats(qn, fmt).
    static void bb3_live_parse_formats(Value& formats, int qn,
                                       const char* format_id,
                                       const char* format_note,
                                       const Value& fmt) {
        const Value* codecs = bb3_get(fmt, "codec");
        if (!codecs || !codecs->is_array()) return;
        for (const auto& codec : codecs->as_array()) {
            const Value* current = bb3_get(codec, "current_qn");
            auto current_qn = current ? int_or_none(*current) : std::nullopt;
            if (!current_qn || *current_qn != qn) continue;
            const Value* url_infos = bb3_get(codec, "url_info");
            if (!url_infos || !url_infos->is_array()) continue;
            std::string base_url = bb3_str(codec, "base_url").value_or("");
            for (const auto& url_info : url_infos->as_array()) {
                Value out = Value::object({});
                out.set("url", Value(bb3_str(url_info, "host").value_or("") +
                                     base_url +
                                     bb3_str(url_info, "extra").value_or("")));
                bb3_copy(out, fmt, "format_name", "ext");
                bb3_copy(out, codec, "codec_name", "vcodec");
                out.set("quality", Value(bb3_live_quality(qn)));
                out.set("format_id", Value(format_id));
                out.set("format_note", Value(format_note));
                formats.as_array().push_back(out);
            }
        }
    }
};

// Registration (paste into register_group32_extractors, upstream order;
// BiliIntlSeries' play/<id> pattern is $-anchored so it cannot shadow
// BiliIntl's play/<season>/<ep>):
//   out.push_back(std::make_shared<BiliIntlIE>());
//   out.push_back(std::make_shared<BiliIntlSeriesIE>());
//   out.push_back(std::make_shared<BiliLiveIE>());

}  // namespace

void register_group32_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    // Upstream order, except BilibiliSeriesList before
    // BilibiliCollectionList (see part B note: suitable() override
    // cannot be ported). Registration order is load-bearing.
    out.push_back(std::make_shared<BiliBiliIE>());
    out.push_back(std::make_shared<BiliBiliBangumiIE>());
    out.push_back(std::make_shared<BiliBiliBangumiMediaIE>());
    out.push_back(std::make_shared<BiliBiliBangumiSeasonIE>());
    out.push_back(std::make_shared<BilibiliCheeseIE>());
    out.push_back(std::make_shared<BilibiliCheeseSeasonIE>());
    out.push_back(std::make_shared<BilibiliSpaceVideoIE>());
    out.push_back(std::make_shared<BilibiliSpaceAudioIE>());
    out.push_back(std::make_shared<BilibiliSeriesListIE>());
    out.push_back(std::make_shared<BilibiliCollectionListIE>());
    out.push_back(std::make_shared<BilibiliFavoritesListIE>());
    out.push_back(std::make_shared<BilibiliWatchlaterIE>());
    out.push_back(std::make_shared<BilibiliPlaylistIE>());
    out.push_back(std::make_shared<BilibiliCategoryIE>());
    out.push_back(std::make_shared<BiliBiliSearchIE>());
    out.push_back(std::make_shared<BilibiliAudioIE>());
    out.push_back(std::make_shared<BilibiliAudioAlbumIE>());
    out.push_back(std::make_shared<BiliBiliPlayerIE>());
    out.push_back(std::make_shared<BiliBiliDynamicIE>());
    out.push_back(std::make_shared<BiliIntlIE>());
    out.push_back(std::make_shared<BiliIntlSeriesIE>());
    out.push_back(std::make_shared<BiliLiveIE>());
}

}  // namespace ytdlp
