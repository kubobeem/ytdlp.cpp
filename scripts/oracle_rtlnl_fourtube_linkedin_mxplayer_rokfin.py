"""Oracle for batch1 rtlnl+fourtube+linkedin+mxplayer+rokfin."""


def _part_rtlnl():
    """Oracle for batch1 rtlnl.py portion of ytdlp.cpp.

    Plain-Python replication of key transformations in
    batch1_draft_rtlnl.cpp / upstream rtlnl.py (RtlNl, RTLLuTeleVOD,
    RTLLuArticle, RTLLuLive, RTLLuRadio + RTLLuBaseIE), using the same
    canned fixtures as batch1_draft_rtlnl_test.cpp. No upstream
    import, no network.
    Usage: python3 batch1_draft_rtlnl_oracle.py
    Prints the expected values the C++ tests assert, and self-checks
    the registration-order claim (suitable() is not virtual in C++;
    rtlnl.py has no lookaround / suitable() override, but the
    unanchored RTLLu tails make contrived URLs match two classes, so
    order IS load-bearing -- proven below by dispatching the overlap
    cases in upstream file order too, where they resolve differently).
    Registration therefore follows _extractors.py order, not file
    order.
    """


    def _part_rtlnl():
        import json
        import re

        class OracleError(Exception):
            """ExtractorError in C++ (KeyError/TypeError upstream)."""

        def _drop_none(d):
            return {k: v for k, v in d.items() if v is not None}

        def _proto_relative_url(url):
            # sanitize_url(url, scheme='https') subset the fixtures
            # exercise: protocol-relative gains https:, absolute URLs
            # pass through.
            return 'https:' + url if url.startswith('//') else url

        def _parse_duration(s):
            # parse_duration subset: non-string -> None; colon form
            # [hh:]mm:ss[.ms] (the fixtures' shapes).
            if not isinstance(s, str):
                return None
            m = re.match(
                r'(?:(?:(?P<h>[0-9]+):)?(?P<m>[0-9]+):)?'
                r'(?P<s>[0-9]+)(?P<ms>[.][0-9]+)?$', s.strip())
            if not m:
                return None
            total = int(m.group('s')) + float(m.group('ms') or 0)
            if m.group('m'):
                total += 60 * int(m.group('m'))
            if m.group('h'):
                total += 3600 * int(m.group('h'))
            return total

        # ---- dispatch / registration order ----
        # Upstream _VALID_URL patterns verbatim (RtlNl (?x) flattened).
        _patterns = {
            'RtlNl':
                r'https?://(?:(?:www|static)\.)?'
                r'(?:rtlxl\.nl/(?:[^\#]*\#!|programma)/[^/]+/|'
                r'rtl\.nl/(?:(?:system/videoplayer/(?:[^/]+/)+'
                r'(?:video_)?embed\.html|embed)\b.+?\buuid=|video/)|'
                r'embed\.rtl\.nl/\#uuid=)(?P<id>[0-9a-f-]+)',
            'RTLLuTeleVOD':
                r'https?://(?:www\.)?rtl\.lu/'
                r'(tele/(?P<slug>[\w-]+)/v/|video/)(?P<id>\d+)(\.html)?',
            'RTLLuArticle':
                r'https?://(?:(www|5minutes|today)\.)rtl\.lu/'
                r'(?:[\w-]+)/(?:[\w-]+)/a/(?P<id>\d+)\.html',
            'RTLLuLive':
                r'https?://www\.rtl\.lu/(?:tele|radio)/'
                r'(?P<id>live(?:-\d+)?|lauschteren)',
            'RTLLuRadio':
                r'https?://www\.rtl\.lu/radio/(?:[\w-]+)/s/'
                r'(?P<id>\d+)(\.html)?',
        }
        # _extractors.py order (what register_rtlnl_extractors uses)
        # vs upstream file order (definitions in the .cpp).
        extractors_order = ['RTLLuArticle', 'RTLLuLive', 'RTLLuRadio',
                            'RTLLuTeleVOD', 'RtlNl']
        file_order = ['RtlNl', 'RTLLuTeleVOD', 'RTLLuArticle',
                      'RTLLuLive', 'RTLLuRadio']
        patterns = [(k, _patterns[k]) for k in extractors_order]

        def dispatch(url, order=patterns):
            for key, pat in order:
                m = re.match(pat, url)
                if m:
                    return key, m.groupdict()
            return None, {}

        cases = [
            # RtlNl upstream _TESTS (incl. only_matching).
            ('https://www.rtlxl.nl/programma/rtl-nieuws/'
             '0bd1384d-d970-3086-98bb-5c104e10c26f',
             'RtlNl', '0bd1384d-d970-3086-98bb-5c104e10c26f'),
            ('http://www.rtlxl.nl/#!/rtl-nieuws-132237/'
             '82b1aad1-4a14-3d7b-b554-b0aed1b2c416',
             'RtlNl', '82b1aad1-4a14-3d7b-b554-b0aed1b2c416'),
            ('http://www.rtl.nl/system/videoplayer/derden/rtlnieuws/'
             'video_embed.html#uuid=84ae5571-ac25-4225-ae0c-'
             'ef8d9efb2aed/autoplay=false',
             'RtlNl', '84ae5571-ac25-4225-ae0c-ef8d9efb2aed'),
            ('http://www.rtlxl.nl/#!/afl-2-257632/'
             '52a74543-c504-4cde-8aa8-ec66fe8d68a7',
             'RtlNl', '52a74543-c504-4cde-8aa8-ec66fe8d68a7'),
            ('http://www.rtl.nl/system/videoplayer/derden/embed.html'
             '#!/uuid=bb0353b0-d6a4-1dad-90e9-18fe75b8d1f0',
             'RtlNl', 'bb0353b0-d6a4-1dad-90e9-18fe75b8d1f0'),
            ('http://rtlxl.nl/?_ga=1.204735956.572365465.1466978370'
             '#!/rtl-nieuws-132237/3c487912-023b-49ac-903e-'
             '2c5d79f8410f',
             'RtlNl', '3c487912-023b-49ac-903e-2c5d79f8410f'),
            ('https://www.rtl.nl/video/'
             'c603c9c2-601d-4b5e-8175-64f1e942dc7d/',
             'RtlNl', 'c603c9c2-601d-4b5e-8175-64f1e942dc7d'),
            ('https://static.rtl.nl/embed/?uuid='
             '1a2970fc-5c0b-43ff-9fdc-927e39e6d1bc&autoplay=false',
             'RtlNl', '1a2970fc-5c0b-43ff-9fdc-927e39e6d1bc'),
            ('https://embed.rtl.nl/#uuid='
             '84ae5571-ac25-4225-ae0c-ef8d9efb2aed/autoplay=false',
             'RtlNl', '84ae5571-ac25-4225-ae0c-ef8d9efb2aed'),
            ('https://rtl.nl/video/c603c9c2-601d-4b5e-8175-'
             '64f1e942dc7d',
             'RtlNl', 'c603c9c2-601d-4b5e-8175-64f1e942dc7d'),
            # Uppercase hex outside [0-9a-f-]; host suffix; embed
            # host needs #uuid=; programma without id.
            ('https://www.rtl.nl/video/C603C9C2-601D-4B5E-8175-'
             '64F1E942DC7D/', None, None),
            ('https://rtl.nl.evil.example.com/video/c603c9c2-601d-'
             '4b5e-8175-64f1e942dc7d/', None, None),
            ('https://embed.rtl.nl/?uuid=84ae5571-ac25-4225-ae0c-'
             'ef8d9efb2aed', None, None),
            ('https://www.rtlxl.nl/programma/rtl-nieuws/', None, None),
            # RTLLu upstream _TESTS.
            ('https://www.rtl.lu/tele/de-journal-vun-der-tele/v/'
             '3266757.html', 'RTLLuTeleVOD', '3266757'),
            ('https://www.rtl.lu/video/3295215',
             'RTLLuTeleVOD', '3295215'),
            ('https://rtl.lu/video/3295215', 'RTLLuTeleVOD', '3295215'),
            ('https://www.rtl.lu/sport/news/a/1934360.html',
             'RTLLuArticle', '1934360'),
            ('https://5minutes.rtl.lu/espace-frontaliers/'
             'frontaliers-en-questions/a/1853173.html',
             'RTLLuArticle', '1853173'),
            ('https://today.rtl.lu/entertainment/news/a/1936203.html',
             'RTLLuArticle', '1936203'),
            # Article subdomain + .html required upstream.
            ('https://rtl.lu/sport/news/a/1934360.html', None, None),
            ('https://www.rtl.lu/sport/news/a/1934360', None, None),
            ('https://www.rtl.lu/tele/live', 'RTLLuLive', 'live'),
            ('https://www.rtl.lu/tele/live-2', 'RTLLuLive', 'live-2'),
            ('https://www.rtl.lu/radio/lauschteren',
             'RTLLuLive', 'lauschteren'),
            # Unanchored Live tail.
            ('https://www.rtl.lu/tele/live-3', 'RTLLuLive', 'live-3'),
            ('https://www.rtl.lu/tele/livefoo', 'RTLLuLive', 'live'),
            ('https://www.rtl.lu/tele/live-2x', 'RTLLuLive', 'live-2'),
            ('https://rtl.lu/tele/live', None, None),
            ('https://www.rtl.lu/radio/5-vir-12/s/4033058.html',
             'RTLLuRadio', '4033058'),
            ('https://rtl.lu/radio/5-vir-12/s/4033058.html',
             None, None),
            ('https://example.com/video/123', None, None),
            # Load-bearing overlaps (_extractors.py order decides).
            ('https://www.rtl.lu/tele/live/a/123.html',
             'RTLLuArticle', '123'),
            ('https://www.rtl.lu/video/123/a/456.html',
             'RTLLuArticle', '456'),
            ('https://www.rtl.lu/tele/live/v/123.html',
             'RTLLuLive', 'live'),
            ('https://www.rtl.lu/radio/lauschteren/s/123.html',
             'RTLLuLive', 'lauschteren'),
            ('https://www.rtl.lu/radio/live/s/123',
             'RTLLuLive', 'live'),
        ]
        for url, key, vid in cases:
            got_key, groups = dispatch(url)
            assert got_key == key, (url, got_key)
            if vid is not None:
                assert groups['id'] == vid, (url, groups)
            print(f'dispatch {url} -> {key} id={vid}')

        # Order is load-bearing. Pairwise constraints from the
        # overlaps: Article < Live, Article < TeleVOD, Live < Radio,
        # Live < TeleVOD. File order violates the TeleVOD ones
        # (TeleVOD precedes Article/Live there); Article<Live and
        # Live<Radio hold in both orders.
        file_patterns = [(k, _patterns[k]) for k in file_order]
        overlaps = {
            'https://www.rtl.lu/tele/live/v/123.html':
                ('RTLLuLive', 'RTLLuTeleVOD'),
            'https://www.rtl.lu/video/123/a/456.html':
                ('RTLLuArticle', 'RTLLuTeleVOD'),
            'https://www.rtl.lu/tele/live/a/123.html':
                ('RTLLuArticle', 'RTLLuArticle'),
            'https://www.rtl.lu/radio/lauschteren/s/123.html':
                ('RTLLuLive', 'RTLLuLive'),
            'https://www.rtl.lu/radio/live/s/123':
                ('RTLLuLive', 'RTLLuLive'),
        }
        for url, (want, file_want) in overlaps.items():
            assert dispatch(url)[0] == want, url
            assert dispatch(url, file_patterns)[0] == file_want, url
            print(f'overlap {url}: _extractors order -> {want}, '
                  f'file order -> {file_want} (order load-bearing)')

        # ---- shared m3u8 fixture parsing (subset) ----
        master_m3u8 = (
            '#EXTM3U\n'
            '#EXT-X-MEDIA:TYPE=SUBTITLES,GROUP-ID="subs",'
            'NAME="English",LANGUAGE="en",'
            'URI="https://cdn.example.com/subs/en.m3u8"\n'
            '#EXT-X-STREAM-INF:BANDWIDTH=2000000,RESOLUTION=1280x720,'
            'SUBTITLES="subs"\n'
            'https://cdn.example.com/tele/720.m3u8\n'
            '#EXT-X-STREAM-INF:BANDWIDTH=800000,RESOLUTION=640x360,'
            'SUBTITLES="subs"\n'
            'https://cdn.example.com/tele/360.m3u8\n')
        single_m3u8 = (
            '#EXTM3U\n'
            '#EXT-X-STREAM-INF:BANDWIDTH=1000000,RESOLUTION=640x360\n'
            'https://cdn.example.com/single/360.m3u8\n')
        manifests = {
            'https://manifest.example.com/vod/main.m3u8': master_m3u8,
            'http://manifest.us.rtl.nl/vod/default.m3u8': single_m3u8,
            'https://cdn.example.com/tele/master.m3u8': master_m3u8,
            'https://cdn.example.com/five/master.m3u8': single_m3u8,
            'https://cdn.example.com/live/master.m3u8': single_m3u8,
            'https://cdn.example.com/first/master.m3u8': single_m3u8,
        }

        def parse_m3u8(doc, ext=None, m3u8_id=None):
            # _parse_m3u8_formats_and_subtitles subset the tests
            # assert: variant url/ext/height/tbr, format_id carries
            # m3u8_id when given, subtitle renditions by language.
            formats, subtitles = [], {}
            lines = doc.splitlines()
            for i, line in enumerate(lines):
                if line.startswith('#EXT-X-MEDIA:') \
                        and 'TYPE=SUBTITLES' in line:
                    lang = re.search(r'LANGUAGE="([^"]+)"', line)
                    uri = re.search(r'URI="([^"]+)"', line)
                    subtitles.setdefault(
                        lang.group(1) if lang else 'und', []).append(
                        {'url': uri.group(1)})
                elif line.startswith('#EXT-X-STREAM-INF:'):
                    bw = re.search(r'BANDWIDTH=(\d+)', line)
                    res = re.search(r'RESOLUTION=\d+x(\d+)', line)
                    fmt = {'url': lines[i + 1]}
                    if ext:
                        fmt['ext'] = ext
                    if m3u8_id:
                        fmt['format_id'] = m3u8_id
                    if res:
                        fmt['height'] = int(res.group(1))
                    if bw:
                        fmt['tbr'] = int(bw.group(1)) / 1000
                    formats.append(fmt)
            return formats, subtitles

        def extract_m3u8(url, ext=None, m3u8_id=None, fatal=True):
            if url not in manifests:
                if fatal:
                    raise OracleError(f'manifest fetch failed: {url}')
                return [], {}
            return parse_m3u8(manifests[url], ext, m3u8_id)

        # ---- RtlNl ----
        def rtl_nl_extract(uuid, info):
            # info=None models a failed _download_json.
            if info is None:
                raise OracleError('Unable to download JSON')
            try:
                if not isinstance(info, dict):
                    raise TypeError('info not a dict')
                material = info['material'][0]
                title = info['abstracts'][0]['name']
                subtitle = material.get('title')
                if subtitle:
                    title += f' - {subtitle}'
                description = material.get('synopsis')
                meta = info.get('meta', {})
                videopath = material['videopath']
                m3u8_url = meta.get(
                    'videohost', 'http://manifest.us.rtl.nl') + videopath
            except (KeyError, IndexError, TypeError,
                    AttributeError) as e:
                raise OracleError(str(e))
            formats, _subs = extract_m3u8(
                m3u8_url, ext='mp4', m3u8_id='hls', fatal=False)
            thumbnails = []
            # '"thumb_base_url"' is literally quoted upstream.
            for p in ('poster_base_url', '"thumb_base_url"'):
                if not meta.get(p):
                    continue
                try:
                    base = meta[p] + uuid
                except TypeError as e:
                    raise OracleError(str(e))
                width = re.search(r'/sz=([0-9]+)', meta[p])
                height = re.search(r'/sz=[0-9]+x([0-9]+)', meta[p])
                thumbnails.append(_drop_none({
                    'url': _proto_relative_url(base),
                    'width': int(width.group(1)) if width else None,
                    'height': int(height.group(1)) if height else None,
                }))
            try:
                timestamp = material['original_date']
            except KeyError as e:
                raise OracleError(str(e))
            return _drop_none({
                'id': uuid,
                'title': title,
                'formats': formats,
                'timestamp': timestamp,
                'description': description,
                'duration': _parse_duration(material.get('duration')),
                'thumbnails': thumbnails,
            }), m3u8_url

        main_uuid = '0bd1384d-d970-3086-98bb-5c104e10c26f'
        v, m3u8_url = rtl_nl_extract(main_uuid, json.loads(
            '{"material":[{"title":"Sub title",'
            '"synopsis":"A description","videopath":"/vod/main.m3u8",'
            '"original_date":1593293400,"duration":"11:01.08"}],'
            '"abstracts":[{"name":"RTL Nieuws"}],'
            '"meta":{"videohost":"https://manifest.example.com",'
            '"poster_base_url":"//screenshots.example.com/'
            'sz=640x360/uuid=",'
            '"\\"thumb_base_url\\"":"https://screenshots.example.com/'
            'sz=320x180/uuid=",'
            '"thumb_base_url":"https://wrong.example.com/'
            'sz=1x1/uuid="}}'))
        assert m3u8_url == \
            'https://manifest.example.com/vod/main.m3u8'
        assert v['title'] == 'RTL Nieuws - Sub title'
        assert v['description'] == 'A description'
        assert v['timestamp'] == 1593293400
        assert abs(v['duration'] - 661.08) < 0.001
        assert len(v['formats']) == 2
        assert v['formats'][0]['url'] == \
            'https://cdn.example.com/tele/720.m3u8'
        assert v['formats'][0]['ext'] == 'mp4'
        assert 'hls' in v['formats'][0]['format_id']
        assert v['formats'][0]['height'] == 720
        assert v['formats'][0]['tbr'] == 2000
        assert v['formats'][1]['height'] == 360
        # Quoted thumb key read, unquoted ignored.
        assert v['thumbnails'] == [
            {'url': 'https://screenshots.example.com/sz=640x360/'
                    f'uuid={main_uuid}', 'width': 640, 'height': 360},
            {'url': 'https://screenshots.example.com/sz=320x180/'
                    f'uuid={main_uuid}', 'width': 320, 'height': 180},
        ], v['thumbnails']
        print(f"RtlNl main: title={v['title']!r} "
              f"duration={v['duration']} formats={len(v['formats'])} "
              f"thumbnails={v['thumbnails']}")

        v, m3u8_url = rtl_nl_extract(
            'aaaaaaaa-1111-2222-3333-444444444444', json.loads(
                '{"material":[{"videopath":"/vod/default.m3u8",'
                '"original_date":1461951000}],'
                '"abstracts":[{"name":"RTL Nieuws"}]}'))
        assert m3u8_url == \
            'http://manifest.us.rtl.nl/vod/default.m3u8'
        assert v['title'] == 'RTL Nieuws'
        assert 'description' not in v and 'duration' not in v
        assert v['thumbnails'] == [] and len(v['formats']) == 1
        print(f'RtlNl default videohost: {m3u8_url} '
              f"formats={len(v['formats'])} thumbnails=[]")

        v, _ = rtl_nl_extract(
            'bbbbbbbb-1111-2222-3333-444444444444', json.loads(
                '{"material":[{"title":"","synopsis":"",'
                '"videopath":"/vod/main.m3u8","original_date":null,'
                '"duration":123}],"abstracts":[{"name":"Sparse"}],'
                '"meta":{"videohost":"https://manifest.example.com",'
                '"poster_base_url":"https://img.example.com/'
                'poster?uuid=",'
                '"thumb_base_url":"https://wrong.example.com/'
                'sz=1x1/uuid="}}'))
        assert v['title'] == 'Sparse' and v['description'] == ''
        assert 'timestamp' not in v and 'duration' not in v
        assert v['thumbnails'] == [{
            'url': 'https://img.example.com/poster?uuid='
                   'bbbbbbbb-1111-2222-3333-444444444444'}]
        assert len(v['formats']) == 2
        print(f"RtlNl sparse: thumbnails={v['thumbnails']} "
              'timestamp/duration dropped')

        v, _ = rtl_nl_extract(
            'cccccccc-1111-2222-3333-444444444444', json.loads(
                '{"material":[{"synopsis":"No manifest",'
                '"videopath":"/vod/missing.m3u8",'
                '"original_date":1424039400,"duration":"0:30.474"}],'
                '"abstracts":[{"name":"RTL Nieuws"}],'
                '"meta":{"videohost":"https://manifest.example.com"}}'))
        assert v['formats'] == []  # fatal=False
        assert abs(v['duration'] - 30.474) < 0.001
        print('RtlNl manifest failure: formats=[] (fatal=False), '
              f"duration={v['duration']}")

        v, _ = rtl_nl_extract(
            'e000000a-0000-0000-0000-00000000000a', json.loads(
                '{"material":[{"synopsis":7,'
                '"videopath":"/vod/main.m3u8","original_date":1}],'
                '"abstracts":[{"name":42}],'
                '"meta":{"videohost":"https://manifest.example.com"}}'))
        assert v['title'] == 42 and v['description'] == 7
        print('RtlNl verbatim: title=42 description=7 '
              '(non-string, no subtitle)')

        v, _ = rtl_nl_extract(
            'e0000004-0000-0000-0000-000000000004', json.loads(
                '{"material":[{"title":42,'
                '"videopath":"/vod/main.m3u8","original_date":1}],'
                '"abstracts":[{"name":"X"}],'
                '"meta":{"videohost":"https://manifest.example.com"}}'))
        assert v['title'] == 'X - 42'  # f-string stringifies
        print("RtlNl numeric subtitle: title='X - 42'")

        bad_infos = {
            'material []': '{"material":[],"abstracts":[{"name":"X"}]}',
            'no abstracts':
                '{"material":[{"videopath":"/vod/main.m3u8",'
                '"original_date":1}]}',
            'no name':
                '{"material":[{"videopath":"/vod/main.m3u8",'
                '"original_date":1}],"abstracts":[{}]}',
            'numeric name with subtitle':
                '{"material":[{"title":"Sub",'
                '"videopath":"/vod/main.m3u8","original_date":1}],'
                '"abstracts":[{"name":42}]}',
            'no videopath':
                '{"material":[{"original_date":1}],'
                '"abstracts":[{"name":"X"}]}',
            'videohost null':
                '{"material":[{"videopath":"/vod/main.m3u8",'
                '"original_date":1}],"abstracts":[{"name":"X"}],'
                '"meta":{"videohost":null}}',
            'meta null':
                '{"material":[{"videopath":"/vod/main.m3u8",'
                '"original_date":1}],"abstracts":[{"name":"X"}],'
                '"meta":null}',
            'material[0] str':
                '{"material":["junk"],"abstracts":[{"name":"X"}]}',
            'poster numeric':
                '{"material":[{"videopath":"/vod/main.m3u8",'
                '"original_date":1}],"abstracts":[{"name":"X"}],'
                '"meta":{"videohost":"https://manifest.example.com",'
                '"poster_base_url":42}}',
            'info not object': '[{"material":[]}]',
            'no original_date':
                '{"material":[{"videopath":"/vod/main.m3u8"}],'
                '"abstracts":[{"name":"X"}],'
                '"meta":{"videohost":"https://manifest.example.com"}}',
        }
        for label, info_json in bad_infos.items():
            try:
                rtl_nl_extract('e0000000-0000-0000-0000-000000000000',
                               json.loads(info_json))
            except OracleError:
                print(f'RtlNl error ok: {label}')
            else:
                raise AssertionError(f'expected error: {label}')
        try:
            rtl_nl_extract('ffffffff-1111-2222-3333-444444444444', None)
        except OracleError:
            print('RtlNl error ok: JSON fetch failure')
        else:
            raise AssertionError('expected error: JSON fetch failure')

        # ---- RTLLuBase ----
        _MEDIA_REGEX = {
            'video': r'<rtl-player\s[^>]*\bhls\s*=\s*"([^"]+)',
            'audio': r'<rtl-audioplayer\s[^>]*\bsrc\s*=\s*"([^"]+)',
            'thumbnail': r'<rtl-player\s[^>]*\bposter\s*=\s*"([^"]+)',
        }

        def og_search(webpage, prop):
            m = re.search(
                r'<meta[^>]+property="og:%s"[^>]+content="([^"]*)"'
                % prop, webpage)
            return m.group(1) if m else None

        def page(title='', desc='', image='', body=''):
            out = '<html><head>'
            if title:
                out += f'<meta property="og:title" content="{title}">'
            if desc:
                out += ('<meta property="og:description" '
                        f'content="{desc}">')
            if image:
                out += f'<meta property="og:image" content="{image}">'
            return out + f'</head><body>{body}</body></html>'

        def rtl_lu_extract(url, webpage):
            key, groups = dispatch(url)
            assert key and key.startswith('RTLLu'), (url, key)
            video_id = groups['id']
            is_live = video_id in ('live', 'live-2', 'lauschteren')
            if webpage is None:
                raise OracleError('Unable to download webpage')
            media = {}
            for media_type, pat in _MEDIA_REGEX.items():
                m = re.search(pat, webpage)
                media[media_type] = m.group(1) if m else None
            formats, subtitles = [], {}
            if media['video'] is not None:
                formats, subtitles = extract_m3u8(
                    media['video'], fatal=True)
            if media['audio'] is not None:
                formats.append({'url': media['audio'], 'ext': 'mp3',
                                'vcodec': 'none'})
            return _drop_none({
                'id': video_id,
                'title': og_search(webpage, 'title'),
                'description': og_search(webpage, 'description'),
                'formats': formats,
                'subtitles': subtitles,
                'thumbnail': media['thumbnail']
                    or og_search(webpage, 'image'),
                'is_live': is_live,
            })

        v = rtl_lu_extract(
            'https://www.rtl.lu/video/3266757', page(
                'Informatiounsversammlung', 'Tele desc',
                'https://img.example.com/og-tele.jpg',
                '<rtl-player hls="https://cdn.example.com/tele/'
                'master.m3u8" poster="https://img.example.com/'
                'tele.jpg"></rtl-player>'
                '<rtl-audioplayer src="https://cdn.example.com/'
                'tele.mp3"></rtl-audioplayer>'))
        assert v['id'] == '3266757' and v['is_live'] is False
        assert v['thumbnail'] == 'https://img.example.com/tele.jpg'
        assert len(v['formats']) == 3
        assert v['formats'][0]['height'] == 720
        assert v['formats'][2] == {
            'url': 'https://cdn.example.com/tele.mp3', 'ext': 'mp3',
            'vcodec': 'none'}
        assert len(v['subtitles']['en']) == 1
        assert 'subs/en.m3u8' in v['subtitles']['en'][0]['url']
        print(f"RTLLuTeleVOD video+audio: formats="
              f"{[f['url'] for f in v['formats']]} "
              f"subtitles={v['subtitles']}")

        v = rtl_lu_extract(
            'https://www.rtl.lu/tele/de-journal/v/3266758.html', page(
                'De Journal', '', 'https://img.example.com/journal.jpg',
                '<rtl-audioplayer src="https://cdn.example.com/'
                'journal.mp3"></rtl-audioplayer>'))
        assert v['id'] == '3266758' and 'description' not in v
        assert v['thumbnail'] == \
            'https://img.example.com/journal.jpg'
        assert len(v['formats']) == 1
        assert v['formats'][0]['ext'] == 'mp3'
        assert v['subtitles'] == {}
        print('RTLLuTeleVOD slug audio-only: og thumbnail fallback, '
              'subtitles={}')

        v = rtl_lu_extract(
            'https://www.rtl.lu/video/777001', page(
                'Single Quote', '', '',
                "<rtl-player hls='https://cdn.example.com/tele/"
                "master.m3u8' poster='https://img.example.com/"
                "sq.jpg'></rtl-player>"
                '<rtl-audioplayer src="https://cdn.example.com/'
                'sq.mp3"></rtl-audioplayer>'))
        assert [f['url'] for f in v['formats']] == \
            ['https://cdn.example.com/sq.mp3']
        assert 'thumbnail' not in v
        print('RTLLu single-quoted hls/poster: no match, audio only')

        v = rtl_lu_extract('https://www.rtl.lu/video/777002',
                           '<html><body>bare</body></html>')
        assert v == {'id': '777002', 'formats': [], 'subtitles': {},
                     'is_live': False}, v
        print(f'RTLLu bare page: {v}')

        for label, url, webpage in [
                ('manifest failure fatal=True',
                 'https://www.rtl.lu/video/777003',
                 page('Broken', '', '',
                      '<rtl-player hls="https://cdn.example.com/'
                      'missing/master.m3u8"></rtl-player>')),
                ('webpage fetch failure',
                 'https://www.rtl.lu/video/777004', None)]:
            try:
                rtl_lu_extract(url, webpage)
            except OracleError:
                print(f'RTLLu error ok: {label}')
            else:
                raise AssertionError(f'expected error: {label}')

        v = rtl_lu_extract(
            'https://www.rtl.lu/video/777005', page(
                'Two Players', '', '',
                '<rtl-player poster="https://img.example.com/'
                'first.jpg" hls="https://cdn.example.com/first/'
                'master.m3u8"></rtl-player>'
                '<rtl-player hls="https://cdn.example.com/tele/'
                'master.m3u8" poster="https://img.example.com/'
                'second.jpg"></rtl-player>'))
        assert [f['url'] for f in v['formats']] == \
            ['https://cdn.example.com/single/360.m3u8']
        assert v['thumbnail'] == 'https://img.example.com/first.jpg'
        print('RTLLu two players: first wins, poster-before-hls ok')

        v = rtl_lu_extract(
            'https://www.rtl.lu/sport/news/a/1934360.html', page(
                'Sport News', 'Sport desc',
                'https://img.example.com/sport.jpg',
                '<rtl-audioplayer src="https://cdn.example.com/'
                'sport.mp3"></rtl-audioplayer>'))
        assert v['id'] == '1934360' and len(v['formats']) == 1
        assert v['formats'][0]['ext'] == 'mp3'
        assert v['is_live'] is False
        print('RTLLuArticle www audio-only ok')

        v = rtl_lu_extract(
            'https://5minutes.rtl.lu/espace-frontaliers/'
            'frontaliers-en-questions/a/1853173.html', page(
                'Frontaliers', '5min desc', '',
                '<rtl-player hls = "https://cdn.example.com/five/'
                'master.m3u8" poster="https://img.example.com/'
                'five.jpg"></rtl-player>'))
        assert v['id'] == '1853173' and len(v['formats']) == 1
        assert v['formats'][0]['height'] == 360
        print("RTLLuArticle 5minutes video-only ok (spaces around =)")

        v = rtl_lu_extract(
            'https://today.rtl.lu/entertainment/news/a/1936203.html',
            page('Once Upon A Time', 'Witchy desc',
                 'https://img.example.com/today.jpg',
                 '<p>no player</p>'))
        assert v['formats'] == [] and v['subtitles'] == {}
        assert v['thumbnail'] == 'https://img.example.com/today.jpg'
        print('RTLLuArticle today no-player: formats=[] subtitles={}')

        for url, title, thumb, live in [
                ('https://www.rtl.lu/tele/live', 'RTL - Tele LIVE',
                 'channel1.jpg', True),
                ('https://www.rtl.lu/tele/live-2', 'RTL - Tele LIVE 2',
                 'channel2.jpg', True),
                ('https://www.rtl.lu/radio/lauschteren',
                 'RTL - Radio LIVE', 'rtlradiowebtv.jpg', True),
                ('https://www.rtl.lu/tele/live-3', 'RTL - Tele LIVE 3',
                 None, False)]:
            body = ('<rtl-player hls="https://cdn.example.com/live/'
                    'master.m3u8"')
            if thumb:
                body += (f' poster="https://img.example.com/{thumb}"')
            body += '></rtl-player>'
            v = rtl_lu_extract(url, page(title, '', '', body))
            assert v['is_live'] is live, (url, v)
            assert len(v['formats']) == 1
            if thumb:
                assert v['thumbnail'] == \
                    f'https://img.example.com/{thumb}'
            print(f"RTLLuLive {url}: id={v['id']} is_live={live}")

        v = rtl_lu_extract(
            'https://www.rtl.lu/radio/5-vir-12/s/4033058.html', page(
                '5 vir 12 - Stau um Stau', 'Radio desc',
                'https://img.example.com/radio.jpg',
                '<rtl-audioplayer src="https://cdn.example.com/'
                'radio.mp3"></rtl-audioplayer>'))
        assert v['id'] == '4033058'
        assert v['formats'] == [{
            'url': 'https://cdn.example.com/radio.mp3', 'ext': 'mp3',
            'vcodec': 'none'}]
        assert v['is_live'] is False
        print('RTLLuRadio audio-only ok')

        print('rtlnl oracle: all checks passed')


    if __name__ == '__main__':
        _part_rtlnl()


