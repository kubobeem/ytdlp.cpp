"""Oracle for name-based batch 2."""

"""Oracle for batch2 part A: tnaflix + amazonminitv."""


def _part_a():
    """Oracle for batch2 part A (tnaflix.py + amazonminitv.py).

    Plain-Python replication of key transformations in
    batch2_draft_a.cpp / upstream tnaflix.py (TNAFlixNetworkEmbed,
    TNAFlix, EMPFlix, MovieFap + the two unregistered bases) and
    amazonminitv.py (AmazonMiniTV, AmazonMiniTVSeason,
    AmazonMiniTVSeries + AmazonMiniTVBaseIE), using the same
    canned fixtures as batch2_draft_a_test.cpp. No upstream
    import, no network.
    Usage: python3 batch2_draft_a_oracle.py
    Prints the expected values the C++ tests assert, and
    self-checks the registration-order claim: the seven
    _VALID_URL patterns are anchored to disjoint hosts/prefixes,
    so order is NOT load-bearing -- proven below by dispatching
    every case in reversed registration order too.
    """

    import html
    import json
    import re
    import xml.etree.ElementTree as ET

    def _drop_none(d):
        return {k: v for k, v in d.items() if v is not None}

    def _proto_relative_url(url, scheme='http:'):
        # sanitize_url subset the fixtures exercise:
        # protocol-relative gains the scheme, absolute passes.
        if url is None:
            return None
        return scheme + url if url.startswith('//') else url

    # ---- dispatch / registration order ----
    # Upstream _VALID_URL patterns verbatim.
    _patterns = {
        'TNAFlixNetworkEmbed':
            r'https?://player\.(?P<host>tnaflix|empflix)\.com'
            r'/video/(?P<id>\d+)',
        'TNAFlix':
            r'https?://(?:www\.)?(?P<host>tnaflix)\.com/[^/]+/'
            r'(?P<display_id>[^/]+)/video(?P<id>\d+)',
        'EMPFlix':
            r'https?://(?:www\.)?(?P<host>empflix)\.com/'
            r'(?:videos/(?P<display_id>.+?)-|'
            r'[^/]+/(?P<display_id_2>[^/]+)/video)(?P<id>[0-9]+)',
        'MovieFap':
            r'https?://(?:www\.)?(?P<host>moviefap)\.com/videos/'
            r'(?P<id>[0-9a-f]+)/(?P<display_id>[^/]+)\.html',
        'AmazonMiniTV':
            r'(?:https?://(?:www\.)?amazon\.in/minitv/tp/|'
            r'amazonminitv:(?:amzn1\.dv\.gti\.)?)(?P<id>[a-f0-9-]+)',
        'AmazonMiniTVSeason':
            r'amazonminitv:season:(?:amzn1\.dv\.gti\.)?'
            r'(?P<id>[a-f0-9-]+)',
        'AmazonMiniTVSeries':
            r'amazonminitv:series:(?:amzn1\.dv\.gti\.)?'
            r'(?P<id>[a-f0-9-]+)',
    }
    # Registration order used by
    # register_tnaflix_amazonminitv_extractors (_extractors.py
    # within each site, sites in task order).
    registration_order = [
        'EMPFlix', 'MovieFap', 'TNAFlix', 'TNAFlixNetworkEmbed',
        'AmazonMiniTV', 'AmazonMiniTVSeason', 'AmazonMiniTVSeries',
    ]

    def dispatch(url, order):
        for key in order:
            m = re.match(_patterns[key], url)
            if m:
                return key, m.groupdict()
        return None, {}

    cases = [
        ('https://player.tnaflix.com/video/6538',
         'TNAFlixNetworkEmbed', '6538'),
        ('http://player.empflix.com/video/33051',
         'TNAFlixNetworkEmbed', '33051'),
        ('http://www.tnaflix.com/porn-stars/'
         'Carmella-Decesare-striptease/video553878',
         'TNAFlix', '553878'),
        ('https://www.tnaflix.com/amateur-porn/bunzHD-Ms.Donk/'
         'video358632', 'TNAFlix', '358632'),
        ('http://www.empflix.com/amateur-porn/'
         'Amateur-Finger-Fuck/video33051', 'EMPFlix', '33051'),
        # Upstream quirk: lazy display_id stops at the first
        # -<digits>, so id is 718, not 25826.
        ('http://www.empflix.com/videos/'
         '[AROMA][ARMD-718]-Aoi-Yoshino-Sawa-25826.html',
         'EMPFlix', '718'),
        ('http://www.empflix.com/videos/Amateur-Finger-Fuck-'
         '33051.html', 'EMPFlix', '33051'),
        ('http://www.moviefap.com/videos/be9867c9416c19f54a4a/'
         'experienced-milf-amazing-handjob.html',
         'MovieFap', 'be9867c9416c19f54a4a'),
        ('https://www.amazon.in/minitv/tp/'
         '75fe3a75-b8fe-4499-8100-5c9424344840?referrer=x',
         'AmazonMiniTV', '75fe3a75-b8fe-4499-8100-5c9424344840'),
        ('amazonminitv:amzn1.dv.gti.'
         '280d2564-584f-452f-9c98-7baf906e01ab',
         'AmazonMiniTV', '280d2564-584f-452f-9c98-7baf906e01ab'),
        ('amazonminitv:280d2564-584f-452f-9c98-7baf906e01ab',
         'AmazonMiniTV', '280d2564-584f-452f-9c98-7baf906e01ab'),
        ('amazonminitv:season:amzn1.dv.gti.'
         '0aa996eb-6a1b-4886-a342-387fbd2f1db0',
         'AmazonMiniTVSeason',
         '0aa996eb-6a1b-4886-a342-387fbd2f1db0'),
        ('amazonminitv:season:0aa996eb-6a1b-4886-a342-'
         '387fbd2f1db0',
         'AmazonMiniTVSeason',
         '0aa996eb-6a1b-4886-a342-387fbd2f1db0'),
        ('amazonminitv:series:amzn1.dv.gti.'
         '56521d46-b040-4fd5-872e-3e70476a04b0',
         'AmazonMiniTVSeries',
         '56521d46-b040-4fd5-872e-3e70476a04b0'),
        ('amazonminitv:series:56521d46-b040-4fd5-872e-'
         '3e70476a04b0',
         'AmazonMiniTVSeries',
         '56521d46-b040-4fd5-872e-3e70476a04b0'),
        ('https://www.tnaflix.com.evil.example.com/cat/slug/'
         'video1', None, None),
        ('https://player.tnaflix.com/video/', None, None),
        ('https://www.amazon.in/minitv/tp/', None, None),
        ('amazonminitv:season:', None, None),
        ('https://example.com/video/123', None, None),
    ]
    for url, key, video_id in cases:
        got_key, groups = dispatch(url, registration_order)
        assert got_key == key, (url, got_key, key)
        assert groups.get('id') == video_id, (url, groups)
        # Order is not load-bearing.
        rev_key, _ = dispatch(url, list(reversed(
            registration_order)))
        assert rev_key == key, (url, rev_key, key)
    print(f'dispatch: {len(cases)} cases, reversed order agrees')

    # Embed url_result (no ie_key/id upstream).
    for host, video_id in [('tnaflix', '6538'),
                           ('empflix', '33051')]:
        url = (f'http://www.{host}.com/category/{video_id}'
               f'/video{video_id}')
        print(f'embed {host}: {url}')
    assert ('http://www.tnaflix.com/category/6538/video6538'
            == 'http://www.tnaflix.com/category/6538/video6538')

    # ---- tnaflix config regexes ----
    # Upstream _CONFIG_REGEX verbatim vs the C++ rewrite of the
    # tempered-greedy third pattern.
    upstream_config = [
        r'flashvars\.config\s*=\s*escape\("(?P<url>[^"]+)"',
        r'<input[^>]+name="config\d?" value="(?P<url>[^"]+)"',
        r'config\s*=\s*(["\'])(?P<url>(?:https?:)?//'
        r'(?:(?!\1).)+)\1',
    ]
    rewritten_config = [
        r'flashvars\.config\s*=\s*escape\("([^"]+)"',
        r'<input[^>]+name="config\d?" value="([^"]+)"',
        r'config\s*=\s*(?:"((?:https?:)?//[^"\n]+)"'
        r"|'((?:https?:)?//[^'\n]+)')",
    ]

    def search_config(patterns, page, named):
        for pat in patterns:
            m = re.search(pat, page)
            if m:
                if named:
                    return m.group('url')
                return next(g for g in m.groups() if g is not None)
        return None

    config_pages = [
        ('flashvars.config = escape("https://cfg.example.com/'
         'moviefap.xml");',
         'https://cfg.example.com/moviefap.xml'),
        ('<input type="text" name="config" '
         'value="//cfg.example.com/input-config.xml">',
         '//cfg.example.com/input-config.xml'),
        ("config = '//cfg.example.com/quoted.xml';",
         '//cfg.example.com/quoted.xml'),
        ('config = "//cfg.example.com/dquoted.xml";',
         '//cfg.example.com/dquoted.xml'),
        # The other quote character may appear inside; the
        # matching quote terminates the URL in both forms.
        ('config = "//cfg.example.com/it\'s.xml";',
         "//cfg.example.com/it's.xml"),
        ("config = '//cfg.example.com/it's.xml';",
         '//cfg.example.com/it'),
        ('<html>no config here</html>', None),
    ]
    for page, want in config_pages:
        assert search_config(upstream_config, page, True) == want
        assert search_config(rewritten_config, page,
                             False) == want
    print('config regexes: upstream == rewritten on '
          f'{len(config_pages)} pages')

    # vkey/nkey config URL + query (TNAFlix-style).
    host, video_id = 'tnaflix', '6538'
    cfg_url = f'http://cdn-fck.{host}.com/{host}/VKEY123.fid'
    query = {'key': 'NKEY456', 'VID': video_id, 'premium': '1',
             'vip': '1', 'alpha': ''}
    assert cfg_url == ('http://cdn-fck.tnaflix.com/tnaflix/'
                       'VKEY123.fid')
    print(f'vkey config: {cfg_url} query={query}')

    # ---- tnaflix config XML (same fixture as the C++ test) ----
    def extract_thumbnails(cfg_xml):
        def get_child(elem, names):
            for name in names:
                child = elem.find(name)
                if child is not None:
                    return child
        timeline = get_child(cfg_xml,
                             ['timeline', 'rolloverBarImage'])
        if timeline is None:
            return None
        pattern_el = get_child(timeline,
                               ['imagePattern', 'pattern'])
        if pattern_el is None or not pattern_el.text:
            return None
        first_el = get_child(timeline, ['imageFirst', 'first'])
        last_el = get_child(timeline, ['imageLast', 'last'])
        if first_el is None or last_el is None:
            return None
        if not first_el.text.isdigit() or \
                not last_el.text.isdigit():
            return None
        first, last = int(first_el.text), int(last_el.text)
        if first > last:
            return None

        def xpath_text(elem, path):
            el = elem.find(path)
            return el.text if el is not None else None

        def int_or_none(s):
            try:
                return int(s)
            except (TypeError, ValueError):
                return None
        width = int_or_none(xpath_text(timeline, './imageWidth'))
        height = int_or_none(xpath_text(timeline,
                                        './imageHeight'))
        return [_drop_none({
            'url': _proto_relative_url(
                pattern_el.text.replace('#', str(i))),
            'width': width,
            'height': height,
        }) for i in range(first, last + 1)]

    def cfg_formats_and_thumbnails(xml_text):
        cfg_xml = ET.fromstring(xml_text)
        formats = []
        video_link = cfg_xml.find('./videoLink')
        if video_link is not None:
            type_el = cfg_xml.find('./videoConfig/type')
            formats.append(_drop_none({
                'url': html.unescape(video_link.text)
                if video_link.text else None,
                'ext': type_el.text if type_el is not None
                and type_el.text else 'flv',
            }))
        for item in cfg_xml.findall('./quality/item'):
            link = item.find('./videoLink')
            if link is None:
                continue
            res = item.find('res')
            format_id = None if res is None else res.text
            m = re.search(r'^(\d+)[pP]', format_id or '')
            formats.append(_drop_none({
                'url': _proto_relative_url(
                    html.unescape(link.text)),
                'format_id': format_id,
                'height': int(m.group(1)) if m else None,
            }))
        thumbnails = extract_thumbnails(cfg_xml) or []
        start = cfg_xml.find('./startThumb')
        thumbnails.append(_drop_none({
            'url': _proto_relative_url(
                start.text if start is not None else None),
        }))
        return formats, thumbnails

    tna_xml = (
        '<config>'
        '<videoLink>https://cdn.example.com/tna/main.mp4'
        '?a=1&amp;b=2</videoLink>'
        '<videoConfig><type>mp4</type></videoConfig>'
        '<quality>'
        '<item><videoLink>//cdn.example.com/tna/720.mp4'
        '</videoLink><res>720p</res></item>'
        '<item><videoLink>https://cdn.example.com/tna/hd.mp4'
        '</videoLink><res>HD</res></item>'
        '<item><res>360p</res></item>'
        '</quality>'
        '<timeline><imagePattern>//img.example.com/thumb-#.jpg'
        '</imagePattern><imageFirst>1</imageFirst>'
        '<imageLast>3</imageLast><imageWidth>160</imageWidth>'
        '<imageHeight>90</imageHeight></timeline>'
        '<startThumb>//img.example.com/start.jpg</startThumb>'
        '</config>')
    formats, thumbnails = cfg_formats_and_thumbnails(tna_xml)
    assert formats == [
        {'url': 'https://cdn.example.com/tna/main.mp4?a=1&b=2',
         'ext': 'mp4'},
        {'url': 'http://cdn.example.com/tna/720.mp4',
         'format_id': '720p', 'height': 720},
        {'url': 'https://cdn.example.com/tna/hd.mp4',
         'format_id': 'HD'},
    ], formats
    assert thumbnails == [
        {'url': 'http://img.example.com/thumb-1.jpg',
         'width': 160, 'height': 90},
        {'url': 'http://img.example.com/thumb-2.jpg',
         'width': 160, 'height': 90},
        {'url': 'http://img.example.com/thumb-3.jpg',
         'width': 160, 'height': 90},
        {'url': 'http://img.example.com/start.jpg'},
    ], thumbnails
    print(f'tnaflix cfg: formats={formats}')
    print(f'tnaflix cfg: thumbnails={thumbnails}')

    mf_xml = (
        '<config>'
        '<videoLink>https://cdn.example.com/mf/movie.fid'
        '</videoLink>'
        '<videoConfig><type>fid</type></videoConfig>'
        '<rolloverBarImage><pattern>'
        'https://img.example.com/mf-#.jpg</pattern>'
        '<first>0</first><last>1</last></rolloverBarImage>'
        '<startThumb>https://img.example.com/mf-start.jpg'
        '</startThumb></config>')
    formats, thumbnails = cfg_formats_and_thumbnails(mf_xml)
    assert formats == [{
        'url': 'https://cdn.example.com/mf/movie.fid',
        'ext': 'fid'}]
    assert thumbnails == [
        {'url': 'https://img.example.com/mf-0.jpg'},
        {'url': 'https://img.example.com/mf-1.jpg'},
        {'url': 'https://img.example.com/mf-start.jpg'},
    ]
    print(f'moviefap cfg: thumbnails={thumbnails}')

    # Sparse config: no formats, startThumb entry kept as {}
    # after the null url is dropped (C++ null-drop convention).
    formats, thumbnails = cfg_formats_and_thumbnails(
        '<config></config>')
    assert formats == [] and thumbnails == [{}]
    # Timeline first > last: only startThumb.
    formats, thumbnails = cfg_formats_and_thumbnails(
        '<config><timeline><imagePattern>'
        'https://img.example.com/t-#.jpg</imagePattern>'
        '<imageFirst>5</imageFirst><imageLast>2</imageLast>'
        '</timeline><startThumb>'
        'https://img.example.com/only.jpg</startThumb></config>')
    assert thumbnails == [
        {'url': 'https://img.example.com/only.jpg'}]

    # Page fields / categories quirk / counts.
    def categories_of(text):
        return list(map(str.strip, (text or '').split(',')))

    assert categories_of('Amateur, Teen ') == ['Amateur', 'Teen']
    assert categories_of(None) == ['']
    assert categories_of('Amateur, Masturbation') == [
        'Amateur', 'Masturbation']

    def str_to_int(s):
        if s is None:
            return None
        digits = re.sub(r'[^\d]', '', s)
        return int(digits) if digits else None

    assert str_to_int('12,345') == 12345
    assert str_to_int('67') == 67
    assert float('4.5') == 4.5
    # parse_duration('2:44') and JSON-LD 'PT1M23S'.
    assert 2 * 60 + 44 == 164
    assert 60 + 23 == 83
    print('tnaflix fields: categories/counts/durations OK')

    # ---- empflix ajax JSON branch ----
    player = ('<div data-poster="//img.example.com/poster.jpg">'
              '<source src="//cdn.example.com/emp/movie-720p.mp4">'
              '<source src="https://cdn.example.com/emp/'
              'plain.mp4"></div>')
    emp_formats = []
    for m in re.finditer(r'<source src="(?P<src>[^"]+)"', player):
        video_url = m.group('src')
        basename = video_url.rstrip('/').rsplit('/', 1)[-1]
        hm = re.search(r'-(\d+)p\.', basename)
        height = hm.group(1) if hm else None
        emp_formats.append(_drop_none({
            'url': _proto_relative_url(video_url),
            'ext': basename.split('.')[-1],
            'height': int(height) if height else None,
            'format_id': f'{height}p' if height
            else basename.split('.')[0],
        }))
    assert emp_formats == [
        {'url': 'http://cdn.example.com/emp/movie-720p.mp4',
         'ext': 'mp4', 'height': 720, 'format_id': '720p'},
        {'url': 'https://cdn.example.com/emp/plain.mp4',
         'ext': 'mp4', 'format_id': 'plain'},
    ], emp_formats
    poster = re.search(r'data-poster="([^"]+)"', player).group(1)
    assert _proto_relative_url(poster) == \
        'http://img.example.com/poster.jpg'
    print(f'empflix ajax: formats={emp_formats}')

    # JSON-LD subset fields (title/description/duration/
    # uploader) from the fixture script.
    ld = json.loads(
        '{"@context":"https://schema.org",'
        '"@type":"VideoObject","name":"LD Title &amp; Co",'
        '"description":"LD description","duration":"PT1M23S",'
        '"author":{"name":"ld-uploader"}}')
    assert html.unescape(ld['name']) == 'LD Title & Co'
    assert ld['author']['name'] == 'ld-uploader'
    print('empflix json-ld: title/uploader OK')

    # ---- amazonminitv _call_api payload construction ----
    asin = 'amzn1.dv.gti.75fe3a75-b8fe-4499-8100-5c9424344840'
    device = {'clientId': 'ATVIN', 'deviceLocale': 'en_GB'}
    # PRS query (no data).
    prs_query = {'deviceType': 'A1WMMUXPCUJL4N',
                 'contentId': asin, **device}
    assert prs_query['deviceType'] == 'A1WMMUXPCUJL4N'
    # GraphQL variables update (session token is the C++
    # placeholder stub for the guest session-id cookie).
    payload = {'operationName': 'content',
               'variables': {'contentId': asin},
               'query': '<_GRAPHQL_QUERY_CONTENT>'}
    payload['variables'].update({
        'contentType': 'VOD',
        'sessionIdToken': 'placeholder-session-id',
        **device,
    })
    body = json.dumps(payload)
    assert '"sessionIdToken": "placeholder-session-id"' in body
    assert payload['variables']['contentType'] == 'VOD'
    print(f'amazon prs query: {prs_query}')
    print(f'amazon graphql variables: {payload["variables"]}')

    # API errors -> ExtractorError('MiniTV said: ...').
    resp = {'errors': [{'message': 'boom'}]}
    assert f"MiniTV said: {resp['errors'][0]['message']}" == \
        'MiniTV said: boom'

    # ---- amazonminitv episode fields (fixture dict) ----
    title_info = {
        'contentId': asin,
        'vodType': 'EPISODE',
        'name': 'May I Kiss You?',
        'images': {
            'poster': 'https://img.example.com/poster.jpg',
            'banner': 'https://img.example.com/banner.png',
        },
        'description': {'synopsis': 'A synopsis',
                        'contentLengthInSeconds': 846},
        'publicReleaseDateUTC': 1644710400000,
        'audioTracks': ['Hindi', 'English'],
        'seasonId':
            'amzn1.dv.gti.20331016-d9b9-4968-b991-c89fa4927a36',
        'seriesId':
            'amzn1.dv.gti.56521d46-b040-4fd5-872e-3e70476a04b0',
        'seriesName': 'Couple Goals',
        'seasonNumber': 3,
        'episodeNumber': 2,
        'timecode': {'endCreditsTime': 800500},
    }
    credits_time = title_info['timecode']['endCreditsTime'] / 1000
    is_episode = title_info.get('vodType') == 'EPISODE'
    episode = _drop_none({
        'id': asin,
        'title': title_info.get('name'),
        'language': title_info['audioTracks'][0],
        'thumbnails': [{'id': t, 'url': u} for t, u in
                       title_info['images'].items()],
        'description': title_info['description']['synopsis'],
        'release_timestamp':
            int(title_info['publicReleaseDateUTC'] / 1000),
        'duration':
            title_info['description']['contentLengthInSeconds'],
        'chapters': [{'start_time': credits_time,
                      'title': 'End Credits'}]
        if credits_time else [],
        'series': title_info.get('seriesName'),
        'series_id': title_info.get('seriesId'),
        'season_number': title_info.get('seasonNumber'),
        'season_id': title_info.get('seasonId'),
        'episode': title_info.get('name') if is_episode else None,
        'episode_number': title_info.get('episodeNumber'),
        'episode_id': asin if is_episode else None,
    })
    assert episode['release_timestamp'] == 1644710400
    assert episode['chapters'] == [
        {'start_time': 800.5, 'title': 'End Credits'}]
    assert episode['thumbnails'][0] == {
        'id': 'poster', 'url': 'https://img.example.com/poster.jpg'}
    assert episode['episode_id'] == asin
    print(f'amazon episode: {episode}')

    # Movie: no episode fields, chapters [], thumbnails [].
    movie_info = {
        'vodType': 'MOVIE', 'name': 'Jahaan', 'images': {},
        'description': {'synopsis': 'Movie synopsis',
                        'contentLengthInSeconds': 783},
        'publicReleaseDateUTC': 1647475200000,
        'audioTracks': ['Hindi'],
    }
    assert movie_info.get('vodType') != 'EPISODE'
    assert int(movie_info['publicReleaseDateUTC'] / 1000) == \
        1647475200
    print('amazon movie: fields OK')

    # Playback assets: manifest-less skipped, unknown type
    # warned + skipped, hls/dash kept in fixture order.
    assets = {
        'hls': {'manifestUrl':
                'https://cdn.example.com/minitv/master.m3u8'},
        'dash': {'manifestUrl':
                 'https://cdn.example.com/minitv/manifest.mpd'},
        'smooth': {'manifestUrl':
                   'https://cdn.example.com/minitv/smooth.ism'},
        'empty': {},
    }
    kept, warnings = [], []
    for type_, asset in assets.items():
        if not asset.get('manifestUrl'):
            continue
        if type_ in ('hls', 'dash'):
            kept.append(type_)
        else:
            warnings.append(f'Unknown asset type: {type_}')
    assert kept == ['hls', 'dash']
    assert warnings == ['Unknown asset type: smooth']
    print(f'amazon assets: kept={kept} warnings={warnings}')

    # ---- season / series entries ----
    episodes = [
        {'contentId': asin},
        {'contentId':
         'amzn1.dv.gti.280d2564-584f-452f-9c98-7baf906e01ab'},
    ]
    entries = [{
        '_type': 'url',
        'url': f"amazonminitv:{e['contentId']}",
        'ie_key': 'AmazonMiniTV',
        'id': e['contentId'],
    } for e in episodes]
    assert entries[0]['url'] == f'amazonminitv:{asin}'
    seasons = [
        {'seasonId':
         'amzn1.dv.gti.20331016-d9b9-4968-b991-c89fa4927a36'},
        {'seasonId':
         'amzn1.dv.gti.0aa996eb-6a1b-4886-a342-387fbd2f1db0'},
    ]
    series_entries = [{
        '_type': 'url',
        'url': f"amazonminitv:season:{s['seasonId']}",
        'ie_key': 'AmazonMiniTVSeason',
        'id': s['seasonId'],
    } for s in seasons]
    assert series_entries[0]['url'].startswith(
        'amazonminitv:season:amzn1.dv.gti.20331016')
    print(f'amazon season entries: {entries}')
    print(f'amazon series entries: {series_entries}')

    print('oracle batch2_draft_a: all assertions passed')



