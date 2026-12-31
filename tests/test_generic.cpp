// Tests for GenericIE. No real site is contacted.
#include "extractor_base.hpp"
#include "generic.hpp"
#include <cstdio>
#include <string>
#include <vector>
#include "test_common.hpp"
using namespace ytdlp;
static bool sw(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }
static bool has(const std::string& s, const std::string& p) { return s.find(p) != std::string::npos; }
static std::string strf(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_string() ? f->as_string() : std::string("<null>");
}
static int arr_size(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_array() ? static_cast<int>(f->as_array().size()) : -1;
}
static ExtractContext ctx_for() {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        auto R = [&](const char* body) { return FetchResult{body, url}; };
        if (has(url, ".m3u8")) return R("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\nlow.m3u8\n");
        if (sw(url, "https://example.com/trailer.mp4")) return R("binary");
        if (sw(url, "https://example.com/redirect"))
            return FetchResult{"", "https://example.com/final"};
        if (sw(url, "https://example.com/page"))
            return R(R"(<html><head><title>Page Title</title><meta property="og:description" content="Page desc"><meta property="og:image" content="https://cdn.example.com/og.jpg"></head><body><iframe src="https://www.youtube.com/embed/abc123XYZ_-"></iframe></body></html>)");
        if (sw(url, "https://example.com/multi"))
            return R(R"(<html><head><title>Multi</title></head><body><iframe src="https://player.example.com/a"></iframe><iframe src="https://player.example.com/b"></iframe></body></html>)");
        if (sw(url, "https://example.com/feed"))
            return R(R"(<?xml version="1.0"?><rss><channel><title>Feed Title</title><item><title>Item A</title><link>https://example.com/a.mp4</link><description>Desc A</description></item><item><title>Item B</title><link>https://example.com/b.mp4</link></item></channel></rss>)");
        if (sw(url, "https://example.com/podcast"))
            return R(R"(<?xml version="1.0"?><rss xmlns:itunes="http://www.itunes.com/dtds/podcast-1.0.dtd"><channel><title>Feed</title><description>ChanDesc</description><item><title>Ep1</title><link>https://example.com/page1</link><enclosure url="https://cdn.example.com/ep1.mp3"/><guid>guid-1</guid><description>D1</description><pubDate>Wed, 01 Jan 2025 00:00:00 GMT</pubDate><itunes:duration>1:02:03</itunes:duration><itunes:image href="https://cdn.example.com/i.jpg"/><itunes:title>EpTitle</itunes:title><itunes:episode>7</itunes:episode><itunes:season>2</itunes:season><itunes:explicit>yes</itunes:explicit></item></channel></rss>)");
        if (sw(url, "https://example.com/list.xspf"))
            return R(R"(<?xml version="1.0"?><playlist xmlns="http://xspf.org/ns/0/" xmlns:s1="http://static.streamone.nl/player/ns/0" version="1"><trackList><track><title>Track A</title><annotation>Ann</annotation><image>https://cdn.example.com/a.jpg</image><duration>3723000</duration><location s1:label="720p" s1:width="1280" s1:height="720">media/a.mp4</location></track></trackList></playlist>)");
        if (sw(url, "https://example.com/jsonld"))
            return R(R"(<html><head><title>LD</title><script type="application/ld+json">{"@context":"https://schema.org","@type":"VideoObject","name":"LD Video","contentUrl":"https://cdn.example.com/ld.mp4","duration":"PT1M30S"}</script></head><body></body></html>)");
        if (sw(url, "https://example.com/kvs"))
            return R(R"(<html><head><title>Video: KVS Title</title><link rel="canonical" href="https://example.com/videos/12345/"/><script src="https://example.com/kt_player.js?v=5.1.0"></script></head><body><script>var flashvars = {"video_id":"12345","license_code":"$1234567890123456","preview_url":"//cdn.example.com/p.jpg","video_url":"function/0/https://cdn.example.com/get_file/1/0123456789abcdef0123456789abcdef/video.mp4","video_url_text":"720p"};</script></body></html>)");
        if (sw(url, "https://example.com/refresh"))
            return R(R"(<html><head><title>R</title><meta http-equiv="refresh" content="0; URL=https://example.com/target"></head><body></body></html>)");
        if (sw(url, "https://example.com/twitter"))
            return R(R"(<html><head><title>T</title><meta name="twitter:player:stream" content="https://cdn.example.com/t.mp4"></head><body></body></html>)");
        if (sw(url, "https://example.com/filepat"))
            return R(R"(<html><head><title>F</title></head><body><script>var x = "file=https://cdn.example.com/movie.mp4"; var y = "file=https://cdn.example.com/pic.png";</script></body></html>)");
        if (sw(url, "https://example.com/empty"))
            return R(R"(<html><head><title>Empty</title></head><body>nothing</body></html>)");
        if (sw(url, "https://example.com/html5two"))
            return R(R"(<html><head><title>Two</title></head><body><video src="https://cdn.example.com/a.mp4"></video><video src="https://cdn.example.com/b.mp4"></video></body></html>)");
        if (sw(url, "https://example.com/html5"))
            return R(R"(<html><head><title>HTML5 Page</title></head><body><video src="https://cdn.example.com/v.mp4"></video></body></html>)");
        if (sw(url, "https://example.com/jwscript"))
            return R(R"(<html><head><title>JW</title></head><body><script src="https://cdn.jwplayer.com/players/AbCd1234-EfGh5678.js"></script><iframe src="https://ads.example.com/banner"></iframe></body></html>)");
        if (sw(url, "https://example.com/bctag"))
            return R(R"(<html><head><title>BC</title></head><body><video data-video-id="123456" data-account="987654" data-player="player1" data-embed="default"></video></body></html>)");
        if (sw(url, "https://example.com/kwidget"))
            return R(R"(<html><head><title>K</title></head><body><script>kWidget.embed({"wid":"_1234567","entry_id":"1_abcd1234"});</script></body></html>)");
        if (sw(url, "https://example.com/jwsetup"))
            return R(R"(<html><head><title>Setup</title></head><body><script>jwplayer('p').setup({file:"https://cdn.example.com/movie.mp4",title:"JW Movie"});</script></body></html>)");
        if (sw(url, "https://example.com/ldmovie"))
            return R(R"(<html><head><title>LD</title><script type="application/ld+json">{"@context":"https://schema.org","@type":"VideoObject","name":"LD Movie","contentUrl":"https://cdn.example.com/ld.mp4","duration":"PT1M30S"}</script></head><body></body></html>)");
        if (sw(url, "https://example.com/fallbackfile"))
            return R(R"(<html><head><title>FB</title></head><body><script>var cfg={file:"https://cdn.example.com/clip.webm"};</script></body></html>)");
        if (sw(url, "https://example.com/twstream"))
            return R(R"(<html><head><title>TW</title><meta name="twitter:player:stream" content="https://cdn.example.com/tw.mp4"></head><body></body></html>)");
        if (sw(url, "https://example.com/redir"))
            return R(R"(<html><head><title>R</title><meta http-equiv="refresh" content="0; url=https://example.com/target"></head><body></body></html>)");
        if (sw(url, "https://example.com/episodes"))
            return R(R"(<?xml version="1.0"?><rss xmlns:itunes="http://www.itunes.com/dtds/podcast-1.0.dtd"><channel><title>Pod</title><description>Pod Desc</description><item><title>Ep1</title><link>https://example.com/ep1-page</link><enclosure url="https://cdn.example.com/ep1.mp3" type="audio/mpeg"/><guid>guid-1</guid><pubDate>Wed, 01 Jan 2025 00:00:00 GMT</pubDate><itunes:duration>1:02:03</itunes:duration><itunes:episode>7</itunes:episode><itunes:explicit>yes</itunes:explicit></item></channel></rss>)");
        if (sw(url, "https://example.com/tracks.xspf"))
            return R(R"(<?xml version="1.0"?><playlist xmlns="http://xspf.org/ns/0/" version="1"><title>XList</title><trackList><track><location>https://cdn.example.com/song.mp3</location><title>Song</title><creator>Artist</creator><duration>123000</duration></track></trackList></playlist>)");
        if (sw(url, "https://example.com/movie.mpg")) return R("binary");
        if (sw(url, "https://example.com/sound.aiff")) return R("binary");
        if (sw(url, "https://example.com/setup.exe")) return R("MZbinary");
        if (sw(url, "https://example.com/ogswf"))
            return R(R"(<html><head><title>OG</title><meta property="og:video" content="https://cdn.example.com/player.swf"></head><body><iframe src="https://www.youtube.com/embed/xyz123ABC_-"></iframe></body></html>)");
        if (sw(url, "https://example.com/quoted"))
            return R(R"(<html><head><title>Q</title></head><body><div data-html="%3Ciframe%20src%3D%22https%3A%2F%2Fwww.youtube.com%2Fembed%2Fquoted123%22%3E%3C%2Fiframe%3E"></div></body></html>)");
        if (sw(url, "https://example.com/dupiframe"))
            return R(R"(<html><head><title>Dup</title></head><body><iframe src="https://player.example.com/a"></iframe><iframe src="https://player.example.com/a"></iframe><iframe src="about:blank"></iframe></body></html>)");
        return std::nullopt;
    };
    return make_context(fetch);
}
int main() {
    auto ctx = ctx_for();
    {
        auto info = extract_url("//example.com/video", ctx);
        CHECK_EQ(strf(info, "url"), "https://example.com/video");
    }
    {
        auto info = extract_url("example.com/watch", ctx);
        CHECK_EQ(strf(info, "url"), "https://example.com/watch");
    }
    CHECK_THROWS(extract_url("not a url", ctx));
    {
        auto info = extract_url("https://example.com/trailer.mp4", ctx);
        CHECK_EQ(strf(info, "id"), "trailer");
        CHECK(info.find("direct")->as_bool());
        CHECK_EQ(arr_size(info, "formats"), 1);
    }
    {
        auto info = extract_url("https://example.com/stream/master.m3u8", ctx);
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://example.com/redirect", ctx);
        CHECK_EQ(strf(info, "url"), "https://example.com/final");
    }
    {
        auto info = extract_url("https://example.com/page", ctx);
        CHECK(has(strf(info, "url"), "youtube.com/embed/abc123XYZ_-"));
        CHECK_EQ(strf(info, "description"), "Page desc");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/og.jpg");
    }
    {
        auto info = extract_url("https://example.com/multi", ctx);
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url("https://example.com/feed", ctx);
        CHECK_EQ(strf(info, "title"), "Feed Title");
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url("https://example.com/html5", ctx);
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://example.com/podcast", ctx);
        CHECK_EQ(strf(info, "id"), "https://example.com/podcast");
        CHECK_EQ(strf(info, "description"), "ChanDesc");
        const Value& e = info.find("entries")->as_array()[0];
        CHECK(has(strf(e, "url"), "cdn.example.com/ep1.mp3"));
        CHECK(has(strf(e, "url"), "force_videoid"));
        CHECK_EQ(strf(e, "_type"), "url_transparent");
        CHECK_NEAR(e.find("timestamp")->as_number(), 1735689600, 0.5);
        CHECK_NEAR(e.find("duration")->as_number(), 3723, 0.5);
        CHECK_EQ(strf(e, "thumbnail"), "https://cdn.example.com/i.jpg");
        CHECK_EQ(strf(e, "episode"), "EpTitle");
        CHECK_NEAR(e.find("episode_number")->as_number(), 7, 0.5);
        CHECK_NEAR(e.find("season_number")->as_number(), 2, 0.5);
        CHECK_NEAR(e.find("age_limit")->as_number(), 18, 0.5);
    }
    {
        auto info = extract_url("https://example.com/list.xspf", ctx);
        CHECK_EQ(arr_size(info, "entries"), 1);
        const Value& e = info.find("entries")->as_array()[0];
        CHECK_EQ(strf(e, "title"), "Track A");
        CHECK_NEAR(e.find("duration")->as_number(), 3723, 0.5);
        const Value& f = e.find("formats")->as_array()[0];
        CHECK_EQ(strf(f, "url"), "https://example.com/media/a.mp4");
        CHECK_EQ(strf(f, "format_id"), "720p");
        CHECK_NEAR(f.find("height")->as_number(), 720, 0.5);
    }
    {
        auto info = extract_url("https://example.com/jsonld", ctx);
        CHECK(has(strf(info, "url"), "cdn.example.com/ld.mp4"));
        CHECK(has(strf(info, "url"), "force_videoid"));
        CHECK_EQ(strf(info, "title"), "LD Video");
        CHECK_NEAR(info.find("duration")->as_number(), 90, 0.5);
    }
    {
        auto info = extract_url("https://example.com/kvs", ctx);
        CHECK_EQ(strf(info, "id"), "12345");
        CHECK_EQ(strf(info, "display_id"), "12345");
        CHECK_EQ(strf(info, "title"), "KVS Title");
        const Value& f = info.find("formats")->as_array()[0];
        // Oracle: _kvs_get_real_url with license $1234567890123456.
        CHECK_EQ(strf(f, "url"),
                 "https://cdn.example.com/get_file/1/b18de72cd8aefc4659f407b10a965233/video.mp4");
        CHECK_EQ(strf(f, "format_id"), "720p");
        CHECK_NEAR(f.find("height")->as_number(), 720, 0.5);
    }
    {
        auto info = extract_url("https://example.com/refresh", ctx);
        CHECK_EQ(strf(info, "url"), "https://example.com/target");
    }
    {
        auto info = extract_url("https://example.com/twitter", ctx);
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/t.mp4");
    }
    {
        auto info = extract_url("https://example.com/filepat", ctx);
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/movie.mp4");
    }
    CHECK_THROWS(extract_url("https://example.com/empty", ctx));
    // ---- default_search (oracle: 408 generic cases) ----
    {
        auto ctx_ds = [](const char* ds, std::vector<std::string>* warns) {
            WebpageFetcher fetch =
                [](const FetchRequest&) -> std::optional<FetchResult> {
                return std::nullopt;
            };
            Value params = Value::object({});
            if (ds) params.set("default_search", Value(ds));
            return make_context(
                fetch, params,
                [warns](const std::string& m) {
                    if (warns) warns->push_back(m);
                });
        };
        std::vector<std::string> warns;
        // Absent -> fixup_error: bare host without slash errors,
        // host/path is repaired to https with a warning.
        auto c0 = ctx_ds(nullptr, &warns);
        CHECK_THROWS(extract_url("example.com", c0));
        CHECK_THROWS(extract_url("hello world", c0));
        CHECK_EQ(strf(extract_url("example.com/path", c0), "url"),
                 "https://example.com/path");
        CHECK_EQ(warns.size(), size_t(1));
        // auto: search fallback, spaces kept; host/path still https.
        auto c1 = ctx_ds("auto", nullptr);
        CHECK_EQ(strf(extract_url("hello world", c1), "url"),
                 "ytsearch:hello world");
        CHECK_EQ(strf(extract_url("example.com", c1), "url"),
                 "ytsearch:example.com");
        CHECK_EQ(strf(extract_url("example.com/path", c1), "url"),
                 "https://example.com/path");
        // auto_warning: warning text + url/URL special case.
        warns.clear();
        auto c2 = ctx_ds("auto_warning", &warns);
        CHECK_EQ(strf(extract_url("python", c2), "url"), "ytsearch:python");
        CHECK_EQ(warns.size(), size_t(1));
        CHECK(has(warns[0], "Falling back to youtube search for  python"));
        CHECK_THROWS(extract_url("url", c2));
        CHECK_THROWS(extract_url("URL", c2));
        CHECK_EQ(strf(extract_url("Url", c2), "url"), "ytsearch:Url");
        // error: even host/path errors. Custom prefix: verbatim,
        // ':' appended only when missing. Explicit "" -> ":input".
        auto c3 = ctx_ds("error", nullptr);
        CHECK_THROWS(extract_url("example.com/path", c3));
        auto c4 = ctx_ds("ytsearch5", nullptr);
        CHECK_EQ(strf(extract_url("example.com/path", c4), "url"),
                 "ytsearch5:example.com/path");
        auto c5 = ctx_ds("gvsearch2:", nullptr);
        CHECK_EQ(strf(extract_url("python", c5), "url"), "gvsearch2:python");
        auto c6 = ctx_ds("", nullptr);
        CHECK_EQ(strf(extract_url("python", c6), "url"), ":python");
        auto c7 = ctx_ds("AUTO", nullptr);
        CHECK_EQ(strf(extract_url("python", c7), "url"), "AUTO:python");
    }
    {
        auto info = extract_url("https://example.com/jwscript", ctx);
        CHECK_EQ(strf(info, "ie_key"), "JWPlatform");
        CHECK(has(strf(info, "url"), "cdn.jwplayer.com/players/AbCd1234"));
    }
    {
        auto info = extract_url("https://example.com/bctag", ctx);
        CHECK_EQ(strf(info, "ie_key"), "BrightcoveNew");
        CHECK(has(strf(info, "url"), "players.brightcove.net/987654/player1_default/index.html?videoId=123456"));
    }
    {
        auto info = extract_url("https://example.com/kwidget", ctx);
        CHECK_EQ(strf(info, "ie_key"), "Kaltura");
        CHECK(has(strf(info, "url"), "kaltura:1234567:1_abcd1234"));
    }
    {
        auto info = extract_url("https://example.com/jwsetup", ctx);
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://example.com/ldmovie", ctx);
        CHECK(has(strf(info, "url"), "cdn.example.com/ld.mp4"));
        CHECK(has(strf(info, "url"), "force_videoid"));
        CHECK_EQ(strf(info, "title"), "LD Movie");
    }
    {
        auto info = extract_url("https://example.com/fallbackfile", ctx);
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/clip.webm");
        CHECK_EQ(strf(info, "id"), "clip");
        CHECK_EQ(strf(info, "uploader"), "example.com");
    }
    {
        auto info = extract_url("https://example.com/twstream", ctx);
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/tw.mp4");
    }
    {
        auto info = extract_url("https://example.com/redir", ctx);
        CHECK_EQ(strf(info, "url"), "https://example.com/target");
    }
    {
        auto info = extract_url("https://example.com/episodes", ctx);
        CHECK_EQ(strf(info, "id"), "https://example.com/episodes");
        CHECK_EQ(strf(info, "description"), "Pod Desc");
        CHECK_EQ(arr_size(info, "entries"), 1);
        const Value& e = info.find("entries")->as_array()[0];
        CHECK(has(strf(e, "url"), "cdn.example.com/ep1.mp3"));
        CHECK(has(strf(e, "url"), "guid-1"));
        CHECK_EQ(strf(e, "_type"), "url_transparent");
        CHECK(e.find("duration")->as_number() == 3723);
        CHECK(e.find("episode_number")->as_number() == 7);
        CHECK(e.find("age_limit")->as_number() == 18);
        CHECK(e.find("timestamp")->as_number() == 1735689600);
    }
    {
        auto info = extract_url("https://example.com/tracks.xspf", ctx);
        CHECK_EQ(strf(info, "title"), "XList");
        CHECK_EQ(arr_size(info, "entries"), 1);
        const Value& e = info.find("entries")->as_array()[0];
        CHECK_EQ(strf(e, "url"), "https://cdn.example.com/song.mp3");
        CHECK(e.find("duration")->as_number() == 123);
    }
    {
        auto info = extract_url("https://example.com/movie.mpg", ctx);
        CHECK(info.find("direct")->as_bool());
        CHECK_EQ(arr_size(info, "formats"), 1);
    }
    {
        auto info = extract_url("https://example.com/sound.aiff", ctx);
        const Value& f = info.find("formats")->as_array()[0];
        CHECK_EQ(strf(f, "vcodec"), "none");
    }
    {
        auto info = extract_url("https://example.com/setup.exe", ctx);
        CHECK_EQ(strf(info, "ext"), "unknown_video");
    }
    {
        auto info = extract_url("https://example.com/ogswf", ctx);
        CHECK(has(strf(info, "url"), "youtube.com/embed/xyz123ABC_-"));
    }
    {
        auto info = extract_url("https://example.com/quoted", ctx);
        CHECK(has(strf(info, "url"), "youtube.com/embed/quoted123"));
    }
    {
        auto info = extract_url("https://example.com/dupiframe", ctx);
        CHECK(has(strf(info, "url"), "player.example.com/a"));
        CHECK_EQ(arr_size(info, "entries"), -1);
    }
    {
        auto info = extract_url("https://example.com/html5two", ctx);
        CHECK_EQ(arr_size(info, "entries"), 2);
        const Value& e = info.find("entries")->as_array()[1];
        CHECK_EQ(strf(e, "id"), "html5two-2");
        CHECK_EQ(strf(e, "title"), "Two (2)");
    }
    return test_finish("generic");
}
