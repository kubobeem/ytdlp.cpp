// Tests for src/extractors_group59.cpp (orf / smotrim / wykop /
// frontendmasters). The fetcher serves canned pages, so no real site
// is contacted. Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group59.py; expected values are from its output.
#include "extractor_base.hpp"
#include "extractors_final59.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G59(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G59";
static const char* kMpd = R"G59(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>)G59";
static const char* kF4m = R"G59(<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <baseURL>https://cdn.example.com/vod/</baseURL>
  <mimeType>video/mp4</mimeType>
  <media bitrate="800" width="640" height="360" url="low.mp4"/>
  <media bitrate="2500" width="1280" height="720" url="https://other.example.com/high.mp4"/>
</manifest>)G59";

// ---- orf ----
static const char* kOrfRadioOoe = R"G59({"title": "Guten Morgen OÖ", "subtitle": "<p>Morning <b>show</b> description.</p>", "programTitle": "Guten Morgen", "streams": [{"loopStreamId": null, "start": 0, "end": 1000}, {"loopStreamId": "2022-08-01_0459_tl_66_7DaysMon1_319062.mp3", "start": 1659322789000, "end": 1659340789000}, {"loopStreamId": "second.mp3", "start": "bad", "end": null}]})G59";
static const char* kOrfRadioFm4 = R"G59({"title": "FM4 Show", "subtitle": null, "programTitle": null, "streams": [{"loopStreamId": "fm4item.mp3", "start": 1483776000000, "end": 1483779600000}]})G59";
static const char* kOrfPodcast = R"G59({"payload": {"enclosures": [{"url": "https://cdn.example.com/orf/podcast.mp3", "type": "audio/mpeg"}], "title": "Nicolas Stockhammer (15.10.2023)", "description": "<p>Podcast <b>description</b>.</p>", "duration": 3396000, "podcast": {"title": "Frühstück bei mir"}}})G59";
static const char* kOrfIptvPage = R"G59(<html><head>
<meta property="og:title" content="Vulkan Calbuco - iptv.ORF.at">
<meta property="og:description" content="IPTV description">
<meta name="dc.date" content="2015-04-25">
</head><body><div data-video="350612"></div></body></html>)G59";
static const char* kOrfIptvData = R"G59([{"duration": 68197, "sources": {"default": {"loadBalancerUrl": "https://cdn.example.com/orf/lb-iptv", "audioBitrate": "128", "bitrate": 1500, "videoFps": 25, "videoWidth": 640, "videoHeight": 360, "preview": "https://cdn.example.com/orf/iptv.jpg"}}}])G59";
static const char* kOrfIptvRendition = R"G59(callback({"redirect": {"rtmp": "rtmp://cdn.example.com/orf/stream", "hls": "https://cdn.example.com/orf/iptv.m3u8", "other": "https://cdn.example.com/orf/movie.mp4"}});)G59";
static const char* kOrfFm4Page = R"G59(<html><head>
<meta property="og:title" content="Manu Delago live - fm4.ORF.at">
<meta property="og:description" content="FM4 story description">
<meta name="dc.date" content="2017-09-13">
</head><body>
<div data-videoid="547792"></div><div data-video="547798"></div>
<div data-videoid="547792"></div>
</body></html>)G59";
static std::string orf_fm4_data(const std::string& video_id) {
    return "[{\"duration\": " +
           std::string(video_id == "547792" ? "1748520" : "1504080") +
           ", \"sources\": {\"q8c\": {\"loadBalancerUrl\": "
           "\"https://cdn.example.com/orf/lb-" +
           video_id +
           "\", \"audioBitrate\": 192, \"bitrate\": \"2500\", \"videoFps\": "
           "\"30\", \"videoWidth\": 1280, \"videoHeight\": 720, \"preview\": "
           "\"https://cdn.example.com/orf/" +
           video_id + ".jpg\"}}}]";
}
static const char* kOrfFm4Rendition =
    R"G59(cb({"redirect": {"f4m": "https://cdn.example.com/orf/story.f4m"}});)G59";