def _part_fourtube():
    """Oracle for batch1 fourtube.py portion of ytdlp.cpp.

    Plain-Python replication of key transformations in
    batch1_draft_fourtube.cpp / upstream fourtube.py (FourTube, Fux,
    PornTube, PornerBros + FourTubeBaseIE), using the same canned
    fixtures as batch1_draft_fourtube_test.cpp. No upstream import, no
    network. Usage: python3 batch1_draft_fourtube_oracle.py
    Prints the expected values the C++ tests assert, and self-checks
    the registration-order claim (the four _VALID_URL patterns are
    host-disjoint, so order is NOT load-bearing -- proven below by
    dispatching every case in reversed order too; _extractors.py
    swaps PornTube/PornerBros relative to file order).
    """


    def _part_fourtube():
        import base64
        import datetime
        import html as html_mod
        import json
        import re
        import urllib.parse

        class OracleError(Exception):
            """ExtractorError in C++ (KeyError/TypeError/ValueError
            upstream; see the .cpp header deviations)."""

        def _drop_none(d):
            return {k: v for k, v in d.items() if v is not None}

        def _clean_html(s):
            if s is None:
                return None
            return html_mod.unescape(re.sub(r'<[^>]+>', '', s)).strip()

        def _url_or_none(url):
            if not url or not isinstance(url, str):
                return None
            url = url.strip()
            return url if re.match(
                r'(?:(?:https?|rtm(?:pt?[es]?|fp)|ftps?|wss?):)?//',
                url) else None

        def _int_or_none(v):
            try:
                return int(v)
            except (ValueError, TypeError, OverflowError):
                return None

        def _scalar_str(v):
            # C++ ft_scalar_str: null/dict/list raise; bool is
            # 'True'/'False'; integral float loses the '.0' (Value
            # int/float conflation, see .cpp header).
            if v is None or isinstance(v, (dict, list)):
                raise OracleError('scalar')
            if isinstance(v, float) and v == int(v):
                return str(int(v))
            return str(v)

        # ---- dispatch / registration order ----
        # Upstream _VALID_URL patterns verbatim, upstream file order.
        patterns = [
            ('FourTube',
             r'https?://(?:(?P<kind>www|m)\.)?4tube\.com/'
             r'(?:videos|embed)/(?P<id>\d+)'
             r'(?:/(?P<display_id>[^/?#&]+))?'),
            ('Fux',
             r'https?://(?:(?P<kind>www|m)\.)?fux\.com/'
             r'(?:video|embed)/(?P<id>\d+)'
             r'(?:/(?P<display_id>[^/?#&]+))?'),
            ('PornTube',
             r'https?://(?:(?P<kind>www|m)\.)?porntube\.com/'
             r'(?:videos/(?P<display_id>[^/]+)_|embed/)(?P<id>\d+)'),
            ('PornerBros',
             r'https?://(?:(?P<kind>www|m)\.)?pornerbros\.com/'
             r'(?:videos/(?P<display_id>[^/]+)_|embed/)(?P<id>\d+)'),
        ]

        def dispatch(url, order=patterns):
            for key, pat in order:
                m = re.match(pat, url)
                if m:
                    return key, m.groupdict()
            return None, {}

        cases = [
            ('http://www.4tube.com/videos/209733/hot-babe',
             'FourTube', '209733'),
            ('http://www.4tube.com/embed/209733', 'FourTube', '209733'),
            ('http://m.4tube.com/videos/209733/slug',
             'FourTube', '209733'),
            ('https://4tube.com/videos/209733/slug',
             'FourTube', '209733'),
            ('https://www.4tube.com/videos/209733abc',
             'FourTube', '209733'),
            ('https://www.4tube.com/videos/209733/slug/extra?x=1',
             'FourTube', '209733'),
            ('https://www.4tube.com/video/209733/slug', None, None),
            ('https://www.fux.com/video/195359/slug', 'Fux', '195359'),
            ('https://www.fux.com/embed/195359', 'Fux', '195359'),
            ('https://m.fux.com/video/195359/slug', 'Fux', '195359'),
            ('https://www.fux.com/videos/195359/slug', None, None),
            ('https://www.porntube.com/videos/teen-couple_7089759',
             'PornTube', '7089759'),
            ('https://www.porntube.com/embed/7089759',
             'PornTube', '7089759'),
            ('https://m.porntube.com/videos/teen-couple_7089759',
             'PornTube', '7089759'),
            ('https://www.porntube.com/videos/a_1_222',
             'PornTube', '222'),
            ('https://www.porntube.com/videos/7089759', None, None),
            ('https://www.porntube.com/videos/slug_', None, None),
            ('https://www.pornerbros.com/videos/skinny_181369',
             'PornerBros', '181369'),
            ('https://www.pornerbros.com/embed/181369',
             'PornerBros', '181369'),
            ('https://m.pornerbros.com/videos/skinny_181369',
             'PornerBros', '181369'),
            ('https://www.4tube.com.evil.example/videos/1/slug',
             None, None),
            ('https://x.4tube.com/videos/1/slug', None, None),
            ('https://WWW.4TUBE.COM/videos/1/slug', None, None),
            ('https://example.com/videos/1/slug', None, None),
        ]
        for url, key, vid in cases:
            got_key, groups = dispatch(url)
            assert got_key == key, (url, got_key)
            if vid is not None:
                assert groups['id'] == vid, (url, groups)
            rev_key, _ = dispatch(url, list(reversed(patterns)))
            assert rev_key == key, (url, rev_key)
            print(f'dispatch {url} -> {key} id={vid}')
        print('order check: reversed registration dispatches '
              'identically; order not load-bearing (host-disjoint)')

        _, groups = dispatch('https://www.porntube.com/videos/a_1_222')
        assert groups == {'kind': 'www', 'display_id': 'a_1',
                          'id': '222'}, groups
        _, groups = dispatch('https://www.4tube.com/embed/209733')
        assert groups == {'kind': 'www', 'id': '209733',
                          'display_id': None}, groups
        print('groups ok (greedy display_id, embed has none)')

        # ---- canned fetcher: pages + token responses + request log ----
        def sparse_page(title, media_id, quality):
            return (f'<html><meta itemprop="name" content="{title}">'
                    f'<button data-id="{media_id}" '
                    f'data-quality="{quality}"></button></html>')

        pages = {}
        token_responses = {}
        log = []

        def fetch_page(url, video_id):
            log.append((url, video_id, None, None))
            if url not in pages:
                raise OracleError(f'no fixture page {url}')
            return pages[url]

        def extract_formats(url, video_id, media_id, sources, tkn_host):
            # _extract_formats: POST data=b'' with Origin/Referer,
            # even when sources is empty.
            token_url = (f'https://{tkn_host}/{media_id}/desktop/'
                         + '+'.join(sources))
            parsed = urllib.parse.urlparse(url)
            headers = {
                'Origin': f'{parsed.scheme}://{parsed.hostname}',
                'Referer': url,
            }
            log.append((token_url, video_id, b'', headers))
            tokens = token_responses.get(token_url)
            if tokens is None:
                raise OracleError(f'no fixture tokens {token_url}')
            formats = []
            for res in sources:
                try:
                    token = tokens[res]['token']
                except (KeyError, TypeError) as e:
                    raise OracleError(str(e))
                try:
                    quality = int(res)
                except ValueError as e:
                    raise OracleError(str(e))
                fmt = {'format_id': res + 'p', 'resolution': res + 'p',
                       'quality': quality}
                if token is not None:
                    fmt = {'url': token, **fmt}
                formats.append(fmt)
            return formats

        # ---- FourTubeBaseIE._real_extract ----
        def meta(name, webpage):
            m = re.search(
                r'<meta[^>]+itemprop="' + name +
                r'"[^>]+content="([^"]*)"', webpage)
            return _clean_html(m.group(1)) if m else None

        def parse_iso8601(s):
            if s is None:
                return None
            try:
                dt = datetime.datetime.strptime(
                    s, '%Y-%m-%dT%H:%M:%SZ')
            except ValueError:
                return None
            return int(dt.replace(
                tzinfo=datetime.timezone.utc).timestamp())

        def parse_duration(s):
            if s is None:
                return None
            parts = s.split(':')
            try:
                nums = [int(p) for p in parts]
            except ValueError:
                return None
            total = 0
            for n in nums:
                total = total * 60 + n
            return total

        def base_extract(url, url_template, tkn_host):
            _, groups = dispatch(url)
            kind, video_id, display_id = (groups['kind'], groups['id'],
                                          groups['display_id'])
            fetch_url = url
            if kind == 'm' or not display_id:
                fetch_url = url_template % video_id
            webpage = fetch_page(fetch_url, video_id)

            title = meta('name', webpage)
            timestamp = parse_iso8601(meta('uploadDate', webpage))
            thumbnail = meta('thumbnailUrl', webpage)
            m = re.search(
                r'<a class="item-to-subscribe" href="[^"]+/'
                r'(?:channel|user)s?/([^/"]+)" title="Go to [^"]+ page">',
                webpage)
            uploader_id = _clean_html(m.group(1)) if m else None
            m = re.search(
                r'<a class="item-to-subscribe" href="[^"]+/'
                r'(?:channel|user)s?/[^/"]+" title="Go to ([^"]+) page">',
                webpage)
            uploader = _clean_html(m.group(1)) if m else None

            m = re.search(
                r'(?s)><i class="icon icon-tag"></i>\s*'
                r'Categories / Tags\s*.*?<ul class="[^"]*?list[^"]*?">'
                r'(.*?)</ul>', webpage)
            categories = None
            if m and m.group(1):
                categories = [
                    c.strip() for c in re.findall(
                        r'(?s)<li><a.*?>(.*?)</a>', m.group(1))]

            def count(kind_name):
                m = re.search(
                    r'<meta[^>]+itemprop="interactionCount"[^>]+'
                    r'content="' + kind_name + r':([0-9,]+)">', webpage)
                if not m:
                    return None
                return _int_or_none(re.sub(r'[,+.]', '', m.group(1)))

            duration = parse_duration(meta('duration', webpage))

            m = re.search(
                r'<button[^>]+data-id=(["\'])(?P<id>\d+)\1'
                r'[^>]+data-quality=', webpage)
            media_id = m.group('id') if m else None
            sources = [
                quality for _, quality in re.findall(
                    r'<button[^>]+data-quality=(["\'])(.+?)\1', webpage)]
            if not (media_id and sources):
                m = re.search(
                    r'<script[^>]id=(["\'])playerembed\1[^>]+'
                    r'src=(["\'])(?P<url>.+?)\2', webpage)
                if not m:
                    raise OracleError('player JS')
                player_js = fetch_page(m.group('url'), video_id)
                m = re.search(
                    r'\$\.ajax\(url,\ opts\);\s*\}\s*\}\)'
                    r'\(([0-9,\[\] ]+)\)', player_js)
                if not m:
                    raise OracleError('initialization parameters')
                params = json.loads(f'[{m.group(1)}]')
                if len(params) < 3 or not isinstance(params[2], list):
                    raise OracleError('initialization parameters')
                media_id = _scalar_str(params[0])
                sources = [_scalar_str(p) for p in params[2]]

            formats = extract_formats(fetch_url, video_id, media_id,
                                      sources, tkn_host)
            return _drop_none({
                'id': video_id, 'title': title, 'formats': formats,
                'categories': categories, 'thumbnail': thumbnail,
                'uploader': uploader, 'uploader_id': uploader_id,
                'timestamp': timestamp, 'like_count': count('UserLikes'),
                'view_count': count('UserPlays'), 'duration': duration,
                'age_limit': 18,
            })

        FT_TEMPLATE = 'https://www.4tube.com/videos/%s/video'
        FUX_TEMPLATE = 'https://www.fux.com/video/%s/video'
        PB_TEMPLATE = 'https://www.pornerbros.com/videos/video_%s'

        # FourTube full page.
        pages['http://www.4tube.com/videos/209733/hot-babe'] = (
            '<html>'
            '<meta itemprop="name" content="Hot &amp; Babe">'
            '<meta itemprop="uploadDate" '
            'content="2020-01-02T03:04:05Z">'
            '<meta itemprop="thumbnailUrl" '
            'content="https://img.example.com/ft.jpg">'
            '<meta itemprop="duration" content="00:09:43">'
            '<meta itemprop="interactionCount" '
            'content="UserPlays:1,234,567">'
            '<meta itemprop="interactionCount" '
            'content="UserLikes:8,901">'
            '<a class="item-to-subscribe" '
            'href="https://www.4tube.com/channels/wcp-club" '
            'title="Go to WCP Club page">WCP Club</a>'
            '<div><i class="icon icon-tag"></i> Categories / Tags '
            '<ul class="foo list bar">'
            '<li><a href="/c/a"> Alpha </a></li>'
            '<li><a href="/c/b"><b>Beta</b> &amp; Co</a></li>'
            '</ul></div>'
            '<button data-id="777001" data-quality="360"></button>'
            '<button data-quality="720" data-id="777001"></button>'
            "<button data-id='777001' data-quality='240'></button>"
            '<button data-id="777001" data-quality="720"></button>'
            '</html>')
        token_responses[
            'https://token.4tube.com/777001/desktop/360+720+240+720'] = {
            '360': {'token': 'https://cdn.example.com/ft-360.mp4'},
            '720': {'token': 'https://cdn.example.com/ft-720.mp4'},
            '240': {'token': 'https://cdn.example.com/ft-240.mp4'},
        }
        log.clear()
        out = base_extract('http://www.4tube.com/videos/209733/hot-babe',
                           FT_TEMPLATE, 'token.4tube.com')
        assert out == {
            'id': '209733', 'title': 'Hot & Babe',
            'formats': [
                {'url': 'https://cdn.example.com/ft-360.mp4',
                 'format_id': '360p', 'resolution': '360p',
                 'quality': 360},
                {'url': 'https://cdn.example.com/ft-720.mp4',
                 'format_id': '720p', 'resolution': '720p',
                 'quality': 720},
                {'url': 'https://cdn.example.com/ft-240.mp4',
                 'format_id': '240p', 'resolution': '240p',
                 'quality': 240},
                {'url': 'https://cdn.example.com/ft-720.mp4',
                 'format_id': '720p', 'resolution': '720p',
                 'quality': 720},
            ],
            'categories': ['Alpha', '<b>Beta</b> &amp; Co'],
            'thumbnail': 'https://img.example.com/ft.jpg',
            'uploader': 'WCP Club', 'uploader_id': 'wcp-club',
            'timestamp': 1577934245, 'like_count': 8901,
            'view_count': 1234567, 'duration': 583, 'age_limit': 18,
        }, out
        assert log[0] == (
            'http://www.4tube.com/videos/209733/hot-babe', '209733',
            None, None), log
        assert log[1][2] == b'' and log[1][3] == {
            'Origin': 'http://www.4tube.com',
            'Referer': 'http://www.4tube.com/videos/209733/hot-babe',
        }, log
        print('fourtube full ok (order/duplicates kept, strip-only '
              'categories)')

        # Canonicalization: embed / m. / bare domain.
        pages['https://www.4tube.com/videos/209734/video'] = \
            sparse_page('Embed Title', '777002', '480')
        token_responses['https://token.4tube.com/777002/desktop/480'] = {
            '480': {'token': 'https://cdn.example.com/ft-embed-480.mp4'}}
        pages['https://www.4tube.com/videos/209735/video'] = \
            sparse_page('Mobile Title', '777003', '480')
        token_responses['https://token.4tube.com/777003/desktop/480'] = {
            '480': {'token': 'https://cdn.example.com/ft-m-480.mp4'}}
        pages['https://4tube.com/videos/209736/bare-slug'] = \
            sparse_page('Bare Title', '777004', '480')
        token_responses['https://token.4tube.com/777004/desktop/480'] = {
            '480': {'token': 'https://cdn.example.com/ft-bare-480.mp4'}}
        for url, title, fetched, origin in (
                ('http://www.4tube.com/embed/209734', 'Embed Title',
                 'https://www.4tube.com/videos/209734/video',
                 'https://www.4tube.com'),
                ('https://m.4tube.com/videos/209735/mobile-slug',
                 'Mobile Title',
                 'https://www.4tube.com/videos/209735/video',
                 'https://www.4tube.com'),
                ('https://4tube.com/videos/209736/bare-slug',
                 'Bare Title',
                 'https://4tube.com/videos/209736/bare-slug',
                 'https://4tube.com')):
            log.clear()
            out = base_extract(url, FT_TEMPLATE, 'token.4tube.com')
            assert out['title'] == title, out
            assert set(out) == {'id', 'title', 'formats', 'age_limit'}, out
            assert log[0][0] == fetched, log
            assert log[1][3] == {'Origin': origin, 'Referer': fetched}, log
        print('fourtube canonicalization ok (embed/m. template, bare '
              'kept, sparse keys dropped)')

        # Fux sparse + embed; PornerBros empty categories + m.
        pages['https://www.fux.com/video/195359/awesome'] = (
            '<html><button data-id="888001" '
            'data-quality="0720"></button></html>')
        token_responses['https://token.fux.com/888001/desktop/0720'] = {
            '0720': {'token': 'https://cdn.example.com/fux-720.mp4'}}
        out = base_extract('https://www.fux.com/video/195359/awesome',
                           FUX_TEMPLATE, 'token.fux.com')
        assert out == {
            'id': '195359',
            'formats': [{'url': 'https://cdn.example.com/fux-720.mp4',
                         'format_id': '0720p', 'resolution': '0720p',
                         'quality': 720}],
            'age_limit': 18,
        }, out
        pages['https://www.fux.com/video/195360/video'] = \
            sparse_page('Fux Embed', '888002', '360')
        token_responses['https://token.fux.com/888002/desktop/360'] = {
            '360': {'token': 'https://cdn.example.com/fux-embed-360.mp4'}}
        log.clear()
        out = base_extract('https://www.fux.com/embed/195360',
                           FUX_TEMPLATE, 'token.fux.com')
        assert out['title'] == 'Fux Embed', out
        assert log[0][0] == 'https://www.fux.com/video/195360/video', log
        print('fux ok (0720 spelling kept, singular template)')

        pages['https://www.pornerbros.com/videos/skinny_181369'] = (
            '<html><meta itemprop="name" content="PB Title">'
            '<a class="item-to-subscribe" '
            'href="https://www.pornerbros.com/users/pornerbros-hd" '
            'title="Go to PornerBros HD page">x</a>'
            '<div><i class="icon icon-tag"></i> Categories / Tags '
            '<ul class="list"> </ul></div>'
            '<button data-id="999001" data-quality="540"></button>'
            '</html>')
        token_responses[
            'https://token.pornerbros.com/999001/desktop/540'] = {
            '540': {'token': 'https://cdn.example.com/pb-540.mp4'}}
        out = base_extract(
            'https://www.pornerbros.com/videos/skinny_181369',
            PB_TEMPLATE, 'token.pornerbros.com')
        assert out['uploader'] == 'PornerBros HD', out
        assert out['uploader_id'] == 'pornerbros-hd', out
        assert out['categories'] == [], out
        pages['https://www.pornerbros.com/videos/video_181370'] = \
            sparse_page('PB Mobile', '999002', '540')
        token_responses[
            'https://token.pornerbros.com/999002/desktop/540'] = {
            '540': {'token': 'https://cdn.example.com/pb-m-540.mp4'}}
        log.clear()
        out = base_extract('https://m.pornerbros.com/videos/skinny_181370',
                           PB_TEMPLATE, 'token.pornerbros.com')
        assert out['title'] == 'PB Mobile', out
        assert log[0][0] == \
            'https://www.pornerbros.com/videos/video_181370', log
        print('pornerbros ok (empty categories kept, m. canonical)')

        # Player-JS fallback and token errors.
        pages['https://www.4tube.com/videos/300001/fallback'] = (
            '<html><meta itemprop="name" content="Fallback Title">'
            '<button data-quality="999"></button>'
            '<script id="playerembed" '
            'src="https://www.4tube.com/player/300001.js"></script>'
            '</html>')
        pages['https://www.4tube.com/player/300001.js'] = \
            '$.ajax(url, opts); } })(98765, 1, [240, 480])'
        token_responses[
            'https://token.4tube.com/98765/desktop/240+480'] = {
            '240': {'token': 'https://cdn.example.com/js-240.mp4'},
            '480': {'token': 'https://cdn.example.com/js-480.mp4'},
        }
        log.clear()
        out = base_extract('https://www.4tube.com/videos/300001/fallback',
                           FT_TEMPLATE, 'token.4tube.com')
        assert [f['format_id'] for f in out['formats']] == \
            ['240p', '480p'], out
        assert all('999' not in entry[0] for entry in log), log
        pages['https://www.4tube.com/videos/300002/empty'] = (
            '<html><script id="playerembed" '
            'src="https://www.4tube.com/player/300002.js"></script>'
            '</html>')
        pages['https://www.4tube.com/player/300002.js'] = \
            '$.ajax(url, opts); } })(98766, 0, [])'
        token_responses['https://token.4tube.com/98766/desktop/'] = {}
        log.clear()
        out = base_extract('https://www.4tube.com/videos/300002/empty',
                           FT_TEMPLATE, 'token.4tube.com')
        assert out['formats'] == [], out
        assert log[-1][0] == 'https://token.4tube.com/98766/desktop/', log
        print('player-js fallback ok (button sources discarded, empty '
              'sources still POST)')

        pages['https://www.4tube.com/videos/300003/noplayer'] = \
            '<html>no buttons, no player</html>'
        pages['https://www.4tube.com/videos/300004/badjs'] = (
            '<html><script id="playerembed" '
            'src="https://www.4tube.com/player/300004.js"></script>'
            '</html>')
        pages['https://www.4tube.com/player/300004.js'] = \
            'var nothing = 1;'
        pages['https://www.4tube.com/videos/300005/shortparams'] = (
            '<html><script id="playerembed" '
            'src="https://www.4tube.com/player/300005.js"></script>'
            '</html>')
        pages['https://www.4tube.com/player/300005.js'] = \
            '$.ajax(url, opts); } })(123, 0)'
        pages['https://www.4tube.com/videos/400001/missingtoken'] = \
            sparse_page('Missing', '111001', '360')
        token_responses['https://token.4tube.com/111001/desktop/360'] = {}
        pages['https://www.4tube.com/videos/400002/hdquality'] = \
            sparse_page('HD', '111002', 'hd')
        token_responses['https://token.4tube.com/111002/desktop/hd'] = {
            'hd': {'token': 'https://cdn.example.com/hd.mp4'}}
        pages['https://www.4tube.com/videos/400003/notokenkey'] = \
            sparse_page('NoKey', '111003', '360')
        token_responses['https://token.4tube.com/111003/desktop/360'] = {
            '360': {}}
        for url in ('https://www.4tube.com/videos/300003/noplayer',
                    'https://www.4tube.com/videos/300004/badjs',
                    'https://www.4tube.com/videos/300005/shortparams',
                    'https://www.4tube.com/videos/400001/missingtoken',
                    'https://www.4tube.com/videos/400002/hdquality',
                    'https://www.4tube.com/videos/400003/notokenkey'):
            log.clear()
            try:
                base_extract(url, FT_TEMPLATE, 'token.4tube.com')
            except OracleError:
                pass
            else:
                raise AssertionError(url)
            if '30000' in url:
                assert all('token.' not in entry[0] for entry in log), log
        print('fallback/token errors ok')

        # ---- PornTubeIE._real_extract ----
        def initial_state_page(video, quote='"', spaced=False):
            raw = json.dumps({'page': {'video': video}},
                             separators=(',', ':'))
            value = base64.b64encode(
                urllib.parse.quote(raw, safe='').encode()).decode()
            if spaced:
                value = ' '.join(
                    value[i:i + 16] for i in range(0, len(value), 16))
            return (f'<html><script>var INITIALSTATE = '
                    f'{quote}{value}{quote};</script></html>')

        def unified_timestamp(s):
            if not isinstance(s, str):
                return None
            for fmt in ('%Y-%m-%dT%H:%M:%SZ', '%Y-%m-%d %H:%M:%S'):
                try:
                    dt = datetime.datetime.strptime(s, fmt)
                except ValueError:
                    continue
                return int(dt.replace(
                    tzinfo=datetime.timezone.utc).timestamp())
            return None

        def try_str(video, container, key):
            c = video.get(container)
            v = c.get(key) if isinstance(c, dict) else None
            return v if isinstance(v, str) else None

        def try_int_id(video, container):
            c = video.get(container)
            v = c.get('id') if isinstance(c, dict) else None
            if isinstance(v, bool):
                return str(v)
            if isinstance(v, int):
                return str(v)
            if isinstance(v, float) and v == int(v):
                return str(int(v))  # C++ conflation; upstream drops
            return None

        def porntube_extract(url):
            _, groups = dispatch(url)
            video_id, display_id = groups['id'], groups['display_id']
            webpage = fetch_page(url, display_id)
            # Upstream pattern verbatim (lookahead); the C++ port uses
            # the equivalent alternation (see .cpp header).
            m = re.search(
                r'INITIALSTATE\s*=\s*(["\'])'
                r'(?P<value>(?:(?!\1).)+)\1', webpage)
            if not m:
                raise OracleError('data')
            try:
                decoded = urllib.parse.unquote(
                    base64.b64decode(m.group('value')).decode('utf-8'))
                video = json.loads(decoded)['page']['video']
            except Exception as e:
                raise OracleError(str(e))
            if not isinstance(video, dict):
                raise OracleError('data')
            for key in ('title', 'mediaId', 'encodings'):
                if key not in video:
                    raise OracleError(key)
            if not isinstance(video['encodings'], list):
                raise OracleError('encodings')
            sources = []
            for e in video['encodings']:
                if not isinstance(e, dict):
                    raise OracleError('encodings')
                if e.get('height'):
                    sources.append(_scalar_str(e['height']))
            formats = extract_formats(
                url, video_id, _scalar_str(video['mediaId']), sources,
                'tkn.porntube.com')
            uploader = try_str(video, 'user', 'username')
            uploader_id = try_int_id(video, 'user')
            channel = try_str(video, 'channel', 'name')
            channel_id = try_int_id(video, 'channel')
            return _drop_none({
                'id': video_id, 'title': video['title'],
                'formats': formats,
                'thumbnail': _url_or_none(video.get('masterThumb')),
                'uploader': uploader or channel,
                'uploader_id': uploader_id or channel_id,
                'channel': channel, 'channel_id': channel_id,
                'timestamp': unified_timestamp(video.get('publishedAt')),
                'like_count': _int_or_none(video.get('likes')),
                'dislike_count': _int_or_none(video.get('dislikes')),
                'view_count': _int_or_none(video.get('playsQty')),
                'duration': _int_or_none(video.get('durationInSeconds')),
                'age_limit': 18,
            })

        pages['https://www.porntube.com/videos/teen-couple_7089759'] = \
            initial_state_page({
                'title': 'Teen & Couple', 'mediaId': 555001,
                'encodings': [{'height': 360}, {'height': 0},
                              {'height': None}, {'height': 720},
                              {'height': '480'}, {'width': 640},
                              {'height': ''}],
                'masterThumb': 'https://img.example.com/pt.jpg',
                'user': {'username': 'Alexy', 'id': 91488},
                'channel': {'name': 'Chan Name', 'id': 665},
                'likes': '1,234', 'dislikes': 12.9, 'playsQty': 98765,
                'durationInSeconds': '5052',
                'publishedAt': '2015-06-06T12:34:07Z',
            })
        token_responses[
            'https://tkn.porntube.com/555001/desktop/360+720+480'] = {
            '360': {'token': 'https://cdn.example.com/pt-360.mp4'},
            '720': {'token': 'https://cdn.example.com/pt-720.mp4'},
            '480': {'token': 'https://cdn.example.com/pt-480.mp4'},
        }
        log.clear()
        out = porntube_extract(
            'https://www.porntube.com/videos/teen-couple_7089759')
        assert out == {
            'id': '7089759', 'title': 'Teen & Couple',
            'formats': [
                {'url': 'https://cdn.example.com/pt-360.mp4',
                 'format_id': '360p', 'resolution': '360p',
                 'quality': 360},
                {'url': 'https://cdn.example.com/pt-720.mp4',
                 'format_id': '720p', 'resolution': '720p',
                 'quality': 720},
                {'url': 'https://cdn.example.com/pt-480.mp4',
                 'format_id': '480p', 'resolution': '480p',
                 'quality': 480},
            ],
            'thumbnail': 'https://img.example.com/pt.jpg',
            'uploader': 'Alexy', 'uploader_id': '91488',
            'channel': 'Chan Name', 'channel_id': '665',
            'timestamp': 1433594047, 'dislike_count': 12,
            'view_count': 98765, 'duration': 5052, 'age_limit': 18,
        }, out
        assert log[0][1] == 'teen-couple', log  # display_id video_id
        assert log[1][3]['Origin'] == 'https://www.porntube.com', log
        print('porntube full ok (falsy heights skipped, '
              "int_or_none('1,234') drops like_count)")

        pages['https://www.porntube.com/embed/7089760'] = \
            initial_state_page({
                'title': 'Embed Title', 'mediaId': '555002',
                'encodings': [{'height': 240}],
                'masterThumb': '/relative.jpg',
                'channel': {'name': 'Only Channel', 'id': 777},
                'likes': None, 'publishedAt': 'not a date',
            }, quote="'", spaced=True)
        token_responses['https://tkn.porntube.com/555002/desktop/240'] = {
            '240': {'token': 'https://cdn.example.com/pt-embed-240.mp4'}}
        log.clear()
        out = porntube_extract('https://www.porntube.com/embed/7089760')
        assert out['title'] == 'Embed Title', out
        assert out['uploader'] == 'Only Channel', out
        assert out['uploader_id'] == '777', out
        assert 'thumbnail' not in out and 'timestamp' not in out, out
        assert log[0] == ('https://www.porntube.com/embed/7089760',
                          None, None, None), log
        print('porntube embed ok (fetched as given, single-quoted '
              'spaced base64, channel fallback)')

        pages['https://m.porntube.com/videos/fallback_7089761'] = \
            initial_state_page({
                'title': 'Fallback Uploader', 'mediaId': 555003,
                'encodings': [{'height': 360}],
                'masterThumb': 'https://img.example.com/pt3.jpg',
                'user': {'username': '', 'id': 91488.5},
                'channel': {'name': 'Chan Three', 'id': 888},
                'likes': True, 'dislikes': '7', 'playsQty': 100.7,
                'durationInSeconds': 61,
                'publishedAt': '2020-01-02 03:04:05',
            })
        token_responses['https://tkn.porntube.com/555003/desktop/360'] = {
            '360': {'token': 'https://cdn.example.com/pt-m-360.mp4'}}
        log.clear()
        out = porntube_extract(
            'https://m.porntube.com/videos/fallback_7089761')
        assert out['uploader'] == 'Chan Three', out
        assert out['uploader_id'] == '888', out
        assert out['like_count'] == 1, out
        assert out['dislike_count'] == 7, out
        assert out['view_count'] == 100, out
        assert out['duration'] == 61, out
        assert out['timestamp'] == 1577934245, out
        assert log[1][3]['Origin'] == 'https://m.porntube.com', log
        print('porntube m. ok (fetched as given, empty/non-integral '
              'user falls back to channel)')

        pages['https://www.porntube.com/videos/badstate_1'] = \
            '<html>no state</html>'
        pages['https://www.porntube.com/videos/badb64_2'] = (
            '<html><script>var INITIALSTATE = "YWI";</script></html>')
        pages['https://www.porntube.com/videos/pageempty_3'] = (
            '<html><script>var INITIALSTATE = '
            '"JTdCJTIycGFnZSUyMiUzQSU3QiU3RCU3RA==";</script></html>')
        pages['https://www.porntube.com/videos/notitle_4'] = \
            initial_state_page(
                {'mediaId': 1, 'encodings': [{'height': 360}]})
        pages['https://www.porntube.com/videos/noenc_5'] = \
            initial_state_page({'title': 'No Enc', 'mediaId': 2})
        pages['https://www.porntube.com/videos/badheight_6'] = \
            initial_state_page({
                'title': 'Bad Height', 'mediaId': 3,
                'encodings': [{'height': [360]}]})
        pages['https://www.porntube.com/videos/badenc_7'] = \
            initial_state_page({
                'title': 'Bad Enc', 'mediaId': 4, 'encodings': 'nope'})
        for url in ('https://www.porntube.com/videos/badstate_1',
                    'https://www.porntube.com/videos/badb64_2',
                    'https://www.porntube.com/videos/pageempty_3',
                    'https://www.porntube.com/videos/notitle_4',
                    'https://www.porntube.com/videos/noenc_5',
                    'https://www.porntube.com/videos/badheight_6',
                    'https://www.porntube.com/videos/badenc_7'):
            log.clear()
            try:
                porntube_extract(url)
            except OracleError:
                pass
            else:
                raise AssertionError(url)
            assert all('tkn.' not in entry[0] for entry in log), log
        print('porntube errors ok')
        print('oracle fourtube_part: all assertions passed')


    if __name__ == '__main__':
        _part_fourtube()
        print('oracle_batch1_fourtube: all checks passed')


