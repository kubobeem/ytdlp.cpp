// Tests for src/extractors_group66.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group66.hpp"

#include <string>

#include "test_common.hpp"

using namespace ytdlp;

static bool has(const std::string& s, const std::string& p) {
    return s.find(p) != std::string::npos;
}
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
        auto R = [&](const std::string& body) { return FetchResult{body, url}; };
        if (has(url, "tarangplus.in/movies/all"))
            return R(R"(<html><body><h1 id="al_title">All Movies</h1><div class="item"><a href="/movies/m1">m1</a></div><div class="item"><a href="/movies/m2">m2</a></div></body></html>)");
        if (has(url, "tarangplus.in/movies/"))
            return R(R"(<html><head><script type="application/ld+json">{"name":"LD Title","description":"Desc"}</script></head><body><input type="hidden" name="content_id" value="c123"><input type="hidden" name="theme_type" value="movie"><input type="hidden" name="genre" value="Drama"><iframe src="https://player.example.com/?contenturl=Oxsx+qiG3KwlTe1VVQjp1LuQS0iuZSEXpfHl2pqlfbE=|key=MDEyMzQ1Njc4OWFiY2RlZg==|title=Tarang Title|image=https://example.com/t.jpg"></iframe></body></html>)");
        if (has(url, "tarangplus.in/shows/show1/episodes"))
            return R(R"({"items":["a$b$c$/shows/show1/ep1","a$b$c$/shows/show1/ep2"]})");
        if (has(url, "tarangplus.in/shows/show1"))
            return R(R"(<html><body><input type="hidden" name="title" value="Show Title"></body></html>)");
        if (has(url, "api.frontendmasters.com") && has(url, "/source"))
            return R(R"({"url":"https://example.com/v.mp4"})");
        if (has(url, "api.frontendmasters.com"))
            return R(R"({"title":"Course","description":"Desc","lessonElements":["https://example.com/ch1"],"lessonData":{"h1":{"slug":"intro","title":"Intro","description":"D","thumbnail":"https://example.com/t.jpg","index":0,"elementIndex":1,"timestamp":"00:00:00 - 00:10:00","hash":"h1"}}})");
        if (has(url, "GETTOKEN"))
            return R(R"({"resultObj":"tok1"})");
        if (has(url, "VIDEOURL/VOD/"))
            return R(R"({"resultObj":{"videoURL":"https://example.com/DASH/v.mpd","posterURL":"https://example.com/t.jpg","subtitle":[{"subtitleUrl":"https://example.com/en.vtt","subtitleLanguageName":"ENG"}]}})");
        if (has(url, "AGL/1.6/A/ENG/WEB/IN/DETAIL/"))
            return R(R"({"resultObj":{"containers":[{"metadata":{"episodeTitle":"Ep Title","longDescription":"Desc","creationDate":1700000000000,"duration":1800,"season":1,"title":"Show","episodeNumber":2,"year":2024}}]}})");
        if (has(url, "DL/DETAIL/"))
            return R(R"({"resultObj":{"containers":[{"containers":[{"id":111,"metadata":{"title":"S1"}}]}]}})");
        if (has(url, "DETAIL/BUNDLE/"))
            return R(R"({"resultObj":{"containers":[{"containers":[{"id":1001},{"id":1002}]}]}})");
        if (has(url, "ted.com/talks/"))
            return R(R"(<html><head><meta property="og:title" content="OG"></head><body><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"videoData":{"id":"t1","title":"Talk Title","presenterDisplayName":"Speaker","description":"Desc","duration":600,"viewedCount":"1,234","publishedAt":"2024-01-01","recordedOn":"2023-12-01","audioDownload":"https://example.com/a.mp3","videoPlayerData":{"thumb":"https://example.com/t.jpg?w=100","resources":{"hls":{"stream":"https://example.com/v.m3u8"},"h264":[{"file":"https://example.com/v-600k.mp4","bitrate":600}]},"targeting":{"tag":"tech,science"}}}}}}</script></body></html>))");
        if (has(url, "ted.com/series/"))
            return R(R"(<html><head><meta property="og:description" content="Desc"></head><body><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"series":{"id":"s1","name":"Series"},"seasons":[{"seasonNumber":1,"videos":{"nodes":[{"__typename":"Video","canonicalUrl":"https://www.ted.com/talks/ep1"}]}}]}}}</script></body></html>))");
        if (has(url, "ted.com/playlists/"))
            return R(R"(<html><head><meta property="og:description" content="Desc"></head><body><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"playlist":{"id":"p1","title":"Playlist","videos":{"nodes":[{"__typename":"Video","canonicalUrl":"https://www.ted.com/talks/ep1"}]}}}}}</script></body></html>))");
        if (has(url, ".mpd"))
            return R(R"(<?xml version="1.0"?><MPD xmlns="urn:mpeg:dash:schema:mpd:2011" type="static" mediaPresentationDuration="PT60S"><Period><AdaptationSet mimeType="video/mp4"><Representation id="v1" bandwidth="800000" width="640" height="360"><BaseURL>v.mp4</BaseURL></Representation></AdaptationSet></Period></MPD>)");
        if (has(url, ".m3u8"))
            return R("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\nlow.m3u8\n");
        return std::nullopt;
    };
    return make_context(fetch);
}

int main() {
    auto ctx = ctx_for();
    try {
    {
        auto info = extract_url("https://tarangplus.in/movies/movie1", ctx);
        CHECK_EQ(strf(info, "id"), "c123");
        CHECK_EQ(strf(info, "title"), "Tarang Title");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://tarangplus.in/shows/show1/episodes", ctx);
        CHECK_EQ(strf(info, "title"), "Show Title");
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url("https://tarangplus.in/movies/all", ctx);
        CHECK_EQ(strf(info, "title"), "All Movies");
        CHECK(arr_size(info, "entries") >= 2);
    }
    {
        auto info = extract_url("frontendmasters:h1", ctx);
        CHECK_EQ(strf(info, "id"), "h1");
        CHECK_EQ(arr_size(info, "formats"), 6);
    }
    {
        auto info = extract_url("https://frontendmasters.com/courses/course1/intro", ctx);
        CHECK_EQ(strf(info, "title"), "Intro");
        CHECK(has(strf(info, "url"), "frontendmasters:h1"));
    }
    {
        auto info = extract_url("https://frontendmasters.com/courses/course1", ctx);
        CHECK_EQ(strf(info, "title"), "Course");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://www.sonyliv.com/shows/show/ep-1234567890", ctx);
        CHECK_EQ(strf(info, "title"), "Ep Title");
        CHECK_EQ(strf(info, "series"), "Show");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://www.sonyliv.com/shows/show-1234567890", ctx);
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url("https://www.ted.com/talks/talk_slug", ctx);
        CHECK_EQ(strf(info, "title"), "Talk Title");
        CHECK_EQ(strf(info, "uploader"), "Speaker");
        CHECK(arr_size(info, "formats") >= 2);
        CHECK_EQ(arr_size(info, "tags"), 2);
    }
    {
        auto info = extract_url("https://www.ted.com/series/series_slug", ctx);
        CHECK_EQ(strf(info, "title"), "Series");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://www.ted.com/playlists/123/playlist_slug", ctx);
        CHECK_EQ(strf(info, "title"), "Playlist");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://embed.ted.com/talks/talk_slug", ctx);
        CHECK_EQ(strf(info, "url"), "https://www.ted.com/talks/talk_slug");
    }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group66");
}
