
#include "extractor_base.hpp"
#include "utils_errors.hpp"
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "test_common.hpp"
using namespace ytdlp;
namespace {
std::string base_of(const std::string& url) {
    size_t end = url.find_first_of("?#");
    return end == std::string::npos ? url : url.substr(0, end);
}
struct Router {
    std::map<std::string, std::string> pages;
    std::vector<std::string> log;
    std::vector<std::string> warnings;
};
InfoExtractor* by_key(const std::string& key) {
    static auto all = all_extractors();
    for (auto& ie : all) if (ie->ie_key() == key) return ie.get();
    return nullptr;
}
bool suitable(const std::string& key, const std::string& url) {
    InfoExtractor* ie = by_key(key);
    return ie && ie->suitable(url);
}
Value run(Router& r, const std::string& key, const std::string& url,
          const Value& params = Value::object({})) {
    InfoExtractor* ie = by_key(key);
    if (!ie) throw ExtractorError("no extractor " + key);
    auto fetch = [&r](const FetchRequest& req) -> std::optional<FetchResult> {
        r.log.push_back(req.url);
        auto it = r.pages.find(base_of(req.url));
        if (it == r.pages.end()) it = r.pages.find(req.url);
        if (it == r.pages.end()) return std::nullopt;
        return FetchResult{it->second, req.url};
    };
    ExtractContext ctx = make_context(fetch, params,
        [&r](const std::string& m) { r.warnings.push_back(m); });
    return ie->real_extract(url, ctx);
}
std::string js(const Value& v, const std::string& k) {
    const Value* f = v.find(k);
    return f && f->is_string() ? f->as_string() : std::string("<null>");
}
long long jn(const Value& v, const std::string& k) {
    const Value* f = v.find(k);
    return f && f->is_number() ? (long long)f->as_number() : -99999;
}
size_t jarr(const Value& v, const std::string& k) {
    const Value* f = v.find(k);
    return f && f->is_array() ? f->as_array().size() : 0;
}
const char* kM3u8 = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\nonly.m3u8\n#EXT-X-ENDLIST\n";
}  // namespace
// group117: lecturio/generic/kaltura/odnoklassniki/reddit/rtp/slideslive/
// stageplus/thechosen/tumblr/go/goplay/youtube-playlist (15 classes).
int main() {
    CHECK(suitable("Lecturio", "https://app.lecturio.com/course/lecture1.lecture"));
    CHECK(suitable("LecturioCourse", "https://app.lecturio.com/course/course1.course"));
    CHECK(suitable("LecturioDeCourse", "https://www.lecturio.de/kurs/kurs1.kurs"));
    CHECK(suitable("Kaltura", "kaltura:12345:0_abc123"));
    CHECK(!suitable("Kaltura", "https://example.com/video/1"));
    CHECK(suitable("Odnoklassniki", "https://ok.ru/video/12345"));
    CHECK(suitable("Reddit", "https://www.reddit.com/r/test/comments/abc123/title/"));
    CHECK(!suitable("Reddit", "https://www.reddit.com/r/test/"));
    CHECK(suitable("RTP",  // tarball/shared key wins over batch117 "rtp"
                    "https://www.rtp.pt/play/programa/p1234/e5678"));
    CHECK(suitable("SlidesLive", "https://slideslive.com/38925850"));
    CHECK(suitable("StagePlusVODConcert", "https://www.stage-plus.com/video/vod_concert_abc"));
    CHECK(suitable("TheChosenGroup", "https://watch.thechosen.tv/group/123"));
    CHECK(!by_key("TheChosenGroup")->working());
    CHECK(suitable("Tumblr", "https://blog.tumblr.com/post/12345"));
    CHECK(suitable("Go", "https://abc.com/video/12345678-1234-1234-1234-123456789012"));
    CHECK(suitable("play.tv", "https://www.play.tv/video/episode1"));
    CHECK(suitable("YoutubePlaylist", "https://www.youtube.com/playlist?list=PL1234567890abcdefghij"));
    CHECK(suitable("Generic", "https://example.com/anything"));

    Router r;
    // Lecturio success
    r.pages["https://app.lecturio.com/api/en/latest/html5/lecture/lecture1.json"] =
        R"X({"title":" Lec Title ","productId":"prod_999","content":{"media":[{"file":"https://cdn.example.com/v.mp4","label":"720p (hd)","fileSize":2000},{"file":"https://cdn.example.com/v.smil","label":"smil"}]},"captions":[{"url":"https://cdn.example.com/en_cc.vtt","languageCode":"English","translatedCode":"English"}]})X";
    {
        Value info = run(r, "Lecturio", "https://app.lecturio.com/course/lecture1.lecture");
        CHECK_EQ(js(info, "title"), std::string("Lec Title"));
        CHECK_EQ(js(info, "id"), std::string("999"));
        CHECK_EQ(jarr(info, "formats"), (size_t)1);
    }
    // Reddit external url_transparent
    r.pages["https://www.reddit.com/r/test/comments/abc123/.json"] =
        R"([{"data":{"children":[{"data":{"url":"https://example.com/video","title":"Post Title","author":"user1","subreddit":"test","ups":10,"downs":1,"num_comments":2,"created_utc":1700000000,"over_18":false}}]}}])";
    {
        Value info = run(r, "Reddit", "https://www.reddit.com/r/test/comments/abc123/title/");
        CHECK_EQ(js(info, "_type"), std::string("url_transparent"));
        CHECK_EQ(js(info, "url"), std::string("https://example.com/video"));
        CHECK_EQ(jn(info, "like_count"), 10LL);
    }
    // Generic direct link (tarball group44 Generic fetches first)
    r.pages["https://cdn.example.com/movie.mp4"] = "binary";
    {
        Value info = run(r, "Generic", "https://cdn.example.com/movie.mp4");
        CHECK_EQ(js(info, "id"), std::string("movie"));
        // Tarball Generic: direct media link, formats instead of ext.
        CHECK(jarr(info, "formats") >= 1);
    }
    // Generic embed delegation
    r.pages["https://example.com/page"] =
        R"(<html><head><title>Page T</title><meta property="og:video" content="https://cdn.example.com/og.mp4"></head><body>x</body></html>)";
    {
        Value info = run(r, "Generic", "https://example.com/page");
        // Upstream GenericIE._extract_embeds og:video branch builds
        // a plain info dict (id/title/url/http_headers), not a
        // url_result, so there is no _type.
        CHECK_EQ(js(info, "_type"), std::string("<null>"));
        CHECK_EQ(js(info, "url"), std::string("https://cdn.example.com/og.mp4"));
    }
    // YoutubePlaylist delegation
    {
        Value info = run(r, "YoutubePlaylist",
                         "https://www.youtube.com/playlist?list=PL1234567890abcdefghij");
        CHECK_EQ(js(info, "ie_key"), std::string("YoutubeTab"));
        CHECK(js(info, "url").find("list=PL1234567890abcdefghij") != std::string::npos);
    }
    // Kaltura success (html5 multirequest)
    r.pages["http://cdnapi.kaltura.com/api_v3/service/multirequest"] =
        R"([{"ks":"PLACEHOLDER"},{"objects":[{"name":"K Title","dataUrl":"https://cdn.example.com/serveFlavor","description":"d","thumbnailUrl":"https://cdn.example.com/t.jpg","duration":60,"createdAt":1700000000,"userId":"u1","plays":5}]},[{"status":2,"fileExt":"mp4","id":"f1","bitrate":800,"frameRate":30,"size":1024,"containerFormat":"mp4","videoCodecId":"avc1","height":360,"width":640,"isOriginal":false}],{"objects":[]}])";
    {
        Value info = run(r, "Kaltura", "kaltura:12345:0_abc123");
        CHECK_EQ(js(info, "title"), std::string("K Title"));
        CHECK_EQ(jarr(info, "formats"), (size_t)1);
    }
    // StagePlus without token: login required (deviation)
    CHECK_THROWS(run(r, "StagePlusVODConcert",
                     "https://www.stage-plus.com/video/vod_concert_abc"));
    // GoPlay without token: login required (deviation)
    CHECK_THROWS(run(r, "play.tv", "https://www.play.tv/video/episode1"));
    return test_finish("group117");
}
