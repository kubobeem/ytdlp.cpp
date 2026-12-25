"""Oracle for the C++ group55 port: run Python yt-dlp's real
imgur / mlb / nfl / nytimes extractors on the same fixtures the
C++ tests embed, and dump JSON.

Usage: PYTHONPATH=~/workspace/ytdlp-cpp python3 cpp/scripts/oracle_group55.py [case ...]

No real site is contacted: InfoExtractor._request_webpage is replaced
by the fixture router. Hardcoded credentials in the upstream modules
(imgur client_id, NFL client data / API key, NYTimes token) are never
printed; the router ignores their values. For the login-gated
MLBTV / NFLPlus flows the token state is preset to placeholders,
mirroring the C++ port (which has no login/cookie/cache machinery).
"""
import io
import json
import os
import sys
import uuid

sys.path.insert(0, os.path.expanduser('~/workspace/ytdlp-cpp'))
from yt_dlp.extractor.common import InfoExtractor
from yt_dlp.utils import ExtractorError

M3U8_MASTER = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
"""

M3U8_AUDIO = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=128000,CODECS="mp4a.40.2"
audio.m3u8
"""


def _j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- imgur ----
IMGUR_MEDIA = {
    'account_id': 12345,
    'account': {'username': ' alice ', 'avatar_url': 'https://i.imgur.com/avatar.png'},
    'upvote_count': 10, 'downvote_count': 2, 'comment_count': 3,
    'is_mature': True,
    'created_at': '2020-01-02T03:04:05Z', 'updated_at': '2020-01-03T03:04:05Z',
    'media': [{
        'id': 'A61SaA1', 'type': 'video',
        'url': 'https://i.imgur.com/A61SaA1.mp4', 'ext': 'mp4',
        'width': 640, 'height': 360, 'size': 123456, 'mime_type': 'video/mp4',
        'metadata': {
            'is_animated': True, 'has_sound': True,
            'title': ' Meta Title ', 'description': 'Meta description',
            'duration': 12.5,
            'created_at': '2019-12-31T00:00:00Z',
            'updated_at': '2020-01-01T00:00:00Z',
        },
    }],
}
IMGUR_MEDIA_IMAGE = {
    'account_id': '678', 'account': {'username': 'bob'},
    'upvote_count': '5', 'is_mature': False,
    'created_at': '2021-06-01T00:00:00Z',
    'media': [{
        'id': 'IMG2abc', 'type': 'image',
        'url': 'https://i.imgur.com/IMG2abc.gif',
        'width': 320, 'height': 240, 'size': 9999, 'mime_type': 'image/gif',
        'metadata': {'is_animated': True, 'has_sound': False,
                     'description': 'Discover the magic of the internet at Imgur'},
    }],
}
IMGUR_MEDIA_STILL = {
    'media': [{'id': 'STILL1', 'type': 'image',
               'url': 'https://i.imgur.com/STILL1.jpg',
               'metadata': {'is_animated': False}}],
}
IMGUR_PAGE = """<html><head>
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
</body></html>"""
IMGUR_ALBUM_SINGLE = {
    'title': ' Gallery Title ', 'description': 'Gallery description',
    'is_album': True,
    'media': [
        {'id': 'VID1abc', 'type': 'video', 'metadata': {'is_animated': True}},
        {'id': 'IMGx', 'type': 'image', 'metadata': {'is_animated': False}},
    ],
}
IMGUR_ALBUM_MULTI = {
    'title': 'Multi Gallery', 'is_album': True,
    'media': [
        {'id': 'VID1abc', 'type': 'video', 'metadata': {}},
        {'id': 'VID2def', 'type': 'image', 'metadata': {'is_animated': True}},
        {'id': 12345, 'type': 'video', 'metadata': {}},
    ],
}
IMGUR_ALBUM_ONE = {
    'title': 'One Album', 'description': 'Album description', 'is_album': True,
    'media': [{'id': 'VID9xyz', 'type': 'video', 'metadata': {}}],
}

