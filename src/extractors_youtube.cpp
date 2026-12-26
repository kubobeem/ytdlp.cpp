// YoutubeIE: port of the video-extraction path of
// yt_dlp/extractor/youtube/_video.py (upstream HEAD 2dac3f3 /
// 2026.12.06 per cpp/README.md; the yt-dlp-src tree in this workspace
// only carries test/testdata, so _VALID_URL/client order follow the
// documented upstream shape, simplified where noted).
//
// Strategy (measured 2026-12-25 against dQw4w9WgXcQ, no login/cookie):
// POST youtubei/v1/player with the ios client, then android_vr.
// (ios first: measured 2026-12-25, android_vr format URLs answered
// 403 on download from this network while ios URLs served 206.)
// Both returned playabilityStatus=OK with 27 formats, every format
// carrying a plain `url` (no signatureCipher, no `n` query param, no
// PO token), so the base path needs no sig/n solving. Web/mweb/tv
// clients without a signatureTimestamp return UNPLAYABLE "The page
// needs to be reloaded"; with the player JS signatureTimestamp,
// tv_samsung and web_safari answer OK and are merged in through
// the sig/n solver below.
//
// API key: none is embedded in source. The player endpoint answered
// without a `key` parameter for both clients above. Only when every
// keyless attempt fails at the fetch/parse level (or returns OK with
// no formats) do we fetch the watch page and reuse the
// INNERTUBE_API_KEY found in its ytcfg at runtime, passed via
// FetchRequest.query; the value is never stored in source or logs.
//
// Deviations from upstream _real_extract:
// - No webpage/next/engagement-panel download: like_count,
//   comment_count, chapters, heatmap, channel_follower_count and the
//   @handle uploader_id are absent. Metadata comes from the player
//   response (videoDetails + microformat) only.
// - Sig/n solving is wired for two extra clients merged into the
//   ios/android_vr result: tv_samsung (every format is
//   signatureCipher with an `n` param) and web_safari (HLS
//   manifest with an `/n/` challenge, pre-merged formats). Both
//   need the player JS (signatureTimestamp + decipher code), so
//   enrichment fetches the embed page and player JS, solves via
//   the built-in JS interpreter when the player carries classic
//   decipher functions and via sandboxed deno otherwise, and is
//   skipped entirely when deno is unavailable (unless
//   YTDLP_CPP_YT_SIG=jsinterp forces the interpreter path) or
//   YTDLP_CPP_NO_YT_SIG is set. The generated deno harness is
//   cached for 12h under ~/.cache/ytdlp-cpp (disable with
//   YTDLP_CPP_YT_SIG_NOCACHE). Measured 2026-12-26 on
//   dQw4w9WgXcQ: 30 formats -> 37 (itag 18 cipher-solved, HLS
//   91-96 n-solved), downloads verified. PO tokens are not
//   fetched: none of these clients required one as measured; if
//   that changes, affected formats will fail downstream instead
//   of being dropped here.
// - ios HLS manifest formats are only fetched when no https
//   format was usable (live streams); upstream also merges them
//   for VOD, which would add ~17 more formats here.
// - Subtitles: one vtt entry per caption track (upstream emits
//   several fmt variants); translated tracks are not requested.
// - _VALID_URL covers youtube.com / youtube-nocookie.com /
//   youtubekids.com (any subdomain) and youtu.be; upstream's long
//   Invidious/Piped mirror host list is not reproduced.
// - Age-gated / login-required / private / unavailable videos raise
//   ExtractorError with the playability reason; no bypass is tried.
#include "extractors_youtube.hpp"

#include <algorithm>
#include <array>
#include <chrono>
#include <cstdlib>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

#include "jsinterp.hpp"
#include "jsruntime.hpp"
#include "process_runner.hpp"
#include "safe_parse.hpp"
#include "utils_errors.hpp"
#include "youtube_base.hpp"
#include "youtube_video.hpp"

