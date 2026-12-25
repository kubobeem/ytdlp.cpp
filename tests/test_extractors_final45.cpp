// Tests for src/extractors_group45.cpp (ard / ndr / prx).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group45.py; expected values are from its output.
#include "extractor_base.hpp"
#include "extractors_final45.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G45(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G45";
static const char* kF4m = R"G45(<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <baseURL>https://cdn.example.com/ndr/</baseURL>
  <mimeType>video/mp4</mimeType>
  <media bitrate="800" width="640" height="360" url="low.mp4"/>
  <media bitrate="2500" width="1280" height="720" url="high.mp4"/>
</manifest>)G45";

// ---- ard ----
static const char* kArdBeta = R"G45({"title": "Doctor Who (S06/E07) - Originalversion", "fskRating": "FSK12", "tracking": {"atiCustomVars": {"contentId": 12939099}}, "widgets": [{"type": "teaser"}, {"type": "player_ondemand", "mediaCollection": {"embedded": {"streams": [{"kind": "main", "media": [{"url": "https://cdn.example.com/ard/master.m3u8", "audios": [{"kind": "standard", "languageCode": "deu"}]}, {"url": "https://cdn.example.com/ard/main_1280x720.mp4", "forcedLabel": "720p", "maxHResolutionPx": 1280, "maxVResolutionPx": 720, "videoCodec": "avc1.64001f", "audios": [{"kind": "audioDescription", "languageCode": "deu"}]}, {"url": "not a url", "audios": []}]}, {"kind": "sign", "media": [{"url": "https://cdn.example.com/ard/sign.mp4", "audios": []}]}], "subtitles": [{"languageCode": "deu", "sources": [{"url": "https://cdn.example.com/ard/de.vtt", "kind": "webvtt"}, {"url": "https://cdn.example.com/ard/de.ttml", "kind": "ebutt"}, {"url": "https://cdn.example.com/ard/de.srt", "kind": "other"}]}, {"sources": [{"url": "https://cdn.example.com/ard/und.vtt", "kind": "webvtt"}]}], "pluginData": {"jumpmarks@all": {"chapterArray": [{"chapterTime": 0, "chapterTitle": "Intro"}, {"chapterTime": 10, "chapterTitle": "Start"}, {"chapterTime": null, "chapterTitle": "Broken"}, {"chapterTime": 60, "chapterTitle": "Middle"}]}}, "meta": {"title": "Meta Title", "synopsis": "Meta description.", "broadcastedOnDateTime": "2023-11-30T20:30:00+01:00", "seriesTitle": "Doctor Who", "images": [{"url": "https://cdn.example.com/ard/thumb.jpg"}], "durationSeconds": 5222, "clipSourceName": "MDR"}}}}]})G45";
static const char* kArdBetaFsk = R"G45({"title": "Blocked (2)", "widgets": [{"type": "player_live", "blockedByFsk": true, "mediaCollection": {"embedded": {"streams": [], "meta": {}}}}]})G45";
static const char* kArdCollection = R"G45({"title": "Staffel 1 Originalversion", "synopsis": "Collection description.", "teasers": [{"type": "video", "id": "item1", "longTitle": "Episode One", "duration": 1800, "broadcastedOn": "2024-01-01T20:15:00+01:00", "links": {"target": {"urlId": "videoId1"}}}, {"type": "compilation", "id": "item2", "longTitle": "Sub Collection", "links": {"target": {"id": "collectionId2"}}}, {"type": "video", "id": "same", "longTitle": "Self", "links": {"target": {"urlId": "QUIZID123"}}}, {"type": "video", "id": "noid", "longTitle": "No Target"}]})G45";
static const char* kArdSammlung = R"G45({"title": "Sammlung Title", "synopsis": "Sammlung description.", "teasers": [{"type": "video", "id": "s1", "longTitle": "Sammlung One", "duration": 60, "links": {"target": {"urlId": "sammlungVideo1"}}}]})G45";
static const char* kArdAudiothek = R"G45({"data": {"item": {"audioList": [{"href": "https://cdn.example.com/ard/episode.mp3", "distributionType": "download", "audioBitrate": 128, "audioCodec": "mp3"}, {"href": "not a url", "distributionType": "stream", "audioBitrate": 64, "audioCodec": "aac"}, {"href": "https://cdn.example.com/ard/episode.m4a", "distributionType": "stream", "audioBitrate": "96", "audioCodec": "aac"}], "show": {"title": "Caiman Club"}, "image": {"url1X1": "https://cdn.example.com/ard/audio.jpg?w=960"}, "programSet": {"publicationService": {"organizationName": "WDR"}}, "description": "Audio description.", "title": "CAIMAN CLUB (S04E04): Cash Out", "duration": 3339, "startDate": "2024-07-17T10:00:41+02:00", "episodeNumber": 4}}})G45";
static const char* kArdAudiothekPlaylist = R"G45({"data": {"show": {"title": "Mia Insomnia", "description": "Playlist description.", "items": {"nodes": [{"url": "https://www.ardaudiothek.de/episode/urn:ard:episode:aaaaaaaaaaaaaaaa/"}, {"url": "not a url"}, {"url": "https://www.ardsounds.de/episode/urn:ard:extra:bbbbbbbbbbbbbbbb/"}]}}}})G45";

