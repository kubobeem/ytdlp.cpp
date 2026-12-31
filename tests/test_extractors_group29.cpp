// Tests for src/extractors_group29.cpp (vimeo.py / kick.py / nebula.py).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group29.py; expected values are from its output.
#include "extractor_base.hpp"
#include "extractors_group29.hpp"
#include "utils_url.hpp"

#include <memory>
#include <string>
#include <utility>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G29(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G29";
static const char* kMpd = R"G29(<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>)G29";

// ---- vimeo ----
static const char* kViewer =
    R"G29({"jwt": "eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJleHAiOjk5OTk5OTk5OTl9.fixture-signature", "xsrft": "xsrf-fixture"})G29";
static const char* kVimeoConfig = R"G29({"video": {"id": 123456789, "title": "Vimeo Title", "duration": 62, "owner": {"name": "Owner Name", "url": "https://vimeo.com/ownername"}, "thumbs": {"640": "https://cdn.example.com/vimeo/640.jpg", "1280": "https://cdn.example.com/vimeo/1280.jpg"}, "thumbnail": "https://cdn.example.com/vimeo/thumb.jpg", "thumbnail_url": "https://cdn.example.com/vimeo/thumb2.jpg", "files": {"progressive": [{"url": "https://cdn.example.com/vimeo/prog720.mp4", "quality": "720p", "width": 1280, "height": 720, "fps": 30, "bitrate": 2500}, {"quality": "360p"}], "hls": {"cdns": {"akfire": {"url": "https://cdn.example.com/vimeo/master.m3u8"}}}, "dash": {"cdns": {"fastly": {"url": "https://cdn.example.com/vimeo/master.mpd"}}}}}, "request": {"text_tracks": [{"lang": "en", "url": "/texttrack/en.vtt"}, {"lang": "en", "url": "https://cdn.example.com/vimeo/en2.vtt"}, {"lang": "ja", "url": "/texttrack/ja.vtt"}]}, "embed": {"chapters": [{"title": "Main", "timecode": "30"}, {"title": "Intro", "timecode": 0}, {"title": "Broken"}]}})G29";
static const char* kVimeoConfigLive = R"G29({"video": {"id": 1108792268, "title": "Live Title", "duration": 0, "owner": {"name": "Live Owner", "url": "https://vimeo.com/liveowner"}, "live_event": {"status": "started", "ingest": {"scheduled_start_time": "2025-08-10T10:00:00Z"}, "archive": {"status": "done", "source_url": "https://cdn.example.com/vimeo/archive.mp4"}}, "files": {"progressive": [], "hls": {"cdns": {"akfire": {"url": "https://cdn.example.com/vimeo/live.m3u8"}}}}}, "request": {}})G29";
static const char* kVimeoConfigRented = R"G29({"video": {"id": 555000111, "title": "Trailer Title", "duration": 30, "owner": {"name": "Owner Name", "url": "https://vimeo.com/ownername"}, "vod": {"is_trailer": true, "feature_id": 999888777}, "files": {"progressive": [{"url": "https://cdn.example.com/vimeo/trailer.mp4", "quality": "720p", "width": 1280, "height": 720, "fps": 30, "bitrate": 2500}]}}, "request": {}, "user": {"purchased": true}})G29";
static std::string vimeo_player_page() {
    return std::string("<html><body><script>var config = ") + kVimeoConfig +
           ";</script></body></html>";
}
static const char* kVimeoPlayerPasswordPage =
    R"G29(<html><body><script>var config = {"view": 4};</script></body></html>)G29";
static const char* kVimeoWebPage = R"G29(<html><head><script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "description": "JSON-LD description.", "thumbnailUrl": "https://cdn.example.com/vimeo/ld.jpg", "uploadDate": "2020-01-01T00:00:00Z", "duration": "PT62S", "author": {"name": "LD Author"}}</script><link rel="license" href="https://creativecommons.org/licenses/by/4.0/"></head><body><script>vimeo.clip_page_config = {"player": {"config_url": "https://player.vimeo.com/video/123456789/config"}, "cc_license": "by", "clip": {"uploaded_on": "2023-01-02T03:04:05Z", "description": "<p>Clip <b>desc</b></p>"}};</script><div>UserPlays:1234 UserLikes:56 UserComments:7</div></body></html>)G29";
static const char* kVimeoChannelVideoPage = R"G29(<html><head><meta name="description" content="Meta description."></head><body><div data-config-url="https://player.vimeo.com/video/123456789/config"></div><div class="description">Channel <b>desc</b></div><time datetime="2022-03-04T05:06:07Z"></time><div>UserPlays:99</div></body></html>)G29";
static const char* kVimeoApiPage = R"G29(<html><body>No config here</body></html>)G29";
static const char* kVimeoSeedFailedPage = R"G29(<html><body><script>vimeo.config = {"seed_status": {"state": "failed", "title": "Video unavailable"}};</script></body></html>)G29";
static const char* kVimeoRentedPage = R"G29(<html><body><div>You rented this title.</div><script>vimeo.clip_page_config = {"player": {"config_url": "https://player.vimeo.com/video/555000111/config"}, "clip": {"uploaded_on": "2023-01-02T03:04:05Z", "description": "Trailer desc"}};</script></body></html>)G29";
static const char* kVimeoApiConfig = R"G29({"config_url": "https://player.vimeo.com/video/123456789/config", "description": "API description.", "license": "by-sa", "release_time": "2023-02-03T04:05:06Z", "created_time": "2023-01-02T03:04:05Z", "stats": {"plays": 999}, "metadata": {"connections": {"comments": {"total": 11}, "likes": {"total": 22}}}})G29";
static const char* kVimeoApiFiles = R"G29({"name": "API Title", "description": "API files description.", "license": "by", "duration": 100, "release_time": "2023-02-03T04:05:06Z", "created_time": "2023-01-02T03:04:05Z", "stats": {"plays": 555}, "user": {"name": "API User", "link": "https://vimeo.com/apiuser"}, "live": {"status": "done", "scheduled_start_time": 1675390000}, "pictures": {"sizes": [{"link": "https://cdn.example.com/vimeo/pic640.jpg", "width": 640, "height": 360}, {"link": "not a url", "width": 1, "height": 1}, {"link": "https://cdn.example.com/vimeo/pic1280.jpg", "width": 1280, "height": 720}]}, "play": {"hls": {"link": "https://cdn.example.com/vimeo/api-master.m3u8", "quality": "hls"}, "dash": {"link": "https://cdn.example.com/vimeo/api-master.mpd", "quality": "dash"}, "progressive": [{"link": "https://cdn.example.com/vimeo/api720.mp4", "quality": "720p", "type": "video/mp4", "codec": "H264", "width": 1280, "height": 720, "size": 10485760, "fps": 30, "public_name": "720p"}]}, "files": [{"link": "https://cdn.example.com/vimeo/api720.mp4", "quality": "720p"}, {"link": "https://cdn.example.com/vimeo/api360.mp4", "quality": "360p", "type": "video/mp4", "codec": "h264", "width": 640, "height": 360, "size": 5242880, "fps": 30, "rendition": "360p-rendition"}], "download": [{"link": "https://cdn.example.com/vimeo/api-source.mov", "quality": "source", "type": "video/quicktime", "codec": "prores", "width": 1920, "height": 1080, "size": 104857600, "fps": 24, "public_name": "Original"}], "metadata": {"connections": {"comments": {"total": 3}, "likes": {"total": 4}, "texttracks": {"total": 2}}}})G29";
static const char* kVimeoTexttracks = R"G29({"data": [{"language": "en", "link": "https://cdn.example.com/vimeo/api-en.vtt", "display_language": "English"}, {"language": "ja", "link": "https://cdn.example.com/vimeo/api-ja.vtt", "display_language": "Japanese"}, {"language": "fr", "link": "not a url", "display_language": "French"}]})G29";
static const char* kVimeoListPage1 = R"G29(<html><head><link rel="alternate" type="application/rss+xml" title="Vimeo Tributes" href="https://vimeo.com/channels/tributes/videos/rss"></head><body><div id="clip_111"><a href="/channels/tributes/111" title="First Clip">x</a></div><div id="clip_222"><a href="/channels/tributes/222">y</a></div><a href="/channels/tributes/videos/page:2/" rel="next">Next</a></body></html>)G29";
static const char* kVimeoListPage2 = R"G29(<html><body><div id="clip_333"></div><span id='clip_444'></span></body></html>)G29";
static const char* kVimeoUserPage = R"G29(<html><body><a href="/nkistudio" class="user">AKAMA</a><div id="clip_555"><a href="/555" title="User Clip">x</a></div></body></html>)G29";
static const char* kVimeoGroupPage = R"G29(<html><head><link rel="alternate" title="Vimeo Meetup!" href="x"></head><body><div id="clip_666"><a href="/groups/meetup/666" title="Group Clip">x</a></div></body></html>)G29";
static const char* kVimeoLikesPage = R"G29(<html><head><link rel="alternate" title="Likes Title" href="x"></head><body><div id="clip_777"><a href="/777" title="Liked Clip">x</a></div></body></html>)G29";
static const char* kAlbumAnybody = R"G29({"name": "Staff Favorites", "description": "Album description.", "privacy": {"view": "anybody"}})G29";
static const char* kAlbumVideos = R"G29({"data": [{"link": "https://vimeo.com/111", "uri": "/videos/111"}, {"link": "https://vimeo.com/222", "uri": "/videos/222"}, {"uri": "/videos/333"}]})G29";
static const char* kAlbumPassword = R"G29({"name": "Secret Album", "description": "Secret description.", "privacy": {"view": "password"}})G29";
static const char* kAlbumEmbedVideos = R"G29({"data": [{"link": "https://vimeo.com/505682113", "uri": "/videos/505682113"}, {"link": "https://vimeo.com/xyz"}]})G29";
static const char* kReviewData = R"G29({"clipData": {"configUrl": "https://player.vimeo.com/video/123456789/config", "description": "<p>Review <b>desc</b></p>", "unlistedHash": "abcdef0123"}})G29";
static const char* kVhxPage = R"G29(<html><body><script>window.OTTData = {"config_url": "https://player.vimeo.com/video/123456789/config"};</script></body></html>)G29";
static const char* kProEmbedPage = R"G29(<html><head><meta name="description" content="Pro description."></head><body><iframe src="https://player.vimeo.com/video/68093876?h=abc123" width="640"></iframe></body></html>)G29";
static const char* kProPlainPage = R"G29(<html><body>No embed here</body></html>)G29";
static const char* kProPasswordPage = R"G29(<html><body><form method="post" action=""><input type="hidden" name="token" value="tok123"><input type="password" name="password"></form></body></html>)G29";
static const char* kEventAnybody = R"G29({"title": "Event Title", "stream_description": "Event description.", "schedule": {"start_time": "2025-05-07T10:00:00Z"}, "stream_privacy": {"view": "anybody", "embed": "public"}, "clip_to_play": {"uri": "/videos/1082194134", "live": {"status": "done"}}})G29";
static const char* kEventVideosDone = R"G29({"data": [{"uri": "/videos/1082194134:abcdef0123", "live": {"status": "done"}, "config_url": "https://player.vimeo.com/video/123456789/config"}], "paging": {"next": null}})G29";
static const char* kEventLive = R"G29({"title": "Live Event", "stream_description": "Live event description.", "schedule": {"start_time": "2025-08-10T10:00:00Z"}, "stream_privacy": {"view": "anybody", "embed": "public"}, "clip_to_play": {"uri": "/videos/1108792268", "live": {"status": "streaming"}}})G29";
static const char* kEventVideosLive = R"G29({"data": [{"uri": "/videos/1108792268", "live": {"status": "streaming"}, "config_url": "https://player.vimeo.com/video/1108792268/config"}], "paging": {"next": null}})G29";
static const char* kEventEmbed = R"G29({"title": "Embed Event", "stream_description": "Embed event description.", "schedule": {"start_time": "2025-04-10T10:00:00Z"}, "stream_privacy": {"view": "embed_only", "embed": "public"}, "clip_to_play": {"uri": "/videos/1071439154", "live": {"status": "done"}}})G29";
static const char* kEventEmbedPage = R"G29(<html><body><div data-config-url="https://player.vimeo.com/video/123456789/config"></div></body></html>)G29";
static const char* kEventUpcoming = R"G29({"title": "Upcoming Event", "stream_description": "Upcoming description.", "schedule": {"start_time": "2099-01-01T00:00:00Z"}, "stream_privacy": {"view": "anybody", "embed": "public"}, "clip_to_play": {"uri": "/videos/123", "live": {"status": "unavailable"}}})G29";
static const char* kEventNobody = R"G29({"title": "Private Event", "stream_privacy": {"view": "nobody", "embed": "private"}, "clip_to_play": {}})G29";
static const char* kEventUnlisted = R"G29({"title": "Unlisted Event", "stream_description": "Unlisted description.", "schedule": {"start_time": "2021-01-07T10:00:00Z"}, "stream_privacy": {"view": "unlisted", "embed": "public"}, "clip_to_play": {"uri": "/videos/498149131:544f26a12f", "live": {"status": "done"}}})G29";

