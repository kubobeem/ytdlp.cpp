// Tests for extractors_group40 (RadioFrance + Tencent + ESPN).
// Canned fixtures only; no real site is contacted. Expected values
// from scripts/oracle_group40.py.
#include "extractors_group40.hpp"

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"
#include <cctype>
#include <memory>
#include <string>
#include <vector>

using namespace ytdlp;

// ===== radiofrance tests =====
// DRAFT tests for group40 radiofrance.py portion. Canned fixtures
// only; no real site is contacted. Fixtures/expected values mirror
// group40_draft_radiofrance_oracle.py.
//
// Coordinator: paste into tests/test_extractors_group40.cpp, call
// run_radiofrance_tests() from main(), and (once
// register_radiofrance_extractors is merged into the group40
// registration) optionally switch rf_t_extract() to extract_url();
// the dispatch checks below pin the load-bearing
// FranceCulture-before-RadioFrancePodcast order either way.
// Standalone check used while drafting:
//   g++ -std=c++17 -DRADIOFRANCE40_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests group40_draft_radiofrance.cpp
//     group40_draft_radiofrance_test.cpp -L<tree>/build
//     -lytdlp_cpp -lcrypto -o /tmp/test_radiofrance40



namespace ytdlp {
// Declared in group40_draft_radiofrance.cpp (coordinator: group40
// header).
void register_radiofrance_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp


static bool rf_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool rf_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string rf_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double rf_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static bool rf_t_bool(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_bool() && p->as_bool();
}
static size_t rf_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& rf_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log + warnings (reset by rf_t_ctx()).
static std::vector<std::string> rf_seen_urls;
static std::vector<std::string> rf_warnings;
static int rf_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : rf_seen_urls)
        if (rf_t_contains(u, sub)) ++n;
    return n;
}
static bool rf_warned(const std::string& sub) {
    for (const auto& w : rf_warnings)
        if (rf_t_contains(w, sub)) return true;
    return false;
}

static const char* kRfMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=256000\n"
    "https://cdn.example.com/live-high.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=64000\n"
    "https://cdn.example.com/live-low.m3u8\n";

