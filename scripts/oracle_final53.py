"""Oracle for the C++ group53 port: run Python yt-dlp's real
afreecatv / vrt / mixcloud / ted extractors on the same fixtures the
C++ tests embed, and dump JSON.

Usage: PYTHONPATH=~/workspace/ytdlp-cpp python3 cpp/scripts/oracle_group53.py [case ...]

No real site is contacted: InfoExtractor._request_webpage is replaced
by the fixture router. Deviations mirrored here so the fixtures line
up with the C++ port:
  - VRT's hardcoded JWT key id / signing key and Mixcloud's hardcoded
    XOR decryption key are secrets and are not transcribed in C++;
    placeholders are used there, so they are monkeypatched to the
    same placeholders here (Mixcloud fixture URLs are encrypted with
    the placeholder).
  - VrtNU login/cookie/cache token flow has no C++ core equivalent;
    _fetch_tokens is stubbed to anonymous (None, None), matching C++.
  - time.time is pinned (AfreecaTV cookie-refresh timestamp, VRT JWT
    exp) so output is deterministic.
"""
import base64
import io
import itertools
import json
import os
import sys
import types
from urllib.parse import unquote_plus

sys.path.insert(0, os.path.expanduser('~/workspace/ytdlp-cpp'))
from yt_dlp.extractor import afreecatv as afreeca_mod
from yt_dlp.extractor import mixcloud as mixcloud_mod
from yt_dlp.extractor import vrt as vrt_mod
from yt_dlp.extractor.common import InfoExtractor
from yt_dlp.utils import ExtractorError, OnDemandPagedList, PagedList

# Placeholders, identical to extractors_group53.cpp.
vrt_mod.VRTBaseIE._JWT_KEY_ID = 'PLACEHOLDER_JWT_KEY_ID'
vrt_mod.VRTBaseIE._JWT_SIGNING_KEY = 'PLACEHOLDER_JWT_SIGNING_KEY'
mixcloud_mod.MixcloudIE._DECRYPTION_KEY = 'PLACEHOLDER_DECRYPTION_KEY'
vrt_mod.VrtNUIE._fetch_tokens = lambda self: (None, None)
afreeca_mod.time = types.SimpleNamespace(time=lambda: 1700000000.0)
vrt_mod.time = types.SimpleNamespace(time=lambda: 1700000000.0)

M3U8_MASTER = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="English",LANGUAGE="en",URI="subs_en.m3u8"
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2",SUBTITLES="subs"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",SUBTITLES="subs"
high.m3u8
"""

TED_M3U8 = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=600000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
https://cdn.example.com/ted/600k.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=1200000,RESOLUTION=854x480,CODECS="avc1.64001f,mp4a.40.2"
https://cdn.example.com/ted/1200k.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.640028,mp4a.40.2"
https://cdn.example.com/ted/2500k.m3u8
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

ISM = """<?xml version="1.0" encoding="utf-8"?>
<SmoothStreamingMedia MajorVersion="2" MinorVersion="0" Duration="600000000" TimeScale="10000000">
  <StreamIndex Type="video" Url="QualityLevels({bitrate})/Fragments(video={start time})" Name="video" Language="und">
    <QualityLevel Index="0" Bitrate="1500000" FourCC="H264" MaxWidth="1280" MaxHeight="720" CodecPrivateData="000000016764001f"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
  <StreamIndex Type="audio" Url="QualityLevels({bitrate})/Fragments(audio={start time})" Name="audio" Language="eng">
    <QualityLevel Index="0" Bitrate="128000" FourCC="AACL" SamplingRate="48000" Channels="2" CodecPrivateData="1190"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
</SmoothStreamingMedia>"""

F4M = """<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <baseURL>https://cdn.example.com/vrt/</baseURL>
  <mimeType>video/mp4</mimeType>
  <media bitrate="800" width="640" height="360" url="low.mp4"/>
  <media bitrate="2500" width="1280" height="720" url="high.mp4"/>
