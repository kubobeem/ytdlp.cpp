// Tests for extractors_rtlnl_fourtube_linkedin_mxplayer_rokfin (batch1). Canned fixtures only.
#include "extractors_rtlnl_fourtube_linkedin_mxplayer_rokfin.hpp"

// ===== rtlnl tests =====
// DRAFT tests for batch1 rtlnl.py portion. Canned fixtures only;
// no real site is contacted. Fixtures/expected values mirror
// batch1_draft_rtlnl_oracle.py.
//
// Coordinator: paste into the batch1 test file, call
// run_rtlnl_tests() from main(), and (once
// register_rtlnl_extractors is merged into the group registration)
// optionally switch rtl_t_extract() to extract_url(); the dispatch
// checks below pin the registration set/order either way (order IS
// load-bearing here; see the .cpp header).
// Standalone check used while drafting:
//   g++ -std=c++17 -DRTLNL_B1_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch1_draft_rtlnl.cpp
//     batch1_draft_rtlnl_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_rtlnl_b1
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch1_draft_rtlnl.cpp (coordinator: group header).
void register_rtlnl_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool rtl_t_contains(const std::string& s,
                           const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool rtl_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string rtl_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double rtl_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1;
}
static bool rtl_t_bool(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_bool() && p->as_bool();
}
static size_t rtl_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& rtl_t_at(const Value& v, const char* k,
                             size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log ("url|video_id") + warnings (reset by rtl_t_ctx()).
static std::vector<std::string> rtl_seen;
static std::vector<std::string> rtl_warnings;
static int rtl_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : rtl_seen)
        if (rtl_t_contains(u, sub)) ++n;
    return n;
}

// Master playlist with two variants + one subtitle rendition.
static const char* kRtlMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\","
    "NAME=\"English\",LANGUAGE=\"en\","
    "URI=\"https://cdn.example.com/subs/en.m3u8\"\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/tele/720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/tele/360.m3u8\n";
static const char* kRtlSingleM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360\n"
    "https://cdn.example.com/single/360.m3u8\n";

// og meta page wrapper for the rtl.lu fixtures.
static std::string rtl_t_page(const std::string& title,
                              const std::string& desc,
                              const std::string& image,
                              const std::string& body) {
    std::string page = "<html><head>";
    if (!title.empty())
        page += "<meta property=\"og:title\" content=\"" + title +
                "\">";
    if (!desc.empty())
        page += "<meta property=\"og:description\" content=\"" +
                desc + "\">";
    if (!image.empty())
        page += "<meta property=\"og:image\" content=\"" + image +
                "\">";
    page += "</head><body>" + body + "</body></html>";
    return page;
}

static ExtractContext rtl_t_ctx() {
    rtl_seen.clear();
    rtl_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        rtl_seen.push_back(u + "|" + req.video_id.value_or(""));
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return rtl_t_contains(u, sub);
        };

        // --- m3u8 manifests ---
        if (has("manifest.example.com/vod/main.m3u8"))
            return mk(kRtlMasterM3u8);
        if (has("manifest.us.rtl.nl/vod/default.m3u8"))
            return mk(kRtlSingleM3u8);
        if (has("cdn.example.com/tele/master.m3u8"))
            return mk(kRtlMasterM3u8);
        if (has("cdn.example.com/five/master.m3u8"))
            return mk(kRtlSingleM3u8);
        if (has("cdn.example.com/live/master.m3u8"))
            return mk(kRtlSingleM3u8);
        if (has("cdn.example.com/first/master.m3u8"))
            return mk(kRtlSingleM3u8);
        // cdn.example.com/missing/master.m3u8 and
        // manifest.example.com/vod/missing.m3u8: fetch failure.

        // --- RtlNl s4m JSON (uuid= routes) ---
        if (has("uuid=0bd1384d-d970-3086-98bb-5c104e10c26f"))
            return mk(R"J({"material":[{"title":"Sub title","synopsis":"A description","videopath":"/vod/main.m3u8","original_date":1593293400,"duration":"11:01.08"}],"abstracts":[{"name":"RTL Nieuws"}],"meta":{"videohost":"https://manifest.example.com","poster_base_url":"//screenshots.example.com/sz=640x360/uuid=","\"thumb_base_url\"":"https://screenshots.example.com/sz=320x180/uuid=","thumb_base_url":"https://wrong.example.com/sz=1x1/uuid="}})J");
        if (has("uuid=aaaaaaaa-1111-2222-3333-444444444444"))
            // No meta at all: default videohost, no thumbnails,
            // no subtitle/synopsis/duration.
            return mk(R"J({"material":[{"videopath":"/vod/default.m3u8","original_date":1461951000}],"abstracts":[{"name":"RTL Nieuws"}]})J");
        if (has("uuid=bbbbbbbb-1111-2222-3333-444444444444"))
            // Sparse: '' subtitle/synopsis, numeric duration,
            // null original_date, poster without /sz=, unquoted
            // thumb_base_url only (ignored upstream), explicit
            // videohost.
            return mk(R"J({"material":[{"title":"","synopsis":"","videopath":"/vod/main.m3u8","original_date":null,"duration":123}],"abstracts":[{"name":"Sparse"}],"meta":{"videohost":"https://manifest.example.com","poster_base_url":"https://img.example.com/poster?uuid=","thumb_base_url":"https://wrong.example.com/sz=1x1/uuid="}})J");
        if (has("uuid=cccccccc-1111-2222-3333-444444444444"))
            // Manifest fetch will fail: fatal=False upstream.
            return mk(R"J({"material":[{"synopsis":"No manifest","videopath":"/vod/missing.m3u8","original_date":1424039400,"duration":"0:30.474"}],"abstracts":[{"name":"RTL Nieuws"}],"meta":{"videohost":"https://manifest.example.com"}})J");
        if (has("uuid=e0000001-0000-0000-0000-000000000001"))
            return mk(R"J({"material":[],"abstracts":[{"name":"X"}]})J");
        if (has("uuid=e0000002-0000-0000-0000-000000000002"))
            return mk(R"J({"material":[{"videopath":"/vod/main.m3u8","original_date":1}]})J");
        if (has("uuid=e0000003-0000-0000-0000-000000000003"))
            return mk(R"J({"material":[{"videopath":"/vod/main.m3u8","original_date":1}],"abstracts":[{}]})J");
        if (has("uuid=e0000004-0000-0000-0000-000000000004"))
            // Numeric subtitle: f-string-stringified upstream.
            return mk(R"J({"material":[{"title":42,"videopath":"/vod/main.m3u8","original_date":1}],"abstracts":[{"name":"X"}],"meta":{"videohost":"https://manifest.example.com"}})J");
        if (has("uuid=e000000d-0000-0000-0000-00000000000d"))
            // Numeric name with a subtitle: TypeError upstream.
            return mk(R"J({"material":[{"title":"Sub","videopath":"/vod/main.m3u8","original_date":1}],"abstracts":[{"name":42}]})J");
        if (has("uuid=e0000005-0000-0000-0000-000000000005"))
            return mk(R"J({"material":[{"original_date":1}],"abstracts":[{"name":"X"}]})J");
        if (has("uuid=e0000006-0000-0000-0000-000000000006"))
            return mk(R"J({"material":[{"videopath":"/vod/main.m3u8","original_date":1}],"abstracts":[{"name":"X"}],"meta":{"videohost":null}})J");
        if (has("uuid=e0000007-0000-0000-0000-000000000007"))
            return mk(R"J({"material":[{"videopath":"/vod/main.m3u8","original_date":1}],"abstracts":[{"name":"X"}],"meta":null})J");
        if (has("uuid=e0000008-0000-0000-0000-000000000008"))
            return mk(R"J({"material":["junk"],"abstracts":[{"name":"X"}]})J");
        if (has("uuid=e0000009-0000-0000-0000-000000000009"))
            return mk(R"J({"material":[{"videopath":"/vod/main.m3u8","original_date":1}],"abstracts":[{"name":"X"}],"meta":{"videohost":"https://manifest.example.com","poster_base_url":42}})J");
        if (has("uuid=e000000a-0000-0000-0000-00000000000a"))
            // Non-string name/synopsis, no subtitle: copied
            // verbatim upstream.
            return mk(R"J({"material":[{"synopsis":7,"videopath":"/vod/main.m3u8","original_date":1}],"abstracts":[{"name":42}],"meta":{"videohost":"https://manifest.example.com"}})J");
        if (has("uuid=e000000b-0000-0000-0000-00000000000b"))
            return mk(R"J([{"material":[]}])J");
        if (has("uuid=e000000c-0000-0000-0000-00000000000c"))
            // original_date missing: throws only after the
            // manifest fetch, as upstream.
            return mk(R"J({"material":[{"videopath":"/vod/main.m3u8"}],"abstracts":[{"name":"X"}],"meta":{"videohost":"https://manifest.example.com"}})J");
        // uuid=ffffffff-... : JSON fetch failure.

        // --- RTLLu pages (specific before generic) ---
        if (has("rtl.lu/tele/live-2"))
            return mk(rtl_t_page(
                "RTL - Tele LIVE 2", "", "",
                "<rtl-player hls=\"https://cdn.example.com/live/"
                "master.m3u8\" poster=\"https://img.example.com/"
                "channel2.jpg\"></rtl-player>"));
        if (has("rtl.lu/tele/live-3"))
            return mk(rtl_t_page(
                "RTL - Tele LIVE 3", "", "",
                "<rtl-player hls=\"https://cdn.example.com/live/"
                "master.m3u8\"></rtl-player>"));
        if (has("rtl.lu/tele/live"))
            return mk(rtl_t_page(
                "RTL - Tele LIVE", "Live desc",
                "https://img.example.com/og-live.jpg",
                "<rtl-player hls=\"https://cdn.example.com/live/"
                "master.m3u8\" poster=\"https://img.example.com/"
                "channel1.jpg\"></rtl-player>"));
        if (has("rtl.lu/radio/lauschteren"))
            return mk(rtl_t_page(
                "RTL - Radio LIVE", "", "",
                "<rtl-player hls=\"https://cdn.example.com/live/"
                "master.m3u8\" poster=\"https://img.example.com/"
                "rtlradiowebtv.jpg\"></rtl-player>"));
        if (has("rtl.lu/video/3266757"))
            return mk(rtl_t_page(
                "Informatiounsversammlung", "Tele desc",
                "https://img.example.com/og-tele.jpg",
                "<rtl-player hls=\"https://cdn.example.com/tele/"
                "master.m3u8\" poster=\"https://img.example.com/"
                "tele.jpg\"></rtl-player>"
                "<rtl-audioplayer src=\"https://cdn.example.com/"
                "tele.mp3\"></rtl-audioplayer>"));
        if (has("rtl.lu/tele/de-journal/v/3266758"))
            // Audio only, no poster: og thumbnail fallback.
            return mk(rtl_t_page(
                "De Journal", "",
                "https://img.example.com/journal.jpg",
                "<rtl-audioplayer src=\"https://cdn.example.com/"
                "journal.mp3\"></rtl-audioplayer>"));
        if (has("rtl.lu/sport/news/a/1934360"))
            return mk(rtl_t_page(
                "Sport News", "Sport desc",
                "https://img.example.com/sport.jpg",
                "<rtl-audioplayer src=\"https://cdn.example.com/"
                "sport.mp3\"></rtl-audioplayer>"));
        if (has("5minutes.rtl.lu/espace-frontaliers/"
                "frontaliers-en-questions/a/1853173"))
            return mk(rtl_t_page(
                "Frontaliers", "5min desc", "",
                "<rtl-player hls = \"https://cdn.example.com/five/"
                "master.m3u8\" poster=\"https://img.example.com/"
                "five.jpg\"></rtl-player>"));
        if (has("today.rtl.lu/entertainment/news/a/1936203"))
            // Neither player: formats [], subtitles {}.
            return mk(rtl_t_page(
                "Once Upon A Time", "Witchy desc",
                "https://img.example.com/today.jpg",
                "<p>no player</p>"));
        if (has("rtl.lu/radio/5-vir-12/s/4033058"))
            return mk(rtl_t_page(
                "5 vir 12 - Stau um Stau", "Radio desc",
                "https://img.example.com/radio.jpg",
                "<rtl-audioplayer src=\"https://cdn.example.com/"
                "radio.mp3\"></rtl-audioplayer>"));
        if (has("rtl.lu/video/777001"))
            // Single-quoted hls does not match upstream's regex;
            // double-quoted audio still does.
            return mk(rtl_t_page(
                "Single Quote", "", "",
                "<rtl-player hls='https://cdn.example.com/tele/"
                "master.m3u8' poster='https://img.example.com/"
                "sq.jpg'></rtl-player>"
                "<rtl-audioplayer src=\"https://cdn.example.com/"
                "sq.mp3\"></rtl-audioplayer>"));
        if (has("rtl.lu/video/777002"))
            // No og tags, no player.
            return mk("<html><body>bare</body></html>");
        if (has("rtl.lu/video/777003"))
            // Video manifest fetch fails: fatal=True upstream.
            return mk(rtl_t_page(
                "Broken", "", "",
                "<rtl-player hls=\"https://cdn.example.com/"
                "missing/master.m3u8\"></rtl-player>"));
        if (has("rtl.lu/video/777005"))
            // Poster before hls; first player wins.
            return mk(rtl_t_page(
                "Two Players", "", "",
                "<rtl-player poster=\"https://img.example.com/"
                "first.jpg\" hls=\"https://cdn.example.com/first/"
                "master.m3u8\"></rtl-player>"
                "<rtl-player hls=\"https://cdn.example.com/tele/"
                "master.m3u8\" poster=\"https://img.example.com/"
                "second.jpg\"></rtl-player>"));
        // rtl.lu/video/777004: webpage fetch failure.

        return std::nullopt;
    };
    return make_context(fetch, Value::object({}),
                        [](const std::string& w) {
                            rtl_warnings.push_back(w);
                        });
}

static std::vector<std::shared_ptr<InfoExtractor>>
rtl_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_rtlnl_extractors(out);
    return out;
}
// First suitable extractor's ie_key (dispatch), "" when none.
static std::string rtl_t_dispatch(const std::string& url) {
    for (auto& ie : rtl_t_extractors())
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static Value rtl_t_extract(const std::string& url,
                           ExtractContext& ctx) {
    for (auto& ie : rtl_t_extractors())
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    throw UnsupportedError(url);
}

static void rtl_test_dispatch() {
    auto ies = rtl_t_extractors();
    CHECK_EQ(ies.size(), size_t(5));
    // _extractors.py order, not file order (load-bearing).
    CHECK_EQ(ies[0]->ie_key(), std::string("RTLLuArticle"));
    CHECK_EQ(ies[1]->ie_key(), std::string("RTLLuLive"));
    CHECK_EQ(ies[2]->ie_key(), std::string("RTLLuRadio"));
    CHECK_EQ(ies[3]->ie_key(), std::string("RTLLuTeleVOD"));
    CHECK_EQ(ies[4]->ie_key(), std::string("RtlNl"));

    // RtlNl upstream _TESTS URLs (incl. only_matching).
    CHECK_EQ(rtl_t_dispatch("https://www.rtlxl.nl/programma/"
                            "rtl-nieuws/0bd1384d-d970-3086-98bb-"
                            "5c104e10c26f"),
             std::string("RtlNl"));
    CHECK_EQ(rtl_t_dispatch("http://www.rtlxl.nl/#!/rtl-nieuws-"
                            "132237/82b1aad1-4a14-3d7b-b554-"
                            "b0aed1b2c416"),
             std::string("RtlNl"));
    CHECK_EQ(rtl_t_dispatch("http://www.rtl.nl/system/videoplayer/"
                            "derden/rtlnieuws/video_embed.html"
                            "#uuid=84ae5571-ac25-4225-ae0c-"
                            "ef8d9efb2aed/autoplay=false"),
             std::string("RtlNl"));
    CHECK_EQ(rtl_t_dispatch("http://www.rtlxl.nl/#!/afl-2-257632/"
                            "52a74543-c504-4cde-8aa8-ec66fe8d68a7"),
             std::string("RtlNl"));
    CHECK_EQ(rtl_t_dispatch("http://www.rtl.nl/system/videoplayer/"
                            "derden/embed.html#!/uuid=bb0353b0-d6a4-"
                            "1dad-90e9-18fe75b8d1f0"),
             std::string("RtlNl"));
    CHECK_EQ(rtl_t_dispatch("http://rtlxl.nl/?_ga=1.204735956."
                            "572365465.1466978370#!/rtl-nieuws-"
                            "132237/3c487912-023b-49ac-903e-"
                            "2c5d79f8410f"),
             std::string("RtlNl"));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.nl/video/c603c9c2-"
                            "601d-4b5e-8175-64f1e942dc7d/"),
             std::string("RtlNl"));
    CHECK_EQ(rtl_t_dispatch("https://static.rtl.nl/embed/?uuid="
                            "1a2970fc-5c0b-43ff-9fdc-927e39e6d1bc"
                            "&autoplay=false"),
             std::string("RtlNl"));
    CHECK_EQ(rtl_t_dispatch("https://embed.rtl.nl/#uuid=84ae5571-"
                            "ac25-4225-ae0c-ef8d9efb2aed/"
                            "autoplay=false"),
             std::string("RtlNl"));
    CHECK_EQ(rtl_t_dispatch("https://rtl.nl/video/c603c9c2-601d-"
                            "4b5e-8175-64f1e942dc7d"),
             std::string("RtlNl"));
    // Uppercase hex is outside [0-9a-f-]; host suffix does not
    // match; embed.rtl.nl needs the #uuid= form.
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.nl/video/C603C9C2-"
                            "601D-4B5E-8175-64F1E942DC7D/"),
             std::string(""));
    CHECK_EQ(rtl_t_dispatch("https://rtl.nl.evil.example.com/"
                            "video/c603c9c2-601d-4b5e-8175-"
                            "64f1e942dc7d/"),
             std::string(""));
    CHECK_EQ(rtl_t_dispatch("https://embed.rtl.nl/?uuid=84ae5571-"
                            "ac25-4225-ae0c-ef8d9efb2aed"),
             std::string(""));
    CHECK_EQ(rtl_t_dispatch("https://www.rtlxl.nl/programma/"
                            "rtl-nieuws/"),
             std::string(""));

    // RTLLu upstream _TESTS URLs.
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/tele/"
                            "de-journal-vun-der-tele/v/3266757.html"),
             std::string("RTLLuTeleVOD"));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/video/3295215"),
             std::string("RTLLuTeleVOD"));
    CHECK_EQ(rtl_t_dispatch("https://rtl.lu/video/3295215"),
             std::string("RTLLuTeleVOD"));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/sport/news/a/"
                            "1934360.html"),
             std::string("RTLLuArticle"));
    CHECK_EQ(rtl_t_dispatch("https://5minutes.rtl.lu/espace-"
                            "frontaliers/frontaliers-en-questions/"
                            "a/1853173.html"),
             std::string("RTLLuArticle"));
    CHECK_EQ(rtl_t_dispatch("https://today.rtl.lu/entertainment/"
                            "news/a/1936203.html"),
             std::string("RTLLuArticle"));
    // Article subdomain is required upstream; .html is required.
    CHECK_EQ(rtl_t_dispatch("https://rtl.lu/sport/news/a/"
                            "1934360.html"),
             std::string(""));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/sport/news/a/"
                            "1934360"),
             std::string(""));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/tele/live"),
             std::string("RTLLuLive"));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/tele/live-2"),
             std::string("RTLLuLive"));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/radio/lauschteren"),
             std::string("RTLLuLive"));
    // Unanchored Live tail, as upstream.
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/tele/live-3"),
             std::string("RTLLuLive"));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/tele/livefoo"),
             std::string("RTLLuLive"));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/tele/live-2x"),
             std::string("RTLLuLive"));
    // Live/Radio require www. upstream.
    CHECK_EQ(rtl_t_dispatch("https://rtl.lu/tele/live"),
             std::string(""));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/radio/5-vir-12/s/"
                            "4033058.html"),
             std::string("RTLLuRadio"));
    CHECK_EQ(rtl_t_dispatch("https://rtl.lu/radio/5-vir-12/s/"
                            "4033058.html"),
             std::string(""));
    CHECK_EQ(rtl_t_dispatch("https://example.com/video/123"),
             std::string(""));

    // Load-bearing overlaps: _extractors.py order decides.
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/tele/live/a/"
                            "123.html"),
             std::string("RTLLuArticle"));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/video/123/a/"
                            "456.html"),
             std::string("RTLLuArticle"));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/tele/live/v/"
                            "123.html"),
             std::string("RTLLuLive"));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/radio/lauschteren/"
                            "s/123.html"),
             std::string("RTLLuLive"));
    CHECK_EQ(rtl_t_dispatch("https://www.rtl.lu/radio/live/s/123"),
             std::string("RTLLuLive"));
}

