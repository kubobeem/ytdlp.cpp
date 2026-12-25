// Tests for src/extractors_group31.cpp (niconico.py / npo.py).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group31.py; expected values are from running it
// against upstream yt-dlp (33 cases; niconico-live is the documented
// WebSocket deviation, so it is checked as an error here).
#include "extractor_base.hpp"
#include "extractors_group31.hpp"

#include <string>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G31(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G31";
static const char* kMpd = R"G31(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>)G31";
static const char* kIsm = R"G31(<?xml version="1.0" encoding="utf-8"?>
<SmoothStreamingMedia MajorVersion="2" MinorVersion="0" Duration="600000000" TimeScale="10000000">
  <StreamIndex Type="video" Url="QualityLevels({bitrate})/Fragments(video={start time})" Name="video" Language="und">
    <QualityLevel Index="0" Bitrate="1500000" FourCC="H264" MaxWidth="1280" MaxHeight="720" CodecPrivateData="000000016764001f"/>
    <QualityLevel Index="1" Bitrate="800000" FourCC="H264" MaxWidth="640" MaxHeight="360" CodecPrivateData="000000016764001e"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
  <StreamIndex Type="audio" Url="QualityLevels({bitrate})/Fragments(audio={start time})" Name="audio" Language="en">
    <QualityLevel Index="0" Bitrate="128000" FourCC="AACL" SamplingRate="48000" Channels="2" CodecPrivateData="1190"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
</SmoothStreamingMedia>)G31";

