// Tests for extractors_group34 (NRK + Rai). Canned fixtures only;
// no real site is contacted.
#include "extractors_group34.hpp"

#include <cmath>
#include <string>
#include <vector>

#include "extractor_base.hpp"
#include "test_common.hpp"
#include "utils_errors.hpp"
#include "utils_url.hpp"

using namespace ytdlp;

// ---- nrk test fragment for tests/test_extractors_group34.cpp ----
// Paste the fixtures + test_nrk() into the group34 test file and call
// test_nrk() from main(). Assumes test_common.hpp CHECK / CHECK_EQ /
// CHECK_NEAR / CHECK_THROWS, `using namespace ytdlp;`, and that the
// NRK extractors are registered in the order proposed at the bottom
// of group34_draft_nrk.cpp (NRK, NRKTV, NRKSkole, NRKPlaylist,
// NRKRadioPodkast, NRKTVDirekte, NRKTVEpisode, NRKTVEpisodes,
// NRKTVSeason, NRKTVSeries) so extract_url / find_extractor dispatch
// to them; several checks below pin that load-bearing order.
// Fixtures are the same canned JSON/pages as
// group34_draft_nrk_oracle.py; expected values are from that oracle.
// The fetcher serves everything from memory; no real site is
// contacted. Unknown URLs return nullopt, so a missing fixture fails
// loudly instead of silently passing. All names are nrk_-prefixed.
//
// Fixture URLs the fetcher expects (substring-matched, query appended):
//   https://psapi.nrk.no/playback/{manifest,metadata}/program/MDDP12000117
//   https://psapi.nrk.no/programs/MDDP12000117
//   https://psapi.nrk.no/playback/{manifest,metadata}/150533
//       (the /program/150533 variants deliberately 404 -> fallback)
//   https://psapi.nrk.no/playback/manifest/program/{GEO123,GEO456,EXP123}
//   https://cdn.example.com/{master,only}.m3u8,
//       https://foo.akamaihd.net/i/clip/master.m3u8 (f4m twin 404s),
//       https://nrk-od-00.akamaized.net/no/od/clip2.m3u8
//       (nrk-od-no.telenorcdn.net original deliberately 404s)
//   https://psapi.nrk.no/tv/catalog/series/backstage/seasons/1[?page=2]
//   https://psapi.nrk.no/radio/catalog/podcast/hele_historien/seasons/diagnose-kverulant
//   https://psapi.nrk.no/tv/catalog/series/backstage?embeddedInstalmentsPageSize=50
//   https://psapi.nrk.no/radio/catalog/series/dickie-dick-dickens?pageSize=50
//   https://tv.nrk.no/serie/{hellums-kro/sesong/1/episode/2 (redirects),
//       backstage/sesong/1/episode/8, x/sesong/1/episode/1} (pageData)
//   https://www.nrk.no/troms/gjenopplev-1.12270763 (og + rich items)
//   https://tv.nrk.no/program/episodes/nytt-paa-nytt/69031
//   https://nrkno-skole-prod.kube.nrk.no/skole/api/media/14099

