// Tests for src/extractors_group33.cpp (TikTok / CBC, group 33).
// The fetcher serves canned pages, so no real site is contacted.
// Fixtures are the same canned pages/JSON as in
// cpp/scripts/oracle_group33.py; expected values are from the
// oracle output (45 cases: 30 success, 15 expected errors).
#include "extractor_base.hpp"
#include "extractors_group33.hpp"
#include "utils_url.hpp"

#include <functional>
#include <memory>
#include <string>
#include <utility>

#include "test_common.hpp"

using namespace ytdlp;

static const char* kM3u8Master = R"G33(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
)G33";
static const char* kCbcM3u8 = R"G33(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
https://cdn.example.com/cbc/hdntl=exp=123/low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
https://cdn.example.com/cbc/hdntl=exp=123/high.m3u8
)G33";
static const char* kGemM3u8 = R"G33(#EXTM3U
#EXT-X-VERSION:3
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="audio",NAME="Descriptive",LANGUAGE="en",URI="descriptive.m3u8"
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="audio",NAME="English",LANGUAGE="en",DEFAULT=YES,URI="english.m3u8"
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2",AUDIO="audio"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",AUDIO="audio"
high.m3u8
)G33";
static const char* kTtWebPage = R"G33(<html><body><script id="__UNIVERSAL_DATA_FOR_REHYDRATION__" type="application/json">{"__DEFAULT_SCOPE__": {"webapp.video-detail": {"statusCode": 0, "itemInfo": {"itemStruct": {"id": "7300000000000000001", "desc": "A very long TikTok description that goes well beyond seventy-two characters for truncation", "createTime": 1700000000, "author": {"nickname": "Alice A", "secUid": "SECALICE", "uniqueId": "alice", "id": "111"}, "stats": {"playCount": 1000, "diggCount": 200, "shareCount": 30, "commentCount": 40, "collectCount": 50}, "music": {"title": "Song Title", "album": "Album Name", "authorName": "Artist One, Artist Two & Third", "duration": 15, "playUrl": "https://cdn.example.com/tt/audio?mime_type=audio_mpeg"}, "video": {"width": 576, "height": 1024, "duration": 13, "bitrateInfo": [{"PlayAddr": {"UrlKey": "v09044g40000xxxx_bytevc1_720p_2000", "UrlList": ["https://cdn.example.com/tt/720.mp4", "//cdn.example.com/tt/720b.mp4"], "DataSize": 123456}}, {"PlayAddr": {"UrlKey": "v09044g40000yyyy_h264_540p_1000", "UrlList": ["https://cdn.example.com/tt/540.mp4"], "DataSize": 65432}}, {"PlayAddr": {"UrlKey": "v09044g40000zzzz_bytevc2_1080p_4000", "UrlList": ["https://cdn.example.com/tt/1080.mp4"], "DataSize": 999999}}, {"PlayAddr": {"UrlKey": "v09044g40000wwww_h264_720p_2000", "UrlList": ["https://www.tiktok.com/tt/blocked.mp4"], "DataSize": 111}}], "playAddr": [{"src": "https://cdn.example.com/tt/play.mp4"}], "downloadAddr": "https://cdn.example.com/tt/download.mp4", "cover": "https://cdn.example.com/tt/cover.jpg", "dynamicCover": "https://cdn.example.com/tt/dynamic.jpg", "originCover": "https://cdn.example.com/tt/origin.jpg", "subtitleInfos": [{"LanguageCodeName": "en", "Format": "webvtt", "Url": "https://cdn.example.com/tt/en.vtt"}, {"LanguageCodeName": "fr", "Format": "srt", "Url": "https://cdn.example.com/tt/fr.srt"}, {"LanguageCodeName": "en", "Format": "creator_caption", "Url": "https://cdn.example.com/tt/en.json"}]}, "thumbnail": "https://cdn.example.com/tt/thumb.jpg"}}}}}</script></body></html>)G33";
static const char* kTtPrivatePage = R"G33(<html><body><script id="__UNIVERSAL_DATA_FOR_REHYDRATION__" type="application/json">{"__DEFAULT_SCOPE__": {"webapp.video-detail": {"statusCode": 10216, "itemInfo": {"itemStruct": {}}}}}</script></body></html>)G33";
static const char* kTtBlockedPage = R"G33(<html><body><script id="__UNIVERSAL_DATA_FOR_REHYDRATION__" type="application/json">{"__DEFAULT_SCOPE__": {"webapp.video-detail": {"statusCode": 10204, "itemInfo": {"itemStruct": {}}}}}</script></body></html>)G33";
static const char* kTtClassifiedPage = R"G33(<html><body><script id="__UNIVERSAL_DATA_FOR_REHYDRATION__" type="application/json">{"__DEFAULT_SCOPE__": {"webapp.video-detail": {"statusCode": 0, "itemInfo": {"itemStruct": {"id": "7300000000000000007", "isContentClassified": true}}}}}</script></body></html>)G33";
static const char* kTtCarolVideoPage = R"G33(<html><body><script id="__UNIVERSAL_DATA_FOR_REHYDRATION__" type="application/json">{"__DEFAULT_SCOPE__": {"webapp.video-detail": {"statusCode": 0, "itemInfo": {"itemStruct": {"id": "7300000000000000009", "desc": "Carol video", "createTime": 1700000100, "author": {"nickname": "Carol C", "secUid": "SECCAROL", "uniqueId": "carol", "id": "333"}, "video": {"width": 576, "height": 1024, "duration": 9}}}}}}</script></body></html>)G33";
static const char* kTtUserPage = R"G33(<html><body><script id="__UNIVERSAL_DATA_FOR_REHYDRATION__" type="application/json">{"__DEFAULT_SCOPE__": {"webapp.user-detail": {"statusCode": 0, "userInfo": {"user": {"secUid": "SECALICE", "roomId": "12345"}, "stats": {"videoCount": 2}, "itemList": [{}]}}}}</script></body></html>)G33";
static const char* kTtUserPrivatePage = R"G33(<html><body><script id="__UNIVERSAL_DATA_FOR_REHYDRATION__" type="application/json">{"__DEFAULT_SCOPE__": {"webapp.user-detail": {"statusCode": 10222, "userInfo": {"user": {"secUid": "", "roomId": "12345"}, "stats": {"videoCount": 0}, "itemList": [{}]}}}}</script></body></html>)G33";
static const char* kTtUserEmptyPage = R"G33(<html><body><script id="__UNIVERSAL_DATA_FOR_REHYDRATION__" type="application/json">{"__DEFAULT_SCOPE__": {"webapp.user-detail": {"statusCode": 0, "userInfo": {"user": {"secUid": "SECEMPTY", "roomId": "12345"}, "stats": {"videoCount": 0}, "itemList": [{}]}}}}</script></body></html>)G33";
static const char* kTtUserCarolPage = R"G33(<html><body>no universal data</body></html>)G33";
static const char* kTtEmbedPage = R"G33(<html><body><script id="__FRONTITY_CONNECT_STATE__" type="application/json">{"source": {"data": {"/embed/@carol": {"videoList": [{"id": "7300000000000000009"}]}}}}</script></body></html>)G33";
static const char* kTtFrankPage = R"G33(<html><body><script id="__UNIVERSAL_DATA_FOR_REHYDRATION__" type="application/json">{"__DEFAULT_SCOPE__": {"webapp.user-detail": {"statusCode": 0, "userInfo": {"user": {"secUid": "", "roomId": ""}, "stats": {"videoCount": 1}, "itemList": [{}]}}}}</script></body></html>)G33";
static const char* kTtItemList = R"G33({"itemList": [{"id": "7300000000000000002", "desc": "Second video", "createTime": 1700000200, "author": {"nickname": "Alice A", "secUid": "SECALICE", "uniqueId": "alice", "id": "111"}, "stats": {"playCount": 10, "diggCount": 2}, "music": {"title": "Entry Song", "authorName": "Entry Artist", "duration": 12}, "video": {"width": 576, "height": 1024, "duration": 12, "cover": "https://cdn.example.com/tt/entry-cover.jpg"}}, {"id": "7300000000000000003", "desc": "Third video", "createTime": 1700000200, "author": {"nickname": "Alice A", "secUid": "SECALICE", "uniqueId": "alice", "id": "111"}, "stats": {"playCount": 10, "diggCount": 2}, "music": {"title": "Entry Song", "authorName": "Entry Artist", "duration": 12}, "video": {"width": 576, "height": 1024, "duration": 12, "cover": "https://cdn.example.com/tt/entry-cover.jpg"}}, {"id": "7300000000000000002", "desc": "Second video", "createTime": 1700000200, "author": {"nickname": "Alice A", "secUid": "SECALICE", "uniqueId": "alice", "id": "111"}, "stats": {"playCount": 10, "diggCount": 2}, "music": {"title": "Entry Song", "authorName": "Entry Artist", "duration": 12}, "video": {"width": 576, "height": 1024, "duration": 12, "cover": "https://cdn.example.com/tt/entry-cover.jpg"}}], "hasMorePrevious": false})G33";
static const char* kTtItemListSecuid = R"G33({"itemList": [{"id": "7300000000000000004", "desc": "Secuid video", "createTime": 1700000200, "author": {"nickname": "Alice A", "secUid": "SECALICE", "uniqueId": "alice", "id": "111"}, "stats": {"playCount": 10, "diggCount": 2}, "music": {"title": "Entry Song", "authorName": "Entry Artist", "duration": 12}, "video": {"width": 576, "height": 1024, "duration": 12, "cover": "https://cdn.example.com/tt/entry-cover.jpg"}}], "hasMorePrevious": false})G33";
static const char* kTtItemListCarol = R"G33({"itemList": [{"id": "7300000000000000009", "desc": "Carol video", "createTime": 1700000200, "author": {"nickname": "Alice A", "secUid": "SECALICE", "uniqueId": "alice", "id": "111"}, "stats": {"playCount": 10, "diggCount": 2}, "music": {"title": "Entry Song", "authorName": "Entry Artist", "duration": 12}, "video": {"width": 576, "height": 1024, "duration": 12, "cover": "https://cdn.example.com/tt/entry-cover.jpg"}}], "hasMorePrevious": false})G33";
static const char* kTtItemListEmpty = R"G33({"itemList": [], "hasMorePrevious": true})G33";
static const char* kTtCollection1 = R"G33({"itemList": [{"id": "7300000000000000005", "desc": "Collection one", "createTime": 1700000200, "author": {"nickname": "Alice A", "secUid": "SECALICE", "uniqueId": "alice", "id": "111"}, "stats": {"playCount": 10, "diggCount": 2}, "music": {"title": "Entry Song", "authorName": "Entry Artist", "duration": 12}, "video": {"width": 576, "height": 1024, "duration": 12, "cover": "https://cdn.example.com/tt/entry-cover.jpg"}}], "hasMore": true})G33";
static const char* kTtCollection2 = R"G33({"itemList": [{"id": "7300000000000000006", "desc": "Collection two", "createTime": 1700000200, "author": {"nickname": "Alice A", "secUid": "SECALICE", "uniqueId": "alice", "id": "111"}, "stats": {"playCount": 10, "diggCount": 2}, "music": {"title": "Entry Song", "authorName": "Entry Artist", "duration": 12}, "video": {"width": 576, "height": 1024, "duration": 12, "cover": "https://cdn.example.com/tt/entry-cover.jpg"}}], "hasMore": false})G33";
static const char* kTtTagPage = R"G33(<html><body><a href="snssdk123://challenge/detail/456">tag</a></body></html>)G33";
static const char* kTtAwemeDetail = R"G33({"aweme_details": [{"aweme_id": "7300000000000000010", "desc": "App video description", "create_time": 1700001000, "author": {"unique_id": "bob", "uid": 222, "nickname": "Bob B", "sec_uid": "SECBOB"}, "statistics": {"play_count": 5000, "digg_count": 600, "share_count": 70, "comment_count": 80, "collect_count": 90}, "music": {"title": "original sound - bob", "is_original_sound": true, "owner_handle": "bob", "album": "", "author": "Bob", "duration": 20, "matched_song": {"title": "Real Song", "author": "Singer A & Singer B"}}, "hybrid_label": [{"text": "Followers only"}], "video": {"width": 576, "height": 1024, "duration": 13000, "is_h265": 1, "play_addr": {"url_key": "v09044g40000aaaa_h264_720p_1500", "url_list": ["https://cdn.example.com/tt/app-play.mp4", "https://api16-normal-c-useast1a.tiktokv.com/aweme/v1/play/?video_id=x"], "data_size": 222222, "width": 405, "height": 720}, "download_addr": {"url_key": "v09044g40000bbbb_h264_540p_800", "url_list": ["https://cdn.example.com/tt/app-download.mp4"], "data_size": 111111, "width": 576, "height": 1024, "duration": 12000}, "play_addr_h264": {"url_key": "v09044g40000cccc_h264_540p_900", "url_list": ["https://cdn.example.com/tt/app-h264.mp4"], "data_size": 100000, "width": 304, "height": 540}, "play_addr_bytevc1": {"url_key": "v09044g40000dddd_bytevc1_720p_1600", "url_list": ["https://cdn.example.com/tt/app-bytevc1.mp4"], "data_size": 200000, "width": 405, "height": 720}, "bit_rate": [{"gear_name": "720p", "bit_rate": 2000000, "FPS": 30, "is_bytevc1": 1, "play_addr": {"url_key": "v09044g40000eeee_bytevc1_720p_2000", "url_list": ["https://cdn.example.com/tt/app-720.mp4"], "data_size": 300000, "width": 405, "height": 720}}, {"gear_name": "540p", "bit_rate": 1000000, "FPS": 30, "play_addr": {"url_key": "v09044g40000ffff_h264_540p_1000", "url_list": ["https://cdn.example.com/tt/app-540.mp4"], "data_size": 150000, "width": 304, "height": 540}}], "cover": {"url_list": ["https://cdn.example.com/tt/app-cover.jpg"]}, "origin_cover": {"url_list": ["https://cdn.example.com/tt/app-origin.jpg"]}, "dynamic_cover": {"url_list": ["https://cdn.example.com/tt/app-dynamic.jpg"]}}, "interaction_stickers": [{"auto_video_caption_info": {"auto_captions": [{"language": "en", "url": {"url_list": ["https://cdn.example.com/tt/captions.json"]}}]}}]}]})G33";
static const char* kTtAwemeList = R"G33({"aweme_list": [{"aweme_id": "7300000000000000010", "desc": "App video description", "create_time": 1700001000, "author": {"unique_id": "bob", "uid": 222, "nickname": "Bob B", "sec_uid": "SECBOB"}, "statistics": {"play_count": 5000, "digg_count": 600, "share_count": 70, "comment_count": 80, "collect_count": 90}, "music": {"title": "original sound - bob", "is_original_sound": true, "owner_handle": "bob", "album": "", "author": "Bob", "duration": 20, "matched_song": {"title": "Real Song", "author": "Singer A & Singer B"}}, "hybrid_label": [{"text": "Followers only"}], "video": {"width": 576, "height": 1024, "duration": 13000, "is_h265": 1, "play_addr": {"url_key": "v09044g40000aaaa_h264_720p_1500", "url_list": ["https://cdn.example.com/tt/app-play.mp4", "https://api16-normal-c-useast1a.tiktokv.com/aweme/v1/play/?video_id=x"], "data_size": 222222, "width": 405, "height": 720}, "download_addr": {"url_key": "v09044g40000bbbb_h264_540p_800", "url_list": ["https://cdn.example.com/tt/app-download.mp4"], "data_size": 111111, "width": 576, "height": 1024, "duration": 12000}, "play_addr_h264": {"url_key": "v09044g40000cccc_h264_540p_900", "url_list": ["https://cdn.example.com/tt/app-h264.mp4"], "data_size": 100000, "width": 304, "height": 540}, "play_addr_bytevc1": {"url_key": "v09044g40000dddd_bytevc1_720p_1600", "url_list": ["https://cdn.example.com/tt/app-bytevc1.mp4"], "data_size": 200000, "width": 405, "height": 720}, "bit_rate": [{"gear_name": "720p", "bit_rate": 2000000, "FPS": 30, "is_bytevc1": 1, "play_addr": {"url_key": "v09044g40000eeee_bytevc1_720p_2000", "url_list": ["https://cdn.example.com/tt/app-720.mp4"], "data_size": 300000, "width": 405, "height": 720}}, {"gear_name": "540p", "bit_rate": 1000000, "FPS": 30, "play_addr": {"url_key": "v09044g40000ffff_h264_540p_1000", "url_list": ["https://cdn.example.com/tt/app-540.mp4"], "data_size": 150000, "width": 304, "height": 540}}], "cover": {"url_list": ["https://cdn.example.com/tt/app-cover.jpg"]}, "origin_cover": {"url_list": ["https://cdn.example.com/tt/app-origin.jpg"]}, "dynamic_cover": {"url_list": ["https://cdn.example.com/tt/app-dynamic.jpg"]}}, "interaction_stickers": [{"auto_video_caption_info": {"auto_captions": [{"language": "en", "url": {"url_list": ["https://cdn.example.com/tt/captions.json"]}}]}}]}], "has_more": 0, "cursor": 20})G33";
static const char* kTtCaptions = R"G33({"utterances": [{"start_time": 0, "end_time": 1500, "text": "Hello world"}, {"start_time": 1500, "end_time": 3000, "text": ""}, {"start_time": 3000, "end_time": 4250, "text": "Second line"}]})G33";
static const char* kDouyinDetail = R"G33({"aweme_detail": {"aweme_id": "7300000000000000020", "desc": "Douyin video", "create_time": 1700002000, "author": {"unique_id": "douyinuser", "uid": "444", "nickname": "Douyin User", "sec_uid": "SECDOUYIN"}, "statistics": {"play_count": 900, "digg_count": 90}, "music": {"title": "Douyin Song", "author": "Douyin Artist", "album": "Douyin Album", "duration": 18}, "video": {"width": 720, "height": 1280, "duration": 18000, "play_addr": {"url_key": "v09044g40000gggg_h264_720p_1800", "url_list": ["https://cdn.example.com/dy/play.mp4"], "data_size": 400000, "width": 405, "height": 720}, "cover": {"url_list": ["https://cdn.example.com/dy/cover.jpg"]}, "cla_info": {"caption_infos": [{"lang": "zh", "Format": "webvtt", "url": "https://cdn.example.com/dy/zh.vtt"}, {"lang": "en", "Format": "srt", "url": "https://cdn.example.com/dy/en.srt"}]}}}})G33";
static const char* kTtLiveInfo = R"G33({"data": {"status": 2, "title": "Live Title", "user_count": 42, "ownerInfo": {"uniqueId": "alice", "id": 111, "nickname": "Alice A"}, "stream_url": {"live_core_sdk_data": {"pull_data": {"stream_data": "{\"data\": {\"FULL_HD1\": {\"main\": {\"flv\": \"https://cdn.example.com/tt/live-full.flv\", \"hls\": \"https://cdn.example.com/tt/live-full.m3u8\", \"sdk_params\": \"{\\\"VCodec\\\": \\\"h264\\\", \\\"vbitrate\\\": 3000000, \\\"resolution\\\": \\\"1920x1080\\\"}\"}}, \"sd\": {\"main\": {\"flv\": \"https://cdn.example.com/tt/live-sd.flv\", \"hls\": \"https://cdn.example.com/tt/live-sd.m3u8\", \"sdk_params\": \"{\\\"VCodec\\\": \\\"h264\\\", \\\"vbitrate\\\": 800000, \\\"resolution\\\": \\\"640x360\\\"}\"}}}}"}}, "hls_pull_url": "https://cdn.example.com/tt/live-pull.m3u8", "hls_pull_url_params": "{\"VCodec\": \"h264\"}", "rtmp_pull_url": "https://cdn.example.com/tt/live-pull.flv", "flv_pull_url": {"FULL_HD1": "https://cdn.example.com/tt/pull-full.flv", "SD1": "https://cdn.example.com/tt/pull-sd.flv"}, "flv_pull_url_params": {"FULL_HD1": "{\"VCodec\": \"h265\"}", "SD1": "{\"VCodec\": \"h264\"}"}}}})G33";
static const char* kTtLiveGuestInfo = R"G33({"data": {"status": 2, "title": "Guest Live", "user_count": 7, "stream_url": {"live_core_sdk_data": {"pull_data": {"stream_data": "{\"data\": {\"sd\": {\"main\": {\"flv\": \"https://cdn.example.com/tt/guest.flv\", \"sdk_params\": \"{\\\"VCodec\\\": \\\"h264\\\", \\\"vbitrate\\\": 500000, \\\"resolution\\\": \\\"640x360\\\"}\"}}}}"}}}}})G33";
static const char* kTtLiveFallback = R"G33({"LiveRoomInfo": {"status": 2, "title": "Fallback Title", "liveUrl": "https://cdn.example.com/tt/fallback.m3u8", "owner": {"display_id": "erin"}}})G33";
static const char* kTtLiveEnded = R"G33({"data": {"status": 4}})G33";
static const char* kTtSigiLive777 = R"G33(<html><body><script id="SIGI_STATE" type="application/json">{"LiveRoom": {"liveRoomUserInfo": {"user": {"roomId": "777", "uniqueId": "erin"}}}}</script></body></html>)G33";
static const char* kTtSigiEmpty = R"G33(<html><body><script id="SIGI_STATE" type="application/json">{}</script></body></html>)G33";
static const char* kCbcArticlePage = R"G33(<html><head><meta property="og:title" content="Article Title | CBC News"><meta property="og:description" content="Article description."></head><body><script>window.__INITIAL_STATE__ = {detail: {content: {body: [{content: [{type: "polopoly_media", content: {sourceId: "555"}}]}]}}, app: {contentId: "666"}};</script><script>CBC.APP.Caffeine.initInstance({"mediaId": "111"});</script><script>CBC.APP.Caffeine.initInstance({"clipId": "clip222"});</script><iframe src="https://www.cbc.ca/i/caffeine/syndicate/?mediaId=333"></iframe><div id="player-444"></div><script>var x = {"guid": "333"};</script></body></html>)G33";
static const char* kCbcArticlePage2 = R"G33(<html><head><title>Second Article - CBC</title></head><body><script>CBC.APP.Caffeine.initInstance({"clipId": "clip999"});</script></body></html>)G33";
static const char* kCbcTpfeed = R"G33({"entries": [{"guid": "777"}]})G33";
static const char* kCbcTpFeed = R"G33({"entries": [{"id": "http://feed.example.com/media/888"}]})G33";
static const char* kCbcPlayerPage = R"G33(<html><body><script>window.__INITIAL_STATE__ = {"video": {"currentClip": {"title": "Clip Title", "description": "  Clip description.  ", "image": {"url": "https://cdn.example.com/cbc/thumb.jpg?width=640"}, "publishedAt": 1700000000000, "showName": "Show Name", "tags": [{"name": "news"}, {"name": "canada"}], "categories": [{"name": "News"}], "media": {"streamType": "OnDemand", "clipType": "video", "season": 2, "duration": 308.5, "region": "CA", "genre": ["News", "Politics"], "textTracks": [{"src": "https://cdn.example.com/cbc/en.vtt", "language": "en", "label": "English"}, {"src": "https://cdn.example.com/cbc/fr.vtt", "language": "fr", "label": "French"}], "chapters": [{"startTime": 0, "endTime": 60000, "name": "Intro"}, {"startTime": 60000, "endTime": 120000, "name": "Main"}], "assets": [{"key": "https://cdn.example.com/cbc/asset-hls.json", "type": "medianet"}, {"key": "https://cdn.example.com/cbc/asset-audio.json", "type": "medianet"}, {"key": "https://cdn.example.com/cbc/asset-other.json", "type": "other"}, {"key": "not a url", "type": "medianet"}]}}}};</script></body></html>)G33";
static const char* kCbcPlayerLivePage = R"G33(<html><body><script>window.__INITIAL_STATE__ = {"video": {"currentClip": {"title": "Live Clip", "description": "Live description.", "media": {"streamType": "Live", "clipType": "live", "duration": 999, "chapters": [{"startTime": 0, "name": "Only"}], "assets": [{"key": "https://cdn.example.com/cbc/asset-live.json", "type": "medianet"}]}}}};</script></body></html>)G33";
static const char* kCbcPlayerTpPage = R"G33(<html><body><script>window.__INITIAL_STATE__ = {"video": {"currentClip": {"title": "TP Clip", "mediaId": "999888", "media": {"assets": []}}}};</script></body></html>)G33";
static const char* kCbcAssetHls = R"G33({"url": "https://cdn.example.com/cbc/master.m3u8", "params": [{"name": "contentType", "value": "application/x-mpegURL"}, {"name": "mediaType", "value": "video"}]})G33";
static const char* kCbcAssetAudio = R"G33({"url": "https://cdn.example.com/cbc/audio.mp3", "params": [{"name": "contentType", "value": "audio/mpeg"}, {"name": "mediaType", "value": "audio"}]})G33";
static const char* kCbcAssetLive = R"G33({"url": "https://cdn.example.com/cbc/live.m3u8", "params": [{"name": "contentType", "value": "application/x-mpegURL"}]})G33";
static const char* kCbcPlayerPlaylistPage = R"G33(<html><body><script>window.__INITIAL_STATE__ = {"video": {"clipsByCategory": {"News/Top": {"items": [{"id": 111}, {"id": 222}]}, "Other": {"items": [{"id": 333}]}}}};</script></body></html>)G33";
static const char* kGemShow = R"G33({"title": "My Show", "structuredMetadata": {"partofSeason": {"seasonNumber": 1}, "genre": ["Drama", "Comedy"]}, "content": [{"lineups": [{"seasonNumber": 1, "title": "Season 1", "items": [{"url": "my-show/s01e02", "idMedia": "media123", "title": "2. Episode Title", "description": "Episode description.", "images": {"card": {"url": "https://cdn.example.com/gem/card.jpg?width=640"}}, "episodeNumber": 2, "metadata": {"duration": 1800, "airDate": "2024-01-02T03:04:05Z", "availabilityDate": "2024-01-01T00:00:00Z", "rating": "C14"}}, {"url": "my-show/s01e03", "idMedia": "media123", "title": "3. Next Episode", "description": "Episode description.", "images": {"card": {"url": "https://cdn.example.com/gem/card.jpg?width=640"}}, "episodeNumber": 3, "metadata": {"duration": 1800, "airDate": "2024-01-02T03:04:05Z", "availabilityDate": "2024-01-01T00:00:00Z", "rating": "C14"}}]}]}]})G33";
static const char* kGemOlympicsShow = R"G33({"title": "Olympics", "content": [{"lineups": [{"items": [{"formattedIdMedia": "12345", "type": "Replay", "title": "Olympic Replay", "description": "Replay description.", "images": {"card": {"url": "https://cdn.example.com/gem/olympics.jpg"}}, "metadata": {"replay": {"duration": 3600, "airDate": "2024-08-01T10:00:00Z"}}}, {"formattedIdMedia": "67890", "type": "LiveEvent", "title": "Olympic Live", "description": "Live description.", "images": {"card": {"url": "https://cdn.example.com/gem/olympics-live.jpg"}}, "metadata": {"live": {"startDate": "2999-01-01T00:00:00Z"}}}]}]}]})G33";
static const char* kGemShowGeo = R"G33({"title": "My Show", "structuredMetadata": {"partofSeason": {"seasonNumber": 1}, "genre": ["Drama", "Comedy"]}, "content": [{"lineups": [{"items": [{"url": "geo-show/s01e01", "idMedia": "geo123", "title": "2. Episode Title", "description": "Episode description.", "images": {"card": {"url": "https://cdn.example.com/gem/card.jpg?width=640"}}, "episodeNumber": 2, "metadata": {"duration": 1800, "airDate": "2024-01-02T03:04:05Z", "availabilityDate": "2024-01-01T00:00:00Z", "rating": "C14"}}]}]}]})G33";
static const char* kGemShowLogin = R"G33({"title": "My Show", "structuredMetadata": {"partofSeason": {"seasonNumber": 1}, "genre": ["Drama", "Comedy"]}, "content": [{"lineups": [{"items": [{"url": "login-show/s01e01", "idMedia": "login123", "title": "2. Episode Title", "description": "Episode description.", "images": {"card": {"url": "https://cdn.example.com/gem/card.jpg?width=640"}}, "episodeNumber": 2, "metadata": {"duration": 1800, "airDate": "2024-01-02T03:04:05Z", "availabilityDate": "2024-01-01T00:00:00Z", "rating": "C14"}}]}]}]})G33";
static const char* kGemShowErr = R"G33({"title": "My Show", "structuredMetadata": {"partofSeason": {"seasonNumber": 1}, "genre": ["Drama", "Comedy"]}, "content": [{"lineups": [{"items": [{"url": "err-show/s01e01", "idMedia": "err123", "title": "2. Episode Title", "description": "Episode description.", "images": {"card": {"url": "https://cdn.example.com/gem/card.jpg?width=640"}}, "episodeNumber": 2, "metadata": {"duration": 1800, "airDate": "2024-01-02T03:04:05Z", "availabilityDate": "2024-01-01T00:00:00Z", "rating": "C14"}}]}]}]})G33";
static const char* kGemMediaOk = R"G33({"errorCode": 0, "url": "https://cdn.example.com/gem/master.m3u8"})G33";
static const char* kGemMediaGeo = R"G33({"errorCode": 1, "message": "geo blocked"})G33";
static const char* kGemMediaLogin = R"G33({"errorCode": 35, "message": "login required"})G33";
static const char* kGemMediaError = R"G33({"errorCode": 7, "message": "something broke"})G33";
static const char* kGemContentStandalone = R"G33(<html><body><script id="__NEXT_DATA__" type="application/json">{"props": {"pageProps": {"data": {"contentType": "Standalone", "header": {"cta": {"media": {"url": "media/my-show/s01e01"}}}}}}}</script></body></html>)G33";
static const char* kGemContentOlympics = R"G33(<html><body><script id="__NEXT_DATA__" type="application/json">{"props": {"pageProps": {"data": {"contentType": "Standalone", "header": {"cta": {"media": {"url": "olympics-12345/s01e12345"}}}}}}}</script></body></html>)G33";
static const char* kGemContentSeason = R"G33(<html><body><script id="__NEXT_DATA__" type="application/json">{"props": {"pageProps": {"data": {"contentType": "Season", "content": [{"lineups": [{"url": "my-show/s01"}, {"url": "my-show/s02"}, {"url": "not-a-playlist"}]}]}}}}</script></body></html>)G33";
static const char* kGemLivePage = R"G33(<html><body><script id="__NEXT_DATA__" type="application/json">{"props": {"pageProps": {"data": {"formattedIdMedia": "live123", "isVodEnabled": false, "airDate": "2024-01-02T03:04:05Z", "title": "Gem Live", "description": "Gem live description.", "images": {"card": {"url": "https://cdn.example.com/gem/live.jpg"}}}}}}</script></body></html>)G33";
static const char* kGemLiveFreetvPage = R"G33(<html><body><script id="__NEXT_DATA__" type="application/json">{"props": {"pageProps": {"data": {"freeTv": {"items": [{"key": "222-abc", "formattedIdMedia": "live222", "isVodEnabled": true, "airDate": "2024-01-03T03:04:05Z", "title": "Free TV Replay", "description": "Replay description.", "images": {"card": {"url": "https://cdn.example.com/gem/freetv.jpg"}}}]}}}}}</script></body></html>)G33";
static const char* kGemLiveOfflinePage = R"G33(<html><body><script id="__NEXT_DATA__" type="application/json">{"props": {"pageProps": {"data": {}}}}</script></body></html>)G33";
static const char* kCbcListenApi = R"G33({"data": {"src": "https://cdn.example.com/cbc/episode.mp3", "title": "Podcast Episode", "description": "Episode description.", "releasedAt": 1700000000000, "airdate": 1699900000000, "duration": 1800}})G33";
static const char* kCbcListenPage = R"G33(<html><body><script>window.__PRELOADED_STATE__ = {"podcastDetailData": [{"episodes": [{"clipID": 456, "url": "https://cdn.example.com/cbc/fallback.mp3", "title": "Fallback Episode", "description": "Fallback description.", "releasedAt": 1700001000000, "airdate": 1700000000000, "duration": 900}, {"clipID": 999, "title": "Other Episode"}]}]};</script></body></html>)G33";

