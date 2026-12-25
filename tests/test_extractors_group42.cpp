// Tests for extractors_group42 (Facebook + GlobalPlayer + Idagio).
// Canned fixtures only; no real site is contacted. Expected values
// from scripts/oracle_group42.py.
#include "extractors_group42.hpp"

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"
#include <memory>
#include <string>
#include <vector>

using namespace ytdlp;

// ===== facebook tests =====
// DRAFT tests for group42 facebook.py portion. Canned fixtures
// only; no real site is contacted. Fixtures/expected values mirror
// group42_draft_facebook_oracle.py.
//
// Coordinator: paste into tests/test_extractors_group42.cpp and
// call run_facebook_tests() from main(). Names are fb_-prefixed to
// avoid collisions with other group42 sites.
// Standalone check used while drafting:
//   g++ -std=c++17 -DFACEBOOK42_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests group42_draft_facebook.cpp
//     group42_draft_facebook_test.cpp -L<tree>/build -lytdlp_cpp
//     -lcrypto -o /tmp/test_facebook42


namespace ytdlp {
// Declared in group42_draft_facebook.cpp (coordinator: group42
// header).
void register_facebook_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

static bool fb_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool fb_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string fb_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double fb_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t fb_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& fb_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}
static const Value& fb_t_obj(const Value& v, const char* k) {
    return *v.find(k);
}

// Request log (reset by fb_t_ctx()).
static std::vector<std::string> fb_seen_urls;
static std::vector<std::string> fb_seen_bodies;
static int fb_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : fb_seen_urls)
        if (fb_t_contains(u, sub)) ++n;
    return n;
}
static bool fb_body_contains(const std::string& sub) {
    for (const auto& b : fb_seen_bodies)
        if (fb_t_contains(b, sub)) return true;
    return false;
}

// Relay-prefetched data-sjs wrapper around a `data` object literal.
static std::string fb_t_relay_page(const std::string& data_json,
                                   const std::string& head = "") {
    return "<html><head>" + head + "</head><body>"
           "<script type=\"application/json\" data-sjs>"
           "{\"require\":[[\"ScheduledServerJS\",[],{\"__bbox\":"
           "{\"require\":[[\"RelayPrefetchedStreamCache_abc\",[],"
           "{\"__bbox\":{\"result\":{\"data\":" +
           data_json +
           "}}}]]}}]]}</script></body></html>";
}

// Ads data-sjs wrapper around a snapshot object literal.
static std::string fb_t_ads_page(const std::string& snapshot_json,
                                 bool entry_point = false,
                                 const std::string& markup_json = "") {
    std::string inner =
        entry_point
            ? "{\"entryPointRoot\":{\"otherProps\":"
              "{\"deeplinkAdCard\":{\"snapshot\":" + snapshot_json +
                  "}}}}}]]}}]]}"
            : "{\"result\":{\"data\":{\"ad_library_main\":"
              "{\"deeplink_ad_archive_result\":"
              "{\"deeplink_ad_archive\":{\"snapshot\":" +
                  snapshot_json+"}}}}}}}]]}}]]}";
    std::string page =
        "<script data-sjs>{\"require\":[[\"ScheduledServerJS\",[],"
        "{\"__bbox\":{\"require\":[[\"x\",[],{\"__bbox\":" +
        inner + "</script>";
    if (!markup_json.empty()) {
        size_t pos = page.rfind("}</script>");
        page.insert(pos, ",\"markup\":" + markup_json);
    }
    return page;
}

static const char* kFbMpd =
    "<?xml version=\"1.0\"?>"
    "<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" type=\"static\" "
    "mediaPresentationDuration=\"PT60S\">"
    "<Period><AdaptationSet mimeType=\"video/mp4\">"
    "<Representation id=\"v1\" bandwidth=\"800000\" width=\"640\" "
    "height=\"360\"><BaseURL>https://cdn.example.com/dash-v.mp4</BaseURL>"
    "</Representation></AdaptationSet>"
    "<AdaptationSet mimeType=\"audio/mp4\">"
    "<Representation id=\"a1\" bandwidth=\"64000\">"
    "<BaseURL>https://cdn.example.com/dash-a.m4a</BaseURL>"
    "</Representation></AdaptationSet></Period></MPD>";

