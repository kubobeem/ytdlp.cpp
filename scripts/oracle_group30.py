"""Oracle for the C++ group30 port (Soundcloud / Twitch / OpenRec).

Usage:
  python3 cpp/scripts/oracle_group30.py [case ...]            # soundcloud (replicated logic, no upstream needed)
  python3 cpp/scripts/oracle_group30.py --upstream [case ...] # soundcloud via real yt-dlp (YTDLP_SRC)
  python3 cpp/scripts/oracle_group30.py --twitch [case ...]   # needs full yt-dlp checkout (TWITCH_ORACLE_YTDLP)
  python3 cpp/scripts/oracle_group30.py --openrec [case ...]  # needs full yt-dlp checkout (TWITCH_ORACLE_YTDLP)

Fixtures are the same canned pages/JSON as tests/test_extractors_group30.cpp.
No real site is contacted in any mode.
"""
import sys

# ================= soundcloud =================
"""Oracle fragment for the Soundcloud portion of group30 (ytdlp.cpp).

Same canned fixtures as group30_draft_soundcloud_test.cpp. Default mode
replicates the upstream soundcloud.py transformations that decide the
expected values (tags regex, artwork map, transcoding -> format rules,
timestamps, entry resolution) in plain Python, because the yt-dlp copy
next to this draft is partial (no test/helper, incomplete package) and
the real extractors cannot be imported from it.

With --upstream and YTDLP_SRC pointing at a full yt-dlp checkout (the
tree oracle_group28.py uses), the real extractors are run instead, with
InfoExtractor._request_webpage monkeypatched to serve the same fixtures
(group28 oracle pattern). No real site is contacted either way.

Usage: python3 group30_draft_soundcloud_oracle.py [--upstream] [case ...]
"""
import json
import os
import re
import sys
from datetime import datetime, timezone

CLIENT_ID = '0123456789abcdef0123456789abcdef'  # 32 chars, scraped fixture

HOMEPAGE = (
    '<html><head>'
    '<script src="https://a-v2.sndcdn.com/assets/decoy-a.js"></script>'
    '<script src="https://a-v2.sndcdn.com/assets/app-abc123.js"></script>'
    '<script src="https://a-v2.sndcdn.com/assets/decoy-b.js"></script>'
    '</head><body>soundcloud</body></html>')
# Python checks scripts in reverse order: decoy-b first (no client_id),
# then app-abc123.js (hit), decoy-a never fetched.
SCRIPTS = {
    'https://a-v2.sndcdn.com/assets/decoy-a.js': 'var a = 1;',
    'https://a-v2.sndcdn.com/assets/app-abc123.js':
        'var cfg = {client_id:"%s"};' % CLIENT_ID,
    'https://a-v2.sndcdn.com/assets/decoy-b.js': 'var b = 2;',
}

USER = {
    'id': 61390843, 'username': 'Test User', 'permalink': 'testuser',
    'permalink_url': 'https://soundcloud.com/testuser',
    'avatar_url': 'https://i1.sndcdn.com/avatars-000061308-abcde-large.jpg',
}


def transcoding(url, preset, protocol, mime, **kw):
    t = {'url': url, 'preset': preset,
         'format': {'protocol': protocol, 'mime_type': mime}}
    t.update(kw)
    return t


TRACK = {
    'id': 123456789, 'title': 'Test Track', 'description': 'A test track.',
    'duration': 213469, 'created_at': '2023-08-09T12:34:56Z',
    'release_date': '2023-08-10T00:00:00Z',
    'last_modified': '2023-08-11T01:02:03Z',
    'genre': 'Technology',
    'tag_list': '"Drum & Bass" ambient "two words" plain',
    'license': 'all-rights-reserved', 'playback_count': 1000,
    'favoritings_count': 50, 'comment_count': 3, 'reposts_count': 7,
    'permalink_url': 'https://soundcloud.com/testuser/test-track',
    'artwork_url': 'https://i1.sndcdn.com/artworks-000123456-xyzab-large.jpg',
    'downloadable': False, 'has_downloads_left': False,
    'publisher_metadata': {'artist': 'Test Artist'},
    'user': USER,
    'media': {'transcodings': [
        transcoding('https://api-v2.soundcloud.com/media/123456789/hls-aac',
                    'aac_160k', 'hls', 'audio/mp4; codecs="mp4a.40.2"'),
        transcoding('https://api-v2.soundcloud.com/media/123456789/http-mp3',
                    'mp3_128k', 'progressive', 'audio/mpeg; codecs="mp3"'),
        transcoding('https://api-v2.soundcloud.com/media/123456789/hls-opus',
                    'opus_64k', 'hls', 'audio/ogg; codecs="opus"'),
        # snipped preview: format_id gets _preview, preference -10
        transcoding('https://api-v2.soundcloud.com/media/123456789/preview-aac',
                    'aac_96k', 'hls', 'audio/mp4; codecs="mp4a.40.2"',
                    snipped=True),
        # DRM (ctr-*) and broken abr presets are skipped
        transcoding('https://api-v2.soundcloud.com/media/123456789/ctr-aac',
                    'aac_256k', 'ctr-encrypted-hls',
                    'audio/mp4; codecs="mp4a.40.2"', quality='hq'),
        transcoding('https://api-v2.soundcloud.com/media/123456789/hls-abr',
                    'abr_128k', 'hls', 'audio/mp4; codecs="mp4a.40.2"'),
    ]},
}

STREAMS = {
    'https://api-v2.soundcloud.com/media/123456789/hls-aac':
        'https://cf-hls-media.sndcdn.com/track/123456789/aac160.m3u8',
    'https://api-v2.soundcloud.com/media/123456789/http-mp3':
        'https://cf-media.sndcdn.com/track/123456789/mp3.128.mp3?token=x',
    'https://api-v2.soundcloud.com/media/123456789/hls-opus':
        'https://cf-hls-media.sndcdn.com/track/123456789/opus64.m3u8',
    'https://api-v2.soundcloud.com/media/123456789/preview-aac':
        'https://cf-hls-media.sndcdn.com/preview/123456789/aac96.m3u8',
    'https://api-v2.soundcloud.com/media/222222222/http-mp3':
        'https://cf-media.sndcdn.com/track/222222222/mp3.128.mp3',
    'https://api-v2.soundcloud.com/media/333333333/hls-aac':
        'https://cf-hls-media.sndcdn.com/track/333333333/aac160.m3u8',
}

DOWNLOADABLE_TRACK = {
    'id': 222222222, 'title': 'Downloadable Track', 'description': '',
    'duration': 60000, 'created_at': '2023-01-01T00:00:00Z',
    'genre': '', 'tag_list': '', 'license': 'cc-by',
    'permalink_url': 'https://soundcloud.com/testuser/downloadable-track',
    'artwork_url': None, 'downloadable': True, 'has_downloads_left': True,
    'user': USER,
    'media': {'transcodings': [
        transcoding('https://api-v2.soundcloud.com/media/222222222/http-mp3',
                    'mp3_128k', 'progressive', 'audio/mpeg; codecs="mp3"'),
    ]},
}
DOWNLOAD_INFO = {'redirectUri': 'https://cdn.example.com/sc/original.wav'}

SECRET_TRACK = {
    'id': 333333333, 'title': 'Secret Track', 'description': 'shh',
    'duration': 30000, 'created_at': '2023-02-02T00:00:00Z',
    'permalink_url': 'https://soundcloud.com/testuser/secret-track',
    'artwork_url': None, 'user': USER,
    'media': {'transcodings': [
        transcoding('https://api-v2.soundcloud.com/media/333333333/hls-aac',
                    'aac_160k', 'hls', 'audio/mp4; codecs="mp4a.40.2"'),
    ]},
}

DRM_TRACK = {
    'id': 444444444, 'title': 'DRM Track', 'duration': 1000, 'user': USER,
    'media': {'transcodings': [
        transcoding('https://api-v2.soundcloud.com/media/444444444/ctr-aac',
                    'aac_256k', 'ctr-encrypted-hls',
                    'audio/mp4; codecs="mp4a.40.2"', quality='hq'),
    ]},
}

SET = {
    'id': 987654321, 'title': 'My EP', 'description': 'An EP.',
    'set_type': 'ep', 'duration': 600000,
    'created_at': '2023-09-01T10:00:00Z', 'published_at': '2023-09-01T00:00:00Z',
    'last_modified': '2023-09-02T10:00:00Z', 'genre': 'Indie',
    'tag_list': '"ep tag" one', 'license': 'all-rights-reserved',
    'likes_count': 12, 'reposts_count': 2,
    'artwork_url': 'https://i1.sndcdn.com/artworks-000987654-qwert-large.png',
    'user': USER,
    # second track has no permalink_url: with a token present upstream
    # refetches via tracks?ids=...&playlistSecretToken=...
    'tracks': [
        {'id': 111, 'permalink_url': 'https://soundcloud.com/testuser/first'},
        {'id': 222222222},
    ],
}
SET_TRACKS_FETCH = [
    {'id': 111, 'permalink_url': 'https://soundcloud.com/testuser/first'},
    {'id': 222222222,
     'permalink_url': 'https://soundcloud.com/testuser/downloadable-track'},
]

