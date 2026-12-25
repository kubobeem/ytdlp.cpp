"""Oracle for the C++ group39 port: run Python yt-dlp's real
gamejolt / jiosaavn / kuwo extractors on the same fixtures the C++
tests embed, and dump JSON.

Usage: python3 cpp/scripts/oracle_group39.py [case ...]

Notes vs oracle_group28.py: the upstream tree in this workspace is
~/workspace/ytdlp-cpp (yt_dlp package at its root, no test/helper.py),
so a minimal FakeYDL is defined here instead of imported, and
_real_extract is called directly (the C++ real_extract layer) rather
than extract(), which would add core-level fields.
"""
import io
import json
import sys
import urllib.parse

sys.path.insert(0, '/home/hatch/workspace/ytdlp-cpp')
from yt_dlp.extractor.common import InfoExtractor
from yt_dlp.utils import ExtractorError, PagedList, smuggle_url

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


# ---- gamejolt ----
def _content(*paras):
    return _j({'type': 'doc', 'content': [
        {'type': 'paragraph', 'content': [{'type': 'text', 'text': p}]} for p in paras]})


GJ_LEAD = _j({'type': 'doc', 'content': [
    {'type': 'paragraph', 'content': [
        {'type': 'text', 'text': 'Hello '},
        {'type': 'text', 'text': '#fnf', 'marks': [{'type': 'tag', 'attrs': {'tag': 'fnf'}}]},
        {'type': 'hardBreak'},
        {'type': 'text', 'text': 'world',
         'marks': [{'type': 'tag', 'attrs': {'tag': 'gamedev'}}]},
    ]},
    {'type': 'blockquote', 'content': [
        {'type': 'paragraph', 'content': [{'type': 'text', 'text': 'quoted'}]}]},
]})


def _gj_post(hash_, **kw):
    post = {
        'id': kw.pop('id', 111),
        'hash': hash_,
        'slug': f'slug-{hash_}',
        'url': f'https://gamejolt.com/p/slug-{hash_}',
        'leadStr': kw.pop('leadStr', 'Lead text'),
        'lead_content': kw.pop('lead_content', GJ_LEAD),
        'has_article': False,
        'user': {'display_name': 'Display Name', 'name': 'realname',
                 'username': 'someuser', 'url': '/@someuser'},
        'communities': [{'community': {'name': 'Friday Night Funkin\''},
                         'channel': {'display_title': 'Videos', 'title': 'videos'}}],
        'like_count': 42,
        'comment_count': 7,
        'added_on': 1633499590000,
        'published_on': 1633499655000,
    }
    post.update(kw)
    return post


GJ_POST_VIDEO = _gj_post('abcd1234', videos=[{
    'view_count': 999,
    'media': [
        {'img_url': 'https://cdn.example.com/gj/master.m3u8',
         'filetype': 'application/vnd.apple.mpegurl', 'type': 'hls',
         'width': 1280, 'height': 720, 'filesize': 1000},
        {'img_url': 'https://cdn.example.com/gj/thumb.png',
         'filetype': 'image/png', 'type': 'thumb',
         'width': 640, 'height': 360, 'filesize': 200},
        {'img_url': 'https://cdn.example.com/gj/video-card/clip.mp4',
         'filetype': 'video/mp4', 'type': 'mp4',
         'width': 854, 'height': 480, 'filesize': 3000},
    ],
}])
GJ_POST_ARTICLE = _gj_post(
    'efgh5678', leadStr='', has_article=True,
    article_content=_content('Article line 1', 'Article line 2'),
    videos=[{'view_count': 5, 'media': [
        {'img_url': 'https://cdn.example.com/gj/manifest.mpd',
         'filetype': 'application/dash+xml', 'type': 'dash'}]}])
