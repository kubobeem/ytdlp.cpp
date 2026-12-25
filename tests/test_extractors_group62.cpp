// Tests for src/extractors_group62.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group62.hpp"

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
        if (has(url, "mes.glomex.cloud"))
            return R(R"({"videos":[{"clip_id":"v-abc","title":"Glomex Title","description":"Desc","clip_duration":60,"language":"de","source":{"hls":"https://example.com/v.m3u8","mp4":"https://example.com/v.mp4"},"images":[{"id":"i1","url":"https://example.com/t.jpg"}]}]})");
        if (has(url, "GetClipInfo.do"))
            return R(R"({"clip_list":[{"vid":"clip1"}],"playlist_bean":{"name":"My Playlist"},"has_more":false})");
        if (has(url, "il.srgssr.ch"))
            return R(R"({"chapterList":[{"id":"123456","title":"SRF Title","description":"Desc","date":"2024-01-01T00:00:00Z","imageUrl":"https://example.com/t.jpg","duration":60000,"position":0,"podcastHdUrl":"https://example.com/pod.mp3","resourceList":[{"url":"https://example.com/v.m3u8","protocol":"HLS","encoding":"h264","quality":"HD"}],"subtitleList":[{"url":"https://example.com/de.vtt","locale":"de"}]}]})");
        if (has(url, "api.ivi.ru"))
            return R(R"({"result":{"title":"Episode","compilation":"Show","duration":1800,"files":[{"url":"https://example.com/v.mp4","content_format":"MP4-hi","size_in_bytes":1000},{"url":"https://example.com/drm.mp4","content_format":"MP4-MDRM-hi"}],"preview":[{"url":"https://example.com/t.jpg","content_format":"poster"}]}})");
        if (has(url, "ivi.ru/watch/show/season1"))
            return R(R"(<html><head><meta name="title" content="Season 1"></head><body><a href="/watch/show/111">ep</a></body></html>)");
        if (has(url, "ivi.ru/watch/123"))
            return R(R"(<html><head><meta property="og:description" content="Desc"></head><body><li class="season active"><a data-season="2">Season 2</a></li></body></html>)");
        if (has(url, "api.play-backend.iprima.cz"))
            return R(R"({"streamInfos":[{"type":"HLS","url":"https://example.com/v.m3u8"}]})");
        if (has(url, "play.iprima.cz/prehravac/init"))
            return R(R"(<script>TDIPlayerOptions = {"tracks":{"hls":[{"src":"https://example.com/v.m3u8","lang":"cs"}]}}; ]]</script>)");
        if (has(url, "cnn.iprima.cz"))
            return R(R"(<html><head><meta property="og:title" content="CNN Title"></head><body><div id="player-p123"></div></body></html>)");
        if (has(url, "iprima.cz"))
            return R(R"(<html><head><title>iPrima Title</title><meta property="og:image" content="https://example.com/t.jpg"></head><body><script>productId = 'p456';</script></body></html>)");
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
            auto info = extract_url("https://video.glomex.com/show/v-abc", ctx);
            CHECK_EQ(strf(info, "ie_key"), "glomex:embed");
            CHECK(has(strf(info, "url"), "playlistId=v-abc"));
        }
        {
            auto info = extract_url(
                "https://player.glomex.com/integration/1/iframe-player.html?playlistId=v-abc&integrationId=int1",
                ctx);
            CHECK_EQ(strf(info, "title"), "Glomex Title");
            CHECK(arr_size(info, "formats") >= 2);
            CHECK_EQ(arr_size(info, "thumbnails"), 1);
        }
        {
            auto info = extract_url("https://tvpot.daum.net/v/abc123", ctx);
            CHECK_EQ(strf(info, "ie_key"), "Kakao");
            CHECK(has(strf(info, "url"), "abc123@my"));
        }
        {
            auto info = extract_url(
                "https://tvpot.daum.net/clip/ClipView.do?clipid=123", ctx);
            CHECK(has(strf(info, "url"), "cliplink/123"));
        }
        {
            auto info = extract_url(
                "https://tvpot.daum.net/mypot/View.do?playlistid=456", ctx);
            CHECK_EQ(strf(info, "title"), "My Playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url(
                "https://tvpot.daum.net/mypot/View.do?ownerid=user1", ctx);
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("srgssr:srf:video:123456", ctx);
            CHECK_EQ(strf(info, "title"), "SRF Title");
            CHECK(arr_size(info, "formats") >= 2);
        }
        {
            auto info = extract_url(
                "https://www.srf.ch/play/tv/show/video/x?id=123456", ctx);
            CHECK_EQ(strf(info, "url"), "srgssr:srf:video:123456");
            CHECK_EQ(strf(info, "ie_key"), "SRGSSR");
        }
        {
            auto info = extract_url("https://www.ivi.ru/watch/123", ctx);
            CHECK_EQ(strf(info, "title"), "Show - Episode");
            CHECK_EQ(arr_size(info, "formats"), 1);
            CHECK_EQ(arr_size(info, "thumbnails"), 1);
        }
        {
            auto info = extract_url("https://www.ivi.ru/watch/show/season1", ctx);
            CHECK_EQ(strf(info, "title"), "Season 1");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.iprima.cz/show/episode1", ctx);
            CHECK_EQ(strf(info, "id"), "p456");
            CHECK_EQ(strf(info, "title"), "iPrima Title");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://cnn.iprima.cz/news/article1", ctx);
            CHECK_EQ(strf(info, "id"), "p123");
            CHECK_EQ(strf(info, "title"), "CNN Title");
            CHECK(arr_size(info, "formats") >= 1);
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group62");
}
