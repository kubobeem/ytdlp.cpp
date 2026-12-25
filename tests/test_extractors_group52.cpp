// Tests for src/extractors_group52.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group52.hpp"

#include <string>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8 = R"G52(#EXTM3U
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360
low.m3u8
)G52";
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
        auto R = [&](const char* body) { return FetchResult{body, url}; };
        if (has(url, "1tv.ru/news/"))
            return R(R"(<html><head><meta property="og:title" content="News"><meta property="og:image" content="https://example.com/t.jpg"></head><body><div data-playlist-url="/api/playlist?video_id=1"></div></body></html>)");
        if (has(url, "www.1tv.ru/api/playlist"))
            return R(R"([{"uid":1,"title":"Video","poster":"https://example.com/p.jpg","duration":60,"sources":[{"src":"https://example.com/v.m3u8","type":"application/vnd.apple.mpegurl"}]}])");
        if (has(url, "stream.1tv.ru"))
            return R(R"({"mpd":["https://example.com/live.mpd"]})");
        if (has(url, "1tv.ru/live"))
            return R(R"(<html><head><title>Live</title></head></html>)");
        if (has(url, "megatv.com/embed"))
            return R(R"(<html><head><link rel="canonical" href="https://www.megatv.com/embed/?p=123"></head><body><div id="player_div_id" data-share_url="https://www.megatv.com/news/123/slug"></div></body></html>)");
        if (has(url, "megatv.com/news/123/slug"))
            return R(R"(<html><head><meta property="og:title" content="Title"><meta property="article:published_time" content="2024-01-01T10:00:00Z"></head><body><div id="player_div_id" data-label="Title" data-image="https://example.com/t.jpg" data-source="https://example.com/v.m3u8"></div><div class="story_content">Desc</div></body></html>)");
        if (has(url, "pilot.wp.pl/tv/") && !has(url, "page-data"))
            return R(R"(<script src="https://wp-pilot-gatsby.wpcdn.pl/v1.0/desktop/app.js"></script>)");
        if (has(url, "page-data/tv/page-data.json"))
            return R(R"({"staticQueryHashes":["hash1"]})");
        if (has(url, "page-data/sq/d/hash1.json"))
            return R(R"({"data":{"allChannels":{"nodes":[{"id":1,"name":"Channel","slug":"channel","thumbnail":"https://example.com/t.jpg"}]}}})");
        if (has(url, "pilot.wp.pl/api/v1/guest/channel/"))
            return R(R"({"data":{"stream_channel":{"streams":[{"type":"hls@live:abr","url":["https://example.com/live.m3u8"]}]}}})");
        if (has(url, "fancode.com/graphql") && has(url, "query Video"))
            return R(R"({"data":{"media":{"title":"Video","totalUpvotes":10,"totalViews":100,"tags":["a"],"publishedTime":"2024-01-01T10:00:00Z","isPremium":false,"mediaSource":{"brightcove":"12345"}}}})");
        if (has(url, "fancode.com/graphql"))
            return R(R"({"data":{"match":{"name":"Match","streamingStatus":"STARTED","startTime":"2024-01-01T10:00:00Z","videoStreamUrl":{"url":"https://example.com/live.m3u8","deliveryType":"application/vnd.apple.mpegurl"}}}})");
        if (has(url, "kika.de/_next-api/proxy/v1/videos/"))
            return R(R"({"title":"Video","description":"Desc","date":"2024-01-01T10:00:00Z","durationInSeconds":600,"episodeNumber":1,"season":2,"hasSubtitle":true,"assets":{"url":"https://example.com/assets.json"}})");
        if (has(url, "example.com/assets.json"))
            return R(R"({"videoSubtitle":"https://example.com/de.ttml","webvttUrl":"https://example.com/de.vtt","assets":[{"url":"https://example.com/v.m3u8"},{"url":"https://example.com/v.mp4","frameWidth":1280,"frameHeight":720,"fileSize":1000,"bitrateAudio":128,"bitrateVideo":2000}]})");
        if (has(url, "kika.de/_next-api/proxy/v1/brands/"))
            return R(R"({"title":"Brand","description":"Desc","videoSubchannel":{"videosPageUrl":"https://example.com/videos-page.json"}})");
        if (has(url, "example.com/videos-page.json"))
            return R(R"({"content":[{"id":"video-1","title":"Video","duration":600,"api":{"url":"https://www.kika.de/show/videos/video-1"}}],"links":{}})");
        if (has(url, ".mpd"))
            return R(R"(<?xml version="1.0"?><MPD xmlns="urn:mpeg:dash:schema:mpd:2011" type="dynamic"><Period><AdaptationSet mimeType="video/mp4"><Representation id="v1" bandwidth="800000" width="640" height="360"><BaseURL>video.mp4</BaseURL></Representation></AdaptationSet></Period></MPD>)");
        if (has(url, ".m3u8")) return R(kM3u8);
        return std::nullopt;
    };
    return make_context(fetch);
}

int main() {
    auto ctx = ctx_for();
    try {
        {
            auto info = extract_url("https://www.1tv.ru/news/video1", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "News");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.1tv.ru/live", ctx);
            CHECK_EQ(strf(info, "id"), "live");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://www.megatv.com/news/123/slug", ctx);
            CHECK_EQ(strf(info, "title"), "Title");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://www.megatv.com/embed/?p=123", ctx);
            CHECK_EQ(strf(info, "ie_key"), "MegaTVCom");
        }
        {
            auto info = extract_url("wppilot:channel", ctx);
            CHECK_EQ(strf(info, "title"), "Channel");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://pilot.wp.pl/tv/", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.fancode.com/video/123", ctx);
            CHECK_EQ(strf(info, "title"), "Video");
            CHECK_EQ(strf(info, "ie_key"), "BrightcoveNew");
        }
        {
            auto info = extract_url("https://www.fancode.com/match/123/live", ctx);
            CHECK_EQ(strf(info, "title"), "Match");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://www.kika.de/show/videos/video-1", ctx);
            CHECK_EQ(strf(info, "title"), "Video");
            CHECK(arr_size(info, "formats") >= 2);
        }
        {
            auto info = extract_url("https://www.kika.de/shows/brand-1", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "Brand");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group52");
}
