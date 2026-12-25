// Tests for name-based batch 7: stageplus + thechosen
// (TheChosenGroup only) + tumblr. Canned fixtures only; no real
// site is contacted. Fixtures mirror
// oracle_stageplus_thechosen_tumblr.py.
#include "extractors_stageplus_thechosen_tumblr.hpp"

// DRAFT tests for batch7 part: stageplus.py
// (StagePlusVODConcert only). Canned fixtures only; no real
// site is contacted. Fixtures/expected values mirror
// stageplus_oracle.py.
//
// Coordinator: paste into the batch7 test file as a
// self-contained section (all names sp_-prefixed to avoid
// collisions with other parts) and call test_batch7_stageplus()
// from main(). Registration: single extractor, host+path
// specific; only ordering requirement is before Generic /
// UnsupportedURL. Do not sort by ie_key.
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH7_STAGEPLUS_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests stageplus_draft.cpp stageplus_draft_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch7_stageplus
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in stageplus_draft.cpp (coordinator: group header).
void register_batch7_stageplus_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool sp_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool sp_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string sp_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double sp_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1;
}
static size_t sp_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& sp_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}
static std::string sp_t_str_at(const Value& v, const char* k, size_t i) {
    const Value& e = sp_t_at(v, k, i);
    return e.is_string() ? e.as_string() : std::string();
}

static std::vector<std::string> sp_seen;
static int sp_t_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : sp_seen)
        if (sp_t_contains(u, sub)) ++n;
    return n;
}
static bool sp_t_seen_any(const std::string& sub) {
    return sp_t_seen_count(sub) > 0;
}

static const char* kSpMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\",NAME=\"English\","
    "DEFAULT=YES,AUTOSELECT=YES,FORCED=NO,LANGUAGE=\"en\","
    "URI=\"subs-en.m3u8\"\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/hls/720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/hls/360.m3u8\n";

// Main concert fixture (mirrors stageplus_oracle.py MAIN_NODE).
// performanceWorks: pw1 valid, then three filtered out (empty
// id / bad stream url / missing stream), then pw2 minimal valid.
// track_number must number only the survivors: pw1=1, pw2=2.
static const char* kSpMainGraphql = R"J({"data":{"node":{
  "title":"Concert Title","shortDescription":"Desc",
  "artists":{"edges":[{"node":{"name":"Yuja Wang"}},{"node":{"name":"Lorenzo Viotti"}},{"node":{}},{"node":{"name":null}}]},
  "archiveReleaseDate":"2023-03-31","productionDate":"2021-07-09",
  "pictures":[{"url":"https://img.example.com/1.jpg","name":"cover","type":"landscape"},
              {"url":"not a url","name":"bad"},
              {"url":"https://img.example.com/2.jpg"},
              {"name":"nourl"}],
  "performanceWorks":[
    {"id":"performance_work_pw1","duration":2207,
     "stream":{"url":"https://cdn.example.com/pw1.m3u8"},
     "cuePoints":[{"mark":0,"title":"Intro"},{"mark":"bad","title":"Bad"},
                  {"mark":"12.5","title":"Mid"},{"mark":60}],
     "artists":{"edges":[{"node":{"name":"Yuja Wang"}},{"node":{}}]},
     "work":{"title":"Piano Concerto No. 2",
             "composers":[{"name":"Sergei Rachmaninoff"},{}],
             "genre":{"title":"Instrumental Concerto"}}},
    {"id":"","stream":{"url":"https://cdn.example.com/skip1.m3u8"}},
    {"id":"performance_work_badurl","stream":{"url":"bad"}},
    {"id":"performance_work_nostream"},
    {"id":"performance_work_pw2",
     "stream":{"url":"https://cdn.example.com/pw2.m3u8"}}
  ]}}})J";

static ExtractContext sp_t_ctx() {
    sp_seen.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        std::string log = u + "|vid=" + req.video_id.value_or("");
        if (req.data) log += "|data=" + *req.data;
        for (const auto& [k, v] : req.query)
            log += "|q:" + k + "=" + v;
        for (const auto& [k, v] : req.headers)
            log += "|h:" + k + "=" + v;
        sp_seen.push_back(log);
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return sp_t_contains(u, sub);
        };
        std::string data = req.data.value_or("");

        if (has("cdn.example.com/broken.m3u8")) return std::nullopt;
        if (has("cdn.example.com/") && has(".m3u8"))
            return mk(kSpMasterM3u8);

        if (has("audience.api.stageplus.io/graphql")) {
            if (sp_t_contains(data, "vod_concert_MAIN"))
                return mk(kSpMainGraphql);
            if (sp_t_contains(data, "vod_concert_EMPTY"))
                return mk(R"J({"data":{"node":{"title":"Empty Concert","performanceWorks":[],"pictures":[]}}})J");
            if (sp_t_contains(data, "vod_concert_NOWORKS"))
                return mk(R"J({"data":{"node":{"title":"No Works","shortDescription":123,"archiveReleaseDate":"not a date","productionDate":12345,"artists":{"edges":[]}}}})J");
            if (sp_t_contains(data, "vod_concert_NONODE"))
                return mk(R"J({"data":{"node":null}})J");
            if (sp_t_contains(data, "vod_concert_NODATA"))
                return mk(R"J({"errors":[{"message":"nope"}]})J");
            if (sp_t_contains(data, "vod_concert_BROKENHLS"))
                return mk(R"J({"data":{"node":{"title":"Broken","performanceWorks":[{"id":"performance_work_broken","stream":{"url":"https://cdn.example.com/broken.m3u8"}}]}}})J");
            if (sp_t_contains(data, "vod_concert_MANY")) {
                // 1005 valid works -> safety cap keeps 1000.
                std::string s =
                    "{\"data\":{\"node\":{\"title\":\"Many\","
                    "\"performanceWorks\":[";
                for (int i = 0; i < 1005; ++i) {
                    if (i) s += ",";
                    s += "{\"id\":\"performance_work_m" +
                         std::to_string(i) +
                         "\",\"stream\":{\"url\":\"https://cdn."
                         "example.com/m.m3u8\"}}";
                }
                s += "]}}}";
                return mk(s);
            }
            return std::nullopt;  // vod_concert_FAIL and anything else
        }
        return std::nullopt;
    };
    return make_context(fetch);
}

static std::shared_ptr<InfoExtractor> sp_t_ie() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_batch7_stageplus_extractors(out);
    return out.empty() ? nullptr : out[0];
}

