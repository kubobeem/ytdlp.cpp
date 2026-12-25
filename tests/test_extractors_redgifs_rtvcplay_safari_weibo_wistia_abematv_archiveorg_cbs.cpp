// Tests for name-based batch 4 extractors. Canned fixtures only.
// DRAFT tests for batch4 part A: redgifs.py + rtvcplay.py +
// safari.py. Canned fixtures only; no real site is contacted.
// Fixtures/expected values mirror batch4_draft_a_oracle.py.
//
// Coordinator: paste into the batch4 test file as a self-contained
// section (all names a_-prefixed to avoid collisions with other
// parts) and call test_batch4_a() from main(). Registration
// order IS load-bearing for these nine classes (RTVCPlayEmbed
// before RTVCPlay, SafariCourse last; see batch4_draft_a.cpp
// header), and the dispatch checks pin the registration
// set/order.
// Include list (already included below for standalone use;
// duplicate includes are harmless when concatenated):
//   <algorithm> <functional> <memory> <string> <vector>
//   "extractor_base.hpp" "test_common.hpp" "utils_errors.hpp"
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH4_A_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch4_draft_a.cpp batch4_draft_a_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o ./test_batch4_a_bin
#include <algorithm>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch4_draft_a.cpp (coordinator: group header).
void register_batch4_a_extractors(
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
static bool a_t_bool(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_bool() && p->as_bool();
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
// warnings + counters (reset by a_t_ctx()).
static std::vector<std::string> a_seen;
static std::vector<std::string> a_warnings;
static int a_auth_hits = 0;
static int a_retry_hits = 0;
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

// One RedGifs gif object as JSON text.
static std::string a_t_gif_json(const std::string& id) {
    return "{\"id\":\"" + id +
           "\",\"tags\":[\"T\"],\"urls\":{},\"width\":1280,"
           "\"height\":720}";
}
// A RedGifs list page with n minimal gifs.
static std::string a_t_gifs_page(const std::string& prefix, int n) {
    std::string out = "{\"gifs\":[";
    for (int i = 0; i < n; ++i) {
        if (i) out += ",";
        out += a_t_gif_json(prefix + "-" + std::to_string(i));
    }
    return out + "]}";
}

static ExtractContext a_t_ctx() {
    a_seen.clear();
    a_warnings.clear();
    a_auth_hits = 0;
    a_retry_hits = 0;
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
        auto query = [&](const char* key) -> std::string {
            auto it = req.query.find(key);
            return it == req.query.end() ? "" : it->second;
        };

        // --- shared manifests ---
        if (has("cdn.example.com/hls/live.m3u8") ||
            has("cdn.example.com/hls/ABC123/master.m3u8") ||
            has("cdn.example.com/hls/channel.m3u8") ||
            has("cdn.example.com/hls/embed.m3u8"))
            return mk(kAMasterM3u8);

        // --- redgifs API ---
        if (has("api.redgifs.com/v2/auth/temporary")) {
            ++a_auth_hits;
            if (req.video_id.value_or("") == "notoken")
                return mk("{}");
            // Runtime-issued token, forwarded only; placeholder.
            return mk("{\"token\":\"PLACEHOLDER_TOKEN\"}");
        }
        if (has("api.redgifs.com/v2/gifs/search")) {
            std::string page = query("page");
            if (query("search_text") == "Endless")
                return mk(a_t_gifs_page("endless", 80));
            if (page == "1") return mk(a_t_gifs_page("s1", 80));
            if (page == "2") return mk(a_t_gifs_page("s2", 2));
            if (page == "3") return mk(a_t_gifs_page("s3", 3));
            return mk(a_t_gifs_page("sX", 0));
        }
        if (has("api.redgifs.com/v2/users/alice/search"))
            return mk(a_t_gifs_page("alice", 1));
        if (has("api.redgifs.com/v2/users/bob/search"))
            return mk(a_t_gifs_page("bob", 1));
        if (has("api.redgifs.com/v2/gifs/retryme")) {
            // First attempt fails (upstream: HTTP 401), the
            // token-refresh retry succeeds.
            if (++a_retry_hits == 1) return std::nullopt;
            return mk("{\"gif\":" + a_t_gif_json("retryme") + "}");
        }
        if (has("api.redgifs.com/v2/gifs/errme"))
            return mk("{\"error\":\"nope\"}");
        if (has("api.redgifs.com/v2/gifs/minimal"))
            return mk("{\"gif\":{\"id\":\"minimal\",\"urls\":{}}}");
        if (has("api.redgifs.com/v2/gifs/squeakyhelplesswisent"))
            return mk(
                "{\"gif\":{\"id\":\"squeakyhelplesswisent\","
                "\"tags\":[\"Hotwife\",\"Legs\",\"Thick\"],"
                "\"createDate\":1636287915,"
                "\"userName\":\"ignored52\",\"duration\":16,"
                "\"views\":12345,\"likes\":678,"
                "\"width\":1280,\"height\":720,"
                "\"urls\":{\"gif\":\"https://cdn.example.com/g.gif\","
                "\"sd\":\"https://cdn.example.com/sd.mp4\","
                "\"hd\":\"https://cdn.example.com/hd.mp4\"}}}");

        // --- rtvcplay pages ---
        if (has("rtvcplay.co/en-vivo/canal-x"))
            return mk(
                "<script>window.__RTVCPLAY_STATE__ = {\"content\":"
                "{\"currentContent\":{\"title\":\"Canal X\","
                "\"description\":\"Live channel\","
                "\"channel\":{\"hls\":"
                "\"https://cdn.example.com/hls/live.m3u8\","
                "\"image\":{\"logo\":{\"path\":"
                "\"https://img.example.com/logo.png\"}}}}}};"
                "</script>");
        if (has("rtvcplay.co/peliculas-ficcion/senoritas"))
            return mk(
                "<script>window.__RTVCPLAY_STATE__ = {\"content\":"
                "{\"currentContent\":{\"title\":\"Senoritas\","
                "\"description\":\"A film\","
                "\"video\":{\"assetid\":\"ABC123\"},"
                "\"base_url_hls\":\"https://cdn.example.com/hls/"
                "[node:field_asset_id]/master.m3u8\","
                "\"resource\":{\"image\":{\"cover_desktop\":"
                "{\"path\":\"https://img.example.com/cover.jpg\"}}}"
                "}}};</script>");
        if (has("rtvcplay.co/series/show-x"))
            return mk(
                "<script>window.__RTVCPLAY_STATE__ = {\"content\":"
                "{\"currentContent\":{\"title\":\"Show X\","
                "\"description\":\"A show\","
                "\"widgets\":[{\"type\":\"banner\",\"contents\":[]},"
                "{\"type\":\"seasonList\",\"contents\":["
                "{\"title\":\"Season 1\",\"season\":\"1\","
                "\"contents\":["
                "{\"slug\":\"/series/ep1\",\"title\":\"Ep 1\","
                "\"chapter_number\":\"1\","
                "\"image\":{\"cover\":{\"path\":"
                "\"https://img.example.com/ep1.jpg\"}}},"
                "{\"slug\":\"https://www.rtvcplay.co/series/ep2\","
                "\"title\":\"Ep 2\",\"chapter_number\":2}]},"
                "{\"title\":\"Season 2\",\"season\":2,"
                "\"contents\":[{\"slug\":\"series/ep3\","
                "\"title\":\"Ep 3\",\"chapter_number\":1}]}]}]"
                "}}};</script>");
        if (has("rtvcplay.co/series/pod-x"))
            return mk(
                "<script>window.__RTVCPLAY_STATE__ = {\"content\":"
                "{\"currentContent\":{\"title\":\"Pod X\","
                "\"audios\":[{\"file\":"
                "\"https://cdn.example.com/pod1.mp3\","
                "\"title\":\"Chapter 1\","
                "\"description\":\"<p>Hi &amp; bye</p>\","
                "\"chapter_number\":\"2.9\",\"season\":\"1\"}]"
                "}}};</script>");
        if (has("rtvcplay.co/series/empty-x"))
            return mk(
                "<script>window.__RTVCPLAY_STATE__ = {\"content\":"
                "{\"currentContent\":{\"title\":\"Empty\"}}};</script>");
        if (has("rtvcplay.co/embed/uuid-1"))
            return mk(
                "<script>var config = {\"sources\":["
                "{\"url\":\"https://cdn.example.com/\" + "
                "\"movie.mp4\",\"mimetype\":\"video/mp4\"},"
                "{\"url\":\"https://cdn.example.com/hls/embed.m3u8\","
                "\"mimetype\":\"application/x-mpegURL\"},"
                "{\"url\":\"not a url\",\"mimetype\":\"video/mp4\"},"
                "{\"mimetype\":\"video/mp4\"}],"
                "\"rtvcplay\":{\"assetid\":\"A1\"}};</script>");
        if (has("rtvcplay.co/embed/plain-1"))
            return mk(
                "<script>let config = {\"sources\":["
                "{\"url\":\"https://cdn.example.com/plain.mp4\"}]};"
                "</script>");
        if (has("cms.rtvcplay.co/api/v1/video/asset-id/A1"))
            return mk(
                "{\"title\":\"Trailer\",\"description\":\"Desc\","
                "\"image\":[{\"thumbnail\":{}},"
                "{\"thumbnail\":{\"path\":"
                "\"https://img.example.com/thumb.jpg\"}}]}");
        if (has("media.rtvc.gov.co/kalturartvc/indexSC.html"))
            return mk(
                "<script>const config = {\"sources\":["
                "{\"url\":\"https://cdn.example.com/sc.mp4\","
                "\"mimetype\":\"video/mp4\"}],"
                "\"rtvcplay\":{\"channelId\":\"7\"}};</script>");
        if (has("media.rtvc.gov.co/kalturartvc/plain.html"))
            return mk(
                "<script>var config = {\"sources\":["
                "{\"url\":\"https://cdn.example.com/plain2.mp4\","
                "\"mimetype\":\"video/mp4\"}]};</script>");
        if (has("cms.rtvcplay.co/api/v1/taxonomy_term/streaming/7"))
            return mk(
                "{\"title\":\"Senal Colombia\","
                "\"description\":\"Live\","
                "\"channel\":{\"hls\":"
                "\"https://cdn.example.com/hls/channel.m3u8\","
                "\"image\":{\"logo\":{\"path\":"
                "\"https://img.example.com/sc.png\"}}}}");

        // --- safari pages / API ---
        if (has("library/view/redirectme/978/00_Intro.html"))
            return FetchResult{
                "<html>no data attributes</html>",
                "https://learning.oreilly.com/videos/redirectme/"
                "978/978-REF2"};
        if (has("library/view/slug/978/part00.html"))
            return mk(
                "<div data-reference-id='REF1' "
                "data-partner-id=\"111\" data-ui-id='222'></div>");
        if (has("library/view/noref/978/part00.html"))
            return mk("<html>no data attributes</html>");
        if (has("api/v1/book/978/chapter/part00.html"))
            return mk(
                "{\"web_url\":\"https://www.safaribooksonline.com/"
                "library/view/slug/978/part00.html\","
                "\"natural_key\":[\"978\",\"part00.html\"]}");
        if (has("api/v1/book/555/chapter-content/intro.html"))
            return mk(
                "{\"web_url\":\"https://learning.oreilly.com/"
                "videos/slug/555/555-intro\"}");
        if (has("api/v1/book/9780133392838/"))
            return mk(
                "{\"title\":\"Hadoop Fundamentals LiveLessons\","
                "\"chapters\":["
                "\"https://www.safaribooksonline.com/api/v1/book/"
                "9780133392838/chapter/part00.html\","
                "\"https://www.safaribooksonline.com/api/v1/book/"
                "9780133392838/chapter/part01.html\"]}");
        if (has("api/v1/book/404course/"))
            return mk("{\"title\":\"No chapters here\"}");

        return std::nullopt;
    };
    ExtractContext ctx = make_context(fetch);
    ctx.warn = [](const std::string& w) {
        a_warnings.push_back(w);
    };
    return ctx;
}

// First registered extractor whose pattern matches, as in
// production dispatch.
static std::string a_t_dispatch(const std::string& url) {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_batch4_a_extractors(extractors);
    for (auto& ie : extractors)
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static Value a_t_extract(const std::string& url,
                         ExtractContext& ctx) {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_batch4_a_extractors(extractors);
    for (auto& ie : extractors)
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    throw UnsupportedError(url);
}

static void a_test_dispatch() {
    std::vector<std::shared_ptr<InfoExtractor>> extractors;
    register_batch4_a_extractors(extractors);
    CHECK_EQ(extractors.size(), size_t(9));
    const char* expected[] = {
        "RedGifs",     "RedGifsSearch", "RedGifsUser",
        "RTVCKaltura", "RTVCPlayEmbed", "RTVCPlay",
        "SafariApi",   "Safari",        "SafariCourse",
    };
    for (size_t i = 0; i < extractors.size(); ++i)
        CHECK_EQ(extractors[i]->ie_key(),
                 std::string(expected[i]));

    CHECK_EQ(a_t_dispatch(
                 "https://www.redgifs.com/watch/abc123"),
             std::string("RedGifs"));
    CHECK_EQ(a_t_dispatch("https://www.redgifs.com/ifr/abc123"),
             std::string("RedGifs"));
    CHECK_EQ(a_t_dispatch(
                 "https://thumbs2.redgifs.com/Abc123-mobile.mp4#t=0"),
             std::string("RedGifs"));
    CHECK_EQ(a_t_dispatch(
                 "https://www.redgifs.com/browse?tags=Lesbian"),
             std::string("RedGifsSearch"));
    CHECK_EQ(a_t_dispatch(
                 "https://www.redgifs.com/users/lamsinka89?page=3"),
             std::string("RedGifsUser"));
    CHECK_EQ(a_t_dispatch(
                 "https://media.rtvc.gov.co/kalturartvc/indexSC.html"),
             std::string("RTVCKaltura"));
    // Load-bearing: the widened RTVCPlay pattern (dropped
    // (?!embed) lookahead) also matches this; Embed must win.
    CHECK_EQ(a_t_dispatch(
                 "https://www.rtvcplay.co/embed/"
                 "72b0e699-248b-4929-a4a8-3782702fa7f9"),
             std::string("RTVCPlayEmbed"));
    CHECK_EQ(a_t_dispatch(
                 "https://www.rtvcplay.co/en-vivo/canal-institucional"),
             std::string("RTVCPlay"));
    CHECK_EQ(a_t_dispatch(
                 "https://www.rtvcplay.co/competencias/profe/"
                 "james-28022022"),
             std::string("RTVCPlay"));
    // Load-bearing: SafariCourse overlaps both of these and
    // must yield (suitable() emulation by registration order).
    CHECK_EQ(a_t_dispatch(
                 "https://www.safaribooksonline.com/library/view/"
                 "hadoop/9780133392838/part00.html"),
             std::string("Safari"));
    CHECK_EQ(a_t_dispatch(
                 "https://learning.oreilly.com/videos/hadoop/"
                 "9780133392838/9780133392838-00_SeriesIntro"),
             std::string("Safari"));
    CHECK_EQ(a_t_dispatch(
                 "https://www.safaribooksonline.com/api/v1/book/"
                 "9780133392838/chapter/part00.html"),
             std::string("SafariApi"));
    CHECK_EQ(a_t_dispatch(
                 "https://www.safaribooksonline.com/library/view/"
                 "hadoop/9780133392838/"),
             std::string("SafariCourse"));
    CHECK_EQ(a_t_dispatch(
                 "https://www.safaribooksonline.com/api/v1/book/"
                 "9781449396459/?override_format=json"),
             std::string("SafariCourse"));
    CHECK_EQ(a_t_dispatch(
                 "http://techbus.safaribooksonline.com/9780134426365"),
             std::string("SafariCourse"));
    CHECK_EQ(a_t_dispatch("https://example.com/watch/abc"),
             std::string(""));
}

static void a_test_redgifs() {
    auto ctx = a_t_ctx();
    Value info = a_t_extract(
        "https://www.redgifs.com/watch/squeakyhelplesswisent", ctx);
    CHECK_EQ(a_t_str(info, "id"),
             std::string("squeakyhelplesswisent"));
    CHECK_EQ(a_t_str(info, "webpage_url"),
             std::string("https://redgifs.com/watch/"
                         "squeakyhelplesswisent"));
    CHECK_EQ(a_t_str(info, "extractor_key"), std::string("RedGifs"));
    CHECK_EQ(a_t_str(info, "extractor"), std::string("RedGifs"));
    CHECK_EQ(a_t_str(info, "title"),
             std::string("Hotwife Legs Thick"));
    CHECK_EQ(a_t_num(info, "timestamp"), 1636287915.0);
    CHECK_EQ(a_t_str(info, "uploader"), std::string("ignored52"));
    CHECK_EQ(a_t_num(info, "duration"), 16.0);
    CHECK_EQ(a_t_num(info, "view_count"), 12345.0);
    CHECK_EQ(a_t_num(info, "like_count"), 678.0);
    CHECK_EQ(a_t_arr(info, "categories"), size_t(3));
    CHECK_EQ(a_t_arr(info, "tags"), size_t(3));
    CHECK_EQ(a_t_num(info, "age_limit"), 18.0);
    CHECK_EQ(a_t_arr(info, "formats"), size_t(3));
    // gif/sd/hd: heights capped at 250/480/orig, widths scaled
    // by the 1280/720 aspect ratio, quality = index.
    CHECK_EQ(a_t_str(a_t_at(info, "formats", 0), "format_id"),
             std::string("gif"));
    CHECK_EQ(a_t_num(a_t_at(info, "formats", 0), "height"), 250.0);
    CHECK_EQ(a_t_num(a_t_at(info, "formats", 0), "width"), 444.0);
    CHECK_EQ(a_t_num(a_t_at(info, "formats", 0), "quality"), 0.0);
    CHECK_EQ(a_t_num(a_t_at(info, "formats", 1), "height"), 480.0);
    CHECK_EQ(a_t_num(a_t_at(info, "formats", 1), "width"), 853.0);
    CHECK_EQ(a_t_num(a_t_at(info, "formats", 1), "quality"), 1.0);
    CHECK_EQ(a_t_num(a_t_at(info, "formats", 2), "height"), 720.0);
    CHECK_EQ(a_t_num(a_t_at(info, "formats", 2), "width"), 1280.0);
    CHECK_EQ(a_t_num(a_t_at(info, "formats", 2), "quality"), 2.0);
    // Temporary token fetched once and forwarded as a header.
    CHECK_EQ(a_auth_hits, 1);
    CHECK(a_t_seen_any("api.redgifs.com/v2/auth/temporary"));
    CHECK(a_t_seen_any(
        "gifs/squeakyhelplesswisent?views=yes"));
    CHECK(a_t_seen_any("h:authorization=Bearer PLACEHOLDER_TOKEN"));
    CHECK(a_t_seen_any(
        "h:x-customheader=https://www.redgifs.com/watch/"
        "squeakyhelplesswisent"));
    CHECK(a_t_seen_any("h:referer=https://www.redgifs.com/"));

    // thumbs2 URL: id capture stops at '-' and is lowercased.
    auto ctx2 = a_t_ctx();
    Value thumbs = a_t_extract(
        "https://thumbs2.redgifs.com/SqueakyHelplessWisent-"
        "mobile.mp4#t=0",
        ctx2);
    CHECK_EQ(a_t_str(thumbs, "id"),
             std::string("squeakyhelplesswisent"));

    // Minimal gif: null keys dropped, fallbacks present.
    auto ctx3 = a_t_ctx();
    Value minimal =
        a_t_extract("https://www.redgifs.com/watch/minimal", ctx3);
    CHECK_EQ(a_t_str(minimal, "title"), std::string("RedGifs"));
    CHECK_EQ(a_t_arr(minimal, "categories"), size_t(0));
    CHECK_EQ(a_t_arr(minimal, "formats"), size_t(0));
    CHECK(!a_t_has(minimal, "tags"));
    CHECK(!a_t_has(minimal, "uploader"));
    CHECK(!a_t_has(minimal, "timestamp"));
    CHECK(!a_t_has(minimal, "duration"));

    // First API attempt fails: token refreshed, retry succeeds.
    auto ctx4 = a_t_ctx();
    Value retried =
        a_t_extract("https://www.redgifs.com/watch/retryme", ctx4);
    CHECK_EQ(a_t_str(retried, "id"), std::string("retryme"));
    CHECK_EQ(a_retry_hits, 2);
    CHECK_EQ(a_auth_hits, 2);

    // 'error' payload: expected ExtractorError, no retry.
    auto ctx5 = a_t_ctx();
    CHECK_THROWS(
        a_t_extract("https://www.redgifs.com/watch/errme", ctx5));
    CHECK_EQ(a_t_seen_count("gifs/errme"), 1);

    // No token in the auth response.
    auto ctx6 = a_t_ctx();
    CHECK_THROWS(
        a_t_extract("https://www.redgifs.com/watch/notoken", ctx6));
    CHECK(!a_t_seen_any("gifs/notoken"));
}

static void a_test_redgifs_search_user() {
    // Eager pagination: full page (80) then short page (2).
    auto ctx = a_t_ctx();
    Value search = a_t_extract(
        "https://www.redgifs.com/browse?type=g&tags=Lesbian", ctx);
    CHECK_EQ(a_t_str(search, "_type"), std::string("playlist"));
    CHECK_EQ(a_t_str(search, "id"),
             std::string("type=g&tags=Lesbian"));
    CHECK_EQ(a_t_str(search, "title"), std::string("Lesbian"));
    CHECK_EQ(a_t_str(search, "description"),
             std::string("RedGifs search for Lesbian, ordered by "
                         "trending"));
    CHECK_EQ(a_t_arr(search, "entries"), size_t(82));
    CHECK_EQ(a_t_str(a_t_at(search, "entries", 0), "id"),
             std::string("s1-0"));
    CHECK_EQ(a_t_str(a_t_at(search, "entries", 81), "id"),
             std::string("s2-1"));
    CHECK_EQ(a_t_str(a_t_at(search, "entries", 0),
                     "extractor_key"),
             std::string("RedGifs"));
    CHECK(a_t_seen_any("gifs/search"));
    CHECK(a_t_seen_any("q:search_text=Lesbian"));
    CHECK(a_t_seen_any("q:order=trending"));
    CHECK(a_t_seen_any("q:type=g"));
    CHECK(a_t_seen_any("q:page=1"));
    CHECK(a_t_seen_any("q:page=2"));
    CHECK(!a_t_seen_any("q:page=3"));
    // Token fetched once for the whole pagination.
    CHECK_EQ(a_auth_hits, 1);

    // ?page=2: exactly one page, and the upstream off-by-one
    // requests API page 3.
    auto ctx2 = a_t_ctx();
    Value paged = a_t_extract(
        "https://www.redgifs.com/browse?tags=Lesbian&page=2", ctx2);
    CHECK_EQ(a_t_str(paged, "id"),
             std::string("tags=Lesbian&page=2"));
    CHECK_EQ(a_t_arr(paged, "entries"), size_t(3));
    CHECK_EQ(a_t_str(a_t_at(paged, "entries", 0), "id"),
             std::string("s3-0"));
    CHECK(a_t_seen_any("q:page=3"));
    CHECK(!a_t_seen_any("q:page=1"));

    // Explicit order in the description and the API query.
    auto ctx3 = a_t_ctx();
    Value ordered = a_t_extract(
        "https://www.redgifs.com/browse?order=latest&tags=Lesbian"
        "&page=2",
        ctx3);
    CHECK_EQ(a_t_str(ordered, "description"),
             std::string("RedGifs search for Lesbian, ordered by "
                         "latest"));
    CHECK(a_t_seen_any("q:order=latest"));

    // Missing/blank tags: expected error before any fetch.
    auto ctx4 = a_t_ctx();
    CHECK_THROWS(a_t_extract(
        "https://www.redgifs.com/browse?order=latest", ctx4));
    CHECK(a_seen.empty());
    auto ctx5 = a_t_ctx();
    CHECK_THROWS(a_t_extract(
        "https://www.redgifs.com/browse?tags=", ctx5));

    // User with explicit order/type.
    auto ctx6 = a_t_ctx();
    Value user = a_t_extract(
        "https://www.redgifs.com/users/alice?order=best&type=g",
        ctx6);
    CHECK_EQ(a_t_str(user, "id"),
             std::string("alice?order=best&type=g"));
    CHECK_EQ(a_t_str(user, "title"), std::string("alice"));
    CHECK_EQ(a_t_str(user, "description"),
             std::string("RedGifs user alice, ordered by best"));
    CHECK_EQ(a_t_arr(user, "entries"), size_t(1));
    CHECK(a_t_seen_any("users/alice/search"));
    CHECK(a_t_seen_any("q:order=best"));
    CHECK(a_t_seen_any("q:type=g"));
    CHECK(a_t_seen_any("q:page=1"));

    // User without a query: default order 'recent', bare id.
    auto ctx7 = a_t_ctx();
    Value bob =
        a_t_extract("https://www.redgifs.com/users/bob", ctx7);
    CHECK_EQ(a_t_str(bob, "id"), std::string("bob"));
    CHECK_EQ(a_t_str(bob, "description"),
             std::string("RedGifs user bob, ordered by recent"));
    CHECK(a_t_seen_any("q:order=recent"));
    CHECK(!a_t_seen_any("q:type="));

    // Endless full pages hit the 1000-page safety cap.
    auto ctx8 = a_t_ctx();
    CHECK_THROWS(a_t_extract(
        "https://www.redgifs.com/browse?tags=Endless", ctx8));
    CHECK(a_t_seen_any("q:page=1000"));
    CHECK(!a_t_seen_any("q:page=1001"));
}

static void a_test_rtvcplay() {
    // Live channel via channel.hls.
    auto ctx = a_t_ctx();
    Value live = a_t_extract(
        "https://www.rtvcplay.co/en-vivo/canal-x", ctx);
    CHECK_EQ(a_t_str(live, "id"), std::string("canal-x"));
    CHECK_EQ(a_t_str(live, "title"), std::string("Canal X"));
    CHECK_EQ(a_t_str(live, "description"),
             std::string("Live channel"));
    CHECK_EQ(a_t_str(live, "thumbnail"),
             std::string("https://img.example.com/logo.png"));
    CHECK(a_t_bool(live, "is_live"));
    CHECK_EQ(a_t_arr(live, "formats"), size_t(2));
    CHECK(a_t_contains(a_t_str(a_t_at(live, "formats", 0), "url"),
                        "720.m3u8"));
    CHECK(a_t_has(live, "subtitles"));
    CHECK(a_t_seen_any("cdn.example.com/hls/live.m3u8"));

    // VOD via video.assetid + base_url_hls placeholder; the
    // thumbnail falls back to resource/cover_desktop.
    auto ctx2 = a_t_ctx();
    Value vod = a_t_extract(
        "https://www.rtvcplay.co/peliculas-ficcion/senoritas",
        ctx2);
    CHECK_EQ(a_t_str(vod, "id"), std::string("senoritas"));
    CHECK_EQ(a_t_str(vod, "title"), std::string("Senoritas"));
    CHECK_EQ(a_t_str(vod, "thumbnail"),
             std::string("https://img.example.com/cover.jpg"));
    CHECK(a_t_has(vod, "is_live"));
    CHECK(!a_t_bool(vod, "is_live"));
    CHECK_EQ(a_t_arr(vod, "formats"), size_t(2));
    CHECK(a_t_seen_any(
        "cdn.example.com/hls/ABC123/master.m3u8"));

    // Program page: seasonList widget -> transparent entries.
    auto ctx3 = a_t_ctx();
    Value program =
        a_t_extract("https://www.rtvcplay.co/series/show-x", ctx3);
    CHECK_EQ(a_t_str(program, "_type"), std::string("playlist"));
    CHECK_EQ(a_t_str(program, "id"), std::string("show-x"));
    CHECK_EQ(a_t_str(program, "title"), std::string("Show X"));
    CHECK_EQ(a_t_str(program, "description"),
             std::string("A show"));
    CHECK_EQ(a_t_arr(program, "entries"), size_t(3));
    const Value& ep1 = a_t_at(program, "entries", 0);
    CHECK_EQ(a_t_str(ep1, "_type"), std::string("url_transparent"));
    CHECK_EQ(a_t_str(ep1, "url"),
             std::string("https://www.rtvcplay.co/series/ep1"));
    CHECK_EQ(a_t_str(ep1, "season"), std::string("Season 1"));
    CHECK_EQ(a_t_num(ep1, "season_number"), 1.0);
    CHECK_EQ(a_t_str(ep1, "title"), std::string("Ep 1"));
    CHECK_EQ(a_t_str(ep1, "thumbnail"),
             std::string("https://img.example.com/ep1.jpg"));
    CHECK_EQ(a_t_num(ep1, "episode_number"), 1.0);
    const Value& ep2 = a_t_at(program, "entries", 1);
    CHECK_EQ(a_t_str(ep2, "url"),
             std::string("https://www.rtvcplay.co/series/ep2"));
    CHECK_EQ(a_t_num(ep2, "episode_number"), 2.0);
    CHECK(!a_t_has(ep2, "thumbnail"));
    const Value& ep3 = a_t_at(program, "entries", 2);
    // Relative slug resolved against the page URL, as urljoin
    // does upstream ('series/ep3' under '/series/show-x').
    CHECK_EQ(a_t_str(ep3, "url"),
             std::string("https://www.rtvcplay.co/series/series/"
                         "ep3"));
    CHECK_EQ(a_t_num(ep3, "season_number"), 2.0);

    // Podcast page: audios -> transparent file entries,
    // clean_html description, float->int episode number.
    auto ctx4 = a_t_ctx();
    Value podcast =
        a_t_extract("https://www.rtvcplay.co/series/pod-x", ctx4);
    CHECK_EQ(a_t_str(podcast, "_type"), std::string("playlist"));
    CHECK_EQ(a_t_arr(podcast, "entries"), size_t(1));
    const Value& chapter = a_t_at(podcast, "entries", 0);
    CHECK_EQ(a_t_str(chapter, "_type"),
             std::string("url_transparent"));
    CHECK_EQ(a_t_str(chapter, "url"),
             std::string("https://cdn.example.com/pod1.mp3"));
    CHECK_EQ(a_t_str(chapter, "title"), std::string("Chapter 1"));
    CHECK_EQ(a_t_str(chapter, "description"),
             std::string("Hi & bye"));
    CHECK_EQ(a_t_num(chapter, "episode_number"), 2.0);
    CHECK_EQ(a_t_num(chapter, "season_number"), 1.0);

    // No hls, no seasons, no audios: upstream ExtractorError.
    auto ctx5 = a_t_ctx();
    CHECK_THROWS(a_t_extract(
        "https://www.rtvcplay.co/series/empty-x", ctx5));
}

static void a_test_rtvc_embed_kaltura() {
    // Embed: player config sources (mp4 via string concat,
    // m3u8 expanded, invalid/missing urls filtered) + CMS
    // metadata by asset id.
    auto ctx = a_t_ctx();
    Value embed =
        a_t_extract("https://www.rtvcplay.co/embed/uuid-1", ctx);
    CHECK_EQ(a_t_str(embed, "id"), std::string("uuid-1"));
    CHECK_EQ(a_t_str(embed, "title"), std::string("Trailer"));
    CHECK_EQ(a_t_str(embed, "description"), std::string("Desc"));
    // First image entry has no thumbnail path; second wins.
    CHECK_EQ(a_t_str(embed, "thumbnail"),
             std::string("https://img.example.com/thumb.jpg"));
    CHECK(!a_t_has(embed, "is_live"));
    CHECK_EQ(a_t_arr(embed, "formats"), size_t(3));
    CHECK_EQ(a_t_str(a_t_at(embed, "formats", 0), "url"),
             std::string("https://cdn.example.com/movie.mp4"));
    CHECK_EQ(a_t_str(a_t_at(embed, "formats", 0), "ext"),
             std::string("mp4"));
    CHECK(a_t_contains(a_t_str(a_t_at(embed, "formats", 1), "url"),
                        "720.m3u8"));
    CHECK(a_t_has(embed, "subtitles"));
    CHECK(a_t_seen_any("cms.rtvcplay.co/api/v1/video/asset-id/A1"));

    // Embed without assetid: no metadata fetch, no title; the
    // ext comes from determine_ext when mimetype is absent.
    auto ctx2 = a_t_ctx();
    Value plain =
        a_t_extract("https://www.rtvcplay.co/embed/plain-1", ctx2);
    CHECK_EQ(a_t_arr(plain, "formats"), size_t(1));
    CHECK_EQ(a_t_str(a_t_at(plain, "formats", 0), "ext"),
             std::string("mp4"));
    CHECK(!a_t_has(plain, "title"));
    CHECK(!a_t_seen_any("cms.rtvcplay.co"));

    // Kaltura: player sources + channel hls from taxonomy
    // metadata, always live.
    auto ctx3 = a_t_ctx();
    Value kaltura = a_t_extract(
        "https://media.rtvc.gov.co/kalturartvc/indexSC.html", ctx3);
    CHECK_EQ(a_t_str(kaltura, "id"), std::string("indexSC"));
    CHECK_EQ(a_t_str(kaltura, "title"),
             std::string("Senal Colombia"));
    CHECK_EQ(a_t_str(kaltura, "description"), std::string("Live"));
    CHECK_EQ(a_t_str(kaltura, "thumbnail"),
             std::string("https://img.example.com/sc.png"));
    CHECK(a_t_bool(kaltura, "is_live"));
    CHECK_EQ(a_t_arr(kaltura, "formats"), size_t(3));
    CHECK_EQ(a_t_str(a_t_at(kaltura, "formats", 0), "url"),
             std::string("https://cdn.example.com/sc.mp4"));
    CHECK(a_t_contains(
        a_t_str(a_t_at(kaltura, "formats", 1), "url"), "720.m3u8"));
    CHECK(a_t_seen_any(
        "cms.rtvcplay.co/api/v1/taxonomy_term/streaming/7"));
    CHECK(a_t_seen_any("cdn.example.com/hls/channel.m3u8"));

    // Kaltura without channelId: no metadata, still live.
    auto ctx4 = a_t_ctx();
    Value plain_k = a_t_extract(
        "https://media.rtvc.gov.co/kalturartvc/plain.html", ctx4);
    CHECK_EQ(a_t_str(plain_k, "id"), std::string("plain"));
    CHECK(a_t_bool(plain_k, "is_live"));
    CHECK_EQ(a_t_arr(plain_k, "formats"), size_t(1));
    CHECK(!a_t_has(plain_k, "title"));
    CHECK(!a_t_seen_any("cms.rtvcplay.co"));
}

static void a_test_safari() {
    // videos/ reference_id: no fetch at all (login not ported,
    // so no kaltura_session either), default partner/ui ids.
    auto ctx = a_t_ctx();
    Value ref = a_t_extract(
        "https://learning.oreilly.com/videos/hadoop/"
        "9780133392838/9780133392838-00_SeriesIntro",
        ctx);
    CHECK_EQ(a_t_str(ref, "_type"), std::string("url"));
    CHECK_EQ(a_t_str(ref, "ie_key"), std::string("Kaltura"));
    CHECK(a_t_contains(a_t_str(ref, "url"),
                        "cdnapisec.kaltura.com/html5/html5lib/"
                        "v2.37.1/mwEmbedFrame.php?"));
    CHECK(a_t_contains(a_t_str(ref, "url"), "wid=_1926081"));
    CHECK(a_t_contains(a_t_str(ref, "url"), "uiconf_id=29375172"));
    CHECK(a_t_contains(a_t_str(ref, "url"),
                        "9780133392838-00_SeriesIntro"));
    CHECK(a_seen.empty());

    // library/view: data-* attributes from the page (mixed
    // quote styles).
    auto ctx2 = a_t_ctx();
    Value page = a_t_extract(
        "https://www.safaribooksonline.com/library/view/slug/978/"
        "part00.html",
        ctx2);
    CHECK_EQ(a_t_str(page, "ie_key"), std::string("Kaltura"));
    CHECK(a_t_contains(a_t_str(page, "url"), "wid=_111"));
    CHECK(a_t_contains(a_t_str(page, "url"), "uiconf_id=222"));
    CHECK(a_t_contains(a_t_str(page, "url"), "REF1"));
    CHECK(a_t_seen_any("library/view/slug/978/part00.html"));

    // library/view redirecting to videos/: reference id from
    // the final URL, partner/ui defaults (no data attributes).
    auto ctx3 = a_t_ctx();
    Value redirected = a_t_extract(
        "https://www.oreilly.com/library/view/redirectme/978/"
        "00_Intro.html",
        ctx3);
    CHECK(a_t_contains(a_t_str(redirected, "url"), "978-REF2"));
    CHECK(a_t_contains(a_t_str(redirected, "url"), "wid=_1926081"));
    CHECK(a_t_contains(a_t_str(redirected, "url"),
                        "uiconf_id=29375172"));

    // No reference id anywhere: fatal search_regex upstream.
    auto ctx4 = a_t_ctx();
    CHECK_THROWS(a_t_extract(
        "https://www.safaribooksonline.com/library/view/noref/978/"
        "part00.html",
        ctx4));

    // SafariApi: library/view web_url rewritten to videos/
    // with the natural_key reference.
    auto ctx5 = a_t_ctx();
    Value api = a_t_extract(
        "https://www.safaribooksonline.com/api/v1/book/978/"
        "chapter/part00.html",
        ctx5);
    CHECK_EQ(a_t_str(api, "_type"), std::string("url"));
    CHECK_EQ(a_t_str(api, "ie_key"), std::string("Safari"));
    CHECK_EQ(a_t_str(api, "url"),
             std::string("https://www.safaribooksonline.com/"
                         "videos/slug/978/978-part00"));

    // SafariApi chapter-content with a videos/ web_url:
    // passed through unchanged.
    auto ctx6 = a_t_ctx();
    Value api2 = a_t_extract(
        "https://learning.oreilly.com/api/v1/book/555/"
        "chapter-content/intro.html",
        ctx6);
    CHECK_EQ(a_t_str(api2, "url"),
             std::string("https://learning.oreilly.com/videos/"
                         "slug/555/555-intro"));
    CHECK_EQ(a_t_str(api2, "ie_key"), std::string("Safari"));

    // SafariCourse: chapters become SafariApi url_results.
    auto ctx7 = a_t_ctx();
    Value course = a_t_extract(
        "https://www.safaribooksonline.com/library/view/hadoop/"
        "9780133392838/",
        ctx7);
    CHECK_EQ(a_t_str(course, "_type"), std::string("playlist"));
    CHECK_EQ(a_t_str(course, "id"),
             std::string("9780133392838"));
    CHECK_EQ(a_t_str(course, "title"),
             std::string("Hadoop Fundamentals LiveLessons"));
    CHECK_EQ(a_t_arr(course, "entries"), size_t(2));
    CHECK_EQ(a_t_str(a_t_at(course, "entries", 0), "_type"),
             std::string("url"));
    CHECK_EQ(a_t_str(a_t_at(course, "entries", 0), "ie_key"),
             std::string("SafariApi"));
    CHECK(a_t_contains(a_t_str(a_t_at(course, "entries", 1), "url"),
                        "chapter/part01.html"));
    CHECK(a_t_seen_any(
        "learning.oreilly.com/api/v1/book/9780133392838/"
        "?override_format=json"));

    // No chapters key: upstream expected ExtractorError.
    auto ctx8 = a_t_ctx();
    CHECK_THROWS(a_t_extract(
        "https://www.safaribooksonline.com/library/view/slug/"
        "404course/",
        ctx8));
}

static void test_batch4_a() {
    a_test_dispatch();
    a_test_redgifs();
    a_test_redgifs_search_user();
    a_test_rtvcplay();
    a_test_rtvc_embed_kaltura();
    a_test_safari();
}

#ifdef BATCH4_A_STANDALONE_MAIN
int main() {
    test_batch4_a();
    return test_finish("batch4_draft_a_redgifs_rtvcplay_safari");
}
#endif

// DRAFT tests for batch4 part B (weibo + wistia + abematv).
// Canned fixtures only; no real site is contacted. Fixtures and
// expected values mirror batch4_draft_b_oracle.py.
// Coordinator: paste into the batch4 test file, call
// test_batch4_b() from main(). Helpers are b_-prefixed.
// Standalone check:
//   g++ -std=c++17 -DBATCH4_B_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch4_draft_b.cpp batch4_draft_b_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch4_b
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
void register_batch4_b_extractors(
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
static const Value& b_t_at(const Value& v, const char* k,
                           size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log + warnings (reset by b_t_ctx()).
struct BReq {
    std::string url;
    std::string video_id;
    std::string data;
    bool has_data = false;
    std::map<std::string, std::string> query;
    std::map<std::string, std::string> headers;
};
static std::vector<BReq> b_seen;
static std::vector<std::string> b_warnings;
static int b_passport_hits = 0;
static int b_t_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& r : b_seen)
        if (b_t_contains(r.url, sub)) ++n;
    return n;
}
static const BReq* b_t_seen_first(const std::string& sub) {
    for (const auto& r : b_seen)
        if (b_t_contains(r.url, sub)) return &r;
    return nullptr;
}
static int b_t_warning_count(const std::string& sub) {
    int n = 0;
    for (const auto& w : b_warnings)
        if (b_t_contains(w, sub)) ++n;
    return n;
}

static const char* kBAbemaM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
    "https://cdn.example.com/abema/720.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\n"
    "https://cdn.example.com/abema/360.m3u8\n";

// Wistia media fixture shared by medias/playlists configs.
static const char* kBWistiaMedia =
    R"J({"media":{"hashedId":"a6ndpko1wg","name":"Wistia Title","seoDescription":"Wistia desc","duration":966.0,"createdAt":1616614369,"assets":[)J"
    R"J({"url":"https://cdn.example.com/w/still.bin","type":"still_image","status":2,"width":640,"height":360,"size":12345},)J"
    R"J({"url":"https://cdn.example.com/w/preview.mp4","type":"preview","status":2},)J"
    R"J({"url":"https://cdn.example.com/w/board.jpg","type":"storyboard","status":2},)J"
    R"J({"url":"https://cdn.example.com/w/processing.mp4","type":"hd_video","status":1,"display_name":"720p"},)J"
    R"J({"url":"https://cdn.example.com/w/original.mp4","type":"original","status":2,"ext":"mp4","container":"mp4","bitrate":5000,"width":1920,"height":1080,"codec":"h264","size":99999},)J"
    R"J({"url":"https://cdn.example.com/w/hd.mp4","type":"hd_video","display_name":"720p","ext":"mp4","container":"mp4","bitrate":0,"width":1280,"height":720,"codec":"h264","size":55555},)J"
    R"J({"url":"https://cdn.example.com/w/audio.m4a","type":"audio","display_name":"Audio","ext":"m4a","container":"m4a","bitrate":128,"size":1111},)J"
    R"J({"url":"https://cdn.example.com/w/hls.bin","type":"hls_video","display_name":"1080p","container":"m3u8","bitrate":3000,"width":1920,"height":1080,"codec":"h264"})J"
    R"J(],"captions":[{"language":"en"},{"language":"ja"},{}]}})J";

static ExtractContext b_t_ctx(
    const Value& params = Value::object({})) {
    b_seen.clear();
    b_warnings.clear();
    b_passport_hits = 0;
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        BReq log;
        log.url = u;
        log.video_id = req.video_id.value_or("");
        log.has_data = req.data.has_value();
        log.data = req.data.value_or("");
        log.query = req.query;
        log.headers = req.headers;
        b_seen.push_back(log);
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return b_t_contains(u, sub);
        };
        auto query_is = [&](const char* key, const char* value) {
            auto it = req.query.find(key);
            return it != req.query.end() && it->second == value;
        };

        // --- weibo ---
        if (has("weibo.com/ajax/statuses/show")) {
            if (query_is("id", "N4xlMvjhI"))
                return mk(
                    R"J({"id":4910815147462302,"mblogid":"N4xlMvjhI","text_raw":"post text","attitudes_count":42,"reposts_count":7,"user":{"screen_name":"Uploader","id":7827771738,"profile_url":"/u/7827771738"},"topic_struct":[{"topic_title":"alpha"},{"other":1},{"topic_title":"beta"}],"page_info":{"page_pic":"https://img.example.com/pic.jpg","media_info":{"video_title":"Line1\nxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx","duration":918,"video_publish_time":1686312819,"online_users_number":1234,"playback_list":[{"play_info":{"url":"https://cdn.example.com/wb/720.mp4","quality_desc":"720p","label":"mp4_720p","mime":"video/mp4","bitrate":2000,"video_codecs":"h264","fps":30,"width":1280,"height":720,"size":100000,"audio_codecs":"aac","audio_sample_rate":44100,"audio_channels":2}},{"play_info":{"url":"not a url","label":"bad"}},{"play_info":{"url":"https://cdn.example.com/wb/360.mp4","label":"mp4_360p","mime":"video/mp4","bitrate":0}}]}}})J");
            if (query_is("id", "MIX1"))
                return mk(
                    R"J({"id":"mixpost","mix_media_info":{"items":[{"type":"pic","data":{"object_id":"pic1"}},{"type":"video","data":{"object_id":"vid1","media_info":{"name":"Mix One","playback_list":[{"play_info":{"url":"https://cdn.example.com/wb/mix1.mp4","label":"mp4_hd"}}]}}},{"data":{"object_id":"notype"}},{"type":"video","data":{"object_id":"vid2","media_info":{"name":"Mix Two","playback_list":[{"play_info":{"url":"https://cdn.example.com/wb/mix2.mp4","label":"mp4_hd"}}]}}}]}})J");
            if (query_is("id", "FALL1"))
                return mk(
                    R"J({"id_str":"fall1","page_info":{"media_info":{"name":"Fallback","stream":{"a":"https://cdn.example.com/wb/v.mp4?label=720p&template=1280x720","b":"https://cdn.example.com/wb/v.mp4?label=720p&template=1280x720","c":"https://cdn.example.com/wb/thumb.jpg","d":"https://cdn.example.com/wb/x.mp4?label=360p"},"video_details":[{"label":"720p_hd","size":777,"bitrate":1500},{"label":"360p","size":333,"bitrate":800}]}}})J");
            if (query_is("id", "PASS1")) {
                if (++b_passport_hits == 1)
                    return FetchResult{
                        "<html>visitor</html>",
                        "https://passport.weibo.com/visitor/"
                        "visitor?a=incarnate"};
                return mk(
                    R"J({"id":"pass1","page_info":{"media_info":{"name":"After Passport","playback_list":[{"play_info":{"url":"https://cdn.example.com/wb/pass.mp4","label":"mp4_hd"}}]}}})J");
            }
            return std::nullopt;
        }
        if (has("weibo.com/tv/api/component"))
            return mk(
                R"J({"data":{"Component_Play_Playinfo":{"mid":"4797700463137878"}}})J");
        if (has("weibo.com/ajax/profile/getWaterFallContent")) {
            if (query_is("cursor", "0"))
                return mk(
                    R"J({"data":{"list":[{"id":"u1","user":{"screen_name":"Chan User"},"page_info":{"media_info":{"name":"User Vid 1","playback_list":[{"play_info":{"url":"https://cdn.example.com/wb/u1.mp4","label":"mp4_hd"}}]}}},{"id":"u2","page_info":{"media_info":{"name":"User Vid 2","playback_list":[{"play_info":{"url":"https://cdn.example.com/wb/u2.mp4","label":"mp4_hd"}}]}}}],"next_cursor":123}})J");
            if (query_is("cursor", "123"))
                return mk(
                    R"J({"data":{"list":[{"id":"u3","page_info":{"media_info":{"name":"User Vid 3","playback_list":[{"play_info":{"url":"https://cdn.example.com/wb/u3.mp4","label":"mp4_hd"}}]}}}],"next_cursor":0}})J");
            return std::nullopt;
        }

        // --- wistia ---
        if (has("fast.wistia.net/embed/medias/a6ndpko1wg.json"))
            return mk(kBWistiaMedia);
        if (has("fast.wistia.net/embed/medias/error12345.json"))
            return mk(R"J({"error":"media gone"})J");
        if (has("fast.wistia.net/embed/medias/pass123456.json")) {
            if (query_is("password", "correct-fixture"))
                return mk(
                    R"J({"media":{"hashedId":"pass123456","name":"Unlocked","assets":[]}})J");
            return mk(
                R"J({"media":{"hashedId":"pass123456","name":"Locked","embedOptions":{"plugin":{"passwordProtectedVideo":{"on":"true"}}},"assets":[]}})J");
        }
        if (has("fast.wistia.net/embed/playlists/aodt9etokc.json"))
            return mk(std::string(R"J([{"medias":[{"embed_config":)J") +
                      kBWistiaMedia +
                      R"J(},{},{"embed_config":null}]}])J");
        if (has("fast.wistia.net/embed/channel/3802iirk0l.json"))
            return mk(
                R"J({"series":[{"title":"The Roof","description":"Roof desc","sections":[{"videos":[{"hashedId":"sp5dqjzw3n","name":"Ep One"},{"name":"No Id"}],"episodes":[{"hashedId":"ep00000002","name":"Ep Two"}]},{"videos":[{"hashedId":"vid0000003"}]}]}]})J");
        if (has("fast.wistia.net/embed/channel/sapab9p6qd.json"))
            return mk(R"J({"error":"forbidden"})J");
        if (has("fast.wistia.net/embed/channel/sapab9p6qd"))
            return mk(
                "<html><script>window['wchanneljsonp-"
                "sapab9p6qd'] = "
                "\"eyJzZXJpZXMiOlt7InRpdGxlIjoiRmFsbGJhY2sgQ2hhbm"
                "5lbCIsImRlc2NyaXB0aW9uIjoiRkIgZGVzYyIsInNlY3Rp"
                "b25zIjpbeyJ2aWRlb3MiOlt7Imhhc2hlZElkIjoidmlkMDA"
                "wMDAwMSIsIm5hbWUiOiJGQiBPbmUifV0sImVwaXNvZGVzIj"
                "pbeyJoYXNoZWRJZCI6InZpZDAwMDAwMDIiLCJuYW1lIjoiR"
                "kIgVHdvIn1dfV19XX0=\";</script></html>");

        // --- abematv ---
        if (has("abema.tv/video/episode/194-25_s2_p1"))
            return mk(
                "<html><head>"
                "<link rel=\"canonical\" "
                "href=\"https://abema.tv/video/episode/"
                "194-25_s2_p1\">"
                "<meta property=\"og:image\" "
                "content=\"https://img.example.com/og.jpg"
                "?w=1280\">"
                "<script type=\"application/ld+json\">"
                "{\"@context\":\"https://schema.org\","
                "\"@type\":\"VideoObject\",\"name\":\"LD Name\","
                "\"description\":\"LD desc\","
                "\"duration\":\"PT24M30S\","
                "\"uploadDate\":\"2023-06-09T12:00:00+09:00\","
                "\"thumbnailUrl\":\"https://img.example.com/"
                "ld.jpg\",\"interactionCount\":999}"
                "</script></head><body>"
                "<span class=\"x EpisodeTitleBlock__title\">"
                "Episode Title</span>"
                "<p class=\"com-video-EpisodeDetailsBlock__"
                "content\"><span class=\"y\">Block "
                "description</span></p><div>rest</div>"
                "<ul><li><span>Home</span></li></ul>"
                "</span></li></ul>"
                "<script type=\"application/ld+json\">"
                "{\"@type\":\"BreadcrumbList\","
                "\"itemListElement\":[{\"name\":\"Home\"},"
                "{\"name\":\"Anime\"},"
                "{\"name\":\"Breadcrumb Series\"},"
                "{\"name\":\"Breadcrumb Episode\"}]}"
                "</script></body></html>");
        if (has("api.abema.io/v1/video/programs/194-25_s2_p1"))
            return mk(
                R"J({"label":{"free":true},"series":{"title":"API Series"},"season":{"name":"Season 2","sequence":2},"episode":{"number":1,"title":"API Episode","content":"API content"}})J");
        if (has("abema.tv/video/episode/87-877_s1282_p31047"))
            return mk(
                "<html><head>"
                "<meta name=\"description\" content=\"Cool "
                "showアニメの動画を無料で見るならABEMA！\">"
                "</head><body>no title block</body></html>");
        if (has("api.abema.io/v1/video/programs/"
                "87-877_s1282_p31047"))
            return mk(
                R"J({"label":{"free":false},"series":{"title":"Premium Series"},"season":{"name":"S1282","sequence":1282},"episode":{"number":31047,"title":"Premium Episode","content":"Premium content"}})J");
        if (has("abema.tv/channels/anime-live2/slots/"
                "E8tvAnMJ7a9a5d"))
            return mk(
                "<html><body>"
                "<span class=\"com-m-Thumbnail__image\"></span>"
                "<script type=\"application/ld+json\">"
                "{\"caption\":\"Slot Caption\"}</script>"
                "<span class=\"z SlotSummary w\">Slot "
                "summary</span></div><div>rest</div>"
                "</body></html>");
        if (has("api.abema.io/v1/media/slots/E8tvAnMJ7a9a5d"))
            return mk(
                R"J({"slot":{"flags":{"timeshiftFree":false}}})J");
        if (has("abema.tv/now-on-air/abema-anime"))
            return mk("<html><body>live page</body></html>");
        if (has("abema.tv/now-on-air/news-global") ||
            has("abema.tv/now-on-air/missing-chan"))
            return mk(
                "<html><body><span class=\"x "
                "EpisodeTitleBlock__title\">Live "
                "Title</span></body></html>");
        if (has("api.abema.io/v1/timetable/dataSet"))
            return mk(
                R"J({"slots":[{"channelId":"other","startAt":0,"endAt":9999999999,"title":"Other"},{"channelId":"abema-anime","startAt":0,"endAt":9999999999,"title":"Now Airing"}]})J");
        if (has("api.abema.io/v1/channels"))
            return mk(
                R"J({"channels":[{"id":"abema-anime","playback":{"hls":"https://cdn.example.com/abema/live.m3u8"}},{"id":"news-global","playback":{"hls":"https://cdn.example.com/abema/news.m3u8"}}]})J");
        if (has("vod-abematv.akamaized.net") ||
            has("cdn.example.com/abema/live.m3u8") ||
            has("cdn.example.com/abema/news.m3u8"))
            return mk(kBAbemaM3u8);
        if (has("api.abema.io/v1/video/series/90-1887/programs")) {
            int offset = 0;
            auto it = req.query.find("offset");
            if (it != req.query.end())
                offset = std::stoi(it->second);
            std::string programs;
            int count = offset == 0 ? 25 : 2;
            for (int i = 1; i <= count; ++i) {
                if (i > 1) programs += ",";
                programs += "{\"id\":\"ep" +
                            std::to_string(offset + i) + "\"}";
            }
            return mk("{\"programs\":[" + programs + "]}");
        }
        if (has("api.abema.io/v1/video/series/90-1887"))
            return mk(
                R"J({"version":3,"title":"Series Title","content":"Series content"})J");
        return std::nullopt;
    };
    ExtractContext ctx = make_context(
        fetch, params,
        [](const std::string& w) { b_warnings.push_back(w); });
    return ctx;
}

static std::vector<std::shared_ptr<InfoExtractor>>
b_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_batch4_b_extractors(out);
    return out;
}
static InfoExtractor* b_t_find(const std::string& url) {
    static auto extractors = b_t_extractors();
    for (auto& ie : extractors)
        if (ie->suitable(url)) return ie.get();
    return nullptr;
}
static Value b_t_extract(const std::string& url,
                         ExtractContext& ctx) {
    InfoExtractor* ie = b_t_find(url);
    if (!ie) throw UnsupportedError(url);
    return ie->real_extract(url, ctx);
}
static std::string b_t_error(
    const std::function<void()>& fn) {
    try {
        fn();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

static void b_test_dispatch() {
    auto extractors = b_t_extractors();
    CHECK_EQ(extractors.size(), size_t(8));
    std::vector<std::string> keys;
    for (auto& ie : extractors) keys.push_back(ie->ie_key());
    // Upstream _extractors.py dispatch order (not load-bearing;
    // patterns are disjoint -- see draft header / oracle).
    CHECK(keys == std::vector<std::string>({
                      "AbemaTV",
                      "AbemaTVTitle",
                      "Weibo",
                      "WeiboUser",
                      "WeiboVideo",
                      "WistiaChannel",
                      "Wistia",
                      "WistiaPlaylist",
                  }));
    auto key_of = [](const std::string& url) {
        InfoExtractor* ie = b_t_find(url);
        return ie ? ie->ie_key() : std::string();
    };
    CHECK_EQ(key_of("https://weibo.com/7827771738/N4xlMvjhI"),
             std::string("Weibo"));
    CHECK_EQ(key_of("https://m.weibo.cn/status/4189191225395228"),
             std::string("Weibo"));
    CHECK_EQ(key_of("https://m.weibo.cn/detail/4189191225395228"),
             std::string("Weibo"));
    CHECK_EQ(key_of("https://weibo.com/tv/show/"
                    "1034:4797699866951785?from=old"),
             std::string("WeiboVideo"));
    CHECK_EQ(key_of("https://weibo.com/tv/show/"
                    "1034:633c288cc043d0ca7808030f1157da64"),
             std::string("WeiboVideo"));
    CHECK_EQ(key_of("https://video.weibo.com/show?"
                    "fid=1034:4967272104787984"),
             std::string("WeiboVideo"));
    CHECK_EQ(key_of("https://weibo.com/u/2066652961?tabtype=video"),
             std::string("WeiboUser"));
    CHECK_EQ(key_of("wistia:a6ndpko1wg"), std::string("Wistia"));
    CHECK_EQ(key_of("http://fast.wistia.net/embed/iframe/"
                    "sh7fpupwlt"),
             std::string("Wistia"));
    CHECK_EQ(key_of("https://fast.wistia.com/embed/medias/"
                    "sh7fpupwlt.json"),
             std::string("Wistia"));
    CHECK_EQ(key_of("https://fast.wistia.net/embed/playlists/"
                    "aodt9etokc"),
             std::string("WistiaPlaylist"));
    CHECK_EQ(key_of("wistiachannel:3802iirk0l"),
             std::string("WistiaChannel"));
    CHECK_EQ(key_of("https://fast.wistia.net/embed/channel/"
                    "3802iirk0l?wmediaid=sp5dqjzw3n"),
             std::string("WistiaChannel"));
    CHECK_EQ(key_of("https://abema.tv/video/episode/"
                    "194-25_s2_p1"),
             std::string("AbemaTV"));
    CHECK_EQ(key_of("https://abema.tv/now-on-air/abema-anime"),
             std::string("AbemaTV"));
    CHECK_EQ(key_of("https://abema.tv/channels/anime-live2/"
                    "slots/E8tvAnMJ7a9a5d"),
             std::string("AbemaTV"));
    CHECK_EQ(key_of("https://abema.tv/video/title/90-1887"),
             std::string("AbemaTVTitle"));
    CHECK_EQ(key_of("https://abema.tv/video/title/"
                    "26-2mzbynr-cph?s=26-2mzbynr-cph_s40"),
             std::string("AbemaTVTitle"));
    CHECK_EQ(key_of("https://example.com/video/123"),
             std::string());
    CHECK_EQ(key_of("https://weibo.com/tv/show/1034:123"),
             std::string());
    CHECK_EQ(key_of("wistia:TOOSHORT"), std::string());
}

static void b_test_weibo() {
    ExtractContext ctx = b_t_ctx();
    Value info = b_t_extract(
        "https://weibo.com/7827771738/N4xlMvjhI", ctx);
    CHECK_EQ(b_t_str(info, "id"),
             std::string("4910815147462302"));
    CHECK_EQ(b_t_str(info, "extractor_key"),
             std::string("Weibo"));
    CHECK_EQ(b_t_str(info, "extractor"), std::string("Weibo"));
    CHECK_EQ(b_t_str(info, "display_id"),
             std::string("N4xlMvjhI"));
    // Title: newline flattened, truncated to 72 chars.
    CHECK_EQ(b_t_str(info, "title").size(), size_t(72));
    CHECK(b_t_contains(b_t_str(info, "title"), "Line1 xxx"));
    CHECK(b_t_contains(b_t_str(info, "title"), "..."));
    CHECK(b_t_contains(b_t_str(info, "alt_title"), "Line1\n"));
    CHECK_EQ(b_t_str(info, "description"),
             std::string("post text"));
    CHECK_EQ(b_t_num(info, "duration"), 918);
    CHECK_EQ(b_t_num(info, "timestamp"), 1686312819);
    CHECK_EQ(b_t_str(info, "thumbnail"),
             std::string("https://img.example.com/pic.jpg"));
    CHECK_EQ(b_t_str(info, "uploader"), std::string("Uploader"));
    CHECK_EQ(b_t_str(info, "uploader_id"),
             std::string("7827771738"));
    CHECK_EQ(b_t_str(info, "uploader_url"),
             std::string("https://weibo.com/u/7827771738"));
    CHECK_EQ(b_t_num(info, "view_count"), 1234);
    CHECK_EQ(b_t_num(info, "like_count"), 42);
    CHECK_EQ(b_t_num(info, "repost_count"), 7);
    CHECK_EQ(b_t_arr(info, "tags"), size_t(2));
    CHECK_EQ(b_t_at(info, "tags", 0).as_string(),
             std::string("alpha"));
    CHECK_EQ(b_t_at(info, "_old_archive_ids", 0).as_string(),
             std::string("weibomobile 4910815147462302"));
    CHECK_EQ(b_t_str(*info.find("http_headers"), "Referer"),
             std::string("https://weibo.com/"));
    // Bad-url playback item dropped; bitrate 0 -> no tbr.
    CHECK_EQ(b_t_arr(info, "formats"), size_t(2));
    const Value& f0 = b_t_at(info, "formats", 0);
    CHECK_EQ(b_t_str(f0, "format_id"), std::string("mp4_720p"));
    CHECK_EQ(b_t_str(f0, "format"), std::string("720p"));
    CHECK_EQ(b_t_str(f0, "ext"), std::string("mp4"));
    CHECK_EQ(b_t_num(f0, "tbr"), 2000);
    CHECK_EQ(b_t_str(f0, "vcodec"), std::string("h264"));
    CHECK_EQ(b_t_num(f0, "fps"), 30);
    CHECK_EQ(b_t_num(f0, "width"), 1280);
    CHECK_EQ(b_t_num(f0, "filesize"), 100000);
    CHECK_EQ(b_t_str(f0, "acodec"), std::string("aac"));
    CHECK_EQ(b_t_num(f0, "asr"), 44100);
    CHECK_EQ(b_t_num(f0, "audio_channels"), 2);
    CHECK(!b_t_has(b_t_at(info, "formats", 1), "tbr"));
    const BReq* req =
        b_t_seen_first("weibo.com/ajax/statuses/show");
    CHECK(req != nullptr);
    CHECK_EQ(req->query.at("id"), std::string("N4xlMvjhI"));
    CHECK_EQ(req->headers.at("Referer"),
             std::string("https://weibo.com/"));

    // mix_media_info: pic and type-less items dropped.
    ctx = b_t_ctx();
    Value mix =
        b_t_extract("https://m.weibo.cn/detail/MIX1", ctx);
    CHECK_EQ(b_t_str(mix, "_type"), std::string("playlist"));
    CHECK_EQ(b_t_str(mix, "id"), std::string("MIX1"));
    CHECK_EQ(b_t_arr(mix, "entries"), size_t(2));
    CHECK_EQ(b_t_str(b_t_at(mix, "entries", 0), "id"),
             std::string("vid1"));
    CHECK_EQ(b_t_str(b_t_at(mix, "entries", 0), "title"),
             std::string("Mix One"));
    CHECK_EQ(b_t_str(b_t_at(mix, "entries", 1), "id"),
             std::string("vid2"));

    // Fallback formats from nested label= URLs, deduped.
    ctx = b_t_ctx();
    Value fall =
        b_t_extract("https://weibo.com/0/FALL1", ctx);
    CHECK_EQ(b_t_str(fall, "id"), std::string("fall1"));
    CHECK_EQ(b_t_arr(fall, "formats"), size_t(2));
    const Value& ff0 = b_t_at(fall, "formats", 0);
    CHECK_EQ(b_t_str(ff0, "format_id"), std::string("720p"));
    CHECK_EQ(b_t_num(ff0, "width"), 1280);
    CHECK_EQ(b_t_num(ff0, "height"), 720);
    CHECK_EQ(b_t_num(ff0, "filesize"), 777);
    CHECK_EQ(b_t_num(ff0, "tbr"), 1500);
    const Value& ff1 = b_t_at(fall, "formats", 1);
    // No template= in the URL: the whole label/template regex
    // fails upstream, so format_id is None and the
    // video_details lookup (startswith(None)) drops out too.
    CHECK(!b_t_has(ff1, "format_id"));
    CHECK(!b_t_has(ff1, "width"));
    CHECK(!b_t_has(ff1, "filesize"));

    // Passport redirect: one bare retry (no cookie update).
    ctx = b_t_ctx();
    Value pass =
        b_t_extract("https://weibo.com/0/PASS1", ctx);
    CHECK_EQ(b_t_str(pass, "title"),
             std::string("After Passport"));
    CHECK_EQ(b_t_seen_count("weibo.com/ajax/statuses/show"), 2);

    // WeiboVideo: POST component API -> url_result to Weibo.
    ctx = b_t_ctx();
    Value video = b_t_extract(
        "https://weibo.com/tv/show/1034:4797699866951785", ctx);
    CHECK_EQ(b_t_str(video, "_type"), std::string("url"));
    CHECK_EQ(b_t_str(video, "url"),
             std::string("https://weibo.com/0/4797700463137878"));
    CHECK_EQ(b_t_str(video, "ie_key"), std::string("Weibo"));
    req = b_t_seen_first("weibo.com/tv/api/component");
    CHECK(req != nullptr);
    CHECK(req->has_data);
    CHECK_EQ(req->data,
             std::string("data={\"Component_Play_Playinfo\":"
                         "{\"oid\":\"1034:4797699866951785\"}}"));
    CHECK_EQ(req->query.at("page"),
             std::string("/tv/show/1034:4797699866951785"));
    CHECK_EQ(req->headers.at("Referer"),
             std::string("https://weibo.com/tv/show/"
                         "1034:4797699866951785"));

    // WeiboUser playlist over two cursor pages.
    ctx = b_t_ctx();
    Value user = b_t_extract(
        "https://weibo.com/u/2066652961?tabtype=video", ctx);
    CHECK_EQ(b_t_str(user, "_type"), std::string("playlist"));
    CHECK_EQ(b_t_str(user, "id"), std::string("2066652961"));
    CHECK_EQ(b_t_str(user, "title"),
             std::string("Chan User的视频"));
    CHECK_EQ(b_t_str(user, "description"),
             std::string("Chan User的全部视频"));
    CHECK_EQ(b_t_str(user, "uploader"),
             std::string("Chan User"));
    CHECK_EQ(b_t_arr(user, "entries"), size_t(3));
    CHECK_EQ(b_t_str(b_t_at(user, "entries", 2), "id"),
             std::string("u3"));
    CHECK_EQ(b_t_seen_count("getWaterFallContent"), 2);

    // --no-playlist + layerid -> single video url_result.
    ctx = b_t_ctx(Value::object({{"noplaylist", Value(true)}}));
    Value single = b_t_extract(
        "https://weibo.com/u/7610808848?tabtype=newVideo"
        "&layerid=4967273022359838",
        ctx);
    CHECK_EQ(b_t_str(single, "_type"), std::string("url"));
    CHECK_EQ(b_t_str(single, "url"),
             std::string("https://weibo.com/7610808848/"
                         "4967273022359838"));
    CHECK_EQ(b_t_str(single, "ie_key"), std::string("Weibo"));
    CHECK_EQ(b_t_str(single, "id"),
             std::string("4967273022359838"));
    CHECK_EQ(b_t_seen_count("getWaterFallContent"), 0);
}

static void b_test_wistia() {
    ExtractContext ctx = b_t_ctx();
    Value info = b_t_extract("wistia:a6ndpko1wg", ctx);
    CHECK_EQ(b_t_str(info, "id"), std::string("a6ndpko1wg"));
    CHECK_EQ(b_t_str(info, "title"),
             std::string("Wistia Title"));
    CHECK_EQ(b_t_str(info, "description"),
             std::string("Wistia desc"));
    CHECK_EQ(b_t_num(info, "duration"), 966);
    CHECK_EQ(b_t_num(info, "timestamp"), 1616614369);
    // preview/storyboard/processing assets skipped; the hls
    // asset yields a ts format before the m3u8_native one.
    CHECK_EQ(b_t_arr(info, "formats"), size_t(5));
    const Value& f0 = b_t_at(info, "formats", 0);
    CHECK_EQ(b_t_str(f0, "format_id"), std::string("original"));
    CHECK_EQ(b_t_num(f0, "quality"), 1);
    CHECK_EQ(b_t_num(f0, "tbr"), 5000);
    CHECK_EQ(b_t_str(f0, "ext"), std::string("mp4"));
    CHECK_EQ(b_t_str(f0, "container"), std::string("mp4"));
    CHECK_EQ(b_t_num(f0, "filesize"), 99999);
    const Value& f1 = b_t_at(info, "formats", 1);
    CHECK_EQ(b_t_str(f1, "format_id"), std::string("hd-720p"));
    CHECK(!b_t_has(f1, "tbr"));  // bitrate 0 -> None
    const Value& f2 = b_t_at(info, "formats", 2);
    CHECK_EQ(b_t_str(f2, "vcodec"), std::string("none"));
    CHECK(!b_t_has(f2, "width"));
    const Value& f3 = b_t_at(info, "formats", 3);
    CHECK_EQ(b_t_str(f3, "format_id"),
             std::string("ts-1080p"));
    CHECK_EQ(b_t_str(f3, "ext"), std::string("ts"));
    CHECK_EQ(b_t_str(f3, "url"),
             std::string("https://cdn.example.com/w/hls.ts"));
    const Value& f4 = b_t_at(info, "formats", 4);
    CHECK_EQ(b_t_str(f4, "format_id"),
             std::string("hls-1080p"));
    CHECK_EQ(b_t_str(f4, "ext"), std::string("mp4"));
    CHECK_EQ(b_t_str(f4, "protocol"),
             std::string("m3u8_native"));
    // still_image -> thumbnail; ext sniffing is not ported, so
    // the .bin suffix stays .bin (HEAD deviation).
    CHECK_EQ(b_t_arr(info, "thumbnails"), size_t(1));
    CHECK_EQ(b_t_str(b_t_at(info, "thumbnails", 0), "url"),
             std::string("https://cdn.example.com/w/still.bin"));
    CHECK_EQ(b_t_num(b_t_at(info, "thumbnails", 0), "width"),
             640);
    const Value* subs = info.find("subtitles");
    CHECK(subs != nullptr && subs->is_object());
    CHECK_EQ(b_t_arr(*subs, "en"), size_t(1));
    CHECK_EQ(b_t_str(b_t_at(*subs, "en", 0), "url"),
             std::string("http://fast.wistia.net/embed/"
                         "captions/a6ndpko1wg.vtt?language=en"));
    CHECK(b_t_has(*subs, "ja"));
    const BReq* req =
        b_t_seen_first("embed/medias/a6ndpko1wg.json");
    CHECK(req != nullptr);
    // Referer falls back to the embed base URL for wistia: URLs.
    CHECK_EQ(req->headers.at("Referer"),
             std::string("http://fast.wistia.net/embed/medias/"
                         "a6ndpko1wg"));

    // Embed-config error field.
    ctx = b_t_ctx();
    std::string err = b_t_error([&] {
        b_t_extract("wistia:error12345", ctx);
    });
    CHECK(b_t_contains(err,
                       "Error while getting the playlist: "
                       "media gone"));

    // Password-protected: no password, wrong password, correct.
    ctx = b_t_ctx();
    err = b_t_error(
        [&] { b_t_extract("wistia:pass123456", ctx); });
    CHECK(b_t_contains(err, "password-protected"));
    ctx = b_t_ctx(Value::object(
        {{"video_password", Value("wrong-fixture")}}));
    err = b_t_error(
        [&] { b_t_extract("wistia:pass123456", ctx); });
    CHECK(b_t_contains(err, "Invalid video password"));
    req = b_t_seen_first("embed/medias/pass123456.json");
    CHECK(req != nullptr);
    CHECK_EQ(req->query.at("password"),
             std::string("wrong-fixture"));
    ctx = b_t_ctx(Value::object(
        {{"video_password", Value("correct-fixture")}}));
    Value unlocked = b_t_extract("wistia:pass123456", ctx);
    CHECK_EQ(b_t_str(unlocked, "title"),
             std::string("Unlocked"));
    CHECK_EQ(b_t_arr(unlocked, "formats"), size_t(0));

    // Playlist: entries without embed_config skipped.
    ctx = b_t_ctx();
    Value playlist = b_t_extract(
        "https://fast.wistia.net/embed/playlists/aodt9etokc",
        ctx);
    CHECK_EQ(b_t_str(playlist, "_type"),
             std::string("playlist"));
    CHECK_EQ(b_t_str(playlist, "id"), std::string("aodt9etokc"));
    CHECK_EQ(b_t_arr(playlist, "entries"), size_t(1));
    CHECK_EQ(b_t_str(b_t_at(playlist, "entries", 0), "id"),
             std::string("a6ndpko1wg"));

    // Channel: videos then episodes per section, id-less and
    // title-less handling.
    ctx = b_t_ctx();
    Value channel = b_t_extract(
        "https://fast.wistia.net/embed/channel/3802iirk0l",
        ctx);
    CHECK_EQ(b_t_str(channel, "id"),
             std::string("3802iirk0l"));
    CHECK_EQ(b_t_str(channel, "title"), std::string("The Roof"));
    CHECK_EQ(b_t_str(channel, "description"),
             std::string("Roof desc"));
    CHECK_EQ(b_t_arr(channel, "entries"), size_t(3));
    CHECK_EQ(b_t_str(b_t_at(channel, "entries", 0), "url"),
             std::string("wistia:sp5dqjzw3n"));
    CHECK_EQ(b_t_str(b_t_at(channel, "entries", 0), "title"),
             std::string("Ep One"));
    CHECK_EQ(b_t_str(b_t_at(channel, "entries", 0), "ie_key"),
             std::string("Wistia"));
    CHECK_EQ(b_t_str(b_t_at(channel, "entries", 1), "url"),
             std::string("wistia:ep00000002"));
    CHECK(!b_t_has(b_t_at(channel, "entries", 2), "title"));

    // --no-playlist + wmediaid -> single wistia: url_result.
    ctx = b_t_ctx(Value::object({{"noplaylist", Value(true)}}));
    Value single = b_t_extract(
        "https://fast.wistia.net/embed/channel/3802iirk0l"
        "?wchannelid=3802iirk0l&wmediaid=sp5dqjzw3n",
        ctx);
    CHECK_EQ(b_t_str(single, "_type"), std::string("url"));
    CHECK_EQ(b_t_str(single, "url"),
             std::string("wistia:sp5dqjzw3n"));
    CHECK_EQ(b_t_str(single, "ie_key"), std::string("Wistia"));
    CHECK_EQ(b_t_seen_count("embed/channel"), 0);

    // Channel JSON API error -> webpage jsonp fallback.
    ctx = b_t_ctx();
    Value fallback = b_t_extract(
        "https://fast.wistia.net/embed/channel/sapab9p6qd",
        ctx);
    CHECK_EQ(b_t_str(fallback, "title"),
             std::string("Fallback Channel"));
    CHECK_EQ(b_t_str(fallback, "description"),
             std::string("FB desc"));
    CHECK_EQ(b_t_arr(fallback, "entries"), size_t(2));
    CHECK_EQ(b_t_str(b_t_at(fallback, "entries", 0), "url"),
             std::string("wistia:vid0000001"));
    CHECK_EQ(b_t_warning_count("falling back to webpage"), 1);
}

static void b_test_abematv() {
    ExtractContext ctx = b_t_ctx();
    Value info = b_t_extract(
        "https://abema.tv/video/episode/194-25_s2_p1", ctx);
    CHECK_EQ(b_t_str(info, "id"),
             std::string("194-25_s2_p1"));
    CHECK_EQ(b_t_str(info, "title"),
             std::string("Episode Title"));
    CHECK_EQ(b_t_str(info, "description"),
             std::string("Block description"));
    // API series/season overwrite breadcrumb + canonical.
    CHECK_EQ(b_t_str(info, "series"), std::string("API Series"));
    CHECK_EQ(b_t_str(info, "episode"),
             std::string("Breadcrumb Episode"));
    CHECK_EQ(b_t_str(info, "season"), std::string("Season 2"));
    CHECK_EQ(b_t_num(info, "season_number"), 2);
    CHECK_EQ(b_t_num(info, "episode_number"), 1);
    // JSON-LD leftovers survive the update.
    CHECK_EQ(b_t_num(info, "duration"), 1470);
    CHECK(b_t_has(info, "timestamp"));
    CHECK_EQ(b_t_num(info, "view_count"), 999);
    CHECK_EQ(b_t_str(info, "availability"),
             std::string("public"));
    CHECK(info.find("is_live") != nullptr &&
          !info.find("is_live")->as_bool());
    CHECK_EQ(b_t_arr(info, "formats"), size_t(2));
    CHECK(b_t_has(info, "subtitles"));
    // og:image wins over JSON-LD thumbnail, query stripped.
    CHECK_EQ(b_t_arr(info, "thumbnails"), size_t(1));
    CHECK_EQ(b_t_str(b_t_at(info, "thumbnails", 0), "url"),
             std::string("https://img.example.com/og.jpg"));
    const BReq* req =
        b_t_seen_first("api.abema.io/v1/video/programs/");
    CHECK(req != nullptr);
    // Placeholder token only; no real key material (see draft).
    CHECK_EQ(req->headers.at("Authorization"),
             std::string("Bearer PLACEHOLDER_DEVICE_TOKEN"));
    CHECK_EQ(b_t_seen_count("vod-abematv.akamaized.net/program/"
                            "194-25_s2_p1/playlist.m3u8"),
             1);

    // Premium episode: warning + premium_only, og description
    // suffix stripped, canonical s1282_p31047 out of range so
    // the API numbers (also out of canonical range) stand.
    ctx = b_t_ctx();
    Value premium = b_t_extract(
        "https://abema.tv/video/episode/87-877_s1282_p31047",
        ctx);
    CHECK_EQ(b_t_str(premium, "title"),
             std::string("Premium Episode"));
    CHECK_EQ(b_t_str(premium, "description"),
             std::string("Cool show"));
    CHECK_EQ(b_t_str(premium, "availability"),
             std::string("premium_only"));
    CHECK_EQ(b_t_warning_count("premium-only"), 1);
    CHECK_EQ(b_t_num(premium, "season_number"), 1282);
    CHECK_EQ(b_t_num(premium, "episode_number"), 31047);
    CHECK(!b_t_has(premium, "thumbnails"));

    // Slot: caption title fallback, SlotSummary description.
    ctx = b_t_ctx();
    Value slot = b_t_extract(
        "https://abema.tv/channels/anime-live2/slots/"
        "E8tvAnMJ7a9a5d",
        ctx);
    CHECK_EQ(b_t_str(slot, "id"),
             std::string("E8tvAnMJ7a9a5d"));
    CHECK_EQ(b_t_str(slot, "title"),
             std::string("Slot Caption"));
    CHECK_EQ(b_t_str(slot, "description"),
             std::string("Slot summary"));
    CHECK_EQ(b_t_str(slot, "availability"),
             std::string("premium_only"));
    CHECK_EQ(b_t_arr(slot, "formats"), size_t(2));
    CHECK_EQ(b_t_seen_count("vod-abematv.akamaized.net/slot/"
                            "E8tvAnMJ7a9a5d/playlist.m3u8"),
             1);

    // now-on-air: timetable title, live warnings, channel hls.
    ctx = b_t_ctx();
    Value live = b_t_extract(
        "https://abema.tv/now-on-air/abema-anime", ctx);
    CHECK_EQ(b_t_str(live, "id"), std::string("abema-anime"));
    CHECK_EQ(b_t_str(live, "title"),
             std::string("Now Airing"));
    CHECK(info.find("is_live") != nullptr);
    CHECK(live.find("is_live")->as_bool());
    CHECK_EQ(b_t_arr(live, "formats"), size_t(2));
    CHECK_EQ(b_t_warning_count("livestream"), 1);
    CHECK_EQ(b_t_warning_count("Streamlink"), 1);
    CHECK_EQ(b_t_seen_count("api.abema.io/v1/timetable"), 1);
    CHECK_EQ(b_t_seen_count("cdn.example.com/abema/live.m3u8"),
             1);

    // news-global sends division=1 to the channels API.
    ctx = b_t_ctx();
    Value news = b_t_extract(
        "https://abema.tv/now-on-air/news-global", ctx);
    CHECK_EQ(b_t_str(news, "title"), std::string("Live Title"));
    req = b_t_seen_first("api.abema.io/v1/channels");
    CHECK(req != nullptr);
    CHECK_EQ(req->query.at("division"), std::string("1"));

    // Unknown on-air channel -> expected ExtractorError.
    ctx = b_t_ctx();
    std::string err = b_t_error([&] {
        b_t_extract("https://abema.tv/now-on-air/missing-chan",
                    ctx);
    });
    CHECK(b_t_contains(err,
                       "Cannot find on-air missing-chan "
                       "channel."));

    // Title playlist: 25 + 2 eager pages.
    ctx = b_t_ctx();
    Value title =
        b_t_extract("https://abema.tv/video/title/90-1887", ctx);
    CHECK_EQ(b_t_str(title, "_type"), std::string("playlist"));
    CHECK_EQ(b_t_str(title, "id"), std::string("90-1887"));
    CHECK_EQ(b_t_str(title, "title"),
             std::string("Series Title"));
    CHECK_EQ(b_t_str(title, "description"),
             std::string("Series content"));
    CHECK_EQ(b_t_arr(title, "entries"), size_t(27));
    CHECK_EQ(b_t_str(b_t_at(title, "entries", 0), "url"),
             std::string("https://abema.tv/video/episode/ep1"));
    CHECK_EQ(b_t_str(b_t_at(title, "entries", 26), "url"),
             std::string("https://abema.tv/video/episode/ep27"));
    CHECK_EQ(b_t_seen_count("/programs"), 2);
    req = b_t_seen_first("/programs");
    CHECK(req != nullptr);
    CHECK_EQ(req->query.at("seriesVersion"), std::string("3"));
    CHECK_EQ(req->query.at("offset"), std::string("0"));
    CHECK_EQ(req->query.at("limit"), std::string("25"));
    CHECK_EQ(req->query.at("order"), std::string("seq"));
    CHECK(req->query.count("seasonId") == 0);
    // _call_api uses lowercase 'bearer' upstream.
    CHECK_EQ(req->headers.at("Authorization"),
             std::string("bearer PLACEHOLDER_DEVICE_TOKEN"));

    // Season query param is forwarded as seasonId.
    ctx = b_t_ctx();
    Value seasoned = b_t_extract(
        "https://abema.tv/video/title/90-1887?s=90-1887_s2",
        ctx);
    CHECK_EQ(b_t_arr(seasoned, "entries"), size_t(27));
    req = b_t_seen_first("/programs");
    CHECK(req != nullptr);
    CHECK_EQ(req->query.at("seasonId"),
             std::string("90-1887_s2"));
}

static void test_batch4_b() {
    b_test_dispatch();
    b_test_weibo();
    b_test_wistia();
    b_test_abematv();
}

#ifdef BATCH4_B_STANDALONE_MAIN
int main() {
    test_batch4_b();
    return test_finish("batch4_b");
}
#endif

// DRAFT tests for batch4 part C: archiveorg.py + cbs.py.
// Canned fixtures only; no real site is contacted.
// Fixtures/expected values mirror batch4_draft_c_oracle.py.
//
// Coordinator: paste into the batch4 test file as a self-contained
// section (all names c_-prefixed to avoid collisions with parts
// A/B) and call test_batch4_c() from main(). Registration order
// inside this part is not load-bearing (hosts are disjoint; see
// batch4_draft_c.cpp header), and the dispatch checks pin the
// registration set/order, the YoutubeWebArchive match_id()
// residual deviation (nullopt for ytarchive: URLs), and CBS
// _WORKING=False.
// Standalone check used while drafting:
//   g++ -std=c++17 -DBATCH4_C_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests batch4_draft_c.cpp batch4_draft_c_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_batch4_c
#include <algorithm>
#include <cstdio>
#include <functional>
#include <memory>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"

namespace ytdlp {
// Declared in batch4_draft_c.cpp (coordinator: group header).
void register_batch4_c_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

using namespace ytdlp;

static bool c_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool c_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string c_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double c_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1;
}
static size_t c_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& c_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log ("url|vid=..|data=..|q:k=v,..|h:k=v,..") +
// warnings (reset by c_ctx()).
static std::vector<std::string> c_seen;
static std::vector<std::string> c_warnings;
static int c_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : c_seen)
        if (c_contains(u, sub)) ++n;
    return n;
}
static bool c_seen_any(const std::string& sub) {
    return c_seen_count(sub) > 0;
}

static const char* kCArchiveEmbed1 =
    "<html><body><play-av playlist='[{\"orig\":\"song one.mp3\","
    "\"artist\":\"The Artist\",\"title\":\"Song One\",\"tracks\":["
    "{\"kind\":\"subtitles\",\"label\":\"en\",\"file\":"
    "\"/subs/en.vtt\"},{\"kind\":\"captions\",\"label\":\"fr\","
    "\"file\":\"subs/fr.vtt\"}]}]'></play-av></body></html>";
static const char* kCArchiveMetadata1 =
    "{\"metadata\":{\"identifier\":\"item1\",\"title\":\"Item "
    "Title\",\"description\":[\"<p>Hello</p>\",\"world\"],"
    "\"uploader\":\"up@example.com\",\"creator\":[\"Creator A\","
    "\"Creator B\"],\"licenseurl\":\"https://example.com/license\","
    "\"date\":\"2020-01-02\",\"publicdate\":\"2020-01-03 04:05:06\","
    "\"venue\":\"The Venue\",\"year\":\"1999\"},\"files\":["
    "{\"name\":\"song one.mp3\",\"source\":\"original\",\"format\":"
    "\"MP3\",\"length\":\"62.5\",\"track\":\"3\",\"album\":\"The "
    "Album\",\"disc\":\"1\",\"year\":\"2001\",\"size\":\"12345\","
    "\"width\":\"640\",\"height\":\"360\"},"
    "{\"name\":\"song one.ogg\",\"original\":\"song one.mp3\","
    "\"source\":\"derivative\",\"format\":\"Ogg Vorbis\",\"size\":"
    "\"999\"},"
    "{\"name\":\"thumb.jpg\",\"original\":\"song one.mp3\","
    "\"format\":\"Thumbnail\",\"width\":\"320\",\"height\":\"999\","
    "\"size\":\"45\"},"
    "{\"name\":\"secret.mp4\",\"original\":\"song one.mp3\","
    "\"source\":\"original\",\"format\":\"MPEG4\",\"private\":true},"
    "{\"name\":\"notes.txt\",\"original\":\"song one.mp3\","
    "\"source\":\"original\",\"format\":\"Text\"},"
    "{\"name\":\"other.mp4\",\"source\":\"original\",\"format\":"
    "\"MPEG4\"}],"
    "\"reviews\":[{\"review_id\":\"r1\",\"reviewer\":\"Reviewer\","
    "\"reviewtitle\":\"Great\",\"reviewbody\":\"Loved it\","
    "\"createdate\":\"2021-06-07 08:09:10\"},{\"reviewer\":null,"
    "\"reviewbody\":null,\"createdate\":null}]}";
static const char* kCArchiveEmbed2 =
    "<html><body><play-av playlist='[{\"orig\":\"a.mp4\",\"title\":"
    "\"A\"},{\"orig\":\"b.mp3\",\"title\":\"B\"}]'></play-av>"
    "</body></html>";
static const char* kCArchiveMetadata2 =
    "{\"metadata\":{\"identifier\":\"item2\",\"title\":\"Playlist "
    "Title\"},\"files\":["
    "{\"name\":\"a.mp4\",\"source\":\"original\",\"format\":"
    "\"MPEG4\",\"length\":\"10\"},"
    "{\"name\":\"b.mp3\",\"source\":\"original\",\"format\":"
    "\"MP3\",\"length\":\"20\"},"
    "{\"name\":\"a.jpg\",\"original\":\"a.mp4\",\"format\":"
    "\"Thumbnail\",\"width\":\"100\",\"height\":\"50\",\"size\":"
    "\"7\"}]}";

static const char* kCYtVideoInfo =
    "{\"formats\":["
    "{\"url\":\"https://rr1.example.com/videoplayback?itag=18&"
    "clen=12345\",\"ext\":\"mp4\"},"
    "{\"url\":\"https://rr1.example.com/videoplayback?itag=999\"},"
    "{\"url\":\"notaurl?itag=22\"},{\"ext\":\"mp4\"}]}";
static const char* kCYtVideoInfoDmux =
    "{\"dmux\":true,\"formats\":{"
    "\"video\":[{\"url\":\"https://rr.example.com/v?itag=136&"
    "clen=10\"}],"
    "\"audio\":[{\"url\":\"https://rr.example.com/a?itag=140\"}]}}";
static const char* kCCdxCaptures =
    "[[\"original\",\"mimetype\",\"length\",\"timestamp\"],"
    "[\"https://www.youtube.com/watch?v=aYAGB11YrSs\",\"text/html\","
    "\"100\",\"20150415002341\"],"
    "[\"https://www.youtube.com/watch?v=aYAGB11YrSs\",\"text/html\","
    "\"200\",\"20210101000000\"],"
    "[\"https://www.youtube.com/watch?v=aYAGB11YrSs\",\"text/html\","
    "\"300\",\"20220601000000\"]]";
static const char* kCCdxCapturesOld =
    "[[\"original\",\"mimetype\",\"length\",\"timestamp\"],"
    "[\"https://www.youtube.com/watch?v=jNQXAC9IVRw\",\"text/html\","
    "\"100\",\"20081211103536\"],"
    "[\"https://www.youtube.com/watch?v=jNQXAC9IVRw\",\"text/html\","
    "\"200\",\"20120712231619\"]]";
static const char* kCCdxThumbs =
    "[[\"original\",\"mimetype\",\"length\",\"timestamp\"],"
    "[\"http://i.ytimg.com/vi/aYAGB11YrSs/maxresdefault.jpg\","
    "\"image/jpeg\",\"54321\",\"20160108040020\"],"
    "[\"http://i.ytimg.com/vi/aYAGB11YrSs/maxresdefault.jpg\","
    "\"image/jpeg\",\"54321\",\"20160108040020\"]]";
static const char* kCYtModernPage =
    "<html><head><title>Modern Title - YouTube</title></head>"
    "<body><script>var ytInitialPlayerResponse = "
    "{\"videoDetails\":{\"title\":\"Modern Title\",\"author\":"
    "\"Modern Author\",\"channelId\":\"UCmodern\","
    "\"lengthSeconds\":\"32\",\"shortDescription\":\"Modern "
    "desc\"},\"microformat\":{\"playerMicroformatRenderer\":{"
    "\"ownerProfileUrl\":\"https://www.youtube.com/user/"
    "modernuser\",\"uploadDate\":\"2011-09-26\","
    "\"externalChannelId\":\"UCext\",\"title\":{\"simpleText\":"
    "\"Micro Title\"}}}};</script></body></html>";
static const char* kCYtDeletedPage =
    "<html><head><title>YouTube</title></head><body>"
    "This video is unavailable.</body></html>";
static const char* kCYtOldPage =
    "<html><head><title>Me at the zoo - YouTube</title></head>"
    "<body><a id=\"watch-username\" href=\"/user/jawed\">"
    "<strong>jawed</strong></a>"
    "<div id=\"eow-description\">The first video.</div>"
    "<span id=\"eow-date\">April 23, 2005</span>"
    "<script>var swfArgs = {\"length_seconds\": 19, \"creator\": "
    "\"jawed\", \"ucid\": \"UCold\"};</script></body></html>";

static const char* kCCbsXml =
    "<?xml version=\"1.0\"?><items>"
    "<item><videoTitle>Show Title</videoTitle><seriesTitle>The "
    "Series</seriesTitle><seasonNumber>2</seasonNumber>"
    "<episodeNumber>5</episodeNumber><videoLength>2588000"
    "</videoLength><previewImageURL>https://example.com/thumb.jpg"
    "</previewImageURL><assetType>HLS</assetType></item>"
    "<item><assetType>DASH_CENC</assetType></item>"
    "<item><assetType>RTMP</assetType></item>"
    "<item><assetType>HLS</assetType></item>"
    "<item><assetType>HLS_FPS</assetType></item>"
    "<item><assetType>OnceURL</assetType></item></items>";
static const char* kCCbsXmlFallback =
    "<items><item><videoTitle>Fallback Title</videoTitle></item>"
    "</items>";
static const char* kCCbsXmlDrm =
    "<items><item><videoTitle>DRM Title</videoTitle>"
    "<assetType>DASH_CENC</assetType></item></items>";
static const char* kCCbsXmlHlsOnly =
    "<items><item><videoTitle>HLS Title</videoTitle>"
    "<assetType>HLS</assetType></item></items>";
static const char* kCCbsMetadata =
    "{\"title\":\"Meta Title\",\"description\":\"Meta desc\","
    "\"defaultThumbnailUrl\":\"https://example.com/meta.jpg\","
    "\"duration\":2588000,\"pubDate\":1639015200000,"
    "\"billingCode\":\"CBSI-NEW\",\"author\":\"The Author\","
    "\"categories\":[{\"label\":\"category\",\"name\":\"Drama\"},"
    "{\"label\":\"other\",\"name\":\"Excluded\"},{\"name\":"
    "\"NoLabel\"}],\"keywords\":\"a; b,c\",\"ratings\":[{\"rating\":"
    "\"TV-PG\"}],\"cbs$seasonNumber\":9,\"cbs$show\":\"Meta "
    "Series\",\"chapters\":[{\"startTime\":0,\"endTime\":1000},"
    "{\"startTime\":1000,\"endTime\":2000}],\"captions\":[{\"src\":"
    "\"https://example.com/cap.vtt\",\"lang\":\"en\",\"type\":"
    "\"text/vtt\"}]}";
static const char* kCCbsSmilHls =
    "<smil xmlns=\"http://www.w3.org/2005/SMIL21/Language\">"
    "<body><switch>"
    "<video src=\"https://cdn.example.com/hls.mp4\" width=\"1280\" "
    "height=\"720\" system-bitrate=\"2000000\"/>"
    "<textstream src=\"https://example.com/ignored.vtt\"/>"
    "</switch>"
    "<ref src=\"https://cdn.example.com/ref\">"
    "<param name=\"ClosedCaptionURL\" "
    "value=\"https://example.com/cc.ttml\"/>"
    "<param name=\"webVTTCaptionURL\" "
    "value=\"https://example.com/cc.vtt\"/>"
    "</ref></body></smil>";
static const char* kCCbsSmilPlain =
    "<smil><body><video src=\"https://cdn.example.com/plain.mp4\"/>"
    "</body></smil>";
static const char* kCCbsSmilGeo =
    "<smil xmlns=\"http://www.w3.org/2005/SMIL21/Language\">"
    "<body><ref src=\"https://cdn.example.com/ref\" "
    "abstract=\"Geo blocked msg\">"
    "<param name=\"exception\" value=\"GeoLocationBlocked\"/>"
    "</ref></body></smil>";
static const char* kCCbsSmilExpired =
    "<smil xmlns=\"http://www.w3.org/2005/SMIL21/Language\">"
    "<body><ref "
    "src=\"http://link.theplatform.com/s/errorFiles/"
    "Unavailable.mp4\" abstract=\"This content expired\">"
    "<param name=\"exception\" value=\"Expired\"/>"
    "</ref></body></smil>";

static const char* kCParamountPage =
    "<html><body><div id=\"vcbrightcoveplayer\" "
    "data-account=\"111\" data-player=\"playerX\" "
    "data-embed=\"embedY\"></div>"
    "<script>var cfg = { video_id = \"6322981580112\", "
    "token = \"tok.en-1\" };</script></body></html>";
static const char* kCParamountPageDefaults =
    "<html><body><script>var cfg = { video_id = \"123\", "
    "token = 'abc' };</script></body></html>";
static const char* kCParamountPageNoToken =
    "<html><body><script>var cfg = { video_id = \"123\", "
    "};</script></body></html>";

static ExtractContext c_ctx(
    const std::string& mode = "",
    const Value& params = Value::object({})) {
    c_seen.clear();
    c_warnings.clear();
    WebpageFetcher fetch = [mode](const FetchRequest& req)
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
            return c_contains(u, sub);
        };

        // --- archive.org ---
        if (u == "https://archive.org/embed/item1")
            return mk(mode == "noplaylist"
                          ? "<html><body>no player</body></html>"
                          : kCArchiveEmbed1);
        if (u == "https://archive.org/metadata/item1")
            return mk(kCArchiveMetadata1);
        if (u == "https://archive.org/embed/item2")
            return mk(kCArchiveEmbed2);
        if (u == "https://archive.org/metadata/item2")
            return mk(kCArchiveMetadata2);

        // --- youtube web archive ---
        if (has("web.archive.org/__wb/videoinfo")) {
            std::string vid;
            auto it = req.query.find("vid");
            if (it != req.query.end()) vid = it->second;
            if (vid == "o_T_S_TU12M") return mk(kCYtVideoInfoDmux);
            if (vid == "SQCom7wjGDs") return mk("{}");
            return mk(kCYtVideoInfo);
        }
        if (has("web.archive.org/cdx/search/cdx")) {
            if (has("youtube.com%2Fwatch") ||
                has("youtube.com/watch")) {
                if (mode == "cdxbad") return mk("{\"error\":1}");
                if (mode == "oldyt") return mk(kCCdxCapturesOld);
                return mk(kCCdxCaptures);
            }
            // thumbnail CDX (i.ytimg.com / img.youtube.com / ...)
            if (mode == "oldyt" || mode == "cdxbad") return mk("[]");
            return mk(kCCdxThumbs);
        }
        if (has("web.archive.org/web/") &&
            has("youtube.com/watch")) {
            if (mode == "oldyt") {
                if (has("/web/20081211103536if_/"))
                    return mk(kCYtDeletedPage);
                return mk(kCYtOldPage);
            }
            return mk(kCYtModernPage);
        }

        // --- cbs ---
        if (has("can.cbs.com/thunder/player/videoPlayerService.php")) {
            std::string cid;
            auto it = req.query.find("contentId");
            if (it != req.query.end()) cid = it->second;
            if (cid == "fallback1") return mk(kCCbsXmlFallback);
            if (cid == "drm1") return mk(kCCbsXmlDrm);
            if (cid == "fail1" || cid == "geo1" || cid == "exp1")
                return mk(kCCbsXmlHlsOnly);
            if (cid == "noitem") return mk("<items></items>");
            return mk(kCCbsXml);
        }
        if (has("link.theplatform.com/s/dJ5BDC/media/guid/")) {
            auto fmt = req.query.find("format");
            if (fmt != req.query.end() && fmt->second == "preview")
                return mk(kCCbsMetadata);
            // SMIL requests
            if (has("/fail1")) return std::nullopt;
            if (has("/geo1")) return mk(kCCbsSmilGeo);
            if (has("/exp1")) return mk(kCCbsSmilExpired);
            if (has("/fallback1")) {
                // First attempt carries the M3U+none,... formats
                // list and fails; the blank-formats retry works.
                if (has("M3U")) return std::nullopt;
                return mk(kCCbsSmilPlain);
            }
            if (has("assetTypes=HLS")) return mk(kCCbsSmilHls);
            return mk(kCCbsSmilPlain);
        }

        // SMIL http formats are validity-checked through the
        // fetcher (is_valid_url in the shared SMIL parser).
        if (has("cdn.example.com")) return mk("");

        // --- paramount press express ---
        if (has("paramountpressexpress.com")) {
            if (mode == "defaults")
                return mk(kCParamountPageDefaults);
            if (mode == "notoken")
                return mk(kCParamountPageNoToken);
            return mk(kCParamountPage);
        }
        return std::nullopt;
    };
    return make_context(
        fetch, params,
        [](const std::string& msg) { c_warnings.push_back(msg); });
}

static std::vector<std::shared_ptr<InfoExtractor>> c_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_batch4_c_extractors(out);
    return out;
}
static InfoExtractor* c_find(
    std::vector<std::shared_ptr<InfoExtractor>>& ies,
    const std::string& url) {
    for (auto& ie : ies)
        if (ie->suitable(url)) return ie.get();
    return nullptr;
}
static Value c_extract(const std::string& url, ExtractContext& ctx) {
    auto ies = c_extractors();
    InfoExtractor* ie = c_find(ies, url);
    if (!ie) throw UnsupportedError(url);
    return ie->real_extract(url, ctx);
}

static void test_batch4_c() {
    // ---- registration / dispatch ----
    {
        auto ies = c_extractors();
        CHECK_EQ(ies.size(), size_t(4));
        CHECK_EQ(ies[0]->ie_key(), std::string("ArchiveOrg"));
        CHECK_EQ(ies[1]->ie_key(), std::string("YoutubeWebArchive"));
        CHECK_EQ(ies[2]->ie_key(), std::string("CBS"));
        CHECK_EQ(ies[3]->ie_key(),
                 std::string("ParamountPressExpress"));
        CHECK(ies[0]->working());
        CHECK(ies[1]->working());
        CHECK(!ies[2]->working());  // CBS _WORKING=False
        CHECK(ies[3]->working());

        auto dispatch = [&](const std::string& url) {
            InfoExtractor* ie = c_find(ies, url);
            return ie ? ie->ie_key() : std::string();
        };
        CHECK_EQ(dispatch("https://archive.org/details/item1"),
                 std::string("ArchiveOrg"));
        CHECK_EQ(dispatch("http://archive.org/embed/item1"),
                 std::string("ArchiveOrg"));
        CHECK_EQ(dispatch("https://www.archive.org/details/x/y.mp4"),
                 std::string("ArchiveOrg"));
        CHECK_EQ(
            dispatch("https://web.archive.org/web/20150415002341/"
                     "https://www.youtube.com/watch?v=aYAGB11YrSs"),
            std::string("YoutubeWebArchive"));
        CHECK_EQ(dispatch("ytarchive:BaW_jenozKc"),
                 std::string("YoutubeWebArchive"));
        CHECK_EQ(dispatch("ytarchive:BaW_jenozKc:20050214000000"),
                 std::string("YoutubeWebArchive"));
        CHECK_EQ(dispatch("https://www.cbs.com/shows/video/abc123/"),
                 std::string("CBS"));
        CHECK_EQ(dispatch("cbs:abc123"), std::string("CBS"));
        CHECK_EQ(dispatch("https://www.paramountpressexpress.com/"
                          "cbs-entertainment/shows/survivor/video/"
                          "?watch=pnzew7e2hx"),
                 std::string("ParamountPressExpress"));
        // Upstream only_matching YoutubeWebArchive cases.
        for (const char* url :
             {"https://web.archive.org/web/http://www.youtube.com/"
              "watch?v=kH-G_aIBlFw",
              "https://web.archive.org/web/20050214000000_if/"
              "http://www.youtube.com/watch?v=0altSZ96U4M",
              "https://web.archive.org/web/20120712231619/"
              "http%3A//www.youtube.com/watch%3Fgl%3DUS%26v%3D"
              "AkhihxRKcrs%26hl%3Den",
              "https://web.archive.org/web/20060527081937/"
              "http://www.youtube.com:80/watch.php?v=ELTFsLT73fA"
              "&amp;search=soccer",
              "https://web.archive.org/http://www.youtube.com:80/"
              "watch?v=-05VVye-ffg",
              "web.archive.org/https://www.youtube.com/watch?v="
              "dWW7qP423y8",
              "https://web.archive.org/web/*/https://www.youtube."
              "com/watch?v=9eO1aasHyTM",
              "https://web.archive.org/web/2oe/http://wayback-"
              "fakeurl.archive.org/yt/97t7Xj_iBv0"}) {
            CHECK_EQ(dispatch(url),
                     std::string("YoutubeWebArchive"));
        }
        // Non-matching URLs stay unmatched in this part.
        CHECK_EQ(dispatch("https://archive.org/download/item1/x.mp4"),
                 std::string());
        CHECK_EQ(dispatch("https://www.youtube.com/watch?v="
                          "aYAGB11YrSs"),
                 std::string());
        CHECK_EQ(dispatch("ytarchive:short"), std::string());
        CHECK_EQ(dispatch("ytarchive:BaW_jenozKc:123"),
                 std::string());
        CHECK_EQ(dispatch("https://www.cbs.com/shows/"),
                 std::string());
        // match_id: web branch works, ytarchive: is the pinned
        // residual deviation (nullopt where Python returns id).
        CHECK_EQ(ies[1]
                     ->match_id("https://web.archive.org/web/"
                                "20150415002341/https://www.youtube."
                                "com/watch?v=aYAGB11YrSs")
                     .value_or(""),
                 std::string("aYAGB11YrSs"));
        CHECK(!ies[1]->match_id("ytarchive:BaW_jenozKc"));
        CHECK_EQ(ies[0]
                     ->match_id("https://archive.org/details/item1/"
                                "song%20one.mp3")
                     .value_or(""),
                 std::string("item1/song%20one.mp3"));
    }

    // ---- ArchiveOrg single entry, no entry_id ----
    {
        auto ctx = c_ctx();
        Value info =
            c_extract("https://archive.org/details/item1", ctx);
        CHECK_EQ(c_str(info, "id"), std::string("item1"));
        CHECK_EQ(c_str(info, "title"), std::string("Item Title"));
        CHECK_EQ(c_str(info, "description"),
                 std::string("Hello world"));
        CHECK_EQ(c_str(info, "uploader"),
                 std::string("up@example.com"));
        CHECK_EQ(c_arr(info, "creators"), size_t(2));
        CHECK_EQ(c_at(info, "creators", 0).as_string(),
                 std::string("Creator A"));
        CHECK_EQ(c_str(info, "license"),
                 std::string("https://example.com/license"));
        CHECK_EQ(c_str(info, "release_date"), std::string("20200102"));
        CHECK_EQ(c_num(info, "timestamp"), 1578024306.0);
        CHECK_EQ(c_str(info, "location"), std::string("The Venue"));
        // info wins over the file entry (merge_dicts(info, only))
        CHECK_EQ(c_num(info, "release_year"), 1999.0);
        CHECK_EQ(c_str(info, "webpage_url"),
                 std::string("https://archive.org/details/item1"));
        CHECK_EQ(c_str(info, "track"), std::string("Song One"));
        CHECK_EQ(c_str(info, "artist"), std::string("The Artist"));
        CHECK_EQ(c_str(info, "display_id"),
                 std::string("song one.mp3"));
        CHECK_EQ(c_num(info, "duration"), 62.5);
        CHECK_EQ(c_num(info, "track_number"), 3.0);
        CHECK_EQ(c_str(info, "album"), std::string("The Album"));
        CHECK_EQ(c_num(info, "discnumber"), 1.0);
        // Upstream subtitle bug: entry['en'], subtitles stays {}.
        CHECK(c_has(info, "en"));
        CHECK_EQ(c_str(*info.find("en"), "url"),
                 std::string("https://archive.org/subs/en.vtt"));
        CHECK(!c_has(info, "fr"));  // kind != subtitles
        CHECK_EQ(info.find("subtitles")->as_object().size(),
                 size_t(0));
        // Formats: mp3 + ogg; private mp4 and .txt skipped.
        CHECK_EQ(c_arr(info, "formats"), size_t(2));
        const Value& f0 = c_at(info, "formats", 0);
        CHECK_EQ(c_str(f0, "url"),
                 std::string("https://archive.org/download/item1/"
                             "song%20one.mp3"));
        CHECK_EQ(c_str(f0, "format"), std::string("MP3"));
        CHECK_EQ(c_num(f0, "width"), 640.0);
        CHECK_EQ(c_num(f0, "height"), 360.0);
        CHECK_EQ(c_num(f0, "filesize"), 12345.0);
        CHECK_EQ(c_str(f0, "protocol"), std::string("https"));
        CHECK_EQ(c_num(f0, "source_preference"), 0.0);
        CHECK_EQ(c_str(f0, "format_note"), std::string("original"));
        const Value& f1 = c_at(info, "formats", 1);
        CHECK_EQ(c_str(f1, "url"),
                 std::string("https://archive.org/download/item1/"
                             "song%20one.ogg"));
        CHECK_EQ(c_num(f1, "source_preference"), -1.0);
        CHECK_EQ(c_str(f1, "format_note"),
                 std::string("derivative"));
        // Thumbnail height bug: height == width value.
        CHECK_EQ(c_arr(info, "thumbnails"), size_t(1));
        const Value& th = c_at(info, "thumbnails", 0);
        CHECK_EQ(c_str(th, "id"), std::string("thumb.jpg"));
        CHECK_EQ(c_str(th, "url"),
                 std::string("https://archive.org/download/item1/"
                             "thumb.jpg"));
        CHECK_EQ(c_num(th, "width"), 320.0);
        CHECK_EQ(c_num(th, "height"), 320.0);
        CHECK_EQ(c_num(th, "filesize"), 45.0);
        CHECK_EQ(c_arr(info, "_format_sort_fields"), size_t(1));
        // Comments from reviews.
        CHECK_EQ(c_arr(info, "comments"), size_t(2));
        const Value& c0 = c_at(info, "comments", 0);
        CHECK_EQ(c_str(c0, "id"), std::string("r1"));
        CHECK_EQ(c_str(c0, "author"), std::string("Reviewer"));
        CHECK_EQ(c_str(c0, "text"),
                 std::string("Great\n\nLoved it"));
        CHECK_EQ(c_num(c0, "timestamp"), 1623053350.0);
        CHECK_EQ(c_str(c0, "parent"), std::string("root"));
        const Value& c1 = c_at(info, "comments", 1);
        CHECK(!c_has(c1, "id"));
        CHECK(!c_has(c1, "author"));
        CHECK(!c_has(c1, "timestamp"));
        CHECK_EQ(c_str(c1, "text"), std::string(""));
        CHECK_EQ(c_seen_count("archive.org/embed/item1"), 1);
        CHECK_EQ(c_seen_count("archive.org/metadata/item1"), 1);
    }

    // ---- ArchiveOrg single entry, explicit entry_id ----
    {
        auto ctx = c_ctx();
        Value info = c_extract(
            "https://archive.org/details/item1/song%20one.mp3", ctx);
        // merge_dicts(only, info): entry wins.
        CHECK_EQ(c_str(info, "id"),
                 std::string("item1/song one.mp3"));
        CHECK_EQ(c_str(info, "title"),
                 std::string("song one.mp3"));
        CHECK_EQ(c_num(info, "release_year"), 2001.0);
        CHECK_EQ(c_str(info, "uploader"),
                 std::string("up@example.com"));
        CHECK_EQ(c_str(info, "webpage_url"),
                 std::string("https://archive.org/details/item1"));
        CHECK_EQ(c_arr(info, "formats"), size_t(2));
    }

    // ---- ArchiveOrg playlist + unmatched entry ----
    {
        auto ctx = c_ctx();
        Value info =
            c_extract("https://archive.org/details/item2", ctx);
        CHECK_EQ(c_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(c_str(info, "id"), std::string("item2"));
        CHECK_EQ(c_str(info, "title"),
                 std::string("Playlist Title"));
        CHECK_EQ(c_arr(info, "entries"), size_t(2));
        const Value& e0 = c_at(info, "entries", 0);
        CHECK_EQ(c_str(e0, "id"), std::string("item2/a.mp4"));
        CHECK_EQ(c_str(e0, "track"), std::string("A"));
        CHECK_EQ(c_arr(e0, "formats"), size_t(1));
        CHECK_EQ(c_arr(e0, "thumbnails"), size_t(1));
        CHECK_EQ(c_num(c_at(e0, "thumbnails", 0), "height"), 100.0);
        const Value& e1 = c_at(info, "entries", 1);
        CHECK_EQ(c_str(e1, "id"), std::string("item2/b.mp3"));
        CHECK(!c_has(info, "comments"));
    }
    {
        auto ctx = c_ctx();
        Value info = c_extract(
            "https://archive.org/details/item2/zzz.mp4", ctx);
        CHECK_EQ(c_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(c_arr(info, "entries"), size_t(0));
    }
    {
        auto ctx = c_ctx("noplaylist");
        CHECK_THROWS(
            c_extract("https://archive.org/details/item1", ctx));
    }

    // ---- YoutubeWebArchive modern capture ----
    {
        auto ctx = c_ctx();
        Value info = c_extract(
            "https://web.archive.org/web/20150415002341/"
            "https://www.youtube.com/watch?v=aYAGB11YrSs",
            ctx);
        CHECK_EQ(c_str(info, "id"), std::string("aYAGB11YrSs"));
        CHECK_EQ(c_str(info, "title"), std::string("Modern Title"));
        CHECK_EQ(c_str(info, "description"),
                 std::string("Modern desc"));
        CHECK_EQ(c_str(info, "uploader"),
                 std::string("Modern Author"));
        CHECK_EQ(c_str(info, "uploader_id"),
                 std::string("modernuser"));
        CHECK_EQ(c_str(info, "uploader_url"),
                 std::string("https://www.youtube.com/user/"
                             "modernuser"));
        CHECK_EQ(c_str(info, "channel_id"), std::string("UCmodern"));
        CHECK_EQ(c_str(info, "channel_url"),
                 std::string("https://www.youtube.com/channel/"
                             "UCmodern"));
        CHECK_EQ(c_num(info, "duration"), 32.0);
        CHECK_EQ(c_str(info, "upload_date"), std::string("20110926"));
        // Formats: itag 18 + unknown itag 999; bad urls filtered.
        CHECK_EQ(c_arr(info, "formats"), size_t(2));
        const Value& f0 = c_at(info, "formats", 0);
        CHECK_EQ(c_str(f0, "format_id"), std::string("18"));
        CHECK_EQ(c_str(f0, "ext"), std::string("mp4"));
        CHECK_EQ(c_num(f0, "width"), 640.0);
        CHECK_EQ(c_num(f0, "height"), 360.0);
        CHECK_EQ(c_str(f0, "acodec"), std::string("aac"));
        CHECK_EQ(c_str(f0, "vcodec"), std::string("h264"));
        CHECK_EQ(c_num(f0, "filesize"), 12345.0);
        CHECK(c_contains(c_str(f0, "url"),
                         "https://web.archive.org/web/2id_/"
                         "https://rr1.example.com/"));
        const Value& f1 = c_at(info, "formats", 1);
        CHECK_EQ(c_str(f1, "format_id"), std::string("999"));
        CHECK(!c_has(f1, "ext"));
        CHECK(!c_has(f1, "filesize"));
        // Thumbnails deduped by url.
        CHECK_EQ(c_arr(info, "thumbnails"), size_t(1));
        const Value& th = c_at(info, "thumbnails", 0);
        CHECK_EQ(c_str(th, "url"),
                 std::string("https://web.archive.org/web/"
                             "20160108040020if_/http://i.ytimg.com/"
                             "vi/aYAGB11YrSs/maxresdefault.jpg"));
        CHECK_EQ(c_num(th, "filesize"), 54321.0);
        CHECK_EQ(c_num(th, "preference"), 54321.0);
        // Modern capture tried first and accepted: one capture
        // fetch, at the modern timestamp.
        CHECK_EQ(c_seen_count("if_/http://www.youtube.com/watch"),
                 1);
        CHECK(c_seen_any("/web/20210101000000if_/"));
        CHECK_EQ(c_seen_count("__wb/videoinfo"), 1);
        CHECK(c_seen_any("q:vid=aYAGB11YrSs"));
        CHECK(c_seen_any("q:vtype=youtube"));
    }

    // ---- YoutubeWebArchive dmux + no formats ----
    {
        auto ctx = c_ctx();
        Value info = c_extract("ytarchive:o_T_S_TU12M", ctx);
        CHECK_EQ(c_arr(info, "formats"), size_t(2));
        const Value& vf = c_at(info, "formats", 0);
        CHECK_EQ(c_str(vf, "format_id"), std::string("136"));
        CHECK_EQ(c_str(vf, "acodec"), std::string("none"));
        CHECK_EQ(c_str(vf, "vcodec"), std::string("h264"));
        CHECK_EQ(c_num(vf, "filesize"), 10.0);
        const Value& af = c_at(info, "formats", 1);
        CHECK_EQ(c_str(af, "format_id"), std::string("140"));
        CHECK_EQ(c_str(af, "vcodec"), std::string("none"));
        CHECK_EQ(c_str(af, "acodec"), std::string("aac"));
    }
    {
        auto ctx = c_ctx();
        CHECK_THROWS(c_extract("ytarchive:SQCom7wjGDs", ctx));
    }
    {
        auto ctx = c_ctx("", Value::object({{"ignore_no_formats_"
                                              "error",
                                              Value(true)}}));
        Value info = c_extract("ytarchive:SQCom7wjGDs", ctx);
        CHECK_EQ(c_arr(info, "formats"), size_t(0));
        CHECK_EQ(c_warnings.size(), size_t(1));
        if (!c_warnings.empty())
            CHECK_EQ(c_warnings[0],
                     std::string("The requested video is not "
                                 "archived or indexed"));
    }

    // ---- YoutubeWebArchive old/deleted capture fallback ----
    {
        auto ctx = c_ctx("oldyt");
        Value info = c_extract("ytarchive:jNQXAC9IVRw", ctx);
        CHECK_EQ(c_str(info, "title"), std::string("Me at the zoo"));
        CHECK_EQ(c_str(info, "uploader"), std::string("jawed"));
        CHECK_EQ(c_str(info, "description"),
                 std::string("The first video."));
        CHECK_EQ(c_str(info, "upload_date"), std::string("20050423"));
        CHECK_EQ(c_num(info, "duration"), 19.0);
        CHECK_EQ(c_str(info, "channel_id"), std::string("UCold"));
        CHECK_EQ(c_arr(info, "thumbnails"), size_t(0));
        // Deleted oldest capture, then oldest-possible fallback.
        CHECK_EQ(c_seen_count("if_/http://www.youtube.com/watch"),
                 2);
        CHECK(c_seen_any("/web/20081211103536if_/"));
        CHECK(c_seen_any("/web/20050214000000if_/"));
    }

    // ---- YoutubeWebArchive CDX malformed + check_all thumbs ----
    {
        auto ctx = c_ctx("cdxbad");
        Value info = c_extract(
            "https://web.archive.org/web/20150415002341/"
            "https://www.youtube.com/watch?v=aYAGB11YrSs",
            ctx);
        CHECK_EQ(c_str(info, "title"), std::string("Modern Title"));
        CHECK_EQ(c_warnings.size(), size_t(1));
        if (!c_warnings.empty())
            CHECK_EQ(c_warnings[0],
                     std::string("Error while parsing CDX API "
                                 "response"));
        // url_date capture is still tried (modern list empty).
        CHECK(c_seen_any("/web/20150415002341if_/"));
    }
    {
        Value params = Value::object(
            {{"extractor_args",
              Value::object(
                  {{"youtubewebarchive",
                    Value::object(
                        {{"check_all",
                          Value::array({Value("thumbnails")})}})}})}});
        auto ctx = c_ctx("", params);
        Value info = c_extract(
            "https://web.archive.org/web/20150415002341/"
            "https://www.youtube.com/watch?v=aYAGB11YrSs",
            ctx);
        // 13 servers x jpg/webp, all returning the same row.
        CHECK_EQ(c_seen_count("cdx/search/cdx"), 27);  // +captures
        CHECK_EQ(c_arr(info, "thumbnails"), size_t(1));
    }

    // ---- CBS main path ----
    {
        auto ctx = c_ctx();
        Value info = c_extract(
            "https://www.cbs.com/shows/video/abc123/", ctx);
        CHECK_EQ(c_str(info, "id"), std::string("abc123"));
        // Extra info wins over theplatform metadata.
        CHECK_EQ(c_str(info, "title"), std::string("Show Title"));
        CHECK_EQ(c_str(info, "episode"), std::string("Meta Title"));
        CHECK_EQ(c_str(info, "series"), std::string("The Series"));
        CHECK_EQ(c_num(info, "season_number"), 2.0);
        CHECK_EQ(c_num(info, "episode_number"), 5.0);
        CHECK_EQ(c_num(info, "duration"), 2588.0);
        CHECK_EQ(c_str(info, "thumbnail"),
                 std::string("https://example.com/thumb.jpg"));
        CHECK_EQ(c_str(info, "description"),
                 std::string("Meta desc"));
        CHECK_EQ(c_num(info, "timestamp"), 1639015200.0);
        CHECK_EQ(c_str(info, "uploader"), std::string("CBSI-NEW"));
        CHECK_EQ(c_arr(info, "creators"), size_t(1));
        CHECK_EQ(c_arr(info, "categories"), size_t(2));
        CHECK_EQ(c_at(info, "categories", 0).as_string(),
                 std::string("Drama"));
        CHECK_EQ(c_at(info, "categories", 1).as_string(),
                 std::string("NoLabel"));
        CHECK_EQ(c_arr(info, "tags"), size_t(3));
        CHECK(c_has(info, "age_limit"));
        CHECK_EQ(c_arr(info, "chapters"), size_t(2));
        // Formats from HLS + RTMP asset types (DASH_CENC /
        // HLS_FPS / OnceURL excluded, duplicate HLS deduped).
        CHECK_EQ(c_arr(info, "formats"), size_t(2));
        CHECK(c_contains(c_str(c_at(info, "formats", 0), "url"),
                         "cdn.example.com/hls.mp4"));
        CHECK(c_contains(c_str(c_at(info, "formats", 1), "url"),
                         "cdn.example.com/plain.mp4"));
        // CBS subtitle override: <param> captions only; the
        // textstream and metadata captions are gone.
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->is_object());
        CHECK_EQ(c_arr(*subs, "en"), size_t(2));
        CHECK_EQ(c_str(c_at(*subs, "en", 0), "ext"),
                 std::string("ttml"));
        CHECK_EQ(c_str(c_at(*subs, "en", 0), "url"),
                 std::string("https://example.com/cc.ttml"));
        CHECK_EQ(c_str(c_at(*subs, "en", 1), "ext"),
                 std::string("vtt"));
        // Request shapes.
        CHECK(c_seen_any("can.cbs.com/thunder/player/"
                         "videoPlayerService.php"));
        CHECK(c_seen_any("q:partner=cbs"));
        CHECK(c_seen_any("q:contentId=abc123"));
        CHECK(c_seen_any("link.theplatform.com/s/dJ5BDC/media/"
                         "guid/2198311517/abc123"));
        CHECK(c_seen_any("q:format=preview"));
        CHECK(c_seen_any("assetTypes=HLS"));
        CHECK(c_seen_any("assetTypes=RTMP"));
        CHECK(c_seen_any("format=SMIL"));
        CHECK(!c_seen_any("assetTypes=DASH_CENC"));
        CHECK(!c_seen_any("assetTypes=HLS_FPS"));
    }

    // ---- CBS fallback asset type with retry ----
    {
        auto ctx = c_ctx();
        Value info = c_extract("cbs:fallback1", ctx);
        CHECK_EQ(c_str(info, "title"),
                 std::string("Fallback Title"));
        CHECK_EQ(c_arr(info, "formats"), size_t(1));
        // Two SMIL attempts: M3U+none,... then blank formats.
        CHECK_EQ(c_seen_count("link.theplatform.com"), 3);
        CHECK(c_seen_any("M3U"));
    }

    // ---- CBS all SMIL fail / DRM only / geo / expired ----
    {
        auto ctx = c_ctx();
        CHECK_THROWS(c_extract("cbs:fail1", ctx));
    }
    {
        auto ctx = c_ctx("", Value::object({{"ignore_no_formats_"
                                              "error",
                                              Value(true)}}));
        Value info = c_extract("cbs:fail1", ctx);
        CHECK_EQ(c_arr(info, "formats"), size_t(0));
        CHECK_EQ(c_str(info, "title"), std::string("HLS Title"));
        CHECK_EQ(c_warnings.size(), size_t(1));
    }
    {
        auto ctx = c_ctx();
        bool drm = false;
        try {
            c_extract("cbs:drm1", ctx);
        } catch (const ExtractorError& e) {
            drm = c_contains(e.what(), "DRM protected") && e.expected;
        }
        CHECK(drm);
        // Metadata is not fetched when report_drm raises.
        CHECK(!c_seen_any("link.theplatform.com"));
    }
    {
        auto ctx = c_ctx("", Value::object({{"ignore_no_formats_"
                                              "error",
                                              Value(true)}}));
        Value info = c_extract("cbs:drm1", ctx);
        CHECK_EQ(c_arr(info, "formats"), size_t(0));
        CHECK_EQ(c_str(info, "title"), std::string("DRM Title"));
        CHECK(c_seen_any("q:format=preview"));
    }
    {
        auto ctx = c_ctx();
        bool geo = false;
        try {
            c_extract("cbs:geo1", ctx);
        } catch (const GeoRestrictedError& e) {
            geo = c_contains(e.what(), "Geo blocked msg");
        }
        CHECK(geo);
    }
    {
        auto ctx = c_ctx();
        bool expired = false;
        try {
            c_extract("cbs:exp1", ctx);
        } catch (const ExtractorError& e) {
            expired = c_contains(e.what(), "This content expired") &&
                      e.expected;
        }
        CHECK(expired);
    }
    {
        auto ctx = c_ctx();
        CHECK_THROWS(c_extract("cbs:noitem", ctx));
    }

    // ---- ParamountPressExpress ----
    {
        auto ctx = c_ctx();
        Value info = c_extract(
            "https://www.paramountpressexpress.com/paramount-plus/"
            "yt-video/?watch=OX9wJWOcqck",
            ctx);
        CHECK_EQ(c_str(info, "_type"), std::string("url"));
        CHECK_EQ(c_str(info, "url"), std::string("OX9wJWOcqck"));
        CHECK_EQ(c_str(info, "ie_key"), std::string("Youtube"));
        CHECK_EQ(c_seen.size(), size_t(0));  // no fetch
    }
    {
        auto ctx = c_ctx();
        Value info = c_extract(
            "https://www.paramountpressexpress.com/"
            "cbs-entertainment/shows/survivor/video/?watch=pnzew7e2hx",
            ctx);
        CHECK_EQ(c_str(info, "_type"), std::string("url"));
        CHECK_EQ(c_str(info, "ie_key"),
                 std::string("BrightcoveNew"));
        CHECK(c_contains(c_str(info, "url"),
                         "https://players.brightcove.net/111/"
                         "playerX_embedY/index.html?videoId="
                         "6322981580112"));
    }
    {
        auto ctx = c_ctx("defaults");
        Value info = c_extract(
            "https://www.paramountpressexpress.com/showtime/video/"
            "?watch=abc",
            ctx);
        CHECK(c_contains(c_str(info, "url"),
                         "https://players.brightcove.net/"
                         "6055873637001/OtLKgXlO9F_default/"
                         "index.html?videoId=123"));
    }
    {
        auto ctx = c_ctx("notoken");
        CHECK_THROWS(c_extract(
            "https://www.paramountpressexpress.com/showtime/video/"
            "?watch=abc",
            ctx));
    }
}

#ifdef BATCH4_C_STANDALONE_MAIN
int main() {
    test_batch4_c();
    return test_finish("batch4_c_archiveorg_cbs");
}
#endif

namespace ytdlp {
void register_redgifs_rtvcplay_safari_weibo_wistia_abematv_archiveorg_cbs_extractors(std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

int main() {
    test_batch4_a();
    test_batch4_b();
    test_batch4_c();
    std::vector<std::shared_ptr<InfoExtractor>> all;
    ytdlp::register_redgifs_rtvcplay_safari_weibo_wistia_abematv_archiveorg_cbs_extractors(all);
    CHECK_EQ(all.size(), size_t(21));
    return test_finish("extractors_redgifs_rtvcplay_safari_weibo_wistia_abematv_archiveorg_cbs");
}
