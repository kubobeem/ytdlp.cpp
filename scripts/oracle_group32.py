"""Oracle for group32 (bilibili) of ytdlp.cpp.

Plain-Python replication of key transformations, same canned fixtures
as tests/test_extractors_group32.cpp. No upstream import, no network.
Usage: python3 scripts/oracle_group32.py
"""
"""Oracle fragment for group32 part A (bilibili) of ytdlp.cpp.

Plain-Python replication of the key transformations in
group32_draft_a.cpp / upstream bilibili.py (BilibiliBaseIE +
BiliBiliIE + Bangumi + Cheese), using the same canned fixtures as
group32_draft_a_test.cpp. No upstream import, no network.

Usage: python3 group32_draft_a_oracle.py
Prints the expected values the C++ tests assert.
"""
import hashlib
import json
import urllib.parse

# ---- fixtures (shared with the C++ test fragment) ----

NAV = {
    'code': 0,
    'data': {'wbi_img': {
        'img_url': 'https://i0.hdslb.com/bfs/wbi/7cd084941338484aae1ad9425b84077c.png',
        'sub_url': 'https://i0.hdslb.com/bfs/wbi/4932caff0ff746eab6f01bf08b70ac45.png',
    }},
}

PLAY_INFO = {
    'timelength': 123456,
    'quality': 80,
    'accept_quality': [80, 64],
    'accept_description': ['1080P', '720P'],
    'support_formats': [
        {'quality': 80, 'new_description': '1080P 高清'},
        {'quality': 64, 'display_desc': '720P'},
        {'quality': 120, 'new_description': '4K'},
    ],
    'dash': {
        'video': [
            {'id': 80, 'baseUrl': 'https://cdn.example.com/v-80.m4s?x=1',
             'mimeType': 'video/mp4', 'codecs': 'avc1.640032',
             'width': 1920, 'height': 1080, 'frameRate': '30.000',
             'bandwidth': 2000000, 'size': 1000},
            {'id': 64, 'base_url': 'https://cdn.example.com/v64.m4s',
             'mime_type': 'video/mp4', 'codecs': 'hev1',
             'width': 1280, 'height': 720, 'frame_rate': 30,
             'bandwidth': 1000000},
        ],
        'audio': [
            {'id': 30280, 'baseUrl': 'https://cdn.example.com/a.m4s',
             'mimeType': 'audio/mp4', 'codecs': 'MP4A.40.2',
             'bandwidth': 128000, 'size': 500},
        ],
        'dolby': {'audio': [
            {'id': 30250, 'baseUrl': 'https://cdn.example.com/dolby.m4s',
             'mimeType': 'audio/mp4', 'codecs': 'ec-3',
             'bandwidth': 256000, 'size': 600},
        ]},
        'flac': {'audio':
            {'id': 30251, 'baseUrl': 'https://cdn.example.com/flac.m4s',
             'mimeType': 'audio/flac', 'codecs': 'fLaC',
             'bandwidth': 900000, 'size': 700}},
    },
}

LEGACY_PLAY_INFO = {
    'timelength': 80000,
    'quality': 32,
    'accept_quality': [32, 16],
    'support_formats': [
        {'quality': 32, 'new_description': '480P 清晰'},
        {'quality': 16, 'new_description': '360P 流畅'},
    ],
    'durl': [{'url': 'https://cdn.example.com/legacy.mp4',
              'length': 80000, 'size': 12345}],
}

SUB_JSON = {'body': [
    {'from': 0.5, 'to': 2.25, 'content': 'hello'},
    {'from': 65, 'to': 67.5, 'content': 'world'},
]}

# Deterministic dm_params (C++ deviation from upstream random values).
DM_PARAMS = {
    'dm_img_list': '[]',
    'dm_img_str': 'QUJDREVGR0hJSktMTU5PUFFSU1Q',
    'dm_cover_img_str': 'QUJDREVGR0hJSktMTU5PUFFSU1RVVldYWVphYmNkZWZnaGlqa2xtbm9w',
    'dm_img_inter': '{"ds":[],"wh":[6000,6600,0],"of":[30,40,0]}',
}

# ---- WBI signing (upstream _get_wbi_key / _sign_wbi) ----

MIXIN_KEY_ENC_TAB = [
    46, 47, 18, 2, 53, 8, 23, 32, 15, 50, 10, 31, 58, 3, 45, 35, 27, 43, 5, 49,
    33, 9, 42, 19, 29, 28, 14, 39, 12, 38, 41, 13, 37, 48, 7, 16, 24, 55, 40,
    61, 26, 17, 0, 1, 60, 51, 30, 4, 22, 25, 54, 21, 56, 59, 6, 63, 57, 62, 11,
    36, 20, 34, 44, 52,
]


def get_wbi_key(session_data):
    wbi_img = session_data['data']['wbi_img']
    lookup = ''.join(
        wbi_img[k].rpartition('/')[2].partition('.')[0]
        for k in ('img_url', 'sub_url'))
    return ''.join(lookup[i] for i in MIXIN_KEY_ENC_TAB)[:32]


def sign_wbi(params, mixin_key, wts):
    params = dict(params)
    params['wts'] = wts
    params = {
        k: ''.join(c for c in str(v) if c not in "!'()*")
        for k, v in sorted(params.items())
    }
    query = urllib.parse.urlencode(params)
    params['w_rid'] = hashlib.md5(f'{query}{mixin_key}'.encode()).hexdigest()
    return params, query


# ---- extract_formats (upstream, nulls dropped like the C++ port) ----

def mimetype2ext(mt):
    return {'video/mp4': 'mp4', 'audio/mp4': 'm4a',
            'audio/flac': 'flac'}.get(mt)


def drop_none(d):
    return {k: v for k, v in d.items() if v is not None}


