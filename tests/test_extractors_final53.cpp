// Tests for src/extractors_group53.cpp (afreecatv / vrt / mixcloud /
// ted). The fetcher serves canned pages, so no real site is
// contacted. Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group53.py; expected values are from its output
// (49 cases). VRT JWT keys and the Mixcloud decryption key are
// placeholders in both (see extractors_final53.hpp).
#include "extractor_base.hpp"
#include "extractors_final53.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G53(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="English",LANGUAGE="en",URI="subs_en.m3u8"
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2",SUBTITLES="subs"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",SUBTITLES="subs"
high.m3u8
)G53";
static const char* kTedM3u8 = R"G53(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=600000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
https://cdn.example.com/ted/600k.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=1200000,RESOLUTION=854x480,CODECS="avc1.64001f,mp4a.40.2"
https://cdn.example.com/ted/1200k.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.640028,mp4a.40.2"
https://cdn.example.com/ted/2500k.m3u8
)G53";
static const char* kMpd = R"G53(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>)G53";
static const char* kIsm = R"G53(<?xml version="1.0" encoding="utf-8"?>
<SmoothStreamingMedia MajorVersion="2" MinorVersion="0" Duration="600000000" TimeScale="10000000">
  <StreamIndex Type="video" Url="QualityLevels({bitrate})/Fragments(video={start time})" Name="video" Language="und">
    <QualityLevel Index="0" Bitrate="1500000" FourCC="H264" MaxWidth="1280" MaxHeight="720" CodecPrivateData="000000016764001f"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
  <StreamIndex Type="audio" Url="QualityLevels({bitrate})/Fragments(audio={start time})" Name="audio" Language="eng">
    <QualityLevel Index="0" Bitrate="128000" FourCC="AACL" SamplingRate="48000" Channels="2" CodecPrivateData="1190"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
</SmoothStreamingMedia>)G53";
static const char* kF4m = R"G53(<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <baseURL>https://cdn.example.com/vrt/</baseURL>
  <mimeType>video/mp4</mimeType>
  <media bitrate="800" width="640" height="360" url="low.mp4"/>
  <media bitrate="2500" width="1280" height="720" url="high.mp4"/>
</manifest>)G53";

// ---- afreecatv ----
static const char* kVod111 = R"G53({"data": {"title": "Single VOD", "writer_nick": "Nick One", "bj_id": "bjone", "total_file_duration": 3661000, "thumb": "https://videoimg.sooplive.com/thumb.php?no=111", "files": [{"file": "https://cdn.example.com/soop/single.mp4", "file_info_key": "KEY1", "duration": 3661000, "file_start": "2024-01-02 03:04:05"}]}})G53";
static const char* kVod222 = R"G53({"data": {"title": "Multi VOD", "writer_nick": "Nick Two", "bj_id": "bjtwo", "total_file_duration": 7200000, "thumb": "https://videoimg.sooplive.com/thumb2.jpg", "files": [{"file": "https://cdn.example.com/soop/part1.m3u8", "file_info_key": "KEY2A", "duration": 3600000, "file_start": "2024-02-03 04:05:06"}, {"file": "https://cdn.example.com/soop/part2.mp4", "duration": 3600000}, {"file": "not a url", "duration": 1000}]}})G53";
static const char* kVod333 = R"G53({"data": {"title": "Subscriber VOD", "writer_nick": "Nick Three", "bj_id": "bjthree", "sub_upload_type": "subscriber", "total_file_duration": 600000, "files": [{"file": "https://cdn.example.com/soop/sub.m3u8", "file_info_key": "KEY3", "duration": 600000, "file_start": "2024-03-04 05:06:07"}]}})G53";
static const char* kVod444 = R"G53({"data": {"code": -6221}})G53";
static const char* kVod555 = R"G53({"data": {"code": -6205}})G53";
static const char* kVod666 = R"G53({"data": {"title": "Adult VOD", "adult_status": "notLogin", "files": []}})G53";
static const char* kVod777 = R"G53({"data": {"title": "Adult Partial", "adult_status": "notLogin", "writer_nick": "Nick Seven", "bj_id": "bjseven", "files": [{"file": "https://cdn.example.com/soop/adult.mp4", "duration": 120000, "file_start": "2024-04-05 06:07:08"}]}})G53";
static const char* kVod888 = R"G53({"data": {"title": "Sub Only", "bj_id": "bjeight", "sub_upload_type": "subscriber", "files": []}})G53";
static const char* kCatch = R"G53({"data": [{"story_type": "catch", "catch_list": [{"title": "Catch One", "writer_nick": "Catcher", "writer_id": "catcher1", "thumb": "https://videoimg.sooplive.com/c1.jpg", "write_timestamp": 1700000000, "files": [{"file": "https://cdn.example.com/soop/catch1.mp4", "file_info_key": "CKEY1", "duration": 30000}]}, {"title": "Catch Empty", "files": [{"file": ""}]}, {"title": "Catch Two", "writer_nick": "Catcher", "writer_id": "catcher1", "write_timestamp": 1700003600, "files": [{"file": "https://cdn.example.com/soop/catch2.mp4", "duration": 45000}]}]}, {"story_type": "other", "catch_list": [{"title": "Skipped", "files": [{"file": "https://cdn.example.com/soop/skip.mp4"}]}]}]})G53";
static const char* kChanLive = R"G53({"CHANNEL": {"BJID": "liveuser", "BNO": "237852185", "TITLE": "Live Title", "BJNICK": "Live Nick", "BPWD": "N", "RMD": "https://rmd.example.com", "CDN": ["gs_cdn", "custom_cdn", "gcp_cdn"]}})G53";
static const char* kChanOffline = R"G53({"CHANNEL": {"RESULT": 0}})G53";
static const char* kChanSub = R"G53({"CHANNEL": {"RESULT": -6}})G53";
static const char* kChanPw = R"G53({"CHANNEL": {"BJID": "pwchan", "BNO": "999", "TITLE": "PW Live", "BJNICK": "PW Nick", "BPWD": "Y"}})G53";
static const char* kChanEnded = R"G53({"CHANNEL": {"BJID": "ended", "BNO": "888", "TITLE": "Ended"}})G53";
static const char* kChanTokSub = R"G53({"CHANNEL": {"BJID": "toksub", "BNO": "777", "TITLE": "TokSub"}})G53";
static const char* kChanUnknown = R"G53({"CHANNEL": {"RESULT": 42}})G53";
static const char* kTokenAid = R"G53({"CHANNEL": {"AID": "aid123"}})G53";
static const char* kTokenAid999 = R"G53({"CHANNEL": {"AID": "aid999"}})G53";
static const char* kTokenEnded = R"G53({"CHANNEL": {"RESULT": 0}})G53";
static const char* kTokenSub = R"G53({"CHANNEL": {"RESULT": -6}})G53";
static const char* kStation = R"G53({"station_title": "Station Title", "station_name": "Station Name", "broad_start": "2024-01-02 03:04:05"})G53";
static const char* kUserReview = R"G53({"data": [{"title_no": 111, "title_name": "Single VOD"}, {"title_no": 222, "title_name": "Multi VOD"}]})G53";
static const char* kUserAll = R"G53({"data": [{"title_no": 333, "title_name": "Subscriber VOD"}]})G53";