GJ_POST_GIF = _gj_post('ijkl9012', media=[
    {'hash': 'gifhash1', 'filename': 'dance.gif',
     'img_url': 'https://cdn.example.com/gj/dance.gif',
     'filetype': 'image/gif', 'width': 480, 'height': 270, 'filesize': 500,
     'mediaserver_url': 'https://cdn.example.com/gj/dance-ms.gif',
     'mediaserver_url_mp4': 'https://cdn.example.com/gj/dance.mp4',
     'mediaserver_url_webm': 'https://cdn.example.com/gj/dance.webm'},
    {'hash': 'pnghash1', 'filename': 'still.png',
     'img_url': 'https://cdn.example.com/gj/still.png',
     'filetype': 'image/png'},
    {'hash': 'gifhash2', 'filename': 'wave.gif',
     'img_url': 'https://cdn.example.com/gj/wave.gif',
     'filetype': 'image/gif', 'width': 320, 'height': 180, 'filesize': 250},
])
GJ_POST_EMBED = _gj_post('mnop3456', embeds=[{'url': 'https://www.youtube.com/watch?v=abc123'}])
GJ_POST_PLAIN = _gj_post('qrst7890', leadStr='Just text', communities=[],
                         user={'name': 'onlyname', 'username': 'onlyuser'})
GJ_COMMENTS_1 = {'comments': [
    {'id': 501, 'comment_content': _content('First comment'),
     'posted_on': 1633500000000, 'votes': 3, 'parent_id': 0,
     'user': {'display_name': 'Commenter', 'username': 'commenter',
              'image_avatar': 'https://cdn.example.com/gj/avatar.png'},
     'childComments': [
         {'id': 502, 'comment_content': _content('Reply text'),
          'posted_on': 1633500100000, 'votes': 1, 'parent_id': 501,
          'user': {'name': 'Replier', 'username': 'replier',
                   'image_avatar': 'https://cdn.example.com/gj/avatar2.png'}}]},
]}
GJ_COMMENTS_2 = {'comments': []}


def _gj_items(*posts):
    return {'items': [{'action_resource_model': p, 'scroll_id': f'scroll-{p["hash"]}'}
                      for p in posts]}


GJ_USER = {'id': 6116784, 'display_name': 'S. Blaze', 'name': 'blaze',
           'bio_content': _content('Bio line')}
GJ_GAME = {'title': 'Friday 4 Fun',
            'description_content': _content('Game description')}
GJ_SOUNDTRACK = {
    'microdata': {'name': 'Vs Oswald OST'},
    'songs': [
        {'id': 184434, 'title': 'Menu Music',
         'url': 'https://cdn.example.com/gj/menu.mp3', 'posted_on': 1635190816000},
        {'id': '184435', 'title': 'Extended',
         'url': 'https://cdn.example.com/gj/extended.mp3', 'posted_on': 1635190841000},
    ],
}
GJ_COMMUNITY = {'name': 'Friday Night Funkin\'',
                'description_content': _content('Community description')}
GJ_CHANNEL = {'display_title': 'Videos', 'title': 'videos'}

# ---- jiosaavn ----
def _js_song(id_, title, token, **kw):
    song = {
        'id': id_,
        'song': title,
        'album': 'The Album',
        'year': '2018',
        'image': 'https://cdn.example.com/js/cover-150x150.jpg',
        'play_count': '12345',
        'language': 'hindi',
        'perma_url': f'https://www.jiosaavn.com/song/{title.lower().replace(" ", "-")}/{token}',
        'encrypted_media_url': f'enc-{id_}',
        'primary_artists': 'Artist One, Artist Two',
        'featured_artists': 'Featured One',
        'more_info': {
            'album': 'The Album (more)',
            'duration': '205',
            'label': 'T-Series',
            'label_id': '34297',
            'label_url': 'label/t-series-albums/6DLuXO3VoTo_',
            'release_date': '2018-11-24',
            'artistMap': {'primary_artists': [{'name': 'Artist One'},
                                             {'name': 'Map Artist'}]},
        },
    }
    song.update(kw)
    return song


