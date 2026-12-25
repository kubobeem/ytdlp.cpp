// Tests for src/extractors_group28.cpp (site extractors, group 28).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group28.py; expected values are from
// cpp/scripts/oracle_group28.out.
#include "extractor_base.hpp"
#include "extractors_group28.hpp"
#include "utils_url.hpp"

#include <ctime>
#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G28(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G28";
static const char* kMpd = R"G28(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>)G28";

static const char* kM3u8Media = R"G28(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-TARGETDURATION:10
#EXT-X-MEDIA-SEQUENCE:0
#EXTINF:10.0,
seg1.ts
#EXTINF:10.0,
seg2.ts
)G28";

// ---- epidemicsound ----
static const char* kEpidemicTrack = R"G28({"id": 148700, "publicSlug": "mj8GTTwsZd", "title": "Noplace", "oldTitle": "Noplace (old)", "length": 237, "added": "2023-09-11T10:00:00Z", "releaseDate": "2023-11-21T10:00:00Z", "genres": [{"tag": "drum and bass"}, {"tag": "energetic genre"}], "metadataTags": ["liquid drum n bass", "energetic"], "isExplicit": true, "imageUrl": "https://cdn.example.com/epidemic/cover.jpg?width=640&height=360", "coverArt": {"baseUrl": "https://cdn.example.com/epidemic/art/", "sizes": ["300x300.jpg", "3000x3000.jpg", "300x300.jpg"]}, "stems": {"full": {"s3TrackId": 111, "stemType": "full", "lqMp3Url": "https://cdn.example.com/epidemic/full.mp3"}, "vocals": {"s3TrackId": "222", "lqMp3Url": "https://cdn.example.com/epidemic/vocals.mp3"}, "muted": {"s3TrackId": 333, "stemType": "muted", "lqMp3Url": null}}})G28";
static const char* kEpidemicSfx = R"G28({"id": 208931, "publicSlug": "6b2NXLURPr", "title": "Oven, Grill, Door Open 01", "length": 1.0, "added": "2024-06-03T10:00:00Z", "genres": [{"tag": "appliance"}], "metadataTags": [], "isExplicit": false, "cover": "https://cdn.example.com/epidemic/sfx-cover.jpg", "stems": {"full": {"s3TrackId": 444, "stemType": "full", "lqMp3Url": "https://cdn.example.com/epidemic/sfx.mp3"}}})G28";

// ---- medaltv ----
static const char* kMedalClip = R"G28({"contentTitle": "Mornu's clutch", "contentDescription": "A clutch.", "created": 1651628243000, "videoLengthSeconds": 13, "views": 12345, "likes": 678, "comments": 9, "poster": {"displayName": "Aciel", "userId": "19335460"}, "tags": ["headshot", "valorant"], "thumbnailUrl": "https://cdn.example.com/medal/thumb.jpg", "contentUrlHls": "https://cdn.example.com/medal/master.m3u8", "contentUrl": "https://cdn.example.com/medal/source.mp4"})G28";
static const char* kMedalPrivate = R"G28({"contentTitle": "Private clip", "contentDescription": "", "created": 1605580939000, "videoLengthSeconds": 9, "views": 10, "likes": 1, "comments": 0, "poster": {"displayName": "zahl", "userId": "5156321"}, "tags": [], "thumbnailUrl": "https://cdn.example.com/medal/private.png", "contentUrl": "https://cdn.example.com/video/privacy-protected-guest/clip.mp4"})G28";

// ---- skeb ----
static const char* kSkebWork = R"G28({"nsfw": true, "source_body": "<p>Hello <b>world</b></p>", "body": "fallback body", "genre": "video", "tag_list": ["tag1", "tag2"], "creator": {"name": "Creator Name"}, "previews": [{"id": 466853, "url": "https://cdn.example.com/skeb/movie.mp4", "poster_url": "https://cdn.example.com/skeb/poster.jpg", "vtt_url": "https://cdn.example.com/skeb/subs.vtt", "information": {"extension": "mp4", "duration": 313, "frame_rate": 30, "height": 720, "width": 1280}}, {"id": 466854, "url": "https://cdn.example.com/skeb/image.png", "poster_url": "https://cdn.example.com/skeb/poster2.jpg", "information": {"extension": "png", "duration": 0}}, {"id": 466855, "url": "https://cdn.example.com/skeb/voice.mp3", "poster_url": "https://cdn.example.com/skeb/poster3.jpg", "information": {"extension": "mp3", "duration": 98}}, {"id": 466856, "url": null, "information": {"extension": "mp4", "duration": 5}}]})G28";
static const char* kSkebWork2 = R"G28({"nsfw": false, "body": "Plain body text", "creator": {"name": "Musician"}, "previews": [{"id": 5566495, "url": "https://cdn.example.com/skeb/song.wav", "poster_url": "https://cdn.example.com/skeb/song.jpg", "information": {"extension": "wav", "duration": 336}}]})G28";

// ---- eporner ----
static const char* kEpornerPage = R"G28(<html><head><title>Ignored Title - EPORNER</title><meta property="og:title" content="OG Video Title"><meta name="duration" content="00:30:38"><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "thumbnailUrl": "https://cdn.example.com/eporner/thumb.jpg", "uploadDate": "2009-01-21T10:00:00Z", "duration": "PT1838S"}</script></head><body><script>var cfg = {hash: "0123456789abcdeffedcba9876543210"};</script><a class="download-av1" href="#">AV1</a><span id="cinemaviews1">1,234,567</span></body></html>)G28";
static const char* kEpornerVideo = R"G28({"available": true, "sources": {"mp4": {"720p60fps": {"src": "https://cdn.example.com/eporner/720.mp4"}, "360p": {"src": "https://cdn.example.com/eporner/360.mp4"}, "bad": {"src": "ftp://cdn.example.com/eporner/bad.mp4"}, "broken": "not-a-dict"}, "hls": {"auto": {"src": "https://cdn.example.com/eporner/master.m3u8"}}, "other": "not-a-dict"}})G28";
static const char* kEpornerPage2 = R"G28(<html><head><title>Embed Title - EPORNER</title></head><body><script>hash = 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa';</script></body></html>)G28";
static const char* kEpornerVideo2 = R"G28({"available": true, "sources": {"mp4": {"480p": {"src": "https://cdn.example.com/eporner/embed.mp4"}}}})G28";
static const char* kEpornerUnavailable = R"G28({"available": false, "message": "This video is unavailable."})G28";

// ---- rudovideo ----
static const char* kRudoVodPage = R"G28(<html><head><meta property="og:title" content="OG Rudo Title"><meta property="og:image" content="https://cdn.example.com/rudo/og.jpg"></head><body><script>var streamURL = "https://cdn.example.com/rudo/master.m3u8?old=1";var titleVideo = "Rudo VOD Title";var videoAuthor = "La Tercera";var posterIMG = "https://cdn.example.com/rudo/poster.jpg";</script><script>var _$_abc123 = ["https://cdn.example.com/rudo/token", "extra"];</script></body></html>)G28";
static const char* kRudoToken = R"G28({"data": {"authToken": "tok123"}})G28";
static const char* kRudoLivePage = R"G28(<html><head><meta property="og:title" content="Live OG Title"><meta property="og:image" content="https://cdn.example.com/rudo/live.jpg"></head><body><script>var streamURL = "https://cdn.example.com/rudo/live-master.m3u8";</script></body></html>)G28";
static const char* kRudoPodcastPage = R"G28(<html><head></head><body><source src="https://cdn.example.com/rudo/episode.mp3" type="audio/mpeg"><script>var titleVideo = "Podcast Title";var videoAuthor = "Podcast Author";var posterIMG = "https://cdn.example.com/rudo/podcast.jpg";</script></body></html>)G28";
static const char* kRudoYoutubePage = R"G28(<html><body><script>var player = {file: "https://www.youtube.com/watch?v=abc123xyz"};</script></body></html>)G28";
static const char* kRudoGeoPage = R"G28(<html><body>Streaming is not available in your area</body></html>)G28";

// ---- kukululive / lego / ninenow / ninegag ----
static const char* kKukuluLivePage = R"G28(<html><head><meta name="Description" content="Kukulu live description."><meta property="og:image" content="https://cdn.example.com/kukulu/live-thumb.jpg"></head><body><SPAN id="livetitle">Kukulu Live Title</SPAN><script>var timeshift = false;</script></body></html>)G28";
static const char* kKukuluVodPage = R"G28(<html><head><meta name="Description" content="Kukulu VOD description."><meta property="og:image" content="https://cdn.example.com/kukulu/vod-thumb.jpg"></head><body><SPAN id="livetitle">Kukulu VOD Title</SPAN><script>var timeshift = true;</script></body></html>)G28";
static const char* kKukuluSinglePage = R"G28(<html><head><meta name="Description" content="Kukulu single description."><meta property="og:image" content="https://cdn.example.com/kukulu/single-thumb.jpg"></head><body><SPAN id="livetitle">Kukulu Single Title</SPAN><script>var timeshift = true;</script></body></html>)G28";
static const char* kKukuluExpiredPage = R"G28(<html><body><div>タイムシフトが見つかりませんでした。</div></body></html>)G28";
static const char* kKukuluQHighHevc = R"G28(vcodec=HEVC&now_quality=high&hlsaddr=https%3A%2F%2Fcdn.example.com%2Fkukulu%2Fhigh.m3u8&hlsaddr_audioonly=https%3A%2F%2Fcdn.example.com%2Fkukulu%2Fhigh-audio.m3u8)G28";
static const char* kKukuluQHighH264 = R"G28(vcodec=h264&now_quality=h264&hlsaddr=https%3A%2F%2Fcdn.example.com%2Fkukulu%2Fh264.m3u8)G28";
static const char* kKukuluQLow = R"G28(vcodec=h264&now_quality=low&hlsaddr=https%3A%2F%2Fcdn.example.com%2Fkukulu%2Flow.m3u8&hlsaddr_audioonly=https%3A%2F%2Fcdn.example.com%2Fkukulu%2Flow-audio.m3u8)G28";
static const char* kKukuluPlayerMulti = R"G28(<html><body><script>var fplayer_source = [{file: '/vod/part1.m3u8', time_start: 1702689148}, {time_start: 1702690000}, {file: 'https://cdn.example.com/kukulu/part2.m3u8', time_start: 1702692748}];</script></body></html>)G28";
static const char* kKukuluPlayerSingle = R"G28(<html><body><script>var fplayer_source = [{file: '/vod/only.m3u8', time_start: 1704603118}];</script></body></html>)G28";
static const char* kLegoF4m = R"G28(<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <baseURL>https://cdn.example.com/lego/</baseURL>
  <mimeType>video/mp4</mimeType>
  <media bitrate="800" width="640" height="360" url="low.mp4"/>
  <media bitrate="2500" width="1280" height="720" url="high.mp4"/>