namespace ytdlp {
namespace {

const Value* dig(const Value& v, std::initializer_list<const char*> ks) {
    const Value* p = &v;
    for (auto k : ks) {
        if (!p) return nullptr;
        p = p->find(k);
    }
    return p;
}
std::optional<std::string> dig_str(const Value& v,
                                   std::initializer_list<const char*> ks) {
    const Value* p = dig(v, ks);
    if (p && p->is_string() && !p->as_string().empty()) return p->as_string();
    return std::nullopt;
}
std::optional<double> dig_num(const Value& v,
                              std::initializer_list<const char*> ks) {
    const Value* p = dig(v, ks);
    if (!p) return std::nullopt;
    if (p->is_number()) return p->as_number();
    if (p->is_string() && !p->as_string().empty())
        return parse_double(p->as_string());
    return std::nullopt;
}
// ASCII case-insensitive substring search, no allocations (the old
// version lowercased copies of both strings on every call).
bool contains_ci(std::string_view hay, std::string_view needle) {
    if (needle.empty()) return true;
    if (needle.size() > hay.size()) return false;
    auto fold = [](char c) {
        return (c >= 'A' && c <= 'Z') ? static_cast<char>(c - 'A' + 'a') : c;
    };
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        size_t j = 0;
        while (j < needle.size() && fold(hay[i + j]) == fold(needle[j])) ++j;
        if (j == needle.size()) return true;
    }
    return false;
}

// ISO-8601 "2009-10-25T06:57:33-07:00" / "2009-10-25" -> epoch seconds.
std::optional<long long> iso_to_epoch(const std::string& s) {
    int y, mo, d;
    if (std::sscanf(s.c_str(), "%d-%d-%d", &y, &mo, &d) != 3)
        return std::nullopt;
    int hh = 0, mi = 0, ss = 0;
    long long offset = 0;
    size_t t = s.find('T');
    if (t != std::string::npos) {
        std::sscanf(s.c_str() + t + 1, "%d:%d:%d", &hh, &mi, &ss);
        // Trailing +HH:MM / -HH:MM / Z after the time part.
        size_t sign = s.find_first_of("+-", t + 1);
        if (sign != std::string::npos) {
            int oh = 0, om = 0;
            std::sscanf(s.c_str() + sign + 1, "%d:%d", &oh, &om);
            offset = oh * 3600LL + om * 60LL;
            if (s[sign] == '-') offset = -offset;
        }
    }
    // Days from civil (Howard Hinnant's algorithm).
    long long yy = y - (mo <= 2);
    long long era = (yy >= 0 ? yy : yy - 399) / 400;
    long long yoe = yy - era * 400;
    long long mp = (mo + 9) % 12;
    long long doy = (153 * mp + 2) / 5 + d - 1;
    long long doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    long long days = era * 146097 + doe - 719468;
    return days * 86400 + hh * 3600LL + mi * 60LL + ss - offset;
}

// Human-readable playability failure, or nullopt when playable.
std::optional<std::string> playability_error(const Value& pr,
                                             const std::string& video_id) {
    auto status = dig_str(pr, {"playabilityStatus", "status"});
    if (!status || *status == "OK") return std::nullopt;
    auto reason = dig_str(pr, {"playabilityStatus", "reason"});
    // errorScreen subreason/reason carry the detailed text upstream
    // surfaces (e.g. "Sign in to confirm you're not a bot").
    std::optional<std::string> detail;
    if (const Value* renderer =
            dig(pr, {"playabilityStatus", "errorScreen",
                     "playerErrorMessageRenderer"})) {
        detail = youtube_get_text(*renderer, {{"subreason"}, {"reason"}});
    }
    std::string msg;
    if (youtube_is_agegated(pr)) {
        msg = "Sign in to confirm your age. This video may be "
              "inappropriate for some users.";
    } else if (*status == "LOGIN_REQUIRED") {
        msg = detail.value_or(reason.value_or(
            "Sign in to confirm you're not a bot. This helps protect "
            "our community."));
    } else if (reason && contains_ci(*reason, "private video")) {
        msg = "Private video. Sign in if you've been granted access "
              "to this video";
    } else if (detail && !detail->empty()) {
        msg = *detail;
    } else if (reason) {
        msg = *reason;
    } else {
        msg = "This video is unavailable";
    }
    return video_id + ": " + msg;
}

struct Client {
    const char* name;        // upstream client name (android_vr, ios)
    const char* user_agent;
    Value context_client;    // Innertube context.client dict
};

std::vector<Client> clients() {
    // Client versions/user-agents as measured working 2026-12-25.
    // No api_key field: see the file header.
    // YTDLP_CPP_YT_CLIENT=ios|android_vr forces that client first
    // (debugging / when one client's URLs are refused downstream).
    std::vector<Client> all = {
        {"ios",
         "com.google.ios.youtube/20.03.02 (iPhone16,2; U; CPU iOS "
         "18_2_1 like Mac OS X;)",
         Value::object({
             {"clientName", Value("IOS")},
             {"clientVersion", Value("20.03.02")},
             {"deviceMake", Value("Apple")},
             {"deviceModel", Value("iPhone16,2")},
             {"osName", Value("iPhone")},
             {"osVersion", Value("18.2.1.22C161")},
             {"hl", Value("en")},
             {"gl", Value("US")},
             {"utcOffsetMinutes", Value(0)},
         })},
        {"android_vr",
         "com.google.android.apps.youtube.vr.oculus/1.65.10 (Linux; U; "
         "Android 12L; eureka-user Build/SQ3A.220605.009.A1) gzip",
         Value::object({
             {"clientName", Value("ANDROID_VR")},
             {"clientVersion", Value("1.65.10")},
             {"deviceMake", Value("Oculus")},
             {"deviceModel", Value("Quest 3")},
             {"androidSdkVersion", Value(32)},
             {"osName", Value("Android")},
             {"osVersion", Value("12L")},
             {"hl", Value("en")},
             {"gl", Value("US")},
             {"utcOffsetMinutes", Value(0)},
         })},
    };
    if (const char* want = std::getenv("YTDLP_CPP_YT_CLIENT")) {
        std::stable_partition(all.begin(), all.end(),
                              [&](const Client& c) {
                                  return std::string(c.name) == want;
                              });
    }
    return all;
}

// Cipher client: every format is signatureCipher + `n` param.
// Needs playbackContext.signatureTimestamp from the player JS;
// without it the response is UNPLAYABLE "page needs to be
// reloaded" (measured 2026-12-26). No PO token required.
Client tv_samsung_client() {
    return {"tv_samsung",
            "Mozilla/5.0 (SMART-TV; Linux; Tizen 2.4.0) "
            "AppleWebKit/538.1 (KHTML, like Gecko) Version/2.4.0 "
            "TV Safari/538.1",
            Value::object({
                {"clientName", Value("TVHTML5")},
                {"clientVersion", Value("5.20260707")},
                {"deviceMake", Value("Samsung")},
                {"deviceModel", Value("UKS9800")},
                {"osName", Value("Tizen")},
                {"osVersion", Value("2.4.0")},
                {"hl", Value("en")},
                {"gl", Value("US")},
                {"utcOffsetMinutes", Value(0)},
            })};
}

// Safari UA returns pre-merged HLS formats; the manifest URL
// carries an `/n/` challenge. Also needs signatureTimestamp.
Client web_safari_client() {
    return {"web_safari",
            "Mozilla/5.0 (Macintosh; Intel Mac OS X 10_15_7) "
            "AppleWebKit/605.1.15 (KHTML, like Gecko) "
            "Version/15.5 Safari/605.1.15,gzip(gfe)",
            Value::object({
                {"clientName", Value("WEB")},
                {"clientVersion", Value("2.20261222.00.00")},
                {"hl", Value("en")},
                {"gl", Value("US")},
                {"utcOffsetMinutes", Value(0)},
            })};
}

struct InfoOptions {
    // Shared across clients so duplicate itags are dropped.
    YoutubeFormatProcessor* processor = nullptr;
    YoutubeFormatCallbacks callbacks;
    std::optional<std::string> player_url;
    bool storyboard = true;
};

Value info_from_player_response(const Value& pr,
                                const std::string& video_id,
                                const std::string& client_name,
                                const std::string& user_agent,
                                const InfoOptions& options);

Value info_from_player_response(const Value& pr,
                                const std::string& video_id,
                                const std::string& client_name,
                                const std::string& user_agent,
                                const InfoOptions& options) {
    if (auto err = playability_error(pr, video_id))
        throw ExtractorError(*err, true);

    const Value* vd = dig(pr, {"videoDetails"});
    Value empty = Value::object({});
    const Value& details = vd ? *vd : empty;
    const Value* mf = dig(pr, {"microformat", "playerMicroformatRenderer"});
    const Value& micro = mf ? *mf : empty;

    auto duration = dig_num(details, {"lengthSeconds"});

    // ---- formats (https via the shared processor; cipher/n
    // formats are solved through options.callbacks when wired,
    // and dropped by the processor when they are not) ----
    std::vector<Value> streams;
    streams.reserve(64);
    for (const char* key : {"formats", "adaptiveFormats"}) {
        if (const Value* arr = dig(pr, {"streamingData", key});
            arr && arr->is_array())
            streams.insert(streams.end(), arr->as_array().begin(),
                           arr->as_array().end());
    }
    YoutubeFormatProcessor local_proc;
    YoutubeFormatProcessor& proc =
        options.processor ? *options.processor : local_proc;
    auto meta = youtube_list_formats_meta(
        mf ? Value::array({*mf}) : Value::array({}), details);
    if (proc.live_status.empty())
        proc.live_status = meta.live_status.value_or("");
    YoutubePotPolicy policy;  // measured: no PO token required
    std::vector<Value> formats = proc.process_https_formats(
        streams, client_name, options.player_url, duration, policy,
        /*is_premium_subscriber=*/false,
        /*player_token_provided=*/false, options.callbacks);
    // One shared headers object for all formats (Value objects are
    // shared_ptr-backed; nothing mutates a format's http_headers in
    // place downstream, they are only read / replaced wholesale).
    {
        Value headers =
            Value::object({{"User-Agent", Value(user_agent)}});
        for (auto& f : formats) f.set("http_headers", headers);
    }
    if (duration && options.storyboard) {
        for (auto& f : youtube_extract_storyboard({pr}, *duration))
            formats.push_back(std::move(f));
    }
    youtube_apply_all_drm(formats);

    // ---- subtitles / automatic captions (one vtt per track) ----
    Value subtitles = Value::object({});
    Value automatic = Value::object({});
    if (const Value* tracks =
            dig(pr, {"captions", "playerCaptionsTracklistRenderer",
                     "captionTracks"});
        tracks && tracks->is_array()) {
        for (const Value& track : tracks->as_array()) {
            auto lang = dig_str(track, {"languageCode"});
            auto base = dig_str(track, {"baseUrl"});
            if (!lang || !base) continue;
            std::string url = *base +
                              (base->find('?') == std::string::npos ? "?"
                                                                     : "&") +
                              "fmt=vtt";
            Value entry = Value::object({{"url", Value(url)},
                                         {"ext", Value("vtt")}});
            if (auto name = youtube_get_text(track, {{"name"}}))
                entry.set("name", Value(*name));
            Value& dest =
                dig_str(track, {"kind"}) == std::optional<std::string>("asr")
                    ? automatic
                    : subtitles;
            Value* list = dest.find(*lang);
            if (!list) {
                dest.set(*lang, Value::array({}));
                list = dest.find(*lang);
            }
            list->as_array().push_back(std::move(entry));
        }
    }

    // ---- metadata ----
    Value info = Value::object({});
    info.set("id", Value(video_id));
    info.set("display_id", Value(video_id));
    if (auto t = dig_str(details, {"title"})) info.set("title", Value(*t));
    if (auto d = dig_str(details, {"shortDescription"}))
        info.set("description", Value(*d));
    if (duration) info.set("duration", Value(*duration));
    if (auto v = dig_num(details, {"viewCount"}))
        info.set("view_count", Value(*v));
    if (auto author = dig_str(details, {"author"})) {
        info.set("uploader", Value(*author));
        info.set("channel", Value(*author));
    }
    if (auto cid = dig_str(details, {"channelId"})) {
        // Only a well-formed UCID may become channel_id / a channel
        // URL; anything else is site-controlled text that could
        // smuggle path segments into the URL.
        if (auto ucid = youtube_ucid_or_none(*cid)) {
            info.set("channel_id", Value(*ucid));
            std::string channel_url =
                "https://www.youtube.com/channel/" + *ucid;
            info.set("uploader_url", Value(channel_url));
            info.set("channel_url", Value(channel_url));
        }
    }
    if (const Value* thumbs = dig(details, {"thumbnail", "thumbnails"});
        thumbs && thumbs->is_array()) {
        Value::Array out;
        out.reserve(thumbs->as_array().size());
        for (const Value& t : thumbs->as_array()) {
            auto url = dig_str(t, {"url"});
            if (!url) continue;
            Value thumb = Value::object({{"url", Value(*url)}});
            if (auto w = dig_num(t, {"width"}))
                thumb.set("width", Value(*w));
            if (auto h = dig_num(t, {"height"}))
                thumb.set("height", Value(*h));
            out.push_back(std::move(thumb));
        }
        if (!out.empty()) info.set("thumbnails", Value(std::move(out)));
    }
    if (const Value* kw = details.find("keywords");
        kw && kw->is_array() && !kw->as_array().empty())
        info.set("tags", *kw);
    if (auto cat = dig_str(micro, {"category"}))
        info.set("categories", Value::array({Value(*cat)}));
    auto publish = dig_str(micro, {"publishDate"});
    if (!publish) publish = dig_str(micro, {"uploadDate"});
    if (publish) {
        std::string date;
        for (char c : publish->substr(0, 10))
            if (c != '-') date += c;
        if (date.size() == 8) info.set("upload_date", Value(date));
        if (auto ts = iso_to_epoch(*publish))
            info.set("timestamp", Value(static_cast<double>(*ts)));
    }
    if (const Value* safe = micro.find("isFamilySafe");
        safe && safe->is_bool())
        info.set("age_limit", Value(safe->as_bool() ? 0 : 18));
    if (meta.live_status)
        info.set("live_status", Value(*meta.live_status));
    if (const Value* priv = details.find("isPrivate");
        priv && priv->is_bool() && priv->as_bool())
        info.set("availability", Value("private"));

    Value::Array fmt_arr;
    fmt_arr.reserve(formats.size());
    for (auto& f : formats) fmt_arr.push_back(std::move(f));
    info.set("formats", Value(std::move(fmt_arr)));
    if (!subtitles.as_object().empty()) info.set("subtitles", subtitles);
    if (!automatic.as_object().empty())
        info.set("automatic_captions", automatic);
    info.set("webpage_url",
             Value("https://www.youtube.com/watch?v=" + video_id));
    info.set("extractor", Value("Youtube"));
    info.set("extractor_key", Value("Youtube"));
    return info;
}


}  // namespace

Value youtube_info_from_player_response(const Value& pr,
                                        const std::string& video_id,
                                        const std::string& client_name,
                                        const std::string& user_agent) {
    return info_from_player_response(pr, video_id, client_name, user_agent,
                                     InfoOptions{});
}

