"""Oracle for the C++ group51 port: run Python yt-dlp's real
japandiet / stacommu / taptap extractors on the same fixtures the
C++ tests embed, and dump JSON.

Usage: PYTHONPATH=~/workspace/ytdlp-cpp python3 cpp/scripts/oracle_group51.py [case ...]

No real site is contacted: InfoExtractor._request_webpage is
replaced by the fixture router.

Mocks beyond the router:
- pycryptodomex is not installed in this environment, so
  WrestleUniverseBaseIE._call_encrypted_api would raise
  'pycryptodomex not found'. A fake Cryptodome is injected whose
  RSA/OAEP cipher is the identity: fixture hls key/iv fields are
  base64(plaintext), and decrypt() returns the plaintext. The C++
  port does real RSA-2048 OAEP-SHA1 (OpenSSL); its test fetcher
  encrypts the same plaintexts to the generated public key, so the
  decrypted values compared here are the same.
- ShugiinItvBaseIE._INDEX_ROOMS (class-level cache) is reset before
  every case; the C++ port refetches instead of caching.
- _DEVICE_ID is pinned (Python would read cache/config or mint a
  uuid4 in _real_initialize, which _real_extract does not call).
- TapTap entries come from set(ids) in Python, so their order here
  may differ from the C++ port's first-seen order.
"""
import base64
import io
import json
import os
import re
import sys
import types

sys.path.insert(0, os.path.expanduser('~/workspace/ytdlp-cpp'))
from yt_dlp.extractor.common import InfoExtractor
from yt_dlp.utils import ExtractorError, PagedList, smuggle_url

# ---- fake Cryptodome (identity cipher, see docstring) ----
import yt_dlp.extractor.wrestleuniverse as _wrestle


class _FakePublicKey:
    def export_key(self, *args, **kwargs):
        return b'-----BEGIN PUBLIC KEY-----\nFAKE\n-----END PUBLIC KEY-----'


class _FakePrivateKey:
    def public_key(self):
        return _FakePublicKey()


class _FakeCipher:
    def decrypt(self, data):
        return data


_fake_cryptodome = types.SimpleNamespace(
    RSA=types.SimpleNamespace(generate=lambda bits: _FakePrivateKey()),
    PKCS1_OAEP=types.SimpleNamespace(new=lambda key, hashAlgo=None: _FakeCipher()),
    SHA1=object(),
)
_wrestle.Cryptodome = _fake_cryptodome


def _enc(plaintext):
    # What the fake cipher "decrypts": base64(plaintext).
    return base64.b64encode(plaintext.encode()).decode()


M3U8_MASTER = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",NAME="Japanese",LANGUAGE="ja",URI="ja.vtt"
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2",SUBTITLES="subs"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2",SUBTITLES="subs"
high.m3u8
"""

M3U8_PPV = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
live-b-low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
live-a-high.m3u8
"""

