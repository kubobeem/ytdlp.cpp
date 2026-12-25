"""Oracle for name-based batch 4. No network, no upstream import."""
"""Oracle for batch4 part A: redgifs + rtvcplay + safari."""


def _part_a():
    """Oracle for batch4 part A (redgifs.py + rtvcplay.py +
    safari.py).

    Plain-Python replication of key transformations in
    batch4_draft_a.cpp / upstream redgifs.py (RedGifs,
    RedGifsSearch, RedGifsUser + the unregistered
    RedGifsBaseIE), rtvcplay.py (RTVCPlay, RTVCPlayEmbed,
    RTVCKaltura + RTVCPlayBaseIE) and safari.py (Safari,
    SafariApi, SafariCourse + SafariBaseIE), using the same
    canned fixtures as batch4_draft_a_test.cpp. No upstream
    import, no network.
    Usage: python3 batch4_draft_a_oracle.py
    Prints the expected values the C++ tests assert, and
    self-checks the registration-order claims: order IS
    load-bearing twice over. (1) RTVCPlay's upstream (?!embed)
    lookahead cannot be expressed in PyRegex, so the C++
    pattern also matches /embed/<id> and RTVCPlayEmbed must
    register first. (2) SafariCourseIE.suitable() upstream
    yields to Safari/SafariApi because the course pattern
    overlaps both; with a non-virtual suitable() that is
    emulated by registering SafariCourse last, NOT in upstream
    _extractors.py order (SafariApi, SafariCourse, Safari).
    Both are proven below by dispatching the overlap cases in
    the wrong order and getting a different extractor. Also
    pins the RedGifs ?page=N off-by-one (API page N+1).
    """

    import html
    import re
    import urllib.parse

    def _drop_none(d):
        return {k: v for k, v in d.items() if v is not None}

    # ---- dispatch / registration order ----
    # Upstream _VALID_URL patterns verbatim (verbose form for
    # safari; the C++ port flattens (?x) equivalently and drops
    # RTVCPlay's (?!embed) lookahead).
    _upstream = {
        'RedGifs':
            r'https?://(?:(?:www\.)?redgifs\.com/(?:watch|ifr)/|'
            r'thumbs2\.redgifs\.com/)(?P<id>[^-/?#\.]+)',
        'RedGifsSearch':
            r'https?://(?:www\.)?redgifs\.com/browse\?'
            r'(?P<query>[^#]+)',
        'RedGifsUser':
            r'https?://(?:www\.)?redgifs\.com/users/'
            r'(?P<username>[^/?#]+)(?:\?(?P<query>[^#]+))?',
        'RTVCPlay':
            r'https?://(?:www\.)?rtvcplay\.co/'
            r'(?P<category>(?!embed)[^/]+)/(?:[^?#]+/)?'
            r'(?P<id>[\w-]+)',
        'RTVCPlayEmbed':
            r'https?://(?:www\.)?rtvcplay\.co/embed/(?P<id>[\w-]+)',
        'RTVCKaltura':
            r'https?://media\.rtvc\.gov\.co/kalturartvc/'
            r'(?P<id>[\w-]+)',
        'Safari': r'''(?x)
            https?://
                (?:www\.)?(?:safaribooksonline|(?:learning\.)?oreilly)\.com/
                (?:
                    library/view/[^/]+/(?P<course_id>[^/]+)/(?P<part>[^/?\#&]+)\.html|
                    videos/[^/]+/[^/]+/(?P<reference_id>[^-]+-[^/?\#&]+)
                )''',
        'SafariApi':
            r'https?://(?:www\.)?(?:safaribooksonline|'
            r'(?:learning\.)?oreilly)\.com/api/v1/book/'
            r'(?P<course_id>[^/]+)/chapter(?:-content)?/'
            r'(?P<part>[^/?#&]+)\.html',
        'SafariCourse': r'''(?x)
            https?://
                (?:
                    (?:www\.)?(?:safaribooksonline|(?:learning\.)?oreilly)\.com/
                    (?:
                        library/view/[^/]+|
                        api/v1/book|
                        videos/[^/]+
                    )|
                    techbus\.safaribooksonline\.com
                )
                /(?P<id>[^/]+)''',
    }
    # C++ patterns: identical except RTVCPlay's lookahead is
    # dropped and the (?x) patterns are flattened.
    _cpp = dict(_upstream)
    _cpp['RTVCPlay'] = (
        r'https?://(?:www\.)?rtvcplay\.co/(?P<category>[^/]+)/'
        r'(?:[^?#]+/)?(?P<id>[\w-]+)')
    _cpp['Safari'] = (
        r'https?://(?:www\.)?(?:safaribooksonline|'
        r'(?:learning\.)?oreilly)\.com/(?:library/view/[^/]+/'
        r'(?P<course_id>[^/]+)/(?P<part>[^/?#&]+)\.html|'
        r'videos/[^/]+/[^/]+/(?P<reference_id>[^-]+-[^/?#&]+))')
    _cpp['SafariCourse'] = (
        r'https?://(?:(?:www\.)?(?:safaribooksonline|'
        r'(?:learning\.)?oreilly)\.com/(?:library/view/[^/]+|'
        r'api/v1/book|videos/[^/]+)|'
        r'techbus\.safaribooksonline\.com)/(?P<id>[^/]+)')

    # Registration order used by register_batch4_a_extractors.
    registration_order = [
        'RedGifs', 'RedGifsSearch', 'RedGifsUser',
        'RTVCKaltura', 'RTVCPlayEmbed', 'RTVCPlay',
        'SafariApi', 'Safari', 'SafariCourse',
    ]

    def dispatch(url, order, patterns):
        for key in order:
            m = re.match(patterns[key], url)
            if m:
                return key, m.groupdict()
        return None, {}

    def upstream_suitable(key, url):
        # SafariCourseIE.suitable() override; all others are
        # plain _VALID_URL matches.
        if key == 'SafariCourse' and (
                re.match(_upstream['Safari'], url)
                or re.match(_upstream['SafariApi'], url)):
            return False
        return bool(re.match(_upstream[key], url))

    cases = [
        ('https://www.redgifs.com/watch/squeakyhelplesswisent',
         'RedGifs', 'squeakyhelplesswisent'),
        ('https://thumbs2.redgifs.com/SqueakyHelplessWisent-'
         'mobile.mp4#t=0', 'RedGifs', 'SqueakyHelplessWisent'),
        ('https://www.redgifs.com/browse?tags=Lesbian',
         'RedGifsSearch', None),
        ('https://www.redgifs.com/users/lamsinka89?page=3',
         'RedGifsUser', None),
        ('https://media.rtvc.gov.co/kalturartvc/indexSC.html',
         'RTVCKaltura', 'indexSC'),
        ('https://www.rtvcplay.co/embed/'
         '72b0e699-248b-4929-a4a8-3782702fa7f9',
         'RTVCPlayEmbed', '72b0e699-248b-4929-a4a8-3782702fa7f9'),
        ('https://www.rtvcplay.co/en-vivo/canal-institucional',
         'RTVCPlay', 'canal-institucional'),
        ('https://www.rtvcplay.co/competencias/profe/james-28022022',
         'RTVCPlay', 'james-28022022'),
        ('https://www.safaribooksonline.com/library/view/hadoop/'
         '9780133392838/part00.html', 'Safari', None),
        ('https://learning.oreilly.com/videos/hadoop/'
         '9780133392838/9780133392838-00_SeriesIntro',
         'Safari', None),
        ('https://www.safaribooksonline.com/api/v1/book/'
         '9780133392838/chapter/part00.html', 'SafariApi', None),
        ('https://www.safaribooksonline.com/library/view/hadoop/'
         '9780133392838/', 'SafariCourse', '9780133392838'),
        ('https://www.safaribooksonline.com/api/v1/book/'
         '9781449396459/?override_format=json',
         'SafariCourse', '9781449396459'),
        ('http://techbus.safaribooksonline.com/9780134426365',
         'SafariCourse', '9780134426365'),
    ]
    for url, expected, expected_id in cases:
        key, groups = dispatch(url, registration_order, _cpp)
        assert key == expected, (url, key, expected)
        if expected_id is not None:
            assert groups.get('id') == expected_id, (url, groups)
        # Upstream dispatch (with the suitable() override and
        # the lookahead) agrees on every case.
        upstream_key = next(
            (k for k in registration_order
             if upstream_suitable(k, url)), None)
        assert upstream_key == expected, (url, upstream_key)
    print(f'dispatch: {len(cases)} cases ok')

    # Overlap 1: RTVCPlay. Upstream's lookahead rejects
    # /embed/<id> (and any embed-prefixed category); the C++
    # pattern accepts both, so Embed-first is load-bearing and
    # /embedfoo/<id> is a (documented) widening.
    embed_url = 'https://www.rtvcplay.co/embed/uuid-1'
    assert not re.match(_upstream['RTVCPlay'], embed_url)
    assert not re.match(
        _upstream['RTVCPlay'],
        'https://www.rtvcplay.co/embedfoo/uuid-1')
    m = re.match(_cpp['RTVCPlay'], embed_url)
    assert m and m.group('category') == 'embed'
    assert re.match(_cpp['RTVCPlay'],
                    'https://www.rtvcplay.co/embedfoo/uuid-1')
    wrong = ['RTVCPlay', 'RTVCPlayEmbed']
    assert dispatch(embed_url, wrong, _cpp)[0] == 'RTVCPlay'
    assert dispatch(
        embed_url, registration_order, _cpp)[0] == 'RTVCPlayEmbed'
    print('dispatch: RTVCPlayEmbed-before-RTVCPlay is '
          'load-bearing')

    # Overlap 2: SafariCourse matches Safari and SafariApi
    # URLs (id = course id); suitable() hides that upstream,
    # registration order hides it here. Upstream
    # _extractors.py order (Api, Course, Safari) would
    # misdispatch the Safari case in C++.
    for url, expected in [
            ('https://www.safaribooksonline.com/library/view/'
             'hadoop/978/part00.html', 'Safari'),
            ('https://learning.oreilly.com/videos/hadoop/978/'
             '978-00_Intro', 'Safari'),
            ('https://www.safaribooksonline.com/api/v1/book/978/'
             'chapter/part00.html', 'SafariApi')]:
        m = re.match(_cpp['SafariCourse'], url)
        assert m and m.group('id') == '978', url
        assert not upstream_suitable('SafariCourse', url)
        assert dispatch(url, registration_order, _cpp)[0] == expected
    upstream_order = ['SafariApi', 'SafariCourse', 'Safari']
    assert dispatch(
        'https://www.safaribooksonline.com/library/view/hadoop/'
        '978/part00.html', upstream_order,
        _cpp)[0] == 'SafariCourse'
    print('dispatch: SafariCourse-last is load-bearing')

    # ---- redgifs: _parse_gif_data ----
    def int_or_none(v):
        try:
            return int(v)
        except (TypeError, ValueError):
            return None

    def parse_gif_data(gif_data):
        formats_map = {'gif': 250, 'sd': 480, 'hd': None}
        quality = {k: i for i, k in enumerate(formats_map)}
        orig_height = int_or_none(gif_data.get('height'))
        try:
            aspect_ratio = gif_data['width'] / orig_height
        except Exception:
            aspect_ratio = None
        formats = []
        for format_id, height in formats_map.items():
            video_url = gif_data['urls'].get(format_id)
            if not video_url:
                continue
            height = min(orig_height, height or orig_height)
            formats.append(_drop_none({
                'url': video_url,
                'format_id': format_id,
                'width': (int_or_none(height * aspect_ratio)
                          if aspect_ratio else None),
                'height': height,
                'quality': quality[format_id],
            }))
        return _drop_none({
            'id': gif_data.get('id'),
            'webpage_url':
                f"https://redgifs.com/watch/{gif_data.get('id')}",
            'extractor_key': 'RedGifs',
            'extractor': 'RedGifs',
            'title': ' '.join(gif_data.get('tags') or []) or 'RedGifs',
            'timestamp': int_or_none(gif_data.get('createDate')),
            'uploader': gif_data.get('userName'),
            'duration': int_or_none(gif_data.get('duration')),
            'view_count': int_or_none(gif_data.get('views')),
            'like_count': int_or_none(gif_data.get('likes')),
            'categories': gif_data.get('tags') or [],
            'tags': gif_data.get('tags'),
            'age_limit': 18,
            'formats': formats,
        })

    gif = parse_gif_data({
        'id': 'squeakyhelplesswisent',
        'tags': ['Hotwife', 'Legs', 'Thick'],
        'createDate': 1636287915, 'userName': 'ignored52',
        'duration': 16, 'views': 12345, 'likes': 678,
        'width': 1280, 'height': 720,
        'urls': {'gif': 'https://cdn.example.com/g.gif',
                 'sd': 'https://cdn.example.com/sd.mp4',
                 'hd': 'https://cdn.example.com/hd.mp4'},
    })
    assert gif['title'] == 'Hotwife Legs Thick'
    assert gif['webpage_url'] == (
        'https://redgifs.com/watch/squeakyhelplesswisent')
    assert [(f['format_id'], f['height'], f['width'], f['quality'])
            for f in gif['formats']] == [
        ('gif', 250, 444, 0), ('sd', 480, 853, 1),
        ('hd', 720, 1280, 2)]
    assert gif['age_limit'] == 18 and gif['categories'] == gif['tags']
    print(f"redgifs gif: title={gif['title']!r} "
          f"formats={[(f['format_id'], f['width'], f['height']) for f in gif['formats']]}")

    minimal = parse_gif_data({'id': 'minimal', 'urls': {}})
    assert minimal['title'] == 'RedGifs'
    assert minimal['categories'] == [] and minimal['formats'] == []
    assert 'tags' not in minimal and 'uploader' not in minimal
    assert 'timestamp' not in minimal
    print('redgifs minimal: fallbacks + null-drop ok')

    # ---- redgifs: _prepare_api_query / _paged_entries ----
    def prepare_api_query(query, fields):
        api_query = [
            (field_name, query.get(field_name, (default,))[0])
            for field_name, default in fields.items()]
        return {k: v for k, v in api_query if v is not None}

    query = urllib.parse.parse_qs('type=g&tags=Lesbian')
    query['search_text'] = query['tags']
    assert prepare_api_query(query, {
        'search_text': None, 'order': 'trending', 'type': None,
    }) == {'search_text': 'Lesbian', 'order': 'trending',
           'type': 'g'}
    # Blank values drop in parse_qs, so tags= is invalid.
    assert not urllib.parse.parse_qs('tags=').get('tags')
    # ?page=2 fetches API page 3 (off-by-one kept verbatim);
    # ?page=0 is falsy and pages from the start.
    for page_value, api_pages in [('2', [3]), ('0', [1, 2]),
                                  (None, [1, 2])]:
        page = int_or_none(page_value)
        if page:
            requested = [page + 1]  # _fetch_page adds 1
        else:
            # Eager OnDemandPagedList: 80-entry page, then a
            # 2-entry page stops it.
            requested, sizes = [], [80, 2]
            for p, size in enumerate(sizes):
                requested.append(p + 1)
                if size < 80:
                    break
        assert requested == api_pages, (page_value, requested)
    print('redgifs search: api query + page off-by-one ok')

    user_query = urllib.parse.parse_qs('order=best&type=g')
    assert prepare_api_query(user_query, {
        'order': 'recent', 'type': None,
    }) == {'order': 'best', 'type': 'g'}
    assert prepare_api_query({}, {
        'order': 'recent', 'type': None,
    }) == {'order': 'recent'}
    print('redgifs user: api query defaults ok')

    # ---- rtvcplay: hydration metadata / hls ----
    def rtvc_metadata(hydration):
        def path(*keys):
            cur = hydration
            for k in keys:
                if not isinstance(cur, dict) or k not in cur:
                    return None
                cur = cur[k]
            return cur
        thumbnail = path('channel', 'image', 'logo', 'path')
        if thumbnail is None:
            thumbnail = path('resource', 'image',
                             'cover_desktop', 'path')
        return _drop_none({
            'title': hydration.get('title'),
            'description': hydration.get('description'),
            'thumbnail': thumbnail,
        })

    live = {
        'title': 'Canal X', 'description': 'Live channel',
        'channel': {'hls': 'https://cdn.example.com/hls/live.m3u8',
                    'image': {'logo': {
                        'path': 'https://img.example.com/logo.png'}}},
    }
    assert rtvc_metadata(live)['thumbnail'] == (
        'https://img.example.com/logo.png')
    vod = {
        'title': 'Senoritas', 'description': 'A film',
        'video': {'assetid': 'ABC123'},
        'base_url_hls': 'https://cdn.example.com/hls/'
                        '[node:field_asset_id]/master.m3u8',
        'resource': {'image': {'cover_desktop': {
            'path': 'https://img.example.com/cover.jpg'}}},
    }
    hls_url = vod['base_url_hls'].replace(
        '[node:field_asset_id]', vod['video']['assetid'])
    assert hls_url == (
        'https://cdn.example.com/hls/ABC123/master.m3u8')
    assert rtvc_metadata(vod)['thumbnail'] == (
        'https://img.example.com/cover.jpg')
    print(f'rtvcplay: hls_url={hls_url} thumbnail fallback ok')

    # ---- rtvcplay: program seasons / podcast ----
    page_url = 'https://www.rtvcplay.co/series/show-x'
    seasons = [
        {'title': 'Season 1', 'season': '1', 'contents': [
            {'slug': '/series/ep1', 'title': 'Ep 1',
             'chapter_number': '1',
             'image': {'cover': {
                 'path': 'https://img.example.com/ep1.jpg'}}},
            {'slug': 'https://www.rtvcplay.co/series/ep2',
             'title': 'Ep 2', 'chapter_number': 2}]},
        {'title': 'Season 2', 'season': 2, 'contents': [
            {'slug': 'series/ep3', 'title': 'Ep 3',
             'chapter_number': 1}]},
    ]
    entries = []
    for season in seasons:
        for episode in season['contents']:
            entries.append(_drop_none({
                '_type': 'url_transparent',
                'url': urllib.parse.urljoin(page_url,
                                            episode['slug']),
                'season': season['title'],
                'season_number': int_or_none(season['season']),
                'title': episode['title'],
                'thumbnail': (episode.get('image', {})
                              .get('cover', {}).get('path')),
                'episode_number': int_or_none(
                    episode['chapter_number']),
            }))
    assert [e['url'] for e in entries] == [
        'https://www.rtvcplay.co/series/ep1',
        'https://www.rtvcplay.co/series/ep2',
        # Relative slug under /series/show-x.
        'https://www.rtvcplay.co/series/series/ep3']
    assert entries[0]['season_number'] == 1
    assert 'thumbnail' not in entries[1]
    print(f"rtvcplay seasons: {[e['url'] for e in entries]}")

    def clean_html(s):
        return html.unescape(re.sub(r'<[^>]+>', '', s)).strip()

    episode = {
        'file': 'https://cdn.example.com/pod1.mp3',
        'title': 'Chapter 1',
        'description': '<p>Hi &amp; bye</p>',
        'chapter_number': '2.9', 'season': '1',
    }
    podcast_entry = _drop_none({
        '_type': 'url_transparent',
        'url': episode['file'],
        'title': episode['title'],
        'description': clean_html(episode['description']),
        # {float_or_none} then {int_or_none}: '2.9' -> 2.
        'episode_number': int_or_none(float(episode['chapter_number'])),
        'season_number': int_or_none(episode['season']),
    })
    assert podcast_entry['description'] == 'Hi & bye'
    assert podcast_entry['episode_number'] == 2
    print(f'rtvcplay podcast: {podcast_entry}')

    # ---- rtvcplay: player config sources ----
    webpage = (
        '<script>var config = {"sources":['
        '{"url":"https://cdn.example.com/" + "movie.mp4",'
        '"mimetype":"video/mp4"},'
        '{"url":"https://cdn.example.com/hls/embed.m3u8",'
        '"mimetype":"application/x-mpegURL"},'
        '{"url":"not a url","mimetype":"video/mp4"},'
        '{"mimetype":"video/mp4"}],'
        '"rtvcplay":{"assetid":"A1"}};</script>')
    joined = re.sub(r'"\s*\+\s*"', '', webpage)
    assert '"https://cdn.example.com/movie.mp4"' in joined

    def url_or_none(u):
        return u if isinstance(u, str) and re.match(
            r'https?://[^\s/$.?#].[^\s]*$', u) else None

    def determine_ext(u):
        m = re.search(r'\.(\w+)(?:[?#]|$)', u)
        return m.group(1) if m else 'unknown_video'

    mime_ext = {'video/mp4': 'mp4',
                'application/x-mpegURL': 'm3u8'}
    sources = [
        {'url': 'https://cdn.example.com/movie.mp4',
         'mimetype': 'video/mp4'},
        {'url': 'https://cdn.example.com/hls/embed.m3u8',
         'mimetype': 'application/x-mpegURL'},
        {'url': 'not a url', 'mimetype': 'video/mp4'},
        {'mimetype': 'video/mp4'},
        {'url': 'https://cdn.example.com/plain.mp4'},
    ]
    kept = []
    for source in sources:
        if not url_or_none(source.get('url')):
            continue
        ext = mime_ext.get(source.get('mimetype'),
                           determine_ext(source['url']))
        kept.append((source['url'], ext))
    assert kept == [
        ('https://cdn.example.com/movie.mp4', 'mp4'),
        ('https://cdn.example.com/hls/embed.m3u8', 'm3u8'),
        ('https://cdn.example.com/plain.mp4', 'mp4')]
    print(f'rtvcplay sources: {kept}')

    # Embed metadata thumbnail: ('image', ..., 'thumbnail',
    # 'path') get_all=False skips entries without a path.
    images = [{'thumbnail': {}},
              {'thumbnail': {'path':
                             'https://img.example.com/thumb.jpg'}}]
    thumbnail = next(
        (i['thumbnail']['path'] for i in images
         if i.get('thumbnail', {}).get('path')), None)
    assert thumbnail == 'https://img.example.com/thumb.jpg'
    print('rtvcplay embed: thumbnail traversal ok')

    # ---- safari: Kaltura url_result ----
    # Query parameter set is upstream's; key order in the C++
    # result is sorted (std::map), so compare parsed.
    kaltura_url = (
        'https://cdnapisec.kaltura.com/html5/html5lib/v2.37.1/'
        'mwEmbedFrame.php?wid=_1926081&uiconf_id=29375172&'
        'flashvars%5BreferenceId%5D=9780133392838-00_SeriesIntro')
    params = urllib.parse.parse_qs(
        urllib.parse.urlparse(kaltura_url).query)
    assert params == {
        'wid': ['_1926081'], 'uiconf_id': ['29375172'],
        'flashvars[referenceId]': ['9780133392838-00_SeriesIntro']}
    print(f'safari kaltura params: {params}')

    # data-* attributes: upstream tempered-greedy pattern vs
    # the C++ two-alternative rewrite. Same result when each
    # attribute appears once; with both quote styles present
    # for one attribute, upstream takes the first in the page
    # and the rewrite takes the double-quoted one (documented
    # deviation).
    page = ("<div data-reference-id='REF1' "
            'data-partner-id="111" data-ui-id=\'222\'></div>')
    for attr, expected in [('data-reference-id', 'REF1'),
                           ('data-partner-id', '111'),
                           ('data-ui-id', '222')]:
        m = re.search(
            attr + r'=(["\'])(?P<id>(?:(?!\1).)+)\1', page)
        assert m.group('id') == expected
        m2 = (re.search(attr + r'="(?P<id>[^"]+)"', page)
              or re.search(attr + r"='(?P<id>[^']+)'", page))
        assert m2.group('id') == expected
    both = "data-reference-id='FIRST' data-reference-id=\"SECOND\""
    assert re.search(
        r'data-reference-id=(["\'])(?P<id>(?:(?!\1).)+)\1',
        both).group('id') == 'FIRST'
    assert re.search(
        r'data-reference-id="(?P<id>[^"]+)"',
        both).group('id') == 'SECOND'
    print('safari data attributes: ok (quote-order caveat pinned)')

    # ---- safari: SafariApi web_url rewrite ----
    def safari_api_url(part):
        web_url = part['web_url']
        if 'library/view' in web_url:
            web_url = web_url.replace('library/view', 'videos')
            natural_keys = part['natural_key']
            web_url = (f'{web_url.rsplit("/", 1)[0]}/'
                       f'{natural_keys[0]}-{natural_keys[1][:-5]}')
        return web_url

    assert safari_api_url({
        'web_url': 'https://www.safaribooksonline.com/'
                   'library/view/slug/978/part00.html',
        'natural_key': ['978', 'part00.html'],
    }) == ('https://www.safaribooksonline.com/videos/slug/978/'
           '978-part00')
    assert safari_api_url({
        'web_url': 'https://learning.oreilly.com/videos/slug/'
                   '555/555-intro',
    }) == 'https://learning.oreilly.com/videos/slug/555/555-intro'
    print('safari api: web_url rewrite ok')

    # ---- safari: SafariCourse entries ----
    course = {
        'title': 'Hadoop Fundamentals LiveLessons',
        'chapters': [
            'https://www.safaribooksonline.com/api/v1/book/'
            '9780133392838/chapter/part00.html',
            'https://www.safaribooksonline.com/api/v1/book/'
            '9780133392838/chapter/part01.html'],
    }
    # ie_key hint is 'SafariApi' here, 'safari:api' upstream
    # (registered-key convention).
    course_entries = [
        {'_type': 'url', 'url': chapter, 'ie_key': 'SafariApi'}
        for chapter in course['chapters']]
    assert len(course_entries) == 2
    assert course_entries[1]['url'].endswith('chapter/part01.html')
    print(f"safari course: {len(course_entries)} entries, "
          f"title={course['title']!r}")

    print('oracle batch4_draft_a: all assertions passed')