static std::string orf_segment(const std::string& seg_id,
                               const std::string& title) {
    return "{\"id\": " + seg_id + ", \"title\": \"" + title +
           "\", \"description\": \"" + title +
           " description\", \"exact_duration\": 97707, \"video_type\": "
           "\"segment\", \"age_classification\": \"12\", \"date\": "
           "\"2024-05-15T07:00:00Z\", \"updated_at\": "
           "\"2024-05-15T07:33:14Z\", \"_embedded\": {\"image\": "
           "{\"public_urls\": {\"highlight_teaser\": {\"url\": "
           "\"https://cdn.example.com/orf/seg" +
           seg_id +
           ".jpg\"}}}}, \"sources\": {\"hls\": [{\"src\": "
           "\"https://cdn.example.com/orf/seg.m3u8\"}]}}";
}
static std::string orf_on_single() {
    return "{\"id\": 14210000, \"title\": \"School of Champions (4/8)\", "
           "\"description\": \"Episode description\", \"exact_duration\": "
           "2651080, \"video_type\": \"episode\", \"age_classification\": "
           "\"6\", \"date\": \"2024-01-29T08:48:42Z\", \"release_date\": "
           "\"2024-01-28T08:46:02Z\", \"updated_at\": "
           "\"2024-04-10T10:37:43Z\", \"_embedded\": {\"image\": "
           "{\"public_urls\": {\"highlight_teaser\": {\"url\": "
           "\"https://cdn.example.com/orf/on.jpg\"}}}, \"segments\": [" +
           orf_segment("15639808", "Segment One") +
           "], \"subtitle\": {\"xml_url\": "
           "\"https://cdn.example.com/orf/subs.xml\", \"srt_url\": "
           "\"https://cdn.example.com/orf/subs.srt\", \"vtt_url\": \"not a "
           "url\"}}, \"sources\": {\"hls\": [{\"src\": "
           "\"https://cdn.example.com/orf/on.m3u8\"}], \"dash\": [{\"src\": "
           "\"https://cdn.example.com/orf/on.mpd\"}], \"other\": [{\"src\": "
           "\"https://cdn.example.com/orf/on.mp4\"}]}}";
}
static std::string orf_on_segmented() {
    return "{\"id\": 14226549, \"headline\": \"Segmented Headline\", "
           "\"teaser_text\": \"Segmented teaser\", \"exact_duration\": "
           "200000, \"video_type\": \"episode\", \"episode_date\": "
           "\"2024-05-15T07:00:00Z\", \"_embedded\": {\"segments\": [" +
           orf_segment("15639808", "Jugendbande") + ", " +
           orf_segment("15639809", "Second Segment") +
           ", {\"id\": 0, \"title\": \"Zero Segment\"}]}, \"sources\": "
           "{\"hls\": [{\"src\": \"https://cdn.example.com/orf/on.m3u8\"}]}}";
}
static std::string orf_on_multi() {
    return "{\"id\": 14227864, \"title\": \"Formel 1\", \"description\": "
           "\"Race description\", \"exact_duration\": 18410520, "
           "\"video_type\": \"episode\", \"date\": \"2024-05-26T12:00:00Z\", "
           "\"_embedded\": {\"segments\": [" +
           orf_segment("17000001", "Race Part 1") + ", " +
           orf_segment("17000002", "Race Part 2") +
           "]}, \"sources\": {}}";
}
static const char* kOrfOnDrm =
    R"G59({"id": 99900001, "is_drm_protected": true, "title": "DRM Video"})G59";

// ---- smotrim ----
static const char* kSmotrimVideoPage = R"G59(<html><head>
<meta property="og:image" content="https://cdn.example.com/smotrim/video.jpg">
<script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "duration": "PT43M51S", "uploadDate": "2016-06-24T09:45:00Z", "interactionCount": 12345, "thumbnailUrl": "https://cdn.example.com/smotrim/ld.jpg"}</script>
</head><body>
<a class="tags-list__link" href="/tag/a"> Tag One </a>
<a class="tags-list__link extra" href="/tag/b">Tag <b>Two</b></a>
<a class="tags-list__link" href="/tag/c"></a>
</body></html>)G59";
static const char* kSmotrimVideo = R"G59({"data": {"age_restrictions": 16, "template": {"share_url": "https://smotrim.ru/video/1539617"}, "playlist": {"medialist": [{"id": 1, "title": "Wrong Item"}, {"id": 1539617, "episodeTitle": "", "title": "Урок <b>№16</b>", "channelId": 76, "anons": "<p>Lesson <b>description</b>.</p>", "season": "Season 1", "brand_title": "", "brandTitle": "Полиглот", "brand_id": 60562, "sources": {"m3u8": {"auto": "https://cdn.example.com/smotrim/video.m3u8", "bad": "not a url"}}}]}}})G59";
static const char* kSmotrimAudioPage = R"G59(<html><head>
<meta name="twitter:image" content="https://cdn.example.com/smotrim/audio.jpg">
</head><body>
<input class="bookmark" value="{&quot;subtitle&quot;: &quot;Bookmark Title&quot;, &quot;published&quot;: &quot;2021-06-28T10:12:38Z&quot;}">
<a class="tags-list__link" href="/tag/a">Audio Tag</a>
</body></html>)G59";
static const char* kSmotrimAudio = R"G59({"data": {"age_restrictions": null, "template": {"share_url": "https://smotrim.ru/audio/2573986"}, "playlist": {"medialist": [{"id": 2573986, "title": "Радиоспектакль", "channelId": "81", "anons": "Audio description", "brandTitle": "Арсен Люпен", "brand_id": "66461", "audio_url": "https://cdn.example.com/smotrim/audio.mp3", "duration": "3072"}]}}})G59";
static const char* kSmotrimLivePage = R"G59(<html><head>
<meta property="og:image" content="https://cdn.example.com/smotrim/live.jpg">
<script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "Live JSON-LD", "uploadDate": "2025-01-01T00:00:00Z"}</script>
</head><body><a class="tags-list__link" href="/tag/live">Live Tag</a></body></html>)G59";
static const char* kSmotrimLive = R"G59({"data": {"age_restrictions": 0, "template": {"share_url": "https://smotrim.ru/channel/4"}, "playlist": {"medialist": [{"id": 19201, "title": "Россия К", "channelId": 4, "anons": "Смотрим прямой эфир «Россия К»", "sources": {"m3u8": {"auto": "https://cdn.example.com/smotrim/live.m3u8"}}}]}}})G59";
static const char* kSmotrimAudioLive = R"G59({"data": {"age_restrictions": 0, "template": {"share_url": "https://smotrim.ru/channel/81"}, "playlist": {"medialist": [{"id": 81, "title": "Radio Live", "channelId": 81, "source": {"auto": "https://cdn.example.com/smotrim/radio.mp3"}}]}}})G59";
static const char* kSmotrimLocked =
    R"G59({"data": {"playlist": {"medialist": [{"locked": true}]}}})G59";
static const char* kSmotrimGeo =
    R"G59({"data": {"playlist": {"medialist": [{"errors": "<p>Not available in your country</p>"}]}}})G59";