PLAYLIST = {
    'id': 4110309, 'title': 'API Playlist', 'description': 'desc',
    'set_type': '', 'duration': 2152685,
    'created_at': '2013-03-16T10:24:47Z',
    'release_date': '2013-03-16T00:00:00Z',
    'last_modified': '2015-10-13T15:04:09Z', 'genre': 'Downtown',
    'tag_list': '"Non-Site Records" brass', 'license': 'all-rights-reserved',
    'likes_count': 2, 'reposts_count': 2,
    'artwork_url': 'https://i1.sndcdn.com/artworks-000043059-9zwy8-large.png',
    'user': USER,
    'tracks': [
        {'id': 111, 'permalink_url': 'https://soundcloud.com/testuser/first'},
    ],
}

USER_RESOLVE = {'id': 207965082, 'username': 'Soft Cell',
                'permalink_url': 'https://soundcloud.com/softcell'}
USER_TRACKS_PAGE1 = {
    'collection': [
        {'id': 1, 'title': 'Track A',
         'permalink_url': 'https://soundcloud.com/softcell/track-a'},
        {'track': {'id': 2, 'title': 'Track B',
                   'permalink_url': 'https://soundcloud.com/softcell/track-b'}},
        {'playlist': {'id': 3, 'title': 'Some Set',
                      'permalink_url': 'https://soundcloud.com/softcell/sets/some-set'}},
        {'id': 99, 'title': 'No permalink anywhere'},
    ],
    'next_href': 'https://api-v2.soundcloud.com/users/207965082/tracks?cursor=page2',
}
USER_TRACKS_PAGE2 = {
    'collection': [
        {'id': 4, 'title': 'Track C',
         'permalink_url': 'https://soundcloud.com/softcell/track-c'},
    ],
    'next_href': None,
}

USER_PERMALINK_RESOLVE = {'id': 30909869, 'username': 'neilcic'}
USER_PERMALINK_TRACKS = {
    'collection': [
        {'id': 5, 'title': 'Permalink Track',
         'permalink_url': 'https://soundcloud.com/neilcic/permalink-track'},
    ],
    'next_href': None,
}

STATION_RESOLVE = {'id': 'soundcloud:track-stations:286017854',
                   'title': 'your text'}
STATION_TRACKS = {
    'collection': [
        {'id': 6, 'title': 'Station Track',
         'permalink_url': 'https://soundcloud.com/officialsundial/station-track'},
    ],
    'next_href': None,
}

RELATED_RESOLVE = {'id': 1084577272, 'title': 'Sexapil - Pingers 5'}
RELATED_TRACKS = {
    'collection': [
        {'id': 7, 'title': 'Related Track',
         'permalink_url': 'https://soundcloud.com/wajang/related-track'},
    ],
    'next_href': None,
}


def search_item(track_id, title):
    return {
        'id': track_id, 'title': title, 'description': '',
        'duration': 120000, 'created_at': '2023-03-03T00:00:00Z',
        'genre': 'Jazz', 'tag_list': 'jazz fusion',
        'license': 'all-rights-reserved',
        'permalink_url': 'https://soundcloud.com/testuser/%s' % title.lower().replace(' ', '-'),
        'uri': 'https://api.soundcloud.com/tracks/%d' % track_id,
        'artwork_url': 'https://i1.sndcdn.com/artworks-000555666-asdfg-large.jpg',
        'user': USER,
        'media': {'transcodings': []},
    }


SEARCH_PAGE = {
    'collection': [search_item(555, 'Search One'), search_item(666, 'Search Two'),
                   search_item(777, 'Search Three')],
    'next_href': 'https://api-v2.soundcloud.com/search/tracks?cursor=page2',
}

COMMENTS_PAGE1 = {
    'collection': [{
        'id': 9001, 'body': 'Nice track', 'timestamp': 1500,
        'created_at': '2023-08-10T00:00:00Z',
        'user': {'id': 42, 'username': 'Commenter', 'verified': True,
                 'avatar_url': 'https://i1.sndcdn.com/avatars-000000042-zzzzz-large.jpg',
                 'permalink_url': 'https://soundcloud.com/commenter'},
    }],
    'next_href': 'https://api-v2.soundcloud.com/tracks/123456789/comments?cursor=page2',
}
COMMENTS_PAGE2 = {
    'collection': [{
        'id': 9002, 'body': 'Second', 'timestamp': 3000,
        'created_at': '2023-08-10T01:00:00Z',
        'user': {'id': 43, 'username': 'Other', 'verified': False,
                 'avatar_url': None,
                 'permalink_url': 'https://soundcloud.com/other'},
    }],
    'next_href': None,
}

# ---- replicated upstream logic (soundcloud.py) ----

TAGS_RE = re.compile(r'"([^"]+)"|([^ ]+)')
IMAGE_REPL_RE = r'-[0-9a-z]+\.(?P<ext>jpg|png)'
ARTWORK_MAP = {'mini': 16, 'tiny': 20, 'small': 32, 'badge': 47,
               't67x67': 67, 'large': 100, 't300x300': 300, 'crop': 400,
               't500x500': 500, 'original': 0}
DEFAULT_FORMATS = ['http_aac', 'hls_aac', 'http_opus', 'hls_opus',
                   'http_mp3', 'hls_mp3']


def ts(date_str):
    return int(datetime.strptime(date_str, '%Y-%m-%dT%H:%M:%SZ')
               .replace(tzinfo=timezone.utc).timestamp())


def parse_tags(tag_list):
    return [a or b for a, b in TAGS_RE.findall(tag_list or '') if a or b]


def thumbnails(info):
    # _extract_thumbnails, assuming the 'original' HEAD check succeeds
    artwork_url = info.get('artwork_url')
    thumbnail_url = artwork_url or (info.get('user') or {}).get('avatar_url')
    if not thumbnail_url:
        return None
    mobj = re.search(IMAGE_REPL_RE, thumbnail_url)
    if not mobj:
        return [{'url': thumbnail_url}]
    out = []
    for image_id, size in ARTWORK_MAP.items():
        ext = mobj.group('ext') if image_id == 'original' else 'jpg'
        thumb = {'id': image_id,
                 'url': re.sub(IMAGE_REPL_RE, '-%s.%s' % (image_id, ext),
                               thumbnail_url)}
        if image_id == 'tiny' and not artwork_url:
            size = 18
        elif image_id == 'original':
            thumb['preference'] = 10
        if size:
            thumb.update({'width': size, 'height': size})
        out.append(thumb)
    return out


def formats_of(info):
    # _extract_info_dict transcoding loop, default requested formats
    out = []
    for t in info['media']['transcodings']:
        preset = t['preset']
        preset_base = preset.partition('_')[0]
        protocol = t['format']['protocol'] or 'http'
        if protocol.startswith(('ctr-', 'cbc-')):
            continue
        if protocol == 'progressive':
            protocol = 'http'
        if protocol != 'hls' and '/hls' in t['url']:
            protocol = 'hls'
        if protocol == 'encrypted-hls' or '/encrypted-hls' in t['url']:
            protocol = 'hls-aes'
        if preset_base == 'abr':
            continue
        if '%s_%s' % (protocol, preset_base) not in DEFAULT_FORMATS:
            continue
        stream_url = STREAMS[t['url']]
        mime_type = t['format']['mime_type']
        codec = re.search(r'codecs="([^"]+)"', mime_type).group(1)
        ext = {'mp4a': 'm4a', 'opus': 'opus'}.get(codec[:4])
        if not ext:  # mimetype2ext, only the fixture mimes
            ext = {'audio/mpeg': 'mp3', 'audio/mp4': 'm4a',
                   'audio/ogg': 'ogg'}[mime_type.split(';')[0]]
        if ext == 'm3u8':
            ext = preset_base
        is_premium = t.get('quality') == 'hq'
        m = re.search(r'(\d+)k$', preset) or \
            re.search(r'\.(\d+)\.(?:opus|mp3)[/?]', stream_url)
        abr = int(m.group(1)) if m else \
            (256 if is_premium and 'aac' in preset else None)
        is_preview = bool(t.get('snipped')) or '/preview/' in t['url'] or \
            bool(re.search(r'/(?:preview|playlist)/0/30/', stream_url))
        out.append({
            'format_id': '_'.join(x for x in
                                  [protocol, preset,
                                   'preview' if is_preview else None] if x),
            'url': stream_url, 'ext': ext, 'acodec': codec, 'vcodec': 'none',
            'abr': abr,
            'protocol': 'm3u8_native' if protocol in ('hls', 'hls-aes') else 'http',
            'container': 'm4a_dash' if ext == 'm4a' else None,
            'quality': 5 if is_premium else 0 if (abr and abr >= 160) else -1,
            'format_note': 'Premium' if is_premium else None,
            'preference': -10 if is_preview else None,
        })
    return out


