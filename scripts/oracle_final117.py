"""Oracle group117."""
import io, json, os, re, sys, types
from urllib.parse import parse_qs, urlencode, urlparse
sys.path.insert(0, os.path.expanduser('~/workspace/ytdlp-cpp'))
from yt_dlp.extractor.common import InfoExtractor
PAGES = {}
REQUEST_LOG = []
WARNINGS = []
class FakeResponse:
    def __init__(self, text, url, status=200, headers=None):
        from email.message import Message
        self._io = io.BytesIO(text.encode() if isinstance(text, str) else text)
        self.headers = Message()
        for k, v in (headers or {}).items():
            self.headers[k] = v
        self.url = url; self.status = status
        self.reason = 'OK' if status == 200 else 'Forbidden'
    def read(self, n=-1):
        return self._io.read(n)
    def close(self):
        pass
    def geturl(self):
        return self.url
    def get_header(self, name, default=None):
        return self.headers.get(name, default)
def _scrub(text):
    if not isinstance(text, str):
        return text
    text = re.sub(r'(token|api_key|authorization|password|sig|md|sessionKey)=[^&\s"\']+',
                  r'\1=PLACEHOLDER', text, flags=re.I)
    text = re.sub(r'Bearer \S+', 'Bearer <redacted>', text)
    return text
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
    if query:
        url += ('&' if '?' in url else '?') + urlencode(query, doseq=True)
    parsed = urlparse(url)
    base = f'{parsed.scheme}://{parsed.netloc}{parsed.path}'
    body = data.decode('utf-8', 'replace') if isinstance(data, (bytes, bytearray)) else data
    REQUEST_LOG.append({'url': _scrub(url), 'data': _scrub(body),
                        'headers': {k: _scrub(str(v)) for k, v in (headers or {}).items()}})
    if base in PAGES:
        return FakeResponse(PAGES[base], url)
    if fatal:
        from yt_dlp.utils import ExtractorError
        raise ExtractorError('no fixture: ' + base)
    return False
InfoExtractor._request_webpage = fake_request
class _CookieJar:
    def get_cookie_header(self, url):
        return ''
    def clear_session_cookies(self):
        pass
    def set_cookie(self, cookie):
        pass
    def clear(self, **kwargs):
        pass
class FakeYDL:
    def __init__(self, params=None):
        self.params = params or {}
        try:
            from yt_dlp.extractor import gen_extractors
            self._ies = {}
            for _cls in gen_extractors():
                _ie = _cls(self)
                self._ies[_ie.ie_key()] = _ie
        except Exception:
            self._ies = {}
        self.cookiejar = _CookieJar()
    def to_screen(self, *a, **k):
        pass
    def report_warning(self, msg, *a, **k):
        WARNINGS.append(_scrub(str(msg)))
    def write_debug(self, *a, **k):
        pass
    def deprecation_warning(self, *a, **k):
        pass
    class Styles:
        EMPHASIS = None
    def _format_err(self, text, *a, **k):
        return text
    def __getattr__(self, name):
        return lambda *a, **k: None
def materialize(obj):
    if isinstance(obj, (types.GeneratorType, map)):
        return [materialize(x) for x in obj]
    if isinstance(obj, dict):
        return {k: materialize(v) for k, v in obj.items() if not callable(v)}
    if isinstance(obj, (list, tuple)):
        return [materialize(x) for x in obj]
    if obj.__class__.__name__ in ('OnDemandPagedList', 'PagedList', 'InAdvancePagedList'):
        return [materialize(x) for x in obj.getslice()]
    return obj
def dump(obj):
    return _scrub(json.dumps(materialize(obj), indent=1, sort_keys=True,
                             ensure_ascii=False, default=str))
def run_cases(cases, matching):
    for name, (cls, url, params, setup) in cases.items():
        ie = cls(FakeYDL(params))
        REQUEST_LOG.clear(); WARNINGS.clear()
        try:
            suitable = cls.suitable(url)
        except Exception:
            suitable = 'n/a'
        print(f'=== {name} ({cls.__name__}) suitable={suitable}')
        try:
            if setup:
                setup(ie)
            print(dump(ie._real_extract(url)))
        except Exception as e:
            print(f'ERROR {type(e).__name__} expected={getattr(e, "expected", None)}: {_scrub(str(e))}')
        for req in REQUEST_LOG:
            print('REQ', req['url'], 'data=', req['data'], 'headers=', req['headers'])
    print('=== matching ===')
    for cls, url in matching:
        try:
            print(cls.__name__, cls.suitable(url), url)
        except Exception as e:
            print(cls.__name__, 'n/a', url)
