// Tests for name-based batch 5 extractors. Canned fixtures only.
// DRAFT tests for batch5 part A: douyutv.py + francetv.py +
// mediaset.py + onet.py (OnetChannel/OnetPl only). Canned
// fixtures only; no real site is contacted. Fixtures/expected
// values mirror batch5_draft_a_oracle.py.
//
// Coordinator: paste into the batch5 test file as a
// self-contained section (all names a_-prefixed to avoid
// collisions with other parts) and call test_batch5_a() from
// main(). Registration order is NOT load-bearing for these
// eight classes (pairwise disjoint; see batch5_draft_a.cpp
// header), and the dispatch checks pin the registration
// set/order and the disjointness.
// Include list (already included below for standalone use;
// duplicate includes are harmless when concatenated):
//   <functional> <memory> <string> <vector>
//   "extractor_base.hpp" "test_common.hpp" "utils_errors.hpp"
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH5_A_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch5_draft_a.cpp batch5_draft_a_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch5_a
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch5_draft_a.cpp (coordinator: group header).
void register_batch5_a_extractors(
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
static bool a_t_bool(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_bool() && p->as_bool();
}
static size_t a_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& a_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log ("url|vid=..|data=..|q:k=v,..|h:k=v,..") +
// warnings + screen messages (reset by a_t_ctx()).
static std::vector<std::string> a_seen;
static std::vector<std::string> a_warnings;
static std::vector<std::string> a_screen;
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

// Canned Douyu sign function (upstream scrapes the real one;
// CryptoJS.MD5 is injected natively by the port).
static const char* kASignFunc =
    "function ub98484234(a,b,c){return \"v=1&sign=\"+"
    "CryptoJS.MD5(a+b+c).toString()+\"&did=\"+b;}";

static ExtractContext a_t_ctx(
    const Value& params = Value::object({})) {
    a_seen.clear();
    a_warnings.clear();
    a_screen.clear();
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
        if (has("_sampleaes/abc123_fp_playlist.m3u8") ||
            has("//abc123_no_playlist.m3u8") ||
            has("cdn.example.com/onet/master.m3u8"))
            return mk(kAMasterM3u8);

        // --- douyu ---
        if (u == "https://www.douyu.com/pigff")
            return mk(
                "<script>$ROOM.room_id = 24422; "
                "$ROOM.show_status = 1; \"videoLoop\": 0;</script>"
                "<script>" +
                std::string(kASignFunc) + "</script>");
        if (u == "https://www.douyu.com/offline")
            return mk(
                "<script>$ROOM.room_id = 111; "
                "$ROOM.show_status = 2;</script>");
        if (u == "https://www.douyu.com/looping")
            return mk(
                "<script>$ROOM.room_id = 222; "
                "\"videoLoop\": 1;</script>");
        if (u == "https://www.douyu.com/nosign")
            return mk(
                "<script>$ROOM.room_id = 999; "
                "$ROOM.show_status = 1;</script>");
        if (has("douyutv.com/api/v1/room/24422"))
            return mk(
                "{\"data\":{\"show_status\":\"1\",\"url\":\"/pigff\","
                "\"room_name\":\"Title &amp; Co\","
                "\"show_details\":\"Desc\",\"nickname\":\"pigff\","
                "\"room_src\":\"https://img.example.com/r.png\"}}");
        if (has("douyutv.com/api/v1/room/"))
            return std::nullopt;  // fatal=False upstream
        if (has("douyu.com/swf_api/homeH5Enc")) {
            // JSON-escaped sign function, as the real API sends.
            std::string esc;
            for (char c : std::string(kASignFunc)) {
                if (c == '"') esc += "\\\"";
                else esc += c;
            }
            return mk("{\"data\":{\"room999\":\"" + esc + "\"}}");
        }
        if (has("douyu.com/lapi/live/getH5Play/24422")) {
            if (a_t_contains(data, "rate=2000"))
                return mk(
                    "{\"data\":{\"rate\":2000,"
                    "\"rtmp_url\":\"https://cdn.example.com/live/\","
                    "\"rtmp_live\":\"2000.m3u8\",\"multirates\":["
                    "{\"rate\":0,\"name\":\"原画\",\"bit\":4000},"
                    "{\"rate\":2000,\"name\":\"高清\",\"bit\":2000}]}}");
            return mk(
                "{\"data\":{\"rate\":0,"
                "\"rtmp_url\":\"https://cdn.example.com/live/\","
                "\"rtmp_live\":\"0.flv\",\"multirates\":["
                "{\"rate\":0,\"name\":\"原画\",\"bit\":4000},"
                "{\"rate\":2000,\"name\":\"高清\",\"bit\":2000}]}}");
        }
        if (has("douyu.com/lapi/live/getH5Play/999"))
            return mk(
                "{\"data\":{\"rate\":0,"
                "\"rtmp_url\":\"https://cdn.example.com/live/\","
                "\"rtmp_live\":\"999.flv\",\"multirates\":["
                "{\"rate\":0,\"name\":\"原画\",\"bit\":4000}]}}");
        if (u == "https://v.douyu.com/show/mPyq7oVNe5Yv1gLY")
            return mk(
                "<script>window.$DATA = {\"ROOM\":"
                "{\"point_id\":\"point123\"},\"DATA\":{\"content\":"
                "{\"title\":\"Show Title\",\"author\":\"Author\","
                "\"up_id\":\"OVAO4NVx1m7Q\",\"video_duration\":633,"
                "\"video_pic\":\"https://img.example.com/s.jpg\","
                "\"create_time\":1661850002,\"view_num\":12345},"
                "\"videoTag\":[{\"tagName\":\"美食\"},"
                "{\"tagName\":\"美食综合\"}]}};</script>"
                "<script>" +
                std::string(kASignFunc) + "</script>");
        if (has("v.douyu.com/api/stream/getStreamUrl"))
            return mk(
                "{\"data\":{\"thumb_video\":{"
                "\"super\":{\"url\":\"https://cdn.example.com/"
                "super.mp4\"},"
                "\"high\":{\"url\":\"https://cdn.example.com/"
                "high.m3u8\"},"
                "\"normal\":{\"url\":\"\"},"
                "\"unknown\":{\"url\":\"https://cdn.example.com/"
                "unknown.mp4\"}}}}");

        // --- francetv ---
        if (has("france.tv/france-2/13h15-le-dimanche/"))
            return mk(
                "<html><body><script>self.__next_f.push([1,"
                "\"a:{\\\"options\\\":{\\\"id\\\":"
                "\\\"b2cf9fd8-e971-4757-8651-848f2772df61@Catalog\\\"}}"
                "\\n\"])</script></body></html>");
        if (has("france.tv/france-4/direct.html"))
            return mk("<html><body>no data</body></html>");
        if (has("francetvinfo.fr/politique/notre-dame/"))
            return mk(
                "<iframe src=\"https://www.dailymotion.com/embed/"
                "video/x4iiko0?autoplay=1\"></iframe>"
                "<script>DM.player('player', {video: 'x7xyz12', "
                "width: 640});</script>"
                "<script src=\"https://geo.dailymotion.com/player/"
                "xabc.js\" data-video=\"x9pl345\"></script>");
        if (has("francetvinfo.fr/replay-jt/"))
            return mk(
                "<div data-cy=\"francetv-player-wrapper\" "
                "id=\"d12458ee-5062-48fe-bfdd-a30d6a01b793@Info-web\">"
                "</div>");
        if (has("franceinfo.fr/monde/"))
            return mk(
                "<script>player.load({src: \"uuid-1@FranceTV\"})"
                "</script>");
        if (has("francetvinfo.fr/culture/"))
            return mk(
                "<figure id=\"7d204c9e-a2d3-11eb-9e4c-"
                "000d3a23d482\"></figure>");
        if (has("francetvinfo.fr/sante/"))
            return mk("<html><body>nothing</body></html>");

        // --- mediaset ---
        if (has("link.theplatform.eu/s/PR1GhC/media/guid/")) {
            auto fmt = req.query.find("format");
            if (fmt != req.query.end() && fmt->second == "preview")
                return mk(
                    "{\"title\":\"Episodio 1\","
                    "\"description\":\"Meta Desc\","
                    "\"defaultThumbnailUrl\":"
                    "\"https://img.example.com/t.jpg\","
                    "\"duration\":2682000,\"pubDate\":1622413946000,"
                    "\"billingCode\":\"C5\",\"author\":\"Author\","
                    "\"categories\":[{\"label\":\"category\","
                    "\"name\":\"Fiction\"},{\"label\":\"other\","
                    "\"name\":\"Skip\"}],"
                    "\"keywords\":\"a; b,c\","
                    "\"ratings\":[{\"rating\":\"TV-PG\"}],"
                    "\"mediasetprogram$seasonNumber\":\"1\","
                    "\"mediasetprogram$episodeNumber\":1,"
                    "\"mediasetprogram$show\":\"Mr Wrong\","
                    "\"chapters\":[{\"startTime\":0,"
                    "\"endTime\":439880},{\"startTime\":439880,"
                    "\"endTime\":2682000}],"
                    "\"captions\":[{\"src\":"
                    "\"https://cdn.example.com/it.vtt\","
                    "\"lang\":\"it\",\"type\":\"text/vtt\"}]}");
            // SMIL requests (query is in the URL string).
            if (has("F111111111111111"))
                return mk(
                    "<smil xmlns=\"http://www.w3.org/2005/SMIL21/"
                    "Language\"><body><ref "
                    "src=\"https://cdn.example.com/ref\" "
                    "abstract=\"Geo blocked msg\">"
                    "<param name=\"exception\" "
                    "value=\"GeoLocationBlocked\"/>"
                    "</ref></body></smil>");
            if (has("F222222222222222"))
                return mk(
                    "<smil><body><ref "
                    "src=\"http://link.theplatform.eu/s/errorFiles/"
                    "Unavailable.mp4\" abstract=\"None of the "
                    "available releases match the specified "
                    "AssetType, ProtectionScheme, and/or Format "
                    "preferences\">"
                    "<param name=\"exception\" value=\"Expired\"/>"
                    "</ref></body></smil>");
            if (has("formats=MPEG-DASH"))
                return mk(
                    "<smil><body><video "
                    "src=\"https://vod05t-mediaset-it.akamaized.net/"
                    "content/entry.mpd?hdnea=PLACEHOLDER\"/>"
                    "</body></smil>");
            if (has("formats=M3U"))
                return mk(
                    "<smil><body><video "
                    "src=\"https://cdn.example.com/hls/_sampleaes/"
                    "abc123_fp_playlist.m3u8\"/>"
                    "</body></smil>");
            return mk(
                "<smil><body><video "
                "src=\"https://cdn.example.com/plain.mp4\" "
                "width=\"1280\" height=\"720\"/>"
                "<textstream "
                "src=\"https://cdn.example.com/it.vtt\" "
                "system-language=\"it\"/>"
                "</body></smil>");
        }
        if (has("feed.entertainment.tv.theplatform.eu/f/PR1GhC/"
                "mediaset-prod-all-programs-v2/guid/-/"))
            return mk(
                "{\"description\":\"Feed Desc\","
                "\"longDescription\":\"Long Desc\","
                "\"mediasetprogram$publishInfo\":"
                "{\"description\":\"Canale 5\",\"channel\":\"C5\"},"
                "\"thumbnails\":{\"image_other\":"
                "{\"url\":\"https://img.example.com/other.jpg\"},"
                "\"image_keyframe_poster-1\":"
                "{\"url\":\"https://img.example.com/poster.jpg\"}},"
                "\"mediasetprogram$numberOfViews\":\"999\","
                "\"programType\":\"episode\","
                "\"tvSeasonEpisodeNumber\":\"2\","
                "\"tvSeasonNumber\":\"3\","
                "\"mediasetprogram$brandTitle\":\"Feed Series\"}");
        if (has("mediasetinfinity.mediaset.it/programmi-tv/leiene/"
                "leiene_SE000000000061"))
            return mk(
                "<html><head><title>Le Iene 2022/2023 | "
                "Mediaset Infinity</title></head><body>"
                "<a href=\"/programmi-tv/leiene/leiene_"
                "SE000000000061,ST000000002763,sb100013375\">"
                "Season 2021</a>"
                "<a href=\"/programmi-tv/leiene/iservizi_"
                "SE000000000061,ST000000002763,sb100013376\">"
                "I servizi</a></body></html>");
        if (has("byCustomValue=")) {
            int n = has("range=1-25") ? 25 : 2;
            std::string out = "{\"entries\":[";
            for (int i = 0; i < n; ++i) {
                if (i) out += ",";
                out += "{\"guid\":\"F3105751030001" +
                       std::to_string(10 + i) +
                       "\",\"mediasetprogram$subBrandDescription\":"
                       "\"I servizi\"}";
            }
            return mk(out + "]}");
        }

        // --- onet ---
        if (u == "http://onet.tv/k/openerfestival")
            return mk(
                "<html><head>"
                "<meta property=\"og:title\" content=\"OG Title\">"
                "<meta property=\"og:description\" "
                "content=\"OG Desc\"></head><body>"
                "<script>var currentClip = {ckmId: 'mvp:381027.' + "
                "'1509591944', url: 'http://onet.tv/k/"
                "openerfestival/clip-one/qbpyqc'};</script>"
                "<div class=\"o_channelName\">Open'er Festival</div>"
                "<div class=\"o_channelDesc\">Channel Desc</div>"
                "<a href=\"http://onet.tv/k/openerfestival/"
                "clip-one/qbpyqc\">1</a>"
                "<a class=\"x\" href=\"https://onet100.vod.pl/k/"
                "openerfestival/clip-two/abc123\">2</a>"
                "</body></html>");
        if (has("qi.ckm.onetapi.pl")) {
            auto it = req.query.find("body[id]");
            std::string id = it == req.query.end() ? "" : it->second;
            if (id == "error.1")
                return mk("{\"error\":{\"message\":\"no such asset\"}}");
            return mk(
                "{\"result\":{\"0\":{\"formats\":{"
                "\"video\":{\"mp4\":[{\"url\":"
                "\"https://cdn.example.com/onet/video.mp4\","
                "\"audio_bitrate\":128,\"video_bitrate\":2000,"
                "\"vertical_resolution\":720,"
                "\"horizontal_resolution\":1280}]},"
                "\"audio\":{\"mp3\":[{\"url\":"
                "\"https://cdn.example.com/onet/audio.mp3\","
                "\"audio_bitrate\":64}]},"
                "\"stream\":{\"hls\":[{\"url\":"
                "\"https://cdn.example.com/onet/master.m3u8\"}]}}"
                ",\"meta\":{\"title\":\"Meta Title\","
                "\"description\":\"Meta Desc\",\"length\":123,"
                "\"addDate\":\"2016-07-05 12:26:20\"}}}}");
        }
        if (has("eurosport.onet.pl"))
            return mk(
                "<div data-params-mvp=\"1561707.1685479\"></div>");
        if (has("film.onet.pl"))
            return mk(
                "<div data-src=\"//pulsembed.eu/embed/abc\"></div>");
        if (u == "//pulsembed.eu/embed/abc")
            return mk("<div data-mvp=\"501235.965429946\"></div>");

        // SMIL/HTML5 http formats are validity-checked through
        // the fetcher (is_valid_url in the shared parsers).
        if (has("cdn.example.com") || has("akamaized.net"))
            return mk("");
        return std::nullopt;
    };
    ExtractContext ctx = make_context(fetch, params);
    ctx.warn = [](const std::string& msg) {
        a_warnings.push_back(msg);
    };
    ctx.screen = [](const std::string& msg) {
        a_screen.push_back(msg);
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

void test_batch5_a() {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_batch5_a_extractors(extractors);

    // ---- registration set/order + dispatch disjointness ----
    {
        std::vector<std::string> keys;
        for (auto& e : extractors) keys.push_back(e->ie_key());
        CHECK(keys == std::vector<std::string>({
                          "DouyuTV", "DouyuShow", "FranceTVSite",
                          "FranceTVInfo", "Mediaset", "MediasetShow",
                          "OnetChannel", "OnetPl"}));
        const std::pair<const char*, const char*> cases[] = {
            {"https://www.douyu.com/pigff", "DouyuTV"},
            {"https://www.douyu.com/topic/ydxc?rid=6560603",
             "DouyuTV"},
            {"https://v.douyu.com/show/mPyq7oVNe5Yv1gLY",
             "DouyuShow"},
            {"https://vmobile.douyu.com/show/rjNBdvnVXNzvE2yw",
             "DouyuShow"},
            {"https://www.france.tv/france-4/direct.html",
             "FranceTVSite"},
            {"https://www.francetvinfo.fr/replay-jt/france-3/"
             "soir-3/jt_3561461.html",
             "FranceTVInfo"},
            {"https://mediasetinfinity.mediaset.it/video/show/"
             "episodio-1_F310575103000102",
             "Mediaset"},
            {"mediaset:FAFU000000665924", "Mediaset"},
            {"https://mediasetinfinity.mediaset.it/programmi-tv/"
             "leiene/leiene_SE000000000061,ST000000002763,"
             "sb100013375",
             "MediasetShow"},
            {"http://onet.tv/k/openerfestival", "OnetChannel"},
            {"http://eurosport.onet.pl/zimowe/skoki/9ckrly",
             "OnetPl"},
        };
        for (const auto& [url, expected] : cases) {
            int matching = 0;
            std::string found;
            for (auto& e : extractors)
                if (e->suitable(url)) {
                    ++matching;
                    found = e->ie_key();
                }
            CHECK_EQ(matching, 1);  // pairwise disjoint
            CHECK_EQ(found, std::string(expected));
        }
        CHECK(!a_t_find(extractors, "OnetChannel")
                   ->suitable("http://onet.tv/k/openerfestival/"
                              "clip-one/qbpyqc"));
    }

    // ---- DouyuTV ----
    {
        auto ctx = a_t_ctx();
        Value info = a_t_find(extractors, "DouyuTV")
                         ->real_extract("https://www.douyu.com/pigff",
                                        ctx);
        CHECK_EQ(a_t_str(info, "id"), std::string("24422"));
        CHECK_EQ(a_t_str(info, "display_id"), std::string("pigff"));
        CHECK_EQ(a_t_str(info, "title"), std::string("Title & Co"));
        CHECK_EQ(a_t_str(info, "description"), std::string("Desc"));
        CHECK_EQ(a_t_str(info, "uploader"), std::string("pigff"));
        CHECK_EQ(a_t_str(info, "thumbnail"),
                 std::string("https://img.example.com/r.png"));
        CHECK(a_t_bool(info, "is_live"));
        CHECK_EQ(a_t_arr(info, "formats"), 2u);
        const Value& f0 = a_t_at(info, "formats", 0);
        CHECK_EQ(a_t_str(f0, "url"),
                 std::string("https://cdn.example.com/live/0.flv"));
        CHECK_EQ(a_t_str(f0, "format_id"), std::string("0"));
        CHECK_EQ(a_t_str(f0, "ext"), std::string("flv"));
        CHECK_EQ(a_t_str(f0, "protocol"), std::string("https"));
        CHECK_EQ(a_t_num(f0, "quality"), 0);
        CHECK_EQ(a_t_str(f0, "format"), std::string("原画"));
        CHECK_EQ(a_t_num(f0, "tbr"), 4000);
        const Value& f1 = a_t_at(info, "formats", 1);
        CHECK_EQ(a_t_str(f1, "ext"), std::string("mp4"));
        CHECK_EQ(a_t_str(f1, "protocol"), std::string("m3u8_native"));
        CHECK_EQ(a_t_num(f1, "quality"), -8000);  // 2000 % -10000
        // Signed form data: rate first, then v/sign/did.
        CHECK(a_t_seen_any("getH5Play/24422|vid=pigff|data=rate=0&v=1&sign="));
        CHECK(a_t_seen_any("&did="));
        CHECK(a_t_seen_any("data=rate=2000&v=1&sign="));
        // Room-info auth query (placeholder salt).
        CHECK(a_t_seen_any("api/v1/room/24422"));
        CHECK(a_t_seen_any("|q:aid=wp"));
        CHECK(a_t_seen_any("|q:auth="));
    }
    {
        auto ctx = a_t_ctx();
        bool not_live = false;
        try {
            a_t_find(extractors, "DouyuTV")
                ->real_extract("https://www.douyu.com/offline", ctx);
        } catch (const UserNotLive&) {
            not_live = true;
        }
        CHECK(not_live);
        not_live = false;
        try {
            a_t_find(extractors, "DouyuTV")
                ->real_extract("https://www.douyu.com/looping", ctx);
        } catch (const UserNotLive& e) {
            not_live = std::string(e.what()) ==
                       "The channel is auto-playing VODs";
        }
        CHECK(not_live);
    }
    {
        // Sign func from the API; room info fails (fatal=False).
        auto ctx = a_t_ctx();
        Value info = a_t_find(extractors, "DouyuTV")
                         ->real_extract("https://www.douyu.com/nosign",
                                        ctx);
        CHECK_EQ(a_t_str(info, "id"), std::string("999"));
        CHECK(!a_t_has(info, "title"));
        CHECK_EQ(a_t_arr(info, "formats"), 1u);
        CHECK(a_t_seen_any("swf_api/homeH5Enc?rids=999"));
    }

    // ---- DouyuShow ----
    {
        auto ctx = a_t_ctx();
        Value info =
            a_t_find(extractors, "DouyuShow")
                ->real_extract(
                    "https://vmobile.douyu.com/show/mPyq7oVNe5Yv1gLY",
                    ctx);
        CHECK_EQ(a_t_str(info, "id"),
                 std::string("mPyq7oVNe5Yv1gLY"));
        CHECK_EQ(a_t_str(info, "title"), std::string("Show Title"));
        CHECK_EQ(a_t_str(info, "uploader"), std::string("Author"));
        CHECK_EQ(a_t_str(info, "uploader_id"),
                 std::string("OVAO4NVx1m7Q"));
        CHECK_EQ(a_t_num(info, "duration"), 633);
        CHECK_EQ(a_t_num(info, "timestamp"), 1661850002);
        CHECK_EQ(a_t_num(info, "view_count"), 12345);
        CHECK_EQ(a_t_arr(info, "tags"), 2u);
        CHECK_EQ(a_t_arr(info, "formats"), 3u);
        const Value& f0 = a_t_at(info, "formats", 0);
        CHECK_EQ(a_t_str(f0, "format"), std::string("原画"));
        CHECK_EQ(a_t_num(f0, "quality"), -1);
        CHECK_EQ(a_t_num(f0, "width"), 1920);
        CHECK_EQ(a_t_num(f0, "height"), 1080);
        const Value& f1 = a_t_at(info, "formats", 1);
        CHECK_EQ(a_t_str(f1, "format_id"), std::string("high"));
        CHECK_EQ(a_t_str(f1, "ext"), std::string("mp4"));
        CHECK_EQ(a_t_str(f1, "protocol"), std::string("m3u8_native"));
        const Value& f2 = a_t_at(info, "formats", 2);
        CHECK_EQ(a_t_str(f2, "format_id"), std::string("unknown"));
        CHECK(!a_t_has(f2, "format"));
        CHECK(!a_t_has(f2, "quality"));
        CHECK(!a_t_has(f2, "width"));
        // normal has no URL: login screen message (no hint).
        CHECK_EQ(a_screen.size(), 1u);
        CHECK(a_t_contains(a_screen[0], "高清"));
        CHECK(a_t_seen_any("getStreamUrl"));
        CHECK(a_t_seen_any("data=vid=mPyq7oVNe5Yv1gLY&v=1&sign="));
    }

    // ---- FranceTVSite ----
    {
        auto ctx = a_t_ctx();
        Value info =
            a_t_find(extractors, "FranceTVSite")
                ->real_extract(
                    "https://www.france.tv/france-2/"
                    "13h15-le-dimanche/140921-les-mysteres.html",
                    ctx);
        CHECK_EQ(a_t_str(info, "_type"), std::string("url"));
        CHECK_EQ(a_t_str(info, "ie_key"), std::string("FranceTV"));
        CHECK_EQ(a_t_str(info, "id"),
                 std::string("b2cf9fd8-e971-4757-8651-848f2772df61"));
        CHECK_EQ(a_t_str(info, "url"),
                 std::string("francetv:b2cf9fd8-e971-4757-8651-"
                             "848f2772df61#__youtubedl_smuggle="
                             "%7B%22hostname%22%3A+%22www.france."
                             "tv%22%7D"));
        auto ctx2 = a_t_ctx();
        CHECK_THROWS(a_t_find(extractors, "FranceTVSite")
                         ->real_extract(
                             "https://www.france.tv/france-4/"
                             "direct.html",
                             ctx2));
    }

    // ---- FranceTVInfo ----
    {
        auto ctx = a_t_ctx();
        Value info =
            a_t_find(extractors, "FranceTVInfo")
                ->real_extract(
                    "https://www.francetvinfo.fr/politique/"
                    "notre-dame/video_1520091.html",
                    ctx);
        CHECK_EQ(a_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(a_t_arr(info, "entries"), 3u);
        CHECK_EQ(a_t_str(a_t_at(info, "entries", 0), "url"),
                 std::string("https://www.dailymotion.com/embed/"
                             "video/x4iiko0"));
        CHECK_EQ(a_t_str(a_t_at(info, "entries", 0), "ie_key"),
                 std::string("Dailymotion"));
        CHECK_EQ(a_t_str(a_t_at(info, "entries", 1), "url"),
                 std::string("https://www.dailymotion.com/embed/"
                             "video/x7xyz12"));
        CHECK_EQ(a_t_str(a_t_at(info, "entries", 2), "url"),
                 std::string("https://geo.dailymotion.com/player/"
                             "xabc.html?video=x9pl345"));
    }
    {
        auto ctx = a_t_ctx();
        Value info =
            a_t_find(extractors, "FranceTVInfo")
                ->real_extract(
                    "https://www.francetvinfo.fr/replay-jt/france-3/"
                    "soir-3/jt_3561461.html",
                    ctx);
        CHECK_EQ(a_t_str(info, "id"),
                 std::string("d12458ee-5062-48fe-bfdd-a30d6a01b793"));
        CHECK(a_t_contains(a_t_str(info, "url"),
                           "francetv:d12458ee-5062-48fe-bfdd-"
                           "a30d6a01b793#__youtubedl_smuggle="));
        CHECK(a_t_contains(a_t_str(info, "url"), "www.francetvinfo.fr"));
    }
    {
        auto ctx = a_t_ctx();
        Value info = a_t_find(extractors, "FranceTVInfo")
                         ->real_extract(
                             "https://www.franceinfo.fr/monde/usa/"
                             "etats-unis_7764542.html",
                             ctx);
        CHECK_EQ(a_t_str(info, "id"), std::string("uuid-1"));
        auto ctx2 = a_t_ctx();
        Value info2 =
            a_t_find(extractors, "FranceTVInfo")
                ->real_extract(
                    "https://www.francetvinfo.fr/culture/patrimoine/"
                    "incendie_4372291.html",
                    ctx2);
        CHECK_EQ(a_t_str(info2, "id"),
                 std::string("7d204c9e-a2d3-11eb-9e4c-000d3a23d482"));
        auto ctx3 = a_t_ctx();
        CHECK_THROWS(a_t_find(extractors, "FranceTVInfo")
                         ->real_extract(
                             "https://www.francetvinfo.fr/sante/"
                             "maladie/coronavirus_4381095.html",
                             ctx3));
    }

    // ---- Mediaset ----
    {
        auto ctx = a_t_ctx();
        Value info =
            a_t_find(extractors, "Mediaset")
                ->real_extract(
                    "https://mediasetinfinity.mediaset.it/video/"
                    "mrwronglezionidamore/episodio-1_F310575103000102",
                    ctx);
        CHECK_EQ(a_t_str(info, "id"),
                 std::string("F310575103000102"));
        CHECK_EQ(a_t_str(info, "title"), std::string("Episodio 1"));
        CHECK_EQ(a_t_str(info, "episode"), std::string("Episodio 1"));
        // info.get('description') or feed description: the
        // metadata description is kept.
        CHECK_EQ(a_t_str(info, "description"),
                 std::string("Meta Desc"));
        CHECK_EQ(a_t_str(info, "uploader"), std::string("Canale 5"));
        CHECK_EQ(a_t_str(info, "uploader_id"), std::string("C5"));
        CHECK_EQ(a_t_num(info, "view_count"), 999);
        CHECK_EQ(a_t_str(info, "thumbnail"),
                 std::string("https://img.example.com/poster.jpg"));
        CHECK_EQ(a_t_num(info, "duration"), 2682);
        CHECK_EQ(a_t_num(info, "timestamp"), 1622413946);
        CHECK_EQ(a_t_str(info, "series"),
                 std::string("Feed Series"));
        CHECK_EQ(a_t_num(info, "season_number"), 3);
        CHECK_EQ(a_t_num(info, "episode_number"), 2);
        CHECK_EQ(a_t_arr(info, "categories"), 1u);
        CHECK_EQ(a_t_arr(info, "tags"), 3u);
        CHECK_EQ(a_t_num(info, "age_limit"), 10);  // TV-PG
        CHECK_EQ(a_t_arr(info, "chapters"), 2u);
        // Formats: MPEG4 mp4 + M3U sampleaes (2, has_drm) +
        // nodrm m3u8 (2). MPEG-DASH mpd fetch yields none.
        CHECK_EQ(a_t_arr(info, "formats"), 5u);
        int drm = 0;
        for (const Value& f : info.find("formats")->as_array())
            if (a_t_bool(f, "has_drm")) ++drm;
        CHECK_EQ(drm, 2);
        CHECK(a_t_seen_any("formats=MPEG4"));
        CHECK(a_t_seen_any("formats=MPEG-DASH"));
        CHECK(a_t_seen_any("formats=M3U"));
        CHECK(a_t_seen_any("assetTypes="));
        // SMIL src rewrite: vod05 (no t), no query.
        CHECK(a_t_seen_any(
            "vod05-mediaset-it.akamaized.net/content/entry.mpd"));
        CHECK(!a_t_seen_any("vod05t-"));
        // nodrm manifest (double slash preserved, upstream bug).
        CHECK(a_t_seen_any("//abc123_no_playlist.m3u8"));
        CHECK(a_t_has(info, "subtitles"));
    }
    {
        // Geo on every SMIL attempt -> GeoRestrictedError.
        auto ctx = a_t_ctx();
        bool geo = false;
        try {
            a_t_find(extractors, "Mediaset")
                ->real_extract("mediaset:F111111111111111", ctx);
        } catch (const GeoRestrictedError& e) {
            geo = std::string(e.what()) == "Geo blocked msg";
        }
        CHECK(geo);
        // Unavailable abstract rewritten to DRM message.
        auto ctx2 = a_t_ctx();
        std::string msg;
        try {
            a_t_find(extractors, "Mediaset")
                ->real_extract("mediaset:F222222222222222", ctx2);
        } catch (const ExtractorError& e) {
            msg = e.what();
        }
        CHECK_EQ(msg, std::string("This video is DRM protected"));
    }

    // ---- MediasetShow ----
    {
        auto ctx = a_t_ctx();
        Value info =
            a_t_find(extractors, "MediasetShow")
                ->real_extract(
                    "https://mediasetinfinity.mediaset.it/"
                    "programmi-tv/leiene/leiene_SE000000000061",
                    ctx);
        CHECK_EQ(a_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(a_t_str(info, "id"), std::string("000000000061"));
        CHECK_EQ(a_t_str(info, "title"),
                 std::string("Le Iene 2022/2023"));
        CHECK_EQ(a_t_arr(info, "entries"), 2u);
        CHECK_EQ(a_t_str(a_t_at(info, "entries", 0), "url"),
                 std::string("https://mediasetinfinity.mediaset.it/"
                             "programmi-tv/leiene/leiene_"
                             "SE000000000061,ST000000002763,"
                             "sb100013375"));
        CHECK(!a_t_has(a_t_at(info, "entries", 0), "ie_key"));
    }
    {
        auto ctx = a_t_ctx();
        Value info =
            a_t_find(extractors, "MediasetShow")
                ->real_extract(
                    "https://mediasetinfinity.mediaset.it/"
                    "programmi-tv/leiene/iservizi_SE000000000061,"
                    "ST000000002763,sb100013375",
                    ctx);
        CHECK_EQ(a_t_str(info, "id"), std::string("100013375"));
        CHECK_EQ(a_t_str(info, "title"), std::string("I servizi"));
        CHECK_EQ(a_t_arr(info, "entries"), 27u);  // 25 + 2 eager
        CHECK_EQ(a_t_str(a_t_at(info, "entries", 0), "url"),
                 std::string("mediaset:F310575103000110"));
        CHECK_EQ(a_t_str(a_t_at(info, "entries", 0),
                         "playlist_title"),
                 std::string("I servizi"));
        CHECK(a_t_seen_any("range=1-25"));
        CHECK(a_t_seen_any("range=26-50"));
        CHECK(a_t_seen_any("{subBrandId}{100013375}"));
    }

    // ---- OnetChannel ----
    {
        auto ctx = a_t_ctx();
        Value info = a_t_find(extractors, "OnetChannel")
                         ->real_extract(
                             "http://onet.tv/k/openerfestival", ctx);
        CHECK_EQ(a_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(a_t_str(info, "id"), std::string("openerfestival"));
        CHECK_EQ(a_t_str(info, "title"),
                 std::string("Open'er Festival"));
        CHECK_EQ(a_t_str(info, "description"),
                 std::string("Channel Desc"));
        CHECK_EQ(a_t_arr(info, "entries"), 2u);
        CHECK_EQ(a_t_str(a_t_at(info, "entries", 0), "url"),
                 std::string("http://onet.tv/k/openerfestival/"
                             "clip-one/qbpyqc"));
        CHECK_EQ(a_t_str(a_t_at(info, "entries", 0), "ie_key"),
                 std::string("Onet"));
        CHECK_EQ(a_t_str(a_t_at(info, "entries", 1), "url"),
                 std::string("https://onet100.vod.pl/k/"
                             "openerfestival/clip-two/abc123"));
    }
    {
        // --no-playlist: single video via _extract_from_id.
        Value params = Value::object({{"noplaylist", Value(true)}});
        auto ctx = a_t_ctx(params);
        Value info = a_t_find(extractors, "OnetChannel")
                         ->real_extract(
                             "http://onet.tv/k/openerfestival", ctx);
        CHECK_EQ(a_t_str(info, "id"),
                 std::string("381027.1509591944"));
        CHECK_EQ(a_t_str(info, "title"), std::string("OG Title"));
        CHECK_EQ(a_t_str(info, "description"),
                 std::string("OG Desc"));
        CHECK_EQ(a_t_num(info, "duration"), 123);
        CHECK_EQ(a_t_num(info, "timestamp"), 1467721580);
        // mp4 + mp3 + hls master expanded to 2.
        CHECK_EQ(a_t_arr(info, "formats"), 4u);
        const Value& f0 = a_t_at(info, "formats", 0);
        CHECK_EQ(a_t_str(f0, "format_id"), std::string("mp4"));
        CHECK_EQ(a_t_num(f0, "height"), 720);
        CHECK_EQ(a_t_num(f0, "width"), 1280);
        CHECK_EQ(a_t_num(f0, "abr"), 128);
        CHECK_EQ(a_t_num(f0, "vbr"), 2000);
        const Value& f1 = a_t_at(info, "formats", 1);
        CHECK_EQ(a_t_str(f1, "vcodec"), std::string("none"));
        CHECK(!a_t_has(f1, "height"));
        CHECK(a_t_seen_any("qi.ckm.onetapi.pl"));
        CHECK(a_t_seen_any("|q:body[id]=381027.1509591944"));
    }

    // ---- OnetPl ----
    {
        auto ctx = a_t_ctx();
        Value info =
            a_t_find(extractors, "OnetPl")
                ->real_extract(
                    "http://eurosport.onet.pl/zimowe/skoki/"
                    "ziobro-wygral/9ckrly",
                    ctx);
        CHECK_EQ(a_t_str(info, "_type"), std::string("url"));
        CHECK_EQ(a_t_str(info, "url"),
                 std::string("onetmvp:1561707.1685479"));
        CHECK_EQ(a_t_str(info, "ie_key"), std::string("OnetMVP"));
        CHECK_EQ(a_t_str(info, "id"),
                 std::string("1561707.1685479"));
    }
    {
        auto ctx = a_t_ctx();
        Value info = a_t_find(extractors, "OnetPl")
                         ->real_extract(
                             "http://film.onet.pl/pensjonat/"
                             "relacja/y428n0",
                             ctx);
        CHECK_EQ(a_t_str(info, "url"),
                 std::string("onetmvp:501235.965429946"));
        CHECK(a_t_seen_any("//pulsembed.eu/embed/abc"));
    }
}

#ifdef BATCH5_A_STANDALONE_MAIN
int main() {
    test_batch5_a();
    return test_finish("batch5 part A");
}
#endif

// DRAFT tests for batch5 part B: patreon.py + pbs.py +
// pluralsight.py. Canned fixtures only; no real site is
// contacted. Fixtures/expected values mirror
// batch5_draft_b_oracle.py.
//
// Coordinator: paste into the batch5 test file as a
// self-contained section (all names b_-prefixed to avoid
// collisions with other parts) and call test_batch5_b() from
// main(). Registration order IS load-bearing for Patreon
// before PatreonCampaign (see batch5_draft_b.cpp header), and
// the dispatch checks pin the registration set/order.
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH5_B_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch5_draft_b.cpp batch5_draft_b_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch5_b
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch5_draft_b.cpp (coordinator: group header).
void register_batch5_b_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool b_t_contains(const std::string& s,
                         const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool b_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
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

// Request log ("url|vid=..|data=..|q:k=v,..|h:k=v,..").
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

static std::string b_t_course_json() {
    return R"JSON({"data":{"rpc":{"bootstrapPlayer":{"course":{
        "name":"angularjs-get-started","title":"AngularJS: Get Started",
        "description":"Course desc","supportsWideScreenVideoFormats":true,
        "modules":[
          {"name":"mod1","title":"Module One","author":"alice","clips":[
            {"index":0,"clipId":"clip-0","name":"intro-clip",
             "title":"Intro","duration":0,"formattedDuration":"5:38"},
            {"index":1,"clipId":"clip-1","name":"second-clip",
             "title":"Second","duration":60}]},
          {"name":"mod1","title":"Module One Again","author":"bob",
           "moduleRef":"ref-2","clips":[
            {"index":0,"clipId":"clip-later","name":"later-clip",
             "title":"Later","duration":100}]},
          {"name":"modX","title":"No Author","clips":[
            {"index":0,"clipId":"clip-x","title":"Skipped"}]}
        ]}}}}})JSON";
}
static std::string b_t_legacy_course_json() {
    return R"JSON({"name":"legacy-course","title":"Legacy Course",
        "shortDescription":"Short desc","modules":[
          {"name":"lmod","title":"Legacy Module","author":"carol",
           "clips":[{"index":0,"name":"legacy-clip","title":"Legacy Clip","duration":42}]}
        ]})JSON";
}