def track_expected(info):
    return {
        'id': str(info['id']), 'title': info['title'],
        'duration': info['duration'] / 1000,
        'timestamp': ts(info['created_at']),
        'release_timestamp': ts(info['release_date']) if info.get('release_date') else None,
        'modified_timestamp': ts(info['last_modified']) if info.get('last_modified') else None,
        'genres': [info['genre']] if info.get('genre') else [],
        'tags': parse_tags(info.get('tag_list')),
        'thumbnails': thumbnails(info),
        'formats': formats_of(info),
    }


def set_expected(playlist, tracks):
    return {
        'id': str(playlist['id']), 'title': playlist['title'],
        'album': playlist['title'], 'album_artist': playlist['user']['username'],
        'album_type': playlist.get('set_type') or 'playlist',
        'timestamp': ts(playlist['created_at']),
        'release_timestamp': ts(playlist.get('release_date') or playlist['published_at']),
        'duration': playlist['duration'] / 1000,
        'genres': [playlist['genre']] if playlist.get('genre') else [],
        'tags': parse_tags(playlist.get('tag_list')),
        'thumbnails': thumbnails(playlist),
        'entries': [{'url': t['permalink_url'], 'id': str(t['id']),
                     '_type': 'url_transparent', 'ie_key': 'Soundcloud'}
                    for t in tracks],
    }


def paged_expected(pages):
    # _entries + resolve_entry; entries with no permalink yield None
    # upstream and are skipped in the C++ port
    out = []
    for page in pages:
        for e in page['collection']:
            for cand in (e, e.get('track'), e.get('playlist')):
                if isinstance(cand, dict) and cand.get('permalink_url'):
                    out.append({'url': cand['permalink_url'],
                                'id': str(cand['id']), 'title': cand.get('title')})
                    break
    return out


def replicated_cases():
    return {
        'soundcloud-track': track_expected(TRACK),
        'soundcloud-downloadable': {
            **track_expected(DOWNLOADABLE_TRACK),
            # 'download' format is prepended; filesize is None upstream
            # (no Content-Length in the fixture) and omitted in C++
            'download_format': {'format_id': 'download', 'ext': 'wav',
                                'url': DOWNLOAD_INFO['redirectUri'],
                                'quality': 10, 'format_note': 'Original',
                                'vcodec': 'none'},
            # no artwork -> avatar thumbnails, tiny is 18px
            'tiny_width': thumbnails(DOWNLOADABLE_TRACK)[1]['width'],
        },
        'soundcloud-secret': track_expected(SECRET_TRACK),
        'soundcloud-drm': {'error': 'DRM (no formats, has_drm)'},
        'soundcloud-set': set_expected(SET, SET_TRACKS_FETCH),
        'soundcloud-playlist': set_expected(PLAYLIST, PLAYLIST['tracks']),
        'soundcloud-user': {
            'id': str(USER_RESOLVE['id']),
            'title': '%s (Tracks)' % USER_RESOLVE['username'],
            'entries': paged_expected([USER_TRACKS_PAGE1, USER_TRACKS_PAGE2]),
        },
        'soundcloud-user-permalink': {
            'id': str(USER_PERMALINK_RESOLVE['id']),
            'title': USER_PERMALINK_RESOLVE['username'],
            'entries': paged_expected([USER_PERMALINK_TRACKS]),
        },
        'soundcloud-trackstation': {
            'id': re.search(r'soundcloud:track-stations:(\d+)',
                            STATION_RESOLVE['id']).group(1),
            'title': 'Track station: %s' % STATION_RESOLVE['title'],
            'entries': paged_expected([STATION_TRACKS]),
        },
        'soundcloud-related': {
            'id': str(RELATED_RESOLVE['id']),
            'title': '%s (Recommended)' % RELATED_RESOLVE['title'],
            'entries': paged_expected([RELATED_TRACKS]),
        },
        'soundcloud-search': {
            'id': 'test query', 'title': 'test query',
            # scsearch2: first 2 of the page, next_href not followed
            'entries': [{'url': item['uri'], 'id': str(item['id']),
                         'title': item['title'], 'formats': None,
                         'ie_key': 'Soundcloud', '_type': 'url'}
                        for item in SEARCH_PAGE['collection'][:2]],
        },
        'soundcloud-embed': {
            '_type': 'url',
            'url': 'https://api.soundcloud.com/playlists/922213810'
                   '?secret_token=s-ziYey',
        },
        'soundcloud-comments': [
            {'id': str(c['id']), 'author': c['user']['username'],
             'text': c['body'], 'timestamp': ts(c['created_at']),
             'start_time': c['timestamp'] / 1000}
            for page in (COMMENTS_PAGE1, COMMENTS_PAGE2)
            for c in page['collection']],
    }


# ---- optional: run the real upstream extractors (full yt-dlp tree) ----