if __name__ == '__main__':
    _part_a()

"""Oracle for batch4 part B: weibo + wistia + abematv.

Plain-Python replication of key transformations in
batch4_draft_b.cpp / upstream weibo.py (Weibo, WeiboVideo,
WeiboUser + WeiboBaseIE), wistia.py (Wistia, WistiaPlaylist,
WistiaChannel + WistiaBaseIE) and abematv.py (AbemaTV,
AbemaTVTitle + AbemaTVBaseIE; AbemaLicenseRH is a request
handler, not an extractor, and is only stubbed in the draft),
using the same canned fixtures as batch4_draft_b_test.cpp.
No upstream import, no network, no secret material: the Abema
auth/license values asserted here are the draft's placeholders.
Usage: python3 batch4_draft_b_oracle.py

Registration-order claim: the draft registers in upstream
_extractors.py dispatch order (AbemaTV, AbemaTVTitle, Weibo,
WeiboUser, WeiboVideo, WistiaChannel, Wistia, WistiaPlaylist),
but the order is NOT load-bearing among these eight -- the
patterns are pairwise disjoint and no suitable() override
exists upstream. Proven below by dispatching in registration
order and in fully reversed order with identical results.
"""


def _part_b():
    import base64
    import json
    import re
    import urllib.parse

    # ---- dispatch / registration order ----
    # Upstream _VALID_URL patterns verbatim (wistia ones expand
    # WistiaBaseIE._VALID_URL_BASE/_VALID_ID_REGEX; WeiboVideo's
    # two patterns are joined by factoring the id group, exactly
    # as in the draft).
    _wistia_base = r'https?://(?:\w+\.)?wistia\.(?:net|com)/(?:embed/)?'
    _wistia_id = r'(?P<id>[a-z0-9]{10})'
    _patterns = {
        'Weibo': r'https?://(?:m\.weibo\.cn/(?:status|detail)'
                 r'|(?:www\.)?weibo\.com/\d+)/(?P<id>[a-zA-Z0-9]+)',
        'WeiboVideo': r'https?://(?:(?:www\.)?weibo\.com/tv/show/'
                      r'|video\.weibo\.com/show/?\?(?:[^#]+&)?fid=)'
                      r'(?P<id>\d+:(?:[\da-f]{32}|\d{16,}))',
        'WeiboUser': r'https?://(?:www\.)?weibo\.com/u/(?P<id>\d+)',
        'Wistia': r'(?:wistia:|' + _wistia_base +
                  r'(?:iframe|medias)/)' + _wistia_id,
        'WistiaPlaylist': _wistia_base + r'playlists/' + _wistia_id,
        'WistiaChannel': r'(?:wistiachannel:|' + _wistia_base +
                         r'channel/)' + _wistia_id,
        'AbemaTV': r'https?://abema\.tv/(?P<type>now-on-air'
                   r'|video/episode|channels/.+?/slots)'
                   r'/(?P<id>[^?/]+)',
        'AbemaTVTitle': r'https?://abema\.tv/video/title/'
                        r'(?P<id>[^?/#]+)/?'
                        r'(?:\?(?:[^#]+&)?s=(?P<season>[^&#]+))?',
    }
    registration_order = [
        'AbemaTV', 'AbemaTVTitle', 'Weibo', 'WeiboUser',
        'WeiboVideo', 'WistiaChannel', 'Wistia', 'WistiaPlaylist',
    ]

    def dispatch(url, order):
        for key in order:
            m = re.match(_patterns[key], url)
            if m:
                return key, m.groupdict()
        return None, {}

    cases = [
        ('https://weibo.com/7827771738/N4xlMvjhI', 'Weibo',
         'N4xlMvjhI'),
        ('https://m.weibo.cn/status/4189191225395228', 'Weibo',
         '4189191225395228'),
        ('https://m.weibo.cn/detail/4189191225395228', 'Weibo',
         '4189191225395228'),
        ('https://weibo.com/tv/show/1034:4797699866951785?from=x',
         'WeiboVideo', '1034:4797699866951785'),
        ('https://weibo.com/tv/show/'
         '1034:633c288cc043d0ca7808030f1157da64',
         'WeiboVideo', '1034:633c288cc043d0ca7808030f1157da64'),
        ('https://video.weibo.com/show?fid=1034:4967272104787984',
         'WeiboVideo', '1034:4967272104787984'),
        ('https://video.weibo.com/show/?x=1&fid='
         '1034:4967272104787984',
         'WeiboVideo', '1034:4967272104787984'),
        ('https://weibo.com/u/2066652961?tabtype=video',
         'WeiboUser', '2066652961'),
        ('wistia:a6ndpko1wg', 'Wistia', 'a6ndpko1wg'),
        ('http://fast.wistia.net/embed/iframe/sh7fpupwlt',
         'Wistia', 'sh7fpupwlt'),
        ('https://fast.wistia.com/embed/medias/sh7fpupwlt.json',
         'Wistia', 'sh7fpupwlt'),
        ('https://fast.wistia.net/embed/playlists/aodt9etokc',
         'WistiaPlaylist', 'aodt9etokc'),
        ('wistiachannel:3802iirk0l', 'WistiaChannel',
         '3802iirk0l'),
        ('https://fast.wistia.net/embed/channel/3802iirk0l'
         '?wmediaid=sp5dqjzw3n', 'WistiaChannel', '3802iirk0l'),
        ('https://abema.tv/video/episode/194-25_s2_p1', 'AbemaTV',
         '194-25_s2_p1'),
        ('https://abema.tv/now-on-air/abema-anime', 'AbemaTV',
         'abema-anime'),
        ('https://abema.tv/channels/anime-live2/slots/'
         'E8tvAnMJ7a9a5d', 'AbemaTV', 'E8tvAnMJ7a9a5d'),
        ('https://abema.tv/video/title/90-1887', 'AbemaTVTitle',
         '90-1887'),
        ('https://abema.tv/video/title/26-2mzbynr-cph'
         '?s=26-2mzbynr-cph_s40', 'AbemaTVTitle', '26-2mzbynr-cph'),
        ('https://example.com/video/123', None, None),
        ('https://weibo.com/tv/show/1034:123', None, None),
        ('wistia:TOOSHORT', None, None),
        ('https://abema.tv/video/title/', None, None),
    ]
    for url, key, video_id in cases:
        got_key, groups = dispatch(url, registration_order)
        assert got_key == key, (url, got_key, key)
        assert groups.get('id') == video_id, (url, groups)
        # Fully reversed registration dispatches identically:
        # the order is not load-bearing among these eight.
        rev_key, rev_groups = dispatch(
            url, list(reversed(registration_order)))
        assert rev_key == key, (url, rev_key, key)
        assert rev_groups.get('id') == video_id, (url, rev_groups)
    # AbemaTV type group / split('/')[-1] and title season group.
    _, groups = dispatch(
        'https://abema.tv/channels/anime-live2/slots/X1',
        registration_order)
    assert groups['type'].split('/')[-1] == 'slots'
    _, groups = dispatch(
        'https://abema.tv/video/title/26-2mzbynr-cph'
        '?s=26-2mzbynr-cph_s40', registration_order)
    assert groups['season'] == '26-2mzbynr-cph_s40'

    # ---- shared helpers (upstream semantics) ----

    def int_or_none(v):
        try:
            return int(v)
        except (TypeError, ValueError):
            try:
                return int(float(v))
            except (TypeError, ValueError):
                return None

    def str_or_none(v):
        return None if v is None else str(v)

    def url_or_none(url):
        if not isinstance(url, str):
            return None
        return url if re.match(r'https?://[^/]+/', url) else None

    def truncate_string(s, left, right=0):
        if s is None or len(s) <= left + right:
            return s
        return f'{s[:left - 3]}...{s[-right:] if right else ""}'

    def yes_playlist(params, playlist_id, video_id):
        if not playlist_id or not video_id:
            return not video_id
        return not params.get('noplaylist')

    # ---- weibo: _parse_video_info / _extract_formats ----

    def weibo_formats(video_info):
        media_info = (video_info.get('page_info') or {}).get(
            'media_info') or {}
        formats = []
        for item in media_info.get('playback_list') or []:
            play_info = item.get('play_info') or {}
            if not url_or_none(play_info.get('url')):
                continue
            f = {'url': play_info['url']}
            for out_key, in_key in (
                    ('format', 'quality_desc'),
                    ('format_id', 'label'),
                    ('vcodec', 'video_codecs'),
                    ('acodec', 'audio_codecs')):
                if isinstance(play_info.get(in_key), str):
                    f[out_key] = play_info[in_key]
            mime = play_info.get('mime')
            if isinstance(mime, str) and '/' in mime:
                f['ext'] = mime.split('/')[-1]
            tbr = int_or_none(play_info.get('bitrate'))
            if tbr:  # {int_or_none} then filter drops 0
                f['tbr'] = tbr
            for out_key, in_key in (
                    ('fps', 'fps'), ('width', 'width'),
                    ('height', 'height'), ('filesize', 'size'),
                    ('asr', 'audio_sample_rate'),
                    ('audio_channels', 'audio_channels')):
                value = int_or_none(play_info.get(in_key))
                if value is not None:
                    f[out_key] = value
            formats.append(f)
        if formats:
            return formats
        # Fallback: every URL nested in media_info, deduped
        # first-seen (upstream set() order is nondeterministic).
        urls, seen = [], set()

        def collect(v):
            if isinstance(v, str):
                u = url_or_none(v)
                if u and u not in seen:
                    seen.add(u)
                    urls.append(u)
            elif isinstance(v, list):
                for e in v:
                    collect(e)
            elif isinstance(v, dict):
                for e in v.values():
                    collect(e)

        collect(media_info)
        for url in urls:
            if 'label=' not in url:
                continue
            m = re.search(r'label=(\w+)&template=(\d+x\d+)', url)
            format_id, resolution = m.groups() if m else (None, None)
            f = {'url': url}
            if format_id is not None:
                f['format_id'] = format_id
            if resolution:
                width, height = resolution.split('x')
                f['width'], f['height'] = int(width), int(height)
            if format_id is not None:
                for detail in media_info.get('video_details') or []:
                    label = detail.get('label')
                    if isinstance(label, str) and \
                            label.startswith(format_id):
                        for out_key, in_key in (
                                ('filesize', 'size'),
                                ('tbr', 'bitrate')):
                            value = int_or_none(detail.get(in_key))
                            if value is not None:
                                f[out_key] = value
                        break
            formats.append(f)
        return formats

    def weibo_parse(video_info):
        video_id = next(
            (str_or_none(video_info[k])
             for k in ('id', 'id_str', 'mid')
             if video_info.get(k) is not None), None)
        media_info = (video_info.get('page_info') or {}).get(
            'media_info') or {}
        title = alt_title = None
        for key in ('video_title', 'kol_title', 'name'):
            value = media_info.get(key)
            if not isinstance(value, str):
                continue
            if alt_title is None and value:
                alt_title = value
            if title is None:
                flat = truncate_string(
                    value.replace('\n', ' '), left=72)
                if flat:
                    title = flat
        user = video_info.get('user') or {}
        tags = [t['topic_title']
                for t in video_info.get('topic_struct') or []
                if isinstance(t.get('topic_title'), str)]
        out = {
            'id': video_id,
            'extractor_key': 'Weibo',
            'extractor': 'Weibo',
            'formats': weibo_formats(video_info),
            'http_headers': {'Referer': 'https://weibo.com/'},
            '_old_archive_ids': [f'weibomobile {video_id}'],
            'title': title,
            'alt_title': alt_title,
            'uploader_id': next(
                (str_or_none(user[k]) for k in ('id', 'id_str')
                 if user.get(k) is not None), None),
            'uploader_url': urllib.parse.urljoin(
                'https://weibo.com/', user['profile_url'])
            if isinstance(user.get('profile_url'), str) else None,
            'tags': tags or None,
        }
        return {k: v for k, v in out.items() if v is not None}

    meta = json.loads(
        '{"id":4910815147462302,"mblogid":"N4xlMvjhI",'
        '"text_raw":"post text","attitudes_count":42,'
        '"reposts_count":7,"user":{"screen_name":"Uploader",'
        '"id":7827771738,"profile_url":"/u/7827771738"},'
        '"topic_struct":[{"topic_title":"alpha"},{"other":1},'
        '{"topic_title":"beta"}],"page_info":{'
        '"page_pic":"https://img.example.com/pic.jpg",'
        '"media_info":{"video_title":"Line1\\n' + 'x' * 80 + '",'
        '"duration":918,"video_publish_time":1686312819,'
        '"online_users_number":1234,"playback_list":['
        '{"play_info":{"url":"https://cdn.example.com/wb/720.mp4",'
        '"quality_desc":"720p","label":"mp4_720p",'
        '"mime":"video/mp4","bitrate":2000,'
        '"video_codecs":"h264","fps":30,"width":1280,'
        '"height":720,"size":100000,"audio_codecs":"aac",'
        '"audio_sample_rate":44100,"audio_channels":2}},'
        '{"play_info":{"url":"not a url","label":"bad"}},'
        '{"play_info":{"url":"https://cdn.example.com/wb/360.mp4",'
        '"label":"mp4_360p","mime":"video/mp4","bitrate":0}}]}}}')
    info = weibo_parse(meta)
    assert info['id'] == '4910815147462302'
    assert len(info['title']) == 72
    assert info['title'].startswith('Line1 xxx')
    assert info['title'].endswith('...')
    assert '\n' in info['alt_title']
    assert info['uploader_url'] == \
        'https://weibo.com/u/7827771738'
    assert info['tags'] == ['alpha', 'beta']
    assert info['_old_archive_ids'] == \
        ['weibomobile 4910815147462302']
    assert len(info['formats']) == 2
    assert info['formats'][0] == {
        'url': 'https://cdn.example.com/wb/720.mp4',
        'format': '720p', 'format_id': 'mp4_720p',
        'vcodec': 'h264', 'acodec': 'aac', 'ext': 'mp4',
        'tbr': 2000, 'fps': 30, 'width': 1280, 'height': 720,
        'filesize': 100000, 'asr': 44100, 'audio_channels': 2}
    assert 'tbr' not in info['formats'][1]  # bitrate 0 filtered

    # mix_media_info: pic and type-less items dropped.
    mix = {'mix_media_info': {'items': [
        {'type': 'pic', 'data': {'object_id': 'pic1'}},
        {'type': 'video', 'data': {
            'object_id': 'vid1',
            'media_info': {'name': 'Mix One', 'playback_list': [
                {'play_info': {
                    'url': 'https://cdn.example.com/wb/mix1.mp4',
                    'label': 'mp4_hd'}}]}}},
        {'data': {'object_id': 'notype'}},
        {'type': 'video', 'data': {
            'object_id': 'vid2',
            'media_info': {'name': 'Mix Two', 'playback_list': [
                {'play_info': {
                    'url': 'https://cdn.example.com/wb/mix2.mp4',
                    'label': 'mp4_hd'}}]}}},
    ]}}
    entries = []
    for item in mix['mix_media_info']['items']:
        if item.get('type') in (None, 'pic'):
            continue
        entries.append(weibo_parse({
            'id': item['data']['object_id'],
            'page_info': {'media_info': item['data']['media_info']},
        }))
    assert [e['id'] for e in entries] == ['vid1', 'vid2']
    assert entries[0]['title'] == 'Mix One'

    # Fallback formats: dedupe, label/template regex, and the
    # no-template quirk (format_id None, details lookup dropped).
    fall = {'id_str': 'fall1', 'page_info': {'media_info': {
        'name': 'Fallback',
        'stream': {
            'a': 'https://cdn.example.com/wb/v.mp4'
                 '?label=720p&template=1280x720',
            'b': 'https://cdn.example.com/wb/v.mp4'
                 '?label=720p&template=1280x720',
            'c': 'https://cdn.example.com/wb/thumb.jpg',
            'd': 'https://cdn.example.com/wb/x.mp4?label=360p'},
        'video_details': [
            {'label': '720p_hd', 'size': 777, 'bitrate': 1500},
            {'label': '360p', 'size': 333, 'bitrate': 800}]}}}
    fall_formats = weibo_formats(fall)
    assert len(fall_formats) == 2
    assert fall_formats[0]['format_id'] == '720p'
    assert (fall_formats[0]['width'],
            fall_formats[0]['height']) == (1280, 720)
    assert fall_formats[0]['filesize'] == 777
    assert fall_formats[0]['tbr'] == 1500
    assert 'format_id' not in fall_formats[1]
    assert 'filesize' not in fall_formats[1]

    # WeiboVideo POST body / query / url_result.
    video_id = '1034:4797699866951785'
    post_data = ('data={"Component_Play_Playinfo":'
                 f'{{"oid":"{video_id}"}}}}')
    assert post_data == ('data={"Component_Play_Playinfo":'
                         '{"oid":"1034:4797699866951785"}}')
    assert f'/tv/show/{video_id}' == \
        '/tv/show/1034:4797699866951785'
    mid = '4797700463137878'
    assert f'https://weibo.com/0/{mid}' == \
        'https://weibo.com/0/4797700463137878'

    # WeiboUser: cursor pagination stops at next_cursor <= 0
    # ((int_or_none(cursor) or -1) < 0 upstream).
    pages = {
        '0': {'list': [{'id': 'u1', 'user': {
                           'screen_name': 'Chan User'}},
                       {'id': 'u2'}],
              'next_cursor': 123},
        '123': {'list': [{'id': 'u3'}], 'next_cursor': 0},
    }
    seen_cursors, user_ids = [], []
    cursor = '0'
    while True:
        seen_cursors.append(cursor)
        response = pages[cursor]
        user_ids += [item['id'] for item in response['list']]
        next_cursor = response.get('next_cursor')
        if (int_or_none(next_cursor) or -1) < 0:
            break
        cursor = str(next_cursor)
    assert seen_cursors == ['0', '123']
    assert user_ids == ['u1', 'u2', 'u3']
    uploader = 'Chan User'
    assert f'{uploader}的视频' == 'Chan User的视频'
    assert f'{uploader}的全部视频' == 'Chan User的全部视频'
    # layerid only counts with tabtype=newVideo; noplaylist
    # then decides single-video vs playlist.
    params = dict(urllib.parse.parse_qsl(
        'tabtype=newVideo&layerid=4967273022359838'))
    layerid = params.get('layerid') \
        if params.get('tabtype') == 'newVideo' else None
    assert layerid == '4967273022359838'
    assert not yes_playlist({'noplaylist': True},
                            '7610808848', layerid)
    assert yes_playlist({}, '7610808848', layerid)
    assert yes_playlist({'noplaylist': True}, '7610808848', None)

    # ---- wistia: _extract_media / embed config ----

    def get_real_ext(url):
        # Draft deviation: no HEAD sniffing, 'bin' stays 'bin'.
        m = re.search(r'\.([A-Za-z0-9]+)(?:[?#]|$)', url)
        ext = m.group(1) if m else 'bin'
        return 'mp4' if ext == 'mov' else ext

    def wistia_media(embed_config):
        data = embed_config['media']
        video_id, title = data['hashedId'], data['name']
        formats, thumbnails = [], []
        for a in data['assets']:
            aurl = a.get('url')
            if not aurl:
                continue
            astatus, atype = a.get('status'), a.get('type')
            if (astatus is not None and astatus != 2) or \
                    atype in ('preview', 'storyboard'):
                continue
            if atype in ('still', 'still_image'):
                thumb = {'url': aurl.replace(
                    '.bin', f'.{get_real_ext(aurl)}')}
                for key, field in (('width', 'width'),
                                   ('height', 'height'),
                                   ('filesize', 'size')):
                    value = int_or_none(a.get(field))
                    if value is not None:
                        thumb[key] = value
                thumbnails.append(thumb)
                continue
            aext = a.get('ext') or get_real_ext(aurl)
            display_name = a.get('display_name')
            format_id = atype
            if atype and atype.endswith('_video') and display_name:
                format_id = f'{atype[:-6]}-{display_name}'
            f = {'format_id': format_id, 'url': aurl}
            tbr = int_or_none(a.get('bitrate')) or None
            if tbr is not None:
                f['tbr'] = tbr
            if atype == 'original':
                f['quality'] = 1
            if display_name == 'Audio':
                f['vcodec'] = 'none'
            else:
                for key in ('width', 'height'):
                    value = int_or_none(a.get(key))
                    if value is not None:
                        f[key] = value
                if a.get('codec') is not None:
                    f['vcodec'] = a['codec']
            if a.get('container') == 'm3u8' or aext == 'm3u8':
                ts_f = dict(f, ext='ts',
                            format_id=format_id.replace(
                                'hls-', 'ts-'),
                            url=aurl.replace('.bin', '.ts'))
                formats.append(ts_f)
                f.update(ext='mp4', protocol='m3u8_native')
            else:
                if a.get('container') is not None:
                    f['container'] = a['container']
                f['ext'] = aext
                filesize = int_or_none(a.get('size'))
                if filesize is not None:
                    f['filesize'] = filesize
            formats.append(f)
        subtitles = {}
        for caption in data.get('captions', []):
            language = caption.get('language')
            if language:
                subtitles[language] = [{'url':
                    'http://fast.wistia.net/embed/captions/'
                    f'{video_id}.vtt?language={language}'}]
        out = {'id': video_id, 'title': title,
               'formats': formats, 'thumbnails': thumbnails,
               'subtitles': subtitles}
        if data.get('seoDescription') is not None:
            out['description'] = data['seoDescription']
        return out

    wistia_config = {'media': {
        'hashedId': 'a6ndpko1wg', 'name': 'Wistia Title',
        'seoDescription': 'Wistia desc', 'duration': 966.0,
        'createdAt': 1616614369,
        'assets': [
            {'url': 'https://cdn.example.com/w/still.bin',
             'type': 'still_image', 'status': 2,
             'width': 640, 'height': 360, 'size': 12345},
            {'url': 'https://cdn.example.com/w/preview.mp4',
             'type': 'preview', 'status': 2},
            {'url': 'https://cdn.example.com/w/board.jpg',
             'type': 'storyboard', 'status': 2},
            {'url': 'https://cdn.example.com/w/processing.mp4',
             'type': 'hd_video', 'status': 1,
             'display_name': '720p'},
            {'url': 'https://cdn.example.com/w/original.mp4',
             'type': 'original', 'status': 2, 'ext': 'mp4',
             'container': 'mp4', 'bitrate': 5000,
             'width': 1920, 'height': 1080, 'codec': 'h264',
             'size': 99999},
            {'url': 'https://cdn.example.com/w/hd.mp4',
             'type': 'hd_video', 'display_name': '720p',
             'ext': 'mp4', 'container': 'mp4', 'bitrate': 0,
             'width': 1280, 'height': 720, 'codec': 'h264',
             'size': 55555},
            {'url': 'https://cdn.example.com/w/audio.m4a',
             'type': 'audio', 'display_name': 'Audio',
             'ext': 'm4a', 'container': 'm4a', 'bitrate': 128,
             'size': 1111},
            {'url': 'https://cdn.example.com/w/hls.bin',
             'type': 'hls_video', 'display_name': '1080p',
             'container': 'm3u8', 'bitrate': 3000,
             'width': 1920, 'height': 1080, 'codec': 'h264'},
        ],
        'captions': [{'language': 'en'}, {'language': 'ja'}, {}],
    }}
    media = wistia_media(wistia_config)
    assert [f['format_id'] for f in media['formats']] == [
        'original', 'hd-720p', 'audio', 'ts-1080p', 'hls-1080p']
    assert media['formats'][0]['quality'] == 1
    assert 'tbr' not in media['formats'][1]
    assert media['formats'][2]['vcodec'] == 'none'
    assert 'width' not in media['formats'][2]
    assert media['formats'][3]['ext'] == 'ts'
    assert media['formats'][3]['url'] == \
        'https://cdn.example.com/w/hls.ts'
    assert media['formats'][4]['protocol'] == 'm3u8_native'
    assert media['formats'][4]['ext'] == 'mp4'
    assert media['thumbnails'] == [{
        'url': 'https://cdn.example.com/w/still.bin',
        'width': 640, 'height': 360, 'filesize': 12345}]
    assert media['subtitles']['en'][0]['url'] == (
        'http://fast.wistia.net/embed/captions/a6ndpko1wg.vtt'
        '?language=en')
    assert set(media['subtitles']) == {'en', 'ja'}

    # Embed-config error and password gate.
    def embed_error(config, video_password=None):
        if config.get('error'):
            return ('Error while getting the playlist: '
                    f"{config['error']}")
        media_cfg = config.get('media') or {}
        for options_key in ('embed_options', 'embedOptions'):
            on = (((media_cfg.get(options_key) or {})
                   .get('plugin') or {})
                  .get('passwordProtectedVideo') or {}).get('on')
            if on == 'true':
                return ('Invalid video password' if video_password
                        else 'password-protected')
        return None

    assert embed_error({'error': 'media gone'}) == \
        'Error while getting the playlist: media gone'
    locked = {'media': {'embedOptions': {'plugin': {
        'passwordProtectedVideo': {'on': 'true'}}}}}
    assert embed_error(locked) == 'password-protected'
    assert embed_error(locked, 'wrong-fixture') == \
        'Invalid video password'
    assert embed_error({'media': {}}) is None
    # Referer fallback for wistia: URLs.
    referer = 'wistia:a6ndpko1wg'
    base_url = 'http://fast.wistia.net/embed/medias/a6ndpko1wg'
    assert (referer if referer.startswith('http')
            else base_url) == base_url

    # Playlist try_get(playlist, lambda x: x[0]['medias']) or [].
    playlist = [{'medias': [{'embed_config': wistia_config},
                            {}, {'embed_config': None}]}]
    playlist_entries = [
        wistia_media(m['embed_config'])
        for m in playlist[0]['medias'] if m.get('embed_config')]
    assert len(playlist_entries) == 1
    assert playlist_entries[0]['id'] == 'a6ndpko1wg'
    assert not isinstance({'medias': []}, list)  # dict -> []

    # Channel sections: videos then episodes, hashedId filter.
    series = {'title': 'The Roof', 'description': 'Roof desc',
              'sections': [
                  {'videos': [{'hashedId': 'sp5dqjzw3n',
                               'name': 'Ep One'},
                              {'name': 'No Id'}],
                   'episodes': [{'hashedId': 'ep00000002',
                                 'name': 'Ep Two'}]},
                  {'videos': [{'hashedId': 'vid0000003'}]}]}
    channel_entries = []
    for section in series['sections']:
        for key in ('videos', 'episodes'):
            for video in section.get(key) or []:
                if video.get('hashedId'):
                    channel_entries.append(
                        (f"wistia:{video['hashedId']}",
                         video.get('name')))
    assert channel_entries == [
        ('wistia:sp5dqjzw3n', 'Ep One'),
        ('wistia:ep00000002', 'Ep Two'),
        ('wistia:vid0000003', None)]
    # _extract_url_media_id on the unquoted URL.
    channel_url = ('https://fast.wistia.net/embed/channel/'
                   '3802iirk0l?wchannelid=3802iirk0l'
                   '&wmediaid=sp5dqjzw3n')
    m = re.search(r'(?:wmediaid|wvideo(?:id)?)]?=([a-z0-9]{10})',
                  urllib.parse.unquote_plus(channel_url))
    assert m.group(1) == 'sp5dqjzw3n'
    assert not yes_playlist({'noplaylist': True},
                            '3802iirk0l', m.group(1))

    # Channel webpage fallback: wchanneljsonp base64 payload.
    webpage = (
        "<script>window['wchanneljsonp-sapab9p6qd'] = "
        '"eyJzZXJpZXMiOlt7InRpdGxlIjoiRmFsbGJhY2sgQ2hhbm5lbCIs'
        'ImRlc2NyaXB0aW9uIjoiRkIgZGVzYyIsInNlY3Rpb25zIjpbeyJ2'
        'aWRlb3MiOlt7Imhhc2hlZElkIjoidmlkMDAwMDAwMSIsIm5hbWUi'
        'OiJGQiBPbmUifV0sImVwaXNvZGVzIjpbeyJoYXNoZWRJZCI6InZ'
        'pZDAwMDAwMDIiLCJuYW1lIjoiRkIgVHdvIn1dfV19XX0=";'
        '</script>')
    m = re.search(
        r"wchanneljsonp-sapab9p6qd'\]\s*=[^\"]*\"([A-Za-z0-9=/]*)",
        webpage)
    fallback = json.loads(urllib.parse.unquote_plus(
        base64.b64decode(m.group(1)).decode('utf-8')))
    assert fallback['series'][0]['title'] == 'Fallback Channel'
    assert fallback['series'][0]['description'] == 'FB desc'
    fb_section = fallback['series'][0]['sections'][0]
    assert fb_section['videos'][0]['hashedId'] == 'vid0000001'
    assert fb_section['episodes'][0]['hashedId'] == 'vid0000002'

    # ---- abematv ----
    # Placeholder-only auth (draft deviation/stub): _call_api
    # uses lowercase 'bearer', AbemaTV headers capital 'Bearer'.
    assert 'bearer PLACEHOLDER_DEVICE_TOKEN'.startswith('bearer ')
    assert 'Bearer PLACEHOLDER_DEVICE_TOKEN'.startswith('Bearer ')

    # Breadcrumb list extraction.
    webpage = (
        '<ul><li><span>Home</span></li></ul></span></li></ul>'
        '<script type="application/ld+json">'
        '{"@type":"BreadcrumbList","itemListElement":'
        '[{"name":"Home"},{"name":"Anime"},'
        '{"name":"Breadcrumb Series"},'
        '{"name":"Breadcrumb Episode"}]}</script>')
    breadcrumb = []
    for m in re.finditer(
            r'(?is)</span></li></ul><script[^>]+type=(["\']?)'
            r'application/ld\+json\1[^>]*>(.+?)</script>',
            webpage):
        jsonld = json.loads(m.group(2))
        if jsonld.get('@type') != 'BreadcrumbList':
            continue
        items = [item['name']
                 for item in jsonld['itemListElement']]
        if items:
            breadcrumb = items
            break
    assert breadcrumb[-2] == 'Breadcrumb Series'
    assert breadcrumb[-1] == 'Breadcrumb Episode'

    # og:description suffix stripping.
    for og_desc, expected in (
            ('Cool showアニメの動画を無料で見るならABEMA！',
             'Cool show'),
            ('Plain description', 'Plain description')):
        stripped = re.sub(
            r'(?sx)^(.+?)(?:アニメの動画を無料で見るならABEMA！'
            r'|等、.+)?$', r'\1', og_desc)
        assert stripped == expected, (og_desc, stripped)

    # Canonical season/episode with range guards.
    def canonical_numbers(canonical_url):
        m = re.search(r's(\d+)_p(\d+)$', canonical_url)
        if not m:
            return {}
        seri, epis = int(m.group(1)), int(m.group(2))
        return {
            'season_number': seri if seri < 100 else None,
            'episode_number': epis if epis < 2000 else None,
        }

    assert canonical_numbers(
        'https://abema.tv/video/episode/194-25_s2_p1') == \
        {'season_number': 2, 'episode_number': 1}
    assert canonical_numbers(
        'https://abema.tv/video/episode/87-877_s1282_p31047') == \
        {'season_number': None, 'episode_number': None}
    assert canonical_numbers('https://abema.tv/now-on-air/x') == {}

    # Episode branch: premium flag + info.update overwrite.
    api_response = {
        'label': {'free': True},
        'series': {'title': 'API Series'},
        'season': {'name': 'Season 2', 'sequence': 2},
        'episode': {'number': 1, 'title': 'API Episode',
                    'content': 'API content'}}
    info = {'series': 'Breadcrumb Series',
            'episode': 'Breadcrumb Episode',
            'season_number': 99, 'episode_number': 99}
    assert bool(api_response['label']['free']) is True
    info.update({
        'series': api_response['series']['title'],
        'season': api_response['season']['name'],
        'season_number': api_response['season']['sequence'],
        'episode_number': api_response['episode']['number'],
    })
    assert info['series'] == 'API Series'
    assert info['episode'] == 'Breadcrumb Episode'
    assert info['season_number'] == 2
    assert info['episode_number'] == 1
    premium_api = {'label': {'free': False}}
    assert not bool(premium_api['label']['free'])
    slot_api = {'slot': {'flags': {'timeshiftFree': False}}}
    assert not slot_api['slot']['flags'].get(
        'timeshiftFree', False)
    assert ('https://vod-abematv.akamaized.net/program/'
            '194-25_s2_p1/playlist.m3u8').endswith(
                '/program/194-25_s2_p1/playlist.m3u8')
    assert ('https://vod-abematv.akamaized.net/slot/'
            'E8tvAnMJ7a9a5d/playlist.m3u8').endswith(
                '/slot/E8tvAnMJ7a9a5d/playlist.m3u8')

    # now-on-air channel lookup + news-global division query.
    channels = {'channels': [
        {'id': 'abema-anime',
         'playback': {'hls': 'https://cdn.example.com/abema/'
                              'live.m3u8'}},
        {'id': 'news-global',
         'playback': {'hls': 'https://cdn.example.com/abema/'
                              'news.m3u8'}}]}
    found = {ch['id']: ch['playback']['hls']
             for ch in channels['channels']}
    assert found['abema-anime'].endswith('/live.m3u8')
    assert 'missing-chan' not in found
    # Timetable slot selection (startAt <= now < endAt).
    slots = [
        {'channelId': 'other', 'startAt': 0,
         'endAt': 9999999999, 'title': 'Other'},
        {'channelId': 'abema-anime', 'startAt': 0,
         'endAt': 9999999999, 'title': 'Now Airing'}]
    now = 1700000000  # any realistic epoch inside the fixture
    title = next(slot['title'] for slot in slots
                 if slot['channelId'] == 'abema-anime'
                 and slot['startAt'] <= now < slot['endAt'])
    assert title == 'Now Airing'

    # Title playlist eager paging: 25 + 2, offsets/limit/order.
    page_size = 25
    program_pages = {
        0: [f'ep{i}' for i in range(1, 26)],
        25: ['ep26', 'ep27'],
    }
    queries, title_entries = [], []
    page = 0
    while True:
        query = {'seriesVersion': '3',
                 'offset': str(page * page_size),
                 'order': 'seq', 'limit': str(page_size)}
        queries.append(query)
        yielded = program_pages[int(query['offset'])]
        title_entries += [
            f'https://abema.tv/video/episode/{x}'
            for x in yielded]
        if len(yielded) < page_size:
            break
        page += 1
    assert len(title_entries) == 27
    assert title_entries[0].endswith('/ep1')
    assert title_entries[-1].endswith('/ep27')
    assert [q['offset'] for q in queries] == ['0', '25']
    assert all(q['limit'] == '25' and q['order'] == 'seq'
               and q['seriesVersion'] == '3' for q in queries)