// ---- player JS sig/n solver -------------------------------------
// Two engines, in order:
//  1. The built-in JS interpreter, when the player still carries
//     the classic standalone decipher functions (a sig function of
//     the `a=a.split("");...return a.join("")` shape plus its
//     helper object, and an n function mentioning
//     "enhanced_except"). Older / non-tcl players look like this.
//  2. Deno, for current players: the decipher logic lives inside
//     the player's URL object and cannot be lifted out as a
//     standalone function. Following the approach of yt-dlp's EJS
//     solver (Unlicense), we unwrap the player IIFE, drop
//     top-level call statements (keeping declarations,
//     assignments and prototype-helper calls), locate the
//     function that sets alr=yes on a URL object (directly, or
//     through the obfuscated string pool), and run the filtered
//     player plus a small harness in deno with no permissions
//     granted. The harness calls that function with a fake URL,
//     sets the n challenge on the returned object, invokes the
//     transform method, and reads sig/n back.
// PO token: not fetched. Measured 2026-12-26, the clients wired
// here (ios/android_vr plain, tv_samsung cipher, web_safari HLS)
// serve downloads without one; if that changes, their formats
// will fail downstream rather than being silently dropped here,
// and fetch_pot remains unwired (see header).
namespace {

// -- minimal JS text scanner (strings/comments/regex/templates) --
// Enough to split top-level statements and match brackets in
// minified player code; not a parser.
bool player_is_id_start(char c) {
    return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$';
}
bool player_is_id_char(char c) {
    return std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '$';
}
std::string player_trim(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n");
    if (b == std::string::npos) return "";
    size_t e = s.find_last_not_of(" \t\r\n");
    return s.substr(b, e - b + 1);
}
// Index just past the string/template/comment starting at i, or
// npos when code[i] does not start one. Template ${} nesting is
// skipped as balanced braces (nested templates inside are handled
// by recursion through player_skip_balanced-like scanning below).
size_t player_skip_string(const std::string& code, size_t i);
size_t player_skip_balanced(const std::string& code, size_t open_pos);

size_t player_skip_string(const std::string& code, size_t i) {
    char q = code[i];
    size_t n = code.size();
    ++i;
    while (i < n) {
        char c = code[i];
        if (c == '\\') { i += 2; continue; }
        if (c == q) return i + 1;
        if (q == '`' && c == '$' && i + 1 < n && code[i + 1] == '{') {
            size_t end = player_skip_balanced(code, i + 1);
            if (end == std::string::npos) return n;
            i = end;
            continue;
        }
        ++i;
    }
    return n;
}

// Previous-significant-token classes for regex-vs-division.
enum class PlayerPrev { Start, Operand, Operator };
bool player_regex_allowed(PlayerPrev prev) { return prev != PlayerPrev::Operand; }

// Scan code from i, calling fn(pos, char) for every significant
// character outside strings/comments/regex literals. fn returns
// false to stop. Returns the stop position or code.size().
template <typename Fn>
size_t player_scan(const std::string& code, size_t i, Fn&& fn) {
    size_t n = code.size();
    PlayerPrev prev = PlayerPrev::Start;
    while (i < n) {
        char c = code[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') { ++i; continue; }
        if (c == '/' && i + 1 < n && code[i + 1] == '/') {
            size_t e = code.find('\n', i);
            i = e == std::string::npos ? n : e;
            continue;
        }
        if (c == '/' && i + 1 < n && code[i + 1] == '*') {
            size_t e = code.find("*/", i + 2);
            i = e == std::string::npos ? n : e + 2;
            continue;
        }
        if (c == '\'' || c == '"' || c == '`') {
            i = player_skip_string(code, i);
            prev = PlayerPrev::Operand;
            continue;
        }
        if (c == '/' && player_regex_allowed(prev)) {
            ++i;
            bool in_class = false;
            while (i < n) {
                char ch = code[i];
                if (ch == '\\') { i += 2; continue; }
                if (ch == '[') in_class = true;
                else if (ch == ']') in_class = false;
                else if (ch == '/' && !in_class) { ++i; break; }
                else if (ch == '\n') break;
                ++i;
            }
            while (i < n && std::isalpha(static_cast<unsigned char>(code[i]))) ++i;
            prev = PlayerPrev::Operand;
            continue;
        }
        if (!fn(i, c)) return i;
        if (player_is_id_start(c)) {
            size_t j = i;
            while (j < n && player_is_id_char(code[j])) ++j;
            std::string word = code.substr(i, j - i);
            static const std::set<std::string> kOps = {
                "return", "typeof", "case", "delete", "void", "in",
                "of", "instanceof", "new", "yield", "await", "else", "do"};
            prev = kOps.count(word) ? PlayerPrev::Operator : PlayerPrev::Operand;
            i = j;
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c))) {
            size_t j = i;
            while (j < n && (player_is_id_char(code[j]) || code[j] == '.')) ++j;
            prev = PlayerPrev::Operand;
            i = j;
            continue;
        }
        prev = (c == ')' || c == ']' || c == '}') ? PlayerPrev::Operand
                                                  : PlayerPrev::Operator;
        ++i;
    }
    return n;
}

// Index just past the bracket matching code[open_pos], or npos.
size_t player_skip_balanced(const std::string& code, size_t open_pos) {
    char open = code[open_pos];
    char close = open == '(' ? ')' : open == '[' ? ']' : '}';
    int depth = 0;
    size_t result = std::string::npos;
    player_scan(code, open_pos, [&](size_t pos, char c) {
        if (c == open) ++depth;
        else if (c == close) {
            if (--depth == 0) { result = pos + 1; return false; }
        }
        return true;
    });
    return result;
}

// Split a function-body text into top-level statements (spans
// without the trailing ';').
std::vector<std::pair<size_t, size_t>> player_split_statements(
    const std::string& code) {
    std::vector<std::pair<size_t, size_t>> out;
    size_t start = 0;
    int paren = 0, brack = 0, brace = 0;
    auto head_is_function_like = [&](size_t upto) {
        std::string head = player_trim(code.substr(start, std::min<size_t>(upto - start, 200)));
        return head.rfind("function", 0) == 0 || head.rfind("class", 0) == 0 ||
               head.rfind("async function", 0) == 0 ||
               head.find("=function") != std::string::npos ||
               head.find("= function") != std::string::npos ||
               head.find("=class") != std::string::npos ||
               head.find("=>{") != std::string::npos ||
               head.find("=> {") != std::string::npos;
    };
    player_scan(code, 0, [&](size_t pos, char c) {
        // The '}' branch below advances `start` past a trailing
        // ';' that the scanner has not reported yet; ignore it.
        if (pos < start) return true;
        if (c == '(') ++paren;
        else if (c == ')') --paren;
        else if (c == '[') ++brack;
        else if (c == ']') --brack;
        else if (c == '{') ++brace;
        else if (c == '}') {
            --brace;
            if (brace == 0 && paren == 0 && brack == 0) {
                size_t j = pos + 1;
                while (j < code.size() && std::isspace(static_cast<unsigned char>(code[j]))) ++j;
                std::string nxt = code.substr(j, 10);
                auto word_at = [&](const char* w) {
                    size_t len = std::strlen(w);
                    return nxt.compare(0, len, w) == 0 &&
                           (j + len >= code.size() || !player_is_id_char(code[j + len]));
                };
                if (j >= code.size() || code[j] == ';') {
                    out.emplace_back(start, pos + 1);
                    start = j < code.size() ? j + 1 : j;
                } else if (word_at("else") || word_at("catch") ||
                           word_at("finally") || word_at("while")) {
                    // statement continues
                } else if (head_is_function_like(pos) &&
                           std::string(".([?:,=<>!&|+-*/%").find(code[j]) ==
                               std::string::npos) {
                    out.emplace_back(start, pos + 1);
                    start = j;
                }
            }
        } else if (c == ';' && paren == 0 && brack == 0 && brace == 0) {
            out.emplace_back(start, pos);
            start = pos + 1;
        }
        return true;
    });
    if (!player_trim(code.substr(start)).empty())
        out.emplace_back(start, code.size());
    return out;
}

// Split an argument list on top-level commas.
std::vector<std::string> player_split_args(const std::string& inner) {
    std::vector<std::string> out;
    size_t start = 0;
    int depth = 0;
    player_scan(inner, 0, [&](size_t pos, char c) {
        if (c == '(' || c == '[' || c == '{') ++depth;
        else if (c == ')' || c == ']' || c == '}') --depth;
        else if (c == ',' && depth == 0) {
            out.push_back(inner.substr(start, pos - start));
            start = pos + 1;
        }
        return true;
    });
    out.push_back(inner.substr(start));
    return out;
}

// Parse a JS string literal at code[i] (quote char); returns the
// unescaped value and sets end past the closing quote.
std::optional<std::string> player_parse_string(const std::string& code,
                                               size_t i, size_t& end) {
    if (i >= code.size() || (code[i] != '\'' && code[i] != '"')) return std::nullopt;
    char q = code[i++];
    std::string out;
    while (i < code.size()) {
        char c = code[i];
        if (c == '\\' && i + 1 < code.size()) {
            char e = code[i + 1];
            switch (e) {
                case 'n': out += '\n'; break;
                case 't': out += '\t'; break;
                case 'r': out += '\r'; break;
                case 'b': out += '\b'; break;
                case 'f': out += '\f'; break;
                case 'v': out += '\v'; break;
                case '0': out += '\0'; break;
                case 'x': {
                    if (i + 3 < code.size()) {
                        out += static_cast<char>(std::strtol(
                            code.substr(i + 2, 2).c_str(), nullptr, 16));
                        i += 2;
                    }
                    break;
                }
                case 'u': {
                    if (i + 5 < code.size()) {
                        long cp = std::strtol(code.substr(i + 2, 4).c_str(),
                                              nullptr, 16);
                        // Encode as UTF-8 (BMP; surrogate pairs in
                        // pool strings do not occur in practice).
                        if (cp < 0x80) out += static_cast<char>(cp);
                        else if (cp < 0x800) {
                            out += static_cast<char>(0xC0 | (cp >> 6));
                            out += static_cast<char>(0x80 | (cp & 0x3F));
                        } else {
                            out += static_cast<char>(0xE0 | (cp >> 12));
                            out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
                            out += static_cast<char>(0x80 | (cp & 0x3F));
                        }
                        i += 4;
                    }
                    break;
                }
                default: out += e; break;
            }
            i += 2;
            continue;
        }
        if (c == q) { end = i + 1; return out; }
        out += c;
        ++i;
    }
    return std::nullopt;
}

std::optional<long long> player_sts(const std::string& js) {
    const std::string marker = "signatureTimestamp";
    size_t pos = 0;
    while ((pos = js.find(marker, pos)) != std::string::npos) {
        size_t i = pos + marker.size();
        while (i < js.size() && (js[i] == ':' || js[i] == '=' ||
                                 std::isspace(static_cast<unsigned char>(js[i]))))
            ++i;
        size_t j = i;
        while (j < js.size() && std::isdigit(static_cast<unsigned char>(js[j]))) ++j;
        if (j > i && j - i >= 5) return std::stoll(js.substr(i, j - i));
        pos += marker.size();
    }
    return std::nullopt;
}