// ---- vrt ----
static const char* kVrtNewsStream = R"G53({"title": "VRT News Title", "shortDescription": "Short description.", "duration": 31200, "posterImageUrl": "https://images.vrt.be/poster1.jpg", "targetUrls": [{"type": "HLS", "url": "https://cdn.example.com/vrt/master.m3u8"}, {"type": "MPEG_DASH", "url": "https://cdn.example.com/vrt/manifest.mpd"}, {"type": "HDS", "url": "https://cdn.example.com/vrt/manifest.f4m"}, {"type": "HSS", "url": "https://cdn.example.com/vrt/manifest.ism/Manifest"}, {"type": "PROGRESSIVE", "url": "https://cdn.example.com/vrt/prog.mp4"}, {"type": "HLS", "url": "not a url"}, {"type": "", "url": "https://cdn.example.com/vrt/empty.mp4"}], "subtitleUrls": [{"type": "CLOSED", "url": "https://cdn.example.com/vrt/closed.vtt"}, {"type": "OPEN", "url": "https://cdn.example.com/vrt/open.vtt"}, {"type": "CLOSED", "url": ""}]})G53";
static const char* kVrtSporzaStream = R"G53({"targetUrls": [{"type": "HLS_AES", "url": "https://cdn.example.com/vrt/master.m3u8"}]})G53";
static const char* kVrtMaxStream = R"G53({"duration": 1336020, "posterImageUrl": "https://images.vrt.be/max.jpg", "targetUrls": [{"type": "HLS", "url": "https://cdn.example.com/vrt/master.m3u8"}], "subtitleUrls": [{"type": "CLOSED", "url": "https://cdn.example.com/vrt/max.vtt"}]})G53";
static const char* kVrtGeoStream = R"G53({"code": "CONTENT_AVAILABLE_ONLY_FOR_BE_RESIDENTS", "targetUrls": []})G53";
static const char* kVrtLoginStream = R"G53({"code": "CONTENT_REQUIRES_AUTHENTICATION", "targetUrls": []})G53";
static const char* kVrtNfStream = R"G53({"code": "SOMETHING_ELSE", "targetUrls": []})G53";
static const char* kVrtHlsStream = R"G53({"targetUrls": [{"type": "HLS", "url": "https://cdn.example.com/vrt/master.m3u8"}]})G53";
static const char* kVrtDrmStream = R"G53({"drm": true, "targetUrls": [{"type": "HLS", "url": "https://cdn.example.com/vrt/master.m3u8"}]})G53";
static const char* kVrtNewsPage = R"G53(<html><head>
<meta property="og:description" content="OG description.">
</head><body>
<div class="vrtvideo" data-video-id="vid1" data-publication-id="pub1" data-client-code="custom" data-posterimage="https://images.vrt.be/attr.jpg" data-duration="9999"></div>
</body></html>)G53";
static const char* kSporzaPage = R"G53(<html><head>
<meta property="og:description" content="…">
</head><body>
<div class="vrtvideo" data-videoid="vid2" data-posterimage="https://images.vrt.be/sporza.jpg" data-duration="115170"></div>
</body></html>)G53";
// ldjson entries are JSON strings inside the GraphQL response.
static const char* kVrtMaxGql = R"G53({"data": {"page": {"episode": {"ageRaw": "12+", "description": "Episode description.", "durationRaw": "23:20", "episodeNumberRaw": 5, "id": "1684157692901", "name": "Week 5", "onTimeRaw": "2023-05-28T10:30:00+02:00", "program": {"title": "Meisjes"}, "season": {"id": "season-id", "titleRaw": "6"}, "title": "Week 5", "brand": "ketnet"}, "ldjson": ["{\"@context\": \"https://schema.org\", \"@type\": \"TVEpisode\", \"name\": \"LD Episode\", \"episodeNumber\": 99, \"description\": \"LD description.\", \"partOfSeason\": {\"@type\": \"TVSeason\", \"name\": \"Season LD\", \"seasonNumber\": 9}, \"partOfSeries\": {\"@type\": \"TVSeries\", \"name\": \"Series LD\"}}", "{\"@context\": \"https://schema.org\", \"@type\": \"VideoObject\", \"name\": \"VO Title\", \"description\": \"VO description.\", \"duration\": \"PT22M16S\", \"uploadDate\": \"2023-05-28T10:30:00Z\", \"thumbnailUrl\": \"https://images.vrt.be/vo.jpg\", \"author\": {\"@type\": \"Organization\", \"name\": \"VRT Author\"}, \"interactionCount\": 4242, \"keywords\": \"alpha,beta\", \"contentUrl\": \"https://cdn.example.com/vrt/vo.mp4\", \"encodingFormat\": \"video/mp4\"}"], "player": {"image": {"templateUrl": "https://images.vrt.be/tpl.jpg"}, "modes": [{"streamId": "vrtmax1"}]}}}})G53";
static const char* kVrtGeoGql = R"G53({"data": {"page": {"episode": {"title": "Geo Ep"}, "ldjson": [], "player": {"modes": [{"streamId": "geo1"}]}}}})G53";
static const char* kVrtLoginGql = R"G53({"data": {"page": {"episode": {"title": "Login Ep"}, "ldjson": [], "player": {"modes": [{"streamId": "login1"}]}}}})G53";
static const char* kVrtNfGql = R"G53({"data": {"page": {"episode": {"title": "NF Ep"}, "ldjson": [], "player": {"modes": [{"streamId": "nf1"}]}}}})G53";
static const char* kDakoPage = R"G53(<html><head>
<meta name="twitter:title" content="Twitter Dish">
<meta name="description" content="Meta dish description.">
</head><body>
<div data-url="dako1"></div>
<h1 class="dish-metadata__title">Dish Title</h1>
<div class="dish-description"><p>Dish <b>description</b>.</p></div>
</body></html>)G53";
static const char* kDakoPage2 = R"G53(<html><head>
<meta name="twitter:title" content="Twitter Dish Two">
<meta property="og:description" content="OG dish two.">
</head><body>
<div data-url='dako2'></div>
</body></html>)G53";
static const char* kDakoDrmPage = R"G53(<html><head></head><body>
<div data-url="drm1"></div>
<h1 class="dish-metadata__title">DRM Dish</h1>
</body></html>)G53";
static const char* kRadioPage = R"G53(<html><head><meta property="og:title" content="OG Title | TED Talks"><meta property="og:description" content="OG description."><meta property="og:image" content="https://cdn.example.com/og.jpg"><meta property="og:video:duration" content="654"></head><body><script id="__NEXT_DATA__" type="application/json">{"props": {"pageProps": {"item": {"id": "radio-item-1", "title": "Radio Item Title", "description": "<p>Radio <b>description</b>.</p>", "paragraphs": [{"mediaReference": "radio1vid", "title": "Para One", "body": "<p>Body <i>one</i>.</p>"}, {"mediaReference": null, "title": "No Media"}, {"mediaReference": "radio2vid", "title": "Para Two", "body": "Body two."}]}}}}</script></body></html>)G53";
static const char* kRadioPage2 = R"G53(<html><head><meta property="og:title" content="OG Title | TED Talks"><meta property="og:description" content="OG description."><meta property="og:image" content="https://cdn.example.com/og.jpg"><meta property="og:video:duration" content="654"></head><body><script id="__NEXT_DATA__" type="application/json">{"props": {"pageProps": {"item": {"content": "<p>Content fallback.</p>", "paragraphs": [{"mediaReference": "radio1vid", "title": "Only Para", "body": "Only body."}]}}}}</script></body></html>)G53";

