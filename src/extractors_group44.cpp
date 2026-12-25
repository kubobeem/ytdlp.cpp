// Generic extractor. See extractors_group44.hpp for deviations.
#include "extractors_group44.hpp"

#include <algorithm>
#include <cctype>
#include <regex>
#include <set>
#include <string>
#include <vector>

#include "extractor_common.hpp"
#include "utils_errors.hpp"
#include "utils_html.hpp"
#include "utils_misc.hpp"
#include "utils_parse.hpp"
#include "utils_url.hpp"

namespace ytdlp {
namespace {

bool starts_with(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }
std::string trim(const std::string& s) {
    size_t a = s.find_first_not_of(" \t\r\n");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r\n");
    return s.substr(a, b - a + 1);
}
std::optional<std::string> tag_text(const std::string& xml, const std::string& tag) {
    std::regex re("<" + tag + "(?:\\s[^>]*)?>([\\s\\S]*?)</" + tag + ">");
    std::smatch m;
    if (!std::regex_search(xml, m, re)) return std::nullopt;
    std::string text = trim(m[1].str());
    if (starts_with(text, "<![CDATA[") && text.size() >= 12)
        text = text.substr(9, text.size() - 12);
    return trim(unescape_html(text));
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
            std::string default_search = ctx.params.get_string("default_search", "");
            if (default_search.empty()) default_search = "fixup_error";
            if (default_search == "auto" || default_search == "auto_warning" ||
                default_search == "fixup_error") {
                static const std::regex host_re(R"RE(^[^\s/]+\.[^\s/]+/)RE");
                if (std::regex_search(url, host_re)) {
                    if (ctx.warn)
                        ctx.warn("The url doesn't specify the protocol, trying with https");
                    return url_result("https://" + url);
                }
                if (default_search != "fixup_error") {
                    if (default_search == "auto_warning" &&
                        (url == "url" || url == "URL"))
                        throw ExtractorError("Invalid URL: " + url);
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
        static const std::set<std::string> kDirectExts = {
            "mp4", "webm", "mkv", "mov", "avi", "flv", "mp3", "m4a", "opus",
            "ogg", "wav", "flac", "aac", "ts", "m4v", "3gp", "wmv"};
        if (ext && (*ext == "m3u8" || *ext == "f4m" || kDirectExts.count(*ext))) {
            if (*ext == "m3u8") {
                auto [formats, subtitles] =
                    ctx.m3u8_formats_and_subtitles(clean_url, video_id, m3u8_opts());
                info.set("formats", Value(Value::Array(formats.begin(), formats.end())));
                info.set("subtitles", subtitles);
            } else if (*ext == "f4m") {
                auto formats = ctx.f4m_formats(clean_url, video_id);
                info.set("formats", Value(Value::Array(formats.begin(), formats.end())));
                info.set("subtitles", Value::object({}));
            } else {
                static const std::set<std::string> kAudio = {
                    "mp3", "m4a", "opus", "ogg", "wav", "flac", "aac"};
                Value f = Value::object({});
                f.set("format_id", Value(*ext));
                f.set("url", Value(clean_url));
                f.set("ext", Value(*ext));
                if (kAudio.count(*ext)) f.set("vcodec", Value("none"));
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
            std::string direct_ext = ext ? *ext : "unknown_video";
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

        auto embeds = extract_embeds(clean_url, webpage, video_id, ctx);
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
    Value extract_rss(const std::string& url, const std::string& video_id,
                      const std::string& doc) {
        Value::Array entries;
        static const std::regex item_re(R"RE(<item(?:\s[^>]*)?>([\s\S]*?)</item>)RE");
        auto begin = std::sregex_iterator(doc.begin(), doc.end(), item_re);
        for (auto it = begin; it != std::sregex_iterator(); ++it) {
            std::string item = (*it)[1].str();
            auto link = tag_text(item, "link");
            if (!link) {
                static const std::regex enc_re(
                    R"RE(<enclosure[^>]+url=["']([^"']+)["'])RE");
                std::smatch m;
                if (std::regex_search(item, m, enc_re)) link = m[1].str();
            }
            if (!link) continue;
            Value extra = Value::object({});
            extra.set("description", tag_text(item, "description")
                                         ? Value(*tag_text(item, "description"))
                                         : Value());
            entries.push_back(url_result(*link, std::nullopt, std::nullopt,
                                         tag_text(item, "title"), false, extra));
        }
        (void)url;
        return playlist_result(Value(entries), video_id, tag_text(doc, "title"));
    }
    std::vector<Value> extract_embeds(const std::string& url, const std::string& webpage,
                                      const std::string& video_id, ExtractContext& ctx) {
        std::vector<Value> embeds;
        std::set<std::string> seen;
        auto add_url = [&](const std::string& embed_url) {
            auto joined = urljoin(url, unescape_html(embed_url));
            std::string final_url = joined ? *joined : embed_url;
            if (final_url.empty() || seen.count(final_url)) return;
            seen.insert(final_url);
            embeds.push_back(url_result(final_url));
        };
        SearchOpts nonfatal;
        nonfatal.fatal = false;
        if (auto og_video = og_search_video_url(webpage, "video url", true, nonfatal))
            add_url(*og_video);
        static const std::regex iframe_re(R"RE(<iframe[^>]+\bsrc=["']([^"']+)["'])RE");
        auto begin = std::sregex_iterator(webpage.begin(), webpage.end(), iframe_re);
        for (auto it = begin; it != std::sregex_iterator(); ++it) add_url((*it)[1].str());
        // Quoted data-html embeds.
        static const std::regex data_html_re(R"RE(\bdata-html=(["'])((?:(?!\1).)+)\1)RE");
        auto dbegin = std::sregex_iterator(webpage.begin(), webpage.end(), data_html_re);
        for (auto it = dbegin; it != std::sregex_iterator(); ++it) {
            std::string unquoted = unescape_html(url_unquote((*it)[2].str()));
            auto ibegin = std::sregex_iterator(unquoted.begin(), unquoted.end(), iframe_re);
            for (auto iit = ibegin; iit != std::sregex_iterator(); ++iit)
                add_url((*iit)[1].str());
        }
        ManifestOpts o;
        o.m3u8_id = "hls";
        for (auto& entry : ctx.html5_entries(url, webpage, video_id, o))
            embeds.push_back(entry);
        return embeds;
    }
};

}  // namespace

void register_group44_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out) {
    out.push_back(std::make_shared<GenericIE>());
}

}  // namespace ytdlp
