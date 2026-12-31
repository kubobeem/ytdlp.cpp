// Tests for src/extractors_group47.cpp (rtve / tvp / telequebec).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group47.py; expected values are from its output.
#include "extractor_base.hpp"
#include "extractors_final47.hpp"

#include <functional>
#include <stdexcept>
#include <memory>
#include <string>
#include <utility>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G47(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G47";
static const char* kMpd = R"G47(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>)G47";
static const char* kIsm = R"G47(<?xml version="1.0" encoding="utf-8"?>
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
</SmoothStreamingMedia>)G47";
static const char* kF4m = R"G47(<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <baseURL>https://cdn.example.com/tvp/</baseURL>
  <mimeType>video/mp4</mimeType>
  <media bitrate="800" width="640" height="360" url="low.mp4"/>
  <media bitrate="2500" width="1280" height="720" url="https://other.example.com/high.mp4"/>
</manifest>)G47";

// ---- rtve ----
// Base64 PNGs whose tEXt chunks encode (quality, url) pairs in RTVE's
// obfuscated alphabet format (see oracle_group47.py).
static const char* kRtvePngVideo =
    "iVBORw0KGgoAAAANSUhEUgAAAAAAAAAAAAAAAAAAAAAAAAAAwnRFWHQueC94eAA0eHh4OmF4Y3h4ZHh4eGVoeGl4eGx4eHhtbnhveHhweHh4cnN4dHh4dnh4eHgjSERfRlVMTCUlMDAwMDgxNzEwNzEwMDQxMDAwNjAzMDAxMDAwMTAwMDA1MDYxMDIwMDAwMDAwMDcxOTAwNDEwMDExMDAwNDEwMDA3MDAwMDAwMDA1MTMxMDEwMDAxMTAwMDUxNzEwODAwMDcwMDAwMTE4MDA5MDAwNjAwMDA3MTMwMDAxMDAxMTAwMDQwMgAAAAAAAADHdEVYdC54L3h4ADN4eHg4OnhheHhjeHh4ZGV4aHh4bHh4eG1ueG94eHB4eHhyc3h0eHh1eHh4dngjQWx0YSUlMDAwMDkxNzEwNzEwMDQxMDAwNjA0MDAxMDAwMTAwMDA2MDcxMDIwMDAwMDAwMDgyMDAwNTEwMDExMDAwNDEwMDA4MDAwMDAwMDA2MTMxMDEwMDAxMTAwMDUxNzEwOTAwMDgwMDAwMTExMDA1MTAwNjEwMDA3MDgxMDUwMDAwMTAwMDEwMjEwODAwMDMAAAAAAAAAyXRFWHQueC94eAA6eHh4YWN4ZHh4ZXh4eGZoeGl4eGx4eHhtbnhveHhweHh4cnN4dHh4dnh4eHgjSFElJTAwMDA4MTcxMDcxMDA0MTAwMDYwMjAwMTAwMDEwMDAwNDA1MTAyMDAwMDAwMDA2MTkwMDMxMDAxMTAwMDQxMDAwNjAwMDAwMDAwNDEzMTAxMDAwMTEwMDA1MTcxMDgwMDA2MDAwMDExMTAwMzEwMDIwMDAwOTA3MDA2MTAwNjEwMDA3MDAxMDExMDA0MDAwMDUAAAAAAAAAAElFTkQ=";
static const char* kRtvePngAudio =
    "iVBORw0KGgoAAAANSUhEUgAAAAAAAAAAAAAAAAAAAAAAAAAAwXRFWHQueC94eAAzeHh4OmF4Y3h4ZHh4eGVoeGl4eGx4eHhtbnhveHhweHh4cnN4dHh4dXh4eHZ4I01lZGlhJSUwMDAwODE3MTA3MTAwNDEwMDA2MDMwMDEwMDAxMDAwMDUwNjEwMjAwMDAwMDAwNzIwMDA0MTAwMTEwMDA0MTAwMDcwMDAwMDAwMDUxMzEwMTAwMDExMDAwNTE3MTA5MDAwNzAwMDAxMDQxMDgwMDA2MDAwMDkxMzAwMDEwMDExMDAwNDAyAAAAAAAAAABJRU5E";
static const char* kRtvePngLive =
    "iVBORw0KGgoAAAANSUhEUgAAAAAAAAAAAAAAAAAAAAAAAAAAvnRFWHQueC94eAAzeHh4ODp4YXh4Y3h4eGRleGh4eGl4eHhsbXhueHhveHh4cHJ4c3h4dHh4eHV2eHgjJSUwMDAwOTE4MTA4MTAwNTEwMDA3MDQwMDEwMDAxMDAwMDYwNzEwMzAwMDAwMDAwODIxMDA1MTAwMjEwMDA1MTEwMDgwMDAwMDAwMDYxNDEwMjAwMDExMDAwNjE4MjAwMDAwODAwMDAxMTExMDAyMDAwMDAwMDgwMDEwMjAwMDIxMDAwOTAzAAAAAAAAAABJRU5E";
static const char* kRtveMetadata = R"G47({"page": {"items": [{"state": "PUBL", "title": "  Saber vivir - 07/07/24  ", "alt": "  Alt title  ", "description": "<p>Episode <b>description</b>.</p>", "dateOfEmission": "2024-07-07 12:30:00", "publicationDate": "2024-07-08 09:00:00", "modificationDate": "2024-07-09 10:15:30", "thumbnail": "https://img2.rtve.es/v/saber_16177116.png", "duration": 2162680, "live": false, "programTitle": "Saber <i>vivir</i>"}]}})G47";
static const char* kRtveMetadataDespu =
    R"G47({"page": {"items": [{"state": "DESPU", "title": "Gone"}]}})G47";
