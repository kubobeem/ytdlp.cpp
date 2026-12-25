"""Oracle for the C++ group31 port: run Python yt-dlp's real
extractors on the same fixtures the C++ tests embed, and dump JSON.

Usage: python3 cpp/scripts/oracle_group31.py [case ...]

Deviation from the group28 oracle header: the old
/home/hatch/workspace/yt-dlp-cpp/yt-dlp-src tree no longer exists, so
this points at /home/hatch/workspace/ytdlp-cpp (which contains the
yt_dlp package) and provides a minimal FakeYDL inline instead of
test.helper.FakeYDL. Run with PYTHONDONTWRITEBYTECODE=1 to avoid
writing __pycache__ into the upstream tree.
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

ISM = """<?xml version="1.0" encoding="utf-8"?>
<SmoothStreamingMedia MajorVersion="2" MinorVersion="0" Duration="600000000" TimeScale="10000000">
  <StreamIndex Type="video" Url="QualityLevels({bitrate})/Fragments(video={start time})" Name="video" Language="und">
    <QualityLevel Index="0" Bitrate="1500000" FourCC="H264" MaxWidth="1280" MaxHeight="720" CodecPrivateData="000000016764001f"/>
    <QualityLevel Index="1" Bitrate="800000" FourCC="H264" MaxWidth="640" MaxHeight="360" CodecPrivateData="000000016764001e"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
  <StreamIndex Type="audio" Url="QualityLevels({bitrate})/Fragments(audio={start time})" Name="audio" Language="en">
    <QualityLevel Index="0" Bitrate="128000" FourCC="AACL" SamplingRate="48000" Channels="2" CodecPrivateData="1190"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
</SmoothStreamingMedia>"""


def _j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- niconico ----
NICO_MASTER = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=192000,CODECS="mp4a.40.2",NAME="audio-aac-192kbps"
audio-aac-192kbps.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=64000,CODECS="mp4a.40.2",NAME="audio-aac-64kbps"
audio-aac-64kbps.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",NAME="video-h264-720p"
video-h264-720p.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2",NAME="video-h264-360p"
video-h264-360p.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2600000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",NAME="video-h264-720p-dup"
video-h264-720p.m3u8
"""


def _nico_api(**over):
    data = {
        'video': {
            'id': 'sm12345678',
            'title': 'Nico Title',
            'description': '<p>Hello <b>world</b></p>',
            'duration': 219,
            'registeredAt': '2009-10-26T18:33:22+09:00',
            'count': {'view': 12345, 'comment': 678, 'like': 90},
            'thumbnail': {
                'url': 'https://cdn.example.com/nico/thumb-640x360.jpg',
                'middleUrl': 'https://cdn.example.com/nico/thumb-middle.jpg',
                'largeUrl': 'https://cdn.example.com/nico/thumb-1280x720.jpg',
                'player': 'https://cdn.example.com/nico/thumb-player.jpg',
                'ogp': 'https://cdn.example.com/nico/thumb-ogp.jpg',
                'short': 'https://cdn.example.com/nico/thumb-short.jpg',
                'broken': 'not a url',
            },
        },
        'genre': {'label': 'ゲーム'},
        'tag': {'items': [{'name': 'tag1'}, {'name': 'tag2'}, {'name': None}]},
        'channel': {'name': 'Channel Name', 'id': 'ch123'},
        'payment': {'video': {
            'isPpv': False, 'isAdmission': False, 'isPremium': False,
            'isContinuationBenefit': False,
        }},
        'media': {'domand': {
            'videos': [
                {'id': 'video-h264-720p', 'isAvailable': True, 'qualityLevel': 5},
                {'id': 'video-h264-360p', 'isAvailable': True, 'qualityLevel': 3},
                {'id': 'video-h264-1080p', 'isAvailable': False, 'qualityLevel': 6},
            ],
            'audios': [
                {'id': 'audio-aac-192kbps', 'isAvailable': True, 'bitRate': 192000,
                 'samplingRate': 48000, 'qualityLevel': 2},
                {'id': 'audio-aac-64kbps', 'isAvailable': True, 'bitRate': 64000,
                 'samplingRate': 44100, 'qualityLevel': 1},
            ],
            'accessRightKey': 'access-key-123',
        }},
        'client': {'watchTrackId': 'track-123'},
        'comment': {'nvComment': {
            'server': 'https://nvcomment.example.com',
            'params': {'targets': [{'id': '1'}]},
            'threadKey': 'thread-key-123',
        }},
    }
    data.update(over)
    return {'meta': {'status': 200}, 'data': data}


