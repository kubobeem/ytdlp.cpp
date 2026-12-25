"""Oracle for the C++ group59 port: run Python yt-dlp's real
orf / smotrim / wykop / frontendmasters extractors on the same
fixtures the C++ tests embed, and dump JSON.

Usage: PYTHONPATH=~/workspace/ytdlp-cpp python3 cpp/scripts/oracle_group59.py [case ...]

No real site is contacted: InfoExtractor._request_webpage is replaced
by the fixture router. Hardcoded credentials in the upstream modules
(the Wykop frontend key/secret, the ORF ON encrypted-id prefix) are
never printed; the router ignores their values (it base64-decodes the
ORF ON id and keeps only the trailing digits). FrontendMasters login
is not exercised: the course/video API fixtures answer directly,
mirroring the C++ port (which has no login/cookie machinery).
"""
import base64
import io
import json
import os
import re
import sys
import urllib.parse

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

F4M = """<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <baseURL>https://cdn.example.com/vod/</baseURL>
  <mimeType>video/mp4</mimeType>
  <media bitrate="800" width="640" height="360" url="low.mp4"/>
  <media bitrate="2500" width="1280" height="720" url="https://other.example.com/high.mp4"/>
</manifest>"""


def _j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- orf ----
ORF_RADIO_OOE = {
    'title': 'Guten Morgen OÖ',
    'subtitle': '<p>Morning <b>show</b> description.</p>',
    'programTitle': 'Guten Morgen',
    'streams': [
        {'loopStreamId': None, 'start': 0, 'end': 1000},
        {'loopStreamId': '2022-08-01_0459_tl_66_7DaysMon1_319062.mp3',
         'start': 1659322789000, 'end': 1659340789000},
        {'loopStreamId': 'second.mp3', 'start': 'bad', 'end': None},
    ],
}
ORF_RADIO_FM4 = {
    'title': 'FM4 Show', 'subtitle': None, 'programTitle': None,
    'streams': [{'loopStreamId': 'fm4item.mp3', 'start': 1483776000000,
                 'end': 1483779600000}],
}
ORF_PODCAST = {'payload': {
    'enclosures': [{'url': 'https://cdn.example.com/orf/podcast.mp3',
                    'type': 'audio/mpeg'}],
    'title': 'Nicolas Stockhammer (15.10.2023)',
    'description': '<p>Podcast <b>description</b>.</p>',
    'duration': 3396000,
    'podcast': {'title': 'Frühstück bei mir'},
}}
ORF_IPTV_PAGE = """<html><head>
<meta property="og:title" content="Vulkan Calbuco - iptv.ORF.at">
<meta property="og:description" content="IPTV description">
<meta name="dc.date" content="2015-04-25">
</head><body><div data-video="350612"></div></body></html>"""
ORF_IPTV_DATA = [{
    'duration': 68197,
    'sources': {'default': {
        'loadBalancerUrl': 'https://cdn.example.com/orf/lb-iptv',
        'audioBitrate': '128', 'bitrate': 1500, 'videoFps': 25,
        'videoWidth': 640, 'videoHeight': 360,
        'preview': 'https://cdn.example.com/orf/iptv.jpg'}},
}]
ORF_IPTV_RENDITION = 'callback(' + _j({'redirect': {'rtmp': 'rtmp://cdn.example.com/orf/stream', 'hls': 'https://cdn.example.com/orf/iptv.m3u8', 'other': 'https://cdn.example.com/orf/movie.mp4'}}) + ');'
ORF_FM4_PAGE = """<html><head>
<meta property="og:title" content="Manu Delago live - fm4.ORF.at">
<meta property="og:description" content="FM4 story description">
<meta name="dc.date" content="2017-09-13">
</head><body>
<div data-videoid="547792"></div><div data-video="547798"></div>
<div data-videoid="547792"></div>
</body></html>"""


