"""Oracle for the C++ group57 port: run Python yt-dlp's real
pornhub / instagram / vk extractors on the same fixtures the
C++ tests embed, and dump JSON.

Usage: PYTHONPATH=~/workspace/ytdlp-cpp python3 cpp/scripts/oracle_group57.py [case ...]

No real site is contacted: InfoExtractor._request_webpage is replaced
by the fixture router. Login/cookie/impersonation state is preset to
placeholders, mirroring the C++ port (which has no login, cookie jar
or impersonation machinery): Instagram gets a placeholder LSD token,
a placeholder csrftoken cookie (no sessionid, so logged-out) and
_can_impersonate=True. Hardcoded app ids in the upstream modules are
never printed; the router ignores their values.
"""
import io
import json
import os
import sys

sys.path.insert(0, os.path.expanduser('~/workspace/ytdlp-cpp'))
from yt_dlp.extractor.common import InfoExtractor
from yt_dlp.networking.exceptions import HTTPError
from yt_dlp.utils import ExtractorError

M3U8_MASTER = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,CODECS="avc1.4d401e,mp4a.40.2"
low.m3u8
#EXT-X-STREAM-INF:BANDWIDTH=2500000,RESOLUTION=1280x720,CODECS="avc1.64001f,mp4a.40.2"
high.m3u8
"""

MPD = """<?xml version="1.0"?>
<MPD xmlns="urn:mpeg:dash:schema:mpd:2011" mediaPresentationDuration="PT60S" type="static">
  <Period id="p0" duration="PT60S">
    <AdaptationSet mimeType="video/mp4" contentType="video">
      <SegmentTemplate timescale="1" duration="6" media="seg-$Number$.m4s" initialization="init-$Bandwidth$.m4s"/>
      <Representation id="v720" bandwidth="2500000" width="1280" height="720" codecs="avc1.64001f" frameRate="30"/>
      <Representation id="v360" bandwidth="800000" width="640" height="360" codecs="avc1.4d401e"/>
    </AdaptationSet>
  </Period>