def _part_linkedin():
    """Oracle for batch1 linkedin.py portion of ytdlp.cpp.

    Plain-Python replication of key transformations in
    batch1_draft_linkedin.cpp / upstream linkedin.py (LinkedIn,
    LinkedInLearning, LinkedInLearningCourse, LinkedInEvents +
    LinkedInLearningBaseIE), using the same canned fixtures as
    batch1_draft_linkedin_test.cpp. No upstream import, no network.
    Usage: python3 batch1_draft_linkedin_oracle.py
    Prints the expected values the C++ tests assert, and self-checks
    the registration-order claim (suitable() is not virtual in C++;
    LinkedInLearningCourseIE.suitable() excludes Learning URLs
    upstream, so Learning must dispatch before Course -- upstream
    _extractors.py alphabetical order would break in C++).
    """


    def _part_linkedin():
        import html
        import json
        import re

        # ---- dispatch: order is load-bearing (Learning before Course)
        patterns = [
            ("LinkedIn",
             r"https?://(?:www\.)?linkedin\.com/(?:posts/[^/?#]+-"
             r"(?P<id>\d+)-\w{4}/?(?:[?#]|$)|feed/update/"
             r"urn:li:activity:(?P<id2>\d+))"),
            ("LinkedInLearning",
             r"https?://(?:www\.)?linkedin\.com/learning/"
             r"(?P<course_slug>[^/]+)/(?P<id>[^/?#]+)"),
            ("LinkedInLearningCourse",
             r"https?://(?:www\.)?linkedin\.com/learning/(?P<id>[^/?#]+)"),
            ("LinkedInEvents",
             r"https?://(?:www\.)?linkedin\.com/events/(?P<id>[\w-]+)"),
        ]

        def dispatch(url, order=patterns):
            for key, pat in order:
                m = re.match(pat, url)
                if m:
                    return key, m
            return None, None

        cases = [
            ("https://www.linkedin.com/posts/someone_title-ugcPost-"
             "6850898786781339649-mM20", "LinkedIn", "6850898786781339649"),
            ("https://www.linkedin.com/feed/update/urn:li:activity:"
             "7016901149999955968/?utm_source=share",
             "LinkedIn", "7016901149999955968"),  # id2 branch in C++
            ("https://www.linkedin.com/learning/"
             "programming-foundations-fundamentals/welcome?autoplay=true",
             "LinkedInLearning", "welcome"),
            ("https://www.linkedin.com/learning/"
             "programming-foundations-fundamentals",
             "LinkedInLearningCourse",
             "programming-foundations-fundamentals"),
            ("https://www.linkedin.com/events/7084656651378536448/comments/",
             "LinkedInEvents", "7084656651378536448"),
            ("https://www.linkedin.com/events/27-02energy-freedom"
             "7295762520814874625/comments/", "LinkedInEvents",
             "27-02energy-freedom7295762520814874625"),
        ]
        for url, key, vid in cases:
            got_key, m = dispatch(url)
            assert got_key == key, (url, got_key)
            got_id = m.groupdict().get("id") or m.groupdict().get("id2")
            assert got_id == vid, (url, m.groupdict())
            print(f"dispatch {url} -> {key} id={vid}")
        for url in ("https://www.linkedin.com/in/x/",
                    "https://example.com/learning/a/b"):
            assert dispatch(url) == (None, None), url
        # Course pattern alone matches a video URL; alphabetical
        # upstream order (Events, LinkedIn, Course, Learning) would
        # misdispatch it in C++ without the suitable() exclusion.
        video_url = ("https://www.linkedin.com/learning/"
                     "programming-foundations-fundamentals/welcome")
        course_pat = dict(patterns)["LinkedInLearningCourse"]
        assert re.match(course_pat, video_url).group("id") == \
            "programming-foundations-fundamentals"
        alphabetical = [patterns[3], patterns[0], patterns[2], patterns[1]]
        assert dispatch(video_url, alphabetical)[0] == \
            "LinkedInLearningCourse"
        assert dispatch(video_url)[0] == "LinkedInLearning"
        print("order load-bearing: Learning before Course required; "
              "alphabetical order misdispatches video URLs")

        # ---- LinkedIn post fixture
        sources = json.loads(html.unescape(
            "[{&quot;src&quot;:&quot;https://cdn.example.com/li-360.mp4"
            "&quot;,&quot;type&quot;:&quot;video/mp4&quot;,&quot;"
            "data-bitrate&quot;:400000},{&quot;src&quot;:&quot;https://"
            "cdn.example.com/li-720.mp4&quot;,&quot;type&quot;:&quot;"
            "video/mp4&quot;,&quot;data-bitrate&quot;:1500000}]"))
        formats = [{
            "url": s["src"],
            "ext": "mp4",  # mimetype2ext('video/mp4')
            "tbr": s["data-bitrate"] / 1000,  # float_or_none(scale=1000)
        } for s in sources]
        assert [f["tbr"] for f in formats] == [400.0, 1500.0]
        assert int(re.search(r'\bdata-num-reactions="(\d+)"',
                             '<span data-num-reactions="123">').group(1)) == 123
        ld = [{"@type": "WebPage", "author": {"name": "Wrong"}},
              {"@type": "SocialMediaPosting",
               "author": {"name": "Mishal K."}}]
        uploader = next(e["author"]["name"] for e in ld
                        if e["@type"] == "SocialMediaPosting")
        assert uploader == "Mishal K."
        print(f"post formats={formats} like_count=123 uploader={uploader!r}")

        # ---- LinkedInLearning welcome fixture (3 API calls)
        calls = []
        for height in (360, 540, 720):
            calls.append({
                "courseSlug": "programming-foundations-fundamentals",
                "fields": "selectedVideo", "q": "slugs",
                "videoSlug": "welcome", "resolution": f"_{height}"})
        assert [c["resolution"] for c in calls] == ["_360", "_540", "_720"]
        progressive = [(640, 360, "https://cdn.example.com/w-360.mp4"),
                       (1280, 720, "https://cdn.example.com/w-720.mp4")]
        # 540 response has url={} -> no progressive-540p format.
        learn_formats = [{
            "format_id": f"progressive-{h}p", "url": u, "ext": "mp4",
            "height": h, "width": w, "source_preference": 1,
        } for w, h, u in progressive]
        learn_formats.append({
            "abr": 64, "ext": "m4a", "format_id": "audio",
            "url": "https://cdn.example.com/w.m4a", "vcodec": "none"})
        # + 2 HLS variants from the master playlist fixture.
        assert len(learn_formats) + 2 == 5
        urn = "urn:li:lyndaCourse:123,90426"
        assert re.search(r"urn:li:lyndaCourse:\d+,(\d+)", urn).group(1) \
            == "90426"
        assert 1430396150820 / 1000 == 1430396150.82  # publishedOn scale

        def timecode(seconds):
            ms = round(seconds * 1000)
            h, ms = divmod(ms, 3600000)
            m, ms = divmod(ms, 60000)
            s, ms = divmod(ms, 1000)
            return f"{h:02d}:{m:02d}:{s:02d},{ms:03d}"

        lines = [{"transcriptStartAt": 0, "caption": "Hello"},
                 {"transcriptStartAt": 2500, "caption": "world"},
                 {"transcriptStartAt": 5000, "caption": "again"}]
        srt = ""
        for i, line in enumerate(lines):
            start = line["transcriptStartAt"] / 1000
            end = (lines[i + 1]["transcriptStartAt"] / 1000
                   if i + 1 < len(lines) else 95)  # duration fallback
            srt += (f"{i + 1}\n{timecode(start)} --> {timecode(end)}\n"
                    f"{line['caption']}\n\n")
        assert srt == ("1\n00:00:00,000 --> 00:00:02,500\nHello\n\n"
                       "2\n00:00:02,500 --> 00:00:05,000\nworld\n\n"
                       "3\n00:00:05,000 --> 00:01:35,000\nagain\n\n"), srt
        # No-urn fallback id.
        assert f"{'some-course'}/{'bare'}" == "some-course/bare"
        print(f"learning formats={[f['format_id'] for f in learn_formats]}"
              f" +2 hls, id=90426, srt ok")

        # ---- LinkedInLearningCourse fixture
        course = {
            "title": "Programming Foundations",
            "description": "Course desc",
            "chapters": [
                {"urn": "urn:li:lyndaCourse:123,1001", "title": "Intro",
                 "videos": [
                     {"urn": "urn:li:lyndaCourse:123,90426",
                      "slug": "welcome", "title": "Welcome"},
                     {"slug": "setup"}]},
                {"title": "Next",
                 "videos": [{"slug": ""}, {"title": "No slug"},
                            {"urn": "urn:li:lyndaCourse:123,90427",
                             "slug": "deep-dive", "title": "Deep Dive"}]},
            ],
        }
        slug = "programming-foundations-fundamentals"

        def urn_id(data):
            m = re.search(r"urn:li:lyndaCourse:\d+,(\d+)",
                          data.get("urn") or "")
            return m.group(1) if m else None

        entries = []
        for num, chapter in enumerate(course["chapters"], 1):
            for video in chapter["videos"]:
                if not video.get("slug"):
                    continue
                entries.append({
                    "_type": "url_transparent",
                    "id": urn_id(video) or f"{slug}/{video['slug']}",
                    "title": video.get("title"),
                    "url": f"https://www.linkedin.com/learning/{slug}/"
                           f"{video['slug']}",
                    "chapter": chapter.get("title"),
                    "chapter_number": num,
                    "chapter_id": urn_id(chapter),
                    "ie_key": "LinkedInLearning",
                })
        assert [e["id"] for e in entries] == [
            "90426", f"{slug}/setup", "90427"]
        assert entries[0]["chapter_id"] == "1001"
        assert entries[1]["title"] is None  # dropped in C++
        assert entries[2]["chapter_number"] == 2
        assert entries[2]["chapter_id"] is None  # dropped in C++
        print(f"course entries={entries}")

        # ---- LinkedInEvents past fixture
        included = [
            {"$type": "com.linkedin.voyager.dash.events.ProfessionalEvent",
             "name": "Event Title", "description": {"text": "Event desc"},
             "lifecycleState": "PAST", "createdAt": 1689113772000,
             "timeRange": {"start": 1689174012000}},
            {"$type": "com.linkedin.videocontent.VideoPlayMetadata",
             "duration": 1765000, "liveStreamCreatedAt": 1689174012000,
             "progressiveStreams": [
                 {"width": 1280, "height": 720, "bitRate": 1500000,
                  "size": 12345678, "mediaType": "video/mp4",
                  "streamingLocations": [
                      {"url": "https://cdn.example.com/ev-720.mp4"},
                      {"url": "https://cdn.example.com/ev-720b.mp4"}]},
                 {"width": 640, "height": 360,
                  "streamingLocations": [
                      {"url": "https://cdn.example.com/ev-360.mp4"}]}],
             "adaptiveStreams": [
                 {"protocol": "DASH",
                  "masterPlaylists": [
                      {"url": "https://cdn.example.com/ev/manifest.mpd"}]},
                 {"protocol": "HLS",
                  "masterPlaylists": [
                      {"url": "https://cdn.example.com/ev/master.m3u8"}]}]},
        ]
        meta = next(e for e in included if e["$type"].endswith(
            "ProfessionalEvent"))
        player = next(e for e in included if e["$type"].endswith(
            "VideoPlayMetadata"))
        live_status = {"PAST": "was_live", "ONGOING": "is_live",
                       "FUTURE": "is_upcoming"}[meta["lifecycleState"]]
        assert live_status == "was_live"
        ev_formats = []
        for stream in player["progressiveStreams"]:
            for loc in stream["streamingLocations"]:
                ev_formats.append({
                    "url": loc["url"],
                    "width": stream.get("width"),
                    "height": stream.get("height"),
                    "tbr": (stream["bitRate"] // 1000
                            if "bitRate" in stream else None),
                    "filesize": stream.get("size"),
                    "ext": "mp4" if stream.get("mediaType") else None,
                })
        hls_urls = [p["url"] for s in player["adaptiveStreams"]
                    if s["protocol"] == "HLS"
                    for p in s["masterPlaylists"]]
        assert hls_urls == ["https://cdn.example.com/ev/master.m3u8"]
        assert len(ev_formats) + 1 == 4  # +1 HLS variant
        assert ev_formats[0]["tbr"] == 1500
        assert ev_formats[2]["tbr"] is None  # dropped in C++
        assert meta["createdAt"] // 1000 == 1689113772
        assert player["duration"] // 1000 == 1765
        # release_timestamp: liveStreamCreatedAt overwrites timeRange.start
        release = meta["timeRange"]["start"] // 1000
        release = player["liveStreamCreatedAt"] // 1000
        assert release == 1689174012
        print(f"events formats={ev_formats} +1 hls live_status=was_live "
              f"timestamp=1689113772 duration=1765 release={release}")
        # Upcoming messages.
        assert (f"This live event is scheduled for {'tomorrow at 9'}"
                == "This live event is scheduled for tomorrow at 9")
        print("linkedin oracle ok")


    if __name__ == "__main__":
        _part_linkedin()


