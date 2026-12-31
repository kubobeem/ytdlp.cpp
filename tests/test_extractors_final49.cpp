// Tests for src/extractors_group49.cpp (tunein / viu / arte / bandcamp).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group49.py; expected values are from its output.
#include "extractor_base.hpp"
#include "extractors_final49.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "test_common.hpp"
#include "utils_errors.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G49(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G49";
static const char* kM3u8Subs = R"G49(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="French MAL",LANGUAGE="fr",URI="subs_fr_MAL.vtt"
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="French VO",LANGUAGE="fr",URI="subs_fr_VO.vtt"
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="French plain",LANGUAGE="fr",URI="subs_fr_plain.vtt"
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2",SUBTITLES="subs"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",SUBTITLES="subs"
high.m3u8
)G49";

// ---- tunein ----
static const char* kTuneinStreamsStation = R"G49({"body": [{"url": "https://cdn.example.com/tunein/station.mp3", "media_type": "mp3", "bitrate": 128}, {"url": "//cdn.example.com/tunein/station.aac", "media_type": "aac", "bitrate": "64"}, {"url": "https://cdn.example.com/tunein/master.m3u8", "media_type": "hls", "bitrate": 0}, {"url": "not a url", "media_type": "mp3", "bitrate": 32}, {"media_type": "mp3", "bitrate": 16}]})G49";
static const char* kTuneinStation = R"G49({"Item": {"Title": "Jazz <b>24</b>", "Subtitle": "World Class Jazz", "Actions": {"Follow": {"FollowerCount": "12345"}, "Play": {"IsLive": true}}, "Description": "<p>All jazz.</p>", "Properties": {"Location": {"DisplayName": "Seattle-Tacoma, US"}}, "Image": "https://cdn.example.com/tunein/station.jpg"}})G49";
static const char* kTuneinPodcast = R"G49({"Item": {"Title": "Lex Fridman Podcast"}})G49";
static const char* kTuneinContents = R"G49({"Items": [{"GuideId": "t111"}, {"GuideId": "t222"}, {"GuideId": 333}, {"Other": "x"}, {"GuideId": ""}]})G49";
static const char* kTuneinStreamsEpisode = R"G49({"body": [{"url": "https://cdn.example.com/tunein/episode.mp3", "media_type": "mp3", "bitrate": 96}]})G49";
static const char* kTuneinEpisode = R"G49({"Item": {"Title": "Episode <i>Title</i>", "Subtitle": "Technology Podcasts &gt;", "Properties": {"ParentProgram": {"Hosts": "Host One; Host Two ;"}}, "Description": "Episode description.", "Actions": {"Play": {"Duration": "8330", "PublishTime": "2023-01-11T14:42:51Z"}}, "Image": "https://cdn.example.com/tunein/episode.jpg"}})G49";

// ---- viu ----
static const char* kViuClip = R"G49({"response": {"status": "success", "item": [{"title": "Citizen Khan - Ep 1", "description": "Viu description.", "moviealbumshowname": "Citizen Khan", "episodeno": "1", "duration": "1500", "urlpathd": "https://cdn.example.com/viu", "urlpath": "https://cdn.example.com/viu-alt", "tdirforwhole": "dir1", "jwhlsfile": "master.m3u8", "href": "https://cdn.example.com/viu/href.m3u8", "subtitle_en_vtt": "https://cdn.example.com/viu/en.vtt", "subtitle_ja_srt": "https://cdn.example.com/viu/ja.srt", "subtitle_bad": "https://cdn.example.com/viu/bad"}]}})G49";
static const char* kViuClipHref = R"G49({"response": {"status": "success", "item": [{"title": "Href Episode", "href": "https://cdn.example.com/viu/href.m3u8"}]}})G49";
static const char* kViuError = R"G49({"response": {"status": "fail", "message": "Something broke"}})G49";
static const char* kViuPlaylist = R"G49({"response": {"status": "success", "container": {"title": "The Good Wife", "item": [{"id": 111}, {"id": "222"}, {"title": "no id"}, {"id": 0}]}}})G49";
static const char* kViuOttProduct = R"G49({"data": {"current_product": {"series_id": 23807, "ccs_product_id": "ccs123", "synopsis": "  A New Beginning  ", "description": "OTT description.", "number": "3", "time_duration": "3600", "cover_image_url": "https://cdn.example.com/viu/cover.jpg", "subtitle": [{"name": "en", "url": "https://cdn.example.com/viu/ott-en.srt", "second_subtitle_url": "https://cdn.example.com/viu/ott-en-ost.srt"}, {"url": "https://cdn.example.com/viu/ott-und.srt"}, {"name": "ja"}]}, "series": {"name": "OTT Series", "description": "Series description.", "product": [{"product_id": 3422, "number": "2", "synopsis": " Second "}, {"product_id": 3421, "number": "1", "synopsis": " First "}, {"number": "3", "synopsis": "No id"}]}}})G49";
static const char* kViuOttProductPreview = R"G49({"data": {"current_product": {"series_id": null, "ccs_product_id": "ccs_preview", "synopsis": "  A New Beginning  ", "description": "OTT description.", "number": "3", "time_duration": "3600", "cover_image_url": "https://cdn.example.com/viu/cover.jpg", "subtitle": [{"name": "en", "url": "https://cdn.example.com/viu/ott-en.srt", "second_subtitle_url": "https://cdn.example.com/viu/ott-en-ost.srt"}, {"url": "https://cdn.example.com/viu/ott-und.srt"}, {"name": "ja"}]}, "series": {"name": "OTT Series", "description": "Series description.", "product": []}}})G49";
static const char* kViuOttProductLogin = R"G49({"data": {"current_product": {"series_id": null, "ccs_product_id": "ccs_login", "synopsis": "  A New Beginning  ", "description": "OTT description.", "number": "3", "time_duration": "3600", "cover_image_url": "https://cdn.example.com/viu/cover.jpg", "subtitle": []}, "series": {"name": "OTT Series"}}})G49";
static const char* kViuOttGeo = R"G49({"data": {"current_product": null}})G49";
static const char* kViuOttToken = R"G49({"token": "fake-ott-token"})G49";
static const char* kViuOttPlayback = R"G49({"status": {"code": 0, "message": "ok"}, "data": {"stream": {"url": {"s720p": "https://cdn.example.com/viu/720.mp4?tok=1", "s360p": "https://cdn.example.com/viu/360.mp4"}, "size": {"s720p": 123456, "s360p": "65432"}, "duration": "3599"}}})G49";
static const char* kViuOttPlaybackError = R"G49({"status": {"code": 1001, "message": "VIP only"}, "data": {}})G49";
static const char* kViuOttPlaybackPreview = R"G49({"status": {"code": 0, "message": "ok"}, "data": {"stream": {"url": {"s480p": "https://cdn.example.com/viu/480.mp4?duration=180&x=1"}, "size": {}, "duration": 180}}})G49";
static const char* kViuIndoPage = R"G49(<html><head>
<script type="application/ld+json">{"@type": "WebPage", "name": "Ignore me"}</script>
<script type="application/ld+json">{"@type": "TVEpisode", "name": "LD Episode", "description": "LD description.", "image": {"url": "https://cdn.example.com/viu/indo.jpg"}, "dateCreated": "2021-01-01", "episodeNumber": 793, "actor": [{"name": "Actor One"}, {"name": "Actor Two"}]}</script>
</head><body><script>
window.__INITIAL_STATE__ = {"content": {"clipDetails": {"title": "Indo Title", "description": "Indo description.", "duration": 1476, "episode_no": "793", "internal_age_rating": "teens", "subtitle_en_vtt": "https://cdn.example.com/viu/indo-en.vtt", "subtitle_id_srt": "https://cdn.example.com/viu/indo-id.srt"}}};
</script></body></html>)G49";
static const char* kViuIndoIdentity = R"G49({"token": "fake-indo-token"})G49";
static const char* kViuIndoDrm = R"G49({"playUrl": "https://cdn.example.com/viu/indo-master.m3u8"})G49";

