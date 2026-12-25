// Tests for src/extractors_group41.cpp (microsoftembed / nba / qqmusic).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group41.py; expected values are from its output.
#include "extractor_base.hpp"
#include "extractors_group41.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G41(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G41";
static const char* kMpd = R"G41(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>)G41";
static const char* kIsm = R"G41(<?xml version="1.0" encoding="utf-8"?>
<SmoothStreamingMedia MajorVersion="2" MinorVersion="0" Duration="600000000" TimeScale="10000000">
  <StreamIndex Type="video" Url="QualityLevels({bitrate})/Fragments(video={start time})" Name="video" Language="und">
    <QualityLevel Index="0" Bitrate="1500000" FourCC="H264" MaxWidth="1280" MaxHeight="720" CodecPrivateData="000000016764001f"/>
    <QualityLevel Index="1" Bitrate="800000" FourCC="H264" MaxWidth="640" MaxHeight="360" CodecPrivateData="000000016764001e"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
  <StreamIndex Type="audio" Url="QualityLevels({bitrate})/Fragments(audio={start time})" Name="audio" Language="eng">
    <QualityLevel Index="0" Bitrate="128000" FourCC="AACL" SamplingRate="48000" Channels="2" CodecPrivateData="1190"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
  <StreamIndex Type="audio" Url="QualityLevels({bitrate})/Fragments(audio={start time})" Name="audio_fr" Language="fra">
    <QualityLevel Index="0" Bitrate="96000" FourCC="AACL" SamplingRate="48000" Channels="2" CodecPrivateData="1190"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
</SmoothStreamingMedia>)G41";

// ---- microsoftembed ----
static const char* kMsEmbedMeta = R"G41({"streams": {"smooth_Streaming": {"url": "https://cdn.example.com/ms/manifest.ism/Manifest"}, "apple_HTTP_Live_Streaming": {"url": "https://cdn.example.com/ms/master.m3u8"}, "mPEG_DASH": {"url": "https://cdn.example.com/ms/manifest.mpd"}, "progressive_MP4": {"url": "https://cdn.example.com/ms/prog.mp4", "heightPixels": 720, "widthPixels": 1280}}, "captions": {"en": {"url": "https://cdn.example.com/ms/en.vtt"}, "es": {"url": "https://cdn.example.com/ms/es.vtt"}}, "snippet": {"title": "Microsoft Embed Title", "activeStartDate": "2021-09-14T15:18:36Z", "minimumAge": "0", "thumbnails": [{"url": "https://cdn.example.com/ms/thumb1.jpg", "width": 640, "height": 360}, {"url": "https://cdn.example.com/ms/thumb1.jpg", "width": 640, "height": 360}, {"url": "https://cdn.example.com/ms/thumb2.jpg", "width": 0, "height": 0}]}})G41";
static const char* kMediusPage = R"G41(<html><head>
<meta property="og:title" content="Medius Title">
<meta property="og:description" content="Medius description.">
<meta property="og:image" content="https://cdn.example.com/medius/thumb.jpg">
</head><body><script>
var StreamUrl = "https://cdn.example.com/medius/video.ism/manifest";
const captionsConfiguration = {"languageList": [
  {"src": "https://cdn.example.com/medius/en.vtt", "srclang": "en", "kind": "captions"},
  {"src": "https://cdn.example.com/medius/ja.vtt", "srclang": "ja", "kind": "subtitles"},
  {"src": "not a url", "srclang": "xx", "kind": "captions"}
]};
</script></body></html>)G41";
static const char* kMediusFallbackPage = R"G41(<html><head>
<meta property="og:title" content="Medius Fallback">
<meta property="og:description" content="Fallback description.">
<meta property="og:image" content="https://cdn.example.com/medius/fallback.jpg">
</head><body><script>
var StreamUrl = "https://cdn.example.com/medius/video.ism/manifest";
var file = {x: 'https://cdn.example.com/medius/subs_en.vtt?token=abc'};
var file = {y: 'https://cdn.example.com/medius/subs_ja.vtt?token=def'};
</script></body></html>)G41";
static const char* kLearnPlaylistPage = R"G41(<html><head>
<meta property="og:title" content="Bash for Beginners">
<meta property="og:description" content="Learn bash.">
</head><body></body></html>)G41";
static const char* kLearnEventsPage = R"G41(<html><head>
<meta property="og:title" content="Microsoft Build 2022 - Events">
<meta property="og:description" content="Build events.">
</head><body></body></html>)G41";
static const char* kLearnEpisodes1 = R"G41({"count": 3, "results": [{"url": "/shows/bash-for-beginners/ep1"}, {"url": "/shows/bash-for-beginners/ep2"}]})G41";
static const char* kLearnEpisodes2 = R"G41({"count": 3, "results": [{"url": "/shows/bash-for-beginners/ep3"}]})G41";
static const char* kLearnSessions = R"G41({"count": 2, "results": [{"url": "/events/build-2022/ts01"}, {"url": "/events/build-2022/ts02"}]})G41";
static const char* kLearnEpisodePage = R"G41(<html><head>
<meta name="entryId" content="d44e1a03-a0e5-45c2-9496-5c9fa08dc94c">
<meta property="og:title" content="Episode Title">
<meta property="og:description" content="Episode description.">
</head><body></body></html>)G41";
static const char* kLearnEpisodeInfo = R"G41({"createTime": "2023-02-14T12:25:47Z", "publicVideo": {"adaptiveVideoUrl": "https://cdn.example.com/learn/video.ism/Manifest", "adaptiveVideoHLSUrl": "https://cdn.example.com/learn/master.m3u8", "adaptiveVideoDashUrl": "https://cdn.example.com/learn/manifest.mpd", "lowQualityVideoUrl": "https://cdn.example.com/learn/low_640x360.mp4", "mediumQualityVideoUrl": "https://cdn.example.com/learn/medium_1280x720.mp4", "highQualityVideoUrl": "https://cdn.example.com/learn/high_1920x1080.mp4", "audioUrl": "https://cdn.example.com/learn/audio.mp3", "captions": [{"language": "en", "url": "https://cdn.example.com/learn/en.vtt"}, {"language": "ja", "url": "https://cdn.example.com/learn/ja.vtt"}, {"language": "xx", "url": "not a url"}], "thumbnailOtherSizes": ["https://cdn.example.com/learn/thumb1.png", "https://cdn.example.com/learn/thumb2.png"]}})G41";
static const char* kLearnSessionPage = R"G41(<html><head>
<meta name="startDate" content="2022-05-24T15:30:00Z">
<meta name="externalVideoUrl" content="https://medius.microsoft.com/Embed/video-nc/9640d86c-f513-4889-959e-5dace86e7d2b">
<meta property="og:title" content="Session Title">
<meta property="og:description" content="Session description.">
</head><body></body></html>)G41";
static const char* kBuildSessions = R"G41([{"sessionId": "b49feb31-afcd-4217-a538-d3ca1d171198", "title": "Build Keynote", "description": "Keynote description.", "startDateTime": "2024-05-21T16:00:00Z", "onDemand": "https://medius.microsoft.com/Embed/video-nc/aee55fb5-fcf9-4b38-b764-a3527cb57554"}, {"sessionId": "11111111-2222-3333-4444-555555555555", "title": "Other Session", "description": "Other description.", "startDateTime": "2024-05-22T16:00:00Z", "onDemand": "https://medius.microsoft.com/Embed/video-nc/22222222-3333-4444-5555-666666666666"}])G41";

