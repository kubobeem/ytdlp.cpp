// Tests for src/extractors_group35.cpp (site extractors, group 35:
// NHK / CBS News / NetEase Music).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group35.py; expected values are from running it
// against upstream Python yt-dlp.
#include "extractor_base.hpp"
#include "extractors_group35.hpp"
#include "aes.hpp"
#include "utils_url.hpp"

#include <cstring>
#include <ctime>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G35(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G35";
static const char* kM3u8Media = R"G35(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-TARGETDURATION:10
#EXT-X-MEDIA-SEQUENCE:0
#EXTINF:10.0,
seg1.ts
#EXTINF:10.0,
seg2.ts
)G35";
static const char* kM3u8Anvato = R"G35(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360
https://cdn.example.com/cbs/anvato-6376747-low.m3u8
)G35";
static const char* kF4m = R"G35(<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <baseURL>https://cdn.example.com/vod/</baseURL>
  <mimeType>video/mp4</mimeType>
  <media bitrate="800" width="640" height="360" url="low.mp4"/>
  <media bitrate="2500" width="1280" height="720" url="https://other.example.com/high.mp4"/>
</manifest>)G35";

// ---- nhk ----
static const char* kNhkEpVideo = R"G35({"id": "2049165", "lang": "en", "title": "Choshi Episode", "video_program": {"title": "Japan Railway Journal"}, "description": "Episode description.", "first_broadcasted_at": "2025-09-25T10:30:00+09:00", "categories": [{"name": "Biz & Tech"}], "tags": [{"name": "Trains"}, {"name": "Chiba"}], "images": [{"url": "https://cdn.example.com/nhk/ep.jpg", "width": 1280, "height": 720}, {"url": "/nhkworld/en/shows/2049165/images/small.jpg", "width": "640", "height": "360"}], "url": "/nhkworld/en/shows/2049165/", "video": {"url": "https://cdn.example.com/nhk/episode.m3u8", "duration": 1680, "published_at": "2025-09-28T12:38:00+09:00"}})G35";
static const char* kNhkClip = R"G35({"id": "9999011", "lang": "en", "title": null, "video_program": {"title": "Dining with the Chef"}, "description": "Clip description.", "categories": [{"name": "Food"}], "tags": [{"name": "Washoku"}], "images": [{"url": "https://cdn.example.com/nhk/clip.jpg", "width": 640, "height": 360}], "url": "/nhkworld/en/shows/9999011/", "video": {"url": "https://cdn.example.com/nhk/clip.m3u8", "duration": 148, "published_at": "2019-01-23T09:00:00+09:00"}})G35";
static const char* kNhkAudio = R"G35({"id": "livinginjapan-20240901-1", "lang": "en", "title": "Weekend Hiking", "audio_program": {"title": "Living in Japan"}, "description": "Audio description.", "categories": [{"name": "Interactive"}], "tags": [], "images": [{"url": "https://cdn.example.com/nhk/audio.jpg", "width": 640, "height": 360}], "url": "/nhkworld/en/shows/audio/livinginjapan-20240901-1/", "audio": {"url": "/radio/livinginjapan-20240901-1.m4a"}})G35";
static const char* kNhkExpired = R"G35({"id": "2049999", "lang": "en", "title": "Expired Episode", "video": {}})G35";
static std::string nhk_program_video() {
    return std::string("{\"items\": [") + kNhkEpVideo +
           ", {\"id\": \"2049166\", \"lang\": \"en\", \"title\": \"Second Episode\", "
           "\"video_program\": {\"title\": \"Japan Railway Journal\"}, "
           "\"description\": \"Episode description.\", "
           "\"first_broadcasted_at\": \"2025-09-25T10:30:00+09:00\", "
           "\"categories\": [{\"name\": \"Biz & Tech\"}], "
           "\"tags\": [{\"name\": \"Trains\"}, {\"name\": \"Chiba\"}], "
           "\"images\": [{\"url\": \"https://cdn.example.com/nhk/ep.jpg\", \"width\": 1280, \"height\": 720}, "
           "{\"url\": \"/nhkworld/en/shows/2049165/images/small.jpg\", \"width\": \"640\", \"height\": \"360\"}], "
           "\"url\": \"/nhkworld/en/shows/2049166/\", "
           "\"video\": {\"url\": \"https://cdn.example.com/nhk/episode2.m3u8\", \"duration\": 1500, "
           "\"published_at\": \"2025-10-05T12:38:00+09:00\"}}]}";
}
static std::string nhk_program_audio() {
    return std::string("{\"items\": [") + kNhkAudio + "]}";
}
static std::string nhk_program_clip() {
    return std::string("{\"items\": [") + kNhkClip + "]}";
}
static const char* kNhkSumoPage =
    "<html><body><h1 class=\"pProgramHero__logoText\">GRAND SUMO Highlights</h1>"
    "<p class=\"pProgramHero__description\">Sumo <b>description</b>.</p></body></html>";
static const char* kNhkAudioPage =
    "<html><body><h1 class=\"tAudioProgramMain__title\">Living in Japan</h1>"
    "<p class=\"tAudioProgramMain__info\">Audio program description.</p></body></html>";
static const char* kNhkClipPage =
    "<html><body><h1 class=\"p-programDetail__title\">Japan Railway Journal</h1>"
    "<p class=\"p-programDetail__text\">Railway description.</p></body></html>";
static const char* kNhkBangumiPage = R"G35(<html><head><script>
var r_version = "00003";
var r_duration = "0:09:59.999";
var r_upload = "2014-04-02 12:00:00";
programObj.name = "にている かな";
chapterTime.push('0:00');
chapterTime.push('3:20');
chapterTime.push('6:40');
</script></head><body>
<div class="cpTitle"><span>scene 1</span>はじめ</div>
<div class="cpTitle"><span>scene 2</span>なか &amp; つづき</div>
<div class="cpTitle"><span></span>おわり</div>
</body></html>)G35";
static const char* kNhkSubjectPage = R"G35(<html><body>
<span class="subjectName"><img src="sougou.png">総合的な学習の時間</span>
<a href="/school/sougou/q/">Q</a>
<a href="https://www.nhk.or.jp/school/sougou/rika2/">Rika2</a>
<a href="/school/sougou/q/">Q again</a>
<a href="/school/other/x/">Other</a>
</body></html>)G35";
static const char* kNhkProgramListPage = R"G35(<html><head><title>Ｑ～こどものための哲学 | NHK for School</title></head>
<body><div class="programDetail"><p>Program list description.</p></div></body></html>)G35";
static const char* kNhkProgramListJson =
    R"G35({"part": [{"part-video-dasid": "D0005150191_00000"}, {"part-video-dasid": "D0005150192_00000"}]})G35";
