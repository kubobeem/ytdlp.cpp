"""Oracle for the C++ group37 port: run Python yt-dlp's real
extractors on the same fixtures the C++ tests embed, and dump JSON.

Usage: python3 cpp/scripts/oracle_group37.py [case ...]

The upstream yt_dlp package is located via $YTDLP_SRC, or
~/workspace/ytdlp-cpp/upstream-yt_dlp (a package directory), or a
checkout containing yt_dlp/. No real site is contacted: every request
is served from the fixtures below.
"""
import io
import json
import os
import sys
import tempfile


def _setup_upstream():
    candidates = [
        os.environ.get('YTDLP_SRC'),
        os.path.expanduser('~/workspace/ytdlp-cpp/upstream-yt_dlp'),
        os.path.expanduser('~/workspace/yt-dlp-cpp/yt-dlp-src'),
        os.path.expanduser('~/workspace/ytdlp-cpp'),
    ]
    for cand in candidates:
        if not cand:
            continue
        if os.path.isfile(os.path.join(cand, 'extractor', 'twitter.py')):
            # cand is the yt_dlp package directory itself.
            tmp = tempfile.mkdtemp(prefix='oracle37-')
            os.symlink(cand, os.path.join(tmp, 'yt_dlp'))
            sys.path.insert(0, tmp)
            return
        if os.path.isfile(os.path.join(cand, 'yt_dlp', 'extractor', 'twitter.py')):
            sys.path.insert(0, cand)
            return
    raise SystemExit('upstream yt_dlp not found; set YTDLP_SRC')


_setup_upstream()
from yt_dlp.extractor.common import InfoExtractor  # noqa: E402
from yt_dlp.utils import ExtractorError, PagedList  # noqa: E402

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


# ---- twitter ----
GUEST = {'guest_token': 'fixture-guest-token'}


def _media(mid, mtype='video', variants=None):
    return {
        'id_str': mid,
        'type': mtype,
        'media_url_https': f'https://cdn.example.com/tw/{mid}.jpg',
        'sizes': {
            'small': {'w': 340, 'h': 191},
            'large': {'w': 1280, 'h': 720},
        },
        'original_info': {'width': 1920, 'height': 1080},
        'video_info': {
            'duration_millis': 12345,
            'variants': variants if variants is not None else [
                {'url': 'https://cdn.example.com/tw/1280x720/vid.mp4',
                 'bitrate': 2176000, 'content_type': 'video/mp4'},
                {'url': 'https://cdn.example.com/tw/640x360/vid.mp4',
                 'bit_rate': 832000, 'content_type': 'video/mp4'},
                {'url': 'https://cdn.example.com/tw/master.m3u8',
                 'content_type': 'application/x-mpegURL'},
            ],
        },
    }


def _tweet(twid, legacy_extra=None, card=None, quoted=None, retweeted=None,
           typename='Tweet', views='98765'):
    legacy = {
        'full_text': 'Hello world https://t.co/abc123\nsecond line',
        'created_at': 'Wed Oct 10 20:19:24 +0000 2018',
        'favorite_count': 111,
        'retweet_count': 22,
        'reply_count': 3,
        'possibly_sensitive': False,
        'entities': {'hashtags': [{'text': 'hello'}, {'text': 'world'}],
                     'urls': [{'expanded_url': 'https://example.com/expanded'}]},
        'extended_entities': {'media': [_media('9001')]},
    }
    if legacy_extra:
        legacy.update(legacy_extra)
    result = {
        '__typename': typename,
        'legacy': legacy,
        'core': {'user_results': {'result': {'legacy': {
            'name': 'Test User', 'screen_name': 'testuser', 'id_str': '424242'}}}},
        'views': {'count': views},
    }
    if card is not None:
        result['card'] = {'legacy': card}
    if quoted is not None:
        result['quoted_status_result'] = {'result': {'legacy': quoted}}
    if retweeted is not None:
        legacy['retweeted_status_result'] = {'result': {
            'legacy': retweeted,
            'core': {'user_results': {'result': {'legacy': {
                'name': 'Original User', 'screen_name': 'origuser',
                'id_str': '777'}}}},
        }}
    return {'data': {'tweetResult': {'result': result}}}


def _card(name, bindings):
    return {
        'name': name,
        'url': 'https://t.co/cardurl',
        'binding_values': [
            {'key': k, 'value': v} for k, v in bindings.items()],
    }


def _bv(value, vtype='STRING'):
    return {'type': vtype, vtype.lower() + '_value': value}


VMAP = ('<VMAP xmlns:tw="http://twitter.com/schema/videoVMapV2.xsd">'
        '<tw:videoVariant url="https%3A%2F%2Fcdn.example.com%2Fvmap%2F854x480%2Fvid.mp4" bitrate="1200000"/>'
        '<tw:videoVariant url="https://cdn.example.com/vmap/master.m3u8"/>'
        '<MediaFile>https://cdn.example.com/vmap/mediafile.mp4</MediaFile>'
        '</VMAP>')

TWEETS = {
    '1001': _tweet('1001'),
    '1002': _tweet('1002', {'extended_entities': {'media': [
        _media('9002'),
        _media('9003', variants=[
            {'url': 'https://cdn.example.com/tw/320x180/vid2.mp4',
             'bitrate': 256000}]),
    ]}}),
    '1003': _tweet('1003', {'extended_entities': {'media': []}},
                   card=_card('summary_large_image:broadcast', {
                       'broadcast_url': _bv('https://twitter.com/i/broadcasts/1abcDEF'),
                   })),
    '1004': _tweet('1004', {'extended_entities': {'media': []}},
                   card=_card('unified_card', {
                       'unified_card': _bv(_j({'media_entities': {
                           'm1': dict(_media('9004'), type='video'),
                           'm2': dict(_media('9005'), type='photo'),
                       }})),
                   })),
    '1005': _tweet('1005', {'extended_entities': {'media': []}},
                   card=_card('amplify', {
                       'amplify_url_vmap': _bv('https://cdn.example.com/vmap/card.xml'),
                       'amplify_content_id': _bv('content-1005'),
                       'player_image_small': _bv(
                           {'url': 'https://cdn.example.com/tw/card-small.jpg',
                            'width': 320, 'height': 180}, 'IMAGE'),
                       'player_image': _bv(
                           {'url': 'https://cdn.example.com/tw/player-placeholder.jpg',
                            'width': 640, 'height': 360}, 'IMAGE'),
                       'player_image_large': _bv(
                           {'url': 'https://cdn.example.com/tw/card-large.jpg',
                            'width': 1280, 'height': 720}, 'IMAGE'),
                       'content_duration_seconds': _bv(42, 'INTEGER'),
                   })),
    '1006': _tweet('1006', {'extended_entities': {'media': []}},
                   card=_card('player', {
                       'player_url': _bv('https://example.com/player/1006'),
                   })),
    '1007': _tweet('1007', {'extended_entities': {'media': []}},
                   card=_card('summary', {
                       'card_url': _bv('https://example.com/summary/1007'),
                   })),
    '1008': _tweet('1008', {'extended_entities': {'media': []}},
                   card=_card('audiospace', {
                       'id': _bv('1OdJrXYZabcde'),
                   })),
    '1009': _tweet('1009', {'extended_entities': {'media': []}}),
    '1010': _tweet('1010', {'extended_entities': {'media': []},
                            'entities': {'hashtags': [], 'urls': []}}),
    '1011': {'data': {'tweetResult': {'result': {
        '__typename': 'TweetTombstone',
        'tombstone': {'text': {'text': 'This Tweet was deleted. Learn more'}},
    }}}},
    '1012': {'data': {'tweetResult': {'result': {
        '__typename': 'TweetUnavailable', 'reason': 'Protected'}}}},
    '1013': _tweet('1013', retweeted={
        'full_text': 'Original tweet text',
        'created_at': 'Thu Oct 11 20:19:24 +0000 2018',
        'favorite_count': 5, 'retweet_count': 6, 'reply_count': 7,
        'entities': {'hashtags': [{'text': 'orig'}], 'urls': []},
        'extended_entities': {'media': [_media('9013')]},
    }),
    '1014': _tweet('1014', {'extended_entities': {'media': []}},
                   quoted={
                       'full_text': 'quoted',
                       'extended_entities': {'media': [_media('9014')]},
                   }),
    '1015': _tweet('1015', {'extended_entities': {'media': [
        dict(_media('9015'), type='photo'),
        _media('9016'),
    ]}}),
    '1016': _tweet('1016', {'possibly_sensitive': True}),
}

