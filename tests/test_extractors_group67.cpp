// Tests for src/extractors_group67.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group67.hpp"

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
        if (has(url, "services.err.ee"))
            return R(R"({"data":{"mainContent":{"heading":"Show","subHeading":"Ep1","lead":"<p>Desc</p>","created":1700000000,"updated":1700000100,"scheduleStart":1699990000,"year":2023,"type":"episode","rootContentId":111,"season":1,"episode":2,"id":222,"medias":[{"src":{"hls":"https://example.com/v.m3u8","file":"https://example.com/v.mp4"}}]}}})");
        if (has(url, "arhiiv.err.ee/api"))
            return R(R"({"media":{"src":{"hls":"https://example.com/v.m3u8"}},"info":{"title":"Arch","seriesTitle":"S","episode":"255","synopsis":"Desc","uploadDate":"2022-10-19T00:00:00Z","year":1970}})");
        if (has(url, "itv.com/hub/"))
            return R(R"(<html><head><meta property="og:title" content="ITV Title"><meta property="og:image" content="https://example.com/og.jpg"></head><body><div id="video" data-video-variants="{&quot;ios&quot;:[[&quot;aes&quot;,&quot;hls&quot;,&quot;outband-webvtt&quot;]]}" data-video-playlist="https://example.com/itv-playlist" data-video-hmac="abc" data-video-posterframe="https://example.com/p.jpg?w={width}"></div><div class="episode-info__synopsis">Synopsis</div></body></html>)");
        if (has(url, "itv-playlist"))
            return R(R"({"Playlist":{"Video":{"Base":"https://example.com/","Duration":"00:30:00","MediaFiles":[{"Href":"v.m3u8"}],"Subtitles":[{"Href":"https://example.com/en.vtt"}]}}})");
        if (has(url, "itv.com/news/"))
            return R(R"(<html><head><meta property="og:title" content="News"></head><body><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"article":{"body":{"content":[{"data":{"name":"Brightcove","id":"123","accountId":"acc","playerId":"pl"}},{"data":{"name":"Other","id":"9"}}]}}}}}</script></body></html>)");
        if (has(url, "media.cms.nova.cz/embed/"))
            return R(R"(<html><head><meta property="og:title" content="Nova Embed"><meta property="og:image" content="https://example.com/t.jpg"></head><body><script>player: {"lib":{"source":{"sources":[{"src":"https://example.com/v.m3u8","type":"application/x-mpegURL"}]}},"sourceInfo":{"duration":123}};</script></body></html>)");
        if (has(url, "api.nova.cz"))
            return R(R"({"mediafile":{"src":"https://example.com/v.mp4","meta":{"title":"Nova Title"}},"poster":"https://example.com/p.jpg"})");
        if (has(url, "nova.cz/"))
            return R(R"(<html><head><meta property="og:description" content="Desc"></head><body><script>media: '456',</script></body></html>)");
        if (has(url, "hot.vrs.sohu.com"))
            return R(R"({"play":1,"allot":"allot.example.com","data":{"norVid":789,"totalBlocks":1,"clipsURL":["https://example.com/clip.mp4"],"su":["su1"],"clipsBytes":[1000],"width":640,"height":360,"fps":25,"clipsDuration":[60],"subName":"Alt","coverImg":"https://example.com/c.jpg","tag":"a b"},"wm_data":{"wm_username":"up"}})");
        if (has(url, "allot.example.com"))
            return R(R"({"url":"https://example.com/final.mp4","nid":"n1"})");
        if (has(url, "tv.sohu.com/"))
            return R(R"(<html><head><meta property="og:title" content="Sohu Title"></head><body><script>var vid = "789";</script></body></html>)");
        if (has(url, "loom.com/graphql") && has(url, "GetVideoSSR"))
            return R(R"({"data":{"getVideo":{"__typename":"RegularUserVideo","name":"Loom Title","description":"Desc","owner":{"display_name":"Owner"},"createdAt":"2023-02-13T00:00:00Z","video_properties":{"duration":247,"width":1280,"height":720,"microphone_enabled":true}}}})");
        if (has(url, "loom.com/graphql") && has(url, "GetVideoSource"))
            return R(R"({"data":{"getVideo":{"nullableRawCdnUrl":{"url":"https://example.com/cdn.mp4"}}}})");
        if (has(url, "loom.com/graphql") && has(url, "FetchChapters"))
            return R(R"({"data":{"fetchVideoChapters":{"content":"0:00 Intro\n1:00 Main"}}})");
        if (has(url, "loom.com/graphql") && has(url, "FetchVideoTranscript"))
            return R(R"({"data":{"fetchVideoTranscript":{"source_url":"https://example.com/en.vtt"}}})");
        if (has(url, "raw-url"))
            return R(R"({"url":"https://example.com/raw.mp4"})");
        if (has(url, "transcoded-url"))
            return R(R"({"url":"https://example.com/trans.mp4"})");
        if (has(url, "loom.com/v1/folders/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"))
            return R(R"({"folder":{"name":"Folder"},"videos":[{"id":"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb","name":"V1"}],"folders":[]})");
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
        auto info = extract_url("https://jupiter.err.ee/1211107/slug", ctx);
        CHECK_EQ(strf(info, "title"), "Show");
        CHECK_EQ(strf(info, "series_id"), "111");
        CHECK(arr_size(info, "formats") >= 2);
    }
    {
        auto info = extract_url("https://arhiiv.err.ee/video/kontsertpalad", ctx);
        CHECK_EQ(strf(info, "title"), "Arch");
        CHECK_EQ(strf(info, "episode_id"), "255");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://www.itv.com/hub/show/abc123", ctx);
        CHECK_EQ(strf(info, "title"), "ITV Title");
        CHECK_EQ(strf(info, "description"), "Synopsis");
        CHECK(arr_size(info, "formats") >= 1);
        CHECK(arr_size(info, "thumbnails") >= 2);
    }
    {
        auto info = extract_url("https://www.itv.com/news/story-1", ctx);
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://media.cms.nova.cz/embed/abc", ctx);
        CHECK_EQ(strf(info, "title"), "Nova Embed");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://tv.nova.cz/porady/show/episode1", ctx);
        CHECK_EQ(strf(info, "id"), "456");
        CHECK_EQ(strf(info, "title"), "Nova Title");
    }
    {
        auto info = extract_url("https://tv.sohu.com/20240101/n789.shtml", ctx);
        CHECK_EQ(strf(info, "title"), "Sohu Title");
        CHECK_EQ(strf(info, "uploader"), "up");
        CHECK(arr_size(info, "formats") >= 1);
        CHECK_EQ(arr_size(info, "tags"), 2);
    }
    {
        // base64url of "20240101/n789.shtml"
        auto info = extract_url("https://tv.sohu.com/v/MjAyNDAxMDEvbjc4OS5zaHRtbA.html", ctx);
        CHECK(has(strf(info, "url"), "tv.sohu.com/20240101/n789.shtml"));
    }
    {
        auto info = extract_url("https://www.loom.com/share/0123456789abcdef0123456789abcdef", ctx);
        CHECK_EQ(strf(info, "title"), "Loom Title");
        CHECK_EQ(strf(info, "uploader"), "Owner");
        CHECK(arr_size(info, "formats") >= 3);
        CHECK(arr_size(info, "chapters") >= 1);
    }
    {
        auto info = extract_url("https://www.loom.com/share/folder/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa", ctx);
        CHECK_EQ(strf(info, "title"), "Folder");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group67");
}