static bool starts_with(const std::string& s, const std::string& prefix) {
    return s.rfind(prefix, 0) == 0;
}
static bool contains(const std::string& s, const std::string& sub) {
    return s.find(sub) != std::string::npos;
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
        // tiktok web video pages
        if (starts_with(url, "https://www.tiktok.com/@alice/video/7300000000000000001"))
            return FetchResult{kTtWebPage, url};
        if (starts_with(url, "https://www.tiktok.com/@alice/video/7300000000000000011"))
            return FetchResult{kTtPrivatePage, url};
        if (starts_with(url, "https://www.tiktok.com/@alice/video/7300000000000000012"))
            return FetchResult{kTtBlockedPage, url};
        if (starts_with(url, "https://www.tiktok.com/@alice/video/7300000000000000007"))
            return FetchResult{kTtClassifiedPage, url};
        if (starts_with(url, "https://www.tiktok.com/@carol/video/7300000000000000009"))
            return FetchResult{kTtCarolVideoPage, url};
        // tiktok user pages / embed
        if (starts_with(url, "https://www.tiktok.com/embed/@carol"))
            return FetchResult{kTtEmbedPage, url};
        if (url == "https://www.tiktok.com/@alice") return FetchResult{kTtUserPage, url};
        if (url == "https://www.tiktok.com/@privateuser")
            return FetchResult{kTtUserPrivatePage, url};
        if (url == "https://www.tiktok.com/@emptyuser")
            return FetchResult{kTtUserEmptyPage, url};
        if (url == "https://www.tiktok.com/@carol")
            return FetchResult{kTtUserCarolPage, url};
        if (url == "https://www.tiktok.com/@frank") return FetchResult{kTtFrankPage, url};
        if (starts_with(url, "https://www.tiktok.com/@frank/live"))
            return FetchResult{kTtSigiEmpty, url};
        if (starts_with(url, "https://www.tiktok.com/api/creator/item_list/")) {
            if (contains(url, "secUid=SECALICE")) return FetchResult{kTtItemList, url};
            if (contains(url, "secUid=SECCAROL")) return FetchResult{kTtItemListCarol, url};
            if (contains(url, "secUid=MS4wLjABAAAAaaaa"))
                return FetchResult{kTtItemListSecuid, url};
            return FetchResult{kTtItemListEmpty, url};
        }
        if (starts_with(url, "https://www.tiktok.com/api/collection/item_list/")) {
            if (contains(url, "cursor=30")) return FetchResult{kTtCollection2, url};
            return FetchResult{kTtCollection1, url};
        }
        if (starts_with(url, "https://www.tiktok.com/tag/dance"))
            return FetchResult{kTtTagPage, url};
        // tiktok app api
        if (contains(url, "/aweme/v1/multi/aweme/detail/"))
            return FetchResult{kTtAwemeDetail, url};
        if (contains(url, "/aweme/v1/music/aweme/") ||
            contains(url, "/aweme/v1/sticker/aweme/") ||
            contains(url, "/aweme/v1/challenge/aweme/"))
            return FetchResult{kTtAwemeList, url};
        if (starts_with(url, "https://cdn.example.com/tt/captions.json"))
            return FetchResult{kTtCaptions, url};
        // douyin
        if (starts_with(url, "https://www.douyin.com/aweme/v1/web/aweme/detail/")) {
            if (contains(url, "aweme_id=7300000000000000021"))
                return FetchResult{"{}", url};
            return FetchResult{kDouyinDetail, url};
        }
        // vm.tiktok redirects
        if (starts_with(url, "https://vm.tiktok.com/ZMabc123"))
            return FetchResult{"", "https://www.tiktok.com/@alice/video/7300000000000000001"};
        if (starts_with(url, "https://vm.tiktok.com/ZMloop"))
            return FetchResult{"", "https://vm.tiktok.com/ZMloop"};
        // tiktok live
        if (starts_with(url, "https://webcast.tiktok.com/webcast/room/info")) {
            if (contains(url, "room_id=12345")) return FetchResult{kTtLiveInfo, url};
            if (contains(url, "room_id=777")) return FetchResult{kTtLiveGuestInfo, url};
            return FetchResult{kTtLiveEnded, url};
        }
        if (starts_with(url, "https://www.tiktok.com/api/live/detail/"))
            return FetchResult{kTtLiveFallback, url};
        if (starts_with(url, "https://m.tiktok.com/share/live/999"))
            return FetchResult{kTtSigiEmpty, url};
        if (starts_with(url, "https://m.tiktok.com/share/live/777"))
            return FetchResult{kTtSigiLive777, url};
        // cbc article
        if (starts_with(url, "https://www.cbc.ca/news/canada/article-title-1.123"))
            return FetchResult{kCbcArticlePage, url};
        if (starts_with(url, "https://www.cbc.ca/news/second-article-1.456"))
            return FetchResult{kCbcArticlePage2, url};
        if (starts_with(url, "http://tpfeed.cbc.ca/")) {
            if (contains(url, "clip222")) return FetchResult{kCbcTpfeed, url};
            return FetchResult{"{}", url};
        }
        if (starts_with(url, "http://feed.theplatform.com/"))
            return FetchResult{kCbcTpFeed, url};
        // cbc player
        if (starts_with(url, "https://www.cbc.ca/player/play/123456"))
            return FetchResult{kCbcPlayerPage, url};
        if (starts_with(url, "https://www.cbc.ca/player/play/234567"))
            return FetchResult{kCbcPlayerLivePage, url};
        if (starts_with(url, "https://www.cbc.ca/player/play/345678"))
            return FetchResult{kCbcPlayerTpPage, url};
        if (starts_with(url, "https://cdn.example.com/cbc/asset-hls.json"))
            return FetchResult{kCbcAssetHls, url};
        if (starts_with(url, "https://cdn.example.com/cbc/asset-audio.json"))
            return FetchResult{kCbcAssetAudio, url};
        if (starts_with(url, "https://cdn.example.com/cbc/asset-live.json"))
            return FetchResult{kCbcAssetLive, url};
        if (starts_with(url, "https://cdn.example.com/cbc/master.m3u8"))
            return FetchResult{kCbcM3u8, url};
        if (starts_with(url, "https://cdn.example.com/cbc/live.m3u8"))
            return FetchResult{kM3u8Master, url};
        if (starts_with(url, "https://cdn.example.com/cbc/high.mp4"))
            return FetchResult{"", url};
        if (starts_with(url, "https://www.cbc.ca/player/news"))
            return FetchResult{kCbcPlayerPlaylistPage, url};
        // cbc gem
        if (starts_with(url, "https://services.radio-canada.ca/ott/catalog/v2/gem/show/")) {
            if (contains(url, "olympics-12345")) return FetchResult{kGemOlympicsShow, url};
            if (contains(url, "geo-show")) return FetchResult{kGemShowGeo, url};
            if (contains(url, "login-show")) return FetchResult{kGemShowLogin, url};
            if (contains(url, "err-show")) return FetchResult{kGemShowErr, url};
            return FetchResult{kGemShow, url};
        }
        if (starts_with(url, "https://services.radio-canada.ca/media/validation/v2/")) {
            if (contains(url, "idMedia=geo123")) return FetchResult{kGemMediaGeo, url};
            if (contains(url, "idMedia=login123")) return FetchResult{kGemMediaLogin, url};
            if (contains(url, "idMedia=err123")) return FetchResult{kGemMediaError, url};
            return FetchResult{kGemMediaOk, url};
        }
        if (starts_with(url, "https://cdn.example.com/gem/master.m3u8"))
            return FetchResult{kGemM3u8, url};
        if (starts_with(url, "https://gem.cbc.ca/standalone-show"))
            return FetchResult{kGemContentStandalone, url};
        if (starts_with(url, "https://gem.cbc.ca/olympics-show"))
            return FetchResult{kGemContentOlympics, url};
        if (starts_with(url, "https://gem.cbc.ca/season-show"))
            return FetchResult{kGemContentSeason, url};
        if (starts_with(url, "https://gem.cbc.ca/live/111"))
            return FetchResult{kGemLivePage, url};
        if (starts_with(url, "https://gem.cbc.ca/live/222"))
            return FetchResult{kGemLiveFreetvPage, url};
        if (starts_with(url, "https://gem.cbc.ca/live/333"))
            return FetchResult{kGemLiveOfflinePage, url};
        // cbc listen
        if (starts_with(url, "https://www.cbc.ca/listen/api/v1/clips/123"))
            return FetchResult{kCbcListenApi, url};
        if (starts_with(url, "https://www.cbc.ca/listen/api/v1/clips/456"))
            return FetchResult{"{}", url};
        if (starts_with(url, "https://www.cbc.ca/listen/cbc-podcasts/show/episode/456"))
            return FetchResult{kCbcListenPage, url};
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
    return (f && f->is_number()) ? f->as_number() : -999999;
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
static std::string fmt_str(const Value& info, size_t i, const char* key) {
    const Value* f = getf(info, "formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    return strf(f->as_array()[i], key);
}
static double fmt_num(const Value& info, size_t i, const char* key) {
    const Value* f = getf(info, "formats");
    if (!f || !f->is_array() || i >= f->as_array().size()) return -999999;
    return numf(f->as_array()[i], key);
}
static std::string entry_str(const Value& info, size_t i, const char* key) {
    const Value* e = getf(info, "entries");
    if (!e || !e->is_array() || i >= e->as_array().size()) return std::string("\x01");
    return strf(e->as_array()[i], key);
}
static double entry_num(const Value& info, size_t i, const char* key) {
    const Value* e = getf(info, "entries");
    if (!e || !e->is_array() || i >= e->as_array().size()) return -999999;
    return numf(e->as_array()[i], key);
}
static std::string thumb_url(const Value& info, size_t i) {
    const Value* f = getf(info, "thumbnails");
    if (!f || !f->is_array() || i >= f->as_array().size()) return std::string("\x01");
    return strf(f->as_array()[i], "url");
}
static std::string subs_url(const Value& info, const char* lang, size_t i = 0) {
    const Value* f = getf(info, "subtitles");
    if (!f || !f->is_object()) return std::string("\x01");
    const Value* arr = f->find(lang);
    if (!arr || !arr->is_array() || i >= arr->as_array().size())
        return std::string("\x01");
    return strf(arr->as_array()[i], "url");
}
static std::string subs_str(const Value& info, const char* lang, size_t i,
                            const char* key) {
    const Value* f = getf(info, "subtitles");
    if (!f || !f->is_object()) return std::string("\x01");
    const Value* arr = f->find(lang);
    if (!arr || !arr->is_array() || i >= arr->as_array().size())
        return std::string("\x01");
    return strf(arr->as_array()[i], key);
}
static size_t subs_size(const Value& info, const char* lang) {
    const Value* f = getf(info, "subtitles");
    if (!f || !f->is_object()) return 0;
    const Value* arr = f->find(lang);
    return (arr && arr->is_array()) ? arr->as_array().size() : 0;
}

int main() {
    auto ctx = ctx_for();
    auto ctx_subs = ctx_for(parse_json(R"({"writesubtitles": true})"));
    auto ctx_app = ctx_for(parse_json(
        R"({"extractor_args": {"tiktok": {"app_info": ["iid123/musical_ly/35.1.3/2023501030/1233"]}}})"));
    auto ctx_app_subs = ctx_for(parse_json(
        R"({"writesubtitles": true, "extractor_args": {"tiktok": {"app_info": ["iid123/musical_ly/35.1.3/2023501030/1233"]}}})"));

    // Registration: 18 extractors.
    {
        std::vector<std::shared_ptr<InfoExtractor>> out;
        register_group33_extractors(out);
        CHECK_EQ(out.size(), static_cast<size_t>(18));
        CHECK_EQ(out[0]->ie_key(), "TikTok");
        CHECK_EQ(out[17]->ie_key(), "CBCGemLive");
        CHECK(!out[2]->working());  // TikTokSound _WORKING = False
    }

    // ---- tiktok web ----
    {
        auto info = extract_url(
            "https://www.tiktok.com/@alice/video/7300000000000000001", ctx);
        CHECK_EQ(strf(info, "id"), "7300000000000000001");
        CHECK_EQ(strf(info, "title"),
                 "A very long TikTok description that goes well beyond "
                 "seventy-two char...");
        CHECK_EQ(strf(info, "description"),
                 "A very long TikTok description that goes well beyond "
                 "seventy-two characters for truncation");
        CHECK_NEAR(numf(info, "timestamp"), 1700000000, 0.001);
        CHECK_NEAR(numf(info, "duration"), 13, 0.001);
        CHECK_EQ(strf(info, "uploader"), "alice");
        CHECK_EQ(strf(info, "uploader_id"), "111");
        CHECK_EQ(strf(info, "uploader_url"), "https://www.tiktok.com/@alice");
        CHECK_EQ(strf(info, "channel"), "Alice A");
        CHECK_EQ(strf(info, "channel_id"), "SECALICE");
        CHECK_EQ(strf(info, "channel_url"), "https://www.tiktok.com/@SECALICE");
        CHECK_NEAR(numf(info, "view_count"), 1000, 0.001);
        CHECK_NEAR(numf(info, "like_count"), 200, 0.001);
        CHECK_NEAR(numf(info, "repost_count"), 30, 0.001);
        CHECK_NEAR(numf(info, "comment_count"), 40, 0.001);
        CHECK_NEAR(numf(info, "save_count"), 50, 0.001);
        CHECK_EQ(strf(info, "track"), "Song Title");
        CHECK_EQ(strf(info, "album"), "Album Name");
        CHECK_EQ(arr_size(info, "artists"), static_cast<size_t>(3));
        CHECK_EQ(arr_str(info, "artists", 0), "Artist One");
        CHECK_EQ(arr_str(info, "artists", 2), "Third");
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(7));
        CHECK_EQ(fmt_id(info, 0), "bytevc1_720p_2000");
        CHECK_EQ(fmt_str(info, 0, "vcodec"), "h265");
        CHECK_NEAR(fmt_num(info, 0, "width"), 720, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "height"), 1280, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "tbr"), 2, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "quality"), 2, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "filesize"), 123456, 0.001);
        CHECK_EQ(fmt_url(info, 1), "https://cdn.example.com/tt/720b.mp4");
        CHECK_EQ(fmt_id(info, 2), "h264_540p_1000");
        CHECK_NEAR(fmt_num(info, 2, "width"), 576, 0.001);   // 540p -> 576
        CHECK_NEAR(fmt_num(info, 2, "height"), 1024, 0.001);
        CHECK_EQ(fmt_id(info, 3), "bytevc2_1080p_4000");
        CHECK_EQ(fmt_str(info, 3, "format_note"), "UNPLAYABLE");
        CHECK_NEAR(fmt_num(info, 3, "preference"), -100, 0.001);
        CHECK_EQ(fmt_id(info, 4), "play");
        CHECK_NEAR(fmt_num(info, 4, "quality"), 1, 0.001);
        CHECK_EQ(fmt_id(info, 5), "download");
        CHECK_EQ(fmt_str(info, 5, "format_note"), "watermarked");
        CHECK_EQ(fmt_id(info, 6), "audio");
        CHECK_EQ(fmt_str(info, 6, "ext"), "mp3");
        CHECK_EQ(fmt_str(info, 6, "vcodec"), "none");
        CHECK_EQ(arr_size(info, "thumbnails"), static_cast<size_t>(4));
        CHECK_EQ(thumb_url(info, 0), "https://cdn.example.com/tt/thumb.jpg");
        CHECK_EQ(thumb_url(info, 1), "https://cdn.example.com/tt/cover.jpg");
        CHECK_EQ(subs_size(info, "en"), static_cast<size_t>(0));
    }
    {
        auto info = extract_url(
            "https://www.tiktok.com/@alice/video/7300000000000000001", ctx_subs);
        // creator_caption json sorts before webvtt (lowest preference first)
        CHECK_EQ(subs_size(info, "en"), static_cast<size_t>(2));
        CHECK_EQ(subs_str(info, "en", 0, "ext"), "json");
        CHECK_EQ(subs_url(info, "en", 0), "https://cdn.example.com/tt/en.json");
        CHECK_EQ(subs_str(info, "en", 1, "ext"), "vtt");
        CHECK_EQ(subs_url(info, "fr"), "https://cdn.example.com/tt/fr.srt");
    }
    CHECK_THROWS(extract_url(
        "https://www.tiktok.com/@alice/video/7300000000000000011", ctx));
    CHECK_THROWS(extract_url(
        "https://www.tiktok.com/@alice/video/7300000000000000012", ctx));
    CHECK_THROWS(extract_url(
        "https://www.tiktok.com/@alice/video/7300000000000000007", ctx));

    // ---- tiktok app ----
    {
        auto info = extract_url("https://www.tiktok.com/@bob/video/7300000000000000010",
                                ctx_app_subs);
        CHECK_EQ(strf(info, "id"), "7300000000000000010");
        CHECK_EQ(strf(info, "title"), "App video description");
        CHECK_EQ(strf(info, "track"), "Real Song");
        CHECK_EQ(arr_size(info, "artists"), static_cast<size_t>(2));
        CHECK_EQ(arr_str(info, "artists", 0), "Singer A");
        CHECK_EQ(strf(info, "availability"), "unlisted");
        CHECK_NEAR(numf(info, "duration"), 13, 0.001);
        CHECK_EQ(strf(info, "uploader"), "bob");
        CHECK_EQ(strf(info, "channel_id"), "SECBOB");
        CHECK_NEAR(numf(info, "view_count"), 5000, 0.001);
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(7));
        CHECK_EQ(fmt_id(info, 0), "h264_720p_1500");
        CHECK_EQ(fmt_str(info, 0, "format_note"), "Direct video");
        CHECK_NEAR(fmt_num(info, 0, "width"), 405, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "height"), 720, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "tbr"), 1, 0.001);
        CHECK_EQ(fmt_str(info, 1, "format_note"), "Direct video (API)");
        CHECK_NEAR(fmt_num(info, 1, "source_preference"), -2, 0.001);
        CHECK_EQ(fmt_id(info, 2), "h264_540p_800");
        CHECK_NEAR(fmt_num(info, 2, "width"), 576, 0.001);
        CHECK_EQ(fmt_id(info, 4), "bytevc1_720p_1600");
        CHECK_EQ(fmt_str(info, 4, "vcodec"), "h265");
        CHECK_EQ(fmt_id(info, 5), "bytevc1_720p_2000");
        CHECK_NEAR(fmt_num(info, 5, "fps"), 30, 0.001);
        CHECK_EQ(arr_size(info, "thumbnails"), static_cast<size_t>(3));
        CHECK_EQ(subs_str(info, "en", 0, "ext"), "srt");
        CHECK(contains(subs_str(info, "en", 0, "data"), "Hello world"));
        CHECK(contains(subs_str(info, "en", 0, "data"), "00:00:03,000"));
    }

    // ---- tiktok user ----
    {
        auto info = extract_url("https://www.tiktok.com/@alice", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "SECALICE");
        CHECK_EQ(strf(info, "title"), "alice");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(2));  // dedup
        CHECK_EQ(entry_str(info, 0, "id"), "7300000000000000002");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "TikTok");
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://www.tiktok.com/@alice/video/7300000000000000002");
        CHECK_EQ(entry_str(info, 0, "title"), "Second video");
        CHECK_EQ(entry_str(info, 1, "id"), "7300000000000000003");
    }
    {
        std::string sec_uid = "MS4wLjABAAAA" + std::string(64, 'a');
        auto info = extract_url("tiktokuser:" + sec_uid, ctx);
        CHECK_EQ(strf(info, "id"), sec_uid);
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(1));
        CHECK_EQ(entry_str(info, 0, "id"), "7300000000000000004");
    }
    CHECK_THROWS(extract_url(
        "tiktokuser:MS4wLjABAAAA" + std::string(64, 'b'), ctx));
    CHECK_THROWS(extract_url("https://www.tiktok.com/@privateuser", ctx));
    CHECK_THROWS(extract_url("https://www.tiktok.com/@emptyuser", ctx));
    {
        auto info = extract_url("https://www.tiktok.com/@carol", ctx);
        CHECK_EQ(strf(info, "id"), "SECCAROL");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(1));
        CHECK_EQ(entry_str(info, 0, "id"), "7300000000000000009");
    }

    // ---- tiktok sound / effect / tag / collection ----
    {
        auto info = extract_url("https://www.tiktok.com/music/song-123456", ctx_app);
        CHECK_EQ(strf(info, "id"), "123456");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(1));
        CHECK_EQ(entry_str(info, 0, "extractor_key"), "TikTok");
        CHECK_EQ(entry_str(info, 0, "webpage_url"),
                 "https://tiktok.com/@_/video/7300000000000000010");
    }
    {
        auto info = extract_url("https://www.tiktok.com/sticker/effect-234567", ctx_app);
        CHECK_EQ(strf(info, "id"), "234567");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(1));
    }
    {
        auto info = extract_url("https://www.tiktok.com/tag/dance", ctx_app);
        CHECK_EQ(strf(info, "id"), "456");
        CHECK_EQ(strf(info, "title"), "dance");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(1));
    }
    {
        auto info = extract_url(
            "https://www.tiktok.com/@alice/collection/my-collection-12345", ctx);
        CHECK_EQ(strf(info, "id"), "12345");
        CHECK_EQ(strf(info, "title"), "alice-my-collection");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(2));
        CHECK_EQ(entry_str(info, 0, "id"), "7300000000000000005");
        CHECK_EQ(entry_str(info, 1, "id"), "7300000000000000006");
    }

    // ---- douyin ----
    {
        auto info = extract_url("https://www.douyin.com/video/7300000000000000020",
                                ctx_subs);
        CHECK_EQ(strf(info, "id"), "7300000000000000020");
        CHECK_EQ(strf(info, "title"), "Douyin video");
        CHECK_EQ(strf(info, "uploader_url"),
                 "https://www.douyin.com/user/douyinuser");
        CHECK_EQ(strf(info, "channel_url"), "https://www.douyin.com/user/SECDOUYIN");
        CHECK_EQ(strf(info, "track"), "Douyin Song");
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(1));
        CHECK_EQ(fmt_id(info, 0), "h264_720p_1800");
        CHECK_EQ(subs_url(info, "zh"), "https://cdn.example.com/dy/zh.vtt");
        CHECK_EQ(subs_str(info, "en", 0, "ext"), "srt");
    }
    CHECK_THROWS(extract_url("https://www.douyin.com/video/7300000000000000021", ctx));

    // ---- vm.tiktok ----
    {
        auto info = extract_url("https://vm.tiktok.com/ZMabc123/", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "url"),
                 "https://www.tiktok.com/@alice/video/7300000000000000001");
    }
    CHECK_THROWS(extract_url("https://vm.tiktok.com/ZMloop/", ctx));

    // ---- tiktok live ----
    {
        auto info = extract_url("https://www.tiktok.com/@alice/live", ctx);
        CHECK_EQ(strf(info, "id"), "12345");
        CHECK_EQ(strf(info, "title"), "Live Title");
        CHECK_EQ(strf(info, "uploader"), "alice");
        CHECK_EQ(strf(info, "uploader_id"), "111");
        CHECK_EQ(strf(info, "creator"), "Alice A");
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_NEAR(numf(info, "concurrent_view_count"), 42, 0.001);
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(8));
        CHECK_EQ(fmt_id(info, 0), "flv-FULL_HD1");
        CHECK_NEAR(fmt_num(info, 0, "quality"), 6, 0.001);
        CHECK_NEAR(fmt_num(info, 0, "tbr"), 3000, 0.001);
        CHECK_EQ(fmt_str(info, 0, "resolution"), "1920x1080");
        CHECK_EQ(fmt_id(info, 1), "hls-FULL_HD1");
        CHECK_EQ(fmt_id(info, 4), "hls-pull");
        CHECK_NEAR(fmt_num(info, 4, "quality"), 8, 0.001);
        CHECK_EQ(fmt_id(info, 5), "rtmp-pull");
        CHECK_EQ(fmt_id(info, 6), "flv-full_hd1");
        CHECK_EQ(fmt_str(info, 6, "vcodec"), "h265");
        CHECK_EQ(fmt_id(info, 7), "flv-sd1");
        CHECK_NEAR(fmt_num(info, 7, "quality"), 0, 0.001);
    }
    {
        auto info = extract_url("https://m.tiktok.com/share/live/777", ctx);
        CHECK_EQ(strf(info, "id"), "777");
        CHECK_EQ(strf(info, "title"), "Guest Live");
        CHECK_EQ(strf(info, "uploader"), "erin");
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(2));
        CHECK_EQ(fmt_id(info, 1), "hls-fallback");
        CHECK_NEAR(fmt_num(info, 1, "quality"), 9, 0.001);
    }
    CHECK_THROWS(extract_url("https://m.tiktok.com/share/live/999", ctx));
    CHECK_THROWS(extract_url("https://www.tiktok.com/@frank/live", ctx));

    // ---- cbc article ----
    {
        auto info = extract_url(
            "https://www.cbc.ca/news/canada/article-title-1.123", ctx);
        CHECK_EQ(strf(info, "_type"), "playlist");
        CHECK_EQ(strf(info, "id"), "article-title-1.123");
        CHECK_EQ(strf(info, "title"), "Article Title");
        CHECK_EQ(strf(info, "description"), "Article description.");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(6));
        CHECK_EQ(entry_str(info, 0, "url"), "cbcplayer:111");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "CBCPlayer");
        CHECK_EQ(entry_str(info, 1, "url"), "cbcplayer:777");
        CHECK_EQ(entry_str(info, 2, "url"), "cbcplayer:333");
        CHECK_EQ(entry_str(info, 3, "url"), "cbcplayer:444");
        CHECK_EQ(entry_str(info, 4, "url"), "cbcplayer:555");
        CHECK_EQ(entry_str(info, 5, "url"), "cbcplayer:666");
    }
    {
        auto info = extract_url("https://www.cbc.ca/news/second-article-1.456", ctx);
        CHECK_EQ(strf(info, "title"), "Second Article");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(1));
        CHECK_EQ(entry_str(info, 0, "url"), "cbcplayer:888");
    }

    // ---- cbc player ----
    {
        auto info = extract_url("https://www.cbc.ca/player/play/123456", ctx);
        CHECK_EQ(strf(info, "id"), "123456");
        CHECK_EQ(strf(info, "title"), "Clip Title");
        CHECK_EQ(strf(info, "description"), "Clip description.");
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/cbc/thumb.jpg");
        CHECK_NEAR(numf(info, "timestamp"), 1700000000, 0.001);
        CHECK_EQ(strf(info, "series"), "Show Name");
        CHECK_NEAR(numf(info, "season_number"), 2, 0.001);
        CHECK_NEAR(numf(info, "duration"), 308.5, 0.001);
        CHECK_EQ(boolf(info, "is_live"), 0);
        CHECK_EQ(arr_size(info, "tags"), static_cast<size_t>(2));
        CHECK_EQ(arr_size(info, "categories"), static_cast<size_t>(1));
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(4));
        CHECK_EQ(fmt_id(info, 0), "hls-800");
        CHECK_EQ(fmt_id(info, 1), "hls-2500");
        CHECK_EQ(fmt_id(info, 2), "https-mp4");
        CHECK_EQ(fmt_url(info, 2), "https://cdn.example.com/cbc/high.mp4");
        CHECK_EQ(fmt_str(info, 3, "ext"), "mp3");
        CHECK_EQ(fmt_str(info, 3, "vcodec"), "none");
        CHECK_EQ(subs_url(info, "en"), "https://cdn.example.com/cbc/en.vtt");
        CHECK_EQ(subs_str(info, "fr", 0, "name"), "French");
        CHECK_EQ(arr_size(info, "chapters"), static_cast<size_t>(2));
    }
    {
        auto info = extract_url("https://www.cbc.ca/player/play/234567", ctx);
        CHECK_EQ(boolf(info, "is_live"), 1);
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(2));
        CHECK_EQ(arr_size(info, "chapters"), static_cast<size_t>(0));
        CHECK_NEAR(numf(info, "duration"), -999999, 0.001);
    }
    {
        auto info = extract_url("cbcplayer:345678", ctx);
        CHECK_EQ(strf(info, "_type"), "url_transparent");
        CHECK_EQ(strf(info, "ie_key"), "ThePlatform");
        CHECK_EQ(strf(info, "id"), "999888");
        CHECK(contains(strf(info, "url"), "theplatform.com"));
        CHECK(contains(strf(info, "url"), "force_smil_url"));
    }
    {
        auto info = extract_url("https://www.cbc.ca/player/news%2Ftop", ctx);
        CHECK_EQ(strf(info, "id"), "news/top");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(2));
        CHECK_EQ(entry_str(info, 0, "url"), "https://www.cbc.ca/player/play/111");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "CBCPlayer");
        CHECK_EQ(entry_str(info, 1, "url"), "https://www.cbc.ca/player/play/222");
    }

    // ---- cbc gem ----
    {
        auto info = extract_url("https://gem.cbc.ca/my-show/s01e02", ctx);
        CHECK_EQ(strf(info, "id"), "my-show/s01e02");
        CHECK_EQ(strf(info, "title"), "Episode Title");
        CHECK_EQ(strf(info, "episode"), "Episode Title");
        CHECK_NEAR(numf(info, "episode_number"), 2, 0.001);
        CHECK_NEAR(numf(info, "season_number"), 1, 0.001);
        CHECK_EQ(strf(info, "series"), "My Show");
        CHECK_EQ(arr_size(info, "genres"), static_cast<size_t>(2));
        CHECK_EQ(arr_str(info, "genres", 0), "Drama");
        CHECK_NEAR(numf(info, "duration"), 1800, 0.001);
        CHECK_NEAR(numf(info, "release_timestamp"), 1704164645, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1704067200, 0.001);
        CHECK_NEAR(numf(info, "age_limit"), 14, 0.001);
        CHECK_EQ(strf(info, "thumbnail"), "https://cdn.example.com/gem/card.jpg");
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(4));
        CHECK_EQ(fmt_id(info, 0), "hls-audio-Descriptive");
        CHECK_NEAR(fmt_num(info, 0, "preference"), -2, 0.001);
        CHECK_EQ(fmt_id(info, 1), "hls-audio-English");
        CHECK_EQ(fmt_id(info, 3), "hls-2500");
    }
    CHECK_THROWS(extract_url("https://gem.cbc.ca/geo-show/s01e01", ctx));
    CHECK_THROWS(extract_url("https://gem.cbc.ca/login-show/s01e01", ctx));
    CHECK_THROWS(extract_url("https://gem.cbc.ca/err-show/s01e01", ctx));
    {
        auto info = extract_url("https://gem.cbc.ca/my-show/s01", ctx);
        CHECK_EQ(strf(info, "id"), "my-show/s01");
        CHECK_EQ(strf(info, "title"), "Season 1");
        CHECK_EQ(strf(info, "season"), "Season 1");
        CHECK_NEAR(numf(info, "season_number"), 1, 0.001);
        CHECK_EQ(strf(info, "series"), "My Show");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(2));
        CHECK_EQ(entry_str(info, 0, "url"),
                 "https://gem.cbc.ca/media/my-show/s01e02");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "CBCGem");
        CHECK_EQ(entry_str(info, 0, "title"), "Episode Title");
        CHECK_NEAR(entry_num(info, 1, "episode_number"), 3, 0.001);
    }
    {
        auto info = extract_url("https://gem.cbc.ca/standalone-show", ctx);
        CHECK_EQ(strf(info, "_type"), "url");
        CHECK_EQ(strf(info, "ie_key"), "CBCGem");
        CHECK_EQ(strf(info, "url"), "https://gem.cbc.ca/standalone-show/s01e01");
    }
    {
        auto info = extract_url("https://gem.cbc.ca/olympics-show", ctx);
        CHECK_EQ(strf(info, "ie_key"), "CBCGemOlympics");
        CHECK_EQ(strf(info, "url"), "https://gem.cbc.ca/olympics-12345/s01e12345");
    }
    {
        auto info = extract_url("https://gem.cbc.ca/season-show", ctx);
        CHECK_EQ(strf(info, "id"), "season-show");
        CHECK_EQ(arr_size(info, "entries"), static_cast<size_t>(2));
        CHECK_EQ(entry_str(info, 0, "url"), "https://gem.cbc.ca/my-show/s01");
        CHECK_EQ(entry_str(info, 0, "ie_key"), "CBCGemPlaylist");
        CHECK_EQ(entry_str(info, 1, "url"), "https://gem.cbc.ca/my-show/s02");
    }
    {
        auto info = extract_url("https://gem.cbc.ca/olympics-12345/s01e12345", ctx);
        CHECK_EQ(strf(info, "id"), "olympics-12345");
        CHECK_EQ(strf(info, "title"), "Olympic Replay");
        CHECK_EQ(strf(info, "live_status"), "was_live");
        CHECK_NEAR(numf(info, "release_timestamp"), 1722506400, 0.001);
        CHECK_NEAR(numf(info, "duration"), 3600, 0.001);
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(4));
    }
    CHECK_THROWS(extract_url("https://gem.cbc.ca/olympics-12345/s01e67890", ctx));
    {
        auto info = extract_url("https://gem.cbc.ca/live/111", ctx);
        CHECK_EQ(strf(info, "id"), "111");
        CHECK_EQ(strf(info, "title"), "Gem Live");
        CHECK_EQ(strf(info, "live_status"), "is_live");
        CHECK_NEAR(numf(info, "release_timestamp"), 1704164645, 0.001);
        CHECK_EQ(arr_size(info, "formats"), static_cast<size_t>(4));
    }
    {
        auto info = extract_url("https://gem.cbc.ca/live/222", ctx);
        CHECK_EQ(strf(info, "title"), "Free TV Replay");
        CHECK_EQ(strf(info, "live_status"), "was_live");
        CHECK_NEAR(numf(info, "release_timestamp"), 1704251045, 0.001);
    }
    CHECK_THROWS(extract_url("https://gem.cbc.ca/live/333", ctx));

    // ---- cbc listen ----
    {
        auto info = extract_url(
            "https://www.cbc.ca/listen/cbc-podcasts/show-name/episode-name/123", ctx);
        CHECK_EQ(strf(info, "id"), "123");
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/cbc/episode.mp3");
        CHECK_EQ(strf(info, "title"), "Podcast Episode");
        CHECK_NEAR(numf(info, "release_timestamp"), 1700000000, 0.001);
        CHECK_NEAR(numf(info, "timestamp"), 1699900000, 0.001);
        CHECK_NEAR(numf(info, "duration"), 1800, 0.001);
    }
    {
        auto info = extract_url(
            "https://www.cbc.ca/listen/cbc-podcasts/show/episode/456", ctx);
        CHECK_EQ(strf(info, "id"), "456");
        CHECK_EQ(strf(info, "url"), "https://cdn.example.com/cbc/fallback.mp3");
        CHECK_EQ(strf(info, "title"), "Fallback Episode");
        CHECK_NEAR(numf(info, "duration"), 900, 0.001);
    }

    return test_finish("test_extractors_group33");
}