// ---- arte ----
static const char* kArteConfig = R"G49({"data": {"attributes": {"restriction": {"geoblocking": {"restrictedArea": false, "code": "SAT"}}, "rights": {"begin": "2024-04-24T00:00:00Z"}, "live": false, "streams": [{"protocol": "HLS", "url": "https://cdn.example.com/arte/cc/master.m3u8", "versions": [{"shortLabel": "cc", "label": "CC version", "eStat": {"ml5": "VF-STF"}}]}, {"protocol": "HLS", "url": "https://cdn.example.com/arte/main.m3u8", "versions": [{"shortLabel": "VO", "label": "Original", "eStat": {"ml5": "VOE[ANG]"}}]}, {"protocol": "HTTPS", "url": "https://cdn.example.com/arte/prog.mp4", "versions": [{"shortLabel": "VF", "label": "French", "eStat": {"ml5": "VF"}}]}, {"protocol": "RTMP", "url": "rtmp://cdn.example.com/arte/stream", "versions": [{"shortLabel": "VA", "eStat": {"ml5": "VA"}}]}, {"protocol": "SMOOTH", "url": "https://cdn.example.com/arte/unknown", "versions": [{"shortLabel": "VX", "label": "Unknown", "eStat": {"ml5": "VX"}}]}], "metadata": {"providerId": "088501-000-A", "link": {"url": "https://www.arte.tv/en/videos/088501-000-A/title/"}, "title": "Arte Title", "subtitle": "Arte Subtitle", "description": "Arte description.", "duration": {"seconds": 3600}, "language": "en", "images": [{"url": "https://cdn.example.com/arte/1.jpg", "caption": "cap1"}, {"url": "not a url", "caption": "bad"}, {"url": "https://cdn.example.com/arte/2.jpg"}]}, "chapters": {"elements": [{"startTime": 0, "title": "Intro"}, {"startTime": 60, "title": "Main"}]}}}})G49";
static const char* kArteGeo = R"G49({"data": {"attributes": {"restriction": {"geoblocking": {"restrictedArea": true, "code": "DE_FR"}}, "rights": {"begin": "2024-04-24T00:00:00Z"}}}})G49";
static const char* kArteNoRights = R"G49({"data": {"attributes": {"restriction": {}, "rights": null}}})G49";
static const char* kArtePlaylistSeasons = R"G49({"programs": [{"title": "Twin Peaks", "shortDescription": "Playlist description.", "children": [{"catalogType": "SEASON", "programId": "RC-027513-S1"}, {"catalogType": "OTHER", "programId": "RC-999999"}, {"catalogType": "SEASON", "programId": "RC-027513-S2"}], "videos": []}]})G49";
static const char* kArteSeason1 = R"G49({"data": {"attributes": {"items": [{"providerId": "111111-000-A", "link": {"url": "https://www.arte.tv/de/videos/111111-000-A/ep1/"}, "title": "Episode 1", "subtitle": "Sub 1", "duration": {"seconds": 2700}, "ageRating": "12"}, {"providerId": "", "link": {"url": "https://www.arte.tv/de/videos/222222-000-A/ep2/"}, "title": "Skipped"}]}}})G49";
static const char* kArteSeason2 = R"G49({"data": {"attributes": {"items": [{"providerId": "333333-000-A", "link": {"url": "https://www.arte.tv/de/videos/333333-000-A/ep3/"}, "title": "Episode 3"}]}}})G49";
static const char* kArtePlaylistShows = R"G49({"programs": [{"title": "Mini Series", "shortDescription": "Shows description.", "children": [], "videos": [{"kind": "SHOW", "url": "https://www.arte.tv/fr/videos/444444-000-A/show1/"}, {"kind": "TRAILER", "url": "https://www.arte.tv/fr/videos/555555-000-A/trailer/"}, {"kind": "SHOW", "url": "not a url"}, {"kind": "SHOW", "url": "https://www.arte.tv/fr/videos/666666-000-A/show2/"}]}]})G49";
static const char* kArteCategoryPage = R"G49(<html><head>
<title>Politics and society | ARTE</title>
<meta property="og:description" content="Category description.">
</head><body>
<a href="https://www.arte.tv/en/videos/politics-and-society/">self</a>
<a class="x" href="https://www.arte.tv/en/videos/088501-000-A/title/">video</a>
<a href='https://www.arte.tv/en/videos/RC-016954/earn-a-living/'>playlist</a>
<a href="https://www.arte.tv/en/videos/politics-and-society/sub/">category</a>
<a href="https://www.arte.tv/en/videos/088501-000-A/title/">duplicate</a>
<a href="https://www.arte.tv/fr/videos/099999-000-A/other/">other lang</a>
</body></html>)G49";

