"""Oracle for the C++ group33 port: run Python yt-dlp's real
TikTok / CBC extractors on the same fixtures the C++ tests embed,
and dump JSON. No network: _request_webpage is replaced by a
fixture router.

Usage: python3 cpp/scripts/oracle_group33.py [case ...]
"""
import io
import json
import sys

sys.path.insert(0, '/home/hatch/workspace/ytdlp-cpp')
from yt_dlp.extractor.common import InfoExtractor
from yt_dlp.utils import ExtractorError, PagedList

M3U8_MASTER = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
"""

# CBC player master: variant URLs carry an hdntl= token segment so the
# direct-https-mp4 derivation in CBCPlayerIE fires.
CBC_M3U8 = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
https://cdn.example.com/cbc/hdntl=exp=123/low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
https://cdn.example.com/cbc/hdntl=exp=123/high.m3u8
"""

# Gem master with a descriptive-audio rendition.
GEM_M3U8 = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="audio",NAME="Descriptive",LANGUAGE="en",URI="descriptive.m3u8"
#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="audio",NAME="English",LANGUAGE="en",DEFAULT=YES,URI="english.m3u8"
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2",AUDIO="audio"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",AUDIO="audio"
high.m3u8
"""


def _j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- tiktok web ----
TT_WEB_ITEM = {
    'id': '7300000000000000001',
    'desc': 'A very long TikTok description that goes well beyond seventy-two characters for truncation',
    'createTime': 1700000000,
    'author': {'nickname': 'Alice A', 'secUid': 'SECALICE',
               'uniqueId': 'alice', 'id': '111'},
    'stats': {'playCount': 1000, 'diggCount': 200, 'shareCount': 30,
              'commentCount': 40, 'collectCount': 50},
    'music': {'title': 'Song Title', 'album': 'Album Name',
              'authorName': 'Artist One, Artist Two & Third',
              'duration': 15,
              'playUrl': 'https://cdn.example.com/tt/audio?mime_type=audio_mpeg'},
    'video': {
        'width': 576, 'height': 1024, 'duration': 13,
        'bitrateInfo': [
            {'PlayAddr': {'UrlKey': 'v09044g40000xxxx_bytevc1_720p_2000',
                          'UrlList': ['https://cdn.example.com/tt/720.mp4',
                                      '//cdn.example.com/tt/720b.mp4'],
                          'DataSize': 123456}},
            {'PlayAddr': {'UrlKey': 'v09044g40000yyyy_h264_540p_1000',
                          'UrlList': ['https://cdn.example.com/tt/540.mp4'],
                          'DataSize': 65432}},
            {'PlayAddr': {'UrlKey': 'v09044g40000zzzz_bytevc2_1080p_4000',
                          'UrlList': ['https://cdn.example.com/tt/1080.mp4'],
                          'DataSize': 999999}},
            {'PlayAddr': {'UrlKey': 'v09044g40000wwww_h264_720p_2000',
                          'UrlList': ['https://www.tiktok.com/tt/blocked.mp4'],
                          'DataSize': 111}},
        ],
        'playAddr': [{'src': 'https://cdn.example.com/tt/play.mp4'}],
        'downloadAddr': 'https://cdn.example.com/tt/download.mp4',
        'cover': 'https://cdn.example.com/tt/cover.jpg',
        'dynamicCover': 'https://cdn.example.com/tt/dynamic.jpg',
        'originCover': 'https://cdn.example.com/tt/origin.jpg',
        'subtitleInfos': [
            {'LanguageCodeName': 'en', 'Format': 'webvtt',
             'Url': 'https://cdn.example.com/tt/en.vtt'},
            {'LanguageCodeName': 'fr', 'Format': 'srt',
             'Url': 'https://cdn.example.com/tt/fr.srt'},
            {'LanguageCodeName': 'en', 'Format': 'creator_caption',
             'Url': 'https://cdn.example.com/tt/en.json'},
        ],
    },
    'thumbnail': 'https://cdn.example.com/tt/thumb.jpg',
}


def _tt_video_page(item, status=0):
    data = {'__DEFAULT_SCOPE__': {'webapp.video-detail': {
        'statusCode': status,
        'itemInfo': {'itemStruct': item},
    }}}
    return ('<html><body><script id="__UNIVERSAL_DATA_FOR_REHYDRATION__" '
            'type="application/json">' + _j(data) + '</script></body></html>')


TT_WEB_PAGE = _tt_video_page(TT_WEB_ITEM)
TT_PRIVATE_PAGE = _tt_video_page({}, status=10216)
TT_BLOCKED_PAGE = _tt_video_page({}, status=10204)
TT_CLASSIFIED_PAGE = _tt_video_page(
    {'id': '7300000000000000007', 'isContentClassified': True})


def _tt_user_page(sec_uid, video_count=2, status=0, item_list=None, room_id='12345'):
    detail = {'statusCode': status, 'userInfo': {
        'user': {'secUid': sec_uid, 'roomId': room_id},
        'stats': {'videoCount': video_count},
        'itemList': item_list if item_list is not None else [{}],
    }}
    data = {'__DEFAULT_SCOPE__': {'webapp.user-detail': detail}}
    return ('<html><body><script id="__UNIVERSAL_DATA_FOR_REHYDRATION__" '
            'type="application/json">' + _j(data) + '</script></body></html>')


TT_USER_PAGE = _tt_user_page('SECALICE')
TT_USER_PRIVATE_PAGE = _tt_user_page('', video_count=0, status=10222)
TT_USER_EMPTY_PAGE = _tt_user_page('SECEMPTY', video_count=0)
TT_USER_CAROL_PAGE = '<html><body>no universal data</body></html>'
TT_EMBED_PAGE = (
    '<html><body><script id="__FRONTITY_CONNECT_STATE__" type="application/json">'
    + _j({'source': {'data': {'/embed/@carol': {
        'videoList': [{'id': '7300000000000000009'}]}}}})
    + '</script></body></html>')
TT_CAROL_VIDEO_PAGE = _tt_video_page({
    'id': '7300000000000000009', 'desc': 'Carol video', 'createTime': 1700000100,
    'author': {'nickname': 'Carol C', 'secUid': 'SECCAROL',
               'uniqueId': 'carol', 'id': '333'},
    'video': {'width': 576, 'height': 1024, 'duration': 9},
})


def _tt_web_entry(vid, desc):
    return {
        'id': vid, 'desc': desc, 'createTime': 1700000200,
        'author': {'nickname': 'Alice A', 'secUid': 'SECALICE',
                   'uniqueId': 'alice', 'id': '111'},
        'stats': {'playCount': 10, 'diggCount': 2},
        'music': {'title': 'Entry Song', 'authorName': 'Entry Artist',
                  'duration': 12},
        'video': {'width': 576, 'height': 1024, 'duration': 12,
                  'cover': 'https://cdn.example.com/tt/entry-cover.jpg'},
    }


TT_ITEM_LIST = {'itemList': [_tt_web_entry('7300000000000000002', 'Second video'),
                             _tt_web_entry('7300000000000000003', 'Third video'),
                             _tt_web_entry('7300000000000000002', 'Second video')],
                'hasMorePrevious': False}
TT_ITEM_LIST_SECUID = {'itemList': [_tt_web_entry('7300000000000000004', 'Secuid video')],
                       'hasMorePrevious': False}
TT_ITEM_LIST_CAROL = {'itemList': [_tt_web_entry('7300000000000000009', 'Carol video')],
                      'hasMorePrevious': False}
TT_ITEM_LIST_EMPTY = {'itemList': [], 'hasMorePrevious': True}
TT_COLLECTION_1 = {'itemList': [_tt_web_entry('7300000000000000005', 'Collection one')],
                   'hasMore': True}
TT_COLLECTION_2 = {'itemList': [_tt_web_entry('7300000000000000006', 'Collection two')],
                   'hasMore': False}

# ---- tiktok app (aweme) ----
TT_AWEME_APP = {
    'aweme_id': '7300000000000000010',
    'desc': 'App video description',
    'create_time': 1700001000,
    'author': {'unique_id': 'bob', 'uid': 222, 'nickname': 'Bob B',
               'sec_uid': 'SECBOB'},
    'statistics': {'play_count': 5000, 'digg_count': 600, 'share_count': 70,
                   'comment_count': 80, 'collect_count': 90},
    'music': {'title': 'original sound - bob', 'is_original_sound': True,
              'owner_handle': 'bob', 'album': '', 'author': 'Bob',
              'duration': 20,
              'matched_song': {'title': 'Real Song',
                               'author': 'Singer A & Singer B'}},
    'hybrid_label': [{'text': 'Followers only'}],
    'video': {
        'width': 576, 'height': 1024, 'duration': 13000, 'is_h265': 1,
        'play_addr': {'url_key': 'v09044g40000aaaa_h264_720p_1500',
                      'url_list': ['https://cdn.example.com/tt/app-play.mp4',
                                   'https://api16-normal-c-useast1a.tiktokv.com/aweme/v1/play/?video_id=x'],
                      'data_size': 222222, 'width': 405, 'height': 720},
        'download_addr': {'url_key': 'v09044g40000bbbb_h264_540p_800',
                          'url_list': ['https://cdn.example.com/tt/app-download.mp4'],
                          'data_size': 111111, 'width': 576, 'height': 1024,
                          'duration': 12000},
        'play_addr_h264': {'url_key': 'v09044g40000cccc_h264_540p_900',
                           'url_list': ['https://cdn.example.com/tt/app-h264.mp4'],
                           'data_size': 100000, 'width': 304, 'height': 540},
        'play_addr_bytevc1': {'url_key': 'v09044g40000dddd_bytevc1_720p_1600',
                              'url_list': ['https://cdn.example.com/tt/app-bytevc1.mp4'],
                              'data_size': 200000, 'width': 405, 'height': 720},
        'bit_rate': [
            {'gear_name': '720p', 'bit_rate': 2000000, 'FPS': 30,
             'is_bytevc1': 1,
             'play_addr': {'url_key': 'v09044g40000eeee_bytevc1_720p_2000',
                           'url_list': ['https://cdn.example.com/tt/app-720.mp4'],
                           'data_size': 300000, 'width': 405, 'height': 720}},
            {'gear_name': '540p', 'bit_rate': 1000000, 'FPS': 30,
             'play_addr': {'url_key': 'v09044g40000ffff_h264_540p_1000',
                           'url_list': ['https://cdn.example.com/tt/app-540.mp4'],
                           'data_size': 150000, 'width': 304, 'height': 540}},
        ],
        'cover': {'url_list': ['https://cdn.example.com/tt/app-cover.jpg']},
        'origin_cover': {'url_list': ['https://cdn.example.com/tt/app-origin.jpg']},
        'dynamic_cover': {'url_list': ['https://cdn.example.com/tt/app-dynamic.jpg']},
    },
    'interaction_stickers': [{'auto_video_caption_info': {'auto_captions': [
        {'language': 'en',
         'url': {'url_list': ['https://cdn.example.com/tt/captions.json']}},
    ]}}],
}
TT_CAPTIONS = {'utterances': [
    {'start_time': 0, 'end_time': 1500, 'text': 'Hello world'},
    {'start_time': 1500, 'end_time': 3000, 'text': ''},
    {'start_time': 3000, 'end_time': 4250, 'text': 'Second line'},
]}
TT_AWEME_LIST = {'aweme_list': [TT_AWEME_APP], 'has_more': 0, 'cursor': 20}
TT_TAG_PAGE = '<html><body><a href="snssdk123://challenge/detail/456">tag</a></body></html>'

# ---- douyin ----
DOUYIN_DETAIL = {'aweme_detail': {
    'aweme_id': '7300000000000000020',
    'desc': 'Douyin video',
    'create_time': 1700002000,
    'author': {'unique_id': 'douyinuser', 'uid': '444',
               'nickname': 'Douyin User', 'sec_uid': 'SECDOUYIN'},
    'statistics': {'play_count': 900, 'digg_count': 90},
    'music': {'title': 'Douyin Song', 'author': 'Douyin Artist',
              'album': 'Douyin Album', 'duration': 18},
    'video': {
        'width': 720, 'height': 1280, 'duration': 18000,
        'play_addr': {'url_key': 'v09044g40000gggg_h264_720p_1800',
                      'url_list': ['https://cdn.example.com/dy/play.mp4'],
                      'data_size': 400000, 'width': 405, 'height': 720},
        'cover': {'url_list': ['https://cdn.example.com/dy/cover.jpg']},
        'cla_info': {'caption_infos': [
            {'lang': 'zh', 'Format': 'webvtt',
             'url': 'https://cdn.example.com/dy/zh.vtt'},
            {'lang': 'en', 'Format': 'srt',
             'url': 'https://cdn.example.com/dy/en.srt'},
        ]},
    },
}}

# ---- tiktok live ----
TT_LIVE_STREAM_DATA = _j({'data': {
    'FULL_HD1': {'main': {
        'flv': 'https://cdn.example.com/tt/live-full.flv',
        'hls': 'https://cdn.example.com/tt/live-full.m3u8',
        'sdk_params': _j({'VCodec': 'h264', 'vbitrate': 3000000,
                          'resolution': '1920x1080'}),
    }},
    'sd': {'main': {
        'flv': 'https://cdn.example.com/tt/live-sd.flv',
        'hls': 'https://cdn.example.com/tt/live-sd.m3u8',
        'sdk_params': _j({'VCodec': 'h264', 'vbitrate': 800000,
                          'resolution': '640x360'}),
    }},
}})
TT_LIVE_INFO = {'data': {
    'status': 2, 'title': 'Live Title', 'user_count': 42,
    'ownerInfo': {'uniqueId': 'alice', 'id': 111, 'nickname': 'Alice A'},
    'stream_url': {
        'live_core_sdk_data': {'pull_data': {'stream_data': TT_LIVE_STREAM_DATA}},
        'hls_pull_url': 'https://cdn.example.com/tt/live-pull.m3u8',
        'hls_pull_url_params': _j({'VCodec': 'h264'}),
        'rtmp_pull_url': 'https://cdn.example.com/tt/live-pull.flv',
        'flv_pull_url': {'FULL_HD1': 'https://cdn.example.com/tt/pull-full.flv',
                         'SD1': 'https://cdn.example.com/tt/pull-sd.flv'},
        'flv_pull_url_params': {'FULL_HD1': _j({'VCodec': 'h265'}),
                                'SD1': _j({'VCodec': 'h264'})},
    },
}}
TT_LIVE_GUEST_INFO = {'data': {
    'status': 2, 'title': 'Guest Live', 'user_count': 7,
    'stream_url': {
        'live_core_sdk_data': {'pull_data': {'stream_data': _j({'data': {
            'sd': {'main': {'flv': 'https://cdn.example.com/tt/guest.flv',
                            'sdk_params': _j({'VCodec': 'h264',
                                              'vbitrate': 500000,
                                              'resolution': '640x360'})}},
        }})}},
    },
}}
TT_LIVE_FALLBACK = {'LiveRoomInfo': {
    'status': 2, 'title': 'Fallback Title',
    'liveUrl': 'https://cdn.example.com/tt/fallback.m3u8',
    'owner': {'display_id': 'erin'},
}}
TT_LIVE_ENDED = {'data': {'status': 4}}
TT_SIGI_LIVE = ('<html><body><script id="SIGI_STATE" type="application/json">'
                + _j({'LiveRoom': {'liveRoomUserInfo': {'user': {
                    'roomId': '999', 'uniqueId': 'dave'}}}})
                + '</script></body></html>')
TT_SIGI_EMPTY = ('<html><body><script id="SIGI_STATE" type="application/json">'
                 + _j({}) + '</script></body></html>')

# ---- cbc article ----
CBC_ARTICLE_PAGE = (
    '<html><head>'
    '<meta property="og:title" content="Article Title | CBC News">'
    '<meta property="og:description" content="Article description.">'
    '</head><body>'
    '<script>window.__INITIAL_STATE__ = {detail: {content: {body: '
    '[{content: [{type: "polopoly_media", content: {sourceId: "555"}}]}]}}, '
    'app: {contentId: "666"}};</script>'
    '<script>CBC.APP.Caffeine.initInstance({"mediaId": "111"});</script>'
    '<script>CBC.APP.Caffeine.initInstance({"clipId": "clip222"});</script>'
    '<iframe src="https://www.cbc.ca/i/caffeine/syndicate/?mediaId=333"></iframe>'
    '<div id="player-444"></div>'
    '<script>var x = {"guid": "333"};</script>'
    '</body></html>')
CBC_ARTICLE_PAGE2 = (
    '<html><head><title>Second Article - CBC</title></head><body>'
    '<script>CBC.APP.Caffeine.initInstance({"clipId": "clip999"});</script>'
    '</body></html>')
CBC_TPFEED = {'entries': [{'guid': '777'}]}
CBC_TP_FEED = {'entries': [{'id': 'http://feed.example.com/media/888'}]}

# ---- cbc player ----
def _cbc_player_page(clip):
    state = {'video': {'currentClip': clip}}
    return ('<html><body><script>window.__INITIAL_STATE__ = '
            + _j(state) + ';</script></body></html>')


CBC_CLIP = {
    'title': 'Clip Title', 'description': '  Clip description.  ',
    'image': {'url': 'https://cdn.example.com/cbc/thumb.jpg?width=640'},
    'publishedAt': 1700000000000, 'showName': 'Show Name',
    'tags': [{'name': 'news'}, {'name': 'canada'}],
    'categories': [{'name': 'News'}],
    'media': {
        'streamType': 'OnDemand', 'clipType': 'video', 'season': 2,
        'duration': 308.5, 'region': 'CA', 'genre': ['News', 'Politics'],
        'textTracks': [
            {'src': 'https://cdn.example.com/cbc/en.vtt',
             'language': 'en', 'label': 'English'},
            {'src': 'https://cdn.example.com/cbc/fr.vtt',
             'language': 'fr', 'label': 'French'},
        ],
        'chapters': [
            {'startTime': 0, 'endTime': 60000, 'name': 'Intro'},
            {'startTime': 60000, 'endTime': 120000, 'name': 'Main'},
        ],
        'assets': [
            {'key': 'https://cdn.example.com/cbc/asset-hls.json',
             'type': 'medianet'},
            {'key': 'https://cdn.example.com/cbc/asset-audio.json',
             'type': 'medianet'},
            {'key': 'https://cdn.example.com/cbc/asset-other.json',
             'type': 'other'},
            {'key': 'not a url', 'type': 'medianet'},
        ],
    },
}
CBC_CLIP_LIVE = {
    'title': 'Live Clip', 'description': 'Live description.',
    'media': {
        'streamType': 'Live', 'clipType': 'live', 'duration': 999,
        'chapters': [{'startTime': 0, 'name': 'Only'}],
        'assets': [{'key': 'https://cdn.example.com/cbc/asset-live.json',
                    'type': 'medianet'}],
    },
}
CBC_CLIP_TP = {'title': 'TP Clip', 'mediaId': '999888', 'media': {'assets': []}}
CBC_ASSET_HLS = {'url': 'https://cdn.example.com/cbc/master.m3u8',
                 'params': [{'name': 'contentType',
                             'value': 'application/x-mpegURL'},
                            {'name': 'mediaType', 'value': 'video'}]}
CBC_ASSET_AUDIO = {'url': 'https://cdn.example.com/cbc/audio.mp3',
                   'params': [{'name': 'contentType', 'value': 'audio/mpeg'},
                              {'name': 'mediaType', 'value': 'audio'}]}
CBC_ASSET_LIVE = {'url': 'https://cdn.example.com/cbc/live.m3u8',
                  'params': [{'name': 'contentType',
                              'value': 'application/x-mpegURL'}]}
CBC_PLAYER_PLAYLIST_PAGE = (
    '<html><body><script>window.__INITIAL_STATE__ = '
    + _j({'video': {'clipsByCategory': {
        'News/Top': {'items': [{'id': 111}, {'id': 222}]},
        'Other': {'items': [{'id': 333}]},
    }}}) + ';</script></body></html>')

# ---- cbc gem ----
GEM_EPISODE_ITEM = {
    'url': 'my-show/s01e02', 'idMedia': 'media123',
    'title': '2. Episode Title', 'description': 'Episode description.',
    'images': {'card': {'url': 'https://cdn.example.com/gem/card.jpg?width=640'}},
    'episodeNumber': 2,
    'metadata': {'duration': 1800, 'airDate': '2024-01-02T03:04:05Z',
                 'availabilityDate': '2024-01-01T00:00:00Z',
                 'rating': 'C14'},
}
GEM_SHOW = {
    'title': 'My Show',
    'structuredMetadata': {'partofSeason': {'seasonNumber': 1},
                           'genre': ['Drama', 'Comedy']},
    'content': [{'lineups': [{'seasonNumber': 1, 'title': 'Season 1',
                              'items': [GEM_EPISODE_ITEM,
                                        {**GEM_EPISODE_ITEM,
                                         'url': 'my-show/s01e03',
                                         'title': '3. Next Episode',
                                         'episodeNumber': 3}]}]}],
}
GEM_MEDIA_OK = {'errorCode': 0, 'url': 'https://cdn.example.com/gem/master.m3u8'}
GEM_MEDIA_GEO = {'errorCode': 1, 'message': 'geo blocked'}
GEM_MEDIA_LOGIN = {'errorCode': 35, 'message': 'login required'}
GEM_MEDIA_ERROR = {'errorCode': 7, 'message': 'something broke'}


def _nextjs_page(data):
    return ('<html><body><script id="__NEXT_DATA__" type="application/json">'
            + _j({'props': {'pageProps': {'data': data}}})
            + '</script></body></html>')


GEM_CONTENT_STANDALONE = _nextjs_page({
    'contentType': 'Standalone',
    'header': {'cta': {'media': {'url': 'media/my-show/s01e01'}}},
})
GEM_CONTENT_OLYMPICS = _nextjs_page({
    'contentType': 'Standalone',
    'header': {'cta': {'media': {'url': 'olympics-12345/s01e12345'}}},
})
GEM_CONTENT_SEASON = _nextjs_page({
    'contentType': 'Season',
    'content': [{'lineups': [{'url': 'my-show/s01'}, {'url': 'my-show/s02'},
                             {'url': 'not-a-playlist'}]}],
})
GEM_OLYMPICS_SHOW = {
    'title': 'Olympics',
    'content': [{'lineups': [{'items': [{
        'formattedIdMedia': '12345', 'type': 'Replay',
        'title': 'Olympic Replay', 'description': 'Replay description.',
        'images': {'card': {'url': 'https://cdn.example.com/gem/olympics.jpg'}},
        'metadata': {'replay': {'duration': 3600,
                                'airDate': '2024-08-01T10:00:00Z'}},
    }, {
        'formattedIdMedia': '67890', 'type': 'LiveEvent',
        'title': 'Olympic Live', 'description': 'Live description.',
        'images': {'card': {'url': 'https://cdn.example.com/gem/olympics-live.jpg'}},
        'metadata': {'live': {'startDate': '2999-01-01T00:00:00Z'}},
    }]}]}],
}
GEM_LIVE_PAGE = _nextjs_page({
    'formattedIdMedia': 'live123', 'isVodEnabled': False,
    'airDate': '2024-01-02T03:04:05Z', 'title': 'Gem Live',
    'description': 'Gem live description.',
    'images': {'card': {'url': 'https://cdn.example.com/gem/live.jpg'}},
})
GEM_LIVE_FREETV_PAGE = _nextjs_page({
    'freeTv': {'items': [{
        'key': '222-abc', 'formattedIdMedia': 'live222',
        'isVodEnabled': True, 'airDate': '2024-01-03T03:04:05Z',
        'title': 'Free TV Replay', 'description': 'Replay description.',
        'images': {'card': {'url': 'https://cdn.example.com/gem/freetv.jpg'}},
    }]},
})
GEM_LIVE_OFFLINE_PAGE = _nextjs_page({})

# ---- cbc listen ----
CBC_LISTEN_API = {'data': {
    'src': 'https://cdn.example.com/cbc/episode.mp3',
    'title': 'Podcast Episode', 'description': 'Episode description.',
    'releasedAt': 1700000000000, 'airdate': 1699900000000, 'duration': 1800,
}}
CBC_LISTEN_PAGE = (
    '<html><body><script>window.__PRELOADED_STATE__ = '
    + _j({'podcastDetailData': [{'episodes': [
        {'clipID': 456, 'url': 'https://cdn.example.com/cbc/fallback.mp3',
         'title': 'Fallback Episode', 'description': 'Fallback description.',
         'releasedAt': 1700001000000, 'airdate': 1700000000000,
         'duration': 900},
        {'clipID': 999, 'title': 'Other Episode'},
    ]}]}) + ';</script></body></html>')


class FakeResponse:
    def __init__(self, text, url):
        from email.message import Message
        self._io = io.BytesIO(text.encode('utf-8') if isinstance(text, str) else text)
        self.headers = Message()
        self.url = url
        self.status = 200
        self.extensions = {}

    def read(self, n=-1):
        return self._io.read(n)

    def close(self):
        pass

    def geturl(self):
        return self.url


def fake_request(self, url_or_request, video_id, note=None, errnote=None,
                 fatal=True, data=None, headers=None, query=None,
                 extensions=None, **kwargs):
    if isinstance(url_or_request, str):
        url = url_or_request
    elif hasattr(url_or_request, 'get_full_url'):
        url = url_or_request.get_full_url()
    elif hasattr(url_or_request, 'url'):
        url = url_or_request.url
    else:
        url = getattr(url_or_request, 'full_url', str(url_or_request))
    if query:
        from urllib.parse import urlencode
        url += ('&' if '?' in url else '?') + urlencode(query, doseq=True)
    # tiktok web video pages
    if url.startswith('https://www.tiktok.com/@alice/video/7300000000000000001'):
        return FakeResponse(TT_WEB_PAGE, url)
    if url.startswith('https://www.tiktok.com/@alice/video/7300000000000000011'):
        return FakeResponse(TT_PRIVATE_PAGE, url)
    if url.startswith('https://www.tiktok.com/@alice/video/7300000000000000012'):
        return FakeResponse(TT_BLOCKED_PAGE, url)
    if url.startswith('https://www.tiktok.com/@alice/video/7300000000000000007'):
        return FakeResponse(TT_CLASSIFIED_PAGE, url)
    if url.startswith('https://www.tiktok.com/@carol/video/7300000000000000009'):
        return FakeResponse(TT_CAROL_VIDEO_PAGE, url)
    # tiktok user pages / embed
    if url.startswith('https://www.tiktok.com/embed/@carol'):
        return FakeResponse(TT_EMBED_PAGE, url)
    if url == 'https://www.tiktok.com/@alice':
        return FakeResponse(TT_USER_PAGE, url)
    if url == 'https://www.tiktok.com/@privateuser':
        return FakeResponse(TT_USER_PRIVATE_PAGE, url)
    if url == 'https://www.tiktok.com/@emptyuser':
        return FakeResponse(TT_USER_EMPTY_PAGE, url)
    if url == 'https://www.tiktok.com/@carol':
        return FakeResponse(TT_USER_CAROL_PAGE, url)
    if url == 'https://www.tiktok.com/@frank':
        return FakeResponse(_tt_user_page('', video_count=1, room_id=''), url)
    if url.startswith('https://www.tiktok.com/@frank/live'):
        return FakeResponse(TT_SIGI_EMPTY, url)
    if url.startswith('https://www.tiktok.com/api/creator/item_list/'):
        if 'secUid=SECALICE' in url:
            return FakeResponse(_j(TT_ITEM_LIST), url)
        if 'secUid=SECCAROL' in url:
            return FakeResponse(_j(TT_ITEM_LIST_CAROL), url)
        if 'secUid=MS4wLjABAAAAaaaa' in url:
            return FakeResponse(_j(TT_ITEM_LIST_SECUID), url)
        return FakeResponse(_j(TT_ITEM_LIST_EMPTY), url)
    if url.startswith('https://www.tiktok.com/api/collection/item_list/'):
        if 'cursor=30' in url:
            return FakeResponse(_j(TT_COLLECTION_2), url)
        return FakeResponse(_j(TT_COLLECTION_1), url)
    if url.startswith('https://www.tiktok.com/tag/dance'):
        return FakeResponse(TT_TAG_PAGE, url)
    # tiktok app api
    if '/aweme/v1/multi/aweme/detail/' in url:
        return FakeResponse(_j({'aweme_details': [TT_AWEME_APP]}), url)
    if '/aweme/v1/music/aweme/' in url or '/aweme/v1/sticker/aweme/' in url \
            or '/aweme/v1/challenge/aweme/' in url:
        return FakeResponse(_j(TT_AWEME_LIST), url)
    if url.startswith('https://cdn.example.com/tt/captions.json'):
        return FakeResponse(_j(TT_CAPTIONS), url)
    # douyin
    if url.startswith('https://www.douyin.com/aweme/v1/web/aweme/detail/'):
        if 'aweme_id=7300000000000000021' in url:
            return FakeResponse(_j({}), url)
        return FakeResponse(_j(DOUYIN_DETAIL), url)
    # vm.tiktok redirects
    if url.startswith('https://vm.tiktok.com/ZMabc123'):
        return FakeResponse('', 'https://www.tiktok.com/@alice/video/7300000000000000001')
    if url.startswith('https://vm.tiktok.com/ZMloop'):
        return FakeResponse('', 'https://vm.tiktok.com/ZMloop')
    # tiktok live
    if url.startswith('https://webcast.tiktok.com/webcast/room/info'):
        if 'room_id=12345' in url:
            return FakeResponse(_j(TT_LIVE_INFO), url)
        if 'room_id=777' in url:
            return FakeResponse(_j(TT_LIVE_GUEST_INFO), url)
        return FakeResponse(_j(TT_LIVE_ENDED), url)
    if url.startswith('https://www.tiktok.com/api/live/detail/'):
        return FakeResponse(_j(TT_LIVE_FALLBACK), url)
    if url.startswith('https://m.tiktok.com/share/live/999'):
        return FakeResponse(TT_SIGI_EMPTY, url)
    if url.startswith('https://m.tiktok.com/share/live/777'):
        return FakeResponse(TT_SIGI_LIVE.replace('999', '777').replace('dave', 'erin'), url)
    # cbc article
    if url.startswith('https://www.cbc.ca/news/canada/article-title-1.123'):
        return FakeResponse(CBC_ARTICLE_PAGE, url)
    if url.startswith('https://www.cbc.ca/news/second-article-1.456'):
        return FakeResponse(CBC_ARTICLE_PAGE2, url)
    if url.startswith('http://tpfeed.cbc.ca/'):
        if 'clip222' in url:
            return FakeResponse(_j(CBC_TPFEED), url)
        return FakeResponse(_j({}), url)
    if url.startswith('http://feed.theplatform.com/'):
        return FakeResponse(_j(CBC_TP_FEED), url)
    # cbc player
    if url.startswith('https://www.cbc.ca/player/play/123456'):
        return FakeResponse(_cbc_player_page(CBC_CLIP), url)
    if url.startswith('https://www.cbc.ca/player/play/234567'):
        return FakeResponse(_cbc_player_page(CBC_CLIP_LIVE), url)
    if url.startswith('https://www.cbc.ca/player/play/345678'):
        return FakeResponse(_cbc_player_page(CBC_CLIP_TP), url)
    if url.startswith('https://cdn.example.com/cbc/asset-hls.json'):
        return FakeResponse(_j(CBC_ASSET_HLS), url)
    if url.startswith('https://cdn.example.com/cbc/asset-audio.json'):
        return FakeResponse(_j(CBC_ASSET_AUDIO), url)
    if url.startswith('https://cdn.example.com/cbc/asset-live.json'):
        return FakeResponse(_j(CBC_ASSET_LIVE), url)
    if url.startswith('https://cdn.example.com/cbc/master.m3u8'):
        return FakeResponse(CBC_M3U8, url)
    if url.startswith('https://cdn.example.com/cbc/live.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/cbc/high.mp4'):
        return FakeResponse('', url)
    if url.startswith('https://www.cbc.ca/player/news'):
        return FakeResponse(CBC_PLAYER_PLAYLIST_PAGE, url)
    # cbc gem
    if url.startswith('https://services.radio-canada.ca/ott/catalog/v2/gem/show/'):
        if 'olympics-12345' in url:
            return FakeResponse(_j(GEM_OLYMPICS_SHOW), url)
        for show, media in (('geo-show', 'geo123'), ('login-show', 'login123'),
                            ('err-show', 'err123')):
            if show in url:
                item = {**GEM_EPISODE_ITEM, 'url': show + '/s01e01',
                        'idMedia': media}
                return FakeResponse(_j({**GEM_SHOW, 'content': [
                    {'lineups': [{'items': [item]}]}]}), url)
        return FakeResponse(_j(GEM_SHOW), url)
    if url.startswith('https://services.radio-canada.ca/media/validation/v2/'):
        if 'idMedia=media123' in url:
            return FakeResponse(_j(GEM_MEDIA_OK), url)
        if 'idMedia=geo123' in url:
            return FakeResponse(_j(GEM_MEDIA_GEO), url)
        if 'idMedia=login123' in url:
            return FakeResponse(_j(GEM_MEDIA_LOGIN), url)
        if 'idMedia=err123' in url:
            return FakeResponse(_j(GEM_MEDIA_ERROR), url)
        return FakeResponse(_j(GEM_MEDIA_OK), url)
    if url.startswith('https://cdn.example.com/gem/master.m3u8'):
        return FakeResponse(GEM_M3U8, url)
    if url.startswith('https://gem.cbc.ca/standalone-show'):
        return FakeResponse(GEM_CONTENT_STANDALONE, url)
    if url.startswith('https://gem.cbc.ca/olympics-show'):
        return FakeResponse(GEM_CONTENT_OLYMPICS, url)
    if url.startswith('https://gem.cbc.ca/season-show'):
        return FakeResponse(GEM_CONTENT_SEASON, url)
    if url.startswith('https://gem.cbc.ca/live/111'):
        return FakeResponse(GEM_LIVE_PAGE, url)
    if url.startswith('https://gem.cbc.ca/live/222'):
        return FakeResponse(GEM_LIVE_FREETV_PAGE, url)
    if url.startswith('https://gem.cbc.ca/live/333'):
        return FakeResponse(GEM_LIVE_OFFLINE_PAGE, url)
    # cbc listen
    if url.startswith('https://www.cbc.ca/listen/api/v1/clips/123'):
        return FakeResponse(_j(CBC_LISTEN_API), url)
    if url.startswith('https://www.cbc.ca/listen/api/v1/clips/456'):
        return FakeResponse(_j({}), url)
    if url.startswith('https://www.cbc.ca/listen/cbc-podcasts/show/episode/456'):
        return FakeResponse(CBC_LISTEN_PAGE, url)
    raise ExtractorError('no fixture: ' + url)


InfoExtractor._request_webpage = fake_request


class _CookieJar:
    def set_cookie(self, cookie):
        pass

    def clear(self, **kwargs):
        pass

    def get_cookie_header(self, url):
        return ''


class _Cache:
    def store(self, *a, **k):
        pass

    def load(self, *a, **k):
        return k.get('default')


class FakeYDL:
    def __init__(self, params=None):
        self.params = {'geo_bypass': False, 'compat_opts': [], **(params or {})}
        self.cookiejar = _CookieJar()
        self.cache = _Cache()

    def to_screen(self, *a, **k):
        pass

    def write_debug(self, *a, **k):
        pass

    def report_warning(self, *a, **k):
        pass

    class Styles:
        EMPHASIS = 'emphasis'

    def _format_err(self, msg, style=None):
        return msg


APP_PARAMS = {'extractor_args': {'tiktok': {
    'app_info': ['iid123/musical_ly/35.1.3/2023501030/1233']}}}
SUB_PARAMS = {'writesubtitles': True}
APP_SUB_PARAMS = {**APP_PARAMS, **SUB_PARAMS}
SEC_UID = 'MS4wLjABAAAA' + 'a' * 64
SEC_UID_EMPTY = 'MS4wLjABAAAA' + 'b' * 64


def materialize(obj):
    import types
    if isinstance(obj, PagedList):
        return [materialize(x) for x in obj]
    if isinstance(obj, (types.GeneratorType, map)):
        return [materialize(x) for x in obj]
    if isinstance(obj, dict):
        return {k: materialize(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [materialize(x) for x in obj]
    return obj


def dump(obj):
    return json.dumps(materialize(obj), indent=1, sort_keys=True,
                      ensure_ascii=False, default=str)


def get_ie(key):
    from yt_dlp.extractor.tiktok import (
        DouyinIE, TikTokCollectionIE, TikTokEffectIE, TikTokIE,
        TikTokLiveIE, TikTokSoundIE, TikTokTagIE, TikTokUserIE, TikTokVMIE)
    from yt_dlp.extractor.cbc import (
        CBCGemContentIE, CBCGemIE, CBCGemLiveIE, CBCGemOlympicsIE,
        CBCGemPlaylistIE, CBCIE, CBCListenIE, CBCPlayerIE,
        CBCPlayerPlaylistIE)
    # key: (class, url, params)
    return {
        'tiktok-web': (TikTokIE, 'https://www.tiktok.com/@alice/video/7300000000000000001', None),
        'tiktok-web-subs': (TikTokIE, 'https://www.tiktok.com/@alice/video/7300000000000000001', SUB_PARAMS),
        'tiktok-private': (TikTokIE, 'https://www.tiktok.com/@alice/video/7300000000000000011', None),
        'tiktok-blocked': (TikTokIE, 'https://www.tiktok.com/@alice/video/7300000000000000012', None),
        'tiktok-classified': (TikTokIE, 'https://www.tiktok.com/@alice/video/7300000000000000007', None),
        'tiktok-app': (TikTokIE, 'https://www.tiktok.com/@bob/video/7300000000000000010', APP_SUB_PARAMS),
        'tiktok-user': (TikTokUserIE, 'https://www.tiktok.com/@alice', None),
        'tiktok-user-secuid': (TikTokUserIE, 'tiktokuser:' + SEC_UID, None),
        'tiktok-user-secuid-empty': (TikTokUserIE, 'tiktokuser:' + SEC_UID_EMPTY, None),
        'tiktok-user-private': (TikTokUserIE, 'https://www.tiktok.com/@privateuser', None),
        'tiktok-user-empty': (TikTokUserIE, 'https://www.tiktok.com/@emptyuser', None),
        'tiktok-user-embed': (TikTokUserIE, 'https://www.tiktok.com/@carol', None),
        'tiktok-sound': (TikTokSoundIE, 'https://www.tiktok.com/music/song-123456', APP_PARAMS),
        'tiktok-effect': (TikTokEffectIE, 'https://www.tiktok.com/sticker/effect-234567', APP_PARAMS),
        'tiktok-tag': (TikTokTagIE, 'https://www.tiktok.com/tag/dance', APP_PARAMS),
        'tiktok-collection': (TikTokCollectionIE, 'https://www.tiktok.com/@alice/collection/my-collection-12345', None),
        'douyin': (DouyinIE, 'https://www.douyin.com/video/7300000000000000020', SUB_PARAMS),
        'douyin-nocookies': (DouyinIE, 'https://www.douyin.com/video/7300000000000000021', None),
        'tiktok-vm': (TikTokVMIE, 'https://vm.tiktok.com/ZMabc123/', None),
        'tiktok-vm-loop': (TikTokVMIE, 'https://vm.tiktok.com/ZMloop/', None),
        'tiktok-live': (TikTokLiveIE, 'https://www.tiktok.com/@alice/live', None),
        'tiktok-live-guest': (TikTokLiveIE, 'https://m.tiktok.com/share/live/777', None),
        'tiktok-live-ended': (TikTokLiveIE, 'https://m.tiktok.com/share/live/999', None),
        'tiktok-live-offline': (TikTokLiveIE, 'https://www.tiktok.com/@frank/live', None),
        'cbc-article': (CBCIE, 'https://www.cbc.ca/news/canada/article-title-1.123', None),
        'cbc-article-tp': (CBCIE, 'https://www.cbc.ca/news/second-article-1.456', None),
        'cbc-player': (CBCPlayerIE, 'https://www.cbc.ca/player/play/123456', None),
        'cbc-player-live': (CBCPlayerIE, 'https://www.cbc.ca/player/play/234567', None),
        'cbc-player-tp': (CBCPlayerIE, 'cbcplayer:345678', None),
        'cbc-player-playlist': (CBCPlayerPlaylistIE, 'https://www.cbc.ca/player/news%2Ftop', None),
        'cbc-gem': (CBCGemIE, 'https://gem.cbc.ca/my-show/s01e02', None),
        'cbc-gem-geo': (CBCGemIE, 'https://gem.cbc.ca/geo-show/s01e01', None),
        'cbc-gem-login': (CBCGemIE, 'https://gem.cbc.ca/login-show/s01e01', None),
        'cbc-gem-error': (CBCGemIE, 'https://gem.cbc.ca/err-show/s01e01', None),
        'cbc-gem-playlist': (CBCGemPlaylistIE, 'https://gem.cbc.ca/my-show/s01', None),
        'cbc-gem-content': (CBCGemContentIE, 'https://gem.cbc.ca/standalone-show', None),
        'cbc-gem-content-olympics': (CBCGemContentIE, 'https://gem.cbc.ca/olympics-show', None),
        'cbc-gem-content-season': (CBCGemContentIE, 'https://gem.cbc.ca/season-show', None),
        'cbc-gem-olympics': (CBCGemOlympicsIE, 'https://gem.cbc.ca/olympics-12345/s01e12345', None),
        'cbc-gem-olympics-upcoming': (CBCGemOlympicsIE, 'https://gem.cbc.ca/olympics-12345/s01e67890', None),
        'cbc-gem-live': (CBCGemLiveIE, 'https://gem.cbc.ca/live/111', None),
        'cbc-gem-live-freetv': (CBCGemLiveIE, 'https://gem.cbc.ca/live/222', None),
        'cbc-gem-live-offline': (CBCGemLiveIE, 'https://gem.cbc.ca/live/333', None),
        'cbc-listen': (CBCListenIE, 'https://www.cbc.ca/listen/cbc-podcasts/show-name/episode-name/123', None),
        'cbc-listen-fallback': (CBCListenIE, 'https://www.cbc.ca/listen/cbc-podcasts/show/episode/456', None),
    }[key]


def main():
    cases = sys.argv[1:] or None
    import inspect
    src = inspect.getsource(get_ie)
    keys = []
    for line in src.splitlines():
        if "': (" in line:
            keys.append(line.split("'")[1])
    for key in keys:
        if cases and key not in cases:
            continue
        cls, url, params = get_ie(key)
        ie = cls(FakeYDL(params))
        try:
            info = ie.extract(url)
            text = dump(info)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(text)


if __name__ == '__main__':
    main()