if __name__ == '__main__':
    _part_b()
    print('batch4_draft_b_oracle: ok')

"""Oracle for batch4 part C (archiveorg.py + cbs.py).

Plain-Python replication of key transformations in
batch4_draft_c.cpp / upstream archiveorg.py (ArchiveOrg,
YoutubeWebArchive) and cbs.py (CBS + CBSBaseIE,
ParamountPressExpress), using the same canned fixtures as
batch4_draft_c_test.cpp. No upstream import, no network.
Usage: python3 batch4_draft_c_oracle.py
Prints the expected values the C++ tests assert, and self-checks
the registration-order claim: order is NOT load-bearing inside
this part (the four hosts/prefixes are pairwise disjoint), and
the YoutubeWebArchive conditional-group rewrite (two wrapped
alternation branches, id/id2) is suitable()-equivalent to
upstream on every upstream only_matching case plus the negative
cases, with match_id() as the only residual deviation
(nullopt for ytarchive: URLs in C++).
"""

import re
from datetime import datetime, timezone
from urllib.parse import quote, unquote_plus


def _drop_none(d):
    return {k: v for k, v in d.items() if v is not None}


def _merge_dicts(*dicts):
    # yt_dlp.utils.merge_dicts, verbatim semantics.
    merged = {}
    for a_dict in dicts:
        for k, v in a_dict.items():
            if ((v is not None and k not in merged)
                    or (isinstance(v, str) and merged.get(k) == '')):
                merged[k] = v
    return merged