JS_SONG = _js_song('IcoLuefJ', 'Leja Re', 'OQsEfQFVUXk')
JS_SONG2 = _js_song('Song2Id', 'Second Song', 'Token2AB')
JS_EPISODE = {
    'id': 'qqzh3RKZ',
    'title': 'Non-Food Ways',
    'image': 'https://cdn.example.com/js/ep-150x150.jpg',
    'play_count': 777,
    'language': 'english',
    'year': 2021,
    'perma_url': 'https://www.jiosaavn.com/shows/non-food/XFMcKICOCgc_',
    'starring': 'Host One, Host Two',
    'more_info': {
        'encrypted_media_url': 'enc-episode',
        'duration': 311,
        'description': 'Episode description',
        'release_time': '2021-12-27 00:00:00',
        'show_title': 'Holistic Lifestyle',
        'show_id': 52397,
        'season_title': 'Season One',
        'season_no': '1',
        'season_id': '61273',
        'episode_number': '1',
        'label': 'Saavn OG',
        'label_id': '1953876',
    },
}
JS_ALBUM = {'title': '96', 'songs': [JS_SONG, JS_SONG2,
                                     {'id': '', 'perma_url': 'https://x/y'}]}


def _js_episode_n(n):
    ep = json.loads(_j(JS_EPISODE))
    ep['id'] = f'ep{n}'
    ep['title'] = f'Episode {n}'
    ep['perma_url'] = f'https://www.jiosaavn.com/shows/show/EpisodeToken{n:02d}_'
    ep['more_info']['encrypted_media_url'] = f'enc-ep{n}'
    ep['more_info']['episode_number'] = str(n)
    return ep


# ---- kuwo ----
KW_SONG_PAGE = (
    '<html><body>'
    '<p class="name" id="lrcName">爱我别走</p>'
    '<a href="http://www.kuwo.cn/artist/content?name=歌手张震岳">歌手</a>'
    '<div id="lrcContent">line one<br/>line two</div>'
    '<a href="http://www.kuwo.cn/album/502294/">album</a>'
    '</body></html>')
KW_SONG_PAGE_NOLRC = (
    '<html><body>'
    '<p id="lrcName">心</p>'
    '<div id="lrcContent">暂无</div>'
    '</body></html>')
KW_ALBUM_PAGE = (
    '<html><body>'
    '<div class="comm"><h1 title="Made Series">x</h1></div>'
    '<div id="intro">Made Series简介：Album intro text</div>'
    '<p class="listen"><a href="http://www.kuwo.cn/yinyue/635632/">a</a></p>'
    '<p class="listen"><a href="http://www.kuwo.cn/yinyue/6446136/">b</a></p>'
    '<p>发行时间：2008-01-22</p>'
    '</body></html>')
KW_CHART_PAGE = (
    '<html><body>'
    '<a href="http://www.kuwo.cn/yinyue/111">a</a>'
    '<a href="http://www.kuwo.cn/yinyue/222">b</a>'
    '</body></html>')
KW_SINGER_PAGE = (
    '<html><body><h1>Bruno Mars</h1>'
    '<div data-artistid="12345" data-page="2"></div>'
    '</body></html>')
KW_SINGER_PAGE1 = (
    '<div class="name"><a href="/yinyue/1001">a</a></div>'
    '<div class="name"><a href="/yinyue/1002">b</a></div>')
KW_SINGER_PAGE2 = '<div class="name"><a href="/yinyue/1003">c</a></div>'
KW_CATEGORY_PAGE = (
    '<html><body>'
    '<h1 title="八十年代精选">八十年代精选</h1>'
    '<div id="intro">八十年代精选简介：这些都是属于八十年代的回忆！</div>'
    '<script>var jsonm = {"musiclist": [{"musicrid": 8637501}, '
    '{"musicrid": "8637502"}]};</script>'
    '</body></html>')
KW_MV_PAGE = (
    '<html><body>'
    '<h1 title="My HouseMV">My House<span title="2PM">2PM</span></h1>'
    '</body></html>')