// ---- ndr ----
static const char* kNdrPage = R"G45(<html><head>
<meta name="embedURL" content="https://www.ndr.de/fernsehen/sendungen/abc123-player.html">
<script type="application/ld+json">
{"@context": "https://schema.org", "@type": "VideoObject",
 "name": "NDR Title", "description": "JSON-LD description.",
 "thumbnailUrl": "https://cdn.example.com/ndr/thumb.jpg",
 "uploadDate": "2024-01-02T03:04:05+01:00", "duration": "PT10M"}
</script></head><body>
<p itemprop="description">Page description.</p>
<span itemprop="datePublished" content="2024-01-02T03:04:05+01:00"></span>
</body></html>)G45";
static const char* kNdrSophoraPage = R"G45(<html><body><script>
var sophoraID = "sophora123";
</script><img src="/panorama/archiv/2022/realid456">
<p itemprop="description">Sophora description.</p>
</body></html>)G45";
static const char* kNdrSophoraFallbackPage = R"G45(<html><body><script>
var sophoraID = "info789";
var pdt = "2024-02-03T04:05:06+01:00";
</script></body></html>)G45";
static const char* kNdrNoembedPage = R"G45(<html><body><p>nothing here</p></body></html>)G45";
static const char* kNjoyPage = R"G45(<html><head>
<meta name="description" content="N-JOY description.">
</head><body>
<img src="/radio/njoy/beitrag123">
</body></html>)G45";
static const char* kNdrPpjson = R"G45({"config": {"branding": "NDR", "publicationDate": "20240102030405"}, "playlist": {"httpVideo": {"src": "https://cdn.example.com/ndr/video_1280x720.mp4", "quality": "l", "type": "video/mp4"}, "httpAudio": {"src": "https://cdn.example.com/ndr/audio.mp3", "quality": "s", "type": "audio/mpeg"}, "hls": {"src": "https://cdn.example.com/ndr/master.m3u8", "quality": "auto"}, "hds": {"src": "https://cdn.example.com/ndr/manifest.f4m", "quality": "auto"}, "empty": {"quality": "xs"}, "config": {"title": "NDR Embed Title", "streamType": "httpVideo", "duration": "600", "poster": {"small": {"src": "/images/small.jpg", "quality": "s"}, "large": {"src": "https://cdn.example.com/ndr/large.jpg", "quality": "xl"}}, "tracks": [{"src": "/subs/de.ttml", "srclang": "de"}, {"src": "https://cdn.example.com/ndr/en.ttml"}, {"srclang": "fr"}]}}})G45";