static bool nrk_t_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string nrk_t_str(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double nrk_t_num(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t nrk_t_arr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& nrk_t_at(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Request log for header/query assertions (reset by nrk_ctx()).
static std::vector<std::string> nrk_seen_urls;
static bool nrk_seen_accept = false;

static const char* kNrkMasterM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=4000000,RESOLUTION=1920x1080\n"
    "v1080.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n"
    "v720.m3u8\n";
static const char* kNrkSingleM3u8 =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360\n"
    "v360.m3u8\n";

static ExtractContext nrk_ctx() {
    nrk_seen_urls.clear();
    nrk_seen_accept = false;
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k + "=" + v;
        nrk_seen_urls.push_back(u);
        auto hdr = req.headers.find("Accept");
        if (hdr != req.headers.end() &&
            nrk_t_contains(hdr->second, "version=9"))
            nrk_seen_accept = true;
        auto mk = [&](const char* c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) { return nrk_t_contains(u, sub); };

        // --- NRKIE series episode MDDP12000117 ---
        if (has("playback/manifest/program/MDDP12000117"))
            return mk(R"J({"id":"MDDP12000117","playability":"playable","availability":{"onDemand":{"from":"2017-06-27T12:30:22+02:00"}},"playable":{"duration":2223.44,"assets":[{"format":"hls","encrypted":true,"url":"https://cdn.example.com/secret.m3u8"},{"format":"HLS","url":"https://cdn.example.com/master.m3u8?bw_high=8000&adap=large"},{"format":"mp3","url":"https://cdn.example.com/audio.mp3"},"junk",{"format":"hls","url":""},{"url":"https://cdn.example.com/only.m3u8"}],"subtitles":[{"language":"nb","type":"nor","webVtt":"https://cdn.example.com/nb-nor.vtt"},{"language":"nb","type":"ttv","webVtt":"https://cdn.example.com/nb-ttv.vtt"},{"webVtt":"https://cdn.example.com/default.vtt"},{"language":"nn"}]}})J");
        if (has("playback/metadata/program/MDDP12000117"))
            return mk(R"J({"duration":"37:03","preplay":{"titles":{"title":"Alarm Trolltunga","subtitle":"Trolltunga subtitle"},"description":"Sesong 2\r\nLine2","poster":{"images":[{"url":"https://gfx.nrk.no/poster.jpg","pixelWidth":1280,"pixelHeight":720},{"url":"https://gfx.nrk.no/poster2.jpg"},{"url":""}]}},"legalAge":{"body":{"rating":{"code":"6"}}},"_links":{"series":{"name":"series"}}})J");
        if (has("psapi.nrk.no/programs/MDDP12000117"))
            return mk(R"J({"seriesTitle":"Alarm","seasonId":"126936","episodeTitle":"3. Trolltunga"})J");
        // --- NRKIE clip 150533: /program/ path 404s, plain path works ---
        if (has("playback/manifest/150533"))
            return mk(R"J({"playability":"playable","availability":{"onDemand":{"from":"2014-03-25T00:00:00+01:00"}},"playable":{"duration":"4:22","assets":[{"format":"hls","url":"https://foo.akamaihd.net/i/clip/master.m3u8?adap=small"},{"format":"hls","url":"https://nrk-od-no.telenorcdn.net/od/clip2.m3u8"}]}})J");
        if (has("playback/metadata/150533"))
            return mk(R"J({"preplay":{"titles":{"title":"Dompap og andre fugler i Piip-Show"},"description":"Clip description","poster":{"images":[{"url":"https://gfx.nrk.no/clip.jpg","pixelWidth":640,"pixelHeight":360}]}},"legalAge":{"body":{"rating":{"code":"A"}}}})J");
        // --- NRKIE nonPlayable ---
        if (has("playback/manifest/program/GEO123"))
            return mk(R"J({"playability":"nonPlayable","nonPlayable":{"messageType":"ProgramIsGeoBlocked"}})J");
        if (has("playback/manifest/program/GEO456"))
            return mk(R"J({"playability":"nonPlayable","nonPlayable":{"messageType":"SomethingElse","usageRights":{"isGeoBlocked":true}}})J");
        if (has("playback/manifest/program/EXP123"))
            return mk(R"J({"playability":"nonPlayable","nonPlayable":{"messageType":"ProgramRightsHasExpired"}})J");
        // --- manifests (telenor original + akamai f4m twin 404) ---
        if (has("cdn.example.com/master.m3u8")) return mk(kNrkMasterM3u8);
        if (has("cdn.example.com/only.m3u8")) return mk(kNrkSingleM3u8);
        if (has("akamaihd.net/i/clip/master.m3u8"))
            return mk(kNrkSingleM3u8);
        if (has("nrk-od-00.akamaized.net/no/od/clip2.m3u8"))
            return mk(kNrkSingleM3u8);
        // --- season / series catalog ---
        if (has("tv/catalog/series/backstage/seasons/1?page=2"))
            return mk(R"J({"_embedded":{"episodes":[{"prfId":"MSUI14000316"}]}})J");
        if (has("tv/catalog/series/backstage/seasons/1"))
            return mk(R"J({"titles":{"title":"Sesong 1"},"_embedded":{"episodes":{"_embedded":{"episodes":[{"prfId":"MSUI14000116"},{"episodeId":"MSUI14000216"},{"prfId":""},{}]},"_links":{"next":{"href":"tv/catalog/series/backstage/seasons/1?page=2"}}}}})J");
        if (has("radio/catalog/podcast/hele_historien/seasons/diagnose-kverulant"))
            return mk(R"J({"titles":{"title":"Diagnose kverulant"},"_embedded":{"instalments":[{"prfId":"l_11111111-2222-3333-4444-555555555555"}]}})J");
        if (has("tv/catalog/series/backstage"))
            return mk(R"J({"titles":{"title":"Backstage","subtitle":"Backstage sub"},"_links":{"seasons":[{"href":"https://tv.nrk.no/serie/backstage/sesong/1","title":"Sesong 1"},{"name":"2","title":"Sesong 2"}]},"_embedded":{"instalments":[{"prfId":"MSUI14000016"}],"seasons":[{"episodes":[{"prfId":"MSUI19999916"}]}],"extraMaterial":{"episodes":[{"prfId":"MSUI18888816"}]}}})J");
        if (has("radio/catalog/series/dickie-dick-dickens"))
            return mk(R"J({"seriesType":"series","series":{"titles":{"title":"Dickie Dick Dickens","subtitle":"Radio"}},"_embedded":{"seasons":[{"episodes":[{"prfId":"DI11111111"},{"prfId":"DI22222222"}]},{"_embedded":{"episodes":[{"prfId":"DI33333333"}]}}]}})J");
        // --- episode pages ---
        if (has("tv.nrk.no/serie/hellums-kro/sesong/1/episode/2"))
            return FetchResult{"<html>redirected</html>",
                               "https://tv.nrk.no/serie/hellums-kro/MUHH36005220"};
        if (has("tv.nrk.no/serie/backstage/sesong/1/episode/8"))
            return mk(R"J(<html><script id="pageData" type="application/json">{"initialState":{"selectedEpisodePrfId":"MSUI14000816"}}</script></html>)J");
        if (has("tv.nrk.no/serie/x/sesong/1/episode/1"))
            return mk(R"J(<html><script id="pageData">{"initialState":{"selectedEpisodePrfId":"nope"}}</script></html>)J");
        // --- playlist / episodes pages ---
        if (has("nrk.no/troms/gjenopplev-1.12270763"))
            return mk(R"J(<html><head><meta property="og:title" content="Gjenopplev den historiske solformørkelsen"><meta property="og:description" content="Solformørkelse beskrivelse"></head><body><div class="rich" data-video-id="150533"></div><a class="foo rich bar" href="#" data-video-id="ecc1b952-96dc-4a98-81b9-5296dc7a98d9"></a><div class="plain" data-video-id="ignored"></div></body></html>)J");
        if (has("tv.nrk.no/program/episodes/nytt-paa-nytt/69031"))
            return mk(R"J(<html><body><h1>Nytt på nytt, sesong: 201210</h1><div data-episode="MUHH46000117"></div><div data-episode='MUHH46000217'></div><div data-episode="short"></div></body></html>)J");
        // --- skole ---
        if (has("skole/api/media/14099"))
            return mk(R"J({"psId":"6021"})J");
        return std::nullopt;
    };
    return make_context(fetch, Value::object({}), nullptr, nullptr);
}

static void test_nrk() {
    // ---- dispatch / registration order (load-bearing, see header) ----
    auto key_of = [](const char* url) {
        InfoExtractor* ie = find_extractor(url);
        return ie ? ie->ie_key() : std::string("<none>");
    };
    CHECK_EQ(key_of("nrk:150533"), std::string("NRK"));
    CHECK_EQ(key_of("nrk:clip/7707d5a3-ebe7-434a-87d5-a3ebe7a34a70"),
             std::string("NRK"));
    CHECK_EQ(key_of("nrk:l_96f4f1b0-de54-4e6a-b4f1-b0de54fe6af8"),
             std::string("NRK"));
    CHECK_EQ(key_of("http://www.nrk.no/video/PS*150533"), std::string("NRK"));
    CHECK_EQ(key_of("https://www.nrk.no/video/dompap_150533"),
             std::string("NRK"));
    CHECK_EQ(key_of("https://v8-psapi.nrk.no/mediaelement/ecc1b952-96dc-4a98-81b9-5296dc7a98d9"),
             std::string("NRK"));
    CHECK_EQ(key_of("https://tv.nrk.no/program/MDDP12000117"),
             std::string("NRKTV"));
    CHECK_EQ(key_of("https://radio.nrk.no/serie/dagsnytt/NPUB21019315/12-07-2015"),
             std::string("NRKTV"));
    // NRKTV beats NRKTVSeason/NRKTVSeries prefixes:
    CHECK_EQ(key_of("https://tv.nrk.no/serie/lindmo/2018/MUHU11006318/avspiller"),
             std::string("NRKTV"));
    // NRKSkole beats NRKPlaylist (dropped lookahead):
    CHECK_EQ(key_of("https://www.nrk.no/skole/?page=search&q=&mediaId=14099"),
             std::string("NRKSkole"));
    CHECK_EQ(key_of("http://www.nrk.no/troms/gjenopplev-1.12270763"),
             std::string("NRKPlaylist"));
    CHECK_EQ(key_of("https://radio.nrk.no/podkast/ulrikkes_univers/l_96f4f1b0-de54-4e6a-b4f1-b0de54fe6af8"),
             std::string("NRKRadioPodkast"));
    // NRKRadioPodkast beats NRKTVSeason prefix:
    CHECK_EQ(key_of("https://radio.nrk.no/podkast/hele_historien/sesong/bortfoert/l_774d1a2c-7aa7-4965-8d1a-2c7aa7d9652c"),
             std::string("NRKRadioPodkast"));
    CHECK_EQ(key_of("https://tv.nrk.no/direkte/nrk1"),
             std::string("NRKTVDirekte"));
    CHECK_EQ(key_of("https://radio.nrk.no/direkte/p1_oslo_akershus"),
             std::string("NRKTVDirekte"));
    // NRKTVEpisode beats NRKTVSeason prefix:
    CHECK_EQ(key_of("https://tv.nrk.no/serie/hellums-kro/sesong/1/episode/2"),
             std::string("NRKTVEpisode"));
    CHECK_EQ(key_of("https://tv.nrk.no/program/episodes/nytt-paa-nytt/69031"),
             std::string("NRKTVEpisodes"));
    CHECK_EQ(key_of("https://tv.nrk.no/serie/backstage/sesong/1"),
             std::string("NRKTVSeason"));
    CHECK_EQ(key_of("https://tv.nrk.no/serie/lindmo/2016"),
             std::string("NRKTVSeason"));
    CHECK_EQ(key_of("https://radio.nrk.no/podkast/hele_historien/sesong/diagnose-kverulant"),
             std::string("NRKTVSeason"));
    CHECK_EQ(key_of("https://tv.nrk.no/serie/backstage"),
             std::string("NRKTVSeries"));
    CHECK_EQ(key_of("https://tv.nrksuper.no/serie/labyrint"),
             std::string("NRKTVSeries"));
    CHECK_EQ(key_of("https://radio.nrk.no/podkast/ulrikkes_univers"),
             std::string("NRKTVSeries"));

    // ---- NRKIE: series episode ----
    {
        auto ctx = nrk_ctx();
        Value v = extract_url("nrk:MDDP12000117", ctx);
        CHECK_EQ(nrk_t_str(v, "id"), std::string("MDDP12000117"));
        CHECK_EQ(nrk_t_str(v, "title"),
                 std::string("Alarm Trolltunga - Trolltunga subtitle"));
        CHECK_EQ(nrk_t_str(v, "alt_title"),
                 std::string("Trolltunga subtitle"));
        CHECK_EQ(nrk_t_str(v, "description"),
                 std::string("Sesong 2\n\nLine2"));
        CHECK_NEAR(nrk_t_num(v, "duration"), 2223.44, 0.001);
        CHECK_EQ(nrk_t_num(v, "age_limit"), 6);
        CHECK_EQ(nrk_t_num(v, "timestamp"), 1498559422);
        CHECK_EQ(nrk_t_str(v, "series"), std::string("Alarm"));
        CHECK_EQ(nrk_t_str(v, "season_id"), std::string("126936"));
        CHECK_EQ(nrk_t_num(v, "season_number"), 2);   // from description
        CHECK_EQ(nrk_t_str(v, "episode"), std::string("3. Trolltunga"));
        CHECK_EQ(nrk_t_num(v, "episode_number"), 3);  // from episode title
        CHECK_EQ(nrk_t_arr(v, "thumbnails"), size_t(2));
        CHECK_EQ(nrk_t_num(nrk_t_at(v, "thumbnails", 0), "width"), 1280);
        CHECK(nrk_t_at(v, "thumbnails", 1).find("width") == nullptr);
        // formats: master 2 variants + mp3 + only.m3u8 1 variant;
        // encrypted / junk / empty-url assets skipped.
        CHECK_EQ(nrk_t_arr(v, "formats"), size_t(4));
        const Value& f0 = nrk_t_at(v, "formats", 0);
        CHECK_EQ(nrk_t_num(f0, "height"), 1080);
        CHECK_EQ(nrk_t_str(f0, "ext"), std::string("mp4"));
        CHECK_EQ(nrk_t_str(f0, "protocol"), std::string("m3u8_native"));
        CHECK(nrk_t_contains(nrk_t_str(f0, "manifest_url"), "s=0"));
        CHECK(!nrk_t_contains(nrk_t_str(f0, "manifest_url"), "adap"));
        CHECK(!nrk_t_contains(nrk_t_str(f0, "manifest_url"), "bw_high"));
        const Value& mp3 = nrk_t_at(v, "formats", 2);
        CHECK_EQ(nrk_t_str(mp3, "format_id"), std::string("mp3"));
        CHECK_EQ(nrk_t_str(mp3, "vcodec"), std::string("none"));
        CHECK_EQ(nrk_t_str(mp3, "url"),
                 std::string("https://cdn.example.com/audio.mp3"));
        const Value* subs = v.find("subtitles");
        CHECK(subs && subs->is_object());
        CHECK(subs && subs->contains("nb-nor") && subs->contains("nb-ttv") &&
              subs->contains("nb") && !subs->contains("nn"));
        CHECK_EQ(nrk_t_str(nrk_t_at(*subs, "nb-nor", 0), "url"),
                 std::string("https://cdn.example.com/nb-nor.vtt"));
        // psapi Accept header + preferredCdn query were sent.
        CHECK(nrk_seen_accept);
        bool saw_cdn_query = false;
        for (const auto& u : nrk_seen_urls)
            if (nrk_t_contains(u, "preferredCdn=akamai")) saw_cdn_query = true;
        CHECK(saw_cdn_query);
    }

    // ---- NRKIE: clip, /program/ fallback + akamai + CDN replacement ----
    {
        auto ctx = nrk_ctx();
        Value v = extract_url("http://www.nrk.no/video/PS*150533", ctx);
        CHECK_EQ(nrk_t_str(v, "id"), std::string("150533"));
        CHECK_EQ(nrk_t_str(v, "title"),
                 std::string("Dompap og andre fugler i Piip-Show"));
        CHECK(v.find("alt_title") == nullptr);
        CHECK(v.find("series") == nullptr);
        CHECK_NEAR(nrk_t_num(v, "duration"), 262, 0.001);  // "4:22"
        CHECK_EQ(nrk_t_num(v, "age_limit"), 0);            // legalAge "A"
        CHECK_EQ(nrk_t_num(v, "timestamp"), 1395702000);
        CHECK_EQ(nrk_t_arr(v, "thumbnails"), size_t(1));
        const Value* subs = v.find("subtitles");
        CHECK(subs && subs->is_object() && subs->as_object().empty());
        // akamai hls variant + CDN-replaced telenor variant.
        CHECK_EQ(nrk_t_arr(v, "formats"), size_t(2));
        CHECK(nrk_t_contains(
            nrk_t_str(nrk_t_at(v, "formats", 0), "manifest_url"),
            "akamaihd.net/i/clip/master.m3u8"));
        CHECK(nrk_t_contains(
            nrk_t_str(nrk_t_at(v, "formats", 1), "manifest_url"),
            "nrk-od-00.akamaized.net/no/od/clip2.m3u8"));
    }

    // ---- NRKIE: nonPlayable errors ----
    {
        auto ctx = nrk_ctx();
        bool geo = false;
        try {
            extract_url("nrk:GEO123", ctx);
        } catch (const GeoRestrictedError& e) {
            geo = nrk_t_contains(e.what(), "utenfor Norge") &&
                  e.countries == std::vector<std::string>{"NO"};
        }
        CHECK(geo);
        auto ctx2 = nrk_ctx();
        bool geo2 = false;
        try {
            extract_url("nrk:GEO456", ctx2);
        } catch (const GeoRestrictedError&) {
            geo2 = true;
        }
        CHECK(geo2);  // usageRights.isGeoBlocked path
        auto ctx3 = nrk_ctx();
        bool expired = false;
        try {
            extract_url("nrk:EXP123", ctx3);
        } catch (const ExtractorError& e) {
            expired = e.expected &&
                      nrk_t_contains(e.what(),
                                     "NRK said: Programmet har gått ut");
        }
        CHECK(expired);
    }

    // ---- url_result extractors: NRKTV / Direkte / Podkast ----
    {
        auto ctx = nrk_ctx();
        Value v = extract_url("https://tv.nrk.no/program/MDDP12000117", ctx);
        CHECK_EQ(nrk_t_str(v, "_type"), std::string("url"));
        CHECK_EQ(nrk_t_str(v, "url"), std::string("nrk:MDDP12000117"));
        CHECK_EQ(nrk_t_str(v, "ie_key"), std::string("NRK"));
        CHECK_EQ(nrk_t_str(v, "id"), std::string("MDDP12000117"));
        Value d = extract_url("https://tv.nrk.no/direkte/nrk1", ctx);
        CHECK_EQ(nrk_t_str(d, "url"), std::string("nrk:nrk1"));
        CHECK_EQ(nrk_t_str(d, "ie_key"), std::string("NRK"));
        Value p = extract_url(
            "https://radio.nrk.no/podkast/ulrikkes_univers/"
            "l_96f4f1b0-de54-4e6a-b4f1-b0de54fe6af8",
            ctx);
        CHECK_EQ(nrk_t_str(p, "url"),
                 std::string("nrk:l_96f4f1b0-de54-4e6a-b4f1-b0de54fe6af8"));
        CHECK_EQ(nrk_t_str(p, "id"),
                 std::string("l_96f4f1b0-de54-4e6a-b4f1-b0de54fe6af8"));
    }

    // ---- NRKTVEpisode: redirect + pageData + bad id ----
    {
        auto ctx = nrk_ctx();
        Value v = extract_url(
            "https://tv.nrk.no/serie/hellums-kro/sesong/1/episode/2", ctx);
        CHECK_EQ(nrk_t_str(v, "url"), std::string("nrk:MUHH36005220"));
        CHECK_EQ(nrk_t_str(v, "ie_key"), std::string("NRK"));
        CHECK_EQ(nrk_t_num(v, "season_number"), 1);
        CHECK_EQ(nrk_t_num(v, "episode_number"), 2);
        Value w = extract_url(
            "https://tv.nrk.no/serie/backstage/sesong/1/episode/8", ctx);
        CHECK_EQ(nrk_t_str(w, "url"), std::string("nrk:MSUI14000816"));
        CHECK_EQ(nrk_t_num(w, "episode_number"), 8);
        CHECK_THROWS(extract_url("https://tv.nrk.no/serie/x/sesong/1/episode/1",
                                 ctx));
    }

    // ---- NRKTVSeason: nested _embedded + pagination; podcast season ----
    {
        auto ctx = nrk_ctx();
        Value v = extract_url("https://tv.nrk.no/serie/backstage/sesong/1",
                              ctx);
        CHECK_EQ(nrk_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(nrk_t_str(v, "id"), std::string("backstage/1"));
        CHECK_EQ(nrk_t_str(v, "title"), std::string("Sesong 1"));
        CHECK_EQ(nrk_t_arr(v, "entries"), size_t(3));  // 2 + page 2
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 0), "url"),
                 std::string("nrk:MSUI14000116"));
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 0), "ie_key"),
                 std::string("NRK"));
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 1), "id"),
                 std::string("MSUI14000216"));  // episodeId fallback
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 2), "url"),
                 std::string("nrk:MSUI14000316"));
        Value p = extract_url(
            "https://radio.nrk.no/podkast/hele_historien/sesong/"
            "diagnose-kverulant",
            ctx);
        CHECK_EQ(nrk_t_str(p, "id"),
                 std::string("hele_historien/diagnose-kverulant"));
        CHECK_EQ(nrk_t_str(p, "title"), std::string("Diagnose kverulant"));
        CHECK_EQ(nrk_t_arr(p, "entries"), size_t(1));
    }

    // ---- NRKTVSeries: linked seasons + extraMaterial; embedded seasons ----
    {
        auto ctx = nrk_ctx();
        Value v = extract_url("https://tv.nrk.no/serie/backstage", ctx);
        CHECK_EQ(nrk_t_str(v, "id"), std::string("backstage"));
        CHECK_EQ(nrk_t_str(v, "title"), std::string("Backstage"));
        CHECK_EQ(nrk_t_str(v, "description"), std::string("Backstage sub"));
        // instalment + 2 linked seasons (embedded season NOT expanded)
        // + extraMaterial episode.
        CHECK_EQ(nrk_t_arr(v, "entries"), size_t(4));
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 0), "url"),
                 std::string("nrk:MSUI14000016"));
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 1), "url"),
                 std::string("https://tv.nrk.no/serie/backstage/sesong/1"));
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 1), "ie_key"),
                 std::string("NRKTVSeason"));
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 1), "title"),
                 std::string("Sesong 1"));
        // name-only linked season -> constructed URL:
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 2), "url"),
                 std::string("https://tv.nrk.no/serie/backstage/sesong/2"));
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 3), "url"),
                 std::string("nrk:MSUI18888816"));
        bool saw_size = false;
        for (const auto& u : nrk_seen_urls)
            if (nrk_t_contains(u, "embeddedInstalmentsPageSize=50"))
                saw_size = true;
        CHECK(saw_size);

        auto ctx2 = nrk_ctx();
        Value r = extract_url("https://radio.nrk.no/serie/dickie-dick-dickens",
                              ctx2);
        CHECK_EQ(nrk_t_str(r, "title"), std::string("Dickie Dick Dickens"));
        CHECK_EQ(nrk_t_str(r, "description"), std::string("Radio"));
        CHECK_EQ(nrk_t_arr(r, "entries"), size_t(3));  // embedded seasons
        CHECK_EQ(nrk_t_str(nrk_t_at(r, "entries", 2), "url"),
                 std::string("nrk:DI33333333"));
        bool saw_radio_size = false;
        for (const auto& u : nrk_seen_urls)
            if (nrk_t_contains(u, "pageSize=50") &&
                !nrk_t_contains(u, "embeddedInstalments"))
                saw_radio_size = true;
        CHECK(saw_radio_size);
    }

    // ---- NRKPlaylist / NRKTVEpisodes / NRKSkole ----
    {
        auto ctx = nrk_ctx();
        Value v = extract_url(
            "http://www.nrk.no/troms/gjenopplev-1.12270763", ctx);
        CHECK_EQ(nrk_t_str(v, "_type"), std::string("playlist"));
        CHECK_EQ(nrk_t_str(v, "id"), std::string("gjenopplev-1.12270763"));
        CHECK_EQ(nrk_t_str(v, "title"),
                 std::string("Gjenopplev den historiske solformørkelsen"));
        CHECK_EQ(nrk_t_str(v, "description"),
                 std::string("Solformørkelse beskrivelse"));
        CHECK_EQ(nrk_t_arr(v, "entries"), size_t(2));  // non-rich ignored
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 0), "url"),
                 std::string("nrk:150533"));
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 0), "ie_key"),
                 std::string("NRK"));
        CHECK(nrk_t_at(v, "entries", 0).find("id") == nullptr);
        CHECK_EQ(nrk_t_str(nrk_t_at(v, "entries", 1), "url"),
                 std::string("nrk:ecc1b952-96dc-4a98-81b9-5296dc7a98d9"));

        Value e = extract_url(
            "https://tv.nrk.no/program/episodes/nytt-paa-nytt/69031", ctx);
        CHECK_EQ(nrk_t_str(e, "id"), std::string("69031"));
        CHECK_EQ(nrk_t_str(e, "title"),
                 std::string("Nytt på nytt, sesong: 201210"));
        CHECK(e.find("description") == nullptr);
        CHECK_EQ(nrk_t_arr(e, "entries"), size_t(2));
        CHECK_EQ(nrk_t_str(nrk_t_at(e, "entries", 1), "url"),
                 std::string("nrk:MUHH46000217"));

        Value s = extract_url(
            "https://www.nrk.no/skole/?page=search&q=&mediaId=14099", ctx);
        CHECK_EQ(nrk_t_str(s, "_type"), std::string("url"));
        CHECK_EQ(nrk_t_str(s, "url"), std::string("nrk:6021"));
        CHECK(s.find("ie_key") == nullptr);  // upstream passes none
    }
}