static const char* kRtveAudioMetadata = R"G47({"page": {"items": [{"title": "Ignatius Farray", "alt": "En Radio 3 - Ignatius Farray", "description": "<p>Audio description.</p>", "dateOfEmission": "2021-02-13 08:00:00", "image": "https://img2.rtve.es/a/ignatius_5791165.jpg", "duration": 3559559, "live": false, "programInfo": {"title": "En Radio 3"}}]}})G47";
static const char* kRtveSubtitles = R"G47({"page": {"items": [{"lang": "es", "src": "https://cdn.example.com/rtve/es.vtt"}, {"lang": "en", "src": "https://cdn.example.com/rtve/en.vtt"}, {"src": "https://cdn.example.com/rtve/default.vtt"}]}})G47";
static const char* kRtveLivePage = R"G47(<html><head><title>La 1 en directo | RTVE</title>
<script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Live", "description": "Live description.", "thumbnailUrl": "https://img2.rtve.es/resources/thumbslive/123.jpg", "uploadDate": "2024-07-07T12:30:00Z"}</script>
</head><body>
<div class="videoPlayer" data-setup='{"idAsset": 1694255, "other": true}'></div>
</body></html>)G47";
static const char* kRtveTelevisionPage = R"G47(<html><head>
<meta itemprop="contentUrl" content="https://www.rtve.es/play/videos/el-coro/clase/572515/">
</head><body></body></html>)G47";
static const char* kRtveTelevisionNonePage =
    R"G47(<html><head><title>No video</title></head><body></body></html>)G47";
static const char* kRtveProgramPage = R"G47(<html><head><title>Saber vivir - Programa | RTVE Play</title>
<meta name="DC.identifier" content="111570">
</head><body></body></html>)G47";
static const char* kRtveProgramPage1 = R"G47({"page": {"totalPages": 2, "items": [{"id": 16177116, "htmlUrl": "https://www.rtve.es/play/videos/saber-vivir/07-07-24/16177116/", "longTitle": "Saber vivir - 07/07/24", "shortDescription": "First episode.", "duration": 2162680, "programInfo": {"title": "Saber vivir"}, "temporadaOrden": 3, "temporadaId": 99, "temporada": "Temporada 3", "episode": 12, "title": "Episode title", "thumbnail": "https://img2.rtve.es/v/saber_16177116.png"}, {"id": 111, "htmlUrl": "not a url", "longTitle": "Skipped"}]}})G47";
static const char* kRtveProgramPage2 = R"G47({"page": {"totalPages": 2, "items": [{"id": 16170000, "htmlUrl": "https://www.rtve.es/play/videos/saber-vivir/06-07-24/16170000/", "longTitle": "Saber vivir - 06/07/24", "duration": 2000000}]}})G47";

// ---- tvp ----
static const char* kTvpClassicPage = R"G47(<html><head>
<meta property="og:description" content="Classic description.">
<meta property="og:image" content="https://cdn.example.com/tvp/classic.jpg">
</head><body>
<iframe src="https://www.tvp.pl/sess/embed.php?ID=50725617"></iframe>
</body></html>)G47";
static const char* kTvpAbcPage = R"G47(<html><head>
<meta property="og:description" content="ABC description.">
</head><body>
<script>tvpabc.video.init(48636269, 48320456)</script>
</body></html>)G47";
static const char* kTvpVueVideoPage = R"G47(<html><head><title>Studio Yayo</title></head><body><script>
window.__videoData = {_id: 25804446, title: 'Studio Yayo', lead: 'Vue lead.',
  release_date_long: 1466075700, duration: 20,
  image: [{url: 'https://cdn.example.com/tvp/yayo.jpg'}, {url: 'https://cdn.example.com/tvp/yayo2.jpg'}]};
</script></body></html>)G47";
static const char* kTvpVueWebsitePage1 = R"G47(<html><head><title>Rozmowa dnia</title></head><body><script>
window.__websiteData = {"title": "Rozmowa dnia", "lead": "Od poniedzialku do piatku",
  "items_total_count": 5, "items_per_page": 2,
  "latestVideo": {"_id": 1001, "title": "Latest", "duration": 60,
                  "image": {"url": "https://cdn.example.com/tvp/latest.jpg"}},
  "videos": [{"_id": 1002, "title": "Video Two", "release_date_long": 1700000000}],
  "items": [{"type": "website", "url": "https://opole.tvp.pl/9660819/rozmowa-dnia",
             "title": "Program page"}]};
</script></body></html>)G47";
static const char* kTvpVueWebsitePage2 = R"G47(<html><head><title>Rozmowa dnia</title></head><body><script>
window.__websiteData = {"title": "Rozmowa dnia", "items_total_count": 5,
  "items_per_page": 2, "videos": [{"_id": 1003, "title": "Video Three"}]};
</script></body></html>)G47";
static const char* kTvpVueWebsitePage3 = R"G47(<html><head><title>Rozmowa dnia</title></head><body><script>
window.__websiteData = {"title": "Rozmowa dnia", "items_total_count": 5,
  "items_per_page": 2, "videos": [], "items": []};