static void rtl_test_rtlnl() {
    {
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract(
            "https://www.rtlxl.nl/programma/rtl-nieuws/0bd1384d-"
            "d970-3086-98bb-5c104e10c26f",
            ctx);
        CHECK_EQ(rtl_t_str(v, "id"),
                 std::string("0bd1384d-d970-3086-98bb-"
                             "5c104e10c26f"));
        // abstracts[0].name + ' - ' + material.title.
        CHECK_EQ(rtl_t_str(v, "title"),
                 std::string("RTL Nieuws - Sub title"));
        CHECK_EQ(rtl_t_str(v, "description"),
                 std::string("A description"));
        CHECK_NEAR(rtl_t_num(v, "timestamp"), 1593293400, 0.5);
        CHECK_NEAR(rtl_t_num(v, "duration"), 661.08, 0.001);
        CHECK_EQ(rtl_seen_count(
                     "http://www.rtl.nl/system/s4m/vfd/version=2/"
                     "uuid=0bd1384d-d970-3086-98bb-5c104e10c26f/"
                     "fmt=adaptive/|0bd1384d"),
                 1);
        CHECK_EQ(rtl_seen_count("manifest.example.com/vod/"
                                "main.m3u8|0bd1384d"),
                 1);
        // m3u8 formats: ext mp4, m3u8_id 'hls'.
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(2));
        const Value& f0 = rtl_t_at(v, "formats", 0);
        CHECK_EQ(rtl_t_str(f0, "url"),
                 std::string("https://cdn.example.com/tele/"
                             "720.m3u8"));
        CHECK_EQ(rtl_t_str(f0, "ext"), std::string("mp4"));
        CHECK(rtl_t_contains(rtl_t_str(f0, "format_id"), "hls"));
        CHECK_NEAR(rtl_t_num(f0, "height"), 720, 0.5);
        CHECK_NEAR(rtl_t_num(f0, "tbr"), 2000, 0.5);
        const Value& f1 = rtl_t_at(v, "formats", 1);
        CHECK_NEAR(rtl_t_num(f1, "height"), 360, 0.5);
        // Thumbnails: poster_base_url (proto-relative -> https)
        // then the literally-quoted '"thumb_base_url"' key; the
        // unquoted thumb_base_url is ignored.
        CHECK_EQ(rtl_t_arr(v, "thumbnails"), size_t(2));
        const Value& t0 = rtl_t_at(v, "thumbnails", 0);
        CHECK_EQ(rtl_t_str(t0, "url"),
                 std::string("https://screenshots.example.com/"
                             "sz=640x360/uuid=0bd1384d-d970-3086-"
                             "98bb-5c104e10c26f"));
        CHECK_NEAR(rtl_t_num(t0, "width"), 640, 0.5);
        CHECK_NEAR(rtl_t_num(t0, "height"), 360, 0.5);
        const Value& t1 = rtl_t_at(v, "thumbnails", 1);
        CHECK_EQ(rtl_t_str(t1, "url"),
                 std::string("https://screenshots.example.com/"
                             "sz=320x180/uuid=0bd1384d-d970-3086-"
                             "98bb-5c104e10c26f"));
        CHECK_NEAR(rtl_t_num(t1, "width"), 320, 0.5);
        CHECK_NEAR(rtl_t_num(t1, "height"), 180, 0.5);
    }
    {
        // No meta: default videohost, empty thumbnails, name-only
        // title, description/duration dropped.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract(
            "https://www.rtl.nl/video/aaaaaaaa-1111-2222-3333-"
            "444444444444/",
            ctx);
        CHECK_EQ(rtl_t_str(v, "title"), std::string("RTL Nieuws"));
        CHECK(!rtl_t_has(v, "description"));
        CHECK(!rtl_t_has(v, "duration"));
        CHECK_NEAR(rtl_t_num(v, "timestamp"), 1461951000, 0.5);
        CHECK_EQ(rtl_t_arr(v, "thumbnails"), size_t(0));
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(1));
        CHECK_EQ(rtl_seen_count("http://manifest.us.rtl.nl/vod/"
                                "default.m3u8|aaaaaaaa"),
                 1);
    }
    {
        // Sparse: '' subtitle ignored, '' synopsis kept, numeric
        // duration and null timestamp dropped, poster without
        // /sz= has no width/height, unquoted thumb key ignored.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract(
            "https://embed.rtl.nl/#uuid=bbbbbbbb-1111-2222-3333-"
            "444444444444",
            ctx);
        CHECK_EQ(rtl_t_str(v, "title"), std::string("Sparse"));
        CHECK(rtl_t_has(v, "description"));
        CHECK_EQ(rtl_t_str(v, "description"), std::string(""));
        CHECK(!rtl_t_has(v, "timestamp"));
        CHECK(!rtl_t_has(v, "duration"));
        CHECK_EQ(rtl_t_arr(v, "thumbnails"), size_t(1));
        const Value& t0 = rtl_t_at(v, "thumbnails", 0);
        CHECK_EQ(rtl_t_str(t0, "url"),
                 std::string("https://img.example.com/poster?"
                             "uuid=bbbbbbbb-1111-2222-3333-"
                             "444444444444"));
        CHECK(!rtl_t_has(t0, "width"));
        CHECK(!rtl_t_has(t0, "height"));
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(2));
    }
    {
        // Manifest fetch failure is fatal=False upstream:
        // formats [] and the rest still returns.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract(
            "https://static.rtl.nl/embed/?uuid=cccccccc-1111-2222-"
            "3333-444444444444&autoplay=false",
            ctx);
        CHECK_EQ(rtl_t_str(v, "title"), std::string("RTL Nieuws"));
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(0));
        CHECK_NEAR(rtl_t_num(v, "duration"), 30.474, 0.001);
        CHECK_EQ(rtl_t_arr(v, "thumbnails"), size_t(0));
    }
    {
        // Non-string name/synopsis copied verbatim (no subtitle).
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract(
            "https://www.rtl.nl/video/e000000a-0000-0000-0000-"
            "00000000000a/",
            ctx);
        CHECK_NEAR(rtl_t_num(v, "title"), 42, 0.5);
        CHECK_NEAR(rtl_t_num(v, "description"), 7, 0.5);
    }
    // Error paths (KeyError/TypeError upstream -> ExtractorError).
    const char* bad_uuids[] = {
        "e0000001-0000-0000-0000-000000000001",  // material []
        "e0000002-0000-0000-0000-000000000002",  // no abstracts
        "e0000003-0000-0000-0000-000000000003",  // no name
        "e0000005-0000-0000-0000-000000000005",  // no videopath
        "e0000006-0000-0000-0000-000000000006",  // videohost null
        "e0000007-0000-0000-0000-000000000007",  // meta null
        "e0000008-0000-0000-0000-000000000008",  // material[0] str
        "e0000009-0000-0000-0000-000000000009",  // poster numeric
        "e000000b-0000-0000-0000-00000000000b",  // info not object
        "ffffffff-1111-2222-3333-444444444444",  // JSON fetch fail
    };
    for (const char* uuid : bad_uuids) {
        auto ctx = rtl_t_ctx();
        CHECK_THROWS(rtl_t_extract(
            std::string("https://www.rtl.nl/video/") + uuid + "/",
            ctx));
    }
    {
        // Numeric subtitle is f-string-stringified upstream.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract(
            "https://www.rtl.nl/video/e0000004-0000-0000-0000-"
            "000000000004/",
            ctx);
        CHECK_EQ(rtl_t_str(v, "title"), std::string("X - 42"));
        CHECK_EQ(rtl_seen_count("main.m3u8"), 1);
    }
    {
        // Numeric name with a subtitle throws before any
        // manifest fetch.
        auto ctx = rtl_t_ctx();
        CHECK_THROWS(rtl_t_extract(
            "https://www.rtl.nl/video/e000000d-0000-0000-0000-"
            "00000000000d/",
            ctx));
        CHECK_EQ(rtl_seen_count("main.m3u8"), 0);
    }
    {
        // Missing original_date throws after the manifest fetch.
        auto ctx = rtl_t_ctx();
        CHECK_THROWS(rtl_t_extract(
            "https://www.rtl.nl/video/e000000c-0000-0000-0000-"
            "00000000000c/",
            ctx));
        CHECK_EQ(rtl_seen_count("main.m3u8"), 1);
    }
}

static void rtl_test_tele_vod() {
    {
        // Video + audio: m3u8 formats first, audio mp3 appended;
        // poster beats og:image; subtitles from the manifest.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract("https://www.rtl.lu/video/3266757",
                                ctx);
        CHECK_EQ(rtl_t_str(v, "id"), std::string("3266757"));
        CHECK_EQ(rtl_t_str(v, "title"),
                 std::string("Informatiounsversammlung"));
        CHECK_EQ(rtl_t_str(v, "description"),
                 std::string("Tele desc"));
        CHECK_EQ(rtl_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/tele.jpg"));
        CHECK(rtl_t_has(v, "is_live"));
        CHECK(!rtl_t_bool(v, "is_live"));
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(3));
        const Value& f0 = rtl_t_at(v, "formats", 0);
        CHECK_EQ(rtl_t_str(f0, "url"),
                 std::string("https://cdn.example.com/tele/"
                             "720.m3u8"));
        CHECK_NEAR(rtl_t_num(f0, "height"), 720, 0.5);
        const Value& f2 = rtl_t_at(v, "formats", 2);
        CHECK_EQ(rtl_t_str(f2, "url"),
                 std::string("https://cdn.example.com/tele.mp3"));
        CHECK_EQ(rtl_t_str(f2, "ext"), std::string("mp3"));
        CHECK_EQ(rtl_t_str(f2, "vcodec"), std::string("none"));
        const Value* subs = v.find("subtitles");
        CHECK(subs && subs->is_object());
        CHECK(subs && rtl_t_arr(*subs, "en") == size_t(1));
        if (subs && rtl_t_arr(*subs, "en") == size_t(1))
            CHECK(rtl_t_contains(
                rtl_t_str(rtl_t_at(*subs, "en", 0), "url"),
                "subs/en.m3u8"));
        CHECK_EQ(rtl_seen_count("rtl.lu/video/3266757|3266757"), 1);
        CHECK_EQ(rtl_seen_count("tele/master.m3u8|3266757"), 1);
    }
    {
        // Slug form, audio only, og thumbnail fallback, no
        // og:description.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract(
            "https://www.rtl.lu/tele/de-journal/v/3266758.html",
            ctx);
        CHECK_EQ(rtl_t_str(v, "id"), std::string("3266758"));
        CHECK_EQ(rtl_t_str(v, "title"), std::string("De Journal"));
        CHECK(!rtl_t_has(v, "description"));
        CHECK_EQ(rtl_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/"
                             "journal.jpg"));
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(1));
        CHECK_EQ(rtl_t_str(rtl_t_at(v, "formats", 0), "ext"),
                 std::string("mp3"));
        const Value* subs = v.find("subtitles");
        CHECK(subs && subs->is_object() &&
              subs->as_object().empty());
        CHECK(!rtl_t_bool(v, "is_live"));
    }
    {
        // Single-quoted hls/poster do not match; audio does.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract("https://www.rtl.lu/video/777001",
                                ctx);
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(1));
        CHECK_EQ(rtl_t_str(rtl_t_at(v, "formats", 0), "url"),
                 std::string("https://cdn.example.com/sq.mp3"));
        CHECK(!rtl_t_has(v, "thumbnail"));
        CHECK_EQ(rtl_seen_count("master.m3u8"), 0);
    }
    {
        // No og tags / no player: title/description/thumbnail
        // dropped, formats [], subtitles {}, is_live False.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract("https://www.rtl.lu/video/777002",
                                ctx);
        CHECK_EQ(rtl_t_str(v, "id"), std::string("777002"));
        CHECK(!rtl_t_has(v, "title"));
        CHECK(!rtl_t_has(v, "description"));
        CHECK(!rtl_t_has(v, "thumbnail"));
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(0));
        const Value* subs = v.find("subtitles");
        CHECK(subs && subs->is_object() &&
              subs->as_object().empty());
        CHECK(rtl_t_has(v, "is_live"));
        CHECK(!rtl_t_bool(v, "is_live"));
    }
    {
        // Video manifest failure is fatal=True upstream (unlike
        // RtlNl).
        auto ctx = rtl_t_ctx();
        CHECK_THROWS(
            rtl_t_extract("https://www.rtl.lu/video/777003", ctx));
        CHECK_EQ(rtl_seen_count("missing/master.m3u8|777003"), 1);
    }
    {
        // Webpage fetch failure throws.
        auto ctx = rtl_t_ctx();
        CHECK_THROWS(
            rtl_t_extract("https://www.rtl.lu/video/777004", ctx));
    }
    {
        // Poster before hls still matches; first player wins.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract("https://www.rtl.lu/video/777005",
                                ctx);
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(1));
        CHECK_EQ(rtl_t_str(rtl_t_at(v, "formats", 0), "url"),
                 std::string("https://cdn.example.com/single/"
                             "360.m3u8"));
        CHECK_EQ(rtl_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/first.jpg"));
        CHECK_EQ(rtl_seen_count("first/master.m3u8|777005"), 1);
        CHECK_EQ(rtl_seen_count("tele/master.m3u8"), 0);
    }
}

static void rtl_test_article_live_radio() {
    {
        // Article, audio only.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract(
            "https://www.rtl.lu/sport/news/a/1934360.html", ctx);
        CHECK_EQ(rtl_t_str(v, "id"), std::string("1934360"));
        CHECK_EQ(rtl_t_str(v, "title"), std::string("Sport News"));
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(1));
        CHECK_EQ(rtl_t_str(rtl_t_at(v, "formats", 0), "ext"),
                 std::string("mp3"));
        CHECK_EQ(rtl_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/sport.jpg"));
        CHECK(!rtl_t_bool(v, "is_live"));
    }
    {
        // Article on 5minutes, video only, spaces around '='.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract(
            "https://5minutes.rtl.lu/espace-frontaliers/"
            "frontaliers-en-questions/a/1853173.html",
            ctx);
        CHECK_EQ(rtl_t_str(v, "id"), std::string("1853173"));
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(1));
        CHECK_NEAR(rtl_t_num(rtl_t_at(v, "formats", 0), "height"),
                   360, 0.5);
        CHECK_EQ(rtl_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/five.jpg"));
    }
    {
        // Article on today, no player at all.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract(
            "https://today.rtl.lu/entertainment/news/a/1936203.html",
            ctx);
        CHECK_EQ(rtl_t_str(v, "id"), std::string("1936203"));
        CHECK_EQ(rtl_t_str(v, "title"),
                 std::string("Once Upon A Time"));
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(0));
        CHECK_EQ(rtl_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/today.jpg"));
    }
    {
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract("https://www.rtl.lu/tele/live",
                                ctx);
        CHECK_EQ(rtl_t_str(v, "id"), std::string("live"));
        CHECK(rtl_t_bool(v, "is_live"));
        CHECK_EQ(rtl_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/"
                             "channel1.jpg"));
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(1));
    }
    {
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract("https://www.rtl.lu/tele/live-2",
                                ctx);
        CHECK_EQ(rtl_t_str(v, "id"), std::string("live-2"));
        CHECK(rtl_t_bool(v, "is_live"));
        CHECK_EQ(rtl_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/"
                             "channel2.jpg"));
    }
    {
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract(
            "https://www.rtl.lu/radio/lauschteren", ctx);
        CHECK_EQ(rtl_t_str(v, "id"), std::string("lauschteren"));
        CHECK(rtl_t_bool(v, "is_live"));
        CHECK_EQ(rtl_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/"
                             "rtlradiowebtv.jpg"));
    }
    {
        // live-3 matches the pattern but is_live is False
        // upstream (only live/live-2/lauschteren count).
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract("https://www.rtl.lu/tele/live-3",
                                ctx);
        CHECK_EQ(rtl_t_str(v, "id"), std::string("live-3"));
        CHECK(rtl_t_has(v, "is_live"));
        CHECK(!rtl_t_bool(v, "is_live"));
    }
    {
        // Radio episode, audio only.
        auto ctx = rtl_t_ctx();
        Value v = rtl_t_extract(
            "https://www.rtl.lu/radio/5-vir-12/s/4033058.html",
            ctx);
        CHECK_EQ(rtl_t_str(v, "id"), std::string("4033058"));
        CHECK_EQ(rtl_t_str(v, "title"),
                 std::string("5 vir 12 - Stau um Stau"));
        CHECK_EQ(rtl_t_arr(v, "formats"), size_t(1));
        CHECK_EQ(rtl_t_str(rtl_t_at(v, "formats", 0), "url"),
                 std::string("https://cdn.example.com/radio.mp3"));
        CHECK_EQ(rtl_t_str(rtl_t_at(v, "formats", 0), "vcodec"),
                 std::string("none"));
        CHECK(!rtl_t_bool(v, "is_live"));
    }
}

void run_rtlnl_tests() {
    rtl_test_dispatch();
    rtl_test_rtlnl();
    rtl_test_tele_vod();
    rtl_test_article_live_radio();
}


// ===== fourtube tests =====
// DRAFT tests for batch1 fourtube.py portion. Canned fixtures
// only; no real site is contacted. Fixtures/expected values mirror
// batch1_draft_fourtube_oracle.py.
//
// Coordinator: paste into the batch1 test file, call
// run_fourtube_tests() from main(), and (once
// register_fourtube_extractors is merged into the batch
// registration) optionally switch ft_t_extract() to extract_url();
// the dispatch checks below pin the registration set/order either
// way (order is not load-bearing here; see the .cpp header).
// Standalone check used while drafting:
//   g++ -std=c++17 -DFT1_STANDALONE_MAIN -I<tree>/src -I<tree>/tests
//     batch1_draft_fourtube.cpp batch1_draft_fourtube_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_fourtube_b1
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch1_draft_fourtube.cpp (coordinator: batch header).
void register_fourtube_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool ft_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool ft_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string ft_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double ft_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t ft_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& ft_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}
static void ft_t_format(const Value& v, size_t i, const char* url,
                        const char* format_id, double quality) {
    const Value& f = ft_t_at(v, "formats", i);
    CHECK_EQ(ft_t_str(f, "url"), std::string(url));
    CHECK_EQ(ft_t_str(f, "format_id"), std::string(format_id));
    CHECK_EQ(ft_t_str(f, "resolution"), std::string(format_id));
    CHECK_EQ(ft_t_num(f, "quality"), quality);
}

// Request log ("url|video_id|data|Origin|Referer") + warnings
// (reset by ft_t_ctx()).
static std::vector<std::string> ft_seen;
static std::vector<std::string> ft_warnings;
static int ft_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : ft_seen)
        if (ft_t_contains(u, sub)) ++n;
    return n;
}

// Minimal base-extractor page: title meta + one quality button.
static std::string ft_t_sparse_page(const std::string& title,
                                    const std::string& media_id,
                                    const std::string& quality) {
    return "<html><meta itemprop=\"name\" content=\"" + title +
           "\"><button data-id=\"" + media_id +
           "\" data-quality=\"" + quality + "\"></button></html>";
}
static std::string ft_t_initial_state_page(const std::string& value,
                                           char quote) {
    return std::string("<html><script>var INITIALSTATE = ") + quote +
           value + quote + ";</script></html>";
}

