"""Oracle for group43: run Python extractors on the C++ test fixtures.
Fixtures are parsed out of tests/test_extractors_group43.cpp so both
sides see identical canned pages. No real site is contacted.
Usage: python3 cpp/scripts/oracle_group43.py [case ...]
"""
import io, json, re, sys
from pathlib import Path
sys.path.insert(0, '/home/hatch/workspace/yt-dlp-cpp/yt-dlp-src')
sys.path.insert(0, '/home/hatch/workspace/yt-dlp-cpp/yt-dlp-src/test')
from test.helper import FakeYDL
from yt_dlp.extractor.common import InfoExtractor
from yt_dlp.utils import PagedList

TEST = Path(__file__).parent.parent / 'tests/test_extractors_group43.cpp'
src = TEST.read_text()
M3U8 = re.search(r'kM3u8 = R"G43\((.*?)\)G43"', src, re.S).group(1)
FIXTURES = []
for prefix, body in re.findall(r'if \(sw\(url, "([^"]+)"\)\)\s*\n\s*return R\(R"\((.*?)\)"\);', src, re.S):
    FIXTURES.append((prefix, body))

class FakeResponse:
    def __init__(self, text, url):
        from email.message import Message
        self._io = io.BytesIO(text.encode())
        self.headers = Message(); self.url = url; self.status = 200
    def read(self, n=-1): return self._io.read(n)
    def close(self): pass
    def geturl(self): return self.url

def fake_request(self, url_or_request, video_id, note=None, errnote=None,
                 fatal=True, data=None, headers=None, query=None, extensions=None, **kw):
    url = url_or_request if isinstance(url_or_request, str) else getattr(url_or_request, 'full_url', str(url_or_request))
    if query:
        from urllib.parse import urlencode
        url += ('&' if '?' in url else '?') + urlencode(query, doseq=True)
    for prefix, body in FIXTURES:
        if url.startswith(prefix):
            return FakeResponse(body, url)
    if 'medici.tv/en/' in url:
        return FakeResponse('<html></html>', url)
    if '.m3u8' in url:
        return FakeResponse(M3U8, url)
    raise Exception(f'no fixture for {url}')

InfoExtractor._request_webpage = fake_request

def materialize(obj):
    if isinstance(obj, PagedList): return [materialize(x) for x in obj]
    if isinstance(obj, dict): return {k: materialize(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)): return [materialize(x) for x in obj]
    return obj

def get_ie(key):
    from yt_dlp.extractor.indavideo import IndavideoEmbedIE
    from yt_dlp.extractor.nfhsnetwork import NFHSNetworkIE
    from yt_dlp.extractor.lefigaro import LeFigaroVideoEmbedIE, LeFigaroVideoSectionIE
    from yt_dlp.extractor.mdr import MDRIE
    from yt_dlp.extractor.libraryofcongress import LibraryOfCongressIE
    from yt_dlp.extractor.olympics import OlympicsReplayIE
    from yt_dlp.extractor.kakao import KakaoIE
    from yt_dlp.extractor.medici import MediciIE
    return {
        'indavideo': (IndavideoEmbedIE, 'https://indavideo.hu/player/video/1bdc3c6d80/'),
        'nfhsnetwork': (NFHSNetworkIE, 'https://www.nfhsnetwork.com/events/test/gam123'),
        'lefigaroembed': (LeFigaroVideoEmbedIE, 'https://video.lefigaro.fr/embed/x/abc'),
        'lefigarosection': (LeFigaroVideoSectionIE, 'https://video.lefigaro.fr/figaro/section1'),
        'mdr': (MDRIE, 'https://www.mdr.de/nachrichten/video-123.html'),
        'loc': (LibraryOfCongressIE, 'https://www.loc.gov/item/12345'),
        'olympics': (OlympicsReplayIE, 'https://www.olympics.com/en/replay/test-video'),
        'kakao': (KakaoIE, 'https://tv.kakao.com/channel/1/cliplink/12345'),
        'medici': (MediciIE, 'https://www.medici.tv/en/concert/abc'),
    }[key]

def main():
    cases = sys.argv[1:] or ['indavideo', 'nfhsnetwork', 'lefigaroembed', 'lefigarosection',
                              'mdr', 'loc', 'olympics', 'kakao', 'medici']
    for key in cases:
        cls, url = get_ie(key)
        ie = cls(FakeYDL())
        try:
            info = ie.extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(json.dumps(materialize(info), indent=1, sort_keys=True, ensure_ascii=False, default=str))

if __name__ == '__main__':
    main()
