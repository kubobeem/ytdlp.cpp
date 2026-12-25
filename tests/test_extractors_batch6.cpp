// DRAFT tests for batch6 part A: roosterteeth.py +
// wrestleuniverse.py + spwn.py + teachable.py + teamcoco.py.
// Canned fixtures only; no real site is contacted.
// Fixtures/expected values mirror batch6_draft_a_oracle.py.
//
// Coordinator: paste into the batch6 test file as a
// self-contained section (all names a_-prefixed to avoid
// collisions with other parts) and call test_batch6_a() from
// main(). Registration order: Teachable before TeachableCourse
// is load-bearing (lecture URLs match both; see
// batch6_draft_a.cpp header); the dispatch checks pin the
// registration set/order, the overlap, and disjointness of the
// rest. Do not sort by ie_key.
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH6_A_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch6_draft_a.cpp batch6_draft_a_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch6_a
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch6_draft_a.cpp (coordinator: group header).
void register_batch6_a_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool a_t_contains(const std::string& s, const std::string& sub) {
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
static const Value& a_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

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

static const char* kAMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
    "https://cdn.example.com/hls/720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\n"
    "https://cdn.example.com/hls/360.m3u8\n";
// PPV master: variant basenames master_720 (preferred) and
// other_360 (preference -10), exaggerated bitrates.
static const char* kAPpvM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=5000000,RESOLUTION=1280x720\n"
    "https://cdn.example.com/live/master_720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=640x360\n"
    "https://cdn.example.com/live/other_360.m3u8\n";

static std::string a_t_nextjs(const std::string& json) {
    return "<html><body><script id=\"__NEXT_DATA__\" "
           "type=\"application/json\">" +
           json + "</script></body></html>";
}

static ExtractContext a_t_ctx(
    const Value& params = Value::object({})) {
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

        // --- shared manifests ---
        if (has("cdn.example.com/live/master.m3u8"))
            return mk(kAPpvM3u8);
        if (has("cdn.example.com/") && has(".m3u8")) {
            if (has("rt/broken.m3u8")) return std::nullopt;
            return mk(kAMasterM3u8);
        }

        // --- roosterteeth ---
        if (has("svod-be.roosterteeth.com/api/v1/watch/"
                "million-dollars-but-game/videos"))
            return mk(
                R"J({"data":[{"attributes":{"url":"https://cdn.example.com/rt/master.m3u8","encoding_pipeline":"other"}}]})J");
        if (has("svod-be.roosterteeth.com/api/v1/watch/"
                "million-dollars-but-game"))
            return mk(
                R"J({"data":[{"id":9156,"uuid":"00374575-464e-11e7-a302-065410f210c4","attributes":{"slug":"million-dollars-but-game","title":"Game Announcement","description":"Desc","show_title":"Million Dollars, But...","season_number":2,"season_id":"ffa27d48-464d-11e7","number":10,"channel_id":"92b6bb21-91d2-4b1b","length":145,"original_air_date":"2016-05-11T00:00:00Z","is_sponsors_only":false,"genres":["Game Show","Sketch"]},"included":{"images":[{"type":"episode_image","attributes":{"thumb":"https://img.example.com/t.png","bad":"not a url"}},{"type":"other_image","attributes":{"x":"https://img.example.com/x.png"}}]}}]})J");
        if (has("svod-be.roosterteeth.com/api/v1/watch/bc-ep/videos"))
            return mk(
                R"J({"data":[{"attributes":{"url":"https://cdn.example.com/rt/broken.m3u8","encoding_pipeline":"brightcove","uid":"12345"}}]})J");
        if (has("svod-be.roosterteeth.com/api/v1/watch/bc-ep"))
            return mk(
                R"J({"data":[{"id":33,"uuid":"f2a9f132-1fe2","attributes":{"slug":"bc-ep","title":"BC Ep","parent_content_id":"p1","is_sponsors_only":true}}]})J");
        if (has("svod-be.roosterteeth.com/api/v1/shows/rwby/seasons"))
            return mk(
                R"J({"data":[{"attributes":{"number":1},"links":{"episodes":"/api/v1/seasons/s1/episodes"}},{"attributes":{"number":7},"links":{"episodes":"/api/v1/seasons/s7/episodes"}}]})J");
        if (has("svod-be.roosterteeth.com/api/v1/seasons/s7/episodes"))
            return mk(
                R"J({"data":[{"id":1,"attributes":{"slug":"rwby-s7e1","title":"Ep1","show_title":"RWBY"},"canonical_links":{"self":"/watch/rwby-s7e1"}},{"id":2,"attributes":{"slug":"rwby-s7e2","title":"Ep2","show_title":"RWBY"},"canonical_links":{"self":"/watch/rwby-s7e2"}}]})J");
        if (has("svod-be.roosterteeth.com/api/v1/seasons/s1/episodes"))
            return mk(
                R"J({"data":[{"id":3,"attributes":{"slug":"rwby-s1e1","title":"Old","show_title":"RWBY"},"canonical_links":{"self":"/watch/rwby-s1e1"}}]})J");
        if (has("svod-be.roosterteeth.com/api/v1/shows/rwby/"
                "bonus_features"))
            return mk(
                R"J({"data":[{"id":4,"attributes":{"slug":"rwby-bonus","title":"Bonus","show_title":"RWBY","parent_content_id":"p"},"canonical_links":{"self":"/bonus-feature/rwby-bonus"}}]})J");

        // --- wrestleuniverse ---
        if (has("api.wrestle-universe.com/v1/videoEpisodes/vod1") &&
            !has(":watch"))
            return mk(
                R"J({"displayName":"Tournament","description":"VOD desc","labels":{"group":"tjpw","venue":"Kasukabe"},"watchStartTime":1674979200,"keyVisualUrl":"https://image.example.com/kv","casts":[{"displayName":"A"},{"displayName":"B"},{}],"duration":7119,"videoChapters":[{"displayName":"Opening","start":0,"end":60},{"displayName":"Match","start":60,"end":3600},{"displayName":"Broken"}]})J");
        if (has("api.wrestle-universe.com/v1/videoEpisodes/vod1:watch"))
            return mk(
                R"J({"canWatch":true,"protocolHls":{"url":"https://cdn.example.com/wu/master.m3u8"}})J");
        if (has("api.wrestle-universe.com/v1/videoEpisodes/vod2") &&
            !has(":watch"))
            return std::nullopt;  // metadata fallback to webpage
        if (u == "https://www.wrestle-universe.com/en/videos/vod2")
            return mk(a_t_nextjs(
                R"J({"props":{"pageProps":{"videoEpisodeFallbackData":{"displayName":"Fallback Title","duration":60}}}})J"));
        if (has("api.wrestle-universe.com/v1/videoEpisodes/vod2:watch")) {
            // Plain :watch fails, encrypted retry succeeds.
            if (!a_t_contains(data, "PLACEHOLDER_RSA_ENCRYPTED_TOKEN"))
                return std::nullopt;
            return mk(
                R"J({"canWatch":true,"protocolHls":{"url":"https://cdn.example.com/wu/master.m3u8"},"hls":{"key":"plainkey","iv":"plainiv","encryptType":1}})J");
        }
        if (has("api.wrestle-universe.com/v1/events/ppv1") &&
            !has(":watchArchive"))
            return mk(
                R"J({"displayName":"PPV Show","description":"PPV desc","labels":{"group":"tjpw","venue":"Tokyo"},"startTime":1675076400,"endedTime":1675086498,"keyVisualUrl":"https://image.example.com/kv1","alterKeyVisualUrl":"https://image.example.com/kv2"})J");
        if (has("api.wrestle-universe.com/v1/events/ppv1:watchArchive"))
            return mk(
                R"J({"canWatch":true,"hls":{"urls":[{"url":"https://cdn.example.com/live/master.m3u8"}],"key":"ppvkey","iv":"ppviv"}})J");
        if (has("api.wrestle-universe.com/v1/events/ppv2") &&
            !has(":watchArchive"))
            return mk(R"J({"displayName":"Locked"})J");
        if (has("api.wrestle-universe.com/v1/events/ppv2:watchArchive"))
            return mk(R"J({"canWatch":false})J");

        // --- spwn ---
        if (has("getStreamingKeyV2")) {
            if (a_t_contains(data, "evt_err"))
                return mk(
                    R"J({"isError":true,"msg":"<b>No</b> ticket"})J");
            if (a_t_contains(data, "evt_playlist"))
                return mk(
                    R"J({"videoIds":["vidA","vidB",null]})J");
            return mk(
                R"J({"cookies":{"Vi1":{"default":{"url":"https://cdn.example.com/spwn/master.m3u8","cookie":{"CloudFront-Key-Pair-Id":{"value":"K1"},"CloudFront-Policy":"P1","CloudFront-Signature":{"value":"S1"}}}}}})J");
        }
        if (has("firestore.googleapis.com") &&
            has("/documents/events/evt1"))
            return mk(
                R"J({"fields":{"title":{"stringValue":"TUBEOUT! <b>Vol.1</b>"},"categories":{"arrayValue":{"values":[{"stringValue":"Music"},{"stringValue":""}]}},"description":{"stringValue":"Event <i>desc</i>"},"twitterHashTag":{"arrayValue":{"values":[{"stringValue":"#tubeout"}]}},"defaultImg":{"stringValue":"https://img.example.com/e.png"},"parts":{"arrayValue":{"values":[{"mapValue":{"fields":{"openTime":{"timestampValue":"2018-12-17T10:30:00Z"},"startTime":{"timestampValue":"2018-12-17T11:30:00Z"}}}}]}}}})J");
        if (has("firestore.googleapis.com") &&
            has("/documents/events/evt_playlist"))
            return mk(
                R"J({"fields":{"title":{"stringValue":"Playlist Event"}}})J");
        if (has("firestore.googleapis.com") &&
            has("/documents/streaming/evt1/videos/Vi1"))
            return mk(
                R"J({"fields":{"name":{"stringValue":"Archive Ticket"}}})J");
        if (has("firestore.googleapis.com") &&
            has("/documents/events/evt_crew"))
            return mk(
                R"J({"fields":{"title":{"stringValue":"Crew Event"},"description":{"stringValue":"Crew desc"},"defaultImg":{"stringValue":"https://img.example.com/crew.png"},"parts":{"arrayValue":{"values":[{"mapValue":{"fields":{"openTime":{"timestampValue":"2025-12-17T10:30:00Z"},"startTime":{"timestampValue":"2025-12-17T11:00:00Z"}}}}]}}}})J");
        if (u == "https://crew.spwn.jp/azupri")
            return mk(a_t_nextjs(
                R"J({"props":{"pageProps":{"brandMetadata":{"tenantId":"tenant1"}}}})J"));
        if (has("getPublicPlanContent")) {
            if (a_t_contains(data, "pcon_err"))
                return mk(R"J({"ok":false,"status":"denied"})J");
            if (a_t_contains(data, "pcon_video"))
                return mk(
                    R"J({"ok":true,"planContent":{"type":"video","planContentName":"Video Content","brand":{"name":"Brand"},"countOfComments":3,"countOfLoves":5,"publishedAt":1765970400000,"details":{"signedCookies":["CloudFront-Key-Pair-Id=K2; Path=/","CloudFront-Policy=P2; Path=/","CloudFront-Signature=S2; Path=/"],"videoURL":"https://cdn.example.com/crew/video.m3u8","text":{"content":[{"content":[{"text":"Hello "},{"text":"world"}]}]},"videoThumbnail":"https://img.example.com/v.png"}}})J");
            return mk(
                R"J({"ok":true,"planContent":{"type":"streaming","planContentName":"Stream Content","brand":{"name":"Brand"},"publishedAt":1765970400000,"details":{"eventId":"evt_crew","streamingStatus":"ended","streamingSource":{"default":{"url":"https://cdn.example.com/crew/master.m3u8","cookie":{"CloudFront-Key-Pair-Id":"K3","CloudFront-Policy":"P3","CloudFront-Signature":"S3"}}}}}})J");
        }

        // --- teachable ---
        if (u == "https://gns3.teachable.com/courses/"
                 "gns3-certified-associate/lectures/6842364")
            return mk(
                "<meta property=\"og:title\" content=\"Overview\">"
                "<div class=\"section-title\">Welcome</div>"
                "<div class=\"section-title\">Deep Dive</div>"
                "<li data-lecture-id=\"6842364\" "
                "data-ss-position=\"2\">x</li>"
                "<div class=\"wistia_embed "
                "wistia_async_untlgzk1v7\"></div>");
        if (u == "https://gns3.teachable.com/courses/x/lectures/999")
            return mk(
                "<div class=\"lecture-contents-locked\">locked</div>");
        if (u == "https://gns3.teachable.com/courses/x/lectures/998")
            return mk("<p>nothing here</p>");
        if (u == "https://gns3.teachable.com/courses/x" ||
            u == "https://gns3.teachable.com/courses/x/")
            return mk(
                "<h1 class=\"course-title\">The Course</h1>"
                "<li class=\"section-item\">"
                "<a href=\"/courses/x/lectures/111\">"
                "<span class=\"lecture-name\">Intro</span></a> "
                "12:34</li>"
                "<li class=\"section-item\">"
                "<a href=\"/courses/x/lectures/222\">"
                "<span class=\"lecture-name\">Reading</span></a></li>"
                "<li class=\"other\">"
                "<a href=\"/courses/x/lectures/333\">"
                "<span class=\"lecture-name\">Skip</span></a> "
                "1:00</li>");

        // --- teamcoco / conanclassic ---
        if (u == "http://teamcoco.com/video/mary-kay-remote")
            return mk(a_t_nextjs(
                R"J({"props":{"pageProps":{"pageData":{"blocks":[{"name":"meta-tags","props":{"title":"Mary Kay","descriptionHtml":"<p>Desc</p>","publishedOn":"2014-04-02","image":"/image/thumb?id=80187"}},{"name":"video-player","props":{"src":[{"label":"hls","src":"https://cdn.example.com/tc/master.m3u8","type":"application/x-mpegURL"},{"label":"hd","src":"https:/cdn.example.com/tc/hd.mp4","type":"video/mp4"},{"label":"sd","src":"/mp4:protected/sd.mp4"}]}},{"name":"other","props":{"title":"Wrong"}}]}}}})J"));
        if (u == "https://conanclassic.com/video/lyft")
            return mk(a_t_nextjs(
                R"J({"props":{"pageProps":{"pageData":{"blocks":[{"props":{"fieldDefs":[{"name":"incomingVideoId","value":"74709"}]}}]}}}})J"));
        if (u == "https://conanclassic.com/video/fallback")
            return mk(a_t_nextjs(
                R"J({"props":{"pageProps":{"pageData":{"blocks":[{"props":{"fields":{"incomingVideoRecord":{"id":"74710"}}}}]}}}})J"));
        if (has("conanclassic.com/api/legacy/graphql")) {
            if (a_t_contains(data, "74710"))
                return mk(
                    R"J({"data":{"findRecord":{"title":"Fallback","teaser":"Teaser","duration":"9:30","publishOn":"2013-12-11"},"findRecordVideoMetadata":{"src":[{"label":"hd","src":"https://cdn.example.com/tc/hd2.mp4","type":"video/mp4"}]}}})J");
            return mk(
                R"J({"data":{"findRecord":{"title":"Lyft","teaser":"Ride","thumb":{"preview":"https://img.example.com/lyft.png"},"duration":570,"publishOn":"2013-12-11","turnerMediaId":"media1","turnerMediaAuthToken":"tok1"},"findRecordVideoMetadata":{}}})J");
        }
        if (has("medium.ngtv.io/media/media1/tv"))
            return mk(
                R"J({"media":{"tv":{"unprotected":{"secureUrl":"https://cdn.example.com/ngtv/secure/master.m3u8","playlistProtection":"spe","totalRuntime":570.5,"contentSegments":[{"start":0,"duration":60},{"start":60,"duration":510}]}}}})J");
        if (has("token.ngtv.io/token/token_spe"))
            return mk("<auth><token>TOK</token></auth>");

        if (has("cdn.example.com")) return mk("");
        return std::nullopt;
    };
    ExtractContext ctx = make_context(fetch, params);
    ctx.warn = [](const std::string& msg) {
        a_warnings.push_back(msg);
    };
    return ctx;
}

static InfoExtractor* a_t_find(
    std::vector<std::shared_ptr<InfoExtractor>>& extractors,
    const std::string& key) {
    for (auto& e : extractors)
        if (e->ie_key() == key) return e.get();
    return nullptr;
}

void test_batch6_a() {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_batch6_a_extractors(extractors);

    // ---- registration set/order + working() ----
    const std::vector<std::string> expected_order = {
        "RoosterTeeth", "RoosterTeethSeries", "WrestleUniverseVOD",
        "WrestleUniversePPV", "SPWN", "SPWNCrew", "Teachable",
        "TeachableCourse", "Teamcoco", "ConanClassic"};
    CHECK_EQ(extractors.size(), expected_order.size());
    for (size_t i = 0; i < expected_order.size() &&
                        i < extractors.size();
         ++i) {
        CHECK_EQ(extractors[i]->ie_key(), expected_order[i]);
        CHECK(!extractors[i]->valid_url().empty());
    }
    // _WORKING=False upstream: Teachable, ConanClassic only.
    for (const auto& e : extractors) {
        bool expect_working = e->ie_key() != "Teachable" &&
                              e->ie_key() != "ConanClassic";
        CHECK_EQ(e->working(), expect_working);
    }
    CHECK(a_t_find(extractors, "WrestleUniverseVOD") != nullptr);
    CHECK(a_t_find(extractors, "wrestleuniverse:vod") == nullptr);

    auto dispatch = [&](const std::string& url) -> InfoExtractor* {
        for (auto& e : extractors)
            if (e->suitable(url)) return e.get();
        return nullptr;
    };

    // ---- suitable/dispatch (oracle's 24 cases) ----
    struct Case {
        const char* url;
        const char* key;
        const char* id;
    };
    const Case cases[] = {
        {"http://roosterteeth.com/episode/"
         "million-dollars-but-season-2",
         "RoosterTeeth", "million-dollars-but-season-2"},
        {"https://roosterteeth.com/watch/rwby-bonus-25",
         "RoosterTeeth", "rwby-bonus-25"},
        {"https://roosterteeth.com/bonus-feature/camp-camp-song",
         "RoosterTeeth", "camp-camp-song"},
        {"http://achievementhunter.roosterteeth.com/episode/"
         "off-topic-31",
         "RoosterTeeth", "off-topic-31"},
        {"https://roosterteeth.com/series/rwby?season=7",
         "RoosterTeethSeries", "rwby"},
        {"https://roosterteeth.com/series/the-weird-place",
         "RoosterTeethSeries", "the-weird-place"},
        {"https://www.wrestle-universe.com/en/videos/"
         "dp8mpjmcKfxzUhEHM2uFws",
         "WrestleUniverseVOD", "dp8mpjmcKfxzUhEHM2uFws"},
        {"https://wrestle-universe.com/videos/abc123",
         "WrestleUniverseVOD", "abc123"},
        {"https://www.wrestle-universe.com/en/lives/"
         "buH9ibbfhdJAY4GKZcEuJX",
         "WrestleUniversePPV", "buH9ibbfhdJAY4GKZcEuJX"},
        {"https://www.wrestle-universe.com/ja/lives/xyz789",
         "WrestleUniversePPV", "xyz789"},
        {"https://spwn.jp/events/181217-tubeout-vol1/streaming"
         "?vid=Vi181217-tubeout-vol1C1v1",
         "SPWN", "181217-tubeout-vol1"},
        {"https://spwn.jp/events/evt_wG62Svb4HkCQkK3QwDqI", "SPWN",
         "evt_wG62Svb4HkCQkK3QwDqI"},
        {"https://spwn.jp/streams/4is8dCxPgTAdsoZkeHnd"
         "?planContentId=pcon_5WCeTfNqMcSyGOQsRSAc"
         "&crewBrandSlug=azupri",
         "SPWNCrew", "4is8dCxPgTAdsoZkeHnd"},
        {"https://crew.spwn.jp/azupri/contents/"
         "pcon_Nk7dGd7Vf3yMH5Pja6pY",
         "SPWNCrew", "pcon_Nk7dGd7Vf3yMH5Pja6pY"},
        {"https://gns3.teachable.com/courses/"
         "gns3-certified-associate/lectures/6842364",
         "Teachable", "6842364"},
        {"teachable:https://v1.upskillcourses.com/courses/"
         "essential-web-developer-course/lectures/1747100",
         "Teachable", "1747100"},
        {"http://v1.upskillcourses.com/courses/"
         "essential-web-developer-course/",
         "TeachableCourse", "essential-web-developer-course"},
        {"https://gns3.teachable.com/courses/enrolled/423415",
         "TeachableCourse", "423415"},
        {"teachable:https://learn.vrdev.school/p/"
         "gear-vr-developer-mini",
         "TeachableCourse", "gear-vr-developer-mini"},
        {"http://teamcoco.com/video/mary-kay-remote", "Teamcoco",
         "video/mary-kay-remote"},
        {"http://teamcoco.com/video/"
         "the-conan-audiencey-awards-for-04/25/18",
         "Teamcoco", "video/the-conan-audiencey-awards-for-04/25/18"},
        {"http://www.teamcoco.com/italy/conan-jordan-schlansky",
         "Teamcoco", "italy/conan-jordan-schlansky"},
        {"https://conanclassic.com/video/"
         "ice-cube-kevin-hart-conan-share-lyft",
         "ConanClassic", "video/ice-cube-kevin-hart-conan-share-lyft"},
        {"https://conan25.teamcoco.com/video/ice-cube-kevin-hart",
         "ConanClassic", "video/ice-cube-kevin-hart"},
    };
    for (const auto& c : cases) {
        InfoExtractor* hit = dispatch(c.url);
        CHECK(hit != nullptr);
        if (!hit) continue;
        CHECK_EQ(hit->ie_key(), std::string(c.key));
        // SPWNCrew's crew.spwn.jp branch names its group id2
        // (alternation rename), so match_id() is empty there;
        // real_extract reads id2. Accept either group.
        std::string got_id = hit->match_id(c.url).value_or("");
        if (got_id.empty()) {
            auto groups = hit->match_valid_url(c.url).first;
            auto it = groups.find("id2");
            if (it != groups.end()) got_id = it->second;
        }
        CHECK_EQ(got_id, std::string(c.id));
    }
    // Load-bearing overlap: a lecture URL matches BOTH Teachable
    // and TeachableCourse (course id = slug); registration order
    // must dispatch it to Teachable.
    {
        const std::string lecture =
            "https://gns3.teachable.com/courses/"
            "gns3-certified-associate/lectures/6842364";
        CHECK(a_t_find(extractors, "Teachable")->suitable(lecture));
        CHECK(a_t_find(extractors, "TeachableCourse")
                  ->suitable(lecture));
        CHECK_EQ(a_t_find(extractors, "TeachableCourse")
                     ->match_id(lecture)
                     .value_or(""),
                 std::string("gns3-certified-associate"));
        InfoExtractor* hit = dispatch(lecture);
        CHECK(hit != nullptr && hit->ie_key() == "Teachable");
        // Course URL does not match Teachable (disjoint there).
        CHECK(!a_t_find(extractors, "Teachable")
                   ->suitable("https://gns3.teachable.com/courses/x"));
    }
    // Negatives / disjointness spot checks.
    CHECK(dispatch("https://example.com/video/x") == nullptr);
    CHECK(!a_t_find(extractors, "RoosterTeeth")
               ->suitable("https://roosterteeth.com/series/rwby"));
    CHECK(!a_t_find(extractors, "RoosterTeethSeries")
               ->suitable("https://roosterteeth.com/watch/rwby-1"));
    CHECK(!a_t_find(extractors, "WrestleUniverseVOD")
               ->suitable("https://www.wrestle-universe.com/en/"
                          "lives/abc123"));
    CHECK(!a_t_find(extractors, "SPWN")
               ->suitable("https://crew.spwn.jp/azupri/contents/"
                          "pcon_x"));
    CHECK(!a_t_find(extractors, "Teamcoco")
               ->suitable("https://conanclassic.com/video/lyft"));
    CHECK(!a_t_find(extractors, "ConanClassic")
               ->suitable("http://teamcoco.com/video/mary-kay-remote"));

    auto extract = [&](const char* key, const std::string& url,
                       const Value& params = Value::object({})) {
        ExtractContext ctx = a_t_ctx(params);
        return a_t_find(extractors, key)->real_extract(url, ctx);
    };

    // ---- RoosterTeeth (direct m3u8) ----
    {
        Value r = extract(
            "RoosterTeeth",
            "https://roosterteeth.com/watch/million-dollars-but-game");
        CHECK_EQ(a_t_str(r, "id"), std::string("9156"));
        CHECK_EQ(a_t_str(r, "display_id"),
                 std::string("million-dollars-but-game"));
        CHECK_EQ(a_t_str(r, "title"),
                 std::string("Game Announcement"));
        CHECK_EQ(a_t_str(r, "description"), std::string("Desc"));
        CHECK_EQ(a_t_str(r, "series"),
                 std::string("Million Dollars, But..."));
        CHECK_EQ(a_t_num(r, "season_number"), 2.0);
        CHECK_EQ(a_t_str(r, "season_id"),
                 std::string("ffa27d48-464d-11e7"));
        CHECK_EQ(a_t_str(r, "episode"),
                 std::string("Game Announcement"));
        CHECK_EQ(a_t_num(r, "episode_number"), 10.0);
        CHECK_EQ(a_t_str(r, "episode_id"),
                 std::string("00374575-464e-11e7-a302-065410f210c4"));
        CHECK_EQ(a_t_str(r, "channel_id"),
                 std::string("92b6bb21-91d2-4b1b"));
        CHECK_EQ(a_t_num(r, "duration"), 145.0);
        CHECK_EQ(a_t_num(r, "release_timestamp"), 1462924800.0);
        CHECK_EQ(a_t_str(r, "availability"), std::string("public"));
        CHECK_EQ(a_t_arr(r, "tags"), size_t(2));
        CHECK_EQ(a_t_at(r, "tags", 0).as_string(),
                 std::string("Game Show"));
        CHECK_EQ(a_t_at(r, "tags", 1).as_string(),
                 std::string("Sketch"));
        // Only episode_image http attributes become thumbnails.
        CHECK_EQ(a_t_arr(r, "thumbnails"), size_t(1));
        CHECK_EQ(a_t_str(a_t_at(r, "thumbnails", 0), "id"),
                 std::string("thumb"));
        CHECK_EQ(a_t_str(a_t_at(r, "thumbnails", 0), "url"),
                 std::string("https://img.example.com/t.png"));
        CHECK_EQ(a_t_arr(r, "formats"), size_t(2));
        CHECK(a_t_contains(a_t_str(a_t_at(r, "formats", 0), "url"),
                           "720.m3u8"));
        CHECK(a_t_contains(a_t_str(a_t_at(r, "formats", 1), "url"),
                           "360.m3u8"));
        CHECK_EQ(a_t_str(a_t_at(r, "formats", 0), "ext"),
                 std::string("mp4"));
        CHECK(a_t_has(r, "subtitles"));
        CHECK(a_t_seen_any("/watch/million-dollars-but-game/videos"));
        CHECK(a_t_seen_any("h:Client-Type=web"));
        CHECK(a_t_seen_any("cdn.example.com/rt/master.m3u8"));
        CHECK_EQ(a_t_seen_count("svod-be.roosterteeth.com"), 2);
    }
    // ---- RoosterTeeth (Brightcove fallback url_result) ----
    {
        Value r = extract("RoosterTeeth",
                          "https://roosterteeth.com/watch/bc-ep");
        CHECK_EQ(a_t_str(r, "_type"), std::string("url_transparent"));
        CHECK_EQ(a_t_str(r, "ie_key"), std::string("BrightcoveNew"));
        CHECK(a_t_contains(a_t_str(r, "url"),
                           "players.brightcove.net/6203312018001/"));
        CHECK(a_t_contains(a_t_str(r, "url"), "videoId=12345"));
        CHECK_EQ(a_t_str(r, "id"), std::string("33-bonus"));
        CHECK_EQ(a_t_str(r, "display_id"), std::string("bc-ep"));
        CHECK_EQ(a_t_str(r, "title"), std::string("BC Ep"));
        CHECK_EQ(a_t_str(r, "availability"),
                 std::string("premium_only"));
        CHECK_EQ(a_warnings.size(), size_t(1));
        CHECK(a_t_contains(a_warnings[0], "Brightcove"));
    }
    // ---- RoosterTeethSeries (season filter) ----
    {
        Value r = extract("RoosterTeethSeries",
                          "https://roosterteeth.com/series/rwby"
                          "?season=7");
        CHECK_EQ(a_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(a_t_str(r, "id"), std::string("rwby-7"));
        CHECK_EQ(a_t_str(r, "title"), std::string("RWBY - Season 7"));
        CHECK_EQ(a_t_arr(r, "entries"), size_t(2));
        const Value& e0 = a_t_at(r, "entries", 0);
        CHECK_EQ(a_t_str(e0, "_type"), std::string("url"));
        CHECK_EQ(a_t_str(e0, "ie_key"), std::string("RoosterTeeth"));
        CHECK_EQ(a_t_str(e0, "url"),
                 std::string("https://www.roosterteeth.com/watch/"
                             "rwby-s7e1"));
        CHECK_EQ(a_t_str(e0, "id"), std::string("1"));
        CHECK_EQ(a_t_str(e0, "title"), std::string("Ep1"));
        CHECK_EQ(a_t_str(e0, "series"), std::string("RWBY"));
        CHECK_EQ(a_t_str(a_t_at(r, "entries", 1), "title"),
                 std::string("Ep2"));
        CHECK(a_t_seen_any("/seasons/s7/episodes"));
        CHECK(!a_t_seen_any("/seasons/s1/episodes"));
        CHECK(!a_t_seen_any("bonus_features"));
        CHECK(a_t_seen_any("q:per_page=1000"));
    }
    // ---- RoosterTeethSeries (all seasons + bonus) ----
    {
        Value r = extract("RoosterTeethSeries",
                          "https://roosterteeth.com/series/rwby");
        CHECK_EQ(a_t_str(r, "id"), std::string("rwby"));
        CHECK_EQ(a_t_str(r, "title"), std::string("RWBY"));
        CHECK_EQ(a_t_arr(r, "entries"), size_t(4));
        CHECK_EQ(a_t_str(a_t_at(r, "entries", 0), "title"),
                 std::string("Old"));
        const Value& bonus = a_t_at(r, "entries", 3);
        CHECK_EQ(a_t_str(bonus, "url"),
                 std::string("https://www.roosterteeth.com/"
                             "bonus-feature/rwby-bonus"));
        CHECK_EQ(a_t_str(bonus, "id"), std::string("4-bonus"));
        CHECK_EQ(a_t_str(bonus, "title"), std::string("Bonus"));
        CHECK(a_t_seen_any("bonus_features"));
    }

    // ---- WrestleUniverseVOD (API metadata) ----
    {
        Value r = extract("WrestleUniverseVOD",
                          "https://www.wrestle-universe.com/en/"
                          "videos/vod1");
        CHECK_EQ(a_t_str(r, "id"), std::string("vod1"));
        CHECK_EQ(a_t_str(r, "title"), std::string("Tournament"));
        CHECK_EQ(a_t_str(r, "description"), std::string("VOD desc"));
        CHECK_EQ(a_t_str(r, "channel"), std::string("tjpw"));
        CHECK_EQ(a_t_str(r, "location"), std::string("Kasukabe"));
        CHECK_EQ(a_t_num(r, "timestamp"), 1674979200.0);
        CHECK_EQ(a_t_str(r, "thumbnail"),
                 std::string("https://image.example.com/kv"));
        CHECK_EQ(a_t_arr(r, "cast"), size_t(2));
        CHECK_EQ(a_t_at(r, "cast", 0).as_string(), std::string("A"));
        CHECK_EQ(a_t_at(r, "cast", 1).as_string(), std::string("B"));
        CHECK_EQ(a_t_num(r, "duration"), 7119.0);
        // Chapter without start is dropped.
        CHECK_EQ(a_t_arr(r, "chapters"), size_t(2));
        CHECK_EQ(a_t_str(a_t_at(r, "chapters", 0), "title"),
                 std::string("Opening"));
        CHECK_EQ(a_t_num(a_t_at(r, "chapters", 0), "start_time"),
                 0.0);
        CHECK_EQ(a_t_num(a_t_at(r, "chapters", 0), "end_time"),
                 60.0);
        CHECK_EQ(a_t_str(a_t_at(r, "chapters", 1), "title"),
                 std::string("Match"));
        CHECK_EQ(a_t_num(a_t_at(r, "chapters", 1), "end_time"),
                 3600.0);
        CHECK_EQ(a_t_arr(r, "formats"), size_t(2));
        CHECK(!a_t_has(r, "hls_aes"));
        CHECK(a_t_seen_any("videoEpisodes/vod1|"));
        CHECK(a_t_seen_any("q:al=en"));
        CHECK(a_t_seen_any("videoEpisodes/vod1:watch"));
        CHECK(a_t_seen_any("deviceId"));
        CHECK(a_t_seen_any("cdn.example.com/wu/master.m3u8"));
    }
    // ---- WrestleUniverseVOD (webpage fallback + encrypted) ----
    {
        Value r = extract("WrestleUniverseVOD",
                          "https://www.wrestle-universe.com/en/"
                          "videos/vod2");
        CHECK_EQ(a_t_str(r, "id"), std::string("vod2"));
        CHECK_EQ(a_t_str(r, "title"), std::string("Fallback Title"));
        CHECK_EQ(a_t_num(r, "duration"), 60.0);
        CHECK_EQ(a_t_arr(r, "formats"), size_t(2));
        const Value* aes = r.find("hls_aes");
        CHECK(aes != nullptr);
        if (aes) {
            CHECK_EQ(a_t_str(*aes, "key"), std::string("plainkey"));
            CHECK_EQ(a_t_str(*aes, "iv"), std::string("plainiv"));
        }
        CHECK(a_t_seen_any("wrestle-universe.com/en/videos/vod2"));
        // Plain :watch failed, encrypted retry carried the token.
        CHECK_EQ(a_t_seen_count("videoEpisodes/vod2:watch"), 2);
        CHECK(a_t_seen_any("PLACEHOLDER_RSA_ENCRYPTED_TOKEN"));
    }
    // ---- WrestleUniversePPV ----
    {
        Value r = extract("WrestleUniversePPV",
                          "https://www.wrestle-universe.com/en/"
                          "lives/ppv1");
        CHECK_EQ(a_t_str(r, "id"), std::string("ppv1"));
        CHECK_EQ(a_t_str(r, "title"), std::string("PPV Show"));
        CHECK_EQ(a_t_str(r, "description"), std::string("PPV desc"));
        CHECK_EQ(a_t_str(r, "channel"), std::string("tjpw"));
        CHECK_EQ(a_t_str(r, "location"), std::string("Tokyo"));
        CHECK_EQ(a_t_num(r, "timestamp"), 1675076400.0);
        CHECK_EQ(a_t_num(r, "duration"), 10098.0);
        CHECK_EQ(a_t_arr(r, "thumbnails"), size_t(2));
        CHECK_EQ(a_t_str(a_t_at(r, "thumbnails", 0), "url"),
                 std::string("https://image.example.com/kv1"));
        CHECK_EQ(a_t_str(a_t_at(r, "thumbnails", 1), "url"),
                 std::string("https://image.example.com/kv2"));
        CHECK_EQ(a_t_arr(r, "formats"), size_t(2));
        const Value& f0 = a_t_at(r, "formats", 0);
        const Value& f1 = a_t_at(r, "formats", 1);
        CHECK_EQ(a_t_str(f0, "format_id"), std::string("master_720"));
        CHECK_EQ(a_t_num(f0, "tbr"), 2000.0);  // 5000 / 2.5
        // Preferred variant: preference left null by m3u8 parser.
        CHECK(!f0.find("preference") ||
              f0.find("preference")->is_null());
        CHECK_EQ(a_t_str(f1, "format_id"), std::string("other_360"));
        CHECK_EQ(a_t_num(f1, "tbr"), 1000.0);  // 2500 / 2.5
        CHECK_EQ(a_t_num(f1, "preference"), -10.0);
        const Value* aes = r.find("hls_aes");
        CHECK(aes != nullptr);
        if (aes) {
            CHECK_EQ(a_t_str(*aes, "key"), std::string("ppvkey"));
            CHECK_EQ(a_t_str(*aes, "iv"), std::string("ppviv"));
        }
        CHECK(a_t_seen_any("events/ppv1:watchArchive"));
        CHECK(a_t_seen_any("PLACEHOLDER_RSA_ENCRYPTED_TOKEN"));
    }
    // ---- WrestleUniversePPV (no access) ----
    {
        bool threw = false;
        std::string msg;
        try {
            extract("WrestleUniversePPV",
                    "https://www.wrestle-universe.com/en/lives/ppv2");
        } catch (const std::exception& e) {
            threw = true;
            msg = e.what();
        }
        CHECK(threw);
        CHECK(a_t_contains(msg, "does not have access"));
    }

    // ---- SPWN (single video) ----
    {
        Value r = extract("SPWN",
                          "https://spwn.jp/events/evt1/streaming"
                          "?vid=Vi1");
        CHECK_EQ(a_t_str(r, "id"), std::string("Vi1"));
        CHECK_EQ(a_t_str(r, "title"), std::string("Archive Ticket"));
        CHECK_EQ(a_t_str(r, "series"), std::string("TUBEOUT! Vol.1"));
        CHECK_EQ(a_t_str(r, "series_id"), std::string("evt1"));
        CHECK_EQ(a_t_arr(r, "categories"), size_t(1));
        CHECK_EQ(a_t_at(r, "categories", 0).as_string(),
                 std::string("Music"));
        CHECK_EQ(a_t_str(r, "description"), std::string("Event desc"));
        CHECK_EQ(a_t_arr(r, "tags"), size_t(1));
        CHECK_EQ(a_t_at(r, "tags", 0).as_string(),
                 std::string("#tubeout"));
        CHECK_EQ(a_t_str(r, "thumbnail"),
                 std::string("https://img.example.com/e.png"));
        CHECK_EQ(a_t_num(r, "release_timestamp"), 1545042600.0);
        CHECK_EQ(a_t_num(r, "timestamp"), 1545046200.0);
        CHECK_EQ(a_t_arr(r, "formats"), size_t(2));
        CHECK(a_t_seen_any("getStreamingKeyV2"));
        CHECK(a_t_seen_any("\"eid\""));
        CHECK(a_t_seen_any("/documents/events/evt1"));
        CHECK(a_t_seen_any("/documents/streaming/evt1/videos/Vi1"));
        CHECK(a_t_seen_any("cdn.example.com/spwn/master.m3u8"));
    }
    // ---- SPWN (playlist, null videoId skipped) ----
    {
        Value r = extract("SPWN", "https://spwn.jp/events/evt_playlist");
        CHECK_EQ(a_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(a_t_str(r, "id"), std::string("evt_playlist"));
        CHECK_EQ(a_t_str(r, "title"), std::string("Playlist Event"));
        CHECK_EQ(a_t_arr(r, "entries"), size_t(2));
        CHECK(a_t_contains(a_t_str(a_t_at(r, "entries", 0), "url"),
                           "vid=vidA"));
        CHECK(a_t_contains(a_t_str(a_t_at(r, "entries", 1), "url"),
                           "vid=vidB"));
        CHECK(a_t_contains(a_t_str(a_t_at(r, "entries", 0), "url"),
                           "/events/evt_playlist/streaming"));
    }
    // ---- SPWN (API error, HTML cleaned) ----
    {
        bool threw = false;
        std::string msg;
        try {
            extract("SPWN",
                    "https://spwn.jp/events/evt_err/streaming?vid=Vi1");
        } catch (const std::exception& e) {
            threw = true;
            msg = e.what();
        }
        CHECK(threw);
        CHECK(a_t_contains(msg, "No ticket"));
    }
    // ---- SPWNCrew (streaming content + event metadata) ----
    {
        Value r = extract("SPWNCrew",
                          "https://crew.spwn.jp/azupri/contents/"
                          "pcon_stream");
        CHECK_EQ(a_t_str(r, "id"), std::string("pcon_stream"));
        CHECK_EQ(a_t_str(r, "display_id"), std::string("pcon_stream"));
        CHECK_EQ(a_t_str(r, "channel_id"), std::string("azupri"));
        CHECK_EQ(a_t_str(r, "title"), std::string("Stream Content"));
        CHECK_EQ(a_t_str(r, "channel"), std::string("Brand"));
        CHECK_EQ(a_t_str(r, "media_type"), std::string("streaming"));
        CHECK_EQ(a_t_str(r, "live_status"), std::string("was_live"));
        CHECK_EQ(a_t_str(r, "description"), std::string("Crew desc"));
        CHECK_EQ(a_t_str(r, "thumbnail"),
                 std::string("https://img.example.com/crew.png"));
        CHECK_EQ(a_t_num(r, "release_timestamp"), 1765967400.0);
        // Event startTime overwrites publishedAt timestamp.
        CHECK_EQ(a_t_num(r, "timestamp"), 1765969200.0);
        CHECK_EQ(a_t_arr(r, "formats"), size_t(2));
        CHECK(a_t_seen_any("crew.spwn.jp/azupri|"));
        CHECK(a_t_seen_any("getPublicPlanContent"));
        CHECK(a_t_seen_any("tenant1"));
        CHECK(a_t_seen_any("/documents/events/evt_crew"));
    }
    // ---- SPWNCrew (video content via spwn.jp/streams form) ----
    {
        Value r = extract("SPWNCrew",
                          "https://spwn.jp/streams/stream1"
                          "?planContentId=pcon_video"
                          "&crewBrandSlug=azupri");
        CHECK_EQ(a_t_str(r, "id"), std::string("pcon_video"));
        CHECK_EQ(a_t_str(r, "display_id"), std::string("stream1"));
        CHECK_EQ(a_t_str(r, "channel_id"), std::string("azupri"));
        CHECK_EQ(a_t_str(r, "title"), std::string("Video Content"));
        CHECK_EQ(a_t_str(r, "channel"), std::string("Brand"));
        CHECK_EQ(a_t_num(r, "comment_count"), 3.0);
        CHECK_EQ(a_t_num(r, "like_count"), 5.0);
        CHECK_EQ(a_t_str(r, "media_type"), std::string("video"));
        CHECK_EQ(a_t_num(r, "timestamp"), 1765970400.0);
        CHECK(a_t_contains(a_t_str(r, "description"), "Hello"));
        CHECK(a_t_contains(a_t_str(r, "description"), "world"));
        CHECK_EQ(a_t_str(r, "thumbnail"),
                 std::string("https://img.example.com/v.png"));
        CHECK_EQ(a_t_arr(r, "formats"), size_t(2));
        CHECK(!a_t_has(r, "live_status"));
        CHECK(a_t_seen_any("pcon_video"));
    }
    // ---- SPWNCrew (API error) ----
    CHECK_THROWS(extract("SPWNCrew",
                         "https://crew.spwn.jp/azupri/contents/"
                         "pcon_err"));

    // ---- Teachable (lecture -> Wistia url_result) ----
    {
        Value r = extract("Teachable",
                          "https://gns3.teachable.com/courses/"
                          "gns3-certified-associate/lectures/6842364");
        CHECK_EQ(a_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(a_t_str(r, "id"), std::string("6842364"));
        CHECK_EQ(a_t_str(r, "title"), std::string("Overview"));
        CHECK_EQ(a_t_arr(r, "entries"), size_t(1));
        const Value& e0 = a_t_at(r, "entries", 0);
        CHECK_EQ(a_t_str(e0, "_type"), std::string("url_transparent"));
        CHECK_EQ(a_t_str(e0, "ie_key"), std::string("Wistia"));
        CHECK_EQ(a_t_str(e0, "url"),
                 std::string("wistia:untlgzk1v7"));
        CHECK_EQ(a_t_str(e0, "title"), std::string("Overview"));
        CHECK_EQ(a_t_str(e0, "chapter"), std::string("Deep Dive"));
        CHECK_EQ(a_t_num(e0, "chapter_number"), 2.0);
    }
    // ---- Teachable (locked / no video) ----
    {
        bool threw = false;
        std::string msg;
        try {
            extract("Teachable",
                    "https://gns3.teachable.com/courses/x/lectures/999");
        } catch (const std::exception& e) {
            threw = true;
            msg = e.what();
        }
        CHECK(threw);
        CHECK(a_t_contains(msg, "locked"));
    }
    CHECK_THROWS(extract("Teachable",
                         "https://gns3.teachable.com/courses/x/"
                         "lectures/998"));

    // ---- TeachableCourse ----
    {
        Value r = extract("TeachableCourse",
                          "https://gns3.teachable.com/courses/x");
        CHECK_EQ(a_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(a_t_str(r, "id"), std::string("x"));
        CHECK_EQ(a_t_str(r, "title"), std::string("The Course"));
        // Only the section-item with a duration is a video entry.
        CHECK_EQ(a_t_arr(r, "entries"), size_t(1));
        const Value& e0 = a_t_at(r, "entries", 0);
        CHECK_EQ(a_t_str(e0, "_type"), std::string("url"));
        CHECK_EQ(a_t_str(e0, "ie_key"), std::string("Teachable"));
        CHECK_EQ(a_t_str(e0, "url"),
                 std::string("https://gns3.teachable.com/courses/x/"
                             "lectures/111"));
        CHECK_EQ(a_t_str(e0, "id"), std::string("111"));
        CHECK_EQ(a_t_str(e0, "title"), std::string("Intro"));
    }

    // ---- Teamcoco ----
    {
        Value r = extract("Teamcoco",
                          "http://teamcoco.com/video/mary-kay-remote");
        CHECK_EQ(a_t_str(r, "id"), std::string("80187"));
        CHECK_EQ(a_t_str(r, "display_id"),
                 std::string("video_mary-kay-remote"));
        CHECK_EQ(a_t_str(r, "title"), std::string("Mary Kay"));
        CHECK_EQ(a_t_str(r, "description"), std::string("Desc"));
        CHECK_EQ(a_t_num(r, "timestamp"), 1396396800.0);
        CHECK_EQ(a_t_str(r, "thumbnail"),
                 std::string("https://teamcoco.com/image/thumb"
                             "?id=80187"));
        // hls variants (2) + hd mp4 (1); protected sd skipped.
        CHECK_EQ(a_t_arr(r, "formats"), size_t(3));
        bool saw_hd = false, saw_protected = false;
        for (size_t i = 0; i < a_t_arr(r, "formats"); ++i) {
            const Value& f = a_t_at(r, "formats", i);
            if (a_t_str(f, "format_id") == "hd") {
                saw_hd = true;
                // Single-slash https:/ fixed up.
                CHECK_EQ(a_t_str(f, "url"),
                         std::string("https://cdn.example.com/tc/"
                                     "hd.mp4"));
                CHECK_EQ(a_t_num(f, "width"), 1280.0);
                CHECK_EQ(a_t_num(f, "height"), 720.0);
                CHECK_EQ(a_t_str(f, "ext"), std::string("mp4"));
            }
            if (a_t_contains(a_t_str(f, "url"), "protected"))
                saw_protected = true;
        }
        CHECK(saw_hd);
        CHECK(!saw_protected);
        CHECK(a_t_has(r, "subtitles"));
        CHECK(a_t_seen_any("cdn.example.com/tc/master.m3u8"));
    }
    // ---- ConanClassic (Turner ngtv + Akamai SPE token) ----
    {
        Value r = extract("ConanClassic",
                          "https://conanclassic.com/video/lyft");
        CHECK_EQ(a_t_str(r, "id"), std::string("74709"));
        CHECK_EQ(a_t_str(r, "display_id"), std::string("video/lyft"));
        CHECK_EQ(a_t_str(r, "title"), std::string("Lyft"));
        CHECK_EQ(a_t_str(r, "description"), std::string("Ride"));
        CHECK_EQ(a_t_str(r, "thumbnail"),
                 std::string("https://img.example.com/lyft.png"));
        CHECK_EQ(a_t_num(r, "timestamp"), 1386720000.0);
        CHECK_EQ(a_t_arr(r, "_old_archive_ids"), size_t(1));
        CHECK_EQ(a_t_at(r, "_old_archive_ids", 0).as_string(),
                 std::string("teamcoco 74709"));
        CHECK_EQ(a_t_arr(r, "formats"), size_t(2));
        // SPE token rides on the master (manifest) URL; the
        // fixture's variant URLs are absolute.
        CHECK(a_t_contains(
            a_t_str(a_t_at(r, "formats", 0), "manifest_url"),
            "hdnea=TOK"));
        // ngtv totalRuntime overwrites GraphQL duration.
        CHECK_NEAR(a_t_num(r, "duration"), 570.5, 0.001);
        CHECK_EQ(a_t_arr(r, "chapters"), size_t(2));
        CHECK_EQ(a_t_num(a_t_at(r, "chapters", 0), "start_time"),
                 0.0);
        CHECK_EQ(a_t_num(a_t_at(r, "chapters", 0), "end_time"),
                 60.0);
        CHECK_EQ(a_t_num(a_t_at(r, "chapters", 1), "start_time"),
                 60.0);
        CHECK_EQ(a_t_num(a_t_at(r, "chapters", 1), "end_time"),
                 570.0);
        CHECK(a_t_seen_any("conanclassic.com/api/legacy/graphql"));
        CHECK(a_t_seen_any("74709"));
        CHECK(a_t_seen_any("medium.ngtv.io/media/media1/tv"));
        CHECK(a_t_seen_any("token.ngtv.io/token/token_spe"));
        CHECK(a_t_seen_any("q:accessToken=tok1"));
    }
    // ---- ConanClassic (src fallback, no Turner media) ----
    {
        Value r = extract("ConanClassic",
                          "https://conanclassic.com/video/fallback");
        CHECK_EQ(a_t_str(r, "id"), std::string("74710"));
        CHECK_EQ(a_t_str(r, "display_id"),
                 std::string("video/fallback"));
        CHECK_EQ(a_t_str(r, "title"), std::string("Fallback"));
        CHECK_EQ(a_t_str(r, "description"), std::string("Teaser"));
        CHECK_EQ(a_t_num(r, "duration"), 570.0);  // "9:30"
        CHECK_EQ(a_t_num(r, "timestamp"), 1386720000.0);
        CHECK_EQ(a_t_at(r, "_old_archive_ids", 0).as_string(),
                 std::string("teamcoco 74710"));
        CHECK_EQ(a_t_arr(r, "formats"), size_t(1));
        CHECK_EQ(a_t_str(a_t_at(r, "formats", 0), "format_id"),
                 std::string("hd"));
        CHECK_EQ(a_t_num(a_t_at(r, "formats", 0), "width"), 1280.0);
        CHECK(a_t_has(r, "subtitles"));
        CHECK(!a_t_has(r, "chapters"));
        CHECK(!a_t_seen_any("medium.ngtv.io"));
    }
}

#ifdef BATCH6_A_STANDALONE_MAIN
int main() {
    test_batch6_a();
    return test_finish("batch6_a");
}
#endif

// DRAFT tests for batch6 part B: amp/anvato/aws/go/goplay/rtp.
// Canned fixtures only; mirror batch6_draft_b_oracle.py.
// Coordinator: paste as self-contained section, call
// test_batch6_b() from main().
// Standalone:
//   g++ -std=c++17 -DBATCH6_B_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch6_draft_b.cpp batch6_draft_b_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch6_b
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
void register_batch6_b_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool b_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string b_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double b_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1;
}
static size_t b_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& b_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

static std::vector<std::string> b_seen;
static int b_t_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : b_seen)
        if (b_t_contains(u, sub)) ++n;
    return n;
}

static const char* kBMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
    "https://cdn.example.com/hls/720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\n"
    "https://cdn.example.com/hls/360.m3u8\n";

// Wrap a JSON payload as Next.js v13 flight data.
static std::string b_t_nextjs_page(const std::string& payload_json) {
    std::string esc;
    for (char c : payload_json) {
        if (c == '"' || c == '\\') esc += '\\';
        esc += c;
    }
    return "<html><body><script>self.__next_f.push([1,\"a:" + esc +
           "\\n\"])</script></body></html>";
}

static ExtractContext b_t_ctx(const Value& params = Value::object({})) {
    b_seen.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        std::string log = u + "|vid=" + req.video_id.value_or("");
        if (req.data) log += "|data=" + *req.data;
        for (const auto& [k, v] : req.query) log += "|q:" + k + "=" + v;
        for (const auto& [k, v] : req.headers) log += "|h:" + k + "=" + v;
        b_seen.push_back(log);
        auto mk = [&](const std::string& c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) { return b_t_contains(u, sub); };

        if (has("cdn.example.com/hls/master.m3u8") ||
            has("cdn.example.com/v.m3u8") ||
            has("cdn.example.com/go/master.m3u8") ||
            has("play.tv/hls/master.m3u8") ||
            has("rtp.example.com/hls/x.m3u8"))
            return mk(kBMasterM3u8);

        // --- AMP feed (JSONP) ---
        if (has("amp.example.com/feed"))
            return mk(R"JSON(callback({"channel":{"item":{
                "guid":"amp-guid-1",
                "pubDate":"Wed, 01 Jan 2025 00:00:00 GMT",
                "media-group":{
                  "media-title":"AMP Title",
                  "media-description":"AMP Desc",
                  "media-thumbnail":{"@attributes":{
                    "url":"//img.example.com/t.jpg","width":"640","height":"360"}},
                  "media-subTitle":[{"@attributes":{
                    "href":"https://cdn.example.com/en.srt","lang":"en",
                    "type":"application/x-subrip"}}],
                  "media-content":[
                    {"@attributes":{"url":"https://cdn.example.com/v.mp4",
                      "type":"video/mp4","bitrate":"800","fileSize":"12345",
                      "duration":"95"},
                     "media-category":{"@attributes":{"label":"HD"}}},
                    {"@attributes":{"url":"https://cdn.example.com/v.m3u8",
                      "type":"application/x-mpegURL"}}]}}}});)JSON");
        if (has("amp.example.com/empty"))
            return mk(R"JSON({"error":"no such video"})JSON");

        // --- Anvato ---
        if (has("tkx.mp.lura.live/rest/v2/server_time"))
            return mk(R"JSON({"server_time":1700000000})JSON");
        if (has("tkx.mp.lura.live/rest/v2/mcp/video/8032455"))
            return mk(R"JSON({"published_urls":[
                {"embed_url":"https://cdn.example.com/anv/v.mp4",
                 "format":"mp4","cdn_name":"Akamai","kbps":0,
                 "width":640,"height":360},
                {"embed_url":"https://cdn.example.com/anv/manifest.json",
                 "format":"m3u8-variant"}],
              "captions":[{"url":"https://cdn.example.com/anv/en.tt",
                           "language":"en","format":"SMPTE-TT"}],
              "def_title":"Anvato Title","def_description":"Desc",
              "def_tags":"video,news","categories":["News"],
              "src_image_url":"https://img.example.com/a.jpg",
              "ts_published":1664408881,"mcp_id":"LIN","duration":155})JSON");
        if (has("cdn.example.com/anv/manifest.json"))
            return mk(R"JSON({"master_m3u8":"https://cdn.example.com/hls/master.m3u8"})JSON");

        // --- Go (abc, free asset) ---
        if (has("abc.com/episode/4192c0e6"))
            return mk(
                "<html><script>"
                "window['__CONFIG__'] = {\"globalVar\":\"__DATA__\"};"
                "window['__DATA__'] = {\"page\":{\"content\":{\"video\":"
                "{\"layout\":{\"video\":{\"id\":\"VDKA10805898\"}}}}}};"
                "</script></html>");
        if (has("api.contents.watchabc.go.com") && has("VDKA10805898"))
            return mk(R"JSON({"video":[{
                "id":"VDKA10805898","title":"Switch the Flip",
                "longdescription":"Long desc",
                "duration":{"value":1297000},
                "tvrating":{"rating":"TV-14"},
                "episodenumber":17,"show":{"title":"Family Guy"},
                "season":{"num":16},
                "assets":{"asset":[
                  {"value":"https://cdn.example.com/1280x720/v.mp4",
                   "format":"mp4"},
                  {"value":"https://cdn.example.com/mp4/source/v.mp4",
                   "format":"mp4"}]},
                "closedcaption":{"src":[
                  {"value":"https://cdn.example.com/cc.xml","lang":"en"}]},
                "thumbnails":{"thumbnail":[
                  {"value":"https://img.example.com/g.jpg",
                   "width":640,"height":360}]},
                "airdates":{"airdate":["2025-05-01T00:00:00Z"]}}]})JSON");
        // --- Go (freeform, accesslevel=1 entitlement) ---
        if (has("freeform.com/episode/235128d8"))
            return mk(
                "<html><script>"
                "window[\"__CONFIG__\"] = {\"globalVar\":\"__DATA__\"};"
                "window[\"__DATA__\"] = {\"x\":1};"
                "</script><div data-track-video_id=\"VDKA39623200\"></div>"
                "</html>");
        if (has("api.contents.watchabc.go.com") && has("VDKA39623200"))
            return mk(R"JSON({"video":[{
                "id":"VDKA39623200","title":"New House / New Rules",
                "type":"episode","accesslevel":"1",
                "assets":{"asset":[
                  {"value":"https://cdn.example.com/go/master.m3u8",
                   "format":"hls"}]}}]})JSON");
        if (has("gatekeeper") && has("playmanifest_secure"))
            return mk(R"JSON({"entitlement":{"uplynkData":
                {"sessionKey":"session=abc"}}})JSON");

        // --- GoPlay ---
        if (has("play.tv/video/de-mol/de-mol-s11/de-mol-s11-aflevering-1"))
            return mk(b_t_nextjs_page(
                R"JSON({"meta":{"path":"/video/de-mol/de-mol-s11/de-mol-s11-aflevering-1","uuid":"ecb79672-92b9-4cd9-a0d7-e2f0250681ee","title":"De Mol - S11 - Aflevering 1","description":"  Desc text  ","program":{"subtype":"series"}},"playlists":[{"season":11,"videos":[{"videoId":"ecb79672-92b9-4cd9-a0d7-e2f0250681ee","episodeTitle":"Episode 1","episodeNumber":1}]}]})JSON"));
        if (has("api.play.tv/web/v1/videos/long-form/ecb79672"))
            return mk(R"JSON({"manifestUrls":
                {"hls":"https://play.tv/hls/master.m3u8"}})JSON");

        // --- RTP API ---
        if (has("rtpplayapi.rtp.pt/play/api/2/token-manager"))
            return mk(R"JSON({"token":{"token":"guest-token"}})JSON");
        if (has("rtp.pt/play/api/1/get-episode/405/174042"))
            return mk(R"JSON({"result":{
                "episode":{"episode_title":"Paixoes Cruzadas",
                  "program_title":"Paixoes Cruzadas",
                  "episode_description":"Ep desc",
                  "episode_air_date":"2014-11-29 00:00:00",
                  "episode_lastchanged":"2019-03-27 00:00:00",
                  "episode_duration_complete":"49:10",
                  "episode_number":3,"program_season":"2014"},
                "assets":[{"asset_id":"395769",
                  "asset_url":{"hls":{"stream_url":
                    "https://rtp.example.com/drm-fps/x.m3u8"},
                    "subtitles":{"vtt_list":[
                      {"file":"https://rtp.example.com/pt.vtt",
                       "code":"pt","language":"Portugues"}]}},
                  "asset_thumbnail":"https://img.example.com/r.jpg",
                  "asset_duration":2950,
                  "web":{"url":"https://www.rtp.pt/play/p405/e174042/x"}}]}})JSON");
        if (has("rtp.pt/play/api/1/get-episode/14335/877072"))
            return mk(R"JSON({"result":{
                "episode":{"episode_title":"A Nossa Tarde",
                  "program_title":"A Nossa Tarde","program_season":"2025"},
                "assets":[
                  {"asset_id":"1364711","asset_url":{"hls":{"stream_url":
                    "https://rtp.example.com/hls/x.m3u8"}}},
                  {"asset_id":"1364744","asset_url":{"hls":{"stream_url":
                    "https://rtp.example.com/hls/x.m3u8"}}}]}})JSON");
        // RTP HTML fallback: API 404s for 7776/500050.
        if (has("rtp.pt/play/api/1/get-episode/"))
            return std::nullopt;
        if (has("rtp.pt/play/estudoemcasa/p7776/e500050"))
            return mk(
                "<html><head>"
                "<meta property=\"og:title\" content=\"Portugues - 1 ano\">"
                "<meta property=\"og:description\" content=\"HTML desc\">"
                "<meta property=\"og:image\" "
                "content=\"https://img.example.com/h.png\">"
                "</head><body><script>"
                "asset_id: \"871639\","
                "var f = {\"hls\":\"https://rtp.example.com/hls/x.m3u8\"};"
                "</script></body></html>");
        return std::nullopt;
    };
    return make_context(fetch, params);
}

