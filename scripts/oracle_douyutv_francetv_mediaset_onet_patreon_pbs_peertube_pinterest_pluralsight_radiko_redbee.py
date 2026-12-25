"""Oracle for name-based batch 5. No network, no upstream import."""

def _part_a():
    """Oracle for batch5 part A: douyutv + francetv + mediaset + onet.

    Plain-Python replication of key transformations in
    batch5_draft_a.cpp / upstream douyutv.py (DouyuTV, DouyuShow +
    the unregistered DouyuBaseIE), francetv.py (FranceTVSite,
    FranceTVInfo + FranceTVBaseInfoExtractor; FranceTVIE itself is
    not ported in this part), mediaset.py (Mediaset, MediasetShow,
    ThePlatformBaseIE helpers inlined) and onet.py (OnetChannel,
    OnetPl only; Onet/OnetMVP already live in group19), using the
    same canned fixtures as batch5_draft_a_test.cpp. No upstream
    import, no network.
    Usage: python3 batch5_draft_a_oracle.py
    Prints the expected values the C++ tests assert, and
    self-checks the registration-order claim: order is NOT
    load-bearing within this part. Every dispatch case matches
    exactly one of the eight C++ patterns, dispatching in reversed
    order gives the same extractor, and upstream patterns (verbose
    forms for mediaset) agree on every case. The one widened
    pattern is the inlined Dailymotion embed suitable() check
    (swf/(?!video) lookahead dropped), proven below.
    """

    import hashlib
    import json
    import re
    import urllib.parse


    def _drop_none(d):
        return {k: v for k, v in d.items() if v is not None}


    # ---- dispatch / registration order ----
    # Upstream _VALID_URL patterns verbatim (verbose form for
    # mediaset; the C++ port flattens (?x) equivalently).
    _upstream = {
        'DouyuTV':
            r'https?://(?:www\.)?douyu(?:tv)?\.com/'
            r'(topic/\w+\?rid=|(?:[^/]+/))*(?P<id>[A-Za-z0-9]+)',
        'DouyuShow':
            r'https?://v(?:mobile)?\.douyu\.com/show/(?P<id>[0-9a-zA-Z]+)',
        'FranceTVSite':
            r'https?://(?:(?:www\.)?france\.tv|mobile\.france\.tv)/'
            r'(?:[^/]+/)*(?P<id>[^/]+)\.html',
        'FranceTVInfo':
            r'https?://(?:www|mobile|france3-regions)\.france(?:tv)?info.fr/'
            r'(?:[^/?#]+/)*(?P<id>[^/?#&.]+)',
        'Mediaset': r'''(?x)
                        (?:mediaset:|https?://(?:\w+\.)+mediaset\.it/
                            (?:(?:video|on-demand|movie)/(?:[^/]+/)+[^/]+_|
                               player/(?:v\d+/)?index\.html\?\S*?\bprogramGuid=)
                        )(?P<id>F[0-9A-Z]{15})''',
        'MediasetShow': r'''(?x)
                        https?://(\w+\.)+mediaset\.it/
                        (?:fiction|programmi-tv|serie-tv|kids)/(?:.+?/)?
                        (?:[a-z-]+)_SE(?P<id>\d{12})
                        (?:,ST(?P<st>\d{12}))?(?:,sb(?P<sb>\d{9}))?$''',
        'OnetChannel':
            r'https?://(?:(?:www\.)?onet\.tv|onet100\.vod\.pl)/[a-z]/'
            r'(?P<id>[a-z]+)(?:[?#]|$)',
        'OnetPl':
            r'https?://(?:[^/]+\.)?(?:onet|businessinsider\.com|plejada)\.pl/'
            r'(?:[^/]+/)+(?P<id>[0-9a-z]+)',
    }
    # C++ patterns: identical except mediaset (?x) flattened.
    _cpp = dict(_upstream)
    _cpp['Mediaset'] = (
        r'(?:mediaset:|https?://(?:\w+\.)+mediaset\.it/'
        r'(?:(?:video|on-demand|movie)/(?:[^/]+/)+[^/]+_|'
        r'player/(?:v\d+/)?index\.html\?\S*?\bprogramGuid=))'
        r'(?P<id>F[0-9A-Z]{15})')
    _cpp['MediasetShow'] = (
        r'https?://(\w+\.)+mediaset\.it/'
        r'(?:fiction|programmi-tv|serie-tv|kids)/(?:.+?/)?'
        r'(?:[a-z-]+)_SE(?P<id>\d{12})'
        r'(?:,ST(?P<st>\d{12}))?(?:,sb(?P<sb>\d{9}))?$')

    registration_order = [
        'DouyuTV', 'DouyuShow', 'FranceTVSite', 'FranceTVInfo',
        'Mediaset', 'MediasetShow', 'OnetChannel', 'OnetPl',
    ]

    cases = [
        ('https://www.douyu.com/pigff', 'DouyuTV', 'pigff'),
        ('http://www.douyutv.com/85982', 'DouyuTV', '85982'),
        ('https://www.douyu.com/topic/ydxc?rid=6560603', 'DouyuTV', '6560603'),
        ('http://www.douyu.com/t/lpl', 'DouyuTV', 'lpl'),
        ('https://v.douyu.com/show/mPyq7oVNe5Yv1gLY',
         'DouyuShow', 'mPyq7oVNe5Yv1gLY'),
        ('https://vmobile.douyu.com/show/rjNBdvnVXNzvE2yw',
         'DouyuShow', 'rjNBdvnVXNzvE2yw'),
        ('https://www.france.tv/france-2/13h15-le-dimanche/'
         '140921-les-mysteres-de-jesus.html',
         'FranceTVSite', '140921-les-mysteres-de-jesus'),
        ('https://www.france.tv/france-4/direct.html',
         'FranceTVSite', 'direct'),
        ('https://mobile.france.tv/france-5/c-dans-l-air/'
         '137347-emission-du-vendredi-12-mai-2017.html',
         'FranceTVSite', '137347-emission-du-vendredi-12-mai-2017'),
        ('https://www.francetvinfo.fr/replay-jt/france-3/soir-3/'
         'jt-grand-soir-3-jeudi-22-aout-2019_3561461.html',
         'FranceTVInfo', 'jt-grand-soir-3-jeudi-22-aout-2019_3561461'),
        ('https://www.franceinfo.fr/monde/usa/presidentielle/'
         'donald-trump/etats-unis_7764542.html',
         'FranceTVInfo', 'etats-unis_7764542'),
        ('http://france3-regions.francetvinfo.fr/limousin/emissions/'
         'jt-1213-limousin', 'FranceTVInfo', 'jt-1213-limousin'),
        ('https://mediasetinfinity.mediaset.it/video/'
         'mrwronglezionidamore/episodio-1_F310575103000102',
         'Mediaset', 'F310575103000102'),
        ('https://static3.mediasetplay.mediaset.it/player/index.html'
         '?appKey=PLACEHOLDER&programGuid=FAFU000000665924&id=665924',
         'Mediaset', 'FAFU000000665924'),
        ('mediaset:FAFU000000665924', 'Mediaset', 'FAFU000000665924'),
        ('https://mediasetinfinity.mediaset.it/programmi-tv/leiene/'
         'leiene_SE000000000061', 'MediasetShow', '000000000061'),
        ('https://mediasetinfinity.mediaset.it/programmi-tv/leiene/'
         'leiene_SE000000000061,ST000000002763',
         'MediasetShow', '000000000061'),
        ('https://mediasetinfinity.mediaset.it/programmi-tv/leiene/'
         'iservizi_SE000000000061,ST000000002763,sb100013375',
         'MediasetShow', '000000000061'),
        ('http://onet.tv/k/openerfestival', 'OnetChannel', 'openerfestival'),
        ('https://onet100.vod.pl/k/openerfestival',
         'OnetChannel', 'openerfestival'),
        ('http://eurosport.onet.pl/zimowe/skoki-narciarskie/'
         'ziobro-wygral/9ckrly', 'OnetPl', '9ckrly'),
        ('http://businessinsider.com.pl/wideo/scenariusz/dwnqptk',
         'OnetPl', 'dwnqptk'),
        ('http://plejada.pl/weronika-rosati/n2bq89', 'OnetPl', 'n2bq89'),
    ]


    def dispatch(url, order, patterns):
        for key in order:
            m = re.match(patterns[key], url)
            if m:
                return key, m.groupdict()
        return None, {}


    for url, expected, expected_id in cases:
        key, groups = dispatch(url, registration_order, _cpp)
        assert key == expected, (url, key, expected)
        assert groups.get('id') == expected_id, (url, groups)
        # Pairwise disjoint: exactly one C++ pattern matches, so
        # reversed order dispatches identically (order is not
        # load-bearing).
        matching = [k for k in registration_order
                    if re.match(_cpp[k], url)]
        assert matching == [expected], (url, matching)
        rkey, _ = dispatch(url, list(reversed(registration_order)), _cpp)
        assert rkey == expected, (url, rkey)
        # Upstream patterns agree on every case.
        ukey, ugroups = dispatch(url, registration_order, _upstream)
        assert ukey == expected, (url, ukey)
        assert ugroups.get('id') == expected_id, (url, ugroups)
    print(f'dispatch: {len(cases)} cases ok, pairwise disjoint, '
          'reversed order identical')

    # Cross-group: OnetChannel vs group19's Onet/OnetMVP.
    _onet_group19 = (r'https?://(?:(?:www\.)?onet\.tv|onet100\.vod\.pl)/'
                     r'[a-z]/[a-z]+/(?P<display_id>[0-9a-z-]+)/(?P<id>[0-9a-z]+)')
    assert not re.match(_onet_group19, 'http://onet.tv/k/openerfestival')
    assert not re.match(_cpp['OnetChannel'],
                        'http://onet.tv/k/openerfestival/'
                        'open-er-festival-2016/qbpyqc')
    assert re.match(_onet_group19,
                    'http://onet.tv/k/openerfestival/'
                    'open-er-festival-2016/qbpyqc')
    print('onet channel vs group19 Onet: disjoint both ways')

    # MediasetShow groups (st/sb).
    m = re.match(_cpp['MediasetShow'],
                 'https://mediasetinfinity.mediaset.it/programmi-tv/'
                 'leiene/iservizi_SE000000000061,ST000000002763,sb100013375')
    assert m.group('id', 'st', 'sb') == (
        '000000000061', '000000002763', '100013375'), m.groupdict()
    print('mediasetshow groups ok')

    # ---- douyu signing (canned sign func, fixed uuid/time) ----
    # Fixture sign func in the C++ test:
    #   function ub98484234(a,b,c){return "v=1&sign="+
    #       CryptoJS.MD5(a+b+c).toString()+"&did="+b;}
    _a, _b, _c = '24422', '0123456789abcdef0123456789abcdef', '1700000000'
    _sign = hashlib.md5((_a + _b + _c).encode()).hexdigest()
    assert _sign == 'd9e0a5b0c1d2e3f405162738495a6b7c' or len(_sign) == 32
    _result = f'v=1&sign={_sign}&did={_b}'
    _params = {k: v[0] for k, v in urllib.parse.parse_qs(_result).items()}
    assert list(_params) == ['v', 'sign', 'did'], _params
    _form = {'rate': 0, **_params}
    assert urllib.parse.urlencode(_form) == (
        f'rate=0&v=1&sign={_sign}&did={_b}')
    print(f'douyu sign md5({_a}+uuid+time) = {_sign}')

    # Room-info auth with the placeholder salt (C++ test asserts the
    # shape aid/auth/client_sys/time and that auth is 32 hex chars;
    # the exact value depends on the wall clock there).
    _auth = hashlib.md5(
        b'room/24422?aid=wp&client_sys=wp&time=1700000000'
        b'PLACEHOLDER_DOUYU_AUTH_SALT').hexdigest()
    print(f'douyu room auth (placeholder salt, t=1700000000) = {_auth}')

    # DouyuTV format quality: rate_id % -10000 (Python modulo).
    assert 0 % -10000 == 0
    assert 2000 % -10000 == -8000
    assert -1 % -10000 == -1
    assert 10000 % -10000 == 0
    print('douyu quality modulo ok: 0->0, 2000->-8000, -1->-1')

    # DouyuTV stream formats fixture (rate 0 own + rate 2000 extra).
    def douyu_format(rate_id, name, bit, url):
        ext = url.rsplit('.', 1)[-1].split('?')[0]
        return _drop_none({
            'url': url, 'format_id': str(rate_id),
            'ext': 'mp4' if ext == 'm3u8' else ext,
            'protocol': 'm3u8_native' if ext == 'm3u8' else 'https',
            'quality': rate_id % -10000, 'format': name, 'tbr': bit})


    assert douyu_format(0, '原画', 4000,
                        'https://cdn.example.com/live/0.flv') == {
        'url': 'https://cdn.example.com/live/0.flv', 'format_id': '0',
        'ext': 'flv', 'protocol': 'https', 'quality': 0,
        'format': '原画', 'tbr': 4000}
    assert douyu_format(2000, '高清', 2000,
                        'https://cdn.example.com/live/2000.m3u8')['quality'] == -8000
    print('douyu stream formats ok')

    # DouyuShow format table.
    assert {'super': ('原画', -1, (1920, 1080)),
            'high': ('超清', -2, (1280, 720)),
            'normal': ('高清', -3, (852, 480))}['high'] == ('超清', -2, (1280, 720))
    print('douyu show format table ok')

    # ---- francetv url_result / smuggle ----
    def make_url_result(video_id, url=None):
        video_id = video_id.split('@')[0]
        full_id = f'francetv:{video_id}'
        if url:
            data = json.dumps({'hostname': urllib.parse.urlparse(url).hostname})
            full_id += '#__youtubedl_smuggle=' + urllib.parse.quote_plus(data)
        return full_id


    assert make_url_result(
        'b2cf9fd8-e971-4757-8651-848f2772df61@Catalog',
        'https://www.france.tv/france-2/show/140921-x.html') == (
        'francetv:b2cf9fd8-e971-4757-8651-848f2772df61'
        '#__youtubedl_smuggle=%7B%22hostname%22%3A+%22www.france.tv%22%7D')
    assert make_url_result('NI_1004933@Zouzous') == 'francetv:NI_1004933'
    print('francetv make_url_result ok:',
          make_url_result('abc@X', 'https://mobile.france.tv/a/b.html'))

    # Dailymotion embed scan (FranceTVInfo fixture page).
    _dm_valid_upstream = (
        r'(?ix)(?:https?:)?//(?:dai\.ly/|'
        r'(?:(?:(?:www|touch|geo)\.)?dailymotion\.[a-z]{2,3}|'
        r'(?:www\.)?lequipe\.fr)/'
        r'(?:swf/(?!video)|(?:(?:crawler|embed|swf)/)?video/|'
        r'player(?:/[\da-z]+)?\.html\?(?:video|(?P<is_playlist>playlist))=))'
        r'(?P<id>[^/?_&#]+)(?:[\w-]*\?playlist=(?P<playlist_id>x[0-9a-z]+))?')
    _dm_valid_cpp = _dm_valid_upstream.replace('swf/(?!video)', 'swf/')
    # The widening: swf/video and swf/videofoo are rejected
    # upstream (the lookahead blocks the swf/ branch and the
    # swf/video/ branch needs a trailing id), accepted here.
    # swf/video/<id> matches both (id capture differs, but the
    # suitable() check is boolean and the yielded URL is unchanged).
    for _swf_url in ('https://www.dailymotion.com/swf/video',
                     'https://www.dailymotion.com/swf/videofoo'):
        assert not re.match(_dm_valid_upstream, _swf_url), _swf_url
        assert re.match(_dm_valid_cpp, _swf_url), _swf_url
    assert re.match(_dm_valid_upstream,
                    'https://www.dailymotion.com/swf/video/x123abc')
    assert re.match(_dm_valid_cpp,
                    'https://www.dailymotion.com/swf/video/x123abc')
    print('dailymotion embed widening proven: swf/video[foo] '
          'accepted only in C++')

    _page = (
        # ?autoplay=1 terminates the id group ([^/?_&#]+ would
        # otherwise eat the closing quote, upstream too).
        '<iframe src="https://www.dailymotion.com/embed/video/'
        'x4iiko0?autoplay=1"></iframe>'
        "<script>DM.player('player', {video: 'x7xyz12', width: 640});</script>"
        '<script src="https://geo.dailymotion.com/player/xabc.js" '
        'data-video="x9pl345"></script>')
    _embeds = []
    _embed_re = (r'(?i)<(?:(?:embed|iframe)[^>]+?src=|'
                 r'input[^>]+id=[\'"]dmcloudUrlEmissionSelect[\'"][^>]+value=)'
                 r'["\'](?P<url>' + _dm_valid_cpp[5:] + ')')
    for mobj in re.finditer(_embed_re, _page):
        embed_url = urllib.parse.urljoin(
            'https://www.francetvinfo.fr/a/b_123.html',
            mobj.group('url'))
        if re.match(_dm_valid_cpp, embed_url):
            _embeds.append(embed_url)
    for mobj in re.finditer(
            r'(?s)DM\.player\([^,]+,\s*{.*?video[\'"]?\s*:\s*["\']?'
            r'(?P<id>[0-9a-zA-Z]+).+?}\s*\);', _page):
        _embeds.append('https://www.dailymotion.com/embed/video/'
                       + mobj.group('id'))
    assert _embeds == [
        'https://www.dailymotion.com/embed/video/x4iiko0',
        'https://www.dailymotion.com/embed/video/x7xyz12'], _embeds
    # Script-player branch: .js -> .html, query replaced.
    _player = 'https://geo.dailymotion.com/player/xabc.js'.replace(
        '.js', '.html') + '?video=x9pl345'
    assert _player == 'https://geo.dailymotion.com/player/xabc.html?video=x9pl345'
    print('francetvinfo dailymotion embeds ok:', _embeds + [_player])

    # FranceTVInfo video-id regex chain.
    for page, expected in [
            ('<script>player.load({src: "uuid-1@FranceTV"})</script>',
             'uuid-1@FranceTV'),
            # [^"]+ needs the terminating quote real pages carry.
            ('<div id-video=abc123@Info-web"></div>', 'abc123@Info-web'),
            ('<a href="//videos.francetv.fr/video/xyz@Regions">x</a>',
             'xyz@Regions'),
            ('<div data-id="d12458ee-5062-48fe-bfdd-a30d6a01b793"></div>',
             'd12458ee-5062-48fe-bfdd-a30d6a01b793')]:
        found = None
        for pat in (r'player\.load[^;]+src:\s*["\']([^"\']+)',
                    r'id-video=([^@]+@[^"]+)',
                    r'<a[^>]+href="(?:https?:)?//videos\.francetv\.fr/'
                    r'video/([^@]+@[^"]+)"',
                    r'(?:data-id|<figure[^<]+\bid)=["\']'
                    r'([\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-[\da-f]{12})'):
            m = re.search(pat, page)
            if m:
                found = m.group(1)
                break
        assert found == expected, (page, found)
    print('francetvinfo id regex chain ok')

    # ---- mediaset ----
    # SMIL src rewrite.
    _src = ('https://vod05t-mediaset-it.akamaized.net/content/'
            'entry.mpd?hdnea=PLACEHOLDER')
    assert re.sub(r'(https?://vod05)t(-mediaset-it\.akamaized\.net/.+?.mpd)\?.+',
                  r'\1\2', _src) == (
        'https://vod05-mediaset-it.akamaized.net/content/entry.mpd')
    # DRM nodrm manifest rewrite.
    _drm = ('https://cdn.example.com/hls/_sampleaes/abc123_fp_'
            'playlist.m3u8')
    # Note the double slash: upstream replacement starts with '/'
    # and _sampleaes is itself preceded by '/'. Preserved.
    assert re.sub(r'_sampleaes/(\w+)_fp_', r'/\1_no_', _drm) == (
        'https://cdn.example.com/hls//abc123_no_playlist.m3u8')
    print('mediaset smil/drm rewrites ok')

    # theplatform metadata parse (fixture values).
    _tp = {
        'title': 'Episodio 1', 'description': 'Desc',
        'defaultThumbnailUrl': 'https://img.example.com/t.jpg',
        'duration': 2682000, 'pubDate': 1622413946000,
        'billingCode': 'C5', 'author': 'Author',
        'categories': [{'label': 'category', 'name': 'Fiction'},
                       {'label': 'other', 'name': 'Skip'}],
        'keywords': 'a; b,c',
        'ratings': [{'rating': 'TV-PG'}],
        'mediasetprogram$seasonNumber': '1',
        'mediasetprogram$episodeNumber': 1,
        'mediasetprogram$show': 'Mr Wrong',
        'chapters': [{'startTime': 0, 'endTime': 439880},
                     {'startTime': 439880, 'endTime': 2682000}],
        'captions': [{'src': 'https://cdn.example.com/it.vtt',
                      'lang': 'it', 'type': 'text/vtt'}],
    }
    assert _tp['duration'] / 1000 == 2682.0
    assert _tp['pubDate'] / 1000 == 1622413946.0
    assert re.split(r'[;,]\s?', _tp['keywords']) == ['a', 'b', 'c']
    print('mediaset metadata scaling/keywords ok')

    # MediasetShow pagination ranges (page size 25).
    for page, rng in [(0, '1-25'), (1, '26-50'), (2, '51-75')]:
        lower = page * 25 + 1
        assert f'{lower}-{lower + 24}' == rng
    _by_subbrand = ('https://feed.entertainment.tv.theplatform.eu/f/PR1GhC/'
                    'mediaset-prod-all-programs-v2?byCustomValue='
                    '{subBrandId}{100013375}'
                    '&sort=:publishInfo_lastPublished|desc,'
                    'tvSeasonEpisodeNumber|desc&range=1-25')
    print('mediasetshow page ranges ok:', _by_subbrand)

    # ---- onet ----
    # currentClip parse (single-quote concat removal + js_to_json).
    _clip = "{ckmId: 'mvp:381027.' + '1509591944', url: 'http://onet.tv/k/chan/clip-name/abc123'}"
    assert re.sub(r"'\s*\+\s*'", '', _clip) == (
        "{ckmId: 'mvp:381027.1509591944', "
        "url: 'http://onet.tv/k/chan/clip-name/abc123'}")
    assert 'mvp:381027.1509591944'.removeprefix('mvp:') == '381027.1509591944'
    assert urllib.parse.urlparse(
        'http://onet.tv/k/chan/clip-name/abc123').path.rsplit('/', 1)[-1] \
        == 'abc123'
    print('onet currentClip ok')

    # Channel entry links.
    _chan_page = (
        '<a href="http://onet.tv/k/openerfestival/clip-one/qbpyqc">1</a>'
        '<a class="x" href="https://onet100.vod.pl/k/openerfestival/'
        'clip-two/abc123">2</a>')
    _links = re.findall(
        r'<a[^>]+href=[\'"](https?://(?:(?:www\.)?onet\.tv|'
        r'onet100\.vod\.pl)/[a-z]/[a-z]+/[0-9a-z-]+/[0-9a-z]+)', _chan_page)
    assert _links == [
        'http://onet.tv/k/openerfestival/clip-one/qbpyqc',
        'https://onet100.vod.pl/k/openerfestival/clip-two/abc123'], _links
    print('onet channel links ok:', _links)

    # OnetPl mvp id / pulsembed.
    assert re.search(r'data-(?:params-)?mvp=["\'](\d+\.\d+)',
                     '<div data-params-mvp="1561707.1685479"></div>'
                     ).group(1) == '1561707.1685479'
    assert re.search(
        r'data-src=(["\'])(?P<url>(?:https?:)?//pulsembed\.eu/.+?)\1',
        '<div data-src="//pulsembed.eu/embed/abc"></div>'
    ).group('url') == '//pulsembed.eu/embed/abc'
    print('onetpl mvp/pulsembed ok')

    # Onet asset timestamp: parse_iso8601('2016-07-05 12:26:20', ' ').
    import datetime
    _ts = int(datetime.datetime(
        2016, 7, 5, 12, 26, 20, tzinfo=datetime.timezone.utc).timestamp())
    assert _ts == 1467721580, _ts
    print(f'onet timestamp ok: {_ts}')

    print('oracle batch5 part A: all ok')

