// Group 50 extractor tests (fixture fetcher).
#include <iostream>
#include <string>

#include "extractors_group50.hpp"
#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8 = R"G50(#EXTM3U
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360
low.m3u8
)G50";
static bool contains(const std::string& s, const std::string& p) { return s.find(p) != std::string::npos; }
static std::string strf(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_string() ? f->as_string() : std::string("<null>");
}

int main() {
    const std::string m3u8 = kM3u8;
    WebpageFetcher fetch = [&](const FetchRequest& req) -> std::optional<FetchResult> { const std::string& u = req.url;
        if (contains(u, "app.egghead.io/api/v1/series/course1/lessons"))
            return FetchResult{R"JSON([{"http_url":"https://egghead.io/lessons/lesson1","id":1},{"http_url":"https://egghead.io/lessons/lesson2"}])JSON", u};
        if (contains(u, "app.egghead.io/api/v1/series/course1"))
            return FetchResult{R"JSON({"id":10,"title":"Course","description":"Desc"})JSON", u};
        if (contains(u, "app.egghead.io/api/v1/lessons/lesson1"))
            return FetchResult{R"JSON({"id":1,"title":"Lesson","summary":"Sum","thumb_nail":"https://example.com/t.jpg","published_at":"2024-01-02T03:04:05Z","duration":120,"plays_count":34,"tag_list":["a"],"series":{"title":"Series"},"media_urls":{"hls":"https://example.com/v.m3u8","mp4":"https://example.com/v.mp4"}})JSON", u};
        if (contains(u, "showroom-live.com/api/room/status"))
            return FetchResult{R"JSON({"started_at":1700000000,"is_live":true,"room_id":123})JSON", u};
        if (contains(u, "showroom-live.com/api/room/profile"))
            return FetchResult{R"JSON({"room_name":"Room","live_id":999,"follower_num":10,"is_official":true,"description":"Desc","genre_name":"Music","live_tags":[{"name":"tag1"}],"image_square":"https://example.com/i.jpg","view_num":100})JSON", u};
        if (contains(u, "showroom-live.com/api/live/streaming_url"))
            return FetchResult{R"JSON({"streaming_url_list":[{"type":"hls_all","url":"https://example.com/live.m3u8"}]})JSON", u};
        if (contains(u, "showroom-live.com/episode/watch"))
            return FetchResult{R"HTML(<div id="episode-data" data-episode='{"title":"Episode","description":"Desc","video_time":3600,"display_started_at":1700000000,"series":{"name":"Series","id":5}}'></div>)HTML", u};
        if (contains(u, "showroom-live.com/api/episode/streaming_url"))
            return FetchResult{R"JSON({"streaming_url_list":{"hls_all":{"hls_all":"https://example.com/vod.m3u8"}},"thumbnail_url":"https://example.com/thumb.jpg"})JSON", u};
        if (contains(u, "app.itpro.tv/course/course1"))
            return FetchResult{R"HTML(<script>{"passedToken":"aaa.bbb.ccc",}</script>)HTML", u};
        if (contains(u, "api.itpro.tv/api/urza/v3/consumer-web/course?"))
            return FetchResult{R"JSON({"course":{"name":"Course","url":"course1","description":"Desc","topics":[{"id":7,"title":"Chapter"}],"episodes":[{"url":"episode1","title":"Episode"}]}})JSON", u};
        if (contains(u, "api.itpro.tv/api/urza/v3/consumer-web/brand/"))
            return FetchResult{R"JSON({"episode":{"title":"Episode","description":"Desc","thumbnail":"https://example.com/t.jpg","jwVideo720Embed":"https://example.com/720.mp4","length":600,"topic":7,"enCaptionData":"WEBVTT"}})JSON", u};
        if (contains(u, "freetv.com/peliculas/movie1"))
            return FetchResult{R"HTML(<body class="x postid-123"></body>)HTML", u};
        if (contains(u, "freetv.com/series/series1"))
            return FetchResult{R"HTML(<h1 class="synopis">Series</h1><div class="synopis content"><p>Desc</p></div><select><option value="55">Season 1</option></select>)HTML", u};
        if (contains(u, "admin-ajax.php") && contains(u, "olyott_video_play"))
            return FetchResult{R"JSON({"data":{"displayMeta":{"contentID":123,"streamURLVideo":"https://example.com/movie.m3u8","title":"Movie","desc":"Desc"}}})JSON", u};
        if (contains(u, "admin-ajax.php") && contains(u, "olyott_get_dynamic_series_content"))
            return FetchResult{R"JSON({"data":{"1":[{"contentID":456,"streamURL":"https://example.com/ep.m3u8","fullTitle":"Episode","description":"Desc","thumbnail":"https://example.com/t.jpg","contentMeta":{"displayMeta":{"seriesID":1,"seasonID":55,"seasonNum":1,"episodeNum":2}}}]}})JSON", u};
        if (contains(u, "cineverse.com/watch/ABC123"))
            return FetchResult{R"HTML(<script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"idetails":{"url":"https://example.com/v.m3u8","title":"Title","duration":3600000,"cc_url_vtt":"https://example.com/cc.vtt","details":{"item_id":"ABC123","description":"Desc","cast":"A, B","season":1,"episode":2,"rating_code":"TV-PG","series_details":{"title":"Series"}}}}}}</script>)HTML", u};
        if (contains(u, "cineverse.com/details/XYZ789"))
            return FetchResult{R"HTML(<script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"itemDetailsData":{"title":"Series","item_id":"XYZ789"},"seasonEpisodes":[{"episodes":[{"item_id":"EP1","title":"Ep1"}]}]}}}</script>)HTML", u};
        if (contains(u, ".m3u8")) return FetchResult{m3u8, u};
        return std::nullopt;
    };
    std::vector<std::shared_ptr<InfoExtractor>> group;
    register_group50_extractors(group);
    auto ctx = make_context(fetch);
    auto get = [&](const std::string& key) {
        for (auto& ie : group)
            if (ie->ie_key() == key) return ie;
        return std::shared_ptr<InfoExtractor>();
    };
    auto extract = [&](const std::string& key, const std::string& u) {
        return get(key)->real_extract(u, ctx);
    };

    Value course = extract("EggheadCourse", "https://egghead.io/courses/course1");
    CHECK_EQ(strf(course, "_type"), std::string("playlist"));
    CHECK_EQ(strf(course, "title"), std::string("Course"));
    Value lesson = extract("EggheadLesson", "https://egghead.io/lessons/lesson1");
    CHECK_EQ(strf(lesson, "title"), std::string("Lesson"));
    CHECK_EQ(strf(lesson, "series"), std::string("Series"));

    Value live = extract("ShowRoomLive", "https://www.showroom-live.com/r/room1");
    CHECK_EQ(strf(live, "title"), std::string("Room"));
    CHECK_EQ(strf(live, "id"), std::string("999"));
    Value vod = extract("ShowRoomVod", "https://www.showroom-live.com/episode/watch?id=123");
    CHECK_EQ(strf(vod, "title"), std::string("Episode"));
    CHECK_EQ(strf(vod, "series"), std::string("Series"));

    Value itpro = extract("ITProTV", "https://app.itpro.tv/course/course1/episode1");
    CHECK_EQ(strf(itpro, "title"), std::string("Episode"));
    CHECK_EQ(strf(itpro, "chapter"), std::string("Chapter"));
    Value itpro_course = extract("ITProTVCourse", "https://app.itpro.tv/course/course1");
    CHECK_EQ(strf(itpro_course, "_type"), std::string("playlist"));
    CHECK_EQ(strf(itpro_course, "title"), std::string("Course"));

    Value movie = extract("FreeTvMovies", "https://www.freetv.com/peliculas/movie1");
    CHECK_EQ(strf(movie, "id"), std::string("123"));
    CHECK_EQ(strf(movie, "title"), std::string("Movie"));
    Value series = extract("FreeTv", "https://www.freetv.com/series/series1");
    CHECK_EQ(strf(series, "_type"), std::string("playlist"));
    CHECK_EQ(strf(series, "title"), std::string("Series"));

    Value cine = extract("Cineverse", "https://www.cineverse.com/watch/ABC123");
    CHECK_EQ(strf(cine, "title"), std::string("Title"));
    CHECK_EQ(strf(cine, "series"), std::string("Series"));
    Value details = extract("CineverseDetails", "https://www.cineverse.com/details/XYZ789");
    CHECK_EQ(strf(details, "_type"), std::string("playlist"));
    CHECK_EQ(strf(details, "title"), std::string("Series"));

    return test_finish("extractors_group50");
}
