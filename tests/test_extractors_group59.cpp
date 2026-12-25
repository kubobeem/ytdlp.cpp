// Tests for src/extractors_group59.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group59.hpp"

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
        if (has(url, "api.nowness.com/api/post/getBySlug/"))
            return R(R"({"type":"video","media":[{"type":"video","content":"130020913","source":"vimeo"}]})");
        if (has(url, "api.nowness.com/api/post?PlaylistId="))
            return R(R"({"items":[{"type":"video","media":[{"type":"video","content":"abc","source":"youtube"}]}]})");
        if (has(url, "api.nowness.com/api/series/getBySlug/"))
            return R(R"({"id":60,"posts":[{"type":"video","media":[{"type":"video","content":"xyz","source":"youtube"}]}],"translations":[{"title":"60 Seconds","seoDescription":"Desc"}]})");
        if (has(url, "player.pia-live.jp/stream/"))
            return R(R"(<html><head><title>Pia Title</title></head><script>var programCode = "prog1"; var articleCode = "art1";</script></html>)");
        if (has(url, "api.pia-live.jp/perf/player-tag-list/"))
            return R(R"({"data":{"movie_one_tag":"<iframe src=\"https://example.com/player\"></iframe>"}})");
        if (has(url, "globalcontent.corusappservices.com"))
            return R(R"([{"title":"Corus Title","description":"D","defaultThumbnailUrl":"https://example.com/t.jpg","availableDate":1700000000000,"sources":[{"file":"https://example.com/v.smil","type":"smil"}],"tracks":[{"file":"https://example.com/en.vtt"}],"metadata":{"duration":60,"seasonNumber":1,"episodeNumber":2},"show":"Show"}])");
        if (has(url, ".smil"))
            return R(R"(<smil><body><video src="https://example.com/v.mp4"/></body></smil>)");
        if (has(url, "api.gamedev.tv/api/courses/my/"))
            return R(R"({"data":{"title":"Course","tags":[{"name":"unity"}],"categories":[{"title":"Dev"}],"created_at":"2024-01-01T00:00:00Z","sections":[{"id":1,"title":"Intro","order":1,"lectures":[{"id":10,"title":"Lecture","order":1,"description":"<p>Desc</p>","video":{"guid":"guid1","title":"Video","playListUrl":"https://example.com/v.m3u8","duration_in_sec":120,"thumbnailUrl":"https://example.com/t.jpg"}}]}]}})");
        if (has(url, "store.steampowered.com/app/"))
            return R(R"(<div class="gamehighlight_desktopcarousel" data-props="{&quot;appName&quot;:&quot;Game&quot;,&quot;trailers&quot;:[{&quot;id&quot;:5,&quot;poster&quot;:&quot;https://example.com/t.jpg&quot;,&quot;hlsManifest&quot;:&quot;https://example.com/v.m3u8&quot;}]}"></div>)");
        if (has(url, "steamcommunity.com/sharedfiles/"))
            return R(R"(<script>var rgMovieFlashvars = {"0":{"YOUTUBE_VIDEO_ID":"yt123"}};</script>)");
        if (has(url, "steamcommunity.com/broadcast/watch/"))
            return R("<html><head><title>Live Title</title></head></html>");
        if (has(url, "getbroadcastmpd"))
            return R(R"({"hls_url":"https://example.com/live.m3u8","num_view":42})");
        if (has(url, "ajaxresolveusers"))
            return R(R"([{"persona_name":"Streamer","accountid":123}])");
        if (has(url, "videoservice.swm.digital/playback"))
            return R(R"({"media":{"name":"Raw","sources":[{"src":"https://example.com/v.mp4"}]}})");
        if (has(url, "component-cdn.swm.digital/content/"))
            return R(R"({"items":[{"componentData":{"componentType":"infoPanel"},"title":"S7 E3 - Wind Surf","shortSynopsis":"Desc","seriesLogo":{"name":"Mighty Ships"}}]})");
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
            auto info = extract_url("https://www.nowness.com/story/candor", ctx);
            CHECK_EQ(strf(info, "url"), "http://vimeo.com/130020913");
            CHECK_EQ(strf(info, "ie_key"), "Vimeo");
        }
        {
            auto info = extract_url("https://www.nowness.com/playlist/3286/x", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.nowness.com/series/60-seconds", ctx);
            CHECK_EQ(strf(info, "title"), "60 Seconds");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://player.pia-live.jp/stream/abc-123", ctx);
            CHECK_EQ(strf(info, "url"), "https://example.com/player");
            CHECK_EQ(strf(info, "title"), "Pia Title");
        }
        {
            auto info = extract_url(
                "https://www.globaltv.com/shows/x/video/123456789012/", ctx);
            CHECK_EQ(strf(info, "title"), "Corus Title");
            CHECK_EQ(strf(info, "series"), "Show");
        }
        {
            auto info = extract_url("https://www.gamedev.tv/dashboard/courses/1", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.gamedev.tv/dashboard/courses/1/10", ctx);
            CHECK_EQ(strf(info, "id"), "guid1");
            CHECK_EQ(strf(info, "title"), "Lecture");
        }
        {
            auto info = extract_url("https://store.steampowered.com/app/123/Game/", ctx);
            CHECK_EQ(strf(info, "title"), "Game");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url(
                "https://steamcommunity.com/sharedfiles/filedetails/?id=123", ctx);
            CHECK_EQ(strf(info, "url"), "yt123");
            CHECK_EQ(strf(info, "ie_key"), "Youtube");
        }
        {
            auto info = extract_url("https://steamcommunity.com/broadcast/watch/123", ctx);
            CHECK_EQ(strf(info, "title"), "Live Title");
            CHECK_EQ(strf(info, "uploader"), "Streamer");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://7plus.com.au/MTYS?episode-id=MTYS7-003", ctx);
            CHECK_EQ(strf(info, "title"), "S7 E3 - Wind Surf");
            CHECK_EQ(strf(info, "series"), "Mighty Ships");
            CHECK_EQ(arr_size(info, "formats"), 1);
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group59");
}