# ---- mlb ----
MLB_DETAILS = {
    'id': '34698933', 'title': "Ackley's spectacular catch",
    'description': 'MLB description', 'date': '2014-07-22T01:30:00Z',
    'duration': '1:06', 'language': 'EN',
    'playbacks': [
        {'name': 'HLS', 'url': 'https://cdn.example.com/mlb/master.m3u8'},
        {'name': 'MP4_2500K_1280X720',
         'url': 'https://cdn.example.com/mlb/video_1280x720_30_2500K.mp4'},
        {'name': 'MP4_800K_640X360',
         'url': 'https://cdn.example.com/mlb/video.mp4'},
        {'name': 'EMPTY', 'url': ''},
    ],
    'image': {'cuts': [
        {'src': 'https://cdn.example.com/mlb/thumb1.jpg', 'width': 640, 'height': 360},
        {'src': 'https://cdn.example.com/mlb/thumb2.jpg', 'width': '320', 'height': None},
        {'width': 1, 'height': 1},
    ]},
    'keywordsAll': [
        {'type': 'closed_captions_location_en',
         'value': 'https://cdn.example.com/mlb/en.srt'},
        {'type': 'player', 'value': 'someone'},
        {'type': 'closed_captions_location_es', 'value': ''},
    ],
}
MLB_VIDEO = {'data': {'mediaPlayback': [{
    'id': 'c04a8863-f569-42e6-9f87-992393657614',
    'title': 'MLB Video Title', 'description': 'MLB video description',
    'timestamp': '2014-07-22T01:30:00Z', 'language': 'ES',
    'feeds': [{
        'duration': '0:46',
        'closedCaptions': ['https://cdn.example.com/mlb/cc1.srt',
                           'https://cdn.example.com/mlb/cc2.srt'],
        'image': {'cuts': [
            {'src': 'https://cdn.example.com/mlb/vthumb.jpg',
             'width': 1280, 'height': 720}]},
        'playbacks': [
            {'name': 'MP4_1200K_960X540',
             'url': 'https://cdn.example.com/mlb/clip_960x540_25_1200K.mp4'},
        ],
    }],
}]}}
MLB_SCHEDULE = {'dates': [
    {'games': [{
        'gamePk': 661581, 'rescheduleDate': '2022-07-03',
        'officialDate': '2022-07-03', 'gameDate': '2022-07-03T17:05:00Z',
        'teams': {'away': {'team': {'name': 'Wrong Away'}},
                  'home': {'team': {'name': 'Wrong Home'}}},
        'broadcasts': [],
    }]},
    {'games': [{
        'gamePk': 661581, 'officialDate': '2022-07-02',
        'gameDate': '2022-07-02T17:05:00Z',
        'teams': {'away': {'team': {'name': 'St. Louis Cardinals'}},
                  'home': {'team': {'name': 'Philadelphia Phillies'}}},
        'broadcasts': [
            {'homeAway': 'home', 'type': 'TV', 'language': 'en',
             'mediaId': 'media-home',
             'mediaState': {'mediaStateCode': 'MEDIA_ON'}},
            {'homeAway': 'away', 'type': 'RADIO', 'language': 'en',
             'mediaId': 'media-away',
             'mediaState': {'mediaStateCode': 'MEDIA_ON'}},
            {'homeAway': 'home', 'type': 'RADIO', 'language': 'es',
             'mediaId': 'media-err',
             'mediaState': {'mediaStateCode': 'MEDIA_ON'}},
            {'homeAway': 'home', 'type': 'TV', 'language': 'en',
             'mediaId': 'media-off',
             'mediaState': {'mediaStateCode': 'MEDIA_OFF'}},
            {'homeAway': 'away', 'type': 'TV', 'language': 'en',
             'mediaId': None,
             'mediaState': {'mediaStateCode': 'MEDIA_ON'}},
        ],
    }]},
]}
MLB_PLAYBACK_HOME = {'data': {'initPlaybackSession': {'playback': {
    'url': 'https://cdn.example.com/mlbtv/home.m3u8', 'token': 'tok-home'}}}}
