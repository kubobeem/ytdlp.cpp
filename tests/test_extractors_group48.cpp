// Tests for src/extractors_group48.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group48.hpp"

#include <string>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8 = R"G48(#EXTM3U
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720
high.m3u8
)G48";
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
        if (has(url, "master.m3u8") || has(url, "playlist.m3u8")) return R(kM3u8);
        if (sw(url, "https://tv.cctv.com/"))
            return R(R"(<html><head><meta name="description" content="CCTV desc"></head><body><script>var guid = "abc123def456";</script></body></html>)");
        if (sw(url, "http://vdn.apps.cntv.cn/"))
            return R(R"({"title":"CCTV Title","editer_name":"Editor","f_pgmtime":"2024-01-01 10:00:00","hls_url":"https://cdn.example.com/cctv/master.m3u8?maxbr=800","video":{"totalLength":120,"chapters":[{"url":"https://cdn.example.com/cctv.mp4"}]}})");
        if (sw(url, "https://pr0gramm.com/api/items/get"))
            return R(R"({"items":[{"image":"2024/01/video.mp4","user":"user1","userId":42,"up":100,"down":5,"created":1700000000,"thumb":"thumb.jpg","flags":1,"width":1280,"height":720}]})");
        if (sw(url, "https://pr0gramm.com/api/items/info"))
            return R(R"({"tags":[{"tag":"cat","confidence":0.9},{"tag":"funny","confidence":0.5}]})");
        if (sw(url, "https://live.eplus.jp/12345"))
            return R(R"(<html><script>var app = {"app_id":"app1","app_name":"Live Title","content":"desc","delivery_status":"CONFIRMED_ARCHIVE","archive_mode":"ON","event_datetime":"2024-01-01 19:00:00","event_datetime_text":"2024/01/01 19:00"}; var listChannels = ["https://cdn.example.com/eplus/master.m3u8"];</script></html>)");
        if (sw(url, "https://www.heise.de/"))
            return R(R"(<html><head><meta name="fulltitle" content="Heise Title"><meta property="og:description" content="Heise desc"><meta name="date" content="2024-01-01T10:00:00Z"></head><body><div class="videoplayerjw" data-container="111" data-sequenz="222"></div></body></html>)");
        if (sw(url, "http://www.heise.de/videout/feed"))
            return R(R"(<rss><channel><item><jwplayer:image>https://cdn.example.com/heise.jpg</jwplayer:image><jwplayer:source label="720p" file="https://cdn.example.com/heise720.mp4"/></item></channel></rss>)");
        if (sw(url, "http://www.gdcvault.com/play/"))
            return R(R"(<html><body><table><tr><td><strong>Session Name:</strong></td><td>GDC Talk</td></tr></table><script>s1.addVariable("file", encodeURIComponent("/videos/talk.mp4");</script></body></html>)");
        if (sw(url, "https://www.nekohacker.com/"))
            return R(R"(<html><body><div class="playlist"><ul><li data-audiopath="https://cdn.example.com/track1.mp3" data-trackid="t1" data-tracktitle="Track 1" data-albumtitle="Album" data-tracktime="3:30" data-releasedate="2024.01.01"></li></ul></div><script>var srp_player_params_abc123 = {"artwork":"https://cdn.example.com/art.jpg"};</script></body></html>)");
        if (sw(url, "https://assets.msn.com/"))
            return R(R"({"type":"video","title":"MSN Title","abstract":"desc","createdDateTime":"2024-01-01T10:00:00Z","provider":{"name":"Provider","id":"p1"},"keywords":["news"],"videoMetadata":{"playTime":90,"externalVideoFiles":[{"url":"https://cdn.example.com/msn/master.m3u8"}],"closedCaptions":[{"href":"https://cdn.example.com/en.ttml","locale":"en-us"}]}})");
        if (sw(url, "https://sejm-embed.redcdn.pl/"))
            return R(R"(<html><script>var cameras = [{"file":{"flv":"https://cdn.example.com/o2/sejm/cam1/stream.livx"}}];</script></html>)");
        if (sw(url, "https://www.sejm.gov.pl/"))
            return R(R"({"title":"Sejm Title","desc":"<p>desc</p>","status":"VIDEO_ENDED","location":"Warsaw","params":{"start":"2024-01-01T10:00:00Z","stop":"2024-01-01T11:00:00Z"}})");
        if (sw(url, "https://webtools-test.msvdn.net/api/v2/content/"))
            return R(R"({"playerContentInfo":{"contentID":"vid1","title":"MS Title","longDescription":"desc","contentType":10,"duration":"2:00","tags":["a"]}})");
        if (sw(url, "https://api.ninaprotocol.com/"))
            return R(R"({"release":{"publicKey":"pubkey1","slug":"release-slug","datetime":"2024-01-01T10:00:00Z","metadata":{"name":"Release Name","description":"desc","image":"https://cdn.example.com/nina.jpg","properties":{"title":"Album Title","tags":["electronic"],"files":[{"uri":"https://cdn.example.com/track1.mp3","track_title":"Track 1","type":"audio/mpeg","track":1,"duration":180}]}},"publisherAccount":{"handle":"artist","publicKey":"artistkey","displayName":"Artist"},"hub":{"handle":"hub","publicKey":"hubkey"}}})");
        return std::nullopt;
    };
    return make_context(fetch);
}

int main() {
    auto ctx = ctx_for();
    try {
        {
            auto info = extract_url("https://tv.cctv.com/2024/01/01/video.shtml", ctx);
            CHECK_EQ(strf(info, "id"), "abc123def456");
            CHECK_EQ(strf(info, "title"), "CCTV Title");
            CHECK(arr_size(info, "formats") >= 3);
        }
        {
            auto info = extract_url("https://pr0gramm.com/top/12345", ctx);
            CHECK_EQ(strf(info, "uploader"), "user1");
            CHECK_EQ(arr_size(info, "tags"), 2);
            CHECK_EQ(strf(info.find("tags")->as_array()[0], ""), "<null>");
            CHECK(info.find("tags")->as_array()[0].as_string() == "cat");
            CHECK_EQ(arr_size(info, "formats"), 1);
        }
        {
            auto info = extract_url("https://live.eplus.jp/12345", ctx);
            CHECK_EQ(strf(info, "title"), "Live Title");
            CHECK_EQ(strf(info, "live_status"), "was_live");
            CHECK(arr_size(info, "formats") >= 2);
        }
        {
            auto info = extract_url(
                "https://www.heise.de/news/artikel-titel-123456.html", ctx);
            CHECK_EQ(strf(info, "title"), "Heise Title");
            CHECK_EQ(arr_size(info, "formats"), 1);
            CHECK_NEAR(numf(info.find("formats")->as_array()[0], "height"), 720, 0.001);
        }
        {
            auto info = extract_url("https://www.gdcvault.com/play/12345/talk-name", ctx);
            CHECK_EQ(strf(info, "title"), "GDC Talk");
            CHECK(has(strf(info, "url"), "talk.mp4"));
        }
        {
            auto info = extract_url("https://www.nekohacker.com/album-name", ctx);
            CHECK_EQ(strf(info, "title"), "Album");
            CHECK_EQ(arr_size(info, "entries"), 1);
            CHECK_NEAR(numf(info.find("entries")->as_array()[0], "duration"), 210,
                       0.001);
        }
        {
            auto info = extract_url(
                "https://www.msn.com/en-us/news/story-title/ar-abc123", ctx);
            CHECK_EQ(strf(info, "title"), "MSN Title");
            CHECK(arr_size(info, "formats") >= 2);
            CHECK(info.find("subtitles")->find("en-us") != nullptr);
        }
        {
            auto info = extract_url(
                "https://www.sejm.gov.pl/Sejm10.nsf/transmisje.xsp#ABC123", ctx);
            CHECK_EQ(strf(info, "title"), "Sejm Title");
            CHECK_EQ(arr_size(info, "entries"), 1);
            CHECK_NEAR(numf(info, "duration"), 3600, 0.001);
        }
        {
            auto info = extract_url("https://test.msvdn.net/embed/vid1", ctx);
            CHECK_EQ(strf(info, "title"), "MS Title");
            CHECK(arr_size(info, "formats") >= 3);
        }
        {
            auto info = extract_url("https://www.ninaprotocol.com/releases/abc", ctx);
            CHECK_EQ(strf(info, "title"), "Release Name");
            CHECK_EQ(arr_size(info, "entries"), 1);
            CHECK_EQ(strf(info.find("entries")->as_array()[0], "album"), "Album Title");
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group48");
}
