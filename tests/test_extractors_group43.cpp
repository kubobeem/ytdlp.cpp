// Tests for src/extractors_group43.cpp. Fixtures mirror
// cpp/scripts/oracle_group43.py; no real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group43.hpp"

#include <string>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8 = R"G43(#EXTM3U
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720
high.m3u8
)G43";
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
        if (!req.query.empty()) {
            url += "?";
            bool first = true;
            for (const auto& [k, v] : req.query) {
                if (!first) url += "&";
                first = false;
                url += k + "=" + v;
            }
        }
        auto R = [&](const char* body) { return FetchResult{body, url}; };
        if (sw(url, "https://example.com/media/"))
            return R(R"(<html><head><title>HTML5 Media</title></head><body><video src="https://cdn.example.com/a.mp4"></video><video><source src="https://cdn.example.com/b.webm"></video></body></html>)");
        if (sw(url, "https://example.com/quoted"))
            return R(R"(<html><body><div data-html="&lt;iframe src=&quot;https://www.youtube.com/embed/abc123XYZ_-&quot;&gt;&lt;/iframe&gt;"></div></body></html>)");
        if (sw(url, "https://amfphp.indavideo.hu/"))
            return R(R"({"data":{"id":1837039,"title":"Cat Dance","description":"","user_name":"cukiajanlo","user_id":83729,"date":"2015-08-10 12:00:26","length":72,"age_limit":"0","thumbnails":["//pics.example.com/t.jpg"],"tags":[{"title":"cat"},{"title":"dance"}],"video_files":["https://cdn.example.com/v.720.mp4"],"filesh":{"720":"tok720"}}})");
        if (sw(url, "https://www.nfhsnetwork.com/events/test/gam123"))
            return R(R"(<html><head><meta property="og:title" content="NFHS Title | NFHS"></head></html>)");
        if (sw(url, "https://cfunity.nfhsnetwork.com/v2/game_or_event/gam123"))
            return R(R"({"publishers":[{"formatted_name":"School Name","publisher_key":"pub1","type":"school","slug":"school-slug","broadcasts":[{"description":"Game desc","on_air":true,"key":"bkey"}]}],"city":"Town","state_name":"State","local_start_time":"2024-01-01 10:00:00"})");
        if (sw(url, "https://cfunity.nfhsnetwork.com/v2/broadcasts/bkey/url"))
            return R(R"({"video_url":"https://cdn.example.com/nfhs/master.m3u8"})");
        if (sw(url, "https://video.lefigaro.fr/embed/x/abc"))
            return R(R"(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"initialProps":{"pageData":{"playerData":{"videoId":"vid123","title":"Figaro Title","description":"Figaro desc","poster":"https://cdn.example.com/poster.jpg"}}}}}}</script></html>)");
        if (sw(url, "https://api-graphql.lefigaro.fr/graphql"))
            return R(R"({"data":{"playlist":{"title":"Section Title","videoCount":2,"jsonLd":[{"itemListElement":[{"embedUrl":"https://video.lefigaro.fr/embed/x/abc","name":"Video A","description":"Desc A","thumbnailUrl":"https://cdn.example.com/a.jpg"},{"embedUrl":"https://video.lefigaro.fr/embed/x/def","name":"Video B"}]}]}}})");
        if (sw(url, "https://www.mdr.de/nachrichten/video-123.html"))
            return R(R"(<html><script>var cfg = {dataURL: "https:\/\/www.mdr.de\/data-avCustom.xml"};</script></html>)");
        if (sw(url, "https://www.mdr.de/data-avCustom.xml"))
            return R(R"(<?xml version="1.0"?><root><title>MDR Title</title><type>video</type><duration>00:01:30</duration><rights>MDR</rights><broadcast><broadcastDescription>MDR desc</broadcastDescription><broadcastDate>2024-01-02T03:04:05Z</broadcastDate></broadcast><assets><asset><mediaType>MP4</mediaType><bitrateVideo>2500000</bitrateVideo><bitrateAudio>128000</bitrateAudio><fileSize>123456</fileSize><frameWidth>1280</frameWidth><frameHeight>720</frameHeight><downloadUrl>https://cdn.example.com/mdr.mp4</downloadUrl><adaptiveHttpStreamingRedirectorUrl>https://cdn.example.com/mdr/master.m3u8</adaptiveHttpStreamingRedirectorUrl></asset></assets></root>)");
        if (sw(url, "https://www.loc.gov/item/12345"))
            return R(R"(<html><head><meta property="og:title" content="LOC OG"><meta property="og:image" content="https://cdn.example.com/og.jpg"></head><body><div id="media-player-media1"></div><select><option value="https://cdn.example.com/dl.mp4" data-file-download="1">MP4 (10 MiB)</option><option value="https://cdn.example.com/dl.jpg" data-file-download="1">JPEG (1 MiB)</option></select></body></html>)");
        if (sw(url, "https://media.loc.gov/services/v1/media"))
            return R(R"({"mediaObject":{"derivatives":[{"derivativeUrl":"rtmp://cdn.example.com/vod/mp4:movie.mp4","shortName":"LOC Title"}],"mediaType":"v","duration":90.5,"viewCount":1234,"ccUrl":"https://cdn.example.com/cc.ttml"}})");
        if (sw(url, "https://www.olympics.com/en/replay/test-video"))
            return R(R"(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"page":{"items":[{"name":"videoPlaylist","data":{"currentVideo":{"videoID":"oly1","title":"Olympics Title","contentDate":"2024-07-26T00:00:00Z","streamingStatus":"VOD","videoUrl":"https://cdn.example.com/oly/master.m3u8?x=1","jwtToken":"jwt123"}}}]}}}}</script></html>)");
        if (sw(url, "https://metering.olympics.com/tokengenerator"))
            return R(R"({"data":{"url":"https://cdn.example.com/oly/tokenized.m3u8"}})");
        if (sw(url, "http://tv.kakao.com/api/v1/ft/playmeta/cliplink/12345/"))
            return R(R"({"clipLink":{"displayTitle":"Kakao Display","channelId":999,"channel":{"name":"Kakao Channel"},"createTime":"2024-01-01 10:00:00","clip":{"title":"Kakao Title","description":" Kakao desc ","duration":120,"playCount":1000,"likeCount":10,"commentCount":2,"tagList":["tag1"],"thumbnailUrl":"https://cdn.example.com/top.jpg","clipChapterThumbnailList":[{"thumbnailUrl":"https://cdn.example.com/ch.jpg","timeInSec":0,"isDefault":true}],"videoOutputList":[{"profile":"HIGH","width":1280,"height":720,"label":"720p","filesize":12345,"kbps":2500},{"profile":"AUDIO"}]}}})");
        if (sw(url, "https://tv.kakao.com/katz/v1/ft/cliplink/12345/readyNplay"))
            return R(R"({"videoLocation":{"url":"https://cdn.example.com/kakao.mp4"}})");
        if (sw(url, "https://api.medici.tv/satie/edito/movie-file/abc/"))
            return R(R"({"id":42,"title":"Medici Title","subtitle":"Medici desc","picture":"https://cdn.example.com/pic.jpg","date_publish":"2024-01-01T00:00:00Z","video":{"is_full_video":true,"video_url":"https://cdn.example.com/medici/master.m3u8"}})");
        if (has(url, ".m3u8")) return R(kM3u8);
        return std::nullopt;
    };
    return make_context(fetch);
}

int main() {
    auto ctx = ctx_for();
    // HTML5MediaEmbed / QuotedHTML have no _VALID_URL; call directly.
    {
        std::vector<std::shared_ptr<InfoExtractor>> group;
        register_group43_extractors(group);
        CHECK_EQ(static_cast<int>(group.size()), 11);
        auto info = group[0]->real_extract("https://example.com/media/", ctx);
        CHECK(arr_size(info, "entries") >= 1);
        CHECK_EQ(strf(info.find("entries")->as_array()[0], "id"), "media-1");
        auto quoted = group[1]->real_extract("https://example.com/quoted", ctx);
        CHECK(arr_size(quoted, "entries") >= 1);
        CHECK(has(strf(quoted.find("entries")->as_array()[0], "url"), "youtube.com"));
    }
    {
        auto info = extract_url("https://indavideo.hu/player/video/1bdc3c6d80/", ctx);
        CHECK_EQ(strf(info, "id"), "1837039");
        CHECK_EQ(strf(info, "title"), "Cat Dance");
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK(has(strf(info.find("formats")->as_array()[0], "url"), "token=tok720"));
        CHECK_NEAR(numf(info.find("formats")->as_array()[0], "height"), 720, 0.001);
        CHECK_EQ(arr_size(info, "tags"), 2);
    }
    {
        auto info = extract_url("https://www.nfhsnetwork.com/events/test/gam123", ctx);
        CHECK_EQ(strf(info, "title"), "NFHS Title");
        CHECK_EQ(strf(info, "uploader"), "School Name");
        CHECK_EQ(strf(info, "uploader_url"),
                 "https://www.nfhsnetwork.com/schools/school-slug");
        CHECK(arr_size(info, "formats") >= 2);
    }
    {
        auto info = extract_url("https://video.lefigaro.fr/embed/x/abc", ctx);
        CHECK_EQ(strf(info, "url"), "jwplatform:vid123");
        CHECK_EQ(strf(info, "title"), "Figaro Title");
        auto section = extract_url("https://video.lefigaro.fr/figaro/section1", ctx);
        CHECK_EQ(strf(section, "title"), "Section Title");
        CHECK_EQ(arr_size(section, "entries"), 2);
    }
    {
        auto info = extract_url("https://www.mdr.de/nachrichten/video-123.html", ctx);
        CHECK_EQ(strf(info, "title"), "MDR Title");
        CHECK_EQ(strf(info, "description"), "MDR desc");
        CHECK_NEAR(numf(info, "duration"), 90, 0.001);
        CHECK(arr_size(info, "formats") >= 2);
    }
    {
        auto info = extract_url("https://www.loc.gov/item/12345", ctx);
        CHECK_EQ(strf(info, "title"), "LOC Title");
        CHECK_NEAR(numf(info, "view_count"), 1234, 0.001);
        CHECK(arr_size(info, "formats") >= 3);
        CHECK(info.find("subtitles")->find("en") != nullptr);
    }
    {
        auto info = extract_url("https://www.olympics.com/en/replay/test-video", ctx);
        CHECK_EQ(strf(info, "id"), "oly1");
        CHECK_EQ(strf(info, "title"), "Olympics Title");
        CHECK(arr_size(info, "formats") >= 2);
    }
    {
        auto info = extract_url("https://tv.kakao.com/channel/1/cliplink/12345", ctx);
        CHECK_EQ(strf(info, "title"), "Kakao Title");
        CHECK_EQ(strf(info, "description"), "Kakao desc");
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(arr_size(info, "thumbnails"), 2);
    }
    {
        auto info = extract_url("https://www.medici.tv/en/concert/abc", ctx);
        CHECK_EQ(strf(info, "id"), "42");
        CHECK_EQ(strf(info, "display_id"), "abc");
        CHECK_EQ(strf(info, "title"), "Medici Title");
        CHECK(arr_size(info, "formats") >= 2);
    }
    return test_finish("extractors_group43");
}