// -- classic (jsinterp) extraction --------------------------------
// Find the function definition whose body contains `needle` near
// its start; returns {name, full definition text}. The definition
// is `NAME=function(...){...}`, `var NAME=function...` or
// `function NAME(...){...}`.
struct PlayerFnDef { std::string name; std::string text; };
std::optional<PlayerFnDef> player_find_function_containing(
    const std::string& js, const std::string& needle, size_t max_back) {
    size_t pos = 0;
    while ((pos = js.find(needle, pos)) != std::string::npos) {
        // Walk back to the nearest "function" keyword.
        size_t search_from = pos > max_back ? pos - max_back : 0;
        size_t fn = js.rfind("function", pos);
        if (fn != std::string::npos && fn >= search_from) {
            size_t i = fn + 8;
            while (i < js.size() && std::isspace(static_cast<unsigned char>(js[i]))) ++i;
            std::string name;
            size_t name_end = i;
            if (i < js.size() && player_is_id_start(js[i])) {
                while (name_end < js.size() && player_is_id_char(js[name_end])) ++name_end;
                name = js.substr(i, name_end - i);
                i = name_end;
                while (i < js.size() && std::isspace(static_cast<unsigned char>(js[i]))) ++i;
            }
            if (i < js.size() && js[i] == '(') {
                size_t params_end = player_skip_balanced(js, i);
                if (params_end != std::string::npos) {
                    size_t brace = params_end;
                    while (brace < js.size() &&
                           std::isspace(static_cast<unsigned char>(js[brace])))
                        ++brace;
                    if (brace < js.size() && js[brace] == '{') {
                        size_t body_end = player_skip_balanced(js, brace);
                        if (body_end != std::string::npos && body_end > pos) {
                            size_t def_start = fn;
                            if (name.empty()) {
                                // NAME = function... : name precedes '='.
                                size_t eq = fn;
                                while (eq > 0 && std::isspace(static_cast<unsigned char>(js[eq - 1]))) --eq;
                                if (eq > 0 && js[eq - 1] == '=') {
                                    size_t name_start = eq - 1;
                                    while (name_start > 0 &&
                                           std::isspace(static_cast<unsigned char>(js[name_start - 1])))
                                        --name_start;
                                    size_t e = name_start;
                                    while (name_start > 0 &&
                                           player_is_id_char(js[name_start - 1]))
                                        --name_start;
                                    name = js.substr(name_start, e - name_start);
                                    def_start = name_start;
                                }
                            }
                            if (!name.empty())
                                return PlayerFnDef{name, js.substr(def_start, body_end - def_start)};
                        }
                    }
                }
            }
        }
        pos += needle.size();
    }
    return std::nullopt;
}

// Extract `var NAME={...}` / `NAME={...}` object literal text.
std::optional<std::string> player_extract_object(const std::string& js,
                                                 const std::string& name) {
    size_t pos = 0;
    while ((pos = js.find(name, pos)) != std::string::npos) {
        bool left_ok = pos == 0 || !player_is_id_char(js[pos - 1]);
        size_t i = pos + name.size();
        bool right_ok = i >= js.size() || !player_is_id_char(js[i]);
        if (left_ok && right_ok) {
            while (i < js.size() && std::isspace(static_cast<unsigned char>(js[i]))) ++i;
            if (i < js.size() && js[i] == '=') {
                ++i;
                while (i < js.size() && std::isspace(static_cast<unsigned char>(js[i]))) ++i;
                if (i < js.size() && js[i] == '{') {
                    size_t end = player_skip_balanced(js, i);
                    if (end != std::string::npos)
                        return js.substr(pos, end - pos);
                }
            }
        }
        pos += name.size();
    }
    return std::nullopt;
}

struct PlayerClassic {
    std::string code;      // helper + sig fn + n fn definitions
    std::string sig_name;  // may be empty
    std::string n_name;    // may be empty
};
std::optional<PlayerClassic> player_extract_classic(const std::string& js) {
    PlayerClassic out;
    std::string helper;
    if (auto sig = player_find_function_containing(js, ".split(\"\")", 4096)) {
        // Only accept the classic shape: body starts with the
        // split and ends with a join.
        if (sig->text.find(".join(\"\")") != std::string::npos) {
            out.sig_name = sig->name;
            out.code += sig->text + ";\n";
            // Helper object: first OBJ.method( call in the body.
            size_t i = 0;
            while (i < sig->text.size()) {
                if (player_is_id_start(sig->text[i])) {
                    size_t j = i;
                    while (j < sig->text.size() && player_is_id_char(sig->text[j])) ++j;
                    std::string obj = sig->text.substr(i, j - i);
                    if (j + 1 < sig->text.size() && sig->text[j] == '.' &&
                        player_is_id_start(sig->text[j + 1]) && obj != sig->name) {
                        if (auto obj_text = player_extract_object(js, obj)) {
                            helper = *obj_text + ";\n";
                            break;
                        }
                    }
                    i = j;
                } else ++i;
            }
        }
    }
    if (auto nfn = player_find_function_containing(js, "enhanced_except", 65536)) {
        out.n_name = nfn->name;
        out.code += nfn->text + ";\n";
    }
    if (out.sig_name.empty() && out.n_name.empty()) return std::nullopt;
    out.code = helper + out.code;
    return out;
}

// -- deno (EJS-style) preprocessing -------------------------------
std::optional<std::string> player_unwrap_iife(const std::string& js) {
    size_t pos = js.find("(function");
    if (pos == std::string::npos) return std::nullopt;
    size_t paren = js.find('(', pos + 9);
    if (paren == std::string::npos) return std::nullopt;
    size_t params_end = player_skip_balanced(js, paren);
    if (params_end == std::string::npos) return std::nullopt;
    size_t brace = params_end;
    while (brace < js.size() && std::isspace(static_cast<unsigned char>(js[brace]))) ++brace;
    if (brace >= js.size() || js[brace] != '{') return std::nullopt;
    size_t body_end = player_skip_balanced(js, brace);
    if (body_end == std::string::npos) return std::nullopt;
    return js.substr(brace + 1, body_end - brace - 2);
}

// String pool: a >500-entry array or "a{b{c".split("{") literal in
// the first statements containing set/alr/yes.
std::optional<std::vector<std::string>> player_extract_pool(
    const std::vector<std::string>& stmts) {
    for (size_t s = 0; s < stmts.size() && s < 30; ++s) {
        const std::string& text = stmts[s];
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] != '\'' && text[i] != '"') continue;
            size_t end = 0;
            auto value = player_parse_string(text, i, end);
            if (!value) break;
            if (value->size() >= 2000) {
                std::string rest = text.substr(end, 24);
                // .split("X") with a one-char delimiter
                if (rest.rfind(".split(", 0) == 0 && rest.size() >= 11 &&
                    (rest[7] == '\'' || rest[7] == '"') && rest[9] == rest[7] &&
                    rest[10] == ')') {
                    char delim = rest[8];
                    std::vector<std::string> pool;
                    size_t start = 0;
                    while (true) {
                        size_t p = value->find(delim, start);
                        pool.push_back(value->substr(
                            start, p == std::string::npos ? std::string::npos
                                                          : p - start));
                        if (p == std::string::npos) break;
                        start = p + 1;
                    }
                    auto has = [&](const char* w) {
                        return std::find(pool.begin(), pool.end(), w) != pool.end();
                    };
                    if (pool.size() > 500 && has("set") && has("alr") && has("yes"))
                        return pool;
                }
            }
            i = end - 1;
        }
    }
    return std::nullopt;
}

// Position value of a pool index expression: `123`, `x[123]`,
// `k^123`, `d[k^123]` -> (value, is_xor).
std::optional<std::pair<long long, bool>> player_get_position(
    const std::string& expr_in) {
    std::string expr = player_trim(expr_in);
    auto digits = [&](const std::string& s) -> std::optional<long long> {
        if (s.empty()) return std::nullopt;
        for (char c : s)
            if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
        return std::stoll(s);
    };
    if (auto d = digits(expr)) return std::pair{*d, false};
    // member computed: IDENT[inner] / a.b[inner]
    if (!expr.empty() && expr.back() == ']') {
        size_t open = expr.find('[');
        if (open != std::string::npos) {
            std::string head = expr.substr(0, open);
            bool head_ok = !head.empty();
            for (char c : head)
                if (!player_is_id_char(c) && c != '.') head_ok = false;
            if (head_ok)
                return player_get_position(expr.substr(open + 1, expr.size() - open - 2));
        }
    }
    size_t caret = expr.find('^');
    if (caret != std::string::npos &&
        expr.find('^', caret + 1) == std::string::npos) {
        std::string left = player_trim(expr.substr(0, caret));
        std::string right = player_trim(expr.substr(caret + 1));
        if (auto d = digits(right)) return std::pair{*d, true};
        if (auto d = digits(left)) return std::pair{*d, true};
    }
    return std::nullopt;
}

// Function-assignment/declaration name at a statement's start.
std::string player_strip_leading_comments(std::string t) {
    while (true) {
        t = player_trim(t);
        if (t.rfind("/*", 0) == 0) {
            size_t end = t.find("*/");
            if (end == std::string::npos) return "";
            t = t.substr(end + 2);
        } else if (t.rfind("//", 0) == 0) {
            size_t end = t.find('\n');
            if (end == std::string::npos) return "";
            t = t.substr(end + 1);
        } else return t;
    }
}

std::optional<std::string> player_statement_function_name(
    const std::string& text_in) {
    std::string t = player_strip_leading_comments(text_in);
    auto read_id = [&](size_t i, std::string& id) {
        if (i >= t.size() || !player_is_id_start(t[i])) return i;
        size_t j = i;
        while (j < t.size() && player_is_id_char(t[j])) ++j;
        id = t.substr(i, j - i);
        return j;
    };
    auto skip_ws = [&](size_t i) {
        while (i < t.size() && std::isspace(static_cast<unsigned char>(t[i]))) ++i;
        return i;
    };
    // function NAME(
    if (t.rfind("function", 0) == 0 && t.size() > 8 &&
        std::isspace(static_cast<unsigned char>(t[8]))) {
        std::string id;
        size_t j = read_id(skip_ws(8), id);
        if (!id.empty() && skip_ws(j) < t.size() && t[skip_ws(j)] == '(')
            return id;
        return std::nullopt;
    }
    // (var|let|const)? NAME(.NAME)* = (async)? function(
    size_t i = 0;
    for (const char* kw : {"var ", "let ", "const "}) {
        if (t.rfind(kw, 0) == 0) { i = std::strlen(kw); break; }
    }
    std::string name;
    size_t j = read_id(skip_ws(i), name);
    if (name.empty()) return std::nullopt;
    while (j < t.size() && t[j] == '.') {
        std::string part;
        size_t k = read_id(j + 1, part);
        if (part.empty()) return std::nullopt;
        name += "." + part;
        j = k;
    }
    j = skip_ws(j);
    if (j >= t.size() || t[j] != '=' || (j + 1 < t.size() && (t[j + 1] == '=' || t[j + 1] == '>')))
        return std::nullopt;
    j = skip_ws(j + 1);
    if (t.compare(j, 6, "async ") == 0) j = skip_ws(j + 6);
    if (t.compare(j, 8, "function") == 0 &&
        (j + 8 >= t.size() || !player_is_id_char(t[j + 8])))
        return name;
    return std::nullopt;
}

