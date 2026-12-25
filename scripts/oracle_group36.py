"""Oracle for group36 nbc.py portion of ytdlp.cpp.

Plain-Python replication of key transformations in
group36_draft_nbc.cpp / upstream nbc.py (NBCSportsVPlayer,
NBCSports, NBCSportsStream, NBCNews, NBCOlympics,
NBCOlympicsStream, NBCStations, BravoTV, Syfy +
NBCUniversalBaseIE), using the same canned fixtures as
group36_draft_nbc_test.cpp. No upstream import, no network.
Each part runs in its own function scope (helper names collide).
Usage: python3 group36_draft_nbc_oracle.py
Prints the expected values the C++ tests assert, and self-checks
the registration-order claim (suitable() is not virtual in C++ and
PyRegex has no lookaround, so NBCSports' (?!vplayer/) is dropped).
"""


def _oracle_dispatch():
    import re

    # Patterns as ported (lookahead/(?x) dropped), registration order.
    patterns = [
        ('NBCSportsVPlayer',
         r'https?://(?:vplayer\.nbcsports\.com|(?:www\.)?nbcsports\.com/vplayer)/(?:[^/]+/)+(?P<id>[0-9a-zA-Z_]+)'),
        ('NBCSports',
         r'https?://(?:www\.)?nbcsports\.com//?(?:[^/]+/)+(?P<id>[0-9a-z-]+)'),
        ('NBCSportsStream',
         r'https?://stream\.nbcsports\.com/.+?\bpid=(?P<id>\d+)'),
        ('NBCNews',
         r'https?://(?:www\.)?(?:nbcnews|today|msnbc)\.com/([^/]+/)*(?:.*-)?(?P<id>[^/?]+)'),
        ('nbcolympics',
         r'https?://www\.nbcolympics\.com/videos?/(?P<id>[0-9a-z-]+)'),
        ('nbcolympics:stream',
         r'https?://stream\.nbcolympics\.com/(?P<id>[0-9a-z-]+)'),
        ('NBCStations',
         r'https?://(?:www\.)?(?P<site>nbcbayarea|nbcboston|nbcchicago|nbcconnecticut|nbcdfw|nbclosangeles|nbcmiami|nbcnewyork|nbcphiladelphia|nbcsandiego|nbcwashington|necn|telemundo52|telemundoarizona|telemundochicago|telemundonuevainglaterra)\.com/(?:[^/?#]+/)*(?P<id>[^/?#]+)/?(?:$|[#?])'),
        ('BravoTV',
         r'https?://(?:www\.)?(?:bravotv|oxygen)\.com/(?:[^/?#]+/)+(?P<id>[^/?#]+)'),
        ('Syfy',
         r'https?://(?:www\.)?syfy\.com/[^/?#]+/(?:season-\d+/episode-\d+/(?:videos/)?|videos/)(?P<id>[^/?#]+)'),
    ]

    def dispatch(url, order=patterns):
        for key, pat in order:
            m = re.match(pat, url)
            if m:
                return key, m.groupdict()
        return None, {}

    cases = [
        ('https://www.nbcsports.com/vplayer/p/ABC/embed/XYZ_1',
         'NBCSportsVPlayer', 'XYZ_1'),
        ('https://vplayer.nbcsports.com/p/BxmELC/nbcsports_embed/select/9CsDKds0kvHI',
         'NBCSportsVPlayer', '9CsDKds0kvHI'),
        ('https://www.nbcsports.com/nhl/news/some-story-123',
         'NBCSports', 'some-story-123'),
        ('http://stream.nbcsports.com/nbcsn/generic?pid=206559',
         'NBCSportsStream', '206559'),
        ('https://www.nbcnews.com/news/us-news/some-headline-123456789',
         'NBCNews', '123456789'),
        ('https://www.today.com/video/aurora-669831235788',
         'NBCNews', '669831235788'),
        ('https://www.nbcolympics.com/videos/watch-final-minutes',
         'nbcolympics', 'watch-final-minutes'),
        ('https://stream.nbcolympics.com/womens-soccer',
         'nbcolympics:stream', 'womens-soccer'),
        ('https://www.nbclosangeles.com/news/local/fire-story/2968618/',
         'NBCStations', '2968618'),
        ('https://www.bravotv.com/top-chef/season-16/episode-15/videos/the-winner-is',
         'BravoTV', 'the-winner-is'),
        ('https://www.syfy.com/face-off/season-13/episode-10/videos/keyed-up',
         'Syfy', 'keyed-up'),
    ]
    for url, key, vid in cases:
        got_key, groups = dispatch(url)
        assert got_key == key, (url, got_key)
        assert groups['id'] == vid, (url, groups)
        print(f'dispatch {url} -> {key} id={vid}')

    # Load-bearing order: with NBCSports first (alphabetical ie_key
    # order), the dropped (?!vplayer/) lookahead lets it swallow
    # vplayer URLs. Upstream file order avoids this.
    swapped = [patterns[1], patterns[0]] + patterns[2:]
    got_key, _ = dispatch(
        'https://www.nbcsports.com/vplayer/p/ABC/embed/XYZ_1', swapped)
    assert got_key == 'NBCSports', got_key
    print('order check: NBCSports-first would steal vplayer URLs; '
          'NBCSportsVPlayer must register first')

    # NBCStations site group.
    _, groups = dispatch(
        'https://www.nbclosangeles.com/news/local/fire-story/2968618/')
    assert groups['site'] == 'nbclosangeles'
    print('stations site =', groups['site'])


