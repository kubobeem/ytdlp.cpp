// Tests for src/extractors_group57.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group57.hpp"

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
        if (has(url, "api.gettr.com/u/post/"))
            return R(R"({"result":{"data":{"uid":"u1","vid":"vid/master.m3u8","ovid":"ovid.mp4","txt":"Post text","main":"thumb.jpg","cdate":1700000000000,"vid_dur":60,"htgs":["tag"]},"aux":{"uinf":{"u1":{"nickname":"User","_id":"u1"}}}}})");
        if (has(url, "api.gettr.com/u/live/join/"))
            return R(R"({"result":{"broadcast":{"url":"https://example.com/live.m3u8","viewsCount":10,"startAt":1700000000000,"duration":60000,"isLive":true},"postData":{"ttl":"Live","dsc":"Desc","imgs":["thumb.jpg"]},"liveHostInfo":{"nickname":"Host","_id":"u1"}}})");
        if (has(url, "gettr.com/post/"))
            return R(R"(<html><head><meta property="og:title" content="User on GETTR"></head></html>)");
        if (has(url, "tvpapi.as.tvinci.com"))
            return R(R"({"MediaName":"Toggle Video","Description":" Desc ","Duration":60,"CreationDate":"2024-01-01T00:00:00Z","Rating":4,"ViewCounter":10,"LikeCounter":2,"Files":[{"URL":"https://example.com/v.mp4","Format":"MP4"}],"Pictures":[{"URL":"https://example.com/t.jpg","PicSize":"640x360"}]})");
        if (has(url, "cdn.mewatch.sg"))
            return R(R"({"customId":"456"})");
        if (has(url, "player02.getcourse.ru"))
            return R(R"(<script>window.configs = {"gcFileId":123,"masterPlaylistUrl":"https://example.com/master.m3u8","videoHash":"Title","previewUrl":"https://example.com/t.jpg","videoDuration":60};</script>)");
        if (has(url, "getcourse.ru/lesson"))
            return R(R"(<html><head><meta property="og:title" content="Lesson"></head><body><script>window.lessonId = 789;</script><iframe src="https://player02.getcourse.ru/sign-player/?json=abc"></iframe></body></html>)");
        if (has(url, "api.rtvslo.si/ava/getRecordingDrm/"))
            return R(R"({"response":{"title":"Recording","description":"Desc","jwt":"token","images":{"1":"https://example.com/t.jpg"},"subs":{"subtitles":[{"language":"Slovenski","file":"https://example.com/s.vtt","format":"VTT"}]},"canonical":{"domain":"https://365.rtvslo.si","path":"/arhiv/x/123"},"broadcastDate":"2024-01-01","duration":60,"genre":["news"],"showName":"Show","showId":"s1"}})");
        if (has(url, "api.rtvslo.si/ava/getMedia/"))
            return R(R"({"response":{"mediaFiles":[{"streams":{"https":"https://example.com/v.mp4"},"mediaType":"MP4","width":640,"height":360,"bitrate":800,"filesize":1000}]}})");
        if (has(url, "365.rtvslo.si/oddaja/"))
            return R(R"(<html><head><title>Show</title><meta property="og:description" content="Desc"></head><body><a href="/arhiv/x/123">x</a></body></html>)");
        if (has(url, "api.play.sbs.co.kr"))
            return R(R"({"vod":{"source":{"mediasource":{"mediaurl":"https://example.com/v.mp4","mediarscuse":"1","medianame":"HD","quality":"1280x720"},"subtitle":"https://example.com/s.vtt","thumbnail":{"origin":"https://example.com/t.jpg"}},"info":{"title":"SBS Video","duration":60,"viewcount":10,"likecount":2,"synopsis":"<p>Desc</p>","content":{"contenttitle":"Episode","number":1},"program":{"programtitle":"Program"},"targetage":12,"broaddate":"2024-01-01T00:00:00Z"}}})");
        if (has(url, "allvod.sbs.co.kr/allvod/vodProgramDetail/vodProgramDetailAjax.do"))
            return R(R"({"list":[{"mdaId":111},{"mdaId":222}]})");
        if (has(url, "static.apis.sbs.co.kr"))
            return R(R"({"program":{"programid":"P123"}})");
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
            auto info = extract_url("https://gettr.com/post/abc123", ctx);
            CHECK_EQ(strf(info, "title"), "User - Post text");
            CHECK(arr_size(info, "formats") >= 2);
        }
        {
            auto info = extract_url("https://gettr.com/streaming/abc123", ctx);
            CHECK_EQ(strf(info, "title"), "Live");
            CHECK_EQ(strf(info, "uploader"), "Host");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("toggle:123", ctx);
            CHECK_EQ(strf(info, "title"), "Toggle Video");
            CHECK_EQ(arr_size(info, "formats"), 1);
            CHECK_EQ(arr_size(info, "thumbnails"), 1);
        }
        {
            auto info = extract_url("https://www.mewatch.sg/watch/x-123", ctx);
            CHECK_EQ(strf(info, "ie_key"), "toggle");
            CHECK_EQ(strf(info, "id"), "456");
        }
        {
            auto info = extract_url(
                "https://player02.getcourse.ru/sign-player/?json=abc", ctx);
            CHECK_EQ(strf(info, "id"), "123");
            CHECK_EQ(strf(info, "title"), "Title");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://school.getcourse.ru/lesson", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "Lesson");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://365.rtvslo.si/arhiv/x/123", ctx);
            CHECK_EQ(strf(info, "title"), "Recording");
            CHECK_EQ(arr_size(info, "formats"), 1);
            CHECK_EQ(arr_size(info, "thumbnails"), 1);
        }
        {
            auto info = extract_url("https://365.rtvslo.si/oddaja/show/123", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url(
                "https://allvod.sbs.co.kr/allvod/vodEndPage.do?mdaId=123", ctx);
            CHECK_EQ(strf(info, "title"), "SBS Video");
            CHECK_EQ(arr_size(info, "formats"), 1);
        }
        {
            auto info = extract_url(
                "https://allvod.sbs.co.kr/allvod/vodProgramDetail.do?pgmId=P123",
                ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 2);
        }
        {
            auto info = extract_url(
                "https://programs.sbs.co.kr/enter/show/vods", ctx);
            CHECK_EQ(strf(info, "ie_key"), "sbs.co.kr:allvod_program");
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group57");
}