static ExtractContext fb_t_ctx() {
    fb_seen_urls.clear();
    fb_seen_bodies.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k +
                 "=" + v;
        fb_seen_urls.push_back(u);
        fb_seen_bodies.push_back(req.data.value_or(""));
        auto mk = [&](const std::string& c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) { return fb_t_contains(u, sub); };

        // --- manifests ---
        if (has("cdn.example.com/fb/master.m3u8"))
            return mk("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=256000\n"
                      "https://cdn.example.com/fb/high.m3u8\n");
        if (has("cdn.example.com/fb/dash.mpd")) return mk(kFbMpd);

        // --- Facebook relay single video (v=111) ---
        if (has("video.php?v=111"))
            return mk(fb_t_relay_page(
                R"J({"video":{"id":"111","name":"Relay Title","playable_url":"https://cdn.example.com/sd.mp4","playable_url_quality_hd":"https://cdn.example.com/hd.mp4","playable_duration_in_ms":90500,"publish_time":1700000000,"owner":{"id":"999","name":"Relay Owner"},"thumbnailImage":{"uri":"https://img.example.com/relay.jpg"},"savable_description":{"text":"Relay desc"},"is_video_broadcast":false,"video_available_captions_locales":[{"locale":"es_ES","localized_language":"Spanish","localized_country":"Spain","captions_url":"https://cdn.example.com/es.vtt"},{"locale":"en_US","localized_language":"English","localized_country":"US","captions_url":"https://cdn.example.com/en.vtt"}]}})J",
                "<meta property=\"og:title\" "
                "content=\"Meta Title | Facebook\">"
                "<meta property=\"og:description\" content=\"Meta desc\">"
                "<meta property=\"og:image\" "
                "content=\"https://img.example.com/meta.jpg\">"
                "<abbr data-utime=\"1690000000\"></abbr>"
                "<script>viewCount: \"1,234\"</script>"));
        // --- Facebook relay playlist attachments (posts/222) ---
        if (has("/posts/222"))
            return mk(fb_t_relay_page(
                R"J({"node":{"comet_sections":{"content":{"story":{"attachments":[{"styles":{"attachment":{"media":{"__typename":"Video","id":"201","name":"First","playable_url":"https://cdn.example.com/201.mp4"}}}},{"style_type_renderer":{"attachment":{"media":{"__typename":"Video","id":"202","name":"Second","playable_url":"https://cdn.example.com/202.mp4"}}}}]}}}}})J"));
        // --- Facebook relay new delivery + dash/hls (v=333) ---
        if (has("video.php?v=333")) {
            std::string mpd_json = kFbMpd;
            // JSON-escape quotes for embedding.
            std::string esc;
            for (char c : mpd_json) {
                if (c == '"') esc += "\\\"";
                else esc += c;
            }
            return mk(fb_t_relay_page(
                "{\"video\":{\"id\":\"333\",\"name\":\"New Delivery\","
                "\"length_in_second\":60.5,"
                "\"videoDeliveryResponseFragment\":"
                "{\"videoDeliveryResponseResult\":{"
                "\"dash_manifest_urls\":[{\"manifest_url\":"
                "\"https://cdn.example.com/fb/dash.mpd\"}],"
                "\"dash_manifests\":[{\"manifest_xml\":\"x\","
                "\"dash_manifest\":{\"playlist\":"
                "{\"dash_manifest_xml_string\":{\"manifest_xml\":\"" +
                esc +
                "\"}}}}],"
                "\"progressive_urls\":[{\"progressive_url\":"
                "\"https://cdn.example.com/prog.mp4\",\"metadata\":"
                "{\"quality\":\"HD\"}}],"
                "\"hls_playlist_urls\":[{\"hls_playlist_url\":"
                "\"https://cdn.example.com/fb/master.m3u8\"}]}}}}"));
        }
        // --- Facebook relay event cover video (events/444) ---
        if (has("/events/444"))
            return mk(fb_t_relay_page(
                R"J({"event":{"cover_media_renderer":{"cover_video":{"id":"441","name":"Cover","playable_url":"https://cdn.example.com/cover.mp4"}}}})J"));
        // --- Facebook legacy VideoConfig (v=555) ---
        if (has("video.php?v=555"))
            return mk(
                "<html><head><title>Legacy Title | Facebook</title>"
                "<meta property=\"og:image\" "
                "content=\"https://img.example.com/legacy.jpg\">"
                "</head><body><script>handleServerJS("
                "{\"instances\":[[\"x\",[\"VideoConfig\"],[{\"video_id\":"
                "\"555\",\"videoData\":[{\"stream_type\":\"progressive\","
                "\"sd_src\":\"https://cdn.example.com/l-sd.mp4\","
                "\"hd_src_no_ratelimit\":"
                "\"https://cdn.example.com/l-hd.mp4\","
                "\"subtitles_src\":\"https://cdn.example.com/l.vtt\"},"
                "{\"stream_type\":\"dash\",\"sd_src\":"
                "\"https://cdn.example.com/l-dash-sd.mp4\"}]}]]]}"
                ");</script></body></html>");
        // --- Facebook VideoConfig playlist (v=556) ---
        if (has("video.php?v=556"))
            return mk(
                "<script>handleServerJS({\"instances\":["
                "[\"x\",[\"VideoConfig\"],[{\"video_id\":\"601\","
                "\"videoData\":[{\"stream_type\":\"progressive\","
                "\"video_url\":\"/watch/?v=601\",\"video_id\":\"601\"}]}]],"
                "[\"y\",[\"VideoConfig\"],[{\"video_id\":\"602\","
                "\"videoData\":[{\"stream_type\":\"progressive\","
                "\"video_url\":\"https://www.facebook.com/watch/?v=602\","
                "\"video_id\":\"602\"}]}]]]});</script>");
        // --- Facebook bigPipe pagelet (v=557) ---
        if (has("video.php?v=557"))
            return mk(
                "<html><head><title>Pagelet Title</title></head><body>"
                "<script>bigPipe.onPageletArrive({jsmods:{instances:"
                "[['x',['VideoConfig'],[{video_id:'557',videoData:"
                "[{stream_type:'progressive',sd_src:"
                "'https://cdn.example.com/p-sd.mp4'}]}]]]}}"
                ");}), \"onPageletArrive pagelet_group_mall\");"
                "</script>"
                "</body></html>");
        // --- Facebook tahoe fallback (v=558 + tahoe endpoint) ---
        if (has("/video/tahoe/async/558/"))
            return mk(
                "for (;;);{\"jsmods\":{\"instances\":[[\"x\","
                "[\"VideoConfig\"],[{\"video_id\":\"558\",\"videoData\":"
                "[{\"stream_type\":\"progressive\",\"sd_src\":"
                "\"https://cdn.example.com/t-sd.mp4\"}]}]]]}}");
        if (has("video.php?v=558"))
            return mk(
                "<html><head><title>Tahoe Title</title></head><body>"
                "<script>{\"pkg_cohort\":\"PHASED:xyz\","
                "\"client_revision\":1234567,"
                "\"DTSGInitialData\",[],{\"token\":\"dtsg-tok\"}}"
                "</script></body></html>");
        // --- Facebook login / interstitial / empty / age-gated ---
        if (has("video.php?v=559"))
            return mk("<html><body><form id=\"login_form\"></form>"
                      "</body></html>");
        if (has("video.php?v=560"))
            return mk("<html><body><div class=\"uiInterstitialContent\">"
                      "<div>Content unavailable</div></div></body></html>");
        if (has("/video/tahoe/async/561/") ||
            has("/video/tahoe/async/562/"))
            return mk("for (;;);{}");
        if (has("video.php?v=561"))
            return mk("<html><head><title>Empty</title></head>"
                      "<body>nothing</body></html>");
        if (has("video.php?v=562"))
            return mk(
                "<script data-sjs>{\"require\":[[\"ScheduledServerJS\","
                "[],{\"__bbox\":{\"require\":[[\"x\",[],{\"__bbox\":"
                "{\"initialRouteInfo\":{\"route\":{\"rootView\":"
                "{\"props\":{\"is_age_gated\":true}}}}}}]]}}]]}"
                "</script>");
        // --- Facebook watchparty (watchparty/777 + graphql) ---
        if (has("/api/graphql/"))
            return mk(
                R"J({"data":{"living_room":{"recap":{"watched_content":{"edges":[{"node":{"video":{"id":"701","name":"Watched One"}}},{"node":{"video":{"id":"702"}}},{"node":{"video":{}}}]}}}}})J");
        if (has("/watchparty/777")) {
            std::string page = fb_t_relay_page(
                R"J({"login_data":{"lsd":{"name":"lsd","value":"tok123"}}})J");
            page += "<script data-sjs>{\"define\":"
                    "[[\"RelayAPIConfigDefaults\",[],"
                    "{\"graphURI\":\"/api/graphql/\"}]]}</script>";
            return mk(page);
        }
        // --- FacebookAds single (id=801) ---
        if (has("/ads/library/?id=801"))
            return mk(fb_t_ads_page(
                R"J({"title":"Ad Title","body":{"__m":"m1","text":"Body text"},"page_name":"Advertiser","page_id":12345,"page_profile_uri":"https://facebook.com/Advertiser","page_like_count":42,"videos":[{"video_hd_url":"https://cdn.example.com/ad-hd.mp4","video_preview_image_url":"https://img.example.com/ad.jpg","watermarked_video_sd_url":"https://cdn.example.com/ad-sdw.mp4","video_sd_url":"https://cdn.example.com/ad-sd.mp4"}]})J",
                false,
                R"J({"m1_foo":[{"__html":"<p>Markup <b>desc</b></p>"}]})J"));
        // --- FacebookAds playlist cards (id=802) ---
        if (has("/ads/library/?id=802"))
            return mk(fb_t_ads_page(
                R"J({"title":"Cards Ad","page_name":"CardCo","cards":[{"title":"Card One","body":"First","video_sd_url":"https://cdn.example.com/c1.mp4"},{"video_sd_url":"https://cdn.example.com/c2.mp4"},{"title":"No formats"}]})J"));
        // --- FacebookAds title fallback, no videos (id=803) ---
        if (has("/ads/library/?id=803"))
            return mk(fb_t_ads_page(
                R"J({"title":"{{product.name}}","display_format":"video","page_name":"Kandao","link_description":"Link desc","page_id":"777"})J",
                true));
        // --- FacebookAds unable (id=804) ---
        if (has("/ads/library/?id=804"))
            return mk("<html><body>no ad data</body></html>");
        return std::nullopt;
    };
    return make_context(fetch);
}

static std::vector<std::shared_ptr<InfoExtractor>> fb_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_facebook_extractors(out);
    return out;
}
static Value fb_t_extract(const std::string& url, ExtractContext& ctx) {
    for (auto& ie : fb_t_extractors())
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    throw UnsupportedError(url);
}
static std::string fb_t_dispatch(
    const std::string& url,
    const std::vector<std::shared_ptr<InfoExtractor>>& ies) {
    for (auto& ie : ies)
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}

static void run_facebook_tests() {
    // ---- registration / dispatch (order not load-bearing) ----
    auto ies = fb_t_extractors();
    CHECK_EQ(ies.size(), size_t(5));
    CHECK_EQ(ies[0]->ie_key(), std::string("Facebook"));
    CHECK_EQ(ies[1]->ie_key(), std::string("FacebookPluginsVideo"));
    CHECK_EQ(ies[2]->ie_key(), std::string("FacebookRedirectURL"));
    CHECK_EQ(ies[3]->ie_key(), std::string("FacebookReel"));
    CHECK_EQ(ies[4]->ie_key(), std::string("FacebookAds"));
    struct Case { const char* url; const char* key; const char* id; };
    const Case cases[] = {
        {"https://www.facebook.com/video.php?v=123&fref=nf", "Facebook", "123"},
        {"https://www.facebook.com/watch/?v=456", "Facebook", "456"},
        {"https://www.facebook.com/watch/live/?v=789", "Facebook", "789"},
        {"https://m.facebook.com/story.php?story_fbid=pfbid0AbC&id=1",
         "Facebook", "pfbid0AbC"},
        {"https://www.facebook.com/cnn/videos/10155529876156509/",
         "Facebook", "10155529876156509"},
        {"https://www.facebook.com/attn/posts/pfbid0j1Czf", "Facebook",
         "pfbid0j1Czf"},
        {"https://www.facebook.com/groups/123/permalink/456/", "Facebook",
         "456"},
        {"https://www.facebook.com/groups/123/posts/ab12/789/", "Facebook",
         "789"},
        {"https://m.facebook.com/events/1509582499515440", "Facebook",
         "1509582499515440"},
        {"https://www.facebook.com/watchparty/211641140192478", "Facebook",
         "211641140192478"},
        {"facebook:544765982287235", "Facebook", "544765982287235"},
        {"https://www.facebookwkhpilnemxj7asaniu7vnjjbiltxjqhye3mhbshg7kx5tfyd"
         ".onion/video.php?v=274175099429670",
         "Facebook", "274175099429670"},
        {"https://www.facebook.com/plugins/video.php?href=https%3A%2F%2Fwww"
         ".facebook.com%2Fgov.sg%2Fvideos%2F10154383743583686%2F&width=560",
         "FacebookPluginsVideo",
         "https%3A%2F%2Fwww.facebook.com%2Fgov.sg%2Fvideos%2F10154383743583686"
         "%2F&width=560"},
        {"https://www.facebook.com/flx/warn/?h=x&u=https%3A%2F%2Fexample.com",
         "FacebookRedirectURL", ""},
        {"https://www.facebook.com/reel/1195289147628387", "FacebookReel",
         "1195289147628387"},
        {"https://www.facebook.com/ads/library/?id=899206155126718",
         "FacebookAds", "899206155126718"},
        {"https://es-la.facebook.com/ads/library/?foo=1&id=123",
         "FacebookAds", "123"},
    };
    std::vector<std::shared_ptr<InfoExtractor>> reversed(ies.rbegin(),
                                                        ies.rend());
    for (const auto& c : cases) {
        CHECK_EQ(fb_t_dispatch(c.url, ies), std::string(c.key));
        // Reversed registration order dispatches identically:
        // patterns are mutually disjoint.
        CHECK_EQ(fb_t_dispatch(c.url, reversed), std::string(c.key));
        if (c.id[0]) {
            for (auto& ie : ies)
                if (ie->ie_key() == c.key)
                    CHECK_EQ(ie->match_id(c.url).value_or(""),
                             std::string(c.id));
        }
    }
    CHECK_EQ(fb_t_dispatch("https://www.facebook.com/somepage/", ies),
             std::string(""));
    CHECK_EQ(fb_t_dispatch("https://example.com/video.php?v=1", ies),
             std::string(""));
    CHECK_EQ(fb_t_dispatch("https://www.facebook.com/reel/abc", ies),
             std::string(""));

    // ---- url_result extractors ----
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract(
            "https://www.facebook.com/plugins/video.php?href=https%3A%2F%2F"
            "www.facebook.com%2Fgov.sg%2Fvideos%2F101%2F",
            ctx);
        CHECK_EQ(fb_t_str(r, "_type"), std::string("url"));
        CHECK_EQ(fb_t_str(r, "url"),
                 std::string("https://www.facebook.com/gov.sg/videos/101/"));
        CHECK_EQ(fb_t_str(r, "ie_key"), std::string("Facebook"));
        CHECK_EQ(fb_seen_urls.size(), size_t(0));
    }
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract(
            "https://www.facebook.com/flx/warn/?u=https%3A%2F%2Fexample.com"
            "%2Fa&u=https%3A%2F%2Fexample.com%2Fb",
            ctx);
        CHECK_EQ(fb_t_str(r, "url"), std::string("https://example.com/b"));
        CHECK_THROWS(fb_t_extract(
            "https://www.facebook.com/flx/warn/?h=abc", ctx));
        Value reel = fb_t_extract("https://www.facebook.com/reel/4242", ctx);
        CHECK_EQ(fb_t_str(reel, "url"),
                 std::string("https://m.facebook.com/watch/?v=4242&_rdr"));
        CHECK_EQ(fb_t_str(reel, "ie_key"), std::string("Facebook"));
        CHECK_EQ(fb_t_str(reel, "id"), std::string("4242"));
    }

    // ---- Facebook relay single ----
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract("https://www.facebook.com/video.php?v=111",
                               ctx);
        CHECK_EQ(fb_t_str(r, "id"), std::string("111"));
        CHECK_EQ(fb_t_str(r, "title"), std::string("Meta Title"));
        CHECK_EQ(fb_t_str(r, "description"), std::string("Meta desc"));
        CHECK_EQ(fb_t_str(r, "uploader"), std::string("Relay Owner"));
        CHECK_EQ(fb_t_str(r, "uploader_id"), std::string("999"));
        CHECK_EQ(fb_t_num(r, "timestamp"), 1690000000.0);
        CHECK_EQ(fb_t_num(r, "view_count"), 1234.0);
        CHECK_NEAR(fb_t_num(r, "duration"), 90.5, 1e-9);
        CHECK_EQ(fb_t_str(r, "thumbnail"),
                 std::string("https://img.example.com/relay.jpg"));
        CHECK_EQ(fb_t_arr(r, "formats"), size_t(2));
        CHECK_EQ(fb_t_str(fb_t_at(r, "formats", 0), "format_id"),
                 std::string("sd"));
        CHECK_EQ(fb_t_num(fb_t_at(r, "formats", 0), "quality"), -3.0);
        CHECK_EQ(fb_t_str(fb_t_at(r, "formats", 1), "format_id"),
                 std::string("hd"));
        CHECK_EQ(fb_t_num(fb_t_at(r, "formats", 1), "quality"), -2.0);
        CHECK_EQ(fb_t_str(fb_t_obj(fb_t_at(r, "formats", 0),
                                   "http_headers"),
                          "User-Agent"),
                 std::string("facebookexternalhit/1.1"));
        CHECK_EQ(fb_t_num(fb_t_obj(fb_t_at(r, "formats", 0),
                                   "downloader_options"),
                          "http_chunk_size"),
                 double(250 << 20));
        const Value& subs = fb_t_obj(r, "subtitles");
        CHECK(fb_t_has(subs, "en_US"));
        CHECK(fb_t_has(subs, "es_ES"));
        CHECK_EQ(fb_t_str(fb_t_at(subs, "en_US", 0), "name"),
                 std::string("English (US)"));
        CHECK_EQ(fb_t_str(fb_t_at(subs, "en_US", 0), "url"),
                 std::string("https://cdn.example.com/en.vtt"));
        CHECK(!fb_t_obj(r, "automatic_captions").truthy());
    }
    // facebook:<id> form + m. rewrite use the same fetcher routes.
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract("facebook:111", ctx);
        CHECK_EQ(fb_t_str(r, "id"), std::string("111"));
        CHECK_EQ(fb_seen_count("video/video.php?v=111"), 1);
    }
    // ---- Facebook relay playlist / event / new delivery ----
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract("https://www.facebook.com/page/posts/222",
                               ctx);
        CHECK_EQ(fb_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(fb_t_str(r, "id"), std::string("222"));
        CHECK_EQ(fb_t_arr(r, "entries"), size_t(2));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 0), "id"),
                 std::string("201"));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 0), "title"),
                 std::string("First"));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 1), "id"),
                 std::string("202"));
    }
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract("https://www.facebook.com/events/444", ctx);
        CHECK_EQ(fb_t_str(r, "id"), std::string("441"));
        CHECK_EQ(fb_t_arr(r, "formats"), size_t(1));
    }
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract("https://www.facebook.com/video.php?v=333",
                               ctx);
        CHECK_EQ(fb_t_str(r, "id"), std::string("333"));
        CHECK_NEAR(fb_t_num(r, "duration"), 60.5, 1e-9);
        // inline DASH (2) + progressive (1) + HLS (1); MPD URL not
        // fetched because inline manifests exist.
        CHECK_EQ(fb_t_arr(r, "formats"), size_t(4));
        CHECK_EQ(fb_seen_count("dash.mpd"), 0);
        CHECK_EQ(fb_seen_count("master.m3u8"), 1);
        bool saw_prog = false;
        for (size_t i = 0; i < fb_t_arr(r, "formats"); ++i) {
            const Value& f = fb_t_at(r, "formats", i);
            if (fb_t_str(f, "url") ==
                "https://cdn.example.com/prog.mp4") {
                saw_prog = true;
                CHECK_EQ(fb_t_str(f, "format_id"), std::string("hd"));
                CHECK_EQ(fb_t_num(f, "quality"), -2.0);
            }
        }
        CHECK(saw_prog);
    }
    // ---- Facebook legacy VideoConfig ----
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract("https://www.facebook.com/video.php?v=555",
                               ctx);
        CHECK_EQ(fb_t_str(r, "id"), std::string("555"));
        CHECK_EQ(fb_t_str(r, "title"), std::string("Legacy Title"));
        CHECK_EQ(fb_t_arr(r, "formats"), size_t(3));
        CHECK_EQ(fb_t_str(fb_t_at(r, "formats", 0), "format_id"),
                 std::string("progressive_sd_src"));
        CHECK_EQ(fb_t_num(fb_t_at(r, "formats", 0), "quality"), -10.0);
        CHECK(!fb_t_has(fb_t_at(r, "formats", 0), "height"));
        CHECK_EQ(fb_t_str(fb_t_at(r, "formats", 1), "format_id"),
                 std::string("progressive_hd_src_no_ratelimit"));
        CHECK_EQ(fb_t_num(fb_t_at(r, "formats", 1), "quality"), -9.0);
        CHECK_EQ(fb_t_num(fb_t_at(r, "formats", 1), "height"), 720.0);
        CHECK_EQ(fb_t_str(fb_t_at(r, "formats", 2), "format_id"),
                 std::string("dash_sd_src"));
        CHECK_EQ(fb_t_num(fb_t_at(r, "formats", 2), "quality"), -3.0);
        CHECK_EQ(fb_t_str(fb_t_at(fb_t_obj(r, "subtitles"), "en", 0),
                          "url"),
                 std::string("https://cdn.example.com/l.vtt"));
    }
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract("https://www.facebook.com/video.php?v=556",
                               ctx);
        CHECK_EQ(fb_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(fb_t_arr(r, "entries"), size_t(2));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 0), "url"),
                 std::string("https://www.facebook.com/watch/?v=601"));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 0), "ie_key"),
                 std::string("Facebook"));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 1), "id"),
                 std::string("602"));
    }
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract("https://www.facebook.com/video.php?v=557",
                               ctx);
        CHECK_EQ(fb_t_str(r, "title"), std::string("Pagelet Title"));
        CHECK_EQ(fb_t_arr(r, "formats"), size_t(1));
    }
    // ---- tahoe fallback ----
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract("https://www.facebook.com/video.php?v=558",
                               ctx);
        CHECK_EQ(fb_t_str(r, "title"), std::string("Tahoe Title"));
        CHECK_EQ(fb_t_arr(r, "formats"), size_t(1));
        CHECK_EQ(fb_seen_count("/video/tahoe/async/558/"), 1);
        CHECK(fb_body_contains("fb_dtsg=dtsg-tok"));
        CHECK(fb_body_contains("__pc=PHASED%3Axyz"));
        CHECK(fb_body_contains("__rev=1234567"));
    }
    // ---- errors ----
    {
        auto ctx = fb_t_ctx();
        bool login = false;
        try {
            fb_t_extract("https://www.facebook.com/video.php?v=559", ctx);
        } catch (const ExtractorError& e) {
            login = fb_t_contains(e.msg(), "registered users") && e.expected;
        }
        CHECK(login);
        bool interstitial = false;
        try {
            fb_t_extract("https://www.facebook.com/video.php?v=560", ctx);
        } catch (const ExtractorError& e) {
            interstitial = fb_t_contains(
                e.msg(), "Facebook said: \"Content unavailable\"");
        }
        CHECK(interstitial);
        bool no_video = false;
        try {
            fb_t_extract("https://www.facebook.com/video.php?v=561", ctx);
        } catch (const ExtractorError& e) {
            no_video = fb_t_contains(e.msg(), "No video found");
        }
        CHECK(no_video);
        bool age = false;
        try {
            fb_t_extract("https://www.facebook.com/video.php?v=562", ctx);
        } catch (const ExtractorError& e) {
            age = fb_t_contains(e.msg(), "age-restricted");
        }
        CHECK(age);
    }
    // ---- watchparty ----
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract(
            "https://www.facebook.com/watchparty/777", ctx);
        CHECK_EQ(fb_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(fb_t_str(r, "id"), std::string("777"));
        CHECK_EQ(fb_t_arr(r, "entries"), size_t(2));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 0), "url"),
                 std::string(
                     "https://www.facebook.com/video/video.php?v=701"));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 0), "title"),
                 std::string("Watched One"));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 1), "id"),
                 std::string("702"));
        CHECK(fb_body_contains("doc_id=3731964053542869"));
        CHECK(fb_body_contains("livingRoomID"));
        CHECK(fb_body_contains("lsd=tok123"));
    }
    // ---- Ads ----
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract(
            "https://www.facebook.com/ads/library/?id=801", ctx);
        CHECK_EQ(fb_t_str(r, "id"), std::string("801"));
        CHECK_EQ(fb_t_str(r, "title"), std::string("Ad Title"));
        CHECK_EQ(fb_t_str(r, "description"), std::string("Markup desc"));
        CHECK_EQ(fb_t_str(r, "uploader"), std::string("Advertiser"));
        CHECK_EQ(fb_t_str(r, "uploader_id"), std::string("12345"));
        CHECK_EQ(fb_t_str(r, "uploader_url"),
                 std::string("https://facebook.com/Advertiser"));
        CHECK_EQ(fb_t_num(r, "like_count"), 42.0);
        CHECK_EQ(fb_t_str(r, "thumbnail"),
                 std::string("https://img.example.com/ad.jpg"));
        // Insertion order of the entry dict, quality = map index.
        CHECK_EQ(fb_t_arr(r, "formats"), size_t(3));
        CHECK_EQ(fb_t_str(fb_t_at(r, "formats", 0), "format_id"),
                 std::string("hd"));
        CHECK_EQ(fb_t_num(fb_t_at(r, "formats", 0), "quality"), 3.0);
        CHECK_EQ(fb_t_str(fb_t_at(r, "formats", 1), "format_id"),
                 std::string("sd-wmk"));
        CHECK_EQ(fb_t_str(fb_t_at(r, "formats", 1), "format_note"),
                 std::string("SD, watermarked"));
        CHECK_EQ(fb_t_num(fb_t_at(r, "formats", 1), "quality"), 0.0);
        CHECK_EQ(fb_t_str(fb_t_at(r, "formats", 2), "format_id"),
                 std::string("sd"));
        CHECK(!fb_t_has(fb_t_at(r, "formats", 2), "format_note"));
        CHECK_EQ(fb_t_str(fb_t_at(r, "formats", 0), "ext"),
                 std::string("mp4"));
    }
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract(
            "https://www.facebook.com/ads/library/?id=802", ctx);
        CHECK_EQ(fb_t_str(r, "_type"), std::string("playlist"));
        CHECK_EQ(fb_t_str(r, "id"), std::string("802"));
        CHECK_EQ(fb_t_str(r, "title"), std::string("Card One"));
        CHECK_EQ(fb_t_arr(r, "entries"), size_t(2));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 0), "id"),
                 std::string("802_1"));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 0), "description"),
                 std::string("First"));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 1), "id"),
                 std::string("802_2"));
        CHECK_EQ(fb_t_str(fb_t_at(r, "entries", 1), "title"),
                 std::string("Cards Ad"));
    }
    {
        auto ctx = fb_t_ctx();
        Value r = fb_t_extract(
            "https://www.facebook.com/ads/library/?id=803", ctx);
        CHECK_EQ(fb_t_str(r, "title"), std::string("video by Kandao"));
        CHECK_EQ(fb_t_str(r, "description"), std::string("Link desc"));
        CHECK_EQ(fb_t_str(r, "uploader_id"), std::string("777"));
        CHECK(!fb_t_has(r, "formats"));
        CHECK(!fb_t_has(r, "entries"));
        CHECK_THROWS(fb_t_extract(
            "https://www.facebook.com/ads/library/?id=804", ctx));
    }
}

