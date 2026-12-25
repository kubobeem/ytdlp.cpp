"""Oracle for the C++ group35 port: run Python yt-dlp's real
extractors (nhk / cbsnews / neteasemusic) on the same fixtures the
C++ tests embed, and dump JSON.

Usage: python3 cpp/scripts/oracle_group35.py [case ...]

The upstream tree in this workspace is ~/workspace/ytdlp-cpp (the
yt_dlp package itself, plus upstream-yt_dlp/ as a read-only copy);
there is no test/helper.py FakeYDL, so a minimal stand-in is defined
below. No real site is contacted: _request_webpage is replaced.
"""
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

M3U8_MEDIA = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-TARGETDURATION:10
#EXT-X-MEDIA-SEQUENCE:0
#EXTINF:10.0,
seg1.ts
#EXTINF:10.0,
seg2.ts
"""

M3U8_ANVATO = """#EXTM3U
#EXT-X-VERSION:3
#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360
https://cdn.example.com/cbs/anvato-6376747-low.m3u8
"""


def _j(obj):
    return json.dumps(obj, ensure_ascii=False)


# ---- nhk ----
NHK_EP_VIDEO = {
    'id': '2049165', 'lang': 'en', 'title': 'Choshi Episode',
    'video_program': {'title': 'Japan Railway Journal'},
    'description': 'Episode description.',
    'first_broadcasted_at': '2025-09-25T10:30:00+09:00',
    'categories': [{'name': 'Biz & Tech'}],
    'tags': [{'name': 'Trains'}, {'name': 'Chiba'}],
    'images': [
        {'url': 'https://cdn.example.com/nhk/ep.jpg', 'width': 1280, 'height': 720},
        {'url': '/nhkworld/en/shows/2049165/images/small.jpg', 'width': '640', 'height': '360'},
    ],
    'url': '/nhkworld/en/shows/2049165/',
    'video': {'url': 'https://cdn.example.com/nhk/episode.m3u8', 'duration': 1680,
              'published_at': '2025-09-28T12:38:00+09:00'},
}
NHK_EP_VIDEO2 = dict(NHK_EP_VIDEO, id='2049166', title='Second Episode',
                     url='/nhkworld/en/shows/2049166/',
                     video={'url': 'https://cdn.example.com/nhk/episode2.m3u8',
                            'duration': 1500, 'published_at': '2025-10-05T12:38:00+09:00'})
NHK_CLIP = {
    'id': '9999011', 'lang': 'en', 'title': None,
    'video_program': {'title': 'Dining with the Chef'},
    'description': 'Clip description.',
    'categories': [{'name': 'Food'}], 'tags': [{'name': 'Washoku'}],
    'images': [{'url': 'https://cdn.example.com/nhk/clip.jpg', 'width': 640, 'height': 360}],
    'url': '/nhkworld/en/shows/9999011/',
    'video': {'url': 'https://cdn.example.com/nhk/clip.m3u8', 'duration': 148,
              'published_at': '2019-01-23T09:00:00+09:00'},
}
NHK_AUDIO = {
    'id': 'livinginjapan-20240901-1', 'lang': 'en', 'title': 'Weekend Hiking',
    'audio_program': {'title': 'Living in Japan'},
    'description': 'Audio description.',
    'categories': [{'name': 'Interactive'}], 'tags': [],
    'images': [{'url': 'https://cdn.example.com/nhk/audio.jpg', 'width': 640, 'height': 360}],
    'url': '/nhkworld/en/shows/audio/livinginjapan-20240901-1/',
    'audio': {'url': '/radio/livinginjapan-20240901-1.m4a'},
}
NHK_EXPIRED = {'id': '2049999', 'lang': 'en', 'title': 'Expired Episode', 'video': {}}
NHK_PROGRAM_VIDEO = {'items': [NHK_EP_VIDEO, NHK_EP_VIDEO2]}
NHK_PROGRAM_AUDIO = {'items': [NHK_AUDIO]}
NHK_PROGRAM_CLIP = {'items': [NHK_CLIP]}
NHK_SUMO_PAGE = ('<html><body><h1 class="pProgramHero__logoText">GRAND SUMO Highlights</h1>'
                 '<p class="pProgramHero__description">Sumo <b>description</b>.</p></body></html>')
NHK_AUDIO_PAGE = ('<html><body><h1 class="tAudioProgramMain__title">Living in Japan</h1>'
                  '<p class="tAudioProgramMain__info">Audio program description.</p></body></html>')
NHK_CLIP_PAGE = ('<html><body><h1 class="p-programDetail__title">Japan Railway Journal</h1>'
                 '<p class="p-programDetail__text">Railway description.</p></body></html>')
NHK_BANGUMI_PAGE = """<html><head><script>
var r_version = "00003";
var r_duration = "0:09:59.999";
var r_upload = "2014-04-02 12:00:00";
programObj.name = "にている かな";
chapterTime.push('0:00');
chapterTime.push('3:20');
chapterTime.push('6:40');
</script></head><body>
<div class="cpTitle"><span>scene 1</span>はじめ</div>
<div class="cpTitle"><span>scene 2</span>なか &amp; つづき</div>
<div class="cpTitle"><span></span>おわり</div>
</body></html>"""
NHK_SUBJECT_PAGE = """<html><body>
<span class="subjectName"><img src="sougou.png">総合的な学習の時間</span>
<a href="/school/sougou/q/">Q</a>
<a href="https://www.nhk.or.jp/school/sougou/rika2/">Rika2</a>
<a href="/school/sougou/q/">Q again</a>
<a href="/school/other/x/">Other</a>
</body></html>"""
NHK_PROGRAMLIST_PAGE = """<html><head><title>Ｑ～こどものための哲学 | NHK for School</title></head>
<body><div class="programDetail"><p>Program list description.</p></div></body></html>"""
NHK_PROGRAMLIST_JSON = {'part': [{'part-video-dasid': 'D0005150191_00000'},
                                 {'part-video-dasid': 'D0005150192_00000'}]}
NHK_CONFIG_XML = """<?xml version="1.0" encoding="UTF-8"?>
<config>
<url_program_detail>//api.example.com/nhk/detail/{broadcastEventId}</url_program_detail>
<url_program_noa>//api.example.com/nhk/noa/{area}.json</url_program_noa>
<data>
<item><area>tokyo</area><areakey>130</areakey>
<r1hls>https://cdn.example.com/nhk/r1.m3u8</r1hls>
<r2hls>https://cdn.example.com/nhk/r2.m3u8</r2hls>
<fmhls>https://cdn.example.com/nhk/fm-tokyo.m3u8</fmhls></item>
<item><area>sapporo</area><areakey>010</areakey>
<r1hls>https://cdn.example.com/nhk/r1-sapporo.m3u8</r1hls>
<r2hls>https://cdn.example.com/nhk/r2.m3u8</r2hls>
<fmhls>https://cdn.example.com/nhk/fm-sapporo.m3u8</fmhls></item>
</data>
</config>"""
NHK_RADIRU_META = {
    'title': 'クラシックの庭', 'corner_name': '特集',
    'thumbnail_url': 'https://cdn.example.com/nhk/series.jpg',
    'radio_broadcast': 'FM・東京', 'series_description': 'Series description.',
    'episodes': [
        {'id': 4251382, 'program_title': 'Fallback Title',
         'program_sub_title': 'Fallback description.',
         'stream_url': 'https://cdn.example.com/nhk/radiru.m3u8',
         'aa_contents_id': 'a;b;r1,130;20250707;20250707063000_20250707083000'},
        {'id': 4251383, 'program_title': 'Second Fallback',
         'program_sub_title': 'Second fallback description.',
         'stream_url': 'https://cdn.example.com/nhk/radiru2.m3u8',
         'aa_contents_id': 'a;b;r1,130;20250708;20250708063000_20250708083000'},
    ],
}
NHK_RADIRU_EXTENDED = {
    'name': 'Extended Title',
    'endDate': '2025-07-07T08:30:00+09:00', 'startDate': '2025-07-07T06:30:00+09:00',
    'duration': 'PT1H59M57S',
    'detailedDescription': {'epg80': 'Short description.', 'epg200': 'Long description.'},
    'misc': {
        'actList': [
            {'role': '出演', 'title': 'ピアノ', 'name': '田添菜穂子'},
            {'role': '出演', 'name': 'Second Person'},
            {'role': '司会', 'name': 'Host Name'},
        ],
        'musicList': [{
            'name': 'Track Name', 'lyricist': 'Lyricist', 'composer': 'Composer',
            'arranger': 'Arranger',
            'byArtist': [{'role': '演奏', 'part': 'ピアノ', 'name': 'Artist Name'}],
            'duration': '3:25', 'label': 'Label', 'code': 'ABC-123',
            'location': 'Tokyo Hall',
        }],
    },
    'about': {
        'eyecatch': {
            'large': {'url': 'https://cdn.example.com/nhk/eyecatch-large.jpg', 'width': 1200, 'height': 675},
            'small': {'url': 'https://cdn.example.com/nhk/eyecatch-small.jpg', 'width': 600, 'height': 338},
            'copyright': {'url': 'https://cdn.example.com/nhk/copyright.jpg'},
        },
        'eyecatchList': [{'main': {'url': 'https://cdn.example.com/nhk/eyecatch-list.jpg',
                                   'width': 800, 'height': 450}}],
        'partOfSeries': {'eyecatch': {'main': {'url': 'https://cdn.example.com/nhk/series-eye.jpg',
                                               'width': 1000, 'height': 563}}},
    },
    'identifierGroup': {
        'radioSeriesName': 'クラシックの庭', 'radioSeriesId': 'LG96ZW5KZ4',
        'radioEpisodeName': '特集「ドボルザークを聴く」(1)', 'radioEpisodeId': 'QP1Q2ZXZY3',
        'genre': [{'name1': '音楽', 'name2': 'クラシック・オペラ'},
                  {'name1': '音楽', 'name2': '室内楽'}],
    },
    'publishedOn': {'broadcastDisplayName': 'NHK FM・東京'},
}
NHK_RADIRU_EXTENDED_ERROR = {'error': {'statuscode': 404, 'message': 'Not Found'}}
NHK_NEWS_META = {'main': {
    'program_name': 'NHKラジオニュース', 'media_name': 'NHKラジオ第1',
    'thumbnail_c': 'https://cdn.example.com/nhk/news.jpg',
    'thumbnail_p': 'https://cdn.example.com/nhk/news-p.jpg',
    'site_detail': 'News description.',
    'detail_list': [
        {'headline_id': '4251212', 'headline_image': 'https://cdn.example.com/nhk/headline.jpg',
         'file_list': [{'file_name': 'https://cdn.example.com/nhk/news.m3u8',
                        'file_title': '午前5時のNHKニュース', 'file_title_sub': 'News subtitle',
                        'open_time': '2025-07-08T05:00:00+09:00',
                        'aa_vinfo4': '20250708050000_20250708051000'}]},
        {'headline_id': '4251213',
         'file_list': [{'file_name': 'https://cdn.example.com/nhk/news2.m3u8',
                        'file_title': '午前6時のNHKニュース', 'file_title_sub': 'Second subtitle',
                        'open_time': '2025-07-08T06:00:00+09:00',
                        'aa_vinfo4': '20250708060000_20250708061000'}]},
    ],
}}
NHK_NOA_TOKYO = {'r1': {'publishedOn': {
    'broadcastDisplayName': 'NHKラジオ第1・東京', 'id': 'bs-r1-130',
    'logo': [{'url': 'https://cdn.example.com/nhk/r1-logo.svg', 'width': 100, 'height': 100}]}}}
NHK_NOA_SAPPORO = {'r3': {'publishedOn': {
    'broadcastDisplayName': 'NHK FM・札幌', 'id': 'bs-r3-010',
    'logo': [{'url': 'https://cdn.example.com/nhk/r3-logo.svg', 'width': 100, 'height': 100}]}}}

# ---- cbsnews ----
# Embed ids are base64(raw-deflate(JSON)) URL-quoted, as upstream expects.
CBS_EMBED_MP4_ID = 'hVDLasMwEPyVsGcjtXmU4nsKPQRC6a30IGvXsVorEl65uBj%2Fe1d2k0uh0U3zWGZmhC%2BHFKAcwSXyDOXbCD4OL1Q%2FI5RAviI8xK18Cqj7tk0utSTEPhOrw3G7ep2RAv4wgiF9XhEktp2LyYWzmuWeOBkfobx%2FeLy7PjH1nckqIdYbtSvAmtkl4aBJKXKptcWzokHcLSkbvLYVa%2B4rVlgPUa47b07EuVaDN2wNqo94Eg%2FfUvKinCT8d8xVl%2B1kmNB5ky6A9jF3%2Fx3234vzvGrRO36SfffRcUA5nrqeJBMZzkvAWhR04WAH0%2Fs0%2FQA%3D'
CBS_EMBED_HLS_ID = 'hVBNT8MwDP0rk89dChtDU%2B9DTAIJTXBCHNLEbcOSJqrTqajqf8fpYBckllveh%2F38RjgZjR6KEUxER1C8j%2BDCcMBqr6EAdCXqR0v8yaDqrY0mWmRil4jF88vd4nVGMvjDMKbxeEE0kupMiMa3YpY7pChdgOL2fntzeWzqO5lUTKzWYpOBkrOLw0ETY6Aiz5VuBQ7stiiUd7kqKae%2BJKGrIfB042SNlM5q9BVbo8VnqNlD15R0Vk4c%2FiukU8%2FdcTG%2BczIyIEOwRs3p82HpAtZvhycW%2FJT87%2FS56qVsTzJ64db9Np1BD9z5LhjymhdW0hJyUJSU6oEVS%2FCXhA1MH9P0DQ%3D%3D'
CBS_ITEM_HLS = {
    'mpxRefId': 'cbsVideoId', 'fulltitle': 'CBS Full Title', 'title': 'CBS Title',
    'dek': 'CBS description.', 'timestamp': 1680000000000, 'duration': 205,
    'captions': 'https://cdn.example.com/cbs/captions.dfxp',
    'images': {'hd': 'https://cdn.example.com/cbs/hd.jpg',
               'sd': 'https://cdn.example.com/cbs/sd.jpg'},
    'type': 'video', 'format': 'application/x-mpegURL',
    'video': 'https://cdn.example.com/cbs/master.m3u8',
    'isFullEpisode': True, 'season': '2023', 'episode': '83',
}
CBS_ITEM_MP4 = {
    'mpxRefId': 'cbsLocalId', 'title': 'Local Title', 'dek': 'Local description.',
    'timestamp': 1680193657000, 'duration': 20,
    'images': {'sd': 'https://cdn.example.com/cbs/local-sd.jpg'},
    'type': 'live', 'format': 'video/mp4',
    'video2': 'https://cdn.example.com/cbs/local.mp4',
}


def cbs_page(item):
    return ('<html><head><meta property="og:title" content="CBS Page Title">'
            '<meta property="og:description" content="CBS page description."></head>'
            '<body><script>CBSNEWS.defaultPayload = '
            + _j({'items': [item]}) + ';</script></body></html>')


CBS_PLAYLIST_PAGE = (
    '<html><head><meta property="og:title" content="Playlist Title">'
    '<meta property="og:description" content="Playlist description."></head><body>'
    '<iframe data-src="https://www.cbsnews.com/embed/video/?v=1#embedOne"></iframe>'
    '<iframe data-src="https://cbsnews.com/embed/video/#embedTwo"></iframe>'
    '</body></html>')
CBS_ANVATO_PAGE = (
    '<html><body><script>CBSNEWS.defaultPayload = {"items":[{}]};</script>'
    '<iframe data-src="https://w3.mp.lura.live/player/prod/v3/anvload.html'
    '?key=eyJ2IjogIjYzNzY3NDciLCAiYW52YWNrIjogImZpeHR1cmUtYW52YWNrIiwgInRva2VuIjogImZpeHR1cmUtdG9rZW4ifQ">'
    '</iframe></body></html>')
CBS_LIVE_RUNDOWN = {'navigation': {'data': [{
    'headline': 'CBS Live Headline', 'rundown_slug': 'LIVE RUNDOWN SLUG',
    'images': {'thumbnail_url_hd': 'https://cdn.example.com/cbs/live.jpg'},
    'videoUrlDAI': 'https://cdn.example.com/cbs/live.m3u8',
    'videoUrl': {'base': 'https://cdn.example.com/cbs/live-base.m3u8'},
}]}}
CBS_NOT_LIVE = {'navigation': {'data': [{'headline': 'Not live'}]}}
CBS_LIVE_VIDEO = {
    'url': 'https://cdn.example.com/cbs/vid,500,800,.csmil/master.m3u8',
    'headline': 'Live Video Title',
    'thumbnail_url_hd': 'https://cdn.example.com/cbs/live-video.jpg',
    'segmentDur': '5:34',
}
F4M = """<?xml version="1.0" encoding="UTF-8"?>
<manifest xmlns="http://ns.adobe.com/f4m/1.0">
  <baseURL>https://cdn.example.com/vod/</baseURL>
  <mimeType>video/mp4</mimeType>
  <media bitrate="800" width="640" height="360" url="low.mp4"/>
  <media bitrate="2500" width="1280" height="720" url="https://other.example.com/high.mp4"/>