def _oracle_sports_and_streams():
    import base64
    import re

    # NBCSportsVPlayer tp:releaseUrl.
    page = ('<div tp:releaseUrl="https://player.theplatform.com/p/'
            'BxmELC/select/9CsDKds0kvHI"></div>')
    url = re.search(r'tp:releaseUrl="(.+?)"', page).group(1)
    assert url == ('https://player.theplatform.com/p/BxmELC/select/'
                   '9CsDKds0kvHI')
    print('vplayer theplatform url =', url)

    # NBCSports embed extraction (iframe src + data-mpx-src forms).
    embed_re = (r'(?:iframe[^>]+|var video|div[^>]+data-(?:mpx-)?)'
                r'[sS]rc\s?=\s?"(?P<url>https?://(?:vplayer\.nbcsports'
                r'\.com|(?:www\.)?nbcsports\.com/vplayer)/[^"]+)')
    page1 = ('<iframe width="640" src="https://www.nbcsports.com/'
             'vplayer/p/ABC/embed/XYZ_1"></iframe>')
    page2 = ('<div class="player" data-mpx-src="https://vplayer.'
             'nbcsports.com/p/DEF/embed/UVW2"></div>')
    assert re.search(embed_re, page1).group('url') == \
        'https://www.nbcsports.com/vplayer/p/ABC/embed/XYZ_1'
    assert re.search(embed_re, page2).group('url') == \
        'https://vplayer.nbcsports.com/p/DEF/embed/UVW2'
    print('nbcsports embed urls ok')

    # NBCSportsStream source selection + is_live + placeholder b64.
    video_source = {
        'title': 'Tour Recap',
        'sourceUrl': 'https://cdn.example.com/source.m3u8',
        'iossourceUrl': 'https://cdn.example.com/ios.m3u8',
        'type': 'live',
    }
    source_url = None
    for k in ('source', 'msl4source', 'iossource', 'hlsv4'):
        sk = k + 'Url'
        source_url = video_source.get(sk) or video_source.get(sk + 'Alt')
        if source_url:
            break
    else:
        source_url = video_source['ottStreamUrl']
    assert source_url == 'https://cdn.example.com/source.m3u8'
    is_live = (video_source.get('type') == 'live'
               or video_source.get('status') == 'Live')
    assert is_live is True
    # AdobePass stub placeholder (no real credential transcribed).
    token_b64 = base64.b64encode(
        b'PLACEHOLDER_ADOBEPASS_AUTH').decode()
    assert token_b64 == 'UExBQ0VIT0xERVJfQURPQkVQQVNTX0FVVEg='
    print('sports stream source =', source_url, 'is_live =', is_live)
    print('placeholder token b64 =', token_b64)

    # _get_mvpd_resource XML shape (adobepass.py).
    resource = (
        '<rss version="2.0" '
        'xmlns:media="http://search.yahoo.com/mrss/">'
        '<channel><title>nbcsports</title><item>'
        '<title>Tour Recap</title><guid>206559</guid>'
        '<media:rating scheme="urn:v-chip"></media:rating>'
        '</item></channel></rss>')
    assert base64.b64encode(resource.encode()).decode().startswith(
        'PHJzcyB2ZXJzaW9uPS')
    print('mvpd resource xml ok')

    # NBCOlympicsStream: pid, is_live mapping, title sanitising for
    # the MVPD resource (re.sub(r'[^\w\d ]+', '', title)).
    page = '<script>var pid = 2019740;</script>'
    assert re.search(r'pid\s*=\s*(\d+);', page).group(1) == '2019740'
    assert {'live': True, 'replay': False}.get('replay') is False
    assert {'live': True, 'replay': False}.get('live') is True
    clean = re.sub(r'[^\w\d ]+', '', "Women's Soccer: Group Round!")
    assert clean == 'Womens Soccer Group Round', clean
    print('olympics stream pid/is_live/clean title ok:', clean)