from yt_dlp.extractor.lecturio import LecturioIE, LecturioCourseIE, LecturioDeCourseIE
from yt_dlp.extractor.generic import GenericIE
from yt_dlp.extractor.kaltura import KalturaIE
from yt_dlp.extractor.odnoklassniki import OdnoklassnikiIE
from yt_dlp.extractor.reddit import RedditIE
from yt_dlp.extractor.rtp import RTPIE
from yt_dlp.extractor.slideslive import SlidesLiveIE
from yt_dlp.extractor.stageplus import StagePlusVODConcertIE
from yt_dlp.extractor.thechosen import TheChosenGroupIE
from yt_dlp.extractor.tumblr import TumblrIE
from yt_dlp.extractor.go import GoIE
from yt_dlp.extractor.goplay import GoPlayIE
from yt_dlp.extractor.youtube._tab import YoutubePlaylistIE
PAGES.update({
 'https://app.lecturio.com/api/en/latest/html5/lecture/lecture1.json':
  '{"title":" Lec Title ","productId":"prod_999","content":{"media":[{"file":"https://cdn.example.com/v.mp4","label":"720p (hd)","fileSize":2000},{"file":"https://cdn.example.com/v.smil","label":"smil"}]},"captions":[{"url":"https://cdn.example.com/en_cc.vtt","languageCode":"English","translatedCode":"English"}]}',
 'https://www.reddit.com/r/test/comments/abc123/.json':
  '[{"data":{"children":[{"data":{"url":"https://example.com/video","title":"Post Title","author":"user1","subreddit":"test","ups":10,"downs":1,"num_comments":2,"created_utc":1700000000,"over_18":false}}]}}]',
 'http://cdnapi.kaltura.com/api_v3/service/multirequest':
  '[{"ks":"PLACEHOLDER"},{"objects":[{"name":"K Title","dataUrl":"https://cdn.example.com/serveFlavor","description":"d","thumbnailUrl":"https://cdn.example.com/t.jpg","duration":60,"createdAt":1700000000,"userId":"u1","plays":5}]},[{"status":2,"fileExt":"mp4","id":"f1","bitrate":800,"frameRate":30,"size":1024,"containerFormat":"mp4","videoCodecId":"avc1","height":360,"width":640,"isOriginal":false}],{"objects":[]}]',
 'https://example.com/page':
  '<html><head><title>Page T</title><meta property="og:video" content="https://cdn.example.com/og.mp4"></head><body>x</body></html>',
})
CASES = {
 'lecturio': (LecturioIE, 'https://app.lecturio.com/course/lecture1.lecture', {}, None),
 'reddit-external': (RedditIE, 'https://www.reddit.com/r/test/comments/abc123/title/', {}, None),
 'kaltura': (KalturaIE, 'kaltura:12345:0_abc123', {}, None),
 'generic-embed': (GenericIE, 'https://example.com/page', {}, None),
 'yt-playlist': (YoutubePlaylistIE, 'https://www.youtube.com/playlist?list=PL1234567890abcdefghij', {}, None),
}
MATCHING = [
 (LecturioIE, 'https://app.lecturio.com/course/lecture1.lecture'),
 (LecturioCourseIE, 'https://app.lecturio.com/course/course1.course'),
 (LecturioDeCourseIE, 'https://www.lecturio.de/kurs/kurs1.kurs'),
 (KalturaIE, 'kaltura:12345:0_abc123'),
 (OdnoklassnikiIE, 'https://ok.ru/video/12345'),
 (RedditIE, 'https://www.reddit.com/r/test/comments/abc123/title/'),
 (RTPIE, 'https://www.rtp.pt/play/programa/p1234/e5678'),
 (SlidesLiveIE, 'https://slideslive.com/38925850'),
 (StagePlusVODConcertIE, 'https://www.stage-plus.com/video/vod_concert_abc'),
 (TheChosenGroupIE, 'https://watch.thechosen.tv/group/123'),
 (TumblrIE, 'https://blog.tumblr.com/post/12345'),
 (GoIE, 'https://abc.com/video/12345678-1234-1234-1234-123456789012'),
 (GoPlayIE, 'https://www.play.tv/video/episode1'),
 (YoutubePlaylistIE, 'https://www.youtube.com/playlist?list=PL1234567890abcdefghij'),
 (GenericIE, 'https://example.com/anything'),
]
if __name__ == '__main__':
    run_cases(CASES, MATCHING)