def _part_mxplayer():
    """Oracle for batch1 mxplayer.py portion of ytdlp.cpp.

    Plain-Python replication of key transformations in
    batch1_draft_mxplayer.cpp / upstream mxplayer.py (Mxplayer,
    MxplayerSeason, MxplayerShow, MxplayerRedirect +
    MxplayerBaseIE), using the same canned fixtures as
    batch1_draft_mxplayer_test.cpp. No upstream import, no network.
    Usage: python3 batch1_draft_mxplayer_oracle.py
    Prints the expected values the C++ tests assert, and self-checks
    the registration-order claim: upstream Mxplayer's (?!seasons/)
    lookahead cannot be expressed in PyRegex, so the C++ pattern
    drops it and MxplayerSeason MUST register before Mxplayer or
    season URLs dispatch to Mxplayer. Proven below by dispatching
    every case under (a) upstream patterns, (b) C++ patterns in
    registration order, and (c) C++ patterns Mxplayer-first.
    Manifest parsing itself (m3u8/mpd) is shared-library behaviour;
    the oracle uses canned format/subtitle lists mirroring the C++
    parsers' output for the test fixtures and replicates only the
    mxplayer-level logic around them (selection, tbr/4.2, dedup,
    subtitle merge, warnings).
    """


    def _part_mxplayer():
        import datetime
        import html
        import re
        import urllib.parse

        class OracleError(Exception):
            """ExtractorError in C++."""

        class GeoError(OracleError):
            def __init__(self, msg, countries):
                super().__init__(msg)
                self.countries = countries

        class Unsupported(OracleError):
            pass

        def _drop_none(d):
            return {k: v for k, v in d.items() if v is not None}

        def _clean_html(s):
            if not isinstance(s, str):
                return None
            s = re.sub(r'\s+', ' ', s)
            s = re.sub(r'<.*?>', '', s)
            return html.unescape(s).strip()

        def _url_or_none(url):
            if not url or not isinstance(url, str):
                return None
            url = url.strip()
            return url if re.match(
                r'(?:(?:https?|rtm(?:pt?[es]?|fp)|ftps?|wss?):)?//',
                url) else None

        def _urljoin(base, path):
            # yt_dlp.utils.urljoin semantics.
            if not isinstance(path, str) or not path:
                return None
            if re.match(r'(?:[a-zA-Z][a-zA-Z0-9+-.]*:)?//', path):
                return path
            if not isinstance(base, str) or not re.match(
                    r'^(?:https?:)?//', base):
                return None
            return urllib.parse.urljoin(base, path)

        def _int_or_none(v):
            try:
                return int(v)
            except (ValueError, TypeError, OverflowError):
                return None

        def _str_or_none(v):
            if v is None or isinstance(v, (dict, list)):
                # C++ str_or_none drops dict/list where Python str()
                # would keep the repr (header deviation).
                return None
            return str(v)

        def _parse_iso8601(s):
            if not isinstance(s, str):
                return None
            s = re.sub(r'\.[0-9]+', '', s)
            try:
                dt = datetime.datetime.fromisoformat(
                    s.replace('Z', '+00:00'))
            except ValueError:
                return None
            if dt.tzinfo is None:
                dt = dt.replace(tzinfo=datetime.timezone.utc)
            return int(dt.timestamp())

        def _ordered_set(items):
            out = []
            for x in items:
                if x not in out:
                    out.append(x)
            return out

        # ---- dispatch / registration order (load-bearing) ----
        # Upstream patterns verbatim ((?x) flattened only).
        upstream = [
            ('Mxplayer',
             r'https?://(?:www\.)?mxplayer\.in/'
             r'(?:movie|shorts|show/[\w-]+/(?!seasons/)[\w-]+)/'
             r'(?P<display_id>[\w-]+)-(?P<id>[0-9a-f]{32})(?:[/?#]|$)'),
            ('MxplayerSeason',
             r'https?://(?:www\.)?mxplayer\.in/show/[\w-]+/seasons/'
             r'[\w-]+-(?P<id>[0-9a-f]{32})(?:[/?#]|$)'),
            ('MxplayerShow',
             r'https?://(?:www\.)?mxplayer\.in/show/[\w-]+-'
             r'(?P<id>[0-9a-f]{32})(?:[/?#]|$)'),
            ('MxplayerRedirect',
             r'https?://(?:www\.)?mxplayer\.in/detail/'
             r'(?P<type>episode|movie|season|shorts|tvshow)/'
             r'(?P<id>[0-9a-f]{32})(?:[/?#]|$)'),
        ]
        # C++ patterns: lookahead dropped; registration order is
        # Season, Mxplayer, Show, Redirect.
        cpp_by_key = {k: (k, p.replace('(?!seasons/)', ''))
                      for k, p in upstream}
        cpp_order = [cpp_by_key[k] for k in
                     ('MxplayerSeason', 'Mxplayer', 'MxplayerShow',
                      'MxplayerRedirect')]
        mx_first = [cpp_by_key[k] for k in
                    ('Mxplayer', 'MxplayerSeason', 'MxplayerShow',
                     'MxplayerRedirect')]

        def dispatch(url, order):
            for key, pat in order:
                m = re.match(pat, url)
                if m:
                    return key, m.groupdict()
            return None, {}

        cases = [
            ('https://www.mxplayer.in/show/watch-x/season-1/'
             'episode-1-online-9d2013d31d5835bb8400e3b3c5e7bb72',
             'Mxplayer'),
            ('https://www.mxplayer.in/movie/watch-x-movie-online-'
             'fbba39c1fdf8b14cffcea05f0635da84', 'Mxplayer'),
            ('http://mxplayer.in/shorts/watch-x-online-'
             'c36b0ad18e56f1da0743ad826fe9e14b?foo=bar', 'Mxplayer'),
            ('https://www.mxplayer.in/show/watch-campus-beats/'
             'seasons/season-4-925794ae840c597b3c36f2d8f2f138b8',
             'MxplayerSeason'),
            ('https://www.mxplayer.in/show/watch-bhaukaal-series-'
             'online-775ad3b682fde6a608559a60986b230d', 'MxplayerShow'),
            ('https://www.mxplayer.in/detail/episode/'
             '3eda0b3baf27f2892d3fca2fd650fb95', 'MxplayerRedirect'),
            ('https://www.mxplayer.in/detail/movie/'
             '0c586053d7ac563ca911ddfe08cf922f', 'MxplayerRedirect'),
            ('https://www.mxplayer.in/detail/season/'
             '41a6d7432bea96f2f0d06a625b39d9b1', 'MxplayerRedirect'),
            ('https://www.mxplayer.in/detail/shorts/'
             '55c77863e406c7b71f6bab28f7fbbe85', 'MxplayerRedirect'),
            ('https://www.mxplayer.in/detail/tvshow/'
             'e7c68fb3951e61986af073a719c2ee4f', 'MxplayerRedirect'),
            ('https://www.mxplayer.in/movie/watch-x-'
             'FBBA39C1FDF8B14CFFCEA05F0635DA84', None),
            ('https://www.mxplayer.in/movie/watch-x-'
             'fbba39c1fdf8b14cffcea05f0635da8', None),
            ('https://www.mxplayer.in/detail/video/'
             '3eda0b3baf27f2892d3fca2fd650fb95', None),
            ('https://www.mxplayer.in/show/watch-x/season-1/'
             '9d2013d31d5835bb8400e3b3c5e7bb72', None),
            ('https://example.com/movie/watch-x-'
             'fbba39c1fdf8b14cffcea05f0635da84', None),
        ]
        for url, key in cases:
            up_key, _ = dispatch(url, upstream)
            cpp_key, _ = dispatch(url, cpp_order)
            assert up_key == key, (url, up_key)
            # Season-first C++ dispatch == upstream on every case.
            assert cpp_key == key, (url, cpp_key)
            print(f'dispatch {url} -> {key}')
        # The order is load-bearing: Mxplayer-first (lookahead
        # dropped) steals the season URL.
        season_url = cases[3][0]
        assert dispatch(season_url, mx_first)[0] == 'Mxplayer'
        print('order check: Mxplayer-first steals season URL; '
              'Season-first == upstream (load-bearing)')
        _, groups = dispatch(cases[0][0], cpp_order)
        assert groups == {
            'display_id': 'episode-1-online',
            'id': '9d2013d31d5835bb8400e3b3c5e7bb72'}, groups
        _, groups = dispatch(cases[5][0], cpp_order)
        assert groups == {
            'type': 'episode',
            'id': '3eda0b3baf27f2892d3fca2fd650fb95'}, groups
        print('display_id/type groups ok')

        # ---- MxplayerBaseIE._extract_mxs geo check ----
        def geo_check(webpage):
            m = re.search(
                r'<(\w+)[^>]+class="[^"]*\bsub-message\b[^"]*"[^>]*>'
                r'(.*?)</\1>', webpage, re.S)
            msg = _clean_html(m.group(2)) if m else None
            if msg:  # traverse ..., filter: '' drops
                raise GeoError(msg, ['IN'])

        try:
            geo_check('<div class="foo sub-message bar">Not '
                      '<b>available</b> &amp; sorry</div>')
        except GeoError as e:
            assert str(e) == 'Not available & sorry', e
            assert e.countries == ['IN']
        else:
            raise AssertionError('geo')
        geo_check('<div class="sub-message">  </div>')  # no raise
        geo_check('<div>hi</div>')
        print('geo ok (sub-message text, countries=[IN], empty ok; '
              'not softened by params upstream)')

        # ---- Mxplayer manifest selection ----
        def base_of(config, key):
            v = _url_or_none(
                config.get(key) if isinstance(config, dict) else None)
            return f'{v.rstrip("/")}/' if v else None

        def manifest_urls(stream, cdn_base):
            if not isinstance(stream, dict):
                stream = {}
            urls = []
            third = stream.get('thirdParty')
            values = (third.values() if isinstance(third, dict)
                      else third if isinstance(third, list) else [])
            urls += [_url_or_none(u) for u in values]
            for container in (stream, stream.get('mxplay')):
                if not isinstance(container, dict):
                    continue
                for kind in ('hls', 'dash'):
                    node = container.get(kind)
                    high = node.get('high') if isinstance(
                        node, dict) else None
                    urls.append(_urljoin(cdn_base, high))
            return _ordered_set([u for u in urls if u is not None])

        config = {'videoCdnBaseUrl': 'https://cdn.example.com/base///',
                  'imageBaseUrl': 'https://img.example.com/i/'}
        cdn_base = base_of(config, 'videoCdnBaseUrl')
        img_base = base_of(config, 'imageBaseUrl')
        assert cdn_base == 'https://cdn.example.com/base/'
        assert img_base == 'https://img.example.com/i/'
        stream = {
            'thirdParty': {'a': 'https://tp.example.com/tp.m3u8',
                           'b': 'https://tp.example.com/tp.m3u8',
                           'c': 'not url',
                           'd': 'https://tp.example.com/movie.mp4'},
            'hls': {'high': 'hls/high.m3u8'},
            'dash': {'high': 'dash/high.mpd'},
            'mxplay': {'hls': {'high': 'mx/hls.m3u8'},
                       'dash': {'high':
                                'https://abs.example.com/abs.mpd'}},
        }
        urls = manifest_urls(stream, cdn_base)
        assert urls == [
            'https://tp.example.com/tp.m3u8',
            'https://tp.example.com/movie.mp4',
            'https://cdn.example.com/base/hls/high.m3u8',
            'https://cdn.example.com/base/dash/high.mpd',
            'https://cdn.example.com/base/mx/hls.m3u8',
            'https://abs.example.com/abs.mpd'], urls
        # No config: relative drops, absolute survives urljoin(None).
        assert manifest_urls(
            {'hls': {'high': 'rel.m3u8'},
             'mxplay': {'dash': {'high':
                                 'https://abs.example.com/abs.mpd'}}},
            None) == ['https://abs.example.com/abs.mpd']
        assert manifest_urls(None, cdn_base) == []
        assert manifest_urls({}, cdn_base) == []
        print(f'manifest urls ok: {urls}')

        # ---- formats loop: ext dispatch, tbr/4.2, dedup, subs ----
        def determine_ext(url):
            if '.' not in url:
                return 'unknown_video'
            guess = url.partition('?')[0].rpartition('.')[2]
            return guess if re.match(r'^[A-Za-z0-9]+$', guess) \
                else 'unknown_video'

        # Canned parser output for the test fixtures.
        canned = {
            'https://tp.example.com/tp.m3u8': (
                [{'url': 'https://tp.example.com/v360.m3u8',
                  'format_id': 'hls-800'},
                 {'url': 'https://tp.example.com/v720.m3u8',
                  'format_id': 'hls-2000'}],
                {'en': [{'url': 'https://tp.example.com/subs/en.m3u8'}]}),
            'https://cdn.example.com/base/hls/high.m3u8': (
                [{'url': 'https://tp.example.com/v720.m3u8',
                  'format_id': 'hls-2000'},
                 {'url': 'https://cdn.example.com/base/v480.m3u8',
                  'format_id': 'hls-1200'}],
                {'hi': [{'url': 'https://cdn.example.com/subs/hi.m3u8'}]}),
            'https://cdn.example.com/base/dash/high.mpd': (
                [{'url': 'https://cdn.example.com/base/dash/v720.mp4',
                  'format_id': 'dash-v1', 'tbr': 4200.0},
                 {'url': 'https://cdn.example.com/base/dash/a.m4a',
                  'format_id': 'dash-a1', 'tbr': 128.0}],
                {'hi': [{'url': 'https://cdn.example.com/subs/hi.vtt'}]}),
            # mx/hls.m3u8 fetch fails (fatal=False): no entry here.
            'https://abs.example.com/abs.mpd': (
                [{'url': 'https://cdn.example.com/base/dash/v720.mp4',
                  'format_id': 'dash-v1', 'tbr': 4200.0},
                 {'url': 'https://cdn.example.com/base/dash/a.m4a',
                  'format_id': 'dash-a1', 'tbr': 128.0}],
                {'hi': [{'url': 'https://cdn.example.com/subs/hi.vtt'}]}),
        }

        def extract_formats(urls):
            formats, subtitles, warnings = [], {}, []
            for manifest_url in urls:
                ext = determine_ext(manifest_url)
                if ext not in ('m3u8', 'mpd'):
                    warnings.append(f'Unsupported stream type: {ext}')
                    continue
                fmts, subs = canned.get(manifest_url, ([], {}))
                fmts = [dict(f) for f in fmts]
                if ext == 'mpd':
                    for fmt in fmts:
                        if fmt.get('tbr'):
                            fmt['tbr'] = fmt['tbr'] / 4.2
                formats.extend(fmts)
                for lang, items in subs.items():
                    merged = subtitles.setdefault(lang, [])
                    for item in items:
                        if item not in merged:
                            merged.append(item)
            seen, unique = set(), []
            for fmt in formats:  # _remove_duplicate_formats by url
                if fmt['url'] not in seen:
                    seen.add(fmt['url'])
                    unique.append(fmt)
            return unique, subtitles, warnings

        formats, subtitles, warnings = extract_formats(urls)
        assert [f['url'] for f in formats] == [
            'https://tp.example.com/v360.m3u8',
            'https://tp.example.com/v720.m3u8',
            'https://cdn.example.com/base/v480.m3u8',
            'https://cdn.example.com/base/dash/v720.mp4',
            'https://cdn.example.com/base/dash/a.m4a'], formats
        assert formats[3]['tbr'] == 1000.0
        assert abs(formats[4]['tbr'] - 128.0 / 4.2) < 1e-9
        assert warnings == ['Unsupported stream type: mp4'], warnings
        assert len(subtitles['en']) == 1 and len(subtitles['hi']) == 2
        # Case-sensitive ext upstream.
        _, _, warnings = extract_formats(
            ['https://tp.example.com/x.M3U8',
             'https://tp.example.com/y.mp4'])
        assert warnings == ['Unsupported stream type: M3U8',
                            'Unsupported stream type: mp4'], warnings
        print('formats ok (5 after dedup, dash tbr/4.2, subs merged, '
              'unsupported ext warned)')

        # ---- DRM: {bool} type filter + report_drm softening ----
        def drm_check(stream, params):
            # traverse_obj(stream, ('drmProtect', {bool}))
            drm = stream.get('drmProtect') if isinstance(
                stream, dict) else None
            if not isinstance(drm, bool) or not drm:
                return None
            if params.get('ignore_no_formats_error') or params.get(
                    'wait_for_video'):
                return 'warning: This video is DRM protected'
            raise OracleError('This video is DRM protected')

        try:
            drm_check({'drmProtect': True}, {})
        except OracleError:
            pass
        else:
            raise AssertionError('drm')
        assert drm_check({'drmProtect': True},
                         {'ignore_no_formats_error': True})
        assert drm_check({'drmProtect': 'yes'}, {}) is None
        assert drm_check({'drmProtect': 1}, {}) is None
        print('drm ok (bool true only, params soften to warning)')

        # ---- Mxplayer metadata traverse ----
        def metadata(ent, img_base):
            if not isinstance(ent, dict):
                ent = {}

            def filtered(v):
                return v or None

            def clean_list(values, key=None):
                if isinstance(values, dict):
                    values = list(values.values())
                if not isinstance(values, list):
                    return None
                out = []
                for item in values:
                    if key is not None:
                        item = item.get(key) if isinstance(
                            item, dict) else None
                    cleaned = _clean_html(item)
                    if cleaned:
                        out.append(cleaned)
                return out or None

            thumbs = []
            for field in ('imageInfo', 'titleContentImageInfo'):
                items = ent.get(field)
                if isinstance(items, dict):
                    items = list(items.values())
                if not isinstance(items, list):
                    continue
                for item in items:
                    if not isinstance(item, dict):
                        item = {}
                    thumb = _drop_none({
                        'id': _str_or_none(item.get('type')),
                        'height': _int_or_none(item.get('height')),
                        'url': _urljoin(img_base, item.get('url')),
                        'width': _int_or_none(item.get('width')),
                    })
                    if thumb:
                        thumbs.append(thumb)
            container = ent.get('container')
            if not isinstance(container, dict):
                container = {}
            series = container.get('container')
            contributors = ent.get('contributors')
            if not isinstance(contributors, list):
                contributors = []

            def by_type(type_):
                names = [_clean_html(c.get('name'))
                         for c in contributors
                         if isinstance(c, dict)
                         and c.get('type') == type_]
                return [n for n in names if n] or None

            return _drop_none({
                'title': filtered(_clean_html(ent.get('title'))),
                'age_limit': _int_or_none(ent.get('rating')),
                'description': filtered(
                    _clean_html(ent.get('description'))),
                'duration': _int_or_none(ent.get('duration')),
                'episode_number': _int_or_none(ent.get('sequence')),
                'genres': clean_list(ent.get('genres')),
                'release_timestamp': _parse_iso8601(
                    ent.get('releaseDate')),
                'tags': clean_list(ent.get('tags'), key='name'),
                'thumbnails': thumbs or None,
                'timestamp': _parse_iso8601(ent.get('publishTime')),
                'view_count': _int_or_none(ent.get('viewCount')),
                'season': filtered(_clean_html(container.get('title'))),
                'season_number': _int_or_none(container.get('sequence')),
                'series': filtered(_clean_html(
                    series.get('title') if isinstance(
                        series, dict) else None)),
                'cast': by_type('actor'),
                'creators': by_type('director'),
            })

        ent = {
            'title': '<b>Episode</b> 1', 'rating': '16',
            'description': '  desc &amp; more ', 'duration': 2451.9,
            'sequence': 1,
            'genres': ['Drama', '<i>Romance</i>', '', 123, None],
            'releaseDate': '2024-12-01T00:00:00+05:30',
            'tags': [{'name': 'Tag1'}, {'name': ''}, {'x': 1},
                     'junk', {'name': 123}],
            'imageInfo': [
                {'type': 'poster', 'height': 720, 'url': 'p.jpg',
                 'width': 1280},
                {'type': None, 'url': 'https://abs.example.com/a.jpg'},
                'junk', {}],
            'titleContentImageInfo': [
                {'type': 'thumb', 'url': '/t.jpg', 'width': '640'}],
            'publishTime': '2024-11-24T10:00:00Z', 'viewCount': '999',
            'container': {'title': 'Season 1', 'sequence': '1',
                          'container': {
                              'title': 'My Girlfriend Is An Alien'}},
            'contributors': [
                {'type': 'actor', 'name': 'A <b>One</b>'},
                {'type': 'director', 'name': 'D One'},
                {'type': 'actor', 'name': ''}, {'name': 'NoType'},
                'junk', {'type': 'actor', 'name': 123}],
        }
        meta = metadata(ent, img_base)
        assert meta == {
            'title': 'Episode 1', 'age_limit': 16,
            'description': 'desc & more', 'duration': 2451,
            'episode_number': 1, 'genres': ['Drama', 'Romance'],
            'release_timestamp': 1732991400, 'tags': ['Tag1'],
            'thumbnails': [
                {'id': 'poster', 'height': 720,
                 'url': 'https://img.example.com/i/p.jpg',
                 'width': 1280},
                {'url': 'https://abs.example.com/a.jpg'},
                {'id': 'thumb', 'url': 'https://img.example.com/t.jpg',
                 'width': 640}],
            'timestamp': 1732442400, 'view_count': 999,
            'season': 'Season 1', 'season_number': 1,
            'series': 'My Girlfriend Is An Alien',
            'cast': ['A One'], 'creators': ['D One'],
        }, meta
        # Sparse: '' title / [] genres absent, 0 kept.
        assert metadata({'title': '', 'rating': 0, 'duration': 0,
                         'genres': []}, img_base) == {
            'age_limit': 0, 'duration': 0}
        assert metadata(None, img_base) == {}
        print('metadata ok (traverse filters, thumbnails, cast)')

        # ---- MxplayerSeason pagination ----
        def season_entries(pages, max_pages=1000, max_entries=10000):
            """pages: list of (share_urls, next_str) per fetch, in
            order; the last page repeats if fetched again (loop
            fixture). Returns (entries, fetches, queries, warned)."""
            entries, queries, warned = [], [], False
            query = {}
            for page in range(1, 10 ** 9):
                if page > max_pages or len(entries) >= max_entries:
                    warned = True
                    break
                queries.append(dict(query))
                share_urls, next_str = pages[min(page - 1,
                                                 len(pages) - 1)]
                share_urls = [u for u in
                              (_urljoin('https://www.mxplayer.in/', u)
                               for u in share_urls) if u]
                for u in share_urls:
                    if len(entries) >= max_entries:
                        break
                    entries.append({'_type': 'url', 'url': u,
                                    'ie_key': 'MxplayerRedirect'})
                if len(share_urls) < 10:  # _PAGE_SIZE
                    break
                parsed = urllib.parse.parse_qs(next_str or '')
                # Fetcher query map: first value per key wins.
                query = {k: v[0] for k, v in parsed.items() if v}
                if not query:
                    break
            return entries, len(queries), queries, warned

        page1 = [f'/show/watch-x/season-4/episode-{i}-online-'
                 + 'a' * 31 + str(i % 10) for i in range(1, 11)]
        entries, fetches, queries, _ = season_entries([
            (page1, 'page=2&size=10'),
            (['/show/watch-x/season-4/episode-11-online-' + 'b' * 32,
              123, None], 'page=3&size=10'),
        ])
        assert len(entries) == 11 and fetches == 2, (entries, fetches)
        assert queries == [{}, {'page': '2', 'size': '10'}], queries
        assert entries[0]['ie_key'] == 'MxplayerRedirect'
        assert entries[10]['url'].endswith(
            'episode-11-online-' + 'b' * 32)
        # Short first page stops despite next.
        entries, fetches, _, _ = season_entries(
            [(['/show/a', '/show/b'], 'page=2')])
        assert len(entries) == 2 and fetches == 1
        # Full page, next='page=' -> parse_qs {} -> stop.
        entries, fetches, _, _ = season_entries([(page1, 'page=')])
        assert len(entries) == 10 and fetches == 1
        # Endless full pages: caps at 1000 pages / 10000 entries.
        entries, fetches, _, warned = season_entries(
            [(page1, 'page=9')])
        assert len(entries) == 10000 and fetches == 1000 and warned
        print('season pagination ok (11 entries/2 fetches, short-page '
              'and empty-next breaks, 1000-page cap)')

        # Season/show playlist titles (join_nonempty + playlist_result
        # falsy-title omission).
        def join_nonempty(values, delim=' - '):
            return delim.join(str(v) for v in values if v)

        assert join_nonempty(['Campus Beats', 'Season 4']) == \
            'Campus Beats - Season 4'
        assert join_nonempty(['Only Series', None]) == 'Only Series'
        assert join_nonempty([None, 'Season 1']) == 'Season 1'
        assert join_nonempty([None, None]) == ''  # title omitted
        print('playlist titles ok')

        # ---- MxplayerShow entries ----
        def show_entries(ent):
            ids = []
            tabs = ent.get('tabs') if isinstance(ent, dict) else None
            for tab in tabs if isinstance(tabs, list) else []:
                containers = tab.get('containers') if isinstance(
                    tab, dict) else None
                for c in containers if isinstance(
                        containers, list) else []:
                    cid = _str_or_none(
                        c.get('id') if isinstance(c, dict) else None)
                    if cid is not None:
                        ids.append(cid)
            return [{'_type': 'url',
                     'url': f'https://www.mxplayer.in/detail/season/{i}',
                     'ie_key': 'MxplayerRedirect'} for i in ids]

        entries = show_entries({'tabs': [
            {'containers': [{'id': 'seasonOne'}, {'id': 123},
                            {'id': None}, {}]},
            {'containers': [{'id': 'seasonTwo'}]}]})
        assert [e['url'] for e in entries] == [
            'https://www.mxplayer.in/detail/season/seasonOne',
            'https://www.mxplayer.in/detail/season/123',
            'https://www.mxplayer.in/detail/season/seasonTwo'], entries
        assert show_entries({'tabs': []}) == []
        print('show entries ok (ids stringified, null/missing drop)')

        # ---- MxplayerRedirect ----
        ie_map = {'episode': 'Mxplayer', 'movie': 'Mxplayer',
                  'season': 'MxplayerSeason', 'shorts': 'Mxplayer',
                  'tvshow': 'MxplayerShow'}

        def redirect(type_, detail):
            ie = ie_map[type_]
            data = detail.get('data') if isinstance(detail, dict) \
                else None
            target = _urljoin(
                'https://www.mxplayer.in/',
                data.get('redirect') if isinstance(data, dict)
                else None)
            if target:
                if dispatch(target, [cpp_by_key['MxplayerRedirect']])[0]:
                    raise Unsupported(f'Unsupported URL: {target}')
                return {'_type': 'url', 'url': target, 'ie_key': ie}
            raise OracleError('Unable to resolve redirect URL')

        out = redirect('episode', {'data': {'redirect':
            '/show/watch-x/season-2/megiddo-online-'
            '3eda0b3baf27f2892d3fca2fd650fb95'}})
        assert out == {'_type': 'url',
                       'url': 'https://www.mxplayer.in/show/watch-x/'
                              'season-2/megiddo-online-'
                              '3eda0b3baf27f2892d3fca2fd650fb95',
                       'ie_key': 'Mxplayer'}, out
        assert redirect('season', {'data': {'redirect': '/show/x'}})[
            'ie_key'] == 'MxplayerSeason'
        assert redirect('tvshow', {'data': {'redirect': '/show/x'}})[
            'ie_key'] == 'MxplayerShow'
        # External redirect kept, ie by detail type alone.
        out = redirect('movie', {'data': {
            'redirect': 'https://example.com/movie'}})
        assert out['url'] == 'https://example.com/movie'
        assert out['ie_key'] == 'Mxplayer'
        try:
            redirect('shorts', {'data': {}})
        except OracleError as e:
            assert str(e) == 'Unable to resolve redirect URL'
        else:
            raise AssertionError('unresolved')
        try:
            redirect('episode', {'data': {
                'redirect': '/detail/episode/' + 'a' * 32}})
        except Unsupported:
            pass
        else:
            raise AssertionError('loop')
        # seo query is the path only.
        assert urllib.parse.urlsplit(
            'https://www.mxplayer.in/detail/episode/'
            '3eda0b3baf27f2892d3fca2fd650fb95?foo=bar').path == \
            '/detail/episode/3eda0b3baf27f2892d3fca2fd650fb95'
        print('redirect ok (ie map, external kept, loop/unresolved '
              'raise, path-only query)')
        print('oracle mxplayer_part: all assertions passed')


    if __name__ == '__main__':
        _part_mxplayer()
        print('oracle_batch1_mxplayer: all checks passed')