bool player_has_new_with_true(const std::string& text) {
    size_t pos = 0;
    while ((pos = text.find("new ", pos)) != std::string::npos) {
        size_t paren = text.find('(', pos);
        if (paren == std::string::npos) break;
        // Callee between "new " and '(' must be a plain member expr.
        std::string callee = player_trim(text.substr(pos + 4, paren - pos - 4));
        bool ok = !callee.empty();
        for (char c : callee)
            if (!player_is_id_char(c) && c != '.') ok = false;
        if (ok) {
            size_t end = player_skip_balanced(text, paren);
            if (end != std::string::npos) {
                auto args = player_split_args(text.substr(paren + 1, end - paren - 2));
                if (args.size() >= 2) {
                    std::string second = player_trim(args[1]);
                    if (second == "true" || second == "!0") return true;
                }
            }
        }
        pos += 4;
    }
    return false;
}

struct PlayerCandidate {
    std::string name;
    size_t stmt_index = 0;
    std::optional<long long> key;  // pool xor key; nullopt = direct
};
std::optional<PlayerCandidate> player_find_candidate(
    const std::vector<std::string>& stmts,
    const std::optional<std::vector<std::string>>& pool) {
    std::optional<std::array<long long, 3>> pool_pos;
    if (pool) {
        auto idx = [&](const char* w) {
            return static_cast<long long>(
                std::find(pool->begin(), pool->end(), w) - pool->begin());
        };
        long long set = idx("set"), alr = idx("alr"), yes = idx("yes");
        pool_pos = std::array<long long, 3>{set, set ^ alr, alr ^ yes};
    }
    for (size_t s = 0; s < stmts.size(); ++s) {
        auto name = player_statement_function_name(stmts[s]);
        if (!name) continue;
        const std::string& text = stmts[s];
        std::string head = player_trim(text).substr(0, 20);
        bool is_async = head.find("async") != std::string::npos;
        if (!is_async && text.find(".set(\"alr\",\"yes\")") != std::string::npos)
            return PlayerCandidate{*name, s, std::nullopt};
        if (!pool_pos || !player_has_new_with_true(text)) continue;
        // Call pattern: obj[expr](arg0, arg1, ...) whose positions
        // xor-match the pool's set/alr/yes indices.
        for (size_t i = 0; i < text.size(); ++i) {
            if (text[i] != '[') continue;
            size_t bracket_end = player_skip_balanced(text, i);
            if (bracket_end == std::string::npos || bracket_end >= text.size() ||
                text[bracket_end] != '(')
                continue;
            size_t args_end = player_skip_balanced(text, bracket_end);
            if (args_end == std::string::npos) continue;
            auto args = player_split_args(
                text.substr(bracket_end + 1, args_end - bracket_end - 2));
            if (args.size() < 2) continue;
            auto k1 = player_get_position(text.substr(i + 1, bracket_end - i - 2));
            auto k2 = player_get_position(args[0]);
            auto k3 = player_get_position(args[1]);
            if (k1 && k2 && k3 && (k1->first ^ k2->first) == (*pool_pos)[1] &&
                (k2->first ^ k3->first) == (*pool_pos)[2]) {
                if (!k1->second && !k2->second && !k3->second)
                    return PlayerCandidate{*name, s, std::nullopt};
                return PlayerCandidate{*name, s, k1->first ^ (*pool_pos)[0]};
            }
        }
    }
    return std::nullopt;
}

// Call-site numeric args for the candidate satisfying the key
// relation (a^b == key, a+b == key, a-b == key, or a == key).
std::optional<std::vector<long long>> player_find_args(
    const std::vector<std::string>& stmts, const std::string& name,
    long long key) {
    std::string short_name = name.substr(name.rfind('.') + 1);
    for (const auto& text : stmts) {
        size_t pos = 0;
        while ((pos = text.find(short_name, pos)) != std::string::npos) {
            bool left_ok = pos == 0 || (!player_is_id_char(text[pos - 1]) &&
                                        text[pos - 1] != '.');
            size_t i = pos + short_name.size();
            while (i < text.size() && std::isspace(static_cast<unsigned char>(text[i]))) ++i;
            if (left_ok && i < text.size() && text[i] == '(') {
                size_t end = player_skip_balanced(text, i);
                if (end != std::string::npos) {
                    auto args = player_split_args(text.substr(i + 1, end - i - 2));
                    auto num = [](const std::string& a) -> std::optional<long long> {
                        std::string t = player_trim(a);
                        if (t.empty()) return std::nullopt;
                        for (char c : t)
                            if (!std::isdigit(static_cast<unsigned char>(c)))
                                return std::nullopt;
                        return std::stoll(t);
                    };
                    if (args.size() >= 2) {
                        auto a0 = num(args[0]);
                        auto a1 = num(args[1]);
                        if (a0 && a1 && ((*a0 ^ *a1) == key || *a0 + *a1 == key ||
                                         *a0 - *a1 == key))
                            return std::vector<long long>{*a0, *a1};
                    }
                    if (!args.empty()) {
                        if (auto a0 = num(args[0]); a0 && *a0 == key)
                            return std::vector<long long>{*a0};
                    }
                }
            }
            pos += short_name.size();
        }
    }
    return std::nullopt;
}

// Fallback key injection: rewrite one of the candidate body's
// first statements (`x = <member>` / `x = <member> OP <literal>`)
// into `<member> = key`.
std::optional<std::string> player_resolve_op(const std::string& stmt_text,
                                             long long key) {
    size_t brace = stmt_text.find('{');
    if (brace == std::string::npos) return std::nullopt;
    size_t end = player_skip_balanced(stmt_text, brace);
    if (end == std::string::npos) return std::nullopt;
    std::string body = stmt_text.substr(brace + 1, end - brace - 2);
    auto spans = player_split_statements(body);
    auto is_member = [](const std::string& s) {
        if (s.empty() || !player_is_id_start(s[0])) return false;
        int depth = 0;
        for (char c : s) {
            if (c == '[') ++depth;
            else if (c == ']') --depth;
            else if (depth == 0 && !player_is_id_char(c) && c != '.') return false;
        }
        return depth == 0 && (s.find('.') != std::string::npos ||
                              s.find('[') != std::string::npos);
    };
    for (size_t s = 0; s < spans.size() && s < 5; ++s) {
        std::string stmt = player_trim(body.substr(spans[s].first, spans[s].second - spans[s].first));
        size_t eq = stmt.find('=');
        if (eq == std::string::npos) continue;
        if (eq + 1 < stmt.size() && (stmt[eq + 1] == '=' || stmt[eq + 1] == '>')) continue;
        std::string init = player_trim(stmt.substr(eq + 1));
        if (is_member(init)) return init + " = " + std::to_string(key);
        // member OP literal | literal OP member
        for (size_t i = 0; i < init.size(); ++i) {
            char op = init[i];
            if (std::string("%^+-&|").find(op) == std::string::npos) continue;
            std::string left = player_trim(init.substr(0, i));
            std::string right = player_trim(init.substr(i + 1));
            auto digits = [](const std::string& v) -> std::optional<long long> {
                if (v.empty()) return std::nullopt;
                for (char c : v)
                    if (!std::isdigit(static_cast<unsigned char>(c))) return std::nullopt;
                return std::stoll(v);
            };
            std::string slot;
            std::optional<long long> val;
            bool member_left = false;
            if (is_member(left) && digits(right)) {
                slot = left; val = digits(right); member_left = true;
            } else if (digits(left) && is_member(right)) {
                slot = right; val = digits(left);
            } else continue;
            long long v = key;
            if (op == '%') v = *val > key ? key : key + *val;
            else if (op == '^') v = key ^ *val;
            else if (op == '+') v = key - *val;
            else if (op == '-') v = member_left ? key + *val : *val - key;
            return slot + " = " + std::to_string(v);
        }
    }
    return std::nullopt;
}

std::set<std::string> player_prototype_helpers(
    const std::vector<std::string>& stmts) {
    std::set<std::string> helpers;
    for (const auto& text : stmts) {
        auto name = player_statement_function_name(text);
        if (name && text.find(".prototype") != std::string::npos &&
            text.find(".prototype=") != std::string::npos)
            helpers.insert(*name);
    }
    return helpers;
}

bool player_keep_statement(const std::string& text_in,
                           const std::set<std::string>& helpers) {
    std::string t = player_strip_leading_comments(text_in);
    if (t.empty() || t.rfind("/*", 0) == 0) return false;
    for (const char* kw : {"var ", "var\t", "let ", "const ", "function ",
                           "function(", "class ", "class{", "async function",
                           // Control-flow statements are kept whole,
                           // as in the EJS filter (they may assign
                           // globals the solver path needs).
                           "if(", "if (", "for(", "for (", "while(",
                           "while (", "try{", "try {", "switch(",
                           "switch (", "do{", "do {"})
        if (t.rfind(kw, 0) == 0) return true;
    if (t[0] == '\'' || t[0] == '"') return true;  // literal / 'use strict'
    // Assignment: NAME(.NAME|[..])* = ...
    size_t i = 0;
    if (player_is_id_start(t[0])) {
        while (i < t.size() && player_is_id_char(t[i])) ++i;
        while (i < t.size()) {
            if (t[i] == '.') {
                ++i;
                while (i < t.size() && player_is_id_char(t[i])) ++i;
            } else if (t[i] == '[') {
                size_t end = player_skip_balanced(t, i);
                if (end == std::string::npos) break;
                i = end;
            } else break;
        }
        size_t j = i;
        while (j < t.size() && std::isspace(static_cast<unsigned char>(t[j]))) ++j;
        if (j < t.size() && t[j] == '=' &&
            (j + 1 >= t.size() || (t[j + 1] != '=' && t[j + 1] != '>')))
            return true;
        // Call statement: keep only prototype-helper calls.
        if (j < t.size() && t[j] == '(' && helpers.count(t.substr(0, i)))
            return true;
    }
    return false;
}