def extract_formats(play_info):
    import re
    format_names = {
        r['quality']: r.get('new_description') or r.get('display_desc')
        for r in play_info.get('support_formats', []) if r.get('quality')
    }
    dash = play_info.get('dash') or {}
    audios = list(dash.get('audio') or [])
    audios += list((dash.get('dolby') or {}).get('audio') or [])
    flac = (dash.get('flac') or {}).get('audio')
    if flac:
        audios.append(flac)
    dl_opts = {'http_chunk_size': 10 << 20}
    formats = [drop_none({
        'url': a.get('baseUrl') or a.get('base_url') or a.get('url'),
        'ext': mimetype2ext(a.get('mimeType') or a.get('mime_type')),
        'acodec': (a.get('codecs') or '').lower() or None,
        'vcodec': 'none',
        'tbr': a['bandwidth'] / 1000 if a.get('bandwidth') else None,
        'filesize': a.get('size'),
        'format_id': str(a['id']) if a.get('id') is not None else None,
        'downloader_options': dl_opts,
    }) for a in audios]
    for v in dash.get('video') or []:
        base = v.get('baseUrl') or v.get('base_url')
        m = re.search(r'-(\d+)\.m4s\?', base or '')
        formats.append(drop_none({
            'url': base or v.get('url'),
            'ext': mimetype2ext(v.get('mimeType') or v.get('mime_type')),
            'fps': float(v['frameRate']) if v.get('frameRate')
                   else float(v['frame_rate']) if v.get('frame_rate') else None,
            'width': v.get('width'),
            'height': v.get('height'),
            'vcodec': v.get('codecs'),
            'acodec': 'none' if audios else None,
            'dynamic_range': {126: 'DV', 125: 'HDR10'}.get(v.get('id')),
            'tbr': v['bandwidth'] / 1000 if v.get('bandwidth') else None,
            'filesize': v.get('size'),
            'quality': v.get('id'),
            'format_id': m.group(1) if m else str(v['id']),
            'format': format_names.get(v.get('id')),
            'downloader_options': dl_opts,
        }))
    fragments = [{
        'url': f['url'],
        'duration': f['length'] / 1000,
        'filesize': f.get('size'),
    } for f in play_info.get('durl') or [] if f.get('url')]
    if fragments:
        fmt = {
            'url': fragments[0]['url'],
            'filesize': sum(f['filesize'] or 0 for f in fragments),
            'downloader_options': dl_opts,
            'quality': play_info.get('quality'),
            'format_id': str(play_info['quality']),
            'format_note': format_names.get(play_info.get('quality')),
            'duration': play_info['timelength'] / 1000,
        }
        if len(fragments) > 1:
            fmt['fragments'] = fragments
            fmt['protocol'] = 'http_dash_segments'
        formats.append(drop_none(fmt))
    parsed = {f.get('quality') for f in formats}
    missing = ', '.join(
        r.get('new_description') or r.get('display_desc') or str(r['quality'])
        for r in play_info.get('support_formats', [])
        if r['quality'] not in parsed)
    return formats, missing


# ---- json2srt (upstream) ----

def srt_timecode(seconds):
    ms = round(seconds * 1000)
    h, ms = divmod(ms, 3600000)
    m, ms = divmod(ms, 60000)
    s, ms = divmod(ms, 1000)
    return f'{h:02d}:{m:02d}:{s:02d},{ms:03d}'


def json2srt(json_data):
    out = ''
    for idx, line in enumerate(json_data.get('body') or []):
        out += (f"{idx + 1}\n{srt_timecode(line['from'])} --> "
                f"{srt_timecode(line['to'])}\n{line['content']}\n\n")
    return out


def main_a():
    mixin = get_wbi_key(NAV)
    print('mixin_key:', mixin)

    # Fixed-ts sign of a playurl request (deterministic dm_params).
    params = {'bvid': 'BV13x41117TL', 'cid': '111', 'fnval': 4048,
              **DM_PARAMS, 'try_look': 1}
    signed, query = sign_wbi(params, mixin, wts=1700000000)
    print('sign_query:', query)
    print('sign_w_rid:', signed['w_rid'])
    print('sign_dm_img_inter_stripped:', signed['dm_img_inter'])

    # Strip/urlencode edge cases: !'()* removed, space -> +, / -> %2F.
    edge, edge_query = sign_wbi({'a': "x!y'z(1)* 2/3"}, mixin, wts=1)
    print('sign_edge_query:', edge_query)
    print('sign_edge_w_rid:', edge['w_rid'])

    formats, missing = extract_formats(PLAY_INFO)
    print('formats_count:', len(formats))
    for f in formats:
        print('format:', json.dumps(f, ensure_ascii=False, sort_keys=True))
    print('missing_formats:', missing)
    print('duration:', PLAY_INFO['timelength'] / 1000)

    legacy, legacy_missing = extract_formats(LEGACY_PLAY_INFO)
    print('legacy_format:', json.dumps(legacy[0], ensure_ascii=False,
                                       sort_keys=True))
    print('legacy_missing:', legacy_missing)

    print('srt:')
    print(json2srt(SUB_JSON), end='')
    print('danmaku_url:', 'https://comment.bilibili.com/111.xml')
    print('old_archive_id:', 'bilibili 8903802_part1')
    print('anthology_title_p2:', f'Anthology p{2:02d} Second')
    print('cheese_title:', ' - '.join(['1', '课程先导片']))
    print('bangumi_title:', ' '.join(['12', 'forever']))
    print('http_chunk_size:', 10 << 20)




"""Oracle fragment for bilibili part B of group32 (ytdlp.cpp).

Plain-Python replication of the upstream bilibili.py (lines 1331-2119)
transformations that decide the expected values in
group32_draft_b_test.cpp: entry building, eager pagination counts,
metadata mapping, audio format mapping, search slicing, player/dynamic
redirects. Same canned fixtures as the C++ test; no network, no upstream
import.

Usage: python3 group32_draft_b_oracle.py
Prints one `case: {json}` line per case with the expected info dict
(entries abbreviated to url/ie_key/id[/album]).
"""
import json
import math
import re

