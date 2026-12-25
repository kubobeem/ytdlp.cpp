"""Oracle for the C++ group29 port: run Python yt-dlp's real
extractors (vimeo.py / kick.py / nebula.py) on the same fixtures the
C++ tests embed, and dump JSON.

Usage: python3 cpp/scripts/oracle_group29.py [case ...]

No real site is contacted: InfoExtractor._request_webpage is replaced
by a fixture router. The upstream package lives at
~/workspace/ytdlp-cpp/yt_dlp (identical extractor sources to
~/workspace/ytdlp-cpp/upstream-yt_dlp/extractor/).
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

MPD = """<?xml version="1.0" encoding="UTF-8"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>"""


def _j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- vimeo ----
# Fixture JWT (exp far in the future; not a real credential).
VIEWER = {
    'jwt': 'eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.eyJleHAiOjk5OTk5OTk5OTl9.fixture-signature',
    'xsrft': 'xsrf-fixture',
}

VIMEO_CONFIG = {
    'video': {
        'id': 123456789,
        'title': 'Vimeo Title',
        'duration': 62,
        'owner': {'name': 'Owner Name', 'url': 'https://vimeo.com/ownername'},
        'thumbs': {
            '640': 'https://cdn.example.com/vimeo/640.jpg',
            '1280': 'https://cdn.example.com/vimeo/1280.jpg',
        },
        'thumbnail': 'https://cdn.example.com/vimeo/thumb.jpg',
        'thumbnail_url': 'https://cdn.example.com/vimeo/thumb2.jpg',
        'files': {
            'progressive': [
                {'url': 'https://cdn.example.com/vimeo/prog720.mp4', 'quality': '720p',
                 'width': 1280, 'height': 720, 'fps': 30, 'bitrate': 2500},
                {'quality': '360p'},
            ],
            'hls': {'cdns': {'akfire': {'url': 'https://cdn.example.com/vimeo/master.m3u8'}}},
            'dash': {'cdns': {'fastly': {'url': 'https://cdn.example.com/vimeo/master.mpd'}}},
        },
    },
    'request': {
        'text_tracks': [
            {'lang': 'en', 'url': '/texttrack/en.vtt'},
            {'lang': 'en', 'url': 'https://cdn.example.com/vimeo/en2.vtt'},
            {'lang': 'ja', 'url': '/texttrack/ja.vtt'},
        ],
    },
    'embed': {
        'chapters': [
            {'title': 'Main', 'timecode': '30'},
            {'title': 'Intro', 'timecode': 0},
            {'title': 'Broken'},
        ],
    },
}

VIMEO_CONFIG_LIVE = {
    'video': {
        'id': 1108792268,
        'title': 'Live Title',
        'duration': 0,
        'owner': {'name': 'Live Owner', 'url': 'https://vimeo.com/liveowner'},
        'live_event': {
            'status': 'started',
            'ingest': {'scheduled_start_time': '2025-08-10T10:00:00Z'},
            'archive': {'status': 'done',
                        'source_url': 'https://cdn.example.com/vimeo/archive.mp4'},
        },
        'files': {
            'progressive': [],
            'hls': {'cdns': {'akfire': {'url': 'https://cdn.example.com/vimeo/live.m3u8'}}},
        },
    },
    'request': {},
}

VIMEO_CONFIG_RENTED = {
    'video': {
        'id': 555000111,
        'title': 'Trailer Title',
        'duration': 30,
        'owner': {'name': 'Owner Name', 'url': 'https://vimeo.com/ownername'},
        'vod': {'is_trailer': True, 'feature_id': 999888777},
        'files': {'progressive': [
            {'url': 'https://cdn.example.com/vimeo/trailer.mp4', 'quality': '720p',
             'width': 1280, 'height': 720, 'fps': 30, 'bitrate': 2500},
        ]},
    },
    'request': {},
    'user': {'purchased': True},
}

VIMEO_PLAYER_PAGE = (
    '<html><body><script>var config = ' + _j(VIMEO_CONFIG) + ';</script></body></html>')
VIMEO_PLAYER_PASSWORD_PAGE = (
    '<html><body><script>var config = {"view": 4};</script></body></html>')

VIMEO_WEB_PAGE = (
    '<html><head>'
    '<script type="application/ld+json">{"@context": "https://schema.org", '
    '"@type": "VideoObject", "name": "JSON-LD Title", '
    '"description": "JSON-LD description.", '
    '"thumbnailUrl": "https://cdn.example.com/vimeo/ld.jpg", '
    '"uploadDate": "2020-01-01T00:00:00Z", "duration": "PT62S", '
    '"author": {"name": "LD Author"}}</script>'
    '<link rel="license" href="https://creativecommons.org/licenses/by/4.0/">'
    '</head><body>'
    '<script>vimeo.clip_page_config = {"player": '
    '{"config_url": "https://player.vimeo.com/video/123456789/config"}, '
    '"cc_license": "by", "clip": {"uploaded_on": "2023-01-02T03:04:05Z", '
    '"description": "<p>Clip <b>desc</b></p>"}};</script>'
    '<div>UserPlays:1234 UserLikes:56 UserComments:7</div>'
    '</body></html>')

VIMEO_CHANNEL_VIDEO_PAGE = (
    '<html><head><meta name="description" content="Meta description."></head><body>'
    '<div data-config-url="https://player.vimeo.com/video/123456789/config"></div>'
    '<div class="description">Channel <b>desc</b></div>'
    '<time datetime="2022-03-04T05:06:07Z"></time>'
    '<div>UserPlays:99</div>'
    '</body></html>')

VIMEO_API_PAGE = '<html><body>No config here</body></html>'

VIMEO_SEED_FAILED_PAGE = (
    '<html><body><script>vimeo.config = {"seed_status": '
    '{"state": "failed", "title": "Video unavailable"}};</script></body></html>')

VIMEO_RENTED_PAGE = (
    '<html><body><div>You rented this title.</div>'
    '<script>vimeo.clip_page_config = {"player": '
    '{"config_url": "https://player.vimeo.com/video/555000111/config"}, '
    '"clip": {"uploaded_on": "2023-01-02T03:04:05Z", "description": "Trailer desc"}};'
    '</script></body></html>')

# _extract_from_api with config_url (unlisted hash path)
VIMEO_API_CONFIG = {
    'config_url': 'https://player.vimeo.com/video/123456789/config',
    'description': 'API description.',
    'license': 'by-sa',
    'release_time': '2023-02-03T04:05:06Z',
    'created_time': '2023-01-02T03:04:05Z',
    'stats': {'plays': 999},
    'metadata': {'connections': {
        'comments': {'total': 11},
        'likes': {'total': 22},
    }},
}

# _extract_from_api without config_url (_parse_api_response)
VIMEO_API_FILES = {
    'name': 'API Title',
    'description': 'API files description.',
    'license': 'by',
    'duration': 100,
    'release_time': '2023-02-03T04:05:06Z',
    'created_time': '2023-01-02T03:04:05Z',
    'stats': {'plays': 555},
    'user': {'name': 'API User', 'link': 'https://vimeo.com/apiuser'},
    'live': {'status': 'done', 'scheduled_start_time': 1675390000},
    'pictures': {'sizes': [
        {'link': 'https://cdn.example.com/vimeo/pic640.jpg', 'width': 640, 'height': 360},
        {'link': 'not a url', 'width': 1, 'height': 1},
        {'link': 'https://cdn.example.com/vimeo/pic1280.jpg', 'width': 1280, 'height': 720},
    ]},
    'play': {
        'hls': {'link': 'https://cdn.example.com/vimeo/api-master.m3u8', 'quality': 'hls'},
        'dash': {'link': 'https://cdn.example.com/vimeo/api-master.mpd', 'quality': 'dash'},
        'progressive': [
            {'link': 'https://cdn.example.com/vimeo/api720.mp4', 'quality': '720p',
             'type': 'video/mp4', 'codec': 'H264', 'width': 1280, 'height': 720,
             'size': 10485760, 'fps': 30, 'public_name': '720p'},
        ],
    },
    'files': [
        {'link': 'https://cdn.example.com/vimeo/api720.mp4', 'quality': '720p'},
        {'link': 'https://cdn.example.com/vimeo/api360.mp4', 'quality': '360p',
         'type': 'video/mp4', 'codec': 'h264', 'width': 640, 'height': 360,
         'size': 5242880, 'fps': 30, 'rendition': '360p-rendition'},
    ],
    'download': [
        {'link': 'https://cdn.example.com/vimeo/api-source.mov', 'quality': 'source',
         'type': 'video/quicktime', 'codec': 'prores', 'width': 1920, 'height': 1080,
         'size': 104857600, 'fps': 24, 'public_name': 'Original'},
    ],
    'metadata': {'connections': {
        'comments': {'total': 3},
        'likes': {'total': 4},
        'texttracks': {'total': 2},
    }},
}

VIMEO_TEXTTRACKS = {'data': [
    {'language': 'en', 'link': 'https://cdn.example.com/vimeo/api-en.vtt',
     'display_language': 'English'},
    {'language': 'ja', 'link': 'https://cdn.example.com/vimeo/api-ja.vtt',
     'display_language': 'Japanese'},
    {'language': 'fr', 'link': 'not a url', 'display_language': 'French'},
]}

VIMEO_LIST_PAGE1 = (
    '<html><head><link rel="alternate" type="application/rss+xml" '
    'title="Vimeo Tributes" href="https://vimeo.com/channels/tributes/videos/rss">'
    '</head><body>'
    '<div id="clip_111"><a href="/channels/tributes/111" title="First Clip">x</a></div>'
    '<div id="clip_222"><a href="/channels/tributes/222">y</a></div>'
    '<a href="/channels/tributes/videos/page:2/" rel="next">Next</a>'
    '</body></html>')
VIMEO_LIST_PAGE2 = (
    '<html><body><div id="clip_333"></div><span id=\'clip_444\'></span></body></html>')
VIMEO_USER_PAGE = (
    '<html><body><a href="/nkistudio" class="user">AKAMA</a>'
    '<div id="clip_555"><a href="/555" title="User Clip">x</a></div>'
    '</body></html>')
VIMEO_GROUP_PAGE = (
    '<html><head><link rel="alternate" title="Vimeo Meetup!" href="x"></head><body>'
    '<div id="clip_666"><a href="/groups/meetup/666" title="Group Clip">x</a></div>'
    '</body></html>')
VIMEO_LIKES_PAGE = (
    '<html><head><link rel="alternate" title="Likes Title" href="x"></head><body>'
    '<div id="clip_777"><a href="/777" title="Liked Clip">x</a></div>'
    '</body></html>')

ALBUM_ANYBODY = {'name': 'Staff Favorites', 'description': 'Album description.',
                  'privacy': {'view': 'anybody'}}
ALBUM_VIDEOS = {'data': [
    {'link': 'https://vimeo.com/111', 'uri': '/videos/111'},
    {'link': 'https://vimeo.com/222', 'uri': '/videos/222'},
    {'uri': '/videos/333'},
]}
ALBUM_PASSWORD = {'name': 'Secret Album', 'description': 'Secret description.',
                  'privacy': {'view': 'password'}}
ALBUM_EMBED_VIDEOS = {'data': [
    {'link': 'https://vimeo.com/505682113', 'uri': '/videos/505682113'},
    {'link': 'https://vimeo.com/xyz'},
]}

REVIEW_DATA = {'clipData': {
    'configUrl': 'https://player.vimeo.com/video/123456789/config',
    'description': '<p>Review <b>desc</b></p>',
    'unlistedHash': 'abcdef0123',
}}

VHX_PAGE = (
    '<html><body><script>window.OTTData = '
    '{"config_url": "https://player.vimeo.com/video/123456789/config"};'
    '</script></body></html>')

PRO_EMBED_PAGE = (
    '<html><head><meta name="description" content="Pro description."></head><body>'
    '<iframe src="https://player.vimeo.com/video/68093876?h=abc123" width="640"></iframe>'
    '</body></html>')
PRO_PLAIN_PAGE = '<html><body>No embed here</body></html>'
PRO_PASSWORD_PAGE = (
    '<html><body><form method="post" action="">'
    '<input type="hidden" name="token" value="tok123">'
    '<input type="password" name="password">'
    '</form></body></html>')

EVENT_ANYBODY = {
    'title': 'Event Title',
    'stream_description': 'Event description.',
    'schedule': {'start_time': '2025-05-07T10:00:00Z'},
    'stream_privacy': {'view': 'anybody', 'embed': 'public'},
    'clip_to_play': {'uri': '/videos/1082194134', 'live': {'status': 'done'}},
}
EVENT_VIDEOS_DONE = {'data': [
    {'uri': '/videos/1082194134:abcdef0123', 'live': {'status': 'done'},
     'config_url': 'https://player.vimeo.com/video/123456789/config'},
], 'paging': {'next': None}}
EVENT_LIVE = {
    'title': 'Live Event',
    'stream_description': 'Live event description.',
    'schedule': {'start_time': '2025-08-10T10:00:00Z'},
    'stream_privacy': {'view': 'anybody', 'embed': 'public'},
    'clip_to_play': {'uri': '/videos/1108792268', 'live': {'status': 'streaming'}},
}
EVENT_VIDEOS_LIVE = {'data': [
    {'uri': '/videos/1108792268', 'live': {'status': 'streaming'},
     'config_url': 'https://player.vimeo.com/video/1108792268/config'},
], 'paging': {'next': None}}
EVENT_EMBED = {
    'title': 'Embed Event',
    'stream_description': 'Embed event description.',
    'schedule': {'start_time': '2025-04-10T10:00:00Z'},
    'stream_privacy': {'view': 'embed_only', 'embed': 'public'},
    'clip_to_play': {'uri': '/videos/1071439154', 'live': {'status': 'done'}},
}
EVENT_EMBED_PAGE = (
    '<html><body><div data-config-url="https://player.vimeo.com/video/123456789/config">'
    '</div></body></html>')
EVENT_UPCOMING = {
    'title': 'Upcoming Event',
    'stream_description': 'Upcoming description.',
    'schedule': {'start_time': '2099-01-01T00:00:00Z'},
    'stream_privacy': {'view': 'anybody', 'embed': 'public'},
    'clip_to_play': {'uri': '/videos/123', 'live': {'status': 'unavailable'}},
}
EVENT_NOBODY = {
    'title': 'Private Event',
    'stream_privacy': {'view': 'nobody', 'embed': 'private'},
    'clip_to_play': {},
}
EVENT_UNLISTED = {
    'title': 'Unlisted Event',
    'stream_description': 'Unlisted description.',
    'schedule': {'start_time': '2021-01-07T10:00:00Z'},
    'stream_privacy': {'view': 'unlisted', 'embed': 'public'},
    'clip_to_play': {'uri': '/videos/498149131:544f26a12f', 'live': {'status': 'done'}},
}

# ---- kick ----
KICK_CHANNEL_LIVE = {
    'id': 4124791,
    'followers_count': 123456,
    'verified': True,
    'playback_url': 'https://cdn.example.com/kick/live.m3u8',
    'user': {'username': 'Coringa', 'bio': '<p>Live <b>bio</b></p>'},
    'livestream': {
        'id': 123735729,
        'session_title': '<b>Live</b> Title',
        'is_mature': True,
        'categories': [{'name': 'Just Chatting'}, {'name': ''}],
        'viewer_count': 4242,
        'start_time': '2025-01-02T03:04:05Z',
        'created_at': '2025-01-02T03:00:00Z',
        'tags': ['<i>tag1</i>', 'tag2', ''],
        'thumbnail': {'url': 'https://cdn.example.com/kick/live.jpg'},
    },
}
KICK_CHANNEL_OFFLINE = {'id': 999, 'user': {'username': 'Offline'}, 'livestream': None}
KICK_CREATOR = {'id': 668, 'user': {'username': 'xQc'}}

KICK_VOD_ID = '01a0251f-ef48-702d-9289-d66922da0e84'
KICK_VOD_ID2 = '01a0251f-ef48-702d-9289-d66922da0e85'
KICK_VIDEO_DATA = {
    'id': KICK_VOD_ID,
    'title': '<b>VOD</b> Title',
    'status': 'public',
    'is_mature': True,
    'category': {'name': 'Just Chatting'},
    'duration': 42250,
    'is_live': False,
    'tags': ['vod-tag'],
    'thumbnail': {'srcSet': 'https://cdn.example.com/kick/720.jpg 1280w, '
                            'https://cdn.example.com/kick/360.jpg 640w'},
    'start_time': '2026-08-21T10:00:00Z',
    'viewer_count': 98765,
    'channel': {'username': 'xQc', 'slug': 'xqc'},
}
KICK_VIDEO_DATA2 = {
    'id': KICK_VOD_ID2,
    'title': 'Second VOD',
    'status': 'sub_only',
    'is_mature': False,
    'duration': 100,
    'start_time': '2026-08-22T10:00:00Z',
    'viewer_count': 111,
    'channel': {'username': 'xQc', 'slug': 'xqc'},
}
KICK_VIDEOS = {'data': [KICK_VIDEO_DATA, KICK_VIDEO_DATA2]}
KICK_PLAYBACK = {
    'video_session': {'creator_id': '668'},
    'playback_url': {'vod': 'https://cdn.example.com/kick/vod.m3u8'},
}
KICK_PLAYBACK_SUB = {
    'video_session': {'creator_id': '668'},
    'playback_url': {'vod': None},
}
KICK_PLAYBACK_ERROR = {'data': {'type': 'error', 'details': 'Video not found'}}

KICK_CLIP = {'clip': {
    'title': '<b>Clip</b> Title',
    'is_mature': True,
    'category': {'name': 'VALORANT'},
    'duration': 35,
    'likes_count': 123,
    'views_count': 4567,
    'thumbnail_url': 'https://cdn.example.com/kick/clip.jpg',
    'created_at': '2023-04-26T10:00:00Z',
    'playback_url': 'https://cdn.example.com/kick/clip.m3u8',
    'channel': {'username': 'Mxddy', 'slug': 'mxddy', 'id': 133789},
}}
KICK_CLIP_MP4 = {'clip': {
    'title': 'MP4 Clip',
    'duration': 10,
    'clip_url': 'https://cdn.example.com/kick/clip.mp4',
    'channel': {'username': 'Destiny', 'slug': 'destiny', 'id': 1772249},
}}
KICK_CLIP_ERROR = {'message': '<b>Clip</b> not found'}
KICK_CLIPS_PAGE1 = {'data': {
    'clips': [
        {'id': 'clip_AAA111', 'title': 'First Clip', 'duration': 20,
         'likes': 5, 'views': 100, 'created_at': '2024-01-01T00:00:00Z',
         'channel': {'username': 'xQc', 'slug': 'xqc', 'id': 668}},
        {'id': 'clip_BBB222', 'title': 'Second Clip', 'duration': 30,
         'channel': {'username': 'xQc', 'slug': 'xqc', 'id': 668}},
    ],
    'cursor': 'cursor-fixture',
}}
KICK_CLIPS_PAGE2 = {'data': {
    'clips': [
        {'id': 'clip_CCC333', 'title': 'Third Clip', 'duration': 40,
         'channel': {'username': 'xQc', 'slug': 'xqc', 'id': 668}},
    ],
    'cursor': None,
}}

# ---- nebula ----
NEBULA_TOKEN = {'token': 'fixture-token'}
NEBULA_EPISODE = {
    'id': 'video:84ed544d-4afd-4723-8cd5-2b95261f0abf',
    'slug': 'that-time-disney-remade-beauty-and-the-beast',
    'title': 'That Time Disney Remade Beauty and the Beast',
    'description': 'Episode description.',
    'published_at': '2018-07-31T00:00:00Z',
    'duration': 2212,
    'channel_slug': 'lindsayellis',
    'channel_title': 'Lindsay Ellis',
    'images': {'thumbnail': {'src': 'https://cdn.example.com/nebula/thumb.jpg'}},
    'order': 3,
    'zype_id': '5c271b40b13fd613090034fd',
    'share_url': 'https://nebula.tv/videos/that-time-disney-remade-beauty-and-the-beast',
}
NEBULA_EPISODE2 = {
    'id': 'video:b96c5714-9e2b-4ec3-b3f1-20f6e89cc553',
    'slug': 'money-episode-1-the-draw',
    'title': 'Episode 1: The Draw',
    'description': 'Money description.',
    'published_at': '2020-03-23T00:00:00Z',
    'duration': 825,
    'channel_slug': 'tom-scott-presents-money',
    'channel_title': 'Tom Scott Presents: Money',
    'images': {'thumbnail': {'src': 'https://cdn.example.com/nebula/money.jpg'}},
}
NEBULA_LESSON = {
    'type': 'lesson',
    'id': 'video:d7432cdc-c608-474d-942c-f74345daed7b',
    'slug': '14',
    'title': 'Photos, Sculpture, and Video',
    'description': 'Lesson description.',
    'published_at': '2021-01-01T00:00:00Z',
    'duration': 646,
    'class_slug': 'copyright-for-fun-and-profit',
    'channel_title': 'Copyright for Fun and Profit',
    'images': {'thumbnail': {'src': 'https://cdn.example.com/nebula/lesson.jpg'}},
    'order': 14,
}
NEBULA_PODCAST = {
    'type': 'podcast_episode',
    'id': '018f65f0-0033-4021-8f87-2d132beb19aa',
    'episode_url': 'https://cdn.example.com/nebula/episode.mp3',
    'title': 'Podcast Episode',
    'description': 'Podcast description.',
    'published_at': '2020-09-02T00:00:00Z',
    'duration': 1546,
    'channel_id': 'extremitiespodcast',
    'channel_title': 'Extremities',
    'assets': {'regular': 'https://cdn.example.com/nebula/podcast.jpg'},
}
NEBULA_PODCAST_ART19 = dict(
    NEBULA_PODCAST,
    episode_url='https://art19.com/shows/extremities/episodes/'
                '018f65f0-0033-4021-8f87-2d132beb19aa')
NEBULA_PODCAST_PREMIUM = dict(NEBULA_PODCAST, episode_url=None, premium=True)
NEBULA_UNEXPECTED = {'type': 'mystery', 'id': 'x'}

NEBULA_SUBS_PAGE1 = {
    'results': [NEBULA_EPISODE],
    'next': 'https://content.api.nebula.app/video_episodes/?page=2',
}
NEBULA_SUBS_PAGE2 = {'results': [NEBULA_EPISODE2], 'next': None}

NEBULA_CHANNEL = {
    'id': 'channel-uuid-1',
    'type': 'channel',
    'title': 'Lindsay Ellis',
    'description': 'Channel description.',
}
NEBULA_CHANNEL_EPISODES = {'results': [NEBULA_EPISODE, NEBULA_EPISODE2], 'next': None}
NEBULA_CLASS_CHANNEL = {
    'id': 'class-uuid-1',
    'type': 'class',
    'title': 'Copyright for Fun and Profit',
    'description': 'Class description.',
    'lessons': [
        dict(NEBULA_LESSON, share_url='https://nebula.tv/copyright-for-fun-and-profit/14'),
    ],
}
NEBULA_PODCAST_CHANNEL = {
    'id': 'podcast-uuid-1',
    'type': 'podcast_channel',
    'title': 'Extremities',
    'description': 'Podcast channel description.',
}
NEBULA_PODCAST_EPISODES = {'results': [
    {'share_url': 'https://nebula.tv/extremitiespodcast/pyramiden'},
    {'share_url': None},
    {'share_url': 'https://nebula.tv/extremitiespodcast/second'},
], 'next': None}

NEBULA_SEASON = {
    'title': 'Tag: All Stars',
    'description': 'Season description.',
    'episodes': [
        {'video': NEBULA_EPISODE},
        {'video': {'id': None}},
        {'other': 1},
    ],
    'extras': [
        {'items': [dict(NEBULA_EPISODE2, share_url=None,
                        app_path='/videos/money-episode-1-the-draw')]},
    ],
    'trailers': [
        {'id': 'video:trailer-uuid', 'slug': 'season-trailer', 'title': 'Trailer',
         'channel_slug': 'jetlag', 'channel_title': 'Jet Lag'},
    ],
}


class _Cache:
    def load(self, *args, **kwargs):
        return None

    def store(self, *args, **kwargs):
        pass


class _CookieJar:
    def get_cookie_header(self, url):
        return ''


class FakeYDL:
    """Minimal stand-in for test.helper.FakeYDL (not in this tree)."""

    class Styles:
        EMPHASIS = 'emphasis'

    def __init__(self, params=None):
        self.params = {'http_headers': {}, 'compat_opts': set(),
                       'extractor_args': {}, **(params or {})}
        self.cache = _Cache()
        self.cookiejar = _CookieJar()
        self._first_webpage_request = True

    def to_screen(self, *args, **kwargs):
        pass

    def to_stderr(self, *args, **kwargs):
        pass

    def write_debug(self, *args, **kwargs):
        pass

    def report_warning(self, *args, **kwargs):
        pass

    def deprecation_warning(self, *args, **kwargs):
        pass

    def _format_err(self, msg, *args, **kwargs):
        return msg


class FakeResponse:
    def __init__(self, text, url):
        from email.message import Message
        self._io = io.BytesIO(text.encode('utf-8') if isinstance(text, str) else text)
        self.headers = Message()
        self.url = url
        self.status = 200
        self.reason = 'OK'
        self.extensions = {}

    def read(self, n=-1):
        return self._io.read(n)

    def close(self):
        pass

    def geturl(self):
        return self.url


_review_locked_calls = {'count': 0}


def fake_request(self, url_or_request, video_id, note=None, errnote=None,
                 fatal=True, data=None, headers=None, query=None, extensions=None,
                 **kwargs):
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

    def resp(text):
        return FakeResponse(text, url)

    # ---- vimeo ----
    if url.startswith('https://vimeo.com/_next/viewer'):
        return resp(_j(VIEWER))
    if url.startswith('https://player.vimeo.com/video/123456789/config'):
        return resp(_j(VIMEO_CONFIG))
    if url.startswith('https://player.vimeo.com/video/1108792268/config'):
        return resp(_j(VIMEO_CONFIG_LIVE))
    if url.startswith('https://player.vimeo.com/video/555000111/config'):
        return resp(_j(VIMEO_CONFIG_RENTED))
    if url.startswith('https://cdn.example.com/vimeo/master.m3u8'):
        return resp(M3U8_MASTER)
    if url.startswith('https://cdn.example.com/vimeo/live.m3u8'):
        return resp(M3U8_MASTER)
    if url.startswith('https://cdn.example.com/vimeo/api-master.m3u8'):
        return resp(M3U8_MASTER)
    if url.startswith('https://cdn.example.com/vimeo/master.mpd'):
        return resp(MPD)
    if url.startswith('https://cdn.example.com/vimeo/api-master.mpd'):
        return resp(MPD)
    if url.startswith('https://api.vimeo.com/videos/123456789:abcdef0123'):
        return resp(_j(VIMEO_API_CONFIG))
    if url.startswith('https://api.vimeo.com/videos/987654321/texttracks'):
        return resp(_j(VIMEO_TEXTTRACKS))
    if url.startswith('https://api.vimeo.com/videos/987654321'):
        return resp(_j(VIMEO_API_FILES))
    if url == 'https://player.vimeo.com/video/123456789':
        return resp(VIMEO_PLAYER_PAGE)
    if url == 'https://player.vimeo.com/video/68375962':
        return resp(VIMEO_PLAYER_PASSWORD_PAGE)
    if url == 'https://player.vimeo.com/video/68375962/check-password':
        return resp(_j(VIMEO_CONFIG))
    if url == 'https://player.vimeo.com/video/68375963':
        return resp(VIMEO_PLAYER_PASSWORD_PAGE)
    if url == 'https://player.vimeo.com/video/68375963/check-password':
        return resp('false')
    if url in ('https://vimeo.com/123456789',
               'https://vimeo.com/ondemand/20704',
               'https://vimeo.com/user1234567/my-video',
               'https://vimeo.com/album/2632481/123456789'):
        return resp(VIMEO_WEB_PAGE)
    if url == 'https://vimeo.com/channels/keypeele/123456789':
        return resp(VIMEO_CHANNEL_VIDEO_PAGE)
    if url == 'https://vimeo.com/987654321':
        return resp(VIMEO_API_PAGE)
    if url == 'https://vimeo.com/111222333':
        return resp(VIMEO_SEED_FAILED_PAGE)
    if url == 'https://vimeo.com/555000111':
        return resp(VIMEO_RENTED_PAGE)
    if url.startswith('https://vimeo.com/channels/tributes/videos/page:1/'):
        return resp(VIMEO_LIST_PAGE1)
    if url.startswith('https://vimeo.com/channels/tributes/videos/page:2/'):
        return resp(VIMEO_LIST_PAGE2)
    if url.startswith('https://vimeo.com/nkistudio/videos/page:1/'):
        return resp(VIMEO_USER_PAGE)
    if url.startswith('https://vimeo.com/groups/meetup/videos/page:1/'):
        return resp(VIMEO_GROUP_PAGE)
    if url.startswith('https://vimeo.com/user755559/likes/page:1/'):
        return resp(VIMEO_LIKES_PAGE)
    # albums
    if url.startswith('https://vimeo.com/showcase/BethelTally/auth'):
        return resp(_j({'metadata': {'id': 11547429}}))
    if url.startswith('https://vimeo.com/showcase/3253534/auth'):
        return resp(_j({'hashed_pass': 'hashed-fixture'}))
    if url.startswith('https://api.vimeo.com/albums/2632481/videos'):
        return resp(_j(ALBUM_VIDEOS))
    if url.startswith('https://api.vimeo.com/albums/2632481'):
        return resp(_j(ALBUM_ANYBODY))
    if url.startswith('https://api.vimeo.com/albums/3253534/videos'):
        return resp(_j({'data': [{'link': 'https://vimeo.com/111', 'uri': '/videos/111'}]}))
    if url.startswith('https://api.vimeo.com/albums/3253534'):
        return resp(_j(ALBUM_PASSWORD))
    if url.startswith('https://api.vimeo.com/albums/10677689/videos'):
        return resp(_j(ALBUM_EMBED_VIDEOS))
    if url.startswith('https://api.vimeo.com/albums/10677689'):
        return resp(_j(ALBUM_ANYBODY))
    if url.startswith('https://api.vimeo.com/albums/11547429/videos'):
        return resp(_j({'data': [{'link': 'https://vimeo.com/888', 'uri': '/videos/888'}]}))
    if url.startswith('https://api.vimeo.com/albums/11547429'):
        return resp(_j({'name': 'BethelTally Homegoing Services',
                        'description': 'Church description.',
                        'privacy': {'view': 'anybody'}}))
    # review
    if url.startswith('https://vimeo.com/user170863801/review/data/996447483/'):
        return resp(_j(REVIEW_DATA))
    if url.startswith('https://vimeo.com/user37284429/review/data/138823582/'):
        _review_locked_calls['count'] += 1
        if _review_locked_calls['count'] == 1:
            return resp(_j({'isLocked': True}))
        return resp(_j(REVIEW_DATA))
    if url == 'https://vimeo.com/138823582/password':
        return resp('')
    # vhx / pro
    if url.startswith('https://embed.vhx.tv/videos/2251259'):
        return resp(VHX_PAGE)
    if url.startswith('http://vimeopro.com/openstreetmapus/'):
        return resp(PRO_EMBED_PAGE)
    if url.startswith('https://vimeopro.com/plainuser/'):
        return resp(PRO_PLAIN_PAGE)
    if url.startswith('https://vimeopro.com/cadfem/'):
        return resp(PRO_EMBED_PAGE if data else PRO_PASSWORD_PAGE)
    if url.startswith('https://vimeopro.com/noembed/'):
        return resp(PRO_PLAIN_PAGE)
    # events
    if url.startswith('https://api.vimeo.com/live_events/5116195/videos'):
        return resp(_j(EVENT_VIDEOS_DONE))
    if url.startswith('https://api.vimeo.com/live_events/5116195'):
        return resp(_j(EVENT_ANYBODY))
    if url.startswith('https://api.vimeo.com/live_events/4768062/videos'):
        return resp(_j(EVENT_VIDEOS_LIVE))
    if url.startswith('https://api.vimeo.com/live_events/4768062'):
        return resp(_j(EVENT_LIVE))
    if url.startswith('https://api.vimeo.com/live_events/5034253'):
        return resp(_j(EVENT_EMBED))
    if url.startswith('https://vimeo.com/event/5034253/embed'):
        return resp(EVENT_EMBED_PAGE)
    if url.startswith('https://api.vimeo.com/live_events/5120811'):
        return resp(_j(EVENT_UPCOMING))
    if url.startswith('https://api.vimeo.com/live_events/9999999'):
        return resp(_j(EVENT_NOBODY))
    if url.startswith('https://api.vimeo.com/live_events/595460'):
        return resp(_j(EVENT_UNLISTED))

    # ---- kick ----
    if url.startswith('https://kick.com/api/v2/channels/coringa'):
        return resp(_j(KICK_CHANNEL_LIVE))
    if url.startswith('https://kick.com/api/v2/channels/offlinechan'):
        return resp(_j(KICK_CHANNEL_OFFLINE))
    if url.startswith('https://kick.com/api/v2/channels/xqc'):
        return resp(_j(KICK_CREATOR))
    if url.startswith('https://cdn.example.com/kick/live.m3u8'):
        return resp(M3U8_MASTER)
    if url.startswith('https://cdn.example.com/kick/vod.m3u8'):
        return resp(M3U8_MASTER)
    if url.startswith('https://cdn.example.com/kick/clip.m3u8'):
        return resp(M3U8_MASTER)
    if url.startswith('https://web.kick.com/api/v1/stream/' + KICK_VOD_ID + '/playback'):
        return resp(_j(KICK_PLAYBACK))
    if url.startswith('https://web.kick.com/api/v1/stream/' + KICK_VOD_ID2 + '/playback'):
        return resp(_j(KICK_PLAYBACK_SUB))
    if url.startswith('https://web.kick.com/api/v1/stream/'):
        return resp(_j(KICK_PLAYBACK_ERROR))
    if url.startswith('https://web.kick.com/api/v1/channels/668/videos'):
        return resp(_j(KICK_VIDEOS))
    if url.startswith('https://web.kick.com/api/v1/channels/668/me'):
        return resp(_j({'data': {}}))
    if url.startswith('https://web.kick.com/api/v1/channels/668/clips'):
        if 'cursor=cursor-fixture' in url:
            return resp(_j(KICK_CLIPS_PAGE2))
        return resp(_j(KICK_CLIPS_PAGE1))
    if url.startswith('https://kick.com/api/v2/clips/clip_01GYXVB5Y8PWAPWCWMSBCFB05X'):
        return resp(_j(KICK_CLIP))
    if url.startswith('https://kick.com/api/v2/clips/clip_MP4CASE'):
        return resp(_j(KICK_CLIP_MP4))
    if url.startswith('https://kick.com/api/v2/clips/clip_MISSING'):
        return resp(_j(KICK_CLIP_ERROR))

    # ---- nebula ----
    if url.startswith('https://users.api.nebula.app/api/v1/authorization/'):
        return resp(_j(NEBULA_TOKEN))
    if url.startswith('https://content.api.nebula.app/videos/video:'
                      '84ed544d-4afd-4723-8cd5-2b95261f0abf/manifest.m3u8'):
        return resp(M3U8_MASTER)
    if url.startswith('https://content.api.nebula.app/videos/video:'
                      'd7432cdc-c608-474d-942c-f74345daed7b/manifest.m3u8'):
        return resp(M3U8_MASTER)
    if url.startswith('https://content.api.nebula.app/content/videos/'
                      'that-time-disney-remade-beauty-and-the-beast'):
        return resp(_j(NEBULA_EPISODE))
    if url.startswith('https://content.api.nebula.app/content/'
                      'copyright-for-fun-and-profit/14/'):
        return resp(_j(NEBULA_LESSON))
    if url.startswith('https://content.api.nebula.app/content/'
                      'extremitiespodcast/pyramiden/'):
        return resp(_j(NEBULA_PODCAST))
    if url.startswith('https://content.api.nebula.app/content/'
                      'extremitiespodcast/art19-episode/'):
        return resp(_j(NEBULA_PODCAST_ART19))
    if url.startswith('https://content.api.nebula.app/content/'
                      'extremitiespodcast/premium-episode/'):
        return resp(_j(NEBULA_PODCAST_PREMIUM))
    if url.startswith('https://content.api.nebula.app/content/mystery/episode/'):
        return resp(_j(NEBULA_UNEXPECTED))
    if url.startswith('https://content.api.nebula.app/video_episodes/?page=2'):
        return resp(_j(NEBULA_SUBS_PAGE2))
    if url.startswith('https://content.api.nebula.app/video_episodes/'):
        return resp(_j(NEBULA_SUBS_PAGE1))
    if url.startswith('https://content.api.nebula.app/content/lindsayellis/'):
        return resp(_j(NEBULA_CHANNEL))
    if url.startswith('https://content.api.nebula.app/video_channels/channel-uuid-1/'):
        return resp(_j(NEBULA_CHANNEL_EPISODES))
    if url.startswith('https://content.api.nebula.app/content/'
                      'copyright-for-fun-and-profit/'):
        return resp(_j(NEBULA_CLASS_CHANNEL))
    if url.startswith('https://content.api.nebula.app/content/extremitiespodcast/'):
        return resp(_j(NEBULA_PODCAST_CHANNEL))
    if url.startswith('https://content.api.nebula.app/podcast_channels/podcast-uuid-1/'):
        return resp(_j(NEBULA_PODCAST_EPISODES))
    if url.startswith('https://content.api.nebula.app/content/jetlag/season/15'):
        return resp(_j(NEBULA_SEASON))
    raise ExtractorError('no fixture: ' + url)


InfoExtractor._request_webpage = fake_request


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


def get_cases():
    from yt_dlp.extractor.vimeo import (
        VimeoAlbumIE, VimeoChannelIE, VimeoEventIE, VimeoGroupsIE, VimeoIE,
        VimeoLikesIE, VimeoOndemandIE, VimeoProIE, VimeoReviewIE, VimeoUserIE,
        VimeoWatchLaterIE, VHXEmbedIE,
    )
    from yt_dlp.extractor.kick import (
        KickClipIE, KickClipsIE, KickIE, KickVideosIE, KickVODIE,
    )
    from yt_dlp.extractor.nebula import (
        NebulaChannelIE, NebulaClassIE, NebulaIE, NebulaSeasonIE,
        NebulaSubscriptionsIE,
    )
    from yt_dlp.extractor.vimeo import VimeoBaseInfoExtractor
    # C++ port: no login/cache, android secret not transcribed; the
    # videos API is called with the viewer JWT instead of raising
    # login-required. Neutralize the same gate here: pretend a cached
    # android token exists (fixture token only).
    VimeoBaseInfoExtractor._DEFAULT_CLIENT = 'android'
    VimeoBaseInfoExtractor._fetch_oauth_token = (
        lambda self, client: 'Bearer fixture-token')

    return {
        'vimeo-player': (VimeoIE, 'https://player.vimeo.com/video/123456789', {}),
        'vimeo-player-password': (VimeoIE, 'https://player.vimeo.com/video/68375962',
                                  {'videopassword': 'secret'}),
        'vimeo-player-password-wrong': (VimeoIE, 'https://player.vimeo.com/video/68375963',
                                        {'videopassword': 'wrong'}),
        'vimeo-web': (VimeoIE, 'https://vimeo.com/123456789', {}),
        'vimeo-user-slug': (VimeoIE, 'https://vimeo.com/user1234567/my-video', {}),
        'vimeo-channel-video': (VimeoIE, 'https://vimeo.com/channels/keypeele/123456789', {}),
        'vimeo-album-video': (VimeoIE, 'https://vimeo.com/album/2632481/123456789', {}),
        'vimeo-unlisted': (VimeoIE, 'https://vimeo.com/123456789/abcdef0123', {}),
        'vimeo-api-files': (VimeoIE, 'https://vimeo.com/987654321',
                            {'writesubtitles': True}),
        'vimeo-seed-failed': (VimeoIE, 'https://vimeo.com/111222333', {}),
        'vimeo-rented': (VimeoIE, 'https://vimeo.com/555000111', {}),
        'vimeo-ondemand': (VimeoOndemandIE, 'https://vimeo.com/ondemand/20704', {}),
        'vimeo-channel': (VimeoChannelIE, 'https://vimeo.com/channels/tributes', {}),
        'vimeo-user': (VimeoUserIE, 'https://vimeo.com/nkistudio/videos', {}),
        'vimeo-groups': (VimeoGroupsIE, 'https://vimeo.com/groups/meetup', {}),
        'vimeo-likes': (VimeoLikesIE, 'https://vimeo.com/user755559/likes/', {}),
        'vimeo-watchlater': (VimeoWatchLaterIE, 'https://vimeo.com/watchlater', {}),
        'vimeo-album': (VimeoAlbumIE, 'https://vimeo.com/album/2632481', {}),
        'vimeo-album-password': (VimeoAlbumIE, 'https://vimeo.com/album/3253534',
                                 {'videopassword': 'secret'}),
        'vimeo-album-embed': (VimeoAlbumIE, 'https://vimeo.com/showcase/10677689/embed',
                              {'http_headers': {'Referer': 'https://example.com/page'}}),
        'vimeo-album-slug': (VimeoAlbumIE, 'https://vimeo.com/showcase/BethelTally', {}),
        'vimeo-review': (VimeoReviewIE,
                         'https://vimeo.com/user170863801/review/996447483/a316d6ed8d', {}),
        'vimeo-review-locked': (VimeoReviewIE,
                                'https://vimeo.com/user37284429/review/138823582/c4d865efde',
                                {'videopassword': 'secret'}),
        'vhx-embed': (VHXEmbedIE, 'https://embed.vhx.tv/videos/2251259', {}),
        'vimeo-pro': (VimeoProIE,
                      'http://vimeopro.com/openstreetmapus/state-of-the-map-us-2013/video/68093876', {}),
        'vimeo-pro-plain': (VimeoProIE,
                            'https://vimeopro.com/plainuser/some-slug/video/68093876', {}),
        'vimeo-pro-password': (VimeoProIE, 'https://vimeopro.com/cadfem/conference',
                               {'videopassword': 'secret'}),
        'vimeo-pro-error': (VimeoProIE, 'https://vimeopro.com/noembed/some-slug', {}),
        'vimeo-event': (VimeoEventIE, 'https://vimeo.com/event/5116195', {}),
        'vimeo-event-live': (VimeoEventIE, 'https://vimeo.com/event/4768062', {}),
        'vimeo-event-embed': (VimeoEventIE, 'https://vimeo.com/event/5034253/embed', {}),
        'vimeo-event-upcoming': (VimeoEventIE, 'https://vimeo.com/event/5120811/embed',
                                 {'ignore_no_formats_error': True}),
        'vimeo-event-nobody': (VimeoEventIE, 'https://vimeo.com/event/9999999', {}),
        'vimeo-event-unlisted': (VimeoEventIE,
                                 'https://vimeo.com/event/595460/videos/498149131/', {}),
        'kick-live': (KickIE, 'https://kick.com/Coringa', {}),
        'kick-offline': (KickIE, 'https://kick.com/offlinechan', {}),
        'kick-vod': (KickVODIE, 'https://kick.com/xqc/videos/' + KICK_VOD_ID, {}),
        'kick-vod-subonly': (KickVODIE, 'https://kick.com/xqc/videos/' + KICK_VOD_ID2, {}),
        'kick-vod-error': (KickVODIE,
                           'https://kick.com/xqc/videos/01a0251f-ef48-702d-9289-d66922da0e99', {}),
        'kick-clip': (KickClipIE, 'https://kick.com/mxddy?clip=clip_01GYXVB5Y8PWAPWCWMSBCFB05X', {}),
        'kick-clip-mp4': (KickClipIE, 'https://kick.com/destiny/clips/clip_MP4CASE', {}),
        'kick-clip-error': (KickClipIE, 'https://kick.com/destiny/clips/clip_MISSING', {}),
        'kick-videos': (KickVideosIE, 'https://kick.com/xqc/videos', {}),
        'kick-videos-views': (KickVideosIE, 'https://kick.com/xqc/videos?sort=views', {}),
        'kick-clips': (KickClipsIE, 'https://kick.com/xqc/clips', {}),
        'kick-clips-date': (KickClipsIE, 'https://kick.com/xqc/clips?sort=date&range=day', {}),
        'nebula-video': (NebulaIE,
                         'https://nebula.tv/videos/that-time-disney-remade-beauty-and-the-beast', {}),
        'nebula-video-smuggled': (
            NebulaIE,
            'https://nebula.tv/videos/that-time-disney-remade-beauty-and-the-beast'
            '#__youtubedl_smuggle=%7B%22id%22%3A+%22video%3A84ed544d-4afd-4723-8cd5-2b95261f0abf%22%7D',
            {}),
        'nebula-lesson': (NebulaClassIE, 'https://nebula.tv/copyright-for-fun-and-profit/14', {}),
        'nebula-podcast': (NebulaClassIE,
                           'https://nebula.tv/extremitiespodcast/pyramiden', {}),
        'nebula-podcast-art19': (NebulaClassIE,
                                 'https://nebula.tv/extremitiespodcast/art19-episode', {}),
        'nebula-podcast-premium': (NebulaClassIE,
                                   'https://nebula.tv/extremitiespodcast/premium-episode', {}),
        'nebula-unexpected': (NebulaClassIE, 'https://nebula.tv/mystery/episode', {}),
        'nebula-subscriptions': (NebulaSubscriptionsIE, 'https://nebula.tv/myshows', {}),
        'nebula-channel': (NebulaChannelIE, 'https://nebula.tv/lindsayellis', {}),
        'nebula-channel-class': (NebulaChannelIE,
                                 'https://nebula.tv/copyright-for-fun-and-profit', {}),
        'nebula-channel-podcast': (NebulaChannelIE,
                                   'https://nebula.tv/extremitiespodcast', {}),
        'nebula-season': (NebulaSeasonIE, 'https://nebula.tv/jetlag/season/15', {}),
    }


def main():
    cases = sys.argv[1:] or None
    all_cases = get_cases()
    for key, (cls, url, params) in all_cases.items():
        if cases and key not in cases:
            continue
        ie = cls(FakeYDL(params))
        try:
            info = ie.extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