static ExtractContext b_t_ctx(
    const Value& params = Value::object({})) {
    b_seen.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        std::string log = u + "|vid=" + req.video_id.value_or("");
        if (req.data) log += "|data=" + *req.data;
        for (const auto& [k, v] : req.query)
            log += "|q:" + k + "=" + v;
        for (const auto& [k, v] : req.headers)
            log += "|h:" + k + "=" + v;
        b_seen.push_back(log);
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return b_t_contains(u, sub);
        };
        auto data_has = [&](const char* sub) {
            return req.data && b_t_contains(*req.data, sub);
        };
        auto query = [&](const char* key) -> std::string {
            auto it = req.query.find(key);
            return it == req.query.end() ? "" : it->second;
        };

        // --- shared manifests ---
        if (has("cdn.example.com/patreon.m3u8") ||
            has("cdn.example.com/pbs/master.m3u8") ||
            has("cdn.example.com/kids.m3u8"))
            return mk(kBMasterM3u8);

        // --- patreon API ---
        if (has("patreon.com/api/posts/444/comments")) {
            if (query("page[cursor]") == "c2")
                return mk(R"JSON({"data":[
                    {"type":"comment","id":"c1","attributes":{
                      "body":"First!","created":"2020-01-02T03:04:05+00:00",
                      "is_by_creator":true},
                     "relationships":{"commenter":{"data":{"id":"u1"}}}}],
                    "included":[{"type":"user","id":"u1","attributes":{
                      "full_name":"Alice",
                      "image_url":"https://img.example.com/a.png"}}],
                    "meta":{"count":2}})JSON");
            return mk(R"JSON({"data":[
                {"type":"comment","id":"c2","attributes":{
                  "body":"Reply","created":"2020-01-03T03:04:05+00:00",
                  "is_by_creator":false},
                 "relationships":{"commenter":{"data":{"id":"u1"}},
                                  "parent":{"data":{"id":"p1"}}}}],
                "included":[{"type":"user","id":"u1","attributes":{
                  "full_name":"Alice",
                  "image_url":"https://img.example.com/a.png"}}],
                "meta":{"count":2}})JSON");
        }
        if (has("patreon.com/api/posts/111"))
            return mk(R"JSON({"data":{"attributes":{
                "title":"  Episode  ","content":"<p>Hello</p>",
                "image":{"large_url":"https://img.example.com/big.jpg",
                         "url":"https://img.example.com/small.jpg"},
                "published_at":"2020-01-02T03:04:05+00:00",
                "like_count":5,"comment_count":0,
                "current_user_can_view":true}},
                "included":[
                {"type":"media","id":"m1","attributes":{
                  "download_url":"https://cdn.example.com/ep.mp3",
                  "mimetype":"audio/mpeg","size_bytes":123,
                  "file_name":"ep.mp3"}},
                {"type":"user","id":"87145","attributes":{
                  "full_name":"Creator",
                  "url":"https://www.patreon.com/creator"}},
                {"type":"post_tag","attributes":{"value":"podcast"}},
                {"type":"campaign","id":"80642","attributes":{
                  "title":"Campaign Title","name":"Campaign Name",
                  "url":"https://www.patreon.com/creator",
                  "patron_count":999}}]})JSON");
        if (has("patreon.com/api/posts/222"))
            return mk(R"JSON({"data":{"attributes":{
                "title":"Multi","content":
                  "<p>x</p><div data-media-id=\"999\"></div><div data-media-id=\"m2\"></div>",
                "comment_count":0,"current_user_can_view":true,
                "post_file":{"name":"song.wav",
                  "url":"https://cdn.example.com/song.wav",
                  "full_content_duration":12.5}}},
                "included":[
                {"type":"media","id":"m2","attributes":{
                  "download_url":"https://cdn.example.com/a.mp3",
                  "mimetype":"audio/mpeg","size_bytes":10,
                  "file_name":"a.mp3"}}]})JSON");
        if (has("patreon.com/api/posts/333"))
            return mk(R"JSON({"data":{"attributes":{
                "title":"Embed","comment_count":0,
                "current_user_can_view":true,
                "embed":{"url":"https://vimeo.com/12345/abcdef1234"}}},
                "included":[]})JSON");
        if (has("patreon.com/api/posts/334"))
            return mk(R"JSON({"data":{"attributes":{
                "title":"Dead Embed","comment_count":0,
                "current_user_can_view":true,
                "embed":{"url":"https://example.com/embed/1"}}},
                "included":[]})JSON");
        if (has("patreon.com/api/posts/335"))
            return mk(R"JSON({"data":{"attributes":{
                "title":"Locked","comment_count":0,
                "current_user_can_view":false}},"included":[]})JSON");
        if (has("patreon.com/api/posts/444"))
            return mk(R"JSON({"data":{"attributes":{
                "title":"Commented","comment_count":2,
                "current_user_can_view":true}},
                "included":[
                {"type":"media","id":"m4","attributes":{
                  "download_url":"https://cdn.example.com/c.mp3",
                  "mimetype":"audio/mpeg","size_bytes":1,
                  "file_name":"c.mp3"}}]})JSON");
        if (has("patreon.com/api/posts/555"))
            return mk(R"JSON({"data":{"attributes":{
                "title":"Inline","content":
                  "<div data-media-id=\"888\"></div>",
                "comment_count":0,"current_user_can_view":true}},
                "included":[]})JSON");
        if (has("patreon.com/api/media/999"))
            return mk(R"JSON({"data":{"attributes":{
                "file_name":"inline.mp4","media_type":"audio",
                "mimetype":"video/mp4",
                "download_url":"https://cdn.example.com/inline.mp4",
                "display":{"duration":3.5}}}})JSON");
        if (has("patreon.com/api/media/888"))
            return mk(R"JSON({"data":{"attributes":{
                "file_name":"clip.mp4","media_type":"video",
                "mimetype":"application/vnd.apple.mpegurl",
                "created_at":"2020-01-02T03:04:05+00:00",
                "display":{"duration":18.25,
                  "url":"https://cdn.example.com/patreon.m3u8",
                  "transcript_url":"https://cdn.example.com/t.vtt"}}}})JSON");
        if (has("patreon.com/api/search")) {
            if (query("q") == "nobody")
                return mk(R"JSON({"data":[]})JSON");
            return mk(R"JSON({"data":[
                {"type":"campaign-document","id":"campaign_999",
                 "attributes":{"url":"https://www.patreon.com/other"}},
                {"type":"campaign-document","id":"campaign_80642",
                 "attributes":{
                   "url":"https://www.patreon.com/DissonancePod"}}]})JSON");
        }
        if (has("patreon.com/api/campaigns/80642"))
            return mk(R"JSON({"data":{"attributes":{
                "name":"Cognitive Dissonance Podcast",
                "summary":"<p>Weekly</p>",
                "url":"https://www.patreon.com/dissonancepod",
                "patron_count":5000,"creation_count":68,
                "is_nsfw":false,
                "avatar_photo_url":"https://img.example.com/av.jpg"}},
                "included":[{"type":"user","id":"87145","attributes":{
                  "full_name":"Creator",
                  "url":"https://www.patreon.com/dissonancepod"}}]})JSON");
        if (has("patreon.com/api/campaigns/4767637"))
            return std::nullopt;  // fatal=False upstream
        if (u == "https://www.patreon.com/api/posts") {
            if (query("filter[campaign_id]") == "4767637")
                return mk(R"JSON({"data":[{"attributes":{
                    "patreon_url":"/posts/only-1"}}],
                    "meta":{"pagination":{"cursors":{"next":null}}}})JSON");
            if (query("page[cursor]") == "CUR")
                return mk(R"JSON({"data":[{"attributes":{
                    "patreon_url":"/posts/three-3"}}],
                    "meta":{"pagination":{"cursors":{"next":null}}}})JSON");
            return mk(R"JSON({"data":[
                {"attributes":{"patreon_url":"/posts/one-1"}},
                {"attributes":{"patreon_url":"/posts/two-2"}}],
                "meta":{"pagination":{"cursors":{"next":"CUR"}}}})JSON");
        }
        if (has("player.vimeo.com/video/12345"))
            return mk("<html>player</html>");
        if (has("example.com/embed/1")) return std::nullopt;

        // --- pbs pages ---
        if (has("pbs.org/wgbh/frontline/film/xyz"))
            return mk(
                "<meta property=\"og:description\" "
                "content=\"Tabbed desc\">"
                "<input type=\"hidden\" id=\"air_date_1\" "
                "value=\"2020-01-02\">"
                "<div class=\"videotab\" vid=\"111\"></div>"
                "<div class=\"videotab x\" vid=\"222\"></div>"
                "<div class=\"videotab\" vid=\"111\"></div>");
        if (has("thirteen.org/programs/show/episode"))
            return mk(
                "<div class=\"passportcoveplayer\" "
                "data-media=\"777\"></div>");
        if (has("partnerplayer/abc123"))
            return mk("<div id=\"video_888\"></div>");
        if (has("player.pbs.org/widget/partnerplayer/12345") ||
            has("player.pbs.org/portalplayer/12345")) {
            if (has("portalplayer"))
                return mk("window.videoBridge = {};");
            return mk(
                "PBS.videoData = {\"title\":\"Episode\","
                "\"program\":{\"title\":\"Show\","
                "\"description\":\"Prog desc\"},"
                "\"description\":\"\","
                "\"image_url\":\"https://img.example.com/p.jpg\","
                "\"duration\":3600,\"rating\":\"TV-PG\","
                "\"cc\":{\"en\":\"https://cdn.example.com/cc.srt\"},"
                "\"recommended_encoding\":{"
                "\"url\":\"https://redirect.example.com/hls\","
                "\"eeid\":\"hls1\"},"
                "\"alternate_encoding\":{"
                "\"url\":\"https://redirect.example.com/http-4500k.mp4\","
                "\"eeid\":\"http1\"},"
                "\"encodings\":[\"https://redirect.example.com/hls\","
                "\"https://redirect.example.com/extra.mp4\"],"
                "\"chapters\":[{\"start_time\":0,\"duration\":60000,"
                "\"title\":\"Intro\"},{\"start_time\":60000,"
                "\"duration\":30000}]};\n");
        }
        if (has("player.pbs.org/widget/partnerplayer/777") ||
            has("player.pbs.org/portalplayer/777") ||
            has("player.pbs.org/widget/partnerplayer/888") ||
            has("player.pbs.org/portalplayer/888")) {
            if (has("portalplayer")) return mk("window.videoBridge = {};");
            return mk("PBS.videoData = {\"title\":\"Minimal\"};\n");
        }
        if (has("player.pbs.org/widget/partnerplayer/999") ||
            has("player.pbs.org/portalplayer/999") ||
            has("player.pbs.org/widget/partnerplayer/4030") ||
            has("player.pbs.org/portalplayer/4030")) {
            if (has("portalplayer")) return mk("window.videoBridge = {};");
            std::string code = has("/4030") ? "4030" : "999";
            return mk("PBS.videoData = {\"title\":\"Err\","
                      "\"recommended_encoding\":{\"url\":"
                      "\"https://redirect.example.com/err" + code +
                      "\"}};\n");
        }
        if (has("redirect.example.com/hls"))
            return mk(R"JSON({"status":"ok",
                "url":"https://cdn.example.com/pbs/master.m3u8"})JSON");
        if (has("redirect.example.com/http-4500k.mp4"))
            return mk(R"JSON({"status":"ok",
                "url":"https://cdn.example.com/video-4500k.mp4"})JSON");
        if (has("redirect.example.com/extra.mp4"))
            return mk(R"JSON({"status":"ok",
                "url":"https://cdn.example.com/extra-800k.mp4"})JSON");
        if (has("redirect.example.com/err999"))
            return mk(R"JSON({"status":"error","http_code":410,
                "message":"gone"})JSON");
        if (has("redirect.example.com/err4030"))
            return mk(R"JSON({"status":"error","http_code":403,
                "message":"geo"})JSON");
        if (has("pbskids.org/video/molly-of-denali/3030407927"))
            return mk(
                "window._PBS_KIDS_DEEPLINK = {\"show_slug\":"
                "\"molly-of-denali\",\"video_obj\":{"
                "\"URI\":\"https://cdn.example.com/kids.m3u8\","
                "\"video_type\":\"Episode\","
                "\"description\":\"Kids desc\",\"duration\":1540,"
                "\"program_title\":\"Molly of Denali\","
                "\"title\":\"Bird in the Hand\","
                "\"air_date\":\"2019-07-18\"}};");

        // --- pluralsight ---
        if (has("app.pluralsight.com/player/api/graphql")) {
            if (data_has("BootstrapPlayer")) {
                if (data_has("legacy-course"))
                    return mk(R"JSON({"error":{
                        "message":"no such course"}})JSON");
                return mk(b_t_course_json());
            }
            if (data_has("viewClip")) {
                if (data_has("legacy-course")) return std::nullopt;
                std::string ext = data_has("webm") ? "webm" : "mp4";
                std::string quality = "1280x720";
                for (const char* q :
                     {"640x480", "848x640", "1024x768", "1280x720"})
                    if (data_has(q)) quality = q;
                return mk("{\"data\":{\"viewClip\":{\"urls\":[{"
                          "\"url\":\"https://cdn.example.com/clip-" +
                          ext + "-" + quality + "." + ext +
                          "\",\"cdn\":\"cdn1\",\"rank\":2}],"
                          "\"status\":\"ok\"}}}");
            }
        }
        if (has("player/user/api/v1/player/payload"))
            return mk(b_t_legacy_course_json());
        if (has("app.pluralsight.com/video/clips/viewclip"))
            return mk(R"JSON({"urls":[{
                "url":"https://cdn.example.com/legacy.mp4",
                "rank":1}],"status":"ok"})JSON");
        if (has("transcript/api/v1/caption/json/clip-later/en"))
            return mk(R"JSON([{"displayTimeOffset":0,"text":"Hello"},
                {"DisplayTimeOffset":2.5,"Text":"World"}])JSON");
        if (has("player/retrieve-captions"))
            return mk(R"JSON([{"displayTimeOffset":1,"text":"Legacy"}])JSON");

        return std::nullopt;
    };
    return make_context(fetch, params);
}

