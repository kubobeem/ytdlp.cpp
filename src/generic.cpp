// Generic extractor. See generic.hpp for deviations.
#include "generic.hpp"

#include <algorithm>
#include <cctype>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include "extractor_common.hpp"
#include "utils_date.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_str.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

// Embed/entry caps: the upstream registry scan is unbounded, but this
// port keeps a hard budget so a hostile page cannot mint unbounded
// entries (or quoted-html recursion) from one fetch.
constexpr size_t kMaxEmbeds = 512;
constexpr size_t kMaxFeedEntries = 4096;
constexpr int kMaxQuotedDepth = 1;

bool starts_with(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::string lower_of(std::string s) {
    for (auto& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}
std::optional<std::string> jstr(const Value& v, const std::string& key) {
    if (!v.is_object()) return std::nullopt;
    const Value* f = v.find(key);
    if (f && f->is_string() && !f->as_string().empty()) return f->as_string();
    return std::nullopt;
}
Value str_or_null(const std::optional<std::string>& s) {
    return s ? Value(*s) : Value();
}
// First <tag>...</tag> body (hand scan; std::regex recurses per char
// and feed documents can be large).
std::optional<std::string> tag_text(const std::string& xml, const std::string& tag) {
    std::string open = "<" + tag;
    size_t pos = 0;
    while (true) {
        size_t at = xml.find(open, pos);
        if (at == std::string::npos) return std::nullopt;
        size_t after = at + open.size();
        if (after < xml.size() &&
            (xml[after] == '>' || xml[after] == ' ' || xml[after] == '\t' ||
             xml[after] == '\r' || xml[after] == '\n' || xml[after] == '/')) {
            size_t gt = xml.find('>', after);
            if (gt == std::string::npos) return std::nullopt;
            if (gt > at && xml[gt - 1] == '/') return std::string("");
            std::string close = "</" + tag + ">";
            size_t end = xml.find(close, gt + 1);
            if (end == std::string::npos) return std::nullopt;
            std::string text = trim(xml.substr(gt + 1, end - gt - 1));
            if (starts_with(text, "<![CDATA[") && text.size() >= 12)
                text = text.substr(9, text.size() - 12);
            return trim(unescape_html(text));
        }
        pos = at + 1;
    }
}
// Attribute value from the first <tag ... attr="..."> in xml.
std::optional<std::string> tag_attr(const std::string& xml, const std::string& tag,
                                    const std::string& attr) {
    size_t at = xml.find("<" + tag);
    if (at == std::string::npos) return std::nullopt;
    size_t gt = xml.find('>', at);
    if (gt == std::string::npos) return std::nullopt;
    Value attrs = extract_attributes(xml.substr(at, gt - at + 1));
    return jstr(attrs, attr);
}
// Python GenericIE._extract_embeds check_video().
bool check_video(const std::string& vurl) {
    std::string low = lower_of(vurl);
    if (low.find("youtube.com/watch") != std::string::npos ||
        low.find("youtube.com/embed/") != std::string::npos ||
        low.find("youtube-nocookie.com/embed/") != std::string::npos ||
        low.find("youtu.be/") != std::string::npos)
        return true;
    if (starts_with(low, "rtmp://") || starts_with(low, "rtmpe://") ||
        starts_with(low, "rtmps://"))
        return true;
    std::string path = vurl.substr(0, vurl.find_first_of("?#"));
    auto ext = determine_ext(path, std::nullopt);
    if (!ext) return false;
    static const std::set<std::string> kBlocked = {
        "swf", "png", "jpg", "srt", "sbv", "sub", "vtt", "ttml", "js", "xml"};
    return !kBlocked.count(lower_of(*ext));
}
bool is_youtube_url(const std::string& vurl) {
    std::string low = lower_of(vurl);
    return low.find("youtube.com/watch") != std::string::npos ||
           low.find("youtube.com/embed/") != std::string::npos ||
           low.find("youtube-nocookie.com/embed/") != std::string::npos ||
           low.find("youtu.be/") != std::string::npos;
}
// MEDIA_EXTENSIONS (utils/_utils.py), plus 'ts' kept from the earlier
// extension-only direct-link heuristic (no Content-Type available).
const std::set<std::string>& media_exts() {
    static const std::set<std::string> kExts = {
        // video
        "avi", "flv", "mkv", "mov", "mp4", "webm", "3g2", "3gp", "f4v",
        "mk3d", "divx", "mpg", "ogv", "m4v", "wmv", "ts",
        // audio
        "aiff", "alac", "flac", "m4a", "mka", "mp3", "ogg", "opus", "wav",
        "aac", "ape", "asf", "f4a", "f4b", "m4b", "m4r", "oga", "ogx",
        "spx", "vorbis", "wma", "weba"};
    return kExts;
}
const std::set<std::string>& audio_exts() {
    static const std::set<std::string> kExts = {
        "aiff", "alac", "flac", "m4a", "mka", "mp3", "ogg", "opus", "wav",
        "aac", "ape", "asf", "f4a", "f4b", "m4b", "m4r", "oga", "ogx",
        "spx", "vorbis", "wma", "weba"};
    return kExts;
}

class GenericIE : public InfoExtractor {
public:
    std::string ie_key() const override { return "Generic"; }
    std::string valid_url() const override { return ".*"; }

    Value real_extract(const std::string& url, ExtractContext& ctx) override {
        if (starts_with(url, "//")) return url_result("https:" + url);
        // No scheme: default_search handling.
        static const std::regex scheme_re(R"RE(^[A-Za-z][A-Za-z0-9+.-]*:)RE");
        if (!std::regex_search(url, scheme_re)) {
            // Upstream: only None (absent) becomes
            // "fixup_error"; an explicit "" is kept and falls
            // through to url_result(":" + url).
            std::string default_search = "fixup_error";
            if (const Value* ds = ctx.params.find("default_search");
                ds && ds->is_string())
                default_search = ds->as_string();
            if (default_search == "auto" || default_search == "auto_warning" ||
                default_search == "fixup_error") {
                static const std::regex host_re(R"RE(^[^\s/]+\.[^\s/]+/)RE");
                if (std::regex_search(url, host_re)) {
                    if (ctx.warn)
                        ctx.warn("The url doesn't specify the protocol, trying with https");
                    return url_result("https://" + url);
                }
                if (default_search != "fixup_error") {
                    if (default_search == "auto_warning") {
                        if (url == "url" || url == "URL")
                            throw ExtractorError(
                                "Invalid URL:  '" + url +
                                "' . Call yt-dlp like this:  yt-dlp -v "
                                "\"https://www.youtube.com/watch?v=YE7VzlLtp-4\"  ");
                        if (ctx.warn)
                            ctx.warn("Falling back to youtube search for  " +
                                     url +
                                     " . Set --default-search \"auto\" to "
                                     "suppress this warning.");
                    }
                    return url_result("ytsearch:" + url);
                }
            }
            if (default_search == "error" || default_search == "fixup_error")
                throw ExtractorError("'" + url + "' is not a valid URL");
            if (default_search.find(':') == std::string::npos) default_search += ':';
            return url_result(default_search + url);
        }

        auto [clean_url, smuggled] = unsmuggle_url(url, Value::object({}));
        std::optional<std::string> force_videoid;
        bool is_intentional = false;
        if (smuggled && smuggled->is_object()) {
            if (const Value* v = smuggled->find("force_videoid");
                v && v->is_string())
                force_videoid = v->as_string();
            if (const Value* v = smuggled->find("to_generic"); v && v->truthy())
                is_intentional = true;
        }
        std::string video_id = force_videoid ? *force_videoid : generic_id(clean_url);

        auto response = request_webpage(ctx.fetch, clean_url, video_id);
        if (!response) throw ExtractorError("Unable to download webpage");
        std::string new_url = response->final_url.empty() ? clean_url : response->final_url;
        if (new_url != extract_basic_auth(clean_url).first) {
            if (force_videoid)
                new_url = smuggle_url(new_url, Value::object(
                                                   {{"force_videoid", Value(*force_videoid)}}));
            return url_result(new_url);
        }
        const std::string& body = response->content;

        Value info = Value::object({});
        info.set("id", Value(video_id));
        info.set("title", str_or_null_title(clean_url));
        info.set("timestamp", Value());

        // Direct link by extension (Content-Type unavailable, see header).
        auto ext = determine_ext(clean_url, std::nullopt);
        std::string ext_low = ext ? lower_of(*ext) : "";
        if (ext && (ext_low == "m3u8" || ext_low == "f4m" || ext_low == "mpd" ||
                    ext_low == "smil" || ext_low == "xspf" ||
                    media_exts().count(ext_low))) {
            if (ext_low == "xspf") return extract_xspf(clean_url, video_id, body);
            if (ext_low == "smil") return ctx.smil_info(clean_url, video_id);
            if (ext_low == "m3u8") {
                auto [formats, subtitles] =
                    ctx.m3u8_formats_and_subtitles(clean_url, video_id, m3u8_opts());
                info.set("formats", Value(Value::Array(formats.begin(), formats.end())));
                info.set("subtitles", subtitles);
            } else if (ext_low == "mpd") {
                auto [formats, subtitles] =
                    ctx.mpd_formats_and_subtitles(clean_url, video_id);
                info.set("formats", Value(Value::Array(formats.begin(), formats.end())));
                info.set("subtitles", subtitles);
                bool dynamic = body.find("type=\"dynamic\"") != std::string::npos;
                info.set("live_status", dynamic ? Value("is_live") : Value());
            } else if (ext_low == "f4m") {
                auto formats = ctx.f4m_formats(clean_url, video_id);
                info.set("formats", Value(Value::Array(formats.begin(), formats.end())));
                info.set("subtitles", Value::object({}));
            } else {
                Value f = Value::object({});
                f.set("format_id", Value(ext_low));
                f.set("url", Value(clean_url));
                f.set("ext", Value(ext_low));
                if (audio_exts().count(ext_low)) f.set("vcodec", Value("none"));
                else f.set("vcodec", Value());
                info.set("formats", Value::array({f}));
                info.set("subtitles", Value::object({}));
                info.set("direct", Value(true));
            }
            info.set("http_headers", Value());
            return info;
        }

        if (!is_intentional && ctx.warn)
            ctx.warn("Falling back on generic information extractor");

        if (starts_with(body, "#EXTM3U")) {
            auto [formats, subtitles] =
                ctx.m3u8_formats_and_subtitles(clean_url, video_id, m3u8_opts());
            info.set("formats", Value(Value::Array(formats.begin(), formats.end())));
            info.set("subtitles", subtitles);
            return info;
        }

        std::vector<uint8_t> first_bytes(body.begin(),
                                         body.begin() + std::min<size_t>(body.size(), 512));
        if (!is_html(first_bytes)) {
            if (ctx.warn)
                ctx.warn("URL could be a direct video link, returning it as such.");
            // _UnsafeExtensionError.ALLOWED_EXTENSIONS subset: anything
            // outside known media/manifest extensions is unknown_video.
            static const std::set<std::string> kManifest = {
                "f4f", "f4m", "m3u8", "smil", "mpd"};
            std::string direct_ext =
                (media_exts().count(ext_low) || kManifest.count(ext_low))
                    ? ext_low
                    : "unknown_video";
            info.set("direct", Value(true));
            info.set("url", Value(clean_url));
            info.set("ext", Value(direct_ext));
            return info;
        }

        const std::string& webpage = body;
        // Manifest / feed documents.
        std::string head = trim(webpage.substr(0, 4096));
        if (head.find("<rss") != std::string::npos &&
            head.find("<rss") < head.find("<html")) {
            return extract_rss(clean_url, video_id, webpage);
        }
        if (head.find("xspf.org/ns/0") != std::string::npos &&
            head.find("<playlist") != std::string::npos) {
            return extract_xspf(clean_url, video_id, webpage);
        }
        if (head.find("<SmoothStreamingMedia") != std::string::npos) {
            auto formats = ctx.ism_formats(clean_url, video_id);
            info.set("formats", Value(Value::Array(formats.begin(), formats.end())));
            info.set("subtitles", Value::object({}));
            return info;
        }
        if (head.find("<MPD") != std::string::npos ||
            head.find(":MPD") != std::string::npos) {
            auto [formats, subtitles] = ctx.mpd_formats_and_subtitles(clean_url, video_id);
            info.set("formats", Value(Value::Array(formats.begin(), formats.end())));
            info.set("subtitles", subtitles);
            bool dynamic = webpage.find("type=\"dynamic\"") != std::string::npos;
            info.set("live_status", dynamic ? Value("is_live") : Value());
            return info;
        }
        if (head.find("ns.adobe.com/f4m") != std::string::npos) {
            auto formats = ctx.f4m_formats(clean_url, video_id);
            info.set("formats", Value(Value::Array(formats.begin(), formats.end())));
            return info;
        }
        if (head.find("<smil") != std::string::npos ||
            head.find(":smil") != std::string::npos) {
            return ctx.smil_info(clean_url, video_id);
        }

        info.set("title", Value(generic_title("", webpage).value_or("video")));
        info.set("description", og_search_description(webpage)
                                    ? Value(*og_search_description(webpage))
                                    : Value());
        info.set("thumbnail", og_search_thumbnail(webpage)
                                  ? Value(*og_search_thumbnail(webpage))
                                  : Value());
        auto age = rta_search(webpage);
        info.set("age_limit", age ? Value(*age) : Value());

        auto embeds = extract_embeds(clean_url, webpage, video_id, info, ctx, 0);
        if (embeds.size() == 1) {
            Value merged = embeds[0].deep_copy();
            for (const auto& [k, v] : info.as_object())
                if (!merged.contains(k) || merged.find(k)->is_null())
                    merged.set(k, v);
            return merged;
        }
        if (!embeds.empty()) {
            Value out = playlist_result(Value(embeds), video_id,
                                        generic_title("", webpage));
            for (const auto& [k, v] : info.as_object())
                if (k != "id" && k != "title") out.set(k, v);
            return out;
        }
        throw UnsupportedError(url);
    }

private:
    static M3u8Opts m3u8_opts() {
        M3u8Opts o;
        o.ext = "mp4";
        return o;
    }
    static Value str_or_null_title(const std::string& url) {
        auto t = generic_title(url, "");
        return t ? Value(*t) : Value();
    }

    // Python: _extract_rss. Enclosure wins over <link>; guid is smuggled
    // as force_videoid; itunes fields and pubDate are carried through.
    Value extract_rss(const std::string& url, const std::string& video_id,
                      const std::string& doc) {
        (void)video_id;
        // Channel header is everything before the first <item>.
        size_t first_item = doc.find("<item");
        std::string channel =
            first_item == std::string::npos ? doc : doc.substr(0, first_item);
        Value::Array entries;
        size_t pos = 0;
        while (entries.size() < kMaxFeedEntries) {
            size_t at = doc.find("<item", pos);
            if (at == std::string::npos) break;
            size_t gt = doc.find('>', at);
            if (gt == std::string::npos) break;
            size_t end = doc.find("</item>", gt);
            if (end == std::string::npos) break;
            std::string item = doc.substr(gt + 1, end - gt - 1);
            pos = end + 7;
            auto next_url = tag_attr(item, "enclosure", "url");
            if (!next_url) next_url = tag_text(item, "link");
            if (!next_url || next_url->empty()) continue;
            std::string entry_url = *next_url;
            if (auto guid = tag_text(item, "guid"); guid && !guid->empty())
                entry_url = smuggle_url(
                    entry_url, Value::object({{"force_videoid", Value(*guid)}}));
            Value extra = Value::object({});
            extra.set("description", str_or_null(tag_text(item, "description")));
            auto pub = tag_text(item, "pubDate");
            auto ts = pub ? unified_timestamp(*pub) : std::nullopt;
            extra.set("timestamp",
                      ts ? Value(static_cast<double>(*ts)) : Value());
            auto dur = tag_text(item, "itunes:duration");
            auto dur_v = dur ? parse_duration(*dur) : std::nullopt;
            extra.set("duration", dur_v ? Value(*dur_v) : Value());
            extra.set("thumbnail",
                      str_or_null(tag_attr(item, "itunes:image", "href")));
            extra.set("episode", str_or_null(tag_text(item, "itunes:title")));
            auto ep = tag_text(item, "itunes:episode");
            auto ep_n = ep ? str_to_int(*ep) : std::nullopt;
            extra.set("episode_number",
                      ep_n ? Value(static_cast<double>(*ep_n)) : Value());
            auto season = tag_text(item, "itunes:season");
            auto season_n = season ? str_to_int(*season) : std::nullopt;
            extra.set("season_number",
                      season_n ? Value(static_cast<double>(*season_n)) : Value());
            auto explicit_v = tag_text(item, "itunes:explicit");
            std::string ex = explicit_v ? lower_of(trim(*explicit_v)) : "";
            if (ex == "true" || ex == "yes") extra.set("age_limit", Value(18));
            else if (ex == "false" || ex == "no") extra.set("age_limit", Value(0));
            else extra.set("age_limit", Value());
            entries.push_back(url_result(entry_url, std::nullopt, std::nullopt,
                                         tag_text(item, "title"), true, extra));
        }
        return playlist_result(Value(entries), url, tag_text(channel, "title"),
                               tag_text(channel, "description"));
    }

    // Python: _parse_xspf. Each track is a url_result on its first
    // <location>, carrying every location as formats[] (s1:label /
    // s1:width / s1:height), creator/annotation/image/duration(ms).
    Value extract_xspf(const std::string& url, const std::string& video_id,
                       const std::string& doc) {
        Value::Array entries;
        size_t pos = 0;
        while (entries.size() < kMaxFeedEntries) {
            size_t at = doc.find("<track>", pos);
            if (at == std::string::npos) at = doc.find("<track ", pos);
            if (at == std::string::npos) break;
            size_t gt = doc.find('>', at);
            if (gt == std::string::npos) break;
            size_t end = doc.find("</track>", gt);
            if (end == std::string::npos) break;
            std::string track = doc.substr(gt + 1, end - gt - 1);
            pos = end + 8;
            Value::Array formats;
            std::optional<std::string> first_url;
            size_t lpos = 0;
            while (formats.size() < 100) {
                size_t lat = track.find("<location", lpos);
                if (lat == std::string::npos) break;
                size_t lgt = track.find('>', lat);
                if (lgt == std::string::npos) break;
                size_t lend = track.find("</location>", lgt);
                if (lend == std::string::npos) break;
                std::string attrs = track.substr(lat, lgt - lat + 1);
                std::string loc =
                    trim(unescape_html(track.substr(lgt + 1, lend - lgt - 1)));
                lpos = lend + 11;
                if (loc.empty()) continue;
                auto joined = urljoin(url, loc);
                std::string loc_url = joined ? *joined : loc;
                if (!first_url) first_url = loc_url;
                Value f = Value::object({});
                f.set("url", Value(loc_url));
                f.set("manifest_url", Value(url));
                Value attr_v = extract_attributes(attrs);
                f.set("format_id", str_or_null(jstr(attr_v, "s1:label")));
                auto w = jstr(attr_v, "s1:width");
                auto w_n = w ? str_to_int(*w) : std::nullopt;
                f.set("width", w_n ? Value(static_cast<double>(*w_n)) : Value());
                auto h = jstr(attr_v, "s1:height");
                auto h_n = h ? str_to_int(*h) : std::nullopt;
                f.set("height", h_n ? Value(static_cast<double>(*h_n)) : Value());
                formats.push_back(f);
            }
            if (!first_url) continue;
            Value extra = Value::object({});
            extra.set("uploader", str_or_null(tag_text(track, "creator")));
            extra.set("description", str_or_null(tag_text(track, "annotation")));
            auto dur = tag_text(track, "duration");
            auto dur_ms = dur ? str_to_int(*dur) : std::nullopt;
            extra.set("duration",
                      dur_ms ? Value(*dur_ms / 1000.0) : Value());
            extra.set("thumbnail", str_or_null(tag_text(track, "image")));
            extra.set("formats", Value(formats));
            entries.push_back(url_result(*first_url, std::nullopt,
                                         std::nullopt, tag_text(track, "title"),
                                         true, extra));
        }
        size_t first_track = doc.find("<track");
        std::string head =
            first_track == std::string::npos ? doc : doc.substr(0, first_track);
        return playlist_result(Value(entries), video_id, tag_text(head, "title"));
    }

    struct EmbedSink {
        std::vector<Value> embeds;
        std::set<std::string> seen;
        bool add(Value entry) {
            if (embeds.size() >= kMaxEmbeds) return false;
            std::string key;
            if (entry.is_object()) {
                key = entry.get_string("ie_key") + "\n" + entry.get_string("url") +
                      "\n" + entry.get_string("id");
            }
            if (!key.empty() && seen.count(key)) return false;
            seen.insert(key);
            embeds.push_back(std::move(entry));
            return true;
        }
        bool empty() const { return embeds.empty(); }
    };

    // Named site embeds (the _extract_from_webpage/_extract_embed_urls
    // of JWPlatform/BrightcoveLegacy/BrightcoveNew/Kaltura). The full
    // 125-pattern _EMBED_REGEX registry is not ported; see header.
    void site_embeds(const std::string& url, const std::string& webpage,
                     EmbedSink& sink) {
        auto joined_url = [&](const std::string& raw) {
            std::string clean = unescape_html(raw);
            auto joined = urljoin(url, clean);
            return joined ? *joined : clean;
        };
        // --- JWPlatform ---
        if (webpage.find("jwplatform.com/players/") != std::string::npos ||
            webpage.find("jwplayer.com/players/") != std::string::npos ||
            webpage.find("data-video-jw-id") != std::string::npos) {
            std::vector<std::string> found;
            for (auto& m : findall_regex(
                     R"RE(<(?:script|iframe)[^>]+?src=\\?["']?((?:https?:)?//(?:content\.jwplatform|cdn\.jwplayer)\.com/players/[a-zA-Z0-9]{8}))RE",
                     webpage))
                if (m.size() > 1) found.push_back(m[1]);
            if (found.empty())
                for (auto& m : findall_regex(
                         R"RE(<input[^>]+?value=\\?["']?((?:https?:)?//(?:content\.jwplatform|cdn\.jwplayer)\.com/players/[a-zA-Z0-9]{8}))RE",
                         webpage))
                    if (m.size() > 1) found.push_back(m[1]);
            if (!found.empty()) {
                for (auto& f : found)
                    sink.add(url_result(joined_url(f), std::string("JWPlatform")));
            } else {
                for (auto& m : findall_regex(
                         R"RE(<div\b[^>]* data-video-jw-id="([a-zA-Z0-9]{8})")RE",
                         webpage))
                    if (m.size() > 1)
                        sink.add(url_result("jwplatform:" + m[1],
                                            std::string("JWPlatform")));
            }
        }
        // --- BrightcoveNew ---
        if (webpage.find("players.brightcove.net") != std::string::npos ||
            webpage.find("data-video-id") != std::string::npos) {
            for (auto& m : findall_regex(
                     R"RE(<iframe[^>]+src=(["'])((?:https?:)?//players\.brightcove\.net/\d+/[^/]+/index\.html.+?)\1)RE",
                     webpage)) {
                if (m.size() < 3) continue;
                std::string bc = joined_url(m[2]);
                sink.add(url_result(
                    smuggle_url(bc, Value::object({{"referrer", Value(url)}})),
                    std::string("BrightcoveNew")));
            }
            // <video data-video-id data-account data-player data-embed>
            std::optional<std::string> script_account, script_player, script_embed;
            for (auto& m : findall_regex(
                     R"RE(<script[^>]+src=["'](?:https?:)?//players\.brightcove\.net/(\d+)/([^/]+)_([^/]+)/index(?:\.min)?\.js)RE",
                     webpage)) {
                if (m.size() > 3) {
                    script_account = m[1];
                    script_player = m[2];
                    script_embed = m[3];
                    break;
                }
            }
            for (auto& m : findall_regex(
                     R"RE((<video(?:-js)?\s+[^>]*\bdata-video-id\s*=\s*['"]?[^>]+>))RE",
                     webpage)) {
                if (m.size() < 2) continue;
                Value attrs = extract_attributes(m[1]);
                auto video_id = jstr(attrs, "data-video-id");
                auto account = jstr(attrs, "data-account");
                if (!account) account = script_account;
                if (!video_id || !account) continue;
                // No script tag and no validation fetch (upstream
                // _is_valid_url): require an explicit data-account so
                // unrelated data-video-id tags are not claimed.
                if (!script_account && !jstr(attrs, "data-account")) continue;
                std::string player = jstr(attrs, "data-player")
                                         .value_or(script_player.value_or("default"));
                std::string embed = jstr(attrs, "data-embed")
                                        .value_or(script_embed.value_or("default"));
                std::string bc = "https://players.brightcove.net/" + *account +
                                 "/" + player + "_" + embed +
                                 "/index.html?videoId=" + *video_id;
                sink.add(url_result(
                    smuggle_url(bc, Value::object({{"referrer", Value(url)}})),
                    std::string("BrightcoveNew")));
            }
        }
        // --- BrightcoveLegacy ---
        if (webpage.find("brightcove.com") != std::string::npos) {
            for (auto& m : findall_regex(
                     R"RE(<meta\s+(?:property|itemprop)=(['"])(?:og:video|embedURL)\1[^>]+content=(['"])(https?://(?:secure|c)\.brightcove\.com/[^'"]+)\2)RE",
                     webpage)) {
                if (m.size() < 4) continue;
                std::string bc = unescape_html(m[3]);
                if (bc.find("playerKey") == std::string::npos &&
                    bc.find("videoId") == std::string::npos &&
                    bc.find("idVideo") == std::string::npos)
                    continue;
                sink.add(url_result(
                    smuggle_url(bc, Value::object({{"Referer", Value(url)}})),
                    std::string("BrightcoveLegacy")));
            }
            for (auto& m : findall_regex(
                     R"RE(<iframe[^>]+src=(['"])((?:https?:)?//link\.brightcove\.com/services/player/[^'"]+)\1)RE",
                     webpage)) {
                if (m.size() < 3) continue;
                sink.add(url_result(
                    smuggle_url(joined_url(m[2]),
                                Value::object({{"Referer", Value(url)}})),
                    std::string("BrightcoveLegacy")));
            }
        }
        // --- Kaltura ---
        if (webpage.find("kaltura") != std::string::npos ||
            webpage.find("kWidget") != std::string::npos) {
            auto add_kaltura = [&](const std::string& partner,
                                   const std::string& entry) {
                auto valid = [](const std::string& s) {
                    return !s.empty() &&
                           std::all_of(s.begin(), s.end(), [](unsigned char c) {
                               return std::isalnum(c) || c == '_' || c == '-';
                           });
                };
                if (!valid(partner) || !valid(entry)) return;
                std::string embed_url = "kaltura:" + partner + ":" + entry;
                // service_url from embedIframeJs script, as upstream.
                std::string needle = "/p/" + partner + "/sp/" + partner +
                                     "00/embedIframeJs";
                size_t at = webpage.find(needle);
                if (at != std::string::npos) {
                    size_t src = webpage.rfind("src=", at);
                    if (src != std::string::npos && at - src < 512) {
                        size_t q = src + 4;
                        if (q < webpage.size() &&
                            (webpage[q] == '"' || webpage[q] == '\'')) {
                            std::string service =
                                webpage.substr(q + 1, at - q - 1);
                            if (!service.empty())
                                embed_url = smuggle_url(
                                    embed_url,
                                    Value::object(
                                        {{"service_url", Value(service)}}));
                        }
                    }
                }
                sink.add(url_result(embed_url, std::string("Kaltura")));
            };
            bool any = false;
            for (auto& m : findall_regex(
                     R"RE((?s)kWidget\.(?:thumb)?[Ee]mbed\(\{.*?['"]wid['"]\s*:\s*['"]_?([^'"]+)['"].*?['"]entry_?[Ii]d['"]\s*:\s*['"]([^'"]+)['"])RE",
                     webpage)) {
                if (m.size() > 2) { add_kaltura(trim(m[1]), trim(m[2])); any = true; }
            }
            if (!any) {
                for (auto& m : findall_regex(
                         R"RE(<(?:iframe[^>]+src|meta[^>]+\bcontent)=["'][^"']*kaltura\.com/[^"']*\b(?:p|partner_id)/(\d+)[^"']*[?&;]entry_id=([^"'&]+))RE",
                         webpage))
                    if (m.size() > 2) add_kaltura(trim(m[1]), trim(m[2]));
            }
        }
    }

    // Python: _kvs_get_license_token / _kvs_get_real_url (pure).
    static std::vector<int> kvs_license_token(std::string license_code) {
        license_code.erase(std::remove(license_code.begin(), license_code.end(), '$'),
                           license_code.end());
        std::vector<int> values;
        for (char c : license_code)
            if (std::isdigit(static_cast<unsigned char>(c))) values.push_back(c - '0');
        std::string mod = license_code;
        std::replace(mod.begin(), mod.end(), '0', '1');
        size_t center = mod.size() / 2;
        auto to_ll = [](const std::string& s) -> long long {
            try { return std::stoll(s); } catch (...) { return 0; }
        };
        long long front = to_ll(mod.substr(0, center + 1));
        long long back = to_ll(mod.substr(center));
        std::string modlicense = std::to_string(4 * std::llabs(front - back));
        if (modlicense.size() > center + 1) modlicense = modlicense.substr(0, center + 1);
        std::vector<int> token;
        for (size_t i = 0; i < modlicense.size(); ++i) {
            int cur = modlicense[i] - '0';
            for (size_t off = 0; off < 4; ++off) {
                int v = (i + off < values.size()) ? values[i + off] : 0;
                token.push_back((v + cur) % 10);
            }
        }
        return token;
    }
    static std::string kvs_real_url(const std::string& video_url,
                                    const std::string& license_code) {
        const std::string prefix = "function/0/";
        if (!starts_with(video_url, prefix)) return video_url;
        std::string rest = video_url.substr(prefix.size());
        // Split scheme://host/path... ; hash is path segment index 3.
        size_t scheme_end = rest.find("://");
        size_t path_start = scheme_end == std::string::npos
                                ? 0
                                : rest.find('/', scheme_end + 3);
        if (path_start == std::string::npos) return video_url;
        std::string head = rest.substr(0, path_start);
        std::string path = rest.substr(path_start);
        std::string suffix;
        if (size_t q = path.find_first_of("?#"); q != std::string::npos) {
            suffix = path.substr(q);
            path = path.substr(0, q);
        }
        std::vector<std::string> parts;
        for (size_t i = 0;;) {
            size_t j = path.find('/', i);
            parts.push_back(path.substr(i, j == std::string::npos ? j : j - i));
            if (j == std::string::npos) break;
            i = j + 1;
        }
        constexpr size_t kHashLen = 32;
        if (parts.size() <= 3 || parts[3].size() < kHashLen) return video_url;
        auto token = kvs_license_token(license_code);
        if (token.size() < kHashLen) return video_url;
        std::string hash = parts[3].substr(0, kHashLen);
        std::vector<size_t> indices(kHashLen);
        for (size_t i = 0; i < kHashLen; ++i) indices[i] = i;
        long long accum = 0;
        for (long long src = static_cast<long long>(kHashLen) - 1; src >= 0; --src) {
            accum += token[static_cast<size_t>(src)];
            size_t dest = static_cast<size_t>((src + accum) % static_cast<long long>(kHashLen));
            std::swap(indices[static_cast<size_t>(src)], indices[dest]);
        }
        std::string shuffled;
        for (size_t idx : indices) shuffled += hash[idx];
        parts[3] = shuffled + parts[3].substr(kHashLen);
        std::string out = head;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (i) out += '/';
            out += parts[i];
        }
        return out + suffix;
    }
    // Python: _extract_kvs. Returns nullopt when no usable flashvars.
    std::optional<Value> extract_kvs(const std::string& url, const std::string& webpage) {
        size_t fv = webpage.find("flashvars");
        if (fv == std::string::npos) return std::nullopt;
        size_t brace = webpage.find('{', fv);
        if (brace == std::string::npos) return std::nullopt;
        // Balanced-brace scan respecting strings (bounded by page size).
        size_t depth = 0, end = std::string::npos;
        bool in_str = false;
        char quote = 0;
        for (size_t i = brace; i < webpage.size(); ++i) {
            char c = webpage[i];
            if (in_str) {
                if (c == '\\') ++i;
                else if (c == quote) in_str = false;
                continue;
            }
            if (c == '"' || c == '\'') { in_str = true; quote = c; }
            else if (c == '{') ++depth;
            else if (c == '}' && --depth == 0) { end = i; break; }
        }
        if (end == std::string::npos) return std::nullopt;
        auto parsed = parse_json_ie(js_to_json(webpage.substr(brace, end - brace + 1)),
                                    std::nullopt, nullptr, false);
        if (!parsed || !parsed->is_object()) return std::nullopt;
        const Value& flash = *parsed;
        auto fstr = [&](const std::string& k) -> std::optional<std::string> {
            const Value* v = flash.find(k);
            return v && v->is_string() ? std::optional<std::string>(v->as_string())
                                       : std::nullopt;
        };
        auto license = fstr("license_code").value_or("");
        Value::Array formats;
        for (const auto& [key, val] : flash.as_object()) {
            bool is_url_key = key == "video_url" ||
                              (starts_with(key, "video_alt_url") &&
                               key.find_first_not_of("0123456789", 13) == std::string::npos);
            if (!is_url_key || !val.is_string()) continue;
            if (val.as_string().find("/get_file/") == std::string::npos) continue;
            std::string format_id = fstr(key + "_text").value_or(key);
            auto joined = urljoin(url, kvs_real_url(val.as_string(), license));
            Value f = Value::object({});
            f.set("url", Value(joined ? *joined : val.as_string()));
            f.set("format_id", Value(format_id));
            f.set("ext", Value("mp4"));
            auto res = parse_resolution(format_id);
            if (res.empty()) res = parse_resolution(val.as_string());
            for (const auto& [rk, rv] : res) f.set(rk, Value(static_cast<double>(rv)));
            f.set("http_headers", Value::object({{"Referer", Value(url)}}));
            if (!f.contains("height")) f.set("quality", Value(1));
            formats.push_back(f);
        }
        if (formats.empty()) return std::nullopt;
        std::optional<std::string> display_id;
        for (const auto& pat : {R"RE(<link href="https?://[^"]+/([^"/]+)/?" rel="canonical"\s*/?>)RE",
                                R"RE(<link rel="canonical" href="https?://[^"]+/([^"/]+)/?"\s*/?>)RE"}) {
            auto found = findall_regex(pat, webpage);
            if (!found.empty() && found[0].size() > 1) {
                display_id = found[0][1];
                break;
            }
        }
        std::optional<std::string> title;
        auto titles = findall_regex(
            R"RE(<(?:h1|title)>(?:Video: )?(.+?)</(?:h1|title)>)RE", webpage);
        if (!titles.empty() && titles[0].size() > 1)
            title = unescape_html(trim(titles[0][1]));
        std::optional<std::string> thumb = fstr("preview_url");
        if (thumb && starts_with(*thumb, "//"))
            thumb = url.substr(0, url.find('/')) + *thumb;
        if (thumb) {
            auto joined = urljoin(url, *thumb);
            if (joined) thumb = joined;
        }
        Value info = Value::object({});
        info.set("id", str_or_null(fstr("video_id")));
        info.set("display_id", str_or_null(display_id));
        info.set("title", str_or_null(title));
        info.set("thumbnail", str_or_null(thumb));
        info.set("formats", Value(formats));
        return info;
    }

    // JSON-LD VideoObject/AudioObject subset (Python _search_json_ld
    // + the generic branch that smuggles force_videoid/to_generic).
    std::optional<Value> json_ld_embed(const std::string& url,
                                       const std::string& webpage,
                                       const std::string& video_id) {
        if (webpage.find("ld+json") == std::string::npos) return std::nullopt;
        for (const std::string& block : ld_json_blocks(webpage)) {
            auto parsed = parse_json_ie(block, video_id, nullptr, false);
            if (!parsed) continue;
            int budget = 512;
            std::optional<Value> hit;
            std::function<void(const Value&, int)> walk =
                [&](const Value& v, int depth) {
                    if (hit || depth > 8 || budget-- <= 0) return;
                    if (v.is_array()) {
                        for (const auto& e : v.as_array()) walk(e, depth + 1);
                        return;
                    }
                    if (!v.is_object()) return;
                    bool is_video = false;
                    if (const Value* t = v.find("@type")) {
                        if (t->is_string())
                            is_video = t->as_string() == "VideoObject" ||
                                       t->as_string() == "AudioObject";
                        else if (t->is_array())
                            for (const auto& e : t->as_array())
                                if (e.is_string() &&
                                    (e.as_string() == "VideoObject" ||
                                     e.as_string() == "AudioObject"))
                                    is_video = true;
                    }
                    if (is_video) {
                        if (auto content = jstr(v, "contentUrl")) {
                            std::string joined =
                                urljoin(url, unescape_html(*content))
                                    .value_or(*content);
                            if (joined != url) {
                                Value extra = Value::object({});
                                extra.set("title", str_or_null(jstr(v, "name")));
                                extra.set("description",
                                          str_or_null(jstr(v, "description")));
                                auto dur = jstr(v, "duration");
                                auto dur_v = dur ? parse_duration(*dur)
                                                 : std::nullopt;
                                extra.set("duration",
                                          dur_v ? Value(*dur_v) : Value());
                                if (auto enc = jstr(v, "encodingFormat")) {
                                    if (auto ext = mimetype2ext(*enc))
                                        extra.set("ext", Value(*ext));
                                }
                                auto up = jstr(v, "uploadDate");
                                auto ts = up ? unified_timestamp(*up)
                                             : std::nullopt;
                                extra.set("timestamp",
                                          ts ? Value(static_cast<double>(*ts))
                                             : Value());
                                auto thumb = jstr(v, "thumbnailUrl");
                                if (!thumb) thumb = jstr(v, "thumbnail");
                                extra.set("thumbnail", str_or_null(thumb));
                                if (const Value* author = v.find("author")) {
                                    if (author->is_string())
                                        extra.set("uploader", *author);
                                    else
                                        extra.set("uploader",
                                                  str_or_null(jstr(*author, "name")));
                                }
                                Value smuggled = Value::object({});
                                smuggled.set("force_videoid", Value(video_id));
                                smuggled.set("to_generic", Value(true));
                                smuggled.set("referer", Value(url));
                                hit = url_result(smuggle_url(joined, smuggled),
                                                 std::nullopt, std::nullopt,
                                                 std::nullopt, true, extra);
                                return;
                            }
                        }
                    }
                    for (const auto& [k, child] : v.as_object()) walk(child, depth + 1);
                };
            walk(*parsed, 0);
            if (hit) return hit;
        }
        return std::nullopt;
    }

    // Fallback regex chain (Python _extract_embeds tail): the first
    // category with a check_video() hit wins; entries carry
    // id/uploader/title/age_limit/http_headers like upstream, with
    // m3u8/mpd/f4m expanded through the manifest helpers.
    std::vector<Value> fallback_embeds(const std::string& url,
                                       const std::string& webpage,
                                       const std::string& video_id,
                                       const Value& info, ExtractContext& ctx) {
        std::vector<std::string> found;
        auto collect = [&](const std::string& pattern, size_t group = 1,
                           bool reject_numeric_ext = false) {
            found.clear();
            for (auto& m : findall_regex(pattern, webpage)) {
                if (m.size() <= group || !check_video(m[group])) continue;
                if (reject_numeric_ext) {
                    // Upstream lookahead (?!...\.[0-9]+['"]) is not
                    // supported by PyRegex; post-filter instead.
                    const std::string& v = m[group];
                    size_t dot = v.rfind('.');
                    if (dot != std::string::npos && dot + 1 < v.size() &&
                        std::all_of(v.begin() + dot + 1, v.end(),
                                    [](unsigned char c) { return std::isdigit(c); }))
                        continue;
                }
                found.push_back(m[group]);
                if (found.size() >= kMaxEmbeds) break;
            }
            return !found.empty();
        };
        bool hit =
            collect(R"RE(flashvars: ['"](?:.*&)?file=(http[^'"&]*))RE") ||
            collect(R"RE((?s)(?:jw_plugins|JWPlayerOptions|jwplayer\s*\(\s*["'][^'"]+["']\s*\)\s*\.setup).*?['"]?file['"]?\s*:\s*["'](.*?)["'])RE") ||
            collect(R"RE([^A-Za-z0-9]?(?:file|source)=(http[^'"&]*))RE") ||
            collect(R"RE([^A-Za-z0-9]?(?:file|video_url)["']?:\s*["'](http[^'"]+)["'])RE", 1, true) ||
            collect(R"RE((?s)flowplayer\("[^"]+",\s*\{[^}]+?\}\s*,\s*\{[^}]+?["']?clip["']?\s*:\s*\{\s*["']?url["']?\s*:\s*["']([^"']+)["'])RE") ||
            collect(R"RE(cinerama\.embedPlayer\(\s*'[^']+',\s*'([^']+)')RE");
        if (!hit) {
            // Cinerama upstream is not check_video-filtered; retry raw.
            found.clear();
            for (auto& m : findall_regex(
                     R"RE(cinerama\.embedPlayer\(\s*'[^']+',\s*'([^']+)')RE",
                     webpage))
                if (m.size() > 1) found.push_back(m[1]);
            hit = !found.empty();
        }
        if (!hit)
            hit = collect(
                R"RE(<meta (?:property|name)="twitter:player:stream" (?:content|value)="(.+?)")RE");
        if (!hit) {
            found.clear();
            for (auto& m : findall_regex(
                     R"RE(<meta.*?property="og:(?:video|audio)".*?content="(.*?)")RE",
                     webpage))
                if (m.size() > 1 && check_video(m[1])) found.push_back(m[1]);
            hit = !found.empty();
        }
        if (!hit) {
            // Meta refresh redirect.
            for (auto& m : findall_regex(
                     R"RE((?i)<meta\s+[^>]*http-equiv="refresh"[^>]*content="[0-9]{0,2};\s*(?:URL|url)='?([^'"]+))RE",
                     webpage)) {
                if (m.size() < 2) continue;
                std::string joined =
                    urljoin(url, unescape_html(m[1])).value_or(m[1]);
                if (joined != url) return {url_result(joined)};
            }
            // twitter:player iframe, checked last upstream.
            SearchOpts nonfatal;
            nonfatal.fatal = false;
            if (auto embed_url = html_search_meta({"twitter:player"}, webpage,
                                                  std::nullopt, nonfatal)) {
                if (*embed_url != url) return {url_result(*embed_url)};
            }
            return {};
        }
        std::string domain;
        {
            auto m = findall_regex(R"RE(^(?:https?://)?([^/]*)/.*)RE", url);
            if (!m.empty() && m[0].size() > 1) domain = m[0][1];
        }
        EmbedSink sink;
        for (const std::string& raw : found) {
            std::string video_url = unescape_html(raw);
            // Upstream also unicode-escape decodes and unescapes \/.
            std::string unescaped;
            for (size_t i = 0; i < video_url.size(); ++i) {
                if (video_url[i] == '\\' && i + 1 < video_url.size() &&
                    video_url[i + 1] == '/') {
                    unescaped += '/';
                    ++i;
                } else {
                    unescaped += video_url[i];
                }
            }
            video_url = urljoin(url, unescaped).value_or(unescaped);
            if (is_youtube_url(video_url)) {
                sink.add(url_result(video_url, std::string("Youtube")));
                continue;
            }
            std::string base = video_url.substr(video_url.find_last_of('/') + 1);
            base = url_unquote(base.substr(0, base.find_first_of("?#")));
            std::string entry_id = base;
            if (size_t dot = entry_id.rfind('.'); dot != std::string::npos)
                entry_id = entry_id.substr(0, dot);
            Value entry = Value::object({});
            entry.set("id", Value(entry_id));
            entry.set("uploader", domain.empty() ? Value() : Value(domain));
            entry.set("title", info.contains("title") ? *info.find("title")
                                                      : Value());
            entry.set("age_limit", info.contains("age_limit")
                                       ? *info.find("age_limit")
                                       : Value());
            entry.set("http_headers",
                      Value::object({{"referer", Value(url)}}));
            std::string ext_low =
                lower_of(determine_ext(video_url, std::nullopt).value_or(""));
            bool ism_manifest =
                (video_url.find(".ism/manifest") != std::string::npos ||
                 video_url.find(".smil/manifest") != std::string::npos) &&
                video_url != url;
            if (starts_with(lower_of(video_url), "rtmp")) {
                entry.set("_type", Value("url_transparent"));
                entry.set("ie_key", Value("Rtmp"));
                entry.set("url", Value(video_url));
            } else if (ext_low == "smil") {
                Value smil = ctx.smil_info(video_url, entry_id);
                for (const auto& [k, v] : entry.as_object()) smil.set(k, v);
                entry = smil;
            } else if (ext_low == "xspf") {
                return {url_result(
                    smuggle_url(video_url,
                                Value::object({{"to_generic", Value(true)}})),
                    std::string("Generic"))};
            } else if (ext_low == "m3u8") {
                auto [formats, subtitles] =
                    ctx.m3u8_formats_and_subtitles(video_url, entry_id, m3u8_opts());
                entry.set("formats",
                          Value(Value::Array(formats.begin(), formats.end())));
                entry.set("subtitles", subtitles);
            } else if (ext_low == "mpd") {
                auto [formats, subtitles] =
                    ctx.mpd_formats_and_subtitles(video_url, entry_id);
                entry.set("formats",
                          Value(Value::Array(formats.begin(), formats.end())));
                entry.set("subtitles", subtitles);
            } else if (ext_low == "f4m") {
                auto formats = ctx.f4m_formats(video_url, entry_id);
                entry.set("formats",
                          Value(Value::Array(formats.begin(), formats.end())));
            } else if (ism_manifest) {
                entry = url_result(
                    smuggle_url(video_url,
                                Value::object({{"to_generic", Value(true)}})),
                    std::string("Generic"));
            } else {
                entry.set("url", Value(video_url));
            }
            sink.add(entry);
            (void)video_id;
        }
        auto out = sink.embeds;
        if (out.size() > 1) {
            int num = 0;
            for (auto& e : out) {
                ++num;
                if (auto t = jstr(e, "title"))
                    e.set("title",
                          Value(*t + " (" + std::to_string(num) + ")"));
            }
        }
        return out;
    }

    // Tiered like Python _extract_embeds: site embeds, quoted HTML,
    // JWPlayer data, JSON-LD, fallback regex chain; the legacy
    // og/iframe/html5 approximation only runs when no tier matched
    // (it stands in for the unported _EMBED_REGEX registry, e.g.
    // YouTube iframes). Tiers are exclusive, as upstream.
    std::vector<Value> extract_embeds(const std::string& url,
                                      const std::string& webpage,
                                      const std::string& video_id,
                                      const Value& info, ExtractContext& ctx,
                                      int depth) {
        EmbedSink sink;
        site_embeds(url, webpage, sink);
        if (!sink.empty()) return sink.embeds;

        // QuotedHTML: only values that actually unquote/unescape, and
        // recursion is depth-capped (upstream recurses via the
        // registry; a quoted page quoting itself must terminate).
        if (depth < kMaxQuotedDepth) {
            std::string combined;
            for (const std::string& value : data_html_values(webpage)) {
                std::string unquoted = unescape_html(url_unquote(value));
                if (unquoted != value) combined += unquoted;
                if (combined.size() > webpage.size()) break;
            }
            if (!combined.empty()) {
                auto quoted = extract_embeds(url, combined, video_id, info,
                                             ctx, depth + 1);
                if (!quoted.empty()) return quoted;
            }
        }

        // JWPlayer data (helper existed but generic never called it).
        try {
            Value data = find_jwplayer_data(webpage, video_id, ctx.warn);
            if (data.is_object()) {
                if (auto playlist = jstr(data, "playlist"))
                    return {url_result(*playlist, std::string("JWPlatform"))};
                try {
                    Value parsed = parse_jwplayer_data(
                        data, video_id, false, std::nullopt, std::nullopt, url,
                        ctx.manifests, ctx.warn);
                    bool has_formats = false;
                    if (parsed.is_object()) {
                        if (const Value* f = parsed.find("formats");
                            f && f->is_array() && !f->as_array().empty())
                            has_formats = true;
                        if (const Value* entries = parsed.find("entries");
                            entries && entries->is_array())
                            for (const auto& e : entries->as_array())
                                if (const Value* f = e.find("formats");
                                    f && f->is_array() && !f->as_array().empty())
                                    has_formats = true;
                    }
                    if (has_formats) return {parsed};
                } catch (const ExtractorError&) {
                    // Upstream suppresses and falls through.
                }
            }
        } catch (const ExtractorError&) {
            // find_jwplayer_data failure also falls through upstream.
        }

        // KVS (kt_player) sits between JWPlayer data and JSON-LD
        // upstream; video.js between them is not ported.
        if (webpage.find("kt_player") != std::string::npos) {
            if (auto kvs = extract_kvs(url, webpage)) return {*kvs};
        }

        if (auto ld = json_ld_embed(url, webpage, video_id)) return {*ld};

        auto fallback = fallback_embeds(url, webpage, video_id, info, ctx);
        if (!fallback.empty()) return fallback;

        // Legacy approximation tier.
        SearchOpts nonfatal;
        nonfatal.fatal = false;
        if (auto og_video = og_search_video_url(webpage, "video url", true, nonfatal)) {
            std::string joined =
                urljoin(url, unescape_html(*og_video)).value_or(*og_video);
            if (check_video(joined)) sink.add(url_result(joined));
        }
        for (const std::string& src : iframe_src_values(webpage)) {
            std::string joined =
                urljoin(url, unescape_html(src)).value_or(src);
            std::string low = lower_of(joined);
            if (joined.empty() || joined == url ||
                starts_with(low, "about:") || starts_with(low, "javascript:") ||
                starts_with(low, "data:") || starts_with(low, "#"))
                continue;
            sink.add(url_result(joined));
            if (sink.embeds.size() >= kMaxEmbeds) break;
        }
        ManifestOpts o;
        o.m3u8_id = "hls";
        auto html5 = ctx.html5_entries(url, webpage, video_id, o);
        std::string title = jstr(info, "title").value_or(video_id);
        int num = 0;
        for (auto& entry : html5) {
            ++num;
            std::string entry_id = video_id + "-" + std::to_string(num);
            entry.set("id", Value(entry_id));
            entry.set("title",
                      Value(title + " (" + std::to_string(num) + ")"));
            entry.set("_old_archive_ids",
                      Value::array({Value(
                          "generic " +
                          (html5.size() > 1 ? entry_id : video_id))}));
            sink.add(entry);
        }
        return sink.embeds;
    }
};

}  // namespace

void register_generic_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<GenericIE>());
}

}  // namespace ytdlp