// Build the deno harness body (setup + filtered player + _solve).
std::optional<std::string> player_build_deno_script(const std::string& js) {
    auto body = player_unwrap_iife(js);
    if (!body) return std::nullopt;
    auto spans = player_split_statements(*body);
    if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG")) {
        size_t mx = 0;
        for (auto& span : spans)
            mx = std::max(mx, span.second >= span.first
                                  ? span.second - span.first
                                  : static_cast<size_t>(-1));
        std::fprintf(stderr, "[sig] body=%zu stmts=%zu max_stmt=%zu\n",
                     body->size(), spans.size(), mx);
    }
    std::vector<std::string> stmts;
    stmts.reserve(spans.size());
    for (auto& span : spans)
        stmts.push_back(body->substr(span.first, span.second - span.first));
    auto pool = player_extract_pool(stmts);
    if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
        std::fprintf(stderr, "[sig] pool=%zu\n", pool ? pool->size() : 0);
    auto candidate = player_find_candidate(stmts, pool);
    if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
        std::fprintf(stderr, "[sig] candidate=%s\n",
                     candidate ? candidate->name.c_str() : "(none)");
    if (!candidate) return std::nullopt;
    std::string prefix;
    std::string more_args;
    if (candidate->key) {
        if (auto args = player_find_args(stmts, candidate->name, *candidate->key)) {
            for (long long a : *args) more_args += std::to_string(a) + ", ";
        } else if (auto code = player_resolve_op(stmts[candidate->stmt_index],
                                                 *candidate->key)) {
            prefix = *code + ";\n";
        } else {
            return std::nullopt;
        }
    }
    auto helpers = player_prototype_helpers(stmts);
    std::string script =
        "if (typeof globalThis.XMLHttpRequest === \"undefined\") "
        "globalThis.XMLHttpRequest = { prototype: {} };\n"
        "globalThis.location = new URL(\"https://www.youtube.com/watch?v=yt-dlp-wins\");\n"
        "if (typeof globalThis.document === \"undefined\") globalThis.document = Object.create(null);\n"
        "if (typeof globalThis.navigator === \"undefined\") globalThis.navigator = Object.create(null);\n"
        "if (typeof globalThis.self === \"undefined\") globalThis.self = globalThis;\n"
        "if (typeof globalThis.window === \"undefined\") globalThis.window = globalThis;\n"
        "globalThis.window.location = globalThis.location;\n"
        "var _yt_player = {}; var g = _yt_player;\n";
    for (const auto& stmt : stmts) {
        if (player_trim(stmt) == "var window=this") continue;
        if (!player_keep_statement(stmt, helpers)) continue;
        script += stmt;
        script += ";\n";
    }
    script +=
        "const _solve = ({sig, n}) => {\n" + prefix +
        "  const url = (" + candidate->name + ")(" + more_args +
        "\"https://youtube.com/watch?v=yt-dlp-wins\", \"s\", "
        "sig ? encodeURIComponent(sig) : undefined);\n"
        "  url.set(\"n\", n);\n"
        "  const proto = Object.getPrototypeOf(url);\n"
        "  const keys = Object.keys(proto).concat(Object.getOwnPropertyNames(proto));\n"
        "  for (const key of keys) {\n"
        "    if (![\"constructor\", \"set\", \"get\", \"clone\"].includes(key)) "
        "{ url[key](); break; }\n"
        "  }\n"
        "  const s = url.get(\"s\");\n"
        "  return { sig: s ? decodeURIComponent(s) : null, "
        "n: url.get(\"n\") ?? null };\n"
        "};\n";
    return script;
}

}  // namespace

bool youtube_deno_available(std::string* path_out) {
    std::optional<std::string> configured;
    if (const char* env = std::getenv("YTDLP_CPP_DENO"); env && *env)
        configured = env;
    DenoJsRuntime runtime(configured);
    auto info = runtime.info();
    if (!info || !info->supported) return false;
    if (path_out) *path_out = info->path;
    return true;
}

std::optional<YoutubePlayerSolver> YoutubePlayerSolver::from_player_js(
    std::string player_js) {
    YoutubePlayerSolver solver;
    solver.sts_ = player_sts(player_js);
    if (auto classic = player_extract_classic(player_js)) {
        solver.classic_code_ = classic->code;
        solver.classic_sig_name_ = classic->sig_name;
        solver.classic_n_name_ = classic->n_name;
    }
    solver.player_js_ = std::move(player_js);
    if (!solver.sts_ && solver.classic_code_.empty()) return std::nullopt;
    return solver;
}

std::optional<YoutubePlayerSolver> YoutubePlayerSolver::from_cached_script(
    std::string script, long long sts) {
    if (script.empty() || script.size() > (16u << 20)) return std::nullopt;
    YoutubePlayerSolver solver;
    solver.sts_ = sts;
    solver.deno_script_ = std::move(script);
    solver.deno_script_tried_ = true;
    return solver;
}

const std::string& YoutubePlayerSolver::deno_script() {
    if (!deno_script_tried_) {
        deno_script_tried_ = true;
        if (!player_js_.empty()) {
            if (auto script = player_build_deno_script(player_js_))
                deno_script_ = std::move(*script);
        }
    }
    return deno_script_;
}

YoutubeSolveResult YoutubePlayerSolver::solve(
    const std::vector<std::string>& sig_challenges,
    const std::vector<std::string>& n_challenges) {
    YoutubeSolveResult out;
    if (sig_challenges.empty() && n_challenges.empty()) return out;
    // 1. Built-in interpreter (classic players only).
    if (!classic_code_.empty() &&
        (sig_challenges.empty() || !classic_sig_name_.empty()) &&
        (n_challenges.empty() || !classic_n_name_.empty())) {
        try {
            JSInterpreter interp(classic_code_);
            YoutubeSolveResult result;
            bool ok = true;
            for (const auto& challenge : sig_challenges) {
                JSValue value = interp.call_function(
                    classic_sig_name_, {JSValue::string(challenge)});
                if (!value.is_string() || value.str_.empty()) { ok = false; break; }
                result.sig[challenge] = value.str_;
            }
            if (ok) {
                for (const auto& challenge : n_challenges) {
                    JSValue value = interp.call_function(
                        classic_n_name_, {JSValue::string(challenge)});
                    if (!value.is_string() || value.str_.empty() ||
                        value.str_.find("enhanced_except") != std::string::npos) {
                        ok = false;
                        break;
                    }
                    result.n[challenge] = value.str_;
                }
            }
            if (ok) {
                out = std::move(result);
                out.engine = "jsinterp";
                return out;
            }
        } catch (...) {
            // Fall through to deno.
        }
    }
    // 2. Deno fallback (sandboxed: no permissions granted).
    std::string deno_path;
    if (!youtube_deno_available(&deno_path)) return out;
    const std::string& script = deno_script();
    if (script.empty()) return out;
    Value request = Value::object({});
    Value::Array sig_arr, n_arr;
    for (const auto& c : sig_challenges) sig_arr.push_back(Value(c));
    for (const auto& c : n_challenges) n_arr.push_back(Value(c));
    request.set("sig", Value(std::move(sig_arr)));
    request.set("n", Value(std::move(n_arr)));
    // Indirect eval keeps the player code in sloppy mode (it
    // assigns undeclared globals); deno's stdin module is strict.
    std::string program =
        "const _solve = (0, eval)(" + Value(script + ";_solve").dump() + ");\n"
        "const _req = " + request.dump() + ";\n"
        "const _out = {sig: {}, n: {}};\n"
        "for (const ch of _req.sig) _out.sig[ch] = _solve({sig: ch}).sig;\n"
        "for (const ch of _req.n) _out.n[ch] = _solve({n: ch}).n;\n"
        "console.log(JSON.stringify(_out));\n";
    ProcessOptions opts;
    opts.stdin_data = program;
    // Player code is untrusted: cap the capture and bound the
    // run so an infinite loop in the solver cannot hang us.
    opts.max_output_bytes = 1u << 20;
    opts.max_stderr_bytes = 1u << 20;
    opts.timeout = std::chrono::seconds(60);
    ProcessResult result = run_process(
        {deno_path, "run", "--no-prompt", "--no-check", "-"}, opts);
    if (result.returncode != 0 || result.output_limit_exceeded)
        return out;
    try {
        Value parsed = parse_json(result.stdout_text);
        auto collect = [&](const char* key,
                           std::map<std::string, std::string>& dest) {
            const Value* obj = parsed.find(key);
            if (!obj || !obj->is_object()) return;
            for (const auto& kv : obj->as_object())
                if (kv.second.is_string() && !kv.second.as_string().empty())
                    dest[kv.first] = kv.second.as_string();
        };
        collect("sig", out.sig);
        collect("n", out.n);
        if (!out.sig.empty() || !out.n.empty()) out.engine = "deno";
    } catch (...) {
        return YoutubeSolveResult{};
    }
    return out;
}