class FakeYDL:
    from yt_dlp import YoutubeDL as _YDL
    Styles = _YDL.Styles
    def __init__(self, params=None):
        self.params = params or {}
        self._ies = {}

    def to_screen(self, *args, **kwargs):
        pass

    def to_stderr(self, *args, **kwargs):
        pass

    def report_warning(self, *args, **kwargs):
        pass

    def _format_err(self, msg, *args, **kwargs):
        return msg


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


def _payload(obj):
    return _j({'payload': obj})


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
        url += ('&' if '?' in url else '?') + urllib.parse.urlencode(query, doseq=True)
    body = data.decode() if isinstance(data, bytes) else (data or '')
    qs = urllib.parse.parse_qs(urllib.parse.urlparse(url).query)

    # gamejolt
    if url.startswith('https://gamejolt.com/site-api/'):
        path = url[len('https://gamejolt.com/site-api/'):]
        if path.startswith('web/posts/view/abcd1234'):
            return FakeResponse(_payload({'post': GJ_POST_VIDEO}), url)
        if path.startswith('web/posts/view/efgh5678'):
            return FakeResponse(_payload({'post': GJ_POST_ARTICLE}), url)
        if path.startswith('web/posts/view/ijkl9012'):
            return FakeResponse(_payload({'post': GJ_POST_GIF}), url)
        if path.startswith('web/posts/view/mnop3456'):
            return FakeResponse(_payload({'post': GJ_POST_EMBED}), url)
        if path.startswith('web/posts/view/qrst7890'):
            return FakeResponse(_payload({'post': GJ_POST_PLAIN}), url)
        if path.startswith('comments/Fireside_Post/111/hot'):
            return FakeResponse(_payload(
                GJ_COMMENTS_1 if 'page=1' in path else GJ_COMMENTS_2), url)
        if path.startswith('web/profile/@BlazikenSuperStar'):
            return FakeResponse(_payload({'user': GJ_USER}), url)
        if path.startswith('web/posts/fetch/user/@BlazikenSuperStar'):
            if body:
                return FakeResponse(_payload({'items': []}), url)
            return FakeResponse(_payload(_gj_items(GJ_POST_PLAIN)), url)
        if path.startswith('web/discover/games/overview/657899'):
            return FakeResponse(_payload(GJ_SOUNDTRACK), url)
        if path.startswith('web/discover/games/655124'):
            return FakeResponse(_payload({'game': GJ_GAME}), url)
        if path.startswith('web/posts/fetch/game/655124'):
            if body:
                return FakeResponse(_payload({'items': []}), url)
            return FakeResponse(_payload(_gj_items(GJ_POST_VIDEO, GJ_POST_GIF)), url)
        if path.startswith('web/communities/view-channel/fnf/videos'):
            return FakeResponse(_payload({'channel': GJ_CHANNEL}), url)
        if path.startswith('web/communities/view-channel/fnf/featured'):
            return FakeResponse(_payload({'channel': {'title': 'featured'}}), url)
        if path.startswith('web/communities/view/fnf'):
            return FakeResponse(_payload({'community': GJ_COMMUNITY}), url)
        if path.startswith('web/posts/fetch/community/fnf'):
            if body:
                return FakeResponse(_payload({'items': []}), url)
            return FakeResponse(_payload(_gj_items(GJ_POST_EMBED)), url)
        if path.startswith('web/search/users'):
            if 'page=1' in path:
                return FakeResponse(_payload(
                    {'count': 3, 'perPage': 2,
                     'users': [{'username': 'alice'}, {'username': 'bob'}]}), url)
            if 'page=2' in path:
                return FakeResponse(_payload(
                    {'count': 3, 'perPage': 2, 'users': [{'username': 'carol'}]}), url)
            return FakeResponse(_payload({'count': 3, 'perPage': 2, 'users': []}), url)
        if path.startswith('web/search/games'):
            if 'page=1' in path:
                return FakeResponse(_payload(
                    {'gamesCount': 1, 'perPage': 50,
                     'games': [{'slug': 'roblox-clone', 'id': 42}]}), url)
            return FakeResponse(_payload(
                {'gamesCount': 1, 'perPage': 50, 'games': []}), url)
        if path.startswith('web/search?q='):
            return FakeResponse(_payload(
                {'posts': _gj_items(GJ_POST_PLAIN)['items']}), url)
        if path.startswith('web/posts/fetch/search/'):
            return FakeResponse(_payload({'items': []}), url)
    if url.startswith('https://cdn.example.com/gj/master.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/gj/manifest.mpd'):
        return FakeResponse(MPD, url)

    # jiosaavn
    if url.startswith('https://www.jiosaavn.com/api.php'):
        form = urllib.parse.parse_qs(body)
        if form.get('__call') == ['song.generateAuthToken']:
            bitrate = form['bitrate'][0]
            enc = form['url'][0]
            if bitrate == '320':
                return FakeResponse(_j({'auth_url': f'https://cdn.example.com/js/{enc}-320.mp3',
                                        'type': 'mp3'}), url)
            if bitrate == '64':
                return FakeResponse(_j({'auth_url': 'not a url', 'type': 'mp4'}), url)
            return FakeResponse(_j({'auth_url': f'https://cdn.example.com/js/{enc}-{bitrate}.mp4',
                                    'type': 'mp4'}), url)
        call = qs.get('__call', [''])[0]
        type_ = qs.get('type', [''])[0]
        token = qs.get('token', [''])[0]
        if call == 'show.getAllEpisodes':
            page = qs.get('p', ['1'])[0]
            if page == '1':
                return FakeResponse(_j([_js_episode_n(n) for n in range(1, 11)]), url)
            return FakeResponse(_j([_js_episode_n(11)]), url)
        if type_ == 'song':
            return FakeResponse(_j({'songs': [JS_SONG]}), url)
        if type_ == 'episode':
            return FakeResponse(_j({'episodes': [JS_EPISODE]}), url)
        if type_ == 'album':
            return FakeResponse(_j(JS_ALBUM), url)
        if type_ == 'playlist':
            page = qs.get('p', ['1'])[0]
            songs = [JS_SONG, JS_SONG2] if page == '1' else [JS_SONG2]
            return FakeResponse(_j({'listname': 'Mood English',
                                    'list_count': '51', 'songs': songs}), url)
        if type_ == 'artist':
            page = qs.get('p', ['0'])[0]
            if page == '0':
                return FakeResponse(_j({'name': 'KR$NA',
                                        'topSongs': [JS_SONG, JS_SONG2]}), url)
            return FakeResponse(_j({'name': 'KR$NA', 'topSongs': []}), url)
    if url.startswith('https://www.jiosaavn.com/shows/talking-music/1/'):
        initial = {'showView': {'current_id': 'show123',
                                'show': {'title': {'text': 'Talking Music'}}}}
        return FakeResponse(
            f'<html><script>window.__INITIAL_DATA__ = {_j(initial)};</script></html>', url)

    # kuwo
    if url.startswith('http://antiserver.kuwo.cn/anti.s'):
        rid = qs.get('rid', [''])[0]
        fmt = qs.get('format', [''])[0]
        br = qs.get('br', [''])[0]
        if rid == 'MUSIC_9999999':
            return FakeResponse('IPDeny', url)
        if rid == 'MUSIC_6480076' and fmt == 'ape':
            return FakeResponse('IPDeny', url)
        if fmt == 'ape' or br in ('320kmp3', '128kmp3') or fmt in ('mkv', 'mp4'):
            return FakeResponse(
                f'https://cdn.example.com/kuwo/{rid}.{fmt}', url)
        return FakeResponse('not-a-url', url)
    if url.startswith('http://www.kuwo.cn/yinyue/635632'):
        return FakeResponse(KW_SONG_PAGE, url)
    if url.startswith('http://www.kuwo.cn/yinyue/6446136'):
        return FakeResponse(KW_SONG_PAGE_NOLRC, url)
    if url.startswith('http://www.kuwo.cn/yinyue/9999999'):
        return FakeResponse(KW_SONG_PAGE.replace('爱我别走', 'Blocked'), url)
    if url.startswith('http://www.kuwo.cn/yinyue/5555555'):
        return FakeResponse(
            '<html><body>对不起，该歌曲由于版权问题已被下线，将返回网站首页</body></html>',
            'http://www.kuwo.cn/')
    if url.startswith('http://www.kuwo.cn/album/502294'):
        return FakeResponse(KW_ALBUM_PAGE, url)
    if url.startswith('http://yinyue.kuwo.cn/billboard_'):
        return FakeResponse(KW_CHART_PAGE, url)
    if url.startswith('http://www.kuwo.cn/mingxing/bruno+mars'):
        return FakeResponse(KW_SINGER_PAGE, url)
    if url.startswith('http://www.kuwo.cn/artist/contentMusicsAjax'):
        pn = qs.get('pn', ['0'])[0]
        return FakeResponse(KW_SINGER_PAGE1 if pn == '0' else KW_SINGER_PAGE2, url)
    if url.startswith('http://yinyue.kuwo.cn/yy/cinfo_86375'):
        return FakeResponse(KW_CATEGORY_PAGE, url)
    if url.startswith('http://www.kuwo.cn/mv/6480076'):
        return FakeResponse(KW_MV_PAGE, url)
    if url.startswith('http://www.kuwo.cn/yy/st/mvurl'):
        return FakeResponse('https://cdn.example.com/kuwo/mv.mp4', url)
    return False