static InfoExtractor* b_t_find(std::vector<std::shared_ptr<InfoExtractor>>& ies,
                               const std::string& url) {
    for (auto& ie : ies)
        if (ie->suitable(url)) return ie.get();
    return nullptr;
}

void test_batch6_b() {
    std::vector<std::shared_ptr<InfoExtractor>> ies;
    register_batch6_b_extractors(ies);
    CHECK_EQ(ies.size(), (size_t)6);
    const char* want_keys[] = {"AMP", "Anvato", "AWS", "Go", "GoPlay", "RTP"};
    for (size_t i = 0; i < ies.size() && i < 6; ++i)
        CHECK_EQ(ies[i]->ie_key(), std::string(want_keys[i]));

    // Dispatch (mirrors oracle URLS).
    auto key_of = [&](const std::string& url) {
        InfoExtractor* ie = b_t_find(ies, url);
        return ie ? ie->ie_key() : std::string();
    };
    CHECK_EQ(key_of("anvato:TESTKEY:8032455"), std::string("Anvato"));
    CHECK_EQ(key_of("https://abc.com/episode/4192c0e6-26e5-47a8-817b-ce8272b9e440/playlist/PL1"),
             std::string("Go"));
    CHECK_EQ(key_of("https://www.freeform.com/movies-and-specials/c38281fc-9f8f-47c7-8220-22394f9df2e1"),
             std::string("Go"));
    CHECK_EQ(key_of("https://fxnow.fxnetworks.com/episode/09f4fa6f-c293-469e-aebe-32c9ca5842a7"),
             std::string("Go"));
    CHECK_EQ(key_of("https://www.nationalgeographic.com/tv/episode/df0e5bd8-f9bb-4c92-9f94-74dec4dad8a7"),
             std::string("Go"));
    CHECK_EQ(key_of("https://www.play.tv/video/de-mol/de-mol-s11/de-mol-s11-aflevering-1#autoplay"),
             std::string("GoPlay"));
    CHECK_EQ(key_of("https://www.play.tv/video/1917"), std::string("GoPlay"));
    CHECK_EQ(key_of("http://www.rtp.pt/play/p405/e174042/paixoes-cruzadas"),
             std::string("RTP"));
    CHECK_EQ(key_of("https://www.rtp.pt/play/zigzag/p13166/e757904/x"),
             std::string("RTP"));
    CHECK_EQ(key_of("https://example.com/video/1"), std::string());
    // AMP/AWS never suitable.
    CHECK(!ies[0]->suitable("https://amp.example.com/feed"));
    CHECK(!ies[2]->suitable("https://example.com/"));
    CHECK_EQ(ies[4]->match_id("https://www.play.tv/video/de-mol/de-mol-s11/de-mol-s11-aflevering-1#autoplay").value_or(""),
             std::string("de-mol-s11-aflevering-1"));

    // --- AMP ---
    {
        auto ctx = b_t_ctx();
        Value info = ies[0]->real_extract("https://amp.example.com/feed", ctx);
        CHECK_EQ(b_t_str(info, "id"), std::string("amp-guid-1"));
        CHECK_EQ(b_t_str(info, "title"), std::string("AMP Title"));
        CHECK_EQ(b_t_num(info, "duration"), 95.0);
        CHECK(b_t_num(info, "timestamp") > 0);
        CHECK_EQ(b_t_arr(info, "thumbnails"), (size_t)1);
        CHECK_EQ(b_t_str(b_t_at(info, "thumbnails", 0), "url"),
                 std::string("http://img.example.com/t.jpg"));
        CHECK_EQ(b_t_num(b_t_at(info, "thumbnails", 0), "width"), 640.0);
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->find("en") && subs->find("en")->as_array().size() == 1);
        // 1 direct mp4 + 2 hls variants.
        CHECK_EQ(b_t_arr(info, "formats"), (size_t)3);
        CHECK_EQ(b_t_str(b_t_at(info, "formats", 0), "format_id"),
                 std::string("HD"));
        CHECK_EQ(b_t_num(b_t_at(info, "formats", 0), "tbr"), 800.0);
        auto ctx2 = b_t_ctx();
        CHECK_THROWS(ies[0]->real_extract("https://amp.example.com/empty", ctx2));
    }
    // --- Anvato ---
    {
        auto ctx = b_t_ctx();
        Value info = ies[1]->real_extract("anvato:TESTKEY:8032455", ctx);
        CHECK_EQ(b_t_str(info, "id"), std::string("8032455"));
        CHECK_EQ(b_t_str(info, "title"), std::string("Anvato Title"));
        CHECK_EQ(b_t_str(info, "uploader"), std::string("LIN"));
        CHECK_EQ(b_t_num(info, "duration"), 155.0);
        CHECK_EQ(b_t_num(info, "timestamp"), 1664408881.0);
        CHECK_EQ(b_t_arr(info, "tags"), (size_t)2);
        // 1 direct + 2 hls variants from manifest_json master.
        CHECK_EQ(b_t_arr(info, "formats"), (size_t)3);
        CHECK_EQ(b_t_str(b_t_at(info, "formats", 0), "format_id"),
                 std::string("http-akamai"));
        CHECK_EQ(b_t_num(b_t_at(info, "formats", 0), "width"), 640.0);
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->find("en") &&
              b_t_str(subs->find("en")->as_array()[0], "ext") == "tt");
        CHECK_EQ(b_t_seen_count("server_time"), 1);
        CHECK_EQ(b_t_seen_count("anvstk2"), 1);  // placeholder table fallback
        CHECK_EQ(b_t_seen_count("rtyp=fp"), 1);
    }
    // --- AWS ---
    {
        auto ctx = b_t_ctx();
        CHECK_THROWS(ies[2]->real_extract("https://example.com/", ctx));
    }
    // --- Go abc ---
    {
        auto ctx = b_t_ctx();
        Value info = ies[3]->real_extract(
            "https://abc.com/episode/4192c0e6-26e5-47a8-817b-ce8272b9e440/playlist/PL1",
            ctx);
        CHECK_EQ(b_t_str(info, "id"), std::string("VDKA10805898"));
        CHECK_EQ(b_t_str(info, "title"), std::string("Switch the Flip"));
        CHECK_EQ(b_t_str(info, "description"), std::string("Long desc"));
        CHECK_EQ(b_t_num(info, "duration"), 1297.0);
        CHECK_EQ(b_t_num(info, "age_limit"), 14.0);
        CHECK_EQ(b_t_num(info, "episode_number"), 17.0);
        CHECK_EQ(b_t_str(info, "series"), std::string("Family Guy"));
        CHECK_EQ(b_t_num(info, "season_number"), 16.0);
        CHECK_EQ(b_t_arr(info, "formats"), (size_t)2);
        CHECK_EQ(b_t_str(b_t_at(info, "formats", 0), "format_id"),
                 std::string("mp4-720P"));
        CHECK_EQ(b_t_num(b_t_at(info, "formats", 0), "height"), 720.0);
        CHECK_EQ(b_t_str(b_t_at(info, "formats", 1), "format_id"),
                 std::string("mp4-SOURCE"));
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->find("en") &&
              b_t_str(subs->find("en")->as_array()[0], "ext") == "ttml");
    }
    // --- Go freeform entitlement (MVPD stub) ---
    {
        auto ctx = b_t_ctx();
        Value info = ies[3]->real_extract(
            "https://www.freeform.com/episode/235128d8-2609-4df4-9874-0b0b687fe9f9/playlist/PL1",
            ctx);
        CHECK_EQ(b_t_str(info, "id"), std::string("VDKA39623200"));
        CHECK_EQ(b_t_arr(info, "formats"), (size_t)2);
        CHECK_EQ(b_t_seen_count("playmanifest_secure"), 1);
        CHECK_EQ(b_t_seen_count("PLACEHOLDER_ADOBEPASS_AUTH"), 1);
        CHECK_EQ(b_t_seen_count("session=abc"), 1);
    }
    // Go widened-only URL rejected by strict re-check.
    {
        auto ctx = b_t_ctx();
        CHECK_THROWS(ies[3]->real_extract(
            "https://fxnetworks.com/episode/09f4fa6f-c293-469e-aebe-32c9ca5842a7",
            ctx));
    }
    // --- GoPlay ---
    {
        auto ctx = b_t_ctx();
        Value info = ies[4]->real_extract(
            "https://www.play.tv/video/de-mol/de-mol-s11/de-mol-s11-aflevering-1#autoplay",
            ctx);
        CHECK_EQ(b_t_str(info, "id"),
                 std::string("ecb79672-92b9-4cd9-a0d7-e2f0250681ee"));
        CHECK_EQ(b_t_str(info, "title"),
                 std::string("De Mol - S11 - Aflevering 1"));
        CHECK_EQ(b_t_str(info, "description"), std::string("Desc text"));
        CHECK_EQ(b_t_str(info, "series"), std::string("De Mol"));
        CHECK_EQ(b_t_num(info, "season_number"), 11.0);
        CHECK_EQ(b_t_num(info, "episode_number"), 1.0);
        CHECK_EQ(b_t_str(info, "episode"), std::string("Episode 1"));
        CHECK_EQ(b_t_arr(info, "formats"), (size_t)2);
        CHECK_EQ(b_t_seen_count("PLACEHOLDER_GO_PLAY_ID_TOKEN"), 1);
    }
    // --- RTP API single ---
    {
        auto ctx = b_t_ctx();
        Value info = ies[5]->real_extract(
            "http://www.rtp.pt/play/p405/e174042/paixoes-cruzadas", ctx);
        CHECK_EQ(b_t_str(info, "id"), std::string("395769"));
        CHECK_EQ(b_t_str(info, "episode_id"), std::string("e174042"));
        CHECK_EQ(b_t_str(info, "series_id"), std::string("p405"));
        CHECK_EQ(b_t_num(info, "duration"), 2950.0);
        CHECK(b_t_num(info, "timestamp") > 0);
        CHECK_EQ(b_t_arr(info, "_old_archive_ids"), (size_t)1);
        CHECK_EQ(b_t_at(info, "_old_archive_ids", 0).as_string(),
                 std::string("rtp e174042"));
        CHECK_EQ(b_t_arr(info, "formats"), (size_t)2);
        // drm-fps cleaned to hls before fetch.
        CHECK_EQ(b_t_seen_count("rtp.example.com/hls/x.m3u8"), 1);
        CHECK_EQ(b_t_seen_count("drm-fps"), 0);
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->find("pt"));
        CHECK_EQ(b_t_seen_count("PLACEHOLDER_RTP_PLAY_AUTH_HASH"), 1);
    }
    // --- RTP multi-part playlist vs noplaylist ---
    {
        auto ctx = b_t_ctx();
        Value info = ies[5]->real_extract(
            "https://www.rtp.pt/play/p14335/e877072/a-nossa-tarde", ctx);
        CHECK_EQ(b_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(b_t_arr(info, "entries"), (size_t)2);
        CHECK_EQ(b_t_str(b_t_at(info, "entries", 0), "id"),
                 std::string("1364711"));
        CHECK(b_t_at(info, "entries", 0).find("_old_archive_ids") != nullptr);
        CHECK(b_t_at(info, "entries", 1).find("_old_archive_ids") == nullptr);

        Value params = Value::object({});
        params.set("noplaylist", Value(true));
        auto ctx2 = b_t_ctx(params);
        Value single = ies[5]->real_extract(
            "https://www.rtp.pt/play/p14335/e877072/a-nossa-tarde", ctx2);
        CHECK_EQ(b_t_str(single, "id"), std::string("1364711"));
    }
    // --- RTP HTML fallback ---
    {
        auto ctx = b_t_ctx();
        Value info = ies[5]->real_extract(
            "https://www.rtp.pt/play/estudoemcasa/p7776/e500050/portugues-1-ano",
            ctx);
        CHECK_EQ(b_t_str(info, "id"), std::string("871639"));
        CHECK_EQ(b_t_str(info, "title"), std::string("Portugues - 1 ano"));
        CHECK_EQ(b_t_str(info, "description"), std::string("HTML desc"));
        CHECK_EQ(b_t_arr(info, "formats"), (size_t)2);
        CHECK_EQ(b_t_at(info, "_old_archive_ids", 0).as_string(),
                 std::string("rtp e500050"));
    }
}

