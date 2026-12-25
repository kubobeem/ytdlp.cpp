// Tests for src/extractors_group69.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group69.hpp"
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
        if (has(url, "playsuisse.ch/api/graphql"))
            return R(R"({"data":{"assetV2":{"id":123,"name":"Film","description":"Desc","year":"2024","contentTypes":["Drama"],"directors":["Dir"],"mainCast":["Act"],"productionCountries":["CH"],"duration":3600,"seriesName":"Series","seasonNumber":1,"episodeNumber":2,"medias":[{"type":"HLS","url":"https://example.com/ps.m3u8"}],"thumbnail16x9":{"id":"t1","url":"https://example.com/t.jpg"}}}})");
        if (has(url, "apis.naver.com"))
            return R(R"({"result":{"live":{"liveStatus":"OPENED","title":"Live Title","channelName":"Chan","channelId":"c1","description":"Desc","likeCount":42,"thumbnailImageUrl":"https://example.com/t.jpg","startTime":"2024-01-01T00:00:00+09:00"},"playbackBody":"{\"media\":[{\"path\":\"https://example.com/live.m3u8\"}]}"}})");
        if (has(url, "ceskatelevize.cz/ivysilani/ep1"))
            return R(R"(<html><head><meta property="og:site_name" content="Česká televize"><meta property="og:title" content="Show Title — Česká televize"><meta property="og:description" content="Desc"></head><body><script>getPlaylistUrl([{"type":"episode","id":"ep1"}],x)</script></body></html>)");
        if (has(url, "get-client-playlist"))
            return R(R"({"url":"https://example.com/playlist.json"})");
        if (has(url, "example.com/playlist.json"))
            return R(R"({"playlist":[{"id":"i1","title":"Ep","type":"VOD","duration":600,"previewImageUrl":"https://example.com/t.jpg","streamUrls":{"main":"https://example.com/v.m3u8?playerType=flash"},"subtitles":[{"url":"https://example.com/subs.txt"}]}]})");
        if (has(url, "example.com/subs.txt"))
            return R("1; 0 1500\nHello\n");
        if (has(url, "api.app.ertflix.gr/v1/Player/AcquireContent"))
            return R(R"({"Result":{"Success":true},"MediaFiles":[{"RoleCodename":"main","Formats":[{"Id":1,"Url":"https://example.com/ert.m3u8"}]}]})");
        if (has(url, "api.app.ertflix.gr/v1/Tile/GetSeriesDetails"))
            return R(R"({"Result":{"Success":true},"Series":{"Title":"Series","ShortDescription":"SDesc","AgeRating":"12"},"EpisodeGroups":[{"Title":"Season 1","SeasonNumber":1,"Episodes":[{"Codename":"ep1","Title":"Ep1","EpisodeNumber":1,"HasPlayableStream":true,"DurationSeconds":600}]}]})");
        if (has(url, "api.app.ertflix.gr/v2/Tile/GetTiles"))
            return R(R"({"Result":{"Success":true},"Tiles":[{"Id":"vod.123","Codename":"ep9","Title":"Tile Ep","HasPlayableStream":true}]})");
        if (has(url, "content-workspacevideo-pa.googleapis.com"))
            return R(R"({"mediaMetadata":{"title":"Drive Title","duration":"PT1M30S"},"mediaStreamingData":{"formatStreamingData":{"adaptiveTranscodes":[{"url":"https://example.com/d.mp4","itag":18,"transcodeMetadata":{"mimeType":"video/mp4","width":640,"height":360,"videoCodecString":"avc1","audioCodecString":"mp4a"}}]}},"thumbnails":[{"url":"https://example.com/t.jpg","mimeType":"image/jpeg","width":320,"height":180}],"timedTextDetails":{"timedTextBaseUrl":"https://example.com/timedtext"}})");
        if (has(url, "example.com/timedtext"))
            return R(R"(<transcript><format fmt_code="vtt"/><track lang_code="en" lang_original="English"/></transcript>)");
        if (has(url, "drive.google.com/drive/folders/"))
            return R(R"(<html><body>"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"</body></html>)");
        if (has(url, "clients6.google.com")) {
            if (has(url, "files%3F") || has(url, "openDrive"))
                return R(R"({"items":[{"id":"fileid1234567890123456789012","title":"F1"}]})");
            return R(R"({"title":"Folder Title"})");
        }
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
        auto info = extract_url("https://www.playsuisse.ch/watch/123", ctx);
        CHECK_EQ(strf(info, "title"), "Film");
        CHECK_EQ(strf(info, "location"), "CH");
        CHECK(arr_size(info, "formats") >= 1);
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
    }
    {
        auto info = extract_url("https://tv.naver.com/l/12345", ctx);
        CHECK_EQ(strf(info, "title"), "Live Title");
        CHECK_EQ(strf(info, "channel"), "Chan");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://www.ceskatelevize.cz/ivysilani/ep1", ctx);
        CHECK_EQ(strf(info, "title"), "Show Title");
        CHECK(arr_size(info, "formats") >= 1);
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->find("cs"));
    }
    for (const char* u : {"https://www.hulu.com/watch/1",
                          "https://gofile.io/d/abc",
                          "https://suno.com/song/1"}) {
        bool threw = false;
        try { extract_url(u, ctx); } catch (const std::exception&) { threw = true; }
        CHECK(threw);
    }
    {
        auto info = extract_url("ertflix:codename1", ctx);
        CHECK_EQ(strf(info, "id"), "codename1");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://www.ertflix.gr/series/ser.123", ctx);
        CHECK_EQ(strf(info, "title"), "Series");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://www.ertflix.gr/vod/vod.123", ctx);
        CHECK_EQ(strf(info, "title"), "Tile Ep");
        CHECK_EQ(strf(info, "url"), "ertflix:ep9");
    }
    {
        auto info = extract_url(
            "https://www.ert.gr/webtv/live-uni/vod/dt-uni-vod.php?f=2022/a.mp4&bgimg=/t.jpg",
            ctx);
        CHECK_EQ(strf(info, "title"), "VOD - 2022/a.mp4");
        CHECK_EQ(strf(info, "thumbnail"), "https://program.ert.gr/t.jpg");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url(
            "https://drive.google.com/file/d/abcdefghijklmnopqrstuvwxyz12", ctx);
        CHECK_EQ(strf(info, "title"), "Drive Title");
        CHECK_EQ(arr_size(info, "formats"), 1);
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->find("en"));
    }
    {
        auto info = extract_url(
            "https://drive.google.com/drive/folders/abcdefghijklmnopqrstuvwxyz12", ctx);
        CHECK_EQ(strf(info, "title"), "Folder Title");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group69");
}