def _orf_fm4_data(video_id):
    return [{
        'duration': 1748520 if video_id == '547792' else 1504080,
        'sources': {'q8c': {
            'loadBalancerUrl': f'https://cdn.example.com/orf/lb-{video_id}',
            'audioBitrate': 192, 'bitrate': '2500', 'videoFps': '30',
            'videoWidth': 1280, 'videoHeight': 720,
            'preview': f'https://cdn.example.com/orf/{video_id}.jpg'}},
    }]


ORF_FM4_RENDITION = 'cb(' + _j({'redirect': {'f4m': 'https://cdn.example.com/orf/story.f4m'}}) + ');'


def _orf_segment(seg_id, title):
    return {
        'id': seg_id, 'title': title, 'description': f'{title} description',
        'exact_duration': 97707, 'video_type': 'segment',
        'age_classification': '12',
        'date': '2024-05-15T07:00:00Z', 'updated_at': '2024-05-15T07:33:14Z',
        '_embedded': {'image': {'public_urls': {'highlight_teaser': {
            'url': f'https://cdn.example.com/orf/seg{seg_id}.jpg'}}}},
        'sources': {'hls': [{'src': 'https://cdn.example.com/orf/seg.m3u8'}]},
    }


ORF_ON_SINGLE = {
    'id': 14210000, 'title': 'School of Champions (4/8)',
    'description': 'Episode description', 'exact_duration': 2651080,
    'video_type': 'episode', 'age_classification': '6',
    'date': '2024-01-29T08:48:42Z', 'release_date': '2024-01-28T08:46:02Z',
    'updated_at': '2024-04-10T10:37:43Z',
    '_embedded': {
        'image': {'public_urls': {'highlight_teaser': {
            'url': 'https://cdn.example.com/orf/on.jpg'}}},
        'segments': [_orf_segment(15639808, 'Segment One')],
        'subtitle': {'xml_url': 'https://cdn.example.com/orf/subs.xml',
                     'srt_url': 'https://cdn.example.com/orf/subs.srt',
                     'vtt_url': 'not a url'},
    },
    'sources': {
        'hls': [{'src': 'https://cdn.example.com/orf/on.m3u8'}],
        'dash': [{'src': 'https://cdn.example.com/orf/on.mpd'}],
        'other': [{'src': 'https://cdn.example.com/orf/on.mp4'}],
    },
}
ORF_ON_SEGMENTED = {
    'id': 14226549, 'headline': 'Segmented Headline',
    'teaser_text': 'Segmented teaser', 'exact_duration': 200000,
    'video_type': 'episode', 'episode_date': '2024-05-15T07:00:00Z',
    '_embedded': {'segments': [
        _orf_segment(15639808, 'Jugendbande'),
        _orf_segment(15639809, 'Second Segment'),
        {'id': 0, 'title': 'Zero Segment'},
    ]},
    'sources': {'hls': [{'src': 'https://cdn.example.com/orf/on.m3u8'}]},
}
ORF_ON_MULTI = {
    'id': 14227864, 'title': 'Formel 1', 'description': 'Race description',
    'exact_duration': 18410520, 'video_type': 'episode',
    'date': '2024-05-26T12:00:00Z',
    '_embedded': {'segments': [
        _orf_segment(17000001, 'Race Part 1'),
        _orf_segment(17000002, 'Race Part 2'),
    ]},
    'sources': {},
}
ORF_ON_DRM = {'id': 99900001, 'is_drm_protected': True, 'title': 'DRM Video'}

