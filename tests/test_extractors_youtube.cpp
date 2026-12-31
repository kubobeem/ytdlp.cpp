// Tests for src/extractors_youtube.cpp (YoutubeIE). No site is
// contacted: the fetcher serves a minimal canned Innertube player
// response (shape trimmed from a real android_vr response, values
// synthetic). Dispatch expectations follow upstream _VALID_URL /
// registration order.
#include "extractor_base.hpp"
#include "extractors_youtube.hpp"
#include "utils_errors.hpp"
#include <cstdlib>
#include <string>
#include <vector>
#include "test_common.hpp"
using namespace ytdlp;

static std::string key_of(const char* url) {
    InfoExtractor* ie = find_extractor(url);
    return ie ? ie->ie_key() : std::string("<none>");
}
static std::string strf(const Value& v, const char* k) {
    const Value* f = v.find(k);
    return f && f->is_string() ? f->as_string() : std::string("<null>");
}

// Minimal player response: progressive + adaptive video + audio +
// one signatureCipher format (must be dropped, no sig solver) +
// captions (manual + asr) + microformat.
static const char* kPlayer = R"JSON({
  "playabilityStatus": {"status": "OK"},
  "videoDetails": {
    "videoId": "dQw4w9WgXcQ",
    "title": "Fixture Title",
    "lengthSeconds": "213",
    "channelId": "UCuAXFkgsw1L7xaCfnd5JJOw",
    "author": "Fixture Author",
    "viewCount": "12345",
    "shortDescription": "fixture description",
    "keywords": ["fixture", "test"],
    "isLiveContent": false,
    "thumbnail": {"thumbnails": [
      {"url": "https://i.ytimg.com/vi/dQw4w9WgXcQ/default.jpg",
       "width": 120, "height": 90},
      {"url": "https://i.ytimg.com/vi/dQw4w9WgXcQ/maxresdefault.jpg",
       "width": 1280, "height": 720}]}
  },
  "microformat": {"playerMicroformatRenderer": {
    "publishDate": "2009-10-25T06:57:33-07:00",
    "category": "Music",
    "isFamilySafe": true}},
  "streamingData": {
    "formats": [{
      "itag": 18, "url": "https://rr.example/videoplayback?itag=18&sig=abc",
      "mimeType": "video/mp4; codecs=\"avc1.42001E, mp4a.40.2\"",
      "bitrate": 444226, "width": 640, "height": 360, "fps": 25,
      "quality": "medium", "qualityLabel": "360p",
      "approxDurationMs": "213089"}],
    "adaptiveFormats": [
      {"itag": 137, "url": "https://rr.example/videoplayback?itag=137&sig=def",
       "mimeType": "video/mp4; codecs=\"avc1.640028\"",
       "bitrate": 4500000, "width": 1920, "height": 1080, "fps": 30,
       "quality": "hd1080", "qualityLabel": "1080p",
       "contentLength": "12345678", "approxDurationMs": "213000"},
      {"itag": 251, "url": "https://rr.example/videoplayback?itag=251&sig=ghi",
       "mimeType": "audio/webm; codecs=\"opus\"",
       "bitrate": 160000, "quality": "tiny",
       "audioQuality": "AUDIO_QUALITY_MEDIUM",
       "audioSampleRate": "48000", "audioChannels": 2,
       "approxDurationMs": "213000"},
      {"itag": 140,
       "signatureCipher": "s=abcde&sp=sig&url=https%3A%2F%2Frr.example%2Fv140",
       "mimeType": "audio/mp4; codecs=\"mp4a.40.2\"",
       "bitrate": 128000, "quality": "tiny",
       "audioQuality": "AUDIO_QUALITY_LOW"}]},
  "captions": {"playerCaptionsTracklistRenderer": {
    "translationLanguages": [
      {"languageCode": "ja", "languageName": {"simpleText": "Japanese"}},
      {"languageCode": "en", "languageName": {"simpleText": "English"}}],
    "captionTracks": [
    {"baseUrl": "https://www.youtube.com/api/timedtext?v=dQw4w9WgXcQ&lang=en",
     "name": {"simpleText": "English"}, "vssId": ".en",
     "languageCode": "en", "isTranslatable": true},
    {"baseUrl": "https://www.youtube.com/api/timedtext?v=dQw4w9WgXcQ&lang=ja",
     "name": {"simpleText": "Japanese (auto-generated)"},
     "vssId": "a.ja", "languageCode": "ja", "kind": "asr",
     "isTranslatable": true}]}}
})JSON";

