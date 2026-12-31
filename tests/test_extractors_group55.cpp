// Tests for src/extractors_group55.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group55.hpp"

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
static const char* kEpisode =
    R"({"id":"b6dc49a2-9404-4853-9aa9-9cfc097be876","slug":"ep1","title":" Episode ","audio_file":{"url":"https://example.com/a.mp3","size":123},"season":{"number":1,"href":"https://api.simplecast.com/seasons/e23df0da-bae4-4531-8bbf-71364a88dc13"},"episode_url":"https://pod.simplecast.com/episodes/ep1","podcast":{"title":"Pod"},"image_url":"https://example.com/t.jpg","number":1,"description":" Desc ","published_at":"2020-02-06T00:00:00Z","duration":60})";

static ExtractContext ctx_for() {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        auto R = [&](const std::string& body) { return FetchResult{body, url}; };
        if (has(url, "api.simplecast.com/episodes/")) return R(kEpisode);
        if (has(url, "api.simplecast.com/episodes/search")) return R(kEpisode);
        if (has(url, "api.simplecast.com/sites/search"))
            return R(R"({"podcast":{"id":"p1","title":"Pod"}})");
        if (has(url, "api.simplecast.com/podcasts/p1/episodes"))
            return R(std::string("{\"collection\":[") + kEpisode + "]}");
        if (has(url, "peekvids.com/v-alt/") || has(url, "playvids.com/v-alt/"))
            return R(R"({"data-src720":"https://example.com/v720.mp4","data-src360":"https://example.com/v360.mp4"})");
        if (has(url, "peekvids.com") || has(url, "playvids.com"))
            return R(R"(<html><head><meta property="og:image" content="https://example.com/og.jpg"></head><body><h1>Title, extra</h1><video data-id="vid1"></video><div class="detail-video-block">Description text <ul><li><span>Categories:</span> cat1 cat2</li><li><span>Tags:</span> tag1</li></ul></div><a>Uploaded by uploader1"</a></body></html>)");
        if (has(url, "platzi.com/clases/course/123-lecture"))
            return R(R"(<script>client_data = {"initialState":{"material":{"description":{"title":"Lecture","content":"PGRpdj5EZXNjPC9kaXY+"},"duration":10,"videos":{"s1":{"hls":"https://example.com/v.m3u8"}}}}};</script>)");
        if (has(url, "platzi.com/clases/course-name"))
            return R(R"(<script>data = {"initialProps":{"course":{"id":7,"name":"Course"},"concepts":[{"id":1,"title":"Chapter","materials":[{"material_type":"video","url":"/clases/course/123-lecture","name":"Lecture","id":123}]}]}};</script>)");
        if (has(url, "api.mave.digital/v1/website/chan/episodes/1"))
            return R(R"({"code":1,"id":"e1","audio":"audio.mp3","title":"Episode","description":"<p>Desc</p>","image":"img.jpg","duration":60,"season":1,"number":1,"listenings":10,"reactions":[{"type":"like","count":3}],"is_explicit":false,"publish_date":"2024-01-01T00:00:00Z"})");
        if (has(url, "api.mave.digital/v1/website/chan/episodes"))
            return R(R"({"episodes":[{"code":1,"id":"e1","audio":"audio.mp3","title":"Episode"}]})");
        if (has(url, "api.mave.digital/v1/website/chan/"))
            return R(R"({"podcast":{"id":"c1","title":"Channel","description":"About","author":"Author","episodes_count":1}})");
        if (has(url, "hungama.com/index.php"))
            return R(R"({"stream_url":"https://example.com/v.m3u8","sub_title":"https://example.com/s.vtt"})");
        if (has(url, "cpage.api.hungama.com") && has(url, "/movie/"))
            return R(R"({"data":{"head":{"data":{"title":"Movie","duration":120,"releasedate":"2024-01-01","image":"https://example.com/t.jpg","misc":{"description":"Desc","playcount":10,"keywords":["a"]}}}}})");
        if (has(url, "cpage.api.hungama.com"))
            return R(R"({"data":{"body":{"rows":[{"data":{"misc":{"share":"https://www.hungama.com/song/x/123"}}}]}}})");
        if (has(url, "hungama.com/audio-player-data/"))
            return R(R"([{"song_name":"Song","singer_name":"Artist","file":"https://example.com/media","img_src":"https://example.com/t.jpg","album_name":"Album","date":2024}])");
        if (has(url, "example.com/media"))
            return R(R"({"response":{"media_url":"https://example.com/a.mp3","type":"mp3"}})");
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
                "https://player.simplecast.com/b6dc49a2-9404-4853-9aa9-9cfc097be876",
                ctx);
            CHECK_EQ(strf(info, "title"), "Episode");
            CHECK_EQ(strf(info, "series"), "Pod");
            CHECK_EQ(strf(info, "season_id"),
                     "e23df0da-bae4-4531-8bbf-71364a88dc13");
        }
        {
            auto info = extract_url("https://pod.simplecast.com/episodes/ep1", ctx);
            CHECK_EQ(strf(info, "title"), "Episode");
        }
        {
            auto info = extract_url("https://pod.simplecast.com/", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "Pod");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.peekvids.com/a/b/vid1", ctx);
            CHECK_EQ(strf(info, "id"), "vid1");
            CHECK_EQ(arr_size(info, "formats"), 2);
            CHECK_EQ(arr_size(info, "categories"), 2);
        }
        {
            auto info = extract_url("https://www.playvids.com/embed/vid1", ctx);
            CHECK_EQ(strf(info, "id"), "vid1");
            CHECK_EQ(arr_size(info, "formats"), 2);
        }
        {
            auto info = extract_url(
                "https://platzi.com/clases/course/123-lecture", ctx);
            CHECK_EQ(strf(info, "title"), "Lecture");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://platzi.com/clases/course-name", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "Course");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://chan.mave.digital/ep-1", ctx);
            CHECK_EQ(strf(info, "title"), "Episode");
            CHECK_EQ(strf(info, "channel"), "Channel");
            CHECK(has(strf(info, "url"), "store.cloud.mts.ru/mave/audio.mp3"));
        }
        {
            auto info = extract_url("https://chan.mave.digital/", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.hungama.com/movie/x/123", ctx);
            CHECK_EQ(strf(info, "title"), "Movie");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://www.hungama.com/song/x/123", ctx);
            CHECK_EQ(strf(info, "title"), "Artist - Song");
            CHECK_EQ(arr_size(info, "formats"), 1);
        }
        {
            auto info = extract_url("https://www.hungama.com/album/x/123", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            // Upstream negative-lookahead host/path guards.
            std::vector<std::shared_ptr<InfoExtractor>> ies;
            register_group55_extractors(ies);
            auto suitable = [&](const char* key, const std::string& url) {
                for (const auto& ie : ies)
                    if (ie->ie_key() == key) return ie->suitable(url);
                return false;
            };
            CHECK(suitable("simplecast:podcast",
                           "https://pod.simplecast.com/"));
            CHECK(!suitable("simplecast:podcast",
                            "https://feeds.simplecast.com/abc"));
            CHECK(!suitable("simplecast:podcast",
                            "https://api.simplecast.com/podcasts/x"));
            CHECK(!suitable("simplecast:podcast",
                            "https://pod.simplecast.com/episodes/ep1"));
            CHECK(suitable("simplecast:episode",
                           "https://pod.simplecast.com/episodes/ep1"));
            CHECK(!suitable("simplecast:episode",
                            "https://api.simplecast.com/episodes/ep1"));
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group55");
}