// ---- nba ----
static const char* kNbaSolrEmbed = R"G41({"response": {"docs": [{"pid": 659395, "name": "Mix clip title", "description": "Mix clip description.", "image": "thumbs/mix.jpg", "runtime": 95, "releaseDate": "2017-04-15T00:00:00Z", "tags": ["jazz", "clippers"], "seoName": "2017/04/15/0021600001-abc"}]}})G41";
static const char* kNbaSolrWatch = R"G41({"response": {"docs": [{"pid": 330865, "name": "Top dunks", "description": "Dunk description.", "image": "https://cdn.example.com/nba/dunk.jpg", "runtime": "228", "releaseDate": "2019-10-01T00:00:00Z", "tags": ["dunk"], "seoName": "top-100-dunks"}]}})G41";
static const char* kNbaPublish = R"G41({"path": "https://cdn.example.com/nba/mix_pc.m3u8"})G41";
static const char* kNbaCvpXml = R"G41(<?xml version="1.0" encoding="UTF-8"?>
<video id="cvp123">
  <headline>CVP Headline</headline>
  <contentId>content-1</contentId>
  <files>
    <file bitrate="2500">https://cdn.example.com/nba/video_1280x720_2500.mp4</file>
    <file bitrate="800">https://cdn.example.com/nba/video_640x360_800.mp4</file>
    <file bitrate="2500">https://cdn.example.com/nba/video_1280x720_2500.mp4</file>
    <file>https://cdn.example.com/nba/cvp-master.m3u8</file>
    <file>https://cdn.example.com/nba/poster.png</file>
    <file bitrate="en">https://cdn.example.com/nba/captions.srt</file>
    <file>/mp4:protected/secret.mp4</file>
    <file>/secure/secret.m3u8</file>
    <file bitrate="ios_audio">https://cdn.example.com/nba/audio.mp4</file>
    <file bitrate="ios_500">https://cdn.example.com/nba/ios.mp4</file>
  </files>
  <closedCaptions>
    <source format="webvtt"><track url="https://cdn.example.com/nba/en.vtt" lang="en"/></source>
    <source format="scc"><track url="https://cdn.example.com/nba/es.scc" label="es"/></source>
    <source format="smptett"><track url="https://cdn.example.com/nba/big" lang="fr"/></source>
  </closedCaptions>
  <images>
    <image cut="wide" width="1280" height="720">https://cdn.example.com/nba/wide.jpg</image>
    <image name="square">https://cdn.example.com/nba/square.jpg</image>
  </images>
  <poster>https://cdn.example.com/nba/poster.jpg</poster>
  <description>  CVP description.  </description>
  <length>1:35</length>
  <dateCreated uts="1492214400"/>
  <metas version="20170415"/>
  <showTitle>NBA Show</showTitle>
  <seasonNumber>2</seasonNumber>
  <episodeNumber>5</episodeNumber>
  <isLive>false</isLive>
</video>)G41";
static const char* kNbaCollection = R"G41({"results": {"videos": [{"title": "Video One", "image": "https://cdn.example.com/nba/one.jpg", "description": "One description.", "releaseDate": "2020-09-01T00:00:00Z", "program": {"id": "prog1", "title": "Program One", "seoName": "video-one", "description": "Program one description.", "runtimeHours": "0:02:30"}}, {"title": "Video Two", "image": "https://cdn.example.com/nba/two.jpg", "description": "Two description.", "releaseDate": "2020-09-02T00:00:00Z", "program": {"id": "prog2", "slug": "video-two", "runtimeHours": 90}}, {"title": "Skipped", "program": {}}]}})G41";
static const char* kNbaTeamVideo = R"G41({"response": {"result": [{"nid": 45039, "brand": "bulls", "title": "AND WE BACK.", "description": "Schedule release.", "published": "2020-12-04T18:00:00Z", "videoCaptions": {"sidecars": {"en": "https://cdn.example.com/nba/team-en.vtt", "es": "https://cdn.example.com/nba/team-es.vtt"}}, "mp4": "https://cdn.example.com/nba/team.mp4", "videoSource": "https://cdn.example.com/nba/team-source.mov", "m3u8": "https://cdn.example.com/nba/team-master.m3u8", "contentXml": "/teams/bulls/2020/team.xml", "videoId": "teams/bulls/2020/12/04/3478774/clip"}]}})G41";
static const char* kNbaChannelVideos = R"G41({"response": {"result": [{"nid": 111, "brand": "blazers", "headline": "Channel One", "description": "Channel one description.", "published": "2021-01-01T00:00:00Z", "mp4": "https://cdn.example.com/nba/chan1.mp4", "videoId": "teams/blazers/2021/chan1"}, {"nid": 222, "brand": "blazers", "shortHeadline": "Channel Two", "published": "2021-01-02T00:00:00Z", "videoId": "teams/blazers/2021/chan2"}]}})G41";
static const char* kNbaSeriesVideos = R"G41({"response": {"result": [{"nid": 333, "brand": "bucks", "title": "Series One", "published": "2021-02-01T00:00:00Z", "videoId": "teams/bucks/2021/series1"}]}})G41";
static const char* kNbaTeamPage = R"G41(<html><body><script>
var cfg = {videoID: "teams/bulls/2020/12/04/3478774/clip"};
</script></body></html>)G41";
static const char* kNbaChannelPage = R"G41(<html><body><script>
var cfg = {videoSubCategory: "summer_league"};
</script></body></html>)G41";