def _oracle_news():
    from datetime import datetime, timezone

    # videoAssets transformation (NBCNewsIE).
    assets = [
        {'format': 'M3U',
         'publicUrl': 'https://link.theplatform.com/s/Acct/media/guid/1/abc'},
        {'format': 'MP4',
         'publicUrl': 'https://cdn.example.com/news-720.mp4',
         'bitrate': 2500000, 'width': 1280, 'height': 720},
        {'format': 'MP4'},  # no publicUrl -> skipped
    ]
    direct = []
    for va in assets:
        public_url = va.get('publicUrl')
        if not public_url:
            continue
        if '://link.theplatform.com/' in public_url:
            public_url += '?format=redirect'
            assert public_url.endswith('?format=redirect')
            continue  # M3U -> m3u8 formats (1 variant in fixture)
        tbr = int(va['bitrate'] / 1000)
        direct.append({
            'format_id': f"{va['format']}-{tbr}",  # join_nonempty '-'
            'url': public_url, 'width': va['width'],
            'height': va['height'], 'tbr': tbr, 'ext': 'mp4',
        })
    assert direct == [{
        'format_id': 'MP4-2500',
        'url': 'https://cdn.example.com/news-720.mp4',
        'width': 1280, 'height': 720, 'tbr': 2500, 'ext': 'mp4'}]
    print('nbcnews direct format =', direct[0])

    # duration '1:30' -> 90; datePublished -> timestamp.
    assert 1 * 60 + 30 == 90
    ts = int(datetime(2024, 1, 2, 3, 4, 5,
                      tzinfo=timezone.utc).timestamp())
    assert ts == 1704164645, ts
    print('nbcnews duration = 90 timestamp =', ts)

    # closedCaptioning: empty values dropped, rest under 'en'.
    cc = {'a': 'https://cdn.example.com/cc1.vtt', 'b': '',
          'c': 'https://cdn.example.com/cc2.vtt'}
    en = [{'url': u} for u in cc.values() if u]
    assert len(en) == 2
    print('nbcnews subtitles en count =', len(en))


def _oracle_stations():
    import re
    from datetime import datetime, timezone

    resolutions = {'1080': '1920', '720': '1280', '540': '960',
                   '360': '640', '234': '416'}
    video_url = 'https://cdn.example.com/fire123-720p.mp4'
    basename = video_url.rsplit('/', 1)[-1]
    height = re.search(r'\d+-(\d+)p', basename).group(1)
    assert height == '720'
    assert int(resolutions[height]) == 1280
    print('stations direct mp4: height =', height, 'width = 1280')

    # SMIL dur="112513ms" -> float_or_none(remove_end, scale=1000).
    dur = float('112513ms'[:-2]) / 1000
    assert abs(dur - 112.513) < 1e-9
    print('stations duration =', dur)

    # date_string datetime attribute -> timestamp.
    date_string = '<time datetime="2022-08-22T12:00:00Z">x</time>'
    dt = re.search(r'datetime="([^"]+)"', date_string).group(1)
    ts = int(datetime.fromisoformat(
        dt.replace('Z', '+00:00')).timestamp())
    assert ts == 1661169600, ts
    print('stations timestamp =', ts)

    # Live title / mode query.
    assert 'nbcboston' + ' livestream' == 'nbcboston livestream'
    print('stations live title ok')