# ---- smotrim ----
SMOTRIM_VIDEO_PAGE = """<html><head>
<meta property="og:image" content="https://cdn.example.com/smotrim/video.jpg">
<script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "JSON-LD Title", "duration": "PT43M51S", "uploadDate": "2016-06-24T09:45:00Z", "interactionCount": 12345, "thumbnailUrl": "https://cdn.example.com/smotrim/ld.jpg"}</script>
</head><body>
<a class="tags-list__link" href="/tag/a"> Tag One </a>
<a class="tags-list__link extra" href="/tag/b">Tag <b>Two</b></a>
<a class="tags-list__link" href="/tag/c"></a>
</body></html>"""
SMOTRIM_VIDEO = {'data': {
    'age_restrictions': 16,
    'template': {'share_url': 'https://smotrim.ru/video/1539617'},
    'playlist': {'medialist': [
        {'id': 1, 'title': 'Wrong Item'},
        {'id': 1539617, 'episodeTitle': '', 'title': 'Урок <b>№16</b>',
         'channelId': 76, 'anons': '<p>Lesson <b>description</b>.</p>',
         'season': 'Season 1', 'brand_title': '', 'brandTitle': 'Полиглот',
         'brand_id': 60562,
         'sources': {'m3u8': {'auto': 'https://cdn.example.com/smotrim/video.m3u8',
                              'bad': 'not a url'}}},
    ]},
}}
SMOTRIM_AUDIO_PAGE = """<html><head>
<meta name="twitter:image" content="https://cdn.example.com/smotrim/audio.jpg">
</head><body>
<input class="bookmark" value="{&quot;subtitle&quot;: &quot;Bookmark Title&quot;, &quot;published&quot;: &quot;2021-06-28T10:12:38Z&quot;}">
<a class="tags-list__link" href="/tag/a">Audio Tag</a>
</body></html>"""
SMOTRIM_AUDIO = {'data': {
    'age_restrictions': None,
    'template': {'share_url': 'https://smotrim.ru/audio/2573986'},
    'playlist': {'medialist': [{
        'id': 2573986, 'title': 'Радиоспектакль', 'channelId': '81',
        'anons': 'Audio description', 'brandTitle': 'Арсен Люпен',
        'brand_id': '66461', 'audio_url': 'https://cdn.example.com/smotrim/audio.mp3',
        'duration': '3072'}]},
}}
SMOTRIM_LIVE_PAGE = """<html><head>
<meta property="og:image" content="https://cdn.example.com/smotrim/live.jpg">
<script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "Live JSON-LD", "uploadDate": "2025-01-01T00:00:00Z"}</script>
</head><body><a class="tags-list__link" href="/tag/live">Live Tag</a></body></html>"""
SMOTRIM_LIVE = {'data': {
    'age_restrictions': 0,
    'template': {'share_url': 'https://smotrim.ru/channel/4'},
    'playlist': {'medialist': [{
        'id': 19201, 'title': 'Россия К', 'channelId': 4,
        'anons': 'Смотрим прямой эфир «Россия К»',
        'sources': {'m3u8': {'auto': 'https://cdn.example.com/smotrim/live.m3u8'}}}]},
}}
SMOTRIM_AUDIO_LIVE_PAGE = """<html><head>
<meta property="og:image" content="https://cdn.example.com/smotrim/radio.jpg">
</head><body></body></html>"""
SMOTRIM_AUDIO_LIVE = {'data': {
    'age_restrictions': 0,
    'template': {'share_url': 'https://smotrim.ru/channel/81'},
    'playlist': {'medialist': [{
        'id': 81, 'title': 'Radio Live', 'channelId': 81,
        'source': {'auto': 'https://cdn.example.com/smotrim/radio.mp3'}}]},
}}
SMOTRIM_LOCKED = {'data': {'playlist': {'medialist': [{'locked': True}]}}}
SMOTRIM_GEO = {'data': {'playlist': {'medialist': [
    {'errors': '<p>Not available in your country</p>'}]}}}
SMOTRIM_CHANNEL_VIDEO = """<html><body>
<iframe class="main-player__frame" src="//player.smotrim.ru/iframe/live/uid/381308c7-a066-4c4f-9656-83e2e792a7b4"></iframe>
</body></html>"""
SMOTRIM_CHANNEL_AUDIO = ('<html><head><meta property="og:image" '
                         'content="https://cdn.example.com/smotrim/radio.jpg"></head>'
                         '<body><button class="audio-play-button" value="'
                         + urllib.parse.quote(_j({'source': '//player.smotrim.ru/iframe/audio-live/id/81'}))
                         + '"></button></body></html>')