#ifdef BATCH6_B_STANDALONE_MAIN
int main() {
    test_batch6_b();
    return test_finish("batch6_b");
}
#endif

// DRAFT tests for batch6 part C: common.UnsupportedURL + naver
// + reddit + slideslive. Canned fixtures only; no real site is
// contacted. Fixtures/expected values mirror
// batch6_draft_c_oracle.py.
//
// Coordinator: paste into the batch6 test file as a
// self-contained section (all names c_-prefixed to avoid
// collisions with other parts) and call test_batch6_c() from
// main(). Registration order IS load-bearing: UnsupportedURL
// ('.*') must be last in the part and last overall (after
// Generic) or it swallows all dispatch; the dispatch checks
// below pin the registration set/order and prove the three
// sites are not stolen within the part C set.
// Include list (already included below for standalone use;
// duplicate includes are harmless when concatenated):
//   <functional> <memory> <string> <vector>
//   "extractor_base.hpp" "test_common.hpp" "utils_errors.hpp"
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH6_C_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch6_draft_c.cpp batch6_draft_c_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o ./test_batch6_c_bin
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch6_draft_c.cpp (coordinator: group header).
void register_batch6_c_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool c_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool c_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string c_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double c_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1;
}
static bool c_t_bool(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_bool() && p->as_bool();
}
static size_t c_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& c_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log ("url|vid=..|q:k=v|h:k=v") + warnings.
static std::vector<std::string> c_seen;
static std::vector<std::string> c_warnings;
static int c_t_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : c_seen)
        if (c_t_contains(u, sub)) ++n;
    return n;
}
static bool c_t_seen_any(const std::string& sub) {
    return c_t_seen_count(sub) > 0;
}

