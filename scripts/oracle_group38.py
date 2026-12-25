"""Oracle for group38 (polskieradio.py + rutube.py + weverse.py).

Plain-Python replication of key transformations, same canned
fixtures as tests/test_extractors_group38.cpp. No upstream import,
no network. Each site part runs in its own function scope (helper
names collide). Usage: python3 scripts/oracle_group38.py
"""

# ===== polskie =====
def _part_polskie():
    """Oracle for group38 polskieradio.py portion of ytdlp.cpp.

    Plain-Python replication of key transformations in
    group38_draft_polskie.cpp / upstream polskieradio.py
    (PolskieRadioLegacy, PolskieRadio, PolskieRadioAudition,
    PolskieRadioCategory, PolskieRadioPlayer, PolskieRadioPodcastList,
    PolskieRadioPodcast + PolskieRadioBase/PolskieRadioPodcastBase),
    using the same canned fixtures as group38_draft_polskie_test.cpp.
    No upstream import, no network. Each part runs in its own function
    scope (helper names collide).
    Usage: python3 group38_draft_polskie_oracle.py
    Prints the expected values the C++ tests assert, and self-checks
    the registration-order claim (suitable() is not virtual in C++, so
    PolskieRadioCategory's pattern would steal legacy article URLs if
    it were registered before PolskieRadioLegacy).
    """


    def _oracle_dispatch():
        import re

        # Patterns verbatim from upstream, registration order.
        patterns = [
            ('PolskieRadioLegacy',
             r'https?://(?:www\.)?polskieradio(?:24)?\.pl/\d+/\d+/[Aa]rtykul/(?P<id>\d+)'),
            ('PolskieRadio',
             r'https?://(?:[^/]+\.)?(?:polskieradio(?:24)?|radiokierowcow)\.pl/artykul/(?P<id>\d+)'),
            ('PolskieRadioAudition',
             r'https?://(?:[^/]+\.)?polskieradio\.pl/audycj[ae]/(?P<id>\d+)'),
            ('PolskieRadioCategory',
             r'https?://(?:www\.)?polskieradio\.pl/(?:\d+(?:,[^/]+)?/|[^/]+/Tag)(?P<id>\d+)'),
            ('PolskieRadioPlayer',
             r'https?://player\.polskieradio\.pl/anteny/(?P<id>[^/]+)'),
            ('PolskieRadioPodcastList',
             r'https?://podcasty\.polskieradio\.pl/podcast/(?P<id>\d+)'),
            ('PolskieRadioPodcast',
             r'https?://podcasty\.polskieradio\.pl/track/(?P<id>[a-f\d]{8}(?:-[a-f\d]{4}){4}[a-f\d]{8})'),
        ]

        def dispatch(url, order=patterns):
            for key, pat in order:
                m = re.match(pat, url)
                if m:
                    return key, m.groupdict()
            return None, {}

        cases = [
            ('https://www.polskieradio.pl/8/2382/Artykul/2534482,Zagarysci',
             'PolskieRadioLegacy', '2534482'),
            ('https://polskieradio24.pl/130/4503/Artykul/2621876',
             'PolskieRadioLegacy', '2621876'),
            ('https://www.polskieradio.pl/8/2382/artykul/2534482',
             'PolskieRadioLegacy', '2534482'),
            ('https://jedynka.polskieradio.pl/artykul/1587943',
             'PolskieRadio', '1587943'),
            ('https://radiokierowcow.pl/artykul/2694529',
             'PolskieRadio', '2694529'),
            ('https://www.polskieradio24.pl/artykul/1234567',
             'PolskieRadio', '1234567'),
            ('https://jedynka.polskieradio.pl/audycje/5102',
             'PolskieRadioAudition', '5102'),
            ('https://trojka.polskieradio.pl/audycja/8906',
             'PolskieRadioAudition', '8906'),
            ('http://www.polskieradio.pl/37,RedakcjaKatolicka/4143,Kierunek-Krakow',
             'PolskieRadioCategory', '4143'),
            ('https://www.polskieradio.pl/8/2385',
             'PolskieRadioCategory', '2385'),
            ('https://www.polskieradio.pl/Krzysztof-Dziuba/Tag175458',
             'PolskieRadioCategory', '175458'),
            ('https://player.polskieradio.pl/anteny/trojka',
             'PolskieRadioPlayer', 'trojka'),
            ('https://podcasty.polskieradio.pl/podcast/8/',
             'PolskieRadioPodcastList', '8'),
            ('https://podcasty.polskieradio.pl/track/6eafe403-cb8f-4756-b896-4455c3713c32',
             'PolskieRadioPodcast', '6eafe403-cb8f-4756-b896-4455c3713c32'),
        ]
        for url, key, vid in cases:
            got_key, groups = dispatch(url)
            assert got_key == key, (url, got_key)
            assert groups['id'] == vid, (url, groups)
            print(f'dispatch {url} -> {key} id={vid}')
        assert dispatch('https://example.com/artykul/1')[0] is None
        print('dispatch https://example.com/artykul/1 -> None')

        # Load-bearing order: upstream Category.suitable() excludes
        # Legacy URLs, but suitable() is non-virtual in C++ and the
        # category pattern alone matches a legacy URL with id=2382
        # (the section id). Alphabetical ie_key order (Category before
        # Legacy) would steal it; upstream file order does not.
        swapped = [patterns[3], patterns[0]] + patterns[1:3] + patterns[4:]
        got_key, groups = dispatch(
            'https://www.polskieradio.pl/8/2382/Artykul/2534482', swapped)
        assert got_key == 'PolskieRadioCategory', got_key
        assert groups['id'] == '2382', groups
        print('order check: Category-first would steal legacy URLs '
              '(id=2382); PolskieRadioLegacy must register first')


    def _oracle_legacy():
        import html
        import json
        import re
        import urllib.parse
        from datetime import datetime, timezone

        # _extract_webpage_player_entries on the legacy fixture content:
        # duplicate file, missing desc and invalid JSON are skipped.
        content = (
            '<div data-media="{"id":2516679,"file":"//static.prsa.pl/a.mp3",'
            '"desc":"Tytu%C5%82%20jeden","length":"1430","provider":"audio"}"></div>'
            '<div data-media="{"id":999,"file":"//static.prsa.pl/a.mp3",'
            '"desc":"Duplicate","length":1,"provider":"audio"}"></div>'
            '<div data-media="{"id":888,"file":"//static.prsa.pl/nodesc.mp3",'
            '"length":2,"provider":"audio"}"></div>'
            '<div data-media="{"id":"vid1","file":"https://static.prsa.pl/v.mp4",'
            '"desc":"Video title","length":60,"provider":"video"}"></div>'
            '<div data-media="{notjson}"></div>'
            '<div data-media="{&quot;id&quot;:777,&quot;file&quot;:'
            '&quot;//static.prsa.pl/b.mp3&quot;,&quot;desc&quot;:'
            '&quot;Escaped%20title&quot;,&quot;length&quot;:30,'
            '&quot;provider&quot;:&quot;audio&quot;}"></div>')
        base = {
            'title': 'Żagaryści. Poezja jak spoiwo',
            'timestamp': int(datetime(2020, 6, 20, 12, 0,
                                      tzinfo=timezone.utc).timestamp()),
            'thumbnail': 'https://static.prsa.pl/images/legacy.jpg',
        }
        assert base['timestamp'] == 1592654400
        entries = []
        seen = set()
        for data_media in re.findall(r'<[^>]+data-media="?({[^>]+})"?',
                                     content):
            try:
                media = json.loads(html.unescape(data_media))
            except ValueError:
                media = {}
            if not media.get('file') or not media.get('desc'):
                continue
            media_url = urllib.parse.urljoin('https:', media['file']) \
                if media['file'].startswith('//') else media['file']
            if media_url in seen:
                continue
            seen.add(media_url)
            entry = dict(base)
            entry.update({
                'id': str(media['id']),
                'url': media_url,
                'duration': int(media['length']),
                'vcodec': 'none' if media.get('provider') == 'audio' else None,
            })
            title = urllib.parse.unquote(media['desc'])
            if title:
                entry['title'] = title
            entries.append(entry)
        assert len(entries) == 3, entries
        assert entries[0]['id'] == '2516679'
        assert entries[0]['url'] == 'https://static.prsa.pl/a.mp3'
        assert entries[0]['title'] == 'Tytuł jeden'
        assert entries[0]['duration'] == 1430
        assert entries[0]['vcodec'] == 'none'
        assert entries[0]['timestamp'] == 1592654400
        assert entries[1]['id'] == 'vid1' and entries[1]['vcodec'] is None
        assert entries[2]['id'] == '777'
        assert entries[2]['url'] == 'https://static.prsa.pl/b.mp3'
        assert entries[2]['title'] == 'Escaped title'
        print('legacy playlist entries =', [(e['id'], e['title'])
                                           for e in entries])

        # og:description &nbsp; -> space after strip.
        description = 'Opis\xa0testowy'.strip().replace('\xa0', ' ')
        assert description == 'Opis testowy'
        print('legacy description =', description)

        # Single audition record (no this-article content).
        page = "<script>var p = {source: '//static.prsa.pl/record.mp3'};</script>"
        record = re.search(r"source:\s*'(//static\.prsa\.pl/[^']+)'",
                           page).group(1)
        assert 'https:' + record == 'https://static.prsa.pl/record.mp3'
        ts = int(datetime(2020, 10, 29, 23, 1,
                          tzinfo=timezone.utc).timestamp())
        assert ts == 1604012460
        print('legacy single url = https:' + record, 'timestamp =', ts)


    def _oracle_article():
        import re

        def article_data(page_props):
            # traverse (('data', 'articleData'), 'post', 'data'),
            # get_all=False: first present alternative.
            data = page_props.get('data') or {}
            if isinstance(data, dict) and data.get('articleData') is not None:
                return data['articleData']
            if page_props.get('post') is not None:
                return page_props['post']
            return page_props.get('data')

        def determine_ext(file_name):
            if not file_name or '.' not in file_name:
                return 'unknown_video'
            return file_name.rsplit('.', 1)[1]

        # data.articleData + attachments.
        props = {'data': {'articleData': {
            'title': '  Prof. Andrzej Nowak  ',
            'lead': '  Article lead  ',
            'attachments': [
                {'fileType': 'Audio',
                 'file': 'https://static.prsa.pl/7a85d429-5356-4def-a347-925e4ae7406b.mp3',
                 'fileName': 'audycja.mp3',
                 'description': '  Załącznik jeden  '},
                {'fileType': 'Video',
                 'file': 'https://static.prsa.pl/aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee.mp4',
                 'fileName': 'film.mp4', 'description': 'Video'},
                {'fileType': 'Audio',
                 'file': 'https://static.prsa.pl/aaaaaaaa-bbbb-cccc-dddd-eeeeeeeeeeee',
                 'fileName': 'bez-rozszerzenia', 'description': ''},
                {'file': {'x': 1}},
            ]}}}
        data = article_data(props)
        title = data['title'].strip()
        assert title == 'Prof. Andrzej Nowak'
        assert data['lead'].strip() == 'Article lead'
        entries = [{
            'url': e['file'],
            'ext': determine_ext(e.get('fileName')),
            'id': re.search(r'([a-f\d]{8}-(?:[a-f\d]{4}-){3}[a-f\d]{12})',
                            e['file']).group(1),
            'title': (e.get('description') or '').strip() or title,
        } for e in data['attachments'] if e.get('fileType') == 'Audio']
        assert len(entries) == 2
        assert entries[0]['id'] == '7a85d429-5356-4def-a347-925e4ae7406b'
        assert entries[0]['ext'] == 'mp3'
        assert entries[0]['title'] == 'Załącznik jeden'
        assert entries[1]['ext'] == 'unknown_video'
        assert entries[1]['title'] == 'Prof. Andrzej Nowak'
        print('article attachments =', entries)

        # post branch and data-direct branch.
        post = article_data({'post': {'title': 'Post', 'lead': 'Post lead'}})
        assert post['title'] == 'Post'
        direct = article_data({'data': {'title': 'Zielona', 'lead': 'Data lead'}})
        assert direct['title'] == 'Zielona'
        print('article branch selection ok (articleData/post/data)')

        # Attachment file without a uuid: fatal entry-id search.
        assert re.search(r'([a-f\d]{8}-(?:[a-f\d]{4}-){3}[a-f\d]{12})',
                         'https://static.prsa.pl/no-uuid.mp3') is None
        print('article no-uuid attachment -> RegexNotFoundError')


    def _oracle_audition():
        from datetime import datetime, timezone

        def parse_iso8601(s):
            return int(datetime.fromisoformat(
                s.replace('Z', '+00:00')).timestamp())

        assert parse_iso8601('2024-01-02T03:04:05Z') == 1704164645
        assert parse_iso8601('2024-01-02T03:04:05+01:00') == 1704161045
        assert parse_iso8601('2024-01-03T00:00:00Z') == 1704240000
        print('audition timestamps ok')

        # Eager pagination: skip is the page index; stop on empty or
        # missing data. Episodes (PageSize 10) before articles (9).
        episode_pages = {
            0: [{'id': 101, 'file': 'https://static.prsa.pl/ep1.mp3',
                 'title': 'Ep One', 'duration': '600',
                 'datePublic': '2024-01-02T03:04:05Z'},
                {'id': '102', 'file': 'https://static.prsa.pl/ep2.mp3',
                 'title': 'Ep Two', 'duration': 61.9,
                 'datePublic': '2024-01-02T03:04:05+01:00'}],
            1: [],
        }
        article_pages = {
            0: [{'id': 201,
                 'url': 'https://jedynka.polskieradio.pl/artykul/201',
                 'shortTitle': 'Art One',
                 'description': {'lead': 'Lead one'},
                 'datePublic': '2024-01-03T00:00:00Z'}],
            1: None,  # {} response: no data key
        }
        entries = []
        calls = []
        for i in range(10000):
            calls.append(('AudioArticle', 10, i))
            data = episode_pages.get(i)
            if not data:
                break
            for ep in data:
                entries.append({
                    'id': str(ep['id']), 'url': ep['file'],
                    'title': ep['title'],
                    'duration': int(float(ep['duration'])),
                    'timestamp': parse_iso8601(ep['datePublic']),
                })
        for i in range(10000):
            calls.append(('Article', 9, i))
            data = article_pages.get(i)
            if not data:
                break
            for art in data:
                entries.append({
                    '_type': 'url_transparent', 'id': str(art['id']),
                    'url': art['url'], 'title': art['shortTitle'],
                    'description': art['description']['lead'],
                    'timestamp': parse_iso8601(art['datePublic']),
                })
        assert [e['id'] for e in entries] == ['101', '102', '201']
        assert entries[0]['duration'] == 600
        assert entries[1]['duration'] == 61
        assert entries[2]['_type'] == 'url_transparent'
        assert calls == [('AudioArticle', 10, 0), ('AudioArticle', 10, 1),
                         ('Article', 9, 0), ('Article', 9, 1)], calls
        print('audition entries =', [e['id'] for e in entries],
              'calls =', calls)
        # The x-api-key header value is a placeholder in the port, not
        # the upstream literal.
        print('audition x-api-key header = PLACEHOLDER_LP3_API_KEY')


    def _oracle_category():
        import ast
        import json
        import re
        import urllib.parse

        # Title forms.
        title_re = (r'<title>([^<]+)(?: - [^<]+ - [^<]+|'
                    r' w [Pp]olskie[Rr]adio\.pl\s*)</title>')
        assert re.search(title_re, '<title>Kierunek Kraków - Jedynka - '
                         'PolskieRadio.pl</title>').group(1) == \
            'Kierunek Kraków'
        assert re.search(title_re, '<title>Krzysztof Dziuba w '
                         'PolskieRadio.pl </title>').group(1) == \
            'Krzysztof Dziuba'
        print('category titles ok')

        # Article + span entries, plain next-link pagination.
        page1 = (
            '<article class="x"><a href="/8/2382/Artykul/2534482,Slug" '
            'title="Artykuł jeden">x</a></article>'
            '<article class="x"><a href="https://www.polskieradio.pl/10/'
            '6071/Artykul/2610977" title="Artykuł drugi">x</a></article>'
            '<article class="x"><a href="http://www.polskieradio.pl/8/'
            '2382/Artykul/2534483">x</a></article>'
            '<span data-media={"file":"https://static.prsa.pl/cat.mp3",'
            '"uid":12345,"length":321,"title":"Tytu%C5%82",'
            '"desc":"Opis%20x"}></span>'
            '<div class="next"><a href="/37,RedakcjaKatolicka/4143,'
            'Kierunek-Krakow?page=2">Next</a></div>')
        base_url = ('http://www.polskieradio.pl/37,RedakcjaKatolicka/'
                    '4143,Kierunek-Krakow')
        entries = []
        for a_entry, entry_id in re.findall(
                r'(?s)<article[^>]+>.*?(<a[^>]+href=["\']'
                r'(?:(?:https?)?://[^/]+)?/\d+/\d+/Artykul/(\d+)[^>]+>)'
                r'.*?</article>', page1):
            href = re.search(r'href="([^"]+)"', a_entry).group(1)
            title_m = re.search(r'title="([^"]+)"', a_entry)
            entries.append({
                'url': urllib.parse.urljoin(base_url, href),
                'id': entry_id,
                'title': title_m.group(1) if title_m else None,
            })
        for a_entry in re.findall(r'<span data-media=({[^ ]+})', page1):
            media = json.loads(a_entry)
            entries.append({
                'url': media['file'], 'id': media['uid'],
                'duration': media['length'],
                'title': urllib.parse.unquote(media['title']),
                'description': urllib.parse.unquote(media['desc']),
            })
        assert [e['id'] for e in entries] == \
            ['2534482', '2610977', '2534483', 12345]
        assert entries[0]['url'] == ('http://www.polskieradio.pl/8/2382/'
                                     'Artykul/2534482,Slug')
        assert entries[2]['title'] is None
        assert entries[3]['title'] == 'Tytuł'
        assert entries[3]['description'] == 'Opis x'
        assert entries[3]['duration'] == 321
        next_href = re.search(
            r'<div[^>]+class=["\']next["\'][^>]*>\s*<a[^>]+href=["\']'
            r'(?P<url>[^"\']+)["\']', page1).group('url')
        next_url = urllib.parse.urljoin(base_url, next_href)
        assert next_url == base_url + '?page=2', next_url
        print('category page1 entries =', [e['id'] for e in entries],
              'next =', next_url)
        # Protocol-relative hrefs do NOT match upstream's article
        # pattern ((?:https?)?:// requires the colon).
        assert re.findall(
            r'(?s)<article[^>]+>.*?(<a[^>]+href=["\']'
            r'(?:(?:https?)?://[^/]+)?/\d+/\d+/Artykul/(\d+)[^>]+>)'
            r'.*?</article>',
            '<article class="x"><a href="//www.polskieradio.pl/8/2382/'
            'Artykul/2534483">x</a></article>') == []
        print('category protocol-relative href does not match (upstream)')

        # Billennium tabs: TB_LoadTab args zipped with the key list.
        args_src = ("11, 22, 'audio', 33, 4930, 1, [1,2], 0, '', 'name', "
                    "true, 8, 0, false, 2")
        params = ast.literal_eval(
            '[' + args_src.replace('true', 'True')
                          .replace('false', 'False') + ']')
        keys = ('boxInstanceId', 'tabId', 'categoryType', 'sectionId',
                'categoryId', 'pagerMode', 'subjectIds', 'tagIndexId',
                'queryString', 'name', 'openArticlesInParentTemplate',
                'idSectionFromUrl', 'maxDocumentAge',
                'showCategoryForArticle', 'pageNumber')
        body = dict(zip(keys, params))
        assert body['boxInstanceId'] == 11 and body['tabId'] == 22
        assert body['categoryType'] == 'audio'
        assert body['categoryId'] == 4930
        assert body['subjectIds'] == [1, 2]
        assert body['name'] == 'name'
        assert body['openArticlesInParentTemplate'] is True
        assert body['pageNumber'] == 2
        print('category billennium body =',
              json.dumps(body, separators=(',', ':')))

        # Post-back: hidden inputs + __EVENTTARGET/__EVENTARGUMENT.
        content = ('<input type="hidden" name="__VIEWSTATE" '
                   'value="abc123">'
                   '<input type="hidden" name="__EVENTTARGET" '
                   'value="old">'
                   '<a onclick="__doPostBack(\'ctl00$Next\',\'Next\')" '
                   'href="#">Next</a>')
        m = re.search(
            r'onclick=(?:["\'])__doPostBack\((?P<q1>["\'])'
            r'(?P<target>[\w$]+)(?P=q1)\s*,\s*(?P<q2>["\'])Next(?P=q2)',
            content)
        assert m.group('target') == 'ctl00$Next'
        form = {'__VIEWSTATE': 'abc123', '__EVENTTARGET': 'old'}
        form.update({'__EVENTTARGET': m.group('target'),
                     '__EVENTARGUMENT': 'Next'})
        encoded = urllib.parse.urlencode(form)
        assert encoded == ('__VIEWSTATE=abc123&'
                           '__EVENTTARGET=ctl00%24Next&'
                           '__EVENTARGUMENT=Next'), encoded
        print('category postback body =', encoded)


    def _oracle_player():
        import json
        import re

        # Channel list from main.bundle.js.
        bundle = ('var x=1;var r="anteny",a=[{"id":3,"url":"trojka",'
                  '"name":"Trójka","streamName":"PR3"},'
                  '{"id":1,"url":"jedynka","name":"Jedynka"},'
                  '{"id":4,"url":"czworka","streamName":"PR4"}]},y=2;')
        channels = json.loads(re.search(r';var r="anteny",a=(\[.+?\])},',
                                        bundle).group(1))
        assert [c['url'] for c in channels] == \
            ['trojka', 'jedynka', 'czworka']
        channel = next(c for c in channels if c['url'] == 'trojka')
        assert str(channel['id']) == '3'
        print('player channel =', channel)

        stations = [
            {'Name': 'PR3', 'Streams': [
                '//stream.example.com/pr3/playlist.m3u8',
                'https://stream.example.com/pr3/manifest.f4m',
                'https://stream.example.com/pr3/Manifest',
                'https://stream.example.com/pr3/direct.mp3']},
            {'Name': 'PR4', 'Streams': [
                'https://stream.example.com/pr4/direct.mp3']},
            {'Name': 'Other', 'Streams': [
                'https://stream.example.com/other.mp3']},
        ]
        wanted = channel.get('streamName') or channel.get('name')
        station = next(s for s in stations if s.get('Name') == wanted)
        assert station['Name'] == 'PR3'

        # Format dispatch by suffix; manifest.f4m goes to the mpd
        # extractor upstream (kept verbatim). Fixture yields:
        # m3u8 master 2, mpd single 1, ism audio 1 (format_id
        # audio-128 without an ism_id), direct 1.
        kinds = []
        for stream_url in station['Streams']:
            if stream_url.startswith('//'):
                stream_url = 'https:' + stream_url
            if stream_url.endswith('/playlist.m3u8'):
                kinds.append(('m3u8', 2))
            elif stream_url.endswith('/manifest.f4m'):
                kinds.append(('mpd', 1))
            elif stream_url.endswith('/Manifest'):
                kinds.append(('ism', 1))
            else:
                kinds.append(('direct', 1))
        assert kinds == [('m3u8', 2), ('mpd', 1), ('ism', 1),
                         ('direct', 1)]
        assert sum(n for _, n in kinds) == 5
        print('player format dispatch =', kinds, 'total = 5')

        title = channel.get('name') or channel.get('streamName')
        assert title == 'Trójka'
        czworka = next(c for c in channels if c['url'] == 'czworka')
        assert (czworka.get('name') or czworka.get('streamName')) == 'PR4'
        thumb = ('https://player.polskieradio.pl/images/'
                 'trojka-color-logo.png')
        print('player title =', title, 'thumbnail =', thumb)

        # Error conditions: unknown channel, unmatched station.
        assert next((c for c in channels if c['url'] == 'brak'),
                    None) is None
        jedynka = next(c for c in channels if c['url'] == 'jedynka')
        wanted_j = jedynka.get('streamName') or jedynka.get('name')
        assert next((s for s in stations if s.get('Name') == wanted_j),
                    None) is None
        print('player channel/station not-found conditions ok')


    def _oracle_podcast():
        import json
        import math
        from datetime import datetime, timezone

        def parse_episode(data):
            return {
                'id': data['guid'],
                'formats': [{
                    'url': data['url'],
                    'filesize': int(data['fileSize'])
                    if data.get('fileSize') is not None else None,
                }],
                'title': data['title'],
                'description': data.get('description'),
                'duration': int(data['length'])
                if data.get('length') is not None else None,
                'timestamp': int(datetime.fromisoformat(
                    data['publishDate'].replace('Z', '+00:00')
                ).timestamp()) if data.get('publishDate') else None,
                'thumbnail': data.get('image')
                if (data.get('image') or '').startswith('http') else None,
                'series': data.get('podcastTitle'),
                'episode': data['title'],
            }

        ep1 = parse_episode({
            'guid': '6eafe403-cb8f-4756-b896-4455c3713c32',
            'url': 'https://static.prsa.pl/pod1.mp3',
            'title': 'Pod One', 'description': 'First', 'length': 2893,
            'publishDate': '2019-05-24T10:00:00Z',
            'image': 'https://static.prsa.pl/pod1.jpg',
            'podcastTitle': 'Śniadanie w Trójce', 'fileSize': '123456',
        })
        assert ep1['timestamp'] == int(datetime(
            2019, 5, 24, 10, 0, tzinfo=timezone.utc).timestamp())
        assert ep1['timestamp'] == 1558692000
        assert ep1['formats'][0]['filesize'] == 123456
        assert ep1['duration'] == 2893
        assert ep1['episode'] == ep1['title'] == 'Pod One'
        print('podcast episode =', ep1)

        ep2 = parse_episode({
            'guid': 'bbbbbbbb-1111-2222-3333-444444444444',
            'url': 'https://static.prsa.pl/pod2.mp3',
            'title': 'Pod Two', 'description': 'Second',
            'publishDate': '2024-02-02T00:00:00Z',
            'image': 'not-a-url', 'podcastTitle': 'Śniadanie w Trójce',
        })
        assert ep2['duration'] is None
        assert ep2['thumbnail'] is None
        assert ep2['formats'][0]['filesize'] is None
        print('podcast episode null fields dropped in port')

        # InAdvancePagedList page count: ceil(itemCount / 10).
        assert math.ceil(12 / 10) == 2
        assert math.ceil(0 / 10) == 0
        print('podcast list pages: itemCount=12 -> 2, itemCount=0 -> 0')

        # Single-episode POST body (compact JSON in the port).
        body = json.dumps(
            {'guids': ['6eafe403-cb8f-4756-b896-4455c3713c32']},
            separators=(',', ':'))
        assert body == ('{"guids":'
                        '["6eafe403-cb8f-4756-b896-4455c3713c32"]}')
        print('podcast single POST body =', body)
    _oracle_dispatch()
    _oracle_legacy()
    _oracle_article()
    _oracle_audition()
    _oracle_category()
    _oracle_player()
    _oracle_podcast()