SMOTRIM_BRAND_PAGE = """<html><head>
<meta property="og:title" content="Большие и маленькие">
</head><body><div class="brand-main-item__videos">Videos</div></body></html>"""
SMOTRIM_PODCAST_PAGE = """<html><head>
<meta name="twitter:title" content="Сила звука">
</head><body><div class="brand-main-item__audios">Audios</div></body></html>"""
SMOTRIM_SEASON_PAGE = """<html><head>
<meta property="og:title" content="Спасская">
</head><body>
<div class="seasons__item seasons__item--selected">3 сезон</div>
<a href="/video/111">One</a><a href="/video/222">Two</a>
<a href="/video/111">Dup</a><a href="/audio/333">Audio</a>
</body></html>"""


def _smotrim_page(links):
    return {'contents': [{'list': []}, {'list': [{'link': link} for link in links]}]}


# ---- wykop ----
WYKOP_DIG = {'data': {
    'slug': 'najbardziej-zrzedliwy-kot', 'title': 'Dig Title',
    'description': 'Dig description',
    'author': {'username': 'starnak'},
    'media': {'embed': {'url': 'https://www.youtube.com/watch?v=rlSTBvViflc',
                        'thumbnail': 'https://cdn.example.com/wykop/embed.jpg'},
              'photo': {'url': 'https://cdn.example.com/wykop/photo.jpg'}},
    'source': {'url': 'https://example.com/source'},
    'created_at': '2022-11-22 23:14:40', 'published_at': '2022-11-23 10:24:01',
    'votes': {'up': 100, 'down': 5}, 'comments': {'count': 12},
    'adult': False, 'tags': ['zwierzaczki', 'koty'],
}}
WYKOP_DIG_COMMENT = {'data': {
    'slug': 'comment-slug', 'content': 'Comment content',
    'author': {'username': 'Bartholomew'},
    'media': {'embed': {'url': 'https://www.youtube.com/watch?v=u6tEi2FmKZY'}},
    'created_at': '2023-01-23 08:09:05',
    'votes': {'up': 3, 'down': 1}, 'comments': {'count': 0},
    'adult': True, 'tags': [],
}}
WYKOP_POST = {'data': {
    'slug': 'kot-koty', 'content': '#kot #koty',
    'author': {'username': 'PawelW124'},
    'media': {'photo': {'url': 'https://cdn.example.com/wykop/post.jpg'}},
    'source': {'url': 'https://www.youtube.com/playlist?list=PL8JM'},
    'created_at': '2022-11-20 16:35:42',
    'votes': {'up': 50, 'down': 2}, 'comments': {'count': 7},
    'adult': False, 'tags': ['kot', 'koty'],
}}
WYKOP_POST_COMMENT = {'data': {
    'slug': 'tresc-komentarza', 'content': 'treść komentarza',
    'author': {'username': 'tpap'},
    'media': {'embed': {'url': 'https://www.youtube.com/watch?v=abc',
                        'thumbnail': 'https://cdn.example.com/wykop/t.jpg'}},
    'created_at': '2023-02-02 12:00:00',
    'votes': {'up': 1, 'down': 0}, 'comments': {'count': 2},
    'tags': [],
}}

# ---- frontendmasters ----
FM_COURSE = {
    'title': 'Introduction to Web Development',
    'description': 'Course description',
    'lessonElements': ['https://example.com/intro', 'Chapter Two',
                       'https://example.com/three', None, 42],
    'lessonData': {
        'hash-second': {'hash': 'hash-second', 'slug': 'second', 'title': 'Second Lesson',
                        'description': 'Second description',
                        'thumbnail': 'https://cdn.example.com/fm/second.jpg',
                        'index': 1, 'elementIndex': 3,
                        'timestamp': '00:05:30 - 00:10:00'},
        'hash-first': {'hash': 'hash-first', 'slug': 'tools', 'title': 'Tools',
                       'description': 'Tools description',
                       'thumbnail': 'https://cdn.example.com/fm/tools.jpg',
                       'index': 0, 'elementIndex': 1,
                       'timestamp': '00:00:00 - 00:05:30'},
        'hash-third': {'hash': 'hash-third', 'slug': 'third', 'title': None,
                       'description': None, 'thumbnail': None,
                       'index': 2, 'elementIndex': 5, 'timestamp': 'no range'},
        'hash-skip': {'slug': None, 'index': 3, 'elementIndex': 6},
        '': {'slug': 'no-id', 'index': 4, 'elementIndex': 7},
    },
}