def upstream_cases():
    src = os.environ.get('YTDLP_SRC', '/home/hatch/workspace/yt-dlp-cpp/yt-dlp-src')
    sys.path.insert(0, src)
    sys.path.insert(0, os.path.join(src, 'test'))
    import io
    from test.helper import FakeYDL
    from yt_dlp.extractor.common import InfoExtractor
    from yt_dlp.extractor.soundcloud import (
        SoundcloudEmbedIE, SoundcloudIE, SoundcloudPlaylistIE,
        SoundcloudRelatedIE, SoundcloudSearchIE, SoundcloudSetIE,
        SoundcloudTrackStationIE, SoundcloudUserIE,
        SoundcloudUserPermalinkIE)
    from yt_dlp.utils import ExtractorError, PagedList

    class FakeResponse:
        def __init__(self, text, url):
            from email.message import Message
            self._io = io.BytesIO(text.encode('utf-8'))
            self.headers = Message()
            self.url = url
            self.status = 200

        def read(self, n=-1):
            return self._io.read(n)

        def close(self):
            pass

        def geturl(self):
            return self.url

    def j(obj):
        return json.dumps(obj)

    routes = [
        ('resolve?url=https://soundcloud.com/testuser/test-track', j(TRACK)),
        ('resolve?url=https://soundcloud.com/testuser/downloadable-track',
         j(DOWNLOADABLE_TRACK)),
        ('tracks/222222222/download', j(DOWNLOAD_INFO)),
        ('cdn.example.com/sc/original.wav', ''),
        ('api-v2.soundcloud.com/tracks/333333333', j(SECRET_TRACK)),
        ('resolve?url=https://soundcloud.com/testuser/drm-track', j(DRM_TRACK)),
        ('resolve?url=https://soundcloud.com/testuser/sets/my-ep/s-settoken',
         j(SET)),
        ('api-v2.soundcloud.com/tracks?ids=', j(SET_TRACKS_FETCH)),
        ('api-v2.soundcloud.com/playlists/4110309', j(PLAYLIST)),
        ('resolve?url=https://soundcloud.com/softcell', j(USER_RESOLVE)),
        ('users/207965082/tracks?cursor=page2', j(USER_TRACKS_PAGE2)),
        ('users/207965082/tracks', j(USER_TRACKS_PAGE1)),
        ('resolve?url=https://api.soundcloud.com/users/30909869',
         j(USER_PERMALINK_RESOLVE)),
        ('users/30909869/tracks', j(USER_PERMALINK_TRACKS)),
        ('resolve?url=https://soundcloud.com/stations/track/officialsundial/your-text',
         j(STATION_RESOLVE)),
        ('stations/soundcloud:track-stations:286017854/tracks',
         j(STATION_TRACKS)),
        ('resolve?url=https://soundcloud.com/wajang/sexapil-pingers-5',
         j(RELATED_RESOLVE)),
        ('tracks/1084577272/related', j(RELATED_TRACKS)),
        ('search/tracks', j(SEARCH_PAGE)),
        ('tracks/123456789/comments?cursor=page2', j(COMMENTS_PAGE2)),
        ('tracks/123456789/comments', j(COMMENTS_PAGE1)),
        ('i1.sndcdn.com/', ''),  # 'original' thumbnail HEAD check
    ]
    routes += [(url, text) for url, text in SCRIPTS.items()]
    routes += [(url, j({'url': stream})) for url, stream in STREAMS.items()]

    def fake_request(self, url_or_request, video_id, note=None, errnote=None,
                     fatal=True, data=None, headers=None, query=None,
                     extensions=None, **kwargs):
        if isinstance(url_or_request, str):
            url = url_or_request
        elif hasattr(url_or_request, 'get_full_url'):
            url = url_or_request.get_full_url()
        else:
            url = getattr(url_or_request, 'url', str(url_or_request))
        if query:
            from urllib.parse import urlencode
            url += ('&' if '?' in url else '?') + urlencode(query, doseq=True)
        if url == 'https://soundcloud.com/':  # client_id scrape
            return FakeResponse(HOMEPAGE, url)
        for needle, text in routes:
            if needle in url:
                return FakeResponse(text, url)
        raise ExtractorError('no fixture: ' + url)

    InfoExtractor._request_webpage = fake_request

    def materialize(obj):
        import types
        if isinstance(obj, PagedList):
            return [materialize(x) for x in obj]
        if isinstance(obj, (types.GeneratorType, map)):
            return [materialize(x) for x in obj]
        if callable(obj):  # __post_extractor (comments)
            return materialize(obj())
        if isinstance(obj, dict):
            return {k: materialize(v) for k, v in obj.items()}
        if isinstance(obj, (list, tuple)):
            return [materialize(x) for x in obj]
        return obj

    cases = {
        'soundcloud-track': (SoundcloudIE,
                             'https://soundcloud.com/testuser/test-track', {}),
        'soundcloud-downloadable': (
            SoundcloudIE, 'https://soundcloud.com/testuser/downloadable-track', {}),
        'soundcloud-secret': (
            SoundcloudIE,
            'https://api.soundcloud.com/tracks/333333333?secret_token=s-secret', {}),
        'soundcloud-drm': (SoundcloudIE,
                           'https://soundcloud.com/testuser/drm-track', {}),
        'soundcloud-set': (
            SoundcloudSetIE,
            'https://soundcloud.com/testuser/sets/my-ep/s-settoken', {}),
        'soundcloud-playlist': (SoundcloudPlaylistIE,
                                'https://api.soundcloud.com/playlists/4110309', {}),
        'soundcloud-user': (SoundcloudUserIE,
                            'https://soundcloud.com/softcell/tracks', {}),
        'soundcloud-user-permalink': (
            SoundcloudUserPermalinkIE, 'https://api.soundcloud.com/users/30909869', {}),
        'soundcloud-trackstation': (
            SoundcloudTrackStationIE,
            'https://soundcloud.com/stations/track/officialsundial/your-text', {}),
        'soundcloud-related': (
            SoundcloudRelatedIE,
            'https://soundcloud.com/wajang/sexapil-pingers-5/recommended', {}),
        'soundcloud-search': (SoundcloudSearchIE, 'scsearch2:test query', {}),
        'soundcloud-embed': (
            SoundcloudEmbedIE,
            'https://w.soundcloud.com/player/?visual=true'
            '&url=https%3A%2F%2Fapi.soundcloud.com%2Fplaylists%2F922213810'
            '&secret_token=s-ziYey', {}),
        'soundcloud-comments': (
            SoundcloudIE, 'https://soundcloud.com/testuser/test-track',
            {'get_comments': True}),
    }
    out = {}
    for key, (cls, url, params) in cases.items():
        ydl = FakeYDL()
        ydl.params.update(params)
        ie = cls(ydl)
        try:
            out[key] = materialize(ie.extract(url))
        except Exception as e:
            out[key] = {'error': '%s: %s' % (type(e).__name__, e)}
    return out


def main():
    args = [a for a in sys.argv[1:] if a != '--upstream']
    cases = upstream_cases() if '--upstream' in sys.argv else replicated_cases()
    for key, value in cases.items():
        if args and key not in args:
            continue
        print('=== %s ===' % key)
        print(json.dumps(value, indent=1, sort_keys=True, ensure_ascii=False,
                         default=str))




# ================= twitch =================
def _load_twitch():
    g = globals()
    exec(compile('"""Oracle fragment for the C++ group30 Twitch draft: run Python\nyt-dlp\'s real Twitch extractors on the same fixtures the C++ test\nfragment (group30_draft_twitch_test.cpp) embeds, and dump JSON.\n\nPaste into cpp/scripts/oracle_group30.py following the\noracle_group28.py pattern (FakeResponse / fake_request /\nmaterialize / dump / get_ie / main), or run standalone:\n\n    python3 group30_draft_twitch_oracle.py [case ...]\n\nNeeds a full yt-dlp checkout (with test/helper.py) on sys.path;\noverride with TWITCH_ORACLE_YTDLP=/path/to/yt-dlp. No real site is\ncontacted: _request_webpage is replaced and dispatches on the GQL\nPOST body / usher URL, exactly like the C++ fixture fetcher.\n\nExpected differences vs the C++ port: the usher \'p\' query param is\nrandom in Python (fixed in C++), format manifest_url therefore\ndiffers; the GQL Client-ID header value differs (placeholder in\nC++); playlist entries are a generator in Python (materialized\nhere and in C++).\n"""\nimport io\nimport json\nimport os\nimport sys\n\nsys.path.insert(0, os.environ.get(\n    \'TWITCH_ORACLE_YTDLP\', \'/home/hatch/workspace/yt-dlp-cpp/yt-dlp-src\'))\nsys.path.insert(0, os.path.join(\n    os.environ.get(\'TWITCH_ORACLE_YTDLP\',\n                   \'/home/hatch/workspace/yt-dlp-cpp/yt-dlp-src\'), \'test\'))\nfrom test.helper import FakeYDL  # noqa: E402\nfrom yt_dlp.extractor.common import InfoExtractor  # noqa: E402\nfrom yt_dlp.utils import ExtractorError, PagedList  # noqa: E402\n\n', 'twitch-oracle-head', 'exec'), g)

TW_USHER_MASTER = """#EXTM3U
#EXT-X-TWITCH-INFO:ORIGIN="sfo",B="false",REGION="US-WEST",USER-IP="203.0.113.1",SERVING-ID="abc",CLUSTER="video-edge",USER-COUNTRY="US",MANIFEST-CLUSTER="video-edge"
#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID="chunked",NAME="720p60 (source)",AUTOSELECT=YES,DEFAULT=YES
#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID="720p60",NAME="720p60",AUTOSELECT=YES,DEFAULT=YES
#EXT-X-MEDIA:TYPE=VIDEO,GROUP-ID="audio_only",NAME="Audio Only",AUTOSELECT=NO,DEFAULT=NO
#EXT-X-STREAM-INF:BANDWIDTH=6000000,CODECS="avc1.64002A,mp4a.40.2",RESOLUTION=1280x720,VIDEO="chunked",FRAME-RATE=60.000
https://usher.example.net/vod/chunked/index.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=3000000,CODECS="avc1.64001F,mp4a.40.2",RESOLUTION=1280x720,VIDEO="720p60",FRAME-RATE=60.000
https://usher.example.net/vod/720p60/index.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=160000,CODECS="mp4a.40.2",VIDEO="audio_only"
https://usher.example.net/vod/audio_only/index.m3u8
"""


def _tw_j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- twitch fixtures (same as kTw* in the C++ test fragment) ----
TW_VOD_GQL = [
    {'data': {'video': {
        'id': '123456789', 'title': 'VOD Title', 'description': 'VOD desc',
        'lengthSeconds': 3600,
        'previewThumbnailURL': 'https://cdn.example.com/tw/thumb-320x180.jpg',
        'owner': {'displayName': 'Chan Name', 'login': 'chan'},
        'publishedAt': '2023-01-02T03:04:05Z', 'viewCount': 12345,
        'broadcastType': 'ARCHIVE',
        'game': {'displayName': 'Fallback Game'}}}},
    {'data': {'video': {'moments': {'edges': [
        {'node': {'positionMilliseconds': 0, 'durationMilliseconds': 600000,
                  'description': 'Game A'}},
        {'node': {'positionMilliseconds': 600000,
                  'durationMilliseconds': 3000000, 'description': 'Game B'}},
        {'node': {'description': 'Broken Chapter'}}]}}}},
    {'data': {'video': {
        'seekPreviewsURL': 'https://cdn.example.com/tw/storyboard.json'}}},
]
TW_VOD_MISSING_GQL = [{'data': {'video': None}}] * 3
TW_STORYBOARD = [
    {'width': 160, 'height': 90, 'count': 360, 'rows': 5, 'cols': 5,
     'images': ['sb160-0.jpg', 'sb160-1.jpg']},
    {'width': 320, 'height': 180, 'count': 720, 'rows': 10, 'cols': 10,
     'images': ['sb320-0.jpg']},
]
TW_VOD_TOKEN = {'data': {'videoPlaybackAccessToken': {
    'value': 'vod-token', 'signature': 'vod-sig'}}}