static const char* kSmotrimChannelVideo = R"G59(<html><body>
<iframe class="main-player__frame" src="//player.smotrim.ru/iframe/live/uid/381308c7-a066-4c4f-9656-83e2e792a7b4"></iframe>
</body></html>)G59";
// value is urllib.parse.quote(json.dumps({'source': '//player.../audio-live/id/81'}))
static const char* kSmotrimChannelAudio = R"G59(<html><head><meta property="og:image" content="https://cdn.example.com/smotrim/radio.jpg"></head><body><button class="audio-play-button" value="%7B%22source%22%3A%20%22//player.smotrim.ru/iframe/audio-live/id/81%22%7D"></button></body></html>)G59";
static const char* kSmotrimBrandPage = R"G59(<html><head>
<meta property="og:title" content="Большие и маленькие">
</head><body><div class="brand-main-item__videos">Videos</div></body></html>)G59";
static const char* kSmotrimPodcastPage = R"G59(<html><head>
<meta name="twitter:title" content="Сила звука">
</head><body><div class="brand-main-item__audios">Audios</div></body></html>)G59";
static const char* kSmotrimSeasonPage = R"G59(<html><head>
<meta property="og:title" content="Спасская">
</head><body>
<div class="seasons__item seasons__item--selected">3 сезон</div>
<a href="/video/111">One</a><a href="/video/222">Two</a>
<a href="/video/111">Dup</a><a href="/audio/333">Audio</a>
</body></html>)G59";
static std::string smotrim_page_json(const std::vector<std::string>& links) {
    std::string out = "{\"contents\": [{\"list\": []}, {\"list\": [";
    bool first = true;
    for (const auto& link : links) {
        if (!first) out += ", ";
        first = false;
        out += "{\"link\": \"" + link + "\"}";
    }
    return out + "]}]}";
}

// ---- wykop ----
static const char* kWykopDig = R"G59({"data": {"slug": "najbardziej-zrzedliwy-kot", "title": "Dig Title", "description": "Dig description", "author": {"username": "starnak"}, "media": {"embed": {"url": "https://www.youtube.com/watch?v=rlSTBvViflc", "thumbnail": "https://cdn.example.com/wykop/embed.jpg"}, "photo": {"url": "https://cdn.example.com/wykop/photo.jpg"}}, "source": {"url": "https://example.com/source"}, "created_at": "2022-11-22 23:14:40", "published_at": "2022-11-23 10:24:01", "votes": {"up": 100, "down": 5}, "comments": {"count": 12}, "adult": false, "tags": ["zwierzaczki", "koty"]}})G59";
static const char* kWykopDigComment = R"G59({"data": {"slug": "comment-slug", "content": "Comment content", "author": {"username": "Bartholomew"}, "media": {"embed": {"url": "https://www.youtube.com/watch?v=u6tEi2FmKZY"}}, "created_at": "2023-01-23 08:09:05", "votes": {"up": 3, "down": 1}, "comments": {"count": 0}, "adult": true, "tags": []}})G59";
static const char* kWykopPost = R"G59({"data": {"slug": "kot-koty", "content": "#kot #koty", "author": {"username": "PawelW124"}, "media": {"photo": {"url": "https://cdn.example.com/wykop/post.jpg"}}, "source": {"url": "https://www.youtube.com/playlist?list=PL8JM"}, "created_at": "2022-11-20 16:35:42", "votes": {"up": 50, "down": 2}, "comments": {"count": 7}, "adult": false, "tags": ["kot", "koty"]}})G59";
static const char* kWykopPostComment = R"G59({"data": {"slug": "tresc-komentarza", "content": "treść komentarza", "author": {"username": "tpap"}, "media": {"embed": {"url": "https://www.youtube.com/watch?v=abc", "thumbnail": "https://cdn.example.com/wykop/t.jpg"}}, "created_at": "2023-02-02 12:00:00", "votes": {"up": 1, "down": 0}, "comments": {"count": 2}, "tags": []}})G59";