def _part_rokfin():
    """Oracle for batch1 rokfin.py portion of ytdlp.cpp.

    Plain-Python replication of key transformations in
    batch1_draft_rokfin.cpp / upstream rokfin.py (Rokfin, RokfinStack,
    RokfinChannel, RokfinSearch + RokfinPlaylistBaseIE), using the
    same canned fixtures as batch1_draft_rokfin_test.cpp. No upstream
    import, no network. The search access key in the fixtures is a
    fake value served by canned JS, not a real credential.
    Usage: python3 batch1_draft_rokfin_oracle.py
    Prints the expected values the C++ tests assert, and self-checks
    the registration-order claims (Rokfin/RokfinStack specific paths
    before the RokfinChannel single-segment catch-all, RokfinSearch
    last; with the ported patterns the four are mutually disjoint,
    which the dispatch corpus proves in both orders) and the exact
    prefix-trie replacement for RokfinChannel's negative lookahead
    (PyRegex has no lookaround), brute-forced against the upstream
    regex over reserved-word variants.
    Coordinator: paste into the batch1 oracle script as one
    function-scoped part and call _part_rokfin() from main.
    """


    def _part_rokfin():
        import datetime
        import itertools
        import json
        import re

        API = 'https://prod-api-v2.production.rokfin.com/api/v2/public/'

        # ---- traverse_obj corner semantics used by rokfin.py ----
        # Alternative paths: first value that is neither None nor {}
        # wins (''/0/False/[] do not fall through), unless
        # expected_type=url_or_none, where invalid URLs become None
        # inside the traversal and later paths are tried. Branching
        # paths with no results are None; str_or_none keeps '' and
        # stringifies numbers.

        def _get(obj, key):
            return obj.get(key) if isinstance(obj, dict) else None

        def _path(obj, *keys):
            for key in keys:
                obj = _get(obj, key)
                if obj is None:
                    return None
            return obj

        def _alt(obj, *paths):
            for path in paths:
                value = _path(obj, *path)
                if value is not None and value != {}:
                    return value
            return None

        def _url_or_none(url):
            if not url or not isinstance(url, str):
                return None
            url = url.strip()
            return url if re.match(
                r'(?:(?:https?|rtm(?:pt?[es]?|fp)|ftps?|wss?):)?//',
                url) else None

        def _alt_url(obj, *paths):
            for path in paths:
                value = _url_or_none(_path(obj, *path))
                if value is not None:
                    return value
            return None

        def _str_or_none(value):
            return None if value is None else str(value)

        def _alt_str(obj, *paths):
            return _str_or_none(_alt(obj, *paths))

        def _int_or_none(value):
            try:
                return int(value)
            except (ValueError, TypeError, OverflowError):
                return None

        def _float_or_none(value, scale=1):
            if value is None:
                return None
            try:
                return float(value) / scale
            except (ValueError, TypeError, OverflowError):
                return None

        def _unified(value):
            # Fixtures use ISO-8601 UTC strings; upstream
            # unified_timestamp returns None for non-strings and for
            # unparseable strings.
            if not isinstance(value, str):
                return None
            try:
                parsed = datetime.datetime.fromisoformat(
                    value.replace('Z', '+00:00'))
            except ValueError:
                return None
            return int(parsed.timestamp())

        def _drop_none(d):
            return {k: v for k, v in d.items() if v is not None}

        def _availability(needs_premium):
            # _availability(needs_premium=..., is_private=False,
            # needs_subscription=False, needs_auth=False,
            # is_unlisted=False)
            return 'premium_only' if needs_premium else 'public'

        # ---- channel id prefix trie (lookahead replacement) ----

        def _trie_pattern(words):
            # Same generation algorithm as rk_channel_id_pattern().
            root = {}
            for word in words:
                node = root
                for ch in word:
                    node = node.setdefault(ch, {})
                node[''] = True  # terminal marker

            def gen(node, is_root):
                children = {k: v for k, v in node.items() if k}
                if not children:
                    alts = [r'[^/]+']
                else:
                    alts = ['[^/' + ''.join(sorted(children)) + r'][^/]*']
                    alts += [ch + gen(children[ch], False)
                             for ch in sorted(children)]
                joined = '(?:' + '|'.join(alts) + ')'
                if not is_root and '' not in node:
                    joined += '?'
                return joined

            return gen(root, True)

        _RESERVED = ('feed', 'discover', 'channels')
        _CHANNEL_UPSTREAM = (
            r'https?://(?:www\.)?rokfin\.com/'
            r'(?!((feed/?)|(discover/?)|(channels/?))$)'
            r'(?P<id>[^/]+)/?$')
        _CHANNEL_PORTED = (
            r'https?://(?:www\.)?rokfin\.com/(?P<id>'
            + _trie_pattern(_RESERVED) + r')/?$')

        def _oracle_channel_trie():
            upstream = re.compile(_CHANNEL_UPSTREAM)
            ported = re.compile(_CHANNEL_PORTED)
            corpus = set()
            # Exhaustive short ids over the reserved alphabet + x.
            alphabet = 'fediscovrchanlx'
            for length in range(0, 5):
                for chars in itertools.product(alphabet, repeat=length):
                    corpus.add(''.join(chars))
            # Reserved words: prefixes, suffixes, single mutations.
            for word in _RESERVED:
                for i in range(len(word) + 1):
                    corpus.add(word[:i])
                    corpus.add(word[i:])
                for ch in alphabet + '/?#':
                    corpus.add(word + ch)
                    corpus.add(ch + word)
                    for i in range(len(word)):
                        corpus.add(word[:i] + ch + word[i + 1:])
                        corpus.add(word[:i] + ch + word[i:])
            corpus.update(['feed?x', 'feed#x', 'TheConvoCouch', 'post',
                           'stack', 'a b', 'a?b', 'x' * 40])
            checked = 0
            for ident in corpus:
                for suffix in ('', '/'):
                    url = f'https://rokfin.com/{ident}{suffix}'
                    up = upstream.match(url)
                    po = ported.match(url)
                    assert bool(up) == bool(po), (url, up, po)
                    if up:
                        assert up.group('id') == po.group('id'), (
                            url, up.group('id'), po.group('id'))
                    checked += 1
            print(f'channel trie: {checked} urls equivalent to '
                  f'upstream lookahead regex')

        # ---- dispatch / registration order ----

        _PATTERNS = [
            ('Rokfin',
             r'https?://(?:www\.)?rokfin\.com/'
             r'(?P<id>(?P<type>post|stream)/\d+)'),
            ('RokfinStack',
             r'https?://(?:www\.)?rokfin\.com/stack/(?P<id>[^/]+)'),
            ('RokfinChannel', _CHANNEL_PORTED),
            ('RokfinSearch', r'rkfnsearch(?P<prefix>|[1-9][0-9]*|all)'
                             r':(?P<query>[\s\S]+)'),
        ]

        def _dispatch(url, patterns):
            for name, pattern in patterns:
                if re.match(pattern, url):
                    return name
            return ''

        def _oracle_dispatch():
            cases = {
                'https://www.rokfin.com/post/57548/Slug': 'Rokfin',
                'https://rokfin.com/stream/10543': 'Rokfin',
                'https://www.rokfin.com/stack/271/Slug': 'RokfinStack',
                'https://rokfin.com/TheConvoCouch': 'RokfinChannel',
                'https://rokfin.com/TheConvoCouch/': 'RokfinChannel',
                'rkfnsearch:zelenko': 'RokfinSearch',
                'rkfnsearch5:"zelenko"': 'RokfinSearch',
                'rkfnsearchall:zelenko': 'RokfinSearch',
                'https://rokfin.com/feed': '',
                'https://rokfin.com/feed/': '',
                'https://rokfin.com/discover': '',
                'https://www.rokfin.com/channels/': '',
                'https://rokfin.com/feedx': 'RokfinChannel',
                'https://rokfin.com/fee': 'RokfinChannel',
                'https://rokfin.com/feeds': 'RokfinChannel',
                'https://rokfin.com/discove': 'RokfinChannel',
                'https://rokfin.com/discoverx': 'RokfinChannel',
                'https://rokfin.com/channe': 'RokfinChannel',
                'https://rokfin.com/channelsx': 'RokfinChannel',
                'https://rokfin.com/f': 'RokfinChannel',
                'https://rokfin.com/post': 'RokfinChannel',
                'https://rokfin.com/stack': 'RokfinChannel',
                'https://rokfin.com/post/abc': '',
                'https://rokfin.com/a/b': '',
                'https://rokfin.com/': '',
                'rkfnsearch0:zelenko': '',
            }
            for url, expected in cases.items():
                got = _dispatch(url, _PATTERNS)
                assert got == expected, (url, got, expected)
                # Disjointness: reversed registration dispatches the
                # same for every corpus URL (order is a defensive
                # invariant, not a correctness crutch, as ported).
                assert _dispatch(url, _PATTERNS[::-1]) == expected, url
            print(f'dispatch: {len(cases)} urls, file order and '
                  f'reversed order agree')

        # ---- Rokfin post/stream ----

        def _video_info(video_id, video_type, metadata,
                        m3u8_formats=None):
            # Returns (info, error_message_or_None). m3u8_formats is
            # the canned manifest expansion when the URL is m3u8.
            scheduled = _unified(metadata.get('scheduledAt'))
            live_status = ('was_live' if metadata.get('stoppedAt')
                           else 'is_upcoming' if scheduled
                           else 'is_live' if video_type == 'stream'
                           else 'not_live')
            video_url = _alt_url(metadata, ('url',),
                                 ('content', 'contentUrl'))
            if video_url in (None, 'fake.m3u8'):
                timeline = _alt_url(metadata, ('timelineUrl',),
                                    ('content', 'timelineUrl'))
                match = timeline and re.search(
                    r'https?://[^/]+/([^/]+)/storyboard\.vtt', timeline)
                video_url = (f'https://stream.v.rokfin.com/'
                             f'{match.group(1)}.m3u8') if match else None
            formats = [{'url': video_url}] if video_url else []
            subtitles = {}
            if video_url and video_url.split('?')[0].endswith('.m3u8'):
                formats, subtitles = m3u8_formats or ([], {})
            needs_premium = bool(_alt(metadata, ('premiumPlan',),
                                      ('premium',)))
            error = None
            if not formats:
                if needs_premium:
                    error = ('This video is only available to '
                             'premium users')
                elif scheduled:
                    when = datetime.datetime.fromtimestamp(
                        scheduled, datetime.timezone.utc).strftime(
                            '%Y-%m-%d %H:%M:%S')
                    error = f'Stream is offline; scheduled for {when}'
            uploader = _alt(metadata, ('createdBy', 'username'),
                            ('creator', 'username'))
            timestamp = (scheduled
                         or _float_or_none(metadata.get('postedAtMilli'),
                                           1000)
                         or _unified(metadata.get('creationDateTime')))
            tags = [_str_or_none(_get(item, 'title'))
                    for item in _branch(_get(metadata, 'tags'))]
            tags = [t for t in tags if t is not None] or None
            info = _drop_none({
                'id': video_id,
                'formats': formats,
                'subtitles': subtitles,
                'title': _alt_str(metadata, ('title',),
                                  ('content', 'contentTitle')),
                'duration': _float_or_none(
                    _path(metadata, 'content', 'duration')),
                'thumbnail': _url_or_none(_alt(
                    metadata, ('thumbnail',),
                    ('content', 'thumbnailUrl1'))),
                'description': _alt_str(
                    metadata, ('description',),
                    ('content', 'contentDescription')),
                'like_count': _int_or_none(metadata.get('likeCount')),
                'dislike_count': _int_or_none(
                    metadata.get('dislikeCount')),
                'channel': _alt_str(metadata, ('createdBy', 'name'),
                                    ('creator', 'name')),
                'channel_id': _alt_str(metadata, ('createdBy', 'id'),
                                       ('creator', 'id')),
                'channel_url': (_url_or_none(
                    f'https://rokfin.com/{uploader}')
                    if uploader else None),
                'timestamp': timestamp,
                'release_timestamp': (timestamp
                                      if live_status != 'not_live'
                                      else None),
                'tags': tags,
                'live_status': live_status,
                'availability': _availability(needs_premium),
            })
            return info, error

        def _branch(value):
            if isinstance(value, dict):
                return list(value.values())
            if isinstance(value, list):
                return value
            return []

        def _oracle_post():
            metadata = {
                'title': "Mitt Romney's Crazy Solution",
                'url': 'https://cdn.example.com/v57548.mp4',
                'thumbnail': 'https://img.example.com/t57548.jpg',
                'description': 'desc 57548',
                'likeCount': 42, 'dislikeCount': 3,
                'premiumPlan': False, 'premium': True,
                'postedAtMilli': 1634998029000,
                'content': {'duration': 213},
                'createdBy': {'username': 'TheJimmyDoreShow',
                              'name': 'Jimmy Dore', 'id': 65429},
                'tags': [{'title': 'FreeThinkingMedia^'}, {'title': ''},
                         {'title': 5}, {}],
            }
            info, error = _video_info('post/57548', 'post', metadata)
            assert error is None
            assert info['formats'] == [
                {'url': 'https://cdn.example.com/v57548.mp4'}]
            assert info['timestamp'] == 1634998029
            assert 'release_timestamp' not in info
            assert info['duration'] == 213.0
            assert info['channel_id'] == '65429'
            assert info['channel_url'] == (
                'https://rokfin.com/TheJimmyDoreShow')
            assert info['tags'] == ['FreeThinkingMedia^', '', '5']
            # premiumPlan=False does not fall through to premium=True.
            assert info['availability'] == 'public'
            assert info['live_status'] == 'not_live'
            print(f'post/57548: {info}')

            metadata = {
                'title': '', 'url': '', 'thumbnail': '',
                'createdBy': {},
                'creator': {'username': 'RonPlacone',
                            'name': 'Ron Placone', 'id': 10},
                'creationDateTime': '2019-04-12T00:00:00Z',
                'content': {
                    'contentTitle': 'fallback title',
                    'contentUrl': 'https://cdn.example.com/v223.m3u8',
                    'thumbnailUrl1': 'https://img.example.com/t223.jpg',
                    'contentDescription': 'fallback desc',
                    'duration': '12.5'},
            }
            manifest = ([{'url': 'https://cdn.example.com/v223.m3u8'}],
                        {})
            info, error = _video_info('post/223', 'post', metadata,
                                      manifest)
            assert error is None
            # url='' falls through; title/thumbnail '' do not.
            assert info['formats'] == manifest[0]
            assert info['title'] == ''
            assert 'thumbnail' not in info
            assert info['description'] == 'fallback desc'
            assert info['duration'] == 12.5
            assert info['channel'] == 'Ron Placone'
            assert info['timestamp'] == 1555027200
            assert 'tags' not in info and 'like_count' not in info
            print(f'post/223: {info}')

        def _oracle_stream_states():
            metadata = {
                'title': 'Was Live Show', 'url': 'fake.m3u8',
                'timelineUrl':
                    'https://img.example.com/abc123/storyboard.vtt',
                'scheduledAt': '2021-11-02T00:00:00Z',
                'stoppedAt': '2021-11-02T01:00:00Z',
                'premium': True,
                'createdBy': {'username': 'TLAVagabond',
                              'name': 'TLAVagabond', 'id': 53856},
                'tags': [{'title': 'FreeThinkingMedia^'}],
            }
            manifest = ([{'url':
                          'https://stream.v.rokfin.com/abc123.m3u8'}],
                        {})
            info, error = _video_info('stream/10543', 'stream',
                                      metadata, manifest)
            assert error is None  # formats exist despite premium
            assert info['live_status'] == 'was_live'
            assert info['timestamp'] == 1635811200
            assert info['release_timestamp'] == 1635811200
            assert info['availability'] == 'premium_only'
            print(f'stream/10543: {info}')

            info, error = _video_info('stream/999', 'stream', {
                'title': 'Live Now',
                'url': 'https://cdn.example.com/live999.m3u8',
                'postedAtMilli': 1700000000000,
                'createdBy': {'username': 'livechan',
                              'name': 'Live Chan', 'id': 9},
            }, ([{'url': 'https://cdn.example.com/live999.m3u8'}], {}))
            assert error is None
            assert info['live_status'] == 'is_live'
            assert info['release_timestamp'] == 1700000000.0
            print(f'stream/999: {info}')

            # Timeline fallback via content.timelineUrl.
            info, error = _video_info('post/778', 'post', {
                'title': 'Timeline Fallback', 'url': 'fake.m3u8',
                'timelineUrl': 'notaurl',
                'content': {'timelineUrl':
                            'https://img.example.com/xyz789/'
                            'storyboard.vtt'},
            }, ([{'url': 'https://stream.v.rokfin.com/xyz789.m3u8'}],
                {}))
            assert error is None and len(info['formats']) == 1
            print(f'post/778: {info}')

            # Broken manifest / sparse metadata: empty formats, no error.
            info, error = _video_info('post/777', 'post', {
                'title': 'Broken Manifest',
                'url': 'https://cdn.example.com/missing.m3u8',
            }, ([], {}))
            assert error is None and info['formats'] == []
            info, error = _video_info('post/555', 'post', {})
            assert error is None
            assert info == {'id': 'post/555', 'formats': [],
                            'subtitles': {}, 'live_status': 'not_live',
                            'availability': 'public'}, info
            print(f'post/555 sparse: {info}')

        def _oracle_premium_and_scheduled():
            # premiumPlan={} falls through to premium=True.
            info, error = _video_info('post/126703', 'post', {
                'title': 'Premium Post', 'premiumPlan': {},
                'premium': True, 'postedAtMilli': 1678213357000,
                'content': {'duration': 3100},
                'createdBy': {'username': 'jaydyer',
                              'name': 'Jay Dyer', 'id': 186881},
            })
            assert error == ('This video is only available to '
                             'premium users')
            assert info['availability'] == 'premium_only'
            assert info['formats'] == []
            print(f'post/126703: error={error!r}')

            info, error = _video_info('stream/31332', 'stream', {
                'title': 'Scheduled Show',
                'scheduledAt': '2030-01-02T03:04:05Z',
                'premium': False,
                'createdBy': {'username': 'futurechan',
                              'name': 'Future Chan', 'id': 31},
            })
            # C++ formats UTC; upstream local time (same instant).
            assert error == ('Stream is offline; scheduled for '
                             '2030-01-02 03:04:05')
            assert info['live_status'] == 'is_upcoming'
            assert info['timestamp'] == 1893553445
            assert info['release_timestamp'] == 1893553445
            print(f'stream/31332: error={error!r}')

        # ---- pagination stop test (channel + comments) ----

        def _page_stop(check_empty, content, is_last, pages_total,
                       page_n):
            if (check_empty and not content) or is_last:
                return True
            if pages_total:
                return page_n > pages_total
            return is_last is not False

        def _paginate(pages, check_empty):
            """pages: list of (content, totalPages, last) by page_n;
            returns the list of fetched page numbers."""
            fetched = []
            for page_n in itertools.count():
                content, total, last = pages[page_n]
                fetched.append(page_n)
                pages_total = _int_or_none(total) or None
                if _page_stop(check_empty, content, last,
                              pages_total, page_n):
                    return fetched

        def _oracle_pagination():
            # Comments post/57548: totalPages=1, last=false throughout
            # -> pages 0,1,2 (stop test is page_n > totalPages).
            pages = [([1, 2], 1, False), ([3], 1, False),
                     ([4], 1, False), ([5], 1, False)]
            assert _paginate(pages, True) == [0, 1, 2]
            # Channel TheConvoCouch: totalPages=0 -> None, last=false
            # continues; last=true stops.
            pages = [([1, 2], 0, False), ([3], None, True),
                     ([4], None, True)]
            assert _paginate(pages, False) == [0, 1]
            # Channel Paged: empty middle page does not stop the
            # channel loop (no content check upstream), but would
            # stop the comments loop.
            pages = [([1], 1, False), ([], 1, False), ([2], 1, False),
                     ([3], 1, False)]
            assert _paginate(pages, False) == [0, 1, 2]
            assert _paginate(pages, True) == [0, 1]
            # No totalPages: only exactly-False `last` continues.
            for last in (None, 0, '', True):
                assert _paginate([([1], None, last)], True) == [0]
            print('pagination: comments [0,1,2], channel [0,1] / '
                  '[0,1,2] with empty middle page')

        def _oracle_comments():
            raw_pages = [
                {'content': [
                    {'comment': 'first', 'name': 'Alice',
                     'commentId': 101, 'userId': 201, 'numLikes': 7,
                     'numDislikes': 1,
                     'postedAt': '2021-10-23T00:00:00Z'}, {}],
                 'totalPages': 1, 'last': False},
                {'content': [
                    {'comment': 'second', 'name': 'Bob',
                     'commentId': 102, 'userId': 202, 'numLikes': 0,
                     'numDislikes': 0,
                     'postedAt': '2021-10-24T00:00:00Z'}],
                 'totalPages': 1, 'last': False},
                {'content': [
                    {'comment': 'third', 'name': 'Carol',
                     'commentId': 103, 'userId': 203}],
                 'totalPages': 1, 'last': False},
            ]
            comments = []
            for page in raw_pages:
                for comment in page['content']:
                    comments.append(_drop_none({
                        'text': _str_or_none(comment.get('comment')),
                        'author': _str_or_none(comment.get('name')),
                        'id': comment.get('commentId'),
                        'author_id': comment.get('userId'),
                        'parent': 'root',
                        'like_count': _int_or_none(
                            comment.get('numLikes')),
                        'dislike_count': _int_or_none(
                            comment.get('numDislikes')),
                        'timestamp': _unified(comment.get('postedAt')),
                    }))
            assert len(comments) == 4
            assert comments[0] == {
                'text': 'first', 'author': 'Alice', 'id': 101,
                'author_id': 201, 'parent': 'root', 'like_count': 7,
                'dislike_count': 1, 'timestamp': 1634947200}
            assert comments[1] == {'parent': 'root'}
            assert comments[3]['text'] == 'third'
            print(f'comments post/57548: {comments}')

        # ---- playlist base / stack / channel ----

        _PLAYLIST_TYPES = {'video': 'post', 'audio': 'post',
                           'stream': 'stream', 'dead_stream': 'stream',
                           'stack': 'stack'}

        def _entries(metadata):
            out = []
            for content in metadata.get('content') or []:
                if not isinstance(content, dict):
                    continue
                media_type = _PLAYLIST_TYPES.get(
                    content.get('mediaType'))
                video_id = (content.get('id') if media_type == 'post'
                            else content.get('mediaId'))
                if not media_type or not video_id:
                    continue
                out.append(_drop_none({
                    '_type': 'url',
                    'url': f'https://rokfin.com/{media_type}/{video_id}',
                    'id': f'{media_type}/{video_id}',
                    'title': _alt_str(content,
                                      ('content', 'contentTitle')),
                }))
            return out

        def _oracle_stack():
            entries = _entries({'content': [
                {'mediaType': 'video', 'id': 11,
                 'content': {'contentTitle': 'Video One'}},
                {'mediaType': 'audio', 'id': '12'},
                {'mediaType': 'stream', 'mediaId': 13, 'id': 999},
                {'mediaType': 'dead_stream', 'mediaId': 14},
                {'mediaType': 'stack', 'mediaId': 42,
                 'content': {'contentTitle': 'Nested Stack'}},
                {'mediaType': 'unknown', 'id': 15},
                {'mediaType': 'video', 'id': 0},
                {'mediaType': 'stream'},
                'junk',
            ]})
            assert [e['url'] for e in entries] == [
                'https://rokfin.com/post/11',
                'https://rokfin.com/post/12',
                'https://rokfin.com/stream/13',
                'https://rokfin.com/stream/14',
                'https://rokfin.com/stack/42']
            assert [e['id'] for e in entries] == [
                'post/11', 'post/12', 'stream/13', 'stream/14',
                'stack/42']
            assert entries[0]['title'] == 'Video One'
            assert 'title' not in entries[1]
            assert entries[4]['title'] == 'Nested Stack'
            print(f'stack/271: {entries}')

        _TABS = {'new': 'posts', 'top': 'top', 'videos': 'video',
                 'podcasts': 'audio', 'streams': 'stream',
                 'stacks': 'stack'}

        def _channel_url(channel_name, channel_id, tab, page_n):
            api_tab = _TABS[tab]
            if api_tab in ('posts', 'top'):
                return (f'{API}user/{channel_name}/{api_tab}'
                        f'?page={page_n}&size=50')
            return (f'{API}post/search/{api_tab}?page={page_n}'
                    f'&size=50&creator={channel_id}')

        def _oracle_channel():
            # Default tab, two pages (see pagination oracle).
            entries = []
            for page in (
                    {'content': [{'mediaType': 'video', 'id': 21},
                                 {'mediaType': 'stream',
                                  'mediaId': 22}],
                     'totalPages': 0, 'last': False},
                    {'content': [{'mediaType': 'audio', 'id': 23}],
                     'last': True}):
                entries += _entries(page)
            playlist = {'_type': 'playlist', 'id': '12071-new',
                        'title': 'TheConvoCouch - New',
                        'description': 'couch desc',
                        'entries': entries}
            assert [e['url'] for e in entries] == [
                'https://rokfin.com/post/21',
                'https://rokfin.com/stream/22',
                'https://rokfin.com/post/23']
            assert _channel_url('TheConvoCouch', 12071, 'new', 0) == (
                API + 'user/TheConvoCouch/posts?page=0&size=50')
            print(f'channel TheConvoCouch: {playlist}')

            # videos tab URL + title/id derivation.
            assert _channel_url('TheConvoCouch', 12071, 'videos', 0) == (
                API + 'post/search/video?page=0&size=50&creator=12071')
            assert 'videos'.title() == 'Videos'
            for tab, api_tab in _TABS.items():
                url = _channel_url('Chan', 7, tab, 3)
                assert api_tab in url and 'page=3&size=50' in url
            # Invalid-tab message lists tabs in dict order.
            assert (f'Invalid extractor-arg "tab". Must be one of '
                    f'{", ".join(_TABS)}') == (
                'Invalid extractor-arg "tab". Must be one of new, '
                'top, videos, podcasts, streams, stacks')
            print(f'channel tabs: {_TABS}')

        # ---- search ----

        _SEARCH_TYPES = {'video': (('id', 'raw'), 'post'),
                         'audio': (('id', 'raw'), 'post'),
                         'stream': (('content_id', 'raw'), 'stream'),
                         'dead_stream': (('content_id', 'raw'), 'stream'),
                         'stack': (('content_id', 'raw'), 'stack')}

        def _search_entries(results):
            out = []
            for result in results:
                if not isinstance(result, dict):
                    continue
                id_key, video_type = _SEARCH_TYPES.get(
                    _path(result, 'content_type', 'raw'), (None, None))
                video_id = (_int_or_none(_path(result, *id_key))
                            if id_key else None)
                if video_id and video_type:
                    out.append({'_type': 'url', 'url':
                                f'https://rokfin.com/{video_type}/'
                                f'{video_id}'})
            return out

        def _oracle_search():
            results = [
                {'content_type': {'raw': 'video'}, 'id': {'raw': 11}},
                {'content_type': {'raw': 'audio'}, 'id': {'raw': 12}},
                {'content_type': {'raw': 'stream'},
                 'content_id': {'raw': 13}},
                {'content_type': {'raw': 'dead_stream'},
                 'content_id': {'raw': 14}},
                {'content_type': {'raw': 'stack'},
                 'content_id': {'raw': 15}},
                {'content_type': {'raw': 'unknown'}, 'id': {'raw': 16}},
                {'content_type': {'raw': 'video'}, 'id': {'raw': 0}},
                {'content_type': {'raw': 'video'}},
                'junk',
            ]
            entries = _search_entries(results)
            assert [e['url'] for e in entries] == [
                'https://rokfin.com/post/11',
                'https://rokfin.com/post/12',
                'https://rokfin.com/stream/13',
                'https://rokfin.com/stream/14',
                'https://rokfin.com/stack/15']
            # POST body: json.dumps with Python separators.
            body = json.dumps({'query': '"zelenko"',
                               'page': {'size': 100, 'current': 1}})
            assert body == ('{"query": "\\"zelenko\\"", "page": '
                            '{"size": 100, "current": 1}}'), body
            print(f'search entries: {entries}')
            print(f'search body page1: {body}')

            # Credential scrape regexes over the canned pages.
            discover = ('<html><head>'
                        '<script src="/other.js"></script>'
                        '<script src="/static/js/main.aaa.js">'
                        '</script>'
                        '<script src="/static/js/vendor.bbb.js">'
                        '</script></head></html>')
            scripts = re.findall(
                r'<script\b[^>]*\ssrc\s*=\s*"(/static/js/[^">]+)"',
                discover)
            assert scripts == ['/static/js/main.aaa.js',
                               '/static/js/vendor.bbb.js']
            auth = {'SEARCH_KEY': None, 'ENDPOINT_BASE': None}
            for js in ('window.__ENV__={REACT_APP_SEARCH_KEY: '
                       '"fake-fixture-key"};',
                       'x={REACT_APP_ENDPOINT_BASE: '
                       '"https://search.example.com"};'):
                auth.update(re.findall(
                    r'REACT_APP_(SEARCH_KEY|ENDPOINT_BASE)\s*:\s*'
                    r'"([^"]+)"', js))
            assert auth == {'SEARCH_KEY': 'fake-fixture-key',
                            'ENDPOINT_BASE': 'https://search.example.com'}
            db_url = _url_or_none(
                f'{auth["ENDPOINT_BASE"]}/api/as/v1/engines/'
                f'rokfin-search/search.json')
            assert db_url == ('https://search.example.com/api/as/v1/'
                              'engines/rokfin-search/search.json')
            assert f'Bearer {auth["SEARCH_KEY"]}' == (
                'Bearer fake-fixture-key')
            # Bad endpoint is rejected by url_or_none.
            assert _url_or_none('notaurl/api/as/v1/engines/'
                                'rokfin-search/search.json') is None
            print(f'search credentials scrape: {db_url}')

        def rokfin_part():
            _oracle_channel_trie()
            _oracle_dispatch()
            _oracle_post()
            _oracle_stream_states()
            _oracle_premium_and_scheduled()
            _oracle_pagination()
            _oracle_comments()
            _oracle_stack()
            _oracle_channel()
            _oracle_search()
            print('oracle rokfin_part: all assertions passed')

        rokfin_part()


    if __name__ == '__main__':
        _part_rokfin()
        print('oracle_batch1_rokfin: all checks passed')


if __name__ == "__main__":
    _part_rtlnl()
    print("rtlnl oracle OK")
    _part_fourtube()
    print("fourtube oracle OK")
    _part_linkedin()
    print("linkedin oracle OK")
    _part_mxplayer()
    print("mxplayer oracle OK")
    _part_rokfin()
    print("rokfin oracle OK")
