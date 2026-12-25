// Tests for src/extractors_group55.cpp (imgur / mlb / nfl / nytimes).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group55.py; expected values are from its output.
#include "extractor_base.hpp"
#include "extractors_final55.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G55(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G55";
static const char* kM3u8Audio = R"G55(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=128000,CODECS="mp4a.40.2"
audio.m3u8
)G55";

// ---- imgur ----
static const char* kImgurMedia = R"G55({"account_id": 12345, "account": {"username": " alice ", "avatar_url": "https://i.imgur.com/avatar.png"}, "upvote_count": 10, "downvote_count": 2, "comment_count": 3, "is_mature": true, "created_at": "2020-01-02T03:04:05Z", "updated_at": "2020-01-03T03:04:05Z", "media": [{"id": "A61SaA1", "type": "video", "url": "https://i.imgur.com/A61SaA1.mp4", "ext": "mp4", "width": 640, "height": 360, "size": 123456, "mime_type": "video/mp4", "metadata": {"is_animated": true, "has_sound": true, "title": " Meta Title ", "description": "Meta description", "duration": 12.5, "created_at": "2019-12-31T00:00:00Z", "updated_at": "2020-01-01T00:00:00Z"}}]})G55";
static const char* kImgurMediaImage = R"G55({"account_id": "678", "account": {"username": "bob"}, "upvote_count": "5", "is_mature": false, "created_at": "2021-06-01T00:00:00Z", "media": [{"id": "IMG2abc", "type": "image", "url": "https://i.imgur.com/IMG2abc.gif", "width": 320, "height": 240, "size": 9999, "mime_type": "image/gif", "metadata": {"is_animated": true, "has_sound": false, "description": "Discover the magic of the internet at Imgur"}}]})G55";
static const char* kImgurMediaStill = R"G55({"media": [{"id": "STILL1", "type": "image", "url": "https://i.imgur.com/STILL1.jpg", "metadata": {"is_animated": false}}]})G55";
static const char* kImgurPage = R"G55(<html><head>
<meta property="og:title" content="OG Title">
<meta property="og:description" content="OG description">
<meta property="og:video:width" content="800">
<meta property="og:video:height" content="450">
<meta property="og:image" content="https://i.imgur.com/A61SaA1h.jpg">
<meta name="twitter:player:stream" content="https://i.imgur.com/A61SaA1.mp4">
<meta name="twitter:player:stream:content_type" content="video/mp4">
<meta name="twitter:width" content="640">
<meta name="twitter:height" content="360">
</head><body>
<div class="video-elements"><source src="//i.imgur.com/A61SaA1.mp4" type="video/mp4"><source src="//i.imgur.com/A61SaA1.webm" type="video/webm"></div>
<script>var videoItem = {gifUrl: "//i.imgur.com/A61SaA1.gif", size: 54321};</script>
</body></html>)G55";
static const char* kImgurAlbumSingle = R"G55({"title": " Gallery Title ", "description": "Gallery description", "is_album": true, "media": [{"id": "VID1abc", "type": "video", "metadata": {"is_animated": true}}, {"id": "IMGx", "type": "image", "metadata": {"is_animated": false}}]})G55";
static const char* kImgurAlbumMulti = R"G55({"title": "Multi Gallery", "is_album": true, "media": [{"id": "VID1abc", "type": "video", "metadata": {}}, {"id": "VID2def", "type": "image", "metadata": {"is_animated": true}}, {"id": 12345, "type": "video", "metadata": {}}]})G55";
static const char* kImgurAlbumOne = R"G55({"title": "One Album", "description": "Album description", "is_album": true, "media": [{"id": "VID9xyz", "type": "video", "metadata": {}}]})G55";