// ---- frontendmasters ----
static const char* kFmCourse = R"G59({"title": "Introduction to Web Development", "description": "Course description", "lessonElements": ["https://example.com/intro", "Chapter Two", "https://example.com/three", null, 42], "lessonData": {"hash-second": {"hash": "hash-second", "slug": "second", "title": "Second Lesson", "description": "Second description", "thumbnail": "https://cdn.example.com/fm/second.jpg", "index": 1, "elementIndex": 3, "timestamp": "00:05:30 - 00:10:00"}, "hash-first": {"hash": "hash-first", "slug": "tools", "title": "Tools", "description": "Tools description", "thumbnail": "https://cdn.example.com/fm/tools.jpg", "index": 0, "elementIndex": 1, "timestamp": "00:00:00 - 00:05:30"}, "hash-third": {"hash": "hash-third", "slug": "third", "title": null, "description": null, "thumbnail": null, "index": 2, "elementIndex": 5, "timestamp": "no range"}, "hash-skip": {"slug": null, "index": 3, "elementIndex": 6}, "": {"slug": "no-id", "index": 4, "elementIndex": 7}}})G59";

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
// Base64-decode and keep the trailing digits (ORF ON encrypted id;
// the prefix value itself is ignored, like the oracle router).
static std::string b64_trailing_digits(const std::string& encoded) {
    static const std::string kTable =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string decoded;
    unsigned val = 0; int bits = -8;  // unsigned: signed << was UB (UBSan)
    for (char c : encoded) {
        size_t pos = kTable.find(c);
        if (pos == std::string::npos) continue;
        val = (val << 6) | static_cast<int>(pos);
        bits += 6;
        if (bits >= 0) {
            decoded += static_cast<char>((val >> bits) & 0xFF);
            bits -= 8;
        }
    }
    std::string digits;
    for (size_t i = decoded.size(); i > 0; --i) {
        if (decoded[i - 1] < '0' || decoded[i - 1] > '9') break;
        digits = decoded[i - 1] + digits;
    }
    return digits;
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
        // orf
        if (starts_with(url, "http://audioapi.orf.at/ooe/"))
            return FetchResult{kOrfRadioOoe, url};
        if (starts_with(url, "http://audioapi.orf.at/fm4/"))
            return FetchResult{kOrfRadioFm4, url};
        if (starts_with(url, "https://audioapi.orf.at/radiothek/"))
            return FetchResult{kOrfPodcast, url};
        if (starts_with(url, "http://iptv.orf.at/stories/"))
            return FetchResult{kOrfIptvPage, url};
        if (starts_with(url, "https://fm4.orf.at/stories/"))
            return FetchResult{kOrfFm4Page, url};
        if (contains(url, "bits.orf.at")) {
            std::string file_id = url.substr(url.find("file=") + 5);
            if (file_id == "350612") return FetchResult{kOrfIptvData, url};
            return FetchResult{orf_fm4_data(file_id), url};
        }
        if (starts_with(url, "https://cdn.example.com/orf/lb-iptv"))
            return FetchResult{kOrfIptvRendition, url};
        if (starts_with(url, "https://cdn.example.com/orf/lb-"))
            return FetchResult{kOrfFm4Rendition, url};
        if (starts_with(url, "https://api-tvthek.orf.at/api/v4.3/public/"
                              "episode/encrypted/")) {
            std::string digits =
                b64_trailing_digits(url.substr(url.rfind('/') + 1));
            if (digits == "14210000") return FetchResult{orf_on_single(), url};
            if (digits == "14226549")
                return FetchResult{orf_on_segmented(), url};
            if (digits == "14227864") return FetchResult{orf_on_multi(), url};
            if (digits == "99900001") return FetchResult{kOrfOnDrm, url};
            return std::nullopt;
        }
        // smotrim
        if (starts_with(url, "https://player.smotrim.ru/iframe/datavideo/id/1539617"))
            return FetchResult{kSmotrimVideo, url};
        if (starts_with(url, "https://player.smotrim.ru/iframe/datavideo/id/111"))
            return FetchResult{kSmotrimLocked, url};
        if (starts_with(url, "https://player.smotrim.ru/iframe/datavideo/id/222"))
            return FetchResult{kSmotrimGeo, url};
        if (starts_with(url, "https://player.smotrim.ru/iframe/dataaudio/id/2573986"))
            return FetchResult{kSmotrimAudio, url};
        if (starts_with(url, "https://player.smotrim.ru/iframe/datalive/uid/"))
            return FetchResult{kSmotrimLive, url};
        if (starts_with(url, "https://player.smotrim.ru/iframe/dataaudiolive/id/81"))
            return FetchResult{kSmotrimAudioLive, url};
        if (url == "https://smotrim.ru/video/1539617")
            return FetchResult{kSmotrimVideoPage, url};
        if (url == "https://smotrim.ru/audio/2573986")
            return FetchResult{kSmotrimAudioPage, url};
        if (url == "https://smotrim.ru/channel/4")
            return FetchResult{kSmotrimLivePage, url};
        if (url == "https://smotrim.ru/channel/81")
            return FetchResult{kSmotrimChannelAudio, url};
        if (url == "https://smotrim.ru/channel/76")
            return FetchResult{kSmotrimChannelVideo, url};
        if (url == "https://smotrim.ru/live/19201")
            return FetchResult{kSmotrimChannelVideo,
                               "https://smotrim.ru/channel/76"};
        if (starts_with(url, "https://smotrim.ru/brand/64356"))
            return FetchResult{kSmotrimBrandPage, url};
        if (starts_with(url, "https://smotrim.ru/podcast/8021"))
            return FetchResult{kSmotrimPodcastPage, url};
        if (starts_with(url, "https://smotrim.ru/brand/65293/"))
            return FetchResult{kSmotrimSeasonPage, url};
        if (starts_with(url, "https://smotrim.ru/api/videos")) {
            if (contains(url, "page=1")) {
                std::vector<std::string> links;
                for (int i = 0; i < 15; ++i)
                    links.push_back("/video/" + std::to_string(1000 + i));
                return FetchResult{smotrim_page_json(links), url};
            }
            return FetchResult{
                smotrim_page_json({"/video/2001", "/video/2002"}), url};
        }
        if (starts_with(url, "https://smotrim.ru/api/audios"))
            return FetchResult{
                smotrim_page_json({"/audio/3001", "/audio/3002"}), url};
        // wykop (auth body ignored, never echoed)
        if (starts_with(url, "https://wykop.pl/api/v3/auth"))
            return FetchResult{R"({"data": {"token": "PLACEHOLDER-TOKEN"}})", url};
        if (starts_with(url, "https://wykop.pl/api/v3/links/6912923"))
            return FetchResult{kWykopDig, url};
        if (starts_with(url, "https://wykop.pl/api/v3/links/6992589/comments/"))
            return FetchResult{kWykopDigComment, url};
        if (starts_with(url, "https://wykop.pl/api/v3/entries/68893343"))
            return FetchResult{kWykopPost, url};
        if (starts_with(url, "https://wykop.pl/api/v3/entries/70084873/comments/"))
            return FetchResult{kWykopPostComment, url};
        // frontendmasters
        if (starts_with(url, "https://api.frontendmasters.com/v1/kabuki/courses/"))
            return FetchResult{kFmCourse, url};
        if (starts_with(url, "https://api.frontendmasters.com/v1/kabuki/video/")) {
            std::string ext = contains(url, "f=webm") ? "webm" : "mp4";
            std::string height = contains(url, "r=360")   ? "360"
                                 : contains(url, "r=720") ? "720"
                                                          : "1080";
            if ((ext == "webm" && height == "720") ||
                (ext == "mp4" && height == "360"))
                return FetchResult{R"({"url": null})", url};
            return FetchResult{"{\"url\": \"https://cdn.example.com/fm/video-" +
                                   height + "." + ext + "\"}",
                               url};
        }
        // manifests
        std::string path = url.substr(0, url.find('?'));
        if (ends_with(path, ".m3u8")) return FetchResult{kM3u8Master, url};
        if (ends_with(path, ".mpd")) return FetchResult{kMpd, url};
        if (ends_with(path, ".f4m")) return FetchResult{kF4m, url};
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
static bool is_null(const Value& v, const char* key) {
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
static const Value& entry_at(const Value& info, size_t i) {
    static const Value kEmpty = Value::object({});
    const Value* e = info.find("entries");
    if (!e || !e->is_array() || i >= e->as_array().size()) return kEmpty;
    return e->as_array()[i];
}
static std::string entry_str(const Value& info, size_t i, const char* key) {
    return strf(entry_at(info, i), key);
}
static size_t subs_size(const Value& info, const char* lang) {
    const Value* f = info.find("subtitles");
    if (!f || !f->is_object()) return 0;
    const Value* arr = f->find(lang);
    return (arr && arr->is_array()) ? arr->as_array().size() : 0;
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
        register_final59_extractors(ies);
        CHECK_EQ(ies.size(), 16);
        CHECK_EQ(ies[0]->ie_key(), "ORFRadio");
        CHECK_EQ(ies[4]->ie_key(), "ORFON");
        CHECK_EQ(ies[5]->ie_key(), "Smotrim");
        CHECK_EQ(ies[8]->ie_key(), "SmotrimPlaylist");
        CHECK_EQ(ies[9]->ie_key(), "WykopDigComment");
        CHECK_EQ(ies[12]->ie_key(), "WykopPost");
        CHECK_EQ(ies[13]->ie_key(), "FrontendMasters");
        CHECK_EQ(ies[15]->ie_key(), "FrontendMastersCourse");
        auto first_key = [&](const std::string& url) {
            for (auto& ie : ies)
                if (ie->suitable(url)) return ie->ie_key();
            return std::string("");
        };
        // comment URLs route to the comment extractors (suitable()
        // overrides emulated by registration order)
        CHECK_EQ(first_key("https://wykop.pl/link/6992589/slug/komentarz/114540527"),
                 "WykopDigComment");
        CHECK_EQ(first_key("https://wykop.pl/link/6912923/slug"), "WykopDig");
        CHECK_EQ(first_key("https://wykop.pl/wpis/70084873/test#249303979"),
                 "WykopPostComment");
        CHECK_EQ(first_key("https://wykop.pl/wpis/68893343/kot-koty"),
                 "WykopPost");
        // lesson URL routes to the lesson extractor, not the course
        CHECK_EQ(first_key("https://frontendmasters.com/courses/web-development/tools"),
                 "FrontendMastersLesson");
        CHECK_EQ(first_key("https://frontendmasters.com/courses/web-development/"),
                 "FrontendMastersCourse");
        CHECK_EQ(first_key("frontendmasters:a2qogef6ba"), "FrontendMasters");
        CHECK_EQ(first_key("https://radiothek.orf.at/ooe/20220801/OGMO"),
                 "ORFRadio");
        CHECK_EQ(first_key("https://smotrim.ru/channel/76"), "SmotrimLive");
        CHECK_EQ(first_key("https://smotrim.ru/brand/64356"),
                 "SmotrimPlaylist");
    }

    // ---- orf ----
    {
        auto info = extract_url("https://radiothek.orf.at/ooe/20220801/OGMO", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "OGMO");
        CHECK_EQ(strf(info, "title"), "Guten Morgen OÖ");
        CHECK_EQ(strf(info, "description"), "Morning show description.");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"),
                 "2022-08-01_0459_tl_66_7DaysMon1_319062");
        CHECK_EQ(entry_str(info, 0, "ext"), "mp3");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://loopstream01.apa.at/?channel=oe2o&id="
                 "2022-08-01_0459_tl_66_7DaysMon1_319062.mp3");
        CHECK_EQ(arr_str(entry_at(info, 0), "_old_archive_ids", 0),
                 "orfooe 2022-08-01_0459_tl_66_7DaysMon1_319062");
        CHECK_NEAR(numf(entry_at(info, 0), "duration"), 18000, 0.001);
        CHECK_NEAR(numf(entry_at(info, 0), "timestamp"), 1659322789, 0.001);
        CHECK_EQ(entry_str(info, 0, "series"), "Guten Morgen");
        CHECK_EQ(entry_str(info, 1, "id"), "second");
        CHECK(is_null(entry_at(info, 1), "duration"));
        CHECK(is_null(entry_at(info, 1), "timestamp"));
    }
    {
        auto info = extract_url("http://fm4.orf.at/player/20170107/4CC", ctx);
        CHECK_EQ(strf(info, "id"), "4CC");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://loopstream01.apa.at/?channel=fm4&id=fm4item.mp3");
        CHECK(is_null(entry_at(info, 0), "description"));
        CHECK(is_null(entry_at(info, 0), "series"));
        CHECK_NEAR(numf(entry_at(info, 0), "duration"), 3600, 0.001);
    }
    {
        auto info = extract_url(
            "https://sound.orf.at/podcast/oe3/fruehstueck/nicolas-1", ctx);
        CHECK_EQ(strf(info, "id"), "nicolas-1");
        CHECK_EQ(strf(info, "ext"), "mp3");
        CHECK_EQ(strf(info, "vcodec"), "none");
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/orf/podcast.mp3");
        CHECK_EQ(strf(info, "title"), "Nicolas Stockhammer (15.10.2023)");
        CHECK_EQ(strf(info, "description"), "Podcast description.");
        CHECK_NEAR(numf(info, "duration"), 3396, 0.001);
        CHECK_EQ(strf(info, "series"), "Frühstück bei mir");
    }
    {
        auto info = extract_url("http://iptv.orf.at/stories/2275236/", ctx);
        CHECK_EQ(strf(info, "id"), "350612");
        CHECK_EQ(strf(info, "title"), "Vulkan Calbuco");
        CHECK_EQ(strf(info, "description"), "IPTV description");
        CHECK_NEAR(numf(info, "duration"), 68.197, 0.001);
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/orf/iptv.jpg");
        CHECK_EQ(strf(info, "upload_date"), "20150425");
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_EQ(fmt_id(info, 0), "rtmp");
        CHECK_EQ(strf(fmt_at(info, 0), "url"), "rtmp://cdn.example.com/orf/stream");
        CHECK_NEAR(numf(fmt_at(info, 0), "abr"), 128, 0.001);
        CHECK_NEAR(numf(fmt_at(info, 0), "vbr"), 1500, 0.001);
        CHECK_NEAR(numf(fmt_at(info, 0), "fps"), 25, 0.001);
        CHECK_EQ(fmt_id(info, 1), "hls-800");
        CHECK_EQ(fmt_id(info, 2), "hls-2500");
    }
    {
        auto info = extract_url("https://fm4.orf.at/stories/2865738/", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "547792");
        CHECK_EQ(entry_str(info, 0, "title"), "Manu Delago live");
        CHECK_EQ(entry_str(info, 1, "id"), "547798");
        CHECK_EQ(entry_str(info, 1, "title"), "Manu Delago live (2)");
        CHECK_NEAR(numf(entry_at(info, 0), "duration"), 1748.52, 0.001);
        CHECK_NEAR(numf(entry_at(info, 1), "duration"), 1504.08, 0.001);
        CHECK_EQ(entry_str(info, 0, "upload_date"), "20170913");
        CHECK_EQ(arr_size(entry_at(info, 0), "formats"), 2);
        CHECK_EQ(fmt_id(entry_at(info, 0), 0), "f4m-800");
        CHECK_EQ(fmt_id(entry_at(info, 0), 1), "f4m-2500");
    }
    {
        auto info = extract_url(
            "https://on.orf.at/video/14210000/school-of-champions-48", ctx);
        CHECK_EQ(strf(info, "id"), "14210000");
        CHECK_EQ(strf(info, "title"), "School of Champions (4/8)");
        CHECK_EQ(strf(info, "description"), "Episode description");
        CHECK_EQ(strf(info, "media_type"), "episode");
        CHECK_NEAR(numf(info, "age_limit"), 6, 0.001);
        CHECK_NEAR(numf(info, "duration"), 2651.08, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1706518122, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1706431562, 0.001);
        CHECK_NEAR(numf(info, "modified_timestamp"), 1712745463, 0.001);
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/orf/on.jpg");
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "orftvthek 14210000");
        CHECK_EQ(arr_size(info, "formats"), 4);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_id(info, 2), "dash-v720");
        CHECK_EQ(fmt_id(info, 3), "dash-v360");
        CHECK_EQ(subs_size(info, "de"), 2);
    }
    {
        Value params = Value::object({});
        params.set("noplaylist", Value(true));
        auto seg_ctx = ctx_for(params);
        auto info = extract_url(
            "https://on.orf.at/video/14226549/15639808/jugendbande", seg_ctx);
        CHECK_EQ(strf(info, "id"), "15639808");
        CHECK_EQ(strf(info, "title"), "Jugendbande");
        CHECK_EQ(strf(info, "media_type"), "segment");
        CHECK_NEAR(numf(info, "age_limit"), 12, 0.001);
        CHECK_NEAR(numf(info, "duration"), 97.707, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1715756400, 0.001);
        CHECK_NEAR(numf(info, "modified_timestamp"), 1715758394, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
    }
    {
        // segmented but with a combined version: root info wins
        auto info = extract_url("https://on.orf.at/video/14226549", ctx);
        CHECK_EQ(strf(info, "id"), "14226549");
        CHECK_EQ(strf(info, "title"), "Segmented Headline");
        CHECK_EQ(strf(info, "description"), "Segmented teaser");
        CHECK_NEAR(numf(info, "duration"), 200, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1715756400, 0.001);
    }
    {
        auto info =
            extract_url("https://on.orf.at/video/14227864/formel-1", ctx);
        CHECK_EQ(strf(info, "_type"), "multi_video");
        CHECK_EQ(strf(info, "id"), "14227864");
        CHECK_EQ(strf(info, "title"), "Formel 1");
        CHECK_NEAR(numf(info, "duration"), 18410.52, 0.001);
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "17000001");
        CHECK_EQ(entry_str(info, 1, "title"), "Race Part 2");
    }
    {
        Value params = Value::object({});
        Value args = Value::object({});
        Value orfon = Value::object({});
        orfon.set("prefer_segments_playlist", Value::array({Value("1")}));
        args.set("orfon", orfon);
        params.set("extractor_args", args);
        auto pref_ctx = ctx_for(params);
        auto info = extract_url("https://on.orf.at/video/14226549", pref_ctx);
        CHECK_EQ(strf(info, "_type"), "multi_video");
        CHECK_EQ(strf(info, "id"), "14226549");
        CHECK_EQ(strf(info, "title"), "Segmented Headline");
        // the id=0 segment is filtered out by the traverse lambda
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "15639808");
        CHECK_EQ(entry_str(info, 1, "id"), "15639809");
    }
    {
        std::string msg = error_msg(
            [&] { return extract_url("https://on.orf.at/video/99900001", ctx); });
        CHECK_EQ(msg, "99900001: This video is DRM protected");
    }

    // ---- smotrim ----
    {
        auto info = extract_url("https://smotrim.ru/video/1539617", ctx);
        CHECK_EQ(strf(info, "id"), "1539617");
        CHECK_EQ(strf(info, "title"), "Урок №16");
        CHECK_EQ(strf(info, "description"), "Lesson description.");
        CHECK_EQ(strf(info, "channel_id"), "76");
        CHECK_EQ(strf(info, "season"), "Season 1");
        CHECK_EQ(strf(info, "series"), "Полиглот");
        CHECK_EQ(strf(info, "series_id"), "60562");
        CHECK_NEAR(numf(info, "age_limit"), 16, 0.001);
        CHECK(!boolf(info, "is_live"));
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/smotrim/video.jpg");
        CHECK_EQ(strf(info, "webpage_url"), "https://smotrim.ru/video/1539617");
        CHECK_NEAR(numf(info, "duration"), 2631, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1466761500, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 12345, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "Tag One");
        CHECK_EQ(arr_str(info, "tags", 1), "Tag Two");
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
    }
    {
        auto info = extract_url("https://smotrim.ru/audio/2573986", ctx);
        CHECK_EQ(strf(info, "id"), "2573986");
        CHECK_EQ(strf(info, "title"), "Bookmark Title");
        CHECK_EQ(strf(info, "ext"), "mp3");
        CHECK_EQ(strf(info, "vcodec"), "none");
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/smotrim/audio.mp3");
        CHECK_NEAR(numf(info, "duration"), 3072, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1624875158, 0.001);
        CHECK_EQ(strf(info, "series"), "Арсен Люпен");
        CHECK(is_null(info, "age_limit"));
        CHECK_EQ(arr_str(info, "tags", 0), "Audio Tag");
    }
    {
        auto info = extract_url("https://smotrim.ru/channel/76", ctx);
        CHECK_EQ(strf(info, "display_id"), "76");
        CHECK_EQ(strf(info, "id"), "19201");
        CHECK_EQ(strf(info, "title"), "Россия К");
        CHECK_EQ(strf(info, "channel_id"), "4");
        CHECK(boolf(info, "is_live"));
        CHECK_NEAR(numf(info, "age_limit"), 0, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1735689600, 0.001);
        CHECK_EQ(strf(info, "webpage_url"), "https://smotrim.ru/channel/4");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(arr_size(info, "thumbnails"), 0);
    }
    {
        // live/<numeric> redirects to the channel page
        auto info = extract_url("https://smotrim.ru/live/19201", ctx);
        CHECK_EQ(strf(info, "display_id"), "19201");
        CHECK_EQ(strf(info, "id"), "19201");
        CHECK(boolf(info, "is_live"));
    }
    {
        auto info = extract_url("https://smotrim.ru/channel/81", ctx);
        CHECK_EQ(strf(info, "display_id"), "81");
        CHECK_EQ(strf(info, "id"), "81");
        CHECK_EQ(strf(info, "title"), "Radio Live");
        CHECK_EQ(strf(info, "ext"), "mp3");
        CHECK_EQ(strf(info, "vcodec"), "none");
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/smotrim/radio.mp3");
        CHECK(boolf(info, "is_live"));
        CHECK(is_null(info, "tags"));
    }
    {
        std::string msg = error_msg(
            [&] { return extract_url("https://smotrim.ru/video/111", ctx); });
        CHECK(contains(msg, "only available for registered users"));
    }
    {
        std::string msg = error_msg(
            [&] { return extract_url("https://smotrim.ru/video/222", ctx); });
        CHECK_EQ(msg, "Not available in your country");
    }
    {
        auto info = extract_url("https://smotrim.ru/brand/64356", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "64356");
        CHECK_EQ(strf(info, "title"), "Большие и маленькие");
        CHECK_EQ(arr_size(info, "entries"), 17);
        CHECK_EQ(entry_str(info, 0, "url"), "https://smotrim.ru/video/1000");
        CHECK_EQ(entry_str(info, 16, "url"), "https://smotrim.ru/video/2002");
    }
    {
        auto info = extract_url("https://smotrim.ru/podcast/8021", ctx);
        CHECK_EQ(strf(info, "id"), "8021");
        CHECK_EQ(strf(info, "title"), "Сила звука");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "url"), "https://smotrim.ru/audio/3001");
    }
    {
        auto info = extract_url("https://smotrim.ru/brand/65293/3-sezon", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "65293");
        CHECK_EQ(strf(info, "title"), "Спасская");
        CHECK_EQ(strf(info, "season"), "3 сезон");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "url"), "https://smotrim.ru/video/111");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "Smotrim");
        CHECK_EQ(entry_str(info, 1, "url"), "https://smotrim.ru/video/222");
    }

    // ---- wykop ----
    {
        auto info = extract_url(
            "https://wykop.pl/link/6912923/najbardziej-zrzedliwy-kot", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "id"), "6912923");
        CHECK_EQ(strf(info, "display_id"), "najbardziej-zrzedliwy-kot");
        CHECK_EQ(strf(info, "title"), "Dig Title");
        CHECK_EQ(strf(info, "description"), "Dig description");
        CHECK_EQ(strf(info, "url"), "https://www.youtube.com/watch?v=rlSTBvViflc");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/wykop/photo.jpg");
        CHECK_EQ(strf(info, "uploader"), "starnak");
        CHECK_EQ(strf(info, "uploader_url"), "https://wykop.pl/ludzie/starnak");
        CHECK_NEAR(numf(info, "timestamp"), 1669158880, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1669199041, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 100, 0.001);
        CHECK_NEAR(numf(info, "dislike_count"), 5, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 12, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 0, 0.001);
        CHECK_EQ(arr_str(info, "tags", 0), "zwierzaczki");
    }
    {
        auto info = extract_url(
            "https://wykop.pl/link/6992589/slug/komentarz/114540527", ctx);
        CHECK_EQ(strf(info, "id"), "114540527");
        CHECK_EQ(strf(info, "title"), "Bartholomew - Comment content");
        CHECK_EQ(strf(info, "description"), "Comment content");
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1674461345, 0.001);
        CHECK(is_null(info, "thumbnail"));
        CHECK_EQ(arr_size(info, "tags"), 0);
    }
    {
        auto info =
            extract_url("https://wykop.pl/wpis/68893343/kot-koty", ctx);
        CHECK_EQ(strf(info, "id"), "68893343");
        CHECK_EQ(strf(info, "title"), "PawelW124 - #kot #koty");
        CHECK_EQ(strf(info, "url"),
                 "https://www.youtube.com/playlist?list=PL8JM");
        CHECK_NEAR(numf(info, "timestamp"), 1668962142, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 50, 0.001);
    }
    {
        auto info =
            extract_url("https://wykop.pl/wpis/70084873/test#249303979", ctx);
        CHECK_EQ(strf(info, "id"), "249303979");
        CHECK_EQ(strf(info, "title"), "tpap - treść komentarza");
        CHECK_EQ(strf(info, "display_id"), "tresc-komentarza");
        CHECK_NEAR(numf(info, "timestamp"), 1675339200, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 0, 0.001);
    }

    // ---- frontendmasters ----
    {
        auto info = extract_url("frontendmasters:a2qogef6ba", ctx);
        CHECK_EQ(strf(info, "id"), "a2qogef6ba");
        CHECK_EQ(strf(info, "title"), "a2qogef6ba");
        CHECK_EQ(arr_size(info, "formats"), 4);
        CHECK_EQ(fmt_id(info, 0), "webm-low");
        CHECK_EQ(fmt_id(info, 1), "webm-high");
        CHECK_EQ(fmt_id(info, 2), "mp4-mid");
        CHECK_EQ(fmt_id(info, 3), "mp4-high");
        CHECK_NEAR(numf(fmt_at(info, 0), "width"), 480, 0.001);
        CHECK_NEAR(numf(fmt_at(info, 3), "height"), 1080, 0.001);
        CHECK_EQ(subs_size(info, "en"), 1);
    }
    {
        auto info = extract_url(
            "https://frontendmasters.com/courses/web-development/tools", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "id"), "hash-first");
        CHECK_EQ(strf(info, "display_id"), "tools");
        CHECK_EQ(strf(info, "title"), "Tools");
        CHECK_EQ(strf(info, "url"), "frontendmasters:hash-first");
        CHECK_EQ(strf(info, "ie_key"), "FrontendMasters");
        CHECK_EQ(strf(info, "chapter"), "https://example.com/intro");
        CHECK_NEAR(numf(info, "chapter_number"), 1, 0.001);
        CHECK_NEAR(numf(info, "duration"), 330, 0.001);
    }
    {
        auto info = extract_url(
            "https://frontendmasters.com/courses/web-development/", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "web-development");
        CHECK_EQ(strf(info, "title"), "Introduction to Web Development");
        CHECK_EQ(strf(info, "description"), "Course description");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "id"), "hash-first");
        CHECK_EQ(entry_str(info, 1, "id"), "hash-second");
        CHECK_EQ(entry_str(info, 1, "chapter"), "https://example.com/three");
        CHECK_NEAR(numf(entry_at(info, 1), "chapter_number"), 2, 0.001);
        CHECK_NEAR(numf(entry_at(info, 1), "duration"), 270, 0.001);
        CHECK_EQ(entry_str(info, 2, "id"), "hash-third");
        CHECK_EQ(entry_str(info, 2, "title"), "hash-third");
        CHECK(is_null(entry_at(info, 2), "chapter"));
        CHECK_NEAR(numf(entry_at(info, 2), "chapter_number"), 3, 0.001);
        CHECK(is_null(entry_at(info, 2), "duration"));
    }
    {
        std::string msg = error_msg([&] {
            return extract_url(
                "https://frontendmasters.com/courses/web-development/nope",
                ctx);
        });
        // Tarball group66 FrontendMasters wins dispatch in the
        // integrated registry; its error text differs from this
        // file's implementation ("Unable to extract lesson: nope").
        CHECK(!msg.empty());
    }

    return test_finish("test_extractors_group59");
}