</manifest>)G28";
static const char* kLegoItemNl = R"G28({"Video": {"Id": "aa24f27c-7d52-42bc-8610-2ebdc0f24cba_nl-NL", "Title": "De kleine puppy", "Description": "Lego description.", "GeneratedCoverImage": "https://cdn.example.com/lego/cover.jpg", "GeneratedThumbnail": "https://cdn.example.com/lego/thumb.jpg", "Length": 123, "AgeFrom": 1, "SeasonTitle": "Season Title", "Season": 2, "Episode": 3, "SubFileId": "11111111-2222-3333-4444-555555555555", "NetstoragePath": "path/to", "InvariantId": "inv123", "VideoFileId": "file456", "VideoVersion": "v2"}, "VideoFormats": [{"Format": "M3U8", "Url": "https://cdn.example.com/lego/master.m3u8"}, {"Format": "F4M", "Url": "https://cdn.example.com/lego/manifest.f4m"}, {"Format": "MP4", "Quality": "Highest", "Url": "https://cdn.example.com/lego/highest.mp4"}, {"Format": "MP4", "Quality": "Low", "Url": "https://cdn.example.com/lego/low.mp4"}, {"Format": "MP4", "Quality": "Lowest"}]})G28";
static const char* kLegoItemEn = R"G28({"Video": {"Id": "55492d82-3b1b-4d5e-9857-87fa8c2973b1_en-US", "Title": "Blocumentary Kawaguchi", "Description": "Blocumentary description.", "GeneratedCoverImage": null, "GeneratedThumbnail": "https://cdn.example.com/lego/en-thumb.jpg", "Length": "90", "AgeFrom": 5, "SeasonTitle": null, "Season": 0, "Episode": null, "SubFileId": "00000000-0000-0000-0000-000000000000"}, "VideoFormats": [{"Format": "MP4", "Quality": "Medium", "Url": "https://cdn.example.com/lego/medium.mp4"}, {"Format": "MP4", "Quality": "Ultra", "Url": "https://cdn.example.com/lego/ultra.mp4"}]})G28";
static const char* kNineNowClipPage = R"G28(<html><body><script>self.__next_f.push([1, "a:{\"payload\": {\"clip\": {\"name\": \"Clip Title\", \"description\": \"Clip description.\", \"tags\": [{\"name\": \"flights\"}, {\"name\": \"Karl\"}], \"availability\": \"2025-03-20T10:00:03Z\", \"image\": {\"sizes\": {\"1920\": \"https://cdn.example.com/9now/1920x0/clip.jpg\", \"640\": \"https://cdn.example.com/9now/640x0/clip.jpg\"}}, \"video\": {\"id\": 6370295582112, \"brightcoveId\": \"6370295582112\", \"duration\": 197376, \"drm\": false}}, \"tvSeries\": {\"name\": \"TODAY\"}, \"season\": {\"seasonNumber\": 2025}}}\n"])</script></body></html>)G28";
static const char* kNineNowEpisodePage = R"G28(<html><body><script>self.__next_f.push([1, "a:{\"payload\": {\"episode\": {\"name\": \"Episode 3\", \"description\": \"Episode description.\", \"tags\": [{\"name\": \"episode\"}], \"availability\": \"2021-04-21T10:00:00Z\", \"image\": {\"sizes\": {\"1920\": \"https://cdn.example.com/9now/1920x0/ep.jpg\"}}, \"video\": {\"referenceId\": \"ep-ref-123\", \"duration\": 3574085}, \"episodeNumber\": 3, \"airDate\": \"2021-04-21T10:00:00Z\"}, \"tvSeries\": {\"name\": \"Lego Masters\"}, \"season\": {\"seasonNumber\": 3}}}\n"])</script></body></html>)G28";
static const char* kNineNowDrmPage = R"G28(<html><body><script>self.__next_f.push([1, "a:{\"payload\": {\"episode\": {\"name\": \"DRM Episode\", \"video\": {\"brightcoveId\": \"6308830406112\", \"drm\": true}}}}\n"])</script></body></html>)G28";
static const char* kNineNowNoIdPage = R"G28(<html><body><script>self.__next_f.push([1, "a:{\"payload\": {\"clip\": {\"name\": \"No ID Clip\", \"video\": {\"duration\": 1000}}}}\n"])</script></body></html>)G28";
static const char* kNineGagPost = R"G28({"data": {"post": {"type": "Animated", "title": "Capybara &amp; Friends", "creationTs": 1573237208, "upVoteCount": 1234, "downVoteCount": 56, "commentsCount": 78, "nsfw": 1, "postSection": {"name": "Awesome"}, "tags": [{"key": "capybara"}, {"key": "cute"}, {}], "creator": {"fullName": "Peter Klaus", "username": "peterklaus12", "profileUrl": "https://9gag.com/u/peterklaus12"}, "images": {"image460": {"url": "https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460s.jpg", "webpUrl": "https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460s.webp", "width": 460, "height": 258}, "image460sv": {"url": "https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460sv.webm", "vp9Url": "https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460svvp9.webm", "h265Url": "https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460svh265.mp4", "width": 460, "height": 258, "duration": 44, "hasAudio": 0}, "image700": {"url": "https://img-9gag-fun.9cache.com/photo/ae5Ag7B_700b.jpg", "width": 700, "height": 394}}}}})G28";
static const char* kNineGagPostPlain = R"G28({"data": {"post": {"type": "Animated", "title": "Plain Post", "creationTs": 1659803411, "nsfw": 0, "images": {"image460sv": {"url": "https://img-9gag-fun.9cache.com/photo/ajgp66G_460sv.mp4", "width": 460, "height": 460, "duration": 26, "hasAudio": 1}}}}})G28";
static const char* kNineGagPostPhoto = R"G28({"data": {"post": {"type": "Photo", "title": "Photo Post", "images": {}}}})G28";

static const char* kCbApiOk = R"G28({"url": "https://cdn.example.com/cb/api/master.m3u8", "room_status": "public"})G28";
static const char* kCbApiOffline = R"G28({"room_status": "offline"})G28";
static const char* kCbApiUnknown = R"G28({"room_status": "weird"})G28";
static const char* kCbApiPublic = R"G28({"room_status": "public"})G28";
static const char* kCbPageCarol = R"G28(<html><head><meta name="rating" content="RTA-5042-1996-1400-1577-RTA"></head><body><script>initialRoomDossier = '{"hls_source": "https://cdn.example.com/cb/room_fast.m3u8"}'</script></body></html>)G28";
static const char* kCbPageDave = R"G28(<html><body><span class="desc_span">Room is currently offline</span></body></html>)G28";
static const char* kServusPage = R"G28(<html><head><meta property="og:image" content="https://cdn.example.com/servus/og.jpg"></head><body><script>self.__next_f.push([1, "a:{\"featuredCollectionCards\": [{\"id\": \"AA-TEST123\", \"title\": \"Next Title\", \"duration\": 2823000, \"long_description\": \"<p>Next <b>desc</b></p>\", \"product\": {\"title\": \"Product Title\", \"long_description\": \"Product desc\", \"duration\": 2824000}}, {\"id\": \"AA-OTHER999\", \"title\": \"Other Title\"}]}\n"])</script></body></html>)G28";
static const char* kServusPagePlain = R"G28(<html><head><meta property="og:image" content="https://cdn.example.com/servus/og.jpg"></head><body></body></html>)G28";
static const char* kServusVideoHls = R"G28({"videoUrl": "https://cdn.example.com/servus/master.m3u8", "title": "Servus Title", "description": "Servus desc", "poster": "https://cdn.example.com/servus/poster.jpg", "duration": 2823.5, "currentSunrise": "2022-06-20T10:05:33Z", "label": "Bergwelten", "season": "Season 11", "chapter": "Episode 8 - Klettersteige"})G28";
static const char* kServusVideoMpd = R"G28({"videoUrl": "https://cdn.example.com/servus/manifest.mpd", "title": "Servus MPD Title", "description": "MPD desc", "duration": 60, "currentSunrise": "2022-06-21T10:00:00Z", "label": "Series X"})G28";
static const char* kServusVideoFsk = R"G28({"playabilityErrors": ["FSK_BLOCKED"], "playabilityErrorDetails": {"FSK_BLOCKED": {"minEveningHour": 22, "maxMorningHour": 6, "minAge": 18}}})G28";
static const char* kServusVideoSoon = R"G28({"playabilityErrors": ["NOT_YET_AVAILABLE"], "playabilityErrorDetails": {"NOT_YET_AVAILABLE": {"availableFrom": "2026-01-01T00:00:00Z"}}, "currentSunrise": "2026-01-02T00:00:00Z"})G28";
static const char* kJtbcPage = R"G28(<html><body><div data-vod="VO10721192"></div></body></html>)G28";
static const char* kJtbcPlayback = R"G28({"playTime": "01:02:50", "tracks": [{"label": "ko", "file": "https://cdn.example.com/jtbc/ko.vtt"}, {"label": "ko", "file": "https://cdn.example.com/jtbc/ko2.vtt"}, {"file": "https://cdn.example.com/jtbc/und.vtt"}, {"label": "en"}], "sources": {"HLS": [{"file": "https://cdn.example.com/jtbc/playlist_pd123.m3u8"}, {"file": "not a url"}]}})G28";
static const char* kJtbcPlaybackClip = R"G28({"playTime": "00:46", "tracks": [], "sources": {"HLS": [{"file": "https://cdn.example.com/jtbc/clip/playlist.m3u8"}]}})G28";
static const char* kJtbcMetadata = R"G28({"vodDetail": {"vodTitleView": "JTBC Title", "programTitle": "JTBC Series", "watchAge": 15, "broadcastDate": "2023.10.08", "episodeContents": "JTBC description", "imgFileUrl": "https://cdn.example.com/jtbc/thumb.jpg"}})G28";
static const char* kJtbcProgramList = R"G28({"programReplayVodList": [{"episodeId": "ep111"}, {"episodeId": "ep222"}, {"other": 1}]})G28";
static const char* kSubstackVideoPage = R"G28(<html><body><script>window._preloads = JSON.parse("{\"domainInfo\": {\"customDomain\": \"www.example.com\"}, \"post\": {\"id\": 47660949, \"type\": \"video\", \"title\": \"Substack Video\", \"description\": \"Video desc\", \"cover_image\": \"https://cdn.example.com/sub/cover.jpg\", \"publication_id\": 33628, \"videoUpload\": {\"id\": \"vid123\"}}, \"pub\": {\"name\": \"Maybe Baby\"}}")</script></body></html>)G28";
static const char* kSubstackPodcastPage = R"G28(<html><body><script>window._preloads = JSON.parse("{\"post\": {\"id\": 51045592, \"type\": \"podcast\", \"title\": \"Substack Podcast\", \"description\": \"Podcast desc\", \"cover_image\": \"https://cdn.example.com/sub/pod.jpg\", \"publication_id\": 33628, \"podcast_url\": \"https://cdn.example.com/sub/ep.mp3\"}, \"pub\": {\"name\": \"Maybe Baby\"}}")</script></body></html>)G28";
static const char* kSubstackPodcastResolvePage = R"G28(<html><body><script>window._preloads = JSON.parse("{\"post\": {\"id\": 141970405, \"type\": \"podcast\", \"title\": \"Resolve Podcast\", \"description\": \"Resolve desc\", \"cover_image\": \"https://cdn.example.com/sub/resolve.jpg\", \"publication_id\": 61579, \"podcast_url\": \"https://cdn.example.com/sub/download\"}, \"pub\": {\"name\": \"Persuasion\"}}")</script></body></html>)G28";
static const char* kSubstackTextPage = R"G28(<html><body><script>window._preloads = JSON.parse("{\"post\": {\"id\": 999, \"type\": \"text\", \"title\": \"Text Post\", \"publication_id\": 1}, \"pub\": {\"name\": \"Text Pub\"}}")</script></body></html>)G28";
static const char* kLocoPageLive = R"G28(<html><head><meta property="og:image" content="https://cdn.example.com/servus/og.jpg"></head><body><script>self.__next_f.push([1, "a:{\"ssrData\": {\"liveStreamData\": {\"uid\": \"streamuid1\", \"conf\": {\"hls\": \"https://cdn.example.com/loco/live/master.m3u8\"}, \"title\": \"Loco Live\", \"game_name\": \"Tibia\", \"user_uid\": \"RLUVE3S9JU\", \"alias\": \"teuzinfps\", \"description\": \"bom e novo\", \"viewersCurrent\": 42, \"total_views\": 1000, \"thumbnail_url_small\": \"https://cdn.example.com/loco/thumb.jpg\", \"likes\": 7, \"tags\": [\"MMORPG\", \"Gameplay\"], \"started_at\": 1740612872000, \"updated_at\": 1750948439000, \"comments_count\": 3, \"followers_count\": 500, \"duration\": 3600}}}\n"])</script></body></html>)G28";
static const char* kLocoPageVod = R"G28(<html><head><meta property="og:image" content="https://cdn.example.com/servus/og.jpg"></head><body><script>self.__next_f.push([1, "a:{\"ssrData\": {\"liveStreamData\": {\"uid\": \"streamuid2\", \"conf\": {\"hls\": \"https://cdn.example.com/loco/vod/master.m3u8\"}, \"title\": \"Loco VOD\", \"game_name\": \"GTA 5\", \"user_uid\": \"2MDO7Z1DPM\", \"alias\": \"paulinholokobr\", \"description\": \"live on na loco\", \"viewersCurrent\": 0, \"total_views\": 2000, \"thumbnail_url_small\": \"https://cdn.example.com/loco/vod.jpg\", \"likes\": 9, \"tags\": [\"Gameplay\"], \"started_at\": 1740612872000, \"updated_at\": 1750948439000, \"comments_count\": 4, \"followers_count\": 600, \"duration\": 14491}}}\n"])</script></body></html>)G28";
static const char* kLocoToken = R"G28({"access_token": "eyJhbGciOiJIUzI1NiJ9.eyJleHAiOjk5OTk5OTk5OTl9.signature"})G28";