LEGACY_TWEET = {
    'full_text': 'Legacy tweet https://t.co/xyz',
    'created_at': 'Fri Oct 12 20:19:24 +0000 2018',
    'favorite_count': 10, 'retweet_count': 2, 'reply_count': 1,
    'user': {'name': 'Legacy User', 'screen_name': 'legacyuser',
             'id_str': '313131'},
    'entities': {'hashtags': [{'text': 'legacy'}], 'urls': []},
    'extended_entities': {'media': [_media('9201')]},
}

SYNDICATION_TWEET = {
    'text': 'Syndication tweet',
    'created_at': '2018-10-13T20:19:24.000Z',
    'favorite_count': 20, 'retweet_count': 4,
    'user': {'name': 'Syn User', 'screen_name': 'synuser', 'id_str': '515151'},
    'entities': {'hashtags': [{'text': 'syn'}], 'urls': []},
    'mediaDetails': [dict(_media('unused'), video_info={
        'duration_millis': 5000,
        'variants': [
            {'url': 'https://cdn.example.com/tw/ext_tw_video/9301/720x720/vid.mp4',
             'bitrate': 1000000},
        ],
    })],
}

AMPLIFY_PAGE = ('<html><head>'
                '<meta name="twitter:amplify:vmap" content="https://cdn.example.com/vmap/amplify.xml">'
                '<meta name="twitter:image:src" content="https://cdn.example.com/tw/amplify.jpg">'
                '<meta name="twitter:image:width" content="1280">'
                '<meta name="twitter:image:height" content="720">'
                '<meta name="twitter:player:width" content="854">'
                '<meta name="twitter:player:height" content="480">'
                '</head><body></body></html>')


def _broadcast(bid, state, **extra):
    data = {
        'broadcast_id': bid,
        'state': state,
        'available_for_replay': True,
        'scheduled_start_time': 1700000000000,
        'media_key': 'mk-' + bid,
        'width': 1280, 'height': 720,
        'status': 'Broadcast status title',
        'total_watching': 123,
        'total_watched': 4567,
        'start_time': 1699990000000,
        'image_url_small': 'https://cdn.example.com/tw/b-small.jpg',
        'image_url_medium': 'https://cdn.example.com/tw/b-medium.jpg',
        'image_url': 'not a url',
        'user_results': {'result': {'core': {
            'name': 'Broad <b>Caster</b>', 'screen_name': 'caster'}}},
    }
    data.update(extra)
    return {'data': {'broadcast': data}}


BROADCASTS = {
    '1runABC': _broadcast('bcast-run', 'running'),
    '1upABC': _broadcast('bcast-up', 'notstarted'),
    '1endABC': _broadcast('bcast-end', 'ended', available_for_replay=False),
    '1geoABC': _broadcast('bcast-geo', 'running'),
}

EVENT_TWEETS = {'twitter_objects': {
    'tweets': [{'id_str': '1001'}, {'id_str': '1002'}],
    'live_events': {'555': {'title': 'Event <i>Title</i>'}},
}}
EVENT_BROADCAST = {'twitter_objects': {
    'tweets': [],
    'broadcasts': [{'broadcast_id': '1runABC'}],
}}


def _space(sid, state, **meta_extra):
    metadata = {
        'state': state,
        'title': 'Space Title',
        'media_key': 'mk-' + sid,
        'is_space_available_for_replay': True,
        'started_at': 1700001000000,
        'scheduled_start': 1700000000000,
        'created_at': 1699999000000,
        'creator_results': {'result': {
            'core': {'name': 'Space Host', 'screen_name': 'host'},
            'avatar': {'image_url': 'https://cdn.example.com/tw/host_normal.jpg'},
        }},
    }
    metadata.update(meta_extra)
    return {'data': {'audioSpace': {
        'metadata': metadata,
        'participants': {'speakers': [{'display_name': 'Alice'},
                                     {'display_name': 'Bob'}]},
    }}}


SPACES = {
    '1OdJrRUNabcde': _space('space-run', 'running'),
    '1OdJrUPPabcde': _space('space-up', 'notstarted', started_at=None),
    '1OdJrENDabcde': _space('space-end', 'ended',
                            is_space_available_for_replay=False),
    '1OdJrPOSTabcd': _space('space-post', 'timedout', media_key=None),
}

# ---- aenetworks ----
AEN_PAGE = ('<html><head><meta property="og:video" '
            'content="https://example.com/tpid/6001"></head><body></body></html>')
AEN_MOVIE_PAGE = ('<html><head><meta name="videoId" content="6002">'
                  '</head><body></body></html>')


def _aen_graphql(title, program_id, season=1, episode=2):
    return {'data': {'video': {
        'title': title,
        'publicUrl': f'https://link.theplatform.com/s/PROV1/MEDIA{program_id}',
        'programId': program_id,
        'tvSeasonNumber': season,
        'tvSeasonEpisodeNumber': episode,
        'series': {'title': 'Test Series'},
    }}}


AEN_GRAPHQL = {
    '6001': _aen_graphql('Episode Title', '7001'),
    '6002': _aen_graphql('Movie Title', '7002', season=0, episode=0),
    '6003': _aen_graphql('Player Title', '7003'),
    '6999': {'data': {'video': {'title': 'Missing', 'publicUrl': None,
                                'programId': '7999'}}},
}