static const char* kCMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\",NAME=\"English\","
    "LANGUAGE=\"en\",URI=\"https://cdn.example.com/subs/en.m3u8\"\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/hls/720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/hls/360.m3u8\n";
static const char* kCVodM3u8 =
    "#EXTM3U\n"
    "#EXT-X-TARGETDURATION:10\n"
    "#EXTINF:10.0,\nseg1.ts\n"
    "#EXTINF:20.0,\nseg2.ts\n"
    "#EXT-X-ENDLIST\n";
static const char* kCMpd =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
    "mediaPresentationDuration=\"PT60S\" type=\"static\">\n"
    "  <Period id=\"p0\" duration=\"PT60S\">\n"
    "    <AdaptationSet mimeType=\"video/mp4\" contentType=\"video\">\n"
    "      <Representation id=\"v720\" bandwidth=\"2500000\" "
    "width=\"1280\" height=\"720\" codecs=\"avc1.640028\">"
    "<BaseURL>https://cdn.example.com/full.mp4</BaseURL>"
    "</Representation>\n"
    "    </AdaptationSet>\n"
    "    <AdaptationSet mimeType=\"text/vtt\" contentType=\"text\" "
    "lang=\"en\">\n"
    "      <Representation id=\"sub-en\" bandwidth=\"1000\">"
    "<BaseURL>https://cdn.example.com/subs/en.vtt</BaseURL>"
    "</Representation>\n"
    "    </AdaptationSet>\n"
    "  </Period>\n"
    "</MPD>\n";

