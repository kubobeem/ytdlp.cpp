"""Oracle for the C++ group49 port: run Python yt-dlp's real
tunein / viu / arte / bandcamp extractors on the same fixtures the
C++ tests embed, and dump JSON.

Usage: PYTHONPATH=~/workspace/ytdlp-cpp python3 cpp/scripts/oracle_group49.py [case ...]

No real site is contacted: InfoExtractor._request_webpage is replaced
by the fixture router, netrc lookup is stubbed out, and class-level
token state is reset per case. Headers (incl. any hardcoded upstream
token) are never printed.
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

M3U8_SUBS = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="French MAL",LANGUAGE="fr",URI="subs_fr_MAL.vtt"
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="French VO",LANGUAGE="fr",URI="subs_fr_VO.vtt"
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="French plain",LANGUAGE="fr",URI="subs_fr_plain.vtt"
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2",SUBTITLES="subs"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",SUBTITLES="subs"
high.m3u8
"""


def _j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- tunein ----
TUNEIN_STREAMS_STATION = {'body': [
    {'url': 'https://cdn.example.com/tunein/station.mp3', 'media_type': 'mp3', 'bitrate': 128},
    {'url': '//cdn.example.com/tunein/station.aac', 'media_type': 'aac', 'bitrate': '64'},
    {'url': 'https://cdn.example.com/tunein/master.m3u8', 'media_type': 'hls', 'bitrate': 0},
    {'url': 'not a url', 'media_type': 'mp3', 'bitrate': 32},
    {'media_type': 'mp3', 'bitrate': 16},
]}
TUNEIN_STATION = {'Item': {
    'Title': 'Jazz <b>24</b>', 'Subtitle': 'World Class Jazz',
    'Actions': {'Follow': {'FollowerCount': '12345'},
                'Play': {'IsLive': True}},
    'Description': '<p>All jazz.</p>',
    'Properties': {'Location': {'DisplayName': 'Seattle-Tacoma, US'}},
    'Image': 'https://cdn.example.com/tunein/station.jpg',
}}
TUNEIN_PODCAST = {'Item': {'Title': 'Lex Fridman Podcast'}}
TUNEIN_CONTENTS = {'Items': [
    {'GuideId': 't111'}, {'GuideId': 't222'},
    {'GuideId': 333}, {'Other': 'x'}, {'GuideId': ''},
]}
TUNEIN_STREAMS_EPISODE = {'body': [
    {'url': 'https://cdn.example.com/tunein/episode.mp3', 'media_type': 'mp3', 'bitrate': 96},
]}
TUNEIN_EPISODE = {'Item': {
    'Title': 'Episode <i>Title</i>', 'Subtitle': 'Technology Podcasts &gt;',
    'Properties': {'ParentProgram': {'Hosts': 'Host One; Host Two ;'}},
    'Description': 'Episode description.',
    'Actions': {'Play': {'Duration': '8330',
                         'PublishTime': '2023-01-11T14:42:51Z'}},
    'Image': 'https://cdn.example.com/tunein/episode.jpg',
}}

# ---- viu ----
VIU_CLIP = {'response': {'status': 'success', 'item': [{
    'title': 'Citizen Khan - Ep 1', 'description': 'Viu description.',
    'moviealbumshowname': 'Citizen Khan', 'episodeno': '1', 'duration': '1500',
    'urlpathd': 'https://cdn.example.com/viu', 'urlpath': 'https://cdn.example.com/viu-alt',
    'tdirforwhole': 'dir1', 'jwhlsfile': 'master.m3u8',
    'href': 'https://cdn.example.com/viu/href.m3u8',
    'subtitle_en_vtt': 'https://cdn.example.com/viu/en.vtt',
    'subtitle_ja_srt': 'https://cdn.example.com/viu/ja.srt',
    'subtitle_bad': 'https://cdn.example.com/viu/bad',
}]}}
VIU_CLIP_HREF = {'response': {'status': 'success', 'item': [{
    'title': 'Href Episode', 'href': 'https://cdn.example.com/viu/href.m3u8',
}]}}
VIU_ERROR = {'response': {'status': 'fail', 'message': 'Something broke'}}
VIU_PLAYLIST = {'response': {'status': 'success', 'container': {
    'title': 'The Good Wife',
    'item': [{'id': 111}, {'id': '222'}, {'title': 'no id'}, {'id': 0}],
}}}