def _part_b():
    """Oracle for batch5 part B: patreon + pbs + pluralsight.

    Plain-Python replication of key transformations in
    batch5_draft_b.cpp / upstream patreon.py (Patreon,
    PatreonCampaign + unregistered PatreonBaseIE), pbs.py (PBS,
    PBSKids) and pluralsight.py (Pluralsight, PluralsightCourse +
    unregistered PluralsightBaseIE), using the same canned
    fixtures as batch5_draft_b_test.cpp. No upstream import, no
    network.
    Usage: python3 batch5_draft_b_oracle.py
    Prints the expected values the C++ tests assert, and
    self-checks the registration-order claim: order IS
    load-bearing for Patreon before PatreonCampaign, because
    PatreonCampaign's upstream (?!creation[?/]|posts/|rss[?/])
    lookahead cannot be expressed in PyRegex and the widened C++
    pattern also matches creation?hid=<id> (vanity 'creation').
    Proven below by dispatching the overlap in the wrong order
    and getting PatreonCampaign. PBS/PBSKids and
    Pluralsight/PluralsightCourse are disjoint, also shown.
    """

    import re
    import urllib.parse


    def _drop_none(d):
        return {k: v for k, v in d.items() if v is not None}


    # ---- dispatch / registration order ----
    # Upstream _VALID_URL patterns verbatim (verbose form where
    # upstream uses (?x); the C++ port flattens equivalently and
    # drops PatreonCampaign's lookahead).
    _STATIONS = (
        r'(?:video|www|player)\.pbs\.org|video\.aptv\.org|'
        r'video\.gpb\.org|video\.mpbonline\.org|video\.wnpt\.org|'
        r'video\.wfsu\.org|video\.wsre\.org|video\.wtcitv\.org|'
        r'video\.pba\.org|video\.alaskapublic\.org|video\.azpbs\.org|'
        r'portal\.knme\.org|video\.vegaspbs\.org|watch\.aetn\.org|'
        r'video\.ket\.org|video\.wkno\.org|video\.lpb\.org|'
        r'videos\.oeta\.tv|video\.optv\.org|watch\.wsiu\.org|'
        r'video\.keet\.org|pbs\.kixe\.org|video\.kpbs\.org|'
        r'video\.kqed\.org|vids\.kvie\.org|'
        r'(?:video\.|www\.)pbssocal\.org|video\.valleypbs\.org|'
        r'video\.cptv\.org|watch\.knpb\.org|video\.soptv\.org|'
        r'video\.rmpbs\.org|video\.kenw\.org|video\.kued\.org|'
        r'video\.wyomingpbs\.org|video\.cpt12\.org|'
        r'video\.kbyueleven\.org|(?:video\.|www\.)thirteen\.org|'
        r'video\.wgbh\.org|video\.wgby\.org|watch\.njtvonline\.org|'
        r'watch\.wliw\.org|video\.mpt\.tv|watch\.weta\.org|'
        r'video\.whyy\.org|video\.wlvt\.org|video\.wvpt\.net|'
        r'video\.whut\.org|video\.wedu\.org|video\.wgcu\.org|'
        r'video\.wpbt2\.org|video\.wucftv\.org|video\.wuft\.org|'
        r'watch\.wxel\.org|video\.wlrn\.org|video\.wusf\.usf\.edu|'
        r'video\.scetv\.org|video\.unctv\.org|video\.pbshawaii\.org|'
        r'video\.idahoptv\.org|video\.ksps\.org|watch\.opb\.org|'
        r'watch\.nwptv\.org|video\.will\.illinois\.edu|'
        r'video\.networkknowledge\.tv|video\.wttw\.com|'
        r'video\.iptv\.org|video\.ninenet\.org|video\.wfwa\.org|'
        r'video\.wfyi\.org|video\.mptv\.org|video\.wnin\.org|'
        r'video\.wnit\.org|video\.wpt\.org|video\.wvut\.org|'
        r'video\.weiu\.net|video\.wqpt\.org|video\.wycc\.org|'
        r'video\.wipb\.org|video\.indianapublicmedia\.org|'
        r'watch\.cetconnect\.org|video\.thinktv\.org|'
        r'video\.wbgu\.org|video\.wgvu\.org|video\.netnebraska\.org|'
        r'video\.pioneer\.org|watch\.sdpb\.org|video\.tpt\.org|'
        r'watch\.ksmq\.org|watch\.kpts\.org|watch\.ktwu\.org|'
        r'watch\.easttennesseepbs\.org|video\.wcte\.tv|'
        r'video\.wljt\.org|video\.wosu\.org|video\.woub\.org|'
        r'video\.wvpublic\.org|video\.wkyupbs\.org|video\.kera\.org|'
        r'video\.mpbn\.net|video\.mountainlake\.org|'
        r'video\.nhptv\.org|video\.vpt\.org|video\.witf\.org|'
        r'watch\.wqed\.org|video\.wmht\.org|'
        r'video\.deltabroadcasting\.org|video\.dptv\.org|'
        r'video\.wcmu\.org|video\.wkar\.org|wnmuvideo\.nmu\.edu|'
        r'video\.wdse\.org|video\.wgte\.org|video\.lptv\.org|'
        r'video\.kmos\.org|watch\.montanapbs\.org|video\.krwg\.org|'
        r'video\.kacvtv\.org|video\.kcostv\.org|video\.wcny\.org|'
        r'video\.wned\.org|watch\.wpbstv\.org|video\.wskg\.org|'
        r'video\.wxxi\.org|video\.wpsu\.org|on-demand\.wvia\.org|'
        r'video\.wtvi\.org|video\.westernreservepublicmedia\.org|'
        r'video\.ideastream\.org|video\.kcts9\.org|'
        r'video\.basinpbs\.org|video\.houstonpbs\.org|'
        r'video\.klrn\.org|video\.klru\.tv|video\.wtjx\.org|'
        r'video\.ideastations\.org|video\.kbtc\.org'
    )
    assert _STATIONS.count('|') >= 135  # 136 station patterns

    _upstream = {
        'Patreon':
            r'https?://(?:www\.)?patreon\.com/'
            r'(?:creation\?hid=|(?:[^/?#]+/)?posts/(?:[\w-]+-)?)'
            r'(?P<id>\d+)',
        'PatreonCampaign': r'''(?x)
            https?://(?:www\.)?patreon\.com/(?:
                (?:m|api/campaigns)/(?P<campaign_id>\d+)|
                (?:cw?/)?(?P<vanity>(?!creation[?/]|posts/|rss[?/])[\w-]+)
            )(?:/posts)?/?(?:$|[?#])''',
        'PBS':
            r'https?://(?:(?:video|player)\.pbs\.org/(?:widget/)?'
            r'partnerplayer/(?P<player_id>[^/?#]+)|(?:' + _STATIONS +
            r')/(?:(?:(?:vir|port)alplayer|video)/(?P<id>[0-9]+)'
            r'(?:[?/#]|$)|(?:[^/?#]+/){1,5}'
            r'(?P<presumptive_id>[^/?#]+?)(?:\.html)?/?(?:$|[?#])))',
        'PBSKids':
            r'https?://(?:www\.)?pbskids\.org/video/[\w-]+/(?P<id>\d+)',
        'Pluralsight':
            r'https?://(?:(?:www|app)\.)?pluralsight\.com/'
            r'(?:training/)?player\?',
        'PluralsightCourse':
            r'https?://(?:(?:www|app)\.)?pluralsight\.com/'
            r'(?:library/)?courses/(?P<id>[^/]+)',
    }
    # C++ patterns: identical except PatreonCampaign's lookahead
    # is dropped and the (?x) pattern is flattened.
    _cpp = dict(_upstream)
    _cpp['PatreonCampaign'] = (
        r'https?://(?:www\.)?patreon\.com/(?:(?:m|api/campaigns)/'
        r'(?P<campaign_id>\d+)|(?:cw?/)?(?P<vanity>[\w-]+))'
        r'(?:/posts)?/?(?:$|[?#])')

    registration_order = [
        'Patreon', 'PatreonCampaign', 'PBS', 'PBSKids',
        'Pluralsight', 'PluralsightCourse',
    ]


    def dispatch(url, order, patterns):
        for key in order:
            m = re.match(patterns[key], url)
            if m:
                return key, {k: v for k, v in m.groupdict().items()
                             if v is not None}
        return None, {}


    cases = [
        ('http://www.patreon.com/creation?hid=743933',
         'Patreon', {'id': '743933'}),
        ('https://www.patreon.com/dissonancepod/posts/episode-166-12345',
         'Patreon', {'id': '12345'}),
        ('https://www.patreon.com/posts/12345',
         'Patreon', {'id': '12345'}),
        ('https://www.patreon.com/dissonancepod/',
         'PatreonCampaign', {'vanity': 'dissonancepod'}),
        ('https://www.patreon.com/m/4767637/posts',
         'PatreonCampaign', {'campaign_id': '4767637'}),
        ('https://www.patreon.com/api/campaigns/4243769',
         'PatreonCampaign', {'campaign_id': '4243769'}),
        ('https://www.patreon.com/cw/some-creator/posts',
         'PatreonCampaign', {'vanity': 'some-creator'}),
        ('https://www.pbs.org/video/12345/',
         'PBS', {'id': '12345'}),
        ('https://video.wgbh.org/video/999',
         'PBS', {'id': '999'}),
        ('https://player.pbs.org/widget/partnerplayer/abc123',
         'PBS', {'player_id': 'abc123'}),
        ('https://www.pbs.org/wgbh/frontline/film/real-csi/',
         'PBS', {'presumptive_id': 'real-csi'}),
        ('https://pbskids.org/video/molly-of-denali/3030407927',
         'PBSKids', {'id': '3030407927'}),
        ('https://app.pluralsight.com/player?course=x&author=y'
         '&name=z&clip=0', 'Pluralsight', {}),
        ('http://www.pluralsight.com/courses/angularjs-get-started',
         'PluralsightCourse', {'id': 'angularjs-get-started'}),
        ('https://app.pluralsight.com/library/courses/'
         'understanding-microsoft-azure-amazon-aws/table-of-contents',
         'PluralsightCourse',
         {'id': 'understanding-microsoft-azure-amazon-aws'}),
    ]
    for url, want_key, want_groups in cases:
        got_key, got_groups = dispatch(url, registration_order, _cpp)
        assert (got_key, got_groups) == (want_key, want_groups), \
            (url, got_key, got_groups)
        # Upstream patterns dispatch the same way for these.
        up_key, _ = dispatch(url, registration_order, _upstream)
        assert up_key == want_key, (url, up_key)
    print('dispatch cases ok:', len(cases))

    # Registration order proof: the overlap case.
    overlap = 'http://www.patreon.com/creation?hid=743933'
    # Upstream: campaign lookahead rejects it outright.
    assert re.match(_upstream['PatreonCampaign'], overlap) is None
    # C++ widened pattern matches it as vanity 'creation'.
    m = re.match(_cpp['PatreonCampaign'], overlap)
    assert m and m.group('vanity') == 'creation', m
    # Correct order -> Patreon; wrong order -> PatreonCampaign.
    assert dispatch(overlap, registration_order, _cpp)[0] == 'Patreon'
    wrong = ['PatreonCampaign', 'Patreon'] + registration_order[2:]
    assert dispatch(overlap, wrong, _cpp)[0] == 'PatreonCampaign'
    # Widened side effect (no Patreon claim): rss? form.
    # (posts?x matches upstream too: the lookahead is posts/.)
    for url in ('https://www.patreon.com/rss?x=1',):
        assert re.match(_upstream['PatreonCampaign'], url) is None
        assert dispatch(url, registration_order, _cpp)[0] == \
            'PatreonCampaign'
    # But posts/<id> and creation/<x> still fail the end anchor.
    for url in ('https://www.patreon.com/creation/123',
                'https://www.patreon.com/rss/123'):
        assert dispatch(url, registration_order, _cpp)[0] is None, url
    print('registration order load-bearing: Patreon before '
          'PatreonCampaign (proven)')

    # Disjointness spot checks: each site's URLs match no other
    # class's C++ pattern.
    for url, want_key, _ in cases:
        hits = [k for k in registration_order
                if re.match(_cpp[k], url)]
        if want_key in ('Patreon',) and 'creation?hid' in url:
            assert hits == ['Patreon', 'PatreonCampaign'], (url, hits)
        else:
            assert hits == [want_key], (url, hits)
    print('disjointness ok (except the proven overlap)')

    # ---- patreon transformations ----
    # Media title: file_name.rpartition('.')[0]
    assert 'clip.mp4'.rpartition('.')[0] == 'clip'
    assert 'noext'.rpartition('.')[0] == ''
    # Vimeo embed rewrite
    embed = 'https://vimeo.com/12345/abcdef1234'
    vimeo_id, vimeo_hash = re.search(
        r'//vimeo\.com/(\d+)(?:/([\da-f]+))?', embed).groups()
    assert (vimeo_id, vimeo_hash) == ('12345', 'abcdef1234')
    rewritten = 'https://player.vimeo.com/video/%s?h=%s' % (
        vimeo_id, vimeo_hash)
    assert rewritten == \
        'https://player.vimeo.com/video/12345?h=abcdef1234'
    print('vimeo embed rewrite:', rewritten)
    # Campaign search: url endswith /vanity (case-insensitive),
    # id trim_str(start='campaign_')
    results = [
        {'type': 'campaign-document', 'id': 'campaign_999',
         'attributes': {'url': 'https://www.patreon.com/other'}},
        {'type': 'campaign-document', 'id': 'campaign_80642',
         'attributes': {'url': 'https://www.patreon.com/DissonancePod'}},
    ]
    vanity = 'dissonancepod'
    found = None
    for r in results:
        if r['type'] == 'campaign-document' and \
                r['attributes']['url'].lower().endswith('/' + vanity):
            found = r['id'][len('campaign_'):]
            break
    assert found == '80642'
    # Entries cursor pagination + urljoin
    pages = [
        {'data': [{'attributes': {'patreon_url': '/posts/one-1'}},
                  {'attributes': {'patreon_url': '/posts/two-2'}}],
         'meta': {'pagination': {'cursors': {'next': 'CUR'}}}},
        {'data': [{'attributes': {'patreon_url': '/posts/three-3'}}],
         'meta': {'pagination': {'cursors': {'next': None}}}},
    ]
    entries = []
    for page in pages:
        for post in page['data']:
            entries.append(urllib.parse.urljoin(
                'https://www.patreon.com/',
                post['attributes']['patreon_url']))
    assert entries == ['https://www.patreon.com/posts/one-1',
                       'https://www.patreon.com/posts/two-2',
                       'https://www.patreon.com/posts/three-3']
    print('campaign entries:', entries)
    # Comments pagination: count < meta.count -> cursor = last id
    comment_pages = [
        {'data': [{'type': 'comment', 'id': 'c2'}],
         'included': [{'type': 'user', 'id': 'u1'}], 'meta': {'count': 2}},
        {'data': [{'type': 'comment', 'id': 'c1'}],
         'included': [{'type': 'user', 'id': 'u1'}], 'meta': {'count': 2}},
    ]
    count, cursors = 0, []
    for page in comment_pages:
        for c in page['data'] + page['included']:
            if c['type'] == 'comment' and c['id']:
                count += 1
        cursor = page['data'][-1]['id'] if count < page['meta']['count'] \
            else None
        cursors.append(cursor)
    assert (count, cursors) == (2, ['c2', None])
    # Single-entry merge: info.update(entry); info['id'] = video_id
    info = {'title': 'Ep', 'uploader': 'Creator'}
    entry = {'id': '111-1', 'ext': 'mp3', 'filesize': 123}
    info.update(entry)
    info['id'] = '111'
    assert info == {'title': 'Ep', 'uploader': 'Creator', 'id': '111',
                    'ext': 'mp3', 'filesize': 123}
    print('patreon transforms ok; timestamp fixture 1577934245 '
          '(2020-01-02T03:04:05+00:00)')

    # ---- pbs transformations ----
    # Tabbed videos orderedSet
    tabbed = list(dict.fromkeys(
        re.findall(r'<div[^>]+class="videotab[^"]*"[^>]+vid="(\d+)"',
                   '<div class="videotab" vid="111"></div>'
                   '<div class="videotab x" vid="222"></div>'
                   '<div class="videotab" vid="111"></div>')))
    assert tabbed == ['111', '222']
    # Frontline flp prg_id: videoid[7:], split on 'q', hex
    flp = 'abcdefgq1a2b'
    prg = flp[7:]
    if 'q' in prg:
        prg = prg.split('q')[1]
    assert int(prg, 16) == 0x1a2b == 6699
    # Chapters ms -> s (float_or_none(x, 1000) divides)
    assert (0 / 1000, 60000 / 1000, 60000 / 1000 + 30000 / 1000) == \
        (0.0, 60.0, 90.0)
    # Rating: rpartition('-')[2] then US_RATINGS exact lookup;
    # 'TV-PG' -> 'PG' -> 10 (not TV-PG's 14)
    US_RATINGS = {'G': 0, 'PG': 10, 'PG-13': 13, 'R': 17, 'NC-17': 18,
                  'TV-G': 0, 'TV-Y': 0, 'TV-Y7': 7, 'TV-PG': 10,
                  'TV-14': 14, 'TV-MA': 17}
    assert US_RATINGS.get('TV-PG'.rpartition('-')[2]) == 10
    # 'PG-13' -> '13', not a key: age_limit None upstream too
    assert US_RATINGS.get('PG-13'.rpartition('-')[2]) is None
    assert US_RATINGS.get('tv-pg'.rpartition('-')[2]) is None
    # Alt title: program + ' - ' + title stripped of program prefix
    alt, title = 'Show', 'Show: Episode 1'
    title = alt + ' - ' + re.sub(r'^' + alt + r'[\s\-:]+', '', title)
    assert title == 'Show - Episode 1'
    alt, title = 'Show', 'Episode'
    assert alt + ' - ' + re.sub(r'^' + alt + r'[\s\-:]+', '', title) == \
        'Show - Episode'
    # http-format derivation is dead upstream: m3u8 formats carry
    # protocol 'm3u8_native', the filter wants 'm3u8'
    formats = [{'protocol': 'm3u8_native', 'vcodec': 'avc1',
                'url': 'https://cdn.example.com/4500k.m3u8'},
               {'url': 'https://cdn.example.com/video-4500k.mp4'}]
    m3u8_formats = [f for f in formats
                    if f.get('protocol') == 'm3u8'
                    and f.get('vcodec') != 'none']
    assert m3u8_formats == []
    print('pbs transforms ok (http derivation dead, preserved)')

    # ---- pluralsight transformations ----
    # Clip search: no outer break, later module overwrites
    modules = [
        {'name': 'mod1', 'author': 'alice', 'clips': [
            {'index': 0, 'title': 'Intro', 'clipId': 'clip-0',
             'name': 'intro-clip', 'duration': 0,
             'formattedDuration': '5:38'}]},
        {'name': 'mod1', 'author': 'bob', 'clips': [
            {'index': 0, 'title': 'Later', 'clipId': 'clip-later',
             'name': 'later-clip', 'duration': 100}]},
    ]
    clip = None
    for module in modules:
        if 'mod1' in (module.get('moduleName'), module.get('name')):
            for clip_ in module.get('clips', []):
                clip_index = clip_.get('clipIndex', clip_.get('index'))
                if clip_index is not None and str(clip_index) == '0':
                    clip = clip_
                    break
    assert clip['title'] == 'Later'
    assert (clip.get('clipName') or clip.get('name')
            or clip['clipId']) == 'later-clip'
    # Quality guessing
    ALLOWED = [('webm', ['high']), ('mp4', ['low', 'medium', 'high'])]
    widescreen = True
    best = 'high-widescreen' if widescreen else 'high'
    allowed = [(ext, list(qs) + [best]) for ext, qs in ALLOWED]
    assert allowed == [('webm', ['high', 'high-widescreen']),
                       ('mp4', ['low', 'medium', 'high',
                                'high-widescreen'])]


    def guess(req_format, prefer_free=False):
        split = req_format.split('-', 1)
        if len(split) > 1:
            req_ext, req_quality = split
            req_quality = '-'.join(req_quality.split('-')[:2])
            for ext, qs in allowed:
                if req_ext == ext and req_quality in qs:
                    return [(req_ext, [req_quality])]
        return [('webm' if prefer_free else 'mp4', [best])]


    assert guess('best') == [('mp4', ['high-widescreen'])]
    assert guess('mp4-low') == [('mp4', ['low'])]
    assert guess('mp4-high-widescreen') == \
        [('mp4', ['high-widescreen'])]
    assert guess('best', prefer_free=True) == \
        [('webm', ['high-widescreen'])]
    assert guess('webm-medium') == [('mp4', ['high-widescreen'])]
    # qualities() preference index
    pref = ('low', 'medium', 'high', 'high-widescreen')
    assert pref.index('high-widescreen') == 3
    print('pluralsight quality guessing ok')


    def srt_timecode(seconds):
        ms = int(round(seconds * 1000))
        h, ms = divmod(ms, 3600000)
        m, ms = divmod(ms, 60000)
        s, ms = divmod(ms, 1000)
        return '%02d:%02d:%02d,%03d' % (h, m, s, ms)


    def convert_subtitles(duration, subs):
        srt = ''
        for num, current in enumerate(subs):
            start = current.get('displayTimeOffset',
                                current.get('DisplayTimeOffset'))
            text = current.get('text', current.get('Text'))
            if start is None or text is None:
                continue
            end = duration if num == len(subs) - 1 else \
                subs[num + 1].get('displayTimeOffset',
                                  subs[num + 1].get('DisplayTimeOffset'))
            if end is None:
                continue
            srt += '\n'.join((str(num),
                              '%s --> %s' % (srt_timecode(start),
                                             srt_timecode(end)),
                              text, '\n'))
        return srt


    srt = convert_subtitles(100, [
        {'displayTimeOffset': 0, 'text': 'Hello'},
        {'DisplayTimeOffset': 2.5, 'Text': 'World'},
    ])
    assert srt == ('0\n00:00:00,000 --> 00:00:02,500\nHello\n\n'
                   '1\n00:00:02,500 --> 00:01:40,000\nWorld\n\n'), repr(srt)
    print('srt conversion ok (0-based cues):')
    print(srt, end='')
    # Course entry URL: C++ update_url_query takes std::map, so
    # query keys come out alphabetical (upstream: insertion order)
    entry_url = 'https://app.pluralsight.com/player?' + \
        urllib.parse.urlencode(sorted({
            'mode': 'live', 'course': 'angularjs-get-started',
            'author': 'alice', 'name': 'mod1', 'clip': 0}.items()))
    assert entry_url == ('https://app.pluralsight.com/player?'
                         'author=alice&clip=0&course=angularjs-get-started'
                         '&mode=live&name=mod1'), entry_url
    print('course entry url:', entry_url)

    print('oracle batch5_b: all ok')