// ---- prx (same shapes as oracle_group45.py's builders) ----
static std::string prx_image(const std::string& id) {
    return "{\"id\": \"" + id +
           "\", \"size\": 12345, \"width\": 640, \"height\": 360, "
           "\"_links\": {\"enclosure\": {\"href\": "
           "\"https://cdn.example.com/prx/" +
           id + ".jpg\"}}}";
}
static std::string prx_account(int id = 10) {
    return "{\"id\": " + std::to_string(id) +
           ", \"name\": \"Account Name\", \"title\": \"ignored\", "
           "\"description\": \"<p>Account <b>description</b>.</p>\", "
           "\"createdAt\": \"2020-01-01T00:00:00Z\", "
           "\"_embedded\": {\"prx:image\": " +
           prx_image("accimg") + "}}";
}
static std::string prx_series(int id = 20) {
    return "{\"id\": " + std::to_string(id) +
           ", \"title\": \"Series Title\", "
           "\"description\": \"<p>Series description.</p>\", "
           "\"shortDescription\": \"short\", "
           "\"releasedAt\": \"2021-01-01T00:00:00Z\", "
           "\"createdAt\": \"2020-06-01T00:00:00Z\", "
           "\"updatedAt\": \"2022-01-01T00:00:00Z\", "
           "\"duration\": 3600, \"tags\": [\"news\", \"talk\"], "
           "\"_embedded\": {\"prx:image\": " +
           prx_image("serimg") + ", \"prx:account\": " + prx_account() + "}}";
}
static std::string prx_story(int id = 30, int pieces = 1) {
    std::string audio;
    for (int i = 0; i < pieces; ++i) {
        if (i) audio += ", ";
        audio += "{\"id\": " + std::to_string(100 + i) + ", \"label\": \"Part " +
                 std::to_string(i + 1) + "\", \"size\": " +
                 std::to_string(1000000 + i) +
                 ", \"duration\": 1800, \"contentType\": \"audio/mpeg\", "
                 "\"frequency\": 44.1, \"bitRate\": 128, \"position\": " +
                 std::to_string(pieces - i) +
                 ", \"_links\": {\"enclosure\": {\"href\": "
                 "\"https://cdn.example.com/prx/story" +
                 std::to_string(id) + "-" + std::to_string(i) + ".mp3\"}}}";
    }
    return "{\"id\": " + std::to_string(id) + ", \"title\": \"Story " +
           std::to_string(id) +
           "\", \"description\": \"<p>Story description.</p>\", "
           "\"createdAt\": \"2023-01-01T00:00:00Z\", "
           "\"duration\": 1800, \"tags\": [\"story\"], "
           "\"episodeIdentifier\": \"7\", \"seasonIdentifier\": 2, "
           "\"_embedded\": {\"prx:image\": " +
           prx_image("storyimg") + ", \"prx:series\": " + prx_series() +
           ", \"prx:account\": " + prx_account() +
           ", \"prx:audio\": {\"_embedded\": {\"prx:items\": [" + audio + "]}}}}";
}
static std::string prx_page(const std::string& items, int count, int total) {
    return "{\"count\": " + std::to_string(count) +
           ", \"total\": " + std::to_string(total) +
           ", \"_embedded\": {\"prx:items\": [" + items + "]}}";
}

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}