// ---- niconico ----
static const char* kNicoMaster = R"G31(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=192000,CODECS="mp4a.40.2",NAME="audio-aac-192kbps"
audio-aac-192kbps.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=64000,CODECS="mp4a.40.2",NAME="audio-aac-64kbps"
audio-aac-64kbps.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",NAME="video-h264-720p"
video-h264-720p.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2",NAME="video-h264-360p"
video-h264-360p.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2600000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",NAME="video-h264-720p-dup"
video-h264-720p.m3u8
)G31";
static const char* kNicoApi = R"G31({"meta": {"status": 200}, "data": {"video": {"id": "sm12345678", "title": "Nico Title", "description": "<p>Hello <b>world</b></p>", "duration": 219, "registeredAt": "2009-10-26T18:33:22+09:00", "count": {"view": 12345, "comment": 678, "like": 90}, "thumbnail": {"url": "https://cdn.example.com/nico/thumb-640x360.jpg", "middleUrl": "https://cdn.example.com/nico/thumb-middle.jpg", "largeUrl": "https://cdn.example.com/nico/thumb-1280x720.jpg", "player": "https://cdn.example.com/nico/thumb-player.jpg", "ogp": "https://cdn.example.com/nico/thumb-ogp.jpg", "short": "https://cdn.example.com/nico/thumb-short.jpg", "broken": "not a url"}}, "genre": {"label": "ゲーム"}, "tag": {"items": [{"name": "tag1"}, {"name": "tag2"}, {"name": null}]}, "channel": {"name": "Channel Name", "id": "ch123"}, "payment": {"video": {"isPpv": false, "isAdmission": false, "isPremium": false, "isContinuationBenefit": false}}, "media": {"domand": {"videos": [{"id": "video-h264-720p", "isAvailable": true, "qualityLevel": 5}, {"id": "video-h264-360p", "isAvailable": true, "qualityLevel": 3}, {"id": "video-h264-1080p", "isAvailable": false, "qualityLevel": 6}], "audios": [{"id": "audio-aac-192kbps", "isAvailable": true, "bitRate": 192000, "samplingRate": 48000, "qualityLevel": 2}, {"id": "audio-aac-64kbps", "isAvailable": true, "bitRate": 64000, "samplingRate": 44100, "qualityLevel": 1}], "accessRightKey": "access-key-123"}}, "client": {"watchTrackId": "track-123"}, "comment": {"nvComment": {"server": "https://nvcomment.example.com", "params": {"targets": [{"id": "1"}]}, "threadKey": "thread-key-123"}}}})G31";
static const char* kNicoPremium = R"G31({"meta": {"status": 200}, "data": {"video": {"id": "sm99999999", "title": "Premium", "duration": 10}, "payment": {"video": {"isPremium": true}}, "media": {"domand": {"videos": [], "audios": []}}}})G31";
static const char* kNicoNotFound = R"G31({"meta": {"status": 404, "errorCode": "NOT_FOUND"}, "data": {"reasonCode": "RIGHT_HOLDER_DELETE_VIDEO"}})G31";
static const char* kNicoGeo = R"G31({"meta": {"status": 403, "errorCode": "FORBIDDEN"}, "data": {"reasonCode": "DOMESTIC_VIDEO"}})G31";
static const char* kNicoScheduled = R"G31({"meta": {"status": 403, "errorCode": "FORBIDDEN"}, "data": {"reasonCode": "HIDDEN_VIDEO", "publishScheduledAt": "2030-01-01T00:00:00+09:00"}})G31";
static const char* kNicoAccess = R"G31({"data": {"contentUrl": "https://cdn.example.com/nico/master.m3u8"}})G31";
static const char* kNicoComments = R"G31({"data": {"voltageZone": {"heatmap": [0, 5, 10, 5]}, "threads": [{"comments": [{"id": 1, "body": "hi"}]}, {"comments": [{"id": 2, "body": "yo"}]}]}})G31";
static const char* kNicoMylist = R"G31({"data": {"mylist": {"name": "My List", "description": "List description", "owner": {"name": "List Owner", "id": "805442"}, "items": [{"video": {"id": "sm111", "title": "First", "shortDescription": "Desc sm111", "duration": 100, "count": {"view": 1000, "comment": 10}, "thumbnail": {"nHdUrl": "https://cdn.example.com/nico/sm111-nhd.jpg", "largeUrl": "https://cdn.example.com/nico/sm111-large.jpg", "url": "https://cdn.example.com/nico/sm111.jpg"}, "owner": {"name": "Owner Name", "id": "111"}}}, {"video": {"id": "", "title": "Skip me"}}, {"id": "sm333", "title": "Third", "shortDescription": "Desc sm333", "duration": 300, "count": {"view": 3000, "comment": 30}, "thumbnail": {"url": "https://cdn.example.com/nico/sm333.jpg"}, "owner": {"id": "333", "user": {"nickname": "Nick Name"}}}]}}})G31";
static const char* kNicoSeries = R"G31({"data": {"detail": {"title": "Series Title", "description": "Series description", "owner": {"name": "Series Owner", "id": "44113208"}}, "items": [{"video": {"id": "sm444", "title": "Series First", "shortDescription": "Desc sm444", "duration": 100, "count": {"view": 1000, "comment": 10}, "thumbnail": {"nHdUrl": "https://cdn.example.com/nico/sm444-nhd.jpg", "largeUrl": "https://cdn.example.com/nico/sm444-large.jpg", "url": "https://cdn.example.com/nico/sm444.jpg"}, "owner": {"name": "Owner Name", "id": "111"}}}]}})G31";
static const char* kNicoHistory = R"G31({"data": {"owner": {"name": "History Owner", "id": "999"}, "items": [{"video": {"id": "sm555", "title": "History First", "shortDescription": "Desc sm555", "duration": 100, "count": {"view": 1000, "comment": 10}, "thumbnail": {"nHdUrl": "https://cdn.example.com/nico/sm555-nhd.jpg", "largeUrl": "https://cdn.example.com/nico/sm555-large.jpg", "url": "https://cdn.example.com/nico/sm555.jpg"}, "owner": {"name": "Owner Name", "id": "111"}}}]}})G31";
static const char* kNicoLikes = R"G31({"data": {"owner": {"name": "Likes Owner", "id": "888"}, "items": [{"video": {"id": "sm666", "title": "Likes First", "shortDescription": "Desc sm666", "duration": 100, "count": {"view": 1000, "comment": 10}, "thumbnail": {"nHdUrl": "https://cdn.example.com/nico/sm666-nhd.jpg", "largeUrl": "https://cdn.example.com/nico/sm666-large.jpg", "url": "https://cdn.example.com/nico/sm666.jpg"}, "owner": {"name": "Owner Name", "id": "111"}}}]}})G31";
static const char* kNicoUserP1 = R"G31({"data": {"totalCount": 3, "items": [{"essential": {"id": "sm777"}}, {"essential": {"id": "sm888"}}]}})G31";
static const char* kNicoUserP2 = R"G31({"data": {"totalCount": 3, "items": [{"essential": {"id": "sm999"}}]}})G31";

static std::string search_page(std::initializer_list<const char*> ids) {
    std::string out = "<html><body>";
    for (const char* id : ids) out += std::string("<div data-video-id=\"") + id + "\"></div>";
    return out + "</body></html>";
}

// Live embedded-data page: data-props JSON, HTML-escaped like oracle.
static std::string live_page() {
    std::string json =
        "{\"program\": {\"title\": \"Live Title\", \"description\": \"<p>Live <b>description</b></p>\", "
        "\"thumbnail\": {\"main\": {\"1280x720\": \"https://cdn.example.com/live/thumb.jpg?image=png\"}, "
        "\"sub\": \"https://cdn.example.com/live/sub-640x360.jpg\"}, \"openTime\": 1608803400, "
        "\"statistics\": {\"watchCount\": 5000, \"commentCount\": 250}, "
        "\"supplier\": {\"name\": \"Supplier Name\"}, \"stream\": {\"maxQuality\": \"super_high\"}}, "
        "\"socialGroup\": {\"name\": \"Live Channel\", \"id\": \"ch2640322\", "
        "\"socialGroupPageUrl\": \"https://ch.nicovideo.jp/channel/ch2640322\"}, "
        "\"site\": {\"frontendId\": 9, \"relive\": {\"webSocketUrl\": \"wss://example.com/ws?token=abc\"}}}";
    std::string esc;
    for (char c : json) {
        if (c == '&') esc += "&amp;";
        else if (c == '"') esc += "&quot;";
        else if (c == '<') esc += "&lt;";
        else if (c == '>') esc += "&gt;";
        else esc += c;
    }
    return "<html><head><meta property=\"og:title\" content=\"OG Live Title\"></head><body>"
           "<script id=\"embedded-data\" data-props=\"" + esc +
           "\"></script></body></html>";
}
static const char* kLiveErrorPage =
    "<html><body><div class=\"message\">This live has ended</div></body></html>";
