"""Oracle for the C++ group41 port: run Python yt-dlp's real
microsoftembed / nba / qqmusic extractors on the same fixtures the
C++ tests embed, and dump JSON.

Usage: python3 cpp/scripts/oracle_group41.py [case ...]

The upstream tree in this workspace is ~/workspace/ytdlp-cpp (the
yt_dlp package lives directly under it); there is no test/helper.py,
so a minimal FakeYDL stub is defined here. No real site is contacted:
InfoExtractor._request_webpage is replaced by the fixture router.
"""
import base64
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
  <StreamIndex Type="audio" Url="QualityLevels({bitrate})/Fragments(audio={start time})" Name="audio" Language="eng">
    <QualityLevel Index="0" Bitrate="128000" FourCC="AACL" SamplingRate="48000" Channels="2" CodecPrivateData="1190"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
  <StreamIndex Type="audio" Url="QualityLevels({bitrate})/Fragments(audio={start time})" Name="audio_fr" Language="fra">
    <QualityLevel Index="0" Bitrate="96000" FourCC="AACL" SamplingRate="48000" Channels="2" CodecPrivateData="1190"/>
    <c t="0" d="20000000"/>
    <c d="20000000" r="1"/>
  </StreamIndex>
</SmoothStreamingMedia>"""


def _j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- microsoftembed ----
MS_EMBED_META = {
    'streams': {
        'smooth_Streaming': {'url': 'https://cdn.example.com/ms/manifest.ism/Manifest'},
        'apple_HTTP_Live_Streaming': {'url': 'https://cdn.example.com/ms/master.m3u8'},
        'mPEG_DASH': {'url': 'https://cdn.example.com/ms/manifest.mpd'},
        'progressive_MP4': {'url': 'https://cdn.example.com/ms/prog.mp4',
                            'heightPixels': 720, 'widthPixels': 1280},
    },
    'captions': {
        'en': {'url': 'https://cdn.example.com/ms/en.vtt'},
        'es': {'url': 'https://cdn.example.com/ms/es.vtt'},
    },
    'snippet': {
        'title': 'Microsoft Embed Title',
        'activeStartDate': '2021-09-14T15:18:36Z',
        'minimumAge': '0',
        'thumbnails': [
            {'url': 'https://cdn.example.com/ms/thumb1.jpg', 'width': 640, 'height': 360},
            {'url': 'https://cdn.example.com/ms/thumb1.jpg', 'width': 640, 'height': 360},
            {'url': 'https://cdn.example.com/ms/thumb2.jpg', 'width': 0, 'height': 0},
        ],
    },
}

MEDIUS_PAGE = """<html><head>
<meta property="og:title" content="Medius Title">
<meta property="og:description" content="Medius description.">
<meta property="og:image" content="https://cdn.example.com/medius/thumb.jpg">
</head><body><script>
var StreamUrl = "https://cdn.example.com/medius/video.ism/manifest";
const captionsConfiguration = {"languageList": [
  {"src": "https://cdn.example.com/medius/en.vtt", "srclang": "en", "kind": "captions"},
  {"src": "https://cdn.example.com/medius/ja.vtt", "srclang": "ja", "kind": "subtitles"},
  {"src": "not a url", "srclang": "xx", "kind": "captions"}
]};
</script></body></html>"""

MEDIUS_FALLBACK_PAGE = """<html><head>
<meta property="og:title" content="Medius Fallback">
<meta property="og:description" content="Fallback description.">
<meta property="og:image" content="https://cdn.example.com/medius/fallback.jpg">
</head><body><script>
var StreamUrl = "https://cdn.example.com/medius/video.ism/manifest";
var file = {x: 'https://cdn.example.com/medius/subs_en.vtt?token=abc'};
var file = {y: 'https://cdn.example.com/medius/subs_ja.vtt?token=def'};
</script></body></html>"""

LEARN_PLAYLIST_PAGE = """<html><head>
<meta property="og:title" content="Bash for Beginners">
<meta property="og:description" content="Learn bash.">
</head><body></body></html>"""

LEARN_EVENTS_PAGE = """<html><head>
<meta property="og:title" content="Microsoft Build 2022 - Events">
<meta property="og:description" content="Build events.">
</head><body></body></html>"""

LEARN_EPISODES_PAGE1 = {'count': 3, 'results': [
    {'url': '/shows/bash-for-beginners/ep1'}, {'url': '/shows/bash-for-beginners/ep2'}]}
LEARN_EPISODES_PAGE2 = {'count': 3, 'results': [
    {'url': '/shows/bash-for-beginners/ep3'}]}
LEARN_SESSIONS_PAGE = {'count': 2, 'results': [
    {'url': '/events/build-2022/ts01'}, {'url': '/events/build-2022/ts02'}]}

LEARN_EPISODE_PAGE = """<html><head>
<meta name="entryId" content="d44e1a03-a0e5-45c2-9496-5c9fa08dc94c">
<meta property="og:title" content="Episode Title">
<meta property="og:description" content="Episode description.">
</head><body></body></html>"""

LEARN_EPISODE_INFO = {
    'createTime': '2023-02-14T12:25:47Z',
    'publicVideo': {
        'adaptiveVideoUrl': 'https://cdn.example.com/learn/video.ism/Manifest',
        'adaptiveVideoHLSUrl': 'https://cdn.example.com/learn/master.m3u8',
        'adaptiveVideoDashUrl': 'https://cdn.example.com/learn/manifest.mpd',
        'lowQualityVideoUrl': 'https://cdn.example.com/learn/low_640x360.mp4',
        'mediumQualityVideoUrl': 'https://cdn.example.com/learn/medium_1280x720.mp4',
        'highQualityVideoUrl': 'https://cdn.example.com/learn/high_1920x1080.mp4',
        'audioUrl': 'https://cdn.example.com/learn/audio.mp3',
        'captions': [
            {'language': 'en', 'url': 'https://cdn.example.com/learn/en.vtt'},
            {'language': 'ja', 'url': 'https://cdn.example.com/learn/ja.vtt'},
            {'language': 'xx', 'url': 'not a url'},
        ],
        'thumbnailOtherSizes': [
            'https://cdn.example.com/learn/thumb1.png',
            'https://cdn.example.com/learn/thumb2.png',
        ],
    },
}

LEARN_SESSION_PAGE = """<html><head>
<meta name="startDate" content="2022-05-24T15:30:00Z">
<meta name="externalVideoUrl" content="https://medius.microsoft.com/Embed/video-nc/9640d86c-f513-4889-959e-5dace86e7d2b">
<meta property="og:title" content="Session Title">
<meta property="og:description" content="Session description.">
</head><body></body></html>"""

BUILD_SESSIONS = [
    {'sessionId': 'b49feb31-afcd-4217-a538-d3ca1d171198', 'title': 'Build Keynote',
     'description': 'Keynote description.', 'startDateTime': '2024-05-21T16:00:00Z',
     'onDemand': 'https://medius.microsoft.com/Embed/video-nc/aee55fb5-fcf9-4b38-b764-a3527cb57554'},
    {'sessionId': '11111111-2222-3333-4444-555555555555', 'title': 'Other Session',
     'description': 'Other description.', 'startDateTime': '2024-05-22T16:00:00Z',
     'onDemand': 'https://medius.microsoft.com/Embed/video-nc/22222222-3333-4444-5555-666666666666'},
]

# ---- nba ----
NBA_SOLR_EMBED = {'response': {'docs': [{
    'pid': 659395, 'name': 'Mix clip title', 'description': 'Mix clip description.',
    'image': 'thumbs/mix.jpg', 'runtime': 95, 'releaseDate': '2017-04-15T00:00:00Z',
    'tags': ['jazz', 'clippers'], 'seoName': '2017/04/15/0021600001-abc',
}]}}
NBA_SOLR_WATCH = {'response': {'docs': [{
    'pid': 330865, 'name': 'Top dunks', 'description': 'Dunk description.',
    'image': 'https://cdn.example.com/nba/dunk.jpg', 'runtime': '228',
    'releaseDate': '2019-10-01T00:00:00Z', 'tags': ['dunk'],
    'seoName': 'top-100-dunks',
}]}}
NBA_PUBLISH = {'path': 'https://cdn.example.com/nba/mix_pc.m3u8'}
NBA_PUBLISH_NONE = {}

NBA_CVP_XML = """<?xml version="1.0" encoding="UTF-8"?>
<video id="cvp123">
  <headline>CVP Headline</headline>
  <contentId>content-1</contentId>
  <files>
    <file bitrate="2500">https://cdn.example.com/nba/video_1280x720_2500.mp4</file>
    <file bitrate="800">https://cdn.example.com/nba/video_640x360_800.mp4</file>
    <file bitrate="2500">https://cdn.example.com/nba/video_1280x720_2500.mp4</file>
    <file>https://cdn.example.com/nba/cvp-master.m3u8</file>
    <file>https://cdn.example.com/nba/poster.png</file>
    <file bitrate="en">https://cdn.example.com/nba/captions.srt</file>
    <file>/mp4:protected/secret.mp4</file>
    <file>/secure/secret.m3u8</file>
    <file bitrate="ios_audio">https://cdn.example.com/nba/audio.mp4</file>
    <file bitrate="ios_500">https://cdn.example.com/nba/ios.mp4</file>
  </files>
  <closedCaptions>
    <source format="webvtt"><track url="https://cdn.example.com/nba/en.vtt" lang="en"/></source>
    <source format="scc"><track url="https://cdn.example.com/nba/es.scc" label="es"/></source>
    <source format="smptett"><track url="https://cdn.example.com/nba/big" lang="fr"/></source>
  </closedCaptions>
  <images>
    <image cut="wide" width="1280" height="720">https://cdn.example.com/nba/wide.jpg</image>
    <image name="square">https://cdn.example.com/nba/square.jpg</image>
  </images>
  <poster>https://cdn.example.com/nba/poster.jpg</poster>
  <description>  CVP description.  </description>
  <length>1:35</length>
  <dateCreated uts="1492214400"/>
  <metas version="20170415"/>
  <showTitle>NBA Show</showTitle>
  <seasonNumber>2</seasonNumber>
  <episodeNumber>5</episodeNumber>
  <isLive>false</isLive>