TP_METADATA = {
    'title': 'TP Title',
    'description': 'TP description.',
    'defaultThumbnailUrl': 'https://cdn.example.com/aen/thumb.jpg',
    'duration': 2592000,
    'pubDate': 1338306241000,
    'billingCode': 'AENE-NEW',
    'author': 'TP Author',
    'categories': [{'label': 'category', 'name': 'Mountain Men'},
                   {'label': 'other', 'name': 'Ignored'}],
    'keywords': 'history; mountain, men',
    'ratings': [{'rating': 'TV-PG'}],
    'AETN$seasonNumber': '1',
    'AETN$episodeNumber': '2',
    'AETN$seriesTitle': 'TP Series',
    'chapters': [{'startTime': 0, 'endTime': 600000},
                 {'startTime': 600000, 'endTime': 2592000}],
    'captions': [{'src': 'https://cdn.example.com/aen/caps.vtt',
                  'lang': 'en', 'type': 'text/vtt'}],
}

TP_SMIL_A = ('<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><head>'
             '<meta base="https://cdn.example.com/aen/"/></head><body><switch>'
             '<video src="master.m3u8" system-bitrate="2500000" width="1280" height="720"/>'
             '<video src="a-720.mp4" system-bitrate="2500000" width="1280" height="720"/>'
             '</switch>'
             '<textstream src="en.vtt" systemLanguage="en" type="text/vtt"/>'
             '</body></smil>')
TP_SMIL_B = ('<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><head>'
             '<meta base="https://cdn.example.com/aen/"/></head><body><switch>'
             '<video src="b-360.mp4" system-bitrate="800000" width="640" height="360"/>'
             '</switch></body></smil>')
TP_SMIL_UNAVAILABLE = (
    '<smil xmlns="http://www.w3.org/2005/SMIL21/Language"><body>'
    '<ref src="http://link.theplatform.com/s/errorFiles/Unavailable.mp4" '
    'abstract="Content unavailable here">'
    '<param name="exception" value="Unavailable"/></ref>'
    '</body></smil>')

AEN_COLLECTION = {'data': {'list': {
    'id': '282',
    'display_title': 'Collection Title',
    'items': [
        {'doc': {'canonical': '/shows/test/season-1/episode-1', 'id': '6001'}},
        {'doc': {'canonical': None, 'id': 'x'}},
        {'doc': {'canonical': '/videos/clip-1', 'id': 6002}},
    ],
}}}
AEN_SHOW = {'data': {'series': {
    'id': 'SERIES1574',
    'title': 'Show Title',
    'description': 'Show description.',
    'episodes': [
        {'canonical': '/shows/test/season-1/episode-1', 'id': '6001'},
        {'canonical': '/shows/test/season-1/episode-2', 'id': '6003'},
        {'id': 'nocanonical'},
    ],
}}}
BIOGRAPHY_PAGE = ('<html><body><phoenix-iframe '
                  'src="https://www.biography.com/player/6003"></phoenix-iframe>'
                  '</body></html>')

# ---- bbc ----
BBC_PAGE_VPID = ('<html><head>'
                 '<meta property="og:title" content="BBC Programme Title">'
                 '<meta property="og:image" content="https://cdn.example.com/bbc/og.jpg">'
                 '<meta name="description" content="Meta description.">'
                 '</head><body>'
                 '<p class="medium-description">Medium description.</p>'
                 '<script>mediator.bind({"player": {"vpid": "p1111111", "duration": 3600}}, document.getElementById("x"))</script>'
                 '</body></html>')
BBC_PAGE_ERROR = ('<html><body><div class="smp__message delta">'
                  'This programme is not available</div></body></html>')
BBC_PAGE_PLAIN = ('<html><head><title>Plain Page - BBC News</title>'
                  '<meta property="og:image" content="https://cdn.example.com/bbc/plain.jpg">'
                  '</head><body></body></html>')

MEDIA_SELECTOR_MAIN = {'media': [
    {'kind': 'video', 'bitrate': 2500, 'encoding': 'h264', 'width': 1280,
     'height': 720, 'media_file_size': 123456,
     'connection': [
         {'href': 'https://cdn.example.com/bbc/master.m3u8',
          'supplier': 'akamai_hls', 'transferFormat': 'hls',
          'protocol': 'https', 'kind': 'href'},
         {'href': 'https://cdn.example.com/bbc/direct.mp4',
          'protocol': 'https', 'kind': 'href'},
         {'href': 'https://cdn.example.com/bbc/direct.mp4',
          'protocol': 'https', 'kind': 'href'},
     ]},
    {'kind': 'captions',
     'connection': [{'href': 'https://cdn.example.com/bbc/captions.xml'}]},
]}
MEDIA_SELECTOR_PC = {'media': [
    {'kind': 'audio', 'bitrate': 128, 'encoding': 'aac',
     'connection': [{'href': 'https://cdn.example.com/bbc/audio.m4a',
                     'supplier': 'audio_cdn', 'protocol': 'https',
                     'kind': 'href'}]},
    {'kind': 'video', 'bitrate': 2500, 'encoding': 'h264',
     'connection': [
         {'href': 'https://cdn.example.com/bbc/manifest.mpd',
          'supplier': 'dash_cdn', 'transferFormat': 'dash',
          'protocol': 'https', 'kind': 'href'},
         {'href': 'https://cdn.example.com/bbc/playlist.asx',
          'supplier': 'asx', 'protocol': 'https', 'kind': 'href'},
         {'href': None, 'supplier': 'rtmp_cdn', 'protocol': 'rtmp',
          'kind': 'href', 'server': 'rtmp.example.com',
          'application': 'ondemand', 'authString': 'auth=1',
          'identifier': 'mp4:video.mp4'},
     ]},
]}
ASX = ('<asx><Entry><ref href="https://cdn.example.com/bbc/ref1.mp4"/>'
       '<ref href="https://cdn.example.com/bbc/ref2.mp4"/></Entry></asx>')
CAPTIONS_XML = '<tt xmlns="http://www.w3.org/ns/ttml"><body/></tt>'


def _media_selector_simple(vpid):
    return {'media': [
        {'kind': 'video', 'bitrate': 1500, 'encoding': 'h264',
         'width': 854, 'height': 480,
         'connection': [{'href': f'https://cdn.example.com/bbc/{vpid}.mp4',
                         'supplier': 'cdn', 'protocol': 'https',
                         'kind': 'href'}]},
    ]}


BBC_PLAYLIST_JSON = {'allAvailableVersions': [
    {'types': ['Original', 'AudioDescribed'],
     'smpConfig': {'title': 'Playlist Title', 'summary': 'Playlist summary.',
                   'items': [
                       {'kind': 'programme', 'vpid': 'p4444444',
                        'duration': 1800},
                       {'kind': 'other', 'vpid': 'p9999999', 'duration': 1},
                   ]}},
    {'types': ['Signed'],
     'smpConfig': {'title': 'Playlist Title Signed',
                   'summary': 'Signed summary.',
                   'items': [{'kind': 'radioProgramme', 'vpid': 'p4444445',
                              'duration': 1900}]}},
]}

LEGACY_PLAYLIST = (
    '<playlist xmlns="http://bbc.co.uk/2008/emp/playlist">'
    '<title>Legacy Title</title><summary>Legacy summary.</summary>'
    '<item kind="programme" identifier="p6666666" duration="2400"/>'
    '</playlist>')
