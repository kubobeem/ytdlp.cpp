"""Oracle for the C++ group45 port: run Python yt-dlp's real
ard / ndr / prx extractors on the same fixtures the C++ tests embed,
and dump JSON.

Usage: PYTHONPATH=~/workspace/ytdlp-cpp python3 cpp/scripts/oracle_group45.py [case ...]

No real site is contacted: InfoExtractor._request_webpage is replaced
by the fixture router. The ARD age-verification (cookie/JWT) path is
not exercised: FakeYDL has no 'ams' cookie, matching the C++ port,
whose injected fetcher has no cookie jar.
"""
import io
import json
import os
import sys

sys.path.insert(0, os.path.expanduser('~/workspace/ytdlp-cpp'))
from yt_dlp.extractor.common import InfoExtractor
from yt_dlp.utils import ExtractorError, PagedList

M3U8_MASTER = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
"""

F4M = """<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <baseURL>https://cdn.example.com/ndr/</baseURL>
  <mimeType>video/mp4</mimeType>
  <media bitrate="800" width="640" height="360" url="low.mp4"/>
  <media bitrate="2500" width="1280" height="720" url="high.mp4"/>
</manifest>"""


def _j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- ard ----
ARD_BETA = {
    'title': 'Doctor Who (S06/E07) - Originalversion',
    'fskRating': 'FSK12',
    'tracking': {'atiCustomVars': {'contentId': 12939099}},
    'widgets': [
        {'type': 'teaser'},
        {'type': 'player_ondemand', 'mediaCollection': {'embedded': {
            'streams': [
                {'kind': 'main', 'media': [
                    {'url': 'https://cdn.example.com/ard/master.m3u8',
                     'audios': [{'kind': 'standard', 'languageCode': 'deu'}]},
                    {'url': 'https://cdn.example.com/ard/main_1280x720.mp4',
                     'forcedLabel': '720p', 'maxHResolutionPx': 1280,
                     'maxVResolutionPx': 720, 'videoCodec': 'avc1.64001f',
                     'audios': [{'kind': 'audioDescription', 'languageCode': 'deu'}]},
                    {'url': 'not a url', 'audios': []},
                ]},
                {'kind': 'sign', 'media': [
                    {'url': 'https://cdn.example.com/ard/sign.mp4', 'audios': []},
                ]},
            ],
            'subtitles': [
                {'languageCode': 'deu', 'sources': [
                    {'url': 'https://cdn.example.com/ard/de.vtt', 'kind': 'webvtt'},
                    {'url': 'https://cdn.example.com/ard/de.ttml', 'kind': 'ebutt'},
                    {'url': 'https://cdn.example.com/ard/de.srt', 'kind': 'other'},
                ]},
                {'sources': [
                    {'url': 'https://cdn.example.com/ard/und.vtt', 'kind': 'webvtt'},
                ]},
            ],
            'pluginData': {'jumpmarks@all': {'chapterArray': [
                {'chapterTime': 0, 'chapterTitle': 'Intro'},
                {'chapterTime': 10, 'chapterTitle': 'Start'},
                {'chapterTime': None, 'chapterTitle': 'Broken'},
                {'chapterTime': 60, 'chapterTitle': 'Middle'},
            ]}},
            'meta': {
                'title': 'Meta Title',
                'synopsis': 'Meta description.',
                'broadcastedOnDateTime': '2023-11-30T20:30:00+01:00',
                'seriesTitle': 'Doctor Who',
                'images': [{'url': 'https://cdn.example.com/ard/thumb.jpg'}],
                'durationSeconds': 5222,
                'clipSourceName': 'MDR',
            },
        }}},
    ],
}
ARD_BETA_FSK = {
    'title': 'Blocked (2)',
    'widgets': [{'type': 'player_live', 'blockedByFsk': True,
                 'mediaCollection': {'embedded': {'streams': [], 'meta': {}}}}],
}
ARD_COLLECTION = {
    'title': 'Staffel 1 Originalversion',
    'synopsis': 'Collection description.',
    'teasers': [
        {'type': 'video', 'id': 'item1', 'longTitle': 'Episode One',
         'duration': 1800, 'broadcastedOn': '2024-01-01T20:15:00+01:00',
         'links': {'target': {'urlId': 'videoId1'}}},
        {'type': 'compilation', 'id': 'item2', 'longTitle': 'Sub Collection',
         'links': {'target': {'id': 'collectionId2'}}},
        {'type': 'video', 'id': 'same', 'longTitle': 'Self',
         'links': {'target': {'urlId': 'QUIZID123'}}},
        {'type': 'video', 'id': 'noid', 'longTitle': 'No Target'},
    ],
}
ARD_SAMMLUNG = {
    'title': 'Sammlung Title',
    'synopsis': 'Sammlung description.',
    'teasers': [
        {'type': 'video', 'id': 's1', 'longTitle': 'Sammlung One',
         'duration': 60, 'links': {'target': {'urlId': 'sammlungVideo1'}}},
    ],
}
ARD_AUDIOTHEK = {'data': {'item': {
    'audioList': [
        {'href': 'https://cdn.example.com/ard/episode.mp3',
         'distributionType': 'download', 'audioBitrate': 128, 'audioCodec': 'mp3'},
        {'href': 'not a url', 'distributionType': 'stream',
         'audioBitrate': 64, 'audioCodec': 'aac'},
        {'href': 'https://cdn.example.com/ard/episode.m4a',
         'distributionType': 'stream', 'audioBitrate': '96', 'audioCodec': 'aac'},
    ],
    'show': {'title': 'Caiman Club'},
    'image': {'url1X1': 'https://cdn.example.com/ard/audio.jpg?w=960'},
    'programSet': {'publicationService': {'organizationName': 'WDR'}},
    'description': 'Audio description.',
    'title': 'CAIMAN CLUB (S04E04): Cash Out',
    'duration': 3339,
    'startDate': '2024-07-17T10:00:41+02:00',
    'episodeNumber': 4,
}}}
ARD_AUDIOTHEK_PLAYLIST = {'data': {'show': {
    'title': 'Mia Insomnia',
    'description': 'Playlist description.',
    'items': {'nodes': [
        {'url': 'https://www.ardaudiothek.de/episode/urn:ard:episode:aaaaaaaaaaaaaaaa/'},
        {'url': 'not a url'},
        {'url': 'https://www.ardsounds.de/episode/urn:ard:extra:bbbbbbbbbbbbbbbb/'},
    ]},
}}}

# ---- ndr ----
NDR_PAGE = """<html><head>
<meta name="embedURL" content="https://www.ndr.de/fernsehen/sendungen/abc123-player.html">
<script type="application/ld+json">
{"@context": "https://schema.org", "@type": "VideoObject",
 "name": "NDR Title", "description": "JSON-LD description.",
 "thumbnailUrl": "https://cdn.example.com/ndr/thumb.jpg",
 "uploadDate": "2024-01-02T03:04:05+01:00", "duration": "PT10M"}