NICO_API = _nico_api()
NICO_PREMIUM = _nico_api(payment={'video': {'isPremium': True}},
                         media={'domand': {'videos': [], 'audios': []}})
NICO_NOTFOUND = {'meta': {'status': 404, 'errorCode': 'NOT_FOUND'},
                 'data': {'reasonCode': 'RIGHT_HOLDER_DELETE_VIDEO'}}
NICO_GEO = {'meta': {'status': 403, 'errorCode': 'FORBIDDEN'},
            'data': {'reasonCode': 'DOMESTIC_VIDEO'}}
NICO_SCHEDULED = {'meta': {'status': 403, 'errorCode': 'FORBIDDEN'},
                  'data': {'reasonCode': 'HIDDEN_VIDEO',
                           'publishScheduledAt': '2030-01-01T00:00:00+09:00'}}
NICO_ACCESS = {'data': {'contentUrl': 'https://cdn.example.com/nico/master.m3u8'}}
NICO_COMMENTS = {'data': {
    'voltageZone': {'heatmap': [0, 5, 10, 5]},
    'threads': [
        {'comments': [{'id': 1, 'body': 'hi'}]},
        {'comments': [{'id': 2, 'body': 'yo'}]},
    ],
}}


def _nico_item(vid, title, owner=None):
    return {'video': {
        'id': vid, 'title': title, 'shortDescription': f'Desc {vid}',
        'duration': 100, 'count': {'view': 1000, 'comment': 10},
        'thumbnail': {'nHdUrl': f'https://cdn.example.com/nico/{vid}-nhd.jpg',
                      'largeUrl': f'https://cdn.example.com/nico/{vid}-large.jpg',
                      'url': f'https://cdn.example.com/nico/{vid}.jpg'},
        'owner': owner or {'name': 'Owner Name', 'id': '111'},
    }}


NICO_MYLIST = {'data': {'mylist': {
    'name': 'My List', 'description': 'List description',
    'owner': {'name': 'List Owner', 'id': '805442'},
    'items': [
        _nico_item('sm111', 'First'),
        {'video': {'id': '', 'title': 'Skip me'}},
        {'id': 'sm333', 'title': 'Third', 'shortDescription': 'Desc sm333',
         'duration': 300, 'count': {'view': 3000, 'comment': 30},
         'thumbnail': {'url': 'https://cdn.example.com/nico/sm333.jpg'},
         'owner': {'id': '333', 'user': {'nickname': 'Nick Name'}}},
    ],
}}}
NICO_SERIES = {'data': {
    'detail': {'title': 'Series Title', 'description': 'Series description',
               'owner': {'name': 'Series Owner', 'id': '44113208'}},
    'items': [_nico_item('sm444', 'Series First')],
}}
NICO_HISTORY = {'data': {
    'owner': {'name': 'History Owner', 'id': '999'},
    'items': [_nico_item('sm555', 'History First')],
}}
NICO_LIKES = {'data': {
    'owner': {'name': 'Likes Owner', 'id': '888'},
    'items': [_nico_item('sm666', 'Likes First')],
}}
NICO_USER_P1 = {'data': {'totalCount': 3, 'items': [
    {'essential': {'id': 'sm777'}}, {'essential': {'id': 'sm888'}}]}}