// ---- bandcamp ----
static const char* kBcTrackPage = R"G49(<html><head>
<meta property="og:image" content="https://f4.bcbits.com/img/a123_5.jpg">
<meta name="duration" content="999">
</head><body>
<div data-tralbum='{"trackinfo": [{"file": {"mp3-128": "https://cdn.example.com/bc/track.mp3", "opus-160": "//cdn.example.com/bc/track.opus", "flac-0": "not a url"}, "title": "Lanius (Battle)", "track_id": 2650410135, "track_num": 1, "duration": 260.877}], "current": {"artist": "Current Artist", "publish_date": "03 Apr 2014 00:41:31 GMT"}, "artist": "Tralbum Artist", "album_release_date": "03 Apr 2014 00:00:00 GMT", "album_publish_date": "01 Apr 2014 00:00:00 GMT"}'></div>
<div data-embed='{"artist": "Ben Prunty", "album_title": "FTL Soundtrack"}'></div>
<h3 class="albumTitle">from <a href="/album/ftl">FTL</a> by <span> <a href="/">Album Artist</a> </span></h3>
<a class="tag" href="/tag/soundtrack">soundtrack</a>
<a class="tag" href="/tag/chiptunes">chiptunes</a>
</body></html>)G49";
static const char* kBcFreePage = R"G49(<html><head><title>Free Track</title></head><body>
<div data-tralbum='{"id": 424242, "trackinfo": [], "current": {}, "freeDownloadPage": "https://freeartist.bandcamp.com/download?id=424242"}'></div>
<div data-embed='{"x": 1}'></div>
</body></html>)G49";
static const char* kBcFreeDownloadPage = R"G49(<html><body>
<div data-blob='{"digital_items": [{"title": "Free Track", "artist": "Free Artist", "thumb_url": "https://f4.bcbits.com/img/free.jpg", "downloads": {"flac": {"url": "https://cdn.example.com/bc/download/flac?id=1", "encoding_name": "flac", "description": "FLAC lossless", "size_mb": "10.5MB"}, "mp3-320": {"url": "https://cdn.example.com/bc/download/mp3?id=2", "description": "MP3 320", "size_mb": "2MB"}, "broken": {"description": "no url"}}}], "download_formats": [{"name": "flac", "file_extension": ".flac"}, {"name": "mp3-320", "file_extension": ".mp3"}]}'></div>
</body></html>)G49";
static const char* kBcAlbumPage = R"G49(<html><body>
<div data-tralbum='{"trackinfo": [{"title_link": "/track/intro", "track_id": 111, "title": "Intro", "duration": 19.335}, {"title_link": "/track/no-song", "track_id": 222, "title": "No Song"}, {"title_link": "https://other.bandcamp.com/track/ext", "id": 333, "title": "External", "duration": 10}], "current": {"title": "Jazz Format Mixtape vol.1", "about": "Album about."}}'></div>
</body></html>)G49";
static const char* kBcAlbumEmptyPage = R"G49(<html><body>
<div data-tralbum='{"trackinfo": [], "current": {}}'></div>
</body></html>)G49";
static const char* kBcWeekly = R"G49({"tracklist": {"compiledTrack": {"streamUrl": "https://cdn.example.com/bc/weekly.mp3?enc=mp3-128&x=1", "duration": "5829.77"}, "subtitle": "Bandcamp Weekly", "title": "Magic Moments", "date": "04 Apr 2017 00:00:00 GMT", "imageId": 9982549, "description": "Weekly description."}})G49";
static const char* kBcUserPage = R"G49(<html><body>
<ul>
<li data-item-id="album-1"> <a href="/album/one">One</a></li>
<li data-item-id="album-2"> <a href="/album/two">Two</a></li>
<li data-item-id="merch-1"> <a href="/merch/shirt">Shirt</a></li>
<li data-item-id="album-1b"> <a href="/album/one">Duplicate</a></li>
</ul>
<div id="music-grid" data-client-items="[{&quot;page_url&quot;: &quot;/album/three&quot;}, {&quot;page_url&quot;: &quot;/album/one&quot;}]"></div>
</body></html>)G49";
static const char* kBcUserGridPage = R"G49(<html><body>
<div class="trackTitle">/album/grid-one</div>
<div id="music-grid" data-client-items="[{&quot;page_url&quot;: &quot;/album/grid-two&quot;}]"></div>
</body></html>)G49";

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}

