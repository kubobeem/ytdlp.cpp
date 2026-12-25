// Tests for src/extractors_group53.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group53.hpp"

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
static const char* kVideo =
    R"({"title":"Ep","description":"D","vimeoVideoURL":"https://player.vimeo.com/external/12345","storyImage":"https://example.com/t.jpg","views":10,"likesCount":2,"commentsCount":1,"videoDuration":60,"publishDate":1700000000,"username":"user","hostID":"u1","episodeNumber":3,"hasVideo":true})";

static ExtractContext ctx_for() {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        auto R = [&](const std::string& body) { return FetchResult{body, url}; };
        if (has(url, "storyfire.com/app/generic/video-detail/"))
            return R(std::string("{\"video\":") + kVideo + "}");
        if (has(url, "storyfire.com/app/publicVideos/"))
            return R(std::string("{\"videos\":[") + kVideo + "]}");
        if (has(url, "storyfire.com/app/seriesStories/"))
            return R(std::string("{\"a\":") + kVideo +
                     ",\"b\":{\"hasVideo\":false}}");
        if (has(url, "skysports.com") || has(url, "news.sky.com"))
            return R(R"(<html><head><meta property="og:title" content="Sky Title"><meta property="og:description" content="Sky Desc"></head><body><div data-component-name="sdc-site-video" data-provider="brightcove" data-video-id="999" data-account-id="111" data-player-id="player1"></div></body></html>)");
        if (has(url, "mixch.tv/api-web/users/"))
            return R(R"({"liveInfo":{"title":"Live","comments":5,"visitor":100,"created":1700000000,"hls":"https://example.com/live.m3u8"},"broadcasterInfo":{"name":"Host"}})");
        if (has(url, "mixch.tv/api-web/archive/"))
            return R(R"({"archive":{"title":"Arch","archiveURL":"https://example.com/a.m3u8","thumbnailURL":"https://example.com/t.jpg"}})");
        if (has(url, "mixch.tv/api-web/movies/"))
            return R(R"({"movie":{"file":"https://example.com/m.mp4","title":"Movie","thumbnailURL":"https://example.com/t.jpg","favCount":7,"commentCount":2,"published":1700000000},"ownerInfo":{"name":"Owner","id":42,"fan":10,"view":100}})");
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
            auto info = extract_url(
                "https://www.storyfire.com/video-details/0123456789abcdef01234567",
                ctx);
            CHECK_EQ(strf(info, "_type"), "url_transparent");
            CHECK_EQ(strf(info, "id"), "12345");
            CHECK_EQ(strf(info, "title"), "Ep");
            CHECK(has(strf(info, "url"), "player.vimeo.com/video/12345"));
        }
        {
            auto info = extract_url("https://www.storyfire.com/user/u1/video", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url(
                "https://www.storyfire.com/write/series/stories/s1", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.skysports.com/watch/video/123", ctx);
            CHECK_EQ(strf(info, "ie_key"), "BrightcoveNew");
            CHECK_EQ(strf(info, "id"), "999");
            CHECK_EQ(strf(info, "title"), "Sky Title");
        }
        {
            auto info = extract_url("https://news.sky.com/video/slug-123", ctx);
            CHECK_EQ(strf(info, "id"), "999");
        }
        {
            auto info = extract_url("https://news.sky.com/story/slug-123", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
            CHECK_EQ(strf(info, "title"), "Sky Title");
        }
        {
            auto info = extract_url(
                "https://www.skysports.com/football/news/12345/678", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://mixch.tv/u/123", ctx);
            CHECK_EQ(strf(info, "title"), "Live");
            CHECK_EQ(strf(info, "uploader"), "Host");
            CHECK_EQ(arr_size(info, "formats"), 1);
        }
        {
            auto info = extract_url("https://mixch.tv/archive/123", ctx);
            CHECK_EQ(strf(info, "title"), "Arch");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://mixch.tv/m/abc", ctx);
            CHECK_EQ(strf(info, "title"), "Movie");
            CHECK_EQ(strf(info, "uploader_id"), "42");
            CHECK_EQ(strf(info, "live_status"), "not_live");
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group53");
}