// ---- mlb ----
static const char* kMlbDetails = R"G55({"id": "34698933", "title": "Ackley's spectacular catch", "description": "MLB description", "date": "2014-07-22T01:30:00Z", "duration": "1:06", "language": "EN", "playbacks": [{"name": "HLS", "url": "https://cdn.example.com/mlb/master.m3u8"}, {"name": "MP4_2500K_1280X720", "url": "https://cdn.example.com/mlb/video_1280x720_30_2500K.mp4"}, {"name": "MP4_800K_640X360", "url": "https://cdn.example.com/mlb/video.mp4"}, {"name": "EMPTY", "url": ""}], "image": {"cuts": [{"src": "https://cdn.example.com/mlb/thumb1.jpg", "width": 640, "height": 360}, {"src": "https://cdn.example.com/mlb/thumb2.jpg", "width": "320", "height": null}, {"width": 1, "height": 1}]}, "keywordsAll": [{"type": "closed_captions_location_en", "value": "https://cdn.example.com/mlb/en.srt"}, {"type": "player", "value": "someone"}, {"type": "closed_captions_location_es", "value": ""}]})G55";
static const char* kMlbVideo = R"G55({"data": {"mediaPlayback": [{"id": "c04a8863-f569-42e6-9f87-992393657614", "title": "MLB Video Title", "description": "MLB video description", "timestamp": "2014-07-22T01:30:00Z", "language": "ES", "feeds": [{"duration": "0:46", "closedCaptions": ["https://cdn.example.com/mlb/cc1.srt", "https://cdn.example.com/mlb/cc2.srt"], "image": {"cuts": [{"src": "https://cdn.example.com/mlb/vthumb.jpg", "width": 1280, "height": 720}]}, "playbacks": [{"name": "MP4_1200K_960X540", "url": "https://cdn.example.com/mlb/clip_960x540_25_1200K.mp4"}]}]}]}})G55";
static const char* kMlbSchedule = R"G55({"dates": [{"games": [{"gamePk": 661581, "rescheduleDate": "2022-07-03", "officialDate": "2022-07-03", "gameDate": "2022-07-03T17:05:00Z", "teams": {"away": {"team": {"name": "Wrong Away"}}, "home": {"team": {"name": "Wrong Home"}}}, "broadcasts": []}]}, {"games": [{"gamePk": 661581, "officialDate": "2022-07-02", "gameDate": "2022-07-02T17:05:00Z", "teams": {"away": {"team": {"name": "St. Louis Cardinals"}}, "home": {"team": {"name": "Philadelphia Phillies"}}}, "broadcasts": [{"homeAway": "home", "type": "TV", "language": "en", "mediaId": "media-home", "mediaState": {"mediaStateCode": "MEDIA_ON"}}, {"homeAway": "away", "type": "RADIO", "language": "en", "mediaId": "media-away", "mediaState": {"mediaStateCode": "MEDIA_ON"}}, {"homeAway": "home", "type": "RADIO", "language": "es", "mediaId": "media-err", "mediaState": {"mediaStateCode": "MEDIA_ON"}}, {"homeAway": "home", "type": "TV", "language": "en", "mediaId": "media-off", "mediaState": {"mediaStateCode": "MEDIA_OFF"}}, {"homeAway": "away", "type": "TV", "language": "en", "mediaId": null, "mediaState": {"mediaStateCode": "MEDIA_ON"}}]}]}]})G55";
static const char* kMlbPlaybackHome = R"G55({"data": {"initPlaybackSession": {"playback": {"url": "https://cdn.example.com/mlbtv/home.m3u8", "token": "tok-home"}}}})G55";
static const char* kMlbPlaybackAway = R"G55({"data": {"initPlaybackSession": {"playback": {"url": "https://cdn.example.com/mlbtv/away.m3u8", "token": "tok-away"}}}})G55";
static const char* kMlbPlaybackError = R"G55({"errors": [{"message": "blacked out"}], "data": {"initPlaybackSession": null}})G55";
static const char* kMlbArticlePage = R"G55(<html><head>
<meta property="og:title" content="Article Title">
</head><body><script>
window.initState = {"apolloCache": {"ROOT_QUERY": {"getArticle({\"slug\":\"x\"})": {
  "parts": [
    {"__typename": "Video", "type": "video", "slug": "first-video"},
    {"__typename": "Text", "type": "text", "slug": "ignored"},
    {"__typename": "Embed", "type": "video", "slug": "second-video"}
  ],
  "translationId": "36db7394-343c-4ea3-b8ca-ead2e61bca9a",
  "summary": "Article summary",
  "lastUpdatedDate": "2023-02-08T12:39:30Z"
}}}};
</script></body></html>)G55";

// ---- nfl ----
static std::string nfl_page(const std::string& config) {
    return "<html><body><script id=\"video-config-1234abcd-1234-1234-1234-"
           "123456789abc\">" +
           config + ";</script></body></html>";
}
static const char* kNflGame = R"G55({"id": 424242})G55";
static const char* kNflReplays = R"G55({"items": [{"subType": "Full Game", "mcpPlaybackId": "111"}, {"subType": "Condensed Game", "mcpPlaybackId": "222"}, {"subType": "All-22", "mcpPlaybackId": null}, {"subType": "Other", "mcpPlaybackId": "333"}]})G55";
static const char* kNflEpisode = R"G55({"mcpPlaybackId": "444"})G55";
static std::string nfl_asset(const std::string& mid) {
    return "{\"accessUrl\": \"https://cdn.example.com/nfl/asset-" + mid +
           ".m3u8\", \"metadata\": {\"event\": {\"def_title\": \"Asset " + mid +
           " Title\", \"def_description\": \"Asset description\", "
           "\"duration\": 157}, \"thumbnails\": [{\"url\": "
           "\"https://cdn.example.com/nfl/asset.jpg\"}, {\"url\": \"not a "
           "url\"}]}}";
}