// ===== globalplayer tests =====
// DRAFT tests for group42 globalplayer.py portion. Canned fixtures
// only; no real site is contacted. Fixtures/expected values mirror
// group42_draft_globalplayer_oracle.py.
//
// Coordinator: paste into tests/test_extractors_group42.cpp, call
// run_globalplayer_tests() from main(), and (once
// register_globalplayer_extractors is merged into the group42
// registration) optionally switch gp_t_extract() to extract_url();
// the dispatch checks below pin the registration set/order either
// way (order is not load-bearing here; see the .cpp header).
// Standalone check used while drafting:
//   g++ -std=c++17 -DGP42_STANDALONE_MAIN -I<tree>/src -I<tree>/tests
//     group42_draft_globalplayer.cpp
//     group42_draft_globalplayer_test.cpp
//     -L<tree>/build -lytdlp_cpp -lcrypto -o /tmp/test_globalplayer42


namespace ytdlp {
// Declared in group42_draft_globalplayer.cpp (coordinator: group42
// header).
void register_globalplayer_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp


static bool gp_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool gp_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string gp_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static bool gp_t_bool(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_bool() && p->as_bool();
}
static size_t gp_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& gp_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log ("url|video_id") + warnings (reset by gp_t_ctx()).
static std::vector<std::string> gp_seen;
static std::vector<std::string> gp_warnings;
static int gp_seen_count(const std::string& sub) {
    int n = 0;
    for (const auto& u : gp_seen)
        if (gp_t_contains(u, sub)) ++n;
    return n;
}

// __NEXT_DATA__ page wrapping the given pageProps JSON.
static std::string gp_t_page(const std::string& page_props) {
    return "<html><script id=\"__NEXT_DATA__\" "
           "type=\"application/json\">{\"props\":{\"pageProps\":" +
           page_props + "}}</script></html>";
}

static ExtractContext gp_t_ctx() {
    gp_seen.clear();
    gp_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        gp_seen.push_back(u + "|" + req.video_id.value_or(""));
        auto mk = [&](const std::string& c) {
            return FetchResult{c, u};
        };
        auto has = [&](const char* sub) {
            return gp_t_contains(u, sub);
        };

        // --- playables JSON (bff-web-guacamole.musicradio.com) ---
        if (has("playables/stHeartLondon"))
            return mk(R"J({"playback":[{"canUse":"false","url":"https://cdn.example.com/no.aac"},{"canUse":true,"url":"https://cdn.example.com/bool.aac"},"junk",{"canUse":"true"},{"canUse":"true","url":"not a url"},{"canUse":"true","url":"  https://cdn.example.com/heart.aac  "},{"canUse":"true","url":"https://cdn.example.com/second.aac"}]})J");
        if (has("playables/12345"))
            return mk(R"J({"playback":{"only":{"canUse":"true","url":"//cdn.example.com/chill.aac"}}})J");
        if (has("playables/stCap"))
            return mk(R"J({"playback":[{"canUse":"True","url":"https://cdn.example.com/cap.aac"},{"canUse":"true","url":""}]})J");
        if (has("playables/epOne"))
            return mk(R"J({"playback":[{"canUse":"true","url":"https://cdn.example.com/ep-one.mp3"}]})J");
        if (has("playables/epTwo"))
            return mk(R"J({"playback":[{"canUse":"true","url":"https://cdn.example.com/ep-two.m4a"}]})J");
        if (has("playables/catchEp1"))
            return mk(R"J({"playback":[{"canUse":"true","url":"https://cdn.example.com/catch-ep1.m4a"}]})J");
        if (has("playables/fallbackEp"))
            return mk(R"J({"playback":[{"canUse":"true","url":"https://cdn.example.com/fallback-ep.m4a"}]})J");
        if (has("playables/noPlay"))
            return mk(R"J({"playback":[]})J");
        if (has("playables/7DrorSc"))
            return mk(R"J({"playback":[{"canUse":"true","url":"https://cdn.example.com/trailer.mp3"}]})J");
        if (has("playables/2zGmrV6DnvogKkNCXkwkQ8HQTA"))
            return mk(R"J({"playback":[{"canUse":"true","url":"https://cdn.example.com/ferrari.m4a"}]})J");

        // --- GlobalPlayerLive pages ---
        if (has("globalplayer.com/live/heart/london"))
            return mk(gp_t_page(
                R"J({"station":{"id":"stHeartLondon","name":"Heart London","tagline":"London's Heart","brandLogo":"https://img.example.com/heart.png"}})J"));
        if (has("globalplayer.com/live/smoothchill/uk"))
            return mk(gp_t_page(
                R"J({"station":{"id":12345,"name":"","tagline":42,"brandLogo":"/relative.png"}})J"));
        if (has("globalplayer.com/live/capital/uk"))
            return mk(gp_t_page(
                R"J({"station":{"id":"stCap","name":"Capital"}})J"));
        if (has("globalplayer.com/live/classicfm/uk"))
            return mk(gp_t_page(R"J({})J"));
        if (has("globalplayer.com/live/lbc/uk"))
            return mk("<html>no next data</html>");
        if (has("globalplayer.com/live/kiss/uk"))
            return mk(gp_t_page(
                R"J({"station":{"name":"Kiss"}})J"));

        // --- GlobalPlayerLivePlaylist pages ---
        if (has("globalplayer.com/playlists/8bLk"))
            return mk(gp_t_page(
                R"J({"playlistData":{"streamUrl":"https://cdn.example.com/hof.aac","image":"https://img.example.com/hof.jpg","description":"Hall of Fame","title":"Classic FM Hall of Fame"}})J"));
        if (has("globalplayer.com/playlists/xyz9"))
            return mk(gp_t_page(
                R"J({"playlistData":{"streamUrl":"relative/stream.aac","image":{"url":"https://img.example.com/nested.jpg"},"description":null,"title":7}})J"));
        if (has("globalplayer.com/playlists/null1"))
            return mk(gp_t_page(
                R"J({"playlistData":{"streamUrl":null,"title":"Null stream"}})J"));
        if (has("globalplayer.com/playlists/miss1"))
            return mk(gp_t_page(R"J({"playlistData":{}})J"));

        // --- GlobalPlayerAudio pages ---
        if (has("globalplayer.com/podcasts/42KuaM"))
            return mk(gp_t_page(
                R"J({"podcastInfo":{"metadata":{"image":{"url":"https://img.example.com/filthy.jpg"},"description":"A podcast","title":"Filthy Ritual"},"blocks":[{"items":[{"id":"shouldNotFetch"}]},{"items":[{"id":"epOne","image":{"url":"https://img.example.com/ep-one.jpg"},"description":"Ep one desc","title":"Trailer"},{"id":"epTwo"}]}]}})J"));
        if (has("globalplayer.com/catchup/lbc/uk/46vyD7z"))
            return mk(gp_t_page(
                R"J({"catchupShow":{"metadata":{"image":{"url":"https://img.example.com/ferrari.jpg"},"description":"Breakfast","title":"Nick Ferrari"},"blocks":[{},{"items":[{"id":"catchEp1","title":"Monday show"}]}]},"catchupInfo":{"metadata":{"title":"Wrong container"},"blocks":[{},{"items":[]}]}})J"));
        if (has("globalplayer.com/catchup/capital/uk/show9"))
            return mk(gp_t_page(
                R"J({"catchupInfo":{"metadata":{"title":"Capital Breakfast"},"blocks":[{},{"items":[{"id":"fallbackEp"}]}]}})J"));
        if (has("globalplayer.com/catchup/heart/uk/showNull"))
            return mk(gp_t_page(
                R"J({"catchupShow":null,"catchupInfo":{"metadata":{"title":"Fallback"},"blocks":[{},{"items":[]}]}})J"));
        if (has("globalplayer.com/podcasts/short1"))
            return mk(gp_t_page(
                R"J({"podcastInfo":{"metadata":{"title":"Short"},"blocks":[{"items":[]}]}})J"));
        if (has("globalplayer.com/podcasts/badEntry"))
            return mk(gp_t_page(
                R"J({"podcastInfo":{"metadata":{"title":"Bad"},"blocks":[{},{"items":[{"title":"no id"}]}]}})J"));
        if (has("globalplayer.com/podcasts/badPlay"))
            return mk(gp_t_page(
                R"J({"podcastInfo":{"metadata":{"title":"Bad play"},"blocks":[{},{"items":[{"id":"noPlay"}]}]}})J"));
        if (has("globalplayer.com/podcasts/empty1"))
            return mk(gp_t_page(
                R"J({"podcastInfo":{"metadata":{"title":"Empty show"},"blocks":[{},{"items":[]}]}})J"));

        // --- GlobalPlayerAudioEpisode pages ---
        if (has("globalplayer.com/podcasts/episodes/7DrorSc"))
            return mk(gp_t_page(
                R"J({"podcastEpisode":{"metadata":{"image":{"url":"https://img.example.com/filthy.jpg"},"description":"Trailer desc","title":"Filthy Ritual - Trailer"}}})J"));
        if (has("globalplayer.com/catchup/lbc/uk/episodes/"
                "2zGmrV6DnvogKkNCXkwkQ8HQTA"))
            return mk(gp_t_page(
                R"J({"catchupEpisode":{"metadata":{"image":{"url":"https://img.example.com/ferrari.jpg"},"description":"Breakfast","title":"Nick Ferrari"}}})J"));
        if (has("globalplayer.com/podcasts/episodes/wrong1"))
            return mk(gp_t_page(
                R"J({"catchupEpisode":{"metadata":{"title":"Wrong"}}})J"));

        // --- GlobalPlayerVideo pages ---
        if (has("globalplayer.com/videos/2JsSZ7Gm2uP"))
            return mk(gp_t_page(
                R"J({"videoData":{"url":"https://cdn.example.com/aria.mp4","image":{"url":"https://img.example.com/aria.jpg"},"description":"Handel aria","title":"Treble sings"}})J"));
        if (has("globalplayer.com/videos/vidSparse"))
            return mk(gp_t_page(
                R"J({"videoData":{"url":"notaurl","image":"https://img.example.com/flat.jpg","description":"","title":null}})J"));
        if (has("globalplayer.com/videos/vidMiss"))
            return mk(gp_t_page(R"J({})J"));
        if (has("globalplayer.com/videos/vidStr"))
            return mk(gp_t_page(R"J({"videoData":"junk"})J"));

        return std::nullopt;
    };
    return make_context(fetch, Value::object({}),
                        [](const std::string& w) {
                            gp_warnings.push_back(w);
                        });
}

static std::vector<std::shared_ptr<InfoExtractor>> gp_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_globalplayer_extractors(out);
    return out;
}
// First suitable extractor's ie_key (dispatch), "" when none.
static std::string gp_t_dispatch(const std::string& url) {
    for (auto& ie : gp_t_extractors())
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static Value gp_t_extract(const std::string& url, ExtractContext& ctx) {
    for (auto& ie : gp_t_extractors())
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    throw UnsupportedError(url);
}

static void gp_test_dispatch() {
    auto ies = gp_t_extractors();
    CHECK_EQ(ies.size(), size_t(5));
    CHECK_EQ(ies[0]->ie_key(), std::string("GlobalPlayerLive"));
    CHECK_EQ(ies[1]->ie_key(),
             std::string("GlobalPlayerLivePlaylist"));
    CHECK_EQ(ies[2]->ie_key(), std::string("GlobalPlayerAudio"));
    CHECK_EQ(ies[3]->ie_key(),
             std::string("GlobalPlayerAudioEpisode"));
    CHECK_EQ(ies[4]->ie_key(), std::string("GlobalPlayerVideo"));

    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/live/heart/"
                           "london/"),
             std::string("GlobalPlayerLive"));
    CHECK_EQ(gp_t_dispatch("http://www.globalplayer.com/live/heart/"
                           "uk/"),
             std::string("GlobalPlayerLive"));
    // Live needs the second (region) segment.
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/live/heart/"),
             std::string(""));
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/live/heart"),
             std::string(""));
    // www. is required upstream.
    CHECK_EQ(gp_t_dispatch("https://globalplayer.com/live/heart/uk/"),
             std::string(""));
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/playlists/"
                           "8bLk/"),
             std::string("GlobalPlayerLivePlaylist"));
    // Unanchored tail: prefix match, as upstream.
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/playlists/"
                           "8bLk/extra"),
             std::string("GlobalPlayerLivePlaylist"));
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/podcasts/"
                           "42KuaM/"),
             std::string("GlobalPlayerAudio"));
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/podcasts/"
                           "42KuaM?x=1"),
             std::string("GlobalPlayerAudio"));
    // The load-bearing-looking case that is not: Audio's trailing
    // anchor keeps episode URLs on AudioEpisode in any order.
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/podcasts/"
                           "episodes/7DrorSc/"),
             std::string("GlobalPlayerAudioEpisode"));
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/catchup/lbc/"
                           "uk/46vyD7z/"),
             std::string("GlobalPlayerAudio"));
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/catchup/lbc/"
                           "uk/episodes/abc123"),
             std::string("GlobalPlayerAudioEpisode"));
    // Bare .../episodes (no episode id) is Audio with id='episodes',
    // exactly as upstream's patterns resolve it.
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/podcasts/"
                           "episodes"),
             std::string("GlobalPlayerAudio"));
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/catchup/lbc/"
                           "uk/episodes"),
             std::string("GlobalPlayerAudio"));
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/podcasts/"
                           "42KuaM/extra"),
             std::string(""));
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/podcasts/"
                           "episodes/abc/extra"),
             std::string(""));
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/videos/"
                           "2JsSZ7Gm2uP/"),
             std::string("GlobalPlayerVideo"));
    CHECK_EQ(gp_t_dispatch("https://www.globalplayer.com/videos/abc/"
                           "extra"),
             std::string("GlobalPlayerVideo"));
    CHECK_EQ(gp_t_dispatch("https://example.com/live/heart/uk/"),
             std::string(""));
}

