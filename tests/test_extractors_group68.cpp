// Tests for src/extractors_group68.cpp. No real site is contacted.
#include "downloader_websocket.hpp"
#include "extractor_base.hpp"
#include "extractors_group68.hpp"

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
        if (has(url, "10.com.au/api/v1/videos/playback/"))
            return R(R"({"dai":{"contentSourceId":"cs1","videoId":"vid1","authToken":"tok"}})");
        if (has(url, "10.com.au/api/v1/videos/"))
            return R(R"({"altId":"tpv123456abcde","duration":1800,"subtitle":"Ep Title","title":"Show","description":"Desc","classification":"M","tvShow":"Show","season":1,"episode":2,"published":1700000000,"imageUrl":"https://example.com/i.jpg","captionUrl":"https://example.com/c.vtt"})");
        if (has(url, "doubleclick.net"))
            return R(R"({"stream_manifest":"https://example.com/dai.m3u8"})");
        if (has(url, "10.com.au/api/shows/"))
            return R(R"({"content":[{"title":"Season 1","components":[{"title":"Episodes","tpId":"pl1","loadMoreUrl":"/api/loadmore"}]}]})");
        if (has(url, "/api/loadmore"))
            return R(R"({"items":[{"id":"e1","cardLink":"/show/ep1/tpv111111aaaaa"},{"id":"e2","cardLink":"/show/ep2/tpv222222bbbbb"}],"hasMore":false})");
        if (has(url, "playapi.mtgx.tv/v3/videos/stream/"))
            return R(R"({"streams":{"hls":"https://example.com/v.m3u8","medium":"https://example.com/v.mp4"}})");
        if (has(url, "playapi.mtgx.tv/v3/videos/"))
            return R(R"({"title":"MTG Title","description":"Desc","format_title":"Series","format_position":{"episode":3,"season":1},"_embedded":{"season":{"title":"S1"}},"duration":600,"created_at":"2024-01-01T00:00:00Z","views":{"total":42},"age_limit":12,"sami_path":"https://example.com/sub_lv.xml"})");
        if (has(url, "/api/products/vods/"))
            return R(R"({"title":"Ep","description":"Desc","duration":900,"episode":2,"season":{"number":1,"serial":{"title":"Serial","year":2024}},"images":[{"miniUrl":"https://example.com/t.jpg"}]})");
        if (has(url, "/videos/playlist"))
            return R(R"({"sources":{"HLS":[{"src":"https://example.com/home.m3u8"}]}})");
        if (has(url, "video.fc2.com/api/v3/videoplaylist/"))
            return R(R"({"playlist":{"nq":"/path/v.mp4"},"type":1})");
        if (has(url, "video.fc2.com/en/content/"))
            return R(R"(<html><head><meta property="og:image" content="https://example.com/t.jpg"><meta property="og:description" content="Desc"></head><body><h2 class="videoCnt_title">FC2 Title</h2></body></html>)");
        if (has(url, "live.fc2.com/api/memberApi"))
            return R(R"({"data":{"channel_data":{"version":"1"}}})");
        if (has(url, "getControlServer"))
            return R(R"({"status":0,"control_token":"tok","orz_raw":"orz","url":"wss://example.com/ws"})");
        if (has(url, "live.fc2.com/12345"))
            return R(R"(<html><head><meta property="og:title" content="Live Title [Uploader]"><meta property="og:description" content="Desc"></head><body></body></html>)");
        if (has(url, "newgrounds.com/portal/video/"))
            return R(R"({"author":"Author1","sources":{"720p":[{"src":"https://example.com/720.mp4"}],"360p":[{"src":"https://example.com/360.mp4"}]}})");
        if (has(url, "newgrounds.com/portal/view/"))
            return R(R"(<html><head><title>NG Title</title><meta property="og:image" content="https://example.com/t.jpg"><meta property="og:description" content="Desc"></head><body><h2 class="rated-t">T</h2><dt>Views</dt><dd>1,234</dd></body></html>)");
        if (has(url, "newgrounds.com/collection/"))
            return R(R"(<html><head><title>Collection</title></head><body><a class="item-portalsubmission" href="https://www.newgrounds.com/portal/view/111">a</a><a class="item-audiosubmission" href="https://www.newgrounds.com/audio/listen/222">b</a><a class="other" href="https://www.newgrounds.com/portal/view/333">c</a></body></html>)");
        if (has(url, "artist.newgrounds.com/movies"))
            return R(R"({"items":[["<a href=\"https://www.newgrounds.com/portal/view/444\">x</a>"]]})");
        if (has(url, "platform_users/browser/create"))
            return R(R"({"result":{"platform_uid":"uid","platform_token":"tok"}})");
        if (has(url, "callEpisode/"))
            return R(R"({"result":{"episode":{"content":{"title":"Ep1","seriesTitle":"Series","version":"5","productionProviderName":"Provider","broadcastDateLabel":"2024-01-01"}}}})");
        if (has(url, "statics.tver.jp/content/episode/"))
            return R(R"({"title":"Full","description":"Desc","no":1,"seriesID":"s1","seasonID":"se1","viewStatus":{"startAt":1700000000},"video":{"videoRefID":"bc1","accountID":"acc"},"streaks":{"videoRefID":"st1","projectID":"proj1"}})");
        if (has(url, "streaks_info_v2"))
            return R(R"({"proj1":{"api_key":{"key01":"k1"}}})");
        if (has(url, "playback.api.streaks.jp"))
            return R(R"({"media":{"hls":"https://example.com/streaks.m3u8"}})");
        if (has(url, "olympic-data.tver.jp"))
            return R(R"({"contents":{"video":{"title":"Olympic","sub_title":"Sub","channel":"Ch","description":"Desc","picture_l_url":"https://example.com/p.jpg"}}})");
        if (has(url, ".m3u8"))
            return R("#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360\nlow.m3u8\n");
        return std::nullopt;
    };
    ExtractContext ctx = make_context(fetch);
    // Scripted FC2 control socket: connect_complete, then the
    // get_hls_information response.  No real socket is touched.
    ctx.ws_connect = [](const std::string&,
                        const std::vector<std::pair<std::string,
                                                    std::string>>&)
        -> WsTextConnectionPtr {
        struct Fake : WsTextConnection {
            int step = 0;
            bool send_text(const std::string&) override { return true; }
            std::optional<std::string> recv_text() override {
                if (step++ == 0)
                    return std::string(
                        "{\"name\":\"connect_complete\",\"arguments\":{}}");
                return std::string(
                    "{\"name\":\"_response_\",\"id\":1,\"arguments\":"
                    "{\"hls\":[{\"status\":0,\"url\":\"https://example.com/"
                    "master_playlist.m3u8\"}]}}");
            }
            void close() override {}
        };
        return std::make_shared<Fake>();
    };
    return ctx;
}

int main() {
    auto ctx = ctx_for();
    try {
    {
        auto info = extract_url("https://10play.com.au/show/episodes/tpv123456abcde", ctx);
        CHECK_EQ(strf(info, "title"), "Ep Title");
        CHECK_EQ(strf(info, "series"), "Show");
        CHECK(arr_size(info, "formats") >= 1);
    }
    {
        auto info = extract_url("https://10play.com.au/show/episodes/season-1", ctx);
        CHECK_EQ(strf(info, "title"), "Season 1");
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url("https://tvplay.lv/parraides/show/12345", ctx);
        CHECK_EQ(strf(info, "title"), "MTG Title");
        CHECK(arr_size(info, "formats") >= 2);
    }
    {
        auto info = extract_url("https://play.tv3.lv/show/episode-678", ctx);
        CHECK(has(strf(info, "title"), "Serial (2024)"));
        CHECK(arr_size(info, "formats") >= 1);
        CHECK(arr_size(info, "thumbnails") >= 1);
    }
    {
        auto info = extract_url("https://video.fc2.com/en/content/abc123", ctx);
        CHECK_EQ(strf(info, "title"), "FC2 Title");
        CHECK(has(strf(info, "url"), "v.mp4"));
    }
    {
        auto info = extract_url("https://video.fc2.com/flv2.swf?i=1234567890&tl=Hello&sj=1", ctx);
        CHECK_EQ(strf(info, "url"), "fc2:1234567890");
        CHECK(has(strf(info, "thumbnail"), "thumbnail.fc2.com"));
    }
    {
        auto info = extract_url("https://live.fc2.com/12345/", ctx);
        CHECK_EQ(strf(info, "title"), "Live Title");
        CHECK_EQ(strf(info, "uploader"), "Uploader");
        CHECK(arr_size(info, "formats") >= 1);
        const Value* fmts = info.find("formats");
        CHECK(fmts && fmts->is_array() && !fmts->as_array().empty() &&
              fmts->as_array()[0].get_string("protocol") == "fc2_live");
        CHECK(fmts && !fmts->as_array().empty() &&
              !fmts->as_array()[0].get_string("fc2_ws_url").empty());
    }
    {
        auto info = extract_url("https://www.newgrounds.com/portal/view/123456", ctx);
        CHECK_EQ(strf(info, "title"), "NG Title");
        CHECK_EQ(strf(info, "uploader"), "Author1");
        CHECK_EQ(arr_size(info, "formats"), 2);
    }
    {
        auto info = extract_url("https://www.newgrounds.com/collection/abc", ctx);
        CHECK_EQ(arr_size(info, "entries"), 2);
    }
    {
        auto info = extract_url("https://artist.newgrounds.com/movies", ctx);
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    {
        auto info = extract_url("https://tver.jp/episodes/ep123", ctx);
        CHECK_EQ(strf(info, "title"), "Series Ep1");
        CHECK_EQ(strf(info, "series"), "Series");
        CHECK(arr_size(info, "formats") >= 1);
        CHECK_EQ(arr_size(info, "thumbnails"), 4);
    }
    {
        auto info = extract_url("https://tver.jp/olympic/milanocortina2026/video/play/vid1", ctx);
        CHECK_EQ(strf(info, "title"), "Olympic");
        CHECK_EQ(strf(info, "live_status"), "not_live");
    }
    } catch (const std::exception& e) {
        fprintf(stderr, "EXC: %s\n", e.what());
        return 1;
    }
    return test_finish("extractors_group68");
}
