// Tests for GenericIE (group44). No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group44.hpp"
#include <cstdio>
#include <string>
#include "test_common.hpp"
using namespace ytdlp;
static bool sw(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }
static bool has(const std::string& s, const std::string& p) { return s.find(p) != std::string::npos; }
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
        auto R = [&](const char* body) { return FetchResult{body, url}; };
        if (has(url, ".m3u8")) return R("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\nlow.m3u8\n");
        if (sw(url, "https://example.com/trailer.mp4")) return R("binary");
        if (sw(url, "https://example.com/redirect"))
            return FetchResult{"", "https://example.com/final"};
        if (sw(url, "https://example.com/page"))
            return R(R"(<html><head><title>Page Title</title><meta property="og:description" content="Page desc"><meta property="og:image" content="https://cdn.example.com/og.jpg"></head><body><iframe src="https://www.youtube.com/embed/abc123XYZ_-"></iframe></body></html>)");
        if (sw(url, "https://example.com/multi"))
            return R(R"(<html><head><title>Multi</title></head><body><iframe src="https://player.example.com/a"></iframe><iframe src="https://player.example.com/b"></iframe></body></html>)");
        if (sw(url, "https://example.com/feed"))
            return R(R"(<?xml version="1.0"?><rss><channel><title>Feed Title</title><item><title>Item A</title><link>https://example.com/a.mp4</link><description>Desc A</description></item><item><title>Item B</title><link>https://example.com/b.mp4</link></item></channel></rss>)");
        if (sw(url, "https://example.com/empty"))
            return R(R"(<html><head><title>Empty</title></head><body>nothing</body></html>)");
        if (sw(url, "https://example.com/html5"))
            return R(R"(<html><head><title>HTML5 Page</title></head><body><video src="https://cdn.example.com/v.mp4"></video></body></html>)");
        return std::nullopt;
    };
    return make_context(fetch);
}
int main() {
    auto ctx = ctx_for();
    {
        auto info = extract_url("//example.com/video", ctx);
        CHECK_EQ(strf(info, "url"), "https://example.com/video");
    }
    {
        auto info = extract_url("example.com/watch", ctx);
        CHECK_EQ(strf(info, "url"), "https://example.com/watch");
    }
    CHECK_THROWS(extract_url("not a url", ctx));
    {
        auto info = extract_url("https://example.com/trailer.mp4", ctx);
        CHECK_EQ(strf(info, "id"), "trailer");
        CHECK(info.find("direct")->as_bool());
        CHECK_EQ(arr_size(info, "formats"), 1);
    }
    {
        auto info = extract_url("https://example.com/stream/master.m3u8", ctx);
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://example.com/redirect", ctx);
        CHECK_EQ(strf(info, "url"), "https://example.com/final");
    }
    {
        auto info = extract_url("https://example.com/page", ctx);
        CHECK(has(strf(info, "url"), "youtube.com/embed/abc123XYZ_-"));
        CHECK_EQ(strf(info, "description"), "Page desc");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/og.jpg");
    }
    {
        auto info = extract_url("https://example.com/multi", ctx);
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url("https://example.com/feed", ctx);
        CHECK_EQ(strf(info, "title"), "Feed Title");
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url("https://example.com/html5", ctx);
        CHECK(arr_size(info, "formats") >= 1);
    }
    CHECK_THROWS(extract_url("https://example.com/empty", ctx));
    return test_finish("extractors_group44");
}
