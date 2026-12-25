// Tests for src/extractors_group60.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group60.hpp"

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
static const char* kStreaks =
    R"({"id":"sid1","type":"file","name":"Streaks Title","description":"Desc","duration":60,"sources":[{"src":"https://example.com/v.m3u8","type":"application/x-mpegURL"}],"tracks":[{"kind":"subtitles","src":"https://example.com/ja.vtt","srclang":"ja"}]})";

static ExtractContext ctx_for() {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        auto R = [&](const std::string& body) { return FetchResult{body, url}; };
        if (has(url, "playback.api.streaks.jp")) return R(kStreaks);
        if (has(url, "cu.tbs.co.jp/episode/"))
            return R(R"(<script>window.app = {"falcorCache":{"catalog":{"episode":{"123_1":{"value":{"title":[{"value":"Episode Title","is_phonetic":false}],"content_id":"c1","genre":["Drama"],"tv_episode_info":{"duration":1800,"episode_number":3,"show_content_id":"show1"},"custom_data":{"program_name":"Show"}}}}}}}</script>)");
        if (has(url, "cu.tbs.co.jp/program/"))
            return R(R"(<script>window.app = {"falcorCache":{"catalog":{"program":{"456":{"false":{"value":{"custom_data":{"program_name":"Show","program_description":"Desc","seriesList":{"episodeCode":["123_1"]}},"tv_episode_info":{"show_content_id":"show1"}}}}}}}}</script>)");
        if (has(url, "cu.tbs.co.jp/playlist/"))
            return R(R"(<script>window.app = {"falcorCache":{"playList":{"abc123":{"display_name":{"value":"Playlist"},"catalogs":{"value":[{"content_id":"123_1","content_type":"tv_episode"}]}}}}}</script>)");
        if (has(url, "cu.ntv.co.jp/"))
            return R(R"(<script>window.app = {"falcorCache":{"catalog":{"episode":{"ep1":{"value":{"content_id":"c9","title":[{"value":"NTV Title","is_phonetic":false}],"streaks_data":{"mediaid":"m1"},"custom_data":{"program_detail":"Desc","episode_title":"Ep","network_name":"NTV"}}}}}}}</script>)");
        if (has(url, "videos.sproutvideo.com/embed/"))
            return R("<script>var dat = 'eyJ2aWRlb1VpZCI6ICJhYmMxMjMiLCAidGl0bGUiOiAiU3Byb3V0IFRpdGxlIiwgImR1cmF0aW9uIjogNjAsICJwb3N0ZXJmcmFtZV91cmwiOiAiaHR0cHM6Ly9leGFtcGxlLmNvbS90LmpwZyIsICJobHMiOiB0cnVlLCAiYmFzZSI6ICJjZG4iLCAiczNfdXNlcl9oYXNoIjogInUiLCAiczNfdmlkZW9faGFzaCI6ICJ2IiwgInNpZ25hdHVyZXMiOiB7Im0iOiB7IkNsb3VkRnJvbnQtUG9saWN5IjogInAifSwgInQiOiB7fSwgImsiOiB7fX0sICJzZXNzaW9uSUQiOiAic2VzcyIsICJkb3dubG9hZHMiOiB7ImhkIjogImh0dHBzOi8vZXhhbXBsZS5jb20vaGQubXA0In0sICJzdWJ0aXRsZURhdGEiOiBbeyJzcmMiOiAiaHR0cHM6Ly9leGFtcGxlLmNvbS9lbi52dHQiLCAic3JjbGFuZyI6ICJlbiJ9XX0=';</script>");
        if (has(url, ".vids.io/videos/"))
            return R(R"(<iframe src="//videos.sproutvideo.com/embed/abc123/def456"></iframe>)");
        if (has(url, "americastestkitchen.com/api/v6/episodes/"))
            return R(R"({"number":3,"season":7,"title":"Episode","show":{"title":"ATK"},"video":{"zypeId":"z1","description":"<p>Desc</p>","publishDate":"2024-01-01"}})");
        if (has(url, "americastestkitchen.com/episodes/season-1"))
            return R(R"(<a href="/episode/123-title"><h3>Ep Title</h3></a>)");
        if (has(url, "api.onepeloton.com/api/ride/"))
            return R(R"({"ride":{"title":"Ride","description":"Desc","image_url":"https://example.com/t.jpg","instructor":{"name":"Alex"},"original_air_time":1700000000,"length":1800,"fitness_discipline_display_name":"Cycling","equipment_tags":[{"name":"Bike"}],"captions":["en-US"],"vod_stream_url":"https://example.com/v.m3u8"},"segments":{"segment_list":[{"start_time_offset":0,"length":60,"name":"Warmup"}]}})");
        if (has(url, "api.onepeloton.com/api/subscription/stream"))
            return R(R"({"token":"tok"})");
        if (has(url, "api.onepeloton.com/api/peloton/"))
            return R(R"({"ride_id":"abc123","is_live":false,"status":"ENDED"})");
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
                "https://players.streaks.jp/proj/0123456789abcdef/index.html?m=ref:media1",
                ctx);
            CHECK_EQ(strf(info, "title"), "Streaks Title");
            CHECK_EQ(strf(info, "live_status"), "not_live");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url("https://cu.tbs.co.jp/episode/123_1", ctx);
            CHECK_EQ(strf(info, "id"), "123_1");
            CHECK_EQ(strf(info, "title"), "Episode Title");
            CHECK_EQ(strf(info, "series"), "Show");
        }
        {
            auto info = extract_url("https://cu.tbs.co.jp/program/456", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "Show");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://cu.tbs.co.jp/playlist/abc123", ctx);
            CHECK_EQ(strf(info, "title"), "Playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://cu.ntv.co.jp/ep1", ctx);
            CHECK_EQ(strf(info, "id"), "c9");
            CHECK_EQ(strf(info, "title"), "NTV Title");
            CHECK_EQ(strf(info, "uploader"), "NTV");
        }
        {
            auto info = extract_url(
                "https://videos.sproutvideo.com/embed/abc123/def456", ctx);
            CHECK_EQ(strf(info, "title"), "Sprout Title");
            CHECK(arr_size(info, "formats") >= 2);
        }
        {
            auto info = extract_url("https://x.vids.io/videos/abc123/my-video", ctx);
            CHECK_EQ(strf(info, "ie_key"), "SproutVideo");
            CHECK(has(strf(info, "url"), "sproutvideo.com/embed/abc123"));
        }
        {
            auto info = extract_url(
                "https://www.americastestkitchen.com/episode/123", ctx);
            CHECK_EQ(strf(info, "ie_key"), "Zype");
            CHECK_EQ(strf(info, "series"), "ATK");
        }
        {
            auto info = extract_url(
                "https://www.americastestkitchen.com/episodes/season-1", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url(
                "https://members.onepeloton.com/classes/player/abc123", ctx);
            CHECK_EQ(strf(info, "title"), "Ride");
            CHECK_EQ(strf(info, "creator"), "Alex");
            CHECK_EQ(arr_size(info, "chapters"), 1);
        }
        {
            auto info = extract_url(
                "https://members.onepeloton.com/player/live/abc123", ctx);
            CHECK(has(strf(info, "url"), "classes/player/abc123"));
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group60");
}