static const char* kChannelPage =
    "<html><head><meta property=\"og:site_name\" content=\"Channel Site Name\"></head><body>"
    "<div class=\"channel_name\"><a href=\"/higurashianime\">Channel Name</a></div>"
    "<a class=\"watchLink\" href=\"https://www.nicovideo.jp/watch/sm111\">one</a>"
    "<a class=\"watchLink\" href=\"https://www.nicovideo.jp/watch/sm222\">two</a>"
    "</body></html>";

// ---- npo ----
static const char* kNpoPlayer = R"G31({"token": "token-123", "embedUrl": "https://embed.example.com/npo/embed"})G31";
static const char* kNpoPlayerNoEmbed = R"G31({"token": "token-456"})G31";
static const char* kNpoEmbedPage = R"G31(<html><body><script>var video = {"episodeTitle": "Episode Title", "description": "Episode description", "still_image_url": "https://cdn.example.com/npo/still.jpg", "orig_image_url": "https://cdn.example.com/npo/orig.jpg", "duration": 2658, "broadcastDate": "2013-02-25T20:39:00", "channel": "NED3", "title": "Series Title", "episodeNumber": 8, "subtitles": [{"src": "https://cdn.example.com/npo/subs-nl.vtt", "language": "nl"}, {"src": "https://cdn.example.com/npo/subs-en.vtt", "language": "en"}, {"src": null, "language": "fr"}, {"src": "https://cdn.example.com/npo/subs-default.vtt"}]};</script></body></html>)G31";
static const char* kNpoLivePage =
    "<html><body><div media-id=\"LI_NL1_4188102\"></div></body></html>";
static const char* kNpoRadioPage =
    "<html><body><div data-channel='NPO Radio 1' "
    "data-streams='{\"url\": \"https://cdn.example.com/npo/radio1.mp3\", "
    "\"codec\": \"mp3\"}'></div></body></html>";
static const char* kNpoRadioFragmentPage =
    "<html><body><a href=\"/radio/radio-5/fragment/174356\" "
    "title=\"Fragment Title\">x</a>"
    "<div data-streams='https://cdn.example.com/npo/fragment.mp3'></div>"
    "</body></html>";
static const char* kSchoolTvPage =
    "<html><body><div data-mid=\"WO_NTR_429477\"></div></body></html>";
static const char* kHetKlokhuisPage =
    "<html><body><div data-mid='VPWON_1260528'></div></body></html>";
static const char* kVproPage =
    "<html><head><meta property=\"og:title\" content=\"OG VPRO Title\"></head><body>"
    "<h1 class=\"media-platform-title\">VPRO Title</h1>"
    "<div data-media-id=\"VPWON_111\"></div>"
    "<div data-media-id=\"VPWON_111\"></div>"
    "<div data-media-id=\"https://www.youtube.com/watch?v=abc123\"></div>"
    "</body></html>";
static const char* kWnlPage =
    "<html><body><h1 class=\"subject\">WNL Title</h1>"
    "<a href=\"https://www.omroepwnl.nl/video/fragment/x__POMS_WNL_111\" class=\"js-mid\">Deel 1</a>"
    "<a href=\"https://www.omroepwnl.nl/video/fragment/y__POMS_WNL_222\" class=\"js-mid\">Deel 2</a>"
    "</body></html>";
static const char* kAnderePage =
    "<html><body><h1 class=\"page-title\">Andere Title</h1>"
    "<figure class=\"episode-container episode-page\" data-prid=\"VPWON_333\"></figure>"
    "<figure class=\"episode-container episode-page\" data-prid=\"VPWON_444\"></figure>"
    "</body></html>";

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}