InfoExtractor._request_webpage = fake_request


def materialize(obj):
    import types
    if isinstance(obj, PagedList):
        # getslice() is what the core uses; plain iteration goes through
        # __getitem__ and stops early when a page is not full.
        return [materialize(x) for x in obj.getslice()]
    if isinstance(obj, (types.GeneratorType, map)):
        return [materialize(x) for x in obj]
    if callable(obj):  # __post_extractor (extract_comments)
        return materialize(obj())
    if isinstance(obj, dict):
        return {k: materialize(v) for k, v in obj.items()}
    if isinstance(obj, (list, tuple)):
        return [materialize(x) for x in obj]
    return obj


def dump(obj):
    return json.dumps(materialize(obj), indent=1, sort_keys=True,
                      ensure_ascii=False, default=str)


def get_ie(key):
    from yt_dlp.extractor.gamejolt import (
        GameJoltCommunityIE, GameJoltGameIE, GameJoltGameSoundtrackIE,
        GameJoltIE, GameJoltSearchIE, GameJoltUserIE)
    from yt_dlp.extractor.jiosaavn import (
        JioSaavnAlbumIE, JioSaavnArtistIE, JioSaavnPlaylistIE,
        JioSaavnShowIE, JioSaavnShowPlaylistIE, JioSaavnSongIE)
    from yt_dlp.extractor.kuwo import (
        KuwoAlbumIE, KuwoCategoryIE, KuwoChartIE, KuwoIE, KuwoMvIE,
        KuwoSingerIE)
    smuggled_song = smuggle_url(JS_SONG['perma_url'], {
        'id': JS_SONG['id'], 'encrypted_media_url': JS_SONG['encrypted_media_url']})
    return {
        'gamejolt-video': (GameJoltIE, 'https://gamejolt.com/p/slug-abcd1234', {}),
        'gamejolt-article': (GameJoltIE, 'https://gamejolt.com/p/slug-efgh5678', {}),
        'gamejolt-gif': (GameJoltIE, 'https://gamejolt.com/p/slug-ijkl9012', {}),
        'gamejolt-embed': (GameJoltIE, 'https://gamejolt.com/p/slug-mnop3456', {}),
        'gamejolt-plain': (GameJoltIE, 'https://gamejolt.com/p/slug-qrst7890', {}),
        'gamejolt-comments': (GameJoltIE, 'https://gamejolt.com/p/slug-abcd1234',
                              {'getcomments': True}),
        'gamejolt-user': (GameJoltUserIE, 'https://gamejolt.com/@BlazikenSuperStar', {}),
        'gamejolt-game': (GameJoltGameIE, 'https://gamejolt.com/games/Friday4Fun/655124', {}),
        'gamejolt-soundtrack': (GameJoltGameSoundtrackIE,
                                'https://gamejolt.com/get/soundtrack?foo=bar&game=657899', {}),
        'gamejolt-community': (GameJoltCommunityIE,
                               'https://gamejolt.com/c/fnf/videos?sort=hot', {}),
        'gamejolt-community-default': (GameJoltCommunityIE,
                                       'https://gamejolt.com/c/fnf', {}),
        'gamejolt-search-posts': (GameJoltSearchIE,
                                  'https://gamejolt.com/search?foo=bar&q=%23fnf', {}),
        'gamejolt-search-users': (GameJoltSearchIE,
                                  'https://gamejolt.com/search/users?q=mlp', {}),
        'gamejolt-search-games': (GameJoltSearchIE,
                                  'https://gamejolt.com/search/games?q=roblox', {}),
        'jiosaavn-song': (JioSaavnSongIE,
                          'https://www.jiosaavn.com/song/leja-re/OQsEfQFVUXk', {}),
        'jiosaavn-song-smuggled': (JioSaavnSongIE, smuggled_song, {}),
        'jiosaavn-song-bitrate': (JioSaavnSongIE,
                                  'https://www.jiosaavn.com/song/leja-re/OQsEfQFVUXk',
                                  {'extractor_args': {'jiosaavn': {'bitrate': ['64', '128']}}}),
        'jiosaavn-song-bitrate-invalid': (JioSaavnSongIE,
                                          'https://www.jiosaavn.com/song/leja-re/OQsEfQFVUXk',
                                          {'extractor_args': {'jiosaavn': {'bitrate': ['999']}}}),
        'jiosaavn-show': (JioSaavnShowIE,
                          'https://www.jiosaavn.com/shows/non-food-ways/XFMcKICOCgc_', {}),
        'jiosaavn-album': (JioSaavnAlbumIE,
                           'https://www.jiosaavn.com/album/96/buIOjYZDrNA_', {}),
        'jiosaavn-playlist': (JioSaavnPlaylistIE,
                              'https://www.jiosaavn.com/featured/taaza-tunes/Me5RridRfDk_', {}),
        'jiosaavn-show-playlist': (JioSaavnShowPlaylistIE,
                                   'https://www.jiosaavn.com/shows/talking-music/1/PjReFP-Sguk_', {}),
        'jiosaavn-artist': (JioSaavnArtistIE,
                            'https://www.jiosaavn.com/artist/krsna-songs/rYLBEve2z3U_', {}),
        'kuwo-song': (KuwoIE, 'http://www.kuwo.cn/yinyue/635632/', {}),
        'kuwo-song-nolrc': (KuwoIE, 'http://www.kuwo.cn/yinyue/6446136/', {}),
        'kuwo-song-ipdeny': (KuwoIE, 'http://www.kuwo.cn/yinyue/9999999/', {}),
        'kuwo-song-offline': (KuwoIE, 'http://www.kuwo.cn/yinyue/5555555/', {}),
        'kuwo-album': (KuwoAlbumIE, 'http://www.kuwo.cn/album/502294/', {}),
        'kuwo-chart': (KuwoChartIE, 'http://yinyue.kuwo.cn/billboard_香港中文龙虎榜.htm', {}),
        'kuwo-singer': (KuwoSingerIE, 'http://www.kuwo.cn/mingxing/bruno+mars/', {}),
        'kuwo-category': (KuwoCategoryIE, 'http://yinyue.kuwo.cn/yy/cinfo_86375.htm', {}),
        'kuwo-mv': (KuwoMvIE, 'http://www.kuwo.cn/mv/6480076/', {}),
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
        cls, url, params = get_ie(key)
        ie = cls(FakeYDL(params))
        try:
            info = ie._real_extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
