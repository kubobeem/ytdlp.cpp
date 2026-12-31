// Tests for src/extractors_group30.cpp (Soundcloud / Twitch / OpenRec).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group30.py.
#include "extractor_base.hpp"
#include "extractors_group30.hpp"
#include "utils_errors.hpp"
#include "utils_url.hpp"

#include <ctime>
#include <functional>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "test_common.hpp"

using namespace ytdlp;

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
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


// ---- soundcloud test fragment for tests/test_extractors_group30.cpp ----
// Paste the fixtures + test_soundcloud() into the group30 test file and
// call test_soundcloud() from main(). Assumes test_common.hpp CHECK /
// CHECK_EQ / CHECK_NEAR / CHECK_THROWS, `using namespace ytdlp;`, and
// that the Soundcloud extractors are registered (extract_url /
// find_extractor). Fixtures are the same canned pages/JSON as
// group30_draft_soundcloud_oracle.py; expected values are from that
// oracle. The fetcher serves everything from memory; no real site is
// contacted. Unknown URLs return nullopt, so a missing fixture fails
// loudly instead of silently passing.
//
// Fixture URLs the fetcher expects (substring-matched, query appended):
//   https://soundcloud.com/                       (client_id scrape)
//   https://a-v2.sndcdn.com/assets/{decoy-a,app-abc123,decoy-b}.js
//   https://api-v2.soundcloud.com/resolve?url=https://soundcloud.com/...
//   https://api-v2.soundcloud.com/media/<track>/<name>   (stream info)
//   https://api-v2.soundcloud.com/tracks/<id>[/download|/comments...]
//   https://api-v2.soundcloud.com/tracks?client_id=..&ids=111,222222222&..
//   https://api-v2.soundcloud.com/playlists/4110309
//   https://api-v2.soundcloud.com/users/<id>/tracks[?cursor=page2]
//   https://api-v2.soundcloud.com/stations/soundcloud:track-stations:286017854/tracks
//   https://api-v2.soundcloud.com/tracks/1084577272/related
//   https://api-v2.soundcloud.com/search/tracks?...
//   https://i1.sndcdn.com/...-original.{jpg,png}  ('original' thumb check)
//   https://cdn.example.com/sc/original.wav       (download HEAD check)
// Every API request also carries ?client_id=0123456789abcdef0123456789abcdef
// (the scraped fixture client_id) in req.query.

static const char* kScHomepage = R"SC(<html><head><script src="https://a-v2.sndcdn.com/assets/decoy-a.js"></script><script src="https://a-v2.sndcdn.com/assets/app-abc123.js"></script><script src="https://a-v2.sndcdn.com/assets/decoy-b.js"></script></head><body>soundcloud</body></html>)SC";
static const char* kScScriptApp =
    R"SC(var cfg = {client_id:"0123456789abcdef0123456789abcdef"};)SC";
static const char* kScScriptDecoy = R"SC(var x = 1;)SC";

static const char* kScTrack = R"SC({"id": 123456789, "title": "Test Track", "description": "A test track.", "duration": 213469, "created_at": "2023-08-09T12:34:56Z", "release_date": "2023-08-10T00:00:00Z", "last_modified": "2023-08-11T01:02:03Z", "genre": "Technology", "tag_list": "\"Drum & Bass\" ambient \"two words\" plain", "license": "all-rights-reserved", "playback_count": 1000, "favoritings_count": 50, "comment_count": 3, "reposts_count": 7, "permalink_url": "https://soundcloud.com/testuser/test-track", "artwork_url": "https://i1.sndcdn.com/artworks-000123456-xyzab-large.jpg", "downloadable": false, "has_downloads_left": false, "publisher_metadata": {"artist": "Test Artist"}, "user": {"id": 61390843, "username": "Test User", "permalink": "testuser", "permalink_url": "https://soundcloud.com/testuser", "avatar_url": "https://i1.sndcdn.com/avatars-000061308-abcde-large.jpg"}, "media": {"transcodings": [{"url": "https://api-v2.soundcloud.com/media/123456789/hls-aac", "preset": "aac_160k", "format": {"protocol": "hls", "mime_type": "audio/mp4; codecs=\"mp4a.40.2\""}}, {"url": "https://api-v2.soundcloud.com/media/123456789/http-mp3", "preset": "mp3_128k", "format": {"protocol": "progressive", "mime_type": "audio/mpeg; codecs=\"mp3\""}}, {"url": "https://api-v2.soundcloud.com/media/123456789/hls-opus", "preset": "opus_64k", "format": {"protocol": "hls", "mime_type": "audio/ogg; codecs=\"opus\""}}, {"url": "https://api-v2.soundcloud.com/media/123456789/preview-aac", "preset": "aac_96k", "snipped": true, "format": {"protocol": "hls", "mime_type": "audio/mp4; codecs=\"mp4a.40.2\""}}, {"url": "https://api-v2.soundcloud.com/media/123456789/ctr-aac", "preset": "aac_256k", "quality": "hq", "format": {"protocol": "ctr-encrypted-hls", "mime_type": "audio/mp4; codecs=\"mp4a.40.2\""}}, {"url": "https://api-v2.soundcloud.com/media/123456789/hls-abr", "preset": "abr_128k", "format": {"protocol": "hls", "mime_type": "audio/mp4; codecs=\"mp4a.40.2\""}}]}})SC";
static const char* kScDownloadableTrack = R"SC({"id": 222222222, "title": "Downloadable Track", "description": "", "duration": 60000, "created_at": "2023-01-01T00:00:00Z", "genre": "", "tag_list": "", "license": "cc-by", "permalink_url": "https://soundcloud.com/testuser/downloadable-track", "artwork_url": null, "downloadable": true, "has_downloads_left": true, "user": {"id": 61390843, "username": "Test User", "permalink_url": "https://soundcloud.com/testuser", "avatar_url": "https://i1.sndcdn.com/avatars-000061308-abcde-large.jpg"}, "media": {"transcodings": [{"url": "https://api-v2.soundcloud.com/media/222222222/http-mp3", "preset": "mp3_128k", "format": {"protocol": "progressive", "mime_type": "audio/mpeg; codecs=\"mp3\""}}]}})SC";
static const char* kScDownloadInfo =
    R"SC({"redirectUri": "https://cdn.example.com/sc/original.wav"})SC";
static const char* kScSecretTrack = R"SC({"id": 333333333, "title": "Secret Track", "description": "shh", "duration": 30000, "created_at": "2023-02-02T00:00:00Z", "permalink_url": "https://soundcloud.com/testuser/secret-track", "artwork_url": null, "user": {"id": 61390843, "username": "Test User", "permalink_url": "https://soundcloud.com/testuser", "avatar_url": "https://i1.sndcdn.com/avatars-000061308-abcde-large.jpg"}, "media": {"transcodings": [{"url": "https://api-v2.soundcloud.com/media/333333333/hls-aac", "preset": "aac_160k", "format": {"protocol": "hls", "mime_type": "audio/mp4; codecs=\"mp4a.40.2\""}}]}})SC";
static const char* kScDrmTrack = R"SC({"id": 444444444, "title": "DRM Track", "duration": 1000, "user": {"id": 61390843, "username": "Test User"}, "media": {"transcodings": [{"url": "https://api-v2.soundcloud.com/media/444444444/ctr-aac", "preset": "aac_256k", "quality": "hq", "format": {"protocol": "ctr-encrypted-hls", "mime_type": "audio/mp4; codecs=\"mp4a.40.2\""}}]}})SC";

static const char* kScSet = R"SC({"id": 987654321, "title": "My EP", "description": "An EP.", "set_type": "ep", "duration": 600000, "created_at": "2023-09-01T10:00:00Z", "published_at": "2023-09-01T00:00:00Z", "last_modified": "2023-09-02T10:00:00Z", "genre": "Indie", "tag_list": "\"ep tag\" one", "license": "all-rights-reserved", "likes_count": 12, "reposts_count": 2, "artwork_url": "https://i1.sndcdn.com/artworks-000987654-qwert-large.png", "user": {"id": 61390843, "username": "Test User", "permalink_url": "https://soundcloud.com/testuser", "avatar_url": "https://i1.sndcdn.com/avatars-000061308-abcde-large.jpg"}, "tracks": [{"id": 111, "permalink_url": "https://soundcloud.com/testuser/first"}, {"id": 222222222}]})SC";
static const char* kScSetTracks = R"SC([{"id": 111, "permalink_url": "https://soundcloud.com/testuser/first"}, {"id": 222222222, "permalink_url": "https://soundcloud.com/testuser/downloadable-track"}])SC";
static const char* kScPlaylist = R"SC({"id": 4110309, "title": "API Playlist", "description": "desc", "set_type": "", "duration": 2152685, "created_at": "2013-03-16T10:24:47Z", "release_date": "2013-03-16T00:00:00Z", "last_modified": "2015-10-13T15:04:09Z", "genre": "Downtown", "tag_list": "\"Non-Site Records\" brass", "license": "all-rights-reserved", "likes_count": 2, "reposts_count": 2, "artwork_url": "https://i1.sndcdn.com/artworks-000043059-9zwy8-large.png", "user": {"id": 61390843, "username": "Test User", "permalink_url": "https://soundcloud.com/testuser", "avatar_url": "https://i1.sndcdn.com/avatars-000061308-abcde-large.jpg"}, "tracks": [{"id": 111, "permalink_url": "https://soundcloud.com/testuser/first"}]})SC";

static const char* kScUserResolve = R"SC({"id": 207965082, "username": "Soft Cell", "permalink_url": "https://soundcloud.com/softcell"})SC";
static const char* kScUserTracksPage1 = R"SC({"collection": [{"id": 1, "title": "Track A", "permalink_url": "https://soundcloud.com/softcell/track-a"}, {"track": {"id": 2, "title": "Track B", "permalink_url": "https://soundcloud.com/softcell/track-b"}}, {"playlist": {"id": 3, "title": "Some Set", "permalink_url": "https://soundcloud.com/softcell/sets/some-set"}}, {"id": 99, "title": "No permalink anywhere"}], "next_href": "https://api-v2.soundcloud.com/users/207965082/tracks?cursor=page2"})SC";
static const char* kScUserTracksPage2 = R"SC({"collection": [{"id": 4, "title": "Track C", "permalink_url": "https://soundcloud.com/softcell/track-c"}], "next_href": null})SC";
static const char* kScUserPermalinkResolve = R"SC({"id": 30909869, "username": "neilcic"})SC";
static const char* kScUserPermalinkTracks = R"SC({"collection": [{"id": 5, "title": "Permalink Track", "permalink_url": "https://soundcloud.com/neilcic/permalink-track"}], "next_href": null})SC";
static const char* kScStationResolve = R"SC({"id": "soundcloud:track-stations:286017854", "title": "your text"})SC";
static const char* kScStationTracks = R"SC({"collection": [{"id": 6, "title": "Station Track", "permalink_url": "https://soundcloud.com/officialsundial/station-track"}], "next_href": null})SC";
static const char* kScRelatedResolve = R"SC({"id": 1084577272, "title": "Sexapil - Pingers 5"})SC";
static const char* kScRelatedTracks = R"SC({"collection": [{"id": 7, "title": "Related Track", "permalink_url": "https://soundcloud.com/wajang/related-track"}], "next_href": null})SC";