NICO_USER_P2 = {'data': {'totalCount': 3, 'items': [
    {'essential': {'id': 'sm999'}}]}}


def _search_page(ids):
    return '<html><body>' + ''.join(
        f'<div data-video-id="{i}"></div>' for i in ids) + '</body></html>'


# ---- niconico live ----
LIVE_EMBEDDED = {
    'program': {
        'title': 'Live Title',
        'description': '<p>Live <b>description</b></p>',
        'thumbnail': {
            'main': {'1280x720': 'https://cdn.example.com/live/thumb.jpg?image=png'},
            'sub': 'https://cdn.example.com/live/sub-640x360.jpg',
        },
        'openTime': 1608803400,
        'statistics': {'watchCount': 5000, 'commentCount': 250},
        'supplier': {'name': 'Supplier Name'},
        'stream': {'maxQuality': 'super_high'},
    },
    'socialGroup': {
        'name': 'Live Channel', 'id': 'ch2640322',
        'socialGroupPageUrl': 'https://ch.nicovideo.jp/channel/ch2640322',
    },
    'site': {
        'frontendId': 9,
        'relive': {'webSocketUrl': 'wss://example.com/ws?token=abc'},
    },
}
LIVE_PAGE = (
    '<html><head><meta property="og:title" content="OG Live Title"></head><body>'
    '<script id="embedded-data" data-props="'
    + _j(LIVE_EMBEDDED).replace('&', '&amp;').replace('"', '&quot;')
    .replace('<', '&lt;').replace('>', '&gt;')
    + '"></script></body></html>')