static std::vector<std::shared_ptr<InfoExtractor>> b_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_batch5_b_extractors(out);
    return out;
}
static InfoExtractor* b_t_find(
    std::vector<std::shared_ptr<InfoExtractor>>& extractors,
    const std::string& ie_key) {
    for (auto& e : extractors)
        if (e->ie_key() == ie_key) return e.get();
    return nullptr;
}
static std::string b_t_dispatch(
    std::vector<std::shared_ptr<InfoExtractor>>& extractors,
    const std::string& url) {
    for (auto& e : extractors)
        if (e->suitable(url)) return e->ie_key();
    return "";
}

void test_batch5_b() {
    auto extractors = b_t_extractors();

    // Registration set/order (load-bearing: Patreon first).
    CHECK_EQ(extractors.size(), size_t(6));
    const char* want_order[] = {"Patreon", "PatreonCampaign", "PBS",
                                "PBSKids", "Pluralsight",
                                "PluralsightCourse"};
    for (size_t i = 0; i < extractors.size() && i < 6; ++i)
        CHECK_EQ(extractors[i]->ie_key(), std::string(want_order[i]));

    // Dispatch (mirrors oracle cases).
    CHECK_EQ(b_t_dispatch(extractors,
                          "http://www.patreon.com/creation?hid=743933"),
             std::string("Patreon"));
    CHECK_EQ(b_t_dispatch(
                 extractors,
                 "https://www.patreon.com/dissonancepod/posts/"
                 "episode-166-12345"),
             std::string("Patreon"));
    CHECK_EQ(b_t_dispatch(extractors,
                          "https://www.patreon.com/dissonancepod/"),
             std::string("PatreonCampaign"));
    CHECK_EQ(b_t_dispatch(extractors,
                          "https://www.patreon.com/m/4767637/posts"),
             std::string("PatreonCampaign"));
    CHECK_EQ(b_t_dispatch(extractors,
                          "https://www.patreon.com/rss?x=1"),
             std::string("PatreonCampaign"));  // widened, oracle
    CHECK_EQ(b_t_dispatch(extractors,
                          "https://www.pbs.org/video/12345/"),
             std::string("PBS"));
    CHECK_EQ(b_t_dispatch(extractors,
                          "https://video.wgbh.org/video/999"),
             std::string("PBS"));
    CHECK_EQ(b_t_dispatch(
                 extractors,
                 "https://player.pbs.org/widget/partnerplayer/abc123"),
             std::string("PBS"));
    CHECK_EQ(b_t_dispatch(
                 extractors,
                 "https://www.pbs.org/wgbh/frontline/film/real-csi/"),
             std::string("PBS"));
    CHECK_EQ(b_t_dispatch(
                 extractors,
                 "https://pbskids.org/video/molly-of-denali/3030407927"),
             std::string("PBSKids"));
    CHECK_EQ(b_t_dispatch(extractors,
                          "https://app.pluralsight.com/player?course=x"),
             std::string("Pluralsight"));
    CHECK_EQ(b_t_dispatch(
                 extractors,
                 "http://www.pluralsight.com/courses/"
                 "angularjs-get-started"),
             std::string("PluralsightCourse"));
    CHECK_EQ(b_t_dispatch(extractors,
                          "https://www.patreon.com/creation/123"),
             std::string(""));

    InfoExtractor* patreon = b_t_find(extractors, "Patreon");
    InfoExtractor* campaign = b_t_find(extractors, "PatreonCampaign");
    InfoExtractor* pbs = b_t_find(extractors, "PBS");
    InfoExtractor* pbskids = b_t_find(extractors, "PBSKids");
    InfoExtractor* pluralsight = b_t_find(extractors, "Pluralsight");
    InfoExtractor* course = b_t_find(extractors, "PluralsightCourse");
    CHECK(patreon && campaign && pbs && pbskids && pluralsight &&
          course);

    // --- Patreon single media entry ---
    {
        auto ctx = b_t_ctx();
        Value info = patreon->real_extract(
            "https://www.patreon.com/creator/posts/ep-111", ctx);
        CHECK_EQ(b_t_str(info, "id"), std::string("111"));
        CHECK_EQ(b_t_str(info, "title"), std::string("Episode"));
        CHECK_EQ(b_t_str(info, "description"), std::string("Hello"));
        CHECK_EQ(b_t_str(info, "ext"), std::string("mp3"));
        CHECK_EQ(b_t_num(info, "filesize"), 123.0);
        CHECK_EQ(b_t_str(info, "alt_title"), std::string("ep.mp3"));
        CHECK_EQ(b_t_str(info, "thumbnail"),
                 std::string("https://img.example.com/big.jpg"));
        CHECK_EQ(b_t_num(info, "timestamp"), 1577934245.0);
        CHECK_EQ(b_t_num(info, "like_count"), 5.0);
        CHECK_EQ(b_t_str(info, "uploader"), std::string("Creator"));
        CHECK_EQ(b_t_str(info, "uploader_id"), std::string("87145"));
        CHECK_EQ(b_t_str(info, "channel"),
                 std::string("Campaign Title"));  // title, not name
        CHECK_EQ(b_t_str(info, "channel_id"), std::string("80642"));
        CHECK_EQ(b_t_num(info, "channel_follower_count"), 999.0);
        CHECK_EQ(b_t_arr(info, "tags"), size_t(1));
        CHECK_EQ(b_t_at(info, "tags", 0).as_string(),
                 std::string("podcast"));
        CHECK(b_t_seen_count("q:json-api-version=1.0") >= 1);
    }
    // --- Patreon playlist: media + post_file + inline media ---
    {
        auto ctx = b_t_ctx();
        Value info = patreon->real_extract(
            "https://www.patreon.com/posts/222", ctx);
        CHECK_EQ(b_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(b_t_str(info, "id"), std::string("222"));
        CHECK_EQ(b_t_arr(info, "entries"), size_t(3));
        // Inline m2 was already seen via included media.
        CHECK_EQ(b_t_seen_count("api/media/m2"), 0);
        CHECK_EQ(b_t_seen_count("api/media/999"), 1);
        const Value& e0 = b_t_at(info, "entries", 0);
        const Value& e1 = b_t_at(info, "entries", 1);
        const Value& e2 = b_t_at(info, "entries", 2);
        CHECK_EQ(b_t_str(e0, "id"), std::string("222-1"));
        CHECK_EQ(b_t_str(e1, "ext"), std::string("wav"));
        CHECK_EQ(b_t_str(e2, "id"), std::string("999"));
        // entry.update(info) overwrites media title "inline".
        CHECK_EQ(b_t_str(e2, "title"), std::string("Multi"));
        // entry.update(info): every entry carries post info.
        CHECK_EQ(b_t_str(e0, "title"), std::string("Multi"));
        CHECK_EQ(b_t_num(e2, "duration"), 12.5);
        CHECK_EQ(b_t_arr(b_t_at(e2, "formats", 0), "x"), size_t(0));
        CHECK_EQ(b_t_str(b_t_at(e2, "formats", 0), "vcodec"),
                 std::string("none"));  // media_type audio
    }
    // --- Patreon vimeo embed ---
    {
        auto ctx = b_t_ctx();
        Value info = patreon->real_extract(
            "https://www.patreon.com/posts/333", ctx);
        CHECK_EQ(b_t_str(info, "_type"), std::string("url_transparent"));
        CHECK_EQ(b_t_str(info, "ie_key"), std::string("Vimeo"));
        CHECK(b_t_contains(b_t_str(info, "url"),
                           "player.vimeo.com/video/12345"));
        CHECK(b_t_contains(b_t_str(info, "url"), "h%3Dabcdef1234") ||
              b_t_contains(b_t_str(info, "url"), "h=abcdef1234"));
        CHECK_EQ(b_t_str(info, "id"), std::string("333"));
        CHECK_EQ(b_t_seen_count("h:referer=https://www.patreon.com/"),
                 1);
    }
    // --- Patreon dead embed / locked post ---
    {
        auto ctx = b_t_ctx();
        CHECK_THROWS(patreon->real_extract(
            "https://www.patreon.com/posts/334", ctx));
        auto ctx2 = b_t_ctx();
        bool access_error = false;
        try {
            patreon->real_extract("https://www.patreon.com/posts/335",
                                  ctx2);
        } catch (const ExtractorError& e) {
            access_error = b_t_contains(
                e.what(), "You do not have access to this post");
        }
        CHECK(access_error);
        auto ctx3 = b_t_ctx(Value::object(
            {{"ignore_no_formats_error", Value(true)}}));
        Value info = patreon->real_extract(
            "https://www.patreon.com/posts/335", ctx3);
        CHECK_EQ(b_t_str(info, "id"), std::string("335"));
        CHECK_EQ(b_t_str(info, "title"), std::string("Locked"));
    }
    // --- Patreon comments (getcomments gating + pagination) ---
    {
        auto ctx = b_t_ctx();
        Value info = patreon->real_extract(
            "https://www.patreon.com/posts/444", ctx);
        CHECK(!b_t_has(info, "comments"));
        CHECK_EQ(b_t_seen_count("/comments"), 0);
        auto ctx2 = b_t_ctx(
            Value::object({{"getcomments", Value(true)}}));
        Value info2 = patreon->real_extract(
            "https://www.patreon.com/posts/444", ctx2);
        CHECK_EQ(b_t_arr(info2, "comments"), size_t(2));
        const Value& c0 = b_t_at(info2, "comments", 0);
        const Value& c1 = b_t_at(info2, "comments", 1);
        CHECK_EQ(b_t_str(c0, "id"), std::string("c2"));
        CHECK_EQ(b_t_str(c0, "parent"), std::string("p1"));
        CHECK_EQ(b_t_str(c0, "author"), std::string("Alice"));
        CHECK_EQ(b_t_str(c1, "parent"), std::string("root"));
        CHECK(b_t_has(c1, "author_is_uploader"));
        CHECK_EQ(b_t_seen_count("q:page[cursor]=c2"), 1);
    }
    // --- Patreon inline m3u8 media ---
    {
        auto ctx = b_t_ctx();
        Value info = patreon->real_extract(
            "https://www.patreon.com/posts/555", ctx);
        CHECK_EQ(b_t_arr(info, "formats"), size_t(2));
        const Value& f0 = b_t_at(info, "formats", 0);
        CHECK(b_t_has(f0, "http_headers"));
        CHECK_EQ(b_t_num(info, "duration"), 18.25);
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->find("en"));
        if (subs && subs->find("en")) {
            const Value& en = subs->find("en")->as_array().back();
            CHECK_EQ(b_t_str(en, "url"),
                     std::string("https://cdn.example.com/t.vtt"));
            CHECK_EQ(b_t_str(en, "ext"), std::string("vtt"));
        }
    }
    // --- PatreonCampaign vanity + pagination ---
    {
        auto ctx = b_t_ctx();
        Value info = campaign->real_extract(
            "https://www.patreon.com/dissonancepod/", ctx);
        CHECK_EQ(b_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(b_t_str(info, "id"), std::string("80642"));
        CHECK_EQ(b_t_str(info, "title"),
                 std::string("Cognitive Dissonance Podcast"));
        CHECK_EQ(b_t_str(info, "description"), std::string("Weekly"));
        CHECK_EQ(b_t_num(info, "age_limit"), 0.0);
        CHECK_EQ(b_t_num(info, "playlist_count"), 68.0);
        CHECK_EQ(b_t_str(info, "uploader_id"), std::string("87145"));
        CHECK_EQ(b_t_arr(info, "entries"), size_t(3));
        const Value& e0 = b_t_at(info, "entries", 0);
        CHECK_EQ(b_t_str(e0, "ie_key"), std::string("Patreon"));
        CHECK_EQ(b_t_str(e0, "url"),
                 std::string("https://www.patreon.com/posts/one-1"));
        CHECK_EQ(b_t_seen_count("q:page[cursor]=CUR"), 1);
    }
    // --- PatreonCampaign direct id, info fetch fails ---
    {
        auto ctx = b_t_ctx();
        Value info = campaign->real_extract(
            "https://www.patreon.com/m/4767637/posts", ctx);
        CHECK_EQ(b_t_str(info, "id"), std::string("4767637"));
        CHECK_EQ(b_t_num(info, "age_limit"), 0.0);
        CHECK(!b_t_has(info, "title"));
        CHECK_EQ(b_t_arr(info, "entries"), size_t(1));
        auto ctx2 = b_t_ctx();
        CHECK_THROWS(campaign->real_extract(
            "https://www.patreon.com/nobody", ctx2));
    }

    // --- PBS direct video ---
    {
        auto ctx = b_t_ctx();
        Value info =
            pbs->real_extract("https://www.pbs.org/video/12345/", ctx);
        CHECK_EQ(b_t_str(info, "id"), std::string("12345"));
        CHECK_EQ(b_t_str(info, "display_id"), std::string("12345"));
        CHECK_EQ(b_t_str(info, "title"), std::string("Show - Episode"));
        CHECK_EQ(b_t_str(info, "description"),
                 std::string("Prog desc"));
        CHECK_EQ(b_t_num(info, "duration"), 3600.0);
        CHECK_EQ(b_t_num(info, "age_limit"), 10.0);  // TV-PG -> PG
        // 2 hls + 2 http; no derived http formats (dead filter).
        CHECK_EQ(b_t_arr(info, "formats"), size_t(4));
        int http_derived = 0;
        for (const Value& f : info.find("formats")->as_array())
            if (b_t_contains(b_t_str(f, "format_id"), "http-"))
                ++http_derived;
        CHECK_EQ(http_derived, 0);
        CHECK_EQ(b_t_arr(info, "chapters"), size_t(2));
        const Value& ch0 = b_t_at(info, "chapters", 0);
        const Value& ch1 = b_t_at(info, "chapters", 1);
        CHECK_EQ(b_t_num(ch0, "start_time"), 0.0);
        CHECK_EQ(b_t_num(ch0, "end_time"), 60.0);
        CHECK_EQ(b_t_str(ch0, "title"), std::string("Intro"));
        CHECK_EQ(b_t_num(ch1, "end_time"), 90.0);
        CHECK(!b_t_has(ch1, "title"));
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->find("en"));
        if (subs && subs->find("en"))
            CHECK_EQ(b_t_str(subs->find("en")->as_array()[0], "url"),
                     std::string("https://cdn.example.com/cc.srt"));
        // Duplicate hls redirect fetched once.
        CHECK_EQ(b_t_seen_count("redirect.example.com/hls"), 1);
    }
    // --- PBS tabbed frontline playlist ---
    {
        auto ctx = b_t_ctx();
        Value info = pbs->real_extract(
            "https://www.pbs.org/wgbh/frontline/film/xyz/", ctx);
        CHECK_EQ(b_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(b_t_str(info, "id"), std::string("xyz"));
        CHECK_EQ(b_t_arr(info, "entries"), size_t(2));
        const Value& e0 = b_t_at(info, "entries", 0);
        CHECK_EQ(b_t_str(e0, "url"),
                 std::string("http://video.pbs.org/video/111"));
        CHECK_EQ(b_t_str(e0, "ie_key"), std::string("PBS"));
        CHECK_EQ(b_t_str(e0, "id"), std::string("111"));
    }
    // --- PBS presumptive media id + partnerplayer ---
    {
        auto ctx = b_t_ctx();
        Value info = pbs->real_extract(
            "https://www.thirteen.org/programs/show/episode/", ctx);
        CHECK_EQ(b_t_str(info, "id"), std::string("777"));
        CHECK_EQ(b_t_str(info, "display_id"), std::string("episode"));
        CHECK_EQ(b_t_str(info, "title"), std::string("Minimal"));
        CHECK_EQ(b_t_arr(info, "formats"), size_t(0));
        auto ctx2 = b_t_ctx();
        Value info2 = pbs->real_extract(
            "https://player.pbs.org/widget/partnerplayer/abc123",
            ctx2);
        CHECK_EQ(b_t_str(info2, "id"), std::string("888"));
        CHECK_EQ(b_t_str(info2, "display_id"), std::string("abc123"));
    }
    // --- PBS redirect errors ---
    {
        auto ctx = b_t_ctx();
        bool expired = false;
        try {
            pbs->real_extract("https://www.pbs.org/video/999/", ctx);
        } catch (const ExtractorError& e) {
            expired = b_t_contains(e.what(), "pbs said:") &&
                      b_t_contains(e.what(), "expired");
        }
        CHECK(expired);
        auto ctx2 = b_t_ctx();
        bool geo = false;
        try {
            pbs->real_extract("https://www.pbs.org/video/4030/", ctx2);
        } catch (const GeoRestrictedError& e) {
            geo = e.countries.size() == 1 && e.countries[0] == "US";
        }
        CHECK(geo);
    }
    // --- PBSKids ---
    {
        auto ctx = b_t_ctx();
        Value info = pbskids->real_extract(
            "https://pbskids.org/video/molly-of-denali/3030407927",
            ctx);
        CHECK_EQ(b_t_str(info, "id"), std::string("3030407927"));
        CHECK_EQ(b_t_str(info, "title"),
                 std::string("Bird in the Hand"));
        CHECK_EQ(b_t_str(info, "series"),
                 std::string("Molly of Denali"));
        CHECK_EQ(b_t_str(info, "channel"),
                 std::string("molly-of-denali"));
        CHECK_EQ(b_t_num(info, "duration"), 1540.0);
        CHECK_EQ(b_t_str(info, "upload_date"), std::string("20190718"));
        CHECK_EQ(b_t_arr(info, "categories"), size_t(1));
        CHECK_EQ(b_t_arr(info, "formats"), size_t(2));
    }

    // --- Pluralsight clip (last module wins, widescreen) ---
    const std::string player_url =
        "https://app.pluralsight.com/player?course="
        "angularjs-get-started&author=alice&name=mod1&clip=0&mode=live";
    {
        auto ctx = b_t_ctx();
        Value info = pluralsight->real_extract(player_url, ctx);
        CHECK_EQ(b_t_str(info, "id"), std::string("later-clip"));
        CHECK_EQ(b_t_str(info, "title"), std::string("Later"));
        CHECK_EQ(b_t_num(info, "duration"), 100.0);
        CHECK_EQ(b_t_str(info, "creator"), std::string("alice"));
        CHECK_EQ(b_t_arr(info, "formats"), size_t(1));
        const Value& f0 = b_t_at(info, "formats", 0);
        CHECK_EQ(b_t_str(f0, "format_id"),
                 std::string("mp4-high-widescreen-cdn1"));
        CHECK_EQ(b_t_num(f0, "width"), 1280.0);
        CHECK_EQ(b_t_num(f0, "height"), 720.0);
        CHECK_EQ(b_t_num(f0, "quality"), 3.0);
        CHECK_EQ(b_t_num(f0, "source_preference"), 2.0);
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->is_object() && subs->as_object().empty());
        CHECK_EQ(b_t_seen_count("transcript"), 0);
    }
    // --- Pluralsight listformats / format / prefer_free ---
    {
        auto ctx = b_t_ctx(
            Value::object({{"listformats", Value(true)}}));
        Value info = pluralsight->real_extract(player_url, ctx);
        // webm high+wide, mp4 low/medium/high/wide.
        CHECK_EQ(b_t_arr(info, "formats"), size_t(6));
        auto ctx2 = b_t_ctx(Value::object(
            {{"format", Value("mp4-low")}}));
        Value info2 = pluralsight->real_extract(player_url, ctx2);
        CHECK_EQ(b_t_arr(info2, "formats"), size_t(1));
        CHECK_EQ(b_t_num(b_t_at(info2, "formats", 0), "width"), 640.0);
        auto ctx3 = b_t_ctx(Value::object(
            {{"prefer_free_formats", Value(true)}}));
        Value info3 = pluralsight->real_extract(player_url, ctx3);
        CHECK_EQ(b_t_str(b_t_at(info3, "formats", 0), "ext"),
                 std::string("webm"));
        auto ctx4 = b_t_ctx();
        CHECK_THROWS(pluralsight->real_extract(
            "https://app.pluralsight.com/player?course=x&author=y",
            ctx4));
    }
    // --- Pluralsight subtitles ---
    {
        auto ctx = b_t_ctx(Value::object(
            {{"writesubtitles", Value(true)}}));
        Value info = pluralsight->real_extract(player_url, ctx);
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->find("en"));
        if (subs && subs->find("en")) {
            const auto& en = subs->find("en")->as_array();
            CHECK_EQ(en.size(), size_t(2));
            CHECK_EQ(b_t_str(en[0], "ext"), std::string("json"));
            CHECK_EQ(b_t_str(en[1], "ext"), std::string("srt"));
            CHECK_EQ(b_t_str(en[1], "data"),
                     std::string("0\n00:00:00,000 --> 00:00:02,500\n"
                                 "Hello\n\n"
                                 "1\n00:00:02,500 --> 00:01:40,000\n"
                                 "World\n\n"));
        }
    }
    // --- Pluralsight legacy fallbacks (course + viewclip) ---
    {
        auto ctx = b_t_ctx(Value::object(
            {{"writesubtitles", Value(true)}}));
        Value info = pluralsight->real_extract(
            "https://app.pluralsight.com/player?course=legacy-course"
            "&author=carol&name=lmod&clip=0",
            ctx);
        CHECK_EQ(b_t_str(info, "title"), std::string("Legacy Clip"));
        CHECK_EQ(b_t_num(info, "duration"), 42.0);
        CHECK_EQ(b_t_arr(info, "formats"), size_t(1));
        CHECK_EQ(b_t_str(b_t_at(info, "formats", 0), "url"),
                 std::string("https://cdn.example.com/legacy.mp4"));
        CHECK_EQ(b_t_seen_count("player/payload"), 1);
        CHECK_EQ(b_t_seen_count("video/clips/viewclip"), 1);
        // No clipId -> retrieve-captions POST fallback.
        CHECK_EQ(b_t_seen_count("retrieve-captions"), 1);
    }
    // --- PluralsightCourse playlist ---
    {
        auto ctx = b_t_ctx();
        Value info = course->real_extract(
            "https://www.pluralsight.com/courses/"
            "angularjs-get-started",
            ctx);
        CHECK_EQ(b_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(b_t_str(info, "id"),
                 std::string("angularjs-get-started"));
        CHECK_EQ(b_t_str(info, "title"),
                 std::string("AngularJS: Get Started"));
        CHECK_EQ(b_t_str(info, "description"),
                 std::string("Course desc"));
        // 2 + 1 clips; authorless module skipped.
        CHECK_EQ(b_t_arr(info, "entries"), size_t(3));
        const Value& e0 = b_t_at(info, "entries", 0);
        const Value& e2 = b_t_at(info, "entries", 2);
        CHECK_EQ(b_t_str(e0, "_type"), std::string("url_transparent"));
        CHECK_EQ(b_t_str(e0, "ie_key"), std::string("Pluralsight"));
        CHECK_EQ(b_t_str(e0, "url"),
                 std::string("https://app.pluralsight.com/player?"
                             "author=alice&clip=0&course="
                             "angularjs-get-started&mode=live&name=mod1"));
        CHECK_EQ(b_t_str(e0, "chapter"), std::string("Module One"));
        CHECK_EQ(b_t_num(e0, "chapter_number"), 1.0);
        CHECK(!b_t_has(e0, "chapter_id"));
        CHECK_EQ(b_t_num(e2, "chapter_number"), 2.0);
        CHECK_EQ(b_t_str(e2, "chapter_id"), std::string("ref-2"));
    }
}