static const char* kScSearchPage = R"SC({"collection": [{"id": 555, "title": "Search One", "description": "", "duration": 120000, "created_at": "2023-03-03T00:00:00Z", "genre": "Jazz", "tag_list": "jazz fusion", "license": "all-rights-reserved", "permalink_url": "https://soundcloud.com/testuser/search-one", "uri": "https://api.soundcloud.com/tracks/555", "artwork_url": "https://i1.sndcdn.com/artworks-000555666-asdfg-large.jpg", "user": {"id": 61390843, "username": "Test User", "permalink_url": "https://soundcloud.com/testuser", "avatar_url": "https://i1.sndcdn.com/avatars-000061308-abcde-large.jpg"}, "media": {"transcodings": []}}, {"id": 666, "title": "Search Two", "description": "", "duration": 120000, "created_at": "2023-03-03T00:00:00Z", "genre": "Jazz", "tag_list": "jazz fusion", "license": "all-rights-reserved", "permalink_url": "https://soundcloud.com/testuser/search-two", "uri": "https://api.soundcloud.com/tracks/666", "artwork_url": "https://i1.sndcdn.com/artworks-000555666-asdfg-large.jpg", "user": {"id": 61390843, "username": "Test User", "permalink_url": "https://soundcloud.com/testuser", "avatar_url": "https://i1.sndcdn.com/avatars-000061308-abcde-large.jpg"}, "media": {"transcodings": []}}, {"id": 777, "title": "Search Three", "description": "", "duration": 120000, "created_at": "2023-03-03T00:00:00Z", "genre": "Jazz", "tag_list": "jazz fusion", "license": "all-rights-reserved", "permalink_url": "https://soundcloud.com/testuser/search-three", "uri": "https://api.soundcloud.com/tracks/777", "artwork_url": "https://i1.sndcdn.com/artworks-000555666-asdfg-large.jpg", "user": {"id": 61390843, "username": "Test User", "permalink_url": "https://soundcloud.com/testuser", "avatar_url": "https://i1.sndcdn.com/avatars-000061308-abcde-large.jpg"}, "media": {"transcodings": []}}], "next_href": "https://api-v2.soundcloud.com/search/tracks?cursor=page2"})SC";

static const char* kScCommentsPage1 = R"SC({"collection": [{"id": 9001, "body": "Nice track", "timestamp": 1500, "created_at": "2023-08-10T00:00:00Z", "user": {"id": 42, "username": "Commenter", "verified": true, "avatar_url": "https://i1.sndcdn.com/avatars-000000042-zzzzz-large.jpg", "permalink_url": "https://soundcloud.com/commenter"}}], "next_href": "https://api-v2.soundcloud.com/tracks/123456789/comments?cursor=page2"})SC";
static const char* kScCommentsPage2 = R"SC({"collection": [{"id": 9002, "body": "Second", "timestamp": 3000, "created_at": "2023-08-10T01:00:00Z", "user": {"id": 43, "username": "Other", "verified": false, "avatar_url": null, "permalink_url": "https://soundcloud.com/other"}}], "next_href": null})SC";

static bool sc_test_contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
static std::string sc_test_str(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_string()) ? f->as_string() : std::string();
}
static double sc_test_num(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_number()) ? f->as_number() : -1;
}
static size_t sc_test_arr_size(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_array()) ? f->as_array().size() : 0;
}
static std::string sc_test_arr_str(const Value& v, const char* key, size_t i,
                                   const char* subkey = nullptr) {
    const Value* f = v.find(key);
    if (!f || !f->is_array() || i >= f->as_array().size())
        return std::string("\x01");
    const Value& e = f->as_array()[i];
    if (subkey) return sc_test_str(e, subkey);
    return e.is_string() ? e.as_string() : std::string("\x01");
}
static double sc_test_arr_num(const Value& v, const char* key, size_t i,
                              const char* subkey) {
    const Value* f = v.find(key);
    if (!f || !f->is_array() || i >= f->as_array().size()) return -1;
    return sc_test_num(f->as_array()[i], subkey);
}