static const char* kNhkConfigXml = R"G35(<?xml version="1.0" encoding="UTF-8"?>
<config>
<url_program_detail>//api.example.com/nhk/detail/{broadcastEventId}</url_program_detail>
<url_program_noa>//api.example.com/nhk/noa/{area}.json</url_program_noa>
<data>
<item><area>tokyo</area><areakey>130</areakey>
<r1hls>https://cdn.example.com/nhk/r1.m3u8</r1hls>
<r2hls>https://cdn.example.com/nhk/r2.m3u8</r2hls>
<fmhls>https://cdn.example.com/nhk/fm-tokyo.m3u8</fmhls></item>
<item><area>sapporo</area><areakey>010</areakey>
<r1hls>https://cdn.example.com/nhk/r1-sapporo.m3u8</r1hls>
<r2hls>https://cdn.example.com/nhk/r2.m3u8</r2hls>
<fmhls>https://cdn.example.com/nhk/fm-sapporo.m3u8</fmhls></item>
</data>
</config>)G35";
static const char* kNhkRadiruMeta = R"G35({"title": "クラシックの庭", "corner_name": "特集", "thumbnail_url": "https://cdn.example.com/nhk/series.jpg", "radio_broadcast": "FM・東京", "series_description": "Series description.", "episodes": [{"id": 4251382, "program_title": "Fallback Title", "program_sub_title": "Fallback description.", "stream_url": "https://cdn.example.com/nhk/radiru.m3u8", "aa_contents_id": "a;b;r1,130;20250707;20250707063000_20250707083000"}, {"id": 4251383, "program_title": "Second Fallback", "program_sub_title": "Second fallback description.", "stream_url": "https://cdn.example.com/nhk/radiru2.m3u8", "aa_contents_id": "a;b;r1,130;20250708;20250708063000_20250708083000"}]})G35";
static const char* kNhkRadiruExtended = R"G35({"name": "Extended Title", "endDate": "2025-07-07T08:30:00+09:00", "startDate": "2025-07-07T06:30:00+09:00", "duration": "PT1H59M57S", "detailedDescription": {"epg80": "Short description.", "epg200": "Long description."}, "misc": {"actList": [{"role": "出演", "title": "ピアノ", "name": "田添菜穂子"}, {"role": "出演", "name": "Second Person"}, {"role": "司会", "name": "Host Name"}], "musicList": [{"name": "Track Name", "lyricist": "Lyricist", "composer": "Composer", "arranger": "Arranger", "byArtist": [{"role": "演奏", "part": "ピアノ", "name": "Artist Name"}], "duration": "3:25", "label": "Label", "code": "ABC-123", "location": "Tokyo Hall"}]}, "about": {"eyecatch": {"large": {"url": "https://cdn.example.com/nhk/eyecatch-large.jpg", "width": 1200, "height": 675}, "small": {"url": "https://cdn.example.com/nhk/eyecatch-small.jpg", "width": 600, "height": 338}, "copyright": {"url": "https://cdn.example.com/nhk/copyright.jpg"}}, "eyecatchList": [{"main": {"url": "https://cdn.example.com/nhk/eyecatch-list.jpg", "width": 800, "height": 450}}], "partOfSeries": {"eyecatch": {"main": {"url": "https://cdn.example.com/nhk/series-eye.jpg", "width": 1000, "height": 563}}}}, "identifierGroup": {"radioSeriesName": "クラシックの庭", "radioSeriesId": "LG96ZW5KZ4", "radioEpisodeName": "特集「ドボルザークを聴く」(1)", "radioEpisodeId": "QP1Q2ZXZY3", "genre": [{"name1": "音楽", "name2": "クラシック・オペラ"}, {"name1": "音楽", "name2": "室内楽"}]}, "publishedOn": {"broadcastDisplayName": "NHK FM・東京"}})G35";
static const char* kNhkRadiruExtendedError =
    R"G35({"error": {"statuscode": 404, "message": "Not Found"}})G35";
static const char* kNhkNewsMeta = R"G35({"main": {"program_name": "NHKラジオニュース", "media_name": "NHKラジオ第1", "thumbnail_c": "https://cdn.example.com/nhk/news.jpg", "thumbnail_p": "https://cdn.example.com/nhk/news-p.jpg", "site_detail": "News description.", "detail_list": [{"headline_id": "4251212", "headline_image": "https://cdn.example.com/nhk/headline.jpg", "file_list": [{"file_name": "https://cdn.example.com/nhk/news.m3u8", "file_title": "午前5時のNHKニュース", "file_title_sub": "News subtitle", "open_time": "2025-07-08T05:00:00+09:00", "aa_vinfo4": "20250708050000_20250708051000"}]}, {"headline_id": "4251213", "file_list": [{"file_name": "https://cdn.example.com/nhk/news2.m3u8", "file_title": "午前6時のNHKニュース", "file_title_sub": "Second subtitle", "open_time": "2025-07-08T06:00:00+09:00", "aa_vinfo4": "20250708060000_20250708061000"}]}]}})G35";
static const char* kNhkNoaTokyo =
    R"G35({"r1": {"publishedOn": {"broadcastDisplayName": "NHKラジオ第1・東京", "id": "bs-r1-130", "logo": [{"url": "https://cdn.example.com/nhk/r1-logo.svg", "width": 100, "height": 100}]}}})G35";
static const char* kNhkNoaSapporo =
    R"G35({"r3": {"publishedOn": {"broadcastDisplayName": "NHK FM・札幌", "id": "bs-r3-010", "logo": [{"url": "https://cdn.example.com/nhk/r3-logo.svg", "width": 100, "height": 100}]}}})G35";

// ---- cbsnews ----
static const char* kCbsEmbedMp4Id =
    "hVDLasMwEPyVsGcjtXmU4nsKPQRC6a30IGvXsVorEl65uBj%2Fe1d2k0uh0U3zWGZmhC%2BHFKAcwSXyDOXbCD4OL1Q%2FI5RAviI8xK18Cqj7tk0utSTEPhOrw3G7ep2RAv4wgiF9XhEktp2LyYWzmuWeOBkfobx%2FeLy7PjH1nckqIdYbtSvAmtkl4aBJKXKptcWzokHcLSkbvLYVa%2B4rVlgPUa47b07EuVaDN2wNqo94Eg%2FfUvKinCT8d8xVl%2B1kmNB5ky6A9jF3%2Fx3234vzvGrRO36SfffRcUA5nrqeJBMZzkvAWhR04WAH0%2Fs0%2FQA%3D";
static const char* kCbsEmbedHlsId =
    "hVBNT8MwDP0rk89dChtDU%2B9DTAIJTXBCHNLEbcOSJqrTqajqf8fpYBckllveh%2F38RjgZjR6KEUxER1C8j%2BDCcMBqr6EAdCXqR0v8yaDqrY0mWmRil4jF88vd4nVGMvjDMKbxeEE0kupMiMa3YpY7pChdgOL2fntzeWzqO5lUTKzWYpOBkrOLw0ETY6Aiz5VuBQ7stiiUd7kqKae%2BJKGrIfB042SNlM5q9BVbo8VnqNlD15R0Vk4c%2FiukU8%2FdcTG%2BczIyIEOwRs3p82HpAtZvhycW%2FJT87%2FS56qVsTzJ64db9Np1BD9z5LhjymhdW0hJyUJSU6oEVS%2FCXhA1MH9P0DQ%3D%3D";
static std::string cbs_page(const char* item) {
    return std::string(
               "<html><head><meta property=\"og:title\" content=\"CBS Page Title\">"
               "<meta property=\"og:description\" content=\"CBS page description.\"></head>"
               "<body><script>CBSNEWS.defaultPayload = {\"items\": [") +
           item + "]};</script></body></html>";
}
static const char* kCbsItemHls = R"G35({"mpxRefId": "cbsVideoId", "fulltitle": "CBS Full Title", "title": "CBS Title", "dek": "CBS description.", "timestamp": 1680000000000, "duration": 205, "captions": "https://cdn.example.com/cbs/captions.dfxp", "images": {"hd": "https://cdn.example.com/cbs/hd.jpg", "sd": "https://cdn.example.com/cbs/sd.jpg"}, "type": "video", "format": "application/x-mpegURL", "video": "https://cdn.example.com/cbs/master.m3u8", "isFullEpisode": true, "season": "2023", "episode": "83"})G35";
static const char* kCbsItemMp4 = R"G35({"mpxRefId": "cbsLocalId", "title": "Local Title", "dek": "Local description.", "timestamp": 1680193657000, "duration": 20, "images": {"sd": "https://cdn.example.com/cbs/local-sd.jpg"}, "type": "live", "format": "video/mp4", "video2": "https://cdn.example.com/cbs/local.mp4"})G35";
static const char* kCbsPlaylistPage =
    "<html><head><meta property=\"og:title\" content=\"Playlist Title\">"
    "<meta property=\"og:description\" content=\"Playlist description.\"></head><body>"
    "<iframe data-src=\"https://www.cbsnews.com/embed/video/?v=1#embedOne\"></iframe>"
    "<iframe data-src=\"https://cbsnews.com/embed/video/#embedTwo\"></iframe>"
    "</body></html>";
static const char* kCbsAnvatoPage =
    "<html><body><script>CBSNEWS.defaultPayload = {\"items\":[{}]};</script>"
    "<iframe data-src=\"https://w3.mp.lura.live/player/prod/v3/anvload.html"
    "?key=eyJ2IjogIjYzNzY3NDciLCAiYW52YWNrIjogImZpeHR1cmUtYW52YWNrIiwgInRva2VuIjogImZpeHR1cmUtdG9rZW4ifQ\">"
    "</iframe></body></html>";
