// Tests for src/extractors_group47.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group47.hpp"

#include <string>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8 = R"G47(#EXTM3U
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720
high.m3u8
)G47";
static bool sw(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }
static bool has(const std::string& s, const std::string& p) {
    return s.find(p) != std::string::npos;
}
static std::string strf(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_string() ? f->as_string() : std::string("<null>");
}
static double numf(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_number() ? f->as_number() : -99999;
}
static int arr_size(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_array() ? static_cast<int>(f->as_array().size()) : -1;
}

static ExtractContext ctx_for() {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        auto R = [&](const char* body) { return FetchResult{body, url}; };
        if (has(url, "master.m3u8") || has(url, "/hls.m3u8")) return R(kM3u8);
        if (sw(url, "https://evt.dispeak.com/"))
            return R(R"(<root><metadata><title>Talk Title</title><endTime>1:02:03</endTime><speaker>Speaker</speaker><mp4video>https://cdn.example.com/videos/talk.mp4</mp4video><MBRVideos><MBRVideo><streamName>mp4:talk-720.mp4</streamName><bitrate>1500</bitrate></MBRVideo></MBRVideos></metadata></root>)");
        if (sw(url, "https://player.piksel.tech/v/"))
            return R(R"(<html><script>var config = {clientAPI: "apptoken123"};</script></html>)");
        if (sw(url, "https://player.piksel.tech/ws/ws_program/"))
            return R(R"({"response":{"WsProgramResponse":{"program":{"uuid":"uuid1","asset":{"title":"Piksel Title","description":"desc","thumbnailUrl":"https://cdn.example.com/p.jpg","dateadd":"2024-01-01T10:00:00Z","assetType":"video","assetFiles":[{"http_url":"https://cdn.example.com/p.mp4","videoBitrate":2048000,"audioBitrate":131072,"videoWidth":1280,"videoHeight":720,"filesize":12345}],"captions":[{"url":"https://cdn.example.com/en.vtt","locale":"en"}]}}}}})");
        if (sw(url, "https://suite.icareus.com/web/"))
            return R(R"(<html><head><meta property="og:title" content="Icareus Title"></head><body><script>_icareus['itemId'] = '555'; _icareus['organizationId'] = '77'; _icareus['token'] = 'abc123'; var publishingServiceURL = "https://suite.icareus.com/api";</script></body></html>)");
        if (sw(url, "https://suite.icareus.com/api"))
            return R(R"({"urls":[{"url":"https://cdn.example.com/ic/master.m3u8","name":"hls"}],"audio_urls":[{"url":"https://cdn.example.com/ic.mp3","name":"audio (128 k) "}],"subtitles":[[0,"en: English","https://cdn.example.com/en.vtt"]],"thumbnail":"https://cdn.example.com/ic.jpg"})");
        if (sw(url, "https://www.ntv.ru/video/"))
            return R(R"(<html><head><meta property="ya:ovs:feed_url" content="https://www.ntv.ru/video/12345"></head></html>)");
        if (sw(url, "http://www.ntv.ru/vi12345/"))
            return R(R"(<root><data><title>NTV Title</title><description>desc</description><video><file>https://cdn.example.com/ntv.mp4</file><size>1000</size><totaltime>60</totaltime><views>42</views><splash>https://cdn.example.com/ntv.jpg</splash><playback><hls>https://cdn.example.com/ntv/master.m3u8</hls></playback></video></data></root>)");
        if (sw(url, "https://www.ntv.ru/exp/video/"))
            return R(R"(<root><title>NTV Meta Title</title><duration>61</duration><create_date>2024-01-01T10:00:00Z</create_date><tag>a, b</tag></root>)");
        if (sw(url, "https://pcweb.api.mgtv.com/player/video"))
            return R(R"({"data":{"atc":{"pm2":"pm2val"},"info":{"title":" MGTV Title ","desc":"desc","duration":120,"thumb":"https://cdn.example.com/mg.jpg"}}})");
        if (sw(url, "https://tinker.glb.mgtv.com/player/getSource"))
            return R(R"({"data":{"stream_domain":["https://cdn.example.com"],"stream":[{"name":"HD","scale":"16:9","url":"/stream.json","filebitrate":2000,"videoFormat":"h264","audioFormat":"aac"}]}})");
        if (sw(url, "https://cdn.example.com/stream.json"))
            return R(R"({"info":"https://cdn.example.com/mg_2000_mp4/video.mp4"})");
        if (sw(url, "https://pcweb.api.mgtv.com/video/title"))
            return R(R"({"data":{"title":[]}})");
        if (sw(url, "https://www.idnes.cz/video"))
            return R(R"(<html><head><meta property="og:description" content="PT desc"></head><body><script>Misc.video({data: "https://www.idnes.cz/info.json?x=1"});</script></body></html>)");
        if (sw(url, "https://www.idnes.cz/info.json"))
            return R(R"JSON(callback({"items":[{"type":"video","title":"PT Title","image":"https://cdn.example.com/pt.jpg","length":90,"published":"2024-01-01T10:00:00+01:00","video":[{"file":"https://cdn.example.com/pt.mp4","format":"mp4","quality":"high"}]}]});)JSON");
        if (sw(url, "https://service-vod.clusters.pluto.tv/"))
            return R(R"({"_id":"pluto1","name":"Pluto Movie","description":"desc","duration":3600000,"stitched":{"urls":[{"type":"hls","url":"https://cdn.example.com/pluto/master.m3u8"}]}})");
        if (sw(url, "https://iframe.mediadelivery.net/embed/"))
            return R(R"(<html><head><title>Player</title></head><body><video id="main-video" data-plyr-config="{&quot;title&quot;:&quot;Bunny Title&quot;}" data-poster="https://cdn.example.com/b.jpg"><source src="https://cdn.example.com/bunny/master.m3u8"></video><script>var originalUrl = "https://cdn.example.com/original.mp4";</script></body></html>)");
        if (sw(url, "https://video.repubblica.it/"))
            return R(R"(<html><head><meta name="twitter:title" content="Gedi Title"><meta property="og:description" content="Gedi desc"></head><body><script>PlayerFactory.setParam('format', 'video-hls', 'https://cdn.example.com/gedi/master.m3u8');PlayerFactory.setParam('param', 'image', 'https://cdn.example.com/g.jpg');PlayerFactory.setParam('param', 'videoDuration', '75');</script></body></html>)");
        return std::nullopt;
    };
    return make_context(fetch);
}

int main() {
    auto ctx = ctx_for();
    try {
    {
        auto info = extract_url("https://evt.dispeak.com/gdc/sf16/xml/talk1.xml", ctx);
        CHECK_EQ(strf(info, "title"), "Talk Title");
        CHECK_EQ(strf(info, "creator"), "Speaker");
        CHECK_NEAR(numf(info, "duration"), 3723, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK(has(strf(info.find("formats")->as_array()[0], "url"), "talk-720.mp4"));
    }
    {
        auto info = extract_url("https://player.piksel.tech/v/abc123", ctx);
        CHECK_EQ(strf(info, "id"), "uuid1");
        CHECK_EQ(strf(info, "title"), "Piksel Title");
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_NEAR(numf(info.find("formats")->as_array()[0], "tbr"), 2128, 0.001);
    }
    {
        auto info = extract_url(
            "https://suite.icareus.com/web/player/embed?assetId=555", ctx);
        CHECK_EQ(strf(info, "id"), "555");
        CHECK_EQ(strf(info, "title"), "Icareus Title");
        CHECK(arr_size(info, "formats") >= 3);
        CHECK(info.find("subtitles")->find("en") != nullptr);
    }
    {
        auto info = extract_url("https://www.ntv.ru/video/some-show", ctx);
        CHECK_EQ(strf(info, "id"), "12345");
        CHECK_EQ(strf(info, "title"), "NTV Meta Title");
        CHECK(arr_size(info, "formats") >= 3);
        CHECK_EQ(arr_size(info, "tags"), 2);
    }
    {
        auto info = extract_url("https://www.mgtv.com/b/123/456.html", ctx);
        CHECK_EQ(strf(info, "title"), "MGTV Title");
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_NEAR(numf(info.find("formats")->as_array()[0], "tbr"), 2000, 0.001);
    }
    {
        auto info = extract_url("https://www.idnes.cz/video?idvideo=abc", ctx);
        CHECK_EQ(strf(info, "title"), "PT Title");
        CHECK_NEAR(numf(info, "duration"), 90, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
    }
    {
        auto info = extract_url("https://pluto.tv/on-demand/movies/pluto-movie", ctx);
        CHECK_EQ(strf(info, "id"), "pluto1");
        CHECK_EQ(strf(info, "title"), "Pluto Movie");
        CHECK_NEAR(numf(info, "duration"), 3600, 0.001);
        CHECK(arr_size(info, "formats") >= 2);
    }
    {
        auto info = extract_url(
            "https://iframe.mediadelivery.net/embed/12345/abcdef-1234", ctx);
        CHECK_EQ(strf(info, "title"), "Bunny Title");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url(
            "https://video.repubblica.it/cronaca/news/video-title/123456", ctx);
        CHECK_EQ(strf(info, "id"), "123456");
        CHECK_EQ(strf(info, "title"), "Gedi Title");
        CHECK_NEAR(numf(info, "duration"), 75, 0.001);
        CHECK(arr_size(info, "formats") >= 2);
    }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group47");
}