// ---- rai test fragment for tests/test_extractors_group34.cpp ----
// Paste the fixtures + test_rai() into the group34 test file and call
// test_rai() from main(). Assumes test_common.hpp CHECK / CHECK_EQ /
// CHECK_NEAR / CHECK_THROWS, `using namespace ytdlp;`, and that the
// rai extractors are registered in upstream alphabetical order (see
// group34_draft_rai.cpp registration note) so extract_url /
// find_extractor dispatch to them. Fixtures are the same canned
// pages/JSON/XML as group34_draft_rai_oracle.py; expected values are
// from that oracle. The fetcher serves everything from memory; no
// real site is contacted (rai.it / raiplay.it / raiplaysound.it /
// rainews.it / raicultura.it URLs are only dispatch keys and fixture
// keys). Unknown URLs return nullopt, so a missing fixture fails
// loudly instead of silently passing. Query params are appended to
// the request URL before substring matching (relinker output=64).
//
// Fixture URLs the fetcher expects (substring-matched):
//   raiplay.it/video/...-cb27157f-....json   (RaiPlay + relinker play1)
//   raiplay.it/dirette/rainews24.json        (RaiPlayLive, live1)
//   raiplay.it/programmi/nondirloalmiocapo[.json|/set{1,2,3}.json]
//   raiplay.it/video/...-11111111-....json   (DRM, rights_management)
//   raiplay.it/video/...-22222222-....json   (geo, relinker geo1)
//   raiplay.it/video/...-33333333-....json   (non-http relinker)
//   raiplaysound.it/audio/...-1ebae2a7-....json (RaiPlaySound, sound1)
//   raiplaysound.it/radio2.json              (RaiPlaySoundLive)
//   raiplaysound.it/programmi/ilruggitodelconiglio[.json|/puntate/...]
//   rai.tv/dl/.../ContentItem-{04a9f4bd,efb17665,1632c009}-....html?json
//   rainews.it/video/...-31e8017c-....html   (player_data, news1)
//   rainews.it/dl/rainews/media/...-1632c009-....html (fallback)
//   raicultura.it/letteratura/articoli/...-05ba8775-....html (cultura1)
//   raisudtirol.rai.it/...media={Ptv1619729460,GUGGUG_P1.smil,BAD1}
//   relinker.example.com/relinker?id={play1,live1,sound1,radiolivesound,
//       rai1,news1,oldnews,cultura1,geo1} (+ overrideUserAgentRule probe)
//   cdn.example.com/{vod_250,1200,5000.csmil,live,kids}.m3u8 manifests