// ---- kick ----
static const char* kKickChannelLive = R"G29({"id": 4124791, "followers_count": 123456, "verified": true, "playback_url": "https://cdn.example.com/kick/live.m3u8", "user": {"username": "Coringa", "bio": "<p>Live <b>bio</b></p>"}, "livestream": {"id": 123735729, "session_title": "<b>Live</b> Title", "is_mature": true, "categories": [{"name": "Just Chatting"}, {"name": ""}], "viewer_count": 4242, "start_time": "2025-01-02T03:04:05Z", "created_at": "2025-01-02T03:00:00Z", "tags": ["<i>tag1</i>", "tag2", ""], "thumbnail": {"url": "https://cdn.example.com/kick/live.jpg"}}})G29";
static const char* kKickChannelOffline = R"G29({"id": 999, "user": {"username": "Offline"}, "livestream": null})G29";
static const char* kKickCreator = R"G29({"id": 668, "user": {"username": "xQc"}})G29";
static const char* kKickVideos = R"G29({"data": [{"id": "01a0251f-ef48-702d-9289-d66922da0e84", "title": "<b>VOD</b> Title", "status": "public", "is_mature": true, "category": {"name": "Just Chatting"}, "duration": 42250, "is_live": false, "tags": ["vod-tag"], "thumbnail": {"srcSet": "https://cdn.example.com/kick/720.jpg 1280w, https://cdn.example.com/kick/360.jpg 640w"}, "start_time": "2026-08-21T10:00:00Z", "viewer_count": 98765, "channel": {"username": "xQc", "slug": "xqc"}}, {"id": "01a0251f-ef48-702d-9289-d66922da0e85", "title": "Second VOD", "status": "sub_only", "is_mature": false, "duration": 100, "start_time": "2026-08-22T10:00:00Z", "viewer_count": 111, "channel": {"username": "xQc", "slug": "xqc"}}]})G29";
static const char* kKickPlayback = R"G29({"video_session": {"creator_id": "668"}, "playback_url": {"vod": "https://cdn.example.com/kick/vod.m3u8"}})G29";
static const char* kKickPlaybackSub = R"G29({"video_session": {"creator_id": "668"}, "playback_url": {"vod": null}})G29";
static const char* kKickPlaybackError = R"G29({"data": {"type": "error", "details": "Video not found"}})G29";
static const char* kKickClip = R"G29({"clip": {"title": "<b>Clip</b> Title", "is_mature": true, "category": {"name": "VALORANT"}, "duration": 35, "likes_count": 123, "views_count": 4567, "thumbnail_url": "https://cdn.example.com/kick/clip.jpg", "created_at": "2023-04-26T10:00:00Z", "playback_url": "https://cdn.example.com/kick/clip.m3u8", "channel": {"username": "Mxddy", "slug": "mxddy", "id": 133789}}})G29";
static const char* kKickClipMp4 = R"G29({"clip": {"title": "MP4 Clip", "duration": 10, "clip_url": "https://cdn.example.com/kick/clip.mp4", "channel": {"username": "Destiny", "slug": "destiny", "id": 1772249}}})G29";
static const char* kKickClipError = R"G29({"message": "<b>Clip</b> not found"})G29";
static const char* kKickClipsPage1 = R"G29({"data": {"clips": [{"id": "clip_AAA111", "title": "First Clip", "duration": 20, "likes": 5, "views": 100, "created_at": "2024-01-01T00:00:00Z", "channel": {"username": "xQc", "slug": "xqc", "id": 668}}, {"id": "clip_BBB222", "title": "Second Clip", "duration": 30, "channel": {"username": "xQc", "slug": "xqc", "id": 668}}], "cursor": "cursor-fixture"}})G29";
static const char* kKickClipsPage2 = R"G29({"data": {"clips": [{"id": "clip_CCC333", "title": "Third Clip", "duration": 40, "channel": {"username": "xQc", "slug": "xqc", "id": 668}}], "cursor": null}})G29";