// ---- qqmusic ----
static const char* kQqSongPage = R"G41(<html><body><script>
window.__INITIAL_DATA__ = {"detail": {
  "picurl": "https://cdn.example.com/qq/song.jpg",
  "info": {
    "intro": {"content": [{"value": "Intro line one."}, {"value": "Intro line two."}]},
    "genre": {"content": [{"value": "Pop"}, {"value": "Rock"}]}
  }
}};
</script></body></html>)G41";
static const char* kQqSongInfo = R"G41({"info": {"data": {"track_info": {"title": "Song Title", "subtitle": "Alt Title", "album": {"title": "Album Title"}, "time_public": "2011-12-30", "singer": [{"name": "Singer A"}, {"name": "Singer B"}], "interval": 281, "file": {"media_mid": "MEDIA123", "size_flac": 30000000, "size_320mp3": 11000000, "size_128mp3": 4500000}}}}})G41";
// lyric = base64("[00:01.00]Lyric line\n[00:05.00]Second line")
static const char* kQqSongFormats = R"G41({"req_1": {"code": 0, "data": {"midurlinfo": [{"songmid": "004Ti8rT003TaZ", "filename": "F000MEDIA123.flac", "purl": "F000MEDIA123.flac?vkey=abc"}, {"songmid": "004Ti8rT003TaZ", "filename": "M800MEDIA123.mp3", "purl": "M800MEDIA123.mp3?vkey=def"}, {"songmid": "004Ti8rT003TaZ", "filename": "M500MEDIA123.mp3", "purl": ""}, {"songmid": "OTHER", "filename": "M800OTHER.mp3", "purl": "M800OTHER.mp3"}, {"songmid": "004Ti8rT003TaZ", "filename": "X999MEDIA123.bin", "purl": "X999MEDIA123.bin"}]}}, "req_2": {"code": 0, "data": {"lyric": "WzAwOjAxLjAwXUx5cmljIGxpbmUKWzAwOjA1LjAwXVNlY29uZCBsaW5l"}}})G41";
static const char* kQqSongNoFormats = R"G41({"req_1": {"code": 0, "data": {"midurlinfo": []}}, "req_2": {"code": 0, "data": {}}})G41";
static const char* kQqSongCodeError = R"G41({"req_1": {"code": 104003, "data": {}}, "req_2": {"code": 0, "data": {}}})G41";
static const char* kQqSingerPage = R"G41(<html><body><script>
window.__INITIAL_DATA__ = {"singerDetail": {
  "basic_info": {"name": "Singer Name"},
  "ex_info": {"desc": "Singer description."},
  "pic": {"pic": "https://cdn.example.com/qq/singer.jpg"}
}};
</script></body></html>)G41";
static const char* kQqSingerSongs = R"G41({"req_1": {"data": {"songlist": [{"mid": "songmid1", "title": "Singer Song One"}, {"mid": "songmid2", "title": "Singer Song Two"}]}}})G41";
static const char* kQqAlbum = R"G41({"data": {"name": "Album Name", "desc": "  Album description.  ", "list": [{"songmid": "albummid1", "songname": "Album Song One"}, {"songmid": "albummid2", "songname": "Album Song Two"}, {"songname": "No Mid"}]}})G41";
static const char* kQqToplist = R"G41({"topinfo": {"ListName": "Top List", "info": "Toplist description."}, "update_time": "2024-01-01", "songlist": [{"data": {"songmid": "topmid1", "songname": "Top Song One"}}, {"data": {"songmid": "topmid2", "songname": "Top Song Two"}}]})G41";
static const char* kQqPlaylist = R"G41(callback({"cdlist": [{"dissname": "Playlist Name", "desc": "<p>Playlist <b>description</b>.</p>", "songlist": [{"songmid": "listmid1", "songname": "List Song One"}, {"songmid": "listmid2", "songname": "List Song Two"}]}]}))G41";
static const char* kQqPlaylistError = R"G41(callback({"cdlist": [], "code": 1, "subcode": 2, "msg": "not found"}))G41";
static const char* kQqMv = R"G41({"mvInfo": {"data": {"002Vsarh3SVU8K": {"name": "MV Title", "desc": "MV description.", "cover_pic": "https://cdn.example.com/qq/mv.jpg", "pubdate": 1688918400, "duration": 313, "singers": [{"name": "Singer A"}], "playcnt": 123456, "play_forbid_reason": 0}}}, "mvUrl": {"data": {"002Vsarh3SVU8K": {"mp4": [{"freeflow_url": ["https://cdn.example.com/qq/mv-1080.mp4"], "fileSize": 50000000, "newFileType": 1080}, {"freeflow_url": ["https://cdn.example.com/qq/mv-720.mp4"], "fileSize": "20000000", "newFileType": "720"}, {"freeflow_url": [], "fileSize": 1, "newFileType": "empty"}]}}}})G41";
static const char* kQqMvGeo = R"G41({"mvInfo": {"data": {"GEOVID123": {"name": "Geo MV", "play_forbid_reason": 3}}}, "mvUrl": {"data": {"GEOVID123": {"mp4": []}}}})G41";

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
        // microsoftembed
        if (starts_with(url, "https://prod-video-cms-rt-microsoft-com.akamaized.net/vhs/api/videos/"))
            return FetchResult{kMsEmbedMeta, url};
        if (starts_with(url, "https://cdn.example.com/ms/manifest.ism/Manifest"))
            return FetchResult{kIsm, url};
        if (starts_with(url, "https://cdn.example.com/ms/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/ms/manifest.mpd"))
            return FetchResult{kMpd, url};
        if (starts_with(url, "https://medius.microsoft.com/Embed/video-nc/9640d86c"))
            return FetchResult{kMediusPage, url};
        if (starts_with(url, "https://medius.microsoft.com/Embed/video-nc/aaaaaaaa"))
            return FetchResult{kMediusFallbackPage, url};
        if (starts_with(url, "https://cdn.example.com/medius/video.ism/manifest"))
            return FetchResult{kIsm, url};
        if (starts_with(url, "https://learn.microsoft.com/en-us/shows/bash-for-beginners/what-is"))
            return FetchResult{kLearnEpisodePage, url};
        if (starts_with(url, "https://learn.microsoft.com/api/video/public/v1/entries/"))
            return FetchResult{kLearnEpisodeInfo, url};
        if (starts_with(url, "https://cdn.example.com/learn/video.ism/Manifest"))
            return FetchResult{kIsm, url};
        if (starts_with(url, "https://cdn.example.com/learn/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/learn/manifest.mpd"))
            return FetchResult{kMpd, url};
        if (starts_with(url, "https://learn.microsoft.com/api/contentbrowser/search/shows/")) {
            if (contains(url, "$skip=2")) return FetchResult{kLearnEpisodes2, url};
            return FetchResult{kLearnEpisodes1, url};
        }
        if (starts_with(url, "https://learn.microsoft.com/api/contentbrowser/search/events/"))
            return FetchResult{kLearnSessions, url};
        if (starts_with(url, "https://learn.microsoft.com/en-us/shows/bash-for-beginners"))
            return FetchResult{kLearnPlaylistPage, url};
        if (starts_with(url, "https://learn.microsoft.com/en-us/events/build-2022/ts01"))
            return FetchResult{kLearnSessionPage, url};
        if (starts_with(url, "https://learn.microsoft.com/en-us/events/build-2022"))
            return FetchResult{kLearnEventsPage, url};
        if (starts_with(url, "https://api-v2.build.microsoft.com/api/session/all/en-US"))
            return FetchResult{kBuildSessions, url};
        // nba
        if (starts_with(url, "https://neulionscnbav2-a.akamaihd.net/solr/nbad_program/usersearch")) {
            if (contains(url, "pid:659395")) return FetchResult{kNbaSolrEmbed, url};
            return FetchResult{kNbaSolrWatch, url};
        }
        if (starts_with(url, "https://watch.nba.com/service/publishpoint")) {
            if (contains(url, "id=659395")) return FetchResult{kNbaPublish, url};
            return FetchResult{"{}", url};
        }
        if (starts_with(url, "https://cdn.example.com/nba/mix.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "http://secure.nba.com/"))
            return FetchResult{kNbaCvpXml, url};
        if (starts_with(url, "https://cdn.example.com/nba/cvp-master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://content-api-prod.nba.com/public/1/endeavor/video-list/collection/"))
            return FetchResult{kNbaCollection, url};
        if (starts_with(url, "https://api.nba.net/2/")) {
            if (contains(url, "channels=summer_league"))
                return FetchResult{kNbaChannelVideos, url};
            if (contains(url, "channels=On"))
                return FetchResult{kNbaSeriesVideos, url};
            return FetchResult{kNbaTeamVideo, url};
        }
        if (starts_with(url, "https://cdn.example.com/nba/team-source.mov"))
            return FetchResult{"", url};
        if (starts_with(url, "https://cdn.example.com/nba/team-master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://www.nba.com/bulls/video/"))
            return FetchResult{kNbaTeamPage, url};
        if (starts_with(url, "https://www.nba.com/blazers/video/channel/"))
            return FetchResult{kNbaChannelPage, url};
        // qqmusic
        if (starts_with(url, "https://u.y.qq.com/cgi-bin/musicu.fcg")) {
            if (contains(body, "get_song_detail_yqq"))
                return FetchResult{kQqSongInfo, url};
            if (contains(body, "CgiGetVkey")) {
                if (contains(body, "NOFORMAT"))
                    return FetchResult{kQqSongNoFormats, url};
                if (contains(body, "CODEERR"))
                    return FetchResult{kQqSongCodeError, url};
                return FetchResult{kQqSongFormats, url};
            }
            if (contains(body, "get_singer_detail_info"))
                return FetchResult{kQqSingerSongs, url};
            if (contains(body, "get_video_info_batch")) {
                if (contains(body, "GEOVID123")) return FetchResult{kQqMvGeo, url};
                return FetchResult{kQqMv, url};
            }
        }
        if (starts_with(url, "https://y.qq.com/n/ryqq/songDetail/"))
            return FetchResult{kQqSongPage, url};
        if (starts_with(url, "https://y.qq.com/n/ryqq/singer/"))
            return FetchResult{kQqSingerPage, url};
        if (starts_with(url, "http://i.y.qq.com/v8/fcg-bin/fcg_v8_album_info_cp.fcg"))
            return FetchResult{kQqAlbum, url};
        if (starts_with(url, "http://i.y.qq.com/v8/fcg-bin/fcg_v8_toplist_cp.fcg"))
            return FetchResult{kQqToplist, url};
        if (starts_with(url, "http://i.y.qq.com/qzone-music/fcg-bin/fcg_ucc_getcdinfo_byids_cp.fcg")) {
            if (contains(url, "disstid=999")) return FetchResult{kQqPlaylistError, url};
            return FetchResult{kQqPlaylist, url};
        }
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
static double fmt_num(const Value& info, size_t i, const char* key) {
    return numf(fmt_at(info, i), key);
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
static std::string thumb_url(const Value& info, size_t i) {
    const Value* f = info.find("thumbnails");
    if (!f || !f->is_array() || i >= f->as_array().size()) return "\x01";
    return strf(f->as_array()[i], "url");
}
static double thumb_num(const Value& info, size_t i, const char* key) {
    const Value* f = info.find("thumbnails");
    if (!f || !f->is_array() || i >= f->as_array().size()) return -1;
    return numf(f->as_array()[i], key);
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

int main() {
    auto ctx = ctx_for();

    // ---- registration ----
    {
        std::vector<std::shared_ptr<InfoExtractor>> ies;
        register_group41_extractors(ies);
        CHECK_EQ(ies.size(), 18);
        CHECK_EQ(ies[0]->ie_key(), "MicrosoftEmbed");
        CHECK_EQ(ies[5]->ie_key(), "MicrosoftBuild");
        CHECK_EQ(ies[6]->ie_key(), "NBAWatchEmbed");
        CHECK_EQ(ies[11]->ie_key(), "NBA");
        CHECK_EQ(ies[12]->ie_key(), "QQMusic");
        CHECK_EQ(ies[17]->ie_key(), "QQMusicVideo");
        CHECK(ies[0]->working());
        CHECK(!ies[6]->working());   // nba.py _WORKING = False
        CHECK(!ies[11]->working());
        CHECK(ies[17]->working());
        // channel URL routes to NBAChannel, not NBA (dropped lookahead)
        const char* channel_url =
            "https://www.nba.com/blazers/video/channel/summer_league";
        InfoExtractor* first = nullptr;
        for (auto& ie : ies)
            if (ie->suitable(channel_url)) { first = ie.get(); break; }
        CHECK(first != nullptr);
        CHECK_EQ(first ? first->ie_key() : "", "NBAChannel");
        CHECK(ies[5]->suitable("https://build.microsoft.com/en-US/sessions"));
        CHECK(ies[5]->suitable(
            "https://build.microsoft.com/en-US/sessions/"
            "b49feb31-afcd-4217-a538-d3ca1d171198?source=sessions"));
    }

    // ---- microsoftembed ----
    {
        auto info = extract_url(
            "https://www.microsoft.com/en-us/videoplayer/embed/RWL07e", ctx);
        CHECK_EQ(strf(info, "id"), "RWL07e");
        CHECK_EQ(strf(info, "title"), "Microsoft Embed Title");
        CHECK_NEAR(numf(info, "timestamp"), 1631632716, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 0, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 9);
        CHECK_EQ(fmt_id(info, 0), "mss-video-1500");
        CHECK_EQ(fmt_id(info, 2), "mss-audio-128");
        CHECK_EQ(strf(fmt_at(info, 2), "language"), "eng");
        CHECK_EQ(fmt_id(info, 4), "800");
        CHECK_EQ(fmt_url(info, 4), "https://cdn.example.com/ms/low.m3u8");
        CHECK_EQ(fmt_id(info, 6), "v720");
        CHECK_EQ(fmt_id(info, 8), "progressive_MP4");
        CHECK_EQ(fmt_url(info, 8), "https://cdn.example.com/ms/prog.mp4");
        CHECK_NEAR(fmt_num(info, 8, "width"), 1280, 0.001);
        CHECK_NEAR(fmt_num(info, 8, "height"), 720, 0.001);
        CHECK_EQ(subs_str(info, "en", 0, "url"),
                 "https://cdn.example.com/ms/en.vtt");
        CHECK_EQ(subs_str(info, "es", 0, "ext"), "vtt");
        CHECK_EQ(arr_size(info, "thumbnails"), 2);  // duplicate removed
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/ms/thumb1.jpg");
        CHECK_NEAR(thumb_num(info, 0, "width"), 640, 0.001);
        CHECK_EQ(thumb_url(info, 1), "https://cdn.example.com/ms/thumb2.jpg");
        CHECK_NEAR(thumb_num(info, 1, "width"), -1, 0.001);
    }
    {
        auto info = extract_url(
            "https://medius.microsoft.com/Embed/video-nc/"
            "9640d86c-f513-4889-959e-5dace86e7d2b",
            ctx);
        CHECK_EQ(strf(info, "id"), "9640d86c-f513-4889-959e-5dace86e7d2b");
        CHECK_EQ(strf(info, "title"), "Medius Title");
        CHECK_EQ(strf(info, "description"), "Medius description.");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/medius/thumb.jpg");
        CHECK_EQ(arr_size(info, "formats"), 4);
        CHECK_EQ(fmt_id(info, 0), "video-1500");
        CHECK_NEAR(fmt_num(info, 0, "language_preference"), -10, 0.001);
        CHECK_EQ(fmt_id(info, 2), "audio-128");
        CHECK_NEAR(fmt_num(info, 2, "language_preference"), -1, 0.001);
        CHECK_EQ(fmt_id(info, 3), "audio_fr-96");
        CHECK_NEAR(fmt_num(info, 3, "language_preference"), -10, 0.001);
        CHECK_EQ(subs_str(info, "en", 0, "url"),
                 "https://cdn.example.com/medius/en.vtt");
        CHECK_EQ(subs_str(info, "en", 0, "name"), "captions");
        CHECK_EQ(subs_str(info, "ja", 0, "name"), "subtitles");
        CHECK_EQ(subs_size(info, "xx"), 0);
    }
    {
        auto info = extract_url(
            "https://medius.microsoft.com/Embed/Video?id="
            "aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee",
            ctx);
        CHECK_EQ(strf(info, "title"), "Medius Fallback");
        CHECK_EQ(subs_str(info, "en", 0, "url"),
                 "https://cdn.example.com/medius/subs_en.vtt?token=abc");
        CHECK_EQ(subs_str(info, "ja", 0, "url"),
                 "https://cdn.example.com/medius/subs_ja.vtt?token=def");
    }
    {
        auto info = extract_url(
            "https://learn.microsoft.com/en-us/shows/bash-for-beginners", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "bash-for-beginners");
        CHECK_EQ(strf(info, "title"), "Bash for Beginners");
        CHECK_EQ(strf(info, "description"), "Learn bash.");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://learn.microsoft.com/en-us/shows/bash-for-beginners/ep1");
        CHECK_EQ(entry_str(info, 2, "url"),
                 "https://learn.microsoft.com/en-us/shows/bash-for-beginners/ep3");
    }
    {
        auto info = extract_url(
            "https://learn.microsoft.com/en-us/events/build-2022", ctx);
        CHECK_EQ(strf(info, "id"), "build-2022");
        CHECK_EQ(strf(info, "title"), "Microsoft Build 2022 - Events");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 1, "url"),
                 "https://learn.microsoft.com/en-us/events/build-2022/ts02");
    }
    {
        auto info = extract_url(
            "https://learn.microsoft.com/en-us/shows/bash-for-beginners/"
            "what-is-the-difference",
            ctx);
        CHECK_EQ(strf(info, "id"), "d44e1a03-a0e5-45c2-9496-5c9fa08dc94c");
        CHECK_EQ(strf(info, "title"), "Episode Title");
        CHECK_NEAR(numf(info, "timestamp"), 1676377547, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 12);
        CHECK_EQ(fmt_id(info, 0), "video-1500");
        CHECK_EQ(fmt_id(info, 4), "hls-800");
        CHECK_EQ(fmt_id(info, 6), "dash-v720");
        CHECK_EQ(fmt_id(info, 8), "video-http-low");
        CHECK_NEAR(fmt_num(info, 8, "width"), 640, 0.001);
        CHECK_EQ(strf(fmt_at(info, 8), "acodec"), "none");
        CHECK_EQ(fmt_id(info, 10), "video-http-high");
        CHECK_NEAR(fmt_num(info, 10, "height"), 1080, 0.001);
        CHECK_EQ(fmt_id(info, 11), "audio-http");
        CHECK_EQ(strf(fmt_at(info, 11), "vcodec"), "none");
        CHECK_EQ(subs_str(info, "en", 0, "url"),
                 "https://cdn.example.com/learn/en.vtt");
        CHECK_EQ(subs_size(info, "xx"), 0);
        CHECK_EQ(arr_size(info, "thumbnails"), 2);
        CHECK_EQ(thumb_url(info, 1), "https://cdn.example.com/learn/thumb2.png");
    }
    {
        auto info = extract_url(
            "https://learn.microsoft.com/en-us/events/build-2022/"
            "ts01-rapidly-code",
            ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "ie_key"), "MicrosoftMedius");
        CHECK_EQ(strf(info, "url"),
                 "https://medius.microsoft.com/Embed/video-nc/"
                 "9640d86c-f513-4889-959e-5dace86e7d2b");
        CHECK_EQ(strf(info, "title"), "Session Title");
        CHECK_NEAR(numf(info, "timestamp"), 1653406200, 0.001);
    }
    {
        auto info = extract_url(
            "https://build.microsoft.com/en-US/sessions/"
            "b49feb31-afcd-4217-a538-d3ca1d171198?source=sessions",
            ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "id"), "b49feb31-afcd-4217-a538-d3ca1d171198");
        CHECK_EQ(strf(info, "ie_key"), "MicrosoftMedius");
        CHECK_EQ(strf(info, "title"), "Build Keynote");
        CHECK_NEAR(numf(info, "timestamp"), 1716307200, 0.001);
        CHECK_EQ(strf(info, "url"),
                 "https://medius.microsoft.com/Embed/video-nc/"
                 "aee55fb5-fcf9-4b38-b764-a3527cb57554");
    }
    {
        auto info =
            extract_url("https://build.microsoft.com/en-US/sessions", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "sessions");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 1, "title"), "Other Session");
        CHECK_NEAR(entry_num(info, 1, "timestamp"), 1716393600, 0.001);
    }
    {
        auto info = extract_url(
            "https://build.microsoft.com/en-US/sessions/"
            "99999999-8888-7777-6666-555555555555",
            ctx);
        CHECK(info.is_null());  // Python returns None
    }

    // ---- nba ----
    {
        auto info = extract_url("http://watch.nba.com/embed?id=659395", ctx);
        CHECK_EQ(strf(info, "id"), "659395");
        CHECK_EQ(strf(info, "title"), "Mix clip title");
        CHECK_EQ(strf(info, "description"), "Mix clip description.");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://nbadsdmt.akamaized.net/media/nba/nba/thumbs/"
                 "thumbs/mix.jpg");
        CHECK_NEAR(numf(info, "duration"), 95, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1492214400, 0.001);
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "jazz");
        // merged CVP fields
        CHECK_EQ(strf(info, "series"), "NBA Show");
        CHECK_NEAR(numf(info, "season_number"), 2, 0.001);
        CHECK_NEAR(numf(info, "episode_number"), 5, 0.001);
        CHECK_EQ(strf(info, "upload_date"), "20170415");
        CHECK_EQ(arr_size(info, "formats"), 10);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_id(info, 2), "http-800");
        CHECK_EQ(fmt_url(info, 2), "https://cdn.example.com/nba/low");
        CHECK_EQ(strf(fmt_at(info, 2), "protocol"), "http");
        CHECK_EQ(fmt_id(info, 4), "2500");
        CHECK_NEAR(fmt_num(info, 4, "width"), 1280, 0.001);
        CHECK_NEAR(fmt_num(info, 4, "tbr"), 2500, 0.001);
        CHECK_EQ(fmt_id(info, 5), "800");
        CHECK_EQ(fmt_id(info, 6), "hls-800");  // CVP m3u8
        CHECK_EQ(fmt_id(info, 8), "ios_audio");
        CHECK_EQ(strf(fmt_at(info, 8), "ext"), "m4a");
        CHECK_EQ(strf(fmt_at(info, 8), "vcodec"), "none");
        CHECK_EQ(fmt_id(info, 9), "ios_500");
        CHECK_NEAR(fmt_num(info, 9, "tbr"), 500, 0.001);
        CHECK_EQ(subs_size(info, "en"), 2);
        CHECK_EQ(subs_str(info, "en", 0, "ext"), "srt");
        CHECK_EQ(subs_str(info, "en", 1, "ext"), "vtt");
        CHECK_EQ(subs_str(info, "es", 0, "ext"), "scc");
        CHECK_EQ(subs_size(info, "fr"), 0);
        CHECK_EQ(arr_size(info, "thumbnails"), 3);
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/nba/poster.png");
        CHECK_EQ(thumb_url(info, 1), "https://cdn.example.com/nba/wide.jpg");
        CHECK_NEAR(thumb_num(info, 1, "width"), 1280, 0.001);
        CHECK_EQ(thumb_url(info, 2), "https://cdn.example.com/nba/square.jpg");
    }
    {
        auto info = extract_url(
            "https://watch.nba.com/video/top-100-dunks-from-the-2019-20-season",
            ctx);
        CHECK_EQ(strf(info, "id"), "330865");
        CHECK_EQ(strf(info, "title"), "Top dunks");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/nba/dunk.jpg");
        CHECK_NEAR(numf(info, "duration"), 228, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1569888000, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 0);
    }
    {
        auto info = extract_url(
            "https://watch.nba.com/video/top-100-dunks"
            "?collection=season-preview-2020",
            ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "ie_key"), "NBAWatchCollection");
        CHECK_EQ(strf(info, "id"), "season-preview-2020");
        CHECK_EQ(strf(info, "url"),
                 "https://www.nba.com/watch/list/collection/season-preview-2020");
    }
    {
        auto info = extract_url(
            "https://watch.nba.com/list/collection/season-preview-2020", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "season-preview-2020");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "prog1");
        CHECK_EQ(entry_str(info, 0, "title"), "Program One");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://www.nba.com/watch/video/video-one");
        CHECK_NEAR(entry_num(info, 0, "duration"), 150, 0.001);
        CHECK_NEAR(entry_num(info, 0, "timestamp"), 1598918400, 0.001);
        CHECK_EQ(entry_str(info, 1, "title"), "Video Two");
        CHECK_NEAR(entry_num(info, 1, "duration"), -1, 0.001);
    }
    {
        auto info = extract_url(
            "https://secure.nba.com/assets/amp/include/video/iframe.html"
            "?contentId=teams/bulls/2020/12/04/3478774/clip&team=bulls",
            ctx);
        CHECK_EQ(strf(info, "id"), "45039");
        CHECK_EQ(strf(info, "title"), "AND WE BACK.");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/nba/poster.jpg");
        CHECK_NEAR(numf(info, "duration"), 95, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 10);
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/nba/team.mp4");
        CHECK_EQ(fmt_id(info, 1), "source");
        CHECK_NEAR(fmt_num(info, 1, "quality"), 1, 0.001);
        CHECK_EQ(fmt_id(info, 2), "hls-800");
        CHECK_EQ(fmt_id(info, 4), "2500");
        CHECK_EQ(subs_size(info, "en"), 4);
        CHECK_EQ(subs_str(info, "en", 0, "url"),
                 "https://cdn.example.com/nba/team-en.vtt");
        CHECK_EQ(subs_str(info, "en", 2, "ext"), "srt");
        CHECK_EQ(subs_str(info, "en", 3, "ext"), "vtt");
        CHECK_EQ(arr_size(info, "thumbnails"), 3);
    }
    {
        auto info = extract_url(
            "https://secure.nba.com/assets/amp/include/video/iframe.html"
            "?contentId=2016/10/29/0021600027boschaplay7&team=",
            ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "ie_key"), "NBAWatch");
        CHECK_EQ(strf(info, "url"),
                 "https://watch.nba.com/video/2016/10/29/0021600027boschaplay7");
    }
    {
        auto info = extract_url(
            "https://www.nba.com/bulls/video/teams/bulls/2020/12/04/3478774/clip",
            ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "ie_key"), "NBAEmbed");
        CHECK_EQ(strf(info, "url"),
                 "https://secure.nba.com/assets/amp/include/video/iframe.html"
                 "?contentId=teams%2Fbulls%2F2020%2F12%2F04%2F3478774%2Fclip"
                 "&team=bulls");
    }
    {
        auto info = extract_url(
            "https://www.nba.com/bucks/play#/video/"
            "teams%2Fbucks%2F2020%2F12%2F17%2F64860%2Fclip-64860",
            ctx);
        CHECK_EQ(strf(info, "ie_key"), "NBAEmbed");
        CHECK_EQ(strf(info, "url"),
                 "https://secure.nba.com/assets/amp/include/video/iframe.html"
                 "?contentId=teams%2Fbucks%2F2020%2F12%2F17%2F64860%2Fclip-64860"
                 "&team=bucks");
    }
    {
        auto info = extract_url(
            "https://www.nba.com/blazers/video/channel/summer_league", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "title"), "summer_league");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "111");
        CHECK_EQ(entry_str(info, 0, "title"), "Channel One");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "NBAEmbed");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://secure.nba.com/assets/amp/include/video/iframe.html"
                 "?contentId=teams%2Fblazers%2F2021%2Fchan1&team=blazers");
        CHECK_NEAR(entry_num(info, 0, "timestamp"), 1609459200, 0.001);
        CHECK_EQ(arr_size(entry_at(info, 0), "formats"), 1);
        CHECK_EQ(entry_str(info, 1, "title"), "Channel Two");
        CHECK_EQ(arr_size(entry_at(info, 1), "formats"), 0);
    }
    {
        auto info =
            extract_url("https://www.nba.com/bucks/play#/series/On%20This%20Date",
                        ctx);
        CHECK_EQ(strf(info, "title"), "On This Date");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "title"), "Series One");
    }

    // ---- qqmusic ----
    {
        auto info = extract_url(
            "https://y.qq.com/n/ryqq/songDetail/004Ti8rT003TaZ", ctx);
        CHECK_EQ(strf(info, "id"), "004Ti8rT003TaZ");
        CHECK_EQ(strf(info, "title"), "Song Title");
        CHECK_EQ(strf(info, "alt_title"), "Alt Title");
        CHECK_EQ(strf(info, "album"), "Album Title");
        CHECK_EQ(strf(info, "release_date"), "20111230");
        CHECK_NEAR(numf(info, "duration"), 281, 0.001);
        CHECK_EQ(arr_size(info, "creators"), 2);
        CHECK_EQ(arr_str(info, "creators", 1), "Singer B");
        CHECK_EQ(arr_size(info, "genres"), 2);
        CHECK_EQ(arr_str(info, "genres", 0), "Pop");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/qq/song.jpg");
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_EQ(fmt_id(info, 0), "flac");
        CHECK_EQ(fmt_url(info, 0),
                 "https://dl.stream.qqmusic.qq.com/F000MEDIA123.flac?vkey=abc");
        CHECK_NEAR(fmt_num(info, 0, "quality"), 60, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "filesize"), 30000000, 0.001);
        CHECK_EQ(strf(fmt_at(info, 0), "vcodec"), "none");
        CHECK_EQ(fmt_id(info, 1), "320mp3");
        CHECK_NEAR(fmt_num(info, 1, "abr"), 320, 0.001);
        CHECK_NEAR(fmt_num(info, 1, "filesize"), 11000000, 0.001);
        CHECK_EQ(fmt_id(info, 2), "\x01");  // unknown prefix -> null
        CHECK_EQ(fmt_url(info, 2),
                 "https://dl.stream.qqmusic.qq.com/X999MEDIA123.bin");
        CHECK_EQ(subs_str(info, "origin", 0, "ext"), "lrc");
        CHECK_EQ(subs_str(info, "origin", 0, "data"),
                 "[00:01.00]Lyric line\n[00:05.00]Second line");
        CHECK_EQ(strf(info, "description"),
                 "Intro line one.\n[00:01.00]Lyric line\n[00:05.00]Second line");
    }
    {
        std::string msg = error_msg([&] {
            return extract_url("https://y.qq.com/n/ryqq/songDetail/NOFORMAT123",
                               ctx);
        });
        CHECK(contains(msg, "only available for registered users"));
    }
    {
        std::string msg = error_msg([&] {
            return extract_url("https://y.qq.com/n/ryqq/songDetail/CODEERR123",
                               ctx);
        });
        CHECK_EQ(msg, "Failed to download format info, error code 104003");
    }
    {
        auto info =
            extract_url("https://y.qq.com/n/ryqq/singer/001BLpXF2DyJe2", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "001BLpXF2DyJe2");
        CHECK_EQ(strf(info, "title"), "Singer Name");
        CHECK_EQ(strf(info, "description"), "Singer description.");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/qq/singer.jpg");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "songmid1");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "QQMusic");
        CHECK_EQ(entry_str(info, 0, "title"), "Singer Song One");
        CHECK_EQ(entry_str(info, 1, "url"),
                 "https://y.qq.com/n/ryqq/songDetail/songmid2");
    }
    {
        auto info =
            extract_url("https://y.qq.com/n/ryqq/albumDetail/000gXCTb2AhRR1", ctx);
        CHECK_EQ(strf(info, "id"), "000gXCTb2AhRR1");
        CHECK_EQ(strf(info, "title"), "Album Name");
        CHECK_EQ(strf(info, "description"), "Album description.");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "title"), "Album Song One");
    }
    {
        auto info = extract_url("https://y.qq.com/n/ryqq/toplist/123", ctx);
        CHECK_EQ(strf(info, "id"), "123");
        CHECK_EQ(strf(info, "title"), "Top List 2024-01-01");
        CHECK_EQ(strf(info, "description"), "Toplist description.");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 1, "id"), "topmid2");
    }
    {
        auto info =
            extract_url("https://y.qq.com/n/ryqq/playlist/1374105607", ctx);
        CHECK_EQ(strf(info, "id"), "1374105607");
        CHECK_EQ(strf(info, "title"), "Playlist Name");
        CHECK_EQ(strf(info, "description"), "Playlist description.");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "listmid1");
    }
    {
        std::string msg = error_msg([&] {
            return extract_url("https://y.qq.com/n/ryqq/playlist/999", ctx);
        });
        CHECK_EQ(msg, "Unable to get playlist info: 1-2: not found");
    }
    {
        auto info = extract_url("https://y.qq.com/n/ryqq/mv/002Vsarh3SVU8K", ctx);
        CHECK_EQ(strf(info, "id"), "002Vsarh3SVU8K");
        CHECK_EQ(strf(info, "title"), "MV Title");
        CHECK_EQ(strf(info, "description"), "MV description.");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/qq/mv.jpg");
        CHECK_NEAR(numf(info, "release_timestamp"), 1688918400, 0.001);
        CHECK_NEAR(numf(info, "duration"), 313, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 123456, 0.001);
        CHECK_EQ(arr_str(info, "creators", 0), "Singer A");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "1080");
        CHECK_NEAR(fmt_num(info, 0, "filesize"), 50000000, 0.001);
        CHECK_EQ(fmt_id(info, 1), "720");
        CHECK_NEAR(fmt_num(info, 1, "filesize"), 20000000, 0.001);
    }
    {
        std::string msg = error_msg([&] {
            return extract_url("https://y.qq.com/n/ryqq/mv/GEOVID123", ctx);
        });
        CHECK(contains(msg, "geo restriction"));
    }

    return test_finish("test_extractors_group41");
}