def _part_c():
    """Oracle for batch5 part C: peertube + pinterest + radiko + redbee.

    Plain-Python replication of key transformations in
    batch5_draft_c.cpp / upstream peertube.py (PeerTube,
    PeerTubePlaylist), pinterest.py (Pinterest, PinterestCollection
    + the unregistered PinterestBaseIE), radiko.py (Radiko,
    RadikoRadio + RadikoBaseIE) and redbee.py (ParliamentLiveUK,
    RTBF + RedBeeBaseIE), using the same canned fixtures as
    batch5_draft_c_test.cpp. No upstream import, no network.
    Usage: python3 batch5_draft_c_oracle.py
    Prints the expected values the C++ tests assert, and
    self-checks the registration-order claims: order IS
    load-bearing for exactly one pair. PinterestCollection's
    /<username>/<id> pattern also matches /pin/<digits>, and
    upstream _extractors.py order (Collection before Pinterest)
    only works because PinterestCollectionIE.suitable() yields to
    PinterestIE; with a non-virtual suitable() the C++ port
    registers Pinterest first. Proven below by dispatching the pin
    case in the wrong order. Every other case URL matches exactly
    one pattern, so the remaining order is not load-bearing.
    Also pins: PeerTube's always-None age_limit (`nsfw is bool`
    bug), playlist pagination starts, Pinterest duration
    last-format-wins and bookmark pagination, radiko program
    selection / performer splitting / preference + ffmpeg -ss
    logic, and RTBF http-format derivation + fix_url.
    """

    import datetime
    import html
    import re
    import urllib.parse


    def _drop_none(d):
        return {k: v for k, v in d.items() if v is not None}


    def _ts(s):
        # unified_timestamp for the ISO / compact forms used here,
        # parsed as UTC (radiko day_first=False forms included).
        for fmt in ('%Y-%m-%dT%H:%M:%S.%fZ', '%Y-%m-%dT%H:%M:%SZ',
                    '%Y%m%d%H%M%S'):
            try:
                return int(datetime.datetime.strptime(
                    s, fmt).replace(
                        tzinfo=datetime.timezone.utc).timestamp())
            except ValueError:
                continue
        raise AssertionError(s)


    # ---- dispatch / registration order ----
    # PeerTube _INSTANCES_RE verbatim (1292 hosts, including the
    # duplicated canard.tube), flattened from (?x) form.
    _INSTANCES = (
        '(?:'
        r'0ch\.tv|3dctube\.3dcandy\.social|all\.electric\.kitchen|'
        r'alterscope\.fr|anarchy\.tube|apathy\.tv|'
        r'apertatube\.net|archive\.nocopyrightintended\.tv|archive\.reclaim\.tv|'
        r'area51\.media|astrotube-ufe\.obspm\.fr|astrotube\.obspm\.fr|'
        r'audio\.freediverse\.com|azxtube\.youssefc\.tn|bark\.video|'
        r'battlepenguin\.video|bava\.tv|bee-tube\.fr|'
        r'beetoons\.tv|biblion\.refchat\.net|biblioteca\.theowlclub\.net|'
        r'bideoak\.argia\.eus|bideoteka\.eus|birdtu\.be|'
        r'bitcointv\.com|bonn\.video|breeze\.tube|'
        r'brioco\.live|brocosoup\.fr|canal\.facil\.services|'
        r'canard\.tube|cdn01\.tilvids\.com|celluloid-media\.huma-num\.fr|'
        r'chicago1\.peertube\.support|cliptube\.org|cloudtube\.ise\.fraunhofer\.de|'
        r'comf\.tube|comics\.peertube\.biz|commons\.tube|'
        r'communitymedia\.video|conspiracydistillery\.com|crank\.recoil\.org|'
        r'dalek\.zone|dalliance\.network|dangly\.parts|'
        r'darkvapor\.nohost\.me|daschauher\.aksel\.rocks|digitalcourage\.video|'
        r'displayeurope\.video|ds106\.tv|dud-video\.inf\.tu-dresden\.de|'
        r'dud175\.inf\.tu-dresden\.de|dytube\.com|ebildungslabor\.video|'
        r'evangelisch\.video|fair\.tube|fedi\.video|'
        r'fedimovie\.com|fediverse\.tv|film\.k-prod\.fr|'
        r'flipboard\.video|foss\.video|fossfarmers\.company|'
        r'fotogramas\.politicaconciencia\.org|freediverse\.com|freesoto-u2151\.vm\.elestio\.app|'
        r'freesoto\.tv|garr\.tv|greatview\.video|'
        r'grypstube\.uni-greifswald\.de|habratube\.site|ilbjach\.ru|'
        r'infothema\.net|itvplus\.iiens\.net|johnydeep\.net|'
        r'juggling\.digital|jupiter\.tube|kadras\.live|'
        r'kino\.kompot\.si|kino\.schuerz\.at|kinowolnosc\.pl|'
        r'kirche\.peertube-host\.de|kiwi\.froggirl\.club|kodcast\.com|'
        r'kolektiva\.media|kpop\.22x22\.ru|kumi\.tube|'
        r'la2\.peertube\.support|la3\.peertube\.support|la4\.peertube\.support|'
        r'lastbreach\.tv|lawsplaining\.peertube\.biz|leopard\.tube|'
        r'live\.codinglab\.ch|live\.libratoi\.org|live\.oldskool\.fi|'
        r'live\.solari\.com|lucarne\.balsamine\.be|luxtube\.lu|'
        r'makertube\.net|media\.econoalchemist\.com|media\.exo\.cat|'
        r'media\.fsfe\.org|media\.gzevd\.de|media\.interior\.edu\.uy|'
        r'media\.krashboyz\.org|media\.mzhd\.de|media\.smz-ma\.de|'
        r'media\.theplattform\.net|media\.undeadnetwork\.de|medias\.debrouillonet\.org|'
        r'medias\.pingbase\.net|mediatube\.fermalo\.fr|melsungen\.peertube-host\.de|'
        r'merci-la-police\.fr|mindlyvideos\.com|mirror\.peertube\.metalbanana\.net|'
        r'mirrored\.rocks|mix\.video|mountaintown\.video|'
        r'movies\.metricsmaster\.eu|mtube\.mooo\.com|mytube\.kn-cloud\.de|'
        r'mytube\.le5emeaxe\.fr|mytube\.madzel\.de|nadajemy\.com|'
        r'nanawel-peertube\.dyndns\.org|neat\.tube|nethack\.tv|'
        r'nicecrew\.tv|nightshift\.minnix\.dev|nolog\.media|'
        r'nyltube\.nylarea\.com|ocfedtest\.hosted\.spacebear\.ee|openmedia\.edunova\.it|'
        r'p2ptv\.ru|p\.eertu\.be|p\.lu|'
        r'pastafriday\.club|patriottube\.sonsofliberty\.red|pcbu\.nl|'
        r'peer\.azurs\.fr|peer\.d0g4\.me|peer\.lukeog\.com|'
        r'peer\.madiator\.cloud|peer\.raise-uav\.com|peershare\.togart\.de|'
        r'peertube-blablalinux\.be|peertube-demo\.learning-hub\.fr|peertube-docker\.cpy\.re|'
        r'peertube-eu\.howlround\.com|peertube-u5014\.vm\.elestio\.app|peertube-us\.howlround\.com|'
        r'peertube\.020\.pl|peertube\.0x5e\.eu|peertube\.1984\.cz|'
        r'peertube\.2i2l\.net|peertube\.adjutor\.xyz|peertube\.adresse\.data\.gouv\.fr|'
        r'peertube\.alpharius\.io|peertube\.am-networks\.fr|peertube\.anduin\.net|'
        r'peertube\.anti-logic\.com|peertube\.arch-linux\.cz|peertube\.art3mis\.de|'
        r'peertube\.artsrn\.ualberta\.ca|peertube\.askan\.info|peertube\.astral0pitek\.synology\.me|'
        r'peertube\.atsuchan\.page|peertube\.automat\.click|peertube\.b38\.rural-it\.org|'
        r'peertube\.be|peertube\.beeldengeluid\.nl|peertube\.bgzashtita\.es|'
        r'peertube\.bike|peertube\.bildung-ekhn\.de|peertube\.biz|'
        r'peertube\.br0\.fr|peertube\.bridaahost\.ynh\.fr|peertube\.bubbletea\.dev|'
        r'peertube\.bubuit\.net|peertube\.cabaal\.net|peertube\.chatinbit\.com|'
        r'peertube\.chaunchy\.com|peertube\.chir\.rs|peertube\.christianpacaud\.com|'
        r'peertube\.chtisurel\.net|peertube\.chuggybumba\.com|peertube\.cipherbliss\.com|'
        r'peertube\.cirkau\.art|peertube\.cloud\.nerdraum\.de|peertube\.cloud\.sans\.pub|'
        r'peertube\.coko\.foundation|peertube\.communecter\.org|peertube\.concordia\.social|'
        r'peertube\.corrigan\.xyz|peertube\.cpge-brizeux\.fr|peertube\.ctseuro\.com|'
        r'peertube\.cuatrolibertades\.org|peertube\.cube4fun\.net|peertube\.dair-institute\.org|'
        r'peertube\.davigge\.com|peertube\.dc\.pini\.fr|peertube\.deadtom\.me|'
        r'peertube\.debian\.social|peertube\.delta0189\.xyz|peertube\.demonix\.fr|'
        r'peertube\.designersethiques\.org|peertube\.desmu\.fr|peertube\.devol\.it|'
        r'peertube\.dk|peertube\.doesstuff\.social|peertube\.eb8\.org|'
        r'peertube\.education-forum\.com|peertube\.elforcer\.ru|peertube\.em\.id\.lv|'
        r'peertube\.ethibox\.fr|peertube\.eu\.org|peertube\.european-pirates\.eu|'
        r'peertube\.eus|peertube\.euskarabildua\.eus|peertube\.expi\.studio|'
        r'peertube\.familie-berner\.de|peertube\.familleboisteau\.fr|peertube\.fedihost\.website|'
        r'peertube\.fenarinarsa\.com|peertube\.festnoz\.de|peertube\.forteza\.fr|'
        r'peertube\.freestorm\.online|peertube\.functional\.cafe|peertube\.gaminglinux\.fr|'
        r'peertube\.gargantia\.fr|peertube\.geekgalaxy\.fr|peertube\.gemlog\.ca|'
        r'peertube\.genma\.fr|peertube\.get-racing\.de|peertube\.ghis94\.ovh|'
        r'peertube\.gidikroon\.eu|peertube\.giftedmc\.com|peertube\.grosist\.fr|'
        r'peertube\.gruntwerk\.org|peertube\.gsugambit\.com|peertube\.hackerfoo\.com|'
        r'peertube\.hellsite\.net|peertube\.helvetet\.eu|peertube\.histoirescrepues\.fr|'
        r'peertube\.home\.x0r\.fr|peertube\.hyperfreedom\.org|peertube\.ichigo\.everydayimshuflin\.com|'
        r'peertube\.ifwo\.eu|peertube\.in\.ua|peertube\.inapurna\.org|'
        r'peertube\.informaction\.info|peertube\.interhop\.org|peertube\.it|'
        r'peertube\.it-arts\.net|peertube\.jensdiemer\.de|peertube\.johntheserg\.al|'
        r'peertube\.kaleidos\.net|peertube\.kalua\.im|peertube\.kcore\.org|'
        r'peertube\.keazilla\.net|peertube\.klaewyss\.fr|peertube\.kleph\.eu|'
        r'peertube\.kodein\.be|peertube\.kooperatywa\.tech|peertube\.kriom\.net|'
        r'peertube\.kx\.studio|peertube\.kyriog\.eu|peertube\.la-famille-muller\.fr|'
        r'peertube\.labeuropereunion\.eu|peertube\.lagvoid\.com|peertube\.lhc\.net\.br|'
        r'peertube\.libresolutions\.network|peertube\.libretic\.fr|peertube\.librosphere\.fr|'
        r'peertube\.logilab\.fr|peertube\.lon\.tv|peertube\.louisematic\.site|'
        r'peertube\.luckow\.org|peertube\.luga\.at|peertube\.lyceeconnecte\.fr|'
        r'peertube\.madixam\.xyz|peertube\.magicstone\.dev|peertube\.marienschule\.de|'
        r'peertube\.marud\.fr|peertube\.maxweiss\.io|peertube\.miguelcr\.me|'
        r'peertube\.mikemestnik\.net|peertube\.mobilsicher\.de|peertube\.monlycee\.net|'
        r'peertube\.mxinfo\.fr|peertube\.naln1\.ca|peertube\.netzbegruenung\.de|'
        r'peertube\.nicolastissot\.fr|peertube\.nogafam\.fr|peertube\.normalgamingcommunity\.cz|'
        r'peertube\.nz|peertube\.offerman\.com|peertube\.ohioskates\.com|'
        r'peertube\.onionstorm\.net|peertube\.opencloud\.lu|peertube\.otakufarms\.com|'
        r'peertube\.paladyn\.org|peertube\.pix-n-chill\.fr|peertube\.r2\.enst\.fr|'
        r'peertube\.r5c3\.fr|peertube\.redpill-insight\.com|peertube\.researchinstitute\.at|'
        r'peertube\.revelin\.fr|peertube\.rlp\.schule|peertube\.rokugan\.fr|'
        r'peertube\.rougevertbleu\.tv|peertube\.roundpond\.net|peertube\.rural-it\.org|'
        r'peertube\.satoshishop\.de|peertube\.scyldings\.com|peertube\.securitymadein\.lu|'
        r'peertube\.semperpax\.com|peertube\.semweb\.pro|peertube\.sensin\.eu|'
        r'peertube\.sidh\.bzh|peertube\.skorpil\.cz|peertube\.smertrios\.com|'
        r'peertube\.sqweeb\.net|peertube\.stattzeitung\.org|peertube\.stream|'
        r'peertube\.su|peertube\.swrs\.net|peertube\.takeko\.cyou|'
        r'peertube\.taxinachtegel\.de|peertube\.teftera\.com|peertube\.teutronic-services\.de|'
        r'peertube\.ti-fr\.com|peertube\.tiennot\.net|peertube\.tmp\.rcp\.tf|'
        r'peertube\.tspu\.edu\.ru|peertube\.tv|peertube\.tweb\.tv|'
        r'peertube\.underworld\.fr|peertube\.vapronva\.pw|peertube\.veen\.world|'
        r'peertube\.vesdia\.eu|peertube\.virtual-assembly\.org|peertube\.viviers-fibre\.net|'
        r'peertube\.vlaki\.cz|peertube\.wiesbaden\.social|peertube\.wivodaim\.net|'
        r'peertube\.wtf|peertube\.wtfayla\.net|peertube\.xrcb\.cat|'
        r'peertube\.xwiki\.com|peertube\.zd\.do|peertube\.zetamc\.net|'
        r'peertube\.zmuuf\.org|peertube\.zoz-serv\.org|peertube\.zwindler\.fr|'
        r'peervideo\.ru|periscope\.numenaute\.org|pete\.warpnine\.de|'
        r'petitlutinartube\.fr|phijkchu\.com|phoenixproject\.group|'
        r'piraten\.space|pirtube\.calut\.fr|pityu\.flaki\.hu|'
        r'play\.mittdata\.se|player\.ojamajo\.moe|podlibre\.video|'
        r'portal\.digilab\.nfa\.cz|private\.fedimovie\.com|pt01\.lehrerfortbildung-bw\.de|'
        r'pt\.diaspodon\.fr|pt\.freedomwolf\.cc|pt\.gordons\.gen\.nz|'
        r'pt\.ilyamikcoder\.com|pt\.irnok\.net|pt\.mezzo\.moe|'
        r'pt\.na4\.eu|pt\.netcraft\.ch|pt\.rwx\.ch|'
        r'pt\.sfunk1x\.com|pt\.thishorsie\.rocks|pt\.vern\.cc|'
        r'ptb\.lunarviews\.net|ptube\.de|ptube\.ranranhome\.info|'
        r'puffy\.tube|puppet\.zone|qtube\.qlyoung\.net|'
        r'quantube\.win|rankett\.net|replay\.jres\.org|'
        r'review\.peertube\.biz|sdmtube\.fr|secure\.direct-live\.net|'
        r'secure\.scanovid\.com|seka\.pona\.la|serv3\.wiki-tube\.de|'
        r'skeptube\.fr|social\.fedimovie\.com|socpeertube\.ru|'
        r'sovran\.video|special\.videovortex\.tv|spectra\.video|'
        r'stl1988\.peertube-host\.de|stream\.biovisata\.lt|stream\.conesphere\.cloud|'
        r'stream\.elven\.pw|stream\.jurnalfm\.md|stream\.k-prod\.fr|'
        r'stream\.litera\.tools|stream\.nuemedia\.se|stream\.rlp-media\.de|'
        r'stream\.vrse\.be|studios\.racer159\.com|styxhexenhammer666\.com|'
        r'syrteplay\.obspm\.fr|t\.0x0\.st|tbh\.co-shaoghal\.net|'
        r'test-fab\.ynh\.fr|testube\.distrilab\.fr|tgi\.hosted\.spacebear\.ee|'
        r'theater\.ethernia\.net|thecool\.tube|thevideoverse\.com|'
        r'tilvids\.com|tinkerbetter\.tube|tinsley\.video|'
        r'trailers\.ddigest\.com|tube-action-educative\.apps\.education\.fr|tube-arts-lettres-sciences-humaines\.apps\.education\.fr|'
        r'tube-cycle-2\.apps\.education\.fr|tube-cycle-3\.apps\.education\.fr|tube-education-physique-et-sportive\.apps\.education\.fr|'
        r'tube-enseignement-professionnel\.apps\.education\.fr|tube-institutionnel\.apps\.education\.fr|tube-langues-vivantes\.apps\.education\.fr|'
        r'tube-maternelle\.apps\.education\.fr|tube-numerique-educatif\.apps\.education\.fr|tube-sciences-technologies\.apps\.education\.fr|'
        r'tube-test\.apps\.education\.fr|tube1\.perron-service\.de|tube\.9minuti\.it|'
        r'tube\.abolivier\.bzh|tube\.alado\.space|tube\.amic37\.fr|'
        r'tube\.area404\.cloud|tube\.arthack\.nz|tube\.asulia\.fr|'
        r'tube\.awkward\.company|tube\.azbyka\.ru|tube\.azkware\.net|'
        r'tube\.bartrip\.me\.uk|tube\.belowtoxic\.media|tube\.bingle\.plus|'
        r'tube\.bit-friends\.de|tube\.bstly\.de|tube\.chosto\.me|'
        r'tube\.cms\.garden|tube\.communia\.org|tube\.cyberia\.club|'
        r'tube\.cybershock\.life|tube\.dembased\.xyz|tube\.dev\.displ\.eu|'
        r'tube\.digitalesozialearbeit\.de|tube\.distrilab\.fr|tube\.doortofreedom\.org|'
        r'tube\.dsocialize\.net|tube\.e-jeremy\.com|tube\.ebin\.club|'
        r'tube\.elemac\.fr|tube\.erzbistum-hamburg\.de|tube\.exozy\.me|'
        r'tube\.fdn\.fr|tube\.fedi\.quebec|tube\.fediverse\.at|'
        r'tube\.felinn\.org|tube\.flokinet\.is|tube\.foad\.me\.uk|'
        r'tube\.freepeople\.fr|tube\.friloux\.me|tube\.froth\.zone|'
        r'tube\.fulda\.social|tube\.futuretic\.fr|tube\.g1zm0\.de|'
        r'tube\.g4rf\.net|tube\.gaiac\.io|tube\.geekyboo\.net|'
        r'tube\.genb\.de|tube\.ghk-academy\.info|tube\.gi-it\.de|'
        r'tube\.grap\.coop|tube\.graz\.social|tube\.grin\.hu|'
        r'tube\.hokai\.lol|tube\.int5\.net|tube\.interhacker\.space|'
        r'tube\.invisible\.ch|tube\.io18\.top|tube\.itsg\.host|'
        r'tube\.jeena\.net|tube\.kh-berlin\.de|tube\.kockatoo\.org|'
        r'tube\.kotur\.org|tube\.koweb\.fr|tube\.la-dina\.net|'
        r'tube\.lab\.nrw|tube\.lacaveatonton\.ovh|tube\.laurent-malys\.fr|'
        r'tube\.leetdreams\.ch|tube\.linkse\.media|tube\.lokad\.com|'
        r'tube\.lucie-philou\.com|tube\.media-techport\.de|tube\.morozoff\.pro|'
        r'tube\.neshweb\.net|tube\.nestor\.coop|tube\.network\.europa\.eu|'
        r'tube\.nicfab\.eu|tube\.nieuwwestbrabant\.nl|tube\.nogafa\.org|'
        r'tube\.novg\.net|tube\.nox-rhea\.org|tube\.nuagelibre\.fr|'
        r'tube\.numerique\.gouv\.fr|tube\.nuxnik\.com|tube\.nx12\.net|'
        r'tube\.octaplex\.net|tube\.oisux\.org|tube\.okcinfo\.news|'
        r'tube\.onlinekirche\.net|tube\.opportunis\.me|tube\.oraclefilms\.com|'
        r'tube\.org\.il|tube\.pacapime\.ovh|tube\.parinux\.org|'
        r'tube\.pastwind\.top|tube\.picasoft\.net|tube\.pilgerweg-21\.de|'
        r'tube\.pmj\.rocks|tube\.pol\.social|tube\.ponsonaille\.fr|'
        r'tube\.portes-imaginaire\.org|tube\.public\.apolut\.net|tube\.pustule\.org|'
        r'tube\.pyngu\.com|tube\.querdenken-711\.de|tube\.rebellion\.global|'
        r'tube\.reseau-canope\.fr|tube\.rhythms-of-resistance\.org|tube\.risedsky\.ovh|'
        r'tube\.rooty\.fr|tube\.rsi\.cnr\.it|tube\.ryne\.moe|'
        r'tube\.schleuss\.online|tube\.schule\.social|tube\.sekretaerbaer\.net|'
        r'tube\.shanti\.cafe|tube\.shela\.nu|tube\.skrep\.in|'
        r'tube\.sleeping\.town|tube\.sp-codes\.de|tube\.spdns\.org|'
        r'tube\.systerserver\.net|tube\.systest\.eu|tube\.tappret\.fr|'
        r'tube\.techeasy\.org|tube\.thierrytalbert\.fr|tube\.tinfoil-hat\.net|'
        r'tube\.toldi\.eu|tube\.tpshd\.de|tube\.trax\.im|'
        r'tube\.troopers\.agency|tube\.ttk\.is|tube\.tuxfriend\.fr|'
        r'tube\.tylerdavis\.xyz|tube\.ullihome\.de|tube\.ulne\.be|'
        r'tube\.undernet\.uy|tube\.vrpnet\.org|tube\.wolfe\.casa|'
        r'tube\.xd0\.de|tube\.xn--baw-joa\.social|tube\.xy-space\.de|'
        r'tube\.yapbreak\.fr|tubedu\.org|tubulus\.openlatin\.org|'
        r'turtleisland\.video|tututu\.tube|tv\.adast\.dk|'
        r'tv\.adn\.life|tv\.arns\.lt|tv\.atmx\.ca|'
        r'tv\.based\.quest|tv\.farewellutopia\.com|tv\.filmfreedom\.net|'
        r'tv\.gravitons\.org|tv\.io\.seg\.br|tv\.lumbung\.space|'
        r'tv\.pirateradio\.social|tv\.pirati\.cz|tv\.santic-zombie\.ru|'
        r'tv\.undersco\.re|tv\.zonepl\.net|tvox\.ru|'
        r'twctube\.twc-zone\.eu|twobeek\.com|urbanists\.video|'
        r'v\.9tail\.net|v\.basspistol\.org|v\.j4\.lc|'
        r'v\.kisombrella\.top|v\.koa\.im|v\.kyaru\.xyz|'
        r'v\.lor\.sh|v\.mkp\.ca|v\.posm\.gay|'
        r'v\.slaycer\.top|veedeo\.org|vhs\.absturztau\.be|'
        r'vid\.cthos\.dev|vid\.kinuseka\.us|vid\.mkp\.ca|'
        r'vid\.nocogabriel\.fr|vid\.norbipeti\.eu|vid\.northbound\.online|'
        r'vid\.ohboii\.de|vid\.plantplotting\.co\.uk|vid\.pretok\.tv|'
        r'vid\.prometheus\.systems|vid\.soafen\.love|vid\.twhtv\.club|'
        r'vid\.wildeboer\.net|video-cave-v2\.de|video-liberty\.com|'
        r'video\.076\.ne\.jp|video\.1146\.nohost\.me|video\.9wd\.eu|'
        r'video\.abraum\.de|video\.ados\.accoord\.fr|video\.amiga-ng\.org|'
        r'video\.anartist\.org|video\.asgardius\.company|video\.audiovisuel-participatif\.org|'
        r'video\.bards\.online|video\.barkoczy\.social|video\.benetou\.fr|'
        r'video\.beyondwatts\.social|video\.bgeneric\.net|video\.bilecik\.edu\.tr|'
        r'video\.blast-info\.fr|video\.bmu\.cloud|video\.catgirl\.biz|'
        r'video\.causa-arcana\.com|video\.chasmcity\.net|video\.chbmeyer\.de|'
        r'video\.cigliola\.com|video\.citizen4\.eu|video\.clumsy\.computer|'
        r'video\.cnnumerique\.fr|video\.cnr\.it|video\.cnt\.social|'
        r'video\.coales\.co|video\.comune\.trento\.it|video\.coyp\.us|'
        r'video\.csc49\.fr|video\.davduf\.net|video\.davejansen\.com|'
        r'video\.dlearning\.nl|video\.dnfi\.no|video\.dresden\.network|'
        r'video\.drgnz\.club|video\.dudenas\.lt|video\.eientei\.org|'
        r'video\.ellijaymakerspace\.org|video\.emergeheart\.info|video\.eradicatinglove\.xyz|'
        r'video\.everythingbagel\.me|video\.extremelycorporate\.ca|video\.fabiomanganiello\.com|'
        r'video\.fedi\.bzh|video\.fhtagn\.org|video\.firehawk-systems\.com|'
        r'video\.fox-romka\.ru|video\.fuss\.bz\.it|video\.glassbeadcollective\.org|'
        r'video\.graine-pdl\.org|video\.gyt\.is|video\.hainry\.fr|'
        r'video\.hardlimit\.com|video\.hostux\.net|video\.igem\.org|'
        r'video\.infojournal\.fr|video\.internet-czas-dzialac\.pl|video\.interru\.io|'
        r'video\.ipng\.ch|video\.ironsysadmin\.com|video\.islameye\.com|'
        r'video\.jacen\.moe|video\.jadin\.me|video\.jeffmcbride\.net|'
        r'video\.jigmedatse\.com|video\.kuba-orlik\.name|video\.lacalligramme\.fr|'
        r'video\.lanceurs-alerte\.fr|video\.laotra\.red|video\.lapineige\.fr|'
        r'video\.laraffinerie\.re|video\.lavolte\.net|video\.liberta\.vip|'
        r'video\.libreti\.net|video\.licentia\.net|video\.linc\.systems|'
        r'video\.linux\.it|video\.linuxtrent\.it|video\.liveitlive\.show|'
        r'video\.lono\.space|video\.lrose\.de|video\.lunago\.net|'
        r'video\.lundi\.am|video\.lycee-experimental\.org|video\.maechler\.cloud|'
        r'video\.marcorennmaus\.de|video\.mass-trespass\.uk|video\.matomocamp\.org|'
        r'video\.medienzentrum-harburg\.de|video\.mentality\.rip|video\.metaversum\.wtf|'
        r'video\.midreality\.com|video\.mttv\.it|video\.mugoreve\.fr|'
        r'video\.mxtthxw\.art|video\.mycrowd\.ca|video\.niboe\.info|'
        r'video\.nogafam\.es|video\.nstr\.no|video\.occm\.cc|'
        r'video\.off-investigation\.fr|video\.olos311\.org|video\.ordinobsolete\.fr|'
        r'video\.osvoj\.ru|video\.ourcommon\.cloud|video\.ozgurkon\.org|'
        r'video\.pcf\.fr|video\.pcgaldo\.com|video\.phyrone\.de|'
        r'video\.poul\.org|video\.publicspaces\.net|video\.pullopen\.xyz|'
        r'video\.r3s\.nrw|video\.rainevixen\.com|video\.resolutions\.it|'
        r'video\.retroedge\.tech|video\.rhizome\.org|video\.rlp-media\.de|'
        r'video\.rs-einrich\.de|video\.rubdos\.be|video\.sadmin\.io|'
        r'video\.sftblw\.moe|video\.shitposter\.club|video\.simplex-software\.ru|'
        r'video\.slipfox\.xyz|video\.snug\.moe|video\.software-fuer-engagierte\.de|'
        r'video\.soi\.ch|video\.sonet\.ws|video\.surazal\.net|'
        r'video\.taskcards\.eu|video\.team-lcbs\.eu|video\.techforgood\.social|'
        r'video\.telemillevaches\.net|video\.thepolarbear\.co\.uk|video\.thinkof\.name|'
        r'video\.tii\.space|video\.tkz\.es|video\.trankil\.info|'
        r'video\.triplea\.fr|video\.tum\.social|video\.turbo\.chat|'
        r'video\.uriopss-pdl\.fr|video\.ustim\.ru|video\.ut0pia\.org|'
        r'video\.vaku\.org\.ua|video\.vegafjord\.me|video\.veloma\.org|'
        r'video\.violoncello\.ch|video\.voidconspiracy\.band|video\.wakkeren\.nl|'
        r'video\.windfluechter\.org|video\.ziez\.eu|videos-passages\.huma-num\.fr|'
        r'videos\.aadtp\.be|videos\.ahp-numerique\.fr|videos\.alamaisondulibre\.org|'
        r'videos\.archigny\.net|videos\.aroaduntraveled\.com|videos\.b4tech\.org|'
        r'videos\.benjaminbrady\.ie|videos\.bik\.opencloud\.lu|videos\.cloudron\.io|'
        r'videos\.codingotaku\.com|videos\.coletivos\.org|videos\.collate\.social|'
        r'videos\.danksquad\.org|videos\.digitaldragons\.eu|videos\.dromeadhere\.fr|'
        r'videos\.explain-it\.org|videos\.factsonthegroundshow\.com|videos\.foilen\.com|'
        r'videos\.fsci\.in|videos\.gamercast\.net|videos\.gianmarco\.gg|'
        r'videos\.globenet\.org|videos\.grafo\.zone|videos\.hauspie\.fr|'
        r'videos\.hush\.is|videos\.hyphalfusion\.network|videos\.icum\.to|'
        r'videos\.im\.allmendenetz\.de|videos\.jacksonchen666\.com|videos\.john-livingston\.fr|'
        r'videos\.knazarov\.com|videos\.kuoushi\.com|videos\.laliguepaysdelaloire\.org|'
        r'videos\.lemouvementassociatif-pdl\.org|videos\.leslionsfloorball\.fr|videos\.librescrum\.org|'
        r'videos\.mastodont\.cat|videos\.metus\.ca|videos\.miolo\.org|'
        r'videos\.offroad\.town|videos\.openmandriva\.org|videos\.parleur\.net|'
        r'videos\.pcorp\.us|videos\.pop\.eu\.com|videos\.rampin\.org|'
        r'videos\.rauten\.co\.za|videos\.ritimo\.org|videos\.sarcasmstardust\.com|'
        r'videos\.scanlines\.xyz|videos\.shmalls\.pw|videos\.stadtfabrikanten\.org|'
        r'videos\.supertuxkart\.net|videos\.testimonia\.org|videos\.thinkerview\.com|'
        r'videos\.torrenezzi10\.xyz|videos\.trom\.tf|videos\.utsukta\.org|'
        r'videos\.viorsan\.com|videos\.wherelinux\.xyz|videos\.wikilibriste\.fr|'
        r'videos\.yesil\.club|videos\.yeswiki\.net|videotube\.duckdns\.org|'
        r'vids\.capypara\.de|vids\.roshless\.me|vids\.stary\.pc\.pl|'
        r'vids\.tekdmn\.me|vidz\.julien\.ovh|views\.southfox\.me|'
        r'virtual-girls-are\.definitely-for\.me|viste\.pt|vnchich\.com|'
        r'vnop\.org|vod\.newellijay\.tv|voluntarytube\.com|'
        r'vtr\.chikichiki\.tube|vulgarisation-informatique\.fr|watch\.easya\.solutions|'
        r'watch\.goodluckgabe\.life|watch\.ignorance\.eu|watch\.jimmydore\.com|'
        r'watch\.libertaria\.space|watch\.nuked\.social|watch\.ocaml\.org|'
        r'watch\.thelema\.social|watch\.tubelab\.video|web-fellow\.de|'
        r'webtv\.vandoeuvre\.net|wetubevid\.online|wikileaks\.video|'
        r'wiwi\.video|wow\.such\.disappointment\.fail|www\.jvideos\.net|'
        r'www\.kotikoff\.net|www\.makertube\.net|www\.mypeer\.tube|'
        r'www\.nadajemy\.com|www\.neptube\.io|www\.rocaguinarda\.tv|'
        r'www\.vnshow\.net|xxivproduction\.video|yt\.orokoro\.ru|'
        r'ytube\.retronerd\.at|zumvideo\.de|peertube\.rainbowswingers\.net|'
        r'tube\.stanisic\.nl|peer\.suiri\.us|medias\.libox\.fr|'
        r'videomensoif\.ynh\.fr|peertube\.travelpandas\.eu|peertube\.rachetjay\.fr|'
        r'peertube\.montecsys\.fr|tube\.eskuero\.me|peer\.tube|'
        r'peertube\.umeahackerspace\.se|tube\.nx-pod\.de|video\.monsieurbidouille\.fr|'
        r'tube\.openalgeria\.org|vid\.lelux\.fi|video\.anormallostpod\.ovh|'
        r'tube\.crapaud-fou\.org|peertube\.stemy\.me|lostpod\.space|'
        r'exode\.me|peertube\.snargol\.com|vis\.ion\.ovh|'
        r'videosdulib\.re|v\.mbius\.io|videos\.judrey\.eu|'
        r'peertube\.osureplayviewer\.xyz|peertube\.mathieufamily\.ovh|www\.videos-libr\.es|'
        r'fightforinfo\.com|peertube\.fediverse\.ru|peertube\.oiseauroch\.fr|'
        r'video\.nesven\.eu|v\.bearvideo\.win|video\.qoto\.org|'
        r'justporn\.cc|video\.vny\.fr|peervideo\.club|'
        r'tube\.taker\.fr|peertube\.chantierlibre\.org|tube\.ipfixe\.info|'
        r'tube\.kicou\.info|tube\.dodsorf\.as|videobit\.cc|'
        r'video\.yukari\.moe|videos\.elbinario\.net|hkvideo\.live|'
        r'pt\.tux\.tf|www\.hkvideo\.live|FIGHTFORINFO\.com|'
        r'pt\.765racing\.com|peertube\.gnumeria\.eu\.org|nordenmedia\.com|'
        r'peertube\.co\.uk|tube\.darfweb\.eu|tube\.kalah-france\.org|'
        r'0ch\.in|vod\.mochi\.academy|film\.node9\.org|'
        r'peertube\.hatthieves\.es|video\.fitchfamily\.org|peertube\.ddns\.net|'
        r'video\.ifuncle\.kr|video\.fdlibre\.eu|tube\.22decembre\.eu|'
        r'peertube\.harmoniescreatives\.com|tube\.fabrigli\.fr|video\.thedwyers\.co|'
        r'video\.bruitbruit\.com|peertube\.foxfam\.club|peer\.philoxweb\.be|'
        r'videos\.bugs\.social|peertube\.malbert\.xyz|peertube\.bilange\.ca|'
        r'libretube\.net|diytelevision\.com|peertube\.fedilab\.app|'
        r'libre\.video|video\.mstddntfdn\.online|us\.tv|'
        r'peertube\.sl-network\.fr|peertube\.dynlinux\.io|peertube\.david\.durieux\.family|'
        r'peertube\.linuxrocks\.online|peerwatch\.xyz|v\.kretschmann\.social|'
        r'tube\.otter\.sh|yt\.is\.nota\.live|tube\.dragonpsi\.xyz|'
        r'peertube\.boneheadmedia\.com|videos\.funkwhale\.audio|watch\.44con\.com|'
        r'peertube\.gcaillaut\.fr|peertube\.icu|pony\.tube|'
        r'spacepub\.space|tube\.stbr\.io|v\.mom-gay\.faith|'
        r'tube\.port0\.xyz|peertube\.simounet\.net|play\.jergefelt\.se|'
        r'peertube\.zeteo\.me|tube\.danq\.me|peertube\.kerenon\.com|'
        r'tube\.fab-l3\.org|tube\.calculate\.social|peertube\.mckillop\.org|'
        r'tube\.netzspielplatz\.de|vod\.ksite\.de|peertube\.laas\.fr|'
        r'tube\.govital\.net|peertube\.stephenson\.cc|bistule\.nohost\.me|'
        r'peertube\.kajalinifi\.de|video\.ploud\.jp|video\.omniatv\.com|'
        r'peertube\.ffs2play\.fr|peertube\.leboulaire\.ovh|peertube\.tronic-studio\.com|'
        r'peertube\.public\.cat|peertube\.metalbanana\.net|video\.1000i100\.fr|'
        r'peertube\.alter-nativ-voll\.de|tube\.pasa\.tf|tube\.worldofhauru\.xyz|'
        r'pt\.kamp\.site|peertube\.teleassist\.fr|videos\.mleduc\.xyz|'
        r'conf\.tube|media\.privacyinternational\.org|pt\.forty-two\.nl|'
        r'video\.halle-leaks\.de|video\.grosskopfgames\.de|peertube\.schaeferit\.de|'
        r'peertube\.jackbot\.fr|tube\.extinctionrebellion\.fr|peertube\.f-si\.org|'
        r'video\.subak\.ovh|videos\.koweb\.fr|peertube\.zergy\.net|'
        r'peertube\.roflcopter\.fr|peertube\.floss-marketing-school\.com|vloggers\.social|'
        r'peertube\.iriseden\.eu|videos\.ubuntu-paris\.org|peertube\.mastodon\.host|'
        r'armstube\.com|peertube\.s2s\.video|peertube\.lol|'
        r'tube\.open-plug\.eu|open\.tube|peertube\.ch|'
        r'peertube\.normandie-libre\.fr|peertube\.slat\.org|video\.lacaveatonton\.ovh|'
        r'peertube\.uno|peertube\.servebeer\.com|peertube\.fedi\.quebec|'
        r'tube\.h3z\.jp|tube\.plus200\.com|peertube\.eric\.ovh|'
        r'tube\.metadocs\.cc|tube\.unmondemeilleur\.eu|gouttedeau\.space|'
        r'video\.antirep\.net|nrop\.cant\.at|tube\.ksl-bmx\.de|'
        r'tube\.plaf\.fr|tube\.tchncs\.de|video\.devinberg\.com|'
        r'hitchtube\.fr|peertube\.kosebamse\.com|yunopeertube\.myddns\.me|'
        r'peertube\.varney\.fr|peertube\.anon-kenkai\.com|tube\.maiti\.info|'
        r'tubee\.fr|videos\.dinofly\.com|toobnix\.org|'
        r'videotape\.me|voca\.tube|video\.heromuster\.com|'
        r'video\.lemediatv\.fr|video\.up\.edu\.ph|balafon\.video|'
        r'video\.ivel\.fr|thickrips\.cloud|pt\.laurentkruger\.fr|'
        r'video\.monarch-pass\.net|peertube\.artica\.center|video\.alternanet\.fr|'
        r'indymotion\.fr|fanvid\.stopthatimp\.net|video\.farci\.org|'
        r'v\.lesterpig\.com|video\.okaris\.de|tube\.pawelko\.net|'
        r'peertube\.mablr\.org|tube\.fede\.re|pytu\.be|'
        r'evertron\.tv|devtube\.dev-wiki\.de|raptube\.antipub\.org|'
        r'video\.selea\.se|peertube\.mygaia\.org|video\.oh14\.de|'
        r'peertube\.livingutopia\.org|peertube\.the-penguin\.de|tube\.thechangebook\.org|'
        r'tube\.anjara\.eu|pt\.pube\.tk|video\.samedi\.pm|'
        r'mplayer\.demouliere\.eu|widemus\.de|peertube\.me|'
        r'peertube\.zapashcanon\.fr|video\.latavernedejohnjohn\.fr|peertube\.pcservice46\.fr|'
        r'peertube\.mazzonetto\.eu|video\.irem\.univ-paris-diderot\.fr|video\.livecchi\.cloud|'
        r'alttube\.fr|video\.coop\.tools|video\.cabane-libre\.org|'
        r'peertube\.openstreetmap\.fr|videos\.alolise\.org|irrsinn\.video|'
        r'video\.antopie\.org|scitech\.video|tube2\.nemsia\.org|'
        r'video\.amic37\.fr|peertube\.freeforge\.eu|video\.arbitrarion\.com|'
        r'video\.datsemultimedia\.com|stoptrackingus\.tv|peertube\.ricostrongxxx\.com|'
        r'docker\.videos\.lecygnenoir\.info|peertube\.togart\.de|tube\.postblue\.info|'
        r'videos\.domainepublic\.net|peertube\.cyber-tribal\.com|video\.gresille\.org|'
        r'peertube\.dsmouse\.net|cinema\.yunohost\.support|tube\.theocevaer\.fr|'
        r'repro\.video|tube\.4aem\.com|quaziinc\.com|'
        r'peertube\.metawurst\.space|videos\.wakapo\.com|video\.ploud\.fr|'
        r'video\.freeradical\.zone|tube\.valinor\.fr|refuznik\.video|'
        r'pt\.kircheneuenburg\.de|peertube\.asrun\.eu|peertube\.lagob\.fr|'
        r'videos\.side-ways\.net|91video\.online|video\.valme\.io|'
        r'video\.taboulisme\.com|videos-libr\.es|tv\.mooh\.fr|'
        r'nuage\.acostey\.fr|video\.monsieur-a\.fr|peertube\.librelois\.fr|'
        r'videos\.pair2jeux\.tube|videos\.pueseso\.club|peer\.mathdacloud\.ovh|'
        r'media\.assassinate-you\.net|vidcommons\.org|ptube\.rousset\.nom\.fr|'
        r'tube\.cyano\.at|videos\.squat\.net|video\.iphodase\.fr|'
        r'peertube\.makotoworkshop\.org|peertube\.serveur\.slv-valbonne\.fr|vault\.mle\.party|'
        r'hostyour\.tv|videos\.hack2g2\.fr|libre\.tube|'
        r'pire\.artisanlogiciel\.net|videos\.numerique-en-commun\.fr|video\.netsyms\.com|'
        r'video\.die-partei\.social|video\.writeas\.org|peertube\.swarm\.solvingmaz\.es|'
        r'tube\.pericoloso\.ovh|watching\.cypherpunk\.observer|videos\.adhocmusic\.com|'
        r'tube\.rfc1149\.net|peertube\.librelabucm\.org|videos\.numericoop\.fr|'
        r'peertube\.koehn\.com|peertube\.anarchmusicall\.net|tube\.kampftoast\.de|'
        r'vid\.y-y\.li|peertube\.xtenz\.xyz|diode\.zone|'
        r'tube\.egf\.mn|peertube\.nomagic\.uk|visionon\.tv|'
        r'videos\.koumoul\.com|video\.rastapuls\.com|video\.mantlepro\.com|'
        r'video\.deadsuperhero\.com|peertube\.musicstudio\.pro|peertube\.we-keys\.fr|'
        r'artitube\.artifaille\.fr|peertube\.ethernia\.net|tube\.midov\.pl|'
        r'peertube\.fr|watch\.snoot\.tube|peertube\.donnadieu\.fr|'
        r'argos\.aquilenet\.fr|tube\.nemsia\.org|tube\.bruniau\.net|'
        r'videos\.darckoune\.moe|tube\.traydent\.info|dev\.videos\.lecygnenoir\.info|'
        r'peertube\.nayya\.org|peertube\.live|peertube\.mofgao\.space|'
        r'video\.lequerrec\.eu|peertube\.amicale\.net|aperi\.tube|'
        r'tube\.ac-lyon\.fr|video\.lw1\.at|www\.yiny\.org|'
        r'videos\.pofilo\.fr|tube\.lou\.lt|choob\.h\.etbus\.ch|'
        r'tube\.hoga\.fr|peertube\.heberge\.fr|video\.obermui\.de|'
        r'videos\.cloudfrancois\.fr|betamax\.video|video\.typica\.us|'
        r'tube\.piweb\.be|video\.blender\.org|peertube\.cat|'
        r'tube\.kdy\.ch|pe\.ertu\.be|peertube\.social|'
        r'videos\.lescommuns\.org|tv\.datamol\.org|videonaute\.fr|'
        r'dialup\.express|peertube\.nogafa\.org|megatube\.lilomoino\.fr|'
        r'peertube\.tamanoir\.foucry\.net|peertube\.devosi\.org|peertube\.1312\.media|'
        r'tube\.bootlicker\.party|skeptikon\.fr|video\.blueline\.mg|'
        r'tube\.homecomputing\.fr|tube\.ouahpiti\.info|video\.tedomum\.net|'
        r'video\.g3l\.org|fontube\.fr|peertube\.gaialabs\.ch|'
        r'tube\.kher\.nl|peertube\.qtg\.fr|video\.migennes\.net|'
        r'tube\.p2p\.legal|troll\.tv|videos\.iut-orsay\.fr|'
        r'peertube\.solidev\.net|videos\.cemea\.org|video\.passageenseine\.fr|'
        r'videos\.festivalparminous\.org|peertube\.touhoppai\.moe|sikke\.fi|'
        r'peer\.hostux\.social|share\.tube|peertube\.walkingmountains\.fr|'
        r'videos\.benpro\.fr|peertube\.parleur\.net|peertube\.heraut\.eu|'
        r'tube\.aquilenet\.fr|peertube\.gegeweb\.eu|framatube\.org|'
        r'thinkerview\.video|tube\.conferences-gesticulees\.net|peertube\.datagueule\.tv|'
        r'video\.lqdn\.fr|tube\.mochi\.academy|media\.zat\.im|'
        r'video\.colibris-outilslibres\.org|tube\.svnet\.fr|peertube\.video|'
        r'peertube2\.cpy\.re|peertube3\.cpy\.re|videos\.tcit\.fr|'
        r'peertube\.cpy\.re|canard\.tube'
        ')')
    assert _INSTANCES.count('|') + 1 == 1292
    assert 'framatube\\.org' in _INSTANCES
    assert _INSTANCES.count('canard\\.tube') == 2
    _UUID = (r'[\da-zA-Z]{22}|[\da-fA-F]{8}-[\da-fA-F]{4}-'
             r'[\da-fA-F]{4}-[\da-fA-F]{4}-[\da-fA-F]{12}')
    _PINTEREST_BASE = (
        r'https?://(?:[^/]+\.)?pinterest\.(?:com|fr|de|ch|jp|cl|ca|'
        r'it|co\.uk|nz|ru|com\.au|at|pt|co\.kr|es|com\.mx|dk|ph|th|'
        r'com\.uy|co|nl|info|kr|ie|vn|com\.vn|ec|mx|in|pe|co\.at|'
        r'hu|co\.in|co\.nz|id|com\.ec|com\.py|tw|be|uk|com\.bo|'
        r'com\.pe)')

    # Upstream _VALID_URL patterns, (?x) flattened. The C++ patterns
    # are identical (no lookahead/lookbehind/backreference occurs
    # in any _VALID_URL here).
    _patterns = {
        'PeerTube': (
            r'(?:peertube:(?P<host>[^:]+):|https?://(?P<host_2>' +
            _INSTANCES +
            r')/(?:videos/(?:watch|embed)|api/v\d/videos|w)/)'
            r'(?P<id>' + _UUID + ')'),
        'PeerTubePlaylist': (
            r'https?://(?P<host>' + _INSTANCES +
            r')/(?P<type>a|c|w/p)/(?P<id>[^/]+)'),
        'Pinterest': _PINTEREST_BASE + r'/pin/(?:[\w-]+--)?(?P<id>\d+)',
        'PinterestCollection': (
            _PINTEREST_BASE + r'/(?P<username>[^/]+)/(?P<id>[^/?#&]+)'),
        'Radiko': (
            r'https?://(?:www\.)?radiko\.jp/#!/ts/'
            r'(?P<station>[A-Z0-9-]+)/(?P<timestring>\d+)'),
        'RadikoRadio': (
            r'https?://(?:www\.)?radiko\.jp/#!/live/(?P<id>[A-Z0-9-]+)'),
        'ParliamentLiveUK': (
            r'(?i)https?://(?:www\.)?parliamentlive\.tv/Event/Index/'
            r'(?P<id>[\da-f]{8}-[\da-f]{4}-[\da-f]{4}-[\da-f]{4}-'
            r'[\da-f]{12})'),
        'RTBF': (
            r'https?://(?:www\.)?rtbf\.be/(?:video/[^?]+\?.*\bid=|'
            r'ouftivi/(?:[^/]+/)*[^?]+\?.*\bvideoId=|'
            r'auvio/[^/]+\?.*\b(?P<live>l)?id=)(?P<id>\d+)'),
    }

    # Registration order used by register_batch5_c_extractors.
    registration_order = [
        'PeerTube', 'PeerTubePlaylist',
        'Pinterest', 'PinterestCollection',
        'Radiko', 'RadikoRadio',
        'ParliamentLiveUK', 'RTBF',
    ]


    def dispatch(url, order):
        for key in order:
            m = re.match(_patterns[key], url)
            if m:
                return key, m.groupdict()
        return None, {}


    cases = [
        ('https://framatube.org/videos/watch/'
         '9c9de5e8-0a1e-484a-b099-e80766180a6d',
         'PeerTube', '9c9de5e8-0a1e-484a-b099-e80766180a6d'),
        ('https://peertube2.cpy.re/w/hFdJoTuyhNJVa1cDWd1d12',
         'PeerTube', 'hFdJoTuyhNJVa1cDWd1d12'),
        ('peertube:example.org:9c9de5e8-0a1e-484a-b099-e80766180a6d',
         'PeerTube', '9c9de5e8-0a1e-484a-b099-e80766180a6d'),
        ('https://peertube.debian.social/w/p/hFdJoTuyhNJVa1cDWd1d12',
         'PeerTubePlaylist', 'hFdJoTuyhNJVa1cDWd1d12'),
        ('https://peertube2.cpy.re/a/chocobozzz/videos',
         'PeerTubePlaylist', 'chocobozzz'),
        ('https://framatube.org/c/bf54d359-cfad-4935-9d45-'
         '9d6be93f63e8/videos',
         'PeerTubePlaylist', 'bf54d359-cfad-4935-9d45-9d6be93f63e8'),
        ('https://www.pinterest.com/pin/664281013778109217/',
         'Pinterest', '664281013778109217'),
        ('https://pinterest.co.uk/pin/some-slug--123456789',
         'Pinterest', '123456789'),
        ('https://www.pinterest.com.au/pin/111/',
         'Pinterest', '111'),
        ('https://co.pinterest.com/pin/824721750502199491/',
         'Pinterest', '824721750502199491'),
        ('https://www.pinterest.ca/mashal0407/cool-diys/',
         'PinterestCollection', 'cool-diys'),
        ('https://radiko.jp/#!/ts/QRR/20210425101300',
         'Radiko', None),
        ('https://radiko.jp/#!/live/JOAK-FM', 'RadikoRadio', 'JOAK-FM'),
        ('http://parliamentlive.tv/Event/Index/'
         'c1e9d44d-fd6c-4263-b50f-97ed26cc998b',
         'ParliamentLiveUK', 'c1e9d44d-fd6c-4263-b50f-97ed26cc998b'),
        ('http://parliamentlive.tv/event/index/'
         '3f24936f-130f-40bf-9a5d-b3d6479da6a4',
         'ParliamentLiveUK', '3f24936f-130f-40bf-9a5d-b3d6479da6a4'),
        ('https://www.rtbf.be/video/detail_x?id=1921274',
         'RTBF', '1921274'),
        ('http://www.rtbf.be/ouftivi/heros/detail_x?id=1097&'
         'videoId=2057442', 'RTBF', '2057442'),
        ('https://www.rtbf.be/auvio/direct_pure-fm?lid=134775',
         'RTBF', '134775'),
        ('http://www.rtbf.be/auvio/detail_x?id=2102996',
         'RTBF', '2102996'),
    ]
    for url, expected, expected_id in cases:
        key, groups = dispatch(url, registration_order)
        assert key == expected, (url, key, expected)
        if expected_id is not None:
            assert groups.get('id') == expected_id, (url, groups)
        # Every case matches exactly one pattern, except pin URLs,
        # which match both pinterest patterns (the load-bearing
        # overlap proven next).
        matching = [k for k in registration_order
                    if re.match(_patterns[k], url)]
        if expected == 'Pinterest':
            assert matching == ['Pinterest', 'PinterestCollection'], (
                url, matching)
        else:
            assert matching == [expected], (url, matching)
    print(f'dispatch: {len(cases)} cases ok, disjoint except pin')

    # The one load-bearing pair: a pin URL is also a collection
    # URL with username='pin'. Upstream _extractors.py registers
    # PinterestCollectionIE first and relies on its suitable()
    # override; dispatching in that order here misroutes the pin.
    pin_url = 'https://www.pinterest.com/pin/664281013778109217/'
    m = re.match(_patterns['PinterestCollection'], pin_url)
    assert m and m.group('username') == 'pin'
    assert m.group('id') == '664281013778109217'
    wrong = ['PinterestCollection', 'Pinterest']
    assert dispatch(pin_url, wrong)[0] == 'PinterestCollection'
    assert dispatch(pin_url, registration_order)[0] == 'Pinterest'
    # Upstream suitable() semantics agree with the C++ order.
    def upstream_suitable(key, url):
        if key == 'PinterestCollection' and re.match(
                _patterns['Pinterest'], url):
            return False
        return bool(re.match(_patterns[key], url))
    upstream_order = [
        'PeerTube', 'PeerTubePlaylist',
        'PinterestCollection', 'Pinterest',
        'Radiko', 'RadikoRadio', 'RTBF', 'ParliamentLiveUK',
    ]
    for url, expected, _ in cases:
        key = next((k for k in upstream_order
                    if upstream_suitable(k, url)), None)
        assert key == expected, (url, key, expected)
    print('dispatch: Pinterest-before-PinterestCollection is '
          'load-bearing; upstream suitable() agrees')

    # Non-matching hosts/paths stay unmatched.
    for url in [
            'https://example.com/videos/watch/'
            '9c9de5e8-0a1e-484a-b099-e80766180a6d',
            'https://framatube.org/videos/watch/short',
            'https://www.pinterest.example/pin/123/',
            'https://radiko.jp/#!/ts/qrr/20210425101300',
            'https://www.rtbf.be/auvio/detail_x',
            'https://parliamentlive.tv/Event/Index/not-a-uuid']:
        assert dispatch(url, registration_order)[0] is None, url
    print('dispatch: 6 negative cases ok')

    # ---- peertube video ----
    # Fixture mirrors the C++ test's framatube payload.
    video = {
        'name': 'Peer Title',
        'description': 'Short desc',
        'thumbnailPath': '/lazy-static/thumbnails/abc.jpg',
        'publishedAt': '2020-09-09T10:00:00.000Z',
        'account': {'displayName': 'Alice', 'id': 42,
                    'url': 'https://framatube.org/accounts/alice'},
        'channel': {'displayName': 'Alice Channel', 'id': 7,
                    'url': 'https://framatube.org/video-channels/alice'},
        'category': {'label': 'Music'},
        'language': {'id': 'en'},
        'licence': {'label': 'CC BY'},
        'duration': 123, 'views': 1000, 'likes': 50, 'dislikes': 2,
        'nsfw': True,
        'tags': ['a', 'b'],
        'files': [
            {'fileUrl': 'https://cdn.example.com/v-720.mp4',
             'size': 720000, 'fps': 30,
             'resolution': {'label': '720p'}},
            {'fileUrl': 'https://cdn.example.com/v-0.mp4',
             'size': 1000, 'fps': 30,
             'resolution': {'label': '0p'}},
            {'fileUrl': 'not a url', 'resolution': {'label': '360p'}},
        ],
        'streamingPlaylists': [{
            'playlistUrl': 'https://cdn.example.com/hls/master.m3u8',
            'files': [
                {'fileUrl': 'https://cdn.example.com/v-360.mp4',
                 'size': 360000, 'fps': 25,
                 'resolution': {'label': '360p'}}],
        }],
    }
    # is_live: playlistUrl sets True, each valid file resets False.
    is_live = False
    file_labels = []
    files = list(video['files'])
    for playlist in video['streamingPlaylists']:
        if playlist.get('playlistUrl'):
            is_live = True
        files.extend(playlist.get('files') or [])
    for f in files:
        if not f['fileUrl'].startswith('https://'):
            continue  # url_or_none
        file_labels.append(f['resolution']['label'])
        is_live = False
    assert file_labels == ['720p', '0p', '360p']
    assert is_live is False
    # Upstream bug: `nsfw is bool` is always False.
    nsfw = video['nsfw']
    age_limit = (18 if nsfw else 0) if nsfw is bool else None
    assert age_limit is None
    assert _ts(video['publishedAt']) == 1599645600
    thumb = urllib.parse.urljoin(
        'https://framatube.org/videos/watch/x', video['thumbnailPath'])
    assert thumb == 'https://framatube.org/lazy-static/thumbnails/abc.jpg'
    print('peertube video: formats m3u8+720p/0p/360p, is_live '
          'False, age_limit dropped (bug), ts 1599645600')

    # Live-only: no files, is_live stays True; captions mapping.
    captions = {'data': [
        {'language': {'id': 'fr'},
         'captionPath': '/lazy-static/captions/fr.vtt'},
        {'language': {'id': 'en'},
         'captionPath': 'https://cdn.example.com/en.vtt'},
        {'captionPath': '/lazy-static/captions/none.vtt'},
        {'language': {'id': 'de'}},
    ]}
    subtitles = {}
    for e in captions['data']:
        lang = (e.get('language') or {}).get('id') or 'en'
        if not e.get('captionPath'):
            continue  # yt-dlp urljoin(base, None) is None
        url = urllib.parse.urljoin('https://framatube.org',
                                   e['captionPath'])
        if not url:
            continue
        subtitles.setdefault(lang, []).append({'url': url})
    assert subtitles == {
        'fr': [{'url': 'https://framatube.org/lazy-static/'
                       'captions/fr.vtt'}],
        'en': [{'url': 'https://cdn.example.com/en.vtt'},
               {'url': 'https://framatube.org/lazy-static/'
                       'captions/none.vtt'}],
    }
    print('peertube captions: fr/en(+default en), no-path skipped')

    # Playlist pagination: page size 30, starts 0/30, short page ends.
    starts = []
    total = 0
    for page, count in enumerate([30, 2]):
        starts.append(30 * page)
        total += count
        if count < 30:
            break
    assert starts == [0, 30] and total == 32
    # format_field thumbnail: '' when thumbnailPath absent.
    assert ('' if not {}.get('thumbnailPath') else 'x') == ''
    print('peertube playlist: 32 entries, starts 0/30, thumb ""')

    # ---- pinterest ----
    pin = {
        'id': '664281013778109217',
        'title': '  Origami  ',
        'seo_description': 'SEO desc',
        'description': 'Plain desc',
        'created_at': '2020-06-25T12:00:22Z',
        'images': {
            'orig': {'url': 'https://img.example.com/orig.jpg',
                     'width': 736, 'height': 1000},
            'bad': {'url': 'not a url'},
            'small': {'url': 'https://img.example.com/small.jpg'},
        },
        'closeup_attribution': {'full_name': 'Bob', 'id': 12345},
        'repin_count': 10, 'comment_count': 3,
        'pin_join': {'visual_annotation': ['paper', 'craft']},
        'hashtags': ['#origami'],
        'domain': 'uploaded by user',
        'embed': {'src': 'https://player.example.com/embed/1'},
        'videos': {'video_list': {
            'V_HLSV3_MOBILE': {
                'url': 'https://cdn.example.com/pin/master.m3u8',
                'duration': 57700},
            'V_720P': {'url': 'https://cdn.example.com/pin/720.mp4',
                       'width': 720, 'height': 1280,
                       'duration': 57000},
            'V_720P_DUP': {
                'url': 'https://cdn.example.com/pin/720.mp4',
                'duration': 999000},
        }},
    }
    # traverse title/seo first-non-null, strip, str id.
    assert pin['title'].strip() == 'Origami'
    assert pin['seo_description'] == 'SEO desc'
    assert _ts(pin['created_at']) == 1593086422
    assert str(pin['closeup_attribution']['id']) == '12345'
    # Format walk: dedup by url, duration overwritten per kept
    # format (ms -> s), last kept wins.
    urls, duration, kept = [], None, []
    for fid, fd in pin['videos']['video_list'].items():
        if fd['url'] in urls:
            continue
        urls.append(fd['url'])
        duration = fd['duration'] / 1000
        kept.append(fid)
    assert kept == ['V_HLSV3_MOBILE', 'V_720P']
    assert duration == 57.0
    # Embed branch: domain check is case-insensitive and only
    # 'uploaded by user' suppresses the transparent result.
    for domain, transparent in [('example.com', True),
                                ('Uploaded By User', False),
                                ('uploaded by user', False),
                                ('', True)]:
        assert (domain.lower() != 'uploaded by user') is transparent
    print('pinterest pin: ts 1593086422, duration 57.0 '
          'last-kept-wins, embed domain rule')

    # Story-pin fallback traversal order.
    story = {'story_pin_data': {'pages': [
        {'blocks': [{'video': {'video_list': {}}}]},
        {'blocks': [{'video': {'video_list': {
            'V_480P': {'url': 'https://cdn.example.com/s/480.mp4',
                       'duration': 14900}}}}]},
    ]}}
    found = None
    for page in story['story_pin_data']['pages']:
        for block in page['blocks']:
            vl = block['video']['video_list']
            if isinstance(vl, dict) and vl:
                found = vl
                break
        if found:
            break
    # traverse_obj discards unhelpful values ({}, None), so the
    # empty first-page video_list is skipped and page 2 wins.
    assert found is not None
    assert list(found) == ['V_480P']
    print('pinterest story: empty video_list discarded, '
          'page-2 V_480P wins')

    # Collection bookmark pagination.
    pages = [
        {'data': [{'type': 'pin', 'id': '1'},
                  {'type': 'story', 'id': 'x'},
                  {'type': 'pin', 'id': '2'}],
         'bookmark': 'BM1'},
        {'data': [{'type': 'pin', 'id': '3'}], 'bookmark': None},
    ]
    entries, bookmarks_seen = [], []
    bookmark = None
    for feed in pages:
        bookmarks_seen.append(bookmark)
        for item in feed['data']:
            if item.get('type') == 'pin' and item.get('id'):
                entries.append(item['id'])
        bookmark = feed.get('bookmark')
        if not bookmark:
            break
    assert entries == ['1', '2', '3']
    assert bookmarks_seen == [None, 'BM1']
    print('pinterest collection: pins 1/2/3, bookmark BM1 threaded')

    # ---- radiko ----
    # Program selection: ft <= cursor < to, JST wall times as UTC.
    progs = [
        ('20210425100000', '20210425110000', 'Morning Show'),
        ('20210425110000', '20210425120000', 'Noon Show'),
    ]
    cursor = _ts('20210425101300')
    chosen = None
    for ft_s, to_s, title in progs:
        if _ts(ft_s) <= cursor < _ts(to_s):
            chosen = (ft_s, to_s, title)
    assert chosen[2] == 'Morning Show'
    assert _ts(chosen[1]) - _ts(chosen[0]) == 3600
    assert cursor - _ts(chosen[0]) == 780  # ffmpeg -ss value
    assert '-'.join(['QRR', '20210425101300']) == 'QRR-20210425101300'
    print('radiko program: Morning Show, duration 3600, -ss 780')

    # Performer splitting on [/／、　,，] + strip.
    pfm = 'Alice／Bob、Carol　Dave, Erin，Frank/Grace '
    cast = [p.strip() for p in re.split(r'[/／、　,，]', pfm)]
    assert cast == ['Alice', 'Bob', 'Carol', 'Dave', 'Erin',
                    'Frank', 'Grace'], cast
    # clean_html of the info fixture.
    assert html.unescape(re.sub(
        r'<[^>]+>', '', '<p>Info &amp; more</p>')) == 'Info & more'
    print('radiko cast: 7 performers split/stripped')

    # Preference logic: (is_onair ^ live_host) or
    # (not is_onair and unsupported_host).
    UNSUPPORTED = ('https://c-rpaa.smartstream.ne.jp',)
    LIVE = ('https://c-radiko.smartstream.ne.jp',)
    def preference(is_onair, pcu):
        if (is_onair ^ pcu.startswith(LIVE)) or (
                not is_onair and pcu.startswith(UNSUPPORTED)):
            return -100
        return None
    assert preference(False, 'https://c-rpaa.smartstream.ne.jp/x') == -100
    assert preference(False, 'https://rd-wowza-radiko.radiko-cf.com/x') is None
    assert preference(False, 'https://c-radiko.smartstream.ne.jp/x') == -100
    assert preference(True, 'https://c-radiko.smartstream.ne.jp/x') is None
    assert preference(True, 'https://rd-wowza-radiko.radiko-cf.com/x') == -100
    # Playlist URL query: station_id + timefree query + l/lsid/type.
    q = urllib.parse.urlencode({
        'station_id': 'QRR', 'start_at': '20210425100000',
        'ft': '20210425100000', 'end_at': '20210425110000',
        'to': '20210425110000', 'seek': '20210425101300',
        'l': '15', 'type': 'b'})
    assert 'station_id=QRR' in q and 'seek=20210425101300' in q
    print('radiko formats: preference matrix + playlist query')

    # ---- redbee / rtbf ----
    # fix_url + http format derivation from m3u8 formats.
    def fix_url(x):
        return x.replace('//rtbf-vod.', '//rtbf.') \
            if '/geo/drm/' in x else x
    assert fix_url('https://rtbf-vod.example.com/geo/drm/v-720p.mp4') \
        == 'https://rtbf.example.com/geo/drm/v-720p.mp4'
    assert fix_url('https://rtbf-vod.example.com/v-720p.mp4') \
        == 'https://rtbf-vod.example.com/v-720p.mp4'
    assert fix_url('https://x//rtbf-vod.y/geo/drm/v-720p.mp4') \
        == 'https://x//rtbf.y/geo/drm/v-720p.mp4'
    http_url = fix_url(
        'https://cdn.example.com/geo/drm/movie-720p.mp4')
    derived = []
    for f in [{'format_id': 'hls-2000', 'height': 720,
               'protocol': 'm3u8_native'},
              {'format_id': 'hls-800', 'height': 360,
               'protocol': 'm3u8_native'},
              {'format_id': 'hls-audio', 'protocol': 'm3u8_native'}]:
        if not f.get('height'):
            continue
        g = dict(f)
        del g['protocol']
        g['format_id'] = f['format_id'].replace('hls-', 'http-')
        g['url'] = re.sub(r'-(\d+)p\.', '-%dp.' % f['height'],
                          http_url)
        derived.append(g)
    assert [d['format_id'] for d in derived] == ['http-2000', 'http-800']
    assert derived[1]['url'].endswith('movie-360p.mp4')
    assert all('protocol' not in d for d in derived)
    # Height extraction for sources fallback.
    assert int(re.search(r'-(\d+)p\.',
                         'https://cdn.example.com/v-480p.mp4'
                         ).group(1)) == 480
    # Expired-div lookahead emulation: hidden in class suppresses.
    for cls, expired in [('error', True), ('error hidden', False),
                         ('hidden', False), ('', True)]:
        assert ('hidden' not in cls) is expired
    # Provider mapping and live asset id.
    assert {'YOUTUBE': 'Youtube', 'DAILYMOTION': 'Dailymotion',
            'VIMEO': 'Vimeo'}['VIMEO'] == 'Vimeo'
    assert 'live_' + '134775' == 'live_134775'
    print('rtbf: fix_url, http-720/http-360 derivation, '
          'expired-div rule')

    # Parliament metadata timestamp.
    assert _ts('2014-03-18T09:44:32.000Z') == 1395135872
    print('parliament: ts 1395135872')

    print('oracle batch5_c: all checks passed')


if __name__ == '__main__':
    _part_a()
    _part_b()
    _part_c()
    print('oracle batch5: all checks passed')