def _oracle_nbcu():
    import re
    from datetime import datetime, timezone

    # _M3U8_RE template substitution (Syfy fixture).
    m3u8_re = (r'https?://[^/?#]+/prod/[\w-]+/(?P<folders>[^?#]+/)'
               r'cmaf/mpeg_(?:cbcs|cenc)\w*/master_cmaf\w*\.m3u8')
    orig = ('https://vod.example.com/prod/video/folder1/folder2/'
            'cmaf/mpeg_cbcs/master_cmaf.m3u8')
    m = re.fullmatch(m3u8_re, orig)
    assert m and m.group('folders') == 'folder1/folder2/', m
    tmpl = 'https://vod.example.com/prod/video/{folders}master_hls.m3u8'
    final = tmpl.format(folders=m.group('folders'))
    assert final == ('https://vod.example.com/prod/video/folder1/'
                     'folder2/master_hls.m3u8')
    assert '/mpeg_cbcs' not in final  # no report_drm after template
    print('nbcu template url =', final)

    # DRM fixture: no template -> still cenc -> report_drm raises.
    drm = 'https://cdn.example.com/drm/cmaf/mpeg_cenc/master_cmaf.m3u8'
    assert '/mpeg_cenc' in drm
    assert re.fullmatch(m3u8_re, drm) is None  # no /prod/ segment
    print('nbcu drm url stays drm (report_drm)')

    # theplatform metadata parse (Bravo fixture) + page overlay.
    tp = {
        'title': 'TP Title', 'duration': 62000,
        'pubDate': 1700000000000, 'billingCode': 'NBCU-BRAVO',
        'author': 'Jane Doe',
        'categories': [{'label': 'category', 'name': 'Series/Top Chef'},
                       {'label': 'other', 'name': 'Skip Me'},
                       {'name': 'No Label'}],
        'keywords': 'a; b,c',
        'ratings': [{'rating': 'TV-PG'}],
        'chapters': [{'startTime': 0, 'endTime': 30000},
                     {'startTime': 30000, 'endTime': 61000}],
        'x$seasonNumber': 99, 'x$episodeNumber': 7,
        'x$show': 'TP Show', 'x$programmingType': 'Full Episode',
    }
    categories = [c['name'] for c in tp['categories']
                  if c.get('label') in ('category', None)]
    assert categories == ['Series/Top Chef', 'No Label']
    tags = [t for t in re.split(r'[;,]\s?', tp['keywords']) if t]
    assert tags == ['a', 'b', 'c']
    assert tp['duration'] / 1000 == 62.0
    chapters = [{'start_time': c['startTime'] / 1000,
                 'end_time': c['endTime'] / 1000}
                for c in tp['chapters']]
    assert chapters[1] == {'start_time': 30.0, 'end_time': 61.0}
    age_limit = {'TV-PG': 10}[tp['ratings'][0]['rating']]
    assert age_limit == 10
    print('tp categories =', categories, 'tags =', tags,
          'age_limit =', age_limit)

    # Page metadata overlays parsed_info (title/duration/season/...).
    metadata = {'title': 'The Winner Is', 'durationInSeconds': 61,
                'airDate': '2024-02-03T04:05:06Z', 'seasonNumber': 16,
                'episodeNumber': 15, 'episodeTitle': 'Finale',
                'show': 'Top Chef'}
    ts = int(datetime.fromisoformat(
        metadata['airDate'].replace('Z', '+00:00')).timestamp())
    assert ts == 1706933106, ts
    assert metadata['seasonNumber'] != tp['x$seasonNumber']  # 16 wins
    print('bravo overlay: title =', metadata['title'],
          'duration =', metadata['durationInSeconds'],
          'timestamp =', ts)

    # Archive ids: Syfy has old_ie_key, Bravo does not.
    assert 'theplatform' + ' ' + 'syfy-guid' == 'theplatform syfy-guid'
    print('syfy _old_archive_ids = [theplatform syfy-guid]; '
          'bravo: none')


"""Oracle for group36 SkyIt portion (skyit.py) of ytdlp.cpp.

Plain-Python replication of key transformations, same canned fixtures
as group36_draft_skyit_test.cpp. No upstream import, no network.
Each part runs in its own function scope (helper names collide).
Usage: python3 group36_draft_skyit_oracle.py
"""