static const char* kCbsLiveRundown = R"G35({"navigation": {"data": [{"headline": "CBS Live Headline", "rundown_slug": "LIVE RUNDOWN SLUG", "images": {"thumbnail_url_hd": "https://cdn.example.com/cbs/live.jpg"}, "videoUrlDAI": "https://cdn.example.com/cbs/live.m3u8", "videoUrl": {"base": "https://cdn.example.com/cbs/live-base.m3u8"}}]}})G35";
static const char* kCbsNotLive = R"G35({"navigation": {"data": [{"headline": "Not live"}]}})G35";
static const char* kCbsLiveVideo = R"G35({"url": "https://cdn.example.com/cbs/vid,500,800,.csmil/master.m3u8", "headline": "Live Video Title", "thumbnail_url_hd": "https://cdn.example.com/cbs/live-video.jpg", "segmentDur": "5:34"})G35";

// ---- neteasemusic ----
static const char* kNetEaseSong = R"G35({"code": 200, "songs": [{"id": 550136151, "name": "It's Ok (Live)", "transNames": ["Translated Name"], "alias": ["Alias Name"], "artists": [{"name": "Artist A"}, {"name": "Artist B"}], "album": {"name": "Album Name", "artists": [{"name": "Album Artist"}], "publishTime": 1522944000000, "picUrl": "https://cdn.example.com/netease/cover.jpg"}, "duration": 197000, "score": 85}]})G35";
static const char* kNetEaseSong2 = R"G35({"code": 200, "songs": [{"id": 17241424, "name": "Opus 28", "artists": [{"name": "Dustin O'Halloran"}], "album": {"name": "Piano Solos", "artists": [{"name": "Dustin O'Halloran"}], "publishTime": 1158076800000, "picUrl": "https://cdn.example.com/netease/cover2.jpg"}, "duration": 263000, "score": 90}]})G35";
static const char* kNetEaseSongGeo = R"G35({"code": 200, "songs": [{"id": 32102397, "name": "Bad Blood", "artists": [{"name": "Taylor Swift"}], "album": {"name": "Bad Blood", "artists": [{"name": "Taylor Swift"}], "publishTime": 1431792000000, "picUrl": "https://cdn.example.com/netease/cover3.jpg"}, "duration": 199000, "score": 88}]})G35";
static const char* kNetEaseLyrics = R"G35({"code": 200, "lrc": {"lyric": "[00:01.00]First line\n[00:05.50]Second line\n"}, "tlyric": {"lyric": "[00:01.00]Translated first\n[00:05.50]Translated second\n"}})G35";
static const char* kNetEaseLyricsInstrumental = R"G35({"code": 200, "lrc": {"lyric": "[99:00.00]纯音乐，请欣赏\n"}, "tlyric": {"lyric": ""}})G35";
static const char* kNetEaseAlbumPage = R"G35(<html><head>
<meta property="og:title" content="Album Title">
<meta property="og:image" content="https://cdn.example.com/netease/album.jpg">
<meta name="music:release_date" content="2021-09-13">
</head><body>
<div id="album-desc-more">Album description.</div>
<textarea id="song-list-pre-data">[{"id": 111, "name": "Album Song 1"}, {"id": "222", "name": "Album Song 2"}, {"id": null, "name": "Bad Song"}]</textarea>
</body></html>)G35";
static const char* kNetEaseSinger = R"G35({"code": 200, "artist": {"name": "张惠妹", "trans": "aMEI", "alias": ["阿妹", "阿密特"]}, "hotSongs": [{"id": 1, "name": "Hot 1"}, {"id": 2, "name": "Hot 2"}]})G35";
static const char* kNetEaseSingerAlias = R"G35({"code": 200, "artist": {"name": "李昇基", "alias": ["이승기", "Lee Seung Gi"]}, "hotSongs": [{"id": 3, "name": "Hot 3"}]})G35";
static const char* kNetEasePlaylist = R"G35({"playlist": {"name": "Billboard 2007", "description": "Playlist description.", "tags": ["欧美", "流行"], "creator": {"nickname": "Creator Name", "userId": 67549805}, "updateTime": 1578569373000, "specialType": 0, "tracks": [{"id": 11, "name": "Track 1"}, {"id": 22, "name": "Track 2"}]}})G35";
static const char* kNetEaseToplist = R"G35({"playlist": {"name": "美国Billboard榜", "description": "美国Billboard排行榜", "tags": ["流行", "欧美", "榜单"], "creator": {"nickname": "Billboard公告牌", "userId": 48171}, "updateTime": 1578569373000, "specialType": 10, "tracks": [{"id": 33, "name": "Chart Track"}]}})G35";
static const char* kNetEaseMv = R"G35({"code": 200, "data": {"name": "交换余生", "desc": "", "briefDesc": "Brief description.", "publishTime": "2020-09-16", "cover": "https://cdn.example.com/netease/mv.jpg", "duration": 364000, "playCount": 123456, "likeCount": 7890, "commentCount": 123, "artists": [{"name": "林俊杰"}], "artistName": "Fallback Artist", "brs": {"240": "https://cdn.example.com/netease/mv-240.mp4", "720": "https://cdn.example.com/netease/mv-720.mp4", "1080": "https://cdn.example.com/netease/mv-1080.mp4"}}})G35";
static const char* kNetEaseProgram = R"G35({"code": 200, "program": {"name": "Program Title", "description": "Program description.", "dj": {"brand": "大话西藏"}, "coverUrl": "https://cdn.example.com/netease/program.jpg", "createTime": 1434179287000, "mainSong": {"id": 32593346, "duration": 900000}, "songs": []}})G35";
static const char* kNetEaseProgramSongs = R"G35({"code": 200, "program": {"name": "滚滚电台的有声节目", "description": "Program with songs.", "dj": {"brand": "滚滚电台ORZ"}, "coverUrl": "https://cdn.example.com/netease/program2.jpg", "createTime": 1434450733000, "mainSong": {"id": 32647209, "duration": 1104000}, "songs": [{"id": 4001, "name": "Song A"}, {"id": 4002, "name": "Song B"}]}})G35";
static const char* kNetEaseDjRadio0 = R"G35({"code": 200, "more": true, "programs": [{"id": 101, "name": "Program 1", "radio": {"name": "声音蔓延", "desc": "Radio description."}}, {"id": 102, "name": "Program 2", "radio": {"name": "声音蔓延", "desc": "Radio description."}}]})G35";
static const char* kNetEaseDjRadio1000 = R"G35({"code": 200, "more": false, "programs": [{"id": 103, "name": "Program 3", "radio": {"name": "声音蔓延", "desc": "Radio description."}}]})G35";

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}

// Undo the eapi cipher (same as oracle_group35.decrypt_eapi) so the
// fetcher can answer per song/level; this also cross-checks the
// C++ cipher against the fixture decryption.
static std::pair<std::string, Value> decrypt_eapi(const std::string& data) {
    std::string hex = data.substr(data.find('=') + 1);
    List encrypted;
    for (size_t i = 0; i + 1 < hex.size(); i += 2)
        encrypted.push_back(static_cast<uint8_t>(
            std::stoi(hex.substr(i, 2), nullptr, 16)));
    const char* key_text = "e82ckenh8dichen8";
    List key(key_text, key_text + std::strlen(key_text));
    List plain = aes_ecb_decrypt(encrypted, key);
    if (!plain.empty()) plain.resize(plain.size() - plain.back());
    std::string text(plain.begin(), plain.end());
    const std::string sep = "-36cd479b6b5-";
    size_t first = text.find(sep);
    size_t second = text.find(sep, first + sep.size());
    std::string path = text.substr(0, first);
    std::string body = text.substr(first + sep.size(), second - first - sep.size());
    return {path, parse_json(body)};
}