static ExtractContext ctx_for(const Value& params = Value::object({})) {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        if (!req.query.empty()) {
            url += (url.find('?') == std::string::npos) ? "?" : "&";
            bool first = true;
            for (const auto& [k, v] : req.query) {
                if (!first) url += "&";
                first = false;
                url += k + "=" + v;
            }
        }
        // tunein
        if (starts_with(url, "https://opml.radiotime.com/Tune.ashx")) {
            if (contains(url, "id=s34682"))
                return FetchResult{kTuneinStreamsStation, url};
            return FetchResult{kTuneinStreamsEpisode, url};
        }
        if (starts_with(url, "https://api.tunein.com/profiles/s34682"))
            return FetchResult{kTuneinStation, url};
        if (starts_with(url, "https://api.tunein.com/profiles/p1153019/contents"))
            return FetchResult{kTuneinContents, url};
        if (starts_with(url, "https://api.tunein.com/profiles/p1153019"))
            return FetchResult{kTuneinPodcast, url};
        if (starts_with(url, "https://api.tunein.com/profiles/t236404354"))
            return FetchResult{kTuneinEpisode, url};
        if (starts_with(url, "https://cdn.example.com/tunein/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "http://tun.in/ser7s"))
            return FetchResult{"", "https://tunein.com:8443/radio/Jazz24-885-s34682/"};
        if (starts_with(url, "http://tun.in/loop"))
            return FetchResult{"", "https://tun.in/other"};
        // viu
        if (starts_with(url, "https://www.viu.com/api/clip/load")) {
            if (contains(url, "id=111")) return FetchResult{kViuClip, url};
            if (contains(url, "id=222")) return FetchResult{kViuClipHref, url};
            return FetchResult{kViuError, url};
        }
        if (starts_with(url, "https://www.viu.com/api/container/load"))
            return FetchResult{kViuPlaylist, url};
        if (starts_with(url, "https://cdn.example.com/viu/dir1/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/viu/href.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "http://www.viu.com/ott/sg/index.php")) {
            if (contains(url, "product_id=9999"))
                return FetchResult{kViuOttGeo, url};
            if (contains(url, "product_id=5555"))
                return FetchResult{kViuOttProductPreview, url};
            if (contains(url, "product_id=6666"))
                return FetchResult{kViuOttProductLogin, url};
            return FetchResult{kViuOttProduct, url};
        }
        if (starts_with(url, "https://api-gateway-global.viu.com/api/auth/token"))
            return FetchResult{kViuOttToken, url};
        if (starts_with(url, "https://api-gateway-global.viu.com/api/playback/distribute")) {
            if (contains(url, "ccs_product_id=ccs_preview") &&
                contains(url, "duration=180"))
                return FetchResult{kViuOttPlaybackPreview, url};
            if (contains(url, "ccs_product_id=ccs123"))
                return FetchResult{kViuOttPlayback, url};
            return FetchResult{kViuOttPlaybackError, url};
        }
        if (starts_with(url, "https://www.viu.com/ott/id/id/all/video-"))
            return FetchResult{kViuIndoPage, url};
        if (starts_with(url, "https://um.viuapi.io/user/identity"))
            return FetchResult{kViuIndoIdentity, url};
        if (starts_with(url, "https://um.viuapi.io/drm/v1/content/"))
            return FetchResult{kViuIndoDrm, url};
        if (starts_with(url, "https://cdn.example.com/viu/indo-master.m3u8"))
            return FetchResult{kM3u8Master, url};
        // arte
        if (starts_with(url, "https://api.arte.tv/api/player/v2/config/en/088501-000-A"))
            return FetchResult{kArteConfig, url};
        if (starts_with(url, "https://api.arte.tv/api/player/v2/config/de/111111-000-A"))
            return FetchResult{kArteGeo, url};
        if (starts_with(url, "https://api.arte.tv/api/player/v2/config/fr/222222-000-A"))
            return FetchResult{kArteNoRights, url};
        if (starts_with(url, "https://cdn.example.com/arte/main.m3u8"))
            return FetchResult{kM3u8Subs, url};
        if (starts_with(url, "https://cdn.example.com/arte/cc/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://api.arte.tv/api/opa/v3/programs/de/RC-027513"))
            return FetchResult{kArtePlaylistSeasons, url};
        if (starts_with(url, "https://api.arte.tv/api/opa/v3/programs/fr/RC-014123"))
            return FetchResult{kArtePlaylistShows, url};
        if (starts_with(url, "https://api.arte.tv/api/player/v2/playlist/de/RC-027513-S1"))
            return FetchResult{kArteSeason1, url};
        if (starts_with(url, "https://api.arte.tv/api/player/v2/playlist/de/RC-027513-S2"))
            return FetchResult{kArteSeason2, url};
        if (starts_with(url, "https://www.arte.tv/en/videos/politics-and-society/"))
            return FetchResult{kArteCategoryPage, url};
        // bandcamp
        if (starts_with(url, "https://benprunty.bandcamp.com/track/lanius-battle"))
            return FetchResult{kBcTrackPage, url};
        if (starts_with(url, "https://freeartist.bandcamp.com/track/free-track"))
            return FetchResult{kBcFreePage, url};
        if (starts_with(url, "https://freeartist.bandcamp.com/download"))
            return FetchResult{kBcFreeDownloadPage, url};
        if (starts_with(url, "https://cdn.example.com/bc/statdownload/flac"))
            return FetchResult{
                "callback({\"retry_url\": \"https://cdn.example.com/bc/flac-file.flac\"})",
                url};
        if (starts_with(url, "https://cdn.example.com/bc/statdownload/mp3"))
            return FetchResult{
                "{\"retry_url\": \"//cdn.example.com/bc/mp3-file.mp3\"}", url};
        if (starts_with(url, "https://blazo.bandcamp.com/album/jazz-format-mixtape-vol-1"))
            return FetchResult{kBcAlbumPage, url};
        if (starts_with(url, "https://empty.bandcamp.com/album/nothing"))
            return FetchResult{kBcAlbumEmptyPage, url};
        if (starts_with(url, "https://bandcamp.com/api/player/2/player_data_web"))
            return FetchResult{kBcWeekly, url};
        if (starts_with(url, "https://adrianvonziegler.bandcamp.com"))
            return FetchResult{kBcUserPage, url};
        if (starts_with(url, "https://griduser.bandcamp.com"))
            return FetchResult{kBcUserGridPage, url};
        return std::nullopt;
    };
    return make_context(fetch, params);
}

static std::shared_ptr<InfoExtractor> by_key(const std::string& key) {
    std::vector<std::shared_ptr<InfoExtractor>> ies;
    register_final49_extractors(ies);
    for (auto& ie : ies)
        if (ie->ie_key() == key) return ie;
    return nullptr;
}
static Value extract(const std::string& key, const std::string& url,
                     ExtractContext& ctx) {
    auto ie = by_key(key);
    return ie->real_extract(url, ctx);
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
static const Value& entry_at(const Value& info, size_t i) {
    static const Value kEmpty = Value::object({});
    const Value* e = info.find("entries");
    if (!e || !e->is_array() || i >= e->as_array().size()) return kEmpty;
    return e->as_array()[i];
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

    // ---- registration / routing ----
    {
        std::vector<std::shared_ptr<InfoExtractor>> ies;
        register_final49_extractors(ies);
        CHECK_EQ(ies.size(), 17);
        CHECK_EQ(ies[0]->ie_key(), "TuneInStation");
        CHECK_EQ(ies[1]->ie_key(), "TuneInPodcastEpisode");
        CHECK_EQ(ies[4]->ie_key(), "TuneInShortener");
        CHECK_EQ(ies[5]->ie_key(), "Viu");
        CHECK_EQ(ies[8]->ie_key(), "ViuOTTIndonesia");
        CHECK_EQ(ies[9]->ie_key(), "ArteTV");
        CHECK_EQ(ies[12]->ie_key(), "ArteTVCategory");
        CHECK_EQ(ies[13]->ie_key(), "BandcampWeekly");
        CHECK_EQ(ies[16]->ie_key(), "BandcampUser");
        auto first_match = [&](const std::string& url) {
            for (auto& ie : ies)
                if (ie->suitable(url)) return ie->ie_key();
            return std::string("");
        };
        // suitable() overrides, resolved by registration order.
        CHECK_EQ(first_match("https://tunein.com/podcasts/Tech/Show-p1153019/?topicId=236404354"),
                 "TuneInPodcastEpisode");
        CHECK_EQ(first_match("https://tunein.com/podcasts/Tech/Show-p1153019/"),
                 "TuneInPodcast");
        CHECK_EQ(first_match("https://www.arte.tv/en/videos/088501-000-A/title/"),
                 "ArteTV");
        CHECK_EQ(first_match("https://www.arte.tv/en/videos/RC-016954/earn/"),
                 "ArteTVPlaylist");
        CHECK_EQ(first_match("https://www.arte.tv/en/videos/politics-and-society/"),
                 "ArteTVCategory");
        CHECK_EQ(first_match("https://bandcamp.com/radio?show=224"),
                 "BandcampWeekly");
        CHECK_EQ(first_match("https://benprunty.bandcamp.com/track/lanius-battle"),
                 "Bandcamp");
        CHECK_EQ(first_match("https://blazo.bandcamp.com/album/jazz"),
                 "BandcampAlbum");
        CHECK_EQ(first_match("https://adrianvonziegler.bandcamp.com"),
                 "BandcampUser");
        CHECK_EQ(first_match("https://www.bandcamp.com"), "");
        CHECK_EQ(first_match("https://www.bandcamp.com/music"), "");
        // TuneInPodcast suitable() alone excludes episode URLs.
        CHECK(!by_key("TuneInPodcast")->suitable(
            "https://tunein.com/podcasts/Tech/Show-p1153019/"
            "?topicId=236404354"));
        CHECK(by_key("TuneInPodcast")->suitable(
            "https://tunein.com/podcasts/Tech/Show-p1153019/"));
        CHECK(by_key("BandcampUser")->suitable("https://wwx.bandcamp.com"));
        CHECK(by_key("BandcampUser")->suitable("https://ww.bandcamp.com/music"));
        CHECK(by_key("Viu")->suitable("viu:1116705532"));
        CHECK(by_key("ArteTV")->suitable("arte://program/088501-000-A"));
        CHECK(by_key("ArteTV")->suitable(
            "https://api.arte.tv/api/player/v2/config/de/LIVE"));
    }

    // ---- tunein ----
    {
        Value info = extract("TuneInStation",
                             "https://tunein.com/radio/Jazz24-885-s34682/", ctx);
        CHECK_EQ(strf(info, "id"), "s34682");
        CHECK_EQ(strf(info, "title"), "Jazz 24");
        CHECK_EQ(strf(info, "alt_title"), "World Class Jazz");
        CHECK_NEAR(numf(info, "channel_follower_count"), 12345, 0.001);
        CHECK_EQ(strf(info, "description"), "All jazz.");
        CHECK(info.find("is_live") && info.find("is_live")->as_bool());
        CHECK_EQ(strf(info, "location"), "Seattle-Tacoma, US");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/tunein/station.jpg");
        CHECK_EQ(arr_size(info, "formats"), 4);
        CHECK_EQ(strf(fmt_at(info, 0), "url"),
                 "https://cdn.example.com/tunein/station.mp3");
        CHECK_EQ(strf(fmt_at(info, 0), "ext"), "mp3");
        CHECK_NEAR(numf(fmt_at(info, 0), "abr"), 128, 0.001);
        CHECK_EQ(strf(fmt_at(info, 1), "url"),
                 "https://cdn.example.com/tunein/station.aac");
        CHECK_NEAR(numf(fmt_at(info, 1), "abr"), 64, 0.001);
        CHECK_EQ(strf(fmt_at(info, 2), "format_id"), "800");
        CHECK_EQ(strf(fmt_at(info, 3), "format_id"), "2500");
    }
    {
        Value info = extract(
            "TuneInPodcast",
            "https://tunein.com/podcasts/Technology-Podcasts/Artificial-Intelligence-p1153019/",
            ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "p1153019");
        CHECK_EQ(strf(info, "title"), "Lex Fridman Podcast");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(strf(entry_at(info, 0), "url"),
                 "https://tunein.com/podcasts/Technology-Podcasts/Artificial-Intelligence-p1153019/?topicId=111");
        CHECK_EQ(strf(entry_at(info, 1), "url"),
                 "https://tunein.com/podcasts/Technology-Podcasts/Artificial-Intelligence-p1153019/?topicId=222");
    }
    {
        Value info = extract(
            "TuneInPodcastEpisode",
            "https://tunein.com/podcasts/Technology-Podcasts/Artificial-Intelligence-p1153019/?topicId=236404354",
            ctx);
        CHECK_EQ(strf(info, "id"), "t236404354");
        CHECK_EQ(strf(info, "display_id"), "236404354");
        CHECK_EQ(strf(info, "title"), "Episode Title");
        CHECK_EQ(strf(info, "alt_title"), "Technology Podcasts >");
        CHECK_EQ(arr_size(info, "cast"), 2);
        CHECK_EQ(arr_str(info, "cast", 0), "Host One");
        CHECK_EQ(arr_str(info, "cast", 1), "Host Two");
        CHECK_EQ(strf(info, "series"), "Lex Fridman Podcast");
        CHECK_EQ(strf(info, "series_id"), "p1153019");
        CHECK_NEAR(numf(info, "duration"), 8330, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1673448171, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
    }
    {
        CHECK_EQ(strf(extract("TuneInEmbed",
                              "https://tunein.com/embed/player/s6404/", ctx),
                      "url"),
                 "https://tunein.com/station/?stationid=6404");
        CHECK_EQ(strf(extract("TuneInEmbed",
                              "https://tunein.com/embed/player/t236404354/", ctx),
                      "url"),
                 "https://tunein.com/topic/?topicid=236404354");
        CHECK_EQ(strf(extract("TuneInEmbed",
                              "https://tunein.com/embed/player/p191660/", ctx),
                      "url"),
                 "https://tunein.com/program/?programid=191660");
        CHECK_EQ(strf(extract("TuneInEmbed",
                              "https://tunein.com/embed/player/x123/", ctx),
                      "url"),
                 "https://tunein.com/None/?Noneid=123");
        Value info = extract("TuneInShortener", "http://tun.in/ser7s", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "url"),
                 "https://tunein.com/radio/Jazz24-885-s34682/");
        CHECK_EQ(error_msg([&] {
                     return extract("TuneInShortener", "http://tun.in/loop", ctx);
                 }),
                 "Unsupported URL: https://tun.in/other");
    }

    // ---- viu ----
    {
        Value info = extract("Viu", "https://www.viu.com/en/media/111", ctx);
        CHECK_EQ(strf(info, "id"), "111");
        CHECK_EQ(strf(info, "title"), "Citizen Khan - Ep 1");
        CHECK_EQ(strf(info, "series"), "Citizen Khan");
        CHECK_EQ(strf(info, "episode"), "Citizen Khan - Ep 1");
        CHECK_NEAR(numf(info, "episode_number"), 1, 0.001);
        CHECK_NEAR(numf(info, "duration"), 1500, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(strf(fmt_at(info, 0), "manifest_url"),
                 "https://cdn.example.com/viu/dir1/master.m3u8");
        CHECK_EQ(subs_str(info, "en", 0, "url"),
                 "https://cdn.example.com/viu/en.vtt");
        CHECK_EQ(subs_str(info, "ja", 0, "ext"), "srt");
        CHECK_EQ(subs_size(info, "bad"), 0);
    }
    {
        Value info = extract("Viu", "https://www.viu.com/en/media/222", ctx);
        CHECK_EQ(strf(info, "title"), "Href Episode");
        CHECK_EQ(strf(fmt_at(info, 0), "manifest_url"),
                 "https://cdn.example.com/viu/href.m3u8");
        CHECK(info.find("description") && info.find("description")->is_null());
        CHECK_EQ(error_msg([&] {
                     return extract("Viu", "https://www.viu.com/en/media/333", ctx);
                 }),
                 "Viu said: Something broke");
    }
    {
        Value info = extract("ViuPlaylist",
                             "https://www.viu.com/en/listing/playlist-22461380",
                             ctx);
        CHECK_EQ(strf(info, "id"), "22461380");
        CHECK_EQ(strf(info, "title"), "The Good Wife");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(strf(entry_at(info, 0), "url"), "viu:111");
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "Viu");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "222");
    }
    {
        Value info = extract("ViuOTT",
                             "http://www.viu.com/ott/sg/en-us/vod/3421/title",
                             ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_NEAR(numf(info, "id"), 23807, 0.001);
        CHECK_EQ(strf(info, "title"), "OTT Series");
        CHECK_EQ(strf(info, "description"), "Series description.");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(strf(entry_at(info, 0), "id"), "3421");
        CHECK_EQ(strf(entry_at(info, 0), "title"), "First");
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "ViuOTT");
        CHECK(contains(strf(entry_at(info, 0), "url"),
                       "#__youtubedl_smuggle="));
        CHECK_EQ(strf(entry_at(info, 1), "id"), "3422");
    }
    {
        auto noplaylist = ctx_for(Value::object({{"noplaylist", Value(true)}}));
        Value info = extract("ViuOTT",
                             "http://www.viu.com/ott/sg/en-us/vod/3421/title",
                             noplaylist);
        CHECK_EQ(strf(info, "id"), "3421");
        CHECK_EQ(strf(info, "title"), "A New Beginning");
        CHECK_EQ(strf(info, "series"), "OTT Series");
        CHECK_NEAR(numf(info, "episode_number"), 3, 0.001);
        CHECK_NEAR(numf(info, "duration"), 3599, 0.001);
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/viu/cover.jpg");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(strf(fmt_at(info, 0), "format_id"), "s720p");
        CHECK_NEAR(numf(fmt_at(info, 0), "height"), 720, 0.001);
        CHECK_NEAR(numf(fmt_at(info, 0), "filesize"), 123456, 0.001);
        CHECK(fmt_at(info, 1).find("filesize") &&
              fmt_at(info, 1).find("filesize")->is_null());
        CHECK_EQ(subs_str(info, "en", 0, "name"), "Spoken text for en");
        CHECK_EQ(subs_str(info, "en_ost", 0, "url"),
                 "https://cdn.example.com/viu/ott-en-ost.srt");
        CHECK_EQ(subs_str(info, "und", 0, "name"), "Spoken text for und");

        Value preview = extract(
            "ViuOTT", "http://www.viu.com/ott/sg/en-us/vod/5555/title",
            noplaylist);
        CHECK_EQ(strf(fmt_at(preview, 0), "url"),
                 "https://cdn.example.com/viu/480.mp4?duration=3600&x=1&duration_start=0");
        CHECK_NEAR(numf(preview, "duration"), 180, 0.001);

        CHECK(contains(error_msg([&] {
                           return extract(
                               "ViuOTT",
                               "http://www.viu.com/ott/sg/en-us/vod/6666/title",
                               noplaylist);
                       }),
                       "only available for registered users"));
        CHECK_EQ(error_msg([&] {
                     return extract(
                         "ViuOTT",
                         "http://www.viu.com/ott/sg/en-us/vod/9999/title", ctx);
                 }),
                 "This video is not available from your location due to geo restriction");
    }
    {
        Value info = extract(
            "ViuOTTIndonesia",
            "https://www.viu.com/ott/id/id/all/video-drama-episode-1165863142",
            ctx);
        CHECK_EQ(strf(info, "id"), "1165863142");
        CHECK_EQ(strf(info, "title"), "Indo Title");
        CHECK_EQ(strf(info, "description"), "Indo description.");
        CHECK_NEAR(numf(info, "duration"), 1476, 0.001);
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/viu/indo.jpg");
        CHECK_NEAR(numf(info, "timestamp"), 1609459200, 0.001);
        CHECK_NEAR(numf(info, "episode_number"), 793, 0.001);
        CHECK_EQ(arr_size(info, "cast"), 2);
        CHECK_EQ(arr_str(info, "cast", 1), "Actor Two");
        CHECK_NEAR(numf(info, "age_limit"), 13, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(subs_size(info, "en"), 2);
        CHECK_EQ(subs_str(info, "en", 1, "url"),
                 "https://cdn.example.com/viu/indo-en.srt");
        CHECK_EQ(subs_str(info, "id", 0, "ext"), "srt");
    }

    // ---- arte ----
    {
        Value info = extract("ArteTV",
                             "https://www.arte.tv/en/videos/088501-000-A/title/",
                             ctx);
        CHECK_EQ(strf(info, "id"), "088501-000-A");
        CHECK_EQ(strf(info, "title"), "Arte Subtitle");
        CHECK_EQ(strf(info, "alt_title"), "Arte Title");
        CHECK_EQ(strf(info, "description"), "Arte description.");
        CHECK_NEAR(numf(info, "duration"), 3600, 0.001);
        CHECK_EQ(strf(info, "language"), "en");
        CHECK_NEAR(numf(info, "timestamp"), 1713916800, 0.001);
        CHECK(info.find("is_live") && !info.find("is_live")->as_bool());
        CHECK_EQ(strf(info, "webpage_url"),
                 "https://www.arte.tv/en/videos/088501-000-A/title/");
        CHECK_EQ(arr_size(info, "formats"), 6);
        CHECK_EQ(strf(fmt_at(info, 0), "format_id"), "VOE[ANG]-800");
        CHECK_EQ(strf(fmt_at(info, 0), "format_note"), "Original [VO]");
        CHECK_NEAR(numf(fmt_at(info, 0), "language_preference"), 111011, 0.001);
        CHECK_EQ(strf(fmt_at(info, 2), "format_id"), "HTTPS-VF");
        CHECK_NEAR(numf(fmt_at(info, 2), "language_preference"), 10011, 0.001);
        CHECK_EQ(strf(fmt_at(info, 3), "format_id"), "RTMP-VA");
        CHECK_EQ(strf(fmt_at(info, 3), "format_note"), "unknown [VA]");
        // cc (secondary) formats come last.
        CHECK_EQ(strf(fmt_at(info, 4), "format_id"), "VF-STF-800");
        CHECK_NEAR(numf(fmt_at(info, 4), "language_preference"), 10001, 0.001);
        CHECK_EQ(subs_str(info, "fr", 0, "url"),
                 "https://cdn.example.com/arte/subs_fr_VO.vtt");
        CHECK_EQ(subs_str(info, "fr-acc", 0, "url"),
                 "https://cdn.example.com/arte/subs_fr_MAL.vtt");
        CHECK_EQ(subs_str(info, "fr-forced", 0, "url"),
                 "https://cdn.example.com/arte/subs_fr_plain.vtt");
        CHECK_EQ(arr_size(info, "thumbnails"), 2);
        CHECK_EQ(arr_size(info, "chapters"), 2);
    }
    {
        bool geo = false;
        std::vector<std::string> countries;
        try {
            extract("ArteTV", "https://www.arte.tv/de/videos/111111-000-A/title/",
                    ctx);
        } catch (const GeoRestrictedError& e) {
            geo = true;
            countries = e.countries;
            CHECK_EQ(std::string(e.what()), "Video restricted to 'DE_FR'");
        }
        CHECK(geo);
        CHECK_EQ(countries.size(), 13);
        CHECK_EQ(countries.empty() ? "" : countries[1], "DE");
        CHECK_EQ(error_msg([&] {
                     return extract(
                         "ArteTV",
                         "https://www.arte.tv/fr/videos/222222-000-A/title/",
                         ctx);
                 }),
                 "Video is not available in this language edition of Arte or broadcast rights expired");
    }
    {
        Value info = extract(
            "ArteTVEmbed",
            "https://www.arte.tv/player/v5/index.php?json_url=https%3A%2F%2Fapi.arte.tv%2Fapi%2Fplayer%2Fv2%2Fconfig%2Fde%2F100605-013-A&lang=de",
            ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "url"),
                 "https://api.arte.tv/api/player/v2/config/de/100605-013-A");
        CHECK_EQ(strf(info, "ie_key"), "ArteTV");
        CHECK_EQ(strf(info, "id"), "100605-013-A");
    }
    {
        Value info = extract("ArteTVPlaylist",
                             "https://www.arte.tv/de/videos/RC-027513/twin-peaks/",
                             ctx);
        CHECK_EQ(strf(info, "id"), "RC-027513");
        CHECK_EQ(strf(info, "title"), "Twin Peaks");
        CHECK_EQ(strf(info, "description"), "Playlist description.");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(strf(entry_at(info, 0), "_type"), "url_transparent");
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "ArteTV");
        CHECK_EQ(strf(entry_at(info, 0), "id"), "111111-000-A");
        CHECK_EQ(strf(entry_at(info, 0), "alt_title"), "Sub 1");
        CHECK_NEAR(numf(entry_at(info, 0), "duration"), 2700, 0.001);
        CHECK_NEAR(numf(entry_at(info, 0), "age_limit"), 12, 0.001);
        CHECK_EQ(strf(entry_at(info, 1), "id"), "333333-000-A");
        CHECK(entry_at(info, 1).find("alt_title") == nullptr);

        Value shows = extract("ArteTVPlaylist",
                              "https://www.arte.tv/fr/videos/RC-014123/show/",
                              ctx);
        CHECK_EQ(strf(shows, "title"), "Mini Series");
        CHECK_EQ(arr_size(shows, "entries"), 2);
        CHECK_EQ(strf(entry_at(shows, 0), "url"),
                 "https://www.arte.tv/fr/videos/444444-000-A/show1/");
        CHECK_EQ(strf(entry_at(shows, 1), "ie_key"), "ArteTV");
    }
    {
        Value info = extract("ArteTVCategory",
                             "https://www.arte.tv/en/videos/politics-and-society/",
                             ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "politics-and-society");
        CHECK_EQ(strf(info, "title"), "Politics and society");
        CHECK_EQ(strf(info, "description"), "Category description.");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(strf(entry_at(info, 0), "url"),
                 "https://www.arte.tv/en/videos/088501-000-A/title/");
        CHECK_EQ(strf(entry_at(info, 1), "url"),
                 "https://www.arte.tv/en/videos/RC-016954/earn-a-living/");
    }

    // ---- bandcamp ----
    {
        Value info = extract("Bandcamp",
                             "https://benprunty.bandcamp.com/track/lanius-battle",
                             ctx);
        CHECK_EQ(strf(info, "id"), "2650410135");
        CHECK_EQ(strf(info, "title"), "Ben Prunty - Lanius (Battle)");
        CHECK_EQ(strf(info, "uploader"), "Ben Prunty");
        CHECK_EQ(strf(info, "uploader_id"), "benprunty");
        CHECK_EQ(strf(info, "uploader_url"), "https://benprunty.bandcamp.com");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://f4.bcbits.com/img/a123_5.jpg");
        CHECK_NEAR(numf(info, "timestamp"), 1396485691, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1396483200, 0.001);
        CHECK_NEAR(numf(info, "duration"), 260.877, 0.001);
        CHECK_EQ(strf(info, "track"), "Lanius (Battle)");
        CHECK_NEAR(numf(info, "track_number"), 1, 0.001);
        CHECK_EQ(strf(info, "album"), "FTL Soundtrack");
        CHECK_EQ(strf(info, "album_artist"), "Album Artist");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(strf(fmt_at(info, 0), "format_id"), "mp3-128");
        CHECK_NEAR(numf(fmt_at(info, 0), "abr"), 128, 0.001);
        CHECK_EQ(strf(fmt_at(info, 1), "url"),
                 "http://cdn.example.com/bc/track.opus");
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "soundtrack");
        CHECK_EQ(arr_str(info, "tags", 1), "chiptunes");
    }
    {
        Value info = extract("Bandcamp",
                             "https://freeartist.bandcamp.com/track/free-track",
                             ctx);
        CHECK_EQ(strf(info, "id"), "424242");
        CHECK_EQ(strf(info, "title"), "Free Artist - Free Track");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://f4.bcbits.com/img/free.jpg");
        CHECK(info.find("duration") && info.find("duration")->is_null());
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(strf(fmt_at(info, 0), "format_id"), "flac");
        CHECK_EQ(strf(fmt_at(info, 0), "ext"), "flac");
        CHECK_EQ(strf(fmt_at(info, 0), "format_note"), "FLAC lossless");
        CHECK_NEAR(numf(fmt_at(info, 0), "filesize"), 10500000, 0.001);
        CHECK_EQ(strf(fmt_at(info, 1), "url"),
                 "http://cdn.example.com/bc/mp3-file.mp3");
        CHECK_NEAR(numf(fmt_at(info, 1), "filesize"), 2000000, 0.001);
        CHECK_EQ(arr_size(info, "tags"), 0);
    }
    {
        Value info = extract(
            "BandcampAlbum",
            "https://blazo.bandcamp.com/album/jazz-format-mixtape-vol-1", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "jazz-format-mixtape-vol-1");
        CHECK_EQ(strf(info, "uploader_id"), "blazo");
        CHECK_EQ(strf(info, "title"), "Jazz Format Mixtape vol.1");
        CHECK_EQ(strf(info, "description"), "Album about.");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(strf(entry_at(info, 0), "url"),
                 "https://blazo.bandcamp.com/track/intro");
        CHECK_EQ(strf(entry_at(info, 0), "ie_key"), "Bandcamp");
        CHECK_EQ(strf(entry_at(info, 0), "id"), "111");
        CHECK_EQ(strf(entry_at(info, 1), "id"), "333");
        CHECK_EQ(error_msg([&] {
                     return extract("BandcampAlbum",
                                    "https://empty.bandcamp.com/album/nothing",
                                    ctx);
                 }),
                 "The page doesn't contain any tracks");
    }
    {
        Value info = extract("BandcampWeekly",
                             "https://bandcamp.com/radio?show=224", ctx);
        CHECK_EQ(strf(info, "id"), "224");
        CHECK_EQ(strf(info, "episode_id"), "224");
        CHECK_EQ(strf(info, "episode"), "Magic Moments");
        CHECK_EQ(strf(info, "title"), "Bandcamp Weekly, 2017-04-04");
        CHECK_EQ(strf(info, "series"), "Bandcamp Weekly");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://f4.bcbits.com/img/9982549_0.jpg");
        CHECK_NEAR(numf(info, "duration"), 5829.77, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1491264000, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(strf(fmt_at(info, 0), "format_id"), "mp3-128");
        CHECK_EQ(strf(fmt_at(info, 0), "ext"), "mp3");
        CHECK_NEAR(numf(fmt_at(info, 0), "abr"), 128, 0.001);
    }
    {
        Value info = extract("BandcampUser",
                             "https://adrianvonziegler.bandcamp.com", ctx);
        CHECK_EQ(strf(info, "id"), "adrianvonziegler");
        CHECK_EQ(strf(info, "title"), "Discography of adrianvonziegler");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(strf(entry_at(info, 0), "url"),
                 "https://adrianvonziegler.bandcamp.com/album/one");
        CHECK_EQ(strf(entry_at(info, 1), "url"),
                 "https://adrianvonziegler.bandcamp.com/album/two");
        CHECK_EQ(strf(entry_at(info, 2), "url"),
                 "https://adrianvonziegler.bandcamp.com/album/three");

        Value grid = extract("BandcampUser",
                             "https://griduser.bandcamp.com/music", ctx);
        CHECK_EQ(arr_size(grid, "entries"), 2);
        // Python's trackTitle regex captures "music-grid" here.
        CHECK_EQ(strf(entry_at(grid, 0), "url"),
                 "https://griduser.bandcamp.com/music-grid");
        CHECK_EQ(strf(entry_at(grid, 1), "url"),
                 "https://griduser.bandcamp.com/album/grid-two");
    }

    return test_finish("test_extractors_group49");
}