# ---- fixtures (same canned JSON as group32_draft_b_test.cpp) ----

SPACE_VIDEO_PAGES = [
    {'list': {'vlist': [
        {'bvid': 'BV1aaa111111', 'mid': 3985676},
        {'bvid': 'BV1hidden000', 'mid': 3985676,
         'meta': {'attribute': 156, 'id': 3958082}},
    ]}, 'page': {'ps': 2, 'count': 3}},
    {'list': {'vlist': [
        {'bvid': 'BV1bbb222222', 'mid': 3985676},
    ]}, 'page': {'ps': 2, 'count': 3}},
]
SPACE_AUDIO_PAGES = [
    {'pageCount': 2, 'pageSize': 2, 'data': [{'id': 1001}, {'id': 1002}]},
    {'pageCount': 2, 'pageSize': 2, 'data': [{'id': 1003}]},
]
COLLECTION_PAGES = [
    {'archives': [{'bvid': 'BV1col111111'}, {'bvid': 'BV1col222222'}],
     'page': {'page_size': 2, 'total': 3},
     'meta': {'name': '合集·《黑神话悟空》流程解说',
              'description': '黑神话悟空 相关节目', 'mid': 2142762,
              'ptime': 1700000000,
              'cover': 'https://archive.biliimg.com/bfs/archive/cover.jpg'}},
    {'archives': [{'bvid': 'BV1col333333'}],
     'page': {'page_size': 2, 'total': 3},
     'meta': {'name': '合集·《黑神话悟空》流程解说',
              'description': '黑神话悟空 相关节目', 'mid': 2142762,
              'ptime': 1700000000,
              'cover': 'https://archive.biliimg.com/bfs/archive/cover.jpg'}},
]
SERIES_META = {'name': '直播回放', 'description': '直播回放',
               'mid': 1958703906, 'ctime': 1637985853, 'mtime': 1700000001}
SERIES_PAGES = [
    {'archives': [{'bvid': 'BV1ser111111'}, {'bvid': 'BV1ser222222'}],
     'page': {'size': 2, 'total': 3}},
    {'archives': [{'bvid': 'BV1ser333333'}],
     'page': {'size': 2, 'total': 3}},
]
FAV_INFO = {'title': '【V2】（旧）', 'intro': '',
            'upper': {'name': '晓月春日', 'mid': 84912},
            'ctime': 1604905176, 'mtime': 1700000002,
            'cover': 'http://i0.hdslb.com/bfs/archive/fav.jpg',
            'cnt_info': {'play': 12345, 'thumb_up': 678}}
FAV_IDS = [{'bvid': 'BV1fav111111'}, {'bvid': 'BV1fav222222'}]
WATCHLATER = [{'bvid': 'BV1later1111'}, {'bvid': 'BV1later2222'}]
MEDIALIST_PAGES = [
    {'media_list': [{'id': 11, 'bv_id': 'BV1med111111'},
                    {'id': 12, 'bv_id': 'BV1med222222'}], 'has_more': True},
    {'media_list': [{'id': 13, 'bv_id': 'BV1med333333'}], 'has_more': False},
]
CATEGORY_PAGES = [
    {'archives': [{'bvid': 'BV1cat111111'}, {'bvid': 'BV1cat222222'}],
     'page': {'count': 3, 'size': 2}},
    {'archives': [{'bvid': 'BV1cat333333'}],
     'page': {'count': 3, 'size': 2}},
]
SEARCH_PAGES = [
    [{'arcurl': 'https://www.bilibili.com/video/BV1sea111111', 'aid': 111},
     {'arcurl': 'https://www.bilibili.com/video/BV1sea222222', 'aid': 222}],
    [{'arcurl': 'https://www.bilibili.com/video/BV1sea333333', 'aid': 333}],
    None,
]
AUDIO_PLAY = {'cdns': ['https://cdn.example.com/audio/1003142.m4a'],
              'size': 4567890}
AUDIO_SONG = {'title': '【tsukimi】YELLOW / 神山羊', 'author': 'tsukimi',
              'intro': 'YELLOW的mp3版！', 'duration': 183,
              'lyric': 'https://cdn.example.com/audio/1003142.lrc',
              'cover': 'https://i0.hdslb.com/bfs/audio/cover.jpg',
              'passtime': 1564836614, 'uname': '十六夜tsukimiつきみぐ',
              'statistic': {'comment': 42, 'play': 98765}}
ALBUM_SONGS = [{'id': 1003142}, {'id': 1003143}, {'title': 'no id'}]
ALBUM_INFO = {'title': '新曲推荐', 'intro': '每天11:00更新，为你推送最新音乐'}


# ---- replicated transforms ----

def url_result(url, ie_key=None, video_id=None, **extra):
    out = dict(extra)
    if ie_key:
        out['ie_key'] = ie_key
    if video_id is not None:
        out['id'] = video_id
    out['_type'] = 'url'
    out['url'] = url
    return out


def video_entry(bvid):
    return url_result(f'https://www.bilibili.com/video/{bvid}',
                      'BiliBili', bvid)


def get_entries(items, ending_key='bvid'):
    # BilibiliSpaceListBaseIE._get_entries (traverse {str} filter)
    return [video_entry(item[ending_key]) for item in items
            if isinstance(item.get(ending_key), str)]


def eager_pages(pages, page_count):
    """InAdvancePagedList/OnDemandPagedList, eagerly: first page fetched
    once, then pages 1..page_count-1."""
    assert page_count == len(pages), (page_count, len(pages))
    return pages[:page_count]