M3U8_HEV = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="hev1.1.6.L120.90,mp4a.40.2"
hev-low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
avc-high.m3u8
"""


def _j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- japandiet ----
SHUGIIN_INDEX = """<html><body>
<table>
<tr><td><a href="/jp/index.php?room_id=room01" class="play_live"><img src="live.gif"></a></td>
<td class="s12_14"> 内閣<b>委員会</b> </td></tr>
<tr><td><a href="/jp/index.php?room_id=room02" class="play_live"><img src="live.gif"></a></td>
<td class="s12_14">外務委員会</td></tr>
</table>
</body></html>"""

SHUGIIN_VOD = """<html><body>
<input type="hidden" id="vtag_src_base_vod" value="http://cdn.example.com/shugiin/vod.m3u8">
<table>
<tr><td align="left">ウクライナ大統領国会演説（オンライン） (60分)</td></tr>
<tr><td>開会日</td><td>:</td><TD>令和4年3月23日</TD></tr>
</table>
<A HREF="index.php?ex=VL&time=0" class="play_vod">開会</A>
<A HREF="index.php?ex=VL&time=600" class="play_vod"><img src="thumb.gif"></A>
<A HREF="index.php?ex=VL&time=abc" class="play_vod">質疑</A>
<A HREF="index.php?ex=VL&time=3600.5" class="play_vod">閉会</A>
<TR class="s14_24"><TD>前半</TD><TD>30分</TD></TR>
<TR class="s14_24"><TD>後半</TD><TD>1時間30分</TD></TR>
</body></html>"""

SHUGIIN_VOD_FALLBACK = """<html><body>
<input type="hidden" id="vtag_src_base_vod" value="https://cdn.example.com/shugiin/vod2.m3u8">
<TD><IMG src="/img/spacer.gif" height="15">予算委員会<IMG src="/img/spacer.gif"></TD>
<TR class="s14_24"><TD>全体</TD><TD>2時間</TD></TR>
</body></html>"""

SHUGIIN_VOD_NO_M3U8 = """<html><body>
<TR class="s14_24"><TD>全体</TD><TD>2時間</TD></TR>
</body></html>"""

SANGIIN_PAGE = """<html><body>
<dl>
<dt>開会日</dt><dd>2022年10月7日</dd>
<dt>会議名</dt><dd>本会議</dd>
</dl>
<h3>会議の経過</h3><span>議事の経過テキスト。</span>
<script>var videopath = 'https://cdn.example.com/sangiin/archive.m3u8';</script>
</body></html>"""

SANGIIN_LIVE_PAGE = """<html><body>
<dl>
<dt>開会日</dt><dd>令和4年10月27日</dd>
<dt>会議名</dt><dd>法務委員会</dd>
<dt>公報掲載時刻</dt><dd>10:00</dd>
</dl>
<script>var videopath = "https://cdn.example.com/sangiin/live.m3u8";</script>
</body></html>"""

# ---- stacommu / theatercomplextown ----
STACOMMU_VOD_INFO = {
    'displayName': 'スタコミュAWARDの裏側',
    'description': 'VOD description.',
    'watchStartTime': 1679652000,
    'keyVisualUrl': 'https://image.stacommu.jp/abc/abc',
    'casts': [{'displayName': 'Cast A'}, {'displayName': 'Cast B'}, {'other': 1}],
    'duration': 250,
}
STACOMMU_VOD_HLS = {
    'canWatch': True,
    'protocolHls': {
        'url': 'https://cdn.example.com/stacommu/vod/master.m3u8',
        'encryptType': 1,
        'key': _enc('0123456789abcdef0123456789abcdef'),
        'iv': _enc('fedcba9876543210fedcba9876543210'),
    },
}
# metadata API fails for this id -> Next.js fallback page
STACOMMU_NEXTJS_INFO = {
    'displayName': 'Nextjs Title',
    'watchStartTime': '1682506800',
    'keyVisualUrl': 'not a url',
    'casts': [],
    'duration': '312',
}
STACOMMU_NEXTJS_PAGE = (
    '<html><head><script id="__NEXT_DATA__" type="application/json">'
    + _j({'props': {'pageProps': {'dehydratedState': {'queries': [
        {'state': {'data': STACOMMU_NEXTJS_INFO}}]}}}})
    + '</script></head><body></body></html>')
STACOMMU_VOD_HLS_PLAIN = {
    'canWatch': False,
    'protocolHls': {
        'url': 'https://cdn.example.com/stacommu/plain/master.m3u8',
        'encryptType': 0,
        'key': _enc('should-not-appear'),
        'iv': _enc('should-not-appear'),
    },
}
STACOMMU_LOGIN_INFO = {'displayName': 'Locked Title'}
STACOMMU_LOGIN_HLS = {'canWatch': False, 'protocolHls': {}}
STACOMMU_NOFORMAT_HLS = {'canWatch': True, 'protocolHls': {'encryptType': 0}}

STACOMMU_LIVE_INFO = {
    'displayName': '仲村悠菜 2023/05/04',
    'startTime': 1683195647,
    'keyVisualUrl': 'https://image.stacommu.jp/def/def',
    'duration': '5322',
}
STACOMMU_LIVE_HLS = {
    'canWatch': True,
    'hls': {
        'urls': ['https://cdn.example.com/ppv/live-b.m3u8',
                 'https://cdn.example.com/ppv/other.m3u8'],
        'encryptType': 1,
        'key': _enc('aaaaaaaabbbbbbbbccccccccdddddddd'),
        'iv': _enc('11111111222222223333333344444444'),
    },
}

THEATER_VOD_INFO = {
    'displayName': '演劇ドラフトグランプリ2023',
    'description': 'Theater description.',
    'watchStartTime': 1699016400,
    'keyVisualUrl': 'https://image.theater-complex.town/ghi/ghi',
    'casts': [{'displayName': '玉城 裕規'}, {'displayName': '石川 凌雅'}],
    'duration': 868,
}
THEATER_VOD_HLS = {
    'canWatch': True,
    'protocolHls': {
        'url': 'https://cdn.example.com/theater/vod/master.m3u8',
        'encryptType': 0,
    },
}
THEATER_PPV_INFO = {
    'displayName': 'BREAK FREE STARS',
    'startTime': 1699155000,
    'keyVisualUrl': 'https://image.theater-complex.town/jkl/jkl',
    'duration': 8378,
}
THEATER_PPV_HLS = {
    'canWatch': True,
    'hls': {
        'urls': ['https://cdn.example.com/theater-ppv/live-b.m3u8'],
        'encryptType': 1,
        'key': _enc('theaterkeytheaterkeytheaterkey12'),
        'iv': _enc('theaterivtheaterivtheateriv12345'),
    },
}

# ---- taptap ----
TAPTAP_MOMENT = {'data': {'moment': {
    'created_time': 1633453402,
    'edited_time': 1633459999,
    'author': {'user': {'name': '乌酱', 'id': 532896}},
    'topic': {
        'title': 'Moment Title',
        'summary': 'Moment summary.',
        'videos': [{'video_id': 111}, {'video_id': 222}, {'video_id': 111}],
        'pin_video': {'video_id': 333},
    },
}}}
TAPTAP_APP = {'data': {
    'title': '原神',
    'description': {'text': '<p>App <b>description</b>.</p>'},
    'app_videos': [{'video_id': 444}],
    'videos': [{'video_id': 555}, {'video_id': 444}],
}}
TAPTAP_APP_INTL = {'data': {'app': {
    'title': 'Intl App',
    'description': {'text': 'Intl description.'},
    'app_videos': [{'video_id': 666}],
}}}
TAPTAP_POST_INTL = {'data': {'post': {
    'published_time': 1614664951,
    'edited_time': 1614664951,
    'user': {'name': 'TapTap Editor', 'id': 80224473},
    'title': 'Post Title',
    'list_fields': {'summary': 'Post summary.'},
    'videos': [{'video_id': 777}],
    'pin_video': {'video_id': 777},
}}}
TAPTAP_VIDEOS = {
    '111': {'data': {'list': [{
        'play_url': {'url_h265': 'https://cdn.example.com/taptap/hev.m3u8',
                     'url': 'https://cdn.example.com/taptap/plain.m3u8'},
        'info': {'duration': 66},
        'thumbnail': {'original_url': 'https://cdn.example.com/taptap/111.jpg',
                      'url': 'https://cdn.example.com/taptap/111s.jpg'},
    }]}},
    '222': {'data': {'list': [{
        'play_url': {'url': 'https://cdn.example.com/taptap/plain.m3u8'},
        'info': {'duration': '90'},
        'thumbnail': {'url': 'https://cdn.example.com/taptap/222.jpg'},
    }]}},
    '333': {'data': {'list': [{}]}},
    '444': {'data': {'list': [{
        'play_url': {'url': 'https://cdn.example.com/taptap/plain.m3u8'},
        'info': {'duration': 26},
        'thumbnail': {'original_url': 'https://cdn.example.com/taptap/444.jpg'},
    }]}},
    '555': {'data': {'list': [{
        'play_url': {'url_h265': 'https://cdn.example.com/taptap/hev.m3u8'},
        'info': {'duration': 295},
    }]}},
    '666': {'data': {'list': [{
        'play_url': {'url': 'https://cdn.example.com/taptap/plain.m3u8'},
        'info': {'duration': 78},
        'thumbnail': {'original_url': 'https://cdn.example.com/taptap/666.jpg'},
    }]}},
    '777': {'data': {'list': [{
        'play_url': {'url': 'https://cdn.example.com/taptap/plain.m3u8'},
        'info': {'duration': 122},
        'thumbnail': {'original_url': 'https://cdn.example.com/taptap/777.jpg'},
    }]}},
}


class FakeResponse(io.BytesIO):
    def __init__(self, content, url):
        # bytes pass through (shugiin pages are served euc-jp, which
        # is what _download_webpage(encoding='euc-jp') expects; the
        # C++ fixture carries the same text as UTF-8)
        super().__init__(content if isinstance(content, bytes)
                         else content.encode('utf-8'))
        self.url = url
        self.headers = {}

    def read(self, n=-1):
        return self._io_read(n) if hasattr(self, '_io_read') else super().read(n)

    def close(self):
        pass

    def geturl(self):
        return self.url


# io.BytesIO.read already works; keep the wrapper minimal.
FakeResponse.read = io.BytesIO.read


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
    # m3u8 manifests (cdn.example.com)
    if url.startswith('https://cdn.example.com/ppv/live-b.m3u8') or \
            url.startswith('https://cdn.example.com/theater-ppv/live-b.m3u8'):
        return FakeResponse(M3U8_PPV, url)
    if url.startswith('https://cdn.example.com/taptap/hev.m3u8'):
        return FakeResponse(M3U8_HEV, url)
    if url.startswith('https://cdn.example.com/') and '.m3u8' in url:
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://hlslive.shugiintv.go.jp/'):
        return FakeResponse(M3U8_MASTER, url)
    # japandiet
    if url.startswith('https://www.shugiintv.go.jp/jp/index.php?ex=VL'):
        if 'deli_id=53846' in url:
            return FakeResponse(SHUGIIN_VOD.encode('euc_jp'), url)
        if 'deli_id=99999' in url:
            return FakeResponse(SHUGIIN_VOD_FALLBACK.encode('euc_jp'), url)
        return FakeResponse(SHUGIIN_VOD_NO_M3U8.encode('euc_jp'), url)
    if url.startswith('https://www.shugiintv.go.jp/jp/index.php'):
        return FakeResponse(SHUGIIN_INDEX.encode('euc_jp'), url)
    if url.startswith('https://www.webtv.sangiin.go.jp/webtv/detail.php'):
        if 'sid=7076' in url:
            return FakeResponse(SANGIIN_LIVE_PAGE, url)
        return FakeResponse(SANGIIN_PAGE, url)
    # stacommu
    if url.startswith('https://api.stacommu.jp/v1/videoEpisodes/'):
        if ':watch' in url:
            if 'LOGINREQ' in url:
                return FakeResponse(_j(STACOMMU_LOGIN_HLS), url)
            if 'NOFORMAT' in url:
                return FakeResponse(_j(STACOMMU_NOFORMAT_HLS), url)
            if 'NEXTJSID' in url:
                return FakeResponse(_j(STACOMMU_VOD_HLS_PLAIN), url)
            return FakeResponse(_j(STACOMMU_VOD_HLS), url)
        if 'NEXTJSID' in url:
            if fatal:
                raise ExtractorError('no fixture: ' + url)
            return False
        if 'LOGINREQ' in url or 'NOFORMAT' in url:
            return FakeResponse(_j(STACOMMU_LOGIN_INFO), url)
        return FakeResponse(_j(STACOMMU_VOD_INFO), url)
    if url.startswith('https://www.stacommu.jp/videos/episodes/NEXTJSID'):
        return FakeResponse(STACOMMU_NEXTJS_PAGE, url)
    if url.startswith('https://api.stacommu.jp/v1/events/'):
        if ':watchArchive' in url:
            return FakeResponse(_j(STACOMMU_LIVE_HLS), url)
        return FakeResponse(_j(STACOMMU_LIVE_INFO), url)
    # theatercomplextown
    if url.startswith('https://api.theater-complex.town/v1/videoEpisodes/'):
        if ':watch' in url:
            return FakeResponse(_j(THEATER_VOD_HLS), url)
        return FakeResponse(_j(THEATER_VOD_INFO), url)
    if url.startswith('https://api.theater-complex.town/v1/events/'):
        if ':watchArchive' in url:
            return FakeResponse(_j(THEATER_PPV_HLS), url)
        return FakeResponse(_j(THEATER_PPV_INFO), url)
    # taptap
    if '/webapiv2/video-resource/v1/multi-get' in url:
        from urllib.parse import parse_qs, urlparse
        vid = parse_qs(urlparse(url).query)['video_ids'][0]
        return FakeResponse(_j(TAPTAP_VIDEOS[vid]), url)
    if url.startswith('https://www.taptap.cn/webapiv2/moment/v3/detail'):
        return FakeResponse(_j(TAPTAP_MOMENT), url)
    if url.startswith('https://www.taptap.cn/webapiv2/app/v4/detail'):
        return FakeResponse(_j(TAPTAP_APP), url)
    if url.startswith('https://www.taptap.io/webapiv2/i/app/v5/detail'):
        return FakeResponse(_j(TAPTAP_APP_INTL), url)
    if url.startswith('https://www.taptap.io/webapiv2/creation/post/v1/detail'):
        return FakeResponse(_j(TAPTAP_POST_INTL), url)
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
    import types as _types
    if isinstance(obj, PagedList):
        return [materialize(x) for x in obj]
    if isinstance(obj, (_types.GeneratorType, map)):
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
    from yt_dlp.extractor.japandiet import (
        SangiinIE, SangiinInstructionIE, ShugiinItvLiveIE,
        ShugiinItvLiveRoomIE, ShugiinItvVodIE)
    from yt_dlp.extractor.stacommu import (
        StacommuLiveIE, StacommuVODIE, TheaterComplexTownPPVIE,
        TheaterComplexTownVODIE)
    from yt_dlp.extractor.taptap import (
        TapTapAppIE, TapTapAppIntlIE, TapTapMomentIE, TapTapPostIntlIE)
    smuggled_room = smuggle_url(
        'https://www.shugiintv.go.jp/jp/index.php?room_id=room01',
        {'g': ('room01', ' 内閣<b>委員会</b> ')})
    return {
        'shugiin-live': (ShugiinItvLiveIE, 'https://www.shugiintv.go.jp/jp/index.php'),
        'shugiin-room': (ShugiinItvLiveRoomIE, 'https://www.shugiintv.go.jp/jp/index.php?room_id=room02'),
        'shugiin-room-smuggled': (ShugiinItvLiveRoomIE, smuggled_room),
        'shugiin-vod': (ShugiinItvVodIE, 'https://www.shugiintv.go.jp/jp/index.php?ex=VL&media_type=&deli_id=53846'),
        'shugiin-vod-fallback': (ShugiinItvVodIE, 'https://www.shugiintv.go.jp/en/index.php?ex=VL&media_type=&deli_id=99999'),
        'shugiin-vod-no-m3u8': (ShugiinItvVodIE, 'https://www.shugiintv.go.jp/jp/index.php?ex=VL&deli_id=11111'),
        'sangiin-instruction': (SangiinInstructionIE, 'https://www.webtv.sangiin.go.jp/webtv/index.php'),
        'sangiin': (SangiinIE, 'https://www.webtv.sangiin.go.jp/webtv/detail.php?sid=7052'),
        'sangiin-live': (SangiinIE, 'https://www.webtv.sangiin.go.jp/webtv/detail.php?sid=7076'),
        'stacommu-vod': (StacommuVODIE, 'https://www.stacommu.jp/videos/episodes/aXcVKjHyAENEjard61soZZ'),
        'stacommu-vod-nextjs': (StacommuVODIE, 'https://www.stacommu.jp/videos/episodes/NEXTJSID'),
        'stacommu-vod-login': (StacommuVODIE, 'https://www.stacommu.jp/videos/episodes/LOGINREQ'),
        'stacommu-vod-noformat': (StacommuVODIE, 'https://www.stacommu.jp/videos/episodes/NOFORMAT'),
        'stacommu-live': (StacommuLiveIE, 'https://www.stacommu.jp/live/d2FJ3zLnndegZJCAEzGM3m'),
        'theater-vod': (TheaterComplexTownVODIE, 'https://www.theater-complex.town/videos/episodes/hoxqidYNoAn7bP92DN6p78'),
        'theater-ppv': (TheaterComplexTownPPVIE, 'https://www.theater-complex.town/ppv/wytW3X7khrjJBUpKuV3jen'),
        'taptap-moment': (TapTapMomentIE, 'https://www.taptap.cn/moment/194618230982052443'),
        'taptap-app': (TapTapAppIE, 'https://www.taptap.cn/app/168332'),
        'taptap-app-intl': (TapTapAppIntlIE, 'https://www.taptap.io/app/233287'),
        'taptap-post-intl': (TapTapPostIntlIE, 'https://www.taptap.io/post/571785'),
    }[key]


def main():
    cases = sys.argv[1:] or None
    import inspect
    src = inspect.getsource(get_ie)
    keys = []
    for line in src.splitlines():
        m = re.match(r"\s+'([\w-]+)': \(", line)
        if m:
            keys.append(m.group(1))
    from yt_dlp.extractor.japandiet import ShugiinItvBaseIE
    from yt_dlp.extractor.stacommu import StacommuBaseIE
    for key in keys:
        if cases and key not in cases:
            continue
        cls, url = get_ie(key)
        ie = cls(FakeYDL())
        # reset class-level state (see docstring)
        ShugiinItvBaseIE._INDEX_ROOMS = None
        StacommuBaseIE._DEVICE_ID = '00000000-0000-4000-8000-000000000000'
        StacommuBaseIE._REAL_TOKEN = None
        StacommuBaseIE._TOKEN_EXPIRY = None
        try:
            info = ie._real_extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
