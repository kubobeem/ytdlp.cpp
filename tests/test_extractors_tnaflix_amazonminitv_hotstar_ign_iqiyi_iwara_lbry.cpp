// Tests for name-based batch 2. Canned fixtures only.
#include "extractors_tnaflix_amazonminitv_hotstar_ign_iqiyi_iwara_lbry.hpp"

// DRAFT tests for batch2 part A: tnaflix.py + amazonminitv.py.
// Canned fixtures only; no real site is contacted.
// Fixtures/expected values mirror batch2_draft_a_oracle.py.
//
// Coordinator: paste into the batch2 test file as a self-contained
// section (all names a_/Tnaflix/AmazonMiniTV-prefixed to avoid
// collisions with part B) and call
// run_a_tnaflix_amazonminitv_tests() from main(). Registration
// order is not load-bearing for these seven classes (disjoint
// hosts/prefixes; see batch2_draft_a.cpp header), and the
// dispatch checks pin the registration set/order either way.
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH2_A_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch2_draft_a.cpp batch2_draft_a_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch2_a
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch2_draft_a.cpp (coordinator: group header).
void register_tnaflix_amazonminitv_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool a_t_contains(const std::string& s,
                         const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool a_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string a_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double a_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1;
}
static size_t a_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& a_t_at(const Value& v, const char* k,
                           size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log ("url|vid=..|data=..|q:k=v,..|h:k=v,..") +
// warnings (reset by a_t_ctx()).
static std::vector<std::string> a_seen;
static std::vector<std::string> a_warnings;
static int a_t_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : a_seen)
        if (a_t_contains(u, sub)) ++n;
    return n;
}
static bool a_t_seen_any(const std::string& sub) {
    return a_t_seen_count(sub) > 0;
}

static const char* kAMiniTVMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\","
    "NAME=\"English\",LANGUAGE=\"en\","
    "URI=\"https://cdn.example.com/minitv/subs/en.m3u8\"\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/minitv/720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/minitv/360.m3u8\n";
static const char* kAMiniTVMpd =
    "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
    "mediaPresentationDuration=\"PT846S\" type=\"static\">\n"
    "  <Period>\n"
    "    <AdaptationSet mimeType=\"video/mp4\" lang=\"und\">\n"
    "      <Representation id=\"v1\" bandwidth=\"4200000\" "
    "width=\"1280\" height=\"720\" codecs=\"avc1.640028\">\n"
    "        <BaseURL>https://cdn.example.com/minitv/dash/"
    "v720.mp4</BaseURL>\n"
    "      </Representation>\n"
    "    </AdaptationSet>\n"
    "  </Period>\n"
    "</MPD>\n";

static ExtractContext a_t_ctx() {
    a_seen.clear();
    a_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        std::string log = u + "|vid=" + req.video_id.value_or("");
        if (req.data) log += "|data=" + *req.data;
        for (const auto& [k, v] : req.query)
            log += "|q:" + k + "=" + v;
        for (const auto& [k, v] : req.headers)
            log += "|h:" + k + "=" + v;
        a_seen.push_back(log);
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return a_t_contains(u, sub);
        };
        std::string data = req.data.value_or("");
        auto data_has = [&](const char* sub) {
            return a_t_contains(data, sub);
        };

        // --- amazonminitv ---
        if (u == "https://www.amazon.in/minitv")
            return mk("<html>guest session</html>");
        if (has("/minitv/api/web/prs")) {
            auto q = req.query.find("contentId");
            std::string asin =
                q == req.query.end() ? "" : q->second;
            if (a_t_contains(asin, "75fe3a75"))
                return mk(
                    R"J({"playbackAssets":{"hls":{"manifestUrl":"https://cdn.example.com/minitv/master.m3u8"},"dash":{"manifestUrl":"https://cdn.example.com/minitv/manifest.mpd"},"smooth":{"manifestUrl":"https://cdn.example.com/minitv/smooth.ism"},"empty":{}}})J");
            if (a_t_contains(asin, "280d2564"))
                return mk(
                    R"J({"playbackAssets":{"hls":{"manifestUrl":"https://cdn.example.com/minitv/missing.m3u8"}}})J");
            if (a_t_contains(asin, "aaaa1111"))
                return mk(
                    R"J({"errors":[{"message":"boom"}]})J");
            if (a_t_contains(asin, "bbbb2222"))
                return mk(R"J({})J");
            return std::nullopt;
        }
        if (has("/minitv/api/web/graphql")) {
            if (data_has("\"operationName\":\"content\"") &&
                data_has("75fe3a75"))
                return mk(
                    R"J({"data":{"content":{"contentId":"amzn1.dv.gti.75fe3a75-b8fe-4499-8100-5c9424344840","vodType":"EPISODE","name":"May I Kiss You?","images":{"poster":"https://img.example.com/poster.jpg","banner":"https://img.example.com/banner.png"},"description":{"synopsis":"A synopsis","contentLengthInSeconds":846},"publicReleaseDateUTC":1644710400000,"audioTracks":["Hindi","English"],"seasonId":"amzn1.dv.gti.20331016-d9b9-4968-b991-c89fa4927a36","seriesId":"amzn1.dv.gti.56521d46-b040-4fd5-872e-3e70476a04b0","seriesName":"Couple Goals","seasonNumber":3,"episodeNumber":2,"timecode":{"endCreditsTime":800500}}}})J");
            if (data_has("\"operationName\":\"content\"") &&
                data_has("280d2564"))
                return mk(
                    R"J({"data":{"content":{"contentId":"amzn1.dv.gti.280d2564-584f-452f-9c98-7baf906e01ab","vodType":"MOVIE","name":"Jahaan","images":{},"description":{"synopsis":"Movie synopsis","contentLengthInSeconds":783},"publicReleaseDateUTC":1647475200000,"audioTracks":["Hindi"]}}})J");
            if (data_has("\"operationName\":\"getEpisodes\"") &&
                data_has("0aa996eb"))
                return mk(
                    R"J({"data":{"getEpisodes":{"episodes":[{"contentId":"amzn1.dv.gti.75fe3a75-b8fe-4499-8100-5c9424344840"},{"contentId":"amzn1.dv.gti.280d2564-584f-452f-9c98-7baf906e01ab"}]}}})J");
            if (data_has("\"operationName\":\"getEpisodes\"") &&
                data_has("eeee1111"))
                return mk(
                    R"J({"data":{"getEpisodes":{"episodes":[]}}})J");
            if (data_has("\"operationName\":\"getEpisodes\"") &&
                data_has("ffff1111"))
                return mk(R"J({"data":{"getEpisodes":{}}})J");
            if (data_has("\"operationName\":\"getSeasons\"") &&
                data_has("56521d46"))
                return mk(
                    R"J({"data":{"getSeasons":{"seasons":[{"seasonId":"amzn1.dv.gti.20331016-d9b9-4968-b991-c89fa4927a36"},{"seasonId":"amzn1.dv.gti.0aa996eb-6a1b-4886-a342-387fbd2f1db0"}]}}})J");
            if (data_has("\"operationName\":\"getSeasons\"") &&
                data_has("eeee2222"))
                return mk(
                    R"J({"data":{"getSeasons":{"seasons":[]}}})J");
            return std::nullopt;
        }
        if (has("cdn.example.com/minitv/master.m3u8"))
            return mk(kAMiniTVMasterM3u8);
        if (has("cdn.example.com/minitv/manifest.mpd"))
            return mk(kAMiniTVMpd);
        // cdn.example.com/minitv/missing.m3u8: fetch failure
        // (fatal=False upstream).

        // --- tnaflix config XML ---
        if (has("cdn-fck.tnaflix.com/tnaflix/VKEY123.fid"))
            return mk(
                "<config>"
                "<videoLink>https://cdn.example.com/tna/main.mp4"
                "?a=1&amp;b=2</videoLink>"
                "<videoConfig><type>mp4</type></videoConfig>"
                "<quality>"
                "<item><videoLink>//cdn.example.com/tna/720.mp4"
                "</videoLink><res>720p</res></item>"
                "<item><videoLink>https://cdn.example.com/tna/"
                "hd.mp4</videoLink><res>HD</res></item>"
                "<item><res>360p</res></item>"
                "</quality>"
                "<timeline><imagePattern>"
                "//img.example.com/thumb-#.jpg</imagePattern>"
                "<imageFirst>1</imageFirst>"
                "<imageLast>3</imageLast>"
                "<imageWidth>160</imageWidth>"
                "<imageHeight>90</imageHeight></timeline>"
                "<startThumb>//img.example.com/start.jpg"
                "</startThumb>"
                "</config>");
        if (has("cdn-fck.tnaflix.com/tnaflix/BADKEY.fid"))
            return mk(
                "<config><timeline>"
                "<imagePattern>https://img.example.com/t-#.jpg"
                "</imagePattern><imageFirst>5</imageFirst>"
                "<imageLast>2</imageLast></timeline>"
                "<startThumb>https://img.example.com/only.jpg"
                "</startThumb></config>");
        if (has("cfg.example.com/moviefap.xml"))
            return mk(
                "<config>"
                "<videoLink>https://cdn.example.com/mf/movie.fid"
                "</videoLink>"
                "<videoConfig><type>fid</type></videoConfig>"
                "<rolloverBarImage>"
                "<pattern>https://img.example.com/mf-#.jpg"
                "</pattern><first>0</first><last>1</last>"
                "</rolloverBarImage>"
                "<startThumb>https://img.example.com/mf-start.jpg"
                "</startThumb>"
                "</config>");
        if (has("cfg.example.com/input-config.xml"))
            return mk("<config></config>");
        if (has("cfg.example.com/quoted.xml"))
            return mk(
                "<config><startThumb>"
                "https://img.example.com/quoted.jpg"
                "</startThumb></config>");
        if (has("cfg.example.com/hidden-config.xml"))
            return mk("<config></config>");
        if (has("cfg.example.com/bad.xml"))
            return mk("not xml <<<");

        // --- tnaflix pages ---
        if (has("tnaflix.com/teen-porn/Educational-xxx-video/"
                "video6538"))
            return mk(
                "<html><head><title>Educational xxx video "
                "(G Spot) - TNAFlix Porn Videos</title>"
                "<meta name=\"duration\" content=\"2:44\">"
                "</head><body>"
                "<div>Description:</div>A description<"
                "<span>by <a href=\"/profile/bobwhite39\">"
                "bobwhite39</a></span>"
                "<div><span>Categories:</span>"
                "Amateur, Teen </div>"
                "<input type=\"hidden\" name=\"vkey\" "
                "value=\"VKEY123\">"
                "<input type=\"hidden\" name=\"nkey\" "
                "value=\"NKEY456\">"
                "</body></html>");
        if (has("tnaflix.com/cat/slug/video111"))
            return mk(
                "<html><head><title>Sparse - TNAFlix.com</title>"
                "</head><body>"
                "<input type=\"text\" name=\"config\" "
                "value=\"//cfg.example.com/input-config.xml\">"
                "</body></html>");
        if (has("tnaflix.com/cat/slug/video222"))
            return mk(
                "<html><head><title>Quoted - TNAFlix.com</title>"
                "</head><body><script>"
                "config = '//cfg.example.com/quoted.xml';"
                "</script></body></html>");
        if (has("tnaflix.com/cat/slug/video333"))
            return mk(
                "<html><head><title>Hidden - TNAFlix.com</title>"
                "</head><body>"
                "<input type=\"hidden\" "
                "value=\"https://cfg.example.com/"
                "hidden-config.xml\" name=\"config\">"
                "</body></html>");
        if (has("tnaflix.com/cat/slug/video555"))
            return mk(
                "<html><head><title>BadTimeline - TNAFlix.com"
                "</title></head><body>"
                "<input type=\"hidden\" name=\"vkey\" "
                "value=\"BADKEY\">"
                "<input type=\"hidden\" name=\"nkey\" "
                "value=\"NKEY789\">"
                "</body></html>");
        if (has("moviefap.com/videos/be9867c9416c19f54a4a/"))
            return mk(
                "<html><body><script>"
                "flashvars.config = escape(\"https://cfg."
                "example.com/moviefap.xml\");"
                "</script>"
                "<input type=\"hidden\" name=\"title\" "
                "value=\"Movie Title\">"
                "<input type=\"hidden\" name=\"description\" "
                "value=\"Movie description\">"
                "<input type=\"hidden\" name=\"username\" "
                "value=\"darvinfred06\">"
                "<br>Views <strong>12,345</strong>"
                "<span id=\"comCount\">67</span>"
                "Current Rating <br> <strong>4.5</strong>"
                "<div id=\"vid_info\"><div>Categories:</div>"
                "Amateur, Masturbation<br></div>"
                "</body></html>");
        if (has("moviefap.com/videos/deadbeef/"))
            return mk(
                "<html><body><script>"
                "flashvars.config = escape(\"https://cfg."
                "example.com/bad.xml\");"
                "</script></body></html>");

        // --- empflix ajax + pages ---
        if (has("empflix.com/ajax/video-player/33051"))
            return mk(
                R"J({"html":"<div data-poster=\"//img.example.com/poster.jpg\"><source src=\"//cdn.example.com/emp/movie-720p.mp4\"><source src=\"https://cdn.example.com/emp/plain.mp4\"></div>"})J");
        if (has("empflix.com/ajax/video-player/33052"))
            return mk(R"J({"html":""})J");
        if (has("empflix.com/ajax/video-player/444"))
            return mk(R"J([1,2])J");
        if (has("empflix.com/amateur-porn/Some-Slug/video33051"))
            return mk(
                "<html><head>"
                "<script type=\"application/ld+json\">"
                "{\"@context\":\"https://schema.org\","
                "\"@type\":\"VideoObject\","
                "\"name\":\"LD Title &amp; Co\","
                "\"description\":\"LD description\","
                "\"duration\":\"PT1M23S\","
                "\"author\":{\"name\":\"ld-uploader\"}}"
                "</script></head><body>plain</body></html>");
        if (has("empflix.com/videos/Some-Slug-33052.html"))
            return mk("<html><body>sparse</body></html>");
        if (has("empflix.com/cat/slug/video444"))
            return mk("<html><body>sparse</body></html>");

        return std::nullopt;
    };
    return make_context(fetch, Value::object({}),
                        [](const std::string& w) {
                            a_warnings.push_back(w);
                        });
}