VIU_OTT_PRODUCT = {'data': {
    'current_product': {
        'series_id': 23807, 'ccs_product_id': 'ccs123',
        'synopsis': '  A New Beginning  ', 'description': 'OTT description.',
        'number': '3', 'time_duration': '3600',
        'cover_image_url': 'https://cdn.example.com/viu/cover.jpg',
        'subtitle': [
            {'name': 'en', 'url': 'https://cdn.example.com/viu/ott-en.srt',
             'second_subtitle_url': 'https://cdn.example.com/viu/ott-en-ost.srt'},
            {'url': 'https://cdn.example.com/viu/ott-und.srt'},
            {'name': 'ja'},
        ],
    },
    'series': {'name': 'OTT Series', 'description': 'Series description.',
               'product': [
                   {'product_id': 3422, 'number': '2', 'synopsis': ' Second '},
                   {'product_id': 3421, 'number': '1', 'synopsis': ' First '},
                   {'number': '3', 'synopsis': 'No id'},
               ]},
}}
VIU_OTT_GEO = {'data': {'current_product': None}}
VIU_OTT_TOKEN = {'token': 'fake-ott-token'}
VIU_OTT_PLAYBACK = {'status': {'code': 0, 'message': 'ok'}, 'data': {'stream': {
    'url': {'s720p': 'https://cdn.example.com/viu/720.mp4?tok=1',
            's360p': 'https://cdn.example.com/viu/360.mp4'},
    'size': {'s720p': 123456, 's360p': '65432'},
    'duration': '3599',
}}}
VIU_OTT_PLAYBACK_ERROR = {'status': {'code': 1001, 'message': 'VIP only'}, 'data': {}}
VIU_OTT_PLAYBACK_PREVIEW = {'status': {'code': 0, 'message': 'ok'}, 'data': {'stream': {
    'url': {'s480p': 'https://cdn.example.com/viu/480.mp4?duration=180&x=1'},
    'size': {}, 'duration': 180,
}}}

VIU_INDO_PAGE = """<html><head>
<script type="application/ld+json">{"@type": "WebPage", "name": "Ignore me"}</script>
<script type="application/ld+json">{"@type": "TVEpisode", "name": "LD Episode", "description": "LD description.", "image": {"url": "https://cdn.example.com/viu/indo.jpg"}, "dateCreated": "2021-01-01", "episodeNumber": 793, "actor": [{"name": "Actor One"}, {"name": "Actor Two"}]}</script>
</head><body><script>
window.__INITIAL_STATE__ = {"content": {"clipDetails": {"title": "Indo Title", "description": "Indo description.", "duration": 1476, "episode_no": "793", "internal_age_rating": "teens", "subtitle_en_vtt": "https://cdn.example.com/viu/indo-en.vtt", "subtitle_id_srt": "https://cdn.example.com/viu/indo-id.srt"}}};
</script></body></html>"""
VIU_INDO_IDENTITY = {'token': 'fake-indo-token'}
VIU_INDO_DRM = {'playUrl': 'https://cdn.example.com/viu/indo-master.m3u8'}