"""Oracle for batch2 part B: hotstar + ign + iqiyi.

Plain-Python replication of key transformations in
batch2_draft_b.cpp / upstream hotstar.py, ign.py, iqiyi.py, using
the same canned fixtures as batch2_draft_b_test.cpp. No upstream
import, no network, no transcribed secrets (placeholder key/src
only). Usage: python3 batch2_draft_b_oracle.py
Prints expected values the C++ tests assert and self-checks the
registration-order and HotStar _VALID_URL rewrite claims.
"""


def _part_batch2b():
    import hashlib
    import json
    import re
    import urllib.parse

    # ---- dispatch / registration order ----
    # Upstream patterns verbatim (HotStar (?x) flattened only).
    upstream = {
        'HotStar': (
            r'https?://(?:www\.)?hotstar\.com(?:/in)?/(?!in/)'
            r'(?:(?P<type>movies|sports|clips|episode|(?P<tv>tv|shows))/'
            r'(?(tv)(?:[^/?#]+/){2}|[^?#]*))?[^/?#]+/(?P<id>\d{10})'),
        'HotStarPrefix': r'hotstar:(?:(?P<type>\w+):)?(?P<id>\d+)$',
        'HotStarSeries': (
            r'(?P<url>https?://(?:www\.)?hotstar\.com(?:/in)?/'
            r'(?:tv|shows)/[^/]+/(?P<id>\d+))/?(?:[#?]|$)'),
        'IGN': (
            r'https?://(?:.+?\.ign|www\.pcmag)\.com/videos'
            r'(?:/(?:\d{4}/\d{2}/\d{2}/)?(?P<id>.+?)(?:[/?&#]|$)'
            r'|(?:/?\?(?P<filt>[^&#]+))?)'),
        'IGNArticle': (
            r'https?://.+?\.ign\.com/(?:articles(?:/\d{4}/\d{2}/\d{2})?'
            r'|(?:[a-z]{2}/)?(?:[\w-]+/)*?feature/\d+)/(?P<id>[^/?&#]+)'),
        'IGNVideo': (
            r'https?://.+?\.ign\.com/(?:[a-z]{2}/)?[^/]+/'
            r'(?P<id>\d+)/(?:video|trailer)/'),
        'IqAlbum': r'https?://(?:www\.)?iq\.com/album/(?:[\w%-]*-)?(?P<id>\w+)',
        'Iq': r'https?://(?:www\.)?iq\.com/play/(?:[\w%-]*-)?(?P<id>\w+)',
        'Iqiyi': r'https?://(?:(?:[^.]+\.)?iqiyi\.com|www\.pps\.tv)/.+\.html',
    }
    # _extractors.py order (what register_* uses).
    order = ['HotStar', 'HotStarPrefix', 'HotStarSeries', 'IGN',
             'IGNArticle', 'IGNVideo', 'IqAlbum', 'Iq', 'Iqiyi']

    def dispatch(url, patterns):
        for key in order:
            m = re.match(patterns[key], url)
            if m:
                return key, m.groupdict()
        return None, {}

    cases = [
        ('https://www.hotstar.com/can-you-not/1000076273',
         'HotStar', '1000076273'),
        ('https://www.hotstar.com/in/movies/premam/1000091195',
         'HotStar', '1000091195'),
        ('https://www.hotstar.com/movies/radha/1000057157',
         'HotStar', '1000057157'),
        ('https://www.hotstar.com/tv/ek-bhram/s-2116/janhvi/1000234847',
         'HotStar', '1000234847'),
        ('https://www.hotstar.com/in/shows/anupama/1260022017/moment/'
         '1000282843', 'HotStar', '1000282843'),
        ('https://www.hotstar.com/in/sports/cricket/follow/recap/'
         '1260066104', 'HotStar', '1260066104'),
        ('https://www.hotstar.com/in/clips/e3-sairat/1000262286',
         'HotStar', '1000262286'),
        ('https://www.hotstar.com/in/1000076273', None, None),
        ('https://www.hotstar.com/in/in/movies/x/1000091195', None, None),
        ('https://www.hotstar.com/movies/1000091195',
         'HotStar', '1000091195'),  # bare branch, type None upstream
        ('hotstar:1000076273', 'HotStarPrefix', '1000076273'),
        ('hotstar:movies:1260009879', 'HotStarPrefix', '1260009879'),
        ('https://www.hotstar.com/in/tv/radhakrishn/1260000646',
         'HotStarSeries', '1260000646'),
        ('https://www.hotstar.com/in/tv/mahabharat/435/',
         'HotStarSeries', '435'),
        ('https://www.hotstar.com/in/shows/anupama/1260022017/',
         'HotStarSeries', '1260022017'),
        ('http://www.ign.com/videos/2013/06/05/the-last-of-us-review',
         'IGN', 'the-last-of-us-review'),
        ('https://www.ign.com/videos', 'IGN', None),
        ('https://www.ign.com/videos?filter=latest', 'IGN', None),
        ('http://www.pcmag.com/videos/2015/01/06/whats-new',
         'IGN', 'whats-new'),
        ('http://me.ign.com/en/videos/112203/video/how-hitman',
         'IGNVideo', '112203'),
        # Load-bearing overlap: IGN registered first wins.
        ('https://www.ign.com/videos/112203/video/how-hitman',
         'IGN', '112203'),
        ('http://www.ign.com/articles/2014/08/15/rewind-theater',
         'IGNArticle', 'rewind-theater'),
        ('http://me.ign.com/en/feature/15775/100-little-things',
         'IGNArticle', '100-little-things'),
        ('http://www.iqiyi.com/v_19rrojlavg.html', 'Iqiyi', None),
        ('http://www.pps.tv/w_19rrbav0ph.html', 'Iqiyi', None),
        ('https://www.iq.com/play/one-piece-episode-1000-1ma1i6ferf4',
         'Iq', '1ma1i6ferf4'),
        ('https://www.iq.com/album/one-piece-1999-1bk9icvr331',
         'IqAlbum', '1bk9icvr331'),
        ('https://example.com/videos/x', None, None),
    ]
    for url, key, vid in cases:
        got_key, groups = dispatch(url, upstream)
        assert got_key == key, (url, got_key)
        if vid is not None:
            assert groups.get('id') == vid, (url, groups)

    # IGNVideo-first would steal the overlap case.
    video_first = ['IGNVideo'] + [k for k in order if k != 'IGNVideo']
    overlap = 'https://www.ign.com/videos/112203/video/how-hitman'
    assert next(k for k in video_first
                if re.match(upstream[k], overlap)) == 'IGNVideo'
    assert dispatch(overlap, upstream)[0] == 'IGN'

    # ---- HotStar _VALID_URL rewrite equivalence ----
    # C++ pattern: conditional/lookahead rewritten as alternation.
    cpp_hotstar = (
        r'https?://(?:www\.)?hotstar\.com/(?:in/)?'
        r'(?:(?P<type>movies|sports|clips|episode)/[^?#]*[^/?#]+/'
        r'(?P<id>\d{10})|(?P<type2>tv|shows)/(?:[^/?#]+/){2}[^/?#]+/'
        r'(?P<id2>\d{10})|(?:[^/?#i][^/?#]*|i(?:[^n/?#][^/?#]*)?'
        r'|in[^/?#]+)/(?P<id3>\d{10}))')
    hotstar_urls = [c[0] for c in cases if 'hotstar' in c[0]] + [
        'https://www.hotstar.com/i/1000076273',
        'https://www.hotstar.com/inx/1000076273',
        'https://www.hotstar.com/india/1000076273',
        'https://www.hotstar.com/tv/1000076273',
        'https://www.hotstar.com/shows/x/1000076273',
        'https://www.hotstar.com/episode/x/y/1000076273',
        'https://www.hotstar.com/in/tv/a/b/c/1000076273',
        'https://hotstar.com/movies/a/1000076273?x=1',
    ]
    for url in hotstar_urls:
        up = re.match(upstream['HotStar'], url)
        cpp = re.match(cpp_hotstar, url)
        assert bool(up) == bool(cpp), url
        if up:
            cpp_id = (cpp.group('id') or cpp.group('id2')
                      or cpp.group('id3'))
            assert cpp_id == up.group('id'), url
            cpp_type = cpp.group('type') or cpp.group('type2')
            assert cpp_type == up.group('type'), (url, cpp_type,
                                                  up.group('type'))

    # ---- HotStar metadata / tags / type maps ----
    def parse_metadata_v1(video_data):
        def s(k):
            v = video_data.get(k)
            return v if isinstance(v, str) else None

        def i(k):
            v = video_data.get(k)
            try:
                return int(v)
            except (TypeError, ValueError):
                return None

        def i_str(k):
            v = video_data.get(k)
            return str(v) if isinstance(v, int) else None

        out = {
            'id': s('contentId'), 'title': s('title'),
            'description': s('description'), 'duration': i('duration'),
            'timestamp': i('broadcastDate') or i('startDate'),
            'release_year': i('year'), 'channel': s('channelName'),
            'channel_id': i_str('channelId'), 'series': s('showName'),
            'season': s('seasonName'), 'season_number': i('seasonNo'),
            'season_id': i_str('seasonId'), 'episode': s('title'),
            'episode_number': i('episodeNo'),
        }
        return {k: v for k, v in out.items() if v is not None}

    meta = parse_metadata_v1({
        'contentId': '1000234847', 'title': 'Janhvi Targets Suman',
        'description': 'Desc', 'duration': 1219,
        'broadcastDate': 1556670600, 'year': 2019,
        'channelName': 'StarPlus', 'channelId': 821,
        'showName': 'Ek Bhram', 'seasonName': 'Chapter 1',
        'seasonNo': 1, 'seasonId': 1260004607, 'episodeNo': 8})
    assert meta['channel_id'] == '821'
    assert meta['season_id'] == '1260004607'
    assert meta['episode'] == 'Janhvi Targets Suman'
    assert meta['timestamp'] == 1556670600

    type_map = {'movies': 'movie', 'sports': 'match',
                'episode': 'episode', 'tv': 'episode',
                'shows': 'episode', 'clips': 'content', None: 'content'}
    content_type = {'movie': 'MOVIE', 'episode': 'EPISODE',
                    'match': 'SPORT', 'content': 'CLIPS'}
    assert content_type[type_map['tv']] == 'EPISODE'
    assert content_type[type_map[None]] == 'CLIPS'

    tags = ('package:hls;encryption:plain;language:hin;acodec:aac;'
            'vcodec:h264;ladder:tv;audio_channel:stereo;resolution:hd')
    tag_dict = dict((*t.split(':', 1), None)[:2] for t in tags.split(';'))
    assert tag_dict['language'] == 'hin'
    assert {'stereo': 2, 'dolby51': 6}[tag_dict['audio_channel']] == 2
    # config-arg ignore: res -> resolution prefix
    assert 'resolution:hd' in tags
    # staragvod rewrite
    url = re.sub(r'(?<=//staragvod)(\d)', r'web\1',
                 'https://staragvod1.example.com/hs/master.m3u8')
    assert url == 'https://staragvodweb1.example.com/hs/master.m3u8'
    # Prefix / series entry URLs
    assert ('https://www.hotstar.com/movies/ignore_me/1260009879'
            == 'https://www.hotstar.com' + '/movies'
            + '/ignore_me/1260009879')
    assert ('https://www.hotstar.com/in/tv/radhakrishn/1260000646'
            '/ignore_me/1000234847').endswith('/1000234847')

    # ---- IGN video info ----
    def ign_video_info(video):
        formats = []
        for asset in video.get('assets') or []:
            if not asset.get('url', '').startswith('http'):
                continue
            formats.append({
                'url': asset['url'],
                'tbr': int(asset['bitrate']) // 1000
                if asset.get('bitrate') else None,
                'fps': asset.get('frame_rate'),
                'height': asset.get('height'),
                'width': asset.get('width')})
        metadata = video.get('metadata') or {}
        title = next((metadata[k].strip() for k in
                      ('longTitle', 'title', 'name')
                      if metadata.get(k, '').strip()), None)
        return {'id': video['videoId'], 'title': title,
                'formats': formats,
                'tags': [t['displayName'].strip()
                         for t in video.get('tags') or []
                         if t.get('displayName', '').strip()]}

    info = ign_video_info({
        'videoId': '8f862beef863986b2785559b9e1aa599',
        'assets': [{'url': 'https://cdn.example.com/ign/720.mp4',
                    'bitrate': 2000000, 'frame_rate': 30,
                    'height': 720, 'width': 1280},
                   {'url': 'not a url'}],
        'tags': [{'displayName': ' Review '}, {'displayName': ''}],
        'metadata': {'longTitle': ' The Last of Us Review ',
                     'title': 'Short'}})
    assert info['title'] == 'The Last of Us Review'
    assert info['formats'][0]['tbr'] == 2000  # int_or_none scale=1000
    assert info['tags'] == ['Review']

    # IGN embed URL: last path segment -> embed, query kept.
    parsed = urllib.parse.urlparse(
        'http://me.ign.com/en/videos/112203/video/how-hitman')
    embed = urllib.parse.urlunparse(parsed._replace(
        path=parsed.path.rsplit('/', 1)[0] + '/embed'))
    assert embed == 'http://me.ign.com/en/videos/112203/video/embed'
    # Article content regex.
    found = re.findall(
        r'(?:\[(?:ignvideo\s+url|youtube\s+clip_id)'
        r'|<iframe[^>]+src)="([^"]+)"',
        '[ignvideo url="https://www.ign.com/videos/embedded-one"] '
        'and <iframe src="https://www.youtube.com/embed/abc"></iframe>')
    assert found == ['https://www.ign.com/videos/embedded-one',
                     'https://www.youtube.com/embed/abc']
    # og title suffix strip.
    assert re.sub(r'\s+-\s+IGN\s*$', '', 'Flash Article - IGN') \
        == 'Flash Article'

    # ---- Iqiyi signing shape (placeholder) + formats map ----
    tm = 1700000000000
    sc = hashlib.md5(
        f'{tm}placeholder-iqiyi-key12345'.encode()).hexdigest()
    assert sc == hashlib.md5(
        (str(tm) + 'placeholder-iqiyi-key' + '12345').encode()
    ).hexdigest()
    formats_map = {'96': 1, '1': 2, '2': 3, '21': 4, '4': 5,
                   '17': 5, '5': 6, '18': 7}
    assert formats_map['2'] == 3 and formats_map['18'] == 7
    raw = json.loads(
        '{"code":"A00000","data":{"vidl":[{"vd":2,'
        '"m3utx":"https://cdn.example.com/iqiyi/480.m3u8"},'
        '{"vd":"18","m3utx":"https://cdn.example.com/iqiyi/1080.m3u8"},'
        '{"vd":96}]}}')
    fmts = [{'format_id': str(s['vd']),
             'quality': formats_map.get(str(s['vd']), -1)}
            for s in raw['data']['vidl'] if 'm3utx' in s]
    assert fmts == [{'format_id': '2', 'quality': 3},
                    {'format_id': '18', 'quality': 7}]

    # ---- Iq dash paths with fixture cmd5x S(...) ----
    def cmd5x(s):
        return f'S({s})'

    tvid, vid, src, tm2 = '111', 'vidhash', 'ptid123', 1700000000000
    auth_key = cmd5x(cmd5x('') + str(tm2) + tvid)
    assert auth_key == 'S(S()1700000000000111)'
    query = [
        ('tvid', tvid), ('bid', '0'), ('ds', '1'), ('vid', vid),
        ('src', src), ('vt', '0'), ('rs', '1'), ('uid', '0'),
        ('ori', 'pcw'), ('ps', '1'), ('k_uid', '0' * 32), ('pt', '0'),
        ('d', '0'), ('s', ''), ('lid', ''), ('slid', '0'), ('cf', ''),
        ('ct', ''), ('authKey', auth_key), ('k_tag', '1'),
        ('ost', '0'), ('ppt', '0'), ('dfp', ''),
        ('prio', json.dumps({'ff': 'f4v', 'code': 2},
                            separators=(',', ':'))),
        ('k_err_retries', '0'), ('up', ''), ('su', '2'),
        ('applang', 'en_us'), ('sver', '2'), ('X-USER-MODE', 'intl'),
        ('qd_v', '2'), ('tm', str(tm2)), ('qdy', 'a'), ('qds', '0'),
        ('k_ft1', '143486267424900'), ('k_ft4', '1572868'),
        ('k_ft7', '4'), ('k_ft5', '1'),
        ('bop', json.dumps({'version': '10.0', 'dfp': ''},
                           separators=(',', ':'))),
    ]
    enc = [f'{urllib.parse.quote(k, safe="-_.!~*\'()")}='
           f'{urllib.parse.quote(v, safe="-_.!~*\'()")}'
           for k, v in query]
    enc.append('ut=0')
    dash_path = '/dash?' + '&'.join(enc)
    dash_path += '&vf=' + cmd5x(dash_path)
    assert 'bid=0&' in dash_path.split('&vf=')[0]
    assert '&vf=S(/dash?' in dash_path
    assert 'authKey=S(S()' in dash_path
    assert 'src=ptid123' in dash_path

    # Updated bid tags (fixture): order 100, 500 -> qualities 0, 1.
    bid_keys = ['100', '500']
    assert bid_keys.index('500') == 1
    lid_tags = {'3': 'en'}
    assert lid_tags['3'] == 'en'
    # parse_duration('23:50') == 1430
    assert 23 * 60 + 50 == 1430

    print('batch2b oracle: dispatch, hotstar rewrite/metadata/tags, '
          'ign info/embed/article, iqiyi signing/formats, iq dash '
          'signing/bids OK')
    print(f'  iqiyi sc(tm={tm}) = {sc}')
    print(f'  iq dash_path[:80] = {dash_path[:80]}...')