static std::string netease_player(const std::string& song_id, const std::string& level) {
    if (song_id == "550136151" && level == "standard")
        return R"({"data": [{"url": "https://cdn.example.com/netease/song-standard.mp3", "level": "standard", "type": "mp3", "br": 128000, "size": 3152000}]})";
    if (song_id == "550136151" && level == "higher")
        return R"({"data": [{"url": "https://cdn.example.com/netease/song-higher.mp3", "level": "higher", "type": "mp3", "br": 192000, "size": 4728000}]})";
    if (song_id == "550136151" && (level == "exhigh" || level == "lossless"))
        return R"({"data": [{"url": "https://cdn.example.com/netease/song-exhigh.mp3", "level": "exhigh", "type": "mp3", "br": 320000, "size": 7880000}]})";
    if (song_id == "17241424" && level == "standard")
        return R"({"data": [{"url": "https://cdn.example.com/netease/opus.mp3", "level": "standard", "type": "mp3", "br": 128000, "size": 4208000}]})";
    if (song_id == "17241424" && level == "higher")
        return R"({"data": [{"url": null, "level": "higher"}]})";
    if (song_id == "32102397" && level == "standard")
        return R"({"data": [{"url": null, "level": "standard"}]})";
    if (song_id == "32593346" && level == "standard")
        return R"({"data": [{"url": "https://cdn.example.com/netease/program.mp3", "type": "mp3", "br": 128000, "size": 14400000}]})";
    if (song_id == "32647209" && level == "standard")
        return R"({"data": [{"url": "https://cdn.example.com/netease/program2.mp3", "type": "mp3", "br": 128000, "size": 17664000}]})";
    return "";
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
        // nhk vod / program API
        if (starts_with(url, "https://api.nhkworld.jp/showsapi/v1/en/video_episodes/2049165"))
            return FetchResult{kNhkEpVideo, url};
        if (starts_with(url, "https://api.nhkworld.jp/showsapi/v1/en/video_clips/9999011"))
            return FetchResult{kNhkClip, url};
        if (starts_with(url, "https://api.nhkworld.jp/showsapi/v1/en/audio_episodes/livinginjapan-20240901-1"))
            return FetchResult{kNhkAudio, url};
        if (starts_with(url, "https://api.nhkworld.jp/showsapi/v1/en/video_episodes/2049999"))
            return FetchResult{kNhkExpired, url};
        if (starts_with(url, "https://api.nhkworld.jp/showsapi/v1/en/video_programs/sumo/video_episodes"))
            return FetchResult{nhk_program_video(), url};
        if (starts_with(url, "https://api.nhkworld.jp/showsapi/v1/en/audio_programs/livinginjapan/audio_episodes"))
            return FetchResult{nhk_program_audio(), url};
        if (starts_with(url, "https://api.nhkworld.jp/showsapi/v1/en/video_programs/japanrailway/video_clips"))
            return FetchResult{nhk_program_clip(), url};
        if (starts_with(url, "https://www3.nhk.or.jp/nhkworld/en/shows/sumo/"))
            return FetchResult{kNhkSumoPage, url};
        if (starts_with(url, "https://www3.nhk.or.jp/nhkworld/en/shows/audio/programs/livinginjapan/"))
            return FetchResult{kNhkAudioPage, url};
        if (starts_with(url, "https://www3.nhk.or.jp/nhkworld/en/shows/japanrailway/"))
            return FetchResult{kNhkClipPage, url};
        if (starts_with(url, "https://www2.nhk.or.jp/school/movie/bangumi.cgi"))
            return FetchResult{kNhkBangumiPage, url};
        if (starts_with(url, "https://www.nhk.or.jp/school/sougou/q/meta/program.json"))
            return FetchResult{kNhkProgramListJson, url};
        if (starts_with(url, "https://www.nhk.or.jp/school/sougou/q/"))
            return FetchResult{kNhkProgramListPage, url};
        if (starts_with(url, "https://www.nhk.or.jp/school/sougou/"))
            return FetchResult{kNhkSubjectPage, url};
        // nhk radiru / live
        if (starts_with(url, "https://www.nhk.or.jp/radio/config/config_web.xml"))
            return FetchResult{kNhkConfigXml, url};
        if (starts_with(url, "https://www.nhk.or.jp/radio-api/app/v1/web/ondemand/series"))
            return FetchResult{kNhkRadiruMeta, url};
        if (starts_with(url, "https://api.example.com/nhk/detail/r1-130-20250707"))
            return FetchResult{kNhkRadiruExtended, url};
        if (starts_with(url, "https://api.example.com/nhk/detail/r1-130-20250708"))
            return FetchResult{kNhkRadiruExtendedError, url};
        if (starts_with(url, "https://www.nhk.or.jp/s-media/news/news-site/list/v1/all.json"))
            return FetchResult{kNhkNewsMeta, url};
        if (starts_with(url, "https://api.example.com/nhk/noa/130.json"))
            return FetchResult{kNhkNoaTokyo, url};
        if (starts_with(url, "https://api.example.com/nhk/noa/010.json"))
            return FetchResult{kNhkNoaSapporo, url};
        // cbsnews
        if (starts_with(url, "https://www.cbsnews.com/video/cbs-hls-video/"))
            return FetchResult{cbs_page(kCbsItemHls), url};
        if (starts_with(url, "https://www.cbsnews.com/news/cbs-playlist/"))
            return FetchResult{kCbsPlaylistPage, url};
        if (starts_with(url, "https://www.cbsnews.com/video/cbs-no-video/"))
            return FetchResult{cbs_page("{}"), url};
        if (starts_with(url, "https://www.cbsnews.com/newyork/video/local-video/"))
            return FetchResult{cbs_page(kCbsItemMp4), url};
        if (starts_with(url, "https://www.cbsnews.com/newyork/news/local-anvato/"))
            return FetchResult{kCbsAnvatoPage, url};
        if (starts_with(url, "https://www.cbsnews.com/losangeles/news/local-playlist/"))
            return FetchResult{kCbsPlaylistPage, url};
        if (starts_with(url, "https://feeds-cbsn.cbsnews.com/2.0/rundown/")) {
            if (contains(url, "edition=CBSN-MIA"))
                return FetchResult{kCbsNotLive, url};
            return FetchResult{kCbsLiveRundown, url};
        }
        if (starts_with(url, "http://feeds.cbsn.cbsnews.com/rundown/story"))
            return FetchResult{kCbsLiveVideo, url};
        if (contains(url, "csmil")) {
            if (contains(url, "manifest.f4m")) return FetchResult{kF4m, url};
            return FetchResult{kM3u8Master, url};
        }
        if (starts_with(url, "https://cdn.example.com/cbs/embed-anvato.m3u8"))
            return FetchResult{kM3u8Anvato, url};
        // neteasemusic
        if (starts_with(url, "https://interface3.music.163.com/eapi")) {
            auto [path, body] = decrypt_eapi(req.data.value_or(""));
            if (path == "/api/song/enhance/player/url/v1") {
                std::string ids = body.get_string("ids");
                std::string song_id = ids.substr(1, ids.size() - 2);
                std::string answer = netease_player(song_id, body.get_string("level"));
                if (!answer.empty()) return FetchResult{answer, url};
                return std::nullopt;
            }
            if (path == "/api/v3/playlist/detail") {
                if (body.get_string("id") == "60198")
                    return FetchResult{kNetEaseToplist, url};
                return FetchResult{kNetEasePlaylist, url};
            }
            return std::nullopt;
        }
        if (starts_with(url, "http://music.163.com/api/song/detail")) {
            if (contains(url, "id=550136151")) return FetchResult{kNetEaseSong, url};
            if (contains(url, "id=17241424")) return FetchResult{kNetEaseSong2, url};
            if (contains(url, "id=32102397")) return FetchResult{kNetEaseSongGeo, url};
            if (contains(url, "id=111&"))
                return FetchResult{R"({"code": -462, "message": "need login"})", url};
            if (contains(url, "id=222&"))
                return FetchResult{R"({"code": 500, "message": "Server exploded"})", url};
        }
        if (starts_with(url, "http://music.163.com/api/song/lyric")) {
            if (contains(url, "id=17241424"))
                return FetchResult{kNetEaseLyricsInstrumental, url};
            return FetchResult{kNetEaseLyrics, url};
        }
        if (starts_with(url, "https://music.163.com/album?id=133153666"))
            return FetchResult{kNetEaseAlbumPage, url};
        if (starts_with(url, "http://music.163.com/api/artist/10559"))
            return FetchResult{kNetEaseSinger, url};
        if (starts_with(url, "http://music.163.com/api/artist/124098"))
            return FetchResult{kNetEaseSingerAlias, url};
        if (starts_with(url, "http://music.163.com/api/mv/detail"))
            return FetchResult{kNetEaseMv, url};
        if (starts_with(url, "http://music.163.com/api/dj/program/detail")) {
            if (contains(url, "id=10141022"))
                return FetchResult{kNetEaseProgramSongs, url};
            return FetchResult{kNetEaseProgram, url};
        }
        if (starts_with(url, "http://music.163.com/api/dj/program/byradio")) {
            if (contains(url, "offset=1000"))
                return FetchResult{kNetEaseDjRadio1000, url};
            return FetchResult{kNetEaseDjRadio0, url};
        }
        // shared manifests
        if (contains(url, ".m3u8")) {
            if (contains(url, "vod-stream") && contains(url, "index.m3u8"))
                return FetchResult{kM3u8Media, url};
            return FetchResult{kM3u8Master, url};
        }
        return std::nullopt;
    };
    return make_context(fetch, params);
}