static bool rai_tcontains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string rai_tstr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_string() ? p->as_string() : std::string();
}
static double rai_tnum(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_number() ? p->as_number() : -1e18;
}
static size_t rai_tarr(const Value& v, const char* k) {
    const Value* p = v.find(k);
    return p && p->is_array() ? p->as_array().size() : 0;
}
static const Value& rai_tat(const Value& v, const char* k, size_t i) {
    return v.find(k)->as_array()[i];
}

// Relinker XML documents (Python _download_xml, query output=64).
static const char* kRaiRelinkerPlay =
    "<Mediapolis><license_url>{}</license_url><is_live>N</is_live>"
    "<duration>01:42:40</duration><geoprotection>N</geoprotection>"
    "<url type=\"content\">https://cdn.example.com/"
    "vod_250,1200,5000.csmil/playlist.m3u8</url></Mediapolis>";
static const char* kRaiM3u8Play =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=250000,RESOLUTION=352x198,"
    "CODECS=\"avc1.4d401e,mp4a.40.2\"\n"
    "chunklist_b250.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1200000,RESOLUTION=736x414,"
    "CODECS=\"avc1.4d401f,mp4a.40.2\"\n"
    "chunklist_b1200.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=128000,CODECS=\"mp4a.40.2\"\n"
    "chunklist_b128_ao.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=5000000,RESOLUTION=1920x1080,"
    "CODECS=\"avc1.640028\"\n"
    "chunklist_b5000_vo.m3u8\n";