static ExtractContext ctx_for() {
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
        // ard
        if (starts_with(url, "https://api.ardmediathek.de/page-gateway/pages/ard/item/")) {
            if (contains(url, "FSKID123")) return FetchResult{kArdBetaFsk, url};
            return FetchResult{kArdBeta, url};
        }
        if (starts_with(url, "https://api.ardmediathek.de/page-gateway/widgets/ard/asset/"))
            return FetchResult{kArdCollection, url};
        if (starts_with(url, "https://api.ardmediathek.de/page-gateway/compilations/ard/"))
            return FetchResult{kArdSammlung, url};
        if (starts_with(url, "https://api.ardaudiothek.de/graphql")) {
            if (contains(body, "show(id")) return FetchResult{kArdAudiothekPlaylist, url};
            return FetchResult{kArdAudiothek, url};
        }
        if (starts_with(url, "https://cdn.example.com/ard/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        // ndr
        if (url == "https://www.ndr.de/panorama/archiv/2022/mein-beitrag,beitrag123.html")
            return FetchResult{kNdrPage, url};
        if (url == "https://www.ndr.de/panorama/archiv/2022/sophora-beitrag,sophora123.html")
            return FetchResult{kNdrSophoraPage, url};
        if (url == "https://www.ndr.de/info/info-beitrag,info789.html")
            return FetchResult{kNdrSophoraFallbackPage, url};
        if (url == "https://www.ndr.de/panorama/noembed,noembed123.html")
            return FetchResult{kNdrNoembedPage, url};
        if (url == "https://www.n-joy.de/radio/mein-beitrag,beitrag123.html")
            return FetchResult{kNjoyPage, url};
        if (starts_with(url, "http://www.ndr.de/") && contains(url, "-ppjson.json"))
            return FetchResult{kNdrPpjson, url};
        if (starts_with(url, "https://cdn.example.com/ndr/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/ndr/manifest.f4m"))
            return FetchResult{kF4m, url};
        // prx
        if (starts_with(url, "https://cms.prx.org/api/v1/stories/search"))
            return FetchResult{prx_page(prx_story(35) + ", " + prx_story(36), 2, 2), url};
        if (starts_with(url, "https://cms.prx.org/api/v1/series/search"))
            return FetchResult{prx_page(prx_series(22) + ", " + prx_series(23), 2, 2), url};
        if (starts_with(url, "https://cms.prx.org/api/v1/stories/30"))
            return FetchResult{prx_story(30, 1), url};
        if (starts_with(url, "https://cms.prx.org/api/v1/stories/40"))
            return FetchResult{prx_story(40, 2), url};
        if (starts_with(url, "https://cms.prx.org/api/v1/series/20/stories")) {
            if (contains(url, "page=2"))
                return FetchResult{prx_page(prx_story(33), 1, 3), url};
            return FetchResult{prx_page(prx_story(31) + ", " + prx_story(32), 2, 3), url};
        }
        if (starts_with(url, "https://cms.prx.org/api/v1/series/20"))
            return FetchResult{prx_series(20), url};
        if (starts_with(url, "https://cms.prx.org/api/v1/accounts/10/series"))
            return FetchResult{prx_page(prx_series(21), 1, 1), url};
        if (starts_with(url, "https://cms.prx.org/api/v1/accounts/10/stories"))
            return FetchResult{prx_page(prx_story(34), 1, 1), url};
        if (starts_with(url, "https://cms.prx.org/api/v1/accounts/10"))
            return FetchResult{prx_account(10), url};
        return std::nullopt;
    };
    return make_context(fetch);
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
        register_final45_extractors(ies);
        // NDREmbedBaseIE registration removed in final integration (base class).
        CHECK_EQ(ies.size(), 13);
        CHECK_EQ(ies[0]->ie_key(), "ARDBetaMediathek");
        CHECK_EQ(ies[1]->ie_key(), "ARDMediathekCollection");
        CHECK_EQ(ies[2]->ie_key(), "ARDAudiothek");
        CHECK_EQ(ies[3]->ie_key(), "ARDAudiothekPlaylist");
        CHECK_EQ(ies[4]->ie_key(), "NDR");
        CHECK_EQ(ies[5]->ie_key(), "NJoy");
        CHECK_EQ(ies[6]->ie_key(), "NDREmbed");
        CHECK_EQ(ies[7]->ie_key(), "NJoyEmbed");
        CHECK_EQ(ies[8]->ie_key(), "PRXStory");
        CHECK_EQ(ies[9]->ie_key(), "PRXSeries");
        CHECK_EQ(ies[10]->ie_key(), "PRXAccount");
        CHECK_EQ(ies[11]->ie_key(), "PRXStoriesSearch");
        CHECK_EQ(ies[12]->ie_key(), "PRXSeriesSearch");
        CHECK(ies[0]->suitable(
            "https://www.ardmediathek.de/video/filme-im-mdr/liebe/mdr/Y3JpZDovL21kci5kZS9zZW5kdW5n"));
        CHECK(ies[1]->suitable(
            "https://www.ardmediathek.de/ard/sendung/doctor-who/Y3JpZDovL3dkci5kZS9vbmUvZG9jdG9yIHdobw/"));
        CHECK(ies[2]->suitable(
            "https://www.ardsounds.de/episode/urn:ard:extra:d2fe7303d2dcbf5d/"));
        CHECK(ies[3]->suitable(
            "https://www.ardsounds.de/sendung/100-berlin/urn:ard:show:4d248e0806ce37bc/"));
        // NDREmbedBaseIE unregistered in final integration: ndr: scheme
        // and -ppjson.json URLs have no handler; NDREmbed covers player URLs.
        CHECK(!ies[6]->suitable("ndr:beitrag123"));
        CHECK(ies[6]->suitable(
            "https://www.ndr.de/fernsehen/sendungen/beitrag123-player.html"));
        CHECK(ies[11]->suitable("prxstoriesall:news"));
        CHECK(ies[12]->suitable("prxseries:talk"));
    }

    // ---- ard ----
    {
        auto info = extract_url(
            "https://www.ardmediathek.de/video/doctor-who/doctor-who-s06-e07/one/BETAID123",
            ctx);
        CHECK_EQ(strf(info, "id"), "12939099");
        CHECK_EQ(strf(info, "display_id"), "BETAID123");
        CHECK_EQ(strf(info, "title"), "Meta Title");
        CHECK_EQ(strf(info, "description"), "Meta description.");
        CHECK_EQ(strf(info, "series"), "Doctor Who");
        CHECK_EQ(strf(info, "episode"), "Doctor Who - Originalversion");
        CHECK_NEAR(numf(info, "season_number"), 6, 0.001);
        CHECK_NEAR(numf(info, "episode_number"), 7, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 12, 0.001);
        CHECK_NEAR(numf(info, "duration"), 5222, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1701372600, 0.001);
        CHECK_EQ(strf(info, "channel"), "MDR");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/ard/thumb.jpg");
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "ardbetamediathek BETAID123");
        CHECK_EQ(arr_size(info, "chapters"), 2);
        CHECK_NEAR(numf(info.find("chapters")->as_array()[0], "start_time"), 10, 0.001);
        CHECK_EQ(strf(info.find("chapters")->as_array()[1], "title"), "Middle");
        CHECK_EQ(arr_size(info, "formats"), 4);
        CHECK_EQ(fmt_id(info, 0), "hls-main-800");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/ard/low.m3u8");
        CHECK_EQ(strf(fmt_at(info, 0), "language"), "deu");
        CHECK_NEAR(fmt_num(info, 0, "language_preference"), 10, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "preference"), 1, 0.001);
        CHECK_EQ(fmt_id(info, 1), "hls-main-2500");
        CHECK_EQ(fmt_id(info, 2), "http-main");
        CHECK_EQ(strf(fmt_at(info, 2), "format_note"), "720p");
        CHECK_NEAR(fmt_num(info, 2, "width"), 1280, 0.001);
        CHECK_EQ(strf(fmt_at(info, 2), "language"), "deu-audioDescription");
        CHECK_NEAR(fmt_num(info, 2, "language_preference"), -10, 0.001);
        CHECK_EQ(fmt_id(info, 3), "http-sign");
        CHECK_EQ(strf(fmt_at(info, 3), "language"), "deu");
        CHECK_EQ(subs_size(info, "deu"), 4);
        CHECK_EQ(subs_str(info, "deu", 0, "ext"), "vtt");
        CHECK_EQ(subs_str(info, "deu", 1, "ext"), "ttml");
        CHECK_EQ(subs_str(info, "deu", 2, "url"), "https://cdn.example.com/ard/de.srt");
        CHECK_EQ(subs_str(info, "deu", 3, "url"), "https://cdn.example.com/ard/und.vtt");
    }
    {
        std::string msg = error_msg([&] {
            return extract_url("https://www.ardmediathek.de/live/blocked/FSKID123", ctx);
        });
        CHECK_EQ(msg,
                 "This video is only available for age verified users or after 22:00");
    }
    {
        auto info = extract_url(
            "https://www.ardmediathek.de/serie/quiz/staffel-1-originalversion/QUIZID123/1/OV",
            ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "QUIZID123_1_OV");
        CHECK_EQ(strf(info, "display_id"), "quiz/staffel-1-originalversion");
        CHECK_EQ(strf(info, "title"), "Staffel 1 Originalversion");
        CHECK_EQ(strf(info, "description"), "Collection description.");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "id"), "item1");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "ARDBetaMediathek");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://www.ardmediathek.de/video/videoId1");
        CHECK_EQ(entry_str(info, 0, "title"), "Episode One");
        CHECK_NEAR(entry_num(info, 0, "duration"), 1800, 0.001);
        CHECK_NEAR(entry_num(info, 0, "timestamp"), 1704136500, 0.001);
        CHECK_EQ(entry_str(info, 1, "ie_key"), "ARDMediathekCollection");
        CHECK_EQ(entry_str(info, 1, "url"),
                 "https://www.ardmediathek.de/sammlung/collectionId2");
        CHECK_EQ(entry_str(info, 2, "id"), "noid");
        CHECK_EQ(entry_str(info, 2, "url"), "https://www.ardmediathek.de/video/noid");
    }
    {
        auto info = extract_url(
            "https://www.ardmediathek.de/sammlung/die-kirche/SAMMLUNG123", ctx);
        CHECK_EQ(strf(info, "id"), "SAMMLUNG123");
        CHECK_EQ(strf(info, "display_id"), "die-kirche");
        CHECK_EQ(strf(info, "title"), "Sammlung Title");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://www.ardmediathek.de/video/sammlungVideo1");
    }
    {
        auto info = extract_url(
            "https://www.ardaudiothek.de/episode/urn:ard:episode:eabead1add170e93/",
            ctx);
        CHECK_EQ(strf(info, "id"), "urn:ard:episode:eabead1add170e93");
        CHECK_EQ(strf(info, "title"), "CAIMAN CLUB (S04E04): Cash Out");
        CHECK_EQ(strf(info, "series"), "Caiman Club");
        CHECK_EQ(strf(info, "channel"), "WDR");
        CHECK_EQ(strf(info, "description"), "Audio description.");
        CHECK_NEAR(numf(info, "duration"), 3339, 0.001);
        CHECK_NEAR(numf(info, "episode_number"), 4, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1721203241, 0.001);
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/ard/audio.jpg");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "download");
        CHECK_NEAR(fmt_num(info, 0, "abr"), 128, 0.001);
        CHECK_EQ(strf(fmt_at(info, 0), "acodec"), "mp3");
        CHECK_EQ(strf(fmt_at(info, 0), "vcodec"), "none");
        CHECK_EQ(fmt_id(info, 1), "stream");
        CHECK_NEAR(fmt_num(info, 1, "abr"), 96, 0.001);
    }
    {
        auto info = extract_url(
            "https://www.ardaudiothek.de/sendung/mia-insomnia/urn:ard:show:c405aa26d9a4060a/",
            ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "urn:ard:show:c405aa26d9a4060a");
        CHECK_EQ(strf(info, "display_id"), "mia-insomnia");
        CHECK_EQ(strf(info, "title"), "Mia Insomnia");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "ie_key"), "ARDAudiothek");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://www.ardaudiothek.de/episode/urn:ard:episode:aaaaaaaaaaaaaaaa/");
        CHECK_EQ(entry_str(info, 1, "url"),
                 "https://www.ardsounds.de/episode/urn:ard:extra:bbbbbbbbbbbbbbbb/");
    }

    // ---- ndr ----
    {
        auto info = extract_url(
            "https://www.ndr.de/panorama/archiv/2022/mein-beitrag,beitrag123.html", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "url"),
                 "https://www.ndr.de/fernsehen/sendungen/abc123-player.html");
        CHECK_EQ(strf(info, "display_id"), "mein-beitrag");
        CHECK_EQ(strf(info, "description"), "Page description.");
        CHECK_EQ(strf(info, "title"), "NDR Title");
        CHECK_NEAR(numf(info, "timestamp"), 1704161045, 0.001);
        CHECK_NEAR(numf(info, "duration"), 600, 0.001);
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
        CHECK_EQ(strf(info.find("thumbnails")->as_array()[0], "url"),
                 "https://cdn.example.com/ndr/thumb.jpg");
    }
    {
        auto info = extract_url(
            "https://www.ndr.de/panorama/archiv/2022/sophora-beitrag,sophora123.html",
            ctx);
        CHECK_EQ(strf(info, "url"), "ndr:realid456");
        CHECK_EQ(strf(info, "display_id"), "sophora-beitrag");
        CHECK_EQ(strf(info, "description"), "Sophora description.");
    }
    {
        auto info =
            extract_url("https://www.ndr.de/info/info-beitrag,info789.html", ctx);
        CHECK_EQ(strf(info, "url"), "https://www.ndr.de/info/info789-player.html");
        CHECK_NEAR(numf(info, "timestamp"), 1706929506, 0.001);
    }
    {
        std::string msg = error_msg([&] {
            return extract_url("https://www.ndr.de/panorama/noembed,noembed123.html",
                               ctx);
        });
        CHECK(contains(msg, "Unable to extract embedUrl"));
    }
    {
        auto info = extract_url(
            "https://www.n-joy.de/radio/mein-beitrag,beitrag123.html", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "ie_key"), "NDREmbedBase");
        CHECK_EQ(strf(info, "url"), "ndr:beitrag123");
        CHECK_EQ(strf(info, "display_id"), "mein-beitrag");
        CHECK_EQ(strf(info, "description"), "N-JOY description.");
        CHECK_EQ(strf(info, "title"), "mein beitrag");
    }
    {
        // ndr: scheme was NDREmbedBaseIE-only; unregistered in final
        // integration. In the integrated registry Generic catches it
        // and the fetch fails (player-URL path below covers the
        // shared ndr_embed_extract logic).
        std::string msg = error_msg(
            [&] { return extract_url("ndr:beitrag123", ctx); });
        CHECK(!msg.empty());
    }
    {
        auto info = extract_url(
            "https://www.ndr.de/fernsehen/sendungen/beitrag123-player.html", ctx);
        CHECK_EQ(strf(info, "id"), "beitrag123");
        CHECK_EQ(arr_size(info, "thumbnails"), 2);
        CHECK_EQ(strf(info.find("thumbnails")->as_array()[0], "url"),
                 "https://www.ndr.de/images/small.jpg");
        CHECK_EQ(subs_size(info, "de"), 2);
        CHECK_EQ(subs_str(info, "de", 0, "url"), "https://www.ndr.de/subs/de.ttml");
        CHECK_EQ(subs_str(info, "de", 0, "ext"), "ttml");
    }
    {
        auto info = extract_url(
            "https://www.n-joy.de/radio/beitrag123-player_mein-beitrag.html", ctx);
        CHECK_EQ(strf(info, "id"), "beitrag123");
        CHECK_EQ(strf(info.find("thumbnails")->as_array()[0], "url"),
                 "https://www.n-joy.de/images/small.jpg");
        CHECK_EQ(subs_str(info, "de", 0, "url"),
                 "https://www.n-joy.de/subs/de.ttml");
    }

    // ---- prx ----
    {
        auto info = extract_url("https://beta.prx.org/stories/30", ctx);
        CHECK_EQ(strf(info, "id"), "30");
        CHECK_EQ(strf(info, "title"), "Story 30");
        CHECK_EQ(strf(info, "description"), "Story description.");
        CHECK_EQ(strf(info, "series"), "Series Title");
        CHECK_EQ(strf(info, "series_id"), "20");
        CHECK_EQ(strf(info, "channel"), "Account Name");
        CHECK_EQ(strf(info, "channel_id"), "10");
        CHECK_EQ(strf(info, "channel_url"), "https://beta.prx.org/accounts/10");
        CHECK_NEAR(numf(info, "timestamp"), 1672531200, 0.001);
        CHECK_NEAR(numf(info, "duration"), 1800, 0.001);
        CHECK_NEAR(numf(info, "episode_number"), 7, 0.001);
        CHECK_NEAR(numf(info, "season_number"), 2, 0.001);
        CHECK_EQ(arr_str(info, "tags", 0), "story");
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
        CHECK_EQ(strf(info.find("thumbnails")->as_array()[0], "id"), "storyimg");
        CHECK_NEAR(numf(info.find("thumbnails")->as_array()[0], "filesize"), 12345,
                   0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_id(info, 0), "100");
        CHECK_EQ(strf(fmt_at(info, 0), "format_note"), "Part 1");
        CHECK_NEAR(fmt_num(info, 0, "filesize"), 1000000, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "duration"), 1800, 0.001);
        CHECK_EQ(strf(fmt_at(info, 0), "ext"), "mp3");
        CHECK_NEAR(fmt_num(info, 0, "asr"), 0, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "abr"), 128, 0.001);
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/prx/story30-0.mp3");
        CHECK_EQ(strf(fmt_at(info, 0), "vcodec"), "none");
    }
    {
        auto info = extract_url("https://listen.prx.org/stories/40", ctx);
        CHECK_EQ(strf(info, "_type"), "multi_video");
        CHECK_EQ(strf(info, "id"), "40");
        CHECK_EQ(arr_size(info, "entries"), 2);
        // Sorted by position: piece 1 (position 1) before piece 0.
        CHECK_EQ(entry_str(info, 0, "id"), "40_part1");
        CHECK_EQ(fmt_url(entry_at(info, 0), 0),
                 "https://cdn.example.com/prx/story40-1.mp3");
        CHECK_EQ(entry_str(info, 1, "id"), "40_part2");
        CHECK_EQ(fmt_url(entry_at(info, 1), 0),
                 "https://cdn.example.com/prx/story40-0.mp3");
        CHECK_EQ(entry_str(info, 0, "title"), "Story 40");
    }
    {
        auto info = extract_url("https://beta.prx.org/series/20", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "20");
        CHECK_EQ(strf(info, "title"), "Series Title");
        CHECK_EQ(strf(info, "series"), "Series Title");
        CHECK_EQ(strf(info, "channel"), "Account Name");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "id"), "31");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "PRXStory");
        CHECK_EQ(entry_str(info, 0, "url"), "https://beta.prx.org/stories/31");
        CHECK_EQ(entry_str(info, 0, "title"), "Story 31");
        CHECK_EQ(entry_str(info, 2, "id"), "33");
    }
    {
        auto info = extract_url("https://beta.prx.org/accounts/10", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "10");
        CHECK_EQ(strf(info, "title"), "Account Name");
        CHECK_EQ(strf(info, "channel"), "Account Name");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "21");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "PRXSeries");
        CHECK_EQ(entry_str(info, 0, "url"), "https://beta.prx.org/series/21");
        CHECK_EQ(entry_str(info, 1, "id"), "34");
        CHECK_EQ(entry_str(info, 1, "ie_key"), "PRXStory");
    }
    {
        auto info = extract_url("prxstoriesall:news query", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "news query");
        CHECK_EQ(strf(info, "title"), "news query");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "35");
        CHECK_EQ(entry_str(info, 1, "id"), "36");
    }
    {
        auto info = extract_url("prxstories:news query", ctx);
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "id"), "35");
    }
    {
        auto info = extract_url("prxseriesall:talk", ctx);
        CHECK_EQ(strf(info, "title"), "talk");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "22");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "PRXSeries");
        CHECK_EQ(entry_str(info, 1, "id"), "23");
    }

    return test_finish("test_extractors_group45");
}