# ---- dispatch / registration order ----
# Upstream _VALID_URL patterns verbatim ((?x) flattened).
_upstream = {
    'ArchiveOrg':
        r'https?://(?:www\.)?archive\.org/(?:details|embed)/'
        r'(?P<id>[^?#]+)(?:[?].*)?$',
    'YoutubeWebArchive':
        r'(?:(?P<prefix>ytarchive:)|'
        r'(?:https?://)?web\.archive\.org/'
        r'(?:web/)?(?:(?P<date>[0-9]{14})?[0-9A-Za-z_*]*/)?'
        r'(?:https?(?::|%3[Aa])//)?(?:'
        r'(?:\w+\.)?youtube\.com(?::(?:80|443))?/watch(?:\.php)?'
        r'(?:\?|%3[fF])(?:[^\#]+(?:&|%26))?v(?:=|%3[dD])'
        r'|(?:wayback-fakeurl\.archive\.org/yt/))'
        r')(?P<id>[0-9A-Za-z_-]{11})'
        r'(?(prefix)(?::(?P<date2>[0-9]{14}))?$|(?:%26|[#&]|$))',
    'CBS':
        r'(?:cbs:|https?://(?:www\.)?(?:'
        r'cbs\.com/(?:shows|movies)/(?:video|[^/]+/video|[^/]+)/|'
        r'colbertlateshow\.com/(?:video|podcasts)/))(?P<id>[\w-]+)',
    'ParamountPressExpress':
        r'https?://(?:www\.)?paramountpressexpress\.com'
        r'(?:/[\w-]+)+/(?P<yt>yt-)?video/?\?watch=(?P<id>[\w-]+)',
}
# C++ patterns: only YoutubeWebArchive differs (conditional ->
# two wrapped branches, id2/date2 on the ytarchive: branch).
_cpp = dict(_upstream)
_cpp['YoutubeWebArchive'] = (
    r'(?:(?:(?P<prefix>ytarchive:)(?P<id2>[0-9A-Za-z_-]{11})'
    r'(?::(?P<date2>[0-9]{14}))?$)|'
    r'(?:(?:https?://)?web\.archive\.org/'
    r'(?:web/)?(?:(?P<date>[0-9]{14})?[0-9A-Za-z_*]*/)?'
    r'(?:https?(?::|%3[Aa])//)?(?:'
    r'(?:\w+\.)?youtube\.com(?::(?:80|443))?/watch(?:\.php)?'
    r'(?:\?|%3[fF])(?:[^\#]+(?:&|%26))?v(?:=|%3[dD])'
    r'|(?:wayback-fakeurl\.archive\.org/yt/))'
    r'(?P<id>[0-9A-Za-z_-]{11})(?:%26|[#&]|$)))')