TW_STREAM_TOKEN = {'data': {'streamPlaybackAccessToken': {
    'value': 'stream-token', 'signature': 'stream-sig'}}}
TW_COLLECTION_GQL = [{'data': {'collection': {
    'title': 'Playthrough Archives',
    'items': {'edges': [
        {'node': {'id': '111', 'title': 'Part 1',
                  'previewThumbnailURL': 'https://cdn.example.com/tw/p1.jpg',
                  'lengthSeconds': 60, 'viewCount': 10}},
        {'node': {'title': 'No ID Part'}},
        {'node': {'id': '222', 'title': 'Part 2',
                  'previewThumbnailURL': 'https://cdn.example.com/tw/p2.jpg',
                  'lengthSeconds': 120.5, 'viewCount': 20}}]}}}}]
TW_VIDEOS_PAGE1 = [{'data': {'user': {'id': '424242', 'videos': {'edges': [
    {'cursor': 'cur1', '__typename': 'VideoEdge',
     'node': {'__typename': 'Video', 'id': '1001', 'title': 'Archive One',
              'previewThumbnailURL': 'https://cdn.example.com/tw/a1.jpg',
              'lengthSeconds': 3600, 'viewCount': 500}},
    {'cursor': 'curX', '__typename': 'SomethingElseEdge',
     'node': {'__typename': 'Video', 'id': '9999', 'title': 'Skipped'}},
    {'cursor': 'cur1', '__typename': 'VideoEdge',
     'node': {'__typename': 'Video', 'id': '1002', 'title': 'Archive Two',
              'lengthSeconds': 1800, 'viewCount': 250}}]}}}}]
TW_VIDEOS_PAGE2 = [{'data': {'user': {'id': '424242', 'videos': {'edges': [
    {'cursor': None, '__typename': 'VideoEdge',
     'node': {'__typename': 'Video', 'id': '1003', 'title': 'Archive Three',
              'lengthSeconds': 900, 'viewCount': 100}}]}}}}]
TW_CHANNEL_NOT_FOUND = [{'data': {'user': {'id': '', 'videos': {'edges': []}}}}]
TW_LIVE_VOD_PAGE = [{'data': {'user': {'id': '424242', 'videos': {'edges': [
    {'cursor': 'curL', '__typename': 'VideoEdge',
     'node': {'__typename': 'Video', 'id': '555', 'title': 'Live VOD',
              'publishedAt': '2023-06-15T12:05:00Z'}}]}}}}]
TW_CLIPS_LIST_GQL = [{'data': {'user': {'id': '424242', 'clips': {'edges': [
    {'cursor': None, '__typename': 'ClipEdge',
     'node': {'__typename': 'Clip', 'id': '7001',
              'url': 'https://clips.twitch.tv/TestClipSlug123',
              'title': 'Best Clip',
              'thumbnailURL': 'https://cdn.example.com/tw/clip1.jpg',
              'durationSeconds': 32.5, 'createdAt': '2022-03-04T05:06:07Z',
              'viewCount': 999, 'language': 'en'}}]}}}}]
TW_COLLECTIONS_LIST_GQL = [{'data': {'user': {
    'id': '424242', 'collections': {'edges': [
        {'cursor': None, '__typename': 'CollectionsItemEdge',
         'node': {'__typename': 'Collection', 'id': 'o9zZer3IQBhTJw',
                  'title': 'Playthrough Archives',
                  'thumbnailURL': 'https://cdn.example.com/tw/col.jpg',
                  'lengthSeconds': 7200,
                  'updatedAt': '2023-01-02T03:04:05Z',
                  'viewCount': 77}}]}}}}]
TW_STREAM_GQL = [
    {'data': {'user': {'stream': {
        'id': '987654321', 'createdAt': '2023-06-15T12:00:00Z',
        'viewers': 4242, 'type': 'live'}}}},
    {'data': {'user': {'displayName': 'Chan Name',
                       'broadcastSettings': {'title': 'Live title desc'}}}},
    {'data': {'user': {'stream': {
        'previewImageURL': 'https://cdn.example.com/tw/live-320x180.jpg'}}}},
]
TW_STREAM_OFFLINE_GQL = [
    {'data': {'user': {'stream': None}}},
    {'data': {'user': {'displayName': 'Offline Chan'}}},
    {'data': {'user': {'stream': None}}},
]
TW_STREAM_MISSING_GQL = [{'data': {'user': None}}] * 3
TW_CLIP_GQL = [{'data': {'clip': {
    'id': '396245304', 'title': 'Clip Title', 'durationSeconds': 32,
    'viewCount': 999, 'createdAt': '2022-03-04T05:06:07Z',
    'thumbnailURL': 'https://cdn.example.com/tw/clip-small.jpg',
    'broadcaster': {'displayName': 'Chan Name', 'id': '25163635',
                    'isPartner': True, 'followers': {'totalCount': 123456}},
    'curator': {'displayName': 'curator_name', 'id': '43566419'},
    'game': {'displayName': 'Just Chatting'},
    'playbackAccessToken': {'value': 'clip-token', 'signature': 'clip-sig'},
    'assets': [
        {'aspectRatio': 1.7777778,
         'thumbnailURL': 'https://cdn.example.com/tw/clip-default.jpg',
         'videoQualities': [
             {'quality': '720', 'frameRate': 30,
              'sourceURL': 'https://cdn.example.com/tw/clip%7C396245304-720.mp4'},
             {'quality': '360', 'frameRate': 30,
              'sourceURL': 'https://cdn.example.com/tw/clip-360.mp4'},
             {'quality': 'bad', 'frameRate': 30, 'sourceURL': 'not a url'}]},
        {'aspectRatio': 0.5625,
         'thumbnailURL': 'https://cdn.example.com/tw/clip-portrait.jpg',
         'videoQualities': [
             {'quality': '720', 'frameRate': 30,
              'sourceURL': 'https://cdn.example.com/tw/portrait/clip%7C396245304.mp4'}]},
    ]}}}]
TW_CLIP_GONE_GQL = [{'data': {'clip': None}}]


class FakeResponse:
    def __init__(self, text, url):
        from email.message import Message
        self._io = io.BytesIO(
            text.encode('utf-8') if isinstance(text, str) else text)
        self.headers = Message()
        self.url = url
        self.status = 200

    def read(self, n=-1):
        return self._io.read(n)

    def close(self):
        pass

    def geturl(self):
        return self.url