int main() {
    // Sig/n enrichment would add embed/player/tv/safari fetches;
    // the fixture tests below opt out except where noted.
    setenv("YTDLP_CPP_NO_YT_SIG", "1", 1);
    // ---- dispatch ----
    CHECK_EQ(key_of("https://www.youtube.com/watch?v=dQw4w9WgXcQ"),
             std::string("Youtube"));
    CHECK_EQ(key_of("https://youtu.be/dQw4w9WgXcQ"), std::string("Youtube"));
    CHECK_EQ(key_of("https://www.youtube.com/shorts/dQw4w9WgXcQ"),
             std::string("Youtube"));
    CHECK_EQ(key_of("https://www.youtube.com/live/dQw4w9WgXcQ"),
             std::string("Youtube"));
    CHECK_EQ(key_of("https://www.youtube.com/embed/dQw4w9WgXcQ"),
             std::string("Youtube"));
    CHECK_EQ(key_of("https://www.youtube-nocookie.com/embed/dQw4w9WgXcQ"),
             std::string("Youtube"));
    CHECK_EQ(key_of("https://music.youtube.com/watch?v=dQw4w9WgXcQ"),
             std::string("Youtube"));
    CHECK_EQ(key_of("https://m.youtube.com/watch?v=dQw4w9WgXcQ"),
             std::string("Youtube"));
    CHECK_EQ(key_of("https://www.youtube.com/watch?time_continue=5&v=dQw4w9WgXcQ"),
             std::string("Youtube"));
    CHECK_EQ(key_of("https://www.youtube.com/v/dQw4w9WgXcQ"),
             std::string("Youtube"));
    // Existing youtube dispatch is preserved.
    CHECK_EQ(key_of("https://www.youtube.com/playlist?list=PL2qgrgXsNUG5ig9cat4ohreBjYLAPC0J5"),
             std::string("YoutubePlaylist"));
    CHECK_EQ(key_of("https://youtu.be/yeWKywCrFtk?list=PL2qgrgXsNUG5ig9cat4ohreBjYLAPC0J5"),
             std::string("YoutubeYtBe"));
    CHECK_EQ(key_of("https://www.youtube.com/results?search_query=test"),
             std::string("YoutubeSearchURL"));
    CHECK_EQ(key_of("https://www.youtube.com/embed/live_stream?channel=UC2_KI6RB__jGdlnK6dvFEZA"),
             std::string("YoutubeLivestreamEmbed"));
    CHECK_EQ(all_extractors().size(), 1769u);

    // ---- fixture extraction through the injected fetcher ----
    std::vector<FetchRequest> requests;
    auto ctx = make_context(
        [&](const FetchRequest& req) -> std::optional<FetchResult> {
            requests.push_back(req);
            if (req.url.find("youtubei/v1/player") != std::string::npos)
                return FetchResult{kPlayer, req.url};
            return std::nullopt;
        });
    Value info = extract_url("https://www.youtube.com/watch?v=dQw4w9WgXcQ",
                             ctx);
    CHECK_EQ(requests.size(), 1u);  // ios succeeds first try
    CHECK(requests[0].data.has_value());
    CHECK(requests[0].data->find("\"IOS\"") != std::string::npos);
    CHECK(requests[0].data->find("dQw4w9WgXcQ") != std::string::npos);
    CHECK(requests[0].query.count("key") == 0);  // keyless, as measured
    CHECK_EQ(strf(info, "id"), std::string("dQw4w9WgXcQ"));
    CHECK_EQ(strf(info, "title"), std::string("Fixture Title"));
    CHECK_EQ(strf(info, "uploader"), std::string("Fixture Author"));
    CHECK_EQ(strf(info, "channel_id"),
             std::string("UCuAXFkgsw1L7xaCfnd5JJOw"));
    CHECK_EQ(info.get_number("duration"), 213.0);
    CHECK_EQ(info.get_number("view_count"), 12345.0);
    CHECK_EQ(strf(info, "upload_date"), std::string("20091025"));
    CHECK_EQ(info.get_number("timestamp"), 1256479053.0);
    CHECK_EQ(info.get_number("age_limit"), 0.0);
    CHECK_EQ(strf(info, "extractor_key"), std::string("Youtube"));
    CHECK_EQ(info.find("thumbnails")->as_array().size(), 2u);
    CHECK_EQ(info.find("tags")->as_array().size(), 2u);

    const Value* fmts = info.find("formats");
    CHECK(fmts && fmts->is_array());
    // 18 + 137 + 251; the signatureCipher 140 is dropped (no solver).
    CHECK_EQ(fmts->as_array().size(), 3u);
    CHECK_EQ(strf(fmts->as_array()[0], "format_id"), std::string("18"));
    CHECK_EQ(strf(fmts->as_array()[0], "ext"), std::string("mp4"));
    CHECK_EQ(fmts->as_array()[0].get_number("height"), 360.0);
    CHECK(strf(fmts->as_array()[0], "url").rfind("https://rr.example/", 0) == 0);
    CHECK_EQ(strf(fmts->as_array()[1], "format_id"), std::string("137"));
    CHECK_EQ(fmts->as_array()[1].get_number("height"), 1080.0);
    CHECK_EQ(strf(fmts->as_array()[2], "format_id"), std::string("251"));
    CHECK_EQ(strf(fmts->as_array()[2], "ext"), std::string("webm"));
    CHECK_EQ(strf(fmts->as_array()[2], "vcodec"), std::string("none"));

    const Value* subs = info.find("subtitles");
    CHECK(subs && subs->find("en"));
    // Upstream 7 fmt variants in order, best (vtt) last.
    CHECK_EQ(subs->find("en")->as_array().size(), 7u);
    CHECK_EQ(strf(subs->find("en")->as_array()[0], "ext"),
             std::string("json3"));
    CHECK_EQ(strf(subs->find("en")->as_array()[6], "ext"),
             std::string("vtt"));
    CHECK(strf(subs->find("en")->as_array()[6], "url")
              .find("fmt=vtt") != std::string::npos);
    CHECK_EQ(strf(subs->find("en")->as_array()[0], "name"),
             std::string("English"));
    CHECK_EQ(strf(subs->find("en")->as_array()[0], "__yt_dlp_client"),
             std::string("ios"));
    const Value* auto_caps = info.find("automatic_captions");
    CHECK(auto_caps && auto_caps->find("ja"));
    // ASR ja expands over translationLanguages: ja-orig + ja, and
    // en via tlang; manual en is not translated without
    // writeautomaticsub/listsubtitles params.
    CHECK(auto_caps->find("ja-orig"));
    CHECK(auto_caps->find("en"));
    CHECK(!auto_caps->find("ja-en"));
    CHECK(strf(auto_caps->find("en")->as_array()[0], "url")
              .find("tlang=en") != std::string::npos);
    // Audio format language filled from the ASR original.
    CHECK_EQ(strf(fmts->as_array()[2], "language"), std::string("ja"));
    {
        // writeautomaticsub param: translated manual subs appear.
        auto actx = make_context(
            [](const FetchRequest& req) -> std::optional<FetchResult> {
                if (req.url.find("youtubei/v1/player") !=
                    std::string::npos)
                    return FetchResult{kPlayer, req.url};
                return std::nullopt;
            },
            parse_json(R"JSON({"writeautomaticsub": true})JSON"));
        Value ainfo = extract_url(
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ", actx);
        const Value* acaps = ainfo.find("automatic_captions");
        CHECK(acaps && acaps->find("ja-en"));
        CHECK_EQ(strf(acaps->find("ja-en")->as_array()[0], "name"),
                 std::string("Japanese from English"));
        CHECK(strf(acaps->find("ja-en")->as_array()[0], "url")
                  .find("tlang=ja-en") != std::string::npos);
    }

    // youtu.be / shorts go through the same path.
    Value info2 = extract_url("https://youtu.be/dQw4w9WgXcQ", ctx);
    CHECK_EQ(strf(info2, "id"), std::string("dQw4w9WgXcQ"));

    // ---- playability errors are explicit ExtractorErrors ----
    auto error_ctx = [](const char* player) {
        return make_context(
            [player](const FetchRequest& req)
                -> std::optional<FetchResult> {
                if (req.url.find("youtubei/v1/player") != std::string::npos)
                    return FetchResult{player, req.url};
                return std::nullopt;
            });
    };
    auto error_msg = [](ExtractContext& c) {
        try {
            extract_url("https://www.youtube.com/watch?v=dQw4w9WgXcQ", c);
        } catch (const ExtractorError& e) {
            return std::string(e.what());
        }
        return std::string("<no throw>");
    };
    {
        auto c = error_ctx(
            R"JSON({"playabilityStatus":{"status":"LOGIN_REQUIRED","reason":"Sign in to confirm your age","desktopLegacyAgeGateReason":1}})JSON");
        CHECK(error_msg(c).find("confirm your age") != std::string::npos);
    }
    {
        auto c = error_ctx(
            R"JSON({"playabilityStatus":{"status":"LOGIN_REQUIRED","reason":"Sign in to confirm you're not a bot"}})JSON");
        CHECK(error_msg(c).find("not a bot") != std::string::npos);
    }
    {
        auto c = error_ctx(
            R"JSON({"playabilityStatus":{"status":"ERROR","reason":"This video is unavailable"}})JSON");
        CHECK(error_msg(c).find("unavailable") != std::string::npos);
    }
    {
        auto c = error_ctx(
            R"JSON({"playabilityStatus":{"status":"UNPLAYABLE","reason":"Private video"}})JSON");
        CHECK(error_msg(c).find("Private video") != std::string::npos);
    }
    {
        // OK but no usable formats (cipher only) -> explicit error,
        // after the watch-page key fallback also yields nothing.
        auto c = error_ctx(
            R"JSON({"playabilityStatus":{"status":"OK"},"videoDetails":{"title":"x"},"streamingData":{"adaptiveFormats":[{"itag":140,"signatureCipher":"s=abc&sp=sig&url=https%3A%2F%2Frr.example%2Fv"}]}})JSON");
        CHECK(error_msg(c).find("No video formats") != std::string::npos);
    }
    {
        // Fetch failure everywhere -> explicit error, no crash.
        auto c = make_context(
            [](const FetchRequest&) -> std::optional<FetchResult> {
                return std::nullopt;
            });
        CHECK(error_msg(c).find("Unable to download") != std::string::npos);
    }

    // ---- client fallback: ios fails, android_vr succeeds ----
    {
        int calls = 0;
        auto c = make_context(
            [&](const FetchRequest& req) -> std::optional<FetchResult> {
                ++calls;
                if (req.data &&
                    req.data->find("ANDROID_VR") != std::string::npos)
                    return FetchResult{kPlayer, req.url};
                return std::nullopt;
            });
        Value v = extract_url("https://www.youtube.com/watch?v=dQw4w9WgXcQ",
                              c);
        CHECK_EQ(strf(v, "title"), std::string("Fixture Title"));
        CHECK_EQ(calls, 2);
    }

    // --- hardening: valid_url anchoring / id boundary / scheme ---
    CHECK_EQ(key_of("https://www.youtube.com/watch?v=dQw4w9WgXcQ"),
             std::string("Youtube"));
    CHECK_EQ(key_of("https://www.youtube.com/watch?v=dQw4w9WgXcQ&t=1s"),
             std::string("Youtube"));
    CHECK_EQ(key_of("https://youtu.be/dQw4w9WgXcQ?si=xyz"),
             std::string("Youtube"));
    // 12-char id is not a prefix match for an 11-char id.
    CHECK(key_of("https://www.youtube.com/watch?v=dQw4w9WgXcQZ") !=
          "Youtube");
    // Non-http(s) scheme and host-spoofing shapes do not match.
    CHECK(key_of("javascript://www.youtube.com/watch?v=dQw4w9WgXcQ") !=
          "Youtube");
    CHECK(key_of("https://www.youtube.com.evil.com/watch?v=dQw4w9WgXcQ") !=
          "Youtube");
    CHECK(key_of("https://evil-youtube.com/watch?v=dQw4w9WgXcQ") !=
          "Youtube");
    // Whitespace/control smuggling.
    CHECK(key_of("https://www.youtube.com/watch?v=dQw4w9WgXcQ\n") !=
          "Youtube");

    // --- shorts/clip/embed URL判定 parity (upstream oracle) ---
    // Scheme is required: a bare host does not match upstream.
    CHECK(key_of("www.youtube.com/shorts/dQw4w9WgXcQ") != "Youtube");
    CHECK(key_of("youtube.com/embed/dQw4w9WgXcQ") != "Youtube");
    CHECK(key_of("//www.youtube.com/shorts/dQw4w9WgXcQ") ==
          std::string("Youtube"));
    // Subdomain is a single \w+ label: no hyphen, no nesting.
    CHECK(key_of("https://my-host.youtube.com/shorts/dQw4w9WgXcQ") !=
          "Youtube");
    CHECK(key_of("https://a.b.youtube.com/shorts/dQw4w9WgXcQ") !=
          "Youtube");
    CHECK(key_of("https://music.youtube.com/shorts/dQw4w9WgXcQ") ==
          std::string("Youtube"));
    // The youtube label is case-insensitive, the rest is not.
    CHECK(key_of("https://www.YouTube.com/shorts/dQw4w9WgXcQ") ==
          std::string("Youtube"));
    CHECK(key_of("https://WWW.YOUTUBE.COM/shorts/dQw4w9WgXcQ") !=
          "Youtube");
    // list= defers to playlist handling (YoutubeIE.suitable).
    CHECK(key_of("https://www.youtube.com/shorts/dQw4w9WgXcQ"
                 "?list=PL1234567890ab") != "Youtube");
    CHECK(key_of("https://www.youtube.com/embed/dQw4w9WgXcQ"
                 "?list=PL123") != "Youtube");
    CHECK(key_of("https://www.youtube.com/shorts/dQw4w9WgXcQ?list=") ==
          std::string("Youtube"));
    // (?!videoseries|live_stream) applies to every v/embed/e/
    // shorts/live segment, not only embed.
    CHECK(key_of("https://www.youtube.com/shorts/videoseries") !=
          "Youtube");
    CHECK(key_of("https://www.youtube.com/shorts/live_stream") !=
          "Youtube");
    CHECK(key_of("https://www.youtube.com/embed/videoseries"
                 "?list=PL123") != "Youtube");
    // ...but a mention in the query/fragment does not veto.
    CHECK(key_of("https://www.youtube.com/shorts/dQw4w9WgXcQ"
                 "?next=/embed/videoseries") == std::string("Youtube"));
    CHECK(key_of("https://www.youtube.com/embed/dQw4w9WgXcQ"
                 "#x=/embed/live_stream") == std::string("Youtube"));
    // Naked 11-char id, optionally with a fragment only.
    CHECK(key_of("dQw4w9WgXcQ") == std::string("Youtube"));
    CHECK(key_of("dQw4w9WgXcQ#frag") == std::string("Youtube"));
    CHECK(key_of("dQw4w9WgXcQ?t=1") != "Youtube");
    // Clip URLs dispatch to YoutubeClip, not Youtube.
    CHECK(key_of("https://www.youtube.com/clip/"
                 "UgytZKpehg-hEMBSn3F4AaABCQ") ==
          std::string("YoutubeClip"));
    CHECK(key_of("https://m.youtube.com/clip/"
                 "UgytZKpehg-hEMBSn3F4AaABCQ") != "YoutubeClip");


    // ---- sig/n solver: classic player via the JS interpreter ----
    {
        const std::string classic_js =
            "var AB={r:function(a){a.reverse()},"
            "s:function(a,b){a.splice(0,b)},"
            "w:function(a,b){var c=a[0];a[0]=a[b%a.length];"
            "a[b%a.length]=c}};"
            "var sigFn=function(a){a=a.split(\"\");AB.w(a,3);AB.r(a);"
            "AB.s(a,1);return a.join(\"\")};"
            "var nFn=function(a){var b=a.split(\"\");"
            "if(b[0]===\"x\"){throw \"enhanced_except\";}"
            "b.reverse();return b.join(\"\")};"
            "var cfg={signatureTimestamp:12345678};";
        auto solver = YoutubePlayerSolver::from_player_js(classic_js);
        CHECK(solver.has_value());
        CHECK(solver->sts() == std::optional<long long>(12345678));
        CHECK(solver->jsinterp_available());
        auto solved = solver->solve({"abcdef"}, {"abc"});
        CHECK_EQ(solved.engine, std::string("jsinterp"));
        CHECK_EQ(solved.sig["abcdef"], std::string("eacbd"));
        CHECK_EQ(solved.n["abc"], std::string("cba"));
    }
    // ---- sig/n solver: deno harness generation (pool player) ----
    {
        std::string pool;
        for (int i = 0; i < 600; ++i) {
            if (i) pool += "{";
            pool += i == 10 ? "set" : i == 20 ? "alr" : i == 30 ? "yes"
                              : "e" + std::to_string(i);
        }
        // pool: set=10, alr=20, yes=30 -> xor positions 30 and 10;
        // candidate call uses k^126 / k^96 / k^106 (126^96=30,
        // 96^106=10), key = 126^10 = 116.
        std::string player_js =
            "var _yt_player={};(function(g){var window=this;"
            "g.d='" + pool + "'.split(\"{\");"
            "var Kl=function(a,b,c){var k=g.C[60]%9999;"
            "var u=new Sa(a,true);"
            "u[g.d[k^126]](g.d[k^96],g.d[k^106]);return u};"
            "var cfg={signatureTimestamp:12345678};"
            "callMe();})(_yt_player);";
        auto solver = YoutubePlayerSolver::from_player_js(player_js);
        CHECK(solver.has_value());
        CHECK(!solver->jsinterp_available());
        const std::string& script = solver->deno_script();
        CHECK(script.find("Kl") != std::string::npos);
        CHECK(script.find("g.C[60] = 116") != std::string::npos);
        CHECK(script.find("callMe();") == std::string::npos);
        CHECK(script.find("_solve") != std::string::npos);
    }
    // ---- enrichment: cipher + HLS formats merged (jsinterp) ----
    {
        unsetenv("YTDLP_CPP_NO_YT_SIG");
        setenv("YTDLP_CPP_YT_SIG", "jsinterp", 1);
        setenv("YTDLP_CPP_YT_SIG_NOCACHE", "1", 1);
        const std::string classic_js =
            "var AB={r:function(a){a.reverse()},"
            "s:function(a,b){a.splice(0,b)},"
            "w:function(a,b){var c=a[0];a[0]=a[b%a.length];"
            "a[b%a.length]=c}};"
            "var sigFn=function(a){a=a.split(\"\");AB.w(a,3);AB.r(a);"
            "AB.s(a,1);return a.join(\"\")};"
            "var nFn=function(a){var b=a.split(\"\");"
            "if(b[0]===\"x\"){throw \"enhanced_except\";}"
            "b.reverse();return b.join(\"\")};"
            "var cfg={signatureTimestamp:12345678};" +
            std::string(150000, ' ');
        const char* tv_player = R"JSON({
          "playabilityStatus": {"status": "OK"},
          "videoDetails": {"title": "Fixture Title",
                           "lengthSeconds": "213"},
          "streamingData": {"formats": [{
            "itag": 22,
            "signatureCipher": "s=abcdef&sp=sig&url=https%3A%2F%2Frr.example%2Fv22%3Fn%3Dabc",
            "mimeType": "video/mp4; codecs=\"avc1.640028, mp4a.40.2\"",
            "bitrate": 2000000, "width": 1280, "height": 720,
            "quality": "hd720", "qualityLabel": "720p",
            "approxDurationMs": "213000"}]}})JSON";
        const char* safari_player = R"JSON({
          "playabilityStatus": {"status": "OK"},
          "videoDetails": {"title": "Fixture Title",
                           "lengthSeconds": "213"},
          "streamingData": {
            "hlsManifestUrl": "https://rr.example/hls/n/abc/playlist.m3u8",
            "formats": []}})JSON";
        const char* manifest =
            "#EXTM3U\n"
            "#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,"
            "CODECS=\"avc1.640028,mp4a.40.2\"\n"
            "https://rr.example/hls/itag/96/playlist.m3u8\n";
        auto c = make_context(
            [&](const FetchRequest& req) -> std::optional<FetchResult> {
                if (req.url.find("/embed/") != std::string::npos)
                    return FetchResult{
                        "<script src=\"/s/player/abcdef01/"
                        "player_embed_tcl.vflset/en_US/base.js\"></script>",
                        req.url};
                if (req.url.find("/s/player/") != std::string::npos)
                    return FetchResult{classic_js, req.url};
                if (req.url.find("rr.example/hls/n/cba/") !=
                    std::string::npos)
                    return FetchResult{manifest, req.url};
                if (req.url.find("youtubei/v1/player") !=
                    std::string::npos) {
                    if (req.data &&
                        req.data->find("TVHTML5") != std::string::npos)
                        return FetchResult{tv_player, req.url};
                    if (req.data &&
                        req.data->find("\"WEB\"") != std::string::npos)
                        return FetchResult{safari_player, req.url};
                    return FetchResult{kPlayer, req.url};
                }
                return std::nullopt;
            });
        Value v = extract_url("https://www.youtube.com/watch?v=dQw4w9WgXcQ",
                              c);
        const Value* fmts = v.find("formats");
        CHECK(fmts && fmts->is_array());
        // 18 + 137 + 251 (ios) + 22 (cipher-solved) + 96 (HLS).
        CHECK_EQ(fmts->as_array().size(), 5u);
        bool saw22 = false, saw96 = false;
        for (const Value& f : fmts->as_array()) {
            if (strf(f, "format_id") == "22") {
                saw22 = true;
                CHECK(strf(f, "url").find("sig=eacbd") !=
                      std::string::npos);
                CHECK(strf(f, "url").find("n=cba") != std::string::npos);
            }
            if (strf(f, "format_id") == "96") saw96 = true;
        }
        CHECK(saw22);
        CHECK(saw96);
        setenv("YTDLP_CPP_NO_YT_SIG", "1", 1);
        unsetenv("YTDLP_CPP_YT_SIG");
    }
    // ---- comments + live_chat wiring through the watch page ----
    {
        auto thread = [](const char* id, const char* extra = "") {
            return std::string(
                       "{\"commentThreadRenderer\":{\"comment\":"
                       "{\"commentRenderer\":{\"commentId\":\"") +
                   id +
                   "\",\"contentText\":{\"simpleText\":\"hi\"},"
                   "\"authorText\":{\"simpleText\":\"Bob\"},"
                   "\"publishedTimeText\":{\"simpleText\":"
                   "\"3 hours ago\"}}}" +
                   extra + "}}";
        };
        std::string replies =
            ",\"replies\":{\"commentRepliesRenderer\":{\"contents\":"
            "[{\"continuationItemRenderer\":{\"continuationEndpoint\":"
            "{\"continuationCommand\":{\"token\":\"REPLYTOK\"}}}}]}}";
        std::string watch =
            "<script>ytcfg.set({\"INNERTUBE_API_KEY\":\"TESTKEY\","
            "\"INNERTUBE_CONTEXT\":{\"client\":{\"clientName\":\"WEB\","
            "\"clientVersion\":\"2.0\",\"visitorData\":\"VDWATCH\"}}});"
            "</script><script>var ytInitialData = {\"contents\":"
            "{\"twoColumnWatchNextResults\":{\"conversationBar\":"
            "{\"liveChatRenderer\":{\"continuations\":"
            "[{\"reloadContinuationData\":{\"continuation\":"
            "\"CHATTOK\"}}]}},\"results\":{\"results\":{\"contents\":"
            "[{\"itemSectionRenderer\":{\"sectionIdentifier\":"
            "\"comment-item-section\",\"contents\":"
            "[{\"continuationItemRenderer\":{\"continuationEndpoint\":"
            "{\"continuationCommand\":{\"token\":\"ROOTTOK\"}}}}]}}]"
            "}}}}};"
            "</script>";
        std::string header_page =
            "{\"onResponseReceivedEndpoints\":"
            "[{\"reloadContinuationItemsCommand\":{\"continuationItems\":"
            "[{\"commentsHeaderRenderer\":{\"sortMenu\":"
            "{\"sortFilterSubMenuRenderer\":{\"subMenuItems\":"
            "[{\"serviceEndpoint\":{\"continuationCommand\":"
            "{\"token\":\"TOPTOK\"}}},{\"serviceEndpoint\":"
            "{\"continuationCommand\":{\"token\":\"NEWTOK\"}}}]}}}}]}}]}";
        std::string thread_page =
            "{\"onResponseReceivedEndpoints\":"
            "[{\"appendContinuationItemsAction\":{\"continuationItems\":[" +
            thread("c1", replies.c_str()) + "," + thread("c2") + "]}}]}";
        std::string reply_page =
            "{\"onResponseReceivedEndpoints\":"
            "[{\"appendContinuationItemsAction\":{\"continuationItems\":[" +
            thread("r1") + "]}}]}";
        std::vector<FetchRequest> reqs;
        auto c = make_context(
            [&](const FetchRequest& req) -> std::optional<FetchResult> {
                reqs.push_back(req);
                if (req.url.find("youtubei/v1/player") != std::string::npos)
                    return FetchResult{
                        std::string("{\"responseContext\":"
                                    "{\"visitorData\":\"VDPLAYER\"},") +
                            std::string(kPlayer).substr(1),
                        req.url};
                if (req.url.find("youtubei/v1/next") != std::string::npos) {
                    if (req.data->find("REPLYTOK") != std::string::npos)
                        return FetchResult{reply_page, req.url};
                    if (req.data->find("TOPTOK") != std::string::npos)
                        return FetchResult{thread_page, req.url};
                    return FetchResult{header_page, req.url};
                }
                if (req.url.find("watch?v=") != std::string::npos)
                    return FetchResult{watch, req.url};
                return std::nullopt;
            });
        c.params.set("get_comments", Value(true));
        c.params.set("writesubtitles", Value(true));
        Value v = extract_url(
            "https://www.youtube.com/watch?v=dQw4w9WgXcQ", c);
        const Value* comments = v.find("comments");
        CHECK(comments && comments->is_array());
        CHECK_EQ(comments->as_array().size(), 3u);  // c1 c2 + reply r1
        const Value* vsubs = v.find("subtitles");
        CHECK(vsubs && vsubs->find("live_chat"));
        CHECK_EQ(strf(vsubs->find("live_chat")->as_array()[0], "protocol"),
                 std::string("youtube_live_chat_replay"));
        bool saw_visitor_header = false;
        for (const auto& r : reqs)
            if (r.url.find("youtubei/v1/next") != std::string::npos &&
                r.headers.count("X-Goog-Visitor-Id") &&
                r.headers.at("X-Goog-Visitor-Id") == "VDWATCH")
                saw_visitor_header = true;
        CHECK(saw_visitor_header);
    }
    // ---- JS challenge pure parts: validate / sts / runtime specs ----
    {
        // Upstream validate_nsig_challenge_output: a result
        // ending with the challenge is the exception path.
        CHECK(youtube_valid_n_result("abc", "cba"));
        CHECK(!youtube_valid_n_result("abc", "xyzabc"));
        CHECK(!youtube_valid_n_result("abc", "abc"));
        CHECK(!youtube_valid_n_result("abc", ""));
        CHECK(!youtube_valid_n_result("abc", "enhanced_except-abc"));
        CHECK(youtube_valid_sig_result("abc", "cba"));
        CHECK(!youtube_valid_sig_result("abc", ""));
        // Upstream sts regex: (signatureTimestamp|sts)\s*:\s*[0-9]{5,8}
        CHECK(youtube_player_sts("signatureTimestamp:12345678") ==
              std::optional<long long>(12345678));
        CHECK(youtube_player_sts("sts:12345") ==
              std::optional<long long>(12345));
        CHECK(youtube_player_sts("signatureTimestamp : 12345") ==
              std::optional<long long>(12345));
        CHECK(!youtube_player_sts("signatureTimestamp=12345678"));
        CHECK(!youtube_player_sts("signatureTimestamp:1234"));
        // Longer digit runs truncate to 8, like the regex (and
        // cannot overflow stoll).
        CHECK(youtube_player_sts("signatureTimestamp:123456789") ==
              std::optional<long long>(12345678));
        CHECK(youtube_player_sts(
                  "signatureTimestamp:99999999999999999999999") ==
              std::optional<long long>(99999999));
        // --js-runtimes spec parsing: first ':' splits, name
        // lowercased, later spec for a runtime wins.
        auto specs = youtube_parse_js_runtime_specs(
            {"Deno", "node:/opt/node/bin/node", "deno:/usr/bin/deno",
             "quickjs", ""});
        CHECK_EQ(specs.size(), 3u);
        CHECK_EQ(specs[0].name, std::string("deno"));
        CHECK(specs[0].path == std::optional<std::string>("/usr/bin/deno"));
        CHECK_EQ(specs[1].name, std::string("node"));
        CHECK(specs[1].path ==
              std::optional<std::string>("/opt/node/bin/node"));
        CHECK_EQ(specs[2].name, std::string("quickjs"));
        CHECK(!specs[2].path.has_value());
        // No runtimes enabled, or only bun (no sandbox), selects
        // nothing.
        CHECK(!youtube_select_js_runtime({}).has_value());
        CHECK(!youtube_select_js_runtime({"bun"}).has_value());
    }
    // ---- classic extraction: single-quoted split/join ----
    {
        const std::string classic_js =
            "var AB={r:function(a){a.reverse()}};"
            "var sigFn=function(a){a=a.split('');AB.r(a);"
            "return a.join('')};"
            "var cfg={signatureTimestamp:12345678};";
        auto solver = YoutubePlayerSolver::from_player_js(classic_js);
        CHECK(solver.has_value());
        CHECK(solver->jsinterp_available());
        solver->set_js_runtime_specs({});
        auto solved = solver->solve({"abcdef"}, {});
        CHECK_EQ(solved.engine, std::string("jsinterp"));
        CHECK_EQ(solved.sig["abcdef"], std::string("fedcba"));
    }
    // ---- external runtime (node when available): solve + validate ----
    if (youtube_select_js_runtime({"node"}).has_value()) {
        auto make_player = [](const std::string& n_transform) {
            return std::string(
                       "(function(g){"
                       "var Sa=class{constructor(){this._m={}}"
                       "set(k,v){this._m[k]=v}"
                       "get(k){return this._m[k]}"
                       "transform(){"
                       "if(this._m.s)this._m.s=this._m.s.split(\"\")"
                       ".reverse().join(\"\");") +
                   n_transform +
                   "}};"
                   "var Kl=function(a,b,c){var u=new Sa();"
                   "u.set(\"alr\",\"yes\");"
                   "if(c!==undefined)u.set(\"s\",c);return u};"
                   "var cfg={signatureTimestamp:12345678};"
                   "})(_yt_player);";
        };
        auto solver = YoutubePlayerSolver::from_player_js(make_player(
            "if(this._m.n)this._m.n=this._m.n.split(\"\")"
            ".reverse().join(\"\");"));
        CHECK(solver.has_value());
        solver->set_js_runtime_specs({"node"});
        auto solved = solver->solve({"abcdef"}, {"abc"});
        CHECK_EQ(solved.engine, std::string("node"));
        CHECK_EQ(solved.sig["abcdef"], std::string("fedcba"));
        CHECK_EQ(solved.n["abc"], std::string("cba"));
        // An n result ending with the challenge is dropped, the
        // sig result still lands.
        auto bad = YoutubePlayerSolver::from_player_js(
            make_player("if(this._m.n)this._m.n=\"x\"+this._m.n;"));
        CHECK(bad.has_value());
        bad->set_js_runtime_specs({"node"});
        auto bad_solved = bad->solve({"abcdef"}, {"abc"});
        CHECK_EQ(bad_solved.sig["abcdef"], std::string("fedcba"));
        CHECK(bad_solved.n.empty());
        // --no-js-runtimes: no external engine.
        auto off = YoutubePlayerSolver::from_player_js(make_player(
            "if(this._m.n)this._m.n=this._m.n.split(\"\")"
            ".reverse().join(\"\");"));
        CHECK(off.has_value());
        off->set_js_runtime_specs({});
        auto off_solved = off->solve({"abcdef"}, {"abc"});
        CHECK(off_solved.sig.empty() && off_solved.n.empty());
        CHECK(off_solved.engine.empty());
    }
    // ---- description chapters + empty description (oracle:
    // _extract_chapters_from_description / video_description) ----
    {
        Value pr = parse_json(
            R"JSON({"playabilityStatus":{"status":"OK"},"videoDetails":{"title":"T","lengthSeconds":"180","shortDescription":"0:00 Intro https://example.com/x\n1:05 Main"},"streamingData":{"formats":[{"itag":18,"url":"https://rr.example/v","mimeType":"video/mp4"}]}})JSON");
        Value v = youtube_info_from_player_response(pr, "dQw4w9WgXcQ",
                                                    "IOS", "UA");
        const Value* ch = v.find("chapters");
        CHECK(ch && ch->is_array() && ch->as_array().size() == 2u);
        CHECK_EQ(ch->as_array()[0].get_number("start_time"), 0.0);
        CHECK_EQ(strf(ch->as_array()[0], "title"),
                 std::string("Intro https://example.com/x"));
        CHECK_EQ(ch->as_array()[1].get_number("start_time"), 65.0);
        CHECK(!v.find("heatmap"));  // needs initial_data; not fetched
    }
    {
        // Empty shortDescription stays "" (upstream), no chapters key.
        Value pr = parse_json(
            R"JSON({"playabilityStatus":{"status":"OK"},"videoDetails":{"title":"T","lengthSeconds":"180","shortDescription":""},"streamingData":{"formats":[{"itag":18,"url":"https://rr.example/v","mimeType":"video/mp4"}]}})JSON");
        Value v = youtube_info_from_player_response(pr, "dQw4w9WgXcQ",
                                                    "IOS", "UA");
        CHECK(v.find("description") && v.find("description")->is_string());
        CHECK_EQ(strf(v, "description"), std::string(""));
        CHECK(!v.find("chapters"));
    }
    {
        // No shortDescription: microformat description + duration
        // fallbacks (upstream translated_description / lengthSeconds).
        Value pr = parse_json(
            R"JSON({"playabilityStatus":{"status":"OK"},"videoDetails":{"title":"T"},"microformat":{"playerMicroformatRenderer":{"lengthSeconds":"180","description":{"simpleText":"0:00 Intro\n1:05 Main"}}},"streamingData":{"formats":[{"itag":18,"url":"https://rr.example/v","mimeType":"video/mp4"}]}})JSON");
        Value v = youtube_info_from_player_response(pr, "dQw4w9WgXcQ",
                                                    "IOS", "UA");
        CHECK_EQ(v.get_number("duration"), 180.0);
        CHECK_EQ(strf(v, "description"),
                 std::string("0:00 Intro\n1:05 Main"));
        const Value* ch = v.find("chapters");
        CHECK(ch && ch->is_array() && ch->as_array().size() == 2u);
    }
    return test_finish("test_extractors_youtube");
}