def space_video():
    first = SPACE_VIDEO_PAGES[0]
    page_count = math.ceil(first['page']['count'] / first['page']['ps'])
    entries = []
    for page in eager_pages(SPACE_VIDEO_PAGES, page_count):
        for entry in page['list']['vlist']:
            if (entry.get('meta') or {}).get('attribute') == 156:
                entries.append(url_result(
                    f'https://space.bilibili.com/{entry["mid"]}/lists/'
                    f'{entry["meta"]["id"]}?type=season',
                    'BilibiliCollectionList',
                    f'{entry["mid"]}_{entry["meta"]["id"]}'))
            else:
                entries.append(video_entry(entry['bvid']))
    return {'_type': 'playlist', 'id': '3985676', 'entries': entries}


def space_audio():
    page_count = SPACE_AUDIO_PAGES[0]['pageCount']
    entries = []
    for page in eager_pages(SPACE_AUDIO_PAGES, page_count):
        for entry in page.get('data') or []:
            entries.append(url_result(
                f'https://www.bilibili.com/audio/au{entry["id"]}',
                'BilibiliAudio', str(entry['id'])))
    return {'_type': 'playlist', 'id': '313580179', 'entries': entries}


def collection():
    first = COLLECTION_PAGES[0]
    page_count = math.ceil(first['page']['total']
                           / first['page']['page_size'])
    entries = []
    for page in eager_pages(COLLECTION_PAGES, page_count):
        entries += get_entries(page['archives'])
    meta = first['meta']
    return {'_type': 'playlist', 'id': '2142762_3662502',
            'title': meta['name'], 'description': meta['description'],
            'uploader': '老戴在此',  # scraped from space page <title>
            'uploader_id': str(meta['mid']), 'timestamp': meta['ptime'],
            'thumbnail': meta['cover'], 'entries': entries}


def series():
    first = SERIES_PAGES[0]
    page_count = math.ceil(first['page']['total'] / first['page']['size'])
    entries = []
    for page in eager_pages(SERIES_PAGES, page_count):
        entries += get_entries(page['archives'])
    return {'_type': 'playlist', 'id': '1958703906_547718',
            'title': SERIES_META['name'],
            'description': SERIES_META['description'],
            'uploader': '靡烟miya',
            'uploader_id': str(SERIES_META['mid']),
            'timestamp': SERIES_META['ctime'],
            'modified_timestamp': SERIES_META['mtime'],
            'entries': entries}


def favorites():
    info = FAV_INFO
    return {'_type': 'playlist', 'id': '1103407912',
            'title': info['title'], 'description': info['intro'],
            'uploader': info['upper']['name'],
            'uploader_id': str(info['upper']['mid']),
            'timestamp': info['ctime'],
            'modified_timestamp': info['mtime'],
            'thumbnail': info['cover'],
            'view_count': info['cnt_info']['play'],
            'like_count': info['cnt_info']['thumb_up'],
            'entries': get_entries(FAV_IDS)}


def watchlater():
    # No DedeUserID cookie -> id defaults to 'watchlater'.
    return {'_type': 'playlist', 'id': 'watchlater', 'title': '稍后再看',
            'entries': get_entries(WATCHLATER)}


def playlist_series():
    entries, oid = [], None
    for page in MEDIALIST_PAGES:  # cursor: oid = last id, until !has_more
        entries += get_entries(page['media_list'], ending_key='bv_id')
        oid = page['media_list'][-1]['id']
        if not page.get('has_more', False):
            break
    assert oid == 13
    # id = f'{type}_{biz_id}' from __INITIAL_STATE__ (5_547718)
    return {'_type': 'playlist', 'id': '5_547718', 'title': '直播回放',
            'uploader': '靡烟miya', 'uploader_id': '1958703906',
            'timestamp': 1637985853, 'entries': entries}


def category():
    rid_map = {'kichiku': {'mad': 26, 'manual_vocaloid': 126, 'guide': 22,
                           'theatre': 216, 'course': 127}}
    assert rid_map['kichiku']['mad'] == 26
    first = CATEGORY_PAGES[0]
    num_pages = math.ceil(first['page']['count'] / first['page']['size'])
    entries = []
    for page in eager_pages(CATEGORY_PAGES, num_pages):
        entries += get_entries(page['archives'])
    return {'_type': 'playlist', 'id': 'kichiku: mad',
            'title': 'kichiku: mad', 'entries': entries}


def search(limit):
    out = []
    for videos in SEARCH_PAGES:
        if not videos:
            break
        for video in videos:
            if limit is not None and len(out) >= limit:
                return out
            out.append(url_result(video['arcurl'], 'BiliBili',
                                  str(video['aid'])))
    return out


def audio():
    url = 'https://www.bilibili.com/audio/au1003142'
    formats = [{'url': AUDIO_PLAY['cdns'][0],
                'filesize': AUDIO_PLAY['size'], 'vcodec': 'none',
                'downloader_options': {'http_chunk_size': 10 << 20},
                'http_headers': {'Referer': url}}]
    song, statistic = AUDIO_SONG, AUDIO_SONG['statistic']
    return {'id': '1003142', 'title': song['title'], 'formats': formats,
            'artist': song['author'],
            'comment_count': statistic['comment'],
            'description': song['intro'], 'duration': song['duration'],
            'subtitles': {'origin': [{'url': song['lyric']}]},
            'thumbnail': song['cover'], 'timestamp': song['passtime'],
            'uploader': song['uname'], 'view_count': statistic['play']}


def album():
    entries = []
    for song in ALBUM_SONGS:
        sid = str(song['id']) if song.get('id') is not None else None
        if not sid:
            continue
        entries.append(url_result(
            'https://www.bilibili.com/audio/au' + sid,
            'BilibiliAudio', sid, album=ALBUM_INFO['title']))
    return {'_type': 'playlist', 'id': '10624',
            'title': ALBUM_INFO['title'],
            'description': ALBUM_INFO['intro'], 'entries': entries}