static ExtractContext ctx_for(const Value& params = Value::object({})) {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        if (auto h = url.find('#'); h != std::string::npos) url = url.substr(0, h);
        if (!req.query.empty()) {
            url += (url.find('?') == std::string::npos) ? "?" : "&";
            bool first = true;
            for (const auto& [k, v] : req.query) {
                if (!first) url += "&";
                first = false;
                url += k + "=" + v;
            }
        }
        // niconico video
        if (starts_with(url, "https://www.nicovideo.jp/api/watch/")) {
            if (contains(url, "/sm12345678")) return FetchResult{kNicoApi, url};
            if (contains(url, "/sm99999999")) return FetchResult{kNicoPremium, url};
            if (contains(url, "/sm40440440")) return FetchResult{kNicoNotFound, url};
            if (contains(url, "/sm40340341")) return FetchResult{kNicoScheduled, url};
            if (contains(url, "/sm40340340")) return FetchResult{kNicoGeo, url};
        }
        if (starts_with(url, "https://nvapi.nicovideo.jp/v1/watch/"))
            return FetchResult{kNicoAccess, url};
        if (starts_with(url, "https://cdn.example.com/nico/master.m3u8"))
            return FetchResult{kNicoMaster, url};
        if (starts_with(url, "https://nvcomment.example.com/v1/threads"))
            return FetchResult{kNicoComments, url};
        // playlists
        if (starts_with(url, "https://nvapi.nicovideo.jp/v2/mylists/27411728"))
            return FetchResult{kNicoMylist, url};
        if (starts_with(url, "https://nvapi.nicovideo.jp/v2/series/110226"))
            return FetchResult{kNicoSeries, url};
        if (starts_with(url, "https://nvapi.nicovideo.jp/v1/users/me/watch/history"))
            return FetchResult{kNicoHistory, url};
        if (starts_with(url, "https://nvapi.nicovideo.jp/v1/users/me/likes"))
            return FetchResult{kNicoLikes, url};
        if (starts_with(url, "https://nvapi.nicovideo.jp/v2/users/419948/videos")) {
            if (contains(url, "page=2")) return FetchResult{kNicoUserP2, url};
            return FetchResult{kNicoUserP1, url};
        }
        // search / tag
        if (starts_with(url, "https://www.nicovideo.jp/search/") ||
            starts_with(url, "https://www.nicovideo.jp/tag/")) {
            if (contains(url, "page=50")) return FetchResult{search_page({"sm500"}), url};
            if (contains(url, "page=2")) return FetchResult{search_page({"sm333"}), url};
            if (contains(url, "page=3")) return FetchResult{search_page({}), url};
            return FetchResult{search_page({"sm111", "sm222"}), url};
        }
        // live
        if (starts_with(url, "https://live.nicovideo.jp/watch/lv329299587"))
            return FetchResult{live_page(), url};
        if (starts_with(url, "https://live.nicovideo.jp/watch/lv111111111"))
            return FetchResult{kLiveErrorPage, url};
        if (starts_with(url, "https://live.nicovideo.jp/watch/lv222222222"))
            return FetchResult{live_page(), url + "?age_auth=1"};
        // channel
        if (starts_with(url, "https://ch.nicovideo.jp/"))
            return FetchResult{kChannelPage, url};
        // npo
        if (starts_with(url, "https://www.npostart.nl/api/token"))
            return FetchResult{"", url};
        if (starts_with(url, "https://www.ntr.nl/ajax/player/embed/"))
            return FetchResult{kNpoPlayerNoEmbed, url};
        if (starts_with(url, "https://www.npostart.nl/player/")) {
            if (contains(url, "/DRM_123")) return FetchResult{kNpoPlayerNoEmbed, url};
            return FetchResult{kNpoPlayer, url};
        }
        if (starts_with(url, "https://start-player.npo.nl/video/")) {
            std::string profile;
            if (contains(url, "profile=hls")) profile = "hls";
            else if (contains(url, "profile=dash-widevine")) profile = "dash-widevine";
            else if (contains(url, "profile=dash-playready")) profile = "dash-playready";
            else if (contains(url, "profile=smooth")) profile = "smooth";
            if (contains(url, "/VPWON_1234567/")) {
                if (profile == "hls")
                    return FetchResult{R"({"stream": {"src": "https://cdn.example.com/npo/master.m3u8", "type": "application/vnd.apple.mpegurl"}})", url};
                if (profile == "dash-widevine")
                    return FetchResult{R"({"stream": {"src": "https://cdn.example.com/npo/manifest.mpd", "type": "application/dash+xml", "protection": {"scheme": "widevine"}}})", url};
                if (profile == "dash-playready")
                    return FetchResult{R"({"stream": {"src": "https://cdn.example.com/npo/manifest2.mpd", "type": "application/dash+xml"}})", url};
                if (profile == "smooth")
                    return FetchResult{R"({"stream": {"src": "https://cdn.example.com/npo/stream.ism/Manifest"}})", url};
                return FetchResult{"{}", url};
            }
            if (contains(url, "/DRM_123/")) {
                if (profile == "hls")
                    return FetchResult{R"({"stream": {"src": "https://cdn.example.com/npo/drm.m3u8", "type": "application/vnd.apple.mpegurl", "keySystemOptions": [{"keySystem": "widevine"}]}})", url};
                return FetchResult{"{}", url};
            }
            if (profile == "hls")
                return FetchResult{R"({"stream": {"src": "https://cdn.example.com/npo/direct.mp4", "type": "video/mp4"}})", url};
            return FetchResult{"{}", url};
        }
        if (starts_with(url, "https://embed.example.com/npo/embed"))
            return FetchResult{kNpoEmbedPage, url};
        if (starts_with(url, "https://cdn.example.com/npo/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/npo/manifest"))
            return FetchResult{kMpd, url};
        if (starts_with(url, "https://cdn.example.com/npo/stream.ism/Manifest"))
            return FetchResult{kIsm, url};
        if (starts_with(url, "https://www.npo.nl/live") ||
            starts_with(url, "https://www.npostart.nl/live"))
            return FetchResult{kNpoLivePage, url};
        if (starts_with(url, "http://www.npo.nl/radio/radio-5/fragment/174356"))
            return FetchResult{kNpoRadioFragmentPage, url};
        if (starts_with(url, "http://www.npo.nl/radio/radio-1"))
            return FetchResult{kNpoRadioPage, url};
        if (starts_with(url, "http://www.schooltv.nl/video/"))
            return FetchResult{kSchoolTvPage, url};
        if (starts_with(url, "http://hetklokhuis.nl/"))
            return FetchResult{kHetKlokhuisPage, url};
        if (starts_with(url, "http://www.vpro.nl/"))
            return FetchResult{kVproPage, url};
        if (starts_with(url, "http://www.omroepwnl.nl/video/detail/"))
            return FetchResult{kWnlPage, url};
        if (starts_with(url, "http://anderetijden.nl/"))
            return FetchResult{kAnderePage, url};
        return std::nullopt;
    };
    return make_context(fetch, params);
}

static std::string strf(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_string()) ? f->as_string() : std::string();
}
static double numf(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_number()) ? f->as_number() : -1;
}
static size_t arr_size(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_array()) ? f->as_array().size() : 0;
}
static std::string arr_str(const Value& v, const char* key, size_t i) {
    const Value* f = v.find(key);
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    const Value& e = f->as_array()[i];
    return e.is_string() ? e.as_string() : std::string("\x01");
}
static std::string fmt_id(const Value& info, size_t i) {
    const Value* f = info.find("formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    return strf(f->as_array()[i], "format_id");
}
static std::string fmt_url(const Value& info, size_t i) {
    const Value* f = info.find("formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    return strf(f->as_array()[i], "url");
}
static double fmt_num(const Value& info, size_t i, const char* key) {
    const Value* f = info.find("formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return -1;
    return numf(f->as_array()[i], key);
}
static std::string entry_str(const Value& info, size_t i, const char* key) {
    const Value* e = info.find("entries");
    if (!e || !e->is_array() || i >= e->as_array().size()) return std::string("\x01");
    return strf(e->as_array()[i], key);
}
static double entry_num(const Value& info, size_t i, const char* key) {
    const Value* e = info.find("entries");
    if (!e || !e->is_array() || i >= e->as_array().size()) return -1;
    return numf(e->as_array()[i], key);
}
static std::string thumb_str(const Value& info, size_t i, const char* key) {
    const Value* f = info.find("thumbnails");
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    return strf(f->as_array()[i], key);
}
static double thumb_num(const Value& info, size_t i, const char* key) {
    const Value* f = info.find("thumbnails");
    if (!f || !f->is_array() || i >= f->as_array().size()) return -1;
    return numf(f->as_array()[i], key);
}
static std::string subs_url(const Value& info, const char* lang, size_t i = 0) {
    const Value* f = info.find("subtitles");
    if (!f || !f->is_object()) return std::string("\x01");
    const Value* arr = f->find(lang);
    if (!arr || !arr->is_array() || i >= arr->as_array().size()) return std::string("\x01");
    return strf(arr->as_array()[i], "url");
}
static std::string error_of(ExtractContext& ctx, const std::string& url) {
    try {
        (void)extract_url(url, ctx);
    } catch (const std::exception& e) {
        return e.what();
    }
    return std::string("\x01no error");
}

int main() {
    auto ctx = ctx_for();

    // registration: 20 concrete extractors (11 niconico + 9 npo)
    {
        std::vector<std::shared_ptr<InfoExtractor>> out;
        register_group31_extractors(out);
        CHECK_EQ(out.size(), static_cast<size_t>(20));
    }

    // ---- niconico ----
    {
        auto info = extract_url("https://www.nicovideo.jp/watch/sm12345678", ctx);
        CHECK_EQ(strf(info, "id"), "sm12345678");
        CHECK_EQ(strf(info, "display_id"), "sm12345678");
        CHECK_EQ(strf(info, "title"), "Nico Title");
        CHECK_EQ(strf(info, "description"), "Hello world");
        CHECK_EQ(strf(info, "availability"), "public");
        CHECK_NEAR(numf(info, "duration"), 219, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1256549602, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 12345, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 678, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 90, 0.001);
        CHECK_EQ(strf(info, "channel"), "Channel Name");
        CHECK_EQ(strf(info, "channel_id"), "ch123");
        CHECK_EQ(strf(info, "uploader"), "Channel Name");
        CHECK_EQ(strf(info, "uploader_id"), "ch123");
        CHECK_EQ(arr_size(info, "genres"), static_cast<size_t>(1));
        CHECK_EQ(arr_str(info, "genres", 0), "ゲーム");
        CHECK_EQ(arr_size(info, "tags"), static_cast<size_t>(2));
        CHECK_EQ(arr_str(info, "tags", 1), "tag2");
        CHECK_EQ(arr_size(info, "thumbnails"), static_cast<size_t>(6));
        CHECK_EQ(thumb_str(info, 0, "id"), "url");
        CHECK_NEAR(thumb_num(info, 0, "preference"), 0, 0.001);
        CHECK_NEAR(thumb_num(info, 0, "width"), 640, 0.001);
        CHECK_NEAR(thumb_num(info, 0, "height"), 360, 0.001);
        CHECK_EQ(thumb_str(info, 2, "id"), "largeUrl");
        CHECK_NEAR(thumb_num(info, 2, "width"), 1280, 0.001);
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(4));
        CHECK_EQ(fmt_id(info, 0), "audio-aac-192kbps");
        CHECK_NEAR(fmt_num(info, 0, "abr"), 192, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "asr"), 48000, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "quality"), 2, 0.001);
        CHECK_EQ(fmt_id(info, 1), "audio-aac-64kbps");
        CHECK_NEAR(fmt_num(info, 1, "abr"), 64, 0.001);
        CHECK_EQ(fmt_id(info, 2), "video-h264-360p");
        CHECK_NEAR(fmt_num(info, 2, "tbr"), 736, 0.001);
        CHECK_NEAR(fmt_num(info, 2, "quality"), 3, 0.001);
        CHECK_EQ(fmt_id(info, 3), "video-h264-720p");
        CHECK_NEAR(fmt_num(info, 3, "tbr"), 2436, 0.001);
        CHECK_NEAR(fmt_num(info, 3, "quality"), 5, 0.001);
        CHECK_EQ(arr_size(info, "heatmap"), static_cast<size_t>(4));
        const Value* heat = info.find("heatmap");
        CHECK(heat && heat->is_array());
        if (heat && heat->is_array() && heat->as_array().size() == 4) {
            CHECK_NEAR(numf(heat->as_array()[1], "start_time"), 54.75, 0.001);
            CHECK_NEAR(numf(heat->as_array()[1], "value"), 0.5, 0.001);
            CHECK_NEAR(numf(heat->as_array()[2], "value"), 1.0, 0.001);
            CHECK_NEAR(numf(heat->as_array()[3], "end_time"), 219, 0.001);
        }
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->is_object());
        if (subs && subs->is_object()) {
            const Value* comments = subs->find("comments");
            CHECK(comments && comments->is_array() && comments->as_array().size() == 1);
            if (comments && comments->is_array() && !comments->as_array().empty()) {
                CHECK_EQ(strf(comments->as_array()[0], "ext"), "json");
                CHECK_EQ(strf(comments->as_array()[0], "data"),
                         "[{\"id\": 1, \"body\": \"hi\"}, {\"id\": 2, \"body\": \"yo\"}]");
            }
        }
    }
    CHECK(contains(error_of(ctx, "https://www.nicovideo.jp/watch/sm99999999"),
                   "Premium members only"));
    CHECK_EQ(error_of(ctx, "https://www.nicovideo.jp/watch/sm40440440"),
             "Removed by rights-holder request");
    CHECK(contains(error_of(ctx, "https://www.nicovideo.jp/watch/sm40340340"),
                   "geo restriction"));
    CHECK_EQ(error_of(ctx, "https://www.nicovideo.jp/watch/sm40340341"),
             "This content is scheduled to be released at 2030-01-01T00:00:00+09:00");

    // ---- niconico playlist / series / history ----
    {
        auto info = extract_url("https://www.nicovideo.jp/mylist/27411728", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "27411728");
        CHECK_EQ(strf(info, "title"), "My List");
        CHECK_EQ(strf(info, "description"), "List description");
        CHECK_EQ(strf(info, "uploader"), "List Owner");
        CHECK_EQ(strf(info, "uploader_id"), "805442");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(2));
        CHECK_EQ(entry_str(info, 0, "id"), "sm111");
        CHECK_EQ(entry_str(info, 0, "title"), "First");
        CHECK_EQ(entry_str(info, 0, "url"), "https://www.nicovideo.jp/watch/sm111");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "Niconico");
        CHECK_NEAR(entry_num(info, 0, "view_count"), 1000, 0.001);
        CHECK_EQ(entry_str(info, 1, "id"), "sm333");
        CHECK_EQ(entry_str(info, 1, "uploader"), "Nick Name");
        const Value* entries = info.find("entries");
        CHECK(entries && entries->is_array() && entries->as_array().size() == 2);
        if (entries && entries->is_array() && entries->as_array().size() == 2) {
            // thumbnail is a list of the present alternatives (oracle)
            CHECK_EQ(arr_size(entries->as_array()[0], "thumbnail"),
                     static_cast<size_t>(3));
            CHECK_EQ(arr_str(entries->as_array()[0], "thumbnail", 0),
                     "https://cdn.example.com/nico/sm111-nhd.jpg");
            CHECK_EQ(arr_size(entries->as_array()[1], "thumbnail"),
                     static_cast<size_t>(1));
        }
    }
    {
        auto info = extract_url(
            "https://www.nicovideo.jp/user/44113208/series/110226", ctx);
        CHECK_EQ(strf(info, "id"), "110226");
        CHECK_EQ(strf(info, "title"), "Series Title");
        CHECK_EQ(strf(info, "uploader_id"), "44113208");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(1));
        CHECK_EQ(entry_str(info, 0, "id"), "sm444");
    }
    {
        auto info = extract_url("https://www.nicovideo.jp/my/history", ctx);
        CHECK_EQ(strf(info, "id"), "history");
        CHECK_EQ(strf(info, "uploader"), "History Owner");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(1));
        CHECK_EQ(entry_str(info, 0, "id"), "sm555");
        auto likes = extract_url("https://www.nicovideo.jp/my/history/like", ctx);
        CHECK_EQ(strf(likes, "id"), "history/like");
        CHECK_EQ(entry_str(likes, 0, "id"), "sm666");
    }

    // ---- nicovideo search / tag / user ----
    {
        auto info = extract_url("nicosearch2:testquery", ctx);
        CHECK_EQ(strf(info, "id"), "testquery");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(2));
        CHECK_EQ(entry_str(info, 0, "id"), "sm111");
        CHECK_EQ(entry_str(info, 1, "url"), "https://www.nicovideo.jp/watch/sm222");
    }
    {
        auto info = extract_url("https://www.nicovideo.jp/search/sm9?sort=h", ctx);
        CHECK_EQ(strf(info, "id"), "sm9");
        CHECK_EQ(strf(info, "title"), "sm9");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(3));
        CHECK_EQ(entry_str(info, 2, "id"), "sm333");
    }
    {
        auto info = extract_url("nicosearchdateall:datequery", ctx);
        CHECK_EQ(strf(info, "id"), "datequery");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(3));
        CHECK_EQ(entry_str(info, 2, "id"), "sm333");
    }
    {
        auto info = extract_url("https://www.nicovideo.jp/tag/testtag", ctx);
        CHECK_EQ(strf(info, "id"), "testtag");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(3));
    }
    {
        auto info = extract_url("https://www.nicovideo.jp/user/419948", ctx);
        CHECK_EQ(strf(info, "id"), "419948");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(3));
        CHECK_EQ(entry_str(info, 0, "url"), "https://www.nicovideo.jp/watch/sm777");
        CHECK_EQ(entry_str(info, 2, "url"), "https://www.nicovideo.jp/watch/sm999");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "Niconico");
    }

    // ---- niconico live (WebSocket deviation: error after page checks) ----
    CHECK(contains(error_of(ctx, "https://live.nicovideo.jp/watch/lv329299587"),
                   "WebSocket stream negotiation is not ported"));
    CHECK_EQ(error_of(ctx, "https://live.nicovideo.jp/watch/lv111111111"),
             "This live has ended");
    CHECK(contains(error_of(ctx, "https://live.nicovideo.jp/watch/lv222222222"),
                   "Login is required to access age-restricted content"));

    // ---- niconico channel ----
    {
        auto info = extract_url("https://ch.nicovideo.jp/higurashianime/video", ctx);
        CHECK_EQ(strf(info, "id"), "higurashianime");
        CHECK_EQ(strf(info, "title"), "Channel Site Name");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(2));
        CHECK_EQ(entry_str(info, 0, "url"), "https://www.nicovideo.jp/watch/sm111");
        auto page = extract_url(
            "https://ch.nicovideo.jp/higurashianime/video?page=2", ctx);
        CHECK_EQ(arr_size(page, "entries"), static_cast<size_t>(2));
        auto search = extract_url(
            "https://ch.nicovideo.jp/search/keyword?channel_id=ch2585696", ctx);
        CHECK_EQ(strf(search, "id"), "higurashianime");
        CHECK_EQ(strf(search, "title"), "Channel Site Name - keyword");
        auto so = extract_url("https://ch.nicovideo.jp/amiami-ch/video/so44060088", ctx);
        CHECK_EQ(strf(so, "_type"), "url");
        CHECK_EQ(strf(so, "url"), "https://www.nicovideo.jp/watch/so44060088");
        CHECK_EQ(strf(so, "ie_key"), "Niconico");
    }

    // ---- npo ----
    {
        auto info = extract_url(
            "https://www.npo.nl/tegenlicht/25-02-2013/VPWON_1234567", ctx);
        CHECK_EQ(strf(info, "id"), "VPWON_1234567");
        CHECK_EQ(strf(info, "title"), "Episode Title");
        CHECK_EQ(strf(info, "description"), "Episode description");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/npo/still.jpg");
        CHECK_NEAR(numf(info, "duration"), 2658, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1361824740, 0.001);
        CHECK_EQ(strf(info, "creator"), "NED3");
        CHECK_EQ(strf(info, "series"), "Series Title");
        CHECK_EQ(strf(info, "episode"), "Episode Title");
        CHECK_NEAR(numf(info, "episode_number"), 8, 0.001);
        CHECK_EQ(subs_url(info, "nl", 0), "https://cdn.example.com/npo/subs-nl.vtt");
        CHECK_EQ(subs_url(info, "nl", 1),
                 "https://cdn.example.com/npo/subs-default.vtt");
        CHECK_EQ(subs_url(info, "en", 0), "https://cdn.example.com/npo/subs-en.vtt");
        // hls (2) + dash mpd (2) + ism (3); widevine profile is DRM-skipped
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(7));
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_id(info, 1), "hls-2500");
        CHECK_EQ(fmt_id(info, 2), "dash-v720");
        CHECK_EQ(fmt_id(info, 3), "dash-v360");
        CHECK_EQ(fmt_id(info, 4), "mss-video-1500");
        CHECK_EQ(fmt_id(info, 5), "mss-video-800");
        CHECK_EQ(fmt_id(info, 6), "mss-audio-128");
    }
    {
        auto info = extract_url(
            "http://www.ntr.nl/Aap-Poot-Pies/27/detail/Aap-poot-pies/VPWON_7654321",
            ctx);
        CHECK_EQ(strf(info, "id"), "VPWON_7654321");
        CHECK_EQ(strf(info, "title"), "VPWON_7654321");
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(1));
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/npo/direct.mp4");
    }
    CHECK_EQ(error_of(ctx, "https://www.npo.nl/show/01-01-2020/DRM_123"),
             "DRM_123: This video is DRM protected");
    {
        auto info = extract_url("https://www.npo.nl/live/npo-1", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "url"), "npo:LI_NL1_4188102");
        CHECK_EQ(strf(info, "ie_key"), "NPO");
        CHECK_EQ(strf(info, "id"), "LI_NL1_4188102");
        CHECK_EQ(strf(info, "display_id"), "npo-1");
        auto def = extract_url("https://www.npo.nl/live", ctx);
        CHECK_EQ(strf(def, "display_id"), "npo-1");
    }
    {
        auto info = extract_url("http://www.npo.nl/radio/radio-1", ctx);
        CHECK_EQ(strf(info, "id"), "radio-1");
        CHECK_EQ(strf(info, "title"), "NPO Radio 1");
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/npo/radio1.mp3");
        CHECK_EQ(strf(info, "acodec"), "mp3");
        CHECK_EQ(strf(info, "ext"), "mp3");
        const Value* live = info.find("is_live");
        CHECK(live && live->is_bool() && live->as_bool());
    }
    {
        auto info = extract_url("http://www.npo.nl/radio/radio-5/fragment/174356", ctx);
        CHECK_EQ(strf(info, "id"), "174356");
        CHECK_EQ(strf(info, "title"), "Fragment Title");
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/npo/fragment.mp3");
    }
    {
        auto info = extract_url("http://www.schooltv.nl/video/test-slug/", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "url"), "npo:WO_NTR_429477");
        CHECK_EQ(strf(info, "display_id"), "test-slug");
        auto hk = extract_url(
            "http://hetklokhuis.nl/tv-uitzending/3471/Zwaartekrachtsgolven", ctx);
        CHECK_EQ(strf(hk, "url"), "npo:VPWON_1260528");
        CHECK_EQ(strf(hk, "display_id"), "Zwaartekrachtsgolven");
    }
    {
        auto info = extract_url(
            "http://www.vpro.nl/programmas/2doc/2015/sergio-herman.html", ctx);
        CHECK_EQ(strf(info, "id"), "sergio-herman");
        CHECK_EQ(strf(info, "title"), "VPRO Title");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(2));
        CHECK_EQ(entry_str(info, 0, "url"), "npo:VPWON_111");
        CHECK_EQ(entry_str(info, 1, "url"),
                 "https://www.youtube.com/watch?v=abc123");
    }
    {
        auto info = extract_url(
            "http://www.omroepwnl.nl/video/detail/vandaag-de-dag-6-mei__060515", ctx);
        CHECK_EQ(strf(info, "id"), "vandaag-de-dag-6-mei");
        CHECK_EQ(strf(info, "title"), "WNL Title");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(2));
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://www.omroepwnl.nl/video/fragment/x__POMS_WNL_111");
    }
    {
        auto info = extract_url(
            "http://anderetijden.nl/programma/1/Andere-Tijden/aflevering/676/Test-Slug",
            ctx);
        CHECK_EQ(strf(info, "id"), "Test-Slug");
        CHECK_EQ(strf(info, "title"), "Andere Title");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(2));
        CHECK_EQ(entry_str(info, 0, "url"), "npo:VPWON_333");
        CHECK_EQ(entry_str(info, 1, "url"), "npo:VPWON_444");
    }

    return test_finish("test_extractors_group31");
}
