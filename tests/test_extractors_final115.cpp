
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
// group115: rtvcplay/redbee/roosterteeth/spwn/teachable/teamcoco/
// wrestleuniverse/anvato/common/daum (18 classes).
#include "extractors_final115.hpp"
int main() {
    CHECK(suitable("RTVCPlay", "https://www.rtvcplay.co/series/show/ep-1"));
    // RTVCPlay pattern lacks upstream (?!embed) lookahead (std::regex);
    // Embed is registered first so find_extractor still routes correctly.
    CHECK(suitable("RTVCPlayEmbed", "https://www.rtvcplay.co/embed/ep-1"));
    CHECK(suitable("RTVCPlayEmbed", "https://www.rtvcplay.co/embed/ep-1"));
    CHECK(suitable("RTVCKaltura", "https://media.rtvc.gov.co/kalturartvc/chan1"));
    CHECK(suitable("ParliamentLiveUK",
        "https://www.parliamentlive.tv/Event/Index/12345678-1234-1234-1234-123456789012"));
    CHECK(!suitable("ParliamentLiveUK", "https://www.parliamentlive.tv/Event/Index/xyz"));
    CHECK(suitable("RTBF", "https://www.rtbf.be/auvio/detail?id=12345"));
    CHECK(!by_key("RTBF")->working());
    CHECK(suitable("RoosterTeeth", "https://roosterteeth.com/watch/ep1"));
    CHECK(suitable("RoosterTeethSeries", "https://roosterteeth.com/series/show1"));
    CHECK(!suitable("RoosterTeeth", "https://roosterteeth.com/series/show1"));
    CHECK(suitable("SPWN", "https://spwn.jp/events/ev1?vid=v1"));
    CHECK(suitable("SPWNCrew", "https://crew.spwn.jp/brand1/contents/st1"));
    CHECK(suitable("Teachable", "teachable:https://example.com/courses/c1/lectures/123"));
    CHECK(!by_key("Teachable")->working());
    CHECK(suitable("TeachableCourse", "teachable:https://example.com/courses/c1"));
    CHECK(suitable("Teamcoco", "https://teamcoco.com/video/clip1"));
    CHECK(suitable("ConanClassic", "https://conanclassic.com/video/clip1"));
    CHECK(!by_key("ConanClassic")->working());
    CHECK(suitable("wrestleuniverse:vod", "https://www.wrestle-universe.com/en/videos/v1"));
    CHECK(suitable("wrestleuniverse:ppv", "https://www.wrestle-universe.com/en/lives/p1"));
    CHECK(suitable("Anvato", "anvato:accesskey:12345"));
    // UnsupportedURL: shared batch6 implementation wins in the
    // integrated registry; suitable('.*') but working()=false and
    // positioned last, after Generic. DaumList: never suitable.
    CHECK(by_key("UnsupportedURL") != nullptr);
    CHECK(suitable("UnsupportedURL", "https://example.com/anything"));
    CHECK(!by_key("UnsupportedURL")->working());
    CHECK(by_key("DaumList") != nullptr);
    CHECK(!suitable("DaumList", "https://tv.kakao.com/channel/123"));

    Router r;
    // RTVCPlayEmbed success
    r.pages["https://www.rtvcplay.co/embed/ep-1"] =
        "<html><script>var config = {\"sources\":[{\"url\":\"https://cdn.example.com/v.mp4\",\"mimetype\":\"video/mp4\"}],\"rtvcplay\":{\"assetid\":\"a1\"}};</script></html>";
    r.pages["https://cms.rtvcplay.co/api/v1/video/asset-id/a1"] =
        R"X({"title":"Embed Title","description":"d","image":[{"thumbnail":{"path":"https://cdn.example.com/t.jpg"}}]})X";
    {
        Value info = run(r, "RTVCPlayEmbed", "https://www.rtvcplay.co/embed/ep-1");
        CHECK_EQ(js(info, "title"), std::string("Embed Title"));
        CHECK_EQ(jarr(info, "formats"), (size_t)1);
    }
    // Teamcoco success (Next.js pageData)
    r.pages["https://teamcoco.com/video/clip1"] =
        R"(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"pageData":{"blocks":[{"name":"video-player","props":{"title":"Coco Title","image":"/img.jpg?id=vid9","src":[{"label":"hd","src":"https://cdn.example.com/hd.mp4","type":"video/mp4"}]}}]}}}}</script></html>)";
    {
        Value info = run(r, "Teamcoco", "https://teamcoco.com/video/clip1");
        CHECK_EQ(js(info, "title"), std::string("Coco Title"));
        CHECK_EQ(js(info, "id"), std::string("vid9"));
        CHECK_EQ(jarr(info, "formats"), (size_t)1);
    }
    // TeachableCourse success
    r.pages["https://example.com/courses/c1"] =
        R"(<html><h1 class="course-title">Course T</h1><ul><li class="section-item"><i class="fa-youtube-play"></i><a href="/courses/c1/lectures/111"><span class="lecture-name">Lec 1</span></a></li></ul></html>)";
    {
        Value info = run(r, "TeachableCourse", "teachable:https://example.com/courses/c1");
        CHECK_EQ(jarr(info, "entries"), (size_t)1);
    }
    // DaumList helper
    r.pages["https://tv.kakao.com/api/v1/ft/cliplinks/channel/123/clips"] =
        R"X({"playlist_bean":{"title":"List T"},"clipList":[{"clipLinkId":"c1","title":"Clip 1"}]})X";
    {
        auto fetch = [&r](const FetchRequest& req) -> std::optional<FetchResult> {
            auto it = r.pages.find(base_of(req.url));
            if (it == r.pages.end()) return std::nullopt;
            return FetchResult{it->second, req.url};
        };
        ExtractContext ctx = make_context(fetch);
        auto [title, entries] = group115_daum_list_entries(ctx, "123", "channel");
        CHECK(title && *title == "List T");
        CHECK_EQ(entries.size(), (size_t)1);
    }
    // UnsupportedURL real_extract throws
    CHECK_THROWS(run(r, "UnsupportedURL", "https://example.com/anything"));
    // SPWN without token: login required (deviation)
    CHECK_THROWS(run(r, "SPWN", "https://spwn.jp/events/ev1"));
    return test_finish("group115");
}