LIVE_ERROR_PAGE = '<html><body><div class="message">This live has ended</div></body></html>'
LIVE_MASTER = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f"
live-720p.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e"
live-360p.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=192000,CODECS="mp4a.40.2"
audio_192k.m3u8
"""
LIVE_WS_MESSAGES = [
    _j({'type': 'ping'}),
    _j({'type': 'stream', 'data': {
        'uri': 'https://cdn.example.com/live/master.m3u8',
        'availableQualities': ['abr', 'super_high', 'high', 'audio_high'],
        'cookies': [{'domain': '.example.com', 'name': 'live_cookie',
                     'value': 'cookie-value', 'expires': '2030-01-01T00:00:00Z',
                     'path': '/', 'secure': True}],
    }}),
]

# ---- niconico channel ----
CHANNEL_PAGE = (
    '<html><head><meta property="og:site_name" content="Channel Site Name"></head><body>'
    '<div class="channel_name"><a href="/higurashianime">Channel Name</a></div>'
    '<a class="watchLink" href="https://www.nicovideo.jp/watch/sm111">one</a>'
    '<a class="watchLink" href="https://www.nicovideo.jp/watch/sm222">two</a>'
    '</body></html>')

# ---- npo ----
NPO_PLAYER = {'token': 'token-123',
              'embedUrl': 'https://embed.example.com/npo/embed'}
NPO_PLAYER_NOEMBED = {'token': 'token-456'}
NPO_STREAMS = {
    'hls': {'stream': {'src': 'https://cdn.example.com/npo/master.m3u8',
                       'type': 'application/vnd.apple.mpegurl'}},
    'dash-widevine': {'stream': {'src': 'https://cdn.example.com/npo/manifest.mpd',
                                 'type': 'application/dash+xml',
                                 'protection': {'scheme': 'widevine'}}},
    'dash-playready': {'stream': {'src': 'https://cdn.example.com/npo/manifest2.mpd',
                                  'type': 'application/dash+xml'}},
    'smooth': {'stream': {'src': 'https://cdn.example.com/npo/stream.ism/Manifest'}},
}
NPO_STREAMS_DIRECT = {
    'hls': {'stream': {'src': 'https://cdn.example.com/npo/direct.mp4',
                       'type': 'video/mp4'}},
}
NPO_STREAMS_DRM = {
    'hls': {'stream': {'src': 'https://cdn.example.com/npo/drm.m3u8',
                       'type': 'application/vnd.apple.mpegurl',
                       'keySystemOptions': [{'keySystem': 'widevine'}]}},
}
NPO_EMBED_VIDEO = {
    'episodeTitle': 'Episode Title',
    'description': 'Episode description',
    'still_image_url': 'https://cdn.example.com/npo/still.jpg',
    'orig_image_url': 'https://cdn.example.com/npo/orig.jpg',
    'duration': 2658,
    'broadcastDate': '2013-02-25T20:39:00',
    'channel': 'NED3',
    'title': 'Series Title',
    'episodeNumber': 8,
    'subtitles': [
        {'src': 'https://cdn.example.com/npo/subs-nl.vtt', 'language': 'nl'},
        {'src': 'https://cdn.example.com/npo/subs-en.vtt', 'language': 'en'},
        {'src': None, 'language': 'fr'},
        {'src': 'https://cdn.example.com/npo/subs-default.vtt'},
    ],
}
NPO_EMBED_PAGE = f'<html><body><script>var video = {_j(NPO_EMBED_VIDEO)};</script></body></html>'

NPO_LIVE_PAGE = '<html><body><div media-id="LI_NL1_4188102"></div></body></html>'
NPO_RADIO_PAGE = (
    "<html><body><div data-channel='NPO Radio 1' "
    "data-streams='{\"url\": \"https://cdn.example.com/npo/radio1.mp3\", "
    "\"codec\": \"mp3\"}'></div></body></html>")
NPO_RADIO_FRAGMENT_PAGE = (
    '<html><body><a href="/radio/radio-5/fragment/174356" '
    'title="Fragment Title">x</a>'
    "<div data-streams='https://cdn.example.com/npo/fragment.mp3'></div>"
    '</body></html>')
SCHOOLTV_PAGE = '<html><body><div data-mid="WO_NTR_429477"></div></body></html>'
HETKLOKHUIS_PAGE = "<html><body><div data-mid='VPWON_1260528'></div></body></html>"
VPRO_PAGE = (
    '<html><head><meta property="og:title" content="OG VPRO Title"></head><body>'
    '<h1 class="media-platform-title">VPRO Title</h1>'
    '<div data-media-id="VPWON_111"></div>'
    '<div data-media-id="VPWON_111"></div>'
    '<div data-media-id="https://www.youtube.com/watch?v=abc123"></div>'
    '</body></html>')
WNL_PAGE = (
    '<html><body><h1 class="subject">WNL Title</h1>'
    '<a href="https://www.omroepwnl.nl/video/fragment/x__POMS_WNL_111" class="js-mid">Deel 1</a>'
    '<a href="https://www.omroepwnl.nl/video/fragment/y__POMS_WNL_222" class="js-mid">Deel 2</a>'
    '</body></html>')
ANDERE_PAGE = (
    '<html><body><h1 class="page-title">Andere Title</h1>'
    '<figure class="episode-container episode-page" data-prid="VPWON_333"></figure>'
    '<figure class="episode-container episode-page" data-prid="VPWON_444"></figure>'
    '</body></html>')


class FakeCookieJar:
    def get_cookie_header(self, url):
        return ''

    def set_cookie(self, cookie):
        pass


class FakeYDL:
    def __init__(self):
        self.params = {'geo_bypass': False}
        self.cookiejar = FakeCookieJar()

    def to_screen(self, *args, **kwargs):
        pass

    def report_warning(self, *args, **kwargs):
        pass

    def write_debug(self, *args, **kwargs):
        pass

    def deprecation_warning(self, *args, **kwargs):
        pass

    class Styles:
        EMPHASIS = 'emphasis'

    def _format_err(self, text, style=None):
        return text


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


class FakeWebSocket:
    def __init__(self, messages):
        self._messages = list(messages)
        self.sent = []

    def send(self, data):
        self.sent.append(data)

    def recv(self):
        return self._messages.pop(0) if self._messages else ''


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
    # niconico video
    if url.startswith('https://www.nicovideo.jp/api/watch/'):
        if '/sm12345678' in url:
            return FakeResponse(_j(NICO_API), url)
        if '/sm99999999' in url:
            return FakeResponse(_j(NICO_PREMIUM), url)
        if '/sm40440440' in url:
            return FakeResponse(_j(NICO_NOTFOUND), url)
        if '/sm40340340' in url:
            return FakeResponse(_j(NICO_GEO), url)
        if '/sm40340341' in url:
            return FakeResponse(_j(NICO_SCHEDULED), url)
    if url.startswith('https://nvapi.nicovideo.jp/v1/watch/'):
        return FakeResponse(_j(NICO_ACCESS), url)
    if url.startswith('https://cdn.example.com/nico/master.m3u8'):
        return FakeResponse(NICO_MASTER, url)
    if url.startswith('https://nvcomment.example.com/v1/threads'):
        return FakeResponse(_j(NICO_COMMENTS), url)
    # niconico playlists
    if url.startswith('https://nvapi.nicovideo.jp/v2/mylists/27411728'):
        return FakeResponse(_j(NICO_MYLIST), url)
    if url.startswith('https://nvapi.nicovideo.jp/v2/series/110226'):
        return FakeResponse(_j(NICO_SERIES), url)
    if url.startswith('https://nvapi.nicovideo.jp/v1/users/me/watch/history'):
        return FakeResponse(_j(NICO_HISTORY), url)
    if url.startswith('https://nvapi.nicovideo.jp/v1/users/me/likes'):
        return FakeResponse(_j(NICO_LIKES), url)
    if url.startswith('https://nvapi.nicovideo.jp/v2/users/419948/videos'):
        if 'page=2' in url:
            return FakeResponse(_j(NICO_USER_P2), url)
        return FakeResponse(_j(NICO_USER_P1), url)
    # niconico search / tag (page is in the query string)
    if url.startswith('https://www.nicovideo.jp/search/') or \
            url.startswith('https://www.nicovideo.jp/tag/'):
        if 'page=50' in url:
            return FakeResponse(_search_page(['sm500']), url)
        if 'page=2' in url:
            return FakeResponse(_search_page(['sm333']), url)
        if 'page=3' in url:
            return FakeResponse(_search_page([]), url)
        return FakeResponse(_search_page(['sm111', 'sm222']), url)
    # niconico live
    if url.startswith('wss://example.com/ws'):
        return FakeWebSocket(LIVE_WS_MESSAGES)
    if url.startswith('https://live.nicovideo.jp/watch/lv329299587'):
        return FakeResponse(LIVE_PAGE, url)
    if url.startswith('https://live.nicovideo.jp/watch/lv111111111'):
        return FakeResponse(LIVE_ERROR_PAGE, url)
    if url.startswith('https://live.nicovideo.jp/watch/lv222222222'):
        return FakeResponse(LIVE_PAGE, url + '?age_auth=1')
    if url.startswith('https://cdn.example.com/live/master.m3u8'):
        return FakeResponse(LIVE_MASTER, url)
    # niconico channel
    if url.startswith('https://ch.nicovideo.jp/'):
        return FakeResponse(CHANNEL_PAGE, url)
    # npo
    if url.startswith('https://www.npostart.nl/api/token'):
        return FakeResponse('', url)
    if url.startswith('https://www.ntr.nl/ajax/player/embed/'):
        return FakeResponse(_j(NPO_PLAYER_NOEMBED), url)
    if url.startswith('https://www.npostart.nl/player/'):
        if '/DRM_123' in url:
            return FakeResponse(_j(NPO_PLAYER_NOEMBED), url)
        return FakeResponse(_j(NPO_PLAYER), url)
    if url.startswith('https://start-player.npo.nl/video/'):
        from urllib.parse import parse_qs, urlparse
        profile = parse_qs(urlparse(url).query).get('profile', [''])[0]
        if '/VPWON_1234567/' in url:
            return FakeResponse(_j(NPO_STREAMS.get(profile, {})), url)
        if '/DRM_123/' in url:
            return FakeResponse(_j(NPO_STREAMS_DRM.get(profile, {})), url)
        return FakeResponse(_j(NPO_STREAMS_DIRECT.get(profile, {})), url)
    if url.startswith('https://embed.example.com/npo/embed'):
        return FakeResponse(NPO_EMBED_PAGE, url)
    if url.startswith('https://cdn.example.com/npo/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/npo/manifest'):
        return FakeResponse(MPD, url)
    if url.startswith('https://cdn.example.com/npo/stream.ism/Manifest'):
        return FakeResponse(ISM, url)
    if url.startswith('https://www.npo.nl/live'):
        return FakeResponse(NPO_LIVE_PAGE, url)
    if url.startswith('https://www.npostart.nl/live'):
        return FakeResponse(NPO_LIVE_PAGE, url)
    if url.startswith('http://www.npo.nl/radio/radio-5/fragment/174356'):
        return FakeResponse(NPO_RADIO_FRAGMENT_PAGE, url)
    if url.startswith('http://www.npo.nl/radio/radio-1'):
        return FakeResponse(NPO_RADIO_PAGE, url)
    if url.startswith('http://www.schooltv.nl/video/'):
        return FakeResponse(SCHOOLTV_PAGE, url)
    if url.startswith('http://hetklokhuis.nl/'):
        return FakeResponse(HETKLOKHUIS_PAGE, url)
    if url.startswith('http://www.vpro.nl/'):
        return FakeResponse(VPRO_PAGE, url)
    if url.startswith('http://www.omroepwnl.nl/video/detail/'):
        return FakeResponse(WNL_PAGE, url)
    if url.startswith('http://anderetijden.nl/'):
        return FakeResponse(ANDERE_PAGE, url)
    if not fatal:
        return False
    raise ExtractorError('no fixture: ' + url)


InfoExtractor._request_webpage = fake_request
# No netrc / login lookup in the oracle (C++ port has no login either).
InfoExtractor._get_login_info = lambda self, *a, **kw: (None, None)


def materialize(obj):
    import types
    if isinstance(obj, PagedList):
        return [materialize(x) for x in obj]
    import itertools
    if isinstance(obj, (types.GeneratorType, map, itertools.islice)):
        return [materialize(x) for x in obj]
    if isinstance(obj, dict):
        return {k: ('<websocket>' if k == 'ws' else materialize(v))
                for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [materialize(x) for x in obj]
    return obj


def dump(obj):
    return json.dumps(materialize(obj), indent=1, sort_keys=True,
                      ensure_ascii=False, default=str)


def get_ie(key):
    from yt_dlp.extractor.niconico import (
        NicovideoSearchDateIE,
        NicovideoSearchIE,
        NicovideoSearchURLIE,
        NicovideoTagURLIE,
        NiconicoChannelIE,
        NiconicoHistoryIE,
        NiconicoIE,
        NiconicoLiveIE,
        NiconicoPlaylistIE,
        NiconicoSeriesIE,
        NiconicoUserIE,
    )
    from yt_dlp.extractor.npo import (
        AndereTijdenIE,
        HetKlokhuisIE,
        NPOLiveIE,
        NPOIE,
        NPORadioFragmentIE,
        NPORadioIE,
        SchoolTVIE,
        VPROIE,
        WNLIE,
    )
    return {
        'niconico': (NiconicoIE, 'https://www.nicovideo.jp/watch/sm12345678'),
        'niconico-premium': (NiconicoIE, 'https://www.nicovideo.jp/watch/sm99999999'),
        'niconico-notfound': (NiconicoIE, 'https://www.nicovideo.jp/watch/sm40440440'),
        'niconico-geo': (NiconicoIE, 'https://www.nicovideo.jp/watch/sm40340340'),
        'niconico-scheduled': (NiconicoIE, 'https://www.nicovideo.jp/watch/sm40340341'),
        'niconico-playlist': (NiconicoPlaylistIE, 'https://www.nicovideo.jp/mylist/27411728'),
        'niconico-series': (NiconicoSeriesIE, 'https://www.nicovideo.jp/user/44113208/series/110226'),
        'niconico-history': (NiconicoHistoryIE, 'https://www.nicovideo.jp/my/history'),
        'niconico-history-like': (NiconicoHistoryIE, 'https://www.nicovideo.jp/my/history/like'),
        'nicovideo-search': (NicovideoSearchIE, 'nicosearch2:testquery'),
        'nicovideo-search-url': (NicovideoSearchURLIE, 'https://www.nicovideo.jp/search/sm9?sort=h'),
        'nicovideo-search-date': (NicovideoSearchDateIE, 'nicosearchdateall:datequery'),
        'nicovideo-tag': (NicovideoTagURLIE, 'https://www.nicovideo.jp/tag/testtag'),
        'niconico-user': (NiconicoUserIE, 'https://www.nicovideo.jp/user/419948'),
        'niconico-live': (NiconicoLiveIE, 'https://live.nicovideo.jp/watch/lv329299587'),
        'niconico-live-error': (NiconicoLiveIE, 'https://live.nicovideo.jp/watch/lv111111111'),
        'niconico-live-age': (NiconicoLiveIE, 'https://live.nicovideo.jp/watch/lv222222222'),
        'niconico-channel': (NiconicoChannelIE, 'https://ch.nicovideo.jp/higurashianime/video'),
        'niconico-channel-page': (NiconicoChannelIE, 'https://ch.nicovideo.jp/higurashianime/video?page=2'),
        'niconico-channel-search': (NiconicoChannelIE, 'https://ch.nicovideo.jp/search/keyword?channel_id=ch2585696'),
        'niconico-channel-so': (NiconicoChannelIE, 'https://ch.nicovideo.jp/amiami-ch/video/so44060088'),
        'npo': (NPOIE, 'https://www.npo.nl/tegenlicht/25-02-2013/VPWON_1234567'),
        'npo-ntr': (NPOIE, 'http://www.ntr.nl/Aap-Poot-Pies/27/detail/Aap-poot-pies/VPWON_7654321'),
        'npo-drm': (NPOIE, 'https://www.npo.nl/show/01-01-2020/DRM_123'),
        'npo-live': (NPOLiveIE, 'https://www.npo.nl/live/npo-1'),
        'npo-live-default': (NPOLiveIE, 'https://www.npo.nl/live'),
        'npo-radio': (NPORadioIE, 'http://www.npo.nl/radio/radio-1'),
        'npo-radio-fragment': (NPORadioFragmentIE, 'http://www.npo.nl/radio/radio-5/fragment/174356'),
        'schooltv': (SchoolTVIE, 'http://www.schooltv.nl/video/test-slug/'),
        'hetklokhuis': (HetKlokhuisIE, 'http://hetklokhuis.nl/tv-uitzending/3471/Zwaartekrachtsgolven'),
        'vpro': (VPROIE, 'http://www.vpro.nl/programmas/2doc/2015/sergio-herman.html'),
        'wnl': (WNLIE, 'http://www.omroepwnl.nl/video/detail/vandaag-de-dag-6-mei__060515'),
        'anderetijden': (AndereTijdenIE, 'http://anderetijden.nl/programma/1/Andere-Tijden/aflevering/676/Test-Slug'),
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
        cls, url = get_ie(key)
        ie = cls(FakeYDL())
        try:
            # _real_extract directly: ie.extract() post-processing needs a
            # full YoutubeDL; the C++ port returns the raw info dict too.
            ie.initialize()
            info = ie._real_extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
