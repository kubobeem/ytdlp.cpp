// Tests for src/extractors_group70.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group70.hpp"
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
        for (auto& kv : req.query) url += "?" + kv.first + "=" + kv.second;
        auto R = [&](const std::string& body) { return FetchResult{body, url}; };
        if (has(url, "sumo.tv2.no/rest/assets/"))
            return R(R"({"title":"TV2 Title","description":"Desc","live":false,"images":{"main":"https://example.com/t.jpg"},"update_time":"2024-01-01T00:00:00Z","duration":600,"views":42,"tags":"news,sport"})");
        if (has(url, "api.sumo.tv2.no/play/"))
            return R(R"({"playback":{"drmProtected":false,"streams":[{"url":"https://example.com/tv2.m3u8","type":"main"}]}})");
        if (has(url, "tv2.no/nyheter/123"))
            return R(R"(<html><head><meta property="og:title" content="Article - TV2.no"><meta property="og:description" content="ADesc - TV2.no"></head><body><div data-assetid="555"></div></body></html>)");
        if (has(url, "api.katsomo.fi/api/web/asset/123.json"))
            return R(R"({"asset":{"title":"Katsomo Title","subtitle":"Sub","description":"Desc","live":false,"imageVersions":{"a":{"@type":"main","url":"https://example.com/t.jpg"}},"createTime":"2024-01-01T00:00:00Z","duration":300,"views":7,"keywords":"a,b"}})");
        if (has(url, "api.katsomo.fi") && has(url, "play.json"))
            return R(R"({"playback":{"drmProtected":false,"items":{"item":[{"url":"https://example.com/k.mp4","mediaFormat":"mp4","bitrate":800,"fileSize":12345}]}}})");
        if (has(url, "api.mtvuutiset.fi"))
            return R(R"({"title":"MTV Article","description":"Desc","videos":[{"videotype":"katsomo","url":"https://www.katsomo.fi/jakso/123","video_id":"123"},{"videotype":"other","url":"https://example.com/x"}]})");
        if (has(url, "prehravac.rozhlas.cz/audio/"))
            return R(R"(<html><head><meta property="og:title" content="Radio Wave - Show"></head><body><h3>Ep Title</h3> <p title="Ep Desc">x</p> <div id="player-track" data-duration="1800"></div></body></html>)");
        if (has(url, "vltava.rozhlas.cz/"))
            return R(R"(<html><body><div class="mujRozhlasPlayer" data-player='{"data":{"embedId":"e1","series":{"title":"Series"},"playlist":[{"title":"Desc","duration":600,"meta":{"ga":{"contentId":"a1","contentName":"Ep1","contentAuthor":"Author","contentCreator":"chan"}},"audioLinks":[{"url":"https://example.com/a.mp3","variant":"mp3","bitrate":128}]}]}}'></div></body></html>)");
        if (has(url, "mujrozhlas.cz/epizoda/"))
            return R(R"(<html><body><script>var dl = {"siteEntityBundle":"episode","contentId":"ep1"};</script></body></html>)");
        if (has(url, "api.mujrozhlas.cz/episodes/"))
            return R(R"({"data":{"meta":{"ga":{"contentId":"a2","contentAuthor":"Author","contentCreator":"chan"}},"attributes":{"title":"Muj Ep","description":"Desc","part":3,"mirroredShow":{"title":"Show"},"since":"2024-01-01T00:00:00Z","asset":{"url":"https://example.com/t.jpg"},"audioLinks":[{"url":"https://example.com/a.m3u8","variant":"hls"}]}}})");
        if (has(url, "api.svt.se/videoplayer-api/video/"))
            return R(R"({"title":"SVT Title","programTitle":"Series","season":1,"episodeTitle":"Ep","episodeNumber":2,"materialLength":1800,"videoReferences":[{"playerType":"hls","url":"https://example.com/svt.m3u8"}],"subtitleReferences":[{"url":"https://example.com/sv.vtt","language":"sv"}]})");
        if (has(url, "svtplay.se/video/"))
            return R(R"(<html><head><meta property="og:title" content="SVT Title | SVT Play"><meta property="og:description" content="Desc"><meta property="og:image" content="https://example.com/t.jpg"></head><body></body></html>)");
        if (has(url, "api.svt.se/contento/graphql"))
            return R(R"({"data":{"listablesBySlug":[{"id":"s1","name":"Series","longDescription":"LDesc","associatedContent":[{"id":"season1","name":"Season 1","items":[{"item":{"videoSvtId":"vid1"}},{"item":{"videoSvtId":"vid2"}}]}]}]}})");
        if (has(url, "svt.se/nyheter/artikel"))
            return R(R"(<html><head><meta property="og:title" content="Page Title"></head><body><script>urqlState = {"x":{"data":"{\"page\":{\"topMedia\":{\"svtId\":\"vid9\"}}}"}};</script></body></html>)");
        if (has(url, "api.svt.se/video/"))
            return R(R"({"title":"Page Video","videoReferences":[{"playerType":"hls","url":"https://example.com/page.m3u8"}]})");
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
        auto info = extract_url("https://www.tv2.no/v/12345", ctx);
        CHECK_EQ(strf(info, "title"), "TV2 Title");
        CHECK(arr_size(info, "formats") >= 1);
        CHECK_EQ(arr_size(info, "categories"), 2);
    }
    {
        auto info = extract_url("https://www.tv2.no/nyheter/123", ctx);
        CHECK_EQ(strf(info, "title"), "Article");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://www.katsomo.fi/jakso/123", ctx);
        CHECK_EQ(strf(info, "title"), "Sub");
        CHECK_EQ(arr_size(info, "formats"), 1);
    }
    {
        auto info = extract_url("https://www.mtvuutiset.fi/artikkeli/uutiset/123", ctx);
        CHECK_EQ(strf(info, "title"), "MTV Article");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://prehravac.rozhlas.cz/audio/12345", ctx);
        CHECK_EQ(strf(info, "title"), "Ep Title");
        CHECK(has(strf(info, "url"), "12345.mp3"));
    }
    {
        auto info = extract_url("https://vltava.rozhlas.cz/porad-123", ctx);
        CHECK_EQ(strf(info, "title"), "Series");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://www.mujrozhlas.cz/epizoda/ep1", ctx);
        CHECK_EQ(strf(info, "title"), "Muj Ep");
        CHECK_EQ(strf(info, "series"), "Show");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://www.svtplay.se/video/abc123?modalId=vid1", ctx);
        CHECK_EQ(strf(info, "title"), "SVT Title");
        CHECK_EQ(strf(info, "series"), "Series");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://www.svtplay.se/series-slug", ctx);
        CHECK_EQ(strf(info, "title"), "Series");
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url("https://www.svt.se/nyheter/artikel", ctx);
        CHECK_EQ(strf(info, "title"), "Page Title");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group70");
}