static std::string c_t_naver_card() {
    return "{"
           "\"body\":{\"card\":{\"content\":{"
           "\"serviceType\":\"NTV\",\"contentId\":81652,"
           "\"title\":\"  <b>Naver</b> Title  \","
           "\"description\":\"  Desc line  \","
           "\"videoQuality\":{\"duration\":2118.38},"
           "\"thumbnailImageUrl\":"
           "\"https://cdn.example.com/naver/thumb.jpg\","
           "\"publishedTime\":\"2013-09-03T03:32:34Z\","
           "\"count\":12345,"
           "\"channel\":{\"channelName\":\"Chan <i>Name</i>\","
           "\"channelId\":\"chan1\","
           "\"homePcUrl\":\"https://tv.naver.com/chan1\"},"
           "\"interaction\":{\"comment\":{\"count\":7},"
           "\"like\":{\"reactions\":["
           "{\"reactionType\":\"dislike\",\"count\":3},"
           "{\"reactionType\":\"like\",\"count\":42}]}},"
           "\"profile\":{\"official\":true,"
           "\"nickname\":\"Clip <b>Nick</b>\",\"clipId\":\"clip1\","
           "\"endUrl\":\"https://clip.naver.com/@clip1\"},"
           "\"vod\":{\"playback\":{\"MPD\":[{\"Period\":["
           "{\"AdaptationSet\":[{\"Representation\":["
           "{\"@id\":\"v720\",\"@codecs\":\"avc1.640028,mp4a.40.2\","
           "\"BaseURL\":[\"https://cdn.example.com/naver/v720.mp4\"],"
           "\"@width\":\"1280\",\"@height\":\"720\","
           "\"@bandwidth\":\"2500000\",\"@frameRate\":\"29.97\"},"
           "{\"@id\":\"v360\",\"@codecs\":\"avc1.64001f\","
           "\"BaseURL\":[\"https://cdn.example.com/naver/v360.m4v\"]},"
           "{\"@id\":\"a128\",\"@codecs\":\"mp4a.40.2\","
           "\"BaseURL\":[\"https://cdn.example.com/naver/a128.m4a\"],"
           "\"@audioSamplingRate\":\"48000\"},"
           "{\"@id\":\"v480\",\"@codecs\":\"avc1.640028\","
           "\"BaseURL\":[\"https://cdn.example.com/naver/seg.ts\"],"
           "\"@nvod:m3u\":\"https://cdn.example.com/naver/master.m3u8\"},"
           "{\"@id\":\"a64\",\"@codecs\":\"mp4a.40.2\","
           "\"@nvod:m3u\":\"https://cdn.example.com/naver/audio.m3u8\"},"
           "{\"@id\":\"bin\","
           "\"BaseURL\":[\"https://cdn.example.com/naver/file.bin\"]},"
           "{\"@id\":\"v720dup\",\"@codecs\":\"avc1.640028,mp4a.40.2\","
           "\"BaseURL\":[\"https://cdn.example.com/naver/v720.mp4\"]}"
           "]}]}]}]}}"
           "}}}}";
}

