// Tests for src/extractors_group65.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group65.hpp"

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
        if (has(url, "mnmedias.api.telequebec.tv"))
            return R(R"({"media":{"streamInfos":[{"source":"Brightcove","sourceId":"bc123"}],"descriptions":[{"text":"Desc"}],"product":{"titre":"Ep","episodeNo":2,"season":{"name":"S1","seasonNo":1,"serie":{"titre":"Show"}}}}})");
        if (has(url, "squat.api.telequebec.tv"))
            return R(R"({"sourceId":"456","titre":"Squat Title","description":"Desc","datePublication":"2024-01-01","container":"Show","saison":"S1","noSaison":1,"episode":3})");
        if (has(url, "telequebec.tv/emissions/"))
            return R(R"(<script>var x = {mediaId: 789};</script>)");
        if (has(url, "beacon.playback.api.brightcove.com") && has(url, "/streams/"))
            return R(R"({"data":{"stream":{"url":"bcstream1","video_provider_details":{"account_id":"999"}}}})");
        if (has(url, "beacon.playback.api.brightcove.com"))
            return R(R"({"data":{"asset":{"streams":[{"id":"s1"}],"long_description":"Desc","series_original_name":"Show","season_number":1,"original_name":"Ep","episode_number":2}}})");
        if (has(url, "bff-web-guacamole"))
            return R(R"({"playback":[{"canUse":"false","url":"https://example.com/no.aac"},{"canUse":"true","url":"https://example.com/live.aac"}]})");
        if (has(url, "globalplayer.com/live/"))
            return R(R"(<script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"station":{"id":"st1","name":"Capital","tagline":"Tag","brandLogo":"https://example.com/logo.png"}}}}</script>)");
        if (has(url, "globalplayer.com/playlists/"))
            return R(R"(<script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"playlistData":{"streamUrl":"https://example.com/pl.aac","title":"PL","description":"Desc","image":"https://example.com/t.jpg"}}}}</script>)");
        if (has(url, "globalplayer.com/podcasts/episodes/"))
            return R(R"(<script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"podcastEpisode":{"metadata":{"title":"Ep Title","description":"Desc","image":{"url":"https://example.com/t.jpg"}}}}}}</script>)");
        if (has(url, "globalplayer.com/podcasts/"))
            return R(R"(<script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"podcastInfo":{"metadata":{"title":"Pod","description":"Desc","image":{"url":"https://example.com/t.jpg"}},"blocks":[{},{"items":[{"id":"e1","title":"Ep1","description":"D","image":{"url":"https://example.com/t.jpg"}}]}]}}}}</script>)");
        if (has(url, "globalplayer.com/videos/"))
            return R(R"(<script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"videoData":{"url":"https://example.com/v.mp4","title":"Vid","description":"Desc","image":{"url":"https://example.com/t.jpg"}}}}}</script>)");
        return std::nullopt;
    };
    return make_context(fetch);
}

int main() {
    auto ctx = ctx_for();
    try {
    {
        auto info = extract_url("https://zonevideo.telequebec.tv/media/123", ctx);
        CHECK(has(strf(info, "url"), "videoId=bc123"));
        CHECK_EQ(strf(info, "series"), "Show");
        CHECK_EQ(strf(info, "episode"), "Ep");
    }
    {
        auto info = extract_url("https://squat.telequebec.tv/videos/111", ctx);
        CHECK(has(strf(info, "url"), "media/456"));
        CHECK_EQ(strf(info, "title"), "Squat Title");
    }
    {
        auto info = extract_url("https://www.telequebec.tv/emissions/show", ctx);
        CHECK(has(strf(info, "url"), "media/789"));
    }
    {
        auto info = extract_url("https://zonevideo.telequebec.tv/endirect", ctx);
        CHECK(has(strf(info, "url"), "videoId=6159095684001"));
    }
    {
        auto info = extract_url("https://video.telequebec.tv/player/222", ctx);
        CHECK(has(strf(info, "url"), "players.brightcove.net/999/"));
        CHECK_EQ(strf(info, "series"), "Show");
    }
    {
        auto info = extract_url("https://www.globalplayer.com/live/capital/london", ctx);
        CHECK_EQ(strf(info, "title"), "Capital");
        CHECK_EQ(strf(info, "url"), "https://example.com/live.aac");
    }
    {
        auto info = extract_url("https://www.globalplayer.com/playlists/pl1", ctx);
        CHECK_EQ(strf(info, "title"), "PL");
        CHECK_EQ(strf(info, "url"), "https://example.com/pl.aac");
    }
    {
        auto info = extract_url("https://www.globalplayer.com/podcasts/pod1", ctx);
        CHECK_EQ(strf(info, "title"), "Pod");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://www.globalplayer.com/podcasts/episodes/e1", ctx);
        CHECK_EQ(strf(info, "title"), "Ep Title");
        CHECK_EQ(strf(info, "url"), "https://example.com/live.aac");
    }
    {
        auto info = extract_url("https://www.globalplayer.com/videos/v1", ctx);
        CHECK_EQ(strf(info, "title"), "Vid");
        CHECK_EQ(strf(info, "url"), "https://example.com/v.mp4");
    }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group65");
}