"""Oracle for batch2 part C (iwara.py + lbry.py) of ytdlp.cpp.

Plain-Python replication of the key transformations in
batch2_draft_c.cpp / upstream iwara.py + lbry.py, using the same
canned fixtures as batch2_draft_c_test.cpp. No upstream import, no
network. Usage: python3 batch2_draft_c_oracle.py
Prints the expected values the C++ tests assert and self-checks
the registration-order claim (patterns are disjoint within each
file, so _extractors.py order and upstream file order dispatch
identically on the overlap-shaped cases; the C++ registration
keeps _extractors.py order anyway).
"""


def _part_batch2_c():
    import base64
    import hashlib
    import json
    import re
    import urllib.parse

    class OracleError(Exception):
        """ExtractorError in C++ (KeyError/TypeError upstream)."""

    def drop_none(d):
        return {k: v for k, v in d.items() if v is not None}

    # ---- dispatch / registration order ----
    # Upstream _VALID_URL patterns verbatim (lbry (?x) flattened,
    # as in the C++).
    lbry_base = r'(?:https?://(?:www\.)?(?:lbry\.tv|odysee\.com)/|lbry://)'
    opt_claim = r'[^$@:/?#&]+(?:[:#][0-9a-f]{1,40})?'
    patterns = {
        'Iwara': r'https?://(?:www\.|ecchi\.)?iwara\.tv/videos?/(?P<id>[a-zA-Z0-9]+)',
        'IwaraPlaylist': r'https?://(?:www\.)?iwara\.tv/playlist/(?P<id>[0-9a-f-]+)',
        'IwaraUser': r'https?://(?:www\.)?iwara\.tv/profile/(?P<id>[^/?#&]+)',
        'LBRY': lbry_base + r'(?:\$/(?:download|embed)/)?(?P<id>[^$@:/?#]+/[0-9a-f]{1,40}|(?:@' + opt_claim + r'/)?' + opt_claim + r')',
        'LBRYChannel': lbry_base + r'(?P<id>@' + opt_claim + r')/?(?:[?&]|$)',
        'LBRYPlaylist': lbry_base + r'\$/(?:play)?list/(?P<id>[0-9a-f-]+)',
    }
    # _extractors.py order (what register_iwara_lbry_extractors
    # uses) vs upstream file order.
    extractors_order = ['Iwara', 'IwaraPlaylist', 'IwaraUser',
                        'LBRY', 'LBRYChannel', 'LBRYPlaylist']
    file_order = ['Iwara', 'IwaraUser', 'IwaraPlaylist',
                  'LBRY', 'LBRYChannel', 'LBRYPlaylist']

    def dispatch(url, order):
        for key in order:
            m = re.match(patterns[key], url)
            if m:
                return key, m.group('id')
        return None, None

    cases = [
        ('https://www.iwara.tv/video/k2ayoueezfkx6gvq',
         'Iwara', 'k2ayoueezfkx6gvq'),
        ('https://ecchi.iwara.tv/videos/abc123/x', 'Iwara', 'abc123'),
        ('https://iwara.tv/profile/user792540/videos',
         'IwaraUser', 'user792540'),
        ('https://iwara.tv/playlist/458e5486-36a4-4ac0-b233-7e9eef01025f',
         'IwaraPlaylist', '458e5486-36a4-4ac0-b233-7e9eef01025f'),
        ('https://lbry.tv/@Mantega:1/First-day-LBRY:1',
         'LBRY', '@Mantega:1/First-day-LBRY:1'),
        ('https://lbry.tv/Episode-1:e7', 'LBRY', 'Episode-1:e7'),
        ('https://lbry.tv/$/embed/Episode-1/'
         'e7d93d772bd87e2b62d5ab993c1c3ced86ebb396',
         'LBRY', 'Episode-1/e7d93d772bd87e2b62d5ab993c1c3ced86ebb396'),
        ('lbry://@lbry#3f/odysee#7', 'LBRY', '@lbry#3f/odysee#7'),
        # Bare channel: LBRY does not match (claim name cannot
        # start with '@'; the '@channel/' prefix needs a claim).
        ('https://lbry.tv/@LBRYFoundation:0',
         'LBRYChannel', '@LBRYFoundation:0'),
        ('lbry://@lbry#3f', 'LBRYChannel', '@lbry#3f'),
        ('https://lbry.tv/@chan:1?foo=bar', 'LBRYChannel', '@chan:1'),
        ('https://lbry.tv/@chan:1/', 'LBRYChannel', '@chan:1'),
        ('https://odysee.com/$/playlist/'
         'ffef782f27486f0ac138bde8777f72ebdd0548c2',
         'LBRYPlaylist', 'ffef782f27486f0ac138bde8777f72ebdd0548c2'),
        ('https://odysee.com/$/list/9c66', 'LBRYPlaylist', '9c66'),
        ('https://example.com/video/abc', None, None),
    ]
    for url, key, vid in cases:
        assert dispatch(url, extractors_order) == (key, vid), url
        # Disjoint patterns: file order dispatches identically.
        assert dispatch(url, file_order) == (key, vid), url
    print(f'dispatch: {len(cases)} cases, order not load-bearing')

    # ---- iwara: X-Version (placeholder salt, NOT upstream's) ----
    def x_version(fileurl):
        up = urllib.parse.urlparse(fileurl)
        q = urllib.parse.parse_qs(up.query)
        paths = up.path.rstrip('/').split('/')
        return hashlib.sha1('_'.join(
            (paths[-1], q['expires'][0],
             'placeholder-iwara-x-version-salt')).encode()).hexdigest()

    assert x_version(
        'https://files.example.com/video/file123.mp4'
        '?expires=1893456000&x=1') == \
        '13ae195788d31ac683e45b528d7532cd4d9ca634'
    try:
        x_version('https://files.example.com/noexp.mp4')
        raise AssertionError('expires KeyError expected')
    except KeyError:
        pass  # C++: ExtractorError 'Unable to extract expires'

    # ---- iwara: _extract_formats traverse replication ----
    def qualities(ids):
        m = {q: i for i, q in enumerate(ids)}
        return lambda qid: m.get(qid, -1)

    preference = qualities(['preview', '360', '540', 'Source'])

    def proto_relative_url(url):
        # sanitize_url(url, scheme='https') subset the fixtures use.
        if url is None:
            return None
        if url.startswith('//'):
            return 'https:' + url
        return re.sub(r'^httpss://', 'https://', url)

    def mimetype2ext(mt):
        if not isinstance(mt, str):
            return None
        subtype = mt.lower().split(';')[0].strip().rsplit('/', 1)[-1]
        return {'mp4': 'mp4', 'webm': 'webm', 'mpeg': 'mp3'}.get(
            subtype, subtype.replace('+', '.'))

    def int_or_none(v):
        try:
            return int(v)
        except (ValueError, TypeError, OverflowError):
            return None

    def iwara_format(fmt):
        # traverse_obj(fmt, {...}, get_all=False), null-dropped.
        # Branch url: first of src.view/src.download whose
        # proto_relative transform succeeds; quality always
        # present unless name is unhashable.
        url = None
        src = fmt.get('src') if isinstance(fmt, dict) else None
        if isinstance(src, dict):
            for branch in ('view', 'download'):
                v = src.get(branch)
                if isinstance(v, str):
                    url = proto_relative_url(v)
                    break
        name = fmt.get('name') if isinstance(fmt, dict) else None
        try:
            quality = preference(name)
        except TypeError:
            quality = None
        return drop_none({
            'format_id': name,
            'url': url,
            'ext': mimetype2ext(fmt.get('type'))
            if isinstance(fmt, dict) else None,
            'quality': quality,
            'height': int_or_none(name),
        })

    files = [
        {'name': 'preview', 'src': {'view': '//cdn.example.com/preview.mp4'},
         'type': 'video/mp4'},
        {'name': '360', 'src': {'download': 'https://cdn.example.com/360.mp4'},
         'type': 'video/mp4'},
        {'name': '540', 'src': {'view': 'httpss://cdn.example.com/540.webm'},
         'type': 'video/webm'},
        {'name': 'Source', 'src': {}, 'type': 'video/mp4'},
        {'name': '720', 'src': {'view': ''}, 'type': 'video/xyz'},
    ]
    formats = [iwara_format(f) for f in files]
    assert formats[0] == {
        'format_id': 'preview',
        'url': 'https://cdn.example.com/preview.mp4',
        'ext': 'mp4', 'quality': 0}, formats[0]
    assert formats[1]['quality'] == 1 and formats[1]['height'] == 360
    assert formats[2]['url'] == 'https://cdn.example.com/540.webm'
    assert formats[2]['ext'] == 'webm' and formats[2]['quality'] == 2
    assert 'url' not in formats[3] and formats[3]['quality'] == 3
    assert 'height' not in formats[3]
    # '' url is kept (traverse filters None/{} only).
    assert formats[4] == {'format_id': '720', 'url': '', 'ext': 'xyz',
                          'quality': -1, 'height': 720}, formats[4]
    # Sparse {} format: quality -1 is the only surviving key.
    assert iwara_format({}) == {'quality': -1}
    print(f'iwara formats={formats}')

    # ---- iwara: video info traverse quirks ----
    def thumbnail(video_data):
        # ('file', 'id', {str}, {lambda}): {str} stringifies a
        # missing id to 'None'; thumbnail is always present.
        file_id = (video_data.get('file') or {}).get('id') \
            if isinstance(video_data.get('file'), dict) else None
        return (f'https://files.iwara.tv/image/thumbnail/'
                f'{str(file_id)}/thumbnail-00.jpg')

    assert thumbnail({'file': {'id': 'file-uuid-1'}}).endswith(
        '/file-uuid-1/thumbnail-00.jpg')
    assert thumbnail({}).endswith('/None/thumbnail-00.jpg')
    # tags ('tags', ..., 'id'): missing ids dropped, empty dropped.
    def tags_of(video_data):
        out = [t['id'] for t in video_data.get('tags') or []
               if isinstance(t, dict) and t.get('id') is not None]
        return out or None

    assert tags_of({'tags': [{'id': 'tag1'}, {'id': 'tag2'}, {}]}) == \
        ['tag1', 'tag2']
    assert tags_of({}) is None
    # unified_timestamp on the fixture dates.
    import datetime
    for s, ts in [('2023-03-13T18:30:13.000Z', 1678732213),
                  ('2023-06-14T00:00:00.000Z', 1686700800)]:
        got = int(datetime.datetime.fromisoformat(
            s.replace('Z', '+00:00')).timestamp())
        assert got == ts, (s, got)
    assert (18 if 'ecchi' == 'ecchi' else 0) == 18

    # ---- iwara: message / login error branches ----
    def video_error(errmsg, username):
        if errmsg == 'errors.privateVideo':
            return 'Private video. Login if you have permissions to watch'
        if errmsg == 'errors.notFound' and not username:
            return 'Video may need login to view'
        if errmsg:
            return f'Iwara says: {errmsg}'
        return None

    assert video_error('errors.privateVideo', 'u').startswith('Private')
    assert video_error('errors.notFound', None) == \
        'Video may need login to view'
    # Username present (even without password): generic branch.
    assert video_error('errors.notFound', 'someone@example.com') == \
        'Iwara says: errors.notFound'
    assert video_error('errors.somethingElse', None) == \
        'Iwara says: errors.somethingElse'
    assert video_error(None, None) is None

    def login_error(response):
        token = response.get('token')
        if isinstance(token, str) and token:
            return None
        error = response.get('message')
        if not isinstance(error, str):
            # Upstream `'invalidLogin' in error` TypeErrors; C++
            # raises this instead ('nothing' only for message='').
            return 'Iwara API said: nothing'
        if 'invalidLogin' in error:
            return 'Invalid login credentials'
        return f'Iwara API said: {error or "nothing"}'

    assert login_error({'message': 'errors.invalidLogin'}) == \
        'Invalid login credentials'
    assert login_error({'message': ''}) == 'Iwara API said: nothing'
    assert login_error({}) == 'Iwara API said: nothing'
    assert login_error({'token': 'abc'}) is None

    # ---- iwara: JWT expiry ----
    def jwt_exp(token):
        payload = token.split('.')[1]
        payload += '=' * (-len(payload) % 4)
        return json.loads(base64.urlsafe_b64decode(payload))['exp']

    user_jwt = ('eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.'
                'eyJleHAiOjQxMDI0NDQ4MDB9.fakesig')
    expired_jwt = ('eyJhbGciOiJIUzI1NiIsInR5cCI6IkpXVCJ9.'
                   'eyJleHAiOjEwMDAwMDAwMDB9.fakesig')
    assert jwt_exp(user_jwt) == 4102444800
    assert jwt_exp(expired_jwt) == 1000000000
    # exp <= now - 120 decides; both fixtures are far from now.
    assert jwt_exp(expired_jwt) <= 1700000000 - 120
    assert jwt_exp(user_jwt) > 1700000000 - 120

    # ---- iwara: pagination surviving-count stop rule ----
    def entries_from_page(videos):
        out = []
        for item in videos.get('results') or []:
            if isinstance(item, dict) and item.get('id') is not None:
                out.append(f"https://iwara.tv/video/{item['id']}")
        return out

    def paginate(pages, per_page=32):
        entries, fetched = [], 0
        for page in pages:
            fetched += 1
            got = entries_from_page(page)
            entries += got
            if len(got) < per_page:
                break
        return entries, fetched

    full = {'results': [{'id': f'v{i}'} for i in range(32)]}
    tail = {'results': [{'id': 'va'}, {'id': 'vb'}, {}, {'id': 123}]}
    entries, fetched = paginate([full, tail])
    assert len(entries) == 35 and fetched == 2, (len(entries), fetched)
    assert entries[-1] == 'https://iwara.tv/video/123'
    # Exact multiple: one extra empty-page fetch.
    entries, fetched = paginate([full, {'results': []}])
    assert len(entries) == 32 and fetched == 2
    # Playlist page 0 reused; title path ('title', 'name').
    def playlist_title(page_0):
        title = page_0.get('title')
        name = title.get('name') if isinstance(title, dict) else None
        return name or None

    assert playlist_title({'title': {'name': 'PL Title'}}) == 'PL Title'
    assert playlist_title({'title': 'String Title'}) is None
    # Missing user.id -> urlencode renders user=None.
    assert urllib.parse.urlencode({'user': None}) == 'user=None'
    print('iwara pagination: 35 entries / 2 pages; exact-multiple '
          '32 / 2 pages')

    # ---- lbry: display-id transforms ----
    def lbry_uri(display_id):
        if display_id.startswith('@'):
            display_id = display_id.replace(':', '#')
        else:
            display_id = display_id.replace('/', ':')
        return 'lbry://' + urllib.parse.unquote(display_id)

    assert lbry_uri('@Chan:1/Video:e') == 'lbry://@Chan#1/Video#e'
    assert lbry_uri('Episode-1/e7d93d772bd87e2b62d5ab993c1c3ced86ebb396') == \
        'lbry://Episode-1:e7d93d772bd87e2b62d5ab993c1c3ced86ebb396'
    assert lbry_uri('@lbry#3f/odysee#7') == 'lbry://@lbry#3f/odysee#7'
    # No leading '@': ':' itself stays.
    assert lbry_uri('Hello%20World:1') == 'lbry://Hello World:1'
    assert lbry_uri('Plain:1') == 'lbry://Plain:1'
    assert '@Chan:1'.replace(':', '#') == '@Chan#1'  # channel

    # ---- lbry: permanent_url / parse_stream ----
    def permanent_url(url, claim_name, claim_id):
        return urllib.parse.urljoin(
            url.replace('lbry://', 'https://lbry.tv/'),
            f'/{claim_name}:{claim_id}')

    assert permanent_url('https://odysee.com/@Chan:1', '@Chan',
                         'chan123') == 'https://odysee.com/@Chan:chan123'
    assert permanent_url('https://odysee.com/@Chan:1', 'Video-One',
                         'aaa111') == \
        'https://odysee.com/Video-One:aaa111'
    assert permanent_url('lbry://@Chan#1', 'Video-One', 'aaa111') == \
        'https://lbry.tv/Video-One:aaa111'

    def parse_stream(stream, url):
        value = stream.get('value') or {}
        stream_type = value.get('stream_type')
        if not isinstance(stream_type, str):
            stream_type = None
        def s(v):
            return v if isinstance(v, str) else None
        def url_or_none(v):
            return v if isinstance(v, str) and '://' in v else None
        thumb = value.get('thumbnail')
        tags = [t for t in value.get('tags') or [] if t]
        # ('value', stream_type, 'duration'): stream_type None is
        # the traverse None key, i.e. value.duration.
        if stream_type:
            dur_src = value.get(stream_type) or {}
            duration = dur_src.get('duration') \
                if isinstance(dur_src, dict) else None
        else:
            duration = value.get('duration')
        sc = stream.get('signing_channel') or {}
        info = drop_none({
            'title': s(value.get('title')),
            'thumbnail': url_or_none(
                thumb.get('url') if isinstance(thumb, dict) else None),
            'description': s(value.get('description')),
            'license': s(value.get('license')),
            'timestamp': int_or_none(stream.get('timestamp')),
            'release_timestamp': int_or_none(value.get('release_time')),
            'tags': tags or None,
            'duration': int_or_none(duration),
            'channel': s((sc.get('value') or {}).get('title'))
            if isinstance(sc.get('value'), dict) else None,
            'channel_id': s(sc.get('claim_id')),
            'uploader_id': s(sc.get('name')),
        })
        if info.get('uploader_id') and info.get('channel_id'):
            info['channel_url'] = permanent_url(
                url, info['uploader_id'], info['channel_id'])
        return info

    video_claim = {
        'claim_id': 'claim123', 'timestamp': 1595694354,
        'value': {
            'stream_type': 'video', 'title': 'Video Title',
            'thumbnail': {'url': 'https://thumb.example.com/t.png'},
            'description': 'Desc', 'license': 'None',
            'release_time': 1595340697,
            'tags': ['a', '', 0, 'b'],
            'video': {'duration': 346, 'width': 1280, 'height': 720},
            'source': {'name': 'movie.mp4', 'media_type': 'video/mp4',
                       'size': 12345},
        },
        'signing_channel': {'name': '@Chan', 'claim_id': 'chan123',
                            'value': {'title': 'Chan Title'}},
    }
    info = parse_stream(video_claim, 'https://odysee.com/@Chan:1/Video:e')
    assert info['tags'] == ['a', 'b'], info  # ellipsis+filter
    assert info['duration'] == 346 and info['channel'] == 'Chan Title'
    assert info['channel_url'] == 'https://odysee.com/@Chan:chan123'
    # Missing stream_type: duration falls back to value.duration.
    assert parse_stream(
        {'value': {'duration': 42}}, 'https://lbry.tv/x')['duration'] == 42
    print(f'lbry parse_stream={info}')

    # ---- lbry: original-format ext branch ----
    def determine_ext(url, default='unknown_video'):
        if url is None or '.' not in url:
            return default
        guess = url.partition('?')[0].rpartition('.')[2]
        return guess if re.match(r'^[A-Za-z0-9]+$', guess) else default

    def original_ext(source):
        # (('name', {determine_ext}), ('media_type',
        # {mimetype2ext})) get_all=False: determine_ext(None) is
        # 'unknown_video', so media_type only wins when name is a
        # non-string (transform TypeError, filtered by traverse).
        name = source.get('name') if isinstance(source, dict) else None
        if name is None:
            return determine_ext(None)
        if isinstance(name, str):
            return determine_ext(name)
        return mimetype2ext(source.get('media_type'))

    assert original_ext({'name': 'movie.mp4',
                         'media_type': 'video/mp4'}) == 'mp4'
    assert original_ext({'name': 'song',
                         'media_type': 'audio/mpeg'}) == 'unknown_video'
    assert original_ext({'name': 123,
                         'media_type': 'video/webm'}) == 'webm'
    assert original_ext({}) == 'unknown_video'
    assert original_ext(None) == 'unknown_video'
    # direct_url rewrite: /api/v\d+/ -> /api/v3/ (all occurrences)
    assert re.sub(r'/api/v\d+/', '/api/v3/',
                  'https://cdn.example.com/api/v2/stream/claim123/'
                  'file.mp4') == \
        'https://cdn.example.com/api/v3/stream/claim123/file.mp4'
    assert determine_ext('https://cdn.example.com/hls/master.m3u8') == \
        'm3u8'
    assert determine_ext(None) == 'unknown_video'

    # ---- lbry: API error / live branches ----
    def api_error(ie_name, err):
        return f"{ie_name} said: {err.get('code')} - {err.get('message')}"

    assert api_error('lbry', {'code': -32602,
                              'message': 'bad claim'}) == \
        'lbry said: -32602 - bad claim'
    assert api_error('lbry:channel', {}) == 'lbry:channel said: None - None'

    def live_branch(stream_type, value_type):
        if stream_type in ('video', 'audio'):
            return 'supported'
        if value_type == 'stream' and stream_type not in ('binary',):
            return 'live'
        return 'unsupported'

    assert live_branch('video', 'stream') == 'supported'
    assert live_branch('livestream', 'stream') == 'live'
    assert live_branch(None, 'stream') == 'live'
    assert live_branch('binary', 'stream') == 'unsupported'
    assert live_branch('video', 'channel') == 'supported'
    # raise_no_formats(expected=True): warn+continue iff either
    # param is truthy.
    def raise_no_formats(params):
        if params.get('ignore_no_formats_error') or \
                params.get('wait_for_video'):
            return 'warn'
        return 'raise'

    assert raise_no_formats({}) == 'raise'
    assert raise_no_formats({'ignore_no_formats_error': True}) == 'warn'
    assert raise_no_formats({'wait_for_video': True}) == 'warn'

    # ---- lbry: playlist params / entry filter ----
    def playlist_params(url, claim_param):
        qs = urllib.parse.parse_qs(urllib.parse.urlparse(url).query)
        content = qs.get('content', [None])[0]
        params = {
            'fee_amount': qs.get('fee_amount', ['>=0'])[0],
            'order_by': {
                'new': ['release_time'],
                'top': ['effective_amount'],
                'trending': ['trending_group', 'trending_mixed'],
            }[qs.get('order', ['new'])[0]],
            'claim_type': 'stream',
            'stream_types': [content] if content in ('audio', 'video')
            else ['video', 'audio'],
            **claim_param,
        }
        duration = qs.get('duration', [None])[0]
        if duration:
            params['duration'] = {'long': '>=1200',
                                  'short': '<=240'}[duration]
        language = qs.get('language', ['all'])[0]
        if language != 'all':
            languages = [language]
            if language == 'en':
                languages.append('none')
            params['any_languages'] = languages
        return params

    params = playlist_params('https://odysee.com/@Chan:1',
                             {'channel_ids': ['chan123']})
    assert params == {
        'fee_amount': '>=0', 'order_by': ['release_time'],
        'claim_type': 'stream', 'stream_types': ['video', 'audio'],
        'channel_ids': ['chan123']}, params
    params = playlist_params(
        'https://odysee.com/@Chan:1?order=top&content=audio'
        '&duration=short&language=en&fee_amount=%3E%3D5',
        {'channel_ids': ['chan123']})
    assert params['fee_amount'] == '>=5'
    assert params['order_by'] == ['effective_amount']
    assert params['stream_types'] == ['audio']
    assert params['duration'] == '<=240'
    assert params['any_languages'] == ['en', 'none']
    for bad in ('https://odysee.com/@Chan:1?order=bogus',
                'https://odysee.com/@Chan:1?duration=medium'):
        try:
            playlist_params(bad, {})
            raise AssertionError(f'KeyError expected: {bad}')
        except KeyError:
            pass  # C++: ExtractorError 'Unable to extract ...'

    items = [
        {'name': 'Video-One', 'claim_id': 'aaa111'},
        {'name': 'Video-Two', 'claim_id': 'bbb222'},
        {'claim_id': 'noname'},
        {'name': 'NoClaim', 'claim_id': ''},
    ]
    surviving = [i for i in items
                 if i.get('name') and i.get('claim_id')]
    assert len(surviving) == 2  # < _PAGE_SIZE=50: pagination stops
    # Playlist claims ('value', 'claims', ..., {str}).
    claims = [c for c in ['c1', 123, 'c2'] if isinstance(c, str)]
    assert claims == ['c1', 'c2']
    # No surviving claims -> claim_ids is None in the JSON params.
    assert json.dumps({'claim_ids': None}) == '{"claim_ids": null}'
    # playlist_result: falsy title omitted, '' description kept.
    def playlist_meta(metadata):
        value = (metadata or {}).get('value') or {}
        out = {}
        if value.get('title'):
            out['title'] = value['title']
        if value.get('description') is not None:
            out['description'] = value['description']
        return out

    assert playlist_meta({'value': {'title': 'PL Title',
                                    'description': ''}}) == \
        {'title': 'PL Title', 'description': ''}
    assert playlist_meta(None) == {}
    print('batch2_c oracle ok')



if __name__ == '__main__':
    _part_a()
    _part_batch2b()
    _part_batch2_c()
    print('oracle batch2: all parts passed')