static const char* kRaiM3u8Live =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,"
    "CODECS=\"avc1.4d401e,mp4a.40.2\"\n"
    "chunklist_b800.m3u8\n";
static const char* kRaiM3u8Kids =
    "#EXTM3U\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=400000,RESOLUTION=512x288,"
    "CODECS=\"avc1.4d401e,mp4a.40.2\"\n"
    "kids_low.m3u8\n"
    "#EXT-X-STREAM-INF:BANDWIDTH=1200000,RESOLUTION=736x414,"
    "CODECS=\"avc1.4d401f,mp4a.40.2\"\n"
    "kids_high.m3u8\n";

static ExtractContext rai_ctx(Value params = Value::object({})) {
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
        std::string u = req.url;
        for (const auto& [k, v] : req.query)
            u += (u.find('?') == std::string::npos ? "?" : "&") + k + "=" + v;
        auto mk = [&](const char* c) { return FetchResult{c, u}; };
        auto has = [&](const char* sub) { return rai_tcontains(u, sub); };

        // MP4-availability probe (_create_http_urls HEAD upstream).
        if (has("overrideUserAgentRule=mp4-*")) return mk("ok");
        // Relinker XML by id.
        if (has("relinker.example.com/relinker")) {
            if (has("id=play1")) return mk(kRaiRelinkerPlay);
            if (has("id=live1"))
                return mk("<Mediapolis><is_live>Y</is_live>"
                          "<url type=\"content\">https://cdn.example.com/"
                          "live.m3u8</url></Mediapolis>");
            if (has("id=sound1"))
                return mk("<Mediapolis><is_live>N</is_live>"
                          "<duration>01:34:45</duration>"
                          "<url type=\"content\">https://cdn.example.com/"
                          "audio.mp3</url></Mediapolis>");
            if (has("id=radiolivesound"))
                return mk("<Mediapolis><is_live>Y</is_live>"
                          "<url type=\"content\">https://cdn.example.com/"
                          "live.m3u8</url></Mediapolis>");
            if (has("id=geo1"))
                return mk("<Mediapolis><is_live>N</is_live>"
                          "<geoprotection>Y</geoprotection>"
                          "<url type=\"content\">https://cdn.example.com/"
                          "video_no_available.mp4</url></Mediapolis>");
            // rai1 / news1 / oldnews / cultura1: direct mp4 + bitrate.
            return mk("<Mediapolis><is_live>N</is_live>"
                      "<duration>29:18</duration><bitrate>1200</bitrate>"
                      "<url type=\"content\">https://cdn.example.com/"
                      "movie.mp4</url></Mediapolis>");
        }
        // HLS manifests.
        if (has("vod_250,1200,5000.csmil/playlist.m3u8"))
            return mk(kRaiM3u8Play);
        if (has("cdn.example.com/live.m3u8")) return mk(kRaiM3u8Live);
        if (has("cdn.example.com/kids.m3u8")) return mk(kRaiM3u8Kids);

        // RaiPlay video JSON.
        if (has("cb27157f-9dd0-4aee-b788-b1f67643a391.json"))
            return mk(R"J({"id":"ContentItem-cb27157f-9dd0-4aee-b788-b1f67643a391","name":"Report del 07/04/2014","subtitle":"St 2013/14","toptitle":"Report - Espresso nel caffè - 07/04/2014","description":"A report.","channel":"Fallback Channel","editor":"Fallback Editor","date_published":"2014-04-08","time_published":"00:00:00","season":"2013/14","episode_title":"Espresso nel caffè - 07/04/2014","episode":5,"program_info":{"channel":" Rai 3 ","editor":"Rai 3","name":"Report"},"track_info":{"edit_year":2024},"images":{"a":"/dl/img/a.jpg","b":"https://cdn.example.com/b.jpg","c":""},"video":{"content_url":"https://relinker.example.com/relinker?id=play1","duration":"01:42:40","subtitlesArray":[{"url":"/subs/it.stl","language":"it"},{"url":"https://cdn.example.com/en.srt","language":"en"}],"subtitles":"/subs/main.srt","subtitlesUrl":null}})J");
        if (has("dirette/rainews24.json"))
            return mk(R"J({"id":"ContentItem-d784ad40-e0ae-4a69-aa76-37519d238a9c","name":"Diretta di Rai News 24 2024-01-01 00:00","description":"Live news.","date_published":"2009-05-02","time_published":"00:00:00","program_info":{"channel":"Rai News 24","editor":"Rai News 24","name":"Rai News 24"},"images":{"a":"/dl/img/news.jpg"},"video":{"content_url":"https://relinker.example.com/relinker?id=live1"}})J");
        if (has("11111111-1111-4111-8111-111111111111.json"))
            return mk(R"J({"id":"ContentItem-11111111-1111-4111-8111-111111111111","name":"DRM Title","rights_management":{"rights":{"drm":true}},"video":{"content_url":"https://relinker.example.com/relinker?id=play1"}})J");
        if (has("22222222-2222-4222-8222-222222222222.json"))
            return mk(R"J({"id":"ContentItem-22222222-2222-4222-8222-222222222222","name":"Geo Title","video":{"content_url":"https://relinker.example.com/relinker?id=geo1"}})J");
        if (has("33333333-3333-4333-8333-333333333333.json"))
            return mk(R"J({"id":"ContentItem-33333333-3333-4333-8333-333333333333","name":"MMS Title","video":{"content_url":"mms://example.com/stream"}})J");
        // RaiPlayPlaylist program + sets.
        if (has("programmi/nondirloalmiocapo/set1.json"))
            return mk(R"J({"items":[{"path_id":"/video/2016/01/Ep1-aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa.html"}]})J");
        if (has("programmi/nondirloalmiocapo/set2.json"))
            return mk(R"J({"items":[{"path_id":"/video/2017/01/Ep2-bbbbbbbb-bbbb-4bbb-8bbb-bbbbbbbbbbbb.html"},{"path_id":"/video/2017/01/Ep3-cccccccc-cccc-4ccc-8ccc-cccccccccccc.html"},{"name":"no path"}]})J");
        if (has("programmi/nondirloalmiocapo/set3.json"))
            return mk(R"J({"items":[{"path_id":"/video/2017/02/Clip-dddddddd-dddd-4ddd-8ddd-dddddddddddd.html"}]})J");
        if (has("programmi/nondirloalmiocapo.json"))
            return mk(R"J({"name":"Non dirlo al mio capo","program_info":{"description":"A series."},"blocks":[{"name":"Episodi","sets":[{"name":"Stagione 1","id":"set1"},{"name":"Stagione 2","id":"set2"}]},{"name":"Extra","sets":[{"name":"Clip","id":"set3"}]}]})J");
        // RaiPlaySound audio JSON.
        if (has("1ebae2a7-7cdb-42bb-842e-fe0d193e9707.json"))
            return mk(R"J({"uniquename":"ContentItem-1ebae2a7-7cdb-42bb-842e-fe0d193e9707","title":"Il Ruggito del Coniglio del 10/12/2021","description":"Radio show.","create_date":"2021-12-01","create_time":"00:00:00","season":9,"episode_title":"Il Ruggito del Coniglio del 10/12/2021","episode":1,"track_info":{"media_name":" Alt Title ","channel":"rai radio 2","editor":"rai radio 2"},"podcast_info":{"title":"Il Ruggito del Coniglio","images":{"a":"/dl/img/ruggito.jpg"}},"downloadable_audio":{"url":"https://relinker.example.com/relinker?id=sound1"},"audio":{"url":"https://relinker.example.com/relinker?id=sound1"}})J");
        if (has("raiplaysound.it/radio2.json"))
            return mk(R"J({"uniquename":"Page-b00a50e6-f404-4af6-8f8c-ff3b9af73a44","title":"Rai Radio 2 2024-1-1 00:00","track_info":{"channel":"rai radio 2","editor":"raiplaysound"},"live":{"create_date":"2024-01-01","cards":[{"title":"Rai Radio 2","images":{"a":"/dl/img/radio2.png"},"audio":{"url":"https://relinker.example.com/relinker?id=radiolivesound"}}]}})J");
        // RaiPlaySoundPlaylist program + secondary.
        if (has("prima-stagione-1995.json"))
            return mk(R"J({"title":"Prima Stagione 1995","block":{"cards":[{"path_id":"/audio/1995/01/Ep-eeeeeeee-eeee-4eee-8eee-eeeeeeeeeeee.html"}]}})J");
        if (has("programmi/ilruggitodelconiglio.json"))
            return mk(R"J({"title":"Il Ruggito del Coniglio","podcast_info":{"description":"Radio series."},"filters":[{"weblink":"/programmi/ilruggitodelconiglio/puntate/prima-stagione-1995","path_id":"/programmi/ilruggitodelconiglio/puntate/prima-stagione-1995.json"}],"cards":[{"path_id":"/audio/2021/12/Ep-1ebae2a7-7cdb-42bb-842e-fe0d193e9707.html"},{}]})J");
        // RaiIE legacy JSON (also RaiNews fallback target).
        if (has("ContentItem-04a9f4bd-b563-40cf-82a6-aad3529cb4a9"))
            return mk(R"J({"type":"Video","name":" TG PRIMO TEMPO ","desc":"Sport news.","author":"Rai Sport","date":"12/06/2014","length":"29:18","image":"/img/a.jpg","image_medium":"https://cdn.example.com/m.jpg","mediaUri":"https://relinker.example.com/relinker?id=rai1"})J");
        if (has("ContentItem-efb17665-691c-45d5-a60c-5301333cbb0c"))
            return mk(R"J({"type":"Audio","title":"TG1 audio","date":"03/11/2016","formatoAudio":"mp3","audioUrl":"https://cdn.example.com/tg1.mp3"})J");
        if (has("ContentItem-1632c009-c843-4836-bb65-80c33084a64b"))
            return mk(R"J({"type":"Video","name":"Weekend al cinema","desc":"I film in uscita questa settimana.","author":"rainews","date":"03/11/2016","length":"13:53","image":"https://cdn.example.com/weekend.png","mediaUri":"https://relinker.example.com/relinker?id=oldnews"})J");
        // RaiNews / RaiCultura pages.
        if (has("rainews.it/video/2024/02/"))
            return mk(R"J(<html><head><meta property="og:title" content="OG News"></head><body><rainews-player data='{"title":"News Title","track_info":{"date":"25/02/2024","editor":"rainews"},"content_url":"https://relinker.example.com/relinker?id=news1"}' ></rainews-player></body></html>)J");
        if (has("rainews.it/dl/rainews/media/"))
            return mk(R"J(<html><head><meta property="og:title" content="OG Weekend"></head><body>old</body></html>)J");
        if (has("raicultura.it/letteratura/articoli/"))
            return mk(R"J(<html><body><raicultura-player data='{"title":"Alberto Asor Rosa: Letteratura e potere","track_info":{"date":"06/12/2018","editor":"raicultura"},"mediapolis":"https://relinker.example.com/relinker?id=cultura1"}' ></raicultura-player></body></html>)J");
        // RaiSudtirol pages.
        if (has("media=Ptv1619729460"))
            return mk(R"J(<html><body><span class="med_data">29-04-2021 20:51</span><span class="med_title">Euro: trasmisciun d'economia</span><script>jwplayer("p").setup({sources: [{file: "https://cdn.example.com/sud.mp4"}], image: '/img/thumb.jpg'});</script></body></html>)J");
        if (has("media=GUGGUG_P1"))
            return mk(R"J(<html><body><script>var cfg = {title: 'GUGGUG! La Prospettiva - Die Perspektive',};</script><video><source src="https://cdn.example.com/kids.m3u8" type="application/x-mpegURL"></video></body></html>)J");
        if (has("media=BAD1"))
            return mk(R"J(<html><body><script>jwplayer("p").setup({sources: [{file: "https://cdn.example.com/bad.wmv"}]});</script></body></html>)J");
        return std::nullopt;
    };
    return make_context(fetch, params, nullptr, nullptr);
}

static void test_rai() {
    // ---- dispatch / suitable (upstream alphabetical registration) ----
    CHECK_EQ(find_extractor("https://www.raiplay.it/video/2014/04/Report-"
                            "cb27157f-9dd0-4aee-b788-b1f67643a391.html")
                 ->ie_key(),
             std::string("RaiPlay"));
    CHECK_EQ(find_extractor("http://www.raiplay.it/dirette/rainews24")
                 ->ie_key(),
             std::string("RaiPlayLive"));
    CHECK_EQ(find_extractor("https://www.raiplay.it/programmi/"
                            "nondirloalmiocapo/episodi/stagione-2/")
                 ->ie_key(),
             std::string("RaiPlayPlaylist"));
    CHECK_EQ(find_extractor("https://www.raiplaysound.it/audio/2021/12/"
                            "IL-RUGGITO-1ebae2a7-7cdb-42bb-842e-"
                            "fe0d193e9707.html")
                 ->ie_key(),
             std::string("RaiPlaySound"));
    CHECK_EQ(find_extractor("https://www.raiplaysound.it/radio2")->ie_key(),
             std::string("RaiPlaySoundLive"));
    CHECK_EQ(find_extractor("https://www.raiplaysound.it/programmi/"
                            "ilruggitodelconiglio/puntate/prima-stagione-1995")
                 ->ie_key(),
             std::string("RaiPlaySoundPlaylist"));
    CHECK_EQ(find_extractor("https://www.raisport.rai.it/dl/raiSport/media/"
                            "rassegna-04a9f4bd-b563-40cf-82a6-aad3529cb4a9.html")
                 ->ie_key(),
             std::string("Rai"));
    CHECK_EQ(find_extractor("https://www.rainews.it/video/2024/02/x-"
                            "31e8017c-845c-43f5-9c48-245b43c3a079.html")
                 ->ie_key(),
             std::string("RaiNews"));
    CHECK_EQ(find_extractor("https://www.raicultura.it/letteratura/articoli/"
                            "2018/12/x-05ba8775-82b5-45c5-a89d-dd955fbde1fb.html")
                 ->ie_key(),
             std::string("RaiCultura"));
    CHECK_EQ(find_extractor("https://raisudtirol.rai.it/la/index.php?"
                            "media=Ptv1619729460")
                 ->ie_key(),
             std::string("RaiSudtirol"));
    CHECK_EQ(find_extractor("https://raibz.rai.it/de/index.php?"
                            "media=Ptv1751660400")
                 ->ie_key(),
             std::string("RaiSudtirol"));
    // (?!articoli) guard: articoli directly under the host is excluded.
    {
        InfoExtractor* ie = find_extractor(
            "https://www.rainews.it/articoli/2024/x-"
            "31e8017c-845c-43f5-9c48-245b43c3a079.html");
        CHECK(!ie || ie->ie_key() != "RaiNews");
    }
    // Documented overlap: dirette/<slug>-<uuid>.html matches RaiPlay
    // first, exactly as upstream registration order does.
    CHECK_EQ(find_extractor("https://www.raiplay.it/dirette/x-"
                            "cb27157f-9dd0-4aee-b788-b1f67643a391.html")
                 ->ie_key(),
             std::string("RaiPlay"));

    // ---- RaiPlay (relinker m3u8 + created https formats + subtitles) ----
    {
        auto ctx = rai_ctx();
        Value v = extract_url(
            "https://www.raiplay.it/video/2014/04/Report-del-07042014-"
            "cb27157f-9dd0-4aee-b788-b1f67643a391.html",
            ctx);
        CHECK_EQ(rai_tstr(v, "id"),
                 std::string("cb27157f-9dd0-4aee-b788-b1f67643a391"));
        CHECK_EQ(rai_tstr(v, "display_id"), rai_tstr(v, "id"));
        CHECK_EQ(rai_tstr(v, "title"), std::string("Report del 07/04/2014"));
        CHECK_EQ(rai_tstr(v, "alt_title"),
                 std::string("St 2013/14 - Report - Espresso nel caffè - "
                             "07/04/2014"));
        CHECK_EQ(rai_tstr(v, "uploader"), std::string("Rai 3"));
        CHECK_EQ(rai_tstr(v, "creator"), std::string("Rai 3"));
        CHECK_EQ(rai_tstr(v, "series"), std::string("Report"));
        CHECK_EQ(rai_tstr(v, "season"), std::string("2013/14"));
        CHECK(!v.contains("season_number"));  // int_or_none("2013/14")
        CHECK_NEAR(rai_tnum(v, "episode_number"), 5, 0.1);
        CHECK_NEAR(rai_tnum(v, "release_year"), 2024, 0.1);
        CHECK_NEAR(rai_tnum(v, "duration"), 6160, 0.1);
        CHECK_NEAR(rai_tnum(v, "timestamp"), 1396915200, 0.1);
        CHECK(v.find("is_live") && !v.find("is_live")->as_bool());
        CHECK_EQ(rai_tarr(v, "thumbnails"), size_t(2));
        CHECK_EQ(rai_tstr(rai_tat(v, "thumbnails", 0), "url"),
                 std::string("https://www.raiplay.it/dl/img/a.jpg"));
        // it: stl + derived srt + main srt; en: 1.
        const Value* subs = v.find("subtitles");
        CHECK(subs && subs->is_object());
        CHECK_EQ(rai_tarr(*subs, "it"), size_t(3));
        CHECK_EQ(rai_tstr(rai_tat(*subs, "it", 0), "ext"),
                 std::string("stl"));
        CHECK_EQ(rai_tstr(rai_tat(*subs, "it", 1), "url"),
                 std::string("https://www.raiplay.it/subs/it.srt"));
        CHECK_EQ(rai_tarr(*subs, "en"), size_t(1));
        // 4 hls (incl. _ao/_vo codec fixes) + 3 created https.
        CHECK_EQ(rai_tarr(v, "formats"), size_t(7));
        CHECK_EQ(rai_tstr(rai_tat(v, "formats", 2), "vcodec"),
                 std::string("none"));  // chunklist_b128_ao
        CHECK_EQ(rai_tstr(rai_tat(v, "formats", 3), "acodec"),
                 std::string("none"));  // chunklist_b5000_vo
        const Value& https250 = rai_tat(v, "formats", 4);
        CHECK_EQ(rai_tstr(https250, "format_id"), std::string("https-250"));
        CHECK_NEAR(rai_tnum(https250, "width"), 352, 0.1);
        CHECK_NEAR(rai_tnum(https250, "height"), 198, 0.1);
        CHECK_NEAR(rai_tnum(https250, "fps"), 25, 0.1);
        CHECK(rai_tcontains(rai_tstr(https250, "url"),
                           "overrideUserAgentRule=mp4-250"));
        const Value& https5000 = rai_tat(v, "formats", 6);
        CHECK_EQ(rai_tstr(https5000, "format_id"),
                 std::string("https-5000"));
        CHECK_NEAR(rai_tnum(https5000, "width"), 1920, 0.1);
        CHECK_NEAR(rai_tnum(https5000, "height"), 1080, 0.1);
        CHECK_EQ(rai_tstr(https5000, "vcodec"), std::string("avc1"));
    }
    // ---- RaiPlayLive (shared RaiPlay body) ----
    {
        auto ctx = rai_ctx();
        Value v = extract_url("http://www.raiplay.it/dirette/rainews24", ctx);
        CHECK_EQ(rai_tstr(v, "id"),
                 std::string("d784ad40-e0ae-4a69-aa76-37519d238a9c"));
        CHECK_EQ(rai_tstr(v, "display_id"), std::string("rainews24"));
        CHECK(v.find("is_live") && v.find("is_live")->as_bool());
        CHECK_EQ(rai_tstr(v, "uploader"), std::string("Rai News 24"));
        // Live: no created https formats.
        CHECK_EQ(rai_tarr(v, "formats"), size_t(1));
    }
    // ---- RaiPlay DRM / geo / non-http relinker ----
    {
        auto ctx = rai_ctx();
        bool drm = false;
        try {
            extract_url("https://www.raiplay.it/video/2021/06/x-"
                        "11111111-1111-4111-8111-111111111111.html",
                        ctx);
        } catch (const ExtractorError& e) {
            drm = rai_tcontains(e.what(), "DRM protected") && e.expected;
        }
        CHECK(drm);
        auto ctx2 = rai_ctx();
        bool geo = false;
        try {
            extract_url("https://www.raiplay.it/video/2021/06/x-"
                        "22222222-2222-4222-8222-222222222222.html",
                        ctx2);
        } catch (const GeoRestrictedError& e) {
            geo = e.countries.size() == 1 && e.countries[0] == "IT";
        }
        CHECK(geo);
        auto ctx3 = rai_ctx();
        Value v = extract_url("https://www.raiplay.it/video/2021/06/x-"
                              "33333333-3333-4333-8333-333333333333.html",
                              ctx3);
        CHECK_EQ(rai_tarr(v, "formats"), size_t(1));
        CHECK_EQ(rai_tstr(rai_tat(v, "formats", 0), "url"),
                 std::string("mms://example.com/stream"));
        CHECK(!v.contains("is_live"));
    }
    // ---- RaiPlayPlaylist (whole + single season) ----
    {
        auto ctx = rai_ctx();
        Value v = extract_url(
            "https://www.raiplay.it/programmi/nondirloalmiocapo/", ctx);
        CHECK_EQ(rai_tstr(v, "_type"), std::string("playlist"));
        CHECK_EQ(rai_tstr(v, "id"), std::string("nondirloalmiocapo"));
        CHECK_EQ(rai_tstr(v, "title"),
                 std::string("Non dirlo al mio capo"));
        CHECK_EQ(rai_tstr(v, "description"), std::string("A series."));
        CHECK_EQ(rai_tarr(v, "entries"), size_t(4));
        CHECK_EQ(rai_tstr(rai_tat(v, "entries", 0), "ie_key"),
                 std::string("RaiPlay"));
        CHECK_EQ(rai_tstr(rai_tat(v, "entries", 0), "id"),
                 std::string("aaaaaaaa-aaaa-4aaa-8aaa-aaaaaaaaaaaa"));
        auto ctx2 = rai_ctx();
        Value s = extract_url("https://www.raiplay.it/programmi/"
                              "nondirloalmiocapo/episodi/stagione-2/",
                              ctx2);
        CHECK_EQ(rai_tstr(s, "title"),
                 std::string("Non dirlo al mio capo - Stagione 2"));
        CHECK_EQ(rai_tarr(s, "entries"), size_t(2));
    }
    // ---- RaiPlaySound (mp3 relinker, deduped relinkers) ----
    {
        auto ctx = rai_ctx();
        Value v = extract_url(
            "https://www.raiplaysound.it/audio/2021/12/IL-RUGGITO-"
            "1ebae2a7-7cdb-42bb-842e-fe0d193e9707.html",
            ctx);
        CHECK_EQ(rai_tstr(v, "id"),
                 std::string("1ebae2a7-7cdb-42bb-842e-fe0d193e9707"));
        CHECK_EQ(rai_tstr(v, "alt_title"), std::string("Alt Title"));
        CHECK_EQ(rai_tstr(v, "uploader"), std::string("rai radio 2"));
        CHECK_EQ(rai_tstr(v, "series"),
                 std::string("Il Ruggito del Coniglio"));
        CHECK_NEAR(rai_tnum(v, "season_number"), 9, 0.1);
        CHECK_NEAR(rai_tnum(v, "duration"), 5685, 0.1);
        CHECK_NEAR(rai_tnum(v, "timestamp"), 1638316800, 0.1);
        CHECK_EQ(rai_tarr(v, "formats"), size_t(1));
        CHECK_EQ(rai_tstr(rai_tat(v, "formats", 0), "format_id"),
                 std::string("https-mp3"));
        CHECK_EQ(rai_tstr(rai_tat(v, "formats", 0), "vcodec"),
                 std::string("none"));
    }
    // ---- RaiPlaySoundLive (shared sound body, live.cards) ----
    {
        auto ctx = rai_ctx();
        Value v = extract_url("https://www.raiplaysound.it/radio2", ctx);
        CHECK_EQ(rai_tstr(v, "id"),
                 std::string("b00a50e6-f404-4af6-8f8c-ff3b9af73a44"));
        CHECK_EQ(rai_tstr(v, "display_id"), std::string("radio2"));
        CHECK_EQ(rai_tstr(v, "series"), std::string("Rai Radio 2"));
        CHECK_EQ(rai_tstr(v, "creator"), std::string("raiplaysound"));
        CHECK(v.find("is_live") && v.find("is_live")->as_bool());
        CHECK_EQ(rai_tarr(v, "formats"), size_t(1));
        CHECK_EQ(rai_tarr(v, "thumbnails"), size_t(1));
    }
    // ---- RaiPlaySoundPlaylist (whole + filtered season) ----
    {
        auto ctx = rai_ctx();
        Value v = extract_url(
            "https://www.raiplaysound.it/programmi/ilruggitodelconiglio",
            ctx);
        CHECK_EQ(rai_tstr(v, "_type"), std::string("playlist"));
        CHECK_EQ(rai_tstr(v, "title"),
                 std::string("Il Ruggito del Coniglio"));
        CHECK_EQ(rai_tstr(v, "description"), std::string("Radio series."));
        CHECK_EQ(rai_tarr(v, "entries"), size_t(1));
        CHECK_EQ(rai_tstr(rai_tat(v, "entries", 0), "ie_key"),
                 std::string("RaiPlaySound"));
        auto ctx2 = rai_ctx();
        Value s = extract_url("https://www.raiplaysound.it/programmi/"
                              "ilruggitodelconiglio/puntate/"
                              "prima-stagione-1995",
                              ctx2);
        CHECK_EQ(rai_tstr(s, "id"),
                 std::string("ilruggitodelconiglio_puntate_"
                             "prima-stagione-1995"));
        CHECK_EQ(rai_tstr(s, "title"), std::string("Prima Stagione 1995"));
        CHECK_EQ(rai_tarr(s, "entries"), size_t(1));
    }
    // ---- RaiIE video / audio / missing JSON ----
    {
        auto ctx = rai_ctx();
        Value v = extract_url(
            "https://www.raisport.rai.it/dl/raiSport/media/rassegna-stampa-"
            "04a9f4bd-b563-40cf-82a6-aad3529cb4a9.html",
            ctx);
        CHECK_EQ(rai_tstr(v, "id"),
                 std::string("04a9f4bd-b563-40cf-82a6-aad3529cb4a9"));
        CHECK_EQ(rai_tstr(v, "title"), std::string("TG PRIMO TEMPO"));
        CHECK_EQ(rai_tstr(v, "upload_date"), std::string("20140612"));
        CHECK_NEAR(rai_tnum(v, "duration"), 1758, 0.1);
        CHECK_EQ(rai_tarr(v, "thumbnails"), size_t(2));
        CHECK_EQ(rai_tarr(v, "formats"), size_t(1));
        CHECK_EQ(rai_tstr(rai_tat(v, "formats", 0), "format_id"),
                 std::string("https-1200"));
        CHECK_NEAR(rai_tnum(rai_tat(v, "formats", 0), "tbr"), 1200, 0.1);
        auto ctx2 = rai_ctx();
        Value a = extract_url(
            "https://www.rai.it/dl/RaiTV/programmi/media/ContentItem-"
            "efb17665-691c-45d5-a60c-5301333cbb0c.html",
            ctx2);
        CHECK_EQ(rai_tstr(rai_tat(a, "formats", 0), "format_id"),
                 std::string("https-mp3"));
        CHECK_EQ(rai_tstr(rai_tat(a, "formats", 0), "ext"),
                 std::string("mp3"));
        CHECK_EQ(rai_tstr(rai_tat(a, "formats", 0), "acodec"),
                 std::string("mp3"));
        auto ctx3 = rai_ctx();
        Value missing = extract_url(
            "https://www.rai.it/dl/RaiTV/programmi/media/ContentItem-"
            "99999999-9999-4999-8999-999999999999.html",
            ctx3);
        CHECK(missing.is_null());
    }
    // ---- RaiNews player_data / fallback, RaiCultura ----
    {
        auto ctx = rai_ctx();
        Value v = extract_url(
            "https://www.rainews.it/video/2024/02/membri-"
            "31e8017c-845c-43f5-9c48-245b43c3a079.html",
            ctx);
        CHECK_EQ(rai_tstr(v, "title"), std::string("News Title"));
        CHECK_EQ(rai_tstr(v, "upload_date"), std::string("20240225"));
        CHECK_EQ(rai_tstr(v, "uploader"), std::string("rainews"));
        CHECK_EQ(rai_tarr(v, "formats"), size_t(1));
        auto ctx2 = rai_ctx();
        Value old = extract_url(
            "https://www.rainews.it/dl/rainews/media/Weekend-"
            "1632c009-c843-4836-bb65-80c33084a64b.html",
            ctx2);
        CHECK_EQ(rai_tstr(old, "title"), std::string("Weekend al cinema"));
        CHECK_EQ(rai_tstr(old, "upload_date"), std::string("20161103"));
        CHECK_NEAR(rai_tnum(old, "duration"), 1758, 0.1);
        auto ctx3 = rai_ctx();
        Value c = extract_url(
            "https://www.raicultura.it/letteratura/articoli/2018/12/"
            "Alberto-05ba8775-82b5-45c5-a89d-dd955fbde1fb.html",
            ctx3);
        CHECK_EQ(rai_tstr(c, "title"),
                 std::string("Alberto Asor Rosa: Letteratura e potere"));
        CHECK_EQ(rai_tstr(c, "upload_date"), std::string("20181206"));
        CHECK_EQ(rai_tstr(c, "uploader"), std::string("raicultura"));
    }
    // ---- RaiSudtirol mp4 / m3u8 / unrecognized ----
    {
        auto ctx = rai_ctx();
        Value v = extract_url(
            "https://raisudtirol.rai.it/la/index.php?media=Ptv1619729460",
            ctx);
        CHECK_EQ(rai_tstr(v, "id"), std::string("Ptv1619729460"));
        CHECK_EQ(rai_tstr(v, "title"),
                 std::string("Euro: trasmisciun d'economia - "
                             "29-04-2021 20:51"));
        CHECK_EQ(rai_tstr(v, "series"),
                 std::string("Euro: trasmisciun d'economia"));
        CHECK_EQ(rai_tstr(v, "upload_date"), std::string("20210429"));
        CHECK_EQ(rai_tstr(v, "thumbnail"),
                 std::string("https://raisudtirol.rai.it/img/thumb.jpg"));
        CHECK_EQ(rai_tstr(v, "uploader"), std::string("raisudtirol"));
        CHECK_EQ(rai_tarr(v, "formats"), size_t(1));
        CHECK_EQ(rai_tstr(rai_tat(v, "formats", 0), "format_id"),
                 std::string("https-mp4"));
        CHECK_NEAR(rai_tnum(rai_tat(v, "formats", 0), "width"), 1024, 0.1);
        auto ctx2 = rai_ctx();
        Value k = extract_url(
            "https://raisudtirol.rai.it/it/kidsplayer.php?lang=it&"
            "media=GUGGUG_P1.smil",
            ctx2);
        CHECK_EQ(rai_tstr(k, "id"), std::string("GUGGUG_P1"));
        CHECK_EQ(rai_tstr(k, "title"),
                 std::string("GUGGUG! La Prospettiva - Die Perspektive"));
        CHECK_EQ(rai_tarr(k, "formats"), size_t(2));
        auto ctx3 = rai_ctx();
        CHECK_THROWS(extract_url(
            "https://raisudtirol.rai.it/la/index.php?media=BAD1", ctx3));
    }
}

int main() {
    test_nrk();
    test_rai();
    return test_finish("extractors_group34");
}
