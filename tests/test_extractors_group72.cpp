// Tests for src/extractors_group72.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group72.hpp"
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
static std::string nextjs(const std::string& props) {
    return "<html><body><script id=\"__NEXT_DATA__\" type=\"application/json\">{\"props\":{\"pageProps\":" +
           props + "}}</script></body></html>";
}
static ExtractContext ctx_for() {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        for (auto& kv : req.query) url += "?" + kv.first + "=" + kv.second;
        auto R = [&](const std::string& body) { return FetchResult{body, url}; };
        if (has(url, "tube.tugraz.at/search/episode.json") && has(url, "sid="))
            return R(R"({"search-results":{"result":[{"id":"ee17ce5d-34e2-48b7-a76a-fed148614e11","mediapackage":{"title":"Ep1","seriestitle":"Series","series":"sid1","duration":100,"creators":{"creator":"Neuhold R"},"media":{"track":[{"type":"presentation","transport":"https","tags":{"url":"https://example.com/ep1.mp4"},"video":{"resolution":"1280x720","bitrate":1000000}}]}}}]}})");
        if (has(url, "tube.tugraz.at/search/episode.json"))
            return R(R"({"search-results":{"result":{"id":"ee17ce5d-34e2-48b7-a76a-fed148614e11","mediapackage":{"title":"Ep1","seriestitle":"Series","series":"sid1","duration":100,"creators":{"creator":["A","B"]},"media":{"track":[{"type":"presentation","transport":"https","tags":{"url":"https://example.com/ep1.mp4"}}]}}}}})");
        if (has(url, "tube.tugraz.at/series/series.json"))
            return R(R"({"catalogs":[{"http://purl.org/dc/terms/":{"title":[{"value":"Series Title"}]}}]})");
        if (has(url, "omny.fm/shows/sleep-hub/cannabinoids"))
            return R(nextjs(R"({"clip":{"Title":"Omny Title","Description":"Desc","DurationSeconds":1840.5,"Episode":48,"AudioUrl":"https://example.com/a.mp3","PublishedUtc":"2019-11-17T00:00:00Z","Tags":["sleep"],"Chapters":[{"Name":"Intro","Position":"0"}],"Program":{"Name":"Sleep Talk","Categories":["Health"]}}})"));
        if (has(url, "omny.fm/shows/sleep-hub/playlists/sleep-talk"))
            return R(nextjs(R"({"playlist":{"Title":"PL Title","Description":"Desc","ArtworkUrl":"https://example.com/t.jpg?x=1","EmbedUrl":"https://omny.fm/shows/sleep-hub/playlists/sleep-talk/embed"}})"));
        if (has(url, "api.omny.fm/programs/sleep-hub/playlists/sleep-talk/clips"))
            return R(R"({"Clips":[{"Slug":"ep1","Id":"c1"}],"NextClipsAvailable":false})");
        if (has(url, "omny.fm/shows/the-origin"))
            return R(nextjs(R"({"program":{"OrganizationId":"org1","Id":"prog1","Name":"Show Title","Description":"Desc"}})"));
        if (has(url, "api.omny.fm/orgs/org1/programs/prog1/clips") && has(url, "cursor=0"))
            return R(R"({"Clips":[{"Slug":"ep1"}]})");
        if (has(url, "api.omny.fm/orgs/"))
            return R(R"({"Clips":[]})");
        if (has(url, "wykop.pl/api/v3/auth"))
            return R(R"({"data":{"token":"tok"}})");
        if (has(url, "wykop.pl/api/v3/links/6912923"))
            return R(R"({"data":{"title":"Dig Title","description":"Desc","slug":"dig-slug","author":{"username":"starnak"},"created_at":"2022-11-22 10:00:00","published_at":"2022-11-23 10:00:00","media":{"embed":{"url":"https://example.com/v","thumbnail":"https://example.com/t.jpg"}},"votes":{"up":5,"down":1},"comments":{"count":3},"tags":["a"]}})");
        if (has(url, "wykop.pl/api/v3/links/6992589/comments/114"))
            return R(R"({"data":{"content":"comment text","slug":"c-slug","author":{"username":"Bartholomew"},"created_at":"2023-01-24 10:00:00","media":{"embed":{"url":"https://example.com/v"}}}})");
        if (has(url, "wykop.pl/api/v3/entries/68893343"))
            return R(R"({"data":{"content":"post text","slug":"p-slug","author":{"username":"Pawel"},"created_at":"2022-11-19 10:00:00","media":{"embed":{"url":"https://example.com/v"}}}})");
        if (has(url, "wykop.pl/api/v3/entries/70084873/comments/249"))
            return R(R"({"data":{"content":"pc text","slug":"pc-slug","author":{"username":"tpap"},"created_at":"2023-02-01 10:00:00","media":{"embed":{"url":"https://example.com/v"}}}})");
        return std::nullopt;
    };
    return make_context(fetch);
}
int main() {
    auto ctx = ctx_for();
    try {
    {
        auto info = extract_url("https://tube.tugraz.at/paella/ui/watch.html?id=ee17ce5d-34e2-48b7-a76a-fed148614e11", ctx);
        CHECK_EQ(strf(info, "title"), "Ep1");
        CHECK_EQ(strf(info, "creator"), "A, B");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://tube.tugraz.at/paella/ui/browse.html?series=0e6351b7-c372-491e-8a49-2c9b7e21c5a6", ctx);
        CHECK_EQ(strf(info, "title"), "Series Title");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://omny.fm/shows/sleep-hub/cannabinoids-and-sleep", ctx);
        CHECK_EQ(strf(info, "title"), "Omny Title");
        CHECK_EQ(strf(info, "uploader"), "Sleep Talk");
        CHECK_EQ(arr_size(info, "chapters"), 1);
    }
    {
        auto info = extract_url("https://omny.fm/shows/sleep-hub/playlists/sleep-talk", ctx);
        CHECK_EQ(strf(info, "title"), "PL Title");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://omny.fm/shows/the-origin-of-things", ctx);
        CHECK_EQ(strf(info, "title"), "Show Title");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://wykop.pl/link/6912923/dig-slug", ctx);
        CHECK_EQ(strf(info, "title"), "Dig Title");
        CHECK_EQ(strf(info, "uploader"), "starnak");
    }
    {
        auto info = extract_url("https://wykop.pl/link/6992589/slug/komentarz/114", ctx);
        CHECK_EQ(strf(info, "title"), "Bartholomew - comment text");
    }
    {
        auto info = extract_url("https://wykop.pl/wpis/68893343/p-slug", ctx);
        CHECK_EQ(strf(info, "title"), "Pawel - post text");
    }
    {
        auto info = extract_url("https://wykop.pl/wpis/70084873/pc-slug#249", ctx);
        CHECK_EQ(strf(info, "title"), "tpap - pc text");
    }
    {
        // Upstream playlists guard + terminator lookaheads.
        std::vector<std::shared_ptr<InfoExtractor>> ies;
        register_group72_extractors(ies);
        auto suitable = [&](const char* key, const std::string& url) {
            for (const auto& ie : ies)
                if (ie->ie_key() == key) return ie->suitable(url);
            return false;
        };
        CHECK(suitable("Omnyfm", "https://omny.fm/shows/u/ep1"));
        CHECK(suitable("Omnyfm", "https://omny.fm/shows/u/playlists-foo"));
        CHECK(!suitable("Omnyfm", "https://omny.fm/shows/u/playlists"));
        CHECK(!suitable("Omnyfm",
                        "https://omny.fm/shows/u/playlists/pl1"));
        CHECK(!suitable("Omnyfm", "https://omny.fm/shows/u/ep1/extra"));
        CHECK(suitable("OmnyfmPlaylist",
                       "https://omny.fm/shows/u/playlists/pl1"));
        CHECK(suitable("OmnyfmPlaylist",
                       "https://omny.fm/shows/u/playlists"));
        CHECK(!suitable("OmnyfmPlaylist",
                        "https://omny.fm/shows/u/playlists/pl1/extra"));
        CHECK(!suitable("OmnyfmPlaylist",
                        "https://omny.fm/shows/u/playlistsXYZ"));
    }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group72");
}