</manifest>"""

# ---- neteasemusic ----
NETEASE_SONG = {'code': 200, 'songs': [{
    'id': 550136151, 'name': "It's Ok (Live)", 'transNames': ['Translated Name'],
    'alias': ['Alias Name'], 'artists': [{'name': 'Artist A'}, {'name': 'Artist B'}],
    'album': {'name': 'Album Name', 'artists': [{'name': 'Album Artist'}],
              'publishTime': 1522944000000,
              'picUrl': 'https://cdn.example.com/netease/cover.jpg'},
    'duration': 197000, 'score': 85,
}]}
NETEASE_SONG2 = {'code': 200, 'songs': [{
    'id': 17241424, 'name': 'Opus 28', 'artists': [{'name': "Dustin O'Halloran"}],
    'album': {'name': 'Piano Solos', 'artists': [{'name': "Dustin O'Halloran"}],
              'publishTime': 1158076800000,
              'picUrl': 'https://cdn.example.com/netease/cover2.jpg'},
    'duration': 263000, 'score': 90,
}]}
NETEASE_SONG_GEO = {'code': 200, 'songs': [{
    'id': 32102397, 'name': 'Bad Blood', 'artists': [{'name': 'Taylor Swift'}],
    'album': {'name': 'Bad Blood', 'artists': [{'name': 'Taylor Swift'}],
              'publishTime': 1431792000000,
              'picUrl': 'https://cdn.example.com/netease/cover3.jpg'},
    'duration': 199000, 'score': 88,
}]}
NETEASE_LYRICS = {'code': 200,
                  'lrc': {'lyric': '[00:01.00]First line\n[00:05.50]Second line\n'},
                  'tlyric': {'lyric': '[00:01.00]Translated first\n[00:05.50]Translated second\n'}}
NETEASE_LYRICS_INSTRUMENTAL = {'code': 200,
                               'lrc': {'lyric': '[99:00.00]纯音乐，请欣赏\n'}, 'tlyric': {'lyric': ''}}
# Player API answers keyed by (song_id, level).
NETEASE_PLAYER = {
    ('550136151', 'standard'): {'data': [{'url': 'https://cdn.example.com/netease/song-standard.mp3',
                                          'level': 'standard', 'type': 'mp3', 'br': 128000, 'size': 3152000}]},
    ('550136151', 'higher'): {'data': [{'url': 'https://cdn.example.com/netease/song-higher.mp3',
                                        'level': 'higher', 'type': 'mp3', 'br': 192000, 'size': 4728000}]},
    ('550136151', 'exhigh'): {'data': [{'url': 'https://cdn.example.com/netease/song-exhigh.mp3',
                                        'level': 'exhigh', 'type': 'mp3', 'br': 320000, 'size': 7880000}]},
    # lossless request answered with exhigh: tier exhausted, stop.
    ('550136151', 'lossless'): {'data': [{'url': 'https://cdn.example.com/netease/song-exhigh.mp3',
                                          'level': 'exhigh', 'type': 'mp3', 'br': 320000, 'size': 7880000}]},
    ('17241424', 'standard'): {'data': [{'url': 'https://cdn.example.com/netease/opus.mp3',
                                         'level': 'standard', 'type': 'mp3', 'br': 128000, 'size': 4208000}]},
    ('17241424', 'higher'): {'data': [{'url': None, 'level': 'higher'}]},
    ('32102397', 'standard'): {'data': [{'url': None, 'level': 'standard'}]},
    # Program mainSong: no level in the answer -> single format.
    ('32593346', 'standard'): {'data': [{'url': 'https://cdn.example.com/netease/program.mp3',
                                         'type': 'mp3', 'br': 128000, 'size': 14400000}]},
    ('32647209', 'standard'): {'data': [{'url': 'https://cdn.example.com/netease/program2.mp3',
                                         'type': 'mp3', 'br': 128000, 'size': 17664000}]},
}
NETEASE_ALBUM_PAGE = """<html><head>
<meta property="og:title" content="Album Title">
<meta property="og:image" content="https://cdn.example.com/netease/album.jpg">
<meta name="music:release_date" content="2021-09-13">
</head><body>
<div id="album-desc-more">Album description.</div>
<textarea id="song-list-pre-data">[{"id": 111, "name": "Album Song 1"}, {"id": "222", "name": "Album Song 2"}, {"id": null, "name": "Bad Song"}]</textarea>
</body></html>"""
NETEASE_SINGER = {'code': 200,
                  'artist': {'name': '张惠妹', 'trans': 'aMEI', 'alias': ['阿妹', '阿密特']},
                  'hotSongs': [{'id': 1, 'name': 'Hot 1'}, {'id': 2, 'name': 'Hot 2'}]}
NETEASE_SINGER_ALIAS = {'code': 200,
                        'artist': {'name': '李昇基', 'alias': ['이승기', 'Lee Seung Gi']},
                        'hotSongs': [{'id': 3, 'name': 'Hot 3'}]}
NETEASE_PLAYLIST = {'playlist': {
    'name': 'Billboard 2007', 'description': 'Playlist description.',
    'tags': ['欧美', '流行'], 'creator': {'nickname': 'Creator Name', 'userId': 67549805},
    'updateTime': 1578569373000, 'specialType': 0,
    'tracks': [{'id': 11, 'name': 'Track 1'}, {'id': 22, 'name': 'Track 2'}]}}
NETEASE_TOPLIST = {'playlist': {
    'name': '美国Billboard榜', 'description': '美国Billboard排行榜',
    'tags': ['流行', '欧美', '榜单'], 'creator': {'nickname': 'Billboard公告牌', 'userId': 48171},
    'updateTime': 1578569373000, 'specialType': 10,
    'tracks': [{'id': 33, 'name': 'Chart Track'}]}}
NETEASE_MV = {'code': 200, 'data': {
    'name': '交换余生', 'desc': '', 'briefDesc': 'Brief description.',
    'publishTime': '2020-09-16', 'cover': 'https://cdn.example.com/netease/mv.jpg',
    'duration': 364000, 'playCount': 123456, 'likeCount': 7890, 'commentCount': 123,
    'artists': [{'name': '林俊杰'}], 'artistName': 'Fallback Artist',
    'brs': {'240': 'https://cdn.example.com/netease/mv-240.mp4',
            '720': 'https://cdn.example.com/netease/mv-720.mp4',
            '1080': 'https://cdn.example.com/netease/mv-1080.mp4'}}}
NETEASE_PROGRAM = {'code': 200, 'program': {
    'name': 'Program Title', 'description': 'Program description.',
    'dj': {'brand': '大话西藏'}, 'coverUrl': 'https://cdn.example.com/netease/program.jpg',
    'createTime': 1434179287000, 'mainSong': {'id': 32593346, 'duration': 900000},
    'songs': []}}
NETEASE_PROGRAM_SONGS = {'code': 200, 'program': {
    'name': '滚滚电台的有声节目', 'description': 'Program with songs.',
    'dj': {'brand': '滚滚电台ORZ'}, 'coverUrl': 'https://cdn.example.com/netease/program2.jpg',
    'createTime': 1434450733000, 'mainSong': {'id': 32647209, 'duration': 1104000},
    'songs': [{'id': 4001, 'name': 'Song A'}, {'id': 4002, 'name': 'Song B'}]}}
NETEASE_DJRADIO_0 = {'code': 200, 'more': True, 'programs': [
    {'id': 101, 'name': 'Program 1', 'radio': {'name': '声音蔓延', 'desc': 'Radio description.'}},
    {'id': 102, 'name': 'Program 2', 'radio': {'name': '声音蔓延', 'desc': 'Radio description.'}}]}
NETEASE_DJRADIO_1000 = {'code': 200, 'more': False, 'programs': [
    {'id': 103, 'name': 'Program 3', 'radio': {'name': '声音蔓延', 'desc': 'Radio description.'}}]}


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


def decrypt_eapi(data):
    """Undo NetEaseMusicBaseIE._create_eapi_cipher; returns (path, body)."""
    from yt_dlp.aes import aes_ecb_decrypt
    hex_params = data.decode().split('=', 1)[1]
    encrypted = bytes.fromhex(hex_params)
    plain = bytes(aes_ecb_decrypt(list(encrypted), list(b'e82ckenh8dichen8')))
    plain = plain[:-plain[-1]]  # pkcs7 unpad
    path, request_text, _digest = plain.decode().split('-36cd479b6b5-')
    return path, json.loads(request_text)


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
    # nhk vod / program API
    if url.startswith('https://api.nhkworld.jp/showsapi/v1/en/video_episodes/2049165'):
        return FakeResponse(_j(NHK_EP_VIDEO), url)
    if url.startswith('https://api.nhkworld.jp/showsapi/v1/en/video_clips/9999011'):
        return FakeResponse(_j(NHK_CLIP), url)
    if url.startswith('https://api.nhkworld.jp/showsapi/v1/en/audio_episodes/livinginjapan-20240901-1'):
        return FakeResponse(_j(NHK_AUDIO), url)
    if url.startswith('https://api.nhkworld.jp/showsapi/v1/en/video_episodes/2049999'):
        return FakeResponse(_j(NHK_EXPIRED), url)
    if url.startswith('https://api.nhkworld.jp/showsapi/v1/en/video_programs/sumo/video_episodes'):
        return FakeResponse(_j(NHK_PROGRAM_VIDEO), url)
    if url.startswith('https://api.nhkworld.jp/showsapi/v1/en/audio_programs/livinginjapan/audio_episodes'):
        return FakeResponse(_j(NHK_PROGRAM_AUDIO), url)
    if url.startswith('https://api.nhkworld.jp/showsapi/v1/en/video_programs/japanrailway/video_clips'):
        return FakeResponse(_j(NHK_PROGRAM_CLIP), url)
    if url.startswith('https://www3.nhk.or.jp/nhkworld/en/shows/sumo/'):
        return FakeResponse(NHK_SUMO_PAGE, url)
    if url.startswith('https://www3.nhk.or.jp/nhkworld/en/shows/audio/programs/livinginjapan/'):
        return FakeResponse(NHK_AUDIO_PAGE, url)
    if url.startswith('https://www3.nhk.or.jp/nhkworld/en/shows/japanrailway/'):
        return FakeResponse(NHK_CLIP_PAGE, url)
    if url.startswith('https://www2.nhk.or.jp/school/movie/bangumi.cgi'):
        return FakeResponse(NHK_BANGUMI_PAGE, url)
    if url.startswith('https://www.nhk.or.jp/school/sougou/q/meta/program.json'):
        return FakeResponse(_j(NHK_PROGRAMLIST_JSON), url)
    if url.startswith('https://www.nhk.or.jp/school/sougou/q/'):
        return FakeResponse(NHK_PROGRAMLIST_PAGE, url)
    if url.startswith('https://www.nhk.or.jp/school/sougou/'):
        return FakeResponse(NHK_SUBJECT_PAGE, url)
    # nhk radiru / live
    if url.startswith('https://www.nhk.or.jp/radio/config/config_web.xml'):
        return FakeResponse(NHK_CONFIG_XML, url)
    if url.startswith('https://www.nhk.or.jp/radio-api/app/v1/web/ondemand/series'):
        return FakeResponse(_j(NHK_RADIRU_META), url)
    if url.startswith('https://api.example.com/nhk/detail/r1-130-20250707'):
        return FakeResponse(_j(NHK_RADIRU_EXTENDED), url)
    if url.startswith('https://api.example.com/nhk/detail/r1-130-20250708'):
        return FakeResponse(_j(NHK_RADIRU_EXTENDED_ERROR), url)
    if url.startswith('https://www.nhk.or.jp/s-media/news/news-site/list/v1/all.json'):
        return FakeResponse(_j(NHK_NEWS_META), url)
    if url.startswith('https://api.example.com/nhk/noa/130.json'):
        return FakeResponse(_j(NHK_NOA_TOKYO), url)
    if url.startswith('https://api.example.com/nhk/noa/010.json'):
        return FakeResponse(_j(NHK_NOA_SAPPORO), url)
    # cbsnews
    if url.startswith('https://www.cbsnews.com/video/cbs-hls-video/'):
        return FakeResponse(cbs_page(CBS_ITEM_HLS), url)
    if url.startswith('https://www.cbsnews.com/news/cbs-playlist/'):
        return FakeResponse(CBS_PLAYLIST_PAGE, url)
    if url.startswith('https://www.cbsnews.com/video/cbs-no-video/'):
        return FakeResponse(cbs_page({}), url)
    if url.startswith('https://www.cbsnews.com/newyork/video/local-video/'):
        return FakeResponse(cbs_page(CBS_ITEM_MP4), url)
    if url.startswith('https://www.cbsnews.com/newyork/news/local-anvato/'):
        return FakeResponse(CBS_ANVATO_PAGE, url)
    if url.startswith('https://www.cbsnews.com/losangeles/news/local-playlist/'):
        return FakeResponse(CBS_PLAYLIST_PAGE, url)
    if url.startswith('https://feeds-cbsn.cbsnews.com/2.0/rundown/'):
        if 'edition=CBSN-MIA' in url:
            return FakeResponse(_j(CBS_NOT_LIVE), url)
        return FakeResponse(_j(CBS_LIVE_RUNDOWN), url)
    if url.startswith('http://feeds.cbsn.cbsnews.com/rundown/story'):
        return FakeResponse(_j(CBS_LIVE_VIDEO), url)
    if 'csmil' in url:
        if 'manifest.f4m' in url:
            return FakeResponse(F4M, url)
        return FakeResponse(M3U8_MASTER, url)
    if url.startswith('https://cdn.example.com/cbs/embed-anvato.m3u8'):
        return FakeResponse(M3U8_ANVATO, url)
    if url.startswith('https://cdn.example.com/cbs/live.m3u8'):
        return FakeResponse(M3U8_MASTER, url)
    # neteasemusic
    if url.startswith('https://interface3.music.163.com/eapi'):
        path, body = decrypt_eapi(data)
        if path == '/api/song/enhance/player/url/v1':
            song_id = body['ids'].strip('[]')
            return FakeResponse(_j(NETEASE_PLAYER[(song_id, body['level'])]), url)
        if path == '/api/v3/playlist/detail':
            if body['id'] == '60198':
                return FakeResponse(_j(NETEASE_TOPLIST), url)
            return FakeResponse(_j(NETEASE_PLAYLIST), url)
        raise ExtractorError('no eapi fixture: ' + path)
    if url.startswith('http://music.163.com/api/song/detail'):
        if 'id=550136151' in url:
            return FakeResponse(_j(NETEASE_SONG), url)
        if 'id=17241424' in url:
            return FakeResponse(_j(NETEASE_SONG2), url)
        if 'id=32102397' in url:
            return FakeResponse(_j(NETEASE_SONG_GEO), url)
        if 'id=111' in url:
            return FakeResponse(_j({'code': -462, 'message': 'need login'}), url)
        if 'id=222' in url:
            return FakeResponse(_j({'code': 500, 'message': 'Server exploded'}), url)
    if url.startswith('http://music.163.com/api/song/lyric'):
        if 'id=17241424' in url:
            return FakeResponse(_j(NETEASE_LYRICS_INSTRUMENTAL), url)
        return FakeResponse(_j(NETEASE_LYRICS), url)
    if url.startswith('https://music.163.com/album?id=133153666'):
        return FakeResponse(NETEASE_ALBUM_PAGE, url)
    if url.startswith('http://music.163.com/api/artist/10559'):
        return FakeResponse(_j(NETEASE_SINGER), url)
    if url.startswith('http://music.163.com/api/artist/124098'):
        return FakeResponse(_j(NETEASE_SINGER_ALIAS), url)
    if url.startswith('http://music.163.com/api/mv/detail'):
        return FakeResponse(_j(NETEASE_MV), url)
    if url.startswith('http://music.163.com/api/dj/program/detail'):
        if 'id=10141022' in url:
            return FakeResponse(_j(NETEASE_PROGRAM_SONGS), url)
        return FakeResponse(_j(NETEASE_PROGRAM), url)
    if url.startswith('http://music.163.com/api/dj/program/byradio'):
        if 'offset=1000' in url:
            return FakeResponse(_j(NETEASE_DJRADIO_1000), url)
        return FakeResponse(_j(NETEASE_DJRADIO_0), url)
    # shared manifests
    if url.endswith('.m3u8') or '.m3u8?' in url:
        if 'index.m3u8' in url and 'vod-stream' in url:
            return FakeResponse(M3U8_MEDIA, url)
        return FakeResponse(M3U8_MASTER, url)
    raise ExtractorError('no fixture: ' + url)


InfoExtractor._request_webpage = fake_request


class _FakeCookieJar:
    def get_cookie_header(self, url):
        return ''


class FakeYDL:
    """Minimal YoutubeDL stand-in (test/helper.py is not in this tree)."""

    def __init__(self, params=None):
        self.params = params or {}
        self.cookiejar = _FakeCookieJar()
        self.cache = None

    def to_screen(self, *args, **kwargs):
        pass

    def report_warning(self, msg, *args, **kwargs):
        print(f'WARNING: {msg}', file=sys.stderr)

    def write_debug(self, *args, **kwargs):
        pass

    def deprecation_warning(self, *args, **kwargs):
        pass

    class Styles:
        EMPHASIS = None

    def _format_err(self, text, style=None):
        return text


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
    from yt_dlp.extractor.nhk import (
        NhkForSchoolBangumiIE, NhkForSchoolProgramListIE, NhkForSchoolSubjectIE,
        NhkRadiruIE, NhkRadiruLiveIE, NhkRadioNewsPageIE, NhkVodIE, NhkVodProgramIE)
    from yt_dlp.extractor.cbsnews import (
        CBSLocalArticleIE, CBSLocalIE, CBSLocalLiveIE, CBSNewsEmbedIE, CBSNewsIE,
        CBSNewsLiveIE, CBSNewsLiveVideoIE)
    from yt_dlp.extractor.neteasemusic import (
        NetEaseMusicAlbumIE, NetEaseMusicDjRadioIE, NetEaseMusicIE, NetEaseMusicListIE,
        NetEaseMusicMvIE, NetEaseMusicProgramIE, NetEaseMusicSingerIE)
    return {
        'nhk-vod': (NhkVodIE, 'https://www3.nhk.or.jp/nhkworld/en/shows/2049165/'),
        'nhk-vod-clip': (NhkVodIE, 'https://www3.nhk.or.jp/nhkworld/en/ondemand/video/9999011/'),
        'nhk-vod-audio': (NhkVodIE, 'https://www3.nhk.or.jp/nhkworld/en/shows/audio/livinginjapan-20240901-1/'),
        'nhk-vod-expired': (NhkVodIE, 'https://www3.nhk.or.jp/nhkworld/en/shows/2049999/'),
        'nhk-program': (NhkVodProgramIE, 'https://www3.nhk.or.jp/nhkworld/en/shows/sumo/'),
        'nhk-program-audio': (NhkVodProgramIE, 'https://www3.nhk.or.jp/nhkworld/en/shows/audio/programs/livinginjapan/'),
        'nhk-program-clip': (NhkVodProgramIE, 'https://www3.nhk.or.jp/nhkworld/en/shows/japanrailway/?type=clip'),
        'nhk-bangumi': (NhkForSchoolBangumiIE, 'https://www2.nhk.or.jp/school/movie/bangumi.cgi?das_id=D0005150191_00000'),
        'nhk-subject': (NhkForSchoolSubjectIE, 'https://www.nhk.or.jp/school/sougou/'),
        'nhk-programlist': (NhkForSchoolProgramListIE, 'https://www.nhk.or.jp/school/sougou/q/'),
        'nhk-radiru': (NhkRadiruIE, 'https://www.nhk.or.jp/radio/player/ondemand.html?p=LG96ZW5KZ4_01_4251382'),
        'nhk-radiru-playlist': (NhkRadiruIE, 'https://www.nhk.or.jp/radio/ondemand/detail.html?p=LG96ZW5KZ4_01'),
        'nhk-radiru-expired': (NhkRadiruIE, 'https://www.nhk.or.jp/radio/player/ondemand.html?p=LG96ZW5KZ4_01_9999999'),
        'nhk-radiru-news': (NhkRadiruIE, 'https://www.nhk.or.jp/radio/player/ondemand.html?p=18439M2W42_02_4251212'),
        'nhk-radiru-news-playlist': (NhkRadiruIE, 'https://www.nhk.or.jp/radio/ondemand/detail.html?p=18439M2W42_02'),
        'nhk-radionewspage': (NhkRadioNewsPageIE, 'https://www.nhk.or.jp/radionews/'),
        'nhk-radiru-live': (NhkRadiruLiveIE, 'https://www.nhk.or.jp/radio/player/?ch=r1'),
        'nhk-radiru-live-fm': (NhkRadiruLiveIE, 'https://www.nhk.or.jp/radio/player/?ch=fm',
                               {'extractor_args': {'nhkradirulive': {'area': ['sapporo']}}}),
        'nhk-radiru-live-invalid': (NhkRadiruLiveIE, 'https://www.nhk.or.jp/radio/player/?ch=r1',
                                    {'extractor_args': {'nhkradirulive': {'area': ['nowhere']}}}),
        'cbs-embed-mp4': (CBSNewsEmbedIE, 'https://www.cbsnews.com/embed/video/?v=1#' + CBS_EMBED_MP4_ID),
        'cbs-embed-anvato': (CBSNewsEmbedIE, 'https://www.cbsnews.com/embed/video/#' + CBS_EMBED_HLS_ID),
        'cbs-news-hls': (CBSNewsIE, 'https://www.cbsnews.com/video/cbs-hls-video/'),
        'cbs-news-playlist': (CBSNewsIE, 'https://www.cbsnews.com/news/cbs-playlist/'),
        'cbs-news-novideo': (CBSNewsIE, 'https://www.cbsnews.com/video/cbs-no-video/'),
        'cbs-local': (CBSLocalIE, 'https://www.cbsnews.com/newyork/video/local-video/'),
        'cbs-local-anvato': (CBSLocalArticleIE, 'https://www.cbsnews.com/newyork/news/local-anvato/'),
        'cbs-local-playlist': (CBSLocalArticleIE, 'https://www.cbsnews.com/losangeles/news/local-playlist/'),
        'cbs-local-live': (CBSLocalLiveIE, 'https://www.cbsnews.com/losangeles/live/'),
        'cbs-local-notlive': (CBSLocalLiveIE, 'https://www.cbsnews.com/miami/live/'),
        'cbs-local-atlanta': (CBSLocalLiveIE, 'https://www.cbsnews.com/atlanta/live/'),
        'cbs-live': (CBSNewsLiveIE, 'https://www.cbsnews.com/live/'),
        'cbs-livevideo': (CBSNewsLiveVideoIE, 'http://www.cbsnews.com/live/video/clinton-sanders/'),
        'netease-song': (NetEaseMusicIE, 'https://music.163.com/#/song?id=550136151'),
        'netease-song-instrumental': (NetEaseMusicIE, 'http://music.163.com/song?id=17241424'),
        'netease-song-geo': (NetEaseMusicIE, 'http://music.163.com/#/song?id=32102397'),
        'netease-song-login': (NetEaseMusicIE, 'http://music.163.com/#/song?id=111'),
        'netease-song-error': (NetEaseMusicIE, 'http://music.163.com/#/song?id=222'),
        'netease-album': (NetEaseMusicAlbumIE, 'https://music.163.com/#/album?id=133153666'),
        'netease-singer': (NetEaseMusicSingerIE, 'http://music.163.com/#/artist?id=10559'),
        'netease-singer-alias': (NetEaseMusicSingerIE, 'http://music.163.com/#/artist?id=124098'),
        'netease-playlist': (NetEaseMusicListIE, 'http://music.163.com/#/playlist?id=79177352'),
        'netease-toplist': (NetEaseMusicListIE, 'https://music.163.com/#/discover/toplist?id=60198'),
        'netease-mv': (NetEaseMusicMvIE, 'https://music.163.com/#/mv?id=10958064'),
        'netease-program': (NetEaseMusicProgramIE, 'http://music.163.com/#/program?id=10109055'),
        'netease-program-playlist': (NetEaseMusicProgramIE, 'http://music.163.com/#/program?id=10141022'),
        'netease-program-noplaylist': (NetEaseMusicProgramIE, 'http://music.163.com/#/program?id=10141022',
                                       {'noplaylist': True}),
        'netease-djradio': (NetEaseMusicDjRadioIE, 'http://music.163.com/#/djradio?id=42'),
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
        entry = get_ie(key)
        cls, url = entry[0], entry[1]
        params = entry[2] if len(entry) > 2 else None
        ie = cls(FakeYDL(params))
        try:
            # extract() needs a full YoutubeDL (add_default_extra_info
            # etc.); the raw _real_extract dict is what the C++ port
            # returns, so call it (plus _real_initialize) directly.
            ie.initialize()
            info = ie._real_extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
