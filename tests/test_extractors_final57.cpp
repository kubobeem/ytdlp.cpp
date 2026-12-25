// Tests for src/extractors_group57.cpp (pornhub / instagram / vk).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group57.py; expected values are from its output.
#include "extractor_base.hpp"
#include "extractors_final57.hpp"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G57(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G57";
static const char* kMpd = R"G57(<?xml version="1.0"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>
)G57";
static const char* kPhVideoPage = R"G57(<html><head>
<meta name="twitter:title" content="PH Title &amp; More">
<script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "LD Title", "description": "LD description", "uploadDate": "2023-01-02T03:04:05Z", "duration": "PT6M1S", "author": {"@type": "Person", "name": "LD Author"}, "thumbnailUrl": "https://cdn.example.com/ph/ld-thumb.jpg", "interactionStatistic": [{"@type": "InteractionCounter", "interactionType": "https://schema.org/LikeAction", "userInteractionCount": 111}, {"@type": "InteractionCounter", "interactionType": "https://schema.org/WatchAction", "userInteractionCount": 222}]}</script>
</head><body>
<script>var flashvars_123 = {"closedCaptionsFile": "https://cdn.example.com/ph/en.srt", "image_url": "https://cdn.example.com/ph/thumb.jpg", "video_duration": "361", "mediaDefinitions": [{"videoUrl": "https://cdn.example.com/ph/202301/02/video_720p_2000K.mp4", "quality": "720"}, {"videoUrl": "https://www.pornhub.com/video/get_media?s=abc", "quality": 0}, {"videoUrl": "https://cdn.example.com/ph/master.m3u8", "quality": null}, {"videoUrl": "https://cdn.example.com/ph/202301/02/video_720p_2000K.mp4", "quality": "720"}, {"videoUrl": 123}, {"quality": 360}]};</script>
<script>var MODEL_PROFILE = {"username": "modeluser", "modelProfileLink": "/model/modeluser"};</script>
<div>From:&nbsp; <a href="/users/alice">Alice &amp; Bob</a></div>
<span class="count">1,234,567</span> Views
<span class="votesUp">12,345</span>
<span class="votesDown" data-rating="678"></span>
All Comments <span>(1,234)</span>
<a data-label="tag" href="/video?search=one">Tag <b>One</b></a>
<a data-label="tag" href="/video?search=two">Tag Two</a>
<a data-label="category" href="/categories/cat">Category One</a>
<a data-label="pornstar" href="/pornstar/star">Star One</a>
<a class="downloadBtn" href="https://cdn.example.com/ph/dl_360p_500K.mp4">Download</a>
</body></html>)G57";
static const char* kPhGetMedia = R"G57([{"videoUrl": "https://cdn.example.com/ph/get_480p_1000K.mp4", "quality": "480"}, {"videoUrl": "not a url", "quality": 240}, {"videoUrl": "https://cdn.example.com/ph/manifest.mpd", "quality": null}])G57";
static const char* kPhRemovedPage = R"G57(<html><body>
<div class="removed userMessageSection">This video has been
removed by the uploader.</div>
</body></html>)G57";
static const char* kPhGeoPage = R"G57(<html><body><div class="geoBlocked">blocked</div>
<p>This content is unavailable in your country</p></body></html>)G57";
static const char* kPhJsvarsPage = R"G57(<html><head><h1 class="title">JS <b>Title</b></h1></head><body>
<script>var media_1 = "https://cdn.example.com/ph/" + /*x*/ "concat_480p_900K.mp4"; var quality_2 = 'https://cdn.example.com/ph/js2_360p_500K.mp4'; var qualityItems_3 = [{"url": "https://cdn.example.com/ph/qi_720p_2000K.mp4"}, {"url": "https://cdn.example.com/ph/js2_360p_500K.mp4"}]; var other_4 = "https://cdn.example.com/ph/ignored.mp4";
</script>
<a class="downloadBtn extra" href="https://cdn.example.com/ph/dl2.mp4">Download</a>
</body></html>)G57";
static const char* kPhTvPcPage = R"G57(<html><head><h1 class="title">TV Title</h1></head><body>no formats here</body></html>)G57";
static const char* kPhTvPage = R"G57(<html><body><script>var mediastring="https://cdn.example.com/ph/tv_360p_500K.mp4";</script></body></html>)G57";
static const char* kPhLockedPage = R"G57(<html><head><h1 class="title">Locked Title</h1></head><body><div id="lockedPlayer"></div></body></html>)G57";
static const char* kPhPaged1 = R"G57(<html><body><a href="view_video.php?viewkey=dropdown1" title="Dropdown">d</a><div class="container main"><a href="view_video.php?viewkey=abc123" title="Title A">x</a>
<a href="view_video.php?viewkey=def456" title="Title B">x</a>
<a href="view_video.php?viewkey=abc123" title="Title A">x</a><li class="page_next"><a href="?page=2">next</a></li></div></body></html>)G57";
static const char* kPhPaged2 = R"G57(<html><body><a href="view_video.php?viewkey=dropdown1" title="Dropdown">d</a><div class="container main"><a href="view_video.php?viewkey=ghi789" title="Title C">x</a></div></body></html>)G57";
static const char* kPhFallbackPage = R"G57(<html><body><a href="view_video.php?viewkey=dropdown1" title="Dropdown">d</a><div class="container main"><a href="view_video.php?viewkey=fb123" title="Fallback Title">x</a></div></body></html>)G57";
static const char* kPhBreak1 = R"G57(<html><body><a href="view_video.php?viewkey=dropdown1" title="Dropdown">d</a><div class="container main"><a href="view_video.php?viewkey=brk123" title="Break Title">x</a><li class="page_next"><a href="?page=2">next</a></li></div></body></html>)G57";
static const char* kPhUploadPage = R"G57(<html><body><a href="view_video.php?viewkey=dropdown1" title="Dropdown">d</a><div class="container main"><a href="view_video.php?viewkey=up123" title="Upload Title">x</a></div></body></html>)G57";
static const char* kPhPlaylistPage = R"G57(<html><body><script>var playlistId = "pl123"; var itemsCount = 50 || 0; var token = "tok123";</script><html><body><a href="view_video.php?viewkey=dropdown1" title="Dropdown">d</a><div class="container main"><a href="view_video.php?viewkey=pl111" title="Playlist One">x</a>
<a href="view_video.php?viewkey=pl222" title="Playlist Two">x</a></div></body></html></body></html>)G57";
static const char* kPhPlaylistChunk = R"G57(<html><body><a href="view_video.php?viewkey=dropdown1" title="Dropdown">d</a><div class="container main"><a href="view_video.php?viewkey=pl333" title="Playlist Three">x</a></div></body></html>)G57";
static const char* kIgGraphqlPost = R"G57({"data": {"xig_polaris_media": {"if_not_gated_logged_out": {"pk": 1234567890123456, "title": "Product Title", "caption": {"text": "Caption text"}, "user": {"username": "alice", "pk": 999, "full_name": "Alice A"}, "taken_at": 1700000000, "view_count": 1000, "like_count": 200, "comment_count": 30, "video_duration": 12.5, "video_codec": "avc1.64001f", "has_audio": false, "video_versions": [{"url": "https://cdn.example.com/ig/v720.mp4", "width": 1280, "height": 720, "id": "v720", "type": 101}, {"url": "https://cdn.example.com/ig/v360.mp4", "width": "640", "height": 360, "type": 102}, {"url": "not a url", "width": 1, "height": 1, "id": "bad"}], "image_versions2": {"candidates": [{"url": "https://cdn.example.com/ig/thumb1.jpg", "width": 640, "height": 640}, {"url": "https://cdn.example.com/ig/thumb2.jpg", "width": 320, "height": "320"}]}, "video_dash_manifest": "<?xml version=\"1.0\"?>\n<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" mediaPresentationDuration=\"PT60S\" type=\"static\">\n  <Period id=\"p0\" duration=\"PT60S\">\n    <AdaptationSet mimeType=\"video/mp4\" contentType=\"video\">\n      <SegmentTemplate timescale=\"1\" duration=\"6\" media=\"seg-$Number$.m4s\" initialization=\"init-$Bandwidth$.m4s\"/>\n      <Representation id=\"v720\" bandwidth=\"2500000\" width=\"1280\" height=\"720\" codecs=\"avc1.64001f\" frameRate=\"30\"/>\n      <Representation id=\"v360\" bandwidth=\"800000\" width=\"640\" height=\"360\" codecs=\"avc1.4d401e\"/>\n    </AdaptationSet>\n  </Period>\n</MPD>\n"}, "comments_connection": {"edges": [{"node": {"user": {"username": "commenter", "pk": 111}, "pk": "222", "text": "Nice video", "created_at": 1700000001, "comment_like_count": 5}}, {"node": {"user": {"username": "bad"}, "pk": "333", "text": null}}]}}}})G57";
static const char* kIgGraphqlCarousel = R"G57({"data": {"xig_polaris_media": {"if_not_gated_logged_out": {"pk": 987654321098765, "caption": {"text": "Carousel caption"}, "user": {"username": "carol", "pk": 555, "full_name": "Carol C"}, "taken_at": 1700001000, "carousel_media": [{"pk": 111111111111111, "video_duration": 5.5, "video_versions": [{"url": "https://cdn.example.com/ig/c1.mp4", "width": 640, "height": 640, "id": "c1"}], "image_versions2": {"candidates": [{"url": "https://cdn.example.com/ig/c1.jpg", "width": 640, "height": 640}]}}, {"pk": 222222222222222, "video_duration": 6.5, "video_versions": [{"url": "https://cdn.example.com/ig/c2.mp4", "width": 640, "height": 640, "id": "c2"}], "image_versions2": {"candidates": []}}]}, "comments_connection": {"edges": [{"node": {"user": {"username": "fan", "pk": 777}, "pk": "888", "text": "Carousel comment", "created_at": 1700001001, "comment_like_count": 2}}]}}}})G57";
static const char* kIgGraphqlEmpty = R"G57({"data": {"xig_polaris_media": {}}})G57";
static const char* kIgGraphqlNoformats = R"G57({"data": {"xig_polaris_media": {"if_not_gated_logged_out": {"pk": 333333333333333, "user": {"username": "novid", "pk": 444, "full_name": "No Vid"}, "caption": {"text": "photo only"}, "image_versions2": {"candidates": [{"url": "https://cdn.example.com/ig/photo.jpg", "width": 640, "height": 640}]}}}}})G57";
static const char* kIgApiOk = R"G57({"status": "ok"})G57";
static const char* kIgApiRestricted = R"G57({"title": "Restricted Video", "description": "Age restricted"})G57";
static const char* kIgSjsPage = R"G57(<html><body><script data-sjs>{"require": [[[{"__bbox": {"require": [0, ["RelayPrefetchedStreamCache", [0, {"__bbox": {"result": {"data": {"xig_polaris_media": {"if_not_gated_logged_out": {"pk": 1234567890123456, "title": "Product Title", "caption": {"text": "Caption text"}, "user": {"username": "alice", "pk": 999, "full_name": "Alice A"}, "taken_at": 1700000000, "view_count": 1000, "like_count": 200, "comment_count": 30, "video_duration": 12.5, "video_codec": "avc1.64001f", "has_audio": false, "video_versions": [{"url": "https://cdn.example.com/ig/v720.mp4", "width": 1280, "height": 720, "id": "v720", "type": 101}, {"url": "https://cdn.example.com/ig/v360.mp4", "width": "640", "height": 360, "type": 102}, {"url": "not a url", "width": 1, "height": 1, "id": "bad"}], "image_versions2": {"candidates": [{"url": "https://cdn.example.com/ig/thumb1.jpg", "width": 640, "height": 640}, {"url": "https://cdn.example.com/ig/thumb2.jpg", "width": 320, "height": "320"}]}, "video_dash_manifest": "<?xml version=\"1.0\"?>\n<MPD xmlns=\"urn:mpeg:dash:schema:mpd:2011\" mediaPresentationDuration=\"PT60S\" type=\"static\">\n  <Period id=\"p0\" duration=\"PT60S\">\n    <AdaptationSet mimeType=\"video/mp4\" contentType=\"video\">\n      <SegmentTemplate timescale=\"1\" duration=\"6\" media=\"seg-$Number$.m4s\" initialization=\"init-$Bandwidth$.m4s\"/>\n      <Representation id=\"v720\" bandwidth=\"2500000\" width=\"1280\" height=\"720\" codecs=\"avc1.64001f\" frameRate=\"30\"/>\n      <Representation id=\"v360\" bandwidth=\"800000\" width=\"640\" height=\"360\" codecs=\"avc1.4d401e\"/>\n    </AdaptationSet>\n  </Period>\n</MPD>\n"}, "comments_connection": {"edges": [{"node": {"user": {"username": "commenter", "pk": 111}, "pk": "222", "text": "Nice video", "created_at": 1700000001, "comment_like_count": 5}}, {"node": {"user": {"username": "bad"}, "pk": "333", "text": null}}]}}}}}}]]]}}]]]}</script></body></html>)G57";
static const char* kIgEmptyPage = R"G57(<html><body>no data here</body></html>)G57";
static const char* kIgUserPage = R"G57(<html><body><script>window._sharedData = {"config": {"csrf_token": "csrf-placeholder"}, "rhx_gis": "gisabc", "entry_data": {"ProfilePage": [{"graphql": {"user": {"id": "999"}}}]}};
</script></body></html>)G57";
static const char* kIgTagPage = R"G57(<html><body><script>window._sharedData = {"config": {"csrf_token": "csrf-placeholder"}, "rhx_gis": "gisabc", "entry_data": {"TagPage": [{"graphql": {"hashtag": {"name": "lolcats"}}}]}};
</script></body></html>)G57";
static const char* kIgUserPage1 = R"G57({"data": {"user": {"edge_owner_to_timeline_media": {"edges": [{"node": {"__typename": "GraphVideo", "shortcode": "VID1aaa", "title": "Node VID1aaa", "edge_media_to_caption": {"edges": [{"node": {"text": "Caption VID1aaa"}}]}, "display_url": "https://cdn.example.com/ig/VID1aaa.jpg", "video_duration": 9.5, "taken_at_timestamp": 1700002000, "video_view_count": 500, "comments": {"count": 7}, "likes": {"count": 70}, "dimensions": {"width": 640, "height": 360}}}, {"node": {"__typename": "GraphImage", "shortcode": "IMG1aaa", "is_video": false}}, {"node": {"__typename": "GraphSidecar", "shortcode": "VID2bbb", "title": null, "edge_media_to_caption": {"edges": [{"node": {"text": "Caption VID2bbb"}}]}, "display_url": "https://cdn.example.com/ig/VID2bbb.jpg", "video_duration": 9.5, "taken_at_timestamp": 1700002000, "video_view_count": 500, "comments": {"count": 7}, "likes": {"count": 70}, "dimensions": {"width": 640, "height": 360}, "is_video": true}}], "page_info": {"has_next_page": true, "end_cursor": "cursor1"}}}}})G57";
static const char* kIgUserPage2 = R"G57({"data": {"user": {"edge_owner_to_timeline_media": {"edges": [{"node": {"__typename": "GraphVideo", "shortcode": "VID3ccc", "title": "Node VID3ccc", "edge_media_to_caption": {"edges": [{"node": {"text": "Caption VID3ccc"}}]}, "display_url": "https://cdn.example.com/ig/VID3ccc.jpg", "video_duration": 9.5, "taken_at_timestamp": 1700002000, "video_view_count": 500, "comments": {"count": 7}, "likes": {"count": 70}, "dimensions": {"width": 640, "height": 360}}}], "page_info": {"has_next_page": false, "end_cursor": null}}}}})G57";
static const char* kIgTagResult = R"G57({"data": {"hashtag": {"edge_hashtag_to_media": {"edges": [{"node": {"__typename": "GraphVideo", "shortcode": "TAG1aaa", "title": "Node TAG1aaa", "edge_media_to_caption": {"edges": [{"node": {"text": "Caption TAG1aaa"}}]}, "display_url": "https://cdn.example.com/ig/TAG1aaa.jpg", "video_duration": 9.5, "taken_at_timestamp": 1700002000, "video_view_count": 500, "comments": {"count": 7}, "likes": {"count": 70}, "dimensions": {"width": 640, "height": 360}}}], "page_info": {"has_next_page": false, "end_cursor": null}}}}})G57";
static const char* kIgStoryPage = R"G57(<html><body><script>{"user": {"pk": "999", "username": "alice"}}</script></body></html>)G57";
static const char* kIgStoryNouserPage = R"G57(<html><body>login wall</body></html>)G57";
static const char* kIgStoryReels = R"G57({"reels": {"999": {"user": {"pk": "999", "username": "alice", "full_name": "Alice A"}, "items": [{"pk": 444444444444444, "video_duration": 4.5, "user": {"username": "alice", "pk": 999, "full_name": "Alice A"}, "taken_at": 1700003000, "video_versions": [{"url": "https://cdn.example.com/ig/story1.mp4", "width": 720, "height": 1280, "id": "s1"}], "image_versions2": {"candidates": [{"url": "https://cdn.example.com/ig/story.jpg", "width": 720, "height": 1280}]}}, {"pk": 555555555555555, "video_duration": 4.5, "user": {"username": "alice", "pk": 999, "full_name": "Alice A"}, "taken_at": 1700003000, "video_versions": [{"url": "https://cdn.example.com/ig/story2.mp4", "width": 720, "height": 1280, "id": "s1"}], "image_versions2": {"candidates": [{"url": "https://cdn.example.com/ig/story.jpg", "width": 720, "height": 1280}]}}]}}})G57";
static const char* kIgHighlightReels = R"G57({"reels": {"highlight:18090946048123978": {"title": "Rare", "user": {"pk": "999", "username": "alice", "full_name": "Alice A"}, "items": [{"pk": 666666666666666, "video_duration": 4.5, "user": {"username": "alice", "pk": 999, "full_name": "Alice A"}, "taken_at": 1700003000, "video_versions": [{"url": "https://cdn.example.com/ig/hl1.mp4", "width": 720, "height": 1280, "id": "s1"}], "image_versions2": {"candidates": [{"url": "https://cdn.example.com/ig/story.jpg", "width": 720, "height": 1280}]}}]}}})G57";
static const char* kVkPayload = R"G57({"payload": ["0", [0, "<html><body>\n<div class=\"mv_info_date\">12 Feb 2013</div>\n<div class=\"mv_views_count\">1,234 views</div>\n</body></html>", {"mvData": {"title": "MV Title", "desc": "<p>MV description</p>", "duration": 200, "likes": 321, "commcount": 45}, "player": {"params": [{"md_title": "VK &amp; Title", "description": "<p>VK <b>description</b></p>", "jpg": "https://cdn.example.com/vk/thumb.jpg", "md_author": "VK Author", "author_id": -12345, "duration": 195, "date": 1360627200, "live": 0, "url720": "https://cdn.example.com/vk/v720.mp4", "url360": "https://cdn.example.com/vk/v360.mp4", "cache480": "https://cdn.example.com/vk/c480.mp4", "extra_data": "https://cdn.example.com/vk/extra.mp4", "hls": "https://cdn.example.com/vk/master.m3u8", "hls_live_playback": "https://cdn.example.com/vk/live.m3u8", "dash": "https://cdn.example.com/vk/manifest.mpd", "dash_uni": "https://cdn.example.com/vk/uni.mpd", "rtmp": "rtmp://cdn.example.com/vk/stream", "urlbad": "not a url", "subs": [{"lang": "en", "title": "en.srt", "url": "https://cdn.example.com/vk/en.srt"}, {"title": "subs.vtt", "url": "https://cdn.example.com/vk/subs.vtt"}], "time_codes": [{"time": 0, "text": "Intro &amp; start"}, {"time": "bad", "text": "Skipped"}, {"time": 60, "text": "Chapter Two"}]}]}}]]})G57";
static const char* kVkEmbedPage = R"G57(<html><body><script>var playerParams = {"params": [{"md_title": "VK &amp; Title", "description": "<p>VK <b>description</b></p>", "jpg": "https://cdn.example.com/vk/thumb.jpg", "md_author": "VK Author", "author_id": -12345, "duration": 195, "date": 1360627200, "live": 0, "url720": "https://cdn.example.com/vk/v720.mp4", "url360": "https://cdn.example.com/vk/v360.mp4", "cache480": "https://cdn.example.com/vk/c480.mp4", "extra_data": "https://cdn.example.com/vk/extra.mp4", "hls": "https://cdn.example.com/vk/master.m3u8", "hls_live_playback": "https://cdn.example.com/vk/live.m3u8", "dash": "https://cdn.example.com/vk/manifest.mpd", "dash_uni": "https://cdn.example.com/vk/uni.mpd", "rtmp": "rtmp://cdn.example.com/vk/stream", "urlbad": "not a url", "subs": [{"lang": "en", "title": "en.srt", "url": "https://cdn.example.com/vk/en.srt"}, {"title": "subs.vtt", "url": "https://cdn.example.com/vk/subs.vtt"}], "time_codes": [{"time": 0, "text": "Intro &amp; start"}, {"time": "bad", "text": "Skipped"}, {"time": 60, "text": "Chapter Two"}]}]};
</script><html><body>
<div class="mv_info_date">12 Feb 2013</div>
<div class="mv_views_count">1,234 views</div>
</body></html></body></html>)G57";
static const char* kVkCopyrightPage = R"G57(<html><body><div>>The video 123 was removed from public access by request of the copyright holder.<</div></body></html>)G57";
static const char* kVkYoutubePayload = R"G57({"payload": ["0", [0, "<html><body><iframe src=\"https://www.youtube.com/embed/YE7VzlLtp-4\"></iframe></body></html>", {"mvData": {}, "player": {"params": [{"md_title": "VK &amp; Title", "description": "<p>VK <b>description</b></p>", "jpg": "https://cdn.example.com/vk/thumb.jpg", "md_author": "VK Author", "author_id": -12345, "duration": 195, "date": 1360627200, "live": 0, "url720": "https://cdn.example.com/vk/v720.mp4", "url360": "https://cdn.example.com/vk/v360.mp4", "cache480": "https://cdn.example.com/vk/c480.mp4", "extra_data": "https://cdn.example.com/vk/extra.mp4", "hls": "https://cdn.example.com/vk/master.m3u8", "hls_live_playback": "https://cdn.example.com/vk/live.m3u8", "dash": "https://cdn.example.com/vk/manifest.mpd", "dash_uni": "https://cdn.example.com/vk/uni.mpd", "rtmp": "rtmp://cdn.example.com/vk/stream", "urlbad": "not a url", "subs": [{"lang": "en", "title": "en.srt", "url": "https://cdn.example.com/vk/en.srt"}, {"title": "subs.vtt", "url": "https://cdn.example.com/vk/subs.vtt"}], "time_codes": [{"time": 0, "text": "Intro &amp; start"}, {"time": "bad", "text": "Skipped"}, {"time": 60, "text": "Chapter Two"}]}]}}]]})G57";
static const char* kVkRutubePayload = R"G57({"payload": ["0", [0, "<html><body><iframe src=\"//rutube.ru/video/embed/abc123def\"></iframe></body></html>", {"mvData": {}, "player": {"params": [{"md_title": "VK &amp; Title", "description": "<p>VK <b>description</b></p>", "jpg": "https://cdn.example.com/vk/thumb.jpg", "md_author": "VK Author", "author_id": -12345, "duration": 195, "date": 1360627200, "live": 0, "url720": "https://cdn.example.com/vk/v720.mp4", "url360": "https://cdn.example.com/vk/v360.mp4", "cache480": "https://cdn.example.com/vk/c480.mp4", "extra_data": "https://cdn.example.com/vk/extra.mp4", "hls": "https://cdn.example.com/vk/master.m3u8", "hls_live_playback": "https://cdn.example.com/vk/live.m3u8", "dash": "https://cdn.example.com/vk/manifest.mpd", "dash_uni": "https://cdn.example.com/vk/uni.mpd", "rtmp": "rtmp://cdn.example.com/vk/stream", "urlbad": "not a url", "subs": [{"lang": "en", "title": "en.srt", "url": "https://cdn.example.com/vk/en.srt"}, {"title": "subs.vtt", "url": "https://cdn.example.com/vk/subs.vtt"}], "time_codes": [{"time": 0, "text": "Intro &amp; start"}, {"time": "bad", "text": "Skipped"}, {"time": 60, "text": "Chapter Two"}]}]}}]]})G57";
static const char* kVkUserPage = R"G57(<html><body><script>var newCur = {"oid": -17892518};</script><div class="VideoInfoPanel__title">Channel <b>Title</b></div></body></html>)G57";
static const char* kVkPlaylistPage = R"G57(<html><body><div class="VideoInfoPanel__title">Playlist Title</div></body></html>)G57";
static const char* kVkChallengePage = R"G57(<html><body><script>var salt = (function() { return "s3cr3t"; })(); var hash = "x";</script></body></html>)G57";
static const char* kVkVideos1 = R"G57({"payload": ["0", [{"all": {"count": 2, "total": 3, "list": [[-17892518, 111], [-17892518, 222]]}}]]})G57";
static const char* kVkVideos2 = R"G57({"payload": ["0", [{"all": {"count": 1, "total": 3, "list": [[-17892518, 333]]}}]]})G57";
static const char* kVkPlaylistVideos = R"G57({"payload": ["0", [{"playlist_426": {"count": 2, "total": 2, "list": [[-204353299, 444], [-204353299, 555]]}}]]})G57";
static const char* kVkWallPayload = R"G57({"payload": ["0", [0, "<html><body><div class=\"PostHeaderTitle__authorName\">Wall <b>Author</b></div><div data-audio=\"{&quot;id&quot;: 111, &quot;owner_id&quot;: 222, &quot;url&quot;: &quot;https://cdn.example.com/vk/audio.m4a&quot;, &quot;title&quot;: &quot;Song &amp; Dance&quot;, &quot;artist&quot;: &quot;The Artist&quot;, &quot;duration&quot;: 370, &quot;coverUrl&quot;: &quot;https://cdn.example.com/vk/cover1.jpg,https://cdn.example.com/vk/cover2.jpg&quot;}\"></div><div id=\"wl_post_body\"><a href=\"/video-123_456\">video</a></div><div class=\"wall_post_text\">Wall <b>post</b> text</div></body></html>"]]})G57";
static const char* kVkplayRecordApi = R"G57({"data": {"record": {"id": "f5e6e3b5-dc52-4d14-965d-0680dd2882da", "title": "Record Title", "startTime": 1683461378, "previewUrl": "https://cdn.example.com/vkplay/preview.jpg", "count": {"views": 1000, "likes": 50, "viewers": 5}, "category": {"title": "Atomic Heart"}, "user": {"nick": "ZitsmanN", "id": 13159830}, "duration": 10608, "isOnline": false, "data": [{"playerUrls": [{"url": "https://cdn.example.com/vkplay/master.m3u8", "type": "hls"}, {"url": "https://cdn.example.com/vkplay/full.mp4", "type": "full_hd"}, {"url": "https://cdn.example.com/vkplay/manifest.mpd", "type": "dash"}, {"url": "https://cdn.example.com/vkplay/live.mpd", "type": "live_dash"}, {"url": "not a url", "type": "low"}]}]}}})G57";
static const char* kVkplayInitialPage = R"G57(<html><body><script id="initial-state">{"record": {"currentRecord": {"data": {"id": "f5e6e3b5-dc52-4d14-965d-0680dd2882da", "title": "Record Title", "startTime": 1683461378, "previewUrl": "https://cdn.example.com/vkplay/preview.jpg", "count": {"views": 1000, "likes": 50, "viewers": 5}, "category": {"title": "Atomic Heart"}, "user": {"nick": "ZitsmanN", "id": 13159830}, "duration": 10608, "isOnline": false, "data": [{"playerUrls": [{"url": "https://cdn.example.com/vkplay/master.m3u8", "type": "hls"}, {"url": "https://cdn.example.com/vkplay/full.mp4", "type": "full_hd"}, {"url": "https://cdn.example.com/vkplay/manifest.mpd", "type": "dash"}, {"url": "https://cdn.example.com/vkplay/live.mpd", "type": "live_dash"}, {"url": "not a url", "type": "low"}]}]}}}}</script></body></html>)G57";
static const char* kVkplayLive = R"G57({"id": "f02c321e-427b-408d-b12f-ae34e53e0ea2", "title": "Live Title", "startTime": 1687209962, "previewUrl": "https://cdn.example.com/vkplay/live.jpg", "count": {"views": 2000, "likes": 60, "viewers": 42}, "category": {"title": "EVE Online"}, "blog": {"owner": {"nick": "Bayda", "id": 12279401}}, "isOnline": true, "data": [{"playerUrls": [{"url": "https://cdn.example.com/vkplay/live.m3u8", "type": "live_hls"}, {"url": "https://cdn.example.com/vkplay/medium.mp4", "type": "medium"}]}]})G57";
static const char* kVkplayNotlive = R"G57({"id": "notlive-id", "title": "Offline", "isOnline": false, "user": {"nick": "OfflineUser", "id": 1}, "data": [{"playerUrls": []}]})G57";

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
}
// Router state mirroring the oracle's STATE (ig case selector and
// per-case counters for pc/tv, GIS retry and the VK challenge).
static std::string g_ig_case;
static std::map<std::string, int> g_state;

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
        // pornhub
        if (contains(url, "pornhub.com/view_video.php")) {
            if (contains(url, "viewkey=ph123abc")) return FetchResult{kPhVideoPage, url};
            if (contains(url, "viewkey=removed1")) return FetchResult{kPhRemovedPage, url};
            if (contains(url, "viewkey=geo123")) return FetchResult{kPhGeoPage, url};
            if (contains(url, "viewkey=js123")) return FetchResult{kPhJsvarsPage, url};
            if (contains(url, "viewkey=tv123")) {
                int n = g_state["tv123"]++;
                return FetchResult{n == 0 ? kPhTvPcPage : kPhTvPage, url};
            }
            if (contains(url, "viewkey=locked1")) return FetchResult{kPhLockedPage, url};
        }
        if (starts_with(url, "https://www.pornhub.com/video/get_media"))
            return FetchResult{kPhGetMedia, url};
        if (starts_with(url, "https://cdn.example.com/ph/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/ph/manifest.mpd"))
            return FetchResult{kMpd, url};
        if (contains(url, "pornhub.com/model/pageduser/videos"))
            return FetchResult{contains(url, "page=2") ? kPhPaged2 : kPhPaged1, url};
        if (contains(url, "pornhub.com/model/fallback/videos"))
            return std::nullopt;
        if (contains(url, "pornhub.com/model/fallback"))
            return FetchResult{kPhFallbackPage, url};
        if (contains(url, "pornhub.com/channels/breakchan/videos")) {
            if (contains(url, "page=2")) return std::nullopt;
            return FetchResult{kPhBreak1, url};
        }
        if (contains(url, "pornhub.com/pornstar/upstar/videos/upload"))
            return FetchResult{kPhUploadPage, url};
        if (contains(url, "pornhub.com/playlist/viewChunked"))
            return FetchResult{kPhPlaylistChunk, url};
        if (contains(url, "pornhub.com/playlist/44121572"))
            return FetchResult{kPhPlaylistPage, url};
        // instagram
        if (contains(url, "/api/v1/web/get_ruling_for_content/")) {
            if (g_ig_case == "restricted") return FetchResult{kIgApiRestricted, url};
            return FetchResult{kIgApiOk, url};
        }
        if (starts_with(url, "https://www.instagram.com/api/graphql")) {
            if (g_ig_case == "webpage" || g_ig_case == "empty" ||
                g_ig_case == "restricted")
                return FetchResult{kIgGraphqlEmpty, url};
            if (g_ig_case == "carousel") return FetchResult{kIgGraphqlCarousel, url};
            if (g_ig_case == "noformats") return FetchResult{kIgGraphqlNoformats, url};
            return FetchResult{kIgGraphqlPost, url};
        }
        if (starts_with(url, "https://www.instagram.com/p/")) {
            if (g_ig_case == "webpage") return FetchResult{kIgSjsPage, url};
            return FetchResult{kIgEmptyPage, url};
        }
        if (starts_with(url, "https://www.instagram.com/graphql/query/")) {
            if (g_ig_case == "tag") {
                int n = g_state["ig_tag"]++;
                if (n == 0) return std::nullopt;
                return FetchResult{kIgTagResult, url};
            }
            if (contains(url, "cursor1")) return FetchResult{kIgUserPage2, url};
            return FetchResult{kIgUserPage1, url};
        }
        if (starts_with(url, "https://instagram.com/porsche"))
            return FetchResult{kIgUserPage, url};
        if (starts_with(url, "https://instagram.com/explore/tags/lolcats"))
            return FetchResult{kIgTagPage, url};
        if (contains(url, "/api/v1/feed/reels_media/")) {
            if (contains(url, "highlight")) return FetchResult{kIgHighlightReels, url};
            return FetchResult{kIgStoryReels, url};
        }
        if (contains(url, "instagram.com/stories/")) {
            if (contains(url, "nouser")) return FetchResult{kIgStoryNouserPage, url};
            return FetchResult{kIgStoryPage, url};
        }
        // vk
        if (starts_with(url, "https://vk.com/al_video.php")) {
            if (contains(body, "act=show")) {
                if (contains(body, "video=-999_111"))
                    return FetchResult{R"({"payload": ["3", []]})", url};
                if (contains(body, "video=-999_222"))
                    return FetchResult{R"({"payload": ["8", ["\"<b>Bad thing</b>\""]]})", url};
                if (contains(body, "video=-123_456"))
                    return FetchResult{kVkYoutubePayload, url};
                if (contains(body, "video=-123_789"))
                    return FetchResult{kVkRutubePayload, url};
                return FetchResult{kVkPayload, url};
            }
            if (contains(body, "act=load_videos_silent")) {
                if (contains(body, "section=playlist_426"))
                    return FetchResult{kVkPlaylistVideos, url};
                if (contains(body, "offset=2")) return FetchResult{kVkVideos2, url};
                return FetchResult{kVkVideos1, url};
            }
        }
        if (starts_with(url, "https://vk.com/wkview.php"))
            return FetchResult{kVkWallPayload, url};
        if (starts_with(url, "https://vk.com/video_ext.php")) {
            if (contains(url, "oid=-555")) return FetchResult{kVkCopyrightPage, url};
            return FetchResult{kVkEmbedPage, url};
        }
        if (starts_with(url, "https://vk.com/video/@challenge")) {
            int n = g_state["vk_challenge"]++;
            if (n == 0)
                return FetchResult{kVkChallengePage,
                                   "https://vk.com/challenge.html?hash429=abc123"};
            return FetchResult{kVkUserPage, url};
        }
        if (starts_with(url, "https://vk.com/challenge.html"))
            return FetchResult{"", url};
        if (starts_with(url, "https://vk.com/video/@mobidevices"))
            return FetchResult{kVkUserPage, url};
        if (starts_with(url, "https://vkvideo.ru/playlist/-204353299_426"))
            return FetchResult{kVkPlaylistPage, url};
        if (starts_with(url, "https://cdn.example.com/vk/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/vk/manifest.mpd"))
            return FetchResult{kMpd, url};
        if (starts_with(url, "https://api.vkplay.live/v1/blog/zitsmann/public_video_stream/record/"))
            return FetchResult{kVkplayRecordApi, url};
        if (starts_with(url, "https://api.vkplay.live/v1/blog/fallback/public_video_stream/record/"))
            return std::nullopt;
        if (starts_with(url, "https://vkplay.live/fallback/record/"))
            return FetchResult{kVkplayInitialPage, url};
        if (starts_with(url, "https://api.vkplay.live/v1/blog/bayda/public_video_stream"))
            return FetchResult{kVkplayLive, url};
        if (starts_with(url, "https://api.vkplay.live/v1/blog/offline/public_video_stream"))
            return FetchResult{kVkplayNotlive, url};
        if (starts_with(url, "https://cdn.example.com/vkplay/master.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/vkplay/live.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/vkplay/manifest.mpd"))
            return FetchResult{kMpd, url};
        return std::nullopt;
    };
    Value merged_params = Value::object(
        {{"http_headers",
          Value::object({{"User-Agent", Value("PLACEHOLDER")}})}});
    for (const auto& [k, v] : params.as_object()) merged_params.set(k, v);
    return make_context(fetch, merged_params);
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
static void reset_state(const std::string& ig_case = "") {
    g_ig_case = ig_case;
    g_state.clear();
}