def player():
    return url_result('http://www.bilibili.tv/video/av92494333/',
                      'BiliBili', '92494333')


def dynamic(jump_url):
    # url_or_none + _proto_relative_url
    if not jump_url:
        raise ValueError('No valid video URL found')
    if jump_url.startswith('//'):
        jump_url = 'https:' + jump_url
    return url_result(jump_url)


# suitable/match_id expectations: (url, ie_key, match_id or None)
# Registration order puts SeriesList before CollectionList (C++ deviation).
VALID_URLS = [
    (r'https?://space\.bilibili\.com/(?P<id>\d+)(?P<video>(?:/upload)?/video)?/?(?:[?#]|$)',
     'BilibiliSpaceVideo'),
    (r'https?://space\.bilibili\.com/(?P<id>\d+)/(?:upload/)?audio',
     'BilibiliSpaceAudio'),
    (r'https?://space\.bilibili\.com/(?P<mid>\d+)/channel/seriesdetail/?\?\bsid=(?P<sid>\d+)',
     'BilibiliSeriesList'),
    (r'https?://space\.bilibili\.com/(?P<mid>\d+)/lists/(?P<sid>\d+)/?\?(?:[^#]+&)?type=series(?:[&#]|$)',
     'BilibiliSeriesList'),
    (r'https?://space\.bilibili\.com/(?P<mid>\d+)/channel/collectiondetail/?\?sid=(?P<sid>\d+)',
     'BilibiliCollectionList'),
    (r'https?://space\.bilibili\.com/(?P<mid>\d+)/lists/(?P<sid>\d+)',
     'BilibiliCollectionList'),
    (r'https?://(?:space\.bilibili\.com/\d+/favlist/?\?fid=|(?:www\.)?bilibili\.com/medialist/detail/ml)(?P<id>\d+)',
     'BilibiliFavoritesList'),
    (r'https?://(?:www\.)?bilibili\.com/watchlater/?(?:[?#]|$)',
     'BilibiliWatchlater'),
    (r'https?://(?:www\.)?bilibili\.com/(?:medialist/play|list)/(?P<id>\w+)',
     'BilibiliPlaylist'),
    (r'https?://(?:www\.)?bilibili\.com/v/[a-zA-Z]+/[a-zA-Z]+',
     'BilibiliCategory'),
    (r'bilisearch(?P<prefix>|[1-9][0-9]*|all):(?P<query>[\s\S]+)',
     'BiliBiliSearch'),
    (r'https?://(?:www\.)?bilibili\.com/audio/au(?P<id>\d+)',
     'BilibiliAudio'),
    (r'https?://(?:www\.)?bilibili\.com/audio/am(?P<id>\d+)',
     'BilibiliAudioAlbum'),
    (r'https?://player\.bilibili\.com/player\.html\?.*?\baid=(?P<id>\d+)',
     'BiliBiliPlayer'),
    (r'https?://(?:t\.bilibili\.com|(?:www\.)?bilibili\.com/opus)/(?P<id>\d+)',
     'BiliBiliDynamic'),
]
DISPATCH_CASES = [
    'https://space.bilibili.com/3985676/video',
    'https://space.bilibili.com/3985676',
    'https://space.bilibili.com/313580179/upload/audio',
    'https://space.bilibili.com/2142762/lists/3662502?type=season',
    'https://space.bilibili.com/1958703906/lists/547718?type=series',
    'https://space.bilibili.com/84912/favlist?fid=1103407912&ftype=create',
    'https://www.bilibili.com/medialist/detail/ml1103407912',
    'https://www.bilibili.com/watchlater/#/list',
    'https://www.bilibili.com/list/1958703906?sid=547718',
    'https://www.bilibili.com/v/kichiku/mad',
    'bilisearch3:test query',
    'https://www.bilibili.com/audio/au1003142',
    'https://www.bilibili.com/audio/am10624',
    'http://player.bilibili.com/player.html?aid=92494333&cid=157926707',
    'https://t.bilibili.com/998134289197432852',
    'https://www.bilibili.com/opus/998134289197432852',
]


def dispatch(url):
    for pattern, ie_key in VALID_URLS:
        m = re.match(pattern, url)
        if m:
            return ie_key, m.groupdict().get('id')
    return None, None


def main_b():
    cases = [
        ('dispatch', {url: dispatch(url) for url in DISPATCH_CASES}),
        ('space_video', space_video()),
        ('space_audio', space_audio()),
        ('collection', collection()),
        ('series', series()),
        ('favorites', favorites()),
        ('watchlater', watchlater()),
        ('playlist_series', playlist_series()),
        ('category', category()),
        ('search2', search(2)),
        ('search_all', search(None)),
        ('audio', audio()),
        ('album', album()),
        ('player', player()),
        ('dynamic', dynamic('https://www.bilibili.com/video/BV1TAmBYVEJr')),
        ('dynamic_orig', dynamic('//www.bilibili.com/video/BV1orig11111')),
    ]
    for name, expected in cases:
        print(f'{name}: {json.dumps(expected, ensure_ascii=False)}')




"""Oracle fragment for group32 part C (bilibili BiliIntl/BiliIntlSeries/
BiliLive) of ytdlp.cpp.

Plain-Python replication of the upstream bilibili.py transforms in scope
(lines 2120-2677) that decide the expected values in
group32_draft_c_test.cpp, using the same canned fixtures. No network, no
yt-dlp import. There is no appkey/appsecret signing in this upstream
range, so no sign replication (and no secret) is needed.

Usage: python3 group32_draft_c_oracle.py [case ...]
Cases: intl ugc fallback comments codes series live (default: all).
Prints the expected values and asserts them.
"""
import re
import sys
from datetime import datetime, timezone


def unified_timestamp(s):
    if s is None:
        return None
    if isinstance(s, (int, float)):
        return int(s)
    return int(datetime.fromisoformat(s).replace(
        tzinfo=timezone.utc).timestamp())