static ExtractContext sc_test_ctx(
    const Value& params = Value::object({})) {
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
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
        auto serve = [&url](const char* content) {
            return std::optional<FetchResult>(FetchResult{content, url});
        };
        // client_id scrape
        if (url == "https://soundcloud.com/") return serve(kScHomepage);
        if (sc_test_contains(url, "assets/app-abc123.js"))
            return serve(kScScriptApp);
        if (sc_test_contains(url, "a-v2.sndcdn.com/assets/"))
            return serve(kScScriptDecoy);
        // 'original' thumbnail / download HEAD checks
        if (sc_test_contains(url, "i1.sndcdn.com/")) return serve("");
        if (sc_test_contains(url, "cdn.example.com/sc/original.wav"))
            return serve("");
        // transcoding stream info
        if (sc_test_contains(url, "/media/123456789/hls-aac"))
            return serve(R"SC({"url": "https://cf-hls-media.sndcdn.com/track/123456789/aac160.m3u8"})SC");
        if (sc_test_contains(url, "/media/123456789/http-mp3"))
            return serve(R"SC({"url": "https://cf-media.sndcdn.com/track/123456789/mp3.128.mp3?token=x"})SC");
        if (sc_test_contains(url, "/media/123456789/hls-opus"))
            return serve(R"SC({"url": "https://cf-hls-media.sndcdn.com/track/123456789/opus64.m3u8"})SC");
        if (sc_test_contains(url, "/media/123456789/preview-aac"))
            return serve(R"SC({"url": "https://cf-hls-media.sndcdn.com/preview/123456789/aac96.m3u8"})SC");
        if (sc_test_contains(url, "/media/222222222/http-mp3"))
            return serve(R"SC({"url": "https://cf-media.sndcdn.com/track/222222222/mp3.128.mp3"})SC");
        if (sc_test_contains(url, "/media/333333333/hls-aac"))
            return serve(R"SC({"url": "https://cf-hls-media.sndcdn.com/track/333333333/aac160.m3u8"})SC");
        // resolve endpoints (specific before generic)
        if (sc_test_contains(url, "resolve?url=https://soundcloud.com/testuser/test-track"))
            return serve(kScTrack);
        if (sc_test_contains(url, "resolve?url=https://soundcloud.com/testuser/downloadable-track"))
            return serve(kScDownloadableTrack);
        if (sc_test_contains(url, "resolve?url=https://soundcloud.com/testuser/drm-track"))
            return serve(kScDrmTrack);
        if (sc_test_contains(url, "resolve?url=https://soundcloud.com/testuser/sets/my-ep/s-settoken"))
            return serve(kScSet);
        if (sc_test_contains(url, "resolve?url=https://soundcloud.com/softcell"))
            return serve(kScUserResolve);
        if (sc_test_contains(url, "resolve?url=https://api.soundcloud.com/users/30909869"))
            return serve(kScUserPermalinkResolve);
        if (sc_test_contains(url, "resolve?url=https://soundcloud.com/stations/track/officialsundial/your-text"))
            return serve(kScStationResolve);
        if (sc_test_contains(url, "resolve?url=https://soundcloud.com/wajang/sexapil-pingers-5"))
            return serve(kScRelatedResolve);
        // API endpoints
        if (sc_test_contains(url, "tracks/222222222/download"))
            return serve(kScDownloadInfo);
        if (sc_test_contains(url, "tracks/123456789/comments?cursor=page2"))
            return serve(kScCommentsPage2);
        if (sc_test_contains(url, "tracks/123456789/comments"))
            return serve(kScCommentsPage1);
        if (sc_test_contains(url, "ids=111,222222222"))
            return serve(kScSetTracks);
        if (sc_test_contains(url, "api-v2.soundcloud.com/tracks/333333333"))
            return serve(kScSecretTrack);
        if (sc_test_contains(url, "playlists/4110309"))
            return serve(kScPlaylist);
        if (sc_test_contains(url, "users/207965082/tracks?cursor=page2"))
            return serve(kScUserTracksPage2);
        if (sc_test_contains(url, "users/207965082/tracks"))
            return serve(kScUserTracksPage1);
        if (sc_test_contains(url, "users/30909869/tracks"))
            return serve(kScUserPermalinkTracks);
        if (sc_test_contains(url, "stations/soundcloud:track-stations:286017854/tracks"))
            return serve(kScStationTracks);
        if (sc_test_contains(url, "tracks/1084577272/related"))
            return serve(kScRelatedTracks);
        if (sc_test_contains(url, "search/tracks"))
            return serve(kScSearchPage);
        return std::nullopt;
    };
    return make_context(fetch, params);
}

static std::string sc_ie_key(const std::string& url) {
    auto* ie = find_extractor(url);
    return ie ? ie->ie_key() : std::string("(null)");
}
static void test_soundcloud() {
    auto ctx = sc_test_ctx();

    // ---- suitable() dispatch / exclusions ----
    CHECK_EQ(sc_ie_key("https://soundcloud.com/testuser/test-track"),
             std::string("Soundcloud"));
    CHECK_EQ(sc_ie_key("https://soundcloud.com/softcell/tracks"),
             std::string("SoundcloudUser"));
    CHECK_EQ(sc_ie_key("https://soundcloud.com/softcell"),
             std::string("SoundcloudUser"));
    CHECK_EQ(sc_ie_key("https://soundcloud.com/testuser/sets/my-ep"),
             std::string("SoundcloudSet"));
    CHECK_EQ(sc_ie_key("https://soundcloud.com/wajang/sexapil-pingers-5/recommended"),
             std::string("SoundcloudRelated"));
    CHECK_EQ(sc_ie_key("https://soundcloud.com/stations/track/officialsundial/your-text"),
             std::string("SoundcloudTrackStation"));
    CHECK_EQ(sc_ie_key("https://w.soundcloud.com/player/?url=x"),
             std::string("SoundcloudEmbed"));
    CHECK_EQ(sc_ie_key("https://api.soundcloud.com/playlists/4110309"),
             std::string("SoundcloudPlaylist"));
    CHECK_EQ(sc_ie_key("https://api.soundcloud.com/users/30909869"),
             std::string("SoundcloudUserPermalink"));
    CHECK_EQ(sc_ie_key("scsearch2:test query"),
             std::string("SoundcloudSearch"));
    // Python lookaheads: stations/track* is not a track URL, while
    // <user>/tracks/<token> is (reserved word only as whole rest).
    // No Soundcloud extractor matches stations/track-foo/bar
    // (TrackStation needs stations/track/<user>/<id>), so dispatch
    // falls through to Generic, as upstream (GenericIE._VALID_URL
    // is '.*' and it is registered last).
    CHECK_EQ(sc_ie_key("https://soundcloud.com/stations/track-foo/bar"),
             std::string("Generic"));
    CHECK_EQ(sc_ie_key("https://soundcloud.com/testuser/tracks/my-token"),
             std::string("Soundcloud"));

    // ---- track (resolve + transcodings) ----
    {
        auto info = extract_url("https://soundcloud.com/testuser/test-track", ctx);
        CHECK_EQ(sc_test_str(info, "id"), std::string("123456789"));
        CHECK_EQ(sc_test_str(info, "title"), std::string("Test Track"));
        CHECK_EQ(sc_test_str(info, "track"), std::string("Test Track"));
        CHECK_EQ(sc_test_str(info, "uploader"), std::string("Test User"));
        CHECK_EQ(sc_test_str(info, "uploader_id"), std::string("61390843"));
        CHECK_EQ(sc_test_str(info, "uploader_url"),
                 std::string("https://soundcloud.com/testuser"));
        CHECK_NEAR(sc_test_num(info, "duration"), 213.469, 0.001);
        CHECK_NEAR(sc_test_num(info, "timestamp"), 1691584496, 0.001);
        CHECK_NEAR(sc_test_num(info, "release_timestamp"), 1691625600, 0.001);
        CHECK_NEAR(sc_test_num(info, "modified_timestamp"), 1691715723, 0.001);
        CHECK_NEAR(sc_test_num(info, "view_count"), 1000, 0.001);
        CHECK_NEAR(sc_test_num(info, "like_count"), 50, 0.001);
        CHECK_EQ(sc_test_arr_size(info, "genres"), 1u);
        CHECK_EQ(sc_test_arr_str(info, "genres", 0), std::string("Technology"));
        CHECK_EQ(sc_test_arr_size(info, "tags"), 4u);
        CHECK_EQ(sc_test_arr_str(info, "tags", 0), std::string("Drum & Bass"));
        CHECK_EQ(sc_test_arr_str(info, "tags", 2), std::string("two words"));
        CHECK_EQ(sc_test_arr_str(info, "artists", 0), std::string("Test Artist"));
        // thumbnails: full artwork map, original keeps .jpg + preference
        CHECK_EQ(sc_test_arr_size(info, "thumbnails"), 10u);
        CHECK_EQ(sc_test_arr_str(info, "thumbnails", 0, "url"),
                 std::string("https://i1.sndcdn.com/artworks-000123456-xyzab-mini.jpg"));
        CHECK_EQ(sc_test_arr_str(info, "thumbnails", 9, "id"),
                 std::string("original"));
        CHECK_EQ(sc_test_arr_str(info, "thumbnails", 9, "url"),
                 std::string("https://i1.sndcdn.com/artworks-000123456-xyzab-original.jpg"));
        CHECK_NEAR(sc_test_arr_num(info, "thumbnails", 9, "preference"), 10,
                   0.001);
        // formats: ctr/abr skipped, preview last
        CHECK_EQ(sc_test_arr_size(info, "formats"), 4u);
        CHECK_EQ(sc_test_arr_str(info, "formats", 0, "format_id"),
                 std::string("hls_aac_160k"));
        CHECK_EQ(sc_test_arr_str(info, "formats", 0, "ext"), std::string("m4a"));
        CHECK_EQ(sc_test_arr_str(info, "formats", 0, "protocol"),
                 std::string("m3u8_native"));
        CHECK_EQ(sc_test_arr_str(info, "formats", 0, "container"),
                 std::string("m4a_dash"));
        CHECK_NEAR(sc_test_arr_num(info, "formats", 0, "abr"), 160, 0.001);
        CHECK_NEAR(sc_test_arr_num(info, "formats", 0, "quality"), 0, 0.001);
        CHECK_EQ(sc_test_arr_str(info, "formats", 1, "format_id"),
                 std::string("http_mp3_128k"));
        CHECK_EQ(sc_test_arr_str(info, "formats", 1, "ext"), std::string("mp3"));
        CHECK_EQ(sc_test_arr_str(info, "formats", 1, "protocol"),
                 std::string("http"));
        CHECK_NEAR(sc_test_arr_num(info, "formats", 1, "quality"), -1, 0.001);
        CHECK_EQ(sc_test_arr_str(info, "formats", 2, "format_id"),
                 std::string("hls_opus_64k"));
        CHECK_EQ(sc_test_arr_str(info, "formats", 2, "ext"),
                 std::string("opus"));
        CHECK_EQ(sc_test_arr_str(info, "formats", 3, "format_id"),
                 std::string("hls_aac_96k_preview"));
        CHECK_NEAR(sc_test_arr_num(info, "formats", 3, "preference"), -10,
                   0.001);
    }

    // ---- downloadable track (original format first, avatar thumbs) ----
    {
        auto info = extract_url(
            "https://soundcloud.com/testuser/downloadable-track", ctx);
        CHECK_EQ(sc_test_str(info, "id"), std::string("222222222"));
        CHECK_EQ(sc_test_arr_size(info, "formats"), 2u);
        CHECK_EQ(sc_test_arr_str(info, "formats", 0, "format_id"),
                 std::string("download"));
        CHECK_EQ(sc_test_arr_str(info, "formats", 0, "ext"), std::string("wav"));
        CHECK_EQ(sc_test_arr_str(info, "formats", 0, "url"),
                 std::string("https://cdn.example.com/sc/original.wav"));
        CHECK_NEAR(sc_test_arr_num(info, "formats", 0, "quality"), 10, 0.001);
        CHECK_EQ(sc_test_arr_str(info, "formats", 1, "format_id"),
                 std::string("http_mp3_128k"));
        // no artwork: avatar thumbnails, tiny is 18px
        CHECK_EQ(sc_test_arr_size(info, "thumbnails"), 10u);
        CHECK_NEAR(sc_test_arr_num(info, "thumbnails", 1, "width"), 18, 0.001);
    }

    // ---- secret-token API track ----
    {
        auto info = extract_url(
            "https://api.soundcloud.com/tracks/333333333?secret_token=s-secret",
            ctx);
        CHECK_EQ(sc_test_str(info, "id"), std::string("333333333"));
        CHECK_EQ(sc_test_str(info, "title"), std::string("Secret Track"));
        CHECK_EQ(sc_test_arr_size(info, "formats"), 1u);
        CHECK_EQ(sc_test_arr_str(info, "formats", 0, "format_id"),
                 std::string("hls_aac_160k"));
    }

    // ---- DRM-only track throws ----
    CHECK_THROWS(extract_url("https://soundcloud.com/testuser/drm-track", ctx));

    // ---- comments (eager, params get_comments) ----
    {
        auto comments_ctx = sc_test_ctx(
            Value::object({{"get_comments", Value(true)}}));
        auto info = extract_url("https://soundcloud.com/testuser/test-track",
                                comments_ctx);
        CHECK_EQ(sc_test_arr_size(info, "comments"), 2u);
        CHECK_EQ(sc_test_arr_str(info, "comments", 0, "id"),
                 std::string("9001"));
        CHECK_EQ(sc_test_arr_str(info, "comments", 0, "author"),
                 std::string("Commenter"));
        CHECK_EQ(sc_test_arr_str(info, "comments", 0, "text"),
                 std::string("Nice track"));
        CHECK_NEAR(sc_test_arr_num(info, "comments", 0, "timestamp"),
                   1691625600, 0.001);
        CHECK_NEAR(sc_test_arr_num(info, "comments", 0, "start_time"), 1.5,
                   0.001);
        CHECK_EQ(sc_test_arr_str(info, "comments", 1, "id"),
                 std::string("9002"));
    }

    // ---- set with secret token (tracks refetch) ----
    {
        auto info = extract_url(
            "https://soundcloud.com/testuser/sets/my-ep/s-settoken", ctx);
        CHECK_EQ(sc_test_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(sc_test_str(info, "id"), std::string("987654321"));
        CHECK_EQ(sc_test_str(info, "title"), std::string("My EP"));
        CHECK_EQ(sc_test_str(info, "album"), std::string("My EP"));
        CHECK_EQ(sc_test_str(info, "album_artist"), std::string("Test User"));
        CHECK_EQ(sc_test_str(info, "album_type"), std::string("ep"));
        CHECK_NEAR(sc_test_num(info, "timestamp"), 1693562400, 0.001);
        CHECK_NEAR(sc_test_num(info, "release_timestamp"), 1693526400, 0.001);
        CHECK_NEAR(sc_test_num(info, "duration"), 600, 0.001);
        CHECK_EQ(sc_test_arr_str(info, "tags", 0), std::string("ep tag"));
        // png artwork: other sizes .jpg, original stays .png
        CHECK_EQ(sc_test_arr_str(info, "thumbnails", 0, "url"),
                 std::string("https://i1.sndcdn.com/artworks-000987654-qwert-mini.jpg"));
        CHECK_EQ(sc_test_arr_str(info, "thumbnails", 9, "url"),
                 std::string("https://i1.sndcdn.com/artworks-000987654-qwert-original.png"));
        CHECK_EQ(sc_test_arr_size(info, "entries"), 2u);
        CHECK_EQ(sc_test_arr_str(info, "entries", 0, "_type"),
                 std::string("url_transparent"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 0, "ie_key"),
                 std::string("Soundcloud"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 0, "id"), std::string("111"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 1, "url"),
                 std::string("https://soundcloud.com/testuser/downloadable-track"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 1, "album"),
                 std::string("My EP"));
    }

    // ---- API playlist (empty set_type -> playlist) ----
    {
        auto info =
            extract_url("https://api.soundcloud.com/playlists/4110309", ctx);
        CHECK_EQ(sc_test_str(info, "id"), std::string("4110309"));
        CHECK_EQ(sc_test_str(info, "title"), std::string("API Playlist"));
        CHECK_EQ(sc_test_str(info, "album_type"), std::string("playlist"));
        CHECK_NEAR(sc_test_num(info, "timestamp"), 1363429487, 0.001);
        CHECK_NEAR(sc_test_num(info, "release_timestamp"), 1363392000, 0.001);
        CHECK_NEAR(sc_test_num(info, "duration"), 2152.685, 0.001);
        CHECK_EQ(sc_test_arr_size(info, "entries"), 1u);
    }

    // ---- user tracks (next_href pagination, wrapper entries) ----
    {
        auto info = extract_url("https://soundcloud.com/softcell/tracks", ctx);
        CHECK_EQ(sc_test_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(sc_test_str(info, "id"), std::string("207965082"));
        CHECK_EQ(sc_test_str(info, "title"), std::string("Soft Cell (Tracks)"));
        // page1: track, {track:..}, {playlist:..} (no-permalink skipped);
        // page2 via next_href: one more
        CHECK_EQ(sc_test_arr_size(info, "entries"), 4u);
        CHECK_EQ(sc_test_arr_str(info, "entries", 0, "id"), std::string("1"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 0, "ie_key"),
                 std::string("Soundcloud"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 1, "title"),
                 std::string("Track B"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 2, "url"),
                 std::string("https://soundcloud.com/softcell/sets/some-set"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 2, "ie_key"),
                 std::string(""));  // set URL: not SoundcloudIE-suitable
        CHECK_EQ(sc_test_arr_str(info, "entries", 3, "id"), std::string("4"));
    }

    // ---- user permalink / track station / related ----
    {
        auto info =
            extract_url("https://api.soundcloud.com/users/30909869", ctx);
        CHECK_EQ(sc_test_str(info, "id"), std::string("30909869"));
        CHECK_EQ(sc_test_str(info, "title"), std::string("neilcic"));
        CHECK_EQ(sc_test_arr_size(info, "entries"), 1u);
        CHECK_EQ(sc_test_arr_str(info, "entries", 0, "id"), std::string("5"));
    }
    {
        auto info = extract_url(
            "https://soundcloud.com/stations/track/officialsundial/your-text",
            ctx);
        CHECK_EQ(sc_test_str(info, "id"), std::string("286017854"));
        CHECK_EQ(sc_test_str(info, "title"),
                 std::string("Track station: your text"));
        CHECK_EQ(sc_test_arr_size(info, "entries"), 1u);
    }
    {
        auto info = extract_url(
            "https://soundcloud.com/wajang/sexapil-pingers-5/recommended", ctx);
        CHECK_EQ(sc_test_str(info, "id"), std::string("1084577272"));
        CHECK_EQ(sc_test_str(info, "title"),
                 std::string("Sexapil - Pingers 5 (Recommended)"));
        CHECK_EQ(sc_test_arr_size(info, "entries"), 1u);
        CHECK_EQ(sc_test_arr_str(info, "entries", 0, "id"), std::string("7"));
    }

    // ---- search (scsearch2: limit stops before next_href) ----
    {
        auto info = extract_url("scsearch2:test query", ctx);
        CHECK_EQ(sc_test_str(info, "_type"), std::string("playlist"));
        CHECK_EQ(sc_test_str(info, "id"), std::string("test query"));
        CHECK_EQ(sc_test_str(info, "title"), std::string("test query"));
        CHECK_EQ(sc_test_arr_size(info, "entries"), 2u);
        CHECK_EQ(sc_test_arr_str(info, "entries", 0, "_type"),
                 std::string("url"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 0, "ie_key"),
                 std::string("Soundcloud"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 0, "url"),
                 std::string("https://api.soundcloud.com/tracks/555"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 0, "id"),
                 std::string("555"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 0, "title"),
                 std::string("Search One"));
        CHECK_EQ(sc_test_arr_str(info, "entries", 1, "id"),
                 std::string("666"));
        // flat entries carry formats: null
        const Value* entries = info.find("entries");
        const Value* flat_formats =
            entries->as_array()[0].find("formats");
        CHECK(flat_formats && flat_formats->is_null());
    }

    // ---- embed player URL ----
    {
        auto info = extract_url(
            "https://w.soundcloud.com/player/?visual=true"
            "&url=https%3A%2F%2Fapi.soundcloud.com%2Fplaylists%2F922213810"
            "&show_artwork=true&secret_token=s-ziYey",
            ctx);
        CHECK_EQ(sc_test_str(info, "_type"), std::string("url"));
        CHECK_EQ(sc_test_str(info, "url"),
                 std::string("https://api.soundcloud.com/playlists/922213810"
                             "?secret_token=s-ziYey"));
    }
}

// ---- twitch (group30 draft test fragment) ----
// Paste into tests/test_extractors_group30.cpp after the group28-style
// helpers (starts_with/contains/strf/numf/boolf/arr_size/arr_str/
// fmt_id/fmt_url/fmt_num/entry_str/entry_num/thumb_url/thumb_num/
// chapter_str/chapter_num and the CHECK* macros from test_common.hpp),
// and call test_twitch() from main(). Assumes group30 registers the
// Twitch extractors in the order noted in the extractor draft
// (specific listings/clips before TwitchStreamIE), so extract_url /
// find_extractor dispatch like Python's suitable() overrides.
// Fixtures are the same canned GQL JSON / usher m3u8 as in
// group30_draft_twitch_oracle.py; no real site is contacted.
// GQL requests all POST to https://gql.twitch.tv/gql, so the fetcher
// dispatches on the POST body (operationName / variables), like the
// group28 Chaturbate room_slug dispatch.

static const char* kTwUsherMaster = R"TW(#EXTM3U
#EXT-X-TWITCH-INFO:ORIGIN="sfo",B="false",REGION="US-WEST",USER-IP="203.0.113.1",SERVING-ID="abc",CLUSTER="video-edge",USER-COUNTRY="US",MANIFEST-CLUSTER="video-edge"
#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID="chunked",NAME="720p60 (source)",AUTOSELECT=YES,DEFAULT=YES
#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID="720p60",NAME="720p60",AUTOSELECT=YES,DEFAULT=YES
#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID="audio_only",NAME="Audio Only",AUTOSELECT=NO,DEFAULT=NO
#EXT-X-STREAM-INF:BANDWIDTH=6000000,CODECS="avc1.64002A,mp4a.40.2",RESOLUTION=1280x720,VIDEO="chunked",FRAME-RATE=60.000
https://usher.example.net/vod/chunked/index.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=3000000,CODECS="avc1.64001F,mp4a.40.2",RESOLUTION=1280x720,VIDEO="720p60",FRAME-RATE=60.000
https://usher.example.net/vod/720p60/index.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=160000,CODECS="mp4a.40.2",VIDEO="audio_only"
https://usher.example.net/vod/audio_only/index.m3u8
)TW";

// VOD metadata batch: VideoMetadata + chapter select + seekbar preview.
static const char* kTwVodGql = R"TW([{"data": {"video": {"id": "123456789", "title": "VOD Title", "description": "VOD desc", "lengthSeconds": 3600, "previewThumbnailURL": "https://cdn.example.com/tw/thumb-320x180.jpg", "owner": {"displayName": "Chan Name", "login": "chan"}, "publishedAt": "2023-01-02T03:04:05Z", "viewCount": 12345, "broadcastType": "ARCHIVE", "game": {"displayName": "Fallback Game"}}}}, {"data": {"video": {"moments": {"edges": [{"node": {"positionMilliseconds": 0, "durationMilliseconds": 600000, "description": "Game A"}}, {"node": {"positionMilliseconds": 600000, "durationMilliseconds": 3000000, "description": "Game B"}}, {"node": {"description": "Broken Chapter"}}]}}}}, {"data": {"video": {"seekPreviewsURL": "https://cdn.example.com/tw/storyboard.json"}}}])TW";
static const char* kTwVodMissingGql = R"TW([{"data": {"video": null}}, {"data": {"video": null}}, {"data": {"video": null}}])TW";
static const char* kTwStoryboard = R"TW([{"width": 160, "height": 90, "count": 360, "rows": 5, "cols": 5, "images": ["sb160-0.jpg", "sb160-1.jpg"]}, {"width": 320, "height": 180, "count": 720, "rows": 10, "cols": 10, "images": ["sb320-0.jpg"]}])TW";
static const char* kTwVodToken = R"TW({"data": {"videoPlaybackAccessToken": {"value": "vod-token", "signature": "vod-sig"}}})TW";
static const char* kTwStreamToken = R"TW({"data": {"streamPlaybackAccessToken": {"value": "stream-token", "signature": "stream-sig"}}})TW";

static const char* kTwCollectionGql = R"TW([{"data": {"collection": {"title": "Playthrough Archives", "items": {"edges": [{"node": {"id": "111", "title": "Part 1", "previewThumbnailURL": "https://cdn.example.com/tw/p1.jpg", "lengthSeconds": 60, "viewCount": 10}}, {"node": {"title": "No ID Part"}}, {"node": {"id": "222", "title": "Part 2", "previewThumbnailURL": "https://cdn.example.com/tw/p2.jpg", "lengthSeconds": 120.5, "viewCount": 20}}]}}}}])TW";

// Videos listing, page 1 (cursor cur1) and page 2 (cursor null).
static const char* kTwVideosPage1 = R"TW([{"data": {"user": {"id": "424242", "videos": {"edges": [{"cursor": "cur1", "__typename": "VideoEdge", "node": {"__typename": "Video", "id": "1001", "title": "Archive One", "previewThumbnailURL": "https://cdn.example.com/tw/a1.jpg", "lengthSeconds": 3600, "viewCount": 500}}, {"cursor": "curX", "__typename": "SomethingElseEdge", "node": {"__typename": "Video", "id": "9999", "title": "Skipped"}}, {"cursor": "cur1", "__typename": "VideoEdge", "node": {"__typename": "Video", "id": "1002", "title": "Archive Two", "lengthSeconds": 1800, "viewCount": 250}}]}}}}])TW";
static const char* kTwVideosPage2 = R"TW([{"data": {"user": {"id": "424242", "videos": {"edges": [{"cursor": null, "__typename": "VideoEdge", "node": {"__typename": "Video", "id": "1003", "title": "Archive Three", "lengthSeconds": 900, "viewCount": 100}}]}}}}])TW";
static const char* kTwChannelNotFound = R"TW([{"data": {"user": {"id": "", "videos": {"edges": []}}}}])TW";
// live_from_start probe: first (only) video, published after stream start.
static const char* kTwLiveVodPage = R"TW([{"data": {"user": {"id": "424242", "videos": {"edges": [{"cursor": "curL", "__typename": "VideoEdge", "node": {"__typename": "Video", "id": "555", "title": "Live VOD", "publishedAt": "2023-06-15T12:05:00Z"}}]}}}}])TW";

static const char* kTwClipsListGql = R"TW([{"data": {"user": {"id": "424242", "clips": {"edges": [{"cursor": null, "__typename": "ClipEdge", "node": {"__typename": "Clip", "id": "7001", "url": "https://clips.twitch.tv/TestClipSlug123", "title": "Best Clip", "thumbnailURL": "https://cdn.example.com/tw/clip1.jpg", "durationSeconds": 32.5, "createdAt": "2022-03-04T05:06:07Z", "viewCount": 999, "language": "en"}}]}}}}])TW";
static const char* kTwCollectionsListGql = R"TW([{"data": {"user": {"id": "424242", "collections": {"edges": [{"cursor": null, "__typename": "CollectionsItemEdge", "node": {"__typename": "Collection", "id": "o9zZer3IQBhTJw", "title": "Playthrough Archives", "thumbnailURL": "https://cdn.example.com/tw/col.jpg", "lengthSeconds": 7200, "updatedAt": "2023-01-02T03:04:05Z", "viewCount": 77}}]}}}}])TW";

// Stream batch: StreamMetadata + ComscoreStreamingQuery + VideoPreviewOverlay.
static const char* kTwStreamGql = R"TW([{"data": {"user": {"stream": {"id": "987654321", "createdAt": "2023-06-15T12:00:00Z", "viewers": 4242, "type": "live"}}}}, {"data": {"user": {"displayName": "Chan Name", "broadcastSettings": {"title": "Live title desc"}}}}, {"data": {"user": {"stream": {"previewImageURL": "https://cdn.example.com/tw/live-320x180.jpg"}}}}])TW";
static const char* kTwStreamOfflineGql = R"TW([{"data": {"user": {"stream": null}}}, {"data": {"user": {"displayName": "Offline Chan"}}}, {"data": {"user": {"stream": null}}}])TW";
static const char* kTwStreamMissingGql = R"TW([{"data": {"user": null}}, {"data": {"user": null}}, {"data": {"user": null}}])TW";

static const char* kTwClipGql = R"TW([{"data": {"clip": {"id": "396245304", "title": "Clip Title", "durationSeconds": 32, "viewCount": 999, "createdAt": "2022-03-04T05:06:07Z", "thumbnailURL": "https://cdn.example.com/tw/clip-small.jpg", "broadcaster": {"displayName": "Chan Name", "id": "25163635", "isPartner": true, "followers": {"totalCount": 123456}}, "curator": {"displayName": "curator_name", "id": "43566419"}, "game": {"displayName": "Just Chatting"}, "playbackAccessToken": {"value": "clip-token", "signature": "clip-sig"}, "assets": [{"aspectRatio": 1.7777778, "thumbnailURL": "https://cdn.example.com/tw/clip-default.jpg", "videoQualities": [{"quality": "720", "frameRate": 30, "sourceURL": "https://cdn.example.com/tw/clip%7C396245304-720.mp4"}, {"quality": "360", "frameRate": 30, "sourceURL": "https://cdn.example.com/tw/clip-360.mp4"}, {"quality": "bad", "frameRate": 30, "sourceURL": "not a url"}]}, {"aspectRatio": 0.5625, "thumbnailURL": "https://cdn.example.com/tw/clip-portrait.jpg", "videoQualities": [{"quality": "720", "frameRate": 30, "sourceURL": "https://cdn.example.com/tw/portrait/clip%7C396245304.mp4"}]}]}}}])TW";
static const char* kTwClipGoneGql = R"TW([{"data": {"clip": null}}])TW";

static ExtractContext twitch_ctx_for(
    const Value& params = Value::object({})) {
    WebpageFetcher fetch = [](const FetchRequest& req)
        -> std::optional<FetchResult> {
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
        // GQL: one endpoint, dispatch on the POST body. The C++ port
        // dumps compact JSON; Python's oracle dumps with spaces, so
        // match on operation names / bare values only.
        if (starts_with(url, "https://gql.twitch.tv/gql")) {
            if (contains(body, "videoPlaybackAccessToken"))
                return FetchResult{kTwVodToken, url};
            if (contains(body, "streamPlaybackAccessToken"))
                return FetchResult{kTwStreamToken, url};
            if (contains(body, "VideoMetadata")) {
                if (contains(body, "\"999\""))
                    return FetchResult{kTwVodMissingGql, url};
                return FetchResult{kTwVodGql, url};
            }
            if (contains(body, "CollectionSideBar"))
                return FetchResult{kTwCollectionGql, url};
            if (contains(body, "FilterableVideoTower_Videos")) {
                if (contains(body, "ghostchan"))
                    return FetchResult{kTwChannelNotFound, url};
                if (contains(body, "cur1"))
                    return FetchResult{kTwVideosPage2, url};
                // live_from_start probe: broadcastType null, limit 1.
                if (contains(body, "null"))
                    return FetchResult{kTwLiveVodPage, url};
                return FetchResult{kTwVideosPage1, url};
            }
            if (contains(body, "ClipsCards__User"))
                return FetchResult{kTwClipsListGql, url};
            if (contains(body, "ChannelCollectionsContent"))
                return FetchResult{kTwCollectionsListGql, url};
            if (contains(body, "StreamMetadata")) {
                if (contains(body, "offlinechan"))
                    return FetchResult{kTwStreamOfflineGql, url};
                if (contains(body, "ghostchan"))
                    return FetchResult{kTwStreamMissingGql, url};
                return FetchResult{kTwStreamGql, url};
            }
            if (contains(body, "ShareClipRenderStatus")) {
                if (contains(body, "GoneClip"))
                    return FetchResult{kTwClipGoneGql, url};
                return FetchResult{kTwClipGql, url};
            }
            return std::nullopt;
        }
        if (starts_with(url, "https://usher.ttvnw.net/vod/123456789.m3u8"))
            return FetchResult{kTwUsherMaster, url};
        if (starts_with(url,
                        "https://usher.ttvnw.net/api/channel/hls/chan.m3u8"))
            return FetchResult{kTwUsherMaster, url};
        if (starts_with(url, "https://cdn.example.com/tw/storyboard.json"))
            return FetchResult{kTwStoryboard, url};
        return std::nullopt;
    };
    return make_context(fetch, params);
}

static void test_twitch() {
    auto ctx = twitch_ctx_for();

    // Dispatch order replaces Python's suitable() overrides.
    CHECK_EQ(sc_ie_key("https://www.twitch.tv/videos/123456789"),
             "TwitchVod");
    CHECK_EQ(sc_ie_key("https://www.twitch.tv/collections/abc123"),
             "TwitchCollection");
    CHECK_EQ(sc_ie_key("https://www.twitch.tv/chan/videos?filter=clips"),
             "TwitchVideosClips");
    CHECK_EQ(
        sc_ie_key("https://www.twitch.tv/chan/videos?filter=collections"),
        "TwitchVideosCollections");
    CHECK_EQ(sc_ie_key("https://www.twitch.tv/chan/videos"),
             "TwitchVideos");
    CHECK_EQ(sc_ie_key("https://clips.twitch.tv/TestClipSlug123"),
             "TwitchClips");
    CHECK_EQ(sc_ie_key("https://www.twitch.tv/chan/clip/TestClipSlug123"),
             "TwitchClips");
    CHECK_EQ(sc_ie_key("https://www.twitch.tv/chan"),
             "TwitchStream");
    CHECK_EQ(sc_ie_key("https://player.twitch.tv/?channel=chan"),
             "TwitchStream");
    // ---- VOD ----
    {
        auto info = extract_url(
            "https://www.twitch.tv/videos/123456789?t=5m10s", ctx);
        CHECK_EQ(strf(info, "id"), "v123456789");
        CHECK_EQ(strf(info, "title"), "VOD Title");
        CHECK_EQ(strf(info, "description"), "VOD desc");
        CHECK_NEAR(numf(info, "duration"), 3600, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1672628645, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 12345, 0.001);
        CHECK_NEAR(numf(info, "start_time"), 310, 0.001);
        CHECK_EQ(strf(info, "uploader"), "Chan Name");
        CHECK_EQ(strf(info, "uploader_id"), "chan");
        CHECK_EQ(boolf(info, "is_live"), 0);
        CHECK_EQ(boolf(info, "was_live"), 1);
        CHECK_EQ(arr_size(info, "thumbnails"), 2);
        CHECK_EQ(thumb_url(info, 0),
                 "https://cdn.example.com/tw/thumb-0x0.jpg");
        CHECK_NEAR(thumb_num(info, 0, "preference"), 1, 0.001);
        CHECK_EQ(thumb_url(info, 1),
                 "https://cdn.example.com/tw/thumb-320x180.jpg");
        // Broken chapter (no position/duration) is skipped.
        CHECK_EQ(arr_size(info, "chapters"), 2);
        CHECK_EQ(chapter_str(info, 0, "title"), "Game A");
        CHECK_NEAR(chapter_num(info, 0, "start_time"), 0, 0.001);
        CHECK_NEAR(chapter_num(info, 0, "end_time"), 600, 0.001);
        CHECK_EQ(chapter_str(info, 1, "title"), "Game B");
        CHECK_NEAR(chapter_num(info, 1, "start_time"), 600, 0.001);
        CHECK_NEAR(chapter_num(info, 1, "end_time"), 3600, 0.001);
        // 3 usher formats + 2 storyboard formats (sb0 = widest).
        CHECK_EQ(arr_size(info, "formats"), 5);
        CHECK_EQ(fmt_id(info, 0), "720p60 (source)");
        CHECK_EQ(fmt_url(info, 0),
                 "https://usher.example.net/vod/chunked/index.m3u8");
        // _prefer_source via the /chunked/ URL.
        CHECK_NEAR(fmt_num(info, 0, "quality"), 10, 0.001);
        CHECK_EQ(strf(info.find("formats")->as_array()[0], "format_note"),
                 "Source");
        CHECK_NEAR(fmt_num(info, 0, "height"), 720, 0.001);
        // Usher query carries the playback access token.
        CHECK(contains(
            strf(info.find("formats")->as_array()[0], "manifest_url"),
            "sig=vod-sig"));
        CHECK(contains(
            strf(info.find("formats")->as_array()[0], "manifest_url"),
            "token=vod-token"));
        CHECK_EQ(fmt_id(info, 1), "720p60");
        CHECK_EQ(fmt_id(info, 2), "Audio Only");
        CHECK_EQ(fmt_id(info, 3), "sb0");
        CHECK_EQ(fmt_url(info, 3),
                 "https://cdn.example.com/tw/sb320-0.jpg");
        CHECK_NEAR(fmt_num(info, 3, "width"), 320, 0.001);
        CHECK_NEAR(fmt_num(info, 3, "fps"), 0.2, 0.001);
        CHECK_EQ(fmt_id(info, 4), "sb1");
        CHECK_NEAR(fmt_num(info, 4, "width"), 160, 0.001);
    }
    {
        // live_from_start marks every usher format.
        auto lfs_ctx = twitch_ctx_for(
            Value::object({{"live_from_start", Value(true)}}));
        auto info = extract_url("https://www.twitch.tv/videos/123456789",
                                lfs_ctx);
        const Value& f0 = info.find("formats")->as_array()[0];
        CHECK_EQ(boolf(f0, "is_from_start"), 1);
        const Value* dl = f0.find("downloader_options");
        CHECK(dl && dl->find("ffmpeg_args") &&
              dl->find("ffmpeg_args")->as_array().size() == 2);
    }
    CHECK_THROWS(extract_url("https://www.twitch.tv/videos/999", ctx));
    // ---- collection ----
    {
        auto info = extract_url(
            "https://www.twitch.tv/collections/o9zZer3IQBhTJw", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "o9zZer3IQBhTJw");
        CHECK_EQ(strf(info, "title"), "Playthrough Archives");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "_type"), "url_transparent");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "TwitchVod");
        CHECK_EQ(entry_str(info, 0, "id"), "v111");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://www.twitch.tv/videos/111");
        CHECK_EQ(entry_str(info, 1, "id"), "v222");
        CHECK_NEAR(entry_num(info, 1, "duration"), 120.5, 0.001);
    }
    // ---- videos listing (2 pages via cursor) ----
    {
        auto info = extract_url(
            "https://www.twitch.tv/chan/videos?filter=archives&sort=views",
            ctx);
        CHECK_EQ(strf(info, "id"), "chan");
        CHECK_EQ(strf(info, "title"),
                 "chan - Past Broadcasts sorted by Popular");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "id"), "v1001");
        CHECK_EQ(entry_str(info, 1, "id"), "v1002");
        CHECK_EQ(entry_str(info, 2, "id"), "v1003");
        CHECK_NEAR(entry_num(info, 2, "view_count"), 100, 0.001);
    }
    CHECK_THROWS(
        extract_url("https://www.twitch.tv/ghostchan/videos", ctx));
    // ---- clips listing ----
    {
        auto info =
            extract_url("https://www.twitch.tv/chan/clips?range=all", ctx);
        CHECK_EQ(strf(info, "title"), "chan - Clips Top All");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "ie_key"), "TwitchClips");
        CHECK_EQ(entry_str(info, 0, "id"), "7001");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://clips.twitch.tv/TestClipSlug123");
        CHECK_NEAR(entry_num(info, 0, "timestamp"), 1646370367, 0.001);
        CHECK_EQ(entry_str(info, 0, "language"), "en");
    }
    // ---- collections listing ----
    {
        auto info = extract_url(
            "https://www.twitch.tv/chan/videos?filter=collections", ctx);
        CHECK_EQ(strf(info, "title"), "chan - Collections");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "ie_key"), "TwitchCollection");
        CHECK_EQ(entry_str(info, 0, "id"), "o9zZer3IQBhTJw");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://www.twitch.tv/collections/o9zZer3IQBhTJw");
    }
    // ---- stream (live) ----
    {
        auto info = extract_url("https://www.twitch.tv/chan", ctx);
        CHECK_EQ(strf(info, "id"), "987654321");
        CHECK_EQ(strf(info, "display_id"), "chan");
        CHECK_EQ(strf(info, "title"), "Chan Name (live)");
        CHECK_EQ(strf(info, "description"), "Live title desc");
        CHECK_EQ(strf(info, "uploader"), "Chan Name");
        CHECK_EQ(strf(info, "uploader_id"), "chan");
        CHECK_NEAR(numf(info, "timestamp"), 1686830400, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 4242, 0.001);
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_EQ(thumb_url(info, 0),
                 "https://cdn.example.com/tw/live-0x0.jpg");
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_NEAR(fmt_num(info, 0, "quality"), 10, 0.001);
    }
    {
        // live_from_start returns the recording VOD url entry instead.
        auto lfs_ctx = twitch_ctx_for(
            Value::object({{"live_from_start", Value(true)}}));
        auto info = extract_url("https://www.twitch.tv/chan", lfs_ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "ie_key"), "TwitchVod");
        CHECK_EQ(strf(info, "id"), "v555");
        CHECK_EQ(strf(info, "url"), "https://www.twitch.tv/videos/555");
        CHECK(info.find("timestamp") == nullptr);
    }
    CHECK_THROWS(extract_url("https://www.twitch.tv/offlinechan", ctx));
    CHECK_THROWS(extract_url("https://www.twitch.tv/ghostchan", ctx));
    // ---- clip ----
    {
        auto info =
            extract_url("https://clips.twitch.tv/TestClipSlug123", ctx);
        CHECK_EQ(strf(info, "id"), "396245304");
        CHECK_EQ(strf(info, "display_id"), "TestClipSlug123");
        CHECK_EQ(strf(info, "title"), "Clip Title");
        CHECK_NEAR(numf(info, "duration"), 32, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 999, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1646370367, 0.001);
        CHECK_EQ(arr_str(info, "creators", 0), "Chan Name");
        CHECK_EQ(strf(info, "channel"), "Chan Name");
        CHECK_EQ(strf(info, "channel_id"), "25163635");
        CHECK_EQ(boolf(info, "channel_is_verified"), 1);
        CHECK_NEAR(numf(info, "channel_follower_count"), 123456, 0.001);
        CHECK_EQ(strf(info, "uploader"), "curator_name");
        CHECK_EQ(strf(info, "uploader_id"), "43566419");
        CHECK_EQ(arr_str(info, "categories", 0), "Just Chatting");
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0),
                 "twitchclips 396245304");
        // 720 + 360 (bad sourceURL dropped) + portrait-720.
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_EQ(fmt_id(info, 0), "720");
        CHECK_NEAR(fmt_num(info, 0, "height"), 720, 0.001);
        CHECK(contains(fmt_url(info, 0), "sig=clip-sig"));
        CHECK(contains(fmt_url(info, 0), "token=clip-token"));
        CHECK_EQ(fmt_id(info, 1), "360");
        CHECK_EQ(fmt_id(info, 2), "portrait-720");
        CHECK_NEAR(fmt_num(info, 2, "quality"), -2, 0.001);
        CHECK_NEAR(fmt_num(info, 2, "aspect_ratio"), 0.5625, 0.001);
        CHECK_EQ(arr_size(info, "thumbnails"), 3);
        CHECK_EQ(thumb_url(info, 0),
                 "https://cdn.example.com/tw/clip-default.jpg");
        CHECK_EQ(thumb_url(info, 1),
                 "https://cdn.example.com/tw/clip-portrait.jpg");
        CHECK_EQ(thumb_url(info, 2),
                 "https://cdn.example.com/tw/clip-small.jpg");
    }
    CHECK_THROWS(extract_url("https://clips.twitch.tv/GoneClip", ctx));
}