int main() {
    auto ctx = ctx_for();

    // ---- registration / routing ----
    {
        std::vector<std::shared_ptr<InfoExtractor>> ies;
        register_final57_extractors(ies);
        CHECK_EQ(ies.size(), 15);
        CHECK_EQ(ies[0]->ie_key(), "PornHub");
        CHECK_EQ(ies[4]->ie_key(), "PornHubPagedVideoList");
        CHECK_EQ(ies[5]->ie_key(), "InstagramIOS");
        CHECK_EQ(ies[9]->ie_key(), "InstagramUser");
        CHECK(!ies[9]->working());
        CHECK_EQ(ies[10]->ie_key(), "VK");
        CHECK_EQ(ies[14]->ie_key(), "VKPlayLive");
        auto first_key = [&](const std::string& url) {
            for (auto& ie : ies)
                if (ie->suitable(url)) return ie->ie_key();
            return std::string("");
        };
        // Dropped-lookahead equivalences via registration order / rewrite.
        CHECK_EQ(first_key("https://www.pornhub.com/view_video.php?viewkey=ph123abc"),
                 "PornHub");
        CHECK_EQ(first_key("https://www.thumbzilla.com/video/ph56c6114abd99a/x"),
                 "PornHub");
        CHECK_EQ(first_key("https://www.pornhub.com/model/zoe_ph"), "PornHubUser");
        CHECK_EQ(first_key("https://www.pornhub.com/model/zoe_ph/videos"),
                 "PornHubPagedVideoList");
        CHECK_EQ(first_key("https://www.pornhub.com/pornstar/upstar/videos/upload"),
                 "PornHubUserVideosUpload");
        CHECK_EQ(first_key("https://www.pornhub.com/playlist/44121572"),
                 "PornHubPlaylist");
        CHECK_EQ(first_key("https://www.pornhub.com/video"), "PornHubPagedVideoList");
        CHECK_EQ(first_key("https://www.instagram.com/p/ABC123xyz/"), "Instagram");
        CHECK_EQ(first_key("https://www.instagram.com/alice/reel/ABC123xyz/"),
                 "Instagram");
        CHECK_EQ(first_key("https://www.instagram.com/reels/audio/12345"), "");
        CHECK_EQ(first_key("https://www.instagram.com/share/p/ABC123xyz/"), "");
        CHECK_EQ(first_key("https://www.instagram.com/stories/alice"),
                 "InstagramStory");
        CHECK_EQ(first_key("https://instagram.com/explore/tags/lolcats"),
                 "InstagramTag");
        CHECK_EQ(first_key("https://instagram.com/porsche"), "InstagramUser");
        CHECK_EQ(first_key("instagram://media?id=482584233761418119"),
                 "InstagramIOS");
        CHECK_EQ(first_key("https://vk.com/video-77521_162222515"), "VK");
        CHECK_EQ(first_key("https://vk.com/video/@mobidevices?z=video-1_2"), "VK");
        CHECK_EQ(first_key("https://vk.com/video/@mobidevices"), "VKUserVideos");
        CHECK_EQ(first_key("https://vkvideo.ru/playlist/-204353299_426"),
                 "VKUserVideos");
        CHECK_EQ(first_key("https://vk.com/wall-23538238_35"), "VKWallPost");
        CHECK_EQ(first_key("https://vkplay.live/zitsmann/record/"
                           "f5e6e3b5-dc52-4d14-965d-0680dd2882da"),
                 "VKPlay");
        CHECK_EQ(first_key("https://vkplay.live/bayda"), "VKPlayLive");
    }

    // ---- pornhub ----
    {
        reset_state();
        auto info = extract_url(
            "https://www.pornhub.com/view_video.php?viewkey=ph123abc", ctx);
        CHECK_EQ(strf(info, "id"), "ph123abc");
        CHECK_EQ(strf(info, "title"), "PH Title & More");
        CHECK_EQ(strf(info, "uploader"), "Alice & Bob");
        CHECK_EQ(strf(info, "uploader_id"), "modeluser");
        CHECK_EQ(strf(info, "upload_date"), "20230102");
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/ph/thumb.jpg");
        CHECK_NEAR(numf(info, "duration"), 361, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 1234567, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 12345, 0.001);
        CHECK_NEAR(numf(info, "dislike_count"), 678, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 1234, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 18, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1672628645, 0.001);
        CHECK_EQ(arr_size(info, "tags"), 2);
        CHECK_EQ(arr_str(info, "tags", 0), "Tag One");
        CHECK_EQ(arr_str(info, "categories", 0), "Category One");
        CHECK_EQ(arr_str(info, "cast", 0), "Star One");
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/ph/ld-thumb.jpg");
        CHECK_EQ(subs_size(info, "en"), 1);
        // 720p + get_media(480p + dash x2) + hls x2 + downloadBtn 360p
        CHECK_EQ(arr_size(info, "formats"), 7);
        CHECK_EQ(fmt_id(info, 0), "720p");
        CHECK_EQ(fmt_id(info, 1), "480p");
        CHECK_EQ(fmt_id(info, 2), "dash-v720");
        CHECK_EQ(fmt_id(info, 3), "dash-v360");
        CHECK_EQ(fmt_id(info, 4), "hls-800");
        CHECK_EQ(fmt_id(info, 5), "hls-2500");
        CHECK_EQ(fmt_id(info, 6), "360p");
        const Value* headers = info.find("http_headers");
        CHECK(headers && headers->is_object());
        CHECK_EQ(headers ? strf(*headers, "Origin") : "",
                 "https://www.pornhub.com");
    }
    {
        reset_state();
        std::string msg = error_msg([&] {
            return extract_url(
                "https://www.pornhub.com/view_video.php?viewkey=removed1", ctx);
        });
        CHECK_EQ(msg,
                 "PornHub said: This video has been removed by the uploader.");
        reset_state();
        msg = error_msg([&] {
            return extract_url(
                "https://www.pornhub.com/view_video.php?viewkey=geo123", ctx);
        });
        CHECK_EQ(msg, "This video is not available from your location due to "
                      "geo restriction");
        reset_state();
        msg = error_msg([&] {
            return extract_url(
                "https://www.pornhub.com/view_video.php?viewkey=locked1", ctx);
        });
        CHECK_EQ(msg, "Video locked1 is locked");
    }
    {
        reset_state();
        auto info = extract_url(
            "https://www.pornhub.com/view_video.php?viewkey=js123", ctx);
        CHECK_EQ(strf(info, "title"), "JS Title");
        CHECK_EQ(arr_size(info, "formats"), 4);
        CHECK_EQ(fmt_url(info, 0),
                 "https://cdn.example.com/ph/concat_480p_900K.mp4");
        CHECK_EQ(fmt_id(info, 1), "360p");
        CHECK_EQ(fmt_id(info, 2), "720p");
        CHECK_EQ(fmt_id(info, 3), "");
        CHECK_EQ(fmt_url(info, 3), "https://cdn.example.com/ph/dl2.mp4");
    }
    {
        reset_state();
        auto info = extract_url(
            "https://www.pornhub.com/view_video.php?viewkey=tv123", ctx);
        CHECK_EQ(strf(info, "title"), "TV Title");
        CHECK_EQ(arr_size(info, "formats"), 1);
        CHECK_EQ(fmt_id(info, 0), "360p");
    }
    {
        reset_state();
        auto info = extract_url("https://www.pornhub.com/model/zoe_ph", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "id"), "zoe_ph");
        CHECK_EQ(strf(info, "ie_key"), "PornHubPagedVideoList");
        CHECK_EQ(strf(info, "url"),
                 "https://www.pornhub.com/model/zoe_ph/videos");
        auto info2 =
            extract_url("https://www.pornhub.com/model/zoe_ph?page=3", ctx);
        CHECK_EQ(strf(info2, "url"),
                 "https://www.pornhub.com/model/zoe_ph/videos?page=3");
    }
    {
        reset_state();
        auto info =
            extract_url("https://www.pornhub.com/model/pageduser/videos", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "model/pageduser/videos");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "title"), "Title A");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "http://www.pornhub.com/view_video.php?viewkey=abc123");
        CHECK_EQ(entry_str(info, 1, "title"), "Title B");
        CHECK_EQ(entry_str(info, 2, "title"), "Title C");
        CHECK_EQ(entry_str(info, 2, "ie_key"), "PornHub");
    }
    {
        reset_state();
        auto info =
            extract_url("https://www.pornhub.com/model/fallback/videos", ctx);
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "title"), "Fallback Title");
        reset_state();
        auto info2 =
            extract_url("https://www.pornhub.com/channels/breakchan/videos", ctx);
        CHECK_EQ(strf(info2, "id"), "channels/breakchan/videos");
        CHECK_EQ(arr_size(info2, "entries"), 1);
        CHECK_EQ(entry_str(info2, 0, "title"), "Break Title");
    }
    {
        reset_state();
        auto info = extract_url("https://www.pornhub.com/playlist/44121572", ctx);
        CHECK_EQ(strf(info, "id"), "44121572");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "title"), "Playlist One");
        CHECK_EQ(entry_str(info, 2, "title"), "Playlist Three");
        reset_state();
        auto info2 = extract_url(
            "https://www.pornhub.com/pornstar/upstar/videos/upload", ctx);
        CHECK_EQ(strf(info2, "id"), "upstar");
        CHECK_EQ(arr_size(info2, "entries"), 1);
        CHECK_EQ(entry_str(info2, 0, "title"), "Upload Title");
    }

    // ---- instagram ----
    {
        reset_state();
        auto info = extract_url("instagram://media?id=482584233761418119", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "id"), "aye83DjauH");
        CHECK_EQ(strf(info, "ie_key"), "Instagram");
        CHECK_EQ(strf(info, "url"), "http://instagram.com/tv/aye83DjauH");
    }
    {
        reset_state("post");
        auto info = extract_url("https://www.instagram.com/p/ABC123xyz/", ctx);
        CHECK_EQ(strf(info, "id"), "EYtU8irrA");
        CHECK_EQ(strf(info, "title"), "Product Title");
        CHECK_EQ(strf(info, "description"), "Caption text");
        CHECK_EQ(strf(info, "channel"), "alice");
        CHECK_EQ(strf(info, "uploader"), "Alice A");
        CHECK_EQ(strf(info, "uploader_id"), "999");
        CHECK_NEAR(numf(info, "timestamp"), 1700000000, 0.001);
        CHECK_NEAR(numf(info, "duration"), 12.5, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 1000, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 200, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 30, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 4);
        CHECK_EQ(fmt_id(info, 0), "v720");
        CHECK_NEAR(fmt_num(info, 0, "width"), 1280, 0.001);
        CHECK_EQ(strf(fmt_at(info, 0), "vcodec"), "avc1.64001f");
        CHECK_EQ(strf(fmt_at(info, 0), "acodec"), "none");
        CHECK_EQ(fmt_url(info, 1), "https://cdn.example.com/ig/v360.mp4");
        CHECK_NEAR(fmt_num(info, 1, "width"), 640, 0.001);
        CHECK_EQ(fmt_id(info, 2), "dash-v720");
        CHECK_EQ(fmt_id(info, 3), "dash-v360");
        CHECK_EQ(arr_size(info, "thumbnails"), 2);
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/ig/thumb2.jpg");
        CHECK_EQ(thumb_url(info, 1), "https://cdn.example.com/ig/thumb1.jpg");
        CHECK_EQ(arr_size(info, "comments"), 1);
        const Value* comments = info.find("comments");
        CHECK(comments && comments->is_array());
        if (comments && comments->is_array() && !comments->as_array().empty()) {
            const Value& c = comments->as_array()[0];
            CHECK_EQ(strf(c, "author"), "commenter");
            CHECK_EQ(strf(c, "author_id"), "111");
            CHECK_EQ(strf(c, "text"), "Nice video");
            CHECK_NEAR(numf(c, "like_count"), 5, 0.001);
        }
    }
    {
        reset_state("carousel");
        auto info = extract_url("https://www.instagram.com/p/CAR123xyz/", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "DgkQw-FAN");
        CHECK_EQ(strf(info, "title"), "Post by carol");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "ZQ4STvHH");
        CHECK_EQ(entry_str(info, 0, "title"), "Video by carol");
        CHECK_EQ(entry_str(info, 1, "id"), "yhwkneOO");
        CHECK_NEAR(numf(entry_at(info, 1), "duration"), 6.5, 0.001);
        CHECK_EQ(arr_size(entry_at(info, 0), "comments"), 1);
    }
    {
        reset_state("webpage");
        auto info = extract_url("https://www.instagram.com/p/WEB123xyz/", ctx);
        CHECK_EQ(strf(info, "id"), "EYtU8irrA");
        CHECK_EQ(strf(info, "title"), "Product Title");
        CHECK_EQ(arr_size(info, "comments"), 1);
    }
    {
        reset_state("restricted");
        std::string msg = error_msg([&] {
            return extract_url("https://www.instagram.com/p/RES123xyz/", ctx);
        });
        CHECK(contains(msg, "Restricted Video: Age restricted. Use "
                            "--cookies-from-browser"));
        reset_state("empty");
        msg = error_msg([&] {
            return extract_url("https://www.instagram.com/p/EMP123xyz/", ctx);
        });
        CHECK(contains(msg, "Instagram sent an empty media response."));
        reset_state("noformats");
        msg = error_msg([&] {
            return extract_url("https://www.instagram.com/p/NOF123xyz/", ctx);
        });
        CHECK_EQ(msg, "There is no video in this post");
    }
    {
        reset_state("user");
        auto info = extract_url("https://instagram.com/porsche", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "porsche");
        CHECK_EQ(strf(info, "title"), "porsche");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "id"), "VID1aaa");
        CHECK_EQ(entry_str(info, 0, "url"), "https://instagram.com/p/VID1aaa");
        CHECK_EQ(entry_str(info, 0, "description"), "Caption VID1aaa");
        CHECK_NEAR(numf(entry_at(info, 0), "like_count"), 70, 0.001);
        CHECK_NEAR(numf(entry_at(info, 0), "comment_count"), 7, 0.001);
        CHECK_EQ(entry_str(info, 1, "id"), "VID2bbb");
        const Value* title2 = entry_at(info, 1).find("title");
        CHECK(title2 && title2->is_null());
        CHECK_EQ(entry_str(info, 2, "id"), "VID3ccc");
    }
    {
        reset_state("tag");
        auto info =
            extract_url("https://instagram.com/explore/tags/lolcats", ctx);
        CHECK_EQ(strf(info, "id"), "lolcats");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "id"), "TAG1aaa");
    }
    {
        reset_state();
        auto info = extract_url(
            "https://www.instagram.com/stories/highlights/18090946048123978/",
            ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "18090946048123978");
        CHECK_EQ(strf(info, "title"), "Rare");
        CHECK_EQ(arr_size(info, "entries"), 1);
        CHECK_EQ(entry_str(info, 0, "id"), "CXlRt2aqq");
        CHECK_EQ(entry_str(info, 0, "uploader"), "Alice A");
        CHECK_EQ(entry_str(info, 0, "uploader_id"), "999");
    }
    {
        reset_state();
        auto ctx_noplaylist = ctx_for(
            Value::object({{"noplaylist", Value(true)}}));
        auto info = extract_url(
            "https://www.instagram.com/stories/alice/444444444444444/",
            ctx_noplaylist);
        CHECK_EQ(strf(info, "id"), "BlDhJO8cc");
        CHECK_EQ(strf(info, "title"), "Video by alice");
        CHECK_EQ(arr_size(info, "formats"), 1);
        reset_state();
        auto info2 =
            extract_url("https://www.instagram.com/stories/alice", ctx);
        CHECK_EQ(strf(info2, "_type"), "playlist");
        CHECK_EQ(strf(info2, "title"), "Story by alice");
        CHECK_EQ(arr_size(info2, "entries"), 2);
        CHECK_EQ(entry_str(info2, 1, "id"), "B-UZbirjj");
    }
    {
        reset_state();
        std::string msg = error_msg([&] {
            return extract_url("https://www.instagram.com/stories/highlights",
                               ctx);
        });
        CHECK_EQ(msg, "Input URL is missing a highlight ID");
        reset_state();
        msg = error_msg([&] {
            return extract_url("https://www.instagram.com/stories/nouser", ctx);
        });
        CHECK(contains(msg, "This content is unreachable. Use "
                            "--cookies-from-browser"));
    }

    // ---- vk ----
    {
        reset_state();
        auto info = extract_url("https://vk.com/video-77521_162222515", ctx);
        CHECK_EQ(strf(info, "id"), "-77521_162222515");
        CHECK_EQ(strf(info, "title"), "VK & Title");
        CHECK_EQ(strf(info, "description"), "VK description");
        CHECK_EQ(strf(info, "uploader"), "VK Author");
        CHECK_EQ(strf(info, "uploader_id"), "-12345");
        CHECK_NEAR(numf(info, "duration"), 195, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1360627200, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 1234, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 321, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 45, 0.001);
        CHECK_EQ(strf(info, "thumbnail"),
                 "https://cdn.example.com/vk/thumb.jpg");
        CHECK(!boolf(info, "is_live"));
        CHECK_EQ(arr_size(info, "formats"), 9);
        CHECK_EQ(fmt_id(info, 0), "url720");
        CHECK_NEAR(fmt_num(info, 0, "height"), 720, 0.001);
        CHECK_EQ(fmt_id(info, 2), "cache480");
        CHECK_EQ(fmt_id(info, 3), "extra_data");
        CHECK_EQ(fmt_id(info, 4), "hls-800");
        CHECK_EQ(fmt_id(info, 6), "dash-v720");
        CHECK_EQ(fmt_id(info, 8), "rtmp");
        CHECK_EQ(strf(fmt_at(info, 8), "ext"), "flv");
        CHECK_EQ(subs_size(info, "en"), 2);
        CHECK_EQ(arr_size(info, "chapters"), 2);
        const Value* chapters = info.find("chapters");
        CHECK(chapters && chapters->is_array());
        if (chapters && chapters->is_array() && chapters->as_array().size() == 2) {
            CHECK_EQ(strf(chapters->as_array()[0], "title"), "Intro & start");
            CHECK_NEAR(numf(chapters->as_array()[1], "start_time"), 60, 0.001);
        }
        CHECK_EQ(arr_str(info, "_format_sort_fields", 0), "res");
    }
    {
        reset_state();
        auto info = extract_url(
            "https://vk.com/video_ext.php?oid=-77521&id=162222515&hash=abc",
            ctx);
        CHECK_EQ(strf(info, "id"), "-77521_162222515");
        CHECK_EQ(strf(info, "title"), "VK & Title");
        CHECK_EQ(arr_size(info, "formats"), 9);
        reset_state();
        std::string msg = error_msg([&] {
            return extract_url("https://vk.com/video_ext.php?oid=-555&id=111",
                               ctx);
        });
        CHECK_EQ(msg, "Video -555_111 has been removed from public access "
                      "due to rightholder complaint.");
    }
    {
        reset_state();
        auto info = extract_url("https://vk.com/video-123_456", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "ie_key"), "Youtube");
        CHECK_EQ(strf(info, "url"),
                 "https://www.youtube.com/embed/YE7VzlLtp-4");
        reset_state();
        auto info2 = extract_url("https://vk.com/video-123_789", ctx);
        CHECK_EQ(strf(info2, "url"),
                 "https://rutube.ru/video/embed/abc123def");
    }
    {
        reset_state();
        std::string msg = error_msg(
            [&] { return extract_url("https://vk.com/video-999_111", ctx); });
        CHECK(contains(msg, "This video is only available for registered "
                            "users. Use --cookies"));
        CHECK(contains(msg, "--netrc (vk)"));
        reset_state();
        msg = error_msg(
            [&] { return extract_url("https://vk.com/video-999_222", ctx); });
        CHECK_EQ(msg, "Bad thing");
    }
    {
        reset_state();
        auto info = extract_url("https://vk.com/video/@mobidevices", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "-17892518_all");
        CHECK_EQ(strf(info, "title"), "Channel Title");
        CHECK_EQ(arr_size(info, "entries"), 3);
        CHECK_EQ(entry_str(info, 0, "id"), "-17892518_111");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "VK");
        CHECK_EQ(entry_str(info, 2, "url"),
                 "https://vk.com/video-17892518_333");
        reset_state();
        auto info2 =
            extract_url("https://vkvideo.ru/playlist/-204353299_426", ctx);
        CHECK_EQ(strf(info2, "id"), "-204353299_playlist_426");
        CHECK_EQ(strf(info2, "title"), "Playlist Title");
        CHECK_EQ(arr_size(info2, "entries"), 2);
        CHECK_EQ(entry_str(info2, 1, "id"), "-204353299_555");
    }
    {
        reset_state();
        auto info = extract_url("https://vk.com/wall-23538238_35", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "-23538238_35");
        CHECK_EQ(strf(info, "title"), "Wall Author - Wall post -23538238_35");
        CHECK_EQ(strf(info, "description"), "Wall post text");
        CHECK_EQ(arr_size(info, "entries"), 2);
        CHECK_EQ(entry_str(info, 0, "id"), "222_111");
        CHECK_EQ(entry_str(info, 0, "title"), "The Artist - Song & Dance");
        CHECK_EQ(entry_str(info, 0, "artist"), "The Artist");
        CHECK_EQ(entry_str(info, 0, "track"), "Song & Dance");
        CHECK_NEAR(numf(entry_at(info, 0), "duration"), 370, 0.001);
        CHECK_EQ(arr_size(entry_at(info, 0), "thumbnails"), 2);
        CHECK_EQ(entry_str(info, 1, "url"), "https://vk.com/video-123_456");
        CHECK_EQ(entry_str(info, 1, "ie_key"), "VK");
    }
    {
        reset_state();
        auto info = extract_url("https://vk.com/video/@challenge", ctx);
        CHECK_EQ(strf(info, "id"), "-17892518_all");
        CHECK_EQ(arr_size(info, "entries"), 3);
    }
    {
        reset_state();
        auto info = extract_url(
            "https://vkplay.live/zitsmann/record/"
            "f5e6e3b5-dc52-4d14-965d-0680dd2882da",
            ctx);
        CHECK_EQ(strf(info, "id"), "f5e6e3b5-dc52-4d14-965d-0680dd2882da");
        CHECK_EQ(strf(info, "title"), "Record Title");
        CHECK_EQ(strf(info, "uploader"), "ZitsmanN");
        CHECK_EQ(strf(info, "uploader_id"), "13159830");
        CHECK_NEAR(numf(info, "release_timestamp"), 1683461378, 0.001);
        CHECK_NEAR(numf(info, "duration"), 10608, 0.001);
        CHECK_NEAR(numf(info, "view_count"), 1000, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 50, 0.001);
        CHECK_NEAR(numf(info, "concurrent_view_count"), 5, 0.001);
        CHECK_EQ(arr_str(info, "categories", 0), "Atomic Heart");
        CHECK(!boolf(info, "is_live"));
        CHECK_EQ(arr_size(info, "formats"), 5);
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_id(info, 2), "full_hd");
        CHECK_NEAR(fmt_num(info, 2, "width"), 1920, 0.001);
        CHECK_NEAR(fmt_num(info, 2, "height"), 1080, 0.001);
        CHECK_EQ(fmt_id(info, 3), "dash-v720");
        reset_state();
        auto info2 = extract_url(
            "https://vkplay.live/fallback/record/"
            "f5e6e3b5-dc52-4d14-965d-0680dd2882da",
            ctx);
        CHECK_EQ(strf(info2, "title"), "Record Title");
        CHECK_EQ(arr_size(info2, "formats"), 5);
    }
    {
        reset_state();
        auto info = extract_url("https://vkplay.live/bayda", ctx);
        CHECK_EQ(strf(info, "id"), "f02c321e-427b-408d-b12f-ae34e53e0ea2");
        CHECK_EQ(strf(info, "title"), "Live Title");
        CHECK_EQ(strf(info, "uploader"), "Bayda");
        CHECK_EQ(strf(info, "uploader_id"), "12279401");
        CHECK(boolf(info, "is_live"));
        CHECK_NEAR(numf(info, "concurrent_view_count"), 42, 0.001);
        CHECK_EQ(arr_size(info, "formats"), 3);
        CHECK_EQ(fmt_id(info, 2), "medium");
        CHECK_NEAR(fmt_num(info, 2, "width"), 852, 0.001);
        reset_state();
        std::string msg = error_msg(
            [&] { return extract_url("https://vkplay.live/offline", ctx); });
        CHECK_EQ(msg, "offline: The channel is not currently live");
    }

    return test_finish("test_extractors_group57");
}