static void gp_test_live() {
    {
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/live/heart/london/", ctx);
        // Result id is the station id, not the URL slug.
        CHECK_EQ(gp_t_str(v, "id"), std::string("stHeartLondon"));
        // First canUse=='true' entry with a usable URL wins; bool
        // true, junk, missing/invalid URLs are skipped, whitespace
        // is stripped by url_or_none.
        CHECK_EQ(gp_t_str(v, "url"),
                 std::string("https://cdn.example.com/heart.aac"));
        CHECK_EQ(gp_t_str(v, "ext"), std::string("aac"));
        CHECK_EQ(gp_t_str(v, "vcodec"), std::string("none"));
        CHECK(gp_t_bool(v, "is_live"));
        CHECK_EQ(gp_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/heart.png"));
        CHECK_EQ(gp_t_str(v, "description"),
                 std::string("London's Heart"));
        CHECK_EQ(gp_t_str(v, "title"), std::string("Heart London"));
        CHECK_EQ(gp_seen_count("playables/stHeartLondon|heart"), 1);
        CHECK_EQ(gp_seen_count("live/heart/london/|heart"), 1);
    }
    {
        // Numeric station id stringified; '' title kept, non-string
        // tagline and relative brandLogo dropped; dict-form
        // playback and protocol-relative URL pass through.
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/live/smoothchill/uk/", ctx);
        CHECK_EQ(gp_t_str(v, "id"), std::string("12345"));
        CHECK_EQ(gp_t_str(v, "url"),
                 std::string("//cdn.example.com/chill.aac"));
        CHECK(gp_t_has(v, "title"));
        CHECK_EQ(gp_t_str(v, "title"), std::string(""));
        CHECK(!gp_t_has(v, "description"));
        CHECK(!gp_t_has(v, "thumbnail"));
        CHECK_EQ(gp_seen_count("playables/12345|smoothchill"), 1);
    }
    {
        // canUse 'True' (capital) does not count; require fires.
        auto ctx = gp_t_ctx();
        CHECK_THROWS(gp_t_extract(
            "https://www.globalplayer.com/live/capital/uk/", ctx));
    }
    {
        auto ctx = gp_t_ctx();
        CHECK_THROWS(gp_t_extract(
            "https://www.globalplayer.com/live/classicfm/uk/", ctx));
        CHECK_EQ(gp_seen_count("playables/"), 0);
    }
    {
        auto ctx = gp_t_ctx();
        CHECK_THROWS(gp_t_extract(
            "https://www.globalplayer.com/live/lbc/uk/", ctx));
    }
    {
        auto ctx = gp_t_ctx();
        CHECK_THROWS(gp_t_extract(
            "https://www.globalplayer.com/live/kiss/uk/", ctx));
        CHECK_EQ(gp_seen_count("playables/"), 0);
    }
}

static void gp_test_live_playlist() {
    {
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/playlists/8bLk/", ctx);
        CHECK_EQ(gp_t_str(v, "id"), std::string("8bLk"));
        CHECK_EQ(gp_t_str(v, "url"),
                 std::string("https://cdn.example.com/hof.aac"));
        CHECK_EQ(gp_t_str(v, "ext"), std::string("aac"));
        CHECK_EQ(gp_t_str(v, "vcodec"), std::string("none"));
        CHECK(gp_t_bool(v, "is_live"));
        CHECK_EQ(gp_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/hof.jpg"));
        CHECK_EQ(gp_t_str(v, "description"),
                 std::string("Hall of Fame"));
        CHECK_EQ(gp_t_str(v, "title"),
                 std::string("Classic FM Hall of Fame"));
        CHECK_EQ(gp_seen_count("playables/"), 0);
    }
    {
        // streamUrl verbatim (relative stays); nested image object,
        // null description and numeric title drop.
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/playlists/xyz9/", ctx);
        CHECK_EQ(gp_t_str(v, "url"), std::string("relative/stream.aac"));
        CHECK(!gp_t_has(v, "thumbnail"));
        CHECK(!gp_t_has(v, "description"));
        CHECK(!gp_t_has(v, "title"));
    }
    {
        // Null streamUrl: url key dropped, rest stays.
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/playlists/null1/", ctx);
        CHECK(!gp_t_has(v, "url"));
        CHECK_EQ(gp_t_str(v, "title"), std::string("Null stream"));
        CHECK(gp_t_bool(v, "is_live"));
    }
    {
        auto ctx = gp_t_ctx();
        CHECK_THROWS(gp_t_extract(
            "https://www.globalplayer.com/playlists/miss1/", ctx));
    }
}

static void gp_test_audio() {
    {
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/podcasts/42KuaM/", ctx);
        CHECK_EQ(gp_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(gp_t_str(v, "id"), std::string("42KuaM"));
        CHECK_EQ(gp_t_str(v, "title"), std::string("Filthy Ritual"));
        CHECK_EQ(gp_t_str(v, "description"),
                 std::string("A podcast"));
        CHECK_EQ(gp_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/filthy.jpg"));
        CHECK_EQ(gp_t_arr(v, "entries"), size_t(2));
        const Value& e0 = gp_t_at(v, "entries", 0);
        CHECK_EQ(gp_t_str(e0, "id"), std::string("epOne"));
        CHECK_EQ(gp_t_str(e0, "url"),
                 std::string("https://cdn.example.com/ep-one.mp3"));
        CHECK_EQ(gp_t_str(e0, "vcodec"), std::string("none"));
        CHECK_EQ(gp_t_str(e0, "extractor"),
                 std::string("GlobalPlayerAudioEpisode"));
        CHECK_EQ(gp_t_str(e0, "extractor_key"),
                 std::string("GlobalPlayerAudioEpisode"));
        CHECK_EQ(gp_t_str(e0, "webpage_url"),
                 std::string("https://www.globalplayer.com/podcasts/"
                             "episodes/epOne"));
        CHECK_EQ(gp_t_str(e0, "title"), std::string("Trailer"));
        CHECK_EQ(gp_t_str(e0, "description"),
                 std::string("Ep one desc"));
        CHECK_EQ(gp_t_str(e0, "thumbnail"),
                 std::string("https://img.example.com/ep-one.jpg"));
        CHECK(!gp_t_has(e0, "ext"));
        CHECK(!gp_t_has(e0, "is_live"));
        const Value& e1 = gp_t_at(v, "entries", 1);
        CHECK_EQ(gp_t_str(e1, "id"), std::string("epTwo"));
        CHECK_EQ(gp_t_str(e1, "url"),
                 std::string("https://cdn.example.com/ep-two.m4a"));
        CHECK_EQ(gp_t_str(e1, "webpage_url"),
                 std::string("https://www.globalplayer.com/podcasts/"
                             "episodes/epTwo"));
        CHECK(!gp_t_has(e1, "title"));
        // blocks[0] ignored; entry fetches carry the playlist id as
        // video_id, as upstream passes it.
        CHECK_EQ(gp_seen_count("shouldNotFetch"), 0);
        CHECK_EQ(gp_seen_count("playables/epOne|42KuaM"), 1);
        CHECK_EQ(gp_seen_count("playables/epTwo|42KuaM"), 1);
    }
    {
        // catchupShow wins over catchupInfo when both present.
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/catchup/lbc/uk/46vyD7z/",
            ctx);
        CHECK_EQ(gp_t_str(v, "id"), std::string("46vyD7z"));
        CHECK_EQ(gp_t_str(v, "title"), std::string("Nick Ferrari"));
        CHECK_EQ(gp_t_arr(v, "entries"), size_t(1));
        const Value& e0 = gp_t_at(v, "entries", 0);
        CHECK_EQ(gp_t_str(e0, "webpage_url"),
                 std::string("https://www.globalplayer.com/catchup/"
                             "lbc/uk/episodes/catchEp1"));
        CHECK_EQ(gp_t_str(e0, "url"),
                 std::string("https://cdn.example.com/catch-ep1.m4a"));
    }
    {
        // catchupInfo fallback when catchupShow is absent.
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/catchup/capital/uk/show9/",
            ctx);
        CHECK_EQ(gp_t_str(v, "title"),
                 std::string("Capital Breakfast"));
        CHECK_EQ(gp_t_arr(v, "entries"), size_t(1));
        CHECK_EQ(gp_t_str(gp_t_at(v, "entries", 0), "webpage_url"),
                 std::string("https://www.globalplayer.com/catchup/"
                             "capital/uk/episodes/fallbackEp"));
    }
    {
        // Present-but-null catchupShow does not fall back.
        auto ctx = gp_t_ctx();
        CHECK_THROWS(gp_t_extract(
            "https://www.globalplayer.com/catchup/heart/uk/showNull/",
            ctx));
    }
    {
        auto ctx = gp_t_ctx();
        CHECK_THROWS(gp_t_extract(
            "https://www.globalplayer.com/podcasts/short1/", ctx));
    }
    {
        auto ctx = gp_t_ctx();
        CHECK_THROWS(gp_t_extract(
            "https://www.globalplayer.com/podcasts/badEntry/", ctx));
    }
    {
        // Eager entries: unusable playback aborts the playlist.
        auto ctx = gp_t_ctx();
        CHECK_THROWS(gp_t_extract(
            "https://www.globalplayer.com/podcasts/badPlay/", ctx));
    }
    {
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/podcasts/empty1/", ctx);
        CHECK_EQ(gp_t_arr(v, "entries"), size_t(0));
        CHECK_EQ(gp_t_str(v, "title"), std::string("Empty show"));
        CHECK_EQ(gp_seen_count("playables/"), 0);
    }
}

static void gp_test_episode() {
    {
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/podcasts/episodes/7DrorSc/",
            ctx);
        CHECK_EQ(gp_t_str(v, "id"), std::string("7DrorSc"));
        CHECK_EQ(gp_t_str(v, "url"),
                 std::string("https://cdn.example.com/trailer.mp3"));
        CHECK_EQ(gp_t_str(v, "vcodec"), std::string("none"));
        CHECK(!gp_t_has(v, "ext"));
        CHECK_EQ(gp_t_str(v, "title"),
                 std::string("Filthy Ritual - Trailer"));
        CHECK_EQ(gp_t_str(v, "description"),
                 std::string("Trailer desc"));
        CHECK_EQ(gp_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/filthy.jpg"));
        CHECK_EQ(gp_seen_count("playables/7DrorSc|7DrorSc"), 1);
    }
    {
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/catchup/lbc/uk/episodes/"
            "2zGmrV6DnvogKkNCXkwkQ8HQTA/",
            ctx);
        CHECK_EQ(gp_t_str(v, "id"),
                 std::string("2zGmrV6DnvogKkNCXkwkQ8HQTA"));
        CHECK_EQ(gp_t_str(v, "url"),
                 std::string("https://cdn.example.com/ferrari.m4a"));
        CHECK_EQ(gp_t_str(v, "title"), std::string("Nick Ferrari"));
    }
    {
        // Podcast URL requires podcastEpisode, not catchupEpisode.
        auto ctx = gp_t_ctx();
        CHECK_THROWS(gp_t_extract(
            "https://www.globalplayer.com/podcasts/episodes/wrong1/",
            ctx));
        CHECK_EQ(gp_seen_count("playables/"), 0);
    }
}

static void gp_test_video() {
    {
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/videos/2JsSZ7Gm2uP/", ctx);
        CHECK_EQ(gp_t_str(v, "id"), std::string("2JsSZ7Gm2uP"));
        CHECK_EQ(gp_t_str(v, "url"),
                 std::string("https://cdn.example.com/aria.mp4"));
        CHECK_EQ(gp_t_str(v, "thumbnail"),
                 std::string("https://img.example.com/aria.jpg"));
        CHECK_EQ(gp_t_str(v, "description"),
                 std::string("Handel aria"));
        CHECK_EQ(gp_t_str(v, "title"), std::string("Treble sings"));
        CHECK(!gp_t_has(v, "vcodec"));
        CHECK(!gp_t_has(v, "ext"));
        CHECK_EQ(gp_seen_count("playables/"), 0);
    }
    {
        // Invalid url and flat-string image drop; '' description
        // kept; null title dropped. No error, as upstream.
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/videos/vidSparse/", ctx);
        CHECK_EQ(gp_t_str(v, "id"), std::string("vidSparse"));
        CHECK(!gp_t_has(v, "url"));
        CHECK(!gp_t_has(v, "thumbnail"));
        CHECK(gp_t_has(v, "description"));
        CHECK_EQ(gp_t_str(v, "description"), std::string(""));
        CHECK(!gp_t_has(v, "title"));
    }
    {
        auto ctx = gp_t_ctx();
        CHECK_THROWS(gp_t_extract(
            "https://www.globalplayer.com/videos/vidMiss/", ctx));
    }
    {
        // Non-object videoData is traverse-only upstream: id only.
        auto ctx = gp_t_ctx();
        Value v = gp_t_extract(
            "https://www.globalplayer.com/videos/vidStr/", ctx);
        CHECK_EQ(gp_t_str(v, "id"), std::string("vidStr"));
        CHECK(!gp_t_has(v, "url"));
        CHECK(!gp_t_has(v, "title"));
    }
}

void run_globalplayer_tests() {
    gp_test_dispatch();
    gp_test_live();
    gp_test_live_playlist();
    gp_test_audio();
    gp_test_episode();
    gp_test_video();
}

// ===== idagio tests =====
// DRAFT tests for group42 idagio.py portion. Canned fixtures only;
// no real site is contacted. Fixtures/expected values mirror
// group42_draft_idagio_oracle.py.
//
// Coordinator: paste into tests/test_extractors_group42.cpp, call
// run_idagio_tests() from main(), and (once
// register_idagio_extractors is merged into the group42
// registration) optionally switch idagio_t_extract() to
// extract_url(); the dispatch checks below pin the load-bearing
// IdagioTrack-before-IdagioRecording and
// IdagioPersonalPlaylist-before-IdagioPlaylist orders either way.
// Standalone check used while drafting:
//   g++ -std=c++17 -DIDAGIO42_STANDALONE_MAIN -I<tree>/src
//     -I<tree>/tests group42_draft_idagio.cpp
//     group42_draft_idagio_test.cpp -L<tree>/build
//     -lytdlp_cpp -lcrypto -o /tmp/test_idagio42



namespace ytdlp {
// Declared in group42_draft_idagio.cpp (coordinator: group42
// header).
void register_idagio_extractors(
    std::vector<std::shared_ptr<InfoExtractor>>& out);
}  // namespace ytdlp

static bool idagio_t_contains(const std::string& s,
                              const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool idagio_t_has(const Value& v, const char* k) {
    return v.find(k) != nullptr;
}
static std::string idagio_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double idagio_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t idagio_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& idagio_t_at(const Value& v, const char* k,
                                size_t i) {
    return v.find(k)->as_array()[i];
}
static std::string idagio_t_elem(const Value& v, const char* k,
                                 size_t i) {
    const Value& e = idagio_t_at(v, k, i);
    return e.is_string() ? e.as_string() : std::string();
}

// Request log + warnings (reset by idagio_t_ctx()).
static std::vector<std::string> idagio_seen_urls;
static std::vector<std::string> idagio_warnings;
static bool idagio_t_seen(const std::string& sub) {
    for (const auto& u : idagio_seen_urls)
        if (idagio_t_contains(u, sub)) return true;
    return false;
}

static ExtractContext idagio_t_ctx() {
    idagio_seen_urls.clear();
    idagio_warnings.clear();
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k +
                 "=" + v;
        idagio_seen_urls.push_back(u);
        auto mk = [&](const char* c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) {
            return idagio_t_contains(u, sub);
        };

        // --- IdagioTrack metadata (v2.0/metadata/tracks/<id>) ---
        if (has("api.idagio.com/v2.0/metadata/tracks/2002"))
            return mk(R"J({"result":{"piece":{"title":"Theme. Andante","workpart":{"work":{"composer":{"name":"Edward Elgar"},"genre":{"title":"Orchestral"},"subgenre":{"title":"Other Orchestral Music"}}}},"recording":{"created_at":1554474370123,"location":"Liverpool","conductor":{"name":"Vasily Petrenko"},"ensembles":[{"name":"Royal Liverpool Philharmonic Orchestra"},{"name":123},{}],"soloists":[{"name":""}]},"duration":82}})J");
        if (has("api.idagio.com/v2.0/metadata/tracks/2003"))
            return mk(
                R"J({"error_code":"idagio.error.blocked.location"})J");
        // tracks/2004 deliberately unserved (fatal=False path).
        if (has("api.idagio.com/v2.0/metadata/tracks/2005"))
            return mk(R"J({"error_code":"idagio.error.other","result":{"piece":{"title":"","workpart":{"work":{"composer":{"name":""},"genre":{"title":""}}}},"recording":{"created_at":"1518076337000","location":5,"conductor":{"name":""},"soloists":[{"name":"Solo"}]},"duration":"316"}})J");
        if (has("api.idagio.com/v2.0/metadata/tracks/2999"))
            return mk("{}");

        // --- IdagioTrack content (v1.8/content/track/<id>) ---
        if (has("api.idagio.com/v1.8/content/track/2002"))
            return mk(
                R"J({"url":"https://cdn.example.com/track2002.mp3"})J");
        if (has("api.idagio.com/v1.8/content/track/2004"))
            return mk(R"J({"url":"not a url"})J");
        if (has("api.idagio.com/v1.8/content/track/2005"))
            return mk(R"J({"url":"//cdn.example.com/track2005.mp3"})J");
        // content/track/2003 must never be requested (geo check
        // fires first); content/track/2999 unserved (fatal=True).

        // --- IdagioRecording (v2.0/metadata/recordings/<id>) ---
        if (has("api.idagio.com/v2.0/metadata/recordings/1001"))
            return mk(R"J({"result":{"work":{"title":"Variations on an Original Theme op. 36","composer":{"name":"Edward Elgar"},"genre":{"title":"Orchestral"},"subgenre":{"title":"Other Orchestral Music"}},"created_at":1554474370999,"location":"","conductor":{"name":""},"ensembles":[{"name":"Royal Liverpool Philharmonic Orchestra"}],"tags":["a",1,"",null],"tracks":[{"id":2002,"recording":{"id":1001}},{"id":0,"recording":{"id":1001}},{"id":2006},{"id":"2007","recording":{"id":"1001"}},{"recording":{"id":1001}},"junk",{"id":2008,"recording":{"id":0}},{"id":2009,"recording":{"id":""}}]}})J");
        if (has("api.idagio.com/v2.0/metadata/recordings/1002"))
            return mk(R"J({"result":{"tracks":[]}})J");

        // --- IdagioAlbum (v2.0/metadata/albums/<slug>) ---
        if (has("api.idagio.com/v2.0/metadata/albums/elgar-test"))
            return mk(R"J({"result":{"id":"a9f139b8-f70d-4b8a-a9a4-5fe8d35eaf9c","title":"Elgar: Enigma Variations","publishDate":"2019-03-29T00:00:00.000Z","lastModified":"2019-07-08T12:34:56Z","imageUrl":"https://img.example.com/albums/880040420521/main.jpg","description":"","participants":[{"name":"Vasily Petrenko"},{"name":123},{},{"name":""}],"tags":["recommended",""],"tracks":[{"id":2002,"recording":{"id":1001}}]}})J");
        if (has("api.idagio.com/v2.0/metadata/albums/sparse-album"))
            return mk(R"J({"result":{"id":123,"title":null,"publishDate":12345,"lastModified":"not a date","imageUrl":"notaurl","description":5,"participants":"nope","tags":{"a":"x","b":2},"tracks":{"first":{"id":2010,"recording":{"id":1003}},"second":{"id":0,"recording":{"id":1003}}}}})J");

        // --- IdagioPlaylist (v2.0/playlists/<slug>) ---
        if (has("api.idagio.com/v2.0/playlists/beethoven-test"))
            return mk(R"J({"result":{"id":"31652bec-8c5b-460e-a3f0-cf1f69817f53","title":"Beethoven: the most beautiful piano music","imageUrl":"https://img.example.com/playlists/31652bec/main.jpg","description":"desc","curator":{"name":"IDAGIO"},"tracks":[{"id":2002,"recording":{"id":1001}},{"id":2007,"recording":{"id":1001}}]}})J");
        if (has("api.idagio.com/v2.0/playlists/sparse-list"))
            return mk(R"J({"result":{}})J");
        if (has("api.idagio.com/v2.0/playlists/no-result"))
            return mk(R"J({"error":"nope"})J");
        if (has("api.idagio.com/v2.0/playlists/null-result"))
            return mk(R"J({"result":null})J");

        // --- IdagioPersonalPlaylist (v1.0/personal-playlists/) ---
        if (has("api.idagio.com/v1.0/personal-playlists/"
                "99dad72e-7b3a-45a4-b216-867c08046ed8"))
            return mk(R"J({"result":{"title":"Test","image_url":"https://img.example.com/artists/86371/main.jpg","user_id":"1a6f16a6-4514-4d0c-b481-3a9877835626","created_at":1602859138000,"updated_at":1755616667000,"tracks":[{"id":2002,"recording":{"id":1001}}]}})J");
        if (has("api.idagio.com/v1.0/personal-playlists/"
                "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee"))
            return mk(
                R"J({"result":{"user_id":"","image_url":"","tracks":null}})J");

        return std::nullopt;
    };
    return make_context(fetch, Value::object({}),
                        [](const std::string& w) {
                            idagio_warnings.push_back(w);
                        });
}

static std::vector<std::shared_ptr<InfoExtractor>>
idagio_t_extractors() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_idagio_extractors(out);
    return out;
}
// First suitable extractor's ie_key (dispatch), "" when none.
static std::string idagio_t_dispatch(const std::string& url) {
    for (auto& ie : idagio_t_extractors())
        if (ie->suitable(url)) return ie->ie_key();
    return "";
}
static Value idagio_t_extract(const std::string& url,
                              ExtractContext& ctx) {
    for (auto& ie : idagio_t_extractors())
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    throw UnsupportedError(url);
}

static void test_idagio_dispatch() {
    // ---- registration order ----
    {
        auto ies = idagio_t_extractors();
        CHECK_EQ(ies.size(), size_t(5));
        CHECK_EQ(ies[0]->ie_key(), std::string("IdagioTrack"));
        CHECK_EQ(ies[1]->ie_key(), std::string("IdagioRecording"));
        CHECK_EQ(ies[2]->ie_key(), std::string("IdagioAlbum"));
        CHECK_EQ(ies[3]->ie_key(),
                 std::string("IdagioPersonalPlaylist"));
        CHECK_EQ(ies[4]->ie_key(), std::string("IdagioPlaylist"));
    }
    // Load-bearing overlap 1: track URL is IdagioTrack, not
    // IdagioRecording (dropped trackId lookahead).
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/recordings/1001?trackId=2002"),
             std::string("IdagioTrack"));
    CHECK_EQ(idagio_t_dispatch("https://app.idagio.com/recordings/"
                               "1001?utm_source=pcl&trackId=2002"),
             std::string("IdagioTrack"));
    CHECK_EQ(idagio_t_dispatch(
                 "https://www.app.idagio.com/de/recordings/1001"
                 "?trackId=2002&utm_source=pcl"),
             std::string("IdagioTrack"));
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/recordings/1001"),
             std::string("IdagioRecording"));
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/de/recordings/1001"
                 "?utm_source=pcl"),
             std::string("IdagioRecording"));
    // trackId only in the fragment: Recording upstream and here.
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/recordings/1001#trackId=2002"),
             std::string("IdagioRecording"));
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/albums/elgar-test"),
             std::string("IdagioAlbum"));
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/de/albums/elgar-test"),
             std::string("IdagioAlbum"));
    // Load-bearing overlap 2: personal playlist is
    // IdagioPersonalPlaylist, not IdagioPlaylist with
    // id='personal' (dropped (?!personal/) lookahead).
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/playlists/personal/"
                 "99dad72e-7b3a-45a4-b216-867c08046ed8"),
             std::string("IdagioPersonalPlaylist"));
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/de/playlists/personal/"
                 "99dad72e-7b3a-45a4-b216-867c08046ed8"),
             std::string("IdagioPersonalPlaylist"));
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/playlists/beethoven-test"),
             std::string("IdagioPlaylist"));
    // /playlists/personal with no /<id> is a plain playlist with
    // id='personal', upstream and here.
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/playlists/personal"),
             std::string("IdagioPlaylist"));
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/playlists/personalXYZ"),
             std::string("IdagioPlaylist"));
    // Pinned deviation: non-hex personal id matches nothing
    // upstream; here the dropped lookahead lets IdagioPlaylist
    // take it with id='personal'.
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/playlists/personal/xyz"),
             std::string("IdagioPlaylist"));
    // Non-matching URLs.
    CHECK_EQ(idagio_t_dispatch(
                 "https://app.idagio.com/recordings/abc"),
             std::string(""));
    CHECK_EQ(idagio_t_dispatch("https://app.idagio.com/albums/"),
             std::string(""));
    CHECK_EQ(idagio_t_dispatch(
                 "https://example.com/recordings/1001?trackId=2002"),
             std::string(""));
    CHECK_EQ(idagio_t_dispatch("https://app.idagio.com/"),
             std::string(""));
}

