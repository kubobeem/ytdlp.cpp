// Tests for src/extractors_group61.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group61.hpp"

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
        if (has(url, "best-vod.umn.cdn.united.cloud")) return R("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000\nlow.m3u8\n");
        if (has(url, "n1info.rs"))
            return R(R"(<html><head><meta property="og:title" content="Article"><meta name="thumbnailURL" content="https://example.com/t.jpg"></head><body>site:123 $bp("Brid_1", {"video":"vid1"});<iframe src="https://www.youtube.com/embed/yt1"></iframe></body></html>)");
        if (has(url, "cloud-jarvis.globo.com"))
            return R(R"({"data":{"video":{"headline":"Globo Title","duration":60000,"relatedEpisodeNumber":3,"relatedSeasonNumber":1,"title":{"headline":"Show","originProgramId":"prog1"}}}})");
        if (has(url, "playback.video.globo.com"))
            return R(R"({"sources":[{"url":"https://example.com/v.m3u8","text":[{"caption":{"srt":{"url":"https://example.com/pt.srt"}}}]}]})");
        if (has(url, "g1.globo.com"))
            return R(R"(<html><head><meta property="og:title" content="Article"><meta name="description" content="Desc"></head><body><div data-video-id="1234567"></div><div data-video-id="1234567"></div></body></html>)");
        if (has(url, "tvw.org/video/"))
            return R(R"(<html><head><meta property="og:title" content="TVW Title - TVW"><meta name="clientID" content="client1"><meta name="eventID" content="999"></head></html>)");
        if (has(url, "api.v3.invintus.com"))
            return R(R"({"data":{"title":"Event","description":"<p>Desc</p>","streamingURIs":["https://example.com/v.m3u8"],"captionPath":"https://example.com/en.vtt","categories":["News"],"videoThumbnail":"https://example.com/t.jpg","eventStatus":"live"}})");
        if (has(url, "tvw.org/2024/"))
            return R(R"(<html><head><meta property="og:title" content="News - TVW"></head><body><div class="invintus-player" data-eventid="111"></div></body></html>)");
        if (has(url, "tvw.org/tvchannels/"))
            return R(R"(<html><head><meta property="og:title" content="Channel - TVW"></head><body><iframe id="invintus-persistent-stream-frame" src="https://example.com/frame?encoder=%7B%22live247URI%22%3A%22https%3A%2F%2Fexample.com%2Flive.m3u8%22%7D"></iframe></body></html>)");
        if (has(url, "huya.com/video/play/")) return R("");
        if (has(url, "liveapi.huya.com"))
            return R(R"({"data":{"moment":{"commentCount":5,"content":"<p>Desc</p>","favorCount":10,"cTime":1700000000,"videoInfo":{"videoTitle":"Huya Video","category":"Game","videoDuration":"01:00","tags":["tag"],"videoBigCover":"https://example.com/t.jpg?x=1","nickName":"Streamer","uid":123,"videoPlayNum":100,"definitions":[{"m3u8":"https://example.com/v.m3u8","defName":"hd","height":720,"width":1280,"definition":1,"size":1000}]}}}})");
        if (has(url, "huya.com/room1"))
            return R(R"(<script>stream: {"data":[{"gameLiveInfo":{"roomName":"Room","totalCount":100,"screenshot":"https://example.com/t.jpg"},"gameStreamInfoList":[{"sFlvUrl":"https://example.com/live","sStreamName":"stream1","sFlvUrlSuffix":"flv","sFlvAntiCode":"wsSecret=abc","iLineIndex":0}]}],"vMultiStreamInfo":[{"sDisplayName":"HD","iBitRate":2000}]}</script>)");
        if (has(url, "life.ru/t/"))
            return R(R"(<html><head><meta property="og:title" content="Life Title - Life.ru"><meta property="og:description" content="Desc"></head><body><video controls><source src="https://example.com/v.mp4"></video><div class="hits-count">42</div><time datetime="2024-01-01T00:00:00Z"></time></body></html>)");
        if (has(url, "embed.life.ru"))
            return R(R"(<script>options = {"playlist":{"master":"https://example.com/v.m3u8","original":"https://example.com/v.mp4","image":"https://example.com/t.jpg"}};</script>)");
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
                "https://best-vod.umn.cdn.united.cloud/stream?asset=asset1", ctx);
            CHECK_EQ(strf(info, "id"), "asset1");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://n1info.rs/news/article1", ctx);
            CHECK_EQ(strf(info, "title"), "Article");
            CHECK_EQ(arr_size(info, "entries"), 2);
        }
        {
            auto info = extract_url("https://globoplay.globo.com/v/1234567/", ctx);
            CHECK_EQ(strf(info, "title"), "Globo Title");
            CHECK_EQ(strf(info, "uploader"), "Show");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://g1.globo.com/news/article.html", ctx);
            CHECK_EQ(strf(info, "title"), "Article");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://tvw.org/video/event1", ctx);
            CHECK_EQ(strf(info, "id"), "999");
            CHECK_EQ(strf(info, "title"), "Event");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://tvw.org/2024/01/news1", ctx);
            CHECK_EQ(strf(info, "title"), "News");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://tvw.org/tvchannels/chan1", ctx);
            CHECK_EQ(strf(info, "title"), "Channel");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://www.huya.com/video/play/123.html", ctx);
            CHECK_EQ(strf(info, "title"), "Huya Video");
            CHECK_EQ(strf(info, "uploader"), "Streamer");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://www.huya.com/room1", ctx);
            CHECK_EQ(strf(info, "title"), "Room");
            CHECK_EQ(arr_size(info, "formats"), 1);
        }
        {
            auto info = extract_url("https://life.ru/t/news/123", ctx);
            CHECK_EQ(strf(info, "title"), "Life Title");
            CHECK_EQ(strf(info, "url"), "https://example.com/v.mp4");
        }
        {
            auto info = extract_url(
                "https://embed.life.ru/embed/0123456789abcdef0123456789abcdef", ctx);
            CHECK_EQ(strf(info, "thumbnail"), "https://example.com/t.jpg");
            CHECK(arr_size(info, "formats") >= 2);
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    // HuyaLive (?!(?:video/play/)) lookahead via suitable();
    // huya.com/video alone still matches upstream.
    {
        auto key = [](const char* u) {
            InfoExtractor* ie = find_extractor(u);
            return ie ? ie->ie_key() : std::string();
        };
        CHECK(key("https://www.huya.com/video/play/abc.html") !=
              "huya:live");
        CHECK_EQ(key("https://www.huya.com/video"), "huya:live");
        CHECK_EQ(key("https://www.huya.com/room1"), "huya:live");
    }
    return test_finish("extractors_group61");
}