// ---- mixcloud ----
// streamInfo URLs are XOR+base64 with the placeholder key, exactly
// as oracle_group53.py generates them.
static const char* kMixTrack = R"G53({"data": {"cloudcastLookup": {"audioLength": 3723, "comments": {"totalCount": 3, "edges": [{"node": {"comment": "  Great mix!  ", "created": "2024-01-02T03:04:05Z", "user": {"displayName": "Commenter", "username": "commenter1"}}}, {"node": {"comment": "   ", "created": "2024-01-03T03:04:05Z", "user": {"displayName": "Blank", "username": "blank"}}}, {"node": {"comment": "Second", "created": "2024-01-04T03:04:05Z", "user": {"displayName": "Two", "username": "two"}}}]}, "description": "Mix description.", "favorites": {"totalCount": 42}, "featuringArtistList": ["Artist A", "", "Artist B"], "isExclusive": false, "name": "Mix One", "owner": {"displayName": "Alice A", "username": "alice", "url": "https://www.mixcloud.com/alice/"}, "picture": {"url": "https://cdn.example.com/mix/thumb.jpg"}, "plays": 12345, "publishDate": "2011-11-15T12:34:56Z", "reposts": {"totalCount": 7}, "streamInfo": {"url": "ODg1MzZyYGMnITxxIT0iPyk8MWcsITJkKDAoYzUxJCskYilxMw==", "hlsUrl": "ODg1MzZyYGMnITxxIT0iPyk8MWcsITJkKDAoYywiNjwqPmooYSp8", "dashUrl": "ODg1MzZyYGMnITxxIT0iPyk8MWcsITJkKDAoYywiKyEpKTcxfDI0IQ=="}, "tags": [{"tag": {"name": "jazz"}}, {"tag": {"name": ""}}, {"tag": {"name": "soul"}}], "restrictedReason": null, "id": "cloudcast-id"}}})G53";
static const char* kMixNotFound = R"G53({"data": {"cloudcastLookup": null}})G53";
static const char* kMixRestrictedTracklist = R"G53({"data": {"cloudcastLookup": {"name": "Restricted", "restrictedReason": "tracklist", "streamInfo": {}}}})G53";
static const char* kMixRestrictedRepeat = R"G53({"data": {"cloudcastLookup": {"name": "Restricted", "restrictedReason": "repeat_play", "streamInfo": {}}}})G53";
static const char* kMixRestrictedOther = R"G53({"data": {"cloudcastLookup": {"name": "Restricted", "restrictedReason": "geo", "streamInfo": {}}}})G53";
static const char* kMixExclusive = R"G53({"data": {"cloudcastLookup": {"name": "Exclusive Mix", "isExclusive": true, "streamInfo": {}, "owner": {"displayName": "Alice A", "username": "alice"}}}})G53";
static const char* kMixUserPage1 = R"G53({"data": {"userLookup": {"displayName": "Alice A", "biog": "Alice bio.", "uploads": {"edges": [{"node": {"slug": "mix-one", "url": "https://www.mixcloud.com/alice/mix-one/", "owner": {"username": "alice"}}}, {"node": {"slug": "mix-two", "url": "https://www.mixcloud.com/bob/mix-two/", "owner": {"username": "bob"}}}], "pageInfo": {"endCursor": "cursor1", "hasNextPage": true}}}}})G53";
static const char* kMixUserPage2 = R"G53({"data": {"userLookup": {"displayName": "Alice A", "biog": "Alice bio.", "uploads": {"edges": [{"node": {"slug": "mix-three", "url": "https://www.mixcloud.com/alice/mix-three/", "owner": {"username": "alice"}}}, {"node": {"slug": "no-url", "owner": {"username": "alice"}}}, {"node": {"url": "https://www.mixcloud.com/alice/mix-four/", "owner": {"username": "alice"}}}], "pageInfo": {"endCursor": "cursor2", "hasNextPage": false}}}}})G53";
static const char* kMixFavorites = R"G53({"data": {"userLookup": {"displayName": "Alice A", "biog": "Alice bio.", "favorites": {"edges": [{"node": {"slug": "fav-one", "url": "https://www.mixcloud.com/carol/fav-one/", "owner": {"username": "carol"}}}], "pageInfo": {"endCursor": "fcursor", "hasNextPage": false}}}}})G53";
static const char* kMixPlaylist = R"G53({"data": {"playlistLookup": {"name": "Playlist Name", "description": "Playlist description.", "items": {"edges": [{"node": {"cloudcast": {"slug": "mix-one", "url": "https://www.mixcloud.com/alice/mix-one/", "owner": {"username": "alice"}}}} , {"node": {"cloudcast": null}}], "pageInfo": {"endCursor": "pcursor", "hasNextPage": false}}}}})G53";