def tw_fake_request(self, url_or_request, video_id, note=None, errnote=None,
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
    body = data.decode() if isinstance(data, bytes) else (data or '')
    # GQL: one endpoint, dispatch on the POST body (same as C++).
    if url.startswith('https://gql.twitch.tv/gql'):
        if 'videoPlaybackAccessToken' in body:
            return FakeResponse(_tw_j(TW_VOD_TOKEN), url)
        if 'streamPlaybackAccessToken' in body:
            return FakeResponse(_tw_j(TW_STREAM_TOKEN), url)
        if 'VideoMetadata' in body:
            if '"999"' in body:
                return FakeResponse(_tw_j(TW_VOD_MISSING_GQL), url)
            return FakeResponse(_tw_j(TW_VOD_GQL), url)
        if 'CollectionSideBar' in body:
            return FakeResponse(_tw_j(TW_COLLECTION_GQL), url)
        if 'FilterableVideoTower_Videos' in body:
            if 'ghostchan' in body:
                return FakeResponse(_tw_j(TW_CHANNEL_NOT_FOUND), url)
            if 'cur1' in body:
                return FakeResponse(_tw_j(TW_VIDEOS_PAGE2), url)
            if 'null' in body:  # live_from_start probe
                return FakeResponse(_tw_j(TW_LIVE_VOD_PAGE), url)
            return FakeResponse(_tw_j(TW_VIDEOS_PAGE1), url)
        if 'ClipsCards__User' in body:
            return FakeResponse(_tw_j(TW_CLIPS_LIST_GQL), url)
        if 'ChannelCollectionsContent' in body:
            return FakeResponse(_tw_j(TW_COLLECTIONS_LIST_GQL), url)
        if 'StreamMetadata' in body:
            if 'offlinechan' in body:
                return FakeResponse(_tw_j(TW_STREAM_OFFLINE_GQL), url)
            if 'ghostchan' in body:
                return FakeResponse(_tw_j(TW_STREAM_MISSING_GQL), url)
            return FakeResponse(_tw_j(TW_STREAM_GQL), url)
        if 'ShareClipRenderStatus' in body:
            if 'GoneClip' in body:
                return FakeResponse(_tw_j(TW_CLIP_GONE_GQL), url)
            return FakeResponse(_tw_j(TW_CLIP_GQL), url)
        raise ExtractorError('no GQL fixture: ' + body[:200])
    if url.startswith('https://usher.ttvnw.net/vod/123456789.m3u8'):
        return FakeResponse(TW_USHER_MASTER, url)
    if url.startswith('https://usher.ttvnw.net/api/channel/hls/chan.m3u8'):
        return FakeResponse(TW_USHER_MASTER, url)
    if url.startswith('https://cdn.example.com/tw/storyboard.json'):
        return FakeResponse(_tw_j(TW_STORYBOARD), url)
    raise ExtractorError('no fixture: ' + url)


# (InfoExtractor._request_webpage installed in --twitch/--openrec paths)


def tw_tw_materialize(obj):
    import types
    if isinstance(obj, PagedList):
        return [tw_materialize(x) for x in obj]
    if isinstance(obj, (types.GeneratorType, map)):
        return [tw_materialize(x) for x in obj]
    if isinstance(obj, dict):
        return {k: tw_materialize(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [tw_materialize(x) for x in obj]
    return obj


def tw_dump(obj):
    return json.dumps(tw_materialize(obj), indent=1, sort_keys=True,
                      ensure_ascii=False, default=str)


def tw_tw_get_ie(key):
    from yt_dlp.extractor.twitch import (
        TwitchClipsIE,
        TwitchCollectionIE,
        TwitchStreamIE,
        TwitchVideosClipsIE,
        TwitchVideosCollectionsIE,
        TwitchVideosIE,
        TwitchVodIE,
    )
    return {
        'twitch-vod': (TwitchVodIE,
                       'https://www.twitch.tv/videos/123456789?t=5m10s', {}),
        'twitch-vod-live-from-start': (
            TwitchVodIE, 'https://www.twitch.tv/videos/123456789',
            {'live_from_start': True}),
        'twitch-vod-missing': (TwitchVodIE,
                               'https://www.twitch.tv/videos/999', {}),
        'twitch-collection': (
            TwitchCollectionIE,
            'https://www.twitch.tv/collections/o9zZer3IQBhTJw', {}),
        'twitch-videos': (
            TwitchVideosIE,
            'https://www.twitch.tv/chan/videos?filter=archives&sort=views',
            {}),
        'twitch-videos-notfound': (
            TwitchVideosIE, 'https://www.twitch.tv/ghostchan/videos', {}),
        'twitch-videos-clips': (
            TwitchVideosClipsIE,
            'https://www.twitch.tv/chan/clips?range=all', {}),
        'twitch-videos-collections': (
            TwitchVideosCollectionsIE,
            'https://www.twitch.tv/chan/videos?filter=collections', {}),
        'twitch-stream': (TwitchStreamIE, 'https://www.twitch.tv/chan', {}),
        'twitch-stream-live-from-start': (
            TwitchStreamIE, 'https://www.twitch.tv/chan',
            {'live_from_start': True}),
        'twitch-stream-offline': (
            TwitchStreamIE, 'https://www.twitch.tv/offlinechan', {}),
        'twitch-stream-missing': (
            TwitchStreamIE, 'https://www.twitch.tv/ghostchan', {}),
        'twitch-clip': (TwitchClipsIE,
                        'https://clips.twitch.tv/TestClipSlug123', {}),
        'twitch-clip-gone': (TwitchClipsIE,
                             'https://clips.twitch.tv/GoneClip', {}),
    }[key]


def tw_main():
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
        cls, url, params = tw_get_ie(key)
        ydl = FakeYDL(params)
        ie = cls(ydl)
        try:
            info = ie.extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(tw_dump(info))




# ================= openrec =================
def _load_openrec():
    g = globals()
    exec(compile('"""Oracle fragment for the C++ group30 OpenRec (mellowfan) port.\n\nPaste into scripts/oracle_group30.py alongside the group28-style\nscaffolding (FakeYDL, FakeResponse, fake_request dispatch, materialize/\ndump, main). The fixtures are the same canned pages/JSON as in\ngroup30_draft_openrec_test.cpp; expected C++ values come from running\nthis oracle against Python yt-dlp\'s real openrec extractors.\n\nIntegration points:\n  * In fake_request(), before the final `return False`, add:\n        orec = orec_fake_response(url, data)\n        if orec is not None:\n            return orec\n    (url is the full request URL including the encoded query string;\n    data is the POST body or None.)\n  * Merge OREC_CASES into the case table. Values are\n    (extractor class, url, params); params go to FakeYDL(params), so\n    the main loop needs the 3-tuple form (use {} for plain cases).\n  * OpenRecBaseIE._real_initialize reads cookies and _perform_login is\n    netrc-driven; the C++ port has neither. Neutralise both (below) so\n    _real_extract runs anonymously, as ported. _call_api then sends no\n    auth headers, matching the port.\n\nKnown intentional divergences from the oracle output:\n  * orec-playlist-api: upstream _entries traverses to the entry ids and\n    then subscripts them as dicts, so Python raises TypeError for a\n    non-empty authenticated playlist. The C++ port implements the\n    intended entries; this case documents the upstream bug.\n  * orec-live-premium / orec-live-upcoming raise in Python (login\n    required / no formats); the -lax variants pass\n    ignore_no_formats_error, under which both sides return metadata.\n    The upcoming message text differs (local tz vs UTC in C++), but it\n    is only a warning under -lax.\n  * Empty traverse lists (tags/cast/categories) are dropped in C++\n    instead of emitted as [].\n  * Chat subtitle JSON: integral floats lose ".0" in C++.\n"""\nimport json\nimport urllib.parse\n\nfrom yt_dlp.extractor.openrec import (\n    OpenRecCaptureIE,\n    OpenRecChannelIE,\n    OpenRecChannelSearchIE,\n    OpenRecIE,\n    OpenRecMovieIE,\n    OpenRecPlaylistIE,\n)\n\n# The C++ port skips the cookie/login gate (no cookie store).\nfor _cls in (OpenRecIE, OpenRecCaptureIE, OpenRecMovieIE, OpenRecPlaylistIE,\n             OpenRecChannelIE, OpenRecChannelSearchIE):\n    _cls._real_initialize = lambda self: None\n    _cls._api_headers = {}\n\n\n', 'openrec-oracle-head', 'exec'), g)

def _orec_j(obj):
    return json.dumps(obj, ensure_ascii=False)


OREC_M3U8_MASTER = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
"""

OREC_M3U8_MEDIA = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-TARGETDURATION:10
#EXT-X-MEDIA-SEQUENCE:0
#EXTINF:10.0,
seg1.ts
#EXTINF:10.0,
seg2.ts
"""

# ---- live (archive) ----
OREC_LIVE_PAGE = (
    '<html><body><script>window.pageStore = {"v8": {"movie": '
    '{"title": "Live <b>Title</b>", "casts": [{"name": "Cast A"}, '
    '{"name": ""}, {"name": "Cast B"}], "game": {"title": "Game Cat"}, '
    '"introduction": "Desc<br>line2", "playTime": {"value": 3600000}, '
    '"lThumbnailUrl": "https://cdn.example.com/orec/live-large.jpg", '
    '"thumbnailUrl": "https://cdn.example.com/orec/live-small.jpg", '
    '"startedAt": {"time": 1685271819000}, "totalViews": 12345, '
    '"onAirStatus": "ARCHIVE", "publicType": "public", '
    '"targetMembers": [{"type": "free"}], '
    '"chapters": [{"chapterAt": {"time": 1685271879000}, '
    '"title": "Chapter One"}, {"chapterAt": {"time": 0}, '
    '"title": "skipped"}, {"chapterAt": {"time": 1685272419000}, '
    '"title": "<i>Chapter Two</i>"}], '
    '"channel": {"user": {"followers": 999, "id": "chan1", '
    '"name": "Channel One", "isOfficial": true}}}}, '
    '"movieStore": {"tags": ["tag1", "<b>tag2</b>", ""], '
    '"willStartAt": "2023-05-28T20:00:00+09:00"}, '
    '"commentStore": {"commentCount": 42}};</script></body></html>')
OREC_LIVE_DETAIL = {
    'data': {'items': [{
        'media': {
            'url': 'https://cdn.example.com/orec/live-master.m3u8',
            'url_audio': 'https://cdn.example.com/orec/live-audio.m3u8',
        },
        'subs_trial_media': {
            'url': 'https://cdn.example.com/orec/live-trial.m3u8',
        },
    }]},
}
OREC_ME_FREE = {'data': {'items': [{'is_premium': False}]}}
OREC_CHATS1 = [
    {'posted_at': '2023-05-28T20:03:49+09:00',
     'message': 'hello <b>world</b>', 'stamp': None,
     'user': {'is_premium': True, 'id': 111, 'nickname': 'Alice'}},
    {'posted_at': '2023-05-28T20:03:49+09:00',
     'message': 'second &amp; more', 'stamp': False,
     'user': {'is_premium': False, 'id': '222', 'nickname': 'Bob'}},
    {'posted_at': '2023-05-28T20:03:59+09:00',
     'message': 'stamp msg', 'stamp': {'id': 1},
     'user': {'is_premium': False, 'id': 333, 'nickname': 'Stampy'}},
    {'posted_at': '2023-05-28T20:04:09+09:00',
     'message': '', 'stamp': None,
     'user': {'is_premium': False, 'id': 444, 'nickname': 'Empty'}},
]
OREC_CHATS2 = [
    {'posted_at': '2023-05-28T21:03:44+09:00',
     'message': 'after end', 'stamp': None,
     'user': {'id': 555, 'nickname': 'Carol'}},
]

# ---- live (premium, encoded pageStore) ----
OREC_PREMIUM_PAGE = (
    '<html><body><script>window.pageStore = '
    'JSON.parse(decodeURIComponent("%7B%22v8%22%3A%7B%22movie%22%3A%7B'
    '%22title%22%3A%22Premium%20%3Cb%3ELive%3C%2Fb%3E%22%2C'
    '%22introduction%22%3A%22Premium%20desc%22%2C%22playTime%22%3A%7B'
    '%22value%22%3A1800000%7D%2C%22startedAt%22%3A%7B%22time%22%3A'
    '1685271819000%7D%2C%22totalViews%22%3A777%2C%22onAirStatus%22%3A'
    '%22ARCHIVE%22%2C%22publicType%22%3A%22premium%22%2C'
    '%22targetMembers%22%3A%5B%7B%22type%22%3A%22free%22%7D%5D%2C'
    '%22lThumbnailUrl%22%3A%22https%3A%2F%2Fcdn.example.com%2Forec%2F'
    'prem.jpg%22%2C%22channel%22%3A%7B%22user%22%3A%7B%22followers%22'
    '%3A10%2C%22id%22%3A%22chan1%22%2C%22name%22%3A%22Channel%20One'
    '%22%2C%22isOfficial%22%3Afalse%7D%7D%7D%7D%2C%22movieStore%22%3A'
    '%7B%22tags%22%3A%5B%22prem%22%5D%7D%2C%22commentStore%22%3A%7B'
    '%22commentCount%22%3A3%7D%7D"));</script></body></html>')
OREC_PREMIUM_DETAIL = {
    'data': {'items': [{
        'media': {'url': 'https://cdn.example.com/orec/prem-master.m3u8'},
    }]},
}

# ---- live (upcoming / not found / DVR) ----
OREC_UPCOMING_PAGE = (
    '<html><body><script>window.pageStore = {"v8": {"movie": '
    '{"title": "Soon Live", "playTime": {"value": 0}, '
    '"startedAt": {"time": 1893521045000}, "onAirStatus": "COMING_UP", '
    '"channel": {"user": {"id": "chan1", "name": "Channel One"}}}}, '
    '"movieStore": {"willStartAt": "2030-01-02T03:04:05+09:00"}};'
    '</script></body></html>')
OREC_GONE_PAGE = (
    '<html><body><script>window.pageStore = '
    '{"movieStore": {"notFound": true}};</script></body></html>')
OREC_DVR_PAGE = (
    '<html><body><script>window.pageStore = {"v8": {"movie": '
    '{"title": "Now Live", "playTime": {"value": 600000}, '
    '"startedAt": {"time": 1685271819000}, '
    '"onAirStatus": "LIVE_STREAMING", '
    '"channel": {"user": {"id": "chan1", "name": "Channel One"}}}}, '
    '"movieStore": {}, "commentStore": {"commentCount": 7}};'
    '</script></body></html>')
OREC_DVR_DETAIL = {
    'data': {'items': [{
        'media': {
            'url': 'https://cdn.example.com/orec/now-master.m3u8',
            'url_dvr': 'https://cdn.example.com/orec/now-dvr.m3u8',
        },
        'subs_trial_media': {
            'url_dvr_audio': 'https://cdn.example.com/orec/now-dvr-audio.m3u8',
        },
    }]},
}
OREC_EMPTY_DETAIL = {'data': {'items': []}}

# ---- capture ----
OREC_CAPTURE_PAGE = (
    '<html><body><script>window.pageStore = {"capture": '
    '{"source": "https://cdn.example.com/orec/cap-master.m3u8", '
    '"title": "Cap <b>Title</b>", "startTime": 100, "endTime": 189, '
    '"thumbnailUrl": "https://cdn.example.com/orec/cap.jpg", '
    '"publishedAt": "2021-11-22T12:34:31+09:00"}, '
    '"movie": {"channel": {"name": "Channel One", "id": "chan1"}}};'
    '</script></body></html>')

# ---- movie ----
OREC_MOVIE_PAGE = (
    '<html><body><script>window.pageStore = {"v8": {"movie": '
    '{"title": "Movie Title", "game": {"title": "Talk"}, '
    '"introduction": "Movie desc", "playTime": {"value": 771000}, '
    '"thumbnailUrl": "https://cdn.example.com/orec/movie.jpg", '
    '"startedAt": {"time": 1685271819000}, "totalViews": 55, '
    '"onAirStatus": "UPLOADED", "targetMembers": [{"type": "free"}], '
    '"channel": {"user": {"followers": 5, "id": "chan1", '
    '"name": "Channel One", "isOfficial": false}}}}, '
    '"movieStore": {"tags": ["talk"]}};</script></body></html>')
OREC_MOVIE_DETAIL = {
    'data': {'items': [{
        'media': {
            'url': 'https://cdn.example.com/orec/movie-master.m3u8',
            'url_audio': 'https://cdn.example.com/orec/movie-audio.m3u8',
        },
        'subs_trial_media': {
            'url': 'https://cdn.example.com/orec/movie-trial.m3u8',
        },
    }]},
}

# ---- playlist (API + webpage fallback) ----
OREC_PLAYLIST_API = {
    'data': {'items': [{
        'title': 'My <b>Playlist</b>',
        'playlist_movies': [
            {'movie': {'id': 'liveabc1234', 'is_live': True}},
            {'movie': {'id': 'mov12345678', 'is_live': False}},
        ],
        'playlist_captures': [
            {'capture_relation': {'capture': {'id': 'cap12345678'}}},
        ],
    }]},
}
OREC_PLAYLIST_API_EMPTY = {'data': {'items': []}}
OREC_PLAYLIST_PAGE = (
    '<html><body><div class="sc-1ak77bz-10">Web <b>Playlist</b></div>'
    '<div class="sc-vc0xhn-0"><a class="sc-1ddd11y-0" '
    'href="/live/liveabc1234">one</a></div>'
    '<div class="sc-vc0xhn-0"><a class="sc-1ddd11y-0" '
    'href="/live/liveabc1234">dup</a></div>'
    '<div class="sc-vc0xhn-0"><a class="sc-1ddd11y-0" '
    'href="/movie/mov12345678">two</a></div>'
    '<div class="sc-vc0xhn-0"><span>no link</span></div>'
    '<div class="sc-vc0xhn-0"><a class="sc-1ddd11y-0" '
    'href="https://www.mellow-fan.com/capture/cap12345678">three</a></div>'
    '</body></html>')

# ---- channel ----
OREC_CHANNEL_PAGE = (
    '<html><body><script>window.pageStore = {"state": {"_channel": '
    '{"movieCount": 41, "user": {"name": "Channel One"}}}};'
    '</script></body></html>')
OREC_CHANNEL_PAGE1 = [
    {'id': 'liveabc1234', 'movie_type': '1'},
    {'id': 'mov12345678', 'movie_type': '2'},
    {'id': '', 'movie_type': '1'},
    {'movie_type': '1'},
]
OREC_CHANNEL_PAGE2 = [{'id': 'mov87654321', 'movie_type': 1}]

# ---- channel search ----
OREC_SEARCH_MOVIE1 = [
    {'id': 'liveabc1234', 'is_live': True},
    {'id': 'mov12345678', 'is_live': False},
]
OREC_SEARCH_MOVIE2 = [{'id': 'mov87654321', 'is_live': False}]
OREC_SEARCH_CAPTURE1 = [
    {'capture': {'id': 'cap12345678'}},
    {'id': 'cap87654321'},
]

_OREC_PAGES = {
    'https://www.mellow-fan.com/live/liveabc1234': OREC_LIVE_PAGE,
    'https://www.mellow-fan.com/live/prem1234567': OREC_PREMIUM_PAGE,
    'https://www.mellow-fan.com/live/soon1234567': OREC_UPCOMING_PAGE,
    'https://www.mellow-fan.com/live/gone1234567': OREC_GONE_PAGE,
    'https://www.mellow-fan.com/live/livenow1234': OREC_DVR_PAGE,
    'https://www.mellow-fan.com/capture/cap12345678': OREC_CAPTURE_PAGE,
    'https://www.mellow-fan.com/movie/mov12345678': OREC_MOVIE_PAGE,
    'https://www.mellow-fan.com/user/chan1/playlist/plweb123456':
        OREC_PLAYLIST_PAGE,
    'https://www.mellow-fan.com/user/chan1': OREC_CHANNEL_PAGE,
}
_OREC_DETAILS = {
    'liveabc1234': OREC_LIVE_DETAIL,
    'prem1234567': OREC_PREMIUM_DETAIL,
    'livenow1234': OREC_DVR_DETAIL,
    'mov12345678': OREC_MOVIE_DETAIL,
}


def orec_fake_response(url, data=None):
    """Return a FakeResponse for an OpenRec fixture URL, else None.

    FakeResponse is the group28 oracle's response stub, looked up in
    globals so this fragment does not redefine it.
    """
    FakeResponse = globals()['FakeResponse']
    parsed = urllib.parse.urlparse(url)
    query = urllib.parse.parse_qs(parsed.query)
    base = f'{parsed.scheme}://{parsed.netloc}{parsed.path}'

    if base in _OREC_PAGES:
        return FakeResponse(_OREC_PAGES[base], url)
    # apiv5 (users/me/playlists before users/me)
    if base == 'https://apiv5.mellow-fan.com/api/v5/users/me/playlists/plapi123456':
        return FakeResponse(_orec_j(OREC_PLAYLIST_API), url)
    if base == 'https://apiv5.mellow-fan.com/api/v5/users/me/playlists/plweb123456':
        return FakeResponse(_orec_j(OREC_PLAYLIST_API_EMPTY), url)
    if base == 'https://apiv5.mellow-fan.com/api/v5/users/me':
        return FakeResponse(_orec_j(OREC_ME_FREE), url)
    if base.startswith('https://apiv5.mellow-fan.com/api/v5/movies/') \
            and base.endswith('/detail'):
        video_id = base.split('/')[-2]
        return FakeResponse(_orec_j(_OREC_DETAILS.get(video_id, OREC_EMPTY_DETAIL)), url)
    # public API: chats
    if base == 'https://public.mellow-fan.com/external/api/v5/movies/liveabc1234/chats':
        from_created_at = (query.get('from_created_at') or [''])[0]
        if from_created_at == '2023-05-28T20:03:39+0900':
            return FakeResponse(_orec_j(OREC_CHATS1), url)
        if from_created_at == '2023-05-28T20:04:10+0900':
            return FakeResponse(_orec_j(OREC_CHATS2), url)
        return FakeResponse('[]', url)
    # public API: channel listing vs channel search share search-movies;
    # the listing is the one with onair_status.
    if base == 'https://public.mellow-fan.com/external/api/v5/search-movies':
        page = (query.get('page') or [''])[0]
        if 'onair_status' in query:
            if page == '1':
                return FakeResponse(_orec_j(OREC_CHANNEL_PAGE1), url)
            if page == '2':
                return FakeResponse(_orec_j(OREC_CHANNEL_PAGE2), url)
            return FakeResponse('[]', url)
        if page == '1':
            return FakeResponse(_orec_j(OREC_SEARCH_MOVIE1), url)
        if page == '2':
            return FakeResponse(_orec_j(OREC_SEARCH_MOVIE2), url)
        return FakeResponse('[]', url)
    if base == 'https://public.mellow-fan.com/external/api/v5/search-captures':
        page = (query.get('page') or [''])[0]
        if page == '1':
            return FakeResponse(_orec_j(OREC_SEARCH_CAPTURE1), url)
        return FakeResponse('[]', url)
    # HLS manifests: *-audio.m3u8 is a media playlist, the rest masters
    if base.startswith('https://cdn.example.com/orec/'):
        if base.endswith('-audio.m3u8'):
            return FakeResponse(OREC_M3U8_MEDIA, url)
        return FakeResponse(OREC_M3U8_MASTER, url)
    return None


def orec_cases():
        return {
        'orec-live': (OpenRecIE,
                      'https://www.mellow-fan.com/live/liveabc1234', {}),
        'orec-live-subs': (OpenRecIE,
                           'https://www.mellow-fan.com/live/liveabc1234',
                           {'writesubtitles': True}),
        'orec-live-premium': (OpenRecIE,
                              'https://www.mellow-fan.com/live/prem1234567', {}),
        'orec-live-premium-lax': (OpenRecIE,
                                  'https://www.mellow-fan.com/live/prem1234567',
                                  {'ignore_no_formats_error': True}),
        'orec-live-upcoming': (OpenRecIE,
                               'https://www.mellow-fan.com/live/soon1234567', {}),
        'orec-live-upcoming-lax': (OpenRecIE,
                                   'https://www.mellow-fan.com/live/soon1234567',
                                   {'ignore_no_formats_error': True}),
        'orec-live-gone': (OpenRecIE,
                           'https://www.mellow-fan.com/live/gone1234567', {}),
        'orec-live-now': (OpenRecIE,
                          'https://www.mellow-fan.com/live/livenow1234', {}),
        'orec-live-dvr': (OpenRecIE,
                          'https://www.mellow-fan.com/live/livenow1234',
                          {'live_from_start': True}),
        'orec-capture': (OpenRecCaptureIE,
                         'https://www.mellow-fan.com/capture/cap12345678', {}),
        'orec-movie': (OpenRecMovieIE,
                       'https://www.mellow-fan.com/movie/mov12345678', {}),
        # Upstream bug: Python raises TypeError here (see module docstring).
        'orec-playlist-api': (OpenRecPlaylistIE,
                              'https://www.mellow-fan.com/user/chan1/playlist/plapi123456',
                              {}),
        'orec-playlist-web': (OpenRecPlaylistIE,
                              'https://www.mellow-fan.com/user/chan1/playlist/plweb123456',
                              {}),
        'orec-channel': (OpenRecChannelIE,
                         'https://www.mellow-fan.com/user/chan1', {}),
        'orec-channel-search': (
            OpenRecChannelSearchIE,
            'https://www.mellow-fan.com/user/chan1/search?search_query=hello%20world',
            {}),
        'orec-channel-search-movie': (
            OpenRecChannelSearchIE,
            'https://www.mellow-fan.com/user/chan1/search/movie?search_query=hello',
            {}),
        'orec-channel-search-capture': (
            OpenRecChannelSearchIE,
            'https://www.mellow-fan.com/user/chan1/search/capture?search_query=cap',
            {}),
        'orec-channel-search-noquery': (
            OpenRecChannelSearchIE,
            'https://www.mellow-fan.com/user/chan1/search', {}),
    }

def orec_main():
    import json as _json
    _load_twitch()  # FakeYDL / FakeResponse / InfoExtractor / PagedList
    _load_openrec()
    # Route openrec fixtures through the twitch fake_request scaffolding:
    # replace InfoExtractor._request_webpage with a dispatcher that tries
    # orec_fake_response first (it returns FakeResponse or None).
    _orig = InfoExtractor._request_webpage
    def _dispatch(self, url_or_request, video_id, note=None, errnote=None,
                  fatal=True, data=None, headers=None, query=None, **kw):
        url = url_or_request.full_url if hasattr(url_or_request, 'full_url') else url_or_request
        body = data
        if body is None and hasattr(url_or_request, 'data'):
            body = url_or_request.data
        if isinstance(body, bytes):
            body = body.decode('utf-8', 'replace')
        r = orec_fake_response(url, body)
        if r is not None:
            return r
        return tw_fake_request(self, url_or_request, video_id, note, errnote,
                               fatal, data, headers, query)
    InfoExtractor._request_webpage = _dispatch
    cases = [a for a in sys.argv[1:] if not a.startswith('--')] or None
    for key, (cls, url, params) in orec_cases().items():
        if cases and key not in cases:
            continue
        ie = cls(FakeYDL(params))
        try:
            info = ie.extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(tw_dump(info))


if __name__ == '__main__':
    if '--twitch' in sys.argv:
        sys.argv = [sys.argv[0]] + [a for a in sys.argv[1:] if a != '--twitch']
        _load_twitch()
        # twitch fragment's fake_request must be installed like upstream oracle
        InfoExtractor._request_webpage = tw_fake_request
        tw_main()
    elif '--openrec' in sys.argv:
        orec_main()
    else:
        main()