MLB_PLAYBACK_AWAY = {'data': {'initPlaybackSession': {'playback': {
    'url': 'https://cdn.example.com/mlbtv/away.m3u8', 'token': 'tok-away'}}}}
MLB_PLAYBACK_ERROR = {'errors': [{'message': 'blacked out'}],
                      'data': {'initPlaybackSession': None}}
MLB_ARTICLE_PAGE = """<html><head>
<meta property="og:title" content="Article Title">
</head><body><script>
window.initState = {"apolloCache": {"ROOT_QUERY": {"getArticle({\\"slug\\":\\"x\\"})": {
  "parts": [
    {"__typename": "Video", "type": "video", "slug": "first-video"},
    {"__typename": "Text", "type": "text", "slug": "ignored"},
    {"__typename": "Embed", "type": "video", "slug": "second-video"}
  ],
  "translationId": "36db7394-343c-4ea3-b8ca-ead2e61bca9a",
  "summary": "Article summary",
  "lastUpdatedDate": "2023-02-08T12:39:30Z"
}}}};
</script></body></html>"""

# ---- nfl ----
def _nfl_page(config_json):
    return ('<html><body><script id="video-config-1234abcd-1234-1234-1234-123456789abc">'
            + config_json + ';</script></body></html>')


NFL_PAGE = _nfl_page(_j({'live': False, 'playlist': [{
    'id': 'vid-1', 'url': 'https://cdn.example.com/nfl/video.mp4',
    'imageSrc': 'https://cdn.example.com/nfl/poster.jpg',
    'title': 'NFL Title', 'description': '<p>NFL <b>description</b>.</p>',
}]}))
NFL_AUDIO_PAGE = _nfl_page(_j({'playlist': [{
    'entityId': 'audio-1', 'url': 'https://cdn.example.com/nfl/audio.mp3',
    'audio': True, 'posterImage': 'https://cdn.example.com/nfl/audio.jpg',
    'title': 'NFL Audio', 'description': 'Audio description',
}]}))
NFL_MCP_PAGE = _nfl_page(_j({'live': True, 'playlist': [{'mcpID': '899441'}]}))
NFL_ARTICLE_PAGE = (
    '<html><body><h1 class="nfl-c-article__title"> Article <span>Title</span> </h1>'
    + _nfl_page(_j({'playlist': [{
        'id': 'art-1', 'url': 'https://cdn.example.com/nfl/art1.mp4',
        'title': 'Article Video One'}]}))
    + '\n' + _nfl_page(_j({'playlist': [{
        'id': 'art-2', 'url': 'https://cdn.example.com/nfl/art2.m3u8',
        'title': 'Article Video Two'}]}))
    + '</body></html>')


def _nfl_asset(mid):
    return {
        'accessUrl': 'https://cdn.example.com/nfl/asset-%s.m3u8' % mid,
        'metadata': {
            'event': {'def_title': 'Asset %s Title' % mid,
                      'def_description': 'Asset description',
                      'duration': 157},
            'thumbnails': [{'url': 'https://cdn.example.com/nfl/asset.jpg'},
                           {'url': 'not a url'}],
        },
    }


NFL_GAME = {'id': 424242}
NFL_REPLAYS = {'items': [
    {'subType': 'Full Game', 'mcpPlaybackId': '111'},
    {'subType': 'Condensed Game', 'mcpPlaybackId': '222'},
    {'subType': 'All-22', 'mcpPlaybackId': None},
    {'subType': 'Other', 'mcpPlaybackId': '333'},
]}
NFL_EPISODE = {'mcpPlaybackId': '444'}

