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
// PO token), so no sig/n solving or PO-token fetch is needed on this
// path. tv (TVHTML5) returned UNPLAYABLE "The page needs to be
// reloaded" and web/mweb likewise, so they are not in the loop.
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
// - Formats whose URL needs sig/n solving (signatureCipher, or an
//   `n` query param) are dropped by YoutubeFormatProcessor because no
//   player-JS solver callbacks are wired; PO-token-required formats
//   are likewise not fetched (the clients above do not require one
//   as measured; if YouTube starts requiring it, formats will come
//   back empty and extraction errors instead of returning dead URLs).
// - HLS manifest formats are only fetched when no https format was
//   usable (live streams); upstream also merges ios HLS formats.
// - Subtitles: one vtt entry per caption track (upstream emits
//   several fmt variants); translated tracks are not requested.
// - _VALID_URL covers youtube.com / youtube-nocookie.com /
//   youtubekids.com (any subdomain) and youtu.be; upstream's long
//   Invidious/Piped mirror host list is not reproduced.
// - Age-gated / login-required / private / unavailable videos raise
//   ExtractorError with the playability reason; no bypass is tried.
#include "extractors_youtube.hpp"

#include <algorithm>
#include <cstdlib>
#include <cctype>
#include <optional>
#include <string>
#include <utility>
#include <vector>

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

}  // namespace

Value youtube_info_from_player_response(const Value& pr,
                                        const std::string& video_id,
                                        const std::string& client_name,
                                        const std::string& user_agent) {
    if (auto err = playability_error(pr, video_id))
        throw ExtractorError(*err, true);

    const Value* vd = dig(pr, {"videoDetails"});
    Value empty = Value::object({});
    const Value& details = vd ? *vd : empty;
    const Value* mf = dig(pr, {"microformat", "playerMicroformatRenderer"});
    const Value& micro = mf ? *mf : empty;

    auto duration = dig_num(details, {"lengthSeconds"});

    // ---- formats (https via the shared processor; cipher/n formats
    // are dropped there, see header) ----
    std::vector<Value> streams;
    streams.reserve(64);
    for (const char* key : {"formats", "adaptiveFormats"}) {
        if (const Value* arr = dig(pr, {"streamingData", key});
            arr && arr->is_array())
            streams.insert(streams.end(), arr->as_array().begin(),
                           arr->as_array().end());
    }
    YoutubeFormatProcessor proc;
    auto meta = youtube_list_formats_meta(
        mf ? Value::array({*mf}) : Value::array({}), details);
    proc.live_status = meta.live_status.value_or("");
    YoutubePotPolicy policy;  // measured: no PO token required
    std::vector<Value> formats = proc.process_https_formats(
        streams, client_name, std::nullopt, duration, policy,
        /*is_premium_subscriber=*/false,
        /*player_token_provided=*/false, YoutubeFormatCallbacks{});
    // One shared headers object for all formats (Value objects are
    // shared_ptr-backed; nothing mutates a format's http_headers in
    // place downstream, they are only read / replaced wholesale).
    {
        Value headers =
            Value::object({{"User-Agent", Value(user_agent)}});
        for (auto& f : formats) f.set("http_headers", headers);
    }
    if (duration) {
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

namespace {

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

        auto attempt = [&](const Client& client,
                           const std::optional<std::string>& api_key)
            -> std::optional<Value> {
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
                Value info = youtube_info_from_player_response(
                    pr, video_id, client.name, client.user_agent);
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
                            return info;
                        }
                    }
                    ok_but_no_formats = true;
                    return std::nullopt;
                }
                return info;
            } catch (const ExtractorError& e) {
                if (!playability_msg) playability_msg = e.what();
                return std::nullopt;
            }
        };

        for (const Client& client : clients())
            if (auto info = attempt(client, std::nullopt)) return *info;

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
                        if (auto info = attempt(clients().front(), key))
                            return *info;
                    }
                }
            }
        }

        if (playability_msg) throw ExtractorError(*playability_msg, true);
        if (ok_but_no_formats)
            throw ExtractorError(
                video_id + ": No video formats found! This video may "
                           "require a PO token or signature solving, "
                           "which this extractor does not provide",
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