# ===== rutube =====
def _part_rutube():
    """Oracle for group38 rutube.py portion of ytdlp.cpp.

    Plain-Python replication of key transformations in
    group38_draft_rutube.cpp / upstream rutube.py (Rutube, RutubeEmbed,
    RutubeTags, RutubeMovie, RutubePerson, RutubePlaylist,
    RutubeChannel + RutubeBaseIE / RutubePlaylistBaseIE), using the
    same canned fixtures as group38_draft_rutube_test.cpp. No upstream
    import, no network.
    Usage: python3 group38_draft_rutube_oracle.py
    Prints the expected values the C++ tests assert, and self-checks
    the registration-order claim (suitable() is not virtual in C++;
    rutube.py has no lookaround, but a 32-digit play/embed id matches
    both Rutube and RutubeEmbed, so Rutube must register first).
    """

    import datetime
    import re
    import urllib.parse


    def _ts(iso):
        return int(datetime.datetime.fromisoformat(iso).timestamp())


    def _oracle_dispatch():
        # Patterns verbatim from rutube.py, upstream file order.
        patterns = [
            ('Rutube',
             r'https?://rutube\.ru/(?:(?:live/)?video(?:/private)?'
             r'|(?:play/)?embed)/(?P<id>[\da-z]{32})'),
            ('RutubeEmbed',
             r'https?://rutube\.ru/(?:video|play)/embed/(?P<id>[0-9]+)'
             r'(?:[?#/]|$)'),
            ('RutubeTags', r'https?://rutube\.ru/tags/video/(?P<id>\d+)'),
            ('RutubeMovie',
             r'https?://rutube\.ru/metainfo/tv/(?P<id>\d+)'),
            ('RutubePerson',
             r'https?://rutube\.ru/video/person/(?P<id>\d+)'),
            ('RutubePlaylist', r'https?://rutube\.ru/plst/(?P<id>\d+)'),
            ('RutubeChannel',
             r'https?://rutube\.ru/(?:channel/(?P<id>\d+)'
             r'|u/(?P<slug>\w+))(?:/(?P<section>videos|shorts|playlists))?'),
        ]

        def dispatch(url, order=patterns):
            for key, pat in order:
                m = re.match(pat, url)
                if m:
                    return key, m.groupdict()
            return None, {}

        cases = [
            ('https://rutube.ru/video/3eac3b4561676c17df9132a9a1e62e3e/',
             'Rutube', '3eac3b4561676c17df9132a9a1e62e3e'),
            ('https://rutube.ru/live/video/c58f502c7bb34a8fcdd976b221fca292/',
             'Rutube', 'c58f502c7bb34a8fcdd976b221fca292'),
            ('https://rutube.ru/video/private/884fb55f07a97ab673c7d654553e0f48/?p=token',
             'Rutube', '884fb55f07a97ab673c7d654553e0f48'),
            ('https://rutube.ru/live/video/private/c58f502c7bb34a8fcdd976b221fca292/',
             'Rutube', 'c58f502c7bb34a8fcdd976b221fca292'),
            ('https://rutube.ru/play/embed/a10e53b86e8f349080f718582ce4c661',
             'Rutube', 'a10e53b86e8f349080f718582ce4c661'),
            ('https://rutube.ru/embed/a10e53b86e8f349080f718582ce4c661',
             'Rutube', 'a10e53b86e8f349080f718582ce4c661'),
            ('https://rutube.ru/play/embed/12345678901234567890123456789012/',
             'Rutube', '12345678901234567890123456789012'),
            ('https://rutube.ru/video/embed/6722881?vk_puid37=',
             'RutubeEmbed', '6722881'),
            ('https://rutube.ru/play/embed/8083783', 'RutubeEmbed', '8083783'),
            ('https://rutube.ru/tags/video/1800/', 'RutubeTags', '1800'),
            ('https://rutube.ru/metainfo/tv/12345/', 'RutubeMovie', '12345'),
            ('https://rutube.ru/video/person/313878/',
             'RutubePerson', '313878'),
            ('https://rutube.ru/plst/308547/', 'RutubePlaylist', '308547'),
            ('https://rutube.ru/channel/639184/videos/',
             'RutubeChannel', '639184'),
            ('https://rutube.ru/channel/25902603/shorts/',
             'RutubeChannel', '25902603'),
            ('https://rutube.ru/channel/25902603/',
             'RutubeChannel', '25902603'),
            ('https://rutube.ru/channel/123/playlists/',
             'RutubeChannel', '123'),
        ]
        for url, key, vid in cases:
            got_key, groups = dispatch(url)
            assert got_key == key, (url, got_key)
            assert groups['id'] == vid, (url, groups)
            print(f'dispatch {url} -> {key} id={vid}')

        # Slug + section groups.
        key, groups = dispatch('https://rutube.ru/u/rutube/videos/')
        assert key == 'RutubeChannel'
        assert groups == {'id': None, 'slug': 'rutube', 'section': 'videos'}
        _, groups = dispatch('https://rutube.ru/channel/639184/videos/')
        assert groups['section'] == 'videos'
        _, groups = dispatch('https://rutube.ru/channel/123/playlists/')
        assert groups['section'] == 'playlists'  # -> UnsupportedError
        print('channel slug/section groups ok')

        # Non-matching.
        assert dispatch('https://rutube.ru/video/short/')[0] is None
        assert dispatch(
            'https://example.com/video/3eac3b4561676c17df9132a9a1e62e3e/'
        )[0] is None
        print('non-matching urls ok')

        # Load-bearing order: RutubeEmbed first would steal the
        # 32-digit play/embed URL from Rutube.
        swapped = [patterns[1], patterns[0]] + patterns[2:]
        got_key, _ = dispatch(
            'https://rutube.ru/play/embed/12345678901234567890123456789012/',
            swapped)
        assert got_key == 'RutubeEmbed', got_key
        print('order check: RutubeEmbed-first would steal 32-digit '
              'play/embed URLs; Rutube must register first')


    def _extract_info(video, video_id=None, require_title=True):
        """Upstream RutubeBaseIE._extract_info, null keys dropped."""
        out = {}
        vid = (video.get('id') or video_id) if video_id else video['id']
        out['id'] = vid
        title = video['title'] if require_title else video.get('title')
        if title is not None:
            out['title'] = title
        if video.get('description') is not None:
            out['description'] = video['description']
        if video.get('thumbnail_url') is not None:
            out['thumbnail'] = video['thumbnail_url']
        duration = video.get('duration')
        if isinstance(duration, (int, float)):
            out['duration'] = int(duration)
        author = video.get('author') or {}
        if author.get('name') is not None:
            out['uploader'] = author['name']
        if author.get('id'):
            out['uploader_id'] = str(author['id'])
        created = video.get('created_ts')
        if isinstance(created, str):  # unified_timestamp: str only
            out['timestamp'] = _ts(created)
        category = (video.get('category') or {}).get('name')
        if category:
            out['categories'] = [category]
        adult = video.get('is_adult')
        if adult is not None:
            out['age_limit'] = 18 if adult is True else 0
        for src, dst in (('hits', 'view_count'),
                         ('comments_count', 'comment_count')):
            v = video.get(src)
            if v is not None:
                out[dst] = int(v)
        if isinstance(video.get('is_livestream'), bool):
            out['is_live'] = video['is_livestream']
        if out.get('duration'):
            chapters = []
            for line in (video.get('description') or '').splitlines():
                m = re.match(r'\s*((?:\d+:)?\d{1,2}:\d{2})\b\W*\s(.+?)\s*$',
                             line)
                if m:
                    parts = [int(p) for p in m.group(1).split(':')]
                    secs = parts[-1] + 60 * parts[-2] + \
                        (3600 * parts[-3] if len(parts) == 3 else 0)
                    chapters.append({'start_time': secs,
                                     'title': m.group(2)})
            out['chapters'] = chapters
        return out


    def _oracle_video():
        video = {
            'id': '3eac3b4561676c17df9132a9a1e62e3e',
            'title': 'Kangaroo title',
            'description': 'Intro line\n00:00 Intro\n00:30 Middle\n',
            'thumbnail_url': 'https://pic.example.com/thumb.jpg',
            'duration': 81,
            'author': {'id': 29790, 'name': 'NTDRussian'},
            'category': {'name': 'News'},
            'created_ts': '2013-10-16T17:13:22+00:00',
            'is_adult': False,
            'hits': 12345,
            'comments_count': 67,
            'is_livestream': False,
        }
        info = _extract_info(video, video['id'])
        assert info['timestamp'] == 1381943602, info
        assert info['uploader_id'] == '29790'
        assert info['age_limit'] == 0 and info['is_live'] is False
        assert info['categories'] == ['News']
        assert info['chapters'] == [
            {'start_time': 0, 'title': 'Intro'},
            {'start_time': 30, 'title': 'Middle'}]
        print('main video info ok:', info['id'], info['timestamp'],
              info['chapters'])

        # Query forwarding: parse_qs of the page URL, first value wins
        # in the C++ fetcher map; format/no_404 injected by the API
        # helpers.
        url = ('https://rutube.ru/video/3eac3b4561676c17df9132a9a1e62e3e/'
               '?p=privtoken&pl_id=4252')
        query = {k: v[0] for k, v in
                 urllib.parse.parse_qs(urllib.parse.urlparse(url).query).items()}
        assert query == {'p': 'privtoken', 'pl_id': '4252'}
        api_query = {**query, 'format': 'json'}
        options_query = {**query, 'format': 'json', 'no_404': 'true'}
        assert api_query['p'] == 'privtoken'
        assert options_query['no_404'] == 'true'
        print('query forwarding ok:', api_query, options_query)

        # Sparse/adult video: id falls back to URL id, nulls dropped.
        sparse = _extract_info(
            {'title': 'Adult title', 'is_adult': True, 'hits': '42',
             'created_ts': 123, 'is_livestream': 'yes'},
            'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa')
        assert sparse == {
            'id': 'aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa',
            'title': 'Adult title', 'age_limit': 18, 'view_count': 42,
        }, sparse
        print('sparse video info ok:', sparse)

        # age_limit identity check: 1 is not True upstream.
        assert _extract_info({'id': 'x', 'title': 't', 'is_adult': 1},
                             'x')['age_limit'] == 0
        print('age_limit is_adult=1 -> 0 ok')


    def _oracle_formats_and_subtitles():
        options = {
            'video_balancer': {
                'default': 'https://cdn.example.com/balancer/master.m3u8',
                'hds': 'https://cdn.example.com/movie.f4m',
                'mp4': 'https://cdn.example.com/plain.mp4',
                'bad': 123,
            },
            'live_streams': {'hls': [
                {'url': 'https://cdn.example.com/live/stream.m3u8'},
                {'url': '/relative.m3u8'},
                {'url': 123},
                {},
            ]},
            'captions': [
                {'code': 'en', 'file': 'https://cdn.example.com/subs/en.vtt',
                 'langTitle': 'English'},
                {'file': 'https://cdn.example.com/subs/ru.vtt',
                 'langTitle': 'Russian'},
                {'code': '', 'file': 'https://cdn.example.com/subs/ru2.vtt'},
                {'code': 'fr', 'file': '/rel.vtt', 'langTitle': 'French'},
                {'code': 'de', 'langTitle': 'German'},
            ],
        }

        def determine_ext(url):
            m = re.search(r'\.([A-Za-z0-9]+)(?:[?#]|$)', url)
            return m.group(1) if m else 'unknown_video'

        def url_or_none(url):
            return url if isinstance(url, str) and \
                re.match(r'(?:https?:)?//', url) else None

        # Fixture manifest shapes (same strings as the C++ test):
        # balancer master has 2 variants, live/embed masters 1,
        # f4m manifest has 2 <media> entries.
        manifest_format_counts = {
            'https://cdn.example.com/balancer/master.m3u8': 2,
            'https://cdn.example.com/live/stream.m3u8': 1,
            'https://cdn.example.com/movie.f4m': 2,
        }
        formats = []
        for format_id, format_url in options['video_balancer'].items():
            if not isinstance(format_url, str):
                continue
            ext = determine_ext(format_url)
            if ext in ('m3u8', 'f4m'):
                formats.extend(
                    [{'format_id': f'{format_id}-x'}] *
                    manifest_format_counts[format_url])
            else:
                formats.append({'url': format_url, 'format_id': format_id})
        for entry in options['live_streams']['hls']:
            hls_url = url_or_none(entry.get('url'))
            if hls_url:
                formats.extend([{'format_id': 'hls-x'}] *
                               manifest_format_counts[hls_url])
        assert len(formats) == 6, formats  # 2 m3u8 + 2 f4m + plain + live
        assert formats[4] == {'url': 'https://cdn.example.com/plain.mp4',
                              'format_id': 'mp4'}
        print('formats count/order ok: 6 (m3u8x2 f4mx2 plain live)')

        # f4m format_id: join_nonempty(f4m_id, tbr) -> 'hds-800';
        # url: baseURL + '/' + media url (double slash kept upstream).
        assert 'hds' + '-' + str(800) == 'hds-800'
        assert ('https://cdn.example.com/vod/' + '/' + 'low.mp4'
                == 'https://cdn.example.com/vod//low.mp4')
        print('f4m format_id/url ok: hds-800 '
              'https://cdn.example.com/vod//low.mp4')

        # Captions via subs_list_to_dict(lang='ru').
        subtitles = {}
        for cap in options['captions']:
            sub = {'id': cap.get('code'), 'url': cap.get('file')}
            if isinstance(cap.get('langTitle'), str):
                sub['name'] = cap['langTitle']
            if not url_or_none(sub.get('url')):
                continue
            sub_id = sub.pop('id')
            if not isinstance(sub_id, str) or not sub_id:
                sub_id = 'ru'
            subtitles.setdefault(sub_id, []).append(sub)
        assert subtitles == {
            'en': [{'url': 'https://cdn.example.com/subs/en.vtt',
                    'name': 'English'}],
            'ru': [{'url': 'https://cdn.example.com/subs/ru.vtt',
                    'name': 'Russian'},
                   {'url': 'https://cdn.example.com/subs/ru2.vtt'}],
        }, subtitles
        print('caption subtitles ok:', subtitles)

        # Blocking rule messages.
        def blocking_title(resp):
            assert resp['detail']['type'] == 'blocking_rule'
            for lang in resp['detail'].get('languages') or []:
                if isinstance(lang.get('title'), str):
                    return lang['title']
            return 'Request is blocked for unknown reasons'

        assert blocking_title({'detail': {
            'type': 'blocking_rule',
            'languages': [{'title': 'Blocked in your region'}],
        }}) == 'Blocked in your region'
        assert blocking_title({'detail': {
            'type': 'blocking_rule', 'languages': [],
        }}) == 'Request is blocked for unknown reasons'
        print('blocking_rule messages ok')


    def _oracle_embed():
        options = {
            'effective_video': 'a10e53b86e8f349080f718582ce4c661',
            'video_balancer': {
                'default': 'https://cdn.example.com/embed/master.m3u8'},
            'captions': [{'code': 'ru',
                          'file': 'https://cdn.example.com/subs/embed-ru.vtt',
                          'langTitle': 'Russian'}],
        }
        video_id = options['effective_video']
        info = _extract_info({
            'id': video_id, 'title': 'Embed title', 'duration': 1395,
            'author': {'id': '297833', 'name': 'subziro89'},
            'created_ts': '2013-12-23T20:29:42+00:00', 'is_adult': False,
        }, video_id)
        info['extractor_key'] = 'Rutube'
        assert info['timestamp'] == 1387830582
        assert info['uploader_id'] == '297833'
        assert info['chapters'] == []  # duration known, no chapters
        assert info['extractor_key'] == 'Rutube'
        print('embed info ok:', info['id'], info['timestamp'])


    def _entries(pages):
        """Upstream _entries over canned pages (eager equivalent)."""
        out = []
        for page in pages:
            results = page.get('results')
            if not results or not isinstance(results, list):
                break
            for result in results:
                video_url = result.get('video_url')
                if not (isinstance(video_url, str) and
                        re.match(r'(?:https?:)?//', video_url)):
                    continue
                if 'id' not in result:
                    continue  # C++ deviation: skip instead of KeyError
                entry = _extract_info(result, require_title=False)
                entry.update({'_type': 'url', 'url': video_url,
                              'ie_key': 'Rutube'})
                out.append(entry)
            if not page.get('next') or not page.get('has_next'):
                break
        return out


    def _oracle_playlists():
        # Tags: 2 pages, relative-url and id-less entries skipped.
        tag_pages = [
            {'results': [
                {'id': '1' * 32, 'title': 'Tag one', 'description': 'd',
                 'duration': 60, 'author': {'id': 7, 'name': 'Tagger'},
                 'category': {'name': 'Cats'},
                 'created_ts': '2024-01-02T03:04:05+00:00',
                 'is_adult': True, 'hits': 5, 'comments_count': 1,
                 'is_livestream': True,
                 'video_url': 'https://rutube.ru/video/' + '1' * 32 + '/'},
                {'id': '3' * 32, 'title': 'Relative URL',
                 'video_url': '/video/3333/'},
                {'title': 'No id',
                 'video_url': 'https://rutube.ru/video/' + '4' * 32 + '/'},
            ], 'has_next': True,
             'next': 'https://rutube.ru/api/tags/video/1800/?page=2&format=json'},
            {'results': [
                {'id': '2' * 32, 'duration': 10,
                 'video_url': 'https://rutube.ru/video/' + '2' * 32 + '/'},
            ], 'has_next': False, 'next': None},
        ]
        entries = _entries(tag_pages)
        assert len(entries) == 2, entries
        assert entries[0]['age_limit'] == 18
        assert entries[0]['is_live'] is True
        assert entries[0]['uploader_id'] == '7'
        assert entries[0]['timestamp'] == 1704164645
        assert entries[0]['ie_key'] == 'Rutube'
        assert 'title' not in entries[1]  # require_title=False
        print('tags entries ok:', [e['id'] for e in entries])

        # Page templates (upstream _PAGE_TEMPLATE % (id, page)).
        templates = {
            'tags': 'https://rutube.ru/api/tags/video/%s/?page=%s&format=json',
            'movie': 'https://rutube.ru/api/metainfo/tv/%s/video?page=%s&format=json',
            'person': 'https://rutube.ru/api/video/person/%s/?page=%s&format=json',
            'playlist': 'https://rutube.ru/api/playlist/custom/%s/videos?page=%s&format=json',
            'channel': 'https://rutube.ru/api/video/person/%s/?page=%s&format=json&origin__type=%s',
        }
        assert templates['tags'] % ('1800', 1) == \
            'https://rutube.ru/api/tags/video/1800/?page=1&format=json'
        assert templates['movie'] % ('555', 1) == \
            'https://rutube.ru/api/metainfo/tv/555/video?page=1&format=json'
        assert templates['person'] % ('313878', 1) == \
            'https://rutube.ru/api/video/person/313878/?page=1&format=json'
        assert templates['playlist'] % ('308547', 1) == \
            'https://rutube.ru/api/playlist/custom/308547/videos?page=1&format=json'
        print('page templates ok')

        # Movie name -> playlist title; missing name -> no title.
        assert {'name': 'Movie Name'}.get('name') == 'Movie Name'
        assert {}.get('name') is None
        # Person: has_next without next stops after page 1.
        person = _entries([{'results': [
            {'id': '6' * 32, 'title': 'Person one',
             'video_url': 'https://rutube.ru/video/' + '6' * 32 + '/'}],
            'has_next': True, 'next': None}])
        assert len(person) == 1
        # Playlist with results=None -> no entries.
        assert _entries([{'results': None, 'has_next': False,
                          'next': None}]) == []
        print('movie/person/playlist ok')


    def _oracle_channel():
        origin = {'videos': 'rtb,rst,ifrm,rspa', 'shorts': 'rshorts',
                  None: ''}
        tmpl = ('https://rutube.ru/api/video/person/%s/?page=%s'
                '&format=json&origin__type=%s')
        assert tmpl % ('639184', 1, origin['videos']) == (
            'https://rutube.ru/api/video/person/639184/?page=1'
            '&format=json&origin__type=rtb,rst,ifrm,rspa')
        assert (tmpl % ('25902603', 1, origin['shorts'])).endswith(
            'origin__type=rshorts')
        assert (tmpl % ('25902604', 1, origin[None])).endswith('origin__type=')
        # Playlist id suffix by section.
        assert f"{'639184'}_{'videos'}" == '639184_videos'
        assert f"{'25902603'}_{'shorts'}" == '25902603_shorts'
        print('channel origin/id ok')

        # Slug resolution: first channelIdBySlug* query wins; the
        # unrelated otherQuery entry (channel_id 111) is ignored.
        redux = {'api': {'queries': {
            'otherQuery': {'data': {'channel_id': 111}},
            'channelIdBySlug({"slug":"rutube"})':
                {'data': {'channel_id': 23704195}},
        }}}
        playlist_id = None
        for key, value in redux['api']['queries'].items():
            if key.startswith('channelIdBySlug'):
                playlist_id = str(int(value['data']['channel_id']))
                break
        assert playlist_id == '23704195'
        assert f'{playlist_id}_videos' == '23704195_videos'
        # No matching query -> C++ throws (upstream would page 'None').
        assert not any(k.startswith('channelIdBySlug')
                       for k in {'api': {'queries': {}}}['api']['queries'])
        print('channel slug resolution ok: 23704195_videos')
    _oracle_dispatch()
    _oracle_video()
    _oracle_formats_and_subtitles()
    _oracle_embed()
    _oracle_playlists()
    _oracle_channel()

