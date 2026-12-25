// Tests for src/extractors_group39.cpp (site extractors, group 39:
// GameJolt / JioSaavn / Kuwo).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group39.py; expected values are from running it.
#include "extractor_base.hpp"
#include "extractors_group39.hpp"
#include "utils_url.hpp"

#include <cstdio>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G39(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G39";
static const char* kMpd = R"G39(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>)G39";

static const char* kGjPostVideo = R"G39({"id": 111, "hash": "abcd1234", "slug": "slug-abcd1234", "url": "https://gamejolt.com/p/slug-abcd1234", "leadStr": "Lead text", "lead_content": "{\"type\": \"doc\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"Hello \"}, {\"type\": \"text\", \"text\": \"#fnf\", \"marks\": [{\"type\": \"tag\", \"attrs\": {\"tag\": \"fnf\"}}]}, {\"type\": \"hardBreak\"}, {\"type\": \"text\", \"text\": \"world\", \"marks\": [{\"type\": \"tag\", \"attrs\": {\"tag\": \"gamedev\"}}]}]}, {\"type\": \"blockquote\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"quoted\"}]}]}]}", "has_article": false, "user": {"display_name": "Display Name", "name": "realname", "username": "someuser", "url": "/@someuser"}, "communities": [{"community": {"name": "Friday Night Funkin'"}, "channel": {"display_title": "Videos", "title": "videos"}}], "like_count": 42, "comment_count": 7, "added_on": 1633499590000, "published_on": 1633499655000, "videos": [{"view_count": 999, "media": [{"img_url": "https://cdn.example.com/gj/master.m3u8", "filetype": "application/vnd.apple.mpegurl", "type": "hls", "width": 1280, "height": 720, "filesize": 1000}, {"img_url": "https://cdn.example.com/gj/thumb.png", "filetype": "image/png", "type": "thumb", "width": 640, "height": 360, "filesize": 200}, {"img_url": "https://cdn.example.com/gj/video-card/clip.mp4", "filetype": "video/mp4", "type": "mp4", "width": 854, "height": 480, "filesize": 3000}]}]})G39";
static const char* kGjPostArticle = R"G39({"id": 111, "hash": "efgh5678", "slug": "slug-efgh5678", "url": "https://gamejolt.com/p/slug-efgh5678", "leadStr": "", "lead_content": "{\"type\": \"doc\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"Hello \"}, {\"type\": \"text\", \"text\": \"#fnf\", \"marks\": [{\"type\": \"tag\", \"attrs\": {\"tag\": \"fnf\"}}]}, {\"type\": \"hardBreak\"}, {\"type\": \"text\", \"text\": \"world\", \"marks\": [{\"type\": \"tag\", \"attrs\": {\"tag\": \"gamedev\"}}]}]}, {\"type\": \"blockquote\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"quoted\"}]}]}]}", "has_article": true, "user": {"display_name": "Display Name", "name": "realname", "username": "someuser", "url": "/@someuser"}, "communities": [{"community": {"name": "Friday Night Funkin'"}, "channel": {"display_title": "Videos", "title": "videos"}}], "like_count": 42, "comment_count": 7, "added_on": 1633499590000, "published_on": 1633499655000, "article_content": "{\"type\": \"doc\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"Article line 1\"}]}, {\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"Article line 2\"}]}]}", "videos": [{"view_count": 5, "media": [{"img_url": "https://cdn.example.com/gj/manifest.mpd", "filetype": "application/dash+xml", "type": "dash"}]}]})G39";
static const char* kGjPostGif = R"G39({"id": 111, "hash": "ijkl9012", "slug": "slug-ijkl9012", "url": "https://gamejolt.com/p/slug-ijkl9012", "leadStr": "Lead text", "lead_content": "{\"type\": \"doc\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"Hello \"}, {\"type\": \"text\", \"text\": \"#fnf\", \"marks\": [{\"type\": \"tag\", \"attrs\": {\"tag\": \"fnf\"}}]}, {\"type\": \"hardBreak\"}, {\"type\": \"text\", \"text\": \"world\", \"marks\": [{\"type\": \"tag\", \"attrs\": {\"tag\": \"gamedev\"}}]}]}, {\"type\": \"blockquote\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"quoted\"}]}]}]}", "has_article": false, "user": {"display_name": "Display Name", "name": "realname", "username": "someuser", "url": "/@someuser"}, "communities": [{"community": {"name": "Friday Night Funkin'"}, "channel": {"display_title": "Videos", "title": "videos"}}], "like_count": 42, "comment_count": 7, "added_on": 1633499590000, "published_on": 1633499655000, "media": [{"hash": "gifhash1", "filename": "dance.gif", "img_url": "https://cdn.example.com/gj/dance.gif", "filetype": "image/gif", "width": 480, "height": 270, "filesize": 500, "mediaserver_url": "https://cdn.example.com/gj/dance-ms.gif", "mediaserver_url_mp4": "https://cdn.example.com/gj/dance.mp4", "mediaserver_url_webm": "https://cdn.example.com/gj/dance.webm"}, {"hash": "pnghash1", "filename": "still.png", "img_url": "https://cdn.example.com/gj/still.png", "filetype": "image/png"}, {"hash": "gifhash2", "filename": "wave.gif", "img_url": "https://cdn.example.com/gj/wave.gif", "filetype": "image/gif", "width": 320, "height": 180, "filesize": 250}]})G39";
static const char* kGjPostEmbed = R"G39({"id": 111, "hash": "mnop3456", "slug": "slug-mnop3456", "url": "https://gamejolt.com/p/slug-mnop3456", "leadStr": "Lead text", "lead_content": "{\"type\": \"doc\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"Hello \"}, {\"type\": \"text\", \"text\": \"#fnf\", \"marks\": [{\"type\": \"tag\", \"attrs\": {\"tag\": \"fnf\"}}]}, {\"type\": \"hardBreak\"}, {\"type\": \"text\", \"text\": \"world\", \"marks\": [{\"type\": \"tag\", \"attrs\": {\"tag\": \"gamedev\"}}]}]}, {\"type\": \"blockquote\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"quoted\"}]}]}]}", "has_article": false, "user": {"display_name": "Display Name", "name": "realname", "username": "someuser", "url": "/@someuser"}, "communities": [{"community": {"name": "Friday Night Funkin'"}, "channel": {"display_title": "Videos", "title": "videos"}}], "like_count": 42, "comment_count": 7, "added_on": 1633499590000, "published_on": 1633499655000, "embeds": [{"url": "https://www.youtube.com/watch?v=abc123"}]})G39";
static const char* kGjPostPlain = R"G39({"id": 111, "hash": "qrst7890", "slug": "slug-qrst7890", "url": "https://gamejolt.com/p/slug-qrst7890", "leadStr": "Just text", "lead_content": "{\"type\": \"doc\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"Hello \"}, {\"type\": \"text\", \"text\": \"#fnf\", \"marks\": [{\"type\": \"tag\", \"attrs\": {\"tag\": \"fnf\"}}]}, {\"type\": \"hardBreak\"}, {\"type\": \"text\", \"text\": \"world\", \"marks\": [{\"type\": \"tag\", \"attrs\": {\"tag\": \"gamedev\"}}]}]}, {\"type\": \"blockquote\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"quoted\"}]}]}]}", "has_article": false, "user": {"name": "onlyname", "username": "onlyuser"}, "communities": [], "like_count": 42, "comment_count": 7, "added_on": 1633499590000, "published_on": 1633499655000})G39";
static const char* kGjComments1 = R"G39({"comments": [{"id": 501, "comment_content": "{\"type\": \"doc\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"First comment\"}]}]}", "posted_on": 1633500000000, "votes": 3, "parent_id": 0, "user": {"display_name": "Commenter", "username": "commenter", "image_avatar": "https://cdn.example.com/gj/avatar.png"}, "childComments": [{"id": 502, "comment_content": "{\"type\": \"doc\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"Reply text\"}]}]}", "posted_on": 1633500100000, "votes": 1, "parent_id": 501, "user": {"name": "Replier", "username": "replier", "image_avatar": "https://cdn.example.com/gj/avatar2.png"}}]}]})G39";
static const char* kGjComments2 = R"G39({"comments": []})G39";
static const char* kGjUser = R"G39({"id": 6116784, "display_name": "S. Blaze", "name": "blaze", "bio_content": "{\"type\": \"doc\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"Bio line\"}]}]}"})G39";
static const char* kGjGame = R"G39({"title": "Friday 4 Fun", "description_content": "{\"type\": \"doc\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"Game description\"}]}]}"})G39";
static const char* kGjSoundtrack = R"G39({"microdata": {"name": "Vs Oswald OST"}, "songs": [{"id": 184434, "title": "Menu Music", "url": "https://cdn.example.com/gj/menu.mp3", "posted_on": 1635190816000}, {"id": "184435", "title": "Extended", "url": "https://cdn.example.com/gj/extended.mp3", "posted_on": 1635190841000}]})G39";
static const char* kGjCommunity = R"G39({"name": "Friday Night Funkin'", "description_content": "{\"type\": \"doc\", \"content\": [{\"type\": \"paragraph\", \"content\": [{\"type\": \"text\", \"text\": \"Community description\"}]}]}"})G39";
static const char* kGjChannel = R"G39({"display_title": "Videos", "title": "videos"})G39";
static const char* kJsSong = R"G39({"id": "IcoLuefJ", "song": "Leja Re", "album": "The Album", "year": "2018", "image": "https://cdn.example.com/js/cover-150x150.jpg", "play_count": "12345", "language": "hindi", "perma_url": "https://www.jiosaavn.com/song/leja-re/OQsEfQFVUXk", "encrypted_media_url": "enc-IcoLuefJ", "primary_artists": "Artist One, Artist Two", "featured_artists": "Featured One", "more_info": {"album": "The Album (more)", "duration": "205", "label": "T-Series", "label_id": "34297", "label_url": "label/t-series-albums/6DLuXO3VoTo_", "release_date": "2018-11-24", "artistMap": {"primary_artists": [{"name": "Artist One"}, {"name": "Map Artist"}]}}})G39";
static const char* kJsSong2 = R"G39({"id": "Song2Id", "song": "Second Song", "album": "The Album", "year": "2018", "image": "https://cdn.example.com/js/cover-150x150.jpg", "play_count": "12345", "language": "hindi", "perma_url": "https://www.jiosaavn.com/song/second-song/Token2AB", "encrypted_media_url": "enc-Song2Id", "primary_artists": "Artist One, Artist Two", "featured_artists": "Featured One", "more_info": {"album": "The Album (more)", "duration": "205", "label": "T-Series", "label_id": "34297", "label_url": "label/t-series-albums/6DLuXO3VoTo_", "release_date": "2018-11-24", "artistMap": {"primary_artists": [{"name": "Artist One"}, {"name": "Map Artist"}]}}})G39";
static const char* kJsEpisode = R"G39({"id": "qqzh3RKZ", "title": "Non-Food Ways", "image": "https://cdn.example.com/js/ep-150x150.jpg", "play_count": 777, "language": "english", "year": 2021, "perma_url": "https://www.jiosaavn.com/shows/non-food/XFMcKICOCgc_", "starring": "Host One, Host Two", "more_info": {"encrypted_media_url": "enc-episode", "duration": 311, "description": "Episode description", "release_time": "2021-12-27 00:00:00", "show_title": "Holistic Lifestyle", "show_id": 52397, "season_title": "Season One", "season_no": "1", "season_id": "61273", "episode_number": "1", "label": "Saavn OG", "label_id": "1953876"}})G39";
static const char* kJsAlbum = R"G39({"title": "96", "songs": [{"id": "IcoLuefJ", "song": "Leja Re", "album": "The Album", "year": "2018", "image": "https://cdn.example.com/js/cover-150x150.jpg", "play_count": "12345", "language": "hindi", "perma_url": "https://www.jiosaavn.com/song/leja-re/OQsEfQFVUXk", "encrypted_media_url": "enc-IcoLuefJ", "primary_artists": "Artist One, Artist Two", "featured_artists": "Featured One", "more_info": {"album": "The Album (more)", "duration": "205", "label": "T-Series", "label_id": "34297", "label_url": "label/t-series-albums/6DLuXO3VoTo_", "release_date": "2018-11-24", "artistMap": {"primary_artists": [{"name": "Artist One"}, {"name": "Map Artist"}]}}}, {"id": "Song2Id", "song": "Second Song", "album": "The Album", "year": "2018", "image": "https://cdn.example.com/js/cover-150x150.jpg", "play_count": "12345", "language": "hindi", "perma_url": "https://www.jiosaavn.com/song/second-song/Token2AB", "encrypted_media_url": "enc-Song2Id", "primary_artists": "Artist One, Artist Two", "featured_artists": "Featured One", "more_info": {"album": "The Album (more)", "duration": "205", "label": "T-Series", "label_id": "34297", "label_url": "label/t-series-albums/6DLuXO3VoTo_", "release_date": "2018-11-24", "artistMap": {"primary_artists": [{"name": "Artist One"}, {"name": "Map Artist"}]}}}, {"id": "", "perma_url": "https://x/y"}]})G39";
static const char* kKwSongPage = R"G39(<html><body><p class="name" id="lrcName">爱我别走</p><a href="http://www.kuwo.cn/artist/content?name=歌手张震岳">歌手</a><div id="lrcContent">line one<br/>line two</div><a href="http://www.kuwo.cn/album/502294/">album</a></body></html>)G39";
static const char* kKwSongPageNolrc = R"G39(<html><body><p id="lrcName">心</p><div id="lrcContent">暂无</div></body></html>)G39";
static const char* kKwAlbumPage = R"G39(<html><body><div class="comm"><h1 title="Made Series">x</h1></div><div id="intro">Made Series简介：Album intro text</div><p class="listen"><a href="http://www.kuwo.cn/yinyue/635632/">a</a></p><p class="listen"><a href="http://www.kuwo.cn/yinyue/6446136/">b</a></p><p>发行时间：2008-01-22</p></body></html>)G39";
static const char* kKwChartPage = R"G39(<html><body><a href="http://www.kuwo.cn/yinyue/111">a</a><a href="http://www.kuwo.cn/yinyue/222">b</a></body></html>)G39";
static const char* kKwSingerPage = R"G39(<html><body><h1>Bruno Mars</h1><div data-artistid="12345" data-page="2"></div></body></html>)G39";
static const char* kKwSingerPage1 = R"G39(<div class="name"><a href="/yinyue/1001">a</a></div><div class="name"><a href="/yinyue/1002">b</a></div>)G39";
static const char* kKwSingerPage2 = R"G39(<div class="name"><a href="/yinyue/1003">c</a></div>)G39";
static const char* kKwCategoryPage = R"G39(<html><body><h1 title="八十年代精选">八十年代精选</h1><div id="intro">八十年代精选简介：这些都是属于八十年代的回忆！</div><script>var jsonm = {"musiclist": [{"musicrid": 8637501}, {"musicrid": "8637502"}]};</script></body></html>)G39";
static const char* kKwMvPage = R"G39(<html><body><h1 title="My HouseMV">My House<span title="2PM">2PM</span></h1></body></html>)G39";

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string payload(const std::string& inner) {
    return "{\"payload\": " + inner + "}";
}
static std::string payload_obj(const std::string& key, const char* obj) {
    return payload("{\"" + key + "\": " + obj + "}");
}
static std::string gj_items(std::vector<const char*> posts) {
    std::string out = "{\"items\": [";
    for (size_t i = 0; i < posts.size(); ++i) {
        if (i) out += ", ";
        out += "{\"action_resource_model\": ";
        out += posts[i];
        out += ", \"scroll_id\": \"scroll-x\"}";
    }
    out += "]}";
    return payload(out);
}
static std::string replace_all(std::string s, const std::string& from,
                               const std::string& to) {
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}
static std::string js_episode_n(int n) {
    std::string s = kJsEpisode;
    std::string nn = (n < 10 ? "0" : "") + std::to_string(n);
    s = replace_all(s, "qqzh3RKZ", "ep" + std::to_string(n));
    s = replace_all(s, "Non-Food Ways", "Episode " + std::to_string(n));
    s = replace_all(s, "XFMcKICOCgc_", "EpisodeToken" + nn + "_");
    s = replace_all(s, "enc-episode", "enc-ep" + std::to_string(n));
    s = replace_all(s, "\"episode_number\": \"1\"",
                    "\"episode_number\": \"" + std::to_string(n) + "\"");
    return s;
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
        std::string body = req.data.value_or("");
        // gamejolt
        const std::string gj = "https://gamejolt.com/site-api/";
        if (starts_with(url, gj)) {
            std::string path = url.substr(gj.size());
            if (starts_with(path, "web/posts/view/abcd1234"))
                return FetchResult{payload_obj("post", kGjPostVideo), url};
            if (starts_with(path, "web/posts/view/efgh5678"))
                return FetchResult{payload_obj("post", kGjPostArticle), url};
            if (starts_with(path, "web/posts/view/ijkl9012"))
                return FetchResult{payload_obj("post", kGjPostGif), url};
            if (starts_with(path, "web/posts/view/mnop3456"))
                return FetchResult{payload_obj("post", kGjPostEmbed), url};
            if (starts_with(path, "web/posts/view/qrst7890"))
                return FetchResult{payload_obj("post", kGjPostPlain), url};
            if (starts_with(path, "comments/Fireside_Post/111/hot"))
                return FetchResult{
                    payload(contains(path, "page=1") ? kGjComments1 : kGjComments2),
                    url};
            if (starts_with(path, "web/profile/@BlazikenSuperStar"))
                return FetchResult{payload_obj("user", kGjUser), url};
            if (starts_with(path, "web/posts/fetch/user/@BlazikenSuperStar"))
                return FetchResult{body.empty() ? gj_items({kGjPostPlain})
                                                : payload("{\"items\": []}"),
                                   url};
            if (starts_with(path, "web/discover/games/overview/657899"))
                return FetchResult{payload(kGjSoundtrack), url};
            if (starts_with(path, "web/discover/games/655124"))
                return FetchResult{payload_obj("game", kGjGame), url};
            if (starts_with(path, "web/posts/fetch/game/655124"))
                return FetchResult{body.empty()
                                       ? gj_items({kGjPostVideo, kGjPostGif})
                                       : payload("{\"items\": []}"),
                                   url};
            if (starts_with(path, "web/communities/view-channel/fnf/videos"))
                return FetchResult{payload_obj("channel", kGjChannel), url};
            if (starts_with(path, "web/communities/view-channel/fnf/featured"))
                return FetchResult{
                    payload("{\"channel\": {\"title\": \"featured\"}}"), url};
            if (starts_with(path, "web/communities/view/fnf"))
                return FetchResult{payload_obj("community", kGjCommunity), url};
            if (starts_with(path, "web/posts/fetch/community/fnf"))
                return FetchResult{body.empty() ? gj_items({kGjPostEmbed})
                                                : payload("{\"items\": []}"),
                                   url};
            if (starts_with(path, "web/search/users")) {
                if (contains(path, "page=1"))
                    return FetchResult{payload(
                                           "{\"count\": 3, \"perPage\": 2, \"users\": "
                                           "[{\"username\": \"alice\"}, "
                                           "{\"username\": \"bob\"}]}"),
                                       url};
                if (contains(path, "page=2"))
                    return FetchResult{payload(
                                           "{\"count\": 3, \"perPage\": 2, \"users\": "
                                           "[{\"username\": \"carol\"}]}"),
                                       url};
                return FetchResult{
                    payload("{\"count\": 3, \"perPage\": 2, \"users\": []}"), url};
            }
            if (starts_with(path, "web/search/games")) {
                if (contains(path, "page=1"))
                    return FetchResult{payload(
                                           "{\"gamesCount\": 1, \"perPage\": 50, "
                                           "\"games\": [{\"slug\": \"roblox-clone\", "
                                           "\"id\": 42}]}"),
                                       url};
                return FetchResult{
                    payload("{\"gamesCount\": 1, \"perPage\": 50, \"games\": []}"),
                    url};
            }
            if (starts_with(path, "web/search?q=")) {
                std::string items = gj_items({kGjPostPlain});
                // {"payload": {"items": [...]}} -> {"payload": {"posts": [...]}}
                items = replace_all(items, "\"items\"", "\"posts\"");
                return FetchResult{items, url};
            }
            if (starts_with(path, "web/posts/fetch/search/"))
                return FetchResult{payload("{\"items\": []}"), url};
            return std::nullopt;
        }
        if (starts_with(url, "https://cdn.example.com/gj/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/gj/manifest.mpd"))
            return FetchResult{kMpd, url};
        // jiosaavn
        if (starts_with(url, "https://www.jiosaavn.com/api.php")) {
            if (contains(body, "__call=song.generateAuthToken")) {
                std::string bitrate = contains(body, "bitrate=320")  ? "320"
                                      : contains(body, "bitrate=64") ? "64"
                                                                     : "128";
                std::string enc = "enc-unknown";
                size_t at = body.find("url=");
                if (at != std::string::npos) enc = body.substr(at + 4);
                if (bitrate == "320")
                    return FetchResult{"{\"auth_url\": \"https://cdn.example.com/js/" +
                                           enc + "-320.mp3\", \"type\": \"mp3\"}",
                                       url};
                if (bitrate == "64")
                    return FetchResult{
                        "{\"auth_url\": \"not a url\", \"type\": \"mp4\"}", url};
                return FetchResult{"{\"auth_url\": \"https://cdn.example.com/js/" +
                                       enc + "-" + bitrate +
                                       ".mp4\", \"type\": \"mp4\"}",
                                   url};
            }
            if (contains(url, "__call=show.getAllEpisodes")) {
                if (contains(url, "p=1&") || contains(url, "&p=1")) {
                    std::string out = "[";
                    for (int n = 1; n <= 10; ++n) {
                        if (n > 1) out += ", ";
                        out += js_episode_n(n);
                    }
                    out += "]";
                    return FetchResult{out, url};
                }
                return FetchResult{"[" + js_episode_n(11) + "]", url};
            }
            if (contains(url, "type=song"))
                return FetchResult{std::string("{\"songs\": [") + kJsSong + "]}",
                                   url};
            if (contains(url, "type=episode"))
                return FetchResult{std::string("{\"episodes\": [") + kJsEpisode +
                                       "]}",
                                   url};
            if (contains(url, "type=album")) return FetchResult{kJsAlbum, url};
            if (contains(url, "type=playlist")) {
                bool page1 = contains(url, "p=1&") || contains(url, "&p=1");
                std::string songs = page1
                                        ? std::string("[") + kJsSong + ", " +
                                              kJsSong2 + "]"
                                        : std::string("[") + kJsSong2 + "]";
                return FetchResult{"{\"listname\": \"Mood English\", "
                                   "\"list_count\": \"51\", \"songs\": " +
                                       songs + "}",
                                   url};
            }
            if (contains(url, "type=artist")) {
                if (contains(url, "p=0"))
                    return FetchResult{std::string("{\"name\": \"KR$NA\", "
                                                   "\"topSongs\": [") +
                                           kJsSong + ", " + kJsSong2 + "]}",
                                       url};
                return FetchResult{"{\"name\": \"KR$NA\", \"topSongs\": []}", url};
            }
            return std::nullopt;
        }
        if (starts_with(url, "https://www.jiosaavn.com/shows/talking-music/1/"))
            return FetchResult{
                "<html><script>window.__INITIAL_DATA__ = {\"showView\": "
                "{\"current_id\": \"show123\", \"show\": {\"title\": "
                "{\"text\": \"Talking Music\"}}}};</script></html>",
                url};
        // kuwo
        if (starts_with(url, "http://antiserver.kuwo.cn/anti.s")) {
            std::string rid;
            size_t at = url.find("rid=");
            if (at != std::string::npos) {
                size_t end = url.find('&', at);
                rid = url.substr(at + 4, end - at - 4);
            }
            std::string fmt;
            at = url.find("format=");
            if (at != std::string::npos) {
                size_t end = url.find('&', at);
                fmt = url.substr(at + 7, end - at - 7);
            }
            if (rid == "MUSIC_9999999") return FetchResult{"IPDeny", url};
            if (rid == "MUSIC_6480076" && fmt == "ape")
                return FetchResult{"IPDeny", url};
            if (fmt == "ape" || contains(url, "br=320kmp3") ||
                contains(url, "br=128kmp3") || fmt == "mkv" || fmt == "mp4")
                return FetchResult{"https://cdn.example.com/kuwo/" + rid + "." +
                                       fmt,
                                   url};
            return FetchResult{"not-a-url", url};
        }
        if (starts_with(url, "http://www.kuwo.cn/yinyue/635632"))
            return FetchResult{kKwSongPage, url};
        if (starts_with(url, "http://www.kuwo.cn/yinyue/6446136"))
            return FetchResult{kKwSongPageNolrc, url};
        if (starts_with(url, "http://www.kuwo.cn/yinyue/9999999"))
            return FetchResult{replace_all(kKwSongPage, "爱我别走", "Blocked"),
                               url};
        if (starts_with(url, "http://www.kuwo.cn/yinyue/5555555"))
            return FetchResult{
                "<html><body>对不起，该歌曲由于版权问题已被下线，将返回网站首页"
                "</body></html>",
                "http://www.kuwo.cn/"};
        if (starts_with(url, "http://www.kuwo.cn/album/502294"))
            return FetchResult{kKwAlbumPage, url};
        if (starts_with(url, "http://yinyue.kuwo.cn/billboard_"))
            return FetchResult{kKwChartPage, url};
        if (starts_with(url, "http://www.kuwo.cn/mingxing/bruno+mars"))
            return FetchResult{kKwSingerPage, url};
        if (starts_with(url, "http://www.kuwo.cn/artist/contentMusicsAjax"))
            return FetchResult{contains(url, "pn=0") ? kKwSingerPage1
                                                     : kKwSingerPage2,
                               url};
        if (starts_with(url, "http://yinyue.kuwo.cn/yy/cinfo_86375"))
            return FetchResult{kKwCategoryPage, url};
        if (starts_with(url, "http://www.kuwo.cn/mv/6480076"))
            return FetchResult{kKwMvPage, url};
        if (starts_with(url, "http://www.kuwo.cn/yy/st/mvurl"))
            return FetchResult{"https://cdn.example.com/kuwo/mv.mp4", url};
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
static size_t arr_size(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_array()) ? f->as_array().size() : 0;
}
static std::string arr_str(const Value& v, const char* key, size_t i) {
    const Value* f = v.find(key);
    if (!f || !f->is_array() || i >= f->as_array().size())
        return std::string("\x01");
    const Value& e = f->as_array()[i];
    return e.is_string() ? e.as_string() : std::string("\x01");
}
static std::string fmt_str(const Value& info, size_t i, const char* key) {
    const Value* f = getf(info, "formats");
    if (!f || !f->is_array() || i >= f->as_array().size())
        return std::string("\x01");
    return strf(f->as_array()[i], key);
}
static double fmt_num(const Value& info, size_t i, const char* key) {
    const Value* f = getf(info, "formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return -1;
    return numf(f->as_array()[i], key);
}
static std::string entry_str(const Value& info, size_t i, const char* key) {
    const Value* e = getf(info, "entries");
    if (!e || !e->is_array() || i >= e->as_array().size())
        return std::string("\x01");
    return strf(e->as_array()[i], key);
}
static double entry_num(const Value& info, size_t i, const char* key) {
    const Value* e = getf(info, "entries");
    if (!e || !e->is_array() || i >= e->as_array().size()) return -1;
    return numf(e->as_array()[i], key);
}

int main() {
    auto ctx = ctx_for();

    // registration: 18 concrete extractors
    {
        std::vector<std::shared_ptr<InfoExtractor>> out;
        register_group39_extractors(out);
        CHECK_EQ(out.size(), 18);
        CHECK_EQ(out[0]->ie_key(), "GameJolt");
        CHECK_EQ(out[6]->ie_key(), "JioSaavnSong");
        CHECK_EQ(out[12]->ie_key(), "Kuwo");
        CHECK(!out[12]->working());
        CHECK(out[0]->working());
    }

    // ---- gamejolt post (video) ----
    {
        auto info = extract_url("https://gamejolt.com/p/slug-abcd1234", ctx);
        CHECK_EQ(strf(info, "id"), "abcd1234");
        CHECK_EQ(strf(info, "extractor_key"), "GameJolt");
        CHECK_EQ(strf(info, "extractor"), "GameJolt");
        CHECK_EQ(strf(info, "webpage_url"),
                 "https://gamejolt.com/p/slug-abcd1234");
        CHECK_EQ(strf(info, "title"), "Lead text");
        CHECK_EQ(strf(info, "description"), "Lead text");
        CHECK_EQ(strf(info, "display_id"), "slug-abcd1234");
        CHECK_EQ(strf(info, "uploader"), "Display Name");
        CHECK_EQ(strf(info, "uploader_id"), "someuser");
        CHECK_EQ(strf(info, "uploader_url"), "https://gamejolt.com/@someuser");
        CHECK_EQ(arr_size(info, "categories"), 1);
        CHECK_EQ(arr_str(info, "categories", 0),
                 "Friday Night Funkin' - Videos");
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "fnf");
        CHECK_EQ(arr_str(info, "tags", 1), "gamedev");
        CHECK_NEAR(numf(info, "like_count"), 42, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 7, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1633499590, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1633499655, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 999, 0.001);
        CHECK(getf(info, "__post_extractor")->is_null());
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_EQ(fmt_str(info, 0, "format_id"), "hls-800");
        CHECK_EQ(fmt_str(info, 0, "url"),
                 "https://cdn.example.com/gj/low.m3u8");
        CHECK_EQ(fmt_str(info, 1, "format_id"), "hls-2500");
        CHECK_EQ(fmt_str(info, 2, "format_id"), "mp4");
        CHECK_EQ(fmt_str(info, 2, "acodec"), "none");
        CHECK_NEAR(fmt_num(info, 2, "width"), 854, 0.001);
        CHECK_NEAR(fmt_num(info, 2, "filesize"), 3000, 0.001);
        CHECK_EQ(arr_size(info, "thumbnails"), 1);
        CHECK_EQ(strf(getf(info, "thumbnails")->as_array()[0], "id"), "thumb");
        CHECK_EQ(strf(getf(info, "thumbnails")->as_array()[0], "url"),
                 "https://cdn.example.com/gj/thumb.png");
        CHECK(getf(info, "subtitles")->is_object());
    }
    // ---- gamejolt post (article + dash) ----
    {
        auto info = extract_url("https://gamejolt.com/p/slug-efgh5678", ctx);
        CHECK_EQ(strf(info, "title"), "Hello #fnf\nworld\nquoted");
        CHECK_EQ(strf(info, "description"), "Article line 1\nArticle line 2");
        CHECK_NEAR(numf(info, "view_count"), 5, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_str(info, 0, "format_id"), "dash-v720");
        CHECK_EQ(fmt_str(info, 1, "format_id"), "dash-v360");
        CHECK_EQ(arr_size(info, "thumbnails"), 0);
    }
    // ---- gamejolt post (gifs) ----
    {
        auto info = extract_url("https://gamejolt.com/p/slug-ijkl9012", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "ijkl9012");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "gifhash1");
        CHECK_EQ(entry_str(info, 0, "title"), "dance");
        const Value& e0 = getf(info, "entries")->as_array()[0];
        CHECK_EQ(arr_size(e0, "formats"), 4);
        CHECK_EQ(fmt_str(e0, 0, "format_id"), "img_url");
        CHECK_NEAR(fmt_num(e0, 0, "width"), 480, 0.001);
        CHECK_EQ(fmt_str(e0, 3, "format_id"), "mediaserver_url_webm");
        CHECK_EQ(fmt_str(e0, 3, "acodec"), "none");
        CHECK(getf(getf(e0, "formats")->as_array()[1], "width")->is_null());
        CHECK_EQ(entry_str(info, 1, "id"), "gifhash2");
        CHECK_EQ(entry_str(info, 1, "title"), "wave");
    }
    // ---- gamejolt post (embed / plain) ----
    {
        auto info = extract_url("https://gamejolt.com/p/slug-mnop3456", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "url"), "https://www.youtube.com/watch?v=abc123");
    }
    {
        auto info = extract_url("https://gamejolt.com/p/slug-qrst7890", ctx);
        CHECK_EQ(strf(info, "id"), "qrst7890");
        CHECK_EQ(strf(info, "title"), "Just text");
        CHECK_EQ(strf(info, "uploader"), "onlyname");
        CHECK_EQ(strf(info, "uploader_url"), "");
        CHECK_EQ(arr_size(info, "categories"), 0);
        CHECK(!getf(info, "formats"));
    }
    // ---- gamejolt comments (getcomments) ----
    {
        auto cctx = ctx_for(Value::object({{"getcomments", Value(true)}}));
        auto info = extract_url("https://gamejolt.com/p/slug-abcd1234", cctx);
        CHECK_EQ(arr_size(info, "comments"), 1);
        const Value& c0 = getf(info, "comments")->as_array()[0];
        CHECK_NEAR(numf(c0, "id"), 501, 0.001);
        CHECK_EQ(strf(c0, "text"), "First comment");
        CHECK_NEAR(numf(c0, "timestamp"), 1633500000, 0.001);
        CHECK_NEAR(numf(c0, "like_count"), 3, 0.001);
        CHECK_EQ(strf(c0, "author"), "Commenter");
        CHECK_EQ(strf(c0, "author_id"), "commenter");
        CHECK_EQ(strf(c0, "author_thumbnail"),
                 "https://cdn.example.com/gj/avatar.png");
        CHECK(getf(c0, "parent")->is_null());
    }
    // ---- gamejolt user / game / soundtrack / community ----
    {
        auto info = extract_url("https://gamejolt.com/@BlazikenSuperStar", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "6116784");
        CHECK_EQ(strf(info, "title"), "S. Blaze");
        CHECK_EQ(strf(info, "description"), "Bio line");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "id"), "qrst7890");
    }
    {
        auto info =
            extract_url("https://gamejolt.com/games/Friday4Fun/655124", ctx);
        CHECK_EQ(strf(info, "id"), "655124");
        CHECK_EQ(strf(info, "title"), "Friday 4 Fun");
        CHECK_EQ(strf(info, "description"), "Game description");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "abcd1234");
        CHECK_EQ(entry_str(info, 1, "_type"), "playlist");
    }
    {
        auto info = extract_url(
            "https://gamejolt.com/get/soundtrack?foo=bar&game=657899", ctx);
        CHECK_EQ(strf(info, "id"), "657899");
        CHECK_EQ(strf(info, "title"), "Vs Oswald OST");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "184434");
        CHECK_EQ(entry_str(info, 0, "title"), "Menu Music");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://cdn.example.com/gj/menu.mp3");
        CHECK_NEAR(entry_num(info, 0, "release_timestamp"), 1635190816, 0.001);
        CHECK_EQ(entry_str(info, 1, "id"), "184435");
    }
    {
        auto info =
            extract_url("https://gamejolt.com/c/fnf/videos?sort=hot", ctx);
        CHECK_EQ(strf(info, "id"), "fnf/videos");
        CHECK_EQ(strf(info, "title"), "Friday Night Funkin' - Videos");
        CHECK_EQ(strf(info, "description"), "Community description");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "_type"), "url");
    }
    {
        auto info = extract_url("https://gamejolt.com/c/fnf", ctx);
        CHECK_EQ(strf(info, "id"), "fnf/featured");
        CHECK_EQ(strf(info, "title"), "Friday Night Funkin' - featured");
        CHECK_EQ(arr_size(info, "entries"), 1);
    }
    // ---- gamejolt search ----
    {
        auto info =
            extract_url("https://gamejolt.com/search?foo=bar&q=%23fnf", ctx);
        CHECK_EQ(strf(info, "id"), "#fnf");
        CHECK_EQ(strf(info, "title"), "#fnf");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "id"), "qrst7890");
    }
    {
        auto info = extract_url("https://gamejolt.com/search/users?q=mlp", ctx);
        CHECK_EQ(strf(info, "id"), "mlp");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "url"), "https://gamejolt.com/@alice");
        CHECK_EQ(entry_str(info, 2, "url"), "https://gamejolt.com/@carol");
    }
    {
        auto info =
            extract_url("https://gamejolt.com/search/games?q=roblox", ctx);
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://gamejolt.com/games/roblox-clone/42");
    }

    // ---- jiosaavn song ----
    {
        auto info = extract_url(
            "https://www.jiosaavn.com/song/leja-re/OQsEfQFVUXk", ctx);
        CHECK_EQ(strf(info, "id"), "IcoLuefJ");
        CHECK_EQ(strf(info, "display_id"), "OQsEfQFVUXk");
        CHECK_EQ(strf(info, "title"), "Leja Re");
        CHECK_EQ(strf(info, "album"), "The Album");
        CHECK_NEAR(numf(info, "duration"), 205, 0.001);
        CHECK_EQ(strf(info, "channel"), "T-Series");
        CHECK_EQ(strf(info, "channel_id"), "34297");
        CHECK_EQ(strf(info, "channel_url"),
                 "https://www.jiosaavn.com/label/t-series-albums/6DLuXO3VoTo_");
        CHECK_EQ(strf(info, "release_date"), "20181124");
        CHECK_NEAR(numf(info, "release_year"), 2018, 0.001);
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/js/cover-500x500.jpg");
        CHECK_NEAR(numf(info, "view_count"), 12345, 0.001);
        CHECK_EQ(strf(info, "language"), "hin");
        CHECK_EQ(strf(info, "webpage_url"),
                 "https://www.jiosaavn.com/song/leja-re/OQsEfQFVUXk");
        CHECK_EQ(arr_size(info, "artists"), 4);
        CHECK_EQ(arr_str(info, "artists", 0), "Artist One");
        CHECK_EQ(arr_str(info, "artists", 1), "Map Artist");
        CHECK_EQ(arr_str(info, "artists", 2), "Artist Two");
        CHECK_EQ(arr_str(info, "artists", 3), "Featured One");
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0),
                 "jiosaavnsong OQsEfQFVUXk");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_str(info, 0, "format_id"), "128");
        CHECK_EQ(fmt_str(info, 0, "ext"), "m4a");
        CHECK_NEAR(fmt_num(info, 0, "abr"), 128, 0.001);
        CHECK_EQ(fmt_str(info, 0, "vcodec"), "none");
        CHECK_EQ(fmt_str(info, 0, "url"),
                 "https://cdn.example.com/js/enc-IcoLuefJ-128.mp4");
        CHECK_EQ(fmt_str(info, 1, "format_id"), "320");
        CHECK_EQ(fmt_str(info, 1, "ext"), "mp3");
    }
    // ---- jiosaavn song (smuggled, via album entry) ----
    {
        auto album = extract_url(
            "https://www.jiosaavn.com/album/96/buIOjYZDrNA_", ctx);
        std::string entry_url = entry_str(album, 0, "url");
        auto info = extract_url(entry_url, ctx);
        CHECK_EQ(strf(info, "id"), "IcoLuefJ");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK(!getf(info, "title"));
    }
    // ---- jiosaavn bitrate config ----
    {
        Value params = Value::object({{"extractor_args", Value::object({
            {"jiosaavn", Value::object({{"bitrate",
                Value::array({Value("64"), Value("128")})}})}})}});
        auto bctx = ctx_for(params);
        auto info = extract_url(
            "https://www.jiosaavn.com/song/leja-re/OQsEfQFVUXk", bctx);
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_str(info, 0, "format_id"), "128");
    }
    {
        Value params = Value::object({{"extractor_args", Value::object({
            {"jiosaavn", Value::object({{"bitrate",
                Value::array({Value("999")})}})}})}});
        auto bctx = ctx_for(params);
        CHECK_THROWS(extract_url(
            "https://www.jiosaavn.com/song/leja-re/OQsEfQFVUXk", bctx));
    }
    // ---- jiosaavn show (episode) ----
    {
        auto info = extract_url(
            "https://www.jiosaavn.com/shows/non-food-ways/XFMcKICOCgc_", ctx);
        CHECK_EQ(strf(info, "id"), "qqzh3RKZ");
        CHECK_EQ(strf(info, "display_id"), "XFMcKICOCgc_");
        CHECK_EQ(strf(info, "title"), "Non-Food Ways");
        CHECK_EQ(strf(info, "description"), "Episode description");
        CHECK_NEAR(numf(info, "timestamp"), 1640563200, 0.001);
        CHECK_EQ(strf(info, "series"), "Holistic Lifestyle");
        CHECK_EQ(strf(info, "series_id"), "52397");
        CHECK_EQ(strf(info, "season"), "Season One");
        CHECK_NEAR(numf(info, "season_number"), 1, 0.001);
        CHECK_EQ(strf(info, "season_id"), "61273");
        CHECK_NEAR(numf(info, "episode_number"), 1, 0.001);
        CHECK_EQ(arr_size(info, "cast"), 2);
        CHECK_EQ(arr_str(info, "cast", 0), "Host One");
        CHECK(getf(info, "artists")->is_null());
        CHECK(!getf(info, "_old_archive_ids"));
        CHECK_EQ(strf(info, "language"), "eng");
        CHECK_EQ(arr_size(info, "formats"), 2);
        CHECK_EQ(fmt_str(info, 0, "url"),
                 "https://cdn.example.com/js/enc-episode-128.mp4");
    }
    // ---- jiosaavn album / playlist / show playlist / artist ----
    {
        auto info =
            extract_url("https://www.jiosaavn.com/album/96/buIOjYZDrNA_", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "buIOjYZDrNA_");
        CHECK_EQ(strf(info, "title"), "96");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "_type"), "url_transparent");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "JioSaavnSong");
        CHECK_EQ(entry_str(info, 0, "id"), "IcoLuefJ");
        CHECK(contains(entry_str(info, 0, "url"), "__youtubedl_smuggle="));
        CHECK_EQ(entry_str(info, 1, "id"), "Song2Id");
        CHECK_EQ(entry_str(info, 1, "title"), "Second Song");
    }
    {
        auto info = extract_url(
            "https://www.jiosaavn.com/featured/taaza-tunes/Me5RridRfDk_", ctx);
        CHECK_EQ(strf(info, "id"), "Me5RridRfDk_");
        CHECK_EQ(strf(info, "title"), "Mood English");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 2, "id"), "Song2Id");
    }
    {
        auto info = extract_url(
            "https://www.jiosaavn.com/shows/talking-music/1/PjReFP-Sguk_", ctx);
        CHECK_EQ(strf(info, "id"), "talking-music-1");
        CHECK_EQ(strf(info, "title"), "Talking Music");
        CHECK_EQ(arr_size(info, "entries"), 11);
        CHECK_EQ(entry_str(info, 0, "ie_key"), "JioSaavnShow");
        CHECK_EQ(entry_str(info, 0, "id"), "ep1");
        CHECK_EQ(entry_str(info, 0, "display_id"), "EpisodeToken01_");
        CHECK_EQ(entry_str(info, 10, "id"), "ep11");
        CHECK_NEAR(entry_num(info, 10, "episode_number"), 11, 0.001);
    }
    {
        auto info = extract_url(
            "https://www.jiosaavn.com/artist/krsna-songs/rYLBEve2z3U_", ctx);
        CHECK_EQ(strf(info, "id"), "rYLBEve2z3U_");
        CHECK_EQ(strf(info, "title"), "KR$NA");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 1, "id"), "Song2Id");
    }

    // ---- kuwo song ----
    {
        auto info = extract_url("http://www.kuwo.cn/yinyue/635632/", ctx);
        CHECK_EQ(strf(info, "id"), "635632");
        CHECK_EQ(strf(info, "title"), "爱我别走");
        CHECK_EQ(strf(info, "creator"), "张震岳");
        CHECK_EQ(strf(info, "upload_date"), "20080122");
        CHECK_EQ(strf(info, "description"), "line one\nline two");
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_EQ(fmt_str(info, 0, "format_id"), "ape");
        CHECK_EQ(fmt_str(info, 0, "format"), "ape");
        CHECK_NEAR(fmt_num(info, 0, "quality"), 100, 0.001);
        CHECK(getf(getf(info, "formats")->as_array()[0], "abr")->is_null());
        CHECK_EQ(fmt_str(info, 1, "format_id"), "mp3-320");
        CHECK_NEAR(fmt_num(info, 1, "abr"), 320, 0.001);
        CHECK_EQ(fmt_str(info, 2, "format_id"), "mp3-128");
        CHECK_EQ(fmt_str(info, 2, "url"),
                 "https://cdn.example.com/kuwo/MUSIC_635632.mp3");
    }
    {
        auto info = extract_url("http://www.kuwo.cn/yinyue/6446136/", ctx);
        CHECK_EQ(strf(info, "title"), "心");
        CHECK(getf(info, "creator")->is_null());
        CHECK(getf(info, "description")->is_null());
        CHECK(getf(info, "upload_date")->is_null());
        CHECK_EQ(arr_size(info, "formats"), 3);
    }
    CHECK_THROWS(extract_url("http://www.kuwo.cn/yinyue/9999999/", ctx));
    CHECK_THROWS(extract_url("http://www.kuwo.cn/yinyue/5555555/", ctx));
    // ---- kuwo album / chart / singer / category / mv ----
    {
        auto info = extract_url("http://www.kuwo.cn/album/502294/", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "502294");
        CHECK_EQ(strf(info, "title"), "Made Series");
        CHECK_EQ(strf(info, "description"), "Album intro text");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "ie_key"), "Kuwo");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "http://www.kuwo.cn/yinyue/635632/");
        CHECK_EQ(entry_str(info, 1, "url"),
                 "http://www.kuwo.cn/yinyue/6446136/");
    }
    {
        auto info =
            extract_url("http://yinyue.kuwo.cn/billboard_香港中文龙虎榜.htm", ctx);
        CHECK_EQ(strf(info, "id"), "香港中文龙虎榜");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "url"), "http://www.kuwo.cn/yinyue/111");
        CHECK_EQ(entry_str(info, 1, "url"), "http://www.kuwo.cn/yinyue/222");
    }
    {
        auto info = extract_url("http://www.kuwo.cn/mingxing/bruno+mars/", ctx);
        CHECK_EQ(strf(info, "id"), "bruno+mars");
        CHECK_EQ(strf(info, "title"), "Bruno Mars");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "url"),
                 "http://www.kuwo.cn/yinyue/1001");
        CHECK_EQ(entry_str(info, 2, "url"),
                 "http://www.kuwo.cn/yinyue/1003");
    }
    {
        auto info =
            extract_url("http://yinyue.kuwo.cn/yy/cinfo_86375.htm", ctx);
        CHECK_EQ(strf(info, "id"), "86375");
        CHECK_EQ(strf(info, "title"), "八十年代精选");
        CHECK_EQ(strf(info, "description"), "这些都是属于八十年代的回忆！");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "url"),
                 "http://www.kuwo.cn/yinyue/8637501/");
        CHECK_EQ(entry_str(info, 1, "url"),
                 "http://www.kuwo.cn/yinyue/8637502/");
    }
    {
        auto info = extract_url("http://www.kuwo.cn/mv/6480076/", ctx);
        CHECK_EQ(strf(info, "id"), "6480076");
        CHECK_EQ(strf(info, "title"), "My HouseMV");
        CHECK_EQ(strf(info, "creator"), "2PM");
        CHECK_EQ(arr_size(info, "formats"), 5);
        CHECK_EQ(fmt_str(info, 0, "format_id"), "mp3-320");
        CHECK_EQ(fmt_str(info, 2, "format_id"), "mkv");
        CHECK_NEAR(fmt_num(info, 2, "quality"), 250, 0.001);
        CHECK_EQ(fmt_str(info, 3, "format_id"), "mp4");
        CHECK_EQ(fmt_str(info, 4, "format_id"), "mv");
        CHECK_EQ(fmt_str(info, 4, "url"),
                 "https://cdn.example.com/kuwo/mv.mp4");
    }

    return test_finish("extractors_group39");
}