// ---- openrec (mellowfan) test fragment for test_extractors_group30.cpp ----
// Paste into the group30 test file (fixtures + test_openrec()); call
// test_openrec() from main(). Fixtures are the same canned pages/JSON as
// in group30_draft_openrec_oracle.py. The fetcher serves canned pages,
// so no real site is contacted. Assumes the usual test helpers from
// test_common.hpp (CHECK / CHECK_EQ / CHECK_NEAR / CHECK_THROWS) and
// `using namespace ytdlp;`. Extraction goes through
// register_openrec_extractors + suitable() rather than extract_url(),
// so the fragment also works before group30 is wired into
// all_extractors().

static const char* kOrM3u8Master = R"OR(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)OR";
static const char* kOrM3u8Media = R"OR(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-TARGETDURATION:10
#EXT-X-MEDIA-SEQUENCE:0
#EXTINF:10.0,
seg1.ts
#EXTINF:10.0,
seg2.ts
)OR";

// ---- live (archive) ----
static const char* kOrLivePage = R"OR(<html><body><script>window.pageStore = {"v8": {"movie": {"title": "Live <b>Title</b>", "casts": [{"name": "Cast A"}, {"name": ""}, {"name": "Cast B"}], "game": {"title": "Game Cat"}, "introduction": "Desc<br>line2", "playTime": {"value": 3600000}, "lThumbnailUrl": "https://cdn.example.com/orec/live-large.jpg", "thumbnailUrl": "https://cdn.example.com/orec/live-small.jpg", "startedAt": {"time": 1685271819000}, "totalViews": 12345, "onAirStatus": "ARCHIVE", "publicType": "public", "targetMembers": [{"type": "free"}], "chapters": [{"chapterAt": {"time": 1685271879000}, "title": "Chapter One"}, {"chapterAt": {"time": 0}, "title": "skipped"}, {"chapterAt": {"time": 1685272419000}, "title": "<i>Chapter Two</i>"}], "channel": {"user": {"followers": 999, "id": "chan1", "name": "Channel One", "isOfficial": true}}}}, "movieStore": {"tags": ["tag1", "<b>tag2</b>", ""], "willStartAt": "2023-05-28T20:00:00+09:00"}, "commentStore": {"commentCount": 42}};</script></body></html>)OR";
static const char* kOrLiveDetail = R"OR({"data": {"items": [{"media": {"url": "https://cdn.example.com/orec/live-master.m3u8", "url_audio": "https://cdn.example.com/orec/live-audio.m3u8"}, "subs_trial_media": {"url": "https://cdn.example.com/orec/live-trial.m3u8"}}]}})OR";
static const char* kOrMeFree = R"OR({"data": {"items": [{"is_premium": false}]}})OR";
// Chats page 1 (from 2023-05-28T20:03:39+0900) and page 2 (from
// 2023-05-28T20:04:10+0900, one chat past the end of the archive).
static const char* kOrChats1 = R"OR([{"posted_at": "2023-05-28T20:03:49+09:00", "message": "hello <b>world</b>", "stamp": null, "user": {"is_premium": true, "id": 111, "nickname": "Alice"}}, {"posted_at": "2023-05-28T20:03:49+09:00", "message": "second &amp; more", "stamp": false, "user": {"is_premium": false, "id": "222", "nickname": "Bob"}}, {"posted_at": "2023-05-28T20:03:59+09:00", "message": "stamp msg", "stamp": {"id": 1}, "user": {"is_premium": false, "id": 333, "nickname": "Stampy"}}, {"posted_at": "2023-05-28T20:04:09+09:00", "message": "", "stamp": null, "user": {"is_premium": false, "id": 444, "nickname": "Empty"}}])OR";
static const char* kOrChats2 = R"OR([{"posted_at": "2023-05-28T21:03:44+09:00", "message": "after end", "stamp": null, "user": {"id": 555, "nickname": "Carol"}}])OR";