namespace {

// ---- sig/n enrichment (tv_samsung cipher + web_safari HLS) ----
bool sig_enrichment_enabled() {
    if (const char* off = std::getenv("YTDLP_CPP_NO_YT_SIG"); off && *off)
        return false;
    if (const char* mode = std::getenv("YTDLP_CPP_YT_SIG");
        mode && std::string(mode) == "jsinterp")
        return true;
    static const bool deno = youtube_deno_available();
    return deno;
}

std::filesystem::path player_cache_path() {
    std::filesystem::path base;
    if (const char* xdg = std::getenv("XDG_CACHE_HOME"); xdg && *xdg)
        base = xdg;
    else if (const char* home = std::getenv("HOME"); home && *home)
        base = std::filesystem::path(home) / ".cache";
    else
        return {};
    return base / "ytdlp-cpp" / "youtube-player.json";
}

std::optional<YoutubePlayerSolver> load_cached_solver() {
    if (const char* off = std::getenv("YTDLP_CPP_YT_SIG_NOCACHE"); off && *off)
        return std::nullopt;
    auto path = player_cache_path();
    if (path.empty()) return std::nullopt;
    std::ifstream in(path);
    if (!in) return std::nullopt;
    std::string text((std::istreambuf_iterator<char>(in)),
                     std::istreambuf_iterator<char>());
    if (text.empty() || text.size() > (20u << 20)) return std::nullopt;
    try {
        Value cache = parse_json(text);
        double saved_at = cache.get_number("saved_at", 0);
        double now = std::chrono::duration<double>(
                         std::chrono::system_clock::now().time_since_epoch())
                         .count();
        if (saved_at <= 0 || now - saved_at > 12 * 3600) return std::nullopt;
        long long sts = static_cast<long long>(cache.get_number("sts", 0));
        std::string script = cache.get_string("script");
        if (sts <= 0 || script.empty()) return std::nullopt;
        return YoutubePlayerSolver::from_cached_script(std::move(script), sts);
    } catch (...) {
        return std::nullopt;
    }
}

void store_cached_solver(YoutubePlayerSolver& solver) {
    if (const char* off = std::getenv("YTDLP_CPP_YT_SIG_NOCACHE"); off && *off)
        return;
    if (!solver.sts()) return;
    const std::string& script = solver.deno_script();
    if (script.empty()) return;
    auto path = player_cache_path();
    if (path.empty()) return;
    try {
        std::filesystem::create_directories(path.parent_path());
        Value cache = Value::object({});
        cache.set("sts", Value(*solver.sts()));
        cache.set("script", Value(script));
        cache.set("saved_at",
                  Value(std::chrono::duration<double>(
                            std::chrono::system_clock::now()
                                .time_since_epoch())
                            .count()));
        std::ofstream out(path, std::ios::trunc);
        if (out) out << cache.dump();
    } catch (...) {
        // Cache is best-effort.
    }
}

// Player JS URL from the embed page (much smaller than the watch
// page), rewritten to the es6_tcl variant the solver is measured
// against; the embed variant is the fallback.
std::optional<std::string> fetch_player_js(ExtractContext& ctx,
                                           const std::string& video_id) {
    auto page = ctx.webpage("https://www.youtube.com/embed/" + video_id,
                            video_id, /*fatal=*/false);
    if (!page) return std::nullopt;
    const std::string marker = "/s/player/";
    std::string player_path;
    for (size_t pos = page->find(marker); pos != std::string::npos;
         pos = page->find(marker, pos + marker.size())) {
        size_t end = page->find_first_of("\"'<>\\ ", pos);
        if (end == std::string::npos) end = page->size();
        std::string candidate = page->substr(pos, end - pos);
        if (candidate.size() > 3 &&
            candidate.compare(candidate.size() - 3, 3, ".js") == 0) {
            player_path = std::move(candidate);
            break;
        }
    }
    if (player_path.empty()) return std::nullopt;
    // Path must look like /s/player/<hex>/.../base.js; anything
    // else is page-controlled text we do not follow.
    if (player_path.find("..") != std::string::npos ||
        player_path.find_first_of("\"'<>\\ ") != std::string::npos)
        return std::nullopt;
    std::string player_url = "https://www.youtube.com" + player_path;
    std::vector<std::string> candidates;
    if (auto variant = youtube_construct_player_url(
            std::nullopt, std::nullopt, player_url, "es6_tcl", "actual"))
        candidates.push_back(*variant);
    candidates.push_back(player_url);
    for (const auto& candidate : candidates) {
        if (auto js = ctx.webpage(candidate, video_id, /*fatal=*/false);
            js && js->size() > 100000)
            return js;
    }
    return std::nullopt;
}

std::optional<Value> player_request(ExtractContext& ctx,
                                    const std::string& video_id,
                                    const Client& client, long long sts) {
    Value body = Value::object({});
    body.set("context", Value::object({{"client", client.context_client}}));
    body.set("videoId", Value(video_id));
    body.set("playbackContext",
             Value::object({{"contentPlaybackContext",
                             Value::object({
                                 {"html5Preference",
                                  Value("HTML5_PREF_WANTS")},
                                 {"signatureTimestamp", Value(sts)},
                             })}}));
    FetchRequest req;
    req.url = "https://www.youtube.com/youtubei/v1/player";
    req.video_id = video_id;
    req.data = body.dump();
    req.headers = {{"Content-Type", "application/json"},
                   {"User-Agent", client.user_agent}};
    req.query = {{"prettyPrint", "false"}};
    try {
        auto res = ctx.fetch(req);
        if (!res) return std::nullopt;
        return parse_json(res->content);
    } catch (...) {
        return std::nullopt;
    }
}

std::string percent_decode(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() &&
            std::isxdigit(static_cast<unsigned char>(s[i + 1])) &&
            std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
            out += static_cast<char>(
                std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
            i += 2;
        } else if (s[i] == '+') {
            out += ' ';
        } else {
            out += s[i];
        }
    }
    return out;
}

// First value of `key` in a query string (bare or after '?').
std::optional<std::string> query_value(const std::string& qs,
                                       const std::string& key) {
    size_t start = qs.find('?');
    start = start == std::string::npos ? 0 : start + 1;
    while (start < qs.size()) {
        size_t amp = qs.find('&', start);
        std::string pair = qs.substr(
            start, amp == std::string::npos ? std::string::npos : amp - start);
        size_t eq = pair.find('=');
        if (eq != std::string::npos && pair.substr(0, eq) == key)
            return percent_decode(pair.substr(eq + 1));
        if (amp == std::string::npos) break;
        start = amp + 1;
    }
    return std::nullopt;
}

void append_formats(Value& info, std::vector<Value>&& extra) {
    if (extra.empty()) return;
    Value* fmts = info.find("formats");
    if (!fmts || !fmts->is_array()) {
        info.set("formats", Value::array({}));
        fmts = info.find("formats");
    }
    for (auto& f : extra) fmts->as_array().push_back(std::move(f));
}

