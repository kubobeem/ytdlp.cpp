// Tests for src/extractors_group45.cpp. No real site is contacted.
#include "extractor_base.hpp"
#include "extractors_group45.hpp"

#include <string>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8 = R"G45(#EXTM3U
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720
high.m3u8
)G45";
static bool sw(const std::string& s, const std::string& p) { return s.rfind(p, 0) == 0; }
static bool has(const std::string& s, const std::string& p) {
    return s.find(p) != std::string::npos;
}
static std::string strf(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_string() ? f->as_string() : std::string("<null>");
}
static double numf(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_number() ? f->as_number() : -99999;
}
static int arr_size(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_array() ? static_cast<int>(f->as_array().size()) : -1;
}
static const Value& entry_at(const Value& v, int i) {
    return v.find("entries")->as_array()[i];
}

static ExtractContext ctx_for() {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        auto R = [&](const char* body) { return FetchResult{body, url}; };
        if (has(url, ".m3u8")) return R(kM3u8);
        if (sw(url, "https://example.com/wp-playlist"))
            return R(R"(<html><body><script class="wp-playlist-script" type="application/json">{"tracks":[{"src":"https://cdn.example.com/song.mp3","title":"Song","thumb":{"src":"https://cdn.example.com/t.jpg"},"meta":{"album":"Alb","artist":"Art","genre":"Rock","length_formatted":"3:30"},"description":"desc","dimensions":{"original":{"height":720,"width":1280}}}]}</script></body></html>)");
        if (sw(url, "https://example.com/wp-mini"))
            return R(R"(<html><body><script>function initializeMiniAudioPlayer(){ jQuery("a[href*='.mp3'] ,a[href*='.m4a']").mb_miniPlayer(); }</script><a href="https://cdn.example.com/a.mp3">Track A</a><a href="https://cdn.example.com/b.txt">No</a></body></html>)");
        if (sw(url, "https://example.com/detik"))
            return R(R"(<html><head><meta property="og:title" content="Detik Title"><meta name="video_id" content="dtk1"><meta name="duration" content="95"><meta name="dtk:publishdateunix" content="1700000000000"><meta name="keywords" content="a,b"></head><body><script src="https://cdn.detik.net.id/detikVideo.js">{videoUrl:"https://cdn.example.com/detik/master.m3u8",imageUrl:"https://cdn.example.com/d.jpg"}</script></body></html>)");
        if (sw(url, "https://api.kinghub.vn/"))
            return R(R"({"title":"Kenh Title","author":"Author","duration":"2:00","uploadtime":"2024-01-01 10:00:00","views":500})");
        if (sw(url, "https://kenh14cdn.com/video.mp4.json"))
            return R(R"({"hls":"https://cdn.example.com/kenh/master.m3u8"})");
        if (sw(url, "https://video.kenh14.vn/playlist/"))
            return R(R"(<html><head><meta property="og:image" content="https://cdn.example.com/p.jpg?x=1"></head><body><div class="category-detail"><div class="name">Playlist Name</div><div class="description">Playlist Desc</div></div><div class="video-item" data-id="111"></div><div class="video-item" data-id="222"></div></body></html>)");
        if (sw(url, "https://video.kenh14.vn/"))
            return R(R"(<html><head><meta property="og:title" content="OG Title"><meta name="keywords" content="x;y"></head><body><div type="VideoStream" data-vid="kenh14cdn.com/video.mp4" data-thumb="https://cdn.example.com/k.jpg"></div></body></html>)");
        if (sw(url, "https://api.sporteurope.tv/api/web/personal/asset-token/"))
            return R(R"({"token":"tok123"})");
        if (sw(url, "https://api.sporteurope.tv/api/stateless/"))
            return R(R"({"id":"asset1","title":"Match","description":"desc","profile":{"name":"Chan","id":"p1","slug":"chan"},"currently_live":false,"was_live":true,"videos":[{"id":"v1","type":"mux_vod","src":"play1","duration":3600,"created_at":"2024-01-01T10:00:00Z"}]})");
        if (sw(url, "https://eu3-prod-direct.eurosport.com/token"))
            return R(R"({"data":{"attributes":{"token":"etok"}}})");
        if (sw(url, "https://eu3-prod-direct.eurosport.com/playback/"))
            return R(R"({"data":{"id":"euro1","attributes":{"streaming":{"hls":{"url":"https://cdn.example.com/euro/master.m3u8"}}}}})");
        if (sw(url, "https://www.eurosport.com/"))
            return R(R"(<html><head><meta property="og:title" content="Euro Title"><meta property="og:description" content="Euro desc"></head></html>)");
        if (sw(url, "https://www.br.de/nachrichten/video-123.html"))
            return R(R"(<html><script>return BRavFramework.register(BRavFramework('avPlayer_12345678-1234-1234-1234-123456789abc').setup({dataURL:'/media/video.xml'});</script></html>)");
        if (sw(url, "https://www.br.de/media/video.xml"))
            return R(R"(<root><video externalId="br1"><title>BR Title</title><duration>1:30</duration><desc>BR desc</desc><permalink>https://www.br.de/x</permalink><author>BR Author</author><broadcastDate>02.01.2024</broadcastDate><assets><asset type="MP4"><downloadUrl>https://cdn.example.com/br.mp4</downloadUrl><mediaType>mp4</mediaType><frameWidth>1280</frameWidth><frameHeight>720</frameHeight></asset></assets><teaserImage><variants><variant><url>/img/small.jpg</url><width>320</width><height>180</height></variant><variant><url>/img/big.jpg</url><width>1280</width><height>720</height></variant></variants></teaserImage></video></root>)");
        if (sw(url, "https://www.lrt.lt/mediateka/tiesiogiai/"))
            return R(R"(<html><head><meta property="og:title" content="LRT Live"></head><body>{\"get_streams_url\":\"https://www.lrt.lt/streams.json\"}</body></html>)");
        if (sw(url, "https://www.lrt.lt/streams.json"))
            return R(R"({"response":{"data":{"content_1":"https://cdn.example.com/lrt/master.m3u8","other":"x"}}})");
        if (sw(url, "https://www.lrt.lt/mediateka/irasas/"))
            return R(R"(<html><head><link rel="canonical" href="/mediateka/irasas/123"></head></html>)");
        if (sw(url, "https://www.lrt.lt/servisai/stream_url/vod/media_info/"))
            return R(R"({"id":123,"title":"LRT VOD","content":"<p>desc</p>","date":"2024.01.02","tags":[{"name":"tag1"}],"playlist_item":{"title":"jw","sources":[{"file":"https://cdn.example.com/lrtvod/master.m3u8"}]}})");
        if (sw(url, "https://www.lrt.lt/rest-api/media"))
            return R(R"({"title":"LRT Radio","content":"<p>rdesc</p>","date":"2024.01.03","tags":[{"name":"rtag"}],"playlist_item":{"file":"https://cdn.example.com/lrtradio/master.m3u8","category":"cat","image":"/img/r.jpg"}})");
        return std::nullopt;
    };
    return make_context(fetch);
}

int main() {
    auto ctx = ctx_for();
    std::vector<std::shared_ptr<InfoExtractor>> group;
    register_group45_extractors(group);
    CHECK_EQ(static_cast<int>(group.size()), 12);
    {
        auto info = group[0]->real_extract("https://example.com/wp-playlist", ctx);
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(strf(entry_at(info, 0), "title"), "Song");
        CHECK_NEAR(numf(entry_at(info, 0), "duration"), 210, 0.001);
        CHECK_EQ(strf(entry_at(info, 0), "artist"), "Art");
    }
    {
        auto info = group[1]->real_extract("https://example.com/wp-mini", ctx);
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(strf(entry_at(info, 0), "title"), "Track A");
    }
    {
        auto info = extract_url(
            "https://www.foodnetwork.com/videos/some-show-12345", ctx);
        CHECK(has(strf(info, "url"), "2433005105/12345"));
        CHECK_EQ(strf(info, "ie_key"), "ThePlatform");
    }
    {
        auto info = group[3]->real_extract("https://example.com/detik", ctx);
        CHECK_EQ(strf(info, "id"), "dtk1");
        CHECK_EQ(strf(info, "title"), "Detik Title");
        CHECK_NEAR(numf(info, "duration"), 95, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1700000000, 0.001);
        CHECK(arr_size(info, "formats") >= 2);
    }
    {
        auto info = extract_url("https://video.kenh14.vn/video/test-999.chn", ctx);
        CHECK_EQ(strf(info, "id"), "999");
        CHECK_EQ(strf(info, "title"), "Kenh Title");
        CHECK_EQ(strf(info, "uploader"), "Author");
        CHECK(arr_size(info, "formats") >= 3);
        CHECK_EQ(arr_size(info, "tags"), 2);
    }
    {
        auto info = extract_url("https://video.kenh14.vn/playlist/test-555.chn", ctx);
        CHECK_EQ(strf(info, "title"), "Playlist Name");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK(has(strf(entry_at(info, 0), "url"), "video-111.chn"));
    }
    {
        auto info = extract_url("https://sporteurope.tv/chan/match-1", ctx);
        CHECK_EQ(strf(info, "title"), "Match");
        CHECK_EQ(strf(info, "channel"), "Chan");
        CHECK(arr_size(info, "formats") >= 2);
        CHECK(has(strf(info.find("formats")->as_array()[0], "manifest_url"), "token=tok123"));
    }
    {
        auto info = extract_url(
            "https://www.eurosport.com/football/news_sto123_vid456.shtml", ctx);
        CHECK_EQ(strf(info, "id"), "euro1");
        CHECK_EQ(strf(info, "title"), "Euro Title");
        CHECK(arr_size(info, "formats") >= 2);
    }
    {
        auto info = extract_url("https://www.br.de/nachrichten/video-123.html", ctx);
        CHECK_EQ(strf(info, "id"), "br1");
        CHECK_EQ(strf(info, "title"), "BR Title");
        CHECK_EQ(strf(info, "upload_date"), "20240102");
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK(has(strf(info.find("thumbnails")->as_array()[0], "url"), "big.jpg"));
    }
    {
        auto info = extract_url("https://www.lrt.lt/mediateka/tiesiogiai/lrt-tv", ctx);
        CHECK_EQ(strf(info, "title"), "LRT Live");
        CHECK(arr_size(info, "formats") >= 2);
    }
    {
        auto info = extract_url("https://www.lrt.lt/mediateka/irasas/123", ctx);
        CHECK_EQ(strf(info, "id"), "123");
        CHECK_EQ(strf(info, "title"), "LRT VOD");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://www.lrt.lt/radioteka/irasas/456/show", ctx);
        CHECK_EQ(strf(info, "title"), "LRT Radio");
        CHECK_EQ(strf(info, "thumbnail"), "https://www.lrt.lt/img/r.jpg");
        CHECK(arr_size(info, "formats") >= 2);
    }
    return test_finish("extractors_group45");
}