#ifdef BATCH5_B_STANDALONE_MAIN
int main() {
    test_batch5_b();
    return test_finish("batch5_b");
}
#endif

// DRAFT tests for batch5 part C: peertube.py + pinterest.py +
// radiko.py + redbee.py. Canned fixtures only; no real site is
// contacted. Fixtures/expected values mirror
// batch5_draft_c_oracle.py.
//
// Coordinator: paste into the batch5 test file as a
// self-contained section (all names c_-prefixed to avoid
// collisions with other parts) and call test_batch5_c() from
// main(). Registration order IS load-bearing for one pair
// (Pinterest before PinterestCollection; see
// batch5_draft_c.cpp header), and the dispatch checks pin the
// registration set/order.
// Include list (already included below for standalone use;
// duplicate includes are harmless when concatenated):
//   <algorithm> <functional> <memory> <string> <vector>
//   "extractor_base.hpp" "test_common.hpp" "utils_errors.hpp"
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH5_C_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch5_draft_c.cpp batch5_draft_c_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o ./test_batch5_c_bin
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch5_draft_c.cpp (coordinator: group header).
void register_batch5_c_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool c_t_contains(const std::string& s,
                         const std::string& sub) {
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
static const Value& c_t_at(const Value& v, const char* k,
                           size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log ("url|vid=..|data=..|q:k=v,..|h:k=v,..") +
// warnings (reset by c_t_ctx()).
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
static std::string c_t_seen_first(const std::string& sub) {
    for (const auto& u : c_seen)
        if (c_t_contains(u, sub)) return u;
    return "";
}

static const char* kCMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
    "https://cdn.example.com/hls/720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\n"
    "https://cdn.example.com/hls/360.m3u8\n";

static const char* kCMpd =
    "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
    "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" "
    "mediaPresentationDuration=\"PT60S\" type=\"static\">\n"
    "  <Period id=\"p0\" duration=\"PT60S\">\n"
    "    <AdaptationSet mimeType=\"video/mp4\" "
    "contentType=\"video\">\n"
    "      <Representation id=\"v720\" bandwidth=\"2500000\" "
    "width=\"1280\" height=\"720\" codecs=\"avc1.64001f\">\n"
    "        <BaseURL>https://cdn.example.com/full.mp4</BaseURL>\n"
    "      </Representation>\n"
    "    </AdaptationSet>\n"
    "    <AdaptationSet mimeType=\"text/vtt\" contentType=\"text\" "
    "lang=\"en\">\n"
    "      <Representation id=\"sub-en\" bandwidth=\"1000\">\n"
    "        <BaseURL>https://cdn.example.com/subs/en.vtt"
    "</BaseURL>\n"
    "      </Representation>\n"
    "    </AdaptationSet>\n"
    "  </Period>\n"
    "</MPD>\n";

static const char* kCIsm =
    "<SmoothStreamingMedia MajorVersion=\"2\" MinorVersion=\"0\" "
    "Duration=\"600000000\" TimeScale=\"10000000\">\n"
    "  <StreamIndex Type=\"audio\" "
    "Url=\"QualityLevels({bitrate})/Fragments(audio={start time})\" "
    "Name=\"audio\" Language=\"en\">\n"
    "    <QualityLevel Index=\"0\" Bitrate=\"128000\" "
    "FourCC=\"AACL\" SamplingRate=\"48000\" Channels=\"2\" "
    "CodecPrivateData=\"1190\"/>\n"
    "    <c t=\"0\" d=\"20000000\"/>\n"
    "    <c d=\"20000000\" r=\"1\"/>\n"
    "  </StreamIndex>\n"
    "</SmoothStreamingMedia>";

// RTBF embed page: data-media JSON with entity-escaped quotes,
// as the real page serves it.
static std::string c_t_media_page(const std::string& json) {
    std::string escaped;
    for (char c : json) {
        if (c == '"') escaped += "&quot;";
        else if (c == '&') escaped += "&amp;";
        else escaped += c;
    }
    return "<html><body><div data-media=\"" + escaped +
           "\"></div></body></html>";
}

// PeerTube playlist page with n entries (flat or nested form).
static std::string c_t_playlist_page(const std::string& prefix,
                                     int n, bool nested = false) {
    std::string out = "{\"data\":[";
    for (int i = 0; i < n; ++i) {
        if (i) out += ",";
        std::string id = prefix + std::to_string(i);
        std::string title = "Video " + id;
        if (nested)
            out += "{\"video\":{\"shortUUID\":\"" + id +
                   "\",\"name\":\"" + title + "\"}}";
        else
            out += "{\"shortUUID\":\"" + id + "\",\"name\":\"" +
                   title + "\"}";
    }
    return out + "]}";
}

static ExtractContext c_t_ctx(
    const Value& params = Value::object({})) {
    c_seen.clear();
    c_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        std::string log = u + "|vid=" + req.video_id.value_or("");
        if (req.data) log += "|data=" + *req.data;
        for (const auto& [k, v] : req.query)
            log += "|q:" + k + "=" + v;
        for (const auto& [k, v] : req.headers)
            log += "|h:" + k + "=" + v;
        c_seen.push_back(log);
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return c_t_contains(u, sub);
        };
        auto query = [&](const char* key) -> std::string {
            auto it = req.query.find(key);
            return it == req.query.end() ? "" : it->second;
        };
        auto header = [&](const char* key) -> std::string {
            auto it = req.headers.find(key);
            return it == req.headers.end() ? "" : it->second;
        };

        // --- shared manifests ---
        if (has("cdn.example.com/hls/master.m3u8") ||
            has("cdn.example.com/hls/live.m3u8") ||
            has("cdn.example.com/pin/master.m3u8") ||
            (has("smartstream.ne.jp") && has("playlist.m3u8")) ||
            (has("radiko-cf.com") && has("playlist.m3u8")))
            return mk(kCMasterM3u8);
        if (has("cdn.example.com/manifest.mpd") ||
            has("cdn.example.com/rtbf.mpd"))
            return mk(kCMpd);
        if (has("cdn.example.com/manifest.ism"))
            return mk(kCIsm);

        // --- peertube API ---
        if (has("framatube.org/api/v1/videos/"
                "9c9de5e8-0a1e-484a-b099-e80766180a6d/captions"))
            return mk(
                "{\"data\":["
                "{\"language\":{\"id\":\"fr\"},\"captionPath\":"
                "\"/lazy-static/captions/fr.vtt\"},"
                "{\"language\":{\"id\":\"en\"},\"captionPath\":"
                "\"https://cdn.example.com/en.vtt\"},"
                "{\"captionPath\":"
                "\"/lazy-static/captions/none.vtt\"},"
                "{\"language\":{\"id\":\"de\"}}]}");
        if (has("framatube.org/api/v1/videos/"
                "9c9de5e8-0a1e-484a-b099-e80766180a6d/"))
            return mk(
                "{\"name\":\"Peer Title\","
                "\"description\":\"Short desc\","
                "\"thumbnailPath\":"
                "\"/lazy-static/thumbnails/abc.jpg\","
                "\"publishedAt\":\"2020-09-09T10:00:00.000Z\","
                "\"account\":{\"displayName\":\"Alice\",\"id\":42,"
                "\"url\":\"https://framatube.org/accounts/alice\"},"
                "\"channel\":{\"displayName\":\"Alice Channel\","
                "\"id\":7,\"url\":"
                "\"https://framatube.org/video-channels/alice\"},"
                "\"category\":{\"label\":\"Music\"},"
                "\"language\":{\"id\":\"en\"},"
                "\"licence\":{\"label\":\"CC BY\"},"
                "\"duration\":123,\"views\":1000,\"likes\":50,"
                "\"dislikes\":2,\"nsfw\":true,\"tags\":[\"a\",\"b\"],"
                "\"files\":["
                "{\"fileUrl\":\"https://cdn.example.com/v-720.mp4\","
                "\"size\":720000,\"fps\":30,"
                "\"resolution\":{\"label\":\"720p\"}},"
                "{\"fileUrl\":\"https://cdn.example.com/v-0.mp4\","
                "\"size\":1000,\"fps\":30,"
                "\"resolution\":{\"label\":\"0p\"}},"
                "{\"fileUrl\":\"not a url\","
                "\"resolution\":{\"label\":\"360p\"}}],"
                "\"streamingPlaylists\":[{"
                "\"playlistUrl\":"
                "\"https://cdn.example.com/hls/master.m3u8\","
                "\"files\":[{"
                "\"fileUrl\":\"https://cdn.example.com/v-360.mp4\","
                "\"size\":360000,\"fps\":25,"
                "\"resolution\":{\"label\":\"360p\"}}]}]}");
        if (has("example.org/api/v1/videos/"))
            return mk(
                "{\"name\":\"Live Peer\",\"streamingPlaylists\":[{"
                "\"playlistUrl\":"
                "\"https://cdn.example.com/hls/live.m3u8\"}]}");
        if (has("framatube.org/api/v1/videos/"
                "11111111-1111-4111-8111-111111111111/description"))
            return mk("{\"description\":\"Full desc\"}");
        if (has("framatube.org/api/v1/videos/"
                "11111111-1111-4111-8111-111111111111/captions"))
            return mk("{}");
        if (has("framatube.org/api/v1/videos/"
                "11111111-1111-4111-8111-111111111111/")) {
            std::string desc(260, 'x');
            return mk("{\"name\":\"Long\",\"description\":\"" +
                      desc + "\"}");
        }
        if (has("peertube.debian.social/api/v1/video-playlists/"
                "hFdJoTuyhNJVa1cDWd1d12/videos")) {
            if (has("start=30&"))
                return mk(c_t_playlist_page("n", 2, true));
            return mk(c_t_playlist_page("v", 30));
        }
        if (has("peertube.debian.social/api/v1/video-playlists/"
                "hFdJoTuyhNJVa1cDWd1d12"))
            return mk(
                "{\"displayName\":\"Richard Stallman\","
                "\"description\":\"Talks\","
                "\"createdAt\":\"2020-09-09T10:00:00.000Z\","
                "\"ownerAccount\":{\"name\":\"debianbrazilteam\","
                "\"id\":1522},"
                "\"thumbnailPath\":\"/thumb.jpg\"}");
        if (has("peertube2.cpy.re/api/v1/accounts/chocobozzz/videos"))
            return mk(c_t_playlist_page("a", 1));
        if (has("peertube2.cpy.re/api/v1/accounts/chocobozzz"))
            return mk(
                "{\"displayName\":\"chocobozzz\",\"id\":37855}");
        if (has("framatube.org/api/v1/video-playlists/endless/videos"))
            return mk(c_t_playlist_page("e", 30));
        if (has("framatube.org/api/v1/video-playlists/endless"))
            return mk("{\"displayName\":\"Endless\"}");
        if (has("framatube.org/api/v1/video-channels/"))
            return std::nullopt;  // playlist info failure

        // --- pinterest API ---
        if (has("pinterest.com/resource/PinResource/get/")) {
            std::string data = query("data");
            auto pin = [&](const std::string& body) {
                return mk("{\"resource_response\":{\"data\":" +
                          body + "}}");
            };
            if (c_t_contains(data, "664281013778109217"))
                return pin(
                    "{\"id\":\"664281013778109217\","
                    "\"title\":\"  Origami  \","
                    "\"seo_description\":\"SEO desc\","
                    "\"description\":\"Plain desc\","
                    "\"created_at\":\"2020-06-25T12:00:22Z\","
                    "\"images\":{"
                    "\"orig\":{\"url\":"
                    "\"https://img.example.com/orig.jpg\","
                    "\"width\":736,\"height\":1000},"
                    "\"bad\":{\"url\":\"not a url\"},"
                    "\"small\":{\"url\":"
                    "\"https://img.example.com/small.jpg\"}},"
                    "\"closeup_attribution\":"
                    "{\"full_name\":\"Bob\",\"id\":12345},"
                    "\"repin_count\":10,\"comment_count\":3,"
                    "\"pin_join\":{\"visual_annotation\":"
                    "[\"paper\",\"craft\"]},"
                    "\"hashtags\":[\"#origami\"],"
                    "\"domain\":\"uploaded by user\","
                    "\"embed\":{\"src\":"
                    "\"https://player.example.com/embed/1\"},"
                    "\"videos\":{\"video_list\":{"
                    "\"V_HLSV3_MOBILE\":{\"url\":"
                    "\"https://cdn.example.com/pin/master.m3u8\","
                    "\"duration\":57700},"
                    "\"V_720P\":{\"url\":"
                    "\"https://cdn.example.com/pin/720.mp4\","
                    "\"width\":720,\"height\":1280,"
                    "\"duration\":57000},"
                    "\"V_720P_DUP\":{\"url\":"
                    "\"https://cdn.example.com/pin/720.mp4\","
                    "\"duration\":999000}}}}");
            if (c_t_contains(data, "\"222\""))
                return pin(
                    "{\"id\":\"222\",\"grid_title\":\"Story\","
                    "\"description\":\"Story desc\","
                    "\"domain\":\"uploaded by user\","
                    "\"videos\":{\"video_list\":{}},"
                    "\"story_pin_data\":{\"pages\":["
                    "{\"blocks\":[{\"video\":"
                    "{\"video_list\":{}}}]},"
                    "{\"blocks\":[{\"video\":{\"video_list\":{"
                    "\"V_480P\":{\"url\":"
                    "\"https://cdn.example.com/s/480.mp4\","
                    "\"duration\":14900}}}}]}]}}");
            if (c_t_contains(data, "\"333\""))
                return pin(
                    "{\"id\":\"333\",\"title\":\"\","
                    "\"domain\":\"example.com\","
                    "\"embed\":{\"src\":"
                    "\"https://player.example.com/embed/333\"}}");
            if (c_t_contains(data, "\"444\""))
                return pin(
                    "{\"id\":\"444\",\"title\":\"Uploaded\","
                    "\"domain\":\"Uploaded By User\","
                    "\"embed\":{\"src\":"
                    "\"https://player.example.com/embed/444\"},"
                    "\"videos\":{\"video_list\":{\"V_360P\":{"
                    "\"url\":\"https://cdn.example.com/u/360.mp4\","
                    "\"duration\":5000}}}}");
            if (c_t_contains(data, "\"555\""))
                return mk("{\"resource_response\":{}}");
            return std::nullopt;
        }
        if (has("pinterest.com/resource/BoardResource/get/")) {
            std::string data = query("data");
            if (c_t_contains(data, "cool-diys"))
                return mk(
                    "{\"resource_response\":{\"data\":"
                    "{\"id\":\"585890301462791043\","
                    "\"name\":\"cool diys\"}}}");
            if (c_t_contains(data, "endless"))
                return mk(
                    "{\"resource_response\":{\"data\":"
                    "{\"id\":\"999\",\"name\":\"Endless\"}}}");
            return std::nullopt;
        }
        if (has("pinterest.com/resource/BoardFeedResource/get/")) {
            std::string data = query("data");
            if (c_t_contains(data, "\"999\""))
                return mk(
                    "{\"resource_response\":{\"data\":[],"
                    "\"bookmark\":\"BM\"}}");
            if (c_t_contains(data, "BM1"))
                return mk(
                    "{\"resource_response\":{\"data\":["
                    "{\"type\":\"pin\",\"id\":\"3\","
                    "\"title\":\"Three\","
                    "\"domain\":\"uploaded by user\","
                    "\"videos\":{\"video_list\":{\"V_360P\":{"
                    "\"url\":\"https://cdn.example.com/b/3.mp4\","
                    "\"duration\":3000}}}}],"
                    "\"bookmark\":null}}");
            return mk(
                "{\"resource_response\":{\"data\":["
                "{\"type\":\"pin\",\"id\":\"1\",\"title\":\"One\","
                "\"domain\":\"uploaded by user\","
                "\"videos\":{\"video_list\":{\"V_360P\":{"
                "\"url\":\"https://cdn.example.com/b/1.mp4\","
                "\"duration\":1000}}}},"
                "{\"type\":\"story\",\"id\":\"x\"},"
                "{\"type\":\"pin\",\"id\":\"2\","
                "\"domain\":\"example.com\","
                "\"embed\":{\"src\":"
                "\"https://player.example.com/embed/2\"}}],"
                "\"bookmark\":\"BM1\"}}");
        }

        // --- radiko ---
        if (has("radiko.jp/v2/api/auth_check"))
            return mk(header("X-Radiko-AuthToken") ==
                              "PLACEHOLDER_TOKEN"
                          ? "OK"
                          : "NG");
        if (has("radiko.jp/v2/api/auth1"))
            return mk("");
        if (has("radiko.jp/v3/program/station/weekly/QRR.xml"))
            return mk(
                "<radiko><stations><station><name>QRR Name</name>"
                "<progs>"
                "<prog ft=\"20210425100000\" "
                "to=\"20210425110000\">"
                "<title>Morning Show</title>"
                "<info>&lt;p&gt;Info &amp;amp; more&lt;/p&gt;"
                "</info>"
                "<pfm>Alice／Bob、Carol　Dave, Erin，Frank/Grace "
                "</pfm></prog>"
                "<prog ft=\"20210425110000\" "
                "to=\"20210425120000\">"
                "<title>Noon Show</title></prog>"
                "</progs></station></stations></radiko>");
        if (has("radiko.jp/v3/program/station/weekly/FMT.xml"))
            return mk(
                "<radiko><stations><station><name>FMT Name</name>"
                "<progs>"
                "<prog ft=\"20000101000000\" "
                "to=\"20990101000000\">"
                "<title>Live Show</title><info>Live info</info>"
                "<pfm>Host</pfm></prog>"
                "</progs></station></stations></radiko>");
        if (has("radiko.jp/v3/program/station/weekly/"))
            return mk(
                "<radiko><stations><station><name>Other</name>"
                "<progs><prog ft=\"20000101000000\" "
                "to=\"20000101010000\"><title>Old</title></prog>"
                "</progs></station></stations></radiko>");
        if (has("radiko.jp/v3/station/stream/pc_html5/QRR.xml"))
            return mk(
                "<urls>"
                "<url timefree=\"0\"><playlist_create_url>"
                "https://c-radiko.smartstream.ne.jp/qrr/"
                "playlist.m3u8</playlist_create_url></url>"
                "<url timefree=\"1\"><playlist_create_url>"
                "https://c-rpaa.smartstream.ne.jp/qrr/"
                "playlist.m3u8</playlist_create_url></url>"
                "<url timefree=\"1\"><playlist_create_url>"
                "https://rd-wowza-radiko.radiko-cf.com/qrr/"
                "playlist.m3u8</playlist_create_url></url>"
                "<url timefree=\"1\"><playlist_create_url>"
                "https://rd-wowza-radiko.radiko-cf.com/qrr/"
                "playlist.m3u8</playlist_create_url></url>"
                "<url timefree=\"1\"><playlist_create_url>"
                "https://c-radiko.smartstream.ne.jp/qrr/"
                "playlist.m3u8</playlist_create_url></url>"
                "</urls>");
        if (has("radiko.jp/v3/station/stream/pc_html5/FMT.xml"))
            return mk(
                "<urls>"
                "<url timefree=\"0\"><playlist_create_url>"
                "https://c-radiko.smartstream.ne.jp/fmt/"
                "playlist.m3u8</playlist_create_url></url>"
                "<url timefree=\"0\"><playlist_create_url>"
                "https://rd-wowza-radiko.radiko-cf.com/fmt/"
                "playlist.m3u8</playlist_create_url></url>"
                "<url timefree=\"1\"><playlist_create_url>"
                "https://c-rpaa.smartstream.ne.jp/fmt/"
                "playlist.m3u8</playlist_create_url></url>"
                "</urls>");

        // --- redbee ---
        if (has("exposure.api.redbee.live") &&
            has("/auth/anonymous"))
            return mk(
                "{\"sessionToken\":\"PLACEHOLDER_SESSION\"}");
        if (has("exposure.api.redbee.live") &&
            has("/auth/gigyaLogin"))
            return mk(
                "{\"sessionToken\":\"PLACEHOLDER_SESSION2\"}");
        if (has("/entitlement/c1e9d44d-fd6c-4263-b50f-"
                "97ed26cc998b/play"))
            return mk(
                "{\"formats\":["
                "{\"format\":\"DASH\",\"mediaLocator\":"
                "\"https://cdn.example.com/manifest.mpd\"},"
                "{\"format\":\"HLS\",\"drm\":true,"
                "\"mediaLocator\":"
                "\"https://cdn.example.com/hls/master.m3u8\"},"
                "{\"format\":\"SMOOTHSTREAMING\","
                "\"mediaLocator\":"
                "\"https://cdn.example.com/manifest.ism\"},"
                "{\"format\":\"UNKNOWN\",\"mediaLocator\":"
                "\"https://cdn.example.com/x.bin\"},"
                "{\"format\":\"HLS\"}]}");
        if (has("/entitlement/") && has("/play"))
            return mk(
                "{\"formats\":[{\"format\":\"HLS\","
                "\"mediaLocator\":"
                "\"https://cdn.example.com/hls/master.m3u8\"}]}");
        if (has("parliamentlive.tv/Event/GetShareVideo/"
                "c1e9d44d-fd6c-4263-b50f-97ed26cc998b"))
            return mk(
                "{\"event\":{\"title\":\"Home Affairs\","
                "\"publishedStartTime\":"
                "\"2014-03-18T09:44:32.000Z\"},"
                "\"thumbnailUrl\":"
                "\"https://img.example.com/parl.jpg\"}");
        if (has("parliamentlive.tv/Event/GetShareVideo/"))
            return std::nullopt;
        if (has("login.rtbf.be/accounts.getJWT"))
            return mk("{\"id_token\":\"PLACEHOLDER_JWT2\"}");
        if (has("rtbf.be/auvio/embed/")) {
            std::string id = query("id");
            if (id == "1921274")
                return mk(c_t_media_page(
                    "{\"subtitle\":\"Diables\",\"title\":\"T\","
                    "\"description\":\"  (du 25/04/2014)  \","
                    "\"thumbnail\":"
                    "\"https://img.example.com/rtbf.jpg\","
                    "\"realDuration\":3099.54,"
                    "\"liveFrom\":1398456300,"
                    "\"programLabel\":\"Series X\","
                    "\"isLive\":false,\"drm\":true,"
                    "\"urlHls\":"
                    "\"https://cdn.example.com/hls/master.m3u8\","
                    "\"url\":\"https://rtbf-vod.example.com/geo/"
                    "drm/movie-720p.mp4\","
                    "\"urlDash\":"
                    "\"https://cdn.example.com/rtbf.mpd\","
                    "\"urlAudio\":"
                    "\"https://cdn.example.com/audio.mp3\","
                    "\"tracks\":{"
                    "\"fr\":{\"url\":"
                    "\"https://cdn.example.com/fr.vtt\","
                    "\"lang\":\"fr\"},"
                    "\"x\":{\"url\":"
                    "\"https://cdn.example.com/x.vtt\"}}}"));
            if (id == "2057442")
                return mk(c_t_media_page(
                    "{\"title\":\"Sources\",\"sources\":{"
                    "\"mobile\":"
                    "\"https://cdn.example.com/v-240p.mp4\","
                    "\"web\":\"https://rtbf-vod.example.com/geo/"
                    "drm/v-480p.mp4\","
                    "\"high\":"
                    "\"https://cdn.example.com/v-720p.mp4\"}}"));
            if (id == "111")
                return mk(c_t_media_page(
                    "{\"provider\":\"VIMEO\",\"url\":"
                    "\"https://vimeo.com/111\"}"));
            if (id == "222")
                return mk(c_t_media_page(
                    "{\"error\":\"gone\"}"));
            if (id == "333")
                return mk(
                    "<div id=\"js-error-expired\" "
                    "class=\"error\">ended</div>");
            if (id == "444")
                return mk(
                    "<div id=\"js-sso-connect\" "
                    "class=\"box\">login</div>");
            if (id == "555")
                return mk(
                    "<div id=\"js-error-expired\" "
                    "class=\"error hidden\">x</div>");
            if (id == "666" || id == "777" || id == "999")
                return mk(c_t_media_page(
                    "{\"title\":\"Fallback\"}"));
            if (id == "888")
                return mk(c_t_media_page(
                    "{\"title\":\"Live RTBF\",\"isLive\":true,"
                    "\"urlHls\":"
                    "\"https://cdn.example.com/hls/master.m3u8\","
                    "\"urlDash\":"
                    "\"https://cdn.example.com/rtbf.mpd\"}"));
            if (id == "1212")
                return mk(c_t_media_page(
                    "{\"title\":\"MPD\",\"drm\":false,"
                    "\"urlDash\":"
                    "\"https://cdn.example.com/rtbf.mpd\"}"));
            if (id == "1313")
                return mk(c_t_media_page(
                    "{\"title\":\"MPD DRM\",\"drm\":true,"
                    "\"urlDash\":"
                    "\"https://cdn.example.com/rtbf.mpd\"}"));
            return std::nullopt;
        }
        return std::nullopt;
    };
    return make_context(
        fetch, params,
        [](const std::string& w) { c_warnings.push_back(w); });
}

