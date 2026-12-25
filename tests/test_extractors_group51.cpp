// Tests for src/extractors_group51.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group51.hpp"

#include <string>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8 = R"G51(#EXTM3U
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360
low.m3u8
)G51";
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
        auto R = [&](const char* body) { return FetchResult{body, url}; };
        if (has(url, "courses/api/enrollment/"))
            return R(R"({"content":{"content_description":{"title":"Course","id":1},"learning_modules":[{"id":2,"title":"Module","activities":[{"id":3,"type":"Video Activity","title":"Lesson"}]}]}})");
        if (has(url, "courses/api/catalog/3/launch"))
            return R(R"({"url":"https://player.vimeo.com/video/12345"})");
        if (has(url, "courses/api/catalog/browse/course/"))
            return R(R"({"id":10,"title":"Course","short_description":"Desc","content_item":{"id":11,"learning_modules":[{"activities":[{"id":3}]}]}})");
        if (has(url, "courses/api/catalog/10/enrollment"))
            return R(R"({"id":20})");
        if (has(url, "events.rainfocus.com/api/session"))
            return R(R"({"items":[{"eventName":"Event","title":"Session","abstract":"<p>Desc</p>","participants":[{"fullName":"Presenter"}],"videos":[{"url":"999"}],"times":[{"length":30,"room":"Room"}]}]})");
        if (has(url, "events.rainfocus.com/api/search"))
            return R(R"({"sectionList":[{"items":[{"eventName":"Event","title":"Session","videos":[{"url":"999"}]}],"size":50,"total":1}]})");
        if (has(url, "feeds.rasset.ie"))
            return R(R"({"shows":[{"title":"Show","description":"Desc","thumbnail":"https://example.com/t.jpg","duration":3600000,"published":"2024-01-01T10:00:00Z","media:group":[{"hls_server":"https://example.com/","hls_url":"v.m3u8"}]}]})");
        if (has(url, "rte.ie/rteavgen"))
            return R(R"({"shows":[]})");
        if (has(url, "odkmedia.io/odx/api/v3/playback/"))
            return R(R"({"result":{"sources":[{"url":"https://example.com/v_720p.m3u8"}],"text_tracks":[{"url":"https://example.com/en.vtt","language":"en","codec":"vtt","label":"English"}],"episode":{"kind":"series","title":"Ep1","number":1,"program":{"title":"Program","id":5},"images":{"thumbnail":"https://example.com/t.jpg"},"release_date":"2024-01-02"},"duration":3600000,"age_rating":{"name":"R18"}}})");
        if (has(url, "odkmedia.io/odx/api/v3/program/"))
            return R(R"({"result":{"results":[{"id":123,"title":"Ep1"}]}})");
        if (has(url, "filmon.com/api/vod/movie"))
            return R(R"({"response":{"title":"Movie","description":" Desc ","type_id":0,"streams":{"high":{"url":"https://example.com/high.m3u8","quality":"high"}},"poster":{"url":"https://example.com/poster.jpg","width":100,"height":150,"thumbs":{}}}})");
        if (has(url, "filmon.com/api-v2/channel/"))
            return R(R"({"data":{"id":2894,"alias":"channel","title":"Channel","description":"Desc","is_vod":false,"is_vox":false,"streams":[{"url":"https://example.com/live.m3u8","quality":"high"}]}})");
        if (has(url, ".m3u8")) return R(kM3u8);
        return std::nullopt;
    };
    return make_context(fetch);
}

int main() {
    auto ctx = ctx_for();
    try {
        {
            auto info = extract_url(
                "https://app.cybrary.it/immersive/1/activity/3", ctx);
            CHECK_EQ(strf(info, "title"), "Lesson");
            CHECK_EQ(strf(info, "series"), "Course");
            CHECK(has(strf(info, "url"), "player.vimeo.com/video/12345"));
        }
        {
            auto info = extract_url(
                "https://app.cybrary.it/browse/course/course1", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "Course");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url(
                "https://ciscolive.cisco.com/global/on-demand-library.html#/session/abc",
                ctx);
            CHECK_EQ(strf(info, "title"), "Session");
            CHECK_EQ(strf(info, "ie_key"), "BrightcoveNew");
        }
        {
            auto info = extract_url(
                "https://ciscolive.cisco.com/global/on-demand-library.html?search=1",
                ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url(
                "https://www.rte.ie/player/ie/show/show-name/12345", ctx);
            CHECK_EQ(strf(info, "title"), "Show");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url(
                "https://www.rte.ie/radio/utils/radioplayer/rteradioweb.html#!rii=b1_12345_",
                ctx);
            CHECK_EQ(strf(info, "title"), "Show");
        }
        {
            auto info = extract_url(
                "https://www.ondemandkorea.com/player/vod/program?contentId=123",
                ctx);
            CHECK_EQ(strf(info, "title"), "Program: Ep1");
            CHECK_EQ(strf(info, "series"), "Program");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url(
                "https://www.ondemandkorea.com/player/vod/program", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.filmon.com/vod/view/123", ctx);
            CHECK_EQ(strf(info, "title"), "Movie");
            CHECK_EQ(arr_size(info, "formats"), 1);
        }
        {
            auto info = extract_url("https://www.filmon.com/tv/channel", ctx);
            CHECK_EQ(strf(info, "title"), "Channel");
            CHECK_EQ(arr_size(info, "thumbnails"), 3);
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group51");
}