// ---- ted ----
static const char* kTedHead = R"G53(<html><head><meta property="og:title" content="OG Title | TED Talks"><meta property="og:description" content="OG description."><meta property="og:image" content="https://cdn.example.com/og.jpg"><meta property="og:video:duration" content="654"></head><body><script id="__NEXT_DATA__" type="application/json">)G53";
static std::string ted_page(const std::string& props) {
    return std::string(kTedHead) + "{\"props\": {\"pageProps\": " + props +
           "}}</script></body></html>";
}
static std::string ted_talk_page() {
    return ted_page(R"G53({"videoData": {"id": "86532", "title": "Talk Title", "presenterDisplayName": "Jane Speaker", "description": "Talk description.", "duration": 679, "viewedCount": "1,234,567", "publishedAt": "2022-01-14", "recordedOn": "2021-12-01", "streamer": "rtmp://streamer.example.com/app", "audioDownload": "https://cdn.example.com/ted/audio.mp3", "videoPlayerData": {"thumb": "https://pi.tedcdn.com/thumb.jpg?w=800", "resources": {"hls": {"stream": "https://cdn.example.com/ted/master.m3u8"}, "h264": [{"file": "https://cdn.example.com/ted/talk-600k.mp4", "bitrate": 600}, {"file": "https://cdn.example.com/ted/talk-1200k.mp4", "bitrate": "1200"}, {"bitrate": 300}], "rtmp": [{"file": "mp4:talk.flv", "name": "low", "width": 640, "height": 360, "bitrate": 600}, {"name": "nofile"}], "other": [{"file": "https://cdn.example.com/ted/other.bin"}]}, "targeting": {"tag": "tech,science"}}}})G53");
}
static std::string ted_talk_min_page() {
    return ted_page(R"G53({"videoData": {"id": "12345", "videoPlayerData": {"resources": {"h264": [{"file": "https://cdn.example.com/ted/plain.mp4", "bitrate": 800}]}}}})G53");
}
static std::string ted_external_yt_page() {
    return ted_page(R"G53({"videoData": {"id": "22222", "videoPlayerData": {"resources": {}, "external": {"service": "YouTube", "code": "https://www.youtube.com/watch?v=abc123", "uri": "https://example.com/ext"}}}})G53");
}
static std::string ted_external_uri_page() {
    return ted_page(R"G53({"videoData": {"id": "33333", "videoPlayerData": {"resources": {"hls": {}}, "external": {"service": "Vimeo", "uri": "https://vimeo.com/12345"}}}})G53");
}
static std::string ted_series_page() {
    return ted_page(R"G53({"series": {"id": "8", "name": "The Way We Work"}, "seasons": [{"seasonNumber": "1", "videos": {"nodes": [{"__typename": "Video", "canonicalUrl": "https://www.ted.com/talks/s1e1"}, {"__typename": "Video", "canonicalUrl": "https://www.ted.com/talks/s1e2"}, {"__typename": "Article", "canonicalUrl": "https://www.ted.com/talks/skip"}, {"__typename": "Video"}]}}, {"seasonNumber": "2", "videos": {"nodes": [{"__typename": "Video", "canonicalUrl": "https://www.ted.com/talks/s2e1"}, {"__typename": "Article", "canonicalUrl": "https://www.ted.com/talks/skip"}, {"__typename": "Video"}]}}]})G53");
}
static std::string ted_playlist_page() {
    return ted_page(R"G53({"playlist": {"id": "171", "title": "Popular Talks", "videos": {"nodes": [{"__typename": "Video", "canonicalUrl": "https://www.ted.com/talks/pop1"}, {"__typename": "Video", "canonicalUrl": "https://www.ted.com/talks/pop2"}, {"__typename": "Article", "canonicalUrl": "https://www.ted.com/talks/skip"}, {"__typename": "Video"}]}}})G53");
}
static std::string ted_playlist_min_page() {
    return ted_page(R"G53({"playlist": {"videos": {"nodes": [{"__typename": "Video", "canonicalUrl": "https://www.ted.com/talks/pop1"}, {"__typename": "Article", "canonicalUrl": "https://www.ted.com/talks/skip"}, {"__typename": "Video"}]}}})G53");
}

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
        std::string body = req.data.value_or("");
        // manifests / media validity probes
        if (starts_with(url, "https://cdn.example.com/") &&
            (contains(url, ".m3u8") || contains(url, ".mpd") ||
             contains(url, ".f4m") || contains(url, ".ism") ||
             contains(url, "talk-"))) {
            if (contains(url, "ted/master.m3u8"))
                return FetchResult{kTedM3u8, url};
            if (contains(url, ".m3u8")) {
                if (!contains(url, "2500k"))
                    return FetchResult{kM3u8Master, url};
            } else if (contains(url, ".mpd")) {
                return FetchResult{kMpd, url};
            } else if (contains(url, ".f4m")) {
                return FetchResult{kF4m, url};
            } else if (contains(url, ".ism")) {
                return FetchResult{kIsm, url};
            } else if (contains(url, "talk-600k.mp4") ||
                       contains(url, "talk-1200k.mp4")) {
                return FetchResult{"", url};
            }
            return std::nullopt;
        }
        // afreecatv
        if (starts_with(url, "https://api.m.sooplive.com/station/video/a/view")) {
            if (contains(body, "nTitleNo=111")) return FetchResult{kVod111, url};
            if (contains(body, "nTitleNo=222")) return FetchResult{kVod222, url};
            if (contains(body, "nTitleNo=333")) return FetchResult{kVod333, url};
            if (contains(body, "nTitleNo=444")) return FetchResult{kVod444, url};
            if (contains(body, "nTitleNo=555")) return FetchResult{kVod555, url};
            if (contains(body, "nTitleNo=666")) return FetchResult{kVod666, url};
            if (contains(body, "nTitleNo=777")) return FetchResult{kVod777, url};
            if (contains(body, "nTitleNo=888")) return FetchResult{kVod888, url};
        }
        if (starts_with(url, "https://api.m.sooplive.com/catchstory/a/view"))
            return FetchResult{kCatch, url};
        if (starts_with(url, "https://live.sooplive.com/api/private_auth.php"))
            return FetchResult{"ok", url};
        if (starts_with(url, "https://live.sooplive.com/afreeca/player_live_api.php")) {
            if (contains(body, "bid=liveuser")) return FetchResult{kChanLive, url};
            if (contains(body, "bid=offline")) return FetchResult{kChanOffline, url};
            if (contains(body, "bid=subonly")) return FetchResult{kChanSub, url};
            if (contains(body, "bid=pwchan")) return FetchResult{kChanPw, url};
            if (contains(body, "bid=ended")) return FetchResult{kChanEnded, url};
            if (contains(body, "bid=toksub")) return FetchResult{kChanTokSub, url};
            if (contains(body, "bid=unknown")) return FetchResult{kChanUnknown, url};
            if (contains(body, "bno=237852185")) return FetchResult{kTokenAid, url};
            if (contains(body, "bno=999")) return FetchResult{kTokenAid999, url};
            if (contains(body, "bno=888")) return FetchResult{kTokenEnded, url};
            if (contains(body, "bno=777")) return FetchResult{kTokenSub, url};
        }
        if (contains(url, "broad_stream_assign.html")) {
            if (contains(url, "return_type=custom_cdn"))
                return FetchResult{"{}", url};
            return FetchResult{
                R"G53({"view_url": "https://cdn.example.com/soop/live.m3u8"})G53",
                url};
        }
        if (starts_with(url, "https://st.sooplive.com/api/get_station_status.php"))
            return FetchResult{kStation, url};
        if (starts_with(url, "https://chapi.sooplive.com/api/")) {
            if (contains(url, "/vods/review")) return FetchResult{kUserReview, url};
            if (contains(url, "/vods/all")) return FetchResult{kUserAll, url};
        }
        // vrt
        if (contains(url, "media-services-public.vrt.be") &&
            contains(url, "/tokens"))
            return FetchResult{R"G53({"vrtPlayerToken": "player-token"})G53", url};
        if (contains(url, "media-services-public.vrt.be") &&
            contains(url, "/videos/")) {
            if (contains(url, "/videos/pub1$vid1")) return FetchResult{kVrtNewsStream, url};
            if (contains(url, "/videos/vid2")) return FetchResult{kVrtSporzaStream, url};
            if (contains(url, "/videos/vrtmax1")) return FetchResult{kVrtMaxStream, url};
            if (contains(url, "/videos/geo1")) return FetchResult{kVrtGeoStream, url};
            if (contains(url, "/videos/login1")) return FetchResult{kVrtLoginStream, url};
            if (contains(url, "/videos/nf1")) return FetchResult{kVrtNfStream, url};
            if (contains(url, "/videos/drm1")) return FetchResult{kVrtDrmStream, url};
            if (contains(url, "/videos/dako1") || contains(url, "/videos/dako2") ||
                contains(url, "/videos/radio1vid") ||
                contains(url, "/videos/radio2vid"))
                return FetchResult{kVrtHlsStream, url};
        }
        if (starts_with(url, "https://www.vrt.be/vrtnws/"))
            return FetchResult{kVrtNewsPage, url};
        if (starts_with(url, "https://sporza.be/"))
            return FetchResult{kSporzaPage, url};
        if (contains(url, "vrtnu-api/graphql")) {
            if (contains(body, "meisjes-s6a5")) return FetchResult{kVrtMaxGql, url};
            if (contains(body, "geo-ep")) return FetchResult{kVrtGeoGql, url};
            if (contains(body, "login-ep")) return FetchResult{kVrtLoginGql, url};
            if (contains(body, "nf-ep")) return FetchResult{kVrtNfGql, url};
        }
        if (starts_with(url, "https://dagelijksekost.een.be/gerechten/drm-dish"))
            return FetchResult{kDakoDrmPage, url};
        if (starts_with(url, "https://dagelijksekost.een.be/gerechten/dish-two"))
            return FetchResult{kDakoPage2, url};
        if (starts_with(url, "https://dagelijksekost.een.be/gerechten/"))
            return FetchResult{kDakoPage, url};
        if (starts_with(url, "https://radio1.be/luister/"))
            return FetchResult{kRadioPage, url};
        if (starts_with(url, "https://radio1.be/lees/"))
            return FetchResult{kRadioPage2, url};
        // mixcloud (GraphQL query arrives raw in ?query= here)
        if (starts_with(url, "https://app.mixcloud.com/graphql")) {
            if (contains(url, "cloudcastLookup")) {
                if (contains(url, "slug: \"mix-one\"")) return FetchResult{kMixTrack, url};
                if (contains(url, "slug: \"notfound\"")) return FetchResult{kMixNotFound, url};
                if (contains(url, "slug: \"restricted-tracklist\"")) return FetchResult{kMixRestrictedTracklist, url};
                if (contains(url, "slug: \"restricted-repeat\"")) return FetchResult{kMixRestrictedRepeat, url};
                if (contains(url, "slug: \"restricted-other\"")) return FetchResult{kMixRestrictedOther, url};
                if (contains(url, "slug: \"exclusive\"")) return FetchResult{kMixExclusive, url};
            }
            if (contains(url, "userLookup")) {
                if (contains(url, "favorites")) return FetchResult{kMixFavorites, url};
                if (contains(url, "after: \"cursor1\"")) return FetchResult{kMixUserPage2, url};
                return FetchResult{kMixUserPage1, url};
            }
            if (contains(url, "playlistLookup"))
                return FetchResult{kMixPlaylist, url};
        }
        // ted
        if (starts_with(url, "https://www.ted.com/talks/talk-title"))
            return FetchResult{ted_talk_page(), url};
        if (starts_with(url, "https://www.ted.com/talks/min-talk"))
            return FetchResult{ted_talk_min_page(), url};
        if (starts_with(url, "https://www.ted.com/talks/ext-yt"))
            return FetchResult{ted_external_yt_page(), url};
        if (starts_with(url, "https://www.ted.com/talks/ext-uri"))
            return FetchResult{ted_external_uri_page(), url};
        if (starts_with(url, "https://www.ted.com/series/"))
            return FetchResult{ted_series_page(), url};
        if (starts_with(url, "https://www.ted.com/playlists/171/"))
            return FetchResult{ted_playlist_page(), url};
        if (starts_with(url, "https://www.ted.com/playlists/min"))
            return FetchResult{ted_playlist_min_page(), url};
        return std::nullopt;
    };
    return make_context(fetch, params);
}

static std::string strf(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_string()) ? f->as_string() : std::string("\x01");
}
static double numf(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_number()) ? f->as_number() : -1;
}
static bool is_null_field(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return f && f->is_null();
}
static size_t arr_size(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_array()) ? f->as_array().size() : 0;
}
static std::string arr_str(const Value& v, const char* key, size_t i) {
    const Value* f = v.find(key);
    if (!f || !f->is_array() || i >= f->as_array().size()) return "\x01";
    const Value& e = f->as_array()[i];
    return e.is_string() ? e.as_string() : std::string("\x01");
}
static const Value& fmt_at(const Value& info, size_t i) {
    static const Value kEmpty = Value::object({});
    const Value* f = info.find("formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return kEmpty;
    return f->as_array()[i];
}
static std::string fmt_id(const Value& info, size_t i) {
    return strf(fmt_at(info, i), "format_id");
}
static std::string fmt_url(const Value& info, size_t i) {
    return strf(fmt_at(info, i), "url");
}
static const Value& entry_at(const Value& info, size_t i) {
    static const Value kEmpty = Value::object({});
    const Value* e = info.find("entries");
    if (!e || !e->is_array() || i >= e->as_array().size()) return kEmpty;
    return e->as_array()[i];
}
static std::string entry_str(const Value& info, size_t i, const char* key) {
    return strf(entry_at(info, i), key);
}
static double entry_num(const Value& info, size_t i, const char* key) {
    return numf(entry_at(info, i), key);
}
static size_t subs_size(const Value& info, const char* lang) {
    const Value* f = info.find("subtitles");
    if (!f || !f->is_object()) return 0;
    const Value* arr = f->find(lang);
    return (arr && arr->is_array()) ? arr->as_array().size() : 0;
}
static std::string subs_str(const Value& info, const char* lang, size_t i,
                            const char* key) {
    const Value* f = info.find("subtitles");
    if (!f || !f->is_object()) return "\x01";
    const Value* arr = f->find(lang);
    if (!arr || !arr->is_array() || i >= arr->as_array().size()) return "\x01";
    return strf(arr->as_array()[i], key);
}
static std::string error_msg(const std::function<Value()>& fn) {
    try {
        fn();
    } catch (const std::exception& e) {
        return e.what();
    }
    return "";
}

static std::vector<std::shared_ptr<InfoExtractor>> ies() {
    std::vector<std::shared_ptr<InfoExtractor>> out;
    register_final53_extractors(out);
    return out;
}
static Value extract(const std::string& ie_key, const std::string& url,
                     ExtractContext& ctx) {
    for (auto& ie : ies())
        if (ie->ie_key() == ie_key) return ie->real_extract(url, ctx);
    return Value();
}

int main() {
    auto ctx = ctx_for();

    // ---- registration / routing ----
    {
        auto all = ies();
        CHECK_EQ(all.size(), 15);
        CHECK_EQ(all[0]->ie_key(), "AfreecaTV");
        CHECK_EQ(all[3]->ie_key(), "AfreecaTVUser");
        CHECK_EQ(all[4]->ie_key(), "VRT");
        CHECK_EQ(all[5]->ie_key(), "VrtNU");
        CHECK_EQ(all[8]->ie_key(), "MixcloudUser");
        CHECK_EQ(all[10]->ie_key(), "Mixcloud");
        CHECK_EQ(all[14]->ie_key(), "TedEmbed");
        for (auto& ie : all) CHECK(ie->working());
        auto first_key = [&](const char* url) {
            for (auto& ie : all)
                if (ie->suitable(url)) return ie->ie_key();
            return std::string("");
        };
        CHECK_EQ(first_key("https://vod.sooplive.com/player/111"), "AfreecaTV");
        CHECK_EQ(first_key("https://vod.sooplive.com/player/103247/catchstory"),
                 "AfreecaTVCatchStory");
        CHECK_EQ(first_key("https://play.sooplive.com/liveuser/237852185"),
                 "AfreecaTVLive");
        CHECK_EQ(first_key("https://www.sooplive.com/station/devil0108/vod/review"),
                 "AfreecaTVUser");
        CHECK_EQ(first_key("https://www.vrt.be/vrtnws/nl/2019/05/15/slug/"), "VRT");
        CHECK_EQ(first_key("https://sporza.be/nl/2019/05/15/slug/"), "VRT");
        CHECK_EQ(first_key("https://www.vrt.be/vrtmax/a-z/meisjes/6/meisjes-s6a5/"),
                 "VrtNU");
        CHECK_EQ(first_key("https://dagelijksekost.een.be/gerechten/dish-one"),
                 "DagelijkseKost");
        CHECK_EQ(first_key("https://radio1.be/luister/select/show/item"), "Radio1Be");
        // MixcloudUser/Playlist route before Mixcloud (dropped lookahead)
        CHECK_EQ(first_key("https://www.mixcloud.com/alice/"), "MixcloudUser");
        CHECK_EQ(first_key("https://www.mixcloud.com/alice/favorites/"),
                 "MixcloudUser");
        CHECK_EQ(first_key("https://www.mixcloud.com/alice/playlists/my-list/"),
                 "MixcloudPlaylist");
        CHECK_EQ(first_key("https://www.mixcloud.com/alice/mix-one/"), "Mixcloud");
        // Python lookahead: slug starting with a reserved word is not
        // a Mixcloud cloudcast (streaming-*, uploads-* included).
        CHECK_EQ(first_key("https://www.mixcloud.com/alice/streaming-mix/"),
                 "");
        CHECK_EQ(first_key("https://www.mixcloud.com/alice/uploads-x/"), "");
        CHECK_EQ(first_key("https://www.ted.com/talks/talk-title"), "TedTalk");
        CHECK_EQ(first_key("https://www.ted.com/series/the_way_we_work"), "TedSeries");
        CHECK_EQ(first_key("https://www.ted.com/playlists/171/popular"), "TedPlaylist");
        CHECK_EQ(first_key("https://embed.ted.com/talks/talk-title"), "TedEmbed");
        CHECK_EQ(first_key("https://embed-ssl.ted.com/talks/talk-title"), "TedEmbed");
    }

    // ---- afreecatv ----
    {
        Value info = extract("AfreecaTV", "https://vod.sooplive.com/player/111", ctx);
        CHECK_EQ(strf(info, "id"), "KEY1");
        CHECK_EQ(strf(info, "title"), "Single VOD");
        CHECK_EQ(strf(info, "uploader"), "Nick One");
        CHECK_EQ(strf(info, "uploader_id"), "bjone");
        CHECK_EQ(numf(info, "duration"), 3661);
        CHECK_EQ(numf(info, "timestamp"), 1704132245);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_id(info, 0), "http");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/soop/single.mp4");
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
        const Value* thumbs = info.find("thumbnails");
        CHECK_EQ(strf(thumbs->as_array()[0], "url"),
                 "https://videoimg.sooplive.com/thumb.php?no=111");
        CHECK_EQ(strf(thumbs->as_array()[0], "ext"), "jpg");
    }
    {
        Value info = extract("AfreecaTV",
                             "https://vod.sooplive.com/PLAYER/STATION/222", ctx);
        CHECK_EQ(strf(info, "_type"), "multi_video");
        CHECK_EQ(strf(info, "id"), "222");
        CHECK_EQ(strf(info, "title"), "Multi VOD");
        CHECK_EQ(numf(info, "duration"), 7200);
        CHECK_EQ(numf(info, "timestamp"), 1706900706);
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "KEY2A");
        CHECK_EQ(entry_str(info, 0, "title"), "Multi VOD (part 1)");
        CHECK_EQ(entry_num(info, 0, "duration"), 3600);
        CHECK_EQ(entry_num(info, 0, "timestamp"), 1706900706);
        CHECK_EQ(arr_size(entry_at(info, 0), "formats"), 2);
        CHECK_EQ(fmt_id(entry_at(info, 0), 0), "hls-800");
        CHECK_EQ(fmt_id(entry_at(info, 0), 1), "hls-2500");
        CHECK_EQ(entry_str(info, 1, "id"), "222_2");
        CHECK_EQ(entry_str(info, 1, "title"), "Multi VOD (part 2)");
        CHECK_EQ(fmt_id(entry_at(info, 1), 0), "http");
    }
    {
        Value info = extract("AfreecaTV", "https://vod.sooplive.com/player/333", ctx);
        CHECK_EQ(strf(info, "id"), "KEY3");
        CHECK_EQ(numf(info, "duration"), 600);
        CHECK_EQ(numf(info, "timestamp"), 1709496367);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(strf(fmt_at(info, 0), "protocol"), "soopvod");
        const Value* refresh = fmt_at(info, 0).find("_cookie_refresh_params");
        CHECK(refresh != nullptr);
        CHECK_EQ(strf(*refresh, "m3u8_url"),
                 "https://cdn.example.com/soop/sub.m3u8");
        CHECK_EQ(strf(*refresh, "strm_id"), "bjthree");
        CHECK_EQ(strf(*refresh, "video_id"), "333");
        CHECK(numf(*refresh, "_last_refresh") > 0);
    }
    CHECK(contains(error_msg([&] {
              return extract("AfreecaTV", "https://vod.sooplive.com/player/444", ctx);
          }),
          "The VOD does not exist"));
    CHECK(contains(error_msg([&] {
              return extract("AfreecaTV", "https://vod.sooplive.com/player/555", ctx);
          }),
          "This VOD is private"));
    CHECK(contains(error_msg([&] {
              return extract("AfreecaTV", "https://vod.sooplive.com/player/666", ctx);
          }),
          "Only users older than 19"));
    {
        Value info = extract("AfreecaTV", "https://vod.sooplive.com/player/777", ctx);
        CHECK_EQ(strf(info, "id"), "777_1");
        CHECK_EQ(strf(info, "title"), "Adult Partial");
        CHECK_EQ(numf(info, "duration"), 120);
        CHECK_EQ(numf(info, "timestamp"), 1712264828);
    }
    CHECK(contains(error_msg([&] {
              return extract("AfreecaTV", "https://vod.sooplive.com/player/888", ctx);
          }),
          "This VOD is for subscribers only"));
    {
        Value info = extract("AfreecaTVCatchStory",
                             "https://vod.sooplive.com/player/103247/catchstory", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "103247");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "CKEY1");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://cdn.example.com/soop/catch1.mp4");
        CHECK_EQ(entry_num(info, 0, "duration"), 30);
        CHECK_EQ(entry_str(info, 0, "title"), "Catch One");
        CHECK_EQ(entry_str(info, 0, "uploader_id"), "catcher1");
        CHECK_EQ(entry_num(info, 0, "timestamp"), 1700000000);
        CHECK_EQ(entry_str(info, 1, "title"), "Catch Two");
        CHECK_EQ(entry_num(info, 1, "duration"), 45);
        CHECK(entry_at(info, 1).find("id") == nullptr);
    }
    {
        // CDN retry: custom_cdn yields no view_url, gcp_cdn succeeds.
        Value info = extract("AfreecaTVLive",
                             "https://play.sooplive.com/liveuser/237852185", ctx);
        CHECK_EQ(strf(info, "id"), "237852185");
        CHECK_EQ(strf(info, "title"), "Live Title");
        CHECK_EQ(strf(info, "uploader"), "Live Nick");
        CHECK_EQ(strf(info, "uploader_id"), "liveuser");
        CHECK_EQ(numf(info, "timestamp"), 1704132245);
        CHECK(info.find("is_live") && info.find("is_live")->as_bool());
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(strf(fmt_at(info, 0), "manifest_url"),
                 "https://cdn.example.com/soop/live.m3u8?aid=aid123");
        const Value* headers = info.find("http_headers");
        CHECK_EQ(strf(*headers, "Referer"),
                 "https://play.sooplive.com/liveuser/237852185");
    }
    CHECK(contains(error_msg([&] {
              return extract("AfreecaTVLive", "https://play.sooplive.com/offline", ctx);
          }),
          "offline: The channel is not currently live"));
    CHECK(contains(error_msg([&] {
              return extract("AfreecaTVLive", "https://play.sooplive.com/subonly", ctx);
          }),
          "streaming for subscribers only"));
    CHECK(contains(error_msg([&] {
              return extract("AfreecaTVLive", "https://play.sooplive.com/unknown", ctx);
          }),
          "Unable to extract broadcast number"));
    CHECK(contains(error_msg([&] {
              return extract("AfreecaTVLive", "https://play.sooplive.com/pwchan", ctx);
          }),
          "--video-password"));
    {
        auto pw_ctx = ctx_for(Value::object({{"videopassword", Value("pw123")}}));
        Value info = extract("AfreecaTVLive", "https://play.sooplive.com/pwchan",
                             pw_ctx);
        CHECK_EQ(strf(info, "id"), "999");
        CHECK_EQ(strf(info, "title"), "PW Live");
        CHECK_EQ(strf(fmt_at(info, 0), "manifest_url"),
                 "https://cdn.example.com/soop/live.m3u8?aid=aid999");
    }
    CHECK(contains(error_msg([&] {
              return extract("AfreecaTVLive", "https://play.sooplive.com/ended", ctx);
          }),
          "This livestream has ended"));
    CHECK(contains(error_msg([&] {
              return extract("AfreecaTVLive", "https://play.sooplive.com/toksub", ctx);
          }),
          "This livestream is for subscribers only"));
    {
        Value info = extract(
            "AfreecaTVUser",
            "https://www.sooplive.com/station/devil0108/vod/review", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "devil0108");
        CHECK_EQ(strf(info, "title"), "devil0108 - review");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "_type"), "url");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "AfreecaTV");
        CHECK_EQ(entry_str(info, 0, "id"), "111");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://vod.sooplive.com/player/111/");
        CHECK_EQ(entry_str(info, 1, "title"), "Multi VOD");
        Value all = extract("AfreecaTVUser",
                            "https://www.sooplive.com/station/devil0108/vod", ctx);
        CHECK_EQ(strf(all, "title"), "devil0108 - all");
        CHECK_EQ(arr_size(all, "entries"), 1);
        CHECK_EQ(entry_str(all, 0, "id"), "333");
    }

    // ---- vrt ----
    {
        Value info = extract(
            "VRT", "https://www.vrt.be/vrtnws/nl/2019/05/15/news-slug/", ctx);
        CHECK_EQ(strf(info, "id"), "pub1$vid1");
        CHECK_EQ(strf(info, "title"), "VRT News Title");
        CHECK_EQ(strf(info, "description"), "Short description.");
        CHECK_NEAR(numf(info, "duration"), 31.2, 1e-9);
        CHECK_EQ(strf(info, "thumbnail"), "https://images.vrt.be/poster1.jpg");
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "canvas pub1$vid1");
        CHECK_EQ(arr_size(info, "formats"), 9);
        CHECK_EQ(fmt_id(info, 0), "HLS-800");
        CHECK_EQ(fmt_id(info, 2), "MPEG_DASH-v720");
        CHECK_EQ(fmt_id(info, 4), "HDS-800");
        CHECK_EQ(fmt_id(info, 6), "mss-video-1500");
        CHECK_EQ(fmt_id(info, 8), "PROGRESSIVE");
        CHECK_EQ(fmt_url(info, 8), "https://cdn.example.com/vrt/prog.mp4");
        CHECK_EQ(subs_size(info, "en"), 1);
        CHECK_EQ(subs_str(info, "en", 0, "url"),
                 "https://cdn.example.com/vrt/subs_en.m3u8");
        CHECK_EQ(subs_size(info, "nl"), 1);
        CHECK_EQ(subs_str(info, "nl", 0, "url"),
                 "https://cdn.example.com/vrt/closed.vtt");
    }
    {
        Value info = extract("VRT", "https://sporza.be/nl/2019/05/15/sporza-slug/",
                             ctx);
        CHECK_EQ(strf(info, "id"), "vid2");
        CHECK(info.find("title") == nullptr);
        CHECK(is_null_field(info, "description"));  // '…' -> None
        CHECK_NEAR(numf(info, "duration"), 115.17, 1e-9);
        CHECK_EQ(strf(info, "thumbnail"), "https://images.vrt.be/sporza.jpg");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "HLS_AES-800");
    }
    {
        Value info = extract(
            "VrtNU", "https://www.vrt.be/vrtmax/a-z/meisjes/6/meisjes-s6a5/", ctx);
        CHECK_EQ(strf(info, "id"), "vrtmax1");
        CHECK_EQ(strf(info, "display_id"), "meisjes-s6a5");
        CHECK_EQ(strf(info, "title"), "Week 5");
        CHECK_EQ(strf(info, "description"), "Episode description.");
        CHECK_EQ(strf(info, "series"), "Meisjes");
        CHECK_EQ(strf(info, "season"), "6");
        CHECK_EQ(numf(info, "season_number"), 6);
        CHECK_EQ(strf(info, "season_id"), "1684157692901");
        CHECK_EQ(strf(info, "episode"), "Week 5");
        CHECK_EQ(numf(info, "episode_number"), 5);
        CHECK_EQ(strf(info, "episode_id"), "1684157692901");
        CHECK_EQ(numf(info, "age_limit"), 12);
        CHECK_EQ(strf(info, "channel"), "ketnet");
        CHECK_EQ(numf(info, "duration"), 1400);
        CHECK_EQ(numf(info, "timestamp"), 1685262600);
        CHECK_EQ(strf(info, "thumbnail"), "https://images.vrt.be/max.jpg");
        // JSON-LD VideoObject fields survive the episode overrides.
        CHECK_EQ(strf(info, "uploader"), "VRT Author");
        CHECK_EQ(numf(info, "view_count"), 4242);
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/vrt/vo.mp4");
        CHECK_EQ(strf(info, "ext"), "mp4");
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "alpha");
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "canvas vrtmax1");
        CHECK_EQ(arr_str(info, "_old_archive_ids", 1), "ketnet vrtmax1");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(subs_size(info, "nl"), 1);
        CHECK_EQ(subs_str(info, "nl", 0, "url"),
                 "https://cdn.example.com/vrt/max.vtt");
    }
    CHECK(contains(error_msg([&] {
              return extract("VrtNU",
                             "https://www.vrt.be/vrtmax/a-z/show/1/geo-ep/", ctx);
          }),
          "geo restriction"));
    CHECK(contains(error_msg([&] {
              return extract("VrtNU",
                             "https://www.vrt.be/vrtmax/a-z/show/1/login-ep/", ctx);
          }),
          "only available for registered users"));
    CHECK(contains(error_msg([&] {
              return extract("VrtNU",
                             "https://www.vrt.be/vrtmax/a-z/show/1/nf-ep/", ctx);
          }),
          "Unable to extract formats: SOMETHING_ELSE"));
    {
        Value info = extract("DagelijkseKost",
                             "https://dagelijksekost.een.be/gerechten/dish-one",
                             ctx);
        CHECK_EQ(strf(info, "id"), "dako1");
        CHECK_EQ(strf(info, "display_id"), "dish-one");
        CHECK_EQ(strf(info, "title"), "Dish Title");
        CHECK_EQ(strf(info, "description"), "Dish description.");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "canvas dako1");
        Value info2 = extract("DagelijkseKost",
                              "https://dagelijksekost.een.be/gerechten/dish-two",
                              ctx);
        CHECK_EQ(strf(info2, "id"), "dako2");
        CHECK_EQ(strf(info2, "title"), "Twitter Dish Two");
        CHECK_EQ(strf(info2, "description"), "OG dish two.");
    }
    CHECK(contains(error_msg([&] {
              return extract("DagelijkseKost",
                             "https://dagelijksekost.een.be/gerechten/drm-dish",
                             ctx);
          }),
          "drm1: This video is DRM protected"));
    {
        Value info = extract("Radio1Be",
                             "https://radio1.be/luister/select/show/item-one", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "radio-item-1");
        CHECK_EQ(strf(info, "title"), "Radio Item Title");
        CHECK_EQ(strf(info, "description"), "Radio description.");
        CHECK_EQ(strf(info, "display_id"), "show/item-one");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/og.jpg");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "radio1vid");
        CHECK_EQ(entry_str(info, 0, "title"), "Para One");
        CHECK_EQ(entry_str(info, 0, "description"), "Body one.");
        CHECK_EQ(arr_size(entry_at(info, 0), "formats"), 2);
        CHECK_EQ(entry_str(info, 1, "id"), "radio2vid");
        CHECK_EQ(entry_str(info, 1, "description"), "Body two.");
        Value info2 = extract("Radio1Be", "https://radio1.be/lees/item-two", ctx);
        CHECK(info2.find("id") == nullptr);
        CHECK_EQ(strf(info2, "title"), "OG Title | TED Talks");
        CHECK_EQ(strf(info2, "description"), "Content fallback.");
        CHECK_EQ(strf(info2, "display_id"), "item-two");
        CHECK_EQ(arr_size(info2, "entries"), 1);
    }

    // ---- mixcloud ----
    {
        Value info = extract("Mixcloud", "https://www.mixcloud.com/alice/mix-one/",
                             ctx);
        CHECK_EQ(strf(info, "id"), "alice_mix-one");
        CHECK_EQ(strf(info, "title"), "Mix One");
        CHECK_EQ(strf(info, "description"), "Mix description.");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/mix/thumb.jpg");
        CHECK_EQ(numf(info, "timestamp"), 1321360496);
        CHECK_EQ(numf(info, "duration"), 3723);
        CHECK_EQ(strf(info, "uploader"), "Alice A");
        CHECK_EQ(strf(info, "uploader_id"), "alice");
        CHECK_EQ(strf(info, "uploader_url"), "https://www.mixcloud.com/alice/");
        CHECK_EQ(numf(info, "view_count"), 12345);
        CHECK_EQ(numf(info, "like_count"), 42);
        CHECK_EQ(numf(info, "repost_count"), 7);
        CHECK_EQ(numf(info, "comment_count"), 3);
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "jazz");
        CHECK_EQ(arr_str(info, "tags", 1), "soul");
        CHECK_EQ(arr_size(info, "artists"), 2);
        CHECK_EQ(arr_str(info, "artists", 1), "Artist B");
        CHECK_EQ(arr_size(info, "formats"), 5);
        CHECK_EQ(fmt_id(info, 0), "http");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/mix/track.m4a");
        CHECK_EQ(strf(fmt_at(info, 0), "vcodec"), "none");
        const Value* dl = fmt_at(info, 0).find("downloader_options");
        CHECK_EQ(numf(*dl, "http_chunk_size"), 5242880);
        CHECK_EQ(fmt_id(info, 1), "hls-800");
        CHECK_EQ(fmt_id(info, 3), "dash-v720");
        CHECK_EQ(arr_size(info, "comments"), 2);
        const Value* comments = info.find("comments");
        CHECK_EQ(strf(comments->as_array()[0], "text"), "Great mix!");
        CHECK_EQ(strf(comments->as_array()[0], "author"), "Commenter");
        CHECK_EQ(strf(comments->as_array()[0], "author_id"), "commenter1");
        CHECK_EQ(numf(comments->as_array()[0], "timestamp"), 1704164645);
        CHECK_EQ(strf(comments->as_array()[1], "text"), "Second");
    }
    CHECK(contains(error_msg([&] {
              return extract("Mixcloud", "https://www.mixcloud.com/alice/notfound/",
                             ctx);
          }),
          "Track not found"));
    CHECK(contains(error_msg([&] {
              return extract("Mixcloud",
                             "https://www.mixcloud.com/alice/restricted-tracklist/",
                             ctx);
          }),
          "licensing restrictions"));
    CHECK(contains(error_msg([&] {
              return extract("Mixcloud",
                             "https://www.mixcloud.com/alice/restricted-repeat/",
                             ctx);
          }),
          "play limit"));
    CHECK(contains(error_msg([&] {
              return extract("Mixcloud",
                             "https://www.mixcloud.com/alice/restricted-other/", ctx);
          }),
          "Track is restricted"));
    CHECK(contains(error_msg([&] {
              return extract("Mixcloud", "https://www.mixcloud.com/alice/exclusive/",
                             ctx);
          }),
          "only available for registered users"));
    {
        Value info = extract("MixcloudUser", "https://www.mixcloud.com/alice/", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "alice_uploads");
        CHECK_EQ(strf(info, "title"), "Alice A (uploads)");
        CHECK_EQ(strf(info, "description"), "Alice bio.");
        CHECK_EQ(arr_size(info, "entries"), 4);
        CHECK_EQ(entry_str(info, 0, "id"), "alice_mix-one");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "Mixcloud");
        CHECK_EQ(entry_str(info, 1, "id"), "bob_mix-two");
        CHECK_EQ(entry_str(info, 2, "id"), "alice_mix-three");
        CHECK_EQ(entry_str(info, 3, "url"),
                 "https://www.mixcloud.com/alice/mix-four/");
        CHECK(entry_at(info, 3).find("id") == nullptr);
        Value fav = extract("MixcloudUser",
                            "https://www.mixcloud.com/alice/favorites/", ctx);
        CHECK_EQ(strf(fav, "id"), "alice_favorites");
        CHECK_EQ(strf(fav, "title"), "Alice A (favorites)");
        CHECK_EQ(arr_size(fav, "entries"), 1);
        CHECK_EQ(entry_str(fav, 0, "id"), "carol_fav-one");
    }
    {
        Value info = extract("MixcloudPlaylist",
                             "https://www.mixcloud.com/alice/playlists/my-list/",
                             ctx);
        CHECK_EQ(strf(info, "id"), "alice_my-list");
        CHECK_EQ(strf(info, "title"), "Playlist Name");
        CHECK_EQ(strf(info, "description"), "Playlist description.");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "id"), "alice_mix-one");
    }

    // ---- ted ----
    {
        Value info = extract("TedTalk", "https://www.ted.com/talks/talk-title", ctx);
        CHECK_EQ(strf(info, "id"), "86532");
        CHECK_EQ(strf(info, "title"), "Talk Title");
        CHECK_EQ(strf(info, "uploader"), "Jane Speaker");
        CHECK_EQ(strf(info, "thumbnail"), "https://pi.tedcdn.com/thumb.jpg");
        CHECK_EQ(strf(info, "description"), "Talk description.");
        CHECK_EQ(numf(info, "duration"), 679);
        CHECK_EQ(numf(info, "view_count"), 1234567);
        CHECK_EQ(strf(info, "upload_date"), "20220114");
        CHECK_EQ(strf(info, "release_date"), "20211201");
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "tech");
        CHECK_EQ(arr_size(info, "formats"), 7);
        CHECK_EQ(fmt_id(info, 0), "hls-600");
        CHECK_EQ(fmt_id(info, 1), "hls-1200");
        CHECK_EQ(fmt_id(info, 2), "hls-2500");
        CHECK_EQ(fmt_id(info, 3), "h264-600k");
        CHECK_EQ(numf(fmt_at(info, 3), "tbr"), 600);
        CHECK_EQ(fmt_id(info, 4), "h264-1200k");
        CHECK_EQ(fmt_id(info, 5), "rtmp-low");
        CHECK_EQ(fmt_url(info, 5), "rtmp://streamer.example.com/app");
        CHECK_EQ(strf(fmt_at(info, 5), "play_path"), "mp4:talk.flv");
        CHECK_EQ(strf(fmt_at(info, 5), "ext"), "flv");
        CHECK_EQ(numf(fmt_at(info, 5), "width"), 640);
        CHECK_EQ(fmt_id(info, 6), "audio");
        CHECK_EQ(strf(fmt_at(info, 6), "vcodec"), "none");
        CHECK_EQ(subs_size(info, "en"), 0);
    }
    {
        Value info = extract("TedTalk", "https://www.ted.com/talks/min-talk", ctx);
        CHECK_EQ(strf(info, "id"), "12345");
        CHECK_EQ(strf(info, "title"), "OG Title | TED Talks");
        CHECK_EQ(strf(info, "description"), "OG description.");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/og.jpg");
        CHECK_EQ(numf(info, "duration"), 654);
        CHECK(is_null_field(info, "uploader"));
        CHECK(is_null_field(info, "view_count"));
        CHECK(is_null_field(info, "upload_date"));
        CHECK(is_null_field(info, "release_date"));
        CHECK(is_null_field(info, "tags"));
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_id(info, 0), "h264-800k");
    }
    {
        Value info = extract("TedTalk", "https://www.ted.com/talks/ext-yt", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "url"), "https://www.youtube.com/watch?v=abc123");
        Value info2 = extract("TedTalk", "https://www.ted.com/talks/ext-uri", ctx);
        CHECK_EQ(strf(info2, "_type"), "url");
        CHECK_EQ(strf(info2, "url"), "https://vimeo.com/12345");
    }
    {
        Value info = extract("TedSeries",
                             "https://www.ted.com/series/the_way_we_work", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "8");
        CHECK_EQ(strf(info, "title"), "The Way We Work");
        CHECK_EQ(strf(info, "series"), "The Way We Work");
        CHECK(is_null_field(info, "season_number"));
        CHECK_EQ(strf(info, "description"), "OG description.");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "ie_key"), "TedTalk");
        CHECK_EQ(entry_str(info, 0, "url"), "https://www.ted.com/talks/s1e1");
        CHECK_EQ(entry_str(info, 2, "url"), "https://www.ted.com/talks/s2e1");
        Value season = extract(
            "TedSeries", "https://www.ted.com/series/the_way_we_work#season_2", ctx);
        CHECK_EQ(strf(season, "id"), "8_2");
        CHECK_EQ(strf(season, "title"), "The Way We Work Season 2");
        CHECK_EQ(numf(season, "season_number"), 2);
        CHECK_EQ(arr_size(season, "entries"), 1);
        CHECK_EQ(entry_str(season, 0, "url"), "https://www.ted.com/talks/s2e1");
    }
    {
        Value info = extract("TedPlaylist",
                             "https://www.ted.com/playlists/171/popular", ctx);
        CHECK_EQ(strf(info, "id"), "171");
        CHECK_EQ(strf(info, "title"), "Popular Talks");
        CHECK_EQ(strf(info, "description"), "OG description.");
        CHECK_EQ(arr_size(info, "entries"), 2);
        Value min = extract("TedPlaylist", "https://www.ted.com/playlists/min", ctx);
        CHECK(min.find("id") == nullptr);
        CHECK_EQ(strf(min, "title"), "OG Title");
        CHECK_EQ(arr_size(min, "entries"), 1);
    }
    {
        Value info = extract("TedEmbed", "https://embed.ted.com/talks/talk-title",
                             ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "ie_key"), "TedTalk");
        CHECK_EQ(strf(info, "url"), "https://www.ted.com/talks/talk-title");
        Value ssl = extract("TedEmbed",
                            "https://embed-ssl.ted.com/talks/talk-title", ctx);
        CHECK_EQ(strf(ssl, "url"), "https://www.ted.com/talks/talk-title");
    }

    return test_finish("test_extractors_group53");
}