LEGACY_NO_ITEMS = (
    '<playlist xmlns="http://bbc.co.uk/2008/emp/playlist">'
    '<noItems reason="preAvailability"/></playlist>')


def _bbc_page(body, head=''):
    return ('<html><head><title>Article Title - BBC News</title>'
            '<meta property="og:title" content="OG Article Title">'
            '<meta property="og:description" content="OG article description.">'
            '<script type="application/ld+json">{"@context": "https://schema.org", "@type": "VideoObject", '
            '"name": "JSON-LD Title", "description": "JSON-LD description.", '
            '"uploadDate": "2024-01-02T03:04:05Z"}</script>'
            + head + '</head><body>' + body + '</body></html>')


BBC_PAGES = {
    'sxml': _bbc_page(
        '<param name="playlist" value="https://www.bbc.co.uk/playlist/p6666666/playlist.sxml">'),
    'playable-object': _bbc_page(
        """<div data-playable='{"settings": {"playlistObject": {"title": "Playable Title", "summary": "Playable summary.", "items": [{"vpid": "p1212121", "duration": 600}]}}}'></div>"""),
    'playable-other': _bbc_page(
        """<div data-playable='{"settings": {"x": 1}, "otherSettings": {"playlist": {"streamingUrl": "https://www.bbc.co.uk/playlist/p6666666/playlist.sxml", "progressiveDownloadUrl": "https://www.bbc.co.uk/playlist/p6666667/playlist.sxml"}}}'></div>"""),
    'group': _bbc_page('<div class="video" data-pid="b1212121"></div>'),
    'single': _bbc_page(
        '<div data-video-player-vpid="p1313131"></div>'
        '<script>var digitalData = {"page": {"pageInfo": {"pageName": "Digital Title", "description": "Digital description.", "publicationDate": "2024-02-03T04:05:06Z"}}};\n</script>'),
    'reel': _bbc_page(
        '<script id="initial-data" data-json="{&quot;initData&quot;: {&quot;items&quot;: [{&quot;shortTitle&quot;: &quot;Reel Short&quot;, &quot;displayDate&quot;: &quot;2024-03-04&quot;, &quot;topicTitle&quot;: &quot;Science&quot;, &quot;shortSummary&quot;: &quot;Reel short summary.&quot;, &quot;smpData&quot;: {&quot;title&quot;: &quot;Reel Title&quot;, &quot;summary&quot;: &quot;Reel summary.&quot;, &quot;holdingImageURL&quot;: &quot;https://cdn.example.com/bbc/$recipe/reel.jpg&quot;, &quot;items&quot;: [{&quot;versionID&quot;: &quot;p1414141&quot;, &quot;duration&quot;: 300}]}}]}}"></script>'),
    'morph-lead': _bbc_page(
        '<script>Morph.setPayload("x", {"body": {"components": [{"props": {"leadMedia": {"identifiers": {"vpid": "p1515151"}, "title": "Morph Lead Title", "summary": "Morph summary.", "duration": {"rawDuration": "PT5M"}, "masterBrand": "BBC Sport", "mid": "sport"}}}]}});</script>'),
    'morph-video': _bbc_page(
        '<script>Morph.setPayload("x", {"body": {"content": {"article": {"headline": "Morph Headline", "dateTimeInfo": {"dateTime": "2024-04-05T06:07:08Z"}, "body": "[{\\"videoData\\": {\\"pid\\": \\"b1616161\\", \\"vpid\\": \\"p1616161\\", \\"title\\": \\"Morph Video Title\\", \\"duration\\": 240, \\"iChefImage\\": \\"https://cdn.example.com/bbc/morph.jpg\\", \\"isLead\\": false}}, {\\"videoData\\": {\\"pid\\": \\"b1616162\\", \\"caption\\": \\"Morph Caption\\", \\"duration\\": \\"PT2M\\"}}]"}}}});</script>'),
    'preload-current': _bbc_page(
        '<script>window.__PRELOADED_STATE__ = {"programmes": {"current": {"id": "p1717171", "type": "playable_item", "titles": {"primary": "Series Title", "secondary": "Episode Title", "tertiary": "Tertiary Title"}, "synopses": {"long": "Long synopsis.", "medium": "Medium synopsis."}, "image_url": "https://cdn.example.com/bbc/{recipe}/preload.jpg", "duration": {"value": 2700}, "network": {"short_title": "BBC One", "id": "bbc_one"}, "availability": {"from": "2024-05-06T07:08:09Z"}}}, "tracklist": {"tracks": [{"titles": {"primary": "Track Two"}, "offset": {"start": 120, "end": 240}}, {"titles": {"primary": "Track One", "secondary": "Sub"}, "offset": {"start": 0, "end": 120}}]}};</script>'),
    'preload-asset': _bbc_page(
        '<script>window.__PWA_PRELOADED_STATE__ = {"entities": {"articles": {"news/uk-18181818": {"assetVideo": ["asset1"], "displayDate": "2024-06-07T08:09:10Z"}}, "videos": {"asset1": {"vpid": "p1818181", "title": "Asset Title", "synopsisLong": "Asset long synopsis.", "thumbnail": ["img1"], "duration": 420}}, "images": {"img1": {"url": "https://cdn.example.com/bbc/$recipe/asset.jpg"}}}};</script>'),
    'bbcthree-clip': _bbc_page(
        '<script>bbcthreeConfig = {"payload": {"currentClip": {"vpid": "p1919191", "title": "BBC Three Clip", "poster": {"imageUrl": "https://cdn.example.com/bbc/three.jpg"}, "description": "Three description.", "duration": "PT7M"}}};</script>'),
    'bbcthree-playlist': _bbc_page(
        '<script>bbcthreeConfig = {"payload": {"content": {"bbcMedia": {"playlist": {"title": "Three Playlist", "holdingImageURL": "https://cdn.example.com/bbc/three-list.jpg", "items": [{"versionID": "p1919192"}, {"versionID": "p1919193"}, {}]}}}}};</script>'),
    'initial-article': _bbc_page(
        '<script>window.__INITIAL_DATA__ = {"stores": {"article": {"articleBodyContent": [{"type": "video", "model": {"blocks": [{"type": "aresMedia", "model": {"blocks": [{"type": "aresMediaMetadata", "model": {"title": "Initial Title", "imageUrl": "/bbc/$recipe/initial.jpg", "synopses": {"medium": "Initial synopsis."}, "versions": [{"versionId": "p2020202", "duration": 540, "availableFrom": 1700000000000}]}}]}}]}}]}}};</script>'),
    'initial-media': _bbc_page(
        '<script>window.__INITIAL_DATA__ = {"data": {"a": {"name": "media-experience", "data": {"initialItem": {"mediaItem": {"media": {"items": [{"id": "p2121212", "title": "Media Item Title", "holdingImageUrl": "https://cdn.example.com/bbc/media.jpg", "duration": 660}]}, "summary": {"blocks": [{"model": {"text": "Summary one."}}, {"model": {"text": "Summary two."}}]}, "metadata": {"items": [{"label": "Published", "timestamp": "2024-07-08T09:10:11Z"}]}}}}}}};</script>'),
    'simorgh-video': _bbc_page(
        '<script>window.SIMORGH_DATA = {"pageData": {"content": {"model": {"blocks": [{"type": "video", "model": {"blocks": [{"type": "aresMedia", "model": {"blocks": [{"type": "aresMediaMetadata", "model": {"title": "Simorgh Title", "imageUrl": "https://cdn.example.com/bbc/$recipe/simorgh.jpg", "synopses": {"short": "Simorgh synopsis."}, "versions": [{"versionId": "p2222222", "duration": 780, "availableFrom": 1700001000000}]}}]}}]}}]}}}};</script>'),
    'simorgh-legacy': _bbc_page(
        '<script>window.SIMORGH_DATA = {"pageData": {"promo": {"summary": "Promo summary.", "media": {"id": "block1", "playlist": [{"url": "https://cdn.example.com/bbc/legacy.mp4", "format": "mp4", "bitrate": 1500000}, {"url": "not a url", "format": "mp4", "bitrate": 1}]}}, "content": {"model": {"blocks": [{"type": "legacyMedia", "model": {"blocks": [{"type": "aresMedia", "model": {"blocks": [{"type": "aresMediaMetadata", "model": {"blockId": "block1", "title": "Legacy Media Title", "imageUrl": "https://cdn.example.com/bbc/$recipe/legacy.jpg", "synopses": {"long": "Legacy long synopsis."}, "firstPublished": 1700002000000}}]}}]}}]}}}};</script>'),
    'nextjs': _bbc_page(
        '<script id="__NEXT_DATA__" type="application/json">{"props": {"pageProps": {"page": {"section": {"contents": [{"type": "timestamp", "model": {"timestamp": 1700003000000}}, {"type": "video", "model": {"blocks": [{"type": "media", "model": {"blocks": [{"type": "mediaMetadata", "model": {"title": "Next Title", "imageUrl": "https://cdn.example.com/bbc/$recipe/next.jpg", "synopses": {"medium": "Next synopsis."}, "versions": [{"versionId": "p2323232", "duration": 900}]}}]}}]}}]}}}}}</script>'),
    'smp': _bbc_page(
        '<script>new SMP({"playerSettings": {"externalEmbedUrl": "https://www.bbc.co.uk/programmes/p2424242"}});'
        'setPlaylist("https://www.bbc.co.uk/iplayer/episode/p2424243");</script>'),
    'media-meta': _bbc_page(
        """<div data-media-meta='{"externalId": "p2525252", "caption": "Meta Caption", "durationInSeconds": 1020, "images": {"a": {"x": {"href": "https://cdn.example.com/bbc/meta.jpg", "width": 640, "height": 360}}}, "image": {"href": "https://cdn.example.com/bbc/meta2.jpg", "width": 320, "height": 180}}'></div>"""
        """<div data-media-meta='{"caption": "Source Files Caption", "duration": "PT3M", "sourceFiles": {"high": {"url": "https://cdn.example.com/bbc/high.mp4", "encoding": "mp4", "bitrate": 2500000, "filesize": 999}, "low": {"url": "https://cdn.example.com/bbc/low.mp4", "encoding": "mp4", "bitrate": 800000, "filesize": 333}, "broken": {"encoding": "mp4"}}}'></div>"""),
    'media-asset': _bbc_page(
        '<script>mediaAssetPage.init( {"videos": {"a": {"x": {"externalId": "p2626262", "caption": "Asset Page Caption", "durationInSeconds": 60}}}}, "/path");</script>'),
    'vxp': _bbc_page(
        '<script class="vxp-playlist-data" type="application/json">'
        '[{"advert": {"assetId": "other"}, "media": {"externalId": "p2727272", "caption": "VXP Other", "durationInSeconds": 30}},'
        '{"advert": {"assetId": "27272727"}, "media": {"externalId": "p2727273", "caption": "VXP Match", "durationInSeconds": 45}}]'
        '</script>'),
}