// Merge tv_samsung cipher formats and web_safari HLS formats into
// `base` (or build the info from tv_samsung alone when base is
// empty). Best effort: any failure leaves base untouched and
// returns it (or nullopt when there was no base).
std::optional<Value> enrich_with_sig_clients(
    ExtractContext& ctx, const std::string& video_id,
    std::optional<Value> base, YoutubeFormatProcessor* processor) {
    if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
        std::fprintf(stderr, "[sig] enrich enabled=%d\n",
                     sig_enrichment_enabled() ? 1 : 0);
    if (!sig_enrichment_enabled()) return base;
    for (int attempt = 0; attempt < 2; ++attempt) {
        bool used_cache = false;
        std::optional<YoutubePlayerSolver> solver;
        if (attempt == 0) {
            solver = load_cached_solver();
            used_cache = solver.has_value();
        }
        if (!solver) {
            auto js = fetch_player_js(ctx, video_id);
            if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
                std::fprintf(stderr, "[sig] player js=%zu\n",
                             js ? js->size() : 0);
            if (!js) return base;
            solver = YoutubePlayerSolver::from_player_js(std::move(*js));
            if (!solver || !solver->sts()) return base;
            store_cached_solver(*solver);
        }
        long long sts = *solver->sts();
        Client tv = tv_samsung_client();
        Client safari = web_safari_client();
        auto tv_pr = player_request(ctx, video_id, tv, sts);
        auto safari_pr = player_request(ctx, video_id, safari, sts);
        bool tv_ok = tv_pr && dig_str(*tv_pr, {"playabilityStatus", "status"}) ==
                                  std::optional<std::string>("OK");
        if (!tv_ok && used_cache) continue;  // stale sts: refetch once
        if (!tv_pr && !safari_pr) return base;

        // Collect challenges: sig lengths (solved via an identity
        // string, yielding the permutation spec) and n values.
        std::set<long long> sig_lengths;
        std::set<std::string> n_challenges;
        if (tv_ok) {
            for (const char* key : {"formats", "adaptiveFormats"}) {
                const Value* arr = dig(*tv_pr, {"streamingData", key});
                if (!arr || !arr->is_array()) continue;
                for (const Value& fmt : arr->as_array()) {
                    std::string cipher = fmt.get_string("signatureCipher");
                    if (cipher.empty()) continue;
                    if (auto s = query_value(cipher, "s"))
                        sig_lengths.insert(static_cast<long long>(s->size()));
                    if (auto u = query_value(cipher, "url"))
                        if (auto n = query_value(*u, "n")) n_challenges.insert(*n);
                }
            }
        }
        std::optional<std::string> hls_manifest;
        if (safari_pr)
            hls_manifest = dig_str(*safari_pr, {"streamingData", "hlsManifestUrl"});
        if (hls_manifest)
            if (auto n = youtube_manifest_n_challenge(*hls_manifest))
                n_challenges.insert(*n);
        if (sig_lengths.empty() && n_challenges.empty()) return base;

        std::vector<std::string> sig_challenges;
        std::map<std::string, long long> identity_length;
        for (long long len : sig_lengths) {
            if (len <= 0 || len > 256) continue;
            std::string identity;
            for (long long i = 0; i < len; ++i)
                identity += static_cast<char>(i);
            identity_length[identity] = len;
            sig_challenges.push_back(std::move(identity));
        }
        if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
            std::fprintf(stderr,
                         "[sig] enrich tv_ok=%d sig_lengths=%zu n=%zu "
                         "hls=%d\n",
                         tv_ok ? 1 : 0, sig_lengths.size(),
                         n_challenges.size(), hls_manifest ? 1 : 0);
        YoutubeSolveResult solved = solver->solve(
            sig_challenges,
            std::vector<std::string>(n_challenges.begin(), n_challenges.end()));
        if (solved.sig.empty() && solved.n.empty()) {
            if (used_cache) continue;
            return base;
        }
        std::map<long long, std::vector<int>> specs;
        for (const auto& [identity, result] : solved.sig) {
            long long len = identity_length[identity];
            std::vector<int> spec;
            bool ok = true;
            for (unsigned char c : result) {
                if (c >= len) { ok = false; break; }
                spec.push_back(c);
            }
            if (ok && !spec.empty()) specs[len] = std::move(spec);
        }
        if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
            std::fprintf(stderr,
                         "[sig] solved engine=%s sig=%zu n=%zu specs=%zu\n",
                         solved.engine.c_str(), solved.sig.size(),
                         solved.n.size(), specs.size());
        YoutubeFormatCallbacks callbacks;
        callbacks.sig_spec =
            [&](const std::optional<std::string>&, long long len)
            -> std::optional<std::vector<int>> {
            auto it = specs.find(len);
            if (it == specs.end()) return std::nullopt;
            return it->second;
        };
        callbacks.n_result =
            [&](const std::optional<std::string>&, const std::string& n)
            -> std::optional<std::string> {
            auto it = solved.n.find(n);
            if (it == solved.n.end()) return std::nullopt;
            return it->second;
        };

        YoutubeFormatProcessor local_proc;
        YoutubeFormatProcessor& proc = processor ? *processor : local_proc;
        std::optional<Value> info = base;
        if (tv_ok) {
            InfoOptions options;
            options.processor = &proc;
            options.callbacks = callbacks;
            // The format processor drops cipher formats without a
            // player URL; our callbacks ignore it (challenges are
            // pre-solved), so a sentinel is enough.
            options.player_url =
                "https://www.youtube.com/s/player/enrichment/base.js";
            options.storyboard = !info.has_value();
            try {
                Value tv_info = info_from_player_response(
                    *tv_pr, video_id, tv.name, tv.user_agent, options);
                const Value* fmts = tv_info.find("formats");
                if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
                    std::fprintf(stderr, "[sig] tv formats=%zu\n",
                                 fmts && fmts->is_array()
                                     ? fmts->as_array().size()
                                     : 0);
                std::vector<Value> extra;
                if (fmts && fmts->is_array())
                    extra.assign(fmts->as_array().begin(), fmts->as_array().end());
                if (!info) {
                    if (!extra.empty()) info = std::move(tv_info);
                } else {
                    append_formats(*info, std::move(extra));
                }
            } catch (const std::exception& e) {
                // Keep base; HLS below may still add formats.
                if (std::getenv("YTDLP_CPP_YT_SIG_DEBUG"))
                    std::fprintf(stderr, "[sig] tv merge failed: %s\n",
                                 e.what());
            } catch (...) {
                // Keep base; HLS below may still add formats.
            }
        }
        if (hls_manifest && info) {
            bool missing_pot = false;
            YoutubePotPolicy hls_policy;  // HLS: PO token not required
            auto transformed = proc.transform_manifest_url(
                *hls_manifest, "hls", safari.name, std::nullopt, hls_policy,
                /*is_premium_subscriber=*/false,
                /*player_token_provided=*/false, callbacks, missing_pot);
            if (transformed) {
                M3u8Opts opts;
                opts.fatal = false;
                auto hls_fmts = ctx.m3u8_formats(*transformed, video_id, opts);
                std::vector<Value> kept;
                Value headers = Value::object(
                    {{"User-Agent", Value(safari.user_agent)}});
                for (auto& f : hls_fmts) {
                    // itag from the variant URL (.../itag/96/...),
                    // as upstream's manifest loop extracts it.
                    std::optional<std::string> itag;
                    std::string url = f.get_string("url");
                    size_t pos = url.find("/itag/");
                    if (pos != std::string::npos) {
                        size_t start = pos + 6, end = start;
                        while (end < url.size() &&
                               std::isdigit(static_cast<unsigned char>(url[end])))
                            ++end;
                        if (end > start) itag = url.substr(start, end - start);
                    }
                    if (!proc.process_manifest_format(f, "hls", safari.name,
                                                      itag, missing_pot))
                        continue;
                    f.set("http_headers", headers);
                    kept.push_back(std::move(f));
                }
                append_formats(*info, std::move(kept));
            }
        }
        return info;
    }
    return base;
}

class YoutubeIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Youtube"; }
    std::string valid_url() const override {
        // Simplified upstream _VALID_URL (see header). No lookahead:
        // PyRegex/std::regex cannot express it, so suitable() below
        // excludes embed/live_stream and embed/videoseries.
        // Anchored at ^, scheme restricted to http/https (or
        // protocol-relative / bare host, as upstream), the fragment
        // prefix may not contain '?' (so a query string cannot fake
        // a #/watch path), and the 11-char id must be followed by a
        // non-id character or end-of-string (a 12+ char id is a
        // different id, not a prefix match).
        return R"RE(^(?:https?://|//)?(?:(?:[\w-]+\.)?(?:youtube(?:-nocookie|kids)?\.com)/(?:[^?#]*\#/)?(?:(?:v|embed|e|shorts|live)/|(?:(?:watch|movie)(?:_popup)?(?:\.php)?/?)?(?:\?|#!?)(?:[^#]*[&;])?v=)|youtu\.be/)(?P<id>[0-9A-Za-z_-]{11})(?:[^0-9A-Za-z_-]|$))RE";
    }
    bool suitable(const std::string& url) const override {
        // Whitespace/control characters never appear in a real URL
        // and are a classic smuggling vector (e.g. an embedded
        // newline splitting the request line downstream).
        for (unsigned char c : url)
            if (c <= 0x20 || c == 0x7F) return false;
        if (url.find("/embed/live_stream") != std::string::npos ||
            url.find("/embed/videoseries") != std::string::npos)
            return false;
        return InfoExtractor::suitable(url);
    }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        std::string video_id = match_id(url).value_or("");
        if (video_id.empty()) throw UnsupportedError(url);

        std::optional<std::string> playability_msg;
        bool fetch_failed = false;
        bool ok_but_no_formats = false;

        struct AttemptResult {
            Value info;
            YoutubeFormatProcessor processor;
        };
        auto attempt = [&](const Client& client,
                           const std::optional<std::string>& api_key)
            -> std::optional<AttemptResult> {
            Value body = Value::object({});
            body.set("context",
                     Value::object({{"client", client.context_client}}));
            body.set("videoId", Value(video_id));
            Value checkok = youtube_get_checkok_params();
            for (auto& [k, v] : checkok.as_object()) body.set(k, v);
            FetchRequest req;
            req.url = "https://www.youtube.com/youtubei/v1/player";
            req.video_id = video_id;
            req.data = body.dump();
            req.headers = {{"Content-Type", "application/json"},
                           {"User-Agent", client.user_agent}};
            req.query = {{"prettyPrint", "false"}};
            if (api_key) req.query["key"] = *api_key;
            std::optional<FetchResult> res;
            try {
                res = ctx.fetch(req);
            } catch (...) {
                res = std::nullopt;
            }
            if (!res) {
                fetch_failed = true;
                return std::nullopt;
            }
            Value pr;
            try {
                pr = parse_json(res->content);
            } catch (...) {
                fetch_failed = true;
                return std::nullopt;
            }
            try {
                AttemptResult result;
                InfoOptions options;
                options.processor = &result.processor;
                Value info = info_from_player_response(
                    pr, video_id, client.name, client.user_agent, options);
                const Value* fmts = info.find("formats");
                bool has_formats =
                    fmts && fmts->is_array() && !fmts->as_array().empty();
                if (!has_formats) {
                    // Live streams may only carry an HLS manifest.
                    if (auto hls = dig_str(pr, {"streamingData",
                                                "hlsManifestUrl"})) {
                        M3u8Opts opts;
                        opts.fatal = false;
                        auto hls_fmts = ctx.m3u8_formats(*hls, video_id,
                                                         opts);
                        if (!hls_fmts.empty()) {
                            Value::Array arr;
                            for (auto& f : hls_fmts)
                                arr.push_back(std::move(f));
                            info.set("formats", Value(std::move(arr)));
                            result.info = std::move(info);
                            return result;
                        }
                    }
                    ok_but_no_formats = true;
                    return std::nullopt;
                }
                result.info = std::move(info);
                return result;
            } catch (const ExtractorError& e) {
                if (!playability_msg) playability_msg = e.what();
                return std::nullopt;
            }
        };

        for (const Client& client : clients()) {
            if (auto result = attempt(client, std::nullopt)) {
                auto enriched = enrich_with_sig_clients(
                    ctx, video_id, std::move(result->info),
                    &result->processor);
                if (enriched) return *enriched;
            }
        }

        // Last resort when the keyless path broke at fetch level or
        // yielded no formats (not on a definitive playability error
        // such as age gate / private / unavailable): reuse the ytcfg
        // INNERTUBE_API_KEY from the watch page, runtime only.
        if ((fetch_failed || ok_but_no_formats) && !playability_msg) {
            if (auto page = ctx.webpage(
                    "https://www.youtube.com/watch?v=" + video_id, video_id,
                    /*fatal=*/false)) {
                const std::string marker = "\"INNERTUBE_API_KEY\":\"";
                size_t pos = page->find(marker);
                if (pos != std::string::npos) {
                    size_t start = pos + marker.size();
                    size_t end = page->find('"', start);
                    if (end != std::string::npos && end > start) {
                        std::string key = page->substr(start, end - start);
                        if (auto result = attempt(clients().front(), key)) {
                            auto enriched = enrich_with_sig_clients(
                                ctx, video_id, std::move(result->info),
                                &result->processor);
                            if (enriched) return *enriched;
                        }
                    }
                }
            }
        }

        if (!playability_msg) {
            // Plain clients yielded nothing usable; the cipher
            // client may still work once sig/n are solved.
            if (auto rescued = enrich_with_sig_clients(
                    ctx, video_id, std::nullopt, nullptr))
                return *rescued;
        }
        if (playability_msg) throw ExtractorError(*playability_msg, true);
        if (ok_but_no_formats)
            throw ExtractorError(
                video_id + ": No video formats found! This video may "
                           "require a PO token or signature solving "
                           "(install deno for the sig/n solver)",
                true);
        throw ExtractorError(video_id +
                                 ": Unable to download player response",
                             true);
    }
};

}  // namespace

void register_youtube_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<YoutubeIE>());
}

}  // namespace ytdlp