</MPD>
"""


def _j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- pornhub ----
PH_VIDEO_PAGE = """<html><head>
<meta name="twitter:title" content="PH Title &amp; More">
<script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", "name": "LD Title", "description": "LD description", "uploadDate": "2023-01-02T03:04:05Z", "duration": "PT6M1S", "author": {"@type": "Person", "name": "LD Author"}, "thumbnailUrl": "https://cdn.example.com/ph/ld-thumb.jpg", "interactionStatistic": [{"@type": "InteractionCounter", "interactionType": "https://schema.org/LikeAction", "userInteractionCount": 111}, {"@type": "InteractionCounter", "interactionType": "https://schema.org/WatchAction", "userInteractionCount": 222}]}</script>
</head><body>
<script>var flashvars_123 = {"closedCaptionsFile": "https://cdn.example.com/ph/en.srt", "image_url": "https://cdn.example.com/ph/thumb.jpg", "video_duration": "361", "mediaDefinitions": [{"videoUrl": "https://cdn.example.com/ph/202301/02/video_720p_2000K.mp4", "quality": "720"}, {"videoUrl": "https://www.pornhub.com/video/get_media?s=abc", "quality": 0}, {"videoUrl": "https://cdn.example.com/ph/master.m3u8", "quality": null}, {"videoUrl": "https://cdn.example.com/ph/202301/02/video_720p_2000K.mp4", "quality": "720"}, {"videoUrl": 123}, {"quality": 360}]};</script>
<script>var MODEL_PROFILE = {"username": "modeluser", "modelProfileLink": "/model/modeluser"};</script>
<div>From:&nbsp; <a href="/users/alice">Alice &amp; Bob</a></div>
<span class="count">1,234,567</span> Views
<span class="votesUp">12,345</span>
<span class="votesDown" data-rating="678"></span>
All Comments <span>(1,234)</span>
<a data-label="tag" href="/video?search=one">Tag <b>One</b></a>
<a data-label="tag" href="/video?search=two">Tag Two</a>
<a data-label="category" href="/categories/cat">Category One</a>
<a data-label="pornstar" href="/pornstar/star">Star One</a>
<a class="downloadBtn" href="https://cdn.example.com/ph/dl_360p_500K.mp4">Download</a>
</body></html>"""
PH_GET_MEDIA = [
    {'videoUrl': 'https://cdn.example.com/ph/get_480p_1000K.mp4', 'quality': '480'},
    {'videoUrl': 'not a url', 'quality': 240},
    {'videoUrl': 'https://cdn.example.com/ph/manifest.mpd', 'quality': None},
]
PH_REMOVED_PAGE = """<html><body>
<div class="removed userMessageSection">This video has been
removed by the uploader.</div>
</body></html>"""
PH_GEO_PAGE = """<html><body><div class="geoBlocked">blocked</div>
<p>This content is unavailable in your country</p></body></html>"""
PH_JSVARS_PAGE = """<html><head><h1 class="title">JS <b>Title</b></h1></head><body>
<script>var media_1 = "https://cdn.example.com/ph/" + /*x*/ "concat_480p_900K.mp4"; var quality_2 = 'https://cdn.example.com/ph/js2_360p_500K.mp4'; var qualityItems_3 = [{"url": "https://cdn.example.com/ph/qi_720p_2000K.mp4"}, {"url": "https://cdn.example.com/ph/js2_360p_500K.mp4"}]; var other_4 = "https://cdn.example.com/ph/ignored.mp4";
</script>
<a class="downloadBtn extra" href="https://cdn.example.com/ph/dl2.mp4">Download</a>
</body></html>"""
PH_TV_PC_PAGE = """<html><head><h1 class="title">TV Title</h1></head><body>no formats here</body></html>"""
PH_TV_PAGE = """<html><body><script>var mediastring="https://cdn.example.com/ph/tv_360p_500K.mp4";</script></body></html>"""
PH_LOCKED_PAGE = """<html><head><h1 class="title">Locked Title</h1></head><body><div id="lockedPlayer"></div></body></html>"""


def ph_list_page(entries, has_more=False):
    items = '\n'.join(
        f'<a href="view_video.php?viewkey={vid}" title="{title}">x</a>'
        for vid, title in entries)
    more = '<li class="page_next"><a href="?page=2">next</a></li>' if has_more else ''
    return (f'<html><body><a href="view_video.php?viewkey=dropdown1" title="Dropdown">d</a>'
            f'<div class="container main">{items}{more}</div></body></html>')


PH_PAGED_1 = ph_list_page([('abc123', 'Title A'), ('def456', 'Title B'),
                           ('abc123', 'Title A')], has_more=True)
PH_PAGED_2 = ph_list_page([('ghi789', 'Title C')])
PH_FALLBACK_PAGE = ph_list_page([('fb123', 'Fallback Title')])
PH_BREAK_1 = ph_list_page([('brk123', 'Break Title')], has_more=True)
PH_UPLOAD_PAGE = ph_list_page([('up123', 'Upload Title')])
PH_PLAYLIST_PAGE = ('<html><body><script>var playlistId = "pl123"; '
                    'var itemsCount = 50 || 0; var token = "tok123";</script>'
                    + ph_list_page([('pl111', 'Playlist One'),
                                    ('pl222', 'Playlist Two')]) + '</body></html>')
PH_PLAYLIST_CHUNK = ph_list_page([('pl333', 'Playlist Three')])

# ---- instagram ----
IG_PRODUCT = {
    'pk': 1234567890123456,
    'title': 'Product Title',
    'caption': {'text': 'Caption text'},
    'user': {'username': 'alice', 'pk': 999, 'full_name': 'Alice A'},
    'taken_at': 1700000000,
    'view_count': 1000, 'like_count': 200, 'comment_count': 30,
    'video_duration': 12.5,
    'video_codec': 'avc1.64001f', 'has_audio': False,
    'video_versions': [
        {'url': 'https://cdn.example.com/ig/v720.mp4', 'width': 1280,
         'height': 720, 'id': 'v720', 'type': 101},
        {'url': 'https://cdn.example.com/ig/v360.mp4', 'width': '640',
         'height': 360, 'type': 102},
        {'url': 'not a url', 'width': 1, 'height': 1, 'id': 'bad'},
    ],
    'image_versions2': {'candidates': [
        {'url': 'https://cdn.example.com/ig/thumb1.jpg', 'width': 640, 'height': 640},
        {'url': 'https://cdn.example.com/ig/thumb2.jpg', 'width': 320, 'height': '320'},
    ]},
    'video_dash_manifest': MPD,
}
IG_MEDIA = {
    'if_not_gated_logged_out': IG_PRODUCT,
    'comments_connection': {'edges': [
        {'node': {'user': {'username': 'commenter', 'pk': 111}, 'pk': '222',
                  'text': 'Nice video', 'created_at': 1700000001,
                  'comment_like_count': 5}},
        {'node': {'user': {'username': 'bad'}, 'pk': '333', 'text': None}},
    ]},
}
IG_GRAPHQL_POST = {'data': {'xig_polaris_media': IG_MEDIA}}
IG_CAROUSEL_PRODUCT = {
    'pk': 987654321098765,
    'caption': {'text': 'Carousel caption'},
    'user': {'username': 'carol', 'pk': 555, 'full_name': 'Carol C'},
    'taken_at': 1700001000,
    'carousel_media': [
        {'pk': 111111111111111, 'video_duration': 5.5,
         'video_versions': [{'url': 'https://cdn.example.com/ig/c1.mp4',
                             'width': 640, 'height': 640, 'id': 'c1'}],
         'image_versions2': {'candidates': [
             {'url': 'https://cdn.example.com/ig/c1.jpg', 'width': 640, 'height': 640}]}},
        {'pk': 222222222222222, 'video_duration': 6.5,
         'video_versions': [{'url': 'https://cdn.example.com/ig/c2.mp4',
                             'width': 640, 'height': 640, 'id': 'c2'}],
         'image_versions2': {'candidates': []}},
    ],
}
IG_GRAPHQL_CAROUSEL = {'data': {'xig_polaris_media': {
    'if_not_gated_logged_out': IG_CAROUSEL_PRODUCT,
    'comments_connection': {'edges': [
        {'node': {'user': {'username': 'fan', 'pk': 777}, 'pk': '888',
                  'text': 'Carousel comment', 'created_at': 1700001001,
                  'comment_like_count': 2}},
    ]},
}}}
IG_GRAPHQL_EMPTY = {'data': {'xig_polaris_media': {}}}
IG_API_OK = {'status': 'ok'}
IG_API_RESTRICTED = {'title': 'Restricted Video', 'description': 'Age restricted'}
IG_NOFORMATS_PRODUCT = {
    'pk': 333333333333333,
    'user': {'username': 'novid', 'pk': 444, 'full_name': 'No Vid'},
    'caption': {'text': 'photo only'},
    'image_versions2': {'candidates': [
        {'url': 'https://cdn.example.com/ig/photo.jpg', 'width': 640, 'height': 640}]},
}
IG_GRAPHQL_NOFORMATS = {'data': {'xig_polaris_media': {
    'if_not_gated_logged_out': IG_NOFORMATS_PRODUCT}}}
_IG_SJS_INNER = {'__bbox': {'result': {'data': {'xig_polaris_media': IG_MEDIA}}}}
IG_SJS_PAGE = ('<html><body><script data-sjs>' + _j({'require': [[[{
    '__bbox': {'require': [0, ['RelayPrefetchedStreamCache',
                               [0, _IG_SJS_INNER]]]}}]]]}) +
               '</script></body></html>')
IG_EMPTY_PAGE = '<html><body>no data here</body></html>'


def ig_node(shortcode, **kw):
    node = {
        '__typename': 'GraphVideo', 'shortcode': shortcode,
        'title': f'Node {shortcode}',
        'edge_media_to_caption': {'edges': [{'node': {'text': f'Caption {shortcode}'}}]},
        'display_url': f'https://cdn.example.com/ig/{shortcode}.jpg',
        'video_duration': 9.5, 'taken_at_timestamp': 1700002000,
        'video_view_count': 500,
        'comments': {'count': 7}, 'likes': {'count': 70},
        'dimensions': {'width': 640, 'height': 360},
    }
    node.update(kw)
    return node


IG_USER_PAGE = ('<html><body><script>window._sharedData = ' + _j({
    'config': {'csrf_token': 'csrf-placeholder'}, 'rhx_gis': 'gisabc',
    'entry_data': {'ProfilePage': [{'graphql': {'user': {'id': '999'}}}]},
}) + ';\n</script></body></html>')
IG_TAG_PAGE = ('<html><body><script>window._sharedData = ' + _j({
    'config': {'csrf_token': 'csrf-placeholder'}, 'rhx_gis': 'gisabc',
    'entry_data': {'TagPage': [{'graphql': {'hashtag': {'name': 'lolcats'}}}]},
}) + ';\n</script></body></html>')
IG_USER_PAGE1 = {'data': {'user': {'edge_owner_to_timeline_media': {
    'edges': [
        {'node': ig_node('VID1aaa')},
        {'node': {'__typename': 'GraphImage', 'shortcode': 'IMG1aaa',
                  'is_video': False}},
        {'node': ig_node('VID2bbb', __typename='GraphSidecar', is_video=True,
                         title=None)},
    ],
    'page_info': {'has_next_page': True, 'end_cursor': 'cursor1'},
}}}}
IG_USER_PAGE2 = {'data': {'user': {'edge_owner_to_timeline_media': {
    'edges': [{'node': ig_node('VID3ccc')}],
    'page_info': {'has_next_page': False, 'end_cursor': None},
}}}}
IG_TAG_RESULT = {'data': {'hashtag': {'edge_hashtag_to_media': {
    'edges': [{'node': ig_node('TAG1aaa')}],
    'page_info': {'has_next_page': False, 'end_cursor': None},
}}}}

IG_STORY_PAGE = '<html><body><script>{"user": {"pk": "999", "username": "alice"}}</script></body></html>'
IG_STORY_NOUSER_PAGE = '<html><body>login wall</body></html>'


def ig_story_item(pk, url):
    return {
        'pk': pk, 'video_duration': 4.5,
        'user': {'username': 'alice', 'pk': 999, 'full_name': 'Alice A'},
        'taken_at': 1700003000,
        'video_versions': [{'url': url, 'width': 720, 'height': 1280, 'id': 's1'}],
        'image_versions2': {'candidates': [
            {'url': 'https://cdn.example.com/ig/story.jpg', 'width': 720, 'height': 1280}]},
    }


IG_STORY_REELS = {'reels': {'999': {
    'user': {'pk': '999', 'username': 'alice', 'full_name': 'Alice A'},
    'items': [ig_story_item(444444444444444, 'https://cdn.example.com/ig/story1.mp4'),
              ig_story_item(555555555555555, 'https://cdn.example.com/ig/story2.mp4')],
}}}
IG_HIGHLIGHT_REELS = {'reels': {'highlight:18090946048123978': {
    'title': 'Rare',
    'user': {'pk': '999', 'username': 'alice', 'full_name': 'Alice A'},
    'items': [ig_story_item(666666666666666, 'https://cdn.example.com/ig/hl1.mp4')],
}}}

# ---- vk ----
VK_INFO_PAGE = """<html><body>
<div class="mv_info_date">12 Feb 2013</div>
<div class="mv_views_count">1,234 views</div>
</body></html>"""
VK_DATA = {
    'md_title': 'VK &amp; Title',
    'description': '<p>VK <b>description</b></p>',
    'jpg': 'https://cdn.example.com/vk/thumb.jpg',
    'md_author': 'VK Author', 'author_id': -12345,
    'duration': 195, 'date': 1360627200, 'live': 0,
    'url720': 'https://cdn.example.com/vk/v720.mp4',
    'url360': 'https://cdn.example.com/vk/v360.mp4',
    'cache480': 'https://cdn.example.com/vk/c480.mp4',
    'extra_data': 'https://cdn.example.com/vk/extra.mp4',
    'hls': 'https://cdn.example.com/vk/master.m3u8',
    'hls_live_playback': 'https://cdn.example.com/vk/live.m3u8',
    'dash': 'https://cdn.example.com/vk/manifest.mpd',
    'dash_uni': 'https://cdn.example.com/vk/uni.mpd',
    'rtmp': 'rtmp://cdn.example.com/vk/stream',
    'urlbad': 'not a url',
    'subs': [
        {'lang': 'en', 'title': 'en.srt', 'url': 'https://cdn.example.com/vk/en.srt'},
        {'title': 'subs.vtt', 'url': 'https://cdn.example.com/vk/subs.vtt'},
    ],
    'time_codes': [
        {'time': 0, 'text': 'Intro &amp; start'},
        {'time': 'bad', 'text': 'Skipped'},
        {'time': 60, 'text': 'Chapter Two'},
    ],
}
VK_PAYLOAD = {'payload': ['0', [0, VK_INFO_PAGE, {
    'mvData': {'title': 'MV Title', 'desc': '<p>MV description</p>',
               'duration': 200, 'likes': 321, 'commcount': 45},
    'player': {'params': [VK_DATA]},
}]]}
VK_EMBED_PAGE = ('<html><body><script>var playerParams = ' +
                 _j({'params': [VK_DATA]}) + ';\n</script>' + VK_INFO_PAGE + '</body></html>')
VK_COPYRIGHT_PAGE = ('<html><body><div>>The video 123 was removed from public '
                     'access by request of the copyright holder.<</div></body></html>')
VK_YOUTUBE_PAGE = ('<html><body><iframe src="https://www.youtube.com/embed/'
                   'YE7VzlLtp-4"></iframe></body></html>')
VK_RUTUBE_PAGE = ('<html><body><iframe src="//rutube.ru/video/embed/'
                  'abc123def"></iframe></body></html>')


def vk_embed_payload(page):
    return {'payload': ['0', [0, page, {'mvData': {}, 'player': {'params': [VK_DATA]}}]]}


VK_USER_PAGE = ('<html><body><script>var newCur = {"oid": -17892518};</script>'
                '<div class="VideoInfoPanel__title">Channel <b>Title</b></div></body></html>')
VK_PLAYLIST_PAGE = ('<html><body><div class="VideoInfoPanel__title">Playlist Title</div>'
                    '</body></html>')
VK_CHALLENGE_PAGE = ('<html><body><script>var salt = (function() '
                     '{ return "s3cr3t"; })(); var hash = "x";</script></body></html>')
VK_VIDEOS_1 = {'payload': ['0', [{'all': {
    'count': 2, 'total': 3,
    'list': [[-17892518, 111], [-17892518, 222]]}}]]}
VK_VIDEOS_2 = {'payload': ['0', [{'all': {
    'count': 1, 'total': 3, 'list': [[-17892518, 333]]}}]]}
VK_PLAYLIST_VIDEOS = {'payload': ['0', [{'playlist_426': {
    'count': 2, 'total': 2,
    'list': [[-204353299, 444], [-204353299, 555]]}}]]}
VK_WALL_PAGE = ('<html><body>'
                '<div class="PostHeaderTitle__authorName">Wall <b>Author</b></div>'
                '<div data-audio="{&quot;id&quot;: 111, &quot;owner_id&quot;: 222, '
                '&quot;url&quot;: &quot;https://cdn.example.com/vk/audio.m4a&quot;, '
                '&quot;title&quot;: &quot;Song &amp; Dance&quot;, '
                '&quot;artist&quot;: &quot;The Artist&quot;, &quot;duration&quot;: 370, '
                '&quot;coverUrl&quot;: &quot;https://cdn.example.com/vk/cover1.jpg,'
                'https://cdn.example.com/vk/cover2.jpg&quot;}"></div>'
                '<div id="wl_post_body"><a href="/video-123_456">video</a></div>'
                '<div class="wall_post_text">Wall <b>post</b> text</div>'
                '</body></html>')
VK_WALL_PAYLOAD = {'payload': ['0', [0, VK_WALL_PAGE]]}

VKPLAY_RECORD = {
    'id': 'f5e6e3b5-dc52-4d14-965d-0680dd2882da',
    'title': 'Record Title', 'startTime': 1683461378,
    'previewUrl': 'https://cdn.example.com/vkplay/preview.jpg',
    'count': {'views': 1000, 'likes': 50, 'viewers': 5},
    'category': {'title': 'Atomic Heart'},
    'user': {'nick': 'ZitsmanN', 'id': 13159830},
    'duration': 10608, 'isOnline': False,
    'data': [{'playerUrls': [
        {'url': 'https://cdn.example.com/vkplay/master.m3u8', 'type': 'hls'},
        {'url': 'https://cdn.example.com/vkplay/full.mp4', 'type': 'full_hd'},
        {'url': 'https://cdn.example.com/vkplay/manifest.mpd', 'type': 'dash'},
        {'url': 'https://cdn.example.com/vkplay/live.mpd', 'type': 'live_dash'},
        {'url': 'not a url', 'type': 'low'},
    ]}],
}
VKPLAY_RECORD_API = {'data': {'record': VKPLAY_RECORD}}
VKPLAY_INITIAL_PAGE = ('<html><body><script id="initial-state">' + _j({
    'record': {'currentRecord': {'data': VKPLAY_RECORD}}}) + '</script></body></html>')
VKPLAY_LIVE = {
    'id': 'f02c321e-427b-408d-b12f-ae34e53e0ea2',
    'title': 'Live Title', 'startTime': 1687209962,
    'previewUrl': 'https://cdn.example.com/vkplay/live.jpg',
    'count': {'views': 2000, 'likes': 60, 'viewers': 42},
    'category': {'title': 'EVE Online'},
    'blog': {'owner': {'nick': 'Bayda', 'id': 12279401}},
    'isOnline': True,
    'data': [{'playerUrls': [
        {'url': 'https://cdn.example.com/vkplay/live.m3u8', 'type': 'live_hls'},
        {'url': 'https://cdn.example.com/vkplay/medium.mp4', 'type': 'medium'},
    ]}],
}
VKPLAY_NOTLIVE = {
    'id': 'notlive-id', 'title': 'Offline', 'isOnline': False,
    'user': {'nick': 'OfflineUser', 'id': 1},
    'data': [{'playerUrls': []}],
}


class FakeResponse:
    def __init__(self, content, url):
        self._content = content.encode('utf-8') if isinstance(content, str) else content
        self.url = url
        self.headers = {}
        self._io = io.BytesIO(self._content)

    def read(self, n=-1):
        return self._io.read(n)

    def close(self):
        pass

    def geturl(self):
        return self.url


# Router state: per-case counters (pc/tv, challenge, GIS retry).
STATE = {}


def _http_error(status, url):
    from yt_dlp.networking import Response
    return ExtractorError(f'HTTP Error {status}', cause=HTTPError(
        Response(io.BytesIO(b''), url, {}, status=status)))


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

    def fail(status=404):
        if fatal:
            raise _http_error(status, url)
        return False

    # pornhub
    if 'pornhub.com/view_video.php' in url:
        if 'viewkey=ph123abc' in url:
            return FakeResponse(PH_VIDEO_PAGE, url)
        if 'viewkey=removed1' in url:
            return FakeResponse(PH_REMOVED_PAGE, url)
        if 'viewkey=geo123' in url:
            return FakeResponse(PH_GEO_PAGE, url)
        if 'viewkey=js123' in url:
            return FakeResponse(PH_JSVARS_PAGE, url)
        if 'viewkey=tv123' in url:
            n = STATE.get('tv123', 0)
            STATE['tv123'] = n + 1
            return FakeResponse(PH_TV_PC_PAGE if n == 0 else PH_TV_PAGE, url)
        if 'viewkey=locked1' in url:
            return FakeResponse(PH_LOCKED_PAGE, url)
    if url.startswith('https://www.pornhub.com/video/get_media'):
        return FakeResponse(_j(PH_GET_MEDIA), url)
    if url.startswith('https://cdn.example.com/ph/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/ph/manifest.mpd'):
        return FakeResponse(MPD, url)
    if 'pornhub.com/model/pageduser/videos' in url:
        return FakeResponse(PH_PAGED_2 if 'page=2' in url else PH_PAGED_1, url)
    if 'pornhub.com/model/fallback/videos' in url:
        return fail(404)
    if 'pornhub.com/model/fallback' in url:
        return FakeResponse(PH_FALLBACK_PAGE, url)
    if 'pornhub.com/channels/breakchan/videos' in url:
        if 'page=2' in url:
            return fail(404)
        return FakeResponse(PH_BREAK_1, url)
    if 'pornhub.com/pornstar/upstar/videos/upload' in url:
        return FakeResponse(PH_UPLOAD_PAGE, url)
    if 'pornhub.com/playlist/viewChunked' in url:
        return FakeResponse(PH_PLAYLIST_CHUNK, url)
    if 'pornhub.com/playlist/44121572' in url:
        return FakeResponse(PH_PLAYLIST_PAGE, url)

    # instagram
    if '/api/v1/web/get_ruling_for_content/' in url:
        if 'target_id=333333333333333' in url or 'media_id' in body:
            pass
        # restricted case is keyed by its media id below
        if STATE.get('ig_case') == 'restricted':
            return FakeResponse(_j(IG_API_RESTRICTED), url)
        return FakeResponse(_j(IG_API_OK), url)
    if url.startswith('https://www.instagram.com/api/graphql'):
        if STATE.get('ig_case') in ('webpage', 'empty', 'restricted'):
            return FakeResponse(_j(IG_GRAPHQL_EMPTY), url)
        if STATE.get('ig_case') == 'carousel':
            return FakeResponse(_j(IG_GRAPHQL_CAROUSEL), url)
        if STATE.get('ig_case') == 'noformats':
            return FakeResponse(_j(IG_GRAPHQL_NOFORMATS), url)
        return FakeResponse(_j(IG_GRAPHQL_POST), url)
    if url.startswith('https://www.instagram.com/p/'):
        if STATE.get('ig_case') == 'webpage':
            return FakeResponse(IG_SJS_PAGE, url)
        return FakeResponse(IG_EMPTY_PAGE, url)
    if url.startswith('https://www.instagram.com/graphql/query/'):
        if STATE.get('ig_case') == 'tag':
            n = STATE.get('ig_tag', 0)
            STATE['ig_tag'] = n + 1
            if n == 0:
                return fail(403)
            return FakeResponse(_j(IG_TAG_RESULT), url)
        if 'cursor1' in url:
            return FakeResponse(_j(IG_USER_PAGE2), url)
        return FakeResponse(_j(IG_USER_PAGE1), url)
    if url.startswith('https://instagram.com/porsche'):
        return FakeResponse(IG_USER_PAGE, url)
    if url.startswith('https://instagram.com/explore/tags/lolcats'):
        return FakeResponse(IG_TAG_PAGE, url)
    if '/api/v1/feed/reels_media/' in url:
        if 'highlight' in url:
            return FakeResponse(_j(IG_HIGHLIGHT_REELS), url)
        return FakeResponse(_j(IG_STORY_REELS), url)
    if 'instagram.com/stories/' in url:
        if 'nouser' in url:
            return FakeResponse(IG_STORY_NOUSER_PAGE, url)
        return FakeResponse(IG_STORY_PAGE, url)

    # vk
    if url.startswith('https://vk.com/al_video.php'):
        if 'act=show' in body:
            if 'video=-999_111' in body:
                return FakeResponse(_j({'payload': ['3', []]}), url)
            if 'video=-999_222' in body:
                return FakeResponse(_j({'payload': ['8', ['"<b>Bad thing</b>"']]}), url)
            if 'video=-123_456' in body:
                return FakeResponse(_j(vk_embed_payload(VK_YOUTUBE_PAGE)), url)
            if 'video=-123_789' in body:
                return FakeResponse(_j(vk_embed_payload(VK_RUTUBE_PAGE)), url)
            return FakeResponse(_j(VK_PAYLOAD), url)
        if 'act=load_videos_silent' in body:
            if 'section=playlist_426' in body:
                return FakeResponse(_j(VK_PLAYLIST_VIDEOS), url)
            if 'offset=2' in body:
                return FakeResponse(_j(VK_VIDEOS_2), url)
            return FakeResponse(_j(VK_VIDEOS_1), url)
    if url.startswith('https://vk.com/wkview.php'):
        return FakeResponse(_j(VK_WALL_PAYLOAD), url)
    if url.startswith('https://vk.com/video_ext.php'):
        if 'oid=-555' in url:
            return FakeResponse(VK_COPYRIGHT_PAGE, url)
        return FakeResponse(VK_EMBED_PAGE, url)
    if url.startswith('https://vk.com/video/@challenge'):
        n = STATE.get('vk_challenge', 0)
        STATE['vk_challenge'] = n + 1
        if n == 0:
            return FakeResponse(VK_CHALLENGE_PAGE,
                                'https://vk.com/challenge.html?hash429=abc123')
        return FakeResponse(VK_USER_PAGE, url)
    if url.startswith('https://vk.com/challenge.html'):
        return FakeResponse('', url)
    if url.startswith('https://vk.com/video/@mobidevices'):
        return FakeResponse(VK_USER_PAGE, url)
    if url.startswith('https://vkvideo.ru/playlist/-204353299_426'):
        return FakeResponse(VK_PLAYLIST_PAGE, url)
    if url.startswith('https://cdn.example.com/vk/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/vk/manifest.mpd'):
        return FakeResponse(MPD, url)
    if url.startswith('https://api.vkplay.live/v1/blog/zitsmann/public_video_stream/record/'):
        return FakeResponse(_j(VKPLAY_RECORD_API), url)
    if url.startswith('https://api.vkplay.live/v1/blog/fallback/public_video_stream/record/'):
        return fail(404)
    if url.startswith('https://vkplay.live/fallback/record/'):
        return FakeResponse(VKPLAY_INITIAL_PAGE, url)
    if url.startswith('https://api.vkplay.live/v1/blog/bayda/public_video_stream'):
        return FakeResponse(_j(VKPLAY_LIVE), url)
    if url.startswith('https://api.vkplay.live/v1/blog/offline/public_video_stream'):
        return FakeResponse(_j(VKPLAY_NOTLIVE), url)
    if url.startswith('https://cdn.example.com/vkplay/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/vkplay/live.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/vkplay/manifest.mpd'):
        return FakeResponse(MPD, url)
    if fatal:
        raise ExtractorError('no fixture: ' + url.split('?')[0])
    return False


InfoExtractor._request_webpage = fake_request


class _CookieJar:
    def get_cookie_header(self, url):
        # Placeholder csrftoken only: no sessionid, so logged-out.
        return 'csrftoken=PLACEHOLDER'

    def set_cookie(self, *args, **kwargs):
        pass

    def clear(self, *args, **kwargs):
        pass


class FakeYDL:
    def __init__(self, params=None):
        self.params = {'http_headers': {'User-Agent': 'PLACEHOLDER'}, **(params or {})}
        self.cookiejar = _CookieJar()

    def to_screen(self, *args, **kwargs):
        pass

    def report_warning(self, *args, **kwargs):
        pass

    def write_debug(self, *args, **kwargs):
        pass

    def deprecation_warning(self, *args, **kwargs):
        pass

    def _impersonate_target_available(self, target):
        return True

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
        return {k: materialize(v) for k, v in obj.items()
                if k != '__post_extractor'}
    if isinstance(obj, (list, tuple)):
        return [materialize(x) for x in obj]
    return obj


def dump(obj):
    return json.dumps(materialize(obj), indent=1, sort_keys=True,
                      ensure_ascii=False, default=str)


def get_case(key):
    from yt_dlp.extractor.instagram import (
        InstagramIE, InstagramIOSIE, InstagramStoryIE, InstagramTagIE,
        InstagramUserIE)
    from yt_dlp.extractor.pornhub import (
        PornHubIE, PornHubPagedVideoListIE, PornHubPlaylistIE, PornHubUserIE,
        PornHubUserVideosUploadIE)
    from yt_dlp.extractor.vk import (
        VKIE, VKPlayIE, VKPlayLiveIE, VKUserVideosIE, VKWallPostIE)
    return {
        'ph-video': (PornHubIE, 'https://www.pornhub.com/view_video.php?viewkey=ph123abc', None, None),
        'ph-removed': (PornHubIE, 'https://www.pornhub.com/view_video.php?viewkey=removed1', None, None),
        'ph-geo': (PornHubIE, 'https://www.pornhub.com/view_video.php?viewkey=geo123', None, None),
        'ph-jsvars': (PornHubIE, 'https://www.pornhub.com/view_video.php?viewkey=js123', None, None),
        'ph-tv': (PornHubIE, 'https://www.pornhub.com/view_video.php?viewkey=tv123', None, None),
        'ph-locked': (PornHubIE, 'https://www.pornhub.com/view_video.php?viewkey=locked1', None, None),
        'ph-user': (PornHubUserIE, 'https://www.pornhub.com/model/zoe_ph', None, None),
        'ph-user-page': (PornHubUserIE, 'https://www.pornhub.com/model/zoe_ph?page=3', None, None),
        'ph-paged': (PornHubPagedVideoListIE, 'https://www.pornhub.com/model/pageduser/videos', None, None),
        'ph-paged-fallback': (PornHubPagedVideoListIE, 'https://www.pornhub.com/model/fallback/videos', None, None),
        'ph-paged-404break': (PornHubPagedVideoListIE, 'https://www.pornhub.com/channels/breakchan/videos', None, None),
        'ph-playlist': (PornHubPlaylistIE, 'https://www.pornhub.com/playlist/44121572', None, None),
        'ph-upload': (PornHubUserVideosUploadIE, 'https://www.pornhub.com/pornstar/upstar/videos/upload', None, None),
        'ig-ios': (InstagramIOSIE, 'instagram://media?id=482584233761418119', None, None),
        'ig-post': (InstagramIE, 'https://www.instagram.com/p/ABC123xyz/', None, 'post'),
        'ig-carousel': (InstagramIE, 'https://www.instagram.com/p/CAR123xyz/', None, 'carousel'),
        'ig-post-webpage': (InstagramIE, 'https://www.instagram.com/p/WEB123xyz/', None, 'webpage'),
        'ig-restricted': (InstagramIE, 'https://www.instagram.com/p/RES123xyz/', None, 'restricted'),
        'ig-empty': (InstagramIE, 'https://www.instagram.com/p/EMP123xyz/', None, 'empty'),
        'ig-noformats': (InstagramIE, 'https://www.instagram.com/p/NOF123xyz/', None, 'noformats'),
        'ig-user': (InstagramUserIE, 'https://instagram.com/porsche', None, 'user'),
        'ig-tag': (InstagramTagIE, 'https://instagram.com/explore/tags/lolcats', None, 'tag'),
        'ig-story-highlight': (InstagramStoryIE, 'https://www.instagram.com/stories/highlights/18090946048123978/', None, None),
        'ig-story-single': (InstagramStoryIE, 'https://www.instagram.com/stories/alice/444444444444444/', {'noplaylist': True}, None),
        'ig-story-playlist': (InstagramStoryIE, 'https://www.instagram.com/stories/alice', None, None),
        'ig-story-noid': (InstagramStoryIE, 'https://www.instagram.com/stories/highlights', None, None),
        'ig-story-login': (InstagramStoryIE, 'https://www.instagram.com/stories/nouser', None, None),
        'vk-video': (VKIE, 'https://vk.com/video-77521_162222515', None, None),
        'vk-embed': (VKIE, 'https://vk.com/video_ext.php?oid=-77521&id=162222515&hash=abc', None, None),
        'vk-embed-copyright': (VKIE, 'https://vk.com/video_ext.php?oid=-555&id=111', None, None),
        'vk-youtube': (VKIE, 'https://vk.com/video-123_456', None, None),
        'vk-rutube': (VKIE, 'https://vk.com/video-123_789', None, None),
        'vk-payload-login': (VKIE, 'https://vk.com/video-999_111', None, None),
        'vk-payload-error': (VKIE, 'https://vk.com/video-999_222', None, None),
        'vk-user-videos': (VKUserVideosIE, 'https://vk.com/video/@mobidevices', None, None),
        'vk-user-playlist': (VKUserVideosIE, 'https://vkvideo.ru/playlist/-204353299_426', None, None),
        'vk-wallpost': (VKWallPostIE, 'https://vk.com/wall-23538238_35', None, None),
        'vk-challenge': (VKUserVideosIE, 'https://vk.com/video/@challenge', None, None),
        'vkplay-record': (VKPlayIE, 'https://vkplay.live/zitsmann/record/f5e6e3b5-dc52-4d14-965d-0680dd2882da', None, None),
        'vkplay-record-fallback': (VKPlayIE, 'https://vkplay.live/fallback/record/f5e6e3b5-dc52-4d14-965d-0680dd2882da', None, None),
        'vkplay-live': (VKPlayLiveIE, 'https://vkplay.live/bayda', None, None),
        'vkplay-notlive': (VKPlayLiveIE, 'https://vkplay.live/offline', None, None),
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
        cls, url, params, setup = get_case(key)
        STATE.clear()
        STATE['ig_case'] = setup
        ie = cls(FakeYDL(params))
        # Placeholder LSD token: skip _real_initialize's session setup
        # fetch, mirroring the C++ port (no cookie/impersonation state).
        ie._lsd_token = 'PLACEHOLDER'
        ie._logged_in = False
        try:
            info = ie._real_extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