BBC_ARTICLE_PAGE = ('<html><head>'
                    '<meta property="og:title" content="Article OG Title">'
                    '<meta property="og:description" content="  Article description.  ">'
                    '</head><body>'
                    '<div typeof="Clip" resource="https://www.bbc.co.uk/programmes/p2828282"></div>'
                    '<div typeof="Clip" resource="https://www.bbc.co.uk/programmes/p2828283"></div>'
                    '</body></html>')

BBC_EPISODES = {
    'programme': {
        'title': {'default': 'Episodes Series'},
        'synopsis': {'large': 'Episodes large synopsis.',
                     'medium': 'Episodes medium synopsis.'},
        'entities': {'results': [
            {'episode': {
                'id': 'p2929292',
                'title': {'default': 'Series Name'},
                'subtitle': {'default': 'Episode One'},
                'image': {'default': 'https://cdn.example.com/bbc/{recipe}/ep1.jpg'},
                'labels': {'category': 'Drama'},
                'synopsis': {'medium': 'Episode one synopsis.'},
            }},
            {'episode': {
                'id': 'p2929293',
                'title': {'default': 'Series Name'},
                'subtitle': {'default': 'Episode Two'},
                'image': {'default': 'https://cdn.example.com/bbc/{recipe}/ep2.jpg'},
                'labels': {'category': 'Drama'},
                'synopsis': {'small': 'Episode two synopsis.'},
            }},
            {'episode': {}},
        ]},
    },
}
BBC_GROUP = {'group_episodes': {
    'group': {'title': 'Group Title',
              'synopses': {'large': 'Group large synopsis.'}},
    'elements': [
        {'id': 'p3030303', 'title': 'Group Series', 'subtitle': 'Group Episode One',
         'images': {'standard': 'https://cdn.example.com/bbc/{recipe}/g1.jpg'},
         'labels': {'category': 'Comedy'},
         'synopses': {'medium': 'Group episode synopsis.'}},
        {'id': 'p3030304', 'title': 'Group Series', 'subtitle': 'Group Episode Two',
         'images': {'standard': 'https://cdn.example.com/bbc/{recipe}/g2.jpg'},
         'synopses': {'small': 'Group episode two synopsis.'}},
    ],
}}

BBC_PLAYLIST_PAGE1 = ('<html><head>'
                      '<meta property="og:title" content="Playlist OG Title">'
                      '<meta property="og:description" content="Playlist description.">'
                      '</head><body>'
                      '<div data-pid="p3131313"></div>'
                      '<div data-pid="p3131314"></div>'
                      '<li class="pagination__next"><a href="/programmes/b3131313/episodes?page=2">Next</a></li>'
                      '</body></html>')
BBC_PLAYLIST_PAGE2 = ('<html><head>'
                      '<meta property="og:title" content="Playlist OG Title">'
                      '<meta property="og:description" content="Playlist description.">'
                      '</head><body>'
                      '<div data-pid="p3131315"></div>'
                      '</body></html>')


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