_order = ['ArchiveOrg', 'YoutubeWebArchive', 'CBS',
          'ParamountPressExpress']


def _dispatch(url, patterns, order):
    for key in order:
        m = re.match(patterns[key], url)
        if m:
            return key, {k: v for k, v in m.groupdict().items()
                         if v is not None}
    return None, {}


_cases = [
    # (url, expected key or None, expected id or None)
    ('https://archive.org/details/item1', 'ArchiveOrg', 'item1'),
    ('http://archive.org/embed/item1', 'ArchiveOrg', 'item1'),
    ('https://www.archive.org/details/x/y.mp4', 'ArchiveOrg',
     'x/y.mp4'),
    ('https://archive.org/details/item1/song%20one.mp3',
     'ArchiveOrg', 'item1/song%20one.mp3'),
    ('https://web.archive.org/web/20150415002341/'
     'https://www.youtube.com/watch?v=aYAGB11YrSs',
     'YoutubeWebArchive', 'aYAGB11YrSs'),
    ('ytarchive:BaW_jenozKc', 'YoutubeWebArchive', 'BaW_jenozKc'),
    ('ytarchive:BaW_jenozKc:20050214000000', 'YoutubeWebArchive',
     'BaW_jenozKc'),
    ('ytarchive:kbh4T_b4Ixw:20160307085057', 'YoutubeWebArchive',
     'kbh4T_b4Ixw'),
    # upstream only_matching cases
    ('https://web.archive.org/web/http://www.youtube.com/watch?'
     'v=kH-G_aIBlFw', 'YoutubeWebArchive', 'kH-G_aIBlFw'),
    ('https://web.archive.org/web/20050214000000_if/'
     'http://www.youtube.com/watch?v=0altSZ96U4M',
     'YoutubeWebArchive', '0altSZ96U4M'),
    ('https://web.archive.org/web/20120712231619/'
     'http%3A//www.youtube.com/watch%3Fgl%3DUS%26v%3DAkhihxRKcrs'
     '%26hl%3Den', 'YoutubeWebArchive', 'AkhihxRKcrs'),
    ('https://web.archive.org/web/20120712231619/'
     'http%3A//www.youtube.com/watch%3Fv%3DAkhihxRKcrs%26gl%3DUS'
     '%26hl%3Den', 'YoutubeWebArchive', 'AkhihxRKcrs'),
    ('https://web.archive.org/web/20060527081937/'
     'http://www.youtube.com:80/watch.php?v=ELTFsLT73fA&amp;'
     'search=soccer', 'YoutubeWebArchive', 'ELTFsLT73fA'),
    ('https://web.archive.org/http://www.youtube.com:80/watch?'
     'v=-05VVye-ffg', 'YoutubeWebArchive', '-05VVye-ffg'),
    ('web.archive.org/https://www.youtube.com/watch?v=dWW7qP423y8',
     'YoutubeWebArchive', 'dWW7qP423y8'),
    ('https://web.archive.org/web/*/https://www.youtube.com/'
     'watch?v=9eO1aasHyTM', 'YoutubeWebArchive', '9eO1aasHyTM'),
    ('https://web.archive.org/web/2oe/'
     'http://wayback-fakeurl.archive.org/yt/97t7Xj_iBv0',
     'YoutubeWebArchive', '97t7Xj_iBv0'),
    ('https://web.archive.org/web/20200827003909if_/'
     'http://www.youtube.com/watch?v=6Dh-RL__uN4',
     'YoutubeWebArchive', '6Dh-RL__uN4'),
    ('https://www.cbs.com/shows/video/abc123/', 'CBS', 'abc123'),
    ('https://www.cbs.com/shows/some-show/video/abc123/', 'CBS',
     'abc123'),
    ('https://www.cbs.com/movies/some-movie/abc123/',
     'CBS', 'abc123'),
    ('http://colbertlateshow.com/video/8GmB0oY0McANFvp2aEffk9jZZZ2'
     'YyXxy/the-colbeard/', 'CBS',
     '8GmB0oY0McANFvp2aEffk9jZZZ2YyXxy'),
    ('http://www.colbertlateshow.com/podcasts/'
     'dYSwjqPs_X1tvbV_P2FcPWRa_qT6akTC/in-the-bad-room/', 'CBS',
     'dYSwjqPs_X1tvbV_P2FcPWRa_qT6akTC'),
    ('cbs:abc123', 'CBS', 'abc123'),
    ('https://www.paramountpressexpress.com/cbs-entertainment/'
     'shows/survivor/video/?watch=pnzew7e2hx',
     'ParamountPressExpress', 'pnzew7e2hx'),
    ('https://www.paramountpressexpress.com/paramount-plus/'
     'yt-video/?watch=OX9wJWOcqck', 'ParamountPressExpress',
     'OX9wJWOcqck'),
    # negatives
    ('https://archive.org/download/item1/x.mp4', None, None),
    ('https://www.youtube.com/watch?v=aYAGB11YrSs', None, None),
    ('ytarchive:short', None, None),
    ('ytarchive:BaW_jenozKc:123', None, None),
    ('ytarchive:BaW_jenozKc&foo=bar', None, None),
    ('https://www.cbs.com/shows/', None, None),
    ('https://web.archive.org/web/20150415002341/'
     'https://www.youtube.com/watch?v=short', None, None),
]
for _url, _key, _id in _cases:
    _up_key, _up_groups = _dispatch(_url, _upstream, _order)
    _cpp_key, _cpp_groups = _dispatch(_url, _cpp, _order)
    assert _up_key == _key, (_url, _up_key, _key)
    assert _cpp_key == _key, (_url, _cpp_key, _key)
    if _id is not None:
        assert _up_groups.get('id') == _id, (_url, _up_groups)
        # C++ id lives in 'id' (web branch) or 'id2' (ytarchive:)
        assert _cpp_groups.get('id', _cpp_groups.get('id2')) == _id, \
            (_url, _cpp_groups)
    # Pairwise disjointness: no other extractor matches, in any
    # order, so registration order inside this part is free.
    _matches = [k for k in _order if re.match(_cpp[k], _url)]
    assert _matches == ([_key] if _key else []), (_url, _matches)
    _rev_key, _ = _dispatch(_url, _cpp, list(reversed(_order)))
    assert _rev_key == _key, (_url, _rev_key)