static std::vector<std::shared_ptr<InfoExtractor>>
a_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_tnaflix_amazonminitv_extractors(out);
    return out;
}
static Value a_t_extract_with(
    const std::vector<std::shared_ptr<InfoExtractor>>& ies,
    const std::string& url, ExtractContext& ctx) {
    for (const auto& ie : ies)
        if (ie->suitable(url))
            return ie->real_extract(url, ctx);
    throw UnsupportedError(url);
}
static Value a_t_extract(const std::string& url,
                         ExtractContext& ctx) {
    return a_t_extract_with(a_t_extractors(), url, ctx);
}
static std::string a_t_dispatch(
    const std::vector<std::shared_ptr<InfoExtractor>>& ies,
    const std::string& url) {
    for (const auto& ie : ies)
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static std::string a_t_error(
    const std::function<Value()>& fn) {
    try {
        (void)fn();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

static void test_a_dispatch() {
    auto ies = a_t_extractors();
    CHECK_EQ(ies.size(), size_t(7));
    // Registration order: _extractors.py within each site.
    const char* want[] = {"EMPFlix",     "MovieFap",
                          "TNAFlix",     "TNAFlixNetworkEmbed",
                          "AmazonMiniTV", "AmazonMiniTVSeason",
                          "AmazonMiniTVSeries"};
    for (size_t i = 0; i < ies.size() && i < 7; ++i)
        CHECK_EQ(ies[i]->ie_key(), std::string(want[i]));

    struct Case {
        const char* url;
        const char* key;
        const char* id;
    };
    const Case cases[] = {
        // Upstream _TESTS (incl. only_matching).
        {"https://player.tnaflix.com/video/6538",
         "TNAFlixNetworkEmbed", "6538"},
        {"http://player.empflix.com/video/33051",
         "TNAFlixNetworkEmbed", "33051"},
        {"http://www.tnaflix.com/porn-stars/"
         "Carmella-Decesare-striptease/video553878",
         "TNAFlix", "553878"},
        {"https://www.tnaflix.com/amateur-porn/bunzHD-Ms.Donk/"
         "video358632",
         "TNAFlix", "358632"},
        {"http://www.empflix.com/amateur-porn/Amateur-Finger-Fuck/"
         "video33051",
         "EMPFlix", "33051"},
        // Upstream quirk: lazy display_id stops at the first
        // -<digits>, so id is 718, not 25826.
        {"http://www.empflix.com/videos/"
         "[AROMA][ARMD-718]-Aoi-Yoshino-Sawa-25826.html",
         "EMPFlix", "718"},
        {"http://www.empflix.com/videos/Amateur-Finger-Fuck-"
         "33051.html",
         "EMPFlix", "33051"},
        {"http://www.moviefap.com/videos/be9867c9416c19f54a4a/"
         "experienced-milf-amazing-handjob.html",
         "MovieFap", "be9867c9416c19f54a4a"},
        {"https://www.amazon.in/minitv/tp/"
         "75fe3a75-b8fe-4499-8100-5c9424344840?referrer=x",
         "AmazonMiniTV", "75fe3a75-b8fe-4499-8100-5c9424344840"},
        {"amazonminitv:amzn1.dv.gti."
         "280d2564-584f-452f-9c98-7baf906e01ab",
         "AmazonMiniTV", "280d2564-584f-452f-9c98-7baf906e01ab"},
        {"amazonminitv:280d2564-584f-452f-9c98-7baf906e01ab",
         "AmazonMiniTV", "280d2564-584f-452f-9c98-7baf906e01ab"},
        {"amazonminitv:season:amzn1.dv.gti."
         "0aa996eb-6a1b-4886-a342-387fbd2f1db0",
         "AmazonMiniTVSeason",
         "0aa996eb-6a1b-4886-a342-387fbd2f1db0"},
        {"amazonminitv:season:0aa996eb-6a1b-4886-a342-"
         "387fbd2f1db0",
         "AmazonMiniTVSeason",
         "0aa996eb-6a1b-4886-a342-387fbd2f1db0"},
        {"amazonminitv:series:amzn1.dv.gti."
         "56521d46-b040-4fd5-872e-3e70476a04b0",
         "AmazonMiniTVSeries",
         "56521d46-b040-4fd5-872e-3e70476a04b0"},
        {"amazonminitv:series:56521d46-b040-4fd5-872e-"
         "3e70476a04b0",
         "AmazonMiniTVSeries",
         "56521d46-b040-4fd5-872e-3e70476a04b0"},
        // Negatives: wrong hosts, missing id, season/series
        // prefixes must not fall into the plain class.
        {"https://www.tnaflix.com.evil.example.com/cat/slug/"
         "video1",
         "", ""},
        {"https://player.tnaflix.com/video/", "", ""},
        {"https://www.amazon.in/minitv/tp/", "", ""},
        {"amazonminitv:season:", "", ""},
        {"https://example.com/video/123", "", ""},
    };
    auto reversed = ies;
    std::reverse(reversed.begin(), reversed.end());
    for (const auto& c : cases) {
        CHECK_EQ(a_t_dispatch(ies, c.url), std::string(c.key));
        // Order is not load-bearing: reversed dispatch agrees.
        CHECK_EQ(a_t_dispatch(reversed, c.url),
                 std::string(c.key));
        if (c.key[0]) {
            for (const auto& ie : ies)
                if (ie->ie_key() == c.key)
                    CHECK_EQ(ie->match_id(c.url).value_or(""),
                             std::string(c.id));
        }
    }
}

static void test_a_tnaflix_embed() {
    auto ctx = a_t_ctx();
    Value r = a_t_extract("https://player.tnaflix.com/video/6538",
                          ctx);
    CHECK_EQ(a_t_str(r, "_type"), std::string("url"));
    CHECK_EQ(a_t_str(r, "url"),
             std::string("http://www.tnaflix.com/category/6538/"
                         "video6538"));
    CHECK(!a_t_has(r, "ie_key"));
    CHECK(a_seen.empty());
    Value r2 =
        a_t_extract("http://player.empflix.com/video/33051", ctx);
    CHECK_EQ(a_t_str(r2, "url"),
             std::string("http://www.empflix.com/category/33051/"
                         "video33051"));
}

static void test_a_tnaflix_config() {
    auto ctx = a_t_ctx();
    std::string url = "https://www.tnaflix.com/teen-porn/"
                      "Educational-xxx-video/video6538";
    Value r = a_t_extract(url, ctx);
    CHECK_EQ(a_t_str(r, "id"), std::string("6538"));
    CHECK_EQ(a_t_str(r, "display_id"),
             std::string("Educational-xxx-video"));
    CHECK_EQ(a_t_str(r, "title"),
             std::string("Educational xxx video (G Spot)"));
    CHECK_EQ(a_t_str(r, "description"),
             std::string("A description"));
    CHECK_EQ(a_t_num(r, "duration"), 164.0);
    CHECK_EQ(a_t_num(r, "age_limit"), 18.0);
    CHECK_EQ(a_t_str(r, "uploader"), std::string("bobwhite39"));
    CHECK(!a_t_has(r, "view_count"));
    CHECK_EQ(a_t_arr(r, "categories"), size_t(2));
    CHECK_EQ(a_t_at(r, "categories", 0).as_string(),
             std::string("Amateur"));
    CHECK_EQ(a_t_at(r, "categories", 1).as_string(),
             std::string("Teen"));
    // videoLink format + 2 quality items (item without
    // videoLink skipped).
    CHECK_EQ(a_t_arr(r, "formats"), size_t(3));
    const Value& f0 = a_t_at(r, "formats", 0);
    CHECK_EQ(a_t_str(f0, "url"),
             std::string("https://cdn.example.com/tna/main.mp4"
                         "?a=1&b=2"));
    CHECK_EQ(a_t_str(f0, "ext"), std::string("mp4"));
    const Value& f1 = a_t_at(r, "formats", 1);
    CHECK_EQ(a_t_str(f1, "url"),
             std::string("http://cdn.example.com/tna/720.mp4"));
    CHECK_EQ(a_t_str(f1, "format_id"), std::string("720p"));
    CHECK_EQ(a_t_num(f1, "height"), 720.0);
    const Value& f2 = a_t_at(r, "formats", 2);
    CHECK_EQ(a_t_str(f2, "format_id"), std::string("HD"));
    CHECK(!a_t_has(f2, "height"));
    // Timeline 1..3 + startThumb.
    CHECK_EQ(a_t_arr(r, "thumbnails"), size_t(4));
    const Value& t0 = a_t_at(r, "thumbnails", 0);
    CHECK_EQ(a_t_str(t0, "url"),
             std::string("http://img.example.com/thumb-1.jpg"));
    CHECK_EQ(a_t_num(t0, "width"), 160.0);
    CHECK_EQ(a_t_num(t0, "height"), 90.0);
    CHECK_EQ(a_t_str(a_t_at(r, "thumbnails", 2), "url"),
             std::string("http://img.example.com/thumb-3.jpg"));
    CHECK_EQ(a_t_str(a_t_at(r, "thumbnails", 3), "url"),
             std::string("http://img.example.com/start.jpg"));
    // vkey/nkey config URL + query + Referer.
    CHECK(a_t_seen_any("http://cdn-fck.tnaflix.com/tnaflix/"
                       "VKEY123.fid|vid=Educational-xxx-video"));
    CHECK(a_t_seen_any("|q:key=NKEY456"));
    CHECK(a_t_seen_any("|q:VID=6538"));
    CHECK(a_t_seen_any("|q:premium=1"));
    CHECK(a_t_seen_any("|q:vip=1"));
    CHECK(a_t_seen_any("|h:Referer=" + url));
}

static void test_a_tnaflix_config_variants() {
    // Pattern 2: <input name="config" value=...>.
    auto ctx = a_t_ctx();
    Value r = a_t_extract(
        "https://www.tnaflix.com/cat/slug/video111", ctx);
    CHECK_EQ(a_t_str(r, "title"), std::string("Sparse"));
    CHECK_EQ(a_t_arr(r, "formats"), size_t(0));
    // startThumb-less config: thumbnail entry kept as {}.
    CHECK_EQ(a_t_arr(r, "thumbnails"), size_t(1));
    CHECK(!a_t_has(a_t_at(r, "thumbnails", 0), "url"));
    // Missing categories block: upstream [''] quirk.
    CHECK_EQ(a_t_arr(r, "categories"), size_t(1));
    CHECK_EQ(a_t_at(r, "categories", 0).as_string(),
             std::string(""));
    CHECK(a_t_seen_any("http://cfg.example.com/"
                       "input-config.xml"));

    // Pattern 3 (rewritten): config = '//...'.
    auto ctx2 = a_t_ctx();
    Value r2 = a_t_extract(
        "https://www.tnaflix.com/cat/slug/video222", ctx2);
    CHECK_EQ(a_t_arr(r2, "thumbnails"), size_t(1));
    CHECK_EQ(a_t_str(a_t_at(r2, "thumbnails", 0), "url"),
             std::string("https://img.example.com/quoted.jpg"));
    CHECK(a_t_seen_any("http://cfg.example.com/quoted.xml"));

    // Hidden-input config fallback.
    auto ctx3 = a_t_ctx();
    Value r3 = a_t_extract(
        "https://www.tnaflix.com/cat/slug/video333", ctx3);
    CHECK_EQ(a_t_str(r3, "title"), std::string("Hidden"));
    CHECK(a_t_seen_any("https://cfg.example.com/"
                       "hidden-config.xml"));

    // Timeline first > last: only startThumb survives.
    auto ctx4 = a_t_ctx();
    Value r4 = a_t_extract(
        "https://www.tnaflix.com/cat/slug/video555", ctx4);
    CHECK_EQ(a_t_arr(r4, "thumbnails"), size_t(1));
    CHECK_EQ(a_t_str(a_t_at(r4, "thumbnails", 0), "url"),
             std::string("https://img.example.com/only.jpg"));

    // Webpage fetch failure and malformed config XML throw.
    auto ctx5 = a_t_ctx();
    std::string err = a_t_error([&] {
        return a_t_extract(
            "https://www.tnaflix.com/cat/slug/video999", ctx5);
    });
    CHECK(!err.empty());
    auto ctx6 = a_t_ctx();
    std::string err6 = a_t_error([&] {
        return a_t_extract(
            "http://www.moviefap.com/videos/deadbeef/slug.html",
            ctx6);
    });
    CHECK_EQ(err6, std::string("Unable to parse XML"));
}

static void test_a_moviefap() {
    auto ctx = a_t_ctx();
    Value r = a_t_extract(
        "http://www.moviefap.com/videos/be9867c9416c19f54a4a/"
        "experienced-milf-amazing-handjob.html",
        ctx);
    CHECK_EQ(a_t_str(r, "id"),
             std::string("be9867c9416c19f54a4a"));
    CHECK_EQ(a_t_str(r, "display_id"),
             std::string("experienced-milf-amazing-handjob"));
    CHECK_EQ(a_t_str(r, "title"), std::string("Movie Title"));
    CHECK_EQ(a_t_str(r, "description"),
             std::string("Movie description"));
    CHECK_EQ(a_t_str(r, "uploader"),
             std::string("darvinfred06"));
    CHECK_EQ(a_t_num(r, "view_count"), 12345.0);
    CHECK_EQ(a_t_num(r, "comment_count"), 67.0);
    CHECK_NEAR(a_t_num(r, "average_rating"), 4.5, 1e-9);
    CHECK_EQ(a_t_num(r, "age_limit"), 18.0);
    CHECK_EQ(a_t_arr(r, "categories"), size_t(2));
    CHECK_EQ(a_t_at(r, "categories", 1).as_string(),
             std::string("Masturbation"));
    CHECK_EQ(a_t_arr(r, "formats"), size_t(1));
    CHECK_EQ(a_t_str(a_t_at(r, "formats", 0), "ext"),
             std::string("fid"));
    // rolloverBarImage/pattern/first/last variant, no w/h.
    CHECK_EQ(a_t_arr(r, "thumbnails"), size_t(3));
    const Value& t0 = a_t_at(r, "thumbnails", 0);
    CHECK_EQ(a_t_str(t0, "url"),
             std::string("https://img.example.com/mf-0.jpg"));
    CHECK(!a_t_has(t0, "width"));
    CHECK(!a_t_has(t0, "height"));
    CHECK_EQ(a_t_str(a_t_at(r, "thumbnails", 2), "url"),
             std::string("https://img.example.com/mf-start.jpg"));
    CHECK(a_t_seen_any("https://cfg.example.com/moviefap.xml"));
}

static void test_a_empflix_ajax() {
    auto ctx = a_t_ctx();
    std::string url =
        "http://www.empflix.com/amateur-porn/Some-Slug/video33051";
    Value r = a_t_extract(url, ctx);
    CHECK_EQ(a_t_str(r, "id"), std::string("33051"));
    CHECK_EQ(a_t_str(r, "display_id"), std::string("Some-Slug"));
    // JSON-LD fallbacks (no page fields in the fixture).
    CHECK_EQ(a_t_str(r, "title"),
             std::string("LD Title & Co"));
    CHECK_EQ(a_t_str(r, "description"),
             std::string("LD description"));
    CHECK_EQ(a_t_num(r, "duration"), 83.0);
    CHECK_EQ(a_t_str(r, "uploader"),
             std::string("ld-uploader"));
    CHECK_EQ(a_t_num(r, "age_limit"), 18.0);
    CHECK_EQ(a_t_arr(r, "categories"), size_t(1));
    CHECK_EQ(a_t_at(r, "categories", 0).as_string(),
             std::string(""));
    CHECK_EQ(a_t_arr(r, "formats"), size_t(2));
    const Value& f0 = a_t_at(r, "formats", 0);
    CHECK_EQ(a_t_str(f0, "url"),
             std::string("http://cdn.example.com/emp/"
                         "movie-720p.mp4"));
    CHECK_EQ(a_t_str(f0, "ext"), std::string("mp4"));
    CHECK_EQ(a_t_num(f0, "height"), 720.0);
    CHECK_EQ(a_t_str(f0, "format_id"), std::string("720p"));
    const Value& f1 = a_t_at(r, "formats", 1);
    CHECK(!a_t_has(f1, "height"));
    CHECK_EQ(a_t_str(f1, "format_id"), std::string("plain"));
    CHECK_EQ(a_t_arr(r, "thumbnails"), size_t(1));
    CHECK_EQ(a_t_str(a_t_at(r, "thumbnails", 0), "url"),
             std::string("http://img.example.com/poster.jpg"));
    CHECK(a_t_seen_any(
        "http://www.empflix.com/ajax/video-player/33051"));
    CHECK(a_t_seen_any("|h:Referer=" + url));

    // videos/<slug>-<id>.html display_id variant; empty player
    // html: no formats, thumbnails key dropped.
    auto ctx2 = a_t_ctx();
    Value r2 = a_t_extract(
        "http://www.empflix.com/videos/Some-Slug-33052.html",
        ctx2);
    CHECK_EQ(a_t_str(r2, "id"), std::string("33052"));
    CHECK_EQ(a_t_str(r2, "display_id"), std::string("Some-Slug"));
    CHECK_EQ(a_t_arr(r2, "formats"), size_t(0));
    CHECK(!a_t_has(r2, "thumbnails"));
    CHECK(!a_t_has(r2, "title"));

    // Ajax response not an object: ExtractorError.
    auto ctx3 = a_t_ctx();
    std::string err = a_t_error([&] {
        return a_t_extract(
            "http://www.empflix.com/cat/slug/video444", ctx3);
    });
    CHECK_EQ(err, std::string("Unable to extract html"));
}

static void test_a_amazonminitv_episode() {
    auto ies = a_t_extractors();
    auto ctx = a_t_ctx();
    std::string url = "https://www.amazon.in/minitv/tp/"
                      "75fe3a75-b8fe-4499-8100-5c9424344840";
    Value r = a_t_extract_with(ies, url, ctx);
    CHECK_EQ(a_t_str(r, "id"),
             std::string("amzn1.dv.gti.75fe3a75-b8fe-4499-8100-"
                         "5c9424344840"));
    CHECK_EQ(a_t_str(r, "title"),
             std::string("May I Kiss You?"));
    CHECK_EQ(a_t_str(r, "language"), std::string("Hindi"));
    CHECK_EQ(a_t_str(r, "description"),
             std::string("A synopsis"));
    CHECK_EQ(a_t_num(r, "release_timestamp"), 1644710400.0);
    CHECK_EQ(a_t_num(r, "duration"), 846.0);
    CHECK_EQ(a_t_str(r, "series"), std::string("Couple Goals"));
    CHECK_EQ(a_t_str(r, "series_id"),
             std::string("amzn1.dv.gti.56521d46-b040-4fd5-872e-"
                         "3e70476a04b0"));
    CHECK_EQ(a_t_num(r, "season_number"), 3.0);
    CHECK_EQ(a_t_str(r, "season_id"),
             std::string("amzn1.dv.gti.20331016-d9b9-4968-b991-"
                         "c89fa4927a36"));
    CHECK_EQ(a_t_str(r, "episode"),
             std::string("May I Kiss You?"));
    CHECK_EQ(a_t_num(r, "episode_number"), 2.0);
    CHECK_EQ(a_t_str(r, "episode_id"), a_t_str(r, "id"));
    CHECK_EQ(a_t_arr(r, "chapters"), size_t(1));
    CHECK_NEAR(a_t_num(a_t_at(r, "chapters", 0), "start_time"),
               800.5, 1e-9);
    CHECK_EQ(a_t_str(a_t_at(r, "chapters", 0), "title"),
             std::string("End Credits"));
    CHECK(!a_t_has(a_t_at(r, "chapters", 0), "end_time"));
    CHECK_EQ(a_t_arr(r, "thumbnails"), size_t(2));
    CHECK_EQ(a_t_str(a_t_at(r, "thumbnails", 0), "id"),
             std::string("poster"));
    CHECK_EQ(a_t_str(a_t_at(r, "thumbnails", 0), "url"),
             std::string("https://img.example.com/poster.jpg"));
    CHECK_EQ(a_t_str(a_t_at(r, "thumbnails", 1), "id"),
             std::string("banner"));
    // hls (2 variants) + dash (1); unknown 'smooth' warned and
    // skipped, manifest-less 'empty' skipped silently.
    CHECK_EQ(a_t_arr(r, "formats"), size_t(3));
    CHECK(a_t_contains(a_t_str(a_t_at(r, "formats", 0),
                               "format_id"),
                       "hls"));
    CHECK_EQ(a_t_str(a_t_at(r, "formats", 0), "ext"),
             std::string("mp4"));
    bool saw_dash = false;
    for (size_t i = 0; i < a_t_arr(r, "formats"); ++i)
        if (a_t_contains(a_t_str(a_t_at(r, "formats", i),
                                 "format_id"),
                         "dash"))
            saw_dash = true;
    CHECK(saw_dash);
    const Value* subs = r.find("subtitles");
    CHECK(subs && subs->is_object() && subs->find("en"));
    CHECK_EQ(a_warnings.size(), size_t(1));
    CHECK_EQ(a_warnings[0],
             std::string("Unknown asset type: smooth"));
    // Initialize fetch, PRS query/headers, GraphQL body with
    // the placeholder session token.
    CHECK_EQ(a_t_seen_count("https://www.amazon.in/minitv|"),
             1);
    CHECK(a_t_seen_any("/minitv/api/web/prs"));
    CHECK(a_t_seen_any("|q:deviceType=A1WMMUXPCUJL4N"));
    CHECK(a_t_seen_any("|q:clientId=ATVIN"));
    CHECK(a_t_seen_any("|q:deviceLocale=en_GB"));
    CHECK(a_t_seen_any("|h:currentplatform=dWeb"));
    CHECK(a_t_seen_any("/minitv/api/web/graphql"));
    CHECK(a_t_seen_any("\"operationName\":\"content\""));
    CHECK(a_t_seen_any("\"sessionIdToken\":"
                       "\"placeholder-session-id\""));
    CHECK(a_t_seen_any("\"contentType\":\"VOD\""));

    // Same instance again: initialize is not repeated
    // (upstream _real_initialize runs once per instance).
    Value r2 = a_t_extract_with(ies, url, ctx);
    CHECK_EQ(a_t_str(r2, "id"), a_t_str(r, "id"));
    CHECK_EQ(a_t_seen_count("https://www.amazon.in/minitv|"),
             1);
    CHECK_EQ(a_t_seen_count("/minitv/api/web/prs"), 2);
}

static void test_a_amazonminitv_movie_and_errors() {
    auto ctx = a_t_ctx();
    Value r = a_t_extract(
        "amazonminitv:280d2564-584f-452f-9c98-7baf906e01ab",
        ctx);
    CHECK_EQ(a_t_str(r, "title"), std::string("Jahaan"));
    CHECK_EQ(a_t_num(r, "duration"), 783.0);
    CHECK_EQ(a_t_num(r, "release_timestamp"), 1647475200.0);
    CHECK_EQ(a_t_arr(r, "chapters"), size_t(0));
    CHECK_EQ(a_t_arr(r, "thumbnails"), size_t(0));
    CHECK(!a_t_has(r, "episode"));
    CHECK(!a_t_has(r, "episode_id"));
    CHECK(!a_t_has(r, "series"));
    // hls manifest fetch fails: fatal=False, formats empty,
    // subtitles still present as {}.
    CHECK_EQ(a_t_arr(r, "formats"), size_t(0));
    const Value* subs = r.find("subtitles");
    CHECK(subs && subs->is_object() && subs->as_object().empty());

    // API errors -> "MiniTV said: ...".
    auto ctx2 = a_t_ctx();
    std::string err = a_t_error([&] {
        return a_t_extract("amazonminitv:aaaa1111-2222-3333-"
                           "4444-555555555555",
                           ctx2);
    });
    CHECK_EQ(err, std::string("MiniTV said: boom"));

    // Missing playbackAssets -> ExtractorError.
    auto ctx3 = a_t_ctx();
    std::string err3 = a_t_error([&] {
        return a_t_extract("amazonminitv:bbbb2222-2222-3333-"
                           "4444-555555555555",
                           ctx3);
    });
    CHECK_EQ(err3,
             std::string("Unable to extract playbackAssets"));
}

static void test_a_amazonminitv_season_series() {
    auto ctx = a_t_ctx();
    Value season = a_t_extract(
        "amazonminitv:season:amzn1.dv.gti."
        "0aa996eb-6a1b-4886-a342-387fbd2f1db0",
        ctx);
    CHECK_EQ(a_t_str(season, "_type"),
             std::string("playlist"));
    CHECK_EQ(a_t_str(season, "id"),
             std::string("amzn1.dv.gti.0aa996eb-6a1b-4886-a342-"
                         "387fbd2f1db0"));
    CHECK_EQ(a_t_arr(season, "entries"), size_t(2));
    const Value& e0 = a_t_at(season, "entries", 0);
    CHECK_EQ(a_t_str(e0, "_type"), std::string("url"));
    CHECK_EQ(a_t_str(e0, "url"),
             std::string("amazonminitv:amzn1.dv.gti.75fe3a75-"
                         "b8fe-4499-8100-5c9424344840"));
    CHECK_EQ(a_t_str(e0, "ie_key"),
             std::string("AmazonMiniTV"));
    CHECK_EQ(a_t_str(e0, "id"),
             std::string("amzn1.dv.gti.75fe3a75-b8fe-4499-8100-"
                         "5c9424344840"));
    CHECK(a_t_seen_any("\"operationName\":\"getEpisodes\""));
    CHECK(a_t_seen_any("\"episodeOrSeasonId\":"
                       "\"amzn1.dv.gti.0aa996eb"));

    auto ctx2 = a_t_ctx();
    Value series = a_t_extract(
        "amazonminitv:series:56521d46-b040-4fd5-872e-"
        "3e70476a04b0",
        ctx2);
    CHECK_EQ(a_t_str(series, "_type"),
             std::string("playlist"));
    CHECK_EQ(a_t_str(series, "id"),
             std::string("amzn1.dv.gti.56521d46-b040-4fd5-872e-"
                         "3e70476a04b0"));
    CHECK_EQ(a_t_arr(series, "entries"), size_t(2));
    const Value& s0 = a_t_at(series, "entries", 0);
    CHECK_EQ(a_t_str(s0, "url"),
             std::string("amazonminitv:season:amzn1.dv.gti."
                         "20331016-d9b9-4968-b991-c89fa4927a36"));
    CHECK_EQ(a_t_str(s0, "ie_key"),
             std::string("AmazonMiniTVSeason"));
    CHECK(a_t_seen_any("\"operationName\":\"getSeasons\""));

    // Empty episode/season lists are empty playlists.
    auto ctx3 = a_t_ctx();
    Value empty_season = a_t_extract(
        "amazonminitv:season:eeee1111-2222-3333-4444-"
        "555555555555",
        ctx3);
    CHECK_EQ(a_t_arr(empty_season, "entries"), size_t(0));
    auto ctx4 = a_t_ctx();
    Value empty_series = a_t_extract(
        "amazonminitv:series:eeee2222-2222-3333-4444-"
        "555555555555",
        ctx4);
    CHECK_EQ(a_t_arr(empty_series, "entries"), size_t(0));

    // Missing episodes key -> ExtractorError.
    auto ctx5 = a_t_ctx();
    std::string err = a_t_error([&] {
        return a_t_extract("amazonminitv:season:ffff1111-2222-"
                           "3333-4444-555555555555",
                           ctx5);
    });
    CHECK_EQ(err, std::string("Unable to extract episodes"));
}

static void run_a_tnaflix_amazonminitv_tests() {
    test_a_dispatch();
    test_a_tnaflix_embed();
    test_a_tnaflix_config();
    test_a_tnaflix_config_variants();
    test_a_moviefap();
    test_a_empflix_ajax();
    test_a_amazonminitv_episode();
    test_a_amazonminitv_movie_and_errors();
    test_a_amazonminitv_season_series();
}


// DRAFT tests for batch2 part B (hotstar + ign + iqiyi).
// Canned fixtures only; no real site is contacted. Fixtures and
// expected values mirror batch2_draft_b_oracle.py.
// Coordinator: paste into the batch2 test file, call
// run_batch2b_tests() from main(). Names are b2b_t_-prefixed.
// Standalone check:
//   g++ -std=c++17 -DBATCH2B_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch2_draft_b.cpp batch2_draft_b_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch2b
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"
#include <openssl/evp.h>

namespace ytdlp {
void register_hotstar_ign_iqiyi_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool b2b_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool b2b_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string b2b_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double b2b_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1;
}
static size_t b2b_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& b2b_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}
static std::string b2b_t_md5(const std::string& s) {
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned int len = 0;
    EVP_Digest(s.data(), s.size(), digest, &len, EVP_md5(), nullptr);
    static const char* h = "0123456789abcdef";
    std::string out;
    for (unsigned int i = 0; i < len; ++i) {
        out += h[digest[i] >> 4];
        out += h[digest[i] & 15];
    }
    return out;
}

// Request log + warnings (reset by b2b_t_ctx()).
struct B2bReq {
    std::string url;
    std::string video_id;
    std::map<std::string, std::string> query;
    std::map<std::string, std::string> headers;
};
static std::vector<B2bReq> b2b_seen;
static std::vector<std::string> b2b_warnings;
static int b2b_t_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& r : b2b_seen)
        if (b2b_t_contains(r.url, sub)) ++n;
    return n;
}
static const B2bReq* b2b_t_seen_first(const std::string& sub) {
    for (const auto& r : b2b_seen)
        if (b2b_t_contains(r.url, sub)) return &r;
    return nullptr;
}