static void test_idagio_track() {
    auto ctx = idagio_t_ctx();
    Value v = idagio_t_extract(
        "https://app.idagio.com/recordings/1001?trackId=2002", ctx);
    CHECK_EQ(idagio_t_str(v, "ext"), std::string("mp3"));
    CHECK_EQ(idagio_t_str(v, "vcodec"), std::string("none"));
    CHECK_EQ(idagio_t_str(v, "id"), std::string("2002"));
    CHECK_EQ(idagio_t_str(v, "url"),
             std::string("https://cdn.example.com/track2002.mp3"));
    CHECK_EQ(idagio_t_str(v, "title"), std::string("Theme. Andante"));
    CHECK_EQ(idagio_t_str(v, "track"), std::string("Theme. Andante"));
    // created_at ms -> s (floor): 1554474370123 // 1000.
    CHECK_EQ(idagio_t_num(v, "timestamp"), 1554474370.0);
    CHECK_EQ(idagio_t_str(v, "location"), std::string("Liverpool"));
    CHECK_EQ(idagio_t_num(v, "duration"), 82.0);
    // filter drops the '' soloist and the non-string ensemble name.
    CHECK_EQ(idagio_t_arr(v, "artists"), size_t(2));
    CHECK_EQ(idagio_t_elem(v, "artists", 0),
             std::string("Vasily Petrenko"));
    CHECK_EQ(idagio_t_elem(v, "artists", 1),
             std::string("Royal Liverpool Philharmonic Orchestra"));
    CHECK_EQ(idagio_t_arr(v, "composers"), size_t(1));
    CHECK_EQ(idagio_t_elem(v, "composers", 0),
             std::string("Edward Elgar"));
    CHECK_EQ(idagio_t_arr(v, "genres"), size_t(2));
    CHECK_EQ(idagio_t_elem(v, "genres", 0), std::string("Orchestral"));
    CHECK_EQ(idagio_t_elem(v, "genres", 1),
             std::string("Other Orchestral Music"));
    // Both API calls made; content query carries the upstream
    // parameter set (std::map order on the wire).
    CHECK(idagio_t_seen(
        "api.idagio.com/v2.0/metadata/tracks/2002"));
    CHECK(idagio_t_seen(
        "api.idagio.com/v1.8/content/track/2002?client_type=web-4"
        "&format=2&quality=0"));
}