def srt_timecode(seconds):
    ms = round(seconds * 1000)
    h, ms = divmod(ms, 3600000)
    m, ms = divmod(ms, 60000)
    sec, ms = divmod(ms, 1000)
    return f'{h:02d}:{m:02d}:{sec:02d},{ms:03d}'


def determine_ext(url):
    m = re.search(r'\.([A-Za-z0-9]+)(?:[?#]|$)', url)
    return m.group(1) if m else 'unknown_video'


def parse_count(s):
    return int(s.replace(',', '')) if isinstance(s, str) else s


# ---- fixtures (same as group32_draft_c_test.cpp) ----

EP_DETAIL = {
    'title_display': 'E2 - The First Night', 'title': 'Plain Title',
    'desc': 'Episode description.',
    'cover': 'https://pic.bstarstatic.com/ogv/cover.png',
    'formatted_pub_date': '2020-10-09 16:05:00',
}
UGC_DATA = {
    'title': 'UGC Trailer', 'desc': 'UGC description.',
    'cover': 'https://pic.bstarstatic.com/ugc/thumb.jpg',
    'formatted_pub_date': '2022-11-08 12:38:44',
}
SKIP = {'opening_start_time': 76242, 'opening_end_time': 161161,
        'ending_start_time': 1325742, 'ending_end_time': 1403903}
PLAYURL = {
    'video': [
        {'video_resource': {'url': 'https://cdn.example.com/v1080.mp4',
                            'width': 1920, 'height': 1080,
                            'bandwidth': 4500000, 'codecs': 'avc1.640028',
                            'size': 123456789},
         'stream_info': {'desc_words': '1080P'}},
        {'video_resource': {'url': 'https://cdn.example.com/v720.mp4',
                            'width': 1280, 'height': 720,
                            'bandwidth': 2000000, 'codecs': 'avc1.64001F',
                            'size': 54321098},
         'stream_info': {'desc_words': '720P'}},
        {'video_resource': {'width': 640, 'height': 360},
         'stream_info': {'desc_words': '360P'}},
    ],
    'audio_resource': [
        {'url': 'https://cdn.example.com/a128.mp4', 'bandwidth': 128000,
         'codecs': 'mp4a.40.2', 'size': 3456789},
        {'bandwidth': 64000, 'codecs': 'mp4a.40.5'},
    ],
}
SUBTITLE_LIST = {
    'subtitles': [
        {'lang_key': 'en', 'lang': 'English',
         'url': 'https://cdn.example.com/subs/en.ass',
         'ass': {'url': 'https://cdn.example.com/subs/en.ass'},
         'srt': {'url': 'https://cdn.example.com/subs/en.json'}},
        {'lang_key': 'fr', 'url': 'https://cdn.example.com/subs/fr.vtt'},
    ],
    'video_subtitle': [
        {'lang_key': 'id', 'url': 'https://cdn.example.com/subs/id.ass'},
    ],
}
SUBTITLE_JSON = {'body': [
    {'from': 0, 'to': 1.0, 'content': 'dropped: from=0'},
    {'from': 1.5, 'to': 3.25, 'content': 'Hello'},
    {'from': 4.0, 'to': 5.0, 'content': ''},
    {'from': 65.0, 'to': 66.5, 'content': 'World'},
]}
SEASON = {
    'title': 'TONIKAWA: Over the Moon For You',
    'description': 'Series description.',
    'styles': [{'title': 'Slice of life'}, {'title': 'Comedy'},
               {'title': 'Romance'}],
    'horizontal_cover': 'https://pic.bstarstatic.com/ogv/season.png',
    'view': '123,456',
}
SERIES_SECTIONS = [
    {'episodes': [
        dict(episode_id=341736, **EP_DETAIL),
        {'episode_id': 341737, 'title_display': 'E3 - Next', 'desc': 'Third.',
         'cover': 'https://pic.bstarstatic.com/ogv/cover3.png',
         'formatted_pub_date': '2020-10-16 16:05:00'},
    ]},
    {'episodes': [
        {'episode_id': 341738, 'title': 'Special', 'desc': 'Special desc.'},
    ]},
]
FALLBACK_SECTIONS = [{'episodes': [
    {'episode_id': 11005005, 'title_display': 'E2 - Other'},
    {'episode_id': 11005006, 'title_display': 'E3 - Who?',
     'desc': 'Fallback description.',
     'cover': 'https://pic.bstarstatic.com/ogv/fallback.png',
     'formatted_pub_date': '2021-12-19 16:05:00'},
]}]
COMMENTS_ROOT = [
    [{'rpid': 9001, 'count': 1, 'like_count': 42,
      'ctime_text': '2020-10-10 00:00:00',
      'member': {'name': 'Alice', 'mid': 111, 'type': 1,
                 'face': 'https://cdn.example.com/alice.jpg'},
      'content': {'message': 'First!'}}],
    [{'rpid': 9002, 'count': 0, 'like_count': 3,
      'ctime_text': '2020-10-11 00:00:00',
      'member': {'name': 'Bob', 'mid': 222, 'type': 0,
                 'face': 'https://cdn.example.com/bob.jpg'},
      'content': {'message': 'Second page'}}],
]
COMMENTS_DETAIL = [
    {'rpid': 9003, 'parent': 9001, 'like_count': 5,
     'ctime_text': '2020-10-10 01:00:00',
     'member': {'name': 'Carol', 'mid': 333,
                'face': 'https://cdn.example.com/carol.jpg'},
     'content': {'message': 'Reply!'}},
]
LIVE_FORMATS = {
    80: {'format_id': 'low', 'format_note': '流畅'},
    150: {'format_id': 'high_res', 'format_note': '高清'},
    250: {'format_id': 'ultra_high_res', 'format_note': '超清'},
    400: {'format_id': 'blue_ray', 'format_note': '蓝光'},
    10000: {'format_id': 'source', 'format_note': '原画'},
    20000: {'format_id': '4K', 'format_note': '4K'},
    30000: {'format_id': 'dolby', 'format_note': '杜比'},
}
# qn -> stream_data['playurl_info']['playurl']['stream'] (+ live_time)
LIVE_STREAMS = {
    80: [{'format': [{'format_name': 'flv', 'codec': [
        {'codec_name': 'avc', 'current_qn': 80,
         'base_url': '/live/196.flv?',
         'url_info': [{'host': 'https://cdn1.example.com', 'extra': 'token=a'},
                      {'host': 'https://cdn2.example.com', 'extra': 'token=b'}]},
        {'codec_name': 'hevc', 'current_qn': 400,
         'base_url': '/live/196-hevc.flv?',
         'url_info': [{'host': 'https://cdn1.example.com', 'extra': 'token=c'}]},
    ]}]}],
    400: [{'format': [{'format_name': 'ts', 'codec': [
        {'codec_name': 'avc', 'current_qn': 400,
         'base_url': '/live/196.m3u8?',
         'url_info': [{'host': 'https://cdn1.example.com', 'extra': 'token=d'}]},
    ]}]}],
    10000: [{'format': [{'format_name': 'flv', 'codec': [
        {'codec_name': 'avc', 'current_qn': 10000,
         'base_url': '/live/196-source.flv?',
         'url_info': [{'host': 'https://cdn1.example.com', 'extra': 'token=e'}]},
    ]}]}],
}