// ---- nebula ----
static const char* kNebulaToken = R"G29({"token": "fixture-token"})G29";
static const char* kNebulaEpisode = R"G29({"id": "video:84ed544d-4afd-4723-8cd5-2b95261f0abf", "slug": "that-time-disney-remade-beauty-and-the-beast", "title": "That Time Disney Remade Beauty and the Beast", "description": "Episode description.", "published_at": "2018-07-31T00:00:00Z", "duration": 2212, "channel_slug": "lindsayellis", "channel_title": "Lindsay Ellis", "images": {"thumbnail": {"src": "https://cdn.example.com/nebula/thumb.jpg"}}, "order": 3, "zype_id": "5c271b40b13fd613090034fd", "share_url": "https://nebula.tv/videos/that-time-disney-remade-beauty-and-the-beast"})G29";
static const char* kNebulaLesson = R"G29({"type": "lesson", "id": "video:d7432cdc-c608-474d-942c-f74345daed7b", "slug": "14", "title": "Photos, Sculpture, and Video", "description": "Lesson description.", "published_at": "2021-01-01T00:00:00Z", "duration": 646, "class_slug": "copyright-for-fun-and-profit", "channel_title": "Copyright for Fun and Profit", "images": {"thumbnail": {"src": "https://cdn.example.com/nebula/lesson.jpg"}}, "order": 14})G29";
static const char* kNebulaPodcast = R"G29({"type": "podcast_episode", "id": "018f65f0-0033-4021-8f87-2d132beb19aa", "episode_url": "https://cdn.example.com/nebula/episode.mp3", "title": "Podcast Episode", "description": "Podcast description.", "published_at": "2020-09-02T00:00:00Z", "duration": 1546, "channel_id": "extremitiespodcast", "channel_title": "Extremities", "assets": {"regular": "https://cdn.example.com/nebula/podcast.jpg"}})G29";
static const char* kNebulaPodcastArt19 = R"G29({"type": "podcast_episode", "id": "018f65f0-0033-4021-8f87-2d132beb19aa", "episode_url": "https://art19.com/shows/extremities/episodes/018f65f0-0033-4021-8f87-2d132beb19aa", "title": "Podcast Episode", "description": "Podcast description.", "published_at": "2020-09-02T00:00:00Z", "duration": 1546, "channel_id": "extremitiespodcast", "channel_title": "Extremities", "assets": {"regular": "https://cdn.example.com/nebula/podcast.jpg"}})G29";
static const char* kNebulaPodcastPremium = R"G29({"type": "podcast_episode", "id": "018f65f0-0033-4021-8f87-2d132beb19aa", "episode_url": null, "premium": true, "title": "Podcast Episode", "description": "Podcast description.", "published_at": "2020-09-02T00:00:00Z", "duration": 1546, "channel_id": "extremitiespodcast", "channel_title": "Extremities", "assets": {"regular": "https://cdn.example.com/nebula/podcast.jpg"}})G29";
static const char* kNebulaUnexpected = R"G29({"type": "mystery", "id": "x"})G29";
static const char* kNebulaEpisode2 = R"G29({"id": "video:b96c5714-9e2b-4ec3-b3f1-20f6e89cc553", "slug": "money-episode-1-the-draw", "title": "Episode 1: The Draw", "description": "Money description.", "published_at": "2020-03-23T00:00:00Z", "duration": 825, "channel_slug": "tom-scott-presents-money", "channel_title": "Tom Scott Presents: Money", "images": {"thumbnail": {"src": "https://cdn.example.com/nebula/money.jpg"}}})G29";
static std::string nebula_subs_page1() {
    return std::string(R"G29({"results": [)G29") + kNebulaEpisode +
           R"G29(], "next": "https://content.api.nebula.app/video_episodes/?page=2"})G29";
}
static std::string nebula_subs_page2() {
    return std::string(R"G29({"results": [)G29") + kNebulaEpisode2 + R"G29(], "next": null})G29";
}
static const char* kNebulaChannel = R"G29({"id": "channel-uuid-1", "type": "channel", "title": "Lindsay Ellis", "description": "Channel description."})G29";
static std::string nebula_channel_episodes() {
    return std::string(R"G29({"results": [)G29") + kNebulaEpisode + ", " + kNebulaEpisode2 +
           R"G29(], "next": null})G29";
}
static const char* kNebulaClassChannel = R"G29({"id": "class-uuid-1", "type": "class", "title": "Copyright for Fun and Profit", "description": "Class description.", "lessons": [{"type": "lesson", "id": "video:d7432cdc-c608-474d-942c-f74345daed7b", "slug": "14", "title": "Photos, Sculpture, and Video", "description": "Lesson description.", "published_at": "2021-01-01T00:00:00Z", "duration": 646, "class_slug": "copyright-for-fun-and-profit", "channel_title": "Copyright for Fun and Profit", "images": {"thumbnail": {"src": "https://cdn.example.com/nebula/lesson.jpg"}}, "order": 14, "share_url": "https://nebula.tv/copyright-for-fun-and-profit/14"}]})G29";
static const char* kNebulaPodcastChannel = R"G29({"id": "podcast-uuid-1", "type": "podcast_channel", "title": "Extremities", "description": "Podcast channel description."})G29";
static const char* kNebulaPodcastEpisodes = R"G29({"results": [{"share_url": "https://nebula.tv/extremitiespodcast/pyramiden"}, {"share_url": null}, {"share_url": "https://nebula.tv/extremitiespodcast/second"}], "next": null})G29";
static std::string nebula_season() {
    return std::string(
               R"G29({"title": "Tag: All Stars", "description": "Season description.", "episodes": [{"video": )G29") +
           kNebulaEpisode +
           R"G29(}, {"video": {"id": null}}, {"other": 1}], "extras": [{"items": [{"id": "video:b96c5714-9e2b-4ec3-b3f1-20f6e89cc553", "slug": "money-episode-1-the-draw", "title": "Episode 1: The Draw", "description": "Money description.", "published_at": "2020-03-23T00:00:00Z", "duration": 825, "channel_slug": "tom-scott-presents-money", "channel_title": "Tom Scott Presents: Money", "images": {"thumbnail": {"src": "https://cdn.example.com/nebula/money.jpg"}}, "share_url": null, "app_path": "/videos/money-episode-1-the-draw"}]}], "trailers": [{"id": "video:trailer-uuid", "slug": "season-trailer", "title": "Trailer", "channel_slug": "jetlag", "channel_title": "Jet Lag"}]})G29";
}

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}