</script></body></html>)G47";
static const char* kTvpStreamPage = R"G47(<html><body><script>
window.__channels = [
  {"id": 1455, "title": "TVP Info", "items": [
    {"is_live": false, "video_id": 111, "title": "Past"},
    {"is_live": true, "video_id": 39821455, "title": "Live audition"}]},
  {"id": 56969941, "title": "TVP1", "items": [
    {"is_live": true, "video_id": 56970000, "title": "TVP1 live"}]}
];
</script></body></html>)G47";
static const char* kTvpEmbedContent = R"G47({"content": {"info": {"subtitle": "Embed subtitle", "title": "Embed title", "description": "Embed description.", "isLive": false, "ageGroup": {"minAge": 12}, "duration": 2652}, "files": [{"url": "https://cdn.example.com/tvp/master.m3u8"}, {"url": "https://cdn.example.com/tvp/manifest.mpd"}, {"url": "https://cdn.example.com/tvp/manifest.f4m"}, {"url": "https://cdn.example.com/tvp/video.ism/manifest"}, {"url": "https://cdn.example.com/tvp/direct.mp4", "quality": {"fps": 25, "bitrate": 2500000, "width": 1280, "height": 720}}, {"url": "not a url"}, {}], "posters": [{"src": "https://cdn.example.com/tvp/poster.jpg", "width": 1280, "height": 720}, {"src": "https://cdn.example.com/tvp/poster-{width}x{height}.jpg"}], "subtitles": [{"lang": "pl", "url": "https://cdn.example.com/tvp/pl.vtt", "type": "vtt"}, {"lang": "en", "url": "https://cdn.example.com/tvp/en.srt", "type": "srt"}, {"lang": "pl", "url": ""}]}})G47";
static const char* kTvpEmbedVodContent = R"G47({"content": {"info": {"title": "Czas honoru", "subtitle": "odc. 13", "seoDescription": "VOD embed description.", "isLive": false, "vortalName": "vod", "season": "sezon 1", "episode": 13, "ageGroup": {"minAge": 1}, "duration": 2652}, "files": [{"url": "https://cdn.example.com/tvp/direct.mp4"}], "posters": [], "subtitles": []}})G47";
static const char* kTvpEmbedLiveContent = R"G47({"content": {"info": {"title": "Live title", "isLive": true, "ageGroup": {"minAge": 0}, "duration": 999}, "files": [{"url": "https://cdn.example.com/tvp/manifest.mpd"}, {"url": "https://cdn.example.com/tvp/master.m3u8"}], "posters": [], "subtitles": []}})G47";
static const char* kTvpEmbedGeoContent = R"G47({"content": {"info": {"title": "Geo title", "isGeoBlocked": true}, "files": [], "posters": [], "subtitles": []}})G47";
static const char* kTvpVodVideo = R"G47({"id": 311357, "title": "Tusze termiczne", "rating": 0, "duration": 300, "number": 24, "lead": "<p>VOD <b>description</b>.</p>", "season": {"serial": {"title": "Laboratorium alchemika"}}, "images": [[{"url": "https://cdn.example.com/tvp/vod1.jpg"}], [{"url": "https://cdn.example.com/tvp/vod2.jpg"}, {"url": "not a url"}]], "webUrl": "https://vod.tvp.pl/dla-dzieci,24/laboratorium-odcinki,309338/odcinek-24,S01E24,311357"})G47";
static const char* kTvpVodPlaylist = R"G47({"sources": {"HLS": [{"src": "https://cdn.example.com/tvp/master.m3u8"}], "DASH": [{"src": "https://cdn.example.com/tvp/manifest.mpd"}]}, "subtitles": [{"language": "pl", "url": "https://cdn.example.com/tvp/vod-pl.ttml"}, {"url": "https://cdn.example.com/tvp/vod-und.ttml"}]})G47";
static const char* kTvpVodLive = R"G47({"id": 399731, "title": "TVP WORLD", "rating": 0, "images": [[{"url": "https://cdn.example.com/tvp/world.jpg"}]]})G47";
static const char* kTvpVodSeriesMeta = R"G47({"title": "  Ranczo  ", "description": "<p>Series description.</p>", "mainCategory": {"name": "seriale"}, "rating": 12})G47";
static const char* kTvpVodSeasons =
    R"G47([{"id": 1, "title": "Sezon 1"}, {"id": 2, "title": "Sezon 2"}])G47";
static const char* kTvpVodEpisodes1 = R"G47([{"id": 400001, "title": "Episode 1", "rating": 12, "duration": 2700, "number": 1, "description": "First.", "season": {"serial": {"title": "Ranczo"}}, "images": [[{"url": "https://cdn.example.com/tvp/ep1.jpg"}]], "webUrl": "https://vod.tvp.pl/seriale,18/ranczo-odcinki,316445/odcinek-1,S01E01,400001"}])G47";
static const char* kTvpVodEpisodes2 = R"G47([{"id": 400101, "title": "Episode 101", "rating": 12, "duration": 2800, "number": 101, "lead": "Second season.", "season": {"serial": {"title": "Ranczo"}}, "images": [], "webUrl": "https://vod.tvp.pl/seriale,18/ranczo-odcinki,316445/odcinek-101,S02E01,400101"}])G47";