// ---- live (premium, encoded pageStore) ----
static const char* kOrPremiumPage = R"OR(<html><body><script>window.pageStore = JSON.parse(decodeURIComponent("%7B%22v8%22%3A%7B%22movie%22%3A%7B%22title%22%3A%22Premium%20%3Cb%3ELive%3C%2Fb%3E%22%2C%22introduction%22%3A%22Premium%20desc%22%2C%22playTime%22%3A%7B%22value%22%3A1800000%7D%2C%22startedAt%22%3A%7B%22time%22%3A1685271819000%7D%2C%22totalViews%22%3A777%2C%22onAirStatus%22%3A%22ARCHIVE%22%2C%22publicType%22%3A%22premium%22%2C%22targetMembers%22%3A%5B%7B%22type%22%3A%22free%22%7D%5D%2C%22lThumbnailUrl%22%3A%22https%3A%2F%2Fcdn.example.com%2Forec%2Fprem.jpg%22%2C%22channel%22%3A%7B%22user%22%3A%7B%22followers%22%3A10%2C%22id%22%3A%22chan1%22%2C%22name%22%3A%22Channel%20One%22%2C%22isOfficial%22%3Afalse%7D%7D%7D%7D%2C%22movieStore%22%3A%7B%22tags%22%3A%5B%22prem%22%5D%7D%2C%22commentStore%22%3A%7B%22commentCount%22%3A3%7D%7D"));</script></body></html>)OR";
static const char* kOrPremiumDetail = R"OR({"data": {"items": [{"media": {"url": "https://cdn.example.com/orec/prem-master.m3u8"}}]}})OR";