static ExtractContext ctx_for(const Value& params = Value::object({})) {
    auto review_locked_calls = std::make_shared<int>(0);
    WebpageFetcher fetch = [review_locked_calls](const FetchRequest& req)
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
        auto resp = [&url](const std::string& text) {
            return std::optional<FetchResult>(FetchResult{text, url});
        };
        // ---- vimeo ----
        if (starts_with(url, "https://vimeo.com/_next/viewer")) return resp(kViewer);
        if (starts_with(url, "https://player.vimeo.com/video/123456789/config"))
            return resp(kVimeoConfig);
        if (starts_with(url, "https://player.vimeo.com/video/1108792268/config"))
            return resp(kVimeoConfigLive);
        if (starts_with(url, "https://player.vimeo.com/video/555000111/config"))
            return resp(kVimeoConfigRented);
        if (starts_with(url, "https://cdn.example.com/vimeo/master.m3u8"))
            return resp(kM3u8Master);
        if (starts_with(url, "https://cdn.example.com/vimeo/live.m3u8"))
            return resp(kM3u8Master);
        if (starts_with(url, "https://cdn.example.com/vimeo/api-master.m3u8"))
            return resp(kM3u8Master);
        if (starts_with(url, "https://cdn.example.com/vimeo/master.mpd")) return resp(kMpd);
        if (starts_with(url, "https://cdn.example.com/vimeo/api-master.mpd")) return resp(kMpd);
        if (starts_with(url, "https://api.vimeo.com/videos/123456789:abcdef0123"))
            return resp(kVimeoApiConfig);
        if (starts_with(url, "https://api.vimeo.com/videos/987654321/texttracks"))
            return resp(kVimeoTexttracks);
        if (starts_with(url, "https://api.vimeo.com/videos/987654321"))
            return resp(kVimeoApiFiles);
        if (url == "https://player.vimeo.com/video/123456789")
            return resp(vimeo_player_page());
        if (url == "https://player.vimeo.com/video/68375962")
            return resp(kVimeoPlayerPasswordPage);
        if (url == "https://player.vimeo.com/video/68375962/check-password")
            return resp(kVimeoConfig);
        if (url == "https://player.vimeo.com/video/68375963")
            return resp(kVimeoPlayerPasswordPage);
        if (url == "https://player.vimeo.com/video/68375963/check-password")
            return resp("false");
        if (url == "https://vimeo.com/123456789" || url == "https://vimeo.com/ondemand/20704" ||
            url == "https://vimeo.com/user1234567/my-video" ||
            url == "https://vimeo.com/album/2632481/123456789")
            return resp(kVimeoWebPage);
        if (url == "https://vimeo.com/channels/keypeele/123456789")
            return resp(kVimeoChannelVideoPage);
        if (url == "https://vimeo.com/987654321") return resp(kVimeoApiPage);
        if (url == "https://vimeo.com/111222333") return resp(kVimeoSeedFailedPage);
        if (url == "https://vimeo.com/555000111") return resp(kVimeoRentedPage);
        if (starts_with(url, "https://vimeo.com/channels/tributes/videos/page:1/"))
            return resp(kVimeoListPage1);
        if (starts_with(url, "https://vimeo.com/channels/tributes/videos/page:2/"))
            return resp(kVimeoListPage2);
        if (starts_with(url, "https://vimeo.com/nkistudio/videos/page:1/"))
            return resp(kVimeoUserPage);
        if (starts_with(url, "https://vimeo.com/groups/meetup/videos/page:1/"))
            return resp(kVimeoGroupPage);
        if (starts_with(url, "https://vimeo.com/user755559/likes/page:1/"))
            return resp(kVimeoLikesPage);
        if (starts_with(url, "https://vimeo.com/showcase/BethelTally/auth"))
            return resp(R"G29({"metadata": {"id": 11547429}})G29");
        if (starts_with(url, "https://vimeo.com/showcase/3253534/auth"))
            return resp(R"G29({"hashed_pass": "hashed-fixture"})G29");
        if (starts_with(url, "https://api.vimeo.com/albums/2632481/videos"))
            return resp(kAlbumVideos);
        if (starts_with(url, "https://api.vimeo.com/albums/2632481"))
            return resp(kAlbumAnybody);
        if (starts_with(url, "https://api.vimeo.com/albums/3253534/videos"))
            return resp(R"G29({"data": [{"link": "https://vimeo.com/111", "uri": "/videos/111"}]})G29");
        if (starts_with(url, "https://api.vimeo.com/albums/3253534"))
            return resp(kAlbumPassword);
        if (starts_with(url, "https://api.vimeo.com/albums/10677689/videos"))
            return resp(kAlbumEmbedVideos);
        if (starts_with(url, "https://api.vimeo.com/albums/10677689"))
            return resp(kAlbumAnybody);
        if (starts_with(url, "https://api.vimeo.com/albums/11547429/videos"))
            return resp(R"G29({"data": [{"link": "https://vimeo.com/888", "uri": "/videos/888"}]})G29");
        if (starts_with(url, "https://api.vimeo.com/albums/11547429"))
            return resp(R"G29({"name": "BethelTally Homegoing Services", "description": "Church description.", "privacy": {"view": "anybody"}})G29");
        if (starts_with(url, "https://vimeo.com/user170863801/review/data/996447483/"))
            return resp(kReviewData);
        if (starts_with(url, "https://vimeo.com/user37284429/review/data/138823582/")) {
            ++*review_locked_calls;
            if (*review_locked_calls == 1) return resp(R"G29({"isLocked": true})G29");
            return resp(kReviewData);
        }
        if (url == "https://vimeo.com/138823582/password") return resp("");
        if (starts_with(url, "https://embed.vhx.tv/videos/2251259")) return resp(kVhxPage);
        if (starts_with(url, "http://vimeopro.com/openstreetmapus/"))
            return resp(kProEmbedPage);
        if (starts_with(url, "https://vimeopro.com/plainuser/")) return resp(kProPlainPage);
        if (starts_with(url, "https://vimeopro.com/cadfem/"))
            return resp(req.data ? kProEmbedPage : kProPasswordPage);
        if (starts_with(url, "https://vimeopro.com/noembed/")) return resp(kProPlainPage);
        if (starts_with(url, "https://api.vimeo.com/live_events/5116195/videos"))
            return resp(kEventVideosDone);
        if (starts_with(url, "https://api.vimeo.com/live_events/5116195"))
            return resp(kEventAnybody);
        if (starts_with(url, "https://api.vimeo.com/live_events/4768062/videos"))
            return resp(kEventVideosLive);
        if (starts_with(url, "https://api.vimeo.com/live_events/4768062"))
            return resp(kEventLive);
        if (starts_with(url, "https://api.vimeo.com/live_events/5034253"))
            return resp(kEventEmbed);
        if (starts_with(url, "https://vimeo.com/event/5034253/embed"))
            return resp(kEventEmbedPage);
        if (starts_with(url, "https://api.vimeo.com/live_events/5120811"))
            return resp(kEventUpcoming);
        if (starts_with(url, "https://api.vimeo.com/live_events/9999999"))
            return resp(kEventNobody);
        if (starts_with(url, "https://api.vimeo.com/live_events/595460"))
            return resp(kEventUnlisted);
        // ---- kick ----
        if (starts_with(url, "https://kick.com/api/v2/channels/coringa"))
            return resp(kKickChannelLive);
        if (starts_with(url, "https://kick.com/api/v2/channels/offlinechan"))
            return resp(kKickChannelOffline);
        if (starts_with(url, "https://kick.com/api/v2/channels/xqc"))
            return resp(kKickCreator);
        if (starts_with(url, "https://cdn.example.com/kick/live.m3u8"))
            return resp(kM3u8Master);
        if (starts_with(url, "https://cdn.example.com/kick/vod.m3u8"))
            return resp(kM3u8Master);
        if (starts_with(url, "https://cdn.example.com/kick/clip.m3u8"))
            return resp(kM3u8Master);
        if (starts_with(url, "https://web.kick.com/api/v1/stream/"
                             "01a0251f-ef48-702d-9289-d66922da0e84/playback"))
            return resp(kKickPlayback);
        if (starts_with(url, "https://web.kick.com/api/v1/stream/"
                             "01a0251f-ef48-702d-9289-d66922da0e85/playback"))
            return resp(kKickPlaybackSub);
        if (starts_with(url, "https://web.kick.com/api/v1/stream/"))
            return resp(kKickPlaybackError);
        if (starts_with(url, "https://web.kick.com/api/v1/channels/668/videos"))
            return resp(kKickVideos);
        if (starts_with(url, "https://web.kick.com/api/v1/channels/668/me"))
            return resp(R"G29({"data": {}})G29");
        if (starts_with(url, "https://web.kick.com/api/v1/channels/668/clips")) {
            if (contains(url, "cursor=cursor-fixture")) return resp(kKickClipsPage2);
            return resp(kKickClipsPage1);
        }
        if (starts_with(url, "https://kick.com/api/v2/clips/clip_01GYXVB5Y8PWAPWCWMSBCFB05X"))
            return resp(kKickClip);
        if (starts_with(url, "https://kick.com/api/v2/clips/clip_MP4CASE"))
            return resp(kKickClipMp4);
        if (starts_with(url, "https://kick.com/api/v2/clips/clip_MISSING"))
            return resp(kKickClipError);
        // ---- nebula ----
        if (starts_with(url, "https://users.api.nebula.app/api/v1/authorization/"))
            return resp(kNebulaToken);
        if (starts_with(url, "https://content.api.nebula.app/videos/video:"
                             "84ed544d-4afd-4723-8cd5-2b95261f0abf/manifest.m3u8"))
            return resp(kM3u8Master);
        if (starts_with(url, "https://content.api.nebula.app/videos/video:"
                             "d7432cdc-c608-474d-942c-f74345daed7b/manifest.m3u8"))
            return resp(kM3u8Master);
        if (starts_with(url, "https://content.api.nebula.app/content/videos/"
                             "that-time-disney-remade-beauty-and-the-beast"))
            return resp(kNebulaEpisode);
        if (starts_with(url, "https://content.api.nebula.app/content/"
                             "copyright-for-fun-and-profit/14/"))
            return resp(kNebulaLesson);
        if (starts_with(url, "https://content.api.nebula.app/content/"
                             "extremitiespodcast/pyramiden/"))
            return resp(kNebulaPodcast);
        if (starts_with(url, "https://content.api.nebula.app/content/"
                             "extremitiespodcast/art19-episode/"))
            return resp(kNebulaPodcastArt19);
        if (starts_with(url, "https://content.api.nebula.app/content/"
                             "extremitiespodcast/premium-episode/"))
            return resp(kNebulaPodcastPremium);
        if (starts_with(url, "https://content.api.nebula.app/content/mystery/episode/"))
            return resp(kNebulaUnexpected);
        if (starts_with(url, "https://content.api.nebula.app/video_episodes/?page=2"))
            return resp(nebula_subs_page2());
        if (starts_with(url, "https://content.api.nebula.app/video_episodes/"))
            return resp(nebula_subs_page1());
        if (starts_with(url, "https://content.api.nebula.app/content/lindsayellis/"))
            return resp(kNebulaChannel);
        if (starts_with(url, "https://content.api.nebula.app/video_channels/channel-uuid-1/"))
            return resp(nebula_channel_episodes());
        if (starts_with(url, "https://content.api.nebula.app/content/"
                             "copyright-for-fun-and-profit/"))
            return resp(kNebulaClassChannel);
        if (starts_with(url, "https://content.api.nebula.app/content/extremitiespodcast/"))
            return resp(kNebulaPodcastChannel);
        if (starts_with(url, "https://content.api.nebula.app/podcast_channels/podcast-uuid-1/"))
            return resp(kNebulaPodcastEpisodes);
        if (starts_with(url, "https://content.api.nebula.app/content/jetlag/season/15"))
            return resp(nebula_season());
        return std::nullopt;
    };
    return make_context(fetch, params);
}

static const Value* getf(const Value& v, const char* key) { return v.find(key); }
static std::string strf(const Value& v, const char* key) {
    const Value* f = v.find(key);
    return (f && f->is_string()) ? f->as_string() : std::string("\x01");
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
static std::string dispatch_key(const std::string& url) {
    InfoExtractor* ie = find_extractor(url);
    return ie ? ie->ie_key() : std::string("\x01");
}

int main() {
    auto ctx = ctx_for();

    // ---- registration / dispatch ----
    {
        std::vector<std::shared_ptr<InfoExtractor>> group;
        register_group29_extractors(group);
        CHECK_EQ(group.size(), 22u);
        CHECK_EQ(dispatch_key("https://vimeo.com/123456789"), "Vimeo");
        CHECK_EQ(dispatch_key("https://vimeo.com/ondemand/20704"), "VimeoOndemand");
        CHECK_EQ(dispatch_key("https://vimeo.com/channels/tributes"), "VimeoChannel");
        CHECK_EQ(dispatch_key("https://vimeo.com/nkistudio/videos"), "VimeoUser");
        CHECK_EQ(dispatch_key("https://vimeo.com/album/2632481"), "VimeoAlbum");
        CHECK_EQ(dispatch_key("https://vimeo.com/groups/meetup"), "VimeoGroups");
        CHECK_EQ(dispatch_key("https://vimeo.com/9lives"), "VimeoUser");
        CHECK_EQ(dispatch_key("https://vimeo.com/groups/meetup/videos"),
                 "VimeoGroups");
        CHECK_EQ(dispatch_key("https://vimeo.com/groups/meetup/foo"),
                 "VimeoGroups");
        CHECK_EQ(dispatch_key(
                     "https://vimeo.com/groups/meetup/videos/123456"),
                 "Vimeo");
        CHECK_EQ(dispatch_key("https://vimeo.com/user1/review/123/abcdef0123"),
                 "VimeoReview");
        CHECK_EQ(dispatch_key("https://vimeo.com/watchlater"), "VimeoWatchLater");
        CHECK_EQ(dispatch_key(":vimeowatchlater"), "VimeoWatchLater");
        CHECK_EQ(dispatch_key("https://vimeo.com/user755559/likes/"), "VimeoLikes");
        CHECK_EQ(dispatch_key("https://embed.vhx.tv/videos/2251259"), "VHXEmbed");
        CHECK_EQ(dispatch_key("https://vimeopro.com/user/slug"), "VimeoPro");
        CHECK_EQ(dispatch_key("https://vimeo.com/event/5116195"), "VimeoEvent");
        CHECK_EQ(dispatch_key("https://kick.com/coringa"), "Kick");
        CHECK_EQ(dispatch_key(
                     "https://kick.com/xqc/videos/01a0251f-ef48-702d-9289-d66922da0e84"),
                 "KickVOD");
        CHECK_EQ(dispatch_key("https://kick.com/mxddy?clip=clip_ABC123"), "KickClip");
        CHECK_EQ(dispatch_key("https://kick.com/xqc/videos"), "KickVideos");
        CHECK_EQ(dispatch_key("https://kick.com/xqc/clips"), "KickClips");
        CHECK_EQ(dispatch_key("https://nebula.tv/videos/some-slug"), "Nebula");
        CHECK_EQ(dispatch_key("https://nebula.tv/some-class/14"), "NebulaClass");
        CHECK_EQ(dispatch_key("https://nebula.tv/myshows"), "NebulaSubscriptions");
        CHECK_EQ(dispatch_key("https://nebula.tv/lindsayellis"), "NebulaChannel");
        CHECK_EQ(dispatch_key("https://nebula.tv/jetlag/season/15"), "NebulaSeason");
    }

    // ---- vimeo player / config ----
    {
        auto info = extract_url("https://player.vimeo.com/video/123456789", ctx);
        CHECK_EQ(strf(info, "id"), "123456789");
        CHECK_EQ(strf(info, "title"), "Vimeo Title");
        CHECK_EQ(strf(info, "uploader"), "Owner Name");
        CHECK_EQ(strf(info, "uploader_id"), "ownername");
        CHECK_EQ(strf(info, "uploader_url"), "https://vimeo.com/ownername");
        CHECK_NEAR(numf(info, "duration"), 62, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 5u);
        CHECK_EQ(fmt_id(info, 0), "http-720p");
        CHECK_EQ(fmt_url(info, 0), "https://cdn.example.com/vimeo/prog720.mp4");
        CHECK_NEAR(fmt_num(info, 0, "source_preference"), 10, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "tbr"), 2500, 0.001);
        CHECK_EQ(fmt_id(info, 1), "hls-akfire-800");
        CHECK_EQ(fmt_id(info, 2), "hls-akfire-2500");
        CHECK_EQ(fmt_id(info, 3), "dash-fastly-v720");
        CHECK_EQ(fmt_id(info, 4), "dash-fastly-v360");
        CHECK_EQ(arr_size(info, "thumbnails"), 4u);
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/vimeo/640.jpg");
        CHECK_NEAR(thumb_num(info, 0, "width"), 640, 0.001);
        CHECK_EQ(thumb_url(info, 3), "https://cdn.example.com/vimeo/thumb2.jpg");
        CHECK_EQ(arr_size(info, "chapters"), 2u);
        CHECK_EQ(chapter_str(info, 0, "title"), "Intro");
        CHECK_NEAR(chapter_num(info, 0, "start_time"), 0, 0.001);
        CHECK_EQ(chapter_str(info, 1, "title"), "Main");
        CHECK_NEAR(chapter_num(info, 1, "start_time"), 30, 0.001);
        CHECK_EQ(subs_url(info, "en", 0), "https://player.vimeo.com/texttrack/en.vtt");
        CHECK_EQ(subs_url(info, "en", 1), "https://cdn.example.com/vimeo/en2.vtt");
        CHECK_EQ(subs_url(info, "ja", 0), "https://player.vimeo.com/texttrack/ja.vtt");
        CHECK_EQ(arr_size(info, "_format_sort_fields"), 5u);
        CHECK_EQ(arr_str(info, "_format_sort_fields", 0), "quality");
    }
    {
        auto pw_ctx = ctx_for(Value::object({{"videopassword", Value("secret")}}));
        auto info = extract_url("https://player.vimeo.com/video/68375962", pw_ctx);
        CHECK_EQ(strf(info, "id"), "123456789");
        CHECK_EQ(strf(info, "title"), "Vimeo Title");
        CHECK_THROWS(extract_url("https://player.vimeo.com/video/68375963", pw_ctx));
    }
    // ---- vimeo web page ----
    {
        auto info = extract_url("https://vimeo.com/123456789", ctx);
        CHECK_EQ(strf(info, "id"), "123456789");
        CHECK_EQ(strf(info, "title"), "Vimeo Title");
        CHECK_EQ(strf(info, "description"), "Clip desc");
        CHECK_EQ(strf(info, "license"), "by");
        CHECK_EQ(strf(info, "webpage_url"), "https://vimeo.com/123456789");
        CHECK_NEAR(numf(info, "timestamp"), 1672628645, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 1234, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 56, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 7, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 5u);
    }
    {
        auto info = extract_url("https://vimeo.com/user1234567/my-video", ctx);
        CHECK_EQ(strf(info, "id"), "123456789");
        CHECK_EQ(strf(info, "webpage_url"), "https://vimeo.com/user1234567/my-video");
    }
    {
        auto info = extract_url("https://vimeo.com/channels/keypeele/123456789", ctx);
        CHECK_EQ(strf(info, "channel_id"), "keypeele");
        CHECK_EQ(strf(info, "channel_url"), "https://vimeo.com/channels/keypeele");
        CHECK_EQ(strf(info, "description"), "Channel desc");
        CHECK_NEAR(numf(info, "timestamp"), 1646370367, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 99, 0.001);
    }
    {
        auto info = extract_url("https://vimeo.com/album/2632481/123456789", ctx);
        CHECK_EQ(strf(info, "id"), "123456789");
        CHECK_EQ(strf(info, "title"), "Vimeo Title");
    }
    {
        auto info = extract_url("https://vimeo.com/123456789/abcdef0123", ctx);
        CHECK_EQ(strf(info, "id"), "123456789");
        CHECK_EQ(strf(info, "description"), "API description.");
        CHECK_EQ(strf(info, "license"), "by-sa");
        CHECK_NEAR(numf(info, "timestamp"), 1672628645, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1675397106, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 999, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 11, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 22, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 5u);
    }
    {
        auto sub_ctx = ctx_for(Value::object({{"writesubtitles", Value(true)}}));
        auto info = extract_url("https://vimeo.com/987654321", sub_ctx);
        CHECK_EQ(strf(info, "id"), "987654321");
        CHECK_EQ(strf(info, "title"), "API Title");
        CHECK_EQ(strf(info, "uploader"), "API User");
        CHECK_EQ(strf(info, "uploader_id"), "apiuser");
        CHECK_EQ(strf(info, "live_status"), "was_live");
        CHECK_NEAR(numf(info, "duration"), 100, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 555, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 7u);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_id(info, 1), "hls-2500");
        CHECK_EQ(fmt_id(info, 2), "dash-v720-2500");
        CHECK_EQ(fmt_id(info, 3), "dash-v360-800");
        CHECK_EQ(fmt_id(info, 4), "http-720p-720p");
        CHECK_NEAR(fmt_num(info, 4, "tbr"), 819.2, 0.001);
        CHECK_EQ(fmt_id(info, 5), "http-360p-rendition-360p");
        CHECK_EQ(fmt_id(info, 6), "http-Original-source");
        CHECK_EQ(strf(info.find("formats")->as_array()[6], "ext"), "mov");
        CHECK_EQ(strf(info.find("formats")->as_array()[6], "vcodec"), "prores");
        CHECK_EQ(arr_size(info, "thumbnails"), 2u);
        CHECK_EQ(subs_url(info, "en"), "https://cdn.example.com/vimeo/api-en.vtt");
        CHECK_EQ(subs_str(info, "en", 0, "name"), "English");
        CHECK_EQ(subs_url(info, "ja"), "https://cdn.example.com/vimeo/api-ja.vtt");
    }
    {
        CHECK_THROWS(extract_url("https://vimeo.com/111222333", ctx));
        auto info = extract_url("https://vimeo.com/555000111", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "ie_key"), "Vimeo");
        CHECK_EQ(strf(info, "url"),
                 "https://player.vimeo.com/player/999888777"
                 "#__youtubedl_smuggle=%7B%22force_feature_id%22%3A+true%7D");
        auto ondemand = extract_url("https://vimeo.com/ondemand/20704", ctx);
        CHECK_EQ(strf(ondemand, "id"), "123456789");
        CHECK_EQ(strf(ondemand, "title"), "Vimeo Title");
    }
    // ---- vimeo lists ----
    {
        auto info = extract_url("https://vimeo.com/channels/tributes", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "tributes");
        CHECK_EQ(strf(info, "title"), "Vimeo Tributes");
        CHECK_EQ(arr_size(info, "entries"), 4u);
        CHECK_EQ(entry_str(info, 0, "id"), "111");
        CHECK_EQ(entry_str(info, 0, "title"), "First Clip");
        CHECK_EQ(entry_str(info, 0, "url"), "https://vimeo.com/channels/tributes/111");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "Vimeo");
        CHECK_EQ(entry_str(info, 1, "title"), "");
        CHECK_EQ(entry_str(info, 2, "url"), "https://vimeo.com/333");
        CHECK_EQ(entry_str(info, 3, "id"), "444");
    }
    {
        auto info = extract_url("https://vimeo.com/nkistudio/videos", ctx);
        CHECK_EQ(strf(info, "id"), "nkistudio");
        CHECK_EQ(strf(info, "title"), "AKAMA");
        CHECK_EQ(arr_size(info, "entries"), 1u);
        CHECK_EQ(entry_str(info, 0, "url"), "https://vimeo.com/555");
        auto group = extract_url("https://vimeo.com/groups/meetup", ctx);
        CHECK_EQ(strf(group, "title"), "Vimeo Meetup!");
        CHECK_EQ(entry_str(group, 0, "url"), "https://vimeo.com/groups/meetup/666");
        auto likes = extract_url("https://vimeo.com/user755559/likes/", ctx);
        CHECK_EQ(strf(likes, "id"), "user755559");
        CHECK_EQ(strf(likes, "title"), "Likes Title");
        CHECK_EQ(entry_str(likes, 0, "id"), "777");
        CHECK_THROWS(extract_url("https://vimeo.com/watchlater", ctx));
    }
    // ---- vimeo album / review / vhx / pro ----
    {
        auto info = extract_url("https://vimeo.com/album/2632481", ctx);
        CHECK_EQ(strf(info, "id"), "2632481");
        CHECK_EQ(strf(info, "title"), "Staff Favorites");
        CHECK_EQ(strf(info, "description"), "Album description.");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(entry_str(info, 0, "url"), "https://vimeo.com/111");
        auto pw_ctx = ctx_for(Value::object({{"videopassword", Value("secret")}}));
        auto secret = extract_url("https://vimeo.com/album/3253534", pw_ctx);
        CHECK_EQ(strf(secret, "title"), "Secret Album");
        CHECK_EQ(arr_size(secret, "entries"), 1u);
        CHECK_THROWS(extract_url("https://vimeo.com/album/3253534", ctx));
        auto embed_ctx = ctx_for(Value::object({{"http_headers", Value::object({
            {"Referer", Value("https://example.com/page")}})}}));
        auto embed = extract_url("https://vimeo.com/showcase/10677689/embed", embed_ctx);
        CHECK_EQ(arr_size(embed, "entries"), 1u);
        CHECK_EQ(entry_str(embed, 0, "url"),
                 "https://player.vimeo.com/video/505682113"
                 "#__youtubedl_smuggle=%7B%22referer%22%3A+%22https%3A%2F%2Fexample.com%2Fpage%22%7D");
        auto slug = extract_url("https://vimeo.com/showcase/BethelTally", ctx);
        CHECK_EQ(strf(slug, "id"), "11547429");
        CHECK_EQ(strf(slug, "title"), "BethelTally Homegoing Services");
        CHECK_EQ(entry_str(slug, 0, "id"), "888");
    }
    {
        auto info = extract_url(
            "https://vimeo.com/user170863801/review/996447483/a316d6ed8d", ctx);
        CHECK_EQ(strf(info, "id"), "123456789");
        CHECK_EQ(strf(info, "description"), "Review desc");
        auto pw_ctx = ctx_for(Value::object({{"videopassword", Value("secret")}}));
        auto locked = extract_url(
            "https://vimeo.com/user37284429/review/138823582/c4d865efde", pw_ctx);
        CHECK_EQ(strf(locked, "title"), "Vimeo Title");
        auto vhx = extract_url("https://embed.vhx.tv/videos/2251259", ctx);
        CHECK_EQ(strf(vhx, "id"), "2251259");
        CHECK_EQ(strf(vhx, "title"), "Vimeo Title");
    }
    {
        auto info = extract_url(
            "http://vimeopro.com/openstreetmapus/state-of-the-map-us-2013/video/68093876",
            ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "ie_key"), "Vimeo");
        CHECK_EQ(strf(info, "id"), "68093876");
        CHECK_EQ(strf(info, "description"), "Pro description.");
        CHECK(contains(strf(info, "url"), "https://player.vimeo.com/video/68093876?h=abc123"));
        CHECK(contains(strf(info, "url"), "__youtubedl_smuggle"));
        auto plain = extract_url("https://vimeopro.com/plainuser/some-slug/video/68093876",
                                 ctx);
        CHECK_EQ(strf(plain, "url"), "https://vimeo.com/68093876");
        auto pw_ctx = ctx_for(Value::object({{"videopassword", Value("secret")}}));
        auto pro_pw = extract_url("https://vimeopro.com/cadfem/conference", pw_ctx);
        CHECK(contains(strf(pro_pw, "url"), "player.vimeo.com/video/68093876"));
        CHECK_THROWS(extract_url("https://vimeopro.com/noembed/some-slug", ctx));
    }
    // ---- vimeo event ----
    {
        auto info = extract_url("https://vimeo.com/event/5116195", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "id"), "1082194134");
        CHECK_EQ(strf(info, "display_id"), "5116195");
        CHECK_EQ(strf(info, "live_status"), "was_live");
        CHECK_EQ(strf(info, "url"), "https://vimeo.com/1082194134/abcdef0123");
        auto live = extract_url("https://vimeo.com/event/4768062", ctx);
        CHECK_EQ(strf(live, "id"), "1108792268");
        CHECK_EQ(strf(live, "display_id"), "4768062");
        CHECK_EQ(strf(live, "title"), "Live Title");
        CHECK_EQ(strf(live, "description"), "Live event description.");
        CHECK_EQ(strf(live, "live_status"), "is_live");
        CHECK_NEAR(numf(live, "release_timestamp"), 1754820000, 0.001);
        CHECK_EQ(arr_size(live, "formats"), 3u);
        CHECK_EQ(fmt_id(live, 0), "hls-akfire");
        CHECK_EQ(fmt_id(live, 2), "live-archive-source");
        CHECK_NEAR(fmt_num(live, 2, "quality"), 10, 0.001);
        auto embed = extract_url("https://vimeo.com/event/5034253/embed", ctx);
        CHECK_EQ(strf(embed, "display_id"), "5034253");
        CHECK_EQ(strf(embed, "live_status"), "was_live");
        CHECK_EQ(strf(embed, "description"), "Embed event description.");
        CHECK_NEAR(numf(embed, "release_timestamp"), 1744279200, 0.001);
        auto ignore_ctx =
            ctx_for(Value::object({{"ignore_no_formats_error", Value(true)}}));
        auto upcoming = extract_url("https://vimeo.com/event/5120811/embed", ignore_ctx);
        CHECK_EQ(strf(upcoming, "id"), "5120811");
        CHECK_EQ(strf(upcoming, "live_status"), "is_upcoming");
        CHECK_EQ(strf(upcoming, "title"), "Upcoming Event");
        CHECK_THROWS(extract_url("https://vimeo.com/event/5120811/embed", ctx));
        CHECK_THROWS(extract_url("https://vimeo.com/event/9999999", ctx));
        auto unlisted = extract_url("https://vimeo.com/event/595460/videos/498149131/", ctx);
        CHECK_EQ(strf(unlisted, "url"), "https://vimeo.com/498149131/544f26a12f");
        CHECK_EQ(strf(unlisted, "display_id"), "595460");
    }

    // ---- kick ----
    {
        auto info = extract_url("https://kick.com/Coringa", ctx);
        CHECK_EQ(strf(info, "id"), "123735729");
        CHECK_EQ(strf(info, "title"), "Live Title");
        CHECK_EQ(strf(info, "channel"), "Coringa");
        CHECK_EQ(strf(info, "channel_id"), "4124791");
        CHECK_EQ(boolf(info, "channel_is_verified"), 1);
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_NEAR(numf(info, "channel_follower_count"), 123456, 0.001);
        CHECK_NEAR(numf(info, "concurrent_view_count"), 4242, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_EQ(arr_size(info, "categories"), 1u);
        CHECK_EQ(arr_str(info, "categories", 0), "Just Chatting");
        CHECK_EQ(arr_size(info, "tags"), 2u);
        CHECK_EQ(arr_str(info, "tags", 0), "tag1");
        CHECK_EQ(strf(info, "description"), "Live bio");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/kick/live.jpg");
        CHECK_NEAR(numf(info, "timestamp"), 1735786800, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1735787045, 0.001);
        CHECK_EQ(strf(info, "uploader_id"), "coringa");
        CHECK_EQ(arr_size(info, "formats"), 2u);
        CHECK_EQ(fmt_id(info, 0), "800");
        CHECK_EQ(fmt_id(info, 1), "2500");
        CHECK_THROWS(extract_url("https://kick.com/offlinechan", ctx));
    }
    {
        auto info = extract_url(
            "https://kick.com/xqc/videos/01a0251f-ef48-702d-9289-d66922da0e84", ctx);
        CHECK_EQ(strf(info, "id"), "01a0251f-ef48-702d-9289-d66922da0e84");
        CHECK_EQ(strf(info, "channel_id"), "668");
        CHECK_EQ(strf(info, "title"), "VOD Title");
        CHECK_EQ(strf(info, "availability"), "public");
        CHECK_EQ(boolf(info, "is_live"), 0);
        CHECK_NEAR(numf(info, "duration"), 42250, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 98765, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1787306400, 0.001);
        CHECK_EQ(arr_size(info, "thumbnails"), 2u);
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/kick/720.jpg");
        CHECK_NEAR(thumb_num(info, 0, "width"), 1280, 0.001);
        CHECK_NEAR(thumb_num(info, 0, "height"), 720, 0.001);
        CHECK_NEAR(thumb_num(info, 1, "width"), 640, 0.001);
        CHECK_NEAR(thumb_num(info, 1, "height"), 360, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2u);
        // Smuggled availability (as produced by KickVideos) skips the
        // videos-list metadata call.
        auto smuggled = extract_url(
            "https://kick.com/xqc/videos/01a0251f-ef48-702d-9289-d66922da0e84"
            "#__youtubedl_smuggle=%7B%22availability%22%3A+%22public%22%7D",
            ctx);
        CHECK_EQ(strf(smuggled, "id"), "01a0251f-ef48-702d-9289-d66922da0e84");
        CHECK_EQ(arr_size(smuggled, "formats"), 2u);
        CHECK_THROWS(extract_url(
            "https://kick.com/xqc/videos/01a0251f-ef48-702d-9289-d66922da0e85", ctx));
        CHECK_THROWS(extract_url(
            "https://kick.com/xqc/videos/01a0251f-ef48-702d-9289-d66922da0e99", ctx));
    }
    {
        auto info = extract_url("https://kick.com/mxddy?clip=clip_01GYXVB5Y8PWAPWCWMSBCFB05X",
                                ctx);
        CHECK_EQ(strf(info, "id"), "clip_01GYXVB5Y8PWAPWCWMSBCFB05X");
        CHECK_EQ(strf(info, "title"), "Clip Title");
        CHECK_EQ(strf(info, "channel_id"), "133789");
        CHECK_NEAR(numf(info, "like_count"), 123, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 4567, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1682503200, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 2u);
        auto mp4 = extract_url("https://kick.com/destiny/clips/clip_MP4CASE", ctx);
        CHECK_EQ(arr_size(mp4, "formats"), 1u);
        CHECK_EQ(fmt_url(mp4, 0), "https://cdn.example.com/kick/clip.mp4");
        CHECK_THROWS(extract_url("https://kick.com/destiny/clips/clip_MISSING", ctx));
    }
    {
        auto info = extract_url("https://kick.com/xqc/videos", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "xqc");
        CHECK_EQ(strf(info, "title"), "xQc - Videos sorted by Date");
        CHECK_EQ(arr_size(info, "entries"), 2u);
        CHECK_EQ(entry_str(info, 0, "_type"), "url_transparent");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "KickVOD");
        CHECK_EQ(entry_str(info, 0, "availability"), "public");
        CHECK(contains(entry_str(info, 0, "url"), "__youtubedl_smuggle"));
        CHECK_EQ(entry_str(info, 1, "availability"), "subscriber_only");
        auto views = extract_url("https://kick.com/xqc/videos?sort=views", ctx);
        CHECK_EQ(strf(views, "title"), "xQc - Videos sorted by Views");
        CHECK_EQ(entry_str(views, 0, "id"), "01a0251f-ef48-702d-9289-d66922da0e84");
        auto clips = extract_url("https://kick.com/xqc/clips", ctx);
        CHECK_EQ(strf(clips, "title"), "xQc - Clips sorted by Views (Last Week)");
        CHECK_EQ(arr_size(clips, "entries"), 3u);
        CHECK_EQ(entry_str(clips, 0, "id"), "clip_AAA111");
        CHECK_EQ(entry_str(clips, 0, "ie_key"), "KickClip");
        CHECK_NEAR(entry_num(clips, 0, "like_count"), 5, 0.001);
        CHECK_EQ(entry_str(clips, 2, "id"), "clip_CCC333");
        auto clips_date = extract_url("https://kick.com/xqc/clips?sort=date&range=day", ctx);
        CHECK_EQ(strf(clips_date, "title"), "xQc - Clips sorted by Date (Last Day)");
        CHECK_EQ(arr_size(clips_date, "entries"), 3u);
    }

    // ---- nebula ----
    {
        auto info = extract_url(
            "https://nebula.tv/videos/that-time-disney-remade-beauty-and-the-beast", ctx);
        CHECK_EQ(strf(info, "id"), "84ed544d-4afd-4723-8cd5-2b95261f0abf");
        CHECK_EQ(strf(info, "display_id"), "that-time-disney-remade-beauty-and-the-beast");
        CHECK_EQ(strf(info, "title"), "That Time Disney Remade Beauty and the Beast");
        CHECK_EQ(strf(info, "channel"), "Lindsay Ellis");
        CHECK_EQ(strf(info, "channel_id"), "lindsayellis");
        CHECK_EQ(strf(info, "channel_url"), "https://nebula.tv/lindsayellis");
        CHECK_EQ(strf(info, "series"), "Lindsay Ellis");
        CHECK_EQ(strf(info, "creator"), "Lindsay Ellis");
        CHECK_NEAR(numf(info, "duration"), 2212, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1532995200, 0.001);
        CHECK_NEAR(numf(info, "episode_number"), 3, 0.001);
        CHECK_EQ(arr_size(info, "_old_archive_ids"), 2u);
        CHECK_EQ(arr_str(info, "_old_archive_ids", 0), "nebula 5c271b40b13fd613090034fd");
        CHECK_EQ(arr_str(info, "_old_archive_ids", 1),
                 "nebulasubscriptions 5c271b40b13fd613090034fd");
        CHECK_EQ(arr_size(info, "formats"), 2u);
        CHECK_EQ(fmt_id(info, 0), "800");
        CHECK(contains(fmt_url(info, 0), "manifest.m3u8") ||
              contains(fmt_url(info, 0), "low.m3u8"));
        auto smuggled = extract_url(
            "https://nebula.tv/videos/that-time-disney-remade-beauty-and-the-beast"
            "#__youtubedl_smuggle=%7B%22id%22%3A+%22video%3A84ed544d-4afd-4723-8cd5-2b95261f0abf%22%7D",
            ctx);
        CHECK_EQ(strf(smuggled, "id"), "video:84ed544d-4afd-4723-8cd5-2b95261f0abf");
        CHECK_EQ(strf(smuggled, "title"), "");
        CHECK_EQ(arr_size(smuggled, "formats"), 2u);
    }
    {
        auto lesson = extract_url("https://nebula.tv/copyright-for-fun-and-profit/14", ctx);
        CHECK_EQ(strf(lesson, "id"), "d7432cdc-c608-474d-942c-f74345daed7b");
        CHECK_EQ(strf(lesson, "display_id"), "14");
        CHECK_EQ(strf(lesson, "channel_url"),
                 "https://nebula.tv/copyright-for-fun-and-profit");
        CHECK_NEAR(numf(lesson, "episode_number"), 14, 0.001);
        CHECK_EQ(arr_size(lesson, "formats"), 2u);
        auto podcast = extract_url("https://nebula.tv/extremitiespodcast/pyramiden", ctx);
        CHECK_EQ(strf(podcast, "id"), "018f65f0-0033-4021-8f87-2d132beb19aa");
        CHECK_EQ(strf(podcast, "url"), "https://cdn.example.com/nebula/episode.mp3");
        CHECK_EQ(strf(podcast, "chnanel"), "Extremities");  // upstream typo
        CHECK_NEAR(numf(podcast, "timestamp"), 1599004800, 0.001);
        auto art19 = extract_url("https://nebula.tv/extremitiespodcast/art19-episode", ctx);
        CHECK_EQ(strf(art19, "_type"), "url");
        CHECK_EQ(strf(art19, "ie_key"), "Art19");
        CHECK_THROWS(extract_url("https://nebula.tv/extremitiespodcast/premium-episode",
                                 ctx));
        CHECK_THROWS(extract_url("https://nebula.tv/mystery/episode", ctx));
    }
    {
        auto subs = extract_url("https://nebula.tv/myshows", ctx);
        CHECK_EQ(strf(subs, "_type"), "playlist");
        CHECK_EQ(strf(subs, "id"), "myshows");
        CHECK_EQ(arr_size(subs, "entries"), 2u);
        CHECK_EQ(entry_str(subs, 0, "ie_key"), "Nebula");
        CHECK_EQ(entry_str(subs, 0, "_type"), "url_transparent");
        CHECK(contains(entry_str(subs, 0, "url"), "__youtubedl_smuggle"));
        CHECK_EQ(entry_str(subs, 1, "display_id"), "money-episode-1-the-draw");
        auto channel = extract_url("https://nebula.tv/lindsayellis", ctx);
        CHECK_EQ(strf(channel, "id"), "lindsayellis");
        CHECK_EQ(strf(channel, "title"), "Lindsay Ellis");
        CHECK_EQ(strf(channel, "description"), "Channel description.");
        CHECK_EQ(arr_size(channel, "entries"), 2u);
        auto klass = extract_url("https://nebula.tv/copyright-for-fun-and-profit", ctx);
        CHECK_EQ(strf(klass, "title"), "Copyright for Fun and Profit");
        CHECK_EQ(arr_size(klass, "entries"), 1u);
        CHECK_EQ(entry_str(klass, 0, "ie_key"), "NebulaClass");
        auto pod_channel = extract_url("https://nebula.tv/extremitiespodcast", ctx);
        CHECK_EQ(strf(pod_channel, "title"), "Extremities");
        CHECK_EQ(arr_size(pod_channel, "entries"), 2u);
        CHECK_EQ(entry_str(pod_channel, 0, "url"),
                 "https://nebula.tv/extremitiespodcast/pyramiden");
        auto season = extract_url("https://nebula.tv/jetlag/season/15", ctx);
        CHECK_EQ(strf(season, "id"), "jetlag_15");
        CHECK_EQ(strf(season, "title"), "Tag: All Stars");
        CHECK_EQ(strf(season, "description"), "Season description.");
        CHECK_EQ(arr_size(season, "entries"), 3u);
        CHECK_EQ(entry_str(season, 0, "display_id"),
                 "that-time-disney-remade-beauty-and-the-beast");
        CHECK_EQ(entry_str(season, 1, "display_id"), "money-episode-1-the-draw");
        CHECK_EQ(entry_str(season, 2, "display_id"), "season-trailer");
        CHECK_EQ(entry_str(season, 2, "id"), "trailer-uuid");
    }

    // Kick reserved first segments (lookahead) via suitable().
    {
        CHECK(dispatch_key("https://kick.com/search") != "Kick");
        CHECK(dispatch_key("https://kick.com/categories/x") != "Kick");
        CHECK(dispatch_key("https://kick.com/auth") != "Kick");
        CHECK(dispatch_key("https://kick.com/video") != "Kick");
        CHECK_EQ(dispatch_key("https://kick.com/video-foo"), "Kick");
        CHECK_EQ(dispatch_key("https://kick.com/searchfoo"), "Kick");
    }

    return test_finish("extractors_group29");
}
