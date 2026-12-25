// Tests for src/extractors_group49.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group49.hpp"

#include <string>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8 = R"G49(#EXTM3U
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720
high.m3u8
)G49";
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
        if (has(url, "master.m3u8")) return R(kM3u8);
        if (sw(url, "http://www.rts.ch/a/"))
            return R(R"({"video":{"JSONinfo":{"title":"RTS Title","intro":"desc","duration":"1:30","plays":42,"programName":"Show","broadcast_date":"2024-01-01T10:00:00Z","preview_image_url":"https://cdn.example.com/rts.jpg","streams":{"hls":"https://cdn.example.com/rts/master.m3u8"}}}})");
        if (sw(url, "https://www.la7play.it/api/gql/cf87a75d078158e9/"))
            return R(R"({"data":{"route":{"entity":{"__typename":"NodeVideo","path":"/video/test"}}}})");
        if (sw(url, "https://www.la7play.it/api/gql/9e6877beb0b950cb/"))
            return R(R"({"data":{"route":{"entity":{"title":"LA7 Title","body":{"plainValue":"desc"},"created":{"timestamp":1700000000},"uploadVideo":{"cf_remote_url":"/content/entry/data/0/608/video.mp4","cf_duration":120,"cf_thumbnail_url":"https://cdn.example.com/la7.jpg","subtitles":[{"lang":"it","url":"https://cdn.example.com/it.vtt"}]}}}}})");
        if (sw(url, "https://gatling.nelonenmedia.fi/media-xml-cache"))
            return R(R"(<root><Clip><Files><HTTPMediaFile label="720p" bitrate="2000" resolution="1280x720">https://cdn.example.com/ruutu720.mp4</HTTPMediaFile></Files><PassthroughVariables><variable name="series_name" value="Series"/><variable name="themes" value="news,sport"/></PassthroughVariables><Behavior><Program program_name="Ruutu Title" description="desc"/><Startpicture href="https://cdn.example.com/ruutu.jpg"/></Behavior><Runtime>1800</Runtime><AgeLimit>0</AgeLimit></Clip></root>)");
        if (sw(url, "https://gatling.nelonenmedia.fi/auth/access/v2"))
            return R("https://cdn.example.com/ruutu720-auth.mp4");
        if (sw(url, "http://player.cnevids.com/embed-api.json"))
            return R(R"({"video":{"title":"CN Title","poster_frame":"https://cdn.example.com/cn.jpg","brand":"WIRED","duration":60,"sources":[{"src":"https://cdn.example.com/cn/master.m3u8","type":"application/x-mpegURL"}],"captions":{"vtt":{"src":"https://cdn.example.com/en.vtt"}}}})");
        if (sw(url, "https://nitter.example.com/"))
            return R(R"(<html><head><meta property="og:description" content="Tweet text"><meta property="og:image" content="https://cdn.example.com/thumb.jpg"></head><body><div class="main-tweet"><a class="username" title="@firefox"></a><a class="fullname" title="Firefox"></a><video data-url="/pic/video.mp4" poster="/pic/poster.jpg"></video><span class="icon-heart"></span>1,234</div><span class="tweet-date"><a title="Jan 1, 2024 10:00 AM UTC"></a></span></div></body></html>)");
        if (sw(url, "https://ok.ru/video/"))
            return R(R"(<html><head><meta name="ya:ovs:upload_date" content="2024-01-01"></head><body><div data-options="{&quot;flashvars&quot;:{&quot;metadata&quot;:{&quot;provider&quot;:&quot;UPLOADED_ODKL&quot;,&quot;movie&quot;:{&quot;title&quot;:&quot;OK Title&quot;,&quot;poster&quot;:&quot;https://cdn.example.com/ok.jpg&quot;,&quot;duration&quot;:90},&quot;author&quot;:{&quot;id&quot;:&quot;a1&quot;,&quot;name&quot;:&quot;Author&quot;},&quot;videos&quot;:[{&quot;url&quot;:&quot;https://cdn.example.com/ok.mp4?type=3&quot;,&quot;name&quot;:&quot;hd&quot;}],&quot;hlsManifestUrl&quot;:&quot;https://cdn.example.com/ok/master.m3u8&quot;}},&quot;id&quot;:&quot;12345&quot;}"></div></body></html>)");
        return std::nullopt;
    };
    return make_context(fetch);
}

int main() {
    auto ctx = ctx_for();
    try {
        {
            auto info = extract_url(
                "https://www.rts.ch/info/suisse/1234567-titre-article.html", ctx);
            CHECK_EQ(strf(info, "title"), "RTS Title");
            CHECK_NEAR(numf(info, "duration"), 90, 0.001);
            CHECK(arr_size(info, "formats") >= 2);
        }
        {
            auto info = extract_url("https://www.la7play.it/video/test", ctx);
            CHECK_EQ(strf(info, "title"), "LA7 Title");
            CHECK(arr_size(info, "formats") >= 2);
            CHECK(info.find("subtitles")->find("it") != nullptr);
        }
        {
            auto info = extract_url("https://www.ruutu.fi/video/12345", ctx);
            CHECK_EQ(strf(info, "title"), "Ruutu Title");
            CHECK_EQ(strf(info, "series"), "Series");
            CHECK_EQ(arr_size(info, "formats"), 1);
            CHECK(has(strf(info.find("formats")->as_array()[0], "url"), "auth"));
        }
        {
            auto info = extract_url(
                "https://player.wired.com/embed/0123456789abcdef01234567", ctx);
            CHECK_EQ(strf(info, "title"), "CN Title");
            CHECK(arr_size(info, "formats") >= 2);
        }
        {
            auto info = extract_url(
                "https://nitter.example.com/firefox/status/123456789", ctx);
            CHECK_EQ(strf(info, "uploader"), "Firefox");
            CHECK_EQ(strf(info, "uploader_id"), "firefox");
            CHECK_NEAR(numf(info, "like_count"), 1234, 0.001);
            CHECK_EQ(arr_size(info, "formats"), 1);
        }
        {
            auto info = extract_url("https://ok.ru/video/12345", ctx);
            CHECK_EQ(strf(info, "title"), "OK Title");
            CHECK_EQ(strf(info, "uploader"), "Author");
            CHECK(arr_size(info, "formats") >= 3);
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group49");
}