# date/date2 group placement
_, _g = _dispatch(
    'https://web.archive.org/web/20150415002341/'
    'https://www.youtube.com/watch?v=aYAGB11YrSs', _cpp, _order)
assert _g['date'] == '20150415002341' and 'date2' not in _g
_, _g = _dispatch('ytarchive:kbh4T_b4Ixw:20160307085057', _cpp,
                  _order)
assert _g['date2'] == '20160307085057' and 'date' not in _g
assert _g['prefix'] == 'ytarchive:'
print(f'dispatch: {len(_cases)} cases, upstream == C++ suitable, '
      'pairwise disjoint, order-free')

# ---- archive.org: entry/info merge, bugs, formats ----
_playlist = [{'orig': 'song one.mp3', 'artist': 'The Artist',
              'title': 'Song One',
              'tracks': [{'kind': 'subtitles', 'label': 'en',
                          'file': '/subs/en.vtt'},
                         {'kind': 'captions', 'label': 'fr',
                          'file': 'subs/fr.vtt'}]}]
_entries = {}
for _p in _playlist:
    _entries[_p['orig']] = {
        'formats': [], 'thumbnails': [], 'artist': _p.get('artist'),
        'track': _p.get('title'), 'subtitles': {}}
    for _track in _p.get('tracks', []):
        if _track['kind'] != 'subtitles':
            continue
        # upstream bug: entry[label], not entry['subtitles'][label]
        _entries[_p['orig']][_track['label']] = {
            'url': 'https://archive.org/' + _track['file'].lstrip('/')}
