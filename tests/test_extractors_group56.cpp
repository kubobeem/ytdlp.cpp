// Tests for src/extractors_group56.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group56.hpp"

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
        if (has(url, "myspace.com/artist/video/"))
            return R(R"(<script>videoSwf":"https://example.com/player.swf"; context = {"video":{"title":"Video","description":"Desc","imageUrl":"https://example.com/t.jpg","artistName":"Artist","artistUsername":"artist","duration":60,"dateAdded":"2024-01-01T00:00:00Z","hlsStreamUrl":"https://example.com/v.m3u8","mp4StreamUrl":"https://example.com/v.mp4","width":640,"height":360}};</script>)");
        if (has(url, "myspace.com/artist/music/song/"))
            return R(R"(<html><head><meta property="og:title" content="Song"></head><body><button data-song-id="123" data-stream-url="" data-hls-stream-url="https://example.com/a.m3u8" data-http-stream-url="https://example.com/a.mp3" data-artist-name="Artist" data-artist-username="artist" data-duration="60"></button></body></html>)");
        if (has(url, "myspace.com/artist/music/album/"))
            return R(R"(<html><head><meta property="og:title" content="Album"><meta property="music:song" content="https://myspace.com/artist/music/song/x-123-1"></head></html>)");
        if (has(url, "api-dsa.17app.co/api/v1/clips/"))
            return R(R"({"userInfo":{"displayName":"Host"},"videoURL":"https://example.com/v.mp4","srcVideoURL":"https://example.com/src.mp4","likeCount":1,"viewCount":2,"imageURL":"https://example.com/t.jpg","duration":30,"caption":"Clip","createdAt":"2024-01-01"})");
        if (has(url, "/enter"))
            return R(R"({"message":"ok"})");
        if (has(url, "api-dsa.17app.co/api/v1/lives/"))
            return R(R"({"userInfo":{"displayName":"Host"},"rtmpUrls":[{"webHigh":"https://example.com/live.flv"}],"receivedLikeCount":1,"viewerCount":2,"coverPhoto":"https://example.com/t.jpg","caption":"Live","beginTime":1700000000})");
        if (has(url, "wap-api.17app.co"))
            return R(R"({"vodID":"v1","title":"VOD","vodURL":"https://example.com/v.m3u8","userInfo":{"displayName":"Host","roomID":123,"name":"chan","userID":"u1"},"likeCount":1,"viewCount":2,"imageURL":"https://example.com/t.jpg","duration":60,"description":"Desc","createdAt":1700000000})");
        if (has(url, "rtd.rt.com/series/show/") && has(url, "payload"))
            return R("");
        if (has(url, "rtd.rt.com/series/show/"))
            return R(R"(<a class="list-2__link" href="/series/show/episode1">x</a>)");
        if (has(url, "rtd.rt.com/films/"))
            return R(R"(<script type="application/ld+json">{"name":"Film","description":"Desc"}</script><script>'Med': [{"title":"Film","image":"https://example.com/t.jpg","sources":[{"file":"https://example.com/v.mp4"}]}]};</script>)");
        if (has(url, "rt.com/news/"))
            return R(R"(<html><head><meta property="og:title" content="News"></head><body>https://cdnv.rt.com/files/abc123.mp4</body></html>)");
        if (has(url, "ruptly.tv/en/videos/"))
            return R(R"(<html><head><meta property="og:title" content="Ruptly"></head><body>{"preview_url":"https://storage.ruptly.tv/video_projects/x.m3u8"}</body></html>)");
        if (has(url, "sovietscloset.com/_nuxt/static/123/video/"))
            return R(R"(__NUXT_JSONP__("/video/1", (function(a){return {data:[{stream:{bunnyId:"bunny1",game:{name:"Game"},subcategory:{name:"Cat"},number:2,date:"2024-01-01"}}]};}(0)))");
        if (has(url, "sovietscloset.com/_nuxt/static/123/payload.js"))
            return R(R"(__NUXT_JSONP__("/", (function(a){return {data:[{games:[{slug:"game",name:"Game",subcategories:[{slug:"misc",name:"Misc",streams:[{"id":1,"date":"2024-01-01"}]}]}]}]};}(0)))");
        if (has(url, "sovietscloset.com"))
            return R(R"(<script src="/_nuxt/static/123/app.js"></script>)");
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
            auto info = extract_url("https://myspace.com/artist/video/x/123", ctx);
            CHECK_EQ(strf(info, "title"), "Video");
            CHECK_EQ(arr_size(info, "formats"), 2);
        }
        {
            auto info =
                extract_url("https://myspace.com/artist/music/song/x-123-1", ctx);
            CHECK_EQ(strf(info, "title"), "Song");
            CHECK_EQ(strf(info, "uploader"), "Artist");
            CHECK_EQ(arr_size(info, "formats"), 2);
        }
        {
            auto info =
                extract_url("https://myspace.com/artist/music/album/x-123", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://17.live/profile/r/123/clip/abc", ctx);
            CHECK_EQ(strf(info, "title"), "Host");
            CHECK_EQ(arr_size(info, "formats"), 2);
        }
        {
            auto info = extract_url("https://17.live/live/123", ctx);
            CHECK_EQ(strf(info, "title"), "Host");
            CHECK_EQ(arr_size(info, "formats"), 1);
        }
        {
            auto info = extract_url("https://17.live/ja/vod/x/v1", ctx);
            CHECK_EQ(strf(info, "title"), "VOD");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://www.rt.com/news/12345", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://rtd.rt.com/films/film1", ctx);
            CHECK_EQ(strf(info, "title"), "Film");
            CHECK_EQ(arr_size(info, "formats"), 1);
        }
        {
            auto info = extract_url("https://rtd.rt.com/series/show/", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.ruptly.tv/en/videos/123-456", ctx);
            CHECK_EQ(strf(info, "title"), "Ruptly");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://sovietscloset.com/video/1", ctx);
            CHECK_EQ(strf(info, "ie_key"), "BunnyCdn");
            CHECK_EQ(strf(info, "title"), "Game - Cat #2");
        }
        {
            auto info = extract_url("https://sovietscloset.com/game", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "Game");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group56");
}