</manifest>"""


def _j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- afreecatv ----
def _vod(data):
    return {'data': data}


AFREECA_VOD = {
    '111': _vod({
        'title': 'Single VOD', 'writer_nick': 'Nick One', 'bj_id': 'bjone',
        'total_file_duration': 3661000,
        'thumb': 'https://videoimg.sooplive.com/thumb.php?no=111',
        'files': [{
            'file': 'https://cdn.example.com/soop/single.mp4',
            'file_info_key': 'KEY1', 'duration': 3661000,
            'file_start': '2024-01-02 03:04:05',
        }],
    }),
    '222': _vod({
        'title': 'Multi VOD', 'writer_nick': 'Nick Two', 'bj_id': 'bjtwo',
        'total_file_duration': 7200000,
        'thumb': 'https://videoimg.sooplive.com/thumb2.jpg',
        'files': [
            {'file': 'https://cdn.example.com/soop/part1.m3u8',
             'file_info_key': 'KEY2A', 'duration': 3600000,
             'file_start': '2024-02-03 04:05:06'},
            {'file': 'https://cdn.example.com/soop/part2.mp4',
             'duration': 3600000},
            {'file': 'not a url', 'duration': 1000},
        ],
    }),
    '333': _vod({
        'title': 'Subscriber VOD', 'writer_nick': 'Nick Three',
        'bj_id': 'bjthree', 'sub_upload_type': 'subscriber',
        'total_file_duration': 600000,
        'files': [{'file': 'https://cdn.example.com/soop/sub.m3u8',
                   'file_info_key': 'KEY3', 'duration': 600000,
                   'file_start': '2024-03-04 05:06:07'}],
    }),
    '444': _vod({'code': -6221}),
    '555': _vod({'code': -6205}),
    '666': _vod({'title': 'Adult VOD', 'adult_status': 'notLogin',
                 'files': []}),
    '777': _vod({
        'title': 'Adult Partial', 'adult_status': 'notLogin',
        'writer_nick': 'Nick Seven', 'bj_id': 'bjseven',
        'files': [{'file': 'https://cdn.example.com/soop/adult.mp4',
                   'duration': 120000,
                   'file_start': '2024-04-05 06:07:08'}],
    }),
    '888': _vod({'title': 'Sub Only', 'bj_id': 'bjeight',
                 'sub_upload_type': 'subscriber', 'files': []}),
}

AFREECA_CATCH = {'data': [
    {'story_type': 'catch', 'catch_list': [
        {'title': 'Catch One', 'writer_nick': 'Catcher',
         'writer_id': 'catcher1',
         'thumb': 'https://videoimg.sooplive.com/c1.jpg',
         'write_timestamp': 1700000000,
         'files': [{'file': 'https://cdn.example.com/soop/catch1.mp4',
                    'file_info_key': 'CKEY1', 'duration': 30000}]},
        {'title': 'Catch Empty', 'files': [{'file': ''}]},
        {'title': 'Catch Two', 'writer_nick': 'Catcher',
         'writer_id': 'catcher1', 'write_timestamp': 1700003600,
         'files': [{'file': 'https://cdn.example.com/soop/catch2.mp4',
                    'duration': 45000}]},
    ]},
    {'story_type': 'other', 'catch_list': [
        {'title': 'Skipped',
         'files': [{'file': 'https://cdn.example.com/soop/skip.mp4'}]},
    ]},
]}

AFREECA_CHANNEL = {
    'liveuser': {'CHANNEL': {
        'BJID': 'liveuser', 'BNO': '237852185', 'TITLE': 'Live Title',
        'BJNICK': 'Live Nick', 'BPWD': 'N',
        'RMD': 'https://rmd.example.com',
        'CDN': ['gs_cdn', 'custom_cdn', 'gcp_cdn'],
    }},
    'offline': {'CHANNEL': {'RESULT': 0}},
    'subonly': {'CHANNEL': {'RESULT': -6}},
    'pwchan': {'CHANNEL': {
        'BJID': 'pwchan', 'BNO': '999', 'TITLE': 'PW Live',
        'BJNICK': 'PW Nick', 'BPWD': 'Y',
    }},
    'ended': {'CHANNEL': {'BJID': 'ended', 'BNO': '888', 'TITLE': 'Ended'}},
    'toksub': {'CHANNEL': {'BJID': 'toksub', 'BNO': '777', 'TITLE': 'TokSub'}},
    'unknown': {'CHANNEL': {'RESULT': 42}},
}
AFREECA_TOKEN = {
    '237852185': {'CHANNEL': {'AID': 'aid123'}},
    '999': {'CHANNEL': {'AID': 'aid999'}},
    '888': {'CHANNEL': {'RESULT': 0}},
    '777': {'CHANNEL': {'RESULT': -6}},
}
AFREECA_STATION = {
    'station_title': 'Station Title', 'station_name': 'Station Name',
    'broad_start': '2024-01-02 03:04:05',
}
AFREECA_USER = {
    'review': {'data': [
        {'title_no': 111, 'title_name': 'Single VOD'},
        {'title_no': 222, 'title_name': 'Multi VOD'},
    ]},
    'all': {'data': [{'title_no': 333, 'title_name': 'Subscriber VOD'}]},
}

# ---- vrt ----
VRT_STREAMING = {
    'pub1$vid1': {
        'title': 'VRT News Title', 'shortDescription': 'Short description.',
        'duration': 31200,
        'posterImageUrl': 'https://images.vrt.be/poster1.jpg',
        'targetUrls': [
            {'type': 'HLS', 'url': 'https://cdn.example.com/vrt/master.m3u8'},
            {'type': 'MPEG_DASH', 'url': 'https://cdn.example.com/vrt/manifest.mpd'},
            {'type': 'HDS', 'url': 'https://cdn.example.com/vrt/manifest.f4m'},
            {'type': 'HSS', 'url': 'https://cdn.example.com/vrt/manifest.ism/Manifest'},
            {'type': 'PROGRESSIVE', 'url': 'https://cdn.example.com/vrt/prog.mp4'},
            {'type': 'HLS', 'url': 'not a url'},
            {'type': '', 'url': 'https://cdn.example.com/vrt/empty.mp4'},
        ],
        'subtitleUrls': [
            {'type': 'CLOSED', 'url': 'https://cdn.example.com/vrt/closed.vtt'},
            {'type': 'OPEN', 'url': 'https://cdn.example.com/vrt/open.vtt'},
            {'type': 'CLOSED', 'url': ''},
        ],
    },
    'vid2': {
        'targetUrls': [
            {'type': 'HLS_AES', 'url': 'https://cdn.example.com/vrt/master.m3u8'},
        ],
    },
    'vrtmax1': {
        'duration': 1336020,
        'posterImageUrl': 'https://images.vrt.be/max.jpg',
        'targetUrls': [
            {'type': 'HLS', 'url': 'https://cdn.example.com/vrt/master.m3u8'},
        ],
        'subtitleUrls': [
            {'type': 'CLOSED', 'url': 'https://cdn.example.com/vrt/max.vtt'},
        ],
    },
    'geo1': {'code': 'CONTENT_AVAILABLE_ONLY_FOR_BE_RESIDENTS',
             'targetUrls': []},
    'login1': {'code': 'CONTENT_REQUIRES_AUTHENTICATION', 'targetUrls': []},
    'nf1': {'code': 'SOMETHING_ELSE', 'targetUrls': []},
    'dako1': {'targetUrls': [
        {'type': 'HLS', 'url': 'https://cdn.example.com/vrt/master.m3u8'}]},
    'dako2': {'targetUrls': [
        {'type': 'HLS', 'url': 'https://cdn.example.com/vrt/master.m3u8'}]},
    'drm1': {'drm': True, 'targetUrls': [
        {'type': 'HLS', 'url': 'https://cdn.example.com/vrt/master.m3u8'}]},
    'radio1vid': {'targetUrls': [
        {'type': 'HLS', 'url': 'https://cdn.example.com/vrt/master.m3u8'}]},
    'radio2vid': {'targetUrls': [
        {'type': 'HLS', 'url': 'https://cdn.example.com/vrt/master.m3u8'}]},
}

VRT_NEWS_PAGE = """<html><head>
<meta property="og:description" content="OG description.">
</head><body>
<div class="vrtvideo" data-video-id="vid1" data-publication-id="pub1" data-client-code="custom" data-posterimage="https://images.vrt.be/attr.jpg" data-duration="9999"></div>
</body></html>"""

SPORZA_PAGE = """<html><head>
<meta property="og:description" content="…">
</head><body>
<div class="vrtvideo" data-videoid="vid2" data-posterimage="https://images.vrt.be/sporza.jpg" data-duration="115170"></div>
</body></html>"""


def _graphql(episode, stream_id, ldjson=None):
    return {'data': {'page': {
        'episode': episode,
        'ldjson': ldjson or [],
        'player': {'image': {'templateUrl': 'https://images.vrt.be/tpl.jpg'},
                   'modes': [{'streamId': stream_id}]},
    }}}


VRTNU_LDJSON = [
    _j({'@context': 'https://schema.org', '@type': 'TVEpisode',
        'name': 'LD Episode', 'episodeNumber': 99,
        'description': 'LD description.',
        'partOfSeason': {'@type': 'TVSeason', 'name': 'Season LD',
                         'seasonNumber': 9},
        'partOfSeries': {'@type': 'TVSeries', 'name': 'Series LD'}}),
    _j({'@context': 'https://schema.org', '@type': 'VideoObject',
        'name': 'VO Title', 'description': 'VO description.',
        'duration': 'PT22M16S', 'uploadDate': '2023-05-28T10:30:00Z',
        'thumbnailUrl': 'https://images.vrt.be/vo.jpg',
        'author': {'@type': 'Organization', 'name': 'VRT Author'},
        'interactionCount': 4242, 'keywords': 'alpha,beta',
        'contentUrl': 'https://cdn.example.com/vrt/vo.mp4',
        'encodingFormat': 'video/mp4'}),
]

VRTNU_GRAPHQL = {
    'meisjes-s6a5': _graphql({
        'ageRaw': '12+', 'description': 'Episode description.',
        'durationRaw': '23:20', 'episodeNumberRaw': 5,
        'id': '1684157692901', 'name': 'Week 5',
        'onTimeRaw': '2023-05-28T10:30:00+02:00',
        'program': {'title': 'Meisjes'},
        'season': {'id': 'season-id', 'titleRaw': '6'},
        'title': 'Week 5', 'brand': 'ketnet',
    }, 'vrtmax1', VRTNU_LDJSON),
    'geo-ep': _graphql({'title': 'Geo Ep'}, 'geo1'),
    'login-ep': _graphql({'title': 'Login Ep'}, 'login1'),
    'nf-ep': _graphql({'title': 'NF Ep'}, 'nf1'),
}

DAKO_PAGE = """<html><head>
<meta name="twitter:title" content="Twitter Dish">
<meta name="description" content="Meta dish description.">
</head><body>
<div data-url="dako1"></div>
<h1 class="dish-metadata__title">Dish Title</h1>
<div class="dish-description"><p>Dish <b>description</b>.</p></div>
</body></html>"""

DAKO_PAGE2 = """<html><head>
<meta name="twitter:title" content="Twitter Dish Two">
<meta property="og:description" content="OG dish two.">
</head><body>
<div data-url='dako2'></div>
</body></html>"""

DAKO_DRM_PAGE = """<html><head></head><body>
<div data-url="drm1"></div>
<h1 class="dish-metadata__title">DRM Dish</h1>
</body></html>"""


def _nextjs(props):
    return ('<html><head>'
            '<meta property="og:title" content="OG Title | TED Talks">'
            '<meta property="og:description" content="OG description.">'
            '<meta property="og:image" content="https://cdn.example.com/og.jpg">'
            '<meta property="og:video:duration" content="654">'
            '</head><body>'
            '<script id="__NEXT_DATA__" type="application/json">'
            + _j({'props': {'pageProps': props}})
            + '</script></body></html>')


RADIO_PAGE = _nextjs({'item': {
    'id': 'radio-item-1', 'title': 'Radio Item Title',
    'description': '<p>Radio <b>description</b>.</p>',
    'paragraphs': [
        {'mediaReference': 'radio1vid', 'title': 'Para One',
         'body': '<p>Body <i>one</i>.</p>'},
        {'mediaReference': None, 'title': 'No Media'},
        {'mediaReference': 'radio2vid', 'title': 'Para Two',
         'body': 'Body two.'},
    ],
}})

RADIO_PAGE2 = _nextjs({'item': {
    'content': '<p>Content fallback.</p>',
    'paragraphs': [
        {'mediaReference': 'radio1vid', 'title': 'Only Para',
         'body': 'Only body.'},
    ],
}})

# ---- mixcloud ----
def _encrypt(url):
    key = mixcloud_mod.MixcloudIE._DECRYPTION_KEY
    cipher = bytes(ord(c) ^ ord(k) for c, k in zip(url, itertools.cycle(key)))
    return base64.b64encode(cipher).decode()


MIXCLOUD_TRACK = {'data': {'cloudcastLookup': {
    'audioLength': 3723,
    'comments': {'totalCount': 3, 'edges': [
        {'node': {'comment': '  Great mix!  ', 'created': '2024-01-02T03:04:05Z',
                  'user': {'displayName': 'Commenter', 'username': 'commenter1'}}},
        {'node': {'comment': '   ', 'created': '2024-01-03T03:04:05Z',
                  'user': {'displayName': 'Blank', 'username': 'blank'}}},
        {'node': {'comment': 'Second', 'created': '2024-01-04T03:04:05Z',
                  'user': {'displayName': 'Two', 'username': 'two'}}},
    ]},
    'description': 'Mix description.',
    'favorites': {'totalCount': 42},
    'featuringArtistList': ['Artist A', '', 'Artist B'],
    'isExclusive': False,
    'name': 'Mix One',
    'owner': {'displayName': 'Alice A', 'username': 'alice',
              'url': 'https://www.mixcloud.com/alice/'},
    'picture': {'url': 'https://cdn.example.com/mix/thumb.jpg'},
    'plays': 12345,
    'publishDate': '2011-11-15T12:34:56Z',
    'reposts': {'totalCount': 7},
    'streamInfo': {
        'url': _encrypt('https://cdn.example.com/mix/track.m4a'),
        'hlsUrl': _encrypt('https://cdn.example.com/mix/master.m3u8'),
        'dashUrl': _encrypt('https://cdn.example.com/mix/manifest.mpd'),
    },
    'tags': [{'tag': {'name': 'jazz'}}, {'tag': {'name': ''}},
             {'tag': {'name': 'soul'}}],
    'restrictedReason': None,
    'id': 'cloudcast-id',
}}}


def _mixcloud_restricted(reason):
    return {'data': {'cloudcastLookup': {
        'name': 'Restricted', 'restrictedReason': reason, 'streamInfo': {},
    }}}


MIXCLOUD_EXCLUSIVE = {'data': {'cloudcastLookup': {
    'name': 'Exclusive Mix', 'isExclusive': True, 'streamInfo': {},
    'owner': {'displayName': 'Alice A', 'username': 'alice'},
}}}


def _mix_node(slug, owner='alice'):
    return {'node': {'slug': slug,
                     'url': f'https://www.mixcloud.com/{owner}/{slug}/',
                     'owner': {'username': owner}}}


MIXCLOUD_USER_PAGE1 = {'data': {'userLookup': {
    'displayName': 'Alice A', 'biog': 'Alice bio.',
    'uploads': {
        'edges': [_mix_node('mix-one'), _mix_node('mix-two', 'bob')],
        'pageInfo': {'endCursor': 'cursor1', 'hasNextPage': True},
    },
}}}
MIXCLOUD_USER_PAGE2 = {'data': {'userLookup': {
    'displayName': 'Alice A', 'biog': 'Alice bio.',
    'uploads': {
        'edges': [
            _mix_node('mix-three'),
            {'node': {'slug': 'no-url', 'owner': {'username': 'alice'}}},
            {'node': {'url': 'https://www.mixcloud.com/alice/mix-four/',
                      'owner': {'username': 'alice'}}},
        ],
        'pageInfo': {'endCursor': 'cursor2', 'hasNextPage': False},
    },
}}}
MIXCLOUD_FAVORITES = {'data': {'userLookup': {
    'displayName': 'Alice A', 'biog': 'Alice bio.',
    'favorites': {
        'edges': [_mix_node('fav-one', 'carol')],
        'pageInfo': {'endCursor': 'fcursor', 'hasNextPage': False},
    },
}}}
MIXCLOUD_PLAYLIST = {'data': {'playlistLookup': {
    'name': 'Playlist Name', 'description': 'Playlist description.',
    'items': {
        'edges': [
            {'node': {'cloudcast': {
                'slug': 'mix-one',
                'url': 'https://www.mixcloud.com/alice/mix-one/',
                'owner': {'username': 'alice'}}}},
            {'node': {'cloudcast': None}},
        ],
        'pageInfo': {'endCursor': 'pcursor', 'hasNextPage': False},
    },
}}}

# ---- ted ----
TED_TALK_PAGE = _nextjs({'videoData': {
    'id': '86532', 'title': 'Talk Title',
    'presenterDisplayName': 'Jane Speaker',
    'description': 'Talk description.', 'duration': 679,
    'viewedCount': '1,234,567',
    'publishedAt': '2022-01-14', 'recordedOn': '2021-12-01',
    'streamer': 'rtmp://streamer.example.com/app',
    'audioDownload': 'https://cdn.example.com/ted/audio.mp3',
    'videoPlayerData': {
        'thumb': 'https://pi.tedcdn.com/thumb.jpg?w=800',
        'resources': {
            'hls': {'stream': 'https://cdn.example.com/ted/master.m3u8'},
            'h264': [
                {'file': 'https://cdn.example.com/ted/talk-600k.mp4',
                 'bitrate': 600},
                {'file': 'https://cdn.example.com/ted/talk-1200k.mp4',
                 'bitrate': '1200'},
                {'bitrate': 300},
            ],
            'rtmp': [
                {'file': 'mp4:talk.flv', 'name': 'low', 'width': 640,
                 'height': 360, 'bitrate': 600},
                {'name': 'nofile'},
            ],
            'other': [{'file': 'https://cdn.example.com/ted/other.bin'}],
        },
        'targeting': {'tag': 'tech,science'},
    },
}})

TED_TALK_MIN_PAGE = _nextjs({'videoData': {
    'id': '12345',
    'videoPlayerData': {
        'resources': {
            'h264': [{'file': 'https://cdn.example.com/ted/plain.mp4',
                      'bitrate': 800}],
        },
    },
}})

TED_EXTERNAL_YT_PAGE = _nextjs({'videoData': {
    'id': '22222',
    'videoPlayerData': {
        'resources': {},
        'external': {'service': 'YouTube',
                     'code': 'https://www.youtube.com/watch?v=abc123',
                     'uri': 'https://example.com/ext'},
    },
}})

TED_EXTERNAL_URI_PAGE = _nextjs({'videoData': {
    'id': '33333',
    'videoPlayerData': {
        'resources': {'hls': {}},
        'external': {'service': 'Vimeo', 'uri': 'https://vimeo.com/12345'},
    },
}})


def _ted_nodes(*urls):
    return {'nodes': [
        {'__typename': 'Video', 'canonicalUrl': u} for u in urls] + [
        {'__typename': 'Article', 'canonicalUrl': 'https://www.ted.com/talks/skip'},
        {'__typename': 'Video'},
    ]}


TED_SERIES_PAGE = _nextjs({
    'series': {'id': '8', 'name': 'The Way We Work'},
    'seasons': [
        {'seasonNumber': '1', 'videos': _ted_nodes(
            'https://www.ted.com/talks/s1e1', 'https://www.ted.com/talks/s1e2')},
        {'seasonNumber': '2', 'videos': _ted_nodes(
            'https://www.ted.com/talks/s2e1')},
    ],
})

TED_PLAYLIST_PAGE = _nextjs({'playlist': {
    'id': '171', 'title': 'Popular Talks',
    'videos': _ted_nodes('https://www.ted.com/talks/pop1',
                         'https://www.ted.com/talks/pop2'),
}})

TED_PLAYLIST_MIN_PAGE = _nextjs({'playlist': {
    'videos': _ted_nodes('https://www.ted.com/talks/pop1'),
}})


class FakeResponse:
    def __init__(self, text, url):
        from email.message import Message
        self._io = io.BytesIO(text.encode('utf-8') if isinstance(text, str) else text)
        self.headers = Message()
        self.url = url
        self.status = 200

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
    req_data = data
    if req_data is None and hasattr(url_or_request, 'data'):
        req_data = url_or_request.data
    if query:
        from urllib.parse import urlencode
        url += ('&' if '?' in url else '?') + urlencode(query, doseq=True)
    body = req_data.decode('utf-8', 'replace') if isinstance(
        req_data, (bytes, bytearray)) else (req_data or '')
    decoded = unquote_plus(url)

    # manifests / media validity probes
    if url.startswith('https://cdn.example.com/') and (
            '.m3u8' in url or '.mpd' in url or '.f4m' in url
            or '.ism' in url or 'talk-' in url):
        if 'ted/master.m3u8' in url:
            return FakeResponse(TED_M3U8, url)
        if url.endswith('.m3u8') or '.m3u8?' in url:
            if '2500k' in url:
                pass  # fall through to failure (invalid bitrate URL)
            else:
                return FakeResponse(M3U8_MASTER, url)
        if '.mpd' in url:
            return FakeResponse(MPD, url)
        if '.f4m' in url:
            return FakeResponse(F4M, url)
        if '.ism' in url:
            return FakeResponse(ISM, url)
        if 'talk-600k.mp4' in url or 'talk-1200k.mp4' in url:
            return FakeResponse('', url)

    # afreecatv
    if url.startswith('https://api.m.sooplive.com/station/video/a/view'):
        for vid, payload in AFREECA_VOD.items():
            if f'nTitleNo={vid}' in body:
                return FakeResponse(_j(payload), url)
    if url.startswith('https://api.m.sooplive.com/catchstory/a/view'):
        return FakeResponse(_j(AFREECA_CATCH), url)
    if url.startswith('https://live.sooplive.com/api/private_auth.php'):
        return FakeResponse('ok', url)
    if url.startswith('https://live.sooplive.com/afreeca/player_live_api.php'):
        if 'bid=' in body:
            for bid, payload in AFREECA_CHANNEL.items():
                if f'bid={bid}' in body:
                    return FakeResponse(_j(payload), url)
        if 'bno=' in body:
            for bno, payload in AFREECA_TOKEN.items():
                if f'bno={bno}' in body:
                    return FakeResponse(_j(payload), url)
    if 'broad_stream_assign.html' in url:
        if 'return_type=custom_cdn' in url:
            return FakeResponse(_j({}), url)
        return FakeResponse(_j(
            {'view_url': 'https://cdn.example.com/soop/live.m3u8'}), url)
    if url.startswith('https://st.sooplive.com/api/get_station_status.php'):
        return FakeResponse(_j(AFREECA_STATION), url)
    if url.startswith('https://chapi.sooplive.com/api/'):
        for slug, payload in AFREECA_USER.items():
            if f'/vods/{slug}' in url:
                return FakeResponse(_j(payload), url)

    # vrt
    if '/tokens' in url and 'media-services-public.vrt.be' in url:
        return FakeResponse(_j({'vrtPlayerToken': 'player-token'}), url)
    if 'media-services-public.vrt.be' in url and '/videos/' in url:
        asset = unquote_plus(url.split('/videos/')[1].split('?')[0])
        if asset in VRT_STREAMING:
            return FakeResponse(_j(VRT_STREAMING[asset]), url)
    if url.startswith('https://www.vrt.be/vrtnws/'):
        return FakeResponse(VRT_NEWS_PAGE, url)
    if url.startswith('https://sporza.be/'):
        return FakeResponse(SPORZA_PAGE, url)
    if 'vrtnu-api/graphql' in url:
        for slug, payload in VRTNU_GRAPHQL.items():
            if slug in body:
                return FakeResponse(_j(payload), url)
    if url.startswith('https://dagelijksekost.een.be/gerechten/drm-dish'):
        return FakeResponse(DAKO_DRM_PAGE, url)
    if url.startswith('https://dagelijksekost.een.be/gerechten/dish-two'):
        return FakeResponse(DAKO_PAGE2, url)
    if url.startswith('https://dagelijksekost.een.be/gerechten/'):
        return FakeResponse(DAKO_PAGE, url)
    if url.startswith('https://radio1.be/luister/'):
        return FakeResponse(RADIO_PAGE, url)
    if url.startswith('https://radio1.be/lees/'):
        return FakeResponse(RADIO_PAGE2, url)

    # mixcloud (GraphQL query arrives url-encoded in ?query=)
    if url.startswith('https://app.mixcloud.com/graphql'):
        if 'cloudcastLookup' in decoded:
            if 'slug: "mix-one"' in decoded:
                return FakeResponse(_j(MIXCLOUD_TRACK), url)
            if 'slug: "notfound"' in decoded:
                return FakeResponse(
                    _j({'data': {'cloudcastLookup': None}}), url)
            if 'slug: "restricted-tracklist"' in decoded:
                return FakeResponse(_j(_mixcloud_restricted('tracklist')), url)
            if 'slug: "restricted-repeat"' in decoded:
                return FakeResponse(_j(_mixcloud_restricted('repeat_play')), url)
            if 'slug: "restricted-other"' in decoded:
                return FakeResponse(_j(_mixcloud_restricted('geo')), url)
            if 'slug: "exclusive"' in decoded:
                return FakeResponse(_j(MIXCLOUD_EXCLUSIVE), url)
        if 'userLookup' in decoded:
            if 'favorites' in decoded:
                return FakeResponse(_j(MIXCLOUD_FAVORITES), url)
            if 'after: "cursor1"' in decoded:
                return FakeResponse(_j(MIXCLOUD_USER_PAGE2), url)
            return FakeResponse(_j(MIXCLOUD_USER_PAGE1), url)
        if 'playlistLookup' in decoded:
            return FakeResponse(_j(MIXCLOUD_PLAYLIST), url)

    # ted
    if url.startswith('https://www.ted.com/talks/talk-title'):
        return FakeResponse(TED_TALK_PAGE, url)
    if url.startswith('https://www.ted.com/talks/min-talk'):
        return FakeResponse(TED_TALK_MIN_PAGE, url)
    if url.startswith('https://www.ted.com/talks/ext-yt'):
        return FakeResponse(TED_EXTERNAL_YT_PAGE, url)
    if url.startswith('https://www.ted.com/talks/ext-uri'):
        return FakeResponse(TED_EXTERNAL_URI_PAGE, url)
    if url.startswith('https://www.ted.com/series/'):
        return FakeResponse(TED_SERIES_PAGE, url)
    if url.startswith('https://www.ted.com/playlists/171/'):
        return FakeResponse(TED_PLAYLIST_PAGE, url)
    if url.startswith('https://www.ted.com/playlists/min'):
        return FakeResponse(TED_PLAYLIST_MIN_PAGE, url)

    if fatal:
        raise ExtractorError('no fixture: ' + url)
    return False


InfoExtractor._request_webpage = fake_request


class _CookieJar:
    def get_cookie_header(self, url):
        return ''


class FakeYDL:
    def __init__(self, params=None):
        self.params = params or {}
        self.cookiejar = _CookieJar()

    def to_screen(self, *args, **kwargs):
        pass

    def report_warning(self, *args, **kwargs):
        pass

    def write_debug(self, *args, **kwargs):
        pass

    def deprecation_warning(self, *args, **kwargs):
        pass

    class Styles:
        EMPHASIS = None

    def _format_err(self, text, *args, **kwargs):
        return text

    def __getattr__(self, name):
        return lambda *args, **kwargs: None


def materialize(obj):
    if isinstance(obj, (PagedList, OnDemandPagedList)):
        return [materialize(x) for x in obj]
    if isinstance(obj, (types.GeneratorType, itertools.chain)):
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
    from yt_dlp.extractor.afreecatv import (
        AfreecaTVCatchStoryIE, AfreecaTVIE, AfreecaTVLiveIE, AfreecaTVUserIE)
    from yt_dlp.extractor.mixcloud import (
        MixcloudIE, MixcloudPlaylistIE, MixcloudUserIE)
    from yt_dlp.extractor.ted import (
        TedEmbedIE, TedPlaylistIE, TedSeriesIE, TedTalkIE)
    from yt_dlp.extractor.vrt import (
        DagelijkseKostIE, Radio1BeIE, VRTIE, VrtNUIE)
    return {
        'soop-vod-single': (AfreecaTVIE, 'https://vod.sooplive.com/player/111', {}),
        'soop-vod-multi': (AfreecaTVIE, 'https://vod.sooplive.com/PLAYER/STATION/222', {}),
        'soop-vod-subscriber': (AfreecaTVIE, 'https://vod.sooplive.com/player/333', {}),
        'soop-vod-missing': (AfreecaTVIE, 'https://vod.sooplive.com/player/444', {}),
        'soop-vod-private': (AfreecaTVIE, 'https://vod.sooplive.com/player/555', {}),
        'soop-vod-adult-login': (AfreecaTVIE, 'https://vod.sooplive.com/player/666', {}),
        'soop-vod-adult-partial': (AfreecaTVIE, 'https://vod.sooplive.com/player/777', {}),
        'soop-vod-sub-login': (AfreecaTVIE, 'https://vod.sooplive.com/player/888', {}),
        'soop-catchstory': (AfreecaTVCatchStoryIE, 'https://vod.sooplive.com/player/103247/catchstory', {}),
        'soop-live': (AfreecaTVLiveIE, 'https://play.sooplive.com/liveuser/237852185', {}),
        'soop-live-offline': (AfreecaTVLiveIE, 'https://play.sooplive.com/offline', {}),
        'soop-live-subonly': (AfreecaTVLiveIE, 'https://play.sooplive.com/subonly', {}),
        'soop-live-unknown': (AfreecaTVLiveIE, 'https://play.sooplive.com/unknown', {}),
        'soop-live-password': (AfreecaTVLiveIE, 'https://play.sooplive.com/pwchan', {}),
        'soop-live-password-ok': (AfreecaTVLiveIE, 'https://play.sooplive.com/pwchan',
                                  {'videopassword': 'pw123'}),
        'soop-live-ended': (AfreecaTVLiveIE, 'https://play.sooplive.com/ended', {}),
        'soop-live-token-sub': (AfreecaTVLiveIE, 'https://play.sooplive.com/toksub', {}),
        'soop-user-review': (AfreecaTVUserIE, 'https://www.sooplive.com/station/devil0108/vod/review', {}),
        'soop-user-all': (AfreecaTVUserIE, 'https://www.sooplive.com/station/devil0108/vod', {}),
        'vrt-news': (VRTIE, 'https://www.vrt.be/vrtnws/nl/2019/05/15/news-slug/', {}),
        'vrt-sporza': (VRTIE, 'https://sporza.be/nl/2019/05/15/sporza-slug/', {}),
        'vrtmax-episode': (VrtNUIE, 'https://www.vrt.be/vrtmax/a-z/meisjes/6/meisjes-s6a5/', {}),
        'vrtmax-geo': (VrtNUIE, 'https://www.vrt.be/vrtmax/a-z/show/1/geo-ep/', {}),
        'vrtmax-login': (VrtNUIE, 'https://www.vrt.be/vrtmax/a-z/show/1/login-ep/', {}),
        'vrtmax-noformats': (VrtNUIE, 'https://www.vrt.be/vrtmax/a-z/show/1/nf-ep/', {}),
        'dako-dish': (DagelijkseKostIE, 'https://dagelijksekost.een.be/gerechten/dish-one', {}),
        'dako-dish-two': (DagelijkseKostIE, 'https://dagelijksekost.een.be/gerechten/dish-two', {}),
        'dako-drm': (DagelijkseKostIE, 'https://dagelijksekost.een.be/gerechten/drm-dish', {}),
        'radio1-luister': (Radio1BeIE, 'https://radio1.be/luister/select/show/item-one', {}),
        'radio1-lees': (Radio1BeIE, 'https://radio1.be/lees/item-two', {}),
        'mixcloud-track': (MixcloudIE, 'https://www.mixcloud.com/alice/mix-one/', {}),
        'mixcloud-notfound': (MixcloudIE, 'https://www.mixcloud.com/alice/notfound/', {}),
        'mixcloud-restricted-tracklist': (MixcloudIE, 'https://www.mixcloud.com/alice/restricted-tracklist/', {}),
        'mixcloud-restricted-repeat': (MixcloudIE, 'https://www.mixcloud.com/alice/restricted-repeat/', {}),
        'mixcloud-restricted-other': (MixcloudIE, 'https://www.mixcloud.com/alice/restricted-other/', {}),
        'mixcloud-exclusive': (MixcloudIE, 'https://www.mixcloud.com/alice/exclusive/', {}),
        'mixcloud-user': (MixcloudUserIE, 'https://www.mixcloud.com/alice/', {}),
        'mixcloud-user-favorites': (MixcloudUserIE, 'https://www.mixcloud.com/alice/favorites/', {}),
        'mixcloud-playlist': (MixcloudPlaylistIE, 'https://www.mixcloud.com/alice/playlists/my-list/', {}),
        'ted-talk': (TedTalkIE, 'https://www.ted.com/talks/talk-title', {}),
        'ted-talk-min': (TedTalkIE, 'https://www.ted.com/talks/min-talk', {}),
        'ted-external-yt': (TedTalkIE, 'https://www.ted.com/talks/ext-yt', {}),
        'ted-external-uri': (TedTalkIE, 'https://www.ted.com/talks/ext-uri', {}),
        'ted-series': (TedSeriesIE, 'https://www.ted.com/series/the_way_we_work', {}),
        'ted-series-season': (TedSeriesIE, 'https://www.ted.com/series/the_way_we_work#season_2', {}),
        'ted-playlist': (TedPlaylistIE, 'https://www.ted.com/playlists/171/popular', {}),
        'ted-playlist-min': (TedPlaylistIE, 'https://www.ted.com/playlists/min', {}),
        'ted-embed': (TedEmbedIE, 'https://embed.ted.com/talks/talk-title', {}),
        'ted-embed-ssl': (TedEmbedIE, 'https://embed-ssl.ted.com/talks/talk-title', {}),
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
            info = ie._real_extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