static void test_idagio_track_geo_and_sparse() {
    // Geo-blocked: GeoRestrictedError, content never fetched.
    {
        auto ctx = idagio_t_ctx();
        bool geo = false;
        try {
            idagio_t_extract(
                "https://app.idagio.com/recordings/1001?trackId=2003",
                ctx);
        } catch (const GeoRestrictedError& e) {
            geo = true;
            CHECK_EQ(std::string(e.what()),
                     std::string("This video is not available from "
                                 "your location due to geo "
                                 "restriction"));
            CHECK(e.countries.empty());
        }
        CHECK(geo);
        CHECK(idagio_t_seen("metadata/tracks/2003"));
        CHECK(!idagio_t_seen("content/track/2003"));
    }
    // Metadata fetch failure (fatal=False): no metadata keys, and
    // an invalid content url is dropped (null-drop), leaving only
    // ext/vcodec/id.
    {
        auto ctx = idagio_t_ctx();
        Value v = idagio_t_extract(
            "https://app.idagio.com/recordings/1001?trackId=2004",
            ctx);
        CHECK_EQ(idagio_t_str(v, "id"), std::string("2004"));
        CHECK_EQ(idagio_t_str(v, "ext"), std::string("mp3"));
        CHECK(!idagio_t_has(v, "url"));
        CHECK(!idagio_t_has(v, "title"));
        CHECK(!idagio_t_has(v, "artists"));
        CHECK(idagio_t_seen("content/track/2004"));
    }
    // Other error_code does not block; '' title kept, string
    // numbers coerced, '' composer/genre filtered out, '' conductor
    // filtered from artists, protocol-relative url kept.
    {
        auto ctx = idagio_t_ctx();
        Value v = idagio_t_extract(
            "https://app.idagio.com/recordings/1001?trackId=2005",
            ctx);
        CHECK(idagio_t_has(v, "title"));
        CHECK_EQ(idagio_t_str(v, "title"), std::string(""));
        CHECK_EQ(idagio_t_num(v, "timestamp"), 1518076337.0);
        CHECK_EQ(idagio_t_num(v, "duration"), 316.0);
        CHECK(!idagio_t_has(v, "location"));
        CHECK_EQ(idagio_t_arr(v, "artists"), size_t(1));
        CHECK_EQ(idagio_t_elem(v, "artists", 0), std::string("Solo"));
        CHECK(!idagio_t_has(v, "composers"));
        CHECK(!idagio_t_has(v, "genres"));
        CHECK_EQ(idagio_t_str(v, "url"),
                 std::string("//cdn.example.com/track2005.mp3"));
    }
    // Content fetch failure is fatal.
    {
        auto ctx = idagio_t_ctx();
        CHECK_THROWS(idagio_t_extract(
            "https://app.idagio.com/recordings/1001?trackId=2999",
            ctx));
    }
}