def _http_error(status, reason):
    from yt_dlp.networking.exceptions import HTTPError

    class _Resp:
        pass
    resp = _Resp()
    resp.status = status
    resp.reason = reason
    return ExtractorError(f'HTTP Error {status}: {reason}',
                          cause=HTTPError(resp))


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
        from urllib.parse import urlencode
        url += ('&' if '?' in url else '?') + urlencode(query, doseq=True)
    body = data.decode() if isinstance(data, bytes) else (data or '')

    # twitter
    if url.startswith('https://api.x.com/1.1/guest/activate.json'):
        return FakeResponse(_j(GUEST), url)
    if url.startswith('https://x.com/i/api/graphql/'):
        if 'TweetResultByRestId' in url:
            for twid, tweet in TWEETS.items():
                if f'"tweetId":"{twid}"' in url or f'tweetId%22%3A%22{twid}' in url \
                        or twid in url:
                    return FakeResponse(_j(tweet), url)
        if 'BroadcastQuery' in url:
            for bid, broadcast in BROADCASTS.items():
                if bid in url:
                    return FakeResponse(_j(broadcast), url)
        if 'AudioSpaceById' in url:
            for sid, space in SPACES.items():
                if sid in url:
                    return FakeResponse(_j(space), url)
    if url.startswith('https://api.x.com/1.1/statuses/show/2001.json'):
        return FakeResponse(_j(LEGACY_TWEET), url)
    if url.startswith('https://cdn.syndication.twimg.com/tweet-result'):
        return FakeResponse(_j(SYNDICATION_TWEET), url)
    if url.startswith('https://api.x.com/1.1/live_video_stream/status/'):
        if 'mk-bcast-geo' in url:
            return FakeResponse(_j({'source': {
                'noRedirectPlaybackUrl':
                    'https://cdn.example.com/live_video_stream/geoblocked/x.m3u8'}}), url)
        if 'audio-space' in url or 'mk-space-' in url:
            return FakeResponse(_j({'source': {
                'location': 'https://cdn.example.com/tw/audio-space/master.m3u8'}}), url)
        return FakeResponse(_j({'source': {
            'noRedirectPlaybackUrl':
                'https://cdn.example.com/tw/broadcast/master.m3u8?type=live'}}), url)
    if url.startswith('https://api.x.com/1.1/live_event/1/555/timeline.json'):
        return FakeResponse(_j(EVENT_TWEETS), url)
    if url.startswith('https://api.x.com/1.1/live_event/1/556/timeline.json'):
        return FakeResponse(_j(EVENT_BROADCAST), url)
    if url.startswith('https://amp.twimg.com/v/'):
        return FakeResponse(AMPLIFY_PAGE, url)
    if url.startswith('https://cdn.example.com/vmap/'):
        return FakeResponse(VMAP, url)
    if url.startswith('https://t.co/unsafe123'):
        return FakeResponse(
            '', 'https://twitter.com/safety/unsafe_link_warning'
                '?unsafe_link=https://example.com/unsafe-target')
    if url.startswith('https://t.co/'):
        return FakeResponse('', 'https://example.com/short-target')

    # aenetworks
    if url.startswith('https://www.history.com/shows/test-show/season-1/episode-1'):
        return FakeResponse(AEN_PAGE, url)
    if url.startswith('https://www.mylifetime.com/movies/test-movie'):
        return FakeResponse(AEN_MOVIE_PAGE, url)
    if url.startswith('https://yoga.appsvcs.aetnd.com/graphql'):
        if '"list"' in body or 'list(slug:' in body:
            return FakeResponse(_j(AEN_COLLECTION), url)
        return FakeResponse(_j(AEN_SHOW), url)
    if url.startswith('https://yoga.appsvcs.aetnd.com/'):
        for vid, result in AEN_GRAPHQL.items():
            if f'"videoId": "{vid}"' in body or f'"videoId":"{vid}"' in body:
                return FakeResponse(_j(result), url)
    if url.startswith('https://link.theplatform.com/s/PROV1/'):
        if 'format=preview' in url:
            return FakeResponse(_j(TP_METADATA), url)
        if 'assetTypes=high_video_ak' in url:
            return FakeResponse(TP_SMIL_A, url)
        if 'switch=hls_high_fastly' in url:
            return FakeResponse(TP_SMIL_B, url)
        return FakeResponse(TP_SMIL_UNAVAILABLE, url)
    if url.startswith('https://www.biography.com/video/'):
        return FakeResponse(BIOGRAPHY_PAGE, url)

    # bbc mediaselector / manifests
    if url.startswith('https://open.live.bbc.co.uk/mediaselector/'):
        # .../mediaset/<set>/vpid/<vpid>
        parts = url.split('/')
        media_set = parts[parts.index('mediaset') + 1]
        vpid = parts[parts.index('vpid') + 1]
        if vpid == 'p1111111':
            if media_set == 'iptv-all':
                return FakeResponse(_j(MEDIA_SELECTOR_MAIN), url)
            return FakeResponse(_j(MEDIA_SELECTOR_PC), url)
        if vpid in ('p4444444', 'p4444445') and media_set == 'iptv-all':
            return FakeResponse(_j({'result': 'selectionunavailable'}), url)
        if media_set in ('pc',):
            return FakeResponse(_j(_media_selector_simple(vpid)), url)
        return FakeResponse(_j({'result': 'selectionunavailable'}), url)
    if url.startswith('https://cdn.example.com/bbc/playlist.asx'):
        return FakeResponse(ASX, url)
    if url.startswith('https://cdn.example.com/bbc/captions.xml'):
        return FakeResponse(CAPTIONS_XML, url)
    if url.startswith('http://www.bbc.co.uk/programmes/b3333333/playlist.json'):
        return FakeResponse(_j(BBC_PLAYLIST_JSON), url)
    if url.startswith('http://www.bbc.co.uk/programmes/b5555555/playlist.json'):
        raise _http_error(404, 'Not Found')
    if url.startswith('http://www.bbc.co.uk/programmes/b7777777/playlist.json'):
        raise _http_error(404, 'Not Found')
    if url.startswith('http://www.bbc.co.uk/iplayer/playlist/b5555555'):
        return FakeResponse(LEGACY_PLAYLIST, url)
    if url.startswith('http://www.bbc.co.uk/iplayer/playlist/b7777777'):
        return FakeResponse(LEGACY_NO_ITEMS, url)
    if 'playlist.sxml' in url:
        return FakeResponse(LEGACY_PLAYLIST, url)
    if url.startswith('https://graph.ibl.api.bbc.co.uk/'):
        payload = json.loads(body) if body else {}
        variables = payload.get('variables') or {}
        if variables.get('perPage') == 1:
            return FakeResponse(_j({'data': BBC_EPISODES}), url)
        if variables.get('page', 1) >= 2:
            empty = json.loads(_j(BBC_EPISODES))
            empty['programme']['entities']['results'] = []
            return FakeResponse(_j({'data': empty}), url)
        return FakeResponse(_j({'data': BBC_EPISODES}), url)
    if url.startswith('http://ibl.api.bbc.co.uk/ibl/v1/groups/'):
        from urllib.parse import parse_qs, urlparse
        qs = parse_qs(urlparse(url).query)
        if qs.get('per_page') == ['1']:
            return FakeResponse(_j(BBC_GROUP), url)
        if qs.get('page') == ['2']:
            empty = json.loads(_j(BBC_GROUP))
            empty['group_episodes']['elements'] = []
            return FakeResponse(_j(empty), url)
        return FakeResponse(_j(BBC_GROUP), url)

    # bbc pages
    if url.startswith('https://www.bbc.co.uk/iplayer/episode/p1111111'):
        return FakeResponse(BBC_PAGE_VPID, url)
    if url.startswith('https://www.bbc.co.uk/programmes/b3333333'):
        return FakeResponse(BBC_PAGE_PLAIN, url)
    if url.startswith('https://www.bbc.co.uk/programmes/b5555555'):
        return FakeResponse(BBC_PAGE_PLAIN, url)
    if url.startswith('https://www.bbc.co.uk/programmes/b7777777'):
        return FakeResponse(BBC_PAGE_PLAIN, url)
    if url.startswith('https://www.bbc.co.uk/programmes/b8888888'):
        return FakeResponse(BBC_PAGE_ERROR, url)
    if url.startswith('https://www.bbc.co.uk/programmes/articles/'):
        return FakeResponse(BBC_ARTICLE_PAGE, url)
    if url.startswith('https://www.bbc.co.uk/programmes/b3131313/episodes'):
        if 'page=2' in url:
            return FakeResponse(BBC_PLAYLIST_PAGE2, url)
        return FakeResponse(BBC_PLAYLIST_PAGE1, url)
    if url.startswith('https://www.bbc.com/news/'):
        slug = url.rstrip('/').rsplit('/', 1)[-1]
        # slug is like sxml-11111111 or uk-18181818
        for key, page in BBC_PAGES.items():
            if slug.startswith(key + '-') or slug == key:
                return FakeResponse(page, url)
        if slug.startswith('uk-'):
            return FakeResponse(BBC_PAGES['preload-asset'], url)
        if slug.startswith('vxp-'):
            return FakeResponse(BBC_PAGES['vxp'], url)

    if url.endswith('.m3u8') or '.m3u8?' in url or '/master.m3u8' in url:
        return FakeResponse(M3U8_MASTER, url)
    if url.endswith('.mpd'):
        return FakeResponse(MPD, url)
    raise ExtractorError('no fixture: ' + url)