def _oracle_skyit():
    """Oracle fragment for group36 SkyIt portion of ytdlp.cpp.

    Replicates upstream skyit.py (SkyItBaseIE + SkyItPlayerIE,
    SkyItVideoIE, SkyItVideoLiveIE, SkyItIE, SkyItArteIE, CieloTVItIE,
    TV8ItIE, TV8ItLiveIE, TV8ItPlaylistIE) on the same canned fixtures
    as group36_draft_skyit_test.cpp, including the C++ deviations:
    placeholder tokens, dropped None keys, guarded crash sites, and
    the (?!video) prefix-trie rewrite. Prints the expected values the
    C++ tests assert and self-checks the registration-order claims
    (suitable() is not virtual in C++).
    """
    import re
    from datetime import datetime, timezone
    from urllib.parse import parse_qs, urljoin, urlparse

    # ---- fixtures (shared with the C++ test fragment) ----

    # Placeholder tokens: upstream _TOKEN_MAP values are NOT transcribed
    # (see draft header); keys and fallback behaviour are replicated.
    TOKEN_MAP = {
        'cielo': 'PLACEHOLDER_TOKEN_CIELO',
        'hotclub': 'PLACEHOLDER_TOKEN_HOTCLUB',
        'mtv8': 'PLACEHOLDER_TOKEN_MTV8',
        'salesforce': 'PLACEHOLDER_TOKEN_SALESFORCE',
        'sitocommerciale': 'PLACEHOLDER_TOKEN_SITOCOMMERCIALE',
        'sky': 'PLACEHOLDER_TOKEN_SKY',
        'skyarte': 'PLACEHOLDER_TOKEN_SKYARTE',
        'theupfront': 'PLACEHOLDER_TOKEN_THEUPFRONT',
    }

    PLAYER_VIDEO = {  # getVideoData id=631227
        'type': 'vod', 'title': 'Uomo ucciso da uno squalo in Australia',
        'hls_url': 'https://cdn.example.com/sky/vod.m3u8',
        'video_still': '',  # falsy: dict_get skips to the next key
        'video_still_medium': 'https://video.sky.it/still/medium.jpg',
        'thumb': 'https://video.sky.it/still/thumb.jpg',
        'short_desc': 'Shark desc', 'create_date': '2020-11-22 12:03:12',
        'duration_sec': 26, 'duration': '0:26',
    }
    PLAYER_VIDEO2 = {  # getVideoData id=631228: duration fallback
        'title': 'Second video',
        'hls_url': 'https://cdn.example.com/sky/vod.m3u8',
        'thumb': 'https://video.sky.it/still/only-thumb.jpg',
        'short_desc': '', 'duration_sec': 0, 'duration': '1:02:03',
    }
    GEO_VIDEO = {'geob': True}                       # id=999001
    GEO_LIVE = {'type': 'live', 'geoblock': 1}       # id=999002
    MISSING_VIDEO = {}                               # id=999003

    LIVE_STREAM = {  # getLivestream id=1 (video.sky.it/diretta/tg24)
        'type': 'live', 'title': 'Diretta TG24',
        'streaming_url': 'https://cdn.example.com/sky/live.m3u8',
        'short_desc': 'Guarda la diretta streaming di SkyTg24.',
        'create_date': '2022-11-03 10:00:00',
    }
    TV8_STREAM = {  # getLivestream id=7 (tv8.it/streaming)
        'type': 'live', 'title': 'TV8 Live (stream)',
        'streaming_url': 'https://cdn.example.com/sky/live.m3u8',
        'short_desc': 'Stream desc',
    }
    TV8_METADATA = {  # tv8.it/api/getStreaming
        'info': {
            'title': {'text': 'TV8 Live Now'},
            'description': {'html': '<p>Watch &amp; enjoy</p>'},
        },
    }

    PLAYLIST_DATA = {  # props.pageProps.data, tv8-gialappas-night
        'lastContent': {'cards': [
            {'href': '/video/foo-123',
             'extraData': {'videoDesc': 'Desc one', 'asset_id': '123'},
             'image': {'src': 'https://static.sky.it/1.jpg'},
             'title': {'typography': {'text': 'Title one'}}},
            # numeric asset_id/videoDesc: {str} traverse drops them;
            # relative image src: url_or_none drops it
            {'href': 'https://www.tv8.it/video/bar-456',
             'extraData': {'videoDesc': 999, 'asset_id': 456},
             'image': {'src': '/relative.jpg'},
             'title': {'typography': {'text': 'Title two'}}},
            {'href': ''},          # falsy href: filtered upstream too
            {'extraData': {}},     # no href: KeyError upstream, skipped
            'junk',                # non-object card: skipped
        ]},
        'card': {'desktop': {
            'description': {'html': '<p>Show &amp; desc</p>'},
            'image': {'src': 'https://static.sky.it/show.jpg'},
            'title': {'text': "Tv8 Gialappa's Night"},
        }},
    }
    EMPTY_PLAYLIST_DATA = {}

    SPORT_PAGE = '<html><div data-videoid="789222"></div></html>'
    ARTE_PAGE = ('<html><script>{"embedUrl": '
                 '"//player.sky.it/player/external.html?id=788962'
                 '&domain=skyarte"}</script></html>')
    CIELO_PAGE = '<html><script>var videoId = "499240";</script></html>'

    # ---- replicated upstream helpers (standalone) ----

    def dict_get(d, keys):
        for val in map(d.get, keys):
            if val is not None and val:
                return val
        return None

    def int_or_none(v):
        try:
            return int(v)
        except (TypeError, ValueError):
            return None

    def parse_duration(s):
        if not isinstance(s, str) or not s.strip():
            return None
        parts = s.strip().split(':')
        if not all(p.isdigit() for p in parts):
            return None
        total = 0
        for p in parts:
            total = total * 60 + int(p)
        return total

    def unified_timestamp(s):
        if not isinstance(s, str):
            return None
        try:
            dt = datetime.strptime(s, '%Y-%m-%d %H:%M:%S')
        except ValueError:
            return None
        return int(dt.replace(tzinfo=timezone.utc).timestamp())

    def clean_html(html):
        if html is None:
            return None
        text = re.sub(r'\s+', ' ', html)
        text = re.sub(r'<.*?>', '', text)
        return text.replace('&amp;', '&').strip()

    def url_or_none(url):
        return url if isinstance(url, str) and re.match(r'https?://', url) \
            else None

    def drop_none(d):
        return {k: v for k, v in d.items() if v is not None}

    class GeoRestricted(Exception):
        countries = ['IT']

    def parse_video(video, video_id, formats):
        is_live = video.get('type') == 'live'
        hls_url = video.get(('streaming' if is_live else 'hls') + '_url')
        if not hls_url and video.get('geoblock' if is_live else 'geob'):
            raise GeoRestricted()
        if not hls_url:
            raise ValueError('no hls url')  # C++ ExtractorError guard
        return drop_none({
            'id': video_id,
            'title': video.get('title'),
            'formats': formats,
            'thumbnail': dict_get(
                video, ('video_still', 'video_still_medium', 'thumb')),
            'description': video.get('short_desc') or None,
            'timestamp': unified_timestamp(video.get('create_date')),
            'duration': int_or_none(video.get('duration_sec'))
                        or parse_duration(video.get('duration')),
            'is_live': is_live,
        })

    def player_url_result(video_id, domain='sky'):
        return {'_type': 'url', 'ie_key': 'SkyItPlayer', 'id': video_id,
                'url': 'https://player.sky.it/player/external.html'
                       f'?id={video_id}&domain={domain}'}

    def token_for_url(url):
        domain = parse_qs(urlparse(url).query).get('domain', [None])[0]
        return dict_get(TOKEN_MAP, (domain, 'sky'))

    def traverse_str(obj, *keys):
        cur = obj
        for k in keys:
            if not isinstance(cur, dict):
                return None
            cur = cur.get(k)
        return cur if isinstance(cur, str) else None

    def tv8_live(metadata):
        out = parse_video(TV8_STREAM, 'tv8', ['live-format'])
        # upstream **traverse_obj(metadata, ('info', {...})); traverse
        # drops None values. Deviation: absent metadata/info crashes
        # upstream (**None); C++ keeps the livestream fields.
        info = metadata.get('info') if isinstance(metadata, dict) else None
        if isinstance(info, dict):
            title = traverse_str(info, 'title', 'text')
            if title is not None:
                out['title'] = title
            desc = clean_html(traverse_str(info, 'description', 'html'))
            if desc is not None:
                out['description'] = desc
        return out

    def playlist(data, playlist_id):
        entries = []
        cards = ((data.get('lastContent') or {}).get('cards')
                 if isinstance(data, dict) else None) or []
        for card in cards:
            href = card.get('href') if isinstance(card, dict) else None
            if not href:
                continue
            entries.append(drop_none({
                '_type': 'url', 'ie_key': 'TV8It',
                'url': urljoin('https://tv8.it', href),
                'description': traverse_str(
                    card, 'extraData', 'videoDesc'),
                'id': traverse_str(card, 'extraData', 'asset_id'),
                'thumbnail': url_or_none(traverse_str(card, 'image', 'src')),
                'title': traverse_str(card, 'title', 'typography', 'text'),
            }))
        desktop = ((data.get('card') or {}).get('desktop')
                   if isinstance(data, dict) else None) or {}
        return drop_none({
            '_type': 'playlist', 'id': playlist_id, 'entries': entries,
            'description': clean_html(
                traverse_str(desktop, 'description', 'html')),
            'thumbnail': url_or_none(traverse_str(desktop, 'image', 'src')),
            'title': traverse_str(desktop, 'title', 'text'),
        })

    # ---- dispatch / registration order ----

    # Upstream _VALID_URL patterns; TV8ItPlaylist also in the C++
    # prefix-trie form (must be equivalent).
    PATTERNS = [
        ('CieloTVIt', r'https?://(?:www\.)?cielotv\.it/video/(?P<id>[^.]+)\.html'),
        ('SkyItArte', r'https?://arte\.sky\.it/video/(?P<id>[^/?&#]+)'),
        ('SkyIt', r'https?://(?:sport|tg24)\.sky\.it(?:/[^/]+)*/\d{4}/\d{2}/\d{2}/(?P<id>[^/?&#]+)'),
        ('SkyItPlayer', r'https?://player\.sky\.it/player/(?:external|social)\.html\?.*?\bid=(?P<id>\d+)'),
        ('SkyItVideo', r'https?://(?:masterchef|video|xfactor)\.sky\.it(?:/[^/]+)*/video/[0-9a-z-]+-(?P<id>\d+)'),
        ('SkyItVideoLive', r'https?://video\.sky\.it/diretta/(?P<id>[^/?&#]+)'),
        ('TV8It', r'https?://(?:www\.)?tv8\.it/(?:show)?video/(?:[0-9a-z-]+-)?(?P<id>\d+)'),
        ('TV8ItLive', r'https?://(?:www\.)?tv8\.it/streaming'),
        ('TV8ItPlaylist', r'https?://(?:www\.)?tv8\.it/(?!video)[^/#?]+/(?P<id>[^/#?]+)'),
    ]
    PLAYLIST_TRIE = (
        r'https?://(?:www\.)?tv8\.it/'
        r'(?:[^v/#?][^/#?]*|v(?:[^i/#?][^/#?]*)?|vi(?:[^d/#?][^/#?]*)?'
        r'|vid(?:[^e/#?][^/#?]*)?|vide(?:[^o/#?][^/#?]*)?)'
        r'/(?P<id>[^/#?]+)')

    def dispatch(url, patterns=PATTERNS):
        for key, pat in patterns:
            if re.match(pat, url):
                return key
        return None

    def main():
        # trie == upstream lookahead pattern on probe segments
        upstream_pl = dict(PATTERNS)['TV8ItPlaylist']
        for seg in ('video', 'videos', 'vide', 'vid', 'vi', 'v',
                    'showvideo', 'streaming', 'sport', 'videx', 'vix',
                    'video-1', 'intrattenimento'):
            for tail in ('abc', '123'):
                url = f'https://tv8.it/{seg}/{tail}'
                a = re.match(PLAYLIST_TRIE, url)
                b = re.match(upstream_pl, url)
                assert bool(a) == bool(b), url
                if a:
                    assert a.group('id') == b.group('id'), url

        cases = [
            ('https://www.cielotv.it/video/Il-lunedi-e-sempre-un-dramma.html', 'CieloTVIt'),
            ('https://arte.sky.it/video/oliviero-toscani-788962', 'SkyItArte'),
            ('https://sport.sky.it/calcio/serie-a/2022/11/03/brozovic-inter-news', 'SkyIt'),
            ('https://tg24.sky.it/mondo/2020/11/22/australia-squalo-uccide-uomo', 'SkyIt'),
            ('https://player.sky.it/player/external.html?id=631227&domain=sky', 'SkyItPlayer'),
            ('https://player.sky.it/player/social.html?domain=cielo&id=499240', 'SkyItPlayer'),
            ('https://video.sky.it/news/mondo/video/uomo-ucciso-631227', 'SkyItVideo'),
            ('https://xfactor.sky.it/video/x-factor-2020-replay-615820', 'SkyItVideo'),
            ('https://masterchef.sky.it/video/masterchef-9-562831', 'SkyItVideo'),
            ('https://video.sky.it/diretta/tg24', 'SkyItVideoLive'),
            ('https://www.tv8.it/video/ogni-mattina-630529', 'TV8It'),
            ('https://www.tv8.it/video/964361', 'TV8It'),
            # showvideo matches TV8It and the playlist pattern; order wins
            ('https://www.tv8.it/showvideo/foo-123', 'TV8It'),
            ('https://tv8.it/streaming', 'TV8ItLive'),
            # unanchored live pattern also wins over playlist here
            ('https://tv8.it/streaming/extra', 'TV8ItLive'),
            ('https://tv8.it/intrattenimento/tv8-gialappas-night', 'TV8ItPlaylist'),
            ('https://tv8.it/sport/uefa-europa-league', 'TV8ItPlaylist'),
            ('https://tv8.it/vide/abc', 'TV8ItPlaylist'),
            # (?!video) / trie: no extractor at all
            ('https://tv8.it/video/abc', None),
            ('https://tv8.it/videos/abc', None),
        ]
        for url, expected in cases:
            got = dispatch(url)
            assert got == expected, (url, got, expected)
        # playlist-first would steal showvideo/streaming-extra: the
        # tv8 order is load-bearing
        reordered = [p for p in PATTERNS if p[0] == 'TV8ItPlaylist'] + \
                    [p for p in PATTERNS if p[0] != 'TV8ItPlaylist']
        assert dispatch('https://www.tv8.it/showvideo/foo-123',
                        reordered) == 'TV8ItPlaylist'
        assert dispatch('https://tv8.it/streaming/extra',
                        reordered) == 'TV8ItPlaylist'

        # token slot selection (placeholder values)
        assert token_for_url(
            'https://player.sky.it/player/external.html?id=1&domain=cielo'
        ) == 'PLACEHOLDER_TOKEN_CIELO'
        assert token_for_url(
            'https://player.sky.it/player/external.html?id=1&domain=mtv8'
        ) == 'PLACEHOLDER_TOKEN_MTV8'
        assert token_for_url(
            'https://player.sky.it/player/external.html?id=1&domain=nope'
        ) == 'PLACEHOLDER_TOKEN_SKY'
        assert token_for_url(
            'https://player.sky.it/player/external.html?id=1'
        ) == 'PLACEHOLDER_TOKEN_SKY'

        # player_url_result domains per class
        assert player_url_result('631227')['url'].endswith(
            'id=631227&domain=sky')
        assert player_url_result('788962', 'skyarte')['url'].endswith(
            'domain=skyarte')
        assert player_url_result('499240', 'cielo')['url'].endswith(
            'domain=cielo')
        assert player_url_result('630529', 'mtv8')['url'].endswith(
            'domain=mtv8')

        # page regexes
        assert re.search(r'data-videoid="(\d+)"', SPORT_PAGE).group(1) \
            == '789222'
        assert re.search(
            r'"embedUrl"\s*:\s*"(?:https:)?//player\.sky\.it/player/'
            r'external\.html\?[^"]*\bid=(\d+)', ARTE_PAGE).group(1) \
            == '788962'
        assert re.search(r'videoId\s*=\s*"(\d+)"', CIELO_PAGE).group(1) \
            == '499240'

        # _parse_video
        info = parse_video(PLAYER_VIDEO, '631227', ['f1080', 'f720'])
        assert info['title'] == 'Uomo ucciso da uno squalo in Australia'
        assert info['thumbnail'] == 'https://video.sky.it/still/medium.jpg'
        assert info['description'] == 'Shark desc'
        assert info['timestamp'] == 1606046592, info['timestamp']
        assert info['duration'] == 26 and info['is_live'] is False
        info2 = parse_video(PLAYER_VIDEO2, '631228', ['f1080', 'f720'])
        assert info2['thumbnail'] == \
            'https://video.sky.it/still/only-thumb.jpg'
        assert 'description' not in info2 and 'timestamp' not in info2
        assert info2['duration'] == 3723  # 0 sec falls through to 1:02:03
        live = parse_video(LIVE_STREAM, '1', ['live-format'])
        assert live['is_live'] is True and live['title'] == 'Diretta TG24'
        assert live['timestamp'] == 1667469600, live['timestamp']
        assert 'duration' not in live
        for video, vid in ((GEO_VIDEO, '999001'), (GEO_LIVE, '999002')):
            try:
                parse_video(video, vid, [])
                raise AssertionError('expected geo')
            except GeoRestricted as e:
                assert e.countries == ['IT']
        try:
            parse_video(MISSING_VIDEO, '999003', [])
            raise AssertionError('expected missing-hls error')
        except ValueError:
            pass

        # TV8 live metadata merge + failure deviation
        merged = tv8_live(TV8_METADATA)
        assert merged['id'] == 'tv8' and merged['is_live'] is True
        assert merged['title'] == 'TV8 Live Now'
        assert merged['description'] == 'Watch & enjoy'
        unmerged = tv8_live(None)
        assert unmerged['title'] == 'TV8 Live (stream)'
        assert unmerged['description'] == 'Stream desc'

        # playlist
        pl = playlist(PLAYLIST_DATA, 'tv8-gialappas-night')
        assert pl['title'] == "Tv8 Gialappa's Night"
        assert pl['description'] == 'Show & desc'
        assert pl['thumbnail'] == 'https://static.sky.it/show.jpg'
        assert len(pl['entries']) == 2, pl['entries']
        e0, e1 = pl['entries']
        assert e0 == {'_type': 'url', 'ie_key': 'TV8It',
                      'url': 'https://tv8.it/video/foo-123',
                      'description': 'Desc one', 'id': '123',
                      'thumbnail': 'https://static.sky.it/1.jpg',
                      'title': 'Title one'}, e0
        assert e1['url'] == 'https://www.tv8.it/video/bar-456'
        assert e1['title'] == 'Title two'
        assert 'id' not in e1 and 'description' not in e1
        assert 'thumbnail' not in e1
        empty = playlist(EMPTY_PLAYLIST_DATA, 'empty-show')
        assert empty == {'_type': 'playlist', 'id': 'empty-show',
                         'entries': []}, empty

        print('skyit oracle OK: dispatch=%d cases, timestamp=%d, '
              'live_timestamp=%d, playlist_entries=%d'
              % (len(cases), info['timestamp'], live['timestamp'],
                 len(pl['entries'])))

    main()


if __name__ == '__main__':
    _oracle_dispatch()
    _oracle_sports_and_streams()
    _oracle_news()
    _oracle_stations()
    _oracle_nbcu()
    print('oracle_group36_nbc: all checks passed')
    _oracle_skyit()
    print('oracle_group36: all checks passed')