</video>"""

NBA_COLLECTION = {'results': {'videos': [
    {'title': 'Video One', 'image': 'https://cdn.example.com/nba/one.jpg',
     'description': 'One description.', 'releaseDate': '2020-09-01T00:00:00Z',
     'program': {'id': 'prog1', 'title': 'Program One', 'seoName': 'video-one',
                 'description': 'Program one description.', 'runtimeHours': '0:02:30'}},
    {'title': 'Video Two', 'image': 'https://cdn.example.com/nba/two.jpg',
     'description': 'Two description.', 'releaseDate': '2020-09-02T00:00:00Z',
     'program': {'id': 'prog2', 'slug': 'video-two', 'runtimeHours': 90}},
    {'title': 'Skipped', 'program': {}},
]}}

NBA_TEAM_VIDEO = [{
    'nid': 45039, 'brand': 'bulls', 'title': 'AND WE BACK.',
    'description': 'Schedule release.', 'published': '2020-12-04T18:00:00Z',
    'videoCaptions': {'sidecars': {'en': 'https://cdn.example.com/nba/team-en.vtt',
                                   'es': 'https://cdn.example.com/nba/team-es.vtt'}},
    'mp4': 'https://cdn.example.com/nba/team.mp4',
    'videoSource': 'https://cdn.example.com/nba/team-source.mov',
    'm3u8': 'https://cdn.example.com/nba/team-master.m3u8',
    'contentXml': '/teams/bulls/2020/team.xml',
    'videoId': 'teams/bulls/2020/12/04/3478774/clip',
}]
NBA_CHANNEL_VIDEOS = [
    {'nid': 111, 'brand': 'blazers', 'headline': 'Channel One',
     'description': 'Channel one description.', 'published': '2021-01-01T00:00:00Z',
     'mp4': 'https://cdn.example.com/nba/chan1.mp4',
     'videoId': 'teams/blazers/2021/chan1'},
    {'nid': 222, 'brand': 'blazers', 'shortHeadline': 'Channel Two',
     'published': '2021-01-02T00:00:00Z', 'videoId': 'teams/blazers/2021/chan2'},
]
NBA_SERIES_VIDEOS = [
    {'nid': 333, 'brand': 'bucks', 'title': 'Series One',
     'published': '2021-02-01T00:00:00Z', 'videoId': 'teams/bucks/2021/series1'},
]

NBA_TEAM_PAGE = """<html><body><script>
var cfg = {videoID: "teams/bulls/2020/12/04/3478774/clip"};
</script></body></html>"""
NBA_CHANNEL_PAGE = """<html><body><script>
var cfg = {videoSubCategory: "summer_league"};
</script></body></html>"""

# ---- qqmusic ----
QQ_SONG_PAGE = """<html><body><script>
window.__INITIAL_DATA__ = {"detail": {
  "picurl": "https://cdn.example.com/qq/song.jpg",
  "info": {
    "intro": {"content": [{"value": "Intro line one."}, {"value": "Intro line two."}]},
    "genre": {"content": [{"value": "Pop"}, {"value": "Rock"}]}
  }
}};
</script></body></html>"""

QQ_SONG_INFO = {'info': {'data': {'track_info': {
    'title': 'Song Title', 'subtitle': 'Alt Title',
    'album': {'title': 'Album Title'}, 'time_public': '2011-12-30',
    'singer': [{'name': 'Singer A'}, {'name': 'Singer B'}],
    'interval': 281,
    'file': {'media_mid': 'MEDIA123', 'size_flac': 30000000, 'size_320mp3': 11000000,
             'size_128mp3': 4500000},
}}}}

QQ_LYRIC = '[00:01.00]Lyric line\n[00:05.00]Second line'
QQ_SONG_FORMATS = {
    'req_1': {'code': 0, 'data': {'midurlinfo': [
        {'songmid': '004Ti8rT003TaZ', 'filename': 'F000MEDIA123.flac',
         'purl': 'F000MEDIA123.flac?vkey=abc'},
        {'songmid': '004Ti8rT003TaZ', 'filename': 'M800MEDIA123.mp3',
         'purl': 'M800MEDIA123.mp3?vkey=def'},
        {'songmid': '004Ti8rT003TaZ', 'filename': 'M500MEDIA123.mp3', 'purl': ''},
        {'songmid': 'OTHER', 'filename': 'M800OTHER.mp3', 'purl': 'M800OTHER.mp3'},
        {'songmid': '004Ti8rT003TaZ', 'filename': 'X999MEDIA123.bin',
         'purl': 'X999MEDIA123.bin'},
    ]}},
    'req_2': {'code': 0, 'data': {'lyric': base64.b64encode(QQ_LYRIC.encode()).decode()}},
}
QQ_SONG_NOFORMATS = {
    'req_1': {'code': 0, 'data': {'midurlinfo': []}},
    'req_2': {'code': 0, 'data': {}},
}
QQ_SONG_CODE_ERROR = {
    'req_1': {'code': 104003, 'data': {}},
    'req_2': {'code': 0, 'data': {}},
}

QQ_SINGER_PAGE = """<html><body><script>
window.__INITIAL_DATA__ = {"singerDetail": {
  "basic_info": {"name": "Singer Name"},
  "ex_info": {"desc": "Singer description."},
  "pic": {"pic": "https://cdn.example.com/qq/singer.jpg"}
}};
</script></body></html>"""

QQ_SINGER_SONGS = {'req_1': {'data': {'songlist': [
    {'mid': 'songmid1', 'title': 'Singer Song One'},
    {'mid': 'songmid2', 'title': 'Singer Song Two'},
]}}}

QQ_ALBUM = {'data': {
    'name': 'Album Name', 'desc': '  Album description.  ',
    'list': [
        {'songmid': 'albummid1', 'songname': 'Album Song One'},
        {'songmid': 'albummid2', 'songname': 'Album Song Two'},
        {'songname': 'No Mid'},
    ],
}}
QQ_TOPLIST = {
    'topinfo': {'ListName': 'Top List', 'info': 'Toplist description.'},
    'update_time': '2024-01-01',
    'songlist': [
        {'data': {'songmid': 'topmid1', 'songname': 'Top Song One'}},
        {'data': {'songmid': 'topmid2', 'songname': 'Top Song Two'}},
    ],
}
QQ_PLAYLIST = {'cdlist': [{
    'dissname': 'Playlist Name', 'desc': '<p>Playlist <b>description</b>.</p>',
    'songlist': [
        {'songmid': 'listmid1', 'songname': 'List Song One'},
        {'songmid': 'listmid2', 'songname': 'List Song Two'},
    ],
}]}
QQ_PLAYLIST_ERROR = {'cdlist': [], 'code': 1, 'subcode': 2, 'msg': 'not found'}

QQ_MV = {
    'mvInfo': {'data': {'002Vsarh3SVU8K': {
        'name': 'MV Title', 'desc': 'MV description.',
        'cover_pic': 'https://cdn.example.com/qq/mv.jpg',
        'pubdate': 1688918400, 'duration': 313,
        'singers': [{'name': 'Singer A'}], 'playcnt': 123456,
        'play_forbid_reason': 0,
    }}},
    'mvUrl': {'data': {'002Vsarh3SVU8K': {'mp4': [
        {'freeflow_url': ['https://cdn.example.com/qq/mv-1080.mp4'],
         'fileSize': 50000000, 'newFileType': 1080},
        {'freeflow_url': ['https://cdn.example.com/qq/mv-720.mp4'],
         'fileSize': '20000000', 'newFileType': '720'},
        {'freeflow_url': [], 'fileSize': 1, 'newFileType': 'empty'},
    ]}}},
}
QQ_MV_GEO = {
    'mvInfo': {'data': {'GEOVID123': {'name': 'Geo MV', 'play_forbid_reason': 3}}},
    'mvUrl': {'data': {'GEOVID123': {'mp4': []}}},
}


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
    # microsoftembed
    if url.startswith('https://prod-video-cms-rt-microsoft-com.akamaized.net/vhs/api/videos/'):
        return FakeResponse(_j(MS_EMBED_META), url)
    if url.startswith('https://cdn.example.com/ms/manifest.ism/Manifest'):
        return FakeResponse(ISM, url)
    if url.startswith('https://cdn.example.com/ms/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/ms/manifest.mpd'):
        return FakeResponse(MPD, url)
    if url.startswith('https://medius.microsoft.com/Embed/video-nc/9640d86c'):
        return FakeResponse(MEDIUS_PAGE, url)
    if url.startswith('https://medius.microsoft.com/Embed/video-nc/aaaaaaaa'):
        return FakeResponse(MEDIUS_FALLBACK_PAGE, url)
    if url.startswith('https://cdn.example.com/medius/video.ism/manifest'):
        return FakeResponse(ISM, url)
    if url.startswith('https://learn.microsoft.com/en-us/shows/bash-for-beginners/what-is'):
        return FakeResponse(LEARN_EPISODE_PAGE, url)
    if url.startswith('https://learn.microsoft.com/api/video/public/v1/entries/'):
        return FakeResponse(_j(LEARN_EPISODE_INFO), url)
    if url.startswith('https://cdn.example.com/learn/video.ism/Manifest'):
        return FakeResponse(ISM, url)
    if url.startswith('https://cdn.example.com/learn/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/learn/manifest.mpd'):
        return FakeResponse(MPD, url)
    if url.startswith('https://learn.microsoft.com/api/contentbrowser/search/shows/'):
        if '%24skip=2' in url or '$skip=2' in url:
            return FakeResponse(_j(LEARN_EPISODES_PAGE2), url)
        return FakeResponse(_j(LEARN_EPISODES_PAGE1), url)
    if url.startswith('https://learn.microsoft.com/api/contentbrowser/search/events/'):
        return FakeResponse(_j(LEARN_SESSIONS_PAGE), url)
    if url.startswith('https://learn.microsoft.com/en-us/shows/bash-for-beginners'):
        return FakeResponse(LEARN_PLAYLIST_PAGE, url)
    if url.startswith('https://learn.microsoft.com/en-us/events/build-2022/ts01'):
        return FakeResponse(LEARN_SESSION_PAGE, url)
    if url.startswith('https://learn.microsoft.com/en-us/events/build-2022'):
        return FakeResponse(LEARN_EVENTS_PAGE, url)
    if url.startswith('https://api-v2.build.microsoft.com/api/session/all/en-US'):
        return FakeResponse(_j(BUILD_SESSIONS), url)
    # nba
    if url.startswith('https://neulionscnbav2-a.akamaihd.net/solr/nbad_program/usersearch'):
        if 'pid%3A659395' in url or 'pid:659395' in url:
            return FakeResponse(_j(NBA_SOLR_EMBED), url)
        return FakeResponse(_j(NBA_SOLR_WATCH), url)
    if url.startswith('https://watch.nba.com/service/publishpoint'):
        if 'id=659395' in url:
            return FakeResponse(_j(NBA_PUBLISH), url)
        return FakeResponse(_j(NBA_PUBLISH_NONE), url)
    if url.startswith('https://cdn.example.com/nba/mix.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('http://secure.nba.com/'):
        return FakeResponse(NBA_CVP_XML, url)
    if url.startswith('http://nbavod-f.akamaihd.net/nba/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://content-api-prod.nba.com/public/1/endeavor/video-list/collection/'):
        return FakeResponse(_j(NBA_COLLECTION), url)
    if url.startswith('https://api.nba.net/2/'):
        if 'channels=summer_league' in url:
            return FakeResponse(_j({'response': {'result': NBA_CHANNEL_VIDEOS}}), url)
        if 'channels=On' in url:
            return FakeResponse(_j({'response': {'result': NBA_SERIES_VIDEOS}}), url)
        return FakeResponse(_j({'response': {'result': NBA_TEAM_VIDEO}}), url)
    if url.startswith('https://cdn.example.com/nba/cvp-master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/nba/team-source.mov'):
        return FakeResponse('', url)
    if url.startswith('https://cdn.example.com/nba/team-master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://www.nba.com/bulls/video/'):
        return FakeResponse(NBA_TEAM_PAGE, url)
    if url.startswith('https://www.nba.com/blazers/video/channel/'):
        return FakeResponse(NBA_CHANNEL_PAGE, url)
    # qqmusic
    if url.startswith('https://u.y.qq.com/cgi-bin/musicu.fcg'):
        if 'get_song_detail_yqq' in body:
            return FakeResponse(_j(QQ_SONG_INFO), url)
        if 'CgiGetVkey' in body:
            if 'NOFORMAT' in body:
                return FakeResponse(_j(QQ_SONG_NOFORMATS), url)
            if 'CODEERR' in body:
                return FakeResponse(_j(QQ_SONG_CODE_ERROR), url)
            return FakeResponse(_j(QQ_SONG_FORMATS), url)
        if 'get_singer_detail_info' in body:
            return FakeResponse(_j(QQ_SINGER_SONGS), url)
        if 'get_video_info_batch' in body:
            if 'GEOVID123' in body:
                return FakeResponse(_j(QQ_MV_GEO), url)
            return FakeResponse(_j(QQ_MV), url)
    if url.startswith('https://y.qq.com/n/ryqq/songDetail/'):
        return FakeResponse(QQ_SONG_PAGE, url)
    if url.startswith('https://y.qq.com/n/ryqq/singer/'):
        return FakeResponse(QQ_SINGER_PAGE, url)
    if url.startswith('http://i.y.qq.com/v8/fcg-bin/fcg_v8_album_info_cp.fcg'):
        return FakeResponse(_j(QQ_ALBUM), url)
    if url.startswith('http://i.y.qq.com/v8/fcg-bin/fcg_v8_toplist_cp.fcg'):
        return FakeResponse(_j(QQ_TOPLIST), url)
    if url.startswith('http://i.y.qq.com/qzone-music/fcg-bin/fcg_ucc_getcdinfo_byids_cp.fcg'):
        if 'disstid=999' in url:
            return FakeResponse('callback(' + _j(QQ_PLAYLIST_ERROR) + ')', url)
        return FakeResponse('callback(' + _j(QQ_PLAYLIST) + ')', url)
    if fatal:
        raise ExtractorError('no fixture: ' + url)
    return False


InfoExtractor._request_webpage = fake_request


class _CookieJar:
    def get_cookie_header(self, url):
        return ''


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
    from yt_dlp.extractor.microsoftembed import (
        MicrosoftBuildIE, MicrosoftEmbedIE, MicrosoftLearnEpisodeIE,
        MicrosoftLearnPlaylistIE, MicrosoftLearnSessionIE, MicrosoftMediusIE)
    from yt_dlp.extractor.nba import (
        NBAChannelIE, NBAEmbedIE, NBAIE, NBAWatchCollectionIE, NBAWatchEmbedIE,
        NBAWatchIE)
    from yt_dlp.extractor.qqmusic import (
        QQMusicAlbumIE, QQMusicIE, QQMusicPlaylistIE, QQMusicSingerIE,
        QQMusicToplistIE, QQMusicVideoIE)
    return {
        'ms-embed': (MicrosoftEmbedIE, 'https://www.microsoft.com/en-us/videoplayer/embed/RWL07e'),
        'ms-medius': (MicrosoftMediusIE, 'https://medius.microsoft.com/Embed/video-nc/9640d86c-f513-4889-959e-5dace86e7d2b'),
        'ms-medius-fallback': (MicrosoftMediusIE, 'https://medius.microsoft.com/Embed/Video?id=aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee'),
        'ms-learn-playlist-shows': (MicrosoftLearnPlaylistIE, 'https://learn.microsoft.com/en-us/shows/bash-for-beginners'),
        'ms-learn-playlist-events': (MicrosoftLearnPlaylistIE, 'https://learn.microsoft.com/en-us/events/build-2022'),
        'ms-learn-episode': (MicrosoftLearnEpisodeIE, 'https://learn.microsoft.com/en-us/shows/bash-for-beginners/what-is-the-difference'),
        'ms-learn-session': (MicrosoftLearnSessionIE, 'https://learn.microsoft.com/en-us/events/build-2022/ts01-rapidly-code'),
        'ms-build-session': (MicrosoftBuildIE, 'https://build.microsoft.com/en-US/sessions/b49feb31-afcd-4217-a538-d3ca1d171198?source=sessions'),
        'ms-build-playlist': (MicrosoftBuildIE, 'https://build.microsoft.com/en-US/sessions'),
        'ms-build-missing': (MicrosoftBuildIE, 'https://build.microsoft.com/en-US/sessions/99999999-8888-7777-6666-555555555555'),
        'nba-watch-embed': (NBAWatchEmbedIE, 'http://watch.nba.com/embed?id=659395'),
        'nba-watch': (NBAWatchIE, 'https://watch.nba.com/video/top-100-dunks-from-the-2019-20-season'),
        'nba-watch-collection-param': (NBAWatchIE, 'https://watch.nba.com/video/top-100-dunks?collection=season-preview-2020'),
        'nba-watch-collection': (NBAWatchCollectionIE, 'https://watch.nba.com/list/collection/season-preview-2020'),
        'nba-embed-team': (NBAEmbedIE, 'https://secure.nba.com/assets/amp/include/video/iframe.html?contentId=teams/bulls/2020/12/04/3478774/clip&team=bulls'),
        'nba-embed-noteam': (NBAEmbedIE, 'https://secure.nba.com/assets/amp/include/video/iframe.html?contentId=2016/10/29/0021600027boschaplay7&team='),
        'nba-team': (NBAIE, 'https://www.nba.com/bulls/video/teams/bulls/2020/12/04/3478774/clip'),
        'nba-team-play': (NBAIE, 'https://www.nba.com/bucks/play#/video/teams%2Fbucks%2F2020%2F12%2F17%2F64860%2Fclip-64860'),
        'nba-channel': (NBAChannelIE, 'https://www.nba.com/blazers/video/channel/summer_league'),
        'nba-channel-series': (NBAChannelIE, 'https://www.nba.com/bucks/play#/series/On%20This%20Date'),
        'qq-song': (QQMusicIE, 'https://y.qq.com/n/ryqq/songDetail/004Ti8rT003TaZ'),
        'qq-song-noformats': (QQMusicIE, 'https://y.qq.com/n/ryqq/songDetail/NOFORMAT123'),
        'qq-song-code-error': (QQMusicIE, 'https://y.qq.com/n/ryqq/songDetail/CODEERR123'),
        'qq-singer': (QQMusicSingerIE, 'https://y.qq.com/n/ryqq/singer/001BLpXF2DyJe2'),
        'qq-album': (QQMusicAlbumIE, 'https://y.qq.com/n/ryqq/albumDetail/000gXCTb2AhRR1'),
        'qq-toplist': (QQMusicToplistIE, 'https://y.qq.com/n/ryqq/toplist/123'),
        'qq-playlist': (QQMusicPlaylistIE, 'https://y.qq.com/n/ryqq/playlist/1374105607'),
        'qq-playlist-error': (QQMusicPlaylistIE, 'https://y.qq.com/n/ryqq/playlist/999'),
        'qq-mv': (QQMusicVideoIE, 'https://y.qq.com/n/ryqq/mv/002Vsarh3SVU8K'),
        'qq-mv-geo': (QQMusicVideoIE, 'https://y.qq.com/n/ryqq/mv/GEOVID123'),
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
            # _real_extract directly: extract() needs a full YoutubeDL
            # for post-processing; the ported unit is _real_extract.
            info = ie._real_extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