# ---- nytimes ----
NYT_VIDEO = {'data': {'video': {
    'promotionalHeadline': 'NYT Video Title', 'summary': 'NYT summary',
    'firstPublished': '2014-04-28T12:02:12Z', 'duration': 419000,
    'bylines': [{'renderedRepresentation': 'By Brett Weiner'},
                {'renderedRepresentation': 'Jane Doe'}],
    'promotionalMedia': {'crops': [{'renditions': [
        {'name': 'thumb', 'width': 640, 'height': 360,
         'url': 'https://cdn.example.com/nyt/thumb.jpg'},
        {'name': 'small', 'width': '320', 'height': None,
         'url': 'https://cdn.example.com/nyt/small.jpg'},
        {'name': 'bad', 'url': 'not a url'},
    ]}]},
    'renditions': [
        {'type': 'hls', 'url': 'https://cdn.example.com/nyt/master.m3u8'},
        {'type': 'mp4-720', 'url': 'https://cdn.example.com/nyt/video.mp4',
         'width': 1280, 'height': 720, 'bitrate': 2500000,
         'fileSize': {'value': 50000000}},
        {'type': 'mpd', 'url': 'https://cdn.example.com/nyt/manifest.mpd'},
        {'type': 'thumbs', 'url': 'https://cdn.example.com/nyt/thumbs.jpg'},
        {'type': 'dup', 'url': 'https://cdn.example.com/nyt/video.mp4'},
        {'type': 'audio', 'url': 'https://cdn.example.com/nyt/audio.mp3',
         'bitrate': 128000},
    ],
}}}


def _nyt_block(source_id, typename='Video', **extra):
    block = {
        '__typename': typename, 'sourceId': source_id,
        'bylines': [{'renderedRepresentation': 'By Uploader'}],
        'duration': 97500, 'firstPublished': '2023-11-29T14:00:00Z',
        'promotionalMedia': {'crops': [{'renditions': [
            {'width': 640, 'height': 360,
             'url': 'https://cdn.example.com/nyt/block.jpg'}]}]},
        'renditions': [
            {'type': 'mp4', 'url': 'https://cdn.example.com/nyt/block-%s.mp4' % source_id,
             'width': 960, 'height': 540, 'bitrate': 1200000},
        ],
    }
    block.update(extra)
    return block


def _nyt_article_page(content, source_id='100000009202270'):
    data = {'initialData': {'data': {'article': {
        'sourceId': source_id,
        'firstPublished': '2023-11-29T14:00:00Z',
        'bylines': [{'creators': [{'displayName': 'Katie Rogers'},
                                  {'displayName': 'Second Creator'}]}],
        'promotionalMedia': {'assetCrops': [{'renditions': [
            {'width': 1200, 'height': 800,
             'url': 'https://cdn.example.com/nyt/article.jpg'}]}]},
        'sprinkledBody': {'content': content},
    }}}}
    return ('<html><head><title>Article Headline - The New York Times</title>'
            '<meta property="og:description" content="OG article description">'
            '</head><body><script>window.__preloadedData = '
            + _j(data).replace('"summary"', '"summary"')
            + ';</script></body></html>')