static const Value* getf(const Value& v, const char* key) { return v.find(key); }
static std::string strf(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_string()) ? f->as_string() : std::string();
}
static double numf(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_number()) ? f->as_number() : -1;
}
static int boolf(const Value& v, const char* key) {
    const Value* f = v.find(key);
    if (!f) return -1;
    if (f->is_bool()) return f->as_bool() ? 1 : 0;
    return -1;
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
    const Value* f = getf(info, "formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    return strf(f->as_array()[i], "format_id");
}
static std::string fmt_url(const Value& info, size_t i) {
    const Value* f = getf(info, "formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    return strf(f->as_array()[i], "url");
}
static double fmt_num(const Value& info, size_t i, const char* key) {
    const Value* f = getf(info, "formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return -1;
    return numf(f->as_array()[i], key);
}
static std::string fmt_str(const Value& info, size_t i, const char* key) {
    const Value* f = getf(info, "formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    return strf(f->as_array()[i], key);
}
static std::string entry_str(const Value& info, size_t i, const char* key) {
    const Value* e = getf(info, "entries");
    if (!e || !e->is_array() || i >= e->as_array().size()) return std::string("\x01");
    return strf(e->as_array()[i], key);
}
static double entry_num(const Value& info, size_t i, const char* key) {
    const Value* e = getf(info, "entries");
    if (!e || !e->is_array() || i >= e->as_array().size()) return -1;
    return numf(e->as_array()[i], key);
}
static size_t entry_arr_size(const Value& info, size_t i, const char* key) {
    const Value* e = getf(info, "entries");
    if (!e || !e->is_array() || i >= e->as_array().size()) return 0;
    return arr_size(e->as_array()[i], key);
}
static std::string thumb_url(const Value& info, size_t i) {
    const Value* f = getf(info, "thumbnails");
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    return strf(f->as_array()[i], "url");
}
static double thumb_num(const Value& info, size_t i, const char* key) {
    const Value* f = getf(info, "thumbnails");
    if (!f || !f->is_array() || i >= f->as_array().size()) return -1;
    return numf(f->as_array()[i], key);
}
static std::string thumb_str(const Value& info, size_t i, const char* key) {
    const Value* f = getf(info, "thumbnails");
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    return strf(f->as_array()[i], key);
}
static std::string subs_str(const Value& info, const char* lang, size_t i,
                            const char* key) {
    const Value* f = getf(info, "subtitles");
    if (!f || !f->is_object()) return std::string("\x01");
    const Value* arr = f->find(lang);
    if (!arr || !arr->is_array() || i >= arr->as_array().size())
        return std::string("\x01");
    return strf(arr->as_array()[i], key);
}
static double chapter_num(const Value& info, size_t i, const char* key) {
    const Value* f = getf(info, "chapters");
    if (!f || !f->is_array() || i >= f->as_array().size()) return -1;
    return numf(f->as_array()[i], key);
}
static std::string chapter_str(const Value& info, size_t i, const char* key) {
    const Value* f = getf(info, "chapters");
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    return strf(f->as_array()[i], key);
}

int main() {
    auto ctx = ctx_for();
    // Registration: 22 extractors (8 NHK + 7 CBS + 7 NetEase).
    {
        std::vector<std::shared_ptr<InfoExtractor>> out;
        register_group35_extractors(out);
        CHECK_EQ(out.size(), 22u);
        CHECK_EQ(out[0]->ie_key(), "NhkVod");
        CHECK_EQ(out[8]->ie_key(), "cbsnews:embed");
        CHECK_EQ(out[15]->ie_key(), "netease:song");
        CHECK(out[0]->suitable("https://www3.nhk.or.jp/nhkworld/en/shows/2049165/"));
        CHECK(out[0]->suitable(
            "https://www3.nhk.or.jp/nhkworld/en/shows/audio/livinginjapan-20240901-1/"));
        CHECK(out[21]->suitable("http://music.163.com/#/djradio?id=42"));
    }
    // ---- nhk-vod ----
    {
        auto info = extract_url("https://www3.nhk.or.jp/nhkworld/en/shows/2049165/", ctx);
        CHECK_EQ(strf(info, "id"), "2049165-en");
        CHECK_EQ(strf(info, "title"), "Japan Railway Journal - Choshi Episode");
        CHECK_EQ(strf(info, "series"), "Japan Railway Journal");
        CHECK_EQ(strf(info, "episode"), "Choshi Episode");
        CHECK_EQ(strf(info, "description"), "Episode description.");
        CHECK_NEAR(numf(info, "duration"), 1680, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1759030680, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1758763800, 0.001);
        CHECK_EQ(arr_size(info, "categories"), 1u);
        CHECK_EQ(arr_str(info, "categories", 0), "Biz & Tech");
        CHECK_EQ(arr_size(info, "tags"), 2u);
        CHECK_EQ(arr_str(info, "tags", 1), "Chiba");
        CHECK_EQ(arr_size(info, "thumbnails"), 2u);
        CHECK_EQ(thumb_url(info, 1),
                 "https://www3.nhk.or.jp/nhkworld/en/shows/2049165/images/small.jpg");
        CHECK_NEAR(thumb_num(info, 1, "width"), 640, 0.001);
        CHECK_EQ(strf(info, "webpage_url"),
                 "https://www3.nhk.or.jp/nhkworld/en/shows/2049165/");
        CHECK_EQ(strf(info, "extractor_key"), "NhkVod");
        CHECK_EQ(arr_size(info, "formats"), 2u);
        CHECK_EQ(fmt_id(info, 0), "800");
        CHECK_EQ(fmt_url(info, 1), "https://cdn.example.com/nhk/high.m3u8");
    }
    // ---- nhk-vod-clip (title null -> series becomes title) ----
    {
        auto info = extract_url(
            "https://www3.nhk.or.jp/nhkworld/en/ondemand/video/9999011/", ctx);
        CHECK_EQ(strf(info, "id"), "9999011-en");
        CHECK_EQ(strf(info, "title"), "Dining with the Chef");
        CHECK(getf(info, "series") && getf(info, "series")->is_null());
        CHECK(getf(info, "episode") && getf(info, "episode")->is_null());
        CHECK_NEAR(numf(info, "duration"), 148, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1548201600, 0.001);
        CHECK_EQ(arr_str(info, "categories", 0), "Food");
    }
    // ---- nhk-vod-audio ----
    {
        auto info = extract_url(
            "https://www3.nhk.or.jp/nhkworld/en/shows/audio/livinginjapan-20240901-1/",
            ctx);
        CHECK_EQ(strf(info, "id"), "livinginjapan-20240901-1-en");
        CHECK_EQ(strf(info, "title"), "Living in Japan - Weekend Hiking");
        CHECK_EQ(strf(info, "series"), "Living in Japan");
        CHECK_EQ(arr_size(info, "formats"), 1u);
        CHECK_EQ(fmt_id(info, 0), "hls");
        CHECK_EQ(fmt_str(info, 0, "ext"), "m4a");
        CHECK_EQ(fmt_str(info, 0, "language"), "en");
        CHECK_EQ(fmt_url(info, 0),
                 "https://vod-stream.nhk.jp/radio/livinginjapan-20240901-1/index.m3u8");
        CHECK(getf(info, "tags") == nullptr);  // empty list dropped
    }
    // ---- nhk-vod-expired ----
    CHECK_THROWS(extract_url("https://www3.nhk.or.jp/nhkworld/en/shows/2049999/", ctx));
    // ---- nhk-program ----
    {
        auto info = extract_url("https://www3.nhk.or.jp/nhkworld/en/shows/sumo/", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "sumo");
        CHECK_EQ(strf(info, "title"), "GRAND SUMO Highlights");
        CHECK_EQ(strf(info, "description"), "Sumo description.");
        CHECK_EQ(strf(info, "series"), "GRAND SUMO Highlights");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(entry_str(info, 0, "id"), "2049165-en");
        CHECK_EQ(entry_str(info, 1, "id"), "2049166-en");
        CHECK_EQ(entry_str(info, 1, "title"),
                 "Japan Railway Journal - Second Episode");
        CHECK_NEAR(entry_num(info, 1, "duration"), 1500, 0.001);
        CHECK_EQ(entry_arr_size(info, 0, "formats"), 2u);
    }
    // ---- nhk-program-audio ----
    {
        auto info = extract_url(
            "https://www3.nhk.or.jp/nhkworld/en/shows/audio/programs/livinginjapan/",
            ctx);
        CHECK_EQ(strf(info, "id"), "livinginjapan");
        CHECK_EQ(strf(info, "title"), "Living in Japan");
        CHECK_EQ(strf(info, "description"), "Audio program description.");
        CHECK_EQ(arr_size(info, "entries"), 1u);
        CHECK_EQ(entry_str(info, 0, "id"), "livinginjapan-20240901-1-en");
    }
    // ---- nhk-program-clip ----
    {
        auto info = extract_url(
            "https://www3.nhk.or.jp/nhkworld/en/shows/japanrailway/?type=clip", ctx);
        CHECK_EQ(strf(info, "id"), "japanrailway");
        CHECK_EQ(strf(info, "title"), "Japan Railway Journal");
        CHECK_EQ(strf(info, "description"), "Railway description.");
        CHECK_EQ(arr_size(info, "entries"), 1u);
        CHECK_EQ(entry_str(info, 0, "id"), "9999011-en");
    }
    // ---- nhk-bangumi ----
    {
        auto info = extract_url(
            "https://www2.nhk.or.jp/school/movie/bangumi.cgi?das_id=D0005150191_00000",
            ctx);
        CHECK_EQ(strf(info, "id"), "D0005150191_00003");
        CHECK_EQ(strf(info, "title"), "にている かな");
        CHECK_NEAR(numf(info, "duration"), 599.999, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1396440000, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2u);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_url(info, 0),
                 "https://nhks-vh.akamaihd.net/i/das/D0005150/"
                 "D0005150191_00003_V_000.f4v/low.m3u8");
        CHECK_EQ(arr_size(info, "chapters"), 3u);
        CHECK_NEAR(chapter_num(info, 0, "start_time"), 0, 0.001);
        CHECK_NEAR(chapter_num(info, 0, "end_time"), 200, 0.001);
        CHECK_EQ(chapter_str(info, 0, "title"), "scene 1 はじめ");
        CHECK_EQ(chapter_str(info, 1, "title"), "scene 2 なか & つづき");
        CHECK_NEAR(chapter_num(info, 2, "end_time"), 599.999, 0.001);
        CHECK_EQ(chapter_str(info, 2, "title"), "おわり");
    }
    // ---- nhk-subject ----
    {
        auto info = extract_url("https://www.nhk.or.jp/school/sougou/", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "sougou");
        CHECK_EQ(strf(info, "title"), "総合的な学習の時間");
        CHECK_EQ(arr_size(info, "entries"), 2u);  // duplicate removed
        CHECK_EQ(entry_str(info, 0, "url"), "https://www.nhk.or.jp/school/sougou/q/");
        CHECK_EQ(entry_str(info, 1, "url"),
                 "https://www.nhk.or.jp/school/sougou/rika2/");
    }
    // ---- nhk-programlist ----
    {
        auto info = extract_url("https://www.nhk.or.jp/school/sougou/q/", ctx);
        CHECK_EQ(strf(info, "id"), "sougou/q");
        CHECK_EQ(strf(info, "title"), "Ｑ～こどものための哲学");
        CHECK_EQ(strf(info, "description"), "Program list description.");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://www2.nhk.or.jp/school/movie/bangumi.cgi?das_id=D0005150191_00000");
        CHECK_EQ(entry_str(info, 1, "_type"), "url");
    }
    // ---- nhk-radiru (extended metadata) ----
    {
        auto info = extract_url(
            "https://www.nhk.or.jp/radio/player/ondemand.html?p=LG96ZW5KZ4_01_4251382",
            ctx);
        CHECK_EQ(strf(info, "id"), "LG96ZW5KZ4_01_4251382");
        CHECK_EQ(strf(info, "title"), "Extended Title");
        CHECK_EQ(strf(info, "series"), "クラシックの庭");
        CHECK_EQ(strf(info, "series_id"), "LG96ZW5KZ4");
        CHECK_EQ(strf(info, "episode"), "特集「ドボルザークを聴く」(1)");
        CHECK_EQ(strf(info, "episode_id"), "QP1Q2ZXZY3");
        CHECK_EQ(strf(info, "channel"), "NHK FM・東京");
        CHECK_EQ(strf(info, "uploader"), "NHK FM・東京");
        CHECK_EQ(strf(info, "container"), "m4a_dash");
        CHECK_EQ(boolf(info, "was_live"), 1);
        CHECK_NEAR(numf(info, "duration"), 7197, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1751844600, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1751837400, 0.001);
        CHECK_EQ(strf(info, "description"),
                 "Short description.\n\nLong description.\n\n"
                 "【出演】ピアノ…田添菜穂子，Second Person，【司会】Host Name\n\n"
                 "「Track Name」\nLyricist:作詞\nComposer:作曲\nArranger:編曲\n"
                 "演奏…（ピアノ）Artist Name\n（3分25秒）\n＜Label ABC-123＞\n"
                 "～Tokyo Hall～");
        CHECK_EQ(arr_size(info, "cast"), 3u);
        CHECK_EQ(arr_str(info, "cast", 0), "田添菜穂子");
        CHECK_EQ(arr_size(info, "categories"), 3u);  // orderedSet dedup
        CHECK_EQ(arr_str(info, "categories", 0), "音楽");
        CHECK_EQ(arr_str(info, "categories", 2), "室内楽");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/nhk/series.jpg");
        CHECK_EQ(arr_size(info, "thumbnails"), 4u);
        CHECK_EQ(thumb_str(info, 0, "id"), "large");
        CHECK_NEAR(thumb_num(info, 0, "preference"), -1, 0.001);
        CHECK_EQ(thumb_str(info, 2, "id"), "list-main");
        CHECK_NEAR(thumb_num(info, 2, "preference"), -2, 0.001);
        CHECK_EQ(thumb_str(info, 3, "id"), "series-main");
        CHECK_NEAR(thumb_num(info, 3, "preference"), -3, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2u);
    }
    // ---- nhk-radiru-playlist (2nd entry: extended metadata error) ----
    {
        auto info = extract_url(
            "https://www.nhk.or.jp/radio/ondemand/detail.html?p=LG96ZW5KZ4_01", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "LG96ZW5KZ4_01");
        CHECK_EQ(strf(info, "title"), "クラシックの庭 特集");
        CHECK_EQ(strf(info, "description"), "Series description.");
        CHECK_EQ(strf(info, "series_id"), "LG96ZW5KZ4_01");
        CHECK_EQ(strf(info, "channel"), "NHK FM・東京");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(entry_str(info, 0, "title"), "Extended Title");
        CHECK_EQ(entry_str(info, 1, "id"), "LG96ZW5KZ4_01_4251383");
        CHECK_EQ(entry_str(info, 1, "title"), "Second Fallback");
        CHECK_EQ(entry_str(info, 1, "description"), "Second fallback description.");
        CHECK_EQ(entry_str(info, 1, "series"), "クラシックの庭 特集");
        CHECK_NEAR(entry_num(info, 1, "timestamp"), 1751963400, 0.001);
        CHECK_NEAR(entry_num(info, 1, "release_timestamp"), 1751956200, 0.001);
    }
    CHECK_THROWS(extract_url(
        "https://www.nhk.or.jp/radio/player/ondemand.html?p=LG96ZW5KZ4_01_9999999",
        ctx));
    // ---- nhk-radiru-news ----
    {
        auto info = extract_url(
            "https://www.nhk.or.jp/radio/player/ondemand.html?p=18439M2W42_02_4251212",
            ctx);
        CHECK_EQ(strf(info, "id"), "18439M2W42_02_4251212");
        CHECK_EQ(strf(info, "title"), "午前5時のNHKニュース");
        CHECK_EQ(strf(info, "description"), "News subtitle");
        CHECK_EQ(strf(info, "series"), "NHKラジオニュース");
        CHECK_EQ(strf(info, "channel"), "NHKラジオ第1");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/nhk/headline.jpg");
        CHECK_NEAR(numf(info, "timestamp"), 1751918400, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1751950800, 0.001);
        CHECK_EQ(boolf(info, "was_live"), 1);
        CHECK_EQ(arr_size(info, "formats"), 2u);
    }
    // ---- nhk-radiru-news-playlist ----
    {
        auto info = extract_url(
            "https://www.nhk.or.jp/radio/ondemand/detail.html?p=18439M2W42_02", ctx);
        CHECK_EQ(strf(info, "id"), "18439M2W42_02");
        CHECK_EQ(strf(info, "title"), "NHKラジオニュース");
        CHECK_EQ(strf(info, "description"), "News description.");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/nhk/news.jpg");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(entry_str(info, 1, "title"), "午前6時のNHKニュース");
        // No headline_image: falls back to the series thumbnail.
        const Value* entries = getf(info, "entries");
        CHECK(entries && strf(entries->as_array()[1], "thumbnail") ==
                             "https://cdn.example.com/nhk/news.jpg");
    }
    // ---- nhk-radionewspage ----
    {
        auto info = extract_url("https://www.nhk.or.jp/radionews/", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "ie_key"), "NhkRadiru");
        CHECK_EQ(strf(info, "url"),
                 "https://www.nhk.or.jp/radio/ondemand/detail.html?p=18439M2W42_01");
    }
    // ---- nhk-radiru-live ----
    {
        auto info = extract_url("https://www.nhk.or.jp/radio/player/?ch=r1", ctx);
        CHECK_EQ(strf(info, "id"), "bs-r1-130");
        CHECK_EQ(strf(info, "title"), "NHKラジオ第1・東京");
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "nhkradirulive r1-tokyo");
        CHECK_EQ(arr_size(info, "thumbnails"), 1u);
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/nhk/r1-logo.svg");
        CHECK_EQ(arr_size(info, "formats"), 2u);
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/nhk/low.m3u8");
    }
    {
        auto fm_ctx = ctx_for(Value::object(
            {{"extractor_args",
              Value::object({{"nhkradirulive",
                              Value::object({{"area", Value::array(
                                                           {Value("sapporo")})}})}})}}));
        auto info = extract_url("https://www.nhk.or.jp/radio/player/?ch=fm", fm_ctx);
        CHECK_EQ(strf(info, "id"), "bs-r3-010");
        CHECK_EQ(strf(info, "title"), "NHK FM・札幌");
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "nhkradirulive fm-sapporo");
    }
    {
        auto bad_ctx = ctx_for(Value::object(
            {{"extractor_args",
              Value::object({{"nhkradirulive",
                              Value::object({{"area", Value::array(
                                                           {Value("nowhere")})}})}})}}));
        CHECK_THROWS(
            extract_url("https://www.nhk.or.jp/radio/player/?ch=r1", bad_ctx));
    }
    // ---- cbs-embed-mp4 (base64 + raw inflate) ----
    {
        auto info = extract_url(
            std::string("https://www.cbsnews.com/embed/video/?v=1#") + kCbsEmbedMp4Id,
            ctx);
        CHECK_EQ(strf(info, "id"), "embedMp4Id");
        CHECK_EQ(strf(info, "title"), "Embed MP4 Title");
        CHECK_EQ(strf(info, "description"), "Embed description.");
        CHECK_NEAR(numf(info, "duration"), 123.5, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1680000000, 0.001);
        CHECK_NEAR(numf(info, "season_number"), 2, 0.001);
        CHECK_NEAR(numf(info, "episode_number"), 5, 0.001);
        CHECK_EQ(boolf(info, "is_live"), 0);
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/cbs/hd.jpg");
        CHECK_EQ(subs_str(info, "en", 0, "url"),
                 "https://cdn.example.com/cbs/subs.dfxp");
        CHECK_EQ(subs_str(info, "en", 0, "ext"), "dfxp");
        CHECK_EQ(arr_size(info, "formats"), 1u);
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/cbs/embed.mp4");
        CHECK_EQ(fmt_str(info, 0, "ext"), "mp4");
    }
    // ---- cbs-embed-anvato (placeholder key, see header) ----
    {
        auto info = extract_url(
            std::string("https://www.cbsnews.com/embed/video/#") + kCbsEmbedHlsId, ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "ie_key"), "Anvato");
        CHECK(starts_with(strf(info, "url"), "anvato:<redacted>:6376747#"));
        CHECK(contains(strf(info, "url"), "token"));
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "cbsnewsembed 6376747");
    }
    // ---- cbs-news-hls ----
    {
        auto info = extract_url("https://www.cbsnews.com/video/cbs-hls-video/", ctx);
        CHECK_EQ(strf(info, "id"), "cbsVideoId");
        CHECK_EQ(strf(info, "title"), "CBS Full Title");
        CHECK_EQ(strf(info, "description"), "CBS description.");
        CHECK_NEAR(numf(info, "duration"), 205, 0.001);
        CHECK_NEAR(numf(info, "season_number"), 2023, 0.001);
        CHECK_NEAR(numf(info, "episode_number"), 83, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2u);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_url(info, 1), "https://cdn.example.com/cbs/high.m3u8");
        CHECK_EQ(subs_str(info, "en", 0, "ext"), "dfxp");
    }
    // ---- cbs-news-playlist ----
    {
        auto info = extract_url("https://www.cbsnews.com/news/cbs-playlist/", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "cbs-playlist");
        CHECK_EQ(strf(info, "title"), "Playlist Title");
        CHECK_EQ(strf(info, "description"), "Playlist description.");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(entry_str(info, 0, "ie_key"), "CBSNewsEmbed");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://www.cbsnews.com/embed/video/?v=1#embedOne");
        CHECK_EQ(entry_str(info, 1, "url"),
                 "https://cbsnews.com/embed/video/#embedTwo");
    }
    CHECK_THROWS(extract_url("https://www.cbsnews.com/video/cbs-no-video/", ctx));
    // ---- cbs-local ----
    {
        auto info = extract_url("https://www.cbsnews.com/newyork/video/local-video/",
                                ctx);
        CHECK_EQ(strf(info, "id"), "cbsLocalId");
        CHECK_EQ(strf(info, "title"), "Local Title");
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/cbs/local-sd.jpg");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/cbs/local.mp4");
    }
    // ---- cbs-local-anvato (iframe params carry anvack/token) ----
    {
        auto info = extract_url("https://www.cbsnews.com/newyork/news/local-anvato/",
                                ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "ie_key"), "Anvato");
        CHECK(starts_with(strf(info, "url"), "anvato:fixture-anvack:6376747#"));
        CHECK(contains(strf(info, "url"), "fixture-token"));
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "cbslocalarticle 6376747");
    }
    // ---- cbs-local-playlist ----
    {
        auto info = extract_url(
            "https://www.cbsnews.com/losangeles/news/local-playlist/", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "local-playlist");
        CHECK_EQ(arr_size(info, "entries"), 2u);
    }
    // ---- cbs-local-live / cbs-live ----
    {
        auto info = extract_url("https://www.cbsnews.com/losangeles/live/", ctx);
        CHECK_EQ(strf(info, "id"), "CBSN-LA");
        CHECK_EQ(strf(info, "title"), "CBS Live Headline");
        CHECK_EQ(strf(info, "description"), "LIVE RUNDOWN SLUG");
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/cbs/live.jpg");
        CHECK_EQ(fmt_id(info, 0), "hls-800");
    }
    CHECK_THROWS(extract_url("https://www.cbsnews.com/miami/live/", ctx));
    // Atlanta has no locale code upstream: livestream unavailable.
    CHECK_THROWS(extract_url("https://www.cbsnews.com/atlanta/live/", ctx));
    {
        auto info = extract_url("https://www.cbsnews.com/live/", ctx);
        CHECK_EQ(strf(info, "id"), "CBSN-US");
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_EQ(arr_size(info, "formats"), 2u);
    }
    // ---- cbs-livevideo (akamai) ----
    {
        auto info = extract_url("http://www.cbsnews.com/live/video/clinton-sanders/",
                                ctx);
        CHECK_EQ(strf(info, "id"), "clinton-sanders");
        CHECK_EQ(strf(info, "display_id"), "clinton-sanders");
        CHECK_EQ(strf(info, "title"), "Live Video Title");
        CHECK_NEAR(numf(info, "duration"), 334, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 4u);
        CHECK_EQ(fmt_id(info, 0), "hds-800");
        CHECK_EQ(fmt_id(info, 2), "hls-800");
        CHECK_EQ(fmt_url(info, 3),
                 "https://cdn.example.com/cbs/vid,500,800,.csmil/high.m3u8");
    }
    // ---- netease-song (eapi levels + merged lyrics) ----
    {
        auto info = extract_url("https://music.163.com/#/song?id=550136151", ctx);
        CHECK_EQ(strf(info, "id"), "550136151");
        CHECK_EQ(strf(info, "title"), "It's Ok (Live)");
        CHECK_EQ(strf(info, "alt_title"), "Translated Name/Alias Name");
        CHECK_EQ(arr_size(info, "creators"), 2u);
        CHECK_EQ(arr_str(info, "creators", 1), "Artist B");
        CHECK_EQ(arr_str(info, "album_artists", 0), "Album Artist");
        CHECK_EQ(strf(info, "album"), "Album Name");
        CHECK_NEAR(numf(info, "timestamp"), 1522944000, 0.001);
        CHECK_NEAR(numf(info, "duration"), 197, 0.001);
        CHECK_NEAR(numf(info, "average_rating"), 85, 0.001);
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/netease/cover.jpg");
        CHECK_EQ(arr_size(info, "formats"), 3u);
        CHECK_EQ(fmt_id(info, 0), "standard");
        CHECK_EQ(fmt_id(info, 2), "exhigh");
        CHECK_NEAR(fmt_num(info, 0, "abr"), 128, 0.001);
        CHECK_NEAR(fmt_num(info, 2, "filesize"), 7880000, 0.001);
        CHECK_EQ(fmt_str(info, 0, "vcodec"), "none");
        CHECK_EQ(strf(info, "description"),
                 "[00:01.00]First line / Translated first\n"
                 "[00:05.50]Second line / Translated second");
        CHECK_EQ(subs_str(info, "lyrics", 0, "ext"), "lrc");
        CHECK(contains(subs_str(info, "lyrics_merged", 0, "data"),
                       "Translated second"));
        CHECK(contains(subs_str(info, "lyrics_translated", 0, "data"),
                       "[00:05.50]Translated second"));
    }
    // ---- netease-song-instrumental ----
    {
        auto info = extract_url("http://music.163.com/song?id=17241424", ctx);
        CHECK_EQ(strf(info, "title"), "Opus 28");
        CHECK(getf(info, "alt_title") && getf(info, "alt_title")->is_null());
        CHECK_EQ(arr_size(info, "formats"), 1u);
        CHECK(getf(info, "subtitles") == nullptr);
        CHECK(getf(info, "description") == nullptr);
        CHECK_NEAR(numf(info, "duration"), 263, 0.001);
    }
    CHECK_THROWS(extract_url("http://music.163.com/#/song?id=32102397", ctx));
    CHECK_THROWS(extract_url("http://music.163.com/#/song?id=111", ctx));
    CHECK_THROWS(extract_url("http://music.163.com/#/song?id=222", ctx));
    // ---- netease-album ----
    {
        auto info = extract_url("https://music.163.com/#/album?id=133153666", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "133153666");
        CHECK_EQ(strf(info, "title"), "Album Title");
        CHECK_EQ(strf(info, "description"), "Album description.");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/netease/album.jpg");
        CHECK_EQ(strf(info, "upload_date"), "20210913");
        CHECK_EQ(arr_size(info, "entries"), 2u);  // null-id song filtered
        CHECK_EQ(entry_str(info, 0, "ie_key"), "NetEaseMusic");
        CHECK_EQ(entry_str(info, 0, "id"), "111");
        CHECK_EQ(entry_str(info, 0, "title"), "Album Song 1");
        CHECK_EQ(entry_str(info, 1, "url"), "http://music.163.com/#/song?id=222");
    }
    // ---- netease-singer (trans + alias) ----
    {
        auto info = extract_url("http://music.163.com/#/artist?id=10559", ctx);
        CHECK_EQ(strf(info, "id"), "10559");
        CHECK_EQ(strf(info, "title"), "张惠妹 - aMEI;阿妹;阿密特");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(entry_str(info, 1, "title"), "Hot 2");
    }
    {
        auto info = extract_url("http://music.163.com/#/artist?id=124098", ctx);
        CHECK_EQ(strf(info, "title"), "李昇基 - 이승기;Lee Seung Gi");
        CHECK_EQ(arr_size(info, "entries"), 1u);
    }
    // ---- netease-playlist / toplist ----
    {
        auto info = extract_url("http://music.163.com/#/playlist?id=79177352", ctx);
        CHECK_EQ(strf(info, "id"), "79177352");
        CHECK_EQ(strf(info, "title"), "Billboard 2007");
        CHECK_EQ(strf(info, "description"), "Playlist description.");
        CHECK_EQ(arr_size(info, "tags"), 2u);
        CHECK_EQ(arr_str(info, "tags", 0), "欧美");
        CHECK_EQ(strf(info, "uploader"), "Creator Name");
        CHECK_EQ(strf(info, "uploader_id"), "67549805");
        CHECK_NEAR(numf(info, "timestamp"), 1578569373, 0.001);
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(entry_str(info, 0, "title"), "Track 1");
    }
    {
        auto info = extract_url("https://music.163.com/#/discover/toplist?id=60198",
                                ctx);
        CHECK_EQ(strf(info, "title"), "美国Billboard榜 2020-01-09");
        CHECK_EQ(strf(info, "uploader_id"), "48171");
        CHECK_EQ(arr_size(info, "entries"), 1u);
    }
    // ---- netease-mv ----
    {
        auto info = extract_url("https://music.163.com/#/mv?id=10958064", ctx);
        CHECK_EQ(strf(info, "id"), "10958064");
        CHECK_EQ(strf(info, "title"), "交换余生");
        CHECK_EQ(strf(info, "description"), "Brief description.");
        CHECK_EQ(strf(info, "upload_date"), "20200916");
        CHECK_NEAR(numf(info, "duration"), 364, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 123456, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 7890, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 123, 0.001);
        CHECK_EQ(arr_str(info, "creators", 0), "林俊杰");
        CHECK_EQ(arr_size(info, "formats"), 3u);
        CHECK_EQ(fmt_id(info, 0), "240p");
        CHECK_NEAR(fmt_num(info, 0, "height"), 240, 0.001);
        CHECK_EQ(fmt_id(info, 2), "1080p");
        CHECK_EQ(fmt_url(info, 2), "https://cdn.example.com/netease/mv-1080.mp4");
    }
    // ---- netease-program (single) ----
    {
        auto info = extract_url("http://music.163.com/#/program?id=10109055", ctx);
        CHECK_EQ(strf(info, "id"), "32593346");
        CHECK_EQ(strf(info, "title"), "Program Title");
        CHECK_EQ(strf(info, "creator"), "大话西藏");
        CHECK_NEAR(numf(info, "duration"), 900, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1434179287, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1u);
        CHECK_EQ(fmt_id(info, 0), "standard");
    }
    // ---- netease-program-playlist ----
    {
        auto info = extract_url("http://music.163.com/#/program?id=10141022", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "10141022");
        CHECK_EQ(strf(info, "title"), "滚滚电台的有声节目");
        CHECK_EQ(strf(info, "creator"), "滚滚电台ORZ");
        CHECK_EQ(arr_size(info, "entries"), 3u);  // mainSong + songs
        CHECK_EQ(entry_str(info, 0, "id"), "32647209");
        CHECK_EQ(entry_str(info, 1, "title"), "Song A");
        CHECK_EQ(entry_str(info, 2, "id"), "4002");
    }
    {
        auto nopl_ctx = ctx_for(Value::object({{"noplaylist", Value(true)}}));
        auto info = extract_url("http://music.163.com/#/program?id=10141022", nopl_ctx);
        CHECK_EQ(strf(info, "id"), "32647209");
        CHECK_NEAR(numf(info, "duration"), 1104, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1u);
    }
    // ---- netease-djradio (pagination) ----
    {
        auto info = extract_url("http://music.163.com/#/djradio?id=42", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "42");
        CHECK_EQ(strf(info, "title"), "声音蔓延");
        CHECK_EQ(strf(info, "description"), "Radio description.");
        CHECK_EQ(arr_size(info, "entries"), 3u);
        CHECK_EQ(entry_str(info, 0, "ie_key"), "NetEaseMusicProgram");
        CHECK_EQ(entry_str(info, 0, "url"), "http://music.163.com/#/program?id=101");
        CHECK_EQ(entry_str(info, 2, "title"), "Program 3");
    }
    return test_finish("extractors_group35");
}