// ---- live (upcoming / not found / DVR) ----
static const char* kOrUpcomingPage = R"OR(<html><body><script>window.pageStore = {"v8": {"movie": {"title": "Soon Live", "playTime": {"value": 0}, "startedAt": {"time": 1893521045000}, "onAirStatus": "COMING_UP", "channel": {"user": {"id": "chan1", "name": "Channel One"}}}}, "movieStore": {"willStartAt": "2030-01-02T03:04:05+09:00"}};</script></body></html>)OR";
static const char* kOrGonePage = R"OR(<html><body><script>window.pageStore = {"movieStore": {"notFound": true}};</script></body></html>)OR";
static const char* kOrDvrPage = R"OR(<html><body><script>window.pageStore = {"v8": {"movie": {"title": "Now Live", "playTime": {"value": 600000}, "startedAt": {"time": 1685271819000}, "onAirStatus": "LIVE_STREAMING", "channel": {"user": {"id": "chan1", "name": "Channel One"}}}}, "movieStore": {}, "commentStore": {"commentCount": 7}};</script></body></html>)OR";
static const char* kOrDvrDetail = R"OR({"data": {"items": [{"media": {"url": "https://cdn.example.com/orec/now-master.m3u8", "url_dvr": "https://cdn.example.com/orec/now-dvr.m3u8"}, "subs_trial_media": {"url_dvr_audio": "https://cdn.example.com/orec/now-dvr-audio.m3u8"}}]}})OR";
static const char* kOrEmptyDetail = R"OR({"data": {"items": []}})OR";

// ---- capture ----
static const char* kOrCapturePage = R"OR(<html><body><script>window.pageStore = {"capture": {"source": "https://cdn.example.com/orec/cap-master.m3u8", "title": "Cap <b>Title</b>", "startTime": 100, "endTime": 189, "thumbnailUrl": "https://cdn.example.com/orec/cap.jpg", "publishedAt": "2021-11-22T12:34:31+09:00"}, "movie": {"channel": {"name": "Channel One", "id": "chan1"}}};</script></body></html>)OR";

// ---- movie ----
static const char* kOrMoviePage = R"OR(<html><body><script>window.pageStore = {"v8": {"movie": {"title": "Movie Title", "game": {"title": "Talk"}, "introduction": "Movie desc", "playTime": {"value": 771000}, "thumbnailUrl": "https://cdn.example.com/orec/movie.jpg", "startedAt": {"time": 1685271819000}, "totalViews": 55, "onAirStatus": "UPLOADED", "targetMembers": [{"type": "free"}], "channel": {"user": {"followers": 5, "id": "chan1", "name": "Channel One", "isOfficial": false}}}}, "movieStore": {"tags": ["talk"]}};</script></body></html>)OR";
static const char* kOrMovieDetail = R"OR({"data": {"items": [{"media": {"url": "https://cdn.example.com/orec/movie-master.m3u8", "url_audio": "https://cdn.example.com/orec/movie-audio.m3u8"}, "subs_trial_media": {"url": "https://cdn.example.com/orec/movie-trial.m3u8"}}]}})OR";

// ---- playlist (API + webpage fallback) ----
static const char* kOrPlaylistApi = R"OR({"data": {"items": [{"title": "My <b>Playlist</b>", "playlist_movies": [{"movie": {"id": "liveabc1234", "is_live": true}}, {"movie": {"id": "mov12345678", "is_live": false}}], "playlist_captures": [{"capture_relation": {"capture": {"id": "cap12345678"}}}]}]}})OR";
static const char* kOrPlaylistApiEmpty = R"OR({"data": {"items": []}})OR";
static const char* kOrPlaylistPage = R"OR(<html><body><div class="sc-1ak77bz-10">Web <b>Playlist</b></div><div class="sc-vc0xhn-0"><a class="sc-1ddd11y-0" href="/live/liveabc1234">one</a></div><div class="sc-vc0xhn-0"><a class="sc-1ddd11y-0" href="/live/liveabc1234">dup</a></div><div class="sc-vc0xhn-0"><a class="sc-1ddd11y-0" href="/movie/mov12345678">two</a></div><div class="sc-vc0xhn-0"><span>no link</span></div><div class="sc-vc0xhn-0"><a class="sc-1ddd11y-0" href="https://www.mellow-fan.com/capture/cap12345678">three</a></div></body></html>)OR";