static ExtractContext rf_t_ctx() {
    rf_seen_urls.clear();
    rf_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k +
                 "=" + v;
        rf_seen_urls.push_back(u);
        auto mk = [&](const char* c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) {
            return rf_t_contains(u, sub);
        };

        // --- manifests ---
        if (has("cdn.example.com/live/master.m3u8"))
            return mk(kRfMasterM3u8);
        // cdn.example.com/live/bad.m3u8 deliberately unserved
        // (fatal=False hls source).

        // --- RadioFrance (maison) ---
        if (has("maison.radiofrance.fr/radiovisions/one-one"))
            return mk(
                "<html><h1>One to one</h1>"
                "<div class=\"bloc_page_wrapper\"><div class=\"text\">"
                "Desc text</div></div>"
                "<div class=\"credit\">&nbsp;&nbsp;&copy;&nbsp;"
                "Thomas H</div>"
                "<div class=\"jp-jplayer audio\" "
                "data-source=\"ogg: 'https://cdn.example.com/a.ogg', "
                "mp3: 'https://cdn.example.com/a.mp3'\">"
                "</div></html>");
        if (has("maison.radiofrance.fr/radiovisions/sparse"))
            return mk(
                "<h1>Sparse</h1><div class=\"jp-jplayer\" "
                "data-source=\"mp3: 'https://cdn.example.com/s.mp3'\">"
                "</div>");
        if (has("maison.radiofrance.fr/radiovisions/broken"))
            return mk("<h1>Broken</h1>");

        // --- FranceCulture ---
        if (has("/franceculture/podcasts/science-en-questions/"
                "la-physique-8440487"))
            return mk(
                "<html><head>"
                "<meta property=\"og:image\" "
                "content=\"https://img.example.com/fc.jpg\">"
                "<meta name=\"description\" content=\"Meta desc\">"
                "<script type=\"application/ld+json\">"
                "{\"@type\": \"AudioObject\", \"contentUrl\": "
                "\"https://cdn.example.com/ep.mp3\", "
                "\"encodingFormat\": \"mp3\", \"duration\": \"45:50\", "
                "\"datePublished\": \"2022-05-14T10:00:00+02:00\"}"
                "</script></head><body>"
                "<h1 itemprop=\"name\">Episode title</h1>"
                "<span class=\"author\">Jane Doe</span>"
                "</body></html>");
        if (has("/franceinter/podcasts/le-7-9/show-1234567"))
            return mk(
                "<html><head>"
                "<meta property=\"og:title\" content=\"OG title\">"
                "<script>{\"@type\":\"AudioObject\",\"contentUrl\":"
                "\"https://cdn.example.com/ep.aac\","
                "\"encodingFormat\":\"aac\"}</script>"
                "</head><body></body></html>");
        if (has("/franceinter/podcasts/x/ep-7654321"))
            return mk(
                "<script>{\"@type\":\"AudioObject\","
                "\"encodingFormat\":\"mp3\"}</script>");

        // --- RadioFranceLive (api/live) ---
        if (has("radiofrance.fr/franceinter/api/live"))
            return mk(R"J({"now":{"media":{"sources":[{"url":"https://cdn.example.com/live/master.m3u8","format":"hls"},{"url":"https://cdn.example.com/live/bad.m3u8","format":"hls"},{"url":"https://cdn.example.com/live.aac","bitrate":128},{"format":"hls"},{"url":""}]}},"visual":{"legend":"France Inter live"}})J");
        if (has("radiofrance.fr/franceculture/api/live"))
            return mk(R"J({"media":{"sources":[{"url":"https://cdn.example.com/fc.aac","bitrate":64}]},"now":{"firstLine":{"title":"First"},"secondLine":{"title":"Second"}}})J");
        if (has("radiofrance.fr/fip/api/live")) return mk("{}");

        // --- RadioFranceLive (substation webpage, JS-ish data) ---
        if (has("radiofrance.fr/mouv/radio-musique-kids-family"))
            return mk(
                "<script>const data = [{data: {webRadioData: "
                "{media: {sources: ["
                "{url: 'https://cdn.example.com/kids.aac'}, "
                "{url: 'https://cdn.example.com/kids2.aac', "
                "bitrate: '64'}]}, "
                "now: {firstLine: {title: 'Kids show'}}, "
                "visual: {legend: ''}}}}];</script>");

        // --- RadioFrancePodcast / Profile metadata (/api/v2.1/path) ---
        if (has("api/v2.1/path") &&
            has("value=/franceinfo/podcasts/le-billet-vert"))
            return mk(R"J({"content":{"id":"uuid-pod","title":"Le billet","standFirst":"Pod desc","visual":{"src":"https://img.example.com/pod.jpg"},"expressions":{"items":[{"path":"franceinfo/podcasts/le-billet-vert/ep1-1234567","title":"Ep1","standFirst":"D1","publishedDate":"1676635200","visual":{"src":"https://img.example.com/e1.jpg"}},{"title":"No path"},{"path":"franceinfo/podcasts/le-billet-vert/ep3-1234569"}],"pagination":{"next":"cursor2"}}}})J");
        if (has("api/v2.1/path") &&
            has("value=/franceinfo/podcasts/loop-show"))
            return mk(R"J({"content":{"id":"loop-id","title":"Loop","expressions":{"items":[{"path":"franceinfo/podcasts/loop-show/ep-1111111"}],"pagination":{"next":"again"}}}})J");
        if (has("api/v2.1/path") &&
            has("value=/franceinfo/podcasts/no-content"))
            return mk("{}");
        if (has("api/v2.1/path") &&
            has("value=/franceinfo/podcasts/no-expr"))
            return mk(R"J({"content":{"id":"x1"}})J");
        if (has("api/v2.1/path") &&
            has("value=/personnes/thomas-pesquet"))
            return mk(R"J({"content":{"id":"uuid-profile","title":"Old title","standFirst":"Old desc","name":"Thomas Pesquet","role":"Astronaute","visual":{"src":"https://img.example.com/tp.jpg"},"documents":{"items":[{"path":"franceinter/podcasts/show/ep-2222222","title":"P1","publishedDate":1676635200}],"pagination":{"next":"pc2"}}}})J");

        // --- Podcast pages ---
        if (has("concepts/uuid-pod/expressions") &&
            has("pageCursor=cursor3"))
            return mk(R"J({"items":[{"path":"franceinfo/podcasts/le-billet-vert/ep5-1234571","title":"Ep5"}],"pagination":{"next":null}})J");
        if (has("concepts/uuid-pod/expressions") &&
            has("pageCursor=cursor2"))
            return mk(R"J({"items":[{"path":"franceinfo/podcasts/le-billet-vert/ep4-1234570","title":"Ep4"}],"next":"cursor3"})J");
        if (has("concepts/loop-id/expressions"))
            return mk(R"J({"items":[{"path":"franceinfo/podcasts/loop-show/ep-1111111"}],"pagination":{"next":"again"}})J");

        // --- Profile page 2: top-level next only (must stop) ---
        if (has("taxonomy/uuid-profile/documents"))
            return mk(R"J({"items":[{"path":"franceinter/podcasts/show/ep-3333333","title":"P2"}],"next":"pc3"})J");

        // --- RadioFranceProgramSchedule ---
        if (has("radiofrance.fr/franceinter/grille-programmes"))
            return mk(
                "<script>const data = [{\"data\": {\"other\": {}}}, "
                "{\"data\": {\"grid\": {\"date\": 1676635200, "
                "\"steps\": ["
                "{\"expression\": {\"path\": "
                "\"franceinter/podcasts/le-7-9/ep-1234567\", "
                "\"title\": \"Morning\", \"visual\": "
                "{\"src\": \"https://img.example.com/m.jpg\"}}, "
                "\"startTime\": \"1676611800\", \"concept\": "
                "{\"id\": \"concept-1\", \"title\": \"Le 7-9\"}}, "
                "{\"expression\": {\"title\": \"No path\"}}, "
                "\"junk\", "
                "{\"expression\": {\"path\": "
                "\"franceinter/podcasts/show/ep2-7654321\"}}"
                "]}}}, "
                "{\"data\": {\"grid\": {\"date\": 0, \"steps\": []}}}"
                "];</script>");
        if (has("radiofrance.fr/mouv/grille-programmes"))
            return mk(
                "<script>const data = [{\"data\": {\"grid\": "
                "{\"steps\": []}}}];</script>");
        if (has("radiofrance.fr/fip/grille-programmes"))
            return mk(
                "<script>const data = [{\"data\": {\"other\": {}}}];"
                "</script>");

        return std::nullopt;
    };
    return make_context(fetch, Value::object({}),
                        [](const std::string& w) {
                            rf_warnings.push_back(w);
                        });
}

static std::vector<std::shared_ptr<InfoExtractor>> rf_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_radiofrance_extractors(out);
    return out;
}
// First suitable extractor's ie_key (dispatch), "" when none.
static std::string rf_t_dispatch(const std::string& url) {
    for (auto& ie : rf_t_extractors())
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static Value rf_t_extract(const std::string& url, ExtractContext& ctx) {
    for (auto& ie : rf_t_extractors())
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    throw UnsupportedError(url);
}

void run_radiofrance_tests() {
    // ---- registration order / dispatch ----
    {
        auto ies = rf_t_extractors();
        CHECK_EQ(ies.size(), size_t(6));
        CHECK_EQ(ies[0]->ie_key(), std::string("RadioFrance"));
        CHECK_EQ(ies[1]->ie_key(), std::string("FranceCulture"));
        CHECK_EQ(ies[2]->ie_key(), std::string("RadioFranceLive"));
        CHECK_EQ(ies[3]->ie_key(), std::string("RadioFrancePodcast"));
        CHECK_EQ(ies[4]->ie_key(), std::string("RadioFranceProfile"));
        CHECK_EQ(ies[5]->ie_key(),
                 std::string("RadioFranceProgramSchedule"));
    }
    CHECK_EQ(rf_t_dispatch(
                 "http://maison.radiofrance.fr/radiovisions/one-one"),
             std::string("RadioFrance"));
    CHECK_EQ(rf_t_dispatch("https://www.radiofrance.fr/franceculture/"
                           "podcasts/science-en-questions/"
                           "la-physique-8440487"),
             std::string("FranceCulture"));
    // Load-bearing overlap: single-segment slug-<6+ digits> is
    // FranceCulture, not RadioFrancePodcast.
    CHECK_EQ(rf_t_dispatch("https://www.radiofrance.fr/franceinter/"
                           "podcasts/show-123456"),
             std::string("FranceCulture"));
    CHECK_EQ(rf_t_dispatch("https://www.radiofrance.fr/franceinter/"
                           "podcasts/le-7-9"),
             std::string("RadioFrancePodcast"));
    CHECK_EQ(rf_t_dispatch("https://www.radiofrance.fr/franceinter/"),
             std::string("RadioFranceLive"));
    CHECK_EQ(rf_t_dispatch("https://www.radiofrance.fr/franceculture"),
             std::string("RadioFranceLive"));
    CHECK_EQ(rf_t_dispatch("https://www.radiofrance.fr/mouv/"
                           "radio-musique-kids-family"),
             std::string("RadioFranceLive"));
    CHECK_EQ(rf_t_dispatch("https://www.radiofrance.fr/fip/radio-rock"
                           "?foo=1"),
             std::string("RadioFranceLive"));
    CHECK_EQ(rf_t_dispatch(
                 "https://www.radiofrance.fr/personnes/thomas-pesquet"
                 "?p=3"),
             std::string("RadioFranceProfile"));
    CHECK_EQ(rf_t_dispatch("https://www.radiofrance.fr/franceinter/"
                           "grille-programmes?date=17-02-2023"),
             std::string("RadioFranceProgramSchedule"));
    CHECK_EQ(rf_t_dispatch("https://www.radiofrance.fr/fip/podcasts/"
                           "x-123456/extra"),
             std::string(""));
    CHECK_EQ(rf_t_dispatch(
                 "https://www.radiofrance.fr/mouv/radio-foo/bar"),
             std::string(""));
    CHECK_EQ(rf_t_dispatch("https://example.com/franceinter/"),
             std::string(""));

    // ---- RadioFrance ----
    {
        auto ctx = rf_t_ctx();
        Value v = rf_t_extract(
            "http://maison.radiofrance.fr/radiovisions/one-one", ctx);
        CHECK_EQ(rf_t_str(v, "id"), std::string("one-one"));
        CHECK_EQ(rf_t_str(v, "title"), std::string("One to one"));
        CHECK_EQ(rf_t_str(v, "description"), std::string("Desc text"));
        CHECK_EQ(rf_t_str(v, "uploader"), std::string("Thomas H"));
        CHECK_EQ(rf_t_arr(v, "formats"), size_t(2));
        CHECK_EQ(rf_t_str(rf_t_at(v, "formats", 0), "format_id"),
                 std::string("ogg"));
        CHECK_EQ(rf_t_str(rf_t_at(v, "formats", 0), "url"),
                 std::string("https://cdn.example.com/a.ogg"));
        CHECK_EQ(rf_t_str(rf_t_at(v, "formats", 0), "vcodec"),
                 std::string("none"));
        CHECK_EQ(rf_t_num(rf_t_at(v, "formats", 0), "quality"), 0.0);
        CHECK_EQ(rf_t_str(rf_t_at(v, "formats", 1), "format_id"),
                 std::string("mp3"));
        CHECK_EQ(rf_t_num(rf_t_at(v, "formats", 1), "quality"), 1.0);
    }
    {
        auto ctx = rf_t_ctx();
        Value v = rf_t_extract(
            "https://maison.radiofrance.fr/radiovisions/sparse", ctx);
        CHECK(!rf_t_has(v, "description"));
        CHECK(!rf_t_has(v, "uploader"));
        CHECK_EQ(rf_t_arr(v, "formats"), size_t(1));
        CHECK_THROWS(rf_t_extract(
            "https://maison.radiofrance.fr/radiovisions/broken", ctx));
    }

    // ---- FranceCulture ----
    {
        auto ctx = rf_t_ctx();
        Value v = rf_t_extract(
            "https://www.radiofrance.fr/franceculture/podcasts/"
            "science-en-questions/la-physique-8440487",
            ctx);
        CHECK_EQ(rf_t_str(v, "id"), std::string("8440487"));
        CHECK_EQ(rf_t_str(v, "display_id"), std::string("la-physique"));
        CHECK_EQ(rf_t_str(v, "url"),
                 std::string("https://cdn.example.com/ep.mp3"));
        CHECK_EQ(rf_t_str(v, "vcodec"), std::string("none"));
        CHECK_EQ(rf_t_num(v, "duration"), 2750.0);
        CHECK_EQ(rf_t_str(v, "title"), std::string("Episode title"));
        CHECK_EQ(rf_t_str(v, "description"), std::string("Meta desc"));
        CHECK_EQ(rf_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/fc.jpg"));
        CHECK_EQ(rf_t_str(v, "uploader"), std::string("Jane Doe"));
        CHECK_EQ(rf_t_str(v, "upload_date"), std::string("20220514"));
    }
    {
        auto ctx = rf_t_ctx();
        Value v = rf_t_extract(
            "https://www.radiofrance.fr/franceinter/podcasts/le-7-9/"
            "show-1234567",
            ctx);
        CHECK_EQ(rf_t_str(v, "title"), std::string("OG title"));
        CHECK(!rf_t_has(v, "vcodec"));  // aac, not mp3
        CHECK(!rf_t_has(v, "duration"));
        CHECK(!rf_t_has(v, "description"));
        CHECK(!rf_t_has(v, "thumbnail"));
        CHECK(!rf_t_has(v, "uploader"));
        CHECK(!rf_t_has(v, "upload_date"));
        CHECK_THROWS(rf_t_extract(
            "https://www.radiofrance.fr/franceinter/podcasts/x/"
            "ep-7654321",
            ctx));
    }

    // ---- RadioFranceLive ----
    {
        auto ctx = rf_t_ctx();
        Value v = rf_t_extract("https://www.radiofrance.fr/franceinter/",
                               ctx);
        CHECK_EQ(rf_t_str(v, "id"), std::string("franceinter"));
        CHECK_EQ(rf_t_str(v, "title"),
                 std::string("France Inter live"));
        CHECK(rf_t_bool(v, "is_live"));
        // 2 hls variants + 1 plain aac; bad hls (fatal=False) and
        // url-less sources contribute nothing.
        CHECK_EQ(rf_t_arr(v, "formats"), size_t(3));
        CHECK_EQ(rf_t_str(rf_t_at(v, "formats", 2), "url"),
                 std::string("https://cdn.example.com/live.aac"));
        CHECK_EQ(rf_t_num(rf_t_at(v, "formats", 2), "abr"), 128.0);
        CHECK(rf_t_has(v, "subtitles"));
        CHECK_EQ(rf_seen_count("franceinter/api/live"), 1);
    }
    {
        auto ctx = rf_t_ctx();
        Value v = rf_t_extract(
            "https://www.radiofrance.fr/franceculture", ctx);
        CHECK_EQ(rf_t_str(v, "title"), std::string("First - Second"));
        CHECK_EQ(rf_t_arr(v, "formats"), size_t(1));
        CHECK_EQ(rf_t_num(rf_t_at(v, "formats", 0), "abr"), 64.0);
    }
    {
        auto ctx = rf_t_ctx();
        Value v =
            rf_t_extract("https://www.radiofrance.fr/fip", ctx);
        CHECK_EQ(rf_t_str(v, "id"), std::string("fip"));
        CHECK(rf_t_has(v, "title"));
        CHECK_EQ(rf_t_str(v, "title"), std::string(""));
        CHECK_EQ(rf_t_arr(v, "formats"), size_t(0));
        CHECK(rf_t_bool(v, "is_live"));
    }
    {
        auto ctx = rf_t_ctx();
        Value v = rf_t_extract(
            "https://www.radiofrance.fr/mouv/radio-musique-kids-family",
            ctx);
        CHECK_EQ(rf_t_str(v, "id"),
                 std::string("mouv-radio-musique-kids-family"));
        CHECK_EQ(rf_t_str(v, "title"), std::string("Kids show"));
        CHECK_EQ(rf_t_arr(v, "formats"), size_t(2));
        CHECK(!rf_t_has(rf_t_at(v, "formats", 0), "abr"));
        CHECK_EQ(rf_t_str(rf_t_at(v, "formats", 1), "abr"),
                 std::string("64"));
    }

    // ---- RadioFrancePodcast ----
    {
        auto ctx = rf_t_ctx();
        Value v = rf_t_extract(
            "https://www.radiofrance.fr/franceinfo/podcasts/"
            "le-billet-vert",
            ctx);
        CHECK_EQ(rf_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(rf_t_str(v, "id"), std::string("uuid-pod"));
        CHECK_EQ(rf_t_str(v, "display_id"),
                 std::string("le-billet-vert"));
        CHECK_EQ(rf_t_str(v, "title"), std::string("Le billet"));
        CHECK_EQ(rf_t_str(v, "description"), std::string("Pod desc"));
        CHECK_EQ(rf_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/pod.jpg"));
        // Ep1, Ep3 (no-path entry skipped), Ep4 (page 2), Ep5
        // (page 3 via top-level next).
        CHECK_EQ(rf_t_arr(v, "entries"), size_t(4));
        const Value& e1 = rf_t_at(v, "entries", 0);
        CHECK_EQ(rf_t_str(e1, "_type"),
                 std::string("url_transparent"));
        CHECK(!rf_t_has(e1, "ie_key"));
        CHECK_EQ(rf_t_str(e1, "url"),
                 std::string("https://www.radiofrance.fr/franceinfo/"
                             "podcasts/le-billet-vert/ep1-1234567"));
        CHECK_EQ(rf_t_str(e1, "title"), std::string("Ep1"));
        CHECK_EQ(rf_t_str(e1, "description"), std::string("D1"));
        CHECK_EQ(rf_t_num(e1, "timestamp"), 1676635200.0);
        CHECK_EQ(rf_t_str(e1, "thumbnail"),
                 std::string("https://img.example.com/e1.jpg"));
        const Value& e3 = rf_t_at(v, "entries", 1);
        CHECK(!rf_t_has(e3, "title"));
        CHECK(!rf_t_has(e3, "timestamp"));
        CHECK_EQ(rf_t_str(rf_t_at(v, "entries", 3), "title"),
                 std::string("Ep5"));
        CHECK_EQ(rf_seen_count("value=/franceinfo/podcasts/"
                               "le-billet-vert"),
                 1);
        CHECK_EQ(rf_seen_count("pageCursor=cursor2"), 1);
        CHECK_EQ(rf_seen_count("pageCursor=cursor3"), 1);
        CHECK(rf_warned("without path"));
    }
    {
        // Pagination safety cap: 1000 pages, then warn + stop.
        auto ctx = rf_t_ctx();
        Value v = rf_t_extract(
            "https://www.radiofrance.fr/franceinfo/podcasts/loop-show",
            ctx);
        CHECK_EQ(rf_t_arr(v, "entries"), size_t(1000));
        CHECK_EQ(rf_seen_count("concepts/loop-id/expressions"), 999);
        CHECK(rf_warned("1000"));
    }
    {
        auto ctx = rf_t_ctx();
        CHECK_THROWS(rf_t_extract(
            "https://www.radiofrance.fr/franceinfo/podcasts/no-content",
            ctx));
        CHECK_THROWS(rf_t_extract(
            "https://www.radiofrance.fr/franceinfo/podcasts/no-expr",
            ctx));
    }

    // ---- RadioFranceProfile ----
    {
        auto ctx = rf_t_ctx();
        Value v = rf_t_extract(
            "https://www.radiofrance.fr/personnes/thomas-pesquet?p=3",
            ctx);
        CHECK_EQ(rf_t_str(v, "id"), std::string("uuid-profile"));
        CHECK_EQ(rf_t_str(v, "display_id"),
                 std::string("thomas-pesquet"));
        // name/role override title/standFirst.
        CHECK_EQ(rf_t_str(v, "title"), std::string("Thomas Pesquet"));
        CHECK_EQ(rf_t_str(v, "description"), std::string("Astronaute"));
        CHECK_EQ(rf_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/tp.jpg"));
        // Page 2 has only a top-level next, which _call_api
        // overwrites with pagination.next (absent): stop at 2.
        CHECK_EQ(rf_t_arr(v, "entries"), size_t(2));
        CHECK_EQ(rf_t_num(rf_t_at(v, "entries", 0), "timestamp"),
                 1676635200.0);
        CHECK_EQ(rf_seen_count("value=/personnes/thomas-pesquet"), 1);
        CHECK_EQ(rf_seen_count("taxonomy/uuid-profile/documents"), 1);
        CHECK_EQ(rf_seen_count("cursor=pc2"), 1);
        CHECK_EQ(rf_seen_count("relation=personality"), 1);
        CHECK_EQ(rf_seen_count("cursor=pc3"), 0);
    }

    // ---- RadioFranceProgramSchedule ----
    {
        auto ctx = rf_t_ctx();
        Value v = rf_t_extract(
            "https://www.radiofrance.fr/franceinter/grille-programmes"
            "?date=17-02-2023",
            ctx);
        CHECK_EQ(rf_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(rf_t_str(v, "id"),
                 std::string("franceinter-program-20230217"));
        CHECK_EQ(rf_t_str(v, "upload_date"), std::string("20230217"));
        CHECK_EQ(rf_t_arr(v, "entries"), size_t(2));
        const Value& e1 = rf_t_at(v, "entries", 0);
        CHECK_EQ(rf_t_str(e1, "_type"),
                 std::string("url_transparent"));
        CHECK_EQ(rf_t_str(e1, "ie_key"), std::string("FranceCulture"));
        CHECK_EQ(rf_t_str(e1, "url"),
                 std::string("https://www.radiofrance.fr/franceinter/"
                             "podcasts/le-7-9/ep-1234567"));
        CHECK_EQ(rf_t_str(e1, "title"), std::string("Morning"));
        CHECK_EQ(rf_t_str(e1, "thumbnail"),
                 std::string("https://img.example.com/m.jpg"));
        CHECK_EQ(rf_t_num(e1, "timestamp"), 1676611800.0);
        CHECK_EQ(rf_t_str(e1, "series_id"), std::string("concept-1"));
        CHECK_EQ(rf_t_str(e1, "series"), std::string("Le 7-9"));
        const Value& e2 = rf_t_at(v, "entries", 1);
        CHECK(!rf_t_has(e2, "title"));
        CHECK(!rf_t_has(e2, "series_id"));
    }
    {
        auto ctx = rf_t_ctx();
        Value v = rf_t_extract(
            "https://www.radiofrance.fr/mouv/grille-programmes", ctx);
        CHECK_EQ(rf_t_str(v, "id"), std::string("mouv-program"));
        CHECK(!rf_t_has(v, "upload_date"));
        CHECK_EQ(rf_t_arr(v, "entries"), size_t(0));
        Value v2 = rf_t_extract(
            "https://www.radiofrance.fr/fip/grille-programmes", ctx);
        CHECK_EQ(rf_t_str(v2, "id"), std::string("fip-program"));
        CHECK_EQ(rf_t_arr(v2, "entries"), size_t(0));
    }
}

// ===== tencent tests =====
// DRAFT tests for group40 tencent.py portion. Canned fixtures only;
// no real site is contacted. Fixtures/expected values mirror
// group40_draft_tencent_oracle.py.
//
// Coordinator: paste into tests/test_extractors_group40.cpp, call
// run_tencent_tests() from main(), and (once
// register_group40_extractors is merged) optionally switch
// tc40_t_extract() to extract_url(); the dispatch checks below pin
// the registration set/order either way. Standalone check used
// while drafting:
//   g++ -std=c++17 -DTC40_STANDALONE_MAIN -I<tree>/src -I<tree>/tests
//     group40_draft_tencent.cpp group40_draft_tencent_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_tencent40


namespace ytdlp {
// Declared in group40_draft_tencent.cpp (coordinator: group40 header).
void register_tencent_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp


static bool tc40_t_contains(const std::string& s,
                            const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string tc40_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static bool tc40_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static double tc40_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static bool tc40_t_bool(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_bool() && p->as_bool();
}
static size_t tc40_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& tc40_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}
static size_t tc40_t_sub_count(const Value& v, const char* lang) {
    const Value* subs = v.find("subtitles");
    if (!subs) return 0;
    const Value* track = subs->find(lang);
    return track && track->is_array() ? track->as_array().size() : 0;
}
static std::string tc40_t_sub_field(const Value& v, const char* lang,
                                    size_t i, const char* k) {
    const Value* subs = v.find("subtitles");
    const Value* track = subs ? subs->find(lang) : nullptr;
    if (!track || !track->is_array() || i >= track->as_array().size())
        return "";
    return tc40_t_str(track->as_array()[i], k);
}

// Request log for query assertions (reset by tc40_ctx()).
static std::vector<std::string> tc40_seen_urls;

static bool tc40_seen_contains(const std::string& sub) {
    for (const auto& u : tc40_seen_urls)
        if (tc40_t_contains(u, sub)) return true;
    return false;
}
static std::vector<std::string> tc40_api_urls() {
    std::vector<std::string> out;
    for (const auto& u : tc40_seen_urls)
        if (tc40_t_contains(u, "getvinfo")) out.push_back(u);
    return out;
}
// Extract a query value from a logged URL (values are unencoded here).
static std::string tc40_query_value(const std::string& url,
                                    const std::string& key) {
    // Anchor on ?/& so "host" does not match inside "ehost".
    size_t pos = url.find("?" + key + "=");
    if (pos == std::string::npos) pos = url.find("&" + key + "=");
    if (pos == std::string::npos) return "";
    pos += key.size() + 2;
    size_t end = url.find('&', pos);
    return url.substr(pos, end == std::string::npos ? end : end - pos);
}

static const char* kTc40M3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=4000000,RESOLUTION=1920x1080\n"
    "https://cdn.example.com/hls/v1080.m3u8\n";

// getvinfo fixture. Normal videos advertise hd/shd/hdr10 in fl.fi,
// so _extract_all... makes 3 requests (hd first, then shd + hdr10;
// ld/sd/hd are not re-requested). Each response's vl.vi[0].br points
// at the fl.fi entry for the requested defn.
static std::string tc40_t_api(const std::string& url) {
    std::string vid = tc40_query_value(url, "vid");
    std::string defn = tc40_query_value(url, "defn");
    if (vid == "geovid") {
        return "QZOutputJson={\"code\":\"1.0\",\"msg\":\"This content "
               "is not available in your area due to copyright "
               "restrictions. Please choose other videos.\"};";
    }
    if (vid == "geovidcn") {
        return "QZOutputJson={\"code\":\"1.0\",\"msg\":"
               "\"\xe6\x82\xa8\xe6\x89\x80\xe5\x9c\xa8\xe5\x8c\xba"
               "\xe5\x9f\x9f\xe6\x9a\x82\xe6\x97\xa0\xe6\xad\xa4\xe5"
               "\x86\x85\xe5\xae\xb9\xe7\x89\x88\xe6\x9d\x83\xef\xbc"
               "\x88\xe5\xa6\x82\xe8\xae\xbe\xe7\xbd\xaeVPN\xe8\xaf"
               "\xb7\xe5\x85\xb3\xe9\x97\xad\xe5\x90\x8e\xe9\x87\x8d"
               "\xe8\xaf\x95\xef\xbc\x89\"};";
    }
    if (vid == "errvid") {
        return "QZOutputJson={\"code\":\"2.0\",\"msg\":\"no such "
               "video\"};";
    }
    std::string fl;
    if (vid == "noqual") {
        fl = "\"fl\":{\"fi\":[]},";
    } else {
        fl = "\"fl\":{\"fi\":["
             "{\"br\":\"br-hd\",\"name\":\"hd\",\"sname\":\"HD\","
             "\"resolution\":\"1280x720\",\"bandwidth\":2500000,"
             "\"audiobandwidth\":128000,\"vfps\":25,\"drm\":0},"
             "{\"br\":\"br-shd\",\"name\":\"shd\",\"sname\":\"SHD\","
             "\"resolution\":\"1920x1080\",\"bandwidth\":5000000,"
             "\"audiobandwidth\":192000,\"vfps\":30,\"drm\":0},"
             "{\"br\":\"br-hdr10\",\"name\":\"hdr10\","
             "\"sname\":\"HDR10\",\"resolution\":\"3840x2160\","
             "\"bandwidth\":12000000,\"audiobandwidth\":256000,"
             "\"vfps\":60,\"drm\":1}]},";
    }
    return "QZOutputJson={\"code\":\"0.0\"," + fl +
           "\"vl\":{\"vi\":[{\"br\":\"br-" + defn +
           "\",\"vw\":1920,\"vh\":1080,\"fn\":\"v.mp4\","
           "\"fvkey\":\"KEY123\",\"ul\":{\"ui\":["
           "{\"url\":\"https://cdn.example.com/hls/index.m3u8\","
           "\"hls\":{\"pt\":\"?pt=1\"}},"
           "{\"url\":\"https://cdn.example.com/dir/\"}]}}]},"
           "\"sfl\":{\"fi\":["
           "{\"lang\":\"EN\",\"url\":"
           "\"https://cdn.example.com/subs/en.srt\","
           "\"captionType\":1},"
           "{\"lang\":\"zh\",\"url\":"
           "\"https://cdn.example.com/subs/zh.m3u8\","
           "\"captionType\":2}]}};";
}

static std::string tc40_next_data_page(const std::string& inner_json,
                                       const std::string& og_title) {
    std::string page = "<html><head>";
    if (!og_title.empty())
        page += "<meta property=\"og:title\" content=\"" + og_title +
                "\">";
    page += "<meta property=\"og:image\" "
            "content=\"https://img.example.com/og.jpg\">"
            "</head><body>"
            "<script id=\"__NEXT_DATA__\" type=\"application/json\">"
            "{\"props\":{\"pageProps\":{\"data\":" +
            json_escape(inner_json) +
            "}}}</script></body></html>";
    return page;
}

static ExtractContext tc40_ctx() {
    tc40_seen_urls.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k +
                 "=" + v;
        tc40_seen_urls.push_back(u);
        auto mk = [&](const std::string& c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) {
            return tc40_t_contains(u, sub);
        };

        if (has("getvinfo")) return mk(tc40_t_api(u));
        if (has("cdn.example.com/hls/")) return mk(kTc40M3u8);

        // --- VQQ pages ---
        if (has("v.qq.com/x/cover/series1/ep1") ||
            has("v.qq.com/x/page/vid1")) {
            return mk(
                "<html><head>"
                "<meta property=\"og:title\" "
                "content=\"My Show - \xe8\x85\xbe\xe8\xae\xaf\xe8\xa7"
                "\x86\xe9\xa2\x91\">"
                "<meta property=\"og:description\" "
                "content=\"OG description\">"
                "<meta property=\"og:image\" "
                "content=\"https://img.example.com/og.jpg\">"
                "</head><body><script>window.__pinia = "
                "{\"global\":{\"videoInfo\":{\"title\":\"Pinia "
                "Title\",\"desc\":\"Pinia desc\",\"pic160x90\":"
                "\"https://img.example.com/p.jpg\"},\"coverInfo\":"
                "{\"title\":\"My Series\"}}};</script></body></html>");
        }
        if (has("v.qq.com/x/page/vid2")) {
            // No OG tags; JS-literal pinia data (js_to_json).
            return mk(
                "<html><body><script>window.__PINIA__ = "
                "{global:{videoInfo:{title:'Pinia Only - Watch "
                "online',desc:'Only desc',pic160x90:"
                "'https://img.example.com/only.jpg'},coverInfo:"
                "{title:'Only Series'}}};</script></body></html>");
        }
        if (has("v.qq.com/x/cover/series1.html")) {
            return mk(
                "<html><head><meta property=\"og:title\" "
                "content=\"OG Series - Watch HD Video Online\">"
                "</head><body><script>window.__pinia = "
                "{\"coverInfo\":{\"title\":\"My Series\","
                "\"description\":\"Series description\"}};</script>"
                "<div data-vid=\"ep1\" class=\"item "
                "episode-item-rect--number active\">1</div>"
                "<div data-vid=\"ep2\" class=\"item "
                "episode-item-rect--number\">2</div>"
                "<div data-vid=\"ep1\" class=\"item "
                "episode-item-rect--number\">dup</div>"
                "</body></html>");
        }
        if (has("v.qq.com/x/page/geovid") ||
            has("v.qq.com/x/page/errvid") ||
            has("v.qq.com/x/page/noqual")) {
            return mk("<html><head><meta property=\"og:title\" "
                      "content=\"T\"></head></html>");
        }

        // --- WeTV pages ---
        if (has("wep1")) {
            return mk(tc40_next_data_page(
                "{\"coverInfo\":{\"title\":\"Wetv Series\","
                "\"description\":\"Wetv description\"},\"videoInfo\":"
                "{\"duration\":2835,\"episode\":1}}",
                "EP1: Wetv Series - WeTV"));
        }
        if (has("wetv.vip/en/play/wseries1") ||
            has("wetv.vip/play/wseries1")) {
            return mk(tc40_next_data_page(
                "{\"coverInfo\":{\"title\":\"Wetv Series - Watch "
                "online\",\"description\":\"Wetv description\"},"
                "\"videoList\":[{\"vid\":\"wep1\"},{\"vid\":\"wep2\"}]}",
                ""));
        }
        if (has("wetv.vip/play/wfallback")) {
            // Next.js data present but no videoList: regex fallback.
            // (No __NEXT_DATA__ at all is fatal upstream too.)
            std::string page = tc40_next_data_page(
                "{\"coverInfo\":{\"title\":\"Fallback Series\"}}", "");
            page += "<a class=\"play-video__link\" "
                    "href=\"/play/wfallback/wep9\">9</a>"
                    "<a class=\"play-video__link\" "
                    "href=\"/play/wfallback/wep10\">10</a>";
            return mk(page);
        }

        // --- Iflix pages ---
        if (has("iflix.com/en/play/iseries1/iep1")) {
            return mk(tc40_next_data_page(
                "{\"coverInfo\":{\"title\":\"Iflix Series\","
                "\"description\":\"Iflix description\"},\"videoInfo\":"
                "{\"duration\":2639,\"episode\":2}}",
                "EP2: Iflix Series"));
        }
        if (has("iflix.com/en/play/iseries1") ||
            has("iflix.com/play/iseries1")) {
            return mk(tc40_next_data_page(
                "{\"coverInfo\":{\"title\":\"Iflix Series\","
                "\"description\":\"Iflix description\"},"
                "\"videoList\":[{\"vid\":\"iep1\"}]}",
                ""));
        }
        return std::nullopt;
    };
    Value params = Value::object(
        {{"http_headers",
          Value::object({{"User-Agent",
                          Value("Mozilla/5.0 (Test) AppleWebKit/537.36 "
                                "Chrome/120.0 Safari/537.36")}})}});
    return make_context(fetch, params);
}

static std::vector<std::shared_ptr<InfoExtractor>> tc40_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_tencent_extractors(out);
    return out;
}
static std::string tc40_dispatch(const std::string& url) {
    for (auto& ie : tc40_extractors())
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static Value tc40_t_extract(const std::string& url, ExtractContext& ctx) {
    for (auto& ie : tc40_extractors())
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    throw UnsupportedError(url);
}

static void test_tencent_dispatch() {
    auto ies = tc40_extractors();
    CHECK_EQ(ies.size(), static_cast<size_t>(6));
    const char* keys[] = {"VQQVideo",    "VQQSeries",  "WeTvEpisode",
                          "WeTvSeries",  "IflixEpisode", "IflixSeries"};
    for (size_t i = 0; i < ies.size() && i < 6; ++i)
        CHECK_EQ(ies[i]->ie_key(), std::string(keys[i]));

    CHECK_EQ(tc40_dispatch("https://v.qq.com/x/page/q326831cny0.html"),
             std::string("VQQVideo"));
    CHECK_EQ(tc40_dispatch(
                 "https://v.qq.com/x/cover/7ce5noezvafma27/"
                 "a00269ix3l8.html"),
             std::string("VQQVideo"));
    CHECK_EQ(tc40_dispatch(
                 "https://v.qq.com/x/cover/7ce5noezvafma27.html"),
             std::string("VQQSeries"));
    CHECK_EQ(tc40_dispatch(
                 "https://v.qq.com/x/cover/7ce5noezvafma27.html?x=1"),
             std::string("VQQSeries"));
    CHECK_EQ(tc40_dispatch(
                 "https://wetv.vip/en/play/air11ooo2rdsdi3-Cute-"
                 "Programmer/v0040pr89t9-EP1-Cute-Programmer"),
             std::string("WeTvEpisode"));
    CHECK_EQ(tc40_dispatch("https://www.wetv.vip/play/u37kgfnfzs73kiu/"
                           "p0039b9nvik"),
             std::string("WeTvEpisode"));
    CHECK_EQ(tc40_dispatch(
                 "https://wetv.vip/play/air11ooo2rdsdi3-Cute-Programmer"),
             std::string("WeTvSeries"));
    CHECK_EQ(tc40_dispatch(
                 "https://wetv.vip/en/play/u37kgfnfzs73kiu-You-Are-My-"
                 "Glory"),
             std::string("WeTvSeries"));
    CHECK_EQ(tc40_dispatch(
                 "https://www.iflix.com/en/play/daijrxu03yypu0s/"
                 "a0040kvgaza"),
             std::string("IflixEpisode"));
    CHECK_EQ(tc40_dispatch(
                 "https://www.iflix.com/en/play/g21a6qk4u1s9x22-You-"
                 "Are-My-Hero"),
             std::string("IflixSeries"));
    CHECK_EQ(tc40_dispatch("https://www.iflix.com/play/0s682hc45t0ohll"),
             std::string("IflixSeries"));

    // Negatives: series pattern must not swallow episode URLs and
    // vice versa; other hosts/paths do not match.
    CHECK_EQ(tc40_dispatch("https://v.qq.com/x/cover/abc123"), std::string(""));
    CHECK_EQ(tc40_dispatch("https://v.qq.com/"), std::string(""));
    CHECK_EQ(tc40_dispatch("https://wetv.vip/en/play/"), std::string(""));
    CHECK_EQ(tc40_dispatch("https://example.com/en/play/a/b"),
             std::string(""));
}

static void test_tencent_vqq_video() {
    auto ctx = tc40_ctx();
    Value v = tc40_t_extract(
        "https://v.qq.com/x/cover/series1/ep1.html", ctx);
    CHECK_EQ(tc40_t_str(v, "id"), std::string("ep1"));
    // OG title wins, Tencent suffix stripped by _get_clean_title.
    CHECK_EQ(tc40_t_str(v, "title"), std::string("My Show"));
    CHECK_EQ(tc40_t_str(v, "description"),
             std::string("OG description"));
    CHECK_EQ(tc40_t_str(v, "thumbnail"),
             std::string("https://img.example.com/og.jpg"));
    CHECK_EQ(tc40_t_str(v, "series"), std::string("My Series"));

    // hd + shd + hdr10 responses, 2 formats each (m3u8 + direct).
    CHECK_EQ(tc40_t_arr(v, "formats"), static_cast<size_t>(6));
    const Value& f0 = tc40_t_at(v, "formats", 0);
    CHECK_EQ(tc40_t_str(f0, "format_id"), std::string("hd"));
    CHECK_EQ(tc40_t_str(f0, "format"), std::string("HD"));
    CHECK_EQ(tc40_t_str(f0, "format_note"), std::string("1280x720"));
    CHECK_EQ(tc40_t_num(f0, "width"), 1920.0);
    CHECK_EQ(tc40_t_num(f0, "height"), 1080.0);
    CHECK_EQ(tc40_t_num(f0, "vbr"), 2500.0);
    CHECK_EQ(tc40_t_num(f0, "abr"), 128.0);
    CHECK_EQ(tc40_t_num(f0, "fps"), 25.0);
    CHECK_EQ(tc40_t_str(f0, "dynamic_range"), std::string("sdr"));
    CHECK(!tc40_t_bool(f0, "has_drm"));
    const Value& f1 = tc40_t_at(v, "formats", 1);
    CHECK_EQ(tc40_t_str(f1, "url"),
             std::string("https://cdn.example.com/dir/v.mp4?vkey=KEY123"));
    CHECK_EQ(tc40_t_str(f1, "ext"), std::string("mp4"));
    const Value& f4 = tc40_t_at(v, "formats", 4);
    CHECK_EQ(tc40_t_str(f4, "format_id"), std::string("hdr10"));
    CHECK_EQ(tc40_t_str(f4, "dynamic_range"), std::string("hdr10"));
    CHECK(tc40_t_bool(f4, "has_drm"));
    CHECK_EQ(tc40_t_num(f4, "vbr"), 12000.0);

    // Native subtitles merged (and deduped across the 3 responses).
    CHECK_EQ(tc40_t_sub_count(v, "en"), static_cast<size_t>(1));
    CHECK_EQ(tc40_t_sub_field(v, "en", 0, "ext"), std::string("srt"));
    CHECK_EQ(tc40_t_sub_field(v, "en", 0, "protocol"),
             std::string("http"));
    CHECK_EQ(tc40_t_sub_count(v, "zh"), static_cast<size_t>(1));
    CHECK_EQ(tc40_t_sub_field(v, "zh", 0, "ext"), std::string("vtt"));
    CHECK_EQ(tc40_t_sub_field(v, "zh", 0, "protocol"),
             std::string("m3u8_native"));

    // API query shape: 3 getvinfo calls, defn hd/shd/hdr10,
    // spcaptiontype 0 then 1/1, cid from the cover URL.
    auto api = tc40_api_urls();
    CHECK_EQ(api.size(), static_cast<size_t>(3));
    if (api.size() == 3) {
        CHECK(tc40_t_contains(api[0], "h5vv6.video.qq.com/getvinfo"));
        CHECK_EQ(tc40_query_value(api[0], "defn"), std::string("hd"));
        CHECK_EQ(tc40_query_value(api[1], "defn"), std::string("shd"));
        CHECK_EQ(tc40_query_value(api[2], "defn"), std::string("hdr10"));
        CHECK_EQ(tc40_query_value(api[0], "spcaptiontype"),
                 std::string("0"));
        CHECK_EQ(tc40_query_value(api[1], "spcaptiontype"),
                 std::string("1"));
        CHECK_EQ(tc40_query_value(api[0], "cid"), std::string("series1"));
        CHECK_EQ(tc40_query_value(api[0], "vid"), std::string("ep1"));
        CHECK_EQ(tc40_query_value(api[0], "encryptVer"),
                 std::string("8.1"));
        CHECK_EQ(tc40_query_value(api[0], "platform"),
                 std::string("10901"));
        CHECK_EQ(tc40_query_value(api[0], "host"),
                 std::string("v.qq.com"));
        CHECK_EQ(tc40_query_value(api[0], "referer"),
                 std::string("v.qq.com"));
        CHECK_EQ(tc40_query_value(api[0], "appVer"),
                 std::string("3.5.57"));
        CHECK_EQ(tc40_query_value(api[0], "sphls"), std::string("2"));
        CHECK_EQ(tc40_query_value(api[0], "dtype"), std::string("3"));
        std::string guid = tc40_query_value(api[0], "guid");
        CHECK_EQ(guid.size(), static_cast<size_t>(16));
        std::string flowid = tc40_query_value(api[0], "flowid");
        CHECK_EQ(flowid.size(), static_cast<size_t>(32));
        std::string ckey = tc40_query_value(api[0], "cKey");
        CHECK(!ckey.empty() && ckey.size() % 32 == 0);
        bool hex_upper = true;
        for (char c : ckey)
            if (!std::isdigit(static_cast<unsigned char>(c)) &&
                !(c >= 'A' && c <= 'F'))
                hex_upper = false;
        CHECK(hex_upper);
    }
    // m3u8 URL carries the hls.pt suffix.
    CHECK(tc40_seen_contains("index.m3u8?pt=1"));
}

static void test_tencent_vqq_page_and_series() {
    {
        // /x/page/<id>: no series_id, so no cid query value; pinia
        // fallback for title/description/thumbnail (js_to_json).
        auto ctx = tc40_ctx();
        Value v = tc40_t_extract("https://v.qq.com/x/page/vid2.html",
                                 ctx);
        CHECK_EQ(tc40_t_str(v, "id"), std::string("vid2"));
        CHECK_EQ(tc40_t_str(v, "title"), std::string("Pinia Only"));
        CHECK_EQ(tc40_t_str(v, "description"),
                 std::string("Only desc"));
        CHECK_EQ(tc40_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/only.jpg"));
        CHECK_EQ(tc40_t_str(v, "series"), std::string("Only Series"));
        auto api = tc40_api_urls();
        CHECK_EQ(api.size(), static_cast<size_t>(3));
        if (!api.empty())
            CHECK_EQ(tc40_query_value(api[0], "cid"), std::string(""));
    }
    {
        auto ctx = tc40_ctx();
        Value v = tc40_t_extract(
            "https://v.qq.com/x/cover/series1.html", ctx);
        CHECK_EQ(tc40_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(tc40_t_str(v, "id"), std::string("series1"));
        // coverInfo.title wins over OG title for series.
        CHECK_EQ(tc40_t_str(v, "title"), std::string("My Series"));
        CHECK_EQ(tc40_t_str(v, "description"),
                 std::string("Series description"));
        // Duplicate ep1 deduped by playlist_from_matches.
        CHECK_EQ(tc40_t_arr(v, "entries"), static_cast<size_t>(2));
        const Value& e0 = tc40_t_at(v, "entries", 0);
        CHECK_EQ(tc40_t_str(e0, "url"),
                 std::string("https://v.qq.com/x/cover/series1/"
                             "ep1.html"));
        CHECK_EQ(tc40_t_str(e0, "ie_key"), std::string("VQQVideo"));
        CHECK_EQ(tc40_t_str(tc40_t_at(v, "entries", 1), "url"),
                 std::string("https://v.qq.com/x/cover/series1/"
                             "ep2.html"));
    }
}

static void test_tencent_wetv() {
    {
        auto ctx = tc40_ctx();
        Value v = tc40_t_extract(
            "https://wetv.vip/en/play/wseries1-Slug/wep1-EP1", ctx);
        CHECK_EQ(tc40_t_str(v, "id"), std::string("wep1"));
        CHECK_EQ(tc40_t_str(v, "title"),
                 std::string("EP1: Wetv Series"));
        CHECK_EQ(tc40_t_str(v, "description"),
                 std::string("Wetv description"));
        CHECK_EQ(tc40_t_str(v, "series"), std::string("Wetv Series"));
        CHECK_EQ(tc40_t_num(v, "duration"), 2835.0);
        CHECK_EQ(tc40_t_num(v, "episode_number"), 1.0);
        CHECK_EQ(tc40_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/og.jpg"));
        auto api = tc40_api_urls();
        CHECK_EQ(api.size(), static_cast<size_t>(3));
        if (!api.empty()) {
            CHECK(tc40_t_contains(api[0], "play.wetv.vip/getvinfo"));
            CHECK_EQ(tc40_query_value(api[0], "platform"),
                     std::string("4830201"));
            CHECK_EQ(tc40_query_value(api[0], "host"),
                     std::string("wetv.vip"));
            CHECK_EQ(tc40_query_value(api[0], "cid"),
                     std::string("wseries1"));
        }
    }
    {
        auto ctx = tc40_ctx();
        Value v = tc40_t_extract(
            "https://wetv.vip/en/play/wseries1-Slug", ctx);
        CHECK_EQ(tc40_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(tc40_t_str(v, "id"), std::string("wseries1"));
        CHECK_EQ(tc40_t_str(v, "title"), std::string("Wetv Series"));
        CHECK_EQ(tc40_t_str(v, "description"),
                 std::string("Wetv description"));
        CHECK_EQ(tc40_t_arr(v, "entries"), static_cast<size_t>(2));
        const Value& e0 = tc40_t_at(v, "entries", 0);
        CHECK_EQ(tc40_t_str(e0, "url"),
                 std::string("https://wetv.vip/play/wseries1/wep1"));
        CHECK_EQ(tc40_t_str(e0, "ie_key"), std::string("WeTvEpisode"));
    }
    {
        // No videoList: regex fallback over play-video__link.
        auto ctx = tc40_ctx();
        Value v = tc40_t_extract("https://wetv.vip/play/wfallback",
                                 ctx);
        CHECK_EQ(tc40_t_str(v, "title"),
                 std::string("Fallback Series"));
        CHECK(!tc40_t_has(v, "description"));
        CHECK_EQ(tc40_t_arr(v, "entries"), static_cast<size_t>(2));
        CHECK_EQ(tc40_t_str(tc40_t_at(v, "entries", 1), "url"),
                 std::string("https://wetv.vip/play/wfallback/wep10"));
    }
}

static void test_tencent_iflix() {
    {
        auto ctx = tc40_ctx();
        Value v = tc40_t_extract(
            "https://www.iflix.com/en/play/iseries1/iep1", ctx);
        CHECK_EQ(tc40_t_str(v, "id"), std::string("iep1"));
        CHECK_EQ(tc40_t_str(v, "title"),
                 std::string("EP2: Iflix Series"));
        CHECK_EQ(tc40_t_str(v, "series"),
                 std::string("Iflix Series"));
        CHECK_EQ(tc40_t_num(v, "duration"), 2639.0);
        CHECK_EQ(tc40_t_num(v, "episode_number"), 2.0);
        auto api = tc40_api_urls();
        CHECK_EQ(api.size(), static_cast<size_t>(3));
        if (!api.empty()) {
            // Iflix config, not WeTV's (shared body, own config).
            CHECK(tc40_t_contains(api[0], "vplay.iflix.com/getvinfo"));
            CHECK_EQ(tc40_query_value(api[0], "platform"),
                     std::string("330201"));
            CHECK_EQ(tc40_query_value(api[0], "host"),
                     std::string("www.iflix.com"));
            CHECK_EQ(tc40_query_value(api[0], "referer"),
                     std::string("www.iflix.com"));
        }
    }
    {
        auto ctx = tc40_ctx();
        Value v = tc40_t_extract(
            "https://www.iflix.com/en/play/iseries1-Slug", ctx);
        CHECK_EQ(tc40_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(tc40_t_arr(v, "entries"), static_cast<size_t>(1));
        const Value& e0 = tc40_t_at(v, "entries", 0);
        CHECK_EQ(tc40_t_str(e0, "url"),
                 std::string("https://www.iflix.com/play/iseries1/"
                             "iep1"));
        CHECK_EQ(tc40_t_str(e0, "ie_key"),
                 std::string("IflixEpisode"));
    }
}

static void test_tencent_errors_and_fallback_qualities() {
    {
        auto ctx = tc40_ctx();
        bool geo = false;
        try {
            (void)tc40_t_extract("https://v.qq.com/x/page/geovid.html",
                                 ctx);
        } catch (const GeoRestrictedError&) {
            geo = true;
        }
        CHECK(geo);
    }
    {
        auto ctx = tc40_ctx();
        bool geo = false;
        try {
            (void)tc40_t_extract(
                "https://v.qq.com/x/page/geovidcn.html", ctx);
        } catch (const GeoRestrictedError&) {
            geo = true;
        } catch (...) {
        }
        CHECK(geo);
    }
    {
        auto ctx = tc40_ctx();
        std::string what;
        try {
            (void)tc40_t_extract("https://v.qq.com/x/page/errvid.html",
                                 ctx);
        } catch (const ExtractorError& e) {
            what = e.what();
        }
        CHECK_EQ(what, std::string("Tencent said: no such video"));
    }
    {
        // Empty fl.fi: qualities fall back to ('shd', 'fhd').
        auto ctx = tc40_ctx();
        Value v = tc40_t_extract("https://v.qq.com/x/page/noqual.html",
                                 ctx);
        auto api = tc40_api_urls();
        CHECK_EQ(api.size(), static_cast<size_t>(3));
        if (api.size() == 3) {
            CHECK_EQ(tc40_query_value(api[0], "defn"),
                     std::string("hd"));
            CHECK_EQ(tc40_query_value(api[1], "defn"),
                     std::string("shd"));
            CHECK_EQ(tc40_query_value(api[2], "defn"),
                     std::string("fhd"));
        }
        // No fl.fi entry matches br, so format_id etc. are dropped
        // but dynamic_range/has_drm defaults remain.
        CHECK_EQ(tc40_t_arr(v, "formats"), static_cast<size_t>(6));
        const Value& f0 = tc40_t_at(v, "formats", 0);
        CHECK(!tc40_t_has(f0, "format_id"));
        CHECK_EQ(tc40_t_str(f0, "dynamic_range"), std::string("sdr"));
        CHECK(!tc40_t_bool(f0, "has_drm"));
        CHECK_EQ(tc40_t_num(f0, "width"), 1920.0);
    }
}

void run_tencent_tests() {
    test_tencent_dispatch();
    test_tencent_vqq_video();
    test_tencent_vqq_page_and_series();
    test_tencent_wetv();
    test_tencent_iflix();
    test_tencent_errors_and_fallback_qualities();
}

// ===== espn tests =====
// DRAFT tests for group40 espn.py portion. Canned fixtures only;
// no real site is contacted. Fixtures/expected values mirror
// group40_draft_espn_oracle.py.
//
// Coordinator: paste into tests/test_extractors_group40.cpp, call
// run_espn_tests() from main(), and (once register_group40_extractors
// is merged) optionally switch espn40_t_extract() to extract_url();
// the dispatch checks below pin the registration set/order either
// way (order is load-bearing: ESPN/WatchESPN before ESPNArticle).
// Standalone check used while drafting:
//   g++ -std=c++17 -DESPN40_STANDALONE_MAIN -I<tree>/src -I<tree>/tests
//     group40_draft_espn.cpp group40_draft_espn_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_espn40


namespace ytdlp {
// Declared in group40_draft_espn.cpp (coordinator: group40 header).
void register_espn_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp


static bool espn40_t_contains(const std::string& s,
                              const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string espn40_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static bool espn40_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static bool espn40_t_is_null(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p != nullptr && p->is_null();
}
static double espn40_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t espn40_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value* espn40_t_format_by_url(const Value& v,
                                           const std::string& sub) {
    const Value* fmts = v.find("formats");
    if (!fmts || !fmts->is_array()) return nullptr;
    for (const auto& f : fmts->as_array())
        if (espn40_t_contains(espn40_t_str(f, "url"), sub)) return &f;
    return nullptr;
}
static size_t espn40_t_sub_count(const Value& v, const char* lang) {
    const Value* subs = v.find("subtitles");
    if (!subs) return 0;
    const Value* track = subs->find(lang);
    return track && track->is_array() ? track->as_array().size() : 0;
}

// Request logs for URL/body/header assertions (reset by espn40_ctx()).
static std::vector<std::string> espn40_seen_urls;
static std::vector<std::string> espn40_seen_bodies;
static std::vector<std::string> espn40_seen_headers;
static bool espn40_t_seen(const std::string& sub) {
    for (const auto& u : espn40_seen_urls)
        if (espn40_t_contains(u, sub)) return true;
    return false;
}
static bool espn40_t_seen_body(const std::string& sub) {
    for (const auto& b : espn40_seen_bodies)
        if (espn40_t_contains(b, sub)) return true;
    return false;
}
static bool espn40_t_seen_header(const std::string& sub) {
    for (const auto& h : espn40_seen_headers)
        if (espn40_t_contains(h, sub)) return true;
    return false;
}

static const char* kEspn40MasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\",NAME=\"English\","
    "DEFAULT=YES,AUTOSELECT=YES,FORCED=NO,LANGUAGE=\"en\","
    "URI=\"subs-en.m3u8\"\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=4000000,RESOLUTION=1920x1080,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/v1080.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/v720.m3u8\n";
static const char* kEspn40F4m =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<manifest xmlns=\"http://ns.adobe.com/f4m/1.0\">\n"
    "<baseURL>https://cdn.example.com/vod/</baseURL>\n"
    "<mimeType>video/mp4</mimeType>\n"
    "<media bitrate=\"800\" width=\"640\" height=\"360\" "
    "url=\"low.mp4\"/>\n"
    "<media bitrate=\"2500\" width=\"1280\" height=\"720\" "
    "url=\"https://other.example.com/high.mp4\"/>\n"
    "</manifest>";
static const char* kEspn40Smil =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<smil><head><meta base=\"https://cdn.example.com/smil/\"/>"
    "</head><body>"
    "<video src=\"movie.mp4\" system-bitrate=\"800000\" "
    "width=\"640\" height=\"360\"/>"
    "</body></smil>";

static ExtractContext espn40_ctx() {
    espn40_seen_urls.clear();
    espn40_seen_bodies.clear();
    espn40_seen_headers.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k +
                 "=" + v;
        espn40_seen_urls.push_back(u);
        std::string body = req.data ? *req.data : "";
        if (req.data) espn40_seen_bodies.push_back(body);
        for (const auto& [k, v] : req.headers)
            espn40_seen_headers.push_back(k + ": " + v);
        auto mk = [&](const char* c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) {
            return espn40_t_contains(u, sub);
        };

        // --- manifests ---
        if (has("cdn.example.com/master.m3u8")) return mk(kEspn40MasterM3u8);
        if (has("cdn.example.com/clip.f4m")) return mk(kEspn40F4m);
        if (has("cdn.example.com/clip.smil")) return mk(kEspn40Smil);

        // --- ESPN clip API ---
        if (has("api-app.espn.com/v1/video/clips/10365079"))
            return mk(R"J({"videos":[{"headline":"Clip Title","caption":"","description":"Clip description","thumbnail":"https://img.example.com/thumb.jpg","duration":"1302","originalPublishDate":"2020-01-02T03:04:05Z","links":{"source":{"alert":"https://cdn.example.com/alert.mp4","mezzanine":{"hd":"https://cdn.example.com/mezz_720p30_2500k.mp4"},"hd":{"720":"https://cdn.example.com/hd_720p30_2500k.mp4","alert":"https://cdn.example.com/alert2.mp4","dup":"https://cdn.example.com/mezz_720p30_2500k.mp4"},"plain":"https://cdn.example.com/plain_360p30_800k.mp4","hls":{"main":"https://cdn.example.com/master.m3u8"},"f4m":{"clip":"https://cdn.example.com/clip.f4m"},"smil":{"clip":"https://cdn.example.com/clip.smil"},"num":42},"mobile":{"low":"https://cdn.example.com/plain_360p30_800k.mp4","other":"https://cdn.example.com/mobile.mp4"}}}]})J");
        if (has("api-app.espn.com/v1/video/clips/555"))
            return mk(R"J({"videos":[{"headline":"Bare Clip"}]})J");
        if (has("api-app.espn.com/v1/video/clips/999"))
            return mk(R"J({"videos":[{}]})J");

        // --- ESPNArticle / FiveThirtyEight pages ---
        if (has("espn.com/nba/story"))
            return mk("<html><div class=\"btn video-play-button big\" "
                      "data-id=\"4242\"></div></html>");
        if (has("espn.com/nba/empty"))
            return mk("<html>no video here</html>");
        if (has("fivethirtyeight.com/features/raiders"))
            return mk("<html><iframe width=\"640\" "
                      "src=\"https://fivethirtyeight.abcnews.go.com/"
                      "video/embed/123/456\"></iframe></html>");
        if (has("fivethirtyeight.com/features/empty"))
            return mk("<html>no embed</html>");

        // --- ESPNCricInfo API ---
        if (has("hs-consumer-api.espncricinfo.com") &&
            has("videoId=1289135"))
            return mk(R"J({"video":{"title":"Cric Title","summary":"Cric summary","publishedAt":"","recordedAt":"2023-01-28T10:00:00Z","duration":87.5,"playbacks":[{"type":"HLS","url":"https://cdn.example.com/master.m3u8"},{"type":"AUDIO","url":"https://cdn.example.com/audio.mp3"},{"type":"DASH","url":"https://cdn.example.com/manifest.mpd"},{"type":"HLS"}]}})J");
        if (has("hs-consumer-api.espncricinfo.com") &&
            has("videoId=777"))
            return mk(R"J({"video":{"title":"Bare Cric"}})J");

        // --- WatchESPN event API (per-uuid branches) ---
        if (has("watch-cdn.product.api.espn.com") &&
            has("id=11111111-2222-3333-4444-555555555555"))
            return mk(R"J({"playbackState":{"sourceId":"ESPN_FREE","name":"Free Game","posterHref":"https://img.example.com/free.jpg"},"tracking":{"duration":3600}})J");
        if (has("watch-cdn.product.api.espn.com") &&
            has("id=aaaaaaaa-2222-3333-4444-555555555555"))
            return mk(R"J({"playbackState":{"sourceId":"ESPN_TVE","name":"MVPD Game","posterHref":"https://img.example.com/mvpd.jpg"},"tracking":{"duration":7200}})J");
        if (has("watch-cdn.product.api.espn.com") &&
            has("id=bbbbbbbb-2222-3333-4444-555555555555"))
            return mk(R"J({"playbackState":{"sourceId":"ESPN_DTC_PLUS","name":"DTC Game","posterHref":"https://img.example.com/dtc.jpg","videoHref":"https://cdn.example.com/playback/{scenario}/manifest.json"},"tracking":{"duration":5400}})J");
        if (has("watch-cdn.product.api.espn.com") &&
            has("id=cccccccc-2222-3333-4444-555555555555"))
            return mk(R"J({"playbackState":{"name":"No Source"}})J");

        // --- WatchESPN asset API (FREE GET / MVPD POST) ---
        if (has("watch.auth.api.espn.com/video/auth/media/"))
            return mk(R"J({"stream":"https://cdn.example.com/master.m3u8"})J");

        // --- DTC: registerdisney refresh + bamgrid + playback ---
        if (has("registerdisney.go.com"))
            return mk(R"J({"data":{"token":{"id_token":"IDTOK"}}})J");
        if (has("espn.api.edge.bamgrid.com/devices"))
            return mk(R"J({"assertion":"DEVASSERT"})J");
        if (has("espn.api.edge.bamgrid.com/accounts/grant"))
            return mk(R"J({"assertion":"ACCTASSERT"})J");
        if (has("espn.api.edge.bamgrid.com/token")) {
            if (espn40_t_contains(body, "subject_token=DEVASSERT"))
                return mk(R"J({"access_token":"DEVTOK"})J");
            if (espn40_t_contains(body, "subject_token=ACCTASSERT"))
                return mk(R"J({"access_token":"ACCTTOK"})J");
            return std::nullopt;
        }
        if (has("cdn.example.com/playback/"))
            return mk(R"J({"stream":{"complete":[{"url":"https://cdn.example.com/master.m3u8"}]}})J");

        return std::nullopt;
    };
    return make_context(fetch);
}

// Dispatch through the draft registration set (first suitable wins),
// mirroring find_extractor()/extract_url() once merged.
static std::string espn40_t_dispatch_key(const std::string& url) {
    std::vector<std::shared_ptr<InfoExtractor>> ies;
    register_espn_extractors(ies);
    for (const auto& ie : ies)
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static Value espn40_t_extract(const std::string& url,
                              ExtractContext& ctx) {
    std::vector<std::shared_ptr<InfoExtractor>> ies;
    register_espn_extractors(ies);
    for (const auto& ie : ies)
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    throw UnsupportedError(url);
}

static void test_espn_dispatch() {
    // Registration set + load-bearing order (ESPN/WatchESPN first).
    std::vector<std::shared_ptr<InfoExtractor>> ies;
    register_espn_extractors(ies);
    CHECK_EQ(ies.size(), 5u);
    CHECK_EQ(ies[0]->ie_key(), std::string("ESPN"));
    CHECK_EQ(ies[1]->ie_key(), std::string("WatchESPN"));
    CHECK_EQ(ies[2]->ie_key(), std::string("ESPNArticle"));
    CHECK_EQ(ies[3]->ie_key(), std::string("FiveThirtyEight"));
    CHECK_EQ(ies[4]->ie_key(), std::string("ESPNCricInfo"));

    // Upstream ESPNIE _TESTS only_matching URLs.
    const char* espn_urls[] = {
        "http://espn.go.com/video/clip?id=10365079",
        "https://broadband.espn.go.com/video/clip?id=18910086",
        "http://nonredline.sports.espn.go.com/video/clip?id=19744672",
        "https://cdn.espn.go.com/video/clip/_/id/19771774",
        "http://www.espn.com/video/clip?id=10365079",
        "http://www.espn.com/video/clip/_/id/17989860",
        "https://espn.go.com/video/iframe/twitter/?cms=espn&id=10365079",
        "http://www.espnfc.us/video/espn-fc-tv/86/video/3319154/x",
        "http://www.espnfc.com/english-premier-league/23/video/3324163/x",
        "http://www.espn.com/espnw/video/26066627/x",
        "http://www.espn.com/watch/player?id=19141491",
        "http://www.espn.com/watch/player?bucketId=257&id=19505875",
    };
    for (const char* u : espn_urls)
        CHECK_EQ(espn40_t_dispatch_key(u), std::string("ESPN"));
    // match_id on the flattened (?x) pattern.
    CHECK_EQ(ies[0]->match_id(espn_urls[6]).value_or(""),
             std::string("10365079"));
    CHECK_EQ(ies[0]->match_id(espn_urls[10]).value_or(""),
             std::string("19141491"));

    // WatchESPN must win over ESPNArticle (upstream suitable()).
    CHECK_EQ(espn40_t_dispatch_key(
                 "https://www.espn.com/watch/player/_/id/"
                 "11ce417a-6ac9-42b6-8a15-46aeb9ad5710"),
             std::string("WatchESPN"));
    CHECK_EQ(espn40_t_dispatch_key(
                 "https://www.espn.com/espnplus/player/_/id/"
                 "90a2c85d-75e0-4b1e-a878-8e428a3cb2f3"),
             std::string("WatchESPN"));
    // ESPNArticle upstream only_matching URLs.
    CHECK_EQ(espn40_t_dispatch_key(
                 "http://espn.go.com/nba/recap?gameId=400793786"),
             std::string("ESPNArticle"));
    CHECK_EQ(espn40_t_dispatch_key(
                 "http://espn.go.com/blog/golden-state-warriors/post/"
                 "_/id/593/how-warriors-rapidly-regained-a-winning-edge"),
             std::string("ESPNArticle"));
    CHECK_EQ(espn40_t_dispatch_key(
                 "http://fivethirtyeight.com/features/"
                 "how-the-6-8-raiders-can-still-make-the-playoffs/"),
             std::string("FiveThirtyEight"));
    CHECK_EQ(espn40_t_dispatch_key(
                 "https://www.espncricinfo.com/video/"
                 "finch-chasing-comes-with-risks-1289135"),
             std::string("ESPNCricInfo"));
    CHECK_EQ(espn40_t_dispatch_key(
                 "https://www.espncricinfo.com/cricket-videos/"
                 "mitchell-santner-1356225"),
             std::string("ESPNCricInfo"));
    // Negatives: uppercase uuid, wrong hosts, bare root.
    CHECK_EQ(espn40_t_dispatch_key(
                 "https://www.espn.com/watch/player/_/id/"
                 "11CE417A-6AC9-42B6-8A15-46AEB9AD5710"),
             std::string("ESPNArticle"));  // article pattern swallows it
    CHECK_EQ(espn40_t_dispatch_key("https://example.com/video/clip?id=1"),
             std::string(""));
    CHECK_EQ(espn40_t_dispatch_key("https://www.espn.com/"),
             std::string(""));
}

static void test_espn_clip() {
    auto ctx = espn40_ctx();
    Value v = espn40_t_extract(
        "http://espn.go.com/video/clip?id=10365079", ctx);
    CHECK(espn40_t_seen(
        "http://api-app.espn.com/v1/video/clips/10365079"));
    CHECK_EQ(espn40_t_str(v, "id"), std::string("10365079"));
    CHECK_EQ(espn40_t_str(v, "title"), std::string("Clip Title"));
    // caption='' is falsey -> description fallback.
    CHECK_EQ(espn40_t_str(v, "description"),
             std::string("Clip description"));
    CHECK_EQ(espn40_t_str(v, "thumbnail"),
             std::string("https://img.example.com/thumb.jpg"));
    CHECK_EQ(espn40_t_num(v, "duration"), 1302.0);
    CHECK_EQ(espn40_t_num(v, "timestamp"), 1577934245.0);
    // Plain formats: mezzanine parent-key quirk + quality, hd parent
    // id, top-level string leaf with format_id=None, mobile leaf.
    const Value* mezz =
        espn40_t_format_by_url(v, "mezz_720p30_2500k.mp4");
    CHECK(mezz != nullptr);
    if (mezz) {
        CHECK_EQ(espn40_t_str(*mezz, "format_id"),
                 std::string("mezzanine"));
        CHECK_EQ(espn40_t_num(*mezz, "quality"), 1.0);
        CHECK_EQ(espn40_t_num(*mezz, "height"), 720.0);
        CHECK_EQ(espn40_t_num(*mezz, "fps"), 30.0);
        CHECK_EQ(espn40_t_num(*mezz, "tbr"), 2500.0);
    }
    const Value* hd = espn40_t_format_by_url(v, "hd_720p30_2500k.mp4");
    CHECK(hd != nullptr);
    if (hd) CHECK_EQ(espn40_t_str(*hd, "format_id"), std::string("hd"));
    const Value* plain =
        espn40_t_format_by_url(v, "plain_360p30_800k.mp4");
    CHECK(plain != nullptr);
    if (plain) {
        CHECK(espn40_t_is_null(*plain, "format_id"));
        CHECK_EQ(espn40_t_num(*plain, "height"), 360.0);
    }
    CHECK(espn40_t_format_by_url(v, "mobile.mp4") != nullptr);
    // alert leaves skipped at both levels; duplicates deduped.
    CHECK(espn40_t_format_by_url(v, "alert.mp4") == nullptr);
    CHECK(espn40_t_format_by_url(v, "alert2.mp4") == nullptr);
    // Manifest branches fetched (fatal=False): m3u8 2 + f4m 2 + smil 1
    // on top of 4 plain formats.
    CHECK(espn40_t_seen("cdn.example.com/master.m3u8"));
    CHECK(espn40_t_seen("cdn.example.com/clip.f4m"));
    CHECK(espn40_t_seen("cdn.example.com/clip.smil"));
    CHECK(espn40_t_format_by_url(v, "v1080.m3u8") != nullptr);
    CHECK(espn40_t_format_by_url(v, "low.mp4") != nullptr);
    CHECK(espn40_t_format_by_url(v, "smil/movie.mp4") != nullptr);
    CHECK_EQ(espn40_t_arr(v, "formats"), 9u);

    // Bare clip: upstream dict literal keeps the keys with None
    // values (dropped later by process_ie_result, not here);
    // formats always present.
    auto ctx2 = espn40_ctx();
    Value bare = espn40_t_extract(
        "http://www.espn.com/video/clip?id=555", ctx2);
    CHECK_EQ(espn40_t_str(bare, "title"), std::string("Bare Clip"));
    CHECK_EQ(espn40_t_arr(bare, "formats"), 0u);
    CHECK(espn40_t_is_null(bare, "description"));
    CHECK(espn40_t_is_null(bare, "thumbnail"));
    CHECK(espn40_t_is_null(bare, "timestamp"));
    CHECK(espn40_t_is_null(bare, "duration"));

    // Missing headline: Python KeyError -> ExtractorError.
    auto ctx3 = espn40_ctx();
    CHECK_THROWS(espn40_t_extract(
        "http://www.espn.com/video/clip?id=999", ctx3));
}

static void test_espn_article_and_538() {
    auto ctx = espn40_ctx();
    Value v = espn40_t_extract("https://www.espn.com/nba/story", ctx);
    CHECK_EQ(espn40_t_str(v, "_type"), std::string("url"));
    CHECK_EQ(espn40_t_str(v, "url"),
             std::string("http://espn.go.com/video/clip?id=4242"));
    CHECK_EQ(espn40_t_str(v, "ie_key"), std::string("ESPN"));

    auto ctx2 = espn40_ctx();
    CHECK_THROWS(
        espn40_t_extract("https://www.espn.com/nba/empty", ctx2));

    auto ctx3 = espn40_ctx();
    Value f = espn40_t_extract(
        "https://fivethirtyeight.com/features/raiders", ctx3);
    CHECK_EQ(espn40_t_str(f, "_type"), std::string("url"));
    CHECK_EQ(espn40_t_str(f, "url"),
             std::string("https://fivethirtyeight.abcnews.go.com/"
                         "video/embed/123/456"));
    CHECK_EQ(espn40_t_str(f, "ie_key"), std::string("AbcNewsVideo"));

    auto ctx4 = espn40_ctx();
    CHECK_THROWS(espn40_t_extract(
        "https://fivethirtyeight.com/features/empty", ctx4));
}

static void test_espn_cricinfo() {
    auto ctx = espn40_ctx();
    Value v = espn40_t_extract(
        "https://www.espncricinfo.com/video/finch-1289135", ctx);
    CHECK(espn40_t_seen("videoId=1289135"));
    CHECK_EQ(espn40_t_str(v, "id"), std::string("1289135"));
    CHECK_EQ(espn40_t_str(v, "title"), std::string("Cric Title"));
    CHECK_EQ(espn40_t_str(v, "description"),
             std::string("Cric summary"));
    // publishedAt='' skipped by dict_get -> recordedAt.
    CHECK_EQ(espn40_t_str(v, "upload_date"), std::string("20230128"));
    CHECK_EQ(espn40_t_num(v, "duration"), 87.5);
    // HLS 2 formats + AUDIO 1; DASH and url-less HLS ignored.
    CHECK_EQ(espn40_t_arr(v, "formats"), 3u);
    const Value* audio = espn40_t_format_by_url(v, "audio.mp3");
    CHECK(audio != nullptr);
    if (audio)
        CHECK_EQ(espn40_t_str(*audio, "vcodec"), std::string("none"));
    CHECK(espn40_t_sub_count(v, "en") >= 1u);

    auto ctx2 = espn40_ctx();
    Value bare = espn40_t_extract(
        "https://www.espncricinfo.com/video/bare-777", ctx2);
    CHECK_EQ(espn40_t_arr(bare, "formats"), 0u);
    CHECK(espn40_t_has(bare, "subtitles"));
    CHECK(espn40_t_is_null(bare, "description"));
    CHECK(espn40_t_is_null(bare, "upload_date"));
    CHECK(espn40_t_is_null(bare, "duration"));
}

static void test_watch_espn_free() {
    auto ctx = espn40_ctx();
    Value v = espn40_t_extract(
        "https://www.espn.com/watch/player/_/id/"
        "11111111-2222-3333-4444-555555555555",
        ctx);
    CHECK(espn40_t_seen("watch-cdn.product.api.espn.com"));
    // Placeholder apikey, never the upstream literal.
    CHECK(espn40_t_seen("asset?apikey=PLACEHOLDER_ESPN_ASSET_APIKEY"));
    CHECK_EQ(espn40_t_str(v, "id"),
             std::string("11111111-2222-3333-4444-555555555555"));
    CHECK_EQ(espn40_t_str(v, "title"), std::string("Free Game"));
    CHECK_EQ(espn40_t_str(v, "thumbnail"),
             std::string("https://img.example.com/free.jpg"));
    CHECK_EQ(espn40_t_num(v, "duration"), 3600.0);
    CHECK_EQ(espn40_t_arr(v, "formats"), 2u);
    CHECK(espn40_t_sub_count(v, "en") >= 1u);
    const Value* headers = v.find("http_headers");
    CHECK(headers != nullptr && headers->is_object() &&
          headers->as_object().empty());
}

static void test_watch_espn_mvpd() {
    auto ctx = espn40_ctx();
    Value v = espn40_t_extract(
        "https://www.espn.com/watch/player/_/id/"
        "aaaaaaaa-2222-3333-4444-555555555555",
        ctx);
    CHECK_EQ(espn40_t_str(v, "title"), std::string("MVPD Game"));
    CHECK_EQ(espn40_t_num(v, "duration"), 7200.0);
    CHECK_EQ(espn40_t_arr(v, "formats"), 2u);
    // AdobePass stub: downstream asset POST still made, carrying
    // quote_plus(base64(placeholder auth)) -- see oracle.
    CHECK(espn40_t_seen("asset?apikey=PLACEHOLDER_ESPN_ASSET_APIKEY"));
    CHECK(espn40_t_seen_body(
        "adobeToken=UExBQ0VIT0xERVJfQURPQkVQQVNTX0FVVEg%3D"));
    CHECK(espn40_t_seen_body("&drmSupport=HLS"));
    const Value* headers = v.find("http_headers");
    CHECK(headers != nullptr && headers->is_object() &&
          headers->as_object().empty());
}

static void test_watch_espn_dtc() {
    auto ctx = espn40_ctx();
    Value v = espn40_t_extract(
        "https://www.espn.com/espnplus/player/_/id/"
        "bbbbbbbb-2222-3333-4444-555555555555",
        ctx);
    CHECK_EQ(espn40_t_str(v, "title"), std::string("DTC Game"));
    CHECK_EQ(espn40_t_num(v, "duration"), 5400.0);
    CHECK_EQ(espn40_t_arr(v, "formats"), 2u);
    // Cookie/JWT stubbed: placeholder refresh token posted, then the
    // full bamgrid exchange still executed.
    CHECK(espn40_t_seen("registerdisney.go.com/jgc/v6/client/"
                        "ESPN-ONESITE.WEB-PROD/guest/refresh-auth"));
    CHECK(espn40_t_seen_body("PLACEHOLDER_ESPN_REFRESH_TOKEN"));
    CHECK(espn40_t_seen("espn.api.edge.bamgrid.com/devices"));
    CHECK(espn40_t_seen("espn.api.edge.bamgrid.com/accounts/grant"));
    CHECK(espn40_t_seen_body("\"deviceFamily\":\"android\""));
    CHECK(espn40_t_seen_body("\"id_token\":\"IDTOK\""));
    // Bearer placeholder API key on devices/token; raw device token
    // on accounts/grant; account token on playback.
    CHECK(espn40_t_seen_header(
        "Authorization: Bearer PLACEHOLDER_ESPN_API_KEY"));
    CHECK(espn40_t_seen_header("Authorization: DEVTOK"));
    CHECK(espn40_t_seen_header("Authorization: ACCTTOK"));
    CHECK(espn40_t_seen_header(
        "Accept: application/vnd.media-service+json; version=5"));
    // Form-encoded token payloads, upstream insertion order.
    CHECK(espn40_t_seen_body(
        "subject_token=DEVASSERT&subject_token_type="
        "urn%3Abamtech%3Aparams%3Aoauth%3Atoken-type%3Adevice&"
        "platform=android&grant_type="
        "urn%3Aietf%3Aparams%3Aoauth%3Agrant-type%3Atoken-exchange"));
    CHECK(espn40_t_seen_body("subject_token=ACCTASSERT"));
    // videoHref {scenario} substitution.
    CHECK(espn40_t_seen("cdn.example.com/playback/browser~ssai/"
                        "manifest.json"));
    const Value* headers = v.find("http_headers");
    CHECK(headers != nullptr);
    if (headers)
        CHECK_EQ(espn40_t_str(*headers, "authorization"),
                 std::string("ACCTTOK"));
}

static void test_watch_espn_errors() {
    // Missing sourceId: Python TypeError -> ExtractorError.
    auto ctx = espn40_ctx();
    CHECK_THROWS(espn40_t_extract(
        "https://www.espn.com/watch/player/_/id/"
        "cccccccc-2222-3333-4444-555555555555",
        ctx));
}

void run_espn_tests() {
    test_espn_dispatch();
    test_espn_clip();
    test_espn_article_and_538();
    test_espn_cricinfo();
    test_watch_espn_free();
    test_watch_espn_mvpd();
    test_watch_espn_dtc();
    test_watch_espn_errors();
}

int main() {
    run_radiofrance_tests();
    run_tencent_tests();
    run_espn_tests();
    return test_finish("extractors_group40");
}