static const char* kB2bMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\",NAME=\"English\","
    "LANGUAGE=\"en\",URI=\"https://cdn.example.com/subs/en.m3u8\"\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/v720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/v360.m3u8\n";
static const char* kB2bSingleM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360\n"
    "https://cdn.example.com/single360.m3u8\n";
static const char* kB2bDashMpd =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
    "mediaPresentationDuration=\"PT60S\" type=\"static\">\n"
    "  <Period>\n"
    "    <AdaptationSet mimeType=\"video/mp4\" lang=\"und\">\n"
    "      <Representation id=\"v1\" bandwidth=\"4200000\" "
    "width=\"1280\" height=\"720\" codecs=\"avc1.640028\">\n"
    "        <BaseURL>https://cdn.example.com/dash/v720.mp4"
    "</BaseURL>\n"
    "      </Representation>\n"
    "    </AdaptationSet>\n"
    "  </Period>\n"
    "</MPD>\n";

static std::string b2b_t_nextjs(const std::string& json) {
    return "<html><head></head><body>"
           "<script id=\"__NEXT_DATA__\" type=\"application/json\">" +
           json + "</script></body></html>";
}

static ExtractContext b2b_t_ctx(
    const Value& params = Value::object({})) {
    b2b_seen.clear();
    b2b_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        b2b_seen.push_back(
            {u, req.video_id.value_or(""), req.query, req.headers});
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return b2b_t_contains(u, sub);
        };

        // --- manifests ---
        if (has("master.m3u8")) return mk(kB2bMasterM3u8);
        if (has("single.m3u8")) return mk(kB2bSingleM3u8);
        if (has("manifest.mpd")) return mk(kB2bDashMpd);
        if (has("cdn.example.com/ign/hls.m3u8"))
            return mk(kB2bSingleM3u8);

        // --- HotStar ---
        if (u == "https://www.hotstar.com/in") return mk("<html></html>");
        if (has("api.hotstar.com/o/v1/episode/detail")) {
            auto cid = req.query.count("contentId")
                           ? req.query.at("contentId")
                           : "";
            if (cid == "1000234847")
                return mk(R"J({"body":{"results":{"item":{"contentId":"1000234847","title":"Janhvi Targets Suman","description":"Desc","duration":1219,"broadcastDate":1556670600,"year":2019,"channelName":"StarPlus","channelId":821,"showName":"Ek Bhram","seasonName":"Chapter 1","seasonNo":1,"seasonId":1260004607,"episodeNo":8,"contentType":"EPISODE"}}}})J");
            if (cid == "1000000001")
                return mk(R"J({"body":{"results":{"item":{"title":"DRM Ep","drmProtected":true}}}})J");
            if (cid == "1000000002")
                return mk(R"J({"body":{"results":{"item":{"title":"Widevine Only"}}}})J");
            if (cid == "1000000003")
                return mk(R"J({"body":{"results":{"item":{"title":"F4M Only"}}}})J");
            return mk(R"J({"body":{"results":{}}})J");
        }
        if (has("api.hotstar.com/o/v1/show/detail"))
            return mk(R"J({"body":{"results":{"item":{"id":424242}}}})J");
        if (has("api.hotstar.com/o/v1/tray/g/1/items"))
            return mk(R"J({"body":{"results":{"items":[{"contentId":"1000234847","title":"Ep One","duration":60},{"contentId":"","title":"Skipped"},{"contentId":"1000234848","title":"Ep Two"}]}}})J");
        if (has("hotstar.com/api/internal/bff/v2/pages/watch")) {
            auto cid = req.query.count("content_id")
                           ? req.query.at("content_id")
                           : "";
            if (cid == "1000000002")
                return mk(R"J({"success":{"page":{"spaces":{"player":{"widget_wrappers":[{"template":"PlayerWidget","widget":{"data":{"player_config":{"media_asset":{"primary":[{"content_url":"https://cdn.example.com/wv/master.m3u8","playback_tags":"package:hls;encryption:widevine"}]}}}}}]}}}}})J");
            if (cid == "1000000003")
                return mk(R"J({"success":{"page":{"spaces":{"player":{"widget_wrappers":[{"template":"PlayerWidget","widget":{"data":{"player_config":{"media_asset":{"primary":[{"content_url":"https://cdn.example.com/movie.f4m","playback_tags":"package:f4m;encryption:plain"}]}}}}}]}}}}})J");
            return mk(R"J({"success":{"page":{"spaces":{"player":{"widget_wrappers":[{"template":"OtherWidget","widget":{"data":{}}},{"template":"PlayerWidget","widget":{"data":{"player_config":{"media_asset":{"primary":[{"content_url":"https://staragvod1.example.com/hs/master.m3u8","playback_tags":"package:hls;encryption:plain;language:hin;acodec:aac;vcodec:h264;ladder:tv;audio_channel:stereo;resolution:hd"}],"fallback":[{"content_url":"https://cdn.example.com/hs/manifest.mpd","playback_tags":"package:dash;encryption:plain;language:hin"}]},"media_asset_v2":{"primary":[{"content_url":"https://cdn.example.com/wv/master.m3u8","playback_tags":"package:hls;encryption:widevine"}]}}}}}]}}}}})J");
        }

        // --- IGN API ---
        if (has("apis.ign.com/video/v3/videos/slug/the-last-of-us-review"))
            return mk(R"J({"videoId":"8f862beef863986b2785559b9e1aa599","refs":{"m3uUrl":"https://cdn.example.com/ign/hls.m3u8","f4mUrl":null},"assets":[{"url":"https://cdn.example.com/ign/720.mp4","bitrate":2000000,"frame_rate":30,"height":720,"width":1280},{"url":"not a url"}],"system":{"mezzanineUrl":"https://cdn.example.com/ign/mezz.mp4"},"thumbnails":[{"url":"https://img.example.com/t1.jpg"},{"url":"bad"}],"tags":[{"displayName":" Review "},{"displayName":""}],"metadata":{"longTitle":" The Last of Us Review ","title":"Short","description":" A review ","publishDate":"2013-06-05T12:00:00Z","duration":440}})J");
        if (has("apis.ign.com/article/v3/articles/slug/rewind-theater"))
            return mk(R"J({"articleId":53,"metadata":{"headline":" Rewind Theater "},"mediaRelations":[{"media":{"metadata":{"url":"https://www.ign.com/videos/rewind-video"}}}],"content":["[ignvideo url=\"https://www.ign.com/videos/embedded-one\"] and <iframe src=\"https://www.youtube.com/embed/abc\"></iframe>"]})J");
        if (has("apis.ign.com/article/v3/articles/slug/")) {
            // 503-style failure: article fallback tests.
            return std::nullopt;
        }
        if (has("ign.com/videos?") || u == "https://www.ign.com/videos")
            return mk(
                "<html><body><section class=\"content-feed-grid x\">"
                "<a href=\"/videos/2024/01/02/first-video\">1</a>"
                "<a href=\"/videos/second-video\">2</a></section>"
                "<a href=\"/videos/outside-grid\">3</a></body></html>");
        if (has("me.ign.com/en/videos/112203/video/embed"))
            return mk(
                "<html><body><div data-video-id=\"112203\" "
                "data-settings='{\"video\":{\"videoId\":\"e9be7ea8\","
                "\"assets\":[{\"url\":\"https://cdn.example.com/ign/"
                "hitman.mp4\",\"height\":720}],\"metadata\":{"
                "\"title\":\"Hitman\",\"duration\":298}}}'></div>"
                "</body></html>");
        if (has("me.ign.com/ar/ratchet/144327/trailer/embed"))
            return FetchResult{"<html></html>",
                               "https://me.ign.com/embed?url=https%3A%2F"
                               "%2Fwww.ign.com%2Fvideos%2Fratchet-video"};
        if (has("adria.ign.com/sherlock/9687/trailer/embed"))
            return FetchResult{"<html><body>no player</body></html>",
                               "https://example.com/elsewhere"};
        if (has("ign.com/articles/2021-mvp"))
            return mk(b2b_t_nextjs(
                R"J({"props":{"apolloState":{"ROOT_QUERY":{"videoPlayerProps({\"id\":1})":{"__ref":"PlayerProps:1"},"videoPlayerProps({\"id\":2})":{"__ref":"PlayerProps:2"}},"PlayerProps:1":{"videoId":"vid1","assets":[{"url":"https://cdn.example.com/ign/a.mp4"}],"metadata":{"title":"Puppy Bowl"}},"ModernContent:2":{"x":1},"PlayerProps:2":{"videoId":"vid2","metadata":{"title":"Promo"}}}}})J")
                          .replace(0, 0, "") +
                      "");
        if (has("ign.com/articles/flashvars-article"))
            return mk(
                "<html><head><meta name=\"dable:item_id\" "
                "content=\"777\"><meta property=\"og:title\" "
                "content=\"Flash Article - IGN\"></head><body>"
                "<object class=\"ign-videoplayer\"><param "
                "name=\"flashvars\" value=\"url=https%3A%2F%2Fwww.ign"
                ".com%2Fvideos%2Fflash-video\"></object>"
                "</body></html>");

        // --- Iqiyi ---
        if (has("iqiyi.com/v_19rrojlavg.html"))
            return mk(
                "<html><body><div data-player-tvid=\"12345\" "
                "data-player-videoid=\"9c1fb1b99d192b21c559e5a1a2cb3c73\">"
                "</div><h1 id=\"widget-videotitle\">Iqiyi Title</h1>"
                "</body></html>");
        if (has("iqiyi.com/v_geo.html"))
            return mk(
                "<html><body><div data-player-tvid=\"999\" "
                "data-player-videoid=\"abcdef0123\"></div></body></html>");
        if (has("cache.m.iqiyi.com/jp/tmts/12345/"))
            return mk(R"J(var tvInfoJs={"code":"A00000","data":{"vidl":[{"vd":2,"m3utx":"https://cdn.example.com/iqiyi/480.m3u8"},{"vd":"18","m3utx":"https://cdn.example.com/iqiyi/1080.m3u8"},{"vd":96}]}})J");
        if (has("cache.m.iqiyi.com/jp/tmts/999/"))
            return mk(R"J(var tvInfoJs={"code":"A00111","data":{}})J");
        if (has("iqiyi.com/a_19rrhb8ce1.html"))
            return mk(
                "<html><body><script>albumId: 202918101,</script>"
                "<a data-share-title=\"Slam Dunk\"></a>"
                "<a class=\"site-piclist_pic_link\" "
                "href=\"http://www.iqiyi.com/v_ep1.html\">1</a>\n"
                "<a class=\"site-piclist_pic_link\" "
                "href=\"http://www.iqiyi.com/v_ep2.html\">2</a>\n"
                "</body></html>");
        if (has("cache.video.qiyi.com/jp/avlist/202918101/2/50/"))
            return mk(R"J(var tvInfoJs={"data":{"vlist":[{"vurl":"http://www.iqiyi.com/v_ep3.html"}]}})J");

        // --- Iq / IqAlbum ---
        if (has("iq.com/play/one-piece-episode-1000-1ma1i6ferf4"))
            return mk(
                "<html><head><script src=\"//stc.iqiyipic.com/_next/"
                "static/chunks/webpack-abc123.js\"></script></head>"
                "<body><script id=\"__NEXT_DATA__\" "
                "type=\"application/json\">"
                R"J({"props":{"initialState":{"play":{"curVideoInfo":{"tvId":111,"vid":"vidhash","name":"One Piece Ep 1000","mergeDesc":"Desc","len":"23:50","rating":"13+","isoUploadDate":"2021-11-21T00:00:03Z","order":1000,"albumName":"One Piece","albumId":55},"albumInfo":{"videoTagMap":{"a":[{"name":"Anime"}]},"actorArr":[{"name":"Actor One"}]},"playScoreInfo":{"score":9.5}}},"initialProps":{"pageProps":{"ptid":"ptid123"}}}})J"
                "</script></body></html>");
        if (has("webpack-abc123.js"))
            return mk(
                "var x=\"\"+{0:\"aaa111\",1:\"bbb222\"}[e]+\".js\";");
        if (has("chunks/1.bbb222.js"))
            return mk(
                "vms request; function(x){\"use strict\";var a={100:"
                "{nbid:100,value:\"240P\"},500:{nbid:500,value:"
                "\"720P\"}} , b={getNewVd:function(){}}}; "
                "x, function(m,e,r){var _qda=0,_qdc=function(){return "
                "0;}; e.cmd5x=function(s){return 'S('+s+')';}; "
                "return _qdc()} ,y");
        if (has("cache-video.iq.com/dash?")) {
            std::string before_vf = u.substr(0, u.find("&vf="));
            if (b2b_t_contains(before_vf, "bid=0&"))
                return mk(R"J({"data":{"program":{"video":[{"bid":500},{"bid":100},{"bid":999}],"stl":[{"lid":3,"srt":"/subs/en.srt","webvtt":"/subs/en.vtt"}]},"dstl":"https://subs.example.com","dm3u8":"https://cache-m.iq.com/dc/dt/","boss_ts":{"data":{"prv":1,"previewTime":120}}}})J");
            if (b2b_t_contains(before_vf, "bid=500&"))
                return mk(R"J({"data":{"program":{"video":[{"bid":500,"m3u8Url":"https://cdn.example.com/iq/720.m3u8","scrsz":"1280x720"}]},"dm3u8":"https://cache-m.iq.com/dc/dt/"}})J");
            if (b2b_t_contains(before_vf, "bid=100&"))
                return mk(R"J({"data":{"program":{"video":[{"bid":100,"ff":"ts","m3u8":"#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=400000,RESOLUTION=426x240\nhttps://cdn.example.com/iq/240.m3u8\n"}]}}})J");
            return std::nullopt;
        }
        if (has("cdn.example.com/iq/720.m3u8"))
            return mk(kB2bSingleM3u8);
        if (has("iq.com/album/one-piece-1999-1bk9icvr331"))
            return mk(b2b_t_nextjs(
                R"J({"props":{"initialState":{"album":{"videoAlbumInfo":{"albumId":987,"name":"One Piece","desc":"Album desc","totalPageRange":[{"from":1,"to":2,"msg":"1-2"}]}}},"initialProps":{"pageProps":{"modeCode":"intl","langCode":"en_us"}}}})J"));
        if (has("iq.com/album/movie-22yjnij099k"))
            return mk(b2b_t_nextjs(
                R"J({"props":{"initialState":{"album":{"videoAlbumInfo":{"videoType":"singleVideo"}}}}})J"));
        if (has("pcw-api.iq.com/api/episodeListSource/987"))
            return mk(R"J({"data":{"epg":[{"playLocSuffix":"ep1-aaa","qipuIdStr":"aaa","name":"Episode 1"},{"qipuIdStr":"bbb","name":"Episode 2"}]}})J");
        return std::nullopt;
    };
    ExtractContext ctx = make_context(
        fetch, params,
        [](const std::string& msg) { b2b_warnings.push_back(msg); });
    return ctx;
}

static std::vector<std::shared_ptr<InfoExtractor>> b2b_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_hotstar_ign_iqiyi_extractors(out);
    return out;
}
static Value b2b_t_extract(const std::string& url, ExtractContext& ctx) {
    for (auto& ie : b2b_t_extractors()) {
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    }
    throw UnsupportedError(url);
}
static std::string b2b_t_dispatch(const std::string& url) {
    for (auto& ie : b2b_t_extractors())
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static std::string b2b_t_error(const std::function<void()>& fn) {
    try {
        fn();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

static void test_b2b_dispatch() {
    auto ies = b2b_t_extractors();
    CHECK_EQ(ies.size(), size_t(9));
    std::vector<std::string> keys;
    for (auto& ie : ies) keys.push_back(ie->ie_key());
    CHECK(keys == std::vector<std::string>(
                      {"HotStar", "HotStarPrefix", "HotStarSeries",
                       "IGN", "IGNArticle", "IGNVideo", "IqAlbum", "Iq",
                       "Iqiyi"}));
    // HotStar shapes.
    CHECK_EQ(b2b_t_dispatch(
                 "https://www.hotstar.com/can-you-not/1000076273"),
             std::string("HotStar"));
    CHECK_EQ(b2b_t_dispatch("https://www.hotstar.com/in/movies/premam/"
                            "1000091195"),
             std::string("HotStar"));
    CHECK_EQ(b2b_t_dispatch("https://www.hotstar.com/movies/radha/"
                            "1000057157"),
             std::string("HotStar"));
    CHECK_EQ(b2b_t_dispatch("https://www.hotstar.com/tv/ek-bhram/"
                            "s-2116/janhvi/1000234847"),
             std::string("HotStar"));
    CHECK_EQ(b2b_t_dispatch("https://www.hotstar.com/in/shows/anupama/"
                            "1260022017/moment/1000282843"),
             std::string("HotStar"));
    CHECK_EQ(b2b_t_dispatch("https://www.hotstar.com/in/sports/cricket/"
                            "follow/recap/1260066104"),
             std::string("HotStar"));
    CHECK_EQ(b2b_t_dispatch("https://www.hotstar.com/in/1000076273"),
             std::string(""));
    CHECK_EQ(b2b_t_dispatch("https://www.hotstar.com/in/in/movies/x/"
                            "1000091195"),
             std::string(""));
    CHECK_EQ(b2b_t_dispatch("hotstar:1000076273"),
             std::string("HotStarPrefix"));
    CHECK_EQ(b2b_t_dispatch("hotstar:movies:1260009879"),
             std::string("HotStarPrefix"));
    CHECK_EQ(b2b_t_dispatch(
                 "https://www.hotstar.com/in/tv/radhakrishn/1260000646"),
             std::string("HotStarSeries"));
    CHECK_EQ(b2b_t_dispatch("https://www.hotstar.com/in/tv/mahabharat/"
                            "435/"),
             std::string("HotStarSeries"));
    // IGN shapes + load-bearing overlaps (IGN first).
    CHECK_EQ(b2b_t_dispatch(
                 "http://www.ign.com/videos/2013/06/05/the-last-of-us-"
                 "review"),
             std::string("IGN"));
    CHECK_EQ(b2b_t_dispatch("https://www.ign.com/videos"),
             std::string("IGN"));
    CHECK_EQ(b2b_t_dispatch("https://www.ign.com/videos?filter=latest"),
             std::string("IGN"));
    CHECK_EQ(b2b_t_dispatch(
                 "http://www.pcmag.com/videos/2015/01/06/whats-new"),
             std::string("IGN"));
    CHECK_EQ(b2b_t_dispatch(
                 "http://me.ign.com/en/videos/112203/video/how-hitman"),
             std::string("IGNVideo"));
    CHECK_EQ(b2b_t_dispatch(
                 "https://www.ign.com/videos/112203/video/how-hitman"),
             std::string("IGN"));  // overlap: IGN wins upstream
    CHECK_EQ(b2b_t_dispatch(
                 "http://www.ign.com/articles/2014/08/15/rewind-theater"),
             std::string("IGNArticle"));
    CHECK_EQ(b2b_t_dispatch(
                 "http://me.ign.com/en/feature/15775/100-little-things"),
             std::string("IGNArticle"));
    // Iqiyi / Iq shapes.
    CHECK_EQ(b2b_t_dispatch("http://www.iqiyi.com/v_19rrojlavg.html"),
             std::string("Iqiyi"));
    CHECK_EQ(b2b_t_dispatch("http://www.pps.tv/w_19rrbav0ph.html"),
             std::string("Iqiyi"));
    CHECK_EQ(b2b_t_dispatch(
                 "https://www.iq.com/play/one-piece-episode-1000-"
                 "1ma1i6ferf4"),
             std::string("Iq"));
    CHECK_EQ(b2b_t_dispatch(
                 "https://www.iq.com/album/one-piece-1999-1bk9icvr331"),
             std::string("IqAlbum"));
    CHECK_EQ(b2b_t_dispatch("https://example.com/videos/x"),
             std::string(""));
}

static void test_b2b_hotstar() {
    auto ctx = b2b_t_ctx();
    Value v = b2b_t_extract(
        "https://www.hotstar.com/tv/ek-bhram/s-2116/janhvi/1000234847",
        ctx);
    CHECK_EQ(b2b_t_str(v, "id"), std::string("1000234847"));
    CHECK_EQ(b2b_t_str(v, "title"),
             std::string("Janhvi Targets Suman"));
    CHECK_EQ(b2b_t_str(v, "channel"), std::string("StarPlus"));
    CHECK_EQ(b2b_t_str(v, "channel_id"), std::string("821"));
    CHECK_EQ(b2b_t_str(v, "season_id"), std::string("1260004607"));
    CHECK_EQ(b2b_t_num(v, "episode_number"), 8);
    CHECK_EQ(b2b_t_num(v, "timestamp"), 1556670600);
    // 2 HLS variants + 1 DASH representation; widevine set skipped.
    CHECK_EQ(b2b_t_arr(v, "formats"), size_t(3));
    const Value& f0 = b2b_t_at(v, "formats", 0);
    CHECK(b2b_t_contains(b2b_t_str(f0, "url"), "v720.m3u8"));
    CHECK_EQ(b2b_t_str(f0, "language"), std::string("hin"));
    CHECK_EQ(b2b_t_num(f0, "audio_channels"), 2);
    CHECK(b2b_t_contains(b2b_t_str(f0, "format_note"), "tv"));
    const Value* hdrs = f0.find("http_headers");
    CHECK(hdrs && b2b_t_str(*hdrs, "Referer") ==
                      "https://www.hotstar.com/in");
    // Manifest host rewritten //staragvod1 -> //staragvodweb1.
    CHECK_EQ(b2b_t_seen_count("staragvodweb1.example.com/hs/master.m3u8"),
             1);
    // Subtitles from the HLS master.
    const Value* subs = v.find("subtitles");
    CHECK(subs && subs->find("en") != nullptr);
    // API request shape: placeholder auth, no usertoken.
    const B2bReq* watch =
        b2b_t_seen_first("api/internal/bff/v2/pages/watch");
    CHECK(watch != nullptr);
    CHECK(watch->headers.count("hotstarauth") == 1);
    CHECK(b2b_t_contains(watch->headers.at("hotstarauth"), "~hmac="));
    CHECK(watch->headers.count("x-hs-usertoken") == 0);
    CHECK_EQ(watch->headers.at("x-hs-device-id"),
             std::string("placeholder-device-id"));
    CHECK_EQ(watch->query.at("content_id"), std::string("1000234847"));
    CHECK_EQ(watch->query.at("filters"),
             std::string("content_type=EPISODE"));

    // Config-arg ignore: res=hd drops the HLS set.
    auto ctx2 = b2b_t_ctx(Value::object(
        {{"extractor_args",
          Value::object({{"hotstar",
                          Value::object({{"res", Value::array(
                                                     {Value("hd")})}})}})}}));
    Value v2 = b2b_t_extract(
        "https://www.hotstar.com/tv/ek-bhram/s-2116/janhvi/1000234847",
        ctx2);
    CHECK_EQ(b2b_t_arr(v2, "formats"), size_t(1));  // DASH only

    // drmProtected -> report_drm.
    auto ctx3 = b2b_t_ctx();
    std::string err = b2b_t_error([&] {
        b2b_t_extract("https://www.hotstar.com/episode/x/1000000001",
                      ctx3);
    });
    CHECK_EQ(err, std::string("This video is DRM protected"));
    // Softened by ignore_no_formats_error: extraction continues.
    auto ctx4 = b2b_t_ctx(
        Value::object({{"ignore_no_formats_error", Value(true)}}));
    Value v4 = b2b_t_extract(
        "https://www.hotstar.com/episode/x/1000000001", ctx4);
    CHECK(b2b_t_arr(v4, "formats") > 0);
    CHECK_EQ(b2b_warnings.size(), size_t(1));

    // Widevine-only -> DRM error; f4m-only -> no-access error.
    auto ctx5 = b2b_t_ctx();
    CHECK_EQ(b2b_t_error([&] {
                 b2b_t_extract(
                     "https://www.hotstar.com/episode/x/1000000002",
                     ctx5);
             }),
             std::string("This video is DRM protected"));
    auto ctx6 = b2b_t_ctx();
    CHECK_EQ(b2b_t_error([&] {
                 b2b_t_extract(
                     "https://www.hotstar.com/episode/x/1000000003",
                     ctx6);
             }),
             std::string("Your account does not have access to this "
                         "content"));
}

static void test_b2b_hotstar_prefix_series() {
    auto ctx = b2b_t_ctx();
    Value p = b2b_t_extract("hotstar:movies:1260009879", ctx);
    CHECK_EQ(b2b_t_str(p, "_type"), std::string("url"));
    CHECK_EQ(b2b_t_str(p, "url"),
             std::string("https://www.hotstar.com/movies/ignore_me/"
                         "1260009879"));
    CHECK_EQ(b2b_t_str(p, "ie_key"), std::string("HotStar"));
    CHECK_EQ(b2b_t_str(p, "id"), std::string("1260009879"));
    Value p2 = b2b_t_extract("hotstar:1000076273", ctx);
    CHECK_EQ(b2b_t_str(p2, "url"),
             std::string("https://www.hotstar.com/ignore_me/1000076273"));

    auto ctx2 = b2b_t_ctx();
    Value s = b2b_t_extract(
        "https://www.hotstar.com/in/tv/radhakrishn/1260000646", ctx2);
    CHECK_EQ(b2b_t_str(s, "_type"), std::string("playlist"));
    CHECK_EQ(b2b_t_str(s, "id"), std::string("1260000646"));
    CHECK_EQ(b2b_t_arr(s, "entries"), size_t(2));  // empty cid skipped
    const Value& e0 = b2b_t_at(s, "entries", 0);
    CHECK_EQ(b2b_t_str(e0, "url"),
             std::string("https://www.hotstar.com/in/tv/radhakrishn/"
                         "1260000646/ignore_me/1000234847"));
    CHECK_EQ(b2b_t_str(e0, "ie_key"), std::string("HotStar"));
    CHECK_EQ(b2b_t_str(e0, "title"), std::string("Ep One"));
    CHECK_EQ(b2b_t_seen_count("tray/g/1/items"), 1);  // <100 stops
    const B2bReq* tray = b2b_t_seen_first("tray/g/1/items");
    CHECK_EQ(tray->query.at("eid"), std::string("424242"));
    CHECK_EQ(tray->query.at("tao"), std::string("0"));
    CHECK_EQ(tray->query.at("tas"), std::string("100"));
}

static void test_b2b_ign() {
    auto ctx = b2b_t_ctx();
    Value v = b2b_t_extract(
        "http://www.ign.com/videos/2013/06/05/the-last-of-us-review",
        ctx);
    CHECK_EQ(b2b_t_str(v, "id"),
             std::string("8f862beef863986b2785559b9e1aa599"));
    CHECK_EQ(b2b_t_str(v, "display_id"),
             std::string("the-last-of-us-review"));
    CHECK_EQ(b2b_t_str(v, "title"),
             std::string("The Last of Us Review"));
    CHECK_EQ(b2b_t_str(v, "description"), std::string("A review"));
    CHECK_EQ(b2b_t_num(v, "duration"), 440);
    CHECK(b2b_t_num(v, "timestamp") > 0);
    // 1 HLS + 1 asset + 1 mezzanine.
    CHECK_EQ(b2b_t_arr(v, "formats"), size_t(3));
    bool saw_asset = false, saw_mezz = false;
    for (const Value& f : v.find("formats")->as_array()) {
        if (b2b_t_contains(b2b_t_str(f, "url"), "720.mp4")) {
            saw_asset = true;
            CHECK_EQ(b2b_t_num(f, "tbr"), 2000);
            CHECK_EQ(b2b_t_num(f, "fps"), 30);
        }
        if (b2b_t_str(f, "format_id") == "mezzanine") saw_mezz = true;
    }
    CHECK(saw_asset && saw_mezz);
    CHECK_EQ(b2b_t_arr(v, "thumbnails"), size_t(1));
    CHECK_EQ(b2b_t_arr(v, "tags"), size_t(1));
    CHECK_EQ(b2b_t_at(v, "tags", 0).as_string(),
             std::string("Review"));

    // Playlist from content-feed-grid only.
    auto ctx2 = b2b_t_ctx();
    Value pl = b2b_t_extract("https://www.ign.com/videos", ctx2);
    CHECK_EQ(b2b_t_str(pl, "id"), std::string("all"));
    CHECK_EQ(b2b_t_arr(pl, "entries"), size_t(2));
    CHECK_EQ(b2b_t_str(b2b_t_at(pl, "entries", 0), "url"),
             std::string("https://www.ign.com/videos/2024/01/02/"
                         "first-video"));
    CHECK_EQ(b2b_t_str(b2b_t_at(pl, "entries", 0), "ie_key"),
             std::string("IGN"));
}

static void test_b2b_ign_video_article() {
    auto ctx = b2b_t_ctx();
    Value v = b2b_t_extract(
        "http://me.ign.com/en/videos/112203/video/how-hitman", ctx);
    CHECK_EQ(b2b_t_str(v, "id"), std::string("e9be7ea8"));
    CHECK_EQ(b2b_t_str(v, "display_id"), std::string("112203"));
    CHECK_EQ(b2b_t_str(v, "title"), std::string("Hitman"));
    CHECK_EQ(b2b_t_arr(v, "formats"), size_t(1));
    CHECK_EQ(b2b_t_seen_count("me.ign.com/en/videos/112203/video/embed"), 1);

    // Redirect with ?url= -> IGN url_result.
    auto ctx2 = b2b_t_ctx();
    Value r = b2b_t_extract(
        "https://me.ign.com/ar/ratchet/144327/trailer/embed", ctx2);
    CHECK_EQ(b2b_t_str(r, "url"),
             std::string("https://www.ign.com/videos/ratchet-video"));
    CHECK_EQ(b2b_t_str(r, "ie_key"), std::string("IGN"));

    // No player, redirected elsewhere -> generic url_result.
    auto ctx3 = b2b_t_ctx();
    Value g = b2b_t_extract(
        "http://adria.ign.com/sherlock/9687/trailer/embed", ctx3);
    CHECK_EQ(b2b_t_str(g, "url"),
             std::string("https://example.com/elsewhere"));
    CHECK(!b2b_t_has(g, "ie_key"));

    // Article API path.
    auto ctx4 = b2b_t_ctx();
    Value a = b2b_t_extract(
        "http://www.ign.com/articles/2014/08/15/rewind-theater", ctx4);
    CHECK_EQ(b2b_t_str(a, "id"), std::string("53"));
    CHECK_EQ(b2b_t_str(a, "title"), std::string("Rewind Theater"));
    CHECK_EQ(b2b_t_arr(a, "entries"), size_t(3));
    CHECK_EQ(b2b_t_str(b2b_t_at(a, "entries", 0), "ie_key"),
             std::string("IGN"));
    CHECK_EQ(b2b_t_str(b2b_t_at(a, "entries", 2), "url"),
             std::string("https://www.youtube.com/embed/abc"));

    // Article fallback: Next.js apolloState, promo skipped.
    auto ctx5 = b2b_t_ctx();
    Value fb = b2b_t_extract(
        "https://www.ign.com/articles/2021-mvp-named-in-puppy-bowl",
        ctx5);
    CHECK_EQ(b2b_t_arr(fb, "entries"), size_t(1));
    CHECK_EQ(b2b_t_str(b2b_t_at(fb, "entries", 0), "id"),
             std::string("vid1"));
    CHECK_EQ(b2b_t_str(b2b_t_at(fb, "entries", 0), "display_id"),
             std::string("2021-mvp-named-in-puppy-bowl"));

    // Article fallback: dable:item_id + flashvars.
    auto ctx6 = b2b_t_ctx();
    Value fl = b2b_t_extract(
        "https://www.ign.com/articles/flashvars-article", ctx6);
    CHECK_EQ(b2b_t_str(fl, "id"), std::string("777"));
    CHECK_EQ(b2b_t_str(fl, "title"), std::string("Flash Article"));
    CHECK_EQ(b2b_t_arr(fl, "entries"), size_t(1));
    CHECK_EQ(b2b_t_str(b2b_t_at(fl, "entries", 0), "url"),
             std::string("https://www.ign.com/videos/flash-video"));
}

static void test_b2b_iqiyi() {
    auto ctx = b2b_t_ctx();
    Value v = b2b_t_extract("http://www.iqiyi.com/v_19rrojlavg.html",
                            ctx);
    CHECK_EQ(b2b_t_str(v, "id"),
             std::string("9c1fb1b99d192b21c559e5a1a2cb3c73"));
    CHECK_EQ(b2b_t_str(v, "title"), std::string("Iqiyi Title"));
    CHECK_EQ(b2b_t_arr(v, "formats"), size_t(2));  // no m3utx skipped
    CHECK_EQ(b2b_t_str(b2b_t_at(v, "formats", 0), "format_id"),
             std::string("2"));
    CHECK_EQ(b2b_t_num(b2b_t_at(v, "formats", 0), "quality"), 3);
    CHECK_EQ(b2b_t_num(b2b_t_at(v, "formats", 1), "quality"), 7);
    CHECK_EQ(b2b_t_str(b2b_t_at(v, "formats", 0), "protocol"),
             std::string("m3u8_native"));
    // Signing shape with placeholder key/src.
    const B2bReq* raw = b2b_t_seen_first("cache.m.iqiyi.com/jp/tmts/");
    CHECK(raw != nullptr);
    CHECK_EQ(raw->query.at("src"),
             std::string("placeholder-iqiyi-src"));
    CHECK_EQ(raw->query.at("sc"),
             b2b_t_md5(raw->query.at("t") + "placeholder-iqiyi-key" +
                       "12345"));

    // Geo error code.
    auto ctx2 = b2b_t_ctx();
    std::string err = b2b_t_error([&] {
        b2b_t_extract("http://www.iqiyi.com/v_geo.html", ctx2);
    });
    CHECK(b2b_t_contains(err, "geo restriction"));

    // Album playlist fallback (no tvid).
    auto ctx3 = b2b_t_ctx();
    Value pl = b2b_t_extract("http://www.iqiyi.com/a_19rrhb8ce1.html",
                             ctx3);
    CHECK_EQ(b2b_t_str(pl, "id"), std::string("202918101"));
    CHECK_EQ(b2b_t_str(pl, "title"), std::string("Slam Dunk"));
    CHECK_EQ(b2b_t_arr(pl, "entries"), size_t(3));
    CHECK_EQ(b2b_t_str(b2b_t_at(pl, "entries", 2), "url"),
             std::string("http://www.iqiyi.com/v_ep3.html"));
}

static void test_b2b_iq() {
    auto ctx = b2b_t_ctx();
    Value v = b2b_t_extract(
        "https://www.iq.com/play/one-piece-episode-1000-1ma1i6ferf4",
        ctx);
    CHECK_EQ(b2b_t_str(v, "id"), std::string("1ma1i6ferf4"));
    CHECK_EQ(b2b_t_str(v, "title"),
             std::string("One Piece Ep 1000"));
    CHECK_EQ(b2b_t_num(v, "duration"), 1430);
    CHECK_EQ(b2b_t_num(v, "episode_number"), 1000);
    CHECK_EQ(b2b_t_str(v, "series"), std::string("One Piece"));
    CHECK_EQ(b2b_t_num(v, "age_limit"), 13);
    CHECK(b2b_t_num(v, "average_rating") > 9);
    CHECK_EQ(b2b_t_arr(v, "categories"), size_t(1));
    CHECK_EQ(b2b_t_arr(v, "cast"), size_t(1));
    // bid 500 (m3u8Url) + bid 100 (inline ts); 999 unknown.
    CHECK_EQ(b2b_t_arr(v, "formats"), size_t(2));
    bool saw720 = false, saw240 = false;
    for (const Value& f : v.find("formats")->as_array()) {
        if (b2b_t_str(f, "format_note") == "720P") {
            saw720 = true;
            CHECK_EQ(b2b_t_num(f, "width"), 1280);
            CHECK_EQ(b2b_t_num(f, "quality"), 1);  // updated tag order
        }
        if (b2b_t_str(f, "format_note") == "240P") saw240 = true;
    }
    CHECK(saw720 && saw240);
    const Value* subs = v.find("subtitles");
    CHECK(subs && subs->find("en") != nullptr);
    CHECK_EQ(subs->find("en")->as_array().size(), size_t(2));
    // Warnings: preview + unknown bid.
    bool saw_preview = false, saw_unknown = false;
    for (const std::string& w : b2b_warnings) {
        if (b2b_t_contains(w, "preview video is limited"))
            saw_preview = true;
        if (b2b_t_contains(w, "Unknown format id: 999"))
            saw_unknown = true;
    }
    CHECK(saw_preview && saw_unknown);
    // Player JS: module 1 fetched (reversed), module 0 not needed.
    CHECK_EQ(b2b_t_seen_count("chunks/1.bbb222.js"), 1);
    CHECK_EQ(b2b_t_seen_count("chunks/0.aaa111.js"), 0);
    // Dash signing shape via fixture cmd5x S(...).
    const B2bReq* dash = b2b_t_seen_first("cache-video.iq.com/dash?");
    CHECK(dash != nullptr);
    CHECK(b2b_t_contains(dash->url, "authKey=S(S()"));
    CHECK(b2b_t_contains(dash->url, "&vf=S(/dash?"));
    CHECK(b2b_t_contains(dash->url, "ut=0"));
    CHECK(b2b_t_contains(dash->url, "src=ptid123"));
}

static void test_b2b_iq_album() {
    auto ctx = b2b_t_ctx();
    Value pl = b2b_t_extract(
        "https://www.iq.com/album/one-piece-1999-1bk9icvr331", ctx);
    CHECK_EQ(b2b_t_str(pl, "id"), std::string("1bk9icvr331"));
    CHECK_EQ(b2b_t_str(pl, "title"), std::string("One Piece"));
    CHECK_EQ(b2b_t_str(pl, "description"), std::string("Album desc"));
    CHECK_EQ(b2b_t_arr(pl, "entries"), size_t(2));
    CHECK_EQ(b2b_t_str(b2b_t_at(pl, "entries", 0), "url"),
             std::string("https://www.iq.com/play/ep1-aaa"));
    CHECK_EQ(b2b_t_str(b2b_t_at(pl, "entries", 0), "ie_key"),
             std::string("Iq"));
    CHECK_EQ(b2b_t_str(b2b_t_at(pl, "entries", 1), "url"),
             std::string("https://www.iq.com/play/bbb"));
    const B2bReq* page =
        b2b_t_seen_first("episodeListSource/987");
    CHECK(page != nullptr);
    CHECK_EQ(page->query.at("startOrder"), std::string("1"));
    CHECK_EQ(page->query.at("endOrder"), std::string("2"));

    auto ctx2 = b2b_t_ctx();
    Value single = b2b_t_extract(
        "https://www.iq.com/album/movie-22yjnij099k", ctx2);
    CHECK_EQ(b2b_t_str(single, "url"),
             std::string("https://www.iq.com/play/22yjnij099k"));
    CHECK_EQ(b2b_t_str(single, "ie_key"), std::string("Iq"));
}

void run_batch2b_tests() {
    test_b2b_dispatch();
    test_b2b_hotstar();
    test_b2b_hotstar_prefix_series();
    test_b2b_ign();
    test_b2b_ign_video_article();
    test_b2b_iqiyi();
    test_b2b_iq();
    test_b2b_iq_album();
}


// DRAFT tests for batch2 part C (iwara.py + lbry.py). Canned
// fixtures only; no real site is contacted. Fixtures/expected
// values mirror batch2_draft_c_oracle.py.
//
// Coordinator: paste into the batch2 test file, call
// run_batch2_c_tests() from main(), and declare
// register_iwara_lbry_extractors in the group header.
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH2C_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch2_draft_c.cpp batch2_draft_c_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch2_c
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch2_draft_c.cpp (coordinator: group header).
void register_iwara_lbry_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool b2c_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool b2c_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string b2c_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double b2c_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -99999;
}
static size_t b2c_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& b2c_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Fake JWTs (payload exp only; signature is not verified upstream
// either -- jwt_decode_hs256 only decodes). exp 4102444800 = 2100,
// exp 1000000000 = 2001 (expired).
static const char* kB2cUserJwt =
    "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJleHAiOjQxMDI0NDQ4MDB9."
    "fakesig";
static const char* kB2cMediaJwt =
    "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJleHAiOjQxMDI0NDQ4MDB9."
    "mediasig";
static const char* kB2cExpiredJwt =
    "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJleHAiOjEwMDAwMDAwMDB9."
    "fakesig";

// Request log: "url|video_id|data|headers|query" per fetch.
static std::vector<std::string> b2c_seen;
static std::vector<std::string> b2c_warnings;
static std::vector<std::string> b2c_screen;
static bool b2c_user_expired_first = false;
static bool b2c_media_expired_first = false;
static int b2c_login_calls = 0;
static int b2c_media_calls = 0;
static int b2c_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : b2c_seen)
        if (b2c_t_contains(u, sub)) ++n;
    return n;
}
static bool b2c_seen_any(const std::string& sub) {
    return b2c_seen_count(sub) > 0;
}

static std::string b2c_results_json(const std::string& prefix, int n) {
    std::string out = "{\"results\":[";
    for (int i = 0; i < n; ++i) {
        if (i) out += ",";
        out += "{\"id\":\"" + prefix + std::to_string(i) + "\"}";
    }
    return out + "]}";
}

static const char* kB2cMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
    "https://cdn.example.com/hls/720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\n"
    "https://cdn.example.com/hls/360.m3u8\n";

static ExtractContext b2c_t_ctx(
    const Value& params = Value::object({})) {
    b2c_seen.clear();
    b2c_warnings.clear();
    b2c_screen.clear();
    b2c_login_calls = 0;
    b2c_media_calls = 0;
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        std::string log = u + "|" + req.video_id.value_or("") + "|" +
                          req.data.value_or("<nodata>") + "|";
        for (const auto& h : req.headers)
            log += h.first + ":" + h.second + ";";
        log += "|";
        for (const auto& q : req.query)
            log += q.first + "=" + q.second + ";";
        b2c_seen.push_back(log);
        auto mk = [&](const std::string& c) { return FetchResult{c, u}; };
        auto mkf = [&](const std::string& c, const std::string& f) {
            return FetchResult{c, f};
        };
        auto has = [&](const char* sub) {
            return b2c_t_contains(u, sub);
        };
        std::string data = req.data.value_or("");
        auto dhas = [&](const char* sub) {
            return b2c_t_contains(data, sub);
        };
        auto qget = [&](const char* k) -> std::string {
            auto it = req.query.find(k);
            return it == req.query.end() ? "" : it->second;
        };

        // ---- iwara auth ----
        if (has("api.iwara.tv/user/login")) {
            ++b2c_login_calls;
            if (dhas("bad@example.com"))
                return mk(R"J({"message":"errors.invalidLogin"})J");
            if (dhas("empty@example.com"))
                return mk(R"J({"message":""})J");
            if (dhas("nomsg@example.com")) return mk("{}");
            if (b2c_user_expired_first && b2c_login_calls == 1)
                return mk(std::string("{\"token\":\"") + kB2cExpiredJwt +
                          "\"}");
            return mk(std::string("{\"token\":\"") + kB2cUserJwt + "\"}");
        }
        if (has("api.iwara.tv/user/token")) {
            ++b2c_media_calls;
            if (b2c_media_expired_first && b2c_media_calls == 1)
                return mk(std::string("{\"accessToken\":\"") +
                          kB2cExpiredJwt + "\"}");
            return mk(std::string("{\"accessToken\":\"") + kB2cMediaJwt +
                      "\"}");
        }
        // ---- iwara video ----
        if (has("api.iwara.tv/video/vid123"))
            return mk(
                R"J({"title":"Main Title","body":"A description","rating":"ecchi","user":{"name":"Uploader One","username":"up1"},"tags":[{"id":"tag1"},{"id":"tag2"},{}],"numLikes":6133,"numViews":1050343,"numComments":1,"createdAt":"2023-03-13T18:30:13.000Z","updatedAt":"2023-06-14T00:00:00.000Z","file":{"id":"file-uuid-1"},"fileUrl":"https://files.example.com/video/file123.mp4?expires=1893456000&x=1"})J");
        if (has("api.iwara.tv/video/embed1"))
            return mk(
                R"J({"rating":"general","embedUrl":"https://embed.example.com/x"})J");
        if (has("api.iwara.tv/video/unplay1")) return mk("{}");
        if (has("api.iwara.tv/video/priv1"))
            return mk(R"J({"message":"errors.privateVideo"})J");
        if (has("api.iwara.tv/video/notfound1"))
            return mk(R"J({"message":"errors.notFound"})J");
        if (has("api.iwara.tv/video/err1"))
            return mk(R"J({"message":"errors.somethingElse"})J");
        if (has("api.iwara.tv/video/sparse1"))
            return mk(
                R"J({"rating":"general","fileUrl":"https://files.example.com/sparse.mp4?expires=123"})J");
        if (has("api.iwara.tv/video/noexp1"))
            return mk(
                R"J({"fileUrl":"https://files.example.com/noexp.mp4"})J");
        if (has("files.example.com/video/file123.mp4"))
            return mk(
                R"J([{"name":"preview","src":{"view":"//cdn.example.com/preview.mp4"},"type":"video/mp4"},{"name":"360","src":{"download":"https://cdn.example.com/360.mp4"},"type":"video/mp4"},{"name":"540","src":{"view":"httpss://cdn.example.com/540.webm"},"type":"video/webm"},{"name":"Source","src":{},"type":"video/mp4"},{"name":"720","src":{"view":""},"type":"video/xyz"}])J");
        if (has("files.example.com/sparse.mp4")) return mk("[{}]");
        // ---- iwara user / playlist ----
        if (has("api.iwara.tv/profile/user1"))
            return mk(R"J({"user":{"id":"u-123","name":"User One"}})J");
        if (has("api.iwara.tv/profile/user2"))
            return mk(R"J({"user":{"id":"u-2","name":"User Two"}})J");
        if (has("api.iwara.tv/profile/noid"))
            return mk(R"J({"user":{"name":""}})J");
        if (has("api.iwara.tv/playlist/abc-123"))
            return mk(
                "{\"title\":{\"name\":\"PL Title\"},\"results\":[" +
                [&] {
                    std::string s;
                    for (int i = 0; i < 32; ++i) {
                        if (i) s += ",";
                        s += "{\"id\":\"p" + std::to_string(i) + "\"}";
                    }
                    return s;
                }() +
                "]}");
        if (has("api.iwara.tv/playlist/def-456"))
            return mk(
                R"J({"title":"String Title","results":[{"id":"x1"}]})J");
        if (has("api.iwara.tv/videos")) {
            std::string user = qget("user");
            std::string page = qget("page");
            if (user == "u-123" && page == "0")
                return mk(b2c_results_json("v", 32));
            if (user == "u-123" && page == "1")
                return mk(
                    R"J({"results":[{"id":"va"},{"id":"vb"},{},{"id":123}]})J");
            if (user == "u-2" && page == "0")
                return mk(b2c_results_json("w", 32));
            if (user == "u-2" && page == "1")
                return mk(R"J({"results":[]})J");
            if (user == "None")
                return mk(R"J({"results":[{"id":"only1"}]})J");
            if (user.empty() && page == "1")  // playlist page 2
                return mk(R"J({"results":[{"id":"plast"}]})J");
            return mk(R"J({"results":[]})J");
        }
        // ---- lbry proxy ----
        if (has("api.lbry.tv/api/v1/proxy")) {
            if (dhas(R"J("method":"resolve")J")) {
                if (dhas("lbry://@Chan#1/Video#e"))
                    return mk(
                        R"J({"result":{"lbry://@Chan#1/Video#e":{"claim_id":"claim123","timestamp":1595694354,"value":{"stream_type":"video","title":"Video Title","thumbnail":{"url":"https://thumb.example.com/t.png"},"description":"Desc","license":"None","release_time":1595340697,"tags":["a","",0,"b"],"video":{"duration":346,"width":1280,"height":720},"source":{"name":"movie.mp4","media_type":"video/mp4","size":12345}},"signing_channel":{"name":"@Chan","claim_id":"chan123","value":{"title":"Chan Title"}}}}})J");
                if (dhas("lbry://@Chan#1/Song#a"))
                    return mk(
                        R"J({"result":{"lbry://@Chan#1/Song#a":{"claim_id":"song123","value":{"stream_type":"audio","title":"Song","audio":{"duration":2570},"source":{"name":"song","media_type":"audio/mpeg","size":999}}}}})J");
                if (dhas("lbry://Plain:1"))
                    return mk(
                        R"J({"result":{"lbry://Plain:1":{"claim_id":"plain123","value":{"stream_type":"video","title":"Plain","source":{"name":123,"media_type":"video/webm"}}}}})J");
                if (dhas("lbry://@Live#1/stream#d"))
                    return mk(
                        R"J({"result":{"lbry://@Live#1/stream#d":{"claim_id":"liveclaim","value_type":"stream","value":{"stream_type":"livestream","title":"Live Title"},"signing_channel":{"name":"@Live","claim_id":"livechan","value":{"title":"Live Chan"}}}}})J");
                if (dhas("lbry://@Live#2/stream#e"))
                    return mk(
                        R"J({"result":{"lbry://@Live#2/stream#e":{"claim_id":"liveclaim2","value_type":"stream","value":{"stream_type":"livestream","title":"Not Live"},"signing_channel":{"name":"@Live","claim_id":"livechan2","value":{"title":"Live Chan"}}}}})J");
                if (dhas("lbry://@Bin#1/file#b"))
                    return mk(
                        R"J({"result":{"lbry://@Bin#1/file#b":{"claim_id":"bin123","value_type":"stream","value":{"stream_type":"binary","title":"Bin"}}}})J");
                if (dhas("lbry://@Err#1/Video#e"))
                    return mk(
                        R"J({"error":{"code":-32602,"message":"bad claim"}})J");
                if (dhas(R"J("urls":"lbry://@Chan#1")J"))
                    return mk(
                        R"J({"result":{"lbry://@Chan#1":{"claim_id":"chan123","value":{"title":"Chan Title","description":"Chan desc"}}}})J");
                // Generic resolve fallback: binary stream, so
                // extraction stops with UnsupportedError after the
                // resolve request (display-id transform checks).
                return mk(
                    "{\"result\":{\"" +
                    [&] {
                        size_t a = data.find("lbry://");
                        size_t b = data.find('"', a);
                        return data.substr(a, b - a);
                    }() +
                    "\":{\"claim_id\":\"gen123\",\"value_type\":"
                    "\"stream\",\"value\":{\"stream_type\":"
                    "\"binary\"}}}}");
            }
            if (dhas(R"J("method":"get")J")) {
                if (dhas("lbry://@Chan#1/Video#e"))
                    return mk(
                        R"J({"result":{"streaming_url":"https://cdn.example.com/api/v2/stream/claim123/file.mp4"}})J");
                if (dhas("lbry://@Chan#1/Song#a"))
                    return mk(
                        R"J({"result":{"streaming_url":"https://cdn.example.com/api/v1/stream/song.mp3"}})J");
                if (dhas("lbry://Plain:1"))
                    return mk(
                        R"J({"result":{"streaming_url":"https://cdn.example.com/api/v2/stream/plain.webm"}})J");
                return mk(R"J({"result":{}})J");
            }
            if (dhas(R"J("method":"claim_search")J")) {
                if (!dhas("claim_type")) {
                    // LBRYPlaylist first lookup.
                    if (dhas("ffef782f27486f0ac138bde8777f72ebdd0548c2"))
                        return mk(
                            R"J({"result":{"items":[{"value":{"title":"PL Title","description":"","claims":["c1",123,"c2"]}}]}})J");
                    return mk(R"J({"result":{"items":[]}})J");
                }
                if (dhas(R"J("channel_ids":["chan123"])J"))
                    return mk(
                        R"J({"result":{"items":[{"name":"Video-One","claim_id":"aaa111","timestamp":1595694354,"value":{"stream_type":"video","title":"Entry One","video":{"duration":10}},"signing_channel":{"name":"@Chan","claim_id":"chan123","value":{"title":"Chan Title"}}},{"name":"Video-Two","claim_id":"bbb222","value":{"stream_type":"audio","title":"Entry Two","audio":{"duration":20}}},{"claim_id":"noname"},{"name":"NoClaim","claim_id":""}]}})J");
                if (dhas(R"J("claim_ids":["c1","c2"])J"))
                    return mk(
                        R"J({"result":{"items":[{"name":"PL-Video","claim_id":"ccc333","value":{"stream_type":"video","title":"PL Entry","video":{"duration":30}}}]}})J");
                return mk(R"J({"result":{"items":[]}})J");
            }
            return mk(R"J({"result":{}})J");
        }
        if (has("api.odysee.live/livestream/is_live")) {
            if (qget("channel_claim_id") == "livechan")
                return mk(
                    R"J({"data":{"Live":true,"VideoURL":"https://cdn.example.com/live/index.m3u8"}})J");
            return mk(
                R"J({"data":{"Live":false,"VideoURL":"https://cdn.example.com/live/index.m3u8"}})J");
        }
        // ---- lbry streaming / manifests ----
        if (has("cdn.example.com/api/v3/stream/claim123/file.mp4"))
            return mk("binary");
        if (has("cdn.example.com/api/v2/stream/claim123/file.mp4"))
            return mkf("", "https://cdn.example.com/hls/master.m3u8");
        if (has("cdn.example.com/api/v3/stream/song.mp3"))
            return mk("binary");
        if (has("cdn.example.com/api/v1/stream/song.mp3")) return mk("");
        if (has("cdn.example.com/hls/master.m3u8"))
            return mk(kB2cMasterM3u8);
        if (has("cdn.example.com/live/index.m3u8"))
            return mk(kB2cMasterM3u8);
        if (has("cdn.example.com/api/v3/stream/plain.webm"))
            return mk("binary");
        // plain.webm HEAD probe fails (fatal=False upstream).
        return std::nullopt;
    };
    ExtractContext ctx = make_context(
        fetch, params,
        [](const std::string& w) { b2c_warnings.push_back(w); },
        [](const std::string& s) { b2c_screen.push_back(s); });
    return ctx;
}

static std::vector<std::shared_ptr<InfoExtractor>> b2c_registry() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_iwara_lbry_extractors(out);
    return out;
}
// First-suitable dispatch over the draft registry (the group
// registration is not merged yet).
static Value b2c_t_extract(const std::string& url, ExtractContext& ctx) {
    for (auto& ie : b2c_registry()) {
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    }
    throw UnsupportedError(url);
}
static std::string b2c_t_dispatch(const std::string& url) {
    for (auto& ie : b2c_registry()) {
        if (ie->suitable(url)) {
            auto id = ie->match_id(url);
            return ie->ie_key() + ":" + id.value_or("<none>");
        }
    }
    return "<none>";
}
template <typename F>
static std::string b2c_t_throws(F&& f, bool* expected = nullptr) {
    try {
        f();
    } catch (const ExtractorError& e) {
        if (expected) *expected = e.expected;
        return e.what();
    } catch (const std::exception& e) {
        return std::string("<other>") + e.what();
    }
    return "<nothrow>";
}

static void run_batch2_c_tests() {
    // ---- registration / dispatch ----
    {
        auto reg = b2c_registry();
        CHECK_EQ(reg.size(), size_t(6));
        // _extractors.py order, not file order (see draft header).
        CHECK_EQ(reg[0]->ie_key(), std::string("Iwara"));
        CHECK_EQ(reg[1]->ie_key(), std::string("IwaraPlaylist"));
        CHECK_EQ(reg[2]->ie_key(), std::string("IwaraUser"));
        CHECK_EQ(reg[3]->ie_key(), std::string("LBRY"));
        CHECK_EQ(reg[4]->ie_key(), std::string("LBRYChannel"));
        CHECK_EQ(reg[5]->ie_key(), std::string("LBRYPlaylist"));
        CHECK(reg[0]->working() && reg[3]->working());
    }
    CHECK_EQ(b2c_t_dispatch("https://www.iwara.tv/video/k2ayoueezfkx6gvq"),
             std::string("Iwara:k2ayoueezfkx6gvq"));
    CHECK_EQ(b2c_t_dispatch("https://ecchi.iwara.tv/videos/abc123/x"),
             std::string("Iwara:abc123"));
    CHECK_EQ(b2c_t_dispatch("https://iwara.tv/profile/user792540/videos"),
             std::string("IwaraUser:user792540"));
    CHECK_EQ(b2c_t_dispatch(
                 "https://iwara.tv/playlist/"
                 "458e5486-36a4-4ac0-b233-7e9eef01025f"),
             std::string(
                 "IwaraPlaylist:458e5486-36a4-4ac0-b233-7e9eef01025f"));
    CHECK_EQ(b2c_t_dispatch("https://lbry.tv/@Mantega:1/First-day-LBRY:1"),
             std::string("LBRY:@Mantega:1/First-day-LBRY:1"));
    CHECK_EQ(b2c_t_dispatch("https://lbry.tv/Episode-1:e7"),
             std::string("LBRY:Episode-1:e7"));
    CHECK_EQ(b2c_t_dispatch(
                 "https://lbry.tv/$/embed/Episode-1/"
                 "e7d93d772bd87e2b62d5ab993c1c3ced86ebb396"),
             std::string(
                 "LBRY:Episode-1/e7d93d772bd87e2b62d5ab993c1c3ced86ebb396"));
    CHECK_EQ(b2c_t_dispatch("lbry://@lbry#3f/odysee#7"),
             std::string("LBRY:@lbry#3f/odysee#7"));
    // Bare channel does not match LBRY (disjoint patterns).
    CHECK_EQ(b2c_t_dispatch("https://lbry.tv/@LBRYFoundation:0"),
             std::string("LBRYChannel:@LBRYFoundation:0"));
    CHECK_EQ(b2c_t_dispatch("lbry://@lbry#3f"),
             std::string("LBRYChannel:@lbry#3f"));
    CHECK_EQ(b2c_t_dispatch("https://lbry.tv/@chan:1?foo=bar"),
             std::string("LBRYChannel:@chan:1"));
    CHECK_EQ(b2c_t_dispatch(
                 "https://odysee.com/$/playlist/"
                 "ffef782f27486f0ac138bde8777f72ebdd0548c2"),
             std::string(
                 "LBRYPlaylist:ffef782f27486f0ac138bde8777f72ebdd0548c2"));
    CHECK_EQ(b2c_t_dispatch("https://odysee.com/$/list/9c66"),
             std::string("LBRYPlaylist:9c66"));
    CHECK_EQ(b2c_t_dispatch("https://example.com/video/abc"),
             std::string("<none>"));

    // ---- Iwara video (anonymous) ----
    {
        auto ctx = b2c_t_ctx();
        Value r = b2c_t_extract("https://iwara.tv/video/vid123", ctx);
        CHECK_EQ(b2c_t_str(r, "id"), std::string("vid123"));
        CHECK_EQ(b2c_t_num(r, "age_limit"), 18.0);
        CHECK_EQ(b2c_t_str(r, "title"), std::string("Main Title"));
        CHECK_EQ(b2c_t_str(r, "description"),
                 std::string("A description"));
        CHECK_EQ(b2c_t_str(r, "uploader"), std::string("Uploader One"));
        CHECK_EQ(b2c_t_str(r, "uploader_id"), std::string("up1"));
        CHECK_EQ(b2c_t_arr(r, "tags"), size_t(2));
        CHECK_EQ(b2c_t_at(r, "tags", 0).as_string(),
                 std::string("tag1"));
        CHECK_EQ(b2c_t_num(r, "like_count"), 6133.0);
        CHECK_EQ(b2c_t_num(r, "view_count"), 1050343.0);
        CHECK_EQ(b2c_t_num(r, "comment_count"), 1.0);
        CHECK_EQ(b2c_t_num(r, "timestamp"), 1678732213.0);
        CHECK_EQ(b2c_t_num(r, "modified_timestamp"), 1686700800.0);
        CHECK_EQ(b2c_t_str(r, "thumbnail"),
                 std::string("https://files.iwara.tv/image/thumbnail/"
                             "file-uuid-1/thumbnail-00.jpg"));
        CHECK_EQ(b2c_t_arr(r, "formats"), size_t(5));
        const Value& f0 = b2c_t_at(r, "formats", 0);
        CHECK_EQ(b2c_t_str(f0, "format_id"), std::string("preview"));
        CHECK_EQ(b2c_t_str(f0, "url"),
                 std::string("https://cdn.example.com/preview.mp4"));
        CHECK_EQ(b2c_t_str(f0, "ext"), std::string("mp4"));
        CHECK_EQ(b2c_t_num(f0, "quality"), 0.0);
        CHECK(!b2c_t_has(f0, "height"));
        const Value& f1 = b2c_t_at(r, "formats", 1);
        CHECK_EQ(b2c_t_str(f1, "url"),
                 std::string("https://cdn.example.com/360.mp4"));
        CHECK_EQ(b2c_t_num(f1, "quality"), 1.0);
        CHECK_EQ(b2c_t_num(f1, "height"), 360.0);
        const Value& f2 = b2c_t_at(r, "formats", 2);
        // sanitize_url typo fix via proto_relative_url.
        CHECK_EQ(b2c_t_str(f2, "url"),
                 std::string("https://cdn.example.com/540.webm"));
        CHECK_EQ(b2c_t_str(f2, "ext"), std::string("webm"));
        CHECK_EQ(b2c_t_num(f2, "quality"), 2.0);
        const Value& f3 = b2c_t_at(r, "formats", 3);
        CHECK_EQ(b2c_t_str(f3, "format_id"), std::string("Source"));
        CHECK(!b2c_t_has(f3, "url"));
        CHECK_EQ(b2c_t_num(f3, "quality"), 3.0);
        CHECK(!b2c_t_has(f3, "height"));
        const Value& f4 = b2c_t_at(r, "formats", 4);
        CHECK(b2c_t_has(f4, "url"));  // '' url kept (traverse)
        CHECK_EQ(b2c_t_str(f4, "url"), std::string(""));
        CHECK_EQ(b2c_t_str(f4, "ext"), std::string("xyz"));
        CHECK_EQ(b2c_t_num(f4, "quality"), -1.0);
        CHECK_EQ(b2c_t_num(f4, "height"), 720.0);
        // Anonymous: no login, no Authorization header; X-Version
        // is sha1(last_path_expires_placeholder-salt).
        CHECK_EQ(b2c_login_calls, 0);
        CHECK(!b2c_seen_any("Authorization"));
        CHECK(b2c_seen_any(
            "X-Version:13ae195788d31ac683e45b528d7532cd4d9ca634"));
    }
    // ---- Iwara sparse / embed / errors ----
    {
        auto ctx = b2c_t_ctx();
        Value r = b2c_t_extract("https://iwara.tv/video/sparse1", ctx);
        CHECK_EQ(b2c_t_num(r, "age_limit"), 0.0);
        CHECK(!b2c_t_has(r, "title"));
        CHECK(!b2c_t_has(r, "tags"));
        // {str} transform on missing file.id -> 'None' thumbnail.
        CHECK_EQ(b2c_t_str(r, "thumbnail"),
                 std::string("https://files.iwara.tv/image/thumbnail/"
                             "None/thumbnail-00.jpg"));
        CHECK_EQ(b2c_t_arr(r, "formats"), size_t(1));
        const Value& f = b2c_t_at(r, "formats", 0);
        CHECK(!b2c_t_has(f, "format_id"));
        CHECK(!b2c_t_has(f, "url"));
        CHECK(!b2c_t_has(f, "ext"));
        CHECK_EQ(b2c_t_num(f, "quality"), -1.0);
        CHECK(!b2c_t_has(f, "height"));
    }
    {
        auto ctx = b2c_t_ctx();
        Value r = b2c_t_extract("https://iwara.tv/video/embed1", ctx);
        CHECK_EQ(b2c_t_str(r, "_type"), std::string("url"));
        CHECK_EQ(b2c_t_str(r, "url"),
                 std::string("https://embed.example.com/x"));
    }
    {
        auto ctx = b2c_t_ctx();
        bool expected = false;
        CHECK_EQ(b2c_t_throws(
                     [&] {
                         b2c_t_extract("https://iwara.tv/video/unplay1",
                                       ctx);
                     },
                     &expected),
                 std::string("This video is unplayable"));
        CHECK(expected);
        CHECK_EQ(b2c_t_throws([&] {
                     b2c_t_extract("https://iwara.tv/video/priv1", ctx);
                 }),
                 std::string("Private video. Login if you have "
                             "permissions to watch"));
        CHECK_EQ(b2c_t_throws([&] {
                     b2c_t_extract("https://iwara.tv/video/notfound1",
                                   ctx);
                 }),
                 std::string("Video may need login to view"));
        CHECK_EQ(b2c_t_throws([&] {
                     b2c_t_extract("https://iwara.tv/video/err1", ctx);
                 }),
                 std::string("Iwara says: errors.somethingElse"));
        CHECK_EQ(b2c_t_throws([&] {
                     b2c_t_extract("https://iwara.tv/video/noexp1", ctx);
                 }),
                 std::string("Unable to extract expires"));
    }
    // notFound with a username (no password): no login attempt,
    // falls through to the generic Iwara-says error upstream.
    {
        auto ctx = b2c_t_ctx(Value::object(
            {{"username", Value("someone@example.com")}}));
        CHECK_EQ(b2c_t_throws([&] {
                     b2c_t_extract("https://iwara.tv/video/notfound1",
                                   ctx);
                 }),
                 std::string("Iwara says: errors.notFound"));
        CHECK_EQ(b2c_login_calls, 0);
    }
    // ---- Iwara login flow ----
    {
        auto ctx = b2c_t_ctx(Value::object(
            {{"username", Value("user@example.com")},
             {"password", Value("hunter2")}}));
        Value r = b2c_t_extract("https://iwara.tv/video/vid123", ctx);
        CHECK_EQ(b2c_t_str(r, "id"), std::string("vid123"));
        CHECK_EQ(b2c_login_calls, 1);
        CHECK_EQ(b2c_media_calls, 1);
        CHECK(b2c_seen_any(
            "api.iwara.tv/user/login|"));
        CHECK(b2c_seen_any(
            R"J({"email":"user@example.com","password":"hunter2"})J"));
        CHECK(b2c_seen_any(std::string("Authorization:Bearer ") +
                           kB2cUserJwt));
        CHECK(b2c_seen_any(std::string("Authorization:Bearer ") +
                           kB2cMediaJwt));
    }
    {
        auto ctx = b2c_t_ctx(Value::object(
            {{"username", Value("bad@example.com")},
             {"password", Value("wrong")}}));
        bool expected = false;
        CHECK_EQ(b2c_t_throws(
                     [&] {
                         b2c_t_extract("https://iwara.tv/video/vid123",
                                       ctx);
                     },
                     &expected),
                 std::string("Invalid login credentials"));
        CHECK(expected);
    }
    {
        auto ctx = b2c_t_ctx(Value::object(
            {{"username", Value("empty@example.com")},
             {"password", Value("x")}}));
        CHECK_EQ(b2c_t_throws([&] {
                     b2c_t_extract("https://iwara.tv/video/vid123", ctx);
                 }),
                 std::string("Iwara API said: nothing"));
    }
    {
        auto ctx = b2c_t_ctx(Value::object(
            {{"username", Value("nomsg@example.com")},
             {"password", Value("x")}}));
        CHECK_EQ(b2c_t_throws([&] {
                     b2c_t_extract("https://iwara.tv/video/vid123", ctx);
                 }),
                 std::string("Iwara API said: nothing"));
    }
    // ---- Iwara user playlist (eager, 32/page) ----
    {
        auto ctx = b2c_t_ctx();
        Value r =
            b2c_t_extract("https://iwara.tv/profile/user1/videos", ctx);
        CHECK_EQ(b2c_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(b2c_t_str(r, "id"), std::string("user1"));
        CHECK_EQ(b2c_t_str(r, "title"), std::string("User One"));
        // 32 + 3 surviving ({} dropped, numeric id stringified).
        CHECK_EQ(b2c_t_arr(r, "entries"), size_t(35));
        CHECK_EQ(b2c_t_str(b2c_t_at(r, "entries", 0), "url"),
                 std::string("https://iwara.tv/video/v0"));
        CHECK_EQ(b2c_t_str(b2c_t_at(r, "entries", 34), "url"),
                 std::string("https://iwara.tv/video/123"));
        CHECK_EQ(b2c_seen_count("api.iwara.tv/videos"), 2);
        CHECK(b2c_seen_any("page=0;"));
        CHECK(b2c_seen_any("sort=date;"));
        CHECK(b2c_seen_any("user=u-123;"));
        CHECK(b2c_seen_any("limit=32;"));
        // Profile call carries no media-token header upstream.
        CHECK(!b2c_seen_any("Authorization"));
    }
    {
        // Exact multiple of the page size: one extra empty fetch.
        auto ctx = b2c_t_ctx();
        Value r = b2c_t_extract("https://iwara.tv/profile/user2", ctx);
        CHECK_EQ(b2c_t_arr(r, "entries"), size_t(32));
        CHECK_EQ(b2c_seen_count("api.iwara.tv/videos"), 2);
    }
    {
        // Missing user.id -> query user=None (urlencode upstream);
        // empty title omitted by playlist_result.
        auto ctx = b2c_t_ctx();
        Value r = b2c_t_extract("https://iwara.tv/profile/noid", ctx);
        CHECK(!b2c_t_has(r, "title"));
        CHECK_EQ(b2c_t_arr(r, "entries"), size_t(1));
        CHECK(b2c_seen_any("user=None;"));
    }
    {
        // Logged-in user playlist: login + media token once across
        // both pages (instance cache).
        auto ctx = b2c_t_ctx(Value::object(
            {{"username", Value("user@example.com")},
             {"password", Value("hunter2")}}));
        Value r = b2c_t_extract("https://iwara.tv/profile/user1", ctx);
        CHECK_EQ(b2c_t_arr(r, "entries"), size_t(35));
        CHECK_EQ(b2c_login_calls, 1);
        CHECK_EQ(b2c_media_calls, 1);
    }
    {
        // Expired media token is refreshed on the next page.
        b2c_media_expired_first = true;
        auto ctx = b2c_t_ctx(Value::object(
            {{"username", Value("user@example.com")},
             {"password", Value("hunter2")}}));
        Value r = b2c_t_extract("https://iwara.tv/profile/user1", ctx);
        b2c_media_expired_first = false;
        CHECK_EQ(b2c_t_arr(r, "entries"), size_t(35));
        CHECK_EQ(b2c_login_calls, 1);
        CHECK_EQ(b2c_media_calls, 2);
        CHECK_EQ(b2c_screen.size(), size_t(1));
        CHECK_EQ(b2c_screen[0], std::string("Media token has expired"));
    }
    {
        // Expired user token is refreshed (re-login) on next page.
        b2c_user_expired_first = true;
        auto ctx = b2c_t_ctx(Value::object(
            {{"username", Value("user@example.com")},
             {"password", Value("hunter2")}}));
        Value r = b2c_t_extract("https://iwara.tv/profile/user1", ctx);
        b2c_user_expired_first = false;
        CHECK_EQ(b2c_t_arr(r, "entries"), size_t(35));
        CHECK_EQ(b2c_login_calls, 2);
        CHECK_EQ(b2c_screen.size(), size_t(1));
        CHECK_EQ(b2c_screen[0], std::string("User token has expired"));
    }
    // ---- Iwara playlist ----
    {
        auto ctx = b2c_t_ctx();
        Value r =
            b2c_t_extract("https://iwara.tv/playlist/abc-123", ctx);
        CHECK_EQ(b2c_t_str(r, "id"), std::string("abc-123"));
        CHECK_EQ(b2c_t_str(r, "title"), std::string("PL Title"));
        CHECK_EQ(b2c_t_arr(r, "entries"), size_t(33));
        CHECK_EQ(b2c_t_str(b2c_t_at(r, "entries", 32), "url"),
                 std::string("https://iwara.tv/video/plast"));
        // Page 0 from playlist/, page 1 from videos with no
        // playlist filter (upstream, kept verbatim).
        CHECK_EQ(b2c_seen_count("api.iwara.tv/playlist/abc-123"), 1);
        CHECK_EQ(b2c_seen_count("api.iwara.tv/videos"), 1);
        CHECK(b2c_seen_any("limit=32;page=1;"));  // query map order
    }
    {
        // String title: traverse ('title','name') is a path, so
        // no playlist title upstream.
        auto ctx = b2c_t_ctx();
        Value r =
            b2c_t_extract("https://iwara.tv/playlist/def-456", ctx);
        CHECK(!b2c_t_has(r, "title"));
        CHECK_EQ(b2c_t_arr(r, "entries"), size_t(1));
    }

    // ---- LBRY video (original + HLS) ----
    {
        auto ctx = b2c_t_ctx();
        Value r = b2c_t_extract(
            "https://odysee.com/@Chan:1/Video:e?signature=abc&"
            "signature_ts=123",
            ctx);
        CHECK_EQ(b2c_t_str(r, "id"), std::string("claim123"));
        CHECK_EQ(b2c_t_str(r, "title"), std::string("Video Title"));
        CHECK_EQ(b2c_t_str(r, "thumbnail"),
                 std::string("https://thumb.example.com/t.png"));
        CHECK_EQ(b2c_t_str(r, "description"), std::string("Desc"));
        CHECK_EQ(b2c_t_str(r, "license"), std::string("None"));
        CHECK_EQ(b2c_t_num(r, "timestamp"), 1595694354.0);
        CHECK_EQ(b2c_t_num(r, "release_timestamp"), 1595340697.0);
        // tags ellipsis+filter: '' and 0 dropped.
        CHECK_EQ(b2c_t_arr(r, "tags"), size_t(2));
        CHECK_EQ(b2c_t_num(r, "duration"), 346.0);
        CHECK_EQ(b2c_t_str(r, "channel"), std::string("Chan Title"));
        CHECK_EQ(b2c_t_str(r, "channel_id"), std::string("chan123"));
        CHECK_EQ(b2c_t_str(r, "uploader_id"), std::string("@Chan"));
        CHECK_EQ(b2c_t_str(r, "channel_url"),
                 std::string("https://odysee.com/@Chan:chan123"));
        CHECK(b2c_t_has(r, "is_live"));
        CHECK(!r.find("is_live")->as_bool());
        CHECK_EQ(b2c_t_str(*r.find("http_headers"), "Referer"),
                 std::string("https://odysee.com/"));
        // original + 2 HLS variants.
        CHECK_EQ(b2c_t_arr(r, "formats"), size_t(3));
        const Value& f0 = b2c_t_at(r, "formats", 0);
        CHECK_EQ(b2c_t_str(f0, "format_id"), std::string("original"));
        CHECK_EQ(b2c_t_str(f0, "url"),
                 std::string("https://cdn.example.com/api/v3/stream/"
                             "claim123/file.mp4"));
        CHECK_EQ(b2c_t_num(f0, "quality"), 1.0);
        CHECK_EQ(b2c_t_str(f0, "ext"), std::string("mp4"));
        CHECK_EQ(b2c_t_num(f0, "filesize"), 12345.0);
        CHECK_EQ(b2c_t_num(f0, "width"), 1280.0);
        CHECK_EQ(b2c_t_num(f0, "height"), 720.0);
        CHECK(!b2c_t_has(f0, "vcodec"));
        CHECK(b2c_t_str(b2c_t_at(r, "formats", 1), "format_id")
                  .rfind("hls-", 0) == 0);
        // display_id @Chan:1/Video:e -> lbry://@Chan#1/Video#e;
        // signature params forwarded to the get call.
        CHECK(b2c_seen_any(R"J("urls":"lbry://@Chan#1/Video#e")J"));
        CHECK(b2c_seen_any(R"J("signature":"abc")J"));
        CHECK(b2c_seen_any(R"J("signature_ts":"123")J"));
        CHECK(b2c_seen_any("Content-Type:application/json-rpc;"));
        CHECK(!b2c_seen_any("x-lbry-auth-token"));
    }
    // ---- LBRY audio ----
    {
        auto ctx = b2c_t_ctx();
        Value r =
            b2c_t_extract("https://lbry.tv/@Chan:1/Song:a", ctx);
        CHECK_EQ(b2c_t_str(r, "id"), std::string("song123"));
        CHECK_EQ(b2c_t_num(r, "duration"), 2570.0);
        CHECK_EQ(b2c_t_arr(r, "formats"), size_t(1));
        const Value& f = b2c_t_at(r, "formats", 0);
        CHECK_EQ(b2c_t_str(f, "format_id"), std::string("original"));
        // source.name 'song' has no ext: determine_ext default
        // 'unknown_video' wins over media_type audio/mpeg.
        CHECK_EQ(b2c_t_str(f, "ext"), std::string("unknown_video"));
        CHECK_EQ(b2c_t_str(f, "vcodec"), std::string("none"));
        CHECK_EQ(b2c_t_num(f, "filesize"), 999.0);
    }
    // ---- LBRY non-string source name / failed probes ----
    {
        auto ctx = b2c_t_ctx();
        Value r = b2c_t_extract("https://lbry.tv/Plain:1", ctx);
        CHECK_EQ(b2c_t_str(r, "id"), std::string("plain123"));
        // HEAD probe fails (fatal=False): original format only,
        // no HLS. Non-string source.name falls through the ext
        // branch to media_type (video/webm -> webm).
        CHECK_EQ(b2c_t_arr(r, "formats"), size_t(1));
        CHECK_EQ(b2c_t_str(b2c_t_at(r, "formats", 0), "ext"),
                 std::string("webm"));
        CHECK(b2c_seen_any("api/v3/stream/plain.webm"));
    }
    // ---- LBRY live / not live / binary / API error ----
    {
        auto ctx = b2c_t_ctx();
        Value r =
            b2c_t_extract("https://odysee.com/@Live:1/stream:d", ctx);
        CHECK_EQ(b2c_t_str(r, "id"), std::string("livechan"));
        CHECK(r.find("is_live")->as_bool());
        CHECK_EQ(b2c_t_arr(r, "formats"), size_t(2));
        CHECK(b2c_seen_any("channel_claim_id=livechan;"));
    }
    {
        auto ctx = b2c_t_ctx();
        bool expected = false;
        CHECK_EQ(b2c_t_throws(
                     [&] {
                         b2c_t_extract(
                             "https://odysee.com/@Live:2/stream:e", ctx);
                     },
                     &expected),
                 std::string("This stream is not live"));
        CHECK(expected);
    }
    {
        auto ctx = b2c_t_ctx(Value::object(
            {{"ignore_no_formats_error", Value(true)}}));
        Value r =
            b2c_t_extract("https://odysee.com/@Live:2/stream:e", ctx);
        CHECK(r.find("is_live")->as_bool());
        CHECK_EQ(b2c_t_arr(r, "formats"), size_t(0));
        CHECK_EQ(b2c_warnings.size(), size_t(1));
        CHECK_EQ(b2c_warnings[0],
                 std::string("This stream is not live"));
    }
    {
        auto ctx = b2c_t_ctx();
        CHECK_EQ(b2c_t_throws([&] {
                     b2c_t_extract("https://lbry.tv/@Bin:1/file:b", ctx);
                 }),
                 std::string("Unsupported URL: "
                             "https://lbry.tv/@Bin:1/file:b"));
    }
    {
        auto ctx = b2c_t_ctx();
        bool expected = false;
        CHECK_EQ(b2c_t_throws(
                     [&] {
                         b2c_t_extract("https://lbry.tv/@Err:1/Video:e",
                                       ctx);
                     },
                     &expected),
                 std::string("lbry said: -32602 - bad claim"));
        CHECK(expected);
    }
    // ---- LBRY display-id transforms (resolve URI in log) ----
    {
        auto ctx = b2c_t_ctx();
        b2c_t_throws([&] {
            b2c_t_extract(
                "https://lbry.tv/$/embed/Episode-1/"
                "e7d93d772bd87e2b62d5ab993c1c3ced86ebb396",
                ctx);
        });
        CHECK(b2c_seen_any(
            R"J("urls":"lbry://Episode-1:e7d93d772bd87e2b62d5ab993c1c3ced86ebb396")J"));
    }
    {
        auto ctx = b2c_t_ctx();
        b2c_t_throws(
            [&] { b2c_t_extract("lbry://@lbry#3f/odysee#7", ctx); });
        CHECK(b2c_seen_any(R"J("urls":"lbry://@lbry#3f/odysee#7")J"));
    }
    {
        auto ctx = b2c_t_ctx();
        b2c_t_throws([&] {
            b2c_t_extract("https://lbry.tv/Hello%20World:1", ctx);
        });
        // No leading '@': '/'->':' only, ':' itself stays.
        CHECK(b2c_seen_any(R"J("urls":"lbry://Hello World:1")J"));
    }
    // ---- LBRY channel ----
    {
        auto ctx = b2c_t_ctx();
        Value r = b2c_t_extract("https://odysee.com/@Chan:1", ctx);
        CHECK_EQ(b2c_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(b2c_t_str(r, "id"), std::string("chan123"));
        CHECK_EQ(b2c_t_str(r, "title"), std::string("Chan Title"));
        CHECK_EQ(b2c_t_str(r, "description"),
                 std::string("Chan desc"));
        // 2 surviving of 4 items (name/claim_id filter).
        CHECK_EQ(b2c_t_arr(r, "entries"), size_t(2));
        const Value& e0 = b2c_t_at(r, "entries", 0);
        CHECK_EQ(b2c_t_str(e0, "_type"), std::string("url"));
        CHECK_EQ(b2c_t_str(e0, "id"), std::string("aaa111"));
        CHECK_EQ(b2c_t_str(e0, "url"),
                 std::string("https://odysee.com/Video-One:aaa111"));
        CHECK_EQ(b2c_t_str(e0, "ie_key"), std::string("LBRY"));
        CHECK_EQ(b2c_t_str(e0, "title"), std::string("Entry One"));
        CHECK_EQ(b2c_t_num(e0, "duration"), 10.0);
        CHECK_EQ(b2c_t_str(e0, "channel_url"),
                 std::string("https://odysee.com/@Chan:chan123"));
        const Value& e1 = b2c_t_at(r, "entries", 1);
        CHECK_EQ(b2c_t_num(e1, "duration"), 20.0);
        // Default claim_search params.
        CHECK(b2c_seen_any(R"J("fee_amount":">=0")J"));
        CHECK(b2c_seen_any(R"J("order_by":["release_time"])J"));
        CHECK(b2c_seen_any(R"J("claim_type":"stream")J"));
        CHECK(b2c_seen_any(R"J("stream_types":["video","audio"])J"));
        CHECK(b2c_seen_any(R"J("channel_ids":["chan123"])J"));
        CHECK(b2c_seen_any(R"J("no_totals":true)J"));
        CHECK(b2c_seen_any(R"J("page":1)J"));
        CHECK(b2c_seen_any(R"J("page_size":50)J"));
    }
    {
        // Query-string driven claim_search params.
        auto ctx = b2c_t_ctx();
        Value r = b2c_t_extract(
            "https://odysee.com/@Chan:1?order=top&content=audio&"
            "duration=short&language=en&fee_amount=%3E%3D5",
            ctx);
        CHECK_EQ(b2c_t_arr(r, "entries"), size_t(2));
        CHECK(b2c_seen_any(R"J("fee_amount":">=5")J"));
        CHECK(b2c_seen_any(R"J("order_by":["effective_amount"])J"));
        CHECK(b2c_seen_any(R"J("stream_types":["audio"])J"));
        CHECK(b2c_seen_any(R"J("duration":"<=240")J"));
        CHECK(b2c_seen_any(R"J("any_languages":["en","none"])J"));
    }
    {
        auto ctx = b2c_t_ctx();
        CHECK_EQ(b2c_t_throws([&] {
                     b2c_t_extract(
                         "https://odysee.com/@Chan:1?order=bogus", ctx);
                 }),
                 std::string("Unable to extract order"));
        CHECK_EQ(b2c_t_throws([&] {
                     b2c_t_extract(
                         "https://odysee.com/@Chan:1?duration=medium",
                         ctx);
                 }),
                 std::string("Unable to extract duration"));
    }
    // ---- LBRY playlist ----
    {
        auto ctx = b2c_t_ctx();
        Value r = b2c_t_extract(
            "https://odysee.com/$/playlist/"
            "ffef782f27486f0ac138bde8777f72ebdd0548c2",
            ctx);
        CHECK_EQ(b2c_t_str(r, "id"),
                 std::string("ffef782f27486f0ac138bde8777f72ebdd0548c2"));
        CHECK_EQ(b2c_t_str(r, "title"), std::string("PL Title"));
        // '' description kept (playlist_result: is not None).
        CHECK(b2c_t_has(r, "description"));
        CHECK_EQ(b2c_t_str(r, "description"), std::string(""));
        CHECK_EQ(b2c_t_arr(r, "entries"), size_t(1));
        CHECK_EQ(b2c_t_str(b2c_t_at(r, "entries", 0), "url"),
                 std::string("https://odysee.com/PL-Video:ccc333"));
        // claims {str} filter: 123 dropped from claim_ids.
        CHECK(b2c_seen_any(R"J("claim_ids":["c1","c2"])J"));
    }
    {
        // Empty items: metadata None, claim_ids null upstream.
        auto ctx = b2c_t_ctx();
        Value r =
            b2c_t_extract("https://odysee.com/$/list/9c66", ctx);
        CHECK_EQ(b2c_t_str(r, "id"), std::string("9c66"));
        CHECK(!b2c_t_has(r, "title"));
        CHECK_EQ(b2c_t_arr(r, "entries"), size_t(0));
        CHECK(b2c_seen_any(R"J("claim_ids":null)J"));
    }
}


int main() {
    run_a_tnaflix_amazonminitv_tests();
    run_batch2b_tests();
    run_batch2_c_tests();
    // Overall registration count/order sanity.
    std::vector<std::shared_ptr<InfoExtractor>> all;
    register_tnaflix_amazonminitv_hotstar_ign_iqiyi_iwara_lbry_extractors(all);
    CHECK_EQ(all.size(), size_t(22));
    return test_finish("extractors_tnaflix_amazonminitv_hotstar_ign_iqiyi_iwara_lbry");
}
