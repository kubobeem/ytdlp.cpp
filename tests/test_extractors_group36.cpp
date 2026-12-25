// Tests for extractors_group36 (NBC + SkyIt). Canned fixtures only;
// no real site is contacted. Expected values from
// scripts/oracle_group36.py.
#include "extractors_group36.hpp"

#include <cmath>
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"
#include "utils_url.hpp"

using namespace ytdlp;

// DRAFT tests for group36 nbc.py portion. Canned fixtures only; no
// real site is contacted. Fixtures/expected values mirror
// group36_draft_nbc_oracle.py.
//
// Coordinator: paste into tests/test_extractors_group36.cpp, call
// run_nbc_tests() from main(), and (once register_group36_extractors is
// merged into the group36 registration) optionally switch
// nbc36_t_extract() to extract_url(); the dispatch-order checks
// below pin the load-bearing NBCSportsVPlayer-before-NBCSports
// order either way. Standalone check used while drafting:
//   g++ -std=c++17 -I<tree>/src -I<tree>/tests
//     group36_draft_nbc.cpp group36_draft_nbc_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_nbc36
// (with NBC36_STANDALONE_MAIN defined for the main() at the bottom).



// Declared in group36_draft_nbc.cpp (coordinator: group36 header).

static bool nbc36_t_contains(const std::string& s,
                             const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string nbc36_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double nbc36_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t nbc36_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& nbc36_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log for query/body assertions (reset by nbc36_ctx()).
static std::vector<std::string> nbc36_seen_urls;
static std::vector<std::string> nbc36_seen_bodies;

static const char* kNbc36MasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=4000000,RESOLUTION=1920x1080\n"
    "https://cdn.example.com/v1080.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
    "https://cdn.example.com/v720.m3u8\n";
static const char* kNbc36SingleM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360\n"
    "https://cdn.example.com/v360.m3u8\n";

static ExtractContext nbc36_ctx(
    const Value& params = Value::object({})) {
    nbc36_seen_urls.clear();
    nbc36_seen_bodies.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k +
                 "=" + v;
        nbc36_seen_urls.push_back(u);
        if (req.data) nbc36_seen_bodies.push_back(*req.data);
        auto mk = [&](const char* c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) {
            return nbc36_t_contains(u, sub);
        };

        // --- manifests (generic CDN) ---
        if (has("cdn.example.com/master.m3u8") ||
            has("cdn.example.com/sports-stream.m3u8") ||
            has("cdn.example.com/olympics-stream.m3u8") ||
            has("cdn.example.com/olympics-tokenized.m3u8") ||
            has("vod.example.com/prod/video/folder1/folder2/"
                "master_hls.m3u8") ||
            has("bravo/master.m3u8") || has("stations/hls.m3u8") ||
            has("stations/live.m3u8") || has("drm/master_cmaf.m3u8"))
            return mk(kNbc36MasterM3u8);
        if (has("cdn.example.com/v1080.m3u8") ||
            has("cdn.example.com/v720.m3u8") ||
            has("cdn.example.com/v360.m3u8") ||
            has("cdn.example.com/news.m3u8"))
            return mk(kNbc36SingleM3u8);

        // --- NBCSportsVPlayer / NBCSports pages ---
        if (has("vplayer.nbcsports.com/p/BxmELC"))
            return mk(R"J(<html><body><div tp:releaseUrl="https://player.theplatform.com/p/BxmELC/select/9CsDKds0kvHI"></div></body></html>)J");
        if (has("nbcsports.com/nhl/news/some-story-123"))
            return mk(R"J(<html><body><iframe width="640" src="https://www.nbcsports.com/vplayer/p/ABC/embed/XYZ_1"></iframe></body></html>)J");
        if (has("nbcsports.com/nba/news/other-story"))
            return mk(R"J(<html><body><div class="player" data-mpx-src="https://vplayer.nbcsports.com/p/DEF/embed/UVW2"></div></body></html>)J");

        // --- NBCSportsStream ---
        if (has("live_sources_206559.json"))
            return mk(R"J({"description":"Stream description","videoSources":[{"title":"Tour Recap","sourceUrl":"https://cdn.example.com/source.m3u8","iossourceUrl":"https://cdn.example.com/ios.m3u8","type":"live"}]})J");
        if (has("token.playmakerservices.com/cdn"))
            return mk(R"J({"tokenizedUrl":"https://cdn.example.com/sports-stream.m3u8"})J");

        // --- NBCNews (video.current + article fallback) ---
        if (has("nbcnews.com/news/us-news/some-headline-123456789"))
            return mk(R"J(<html><body><script id="__NEXT_DATA__" type="application/json">{"props":{"initialState":{"video":{"current":{"headline":{"primary":"Some Headline"},"description":{"primary":"News description"},"primaryImage":{"url":{"primary":"https://img.example.com/news.jpg"}},"duration":"1:30","datePublished":"2024-01-02T03:04:05Z","videoAssets":[{"format":"M3U","publicUrl":"https://link.theplatform.com/s/Acct/media/guid/1/abc"},{"format":"MP4","publicUrl":"https://cdn.example.com/news-720.mp4","bitrate":2500000,"width":1280,"height":720},{"format":"MP4"}],"closedCaptioning":{"a":"https://cdn.example.com/cc1.vtt","b":"","c":"https://cdn.example.com/cc2.vtt"}}}}}}</script></body></html>)J");
        if (has("link.theplatform.com/s/Acct/media/guid/1/abc"))
            return mk(kNbc36SingleM3u8);
        if (has("today.com/video/aurora-669831235788"))
            return mk(R"J(<html><body><script id="__NEXT_DATA__" type="application/json">{"props":{"initialState":{"article":{"content":[{"primaryMedia":{"video":{"headline":{"primary":"Aurora"},"duration":69,"videoAssets":[{"format":"MP4","publicUrl":"https://cdn.example.com/aurora.mp4","bitrate":1000000}]}}}]}}}}</script></body></html>)J");

        // --- NBCOlympics (drupal + embedUrl fallback) ---
        if (has("nbcolympics.com/videos/watch-final-minutes"))
            return mk(R"J(<html><script>jQuery.extend(Drupal.settings, {"vod":{"iframe_url":"https://vplayer.nbcolympics.com/p/XYZ/select/abc123"}});</script></html>)J");
        if (has("nbcolympics.com/video/embed-fallback"))
            return mk(R"J(<html><script>var x = {"embedUrl": "https://player.theplatform.com/p/XYZ/select/def456"};</script></html>)J");

        // --- NBCOlympicsStream (plain replay + cdnToken live) ---
        if (has("stream.nbcolympics.com/gymnastics-finals"))
            return mk(R"J(<html><script>var pid = 2021729;</script></html>)J");
        if (has("event_config_2021729.json"))
            return mk(R"J({"eventConfig":{"eventTitle":"Gymnastics Finals","eventStatus":"replay"}})J");
        if (has("api-leap.nbcsports.com/feeds/assets/2021729"))
            return mk(R"J({"videoSources":[{"cdnSources":{"primary":[{"sourceUrl":"https://cdn.example.com/olympics-stream.m3u8"}]}}]})J");
        if (has("stream.nbcolympics.com/womens-soccer"))
            return mk(R"J(<html><script>var pid = 2019740;</script></html>)J");
        if (has("event_config_2019740.json"))
            return mk(R"J({"eventConfig":{"eventTitle":"Women's Soccer: Group Round!","eventStatus":"live","cdnToken":"tok","resourceId":"NBCOlympics","ratingId":"TV-G"}})J");
        if (has("api-leap.nbcsports.com/feeds/assets/2019740"))
            return mk(R"J({"videoSources":[{"cdnSources":{"primary":[{"sourceUrl":"https://cdn.example.com/olympics-raw.m3u8"}]}}]})J");
        if (has("tokens.playmakerservices.com/"))
            return mk(R"J({"akamai":[{"tokenizedUrl":"https://cdn.example.com/olympics-tokenized.m3u8"}]})J");

        // --- NBCStations VOD / live / no-formats ---
        if (has("nbclosangeles.com/news/local/fire-story/2968618"))
            return mk(R"J(<html><script>var nbc = {"pdkAcct":"Yh1nAC","callLetters":"KNBC","on_air_name":"NBC 4","video":{"fwSSID":"ss-id","fwNetworkID":"382114"}};</script><div data-videos="[{&quot;title&quot;:&quot;Fire Story&quot;,&quot;summary&quot;:&quot;Fire summary&quot;,&quot;date_string&quot;:&quot;<time datetime=\&quot;2022-08-22T12:00:00Z\&quot;>x</time>&quot;,&quot;mp4_url&quot;:&quot;https://cdn.example.com/fire123-720p.mp4&quot;,&quot;pid_streaming_web_high&quot;:&quot;PID123&quot;}]" data-meta="{&quot;mpx_pid&quot;:&quot;PID999&quot;}"></div></html>)J");
        if (has("link.theplatform.com/s/Yh1nAC/PID123"))
            return mk(R"J(<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><body><switch><video src="https://cdn.example.com/stations/hls.m3u8" dur="112513ms" type="application/x-mpegURL"/><video src="https://cdn.example.com/stations/clip.mp4" dur="112513ms" type="video/mp4" width="1280" height="720"/></switch></body></smil>)J");
        if (has("nbcboston.com/weather/live-stream/1111111"))
            return mk(R"J(<html><script>var nbc = {"callLetters":"WBTS","on_air_name":"NBC Boston","video":{"fwSSID":"ss-live"}};</script><div data-videos="[{&quot;mpx_is_livestream&quot;:1,&quot;mpx_m3upid&quot;:&quot;LIVEPID&quot;}]" data-meta="{}"></div></html>)J");
        if (has("link.theplatform.com/s/Yh1nAC/LIVEPID"))
            return mk(R"J(<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><body><switch><video src="https://cdn.example.com/stations/live.m3u8" type="application/x-mpegURL"/></switch></body></smil>)J");
        if (has("telemundoarizona.com/responde/no-video/2247002"))
            return mk(R"J(<html><script>var nbc = {"video":{}};</script><div data-videos="[{&quot;title&quot;:&quot;No Video&quot;}]" data-meta="{}"></div></html>)J");

        // --- BravoTV (ls_playlist) + theplatform SMIL/metadata ---
        if (has("bravotv.com/top-chef/season-16/episode-15/videos/"
                "the-winner-is"))
            return mk(R"J(<html><script type="application/json" data-drupal-selector="drupal-settings-json">{"ls_playlist":[{"defaultGuid":"guid1","mpxMediaAccountPid":"AcctPid","mpxMediaAccountId":12345,"videos":[{"guid":"guid1","title":"The Winner Is","description":"Bravo description","durationInSeconds":61,"airDate":"2024-02-03T04:05:06Z","thumbnailUrl":"https://img.example.com/bravo.jpg","seasonNumber":16,"episodeNumber":15,"episodeTitle":"Finale","show":"Top Chef"}]}]}</script></html>)J");
        if (has("link.theplatform.com/s/AcctPid/media/guid/12345/"
                "guid1") &&
            has("format=SMIL"))
            return mk(R"J(<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><body><switch><video src="https://cdn.example.com/bravo/master.m3u8"/></switch></body></smil>)J");
        if (has("link.theplatform.com/s/AcctPid/media/guid/12345/"
                "guid1"))
            return mk(R"J({"title":"TP Title","description":"TP description","defaultThumbnailUrl":"https://img.example.com/tp.jpg","duration":62000,"pubDate":1700000000000,"billingCode":"NBCU-BRAVO","author":"Jane Doe","categories":[{"label":"category","name":"Series/Top Chef"},{"label":"other","name":"Skip Me"},{"name":"No Label"}],"keywords":"a; b,c","ratings":[{"rating":"TV-PG"}],"chapters":[{"startTime":0,"endTime":30000},{"startTime":30000,"endTime":61000}],"captions":[{"src":"https://cdn.example.com/bravo-en.vtt","lang":"en","type":"text/vtt"}],"x$seasonNumber":99,"x$episodeNumber":7,"x$show":"TP Show","x$programmingType":"Full Episode"})J");

        // --- Syfy (tve auth + DRM-template SMIL) ---
        if (has("syfy.com/face-off/season-13/episode-10/videos/"
                "keyed-up"))
            return mk(R"J(<html><script type="application/json" data-drupal-selector="drupal-settings-json">{"tve_adobe_auth":{"adobePassResourceId":"syfy-resource","adobePassRequestorId":"syfy","adobePassSoftwareStatement":"page-provided-statement"}}</script><div class="tve-video-deck-app" data-mpx-media-account-pid="SyfyPid" data-mpx-media-account-id="67890" data-guid="syfy-guid" data-entitlement="auth" data-release-pid="release1" data-title="Keyed Up" data-rating="TV-14" data-normalized-video="{&quot;title&quot;:&quot;Keyed Up&quot;,&quot;show&quot;:&quot;Face Off&quot;,&quot;seasonNumber&quot;:13,&quot;episodeNumber&quot;:10}"></div></html>)J");
        if (has("link.theplatform.com/s/SyfyPid/media/guid/67890/"
                "syfy-guid") &&
            has("formats=m3u%2Bnone%2Cmpeg4"))
            return mk(R"J(<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><body><switch><video src="https://vod.example.com/prod/video/folder1/folder2/cmaf/mpeg_cbcs/master_cmaf.m3u8"/></switch></body></smil>)J");
        if (has("link.theplatform.com/s/SyfyPid/media/guid/67890/"
                "syfy-guid") &&
            has("format=SMIL"))
            return mk(R"J(<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><body><switch><video src="https://vod.example.com/prod/video/{folders}master_hls.m3u8"/></switch></body></smil>)J");
        if (has("link.theplatform.com/s/SyfyPid/media/guid/67890/"
                "syfy-guid"))
            return mk(R"J({"title":"Keyed Up TP","billingCode":"NBCU-MPAT","duration":2599000})J");

        // --- NBCUniversal geo-blocked + DRM (no template) ---
        if (has("oxygen.com/show/videos/geo-clip"))
            return mk(R"J(<html><script type="application/json" data-drupal-selector="drupal-settings-json">{"ls_playlist":[{"defaultGuid":"geo1","mpxMediaAccountPid":"GeoPid","mpxMediaAccountId":"1","videos":[{"guid":"geo1","title":"Geo Clip"}]}]}</script></html>)J");
        if (has("link.theplatform.com/s/GeoPid/media/guid/1/geo1"))
            return mk(R"J(<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><body><ref src="http://link.theplatform.com/s/errorFiles/Unavailable.mp4" abstract="Not available in your region"><param name="exception" value="GeoLocationBlocked"/></ref></body></smil>)J");
        if (has("bravotv.com/show/videos/drm-clip"))
            return mk(R"J(<html><script type="application/json" data-drupal-selector="drupal-settings-json">{"ls_playlist":[{"defaultGuid":"drm1","mpxMediaAccountPid":"DrmPid","mpxMediaAccountId":"2","videos":[{"guid":"drm1","title":"DRM Clip"}]}]}</script></html>)J");
        if (has("link.theplatform.com/s/DrmPid/media/guid/2/drm1") &&
            has("format=SMIL"))
            return mk(R"J(<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><body><switch><video src="https://cdn.example.com/drm/cmaf/mpeg_cenc/master_cmaf.m3u8"/></switch></body></smil>)J");
        if (has("link.theplatform.com/s/DrmPid/media/guid/2/drm1"))
            return mk(R"J({"title":"DRM Clip TP"})J");
        if (has("cdn.example.com/drm/cmaf/mpeg_cenc/master_cmaf.m3u8"))
            return mk(kNbc36MasterM3u8);

        return std::nullopt;
    };
    return make_context(fetch, params, nullptr, nullptr);
}

// First-suitable dispatch over the draft registration (coordinator:
// extract_url once merged). Pins registration order.
static std::string nbc36_t_dispatch_key(const std::string& url) {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_group36_extractors(extractors);
    for (auto& e : extractors) {
        if (e->suitable(url)) return e->ie_key();
    }
    return "";
}
static Value nbc36_t_extract(const std::string& url,
                             ExtractContext& ctx) {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_group36_extractors(extractors);
    for (auto& e : extractors) {
        if (e->suitable(url)) return e->real_extract(url, ctx);
    }
    throw UnsupportedError(url);
}
static bool nbc36_t_seen(const std::string& sub) {
    for (const auto& u : nbc36_seen_urls) {
        if (nbc36_t_contains(u, sub)) return true;
    }
    return false;
}
static bool nbc36_t_body_contains(const std::string& sub) {
    for (const auto& b : nbc36_seen_bodies) {
        if (nbc36_t_contains(b, sub)) return true;
    }
    return false;
}

static void test_nbc_dispatch() {
    // Load-bearing: vplayer must not dispatch to NBCSports (its
    // upstream (?!vplayer/) lookahead is dropped).
    CHECK_EQ(nbc36_t_dispatch_key(
                 "https://www.nbcsports.com/vplayer/p/ABC/embed/XYZ_1"),
             std::string("NBCSportsVPlayer"));
    CHECK_EQ(nbc36_t_dispatch_key(
                 "https://vplayer.nbcsports.com/p/BxmELC/"
                 "nbcsports_embed/select/9CsDKds0kvHI"),
             std::string("NBCSportsVPlayer"));
    CHECK_EQ(nbc36_t_dispatch_key(
                 "https://www.nbcsports.com/nhl/news/some-story-123"),
             std::string("NBCSports"));
    CHECK_EQ(nbc36_t_dispatch_key(
                 "http://stream.nbcsports.com/nbcsn/generic?pid=206559"),
             std::string("NBCSportsStream"));
    CHECK_EQ(nbc36_t_dispatch_key(
                 "https://www.nbcnews.com/news/us-news/"
                 "some-headline-123456789"),
             std::string("NBCNews"));
    CHECK_EQ(nbc36_t_dispatch_key(
                 "https://www.nbcolympics.com/videos/watch-final"),
             std::string("nbcolympics"));
    CHECK_EQ(nbc36_t_dispatch_key(
                 "https://stream.nbcolympics.com/womens-soccer"),
             std::string("nbcolympics:stream"));
    CHECK_EQ(nbc36_t_dispatch_key(
                 "https://www.nbclosangeles.com/news/local/fire/2968618/"),
             std::string("NBCStations"));
    CHECK_EQ(nbc36_t_dispatch_key(
                 "https://www.bravotv.com/top-chef/videos/the-winner"),
             std::string("BravoTV"));
    CHECK_EQ(nbc36_t_dispatch_key(
                 "https://www.syfy.com/face-off/season-13/episode-10/"
                 "videos/keyed-up"),
             std::string("Syfy"));
    // _WORKING=False set: VPlayer, Sports, SportsStream,
    // OlympicsStream.
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_group36_extractors(extractors);
    CHECK_EQ(extractors.size(), size_t(18));  // 9 nbc + 9 skyit
    int not_working = 0;
    for (auto& e : extractors) {
        if (!e->working()) ++not_working;
    }
    CHECK_EQ(not_working, 4);
}

static void test_nbc_sports() {
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://vplayer.nbcsports.com/p/BxmELC/nbcsports_embed/"
            "select/9CsDKds0kvHI",
            ctx);
        CHECK_EQ(nbc36_t_str(v, "_type"), std::string("url"));
        CHECK_EQ(nbc36_t_str(v, "url"),
                 std::string("https://player.theplatform.com/p/BxmELC/"
                             "select/9CsDKds0kvHI"));
        CHECK_EQ(nbc36_t_str(v, "ie_key"), std::string("ThePlatform"));
    }
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://www.nbcsports.com/nhl/news/some-story-123", ctx);
        CHECK_EQ(nbc36_t_str(v, "url"),
                 std::string("https://www.nbcsports.com/vplayer/p/ABC/"
                             "embed/XYZ_1"));
        CHECK_EQ(nbc36_t_str(v, "ie_key"),
                 std::string("NBCSportsVPlayer"));
    }
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://www.nbcsports.com/nba/news/other-story", ctx);
        CHECK_EQ(nbc36_t_str(v, "url"),
                 std::string("https://vplayer.nbcsports.com/p/DEF/"
                             "embed/UVW2"));
    }
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "http://stream.nbcsports.com/nbcsn/generic?pid=206559",
            ctx);
        CHECK_EQ(nbc36_t_str(v, "id"), std::string("206559"));
        CHECK_EQ(nbc36_t_str(v, "title"), std::string("Tour Recap"));
        CHECK_EQ(nbc36_t_str(v, "description"),
                 std::string("Stream description"));
        CHECK(v.find("is_live") && v.find("is_live")->as_bool());
        CHECK_EQ(nbc36_t_arr(v, "formats"), size_t(2));
        // AdobePass stub: placeholder token, base64 in the POST body;
        // resource XML carries provider/title/guid.
        CHECK(nbc36_t_body_contains(
            "UExBQ0VIT0xERVJfQURPQkVQQVNTX0FVVEg="));
        CHECK(nbc36_t_body_contains("https://cdn.example.com/"
                                    "source.m3u8"));
    }
}

static void test_nbc_news() {
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://www.nbcnews.com/news/us-news/"
            "some-headline-123456789",
            ctx);
        CHECK_EQ(nbc36_t_str(v, "id"), std::string("123456789"));
        CHECK_EQ(nbc36_t_str(v, "title"), std::string("Some Headline"));
        CHECK_EQ(nbc36_t_str(v, "description"),
                 std::string("News description"));
        CHECK_EQ(nbc36_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/news.jpg"));
        CHECK_NEAR(nbc36_t_num(v, "duration"), 90, 0.001);
        CHECK_NEAR(nbc36_t_num(v, "timestamp"), 1704164645, 0.001);
        // M3U asset (theplatform, format=redirect) -> 1 hls format,
        // MP4 asset -> direct format, asset without publicUrl skipped.
        CHECK(nbc36_t_seen("format=redirect"));
        CHECK_EQ(nbc36_t_arr(v, "formats"), size_t(2));
        const Value& mp4 = nbc36_t_at(v, "formats", 1);
        CHECK_EQ(nbc36_t_str(mp4, "format_id"),
                 std::string("MP4-2500"));
        CHECK_NEAR(nbc36_t_num(mp4, "tbr"), 2500, 0.001);
        CHECK_NEAR(nbc36_t_num(mp4, "width"), 1280, 0.001);
        CHECK_NEAR(nbc36_t_num(mp4, "height"), 720, 0.001);
        const Value* subs = v.find("subtitles");
        CHECK(subs && subs->find("en") &&
              subs->find("en")->as_array().size() == 2);
    }
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://www.today.com/video/aurora-669831235788", ctx);
        CHECK_EQ(nbc36_t_str(v, "id"), std::string("669831235788"));
        CHECK_EQ(nbc36_t_str(v, "title"), std::string("Aurora"));
        CHECK_NEAR(nbc36_t_num(v, "duration"), 69, 0.001);
        CHECK_EQ(nbc36_t_arr(v, "formats"), size_t(1));
        CHECK_EQ(nbc36_t_str(nbc36_t_at(v, "formats", 0), "format_id"),
                 std::string("MP4-1000"));
    }
}

static void test_nbc_olympics() {
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://www.nbcolympics.com/videos/watch-final-minutes",
            ctx);
        CHECK_EQ(nbc36_t_str(v, "_type"),
                 std::string("url_transparent"));
        CHECK_EQ(nbc36_t_str(v, "url"),
                 std::string("https://player.theplatform.com/p/XYZ/"
                             "select/abc123"));
        CHECK_EQ(nbc36_t_str(v, "ie_key"), std::string("ThePlatform"));
        CHECK_EQ(nbc36_t_str(v, "display_id"),
                 std::string("watch-final-minutes"));
    }
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://www.nbcolympics.com/video/embed-fallback", ctx);
        CHECK_EQ(nbc36_t_str(v, "url"),
                 std::string("https://player.theplatform.com/p/XYZ/"
                             "select/def456"));
    }
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://stream.nbcolympics.com/gymnastics-finals", ctx);
        CHECK_EQ(nbc36_t_str(v, "id"), std::string("2021729"));
        CHECK_EQ(nbc36_t_str(v, "display_id"),
                 std::string("gymnastics-finals"));
        CHECK_EQ(nbc36_t_str(v, "title"),
                 std::string("Gymnastics Finals"));
        CHECK(v.find("is_live") && !v.find("is_live")->as_bool());
        CHECK_EQ(nbc36_t_arr(v, "formats"), size_t(2));
        const Value* opts =
            nbc36_t_at(v, "formats", 0).find("downloader_options");
        CHECK(opts && opts->find("ffmpeg_args") &&
              opts->find("ffmpeg_args")->as_array().size() == 6);
        // No cdnToken -> no tokenization POST.
        CHECK(nbc36_seen_bodies.empty());
    }
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://stream.nbcolympics.com/womens-soccer", ctx);
        CHECK_EQ(nbc36_t_str(v, "id"), std::string("2019740"));
        CHECK(v.find("is_live") && v.find("is_live")->as_bool());
        CHECK_EQ(nbc36_t_arr(v, "formats"), size_t(2));
        CHECK(nbc36_t_seen("olympics-tokenized.m3u8"));
        // Placeholder MVPD token in the tokenization body.
        CHECK(nbc36_t_body_contains(
            "UExBQ0VIT0xERVJfQURPQkVQQVNTX0FVVEg="));
    }
}

static void test_nbc_stations() {
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://www.nbclosangeles.com/news/local/fire-story/"
            "2968618/",
            ctx);
        CHECK_EQ(nbc36_t_str(v, "id"), std::string("2968618"));
        CHECK_EQ(nbc36_t_str(v, "channel"),
                 std::string("nbclosangeles"));
        CHECK_EQ(nbc36_t_str(v, "channel_id"), std::string("KNBC"));
        CHECK_EQ(nbc36_t_str(v, "uploader"), std::string("NBC 4"));
        CHECK_EQ(nbc36_t_str(v, "title"), std::string("Fire Story"));
        CHECK_EQ(nbc36_t_str(v, "description"),
                 std::string("Fire summary"));
        CHECK_NEAR(nbc36_t_num(v, "timestamp"), 1661169600, 0.001);
        CHECK_NEAR(nbc36_t_num(v, "duration"), 112.513, 0.001);
        CHECK(v.find("is_live") && !v.find("is_live")->as_bool());
        // Direct mp4 (720p -> 1280 wide) + 2 hls + 1 SMIL mp4.
        CHECK_EQ(nbc36_t_arr(v, "formats"), size_t(4));
        const Value& direct = nbc36_t_at(v, "formats", 0);
        CHECK_EQ(nbc36_t_str(direct, "format_id"),
                 std::string("http-mp4"));
        CHECK_NEAR(nbc36_t_num(direct, "width"), 1280, 0.001);
        CHECK_NEAR(nbc36_t_num(direct, "height"), 720, 0.001);
        const Value& smil_mp4 = nbc36_t_at(v, "formats", 3);
        CHECK_EQ(nbc36_t_str(smil_mp4, "format_id"),
                 std::string("https-mp4"));
        // SMIL query carries fwSSID/mode.
        CHECK(nbc36_t_seen("fwsitesection=ss-id"));
        CHECK(nbc36_t_seen("mode=on-demand"));
    }
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://www.nbcboston.com/weather/live-stream/1111111/",
            ctx);
        CHECK_EQ(nbc36_t_str(v, "title"),
                 std::string("nbcboston livestream"));
        CHECK(v.find("is_live") && v.find("is_live")->as_bool());
        CHECK_EQ(nbc36_t_arr(v, "formats"), size_t(2));
        CHECK(nbc36_t_seen("mode=LIVE"));
    }
    {
        auto ctx = nbc36_ctx();
        CHECK_THROWS(nbc36_t_extract(
            "https://www.telemundoarizona.com/responde/no-video/"
            "2247002/",
            ctx));
    }
}

static void test_nbc_nbcu() {
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://www.bravotv.com/top-chef/season-16/episode-15/"
            "videos/the-winner-is",
            ctx);
        CHECK_EQ(nbc36_t_str(v, "id"), std::string("guid1"));
        CHECK_EQ(nbc36_t_str(v, "display_id"),
                 std::string("the-winner-is"));
        // Page metadata overlays theplatform metadata.
        CHECK_EQ(nbc36_t_str(v, "title"), std::string("The Winner Is"));
        CHECK_EQ(nbc36_t_str(v, "description"),
                 std::string("Bravo description"));
        CHECK_NEAR(nbc36_t_num(v, "duration"), 61, 0.001);
        CHECK_NEAR(nbc36_t_num(v, "timestamp"), 1706933106, 0.001);
        CHECK_EQ(nbc36_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/bravo.jpg"));
        CHECK_NEAR(nbc36_t_num(v, "season_number"), 16, 0.001);
        CHECK_NEAR(nbc36_t_num(v, "episode_number"), 15, 0.001);
        CHECK_EQ(nbc36_t_str(v, "episode"), std::string("Finale"));
        CHECK_EQ(nbc36_t_str(v, "series"), std::string("Top Chef"));
        // theplatform-only fields survive.
        CHECK_EQ(nbc36_t_str(v, "uploader"),
                 std::string("NBCU-BRAVO"));
        CHECK_EQ(nbc36_t_str(v, "media_type"),
                 std::string("Full Episode"));
        CHECK_NEAR(nbc36_t_num(v, "age_limit"), 10, 0.001);
        CHECK_EQ(nbc36_t_arr(v, "categories"), size_t(2));
        CHECK_EQ(nbc36_t_arr(v, "tags"), size_t(3));
        CHECK_EQ(nbc36_t_arr(v, "chapters"), size_t(2));
        CHECK_EQ(nbc36_t_arr(v, "formats"), size_t(2));
        const Value* subs = v.find("subtitles");
        CHECK(subs && subs->find("en") &&
              subs->find("en")->as_array().size() == 1);
        // Bravo: no _old_archive_ids upstream.
        CHECK(v.find("_old_archive_ids") == nullptr);
    }
    {
        auto ctx = nbc36_ctx();
        Value v = nbc36_t_extract(
            "https://www.syfy.com/face-off/season-13/episode-10/"
            "videos/keyed-up",
            ctx);
        CHECK_EQ(nbc36_t_str(v, "id"), std::string("syfy-guid"));
        CHECK_EQ(nbc36_t_str(v, "display_id"), std::string("keyed-up"));
        CHECK_EQ(nbc36_t_str(v, "title"), std::string("Keyed Up"));
        CHECK_EQ(nbc36_t_str(v, "series"), std::string("Face Off"));
        CHECK_NEAR(nbc36_t_num(v, "season_number"), 13, 0.001);
        CHECK_EQ(nbc36_t_arr(v, "formats"), size_t(2));
        CHECK_EQ(nbc36_t_arr(v, "_old_archive_ids"), size_t(1));
        CHECK_EQ(nbc36_t_at(v, "_old_archive_ids", 0).as_string(),
                 std::string("theplatform syfy-guid"));
        // DRM template path: {folders} substituted, placeholder auth
        // in the SMIL query.
        CHECK(nbc36_t_seen("folder1/folder2/master_hls.m3u8"));
        CHECK(nbc36_t_seen("auth=PLACEHOLDER_ADOBEPASS_AUTH"));
    }
    {
        auto ctx = nbc36_ctx();
        bool geo = false;
        try {
            nbc36_t_extract("https://www.oxygen.com/show/videos/"
                            "geo-clip",
                            ctx);
        } catch (const GeoRestrictedError& e) {
            geo = e.countries.size() == 1 && e.countries[0] == "US";
        }
        CHECK(geo);
    }
    {
        // DRM m3u8 with no non-DRM template: report_drm raises...
        auto ctx = nbc36_ctx();
        CHECK_THROWS(nbc36_t_extract(
            "https://www.bravotv.com/show/videos/drm-clip", ctx));
        // ...unless ignore_no_formats_error is set.
        auto ctx2 = nbc36_ctx(Value::object(
            {{"ignore_no_formats_error", Value(true)}}));
        Value v = nbc36_t_extract(
            "https://www.bravotv.com/show/videos/drm-clip", ctx2);
        CHECK_EQ(nbc36_t_arr(v, "formats"), size_t(2));
    }
}

static void run_nbc_tests() {
    test_nbc_dispatch();
    test_nbc_sports();
    test_nbc_news();
    test_nbc_olympics();
    test_nbc_stations();
    test_nbc_nbcu();
}

// ---- skyit test fragment for tests/test_extractors_group36.cpp ----
// Paste the fixtures + run_skyit_tests() into the group36 test file and
// call run_skyit_tests() from main(). Assumes test_common.hpp CHECK /
// CHECK_EQ / CHECK_NEAR / CHECK_THROWS and `using namespace ytdlp;`.
// Dispatch goes through a local registry built from
// register_group36_extractors() (declared below) in the proposed
// registration order, so the fragment also works before the
// coordinator wires group36 into all_extractors(); after wiring, the
// local dispatch can be swapped for find_extractor/extract_url.
// Fixtures are the same canned JSON/pages as
// group36_draft_skyit_oracle.py; expected values are from that oracle.
// The fetcher serves everything from memory; no real site is
// contacted (sky.it / tv8.it / cielotv.it URLs are only dispatch keys
// and fixture keys). Unknown URLs return nullopt, so a missing
// fixture fails loudly instead of silently passing. Query params are
// appended to the request URL before substring matching, and every
// request URL is logged (skyit_seen_urls) for token/query assertions.
//
// Fixture URLs the fetcher expects (substring-matched, query appended):
//   apid.sky.it/vdp/v1/getVideoData?caller=sky&id={631227,631228,
//       499240,630529,788962,789222,999001,999002,999003}&token=PLACEHOLDER_*
//   apid.sky.it/vdp/v1/getLivestream?id={1,7}
//   tv8.it/api/getStreaming (404 when skyit_t_metadata_fail is set)
//   cdn.example.com/sky/{vod,live}.m3u8
//   sport.sky.it/.../2022/11/03/brozovic-inter-news (data-videoid)
//   sport.sky.it/.../2022/11/03/no-video-here (no data-videoid)
//   tg24.sky.it/mondo/2020/11/22/australia-squalo-uccide-uomo
//   arte.sky.it/video/oliviero-toscani-788962 (embedUrl)
//   cielotv.it/video/Il-lunedi-e-sempre-un-dramma.html (videoId)
//   video.sky.it/diretta/{tg24,empty,nope} (__NEXT_DATA__ variants)
//   tv8.it/intrattenimento/tv8-gialappas-night (__NEXT_DATA__ cards)
//   tv8.it/sport/empty-show (__NEXT_DATA__ with empty data)
//
// Standalone draft check (not part of the merged test file):
//   g++ -std=c++17 -DSKYIT_DRAFT_STANDALONE_MAIN -I<tree>/src
//       -I<tree>/tests group36_draft_skyit.cpp
//       group36_draft_skyit_test.cpp -L<tree>/build -lytdlp_cpp
//       -lcrypto -o /tmp/test_skyit_draft




static bool skyit_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string skyit_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static bool skyit_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static double skyit_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static bool skyit_t_bool(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_bool() && p->as_bool();
}
static size_t skyit_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& skyit_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Local registry in the proposed registration order (see draft bottom).
static std::vector<std::shared_ptr<InfoExtractor>>& skyit_registry() {
    static std::vector<std::shared_ptr<InfoExtractor>> reg = [] {
        std::vector<std::shared_ptr<InfoExtractor>> out;
        register_group36_extractors(out);
        return out;
    }();
    return reg;
}
static InfoExtractor* skyit_find(const std::string& url) {
    for (auto& ie : skyit_registry())
        if (ie->suitable(url)) return ie.get();
    return nullptr;
}
static std::string skyit_key_of(const char* url) {
    InfoExtractor* ie = skyit_find(url);
    return ie ? ie->ie_key() : std::string("<none>");
}
static Value skyit_extract(const std::string& url, ExtractContext& ctx) {
    InfoExtractor* ie = skyit_find(url);
    if (!ie) throw UnsupportedError(url);
    return ie->real_extract(url, ctx);
}

// Request log for query/token assertions (reset by skyit_ctx()).
static std::vector<std::string> skyit_seen_urls;
static bool skyit_t_metadata_fail = false;
static bool skyit_seen_contains(const std::string& sub) {
    for (const auto& u : skyit_seen_urls)
        if (skyit_t_contains(u, sub)) return true;
    return false;
}

static const char* kSkyitVodM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=4000000,RESOLUTION=1920x1080\n"
    "vod1080.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
    "vod720.m3u8\n";
static const char* kSkyitLiveM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=3000000,RESOLUTION=1280x720\n"
    "live720.m3u8\n";

static ExtractContext skyit_ctx() {
    skyit_seen_urls.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k + "=" + v;
        skyit_seen_urls.push_back(u);
        auto mk = [&](const char* c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) { return skyit_t_contains(u, sub); };

        // --- getVideoData (SkyItPlayer) ---
        if (has("getVideoData") && has("id=631227"))
            return mk(R"J({"type":"vod","title":"Uomo ucciso da uno squalo in Australia","hls_url":"https://cdn.example.com/sky/vod.m3u8","video_still":"","video_still_medium":"https://video.sky.it/still/medium.jpg","thumb":"https://video.sky.it/still/thumb.jpg","short_desc":"Shark desc","create_date":"2020-11-22 12:03:12","duration_sec":26,"duration":"0:26"})J");
        if (has("getVideoData") && has("id=631228"))
            return mk(R"J({"title":"Second video","hls_url":"https://cdn.example.com/sky/vod.m3u8","thumb":"https://video.sky.it/still/only-thumb.jpg","short_desc":"","duration_sec":0,"duration":"1:02:03"})J");
        if (has("getVideoData") && has("id=999001"))
            return mk(R"J({"geob":true})J");
        if (has("getVideoData") && has("id=999002"))
            return mk(R"J({"type":"live","geoblock":1})J");
        if (has("getVideoData") && has("id=999003"))
            return mk(R"J({})J");
        // Chained player ids from the page/video extractors: reuse the
        // main VOD payload so the full chain can be exercised.
        if (has("getVideoData"))
            return mk(R"J({"type":"vod","title":"Uomo ucciso da uno squalo in Australia","hls_url":"https://cdn.example.com/sky/vod.m3u8","video_still_medium":"https://video.sky.it/still/medium.jpg","short_desc":"Shark desc","create_date":"2020-11-22 12:03:12","duration_sec":26})J");
        // --- getLivestream ---
        if (has("getLivestream") && has("id=1"))
            return mk(R"J({"type":"live","title":"Diretta TG24","streaming_url":"https://cdn.example.com/sky/live.m3u8","short_desc":"Guarda la diretta streaming di SkyTg24.","create_date":"2022-11-03 10:00:00"})J");
        if (has("getLivestream") && has("id=7"))
            return mk(R"J({"type":"live","title":"TV8 Live (stream)","streaming_url":"https://cdn.example.com/sky/live.m3u8","short_desc":"Stream desc"})J");
        // --- TV8 live metadata ---
        if (has("tv8.it/api/getStreaming")) {
            if (skyit_t_metadata_fail) return std::nullopt;
            return mk(R"J({"info":{"title":{"text":"TV8 Live Now"},"description":{"html":"<p>Watch &amp; enjoy</p>"}}})J");
        }
        // --- manifests ---
        if (has("cdn.example.com/sky/vod.m3u8")) return mk(kSkyitVodM3u8);
        if (has("cdn.example.com/sky/live.m3u8")) return mk(kSkyitLiveM3u8);
        // --- SkyIt / SkyItArte / CieloTVIt pages ---
        if (has("sport.sky.it/calcio/serie-a/2022/11/03/brozovic-inter-news"))
            return mk(R"J(<html><div data-videoid="789222"></div></html>)J");
        if (has("sport.sky.it/calcio/2022/11/03/no-video-here"))
            return mk(R"J(<html><p>no video</p></html>)J");
        if (has("tg24.sky.it/mondo/2020/11/22/australia-squalo-uccide-uomo"))
            return mk(R"J(<html><div data-videoid="631227"></div></html>)J");
        if (has("arte.sky.it/video/oliviero-toscani-788962"))
            return mk(R"J(<html><script>{"embedUrl": "//player.sky.it/player/external.html?id=788962&domain=skyarte"}</script></html>)J");
        if (has("cielotv.it/video/Il-lunedi-e-sempre-un-dramma.html"))
            return mk(R"J(<html><script>var videoId = "499240";</script></html>)J");
        // --- SkyItVideoLive pages ---
        if (has("video.sky.it/diretta/tg24"))
            return mk(R"J(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"initialState":{"livePage":{"content":{"asset_id":1}}}}}</script></html>)J");
        if (has("video.sky.it/diretta/empty"))
            return mk(R"J(<html><script id="__NEXT_DATA__" type="application/json">{"props":{}}</script></html>)J");
        if (has("video.sky.it/diretta/nope"))
            return mk(R"J(<html><p>no next data</p></html>)J");
        // --- TV8ItPlaylist pages ---
        if (has("tv8.it/intrattenimento/tv8-gialappas-night"))
            return mk(R"J(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"data":{"lastContent":{"cards":[{"href":"/video/foo-123","extraData":{"videoDesc":"Desc one","asset_id":"123"},"image":{"src":"https://static.sky.it/1.jpg"},"title":{"typography":{"text":"Title one"}}},{"href":"https://www.tv8.it/video/bar-456","extraData":{"videoDesc":999,"asset_id":456},"image":{"src":"/relative.jpg"},"title":{"typography":{"text":"Title two"}}},{"href":""},{"extraData":{}},"junk"]},"card":{"desktop":{"description":{"html":"<p>Show &amp; desc</p>"},"image":{"src":"https://static.sky.it/show.jpg"},"title":{"text":"Tv8 Gialappa's Night"}}}}}}}</script></html>)J");
        if (has("tv8.it/sport/empty-show"))
            return mk(R"J(<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"data":{}}}}</script></html>)J");
        return std::nullopt;
    };
    return make_context(fetch, Value::object({}), nullptr, nullptr);
}

static void run_skyit_tests() {
    // ---- dispatch / registration order (load-bearing, see draft) ----
    CHECK_EQ(skyit_registry().size(), size_t(18));  // 9 nbc + 9 skyit
    CHECK_EQ(skyit_key_of("https://www.cielotv.it/video/Il-lunedi-e-sempre-un-dramma.html"),
             std::string("CieloTVIt"));
    CHECK_EQ(skyit_key_of("https://arte.sky.it/video/oliviero-toscani-788962"),
             std::string("SkyItArte"));
    CHECK_EQ(skyit_key_of("https://sport.sky.it/calcio/serie-a/2022/11/03/brozovic-inter-news"),
             std::string("SkyIt"));
    CHECK_EQ(skyit_key_of("https://tg24.sky.it/mondo/2020/11/22/australia-squalo-uccide-uomo"),
             std::string("SkyIt"));
    CHECK_EQ(skyit_key_of("https://player.sky.it/player/external.html?id=631227&domain=sky"),
             std::string("SkyItPlayer"));
    CHECK_EQ(skyit_key_of("https://player.sky.it/player/social.html?domain=cielo&id=499240"),
             std::string("SkyItPlayer"));
    CHECK_EQ(skyit_key_of("https://video.sky.it/news/mondo/video/uomo-ucciso-631227"),
             std::string("SkyItVideo"));
    CHECK_EQ(skyit_key_of("https://xfactor.sky.it/video/x-factor-2020-replay-615820"),
             std::string("SkyItVideo"));
    CHECK_EQ(skyit_key_of("https://masterchef.sky.it/video/masterchef-9-562831"),
             std::string("SkyItVideo"));
    CHECK_EQ(skyit_key_of("https://video.sky.it/diretta/tg24"),
             std::string("SkyItVideoLive"));
    CHECK_EQ(skyit_key_of("https://www.tv8.it/video/ogni-mattina-630529"),
             std::string("TV8It"));
    CHECK_EQ(skyit_key_of("https://www.tv8.it/video/964361"),
             std::string("TV8It"));
    // showvideo matches TV8It and TV8ItPlaylist; TV8It is first:
    CHECK_EQ(skyit_key_of("https://www.tv8.it/showvideo/foo-123"),
             std::string("TV8It"));
    CHECK_EQ(skyit_key_of("https://tv8.it/streaming"),
             std::string("TV8ItLive"));
    // unanchored live pattern wins over playlist:
    CHECK_EQ(skyit_key_of("https://tv8.it/streaming/extra"),
             std::string("TV8ItLive"));
    CHECK_EQ(skyit_key_of("https://tv8.it/intrattenimento/tv8-gialappas-night"),
             std::string("TV8ItPlaylist"));
    CHECK_EQ(skyit_key_of("https://tv8.it/sport/uefa-europa-league"),
             std::string("TV8ItPlaylist"));
    CHECK_EQ(skyit_key_of("https://tv8.it/vide/abc"),
             std::string("TV8ItPlaylist"));
    // (?!video) trie: no extractor at all:
    CHECK_EQ(skyit_key_of("https://tv8.it/video/abc"), std::string("<none>"));
    CHECK_EQ(skyit_key_of("https://tv8.it/videos/abc"), std::string("<none>"));

    // ---- SkyItPlayer: full parse + token slot selection ----
    {
        auto ctx = skyit_ctx();
        Value v = skyit_extract(
            "https://player.sky.it/player/external.html?id=631227&domain=sky",
            ctx);
        CHECK_EQ(skyit_t_str(v, "id"), std::string("631227"));
        CHECK_EQ(skyit_t_str(v, "title"),
                 std::string("Uomo ucciso da uno squalo in Australia"));
        // video_still="" is skipped by dict_get, medium wins:
        CHECK_EQ(skyit_t_str(v, "thumbnail"),
                 std::string("https://video.sky.it/still/medium.jpg"));
        CHECK_EQ(skyit_t_str(v, "description"), std::string("Shark desc"));
        CHECK_NEAR(skyit_t_num(v, "timestamp"), 1606046592, 0.5);
        CHECK_NEAR(skyit_t_num(v, "duration"), 26, 0.5);
        CHECK(skyit_t_has(v, "is_live") && !skyit_t_bool(v, "is_live"));
        CHECK_EQ(skyit_t_arr(v, "formats"), size_t(2));
        CHECK_EQ(skyit_t_str(skyit_t_at(v, "formats", 0), "ext"),
                 std::string("mp4"));
        CHECK(skyit_seen_contains(
            "getVideoData?caller=sky&id=631227&token=PLACEHOLDER_TOKEN_SKY"));
    }
    {
        // domain=cielo selects the cielo token slot:
        auto ctx = skyit_ctx();
        Value v = skyit_extract(
            "https://player.sky.it/player/social.html?domain=cielo&id=631227",
            ctx);
        CHECK_EQ(skyit_t_str(v, "id"), std::string("631227"));
        CHECK(skyit_seen_contains("token=PLACEHOLDER_TOKEN_CIELO"));
    }
    {
        // unknown / absent domain falls back to the sky token slot:
        auto ctx = skyit_ctx();
        skyit_extract(
            "https://player.sky.it/player/external.html?id=631227&domain=nope",
            ctx);
        CHECK(skyit_seen_contains("token=PLACEHOLDER_TOKEN_SKY"));
        auto ctx2 = skyit_ctx();
        skyit_extract("https://player.sky.it/player/external.html?id=631227",
                      ctx2);
        CHECK(skyit_seen_contains("token=PLACEHOLDER_TOKEN_SKY"));
    }
    {
        // duration_sec=0 falls through to parse_duration('1:02:03');
        // empty short_desc / missing create_date are dropped:
        auto ctx = skyit_ctx();
        Value v = skyit_extract(
            "https://player.sky.it/player/external.html?id=631228", ctx);
        CHECK_EQ(skyit_t_str(v, "thumbnail"),
                 std::string("https://video.sky.it/still/only-thumb.jpg"));
        CHECK(!skyit_t_has(v, "description"));
        CHECK(!skyit_t_has(v, "timestamp"));
        CHECK_NEAR(skyit_t_num(v, "duration"), 3723, 0.5);
    }
    {
        // geo flags (vod 'geob', live 'geoblock') raise GeoRestricted:
        auto ctx = skyit_ctx();
        bool geo = false;
        try {
            skyit_extract(
                "https://player.sky.it/player/external.html?id=999001", ctx);
        } catch (const GeoRestrictedError& e) {
            geo = e.countries == std::vector<std::string>{"IT"};
        }
        CHECK(geo);
        auto ctx2 = skyit_ctx();
        CHECK_THROWS(skyit_extract(
            "https://player.sky.it/player/external.html?id=999002", ctx2));
        // no hls_url and no geo flag: guarded ExtractorError:
        auto ctx3 = skyit_ctx();
        CHECK_THROWS(skyit_extract(
            "https://player.sky.it/player/external.html?id=999003", ctx3));
    }

    // ---- url_result extractors: SkyItVideo / TV8It (+ chain) ----
    {
        auto ctx = skyit_ctx();
        Value v = skyit_extract(
            "https://video.sky.it/news/mondo/video/uomo-ucciso-631227", ctx);
        CHECK_EQ(skyit_t_str(v, "_type"), std::string("url"));
        CHECK_EQ(skyit_t_str(v, "ie_key"), std::string("SkyItPlayer"));
        CHECK_EQ(skyit_t_str(v, "id"), std::string("631227"));
        CHECK_EQ(skyit_t_str(v, "url"),
                 std::string("https://player.sky.it/player/external.html"
                             "?id=631227&domain=sky"));
        CHECK(skyit_seen_urls.empty());  // no fetch for url_result
    }
    {
        auto ctx = skyit_ctx();
        Value v = skyit_extract(
            "https://www.tv8.it/video/ogni-mattina-630529", ctx);
        CHECK_EQ(skyit_t_str(v, "ie_key"), std::string("SkyItPlayer"));
        CHECK_EQ(skyit_t_str(v, "url"),
                 std::string("https://player.sky.it/player/external.html"
                             "?id=630529&domain=mtv8"));
        // chain into the player: mtv8 token slot is selected:
        Value full = skyit_extract(skyit_t_str(v, "url"), ctx);
        CHECK_EQ(skyit_t_str(full, "id"), std::string("630529"));
        CHECK(skyit_seen_contains("token=PLACEHOLDER_TOKEN_MTV8"));
    }

    // ---- page extractors: SkyIt / SkyItArte / CieloTVIt ----
    {
        auto ctx = skyit_ctx();
        Value v = skyit_extract(
            "https://sport.sky.it/calcio/serie-a/2022/11/03/brozovic-inter-news",
            ctx);
        CHECK_EQ(skyit_t_str(v, "url"),
                 std::string("https://player.sky.it/player/external.html"
                             "?id=789222&domain=sky"));
        auto ctx2 = skyit_ctx();
        CHECK_THROWS(skyit_extract(
            "https://sport.sky.it/calcio/2022/11/03/no-video-here", ctx2));
    }
    {
        auto ctx = skyit_ctx();
        Value v = skyit_extract(
            "https://arte.sky.it/video/oliviero-toscani-788962", ctx);
        CHECK_EQ(skyit_t_str(v, "url"),
                 std::string("https://player.sky.it/player/external.html"
                             "?id=788962&domain=skyarte"));
        Value full = skyit_extract(skyit_t_str(v, "url"), ctx);
        CHECK_EQ(skyit_t_str(full, "id"), std::string("788962"));
        CHECK(skyit_seen_contains("token=PLACEHOLDER_TOKEN_SKYARTE"));
    }
    {
        auto ctx = skyit_ctx();
        Value v = skyit_extract(
            "https://www.cielotv.it/video/Il-lunedi-e-sempre-un-dramma.html",
            ctx);
        CHECK_EQ(skyit_t_str(v, "url"),
                 std::string("https://player.sky.it/player/external.html"
                             "?id=499240&domain=cielo"));
        Value full = skyit_extract(skyit_t_str(v, "url"), ctx);
        CHECK_EQ(skyit_t_str(full, "id"), std::string("499240"));
        CHECK(skyit_seen_contains("token=PLACEHOLDER_TOKEN_CIELO"));
    }

    // ---- SkyItVideoLive ----
    {
        auto ctx = skyit_ctx();
        Value v = skyit_extract("https://video.sky.it/diretta/tg24", ctx);
        CHECK_EQ(skyit_t_str(v, "id"), std::string("1"));
        CHECK_EQ(skyit_t_str(v, "title"), std::string("Diretta TG24"));
        CHECK(skyit_t_bool(v, "is_live"));
        CHECK_NEAR(skyit_t_num(v, "timestamp"), 1667469600, 0.5);
        CHECK(!skyit_t_has(v, "duration"));
        CHECK_EQ(skyit_t_arr(v, "formats"), size_t(1));
        CHECK(skyit_seen_contains("getLivestream?id=1"));
        auto ctx2 = skyit_ctx();
        CHECK_THROWS(skyit_extract("https://video.sky.it/diretta/empty", ctx2));
        auto ctx3 = skyit_ctx();
        CHECK_THROWS(skyit_extract("https://video.sky.it/diretta/nope", ctx3));
    }

    // ---- TV8ItLive: metadata merge + metadata failure ----
    {
        skyit_t_metadata_fail = false;
        auto ctx = skyit_ctx();
        Value v = skyit_extract("https://tv8.it/streaming", ctx);
        CHECK_EQ(skyit_t_str(v, "id"), std::string("tv8"));
        CHECK(skyit_t_bool(v, "is_live"));
        CHECK_EQ(skyit_t_str(v, "title"), std::string("TV8 Live Now"));
        CHECK_EQ(skyit_t_str(v, "description"),
                 std::string("Watch & enjoy"));
        CHECK_EQ(skyit_t_arr(v, "formats"), size_t(1));
        CHECK(skyit_seen_contains("getLivestream?id=7"));
        CHECK(skyit_seen_contains("tv8.it/api/getStreaming"));
    }
    {
        // metadata fetch fails (fatal=False): livestream fields kept
        // (upstream crashes on **None here; see draft deviation note):
        skyit_t_metadata_fail = true;
        auto ctx = skyit_ctx();
        Value v = skyit_extract("https://tv8.it/streaming", ctx);
        CHECK_EQ(skyit_t_str(v, "title"), std::string("TV8 Live (stream)"));
        CHECK_EQ(skyit_t_str(v, "description"), std::string("Stream desc"));
        skyit_t_metadata_fail = false;
    }

    // ---- TV8ItPlaylist ----
    {
        auto ctx = skyit_ctx();
        Value v = skyit_extract(
            "https://tv8.it/intrattenimento/tv8-gialappas-night", ctx);
        CHECK_EQ(skyit_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(skyit_t_str(v, "id"), std::string("tv8-gialappas-night"));
        CHECK_EQ(skyit_t_str(v, "title"),
                 std::string("Tv8 Gialappa's Night"));
        CHECK_EQ(skyit_t_str(v, "description"), std::string("Show & desc"));
        CHECK_EQ(skyit_t_str(v, "thumbnail"),
                 std::string("https://static.sky.it/show.jpg"));
        // empty-href / no-href / non-object cards are skipped:
        CHECK_EQ(skyit_t_arr(v, "entries"), size_t(2));
        const Value& e0 = skyit_t_at(v, "entries", 0);
        CHECK_EQ(skyit_t_str(e0, "_type"), std::string("url"));
        CHECK_EQ(skyit_t_str(e0, "ie_key"), std::string("TV8It"));
        CHECK_EQ(skyit_t_str(e0, "url"),
                 std::string("https://tv8.it/video/foo-123"));
        CHECK_EQ(skyit_t_str(e0, "id"), std::string("123"));
        CHECK_EQ(skyit_t_str(e0, "title"), std::string("Title one"));
        CHECK_EQ(skyit_t_str(e0, "description"), std::string("Desc one"));
        CHECK_EQ(skyit_t_str(e0, "thumbnail"),
                 std::string("https://static.sky.it/1.jpg"));
        const Value& e1 = skyit_t_at(v, "entries", 1);
        CHECK_EQ(skyit_t_str(e1, "url"),
                 std::string("https://www.tv8.it/video/bar-456"));
        CHECK_EQ(skyit_t_str(e1, "title"), std::string("Title two"));
        // numeric asset_id/videoDesc dropped by {str} traverse;
        // relative image src dropped by url_or_none:
        CHECK(!skyit_t_has(e1, "id"));
        CHECK(!skyit_t_has(e1, "description"));
        CHECK(!skyit_t_has(e1, "thumbnail"));
    }
    {
        auto ctx = skyit_ctx();
        Value v = skyit_extract("https://tv8.it/sport/empty-show", ctx);
        CHECK_EQ(skyit_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(skyit_t_str(v, "id"), std::string("empty-show"));
        CHECK_EQ(skyit_t_arr(v, "entries"), size_t(0));
        CHECK(!skyit_t_has(v, "title"));
    }
}

int main() {
    run_nbc_tests();
    run_skyit_tests();
    return test_finish("extractors_group36");
}