static std::vector<std::shared_ptr<InfoExtractor>>
c_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_batch5_c_extractors(out);
    return out;
}
static InfoExtractor* c_t_find(
    std::vector<std::shared_ptr<InfoExtractor>>& extractors,
    const std::string& key) {
    for (auto& e : extractors)
        if (e->ie_key() == key) return e.get();
    return nullptr;
}
static std::string c_t_dispatch(
    std::vector<std::shared_ptr<InfoExtractor>>& extractors,
    const std::string& url) {
    for (auto& e : extractors)
        if (e->suitable(url)) return e->ie_key();
    return "";
}

void test_batch5_c() {
    auto extractors = c_t_extractors();

    // Registration set/order (Pinterest before
    // PinterestCollection is load-bearing).
    CHECK_EQ(extractors.size(), size_t(8));
    const char* order[] = {"PeerTube",   "PeerTubePlaylist",
                           "Pinterest",  "PinterestCollection",
                           "Radiko",     "RadikoRadio",
                           "ParliamentLiveUK", "RTBF"};
    for (size_t i = 0; i < extractors.size() && i < 8; ++i)
        CHECK_EQ(extractors[i]->ie_key(), std::string(order[i]));
    CHECK(!c_t_find(extractors, "RTBF")->working());
    CHECK(c_t_find(extractors, "PeerTube")->working());

    // Dispatch (oracle cases).
    CHECK_EQ(c_t_dispatch(extractors,
                          "https://framatube.org/videos/watch/"
                          "9c9de5e8-0a1e-484a-b099-e80766180a6d"),
             std::string("PeerTube"));
    CHECK_EQ(c_t_dispatch(extractors,
                          "peertube:example.org:"
                          "9c9de5e8-0a1e-484a-b099-e80766180a6d"),
             std::string("PeerTube"));
    CHECK_EQ(c_t_dispatch(extractors,
                          "https://peertube.debian.social/w/p/"
                          "hFdJoTuyhNJVa1cDWd1d12"),
             std::string("PeerTubePlaylist"));
    CHECK_EQ(c_t_dispatch(extractors,
                          "https://peertube2.cpy.re/a/chocobozzz/"
                          "videos"),
             std::string("PeerTubePlaylist"));
    CHECK_EQ(c_t_dispatch(extractors,
                          "https://www.pinterest.com/pin/"
                          "664281013778109217/"),
             std::string("Pinterest"));
    CHECK_EQ(c_t_dispatch(extractors,
                          "https://pinterest.co.uk/pin/slug--123"),
             std::string("Pinterest"));
    CHECK_EQ(c_t_dispatch(extractors,
                          "https://www.pinterest.ca/mashal0407/"
                          "cool-diys/"),
             std::string("PinterestCollection"));
    CHECK_EQ(c_t_dispatch(extractors,
                          "https://radiko.jp/#!/ts/QRR/"
                          "20210425101300"),
             std::string("Radiko"));
    CHECK_EQ(c_t_dispatch(extractors,
                          "https://radiko.jp/#!/live/JOAK-FM"),
             std::string("RadikoRadio"));
    CHECK_EQ(c_t_dispatch(extractors,
                          "http://parliamentlive.tv/event/index/"
                          "3f24936f-130f-40bf-9a5d-b3d6479da6a4"),
             std::string("ParliamentLiveUK"));
    CHECK_EQ(c_t_dispatch(extractors,
                          "https://www.rtbf.be/auvio/direct_x?"
                          "lid=134775"),
             std::string("RTBF"));
    CHECK_EQ(c_t_dispatch(extractors,
                          "https://example.com/videos/watch/"
                          "9c9de5e8-0a1e-484a-b099-e80766180a6d"),
             std::string(""));
    // The pin URL also matches the collection pattern, but
    // PinterestCollectionIE.suitable() yields to PinterestIE
    // upstream, so it is not suitable; _match_id() does not
    // consult suitable() and still captures the pin id.
    CHECK(!c_t_find(extractors, "PinterestCollection")
               ->suitable("https://www.pinterest.com/pin/123/"));
    CHECK_EQ(c_t_find(extractors, "PinterestCollection")
                 ->match_id("https://www.pinterest.com/pin/123/")
                 .value_or(""),
             std::string("123"));

    // ---- PeerTube video ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "PeerTube")
                         ->real_extract(
                             "https://framatube.org/videos/watch/"
                             "9c9de5e8-0a1e-484a-b099-e80766180a6d",
                             ctx);
        CHECK_EQ(c_t_str(info, "id"),
                 std::string("9c9de5e8-0a1e-484a-b099-"
                             "e80766180a6d"));
        CHECK_EQ(c_t_str(info, "title"),
                 std::string("Peer Title"));
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("Short desc"));
        CHECK_EQ(c_t_str(info, "thumbnail"),
                 std::string("https://framatube.org/lazy-static/"
                             "thumbnails/abc.jpg"));
        CHECK_EQ(c_t_num(info, "timestamp"), 1599645600.0);
        CHECK_EQ(c_t_str(info, "uploader"), std::string("Alice"));
        CHECK_EQ(c_t_str(info, "uploader_id"), std::string("42"));
        CHECK_EQ(c_t_str(info, "channel"),
                 std::string("Alice Channel"));
        CHECK_EQ(c_t_str(info, "channel_id"), std::string("7"));
        CHECK_EQ(c_t_str(info, "language"), std::string("en"));
        CHECK_EQ(c_t_str(info, "license"), std::string("CC BY"));
        CHECK_EQ(c_t_num(info, "duration"), 123.0);
        CHECK_EQ(c_t_num(info, "view_count"), 1000.0);
        CHECK_EQ(c_t_num(info, "like_count"), 50.0);
        CHECK_EQ(c_t_num(info, "dislike_count"), 2.0);
        // Upstream `nsfw is bool` bug: age_limit always absent.
        CHECK(!c_t_has(info, "age_limit"));
        CHECK_EQ(c_t_arr(info, "tags"), size_t(2));
        CHECK_EQ(c_t_arr(info, "categories"), size_t(1));
        CHECK(info.find("categories")->as_array()[0].as_string() ==
              "Music");
        CHECK(!c_t_bool(info, "is_live"));
        CHECK_EQ(c_t_str(info, "webpage_url"),
                 std::string("https://framatube.org/videos/watch/"
                             "9c9de5e8-0a1e-484a-b099-"
                             "e80766180a6d"));
        CHECK(c_t_has(info, "http_headers"));
        CHECK(info.find("http_headers")->as_object().empty());
        // No subtitle params: {} and no captions request.
        CHECK(c_t_has(info, "subtitles"));
        CHECK(info.find("subtitles")->as_object().empty());
        CHECK(!c_t_seen_any("captions"));
        // Formats: m3u8 (2) first, then files 720p/0p/360p.
        CHECK_EQ(c_t_arr(info, "formats"), size_t(5));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 2), "format_id"),
                 std::string("720p"));
        CHECK_EQ(c_t_num(c_t_at(info, "formats", 2), "height"),
                 720.0);
        CHECK_EQ(c_t_num(c_t_at(info, "formats", 2), "filesize"),
                 720000.0);
        CHECK_EQ(c_t_num(c_t_at(info, "formats", 2), "fps"), 30.0);
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 3), "vcodec"),
                 std::string("none"));
        CHECK(!c_t_has(c_t_at(info, "formats", 3), "fps"));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 4), "format_id"),
                 std::string("360p"));
    }
    // PeerTube live-only via peertube:<host>: form.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "PeerTube")
                         ->real_extract(
                             "peertube:example.org:"
                             "9c9de5e8-0a1e-484a-b099-"
                             "e80766180a6d",
                             ctx);
        CHECK_EQ(c_t_str(info, "title"), std::string("Live Peer"));
        CHECK(c_t_bool(info, "is_live"));
        CHECK_EQ(c_t_arr(info, "formats"), size_t(2));
        CHECK(!c_t_has(info, "description"));
        CHECK(!c_t_has(info, "categories"));
    }
    // PeerTube subtitles + videopassword header.
    {
        Value params = Value::object(
            {{"writesubtitles", Value(true)},
             {"videopassword", Value("PLACEHOLDER_PASSWORD")}});
        auto ctx = c_t_ctx(params);
        Value info = c_t_find(extractors, "PeerTube")
                         ->real_extract(
                             "https://framatube.org/videos/watch/"
                             "9c9de5e8-0a1e-484a-b099-e80766180a6d",
                             ctx);
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->is_object());
        CHECK_EQ(c_t_arr(*subs, "fr"), size_t(1));
        CHECK_EQ(c_t_arr(*subs, "en"), size_t(2));
        CHECK_EQ(c_t_str(c_t_at(*subs, "fr", 0), "url"),
                 std::string("https://framatube.org/lazy-static/"
                             "captions/fr.vtt"));
        CHECK(c_t_seen_any(
            "h:x-peertube-video-password=PLACEHOLDER_PASSWORD"));
        CHECK_EQ(c_t_str(*info.find("http_headers"),
                         "x-peertube-video-password"),
                 std::string("PLACEHOLDER_PASSWORD"));
    }
    // PeerTube long description refetch; unusable captions
    // payload drops subtitles.
    {
        Value params =
            Value::object({{"writesubtitles", Value(true)}});
        auto ctx = c_t_ctx(params);
        Value info = c_t_find(extractors, "PeerTube")
                         ->real_extract(
                             "https://framatube.org/videos/watch/"
                             "11111111-1111-4111-8111-"
                             "111111111111",
                             ctx);
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("Full desc"));
        CHECK(!c_t_has(info, "subtitles"));
        CHECK(c_t_seen_any("/description"));
    }
    // PeerTube playlist (w/p): 30 + 2 nested entries.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "PeerTubePlaylist")
                         ->real_extract(
                             "https://peertube.debian.social/w/p/"
                             "hFdJoTuyhNJVa1cDWd1d12",
                             ctx);
        CHECK_EQ(c_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(c_t_str(info, "id"),
                 std::string("hFdJoTuyhNJVa1cDWd1d12"));
        CHECK_EQ(c_t_str(info, "title"),
                 std::string("Richard Stallman"));
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("Talks"));
        CHECK_EQ(c_t_num(info, "timestamp"), 1599645600.0);
        CHECK_EQ(c_t_str(info, "channel"),
                 std::string("debianbrazilteam"));
        CHECK_EQ(c_t_str(info, "channel_id"),
                 std::string("1522"));
        CHECK_EQ(c_t_str(info, "thumbnail"),
                 std::string("https://peertube.debian.social/"
                             "thumb.jpg"));
        CHECK_EQ(c_t_arr(info, "entries"), size_t(32));
        const Value& first = c_t_at(info, "entries", 0);
        CHECK_EQ(c_t_str(first, "_type"), std::string("url"));
        CHECK_EQ(c_t_str(first, "ie_key"),
                 std::string("PeerTube"));
        CHECK_EQ(c_t_str(first, "url"),
                 std::string("https://peertube.debian.social/w/"
                             "v0"));
        CHECK_EQ(c_t_str(first, "title"),
                 std::string("Video v0"));
        const Value& last = c_t_at(info, "entries", 31);
        CHECK_EQ(c_t_str(last, "id"), std::string("n1"));
        CHECK(c_t_seen_any("start=0&count=30"));
        CHECK(c_t_seen_any("start=30&count=30"));
    }
    // PeerTube account playlist: thumbnail '' fallback,
    // channel/channel_id from displayName/id.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "PeerTubePlaylist")
                         ->real_extract(
                             "https://peertube2.cpy.re/a/chocobozzz/"
                             "videos",
                             ctx);
        CHECK_EQ(c_t_str(info, "title"),
                 std::string("chocobozzz"));
        CHECK_EQ(c_t_str(info, "channel"),
                 std::string("chocobozzz"));
        CHECK_EQ(c_t_str(info, "channel_id"),
                 std::string("37855"));
        CHECK(c_t_has(info, "thumbnail"));
        CHECK_EQ(c_t_str(info, "thumbnail"), std::string(""));
        CHECK_EQ(c_t_arr(info, "entries"), size_t(1));
    }
    // PeerTube playlist info failure and pagination cap.
    {
        auto ctx = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "PeerTubePlaylist")
                         ->real_extract(
                             "https://framatube.org/c/"
                             "bf54d359-cfad-4935-9d45-"
                             "9d6be93f63e8/videos",
                             ctx));
        auto ctx2 = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "PeerTubePlaylist")
                         ->real_extract(
                             "https://framatube.org/w/p/endless",
                             ctx2));
        CHECK_EQ(c_t_seen_count("/videos?sort="), 1000);
    }

    // ---- Pinterest pin ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "Pinterest")
                         ->real_extract(
                             "https://www.pinterest.com/pin/"
                             "664281013778109217/",
                             ctx);
        CHECK_EQ(c_t_str(info, "id"),
                 std::string("664281013778109217"));
        CHECK_EQ(c_t_str(info, "title"), std::string("Origami"));
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("SEO desc"));
        CHECK_EQ(c_t_num(info, "timestamp"), 1593086422.0);
        CHECK_EQ(c_t_arr(info, "thumbnails"), size_t(2));
        CHECK_EQ(c_t_num(c_t_at(info, "thumbnails", 0), "width"),
                 736.0);
        CHECK(!c_t_has(c_t_at(info, "thumbnails", 1), "width"));
        CHECK_EQ(c_t_str(info, "uploader"), std::string("Bob"));
        CHECK_EQ(c_t_str(info, "uploader_id"),
                 std::string("12345"));
        CHECK_EQ(c_t_num(info, "repost_count"), 10.0);
        CHECK_EQ(c_t_num(info, "comment_count"), 3.0);
        CHECK_EQ(c_t_arr(info, "categories"), size_t(2));
        CHECK_EQ(c_t_arr(info, "tags"), size_t(1));
        // Duration: last kept format wins (57.0, not 57.7/999).
        CHECK_NEAR(c_t_num(info, "duration"), 57.0, 1e-9);
        CHECK_EQ(c_t_str(info, "webpage_url"),
                 std::string("https://www.pinterest.com/pin/"
                             "664281013778109217/"));
        CHECK_EQ(c_t_str(info, "extractor_key"),
                 std::string("Pinterest"));
        // Formats: m3u8 (2) + V_720P; duplicate URL skipped.
        CHECK_EQ(c_t_arr(info, "formats"), size_t(3));
        const Value& mp4 = c_t_at(info, "formats", 2);
        CHECK_EQ(c_t_str(mp4, "format_id"), std::string("V_720P"));
        CHECK_EQ(c_t_num(mp4, "width"), 720.0);
        CHECK_EQ(c_t_num(mp4, "height"), 1280.0);
        CHECK_NEAR(c_t_num(mp4, "duration"), 57.0, 1e-9);
        CHECK(c_t_seen_any("PinResource/get/"));
        CHECK(c_t_seen_any("unauth_react_main_pin"));
        CHECK(c_t_seen_any(
            "h:X-Pinterest-PWS-Handler=www/[username].js"));
    }
    // Pinterest story-pin fallback (empty video_lists skipped).
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "Pinterest")
                         ->real_extract(
                             "https://www.pinterest.com/pin/222/",
                             ctx);
        CHECK_EQ(c_t_str(info, "title"), std::string("Story"));
        CHECK_EQ(c_t_arr(info, "formats"), size_t(1));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 0), "format_id"),
                 std::string("V_480P"));
        CHECK_NEAR(c_t_num(info, "duration"), 14.9, 1e-9);
    }
    // Pinterest embed pin -> url_transparent, empty title
    // dropped, no id/formats.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "Pinterest")
                         ->real_extract(
                             "https://www.pinterest.com/pin/333/",
                             ctx);
        CHECK_EQ(c_t_str(info, "_type"),
                 std::string("url_transparent"));
        CHECK_EQ(c_t_str(info, "url"),
                 std::string("https://player.example.com/embed/"
                             "333"));
        CHECK(!c_t_has(info, "title"));
        CHECK(!c_t_has(info, "id"));
        CHECK(!c_t_has(info, "formats"));
        CHECK(c_t_has(info, "thumbnails"));
    }
    // 'Uploaded By User' domain suppresses the embed branch.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "Pinterest")
                         ->real_extract(
                             "https://www.pinterest.com/pin/444/",
                             ctx);
        CHECK(!c_t_has(info, "_type"));
        CHECK_EQ(c_t_arr(info, "formats"), size_t(1));
        CHECK_NEAR(c_t_num(info, "duration"), 5.0, 1e-9);
    }
    // Pinterest missing data -> ExtractorError.
    {
        auto ctx = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "Pinterest")
                         ->real_extract(
                             "https://www.pinterest.com/pin/555/",
                             ctx));
    }
    // Pinterest collection: bookmark pagination, non-pin
    // skipped, embed entry transparent.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "PinterestCollection")
                         ->real_extract(
                             "https://www.pinterest.ca/mashal0407/"
                             "cool-diys/",
                             ctx);
        CHECK_EQ(c_t_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(c_t_str(info, "id"),
                 std::string("585890301462791043"));
        CHECK_EQ(c_t_str(info, "title"), std::string("cool diys"));
        CHECK_EQ(c_t_arr(info, "entries"), size_t(3));
        CHECK_EQ(c_t_str(c_t_at(info, "entries", 0), "id"),
                 std::string("1"));
        CHECK_EQ(c_t_str(c_t_at(info, "entries", 1), "_type"),
                 std::string("url_transparent"));
        CHECK_EQ(c_t_str(c_t_at(info, "entries", 2), "id"),
                 std::string("3"));
        CHECK_EQ(c_t_seen_count("BoardFeedResource"), 2);
        CHECK(c_t_seen_any("BM1"));
        CHECK(c_t_seen_any("\"page_size\":250"));
    }
    // Pinterest collection pagination cap.
    {
        auto ctx = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "PinterestCollection")
                         ->real_extract(
                             "https://www.pinterest.com/user/"
                             "endless/",
                             ctx));
        CHECK_EQ(c_t_seen_count("BoardFeedResource"), 1000);
    }

    // ---- Radiko timefree (params-injected cached auth) ----
    {
        Value params = Value::object(
            {{"radiko_auth_token", Value("PLACEHOLDER_TOKEN")},
             {"radiko_area_id", Value("JP13")}});
        auto ctx = c_t_ctx(params);
        Value info = c_t_find(extractors, "Radiko")
                         ->real_extract(
                             "https://radiko.jp/#!/ts/QRR/"
                             "20210425101300",
                             ctx);
        CHECK_EQ(c_t_str(info, "id"),
                 std::string("QRR-20210425101300"));
        CHECK_EQ(c_t_str(info, "title"),
                 std::string("Morning Show"));
        CHECK_EQ(c_t_arr(info, "cast"), size_t(7));
        CHECK(info.find("cast")->as_array()[0].as_string() ==
              "Alice");
        CHECK(info.find("cast")->as_array()[6].as_string() ==
              "Grace");
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("Info & more"));
        CHECK_EQ(c_t_str(info, "uploader"),
                 std::string("QRR Name"));
        CHECK_EQ(c_t_str(info, "uploader_id"), std::string("QRR"));
        CHECK_EQ(c_t_num(info, "duration"), 3600.0);
        CHECK(c_t_bool(info, "is_live"));
        CHECK(c_t_seen_any("auth_check"));
        CHECK(!c_t_seen_any("auth1"));
        // Formats: 3 playlist URLs (duplicate dropped, live
        // timefree=0 URL ignored) x 2 m3u8 formats.
        CHECK_EQ(c_t_arr(info, "formats"), size_t(6));
        // Unsupported host first: preference -100.
        CHECK_EQ(c_t_num(c_t_at(info, "formats", 0),
                         "preference"),
                 -100.0);
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 0),
                         "format_note"),
                 std::string("not preferred"));
        // Supported host: preference stays null (m3u8 parser
        // emits the key with a null value).
        CHECK(c_t_at(info, "formats", 2)
                  .find("preference")
                  ->is_null());
        // Live host in timefree: preference -100.
        CHECK_EQ(c_t_num(c_t_at(info, "formats", 4),
                         "preference"),
                 -100.0);
        // ffmpeg -ss 780 (cursor - ft) on every format.
        for (size_t i = 0; i < 6; ++i) {
            const Value& f = c_t_at(info, "formats", i);
            const Value* opts = f.find("downloader_options");
            CHECK(opts && opts->is_object());
            CHECK_EQ(c_t_arr(*opts, "ffmpeg_args"), size_t(2));
            CHECK(opts->find("ffmpeg_args")
                      ->as_array()[1]
                      .as_string() == "780");
            CHECK_EQ(c_t_str(f, "ext"), std::string("m4a"));
        }
        // Playlist URL query + auth headers.
        std::string playlist_req =
            c_t_seen_first("c-rpaa.smartstream.ne.jp/qrr/"
                           "playlist.m3u8?");
        CHECK(c_t_contains(playlist_req, "station_id=QRR"));
        CHECK(c_t_contains(playlist_req, "seek=20210425101300"));
        CHECK(c_t_contains(playlist_req, "start_at=20210425100000"));
        CHECK(c_t_contains(playlist_req, "l=15"));
        CHECK(c_t_contains(playlist_req, "type=b"));
        CHECK(c_t_contains(
            playlist_req, "h:X-Radiko-AuthToken=PLACEHOLDER_TOKEN"));
        CHECK(c_t_contains(playlist_req, "h:X-Radiko-AreaId=JP13"));
        // lsid is 32 hex chars.
        size_t lsid_pos = playlist_req.find("lsid=");
        CHECK(lsid_pos != std::string::npos);
        std::string lsid = playlist_req.substr(lsid_pos + 5, 32);
        CHECK_EQ(lsid.size(), size_t(32));
        CHECK(lsid.find_first_not_of("0123456789abcdef") ==
              std::string::npos);
    }
    // Radiko live radio.
    {
        Value params = Value::object(
            {{"radiko_auth_token", Value("PLACEHOLDER_TOKEN")},
             {"radiko_area_id", Value("JP13")}});
        auto ctx = c_t_ctx(params);
        Value info = c_t_find(extractors, "RadikoRadio")
                         ->real_extract(
                             "https://radiko.jp/#!/live/FMT", ctx);
        CHECK_EQ(c_t_str(info, "id"), std::string("FMT"));
        CHECK_EQ(c_t_str(info, "title"),
                 std::string("Live Show"));
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("Live info"));
        CHECK_EQ(c_t_str(info, "uploader"),
                 std::string("FMT Name"));
        CHECK_EQ(c_t_num(info, "timestamp"), 946684800.0);
        CHECK(c_t_bool(info, "is_live"));
        CHECK_EQ(c_warnings.size(), size_t(1));
        CHECK(c_t_contains(c_warnings[0], "Ctrl+C"));
        // Live host first (no preference), other host -100;
        // timefree=1 URL ignored; no ffmpeg -ss live.
        CHECK_EQ(c_t_arr(info, "formats"), size_t(4));
        CHECK(c_t_at(info, "formats", 0)
                  .find("preference")
                  ->is_null());
        CHECK_EQ(c_t_num(c_t_at(info, "formats", 2),
                         "preference"),
                 -100.0);
        CHECK(!c_t_has(c_t_at(info, "formats", 0),
                       "downloader_options"));
    }
    // Radiko without injected auth: auth1 is requested, then
    // negotiation raises (no response headers in fetcher).
    {
        auto ctx = c_t_ctx();
        bool threw = false;
        std::string msg;
        try {
            c_t_find(extractors, "Radiko")
                ->real_extract(
                    "https://radiko.jp/#!/ts/QRR/20210425101300",
                    ctx);
        } catch (const ExtractorError& e) {
            threw = true;
            msg = e.what();
        }
        CHECK(threw);
        CHECK(c_t_contains(msg, "response headers"));
        CHECK(c_t_seen_any("auth1"));
        CHECK(c_t_seen_any("h:x-radiko-app=pc_html5"));
        CHECK(!c_t_seen_any("auth2"));
        CHECK(!c_t_seen_any("playerCommon"));
    }
    // Radiko stale cached auth: auth_check NG -> negotiation.
    {
        Value params = Value::object(
            {{"radiko_auth_token", Value("PLACEHOLDER_STALE")},
             {"radiko_area_id", Value("JP13")}});
        auto ctx = c_t_ctx(params);
        CHECK_THROWS(c_t_find(extractors, "RadikoRadio")
                         ->real_extract(
                             "https://radiko.jp/#!/live/FMT", ctx));
        CHECK(c_t_seen_any("auth_check"));
        CHECK(c_t_seen_any("auth1"));
    }
    // Radiko area OUT -> GeoRestrictedError (JP).
    {
        Value params = Value::object(
            {{"radiko_auth_token", Value("PLACEHOLDER_TOKEN")},
             {"radiko_area_id", Value("OUT")}});
        auto ctx = c_t_ctx(params);
        bool geo = false;
        try {
            c_t_find(extractors, "RadikoRadio")
                ->real_extract("https://radiko.jp/#!/live/FMT",
                               ctx);
        } catch (const GeoRestrictedError& e) {
            geo = e.countries.size() == 1 &&
                  e.countries[0] == "JP";
        }
        CHECK(geo);
    }
    // Radiko program not found.
    {
        Value params = Value::object(
            {{"radiko_auth_token", Value("PLACEHOLDER_TOKEN")},
             {"radiko_area_id", Value("JP13")}});
        auto ctx = c_t_ctx(params);
        bool threw = false;
        try {
            c_t_find(extractors, "Radiko")
                ->real_extract(
                    "https://radiko.jp/#!/ts/XXX/20210425101300",
                    ctx);
        } catch (const ExtractorError& e) {
            threw = c_t_contains(
                e.what(), "Cannot identify radio program");
        }
        CHECK(threw);
    }

    // ---- ParliamentLiveUK (RedBee anonymous) ----
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "ParliamentLiveUK")
                         ->real_extract(
                             "http://parliamentlive.tv/Event/"
                             "Index/c1e9d44d-fd6c-4263-b50f-"
                             "97ed26cc998b",
                             ctx);
        CHECK_EQ(c_t_str(info, "id"),
                 std::string("c1e9d44d-fd6c-4263-b50f-"
                             "97ed26cc998b"));
        CHECK_EQ(c_t_str(info, "title"),
                 std::string("Home Affairs"));
        CHECK_EQ(c_t_str(info, "thumbnail"),
                 std::string("https://img.example.com/parl.jpg"));
        CHECK_EQ(c_t_num(info, "timestamp"), 1395135872.0);
        CHECK_EQ(c_t_arr(info, "_format_sort_fields"), size_t(2));
        // DASH (1) + HLS (2, drm) + ISM (1); unknown and
        // locator-less entries skipped.
        CHECK_EQ(c_t_arr(info, "formats"), size_t(4));
        int drm_count = 0;
        for (size_t i = 0; i < c_t_arr(info, "formats"); ++i)
            if (c_t_bool(c_t_at(info, "formats", i), "has_drm"))
                ++drm_count;
        CHECK_EQ(drm_count, 2);
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->is_object());
        CHECK_EQ(c_t_arr(*subs, "en"), size_t(1));
        // Anonymous auth: deviceId uuid, no jwt; entitlement
        // carries the session token.
        std::string auth_req = c_t_seen_first("/auth/anonymous");
        CHECK(c_t_contains(auth_req, "UKParliament"));
        CHECK(c_t_contains(auth_req, "ParliamentLive"));
        CHECK(c_t_contains(auth_req, "\"name\":\"Mozilla Firefox "
                                     "102\""));
        CHECK(!c_t_contains(auth_req, "\"jwt\""));
        size_t dev_pos = auth_req.find("\"deviceId\":\"");
        CHECK(dev_pos != std::string::npos);
        std::string device_id =
            auth_req.substr(dev_pos + 12, 36);
        CHECK_EQ(device_id.size(), size_t(36));
        CHECK_EQ(device_id[8], '-');
        CHECK_EQ(device_id[14], '4');  // uuid v4
        // Same deviceId in device.deviceId.
        CHECK_EQ(c_t_seen_count(device_id), 1);
        CHECK(c_t_contains(auth_req, device_id));
        CHECK(c_t_seen_any(
            "h:Authorization=Bearer PLACEHOLDER_SESSION"));
    }
    // Parliament metadata failure: keys dropped, formats kept.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "ParliamentLiveUK")
                         ->real_extract(
                             "https://parliamentlive.tv/Event/"
                             "Index/27cf25e4-e77b-42a3-93c5-"
                             "c815cd6d7377",
                             ctx);
        CHECK(!c_t_has(info, "title"));
        CHECK(!c_t_has(info, "thumbnail"));
        CHECK(!c_t_has(info, "timestamp"));
        CHECK_EQ(c_t_arr(info, "formats"), size_t(2));
        CHECK(c_t_has(info, "subtitles"));
    }

    // ---- RTBF ----
    // HLS + derived http formats + audio + tracks; DASH
    // suppressed by drm.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "RTBF")
                         ->real_extract(
                             "https://www.rtbf.be/video/detail_x?"
                             "id=1921274",
                             ctx);
        CHECK_EQ(c_t_str(info, "id"), std::string("1921274"));
        CHECK_EQ(c_t_str(info, "title"), std::string("Diables"));
        CHECK_EQ(c_t_str(info, "description"),
                 std::string("(du 25/04/2014)"));
        CHECK_EQ(c_t_str(info, "thumbnail"),
                 std::string("https://img.example.com/rtbf.jpg"));
        CHECK_NEAR(c_t_num(info, "duration"), 3099.54, 1e-9);
        CHECK_EQ(c_t_num(info, "timestamp"), 1398456300.0);
        CHECK_EQ(c_t_str(info, "series"), std::string("Series X"));
        CHECK(c_t_has(info, "is_live"));
        CHECK(!c_t_bool(info, "is_live"));
        // m3u8 x2 + http x2 + audio x1.
        CHECK_EQ(c_t_arr(info, "formats"), size_t(5));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 2), "format_id"),
                 std::string("http-2000"));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 2), "url"),
                 std::string("https://rtbf.example.com/geo/drm/"
                             "movie-720p.mp4"));
        CHECK(!c_t_has(c_t_at(info, "formats", 2), "protocol"));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 3), "format_id"),
                 std::string("http-800"));
        CHECK(c_t_contains(c_t_str(c_t_at(info, "formats", 3),
                                   "url"),
                           "movie-360p.mp4"));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 4), "format_id"),
                 std::string("audio"));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 4), "vcodec"),
                 std::string("none"));
        CHECK(!c_t_seen_any("rtbf.mpd"));
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->is_object());
        CHECK_EQ(c_t_arr(*subs, "fr"), size_t(2));
        CHECK(c_t_seen_any("auvio/embed/media"));
        CHECK(c_t_seen_any("q:id=1921274"));
    }
    // RTBF sources fallback with fix_url and heights.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "RTBF")
                         ->real_extract(
                             "https://www.rtbf.be/auvio/detail_x?"
                             "id=2057442",
                             ctx);
        CHECK_EQ(c_t_arr(info, "formats"), size_t(3));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 0), "format_id"),
                 std::string("SD"));
        CHECK_EQ(c_t_num(c_t_at(info, "formats", 0), "height"),
                 240.0);
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 1), "format_id"),
                 std::string("MD"));
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 1), "url"),
                 std::string("https://rtbf.example.com/geo/drm/"
                             "v-480p.mp4"));
        CHECK_EQ(c_t_num(c_t_at(info, "formats", 1), "height"),
                 480.0);
        CHECK_EQ(c_t_str(c_t_at(info, "formats", 2), "format_id"),
                 std::string("HD"));
    }
    // RTBF provider url_result.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "RTBF")
                         ->real_extract(
                             "https://www.rtbf.be/auvio/detail_x?"
                             "id=111",
                             ctx);
        CHECK_EQ(c_t_str(info, "_type"), std::string("url"));
        CHECK_EQ(c_t_str(info, "url"),
                 std::string("https://vimeo.com/111"));
        CHECK_EQ(c_t_str(info, "ie_key"), std::string("Vimeo"));
    }
    // RTBF error / expired / sso / no-media-data paths.
    {
        auto ctx = c_t_ctx();
        bool said = false;
        try {
            c_t_find(extractors, "RTBF")
                ->real_extract(
                    "https://www.rtbf.be/auvio/detail_x?id=222",
                    ctx);
        } catch (const ExtractorError& e) {
            said = c_t_contains(e.what(), "RTBF said: gone") &&
                   e.expected;
        }
        CHECK(said);
        auto ctx2 = c_t_ctx();
        bool ended = false;
        try {
            c_t_find(extractors, "RTBF")
                ->real_extract(
                    "https://www.rtbf.be/auvio/direct_x?lid=333",
                    ctx2);
        } catch (const ExtractorError& e) {
            ended = c_t_contains(e.what(), "Livestream has ended");
        }
        CHECK(ended);
        CHECK(c_t_seen_any("auvio/embed/direct"));
        auto ctx3 = c_t_ctx();
        bool login = false;
        try {
            c_t_find(extractors, "RTBF")
                ->real_extract(
                    "https://www.rtbf.be/auvio/detail_x?id=444",
                    ctx3);
        } catch (const ExtractorError& e) {
            login = c_t_contains(e.what(), "registered users");
        }
        CHECK(login);
        auto ctx4 = c_t_ctx();
        bool none = false;
        try {
            c_t_find(extractors, "RTBF")
                ->real_extract(
                    "https://www.rtbf.be/auvio/detail_x?id=555",
                    ctx4);
        } catch (const ExtractorError& e) {
            none = c_t_contains(e.what(),
                                "Could not find media data");
        }
        CHECK(none);
    }
    // RTBF no formats without login -> login required.
    {
        auto ctx = c_t_ctx();
        bool login = false;
        try {
            c_t_find(extractors, "RTBF")
                ->real_extract(
                    "https://www.rtbf.be/auvio/detail_x?id=666",
                    ctx);
        } catch (const ExtractorError& e) {
            login = c_t_contains(e.what(), "registered users");
        }
        CHECK(login);
        CHECK(!c_t_seen_any("gigyaLogin"));
    }
    // RTBF fallback with params-injected JWT.
    {
        Value params = Value::object(
            {{"rtbf_jwt", Value("PLACEHOLDER_JWT")}});
        auto ctx = c_t_ctx(params);
        Value info = c_t_find(extractors, "RTBF")
                         ->real_extract(
                             "https://www.rtbf.be/auvio/detail_x?"
                             "id=777",
                             ctx);
        CHECK_EQ(c_t_arr(info, "formats"), size_t(2));
        std::string auth_req = c_t_seen_first("/auth/gigyaLogin");
        CHECK(c_t_contains(auth_req, "customer/RTBF"));
        CHECK(c_t_contains(auth_req, "businessunit/Auvio"));
        CHECK(c_t_contains(auth_req,
                           "\"jwt\":\"PLACEHOLDER_JWT\""));
        CHECK(c_t_seen_any("/entitlement/777/play"));
        CHECK(c_t_seen_any(
            "h:Authorization=Bearer PLACEHOLDER_SESSION2"));
    }
    // RTBF live: fake manifests suppressed, live_<id> asset.
    {
        Value params = Value::object(
            {{"rtbf_jwt", Value("PLACEHOLDER_JWT")}});
        auto ctx = c_t_ctx(params);
        Value info = c_t_find(extractors, "RTBF")
                         ->real_extract(
                             "https://www.rtbf.be/auvio/direct_x?"
                             "lid=888",
                             ctx);
        CHECK(c_t_bool(info, "is_live"));
        CHECK_EQ(c_t_arr(info, "formats"), size_t(2));
        CHECK(c_t_seen_any("auvio/embed/direct"));
        CHECK(c_t_seen_any("/entitlement/live_888/play"));
        CHECK(!c_t_seen_any("rtbf.mpd"));
    }
    // RTBF login_token exchange (placeholder Gigya key).
    {
        Value params = Value::object(
            {{"rtbf_login_token",
              Value("PLACEHOLDER_LOGIN_TOKEN")}});
        auto ctx = c_t_ctx(params);
        Value info = c_t_find(extractors, "RTBF")
                         ->real_extract(
                             "https://www.rtbf.be/auvio/detail_x?"
                             "id=999",
                             ctx);
        CHECK_EQ(c_t_arr(info, "formats"), size_t(2));
        CHECK(c_t_seen_any("accounts.getJWT"));
        CHECK(c_t_seen_any("q:APIKey=PLACEHOLDER_GIGYA_API_KEY"));
        CHECK(c_t_seen_any(
            "q:login_token=PLACEHOLDER_LOGIN_TOKEN"));
        CHECK(c_t_contains(c_t_seen_first("/auth/gigyaLogin"),
                           "\"jwt\":\"PLACEHOLDER_JWT2\""));
    }
    // RTBF DASH: allowed without drm, gated with drm unless
    // allow_unplayable_formats.
    {
        auto ctx = c_t_ctx();
        Value info = c_t_find(extractors, "RTBF")
                         ->real_extract(
                             "https://www.rtbf.be/auvio/detail_x?"
                             "id=1212",
                             ctx);
        CHECK_EQ(c_t_arr(info, "formats"), size_t(1));
        CHECK(c_t_seen_any("rtbf.mpd"));
        auto ctx2 = c_t_ctx();
        CHECK_THROWS(c_t_find(extractors, "RTBF")
                         ->real_extract(
                             "https://www.rtbf.be/auvio/detail_x?"
                             "id=1313",
                             ctx2));
        CHECK(!c_t_seen_any("rtbf.mpd"));
        Value params = Value::object(
            {{"allow_unplayable_formats", Value(true)}});
        auto ctx3 = c_t_ctx(params);
        Value info3 = c_t_find(extractors, "RTBF")
                          ->real_extract(
                              "https://www.rtbf.be/auvio/detail_x?"
                              "id=1313",
                              ctx3);
        CHECK_EQ(c_t_arr(info3, "formats"), size_t(1));
        CHECK(c_t_seen_any("rtbf.mpd"));
    }
}

#ifdef BATCH5_C_STANDALONE_MAIN
int main() {
    test_batch5_c();
    return test_finish("batch5_c");
}
#endif

namespace ytdlp {
void register_douyutv_francetv_mediaset_onet_patreon_pbs_peertube_pinterest_pluralsight_radiko_redbee_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

int main() {
    test_batch5_a();
    test_batch5_b();
    test_batch5_c();
    std::vector<std::shared_ptr<InfoExtractor>> all;
    ytdlp::register_douyutv_francetv_mediaset_onet_patreon_pbs_peertube_pinterest_pluralsight_radiko_redbee_extractors(all);
    CHECK_EQ(all.size(), size_t(22));
    return test_finish("extractors_douyutv_francetv_mediaset_onet_patreon_pbs_peertube_pinterest_pluralsight_radiko_redbee");
}