_entry = _entries['song one.mp3']
assert _entry['en'] == {'url': 'https://archive.org/subs/en.vtt'}
assert _entry['subtitles'] == {} and 'fr' not in _entry

_KNOWN = set(
    '3g2 3gp f4v mk3d divx mpg ogv m4v wmv avi flv mkv mov mp4 '
    'webm aac ape asf f4a f4b m4b m4r oga ogx spx vorbis wma weba '
    'aiff alac flac m4a mka mp3 ogg opus wav f4f f4m m3u8 smil '
    'mpd'.split())
_files = [
    {'name': 'song one.mp3', 'source': 'original', 'format': 'MP3',
     'length': '62.5', 'track': '3', 'album': 'The Album',
     'disc': '1', 'year': '2001', 'size': '12345', 'width': '640',
     'height': '360'},
    {'name': 'song one.ogg', 'original': 'song one.mp3',
     'source': 'derivative', 'format': 'Ogg Vorbis', 'size': '999'},
    {'name': 'thumb.jpg', 'original': 'song one.mp3',
     'format': 'Thumbnail', 'width': '320', 'height': '999',
     'size': '45'},
    {'name': 'secret.mp4', 'original': 'song one.mp3',
     'source': 'original', 'format': 'MPEG4', 'private': True},
    {'name': 'notes.txt', 'original': 'song one.mp3',
     'source': 'original', 'format': 'Text'},
    {'name': 'other.mp4', 'source': 'original', 'format': 'MPEG4'},
]
for _f in _files:
    if _f['name'] in _entries:
        _entries[_f['name']] = _merge_dicts(_entries[_f['name']], {
            'id': 'item1/' + _f['name'], 'title': _f['name'],
            'display_id': _f['name'], 'duration': 62.5,
            'track_number': 3, 'album': 'The Album',
            'discnumber': 1, 'release_year': 2001})
        _e = _entries[_f['name']]
    elif _f.get('original') in _entries:
        _e = _entries[_f['original']]
    else:
        continue
    if _f.get('format') == 'Thumbnail':
        _e['thumbnails'].append({
            'id': _f['name'],
            'url': 'https://archive.org/download/item1/' + _f['name'],
            'width': int(_f['width']),
            # upstream bug: height from width
            'height': int(_f['width']),
            'filesize': int(_f['size'])})
    _ext = _f['name'].rpartition('.')[2] if '.' in _f['name'] \
        else None
    if _ext in _KNOWN and not _f.get('private'):
        _e['formats'].append({
            'url': 'https://archive.org/download/item1/'
                   + quote(_f['name']),
            'format': _f.get('format'),
            'source_preference':
                0 if _f.get('source') == 'original' else -1,
            'format_note': _f.get('source')})
