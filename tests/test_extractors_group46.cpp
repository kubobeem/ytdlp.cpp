// Tests for src/extractors_group46.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group46.hpp"

#include <string>

#include "test_common.hpp"
#include "utils_errors.hpp"

using namespace ytdlp;

static const char* kM3u8 = R"G46(#EXTM3U
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720
high.m3u8
)G46";
static bool sw(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }
static bool has(const std::string& s, const std::string& p) {
    return s.find(p) != std::string::npos;
}
static std::string strf(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_string() ? f->as_string() : std::string("<null>");
}
static double numf(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_number() ? f->as_number() : -99999;
}
static int arr_size(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_array() ? static_cast<int>(f->as_array().size()) : -1;
}

static ExtractContext ctx_for() {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        auto R = [&](const char* body) { return FetchResult{body, url}; };
        if (has(url, ".m3u8")) return R(kM3u8);
        if (sw(url, "https://www.youtube.com/clip/emptyvid"))
            return R(R"(<html><script>var ytInitialData = {"currentVideoEndpoint":{"watchEndpoint":{"videoId":""}},"engagementPanels":[]};</script></html>)");
        if (sw(url, "https://www.youtube.com/clip/noloop"))
            return R(R"(<html><script>var ytInitialData = {"currentVideoEndpoint":{"watchEndpoint":{"videoId":"ScPX26pdQik"}},"other":{"loopCommand":{"startTimeMs":"1","endTimeMs":"2"}},"engagementPanels":[]};</script></html>)");
        if (sw(url, "https://www.youtube.com/clip/badtime"))
            return R(R"(<html><script>var ytInitialData = {"currentVideoEndpoint":{"watchEndpoint":{"videoId":"ScPX26pdQik"}},"engagementPanels":[{"engagementPanelSectionListRenderer":{"content":{"clipSectionRenderer":{"clipAttributionRenderer":{"loopCommand":{"startTimeMs":"abc"}}}}}}]};</script></html>)");
        if (sw(url, "https://www.youtube.com/clip/"))
            return R(R"(<html><script>var ytInitialData = {"currentVideoEndpoint":{"watchEndpoint":{"videoId":"ScPX26pdQik"}},"engagementPanels":[{"engagementPanelSectionListRenderer":{"content":{"clipSectionRenderer":{"clipAttributionRenderer":{"onTap":{"commandExecutorCommand":{"commands":[{"loopCommand":{"startTimeMs":"29000","endTimeMs":"39700"}}]}}}}}}}]};</script></html>)");
        if (sw(url, "https://app-front-api.eggs.mu/v1/musics/"))
            return R(R"({"musicId":"song1","musicTitle":"Song Title","musicDataPath":"https://cdn.example.com/song.mp3","artist":{"artistName":"artist1","displayName":"Artist Name","artistId":"a1"},"imageDataPath":"https://cdn.example.com/i.jpg","numberOfMusicPlays":100,"numberOfLikes":5,"numberOfComments":2,"composer":"Composer","tags":["rock"],"releaseDate":"2024-01-01T00:00:00Z"})");
        if (sw(url, "https://app-front-api.eggs.mu/v1/artists/artist1/musics"))
            return R(R"({"data":[{"musicId":"song1","musicTitle":"Song Title","musicDataPath":"https://cdn.example.com/song.mp3","artist":{"artistName":"artist1","displayName":"Artist Name"}}]})");
        if (sw(url, "https://app-front-api.eggs.mu/v1/artists/"))
            return R(R"({"displayName":"Artist Name","profile":"profile text","imageDataPath":"https://cdn.example.com/a.jpg"})");
        if (sw(url, "https://www.redtube.com/"))
            return R(R"(<html><head><meta property="og:title" content="RT Title"><meta property="og:image" content="https://cdn.example.com/rt.jpg"><meta property="og:video:duration" content="123"></head><body><script>var x = {mediaDefinition: [{"format":"mp4","quality":"720","videoUrl":"https://cdn.example.com/rt720.mp4"}]};</script><span>ADDED 2024-01-02</span><div>Views</div><div>1,234</div></body></html>)");
        if (sw(url, "https://sverigesradio.se/sida/playerajax/audiometadata"))
            return R(R"({"items":[{"subtitle":"Ep Title","title":"Series","duration":1800,"displayimageurl":"https://cdn.example.com/sr.jpg","description":"desc"}]})");
        if (sw(url, "https://sverigesradio.se/sida/playerajax/getaudiourl"))
            return R(R"({"audioUrl":"https://cdn.example.com/sr_a192.m4a","codingFormat":11})");
        if (sw(url, "https://sverigesradio.se/avsnitt/"))
            return R(R"(<html><body><button class="audio-button" data-audio-id="999"></button></body></html>)");
        if (sw(url, "https://services.packtpub.com/products-v1/products/"))
            return R(R"({"data":"https://cdn.example.com/packt.mp4"})");
        if (sw(url, "https://static.packt-cdn.com/products/123/toc"))
            return R(R"({"chapters":[{"id":"ch1","title":"Chapter 1","sections":[{"id":"s1","contentType":"video","title":"Section 1","summary":"<p>sum</p>"},{"id":"s2","contentType":"text","title":"Text"}]}]})");
        if (sw(url, "https://static.packt-cdn.com/products/123/summary"))
            return R(R"({"title":"Course Title","about":"<p>about</p>","coverImage":"https://cdn.example.com/cover.jpg","publicationDate":"2024-01-01"})");
        return std::nullopt;
    };
    return make_context(fetch);
}

int main() {
    auto ctx = ctx_for();
    {
        bool threw = false;
        try {
            extract_url("https://www.youtube.com/watch?feature=foo", ctx);
        } catch (const ExtractorError& e) {
            threw = has(e.what(), "forget to quote") && e.expected;
        }
        CHECK(threw);
    }
    {
        bool threw = false;
        try {
            extract_url("https://www.youtube.com/watch?v=N_708QY7Ob", ctx);
        } catch (const ExtractorError& e) {
            threw = has(e.what(), "Incomplete YouTube ID") && e.expected;
        }
        CHECK(threw);
    }
    {
        auto info = extract_url("https://www.youtube.com/clip/UgytZKpehg-hEMBSn3F4AaABCQ", ctx);
        CHECK_EQ(strf(info, "url"), "https://www.youtube.com/watch?v=ScPX26pdQik");
        CHECK_EQ(strf(info, "media_type"), "clip");
        CHECK_NEAR(numf(info, "section_start"), 29.0, 0.001);
        CHECK_NEAR(numf(info, "section_end"), 39.7, 0.001);
    }
    for (const char* bad_clip : {"emptyvid", "noloop", "badtime"}) {
        bool threw = false;
        try {
            extract_url(std::string("https://www.youtube.com/clip/") + bad_clip, ctx);
        } catch (const ExtractorError&) {
            threw = true;
        }
        CHECK(threw);
    }
    {
        auto info = extract_url("https://eggs.mu/artist/artist1/song/abc-123", ctx);
        CHECK_EQ(strf(info, "title"), "Song Title");
        CHECK_EQ(strf(info, "uploader"), "Artist Name");
        CHECK_NEAR(numf(info, "view_count"), 100, 0.001);
    }
    {
        auto info = extract_url("https://eggs.mu/artist/artist1", ctx);
        CHECK_EQ(strf(info, "title"), "Artist Name");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://www.redtube.com/12345", ctx);
        CHECK_EQ(strf(info, "id"), "12345");
        CHECK_EQ(strf(info, "title"), "RT Title");
        CHECK_NEAR(numf(info, "duration"), 123, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
    }
    {
        auto info = extract_url("https://sverigesradio.se/artikel.aspx?artikel=12345", ctx);
        CHECK_EQ(strf(info, "id"), "12345");
        CHECK_EQ(strf(info, "title"), "Ep Title");
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_NEAR(numf(info.find("formats")->as_array()[0], "abr"), 192, 0.001);
    }
    {
        auto info = extract_url("https://sverigesradio.se/avsnitt/some-slug", ctx);
        CHECK_EQ(strf(info, "id"), "999");
    }
    {
        auto info = extract_url(
            "https://subscription.packtpub.com/video/course/123/ch1/s1/my-title", ctx);
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/packt.mp4");
        CHECK_EQ(strf(info, "title"), "my-title");
    }
    {
        auto info = extract_url("https://subscription.packtpub.com/video/course/123", ctx);
        CHECK_EQ(strf(info, "title"), "Course Title");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(strf(info.find("entries")->as_array()[0], "chapter"), "Chapter 1");
    }
    return test_finish("extractors_group46");
}