static std::string c_t_reddit_post(const std::string& data) {
    return "[{\"kind\":\"Listing\",\"data\":{\"children\":["
           "{\"kind\":\"t3\",\"data\":" +
           data + "}]}}]";
}

static ExtractContext c_t_ctx(const Value& params = Value::object({})) {
    c_seen.clear();
    c_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        std::string log = u + "|vid=" + req.video_id.value_or("");
        for (const auto& [k, v] : req.query) log += "|q:" + k + "=" + v;
        for (const auto& [k, v] : req.headers) log += "|h:" + k + "=" + v;
        c_seen.push_back(log);
        auto mk = [&](const std::string& c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) { return c_t_contains(u, sub); };
        auto query = [&](const char* key) -> std::string {
            auto it = req.query.find(key);
            return it == req.query.end() ? "" : it->second;
        };
        auto header = [&](const char* key) -> std::string {
            auto it = req.headers.find(key);
            return it == req.headers.end() ? "" : it->second;
        };

        // --- naver card API (keyed by seedMediaId) ---
        if (has("creatorhub-api.naver.com")) {
            std::string seed = query("seedMediaId");
            if (seed == "ABC123") return mk(c_t_naver_card());
            if (seed == "DEF456")
                return mk(
                    "{\"body\":{\"card\":{\"content\":{"
                    "\"serviceType\":\"CLIP\",\"title\":\"\","
                    "\"description\":\"" +
                    std::string(80, 'D') +
                    "\"}}}}");
            if (seed == "E111")
                return mk(
                    "{\"body\":{\"card\":{\"content\":{\"error\":{"
                    "\"errorCode\":\"E1\","
                    "\"errorTitle\":\"<b>Boom</b>\"}}}}}");
            return mk("{\"body\":{\"card\":{\"content\":{}}}}");
        }

        // --- reddit .json (keyed by slug in URL) ---
        if (has("reddit.com/") && has("/.json")) {
            if (has("/comments/abc123/"))
                return mk(c_t_reddit_post(
                    "{\"url\":\"https://v.redd.it/vid123\","
                    "\"title\":\"" +
                    std::string(80, 'T') +
                    "\",\"selftext\":\"Body text\","
                    "\"created_utc\":1501941939.0,"
                    "\"author\":\"Antw87\",\"subreddit\":\"videos\","
                    "\"ups\":100,\"downs\":5,\"num_comments\":9,"
                    "\"over_18\":false,"
                    "\"preview\":{\"images\":[{"
                    "\"source\":{\"url\":"
                    "\"https://cdn.example.com/thumb.jpg?a=1&amp;b=2\","
                    "\"width\":1280,\"height\":720},"
                    "\"resolutions\":["
                    "{\"url\":\"https://cdn.example.com/thumb-s.jpg\","
                    "\"width\":320},"
                    "{\"url\":\"\",\"width\":1},"
                    "{\"width\":2}]}]},"
                    "\"secure_media\":{\"reddit_video\":{"
                    "\"fallback_url\":"
                    "\"https://v.redd.it/vid123/DASH_720.mp4"
                    "?source=fallback\","
                    "\"dash_url\":"
                    "\"https://v.redd.it/vid123/DASHPlaylist.mpd"
                    "?a=1&amp;b=2\","
                    "\"hls_url\":"
                    "\"https://v.redd.it/vid123/HLSPlaylist.m3u8"
                    "?f=hd&amp;x=1\","
                    "\"height\":720,\"width\":1280,"
                    "\"bitrate_kbps\":2000,\"duration\":12}}}"));
            if (has("/comments/cross1/"))
                return mk(c_t_reddit_post(
                    "{\"url\":\"https://v.redd.it/crossvid\","
                    "\"title\":\"Cross\",\"over_18\":true,"
                    "\"secure_media\":null,"
                    "\"crosspost_parent_list\":[{\"secure_media\":{"
                    "\"reddit_video\":{"
                    "\"fallback_url\":"
                    "\"https://v.redd.it/crossvid/DASH_360.mp4\","
                    "\"duration\":6}}}]}"));
            if (has("/comments/cap123/"))
                return mk(c_t_reddit_post(
                    "{\"url\":\"https://v.redd.it/capvid\","
                    "\"title\":\"Captioned\",\"over_18\":false,"
                    "\"secure_media\":{\"reddit_video\":{"
                    "\"fallback_url\":"
                    "\"https://v.redd.it/capvid/DASH_720.mp4\","
                    "\"dash_url\":"
                    "\"https://cdn.example.com/missing.mpd\","
                    "\"hls_url\":"
                    "\"https://cdn.example.com/missing.m3u8\","
                    "\"duration\":30}}}"));
            if (has("/comments/ext123/"))
                return mk(c_t_reddit_post(
                    "{\"url\":\"https://www.youtube.com/watch?v=xyz\","
                    "\"title\":\"External\",\"over_18\":true,"
                    "\"author\":\"someone\",\"subreddit\":\"videos\"}"));
            if (has("/comments/txt123/"))
                return mk(c_t_reddit_post(
                    "{\"url\":\"https://www.reddit.com/r/KamenRider/"
                    "comments/txt123/title/\","
                    "\"title\":\"Text post\",\"over_18\":false,"
                    "\"media_metadata\":{"
                    "\"a\":{\"id\":\"media1\",\"e\":\"RedditVideo\","
                    "\"hlsUrl\":"
                    "\"https://cdn.example.com/embed/master.m3u8\","
                    "\"dashUrl\":"
                    "\"https://cdn.example.com/embed/manifest.mpd\"},"
                    "\"b\":{\"id\":\"img1\",\"e\":\"Image\"},"
                    "\"c\":{\"e\":\"RedditVideo\"}}}"));
            if (has("/comments/txt456/"))
                return mk(c_t_reddit_post(
                    "{\"url\":\"https://www.reddit.com/r/x/comments/"
                    "txt456/title/\",\"title\":\"No media\","
                    "\"media_metadata\":{}}"));
            if (has("/comments/proc12/"))
                return mk(c_t_reddit_post(
                    "{\"url\":\"https://v.redd.it/proc123\","
                    "\"title\":\"Processing\"}"));
            if (has("/comments/quar12/"))
                return mk("{\"error\":403,\"reason\":\"quarantined\"}");
            if (has("/comments/priv12/"))
                return mk("{\"error\":403,\"reason\":\"private\"}");
            if (has("/comments/ban123/"))
                return mk("{\"error\":403,\"reason\":\"banned\"}");
            if (has("/comments/bad123/")) return mk("{}");
            return std::nullopt;
        }
        if (has("v.redd.it/vid123/HLSPlaylist.m3u8"))
            return mk(kCMasterM3u8);
        if (has("v.redd.it/vid123/DASHPlaylist.mpd")) return mk(kCMpd);
        if (has("v.redd.it/crossvid/HLSPlaylist.m3u8"))
            return mk(kCMasterM3u8);
        if (has("v.redd.it/crossvid/DASHPlaylist.mpd")) return mk(kCMpd);
        if (has("wh_ben_en.vtt")) return mk("WEBVTT\n\n00:00.000 --> "
                                            "00:01.000\nHi\n");
        if (has("cdn.example.com/missing.")) return std::nullopt;
        if (has("cdn.example.com/embed/master.m3u8"))
            return mk(kCMasterM3u8);
        if (has("cdn.example.com/embed/manifest.mpd")) return mk(kCMpd);

        // --- slideslive ---
        if (has("slideslive.com/embed/presentation/")) {
            if (has("/999000") &&
                header("Referer") != "https://example.org/")
                return FetchResult{
                    "<html>blocked</html>",
                    "https://slideslive.com/embed/presentation/999000"
                    "?domain_not_allowed=1"
                    "&allowed_domains[]=example.org"};
            if (has("/888000"))
                return FetchResult{
                    "<html>blocked</html>",
                    "https://slideslive.com/embed/presentation/888000"
                    "?domain_not_allowed=1"};
            if (has("/777000"))
                return mk("<html><body>no token here</body></html>");
            return mk(
                "<html><head><meta name=\"title\" "
                "content=\"Meta Title\"></head><body>"
                "<div data-player-token=\"tok123\"></div>"
                "</body></html>");
        }
        if (has("/slides_video_service_data"))
            return mk("{\"slidevid1\":{\"video_servers\":"
                      "[\"cdn2.example.com\"]}}");
        if (has("slideslive.com/player/")) {
            if (has("/player/38902413"))
                return mk(
                    "#EXTM3U\n"
                    "#EXT-SL-PRESENTATION-TITLE:My Talk: Part 1\n"
                    "#EXT-SL-PRESENTATION-UPDATED-AT:"
                    "2023-10-20T10:00:00Z\n"
                    "#EXT-SL-PRESENTATION-THUMBNAIL:"
                    "https://cdn.example.com/cover.jpg\n"
                    "#EXT-SL-PLAYLIST-TYPE:vod\n"
                    "#EXT-SL-VOD-VIDEO-SERVICE-NAME:YODA\n"
                    "#EXT-SL-VOD-VIDEO-ID:path123\n"
                    "#EXT-SL-VOD-VIDEO-SERVERS:[\"cdn.example.com\"]\n"
                    "#EXT-SL-VOD-SUBTITLES:["
                    "{\"language\":\"en\",\"webvtt_url\":"
                    "\"https://cdn.example.com/en.vtt\"},"
                    "{\"webvtt_url\":"
                    "\"https://cdn.example.com/fr.vtt\"},"
                    "{\"language\":\"de\",\"webvtt_url\":\"bad\"}]\n"
                    "#EXT-SL-VOD-SLIDES-JSON-URL:"
                    "https://cdn.example.com/slides.json\n");
            if (has("/player/38911111"))
                return mk(
                    "#EXT-SL-PLAYLIST-TYPE:live\n"
                    "#EXT-SL-VOD-VIDEO-SERVICE-NAME:url\n"
                    "#EXT-SL-VOD-VIDEO-ID:"
                    "https://example.com/direct.mp4\n"
                    "#EXT-SL-VOD-SLIDES-XML-URL:"
                    "https://cdn.example.com/slides.xml\n");
            if (has("/player/38922222"))
                return mk(
                    "#EXT-SL-PRESENTATION-TITLE:Vimeo Talk\n"
                    "#EXT-SL-PLAYLIST-TYPE:vod\n"
                    "#EXT-SL-VOD-VIDEO-SERVICE-NAME:vimeo\n"
                    "#EXT-SL-VOD-VIDEO-ID:12345\n");
            if (has("/player/38933333"))
                return mk(
                    "#EXT-SL-PRESENTATION-TITLE:YT Talk\n"
                    "#EXT-SL-PLAYLIST-TYPE:vod\n"
                    "#EXT-SL-VOD-VIDEO-SERVICE-NAME:youtube\n"
                    "#EXT-SL-VOD-VIDEO-ID:"
                    "https://www.youtube.com/watch?v=abc\n");
            if (has("/player/38944444"))
                return mk(
                    "#EXT-SL-PRESENTATION-TITLE:Video Slides Talk\n"
                    "#EXT-SL-PLAYLIST-TYPE:vod\n"
                    "#EXT-SL-VOD-VIDEO-SERVICE-NAME:yoda\n"
                    "#EXT-SL-VOD-VIDEO-ID:path456\n"
                    "#EXT-SL-VOD-VIDEO-SERVERS:[\"cdn.example.com\"]\n"
                    "#EXT-SL-VOD-SLIDES-JSON-URL:"
                    "https://cdn.example.com/video-slides.json\n");
            if (has("/player/999000") || has("/player/888000"))
                return mk(
                    "#EXT-SL-PRESENTATION-TITLE:Embed Only\n"
                    "#EXT-SL-PLAYLIST-TYPE:vod\n"
                    "#EXT-SL-VOD-VIDEO-SERVICE-NAME:url\n"
                    "#EXT-SL-VOD-VIDEO-ID:"
                    "https://example.com/embed.mp4\n");
            if (has("/player/666000"))
                return mk(
                    "#EXT-SL-VOD-VIDEO-SERVICE-NAME:bogus\n"
                    "#EXT-SL-VOD-VIDEO-ID:whatever\n");
            return std::nullopt;
        }
        if (has("cdn.example.com/slides.json"))
            return mk(
                "{\"slide_qualities\":[\"big\"],\"slides\":["
                "{\"image\":{\"name\":\"s1\",\"extname\":\".jpg\"},"
                "\"time\":0},"
                "{\"image\":{\"name\":\"s2\"},\"time\":1500},"
                "{\"image\":{},\"time\":3000}]}");
        if (has("cdn.example.com/video-slides.json"))
            return mk(
                "{\"slides\":["
                "{\"image\":{\"name\":\"a1\",\"extname\":\".png\"},"
                "\"time\":0},"
                "{\"image\":{\"name\":\"a2\",\"extname\":\".png\"},"
                "\"time\":1000,\"video\":{\"service\":\"yoda\","
                "\"id\":\"slidevid1\",\"duration_ms\":3500}},"
                "{\"image\":{\"name\":\"a3\",\"extname\":\".png\"},"
                "\"time\":2000,\"video\":{\"service\":\"vimeo\","
                "\"id\":\"999\"}}]}");
        if (has("cdn.example.com/slides.xml"))
            return mk(
                "<?xml version=\"1.0\"?><slides>"
                "<slide><slideName>slideA</slideName>"
                "<timeSec>0</timeSec></slide>"
                "<slide name=\"slideB\" time=\"5\"/>"
                "</slides>");
        if (has("cdn.example.com/path123/master.m3u8") ||
            has("cdn.example.com/path456/master.m3u8") ||
            has("cdn2.example.com/slidevid1/master.m3u8"))
            return mk(
                "#EXTM3U\n"
                "#EXT-X-STREAM-INF:BANDWIDTH=2000000,"
                "RESOLUTION=1280x720\n"
                "https://cdn.example.com/hls/720.m3u8\n");
        if (has("cdn.example.com/hls/720.m3u8")) return mk(kCVodM3u8);
        if (has("cdn.example.com/path123/master.mpd") ||
            has("cdn.example.com/path456/master.mpd") ||
            has("cdn2.example.com/slidevid1/master.mpd"))
            return mk(kCMpd);
        return std::nullopt;
    };
    return make_context(
        fetch, params,
        [](const std::string& msg) { c_warnings.push_back(msg); });
}