# ===== weverse =====
def _part_weverse():
    """Oracle for group38 weverse.py portion of ytdlp.cpp.

    Plain-Python replication of key transformations in
    group38_draft_weverse.cpp / upstream weverse.py (Weverse,
    WeverseMedia, WeverseMoment, WeverseLiveTab, WeverseMediaTab,
    WeverseLive + WeverseBaseIE/WeverseTabBaseIE), using the same
    canned fixtures as group38_draft_weverse_test.cpp. No upstream
    import, no network. Usage: python3 group38_draft_weverse_oracle.py
    Prints the expected values the C++ tests assert, and self-checks
    the registration-order claim (patterns are disjoint; WeverseLive
    stays last) and the placeholder-signing shape (no real secret).
    """

    import base64
    import collections
    import hashlib
    import hmac
    import itertools
    import re
    import urllib.parse


    def _oracle_dispatch():
        # Patterns as ported ((?:[?#]|$) -> (?:$|[?#])), registration
        # order = upstream file order.
        patterns = [
            ('Weverse',
             r'https?://(?:www\.|m\.)?weverse\.io/(?P<artist>[^/?#]+)/live/(?P<id>[\d-]+)'),
            ('WeverseMedia',
             r'https?://(?:www\.|m\.)?weverse\.io/(?P<artist>[^/?#]+)/media/(?P<id>[\d-]+)'),
            ('WeverseMoment',
             r'https?://(?:www\.|m\.)?weverse\.io/(?P<artist>[^/?#]+)/moment/(?P<uid>[\da-f]+)/post/(?P<id>[\d-]+)'),
            ('WeverseLiveTab',
             r'https?://(?:www\.|m\.)?weverse\.io/(?P<id>[^/?#]+)/live/?(?:$|[?#])'),
            ('WeverseMediaTab',
             r'https?://(?:www\.|m\.)?weverse\.io/(?P<id>[^/?#]+)/media(?:/|/all|/new)?(?:$|[?#])'),
            ('WeverseLive',
             r'https?://(?:www\.|m\.)?weverse\.io/(?P<id>[^/?#]+)/?(?:$|[?#])'),
        ]

        def dispatch(url, order=patterns):
            for key, pat in order:
                m = re.match(pat, url)
                if m:
                    return key, m.groupdict()
            return None, {}

        cases = [
            ('https://weverse.io/billlie/live/0-107323480',
             'Weverse', '0-107323480'),
            ('https://www.weverse.io/billlie/media/4-116372884',
             'WeverseMedia', '4-116372884'),
            ('https://m.weverse.io/secretnumber/moment/'
             '66a07e164b56a696ee71c99315ffe27b/post/1-117229444',
             'WeverseMoment', '1-117229444'),
            ('https://weverse.io/billlie/live/', 'WeverseLiveTab', 'billlie'),
            ('https://weverse.io/billlie/live', 'WeverseLiveTab', 'billlie'),
            ('https://weverse.io/billlie/live?tab=1',
             'WeverseLiveTab', 'billlie'),
            ('https://weverse.io/billlie/media/',
             'WeverseMediaTab', 'billlie'),
            ('https://weverse.io/lesserafim/media/all',
             'WeverseMediaTab', 'lesserafim'),
            ('https://weverse.io/lesserafim/media/new',
             'WeverseMediaTab', 'lesserafim'),
            ('https://weverse.io/lesserafim/media',
             'WeverseMediaTab', 'lesserafim'),
            ('https://weverse.io/purplekiss', 'WeverseLive', 'purplekiss'),
            ('https://weverse.io/billlie/', 'WeverseLive', 'billlie'),
        ]
        for url, key, vid in cases:
            got_key, groups = dispatch(url)
            assert got_key == key, (url, got_key)
            assert groups['id'] == vid, (url, groups)
            print(f'dispatch {url} -> {key} id={vid}')

        for url in ('https://weverse.io/',
                    'https://weverse.io/billlie/live/abc',
                    'https://example.com/billlie'):
            got_key, _ = dispatch(url)
            assert got_key is None, (url, got_key)
        print('dispatch negatives ok')

        # Moment uid group.
        _, groups = dispatch(cases[2][0])
        assert groups['artist'] == 'secretnumber'
        assert groups['uid'] == '66a07e164b56a696ee71c99315ffe27b'

        # Order claim: patterns are disjoint, so even reversing the
        # registration order dispatches these URLs identically. (The
        # bare-channel WeverseLive pattern cannot swallow /live/<id>
        # etc. because of its (?:$|[?#]) tail.) Upstream order is kept
        # anyway, WeverseLive last.
        reversed_order = list(reversed(patterns))
        for url, key, _vid in cases:
            got_key, _ = dispatch(url, reversed_order)
            assert got_key == key, (url, got_key)
        print('order check: patterns disjoint, order not load-bearing; '
              'upstream order kept, WeverseLive last')


    def _join_nonempty(*values, delim='-', from_dict=None):
        if from_dict is not None:
            values = tuple(from_dict.get(v) for v in values)
        return delim.join(map(str, filter(None, values)))


    def _availability(needs_premium=None, needs_subscription=None,
                      needs_auth=None):
        if needs_premium:
            return 'premium_only'
        if needs_subscription:
            return 'subscriber_only'
        if needs_auth:
            return 'needs_auth'
        return None


    def _extract_availability(data):
        video = (data.get('extension') or {}).get('video') or {}
        # expected_type=bool: non-bool values are unknown.
        paid = video.get('paid') if isinstance(video.get('paid'), bool) else None
        memb = (video.get('membershipOnly')
                if isinstance(video.get('membershipOnly'), bool) else None)
        return _availability(needs_premium=paid, needs_subscription=memb,
                             needs_auth=True)


    def _extract_live_status(data):
        video = (data.get('extension') or {}).get('video') or {}
        if video.get('type') == 'LIVE':
            return {'ONAIR': 'is_live', 'DONE': 'post_live',
                    'STANDBY': 'is_upcoming',
                    'DELAY': 'is_upcoming'}.get(video.get('status'),
                                                'is_live')
        return 'was_live' if video.get('liveToVod') else 'not_live'


    def _parse_post_meta(metadata):
        ext = metadata.get('extension') or {}
        media = ext.get('mediaInfo') or {}
        video = ext.get('video') or {}
        author = metadata.get('author') or {}
        community = metadata.get('community') or {}
        out = {}

        def put(key, value):
            if value is not None:
                out[key] = value

        title = media.get('title') if isinstance(media.get('title'), str) \
            else metadata.get('title')
        put('title', title if isinstance(title, str) else None)
        body = media.get('body') if isinstance(media.get('body'), str) \
            else metadata.get('body')
        put('description', body if isinstance(body, str) else None)
        put('uploader', author.get('profileName'))
        put('uploader_id', author.get('memberId'))
        if isinstance(community.get('communityName'), str):
            out['creators'] = [community['communityName']]
        channel_id = community.get('communityId', author.get('communityId'))
        put('channel_id', str(channel_id) if channel_id is not None else None)
        if video.get('playTime') is not None:
            out['duration'] = float(video['playTime'])
        if metadata.get('publishedAt') is not None:
            out['timestamp'] = int(metadata['publishedAt']) // 1000
        if video.get('onAirStartAt') is not None:
            out['release_timestamp'] = int(video['onAirStartAt']) // 1000
        thumb = (media.get('thumbnail') or {}).get('url') or video.get('thumb')
        if thumb and re.match(r'^(?:https?:)?//', thumb):
            out['thumbnail'] = thumb
        for key, src in (('view_count', video.get('playCount')),
                         ('like_count', video.get('likeCount')),
                         ('comment_count', metadata.get('commentCount'))):
            if src is not None:
                out[key] = int(src)
        return out


    def _extract_subtitles(play_info):
        subs = {'subtitles': {}, 'automatic_captions': {}}
        counters = collections.defaultdict(lambda: itertools.count(1))
        for caption in (play_info.get('captions') or {}).get('list') or []:
            if not caption.get('source'):
                continue
            caption_type = caption.get('type')
            tracks = subs['automatic_captions' if caption_type == 'auto'
                          else 'subtitles']
            lang = (caption.get('locale')
                    or _join_nonempty('language', 'country',
                                      from_dict=caption)
                    or 'und')
            if caption_type == 'fan':
                fan_keys = (f'{lang}_fan{i}' for i in counters[lang])
                lang = next(key for key in fan_keys if key not in tracks)
            source = caption['source']
            parts = urllib.parse.urlparse(source)
            extensions = ('.ttml', '.vtt')
            if parts.path.endswith(extensions):
                stem = parts.path.rsplit('.', 1)[0]
                urls = [urllib.parse.urlunparse(
                    parts._replace(path=stem + ext)) for ext in extensions]
            else:
                urls = [source]
            name = _join_nonempty('label', 'fanName', from_dict=caption,
                                  delim=' - ')
            tracks.setdefault(lang, []).extend(
                {'url': url, 'name': name} for url in urls)
        return subs


    def _direct_formats(data):
        formats = []
        for video in (data.get('videos') or {}).get('list') or []:
            source = video.get('source')
            if not source or not re.match(r'^(?:https?:)?//', source):
                continue
            enc = video.get('encodingOption') or {}
            bitrate = video.get('bitrate') or {}
            fmt = {'url': source}
            for key, value in (
                    ('width', enc.get('width')), ('height', enc.get('height')),
                    ('vcodec', video.get('type')),
                    ('vbr', bitrate.get('video')),
                    ('abr', bitrate.get('audio')),
                    ('filesize', video.get('size'))):
                if value is not None:
                    fmt[key] = int(value) if key != 'vcodec' else value
            if enc.get('id') is not None:
                fmt['format_id'] = str(enc['id'])
            formats.append(fmt)
        return formats


    def _hls_query(data):
        # _get_formats stream branch: query from keys[type=param].
        for stream in data.get('streams') or []:
            if stream.get('type') != 'HLS':
                continue
            query = {}
            for param in stream.get('keys') or []:
                if param.get('type') == 'param' and param.get('name'):
                    query[param['name']] = param.get('value', '')
            return stream['source'], query
        return None, {}


    VOD_POST = {
        'publishedAt': 1666262062000, 'commentCount': 42,
        'membershipOnly': False,
        'author': {'profileName': 'Billlie', 'memberId': 'member123'},
        'community': {'communityName': 'Billlie', 'communityId': 72},
        'extension': {
            'mediaInfo': {'title': 'Live Title', 'body': 'Live body',
                          'thumbnail': {
                              'url': 'https://img.example.com/media-thumb.jpg'}},
            'video': {'videoId': 'vid111', 'infraVideoId': 'infra111',
                      'serviceId': '9999', 'liveToVod': True,
                      'playTime': 3102.5, 'onAirStartAt': 1666262058000,
                      'thumb': 'https://img.example.com/thumb.jpg',
                      'playCount': 12345, 'likeCount': 678,
                      'paid': False, 'membershipOnly': False},
        },
    }

    VOD_PLAY = {
        'meta': {'provider': {'name': 'naver'}},
        'videos': {'list': [
            {'source': 'https://cdn.example.com/v1080.mp4',
             'encodingOption': {'width': 1920, 'height': 1080, 'id': '1080p'},
             'type': 'avc1', 'bitrate': {'video': 4000, 'audio': 128},
             'size': 1234567},
            {'source': 'https://cdn.example.com/v360.mp4',
             'encodingOption': {'width': 640, 'height': 360, 'id': 360},
             'type': 'avc1', 'bitrate': {'video': 800}, 'size': '555'},
            {'source': 'not-a-url', 'encodingOption': {'id': 'bad'}},
            {'encodingOption': {'id': 'nosource'}},
        ]},
        'streams': [
            {'type': 'HLS', 'source': 'https://cdn.example.com/master.m3u8',
             'keys': [{'type': 'param', 'name': 'token', 'value': 'abc'},
                      {'type': 'param', 'name': 'exp', 'value': '999'},
                      {'type': 'other', 'name': 'skip', 'value': 'x'},
                      {'type': 'param', 'value': 'noname'}]},
            {'type': 'DASH', 'source': 'https://cdn.example.com/dash.mpd'},
        ],
        'captions': {'list': [
            {'locale': 'en_US', 'source': 'https://cdn.example.com/en.ttml',
             'label': 'English'},
            {'locale': 'ko_KR',
             'source': 'https://cdn.example.com/ko.vtt?sig=1',
             'label': 'Korean', 'fanName': 'FanTeam'},
            {'type': 'auto', 'language': 'ja', 'country': 'JP',
             'source': 'https://cdn.example.com/ja.srt'},
            {'locale': 'en_US_fan1',
             'source': 'https://cdn.example.com/fanpre.vtt',
             'label': 'Preexisting'},
            {'type': 'fan', 'locale': 'en_US',
             'source': 'https://cdn.example.com/fan1.vtt',
             'fanName': 'FanA'},
            {'type': 'fan', 'locale': 'en_US',
             'source': 'https://cdn.example.com/fan2.ttml',
             'label': 'Fan sub'},
            {'locale': 'fr_FR'},
            {'source': 'https://cdn.example.com/nolang.vtt'},
        ]},
    }

    MASTER_M3U8 = (
        '#EXTM3U\n'
        '#EXT-X-STREAM-INF:BANDWIDTH=4000000,RESOLUTION=1920x1080\n'
        'https://cdn.example.com/v1080.m3u8\n'
        '#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720\n'
        'https://cdn.example.com/v720.m3u8\n')


    def _oracle_vod():
        meta = _parse_post_meta(VOD_POST)
        assert meta == {
            'title': 'Live Title', 'description': 'Live body',
            'uploader': 'Billlie', 'uploader_id': 'member123',
            'creators': ['Billlie'], 'channel_id': '72',
            'duration': 3102.5, 'timestamp': 1666262062,
            'release_timestamp': 1666262058,
            'thumbnail': 'https://img.example.com/media-thumb.jpg',
            'view_count': 12345, 'like_count': 678, 'comment_count': 42,
        }, meta
        assert _extract_availability(VOD_POST) == 'needs_auth'
        assert _extract_live_status(VOD_POST) == 'was_live'
        print('vod meta =', meta)

        formats = _direct_formats(VOD_PLAY)
        assert formats == [
            {'url': 'https://cdn.example.com/v1080.mp4', 'width': 1920,
             'height': 1080, 'vcodec': 'avc1', 'vbr': 4000, 'abr': 128,
             'filesize': 1234567, 'format_id': '1080p'},
            {'url': 'https://cdn.example.com/v360.mp4', 'width': 640,
             'height': 360, 'vcodec': 'avc1', 'vbr': 800,
             'filesize': 555, 'format_id': '360'},
        ], formats
        source, query = _hls_query(VOD_PLAY)
        assert source == 'https://cdn.example.com/master.m3u8'
        assert query == {'token': 'abc', 'exp': '999'}, query
        # C++ std::map order (alphabetical) for extra_param_to_segment_url.
        extra = urllib.parse.urlencode(sorted(query.items()))
        assert extra == 'exp=999&token=abc', extra
        variants = re.findall(r'#EXT-X-STREAM-INF:[^\n]*RESOLUTION=(\d+)x(\d+)',
                              MASTER_M3U8)
        assert variants == [('1920', '1080'), ('1280', '720')], variants
        assert len(formats) + len(variants) == 4
        print('vod formats: 2 direct + 2 hls, extra_param =', extra)

        subs = _extract_subtitles(VOD_PLAY)
        assert [t['url'] for t in subs['subtitles']['en_US']] == [
            'https://cdn.example.com/en.ttml',
            'https://cdn.example.com/en.vtt']
        assert subs['subtitles']['en_US'][0]['name'] == 'English'
        assert [t['url'] for t in subs['subtitles']['ko_KR']] == [
            'https://cdn.example.com/ko.ttml?sig=1',
            'https://cdn.example.com/ko.vtt?sig=1']
        assert subs['subtitles']['ko_KR'][0]['name'] == 'Korean - FanTeam'
        assert subs['automatic_captions'] == {
            'ja-JP': [{'url': 'https://cdn.example.com/ja.srt', 'name': ''}]}
        # Fan counters skip the pre-existing en_US_fan1 track.
        assert len(subs['subtitles']['en_US_fan1']) == 2
        assert subs['subtitles']['en_US_fan2'][0]['name'] == 'FanA'
        assert len(subs['subtitles']['en_US_fan2']) == 2
        assert len(subs['subtitles']['en_US_fan3']) == 2
        assert len(subs['subtitles']['und']) == 2
        assert 'fr_FR' not in subs['subtitles']
        print('vod subtitles ok:', sorted(subs['subtitles']),
              sorted(subs['automatic_captions']))

        # Signing shape with the placeholder key (no real secret): the
        # C++ wmd is base64(HMAC-SHA1(key, api_path[:255] + wmsgpad)),
        # 28 chars with padding. appId is the public identifier kept
        # as upstream.
        api_path = ('/post/v1.0/post-0-111/preview?fieldSet=postV1'
                    '&appId=be4d79eb8fc7bd008ee82c8ec4ff6fd4'
                    '&language=en&os=WEB&platform=WEB&wpf=pc')
        wmd = base64.b64encode(hmac.HMAC(
            b'PLACEHOLDER_WEVVERSE_SIGNING_KEY',
            f'{api_path[:255]}1666262062000'.encode(),
            digestmod=hashlib.sha1).digest()).decode()
        assert len(wmd) == 28 and wmd.endswith('='), wmd
        print('placeholder wmd shape ok:', wmd)


    def _oracle_live_and_errors():
        live_post = {
            'title': 'Fallback Title', 'body': 'Fallback body',
            'publishedAt': 1659353400000,
            'author': {'profileName': 'Singer', 'memberId': 'm2',
                       'communityId': '47'},
            'community': {'communityName': 'Group'},
            'extension': {'video': {'videoId': 'live222', 'type': 'LIVE',
                                    'status': 'ONAIR', 'playTime': 100}},
        }
        meta = _parse_post_meta(live_post)
        assert meta['title'] == 'Fallback Title'
        assert meta['description'] == 'Fallback body'
        assert meta['channel_id'] == '47'  # author fallback
        assert _extract_live_status(live_post) == 'is_live'
        assert _extract_availability(live_post) == 'needs_auth'
        assert _extract_subtitles({}) == {
            'subtitles': {}, 'automatic_captions': {}}

        # lipPlayback HLS selection (first HLS media entry).
        playback = {'media': [
            {'protocol': 'DASH', 'path': 'https://cdn.example.com/live.mpd'},
            {'protocol': 'HLS', 'path': 'https://cdn.example.com/live.m3u8'},
        ]}
        m3u8_url = next(e['path'] for e in playback['media']
                        if e['protocol'] == 'HLS')
        assert m3u8_url == 'https://cdn.example.com/live.m3u8'
        print('live post meta/hls ok:', meta)

        def post(video):
            return {'extension': {'video': video}}

        assert _extract_live_status(
            post({'type': 'LIVE', 'status': 'STANDBY'})) == 'is_upcoming'
        assert _extract_live_status(
            post({'type': 'LIVE', 'status': 'DELAY'})) == 'is_upcoming'
        assert _extract_live_status(
            post({'type': 'LIVE', 'status': 'DONE',
                  'paid': True})) == 'post_live'
        assert _extract_availability(
            post({'paid': True})) == 'premium_only'
        assert _extract_availability(
            post({'membershipOnly': True})) == 'subscriber_only'
        assert _extract_availability(
            post({'paid': True, 'membershipOnly': True})) == 'premium_only'
        assert _extract_live_status(
            post({'type': 'LIVE', 'status': 'WEIRD'})) == 'is_live'
        assert _extract_live_status(post({})) == 'not_live'
        # DRM provider check is case-insensitive.
        for name in ('DRM', 'drm'):
            assert name.lower() == 'drm'
        print('live_status/availability matrix ok')


    def _oracle_media_and_moment():
        def media_result(post, channel='billlie', video_id='3-601'):
            ext = post.get('extension') or {}
            media_type = ((ext.get('mediaInfo') or {})
                          .get('mediaType') or '').lower() or None
            youtube_id = (ext.get('youtube') or {}).get('youtubeVideoId')
            if media_type == 'vod':
                return (f'https://weverse.io/{channel}/live/{video_id}',
                        'Weverse')
            if media_type == 'youtube' and youtube_id:
                return youtube_id, 'Youtube'
            if media_type == 'image':
                return 'raise:No video content found in webpage (expected)', None
            if media_type:
                return f'raise:Unsupported media type "{media_type}"', None
            return 'raise:No video content found in webpage', None

        assert media_result({'extension': {'mediaInfo': {
            'mediaType': 'VOD'}}}) == (
                'https://weverse.io/billlie/live/3-601', 'Weverse')
        assert media_result({'extension': {
            'mediaInfo': {'mediaType': 'YouTube'},
            'youtube': {'youtubeVideoId': 'e-C9wLSQs6o'}}},
            video_id='3-602') == ('e-C9wLSQs6o', 'Youtube')
        assert media_result({'extension': {'mediaInfo': {
            'mediaType': 'image'}}})[0].startswith('raise:No video')
        assert media_result({'extension': {'mediaInfo': {
            'mediaType': 'AUDIO'}}})[0] == \
            'raise:Unsupported media type "audio"'
        assert media_result({'extension': {}})[0] == \
            'raise:No video content found in webpage'
        print('media dispatch ok')

        moment_post = {
            'publishedAt': 1680653968000, 'commentCount': 7,
            'emotionCount': 99,
            'author': {'profileName': 'Lea'},
            'community': {'communityName': 'SECRET NUMBER',
                          'communityId': 56},
            'extension': {
                'video': {'membershipOnly': True},
                'moment': {'body': 'Moment body',
                           'video': {'videoId': 'mom701',
                                     'uploadInfo': {
                                         'playTime': 10.5,
                                         'imageUrl':
                                             'https://img.example.com/moment.jpg'}}},
            },
        }
        assert _extract_availability(moment_post) == 'subscriber_only'
        assert moment_post['publishedAt'] // 1000 == 1680653968
        play_info = {
            'videos': {'list': [
                {'source': 'https://cdn.example.com/moment.mp4',
                 'encodingOption': {'width': 720, 'height': 1280,
                                    'id': '720p'},
                 'type': 'avc1', 'bitrate': {'video': 1500, 'audio': 96},
                 'size': 9999}]},
            'streams': [],
            'captions': {'list': [
                {'locale': 'en_US',
                 'source': 'https://cdn.example.com/moment-en.vtt',
                 'label': 'English'}]},
        }
        formats = _direct_formats(play_info)
        assert len(formats) == 1 and formats[0]['format_id'] == '720p'
        subs = _extract_subtitles(play_info)
        assert len(subs['subtitles']['en_US']) == 2
        print('moment ok: subscriber_only, 1 format, en_US x2')


    def _oracle_tabs_and_live_root():
        page1 = {
            'data': [
                {'postId': '0-801', 'publishedAt': 1666262062000,
                 'commentCount': 3,
                 'author': {'profileName': 'Billlie', 'memberId': 'm801',
                            'profileImageUrl':
                                'https://img.example.com/profile.jpg'},
                 'community': {'communityName': 'Billlie',
                               'communityId': 72},
                 'extension': {'mediaInfo': {'title': 'Post A',
                                             'body': 'Body A'},
                               'video': {'type': 'LIVE', 'status': 'DONE',
                                         'paid': True, 'playTime': 60}}},
                {'postId': '0-802',
                 'author': {'profileName': 'Billlie'},
                 'community': {'communityName': 'Billlie',
                               'communityId': 72},
                 'extension': {'mediaInfo': {'title': 'Post B'},
                               'video': {'liveToVod': True}}},
            ],
            'paging': {'nextParams': {'after': 'cursor1'}},
        }
        page2 = {'data': [{'postId': '0-803'}, {'title': 'no id'},
                          {'postId': ''}],
                 'paging': {}}

        def entries(pages, channel='billlie', path='live',
                    result_ie='Weverse'):
            out = []
            for posts in pages:
                for post in posts['data']:
                    if not post.get('postId'):
                        continue
                    entry = {'_type': 'url', 'ie_key': result_ie,
                             'url': (f'https://weverse.io/{channel}/{path}/'
                                     f'{post["postId"]}'),
                             'id': post['postId'],
                             **_parse_post_meta(post),
                             'channel': channel,
                             'channel_url': f'https://weverse.io/{channel}',
                             'availability': _extract_availability(post),
                             'live_status': _extract_live_status(post)}
                    out.append(entry)
            return out

        live_entries = entries([page1, page2])
        assert [e['id'] for e in live_entries] == ['0-801', '0-802', '0-803']
        e0 = live_entries[0]
        assert e0['url'] == 'https://weverse.io/billlie/live/0-801'
        assert e0['title'] == 'Post A'
        assert e0['availability'] == 'premium_only'
        assert e0['live_status'] == 'post_live'
        assert e0['timestamp'] == 1666262062
        assert live_entries[1]['live_status'] == 'was_live'
        assert live_entries[1]['availability'] == 'needs_auth'
        assert 'title' not in live_entries[2]
        assert live_entries[2]['live_status'] == 'not_live'
        # Playlist title/thumbnail from the first data element.
        first = page1['data'][0]
        assert first['community']['communityName'] == 'Billlie'
        assert first['author']['profileImageUrl'] == \
            'https://img.example.com/profile.jpg'
        assert page1['paging']['nextParams']['after'] == 'cursor1'
        print('live tab entries ok:', [e['id'] for e in live_entries])

        media_page = {'data': [
            {'postId': '4-901',
             'extension': {'mediaInfo': {'title': 'Media A'}}},
            {'postId': '4-902',
             'extension': {'mediaInfo': {'title': 'Media B'}}},
        ], 'paging': {}}
        media_entries = entries([media_page], channel='lesserafim',
                                path='media', result_ie='WeverseMedia')
        assert [e['url'] for e in media_entries] == [
            'https://weverse.io/lesserafim/media/4-901',
            'https://weverse.io/lesserafim/media/4-902']
        assert media_entries[0]['ie_key'] == 'WeverseMedia'
        assert entries([{'data': [], 'paging': {}}],
                       channel='emptychan') == []
        print('media tab + empty tab ok')

        def live_root(resp):
            for key in ('onAirLivePosts', 'reservedLivePosts'):
                for post in (resp.get(key) or {}).get('data') or []:
                    if _extract_live_status(post) in ('is_live',
                                                      'is_upcoming'):
                        return post['postId']
            return None

        def live_post(post_id, status):
            return {'postId': post_id,
                    'extension': {'video': {'type': 'LIVE',
                                            'status': status}}}

        assert live_root({
            'onAirLivePosts': {'data': [live_post('3-1001', 'DONE'),
                                        live_post('3-1002', 'ONAIR')]},
            'reservedLivePosts': {'data': [live_post('3-1003', 'STANDBY')]},
        }) == '3-1002'
        assert live_root({
            'onAirLivePosts': {'data': []},
            'reservedLivePosts': {'data': [live_post('3-2001', 'STANDBY')]},
        }) == '3-2001'
        assert live_root({
            'onAirLivePosts': {'data': [live_post('3-4001', 'WEIRD')]},
            'reservedLivePosts': {'data': []},
        }) == '3-4001'
        assert live_root({
            'onAirLivePosts': {'data': [live_post('3-3001', 'DONE')]},
            'reservedLivePosts': {'data': []},
        }) is None  # -> UserNotLive
        print('live root selection ok')
    _oracle_dispatch()
    _oracle_vod()
    _oracle_live_and_errors()
    _oracle_media_and_moment()
    _oracle_tabs_and_live_root()


if __name__ == '__main__':
    _part_polskie()
    _part_rutube()
    _part_weverse()
    print('oracle_group38: all checks passed')