// ---- telequebec ----
static const char* kTqMedia = R"G47({"media": {"streamInfos": [{"source": "Other", "sourceId": "111"}, {"source": "Brightcove", "sourceId": "6155972771001"}], "descriptions": [{"text": "Short."}, {"text": "Long description."}], "product": {"titre": "Episode title", "episodeNo": "5", "season": {"name": "Saison 2", "seasonNo": 2, "serie": {"titre": "Series title"}}}}})G47";
static const char* kTqSquat = R"G47({"sourceId": 9314001, "titre": "Poupeflekta", "description": "Squat description.", "datePublication": "2019-09-21T00:00:00Z", "container": "Miraculous", "saison": "Saison 3", "noSaison": "3", "episode": 57})G47";
static const char* kTqEmissionPage = R"G47(<html><body><script>
var cfg = {mediaId: 55267, other: true};
</script></body></html>)G47";
static const char* kTqAsset = R"G47({"data": {"asset": {"streams": [{"id": "stream-1"}], "long_description": "Long asset description.", "short_description": "Short asset description.", "series_original_name": "Asset series", "season_number": "1", "original_name": "Asset episode", "episode_number": 3}}})G47";
static const char* kTqStream = R"G47({"data": {"stream": {"url": "6202570652001", "video_provider_details": {"account_id": "6101674910001"}}}})G47";
static const char* kTqAsset2 = R"G47({"data": {"asset": {"streams": [{"id": "stream-2"}], "short_description": "Only short."}}})G47";
static const char* kTqStream2 =
    R"G47({"data": {"stream": {"url": "6202570652002"}}})G47";

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static bool ends_with(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() &&
           s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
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
        // manifests (shared)
        if (starts_with(url, "https://cdn.example.com/") &&
            contains(url, ".m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/") &&
            ends_with(url, ".mpd"))
            return FetchResult{kMpd, url};
        if (starts_with(url, "https://cdn.example.com/tvp/video.ism/manifest"))
            return FetchResult{kIsm, url};
        if (starts_with(url, "https://cdn.example.com/tvp/manifest.f4m"))
            return FetchResult{kF4m, url};
        // rtve
        if (starts_with(url, "http://www.rtve.es/api/videos/")) {
            if (contains(url, "/9990001/"))
                return FetchResult{kRtveMetadataDespu, url};
            return FetchResult{kRtveMetadata, url};
        }
        if (starts_with(url, "https://www.rtve.es/api/audios/"))
            return FetchResult{kRtveAudioMetadata, url};
        if (starts_with(url, "https://api2.rtve.es/api/videos/"))
            return FetchResult{kRtveSubtitles, url};
        if (contains(url, "/ztnr/movil/thumbnail/")) {
            if (contains(url, "/default/")) return std::nullopt;
            if (contains(url, "/audios/"))
                return FetchResult{kRtvePngAudio, url};
            if (contains(url, "/1694255.png"))
                return FetchResult{kRtvePngLive, url};
            return FetchResult{kRtvePngVideo, url};
        }
        if (starts_with(url, "http://www.rtve.es/directo/") ||
            contains(url, "/play/videos/directo/"))
            return FetchResult{kRtveLivePage, url};
        if (starts_with(url, "https://www.rtve.es/television/")) {
            if (contains(url, "/299020.shtml"))
                return FetchResult{kRtveTelevisionPage, url};
            return FetchResult{kRtveTelevisionNonePage, url};
        }
        if (starts_with(url, "https://www.rtve.es/api/programas/")) {
            if (contains(url, "page=2"))
                return FetchResult{kRtveProgramPage2, url};
            return FetchResult{kRtveProgramPage1, url};
        }
        if (starts_with(url, "https://www.rtve.es/play/videos/saber-vivir"))
            return FetchResult{kRtveProgramPage, url};
        // tvp
        if (starts_with(url, "https://www.tvp.pl/sess/TVPlayer2/api.php")) {
            std::string payload = kTvpEmbedContent;
            if (contains(url, "id=900001"))
                payload =
                    "null,[{\"desc\": \"Obiekt wymaga płatności\"}]";
            else if (contains(url, "id=900002"))
                payload = "null,[{\"desc\": \"Something broke\"}]";
            else if (contains(url, "id=900003"))
                payload = kTvpEmbedGeoContent;
            else if (contains(url, "id=900004"))
                payload = kTvpEmbedLiveContent;
            else if (contains(url, "id=194536"))
                payload = kTvpEmbedVodContent;
            // 15 + len(callback) prefix chars, 3 suffix chars
            return FetchResult{std::string(15, 'x') + "tvp_callback" +
                                   payload + ");}",
                               url};
        }
        if (starts_with(url, "https://stream.tvp.pl/"))
            return FetchResult{kTvpStreamPage, url};
        if (starts_with(url, "https://vod.tvp.pl/api/products/")) {
            // Oracle returns a 404 body; the fetcher has no status, so
            // this simulates the HTTP failure (see tvp_vod_call_api).
            if (contains(url, "/vods/999999")) return std::nullopt;
            std::string path = url.substr(0, url.find('?'));
            if (ends_with(path, "/seasons/1/episodes"))
                return FetchResult{kTvpVodEpisodes1, url};
            if (ends_with(path, "/seasons/2/episodes"))
                return FetchResult{kTvpVodEpisodes2, url};
            if (ends_with(path, "/seasons"))
                return FetchResult{kTvpVodSeasons, url};
            if (contains(url, "/vods/serials/"))
                return FetchResult{kTvpVodSeriesMeta, url};
            if (contains(url, "/videos/playlist"))
                return FetchResult{kTvpVodPlaylist, url};
            if (contains(url, "/lives/"))
                return FetchResult{kTvpVodLive, url};
            return FetchResult{kTvpVodVideo, url};
        }
        if (starts_with(url, "https://wiadomosci.tvp.pl/50725617"))
            return FetchResult{kTvpClassicPage, url};
        if (starts_with(url, "https://abc.tvp.pl/48636269"))
            return FetchResult{kTvpAbcPage, url};
        if (starts_with(url, "https://warszawa.tvp.pl/25804446"))
            return FetchResult{kTvpVueVideoPage, url};
        if (starts_with(url, "https://opole.tvp.pl/9660819")) {
            if (contains(url, "page=3"))
                return FetchResult{kTvpVueWebsitePage3, url};
            if (contains(url, "page=2"))
                return FetchResult{kTvpVueWebsitePage2, url};
            return FetchResult{kTvpVueWebsitePage1, url};
        }
        if (starts_with(url, "https://vod.tvp.pl/48463890")) {
            return FetchResult{
                "<html></html>",
                "https://vod.tvp.pl/seriale,18/ranczo-odcinki,316445"};
        }
        // telequebec
        if (starts_with(url,
                        "https://mnmedias.api.telequebec.tv/api/v3/media/"))
            return FetchResult{kTqMedia, url};
        if (starts_with(url, "https://squat.api.telequebec.tv/v1/videos/"))
            return FetchResult{kTqSquat, url};
        if (contains(url, "telequebec.tv/emissions/") ||
            starts_with(url, "http://www.telequebec.tv/"))
            return FetchResult{kTqEmissionPage, url};
        if (starts_with(
                url,
                "http://beacon.playback.api.brightcove.com/telequebec/api/"
                "assets/")) {
            if (contains(url, "/streams/")) {
                if (contains(url, "31111/"))
                    return FetchResult{kTqStream2, url};
                return FetchResult{kTqStream, url};
            }
            std::string path = url.substr(0, url.find('?'));
            if (ends_with(path, "/31111")) return FetchResult{kTqAsset2, url};
            return FetchResult{kTqAsset, url};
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
static bool boolf(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return f && f->is_bool() && f->as_bool();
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
static std::string entry_str(const Value& v, size_t i, const char* key) {
    const Value* f = v.find("entries");
    if (!f || !f->is_array() || i >= f->as_array().size()) return "\x01";
    return strf(f->as_array()[i], key);
}
static double entry_num(const Value& v, size_t i, const char* key) {
    const Value* f = v.find("entries");
    if (!f || !f->is_array() || i >= f->as_array().size()) return -1;
    return numf(f->as_array()[i], key);
}
static std::string fmt_id(const Value& v, size_t i) {
    const Value* f = v.find("formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return "\x01";
    return strf(f->as_array()[i], "format_id");
}
static std::string fmt_str(const Value& v, size_t i, const char* key) {
    const Value* f = v.find("formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return "\x01";
    return strf(f->as_array()[i], key);
}
static double fmt_num(const Value& v, size_t i, const char* key) {
    const Value* f = v.find("formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return -1;
    return numf(f->as_array()[i], key);
}
static size_t sub_size(const Value& v, const char* lang) {
    const Value* f = v.find("subtitles");
    if (!f || !f->is_object()) return 0;
    const Value* arr = f->find(lang);
    return (arr && arr->is_array()) ? arr->as_array().size() : 0;
}
static std::string sub_url(const Value& v, const char* lang, size_t i) {
    const Value* f = v.find("subtitles");
    if (!f || !f->is_object()) return "\x01";
    const Value* arr = f->find(lang);
    if (!arr || !arr->is_array() || i >= arr->as_array().size())
        return "\x01";
    return strf(arr->as_array()[i], "url");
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
    std::vector<std::shared_ptr<InfoExtractor>> ies;
    register_final47_extractors(ies);
    CHECK_EQ(ies.size(), 15);
    CHECK_EQ(ies[0]->ie_key(), "RTVELive");
    CHECK_EQ(ies[1]->ie_key(), "RTVEALaCarta");
    CHECK_EQ(ies[4]->ie_key(), "RTVEProgram");
    CHECK_EQ(ies[5]->ie_key(), "TVPVODSeries");
    CHECK_EQ(ies[9]->ie_key(), "TVP");
    CHECK_EQ(ies[10]->ie_key(), "TeleQuebecLive");
    CHECK_EQ(ies[14]->ie_key(), "TeleQuebecEmission");
    auto suitable_key = [&](const std::string& url) {
        for (const auto& ie : ies)
            if (ie->suitable(url)) return ie->ie_key();
        return std::string();
    };
    // TeleQuebec also exists in tarball group65, which wins dispatch
    // in the integrated registry; exercise this file's implementation
    // directly through the registration list.
    auto extract_telequebec = [&](const std::string& url) {
        for (const auto& ie : ies)
            if (ie->suitable(url) &&
                ie->ie_key().rfind("TeleQuebec", 0) == 0)
                return ie->real_extract(url, ctx);
        throw std::runtime_error("no TeleQuebec extractor");
    };
    // only_matching URLs from the upstream _TESTS
    CHECK_EQ(suitable_key("http://www.rtve.es/m/alacarta/videos/cuentame/"
                          "capitulo/2969138/?media=tve"),
             "RTVEALaCarta");
    CHECK_EQ(suitable_key("http://www.rtve.es/filmoteca/no-do/not-1/"
                          "1465256/"),
             "RTVEALaCarta");
    CHECK_EQ(suitable_key("http://www.rtve.es/play/videos/directo/"
                          "canales-lineales/la-1/"),
             "RTVELive");
    CHECK_EQ(suitable_key("https://www.rtve.es/play/videos/saber-vivir/"),
             "RTVEProgram");
    CHECK_EQ(suitable_key("http://vod.tvp.pl/seriale/obyczajowe/na-sygnale/"
                          "sezon-2-27-/odc-39/17834272"),
             "TVP");
    CHECK_EQ(suitable_key("https://tvpworld.com/48583640/tescos-polish"),
             "TVP");
    // Upstream (?!\d+/) path guard: first numeric segment is the id.
    CHECK_EQ(ies[9]->match_id("https://www.tvp.pl/123/456").value_or(""),
             "123");
    CHECK_EQ(ies[9]->match_id("https://www.tvp.pl/foo123/bar/456")
                 .value_or(""),
             "456");
    CHECK_EQ(suitable_key("https://www.tvpparlament.pl/retransmisje-vod/"
                          "inne/wizyta/48857277"),
             "TVP");
    CHECK_EQ(suitable_key("tvpstream:39821455"), "TVPStream");
    CHECK_EQ(suitable_key("tvpstream:"), "TVPStream");
    CHECK_EQ(suitable_key("https://tvpstream.vod.tvp.pl/"), "TVPStream");
    CHECK_EQ(suitable_key("https://tvp.info/sess/TVPlayer2/embed.php?"
                          "ID=50595757"),
             "TVPEmbed");
    CHECK_EQ(suitable_key("https://www.tvp.pl/shared/details.php?"
                          "copy_id=52205981&object_id=52204505"),
             "TVPEmbed");
    CHECK_EQ(suitable_key("https://vod.tvp.pl/informacje-i-publicystyka,205/"
                          "konskie-odcinki,2028435/odcinek--1,S01E-1,2028419"),
             "TVPVODVideo");
    CHECK_EQ(suitable_key("https://vod.tvp.pl/seriale,18/ranczo-odcinki,"
                          "316445"),
             "TVPVODSeries");
    CHECK_EQ(suitable_key("http://zonevideo.telequebec.tv/media/30261"),
             "TeleQuebec");
    CHECK_EQ(suitable_key("https://coucou.telequebec.tv/videos/41788/x"),
             "TeleQuebec");
    CHECK_EQ(suitable_key("http://www.telequebec.tv/masha-et-michka/epi059"),
             "TeleQuebecEmission");
    CHECK_EQ(suitable_key("https://video.telequebec.tv/player-live/28527"),
             "TeleQuebecVideo");

    // ---- rtve ----
    {
        auto info = extract_url(
            "https://www.rtve.es/play/videos/saber-vivir/07-07-24/16177116/",
            ctx);
        CHECK_EQ(strf(info, "id"), "16177116");
        CHECK_EQ(strf(info, "title"), "Saber vivir - 07/07/24");
        CHECK_EQ(strf(info, "alt_title"), "Alt title");
        CHECK_EQ(strf(info, "description"), "Episode description.");
        CHECK_NEAR(numf(info, "duration"), 2162.68, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1720355400, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1720429200, 0.001);
        CHECK_NEAR(numf(info, "modified_timestamp"), 1720520130, 0.001);
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://img2.rtve.es/v/saber_16177116.png");
        CHECK_EQ(strf(info, "series"), "Saber vivir");
        CHECK(!boolf(info, "is_live"));
        CHECK(info.find("_old_archive_ids") &&
              info.find("_old_archive_ids")->is_null());
        CHECK_EQ(arr_size(info, "formats"), 5);
        CHECK_EQ(fmt_id(info, 0), "HD_FULL");
        CHECK_NEAR(fmt_num(info, 0, "quality"), 4, 0.001);
        CHECK_EQ(fmt_str(info, 0, "url"),
                 "https://cdn.example.com/rtve/video.mp4");
        CHECK_EQ(fmt_id(info, 1), "hls-800");
        CHECK_EQ(fmt_id(info, 2), "hls-2500");
        CHECK_EQ(fmt_id(info, 3), "dash-v720");
        CHECK_EQ(fmt_id(info, 4), "dash-v360");
        CHECK_EQ(sub_size(info, "es"), 0);
    }
    {
        Value params = Value::object({});
        params.set("writesubtitles", Value(true));
        auto sctx = ctx_for(params);
        auto info = extract_url(
            "https://www.rtve.es/play/videos/saber-vivir/07-07-24/16177116/",
            sctx);
        CHECK_EQ(sub_size(info, "es"), 2);
        CHECK_EQ(sub_url(info, "es", 0),
                 "https://cdn.example.com/rtve/es.vtt");
        CHECK_EQ(sub_url(info, "es", 1),
                 "https://cdn.example.com/rtve/default.vtt");
        CHECK_EQ(sub_size(info, "en"), 1);
    }
    {
        auto info = extract_url(
            "https://www.rtve.es/infantil/serie/agus/video/gusano/7048976/",
            ctx);
        CHECK_EQ(strf(info, "id"), "7048976");
        CHECK_EQ(arr_size(info, "_old_archive_ids"), 1);
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0),
                 "rtveinfantil 7048976");
    }
    {
        std::string msg = error_msg([&] {
            return extract_url(
                "https://www.rtve.es/play/videos/saber-vivir/gone/9990001/",
                ctx);
        });
        CHECK_EQ(msg, "The video is no longer available");
    }
    {
        auto info = extract_url(
            "https://www.rtve.es/play/audios/en-radio-3/ignatius-farray/"
            "5791165/",
            ctx);
        CHECK_EQ(strf(info, "id"), "5791165");
        CHECK_EQ(strf(info, "title"), "Ignatius Farray");
        CHECK_EQ(strf(info, "series"), "En Radio 3");
        CHECK_NEAR(numf(info, "duration"), 3559.559, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1613203200, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_id(info, 0), "Media");
        CHECK_NEAR(fmt_num(info, 0, "quality"), 0, 0.001);
        CHECK_EQ(fmt_str(info, 0, "url"),
                 "https://cdn.example.com/rtve/audio.mp3");
    }
    {
        auto info = extract_url("http://www.rtve.es/directo/la-1/", ctx);
        CHECK_EQ(strf(info, "id"), "la-1");
        CHECK_EQ(strf(info, "title"), "La 1 en directo | RTVE");
        CHECK_EQ(strf(info, "description"), "Live description.");
        CHECK_NEAR(numf(info, "timestamp"), 1720355400, 0.001);
        CHECK(boolf(info, "is_live"));
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
    }
    {
        auto info = extract_url(
            "https://www.rtve.es/television/20091103/video/299020.shtml",
            ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "ie_key"), "RTVEALaCarta");
        CHECK_EQ(strf(info, "url"),
                 "https://www.rtve.es/play/videos/el-coro/clase/572515/");
        std::string msg = error_msg([&] {
            return extract_url(
                "https://www.rtve.es/television/20091103/video/111111.shtml",
                ctx);
        });
        CHECK_EQ(msg, "The webpage doesn't contain any video");
    }
    {
        auto info =
            extract_url("https://www.rtve.es/play/videos/saber-vivir/", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "111570");
        CHECK_EQ(strf(info, "title"), "Saber vivir - Programa | RTVE Play");
        // InAdvancePagedList iteration stops after the short first page
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "_type"), "url_transparent");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "RTVEALaCarta");
        CHECK_EQ(entry_str(info, 0, "title"), "Saber vivir - 07/07/24");
        CHECK_EQ(entry_str(info, 0, "description"), "First episode.");
        CHECK_NEAR(entry_num(info, 0, "duration"), 2162.68, 0.001);
        // upstream traverse alternatives quirk: series is the title
        CHECK_EQ(entry_str(info, 0, "series"), "Episode title");
        CHECK_NEAR(entry_num(info, 0, "season_number"), 3, 0.001);
        CHECK_EQ(entry_str(info, 0, "season"), "Temporada 3");
        CHECK_NEAR(entry_num(info, 0, "episode_number"), 12, 0.001);
        CHECK_EQ(entry_str(info, 0, "episode"), "Episode title");
        CHECK_EQ(entry_str(info, 0, "thumbnail"),
                 "https://img2.rtve.es/v/saber_16177116.png");
    }

    // ---- tvp ----
    {
        auto info =
            extract_url("https://wiadomosci.tvp.pl/50725617/dzieci", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "url"), "tvp:50725617");
        CHECK_EQ(strf(info, "ie_key"), "TVPEmbed");
        CHECK_EQ(strf(info, "description"), "Classic description.");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/tvp/classic.jpg");
    }
    {
        auto info =
            extract_url("https://abc.tvp.pl/48636269/zubry-odc-124", ctx);
        CHECK_EQ(strf(info, "url"), "tvp:48320456");
        CHECK_EQ(strf(info, "description"), "ABC description.");
        CHECK(info.find("thumbnail") && info.find("thumbnail")->is_null());
    }
    {
        auto info =
            extract_url("https://warszawa.tvp.pl/25804446/studio-yayo", ctx);
        CHECK_EQ(strf(info, "id"), "25804446");
        CHECK_EQ(strf(info, "url"), "tvp:25804446");
        CHECK_EQ(strf(info, "title"), "Studio Yayo");
        CHECK_EQ(strf(info, "description"), "Vue lead.");
        CHECK_NEAR(numf(info, "timestamp"), 1466075700, 0.001);
        CHECK_NEAR(numf(info, "duration"), 20, 0.001);
        CHECK_EQ(arr_size(info, "thumbnails"), 2);
    }
    {
        auto info =
            extract_url("https://opole.tvp.pl/9660819/rozmowa-dnia", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "9660819");
        CHECK_EQ(strf(info, "title"), "Rozmowa dnia");
        CHECK_EQ(strf(info, "description"), "Od poniedzialku do piatku");
        CHECK_EQ(arr_size(info, "entries"), 4);
        CHECK_EQ(entry_str(info, 0, "id"), "1001");
        CHECK_EQ(entry_str(info, 0, "title"), "Latest");
        CHECK_EQ(entry_str(info, 1, "id"), "1002");
        CHECK_EQ(entry_str(info, 2, "ie_key"), "TVP");
        CHECK_EQ(entry_str(info, 2, "url"),
                 "https://opole.tvp.pl/9660819/rozmowa-dnia");
        CHECK_EQ(entry_str(info, 3, "id"), "1003");
    }
    {
        auto info =
            extract_url("https://vod.tvp.pl/48463890/wadowickie", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "id"), "48463890");
        CHECK_EQ(strf(info, "ie_key"), "TVPVODSeries");
        CHECK_EQ(strf(info, "url"),
                 "https://vod.tvp.pl/seriale,18/ranczo-odcinki,316445");
    }
    {
        auto info =
            extract_url("https://stream.tvp.pl/?channel_id=56969941", ctx);
        CHECK_EQ(strf(info, "id"), "56969941");
        CHECK_EQ(strf(info, "url"), "tvp:56970000");
        CHECK_EQ(strf(info, "title"), "TVP1 live");
        CHECK_EQ(strf(info, "alt_title"), "TVP1");
        CHECK(boolf(info, "is_live"));
        CHECK_EQ(strf(info, "ie_key"), "TVPEmbed");
    }
    {
        auto info = extract_url("tvpstream:", ctx);
        CHECK_NEAR(numf(info, "id"), 1455, 0.001);
        CHECK_EQ(strf(info, "url"), "tvp:39821455");
        CHECK_EQ(strf(info, "title"), "Live audition");
        CHECK_EQ(strf(info, "alt_title"), "TVP Info");
    }
    {
        auto info = extract_url("tvp:51247504", ctx);
        CHECK_EQ(strf(info, "id"), "51247504");
        CHECK_EQ(strf(info, "title"), "Embed subtitle");
        CHECK_EQ(strf(info, "description"), "Embed description.");
        CHECK_NEAR(numf(info, "age_limit"), 12, 0.001);
        CHECK_NEAR(numf(info, "duration"), 2652, 0.001);
        CHECK(!boolf(info, "is_live"));
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
        CHECK_EQ(arr_size(info, "formats"), 10);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_id(info, 2), "dash-v720");
        CHECK_EQ(fmt_id(info, 4), "hds-800");
        CHECK_EQ(fmt_id(info, 6), "mss-video-1500");
        CHECK_EQ(fmt_id(info, 8), "mss-audio-128");
        CHECK_EQ(fmt_id(info, 9), "direct");
        CHECK_EQ(fmt_str(info, 9, "ext"), "mp4");
        CHECK_NEAR(fmt_num(info, 9, "fps"), 25, 0.001);
        CHECK_NEAR(fmt_num(info, 9, "tbr"), 2500, 0.001);
        CHECK_NEAR(fmt_num(info, 9, "width"), 1280, 0.001);
        CHECK_EQ(sub_size(info, "pl"), 1);
        CHECK_EQ(sub_url(info, "pl", 0),
                 "https://cdn.example.com/tvp/pl.vtt");
        CHECK_EQ(sub_size(info, "en"), 1);
    }
    {
        auto info = extract_url("tvp:194536", ctx);
        CHECK_EQ(strf(info, "title"), "Czas honoru, odc. 13");
        CHECK_EQ(strf(info, "series"), "Czas honoru");
        CHECK_EQ(strf(info, "season"), "sezon 1");
        CHECK_NEAR(numf(info, "episode_number"), 13, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 0, 0.001);
        CHECK_EQ(strf(info, "description"), "VOD embed description.");
        CHECK_EQ(arr_size(info, "formats"), 1);
    }
    {
        auto info = extract_url("tvp:900004", ctx);
        CHECK(boolf(info, "is_live"));
        CHECK(info.find("duration") && info.find("duration")->is_null());
        // live mpd is skipped, only hls formats remain
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "hls");
    }
    {
        std::string msg =
            error_msg([&] { return extract_url("tvp:900003", ctx); });
        CHECK(contains(msg, "geo restriction"));
        msg = error_msg([&] { return extract_url("tvp:900001", ctx); });
        CHECK_EQ(msg,
                 "Video requires payment and log-in, but log-in is not "
                 "implemented");
        msg = error_msg([&] { return extract_url("tvp:900002", ctx); });
        CHECK_EQ(msg, "Something broke");
    }
    {
        auto info = extract_url(
            "https://vod.tvp.pl/dla-dzieci,24/laboratorium-odcinki,309338/"
            "odcinek-24,S01E24,311357",
            ctx);
        CHECK_EQ(strf(info, "id"), "311357");
        CHECK_EQ(strf(info, "title"), "Tusze termiczne");
        CHECK_EQ(strf(info, "description"), "VOD description.");
        CHECK_NEAR(numf(info, "age_limit"), 0, 0.001);
        CHECK_NEAR(numf(info, "duration"), 300, 0.001);
        CHECK_NEAR(numf(info, "episode_number"), 24, 0.001);
        CHECK_EQ(strf(info, "series"), "Laboratorium alchemika");
        CHECK_EQ(arr_size(info, "thumbnails"), 2);
        CHECK(!boolf(info, "is_live"));
        CHECK_EQ(arr_size(info, "formats"), 4);
        CHECK_EQ(fmt_id(info, 0), "800");
        CHECK_EQ(fmt_id(info, 2), "v720");
        CHECK_EQ(sub_size(info, "pl"), 1);
        CHECK_EQ(sub_size(info, "und"), 1);
        CHECK_EQ(sub_url(info, "und", 0),
                 "https://cdn.example.com/tvp/vod-und.ttml");
    }
    {
        auto info =
            extract_url("https://vod.tvp.pl/live,1/tvp-world,399731", ctx);
        CHECK_EQ(strf(info, "id"), "399731");
        CHECK_EQ(strf(info, "title"), "TVP WORLD");
        CHECK(boolf(info, "is_live"));
        CHECK(info.find("description") &&
              info.find("description")->is_null());
    }
    {
        auto info = extract_url(
            "https://vod.tvp.pl/seriale,18/ranczo-odcinki,316445", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "316445");
        CHECK_EQ(strf(info, "title"), "Ranczo");
        CHECK_NEAR(numf(info, "age_limit"), 12, 0.001);
        CHECK_EQ(arr_size(info, "categories"), 1);
        CHECK_EQ(arr_str(info, "categories", 0), "seriale");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "_type"), "url");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "TVPVODVideo");
        CHECK_EQ(entry_str(info, 0, "id"), "400001");
        CHECK_EQ(entry_str(info, 0, "title"), "Episode 1");
        CHECK_EQ(entry_str(info, 0, "series"), "Ranczo");
        CHECK_EQ(entry_str(info, 1, "id"), "400101");
        CHECK_EQ(entry_str(info, 1, "description"), "Second season.");
    }
    {
        // Deviation: oracle raises 'Woronicza said: NOT_FOUND (HTTP
        // 404)'; the fetcher has no status, so this is a generic
        // download failure here.
        std::string msg = error_msg([&] {
            return extract_url("https://vod.tvp.pl/filmy,163/gone,999999",
                               ctx);
        });
        CHECK(!msg.empty());
    }

    // ---- telequebec ----
    {
        auto info = extract_telequebec(
            "https://zonevideo.telequebec.tv/media/37578/un-petit-choc");
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "ie_key"), "BrightcoveNew");
        CHECK_EQ(strf(info, "url"),
                 "http://players.brightcove.net/6150020952001/22gPKdt7f_"
                 "default/index.html?videoId=6155972771001#"
                 "__youtubedl_smuggle=%7B%22geo_countries%22%3A+%5B%22CA%22%"
                 "5D%7D");
        CHECK_EQ(strf(info, "description"), "Long description.");
        CHECK_EQ(strf(info, "series"), "Series title");
        CHECK_EQ(strf(info, "season"), "Saison 2");
        CHECK_NEAR(numf(info, "season_number"), 2, 0.001);
        CHECK_EQ(strf(info, "episode"), "Episode title");
        CHECK_NEAR(numf(info, "episode_number"), 5, 0.001);
    }
    {
        auto info =
            extract_telequebec("https://squat.telequebec.tv/videos/9314");
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "ie_key"), "TeleQuebec");
        CHECK_EQ(strf(info, "url"),
                 "http://zonevideo.telequebec.tv/media/9314001");
        CHECK_NEAR(numf(info, "id"), 9314001, 0.001);
        CHECK_EQ(strf(info, "title"), "Poupeflekta");
        CHECK_EQ(strf(info, "description"), "Squat description.");
        CHECK_NEAR(numf(info, "timestamp"), 1569024000, 0.001);
        CHECK_EQ(strf(info, "series"), "Miraculous");
        CHECK_EQ(strf(info, "season"), "Saison 3");
        CHECK_NEAR(numf(info, "season_number"), 3, 0.001);
        CHECK_NEAR(numf(info, "episode_number"), 57, 0.001);
    }
    {
        auto info = extract_telequebec(
            "http://lindicemcsween.telequebec.tv/emissions/100430013/"
            "des-soins");
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "ie_key"), "TeleQuebec");
        CHECK_EQ(strf(info, "url"),
                 "http://zonevideo.telequebec.tv/media/55267");
    }
    {
        auto info =
            extract_url("http://zonevideo.telequebec.tv/endirect/", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "ie_key"), "BrightcoveNew");
        CHECK(contains(strf(info, "url"), "skCsmi2Uw_default"));
        CHECK(contains(strf(info, "url"), "videoId=6159095684001"));
    }
    {
        auto info = extract_url(
            "https://video.telequebec.tv/player/31110/stream", ctx);
        CHECK_EQ(strf(info, "ie_key"), "BrightcoveNew");
        CHECK(contains(strf(info, "url"),
                       "6101674910001/default_default/index.html?"
                       "videoId=6202570652001"));
        CHECK_EQ(strf(info, "description"), "Long asset description.");
        CHECK_EQ(strf(info, "series"), "Asset series");
        CHECK_NEAR(numf(info, "season_number"), 1, 0.001);
        CHECK_EQ(strf(info, "episode"), "Asset episode");
        CHECK_NEAR(numf(info, "episode_number"), 3, 0.001);
    }
    {
        auto info = extract_url(
            "https://video.telequebec.tv/player-live/31111", ctx);
        CHECK(contains(strf(info, "url"),
                       "6101674910001/default_default/index.html?"
                       "videoId=6202570652002"));
        CHECK_EQ(strf(info, "description"), "Only short.");
        CHECK(info.find("series") && info.find("series")->is_null());
        CHECK(info.find("episode_number") &&
              info.find("episode_number")->is_null());
    }

    return test_finish("test_extractors_group47");
}