// ---- channel ----
static const char* kOrChannelPage = R"OR(<html><body><script>window.pageStore = {"state": {"_channel": {"movieCount": 41, "user": {"name": "Channel One"}}}};</script></body></html>)OR";
static const char* kOrChannelPage1 = R"OR([{"id": "liveabc1234", "movie_type": "1"}, {"id": "mov12345678", "movie_type": "2"}, {"id": "", "movie_type": "1"}, {"movie_type": "1"}])OR";
static const char* kOrChannelPage2 = R"OR([{"id": "mov87654321", "movie_type": 1}])OR";

// ---- channel search ----
static const char* kOrSearchMovie1 = R"OR([{"id": "liveabc1234", "is_live": true}, {"id": "mov12345678", "is_live": false}])OR";
static const char* kOrSearchMovie2 = R"OR([{"id": "mov87654321", "is_live": false}])OR";
static const char* kOrSearchCapture1 = R"OR([{"capture": {"id": "cap12345678"}}, {"id": "cap87654321"}])OR";
static const char* kOrSearchEmpty = R"OR([])OR";

static bool kOrStartsWith(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool kOrContains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}

static ExtractContext kOrCtx(const Value& params = Value::object({})) {
    WebpageFetcher fetch = [](const FetchRequest& req) -> std::optional<FetchResult> {
        std::string url = req.url;
        if (auto h = url.find('#'); h != std::string::npos) url = url.substr(0, h);
        if (!req.query.empty()) {
            url += (url.find('?') == std::string::npos) ? "?" : "&";
            bool first = true;
            for (const auto& [k, v] : req.query) {
                if (!first) url += "&";
                first = false;
                url += k + "=" + v;  // raw, like the group28 fixture fetcher
            }
        }
        auto reply = [&url](const char* body) {
            return std::optional<FetchResult>(FetchResult{body, url});
        };
        // webpages
        if (url == "https://www.mellow-fan.com/live/liveabc1234") return reply(kOrLivePage);
        if (url == "https://www.mellow-fan.com/live/prem1234567") return reply(kOrPremiumPage);
        if (url == "https://www.mellow-fan.com/live/soon1234567") return reply(kOrUpcomingPage);
        if (url == "https://www.mellow-fan.com/live/gone1234567") return reply(kOrGonePage);
        if (url == "https://www.mellow-fan.com/live/livenow1234") return reply(kOrDvrPage);
        if (url == "https://www.mellow-fan.com/capture/cap12345678") return reply(kOrCapturePage);
        if (url == "https://www.mellow-fan.com/movie/mov12345678") return reply(kOrMoviePage);
        if (url == "https://www.mellow-fan.com/user/chan1/playlist/plweb123456")
            return reply(kOrPlaylistPage);
        if (url == "https://www.mellow-fan.com/user/chan1") return reply(kOrChannelPage);
        // apiv5 (users/me must precede users/me/playlists)
        if (kOrStartsWith(url, "https://apiv5.mellow-fan.com/api/v5/users/me/playlists/plapi123456"))
            return reply(kOrPlaylistApi);
        if (kOrStartsWith(url, "https://apiv5.mellow-fan.com/api/v5/users/me/playlists/plweb123456"))
            return reply(kOrPlaylistApiEmpty);
        if (url == "https://apiv5.mellow-fan.com/api/v5/users/me") return reply(kOrMeFree);
        if (kOrStartsWith(url, "https://apiv5.mellow-fan.com/api/v5/movies/liveabc1234/detail"))
            return reply(kOrLiveDetail);
        if (kOrStartsWith(url, "https://apiv5.mellow-fan.com/api/v5/movies/prem1234567/detail"))
            return reply(kOrPremiumDetail);
        if (kOrStartsWith(url, "https://apiv5.mellow-fan.com/api/v5/movies/livenow1234/detail"))
            return reply(kOrDvrDetail);
        if (kOrStartsWith(url, "https://apiv5.mellow-fan.com/api/v5/movies/mov12345678/detail"))
            return reply(kOrMovieDetail);
        if (kOrContains(url, "/detail")) return reply(kOrEmptyDetail);
        // public API: chats
        if (kOrStartsWith(url, "https://public.mellow-fan.com/external/api/v5/movies/liveabc1234/chats")) {
            if (kOrContains(url, "from_created_at=2023-05-28T20:03:39+0900"))
                return reply(kOrChats1);
            if (kOrContains(url, "from_created_at=2023-05-28T20:04:10+0900"))
                return reply(kOrChats2);
            return reply(kOrSearchEmpty);
        }
        // public API: channel listing (search-movies + channel_ids)
        if (kOrStartsWith(url, "https://public.mellow-fan.com/external/api/v5/search-movies") &&
            kOrContains(url, "onair_status=2")) {
            if (kOrContains(url, "page=1")) return reply(kOrChannelPage1);
            if (kOrContains(url, "page=2")) return reply(kOrChannelPage2);
            return reply(kOrSearchEmpty);
        }
        // public API: channel search
        if (kOrStartsWith(url, "https://public.mellow-fan.com/external/api/v5/search-movies")) {
            if (kOrContains(url, "page=1")) return reply(kOrSearchMovie1);
            if (kOrContains(url, "page=2")) return reply(kOrSearchMovie2);
            return reply(kOrSearchEmpty);
        }
        if (kOrStartsWith(url, "https://public.mellow-fan.com/external/api/v5/search-captures")) {
            if (kOrContains(url, "page=1")) return reply(kOrSearchCapture1);
            return reply(kOrSearchEmpty);
        }
        // HLS manifests: *-audio.m3u8 is a media playlist, the rest masters
        if (kOrStartsWith(url, "https://cdn.example.com/orec/")) {
            if (kOrContains(url, "-audio.m3u8")) return reply(kOrM3u8Media);
            return reply(kOrM3u8Master);
        }
        return std::nullopt;
    };
    return make_context(fetch, params);
}

