"""Oracle for the C++ group28 port : run Python yt-dlp's real
extractors on the same fixtures the C++ tests embed, and dump JSON.

Usage: python3 cpp/scripts/oracle_group28.py [case ...]
"""
import io
import json
import os
import sys

sys.path.insert(0, '/home/hatch/workspace/yt-dlp-cpp/yt-dlp-src')
sys.path.insert(0, '/home/hatch/workspace/yt-dlp-cpp/yt-dlp-src/test')
from test.helper import FakeYDL
from yt_dlp.extractor.common import InfoExtractor
from yt_dlp.utils import ExtractorError, PagedList

M3U8_MEDIA = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-TARGETDURATION:10
#EXT-X-MEDIA-SEQUENCE:0
#EXTINF:10.0,
seg1.ts
#EXTINF:10.0,
seg2.ts
"""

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


# ---- epidemicsound ----
EPIDEMIC_TRACK = {
    'id': 148700,
    'publicSlug': 'mj8GTTwsZd',
    'title': 'Noplace',
    'oldTitle': 'Noplace (old)',
    'length': 237,
    'added': '2023-09-11T10:00:00Z',
    'releaseDate': '2023-11-21T10:00:00Z',
    'genres': [{'tag': 'drum and bass'}, {'tag': 'energetic genre'}],
    'metadataTags': ['liquid drum n bass', 'energetic'],
    'isExplicit': True,
    'imageUrl': 'https://cdn.example.com/epidemic/cover.jpg?width=640&height=360',
    'coverArt': {
        'baseUrl': 'https://cdn.example.com/epidemic/art/',
        'sizes': ['300x300.jpg', '3000x3000.jpg', '300x300.jpg'],
    },
    'stems': {
        'full': {'s3TrackId': 111, 'stemType': 'full',
                 'lqMp3Url': 'https://cdn.example.com/epidemic/full.mp3'},
        'vocals': {'s3TrackId': '222',
                   'lqMp3Url': 'https://cdn.example.com/epidemic/vocals.mp3'},
        'muted': {'s3TrackId': 333, 'stemType': 'muted', 'lqMp3Url': None},
    },
}
EPIDEMIC_SFX = {
    'id': 208931,
    'publicSlug': '6b2NXLURPr',
    'title': 'Oven, Grill, Door Open 01',
    'length': 1.0,
    'added': '2024-06-03T10:00:00Z',
    'genres': [{'tag': 'appliance'}],
    'metadataTags': [],
    'isExplicit': False,
    'cover': 'https://cdn.example.com/epidemic/sfx-cover.jpg',
    'stems': {
        'full': {'s3TrackId': 444, 'stemType': 'full',
                 'lqMp3Url': 'https://cdn.example.com/epidemic/sfx.mp3'},
    },
}

# ---- medaltv ----
MEDAL_CLIP = {
    'contentTitle': "Mornu's clutch",
    'contentDescription': 'A clutch.',
    'created': 1651628243000,
    'videoLengthSeconds': 13,
    'views': 12345,
    'likes': 678,
    'comments': 9,
    'poster': {'displayName': 'Aciel', 'userId': '19335460'},
    'tags': ['headshot', 'valorant'],
    'thumbnailUrl': 'https://cdn.example.com/medal/thumb.jpg',
    'contentUrlHls': 'https://cdn.example.com/medal/master.m3u8',
    'contentUrl': 'https://cdn.example.com/medal/source.mp4',
}
MEDAL_PRIVATE = {
    'contentTitle': 'Private clip',
    'contentDescription': '',
    'created': 1605580939000,
    'videoLengthSeconds': 9,
    'views': 10,
    'likes': 1,
    'comments': 0,
    'poster': {'displayName': 'zahl', 'userId': '5156321'},
    'tags': [],
    'thumbnailUrl': 'https://cdn.example.com/medal/private.png',
    'contentUrl': 'https://cdn.example.com/video/privacy-protected-guest/clip.mp4',
}

# ---- skeb ----
SKEB_WORK = {
    'nsfw': True,
    'source_body': '<p>Hello <b>world</b></p>',
    'body': 'fallback body',
    'genre': 'video',
    'tag_list': ['tag1', 'tag2'],
    'creator': {'name': 'Creator Name'},
    'previews': [
        {'id': 466853, 'url': 'https://cdn.example.com/skeb/movie.mp4',
         'poster_url': 'https://cdn.example.com/skeb/poster.jpg',
         'vtt_url': 'https://cdn.example.com/skeb/subs.vtt',
         'information': {'extension': 'mp4', 'duration': 313, 'frame_rate': 30,
                         'height': 720, 'width': 1280}},
        {'id': 466854, 'url': 'https://cdn.example.com/skeb/image.png',
         'poster_url': 'https://cdn.example.com/skeb/poster2.jpg',
         'information': {'extension': 'png', 'duration': 0}},
        {'id': 466855, 'url': 'https://cdn.example.com/skeb/voice.mp3',
         'poster_url': 'https://cdn.example.com/skeb/poster3.jpg',
         'information': {'extension': 'mp3', 'duration': 98}},
        {'id': 466856, 'url': None,
         'information': {'extension': 'mp4', 'duration': 5}},
    ],
}
SKEB_WORK2 = {
    'nsfw': False,
    'body': 'Plain body text',
    'creator': {'name': 'Musician'},
    'previews': [
        {'id': 5566495, 'url': 'https://cdn.example.com/skeb/song.wav',
         'poster_url': 'https://cdn.example.com/skeb/song.jpg',
         'information': {'extension': 'wav', 'duration': 336}},
    ],
}

# ---- eporner ----
EPORNER_PAGE = (
    '<html><head><title>Ignored Title - EPORNER</title>'
    '<meta property="og:title" content="OG Video Title">'
    '<meta name="duration" content="00:30:38">'
    '<script type="application/ld+json">{"@context": "https://schema.org", '
    '"@type": "VideoObject", "name": "JSON-LD Title", '
    '"description": "JSON-LD description.", '
    '"thumbnailUrl": "https://cdn.example.com/eporner/thumb.jpg", '
    '"uploadDate": "2009-01-21T10:00:00Z", "duration": "PT1838S"}</script>'
    '</head><body>'
    '<script>var cfg = {hash: "0123456789abcdeffedcba9876543210"};</script>'
    '<a class="download-av1" href="#">AV1</a>'
    '<span id="cinemaviews1">1,234,567</span>'
    '</body></html>')
EPORNER_VIDEO = {
    'available': True,
    'sources': {
        'mp4': {
            '720p60fps': {'src': 'https://cdn.example.com/eporner/720.mp4'},
            '360p': {'src': 'https://cdn.example.com/eporner/360.mp4'},
            'bad': {'src': 'ftp://cdn.example.com/eporner/bad.mp4'},
            'broken': 'not-a-dict',
        },
        'hls': {
            'auto': {'src': 'https://cdn.example.com/eporner/master.m3u8'},
        },
        'other': 'not-a-dict',
    },
}
EPORNER_PAGE2 = (
    '<html><head><title>Embed Title - EPORNER</title></head><body>'
    "<script>hash = 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa';</script>"
    '</body></html>')
EPORNER_VIDEO2 = {
    'available': True,
    'sources': {'mp4': {'480p': {'src': 'https://cdn.example.com/eporner/embed.mp4'}}},
}
EPORNER_UNAVAILABLE = {'available': False, 'message': 'This video is unavailable.'}

# ---- rudovideo ----
RUDO_VOD_PAGE = (
    '<html><head><meta property="og:title" content="OG Rudo Title">'
    '<meta property="og:image" content="https://cdn.example.com/rudo/og.jpg"></head><body>'
    '<script>var streamURL = "https://cdn.example.com/rudo/master.m3u8?old=1";'
    'var titleVideo = "Rudo VOD Title";'
    'var videoAuthor = "La Tercera";'
    'var posterIMG = "https://cdn.example.com/rudo/poster.jpg";</script>'
    '<script>var _$_abc123 = ["https://cdn.example.com/rudo/token", "extra"];</script>'
    '</body></html>')
RUDO_TOKEN = {'data': {'authToken': 'tok123'}}
RUDO_LIVE_PAGE = (
    '<html><head><meta property="og:title" content="Live OG Title">'
    '<meta property="og:image" content="https://cdn.example.com/rudo/live.jpg"></head><body>'
    '<script>var streamURL = "https://cdn.example.com/rudo/live-master.m3u8";</script>'
    '</body></html>')
RUDO_PODCAST_PAGE = (
    '<html><head></head><body>'
    '<source src="https://cdn.example.com/rudo/episode.mp3" type="audio/mpeg">'
    '<script>var titleVideo = "Podcast Title";'
    'var videoAuthor = "Podcast Author";'
    'var posterIMG = "https://cdn.example.com/rudo/podcast.jpg";</script>'
    '</body></html>')
RUDO_YOUTUBE_PAGE = (
    '<html><body><script>var player = {file: "https://www.youtube.com/watch?v=abc123xyz"};'
    '</script></body></html>')
RUDO_GEO_PAGE = '<html><body>Streaming is not available in your area</body></html>'

# ---- kukululive ----
def _kukulu_page(title, desc, thumb, timeshift):
    return (
        '<html><head>'
        '<meta name="Description" content="' + desc + '">'
        '<meta property="og:image" content="' + thumb + '">'
        '</head><body>'
        '<SPAN id="livetitle">' + title + '</SPAN>'
        '<script>var timeshift = ' + timeshift + ';</script>'
        '</body></html>')


KUKULU_LIVE_PAGE = _kukulu_page(
    'Kukulu Live Title', 'Kukulu live description.',
    'https://cdn.example.com/kukulu/live-thumb.jpg', 'false')
KUKULU_VOD_PAGE = _kukulu_page(
    'Kukulu VOD Title', 'Kukulu VOD description.',
    'https://cdn.example.com/kukulu/vod-thumb.jpg', 'true')
KUKULU_SINGLE_PAGE = _kukulu_page(
    'Kukulu Single Title', 'Kukulu single description.',
    'https://cdn.example.com/kukulu/single-thumb.jpg', 'true')
KUKULU_EXPIRED_PAGE = (
    '<html><body><div>タイムシフトが見つかりませんでした。</div></body></html>')
# parse_qs payloads for live.player.fplayer.php
KUKULU_Q_HIGH_HEVC = (
    'vcodec=HEVC&now_quality=high'
    '&hlsaddr=https%3A%2F%2Fcdn.example.com%2Fkukulu%2Fhigh.m3u8'
    '&hlsaddr_audioonly=https%3A%2F%2Fcdn.example.com%2Fkukulu%2Fhigh-audio.m3u8')
KUKULU_Q_HIGH_H264 = (
    'vcodec=h264&now_quality=h264'
    '&hlsaddr=https%3A%2F%2Fcdn.example.com%2Fkukulu%2Fh264.m3u8')
KUKULU_Q_LOW = (
    'vcodec=h264&now_quality=low'
    '&hlsaddr=https%3A%2F%2Fcdn.example.com%2Fkukulu%2Flow.m3u8'
    '&hlsaddr_audioonly=https%3A%2F%2Fcdn.example.com%2Fkukulu%2Flow-audio.m3u8')
KUKULU_PLAYER_MULTI = (
    "<html><body><script>var fplayer_source = ["
    "{file: '/vod/part1.m3u8', time_start: 1702689148}, "
    "{time_start: 1702690000}, "
    "{file: 'https://cdn.example.com/kukulu/part2.m3u8', time_start: 1702692748}"
    "];</script></body></html>")
KUKULU_PLAYER_SINGLE = (
    "<html><body><script>var fplayer_source = ["
    "{file: '/vod/only.m3u8', time_start: 1704603118}"
    "];</script></body></html>")

# ---- lego ----
LEGO_F4M = """<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <baseURL>https://cdn.example.com/lego/</baseURL>
  <mimeType>video/mp4</mimeType>
  <media bitrate="800" width="640" height="360" url="low.mp4"/>
  <media bitrate="2500" width="1280" height="720" url="high.mp4"/>
