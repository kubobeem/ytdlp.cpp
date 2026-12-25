// Tests for src/extractors_group64.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group64.hpp"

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
        if (has(url, "api.redbull.tv/v3/session"))
            return R(R"({"token":"tok1"})");
        if (has(url, "api.redbull.tv/v3/products/"))
            return R(R"({"title":" RB Title ","subheading":"Sub","long_description":"Desc","duration":60000,"resources":["closed_caption_en_vtt"]})");
        if (has(url, "edge-graphql"))
            return R(R"({"data":{"resource":{"videoEssence":{"attributes":{"assetId":"AP-xyz"}}}}})");
        if (has(url, "redbull.com/v3/api/graphql"))
            return R(R"({"data":{"id":"rrn:content:video:11111111-2222-3333-4444-555555555555:en-INT"}})");
        if (has(url, "mdstrm.com/embed/"))
            return R(R"(<html><head><meta property="og:title" content="MS Title"><meta property="og:description" content="Desc"></head><body><script>window.MDSTRM.OPTIONS = {"src":{"hls":"https://example.com/v.m3u8"},"type":"live","title":"Cfg"}; window.MDSTRMUID = "u1";</script></body></html>)");
        if (has(url, "winsports.co"))
            return R(R"(<html><head><meta property="og:title" content="Win Title | Win Sports"></head><body><script data-drupal-selector="drupal-settings-json">{"settings":{"mediastream_formatter":{"x":{"mediastream_id":"ms123"}}}}</script></body></html>)");
        if (has(url, "sat7plus.org") || has(url, "bahry.com"))
            return R(R"(<script>window.__NUXT__.config={public:{TRANSLATIONS_API_URL:"https://api.example.com"}};</script>)");
        if (has(url, "api.example.com/video/ep1/player"))
            return R(R"({"settings":{"protocols":{"hls":"https://example.com/v.m3u8"}}})");
        if (has(url, "api.example.com/video/ep1"))
            return R(R"({"blocks":[{"slug":"ep1","title":"Faulio Title","description":"Desc","program_title":"Show","season_number":1,"episode":2,"image":"https://example.com/t.jpg","duration":{"total":1800},"age_rating":0}]})");
        if (has(url, "api.example.com/channels"))
            return R(R"([{"url":"ch1","title":"Live Title","description":"Desc","streams":{"hls":"https://example.com/live.m3u8"}}])");
        if (has(url, "le.com/ptv/vplay/123.html"))
            return R(R"(<html><head><meta name="description" content="Desc"></head><body>发布时间&nbsp;2024-01-01 12:00:00 </body></html>)");
        if (has(url, "player-pc.le.com"))
            return R(R"({"msgs":{"playstatus":{"status":1},"playurl":{"domain":["https://cdn.example.com/"],"title":"Le Title","pic":"https://example.com/t.jpg","dispatch":{"720p":["v720","x.mp4"]}}}})");
        if (has(url, "cdn.example.com/v720"))
            return R(R"({"nodelist":[{"location":"https://cdn.example.com/list.m3u8"}]})");
        if (has(url, "cdn.example.com/list.m3u8"))
            return R("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000\nlow.m3u8\n");
        if (has(url, "www.le.com/tv/show1"))
            return R(R"(<html><head><meta name="keywords" content="Show，x"><meta name="description" content="Desc"></head><body><a href="http://www.letv.com/ptv/vplay/111.html">a</a><a href="http://www.letv.com/ptv/vplay/222.html">b</a></body></html>)");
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
        auto info = extract_url("https://www.redbull.com/int-en/tv/video/AP-abc123", ctx);
        CHECK_EQ(strf(info, "title"), "RB Title - Sub");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
         auto info = extract_url("https://www.redbull.com/embed/rrn:content:video:11111111-2222-3333-4444-555555555555:en-INT", ctx);
        CHECK_EQ(strf(info, "id"), "AP-xyz");
    }
    {
         auto info = extract_url("https://www.redbull.com/us-en/tv/video/rrn:content:video:11111111-2222-3333-4444-555555555555", ctx);
        CHECK(has(strf(info, "url"), ":en-US"));
    }
    {
         auto info = extract_url("https://www.redbull.com/int-en/videos/some-slug", ctx);
        CHECK(has(strf(info, "url"), "redbull.com/embed/rrn:content:"));
    }
    {
         auto info = extract_url("https://mdstrm.com/embed/abc123", ctx);
        CHECK_EQ(strf(info, "title"), "MS Title");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
         auto info = extract_url("https://www.winsports.co/videos/foo-bar", ctx);
        CHECK(has(strf(info, "url"), "mdstrm.com/embed/ms123"));
    }
    {
         auto info = extract_url("https://sat7plus.org/en/episode/ep1", ctx);
        CHECK_EQ(strf(info, "title"), "Faulio Title");
        CHECK_EQ(strf(info, "id"), "api.example.com_ep1");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
         auto info = extract_url("https://bahry.com/live/ch1", ctx);
        CHECK_EQ(strf(info, "title"), "Live Title");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
         auto info = extract_url("https://www.le.com/ptv/vplay/123.html", ctx);
        CHECK_EQ(strf(info, "title"), "Le Title");
        CHECK_EQ(arr_size(info, "formats"), 1);
    }
    {
         auto info = extract_url("https://www.le.com/tv/show1", ctx);
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group64");
}