NYT_ARTICLE_SINGLE = _nyt_article_page([
    {'__typename': 'Paragraph',
     'summary': {'content': [{'text': 'Summary text'}]}},
    {'__typename': 'Block', 'media': _nyt_block('100000009202270')},
])
NYT_ARTICLE_LEDE = _nyt_article_page([
    {'__typename': 'Block',
     'ledeMedia': {'media': {k: v for k, v in _nyt_block('x').items() if k != 'sourceId'}}},
])
NYT_ARTICLE_MULTI = _nyt_article_page([
    {'__typename': 'Block', 'media': _nyt_block('111')},
    {'__typename': 'Block',
     'media': _nyt_block('222', typename='Audio',
                         fileUrl='https://cdn.example.com/nyt/audio-article.mp3',
                         renditions=[])},
])
NYT_ARTICLE_EMPTY = _nyt_article_page([
    {'__typename': 'Paragraph', 'summary': {'content': [{'text': 'No media'}]}},
])
NYT_COOKING_GUIDE = """<html><head>
<meta property="og:title" content="How to Cook a Turkey">
<meta property="og:description" content="Guide description">
</head><body>
<div class="video-item" data-video-id="100000000000001"></div>
<div class="video-item extra" data-video-id="100000000000002"></div>
<div data-video-player-id="100000000000003"></div>
</body></html>"""
NYT_COOKING_SINGLE = """<html><head>
<meta property="og:title" content="How to Make Mac and Cheese">
<meta property="og:description" content="Single guide description">
</head><body>
<div data-video-player-id="100000005835845"></div>
<p><span itemprop="author">Alison Roman</span></p>
</body></html>"""
NYT_RECIPE_PAGE = ('<html><body><script id="__NEXT_DATA__" type="application/json">'
                   + _j({'props': {'pageProps': {'recipe': {
                       'id': 1017817, 'title': 'Cranberry Curd Tart',
                       'topnote': '<p>Recipe <b>description</b>.</p>',
                       'publishedAt': 1447804800,
                       'contentAttribution': {'cardByline': 'David Tanis'},
                       'videoSrc': 'https://cdn.example.com/nyt/recipe.m3u8',
                       'image': {'crops': {'recipe': [
                           'https://cdn.example.com/nyt/recipe1.jpg',
                           'not a url',
                           'https://cdn.example.com/nyt/recipe2.jpg']}},
                   }}}})
                   + '</script></body></html>')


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
    body = data.decode('utf-8', 'replace') if isinstance(data, (bytes, bytearray)) else (data or '')
    # imgur (client_id in the query is ignored, never echoed)
    if url.startswith('https://api.imgur.com/post/v1/media/'):
        if '/media/A61SaA1' in url:
            return FakeResponse(_j(IMGUR_MEDIA), url)
        if '/media/IMG2abc' in url:
            return FakeResponse(_j(IMGUR_MEDIA_IMAGE), url)
        if '/media/STILL1' in url:
            return FakeResponse(_j(IMGUR_MEDIA_STILL), url)
    if url.startswith('https://api.imgur.com/post/v1/albums/'):
        if '/albums/YcAQlkx' in url:
            return FakeResponse(_j(IMGUR_ALBUM_SINGLE), url)
        if '/albums/MULTI1' in url:
            return FakeResponse(_j(IMGUR_ALBUM_MULTI), url)
        if '/albums/ALBUM1' in url:
            return FakeResponse(_j(IMGUR_ALBUM_ONE), url)
        if fatal:
            raise ExtractorError('no fixture for imgur album')
        return False
    if url.startswith('https://i.imgur.com/') and url.endswith('.gifv'):
        if 'A61SaA1' in url:
            return FakeResponse(IMGUR_PAGE, url)
        if fatal:
            raise ExtractorError('no fixture for imgur page')
        return False
    # mlb
    if url.startswith('http://content.mlb.com/mlb/item/id/v1/'):
        return FakeResponse(_j(MLB_DETAILS), url)
    if url.startswith('https://fastball-gateway.mlb.com/graphql'):
        return FakeResponse(_j(MLB_VIDEO), url)
    if url.startswith('https://statsapi.mlb.com/api/v1/schedule'):
        return FakeResponse(_j(MLB_SCHEDULE), url)
    if url.startswith('https://media-gateway.mlb.com/graphql'):
        if 'media-home' in body:
            return FakeResponse(_j(MLB_PLAYBACK_HOME), url)
        if 'media-err' in body:
            return FakeResponse(_j(MLB_PLAYBACK_ERROR), url)
        return FakeResponse(_j(MLB_PLAYBACK_AWAY), url)
    if url.startswith('https://cdn.example.com/mlb/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/mlbtv/home.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/mlbtv/away.m3u8'):
        return FakeResponse(M3U8_AUDIO, url)
    if url.startswith('https://www.mlb.com/news/'):
        return FakeResponse(MLB_ARTICLE_PAGE, url)
    # nfl
    if url.startswith('https://www.nfl.com/videos/plain-video'):
        return FakeResponse(NFL_PAGE, url)
    if url.startswith('https://www.chiefs.com/listen/'):
        return FakeResponse(NFL_AUDIO_PAGE, url)
    if url.startswith('https://www.nfl.com/videos/mcp-video'):
        return FakeResponse(NFL_MCP_PAGE, url)
    if url.startswith('https://www.buffalobills.com/news/'):
        return FakeResponse(NFL_ARTICLE_PAGE, url)
    if url.startswith('https://api.nfl.com/play/v1/asset/'):
        return FakeResponse(_j(_nfl_asset(url.rsplit('/', 1)[-1])), url)
    if url.startswith('https://api.nfl.com/football/v2/games/externalId/slug/'):
        return FakeResponse(_j(NFL_GAME), url)
    if url.startswith('https://api.nfl.com/content/v1/videos/replays'):
        return FakeResponse(_j(NFL_REPLAYS), url)
    if url.startswith('https://api.nfl.com/content/v1/videos/episodes/'):
        return FakeResponse(_j(NFL_EPISODE), url)
    if url.startswith('https://cdn.example.com/nfl/asset-'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/nfl/art2.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    # nytimes (token header ignored, never echoed)
    if url.startswith('https://samizdat-graphql.nytimes.com/graphql/v2'):
        return FakeResponse(_j(NYT_VIDEO), url)
    if url.startswith('https://cdn.example.com/nyt/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/nyt/recipe.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://www.nytimes.com/2023/11/29/business/dealbook/'):
        return FakeResponse(NYT_ARTICLE_SINGLE, url)
    if url.startswith('https://www.nytimes.com/2023/12/02/business/air-traffic'):
        return FakeResponse(NYT_ARTICLE_MULTI, url)
    if url.startswith('https://www.nytimes.com/2025/04/30/well/move/'):
        return FakeResponse(NYT_ARTICLE_LEDE, url)
    if url.startswith('https://www.nytimes.com/2023/09/29/health/'):
        return FakeResponse(NYT_ARTICLE_EMPTY, url)
    if url.startswith('https://cooking.nytimes.com/guides/13-'):
        return FakeResponse(NYT_COOKING_GUIDE, url)
    if url.startswith('https://cooking.nytimes.com/guides/50-'):
        return FakeResponse(NYT_COOKING_SINGLE, url)
    if url.startswith('https://cooking.nytimes.com/recipes/'):
        return FakeResponse(NYT_RECIPE_PAGE, url)
    if fatal:
        # Strip the query so no credential-bearing URL is ever echoed.
        raise ExtractorError('no fixture: ' + url.split('?')[0])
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
    import types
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


def get_case(key):
    from yt_dlp.extractor.imgur import ImgurAlbumIE, ImgurGalleryIE, ImgurIE
    from yt_dlp.extractor.mlb import MLBArticleIE, MLBIE, MLBTVIE, MLBVideoIE
    from yt_dlp.extractor.nfl import (
        NFLArticleIE, NFLIE, NFLPlusEpisodeIE, NFLPlusReplayIE)
    from yt_dlp.extractor.nytimes import (
        NYTimesArticleIE, NYTimesCookingIE, NYTimesCookingRecipeIE, NYTimesIE)
    return {
        'imgur': (ImgurIE, 'https://imgur.com/A61SaA1', None, None),
        'imgur-image': (ImgurIE, 'https://imgur.com/IMG2abc', None, None),
        'imgur-still': (ImgurIE, 'https://imgur.com/STILL1', None, None),
        'imgur-gallery-single': (ImgurGalleryIE, 'https://imgur.com/gallery/YcAQlkx', None, None),
        'imgur-gallery-multi': (ImgurGalleryIE, 'https://imgur.com/t/unmuted/MULTI1', None, None),
        'imgur-gallery-missing': (ImgurGalleryIE, 'https://imgur.com/gallery/NOTALBUM', None, None),
        'imgur-album': (ImgurAlbumIE, 'https://imgur.com/a/ALBUM1', None, None),
        'mlb': (MLBIE, 'https://www.mlb.com/mariners/video/catch/c-34698933', None, None),
        'mlb-video': (MLBVideoIE, 'https://www.mlb.com/mariners/video/catch-c34698933', None, None),
        'mlb-tv': (MLBTVIE, 'https://www.mlb.com/tv/g661581', None, 'mlbtv'),
        'mlb-article': (MLBArticleIE, 'https://www.mlb.com/news/manny-machado-robs', None, None),
        'nfl': (NFLIE, 'https://www.nfl.com/videos/plain-video', None, None),
        'nfl-audio': (NFLIE, 'https://www.chiefs.com/listen/breakdown', None, None),
        'nfl-mcp': (NFLIE, 'https://www.nfl.com/videos/mcp-video', None, 'nfl'),
        'nfl-article': (NFLArticleIE, 'https://www.buffalobills.com/news/story', None, None),
        'nfl-plus-replay-id': (NFLPlusReplayIE, 'https://www.nfl.com/plus/games/giants-at-vikings-2022-post-1/1572108', None, 'nfl'),
        'nfl-plus-replay-list': (NFLPlusReplayIE, 'https://www.nfl.com/plus/games/giants-at-vikings-2022-post-1', None, 'nfl'),
        'nfl-plus-replay-type': (NFLPlusReplayIE, 'https://www.nfl.com/plus/games/giants-at-vikings-2022-post-1',
                                 {'extractor_args': {'nflplusreplay': {'type': ['condensed_game']}}}, 'nfl'),
        'nfl-plus-episode': (NFLPlusEpisodeIE, 'https://www.nfl.com/plus/episodes/kurt-s-qb-insider', None, 'nfl'),
        'nytimes': (NYTimesIE, 'https://www.nytimes.com/video/opinion/100000002847155/verbatim.html', None, None),
        'nytimes-article': (NYTimesArticleIE, 'https://www.nytimes.com/2023/11/29/business/dealbook/kamala-harris-biden-voters.html', None, None),
        'nytimes-article-lede': (NYTimesArticleIE, 'https://www.nytimes.com/2025/04/30/well/move/hip-mobility-routine.html', None, None),
        'nytimes-article-multi': (NYTimesArticleIE, 'https://www.nytimes.com/2023/12/02/business/air-traffic-controllers-safety.html', None, None),
        'nytimes-article-empty': (NYTimesArticleIE, 'https://www.nytimes.com/2023/09/29/health/mosquitoes-genetic-engineering.html', None, None),
        'nytimes-cooking-guide': (NYTimesCookingIE, 'https://cooking.nytimes.com/guides/13-how-to-cook-a-turkey', None, None),
        'nytimes-cooking-single': (NYTimesCookingIE, 'https://cooking.nytimes.com/guides/50-how-to-make-mac-and-cheese', None, None),
        'nytimes-cooking-recipe': (NYTimesCookingRecipeIE, 'https://cooking.nytimes.com/recipes/1017817-cranberry-curd-tart', None, None),
    }[key]


def main():
    cases = sys.argv[1:] or None
    import inspect
    src = inspect.getsource(get_case)
    keys = []
    for line in src.splitlines():
        if "': (" in line:
            keys.append(line.split("'")[1])
    for key in keys:
        if cases and key not in cases:
            continue
        cls, url, params, setup = get_case(key)
        ie = cls(FakeYDL(params))
        if setup == 'mlbtv':
            ie._access_token = 'PLACEHOLDER'
            ie._token_expiry = 9999999999
            ie._device_id = 'PLACEHOLDER-DEVICE'
            ie._session_id = 'PLACEHOLDER-SESSION'
        elif setup == 'nfl':
            ie._TOKEN = 'PLACEHOLDER'
            ie._TOKEN_EXPIRY = 9999999999
        try:
            info = ie._real_extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