static void test_idagio_recording() {
    auto ctx = idagio_t_ctx();
    Value v = idagio_t_extract(
        "https://app.idagio.com/recordings/1001", ctx);
    CHECK_EQ(idagio_t_str(v, "_type"), std::string("playlist"));
    CHECK_EQ(idagio_t_str(v, "id"), std::string("1001"));
    CHECK(!idagio_t_has(v, "display_id"));
    CHECK_EQ(idagio_t_str(v, "title"),
             std::string("Variations on an Original Theme op. 36"));
    CHECK_EQ(idagio_t_num(v, "timestamp"), 1554474370.0);
    CHECK_EQ(idagio_t_num(v, "modified_timestamp"), 1554474370.0);
    // location '' kept; artists have no filter upstream, so the
    // '' conductor name is kept (contrast track artists).
    CHECK(idagio_t_has(v, "location"));
    CHECK_EQ(idagio_t_str(v, "location"), std::string(""));
    CHECK_EQ(idagio_t_arr(v, "artists"), size_t(2));
    CHECK_EQ(idagio_t_elem(v, "artists", 0), std::string(""));
    CHECK_EQ(idagio_t_elem(v, "artists", 1),
             std::string("Royal Liverpool Philharmonic Orchestra"));
    CHECK_EQ(idagio_t_arr(v, "composers"), size_t(1));
    CHECK_EQ(idagio_t_elem(v, "composers", 0),
             std::string("Edward Elgar"));
    CHECK_EQ(idagio_t_arr(v, "genres"), size_t(2));
    // tags: non-strings dropped, '' kept.
    CHECK_EQ(idagio_t_arr(v, "tags"), size_t(2));
    CHECK_EQ(idagio_t_elem(v, "tags", 0), std::string("a"));
    CHECK_EQ(idagio_t_elem(v, "tags", 1), std::string(""));
    // Entries: only tracks with truthy id and recording.id
    // survive (0 / missing / '' / non-object are skipped).
    CHECK_EQ(idagio_t_arr(v, "entries"), size_t(2));
    const Value& e0 = idagio_t_at(v, "entries", 0);
    CHECK_EQ(idagio_t_str(e0, "_type"), std::string("url"));
    CHECK_EQ(idagio_t_str(e0, "ie_key"), std::string("IdagioTrack"));
    CHECK_EQ(idagio_t_str(e0, "id"), std::string("2002"));
    CHECK_EQ(idagio_t_str(e0, "url"),
             std::string("https://app.idagio.com/recordings/1001"
                         "?trackId=2002"));
    const Value& e1 = idagio_t_at(v, "entries", 1);
    CHECK_EQ(idagio_t_str(e1, "id"), std::string("2007"));
    CHECK_EQ(idagio_t_str(e1, "url"),
             std::string("https://app.idagio.com/recordings/1001"
                         "?trackId=2007"));
    CHECK(idagio_t_seen(
        "api.idagio.com/v2.0/metadata/recordings/1001"));

    // Sparse recording: composers is [] (the `all` corner), every
    // other metadata key absent, entries empty.
    auto ctx2 = idagio_t_ctx();
    Value s = idagio_t_extract(
        "https://app.idagio.com/recordings/1002", ctx2);
    CHECK_EQ(idagio_t_str(s, "id"), std::string("1002"));
    CHECK_EQ(idagio_t_arr(s, "entries"), size_t(0));
    CHECK(idagio_t_has(s, "composers"));
    CHECK_EQ(idagio_t_arr(s, "composers"), size_t(0));
    CHECK(!idagio_t_has(s, "title"));
    CHECK(!idagio_t_has(s, "artists"));
    CHECK(!idagio_t_has(s, "genres"));
    CHECK(!idagio_t_has(s, "tags"));
    CHECK(!idagio_t_has(s, "timestamp"));
    CHECK(!idagio_t_has(s, "location"));
}