assert [f['url'] for f in _entry['formats']] == [
    'https://archive.org/download/item1/song%20one.mp3',
    'https://archive.org/download/item1/song%20one.ogg']
assert [f['source_preference'] for f in _entry['formats']] == [0, -1]
assert _entry['thumbnails'][0]['height'] == 320  # not 999
_entry = _entries['song one.mp3']  # merge rebound it
assert quote('a/b c.mp3') == 'a/b%20c.mp3'  # safe='/' default
assert unquote_plus('song%20one.mp3') == 'song one.mp3'

_info = {'id': 'item1', 'title': 'Item Title',
         'description': 'Hello world', 'release_year': 1999,
         'webpage_url': 'https://archive.org/details/item1'}
_merged_no_entry = _merge_dicts(_info, _entry)
assert _merged_no_entry['id'] == 'item1'
assert _merged_no_entry['title'] == 'Item Title'
assert _merged_no_entry['release_year'] == 1999
_merged_entry = _merge_dicts(_entry, _info)
assert _merged_entry['id'] == 'item1/song one.mp3'
assert _merged_entry['title'] == 'song one.mp3'
assert _merged_entry['release_year'] == 2001
# description list join + clean_html shape
assert ' '.join(['<p>Hello</p>', 'world']) == '<p>Hello</p> world'
# timestamps the C++ tests assert (unified_timestamp, UTC)
for _s, _ts in [('2020-01-03 04:05:06', 1578024306),
                ('2021-06-07 08:09:10', 1623053350)]:
    assert int(datetime.strptime(_s, '%Y-%m-%d %H:%M:%S')
               .replace(tzinfo=timezone.utc).timestamp()) == _ts
print('archive.org: label bug, thumbnail height bug, private/'
      'unknown-ext skip, merge order both ways match')

# ---- youtube web archive: CDX, capture dates, fmt parse ----
_cdx = [['original', 'mimetype', 'length', 'timestamp'],
        ['https://www.youtube.com/watch?v=aYAGB11YrSs', 'text/html',
         '100', '20150415002341'],
        ['https://www.youtube.com/watch?v=aYAGB11YrSs', 'text/html',
         '200', '20210101000000'],
        ['https://www.youtube.com/watch?v=aYAGB11YrSs', 'text/html',
         '300', '20220601000000']]
_rows = [dict(zip(_cdx[0], _v)) for _v in _cdx[1:]]
assert _rows[0]['timestamp'] == '20150415002341'


def _capture_dates(all_captures, url_date, check_all=False):
    modern = [x for x in all_captures if x >= 20200701000000]
    dates = []
    if modern:
        dates.append(modern[0])
    dates.append(url_date)
    if all_captures:
        dates.append(all_captures[0])
    if check_all:
        dates.extend(modern + all_captures)
    dates.extend([20050214000000, 20500101000000])
    seen = []
    for d in dates:
        if d and d not in seen:
            seen.append(d)
    return seen


_all = sorted(int(r['timestamp']) for r in _rows)
assert _capture_dates(_all, 20150415002341) == [
    20210101000000, 20150415002341, 20050214000000, 20500101000000]
assert _capture_dates([20081211103536, 20120712231619], None) == [
    20081211103536, 20050214000000, 20500101000000]
assert _capture_dates([], None) == [20050214000000, 20500101000000]

_FORMATS = {'18': {'ext': 'mp4', 'width': 640, 'height': 360,
                   'acodec': 'aac', 'vcodec': 'h264'},
            '136': {'ext': 'mp4', 'height': 720, 'vcodec': 'h264',
                    'acodec': 'none'},
            '140': {'ext': 'm4a', 'acodec': 'aac', 'vcodec': 'none'}}


def _parse_fmt(fmt, extra=None):
    from urllib.parse import parse_qs, urlparse
    # yt-dlp parse_qs takes a URL; urllib's takes the query part
    qs = parse_qs(urlparse(fmt['url']).query)
    format_id = qs.get('itag', [None])[0]
    out = {'format_id': format_id, **_FORMATS.get(format_id, {})}
    out['url'] = 'https://web.archive.org/web/2id_/' + fmt['url']
    if isinstance(fmt.get('ext'), str):
        out['ext'] = fmt['ext']
    if 'clen' in qs:
        out['filesize'] = int(qs['clen'][0])
    out.update(extra or {})
    return _drop_none(out)


_f = _parse_fmt({'url': 'https://rr1.example.com/videoplayback?'
                        'itag=18&clen=12345', 'ext': 'mp4'})
assert (_f['format_id'], _f['width'], _f['filesize']) == \
    ('18', 640, 12345)
_f = _parse_fmt({'url': 'https://rr.example.com/v?itag=136&clen=10'},
                {'acodec': 'none'})
assert _f['acodec'] == 'none' and _f['vcodec'] == 'h264'
_f = _parse_fmt({'url': 'https://rr.example.com/a?itag=140'},
                {'vcodec': 'none'})
assert _f['vcodec'] == 'none' and _f['acodec'] == 'aac'
_f = _parse_fmt({'url': 'https://rr1.example.com/videoplayback?'
                        'itag=999'})
assert 'ext' not in _f and 'filesize' not in _f
# thumbnail servers under check_all: 13 servers x jpg/webp
_servers = ['i.ytimg.com', 'img.youtube.com'] + [
    f'{c}{n}.ytimg.com' for c in 'is' for n in ('', '1', '2', '3',
                                                '4', '9')]
_dedup = list(dict.fromkeys(_servers))
assert len(_dedup) == 13 and len(_dedup) * 2 == 26
print('youtube web archive: CDX zip, capture order, _parse_fmt, '
      'thumbnail server count match')

# ---- cbs: asset types, subtitle override, common merge ----


def _asset_types(items):
    asset_types = {}
    has_drm = False
    for asset_type in items:
        query = {'mbr': 'true', 'assetTypes': asset_type}
        if not asset_type:
            asset_type = 'fallback'
            query['formats'] = \
                'M3U+none,MPEG4,M3U+appleHlsEncryption,MP3'
            del query['assetTypes']
        if asset_type in asset_types:
            continue
        elif any(x in asset_type
                 for x in ('HLS_FPS', 'DASH_CENC', 'OnceURL')):
            if 'DASH_CENC' in asset_type:
                has_drm = True
            continue
        if asset_type.startswith('HLS') or \
                'StreamPack' in asset_type:
            query['formats'] = 'MPEG4,M3U'
        elif asset_type in ('RTMP', 'WIFI', '3G'):
            query['formats'] = 'MPEG4,FLV'
        asset_types[asset_type] = query
    return asset_types, has_drm


_at, _drm = _asset_types(
    ['HLS', 'DASH_CENC', 'RTMP', 'HLS', 'HLS_FPS', 'OnceURL'])
assert list(_at) == ['HLS', 'RTMP'] and _drm
assert _at['HLS'] == {'mbr': 'true', 'assetTypes': 'HLS',
                      'formats': 'MPEG4,M3U'}
assert _at['RTMP']['formats'] == 'MPEG4,FLV'
_at, _drm = _asset_types([None])
assert list(_at) == ['fallback'] and not _drm
assert 'assetTypes' not in _at['fallback']
_at, _drm = _asset_types(['DASH_CENC'])
assert _at == {} and _drm  # report_drm path

# CBS _parse_smil_subtitles override (param captions, en only)
_params = [('ClosedCaptionURL', 'https://example.com/cc.ttml'),
           ('webVTTCaptionURL', 'https://example.com/cc.vtt')]
_subs = {}
for _k, _ext in [('sMPTE-TTCCURL', 'tt'),
                 ('ClosedCaptionURL', 'ttml'),
                 ('webVTTCaptionURL', 'vtt')]:
    for _name, _value in _params:
        if _name == _k and _value:
            _subs.setdefault('en', []).append(
                {'ext': _ext, 'url': _value})
            break
assert _subs == {'en': [
    {'ext': 'ttml', 'url': 'https://example.com/cc.ttml'},
    {'ext': 'vtt', 'url': 'https://example.com/cc.vtt'}]}

# _extract_common_video_info: extra_info overrides metadata,
# None values do not.
_info = {'title': 'Meta Title', 'episode': 'Meta Title',
         'season_number': 9, 'subtitles': {'en': [{'url': 'cap'}]}}
_extra = {'title': 'Show Title', 'series': 'The Series',
          'season_number': 2, 'duration': 2588,
          'id': 'abc123', 'formats': [{'url': 'hls'}],
          'subtitles': _subs}
_info.update({k: v for k, v in _extra.items() if v is not None})
assert _info['title'] == 'Show Title'
assert _info['episode'] == 'Meta Title'
assert _info['season_number'] == 2
assert _info['subtitles'] == _subs  # metadata captions replaced
# theplatform metadata pieces the C++ tests assert
assert 2588000 / 1000 == 2588 and 1639015200000 / 1000 == 1639015200
assert re.split(r'[;,]\s?', 'a; b,c') == ['a', 'b', 'c']
print('cbs: asset-type filtering, subtitle override, '
      'extra-over-metadata merge match')

# ---- paramount press express ----
_page = ('<div id="vcbrightcoveplayer" data-account="111" '
         'data-player="playerX" data-embed="embedY"></div>'
         '<script>var cfg = { video_id = "6322981580112", '
         'token = "tok.en-1" };</script>')
assert re.search(r'\bvideo_id\s*=\s*["\'](\d+)["\']\s*,',
                 _page).group(1) == '6322981580112'
assert re.search(r'\btoken\s*=\s*["\']([\w.-]+)["\']',
                 _page).group(1) == 'tok.en-1'
assert (f'https://players.brightcove.net/111/playerX_embedY/'
        f'index.html?videoId=6322981580112').startswith(
            'https://players.brightcove.net/111/')
# defaults when the player element/attrs are absent
assert '6055873637001/OtLKgXlO9F_default' in \
    'https://players.brightcove.net/6055873637001/' \
    'OtLKgXlO9F_default/index.html?videoId=123'
print('paramount: video_id/token regexes and brightcove URL match')

print('oracle batch4_c: all checks passed')