# ---- arte ----
ARTE_CONFIG = {'data': {'attributes': {
    'restriction': {'geoblocking': {'restrictedArea': False, 'code': 'SAT'}},
    'rights': {'begin': '2024-04-24T00:00:00Z'},
    'live': False,
    'streams': [
        {'protocol': 'HLS', 'url': 'https://cdn.example.com/arte/cc/master.m3u8',
         'versions': [{'shortLabel': 'cc', 'label': 'CC version',
                       'eStat': {'ml5': 'VF-STF'}}]},
        {'protocol': 'HLS', 'url': 'https://cdn.example.com/arte/main.m3u8',
         'versions': [{'shortLabel': 'VO', 'label': 'Original',
                       'eStat': {'ml5': 'VOE[ANG]'}}]},
        {'protocol': 'HTTPS', 'url': 'https://cdn.example.com/arte/prog.mp4',
         'versions': [{'shortLabel': 'VF', 'label': 'French',
                       'eStat': {'ml5': 'VF'}}]},
        {'protocol': 'RTMP', 'url': 'rtmp://cdn.example.com/arte/stream',
         'versions': [{'shortLabel': 'VA', 'eStat': {'ml5': 'VA'}}]},
        {'protocol': 'SMOOTH', 'url': 'https://cdn.example.com/arte/unknown',
         'versions': [{'shortLabel': 'VX', 'label': 'Unknown',
                       'eStat': {'ml5': 'VX'}}]},
    ],
    'metadata': {
        'providerId': '088501-000-A',
        'link': {'url': 'https://www.arte.tv/en/videos/088501-000-A/title/'},
        'title': 'Arte Title', 'subtitle': 'Arte Subtitle',
        'description': 'Arte description.',
        'duration': {'seconds': 3600}, 'language': 'en',
        'images': [{'url': 'https://cdn.example.com/arte/1.jpg', 'caption': 'cap1'},
                   {'url': 'not a url', 'caption': 'bad'},
                   {'url': 'https://cdn.example.com/arte/2.jpg'}],
    },
    'chapters': {'elements': [{'startTime': 0, 'title': 'Intro'},
                              {'startTime': 60, 'title': 'Main'}]},
}}}
ARTE_GEO = {'data': {'attributes': {
    'restriction': {'geoblocking': {'restrictedArea': True, 'code': 'DE_FR'}},
    'rights': {'begin': '2024-04-24T00:00:00Z'},
}}}
ARTE_NO_RIGHTS = {'data': {'attributes': {'restriction': {}, 'rights': None}}}
ARTE_PLAYLIST_SEASONS = {'programs': [{
    'title': 'Twin Peaks', 'shortDescription': 'Playlist description.',
    'children': [
        {'catalogType': 'SEASON', 'programId': 'RC-027513-S1'},
        {'catalogType': 'OTHER', 'programId': 'RC-999999'},
        {'catalogType': 'SEASON', 'programId': 'RC-027513-S2'},
    ],
    'videos': [],
}]}
ARTE_SEASON_1 = {'data': {'attributes': {'items': [
    {'providerId': '111111-000-A',
     'link': {'url': 'https://www.arte.tv/de/videos/111111-000-A/ep1/'},
     'title': 'Episode 1', 'subtitle': 'Sub 1',
     'duration': {'seconds': 2700}, 'ageRating': '12'},
    {'providerId': '', 'link': {'url': 'https://www.arte.tv/de/videos/222222-000-A/ep2/'},
     'title': 'Skipped'},
]}}}
ARTE_SEASON_2 = {'data': {'attributes': {'items': [
    {'providerId': '333333-000-A',
     'link': {'url': 'https://www.arte.tv/de/videos/333333-000-A/ep3/'},
     'title': 'Episode 3'},
]}}}
ARTE_PLAYLIST_SHOWS = {'programs': [{
    'title': 'Mini Series', 'shortDescription': 'Shows description.',
    'children': [],
    'videos': [
        {'kind': 'SHOW', 'url': 'https://www.arte.tv/fr/videos/444444-000-A/show1/'},
        {'kind': 'TRAILER', 'url': 'https://www.arte.tv/fr/videos/555555-000-A/trailer/'},
        {'kind': 'SHOW', 'url': 'not a url'},
        {'kind': 'SHOW', 'url': 'https://www.arte.tv/fr/videos/666666-000-A/show2/'},
    ],
}]}
ARTE_CATEGORY_PAGE = """<html><head>
<title>Politics and society | ARTE</title>
<meta property="og:description" content="Category description.">
</head><body>
<a href="https://www.arte.tv/en/videos/politics-and-society/">self</a>
<a class="x" href="https://www.arte.tv/en/videos/088501-000-A/title/">video</a>
<a href='https://www.arte.tv/en/videos/RC-016954/earn-a-living/'>playlist</a>
<a href="https://www.arte.tv/en/videos/politics-and-society/sub/">category</a>
<a href="https://www.arte.tv/en/videos/088501-000-A/title/">duplicate</a>
<a href="https://www.arte.tv/fr/videos/099999-000-A/other/">other lang</a>
</body></html>"""