static ExtractContext ft_t_ctx() {
    ft_seen.clear();
    ft_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        auto header = [&](const char* k) {
            auto it = req.headers.find(k);
            return it == req.headers.end() ? std::string("-")
                                           : it->second;
        };
        ft_seen.push_back(
            u + "|" + req.video_id.value_or("") + "|" +
            (req.data ? "data=[" + *req.data + "]"
                      : std::string("nodata")) +
            "|Origin=" + header("Origin") +
            "|Referer=" + header("Referer"));
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return ft_t_contains(u, sub);
        };

        // --- token JSON (POST, empty body) ---
        if (has("token.4tube.com/777001/desktop/360+720+240+720"))
            return mk(R"J({"360":{"token":"https://cdn.example.com/ft-360.mp4"},"720":{"token":"https://cdn.example.com/ft-720.mp4"},"240":{"token":"https://cdn.example.com/ft-240.mp4"}})J");
        if (has("token.4tube.com/777002/desktop/480"))
            return mk(R"J({"480":{"token":"https://cdn.example.com/ft-embed-480.mp4"}})J");
        if (has("token.4tube.com/777003/desktop/480"))
            return mk(R"J({"480":{"token":"https://cdn.example.com/ft-m-480.mp4"}})J");
        if (has("token.4tube.com/777004/desktop/480"))
            return mk(R"J({"480":{"token":"https://cdn.example.com/ft-bare-480.mp4"}})J");
        if (has("token.fux.com/888001/desktop/0720"))
            return mk(R"J({"0720":{"token":"https://cdn.example.com/fux-720.mp4"}})J");
        if (has("token.fux.com/888002/desktop/360"))
            return mk(R"J({"360":{"token":"https://cdn.example.com/fux-embed-360.mp4"}})J");
        if (has("token.pornerbros.com/999001/desktop/540"))
            return mk(R"J({"540":{"token":"https://cdn.example.com/pb-540.mp4"}})J");
        if (has("token.pornerbros.com/999002/desktop/540"))
            return mk(R"J({"540":{"token":"https://cdn.example.com/pb-m-540.mp4"}})J");
        if (has("token.4tube.com/98765/desktop/240+480"))
            return mk(R"J({"240":{"token":"https://cdn.example.com/js-240.mp4"},"480":{"token":"https://cdn.example.com/js-480.mp4"}})J");
        if (has("token.4tube.com/98766/desktop/"))
            return mk(R"J({})J");
        if (has("token.4tube.com/111001/desktop/360"))
            return mk(R"J({})J");
        if (has("token.4tube.com/111002/desktop/hd"))
            return mk(R"J({"hd":{"token":"https://cdn.example.com/hd.mp4"}})J");
        if (has("token.4tube.com/111003/desktop/360"))
            return mk(R"J({"360":{}})J");
        if (has("tkn.porntube.com/555001/desktop/360+720+480"))
            return mk(R"J({"360":{"token":"https://cdn.example.com/pt-360.mp4"},"720":{"token":"https://cdn.example.com/pt-720.mp4"},"480":{"token":"https://cdn.example.com/pt-480.mp4"}})J");
        if (has("tkn.porntube.com/555002/desktop/240"))
            return mk(R"J({"240":{"token":"https://cdn.example.com/pt-embed-240.mp4"}})J");
        if (has("tkn.porntube.com/555003/desktop/360"))
            return mk(R"J({"360":{"token":"https://cdn.example.com/pt-m-360.mp4"}})J");

        // --- player JS ---
        if (has("4tube.com/player/300001.js"))
            return mk("$.ajax(url, opts); } })(98765, 1, [240, 480])");
        if (has("4tube.com/player/300002.js"))
            return mk("$.ajax(url, opts); } })(98766, 0, [])");
        if (has("4tube.com/player/300004.js"))
            return mk("var nothing = 1;");
        if (has("4tube.com/player/300005.js"))
            return mk("$.ajax(url, opts); } })(123, 0)");

        // --- FourTube pages ---
        if (has("www.4tube.com/videos/209733/hot-babe"))
            return mk(
                "<html>"
                "<meta itemprop=\"name\" content=\"Hot &amp; Babe\">"
                "<meta itemprop=\"uploadDate\" "
                "content=\"2020-01-02T03:04:05Z\">"
                "<meta itemprop=\"thumbnailUrl\" "
                "content=\"https://img.example.com/ft.jpg\">"
                "<meta itemprop=\"duration\" content=\"00:09:43\">"
                "<meta itemprop=\"interactionCount\" "
                "content=\"UserPlays:1,234,567\">"
                "<meta itemprop=\"interactionCount\" "
                "content=\"UserLikes:8,901\">"
                "<a class=\"item-to-subscribe\" "
                "href=\"https://www.4tube.com/channels/wcp-club\" "
                "title=\"Go to WCP Club page\">WCP Club</a>"
                "<div><i class=\"icon icon-tag\"></i> "
                "Categories / Tags "
                "<ul class=\"foo list bar\">"
                "<li><a href=\"/c/a\"> Alpha </a></li>"
                "<li><a href=\"/c/b\"><b>Beta</b> &amp; Co</a></li>"
                "</ul></div>"
                "<button data-id=\"777001\" data-quality=\"360\">"
                "</button>"
                "<button data-quality=\"720\" data-id=\"777001\">"
                "</button>"
                "<button data-id='777001' data-quality='240'>"
                "</button>"
                "<button data-id=\"777001\" data-quality=\"720\">"
                "</button>"
                "</html>");
        if (has("www.4tube.com/videos/209734/video"))
            return mk(ft_t_sparse_page("Embed Title", "777002", "480"));
        if (has("www.4tube.com/videos/209735/video"))
            return mk(ft_t_sparse_page("Mobile Title", "777003", "480"));
        if (has("4tube.com/videos/209736/bare-slug"))
            return mk(ft_t_sparse_page("Bare Title", "777004", "480"));

        // --- player-JS fallback / token error pages ---
        if (has("www.4tube.com/videos/300001/fallback"))
            return mk(
                "<html><meta itemprop=\"name\" "
                "content=\"Fallback Title\">"
                "<button data-quality=\"999\"></button>"
                "<script id=\"playerembed\" "
                "src=\"https://www.4tube.com/player/300001.js\">"
                "</script></html>");
        if (has("www.4tube.com/videos/300002/empty"))
            return mk(
                "<html><script id=\"playerembed\" "
                "src=\"https://www.4tube.com/player/300002.js\">"
                "</script></html>");
        if (has("www.4tube.com/videos/300003/noplayer"))
            return mk("<html>no buttons, no player</html>");
        if (has("www.4tube.com/videos/300004/badjs"))
            return mk(
                "<html><script id=\"playerembed\" "
                "src=\"https://www.4tube.com/player/300004.js\">"
                "</script></html>");
        if (has("www.4tube.com/videos/300005/shortparams"))
            return mk(
                "<html><script id=\"playerembed\" "
                "src=\"https://www.4tube.com/player/300005.js\">"
                "</script></html>");
        if (has("www.4tube.com/videos/400001/missingtoken"))
            return mk(ft_t_sparse_page("Missing", "111001", "360"));
        if (has("www.4tube.com/videos/400002/hdquality"))
            return mk(ft_t_sparse_page("HD", "111002", "hd"));
        if (has("www.4tube.com/videos/400003/notokenkey"))
            return mk(ft_t_sparse_page("NoKey", "111003", "360"));

        // --- Fux pages ---
        if (has("www.fux.com/video/195359/awesome"))
            return mk(
                "<html><button data-id=\"888001\" "
                "data-quality=\"0720\"></button></html>");
        if (has("www.fux.com/video/195360/video"))
            return mk(ft_t_sparse_page("Fux Embed", "888002", "360"));

        // --- PornerBros pages ---
        if (has("www.pornerbros.com/videos/skinny_181369"))
            return mk(
                "<html>"
                "<meta itemprop=\"name\" content=\"PB Title\">"
                "<a class=\"item-to-subscribe\" "
                "href=\"https://www.pornerbros.com/users/"
                "pornerbros-hd\" "
                "title=\"Go to PornerBros HD page\">x</a>"
                "<div><i class=\"icon icon-tag\"></i> "
                "Categories / Tags "
                "<ul class=\"list\"> </ul></div>"
                "<button data-id=\"999001\" data-quality=\"540\">"
                "</button></html>");
        if (has("www.pornerbros.com/videos/video_181370"))
            return mk(ft_t_sparse_page("PB Mobile", "999002", "540"));

        // --- PornTube pages (INITIALSTATE: b64 of
        // percent-encoded JSON; see oracle for the payloads) ---
        if (has("www.porntube.com/videos/teen-couple_7089759"))
            return mk(ft_t_initial_state_page(
                "JTdCJTIycGFnZSUyMiUzQSU3QiUyMnZpZGVvJTIyJTNBJTdC"
                "JTIydGl0bGUlMjIlM0ElMjJUZWVuJTIwJTI2JTIwQ291cGxl"
                "JTIyJTJDJTIybWVkaWFJZCUyMiUzQTU1NTAwMSUyQyUyMmVu"
                "Y29kaW5ncyUyMiUzQSU1QiU3QiUyMmhlaWdodCUyMiUzQTM2"
                "MCU3RCUyQyU3QiUyMmhlaWdodCUyMiUzQTAlN0QlMkMlN0Il"
                "MjJoZWlnaHQlMjIlM0FudWxsJTdEJTJDJTdCJTIyaGVpZ2h0"
                "JTIyJTNBNzIwJTdEJTJDJTdCJTIyaGVpZ2h0JTIyJTNBJTIy"
                "NDgwJTIyJTdEJTJDJTdCJTIyd2lkdGglMjIlM0E2NDAlN0Ql"
                "MkMlN0IlMjJoZWlnaHQlMjIlM0ElMjIlMjIlN0QlNUQlMkMl"
                "MjJtYXN0ZXJUaHVtYiUyMiUzQSUyMmh0dHBzJTNBJTJGJTJG"
                "aW1nLmV4YW1wbGUuY29tJTJGcHQuanBnJTIyJTJDJTIydXNl"
                "ciUyMiUzQSU3QiUyMnVzZXJuYW1lJTIyJTNBJTIyQWxleHkl"
                "MjIlMkMlMjJpZCUyMiUzQTkxNDg4JTdEJTJDJTIyY2hhbm5l"
                "bCUyMiUzQSU3QiUyMm5hbWUlMjIlM0ElMjJDaGFuJTIwTmFt"
                "ZSUyMiUyQyUyMmlkJTIyJTNBNjY1JTdEJTJDJTIybGlrZXMl"
                "MjIlM0ElMjIxJTJDMjM0JTIyJTJDJTIyZGlzbGlrZXMlMjIl"
                "M0ExMi45JTJDJTIycGxheXNRdHklMjIlM0E5ODc2NSUyQyUy"
                "MmR1cmF0aW9uSW5TZWNvbmRzJTIyJTNBJTIyNTA1MiUyMiUy"
                "QyUyMnB1Ymxpc2hlZEF0JTIyJTNBJTIyMjAxNS0wNi0wNlQx"
                "MiUzQTM0JTNBMDdaJTIyJTdEJTdEJTdE",
                '"'));
        if (has("www.porntube.com/embed/7089760"))
            // Single-quoted, spaces inside the base64 (discarded
            // by b64decode validate=False, as upstream).
            return mk(ft_t_initial_state_page(
                "JTdCJTIycGFnZSUyMiUzQSU3QiUyMnZp ZGVvJTIyJTNBJTdCJTIy"
                "dGl0bGUlMjIlM0ElMjJFbWJlZCUy MFRpdGxlJTIyJTJDJTIybWVk"
                "aWFJZCUyMiUzQSUyMjU1NTAw MiUyMiUyQyUyMmVuY29kaW5ncyUy"
                "MiUzQSU1QiU3QiUyMmhl aWdodCUyMiUzQTI0MCU3RCU1RCUyQyUy"
                "Mm1hc3RlclRodW1i JTIyJTNBJTIyJTJGcmVsYXRpdmUuanBnJTIy"
                "JTJDJTIyY2hhbm5lbCUyMiUzQSU3 QiUyMm5hbWUlMjIlM0ElMjJP"
                "bmx5JTIwQ2hhbm5lbCUyMiUyQyUyMmlkJTIyJTNBNzc3JTdEJTJDJ"
                "TIybGlrZXMlMjIlM0Fu dWxsJTJDJTIycHVi bGlzaGVkQXQlMjIl"
                "M0ElMjJub3QlMjBhJTIwZGF0ZSUyMiU3RCU3RCU3RA==",
                '\''));
        if (has("m.porntube.com/videos/fallback_7089761"))
            return mk(ft_t_initial_state_page(
                "JTdCJTIycGFnZSUyMiUzQSU3QiUyMnZpZGVvJTIyJTNBJTdC"
                "JTIydGl0bGUlMjIlM0ElMjJGYWxsYmFjayUyMFVwbG9hZGVy"
                "JTIyJTJDJTIybWVkaWFJZCUyMiUzQTU1NTAwMyUyQyUyMmVu"
                "Y29kaW5ncyUyMiUzQSU1QiU3QiUyMmhlaWdodCUyMiUzQTM2"
                "MCU3RCU1RCUyQyUyMm1hc3RlclRodW1iJTIyJTNBJTIyaHR0"
                "cHMlM0ElMkYlMkZpbWcuZXhhbXBsZS5jb20lMkZwdDMuanBn"
                "JTIyJTJDJTIydXNlciUyMiUzQSU3QiUyMnVzZXJuYW1lJTIy"
                "JTNBJTIyJTIyJTJDJTIyaWQlMjIlM0E5MTQ4OC41JTdEJTJD"
                "JTIyY2hhbm5lbCUyMiUzQSU3QiUyMm5hbWUlMjIlM0ElMjJD"
                "aGFuJTIwVGhyZWUlMjIlMkMlMjJpZCUyMiUzQTg4OCU3RCUy"
                "QyUyMmxpa2VzJTIyJTNBdHJ1ZSUyQyUyMmRpc2xpa2VzJTIy"
                "JTNBJTIyNyUyMiUyQyUyMnBsYXlzUXR5JTIyJTNBMTAwLjcl"
                "MkMlMjJkdXJhdGlvbkluU2Vjb25kcyUyMiUzQTYxJTJDJTIy"
                "cHVibGlzaGVkQXQlMjIlM0ElMjIyMDIwLTAxLTAyJTIwMDMl"
                "M0EwNCUzQTA1JTIyJTdEJTdEJTdE",
                '"'));
        if (has("www.porntube.com/videos/badstate_1"))
            return mk("<html>no state</html>");
        if (has("www.porntube.com/videos/badb64_2"))
            return mk(ft_t_initial_state_page("YWI", '"'));
        if (has("www.porntube.com/videos/pageempty_3"))
            return mk(ft_t_initial_state_page(
                "JTdCJTIycGFnZSUyMiUzQSU3QiU3RCU3RA==", '"'));
        if (has("www.porntube.com/videos/notitle_4"))
            return mk(ft_t_initial_state_page(
                "JTdCJTIycGFnZSUyMiUzQSU3QiUyMnZpZGVvJTIyJTNBJTdCJTIy"
                "bWVkaWFJZCUyMiUzQTE1MkMlMjJlbmNvZGluZ3MlMjIlM0ElNUIl"
                "N0IlMjJoZWlnaHQlMjIlM0EzNjAlN0QlNUQlN0QlN0Q=",
                '"'));
        if (has("www.porntube.com/videos/noenc_5"))
            return mk(ft_t_initial_state_page(
                "JTdCJTIycGFnZSUyMiUzQSU3QiUyMnZpZGVvJTIyJTNBJTdCJTIy"
                "dGl0bGUlMjIlM0ElMjJObyUyMEVuYyUyMiUyQyUyMm1lZGlhSWQlM"
                "jIlM0EyJTdEJTdEJTdE",
                '"'));
        if (has("www.porntube.com/videos/badheight_6"))
            return mk(ft_t_initial_state_page(
                "JTdCJTIycGFnZSUyMiUzQSU3QiUyMnZpZGVvJTIyJTNBJTdCJTIy"
                "dGl0bGUlMjIlM0ElMjJCYWQlMjBIZWlnaHQlMjIlMkMlMjJtZWRpY"
                "WlkJTIyJTNBMyUyQyUyMmVuY29kaW5ncyUyMiUzQSU1QiU3QiUyMm"
                "hlaWdodCUyMiUzQSU1QjM2MCU1RCU3RCU1RCU3RCU3RCU3RA==",
                '"'));
        if (has("www.porntube.com/videos/badenc_7"))
            return mk(ft_t_initial_state_page(
                "JTdCJTIycGFnZSUyMiUzQSU3QiUyMnZpZGVvJTIyJTNBJTdCJTIy"
                "dGl0bGUlMjIlM0ElMjJCYWQlMjBFbmMlMjIlMkMlMjJtZWRpY"
                "WlkJTIyJTNBNCUyQyUyMmVuY29kaW5ncyUyMiUzQSUyMm5vcGUlM"
                "jIlN0QlN0QlN0Q=",
                '"'));

        return std::nullopt;
    };
    return make_context(fetch, Value::object({}),
                        [](const std::string& w) {
                            ft_warnings.push_back(w);
                        });
}

static std::vector<std::shared_ptr<InfoExtractor>> ft_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_fourtube_extractors(out);
    return out;
}
// First suitable extractor's ie_key (dispatch), "" when none.
static std::string ft_t_dispatch(const std::string& url) {
    for (auto& ie : ft_t_extractors())
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static Value ft_t_extract(const std::string& url, ExtractContext& ctx) {
    for (auto& ie : ft_t_extractors())
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    throw UnsupportedError(url);
}

static void ft_test_dispatch() {
    auto ies = ft_t_extractors();
    CHECK_EQ(ies.size(), size_t(4));
    CHECK_EQ(ies[0]->ie_key(), std::string("FourTube"));
    CHECK_EQ(ies[1]->ie_key(), std::string("Fux"));
    CHECK_EQ(ies[2]->ie_key(), std::string("PornTube"));
    CHECK_EQ(ies[3]->ie_key(), std::string("PornerBros"));

    CHECK_EQ(ft_t_dispatch("http://www.4tube.com/videos/209733/"
                           "hot-babe"),
             std::string("FourTube"));
    CHECK_EQ(ft_t_dispatch("http://www.4tube.com/embed/209733"),
             std::string("FourTube"));
    CHECK_EQ(ft_t_dispatch("http://m.4tube.com/videos/209733/slug"),
             std::string("FourTube"));
    CHECK_EQ(ft_t_dispatch("https://4tube.com/videos/209733/slug"),
             std::string("FourTube"));
    // Unanchored tail: prefix match, as upstream.
    CHECK_EQ(ft_t_dispatch("https://www.4tube.com/videos/209733abc"),
             std::string("FourTube"));
    CHECK_EQ(ft_t_dispatch("https://www.4tube.com/videos/209733/"
                           "slug/extra?x=1"),
             std::string("FourTube"));
    // FourTube needs /videos/ (plural), Fux /video/ (singular).
    CHECK_EQ(ft_t_dispatch("https://www.4tube.com/video/209733/slug"),
             std::string(""));
    CHECK_EQ(ft_t_dispatch("https://www.fux.com/video/195359/slug"),
             std::string("Fux"));
    CHECK_EQ(ft_t_dispatch("https://www.fux.com/embed/195359"),
             std::string("Fux"));
    CHECK_EQ(ft_t_dispatch("https://m.fux.com/video/195359/slug"),
             std::string("Fux"));
    CHECK_EQ(ft_t_dispatch("https://www.fux.com/videos/195359/slug"),
             std::string(""));
    CHECK_EQ(ft_t_dispatch("https://www.porntube.com/videos/"
                           "teen-couple_7089759"),
             std::string("PornTube"));
    CHECK_EQ(ft_t_dispatch("https://www.porntube.com/embed/7089759"),
             std::string("PornTube"));
    CHECK_EQ(ft_t_dispatch("https://m.porntube.com/videos/"
                           "teen-couple_7089759"),
             std::string("PornTube"));
    // display_id is greedy: id is the last _<digits>.
    CHECK_EQ(ft_t_dispatch("https://www.porntube.com/videos/a_1_222"),
             std::string("PornTube"));
    CHECK_EQ(ft_t_dispatch("https://www.porntube.com/videos/7089759"),
             std::string(""));
    CHECK_EQ(ft_t_dispatch("https://www.porntube.com/videos/slug_"),
             std::string(""));
    CHECK_EQ(ft_t_dispatch("https://www.pornerbros.com/videos/"
                           "skinny_181369"),
             std::string("PornerBros"));
    CHECK_EQ(ft_t_dispatch("https://www.pornerbros.com/embed/181369"),
             std::string("PornerBros"));
    CHECK_EQ(ft_t_dispatch("https://m.pornerbros.com/videos/"
                           "skinny_181369"),
             std::string("PornerBros"));
    // Host must be exact: no suffix, no extra subdomain, no case
    // folding upstream.
    CHECK_EQ(ft_t_dispatch("https://www.4tube.com.evil.example/"
                           "videos/1/slug"),
             std::string(""));
    CHECK_EQ(ft_t_dispatch("https://x.4tube.com/videos/1/slug"),
             std::string(""));
    CHECK_EQ(ft_t_dispatch("https://WWW.4TUBE.COM/videos/1/slug"),
             std::string(""));
    CHECK_EQ(ft_t_dispatch("https://example.com/videos/1/slug"),
             std::string(""));
}

static void ft_test_fourtube() {
    {
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract(
            "http://www.4tube.com/videos/209733/hot-babe", ctx);
        CHECK_EQ(ft_t_str(v, "id"), std::string("209733"));
        // clean_html unescapes the meta title.
        CHECK_EQ(ft_t_str(v, "title"), std::string("Hot & Babe"));
        CHECK_EQ(ft_t_num(v, "timestamp"), 1577934245.0);
        CHECK_EQ(ft_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/ft.jpg"));
        CHECK_EQ(ft_t_str(v, "uploader"), std::string("WCP Club"));
        CHECK_EQ(ft_t_str(v, "uploader_id"), std::string("wcp-club"));
        // Categories: strip only, tags/entities kept verbatim.
        CHECK_EQ(ft_t_arr(v, "categories"), size_t(2));
        CHECK_EQ(ft_t_at(v, "categories", 0).as_string(),
                 std::string("Alpha"));
        CHECK_EQ(ft_t_at(v, "categories", 1).as_string(),
                 std::string("<b>Beta</b> &amp; Co"));
        CHECK_EQ(ft_t_num(v, "view_count"), 1234567.0);
        CHECK_EQ(ft_t_num(v, "like_count"), 8901.0);
        CHECK_EQ(ft_t_num(v, "duration"), 583.0);
        CHECK_EQ(ft_t_num(v, "age_limit"), 18.0);
        // Sources in page order, duplicate 720 kept.
        CHECK_EQ(ft_t_arr(v, "formats"), size_t(4));
        ft_t_format(v, 0, "https://cdn.example.com/ft-360.mp4",
                    "360p", 360);
        ft_t_format(v, 1, "https://cdn.example.com/ft-720.mp4",
                    "720p", 720);
        ft_t_format(v, 2, "https://cdn.example.com/ft-240.mp4",
                    "240p", 240);
        ft_t_format(v, 3, "https://cdn.example.com/ft-720.mp4",
                    "720p", 720);
        // www + display_id: original URL fetched and referred.
        CHECK_EQ(ft_seen_count(
                     "http://www.4tube.com/videos/209733/hot-babe|"
                     "209733|nodata"),
                 1);
        CHECK_EQ(ft_seen_count(
                     "token.4tube.com/777001/desktop/"
                     "360+720+240+720|209733|data=[]|"
                     "Origin=http://www.4tube.com|"
                     "Referer=http://www.4tube.com/videos/209733/"
                     "hot-babe"),
                 1);
    }
    {
        // Embed (no display_id): canonical template fetched.
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract("http://www.4tube.com/embed/209734",
                               ctx);
        CHECK_EQ(ft_t_str(v, "id"), std::string("209734"));
        CHECK_EQ(ft_t_str(v, "title"), std::string("Embed Title"));
        ft_t_format(v, 0, "https://cdn.example.com/ft-embed-480.mp4",
                    "480p", 480);
        CHECK_EQ(ft_seen_count(
                     "https://www.4tube.com/videos/209734/video|"
                     "209734|nodata"),
                 1);
        CHECK_EQ(ft_seen_count(
                     "Origin=https://www.4tube.com|"
                     "Referer=https://www.4tube.com/videos/209734/"
                     "video"),
                 1);
        // Sparse page: null-valued keys dropped.
        CHECK(!ft_t_has(v, "thumbnail"));
        CHECK(!ft_t_has(v, "uploader"));
        CHECK(!ft_t_has(v, "categories"));
        CHECK(!ft_t_has(v, "timestamp"));
        CHECK(!ft_t_has(v, "view_count"));
        CHECK(!ft_t_has(v, "duration"));
        CHECK_EQ(ft_t_num(v, "age_limit"), 18.0);
    }
    {
        // m. with display_id: canonical template fetched.
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract(
            "https://m.4tube.com/videos/209735/mobile-slug", ctx);
        CHECK_EQ(ft_t_str(v, "title"), std::string("Mobile Title"));
        ft_t_format(v, 0, "https://cdn.example.com/ft-m-480.mp4",
                    "480p", 480);
        CHECK_EQ(ft_seen_count(
                     "https://www.4tube.com/videos/209735/video|"
                     "209735|nodata"),
                 1);
        CHECK_EQ(ft_seen_count("m.4tube.com"), 0);
    }
    {
        // Bare domain with display_id: original URL kept, Origin
        // is the bare host.
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract(
            "https://4tube.com/videos/209736/bare-slug", ctx);
        CHECK_EQ(ft_t_str(v, "title"), std::string("Bare Title"));
        ft_t_format(v, 0, "https://cdn.example.com/ft-bare-480.mp4",
                    "480p", 480);
        CHECK_EQ(ft_seen_count("Origin=https://4tube.com|"
                               "Referer=https://4tube.com/videos/"
                               "209736/bare-slug"),
                 1);
    }
}

static void ft_test_fux_pornerbros() {
    {
        // No meta at all: only id/formats/age_limit survive.
        // Quality '0720' keeps its spelling, int() quality 720.
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract(
            "https://www.fux.com/video/195359/awesome", ctx);
        CHECK_EQ(ft_t_str(v, "id"), std::string("195359"));
        CHECK(!ft_t_has(v, "title"));
        CHECK(!ft_t_has(v, "uploader"));
        CHECK(!ft_t_has(v, "categories"));
        CHECK_EQ(ft_t_num(v, "age_limit"), 18.0);
        CHECK_EQ(ft_t_arr(v, "formats"), size_t(1));
        ft_t_format(v, 0, "https://cdn.example.com/fux-720.mp4",
                    "0720p", 720);
        CHECK_EQ(ft_seen_count("token.fux.com/888001/desktop/0720|"
                               "195359|data=[]|"
                               "Origin=https://www.fux.com|"
                               "Referer=https://www.fux.com/video/"
                               "195359/awesome"),
                 1);
    }
    {
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract("https://www.fux.com/embed/195360",
                               ctx);
        CHECK_EQ(ft_t_str(v, "title"), std::string("Fux Embed"));
        ft_t_format(v, 0,
                    "https://cdn.example.com/fux-embed-360.mp4",
                    "360p", 360);
        // Singular /video/ template.
        CHECK_EQ(ft_seen_count("https://www.fux.com/video/195360/"
                               "video|195360|nodata"),
                 1);
    }
    {
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract(
            "https://www.pornerbros.com/videos/skinny_181369", ctx);
        CHECK_EQ(ft_t_str(v, "id"), std::string("181369"));
        CHECK_EQ(ft_t_str(v, "title"), std::string("PB Title"));
        CHECK_EQ(ft_t_str(v, "uploader"),
                 std::string("PornerBros HD"));
        CHECK_EQ(ft_t_str(v, "uploader_id"),
                 std::string("pornerbros-hd"));
        // Categories block present (whitespace only) but no
        // <li>: empty list kept. (A truly empty block would
        // make categories_html falsy upstream -> dropped.)
        CHECK(ft_t_has(v, "categories"));
        CHECK_EQ(ft_t_arr(v, "categories"), size_t(0));
        ft_t_format(v, 0, "https://cdn.example.com/pb-540.mp4",
                    "540p", 540);
        CHECK_EQ(ft_seen_count(
                     "token.pornerbros.com/999001/desktop/540|"
                     "181369|data=[]|"
                     "Origin=https://www.pornerbros.com|"
                     "Referer=https://www.pornerbros.com/videos/"
                     "skinny_181369"),
                 1);
    }
    {
        // m. canonicalizes to videos/video_<id>, unlike PornTube.
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract(
            "https://m.pornerbros.com/videos/skinny_181370", ctx);
        CHECK_EQ(ft_t_str(v, "title"), std::string("PB Mobile"));
        ft_t_format(v, 0, "https://cdn.example.com/pb-m-540.mp4",
                    "540p", 540);
        CHECK_EQ(ft_seen_count(
                     "https://www.pornerbros.com/videos/video_"
                     "181370|181370|nodata"),
                 1);
        CHECK_EQ(ft_seen_count("m.pornerbros.com"), 0);
    }
}

static void ft_test_player_js_and_token_errors() {
    {
        // Button source 999 but no media id: player-JS fallback
        // replaces both media id and sources.
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract(
            "https://www.4tube.com/videos/300001/fallback", ctx);
        CHECK_EQ(ft_t_str(v, "title"),
                 std::string("Fallback Title"));
        CHECK_EQ(ft_t_arr(v, "formats"), size_t(2));
        ft_t_format(v, 0, "https://cdn.example.com/js-240.mp4",
                    "240p", 240);
        ft_t_format(v, 1, "https://cdn.example.com/js-480.mp4",
                    "480p", 480);
        CHECK_EQ(ft_seen_count("player/300001.js|300001|nodata"), 1);
        CHECK_EQ(ft_seen_count("token.4tube.com/98765/desktop/"
                               "240+480|300001|data=[]"),
                 1);
        CHECK_EQ(ft_seen_count("999"), 0);
    }
    {
        // Params with no sources: token endpoint still POSTed
        // (trailing desktop/), formats empty.
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract(
            "https://www.4tube.com/videos/300002/empty", ctx);
        CHECK_EQ(ft_t_arr(v, "formats"), size_t(0));
        CHECK_EQ(ft_seen_count("token.4tube.com/98766/desktop/|"
                               "300002|data=[]"),
                 1);
    }
    {
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.4tube.com/videos/300003/noplayer", ctx));
        CHECK_EQ(ft_seen_count("token."), 0);
    }
    {
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.4tube.com/videos/300004/badjs", ctx));
        CHECK_EQ(ft_seen_count("token."), 0);
    }
    {
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.4tube.com/videos/300005/shortparams", ctx));
        CHECK_EQ(ft_seen_count("token."), 0);
    }
    {
        // Token response missing the resolution.
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.4tube.com/videos/400001/missingtoken", ctx));
        CHECK_EQ(ft_seen_count("token.4tube.com/111001/"), 1);
    }
    {
        // Non-numeric quality: token fetched, int(res) fails.
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.4tube.com/videos/400002/hdquality", ctx));
        CHECK_EQ(ft_seen_count("token.4tube.com/111002/desktop/hd"),
                 1);
    }
    {
        // Token entry without a 'token' key.
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.4tube.com/videos/400003/notokenkey", ctx));
    }
}

static void ft_test_porntube() {
    {
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract(
            "https://www.porntube.com/videos/teen-couple_7089759",
            ctx);
        CHECK_EQ(ft_t_str(v, "id"), std::string("7089759"));
        CHECK_EQ(ft_t_str(v, "title"),
                 std::string("Teen & Couple"));
        // Falsy/missing heights skipped; order kept.
        CHECK_EQ(ft_t_arr(v, "formats"), size_t(3));
        ft_t_format(v, 0, "https://cdn.example.com/pt-360.mp4",
                    "360p", 360);
        ft_t_format(v, 1, "https://cdn.example.com/pt-720.mp4",
                    "720p", 720);
        ft_t_format(v, 2, "https://cdn.example.com/pt-480.mp4",
                    "480p", 480);
        CHECK_EQ(ft_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/pt.jpg"));
        CHECK_EQ(ft_t_str(v, "uploader"), std::string("Alexy"));
        CHECK_EQ(ft_t_str(v, "uploader_id"), std::string("91488"));
        CHECK_EQ(ft_t_str(v, "channel"), std::string("Chan Name"));
        CHECK_EQ(ft_t_str(v, "channel_id"), std::string("665"));
        CHECK_EQ(ft_t_num(v, "timestamp"), 1433594047.0);
        // int_or_none('1,234') is None upstream (unlike the base
        // extractors' str_to_int), so like_count drops.
        CHECK(!ft_t_has(v, "like_count"));
        CHECK_EQ(ft_t_num(v, "dislike_count"), 12.0);
        CHECK_EQ(ft_t_num(v, "view_count"), 98765.0);
        CHECK_EQ(ft_t_num(v, "duration"), 5052.0);
        CHECK_EQ(ft_t_num(v, "age_limit"), 18.0);
        CHECK(!ft_t_has(v, "categories"));
        // Webpage video_id is display_id upstream.
        CHECK_EQ(ft_seen_count(
                     "www.porntube.com/videos/teen-couple_7089759|"
                     "teen-couple|nodata"),
                 1);
        CHECK_EQ(ft_seen_count(
                     "tkn.porntube.com/555001/desktop/360+720+480|"
                     "7089759|data=[]|"
                     "Origin=https://www.porntube.com|"
                     "Referer=https://www.porntube.com/videos/"
                     "teen-couple_7089759"),
                 1);
    }
    {
        // Embed fetched as given (no canonical template), webpage
        // video_id absent, channel-only uploader fallback,
        // relative thumbnail and bad date drop.
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract(
            "https://www.porntube.com/embed/7089760", ctx);
        CHECK_EQ(ft_t_str(v, "id"), std::string("7089760"));
        CHECK_EQ(ft_t_str(v, "title"), std::string("Embed Title"));
        ft_t_format(v, 0,
                    "https://cdn.example.com/pt-embed-240.mp4",
                    "240p", 240);
        CHECK(!ft_t_has(v, "thumbnail"));
        CHECK_EQ(ft_t_str(v, "uploader"),
                 std::string("Only Channel"));
        CHECK_EQ(ft_t_str(v, "uploader_id"), std::string("777"));
        CHECK_EQ(ft_t_str(v, "channel"),
                 std::string("Only Channel"));
        CHECK_EQ(ft_t_str(v, "channel_id"), std::string("777"));
        CHECK(!ft_t_has(v, "timestamp"));
        CHECK(!ft_t_has(v, "like_count"));
        CHECK(!ft_t_has(v, "view_count"));
        CHECK(!ft_t_has(v, "duration"));
        CHECK_EQ(ft_seen_count("www.porntube.com/embed/7089760||"
                               "nodata"),
                 1);
        CHECK_EQ(ft_seen_count(
                     "Referer=https://www.porntube.com/embed/"
                     "7089760"),
                 1);
    }
    {
        // m. fetched as given; '' username and non-integral user
        // id fall back to channel; bool likes count as 1.
        auto ctx = ft_t_ctx();
        Value v = ft_t_extract(
            "https://m.porntube.com/videos/fallback_7089761", ctx);
        CHECK_EQ(ft_t_str(v, "title"),
                 std::string("Fallback Uploader"));
        ft_t_format(v, 0, "https://cdn.example.com/pt-m-360.mp4",
                    "360p", 360);
        CHECK_EQ(ft_t_str(v, "uploader"),
                 std::string("Chan Three"));
        CHECK_EQ(ft_t_str(v, "uploader_id"), std::string("888"));
        CHECK_EQ(ft_t_str(v, "channel"), std::string("Chan Three"));
        CHECK_EQ(ft_t_str(v, "channel_id"), std::string("888"));
        CHECK_EQ(ft_t_num(v, "like_count"), 1.0);
        CHECK_EQ(ft_t_num(v, "dislike_count"), 7.0);
        CHECK_EQ(ft_t_num(v, "view_count"), 100.0);
        CHECK_EQ(ft_t_num(v, "duration"), 61.0);
        CHECK_EQ(ft_t_num(v, "timestamp"), 1577934245.0);
        CHECK_EQ(ft_seen_count("m.porntube.com/videos/fallback_"
                               "7089761|fallback|nodata"),
                 1);
        CHECK_EQ(ft_seen_count("Origin=https://m.porntube.com"), 1);
    }
    {
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.porntube.com/videos/badstate_1", ctx));
        CHECK_EQ(ft_seen_count("tkn."), 0);
    }
    {
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.porntube.com/videos/badb64_2", ctx));
        CHECK_EQ(ft_seen_count("tkn."), 0);
    }
    {
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.porntube.com/videos/pageempty_3", ctx));
        CHECK_EQ(ft_seen_count("tkn."), 0);
    }
    {
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.porntube.com/videos/notitle_4", ctx));
        CHECK_EQ(ft_seen_count("tkn."), 0);
    }
    {
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.porntube.com/videos/noenc_5", ctx));
        CHECK_EQ(ft_seen_count("tkn."), 0);
    }
    {
        // List height: ExtractorError here (repr f-string
        // upstream; see .cpp header).
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.porntube.com/videos/badheight_6", ctx));
        CHECK_EQ(ft_seen_count("tkn."), 0);
    }
    {
        auto ctx = ft_t_ctx();
        CHECK_THROWS(ft_t_extract(
            "https://www.porntube.com/videos/badenc_7", ctx));
        CHECK_EQ(ft_seen_count("tkn."), 0);
    }
}

void run_fourtube_tests() {
    ft_test_dispatch();
    ft_test_fourtube();
    ft_test_fux_pornerbros();
    ft_test_player_js_and_token_errors();
    ft_test_porntube();
}


// ===== linkedin tests =====
// DRAFT tests for batch1 linkedin.py portion. Canned fixtures
// only; no real site is contacted. Fixtures/expected values mirror
// batch1_draft_linkedin_oracle.py.
//
// Coordinator: paste into the batch1 test file and call
// run_linkedin_tests() from main(). Names are li_-prefixed to avoid
// collisions with other batch1 sites.
// Standalone check used while drafting:
//   g++ -std=c++17 -DLINKEDIN_BATCH1_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch1_draft_linkedin.cpp
//     batch1_draft_linkedin_test.cpp -L<tree>/build -lytdlp_cpp
//     -lcrypto -o /tmp/test_linkedin_batch1
#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"
#include <memory>
#include <string>
#include <vector>

using namespace ytdlp;

namespace ytdlp {
// Declared in batch1_draft_linkedin.cpp (coordinator: batch1
// header).
void register_linkedin_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

static bool li_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool li_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string li_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double li_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t li_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& li_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}
static const Value& li_t_obj(const Value& v, const char* k) {
    return *v.find(k);
}

// Request log (reset by li_t_ctx()).
static std::vector<std::string> li_seen_urls;
static std::vector<std::string> li_seen_csrf;
static int li_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : li_seen_urls)
        if (li_t_contains(u, sub)) ++n;
    return n;
}

static std::string li_t_post_page(bool captions) {
    return "<html><head><title>Fallback Title</title>"
           "<meta property=\"og:title\" content=\"Post Title\">"
           "<meta property=\"og:description\" content=\"Post desc\">"
           "<meta property=\"og:image\" "
           "content=\"https://img.example.com/post.jpg\">"
           "<script type=\"application/ld+json\">"
           "{\"@type\":\"WebPage\",\"author\":{\"name\":\"Wrong\"}}"
           "</script>"
           "<script type=\"application/ld+json\">"
           "[{\"@type\":\"SocialMediaPosting\",\"author\":"
           "{\"name\":\"Mishal K.\"}}]</script>"
           "</head><body>"
           "<span data-num-reactions=\"123\"></span>"
           "<video data-sources=\"[{&quot;src&quot;:&quot;https://"
           "cdn.example.com/li-360.mp4&quot;,&quot;type&quot;:&quot;"
           "video/mp4&quot;,&quot;data-bitrate&quot;:400000},"
           "{&quot;src&quot;:&quot;https://cdn.example.com/"
           "li-720.mp4&quot;,&quot;type&quot;:&quot;video/mp4&quot;,"
           "&quot;data-bitrate&quot;:1500000}]\"" +
           std::string(captions
                           ? " data-captions-url=\"https://cdn.example.com/li.vtt\""
                           : "") +
           "></video></body></html>";
}

static std::string li_t_event_page(const std::string& included_json) {
    return "<html><body><code style=\"display: none\">"
           "{\"included\":" +
           included_json +
           "}</code>"
           "<code style=\"display: none\">not json</code>"
           "</body></html>";
}

static ExtractContext li_t_ctx() {
    li_seen_urls.clear();
    li_seen_csrf.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k +
                 "=" + v;
        li_seen_urls.push_back(u);
        auto csrf = req.headers.find("Csrf-Token");
        li_seen_csrf.push_back(csrf == req.headers.end() ? ""
                                                         : csrf->second);
        auto mk = [&](const std::string& c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) { return li_t_contains(u, sub); };

        // --- manifests ---
        if (has("cdn.example.com/li/master.m3u8"))
            return mk("#EXTM3U\n"
                      "#EXT-X-STREAM-INF:BANDWIDTH=800000,"
                      "RESOLUTION=1280x720\n"
                      "https://cdn.example.com/li/hi.m3u8\n"
                      "#EXT-X-STREAM-INF:BANDWIDTH=400000,"
                      "RESOLUTION=640x360\n"
                      "https://cdn.example.com/li/lo.m3u8\n");
        if (has("cdn.example.com/ev/master.m3u8"))
            return mk("#EXTM3U\n"
                      "#EXT-X-STREAM-INF:BANDWIDTH=1000000,"
                      "RESOLUTION=1280x720\n"
                      "https://cdn.example.com/ev/hi.m3u8\n");

        // --- LinkedIn posts / feed ---
        if (has("/posts/")) return mk(li_t_post_page(true));
        if (has("/feed/update/")) return mk(li_t_post_page(false));

        // --- LinkedInLearning API (welcome video) ---
        if (has("learning-api/detailedCourses") &&
            has("videoSlug=welcome")) {
            if (has("resolution=_360"))
                return mk(
                    R"J({"elements":[{"selectedVideo":{"title":"Welcome 360","url":{"progressiveUrl":"https://cdn.example.com/w-360.mp4"}}}]})J");
            if (has("resolution=_540"))
                return mk(
                    R"J({"elements":[{"selectedVideo":{"title":"Welcome 540","url":{}}}]})J");
            if (has("resolution=_720"))
                return mk(
                    R"J({"elements":[{"selectedVideo":{"urn":"urn:li:lyndaCourse:123,90426","title":"Welcome","url":{"progressiveUrl":"https://cdn.example.com/w-720.mp4","streamingUrl":"https://cdn.example.com/li/master.m3u8"},"audio":{"progressiveUrl":"https://cdn.example.com/w.m4a"},"defaultThumbnail":"https://img.example.com/w.jpg","publishedOn":1430396150820,"durationInSeconds":95,"transcript":{"lines":[{"transcriptStartAt":0,"caption":"Hello"},{"transcriptStartAt":2500,"caption":"world"},{"transcriptStartAt":5000,"caption":"again"}]}}}]})J");
        }
        // --- LinkedInLearning API (bare video, no urn/extras) ---
        if (has("learning-api/detailedCourses") &&
            has("videoSlug=bare")) {
            std::string h = has("resolution=_360")   ? "360"
                            : has("resolution=_540") ? "540"
                                                     : "720";
            return mk(
                "{\"elements\":[{\"selectedVideo\":{\"title\":\"Bare\","
                "\"url\":{\"progressiveUrl\":\"https://cdn.example.com/"
                "b-" +
                h + ".mp4\"}}}]}");
        }
        // --- LinkedInLearningCourse API ---
        if (has("learning-api/detailedCourses") &&
            has("fields=chapters,description,title"))
            return mk(
                R"J({"elements":[{"title":"Programming Foundations","description":"Course desc","chapters":[{"urn":"urn:li:lyndaCourse:123,1001","title":"Intro","videos":[{"urn":"urn:li:lyndaCourse:123,90426","slug":"welcome","title":"Welcome"},{"slug":"setup"}]},{"title":"Next","videos":[{"slug":""},{"title":"No slug"},{"urn":"urn:li:lyndaCourse:123,90427","slug":"deep-dive","title":"Deep Dive"}]}]}]})J");

        // --- LinkedInEvents ---
        if (has("/events/111"))
            return mk(li_t_event_page(
                R"J([{"$type":"com.linkedin.voyager.dash.events.ProfessionalEvent","name":"Event Title","description":{"text":"Event desc"},"lifecycleState":"PAST","createdAt":1689113772000,"timeRange":{"start":1689174012000}},{"$type":"com.linkedin.videocontent.VideoPlayMetadata","duration":1765000,"liveStreamCreatedAt":1689174012000,"progressiveStreams":[{"width":1280,"height":720,"bitRate":1500000,"size":12345678,"mediaType":"video/mp4","streamingLocations":[{"url":"https://cdn.example.com/ev-720.mp4"},{"url":"https://cdn.example.com/ev-720b.mp4"}]},{"width":640,"height":360,"streamingLocations":[{"url":"https://cdn.example.com/ev-360.mp4"}]}],"adaptiveStreams":[{"protocol":"DASH","masterPlaylists":[{"url":"https://cdn.example.com/ev/manifest.mpd"}]},{"protocol":"HLS","masterPlaylists":[{"url":"https://cdn.example.com/ev/master.m3u8"}]}]}])J"));
        if (has("/events/222"))
            return mk(li_t_event_page(
                R"J([{"$type":"com.linkedin.voyager.dash.events.ProfessionalEvent","name":"Soon","lifecycleState":"FUTURE","displayEventTime":"tomorrow at 9"}])J"));
        if (has("/events/333"))
            return mk(li_t_event_page(
                R"J([{"$type":"com.linkedin.voyager.dash.events.ProfessionalEvent","name":"Soon","lifecycleState":"FUTURE"}])J"));
        if (has("/events/444"))
            return mk(li_t_event_page(
                R"J([{"$type":"com.linkedin.voyager.dash.events.ProfessionalEvent","name":"No Player","lifecycleState":"PAST"}])J"));
        if (has("/events/555"))
            return mk(li_t_event_page(
                R"J([{"$type":"com.linkedin.voyager.dash.events.ProfessionalEvent","name":"Live Now","lifecycleState":"ONGOING","createdAt":1700000000000},{"$type":"com.linkedin.videocontent.VideoPlayMetadata","progressiveStreams":[{"streamingLocations":[{"url":"https://cdn.example.com/live.mp4"}]}]}])J"));

        return std::nullopt;
    };
    return make_context(fetch);
}

// First-suitable dispatch over the draft registration (coordinator:
// find_extractor over the full registry).
static std::string li_t_dispatch_key(const std::string& url) {
    std::vector<std::shared_ptr<InfoExtractor>> ies;
    register_linkedin_extractors(ies);
    for (const auto& ie : ies)
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static Value li_t_extract(const std::string& url, ExtractContext& ctx) {
    std::vector<std::shared_ptr<InfoExtractor>> ies;
    register_linkedin_extractors(ies);
    for (const auto& ie : ies)
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    throw ExtractorError("no linkedin extractor suitable for " + url);
}

void run_linkedin_tests() {
    // ---- dispatch / suitable (load-bearing order) ----
    {
        std::vector<std::shared_ptr<InfoExtractor>> ies;
        register_linkedin_extractors(ies);
        CHECK_EQ(ies.size(), size_t(4));
        CHECK_EQ(ies[0]->ie_key(), std::string("LinkedIn"));
        CHECK_EQ(ies[1]->ie_key(), std::string("LinkedInLearning"));
        CHECK_EQ(ies[2]->ie_key(),
                 std::string("LinkedInLearningCourse"));
        CHECK_EQ(ies[3]->ie_key(), std::string("LinkedInEvents"));

        CHECK_EQ(li_t_dispatch_key(
                     "https://www.linkedin.com/posts/someone_title-"
                     "ugcPost-6850898786781339649-mM20"),
                 std::string("LinkedIn"));
        CHECK_EQ(li_t_dispatch_key(
                     "https://www.linkedin.com/feed/update/"
                     "urn:li:activity:7016901149999955968/?utm_source="
                     "share"),
                 std::string("LinkedIn"));
        CHECK_EQ(li_t_dispatch_key(
                     "https://www.linkedin.com/learning/"
                     "programming-foundations-fundamentals/welcome?"
                     "autoplay=true"),
                 std::string("LinkedInLearning"));
        CHECK_EQ(li_t_dispatch_key(
                     "https://www.linkedin.com/learning/"
                     "programming-foundations-fundamentals"),
                 std::string("LinkedInLearningCourse"));
        CHECK_EQ(li_t_dispatch_key(
                     "https://www.linkedin.com/events/"
                     "7084656651378536448/comments/"),
                 std::string("LinkedInEvents"));
        CHECK_EQ(li_t_dispatch_key(
                     "https://www.linkedin.com/events/27-02energy-"
                     "freedom7295762520814874625/comments/"),
                 std::string("LinkedInEvents"));
        CHECK_EQ(li_t_dispatch_key("https://www.linkedin.com/in/x/"),
                 std::string(""));
        CHECK_EQ(li_t_dispatch_key("https://example.com/learning/a/b"),
                 std::string(""));

        // The course pattern alone matches a video URL, but
        // LinkedInLearningCourseIE.suitable() excludes URLs
        // LinkedInLearningIE matches upstream; _match_id() does
        // not consult suitable() and still captures the course.
        CHECK(!ies[2]->suitable(
            "https://www.linkedin.com/learning/course-slug/video-slug"));
        CHECK_EQ(ies[2]->match_id(
                     "https://www.linkedin.com/learning/course-slug/"
                     "video-slug")
                     .value_or(""),
                 std::string("course-slug"));
        // match_id: posts branch only (id2 deviation, see header).
        CHECK_EQ(ies[0]->match_id(
                     "https://www.linkedin.com/posts/a_b-123456789-ab12")
                     .value_or(""),
                 std::string("123456789"));
        CHECK(!ies[0]->match_id(
            "https://www.linkedin.com/feed/update/"
            "urn:li:activity:7016901149999955968/"));
        CHECK_EQ(ies[1]->match_id(
                     "https://www.linkedin.com/learning/course/welcome")
                     .value_or(""),
                 std::string("welcome"));
    }

    // ---- LinkedIn posts ----
    {
        auto ctx = li_t_ctx();
        Value r = li_t_extract(
            "https://www.linkedin.com/posts/mishalkhawaja_title-"
            "ugcPost-6850898786781339649-mM20",
            ctx);
        CHECK_EQ(li_t_str(r, "id"),
                 std::string("6850898786781339649"));
        CHECK_EQ(li_t_str(r, "title"), std::string("Post Title"));
        CHECK_EQ(li_t_str(r, "description"), std::string("Post desc"));
        CHECK_EQ(li_t_str(r, "uploader"), std::string("Mishal K."));
        CHECK_EQ(li_t_str(r, "thumbnail"),
                 std::string("https://img.example.com/post.jpg"));
        CHECK_EQ(li_t_num(r, "like_count"), 123.0);
        CHECK_EQ(li_t_arr(r, "formats"), size_t(2));
        CHECK_EQ(li_t_str(li_t_at(r, "formats", 0), "url"),
                 std::string("https://cdn.example.com/li-360.mp4"));
        CHECK_EQ(li_t_str(li_t_at(r, "formats", 0), "ext"),
                 std::string("mp4"));
        CHECK_EQ(li_t_num(li_t_at(r, "formats", 0), "tbr"), 400.0);
        CHECK_EQ(li_t_num(li_t_at(r, "formats", 1), "tbr"), 1500.0);
        CHECK_EQ(li_t_arr(li_t_obj(r, "subtitles"), "en"), size_t(1));
        CHECK_EQ(li_t_str(li_t_at(li_t_obj(r, "subtitles"), "en", 0),
                          "url"),
                 std::string("https://cdn.example.com/li.vtt"));
        CHECK_EQ(li_t_str(li_t_at(li_t_obj(r, "subtitles"), "en", 0),
                          "ext"),
                 std::string("vtt"));
    }
    // ---- LinkedIn feed/update (id2 branch, no captions) ----
    {
        auto ctx = li_t_ctx();
        Value r = li_t_extract(
            "https://www.linkedin.com/feed/update/"
            "urn:li:activity:7016901149999955968/?utm_source=share",
            ctx);
        CHECK_EQ(li_t_str(r, "id"),
                 std::string("7016901149999955968"));
        CHECK(li_t_has(r, "subtitles"));
        CHECK(!li_t_has(li_t_obj(r, "subtitles"), "en"));
    }

    // ---- LinkedInLearning (welcome: 540 progressive missing) ----
    {
        auto ctx = li_t_ctx();
        Value r = li_t_extract(
            "https://www.linkedin.com/learning/"
            "programming-foundations-fundamentals/welcome?autoplay=true",
            ctx);
        CHECK_EQ(li_t_str(r, "id"), std::string("90426"));
        // Title/metadata from the LAST (720p) response.
        CHECK_EQ(li_t_str(r, "title"), std::string("Welcome"));
        CHECK_EQ(li_t_str(r, "thumbnail"),
                 std::string("https://img.example.com/w.jpg"));
        CHECK_NEAR(li_t_num(r, "timestamp"), 1430396150.82, 0.001);
        CHECK_EQ(li_t_num(r, "duration"), 95.0);
        // 360p + 720p progressive, audio, 2 HLS variants.
        CHECK_EQ(li_t_arr(r, "formats"), size_t(5));
        CHECK_EQ(li_t_str(li_t_at(r, "formats", 0), "format_id"),
                 std::string("progressive-360p"));
        CHECK_EQ(li_t_num(li_t_at(r, "formats", 0), "width"), 640.0);
        CHECK_EQ(li_t_num(li_t_at(r, "formats", 0), "height"), 360.0);
        CHECK_EQ(li_t_num(li_t_at(r, "formats", 0),
                          "source_preference"),
                 1.0);
        CHECK_EQ(li_t_str(li_t_at(r, "formats", 1), "format_id"),
                 std::string("progressive-720p"));
        CHECK_EQ(li_t_str(li_t_at(r, "formats", 2), "format_id"),
                 std::string("audio"));
        CHECK_EQ(li_t_str(li_t_at(r, "formats", 2), "ext"),
                 std::string("m4a"));
        CHECK_EQ(li_t_num(li_t_at(r, "formats", 2), "abr"), 64.0);
        CHECK_EQ(li_t_str(li_t_at(r, "formats", 2), "vcodec"),
                 std::string("none"));
        CHECK(li_t_contains(li_t_str(li_t_at(r, "formats", 3),
                                     "format_id"),
                            "hls"));
        CHECK_EQ(li_t_arr(r, "_format_sort_fields"), size_t(2));
        // json2srt: ends are next start; last end is duration.
        std::string srt =
            li_t_str(li_t_at(li_t_obj(r, "subtitles"), "en", 0), "data");
        CHECK_EQ(srt, std::string(
                          "1\n00:00:00,000 --> 00:00:02,500\nHello\n\n"
                          "2\n00:00:02,500 --> 00:00:05,000\nworld\n\n"
                          "3\n00:00:05,000 --> 00:01:35,000\nagain\n\n"));
        CHECK_EQ(li_t_str(li_t_at(li_t_obj(r, "subtitles"), "en", 0),
                          "ext"),
                 std::string("srt"));
        // Three API calls, exact query shape, placeholder Csrf.
        CHECK_EQ(li_seen_count("learning-api/detailedCourses"), 3);
        CHECK_EQ(li_seen_count("courseSlug=programming-foundations-"
                               "fundamentals"),
                 3);
        CHECK_EQ(li_seen_count("fields=selectedVideo"), 3);
        CHECK_EQ(li_seen_count("q=slugs"), 3);
        CHECK_EQ(li_seen_count("videoSlug=welcome"), 3);
        CHECK_EQ(li_seen_count("resolution=_360"), 1);
        CHECK_EQ(li_seen_count("resolution=_540"), 1);
        CHECK_EQ(li_seen_count("resolution=_720"), 1);
        for (const auto& csrf : li_seen_csrf)
            if (!csrf.empty())
                CHECK_EQ(csrf, std::string("placeholder-jsessionid"));
    }
    // ---- LinkedInLearning bare (no urn/audio/hls/transcript) ----
    {
        auto ctx = li_t_ctx();
        Value r = li_t_extract(
            "https://www.linkedin.com/learning/some-course/bare", ctx);
        CHECK_EQ(li_t_str(r, "id"), std::string("some-course/bare"));
        CHECK_EQ(li_t_arr(r, "formats"), size_t(3));
        CHECK(!li_t_has(r, "thumbnail"));
        CHECK(!li_t_has(r, "timestamp"));
        CHECK(!li_t_has(r, "duration"));
        CHECK(li_t_has(r, "subtitles"));
        CHECK(!li_t_has(li_t_obj(r, "subtitles"), "en"));
    }

    // ---- LinkedInLearningCourse ----
    {
        auto ctx = li_t_ctx();
        Value r = li_t_extract(
            "https://www.linkedin.com/learning/"
            "programming-foundations-fundamentals",
            ctx);
        CHECK_EQ(li_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(li_t_str(r, "id"),
                 std::string("programming-foundations-fundamentals"));
        CHECK_EQ(li_t_str(r, "title"),
                 std::string("Programming Foundations"));
        CHECK_EQ(li_t_str(r, "description"),
                 std::string("Course desc"));
        // Slugless / empty-slug videos skipped: 3 entries.
        CHECK_EQ(li_t_arr(r, "entries"), size_t(3));
        const Value& e0 = li_t_at(r, "entries", 0);
        CHECK_EQ(li_t_str(e0, "_type"), std::string("url_transparent"));
        CHECK_EQ(li_t_str(e0, "ie_key"),
                 std::string("LinkedInLearning"));
        CHECK_EQ(li_t_str(e0, "id"), std::string("90426"));
        CHECK_EQ(li_t_str(e0, "title"), std::string("Welcome"));
        CHECK_EQ(li_t_str(e0, "url"),
                 std::string("https://www.linkedin.com/learning/"
                             "programming-foundations-fundamentals/"
                             "welcome"));
        CHECK_EQ(li_t_str(e0, "chapter"), std::string("Intro"));
        CHECK_EQ(li_t_num(e0, "chapter_number"), 1.0);
        CHECK_EQ(li_t_str(e0, "chapter_id"), std::string("1001"));
        const Value& e1 = li_t_at(r, "entries", 1);
        CHECK_EQ(li_t_str(e1, "id"),
                 std::string(
                     "programming-foundations-fundamentals/setup"));
        CHECK(!li_t_has(e1, "title"));
        const Value& e2 = li_t_at(r, "entries", 2);
        CHECK_EQ(li_t_str(e2, "id"), std::string("90427"));
        CHECK_EQ(li_t_str(e2, "chapter"), std::string("Next"));
        CHECK_EQ(li_t_num(e2, "chapter_number"), 2.0);
        CHECK(!li_t_has(e2, "chapter_id"));
        CHECK_EQ(li_seen_count("fields=chapters,description,title"),
                 1);
        CHECK_EQ(li_seen_count("videoSlug="), 0);
    }

    // ---- LinkedInEvents past ----
    {
        auto ctx = li_t_ctx();
        Value r = li_t_extract(
            "https://www.linkedin.com/events/111/comments/", ctx);
        CHECK_EQ(li_t_str(r, "id"), std::string("111"));
        CHECK_EQ(li_t_str(r, "title"), std::string("Event Title"));
        CHECK_EQ(li_t_str(r, "description"), std::string("Event desc"));
        CHECK_EQ(li_t_str(r, "live_status"), std::string("was_live"));
        CHECK_EQ(li_t_num(r, "timestamp"), 1689113772.0);
        CHECK_EQ(li_t_num(r, "release_timestamp"), 1689174012.0);
        CHECK_EQ(li_t_num(r, "duration"), 1765.0);
        // 2 locations @720 + 1 @360 + 1 HLS variant; DASH skipped.
        CHECK_EQ(li_t_arr(r, "formats"), size_t(4));
        const Value& f0 = li_t_at(r, "formats", 0);
        CHECK_EQ(li_t_str(f0, "url"),
                 std::string("https://cdn.example.com/ev-720.mp4"));
        CHECK_EQ(li_t_num(f0, "width"), 1280.0);
        CHECK_EQ(li_t_num(f0, "height"), 720.0);
        CHECK_EQ(li_t_num(f0, "tbr"), 1500.0);
        CHECK_EQ(li_t_num(f0, "filesize"), 12345678.0);
        CHECK_EQ(li_t_str(f0, "ext"), std::string("mp4"));
        CHECK_EQ(li_t_str(li_t_at(r, "formats", 1), "url"),
                 std::string("https://cdn.example.com/ev-720b.mp4"));
        const Value& f2 = li_t_at(r, "formats", 2);
        CHECK_EQ(li_t_num(f2, "height"), 360.0);
        CHECK(!li_t_has(f2, "tbr"));
        CHECK(!li_t_has(f2, "filesize"));
        CHECK(!li_t_has(f2, "ext"));
        CHECK(li_t_has(r, "subtitles"));
    }
    // ---- LinkedInEvents upcoming / missing player / ongoing ----
    {
        auto ctx = li_t_ctx();
        bool threw = false;
        std::string msg;
        try {
            li_t_extract("https://www.linkedin.com/events/222/", ctx);
        } catch (const ExtractorError& e) {
            threw = true;
            msg = e.what();
            CHECK(e.expected);
        }
        CHECK(threw);
        CHECK_EQ(msg, std::string("This live event is scheduled for "
                                  "tomorrow at 9"));
    }
    {
        auto ctx = li_t_ctx();
        bool threw = false;
        std::string msg;
        try {
            li_t_extract("https://www.linkedin.com/events/333/", ctx);
        } catch (const ExtractorError& e) {
            threw = true;
            msg = e.what();
        }
        CHECK(threw);
        CHECK_EQ(msg,
                 std::string("This live event has not yet started"));
    }
    {
        auto ctx = li_t_ctx();
        bool threw = false;
        std::string msg;
        try {
            li_t_extract("https://www.linkedin.com/events/444/", ctx);
        } catch (const ExtractorError& e) {
            threw = true;
            msg = e.what();
        }
        CHECK(threw);
        CHECK_EQ(msg,
                 std::string("Unable to extract video player data"));
    }
    {
        auto ctx = li_t_ctx();
        Value r = li_t_extract("https://www.linkedin.com/events/555/",
                               ctx);
        CHECK_EQ(li_t_str(r, "live_status"), std::string("is_live"));
        CHECK_EQ(li_t_arr(r, "formats"), size_t(1));
        CHECK(!li_t_has(r, "duration"));
        CHECK(!li_t_has(r, "release_timestamp"));
    }
}


// ===== mxplayer tests =====
// DRAFT tests for batch1 mxplayer.py portion. Canned fixtures
// only; no real site is contacted. Fixtures/expected values mirror
// batch1_draft_mxplayer_oracle.py.
//
// Coordinator: paste into the batch1 test file, call
// run_mxplayer_tests() from main(), and (once
// register_mxplayer_extractors is merged into the batch
// registration) optionally switch mx_t_extract() to extract_url();
// the dispatch checks below pin the registration set/order either
// way (order IS load-bearing here: Season before Mxplayer, see
// the .cpp header).
// Standalone check used while drafting:
//   g++ -std=c++17 -DMX_BATCH1_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch1_draft_mxplayer.cpp
//     batch1_draft_mxplayer_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_mxplayer
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch1_draft_mxplayer.cpp (coordinator: batch1
// header).
void register_mxplayer_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool mx_t_contains(const std::string& s,
                          const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool mx_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string mx_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double mx_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t mx_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& mx_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log ("url?query|video_id") + warnings (reset by ctx()).
static std::vector<std::string> mx_seen;
static std::vector<std::string> mx_warnings;
static int mx_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : mx_seen)
        if (mx_t_contains(u, sub)) ++n;
    return n;
}
static bool mx_warned(const std::string& sub) {
    for (const auto& w : mx_warnings)
        if (mx_t_contains(w, sub)) return true;
    return false;
}

// window.__mxs__ page wrapping the given JSON.
static std::string mx_t_page(const std::string& mxs_json) {
    return "<html><script>window.__mxs__ = " + mxs_json +
           ";</script></html>";
}

static const char* kMxTpM3u8 =
    "#EXTM3U\n"
    "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\",NAME=\"English\","
    "LANGUAGE=\"en\",URI=\"https://tp.example.com/subs/en.m3u8\"\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,"
    "SUBTITLES=\"subs\"\n"
    "https://tp.example.com/v360.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,"
    "SUBTITLES=\"subs\"\n"
    "https://tp.example.com/v720.m3u8\n";
static const char* kMxHlsM3u8 =
    "#EXTM3U\n"
    "#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID=\"subs\",NAME=\"Hindi\","
    "LANGUAGE=\"hi\",URI=\"https://cdn.example.com/subs/hi.m3u8\"\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,"
    "SUBTITLES=\"subs\"\n"
    "https://tp.example.com/v720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1200000,RESOLUTION=854x480,"
    "SUBTITLES=\"subs\"\n"
    "https://cdn.example.com/base/v480.m3u8\n";
static const char* kMxDashMpd =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
    "mediaPresentationDuration=\"PT2451S\" type=\"static\">\n"
    "  <Period>\n"
    "    <AdaptationSet mimeType=\"video/mp4\" lang=\"und\">\n"
    "      <Representation id=\"v1\" bandwidth=\"4200000\" "
    "width=\"1280\" height=\"720\" codecs=\"avc1.640028\">\n"
    "        <BaseURL>https://cdn.example.com/base/dash/v720.mp4"
    "</BaseURL>\n"
    "      </Representation>\n"
    "    </AdaptationSet>\n"
    "    <AdaptationSet mimeType=\"audio/mp4\" lang=\"und\">\n"
    "      <Representation id=\"a1\" bandwidth=\"128000\" "
    "codecs=\"mp4a.40.2\">\n"
    "        <BaseURL>https://cdn.example.com/base/dash/a.m4a"
    "</BaseURL>\n"
    "      </Representation>\n"
    "    </AdaptationSet>\n"
    "    <AdaptationSet mimeType=\"text/vtt\" lang=\"hi\">\n"
    "      <Representation id=\"s1\" bandwidth=\"1000\">\n"
    "        <BaseURL>https://cdn.example.com/subs/hi.vtt"
    "</BaseURL>\n"
    "      </Representation>\n"
    "    </AdaptationSet>\n"
    "  </Period>\n"
    "</MPD>\n";

// 10-item season page JSON with the given next value ("" = none).
static std::string mx_t_season_page(int first_episode,
                                    const std::string& next) {
    std::string items;
    for (int i = 0; i < 10; ++i) {
        if (i) items += ",";
        items += "{\"shareUrl\":\"/show/watch-x/season-4/episode-" +
                 std::to_string(first_episode + i) +
                 "-online-aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa" +
                 std::to_string(i) + "\"}";
    }
    return "{\"items\":[" + items + "],\"next\":\"" + next + "\"}";
}

static ExtractContext mx_t_ctx(
    const Value& params = Value::object({})) {
    mx_seen.clear();
    mx_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& kv : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") +
                 kv.first + "=" + kv.second;
        mx_seen.push_back(u + "|" + req.video_id.value_or(""));
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return mx_t_contains(u, sub);
        };

        // --- manifests ---
        if (has("tp.example.com/tp.m3u8")) return mk(kMxTpM3u8);
        if (has("cdn.example.com/base/hls/high.m3u8"))
            return mk(kMxHlsM3u8);
        if (has("cdn.example.com/base/dash/high.mpd") ||
            has("abs.example.com/abs.mpd"))
            return mk(kMxDashMpd);
        // mx/hls.m3u8 and fail.example.com: fetch failure
        // (fatal=False upstream, so extraction continues).

        // --- Mxplayer episode (full metadata) ---
        if (has("mxplayer.in/show/watch-my-girlfriend-is-an-alien/"
                "season-1/episode-1-online-"
                "9d2013d31d5835bb8400e3b3c5e7bb72"))
            return mk(mx_t_page(
                R"J({"config":{"videoCdnBaseUrl":"https://cdn.example.com/base///","imageBaseUrl":"https://img.example.com/i/"},"entities":{"9d2013d31d5835bb8400e3b3c5e7bb72":{"title":"<b>Episode</b> 1","rating":"16","description":"  desc &amp; more ","duration":2451.9,"sequence":1,"genres":["Drama","<i>Romance</i>","",123,null],"releaseDate":"2024-12-01T00:00:00+05:30","tags":[{"name":"Tag1"},{"name":""},{"x":1},"junk",{"name":123}],"imageInfo":[{"type":"poster","height":720,"url":"p.jpg","width":1280},{"type":null,"url":"https://abs.example.com/a.jpg"},"junk",{}],"titleContentImageInfo":[{"type":"thumb","url":"/t.jpg","width":"640"}],"publishTime":"2024-11-24T10:00:00Z","viewCount":"999","container":{"title":"Season 1","sequence":"1","container":{"title":"My Girlfriend Is An Alien"}},"contributors":[{"type":"actor","name":"A <b>One</b>"},{"type":"director","name":"D One"},{"type":"actor","name":""},{"name":"NoType"},"junk",{"type":"actor","name":123}],"stream":{"thirdParty":{"a":"https://tp.example.com/tp.m3u8","b":"https://tp.example.com/tp.m3u8","c":"not url","d":"https://tp.example.com/movie.mp4"},"hls":{"high":"hls/high.m3u8"},"dash":{"high":"dash/high.mpd"},"mxplay":{"hls":{"high":"mx/hls.m3u8"},"dash":{"high":"https://abs.example.com/abs.mpd"}}}}}})J"));
        // --- Mxplayer movie (sparse, no config) ---
        if (has("mxplayer.in/movie/watch-thiruchitrambalam-movie-"
                "online-fbba39c1fdf8b14cffcea05f0635da84"))
            return mk(mx_t_page(
                R"J({"entities":{"fbba39c1fdf8b14cffcea05f0635da84":{"title":"","rating":0,"duration":0,"genres":[],"stream":{"hls":{"high":"rel.m3u8"},"mxplay":{"dash":{"high":"https://abs.example.com/abs.mpd"}}}}}})J"));
        // --- DRM (bool true) / non-bool drmProtect ---
        if (has("watch-drm-movie-online-"
                "0123456789abcdef0123456789abcdef"))
            return mk(mx_t_page(
                R"J({"config":{"videoCdnBaseUrl":"https://cdn.example.com/base/"},"entities":{"0123456789abcdef0123456789abcdef":{"title":"DRM Movie","stream":{"drmProtect":true,"hls":{"high":"hls/high.m3u8"}}}}})J"));
        if (has("watch-notdrm-movie-online-"
                "0123456789abcdef0123456789abcde0"))
            return mk(mx_t_page(
                R"J({"entities":{"0123456789abcdef0123456789abcde0":{"title":"Not DRM","stream":{"drmProtect":"yes"}}}})J"));
        // --- geo sub-message / empty sub-message ---
        if (has("watch-geo-movie-online-"
                "11111111111111111111111111111111"))
            return mk(
                "<html><div class=\"foo sub-message bar\">Not "
                "<b>available</b> &amp; sorry</div><script>"
                "window.__mxs__ = {\"entities\":{}};</script>"
                "</html>");
        if (has("watch-emptygeo-movie-online-"
                "11111111111111111111111111111112"))
            return mk(
                "<html><div class=\"sub-message\">  </div>"
                "<script>window.__mxs__ = {\"entities\":{}};"
                "</script></html>");
        // --- no __mxs__ / entities missing / unsupported ext ---
        if (has("watch-nomxs-movie-online-"
                "22222222222222222222222222222222"))
            return mk("<html>no data</html>");
        if (has("watch-noent-movie-online-"
                "22222222222222222222222222222223"))
            return mk(mx_t_page(R"J({"config":{}})J"));
        if (has("watch-unsup-movie-online-"
                "22222222222222222222222222222224"))
            return mk(mx_t_page(
                R"J({"entities":{"22222222222222222222222222222224":{"stream":{"thirdParty":{"x":"https://tp.example.com/x.M3U8","y":"https://tp.example.com/y.mp4"}}}}})J"));
        if (has("watch-failman-movie-online-"
                "22222222222222222222222222222225"))
            return mk(mx_t_page(
                R"J({"entities":{"22222222222222222222222222222225":{"stream":{"hls":{"high":"https://fail.example.com/x.m3u8"}}}}})J"));

        // --- MxplayerSeason pages ---
        if (has("mxplayer.in/show/watch-campus-beats/seasons/"
                "season-4-925794ae840c597b3c36f2d8f2f138b8"))
            return mk(mx_t_page(
                R"J({"entities":{"925794ae840c597b3c36f2d8f2f138b8":{"title":"Season 4","container":{"title":"Campus <b>Beats</b>"},"tabs":[{"api":"season/episodes"},{"api":"https://other.example.com/ignored"}]}}})J"));
        if (has("api.mxplayer.in/v1/web/season/episodes?page=2"))
            return mk(
                R"J({"items":[{"shareUrl":"/show/watch-x/season-4/episode-11-online-bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"},{"shareUrl":123},{}],"next":"page=3&size=10"})J");
        if (has("api.mxplayer.in/v1/web/season/episodes"))
            return mk(mx_t_season_page(1, "page=2&size=10"));
        if (has("mxplayer.in/show/watch-short/seasons/season-1-"
                "33333333333333333333333333333333"))
            return mk(mx_t_page(
                R"J({"entities":{"33333333333333333333333333333333":{"title":"Season 1","tabs":[{"api":"season/short"}]}}})J"));
        if (has("api.mxplayer.in/v1/web/season/short"))
            return mk(
                R"J({"items":[{"shareUrl":"/show/watch-short/season-1/episode-1-online-cccccccccccccccccccccccccccccccc"},{"shareUrl":"/show/watch-short/season-1/episode-2-online-cccccccccccccccccccccccccccccccd"}],"next":"page=2"})J");
        if (has("mxplayer.in/show/watch-nonnext/seasons/season-1-"
                "33333333333333333333333333333334"))
            return mk(mx_t_page(
                R"J({"entities":{"33333333333333333333333333333334":{"container":{"title":"Only Series"},"tabs":[{"api":"season/nonnext"}]}}})J"));
        if (has("api.mxplayer.in/v1/web/season/nonnext"))
            return mk(mx_t_season_page(1, "page="));
        if (has("mxplayer.in/show/watch-noapi/seasons/season-1-"
                "33333333333333333333333333333335"))
            return mk(mx_t_page(
                R"J({"entities":{"33333333333333333333333333333335":{"title":"Season 1","tabs":[]}}})J"));
        if (has("mxplayer.in/show/watch-notitle/seasons/season-1-"
                "33333333333333333333333333333336"))
            return mk(mx_t_page(
                R"J({"entities":{"33333333333333333333333333333336":{"tabs":[{"api":"season/empty"}]}}})J"));
        if (has("api.mxplayer.in/v1/web/season/empty"))
            return mk(R"J({"items":[]})J");
        if (has("mxplayer.in/show/watch-loop/seasons/season-1-"
                "33333333333333333333333333333337"))
            return mk(mx_t_page(
                R"J({"entities":{"33333333333333333333333333333337":{"title":"Season 1","tabs":[{"api":"season/loop"}]}}})J"));
        if (has("api.mxplayer.in/v1/web/season/loop"))
            return mk(mx_t_season_page(1, "page=9"));

        // --- MxplayerShow pages ---
        if (has("mxplayer.in/show/watch-bhaukaal-series-online-"
                "775ad3b682fde6a608559a60986b230d"))
            return mk(mx_t_page(
                R"J({"entities":{"775ad3b682fde6a608559a60986b230d":{"title":"Bhaukaal <i>Series</i>","tabs":[{"containers":[{"id":"seasonOne"},{"id":123},{"id":null},{}]},{"containers":[{"id":"seasonTwo"}]}]}}})J"));
        if (has("mxplayer.in/show/watch-empty-series-online-"
                "775ad3b682fde6a608559a60986b230e"))
            return mk(mx_t_page(
                R"J({"entities":{"775ad3b682fde6a608559a60986b230e":{"title":"","tabs":[]}}})J"));

        // --- MxplayerRedirect seo API (query url=<path>) ---
        if (has("seo.mxplayer.in/v1/api/seo/get-url-details")) {
            auto it = req.query.find("url");
            std::string path =
                it == req.query.end() ? "" : it->second;
            if (mx_t_contains(path, "/detail/episode/3eda"))
                return mk(
                    R"J({"data":{"redirect":"/show/watch-x/season-2/megiddo-online-3eda0b3baf27f2892d3fca2fd650fb95"}})J");
            if (mx_t_contains(path, "/detail/season/41a6"))
                return mk(
                    R"J({"data":{"redirect":"/show/watch-x/seasons/season-3-41a6d7432bea96f2f0d06a625b39d9b1"}})J");
            if (mx_t_contains(path, "/detail/tvshow/e7c6"))
                return mk(
                    R"J({"data":{"redirect":"/show/watch-x-series-online-e7c68fb3951e61986af073a719c2ee4f"}})J");
            if (mx_t_contains(path, "/detail/movie/0c58"))
                return mk(
                    R"J({"data":{"redirect":"https://example.com/movie"}})J");
            if (mx_t_contains(path, "/detail/shorts/55c7"))
                return mk(R"J({"data":{}})J");
            if (mx_t_contains(path, "/detail/episode/aaaa"))
                return mk(
                    R"J({"data":{"redirect":"/detail/episode/aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"}})J");
            return std::nullopt;  // seo fetch failure
        }

        return std::nullopt;
    };
    return make_context(fetch, params,
                        [](const std::string& w) {
                            mx_warnings.push_back(w);
                        });
}

static std::vector<std::shared_ptr<InfoExtractor>>
mx_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_mxplayer_extractors(out);
    return out;
}
static std::string mx_t_dispatch(
    const std::string& url,
    const std::vector<std::shared_ptr<InfoExtractor>>& ies) {
    for (auto& ie : ies)
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static Value mx_t_extract(const std::string& url,
                          ExtractContext& ctx) {
    for (auto& ie : mx_t_extractors())
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    throw UnsupportedError(url);
}

static void mx_test_dispatch() {
    auto ies = mx_t_extractors();
    CHECK_EQ(ies.size(), size_t(4));
    // Load-bearing order: Season first (see .cpp header).
    CHECK_EQ(ies[0]->ie_key(), std::string("MxplayerSeason"));
    CHECK_EQ(ies[1]->ie_key(), std::string("Mxplayer"));
    CHECK_EQ(ies[2]->ie_key(), std::string("MxplayerShow"));
    CHECK_EQ(ies[3]->ie_key(), std::string("MxplayerRedirect"));

    const std::string ep =
        "9d2013d31d5835bb8400e3b3c5e7bb72";
    struct Case {
        const char* url;
        const char* key;
    };
    const Case cases[] = {
        {"https://www.mxplayer.in/show/watch-x/season-1/"
         "episode-1-online-9d2013d31d5835bb8400e3b3c5e7bb72",
         "Mxplayer"},
        {"https://www.mxplayer.in/movie/watch-x-movie-online-"
         "fbba39c1fdf8b14cffcea05f0635da84",
         "Mxplayer"},
        {"http://mxplayer.in/shorts/watch-x-online-"
         "c36b0ad18e56f1da0743ad826fe9e14b?foo=bar",
         "Mxplayer"},
        // Season URL: Mxplayer's pattern (lookahead dropped)
        // matches this too; Season-first order saves it.
        {"https://www.mxplayer.in/show/watch-campus-beats/"
         "seasons/season-4-925794ae840c597b3c36f2d8f2f138b8",
         "MxplayerSeason"},
        {"https://www.mxplayer.in/show/watch-bhaukaal-series-"
         "online-775ad3b682fde6a608559a60986b230d",
         "MxplayerShow"},
        {"https://www.mxplayer.in/detail/episode/"
         "3eda0b3baf27f2892d3fca2fd650fb95",
         "MxplayerRedirect"},
        {"https://www.mxplayer.in/detail/movie/"
         "0c586053d7ac563ca911ddfe08cf922f",
         "MxplayerRedirect"},
        {"https://www.mxplayer.in/detail/season/"
         "41a6d7432bea96f2f0d06a625b39d9b1",
         "MxplayerRedirect"},
        {"https://www.mxplayer.in/detail/shorts/"
         "55c77863e406c7b71f6bab28f7fbbe85",
         "MxplayerRedirect"},
        {"https://www.mxplayer.in/detail/tvshow/"
         "e7c68fb3951e61986af073a719c2ee4f",
         "MxplayerRedirect"},
        // No match: uppercase hex, short hex, unknown detail
        // type, missing display segment, other host.
        {"https://www.mxplayer.in/movie/watch-x-"
         "FBBA39C1FDF8B14CFFCEA05F0635DA84",
         ""},
        {"https://www.mxplayer.in/movie/watch-x-"
         "fbba39c1fdf8b14cffcea05f0635da8",
         ""},
        {"https://www.mxplayer.in/detail/video/"
         "3eda0b3baf27f2892d3fca2fd650fb95",
         ""},
        {"https://www.mxplayer.in/show/watch-x/season-1/"
         "9d2013d31d5835bb8400e3b3c5e7bb72",
         ""},
        {"https://example.com/movie/watch-x-"
         "fbba39c1fdf8b14cffcea05f0635da84",
         ""},
    };
    for (const auto& c : cases)
        CHECK_EQ(mx_t_dispatch(c.url, ies), std::string(c.key));
    (void)ep;

    // Prove the order is load-bearing: Mxplayer-first steals
    // the season URL (upstream's (?!seasons/) prevents this).
    std::vector<std::shared_ptr<InfoExtractor>> mx_first = {
        ies[1], ies[0], ies[2], ies[3]};
    CHECK_EQ(mx_t_dispatch(
                 "https://www.mxplayer.in/show/watch-campus-beats/"
                 "seasons/season-4-"
                 "925794ae840c597b3c36f2d8f2f138b8",
                 mx_first),
             std::string("Mxplayer"));
}

static void mx_test_episode() {
    auto ctx = mx_t_ctx();
    Value v = mx_t_extract(
        "https://www.mxplayer.in/show/"
        "watch-my-girlfriend-is-an-alien/season-1/"
        "episode-1-online-9d2013d31d5835bb8400e3b3c5e7bb72",
        ctx);
    CHECK_EQ(mx_t_str(v, "id"),
             std::string("9d2013d31d5835bb8400e3b3c5e7bb72"));
    CHECK_EQ(mx_t_str(v, "display_id"),
             std::string("episode-1-online"));
    CHECK_EQ(mx_t_str(v, "title"), std::string("Episode 1"));
    CHECK_EQ(mx_t_num(v, "age_limit"), 16.0);
    CHECK_EQ(mx_t_str(v, "description"),
             std::string("desc & more"));
    CHECK_EQ(mx_t_num(v, "duration"), 2451.0);
    CHECK_EQ(mx_t_num(v, "episode_number"), 1.0);
    CHECK(!mx_t_has(v, "episode"));  // derived downstream
    CHECK(!mx_t_has(v, "ext"));
    CHECK_EQ(mx_t_arr(v, "genres"), size_t(2));
    CHECK_EQ(mx_t_at(v, "genres", 0).as_string(),
             std::string("Drama"));
    CHECK_EQ(mx_t_at(v, "genres", 1).as_string(),
             std::string("Romance"));
    CHECK_EQ(mx_t_num(v, "release_timestamp"), 1732991400.0);
    CHECK_EQ(mx_t_arr(v, "tags"), size_t(1));
    CHECK_EQ(mx_t_at(v, "tags", 0).as_string(),
             std::string("Tag1"));
    CHECK_EQ(mx_t_num(v, "timestamp"), 1732442400.0);
    CHECK_EQ(mx_t_num(v, "view_count"), 999.0);
    CHECK_EQ(mx_t_str(v, "season"), std::string("Season 1"));
    CHECK_EQ(mx_t_num(v, "season_number"), 1.0);
    CHECK_EQ(mx_t_str(v, "series"),
             std::string("My Girlfriend Is An Alien"));
    CHECK_EQ(mx_t_arr(v, "cast"), size_t(1));
    CHECK_EQ(mx_t_at(v, "cast", 0).as_string(),
             std::string("A One"));
    CHECK_EQ(mx_t_arr(v, "creators"), size_t(1));
    CHECK_EQ(mx_t_at(v, "creators", 0).as_string(),
             std::string("D One"));
    // Thumbnails: imageInfo then titleContentImageInfo; junk and
    // {} items drop, null type drops only the id key.
    CHECK_EQ(mx_t_arr(v, "thumbnails"), size_t(3));
    const Value& th0 = mx_t_at(v, "thumbnails", 0);
    CHECK_EQ(mx_t_str(th0, "id"), std::string("poster"));
    CHECK_EQ(mx_t_str(th0, "url"),
             std::string("https://img.example.com/i/p.jpg"));
    CHECK_EQ(mx_t_num(th0, "width"), 1280.0);
    CHECK_EQ(mx_t_num(th0, "height"), 720.0);
    const Value& th1 = mx_t_at(v, "thumbnails", 1);
    CHECK(!mx_t_has(th1, "id"));
    CHECK_EQ(mx_t_str(th1, "url"),
             std::string("https://abs.example.com/a.jpg"));
    const Value& th2 = mx_t_at(v, "thumbnails", 2);
    CHECK_EQ(mx_t_str(th2, "id"), std::string("thumb"));
    CHECK_EQ(mx_t_str(th2, "url"),
             std::string("https://img.example.com/t.jpg"));
    CHECK_EQ(mx_t_num(th2, "width"), 640.0);

    // Formats: thirdParty m3u8 (deduped manifest, mp4 warned),
    // hls (v720 dup removed), dash (tbr/4.2), mxplay hls fetch
    // failure skipped, mxplay dash dup formats removed.
    CHECK_EQ(mx_t_arr(v, "formats"), size_t(5));
    CHECK_EQ(mx_t_str(mx_t_at(v, "formats", 0), "url"),
             std::string("https://tp.example.com/v360.m3u8"));
    CHECK_EQ(mx_t_str(mx_t_at(v, "formats", 1), "url"),
             std::string("https://tp.example.com/v720.m3u8"));
    CHECK_EQ(mx_t_str(mx_t_at(v, "formats", 2), "url"),
             std::string("https://cdn.example.com/base/v480.m3u8"));
    const Value& dash_v = mx_t_at(v, "formats", 3);
    CHECK_EQ(mx_t_str(dash_v, "url"),
             std::string(
                 "https://cdn.example.com/base/dash/v720.mp4"));
    CHECK(mx_t_contains(mx_t_str(dash_v, "format_id"), "dash"));
    CHECK_NEAR(mx_t_num(dash_v, "tbr"), 1000.0, 1e-9);
    const Value& dash_a = mx_t_at(v, "formats", 4);
    CHECK_NEAR(mx_t_num(dash_a, "tbr"), 128.0 / 4.2, 1e-9);
    CHECK(mx_warned("Unsupported stream type: mp4"));
    // Manifest fetch order: thirdParty, hls, dash, mxplay hls,
    // mxplay dash (duplicate thirdParty fetched once).
    CHECK_EQ(mx_seen_count("tp.example.com/tp.m3u8"), 1);
    CHECK_EQ(mx_seen_count("base/hls/high.m3u8"), 1);
    CHECK_EQ(mx_seen_count("base/dash/high.mpd"), 1);
    CHECK_EQ(mx_seen_count("base/mx/hls.m3u8"), 1);
    CHECK_EQ(mx_seen_count("abs.example.com/abs.mpd"), 1);
    // Subtitles merged across manifests: en from thirdParty,
    // hi from both hls and dash.
    const Value* subs = v.find("subtitles");
    CHECK(subs && subs->is_object());
    CHECK_EQ(mx_t_arr(*subs, "en"), size_t(1));
    CHECK_EQ(mx_t_arr(*subs, "hi"), size_t(2));
}

static void mx_test_movie_and_sparse() {
    {
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/movie/"
            "watch-thiruchitrambalam-movie-online-"
            "fbba39c1fdf8b14cffcea05f0635da84",
            ctx);
        CHECK_EQ(mx_t_str(v, "display_id"),
                 std::string(
                     "watch-thiruchitrambalam-movie-online"));
        // Sparse metadata: '' title / [] genres absent (upstream
        // traverse filters), 0 age_limit/duration kept.
        CHECK(!mx_t_has(v, "title"));
        CHECK(!mx_t_has(v, "genres"));
        CHECK(!mx_t_has(v, "thumbnails"));
        CHECK(!mx_t_has(v, "cast"));
        CHECK_EQ(mx_t_num(v, "age_limit"), 0.0);
        CHECK_EQ(mx_t_num(v, "duration"), 0.0);
        // No config: relative hls drops, absolute mxplay dash
        // survives urljoin(None, ...).
        CHECK_EQ(mx_t_arr(v, "formats"), size_t(2));
        CHECK_EQ(mx_seen_count("rel.m3u8"), 0);
        CHECK_EQ(mx_seen_count("abs.example.com/abs.mpd"), 1);
    }
    {
        // Entities missing entirely: id/display/formats/
        // subtitles only, no throw (upstream traverse on None).
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/movie/watch-noent-movie-"
            "online-22222222222222222222222222222223",
            ctx);
        CHECK_EQ(mx_t_arr(v, "formats"), size_t(0));
        CHECK(mx_t_has(v, "subtitles"));
        CHECK(!mx_t_has(v, "title"));
    }
    {
        auto ctx = mx_t_ctx();
        CHECK_THROWS(mx_t_extract(
            "https://www.mxplayer.in/movie/watch-nomxs-movie-"
            "online-22222222222222222222222222222222",
            ctx));
    }
    {
        // determine_ext is case-sensitive upstream.
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/movie/watch-unsup-movie-"
            "online-22222222222222222222222222222224",
            ctx);
        CHECK_EQ(mx_t_arr(v, "formats"), size_t(0));
        CHECK(mx_warned("Unsupported stream type: M3U8"));
        CHECK(mx_warned("Unsupported stream type: mp4"));
        CHECK_EQ(mx_seen_count("tp.example.com/x.M3U8"), 0);
    }
    {
        // Manifest fetch failure is non-fatal (fatal=False).
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/movie/watch-failman-movie-"
            "online-22222222222222222222222222222225",
            ctx);
        CHECK_EQ(mx_t_arr(v, "formats"), size_t(0));
        CHECK_EQ(mx_seen_count("fail.example.com/x.m3u8"), 1);
    }
}

static void mx_test_drm_and_geo() {
    const char* drm_url =
        "https://www.mxplayer.in/movie/watch-drm-movie-online-"
        "0123456789abcdef0123456789abcdef";
    {
        auto ctx = mx_t_ctx();
        bool threw = false;
        try {
            mx_t_extract(drm_url, ctx);
        } catch (const ExtractorError& e) {
            threw = true;
            CHECK(e.expected);
            CHECK(mx_t_contains(e.msg(), "DRM protected"));
        }
        CHECK(threw);
        // DRM fires before any manifest fetch, as upstream.
        CHECK_EQ(mx_seen_count("high.m3u8"), 0);
    }
    {
        // ignore_no_formats_error softens report_drm to a
        // warning and extraction continues.
        Value params = Value::object(
            {{"ignore_no_formats_error", Value(true)}});
        auto ctx = mx_t_ctx(params);
        Value v = mx_t_extract(drm_url, ctx);
        CHECK(mx_warned("This video is DRM protected"));
        CHECK(mx_t_arr(v, "formats") > 0);
    }
    {
        // {bool} type filter: "yes" does not fire.
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/movie/watch-notdrm-movie-"
            "online-0123456789abcdef0123456789abcde0",
            ctx);
        CHECK_EQ(mx_t_str(v, "title"), std::string("Not DRM"));
        CHECK_EQ(mx_t_arr(v, "formats"), size_t(0));
    }
    {
        auto ctx = mx_t_ctx();
        bool threw = false;
        try {
            mx_t_extract(
                "https://www.mxplayer.in/movie/watch-geo-movie-"
                "online-11111111111111111111111111111111",
                ctx);
        } catch (const GeoRestrictedError& e) {
            threw = true;
            CHECK_EQ(e.msg(),
                     std::string("Not available & sorry"));
            CHECK_EQ(e.countries.size(), size_t(1));
            CHECK_EQ(e.countries[0], std::string("IN"));
        }
        CHECK(threw);
    }
    {
        // Geo is NOT softened by ignore_no_formats_error
        // (metadata_available=False upstream).
        Value params = Value::object(
            {{"ignore_no_formats_error", Value(true)}});
        auto ctx = mx_t_ctx(params);
        CHECK_THROWS(mx_t_extract(
            "https://www.mxplayer.in/movie/watch-geo-movie-"
            "online-11111111111111111111111111111111",
            ctx));
    }
    {
        // Empty sub-message: no geo error.
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/movie/watch-emptygeo-movie-"
            "online-11111111111111111111111111111112",
            ctx);
        CHECK_EQ(mx_t_arr(v, "formats"), size_t(0));
    }
}

static void mx_test_season() {
    {
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/show/watch-campus-beats/"
            "seasons/season-4-925794ae840c597b3c36f2d8f2f138b8",
            ctx);
        CHECK_EQ(mx_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(mx_t_str(v, "id"),
                 std::string("925794ae840c597b3c36f2d8f2f138b8"));
        CHECK_EQ(mx_t_str(v, "title"),
                 std::string("Campus Beats - Season 4"));
        // Page 1: 10 entries; page 2: 1 surviving shareUrl
        // (123 / missing drop) -> stop despite next.
        CHECK_EQ(mx_t_arr(v, "entries"), size_t(11));
        const Value& e0 = mx_t_at(v, "entries", 0);
        CHECK_EQ(mx_t_str(e0, "_type"), std::string("url"));
        CHECK_EQ(mx_t_str(e0, "ie_key"),
                 std::string("MxplayerRedirect"));
        CHECK(mx_t_contains(mx_t_str(e0, "url"),
                            "https://www.mxplayer.in/show/"));
        const Value& e10 = mx_t_at(v, "entries", 10);
        CHECK(mx_t_contains(mx_t_str(e10, "url"), "episode-11"));
        // First tabs[].api wins; page 2 query forwarded.
        CHECK_EQ(mx_seen_count("other.example.com"), 0);
        CHECK_EQ(mx_seen_count("season/episodes"), 2);
        CHECK_EQ(mx_seen_count("season/episodes?page=2&size=10"),
                 1);
    }
    {
        // Short first page stops even though next is present.
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/show/watch-short/seasons/"
            "season-1-33333333333333333333333333333333",
            ctx);
        CHECK_EQ(mx_t_arr(v, "entries"), size_t(2));
        CHECK_EQ(mx_t_str(v, "title"), std::string("Season 1"));
        CHECK_EQ(mx_seen_count("season/short"), 1);
    }
    {
        // Full page but next parses to {} (blank value dropped)
        // -> stop. Series-only title via join_nonempty.
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/show/watch-nonnext/seasons/"
            "season-1-33333333333333333333333333333334",
            ctx);
        CHECK_EQ(mx_t_arr(v, "entries"), size_t(10));
        CHECK_EQ(mx_t_str(v, "title"),
                 std::string("Only Series"));
        CHECK_EQ(mx_seen_count("season/nonnext"), 1);
    }
    {
        // No surviving api URL: ExtractorError, no API fetch.
        auto ctx = mx_t_ctx();
        CHECK_THROWS(mx_t_extract(
            "https://www.mxplayer.in/show/watch-noapi/seasons/"
            "season-1-33333333333333333333333333333335",
            ctx));
        CHECK_EQ(mx_seen_count("api.mxplayer.in"), 0);
    }
    {
        // Both titles missing: join_nonempty '' -> playlist
        // title omitted, entries still returned.
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/show/watch-notitle/seasons/"
            "season-1-33333333333333333333333333333336",
            ctx);
        CHECK(!mx_t_has(v, "title"));
        CHECK_EQ(mx_t_arr(v, "entries"), size_t(0));
    }
    {
        // Pagination cap: endless full pages truncate.
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/show/watch-loop/seasons/"
            "season-1-33333333333333333333333333333337",
            ctx);
        CHECK_EQ(mx_t_arr(v, "entries"), size_t(10000));
        CHECK_EQ(mx_seen_count("season/loop"), 1000);
        CHECK(mx_warned("truncating"));
    }
}

static void mx_test_show() {
    {
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/show/"
            "watch-bhaukaal-series-online-"
            "775ad3b682fde6a608559a60986b230d",
            ctx);
        CHECK_EQ(mx_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(mx_t_str(v, "title"),
                 std::string("Bhaukaal Series"));
        // ids: seasonOne, 123 (stringified), seasonTwo;
        // null / missing drop.
        CHECK_EQ(mx_t_arr(v, "entries"), size_t(3));
        CHECK_EQ(mx_t_str(mx_t_at(v, "entries", 0), "url"),
                 std::string("https://www.mxplayer.in/detail/"
                             "season/seasonOne"));
        CHECK_EQ(mx_t_str(mx_t_at(v, "entries", 1), "url"),
                 std::string("https://www.mxplayer.in/detail/"
                             "season/123"));
        CHECK_EQ(mx_t_str(mx_t_at(v, "entries", 2), "url"),
                 std::string("https://www.mxplayer.in/detail/"
                             "season/seasonTwo"));
        CHECK_EQ(mx_t_str(mx_t_at(v, "entries", 0), "ie_key"),
                 std::string("MxplayerRedirect"));
    }
    {
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/show/"
            "watch-empty-series-online-"
            "775ad3b682fde6a608559a60986b230e",
            ctx);
        CHECK_EQ(mx_t_arr(v, "entries"), size_t(0));
        CHECK(!mx_t_has(v, "title"));
    }
}

static void mx_test_redirect() {
    {
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/detail/episode/"
            "3eda0b3baf27f2892d3fca2fd650fb95?foo=bar",
            ctx);
        CHECK_EQ(mx_t_str(v, "_type"), std::string("url"));
        CHECK_EQ(mx_t_str(v, "ie_key"), std::string("Mxplayer"));
        CHECK_EQ(mx_t_str(v, "url"),
                 std::string("https://www.mxplayer.in/show/"
                             "watch-x/season-2/megiddo-online-"
                             "3eda0b3baf27f2892d3fca2fd650fb95"));
        // seo query carries the path only.
        CHECK_EQ(mx_seen_count("url=/detail/episode/"
                               "3eda0b3baf27f2892d3fca2fd650fb95|"
                               "3eda0b3baf27f2892d3fca2fd650fb95"),
                 1);
    }
    {
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/detail/season/"
            "41a6d7432bea96f2f0d06a625b39d9b1",
            ctx);
        CHECK_EQ(mx_t_str(v, "ie_key"),
                 std::string("MxplayerSeason"));
    }
    {
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/detail/tvshow/"
            "e7c68fb3951e61986af073a719c2ee4f",
            ctx);
        CHECK_EQ(mx_t_str(v, "ie_key"),
                 std::string("MxplayerShow"));
    }
    {
        // External redirect kept, ie chosen by detail type.
        auto ctx = mx_t_ctx();
        Value v = mx_t_extract(
            "https://www.mxplayer.in/detail/movie/"
            "0c586053d7ac563ca911ddfe08cf922f",
            ctx);
        CHECK_EQ(mx_t_str(v, "url"),
                 std::string("https://example.com/movie"));
        CHECK_EQ(mx_t_str(v, "ie_key"), std::string("Mxplayer"));
    }
    {
        auto ctx = mx_t_ctx();
        bool threw = false;
        try {
            mx_t_extract("https://www.mxplayer.in/detail/shorts/"
                         "55c77863e406c7b71f6bab28f7fbbe85",
                         ctx);
        } catch (const ExtractorError& e) {
            threw = true;
            CHECK_EQ(e.msg(),
                     std::string("Unable to resolve redirect URL"));
        }
        CHECK(threw);
    }
    {
        // Redirect loop back to a detail URL: UnsupportedError.
        auto ctx = mx_t_ctx();
        bool threw = false;
        try {
            mx_t_extract("https://www.mxplayer.in/detail/episode/"
                         "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                         ctx);
        } catch (const UnsupportedError& e) {
            threw = true;
            CHECK(mx_t_contains(e.msg(), "Unsupported URL"));
            CHECK(mx_t_contains(e.msg(), "/detail/episode/"));
        }
        CHECK(threw);
    }
    {
        // seo fetch failure.
        auto ctx = mx_t_ctx();
        CHECK_THROWS(mx_t_extract(
            "https://www.mxplayer.in/detail/episode/"
            "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb",
            ctx));
    }
}

void run_mxplayer_tests() {
    mx_test_dispatch();
    mx_test_episode();
    mx_test_movie_and_sparse();
    mx_test_drm_and_geo();
    mx_test_season();
    mx_test_show();
    mx_test_redirect();
}


// ===== rokfin tests =====
// DRAFT tests for batch1 rokfin.py portion. Canned fixtures only;
// no real site is contacted. Fixtures/expected values mirror
// batch1_draft_rokfin_oracle.py. The search access key below is a
// fake fixture value served by the canned JS, not a real
// credential.
//
// Coordinator: paste into the batch1 extractor tests, call
// run_rokfin_tests() from main(), and (once
// register_rokfin_extractors is merged into the batch
// registration) optionally switch rk_t_extract() to extract_url();
// the dispatch checks below pin the specific-before-catch-all
// registration order either way.
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH1_ROKFIN_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch1_draft_rokfin.cpp
//     batch1_draft_rokfin_test.cpp -L<tree>/build
//     -lytdlp_cpp -lcrypto -o /tmp/test_rokfin_batch1
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

using namespace ytdlp;

namespace ytdlp {
// Declared in batch1_draft_rokfin.cpp (coordinator: batch header).
void register_rokfin_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

static bool rk_t_contains(const std::string& s,
                          const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool rk_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string rk_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double rk_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t rk_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& rk_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}
static std::string rk_t_elem(const Value& v, const char* k,
                             size_t i) {
    const Value& e = rk_t_at(v, k, i);
    return e.is_string() ? e.as_string() : std::string();
}

// Request log + warnings (reset by rk_t_ctx()).
static std::vector<std::string> rk_seen;
static std::vector<std::string> rk_warnings;
static int rk_t_mode = 0;  // 1: no search creds, 2: bad endpoint
static int rk_t_retry_posts = 0;
static bool rk_t_seen(const std::string& sub) {
    for (const auto& u : rk_seen)
        if (rk_t_contains(u, sub)) return true;
    return false;
}
static int rk_t_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : rk_seen)
        if (rk_t_contains(u, sub)) ++n;
    return n;
}

static ExtractContext rk_t_ctx(
    const Value& params = Value::object({}), int mode = 0) {
    rk_seen.clear();
    rk_warnings.clear();
    rk_t_mode = mode;
    rk_t_retry_posts = 0;
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k +
                 "=" + v;
        std::string log = u;
        if (req.data) log += " BODY:" + *req.data;
        auto auth = req.headers.find("authorization");
        if (auth != req.headers.end())
            log += " AUTH:" + auth->second;
        rk_seen.push_back(log);
        auto mk = [&](const char* c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) {
            return rk_t_contains(u, sub);
        };
        const std::string body = req.data.value_or("");

        // --- m3u8 manifests ---
        if (has(".m3u8") && !has("missing.m3u8"))
            return mk(
                "#EXTM3U\n#EXT-X-TARGETDURATION:10\n"
                "#EXTINF:10,\nseg1.ts\n#EXT-X-ENDLIST\n");

        // --- Rokfin post/stream metadata ---
        if (has("/api/v2/public/post/57548"))
            return mk(R"J({"title":"Mitt Romney's Crazy Solution","url":"https://cdn.example.com/v57548.mp4","thumbnail":"https://img.example.com/t57548.jpg","description":"desc 57548","likeCount":42,"dislikeCount":3,"premiumPlan":false,"premium":true,"postedAtMilli":1634998029000,"content":{"duration":213},"createdBy":{"username":"TheJimmyDoreShow","name":"Jimmy Dore","id":65429},"tags":[{"title":"FreeThinkingMedia^"},{"title":""},{"title":5},{}]})J");
        if (has("/api/v2/public/post/223"))
            return mk(R"J({"title":"","url":"","thumbnail":"","createdBy":{},"creator":{"username":"RonPlacone","name":"Ron Placone","id":10},"creationDateTime":"2019-04-12T00:00:00Z","content":{"contentTitle":"fallback title","contentUrl":"https://cdn.example.com/v223.m3u8","thumbnailUrl1":"https://img.example.com/t223.jpg","contentDescription":"fallback desc","duration":"12.5"}})J");
        if (has("/api/v2/public/stream/10543"))
            return mk(R"J({"title":"Was Live Show","url":"fake.m3u8","timelineUrl":"https://img.example.com/abc123/storyboard.vtt","scheduledAt":"2021-11-02T00:00:00Z","stoppedAt":"2021-11-02T01:00:00Z","premium":true,"createdBy":{"username":"TLAVagabond","name":"TLAVagabond","id":53856},"tags":[{"title":"FreeThinkingMedia^"}]})J");
        if (has("/api/v2/public/stream/999"))
            return mk(R"J({"title":"Live Now","url":"https://cdn.example.com/live999.m3u8","postedAtMilli":1700000000000,"createdBy":{"username":"livechan","name":"Live Chan","id":9}})J");
        if (has("/api/v2/public/post/126703"))
            return mk(R"J({"title":"Premium Post","premiumPlan":{},"premium":true,"postedAtMilli":1678213357000,"content":{"duration":3100},"createdBy":{"username":"jaydyer","name":"Jay Dyer","id":186881}})J");
        if (has("/api/v2/public/stream/31332"))
            return mk(R"J({"title":"Scheduled Show","scheduledAt":"2030-01-02T03:04:05Z","premium":false,"createdBy":{"username":"futurechan","name":"Future Chan","id":31}})J");
        if (has("/api/v2/public/post/555")) return mk("{}");
        if (has("/api/v2/public/post/777"))
            return mk(R"J({"title":"Broken Manifest","url":"https://cdn.example.com/missing.m3u8"})J");
        if (has("/api/v2/public/post/778"))
            return mk(R"J({"title":"Timeline Fallback","url":"fake.m3u8","timelineUrl":"notaurl","content":{"timelineUrl":"https://img.example.com/xyz789/storyboard.vtt"}})J");
        // post/404 deliberately unserved (fatal metadata fetch).

        // --- comments for post/57548 (totalPages=1, last=false:
        // upstream stop test fetches pages 0,1,2) ---
        if (has("comment?postId=57548&page=0&size=50"))
            return mk(R"J({"content":[{"comment":"first","name":"Alice","commentId":101,"userId":201,"numLikes":7,"numDislikes":1,"postedAt":"2021-10-23T00:00:00Z"},{}],"totalPages":1,"last":false})J");
        if (has("comment?postId=57548&page=1&size=50"))
            return mk(R"J({"content":[{"comment":"second","name":"Bob","commentId":102,"userId":202,"numLikes":0,"numDislikes":0,"postedAt":"2021-10-24T00:00:00Z"}],"totalPages":1,"last":false})J");
        if (has("comment?postId=57548&page=2&size=50"))
            return mk(R"J({"content":[{"comment":"third","name":"Carol","commentId":103,"userId":203}],"totalPages":1,"last":false})J");

        // --- stack ---
        if (has("/api/v2/public/stack/271"))
            return mk(R"J({"content":[{"mediaType":"video","id":11,"content":{"contentTitle":"Video One"}},{"mediaType":"audio","id":"12"},{"mediaType":"stream","mediaId":13,"id":999},{"mediaType":"dead_stream","mediaId":14},{"mediaType":"stack","mediaId":42,"content":{"contentTitle":"Nested Stack"}},{"mediaType":"unknown","id":15},{"mediaType":"video","id":0},{"mediaType":"stream"},"junk"]})J");

        // --- channel info ---
        if (has("/api/v2/public/user/TheConvoCouch") &&
            !has("/posts") && !has("/top"))
            return mk(R"J({"id":12071,"description":"couch desc"})J");
        if (has("/api/v2/public/user/Paged") && !has("/posts"))
            return mk(R"J({"id":7,"description":"paged desc"})J");
        if (has("/api/v2/public/user/NoId")) return mk("{}");

        // --- channel entries: default tab (posts) ---
        if (has("/user/TheConvoCouch/posts?page=0&size=50"))
            return mk(R"J({"content":[{"mediaType":"video","id":21},{"mediaType":"stream","mediaId":22}],"totalPages":0,"last":false})J");
        if (has("/user/TheConvoCouch/posts?page=1&size=50"))
            return mk(R"J({"content":[{"mediaType":"audio","id":23}],"last":true})J");
        // Paged: totalPages=1, last=false, empty middle page (the
        // channel loop does not stop on empty content upstream).
        if (has("/user/Paged/posts?page=0&size=50"))
            return mk(R"J({"content":[{"mediaType":"video","id":31}],"totalPages":1,"last":false})J");
        if (has("/user/Paged/posts?page=1&size=50"))
            return mk(R"J({"content":[],"totalPages":1,"last":false})J");
        if (has("/user/Paged/posts?page=2&size=50"))
            return mk(R"J({"content":[{"mediaType":"video","id":32}],"totalPages":1,"last":false})J");

        // --- channel entries: videos tab ---
        if (has("/post/search/video?page=0&size=50&creator=12071"))
            return mk(R"J({"content":[{"mediaType":"video","id":24,"content":{"contentTitle":"Tab Video"}}],"last":true})J");

        // --- search credential scrape ---
        if (u == "https://rokfin.com/discover") {
            if (rk_t_mode == 1)
                return mk("<html><body>no scripts</body></html>");
            return mk(
                "<html><head>"
                "<script src=\"/other.js\"></script>"
                "<script src=\"/static/js/main.aaa.js\"></script>"
                "<script src=\"/static/js/vendor.bbb.js\"></script>"
                "</head></html>");
        }
        if (u == "https://rokfin.com/static/js/main.aaa.js")
            return mk(
                "window.__ENV__={REACT_APP_SEARCH_KEY: "
                "\"fake-fixture-key\"};");
        if (u == "https://rokfin.com/static/js/vendor.bbb.js")
            return mk(rk_t_mode == 2
                          ? "x={REACT_APP_ENDPOINT_BASE:\"notaurl\"};"
                          : "x={REACT_APP_ENDPOINT_BASE: "
                            "\"https://search.example.com\"};");

        // --- search API ---
        if (has("search.example.com/api/as/v1/engines/"
                "rokfin-search/search.json")) {
            if (rk_t_contains(body, "retryme") &&
                ++rk_t_retry_posts == 1)
                return mk("{}");  // falsy: refresh + retry
            if (rk_t_contains(body, "\"current\": 2"))
                return mk(R"J({"results":[],"meta":{"page":{"total_pages":2}}})J");
            return mk(R"J({"results":[{"content_type":{"raw":"video"},"id":{"raw":11}},{"content_type":{"raw":"audio"},"id":{"raw":12}},{"content_type":{"raw":"stream"},"content_id":{"raw":13}},{"content_type":{"raw":"dead_stream"},"content_id":{"raw":14}},{"content_type":{"raw":"stack"},"content_id":{"raw":15}},{"content_type":{"raw":"unknown"},"id":{"raw":16}},{"content_type":{"raw":"video"},"id":{"raw":0}},{"content_type":{"raw":"video"}},"junk"],"meta":{"page":{"total_pages":2}}})J");
        }

        return std::nullopt;
    };
    return make_context(fetch, params,
                        [](const std::string& w) {
                            rk_warnings.push_back(w);
                        });
}

static std::vector<std::shared_ptr<InfoExtractor>>
rk_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_rokfin_extractors(out);
    return out;
}
static std::string rk_t_dispatch(const std::string& url) {
    for (auto& ie : rk_t_extractors())
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static Value rk_t_extract_with(
    std::vector<std::shared_ptr<InfoExtractor>>& ies,
    const std::string& url, ExtractContext& ctx) {
    for (auto& ie : ies)
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    throw UnsupportedError(url);
}
static Value rk_t_extract(const std::string& url,
                          ExtractContext& ctx) {
    auto ies = rk_t_extractors();
    return rk_t_extract_with(ies, url, ctx);
}
template <typename F>
static std::string rk_t_error(F&& f) {
    try {
        f();
    } catch (const ExtractorError& e) {
        return e.msg();
    }
    return "";
}

static void test_rokfin_dispatch() {
    // Registration order is the load-bearing defensive invariant.
    auto ies = rk_t_extractors();
    CHECK_EQ(ies.size(), size_t(4));
    CHECK_EQ(ies[0]->ie_key(), std::string("Rokfin"));
    CHECK_EQ(ies[1]->ie_key(), std::string("RokfinStack"));
    CHECK_EQ(ies[2]->ie_key(), std::string("RokfinChannel"));
    CHECK_EQ(ies[3]->ie_key(), std::string("RokfinSearch"));

    CHECK_EQ(rk_t_dispatch("https://www.rokfin.com/post/57548/Slug"),
             std::string("Rokfin"));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/stream/10543"),
             std::string("Rokfin"));
    CHECK_EQ(rk_t_dispatch("https://www.rokfin.com/stack/271/Slug"),
             std::string("RokfinStack"));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/TheConvoCouch"),
             std::string("RokfinChannel"));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/TheConvoCouch/"),
             std::string("RokfinChannel"));
    CHECK_EQ(rk_t_dispatch("rkfnsearch:zelenko"),
             std::string("RokfinSearch"));
    CHECK_EQ(rk_t_dispatch("rkfnsearch5:\"zelenko\""),
             std::string("RokfinSearch"));
    CHECK_EQ(rk_t_dispatch("rkfnsearchall:zelenko"),
             std::string("RokfinSearch"));

    // Reserved channel ids are excluded exactly (prefix trie).
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/feed"), std::string(""));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/feed/"),
             std::string(""));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/discover"),
             std::string(""));
    CHECK_EQ(rk_t_dispatch("https://www.rokfin.com/channels/"),
             std::string(""));
    // Near-reserved ids are channels, as upstream.
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/feedx"),
             std::string("RokfinChannel"));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/fee"),
             std::string("RokfinChannel"));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/feeds"),
             std::string("RokfinChannel"));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/discove"),
             std::string("RokfinChannel"));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/discoverx"),
             std::string("RokfinChannel"));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/channe"),
             std::string("RokfinChannel"));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/channelsx"),
             std::string("RokfinChannel"));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/f"),
             std::string("RokfinChannel"));
    // Single-segment post/stack roots are channels upstream too.
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/post"),
             std::string("RokfinChannel"));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/stack"),
             std::string("RokfinChannel"));
    // Non-matches.
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/post/abc"),
             std::string(""));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/a/b"),
             std::string(""));
    CHECK_EQ(rk_t_dispatch("https://rokfin.com/"), std::string(""));
    CHECK_EQ(rk_t_dispatch("rkfnsearch0:zelenko"), std::string(""));
}

static void test_rokfin_post() {
    auto ctx = rk_t_ctx();
    Value v = rk_t_extract(
        "https://www.rokfin.com/post/57548/Slug", ctx);
    CHECK_EQ(rk_t_str(v, "id"), std::string("post/57548"));
    CHECK_EQ(rk_t_arr(v, "formats"), size_t(1));
    CHECK_EQ(rk_t_str(rk_t_at(v, "formats", 0), "url"),
             std::string("https://cdn.example.com/v57548.mp4"));
    CHECK(rk_t_has(v, "subtitles"));
    CHECK_EQ(rk_t_str(v, "title"),
             std::string("Mitt Romney's Crazy Solution"));
    CHECK_NEAR(rk_t_num(v, "duration"), 213.0, 1e-9);
    CHECK_EQ(rk_t_str(v, "thumbnail"),
             std::string("https://img.example.com/t57548.jpg"));
    CHECK_EQ(rk_t_str(v, "description"), std::string("desc 57548"));
    CHECK_EQ(rk_t_num(v, "like_count"), 42.0);
    CHECK_EQ(rk_t_num(v, "dislike_count"), 3.0);
    CHECK_EQ(rk_t_str(v, "channel"), std::string("Jimmy Dore"));
    CHECK_EQ(rk_t_str(v, "channel_id"), std::string("65429"));
    CHECK_EQ(rk_t_str(v, "channel_url"),
             std::string("https://rokfin.com/TheJimmyDoreShow"));
    CHECK_NEAR(rk_t_num(v, "timestamp"), 1634998029.0, 1e-9);
    CHECK(!rk_t_has(v, "release_timestamp"));
    // tags: '' and numeric titles kept, missing title dropped.
    CHECK_EQ(rk_t_arr(v, "tags"), size_t(3));
    CHECK_EQ(rk_t_elem(v, "tags", 0),
             std::string("FreeThinkingMedia^"));
    CHECK_EQ(rk_t_elem(v, "tags", 1), std::string(""));
    CHECK_EQ(rk_t_elem(v, "tags", 2), std::string("5"));
    CHECK_EQ(rk_t_str(v, "live_status"), std::string("not_live"));
    // premiumPlan=false does not fall through to premium=true.
    CHECK_EQ(rk_t_str(v, "availability"), std::string("public"));
    // No comments without getcomments.
    CHECK(!rk_t_has(v, "comments"));
    CHECK(!rk_t_seen("comment?postId="));
    CHECK(rk_t_seen("/api/v2/public/post/57548"));
}

static void test_rokfin_post_fallbacks() {
    auto ctx = rk_t_ctx();
    Value v = rk_t_extract("https://rokfin.com/post/223/Slug", ctx);
    CHECK_EQ(rk_t_str(v, "id"), std::string("post/223"));
    // url='' falls through (expected_type=url_or_none) to
    // content.contentUrl, an m3u8 expanded via the manifest.
    CHECK_EQ(rk_t_arr(v, "formats"), size_t(1));
    CHECK_EQ(rk_t_str(rk_t_at(v, "formats", 0), "url"),
             std::string("https://cdn.example.com/v223.m3u8"));
    CHECK(rk_t_seen("v223.m3u8"));
    // title='' is kept, no fallthrough to contentTitle.
    CHECK(rk_t_has(v, "title"));
    CHECK_EQ(rk_t_str(v, "title"), std::string(""));
    // thumbnail='' likewise blocks content.thumbnailUrl1.
    CHECK(!rk_t_has(v, "thumbnail"));
    CHECK_EQ(rk_t_str(v, "description"),
             std::string("fallback desc"));
    CHECK_NEAR(rk_t_num(v, "duration"), 12.5, 1e-9);
    // createdBy={} falls through to creator.
    CHECK_EQ(rk_t_str(v, "channel"), std::string("Ron Placone"));
    CHECK_EQ(rk_t_str(v, "channel_id"), std::string("10"));
    CHECK_EQ(rk_t_str(v, "channel_url"),
             std::string("https://rokfin.com/RonPlacone"));
    // creationDateTime when postedAtMilli is absent.
    CHECK_NEAR(rk_t_num(v, "timestamp"), 1555027200.0, 1e-9);
    CHECK(!rk_t_has(v, "tags"));
    CHECK(!rk_t_has(v, "like_count"));
    CHECK_EQ(rk_t_str(v, "availability"), std::string("public"));
}

static void test_rokfin_stream_states() {
    // was_live + fake.m3u8 -> storyboard-derived manifest URL.
    auto ctx = rk_t_ctx();
    Value v = rk_t_extract("https://www.rokfin.com/stream/10543/S",
                           ctx);
    CHECK_EQ(rk_t_str(v, "live_status"), std::string("was_live"));
    CHECK(rk_t_seen("https://stream.v.rokfin.com/abc123.m3u8"));
    CHECK_EQ(rk_t_arr(v, "formats"), size_t(1));
    CHECK_NEAR(rk_t_num(v, "timestamp"), 1635811200.0, 1e-9);
    CHECK_NEAR(rk_t_num(v, "release_timestamp"), 1635811200.0, 1e-9);
    CHECK_EQ(rk_t_str(v, "availability"),
             std::string("premium_only"));

    // is_live: stream with no stoppedAt/scheduledAt.
    auto ctx2 = rk_t_ctx();
    Value live =
        rk_t_extract("https://rokfin.com/stream/999", ctx2);
    CHECK_EQ(rk_t_str(live, "live_status"), std::string("is_live"));
    CHECK_NEAR(rk_t_num(live, "timestamp"), 1700000000.0, 1e-9);
    CHECK_NEAR(rk_t_num(live, "release_timestamp"), 1700000000.0,
               1e-9);
    CHECK_EQ(rk_t_arr(live, "formats"), size_t(1));

    // Timeline fallback via content.timelineUrl.
    auto ctx3 = rk_t_ctx();
    Value tl = rk_t_extract("https://rokfin.com/post/778", ctx3);
    CHECK(rk_t_seen("https://stream.v.rokfin.com/xyz789.m3u8"));
    CHECK_EQ(rk_t_arr(tl, "formats"), size_t(1));

    // Broken m3u8 manifest: fatal=False, empty formats, no error
    // (not premium, not scheduled).
    auto ctx4 = rk_t_ctx();
    Value broken = rk_t_extract("https://rokfin.com/post/777", ctx4);
    CHECK_EQ(rk_t_arr(broken, "formats"), size_t(0));
    CHECK_EQ(rk_t_str(broken, "title"),
             std::string("Broken Manifest"));

    // Sparse metadata.
    auto ctx5 = rk_t_ctx();
    Value sparse = rk_t_extract("https://rokfin.com/post/555", ctx5);
    CHECK_EQ(rk_t_str(sparse, "id"), std::string("post/555"));
    CHECK_EQ(rk_t_arr(sparse, "formats"), size_t(0));
    CHECK(!rk_t_has(sparse, "title"));
    CHECK(!rk_t_has(sparse, "timestamp"));
    CHECK(!rk_t_has(sparse, "tags"));
    CHECK_EQ(rk_t_str(sparse, "live_status"),
             std::string("not_live"));
    CHECK_EQ(rk_t_str(sparse, "availability"),
             std::string("public"));

    // Unserved metadata is fatal.
    auto ctx6 = rk_t_ctx();
    CHECK_THROWS(rk_t_extract("https://rokfin.com/post/404", ctx6));
}

static void test_rokfin_premium_and_scheduled() {
    // Premium, no formats: login-required error (premiumPlan={}
    // falls through to premium=true).
    auto ctx = rk_t_ctx();
    std::string err = rk_t_error([&] {
        rk_t_extract("https://rokfin.com/post/126703/Slug", ctx);
    });
    CHECK_EQ(err, std::string("This video is only available to "
                              "premium users"));

    // ignore_no_formats_error suppresses it with a warning.
    auto ctx2 = rk_t_ctx(Value::object(
        {{"ignore_no_formats_error", Value(true)}}));
    Value v = rk_t_extract("https://rokfin.com/post/126703/Slug",
                           ctx2);
    CHECK_EQ(rk_t_arr(v, "formats"), size_t(0));
    CHECK_EQ(rk_t_str(v, "availability"),
             std::string("premium_only"));
    CHECK_EQ(rk_warnings.size(), size_t(1));

    // Scheduled stream, no formats: offline error (UTC text).
    auto ctx3 = rk_t_ctx();
    std::string err3 = rk_t_error([&] {
        rk_t_extract("https://rokfin.com/stream/31332/Slug", ctx3);
    });
    CHECK_EQ(err3, std::string("Stream is offline; scheduled for "
                               "2030-01-02 03:04:05"));

    // wait_for_video suppresses it; is_upcoming + release fields.
    auto ctx4 =
        rk_t_ctx(Value::object({{"wait_for_video", Value(true)}}));
    Value s = rk_t_extract("https://rokfin.com/stream/31332/Slug",
                           ctx4);
    CHECK_EQ(rk_t_str(s, "live_status"), std::string("is_upcoming"));
    CHECK_NEAR(rk_t_num(s, "timestamp"), 1893553445.0, 1e-9);
    CHECK_NEAR(rk_t_num(s, "release_timestamp"), 1893553445.0, 1e-9);
    CHECK_EQ(rk_warnings.size(), size_t(1));
}

static void test_rokfin_comments() {
    auto ctx = rk_t_ctx(
        Value::object({{"getcomments", Value(true)}}));
    Value v = rk_t_extract("https://rokfin.com/post/57548", ctx);
    // totalPages=1/last=false: pages 0,1,2 fetched, page 3 not.
    CHECK_EQ(rk_t_arr(v, "comments"), size_t(4));
    CHECK_EQ(rk_t_num(v, "comment_count"), 4.0);
    CHECK(rk_t_seen("comment?postId=57548&page=2&size=50"));
    CHECK(!rk_t_seen("comment?postId=57548&page=3"));
    const Value& c0 = rk_t_at(v, "comments", 0);
    CHECK_EQ(rk_t_str(c0, "text"), std::string("first"));
    CHECK_EQ(rk_t_str(c0, "author"), std::string("Alice"));
    CHECK_EQ(rk_t_num(c0, "id"), 101.0);
    CHECK_EQ(rk_t_num(c0, "author_id"), 201.0);
    CHECK_EQ(rk_t_str(c0, "parent"), std::string("root"));
    CHECK_EQ(rk_t_num(c0, "like_count"), 7.0);
    CHECK_EQ(rk_t_num(c0, "dislike_count"), 1.0);
    CHECK_NEAR(rk_t_num(c0, "timestamp"), 1634947200.0, 1e-9);
    // Sparse comment: only parent survives null-dropping.
    const Value& c1 = rk_t_at(v, "comments", 1);
    CHECK_EQ(rk_t_str(c1, "parent"), std::string("root"));
    CHECK(!rk_t_has(c1, "text"));
    CHECK(!rk_t_has(c1, "id"));
    CHECK_EQ(rk_t_str(rk_t_at(v, "comments", 3), "text"),
             std::string("third"));

    // Streams never fetch comments, even with getcomments.
    auto ctx2 = rk_t_ctx(
        Value::object({{"getcomments", Value(true)}}));
    Value live = rk_t_extract("https://rokfin.com/stream/999", ctx2);
    CHECK(!rk_t_has(live, "comments"));
    CHECK(!rk_t_seen("comment?postId="));
}

static void test_rokfin_stack() {
    auto ctx = rk_t_ctx();
    Value v = rk_t_extract(
        "https://www.rokfin.com/stack/271/Slug", ctx);
    CHECK_EQ(rk_t_str(v, "_type"), std::string("playlist"));
    CHECK_EQ(rk_t_str(v, "id"), std::string("271"));
    CHECK_EQ(rk_t_arr(v, "entries"), size_t(5));
    const char* urls[] = {"https://rokfin.com/post/11",
                          "https://rokfin.com/post/12",
                          "https://rokfin.com/stream/13",
                          "https://rokfin.com/stream/14",
                          "https://rokfin.com/stack/42"};
    const char* ids[] = {"post/11", "post/12", "stream/13",
                         "stream/14", "stack/42"};
    for (size_t i = 0; i < 5; ++i) {
        const Value& e = rk_t_at(v, "entries", i);
        CHECK_EQ(rk_t_str(e, "_type"), std::string("url"));
        CHECK_EQ(rk_t_str(e, "url"), std::string(urls[i]));
        CHECK_EQ(rk_t_str(e, "id"), std::string(ids[i]));
        CHECK(!rk_t_has(e, "ie_key"));
    }
    CHECK_EQ(rk_t_str(rk_t_at(v, "entries", 0), "title"),
             std::string("Video One"));
    CHECK(!rk_t_has(rk_t_at(v, "entries", 1), "title"));
    CHECK_EQ(rk_t_str(rk_t_at(v, "entries", 4), "title"),
             std::string("Nested Stack"));
    CHECK(rk_t_seen("/api/v2/public/stack/271"));
}

static void test_rokfin_channel() {
    auto ctx = rk_t_ctx();
    Value v = rk_t_extract("https://rokfin.com/TheConvoCouch", ctx);
    CHECK_EQ(rk_t_str(v, "_type"), std::string("playlist"));
    CHECK_EQ(rk_t_str(v, "id"), std::string("12071-new"));
    CHECK_EQ(rk_t_str(v, "title"),
             std::string("TheConvoCouch - New"));
    CHECK_EQ(rk_t_str(v, "description"), std::string("couch desc"));
    // totalPages=0 (-> None) + last=false continues to page 1;
    // last=true stops there.
    CHECK_EQ(rk_t_arr(v, "entries"), size_t(3));
    CHECK_EQ(rk_t_str(rk_t_at(v, "entries", 0), "url"),
             std::string("https://rokfin.com/post/21"));
    CHECK_EQ(rk_t_str(rk_t_at(v, "entries", 1), "url"),
             std::string("https://rokfin.com/stream/22"));
    CHECK_EQ(rk_t_str(rk_t_at(v, "entries", 2), "url"),
             std::string("https://rokfin.com/post/23"));
    CHECK(rk_t_seen("/user/TheConvoCouch/posts?page=0&size=50"));
    CHECK(rk_t_seen("/user/TheConvoCouch/posts?page=1&size=50"));
    CHECK(!rk_t_seen("/user/TheConvoCouch/posts?page=2"));

    // Pagination off-by-one + empty middle page does not stop
    // the channel loop.
    auto ctx2 = rk_t_ctx();
    Value p = rk_t_extract("https://rokfin.com/Paged", ctx2);
    CHECK_EQ(rk_t_str(p, "id"), std::string("7-new"));
    CHECK_EQ(rk_t_arr(p, "entries"), size_t(2));
    CHECK(rk_t_seen("/user/Paged/posts?page=2&size=50"));
    CHECK(!rk_t_seen("/user/Paged/posts?page=3"));

    // videos tab via extractor-args (value lowercased upstream).
    Value params = Value::object({{"extractor_args", Value::object(
        {{"rokfinchannel", Value::object(
            {{"tab", Value::array({Value("VIDEOS")})}})}})}});
    auto ctx3 = rk_t_ctx(params);
    Value t = rk_t_extract("https://rokfin.com/TheConvoCouch", ctx3);
    CHECK_EQ(rk_t_str(t, "id"), std::string("12071-videos"));
    CHECK_EQ(rk_t_str(t, "title"),
             std::string("TheConvoCouch - Videos"));
    CHECK_EQ(rk_t_arr(t, "entries"), size_t(1));
    CHECK_EQ(rk_t_str(rk_t_at(t, "entries", 0), "title"),
             std::string("Tab Video"));
    CHECK(rk_t_seen(
        "/post/search/video?page=0&size=50&creator=12071"));

    // Invalid tab: error before any fetch.
    Value bad = Value::object({{"extractor_args", Value::object(
        {{"rokfinchannel", Value::object(
            {{"tab", Value::array({Value("bogus")})}})}})}});
    auto ctx4 = rk_t_ctx(bad);
    std::string err = rk_t_error([&] {
        rk_t_extract("https://rokfin.com/TheConvoCouch", ctx4);
    });
    CHECK_EQ(err, std::string("Invalid extractor-arg \"tab\". "
                              "Must be one of new, top, videos, "
                              "podcasts, streams, stacks"));
    CHECK(rk_seen.empty());

    // Two tabs: also invalid.
    Value two = Value::object({{"extractor_args", Value::object(
        {{"rokfinchannel", Value::object(
            {{"tab", Value::array({Value("new"),
                                   Value("top")})}})}})}});
    auto ctx5 = rk_t_ctx(two);
    CHECK_THROWS(
        rk_t_extract("https://rokfin.com/TheConvoCouch", ctx5));
    CHECK(rk_seen.empty());

    // Channel response without id.
    auto ctx6 = rk_t_ctx();
    CHECK_THROWS(rk_t_extract("https://rokfin.com/NoId", ctx6));
    CHECK(!rk_t_seen("/posts"));
}

static void test_rokfin_search() {
    auto ctx = rk_t_ctx();
    Value v = rk_t_extract("rkfnsearchall:\"zelenko\"", ctx);
    CHECK_EQ(rk_t_str(v, "_type"), std::string("playlist"));
    CHECK_EQ(rk_t_str(v, "id"), std::string("\"zelenko\""));
    CHECK_EQ(rk_t_str(v, "title"), std::string("\"zelenko\""));
    CHECK_EQ(rk_t_arr(v, "entries"), size_t(5));
    const char* urls[] = {"https://rokfin.com/post/11",
                          "https://rokfin.com/post/12",
                          "https://rokfin.com/stream/13",
                          "https://rokfin.com/stream/14",
                          "https://rokfin.com/stack/15"};
    for (size_t i = 0; i < 5; ++i) {
        const Value& e = rk_t_at(v, "entries", i);
        CHECK_EQ(rk_t_str(e, "url"), std::string(urls[i]));
        CHECK(!rk_t_has(e, "id"));
        CHECK(!rk_t_has(e, "ie_key"));
    }
    // Credential scrape: discover + both static JS files, in
    // order, accumulating SEARCH_KEY then ENDPOINT_BASE.
    CHECK_EQ(rk_t_seen_count("https://rokfin.com/discover"), 1);
    CHECK(rk_t_seen("https://rokfin.com/static/js/main.aaa.js"));
    CHECK(rk_t_seen("https://rokfin.com/static/js/vendor.bbb.js"));
    // Search POSTs: page 1 + empty page 2, bearer header, JSON body.
    CHECK_EQ(rk_t_seen_count("rokfin-search/search.json"), 2);
    CHECK(rk_t_seen("AUTH:Bearer fake-fixture-key"));
    CHECK(rk_t_seen("BODY:{\"query\": \"\\\"zelenko\\\"\", "
                    "\"page\": {\"size\": 100, \"current\": 1}}"));
    CHECK(rk_t_seen("\"current\": 2"));

    // Limit stops inside page 1: no page-2 request.
    auto ctx2 = rk_t_ctx();
    Value lim = rk_t_extract("rkfnsearch2:foo", ctx2);
    CHECK_EQ(rk_t_arr(lim, "entries"), size_t(2));
    CHECK_EQ(rk_t_seen_count("rokfin-search/search.json"), 1);
    CHECK(!rk_t_seen("\"current\": 2"));

    // Default prefix is a single result.
    auto ctx3 = rk_t_ctx();
    Value one = rk_t_extract("rkfnsearch:foo", ctx3);
    CHECK_EQ(rk_t_arr(one, "entries"), size_t(1));

    // Falsy first response: credentials refreshed, request retried.
    auto ctx4 = rk_t_ctx();
    Value retry = rk_t_extract("rkfnsearchall:retryme", ctx4);
    CHECK_EQ(rk_t_arr(retry, "entries"), size_t(5));
    CHECK_EQ(rk_t_seen_count("https://rokfin.com/discover"), 2);
    CHECK_EQ(rk_t_seen_count("rokfin-search/search.json"), 3);

    // Instance credential cache: a second search on the same
    // extractor instance does not re-scrape.
    auto ies = rk_t_extractors();
    auto ctx5 = rk_t_ctx();
    rk_t_extract_with(ies, "rkfnsearch:foo", ctx5);
    CHECK_EQ(rk_t_seen_count("https://rokfin.com/discover"), 1);
    rk_seen.clear();
    rk_t_extract_with(ies, "rkfnsearch:bar", ctx5);
    CHECK_EQ(rk_t_seen_count("https://rokfin.com/discover"), 0);
    CHECK_EQ(rk_t_seen_count("rokfin-search/search.json"), 1);

    // No credentials in the JS: scrape error.
    auto ctx6 = rk_t_ctx(Value::object({}), 1);
    std::string err = rk_t_error(
        [&] { rk_t_extract("rkfnsearch:foo", ctx6); });
    CHECK_EQ(err,
             std::string("Unable to extract access credentials"));

    // ENDPOINT_BASE that url_or_none rejects.
    auto ctx7 = rk_t_ctx(Value::object({}), 2);
    std::string err7 = rk_t_error(
        [&] { rk_t_extract("rkfnsearch:foo", ctx7); });
    CHECK_EQ(err7,
             std::string("Unable to extract access credentials"));
}

void run_rokfin_tests() {
    test_rokfin_dispatch();
    test_rokfin_post();
    test_rokfin_post_fallbacks();
    test_rokfin_stream_states();
    test_rokfin_premium_and_scheduled();
    test_rokfin_comments();
    test_rokfin_stack();
    test_rokfin_channel();
    test_rokfin_search();
}


int main() {
    run_rtlnl_tests();
    run_fourtube_tests();
    run_linkedin_tests();
    run_mxplayer_tests();
    run_rokfin_tests();
    return test_finish("batch1_rtlnl_fourtube_linkedin_mxplayer_rokfin");
}