# ---- replicated transforms ----

def parse_video_metadata(video_data):
    m = re.search(r'^E(\d+)(?:$| - )',
                  video_data.get('title_display') or '')
    return {
        'title': video_data.get('title_display') or video_data.get('title'),
        'description': video_data.get('desc'),
        'thumbnail': video_data.get('cover'),
        'timestamp': unified_timestamp(video_data.get('formatted_pub_date')),
        'episode_number': int(m.group(1)) if m else None,
    }


def get_formats(playurl):
    formats = []
    for vid in playurl.get('video') or []:
        res = vid.get('video_resource') or {}
        info = vid.get('stream_info') or {}
        if not res.get('url'):
            continue
        formats.append({
            'url': res['url'], 'ext': 'mp4',
            'format_note': info.get('desc_words'),
            'width': res.get('width'), 'height': res.get('height'),
            'vbr': res.get('bandwidth'), 'acodec': 'none',
            'vcodec': res.get('codecs'), 'filesize': res.get('size'),
        })
    for aud in playurl.get('audio_resource') or []:
        if not aud.get('url'):
            continue
        formats.append({
            'url': aud['url'], 'ext': 'mp4', 'abr': aud.get('bandwidth'),
            'acodec': aud.get('codecs'), 'vcodec': 'none',
            'filesize': aud.get('size'),
        })
    return formats


def json2srt(data):
    lines = [line for line in data.get('body') or []
             if line['content'] and line['from'] and line['to']]
    return '\n\n'.join(
        f"{i + 1}\n{srt_timecode(line['from'])} --> "
        f"{srt_timecode(line['to'])}\n{line['content']}"
        for i, line in enumerate(lines))


def get_subtitles(sub_json):
    subtitles, fetched, warnings = {}, set(), []
    subs = (sub_json.get('subtitles') or []) + \
        (sub_json.get('video_subtitle') or [])
    for sub in subs:
        urls = [sub.get('url'),
                (sub.get('ass') or {}).get('url'),
                (sub.get('srt') or {}).get('url')]
        for url in urls:
            if not url or url in fetched:
                continue
            fetched.add(url)
            ext = determine_ext(url)
            lang = sub.get('lang_key') or 'en'
            if ext == 'ass':
                subtitles.setdefault(lang, []).append(
                    {'ext': 'ass', 'url': url})
            elif ext == 'json':
                subtitles.setdefault(lang, []).append(
                    {'ext': 'srt', 'data': json2srt(SUBTITLE_JSON)})
            else:
                warnings.append('Unexpected subtitle extension')
    return subtitles, warnings


def chapters_from_skip(skip):
    # float_or_none(ms, 1000): milliseconds -> seconds
    return [
        {'start_time': skip['opening_start_time'] / 1000,
         'end_time': skip['opening_end_time'] / 1000, 'title': 'Intro'},
        {'start_time': skip['ending_start_time'] / 1000,
         'end_time': skip['ending_end_time'] / 1000, 'title': 'Outro'},
    ]


def comment(reply, is_root):
    out = {
        'author': reply['member']['name'],
        'author_id': reply['member']['mid'],
        'author_thumbnail': reply['member']['face'],
        'text': reply['content']['message'],
        'id': reply['rpid'],
        'like_count': reply.get('like_count'),
        'timestamp': unified_timestamp(reply.get('ctime_text')),
    }
    if is_root:
        out['author_is_uploader'] = bool(reply['member'].get('type'))
    else:
        out['parent'] = reply.get('parent')
    return out


def call_api_code(code, message, ie_name='BiliIntl',
                  errnote='Unable to download JSON metadata'):
    """Returns ('login'|'geo'|'warn', errmsg) or None for code 0."""
    if not code:
        return None
    if code in (10004004, 10004005, 10023006):
        return ('login', 'Login required')
    if code == 10004001:
        return ('geo', 'geo restricted')
    if message and str(code) != message:
        return ('warn', f'{errnote}: {ie_name} said: {message}')
    return ('warn', errnote)