# ---- bandcamp ----
BC_TRACK_TRALBUM = {
    'trackinfo': [{'file': {'mp3-128': 'https://cdn.example.com/bc/track.mp3',
                            'opus-160': '//cdn.example.com/bc/track.opus',
                            'flac-0': 'not a url'},
                   'title': 'Lanius (Battle)', 'track_id': 2650410135,
                   'track_num': 1, 'duration': 260.877}],
    'current': {'artist': 'Current Artist', 'publish_date': '03 Apr 2014 00:41:31 GMT'},
    'artist': 'Tralbum Artist', 'album_release_date': '03 Apr 2014 00:00:00 GMT',
    'album_publish_date': '01 Apr 2014 00:00:00 GMT',
}
BC_TRACK_EMBED = {'artist': 'Ben Prunty', 'album_title': 'FTL Soundtrack'}
BC_TRACK_PAGE = """<html><head>
<meta property="og:image" content="https://f4.bcbits.com/img/a123_5.jpg">
<meta name="duration" content="999">
</head><body>
<div data-tralbum='""" + _j(BC_TRACK_TRALBUM) + """'></div>
<div data-embed='""" + _j(BC_TRACK_EMBED) + """'></div>
<h3 class="albumTitle">from <a href="/album/ftl">FTL</a> by <span> <a href="/">Album Artist</a> </span></h3>
<a class="tag" href="/tag/soundtrack">soundtrack</a>
<a class="tag" href="/tag/chiptunes">chiptunes</a>
</body></html>"""

BC_FREE_TRALBUM = {
    'id': 424242,
    'trackinfo': [],
    'current': {},
    'freeDownloadPage': 'https://freeartist.bandcamp.com/download?id=424242',
}
BC_FREE_BLOB = {
    'digital_items': [{
        'title': 'Free Track', 'artist': 'Free Artist',
        'thumb_url': 'https://f4.bcbits.com/img/free.jpg',
        'downloads': {
            'flac': {'url': 'https://cdn.example.com/bc/download/flac?id=1',
                     'encoding_name': 'flac', 'description': 'FLAC lossless',
                     'size_mb': '10.5MB'},
            'mp3-320': {'url': 'https://cdn.example.com/bc/download/mp3?id=2',
                        'description': 'MP3 320', 'size_mb': '2MB'},
            'broken': {'description': 'no url'},
        },
    }],
    'download_formats': [
        {'name': 'flac', 'file_extension': '.flac'},
        {'name': 'mp3-320', 'file_extension': '.mp3'},
    ],
}
BC_FREE_PAGE = """<html><head><title>Free Track</title></head><body>
<div data-tralbum='""" + _j(BC_FREE_TRALBUM) + """'></div>
<div data-embed='{"x": 1}'></div>
</body></html>"""
BC_FREE_DOWNLOAD_PAGE = """<html><body>
<div data-blob='""" + _j(BC_FREE_BLOB) + """'></div>
</body></html>"""

BC_ALBUM_TRALBUM = {
    'trackinfo': [
        {'title_link': '/track/intro', 'track_id': 111, 'title': 'Intro', 'duration': 19.335},
        {'title_link': '/track/no-song', 'track_id': 222, 'title': 'No Song'},
        {'title_link': 'https://other.bandcamp.com/track/ext', 'id': 333,
         'title': 'External', 'duration': 10},
    ],
    'current': {'title': 'Jazz Format Mixtape vol.1', 'about': 'Album about.'},
}
BC_ALBUM_PAGE = """<html><body>
<div data-tralbum='""" + _j(BC_ALBUM_TRALBUM) + """'></div>
</body></html>"""
BC_ALBUM_EMPTY_PAGE = """<html><body>
<div data-tralbum='{"trackinfo": [], "current": {}}'></div>
</body></html>"""

BC_WEEKLY = {'tracklist': {
    'compiledTrack': {'streamUrl': 'https://cdn.example.com/bc/weekly.mp3?enc=mp3-128&x=1',
                      'duration': '5829.77'},
    'subtitle': 'Bandcamp Weekly', 'title': 'Magic Moments',
    'date': '04 Apr 2017 00:00:00 GMT', 'imageId': 9982549,
    'description': 'Weekly description.',
}}