// ---- nytimes ----
static const char* kNytVideo = R"G55({"data": {"video": {"promotionalHeadline": "NYT Video Title", "summary": "NYT summary", "firstPublished": "2014-04-28T12:02:12Z", "duration": 419000, "bylines": [{"renderedRepresentation": "By Brett Weiner"}, {"renderedRepresentation": "Jane Doe"}], "promotionalMedia": {"crops": [{"renditions": [{"name": "thumb", "width": 640, "height": 360, "url": "https://cdn.example.com/nyt/thumb.jpg"}, {"name": "small", "width": "320", "height": null, "url": "https://cdn.example.com/nyt/small.jpg"}, {"name": "bad", "url": "not a url"}]}]}, "renditions": [{"type": "hls", "url": "https://cdn.example.com/nyt/master.m3u8"}, {"type": "mp4-720", "url": "https://cdn.example.com/nyt/video.mp4", "width": 1280, "height": 720, "bitrate": 2500000, "fileSize": {"value": 50000000}}, {"type": "mpd", "url": "https://cdn.example.com/nyt/manifest.mpd"}, {"type": "thumbs", "url": "https://cdn.example.com/nyt/thumbs.jpg"}, {"type": "dup", "url": "https://cdn.example.com/nyt/video.mp4"}, {"type": "audio", "url": "https://cdn.example.com/nyt/audio.mp3", "bitrate": 128000}]}}})G55";
static std::string nyt_block(const std::string& source_id,
                             const std::string& typename_ = "Video",
                             const std::string& extra = "") {
    return "{\"__typename\": \"" + typename_ + "\", \"sourceId\": \"" +
           source_id +
           "\", \"bylines\": [{\"renderedRepresentation\": \"By Uploader\"}], "
           "\"duration\": 97500, \"firstPublished\": "
           "\"2023-11-29T14:00:00Z\", \"promotionalMedia\": {\"crops\": "
           "[{\"renditions\": [{\"width\": 640, \"height\": 360, \"url\": "
           "\"https://cdn.example.com/nyt/block.jpg\"}]}]}, \"renditions\": "
           "[{\"type\": \"mp4\", \"url\": "
           "\"https://cdn.example.com/nyt/block-" +
           source_id +
           ".mp4\", \"width\": 960, \"height\": 540, \"bitrate\": 1200000}]" +
           extra + "}";
}
static std::string nyt_article_page(const std::string& content) {
    return "<html><head><title>Article Headline - The New York Times</title>"
           "<meta property=\"og:description\" content=\"OG article "
           "description\"></head><body><script>window.__preloadedData = "
           "{\"initialData\": {\"data\": {\"article\": {\"sourceId\": "
           "\"100000009202270\", \"firstPublished\": "
           "\"2023-11-29T14:00:00Z\", \"bylines\": [{\"creators\": "
           "[{\"displayName\": \"Katie Rogers\"}, {\"displayName\": \"Second "
           "Creator\"}]}], \"promotionalMedia\": {\"assetCrops\": "
           "[{\"renditions\": [{\"width\": 1200, \"height\": 800, \"url\": "
           "\"https://cdn.example.com/nyt/article.jpg\"}]}]}, "
           "\"sprinkledBody\": {\"content\": " +
           content + "}}}}}; </script></body></html>";
}
static const char* kNytCookingGuide = R"G55(<html><head>
<meta property="og:title" content="How to Cook a Turkey">
<meta property="og:description" content="Guide description">
</head><body>
<div class="video-item" data-video-id="100000000000001"></div>
<div class="video-item extra" data-video-id="100000000000002"></div>
<div data-video-player-id="100000000000003"></div>
</body></html>)G55";
static const char* kNytCookingSingle = R"G55(<html><head>
<meta property="og:title" content="How to Make Mac and Cheese">
<meta property="og:description" content="Single guide description">
</head><body>
<div data-video-player-id="100000005835845"></div>
<p><span itemprop="author">Alison Roman</span></p>
</body></html>)G55";
static const char* kNytRecipePage = R"G55(<html><body><script id="__NEXT_DATA__" type="application/json">{"props": {"pageProps": {"recipe": {"id": 1017817, "title": "Cranberry Curd Tart", "topnote": "<p>Recipe <b>description</b>.</p>", "publishedAt": 1447804800, "contentAttribution": {"cardByline": "David Tanis"}, "videoSrc": "https://cdn.example.com/nyt/recipe.m3u8", "image": {"crops": {"recipe": ["https://cdn.example.com/nyt/recipe1.jpg", "not a url", "https://cdn.example.com/nyt/recipe2.jpg"]}}}}}}</script></body></html>)G55";

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string g_last_nyt_body;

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
        // imgur
        if (starts_with(url, "https://api.imgur.com/post/v1/media/")) {
            if (contains(url, "/media/A61SaA1")) return FetchResult{kImgurMedia, url};
            if (contains(url, "/media/IMG2abc")) return FetchResult{kImgurMediaImage, url};
            if (contains(url, "/media/STILL1")) return FetchResult{kImgurMediaStill, url};
        }
        if (starts_with(url, "https://api.imgur.com/post/v1/albums/")) {
            if (contains(url, "/albums/YcAQlkx")) return FetchResult{kImgurAlbumSingle, url};
            if (contains(url, "/albums/MULTI1")) return FetchResult{kImgurAlbumMulti, url};
            if (contains(url, "/albums/ALBUM1")) return FetchResult{kImgurAlbumOne, url};
            return std::nullopt;
        }
        if (starts_with(url, "https://i.imgur.com/") &&
            contains(url, ".gifv")) {
            if (contains(url, "A61SaA1")) return FetchResult{kImgurPage, url};
            return std::nullopt;
        }
        // mlb
        if (starts_with(url, "http://content.mlb.com/mlb/item/id/v1/"))
            return FetchResult{kMlbDetails, url};
        if (starts_with(url, "https://fastball-gateway.mlb.com/graphql"))
            return FetchResult{kMlbVideo, url};
        if (starts_with(url, "https://statsapi.mlb.com/api/v1/schedule"))
            return FetchResult{kMlbSchedule, url};
        if (starts_with(url, "https://media-gateway.mlb.com/graphql")) {
            if (contains(body, "media-home")) return FetchResult{kMlbPlaybackHome, url};
            if (contains(body, "media-err")) return FetchResult{kMlbPlaybackError, url};
            return FetchResult{kMlbPlaybackAway, url};
        }
        if (starts_with(url, "https://cdn.example.com/mlb/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/mlbtv/home.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/mlbtv/away.m3u8"))
            return FetchResult{kM3u8Audio, url};
        if (starts_with(url, "https://www.mlb.com/news/"))
            return FetchResult{kMlbArticlePage, url};
        // nfl
        if (starts_with(url, "https://www.nfl.com/videos/plain-video"))
            return FetchResult{nfl_page(
                                   R"({"live": false, "playlist": [{"id": "vid-1", "url": "https://cdn.example.com/nfl/video.mp4", "imageSrc": "https://cdn.example.com/nfl/poster.jpg", "title": "NFL Title", "description": "<p>NFL <b>description</b>.</p>"}]})"),
                               url};
        if (starts_with(url, "https://www.chiefs.com/listen/"))
            return FetchResult{nfl_page(
                                   R"({"playlist": [{"entityId": "audio-1", "url": "https://cdn.example.com/nfl/audio.mp3", "audio": true, "posterImage": "https://cdn.example.com/nfl/audio.jpg", "title": "NFL Audio", "description": "Audio description"}]})"),
                               url};
        if (starts_with(url, "https://www.nfl.com/videos/mcp-video"))
            return FetchResult{
                nfl_page(R"({"live": true, "playlist": [{"mcpID": "899441"}]})"),
                url};
        if (starts_with(url, "https://www.buffalobills.com/news/")) {
            std::string page =
                "<html><body><h1 class=\"nfl-c-article__title\"> Article "
                "<span>Title</span> </h1>" +
                nfl_page(
                    R"({"playlist": [{"id": "art-1", "url": "https://cdn.example.com/nfl/art1.mp4", "title": "Article Video One"}]})") +
                "\n" +
                nfl_page(
                    R"({"playlist": [{"id": "art-2", "url": "https://cdn.example.com/nfl/art2.m3u8", "title": "Article Video Two"}]})") +
                "</body></html>";
            return FetchResult{page, url};
        }
        if (starts_with(url, "https://api.nfl.com/play/v1/asset/")) {
            std::string mid = url.substr(url.rfind('/') + 1);
            return FetchResult{nfl_asset(mid), url};
        }
        if (starts_with(url, "https://api.nfl.com/football/v2/games/externalId/slug/"))
            return FetchResult{kNflGame, url};
        if (starts_with(url, "https://api.nfl.com/content/v1/videos/replays"))
            return FetchResult{kNflReplays, url};
        if (starts_with(url, "https://api.nfl.com/content/v1/videos/episodes/"))
            return FetchResult{kNflEpisode, url};
        if (starts_with(url, "https://cdn.example.com/nfl/asset-"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/nfl/art2.m3u8"))
            return FetchResult{kM3u8Master, url};
        // nytimes
        if (starts_with(url, "https://samizdat-graphql.nytimes.com/graphql/v2")) {
            g_last_nyt_body = body;
            return FetchResult{kNytVideo, url};
        }
        if (starts_with(url, "https://cdn.example.com/nyt/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/nyt/recipe.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://www.nytimes.com/2023/11/29/business/dealbook/"))
            return FetchResult{nyt_article_page(
                                   "[{\"__typename\": \"Paragraph\", "
                                   "\"summary\": {\"content\": [{\"text\": "
                                   "\"Summary text\"}]}}, {\"__typename\": "
                                   "\"Block\", \"media\": " +
                                   nyt_block("100000009202270") + "}]"),
                               url};
        if (starts_with(url, "https://www.nytimes.com/2023/12/02/business/air-traffic")) {
            std::string audio_block =
                "{\"__typename\": \"Audio\", \"sourceId\": \"222\", "
                "\"bylines\": [{\"renderedRepresentation\": \"By Uploader\"}], "
                "\"duration\": 97500, \"firstPublished\": "
                "\"2023-11-29T14:00:00Z\", \"promotionalMedia\": {\"crops\": "
                "[{\"renditions\": [{\"width\": 640, \"height\": 360, \"url\": "
                "\"https://cdn.example.com/nyt/block.jpg\"}]}]}, "
                "\"renditions\": [], \"fileUrl\": "
                "\"https://cdn.example.com/nyt/audio-article.mp3\"}";
            return FetchResult{nyt_article_page(
                                   "[{\"__typename\": \"Block\", \"media\": " +
                                   nyt_block("111") +
                                   "}, {\"__typename\": \"Block\", \"media\": " +
                                   audio_block + "}]"),
                               url};
        }
        if (starts_with(url, "https://www.nytimes.com/2025/04/30/well/move/")) {
            std::string lede_block =
                "{\"__typename\": \"Video\", \"bylines\": "
                "[{\"renderedRepresentation\": \"By Uploader\"}], \"duration\": "
                "97500, \"firstPublished\": \"2023-11-29T14:00:00Z\", "
                "\"promotionalMedia\": {\"crops\": [{\"renditions\": "
                "[{\"width\": 640, \"height\": 360, \"url\": "
                "\"https://cdn.example.com/nyt/block.jpg\"}]}]}, "
                "\"renditions\": [{\"type\": \"mp4\", \"url\": "
                "\"https://cdn.example.com/nyt/block-x.mp4\", \"width\": 960, "
                "\"height\": 540, \"bitrate\": 1200000}]}";
            return FetchResult{nyt_article_page(
                                   "[{\"__typename\": \"Block\", \"ledeMedia\": "
                                   "{\"media\": " +
                                   lede_block + "}}]"),
                               url};
        }
        if (starts_with(url, "https://www.nytimes.com/2023/09/29/health/"))
            return FetchResult{nyt_article_page(
                                   "[{\"__typename\": \"Paragraph\", "
                                   "\"summary\": {\"content\": [{\"text\": \"No "
                                   "media\"}]}}]"),
                               url};
        if (starts_with(url, "https://cooking.nytimes.com/guides/13-"))
            return FetchResult{kNytCookingGuide, url};
        if (starts_with(url, "https://cooking.nytimes.com/guides/50-"))
            return FetchResult{kNytCookingSingle, url};
        if (starts_with(url, "https://cooking.nytimes.com/recipes/"))
            return FetchResult{kNytRecipePage, url};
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
static std::string thumb_url(const Value& info, size_t i) {
    const Value* f = info.find("thumbnails");
    if (!f || !f->is_array() || i >= f->as_array().size()) return "\x01";
    return strf(f->as_array()[i], "url");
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
        register_final55_extractors(ies);
        CHECK_EQ(ies.size(), 15);
        CHECK_EQ(ies[0]->ie_key(), "ImgurGallery");
        CHECK_EQ(ies[2]->ie_key(), "Imgur");
        CHECK_EQ(ies[3]->ie_key(), "MLB");
        CHECK_EQ(ies[6]->ie_key(), "MLBArticle");
        CHECK_EQ(ies[7]->ie_key(), "NFL");
        CHECK_EQ(ies[10]->ie_key(), "NFLPlusEpisode");
        CHECK_EQ(ies[11]->ie_key(), "NYTimes");
        CHECK_EQ(ies[14]->ie_key(), "NYTimesCookingRecipe");
        // gallery URL routes to ImgurGallery, not Imgur (dropped lookahead)
        InfoExtractor* first = nullptr;
        for (auto& ie : ies)
            if (ie->suitable("https://imgur.com/gallery/YcAQlkx")) {
                first = ie.get();
                break;
            }
        CHECK(first != nullptr);
        CHECK_EQ(first ? first->ie_key() : "", "ImgurGallery");
        // c-<id> URL routes to MLB, not MLBVideo
        first = nullptr;
        for (auto& ie : ies)
            if (ie->suitable(
                    "https://www.mlb.com/mariners/video/catch/c-34698933")) {
                first = ie.get();
                break;
            }
        CHECK_EQ(first ? first->ie_key() : "", "MLB");
        CHECK(ies[7]->suitable("https://www.chiefs.com/listen/breakdown"));
        CHECK(ies[7]->suitable("https://www.buffalobills.com/video/clip"));
        CHECK(ies[13]->suitable(
            "https://cooking.nytimes.com/guides/13-how-to-cook-a-turkey"));
    }

    // ---- imgur ----
    {
        auto info = extract_url("https://imgur.com/A61SaA1", ctx);
        CHECK_EQ(strf(info, "id"), "A61SaA1");
        CHECK_EQ(strf(info, "title"), "Meta Title");
        CHECK_EQ(strf(info, "description"), "Meta description");
        CHECK_EQ(strf(info, "uploader"), "alice");
        CHECK_EQ(strf(info, "uploader_id"), "12345");
        CHECK_EQ(strf(info, "uploader_url"), "https://i.imgur.com/avatar.png");
        CHECK_NEAR(numf(info, "like_count"), 10, 0.001);
        CHECK_NEAR(numf(info, "dislike_count"), 2, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 3, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_NEAR(numf(info, "duration"), 12.5, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1577836800, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1577750400, 0.001);
        // video-elements sources + gif; twitter format deduped by URL
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_EQ(fmt_id(info, 0), "mp4");
        CHECK_EQ(fmt_url(info, 0), "https://i.imgur.com/A61SaA1.mp4");
        CHECK_NEAR(fmt_num(info, 0, "width"), 800, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "height"), 450, 0.001);
        CHECK_EQ(fmt_id(info, 1), "webm");
        CHECK_EQ(fmt_id(info, 2), "gif");
        CHECK_NEAR(fmt_num(info, 2, "filesize"), 54321, 0.001);
        CHECK_NEAR(fmt_num(info, 2, "preference"), -10, 0.001);
        CHECK_EQ(strf(fmt_at(info, 2), "vcodec"), "gif");
        CHECK_EQ(thumb_url(info, 0), "https://i.imgur.com/A61SaA1h.jpg");
    }
    {
        auto info = extract_url("https://imgur.com/IMG2abc", ctx);
        CHECK_EQ(strf(info, "id"), "IMG2abc");
        CHECK_EQ(strf(info, "uploader"), "bob");
        CHECK_EQ(strf(info, "uploader_id"), "678");
        CHECK_NEAR(numf(info, "like_count"), 5, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1622505600, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(strf(fmt_at(info, 0), "ext"), "gif");
        CHECK_EQ(strf(fmt_at(info, 0), "acodec"), "none");
        CHECK_NEAR(fmt_num(info, 0, "preference"), -10, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "filesize"), 9999, 0.001);
        const Value* thumbs = info.find("thumbnails");
        CHECK(thumbs && thumbs->is_null());
    }
    {
        std::string msg = error_msg(
            [&] { return extract_url("https://imgur.com/STILL1", ctx); });
        CHECK_EQ(msg, "STILL1 is not a video or animated image");
    }
    {
        auto info =
            extract_url("https://imgur.com/gallery/YcAQlkx", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "id"), "VID1abc");
        CHECK_EQ(strf(info, "ie_key"), "Imgur");
        CHECK_EQ(strf(info, "url"), "https://imgur.com/VID1abc");
        CHECK_EQ(strf(info, "title"), "Gallery Title");
        CHECK_EQ(strf(info, "description"), "Gallery description");
    }
    {
        auto info =
            extract_url("https://imgur.com/t/unmuted/MULTI1", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "MULTI1");
        CHECK_EQ(strf(info, "title"), "Multi Gallery");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "id"), "VID1abc");
        CHECK_EQ(entry_str(info, 1, "id"), "VID2def");
        CHECK_EQ(entry_str(info, 2, "id"), "12345");
        CHECK_EQ(entry_str(info, 2, "ie_key"), "Imgur");
    }
    {
        auto info =
            extract_url("https://imgur.com/gallery/NOTALBUM", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "id"), "NOTALBUM");
        CHECK_EQ(strf(info, "url"), "https://imgur.com/NOTALBUM");
    }
    {
        auto info = extract_url("https://imgur.com/a/ALBUM1", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "ALBUM1");
        CHECK_EQ(strf(info, "title"), "One Album");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "id"), "VID9xyz");
    }

    // ---- mlb ----
    {
        auto info = extract_url(
            "https://www.mlb.com/mariners/video/catch/c-34698933", ctx);
        CHECK_EQ(strf(info, "id"), "34698933");
        CHECK_EQ(strf(info, "title"), "Ackley's spectacular catch");
        CHECK_EQ(strf(info, "description"), "MLB description");
        CHECK_NEAR(numf(info, "duration"), 66, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1405992600, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 4);
        CHECK_EQ(fmt_id(info, 0), "HLS-800");
        CHECK_EQ(fmt_id(info, 1), "HLS-2500");
        CHECK_EQ(fmt_id(info, 2), "MP4_2500K_1280X720");
        CHECK_NEAR(fmt_num(info, 2, "width"), 1280, 0.001);
        CHECK_NEAR(fmt_num(info, 2, "height"), 720, 0.001);
        CHECK_NEAR(fmt_num(info, 2, "tbr"), 2500, 0.001);
        CHECK_NEAR(fmt_num(info, 2, "fps"), 30, 0.001);
        CHECK_EQ(fmt_id(info, 3), "MP4_800K_640X360");
        CHECK_EQ(arr_size(info, "thumbnails"), 2);
        CHECK_EQ(thumb_url(info, 0),
                 "https://cdn.example.com/mlb/thumb1.jpg");
        CHECK_EQ(subs_size(info, "en"), 1);
    }
    {
        auto info = extract_url(
            "https://www.mlb.com/mariners/video/catch-c34698933", ctx);
        CHECK_EQ(strf(info, "id"), "c04a8863-f569-42e6-9f87-992393657614");
        CHECK_EQ(strf(info, "title"), "MLB Video Title");
        CHECK_NEAR(numf(info, "duration"), 46, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_id(info, 0), "MP4_1200K_960X540");
        CHECK_NEAR(fmt_num(info, 0, "fps"), 25, 0.001);
        // Python bug replicated: subtitles is None
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->is_null());
    }
    {
        auto info = extract_url("https://www.mlb.com/tv/g661581", ctx);
        CHECK_EQ(strf(info, "id"), "661581");
        CHECK_EQ(strf(info, "title"),
                 "2022-07-02 - St. Louis Cardinals @ Philadelphia Phillies");
        CHECK(boolf(info, "is_live"));
        CHECK_NEAR(numf(info, "release_timestamp"), 1656781500, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_EQ(fmt_id(info, 0), "Home-TV-en-800");
        CHECK_EQ(strf(fmt_at(info, 0), "format_note"), "Home TV");
        CHECK_EQ(strf(fmt_at(info, 0), "language"), "en");
        CHECK_EQ(fmt_id(info, 2), "Away-RADIO-en-128");
        CHECK_EQ(strf(fmt_at(info, 2), "vcodec"), "none");
        CHECK_NEAR(fmt_num(info, 2, "source_preference"), 10, 0.001);
    }
    {
        auto info = extract_url(
            "https://www.mlb.com/news/manny-machado-robs", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "36db7394-343c-4ea3-b8ca-ead2e61bca9a");
        CHECK_EQ(strf(info, "title"), "Article Title");
        CHECK_EQ(strf(info, "description"), "Article summary");
        CHECK_NEAR(numf(info, "modified_timestamp"), 1675859970, 0.001);
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://www.mlb.com/video/first-video");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "MLBVideo");
        CHECK_EQ(entry_str(info, 1, "url"),
                 "https://www.mlb.com/video/second-video");
    }

    // ---- nfl ----
    {
        auto info =
            extract_url("https://www.nfl.com/videos/plain-video", ctx);
        CHECK_EQ(strf(info, "id"), "vid-1");
        CHECK_EQ(strf(info, "title"), "NFL Title");
        CHECK_EQ(strf(info, "description"), "NFL description.");
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/nfl/video.mp4");
        CHECK(!boolf(info, "is_live"));
        CHECK_EQ(thumb_url(info, 0),
                 "https://cdn.example.com/nfl/poster.jpg");
    }
    {
        auto info =
            extract_url("https://www.chiefs.com/listen/breakdown", ctx);
        CHECK_EQ(strf(info, "id"), "audio-1");
        CHECK_EQ(strf(info, "vcodec"), "none");
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/nfl/audio.mp3");
        CHECK_EQ(thumb_url(info, 0),
                 "https://cdn.example.com/nfl/audio.jpg");
    }
    {
        auto info =
            extract_url("https://www.nfl.com/videos/mcp-video", ctx);
        CHECK_EQ(strf(info, "id"), "899441");
        CHECK_EQ(strf(info, "title"), "Asset 899441 Title");
        CHECK(boolf(info, "is_live"));
        CHECK_NEAR(numf(info, "duration"), 157, 0.001);
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "anvato 899441");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
    }
    {
        auto info =
            extract_url("https://www.buffalobills.com/news/story", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "story");
        CHECK_EQ(strf(info, "title"), "Article Title");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "art-1");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://cdn.example.com/nfl/art1.mp4");
        CHECK_EQ(entry_str(info, 1, "id"), "art-2");
        CHECK_EQ(arr_size(entry_at(info, 1), "formats"), 2);
    }
    {
        auto info = extract_url(
            "https://www.nfl.com/plus/games/giants-at-vikings-2022-post-1/"
            "1572108",
            ctx);
        CHECK_EQ(strf(info, "id"), "1572108");
        CHECK_EQ(strf(info, "title"), "Asset 1572108 Title");
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "anvato 1572108");
    }
    {
        auto info = extract_url(
            "https://www.nfl.com/plus/games/giants-at-vikings-2022-post-1",
            ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "giants-at-vikings-2022-post-1");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "111");
        CHECK_EQ(entry_str(info, 1, "id"), "222");
    }
    {
        Value params = Value::object({});
        Value args = Value::object({});
        Value replay = Value::object({});
        replay.set("type", Value::array({Value("condensed_game")}));
        args.set("nflplusreplay", replay);
        params.set("extractor_args", args);
        auto typed_ctx = ctx_for(params);
        auto info = extract_url(
            "https://www.nfl.com/plus/games/giants-at-vikings-2022-post-1",
            typed_ctx);
        CHECK_EQ(strf(info, "id"), "222");
        CHECK_EQ(strf(info, "title"), "Asset 222 Title");
    }
    {
        auto info = extract_url(
            "https://www.nfl.com/plus/episodes/kurt-s-qb-insider", ctx);
        CHECK_EQ(strf(info, "id"), "444");
        CHECK_EQ(strf(info, "title"), "Asset 444 Title");
    }

    // ---- nytimes ----
    {
        auto info = extract_url(
            "https://www.nytimes.com/video/opinion/100000002847155/"
            "verbatim.html",
            ctx);
        CHECK_EQ(strf(info, "id"), "100000002847155");
        CHECK_EQ(strf(info, "title"), "NYT Video Title");
        CHECK_EQ(strf(info, "description"), "NYT summary");
        CHECK_EQ(strf(info, "creator"), "Brett Weiner, Jane Doe");
        CHECK_NEAR(numf(info, "duration"), 419, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1398686532, 0.001);
        // uuid5 chain matches Python's uuid.uuid5 computation
        CHECK(contains(g_last_nyt_body,
                       "nyt://video/88a5c80d-0382-575f-a377-8e6e7d63eb60"));
        CHECK_EQ(arr_size(info, "formats"), 4);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_id(info, 2), "mp4-720");
        CHECK_NEAR(fmt_num(info, 2, "filesize"), 50000000, 0.001);
        CHECK_NEAR(fmt_num(info, 2, "tbr"), 2500, 0.001);
        CHECK_EQ(fmt_id(info, 3), "audio");
        CHECK_NEAR(fmt_num(info, 3, "tbr"), 128, 0.001);
        CHECK_EQ(arr_size(info, "thumbnails"), 2);
        CHECK_EQ(thumb_url(info, 0),
                 "https://cdn.example.com/nyt/thumb.jpg");
    }
    {
        auto info = extract_url(
            "https://www.nytimes.com/2023/11/29/business/dealbook/"
            "kamala-harris-biden-voters.html",
            ctx);
        CHECK_EQ(strf(info, "id"), "100000009202270");
        CHECK_EQ(strf(info, "title"), "Article Headline");
        CHECK_EQ(strf(info, "description"), "Summary text");
        CHECK_EQ(strf(info, "uploader"), "By Uploader");
        CHECK_EQ(arr_str(info, "creators", 0), "Katie Rogers");
        CHECK_EQ(arr_str(info, "creators", 1), "Second Creator");
        CHECK_NEAR(numf(info, "duration"), 97.5, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1701266400, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_url(info, 0),
                 "https://cdn.example.com/nyt/block-100000009202270.mp4");
        CHECK_EQ(thumb_url(info, 0),
                 "https://cdn.example.com/nyt/block.jpg");
    }
    {
        auto info = extract_url(
            "https://www.nytimes.com/2025/04/30/well/move/"
            "hip-mobility-routine.html",
            ctx);
        // lede block without sourceId inherits the article sourceId
        CHECK_EQ(strf(info, "id"), "100000009202270");
        CHECK_EQ(strf(info, "description"), "OG article description");
        CHECK_EQ(fmt_url(info, 0),
                 "https://cdn.example.com/nyt/block-x.mp4");
    }
    {
        auto info = extract_url(
            "https://www.nytimes.com/2023/12/02/business/"
            "air-traffic-controllers-safety.html",
            ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "air-traffic-controllers-safety");
        CHECK_EQ(strf(info, "title"), "Article Headline");
        CHECK_EQ(thumb_url(info, 0),
                 "https://cdn.example.com/nyt/article.jpg");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "111");
        CHECK_EQ(entry_str(info, 1, "id"), "222");
        CHECK_EQ(fmt_url(entry_at(info, 1), 0),
                 "https://cdn.example.com/nyt/audio-article.mp3");
        CHECK_EQ(strf(fmt_at(entry_at(info, 1), 0), "vcodec"), "none");
    }
    {
        std::string msg = error_msg([&] {
            return extract_url(
                "https://www.nytimes.com/2023/09/29/health/"
                "mosquitoes-genetic-engineering.html",
                ctx);
        });
        CHECK_EQ(msg, "Unable to extract any media blocks from webpage");
    }
    {
        auto info = extract_url(
            "https://cooking.nytimes.com/guides/13-how-to-cook-a-turkey",
            ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "13-how-to-cook-a-turkey");
        CHECK_EQ(strf(info, "title"), "How to Cook a Turkey");
        CHECK_EQ(strf(info, "description"), "Guide description");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "id"), "100000000000001");
        CHECK_EQ(entry_str(info, 1, "id"), "100000000000002");
        CHECK_EQ(entry_str(info, 2, "id"), "100000000000003");
    }
    {
        auto info = extract_url(
            "https://cooking.nytimes.com/guides/50-how-to-make-mac-and-"
            "cheese",
            ctx);
        CHECK_EQ(strf(info, "id"), "100000005835845");
        CHECK_EQ(strf(info, "title"), "How to Make Mac and Cheese");
        CHECK_EQ(strf(info, "description"), "Single guide description");
        CHECK_EQ(strf(info, "creator"), "Alison Roman");
        CHECK_EQ(arr_size(info, "formats"), 4);
    }
    {
        auto info = extract_url(
            "https://cooking.nytimes.com/recipes/1017817-cranberry-curd-"
            "tart",
            ctx);
        CHECK_EQ(strf(info, "id"), "1017817");
        CHECK_EQ(strf(info, "title"), "Cranberry Curd Tart");
        CHECK_EQ(strf(info, "description"), "Recipe description.");
        CHECK_EQ(strf(info, "creator"), "David Tanis");
        CHECK_NEAR(numf(info, "timestamp"), 1447804800, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(arr_size(info, "thumbnails"), 2);
        CHECK_EQ(thumb_url(info, 1),
                 "https://cdn.example.com/nyt/recipe2.jpg");
    }

    return test_finish("test_extractors_group55");
}