class FakeResponse(io.BytesIO):
    def __init__(self, content, url):
        super().__init__(content.encode('utf-8') if isinstance(content, str) else content)
        self.url = url
        self.headers = {}

    def read(self, n=-1):
        return super().read(n)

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
        url += ('&' if '?' in url else '?') + urllib.parse.urlencode(query, doseq=True)
    # orf
    if url.startswith('http://audioapi.orf.at/ooe/'):
        return FakeResponse(_j(ORF_RADIO_OOE), url)
    if url.startswith('http://audioapi.orf.at/fm4/'):
        return FakeResponse(_j(ORF_RADIO_FM4), url)
    if url.startswith('https://audioapi.orf.at/radiothek/'):
        return FakeResponse(_j(ORF_PODCAST), url)
    if url.startswith('http://iptv.orf.at/stories/'):
        return FakeResponse(ORF_IPTV_PAGE, url)
    if url.startswith('https://fm4.orf.at/stories/'):
        return FakeResponse(ORF_FM4_PAGE, url)
    if 'bits.orf.at' in url:
        file_id = urllib.parse.parse_qs(urllib.parse.urlparse(url).query)['file'][0]
        if file_id == '350612':
            return FakeResponse(_j(ORF_IPTV_DATA), url)
        return FakeResponse(_j(_orf_fm4_data(file_id)), url)
    if url.startswith('https://cdn.example.com/orf/lb-iptv'):
        return FakeResponse(ORF_IPTV_RENDITION, url)
    if url.startswith('https://cdn.example.com/orf/lb-'):
        return FakeResponse(ORF_FM4_RENDITION, url)
    if url.startswith('https://api-tvthek.orf.at/api/v4.3/public/episode/encrypted/'):
        encoded = url.rsplit('/', 1)[-1]
        decoded = base64.b64decode(encoded).decode('utf-8', 'replace')
        digits = re.search(r'(\d+)$', decoded).group(1)
        data = {'14210000': ORF_ON_SINGLE, '14226549': ORF_ON_SEGMENTED,
                '14227864': ORF_ON_MULTI, '99900001': ORF_ON_DRM}[digits]
        return FakeResponse(_j(data), url)
    # smotrim
    if url.startswith('https://player.smotrim.ru/iframe/datavideo/id/1539617'):
        return FakeResponse(_j(SMOTRIM_VIDEO), url)
    if url.startswith('https://player.smotrim.ru/iframe/datavideo/id/111'):
        return FakeResponse(_j(SMOTRIM_LOCKED), url)
    if url.startswith('https://player.smotrim.ru/iframe/datavideo/id/222'):
        return FakeResponse(_j(SMOTRIM_GEO), url)
    if url.startswith('https://player.smotrim.ru/iframe/dataaudio/id/2573986'):
        return FakeResponse(_j(SMOTRIM_AUDIO), url)
    if url.startswith('https://player.smotrim.ru/iframe/datalive/uid/'):
        return FakeResponse(_j(SMOTRIM_LIVE), url)
    if url.startswith('https://player.smotrim.ru/iframe/dataaudiolive/id/81'):
        return FakeResponse(_j(SMOTRIM_AUDIO_LIVE), url)
    if url == 'https://smotrim.ru/video/1539617':
        return FakeResponse(SMOTRIM_VIDEO_PAGE, url)
    if url == 'https://smotrim.ru/audio/2573986':
        return FakeResponse(SMOTRIM_AUDIO_PAGE, url)
    if url == 'https://smotrim.ru/channel/4':
        return FakeResponse(SMOTRIM_LIVE_PAGE, url)
    if url == 'https://smotrim.ru/channel/81':
        return FakeResponse(SMOTRIM_CHANNEL_AUDIO, url)
    if url == 'https://smotrim.ru/channel/76':
        return FakeResponse(SMOTRIM_CHANNEL_VIDEO, url)
    if url == 'https://smotrim.ru/live/19201':
        return FakeResponse(SMOTRIM_CHANNEL_VIDEO, 'https://smotrim.ru/channel/76')
    if url.startswith('https://smotrim.ru/brand/64356'):
        return FakeResponse(SMOTRIM_BRAND_PAGE, url)
    if url.startswith('https://smotrim.ru/podcast/8021'):
        return FakeResponse(SMOTRIM_PODCAST_PAGE, url)
    if url.startswith('https://smotrim.ru/brand/65293/'):
        return FakeResponse(SMOTRIM_SEASON_PAGE, url)
    if url.startswith('https://smotrim.ru/api/videos'):
        page = urllib.parse.parse_qs(urllib.parse.urlparse(url).query)['page'][0]
        if page == '1':
            return FakeResponse(_j(_smotrim_page(
                [f'/video/{1000 + i}' for i in range(15)])), url)
        return FakeResponse(_j(_smotrim_page(['/video/2001', '/video/2002'])), url)
    if url.startswith('https://smotrim.ru/api/audios'):
        return FakeResponse(_j(_smotrim_page(['/audio/3001', '/audio/3002'])), url)
    # wykop (auth body ignored, never echoed)
    if url.startswith('https://wykop.pl/api/v3/auth'):
        return FakeResponse(_j({'data': {'token': 'PLACEHOLDER-TOKEN'}}), url)
    if url.startswith('https://wykop.pl/api/v3/links/6912923'):
        return FakeResponse(_j(WYKOP_DIG), url)
    if url.startswith('https://wykop.pl/api/v3/links/6992589/comments/'):
        return FakeResponse(_j(WYKOP_DIG_COMMENT), url)
    if url.startswith('https://wykop.pl/api/v3/entries/68893343'):
        return FakeResponse(_j(WYKOP_POST), url)
    if url.startswith('https://wykop.pl/api/v3/entries/70084873/comments/'):
        return FakeResponse(_j(WYKOP_POST_COMMENT), url)
    # frontendmasters
    if url.startswith('https://api.frontendmasters.com/v1/kabuki/courses/'):
        return FakeResponse(_j(FM_COURSE), url)
    if url.startswith('https://api.frontendmasters.com/v1/kabuki/video/'):
        qs = urllib.parse.parse_qs(urllib.parse.urlparse(url).query)
        ext, height = qs['f'][0], qs['r'][0]
        if (ext, height) in (('webm', '720'), ('mp4', '360')):
            return FakeResponse(_j({'url': None}), url)
        return FakeResponse(_j({'url': f'https://cdn.example.com/fm/video-{height}.{ext}'}), url)
    # manifests
    if url.endswith('.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.endswith('.mpd'):
        return FakeResponse(MPD, url)
    if url.endswith('.f4m'):
        return FakeResponse(F4M, url)
    if fatal:
        raise ExtractorError('no fixture: ' + url.split('?')[0])
    return False


InfoExtractor._request_webpage = fake_request


class _CookieJar:
    def get_cookie_header(self, url):
        return ''


class _Cache:
    def load(self, *args, **kwargs):
        return None

    def store(self, *args, **kwargs):
        pass


class FakeYDL:
    def __init__(self, params=None):
        self.params = params or {}
        self.cookiejar = _CookieJar()
        self.cache = _Cache()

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
    # OnDemandPagedList and friends: exhaust them
    if obj.__class__.__name__ in ('OnDemandPagedList', 'PagedList', 'LazyList'):
        return [materialize(x) for x in obj]
    return obj


def dump(obj):
    return json.dumps(materialize(obj), indent=1, sort_keys=True,
                      ensure_ascii=False, default=str)


def get_case(key):
    from yt_dlp.extractor.frontendmasters import (
        FrontendMastersCourseIE, FrontendMastersIE, FrontendMastersLessonIE)
    from yt_dlp.extractor.orf import (
        ORFFM4StoryIE, ORFIPTVIE, ORFONIE, ORFPodcastIE, ORFRadioIE)
    from yt_dlp.extractor.smotrim import (
        SmotrimAudioIE, SmotrimIE, SmotrimLiveIE, SmotrimPlaylistIE)
    from yt_dlp.extractor.wykop import (
        WykopDigCommentIE, WykopDigIE, WykopPostCommentIE, WykopPostIE)
    return {
        'orf-radio': (ORFRadioIE, 'https://radiothek.orf.at/ooe/20220801/OGMO', None),
        'orf-radio-fm4': (ORFRadioIE, 'http://fm4.orf.at/player/20170107/4CC', None),
        'orf-podcast': (ORFPodcastIE, 'https://sound.orf.at/podcast/oe3/fruehstueck/nicolas-1', None),
        'orf-iptv': (ORFIPTVIE, 'http://iptv.orf.at/stories/2275236/', None),
        'orf-fm4-story': (ORFFM4StoryIE, 'https://fm4.orf.at/stories/2865738/', None),
        'orf-on': (ORFONIE, 'https://on.orf.at/video/14210000/school-of-champions-48', None),
        'orf-on-segment': (ORFONIE, 'https://on.orf.at/video/14226549/15639808/jugendbande',
                           {'noplaylist': True}),
        'orf-on-segmented': (ORFONIE, 'https://on.orf.at/video/14226549', None),
        'orf-on-multi': (ORFONIE, 'https://on.orf.at/video/14227864/formel-1', None),
        'orf-on-prefer-segments': (ORFONIE, 'https://on.orf.at/video/14226549',
                                   {'extractor_args': {'orfon': {'prefer_segments_playlist': ['1']}}}),
        'orf-on-drm': (ORFONIE, 'https://on.orf.at/video/99900001', None),
        'smotrim-video': (SmotrimIE, 'https://smotrim.ru/video/1539617', None),
        'smotrim-audio': (SmotrimAudioIE, 'https://smotrim.ru/audio/2573986', None),
        'smotrim-live-channel': (SmotrimLiveIE, 'https://smotrim.ru/channel/76', None),
        'smotrim-live-redirect': (SmotrimLiveIE, 'https://smotrim.ru/live/19201', None),
        'smotrim-audio-live-channel': (SmotrimLiveIE, 'https://smotrim.ru/channel/81', None),
        'smotrim-locked': (SmotrimIE, 'https://smotrim.ru/video/111', None),
        'smotrim-geo': (SmotrimIE, 'https://smotrim.ru/video/222', None),
        'smotrim-playlist-brand': (SmotrimPlaylistIE, 'https://smotrim.ru/brand/64356', None),
        'smotrim-playlist-podcast': (SmotrimPlaylistIE, 'https://smotrim.ru/podcast/8021', None),
        'smotrim-playlist-season': (SmotrimPlaylistIE, 'https://smotrim.ru/brand/65293/3-sezon', None),
        'wykop-dig': (WykopDigIE, 'https://wykop.pl/link/6912923/najbardziej-zrzedliwy-kot', None),
        'wykop-dig-comment': (WykopDigCommentIE, 'https://wykop.pl/link/6992589/slug/komentarz/114540527', None),
        'wykop-post': (WykopPostIE, 'https://wykop.pl/wpis/68893343/kot-koty', None),
        'wykop-post-comment': (WykopPostCommentIE, 'https://wykop.pl/wpis/70084873/test#249303979', None),
        'fm-video': (FrontendMastersIE, 'frontendmasters:a2qogef6ba', None),
        'fm-lesson': (FrontendMastersLessonIE, 'https://frontendmasters.com/courses/web-development/tools', None),
        'fm-course': (FrontendMastersCourseIE, 'https://frontendmasters.com/courses/web-development/', None),
        'fm-lesson-missing': (FrontendMastersLessonIE, 'https://frontendmasters.com/courses/web-development/nope', None),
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
        cls, url, params = get_case(key)
        ie = cls(FakeYDL(params))
        try:
            info = ie._real_extract(url)
            print(f'=== {key} ===')
            print(dump(info))
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')


if __name__ == '__main__':
    main()
