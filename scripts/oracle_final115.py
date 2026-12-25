"""Oracle group115."""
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
from yt_dlp.extractor.rtvcplay import RTVCPlayIE, RTVCPlayEmbedIE, RTVCKalturaIE
from yt_dlp.extractor.redbee import ParliamentLiveUKIE, RTBFIE
from yt_dlp.extractor.roosterteeth import RoosterTeethIE, RoosterTeethSeriesIE
from yt_dlp.extractor.spwn import SPWNIE, SPWNCrewIE
from yt_dlp.extractor.teachable import TeachableIE, TeachableCourseIE
from yt_dlp.extractor.teamcoco import TeamcocoIE, ConanClassicIE
from yt_dlp.extractor.wrestleuniverse import WrestleUniverseVODIE, WrestleUniversePPVIE
from yt_dlp.extractor.anvato import AnvatoIE
from yt_dlp.extractor.common import UnsupportedURLIE
from yt_dlp.extractor.daum import DaumListIE
PAGES.update({
 'https://www.rtvcplay.co/embed/ep-1':
  '<html><script>var config = {"sources":[{"url":"https://cdn.example.com/v.mp4","mimetype":"video/mp4"}],"rtvcplay":{"assetid":"a1"}};</script></html>',
 'https://cms.rtvcplay.co/api/v1/video/asset-id/a1':
  '{"title":"Embed Title","description":"d","image":[{"thumbnail":{"path":"https://cdn.example.com/t.jpg"}}]}',
 'https://teamcoco.com/video/clip1':
  '<html><script id="__NEXT_DATA__" type="application/json">{"props":{"pageProps":{"pageData":{"blocks":[{"name":"video-player","props":{"title":"Coco Title","image":"/img.jpg?id=vid9","src":[{"label":"hd","src":"https://cdn.example.com/hd.mp4","type":"video/mp4"}]}}]}}}}</script></html>',
 'https://example.com/courses/c1':
  '<html><h1 class="course-title">Course T</h1><ul><li class="section-item"><i class="fa-youtube-play"></i><a href="/courses/c1/lectures/111"><span class="lecture-name">Lec 1</span></a></li></ul></html>',
})
CASES = {
 'rtvc-embed': (RTVCPlayEmbedIE, 'https://www.rtvcplay.co/embed/ep-1', {}, None),
 'teamcoco': (TeamcocoIE, 'https://teamcoco.com/video/clip1', {}, None),
 'teachable-course': (TeachableCourseIE, 'teachable:https://example.com/courses/c1', {}, lambda ie: setattr(ie, '_logged_in', True)),
}
MATCHING = [
 (RTVCPlayIE, 'https://www.rtvcplay.co/series/show/ep-1'),
 (RTVCPlayEmbedIE, 'https://www.rtvcplay.co/embed/ep-1'),
 (RTVCKalturaIE, 'https://media.rtvc.gov.co/kalturartvc/chan1'),
 (ParliamentLiveUKIE, 'https://www.parliamentlive.tv/Event/Index/12345678-1234-1234-1234-123456789012'),
 (RTBFIE, 'https://www.rtbf.be/auvio/detail?id=12345'),
 (RoosterTeethIE, 'https://roosterteeth.com/watch/ep1'),
 (RoosterTeethSeriesIE, 'https://roosterteeth.com/series/show1'),
 (SPWNIE, 'https://spwn.jp/events/ev1?vid=v1'),
 (SPWNCrewIE, 'https://crew.spwn.jp/brand1/contents/st1'),
 (TeachableIE, 'teachable:https://example.com/courses/c1/lectures/123'),
 (TeachableCourseIE, 'teachable:https://example.com/courses/c1'),
 (TeamcocoIE, 'https://teamcoco.com/video/clip1'),
 (ConanClassicIE, 'https://conanclassic.com/video/clip1'),
 (WrestleUniverseVODIE, 'https://www.wrestle-universe.com/en/videos/v1'),
 (WrestleUniversePPVIE, 'https://www.wrestle-universe.com/en/lives/p1'),
 (AnvatoIE, 'anvato:accesskey:12345'),
]
if __name__ == '__main__':
    run_cases(CASES, MATCHING)
    print('UnsupportedURL suitable', UnsupportedURLIE.suitable('https://example.com/x'),
          'enabled', UnsupportedURLIE._ENABLED)
    print('DaumList valid_url', DaumListIE._VALID_URL)
