// Tests for src/extractors_youtube.cpp (YoutubeIE). No site is
// contacted: the fetcher serves a minimal canned Innertube player
// response (shape trimmed from a real android_vr response, values
// synthetic). Dispatch expectations follow upstream _VALID_URL /
// registration order.
#include "extractor_base.hpp"
#include "extractors_youtube.hpp"
#include "utils_errors.hpp"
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
  "captions": {"playerCaptionsTracklistRenderer": {"captionTracks": [
    {"baseUrl": "https://www.youtube.com/api/timedtext?v=dQw4w9WgXcQ&lang=en",
     "name": {"simpleText": "English"}, "languageCode": "en"},
    {"baseUrl": "https://www.youtube.com/api/timedtext?v=dQw4w9WgXcQ&lang=ja",
     "name": {"simpleText": "Japanese (auto-generated)"},
     "languageCode": "ja", "kind": "asr"}]}}
})JSON";

int main() {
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
    CHECK(strf(subs->find("en")->as_array()[0], "url")
              .find("fmt=vtt") != std::string::npos);
    const Value* auto_caps = info.find("automatic_captions");
    CHECK(auto_caps && auto_caps->find("ja"));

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

    return test_finish("test_extractors_youtube");
}