static Value kOrExtract(const std::string& url, ExtractContext& ctx) {
    std::vector<std::shared_ptr<InfoExtractor>> ies;
    register_group30_extractors(ies);
    for (auto& ie : ies) {
        if (ie->suitable(url)) return ie->real_extract(url, ctx);
    }
    throw ExtractorError("no openrec extractor suitable for " + url);
}
static std::string kOrStr(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_string()) ? f->as_string() : std::string();
}
static double kOrNum(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_number()) ? f->as_number() : -1;
}
static size_t kOrArrSize(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_array()) ? f->as_array().size() : 0;
}
static std::string kOrArrStr(const Value& v, const char* key, size_t i) {
    const Value* f = v.find(key);
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    const Value& e = f->as_array()[i];
    return e.is_string() ? e.as_string() : std::string("\x01");
}
static std::string kOrEntryStr(const Value& v, size_t i, const char* key) {
    const Value* e = v.find("entries");
    if (!e || !e->is_array() || i >= e->as_array().size()) return std::string("\x01");
    return kOrStr(e->as_array()[i], key);
}
static std::string kOrFmtUrl(const Value& v, size_t i) {
    const Value* f = v.find("formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    return kOrStr(f->as_array()[i], "url");
}

static void test_openrec() {
    auto ctx = kOrCtx();

    // ---- suitable() / ie_key routing ----
    {
        std::vector<std::shared_ptr<InfoExtractor>> ies;
        register_group30_extractors(ies);
        int openrec_count = 0;
        for (auto& ie : ies)
            if (ie->ie_key().rfind("mellowfan", 0) == 0) ++openrec_count;
        CHECK_EQ(openrec_count, 6);
        auto key_for = [&ies](const std::string& url) {
            for (auto& ie : ies)
                if (ie->suitable(url)) return ie->ie_key();
            return std::string();
        };
        CHECK_EQ(key_for("https://www.openrec.tv/live/e2zwj0mp6ro"), "mellowfan");
        CHECK_EQ(key_for("https://www.mellow-fan.com/m/live/abc"), "mellowfan");
        CHECK_EQ(key_for("https://www.mellow-fan.com/capture/abc"), "mellowfan:capture");
        CHECK_EQ(key_for("https://www.mellow-fan.com/movie/abc"), "mellowfan:movie");
        CHECK_EQ(key_for("https://www.mellow-fan.com/user/chan1/playlist/pl1"),
                 "mellowfan:playlist");
        CHECK_EQ(key_for("https://www.mellow-fan.com/user/chan1"), "mellowfan:channel");
        CHECK_EQ(key_for("https://www.mellow-fan.com/user/chan1/search?search_query=x"),
                 "mellowfan:channel:search");
        CHECK_EQ(key_for("https://www.mellow-fan.com/user/chan1/search/movie?search_query=x"),
                 "mellowfan:channel:search");
        CHECK_EQ(key_for("https://www.mellow-fan.com/user/chan1/videos"), "");
    }

    // ---- live archive ----
    {
        auto info = kOrExtract("https://www.mellow-fan.com/live/liveabc1234", ctx);
        CHECK_EQ(kOrStr(info, "id"), "liveabc1234");
        CHECK_EQ(kOrStr(info, "title"), "Live Title");
        CHECK_EQ(kOrStr(info, "description"), "Desc\nline2");
        CHECK_EQ(kOrStr(info, "availability"), "public");
        CHECK_EQ(kOrStr(info, "live_status"), "was_live");
        CHECK_NEAR(kOrNum(info, "duration"), 3600, 0.001);
        CHECK_NEAR(kOrNum(info, "timestamp"), 1685271819, 0.001);
        CHECK_NEAR(kOrNum(info, "release_timestamp"), 1685271600, 0.001);
        CHECK_NEAR(kOrNum(info, "view_count"), 12345, 0.001);
        CHECK_NEAR(kOrNum(info, "comment_count"), 42, 0.001);
        CHECK_EQ(kOrStr(info, "thumbnail"), "https://cdn.example.com/orec/live-large.jpg");
        CHECK_EQ(kOrArrSize(info, "tags"), 2);
        CHECK_EQ(kOrArrStr(info, "tags", 1), "tag2");
        CHECK_EQ(kOrArrSize(info, "cast"), 2);
        CHECK_EQ(kOrArrStr(info, "categories", 0), "Game Cat");
        CHECK_EQ(kOrStr(info, "channel"), "Channel One");
        CHECK_EQ(kOrStr(info, "channel_id"), "chan1");
        CHECK_NEAR(kOrNum(info, "channel_follower_count"), 999, 0.001);
        CHECK(info.find("channel_is_verified") &&
              info.find("channel_is_verified")->as_bool());
        CHECK_EQ(kOrStr(*info.find("http_headers"), "Referer"),
                 "https://www.mellow-fan.com/");
        // chapters: the chapterAt=0 entry is filtered out
        CHECK_EQ(kOrArrSize(info, "chapters"), 2);
        const Value& chapters = *info.find("chapters");
        CHECK_NEAR(kOrNum(chapters.as_array()[0], "start_time"), 60, 0.001);
        CHECK_EQ(kOrStr(chapters.as_array()[0], "title"), "Chapter One");
        CHECK_NEAR(kOrNum(chapters.as_array()[1], "start_time"), 600, 0.001);
        CHECK_EQ(kOrStr(chapters.as_array()[1], "title"), "Chapter Two");
        // formats: media url (2) + media url_audio (1) + trial url (2)
        CHECK_EQ(kOrArrSize(info, "formats"), 5);
        CHECK_EQ(kOrFmtUrl(info, 0), "https://cdn.example.com/orec/low.m3u8");
        CHECK_EQ(kOrFmtUrl(info, 2), "https://cdn.example.com/orec/live-audio.m3u8");
        CHECK_EQ(kOrFmtUrl(info, 3), "https://cdn.example.com/orec/low.m3u8");
        // no subtitles unless requested
        CHECK(info.find("subtitles") && info.find("subtitles")->is_object() &&
              info.find("subtitles")->as_object().empty());
    }
    // ---- live archive + chat subtitles ----
    {
        auto sub_ctx = kOrCtx(Value::object({{"writesubtitles", Value(true)}}));
        auto info = kOrExtract("https://www.mellow-fan.com/live/liveabc1234", sub_ctx);
        const Value* subs = info.find("subtitles");
        CHECK(subs && subs->is_object());
        const Value* chats = subs ? subs->find("chats") : nullptr;
        CHECK(chats && chats->is_array() && chats->as_array().size() == 2);
        if (chats && chats->is_array() && chats->as_array().size() == 2) {
            const Value& json_entry = chats->as_array()[0];
            const Value& xml_entry = chats->as_array()[1];
            CHECK_EQ(kOrStr(json_entry, "ext"), "json");
            CHECK_EQ(kOrStr(xml_entry, "ext"), "xml");
            std::string json_data = kOrStr(json_entry, "data");
            // all 5 chats (incl. stamp/empty), pretty-printed
            CHECK(kOrContains(json_data, "\"message\": \"stamp msg\""));
            CHECK(kOrContains(json_data, "\"nickname\": \"Carol\""));
            std::string xml_data = kOrStr(xml_entry, "data");
            CHECK(kOrStartsWith(xml_data, "<?xml version='1.0' encoding='utf-8'?>\n<packet>\n"));
            CHECK(kOrContains(xml_data,
                              "<chat premium=\"1\" user_id=\"111\" name=\"Alice\" "
                              "no=\"1\" vpos=\"1100\" date=\"1685271829\">hello world</chat>"));
            CHECK(kOrContains(xml_data,
                              "<chat premium=\"0\" user_id=\"222\" name=\"Bob\" "
                              "no=\"2\" vpos=\"1150\" date=\"1685271829\">second &amp; more</chat>"));
            CHECK(kOrContains(xml_data, "no=\"3\" vpos=\"360600\""));
            CHECK(!kOrContains(xml_data, "stamp msg"));
        }
    }
    // ---- premium live: login required, then ignored ----
    {
        CHECK_THROWS(kOrExtract("https://www.mellow-fan.com/live/prem1234567", ctx));
        auto lax_ctx = kOrCtx(
            Value::object({{"ignore_no_formats_error", Value(true)}}));
        auto info = kOrExtract("https://www.mellow-fan.com/live/prem1234567", lax_ctx);
        CHECK_EQ(kOrStr(info, "title"), "Premium Live");
        CHECK_EQ(kOrStr(info, "availability"), "premium_only");
        CHECK_NEAR(kOrNum(info, "duration"), 1800, 0.001);
        CHECK_EQ(kOrArrSize(info, "formats"), 2);
        CHECK(info.find("channel_is_verified") &&
              !info.find("channel_is_verified")->as_bool());
    }
    // ---- upcoming / not found ----
    {
        CHECK_THROWS(kOrExtract("https://www.mellow-fan.com/live/soon1234567", ctx));
        auto lax_ctx = kOrCtx(
            Value::object({{"ignore_no_formats_error", Value(true)}}));
        auto info = kOrExtract("https://www.mellow-fan.com/live/soon1234567", lax_ctx);
        CHECK_EQ(kOrStr(info, "id"), "soon1234567");
        CHECK_EQ(kOrStr(info, "live_status"), "is_upcoming");
        CHECK_NEAR(kOrNum(info, "release_timestamp"), 1893521045, 0.001);
        CHECK(info.find("formats") == nullptr);
        CHECK_THROWS(kOrExtract("https://www.mellow-fan.com/live/gone1234567", ctx));
    }
    // ---- DVR (live_from_start) ----
    {
        auto info = kOrExtract("https://www.mellow-fan.com/live/livenow1234", ctx);
        CHECK_EQ(kOrStr(info, "live_status"), "is_live");
        CHECK_EQ(kOrArrSize(info, "formats"), 2);  // media.url only
        auto dvr_ctx = kOrCtx(Value::object({{"live_from_start", Value(true)}}));
        auto dvr = kOrExtract("https://www.mellow-fan.com/live/livenow1234", dvr_ctx);
        // media.url_dvr (2) + subs_trial_media.url_dvr_audio (1)
        CHECK_EQ(kOrArrSize(dvr, "formats"), 3);
        const Value& fmts = *dvr.find("formats");
        CHECK(fmts.as_array()[0].find("is_from_start") &&
              fmts.as_array()[0].find("is_from_start")->as_bool());
        const Value* opts = fmts.as_array()[0].find("downloader_options");
        CHECK(opts && opts->find("ffmpeg_args") &&
              opts->find("ffmpeg_args")->as_array().size() == 2);
        CHECK_EQ(kOrFmtUrl(dvr, 2), "https://cdn.example.com/orec/now-dvr-audio.m3u8");
    }
    // ---- capture ----
    {
        auto info = kOrExtract("https://www.mellow-fan.com/capture/cap12345678", ctx);
        CHECK_EQ(kOrStr(info, "id"), "cap12345678");
        CHECK_EQ(kOrStr(info, "title"), "Cap Title");
        CHECK_NEAR(kOrNum(info, "duration"), 89, 0.001);
        CHECK_NEAR(kOrNum(info, "timestamp"), 1637552071, 0.001);
        CHECK_EQ(kOrStr(info, "channel"), "Channel One");
        CHECK_EQ(kOrStr(info, "channel_id"), "chan1");
        CHECK_EQ(kOrStr(info, "thumbnail"), "https://cdn.example.com/orec/cap.jpg");
        CHECK_EQ(kOrArrSize(info, "formats"), 2);
    }
    // ---- movie ----
    {
        auto info = kOrExtract("https://www.mellow-fan.com/movie/mov12345678", ctx);
        CHECK_EQ(kOrStr(info, "id"), "mov12345678");
        CHECK_EQ(kOrStr(info, "title"), "Movie Title");
        CHECK_EQ(kOrStr(info, "availability"), "public");
        CHECK_NEAR(kOrNum(info, "duration"), 771, 0.001);
        CHECK_EQ(kOrStr(info, "thumbnail"), "https://cdn.example.com/orec/movie.jpg");
        // media url (2) + url_audio (1); subs_trial_media is ignored here
        CHECK_EQ(kOrArrSize(info, "formats"), 3);
        CHECK(info.find("live_status") == nullptr);
    }
    // ---- playlist (API) ----
    {
        auto info = kOrExtract(
            "https://www.mellow-fan.com/user/chan1/playlist/plapi123456", ctx);
        CHECK_EQ(kOrStr(info, "_type"), "playlist");
        CHECK_EQ(kOrStr(info, "id"), "plapi123456");
        CHECK_EQ(kOrStr(info, "title"), "My Playlist");
        CHECK_EQ(kOrArrSize(info, "entries"), 3);
        CHECK_EQ(kOrEntryStr(info, 0, "url"),
                 "https://www.mellow-fan.com/live/liveabc1234");
        CHECK_EQ(kOrEntryStr(info, 0, "ie_key"), "mellowfan");
        CHECK_EQ(kOrEntryStr(info, 1, "url"),
                 "https://www.mellow-fan.com/movie/mov12345678");
        CHECK_EQ(kOrEntryStr(info, 1, "ie_key"), "mellowfan:movie");
        CHECK_EQ(kOrEntryStr(info, 2, "url"),
                 "https://www.mellow-fan.com/capture/cap12345678");
        CHECK_EQ(kOrEntryStr(info, 2, "ie_key"), "mellowfan:capture");
    }
    // ---- playlist (webpage fallback) ----
    {
        auto info = kOrExtract(
            "https://www.mellow-fan.com/user/chan1/playlist/plweb123456", ctx);
        CHECK_EQ(kOrStr(info, "title"), "Web Playlist");
        CHECK_EQ(kOrArrSize(info, "entries"), 3);  // duplicate deduped
        CHECK_EQ(kOrEntryStr(info, 0, "url"),
                 "https://www.mellow-fan.com/live/liveabc1234");
        CHECK_EQ(kOrEntryStr(info, 1, "url"),
                 "https://www.mellow-fan.com/movie/mov12345678");
        CHECK_EQ(kOrEntryStr(info, 2, "url"),
                 "https://www.mellow-fan.com/capture/cap12345678");
    }
    // ---- channel (41 movies -> 2 pages) ----
    {
        auto info = kOrExtract("https://www.mellow-fan.com/user/chan1", ctx);
        CHECK_EQ(kOrStr(info, "_type"), "playlist");
        CHECK_EQ(kOrStr(info, "id"), "chan1");
        CHECK_EQ(kOrStr(info, "title"), "Channel One");
        CHECK_EQ(kOrArrSize(info, "entries"), 3);
        CHECK_EQ(kOrEntryStr(info, 0, "ie_key"), "mellowfan");
        CHECK_EQ(kOrEntryStr(info, 1, "ie_key"), "mellowfan:movie");
        // numeric movie_type 1 is not the string '1' upstream -> movie
        CHECK_EQ(kOrEntryStr(info, 2, "url"),
                 "https://www.mellow-fan.com/movie/mov87654321");
    }
    // ---- channel search ----
    {
        auto info = kOrExtract(
            "https://www.mellow-fan.com/user/chan1/search?search_query=hello%20world",
            ctx);
        CHECK_EQ(kOrStr(info, "title"), "chan1:hello world");
        CHECK_EQ(kOrArrSize(info, "entries"), 2);
        CHECK_EQ(kOrEntryStr(info, 0, "url"),
                 "https://www.mellow-fan.com/user/chan1/search/capture?search_query=hello+world");
        CHECK_EQ(kOrEntryStr(info, 1, "ie_key"), "mellowfan:channel:search");

        auto movies = kOrExtract(
            "https://www.mellow-fan.com/user/chan1/search/movie?search_query=hello",
            ctx);
        CHECK_EQ(kOrStr(movies, "title"), "chan1:hello:movie");
        CHECK_EQ(kOrArrSize(movies, "entries"), 3);
        CHECK_EQ(kOrEntryStr(movies, 0, "ie_key"), "mellowfan");
        CHECK_EQ(kOrEntryStr(movies, 1, "ie_key"), "mellowfan:movie");
        CHECK_EQ(kOrEntryStr(movies, 2, "url"),
                 "https://www.mellow-fan.com/movie/mov87654321");

        auto captures = kOrExtract(
            "https://www.mellow-fan.com/user/chan1/search/capture?search_query=cap",
            ctx);
        CHECK_EQ(kOrStr(captures, "title"), "chan1:cap:capture");
        CHECK_EQ(kOrArrSize(captures, "entries"), 2);
        CHECK_EQ(kOrEntryStr(captures, 0, "url"),
                 "https://www.mellow-fan.com/capture/cap12345678");
        CHECK_EQ(kOrEntryStr(captures, 1, "ie_key"), "mellowfan:capture");

        CHECK_THROWS(kOrExtract("https://www.mellow-fan.com/user/chan1/search", ctx));
    }
}


int main() {
    test_soundcloud();
    test_twitch();
    test_openrec();
    return test_finish("extractors_group30");
}
