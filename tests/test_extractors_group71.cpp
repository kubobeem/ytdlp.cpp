// Tests for src/extractors_group71.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group71.hpp"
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
        for (auto& kv : req.query) url += "?" + kv.first + "=" + kv.second;
        auto R = [&](const std::string& body) { return FetchResult{body, url}; };
        if (has(url, "api3.fox.com"))
            return R(R"({"name":"Fox Title","url":"https://example.com/release","description":"Desc","durationInSeconds":102,"datePublished":"2017-09-01T00:00:00Z","contentRating":"TV-14","seriesName":"Gotham","seasonNumber":1,"episodeNumber":2,"images":{"still":{"raw":"https://example.com/t.jpg"}},"documentReleases":[{"url":"https://example.com/en.scc","format":"SCC"}]})");
        if (has(url, "example.com/release"))
            return R(R"({"playURL":"https://example.com/fox.m3u8"})");
        if (has(url, "sr-mediathek.de"))
            return R(R"(<html><head><meta property="og:description" content="SR Desc"><meta property="og:image" content="https://example.com/t.jpg"></head><body><div id="player141317" data-mediacollection-ardplayer="//example.com/player.json"></div><div class="article__content"><p>01.02.2024 00:29:48 text</p></div><div class="ardplayer-title">SR Title</div><div class="teaser__image__caption__text teaser__image__caption__text--subheadline">SR Fernsehen | x</div><div class="teaser__image__caption__text teaser__image__caption__text--headline">Series</div><a class="teaser__link" href="https://www.sr-mediathek.de/index.php?sen=DWIH">x</a></body></html>)");
        if (has(url, "example.com/player.json"))
            return R(R"({"url":"https://example.com/sr.mp4"})");
        if (has(url, "video_id/2181385"))
            return R(R"({"video":[{"title":{"title_long":"HRT Title","summary_long":"<p>Desc</p>"},"video_assets":{"movie":[{"url":"https://example.com/hrt.m3u8?token={TOKEN}","duration":2922}]},"views":10,"user_rating":4,"parental_control":{"rating":"12"}}]})");
        if (has(url, "category_id/212"))
            return R(R"({"videos":[{"id":111},{"id":222}]})");
        if (has(url, "thisvid.com/videos/abc-def"))
            return R(R"(<html><head><title>Video: TV Title - ThisVid.com</title></head><body><span>Added by: </span><a class="author" href="https://thisvid.com/members/150629/jeans">jeans</a></body></html>)");
        if (has(url, "thisvid.com/members/2140501"))
            return R(R"(<html><head><meta property="og:title" content="Member | ThisVid.com"></head><body><a href="https://thisvid.com/videos/one-1/">a</a><a href="https://thisvid.com/videos/two-2/">b</a></body></html>)");
        if (has(url, "thisvid.com/playlist/6615"))
            return R(R"(<html><head><meta property="og:title" content="PL | ThisVid.com"></head><body><a href="https://thisvid.com/playlist/6615/video/big-1/">a</a></body></html>)");
        if (has(url, "api.idagio.com/v2.0/metadata/tracks/"))
            return R(R"({"result":{"piece":{"title":"Theme","workpart":{"work":{"composer":{"name":"Elgar"},"genre":{"title":"Orchestral"},"subgenre":{"title":"Other"}}}},"recording":{"created_at":1554474370000,"location":"Liverpool","conductor":{"name":"Petrenko"},"ensembles":[{"name":"RLPO"}]},"duration":82}})");
        if (has(url, "api.idagio.com/v1.8/content/track/"))
            return R(R"({"url":"https://example.com/track.mp3"})");
        if (has(url, "api.idagio.com/v2.0/metadata/recordings/"))
            return R(R"({"result":{"work":{"title":"Enigma","composer":{"name":"Elgar"},"genre":{"title":"Orchestral"}},"created_at":1554474370000,"conductor":{"name":"Petrenko"},"tracks":[{"id":1,"recording":{"id":10}},{"id":2,"recording":{"id":10}}]}})");
        if (has(url, "api.idagio.com/v2.0/metadata/albums/"))
            return R(R"({"result":{"id":"album-uuid","title":"Album","publishDate":"2019-03-29","imageUrl":"https://example.com/a.jpg","description":"Desc","participants":[{"name":"Petrenko"}],"tracks":[{"id":1,"recording":{"id":10}}]}})");
        if (has(url, "api.idagio.com/v1.0/personal-playlists/"))
            return R(R"({"result":{"title":"Personal","image_url":"https://example.com/p.jpg","user_id":"user1","created_at":1602859138000,"tracks":[{"id":1,"recording":{"id":10}}]}})");
        if (has(url, "api.idagio.com/v2.0/playlists/"))
            return R(R"({"result":{"id":"pl-uuid","title":"Playlist","imageUrl":"https://example.com/pl.jpg","description":"Desc","curator":{"name":"IDAGIO"},"tracks":[{"id":1,"recording":{"id":10}}]}})");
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
        auto info = extract_url("https://www.fox.com/watch/4b765a60490325103ea69888fb2bd4e8/", ctx);
        CHECK_EQ(strf(info, "title"), "Fox Title");
        CHECK_EQ(strf(info, "series"), "Gotham");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://www.nationalgeographic.com/tv/watch/6a875e6e734b479beda26438c9f21138/", ctx);
        CHECK_EQ(strf(info, "title"), "Fox Title");
    }
    {
        auto info = extract_url("https://www.sr-mediathek.de/index.php?seite=7&id=141317", ctx);
        CHECK_EQ(strf(info, "title"), "SR Title");
        CHECK_EQ(strf(info, "channel"), "SR Fernsehen");
        CHECK_EQ(strf(info, "series_id"), "DWIH");
        CHECK_EQ(arr_size(info, "formats"), 1);
    }
    {
        auto info = extract_url("https://hrti.hrt.hr/#/video/show/2181385/slug", ctx);
        CHECK_EQ(strf(info, "title"), "HRT Title");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://hrti.hrt.hr/#/video/list/category/212/ekumena", ctx);
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url("https://thisvid.com/videos/abc-def/", ctx);
        CHECK_EQ(strf(info, "title"), "TV Title");
        CHECK_EQ(strf(info, "uploader_id"), "150629");
    }
    {
        auto info = extract_url("https://thisvid.com/members/2140501/", ctx);
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url("https://thisvid.com/playlist/6615/video/big-1/", ctx);
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://app.idagio.com/recordings/30576934?trackId=30576943", ctx);
        CHECK_EQ(strf(info, "title"), "Theme");
        CHECK_EQ(arr_size(info, "artists"), 2);
        CHECK_EQ(arr_size(info, "composers"), 1);
    }
    {
        auto info = extract_url("https://app.idagio.com/recordings/30576934", ctx);
        CHECK_EQ(strf(info, "title"), "Enigma");
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url("https://app.idagio.com/albums/elgar-enigma", ctx);
        CHECK_EQ(strf(info, "id"), "album-uuid");
        CHECK_EQ(strf(info, "display_id"), "elgar-enigma");
    }
    {
        auto info = extract_url("https://app.idagio.com/playlists/personal/99dad72e-7b3a-45a4-b216-867c08046ed8", ctx);
        CHECK_EQ(strf(info, "title"), "Personal");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://app.idagio.com/playlists/beethoven", ctx);
        CHECK_EQ(strf(info, "id"), "pl-uuid");
        CHECK_EQ(arr_size(info, "creators"), 1);
    }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group71");
}
