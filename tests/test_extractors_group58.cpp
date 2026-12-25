// Tests for src/extractors_group58.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group58.hpp"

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
static const char* kUuid = "123e4567-e89b-12d3-a456-426614174000";
static const char* kPackage =
    R"({"id":"123e4567-e89b-12d3-a456-426614174000","title":"Lecture","seriestitle":"Series","series":"s1","creators":{"creator":"Creator"},"start":"2024-01-01T00:00:00Z","media":{"track":[{"url":"https://example.com/v.mp4","transport":"progressive","video":{"resolution":"640x360","framerate":30,"bitrate":800000,"encoder":{"type":"h264"}},"audio":{"bitrate":128000,"samplingrate":44100,"encoder":{"type":"aac"}}}]},"attachments":{"attachment":[{"url":"https://example.com/t.jpg"}]}})";

static ExtractContext ctx_for() {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        auto R = [&](const std::string& body) { return FetchResult{body, url}; };
        if (has(url, "search/episode.json?sid="))
            return R(std::string("{\"search-results\":{\"result\":[{\"mediapackage\":") +
                     kPackage + "}]}}");
        if (has(url, "search/episode.json?id="))
            return R(std::string("{\"search-results\":{\"result\":{\"mediapackage\":") +
                     kPackage + "}}}");
        if (has(url, "puhutv.com/api/slug/show-izle"))
            return R(R"({"data":{"id":123,"name":"Episode","title":{"name":"Show","description":"Desc","released_at":2024,"genres":[{"name":"Drama"}],"producer":{"name":"Producer"}},"season_id":1,"season_number":1,"episode_number":2,"created_at":"2024-01-01","content":{"watch_count":10,"duration_in_ms":60000,"images":{"wide":{"640x360":"example.com/t.jpg"}},"subtitles":[{"language":"English","url":"https://example.com/s.vtt"}]}}})");
        if (has(url, "puhutv.com/api/assets/123/videos"))
            return R(R"({"data":{"videos":[{"url":"https://example.com/v.mp4","video_format":"mp4","quality":720,"is_playlist":false}]}})");
        if (has(url, "puhutv.com/api/slug/show-detay"))
            return R(R"({"data":{"name":"Show","seasons":[{"id":1}]}})");
        if (has(url, "appservice.puhutv.com"))
            return R(R"({"data":{"episodes":[{"slug":"show-izle","id":123,"name":"Episode"}],"has_more":false}})");
        if (has(url, "api.chzzk.naver.com/service/v3/channels/"))
            return R(R"({"content":{"status":"OPEN","liveTitle":"Live","openDate":"2024-01-01 00:00:00","concurrentUserCount":10,"accumulateCount":100,"channel":{"channelName":"Chan","channelId":"c1","verifiedMark":true},"livePlaybackJson":"{\"media\":[{\"mediaId\":\"HLS\",\"path\":\"https://example.com/live.m3u8\"}],\"thumbnail\":{\"snapshotThumbnailTemplate\":\"https://example.com/{type}.jpg\",\"types\":[\"640\"]}}"}})");
        if (has(url, "api.chzzk.naver.com/service/v3/videos/"))
            return R(R"({"content":{"vodStatus":"DONE","liveRewindPlaybackJson":"{\"media\":[{\"path\":\"https://example.com/v.m3u8\"}]}","videoTitle":"Video","thumbnailImageUrl":"https://example.com/t.jpg","publishDateAt":1700000000000,"readCount":10,"duration":60,"channel":{"channelName":"Chan","channelId":"c1","verifiedMark":false}}})");
        if (has(url, "core.subsplash.com/media/v1/media-series"))
            return R(R"({"_embedded":{"media-series":[{"id":"s1","title":"Series","media_items_count":1}]}})");
        if (has(url, "core.subsplash.com/media/v1/media-items"))
            return R(R"({"_embedded":{"media-items":[{"short_code":"abc","title":"Video","summary_text":"Desc","date":"2024-01-01T00:00:00Z","_embedded":{"images":[{"_links":{"related":{"href":"https://example.com/t.jpg"}}}],"video":{"duration":60000,"_embedded":{"playlists":[{"_links":{"related":{"href":"https://example.com/v.m3u8"}}}],"video-outputs":[{"height":720,"width":1280,"file_size":1000,"_links":{"related":{"href":"https://example.com/v.mp4"}}}]}}}}]}})");
        if (has(url, "subsplash.com"))
            return R(R"(<script id="shoebox-tokens">{"apiToken":"token123"}</script>)");
        if (has(url, "app.lecturio.com/api/en/latest/html5/lecture/"))
            return R(R"({"title":" Lecture ","productId":"x_123","content":{"media":[{"file":"https://example.com/v.mp4","label":"720p (HD) ","fileSize":1000}]},"captions":[{"url":"https://example.com/en_sub.vtt","languageCode":"English"}]})");
        if (has(url, "app.lecturio.com/api/en/latest/html5/course/content/"))
            return R(R"({"title":"Course","description":"<p>Desc</p>","lectures":[{"id":123,"url":"/x/lecture.lecture"}]})");
        if (has(url, "lecturio.de/course/x.kurs"))
            return R(R"(<html><body><h1>Course</h1><table><tr><td data-lecture-id="123"><a href="/course/lecture.vortrag">x</a></td></tr></table></body></html>)");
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
            auto info = extract_url(
                std::string("https://opencast.informatik.kit.edu/paella7/ui/"
                            "watch.html?id=") +
                    kUuid,
                ctx);
            CHECK_EQ(strf(info, "title"), "Lecture");
            CHECK_EQ(arr_size(info, "formats"), 1);
        }
        {
            auto info = extract_url(
                std::string("https://opencast.informatik.kit.edu/engage/ui/"
                            "index.html?epFrom=") +
                    kUuid,
                ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "Series");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.puhutv.com/show-izle", ctx);
            CHECK_EQ(strf(info, "title"), "Episode");
            CHECK_EQ(arr_size(info, "formats"), 1);
            CHECK_EQ(arr_size(info, "thumbnails"), 1);
        }
        {
            auto info = extract_url("https://www.puhutv.com/show-detay", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://chzzk.naver.com/live/abc123", ctx);
            CHECK_EQ(strf(info, "title"), "Live");
            CHECK_EQ(strf(info, "channel"), "Chan");
            CHECK(arr_size(info, "formats") >= 1);
            CHECK_EQ(arr_size(info, "thumbnails"), 1);
        }
        {
            auto info = extract_url("https://chzzk.naver.com/video/123", ctx);
            CHECK_EQ(strf(info, "title"), "Video");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://www.subsplash.com/u/chan/media/d/abc",
                                    ctx);
            CHECK_EQ(strf(info, "title"), "Video");
            CHECK(arr_size(info, "formats") >= 2);
        }
        {
            auto info = extract_url(
                "https://www.subsplash.com/chan/media/ms/+abc", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "Series");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url(
                "https://app.lecturio.com/course/lecture.lecture", ctx);
            CHECK_EQ(strf(info, "id"), "123");
            CHECK_EQ(strf(info, "title"), "Lecture");
            CHECK_EQ(arr_size(info, "formats"), 1);
        }
        {
            auto info = extract_url(
                "https://app.lecturio.com/x/course.course", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "Course");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.lecturio.de/course/x.kurs", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "Course");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group58");
}