</script></head><body>
<p itemprop="description">Page description.</p>
<span itemprop="datePublished" content="2024-01-02T03:04:05+01:00"></span>
</body></html>"""
NDR_SOPHORA_PAGE = """<html><body><script>
var sophoraID = "sophora123";
</script><img src="/panorama/archiv/2022/realid456">
<p itemprop="description">Sophora description.</p>
</body></html>"""
NDR_SOPHORA_FALLBACK_PAGE = """<html><body><script>
var sophoraID = "info789";
var pdt = "2024-02-03T04:05:06+01:00";
</script></body></html>"""
NDR_NOEMBED_PAGE = """<html><body><p>nothing here</p></body></html>"""
NJOY_PAGE = """<html><head>
<meta name="description" content="N-JOY description.">
</head><body>
<img src="/radio/njoy/beitrag123">
</body></html>"""
NDR_PPJSON = {
    'config': {'branding': 'NDR', 'publicationDate': '20240102030405'},
    'playlist': {
        'httpVideo': {'src': 'https://cdn.example.com/ndr/video_1280x720.mp4',
                      'quality': 'l', 'type': 'video/mp4'},
        'httpAudio': {'src': 'https://cdn.example.com/ndr/audio.mp3',
                      'quality': 's', 'type': 'audio/mpeg'},
        'hls': {'src': 'https://cdn.example.com/ndr/master.m3u8', 'quality': 'auto'},
        'hds': {'src': 'https://cdn.example.com/ndr/manifest.f4m', 'quality': 'auto'},
        'empty': {'quality': 'xs'},
        'config': {
            'title': 'NDR Embed Title',
            'streamType': 'httpVideo',
            'duration': '600',
            'poster': {
                'small': {'src': '/images/small.jpg', 'quality': 's'},
                'large': {'src': 'https://cdn.example.com/ndr/large.jpg', 'quality': 'xl'},
            },
            'tracks': [
                {'src': '/subs/de.ttml', 'srclang': 'de'},
                {'src': 'https://cdn.example.com/ndr/en.ttml'},
                {'srclang': 'fr'},
            ],
        },
    },
}

# ---- prx ----
def _image(img_id):
    return {'id': img_id, 'size': 12345, 'width': 640, 'height': 360,
            '_links': {'enclosure': {'href': f'https://cdn.example.com/prx/{img_id}.jpg'}}}


def _account(acc_id=10):
    return {'id': acc_id, 'name': 'Account Name', 'title': 'ignored',
            'description': '<p>Account <b>description</b>.</p>',
            'createdAt': '2020-01-01T00:00:00Z',
            '_embedded': {'prx:image': _image('accimg')}}


def _series(ser_id=20):
    return {'id': ser_id, 'title': 'Series Title',
            'description': '<p>Series description.</p>',
            'shortDescription': 'short',
            'releasedAt': '2021-01-01T00:00:00Z',
            'createdAt': '2020-06-01T00:00:00Z',
            'updatedAt': '2022-01-01T00:00:00Z',
            'duration': 3600, 'tags': ['news', 'talk'],
            '_embedded': {'prx:image': _image('serimg'),
                          'prx:account': _account()}}


def _story(story_id=30, pieces=1):
    audio_items = [
        {'id': 100 + i, 'label': f'Part {i + 1}', 'size': 1000000 + i,
         'duration': 1800, 'contentType': 'audio/mpeg', 'frequency': 44.1,
         'bitRate': 128, 'position': pieces - i,
         '_links': {'enclosure': {'href': f'https://cdn.example.com/prx/story{story_id}-{i}.mp3'}}}
        for i in range(pieces)]
    return {'id': story_id, 'title': f'Story {story_id}',
            'description': '<p>Story description.</p>',
            'createdAt': '2023-01-01T00:00:00Z',
            'duration': 1800, 'tags': ['story'],
            'episodeIdentifier': '7', 'seasonIdentifier': 2,
            '_embedded': {'prx:image': _image('storyimg'),
                          'prx:series': _series(),
                          'prx:account': _account(),
                          'prx:audio': {'_embedded': {'prx:items': audio_items}}}}


def _page(items, count, total):
    return {'count': count, 'total': total,
            '_embedded': {'prx:items': items}}


PRX_SERIES_STORIES_1 = _page([_story(31), _story(32)], 2, 3)
PRX_SERIES_STORIES_2 = _page([_story(33)], 1, 3)
PRX_ACCOUNT_SERIES = _page([_series(21)], 1, 1)
PRX_ACCOUNT_STORIES = _page([_story(34)], 1, 1)
PRX_SEARCH_STORIES = _page([_story(35), _story(36)], 2, 2)
PRX_SEARCH_SERIES = _page([_series(22), _series(23)], 2, 2)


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
    # ard
    if url.startswith('https://api.ardmediathek.de/page-gateway/pages/ard/item/'):
        if 'FSKID123' in url:
            return FakeResponse(_j(ARD_BETA_FSK), url)
        return FakeResponse(_j(ARD_BETA), url)
    if url.startswith('https://api.ardmediathek.de/page-gateway/widgets/ard/asset/'):
        return FakeResponse(_j(ARD_COLLECTION), url)
    if url.startswith('https://api.ardmediathek.de/page-gateway/compilations/ard/'):
        return FakeResponse(_j(ARD_SAMMLUNG), url)
    if url.startswith('https://api.ardaudiothek.de/graphql'):
        if 'show(id' in body:
            return FakeResponse(_j(ARD_AUDIOTHEK_PLAYLIST), url)
        return FakeResponse(_j(ARD_AUDIOTHEK), url)
    if url.startswith('https://cdn.example.com/ard/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    # ndr
    if url == 'https://www.ndr.de/panorama/archiv/2022/mein-beitrag,beitrag123.html':
        return FakeResponse(NDR_PAGE, url)
    if url == 'https://www.ndr.de/panorama/archiv/2022/sophora-beitrag,sophora123.html':
        return FakeResponse(NDR_SOPHORA_PAGE, url)
    if url == 'https://www.ndr.de/info/info-beitrag,info789.html':
        return FakeResponse(NDR_SOPHORA_FALLBACK_PAGE, url)
    if url == 'https://www.ndr.de/panorama/noembed,noembed123.html':
        return FakeResponse(NDR_NOEMBED_PAGE, url)
    if url == 'https://www.n-joy.de/radio/mein-beitrag,beitrag123.html':
        return FakeResponse(NJOY_PAGE, url)
    if url.startswith('http://www.ndr.de/') and url.endswith('-ppjson.json'):
        return FakeResponse(_j(NDR_PPJSON), url)
    if url.startswith('https://cdn.example.com/ndr/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/ndr/manifest.f4m'):
        return FakeResponse(F4M, url)
    # prx
    if url.startswith('https://cms.prx.org/api/v1/stories/search'):
        return FakeResponse(_j(PRX_SEARCH_STORIES), url)
    if url.startswith('https://cms.prx.org/api/v1/series/search'):
        return FakeResponse(_j(PRX_SEARCH_SERIES), url)
    if url.startswith('https://cms.prx.org/api/v1/stories/30'):
        return FakeResponse(_j(_story(30, pieces=1)), url)
    if url.startswith('https://cms.prx.org/api/v1/stories/40'):
        return FakeResponse(_j(_story(40, pieces=2)), url)
    if url.startswith('https://cms.prx.org/api/v1/series/20/stories'):
        if 'page=2' in url:
            return FakeResponse(_j(PRX_SERIES_STORIES_2), url)
        return FakeResponse(_j(PRX_SERIES_STORIES_1), url)
    if url.startswith('https://cms.prx.org/api/v1/series/20'):
        return FakeResponse(_j(_series(20)), url)
    if url.startswith('https://cms.prx.org/api/v1/accounts/10/series'):
        return FakeResponse(_j(PRX_ACCOUNT_SERIES), url)
    if url.startswith('https://cms.prx.org/api/v1/accounts/10/stories'):
        return FakeResponse(_j(PRX_ACCOUNT_STORIES), url)
    if url.startswith('https://cms.prx.org/api/v1/accounts/10'):
        return FakeResponse(_j(_account(10)), url)
    if fatal:
        raise ExtractorError('no fixture: ' + url)
    return False


InfoExtractor._request_webpage = fake_request


class _CookieJar:
    def get_cookie_header(self, url):
        return ''

    def get_cookies_for_url(self, url):
        return []


class FakeYDL:
    def __init__(self):
        self.params = {}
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
    if isinstance(obj, PagedList):
        return [materialize(x) for x in obj]
    if isinstance(obj, (types.GeneratorType, map, filter)) or hasattr(obj, '__next__'):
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
    from yt_dlp.extractor.ard import (
        ARDAudiothekIE, ARDAudiothekPlaylistIE, ARDBetaMediathekIE,
        ARDMediathekCollectionIE)
    from yt_dlp.extractor.ndr import (
        NDREmbedBaseIE, NDREmbedIE, NDRIE, NJoyEmbedIE, NJoyIE)
    from yt_dlp.extractor.prx import (
        PRXAccountIE, PRXSeriesIE, PRXSeriesSearchIE, PRXStoriesSearchIE,
        PRXStoryIE)
    return {
        'ard-beta': (ARDBetaMediathekIE, 'https://www.ardmediathek.de/video/doctor-who/doctor-who-s06-e07/one/BETAID123'),
        'ard-beta-fsk': (ARDBetaMediathekIE, 'https://www.ardmediathek.de/live/blocked/FSKID123'),
        'ard-collection-season': (ARDMediathekCollectionIE, 'https://www.ardmediathek.de/serie/quiz/staffel-1-originalversion/QUIZID123/1/OV'),
        'ard-collection-sammlung': (ARDMediathekCollectionIE, 'https://www.ardmediathek.de/sammlung/die-kirche/SAMMLUNG123'),
        'ard-audiothek': (ARDAudiothekIE, 'https://www.ardaudiothek.de/episode/urn:ard:episode:eabead1add170e93/'),
        'ard-audiothek-playlist': (ARDAudiothekPlaylistIE, 'https://www.ardaudiothek.de/sendung/mia-insomnia/urn:ard:show:c405aa26d9a4060a/'),
        'ndr': (NDRIE, 'https://www.ndr.de/panorama/archiv/2022/mein-beitrag,beitrag123.html'),
        'ndr-sophora': (NDRIE, 'https://www.ndr.de/panorama/archiv/2022/sophora-beitrag,sophora123.html'),
        'ndr-sophora-fallback': (NDRIE, 'https://www.ndr.de/info/info-beitrag,info789.html'),
        'ndr-noembed': (NDRIE, 'https://www.ndr.de/panorama/noembed,noembed123.html'),
        'njoy': (NJoyIE, 'https://www.n-joy.de/radio/mein-beitrag,beitrag123.html'),
        'ndr-embed-base': (NDREmbedBaseIE, 'ndr:beitrag123'),
        'ndr-embed': (NDREmbedIE, 'https://www.ndr.de/fernsehen/sendungen/beitrag123-player.html'),
        'njoy-embed': (NJoyEmbedIE, 'https://www.n-joy.de/radio/beitrag123-player_mein-beitrag.html'),
        'prx-story': (PRXStoryIE, 'https://beta.prx.org/stories/30'),
        'prx-story-multi': (PRXStoryIE, 'https://listen.prx.org/stories/40'),
        'prx-series': (PRXSeriesIE, 'https://beta.prx.org/series/20'),
        'prx-account': (PRXAccountIE, 'https://beta.prx.org/accounts/10'),
        'prx-stories-search': (PRXStoriesSearchIE, 'prxstoriesall:news query'),
        'prx-stories-search-one': (PRXStoriesSearchIE, 'prxstories:news query'),
        'prx-series-search': (PRXSeriesSearchIE, 'prxseriesall:talk'),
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
            info = ie._real_extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