// ---- murrtube ----
static const char* kMurrtubeHome = R"G28(<html><body><form><input type="hidden" name="authenticity_token" value="tok123"><input type="submit" name="commit" value="Enter"></form></body></html>)G28";
static const char* kMurrtubePage = R"G28(<html><head><meta property="og:title" content="Test Title - Murrtube"><meta property="og:description" content="Test description."><meta property="og:image" content="https://cdn.example.com/murr/thumb.jpg?sig=abc"></head><body><video id="video" data-url="https://cdn.example.com/murr/abc123def456/index.m3u8?token=xyz"></video><span class="pl-1 is-size-6 has-text-lighter">Uploader Name</span><div>1,234 <span>Views</span></div><div>56 <span>Likes</span></div><div>7 <span>Comments</span></div></body></html>)G28";
static const char* kMurrtubeUser = R"G28({"data": {"user": {"id": "user123", "__typename": "User"}}})G28";
static const char* kMurrtubeMedia = R"G28({"data": {"media": [{"id": "AAAA1111", "__typename": "Video"}, {"id": "BBBB2222", "__typename": "Video"}, {"id": "CCCC3333", "__typename": "Video"}]}})G28";

// ---- onsen ----
static const char* kOnsenPrograms = R"G28({"directory_name": "testprog", "performers": [{"name": "Performer A"}, {"name": "Performer B"}], "program_info": {"title": "<b>Test Series</b>", "description": "<p>Series description.</p>", "hashtag_list": ["tag1", "tag2"]}, "contents": [{"id": 10462, "title": "<i>Episode 1</i>", "media_type": "sound", "poster_image_url": "https://cdn.example.com/onsen/poster.jpg?x=1", "streaming_url": "https://cdn.example.com/onsen/testprog220627.m3u8", "guests": [{"name": "Guest A"}]}, {"id": 10463, "title": "Episode 2", "media_type": "movie", "poster_image_url": "https://cdn.example.com/onsen/poster2.jpg", "streaming_url": null, "guests": []}]})G28";

// ---- sbs ----
static const char* kSbsSmil = R"G28(<smil><head><meta base="https://cdn.example.com/sbs/"/></head><body><switch><video src="720.mp4" system-bitrate="2500000" width="1280" height="720"/><video src="360.mp4" system-bitrate="800000" width="640" height="360"/></switch><textstream src="en.vtt" systemLanguage="en" type="text/vtt"/><textstream src="en_fe.vtt" systemLanguage="en" type="text/vtt"/></body></smil>)G28";
static const char* kSbsSmilEmpty = R"G28(<smil><head/><body/></smil>)G28";
static const char* kSbsStream = R"G28({"video_object": {"name": "SBS Title", "description": "SBS description.", "taxonomy": {"channel": {"name": "SBS Channel"}, "genre": {"name": "Drama"}, "subgenre": {"name": "Crime"}}, "seriesTitle": "Fallback Series", "seriesID": "fallback-id", "seasonNumber": 2, "epName": "Episode Name", "episodeNumber": 3, "datePublished": "2024-01-02T03:04:05Z", "releaseYear": 2024, "duration": "5:08", "liveStream": false, "classificationID": "ma15+", "genres": ["Drama", "Crime"], "consumerAdviceTexts": ["Violence"], "thumbnails": [{"name": "thumb1", "contentUrl": "https://cdn.example.com/sbs/thumb.jpg", "width": 640, "height": 360}, {"name": "bad", "contentUrl": "not a url", "width": 10, "height": 10}]}})G28";
static const char* kSbsCatalogue = R"G28({"title": "Catalogue Title", "partOfSeries": {"name": "Series Name", "uuid": "series-uuid"}, "sbsSubCertification": {"consumerAdvice": ["Language"]}})G28";

// ---- picarto ----
static const char* kPicartoLive = R"G28({"data": {"channel": {"adult": true, "id": 12345, "online": 1, "stream_name": "setz_stream", "title": "  Live Title  "}, "getLoadBalancerUrl": {"url": "http://lb.example.com"}}})G28";
static const char* kPicartoOffline = R"G28({"data": {"channel": {"adult": false, "id": 999, "online": 0, "stream_name": "off_stream", "title": "Offline"}, "getLoadBalancerUrl": {"url": "http://lb.example.com"}}})G28";
static const char* kPicartoCdn = R"G28({"source": [{"url": "https://cdn.example.com/picarto/master.m3u8", "type": "html5/application/vnd.apple.mpegurl"}, {"url": "https://cdn.example.com/picarto/direct.mp4", "type": "html5/video/mp4"}, {"url": "", "type": "html5/video/mp4"}, {"url": "https://cdn.example.com/picarto/other.bin", "type": "other"}]})G28";
static const char* kPicartoVod = R"G28({"data": {"video": {"id": 771008, "title": "  Vod Title ", "adult": true, "file_name": "vodfile", "video_recording_image_url": "https://images.example.com/picarto/thumb.jpg", "channel": {"name": "ArtofZod"}}}})G28";