static InfoExtractor* c_t_find(
    const std::vector<std::shared_ptr<InfoExtractor>>& extractors,
    const std::string& key) {
    for (const auto& ie : extractors)
        if (ie->ie_key() == key) return ie.get();
    return nullptr;
}
static InfoExtractor* c_t_dispatch(
    const std::vector<std::shared_ptr<InfoExtractor>>& extractors,
    const std::string& url) {
    for (const auto& ie : extractors)
        if (ie->suitable(url)) return ie.get();
    return nullptr;
}

void test_batch6_c() {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_batch6_c_extractors(extractors);

    // Registration set/order: UnsupportedURL last.
    CHECK_EQ(extractors.size(), size_t(4));
    CHECK_EQ(extractors[0]->ie_key(), std::string("naver"));
    CHECK_EQ(extractors[1]->ie_key(), std::string("Reddit"));
    CHECK_EQ(extractors[2]->ie_key(), std::string("SlidesLive"));
    CHECK_EQ(extractors[3]->ie_key(), std::string("UnsupportedURL"));
    CHECK(extractors[0]->working());
    CHECK(extractors[1]->working());
    CHECK(extractors[2]->working());
    CHECK(!extractors[3]->working());  // _ENABLED=False mapping
    CHECK_EQ(extractors[3]->valid_url(), std::string(".*"));

    // Dispatch: UnsupportedURL must not steal the other sites.
    const std::pair<const char*, const char*> site_cases[] = {
        {"https://m.naver.com/shorts/?seedMediaId=ABC123&serviceType=NTV",
         "naver"},
        {"https://m.naver.com/shorts/oembed/?seedMediaId=DEF456"
         "&serviceType=CLIP",
         "naver"},
        {"https://www.reddit.com/r/videos/comments/abc123/title/",
         "Reddit"},
        {"https://old.reddit.com/r/aww/comments/xyz789/", "Reddit"},
        {"https://www.reddit.com/user/someone/comments/u12345/post/",
         "Reddit"},
        {"https://www.reddit.com/comments/only123", "Reddit"},
        {"https://www.redditmedia.com/r/serbia/comments/pu9wbx/t/",
         "Reddit"},
        {"https://slideslive.com/38902413/gcc-ia16-backend",
         "SlidesLive"},
        {"https://slideslive.com/embed/presentation/38925850",
         "SlidesLive"},
        {"https://slideslive.com/embed/38932460/", "SlidesLive"},
    };
    for (const auto& [url, key] : site_cases) {
        InfoExtractor* ie = c_t_dispatch(extractors, url);
        CHECK(ie != nullptr);
        CHECK_EQ(ie->ie_key(), std::string(key));
        // UnsupportedURL also matches (that is the hazard) ...
        CHECK(extractors[3]->suitable(url));
        // ... but exactly one site pattern matches.
        int site_matches = 0;
        for (size_t i = 0; i < 3; ++i)
            if (extractors[i]->suitable(url)) ++site_matches;
        CHECK_EQ(site_matches, 1);
    }
    // Unmatched URLs fall through to UnsupportedURL only.
    for (const char* url :
         {"https://example.com/foo", "https://tv.naver.com/megastudy",
          "https://m.naver.com/shorts/?serviceType=NTV",
          "https://www.reddit.com/r/videos/",
          "https://slideslive.com/about",
          "https://www.slideslive.com/38902413", "not a url", ""}) {
        InfoExtractor* ie = c_t_dispatch(extractors, url);
        CHECK(ie != nullptr);
        CHECK_EQ(ie->ie_key(), std::string("UnsupportedURL"));
    }
    // match_id per site; UnsupportedURL has no id group.
    CHECK_EQ(extractors[0]
                 ->match_id("https://m.naver.com/shorts/"
                            "?seedMediaId=ABC123&serviceType=NTV")
                 .value_or(""),
             std::string("ABC123"));
    CHECK_EQ(extractors[1]
                 ->match_id("https://www.reddit.com/r/videos/"
                            "comments/abc123/title/")
                 .value_or(""),
             std::string("abc123"));
    CHECK_EQ(extractors[2]
                 ->match_id("https://slideslive.com/embed/"
                            "presentation/38925850")
                 .value_or(""),
             std::string("38925850"));
    CHECK(!extractors[3]->match_id("https://example.com/").has_value());

    // UnsupportedURL real_extract raises UnsupportedError(url).
    {
        auto ctx = c_t_ctx();
        bool caught = false;
        try {
            extractors[3]->real_extract("https://example.com/foo", ctx);
        } catch (const UnsupportedError& e) {
            caught = true;
            CHECK(c_t_contains(e.what(), "https://example.com/foo"));
        }
        CHECK(caught);
        CHECK(c_seen.empty());  // no fetch
    }

    // ---- naver: full card ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "naver")->real_extract(
            "https://m.naver.com/shorts/?seedMediaId=ABC123"
            "&serviceType=NTV",
            ctx);
        CHECK(c_t_seen_any("creatorhub-api.naver.com"));
        CHECK(c_t_seen_any("q:seedMediaId=ABC123"));
        CHECK(c_t_seen_any("q:serviceType=NAVER_TV"));  // NTV mapped
        CHECK_EQ(c_t_str(info, "id"), std::string("ABC123"));
        CHECK_EQ(c_t_str(info, "title"), std::string("Naver Title"));
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("Desc line"));
        CHECK_NEAR(c_t_num(info, "duration"), 2118.38, 0.001);
        CHECK_EQ(c_t_str(info, "thumbnail"),
                 std::string("https://cdn.example.com/naver/thumb.jpg"));
        CHECK_EQ(c_t_num(info, "timestamp"), 1378179154.0);
        CHECK_EQ(c_t_num(info, "view_count"), 12345.0);
        CHECK_EQ(c_t_num(info, "comment_count"), 7.0);
        CHECK_EQ(c_t_num(info, "like_count"), 42.0);
        CHECK(c_t_bool(info, "channel_is_verified"));
        // profile wins over channel
        CHECK_EQ(c_t_str(info, "channel"), std::string("Clip Nick"));
        CHECK_EQ(c_t_str(info, "channel_id"), std::string("clip1"));
        CHECK_EQ(c_t_str(info, "channel_url"),
                 std::string("https://clip.naver.com/@clip1"));
        CHECK_EQ(c_t_arr(info, "_old_archive_ids"), size_t(1));
        CHECK_EQ(c_t_at(info, "_old_archive_ids", 0).as_string(),
                 std::string("naver 81652"));
        // formats: 5 after skip (bin) + dedup (v720dup)
        CHECK_EQ(c_t_arr(info, "formats"), size_t(5));
        const Value& f0 = c_t_at(info, "formats", 0);
        CHECK_EQ(c_t_str(f0, "format_id"), std::string("http-v720"));
        CHECK_EQ(c_t_str(f0, "ext"), std::string("mp4"));
        CHECK(!c_t_has(f0, "protocol"));  // None dropped
        CHECK_EQ(c_t_num(f0, "width"), 1280.0);
        CHECK_EQ(c_t_num(f0, "height"), 720.0);
        CHECK_NEAR(c_t_num(f0, "tbr"), 2500.0, 0.001);
        CHECK_NEAR(c_t_num(f0, "fps"), 29.97, 0.001);
        CHECK(c_t_contains(c_t_str(f0, "vcodec"), "avc1"));
        CHECK(c_t_contains(c_t_str(f0, "acodec"), "mp4a"));
        const Value& f1 = c_t_at(info, "formats", 1);
        CHECK_EQ(c_t_str(f1, "format_id"), std::string("http-v360"));
        CHECK_EQ(c_t_str(f1, "ext"), std::string("mp4"));  // m4v->mp4
        const Value& f2 = c_t_at(info, "formats", 2);
        CHECK_EQ(c_t_str(f2, "ext"), std::string("m4a"));
        CHECK_EQ(c_t_str(f2, "vcodec"), std::string("none"));
        CHECK_EQ(c_t_num(f2, "asr"), 48000.0);
        const Value& f3 = c_t_at(info, "formats", 3);
        CHECK_EQ(c_t_str(f3, "format_id"), std::string("hls-v480"));
        CHECK_EQ(c_t_str(f3, "protocol"), std::string("m3u8_native"));
        CHECK_EQ(c_t_str(f3, "ext"), std::string("mp4"));
        const Value& f4 = c_t_at(info, "formats", 4);
        CHECK_EQ(c_t_str(f4, "format_id"), std::string("hls-a64"));
        CHECK_EQ(c_t_str(f4, "ext"), std::string("m4a"));
        CHECK_EQ(c_warnings.size(), size_t(1));  // only_once skip
    }
    // naver: title falls back to description, limited to 72;
    // MOMENT maps to BLOG; no channel/profile keys.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "naver")->real_extract(
            "https://m.naver.com/shorts/?seedMediaId=DEF456"
            "&serviceType=MOMENT",
            ctx);
        CHECK(c_t_seen_any("q:serviceType=BLOG"));
        CHECK_EQ(c_t_str(info, "title"),
                 std::string(69, 'D') + "...");
        CHECK_EQ(c_t_str(info, "description"), std::string(80, 'D'));
        CHECK(!c_t_has(info, "channel"));
        CHECK(!c_t_has(info, "channel_is_verified"));
        CHECK(!c_t_has(info, "_old_archive_ids"));
        CHECK_EQ(c_t_arr(info, "formats"), size_t(0));
    }
    // naver: missing / unsupported serviceType, error payload.
    {
        auto ctx = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "naver")->real_extract(
            "https://m.naver.com/shorts/?seedMediaId=ABC123", ctx));
        CHECK(c_seen.empty());
        auto ctx2 = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "naver")->real_extract(
            "https://m.naver.com/shorts/?seedMediaId=ABC123"
            "&serviceType=FOO",
            ctx2));
        auto ctx3 = c_t_ctx();
        bool caught = false;
        try {
            c_t_find(extractors, "naver")->real_extract(
                "https://m.naver.com/shorts/?seedMediaId=E111"
                "&serviceType=CLIP",
                ctx3);
        } catch (const ExtractorError& e) {
            caught = true;
            CHECK(c_t_contains(e.what(), "E1: Boom"));
        }
        CHECK(caught);
    }

    // ---- reddit: hosted video ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "Reddit")->real_extract(
            "https://www.reddit.com/r/videos/comments/abc123/title/",
            ctx);
        CHECK(c_t_seen_any("reddit.com/r/videos/comments/abc123/.json"));
        CHECK(c_t_seen_any("HLSPlaylist.m3u8"));
        CHECK(c_t_seen_any("subsAll"));  // f=hd,subsAll rewrite
        CHECK(c_t_seen_any("DASHPlaylist.mpd"));
        CHECK(!c_t_seen_any("old.reddit.com"));  // no session setup
        CHECK_EQ(c_t_str(info, "id"), std::string("vid123"));
        CHECK_EQ(c_t_str(info, "display_id"), std::string("abc123"));
        CHECK_EQ(c_t_str(info, "title"), std::string(69, 'T') + "...");
        CHECK_EQ(c_t_str(info, "alt_title"), std::string(80, 'T'));
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("Body text"));
        CHECK_EQ(c_t_num(info, "timestamp"), 1501941939.0);
        CHECK_EQ(c_t_str(info, "uploader"), std::string("Antw87"));
        CHECK_EQ(c_t_str(info, "channel_id"), std::string("videos"));
        CHECK_EQ(c_t_num(info, "like_count"), 100.0);
        CHECK_EQ(c_t_num(info, "dislike_count"), 5.0);
        CHECK_EQ(c_t_num(info, "comment_count"), 9.0);
        CHECK_EQ(c_t_num(info, "age_limit"), 0.0);
        CHECK_EQ(c_t_num(info, "duration"), 12.0);
        // thumbnails: source + 1 valid resolution (bad ones skipped)
        CHECK_EQ(c_t_arr(info, "thumbnails"), size_t(2));
        const Value& thumb = c_t_at(info, "thumbnails", 0);
        CHECK_EQ(c_t_str(thumb, "url"),
                 std::string("https://cdn.example.com/thumb.jpg?a=1&b=2"));
        CHECK_EQ(c_t_num(thumb, "width"), 1280.0);
        CHECK(c_t_has(thumb, "http_headers"));
        CHECK(!c_t_has(c_t_at(info, "thumbnails", 1), "height"));
        // formats: fallback first, then hls + dash
        CHECK(c_t_arr(info, "formats") >= 3);
        const Value& fallback = c_t_at(info, "formats", 0);
        CHECK_EQ(c_t_str(fallback, "format_id"),
                 std::string("fallback"));
        CHECK_EQ(c_t_str(fallback, "acodec"), std::string("none"));
        CHECK_EQ(c_t_str(fallback, "vcodec"), std::string("h264"));
        CHECK_EQ(c_t_num(fallback, "tbr"), 2000.0);
        // subtitles from manifests (en)
        const Value* subs = info.find("subtitles");
        CHECK(subs != nullptr && subs->is_object());
        CHECK(subs->find("en") != nullptr);
        CHECK(!c_t_seen_any("wh_ben_en.vtt"));  // manifest subs won
    }
    // reddit: crosspost, constructed manifest URLs, age 18.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "Reddit")->real_extract(
            "https://www.reddit.com/r/x/comments/cross1/title/", ctx);
        CHECK_EQ(c_t_str(info, "id"), std::string("crossvid"));
        CHECK_EQ(c_t_str(info, "display_id"), std::string("cross1"));
        CHECK_EQ(c_t_num(info, "age_limit"), 18.0);
        CHECK(c_t_seen_any("v.redd.it/crossvid/HLSPlaylist.m3u8"));
        CHECK(c_t_seen_any("v.redd.it/crossvid/DASHPlaylist.mpd"));
        CHECK(!c_t_seen_any("subsAll"));  // no f param to rewrite
    }
    // reddit: caption subtitle fallback is param-gated.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "Reddit")->real_extract(
            "https://www.reddit.com/r/x/comments/cap123/title/", ctx);
        const Value* subs = info.find("subtitles");
        CHECK(subs != nullptr && subs->is_object() &&
              subs->as_object().empty());
        CHECK(!c_t_seen_any("wh_ben_en.vtt"));
        CHECK_EQ(c_t_arr(info, "formats"), size_t(1));  // fallback only

        Value params = Value::object(
            {{"writesubtitles", Value(true)}});
        auto ctx2 = c_t_ctx(params);
        Value info2 = c_t_find(extractors, "Reddit")->real_extract(
            "https://www.reddit.com/r/x/comments/cap123/title/", ctx2);
        CHECK(c_t_seen_any("v.redd.it/capvid/wh_ben_en.vtt"));
        const Value* subs2 = info2.find("subtitles");
        CHECK(subs2 != nullptr && subs2->find("en") != nullptr);
        CHECK_EQ(subs2->find("en")->as_array().size(), size_t(1));
        CHECK_EQ(subs2->find("en")->as_array()[0]
                     .find("url")
                     ->as_string(),
                 std::string("https://v.redd.it/capvid/wh_ben_en.vtt"));
    }
    // reddit: external link -> url_transparent, no id.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "Reddit")->real_extract(
            "https://www.reddit.com/r/videos/comments/ext123/title/",
            ctx);
        CHECK_EQ(c_t_str(info, "_type"), std::string("url_transparent"));
        CHECK_EQ(c_t_str(info, "url"),
                 std::string("https://www.youtube.com/watch?v=xyz"));
        CHECK_EQ(c_t_str(info, "display_id"), std::string("ext123"));
        CHECK(!c_t_has(info, "id"));
        CHECK_EQ(c_t_num(info, "age_limit"), 18.0);
    }
    // reddit: text-post embedded video -> playlist.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "Reddit")->real_extract(
            "https://www.reddit.com/r/KamenRider/comments/txt123/t/",
            ctx);
        CHECK_EQ(c_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(c_t_str(info, "id"), std::string("txt123"));
        CHECK_EQ(c_t_str(info, "title"), std::string("Text post"));
        CHECK_EQ(c_t_arr(info, "entries"), size_t(1));
        const Value& entry = c_t_at(info, "entries", 0);
        CHECK_EQ(c_t_str(entry, "id"), std::string("media1"));
        CHECK_EQ(c_t_str(entry, "display_id"), std::string("txt123"));
        CHECK(c_t_arr(entry, "formats") >= 2);  // hls + dash
        CHECK_EQ(c_t_str(entry, "title"), std::string("Text post"));
    }
    // reddit: text post without media / processing video.
    {
        auto ctx = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "Reddit")->real_extract(
            "https://www.reddit.com/r/x/comments/txt456/t/", ctx));
        Value params = Value::object(
            {{"ignore_no_formats_error", Value(true)}});
        auto ctx2 = c_t_ctx(params);
        Value info = c_t_find(extractors, "Reddit")->real_extract(
            "https://www.reddit.com/r/x/comments/txt456/t/", ctx2);
        CHECK_EQ(c_t_str(info, "id"), std::string("txt456"));
        CHECK_EQ(c_warnings.size(), size_t(1));

        auto ctx3 = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "Reddit")->real_extract(
            "https://www.reddit.com/r/x/comments/proc12/t/", ctx3));
        auto ctx4 = c_t_ctx(params);
        Value info4 = c_t_find(extractors, "Reddit")->real_extract(
            "https://www.reddit.com/r/x/comments/proc12/t/", ctx4);
        CHECK_EQ(c_t_str(info4, "id"), std::string("proc123"));
        CHECK_EQ(c_t_str(info4, "display_id"), std::string("proc12"));
    }
    // reddit: 403 reasons + malformed payload.
    for (const char* slug : {"quar12", "priv12", "ban123", "bad123"}) {
        auto ctx = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "Reddit")->real_extract(
            std::string("https://www.reddit.com/r/x/comments/") + slug +
                "/t/",
            ctx));
    }

    // ---- slideslive: yoda + JSON slides ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "SlidesLive")->real_extract(
            "https://slideslive.com/38902413/gcc-ia16-backend", ctx);
        CHECK(c_t_seen_any("slideslive.com/embed/presentation/38902413"));
        CHECK(c_t_seen_any("slideslive.com/player/38902413"));
        CHECK(c_t_seen_any("q:player_token=tok123"));
        CHECK(c_t_seen_any("cdn.example.com/path123/master.m3u8"));
        CHECK(c_t_seen_any("cdn.example.com/path123/master.mpd"));
        CHECK_EQ(c_t_str(info, "id"), std::string("38902413"));
        CHECK_EQ(c_t_str(info, "title"),
                 std::string("My Talk: Part 1"));
        CHECK_EQ(c_t_num(info, "timestamp"), 1697796000.0);
        CHECK(c_t_has(info, "is_live") && !c_t_bool(info, "is_live"));
        CHECK_EQ(c_t_num(info, "duration"), 30.0);  // 10+20 EXTINF
        CHECK(c_t_arr(info, "formats") >= 2);       // hls + dash
        // thumbnails: cover + 001 + 002 (003 has no image name)
        CHECK_EQ(c_t_arr(info, "thumbnails"), size_t(3));
        CHECK_EQ(c_t_str(c_t_at(info, "thumbnails", 0), "id"),
                 std::string("cover"));
        CHECK_EQ(c_t_str(c_t_at(info, "thumbnails", 1), "url"),
                 std::string("https://cdn.slideslive.com/data/"
                             "presentations/38902413/slides/big/s1.jpg"));
        CHECK_EQ(c_t_str(c_t_at(info, "thumbnails", 2), "url"),
                 std::string("https://cdn.slideslive.com/data/"
                             "presentations/38902413/slides/big/s2.jpg"));
        // chapters: 1-based, start times 0/1/3
        CHECK_EQ(c_t_arr(info, "chapters"), size_t(3));
        CHECK_EQ(c_t_str(c_t_at(info, "chapters", 0), "title"),
                 std::string("Slide 001"));
        CHECK_EQ(c_t_num(c_t_at(info, "chapters", 1), "start_time"),
                 1.0);
        CHECK_EQ(c_t_num(c_t_at(info, "chapters", 2), "start_time"),
                 3.0);
        // subtitles: en x2 (second has no language), de skipped
        const Value* subs = info.find("subtitles");
        CHECK(subs != nullptr && subs->find("en") != nullptr);
        CHECK_EQ(subs->find("en")->as_array().size(), size_t(2));
        CHECK(subs->find("de") == nullptr);
    }
    // slideslive: url service + XML slides (0-based) + live +
    // meta title fallback.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "SlidesLive")->real_extract(
            "https://slideslive.com/38911111", ctx);
        CHECK_EQ(c_t_str(info, "url"),
                 std::string("https://example.com/direct.mp4"));
        CHECK(!c_t_has(info, "formats"));
        CHECK(c_t_bool(info, "is_live"));
        CHECK_EQ(c_t_str(info, "title"), std::string("Meta Title"));
        CHECK_EQ(c_t_arr(info, "thumbnails"), size_t(2));
        CHECK_EQ(c_t_str(c_t_at(info, "thumbnails", 0), "id"),
                 std::string("000"));  // upstream 0-based bug
        CHECK_EQ(c_t_str(c_t_at(info, "thumbnails", 0), "url"),
                 std::string("https://cdn.slideslive.com/data/"
                             "presentations/38911111/slides/big/"
                             "slideA.jpg"));
        CHECK_EQ(c_t_str(c_t_at(info, "thumbnails", 1), "id"),
                 std::string("001"));
        CHECK_EQ(c_t_arr(info, "chapters"), size_t(2));
        CHECK_EQ(c_t_str(c_t_at(info, "chapters", 0), "title"),
                 std::string("Slide 000"));
        CHECK_EQ(c_t_num(c_t_at(info, "chapters", 1), "start_time"),
                 5.0);
    }
    // slideslive: vimeo / youtube transparent.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "SlidesLive")->real_extract(
            "https://slideslive.com/embed/presentation/38922222", ctx);
        CHECK_EQ(c_t_str(info, "_type"), std::string("url_transparent"));
        CHECK_EQ(c_t_str(info, "ie_key"), std::string("Vimeo"));
        CHECK_EQ(c_t_str(info, "display_id"), std::string("38922222"));
        CHECK(c_t_contains(c_t_str(info, "url"),
                           "player.vimeo.com/video/12345"));
        CHECK(c_t_contains(c_t_str(info, "url"), "referer"));  // smuggled

        auto ctx2 = c_t_ctx();
        Value info2 = c_t_find(extractors, "SlidesLive")->real_extract(
            "https://slideslive.com/38933333", ctx2);
        CHECK_EQ(c_t_str(info2, "_type"),
                 std::string("url_transparent"));
        CHECK_EQ(c_t_str(info2, "ie_key"), std::string("Youtube"));
        CHECK_EQ(c_t_str(info2, "url"),
                 std::string("https://www.youtube.com/watch?v=abc"));
    }
    // slideslive: video slides -> playlist.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "SlidesLive")->real_extract(
            "https://slideslive.com/38944444", ctx);
        CHECK(c_t_seen_any("slides_video_service_data"));
        CHECK(c_t_seen_any("q:videos=slidevid1,999"));
        CHECK(c_t_seen_any("cdn2.example.com/slidevid1/master.m3u8"));
        CHECK_EQ(c_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(c_t_str(info, "id"), std::string("38944444-playlist"));
        CHECK_EQ(c_t_str(info, "title"),
                 std::string("Video Slides Talk"));
        CHECK_EQ(c_t_arr(info, "entries"), size_t(2));
        CHECK_EQ(c_t_str(c_t_at(info, "entries", 0), "id"),
                 std::string("38944444"));
        const Value& slide_entry = c_t_at(info, "entries", 1);
        CHECK_EQ(c_t_str(slide_entry, "id"),
                 std::string("38944444-002"));
        CHECK_EQ(c_t_str(slide_entry, "title"),
                 std::string("Video Slides Talk - Slide 002"));
        CHECK_EQ(c_t_num(slide_entry, "duration"), 3.0);
        CHECK(c_t_arr(slide_entry, "formats") >= 1);
    }
    // slideslive: domain_not_allowed retry / no domain / no
    // token / unknown service.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "SlidesLive")->real_extract(
            "https://slideslive.com/embed/presentation/999000", ctx);
        CHECK_EQ(c_t_str(info, "title"), std::string("Embed Only"));
        CHECK(c_t_seen_any("h:Referer=https://example.org/"));
        CHECK(c_t_seen_any("h:Origin=https://example.org"));
        CHECK_EQ(c_t_seen_count("embed/presentation/999000"), 2);

        auto ctx2 = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "SlidesLive")->real_extract(
            "https://slideslive.com/embed/presentation/888000", ctx2));
        auto ctx3 = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "SlidesLive")->real_extract(
            "https://slideslive.com/embed/777000", ctx3));
        auto ctx4 = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "SlidesLive")->real_extract(
            "https://slideslive.com/666000", ctx4));
    }
    // slideslive: embed_parent_url/origin forwarded as headers.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "SlidesLive")->real_extract(
            "https://slideslive.com/embed/presentation/38922222"
            "?embed_parent_url=https%3A%2F%2Fexample.com%2Ftalk"
            "&embed_container_origin=https%3A%2F%2Fexample.com",
            ctx);
        CHECK_EQ(c_t_str(info, "ie_key"), std::string("Vimeo"));
        CHECK(c_t_seen_any("h:Referer=https://example.com/talk"));
        CHECK(c_t_seen_any("h:Origin=https://example.com"));
        CHECK(c_t_seen_any("q:embed_parent_url=https://example.com/talk"));
    }
}

#ifdef BATCH6_C_STANDALONE_MAIN
int main() {
    test_batch6_c();
    return test_finish("batch6_c");
}
#endif

namespace ytdlp {
void register_roosterteeth_spwn_teachable_teamcoco_wrestleuniverse_amp_anvato_aws_caracoltv_common_daum_go_goplay_naver_reddit_rtp_slideslive_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

int main() {
    test_batch6_a();
    test_batch6_b();
    test_batch6_c();
    std::vector<std::shared_ptr<InfoExtractor>> all;
    ytdlp::register_roosterteeth_spwn_teachable_teamcoco_wrestleuniverse_amp_anvato_aws_caracoltv_common_daum_go_goplay_naver_reddit_rtp_slideslive_extractors(all);
    CHECK_EQ(all.size(), size_t(20));
    CHECK_EQ(all.back()->ie_key(), std::string("UnsupportedURL"));
    return test_finish("extractors_roosterteeth_spwn_teachable_teamcoco_wrestleuniverse_amp_anvato_aws_caracoltv_common_daum_go_goplay_naver_reddit_rtp_slideslive");
}