void test_batch7_stageplus() {
    // ---- registration / suitable / match_id ----
    std::vector<std::shared_ptr<InfoExtractor>> reg;
    register_batch7_stageplus_extractors(reg);
    CHECK_EQ(reg.size(), (size_t)1);
    auto ie = sp_t_ie();
    CHECK(ie != nullptr);
    CHECK_EQ(ie->ie_key(), std::string("StagePlusVODConcert"));
    CHECK(ie->working());
    CHECK(ie->suitable(
        "https://www.stage-plus.com/video/vod_concert_ABC123"));
    CHECK(ie->suitable(
        "https://stage-plus.com/video/vod_concert_ABC123"));
    CHECK(ie->suitable(
        "http://www.stage-plus.com/video/vod_concert_ABC123"));
    // re.match semantics: trailing path still matches, id stops
    // at the first non-word character.
    CHECK(ie->suitable(
        "https://www.stage-plus.com/video/vod_concert_ABC123/extra"));
    CHECK_EQ(ie->match_id(
                 "https://www.stage-plus.com/video/vod_concert_ABC123-x")
                 .value_or(""),
             std::string("vod_concert_ABC123"));
    CHECK(!ie->suitable("https://www.stage-plus.com/video/abc123"));
    CHECK(!ie->suitable(
        "https://www.stage-plus.com/live/vod_concert_ABC123"));
    CHECK(!ie->suitable(
        "https://evil-stage-plus.com/video/vod_concert_ABC123"));
    CHECK(!ie->suitable(
        "https://www.stage-plus.com.evil.com/video/vod_concert_ABC123"));
    CHECK(!ie->suitable(
        "https://www.example.com/video/vod_concert_ABC123"));

    // ---- main concert ----
    {
        auto ctx = sp_t_ctx();
        Value r = ie->real_extract(
            "https://www.stage-plus.com/video/vod_concert_MAIN", ctx);
        CHECK_EQ(sp_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(sp_t_str(r, "id"), std::string("vod_concert_MAIN"));
        CHECK_EQ(sp_t_str(r, "title"), std::string("Concert Title"));
        CHECK_EQ(sp_t_str(r, "description"), std::string("Desc"));
        CHECK_EQ(sp_t_arr(r, "artists"), (size_t)2);
        CHECK_EQ(sp_t_str_at(r, "artists", 0), std::string("Yuja Wang"));
        CHECK_EQ(sp_t_str_at(r, "artists", 1),
                 std::string("Lorenzo Viotti"));
        CHECK_EQ(sp_t_num(r, "timestamp"), 1680220800.0);
        CHECK_EQ(sp_t_num(r, "release_timestamp"), 1625788800.0);
        // Thumbnails: bad-url and no-url pictures filtered; the
        // nameless picture keeps url only (id dropped).
        CHECK_EQ(sp_t_arr(r, "thumbnails"), (size_t)2);
        const Value& th0 = sp_t_at(r, "thumbnails", 0);
        CHECK_EQ(sp_t_str(th0, "id"), std::string("cover"));
        CHECK_EQ(sp_t_str(th0, "url"),
                 std::string("https://img.example.com/1.jpg"));
        const Value& th1 = sp_t_at(r, "thumbnails", 1);
        CHECK(!sp_t_has(th1, "id"));
        CHECK_EQ(sp_t_str(th1, "url"),
                 std::string("https://img.example.com/2.jpg"));

        CHECK_EQ(sp_t_arr(r, "entries"), (size_t)2);
        const Value& e0 = sp_t_at(r, "entries", 0);
        CHECK_EQ(sp_t_str(e0, "id"),
                 std::string("performance_work_pw1"));
        CHECK_EQ(sp_t_str(e0, "title"),
                 std::string("Piano Concerto No. 2"));
        CHECK_EQ(sp_t_str(e0, "track"),
                 std::string("Piano Concerto No. 2"));
        CHECK_EQ(sp_t_num(e0, "track_number"), 1.0);
        CHECK_EQ(sp_t_num(e0, "duration"), 2207.0);
        CHECK_EQ(sp_t_str(e0, "album"), std::string("Concert Title"));
        // Upstream singular-'artist' bug replicated: no
        // album_artists even though metadata has artists.
        CHECK(!sp_t_has(e0, "album_artists"));
        // Metadata inherited, work artists override concert artists.
        CHECK_EQ(sp_t_str(e0, "description"), std::string("Desc"));
        CHECK_EQ(sp_t_num(e0, "timestamp"), 1680220800.0);
        CHECK_EQ(sp_t_num(e0, "release_timestamp"), 1625788800.0);
        CHECK_EQ(sp_t_arr(e0, "artists"), (size_t)1);
        CHECK_EQ(sp_t_str_at(e0, "artists", 0),
                 std::string("Yuja Wang"));
        CHECK_EQ(sp_t_arr(e0, "composers"), (size_t)1);
        CHECK_EQ(sp_t_str_at(e0, "composers", 0),
                 std::string("Sergei Rachmaninoff"));
        CHECK_EQ(sp_t_str(e0, "genre"),
                 std::string("Instrumental Concerto"));
        // Chapters: bad mark filtered, string mark coerced,
        // missing title dropped.
        CHECK_EQ(sp_t_arr(e0, "chapters"), (size_t)3);
        const Value& ch0 = sp_t_at(e0, "chapters", 0);
        CHECK_EQ(sp_t_str(ch0, "title"), std::string("Intro"));
        CHECK_EQ(sp_t_num(ch0, "start_time"), 0.0);
        const Value& ch1 = sp_t_at(e0, "chapters", 1);
        CHECK_EQ(sp_t_str(ch1, "title"), std::string("Mid"));
        CHECK_EQ(sp_t_num(ch1, "start_time"), 12.5);
        const Value& ch2 = sp_t_at(e0, "chapters", 2);
        CHECK(!sp_t_has(ch2, "title"));
        CHECK_EQ(sp_t_num(ch2, "start_time"), 60.0);
        // Formats/subtitles from the canned master playlist.
        CHECK_EQ(sp_t_arr(e0, "formats"), (size_t)2);
        const Value& f0 = sp_t_at(e0, "formats", 0);
        CHECK_EQ(sp_t_str(f0, "ext"), std::string("mp4"));
        CHECK_EQ(sp_t_str(f0, "protocol"),
                 std::string("m3u8_native"));
        CHECK(sp_t_contains(sp_t_str(f0, "format_id"), "hls"));
        CHECK(sp_t_has(e0, "subtitles"));
        const Value* subs = e0.find("subtitles");
        CHECK(subs && subs->find("en") != nullptr);
        if (subs && subs->find("en") &&
            !subs->find("en")->as_array().empty())
            CHECK(sp_t_contains(
                sp_t_str(subs->find("en")->as_array()[0], "url"),
                "subs-en.m3u8"));

        const Value& e1 = sp_t_at(r, "entries", 1);
        CHECK_EQ(sp_t_str(e1, "id"),
                 std::string("performance_work_pw2"));
        CHECK_EQ(sp_t_num(e1, "track_number"), 2.0);
        // Minimal work: concert metadata shows through untouched
        // (absent traverse keys do not erase metadata).
        CHECK_EQ(sp_t_str(e1, "title"), std::string("Concert Title"));
        CHECK_EQ(sp_t_arr(e1, "artists"), (size_t)2);
        CHECK_EQ(sp_t_str(e1, "album"), std::string("Concert Title"));
        CHECK(!sp_t_has(e1, "album_artists"));
        CHECK(!sp_t_has(e1, "track"));
        CHECK(!sp_t_has(e1, "duration"));
        CHECK(!sp_t_has(e1, "chapters"));
        CHECK(!sp_t_has(e1, "composers"));
        CHECK(!sp_t_has(e1, "genre"));
        CHECK_EQ(sp_t_arr(e1, "formats"), (size_t)2);
        CHECK(sp_t_has(e1, "subtitles"));

        // ---- requests made ----
        CHECK_EQ(sp_t_seen_count("audience.api.stageplus.io/graphql"),
                 1);
        CHECK(sp_t_seen_any("vid=vod_concert_MAIN"));
        CHECK(sp_t_seen_any("\"operationName\":\"videoDetailPage\""));
        CHECK(sp_t_seen_any("\"videoId\":\"vod_concert_MAIN\""));
        CHECK(sp_t_seen_any("query videoDetailPage($videoId: ID!"));
        CHECK(sp_t_seen_any("fragment PerformanceWorkFields"));
        CHECK(sp_t_seen_any("fragment VodConcertFields"));
        CHECK(sp_t_seen_any(
            "h:authorization=Bearer PLACEHOLDER_STAGEPLUS_ACCESS_TOKEN"));
        CHECK(sp_t_seen_any("h:content-type=application/json"));
        CHECK(sp_t_seen_any("h:Origin=https://www.stage-plus.com"));
        // Filtered works never fetch their manifests.
        CHECK_EQ(sp_t_seen_count("cdn.example.com/pw1.m3u8"), 1);
        CHECK_EQ(sp_t_seen_count("cdn.example.com/pw2.m3u8"), 1);
        CHECK(!sp_t_seen_any("skip1.m3u8"));
        CHECK(sp_t_seen_any("vid=performance_work_pw1"));
        CHECK(sp_t_seen_any(
            "q:token=PLACEHOLDER_STAGEPLUS_ACCESS_TOKEN"));
    }

    // ---- empty works / pictures: null keys dropped ----
    {
        auto ctx = sp_t_ctx();
        Value r = ie->real_extract(
            "https://www.stage-plus.com/video/vod_concert_EMPTY", ctx);
        CHECK_EQ(sp_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(sp_t_str(r, "id"), std::string("vod_concert_EMPTY"));
        CHECK_EQ(sp_t_str(r, "title"), std::string("Empty Concert"));
        CHECK_EQ(sp_t_arr(r, "entries"), (size_t)0);
        CHECK(!sp_t_has(r, "thumbnails"));
        CHECK(!sp_t_has(r, "description"));
        CHECK(!sp_t_has(r, "artists"));
        CHECK(!sp_t_has(r, "timestamp"));
        CHECK(!sp_t_has(r, "release_timestamp"));
    }

    // ---- missing performanceWorks + mistyped metadata ----
    {
        auto ctx = sp_t_ctx();
        Value r = ie->real_extract(
            "https://www.stage-plus.com/video/vod_concert_NOWORKS",
            ctx);
        CHECK_EQ(sp_t_str(r, "title"), std::string("No Works"));
        CHECK_EQ(sp_t_arr(r, "entries"), (size_t)0);
        // {str} description, unparseable date, numeric date and
        // empty artists edges are all dropped.
        CHECK(!sp_t_has(r, "description"));
        CHECK(!sp_t_has(r, "timestamp"));
        CHECK(!sp_t_has(r, "release_timestamp"));
        CHECK(!sp_t_has(r, "artists"));
        CHECK(!sp_t_has(r, "thumbnails"));
    }

    // ---- safety cap on eager entries ----
    {
        auto ctx = sp_t_ctx();
        Value r = ie->real_extract(
            "https://www.stage-plus.com/video/vod_concert_MANY", ctx);
        CHECK_EQ(sp_t_arr(r, "entries"), (size_t)1000);
        CHECK_EQ(sp_t_num(sp_t_at(r, "entries", 999), "track_number"),
                 1000.0);
    }

    // ---- failures throw (fatal upstream) ----
    {
        auto ctx = sp_t_ctx();
        CHECK_THROWS(ie->real_extract(
            "https://www.stage-plus.com/video/vod_concert_NONODE",
            ctx));
    }
    {
        auto ctx = sp_t_ctx();
        CHECK_THROWS(ie->real_extract(
            "https://www.stage-plus.com/video/vod_concert_NODATA",
            ctx));
    }
    {
        auto ctx = sp_t_ctx();
        CHECK_THROWS(ie->real_extract(
            "https://www.stage-plus.com/video/vod_concert_FAIL", ctx));
    }
    {
        auto ctx = sp_t_ctx();
        CHECK_THROWS(ie->real_extract(
            "https://www.stage-plus.com/video/vod_concert_BROKENHLS",
            ctx));
    }
}


// DRAFT tests for batch7 part thechosen: TheChosenGroupIE
// only (TheChosenIE already registered in group13).
// Canned fixtures only; no real site is contacted.
// Fixtures/expected values mirror thechosen_oracle.py.
//
// Coordinator: paste into the batch7 test file as a
// self-contained section (all names tc_-prefixed) and call
// test_batch7_thechosen() from main().
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH7_THECHOSEN_STANDALONE_MAIN
//     -I<tree>/src -I<tree>/tests thechosen_draft.cpp
//     thechosen_draft_test.cpp -L<tree>/build -lytdlp_cpp
//     -lcrypto -o /tmp/test_batch7_thechosen
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in thechosen_draft.cpp (coordinator: group header).
void register_batch7_thechosen_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool tc_t_contains(const std::string& s,
                          const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string tc_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double tc_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1;
}
static size_t tc_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& tc_t_at(const Value& v, const char* k,
                            size_t i) {
    return v.find(k)->as_array()[i];
}

static std::vector<std::string> tc_seen;
static bool tc_t_seen_any(const std::string& sub) {
    for (const auto& u : tc_seen)
        if (tc_t_contains(u, sub)) return true;
    return false;
}

// Upstream _TESTS group: Season 3, playlist_count 8,
// timestamp 1746203969 == 2025-05-02T16:39:29Z.
static std::string tc_t_main_fixture() {
    std::string edges;
    for (int i = 0; i < 8; ++i) {
        if (i) edges += ",";
        edges += "{\"node\":{\"id\":\"n" + std::to_string(i) +
                 "\",\"contentItem\":{\"videoItem\":{\"id\":\"18468359432" +
                 std::to_string(i) + "\"}}}}";
    }
    return "{\"data\":{\"pageContainer\":{\"id\":\"309237658592\","
           "\"title\":\"Season 3\","
           "\"createdAt\":\"2025-05-02T16:39:29.000Z\","
           "\"updatedAt\":\"2025-05-03T00:00:00Z\","
           "\"itemRefs\":{\"edges\":[" +
           edges + "]}}}}";
}

static ExtractContext tc_t_ctx() {
    tc_seen.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        std::string log = u + "|vid=" + req.video_id.value_or("");
        if (req.data) log += "|data=" + *req.data;
        for (const auto& [k, v] : req.query)
            log += "|q:" + k + "=" + v;
        for (const auto& [k, v] : req.headers)
            log += "|h:" + k + "=" + v;
        tc_seen.push_back(log);
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        if (u != "https://api.frontrow.cc/query")
            return std::nullopt;
        std::string data = req.data.value_or("");
        auto has = [&](const char* sub) {
            return tc_t_contains(data, sub);
        };
        if (has("\"pageContainerID\":\"309237658592\""))
            return mk(tc_t_main_fixture());
        if (has("\"pageContainerID\":\"111\""))
            // Filtering: int id dropped ({str} type filter),
            // missing contentItem / null node / non-video item
            // dropped, empty-string id kept.
            return mk(
                R"J({"data":{"pageContainer":{"title":"Mixed","createdAt":"bad-date","updatedAt":123,"itemRefs":{"edges":[{"node":{"contentItem":{"videoItem":{"id":"aaa"}}}},{"node":{"contentItem":{"videoItem":{"id":123}}}},{"node":{}},{"node":null},{"node":{"contentItem":{}}},{"node":{"contentItem":{"videoItem":{"id":""}}}},{"node":{"contentItem":{"videoItem":{"id":"bbb"}}}}]}}}})J");
        if (has("\"pageContainerID\":\"222\""))
            return mk(R"J({"data":{"pageContainer":null}})J");
        if (has("\"pageContainerID\":\"333\""))
            return mk(R"J({"data":{}})J");  // no pageContainer
        if (has("\"pageContainerID\":\"444\""))
            return mk(R"J({"errors":[{"message":"nope"}]})J");
        if (has("\"pageContainerID\":\"555\""))
            // Non-string title / bad dates dropped (null-drop).
            return mk(
                R"J({"data":{"pageContainer":{"title":5,"createdAt":"2025-01-01T00:00:00+09:00","itemRefs":{"edges":"not-a-list"}}}})J");
        if (has("\"pageContainerID\":\"999\"")) {
            // 600 edges: eager cap is 500 (upstream first=500).
            std::string edges;
            for (int i = 0; i < 600; ++i) {
                if (i) edges += ",";
                edges += "{\"node\":{\"contentItem\":{\"videoItem\":"
                         "{\"id\":\"v" +
                         std::to_string(i) + "\"}}}}";
            }
            return mk("{\"data\":{\"pageContainer\":{\"title\":"
                      "\"Big\",\"itemRefs\":{\"edges\":[" +
                      edges + "]}}}}");
        }
        return std::nullopt;  // fetch failure (fatal)
    };
    return make_context(fetch);
}

static InfoExtractor* tc_t_extractor(
    std::vector<std::shared_ptr<InfoExtractor>>& out) {
    register_batch7_thechosen_extractors(out);
    return out.empty() ? nullptr : out[0].get();
}

void test_batch7_thechosen() {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    InfoExtractor* ie = tc_t_extractor(extractors);

    // Registration: exactly one, ie_key/working, no TheChosen
    // duplicate.
    CHECK_EQ(extractors.size(), size_t(1));
    CHECK_EQ(ie->ie_key(), std::string("TheChosenGroup"));
    CHECK(!ie->working());  // _WORKING=False upstream

    // suitable / match_id: group only, disjoint from TheChosen.
    CHECK(ie->suitable("https://watch.thechosen.tv/group/309237658592"));
    CHECK(ie->suitable("http://www.watch.thechosen.tv/group/42"));
    CHECK_EQ(ie->match_id("https://watch.thechosen.tv/group/309237658592")
                 .value_or(""),
             std::string("309237658592"));
    // re.match semantics: trailing junk after digits still
    // matches, id is the digit run.
    CHECK_EQ(ie->match_id("https://watch.thechosen.tv/group/123abc")
                 .value_or(""),
             std::string("123"));
    CHECK(!ie->suitable("https://watch.thechosen.tv/video/184683594325"));
    CHECK(!ie->suitable("https://watch.thechosen.tv/watch/184683594325"));
    CHECK(!ie->suitable("https://watch.thechosen.tv/group/abc"));
    CHECK(!ie->suitable("https://watch.thechosen.tv/group/"));
    CHECK(!ie->suitable("https://example.com/group/123"));

    // Main fixture (upstream _TESTS shape).
    {
        auto ctx = tc_t_ctx();
        Value info = ie->real_extract(
            "https://watch.thechosen.tv/group/309237658592", ctx);
        CHECK_EQ(tc_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(tc_t_str(info, "id"),
                 std::string("309237658592"));
        CHECK_EQ(tc_t_str(info, "title"), std::string("Season 3"));
        CHECK_EQ(tc_t_num(info, "timestamp"), 1746203969.0);
        CHECK(tc_t_num(info, "modified_timestamp") > 1746203969.0);
        CHECK_EQ(tc_t_arr(info, "entries"), size_t(8));
        const Value& e0 = tc_t_at(info, "entries", 0);
        CHECK_EQ(tc_t_str(e0, "_type"), std::string("url"));
        // Hint reaches the group13 TheChosen registration.
        CHECK_EQ(tc_t_str(e0, "ie_key"), std::string("TheChosen"));
        CHECK_EQ(tc_t_str(e0, "id"), std::string("184683594320"));
        CHECK_EQ(tc_t_str(e0, "url"),
                 std::string("https://watch.thechosen.tv/watch/"
                             "184683594320"));
        CHECK(e0.find("title") == nullptr);
        CHECK_EQ(tc_t_str(tc_t_at(info, "entries", 7), "id"),
                 std::string("184683594327"));
        // Request shape: single POST, GraphQL body, headers.
        CHECK_EQ(tc_seen.size(), size_t(1));
        CHECK(tc_t_seen_any("https://api.frontrow.cc/query"));
        CHECK(tc_t_seen_any("|vid=309237658592"));
        CHECK(tc_t_seen_any(
            "\"operationName\":\"PaginatedStaticPageContainer\""));
        CHECK(tc_t_seen_any("\"channelID\":\"12884901895\""));
        CHECK(tc_t_seen_any("\"first\":500"));
        CHECK(tc_t_seen_any(
            "\"pageContainerID\":\"309237658592\""));
        CHECK(tc_t_seen_any("StaticPageContainer"));
        CHECK(tc_t_seen_any("ItemVideo"));
        CHECK(tc_t_seen_any("|h:content-type=application/json"));
        // Cookie/auth not ported: no authorization header.
        CHECK(!tc_t_seen_any("authorization"));
    }

    // Filtering + bad dates dropped, keys absent (null-drop).
    {
        auto ctx = tc_t_ctx();
        Value info = ie->real_extract(
            "https://watch.thechosen.tv/group/111", ctx);
        CHECK_EQ(tc_t_str(info, "title"), std::string("Mixed"));
        CHECK(info.find("timestamp") == nullptr);
        CHECK(info.find("modified_timestamp") == nullptr);
        CHECK_EQ(tc_t_arr(info, "entries"), size_t(3));
        CHECK_EQ(tc_t_str(tc_t_at(info, "entries", 0), "id"),
                 std::string("aaa"));
        CHECK_EQ(tc_t_str(tc_t_at(info, "entries", 1), "id"),
                 std::string(""));
        CHECK_EQ(tc_t_str(tc_t_at(info, "entries", 1), "url"),
                 std::string("https://watch.thechosen.tv/watch/"));
        CHECK_EQ(tc_t_str(tc_t_at(info, "entries", 2), "id"),
                 std::string("bbb"));
    }

    // Null pageContainer: empty playlist, no metadata keys.
    {
        auto ctx = tc_t_ctx();
        Value info = ie->real_extract(
            "https://watch.thechosen.tv/group/222", ctx);
        CHECK_EQ(tc_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(tc_t_str(info, "id"), std::string("222"));
        CHECK_EQ(tc_t_arr(info, "entries"), size_t(0));
        CHECK(info.find("title") == nullptr);
        CHECK(info.find("timestamp") == nullptr);
        CHECK(info.find("modified_timestamp") == nullptr);
    }

    // Missing pageContainer / missing data / fetch failure:
    // fatal (Python KeyError / download error).
    {
        auto ctx = tc_t_ctx();
        CHECK_THROWS(ie->real_extract(
            "https://watch.thechosen.tv/group/333", ctx));
        auto ctx2 = tc_t_ctx();
        CHECK_THROWS(ie->real_extract(
            "https://watch.thechosen.tv/group/444", ctx2));
        auto ctx3 = tc_t_ctx();
        CHECK_THROWS(ie->real_extract(
            "https://watch.thechosen.tv/group/666", ctx3));
    }

    // Non-string title dropped; tz-aware createdAt parsed;
    // non-list edges -> no entries.
    {
        auto ctx = tc_t_ctx();
        Value info = ie->real_extract(
            "https://watch.thechosen.tv/group/555", ctx);
        CHECK(info.find("title") == nullptr);
        // 2025-01-01T00:00:00+09:00 == 2024-12-31T15:00:00Z
        CHECK_EQ(tc_t_num(info, "timestamp"), 1735657200.0);
        CHECK_EQ(tc_t_arr(info, "entries"), size_t(0));
    }

    // Eager cap: 600 edges -> 500 entries, order preserved.
    {
        auto ctx = tc_t_ctx();
        Value info = ie->real_extract(
            "https://watch.thechosen.tv/group/999", ctx);
        CHECK_EQ(tc_t_arr(info, "entries"), size_t(500));
        CHECK_EQ(tc_t_str(tc_t_at(info, "entries", 499), "id"),
                 std::string("v499"));
    }
}


// DRAFT tests for batch7 part: tumblr.py (TumblrIE only).
// Canned fixtures only; no real site is contacted.
// Fixtures/expected values mirror tumblr_oracle.py.
//
// Coordinator: paste into the batch7 test file as a
// self-contained section (all names tb_-prefixed to avoid
// collisions with other parts) and call test_batch7_tumblr()
// from main(). Registration order: single class, nothing
// load-bearing inside this part; it must precede
// Generic/UnsupportedURL in the whole registry. Do not sort
// by ie_key.
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH7_TUMBLR_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests tumblr_draft.cpp tumblr_draft_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_tumblr
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in tumblr_draft.cpp (coordinator: group header).
void register_batch7_tumblr_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool tb_t_contains(const std::string& s,
                          const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool tb_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string tb_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double tb_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1;
}
static size_t tb_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& tb_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

static std::vector<std::string> tb_seen;
static std::vector<std::string> tb_warnings;
// 0 = login page carries an API_TOKEN, 1 = page without one,
// 2 = login page fetch fails.
static int tb_login_mode = 0;

static int tb_t_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : tb_seen)
        if (tb_t_contains(u, sub)) ++n;
    return n;
}
static bool tb_t_seen_any(const std::string& sub) {
    return tb_t_seen_count(sub) > 0;
}
static bool tb_t_warned(const std::string& sub) {
    for (const auto& w : tb_warnings)
        if (tb_t_contains(w, sub)) return true;
    return false;
}

// API payload wrapper: response.timeline.elements[0] = post.
static std::string tb_t_api(const std::string& post_json) {
    return "{\"response\":{\"timeline\":{\"elements\":[" + post_json +
           "]}}}";
}

static ExtractContext tb_t_ctx(
    const Value& params = Value::object({}), int login_mode = 0) {
    tb_seen.clear();
    tb_warnings.clear();
    tb_login_mode = login_mode;
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        std::string log = u + "|vid=" + req.video_id.value_or("");
        if (req.data) log += "|data=" + *req.data;
        for (const auto& [k, v] : req.query)
            log += "|q:" + k + "=" + v;
        for (const auto& [k, v] : req.headers)
            log += "|h:" + k + "=" + v;
        tb_seen.push_back(log);
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto mk_final = [&](const std::string& c,
                            const std::string& final_url) {
            return FetchResult{c, final_url};
        };
        auto has = [&](const char* sub) {
            return tb_t_contains(u, sub);
        };

        // --- pre-login token scrape ---
        if (u == "https://www.tumblr.com/login") {
            if (tb_login_mode == 2) return std::nullopt;
            if (tb_login_mode == 1)
                return mk("<html>login, no token here</html>");
            return mk(
                "<html><script>{\"API_TOKEN\": \"TOK123abc\"}"
                "</script></html>");
        }

        // --- permalink API ---
        if (has("/api/v2/blog/alpha/posts/111/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Alpha Summary","reblogged_root_name":"rootblog","blog_name":"alpha","like_count":42,"reblog_count":7,"tags":["one","two"],"is_nsfw":false,"timestamp":1700000000,"trail":[{"post":{"timestamp":1600000000},"content":[{"type":"text","text":"First line"},{"type":"video","provider":"tumblr","media":{"url":"https://cdn.example.com/alpha.mp4","width":640,"height":360},"poster":[{"url":"https://img.example.com/poster.jpg"}]},{"type":"text","text":"Second line"}]}]})J"));
        if (has("/api/v2/blog/beta/posts/222/permalink"))
            return mk(tb_t_api(
                R"J({"blog_name":"beta","content":[{"type":"video","media":{}}]})J"));
        if (has("/api/v2/blog/epsilon/posts/555/permalink"))
            return mk(tb_t_api(
                R"J({"blog_name":"epsilon","content":[{"type":"text","text":"Dash text"},{"type":"video","provider":"youtube","url":"https://www.youtube.com/watch?v=abc123"}]})J"));
        if (has("/api/v2/blog/zeta/posts/666/permalink"))
            return mk(tb_t_api(
                R"J({"blog_name":"zeta","content":[{"type":"video","provider":"tumblr","media":{}}]})J"));
        if (has("/api/v2/blog/eta/posts/777/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Eta","blog_name":"eta","content":[{"type":"video","provider":"youtube","url":"https://www.youtube.com/watch?v=yt1"},{"type":"audio","provider":"bandcamp","url":"https://artist.bandcamp.com/album/x"},{"type":"audio","provider":"soundcloud","url":"https://soundcloud.com/a/b"},{"type":"video","provider":"instagram","url":"https://www.instagram.com/p/xyz/"},{"type":"video","provider":"vimeo","url":"https://vimeo.com/12345"},{"type":"video","provider":"dailymotion","url":"https://www.dailymotion.com/video/x1"},{"type":"video","provider":"tiktok","url":"https://www.tiktok.com/@a/video/1"},{"type":"video","provider":"twitch_live","url":"https://www.twitch.tv/someone"},{"type":"video","provider":"myspace","url":"https://example.com/myspace.mp4"},{"type":"audio","provider":"spotify","url":"https://open.spotify.com/track/1"},{"type":"video","provider":"tumblr","media":{"url":"https://cdn.example.com/eta.mp4"}}]})J"));
        if (has("/api/v2/blog/theta/posts/888/permalink"))
            return mk(tb_t_api(
                R"J({"blog_name":"theta","content":[{"type":"audio","provider":"spotify","url":"https://open.spotify.com/track/2"}]})J"));
        if (has("/api/v2/blog/iota/posts/999/permalink"))
            return mk(tb_t_api(
                R"J({"blog_name":"iota","content":[{"type":"text","text":"words"},{"type":"video","provider":"myspace"}]})J"));
        if (has("/api/v2/blog/autumn/posts/1010/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Autumn","blog_name":"autumn","content":[{"type":"video","provider":"tumblr","media":{"url":"https://cdn.example.com/autumn.mp4"}}]})J"));
        if (has("/api/v2/blog/lambda/posts/1111/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Lambda","blog_name":"lambda","content":[{"type":"video","media":{"url":"https://cdn.example.com/lambda.mp4"}}]})J"));
        if (has("/api/v2/blog/otherblog/posts/1212/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Other","blog_name":"otherblog","content":[{"type":"video","media":{"url":"https://cdn.example.com/other.mp4"}}]})J"));
        if (has("/api/v2/blog/mu/posts/1313/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"","blog_name":"mu","like_count":"55","reblog_count":"bad","tags":["keep",3,null,"","also"],"is_nsfw":1,"timestamp":1700001111,"trail":[{"post":{"timestamp":"bad"},"content":[{"type":"text","text":"Trail text"}]}],"content":[{"type":"text","text":"Root text"},{"type":"video","provider":"tumblr","media":{"url":"https://cdn.example.com/mu.mp4"}}]})J"));
        if (has("/api/v2/blog/nu/posts/1414/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Nu","blog_name":"nu","content":[{"type":"video","provider":"tumblr","media":{"url":"https://cdn.example.com/nu.mp4"}}]})J"));
        if (has("/api/v2/blog/xi/posts/1515/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Xi","blog_name":"xi","content":[{"type":"video","provider":"tumblr","media":{"url":"https://cdn.example.com/xi.mp4"}}]})J"));
        if (has("/api/v2/blog/omicron/posts/1616/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Omicron","blog_name":"omicron","content":[{"type":"video","provider":"tumblr","media":{"url":"https://cdn.example.com/first.mp4"},"poster":[{"url":"https://img.example.com/first.jpg"}]},{"type":"audio","provider":"tumblr","media":{"url":"https://cdn.example.com/second.mp3"},"poster":[{"url":"not a url"}]},{"type":"audio","provider":"youtube","url":"https://www.youtube.com/watch?v=after","poster":[{"url":"https://img.example.com/last.jpg"}]}]})J"));
        if (has("/api/v2/blog/pi/posts/1717/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Pi","blog_name":"pi","content":[{"type":"video","provider":"tumblr","media":{"url":"https://cdn.example.com/pi.mp4"}}]})J"));
        if (has("/api/v2/blog/sigma/posts/1919/permalink"))
            return std::nullopt;  // API failure, fatal=False
        if (has("/api/v2/blog/upsilon/posts/2121/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Upsilon","blog_name":"upsilon","is_nsfw":"yes","content":[{"type":"text","text":""},{"type":"video","provider":"tumblr","media":{"url":"https://cdn.example.com/upsilon.mp4"}}]})J"));
        if (has("/api/v2/blog/phi/posts/2222/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Phi","blog_name":"phi","content":[{"type":"video","provider":"tumblr","media":{"url":"https://cdn.example.com/phi.mp4"}}]})J"));
        if (has("/api/v2/blog/chi/posts/2323/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Chi","blog_name":"chi","content":[{"type":"audio","provider":"spotify","url":"https://open.spotify.com/track/3"},{"type":"video","provider":"myspace","url":"https://example.com/chi.mp4"},{"type":"video","provider":"youtube","url":"https://www.youtube.com/watch?v=chi"}]})J"));
        if (has("/api/v2/blog/psi/posts/2424/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Psi","blog_name":"psi","tags":{"a":"t1","b":2,"c":"t2"},"content":{"x":{"type":"text","text":"Dict text"},"y":{"type":"video","provider":"tumblr","media":{"url":"https://cdn.example.com/psi.mp4"}},"z":{}}})J"));
        if (has("/api/v2/blog/omega/posts/2525/permalink"))
            return mk(tb_t_api(
                R"J({"summary":"Omega","blog_name":"omega","content":[{"type":"video","provider":"tumblr","media":{"url":12345,"width":"abc","height":0}}]})J"));
        if (has("/api/v2/blog/")) return mk(tb_t_api("{}"));

        // --- iframe pages ---
        if (has("www.tumblr.com/video/alpha/111/"))
            return mk(
                "<html><div data-crt-options='{\"duration\":127,"
                "\"hdUrl\":\"https://cdn.example.com/alpha_720.mp4\"}'>"
                "</div><video><source src=\"https://cdn.example.com/alpha_360.mp4\">"
                "</video></html>");
        if (has("www.tumblr.com/video/gamma/333/"))
            return mk(
                "<html><div data-crt-options='{\"duration\": 9, "
                "\"hdUrl\": \"https://cdn.example.com/gamma_480.mp4\"}'>"
                "</div></html>");
        if (has("www.tumblr.com/video/nu/1414/"))
            return mk(
                "<html><div data-crt-options='{\"duration\": 42}'>"
                "</div><video><source src='https://cdn.example.com/nu_360.mp4'>"
                "</video></html>");
        if (has("www.tumblr.com/video/xi/1515/"))
            return mk(
                "<html><div data-crt-options='{not json}'>"
                "</div></html>");
        if (has("www.tumblr.com/video/pi/1717/"))
            return mk(
                "<html><div data-crt-options='{\"duration\": 5, "
                "\"hdUrl\": \"https://cdn.example.com/pi_720.mp4?token=x\"}'>"
                "</div><video><source src='https://cdn.example.com/pi_360.mp4'>"
                "</video></html>");
        if (has("www.tumblr.com/video/rho/1818/"))
            return mk(
                "<html><div data-crt-options='{\"hdUrl\": "
                "\"https://cdn.example.com/rho_720.mp4\"}'></div></html>");
        if (has("www.tumblr.com/video/sigma/1919/"))
            return mk(
                "<html><div data-crt-options='{\"duration\": 3, "
                "\"hdUrl\": \"https://cdn.example.com/sigma_720.mp4\"}'>"
                "</div></html>");
        if (has("www.tumblr.com/video/"))
            return mk("<html>iframe</html>");

        // --- post webpages ---
        if (u == "http://alpha.tumblr.com/post/111")
            return mk(
                "<html><head><title>Alpha Page | Tumblr</title>"
                "<meta property=\"og:description\" content=\"og desc\">"
                "<meta property=\"og:image\" content=\"https://img.example.com/og.jpg\">"
                "<meta property=\"og:video\" content=\"https://cdn.example.com/og-alpha.mp4\">"
                "</head><body>"
                "<iframe src='https://www.tumblr.com/video/alpha/111/abc123'></iframe>"
                "</body></html>");
        if (u == "http://beta.tumblr.com/post/222")
            return mk(
                "<html><head><title>Fish &amp; Chips | Tumblr</title>"
                "<meta property=\"og:description\" content=\"beta og desc\">"
                "<meta property=\"og:video\" content=\"https://cdn.example.com/beta-og.mp4\">"
                "<meta property=\"og:video:width\" content=\"854\">"
                "<meta property=\"og:video:height\" content=\"480\">"
                "<meta property=\"og:image\" content=\"https://img.example.com/beta.jpg\">"
                "</head><body>no iframe</body></html>");
        if (u == "http://gamma.tumblr.com/post/333")
            return mk(
                "<html><head><title>Gamma Title</title>"
                "<meta property=\"og:description\" content=\"gamma desc\">"
                "<meta property=\"og:image\" content=\"https://img.example.com/gamma.jpg\">"
                "</head><body>"
                "<iframe src='https://www.tumblr.com/video/gamma/333/xyz'></iframe>"
                "</body></html>");
        if (u == "http://delta.tumblr.com/post/444")
            return mk_final(
                "<html>login required</html>",
                "https://www.tumblr.com/login_required/delta");
        if (u == "http://epsilon.tumblr.com/post/555")
            return mk_final(
                "<html>dashboard</html>",
                "https://www.tumblr.com/blog/view/epsilon/555");
        if (u == "http://zeta.tumblr.com/post/666")
            return mk_final(
                "<html>safe mode</html>",
                "https://www.tumblr.com/safe-mode");
        if (u == "http://nu.tumblr.com/post/1414")
            return mk(
                "<html><body><iframe "
                "src='https://www.tumblr.com/video/nu/1414/abc'>"
                "</iframe></body></html>");
        if (u == "http://xi.tumblr.com/post/1515")
            return mk(
                "<html><body><iframe "
                "src='https://www.tumblr.com/video/xi/1515/abc'>"
                "</iframe></body></html>");
        if (u == "http://pi.tumblr.com/post/1717")
            return mk(
                "<html><body><iframe "
                "src='https://www.tumblr.com/video/pi/1717/abc'>"
                "</iframe></body></html>");
        if (u == "http://rho.tumblr.com/post/1818")
            return mk(
                "<html><head><title>Rho</title></head><body>"
                "<iframe src='https://www.tumblr.com/video/rho/1818/abc'>"
                "</iframe></body></html>");
        if (u == "http://sigma.tumblr.com/post/1919")
            return mk(
                "<html><head><title>Sigma</title>"
                "<meta property=\"og:description\" content=\"sigma desc\">"
                "</head><body>"
                "<iframe src='https://www.tumblr.com/video/sigma/1919/abc'>"
                "</iframe></body></html>");
        if (u == "http://tau.tumblr.com/post/2020")
            return std::nullopt;  // webpage failure is fatal
        if (u == "http://phi.tumblr.com/post/2222")
            return mk(
                "<html><body>"
                "<iframe src=\"https://www.tumblr.com/video/phi/2222/abc\"></iframe>"
                "<iframe src='https://www.tumblr.com/video/other/2222/abc'></iframe>"
                "</body></html>");
        if (u == "http://omega.tumblr.com/post/2525")
            return mk(
                "<html><head>"
                "<meta property=\"og:video:width\" content=\"640\">"
                "<meta property=\"og:video:height\" content=\"360\">"
                "</head><body></body></html>");
        if (has(".tumblr.com/post/"))
            return mk("<html><head><title>Plain</title></head>"
                      "<body></body></html>");
        return std::nullopt;
    };
    WarnFn2 warn = [](const std::string& msg) {
        tb_warnings.push_back(msg);
    };
    return make_context(fetch, params, warn);
}

static InfoExtractor* tb_t_find(
    const std::vector<std::shared_ptr<InfoExtractor>>& extractors,
    const std::string& ie_key) {
    for (const auto& ie : extractors)
        if (ie->ie_key() == ie_key) return ie.get();
    return nullptr;
}

void test_batch7_tumblr() {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_batch7_tumblr_extractors(extractors);
    CHECK_EQ(extractors.size(), size_t(1));
    InfoExtractor* tb = tb_t_find(extractors, "Tumblr");
    CHECK(tb != nullptr);
    CHECK(tb->working());

    // Dispatch / _VALID_URL shapes.
    CHECK(tb->suitable(
        "http://tatianamaslanydaily.tumblr.com/post/54196191430/"
        "orphan-black"));
    CHECK(tb->suitable("https://blog.tumblr.com/video/12345"));
    CHECK(tb->suitable(
        "https://www.tumblr.com/autumnsister/765162750456578048"
        "?source=share"));
    CHECK(tb->suitable("https://my-blog.tumblr.com/post/123#frag"));
    CHECK(!tb->suitable("https://tumblr.com/post/123"));
    CHECK(!tb->suitable("https://blog.tumblr.com/post/abc"));
    CHECK(!tb->suitable("https://blog.tumblr.com/123"));
    CHECK(!tb->suitable("https://example.com/post/123"));
    CHECK_EQ(tb->match_id("https://www.tumblr.com/autumn/1010")
                 .value_or(""),
             std::string("1010"));

    // Native video: API metadata + iframe sd/hd formats.
    {
        auto ctx = tb_t_ctx();
        Value info = tb->real_extract(
            "https://alpha.tumblr.com/post/111/slug", ctx);
        CHECK(tb_t_seen_any("https://www.tumblr.com/login"));
        CHECK(tb_t_seen_any(
            "http://alpha.tumblr.com/post/111|vid=111|"
            "h:User-Agent=WhatsApp/2.0"));
        CHECK(tb_t_seen_any(
            "/api/v2/blog/alpha/posts/111/permalink|vid=111|"
            "h:Authorization=Bearer TOK123abc"));
        CHECK(tb_t_seen_any(
            "www.tumblr.com/video/alpha/111/abc123|vid=111|"
            "h:Referer=http://alpha.tumblr.com/post/111"));
        CHECK_EQ(tb_t_str(info, "id"), std::string("111"));
        CHECK_EQ(tb_t_str(info, "title"),
                 std::string("Alpha Summary"));
        CHECK_EQ(tb_t_str(info, "description"),
                 std::string("First line\n\nSecond line"));
        CHECK_EQ(tb_t_str(info, "uploader_id"),
                 std::string("rootblog"));
        CHECK_EQ(tb_t_str(info, "uploader_url"),
                 std::string("https://rootblog.tumblr.com/"));
        CHECK_EQ(tb_t_num(info, "timestamp"), 1600000000.0);
        CHECK_EQ(tb_t_num(info, "like_count"), 42.0);
        CHECK_EQ(tb_t_num(info, "repost_count"), 7.0);
        CHECK_EQ(tb_t_num(info, "age_limit"), 0.0);
        CHECK_EQ(tb_t_arr(info, "tags"), size_t(2));
        CHECK_EQ(tb_t_str(tb_t_at(info, "tags", 0), ""),
                 std::string(""));  // tags are plain strings
        CHECK(info.find("tags")->as_array()[0].as_string() == "one");
        CHECK_EQ(tb_t_num(info, "duration"), 127.0);
        CHECK_EQ(tb_t_str(info, "thumbnail"),
                 std::string("https://img.example.com/poster.jpg"));
        CHECK(!tb_t_has(info, "_type"));
        CHECK_EQ(tb_t_arr(info, "formats"), size_t(2));
        const Value& sd = tb_t_at(info, "formats", 0);
        CHECK_EQ(tb_t_str(sd, "format_id"), std::string("sd"));
        CHECK_EQ(tb_t_num(sd, "height"), 360.0);
        CHECK_EQ(tb_t_num(sd, "quality"), 0.0);
        const Value& hd = tb_t_at(info, "formats", 1);
        CHECK_EQ(tb_t_str(hd, "format_id"), std::string("hd"));
        CHECK_EQ(tb_t_str(hd, "url"),
                 std::string(
                     "https://cdn.example.com/alpha_720.mp4"));
        CHECK_EQ(tb_t_num(hd, "height"), 720.0);
        CHECK_EQ(tb_t_num(hd, "quality"), 1.0);
    }

    // Fallback format: provider None, og url/dimensions, title
    // from <title>, no description (content exists, no text).
    {
        auto ctx = tb_t_ctx();
        Value info =
            tb->real_extract("https://beta.tumblr.com/post/222", ctx);
        CHECK_EQ(tb_t_str(info, "title"),
                 std::string("Fish & Chips"));
        CHECK(!tb_t_has(info, "description"));
        CHECK_EQ(tb_t_str(info, "uploader_id"), std::string("beta"));
        CHECK_EQ(tb_t_arr(info, "tags"), size_t(0));
        CHECK(!tb_t_has(info, "timestamp"));
        CHECK(!tb_t_has(info, "age_limit"));
        CHECK(!tb_t_has(info, "duration"));
        CHECK_EQ(tb_t_str(info, "thumbnail"),
                 std::string("https://img.example.com/beta.jpg"));
        CHECK_EQ(tb_t_arr(info, "formats"), size_t(1));
        const Value& f = tb_t_at(info, "formats", 0);
        CHECK_EQ(tb_t_str(f, "url"),
                 std::string("https://cdn.example.com/beta-og.mp4"));
        CHECK_EQ(tb_t_num(f, "width"), 854.0);
        CHECK_EQ(tb_t_num(f, "height"), 480.0);
        CHECK(!tb_t_has(f, "format_id"));
    }

    // No token: warn twice (regex miss + failed-token), no API
    // call, og metadata + iframe-only formats (upstream would
    // NameError on the poster leak; og thumbnail here).
    {
        auto ctx = tb_t_ctx(Value::object({}), 1);
        Value info = tb->real_extract(
            "https://gamma.tumblr.com/post/333", ctx);
        CHECK(tb_t_warned("unable to extract API access token"));
        CHECK(tb_t_warned("Failed to get access token"));
        CHECK(!tb_t_seen_any("/api/v2/"));
        CHECK_EQ(tb_t_str(info, "title"),
                 std::string("Gamma Title"));
        CHECK_EQ(tb_t_str(info, "description"),
                 std::string("gamma desc"));
        CHECK(!tb_t_has(info, "uploader_id"));
        CHECK_EQ(tb_t_arr(info, "tags"), size_t(0));
        CHECK_EQ(tb_t_num(info, "duration"), 9.0);
        CHECK_EQ(tb_t_str(info, "thumbnail"),
                 std::string("https://img.example.com/gamma.jpg"));
        CHECK_EQ(tb_t_arr(info, "formats"), size_t(1));
        CHECK_EQ(tb_t_str(tb_t_at(info, "formats", 0), "format_id"),
                 std::string("hd"));
        CHECK_EQ(tb_t_num(tb_t_at(info, "formats", 0), "quality"),
                 0.0);
    }

    // Login page fetch failure: same degradation, one warning.
    {
        auto ctx = tb_t_ctx(Value::object({}), 2);
        Value info =
            tb->real_extract("https://rho.tumblr.com/post/1818", ctx);
        CHECK(tb_t_warned("Failed to get access token"));
        CHECK(!tb_t_warned("unable to extract API access token"));
        CHECK_EQ(tb_t_str(info, "title"), std::string("Rho"));
        CHECK_EQ(tb_t_arr(info, "formats"), size_t(1));
        CHECK(!tb_t_has(info, "duration"));
    }

    // Dashboard-only without token raises before the API call.
    {
        auto ctx = tb_t_ctx(Value::object({}), 1);
        bool threw = false;
        std::string msg;
        try {
            tb->real_extract("https://delta.tumblr.com/post/444",
                             ctx);
        } catch (const ExtractorError& e) {
            threw = true;
            msg = e.msg();
        }
        CHECK(threw);
        CHECK(tb_t_contains(
            msg, "Cannot get data for dashboard-only post"));
        CHECK(!tb_t_seen_any("/api/v2/"));
    }

    // Dashboard-only with token: title falls back to blog,
    // single external entry merged over the info dict.
    {
        auto ctx = tb_t_ctx();
        Value info = tb->real_extract(
            "https://epsilon.tumblr.com/post/555", ctx);
        CHECK_EQ(tb_t_str(info, "id"), std::string("555"));
        CHECK_EQ(tb_t_str(info, "title"), std::string("epsilon"));
        CHECK_EQ(tb_t_str(info, "description"),
                 std::string("Dash text"));
        CHECK_EQ(tb_t_str(info, "_type"), std::string("url"));
        CHECK_EQ(tb_t_str(info, "ie_key"), std::string("Youtube"));
        CHECK_EQ(tb_t_str(info, "url"),
                 std::string(
                     "https://www.youtube.com/watch?v=abc123"));
        CHECK(tb_t_seen_any("/api/v2/blog/epsilon/"));
    }

    // Dashboard-only content without any video url raises.
    {
        auto ctx = tb_t_ctx();
        CHECK_THROWS(
            tb->real_extract("https://zeta.tumblr.com/post/666", ctx));
    }

    // Playlist: every provider, tumblr entry first, spotify
    // ignored with warning, unknown provider entry + warning,
    // bandcamp/soundcloud/unknown have no ie_key.
    {
        auto ctx = tb_t_ctx();
        Value info =
            tb->real_extract("https://eta.tumblr.com/post/777", ctx);
        CHECK_EQ(tb_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(tb_t_str(info, "id"), std::string("777"));
        CHECK_EQ(tb_t_str(info, "title"), std::string("Eta"));
        // 9 external (youtube..myspace) + 1 tumblr; spotify out.
        CHECK_EQ(tb_t_arr(info, "entries"), size_t(10));
        const Value& first = tb_t_at(info, "entries", 0);
        CHECK_EQ(tb_t_str(first, "id"), std::string("777"));
        CHECK_EQ(tb_t_arr(first, "formats"), size_t(1));
        CHECK_EQ(tb_t_str(tb_t_at(first, "formats", 0), "url"),
                 std::string("https://cdn.example.com/eta.mp4"));
        const char* want_ie[] = {"Youtube", "", "", "Instagram",
                                 "Vimeo", "Dailymotion", "TikTok",
                                 "TwitchStream", ""};
        for (size_t i = 0; i < 9; ++i) {
            const Value& e = tb_t_at(info, "entries", i + 1);
            CHECK_EQ(tb_t_str(e, "_type"), std::string("url"));
            CHECK_EQ(tb_t_str(e, "ie_key"),
                     std::string(want_ie[i]));
            CHECK_EQ(tb_t_has(e, "ie_key"), want_ie[i][0] != '\0');
        }
        CHECK(tb_t_warned(
            "Skipped embeds from unsupported providers: spotify"));
        CHECK(tb_t_warned(
            "Unrecognized providers, please report: myspace"));
    }

    // Unsupported provider only: expected error naming it.
    {
        auto ctx = tb_t_ctx();
        bool threw = false;
        std::string msg;
        bool expected = false;
        try {
            tb->real_extract("https://theta.tumblr.com/post/888",
                             ctx);
        } catch (const ExtractorError& e) {
            threw = true;
            msg = e.msg();
            expected = e.expected;
        }
        CHECK(threw);
        CHECK(expected);
        CHECK(tb_t_contains(
            msg, "None of embed providers are supported: spotify"));
    }

    // Unknown provider without url + text only: no formats.
    // With ignore_no_formats_error it warns and returns the
    // playlist-shaped dict with empty entries (upstream flow).
    {
        auto ctx = tb_t_ctx();
        CHECK_THROWS(
            tb->real_extract("https://iota.tumblr.com/post/999", ctx));
        CHECK(tb_t_warned("Unrecognized providers"));

        auto ctx2 = tb_t_ctx(Value::object(
            {{"ignore_no_formats_error", Value(true)}}));
        Value info = tb->real_extract(
            "https://iota.tumblr.com/post/999", ctx2);
        CHECK(tb_t_warned("No video could be found in this post"));
        CHECK_EQ(tb_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(tb_t_arr(info, "entries"), size_t(0));
        CHECK_EQ(tb_t_str(info, "description"),
                 std::string("words"));
    }

    // Ignored + unknown + supported: warnings, single entry.
    {
        auto ctx = tb_t_ctx();
        Value info =
            tb->real_extract("https://chi.tumblr.com/post/2323", ctx);
        CHECK_EQ(tb_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(tb_t_arr(info, "entries"), size_t(2));
        CHECK(tb_t_warned("Skipped embeds from unsupported"));
        CHECK(tb_t_warned("Unrecognized providers"));
    }

    // New URL scheme and the /video/ + /<other>/ quirks.
    {
        auto ctx = tb_t_ctx();
        Value info = tb->real_extract(
            "https://www.tumblr.com/autumn/1010?source=share", ctx);
        CHECK(tb_t_seen_any("http://autumn.tumblr.com/post/1010"));
        CHECK(tb_t_seen_any("/api/v2/blog/autumn/posts/1010/"));
        CHECK_EQ(tb_t_str(info, "title"), std::string("Autumn"));

        auto ctx2 = tb_t_ctx();
        Value info2 = tb->real_extract(
            "https://lambda.tumblr.com/video/1111", ctx2);
        CHECK(tb_t_seen_any("http://lambda.tumblr.com/post/1111"));
        CHECK_EQ(tb_t_str(info2, "title"), std::string("Lambda"));

        auto ctx3 = tb_t_ctx();
        Value info3 = tb->real_extract(
            "https://lambda.tumblr.com/otherblog/1212", ctx3);
        CHECK(tb_t_seen_any(
            "http://otherblog.tumblr.com/post/1212"));
        CHECK_EQ(tb_t_str(info3, "title"), std::string("Other"));
    }

    // Reblog chain: trail+root content both contribute,
    // timestamp falls back past a bad trail value, tags filter
    // to strings ('' kept), is_nsfw=1 means 18, empty summary
    // falls back to the page title, bad counts dropped.
    {
        auto ctx = tb_t_ctx();
        Value info =
            tb->real_extract("https://mu.tumblr.com/post/1313", ctx);
        CHECK_EQ(tb_t_str(info, "title"), std::string("Plain"));
        CHECK_EQ(tb_t_str(info, "description"),
                 std::string("Trail text\n\nRoot text"));
        CHECK_EQ(tb_t_num(info, "timestamp"), 1700001111.0);
        CHECK_EQ(tb_t_num(info, "like_count"), 55.0);
        CHECK(!tb_t_has(info, "repost_count"));
        CHECK_EQ(tb_t_num(info, "age_limit"), 18.0);
        CHECK_EQ(tb_t_arr(info, "tags"), size_t(3));
        CHECK(info.find("tags")->as_array()[1].as_string() == "");
        CHECK_EQ(tb_t_arr(info, "formats"), size_t(1));
    }

    // Iframe duration without hdUrl: fallback format kept,
    // sd source ignored (upstream reads it only with hd).
    {
        auto ctx = tb_t_ctx();
        Value info =
            tb->real_extract("https://nu.tumblr.com/post/1414", ctx);
        CHECK_EQ(tb_t_num(info, "duration"), 42.0);
        CHECK_EQ(tb_t_arr(info, "formats"), size_t(1));
        CHECK_EQ(tb_t_str(tb_t_at(info, "formats", 0), "url"),
                 std::string("https://cdn.example.com/nu.mp4"));
    }

    // Malformed iframe options: ignored, fallback format.
    {
        auto ctx = tb_t_ctx();
        Value info =
            tb->real_extract("https://xi.tumblr.com/post/1515", ctx);
        CHECK(!tb_t_has(info, "duration"));
        CHECK_EQ(tb_t_arr(info, "formats"), size_t(1));
        CHECK_EQ(tb_t_str(tb_t_at(info, "formats", 0), "url"),
                 std::string("https://cdn.example.com/xi.mp4"));
    }

    // Last tumblr/audio fallback wins; poster comes from the
    // last video/audio item overall (the external youtube one).
    {
        auto ctx = tb_t_ctx();
        Value info = tb->real_extract(
            "https://omicron.tumblr.com/post/1616", ctx);
        CHECK_EQ(tb_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(tb_t_arr(info, "entries"), size_t(2));
        const Value& first = tb_t_at(info, "entries", 0);
        CHECK_EQ(tb_t_str(tb_t_at(first, "formats", 0), "url"),
                 std::string("https://cdn.example.com/second.mp3"));
        CHECK_EQ(tb_t_str(first, "thumbnail"),
                 std::string("https://img.example.com/last.jpg"));
        CHECK_EQ(tb_t_str(tb_t_at(info, "entries", 1), "ie_key"),
                 std::string("Youtube"));
    }

    // Height regex anchored at end: query string defeats it.
    {
        auto ctx = tb_t_ctx();
        Value info =
            tb->real_extract("https://pi.tumblr.com/post/1717", ctx);
        CHECK_EQ(tb_t_arr(info, "formats"), size_t(2));
        CHECK_EQ(tb_t_num(tb_t_at(info, "formats", 0), "height"),
                 360.0);
        CHECK(!tb_t_has(tb_t_at(info, "formats", 1), "height"));
        CHECK_EQ(tb_t_num(info, "duration"), 5.0);
    }

    // API failure (fatal=False): og/iframe path, no metadata.
    {
        auto ctx = tb_t_ctx();
        Value info = tb->real_extract(
            "https://sigma.tumblr.com/post/1919", ctx);
        CHECK_EQ(tb_t_str(info, "title"), std::string("Sigma"));
        CHECK_EQ(tb_t_str(info, "description"),
                 std::string("sigma desc"));
        CHECK(!tb_t_has(info, "uploader_id"));
        CHECK_EQ(tb_t_arr(info, "formats"), size_t(1));
        CHECK_EQ(tb_t_num(info, "duration"), 3.0);
    }

    // Webpage failure is fatal.
    {
        auto ctx = tb_t_ctx();
        CHECK_THROWS(
            tb->real_extract("https://tau.tumblr.com/post/2020", ctx));
    }

    // is_nsfw non-bool/0/1: no age_limit. Empty text item:
    // content exists so no og description, join is '' -> none.
    {
        auto ctx = tb_t_ctx();
        Value info = tb->real_extract(
            "https://upsilon.tumblr.com/post/2121", ctx);
        CHECK(!tb_t_has(info, "age_limit"));
        CHECK(!tb_t_has(info, "description"));
        CHECK_EQ(tb_t_arr(info, "formats"), size_t(1));
    }

    // Iframe src must be single-quoted and for this blog/id.
    {
        auto ctx = tb_t_ctx();
        Value info =
            tb->real_extract("https://phi.tumblr.com/post/2222", ctx);
        CHECK(!tb_t_seen_any("www.tumblr.com/video/"));
        CHECK_EQ(tb_t_arr(info, "formats"), size_t(1));
        CHECK_EQ(tb_t_str(tb_t_at(info, "formats", 0), "url"),
                 std::string("https://cdn.example.com/phi.mp4"));
    }

    // Dict-shaped content/tags branch over their values;
    // the empty dict content item is discarded.
    {
        auto ctx = tb_t_ctx();
        Value info =
            tb->real_extract("https://psi.tumblr.com/post/2424", ctx);
        CHECK_EQ(tb_t_str(info, "description"),
                 std::string("Dict text"));
        CHECK_EQ(tb_t_arr(info, "tags"), size_t(2));
        CHECK_EQ(tb_t_arr(info, "formats"), size_t(1));
    }

    // Media quirks: numeric url kept verbatim, truthy bad
    // width blocks the og fallback, falsy height uses og.
    {
        auto ctx = tb_t_ctx();
        Value info = tb->real_extract(
            "https://omega.tumblr.com/post/2525", ctx);
        const Value& f = tb_t_at(info, "formats", 0);
        CHECK_EQ(tb_t_num(f, "url"), 12345.0);
        CHECK(!tb_t_has(f, "width"));
        CHECK_EQ(tb_t_num(f, "height"), 360.0);
    }
}


int main() {
    // Registration set/order: 3 classes, disjoint patterns.
    {
        std::vector<std::shared_ptr<InfoExtractor>> reg;
        register_stageplus_thechosen_tumblr_extractors(reg);
        CHECK_EQ(reg.size(), size_t(3));
        CHECK_EQ(reg[0]->ie_key(), std::string("StagePlusVODConcert"));
        CHECK_EQ(reg[1]->ie_key(), std::string("TheChosenGroup"));
        CHECK_EQ(reg[2]->ie_key(), std::string("Tumblr"));
    }
    test_batch7_stageplus();
    test_batch7_thechosen();
    test_batch7_tumblr();
    return test_finish("test_extractors_stageplus_thechosen_tumblr");
}