// ---- qdance ----
static const char* kQdanceVod = R"G28({"title": " QDance Title ", "description": " QDance description. ", "slug": "qdance-title", "thumbnail": "https://cdn.example.com/qdance/thumb.jpg", "durationInSeconds": 1829, "subscription": {"level": 20}, "type": "vod", "acts": ["Act A", "Act B"], "event": {"title": " Defqon.1 ", "id": 31840378}, "eventEdition": {"title": " Festival 2022 ", "id": "31840632"}, "pubnub": {"channelName": "qdancenetwork.video_146542138"}})G28";
static const char* kQdanceLive = R"G28({"title": "QDance Live", "description": "Live description.", "slug": "qdance-live", "thumbnail": "https://cdn.example.com/qdance/live.jpg", "durationInSeconds": 0, "subscription": {"level": 15}, "type": "live", "acts": ["Live Act"], "event": {"title": "Defqon.1", "id": 31840378}, "eventEdition": {"title": "Festival 2023", "id": "141735599"}, "pubnub": {"channelName": "qdancenetwork.video_149170353"}})G28";
static const char* kQdanceLocked = R"G28({"title": "QDance Locked", "description": "Locked description.", "slug": "qdance-locked", "thumbnail": "https://cdn.example.com/qdance/locked.jpg", "durationInSeconds": 60, "subscription": {"level": 0}, "type": "vod", "acts": [], "event": {"title": "Defqon.1", "id": 1}, "eventEdition": {"title": "Festival", "id": "2"}, "pubnub": {"channelName": "qdancenetwork.video_111"}})G28";
static const char* kQdanceStream = R"G28({"data": {"url": "https://cdn.example.com/qdance/master.m3u8"}})G28";
static const char* kQdanceStreamLive = R"G28({"data": {"url": "https://cdn.example.com/qdance/live-master.m3u8"}})G28";
static const char* kQdanceUnauthorized = R"G28({"error": {"code": "unauthorized"}})G28";
static std::string qdance_page(const char* data) {
    return std::string("<html><body><script>window.__NUXT__=(function(a){return {\"data\":[{\"data\":") +
           data + "}]};}(0))</script></body></html>";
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
        // epidemicsound
        if (starts_with(url, "https://www.epidemicsound.com/json/track/kosmos-id/2f02f54b-9faa-4daf-abac-1cfe9e9cef69"))
            return FetchResult{kEpidemicSfx, url};
        if (starts_with(url, "https://www.epidemicsound.com/json/track/mj8GTTwsZd"))
            return FetchResult{kEpidemicTrack, url};
        // medaltv
        if (starts_with(url, "https://medal.tv/api/content/jTBFnLKdLy15K/socialVideoUrl"))
            return FetchResult{"", "https://cdn.example.com/medal/social.mp4"};
        if (starts_with(url, "https://medal.tv/api/content/jTBFnLKdLy15K"))
            return FetchResult{kMedalClip, url};
        if (starts_with(url, "https://medal.tv/api/content/2um24TWdty0NA/socialVideoUrl"))
            return FetchResult{"", "https://cdn.example.com/medal/social-private.mp4"};
        if (starts_with(url, "https://medal.tv/api/content/2um24TWdty0NA"))
            return FetchResult{kMedalPrivate, url};
        if (starts_with(url, "https://cdn.example.com/medal/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        // skeb
        if (starts_with(url, "https://skeb.jp/api/users/riiru_wm/works/10"))
            return FetchResult{kSkebWork, url};
        if (starts_with(url, "https://skeb.jp/api/users/Yossshy_Music/works/13"))
            return FetchResult{kSkebWork2, url};
        // eporner
        if (starts_with(url, "http://www.eporner.com/hd-porn/95008/"))
            return FetchResult{kEpornerPage,
                               "https://www.eporner.com/hd-porn/qlDUmNsj6VS/Infamous-Tiffany-Teen-Strip-Tease-Video/"};
        if (starts_with(url, "http://www.eporner.com/xhr/video/qlDUmNsj6VS"))
            return FetchResult{kEpornerVideo, url};
        if (starts_with(url, "http://www.eporner.com/embed/3YRUtzMcWn0"))
            return FetchResult{kEpornerPage2, url};
        if (starts_with(url, "http://www.eporner.com/xhr/video/3YRUtzMcWn0"))
            return FetchResult{kEpornerVideo2, url};
        if (starts_with(url, "https://www.eporner.com/video-FJsA19J3H/one-of-the-greats"))
            return FetchResult{kEpornerPage2,
                               "https://www.eporner.com/video-FJsA19J3H/one-of-the-greats/"};
        if (starts_with(url, "http://www.eporner.com/xhr/video/FJsA19J3H"))
            return FetchResult{kEpornerUnavailable, url};
        if (starts_with(url, "https://cdn.example.com/eporner/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        // rudovideo
        if (starts_with(url, "https://rudo.video/vod/bN5AaJ"))
            return FetchResult{kRudoVodPage, url};
        if (starts_with(url, "https://cdn.example.com/rudo/token"))
            return FetchResult{kRudoToken, url};
        if (starts_with(url, "https://cdn.example.com/rudo/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://rudo.video/live/bbtv"))
            return FetchResult{kRudoLivePage, url};
        if (starts_with(url, "https://cdn.example.com/rudo/live-master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://rudo.video/podcast/b42ZUznHX0"))
            return FetchResult{kRudoPodcastPage, url};
        if (starts_with(url, "https://rudo.video/vod/ytcase1"))
            return FetchResult{kRudoYoutubePage, url};
        if (starts_with(url, "https://rudo.video/live/c13"))
            return FetchResult{kRudoGeoPage, url};
        // kukululive
        if (starts_with(url, "https://live.erinn.biz/live.php?h111111111"))
            return FetchResult{kKukuluLivePage, url};
        if (starts_with(url, "https://live.erinn.biz/live.php?h222222222"))
            return FetchResult{kKukuluVodPage, url};
        if (starts_with(url, "https://live.erinn.biz/live.php?h333333333"))
            return FetchResult{kKukuluSinglePage, url};
        if (starts_with(url, "https://live.erinn.biz/live.php?h444444444"))
            return FetchResult{kKukuluExpiredPage, url};
        if (starts_with(url, "https://live.erinn.biz/live.player.fplayer.php")) {
            if (contains(url, "force_h264=1")) return FetchResult{kKukuluQHighH264, url};
            if (contains(url, "action=getZliveByAjax"))
                return FetchResult{kKukuluQHighHevc, url};
            if (contains(url, "action=getForceLowliveByAjax"))
                return FetchResult{kKukuluQLow, url};
        }
        if (starts_with(url, "https://live.erinn.biz/live.timeshift.fplayer.php")) {
            if (contains(url, "hash=222222222")) return FetchResult{kKukuluPlayerMulti, url};
            if (contains(url, "hash=333333333")) return FetchResult{kKukuluPlayerSingle, url};
        }
        // lego (the geo case has no fixture: the fetcher carries no HTTP
        // status, so Python's 451 -> GeoRestrictedError cannot be told
        // apart from a generic download failure)
        if (starts_with(url, "https://services.slingshot.lego.com/mediaplayer/v2")) {
            if (contains(url, "aa24f27c-7d52-42bc-8610-2ebdc0f24cba"))
                return FetchResult{kLegoItemNl, url};
            if (contains(url, "55492d82-3b1b-4d5e-9857-87fa8c2973b1"))
                return FetchResult{kLegoItemEn, url};
        }
        if (starts_with(url, "https://cdn.example.com/lego/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/lego/manifest.f4m"))
            return FetchResult{kLegoF4m, url};
        // ninenow
        if (starts_with(url, "https://www.9now.com.au/today/season-2025/clip-abc123"))
            return FetchResult{kNineNowClipPage, url};
        if (starts_with(url, "https://www.9now.com.au/lego-masters/season-3/episode-3"))
            return FetchResult{kNineNowEpisodePage, url};
        if (starts_with(url, "https://www.9now.com.au/drm-show/season-1/episode-1"))
            return FetchResult{kNineNowDrmPage, url};
        if (starts_with(url, "https://www.9now.com.au/noid-show/season-1/clip-xyz789"))
            return FetchResult{kNineNowNoIdPage, url};
        // ninegag
        if (starts_with(url, "https://9gag.com/v1/post")) {
            if (contains(url, "id=ae5Ag7B")) return FetchResult{kNineGagPost, url};
            if (contains(url, "id=ajgp66G")) return FetchResult{kNineGagPostPlain, url};
            if (contains(url, "id=photo123")) return FetchResult{kNineGagPostPhoto, url};
        }
        // chaturbate (room slug is in the POST body, req.data)
        if (starts_with(url, "https://chaturbate.com/get_edge_hls_url_ajax/")) {
            std::string body = req.data.value_or("");
            if (contains(body, "room_slug=alice"))
                return FetchResult{kCbApiOk, url};
            if (contains(body, "room_slug=bob"))
                return FetchResult{kCbApiOffline, url};
            if (contains(body, "room_slug=erin"))
                return FetchResult{kCbApiPublic, url};
            return FetchResult{kCbApiUnknown, url};
        }
        if (starts_with(url, "https://chaturbate.com/carol/"))
            return FetchResult{kCbPageCarol, url};
        if (starts_with(url, "https://chaturbate.com/dave/"))
            return FetchResult{kCbPageDave, url};
        if (starts_with(url, "https://cdn.example.com/cb/"))
            return FetchResult{kM3u8Master, url};
        // servus
        if (starts_with(url, "https://www.servustv.com/natur/v/aa-test123/"))
            return FetchResult{kServusPage, url};
        if (starts_with(url, "https://www.servustv.com/"))
            return FetchResult{kServusPagePlain, url};
        if (starts_with(url, "https://api-player.redbull.com/tv")) {
            if (contains(url, "videoId=AA-TEST123"))
                return FetchResult{kServusVideoHls, url};
            if (contains(url, "videoId=AA-MPD123"))
                return FetchResult{kServusVideoMpd, url};
            if (contains(url, "videoId=AA-FSK123"))
                return FetchResult{kServusVideoFsk, url};
            if (contains(url, "videoId=AA-SOON123"))
                return FetchResult{kServusVideoSoon, url};
        }
        if (starts_with(url, "https://cdn.example.com/servus/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/servus/manifest.mpd"))
            return FetchResult{kMpd, url};
        // jtbc
        if (starts_with(url, "https://tv.jtbc.co.kr/replay/pr10011629/pm10067930/ep20216321/view"))
            return FetchResult{kJtbcPage, url};
        if (starts_with(url, "https://api.jtbc.co.kr/vod/VO10721192"))
            return FetchResult{kJtbcPlayback, url};
        if (starts_with(url, "https://api.jtbc.co.kr/vod/VO10721270"))
            return FetchResult{kJtbcPlaybackClip, url};
        if (starts_with(url, "https://now-api.jtbc.co.kr/v1/vod/detail")) {
            if (contains(url, "vodFileId=VO10721270"))
                return std::nullopt;
            return FetchResult{kJtbcMetadata, url};
        }
        if (starts_with(url, "https://now-api.jtbc.co.kr/v1/vodClip/programHome/programReplayVodList"))
            return FetchResult{kJtbcProgramList, url};
        if (starts_with(url, "https://cdn.example.com/jtbc/"))
            return FetchResult{kM3u8Master, url};
        // substack
        if (starts_with(url, "https://haleynahman.substack.com/p/i-made-a-vlog"))
            return FetchResult{kSubstackVideoPage, url};
        if (starts_with(url, "https://haleynahman.substack.com/p/podcast-ep"))
            return FetchResult{kSubstackPodcastPage, url};
        if (starts_with(url, "https://persuasion1.substack.com/p/summers"))
            return FetchResult{kSubstackPodcastResolvePage, url};
        if (starts_with(url, "https://textpub.substack.com/p/text-post"))
            return FetchResult{kSubstackTextPage, url};
        if (starts_with(url, "https://www.example.com/api/v1/video/upload/vid123/src"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/sub/download"))
            return FetchResult{"", "https://cdn.example.com/sub/episode.mp3?token=x"};
        // loco
        if (starts_with(url, "https://loco.com/streamers/teuzinfps"))
            return FetchResult{kLocoPageLive, url};
        if (starts_with(url, "https://loco.com/stream/c64916eb-10fb-46a9-9a19-8c4b7ed064e7"))
            return FetchResult{kLocoPageVod, url};
        if (starts_with(url, "https://api.getloconow.com/v3/user/device_profile/"))
            return FetchResult{kLocoToken, url};
        if (starts_with(url, "https://drm.loco.com/v1/streams/playback/"))
            return FetchResult{"{}", url};
        if (starts_with(url, "https://cdn.example.com/loco/"))
            return FetchResult{kM3u8Master, url};
        // murrtube
        if (starts_with(url, "https://murrtube.net/videos/test-title-148b6f2a-fdcc-4902-affe-9c0f41aaaca0"))
            return FetchResult{kMurrtubePage, url};
        if (starts_with(url, "https://murrtube.net/v/0J2Q"))
            return FetchResult{kMurrtubePage, url};
        if (starts_with(url, "https://murrtube.net/accept_age_check"))
            return FetchResult{"<html></html>", url};
        if (starts_with(url, "https://murrtube.net/graphql"))
            return FetchResult{(req.data && contains(*req.data, "Media")) ? kMurrtubeMedia : kMurrtubeUser, url};
        if (url == "https://murrtube.net")
            return FetchResult{kMurrtubeHome, url};
        if (starts_with(url, "https://cdn.example.com/murr/abc123def456/index.m3u8"))
            return FetchResult{kM3u8Master, url};
        // onsen
        if (starts_with(url, "https://www.onsen.ag/web_api/programs/testprog"))
            return FetchResult{kOnsenPrograms, url};
        if (starts_with(url, "https://www.onsen.ag/web_api/programs/missing"))
            return std::nullopt;  // oracle: HTTP 404 -> 'Invalid URL'
        if (starts_with(url, "https://cdn.example.com/onsen/testprog220627.m3u8"))
            return FetchResult{kM3u8Master, url};
        // sbs
        if (starts_with(url, "https://www.sbs.com.au/api/v3/video_smil")) {
            if (contains(url, "id=999")) return FetchResult{kSbsSmilEmpty, url};
            return FetchResult{kSbsSmil, url};
        }
        if (starts_with(url, "https://www.sbs.com.au/api/v3/video_stream"))
            return FetchResult{kSbsStream, url};
        if (starts_with(url, "https://catalogue.pr.sbsod.com/mpx-media/"))
            return FetchResult{kSbsCatalogue, url};
        if (starts_with(url, "https://sbs-vod-prod-01.akamaized.net/"))
            return FetchResult{"", url};
        // picarto
        if (starts_with(url, "https://ptvintern.picarto.tv/ptvapi")) {
            if (contains(url, "771008")) return FetchResult{kPicartoVod, url};
            if (contains(url, "OfflineChan")) return FetchResult{kPicartoOffline, url};
            return FetchResult{kPicartoLive, url};
        }
        if (starts_with(url, "https://lb.example.com/stream/json_setz_stream.js"))
            return FetchResult{kPicartoCdn, url};
        if (starts_with(url, "https://cdn.example.com/picarto/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://images.example.com/stream/hls/vodfile/index.m3u8"))
            return FetchResult{kM3u8Master, url};
        // qdance
        if (starts_with(url, "https://www.q-dance.com/network/library/146542138"))
            return FetchResult{qdance_page(kQdanceVod), url};
        if (starts_with(url, "https://www.q-dance.com/network/live/149170353"))
            return FetchResult{qdance_page(kQdanceLive), url};
        if (starts_with(url, "https://www.q-dance.com/network/library/111"))
            return FetchResult{qdance_page(kQdanceLocked), url};
        if (starts_with(url, "https://dc9h6qmsoymbq.cloudfront.net/api/content/videos/146542138/url"))
            return FetchResult{kQdanceStream, url};
        if (starts_with(url, "https://dc9h6qmsoymbq.cloudfront.net/api/content/videos/149170353/url"))
            return FetchResult{kQdanceStreamLive, url};
        if (starts_with(url, "https://dc9h6qmsoymbq.cloudfront.net/api/content/videos/111/url"))
            return FetchResult{kQdanceUnauthorized, url};
        if (starts_with(url, "https://cdn.example.com/qdance/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/qdance/live-master.m3u8"))
            return FetchResult{kM3u8Master, url};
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
static std::string subs_url(const Value& info, const char* lang, size_t i = 0) {
    const Value* f = getf(info, "subtitles");
    if (!f || !f->is_object()) return std::string("\x01");
    const Value* arr = f->find(lang);
    if (!arr || !arr->is_array() || i >= arr->as_array().size()) return std::string("\x01");
    return strf(arr->as_array()[i], "url");
}
static std::string subs_str(const Value& info, const char* lang, size_t i, const char* key) {
    const Value* f = getf(info, "subtitles");
    if (!f || !f->is_object()) return std::string("\x01");
    const Value* arr = f->find(lang);
    if (!arr || !arr->is_array() || i >= arr->as_array().size()) return std::string("\x01");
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

    // ---- epidemicsound ----
    {
        auto info = extract_url("https://www.epidemicsound.com/track/mj8GTTwsZd/", ctx);
        CHECK_EQ(strf(info, "id"), "148700");
        CHECK_EQ(strf(info, "display_id"), "mj8GTTwsZd");
        CHECK_EQ(strf(info, "title"), "Noplace");
        CHECK_EQ(strf(info, "alt_title"), "Noplace (old)");
        CHECK_NEAR(numf(info, "duration"), 237, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1694426400, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1700560800, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_EQ(arr_size(info, "categories"), 2);
        CHECK_EQ(arr_str(info, "categories", 0), "drum and bass");
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "liquid drum n bass");
        CHECK_EQ(arr_size(info, "thumbnails"), 3);
        CHECK_EQ(thumb_url(info, 0),
                 "https://cdn.example.com/epidemic/cover.jpg?width=640&height=360");
        CHECK_NEAR(thumb_num(info, 0, "width"), 640, 0.001);
        CHECK_NEAR(thumb_num(info, 0, "height"), 360, 0.001);
        CHECK_EQ(thumb_url(info, 1), "https://cdn.example.com/epidemic/art/300x300.jpg");
        CHECK_NEAR(thumb_num(info, 1, "width"), 300, 0.001);
        CHECK_EQ(thumb_url(info, 2), "https://cdn.example.com/epidemic/art/3000x3000.jpg");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "full");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/epidemic/full.mp3");
        CHECK_EQ(strf(info.find("formats")->as_array()[0], "format_note"), "track ID 111");
        CHECK_EQ(fmt_id(info, 1), "vocals");
        CHECK_NEAR(fmt_num(info, 1, "preference"), -2, 0.001);
    }
    {
        auto info = extract_url(
            "https://www.epidemicsound.com/sound-effects/tracks/2f02f54b-9faa-4daf-abac-1cfe9e9cef69/",
            ctx);
        CHECK_EQ(strf(info, "id"), "208931");
        CHECK_EQ(strf(info, "display_id"), "6b2NXLURPr");
        CHECK_EQ(strf(info, "title"), "Oven, Grill, Door Open 01");
        CHECK_NEAR(numf(info, "duration"), 1, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1717408800, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), -1, 0.001);
        CHECK_EQ(arr_size(info, "tags"), 0);
        CHECK_EQ(arr_size(info, "categories"), 1);
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/epidemic/sfx-cover.jpg");
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_id(info, 0), "full");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/epidemic/sfx.mp3");
    }
    // ---- medaltv ----
    {
        auto info = extract_url("https://medal.tv/games/valorant/clips/jTBFnLKdLy15K", ctx);
        CHECK_EQ(strf(info, "id"), "jTBFnLKdLy15K");
        CHECK_EQ(strf(info, "title"), "Mornu's clutch");
        CHECK_EQ(strf(info, "description"), "A clutch.");
        CHECK_NEAR(numf(info, "timestamp"), 1651628243, 0.001);
        CHECK_NEAR(numf(info, "duration"), 13, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 12345, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 678, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 9, 0.001);
        CHECK_EQ(strf(info, "uploader"), "Aciel");
        CHECK_EQ(strf(info, "uploader_id"), "19335460");
        CHECK_EQ(strf(info, "uploader_url"), "https://medal.tv/users/19335460");
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 1), "valorant");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/medal/thumb.jpg");
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_id(info, 1), "hls-2500");
        CHECK_EQ(fmt_id(info, 2), "http-source");
        CHECK_EQ(fmt_url(info, 2), "https://cdn.example.com/medal/source.mp4");
        CHECK_NEAR(fmt_num(info, 2, "quality"), 1, 0.001);
    }
    {
        // Only a privacy-protected URL: filtered out, social fallback.
        auto info = extract_url("https://medal.tv/games/cod-cold-war/clips/2um24TWdty0NA", ctx);
        CHECK_EQ(strf(info, "id"), "2um24TWdty0NA");
        CHECK_EQ(strf(info, "title"), "Private clip");
        CHECK_EQ(strf(info, "uploader"), "zahl");
        CHECK_EQ(strf(info, "uploader_url"), "https://medal.tv/users/5156321");
        CHECK_NEAR(numf(info, "timestamp"), 1605580939, 0.001);
        CHECK_EQ(arr_size(info, "tags"), 0);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_id(info, 0), "social-video");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/medal/social-private.mp4");
        CHECK_NEAR(fmt_num(info, 0, "quality"), -1, 0.001);
    }
    // ---- skeb ----
    {
        auto info = extract_url("https://skeb.jp/@riiru_wm/works/10", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "10");
        CHECK_EQ(strf(info, "uploader_id"), "riiru_wm");
        CHECK_EQ(strf(info, "uploader"), "Creator Name");
        CHECK_EQ(strf(info, "description"), "Hello world");
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_EQ(arr_size(info, "genres"), 1);
        CHECK_EQ(arr_str(info, "genres", 0), "video");
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "466853");
        CHECK_EQ(entry_str(info, 0, "title"), "10-1");
        CHECK_EQ(entry_str(info, 0, "ext"), "mp4");
        CHECK_EQ(entry_str(info, 0, "url"), "https://cdn.example.com/skeb/movie.mp4");
        CHECK_EQ(entry_str(info, 0, "thumbnail"), "https://cdn.example.com/skeb/poster.jpg");
        CHECK_NEAR(entry_num(info, 0, "duration"), 313, 0.001);
        CHECK_NEAR(entry_num(info, 0, "fps"), 30, 0.001);
        CHECK_NEAR(entry_num(info, 0, "width"), 1280, 0.001);
        CHECK_NEAR(entry_num(info, 0, "height"), 720, 0.001);
        CHECK_EQ(subs_url(info.find("entries")->as_array()[0], "ja"),
                 "https://cdn.example.com/skeb/subs.vtt");
        // png preview skipped but still consumes index 2.
        CHECK_EQ(entry_str(info, 1, "id"), "466855");
        CHECK_EQ(entry_str(info, 1, "title"), "10-3");
        CHECK_EQ(entry_str(info, 1, "ext"), "mp3");
        CHECK_EQ(entry_str(info, 1, "vcodec"), "none");
        CHECK_NEAR(entry_num(info, 1, "duration"), 98, 0.001);
    }
    {
        auto info = extract_url("https://skeb.jp/@Yossshy_Music/works/13", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "13");
        CHECK_EQ(strf(info, "description"), "Plain body text");
        CHECK_NEAR(numf(info, "age_limit"), -1, 0.001);
        CHECK_EQ(arr_size(info, "genres"), 0);
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "id"), "5566495");
        CHECK_EQ(entry_str(info, 0, "title"), "13-1");
        CHECK_EQ(entry_str(info, 0, "ext"), "wav");
        CHECK_EQ(entry_str(info, 0, "vcodec"), "none");
        CHECK_NEAR(entry_num(info, 0, "duration"), 336, 0.001);
    }
    // ---- eporner ----
    {
        auto info = extract_url(
            "http://www.eporner.com/hd-porn/95008/Infamous-Tiffany-Teen-Strip-Tease-Video/",
            ctx);
        CHECK_EQ(strf(info, "id"), "qlDUmNsj6VS");
        CHECK_EQ(strf(info, "display_id"), "Infamous-Tiffany-Teen-Strip-Tease-Video");
        // JSON-LD wins over og:title (merge_dicts priority).
        CHECK_EQ(strf(info, "title"), "JSON-LD Title");
        CHECK_EQ(strf(info, "description"), "JSON-LD description.");
        CHECK_NEAR(numf(info, "duration"), 1838, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1232532000, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 1234567, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/eporner/thumb.jpg");
        CHECK_EQ(arr_size(info, "formats"), 6);
        CHECK_EQ(fmt_id(info, 0), "720p60fps");
        CHECK_NEAR(fmt_num(info, 0, "height"), 720, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "fps"), 60, 0.001);
        CHECK_EQ(fmt_id(info, 1), "av1-720p60fps");
        CHECK_EQ(fmt_url(info, 1), "https://cdn.example.com/eporner/720-av1.mp4");
        CHECK_EQ(fmt_id(info, 2), "360p");
        CHECK_EQ(fmt_id(info, 3), "av1-360p");
        CHECK_EQ(fmt_id(info, 4), "hls-800");
        CHECK_EQ(fmt_id(info, 5), "hls-2500");
    }
    {
        auto info = extract_url("http://www.eporner.com/embed/3YRUtzMcWn0", ctx);
        CHECK_EQ(strf(info, "id"), "3YRUtzMcWn0");
        CHECK_EQ(strf(info, "display_id"), "3YRUtzMcWn0");
        CHECK_EQ(strf(info, "title"), "Embed Title");
        CHECK_NEAR(numf(info, "duration"), -1, 0.001);
        CHECK_NEAR(numf(info, "view_count"), -1, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_id(info, 0), "480p");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/eporner/embed.mp4");
    }
    {
        // available=false: expected ExtractorError.
        CHECK_THROWS(extract_url(
            "https://www.eporner.com/video-FJsA19J3H/one-of-the-greats/", ctx));
    }
    // ---- rudovideo ----
    {
        auto info = extract_url("https://rudo.video/vod/bN5AaJ", ctx);
        CHECK_EQ(strf(info, "id"), "bN5AaJ");
        CHECK_EQ(strf(info, "title"), "Rudo VOD Title");
        CHECK_EQ(strf(info, "creator"), "La Tercera");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/rudo/poster.jpg");
        CHECK_EQ(boolf(info, "is_live"), 0);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "800");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/rudo/low.m3u8");
        CHECK_EQ(fmt_id(info, 1), "2500");
        CHECK_EQ(strf(info.find("formats")->as_array()[0], "manifest_url"),
                 "https://cdn.example.com/rudo/master.m3u8?auth-token=tok123");
    }
    {
        auto info = extract_url("https://rudo.video/live/bbtv", ctx);
        CHECK_EQ(strf(info, "id"), "bbtv");
        CHECK_EQ(strf(info, "title"), "Live OG Title");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/rudo/live.jpg");
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/rudo/low.m3u8");
    }
    {
        auto info = extract_url("https://rudo.video/podcast/b42ZUznHX0", ctx);
        CHECK_EQ(strf(info, "id"), "b42ZUznHX0");
        CHECK_EQ(strf(info, "title"), "Podcast Title");
        CHECK_EQ(strf(info, "creator"), "Podcast Author");
        CHECK_EQ(boolf(info, "is_live"), 0);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/rudo/episode.mp3");
        CHECK_EQ(strf(info.find("formats")->as_array()[0], "vcodec"), "none");
    }
    {
        auto info = extract_url("https://rudo.video/vod/ytcase1", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "ie_key"), "Youtube");
        CHECK_EQ(strf(info, "url"), "https://www.youtube.com/watch?v=abc123xyz");
    }
    {
        CHECK_THROWS(extract_url("https://rudo.video/live/c13", ctx));
    }

    // ---- kukululive ----
    {
        auto info = extract_url("https://live.erinn.biz/live.php?h111111111", ctx);
        CHECK_EQ(strf(info, "id"), "111111111");
        CHECK_EQ(strf(info, "title"), "Kukulu Live Title");
        CHECK_EQ(strf(info, "description"), "Kukulu live description.");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/kukulu/live-thumb.jpg");
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_EQ(arr_size(info, "formats"), 5);
        CHECK_EQ(fmt_id(info, 0), "high");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/kukulu/high.m3u8");
        CHECK_NEAR(fmt_num(info, 0, "quality"), 2, 0.001);
        CHECK_EQ(fmt_id(info, 1), "high-audioonly");
        CHECK_EQ(fmt_id(info, 2), "h264");
        CHECK_NEAR(fmt_num(info, 2, "quality"), 1, 0.001);
        CHECK_EQ(fmt_id(info, 3), "low");
        CHECK_EQ(fmt_id(info, 4), "low-audioonly");
        CHECK_NEAR(fmt_num(info, 4, "quality"), 0, 0.001);
    }
    {
        auto info = extract_url("https://live.erinn.biz/live.php?h222222222", ctx);
        CHECK_EQ(strf(info, "_type"), "multi_video");
        CHECK_EQ(strf(info, "id"), "222222222");
        CHECK_EQ(strf(info, "title"), "Kukulu VOD Title");
        CHECK_EQ(strf(info, "description"), "Kukulu VOD description.");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "222222222_1");
        CHECK_EQ(entry_str(info, 0, "title"), "Kukulu VOD Title (Part 1)");
        CHECK_NEAR(entry_num(info, 0, "timestamp"), 1702689148, 0.001);
        CHECK_EQ(entry_str(info, 1, "id"), "222222222_2");
        CHECK_EQ(entry_str(info, 1, "title"), "Kukulu VOD Title (Part 2)");
        CHECK_NEAR(entry_num(info, 1, "timestamp"), 1702692748, 0.001);
    }
    {
        auto info = extract_url("https://live.erinn.biz/live.php?h333333333", ctx);
        CHECK_EQ(strf(info, "id"), "333333333");
        CHECK_EQ(strf(info, "title"), "Kukulu Single Title");
        CHECK_NEAR(numf(info, "timestamp"), 1704603118, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_url(info, 0), "https://live.erinn.biz/vod/only.m3u8");
    }
    {
        CHECK_THROWS(extract_url("https://live.erinn.biz/live.php?h444444444", ctx));
    }

    // ---- lego ----
    {
        auto info = extract_url(
            "https://www.lego.com/nl-nl/kids/videos/classic/"
            "creative-storytelling-the-little-puppy-aa24f27c7d5242bc86102ebdc0f24cba",
            ctx);
        CHECK_EQ(strf(info, "id"), "aa24f27c-7d52-42bc-8610-2ebdc0f24cba_nl-NL");
        CHECK_EQ(strf(info, "title"), "De kleine puppy");
        CHECK_EQ(strf(info, "description"), "Lego description.");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/lego/cover.jpg");
        CHECK_NEAR(numf(info, "duration"), 123, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 1, 0.001);
        CHECK_EQ(strf(info, "season"), "Season Title");
        CHECK_NEAR(numf(info, "season_number"), 2, 0.001);
        CHECK_NEAR(numf(info, "episode_number"), 3, 0.001);
        CHECK_EQ(subs_url(info, "nl"),
                 "https://lc-mediaplayerns-live-s.legocdn.com/public/path/to/"
                 "inv123_file456_nl-nl_v2_sub.srt");
        CHECK_EQ(arr_size(info, "formats"), 6);
        CHECK_EQ(fmt_id(info, 0), "M3U8-800");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/lego/low.m3u8");
        CHECK_EQ(fmt_id(info, 1), "M3U8-2500");
        CHECK_EQ(fmt_id(info, 2), "F4M-800");
        CHECK_EQ(fmt_id(info, 3), "F4M-2500");
        CHECK_EQ(fmt_id(info, 4), "MP4-Highest");
        CHECK_NEAR(fmt_num(info, 4, "quality"), 4, 0.001);
        CHECK_NEAR(fmt_num(info, 4, "abr"), 128, 0.001);
        CHECK_NEAR(fmt_num(info, 4, "height"), 720, 0.001);
        CHECK_NEAR(fmt_num(info, 4, "width"), 1280, 0.001);
        CHECK_EQ(fmt_id(info, 5), "MP4-Low");
        CHECK_NEAR(fmt_num(info, 5, "quality"), 1, 0.001);
    }
    {
        auto info = extract_url(
            "http://www.lego.com/en-us/videos/themes/club/"
            "blocumentary-kawaguchi-55492d823b1b4d5e985787fa8c2973b1",
            ctx);
        CHECK_EQ(strf(info, "id"), "55492d82-3b1b-4d5e-9857-87fa8c2973b1_en-US");
        CHECK_EQ(strf(info, "title"), "Blocumentary Kawaguchi");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/lego/en-thumb.jpg");
        CHECK_NEAR(numf(info, "duration"), 90, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 5, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "MP4-Medium");
        CHECK_NEAR(fmt_num(info, 0, "quality"), 2, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "abr"), 96, 0.001);
        CHECK_EQ(fmt_id(info, 1), "MP4-Ultra");
        CHECK_NEAR(fmt_num(info, 1, "quality"), -1, 0.001);
    }
    {
        // Python raises GeoRestrictedError on HTTP 451; the C++ fetcher
        // has no status, so this is a generic download failure here.
        CHECK_THROWS(extract_url(
            "http://www.lego.com/nl-nl/videos/themes/nexoknights/"
            "episode-20-kingdom-of-heroes-13bdc2299ab24d9685701a915b3d71e7",
            ctx));
    }

    // ---- ninenow ----
    {
        auto info = extract_url("https://www.9now.com.au/today/season-2025/clip-abc123", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "ie_key"), "BrightcoveNew");
        CHECK_EQ(strf(info, "url"),
                 "http://players.brightcove.net/4460760524001/default_default/"
                 "index.html?videoId=6370295582112");
        CHECK_EQ(strf(info, "id"), "6370295582112");
        CHECK_EQ(strf(info, "title"), "Clip Title");
        CHECK_EQ(strf(info, "description"), "Clip description.");
        CHECK_NEAR(numf(info, "duration"), 197.376, 0.001);
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "flights");
        CHECK_EQ(arr_str(info, "tags", 1), "Karl");
        CHECK_EQ(strf(info, "series"), "TODAY");
        CHECK_NEAR(numf(info, "season_number"), 2025, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1742464803, 0.001);
        CHECK_EQ(arr_size(info, "thumbnails"), 2);
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/9now/1920x0/clip.jpg");
        CHECK_NEAR(thumb_num(info, 0, "width"), 1920, 0.001);
        CHECK_EQ(thumb_url(info, 1), "https://cdn.example.com/9now/640x0/clip.jpg");
        CHECK_NEAR(thumb_num(info, 1, "width"), 640, 0.001);
    }
    {
        auto info = extract_url("https://www.9now.com.au/lego-masters/season-3/episode-3", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "ie_key"), "BrightcoveNew");
        CHECK_EQ(strf(info, "url"),
                 "http://players.brightcove.net/4460760524001/default_default/"
                 "index.html?videoId=ref:ep-ref-123");
        CHECK_EQ(strf(info, "id"), "ref:ep-ref-123");
        CHECK_EQ(strf(info, "title"), "Episode 3");
        CHECK_NEAR(numf(info, "duration"), 3574.085, 0.001);
        CHECK_EQ(strf(info, "series"), "Lego Masters");
        CHECK_NEAR(numf(info, "season_number"), 3, 0.001);
        CHECK_NEAR(numf(info, "episode_number"), 3, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1618999200, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1618999200, 0.001);
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/9now/1920x0/ep.jpg");
    }
    {
        CHECK_THROWS(extract_url("https://www.9now.com.au/drm-show/season-1/episode-1", ctx));
    }
    {
        CHECK_THROWS(
            extract_url("https://www.9now.com.au/noid-show/season-1/clip-xyz789", ctx));
    }

    // ---- ninegag ----
    {
        auto info = extract_url("https://9gag.com/gag/ae5Ag7B", ctx);
        CHECK_EQ(strf(info, "id"), "ae5Ag7B");
        CHECK_EQ(strf(info, "title"), "Capybara & Friends");
        CHECK_NEAR(numf(info, "timestamp"), 1573237208, 0.001);
        CHECK_NEAR(numf(info, "duration"), 44, 0.001);
        CHECK_EQ(strf(info, "uploader"), "Peter Klaus");
        CHECK_EQ(strf(info, "uploader_id"), "peterklaus12");
        CHECK_EQ(strf(info, "uploader_url"), "https://9gag.com/u/peterklaus12");
        CHECK_NEAR(numf(info, "like_count"), 1234, 0.001);
        CHECK_NEAR(numf(info, "dislike_count"), 56, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 78, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_EQ(arr_size(info, "categories"), 1);
        CHECK_EQ(arr_str(info, "categories", 0), "Awesome");
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "capybara");
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_EQ(fmt_id(info, 0), "460sv-vp9");
        CHECK_EQ(fmt_url(info, 0),
                 "https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460svvp9.webm");
        CHECK_EQ(fmt_id(info, 1), "460sv-h265");
        CHECK_EQ(fmt_id(info, 2), "460sv");
        CHECK_EQ(fmt_url(info, 2),
                 "https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460sv.webm");
        CHECK_NEAR(fmt_num(info, 2, "width"), 460, 0.001);
        CHECK_EQ(arr_size(info, "thumbnails"), 3);
        CHECK_EQ(thumb_url(info, 0),
                 "https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460s.webp");
        CHECK_EQ(thumb_url(info, 1),
                 "https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460s.jpg");
        CHECK_EQ(thumb_url(info, 2),
                 "https://img-9gag-fun.9cache.com/photo/ae5Ag7B_700b.jpg");
        CHECK_NEAR(thumb_num(info, 2, "width"), 700, 0.001);
    }
    {
        auto info = extract_url("https://9gag.com/gag/ajgp66G", ctx);
        CHECK_EQ(strf(info, "id"), "ajgp66G");
        CHECK_EQ(strf(info, "title"), "Plain Post");
        CHECK_NEAR(numf(info, "timestamp"), 1659803411, 0.001);
        CHECK_NEAR(numf(info, "duration"), 26, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_id(info, 0), "460sv");
        CHECK_EQ(fmt_url(info, 0),
                 "https://img-9gag-fun.9cache.com/photo/ajgp66G_460sv.mp4");
        CHECK_EQ(arr_size(info, "thumbnails"), 0);
        CHECK_EQ(arr_size(info, "tags"), 0);
    }
    {
        CHECK_THROWS(extract_url("https://9gag.com/gag/photo123", ctx));
    }

    // ---- chaturbate ----
    {
        auto info = extract_url("https://www.chaturbate.com/alice/", ctx);
        CHECK_EQ(strf(info, "id"), "alice");
        CHECK_EQ(strf(info, "title"), "alice");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://roomimg.stream.highwebmedia.com/ri/alice.jpg");
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/cb/api/low.m3u8");
        CHECK_EQ(fmt_url(info, 1), "https://cdn.example.com/cb/api/high.m3u8");
    }
    {
        // API room_status=offline -> expected ExtractorError.
        CHECK_THROWS(extract_url("https://chaturbate.com/bob/", ctx));
    }
    {
        // Unknown API status falls back to the webpage dossier; the
        // _fast URL is duplicated without _fast (preference -10).
        auto info = extract_url("https://chaturbate.com/carol/", ctx);
        CHECK_EQ(strf(info, "id"), "carol");
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 4);
        CHECK_EQ(fmt_id(info, 0), "fast");
        CHECK_NEAR(fmt_num(info, 0, "preference"), -10, 0.001);
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/cb/low.m3u8");
        CHECK_EQ(fmt_id(info, 2), "");
        CHECK_EQ(fmt_url(info, 3), "https://cdn.example.com/cb/high.m3u8");
    }
    {
        CHECK_THROWS(extract_url("https://chaturbate.com/dave/", ctx));
    }
    {
        // Public room but no stream URL -> geo-restricted.
        CHECK_THROWS(extract_url("https://chaturbate.com/erin/", ctx));
    }

    // ---- servus ----
    {
        auto info = extract_url(
            "https://www.servustv.com/natur/v/aa-test123/", ctx);
        CHECK_EQ(strf(info, "id"), "AA-TEST123");
        // Next.js featured card product overrides title/description/duration.
        CHECK_EQ(strf(info, "title"), "Product Title");
        CHECK_EQ(strf(info, "description"), "Product desc");
        CHECK_NEAR(numf(info, "duration"), 2824, 0.001);
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/servus/poster.jpg");
        CHECK_NEAR(numf(info, "timestamp"), 1655719533, 0.001);
        CHECK_EQ(strf(info, "series"), "Bergwelten");
        CHECK_EQ(strf(info, "season"), "Season 11");
        CHECK_NEAR(numf(info, "season_number"), 11, 0.001);
        CHECK_EQ(strf(info, "episode"), "Episode 8 - Klettersteige");
        CHECK_NEAR(numf(info, "episode_number"), 8, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_url(info, 1),
                 "https://cdn.example.com/servus/high.m3u8");
    }
    {
        auto info = extract_url(
            "https://www.servustv.com/natur/v/aa-mpd123/", ctx);
        CHECK_EQ(strf(info, "id"), "AA-MPD123");
        CHECK_EQ(strf(info, "title"), "Servus MPD Title");
        // No poster in JSON -> og:image fallback.
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/servus/og.jpg");
        CHECK_NEAR(numf(info, "duration"), 60, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1655805600, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "dash-v720");
        CHECK_EQ(fmt_id(info, 1), "dash-v360");
    }
    {
        CHECK_THROWS(extract_url(
            "https://www.servustv.com/natur/v/aa-fsk123/", ctx));
    }
    {
        CHECK_THROWS(extract_url(
            "https://www.servustv.com/natur/v/aa-soon123/", ctx));
    }

    // ---- jtbc ----
    {
        auto info = extract_url(
            "https://tv.jtbc.co.kr/replay/pr10011629/pm10067930/"
            "ep20216321/view",
            ctx);
        CHECK_EQ(strf(info, "id"), "VO10721192");
        CHECK_EQ(strf(info, "display_id"), "ep20216321");
        CHECK_EQ(strf(info, "title"), "JTBC Title");
        CHECK_EQ(strf(info, "series"), "JTBC Series");
        CHECK_NEAR(numf(info, "age_limit"), 15, 0.001);
        CHECK_EQ(strf(info, "release_date"), "20231008");
        CHECK_EQ(strf(info, "description"), "JTBC description");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/jtbc/thumb.jpg");
        CHECK_NEAR(numf(info, "duration"), 3770, 0.001);
        // playlist_pd123.m3u8 is rewritten to playlist.m3u8.
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "800");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/jtbc/low.m3u8");
        CHECK_EQ(subs_url(info, "ko", 0),
                 "https://cdn.example.com/jtbc/ko.vtt");
        CHECK_EQ(subs_url(info, "ko", 1),
                 "https://cdn.example.com/jtbc/ko2.vtt");
        CHECK_EQ(subs_url(info, "und", 0),
                 "https://cdn.example.com/jtbc/und.vtt");
    }
    {
        // vo id skips the webpage; metadata download fails (fatal=False).
        auto info = extract_url(
            "https://vod.jtbc.co.kr/player/clip/vo10721270", ctx);
        CHECK_EQ(strf(info, "id"), "VO10721270");
        CHECK_EQ(strf(info, "display_id"), "vo10721270");
        CHECK_NEAR(numf(info, "duration"), 46, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_url(info, 0),
                 "https://cdn.example.com/jtbc/clip/low.m3u8");
    }
    {
        auto info = extract_url(
            "https://tv.jtbc.co.kr/replay/pr10010392/pm10032710", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "pr10010392");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://vod.jtbc.co.kr/player/program/ep111");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "JTBC");
        CHECK_EQ(entry_str(info, 0, "id"), "ep111");
        CHECK_EQ(entry_str(info, 1, "id"), "ep222");
    }

    // ---- substack ----
    {
        auto info = extract_url(
            "https://haleynahman.substack.com/p/i-made-a-vlog", ctx);
        CHECK_EQ(strf(info, "id"), "47660949");
        CHECK_EQ(strf(info, "title"), "Substack Video");
        CHECK_EQ(strf(info, "description"), "Video desc");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/sub/cover.jpg");
        CHECK_EQ(strf(info, "uploader"), "Maybe Baby");
        CHECK_EQ(strf(info, "uploader_id"), "33628");
        CHECK_EQ(strf(info, "webpage_url"),
                 "https://www.example.com/p/i-made-a-vlog");
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_EQ(fmt_id(info, 0), "800");
        CHECK_EQ(fmt_url(info, 0),
                 "https://www.example.com/api/v1/video/upload/vid123/"
                 "low.m3u8");
        CHECK_EQ(fmt_url(info, 2),
                 "https://www.example.com/api/v1/video/upload/vid123/"
                 "src?type=mp4");
        CHECK_EQ(strf(info.find("formats")->as_array()[2], "ext"), "mp4");
    }
    {
        auto info = extract_url(
            "https://haleynahman.substack.com/p/podcast-ep", ctx);
        CHECK_EQ(strf(info, "id"), "51045592");
        CHECK_EQ(strf(info, "title"), "Substack Podcast");
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/sub/ep.mp3");
    }
    {
        // Podcast URL without extension: HEAD redirect gives ext=mp3.
        auto info = extract_url(
            "https://persuasion1.substack.com/p/summers", ctx);
        CHECK_EQ(strf(info, "id"), "141970405");
        CHECK_EQ(strf(info, "uploader"), "Persuasion");
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/sub/download");
        CHECK_EQ(strf(info.find("formats")->as_array()[0], "ext"), "mp3");
    }
    {
        CHECK_THROWS(extract_url(
            "https://textpub.substack.com/p/text-post", ctx));
    }

    // ---- loco ----
    {
        auto info = extract_url("https://loco.com/streamers/teuzinfps", ctx);
        CHECK_EQ(strf(info, "id"), "teuzinfps");
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_EQ(strf(info, "title"), "Loco Live");
        CHECK_EQ(strf(info, "series"), "Tibia");
        CHECK_EQ(strf(info, "uploader_id"), "RLUVE3S9JU");
        CHECK_EQ(strf(info, "channel"), "teuzinfps");
        CHECK_EQ(strf(info, "description"), "bom e novo");
        CHECK_NEAR(numf(info, "concurrent_view_count"), 42, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 1000, 0.001);
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/loco/thumb.jpg");
        CHECK_NEAR(numf(info, "like_count"), 7, 0.001);
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "MMORPG");
        CHECK_EQ(arr_str(info, "tags", 1), "Gameplay");
        CHECK_NEAR(numf(info, "timestamp"), 1740612872, 0.001);
        CHECK_NEAR(numf(info, "modified_timestamp"), 1750948439, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 3, 0.001);
        CHECK_NEAR(numf(info, "channel_follower_count"), 500, 0.001);
        CHECK_NEAR(numf(info, "duration"), 3600, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "800");
        CHECK_EQ(fmt_url(info, 0),
                 "https://cdn.example.com/loco/live/low.m3u8");
    }
    {
        auto info = extract_url(
            "https://loco.com/stream/"
            "c64916eb-10fb-46a9-9a19-8c4b7ed064e7",
            ctx);
        CHECK_EQ(strf(info, "id"), "c64916eb-10fb-46a9-9a19-8c4b7ed064e7");
        CHECK_EQ(boolf(info, "is_live"), 0);
        CHECK_EQ(strf(info, "title"), "Loco VOD");
        CHECK_EQ(strf(info, "channel"), "paulinholokobr");
        CHECK_NEAR(numf(info, "duration"), 14491, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_url(info, 1),
                 "https://cdn.example.com/loco/vod/high.m3u8");
    }

    // ---- murrtube ----
    {
        auto info = extract_url("https://murrtube.net/videos/test-title-148b6f2a-fdcc-4902-affe-9c0f41aaaca0", ctx);
        CHECK_EQ(strf(info, "id"), "abc123def456");
        CHECK_EQ(strf(info, "title"), "Test Title");
        CHECK_EQ(strf(info, "description"), "Test description.");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/murr/thumb.jpg");
        CHECK_EQ(strf(info, "uploader"), "Uploader Name");
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 1234, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 56, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 7, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "800");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/murr/abc123def456/low.m3u8");
        CHECK_EQ(fmt_id(info, 1), "2500");
    }
    {
        auto info = extract_url("https://murrtube.net/v/0J2Q", ctx);
        CHECK_EQ(strf(info, "id"), "abc123def456");
        CHECK_EQ(strf(info, "title"), "Test Title");
        CHECK_EQ(arr_size(info, "formats"), 2);
    }
    {
        auto info = extract_url("https://murrtube.net/stormy", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "stormy");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "ie_key"), "Murrtube");
        CHECK_EQ(entry_str(info, 0, "url"), "murrtube:AAAA1111");
        CHECK_EQ(entry_str(info, 1, "url"), "murrtube:BBBB2222");
        CHECK_EQ(entry_str(info, 2, "url"), "murrtube:CCCC3333");
    }

    // ---- onsen ----
    {
        auto info = extract_url("https://www.onsen.ag/program/testprog", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "testprog");
        CHECK_EQ(strf(info, "title"), "Test Series");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "ie_key"), "Onsen");
        CHECK_EQ(entry_str(info, 0, "id"), "10462");
        CHECK_EQ(entry_str(info, 0, "url"), "https://www.onsen.ag/program/testprog?c=MTA0NjI%3D");
        CHECK_EQ(entry_str(info, 1, "id"), "10463");
        CHECK_EQ(entry_str(info, 1, "url"), "https://www.onsen.ag/program/testprog?c=MTA0NjM%3D");
    }
    {
        auto info = extract_url("https://share.onsen.ag/program/testprog?p=90&c=MTA0NjI&t=30", ctx);
        CHECK_EQ(strf(info, "id"), "10462");
        CHECK_EQ(strf(info, "display_id"), "MTA0NjI=");
        CHECK_EQ(strf(info, "title"), "Episode 1");
        CHECK_EQ(strf(info, "media_type"), "sound");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/onsen/poster.jpg");
        CHECK_EQ(strf(info, "series"), "Test Series");
        CHECK_EQ(strf(info, "series_id"), "testprog");
        CHECK_EQ(strf(info, "description"), "Series description.");
        CHECK_EQ(strf(info, "upload_date"), "20220627");
        CHECK_EQ(strf(info, "webpage_url"), "https://www.onsen.ag/program/testprog?c=MTA0NjI=");
        CHECK_NEAR(numf(info, "section_start"), 30, 0.001);
        CHECK_EQ(arr_size(info, "cast"), 3);
        CHECK_EQ(arr_str(info, "cast", 0), "Performer A");
        CHECK_EQ(arr_str(info, "cast", 2), "Guest A");
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 1), "tag2");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "800");
        CHECK_EQ(fmt_url(info, 1), "https://cdn.example.com/onsen/high.m3u8");
    }
    {
        // Premium-only program: expected login-style error.
        CHECK_THROWS(extract_url("https://www.onsen.ag/program/testprog?c=MTA0NjM", ctx));
    }
    {
        CHECK_THROWS(extract_url("https://www.onsen.ag/program/testprog?c=OTk5OTk", ctx));
    }
    {
        // Oracle: HTTP 404 maps to 'Invalid URL'.
        CHECK_THROWS(extract_url("https://www.onsen.ag/program/missing", ctx));
    }

    // ---- sbs ----
    {
        auto info = extract_url("https://www.sbs.com.au/ondemand/video/320403011771/Dingo-Conservation", ctx);
        CHECK_EQ(strf(info, "id"), "320403011771");
        CHECK_EQ(strf(info, "title"), "SBS Title");
        CHECK_EQ(strf(info, "description"), "SBS description.");
        CHECK_EQ(strf(info, "channel"), "SBS Channel");
        CHECK_EQ(strf(info, "series"), "Series Name");
        CHECK_EQ(strf(info, "series_id"), "series-uuid");
        CHECK_NEAR(numf(info, "season_number"), 2, 0.001);
        CHECK_EQ(strf(info, "episode"), "Catalogue Title");
        CHECK_NEAR(numf(info, "episode_number"), 3, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1704164645, 0.001);
        CHECK_NEAR(numf(info, "release_year"), 2024, 0.001);
        CHECK_NEAR(numf(info, "duration"), 308, 0.001);
        CHECK_EQ(boolf(info, "is_live"), 0);
        CHECK_NEAR(numf(info, "age_limit"), 15, 0.001);
        // Upstream traverse quirk: categories holds top-level dict
        // 'name' values (here partOfSeries.name), not genres.
        CHECK_EQ(arr_size(info, "categories"), 1);
        CHECK_EQ(arr_str(info, "categories", 0), "Series Name");
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "Violence");
        CHECK_EQ(arr_str(info, "tags", 1), "Language");
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/sbs/thumb.jpg");
        CHECK_NEAR(thumb_num(info, 0, "width"), 640, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "http-2500");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/sbs/720.mp4");
        CHECK_EQ(fmt_id(info, 1), "http-800");
        CHECK_EQ(subs_url(info, "en"), "en.vtt");
        CHECK_EQ(subs_url(info, "en-forced"), "en_fe.vtt");
        CHECK_EQ(strf(info, "uploader"), "SBSC");
    }
    {
        CHECK_THROWS(extract_url("https://www.sbs.com.au/ondemand/watch/999", ctx));
    }

    // ---- picarto ----
    {
        auto info = extract_url("https://picarto.tv/Setz", ctx);
        CHECK_EQ(strf(info, "id"), "Setz");
        CHECK_EQ(strf(info, "title"), "Live Title");
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_EQ(strf(info, "channel"), "Setz");
        CHECK_NEAR(numf(info, "channel_id"), 12345, 0.001);
        CHECK_EQ(strf(info, "channel_url"), "https://picarto.tv/Setz");
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/picarto/low.m3u8");
        CHECK_EQ(fmt_id(info, 1), "hls-2500");
        CHECK_EQ(fmt_url(info, 2), "https://cdn.example.com/picarto/direct.mp4");
    }
    {
        CHECK_THROWS(extract_url("https://picarto.tv/OfflineChan", ctx));
    }
    {
        auto info = extract_url("https://picarto.tv/ArtofZod/videos/771008", ctx);
        CHECK_EQ(strf(info, "id"), "771008");
        CHECK_EQ(strf(info, "title"), "Vod Title");
        CHECK_EQ(strf(info, "thumbnail"), "https://images.example.com/picarto/thumb.jpg");
        CHECK_EQ(strf(info, "channel"), "ArtofZod");
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_url(info, 0), "https://images.example.com/stream/hls/vodfile/low.m3u8");
    }

    // ---- qdance ----
    {
        auto info = extract_url("https://www.q-dance.com/network/library/146542138", ctx);
        CHECK_EQ(strf(info, "id"), "146542138");
        CHECK_EQ(strf(info, "title"), "QDance Title");
        CHECK_EQ(strf(info, "description"), "QDance description.");
        CHECK_EQ(strf(info, "display_id"), "qdance-title");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/qdance/thumb.jpg");
        CHECK_NEAR(numf(info, "duration"), 1829, 0.001);
        CHECK_EQ(strf(info, "availability"), "premium_only");
        CHECK_EQ(boolf(info, "is_live"), 0);
        CHECK_EQ(arr_size(info, "artist"), 2);
        CHECK_EQ(arr_str(info, "artist", 1), "Act B");
        CHECK_EQ(strf(info, "series"), "Defqon.1");
        CHECK_EQ(strf(info, "series_id"), "31840378");
        CHECK_EQ(strf(info, "season"), "Festival 2022");
        CHECK_EQ(strf(info, "season_id"), "31840632");
        CHECK_EQ(strf(info, "channel_id"), "qdancenetwork.video_146542138");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/qdance/low.m3u8");
        CHECK_EQ(fmt_url(info, 1), "https://cdn.example.com/qdance/high.m3u8");
    }
    {
        auto info = extract_url("https://www.q-dance.com/network/live/149170353", ctx);
        CHECK_EQ(strf(info, "id"), "149170353");
        CHECK_EQ(strf(info, "title"), "QDance Live");
        CHECK_EQ(strf(info, "availability"), "subscriber_only");
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_EQ(arr_size(info, "artist"), 1);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/qdance/low.m3u8");
    }
    {
        CHECK_THROWS(extract_url("https://www.q-dance.com/network/library/111", ctx));
    }

    return test_finish("test_extractors_group28");
}