BC_USER_PAGE = """<html><body>
<ul>
<li data-item-id="album-1"> <a href="/album/one">One</a></li>
<li data-item-id="album-2"> <a href="/album/two">Two</a></li>
<li data-item-id="merch-1"> <a href="/merch/shirt">Shirt</a></li>
<li data-item-id="album-1b"> <a href="/album/one">Duplicate</a></li>
</ul>
<div id="music-grid" data-client-items="[{&quot;page_url&quot;: &quot;/album/three&quot;}, {&quot;page_url&quot;: &quot;/album/one&quot;}]"></div>
</body></html>"""
BC_USER_GRID_PAGE = """<html><body>
<div class="trackTitle">/album/grid-one</div>
<div id="music-grid" data-client-items="[{&quot;page_url&quot;: &quot;/album/grid-two&quot;}]"></div>
</body></html>"""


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
    # tunein
    if url.startswith('https://opml.radiotime.com/Tune.ashx'):
        if 'id=s34682' in url:
            return FakeResponse(_j(TUNEIN_STREAMS_STATION), url)
        return FakeResponse(_j(TUNEIN_STREAMS_EPISODE), url)
    if url.startswith('https://api.tunein.com/profiles/s34682'):
        return FakeResponse(_j(TUNEIN_STATION), url)
    if url.startswith('https://api.tunein.com/profiles/p1153019/contents'):
        return FakeResponse(_j(TUNEIN_CONTENTS), url)
    if url.startswith('https://api.tunein.com/profiles/p1153019'):
        return FakeResponse(_j(TUNEIN_PODCAST), url)
    if url.startswith('https://api.tunein.com/profiles/t236404354'):
        return FakeResponse(_j(TUNEIN_EPISODE), url)
    if url.startswith('https://cdn.example.com/tunein/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('http://tun.in/ser7s'):
        return FakeResponse('', 'https://tunein.com:8443/radio/Jazz24-885-s34682/')
    if url.startswith('http://tun.in/loop'):
        return FakeResponse('', 'https://tun.in/other')
    # viu
    if url.startswith('https://www.viu.com/api/clip/load'):
        if 'id=111' in url:
            return FakeResponse(_j(VIU_CLIP), url)
        if 'id=222' in url:
            return FakeResponse(_j(VIU_CLIP_HREF), url)
        return FakeResponse(_j(VIU_ERROR), url)
    if url.startswith('https://www.viu.com/api/container/load'):
        return FakeResponse(_j(VIU_PLAYLIST), url)
    if url.startswith('https://cdn.example.com/viu/dir1/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/viu/href.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('http://www.viu.com/ott/sg/index.php'):
        if 'product_id=9999' in url:
            return FakeResponse(_j(VIU_OTT_GEO), url)
        if 'product_id=5555' in url or 'product_id=6666' in url:
            import copy
            prod = copy.deepcopy(VIU_OTT_PRODUCT)
            prod['data']['current_product']['ccs_product_id'] = (
                'ccs_preview' if 'product_id=5555' in url else 'ccs_login')
            prod['data']['current_product']['series_id'] = None
            return FakeResponse(_j(prod), url)
        return FakeResponse(_j(VIU_OTT_PRODUCT), url)
    if url.startswith('https://api-gateway-global.viu.com/api/auth/token'):
        return FakeResponse(_j(VIU_OTT_TOKEN), url)
    if url.startswith('https://api-gateway-global.viu.com/api/playback/distribute'):
        if 'ccs_product_id=ccs_preview' in url and 'duration=180' in url:
            return FakeResponse(_j(VIU_OTT_PLAYBACK_PREVIEW), url)
        if 'ccs_product_id=ccs123' in url:
            return FakeResponse(_j(VIU_OTT_PLAYBACK), url)
        return FakeResponse(_j(VIU_OTT_PLAYBACK_ERROR), url)
    if url.startswith('https://www.viu.com/ott/id/id/all/video-'):
        return FakeResponse(VIU_INDO_PAGE, url)
    if url.startswith('https://um.viuapi.io/user/identity'):
        return FakeResponse(_j(VIU_INDO_IDENTITY), url)
    if url.startswith('https://um.viuapi.io/drm/v1/content/'):
        return FakeResponse(_j(VIU_INDO_DRM), url)
    if url.startswith('https://cdn.example.com/viu/indo-master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    # arte
    if url.startswith('https://api.arte.tv/api/player/v2/config/en/088501-000-A'):
        return FakeResponse(_j(ARTE_CONFIG), url)
    if url.startswith('https://api.arte.tv/api/player/v2/config/de/111111-000-A'):
        return FakeResponse(_j(ARTE_GEO), url)
    if url.startswith('https://api.arte.tv/api/player/v2/config/fr/222222-000-A'):
        return FakeResponse(_j(ARTE_NO_RIGHTS), url)
    if url.startswith('https://cdn.example.com/arte/main.m3u8'):
        return FakeResponse(M3U8_SUBS, url)
    if url.startswith('https://cdn.example.com/arte/cc/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://api.arte.tv/api/opa/v3/programs/de/RC-027513'):
        return FakeResponse(_j(ARTE_PLAYLIST_SEASONS), url)
    if url.startswith('https://api.arte.tv/api/opa/v3/programs/fr/RC-014123'):
        return FakeResponse(_j(ARTE_PLAYLIST_SHOWS), url)
    if url.startswith('https://api.arte.tv/api/player/v2/playlist/de/RC-027513-S1'):
        return FakeResponse(_j(ARTE_SEASON_1), url)
    if url.startswith('https://api.arte.tv/api/player/v2/playlist/de/RC-027513-S2'):
        return FakeResponse(_j(ARTE_SEASON_2), url)
    if url.startswith('https://www.arte.tv/en/videos/politics-and-society/'):
        return FakeResponse(ARTE_CATEGORY_PAGE, url)
    # bandcamp
    if url.startswith('https://benprunty.bandcamp.com/track/lanius-battle'):
        return FakeResponse(BC_TRACK_PAGE, url)
    if url.startswith('https://freeartist.bandcamp.com/track/free-track'):
        return FakeResponse(BC_FREE_PAGE, url)
    if url.startswith('https://freeartist.bandcamp.com/download'):
        return FakeResponse(BC_FREE_DOWNLOAD_PAGE, url)
    if url.startswith('https://cdn.example.com/bc/statdownload/flac'):
        return FakeResponse('callback({"retry_url": "https://cdn.example.com/bc/flac-file.flac"})', url)
    if url.startswith('https://cdn.example.com/bc/statdownload/mp3'):
        return FakeResponse('{"retry_url": "//cdn.example.com/bc/mp3-file.mp3"}', url)
    if url.startswith('https://blazo.bandcamp.com/album/jazz-format-mixtape-vol-1'):
        return FakeResponse(BC_ALBUM_PAGE, url)
    if url.startswith('https://empty.bandcamp.com/album/nothing'):
        return FakeResponse(BC_ALBUM_EMPTY_PAGE, url)
    if url.startswith('https://bandcamp.com/api/player/2/player_data_web'):
        return FakeResponse(_j(BC_WEEKLY), url)
    if url.startswith('https://adrianvonziegler.bandcamp.com'):
        return FakeResponse(BC_USER_PAGE, url)
    if url.startswith('https://griduser.bandcamp.com'):
        return FakeResponse(BC_USER_GRID_PAGE, url)
    if fatal:
        raise ExtractorError('no fixture: ' + url)
    return False


InfoExtractor._request_webpage = fake_request
# Never read real credentials from netrc.
InfoExtractor._get_netrc_login_info = lambda self, machine=None: (None, None)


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
    from yt_dlp.extractor.arte import (
        ArteTVCategoryIE, ArteTVEmbedIE, ArteTVIE, ArteTVPlaylistIE)
    from yt_dlp.extractor.bandcamp import (
        BandcampAlbumIE, BandcampIE, BandcampUserIE, BandcampWeeklyIE)
    from yt_dlp.extractor.tunein import (
        TuneInEmbedIE, TuneInPodcastEpisodeIE, TuneInPodcastIE,
        TuneInShortenerIE, TuneInStationIE)
    from yt_dlp.extractor.viu import (
        ViuIE, ViuOTTIE, ViuOTTIndonesiaIE, ViuPlaylistIE)
    # (class, url, params)
    return {
        'tunein-station': (TuneInStationIE, 'https://tunein.com/radio/Jazz24-885-s34682/', {}),
        'tunein-podcast': (TuneInPodcastIE, 'https://tunein.com/podcasts/Technology-Podcasts/Artificial-Intelligence-p1153019/', {}),
        'tunein-episode': (TuneInPodcastEpisodeIE, 'https://tunein.com/podcasts/Technology-Podcasts/Artificial-Intelligence-p1153019/?topicId=236404354', {}),
        'tunein-embed-station': (TuneInEmbedIE, 'https://tunein.com/embed/player/s6404/', {}),
        'tunein-embed-topic': (TuneInEmbedIE, 'https://tunein.com/embed/player/t236404354/', {}),
        'tunein-embed-program': (TuneInEmbedIE, 'https://tunein.com/embed/player/p191660/', {}),
        'tunein-embed-unknown': (TuneInEmbedIE, 'https://tunein.com/embed/player/x123/', {}),
        'tunein-shortener': (TuneInShortenerIE, 'http://tun.in/ser7s', {}),
        'tunein-shortener-loop': (TuneInShortenerIE, 'http://tun.in/loop', {}),
        'viu': (ViuIE, 'https://www.viu.com/en/media/111', {}),
        'viu-href': (ViuIE, 'https://www.viu.com/en/media/222', {}),
        'viu-error': (ViuIE, 'https://www.viu.com/en/media/333', {}),
        'viu-playlist': (ViuPlaylistIE, 'https://www.viu.com/en/listing/playlist-22461380', {}),
        'viu-ott-playlist': (ViuOTTIE, 'http://www.viu.com/ott/sg/en-us/vod/3421/title', {}),
        'viu-ott': (ViuOTTIE, 'http://www.viu.com/ott/sg/en-us/vod/3421/title', {'noplaylist': True}),
        'viu-ott-geo': (ViuOTTIE, 'http://www.viu.com/ott/sg/en-us/vod/9999/title', {}),
        'viu-ott-preview': (ViuOTTIE, 'http://www.viu.com/ott/sg/en-us/vod/5555/title', {'noplaylist': True}),
        'viu-ott-login': (ViuOTTIE, 'http://www.viu.com/ott/sg/en-us/vod/6666/title', {'noplaylist': True}),
        'viu-ott-indonesia': (ViuOTTIndonesiaIE, 'https://www.viu.com/ott/id/id/all/video-drama-episode-1165863142', {}),
        'arte': (ArteTVIE, 'https://www.arte.tv/en/videos/088501-000-A/title/', {}),
        'arte-geo': (ArteTVIE, 'https://www.arte.tv/de/videos/111111-000-A/title/', {}),
        'arte-no-rights': (ArteTVIE, 'https://www.arte.tv/fr/videos/222222-000-A/title/', {}),
        'arte-embed': (ArteTVEmbedIE, 'https://www.arte.tv/player/v5/index.php?json_url=https%3A%2F%2Fapi.arte.tv%2Fapi%2Fplayer%2Fv2%2Fconfig%2Fde%2F100605-013-A&lang=de', {}),
        'arte-playlist-seasons': (ArteTVPlaylistIE, 'https://www.arte.tv/de/videos/RC-027513/twin-peaks/', {}),
        'arte-playlist-shows': (ArteTVPlaylistIE, 'https://www.arte.tv/fr/videos/RC-014123/show/', {}),
        'arte-category': (ArteTVCategoryIE, 'https://www.arte.tv/en/videos/politics-and-society/', {}),
        'bandcamp-track': (BandcampIE, 'https://benprunty.bandcamp.com/track/lanius-battle', {}),
        'bandcamp-free': (BandcampIE, 'https://freeartist.bandcamp.com/track/free-track', {}),
        'bandcamp-album': (BandcampAlbumIE, 'https://blazo.bandcamp.com/album/jazz-format-mixtape-vol-1', {}),
        'bandcamp-album-empty': (BandcampAlbumIE, 'https://empty.bandcamp.com/album/nothing', {}),
        'bandcamp-weekly': (BandcampWeeklyIE, 'https://bandcamp.com/radio?show=224', {}),
        'bandcamp-user': (BandcampUserIE, 'https://adrianvonziegler.bandcamp.com', {}),
        'bandcamp-user-grid': (BandcampUserIE, 'https://griduser.bandcamp.com/music', {}),
    }[key]


def reset_state():
    from yt_dlp.extractor.viu import ViuOTTIE, ViuOTTIndonesiaBaseIE
    ViuOTTIE._auth_codes = {}
    ViuOTTIE._user_token = None
    ViuOTTIndonesiaBaseIE._TOKEN = None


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
        reset_state()
        ie = cls(FakeYDL(params))
        # ViuOTTIndonesiaIE token fetch lives in _real_initialize.
        try:
            ie._real_initialize()
            info = ie._real_extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