</manifest>"""
LEGO_ITEM_NL = {
    'Video': {
        'Id': 'aa24f27c-7d52-42bc-8610-2ebdc0f24cba_nl-NL',
        'Title': 'De kleine puppy',
        'Description': 'Lego description.',
        'GeneratedCoverImage': 'https://cdn.example.com/lego/cover.jpg',
        'GeneratedThumbnail': 'https://cdn.example.com/lego/thumb.jpg',
        'Length': 123,
        'AgeFrom': 1,
        'SeasonTitle': 'Season Title',
        'Season': 2,
        'Episode': 3,
        'SubFileId': '11111111-2222-3333-4444-555555555555',
        'NetstoragePath': 'path/to',
        'InvariantId': 'inv123',
        'VideoFileId': 'file456',
        'VideoVersion': 'v2',
    },
    'VideoFormats': [
        {'Format': 'M3U8', 'Url': 'https://cdn.example.com/lego/master.m3u8'},
        {'Format': 'F4M', 'Url': 'https://cdn.example.com/lego/manifest.f4m'},
        {'Format': 'MP4', 'Quality': 'Highest',
         'Url': 'https://cdn.example.com/lego/highest.mp4'},
        {'Format': 'MP4', 'Quality': 'Low',
         'Url': 'https://cdn.example.com/lego/low.mp4'},
        {'Format': 'MP4', 'Quality': 'Lowest'},
    ],
}
LEGO_ITEM_EN = {
    'Video': {
        'Id': '55492d82-3b1b-4d5e-9857-87fa8c2973b1_en-US',
        'Title': 'Blocumentary Kawaguchi',
        'Description': 'Blocumentary description.',
        'GeneratedCoverImage': None,
        'GeneratedThumbnail': 'https://cdn.example.com/lego/en-thumb.jpg',
        'Length': '90',
        'AgeFrom': 5,
        'SeasonTitle': None,
        'Season': 0,
        'Episode': None,
        'SubFileId': '00000000-0000-0000-0000-000000000000',
    },
    'VideoFormats': [
        {'Format': 'MP4', 'Quality': 'Medium',
         'Url': 'https://cdn.example.com/lego/medium.mp4'},
        {'Format': 'MP4', 'Quality': 'Ultra',
         'Url': 'https://cdn.example.com/lego/ultra.mp4'},
    ],
}

# ---- ninenow ----
def _ninenow_page(payload):
    flight = 'a:' + _j({'payload': payload}) + '\n'
    return ('<html><body><script>self.__next_f.push('
            + _j([1, flight]) + ')</script></body></html>')


NINENOW_CLIP_PAGE = _ninenow_page({
    'clip': {
        'name': 'Clip Title',
        'description': 'Clip description.',
        'tags': [{'name': 'flights'}, {'name': 'Karl'}],
        'availability': '2025-03-20T10:00:03Z',
        'image': {'sizes': {
            '1920': 'https://cdn.example.com/9now/1920x0/clip.jpg',
            '640': 'https://cdn.example.com/9now/640x0/clip.jpg',
        }},
        'video': {
            'id': 6370295582112,
            'brightcoveId': '6370295582112',
            'duration': 197376,
            'drm': False,
        },
    },
    'tvSeries': {'name': 'TODAY'},
    'season': {'seasonNumber': 2025},
})
NINENOW_EPISODE_PAGE = _ninenow_page({
    'episode': {
        'name': 'Episode 3',
        'description': 'Episode description.',
        'tags': [{'name': 'episode'}],
        'availability': '2021-04-21T10:00:00Z',
        'image': {'sizes': {
            '1920': 'https://cdn.example.com/9now/1920x0/ep.jpg',
        }},
        'video': {
            'referenceId': 'ep-ref-123',
            'duration': 3574085,
        },
        'episodeNumber': 3,
        'airDate': '2021-04-21T10:00:00Z',
    },
    'tvSeries': {'name': 'Lego Masters'},
    'season': {'seasonNumber': 3},
})
NINENOW_DRM_PAGE = _ninenow_page({
    'episode': {
        'name': 'DRM Episode',
        'video': {'brightcoveId': '6308830406112', 'drm': True},
    },
})
NINENOW_NOID_PAGE = _ninenow_page({
    'clip': {
        'name': 'No ID Clip',
        'video': {'duration': 1000},
    },
})

# ---- ninegag ----
NINEGAG_POST = {'data': {'post': {
    'type': 'Animated',
    'title': 'Capybara &amp; Friends',
    'creationTs': 1573237208,
    'upVoteCount': 1234,
    'downVoteCount': 56,
    'commentsCount': 78,
    'nsfw': 1,
    'postSection': {'name': 'Awesome'},
    'tags': [{'key': 'capybara'}, {'key': 'cute'}, {}],
    'creator': {
        'fullName': 'Peter Klaus',
        'username': 'peterklaus12',
        'profileUrl': 'https://9gag.com/u/peterklaus12',
    },
    'images': {
        'image460': {
            'url': 'https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460s.jpg',
            'webpUrl': 'https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460s.webp',
            'width': 460, 'height': 258,
        },
        'image460sv': {
            'url': 'https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460sv.webm',
            'vp9Url': 'https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460svvp9.webm',
            'h265Url': 'https://img-9gag-fun.9cache.com/photo/ae5Ag7B_460svh265.mp4',
            'width': 460, 'height': 258, 'duration': 44, 'hasAudio': 0,
        },
        'image700': {
            'url': 'https://img-9gag-fun.9cache.com/photo/ae5Ag7B_700b.jpg',
            'width': 700, 'height': 394,
        },
    },
}}}
NINEGAG_POST_PLAIN = {'data': {'post': {
    'type': 'Animated',
    'title': 'Plain Post',
    'creationTs': 1659803411,
    'nsfw': 0,
    'images': {
        'image460sv': {
            'url': 'https://img-9gag-fun.9cache.com/photo/ajgp66G_460sv.mp4',
            'width': 460, 'height': 460, 'duration': 26, 'hasAudio': 1,
        },
    },
}}}
NINEGAG_POST_PHOTO = {'data': {'post': {
    'type': 'Photo',
    'title': 'Photo Post',
    'images': {},
}}}

# ---- chaturbate ----
CB_API_OK = '{"url": "https://cdn.example.com/cb/api/master.m3u8", "room_status": "public"}'
CB_API_OFFLINE = '{"room_status": "offline"}'
CB_API_UNKNOWN = '{"room_status": "weird"}'
CB_API_PUBLIC = '{"room_status": "public"}'
CB_PAGE_CAROL = (
    '<html><head><meta name="rating" content="RTA-5042-1996-1400-1577-RTA"></head><body>'
    "<script>initialRoomDossier = '{\"hls_source\": \"https://cdn.example.com/cb/room_fast.m3u8\"}'</script>"
    '</body></html>')
CB_PAGE_DAVE = (
    '<html><body><span class="desc_span">Room is currently offline</span></body></html>')

# ---- servus ----
def _flight_page(data):
    return ('<html><head><meta property="og:image" '
            'content="https://cdn.example.com/servus/og.jpg"></head><body>'
            '<script>self.__next_f.push(' + _j([1, 'a:' + _j(data) + '\n']) +
            ')</script></body></html>')

SERVUS_PAGE = _flight_page({'featuredCollectionCards': [{
    'id': 'AA-TEST123',
    'title': 'Next Title',
    'duration': 2823000,
    'long_description': '<p>Next <b>desc</b></p>',
    'product': {'title': 'Product Title', 'long_description': 'Product desc',
                'duration': 2824000},
}, {
    'id': 'AA-OTHER999', 'title': 'Other Title',
}]})
SERVUS_PAGE_PLAIN = (
    '<html><head><meta property="og:image" '
    'content="https://cdn.example.com/servus/og.jpg"></head><body></body></html>')
SERVUS_VIDEO_HLS = {
    'videoUrl': 'https://cdn.example.com/servus/master.m3u8',
    'title': 'Servus Title', 'description': 'Servus desc',
    'poster': 'https://cdn.example.com/servus/poster.jpg',
    'duration': 2823.5, 'currentSunrise': '2022-06-20T10:05:33Z',
    'label': 'Bergwelten', 'season': 'Season 11',
    'chapter': 'Episode 8 - Klettersteige',
}
SERVUS_VIDEO_MPD = {
    'videoUrl': 'https://cdn.example.com/servus/manifest.mpd',
    'title': 'Servus MPD Title', 'description': 'MPD desc',
    'duration': 60, 'currentSunrise': '2022-06-21T10:00:00Z',
    'label': 'Series X',
}
SERVUS_VIDEO_FSK = {
    'playabilityErrors': ['FSK_BLOCKED'],
    'playabilityErrorDetails': {'FSK_BLOCKED': {
        'minEveningHour': 22, 'maxMorningHour': 6, 'minAge': 18}},
}
SERVUS_VIDEO_SOON = {
    'playabilityErrors': ['NOT_YET_AVAILABLE'],
    'playabilityErrorDetails': {'NOT_YET_AVAILABLE': {
        'availableFrom': '2026-01-01T00:00:00Z'}},
    'currentSunrise': '2026-01-02T00:00:00Z',
}

# ---- jtbc ----
JTBC_PAGE = '<html><body><div data-vod="VO10721192"></div></body></html>'
JTBC_PLAYBACK = {
    'playTime': '01:02:50',
    'tracks': [
        {'label': 'ko', 'file': 'https://cdn.example.com/jtbc/ko.vtt'},
        {'label': 'ko', 'file': 'https://cdn.example.com/jtbc/ko2.vtt'},
        {'file': 'https://cdn.example.com/jtbc/und.vtt'},
        {'label': 'en'},
    ],
    'sources': {'HLS': [
        {'file': 'https://cdn.example.com/jtbc/playlist_pd123.m3u8'},
        {'file': 'not a url'},
    ]},
}
JTBC_PLAYBACK_CLIP = {
    'playTime': '00:46',
    'tracks': [],
    'sources': {'HLS': [{'file': 'https://cdn.example.com/jtbc/clip/playlist.m3u8'}]},
}
JTBC_METADATA = {'vodDetail': {
    'vodTitleView': 'JTBC Title', 'programTitle': 'JTBC Series',
    'watchAge': 15, 'broadcastDate': '2023.10.08',
    'episodeContents': 'JTBC description',
    'imgFileUrl': 'https://cdn.example.com/jtbc/thumb.jpg',
}}
JTBC_PROGRAM_LIST = {'programReplayVodList': [
    {'episodeId': 'ep111'}, {'episodeId': 'ep222'}, {'other': 1}]}

# ---- substack ----
def _substack_page(info):
    inner = _j(info).replace('\\', '\\\\').replace('"', '\\"')
    return ('<html><body><script>window._preloads = JSON.parse("'
            + inner + '")</script></body></html>')

SUBSTACK_VIDEO_PAGE = _substack_page({
    'domainInfo': {'customDomain': 'www.example.com'},
    'post': {'id': 47660949, 'type': 'video', 'title': 'Substack Video',
             'description': 'Video desc',
             'cover_image': 'https://cdn.example.com/sub/cover.jpg',
             'publication_id': 33628, 'videoUpload': {'id': 'vid123'}},
    'pub': {'name': 'Maybe Baby'},
})
SUBSTACK_PODCAST_PAGE = _substack_page({
    'post': {'id': 51045592, 'type': 'podcast', 'title': 'Substack Podcast',
             'description': 'Podcast desc',
             'cover_image': 'https://cdn.example.com/sub/pod.jpg',
             'publication_id': 33628,
             'podcast_url': 'https://cdn.example.com/sub/ep.mp3'},
    'pub': {'name': 'Maybe Baby'},
})
SUBSTACK_PODCAST_RESOLVE_PAGE = _substack_page({
    'post': {'id': 141970405, 'type': 'podcast', 'title': 'Resolve Podcast',
             'description': 'Resolve desc',
             'cover_image': 'https://cdn.example.com/sub/resolve.jpg',
             'publication_id': 61579,
             'podcast_url': 'https://cdn.example.com/sub/download'},
    'pub': {'name': 'Persuasion'},
})
SUBSTACK_TEXT_PAGE = _substack_page({
    'post': {'id': 999, 'type': 'text', 'title': 'Text Post',
             'publication_id': 1},
    'pub': {'name': 'Text Pub'},
})

# ---- loco ----
LOCO_STREAM_LIVE = {
    'uid': 'streamuid1',
    'conf': {'hls': 'https://cdn.example.com/loco/live/master.m3u8'},
    'title': 'Loco Live', 'game_name': 'Tibia', 'user_uid': 'RLUVE3S9JU',
    'alias': 'teuzinfps', 'description': 'bom e novo',
    'viewersCurrent': 42, 'total_views': 1000,
    'thumbnail_url_small': 'https://cdn.example.com/loco/thumb.jpg',
    'likes': 7, 'tags': ['MMORPG', 'Gameplay'],
    'started_at': 1740612872000, 'updated_at': 1750948439000,
    'comments_count': 3, 'followers_count': 500, 'duration': 3600,
}
LOCO_STREAM_VOD = {
    'uid': 'streamuid2',
    'conf': {'hls': 'https://cdn.example.com/loco/vod/master.m3u8'},
    'title': 'Loco VOD', 'game_name': 'GTA 5', 'user_uid': '2MDO7Z1DPM',
    'alias': 'paulinholokobr', 'description': 'live on na loco',
    'viewersCurrent': 0, 'total_views': 2000,
    'thumbnail_url_small': 'https://cdn.example.com/loco/vod.jpg',
    'likes': 9, 'tags': ['Gameplay'],
    'started_at': 1740612872000, 'updated_at': 1750948439000,
    'comments_count': 4, 'followers_count': 600, 'duration': 14491,
}
LOCO_PAGE_LIVE = _flight_page(
    {'ssrData': {'liveStreamData': LOCO_STREAM_LIVE}})
LOCO_PAGE_VOD = _flight_page(
    {'ssrData': {'liveStreamData': LOCO_STREAM_VOD}})
# JWT with exp=9999999999 (payload only; signature is not verified)
LOCO_TOKEN = {'access_token':
              'eyJhbGciOiJIUzI1NiJ9.eyJleHAiOjk5OTk5OTk5OTl9.signature'}

# ---- murrtube ----
MURRTUBE_HOME = '<html><body><form><input type="hidden" name="authenticity_token" value="tok123"><input type="submit" name="commit" value="Enter"></form></body></html>'
MURRTUBE_PAGE = ('<html><head>'
    '<meta property="og:title" content="Test Title - Murrtube">'
    '<meta property="og:description" content="Test description.">'
    '<meta property="og:image" content="https://cdn.example.com/murr/thumb.jpg?sig=abc">'
    '</head><body>'
    '<video id="video" data-url="https://cdn.example.com/murr/abc123def456/index.m3u8?token=xyz"></video>'
    '<span class="pl-1 is-size-6 has-text-lighter">Uploader Name</span>'
    '<div>1,234 <span>Views</span></div>'
    '<div>56 <span>Likes</span></div>'
    '<div>7 <span>Comments</span></div>'
    '</body></html>')
MURRTUBE_USER = {'data': {'user': {'id': 'user123', '__typename': 'User'}}}
MURRTUBE_MEDIA = {'data': {'media': [
    {'id': 'AAAA1111', '__typename': 'Video'},
    {'id': 'BBBB2222', '__typename': 'Video'},
    {'id': 'CCCC3333', '__typename': 'Video'},
]}}

# ---- onsen ----
ONSEN_PROGRAMS = {
    'directory_name': 'testprog',
    'performers': [{'name': 'Performer A'}, {'name': 'Performer B'}],
    'program_info': {
        'title': '<b>Test Series</b>',
        'description': '<p>Series description.</p>',
        'hashtag_list': ['tag1', 'tag2'],
    },
    'contents': [
        {'id': 10462, 'title': '<i>Episode 1</i>', 'media_type': 'sound',
         'poster_image_url': 'https://cdn.example.com/onsen/poster.jpg?x=1',
         'streaming_url': 'https://cdn.example.com/onsen/testprog220627.m3u8',
         'guests': [{'name': 'Guest A'}]},
        {'id': 10463, 'title': 'Episode 2', 'media_type': 'movie',
         'poster_image_url': 'https://cdn.example.com/onsen/poster2.jpg',
         'streaming_url': None, 'guests': []},
    ],
}

# ---- sbs ----
SBS_SMIL = ('<smil><head><meta base="https://cdn.example.com/sbs/"/></head><body><switch>'
    '<video src="720.mp4" system-bitrate="2500000" width="1280" height="720"/>'
    '<video src="360.mp4" system-bitrate="800000" width="640" height="360"/>'
    '</switch>'
    '<textstream src="en.vtt" systemLanguage="en" type="text/vtt"/>'
    '<textstream src="en_fe.vtt" systemLanguage="en" type="text/vtt"/>'
    '</body></smil>')
SBS_SMIL_EMPTY = '<smil><head/><body/></smil>'
SBS_STREAM = {'video_object': {
    'name': 'SBS Title', 'description': 'SBS description.',
    'taxonomy': {'channel': {'name': 'SBS Channel'},
                 'genre': {'name': 'Drama'}, 'subgenre': {'name': 'Crime'}},
    'seriesTitle': 'Fallback Series', 'seriesID': 'fallback-id',
    'seasonNumber': 2, 'epName': 'Episode Name', 'episodeNumber': 3,
    'datePublished': '2024-01-02T03:04:05Z', 'releaseYear': 2024,
    'duration': '5:08', 'liveStream': False, 'classificationID': 'ma15+',
    'genres': ['Drama', 'Crime'],
    'consumerAdviceTexts': ['Violence'],
    'thumbnails': [
        {'name': 'thumb1', 'contentUrl': 'https://cdn.example.com/sbs/thumb.jpg',
         'width': 640, 'height': 360},
        {'name': 'bad', 'contentUrl': 'not a url', 'width': 10, 'height': 10},
    ],
}}
SBS_CATALOGUE = {
    'title': 'Catalogue Title',
    'partOfSeries': {'name': 'Series Name', 'uuid': 'series-uuid'},
    'sbsSubCertification': {'consumerAdvice': ['Language']},
}

# ---- picarto ----
PICARTO_LIVE = {'data': {
    'channel': {'adult': True, 'id': 12345, 'online': 1,
                'stream_name': 'setz_stream', 'title': '  Live Title  '},
    'getLoadBalancerUrl': {'url': 'http://lb.example.com'},
}}
PICARTO_OFFLINE = {'data': {
    'channel': {'adult': False, 'id': 999, 'online': 0,
                'stream_name': 'off_stream', 'title': 'Offline'},
    'getLoadBalancerUrl': {'url': 'http://lb.example.com'},
}}
PICARTO_CDN = {'source': [
    {'url': 'https://cdn.example.com/picarto/master.m3u8',
     'type': 'html5/application/vnd.apple.mpegurl'},
    {'url': 'https://cdn.example.com/picarto/direct.mp4', 'type': 'html5/video/mp4'},
    {'url': '', 'type': 'html5/video/mp4'},
    {'url': 'https://cdn.example.com/picarto/other.bin', 'type': 'other'},
]}
PICARTO_VOD = {'data': {'video': {
    'id': 771008, 'title': '  Vod Title ', 'adult': True, 'file_name': 'vodfile',
    'video_recording_image_url': 'https://images.example.com/picarto/thumb.jpg',
    'channel': {'name': 'ArtofZod'},
}}}

# ---- qdance ----
def _qdance_page(data):
    return ('<html><body><script>window.__NUXT__=(function(a){return {"data":[{"data":'
            + _j(data) + '}]};}(0))</script></body></html>')
QDANCE_VOD = {
    'title': ' QDance Title ', 'description': ' QDance description. ',
    'slug': 'qdance-title', 'thumbnail': 'https://cdn.example.com/qdance/thumb.jpg',
    'durationInSeconds': 1829, 'subscription': {'level': 20}, 'type': 'vod',
    'acts': ['Act A', 'Act B'],
    'event': {'title': ' Defqon.1 ', 'id': 31840378},
    'eventEdition': {'title': ' Festival 2022 ', 'id': '31840632'},
    'pubnub': {'channelName': 'qdancenetwork.video_146542138'},
}
QDANCE_LIVE = {
    'title': 'QDance Live', 'description': 'Live description.',
    'slug': 'qdance-live', 'thumbnail': 'https://cdn.example.com/qdance/live.jpg',
    'durationInSeconds': 0, 'subscription': {'level': 15}, 'type': 'live',
    'acts': ['Live Act'],
    'event': {'title': 'Defqon.1', 'id': 31840378},
    'eventEdition': {'title': 'Festival 2023', 'id': '141735599'},
    'pubnub': {'channelName': 'qdancenetwork.video_149170353'},
}
QDANCE_LOCKED = {
    'title': 'QDance Locked', 'description': 'Locked description.',
    'slug': 'qdance-locked', 'thumbnail': 'https://cdn.example.com/qdance/locked.jpg',
    'durationInSeconds': 60, 'subscription': {'level': 0}, 'type': 'vod',
    'acts': [], 'event': {'title': 'Defqon.1', 'id': 1},
    'eventEdition': {'title': 'Festival', 'id': '2'},
    'pubnub': {'channelName': 'qdancenetwork.video_111'},
}
QDANCE_STREAM = {'data': {'url': 'https://cdn.example.com/qdance/master.m3u8'}}
QDANCE_STREAM_LIVE = {'data': {'url': 'https://cdn.example.com/qdance/live-master.m3u8'}}
QDANCE_UNAUTHORIZED = {'error': {'code': 'unauthorized'}}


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
    # epidemicsound
    if url.startswith('https://www.epidemicsound.com/json/track/kosmos-id/2f02f54b-9faa-4daf-abac-1cfe9e9cef69'):
        return FakeResponse(_j(EPIDEMIC_SFX), url)
    if url.startswith('https://www.epidemicsound.com/json/track/mj8GTTwsZd'):
        return FakeResponse(_j(EPIDEMIC_TRACK), url)
    # medaltv
    if url.startswith('https://medal.tv/api/content/jTBFnLKdLy15K/socialVideoUrl'):
        return FakeResponse('', 'https://cdn.example.com/medal/social.mp4')
    if url.startswith('https://medal.tv/api/content/jTBFnLKdLy15K'):
        return FakeResponse(_j(MEDAL_CLIP), url)
    if url.startswith('https://medal.tv/api/content/2um24TWdty0NA/socialVideoUrl'):
        return FakeResponse('', 'https://cdn.example.com/medal/social-private.mp4')
    if url.startswith('https://medal.tv/api/content/2um24TWdty0NA'):
        return FakeResponse(_j(MEDAL_PRIVATE), url)
    if url.startswith('https://cdn.example.com/medal/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    # skeb
    if url.startswith('https://skeb.jp/api/users/riiru_wm/works/10'):
        return FakeResponse(_j(SKEB_WORK), url)
    if url.startswith('https://skeb.jp/api/users/Yossshy_Music/works/13'):
        return FakeResponse(_j(SKEB_WORK2), url)
    # eporner
    if url.startswith('http://www.eporner.com/hd-porn/95008/'):
        return FakeResponse(EPORNER_PAGE,
                            'https://www.eporner.com/hd-porn/qlDUmNsj6VS/Infamous-Tiffany-Teen-Strip-Tease-Video/')
    if url.startswith('http://www.eporner.com/xhr/video/qlDUmNsj6VS'):
        return FakeResponse(_j(EPORNER_VIDEO), url)
    if url.startswith('http://www.eporner.com/embed/3YRUtzMcWn0'):
        return FakeResponse(EPORNER_PAGE2, url)
    if url.startswith('http://www.eporner.com/xhr/video/3YRUtzMcWn0'):
        return FakeResponse(_j(EPORNER_VIDEO2), url)
    if url.startswith('https://www.eporner.com/video-FJsA19J3H/one-of-the-greats'):
        return FakeResponse(EPORNER_PAGE2,
                            'https://www.eporner.com/video-FJsA19J3H/one-of-the-greats/')
    if url.startswith('http://www.eporner.com/xhr/video/FJsA19J3H'):
        return FakeResponse(_j(EPORNER_UNAVAILABLE), url)
    if url.startswith('https://cdn.example.com/eporner/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    # rudovideo
    if url.startswith('https://rudo.video/vod/bN5AaJ'):
        return FakeResponse(RUDO_VOD_PAGE, url)
    if url.startswith('https://cdn.example.com/rudo/token'):
        return FakeResponse(_j(RUDO_TOKEN), url)
    if url.startswith('https://cdn.example.com/rudo/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://rudo.video/live/bbtv'):
        return FakeResponse(RUDO_LIVE_PAGE, url)
    if url.startswith('https://cdn.example.com/rudo/live-master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://rudo.video/podcast/b42ZUznHX0'):
        return FakeResponse(RUDO_PODCAST_PAGE, url)
    if url.startswith('https://rudo.video/vod/ytcase1'):
        return FakeResponse(RUDO_YOUTUBE_PAGE, url)
    if url.startswith('https://rudo.video/live/c13'):
        return FakeResponse(RUDO_GEO_PAGE, url)
    # kukululive
    if url.startswith('https://live.erinn.biz/live.php?h111111111'):
        return FakeResponse(KUKULU_LIVE_PAGE, url)
    if url.startswith('https://live.erinn.biz/live.php?h222222222'):
        return FakeResponse(KUKULU_VOD_PAGE, url)
    if url.startswith('https://live.erinn.biz/live.php?h333333333'):
        return FakeResponse(KUKULU_SINGLE_PAGE, url)
    if url.startswith('https://live.erinn.biz/live.php?h444444444'):
        return FakeResponse(KUKULU_EXPIRED_PAGE, url)
    if url.startswith('https://live.erinn.biz/live.player.fplayer.php'):
        if 'force_h264=1' in url:
            return FakeResponse(KUKULU_Q_HIGH_H264, url)
        if 'action=getZliveByAjax' in url:
            return FakeResponse(KUKULU_Q_HIGH_HEVC, url)
        if 'action=getForceLowLiveByAjax' in url or 'action=getForceLowliveByAjax' in url:
            return FakeResponse(KUKULU_Q_LOW, url)
    if url.startswith('https://live.erinn.biz/live.timeshift.fplayer.php'):
        if 'hash=222222222' in url:
            return FakeResponse(KUKULU_PLAYER_MULTI, url)
        if 'hash=333333333' in url:
            return FakeResponse(KUKULU_PLAYER_SINGLE, url)
    # lego
    if url.startswith('https://services.slingshot.lego.com/mediaplayer/v2'):
        if 'aa24f27c-7d52-42bc-8610-2ebdc0f24cba' in url:
            return FakeResponse(_j(LEGO_ITEM_NL), url)
        if '55492d82-3b1b-4d5e-9857-87fa8c2973b1' in url:
            return FakeResponse(_j(LEGO_ITEM_EN), url)
        if '13bdc229-9ab2-4d96-8570-1a915b3d71e7' in url:
            from yt_dlp.networking.exceptions import HTTPError
            class _Resp451:
                status = 451
                reason = 'Unavailable For Legal Reasons'
            raise ExtractorError('HTTP Error 451: Unavailable For Legal Reasons',
                                 cause=HTTPError(_Resp451()))
    if url.startswith('https://cdn.example.com/lego/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/lego/manifest.f4m'):
        return FakeResponse(LEGO_F4M, url)
    # ninenow
    if url.startswith('https://www.9now.com.au/today/season-2025/clip-abc123'):
        return FakeResponse(NINENOW_CLIP_PAGE, url)
    if url.startswith('https://www.9now.com.au/lego-masters/season-3/episode-3'):
        return FakeResponse(NINENOW_EPISODE_PAGE, url)
    if url.startswith('https://www.9now.com.au/drm-show/season-1/episode-1'):
        return FakeResponse(NINENOW_DRM_PAGE, url)
    if url.startswith('https://www.9now.com.au/noid-show/season-1/clip-xyz789'):
        return FakeResponse(NINENOW_NOID_PAGE, url)
    # ninegag
    if url.startswith('https://9gag.com/v1/post'):
        if 'id=ae5Ag7B' in url:
            return FakeResponse(_j(NINEGAG_POST), url)
        if 'id=ajgp66G' in url:
            return FakeResponse(_j(NINEGAG_POST_PLAIN), url)
        if 'id=photo123' in url:
            return FakeResponse(_j(NINEGAG_POST_PHOTO), url)
    # chaturbate (room slug is in the POST body)
    if url.startswith('https://chaturbate.com/get_edge_hls_url_ajax/'):
        body = data.decode() if isinstance(data, bytes) else (data or '')
        if 'room_slug=alice' in body:
            return FakeResponse(CB_API_OK, url)
        if 'room_slug=bob' in body:
            return FakeResponse(CB_API_OFFLINE, url)
        if 'room_slug=erin' in body:
            return FakeResponse(CB_API_PUBLIC, url)
        return FakeResponse(CB_API_UNKNOWN, url)
    if url.startswith('https://chaturbate.com/carol/'):
        return FakeResponse(CB_PAGE_CAROL, url)
    if url.startswith('https://chaturbate.com/dave/'):
        return FakeResponse(CB_PAGE_DAVE, url)
    if url.startswith('https://cdn.example.com/cb/'):
        return FakeResponse(M3U8_MASTER, url)
    # servus
    if url.startswith('https://www.servustv.com/natur/v/aa-test123/'):
        return FakeResponse(SERVUS_PAGE, url)
    if url.startswith('https://www.servustv.com/'):
        return FakeResponse(SERVUS_PAGE_PLAIN, url)
    if url.startswith('https://api-player.redbull.com/tv'):
        if 'videoId=AA-TEST123' in url:
            return FakeResponse(_j(SERVUS_VIDEO_HLS), url)
        if 'videoId=AA-MPD123' in url:
            return FakeResponse(_j(SERVUS_VIDEO_MPD), url)
        if 'videoId=AA-FSK123' in url:
            return FakeResponse(_j(SERVUS_VIDEO_FSK), url)
        if 'videoId=AA-SOON123' in url:
            return FakeResponse(_j(SERVUS_VIDEO_SOON), url)
    if url.startswith('https://cdn.example.com/servus/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/servus/manifest.mpd'):
        return FakeResponse(MPD, url)
    # jtbc
    if url.startswith('https://tv.jtbc.co.kr/replay/pr10011629/pm10067930/ep20216321/view'):
        return FakeResponse(JTBC_PAGE, url)
    if url.startswith('https://api.jtbc.co.kr/vod/VO10721192'):
        return FakeResponse(_j(JTBC_PLAYBACK), url)
    if url.startswith('https://api.jtbc.co.kr/vod/VO10721270'):
        return FakeResponse(_j(JTBC_PLAYBACK_CLIP), url)
    if url.startswith('https://now-api.jtbc.co.kr/v1/vod/detail'):
        if 'vodFileId=VO10721270' in url:
            return False
        return FakeResponse(_j(JTBC_METADATA), url)
    if url.startswith('https://now-api.jtbc.co.kr/v1/vodClip/programHome/programReplayVodList'):
        return FakeResponse(_j(JTBC_PROGRAM_LIST), url)
    if url.startswith('https://cdn.example.com/jtbc/'):
        return FakeResponse(M3U8_MASTER, url)
    # substack
    if url.startswith('https://haleynahman.substack.com/p/i-made-a-vlog'):
        return FakeResponse(SUBSTACK_VIDEO_PAGE, url)
    if url.startswith('https://haleynahman.substack.com/p/podcast-ep'):
        return FakeResponse(SUBSTACK_PODCAST_PAGE, url)
    if url.startswith('https://persuasion1.substack.com/p/summers'):
        return FakeResponse(SUBSTACK_PODCAST_RESOLVE_PAGE, url)
    if url.startswith('https://textpub.substack.com/p/text-post'):
        return FakeResponse(SUBSTACK_TEXT_PAGE, url)
    if url.startswith('https://www.example.com/api/v1/video/upload/vid123/src'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/sub/download'):
        return FakeResponse('', 'https://cdn.example.com/sub/episode.mp3?token=x')
    # loco
    if url.startswith('https://loco.com/streamers/teuzinfps'):
        return FakeResponse(LOCO_PAGE_LIVE, url)
    if url.startswith('https://loco.com/stream/c64916eb-10fb-46a9-9a19-8c4b7ed064e7'):
        return FakeResponse(LOCO_PAGE_VOD, url)
    if url.startswith('https://api.getloconow.com/v3/user/device_profile/'):
        return FakeResponse(_j(LOCO_TOKEN), url)
    if url.startswith('https://drm.loco.com/v1/streams/playback/'):
        return FakeResponse('{}', url)
    if url.startswith('https://cdn.example.com/loco/'):
        return FakeResponse(M3U8_MASTER, url)
    # murrtube
    if url.startswith('https://murrtube.net/videos/test-title-148b6f2a-fdcc-4902-affe-9c0f41aaaca0'):
        return FakeResponse(MURRTUBE_PAGE, url)
    if url.startswith('https://murrtube.net/v/0J2Q'):
        return FakeResponse(MURRTUBE_PAGE, url)
    if url.startswith('https://murrtube.net/accept_age_check'):
        return FakeResponse('<html></html>', url)
    if url.startswith('https://murrtube.net/graphql'):
        if data and b'Media' in data:
            return FakeResponse(_j(MURRTUBE_MEDIA), url)
        return FakeResponse(_j(MURRTUBE_USER), url)
    if url == 'https://murrtube.net':
        return FakeResponse(MURRTUBE_HOME, url)
    if url.startswith('https://cdn.example.com/murr/abc123def456/index.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    # onsen
    if url.startswith('https://www.onsen.ag/web_api/programs/testprog'):
        return FakeResponse(_j(ONSEN_PROGRAMS), url)
    if url.startswith('https://www.onsen.ag/web_api/programs/missing'):
        from yt_dlp.networking.exceptions import HTTPError
        class _Resp:
            status = 404
            reason = 'Not Found'
        raise ExtractorError('HTTP Error 404: Not Found', cause=HTTPError(_Resp()))
    if url.startswith('https://cdn.example.com/onsen/testprog220627.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    # sbs
    if url.startswith('https://www.sbs.com.au/api/v3/video_smil'):
        if 'id=999' in url:
            return FakeResponse(SBS_SMIL_EMPTY, url)
        return FakeResponse(SBS_SMIL, url)
    if url.startswith('https://www.sbs.com.au/api/v3/video_stream'):
        return FakeResponse(_j(SBS_STREAM), url)
    if url.startswith('https://catalogue.pr.sbsod.com/mpx-media/'):
        return FakeResponse(_j(SBS_CATALOGUE), url)
    if url.startswith('https://sbs-vod-prod-01.akamaized.net/'):
        return FakeResponse('', url)
    # picarto
    if url.startswith('https://ptvintern.picarto.tv/ptvapi'):
        if '771008' in url:
            return FakeResponse(_j(PICARTO_VOD), url)
        if 'OfflineChan' in url:
            return FakeResponse(_j(PICARTO_OFFLINE), url)
        return FakeResponse(_j(PICARTO_LIVE), url)
    if url.startswith('https://lb.example.com/stream/json_setz_stream.js'):
        return FakeResponse(_j(PICARTO_CDN), url)
    if url.startswith('https://cdn.example.com/picarto/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://images.example.com/stream/hls/vodfile/index.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    # qdance
    if url.startswith('https://www.q-dance.com/network/library/146542138'):
        return FakeResponse(_qdance_page(QDANCE_VOD), url)
    if url.startswith('https://www.q-dance.com/network/live/149170353'):
        return FakeResponse(_qdance_page(QDANCE_LIVE), url)
    if url.startswith('https://www.q-dance.com/network/library/111'):
        return FakeResponse(_qdance_page(QDANCE_LOCKED), url)
    if url.startswith('https://dc9h6qmsoymbq.cloudfront.net/api/content/videos/146542138/url'):
        return FakeResponse(_j(QDANCE_STREAM), url)
    if url.startswith('https://dc9h6qmsoymbq.cloudfront.net/api/content/videos/149170353/url'):
        return FakeResponse(_j(QDANCE_STREAM_LIVE), url)
    if url.startswith('https://dc9h6qmsoymbq.cloudfront.net/api/content/videos/111/url'):
        return FakeResponse(_j(QDANCE_UNAUTHORIZED), url)
    if url.startswith('https://cdn.example.com/qdance/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/qdance/live-master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
        raise ExtractorError('no fixture: ' + url)
    return False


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


def get_ie(key):
    from yt_dlp.extractor.epidemicsound import EpidemicSoundIE
    from yt_dlp.extractor.medaltv import MedalTVIE
    from yt_dlp.extractor.skeb import SkebIE
    from yt_dlp.extractor.eporner import EpornerIE
    from yt_dlp.extractor.rudovideo import RudoVideoIE
    from yt_dlp.extractor.kukululive import KukuluLiveIE
    from yt_dlp.extractor.lego import LEGOIE
    from yt_dlp.extractor.ninenow import NineNowIE
    from yt_dlp.extractor.ninegag import NineGagIE
    from yt_dlp.extractor.chaturbate import ChaturbateIE
    from yt_dlp.extractor.servus import ServusIE
    from yt_dlp.extractor.jtbc import JTBCIE, JTBCProgramIE
    from yt_dlp.extractor.substack import SubstackIE
    from yt_dlp.extractor.loco import LocoIE
    from yt_dlp.extractor.murrtube import MurrtubeIE, MurrtubeUserIE
    from yt_dlp.extractor.onsen import OnsenIE
    from yt_dlp.extractor.sbs import SBSIE
    from yt_dlp.extractor.picarto import PicartoIE, PicartoVodIE
    from yt_dlp.extractor.qdance import QDanceIE
    # C++ port skips the cookie/login gate (no cookie store); neutralize
    # _real_initialize and give _get_auth a far-future fake JWT (fixture
    # only, not a real credential) so _real_extract runs as ported.
    QDanceIE._real_initialize = lambda self: None
    QDanceIE._access_token = 'eyJhbGciOiJIUzI1NiJ9.eyJleHAiOjk5OTk5OTk5OTl9.fake'
    return {
        'epidemicsound': (EpidemicSoundIE, 'https://www.epidemicsound.com/track/mj8GTTwsZd/'),
        'epidemicsound-sfx': (EpidemicSoundIE, 'https://www.epidemicsound.com/sound-effects/tracks/2f02f54b-9faa-4daf-abac-1cfe9e9cef69/'),
        'medaltv': (MedalTVIE, 'https://medal.tv/games/valorant/clips/jTBFnLKdLy15K'),
        'medaltv-social': (MedalTVIE, 'https://medal.tv/games/cod-cold-war/clips/2um24TWdty0NA'),
        'skeb': (SkebIE, 'https://skeb.jp/@riiru_wm/works/10'),
        'skeb-wav': (SkebIE, 'https://skeb.jp/@Yossshy_Music/works/13'),
        'eporner': (EpornerIE, 'http://www.eporner.com/hd-porn/95008/Infamous-Tiffany-Teen-Strip-Tease-Video/'),
        'eporner-embed': (EpornerIE, 'http://www.eporner.com/embed/3YRUtzMcWn0'),
        'eporner-unavailable': (EpornerIE, 'https://www.eporner.com/video-FJsA19J3H/one-of-the-greats/'),
        'rudovideo-vod': (RudoVideoIE, 'https://rudo.video/vod/bN5AaJ'),
        'rudovideo-live': (RudoVideoIE, 'https://rudo.video/live/bbtv'),
        'rudovideo-podcast': (RudoVideoIE, 'https://rudo.video/podcast/b42ZUznHX0'),
        'rudovideo-youtube': (RudoVideoIE, 'https://rudo.video/vod/ytcase1'),
        'rudovideo-geo': (RudoVideoIE, 'https://rudo.video/live/c13'),
        'kukululive-live': (KukuluLiveIE, 'https://live.erinn.biz/live.php?h111111111'),
        'kukululive-vod-multi': (KukuluLiveIE, 'https://live.erinn.biz/live.php?h222222222'),
        'kukululive-vod-single': (KukuluLiveIE, 'https://live.erinn.biz/live.php?h333333333'),
        'kukululive-expired': (KukuluLiveIE, 'https://live.erinn.biz/live.php?h444444444'),
        'lego': (LEGOIE, 'https://www.lego.com/nl-nl/kids/videos/classic/creative-storytelling-the-little-puppy-aa24f27c7d5242bc86102ebdc0f24cba'),
        'lego-en': (LEGOIE, 'http://www.lego.com/en-us/videos/themes/club/blocumentary-kawaguchi-55492d823b1b4d5e985787fa8c2973b1'),
        'lego-geo': (LEGOIE, 'http://www.lego.com/nl-nl/videos/themes/nexoknights/episode-20-kingdom-of-heroes-13bdc2299ab24d9685701a915b3d71e7'),
        'ninenow-clip': (NineNowIE, 'https://www.9now.com.au/today/season-2025/clip-abc123'),
        'ninenow-episode': (NineNowIE, 'https://www.9now.com.au/lego-masters/season-3/episode-3'),
        'ninenow-drm': (NineNowIE, 'https://www.9now.com.au/drm-show/season-1/episode-1'),
        'ninenow-noid': (NineNowIE, 'https://www.9now.com.au/noid-show/season-1/clip-xyz789'),
        'ninegag': (NineGagIE, 'https://9gag.com/gag/ae5Ag7B'),
        'ninegag-plain': (NineGagIE, 'https://9gag.com/gag/ajgp66G'),
        'ninegag-photo': (NineGagIE, 'https://9gag.com/gag/photo123'),
        'chaturbate-api': (ChaturbateIE, 'https://www.chaturbate.com/alice/'),
        'chaturbate-offline': (ChaturbateIE, 'https://chaturbate.com/bob/'),
        'chaturbate-html': (ChaturbateIE, 'https://chaturbate.com/carol/'),
        'chaturbate-html-error': (ChaturbateIE, 'https://chaturbate.com/dave/'),
        'chaturbate-geo': (ChaturbateIE, 'https://chaturbate.com/erin/'),
        'servus': (ServusIE, 'https://www.servustv.com/natur/v/aa-test123/'),
        'servus-mpd': (ServusIE, 'https://www.servustv.com/natur/v/aa-mpd123/'),
        'servus-fsk': (ServusIE, 'https://www.servustv.com/natur/v/aa-fsk123/'),
        'servus-soon': (ServusIE, 'https://www.servustv.com/natur/v/aa-soon123/'),
        'jtbc-ep': (JTBCIE, 'https://tv.jtbc.co.kr/replay/pr10011629/pm10067930/ep20216321/view'),
        'jtbc-vo': (JTBCIE, 'https://vod.jtbc.co.kr/player/clip/vo10721270'),
        'jtbc-program': (JTBCProgramIE, 'https://tv.jtbc.co.kr/replay/pr10010392/pm10032710'),
        'substack-video': (SubstackIE, 'https://haleynahman.substack.com/p/i-made-a-vlog'),
        'substack-podcast': (SubstackIE, 'https://haleynahman.substack.com/p/podcast-ep'),
        'substack-podcast-resolve': (SubstackIE, 'https://persuasion1.substack.com/p/summers'),
        'substack-text': (SubstackIE, 'https://textpub.substack.com/p/text-post'),
        'loco-live': (LocoIE, 'https://loco.com/streamers/teuzinfps'),
        'loco-vod': (LocoIE, 'https://loco.com/stream/c64916eb-10fb-46a9-9a19-8c4b7ed064e7'),
        'murrtube': (MurrtubeIE, 'https://murrtube.net/videos/test-title-148b6f2a-fdcc-4902-affe-9c0f41aaaca0'),
        'murrtube-short': (MurrtubeIE, 'https://murrtube.net/v/0J2Q'),
        'murrtube-user': (MurrtubeUserIE, 'https://murrtube.net/stormy'),
        'onsen-playlist': (OnsenIE, 'https://www.onsen.ag/program/testprog'),
        'onsen': (OnsenIE, 'https://share.onsen.ag/program/testprog?p=90&c=MTA0NjI&t=30'),
        'onsen-premium': (OnsenIE, 'https://www.onsen.ag/program/testprog?c=MTA0NjM'),
        'onsen-gone': (OnsenIE, 'https://www.onsen.ag/program/testprog?c=OTk5OTk'),
        'onsen-notfound': (OnsenIE, 'https://www.onsen.ag/program/missing'),
        'sbs': (SBSIE, 'https://www.sbs.com.au/ondemand/video/320403011771/Dingo-Conservation'),
        'sbs-noformats': (SBSIE, 'https://www.sbs.com.au/ondemand/watch/999'),
        'picarto': (PicartoIE, 'https://picarto.tv/Setz'),
        'picarto-offline': (PicartoIE, 'https://picarto.tv/OfflineChan'),
        'picarto-vod': (PicartoVodIE, 'https://picarto.tv/ArtofZod/videos/771008'),
        'qdance': (QDanceIE, 'https://www.q-dance.com/network/library/146542138'),
        'qdance-live': (QDanceIE, 'https://www.q-dance.com/network/live/149170353'),
        'qdance-unauthorized': (QDanceIE, 'https://www.q-dance.com/network/library/111'),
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
        ydl = FakeYDL()
        ie = cls(ydl)
        try:
            info = ie.extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