static void test_idagio_album() {
    auto ctx = idagio_t_ctx();
    Value v = idagio_t_extract(
        "https://app.idagio.com/albums/elgar-test", ctx);
    CHECK_EQ(idagio_t_str(v, "_type"), std::string("playlist"));
    CHECK_EQ(idagio_t_str(v, "display_id"),
             std::string("elgar-test"));
    CHECK_EQ(idagio_t_str(v, "id"),
             std::string("a9f139b8-f70d-4b8a-a9a4-5fe8d35eaf9c"));
    CHECK_EQ(idagio_t_str(v, "title"),
             std::string("Elgar: Enigma Variations"));
    CHECK_EQ(idagio_t_num(v, "timestamp"), 1553817600.0);
    CHECK_EQ(idagio_t_num(v, "modified_timestamp"), 1562589296.0);
    CHECK_EQ(idagio_t_str(v, "thumbnail"),
             std::string("https://img.example.com/albums/"
                         "880040420521/main.jpg"));
    // description '' kept upstream and here.
    CHECK(idagio_t_has(v, "description"));
    CHECK_EQ(idagio_t_str(v, "description"), std::string(""));
    // participants: non-string / missing names dropped, '' kept.
    CHECK_EQ(idagio_t_arr(v, "artists"), size_t(2));
    CHECK_EQ(idagio_t_elem(v, "artists", 0),
             std::string("Vasily Petrenko"));
    CHECK_EQ(idagio_t_elem(v, "artists", 1), std::string(""));
    CHECK_EQ(idagio_t_arr(v, "tags"), size_t(2));
    CHECK_EQ(idagio_t_elem(v, "tags", 0),
             std::string("recommended"));
    CHECK_EQ(idagio_t_arr(v, "entries"), size_t(1));
    CHECK(idagio_t_seen(
        "api.idagio.com/v2.0/metadata/albums/elgar-test"));

    // Sparse album: non-string id/title/description dropped,
    // invalid dates/thumbnail dropped, dict-shaped tracks/tags
    // branch over values.
    auto ctx2 = idagio_t_ctx();
    Value s = idagio_t_extract(
        "https://app.idagio.com/albums/sparse-album", ctx2);
    CHECK_EQ(idagio_t_str(s, "display_id"),
             std::string("sparse-album"));
    CHECK(!idagio_t_has(s, "id"));
    CHECK(!idagio_t_has(s, "title"));
    CHECK(!idagio_t_has(s, "timestamp"));
    CHECK(!idagio_t_has(s, "modified_timestamp"));
    CHECK(!idagio_t_has(s, "thumbnail"));
    CHECK(!idagio_t_has(s, "description"));
    CHECK(!idagio_t_has(s, "artists"));
    CHECK_EQ(idagio_t_arr(s, "tags"), size_t(1));
    CHECK_EQ(idagio_t_elem(s, "tags", 0), std::string("x"));
    CHECK_EQ(idagio_t_arr(s, "entries"), size_t(1));
    CHECK_EQ(idagio_t_str(idagio_t_at(s, "entries", 0), "url"),
             std::string("https://app.idagio.com/recordings/1003"
                         "?trackId=2010"));
}

static void test_idagio_playlist() {
    auto ctx = idagio_t_ctx();
    Value v = idagio_t_extract(
        "https://app.idagio.com/playlists/beethoven-test", ctx);
    CHECK_EQ(idagio_t_str(v, "_type"), std::string("playlist"));
    CHECK_EQ(idagio_t_str(v, "display_id"),
             std::string("beethoven-test"));
    CHECK_EQ(idagio_t_str(v, "id"),
             std::string("31652bec-8c5b-460e-a3f0-cf1f69817f53"));
    CHECK_EQ(idagio_t_str(v, "title"),
             std::string("Beethoven: the most beautiful piano "
                         "music"));
    CHECK_EQ(idagio_t_str(v, "thumbnail"),
             std::string("https://img.example.com/playlists/"
                         "31652bec/main.jpg"));
    CHECK_EQ(idagio_t_str(v, "description"), std::string("desc"));
    CHECK_EQ(idagio_t_arr(v, "creators"), size_t(1));
    CHECK_EQ(idagio_t_elem(v, "creators", 0), std::string("IDAGIO"));
    CHECK_EQ(idagio_t_arr(v, "entries"), size_t(2));
    CHECK(idagio_t_seen("api.idagio.com/v2.0/playlists/"
                        "beethoven-test"));

    // Sparse playlist: creators [] (the `all` corner), no id.
    auto ctx2 = idagio_t_ctx();
    Value s = idagio_t_extract(
        "https://app.idagio.com/playlists/sparse-list", ctx2);
    CHECK_EQ(idagio_t_str(s, "display_id"),
             std::string("sparse-list"));
    CHECK(!idagio_t_has(s, "id"));
    CHECK(idagio_t_has(s, "creators"));
    CHECK_EQ(idagio_t_arr(s, "creators"), size_t(0));
    CHECK_EQ(idagio_t_arr(s, "entries"), size_t(0));

    // Missing 'result' key: Python KeyError -> ExtractorError.
    auto ctx3 = idagio_t_ctx();
    CHECK_THROWS(idagio_t_extract(
        "https://app.idagio.com/playlists/no-result", ctx3));

    // Present-but-null 'result': not an error upstream.
    auto ctx4 = idagio_t_ctx();
    Value n = idagio_t_extract(
        "https://app.idagio.com/playlists/null-result", ctx4);
    CHECK_EQ(idagio_t_str(n, "display_id"),
             std::string("null-result"));
    CHECK_EQ(idagio_t_arr(n, "entries"), size_t(0));
    CHECK_EQ(idagio_t_arr(n, "creators"), size_t(0));
    CHECK(!idagio_t_has(n, "title"));
}

static void test_idagio_personal_playlist() {
    auto ctx = idagio_t_ctx();
    Value v = idagio_t_extract(
        "https://app.idagio.com/playlists/personal/"
        "99dad72e-7b3a-45a4-b216-867c08046ed8",
        ctx);
    CHECK_EQ(idagio_t_str(v, "_type"), std::string("playlist"));
    // Personal playlists key the URL id as 'id', not 'display_id'.
    CHECK_EQ(idagio_t_str(v, "id"),
             std::string("99dad72e-7b3a-45a4-b216-867c08046ed8"));
    CHECK(!idagio_t_has(v, "display_id"));
    CHECK_EQ(idagio_t_str(v, "title"), std::string("Test"));
    CHECK_EQ(idagio_t_str(v, "thumbnail"),
             std::string("https://img.example.com/artists/86371/"
                         "main.jpg"));
    CHECK_EQ(idagio_t_arr(v, "creators"), size_t(1));
    CHECK_EQ(idagio_t_elem(v, "creators", 0),
             std::string("1a6f16a6-4514-4d0c-b481-3a9877835626"));
    CHECK_EQ(idagio_t_num(v, "timestamp"), 1602859138.0);
    CHECK_EQ(idagio_t_num(v, "modified_timestamp"), 1755616667.0);
    CHECK_EQ(idagio_t_arr(v, "entries"), size_t(1));
    CHECK(idagio_t_seen("api.idagio.com/v1.0/personal-playlists/"
                        "99dad72e-7b3a-45a4-b216-867c08046ed8"));

    // Sparse personal playlist: creators [''] (all, no filter),
    // '' thumbnail dropped by url_or_none, null tracks -> no
    // entries.
    auto ctx2 = idagio_t_ctx();
    Value s = idagio_t_extract(
        "https://app.idagio.com/playlists/personal/"
        "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee",
        ctx2);
    CHECK_EQ(idagio_t_arr(s, "creators"), size_t(1));
    CHECK_EQ(idagio_t_elem(s, "creators", 0), std::string(""));
    CHECK(!idagio_t_has(s, "thumbnail"));
    CHECK(!idagio_t_has(s, "title"));
    CHECK(!idagio_t_has(s, "timestamp"));
    CHECK_EQ(idagio_t_arr(s, "entries"), size_t(0));
}

void run_idagio_tests() {
    test_idagio_dispatch();
    test_idagio_track();
    test_idagio_track_geo_and_sparse();
    test_idagio_recording();
    test_idagio_album();
    test_idagio_playlist();
    test_idagio_personal_playlist();
}

int main() {
    run_facebook_tests();
    run_globalplayer_tests();
    run_idagio_tests();
    return test_finish("extractors_group42");
}