def live_formats():
    quality = {qn: i for i, qn in enumerate(LIVE_FORMATS)}
    formats, live_time = [], None
    for qn in LIVE_FORMATS:
        stream_data = {'stream': LIVE_STREAMS.get(qn, [])}
        if qn == 30000:
            stream_data['live_time'] = 1650802769
        live_time = stream_data.get('live_time')  # last response wins
        for stream in stream_data['stream']:
            for fmt in stream['format']:
                for codec in fmt.get('codec') or []:
                    if codec.get('current_qn') != qn:
                        continue
                    for url_info in codec['url_info']:
                        formats.append({
                            'url': url_info['host'] + codec['base_url']
                                   + url_info['extra'],
                            'ext': fmt.get('format_name'),
                            'vcodec': codec.get('codec_name'),
                            'quality': quality[qn],
                            **LIVE_FORMATS[qn],
                        })
    return formats, live_time


# ---- cases ----

def case_intl():
    meta = parse_video_metadata(EP_DETAIL)
    print('intl metadata:', meta)
    assert meta == {'title': 'E2 - The First Night',
                    'description': 'Episode description.',
                    'thumbnail': 'https://pic.bstarstatic.com/ogv/cover.png',
                    'timestamp': 1602259500, 'episode_number': 2}
    formats = get_formats(PLAYURL)
    print('intl formats:', formats)
    assert len(formats) == 3
    assert formats[0]['format_note'] == '1080P'
    assert formats[0]['vbr'] == 4500000 and formats[0]['acodec'] == 'none'
    assert formats[2]['abr'] == 128000 and formats[2]['vcodec'] == 'none'
    chapters = chapters_from_skip(SKIP)
    print('intl chapters:', chapters)
    assert chapters[0] == {'start_time': 76.242, 'end_time': 161.161,
                           'title': 'Intro'}
    assert chapters[1]['start_time'] == 1325.742
    subs, warnings = get_subtitles(SUBTITLE_LIST)
    print('intl subtitles:', subs, 'warnings:', warnings)
    assert [s['ext'] for s in subs['en']] == ['ass', 'srt']  # ass deduped
    assert subs['en'][1]['data'] == (
        '1\n00:00:01,500 --> 00:00:03,250\nHello\n\n'
        '2\n00:01:05,000 --> 00:01:06,500\nWorld')
    assert len(subs['id']) == 1 and 'fr' not in subs
    assert warnings == ['Unexpected subtitle extension']


def case_ugc():
    meta = parse_video_metadata(UGC_DATA)
    print('ugc metadata:', meta)
    assert meta['title'] == 'UGC Trailer'
    assert meta['timestamp'] == 1667911124
    assert meta['episode_number'] is None


def case_fallback():
    episodes = [ep for s in FALLBACK_SECTIONS for ep in s['episodes']]
    video_data = next(ep for ep in episodes
                      if str(ep['episode_id']) == '11005006')
    meta = parse_video_metadata(video_data)
    print('fallback metadata:', meta)
    assert meta['title'] == 'E3 - Who?' and meta['episode_number'] == 3


def case_comments():
    comments = []
    for page in COMMENTS_ROOT:
        for reply in page:
            comments.append(comment(reply, True))
            if reply.get('count'):
                comments.extend(comment(r, False) for r in COMMENTS_DETAIL)
    print('comments:', comments)
    assert [c['author'] for c in comments] == ['Alice', 'Carol', 'Bob']
    assert comments[0]['author_is_uploader'] is True
    assert comments[0]['timestamp'] == 1602288000
    assert comments[1]['parent'] == 9001
    assert 'author_is_uploader' not in comments[1]
    assert comments[2]['author_is_uploader'] is False


def case_codes():
    assert call_api_code(0, '0') is None
    assert call_api_code(10004004, 'login required')[0] == 'login'
    assert call_api_code(10023006, 'x')[0] == 'login'
    assert call_api_code(10004001, 'geo')[0] == 'geo'
    kind, msg = call_api_code(12345, 'something odd')
    print('warn code:', kind, msg)
    assert (kind, msg) == (
        'warn', 'Unable to download JSON metadata: BiliIntl said: '
                'something odd')
    assert call_api_code(12345, '12345') == (
        'warn', 'Unable to download JSON metadata')


def case_series():
    entries = []
    for section in SERIES_SECTIONS:
        for ep in section['episodes']:
            entries.append({
                'url': 'https://www.bilibili.tv/en/play/34613/'
                       + str(ep['episode_id']),
                'ie_key': 'BiliIntl', 'id': str(ep['episode_id']),
                'smuggled': parse_video_metadata(ep),
            })
    print('series entries:', entries)
    assert [e['id'] for e in entries] == ['341736', '341737', '341738']
    assert entries[0]['smuggled']['episode_number'] == 2
    categories = [s['title'] for s in SEASON['styles']]
    print('series categories:', categories,
          'view_count:', parse_count(SEASON['view']))
    assert categories == ['Slice of life', 'Comedy', 'Romance']
    assert parse_count(SEASON['view']) == 123456


def case_live():
    formats, live_time = live_formats()
    print('live formats:', formats, 'timestamp:', live_time)
    assert len(formats) == 4  # hevc current_qn mismatch skipped
    assert formats[0] == {
        'url': 'https://cdn1.example.com/live/196.flv?token=a',
        'ext': 'flv', 'vcodec': 'avc', 'quality': 0,
        'format_id': 'low', 'format_note': '流畅'}
    assert formats[1]['url'].endswith('cdn2.example.com/live/196.flv?token=b')
    assert formats[2]['ext'] == 'ts' and formats[2]['quality'] == 3
    assert formats[2]['format_id'] == 'blue_ray'
    assert formats[3]['quality'] == 4
    assert formats[3]['format_id'] == 'source'
    assert live_time == 1650802769  # from last (qn=30000) response


CASES = {'intl': case_intl, 'ugc': case_ugc, 'fallback': case_fallback,
         'comments': case_comments, 'codes': case_codes,
         'series': case_series, 'live': case_live}


if __name__ == '__main__':
    main_a(); main_b()
    for _n,_f in CASES.items(): _f(); print(f'case {_n}: OK')
