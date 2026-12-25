// Tests for src/extractors_group63.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group63.hpp"

#include <string>

#include "test_common.hpp"

using namespace ytdlp;

static bool has(const std::string& s, const std::string& p) {
    return s.find(p) != std::string::npos;
}
static std::string strf(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_string() ? f->as_string() : std::string("<null>");
}
static int arr_size(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_array() ? static_cast<int>(f->as_array().size()) : -1;
}

static ExtractContext ctx_for() {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        auto R = [&](const std::string& body) { return FetchResult{body, url}; };
        if (has(url, "tbs.com"))
            return R(R"(<script data-drupal-selector="drupal-settings-json">{"turner_playlist":[{"url":"/movies/foo","mediaID":"m123","title":"TBS Title","descriptionNoTags":"Desc","duration":3600,"created":1700000000,"season":1,"episode":2,"images":{"i1":{"url":"https://example.com/640x360.jpg","type":"video"}}}],"ngtv_token_url":"https://example.com/tok?appId=app1"}</script>)");
        if (has(url, "medium.ngtv.io"))
            return R(R"({"media":{"desktop":{"unprotected":{"unencrypted":{"url":"https://example.com/v.m3u8"}}}}})");
        if (has(url, "adultswim.com/api/search"))
            return R(R"({"data":{"getShowBySlug":{"title":"Show","getVideoBySlug":{"_id":"v1","auth":false,"description":"Desc","duration":600,"episodeNumber":3,"launchDate":"2024-01-01T00:00:00Z","mediaID":"","seasonNumber":1,"poster":"https://example.com/t.jpg","title":"Ep","tvRating":"TV-MA"}}}})");
        if (has(url, "adultswim.com/api/shows"))
            return R(R"({"data":{"video":{"stream":{"assets":[{"url":"https://example.com/v.m3u8","mime_type":"application/x-mpegURL"},{"url":"https://example.com/en.vtt"}]}}}})");
        if (has(url, "telecinco.es"))
            return R(R"(<astro-island props="{&quot;editorialType&quot;:[0,&quot;VID&quot;],&quot;leadParagraph&quot;:[0,&quot;Lead&quot;],&quot;content&quot;:[0,{&quot;dataMediaId&quot;:[0,&quot;vid1&quot;],&quot;dataConfig&quot;:[0,&quot;https://example.com/config.json&quot;],&quot;dataDuration&quot;:[0,120]}]}"></astro-island>)");
        if (has(url, "example.com/config.json"))
            return R(R"({"services":{"caronte":"https://example.com/caronte.json","gbx":"https://example.com/gbx.json"},"info":{"title":"Tele Title"},"poster":{"imageUrl":"https://example.com/t.jpg"}})");
        if (has(url, "caronte.json"))
            return R(R"({"dls":[{"stream":"https://example.com/v.m3u8"}],"cerbero":"https://example.com/cerbero.json","bbx":"b"})");
        if (has(url, "gbx.json")) return R(R"({"gbx":"g"})");
        if (has(url, "cerbero.json"))
            return R(R"({"tokens":{"1":{"cdn":"token=abc"}}})");
        if (has(url, "tennistv.com/videos"))
            return R(R"(<html><head><title>Tennis Title</title></head><body data-entry-id="e1"><span itemprop="description" content="Desc"><span itemprop="uploadDate" content="2024-01-01"></body></html>)");
        if (has(url, "atppayments"))
            return R(R"({"KSession":"ks1"})");
        if (has(url, "web-api.locipo.jp/creatives/"))
            return R(R"({"media_id":"lm1","name":"Locipo Title","description":"Desc","publication_started_at":"2024-01-01T00:00:00+09:00","keyword":"a, b","company":{"name":"CBC"},"series":{"name":"Series","id":7}})");
        if (has(url, "web-api.locipo.jp/series/503/creatives"))
            return R(R"({"total":2,"items":[{"id":"11111111-2222-3333-4444-555555555555","series":{"name":"PL","description":"D"}},{"id":"aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee"}]})");
        if (has(url, "locipo.jp/creative/"))
            return R(R"(<script>window.__NUXT__.config = {streaks:{apiKey:"key1"}};</script>)");
        if (has(url, "playback.api.streaks.jp"))
            return R(R"({"id":"lm1","type":"file","name":"Streaks","sources":[{"src":"https://example.com/v.m3u8","type":"application/x-mpegURL"}]})");
        if (has(url, "api2.shahid.net/proxy/v2/playout"))
            return R(R"({"playout":{"url":"https://example.com/v.m3u8?aws.manifestfilter=x&y=1"}})");
        if (has(url, "api.shahid.net"))
            return R(R"({"data":{"episode":{"title":"Shahid Title","description":"Desc","thumbnailUrl":"https://example.com/t.jpg","duration":1800,"referenceDate":"2024-01-01T00:00:00Z","genres":[{"name":"Drama"}],"showTitle":"Show","seasonNumber":1,"seasonId":9,"number":2}}})");
        if (has(url, "api2.shahid.net/proxy/v2/playableAsset"))
            return R(R"({"productModel":{"playlist":{"id":"pl1","count":1},"show":{"title":"Show","description":"Desc"}}})");
        if (has(url, "api2.shahid.net/proxy/v2/product/playlist"))
            return R(R"({"productList":{"products":[{"productUrl":{"url":"https://shahid.mbc.net/en/series/x/episode-1"},"id":1,"title":"Ep1"}]}})");
        if (has(url, "amazon.com/dp/"))
            return R(R"(<script>var obj = jQuery.parseJSON('{"title":"Store","videos":[{"isVideo":true,"url":"https://example.com/v.mp4","marketPlaceID":"m1","title":"V","thumbUrl":"https://example.com/t.jpg","durationSeconds":60,"videoHeight":720,"videoWidth":1280}]}');</script>)");
        if (has(url, "amazon.com/gp/customer-reviews/"))
            return R(R"(<html><head><title>Review</title></head><body><span data-hook="review-title">Great</span><div data-hook="review-body"><span data-video-url="https://example.com/v.m3u8" data-thumbnail-url="https://example.com/t.jpg"></span><span class="cr-original-review-content">Nice video</span></div><span class="a-profile-name">User</span><span data-hook="review-star-rating">5.0 out of 5</span></body></html>)");
        if (has(url, "snidigital.com"))
            return R(R"({"results":[{"mcpId":"mcp1"}]})");
        if (has(url, ".m3u8"))
            return R("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\nlow.m3u8\n");
        return std::nullopt;
    };
    return make_context(fetch);
}

int main() {
    auto ctx = ctx_for();
    try {
    {
        auto info = extract_url("https://www.tbs.com/movies/foo", ctx);
        CHECK_EQ(strf(info, "id"), "m123");
        CHECK_EQ(strf(info, "title"), "TBS Title");
        CHECK(arr_size(info, "formats") >= 1);
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
    }
    {
        auto info = extract_url("https://www.adultswim.com/videos/show/ep", ctx);
        CHECK_EQ(strf(info, "id"), "v1");
        CHECK_EQ(strf(info, "title"), "Show - Ep");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://www.telecinco.es/programa/video.html", ctx);
        CHECK_EQ(strf(info, "id"), "vid1");
        CHECK_EQ(strf(info, "title"), "Tele Title");
        CHECK_EQ(strf(info, "description"), "Lead");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://www.tennistv.com/videos/2650480", ctx);
        CHECK_EQ(strf(info, "id"), "2650480");
        CHECK_EQ(strf(info, "description"), "Desc");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url(
            "https://locipo.jp/creative/11111111-2222-3333-4444-555555555555",
            ctx);
        CHECK_EQ(strf(info, "title"), "Locipo Title");
        CHECK_EQ(strf(info, "uploader"), "CBC");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://locipo.jp/series/503", ctx);
        CHECK_EQ(strf(info, "title"), "PL");
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url(
            "https://shahid.mbc.net/en/series/show/episode-123", ctx);
        CHECK_EQ(strf(info, "title"), "Shahid Title");
        CHECK_EQ(arr_size(info, "categories"), 1);
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url(
            "https://shahid.mbc.net/en/series/show/series-456", ctx);
        CHECK_EQ(strf(info, "title"), "Show");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://www.amazon.com/dp/B012345678", ctx);
        CHECK_EQ(strf(info, "title"), "Store");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url(
            "https://www.amazon.com/gp/customer-reviews/R123", ctx);
        CHECK_EQ(strf(info, "title"), "Great");
        CHECK_EQ(strf(info, "uploader"), "User");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url(
            "http://watch.geniuskitchen.com/player/3787617/foo/", ctx);
        CHECK(has(strf(info, "url"), "anvato:"));
        CHECK(has(strf(info, "url"), "mcp1"));
    }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group63");
}
