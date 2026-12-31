// Tests for src/extractors_group54.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group54.hpp"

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
        if (has(url, "mx3.ch/t/abc.json") || has(url, "neo.mx3.ch/t/abc.json") ||
            has(url, "volksmusik.mx3.ch/t/abc.json"))
            return R(R"({"title":"Track","performer_name":"Artist","artist":"AlbumArtist","composer_name":"Composer","picture_url":"https://example.com/t.jpg"})");
        if (has(url, "/tracks/abc/player_asset") && !has(url, "quality"))
            return R("audio");
        if (has(url, "/tracks/abc/"))
            return std::nullopt;
        if (has(url, "mx3.ch/t/abc"))
            return R(R"(<html><body><div class="single-band-genre">Rock</div><div class="single-more-info"><dl><dt>Year of creation</dt><dd>2020</dd><dt>Description</dt><dd>Desc</dd><dt>Tag</dt><dd>a, b</dd></dl></div></body></html>)");
        if (has(url, "minds.com/api/v1/entities/entity/"))
            return R(R"({"entity":{"type":"object","subtype":"video"}})");
        if (has(url, "minds.com/api/v2/media/video/"))
            return R(R"({"sources":[{"label":"720p","size":720,"src":"https://example.com/v.mp4"}],"poster":"https://example.com/p.jpg","entity":{"title":"Video","description":"<p>Desc</p>","time_created":1700000000,"ownerObj":{"username":"user","name":" User "},"play:count":10,"tags":"tag1"}})");
        if (has(url, "minds.com/api/v1/channel/"))
            return R(R"({"channel":{"guid":"g1","name":"Channel","briefdescription":"About"}})");
        if (has(url, "minds.com/api/v1/groups/group/"))
            return R(R"({"group":{"guid":"g2","name":"Group","briefdescription":"About"}})");
        if (has(url, "minds.com/api/v2/feeds/container/"))
            return R(R"({"entities":[{"guid":"111"}],"load-next":null})");
        if (has(url, "rad.live/content/feature/") ||
            has(url, "rad.live/content/episode/"))
            return R(R"(<script type="application/json">{"props":{"pageProps":{"initialContentData":{"feature":{"title":"Feature","assets":{"videos":[{"url":"https://example.com/v.m3u8"}]},"structured_data":{"description":"Desc","image":{"contentUrl":"https://example.com/t.jpg"},"releasedEvent":{"startDate":"2024-01-01T00:00:00Z"}}},"episode":{"title":"Episode","number":2,"id":"e1","assets":{"videos":[{"url":"https://example.com/v.m3u8"}]},"structured_data":{}},"channels":[{"name":"Chan","lrn":"lrn:12core:media:content:channel:c1"}]}}}}</script>)");
        if (has(url, "rad.live/content/season/"))
            return R(R"(<script type="application/json">{"props":{"pageProps":{"initialContentData":{"season":{"title":"Season 1","number":1,"id":"s1","episodes":[{"structured_data":{"url":"https://rad.live/content/episode/e1"}}]},"series":{"title":"Series"}}}}}</script>)");
        if (has(url, "content.mhq.12core.net/graphql"))
            return R(R"({"data":{"channel":{"name":"Chan","features":[{"structured_data":{"url":"https://rad.live/content/feature/f1"}}]}}})");
        if (has(url, "likee.video/user/video/"))
            return R(R"(<script>window.data = {"video_url":"https://example.com/v_4.mp4","video_height":720,"video_width":1280,"msgText":"Title","share_desc":"Desc","video_count":10,"nick_name":"Nick","likeeId":"u1","coverUrl":"https://example.com/t.jpg","option_data":{"dur":15}};</script>)");
        if (has(url, "api.like-video.com")) {
            auto it = req.query.find("lastPostId");
            return R(it != req.query.end() && it->second == "p1"
                         ? R"({"data":{"videoList":[]}})"
                         : R"({"data":{"videoList":[{"postId":"p1"}]}})");
        }
        if (has(url, "likee.video/user"))
            return R(R"(<script>window.data = {"userinfo":{"uid":"u1","user_name":"User"}};</script>)");
        if (has(url, ".m3u8"))
            return R("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\nlow.m3u8\n");
        return std::nullopt;
    };
    return make_context(fetch);
}

int main() {
    auto ctx = ctx_for();
    try {
        for (const char* u : {"https://mx3.ch/t/abc", "https://neo.mx3.ch/t/abc",
                              "https://volksmusik.mx3.ch/t/abc"}) {
            auto info = extract_url(u, ctx);
            CHECK_EQ(strf(info, "title"), "Track");
            CHECK_EQ(strf(info, "artist"), "Artist");
            CHECK_EQ(arr_size(info, "formats"), 1);
            CHECK_EQ(arr_size(info, "tags"), 2);
        }
        {
            auto info = extract_url("https://www.minds.com/newsfeed/123", ctx);
            CHECK_EQ(strf(info, "title"), "Video");
            CHECK_EQ(strf(info, "uploader_id"), "user");
            CHECK_EQ(arr_size(info, "formats"), 1);
            CHECK_EQ(arr_size(info, "tags"), 1);
        }
        {
            auto info = extract_url("https://www.minds.com/channelname", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "Channel");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://www.minds.com/groups/profile/123", ctx);
            CHECK_EQ(strf(info, "title"), "Group");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url(
                "https://www.rad.live/content/feature/abc-123", ctx);
            CHECK_EQ(strf(info, "title"), "Feature");
            CHECK_EQ(strf(info, "channel_id"), "c1");
            CHECK(arr_size(info, "formats") >= 1);
        }
        {
            auto info = extract_url(
                "https://www.rad.live/content/episode/abc-123", ctx);
            CHECK_EQ(strf(info, "episode"), "Episode");
            CHECK_EQ(strf(info, "episode_id"), "e1");
        }
        {
            auto info = extract_url(
                "https://www.rad.live/content/season/abc-123", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url(
                "https://www.rad.live/content/channel/abc-123", ctx);
            CHECK_EQ(strf(info, "title"), "Chan");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            auto info = extract_url("https://likee.video/user/video/v1", ctx);
            CHECK_EQ(strf(info, "title"), "Title");
            CHECK_EQ(arr_size(info, "formats"), 2);
        }
        {
            auto info = extract_url("https://likee.video/user", ctx);
            CHECK_EQ(strf(info, "_type"), "playlist");
            CHECK_EQ(strf(info, "title"), "User");
            CHECK_EQ(arr_size(info, "entries"), 1);
        }
        {
            // SNS suitable() overrides vs upstream (worker2 audit):
            // lookahead / exclusion semantics, no network.
            auto ie_of = [](const char* key) -> InfoExtractor* {
                for (auto& e : all_extractors())
                    if (e->ie_key() == key) return e.get();
                return nullptr;
            };
            struct Case { const char* key; const char* url; bool want; };
            const Case cases[] = {
                {"minds:channel", "https://www.minds.com/api/v1/x", false},
                {"minds:channel", "https://www.minds.com/api", true},
                {"minds:channel", "https://www.minds.com/ottman", true},
                {"minds:channel", "https://www.minds.com/archive/view/1", false},
                {"VKUserVideos", "https://vk.com/video/@user?z=video1_2", false},
                {"VKUserVideos", "https://vk.com/video/@user?section=all", true},
                {"VKUserVideos", "https://vk.com/video/@user#x?z=video", true},
                {"VKUserVideos", "https://vkvideo.ru/playlist/-1_2?z=video", true},
                {"PinterestCollection", "https://www.pinterest.com/pin/123/", false},
                {"PinterestCollection", "https://www.pinterest.ca/user/board/", true},
                {"TwitchVideos", "https://www.twitch.tv/chan/videos?filter=clips", false},
                {"TwitchVideos", "https://www.twitch.tv/chan/videos", true},
                {"TwitchStream", "https://www.twitch.tv/chan/videos", false},
                {"TwitchStream", "https://www.twitch.tv/chan/clip/Slug", false},
                {"TwitchStream", "https://www.twitch.tv/chan", true},
                {"LinkedInLearningCourse", "https://www.linkedin.com/learning/course/video", false},
                {"LinkedInLearningCourse", "https://www.linkedin.com/learning/course", true},
            };
            for (const auto& c : cases) {
                InfoExtractor* ie = ie_of(c.key);
                CHECK(ie != nullptr);
                if (ie) CHECK_EQ(ie->suitable(c.url), c.want);
            }
        }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group54");
}