InfoExtractor._request_webpage = fake_request


class FakeYDL:
    class Styles:
        EMPHASIS = None

    def __init__(self, params=None):
        self.params = {'compat_opts': set()}
        self.params.update(params or {})

        class _Jar:
            @staticmethod
            def get_cookie_header(url):
                return ''
        self.cookiejar = _Jar()

    def to_screen(self, *args, **kwargs):
        pass

    def report_warning(self, *args, **kwargs):
        pass

    def write_debug(self, *args, **kwargs):
        pass

    def deprecation_warning(self, *args, **kwargs):
        pass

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


def get_case(key):
    from yt_dlp.extractor.twitter import (
        TwitterAmplifyIE, TwitterBroadcastIE, TwitterCardIE, TwitterEventIE,
        TwitterIE, TwitterShortenerIE, TwitterSpacesIE)
    from yt_dlp.extractor.aenetworks import (
        AENetworksCollectionIE, AENetworksIE, AENetworksShowIE, BiographyIE,
        HistoryPlayerIE, HistoryTopicIE)
    from yt_dlp.extractor.bbc import (
        BBCIE, BBCCoUkArticleIE, BBCCoUkIE, BBCCoUkIPlayerEpisodesIE,
        BBCCoUkIPlayerGroupIE, BBCCoUkPlaylistIE)
    ignore = {'ignore_no_formats_error': True}
    return {
        'twitter-card': (TwitterCardIE, 'https://twitter.com/i/cards/tfw/v1/1001', {}),
        'twitter': (TwitterIE, 'https://x.com/testuser/status/1001', {}),
        'twitter-playlist': (TwitterIE, 'https://twitter.com/testuser/status/1002', {}),
        'twitter-index': (TwitterIE, 'https://twitter.com/testuser/status/1002/video/2', {}),
        'twitter-index-noplaylist': (TwitterIE, 'https://twitter.com/testuser/status/1002/video/1', {'noplaylist': True}),
        'twitter-card-broadcast': (TwitterIE, 'https://twitter.com/testuser/status/1003', {}),
        'twitter-card-unified': (TwitterIE, 'https://twitter.com/testuser/status/1004', {}),
        'twitter-card-amplify': (TwitterIE, 'https://twitter.com/testuser/status/1005', {}),
        'twitter-card-player': (TwitterIE, 'https://twitter.com/testuser/status/1006', {}),
        'twitter-card-summary': (TwitterIE, 'https://twitter.com/testuser/status/1007', {}),
        'twitter-card-audiospace': (TwitterIE, 'https://twitter.com/testuser/status/1008', {}),
        'twitter-expanded': (TwitterIE, 'https://twitter.com/testuser/status/1009', {}),
        'twitter-no-video': (TwitterIE, 'https://twitter.com/testuser/status/1010', {}),
        'twitter-no-video-ignore': (TwitterIE, 'https://twitter.com/testuser/status/1010', ignore),
        'twitter-tombstone': (TwitterIE, 'https://twitter.com/testuser/status/1011', {}),
        'twitter-protected': (TwitterIE, 'https://twitter.com/testuser/status/1012', {}),
        'twitter-retweet': (TwitterIE, 'https://twitter.com/testuser/status/1013', {}),
        'twitter-quoted': (TwitterIE, 'https://twitter.com/testuser/status/1014', {}),
        'twitter-photo-index': (TwitterIE, 'https://twitter.com/testuser/status/1015/photo/1', {}),
        'twitter-photo-video-index': (TwitterIE, 'https://twitter.com/testuser/status/1015/video/2', {}),
        'twitter-sensitive': (TwitterIE, 'https://twitter.com/testuser/status/1016', {}),
        'twitter-legacy': (TwitterIE, 'https://twitter.com/legacyuser/status/2001',
                           {'extractor_args': {'twitter': {'api': ['legacy']}}}),
        'twitter-syndication': (TwitterIE, 'https://twitter.com/synuser/status/3001',
                                {'extractor_args': {'twitter': {'api': ['syndication']}}}),
        'twitter-bad-api': (TwitterIE, 'https://twitter.com/testuser/status/1001',
                            {'extractor_args': {'twitter': {'api': ['bogus']}}}),
        'twitter-amplify': (TwitterAmplifyIE,
                            'https://amp.twimg.com/v/12345678-1234-1234-1234-123456789abc', {}),
        'twitter-broadcast': (TwitterBroadcastIE, 'https://twitter.com/i/broadcasts/1runABC', {}),
        'twitter-broadcast-upcoming': (TwitterBroadcastIE, 'https://twitter.com/i/broadcasts/1upABC', {}),
        'twitter-broadcast-upcoming-ignore': (TwitterBroadcastIE, 'https://twitter.com/i/broadcasts/1upABC', ignore),
        'twitter-broadcast-ended': (TwitterBroadcastIE, 'https://twitter.com/i/broadcasts/1endABC', {}),
        'twitter-broadcast-geo': (TwitterBroadcastIE, 'https://twitter.com/i/broadcasts/1geoABC', {}),
        'twitter-event': (TwitterEventIE, 'https://twitter.com/i/events/555', {}),
        'twitter-event-broadcast': (TwitterEventIE, 'https://twitter.com/i/events/556', {}),
        'twitter-spaces': (TwitterSpacesIE, 'https://twitter.com/i/spaces/1OdJrRUNabcde', {}),
        'twitter-spaces-upcoming': (TwitterSpacesIE, 'https://twitter.com/i/spaces/1OdJrUPPabcde', ignore),
        'twitter-spaces-ended': (TwitterSpacesIE, 'https://twitter.com/i/spaces/1OdJrENDabcde', {}),
        'twitter-spaces-postlive': (TwitterSpacesIE, 'https://twitter.com/i/spaces/1OdJrPOSTabcd', {}),
        'twitter-shortener': (TwitterShortenerIE, 'https://t.co/abc123', {}),
        'twitter-shortener-unsafe': (TwitterShortenerIE, 'https://t.co/unsafe123', {}),
        'twitter-shortener-tco': (TwitterShortenerIE, 'tco:xyz789', {}),
        'aenetworks': (AENetworksIE, 'https://www.history.com/shows/test-show/season-1/episode-1', {}),
        'aenetworks-movie': (AENetworksIE, 'https://www.mylifetime.com/movies/test-movie', {}),
        'aenetworks-collection': (AENetworksCollectionIE, 'https://watch.historyvault.com/list/test-collection', {}),
        'aenetworks-show': (AENetworksShowIE, 'http://www.history.com/shows/test-show', {}),
        'history-topic': (HistoryTopicIE, 'https://www.history.com/topics/valentines-day/history-of-valentines-day-video', {}),
        'history-player': (HistoryPlayerIE, 'https://www.biography.com/player/6003', {}),
        'biography': (BiographyIE, 'https://www.biography.com/video/test-person-2075049808', {}),
        'aenetworks-notfound': (HistoryPlayerIE, 'https://www.history.com/player/6999', {}),
        'bbc-couk': (BBCCoUkIE, 'https://www.bbc.co.uk/iplayer/episode/p1111111', {}),
        'bbc-couk-subs': (BBCCoUkIE, 'https://www.bbc.co.uk/iplayer/episode/p1111111',
                          {'writesubtitles': True}),
        'bbc-couk-playlist-json': (BBCCoUkIE, 'https://www.bbc.co.uk/programmes/b3333333', {}),
        'bbc-couk-legacy': (BBCCoUkIE, 'https://www.bbc.co.uk/programmes/b5555555', {}),
        'bbc-couk-noitems': (BBCCoUkIE, 'https://www.bbc.co.uk/programmes/b7777777', {}),
        'bbc-couk-error': (BBCCoUkIE, 'https://www.bbc.co.uk/programmes/b8888888', {}),
        'bbc-sxml': (BBCIE, 'https://www.bbc.com/news/sxml-11111111', {}),
        'bbc-playable-object': (BBCIE, 'https://www.bbc.com/news/playable-object-12121212', {}),
        'bbc-playable-other': (BBCIE, 'https://www.bbc.com/news/playable-other-12121213', {}),
        'bbc-group': (BBCIE, 'https://www.bbc.com/news/group-12121214', {}),
        'bbc-single': (BBCIE, 'https://www.bbc.com/news/single-13131313', {}),
        'bbc-reel': (BBCIE, 'https://www.bbc.com/news/reel-14141414', {}),
        'bbc-morph-lead': (BBCIE, 'https://www.bbc.com/news/morph-lead-15151515', {}),
        'bbc-morph-video': (BBCIE, 'https://www.bbc.com/news/morph-video-16161616', {}),
        'bbc-preload-current': (BBCIE, 'https://www.bbc.com/news/preload-current-17171717', {}),
        'bbc-preload-asset': (BBCIE, 'https://www.bbc.com/news/uk-18181818', {}),
        'bbc-bbcthree-clip': (BBCIE, 'https://www.bbc.com/news/bbcthree-clip-19191919', {}),
        'bbc-bbcthree-playlist': (BBCIE, 'https://www.bbc.com/news/bbcthree-playlist-19191920', {}),
        'bbc-initial-article': (BBCIE, 'https://www.bbc.com/news/initial-article-20202020', {}),
        'bbc-initial-media': (BBCIE, 'https://www.bbc.com/news/initial-media-21212121', {}),
        'bbc-simorgh-video': (BBCIE, 'https://www.bbc.com/news/simorgh-video-22222222', {}),
        'bbc-simorgh-legacy': (BBCIE, 'https://www.bbc.com/news/simorgh-legacy-22222223', {}),
        'bbc-nextjs': (BBCIE, 'https://www.bbc.com/news/nextjs-23232323', {}),
        'bbc-smp': (BBCIE, 'https://www.bbc.com/news/smp-24242424', {}),
        'bbc-media-meta': (BBCIE, 'https://www.bbc.com/news/media-meta-25252525', {}),
        'bbc-media-asset': (BBCIE, 'https://www.bbc.com/news/media-asset-26262626', {}),
        'bbc-vxp': (BBCIE, 'https://www.bbc.com/news/vxp-27272727', {}),
        'bbc-article': (BBCCoUkArticleIE, 'https://www.bbc.co.uk/programmes/articles/testarticle1', {}),
        'bbc-iplayer-episodes': (BBCCoUkIPlayerEpisodesIE, 'https://www.bbc.co.uk/iplayer/episodes/b2929292', {}),
        'bbc-iplayer-episodes-page': (BBCCoUkIPlayerEpisodesIE, 'https://www.bbc.co.uk/iplayer/episodes/b2929292?page=1', {}),
        'bbc-iplayer-group': (BBCCoUkIPlayerGroupIE, 'https://www.bbc.co.uk/iplayer/group/b3030303', {}),
        'bbc-playlist': (BBCCoUkPlaylistIE, 'https://www.bbc.co.uk/programmes/b3131313/episodes', {}),
        'bbc-playlist-single': (BBCCoUkPlaylistIE, 'https://www.bbc.co.uk/programmes/b3131313/episodes?page=1', {}),
    }[key]


def main():
    cases = sys.argv[1:] or None
    import inspect
    src = inspect.getsource(get_case)
    keys = []
    for line in src.splitlines():
        stripped = line.strip()
        if stripped.startswith("'") and "': (" in stripped:
            keys.append(stripped.split("'")[1])
    for key in keys:
        if cases and key not in cases:
            continue
        cls, url, params = get_case(key)
        ie = cls(FakeYDL(params))
        try:
            info = ie.extract(url)
        except Exception as e:
            print(f'=== {key}: ERROR {type(e).__name__}: {e}')
            continue
        print(f'=== {key} ===')
        print(dump(info))


if __name__ == '__main__':
    main()
