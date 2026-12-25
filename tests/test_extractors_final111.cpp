// Tests for group111 (17 extractors). Fixtures mirror
// scripts/oracle_group111.py (25 cases); expected values from its output.
#include "extractor_base.hpp"
#include "extractors_final111.hpp"
#include <cstdio>
#include <map>
#include <memory>
#include <optional>
#include <string>
#include <vector>
#include "test_common.hpp"
#include "utils_errors.hpp"
using namespace ytdlp;
namespace {
const char* kM3u8 = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS=\"avc1.4d401e,mp4a.40.2\"\nlow.m3u8\n#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS=\"avc1.64001f,mp4a.40.2\"\nhigh.m3u8\n";
const char* kM3u8S = "#EXTM3U\n#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS=\"avc1.4d401e,mp4a.40.2\"\nonly.m3u8\n";
std::string base_of(const std::string& u) {
    size_t e = u.find_first_of("?#");
    return e == std::string::npos ? u : u.substr(0, e);
}
bool contains(const std::string& s, const std::string& n) {
    return s.find(n) != std::string::npos;
}
const char* kWeibo = R"X({"id":123456,"mblogid":"AbCdEf","text_raw":"Weibo text","attitudes_count":10,"reposts_count":2,"user":{"screen_name":"Alice","id":999,"profile_url":"/u/999"},"page_info":{"page_pic":"https://cdn.example.com/wb.jpg","media_info":{"video_title":"Weibo Title","duration":60,"video_publish_time":1700000000,"online_users_number":500,"playback_list":[{"play_info":{"url":"https://cdn.example.com/wb720.mp4","quality_desc":"720p","label":"720","mime":"video/mp4","bitrate":1500,"video_codecs":"avc1","fps":30,"width":1280,"height":720,"size":12345,"audio_codecs":"mp4a","audio_sample_rate":48000,"audio_channels":2}}]}},"topic_struct":[{"topic_title":"topic1"}]})X";
struct Router {
    std::vector<FetchRequest> log;
    std::vector<std::string> warnings;
    std::vector<std::string> screen;
    std::map<std::string, std::string> pages;
    Router() {
        pages = {
            {"https://learning.oreilly.com/library/view/course-name/course123/part1.html",
             R"X(<div data-reference-id="ref-123" data-partner-id="111" data-ui-id="222"></div>)X"},
            {"https://learning.oreilly.com/api/v1/book/course123/chapter/part1.html",
             R"X({"web_url":"https://learning.oreilly.com/library/view/course-name/course123/part1.html","natural_key":["course123","part1.html"]})X"},
            {"https://learning.oreilly.com/api/v1/book/course123/",
             R"X({"title":"Course Title","chapters":["https://learning.oreilly.com/api/v1/book/course123/chapter/part1.html","https://learning.oreilly.com/api/v1/book/course123/chapter/part2.html"]})X"},
            {"https://learning.oreilly.com/api/v1/book/empty123/",
             R"X({"title":"Empty"})X"},
            {"https://cdn.example.com/fr/master.m3u8", kM3u8},
            {"https://token.example.com/sign",
             R"X({"url":"https://cdn.example.com/fr/master.m3u8"})X"},
            {"https://www.france.tv/show/episode.html",
             R"X(<script>self.__next_f.push([1,"a:{\"options\": {\"id\": \"vid123\"}}\n"])</script>)X"},
            {"https://www.franceinfo.fr/article1",
             R"X(<iframe src="https://www.dailymotion.com/embed/video/x123abc"></iframe><iframe src="https://www.dailymotion.com/embed/video/x456def"></iframe>)X"},
            {"https://www.franceinfo.fr/article2",
             R"X(<button data-cy="francetv-player-wrapper" id="vid456"></button>)X"},
            {"https://weibo.com/tv/api/component",
             R"X({"data":{"Component_Play_Playinfo":{"mid":"AbCdEf"}}})X"},
            {"https://api.abema.io/v1/users", R"X({"token":"PLACEHOLDER"})X"},
            {"https://abema.tv/video/episode/ep123",
             R"X(<link rel="canonical" href="https://abema.tv/video/episode/ep123_s1_p2"><meta property="og:image" content="https://cdn.example.com/abema.jpg?x=1"><span class="x EpisodeTitleBlock__title">Abema Ep</span><p class="com-video-EpisodeDetailsBlock__content"><span class="y">Abema Desc</span></p><div)X"},
            {"https://api.abema.io/v1/video/programs/ep123",
             R"X({"label":{"free":true},"series":{"title":"Abema Series"},"season":{"name":"Season 1","sequence":1},"episode":{"number":2,"title":"Abema Ep","content":"Abema Desc"}})X"},
            {"https://vod-abematv.akamaized.net/program/ep123/playlist.m3u8", kM3u8S},
            {"https://abema.tv/now-on-air/news-global",
             R"X(<meta property="og:image" content="https://cdn.example.com/live.jpg">)X"},
            {"https://api.abema.io/v1/channels",
             R"X({"channels":[{"id":"news-global","playback":{"hls":"https://cdn.example.com/abema/live.m3u8"}}]})X"},
            {"https://cdn.example.com/abema/live.m3u8", kM3u8S},
            {"https://api.abema.io/v1/timetable/dataSet",
             R"X({"slots":[{"channelId":"news-global","startAt":0,"endAt":99999999999,"title":"Live Title"}]})X"},
            {"https://api.abema.io/v1/video/series/title123",
             R"X({"version":"v1","title":"Title Series","content":"Series Desc"})X"},
            {"https://archive.org/embed/item123",
             R"X(<play-av playlist='[{"orig": "movie.mp4", "artist": "Artist", "title": "Movie", "tracks": [{"kind": "subtitles", "label": "en", "file": "/download/item123/en.vtt"}]}]'></play-av>)X"},
            {"https://archive.org/metadata/item123",
             R"X({"metadata":{"identifier":"item123","title":"Archive Title","description":"<b>Archive</b> Desc","uploader":"up@example.com","creator":["Creator1"],"licenseurl":"https://example.com/license","date":"2020-01-02","publicdate":"2020-01-03 04:05:06","venue":"Venue","year":"2020"},"files":[{"name":"movie.mp4","title":"Movie File","description":"File Desc","length":"1:02:03","track":"1","album":"Album","disc":"1","year":"2020","format":"MPEG4","width":"1280","height":"720","size":"12345","source":"original"},{"name":"movie_720.mp4","original":"movie.mp4","format":"h.264","width":"1280","height":"720","size":"9999","source":"derivative"},{"name":"thumb.jpg","original":"movie.mp4","format":"Thumbnail","width":"160","size":"111"},{"name":"private.mp4","original":"movie.mp4","format":"MPEG4","private":true}],"reviews":[{"review_id":"r1","reviewer":"Bob","reviewtitle":"Great","reviewbody":"Nice","createdate":"2020-02-03 04:05:06"}]})X"},
            {"https://web.archive.org/__wb/videoinfo",
             R"X({"formats":[{"url":"https://rr.example.com/videoplayback?itag=22&clen=12345","ext":"mp4"}]})X"},
            {"https://web.archive.org/cdx/search/cdx",
             R"X([["original","mimetype","length","timestamp"],["http://i.ytimg.com/vi/abcdefghijk/default.jpg","image/jpeg","1111","20200101000000"]])X"},
            {"https://can.cbs.com/thunder/player/videoPlayerService.php",
             R"X(<?xml version="1.0"?><items><item><videoTitle>CBS Title</videoTitle><seriesTitle>CBS Series</seriesTitle><seasonNumber>2</seasonNumber><episodeNumber>3</episodeNumber><videoLength>1800000</videoLength><previewImageURL>https://cdn.example.com/cbs.jpg</previewImageURL><assetType>HLS</assetType></item><item><assetType>DASH_CENC</assetType></item></items>)X"},
            {"https://www.paramountpressexpress.com/cbs/shows/video/",
             R"X(<script>video_id = "12345", token = "PLACEHOLDER";</script><div id="vcbrightcoveplayer" data-account="999" data-player="player1" data-embed="default"></div>)X"},
            {"https://www.douyu.com/12345",
             R"X(<script>$ROOM.room_id = 12345; $ROOM.show_status = 1; function ub98484234(){}</script>)X"},
            {"http://www.douyutv.com/api/v1/room/12345",
             R"X({"data":{"show_status":"1","url":"/alice","room_name":"Live &amp; Title","show_details":"Live Desc","nickname":"Alice","room_src":"https://cdn.example.com/room.jpg"}})X"},
            {"https://v.douyu.com/show/abc123",
             R"X(<script>window.$DATA = {"ROOM": {"point_id": "point1"}, "DATA": {"content": {"title": "Show Title", "author": "Alice", "up_id": 999, "video_duration": 120, "video_pic": "https://cdn.example.com/show.jpg", "create_time": 1700000000, "view_num": 5000}, "videoTag": [{"tagName": "game"}]}};</script><script>function ub98484234(){}</script>)X"},
            {"https://v.douyu.com/api/stream/getStreamUrl",
             R"X({"data":{"thumb_video":{"super":{"url":"https://cdn.example.com/show-super.mp4"},"high":{"url":"https://cdn.example.com/show-high.m3u8"},"normal":{}}}})X"},
        };
    }
    std::optional<FetchResult> operator()(const FetchRequest& req) {
        log.push_back(req);
        std::string b = base_of(req.url);
        auto q = [&](const char* k) -> std::string {
            auto it = req.query.find(k);
            return it == req.query.end() ? "" : it->second;
        };
        std::string content;
        if (b == "https://k7.ftven.fr/videos/vid123") {
            if (q("device_type") == "desktop")
                content = R"X({"video":{"url":"https://cdn.example.com/fr/orig.m3u8","format":"hls","duration":1800,"is_live":false,"spritesheets":["https://cdn.example.com/sheet1.jpg"],"token":{"akamai":"https://token.example.com/sign"}},"meta":{"title":"France Title","pre_title":"S2 E3","additional_title":"Ep Sub","image_url":"https://cdn.example.com/fr.jpg","broadcasted_at":"2024-01-02T03:04:05Z"}})X";
            else
                content = R"X({"code":2015,"message":"DRM"})X";
        } else if (b == "https://weibo.com/ajax/statuses/show") {
            if (q("id") == "MixId")
                content = R"X({"mix_media_info":{"items":[{"type":"video","data":{"object_id":"111","media_info":{"video_title":"Weibo Title","duration":60,"video_publish_time":1700000000,"online_users_number":500,"playback_list":[{"play_info":{"url":"https://cdn.example.com/wb720.mp4","quality_desc":"720p","label":"720","mime":"video/mp4","bitrate":1500,"video_codecs":"avc1","fps":30,"width":1280,"height":720,"size":12345,"audio_codecs":"mp4a","audio_sample_rate":48000,"audio_channels":2}}]}}},{"type":"pic","data":{}}]}})X";
            else content = kWeibo;
        } else if (b == "https://weibo.com/ajax/profile/getWaterFallContent") {
            if (q("cursor") == "0")
                content = std::string("{\"data\":{\"list\":[") + kWeibo +
                          "],\"next_cursor\":123}}";
            else {
                std::string second = kWeibo;
                size_t p = second.find("123456");
                second.replace(p, 6, "654321");
                content = "{\"data\":{\"list\":[" + second +
                          "],\"next_cursor\":-1}}";
            }
        } else if (b == "https://api.abema.io/v1/video/series/title123/programs") {
            if (q("offset") == "0")
                content = R"X({"programs":[{"id":"ep123"},{"id":"ep124"}]})X";
            else content = R"X({"programs":[]})X";
        } else if (contains(req.url, "web.archive.org/web/") &&
                   contains(req.url, "youtube.com/watch")) {
            content = R"X(<html><head><title>Archived YT Title - YouTube</title><meta name="description" content="YT Desc"></head><body><script>var ytInitialPlayerResponse = {"videoDetails": {"title": "Archived YT Title", "lengthSeconds": "123", "author": "Alice", "channelId": "UC123", "shortDescription": "YT Desc"}};</script></body></html>)X";
        } else if (b == "https://link.theplatform.com/s/dJ5BDC/media/guid/2198311517/cbs123") {
            if (q("format") == "SMIL" || contains(req.url, "assetTypes"))
                content = R"X(<?xml version="1.0"?><smil xmlns="http://www.w3.org/2005/SMIL21/Language"><head><meta base="https://cdn.example.com/cbs/"/></head><body><video src="movie.mp4" system-bitrate="800000" width="640" height="360"/><param name="webVTTCaptionURL" value="https://cdn.example.com/cbs/en.vtt"/></body></smil>)X";
            else
                content = R"X({"title":"TP Title","description":"TP Desc","defaultThumbnailUrl":"https://cdn.example.com/tp.jpg","duration":1800000,"pubDate":1700000000000,"billingCode":"CBS","author":"Author","categories":[{"label":"category","name":"Drama"}],"keywords":"tag1; tag2","ratings":[{"rating":"TV-14"}],"captions":[{"src":"https://cdn.example.com/cap.vtt","lang":"en","type":"text/vtt"}]})X";
        } else if (b == "https://www.douyu.com/lapi/live/getH5Play/12345") {
            std::string data = req.data.value_or("");
            int rate = contains(data, "rate=2") ? 2 : 0;
            content = "{\"data\":{\"rate\":" + std::to_string(rate) +
                ",\"rtmp_url\":\"https://cdn.example.com/douyu/\","
                "\"rtmp_live\":\"live" + std::to_string(rate) +
                ".m3u8\",\"multirates\":[{\"rate\":0,\"name\":\"Original\","
                "\"bit\":2000},{\"rate\":2,\"name\":\"HD\",\"bit\":1000}]}}";
        } else {
            auto it = pages.find(b);
            if (it == pages.end()) return std::nullopt;
            content = it->second;
        }
        return FetchResult{content, req.url};
    }
};
std::vector<std::shared_ptr<InfoExtractor>> ies() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_final111_extractors(out);
    return out;
}
InfoExtractor* find_ie(std::vector<std::shared_ptr<InfoExtractor>>& list,
                       const std::string& key) {
    for (auto& ie : list) if (ie->ie_key() == key) return ie.get();
    return nullptr;
}
ExtractContext make_ctx(Router& r, const Value& params = Value::object({})) {
    return make_context([&r](const FetchRequest& req) { return r(req); },
                        params,
                        [&r](const std::string& m) { r.warnings.push_back(m); },
                        [&r](const std::string& m) { r.screen.push_back(m); });
}
std::string gs(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_string() ? f->as_string() : std::string("<null>");
}
double gn(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_number() ? f->as_number() : -99999;
}
size_t arr_count(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_array() ? f->as_array().size() : 0;
}
Value at(const Value& v, const char* k, size_t i) {
    const Value* f = v.find(k);
    if (!f || !f->is_array() || i >= f->as_array().size()) return Value();
    return f->as_array()[i];
}
}  // namespace
int main() {
    auto list = ies();
    CHECK_EQ(list.size(), 17u);
    const char* keys[] = {"Safari","SafariApi","SafariCourse","FranceTV",
        "FranceTVSite","FranceTVInfo","Weibo","WeiboVideo","WeiboUser",
        "AbemaTV","AbemaTVTitle","ArchiveOrg","YoutubeWebArchive","CBS",
        "ParamountPressExpress","DouyuTV","DouyuShow"};
    for (size_t i = 0; i < list.size(); ++i) {
        CHECK_EQ(list[i]->ie_key(), std::string(keys[i]));
        CHECK_EQ(list[i]->working(), std::string(keys[i]) != "CBS");
    }
    struct M { const char* key; const char* url; bool expected; };
    const M matching[] = {
        {"Safari","https://learning.oreilly.com/videos/a/b/ref-1",true},
        {"SafariApi","https://learning.oreilly.com/api/v1/book/c/chapter/p.html",true},
        {"SafariCourse","https://learning.oreilly.com/library/view/a/course123",true},
        {"FranceTV","francetv:vid123",true},
        {"FranceTVSite","https://www.france.tv/a/b.html",true},
        {"FranceTVInfo","https://www.franceinfo.fr/article1",true},
        {"Weibo","https://weibo.com/999/AbCdEf",true},
        {"WeiboVideo","https://weibo.com/tv/show/123456:0123456789abcdef0123456789abcdef",true},
        {"WeiboUser","https://weibo.com/u/999",true},
        {"AbemaTV","https://abema.tv/video/episode/ep123",true},
        {"AbemaTVTitle","https://abema.tv/video/title/title123",true},
        {"ArchiveOrg","https://archive.org/details/item123",true},
        {"YoutubeWebArchive","ytarchive:abcdefghijk",true},
        {"CBS","https://www.cbs.com/shows/show/video/cbs123/",true},
        {"ParamountPressExpress","https://www.paramountpressexpress.com/cbs/shows/video/?watch=abc123",true},
        {"DouyuTV","https://www.douyu.com/12345",true},
        {"DouyuShow","https://v.douyu.com/show/abc123",true},
        {"CBS","https://example.com/",false},
    };
    for (auto& m : matching)
        CHECK_EQ(find_ie(list, m.key)->suitable(m.url), m.expected);
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "Safari")->real_extract(
            "https://learning.oreilly.com/videos/course-name/course123/ref-123", ctx);
        CHECK_EQ(gs(info, "ie_key"), "Kaltura");
        CHECK(contains(gs(info, "url"), "wid=_1926081"));
        CHECK(contains(gs(info, "url"), "referenceId%5D=ref-123"));
        CHECK_EQ(r.log.size(), 0u);
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "Safari")->real_extract(
            "https://learning.oreilly.com/library/view/course-name/course123/part1.html", ctx);
        CHECK(contains(gs(info, "url"), "wid=_111"));
        CHECK(contains(gs(info, "url"), "uiconf_id=222"));
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "SafariApi")->real_extract(
            "https://learning.oreilly.com/api/v1/book/course123/chapter/part1.html", ctx);
        CHECK_EQ(gs(info, "url"),
                 "https://learning.oreilly.com/videos/course-name/course123/course123-part1");
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "SafariCourse")->real_extract(
            "https://learning.oreilly.com/library/view/course-name/course123", ctx);
        CHECK_EQ(gs(info, "title"), "Course Title");
        CHECK_EQ(arr_count(info, "entries"), 2u);
        CHECK_THROWS(find_ie(list, "SafariCourse")->real_extract(
            "https://learning.oreilly.com/library/view/course-name/empty123", ctx));
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "FranceTV")->real_extract("francetv:vid123", ctx);
        CHECK_EQ(gs(info, "title"), "France Title - Ep Sub");
        CHECK_EQ(gs(info, "series"), "France Title");
        CHECK_EQ(gn(info, "season_number"), 2);
        CHECK_EQ(gn(info, "episode_number"), 3);
        CHECK_EQ(gn(info, "timestamp"), 1704164645);
        CHECK_EQ(arr_count(info, "formats"), 3u);
        CHECK_EQ(gs(at(info, "formats", 0), "format_id"), "hls-800");
        CHECK_EQ(gs(at(info, "formats", 2), "format_id"), "spritesheets");
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "FranceTVSite")->real_extract(
            "https://www.france.tv/show/episode.html", ctx);
        CHECK_EQ(gs(info, "id"), "vid123");
        CHECK(contains(gs(info, "url"), "francetv:vid123#"));
        CHECK(contains(gs(info, "url"), "www.france.tv"));
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "FranceTVInfo")->real_extract(
            "https://www.franceinfo.fr/article1", ctx);
        CHECK_EQ(arr_count(info, "entries"), 2u);
        CHECK_EQ(gs(at(info, "entries", 0), "ie_key"), "Dailymotion");
        CHECK(contains(gs(at(info, "entries", 0), "url"), "x123abc"));
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "FranceTVInfo")->real_extract(
            "https://www.franceinfo.fr/article2", ctx);
        CHECK_EQ(gs(info, "id"), "vid456");
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "Weibo")->real_extract(
            "https://weibo.com/999/AbCdEf", ctx);
        CHECK_EQ(gs(info, "id"), "123456");
        CHECK_EQ(gs(info, "title"), "Weibo Title");
        CHECK_EQ(gs(info, "uploader_url"), "https://weibo.com/u/999");
        CHECK_EQ(arr_count(info, "formats"), 1u);
        CHECK_EQ(gs(at(info, "formats", 0), "format_id"), "720");
        CHECK_EQ(gn(at(info, "formats", 0), "tbr"), 1500);
        CHECK_EQ(gs(at(info, "_old_archive_ids", 0), "x"), "<null>");
        CHECK_EQ(at(info, "_old_archive_ids", 0).as_string(),
                 "weibomobile 123456");
        CHECK_EQ(arr_count(info, "tags"), 1u);
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "Weibo")->real_extract(
            "https://weibo.com/999/MixId", ctx);
        CHECK_EQ(arr_count(info, "entries"), 1u);
        CHECK_EQ(gs(at(info, "entries", 0), "id"), "111");
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "WeiboVideo")->real_extract(
            "https://weibo.com/tv/show/123456:0123456789abcdef0123456789abcdef", ctx);
        CHECK_EQ(gs(info, "url"), "https://weibo.com/0/AbCdEf");
        CHECK(contains(r.log[0].data.value_or(""), "Component_Play_Playinfo"));
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "WeiboUser")->real_extract(
            "https://weibo.com/u/999", ctx);
        CHECK_EQ(arr_count(info, "entries"), 2u);
        CHECK_EQ(gs(info, "uploader"), "Alice");
        CHECK(contains(gs(info, "title"), "Alice"));
    }
    {
        Router r;
        auto ctx = make_ctx(r, Value::object({{"noplaylist", Value(true)}}));
        Value info = find_ie(list, "WeiboUser")->real_extract(
            "https://weibo.com/u/999?tabtype=newVideo&layerid=AbCdEf", ctx);
        CHECK_EQ(gs(info, "url"), "https://weibo.com/999/AbCdEf");
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "AbemaTV")->real_extract(
            "https://abema.tv/video/episode/ep123", ctx);
        CHECK_EQ(gs(info, "title"), "Abema Ep");
        CHECK_EQ(gs(info, "series"), "Abema Series");
        CHECK_EQ(gn(info, "season_number"), 1);
        CHECK_EQ(gn(info, "episode_number"), 2);
        CHECK_EQ(gs(info, "availability"), "public");
        CHECK_EQ(arr_count(info, "formats"), 1u);
        CHECK_EQ(gs(at(info, "thumbnails", 0), "url"),
                 "https://cdn.example.com/abema.jpg");
        // token placeholder header, no secret material
        bool saw_auth = false;
        for (auto& req : r.log) {
            auto it = req.headers.find("Authorization");
            if (it != req.headers.end()) {
                saw_auth = true;
                CHECK_EQ(it->second, "Bearer PLACEHOLDER");
            }
        }
        CHECK(saw_auth);
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "AbemaTV")->real_extract(
            "https://abema.tv/now-on-air/news-global", ctx);
        CHECK_EQ(gs(info, "title"), "Live Title");
        CHECK(info.find("is_live") && info.find("is_live")->as_bool());
        CHECK_EQ(r.warnings.size(), 3u);
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "AbemaTVTitle")->real_extract(
            "https://abema.tv/video/title/title123", ctx);
        CHECK_EQ(gs(info, "title"), "Title Series");
        CHECK_EQ(arr_count(info, "entries"), 2u);
        CHECK_EQ(gs(at(info, "entries", 1), "url"),
                 "https://abema.tv/video/episode/ep124");
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "ArchiveOrg")->real_extract(
            "https://archive.org/details/item123", ctx);
        CHECK_EQ(gs(info, "id"), "item123");
        CHECK_EQ(gs(info, "title"), "Archive Title");
        CHECK_EQ(gs(info, "description"), "Archive Desc");
        CHECK_EQ(gs(info, "release_date"), "20200102");
        CHECK_EQ(gn(info, "timestamp"), 1578024306);
        CHECK_EQ(arr_count(info, "formats"), 2u);
        CHECK_EQ(arr_count(info, "thumbnails"), 1u);
        CHECK_EQ(gn(at(info, "thumbnails", 0), "height"), 160);
        CHECK_EQ(gs(info, "track"), "Movie");
        CHECK_EQ(gn(info, "duration"), 3723);
        const Value* en = info.find("en");
        CHECK(en && contains(gs(*en, "url"), "en.vtt"));
        CHECK_EQ(arr_count(info, "comments"), 1u);
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "ArchiveOrg")->real_extract(
            "https://archive.org/details/item123/movie.mp4", ctx);
        CHECK_EQ(gs(info, "id"), "item123/movie.mp4");
        CHECK_EQ(gs(info, "title"), "Movie File");
        CHECK_EQ(gs(info, "uploader"), "up@example.com");
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "YoutubeWebArchive")->real_extract(
            "ytarchive:abcdefghijk", ctx);
        CHECK_EQ(gs(info, "title"), "Archived YT Title");
        CHECK_EQ(gs(info, "channel_id"), "UC123");
        CHECK_EQ(gn(info, "duration"), 123);
        CHECK_EQ(arr_count(info, "thumbnails"), 1u);
        CHECK(contains(gs(at(info, "thumbnails", 0), "url"),
                       "20200101000000if_"));
        CHECK_EQ(arr_count(info, "formats"), 1u);
        CHECK_EQ(gs(at(info, "formats", 0), "format_id"), "22");
        CHECK_EQ(gn(at(info, "formats", 0), "width"), 1280);
        CHECK_EQ(gn(at(info, "formats", 0), "filesize"), 12345);
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "CBS")->real_extract(
            "https://www.cbs.com/shows/show/video/cbs123/", ctx);
        CHECK_EQ(gs(info, "id"), "cbs123");
        CHECK_EQ(gs(info, "title"), "CBS Title");
        CHECK_EQ(gs(info, "episode"), "TP Title");
        CHECK_EQ(gs(info, "series"), "CBS Series");
        CHECK_EQ(gn(info, "season_number"), 2);
        CHECK_EQ(gn(info, "duration"), 1800);
        CHECK_EQ(gn(info, "age_limit"), 14);
        CHECK_EQ(arr_count(info, "tags"), 2u);
        CHECK_EQ(arr_count(info, "formats"), 1u);
        CHECK(contains(gs(at(info, "formats", 0), "url"), "movie.mp4"));
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->find("en"));
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "ParamountPressExpress")->real_extract(
            "https://www.paramountpressexpress.com/cbs/shows/yt-video/?watch=abcdefghijk", ctx);
        CHECK_EQ(gs(info, "ie_key"), "Youtube");
        CHECK_EQ(gs(info, "url"), "abcdefghijk");
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "ParamountPressExpress")->real_extract(
            "https://www.paramountpressexpress.com/cbs/shows/video/?watch=abc123", ctx);
        CHECK_EQ(gs(info, "ie_key"), "BrightcoveNew");
        CHECK(contains(gs(info, "url"), "players.brightcove.net/999/player1_default"));
        CHECK(contains(gs(info, "url"), "PLACEHOLDER"));
    }
    {
        Router r;
        auto ctx = make_ctx(r, Value::object({
            {"douyu_time", Value("1700000000")}}));
        Value info = find_ie(list, "DouyuTV")->real_extract(
            "https://www.douyu.com/12345", ctx);
        CHECK_EQ(gs(info, "id"), "12345");
        CHECK_EQ(gs(info, "title"), "Live & Title");
        CHECK_EQ(gs(info, "display_id"), "alice");
        CHECK_EQ(arr_count(info, "formats"), 2u);
        std::fprintf(stderr, "douyu formats: %s / %s\n",
                     gs(at(info, "formats", 0), "format").c_str(),
                     gs(at(info, "formats", 1), "format").c_str());
        CHECK_EQ(gs(at(info, "formats", 1), "format"), "HD");
        CHECK_EQ(gn(at(info, "formats", 1), "quality"), -9998);
        CHECK(contains(r.log[2].data.value_or(""), "sign=PLACEHOLDER"));
    }
    {
        Router r; auto ctx = make_ctx(r);
        Value info = find_ie(list, "DouyuShow")->real_extract(
            "https://v.douyu.com/show/abc123", ctx);
        CHECK_EQ(gs(info, "title"), "Show Title");
        CHECK_EQ(arr_count(info, "formats"), 2u);
        CHECK_EQ(gs(at(info, "formats", 0), "format_id"), "super");
        CHECK_EQ(gn(at(info, "formats", 0), "width"), 1920);
        CHECK_EQ(arr_count(info, "tags"), 1u);
        CHECK_EQ(r.screen.size(), 1u);
    }
    return test_finish("extractors_group111");
}
